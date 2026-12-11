// Wire protocol of the "DOWN" manifold module (sold under the Airtekk name, among others).
// TypeScript port of firmware/lib/down/src/down_protocol.*; firmware/tools/gen_vectors.ts checks
// that both build the same bytes.
//
// The module is a generic transparent-UART BLE bridge: service FFF0, notifications on FFF1,
// writes (with response) on FFF2. It advertises the local name "DOWN".
//
// Every frame is   [header] [payload...] [checksum]
//   - the header byte alone sets the frame length (there is no length byte)
//   - the checksum is the sum of every earlier byte, modulo 256
//
//   header  len  direction         meaning
//   02      4    controller->mod   command: 02 cc cc cs, or 02 18 0n cs (apply gear n)
//   04      6    controller->mod   settings write (same layout as the 84 record)
//   06      8    mod->controller   live telemetry, ~every 150 ms: gear tank LF LR RR RF
//   84      6    mod->controller   settings record
//   85      7    both              slot record: slots 1-5 gear presets, slot 6 the PIN
//
// Unofficial; not affiliated with any manufacturer.

// ---------------------------------------------------------------------------------------------
// GATT
// ---------------------------------------------------------------------------------------------

export const SERVICE_UUID = '0000fff0-0000-1000-8000-00805f9b34fb';
export const NOTIFY_CHAR_UUID = '0000fff1-0000-1000-8000-00805f9b34fb';
export const WRITE_CHAR_UUID = '0000fff2-0000-1000-8000-00805f9b34fb';
/** Some modules also advertise service data under this UUID. */
export const ADV_SERVICE_DATA_UUID = '0000ffe1-0000-1000-8000-00805f9b34fb';
export const ADV_NAME = 'DOWN';

export const MAX_FRAME = 8;
export const GEAR_COUNT = 5;
export const PIN_SLOT = 6;

export const Header = {
  COMMAND: 0x02,
  SETTINGS_WRITE: 0x04,
  TELEMETRY: 0x06,
  SETTINGS: 0x84,
  SLOT: 0x85,
} as const;

/** Frame length for a header byte, 0 if the header is unknown. */
export function frameLength(header: number): number {
  switch (header) {
    case Header.COMMAND:
      return 4;
    case Header.SETTINGS_WRITE:
      return 6;
    case Header.TELEMETRY:
      return 8;
    case Header.SETTINGS:
      return 6;
    case Header.SLOT:
      return 7;
    default:
      return 0;
  }
}

/** Sum of bytes [0, len), modulo 256. */
export function checksum(bytes: ArrayLike<number>, len: number = bytes.length): number {
  let sum = 0;
  for (let i = 0; i < len; i++) sum += bytes[i] & 0xff;
  return sum & 0xff;
}

function make(body: number[]): Uint8Array {
  const out = new Uint8Array(body.length + 1);
  for (let i = 0; i < body.length; i++) out[i] = body[i] & 0xff;
  out[body.length] = checksum(out, body.length);
  return out;
}

const command = (a: number, b: number) => make([Header.COMMAND, a, b]);

// ---------------------------------------------------------------------------------------------
// Controller -> module
// ---------------------------------------------------------------------------------------------

/** Valve targets that have their own command. Each has an up code (even) and a down code (+1). */
export const Target = { LF: 0, RF: 1, LR: 2, RR: 3, FRONT: 4, REAR: 5 } as const;
export type TargetId = (typeof Target)[keyof typeof Target];

const JOG_BASE: Record<TargetId, number> = { 0: 0x0a, 1: 0x08, 2: 0x10, 3: 0x0e, 4: 0x06, 5: 0x0c };

export function jogCode(target: TargetId, up: boolean): number {
  const base = JOG_BASE[target];
  return up ? base : base + 1;
}

export function buildJog(target: TargetId, up: boolean): Uint8Array {
  const c = jogCode(target, up);
  return command(c, c);
}
/** Run stored gear n (1-5). */
export const buildApplyGear = (gear: number) => command(0x18, gear);
/** Ask for the 85 record of gear n (1-5). */
export const buildReadGear = (gear: number) => command(0xd0 + gear, 0xd0 + gear);
export const buildReadPin = () => command(0xd6, 0xd6);
export const buildReadSettings = () => command(0x5d, 0x5d);
/** Purpose not known; listed for completeness, the client never sends it. */
export const buildNormalState = () => command(0x00, 0x05);
/** Drop the car to its lowest position now. */
export const buildLieDown = () => command(0x13, 0x13);

/** Store four corner pressures (integer psi) as gear n. Note the corner order. */
export function buildSaveGear(gear: number, lf: number, lr: number, rr: number, rf: number): Uint8Array {
  return make([Header.SLOT, gear, lf, lr, rr, rf]);
}

/** Store a 4-digit PIN given as two 2-digit halves (12, 34 for "1234"). 0, 0 clears it. */
export function buildSetPin(hi: number, lo: number): Uint8Array {
  return make([Header.SLOT, PIN_SLOT, hi, lo, hi, lo]);
}

/**
 * Login frame: 85 06 12 34 hi lo cs, with the last byte as seen in practice: it is not the plain
 * checksum (12 and 34 are added in decimal). Kept for reference; the client never sends it.
 */
export function buildLogin(hi: number, lo: number): Uint8Array {
  const f = make([Header.SLOT, PIN_SLOT, 0x12, 0x34, hi, lo]);
  f[6] = (Header.SLOT + PIN_SLOT + 12 + 34 + hi + lo) & 0xff;
  return f;
}

/** Settings write: the four data bytes of an 84 record, sent under header 04. */
export function buildSettingsWrite(d: ArrayLike<number>): Uint8Array {
  return make([Header.SETTINGS_WRITE, d[0], d[1], d[2], d[3]]);
}

// ---------------------------------------------------------------------------------------------
// Module -> controller
// ---------------------------------------------------------------------------------------------

export interface Telemetry {
  /** 1-5, 0 = none (values above 5 read as none) */
  gear: number;
  /** psi */
  tank: number;
  lf: number;
  lr: number;
  rr: number;
  rf: number;
}

export interface GearRecord {
  gear: number;
  lf: number;
  lr: number;
  rr: number;
  rf: number;
}

export interface PinRecord {
  set: boolean;
  hi: number;
  lo: number;
}

export function decodeTelemetry(f: ArrayLike<number>): Telemetry {
  return { gear: f[1] <= GEAR_COUNT ? f[1] : 0, tank: f[2], lf: f[3], lr: f[4], rr: f[5], rf: f[6] };
}

export function decodeGear(f: ArrayLike<number>): GearRecord {
  return { gear: f[1], lf: f[2], lr: f[3], rr: f[4], rf: f[5] };
}

export function decodePin(f: ArrayLike<number>): PinRecord {
  const hi = f[2];
  const lo = f[3];
  return { hi, lo, set: !(hi === 0 && lo === 0) };
}

export const isPinRecord = (f: ArrayLike<number>) => f[0] === Header.SLOT && f[1] === PIN_SLOT;
export const isGearRecord = (f: ArrayLike<number>) => f[0] === Header.SLOT && f[1] >= 1 && f[1] <= GEAR_COUNT;

// ---------------------------------------------------------------------------------------------
// Settings record (84 from the module, 04 to it)
// ---------------------------------------------------------------------------------------------
//
//   d[0]: ignition: bit 0 = enable flag, bits 1+ = gear to enter when the ignition comes on
//   d[1]: unknown, copied back unchanged
//   d[2]: gear enable mask, bit g for gear g (1-5)
//   d[3]: bit 2 = drop the car when the ignition turns off; other bits copied unchanged
//
// UNVERIFIED: a 0 bit is taken to mean "on" and a 1 bit "off"; not yet confirmed on a module.
// Every flag goes through flagOn()/flagBit(), so flipping the polarity is one change.

export type SettingsBytes = [number, number, number, number];

const flagOn = (bit: number) => bit === 0;
const flagBit = (on: boolean) => (on ? 0 : 1);

/** Plain-data view of a settings record (safe to structuredClone). */
export interface Settings {
  raw: SettingsBytes;
  ignitionEnabled: boolean;
  ignitionGear: number;
  /** gearEnabled[g - 1] for gear g */
  gearEnabled: boolean[];
  dropOnIgnitionOff: boolean;
}

export function settingsFromBytes(d: ArrayLike<number>): Settings {
  const raw: SettingsBytes = [d[0] & 0xff, d[1] & 0xff, d[2] & 0xff, d[3] & 0xff];
  return {
    raw,
    ignitionEnabled: flagOn(raw[0] & 1),
    ignitionGear: Math.min(6, raw[0] >> 1),
    gearEnabled: Array.from({ length: GEAR_COUNT }, (_, i) => flagOn((raw[2] >> (i + 1)) & 1)),
    dropOnIgnitionOff: flagOn((raw[3] >> 2) & 1),
  };
}

/** Settings record from an 84 frame. */
export const decodeSettings = (f: ArrayLike<number>) => settingsFromBytes([f[1], f[2], f[3], f[4]]);

export function withIgnition(raw: SettingsBytes, enabled: boolean, gear: number): SettingsBytes {
  return [((gear << 1) | flagBit(enabled)) & 0xff, raw[1], raw[2], raw[3]];
}

export function withGearEnabled(raw: SettingsBytes, gear: number, on: boolean): SettingsBytes {
  return [raw[0], raw[1], ((raw[2] & ~(1 << gear)) | (flagBit(on) << gear)) & 0xff, raw[3]];
}

export function withDropOnIgnitionOff(raw: SettingsBytes, on: boolean): SettingsBytes {
  return [raw[0], raw[1], raw[2], ((raw[3] & ~0x04) | (flagBit(on) << 2)) & 0xff];
}

// ---------------------------------------------------------------------------------------------
// Stream parser
// ---------------------------------------------------------------------------------------------

/**
 * Splits a byte stream into frames. Several frames may arrive in one notification, or one frame
 * across two. An unknown header or a bad checksum drops one byte and resyncs.
 */
export class FrameParser {
  private buf: number[] = [];
  /** Bytes dropped while resyncing. */
  errors = 0;

  private readonly onFrame: (frame: Uint8Array) => void;

  constructor(onFrame: (frame: Uint8Array) => void) {
    this.onFrame = onFrame;
  }

  push(chunk: ArrayLike<number>): void {
    for (let i = 0; i < chunk.length; i++) this.buf.push(chunk[i] & 0xff);
    this.drain();
  }

  reset(): void {
    this.buf = [];
  }

  private drain() {
    while (this.buf.length > 0) {
      const len = frameLength(this.buf[0]);
      if (len === 0) {
        this.buf.shift();
        this.errors++;
        continue;
      }
      if (this.buf.length < len) return;
      if (checksum(this.buf, len - 1) !== this.buf[len - 1]) {
        this.buf.shift();
        this.errors++;
        continue;
      }
      const frame = Uint8Array.from(this.buf.slice(0, len));
      this.buf.splice(0, len);
      this.onFrame(frame);
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Frame log labels
// ---------------------------------------------------------------------------------------------

const TARGET_NAMES = ['LF', 'RF', 'LR', 'RR', 'FRONT', 'REAR'];

/** Short human-readable name for a frame, for logs. */
export function describeFrame(f: ArrayLike<number>): string {
  switch (f[0]) {
    case Header.COMMAND: {
      const a = f[1];
      const b = f[2];
      if (a === 0x18) return `APPLY GEAR ${b}`;
      if (a === b && a >= 0xd1 && a <= 0xd5) return `READ GEAR ${a - 0xd0}`;
      if (a === 0xd6 && b === 0xd6) return 'READ PIN';
      if (a === 0x5d && b === 0x5d) return 'READ SETTINGS';
      if (a === 0x13 && b === 0x13) return 'LIE DOWN';
      if (a === 0x00 && b === 0x05) return 'NORMAL STATE';
      if (a === b && a >= 0x06 && a <= 0x11) {
        const t = TARGET_NAMES.findIndex((_, i) => JOG_BASE[i as TargetId] === (a & ~1));
        return `JOG ${t >= 0 ? TARGET_NAMES[t] : '?'} ${(a & 1) === 0 ? 'UP' : 'DOWN'}`;
      }
      return 'COMMAND';
    }
    case Header.SETTINGS_WRITE:
      return 'SETTINGS WRITE';
    case Header.TELEMETRY:
      return 'TELEMETRY';
    case Header.SETTINGS:
      return 'SETTINGS';
    case Header.SLOT:
      return f[1] === PIN_SLOT ? 'PIN' : `GEAR ${f[1]}`;
    default:
      return 'UNKNOWN';
  }
}
