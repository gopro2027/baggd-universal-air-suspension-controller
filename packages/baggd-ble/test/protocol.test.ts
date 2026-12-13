import { test } from 'node:test';
import assert from 'node:assert/strict';
import {
  ControlMode,
  Direction,
  FrameParser,
  PGN,
  buildControllerStatus,
  buildGetRecord,
  buildManualControl,
  decodeSectorReply,
  decodeVersion,
  encodeFrame,
} from '../src/protocol.ts';
import type { Frame } from '../src/protocol.ts';
import { ManifoldClient } from '../src/client.ts';
import type { LoggedFrame, ManifoldTransport } from '../src/suspension.ts';

// --- Framing --------------------------------------------------------------------------------

const rand = (n: number) => Array.from({ length: n }, () => Math.floor(Math.random() * 256));

/** Independent reference: AA 55 AA 56 | 18 pgnLo pgnHi src len | data | ~sum(18..data) & 0xFF */
function referenceFrame(pgn: number, src: number, data: number[]) {
  const body = [0x18, pgn & 0xff, (pgn >> 8) & 0xff, src, data.length, ...data];
  const sum = body.reduce((a, b) => a + b, 0);
  return [0xaa, 0x55, 0xaa, 0x56, ...body, ~sum & 0xff];
}

test('encodeFrame matches the reference frame layout for random packets', () => {
  for (let n = 0; n < 500; n++) {
    const data = rand(Math.floor(Math.random() * 9));
    const pgn = Math.floor(Math.random() * 65536);
    assert.deepEqual(Array.from(encodeFrame(pgn, data, 3)), referenceFrame(pgn, 3, data));
  }
});

test('known frames', () => {
  // First keep-alive after connecting: status 16, echoing ECU mode 0 / 0 / sequence 0
  assert.deepEqual(
    Array.from(buildControllerStatus({ status: 16, controlMode: 0, modeParam: 0, commandSeq: 0 })),
    [0xaa, 0x55, 0xaa, 0x56, 0x18, 0x78, 0xff, 0x03, 0x05, 0x10, 0x00, 0x00, 0x00, 0x00, 0x58],
  );
  // LF+RF up
  assert.deepEqual(
    Array.from(buildManualControl([1, 1, 0, 0], Direction.UP)),
    [0xaa, 0x55, 0xaa, 0x56, 0x18, 0x7c, 0xff, 0x03, 0x02, 0x05, 0x01, 0x61],
  );
  // Read record 18, variable 1
  assert.deepEqual(
    Array.from(buildGetRecord(18, 1)),
    [0xaa, 0x55, 0xaa, 0x56, 0x18, 0xdc, 0xff, 0x03, 0x08, 0x00, 0x12, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0xee],
  );
});

test('FrameParser recovers every valid frame from noisy, chunked streams', () => {
  const stream: number[] = [];
  const expected: Array<{ pgn: number; data: number[] }> = [];
  for (let n = 0; n < 300; n++) {
    // Noise never contains AA so it can't fake a sync pattern.
    stream.push(...rand(Math.floor(Math.random() * 5)).map((b) => (b === 0xaa ? 0 : b)));
    const len = Math.random() < 0.1 ? 126 : Math.floor(Math.random() * 9);
    const data = rand(len);
    const pgn = 0xff00 + Math.floor(Math.random() * 256);
    const f = Array.from(encodeFrame(pgn, data, 0));
    if (Math.random() < 0.1) f[f.length - 1] ^= 0x01; // corrupt checksum
    else expected.push({ pgn, data });
    stream.push(...f);
  }
  const ours: Array<{ pgn: number; data: number[] }> = [];
  const p = new FrameParser((f) => ours.push({ pgn: f.pgn, data: Array.from(f.data) }));
  for (let i = 0; i < stream.length; ) {
    const n = 1 + Math.floor(Math.random() * 20); // BLE notifications are <= 20 bytes
    p.push(stream.slice(i, i + n));
    i += n;
  }
  assert.ok(expected.length > 200);
  assert.deepEqual(ours, expected);
});

test('frames from the phone (source 3) are ignored by the default parser', () => {
  const got: Frame[] = [];
  new FrameParser((f) => got.push(f)).push(encodeFrame(PGN.ECU_STATUS, rand(8), 3));
  assert.equal(got.length, 0);
});

test('sector reply and version decoding', () => {
  const d = [16, 6];
  for (let i = 0; i < 31; i++) d.push(i, 0, 0, 0);
  const r = decodeSectorReply(new Uint8Array(d));
  assert.equal(r.recordId, 6);
  assert.equal(r.values.length, 31);
  assert.equal(r.values[20], 20);
  assert.equal(decodeVersion(0x01030700), '1.3.7');
});

// --- End-to-end against a simulated ECU -------------------------------------------------------

class FakeEcu implements ManifoldTransport {
  listeners = new Set<(b: Uint8Array) => void>();
  received: Frame[] = [];
  controller = 0;
  records = new Map<string, number>();
  private rx: FrameParser;
  private timer: ReturnType<typeof setInterval>;

  constructor() {
    this.rx = new FrameParser((f) => this.handle(f), 3);
    this.timer = setInterval(() => this.broadcast(), 50);
  }
  private emitFrame(pgn: number, data: number[]) {
    const f = encodeFrame(pgn, data, 0);
    for (let i = 0; i < f.length; i += 20) for (const l of this.listeners) l(f.slice(i, i + 20));
  }
  private broadcast() {
    this.emitFrame(PGN.ECU_STATUS, [0b000001, 0, 0, 0, 0, this.controller, 0, 0]);
    this.emitFrame(PGN.SPRING_PRESSURE, [0xe8, 0x03, 0xe8, 0x03, 0x20, 0x03, 0x20, 0x03]); // 100.0/100.0/80.0/80.0 psi
  }
  async write(chunk: Uint8Array) {
    assert.ok(chunk.length <= 20);
    this.rx.push(chunk);
  }
  private handle(f: Frame) {
    this.received.push(f);
    const d = f.data;
    switch (f.pgn) {
      case PGN.CONNECT:
        this.emitFrame(PGN.CONNECT_REPLY, [1]);
        break;
      case PGN.CONTROLLER_STATUS:
        this.controller = 3;
        break;
      case PGN.EE_MEMORY:
        if (d[0] === 0) this.emitFrame(PGN.EE_MEMORY_REPLY, [16, d[1], d[2], ...le32(this.records.get(`${d[1]}/${d[2]}`) ?? 0x41)]);
        if (d[0] === 1) {
          this.records.set(`${d[1]}/${d[2]}`, d[3] | (d[4] << 8));
          this.emitFrame(PGN.EE_MEMORY_REPLY, [17, d[1], d[2], d[3], d[4], d[5], d[6], 0]);
        }
        if (d[0] === 2) this.emitFrame(PGN.EE_MEMORY_REPLY, [18, 0, 0, 0, 0, 0, 0, 0]);
        break;
      case PGN.VARIABLE:
        if (d[0] === 0) this.emitFrame(PGN.VARIABLE_REPLY, [16, d[1], ...le32(0x01030000 + (d[1] << 8)), 0, 0]);
        break;
      case PGN.EE_SECTOR_READ: {
        const out = [16, d[1]];
        for (let i = 0; i < 31; i++) out.push(...le32(this.records.get(`${d[1]}/${i}`) ?? i * 10));
        this.emitFrame(PGN.EE_SECTOR_REPLY, out);
        break;
      }
    }
  }
  onData(l: (b: Uint8Array) => void) {
    this.listeners.add(l);
    return () => this.listeners.delete(l);
  }
  async disconnect() {
    clearInterval(this.timer);
  }
}
const le32 = (v: number) => [v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >>> 24) & 255];
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

test('client: connect, take control, sync, manual control, save preset', async () => {
  const ecu = new FakeEcu();
  const client = new ManifoldClient(ecu, { clientId: 'abcdef01', tickMs: 50 });
  const log: LoggedFrame[] = [];
  client.onLog((f) => log.push(f));
  assert.equal(await client.start(), true);
  assert.deepEqual(log[0], { dir: 'tx', label: 'CONNECT', hex: '61 62 63 64 65 66 30 31' });
  assert.ok(log.some((f) => f.dir === 'rx' && f.label === 'CONNECT_REPLY'));
  const connect = ecu.received.find((f) => f.pgn === PGN.CONNECT)!;
  assert.equal(String.fromCharCode(...connect.data), 'abcdef01');

  await sleep(1500);
  const s = client.state;
  assert.equal(s.haveControl, true);
  assert.deepEqual(s.pressure, [1000, 1000, 800, 800]);
  assert.equal(s.versions.ecuApi, '1.3.0');
  assert.equal(s.versions.display, '1.3.3');
  assert.equal(s.serial, 'AAAAAAAAAAAA');
  assert.deepEqual(s.heightPresets?.[0], [10, 20, 30, 40]);

  await client.startManual([0, 1], Direction.UP);
  await sleep(200);
  const manual = ecu.received.filter((f) => f.pgn === PGN.MANUAL_CONTROL);
  assert.ok(manual.length >= 2, 'manual frame repeated by keep-alive');
  assert.deepEqual(Array.from(manual.at(-1)!.data), [0b0101, Direction.UP]);
  const status = ecu.received.filter((f) => f.pgn === PGN.CONTROLLER_STATUS).at(-1)!;
  assert.equal(status.data[1], ControlMode.VALVES);
  assert.equal(status.data[2], 1);

  await client.stopManual();
  assert.deepEqual(Array.from(ecu.received.filter((f) => f.pgn === PGN.MANUAL_CONTROL).at(-1)!.data), [0, 0]);

  assert.equal(await client.savePreset(1, [500, 510, 520, 530], 'height'), true);
  assert.deepEqual(client.state.heightPresets?.[1], [500, 510, 520, 530]);

  assert.equal(await client.recallPreset(1), true);
  const recall = ecu.received.filter((f) => f.pgn === PGN.CONTROLLER_STATUS).at(-1)!;
  assert.deepEqual(Array.from(recall.data.slice(1, 3)), [ControlMode.HEIGHT_PRESET, 1]);

  await client.stop();
});

test('client: moveMixed holds one direction at full speed, refuses mixed, (0, 0) closes', async () => {
  const ecu = new FakeEcu();
  const client = new ManifoldClient(ecu, { clientId: 'abcdef01', tickMs: 50 });
  assert.equal(await client.start(), true);
  await sleep(1500);
  assert.equal(client.state.haveControl, true);
  const lastManual = () => Array.from(ecu.received.filter((f) => f.pgn === PGN.MANUAL_CONTROL).at(-1)!.data);

  assert.equal(await client.moveMixed(0b0011, 0), true); // LF + RF up
  assert.deepEqual(lastManual(), [0b0101, Direction.FULL_UP]);
  const status = ecu.received.filter((f) => f.pgn === PGN.CONTROLLER_STATUS).at(-1)!;
  assert.equal(status.data[1], ControlMode.VALVES);
  assert.equal(status.data[2], 1);

  // The new set replaces the old one, it doesn't add to it.
  assert.equal(await client.moveMixed(0, 0b1100), true); // LR + RR down
  assert.deepEqual(lastManual(), [0b0101_0000, Direction.FULL_DOWN]);

  assert.equal(await client.moveMixed(0b0001, 0b0010), false);
  assert.deepEqual(lastManual(), [0b0101_0000, Direction.FULL_DOWN], 'a refused move changes nothing');

  assert.equal(await client.moveMixed(0, 0), true);
  assert.deepEqual(lastManual(), [0, 0]);
  await client.stop();
});
