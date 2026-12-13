// Gamepad mapper and manual arbiter. Mirrors the gamepad tests in firmware/test/test_mlink so the
// TS and C++ ports are held to the same behaviour.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { Direction } from '../src/protocol.ts';
import { GamepadMapper, ManualArbiter, PadButton, PadDpad, PadMisc, neutralPad } from '../src/gamepad.ts';
import type { GamepadState } from '../src/gamepad.ts';
import { DownClient } from '../src/down/client.ts';
import { createDownSimulator } from '../src/down/simulator.ts';

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

const LF = 1 << 0;
const RF = 1 << 1;
const LR = 1 << 2;
const RR = 1 << 3;

// The firmware's raw values (-511..512) scaled to -1..1.
const sticks = (lx: number, ly: number, rx: number, ry: number): GamepadState => ({
  ...neutralPad(),
  lx: lx / 512,
  ly: ly / 512,
  rx: rx / 512,
  ry: ry / 512,
});

test('sticks match the OAS-Man layout', () => {
  const cases: Array<[number, number, number, number, number, number]> = [
    [-500, 0, 0, 0, LF | LR, 0], // left stick left: driver side up
    [500, 0, 0, 0, 0, LF | LR], // left stick right: driver side down
    [0, -500, 0, 0, LF | RF, 0], // left stick up: front up
    [0, 500, 0, 0, 0, LF | RF], // left stick down: front down
    [0, 0, -500, 0, 0, RF | RR], // right stick left: passenger side down
    [0, 0, 500, 0, RF | RR, 0], // right stick right: passenger side up
    [0, 0, 0, -500, LR | RR, 0], // right stick up: rear up
    [0, 0, 0, 500, 0, LR | RR], // right stick down: rear down
    [399, -399, 399, 399, 0, 0], // inside the 400 dead zone
  ];
  for (const [lx, ly, rx, ry, up, down] of cases) {
    const o = new GamepadMapper().update(sticks(lx, ly, rx, ry));
    assert.equal(o.upMask, up, `up for ${[lx, ly, rx, ry]}`);
    assert.equal(o.downMask, down, `down for ${[lx, ly, rx, ry]}`);
  }
});

test('B makes the left stick a right stick; L1 + R1 toggles armed once per press', () => {
  const m = new GamepadMapper();
  let g = sticks(0, -500, 0, 0); // left stick up
  g.buttons = PadButton.B; // ...acts as the right stick: rear up
  assert.equal(m.update(g).upMask, LR | RR);

  g = sticks(0, -500, 0, 0);
  g.buttons = PadButton.L1 | PadButton.R1;
  let o = m.update(g);
  assert.equal(o.armToggled, true);
  assert.equal(m.armed, false);
  assert.equal(o.upMask, 0); // disarmed: no valves
  o = m.update(g); // still held: no second toggle
  assert.equal(o.armToggled, false);
  g.buttons = 0;
  m.update(g);
  g.buttons = PadButton.L1 | PadButton.R1;
  m.update(g);
  assert.equal(m.armed, true);

  assert.equal(m.update({ ...neutralPad(), misc: PadMisc.SYSTEM }).disconnect, true);
});

test('presets need R2 and fire once per press', () => {
  const m = new GamepadMapper();
  const g = neutralPad();
  g.dpad = PadDpad.UP;
  assert.equal(m.update(g).preset, -1); // no R2: plain D-pad does nothing
  g.throttle = 0.9;
  assert.equal(m.update(g).preset, 2); // R2 + up = preset 3
  assert.equal(m.update(g).preset, -1); // held: fires once
  g.dpad = 0;
  m.update(g);
  g.dpad = PadDpad.DOWN;
  assert.equal(m.update(g).preset, 0);
  g.dpad = 0;
  g.buttons = PadButton.Y;
  assert.equal(m.update(g).preset, 4);
});

/** A client that records the calls and keeps the corner/direction state the arbiter asked for. */
class FakeClient {
  open = [0, 0, 0, 0];
  direction: number = Direction.NONE;
  calls: string[] = [];
  async startManual(corners: readonly number[], direction: number) {
    for (const c of corners) this.open[c] = 1;
    this.direction = direction;
    this.calls.push(`start ${corners.join('')} ${direction}`);
    return true;
  }
  async stopManual(corners: readonly number[] = [0, 1, 2, 3]) {
    for (const c of corners) this.open[c] = 0;
    if (this.open.every((v) => v === 0)) this.direction = Direction.NONE;
    this.calls.push(`stop ${corners.join('')}`);
  }
}

test('arbiter merges sources; the running direction wins and the other waits', () => {
  const c = new FakeClient();
  const arb = new ManualArbiter(() => c);
  const TOUCH = ManualArbiter.SOURCE_TOUCH;
  const PAD = ManualArbiter.SOURCE_GAMEPAD0;

  arb.set(PAD, LF | RF, 0);
  arb.apply();
  assert.deepEqual(c.open, [1, 1, 0, 0]);
  assert.equal(c.direction, Direction.UP);

  // Touch asks to lower the rear while the pad raises the front: it waits.
  assert.equal(arb.conflicts(false), true);
  arb.set(TOUCH, 0, LR | RR);
  arb.apply();
  assert.deepEqual(c.open, [1, 1, 0, 0]);
  assert.equal(c.direction, Direction.UP);

  // Pad releases: the waiting touch request takes over.
  arb.clear(PAD);
  arb.apply();
  assert.deepEqual(c.open, [0, 0, 1, 1]);
  assert.equal(c.direction, Direction.DOWN);

  // Two sources raising different corners combine; releasing one keeps the other.
  arb.clearAll();
  arb.apply();
  assert.deepEqual(c.open, [0, 0, 0, 0]);
  arb.set(TOUCH, LF, 0);
  arb.set(PAD, RR, 0);
  arb.apply();
  assert.deepEqual(c.open, [1, 0, 0, 1]);
  arb.clear(TOUCH);
  arb.apply();
  assert.deepEqual(c.open, [0, 0, 0, 1]);

  // Nothing changes: nothing is sent.
  const before = c.calls.length;
  arb.apply();
  assert.equal(c.calls.length, before);
});

test('arbiter only speeds up a running set and forgets on request', () => {
  const c = new FakeClient();
  const arb = new ManualArbiter(() => c);
  arb.set(0, LF, 0);
  arb.apply();
  arb.set(1, LF, 0, true);
  arb.apply();
  assert.equal(c.direction, Direction.FULL_UP);
  arb.clear(1);
  arb.apply(); // still raising LF: no slow-down, nothing sent
  assert.equal(c.direction, Direction.FULL_UP);
  assert.equal(c.calls.at(-1), 'start 0 3');

  // After a stop elsewhere (e.g. the app went to the background), forget() resends the request.
  void c.stopManual();
  arb.forget();
  arb.apply();
  assert.deepEqual(c.open, [1, 0, 0, 0]);
});

test('a held set turns FULL after HOLD_FULL_MS; a tap stays a bump', () => {
  const c = new FakeClient();
  let now = 1000;
  const arb = new ManualArbiter(() => c, { now: () => now });
  const HOLD = ManualArbiter.HOLD_FULL_MS;

  // Tap: released before the hold time, only ever UP.
  arb.set(0, LF, 0);
  arb.apply();
  assert.equal(c.direction, Direction.UP);
  now += HOLD - 1;
  arb.clear(0);
  arb.apply();
  assert.ok(!c.calls.some((x) => x.endsWith(` ${Direction.FULL_UP}`)));

  // Hold: UP first, FULL_UP once held long enough, and adding a corner keeps FULL_UP.
  arb.set(0, LF, 0);
  arb.apply();
  assert.equal(c.direction, Direction.UP);
  now += HOLD;
  arb.apply();
  assert.equal(c.direction, Direction.FULL_UP);
  arb.set(1, RF, 0);
  arb.apply();
  assert.deepEqual(c.open, [1, 1, 0, 0]);
  assert.equal(c.direction, Direction.FULL_UP);

  // Flipping to lowering starts the hold again: DOWN first, then FULL_DOWN.
  arb.clearAll();
  arb.set(0, 0, LR);
  arb.apply();
  assert.equal(c.direction, Direction.DOWN);
  now += HOLD;
  arb.apply();
  assert.equal(c.direction, Direction.FULL_DOWN);
  arb.clearAll();
  arb.apply();
  assert.equal(c.direction, Direction.NONE);
});

test('a held set turns FULL on its own, with no further apply()', async () => {
  const c = new FakeClient();
  const arb = new ManualArbiter(() => c, { holdFullMs: 30 });
  arb.set(0, 0, RR);
  arb.apply();
  assert.equal(c.direction, Direction.DOWN);
  await sleep(80);
  assert.equal(c.direction, Direction.FULL_DOWN);
  assert.equal(c.calls.at(-1), `start 3 ${Direction.FULL_DOWN}`);
  arb.clearAll();
  arb.apply();
  assert.deepEqual(c.open, [0, 0, 0, 0]);
});

test('arbiter with no client sends nothing and keeps no state', () => {
  let client: FakeClient | null = null;
  const arb = new ManualArbiter(() => client);
  arb.set(0, LF, 0);
  arb.apply();
  assert.deepEqual(arb.open, { mask: 0, direction: Direction.NONE });
  client = new FakeClient();
  arb.apply();
  assert.deepEqual(client.open, [1, 0, 0, 0]);
});


test('a pad held on a DOWN module jogs until the stick is let go', async (t) => {
  const client = new DownClient(createDownSimulator());
  const tx: string[] = [];
  client.onLog((f) => f.dir === 'tx' && tx.push(f.label));
  t.after(() => client.stop());
  assert.equal(await client.start(), true);

  const arb = new ManualArbiter(() => client);
  const mapper = new GamepadMapper();
  const feed = (g: GamepadState) => {
    const o = mapper.update(g);
    arb.set(ManualArbiter.SOURCE_GAMEPAD0, o.upMask, o.downMask);
    arb.apply();
  };
  const jogs = () => tx.filter((l) => l === 'JOG REAR UP').length;

  feed(sticks(0, 0, 0, -500)); // right stick up: rear up
  await sleep(450);
  assert.ok(jogs() >= 4, `jogs while held: ${jogs()}`);
  assert.equal(client.session.state.springs, LR | RR);

  feed(sticks(0, 0, 0, 0));
  const afterRelease = jogs();
  await sleep(300);
  assert.equal(jogs(), afterRelease); // nothing more after letting go
  assert.equal(client.session.state.springs, 0);
});
