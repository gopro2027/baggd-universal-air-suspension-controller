// DOWN module protocol, session and client. Mirrors firmware/test/test_down so the TS and C++
// ports are held to the same behaviour.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { Direction } from '../src/protocol.ts';
import {
  FrameParser,
  Header,
  Target,
  buildApplyGear,
  buildJog,
  buildLieDown,
  buildLogin,
  buildNormalState,
  buildReadGear,
  buildReadPin,
  buildReadSettings,
  buildSaveGear,
  buildSetPin,
  buildSettingsWrite,
  checksum,
  decodeGear,
  decodeTelemetry,
  describeFrame,
  settingsFromBytes,
  withDropOnIgnitionOff,
  withGearEnabled,
  withIgnition,
} from '../src/down/protocol.ts';
import { CORNER_MASK_ALL, CORNER_MASK_FRONT, CORNER_MASK_REAR, DownSession } from '../src/down/session.ts';
import { DownSimulator, createDownSimulator } from '../src/down/simulator.ts';
import { DownClient } from '../src/down/client.ts';
import { detectBrand, normalizeUuid } from '../src/gatt.ts';
import { MLDP_SERVICE_UUID } from '../src/protocol.ts';
import type { LoggedFrame, Quad } from '../src/suspension.ts';

const hex = (f: ArrayLike<number>) => Array.from(f, (b) => b.toString(16).padStart(2, '0')).join('');
const LF = 0;
const RF = 1;
const LR = 2;
const RR = 3;

// ---------------------------------------------------------------- protocol

test('builders match known frames', () => {
  const cases: Array<[string, Uint8Array]> = [
    ['020a0a16', buildJog(Target.LF, true)],
    ['020b0b18', buildJog(Target.LF, false)],
    ['02101022', buildJog(Target.LR, true)],
    ['02111124', buildJog(Target.LR, false)],
    ['02080812', buildJog(Target.RF, true)],
    ['02090914', buildJog(Target.RF, false)],
    ['020e0e1e', buildJog(Target.RR, true)],
    ['020f0f20', buildJog(Target.RR, false)],
    ['0206060e', buildJog(Target.FRONT, true)],
    ['02070710', buildJog(Target.FRONT, false)],
    ['020c0c1a', buildJog(Target.REAR, true)],
    ['020d0d1c', buildJog(Target.REAR, false)],
    ['02d1d1a4', buildReadGear(1)],
    ['02d5d5ac', buildReadGear(5)],
    ['0218011b', buildApplyGear(1)],
    ['0218051f', buildApplyGear(5)],
    ['02d6d6ae', buildReadPin()],
    ['025d5dbc', buildReadSettings()],
    ['02000507', buildNormalState()],
    ['02131328', buildLieDown()],
    ['85060c220c22e7', buildSetPin(12, 34)],
    ['850612340c22e7', buildLogin(12, 34)],
  ];
  for (const [want, f] of cases) assert.equal(hex(f), want);
});

test('save gear and settings write', () => {
  const f = buildSaveGear(3, 40, 41, 42, 43);
  assert.equal(f.length, 7);
  assert.equal(f[6], (0x85 + 3 + 40 + 41 + 42 + 43) & 0xff);
  assert.deepEqual(decodeGear(f), { gear: 3, lf: 40, lr: 41, rr: 42, rf: 43 });
  const w = buildSettingsWrite([0xff, 0xff, 0xff, 0xff]);
  assert.equal(w.length, 6);
  assert.equal(w[0], 0x04);
  assert.equal(w[5], (0x04 + 4 * 0xff) & 0xff); // wraps to 8 bits
});

test('settings fields', () => {
  let s = settingsFromBytes([0x04, 0x7a, 0x00, 0x04]);
  assert.equal(s.ignitionEnabled, true);
  assert.equal(s.ignitionGear, 2);
  assert.deepEqual(s.gearEnabled, [true, true, true, true, true]);
  assert.equal(s.dropOnIgnitionOff, false);

  let raw = withGearEnabled(s.raw, 3, false);
  assert.equal(raw[2], 0x08);
  assert.equal(settingsFromBytes(raw).gearEnabled[2], false);
  raw = withDropOnIgnitionOff(raw, true);
  assert.equal(raw[3], 0x00);
  raw = withIgnition(raw, false, 4);
  assert.equal(raw[0], 0x09);
  assert.equal(raw[1], 0x7a); // unknown byte untouched
  s = settingsFromBytes(raw);
  assert.equal(s.ignitionEnabled, false);
  assert.equal(s.ignitionGear, 4);
});

test('parser recovers frames from a noisy, chunked stream', () => {
  const tele = [0x06, 2, 150, 80, 75, 76, 81];
  const t = [...tele, checksum(tele)];
  const bad = t.slice();
  bad[7] ^= 0xff;
  const stream = [0x55, ...t, ...buildSaveGear(1, 1, 2, 3, 4), ...bad, ...t, 0x06];
  const got: Uint8Array[] = [];
  const p = new FrameParser((f) => got.push(f));
  for (let i = 0; i < stream.length; i += 3) p.push(stream.slice(i, i + 3));
  assert.equal(got.length, 3);
  assert.deepEqual(
    got.map((f) => f[0]),
    [0x06, 0x85, 0x06],
  );
  assert.ok(p.errors > 0);
  assert.deepEqual(decodeTelemetry(got[2]), { gear: 2, tank: 150, lf: 80, lr: 75, rr: 76, rf: 81 });
});

test('frame labels', () => {
  assert.equal(describeFrame(buildJog(Target.REAR, false)), 'JOG REAR DOWN');
  assert.equal(describeFrame(buildJog(Target.LF, true)), 'JOG LF UP');
  assert.equal(describeFrame(buildApplyGear(3)), 'APPLY GEAR 3');
  assert.equal(describeFrame(buildReadGear(2)), 'READ GEAR 2');
  assert.equal(describeFrame(buildSetPin(1, 2)), 'PIN');
  assert.equal(describeFrame(buildSaveGear(4, 1, 1, 1, 1)), 'GEAR 4');
});

test('brand detection from advertising data', () => {
  assert.equal(detectBrand({ serviceUUIDs: [MLDP_SERVICE_UUID.toUpperCase()] }), '3p');
  assert.equal(detectBrand({ name: 'DOWN' }), 'down');
  assert.equal(detectBrand({ name: 'x', serviceDataUUIDs: ['FFE1'] }), 'down');
  assert.equal(detectBrand({ name: 'Headphones', serviceUUIDs: ['180f'] }), null);
  assert.equal(normalizeUuid('FFF0'), '0000fff0-0000-1000-8000-00805f9b34fb');
});

// ---------------------------------------------------------------- session (simulated time)

class Harness {
  now = 1000;
  written: Uint8Array[] = [];
  sim: DownSimulator;
  session: DownSession;

  constructor(opts: { needsWake?: boolean } = {}) {
    this.session = new DownSession((f) => {
      assert.ok(f.length <= 8);
      this.written.push(f);
      this.sim.receive(f, this.now);
    });
    this.sim = new DownSimulator((f) => this.session.onBytes(f, this.now), opts);
  }

  run(ms: number) {
    for (let t = 0; t < ms; t += 10) {
      this.now += 10;
      this.sim.tick(this.now);
      this.session.tick(this.now);
    }
  }

  count(header: number) {
    return this.written.filter((f) => f[0] === header).length;
  }

  countFrame(x: Uint8Array, from = 0) {
    return this.written.slice(from).filter((f) => hex(f) === hex(x)).length;
  }
}

function connected(opts?: { needsWake?: boolean }) {
  const h = new Harness(opts);
  h.session.begin(h.now);
  h.run(2500);
  return h;
}

test('connect only reads, then runs', () => {
  const h = new Harness();
  h.session.begin(h.now);
  assert.equal(h.session.state.phase, 'sync');
  h.run(2500);
  const s = h.session.state;
  assert.equal(s.phase, 'running');
  assert.deepEqual(s.pressure, [600, 610, 580, 580]);
  assert.equal(s.tank, 1500);
  assert.equal(s.pinKnown, true);
  assert.equal(s.pinSet, false);
  assert.ok(s.settings);
  assert.ok(s.presets.every((p) => p !== null));
  assert.equal(s.presets[1]![LF], 600);
  assert.equal(s.presets[1]![LR], 580);
  // Nothing persistent was written on connect, and nothing but 02 commands at all.
  assert.equal(h.count(Header.SETTINGS_WRITE), 0);
  assert.equal(h.count(Header.SLOT), 0);
  assert.equal(h.countFrame(buildNormalState()), 0);
  assert.equal(h.count(Header.COMMAND), h.written.length);
});

test('a silent module is poked once after 2 s', () => {
  const h = new Harness({ needsWake: true });
  h.sim.options.silent = true;
  h.session.begin(h.now);
  h.run(1900);
  const before = h.countFrame(buildReadPin());
  h.run(200);
  assert.equal(h.countFrame(buildReadPin()), before + 1);
  h.run(3000);
  assert.equal(h.countFrame(buildReadPin()), before + 1);
});

test('jog repeats wait while earlier frames are still queued', () => {
  const h = connected();
  let idle = false;
  h.session.txIdle = () => idle;
  const start = h.written.length;
  assert.equal(h.session.manual(1 << LF, Direction.UP), true);
  h.run(500);
  // the first jog goes out at once; repeats wait while the link is still busy
  assert.equal(h.countFrame(buildJog(Target.LF, true), start), 1);
  idle = true;
  h.run(10);
  assert.equal(h.countFrame(buildJog(Target.LF, true), start), 2);
  h.session.releaseAll();
});

test('jog repeats every 100 ms and stops on release', () => {
  const h = connected();
  const start = h.written.length;
  assert.equal(h.session.manual(1 << LF, Direction.UP), true);
  h.run(1000);
  const jogs = h.countFrame(buildJog(Target.LF, true), start);
  assert.ok(jogs >= 10 && jogs <= 11, `jogs ${jogs}`);
  assert.ok(h.sim.pressure(0) > 65);

  h.session.manualRelease(1 << LF);
  const after = h.written.length;
  h.run(1000);
  assert.equal(h.countFrame(buildJog(Target.LF, true), after), 0);
  assert.equal(h.session.state.springs, 0);
});

test('axle pairs use one code; opposite directions are refused', () => {
  const h = connected();
  const s0 = h.written.length;
  h.session.manual(CORNER_MASK_FRONT, Direction.DOWN);
  h.run(400);
  assert.ok(h.countFrame(buildJog(Target.FRONT, false), s0) >= 2);
  assert.equal(h.countFrame(buildJog(Target.LF, false), s0), 0);
  h.session.releaseAll();

  const s1 = h.written.length;
  h.session.manual(CORNER_MASK_ALL, Direction.FULL_UP);
  h.run(400);
  const fr = h.countFrame(buildJog(Target.FRONT, true), s1);
  assert.ok(fr >= 2);
  assert.equal(h.countFrame(buildJog(Target.REAR, true), s1), fr);
  h.session.releaseAll();

  const s2 = h.written.length;
  h.session.manual((1 << LF) | (1 << LR), Direction.UP);
  h.run(200);
  assert.ok(h.countFrame(buildJog(Target.LF, true), s2) >= 1);
  assert.ok(h.countFrame(buildJog(Target.LR, true), s2) >= 1);
  assert.equal(h.session.manual(1 << RR, Direction.DOWN), false);
  assert.equal(h.session.manual(CORNER_MASK_REAR, Direction.UP), true);
});

test('preset recall: unknown gear, cooldown, re-read', () => {
  const h = new Harness();
  h.session.begin(h.now);
  h.run(600); // telemetry running, gear records not read yet
  assert.equal(h.session.state.phase, 'running');
  assert.equal(h.session.recallPreset(2), false);
  h.run(2000);
  const s0 = h.written.length;
  assert.equal(h.session.recallPreset(2), true);
  assert.equal(h.countFrame(buildApplyGear(3), s0), 1);
  assert.equal(h.session.recallPreset(3), false); // cooldown
  assert.ok(h.session.presetCooldownLeft() > 2900);
  h.run(600);
  assert.equal(h.countFrame(buildReadGear(3), s0), 1);
  h.run(10000);
  assert.equal(h.session.state.gear, 3);
  assert.equal(h.session.state.pressure![LF], 800);
  assert.equal(h.session.recallPreset(0), true);
  assert.equal(h.session.recallPreset(5), false);
});

test('save preset: corner order, units, read-back and timeout', () => {
  const h = connected();
  const v: Quad = [654, 701, 499, 520]; // LF RF LR RR, 0.1 psi
  let result: boolean | null = null;
  h.session.savePreset(3, v, (ok) => (result = ok));
  h.run(1000);
  assert.equal(result, true);
  assert.equal(h.countFrame(buildSaveGear(4, 65, 50, 52, 70)), 1);
  assert.equal(h.sim.gear(4, 0), 65);
  assert.equal(h.sim.gear(4, 3), 70);
  assert.equal(h.session.state.presets[3]![LF], 650);
  assert.equal(h.session.state.presets[3]![RF], 700);

  h.sim.options.silent = true;
  result = null;
  h.session.savePreset(0, v, (ok) => (result = ok));
  h.run(3000);
  assert.equal(result, false);
});

test('settings writes change one field and read back', () => {
  const h = new Harness();
  assert.equal(h.session.setDropOnIgnitionOff(true), false); // not connected
  h.session.begin(h.now);
  h.run(2500);
  const before = h.sim.settings();

  assert.equal(h.session.setGearEnabled(5, false), true);
  h.run(700);
  const after = h.sim.settings();
  assert.deepEqual(after, [before[0], before[1], before[2] | 0x20, before[3]]);
  assert.equal(h.session.state.settings!.gearEnabled[4], false);

  assert.equal(h.session.setDropOnIgnitionOff(true), true);
  h.run(700);
  assert.equal(h.session.state.settings!.dropOnIgnitionOff, true);
  assert.equal(h.session.setIgnition(true, 3), true);
  h.run(700);
  assert.equal(h.session.state.settings!.ignitionEnabled, true);
  assert.equal(h.session.state.settings!.ignitionGear, 3);
  assert.equal(h.session.setIgnition(true, 6), false);
});

test('PIN and lie down', () => {
  const h = connected();
  assert.equal(h.session.setPin(1234), true);
  h.run(700);
  assert.equal(h.sim.pinHi, 12);
  assert.equal(h.sim.pinLo, 34);
  assert.equal(h.session.state.pinSet, true);
  assert.equal(h.session.setPin(0), true);
  h.run(700);
  assert.equal(h.session.state.pinSet, false);
  assert.equal(h.session.setPin(10000), false);
  assert.equal(h.session.lieDown(), true);
  assert.equal(h.sim.loweredFlat, true);
});

test('RX timeout and end', () => {
  const h = connected();
  assert.equal(h.session.rxTimedOut(h.now), false);
  h.sim.options.silent = true;
  h.run(4100);
  assert.equal(h.session.rxTimedOut(h.now), true);
  h.session.end();
  assert.equal(h.session.state.phase, 'idle');
  assert.equal(h.session.rxTimedOut(h.now), false);
  assert.equal(h.session.manual(1, Direction.UP), false);
});

// ---------------------------------------------------------------- client (real timers)

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

test('client: connect, state mapping, jog, preset, save, log', async (t) => {
  const sim = createDownSimulator();
  const client = new DownClient(sim);
  const log: LoggedFrame[] = [];
  client.onLog((f) => log.push(f));
  t.after(() => client.stop());
  assert.equal(await client.start(), true);
  assert.equal(client.state.connected, true);
  assert.equal(client.state.haveControl, true);
  assert.equal(client.state.status?.pressureState, 1);
  assert.equal(log[0].dir, 'tx');
  assert.equal(log[0].label, 'READ PIN');

  await sleep(2200); // gears read
  assert.equal(client.state.down?.presetKnown.every(Boolean), true);
  assert.deepEqual(client.state.pressurePresets?.[0], [400, 400, 400, 400]);
  assert.equal(client.state.analog?.tank, 1500);

  assert.equal(await client.startManual([LF, RF], Direction.UP), true);
  assert.equal(await client.startManual([LR], Direction.DOWN), false);
  await sleep(450);
  await client.stopManual();
  assert.ok(log.filter((f) => f.label === 'JOG FRONT UP').length >= 2);

  assert.equal(await client.recallPreset(4), true);
  assert.equal(await client.recallPreset(0), false); // cooldown
  await sleep(300);
  assert.equal(client.state.status?.controlMode, 2); // PRESSURE_PRESET
  assert.equal(client.state.status?.modeParam, 4);
  assert.equal(client.state.down?.gear, 5);

  assert.equal(await client.savePreset(2, [700, 710, 690, 680]), true);
  assert.deepEqual(client.state.pressurePresets?.[2], [700, 710, 690, 680]);

  await client.stop();
  assert.equal(client.state.connected, false);
});

test('client: no telemetry means start() fails', async () => {
  const sim = createDownSimulator({ silent: true });
  const client = new DownClient(sim, { connectTimeoutMs: 400 });
  assert.equal(await client.start(), false);
  assert.equal(client.state.connected, false);
});

// ---------------------------------------------------------------- mixed directions (dances)

test('mixed: up and down corners together, repeating, then released', () => {
  const h = connected();
  const before = h.session.state.pressure!.slice();
  const start = h.written.length;
  // Sway: left side up, right side down.
  assert.equal(h.session.manualMixed((1 << LF) | (1 << LR), (1 << RF) | (1 << RR)), true);
  h.run(1000);
  for (const [t, up] of [
    [Target.LF, true],
    [Target.LR, true],
    [Target.RF, false],
    [Target.RR, false],
  ] as const) {
    const n = h.countFrame(buildJog(t, up), start);
    assert.ok(n >= 10 && n <= 11, `target ${t}: ${n}`);
  }
  const p = h.session.state.pressure!;
  assert.ok(p[LF] > before[LF] && p[LR] > before[LR], 'left rose');
  assert.ok(p[RF] < before[RF] && p[RR] < before[RR], 'right fell');

  h.session.manualMixed(0, 0);
  const after = h.written.length;
  h.run(1000);
  assert.equal(h.written.length, after, 'nothing is sent once released');
});

test('mixed: whole axles use the pair code', () => {
  const h = connected();
  const start = h.written.length;
  assert.equal(h.session.manualMixed(CORNER_MASK_FRONT, CORNER_MASK_REAR), true);
  h.run(250);
  assert.ok(h.countFrame(buildJog(Target.FRONT, true), start) >= 2);
  assert.ok(h.countFrame(buildJog(Target.REAR, false), start) >= 2);
  assert.equal(h.countFrame(buildJog(Target.LF, true), start), 0);
  h.session.releaseAll();
});

test('mixed: refused on overlap, while a manual hold runs, and blocks manual()', () => {
  const h = connected();
  assert.equal(h.session.manualMixed(1 << LF, 1 << LF), false);
  assert.equal(h.session.manual(1 << RF, Direction.UP), true);
  assert.equal(h.session.manualMixed(1 << LF, 0), false);
  h.session.releaseAll();
  assert.equal(h.session.manualMixed(1 << LF, 0), true);
  assert.equal(h.session.manual(1 << RF, Direction.UP), false);
  // releaseAll / stopManual clear the mixed set too
  h.session.releaseAll();
  assert.deepEqual(h.session.mixed, { up: 0, down: 0 });
  assert.equal(h.session.manual(1 << RF, Direction.UP), true);
  h.session.releaseAll();
});

test('mixed: a preset recall releases it', () => {
  const h = connected();
  assert.equal(h.session.manualMixed(CORNER_MASK_ALL, 0), true);
  h.run(3500);
  const gear = h.session.state.presets.findIndex((p) => p !== null);
  if (gear >= 0) {
    assert.equal(h.session.recallPreset(gear), true);
    assert.deepEqual(h.session.mixed, { up: 0, down: 0 });
  }
  h.session.releaseAll();
});
