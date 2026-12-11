// BLE protocol spoken by Air Lift Performance 3P/3H manifolds: framing, constants, encoders and
// decoders. Unofficial; not affiliated with Air Lift Company.

// ---------------------------------------------------------------------------------------------
// GATT (Microchip RN4020 "MLDP" transparent UART service)
// ---------------------------------------------------------------------------------------------

export const MLDP_SERVICE_UUID = '00035b03-58e6-07dd-021a-08123a000300';
/** Data characteristic: notify (ECU -> phone) and write-without-response (phone -> ECU). */
export const MLDP_DATA_CHAR_UUID = '00035b03-58e6-07dd-021a-08123a000301';
/** Control characteristic. Notifications are enabled on it; it carries no protocol traffic. */
export const MLDP_CONTROL_CHAR_UUID = '00035b03-58e6-07dd-021a-08123a0003ff';
/** Outgoing frames are split into writes of at most this many bytes. */
export const BLE_CHUNK_SIZE = 20;

// ---------------------------------------------------------------------------------------------
// Framing
// ---------------------------------------------------------------------------------------------

export const SYNC = [0xaa, 0x55, 0xaa, 0x56] as const;
export const MESSAGE_ID = 0x18; // 24, constant in every frame
export const SOURCE_ECU = 0; // frames from the manifold ECU (the only source a controller needs to accept)
export const SOURCE_PCC = 2;
export const SOURCE_PHONE = 3; // source address used by phone/handheld controllers

/** CAN-style Parameter Group Numbers carried in each frame. */
export const PGN = {
  EE_SECTOR_READ: 10000, // 0x2710  phone -> ECU
  EE_SECTOR_REPLY: 10013, // 0x271D  ECU -> phone (large frame)
  CONNECT: 20000, // 0x4E20  phone -> ECU
  CONNECT_REPLY: 20013, // 0x4E2D  ECU -> phone
  ECU_FAULT: 65280, // 0xFF00
  ECU_STATUS: 65300, // 0xFF14
  SPRING_PRESSURE: 65301, // 0xFF15
  SPRING_HEIGHT: 65302, // 0xFF16
  ANALOG_STATUS: 65303, // 0xFF17
  IO_STATUS: 65304, // 0xFF18
  TARGET_HEIGHT: 65305, // 0xFF19
  TARGET_PRESSURE: 65306, // 0xFF1A
  ACCEL: 65307, // 0xFF1B
  SPRING_HEIGHT_AD: 65308, // 0xFF1C
  CONTROLLER_STATUS: 65400, // 0xFF78  phone -> ECU (5 data bytes)
  PRESSURE_CONTROL: 65401, // 0xFF79  unused by this client
  HEIGHT_CONTROL: 65402, // 0xFF7A  unused by this client
  DIRECT_CONTROL: 65403, // 0xFF7B  unused by this client
  MANUAL_CONTROL: 65404, // 0xFF7C  phone -> ECU (2 data bytes)
  EE_MEMORY: 65500, // 0xFFDC  phone -> ECU  record read/write/commit
  EE_MEMORY_REPLY: 65513, // 0xFFE9
  VARIABLE: 65520, // 0xFFF0  phone -> ECU  live variable read/write
  VARIABLE_REPLY: 65533, // 0xFFFD
} as const;

/** `action` byte used in EE_MEMORY / VARIABLE / EE_SECTOR requests and replies. */
export const ACTION = {
  READ: 0,
  WRITE: 1,
  COMMIT_FLASH: 2,
  READ_OK: 16,
  WRITE_OK: 17,
  COMMIT_OK: 18,
} as const;

export interface Frame {
  pgn: number;
  sourceId: number;
  data: Uint8Array;
}

/** Builds one complete frame: AA 55 AA 56 | 18 pgnLo pgnHi src len | data[len] | checksum. */
export function encodeFrame(pgn: number, data: ArrayLike<number>, sourceId: number = SOURCE_PHONE): Uint8Array {
  const len = data.length;
  const out = new Uint8Array(4 + 5 + len + 1);
  out.set(SYNC, 0);
  out[4] = MESSAGE_ID;
  out[5] = pgn & 0xff;
  out[6] = (pgn >> 8) & 0xff;
  out[7] = sourceId & 0xff;
  out[8] = len & 0xff;
  for (let i = 0; i < len; i++) out[9 + i] = data[i] & 0xff;
  out[9 + len] = checksum(out, 4, 9 + len);
  return out;
}

/** One's complement of the 8-bit sum of bytes [from, to). Covers messageId..last data byte. */
export function checksum(bytes: ArrayLike<number>, from: number, to: number): number {
  let sum = 0;
  for (let i = from; i < to; i++) sum += bytes[i] & 0xff;
  return ~sum & 0xff;
}

/**
 * Streaming de-framer. Feed it raw notification
 * payloads in arrival order; frames can be split across (or packed into) notifications.
 */
export class FrameParser {
  private sync = 0;
  private state: 'sync' | 'header' | 'data' = 'sync';
  private buf = new Uint8Array(2048);
  private count = 0;

  /** Frames that failed header or checksum validation. */
  errors = 0;

  private readonly onFrame: (frame: Frame) => void;
  private readonly acceptSource: number | null;

  /**
   * @param acceptSource only frames from this source address are accepted (default
   *   SOURCE_ECU). Pass null to accept any source, e.g. when decoding sniffed phone traffic.
   */
  constructor(onFrame: (frame: Frame) => void, acceptSource: number | null = SOURCE_ECU) {
    this.onFrame = onFrame;
    this.acceptSource = acceptSource;
  }

  push(chunk: ArrayLike<number>): void {
    for (let i = 0; i < chunk.length; i++) this.pushByte(chunk[i] & 0xff);
  }

  private pushByte(b: number): void {
    // The sync pattern restarts the parser wherever it appears, even mid-frame.
    this.sync = ((this.sync << 8) | b) >>> 0;
    if (this.sync === 0xaa55aa56) {
      this.state = 'header';
      this.count = 0;
    }
    if (this.state === 'sync') return;

    // buf[0] = 0x56 (last sync byte), [1] messageId, [2] pgnLo, [3] pgnHi, [4] src, [5] len,
    // [6..6+len) data, [6+len] checksum.
    this.buf[this.count++] = b;
    if (this.state === 'header') {
      if (this.count < 6) return;
      if (this.buf[1] === MESSAGE_ID && (this.acceptSource === null || this.buf[4] === this.acceptSource)) {
        this.state = 'data';
      } else {
        this.errors++;
        this.state = 'sync';
      }
      return;
    }

    const len = this.buf[5];
    if (this.count < len + 7) return;
    const end = len + 6;
    if (checksum(this.buf, 1, end) === this.buf[end]) {
      this.onFrame({
        pgn: this.buf[2] | (this.buf[3] << 8),
        sourceId: this.buf[4],
        data: this.buf.slice(6, end),
      });
    } else {
      this.errors++;
    }
    this.state = 'sync';
  }
}

// ---------------------------------------------------------------------------------------------
// Enums (ordinal values as sent on the wire)
// ---------------------------------------------------------------------------------------------

/** ECU control mode, as carried in the mode bytes of ECU_STATUS and CONTROLLER_STATUS. */
export const ControlMode = {
  HEIGHT_PRESET: 0,
  HEIGHT_HOLD: 1,
  PRESSURE_PRESET: 2,
  PRESSURE_HOLD: 3,
  DIRECT: 4,
  VALVES: 5,
  CAL_LIMITS: 6,
  CAL_PRESSURE: 7,
  CAL_HEIGHT: 8,
  CAL_FACTORY: 9,
  CAL_ACCEL: 10,
  STARTUP: 11,
  CAL_HEIGHT_MANUAL: 12,
  DEMO: 13,
  CAL_LEAK: 14,
  CAL_PRESSURE_MANUAL: 15,
  CAL_BUSY: 16,
  FAULTED: 17,
} as const;

/** Corner index used everywhere (pressure/height arrays, manual spring bits, presets). */
export const Corner = { LF: 0, RF: 1, LR: 2, RR: 3 } as const;

/** Direction byte of MANUAL_CONTROL. */
export const Direction = { NONE: 0, UP: 1, DOWN: 2, FULL_UP: 3, FULL_DOWN: 4 } as const;

/** Status byte values sent in CONTROLLER_STATUS. */
export const UiStatus = { NOT_CONNECTED: 0, CONNECTED: 16 } as const;

// ---------------------------------------------------------------------------------------------
// Phone -> ECU message builders (each returns a complete frame)
// ---------------------------------------------------------------------------------------------

export interface ControllerStatus {
  /** 0 until the first ECU_STATUS frame is received, then 16. */
  status: number;
  controlMode: number;
  /** For PRESET_* modes: preset index 0-4. For MANUAL_CONTROL: 1 while a valve is open, else 0. */
  modeParam: number;
  /** Increment to make the ECU act on a new command (e.g. recalling the same preset again). */
  commandSeq: number;
  /** 2-bit field. The settings screen writes 0/1. */
  compressorDisabled?: number;
  /** 2-bit field. The settings screen writes 0 (auto), 1 or 2. */
  compressorForceOn?: number;
}

/** PGN 65400. Sent every ~250 ms as a keep-alive and to issue mode changes. */
export function buildControllerStatus(s: ControllerStatus): Uint8Array {
  if (s.controlMode === ControlMode.CAL_BUSY) {
    return encodeFrame(PGN.CONTROLLER_STATUS, [0xff, 0xff, 0xff, 0xff, 0xff]);
  }
  const comp = ((s.compressorDisabled ?? 0) & 0x03) | (((s.compressorForceOn ?? 0) << 2) & 0x0c);
  return encodeFrame(PGN.CONTROLLER_STATUS, [s.status, s.controlMode, s.modeParam, s.commandSeq, comp]);
}

/**
 * PGN 65404. springs: which corners [LF, RF, LR, RR] have their valve active (0/1).
 * direction: Direction.* (UP/DOWN while a button is held).
 */
export function buildManualControl(springs: readonly number[], direction: number): Uint8Array {
  const bits =
    (springs[0] & 3) | ((springs[1] & 3) << 2) | ((springs[2] & 3) << 4) | ((springs[3] & 3) << 6);
  return encodeFrame(PGN.MANUAL_CONTROL, [bits, direction]);
}

/**
 * PGN 20000. Carries an 8-byte ASCII client ID; any stable ID works (we use 8 hex chars).
 * The manifold answers with CONNECT_REPLY.
 */
export function buildConnect(clientId: ArrayLike<number>): Uint8Array {
  const data = new Array<number>(8).fill(0);
  for (let i = 0; i < 8 && i < clientId.length; i++) data[i] = clientId[i];
  return encodeFrame(PGN.CONNECT, data);
}

/** PGN 65520 action 0. Reads a 32-bit live variable (0-3 are version numbers). */
export function buildGetVariable(variableId: number): Uint8Array {
  return encodeFrame(PGN.VARIABLE, [ACTION.READ, variableId, 0, 0, 0, 0, 0, 0]);
}

/** PGN 65520 action 1. Writes an 8-bit live variable (e.g. id 144 = height sensor raw A/D mode). */
export function buildSetVariable(variableId: number, value: number): Uint8Array {
  return encodeFrame(PGN.VARIABLE, [ACTION.WRITE, variableId, value & 0xff, 0, 0, 0, 0, 0]);
}

/** PGN 65500 action 0. Reads one 32-bit EEPROM record value. */
export function buildGetRecord(recordId: number, variableId: number): Uint8Array {
  return encodeFrame(PGN.EE_MEMORY, [ACTION.READ, recordId, variableId, 0, 0, 0, 0, 0]);
}

/**
 * PGN 65500 action 1. Writes one EEPROM record value (in RAM; follow with buildCommitFlash()).
 * Sends plain little-endian. The ESP32 firmware has an option to send byte 6 as (value >> 14) &
 * 0xFF, the encoding existing controllers use; it only differs for values >= 16384.
 */
export function buildWriteRecord(recordId: number, variableId: number, value: number): Uint8Array {
  return encodeFrame(PGN.EE_MEMORY, [
    ACTION.WRITE,
    recordId,
    variableId,
    value & 0xff,
    (value >>> 8) & 0xff,
    (value >>> 16) & 0xff,
    (value >>> 24) & 0xff,
    0xff,
  ]);
}

/** PGN 65500 action 2. Persists previously written records to flash. Reply action = 18. */
export function buildCommitFlash(): Uint8Array {
  return encodeFrame(PGN.EE_MEMORY, [ACTION.COMMIT_FLASH, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff]);
}

/** PGN 10000 action 0. Reads a whole EEPROM record (31 x u32) in one large reply. */
export function buildGetSector(recordId: number): Uint8Array {
  return encodeFrame(PGN.EE_SECTOR_READ, [ACTION.READ, recordId, 0, 0, 0, 0, 0, 0]);
}

// ---------------------------------------------------------------------------------------------
// ECU -> phone decoders
// ---------------------------------------------------------------------------------------------

const u16 = (d: Uint8Array, i: number) => d[i] | (d[i + 1] << 8);
const u32 = (d: Uint8Array, i: number) => (d[i] | (d[i + 1] << 8) | (d[i + 2] << 16) | (d[i + 3] << 24)) >>> 0;
const quad = (d: Uint8Array) => [u16(d, 0), u16(d, 2), u16(d, 4), u16(d, 6)] as [number, number, number, number];
const bits = (byte: number, n: number) => Array.from({ length: n }, (_, i) => (byte >> i) & 1);

export interface EcuStatus {
  /** 2-bit CAN state fields: 0 = off, 1 = on, 2 = error, 3 = invalid. */
  okState: number;
  pressureState: number;
  pcState: number;
  activeMode: number;
  modeStep: number;
  controlMode: number;
  modeParam: number;
  /** Source address that currently has control. 3 = us (phone). */
  controlSource: number;
  ecuSeq: number;
  demoMode: boolean;
}

export function decodeEcuStatus(d: Uint8Array): EcuStatus {
  return {
    okState: d[0] & 3,
    pressureState: (d[0] >> 2) & 3,
    pcState: (d[0] >> 4) & 3,
    activeMode: d[1],
    modeStep: d[2],
    controlMode: d[3],
    modeParam: d[4],
    controlSource: d[5],
    ecuSeq: d[6],
    demoMode: (d[7] & 1) > 0,
  };
}

/** Units: 0.1 psi. Order LF, RF, LR, RR. */
export const decodeSpringPressure = quad;
/** Units: 0.1 % of calibrated travel (0-1000). Order LF, RF, LR, RR. */
export const decodeSpringHeight = quad;
export const decodeTargetHeight = quad;
export const decodeTargetPressure = quad;
/** Raw height sensor A/D counts (only meaningful after setVariable(144, 1)). */
export const decodeSpringHeightAD = quad;

export interface AnalogStatus {
  /** 0.1 psi */
  tank: number;
  ext5vSense: number;
  pcbTemperature: number;
  input1: number;
}

export function decodeAnalogStatus(d: Uint8Array): AnalogStatus {
  return { tank: u16(d, 0), ext5vSense: u16(d, 2), pcbTemperature: u16(d, 4), input1: u16(d, 6) };
}

export interface IoStatus {
  outputs: [boolean, boolean];
  raw: Uint8Array;
}

export function decodeIoStatus(d: Uint8Array): IoStatus {
  return { outputs: [(d[3] & 3) === 1, ((d[3] >> 2) & 3) === 1], raw: d };
}

export interface Accel {
  x: number;
  y: number;
  z: number;
  /** 0/1, or 255 if error/unavailable */
  isMoving: number;
  isAccelerating: number;
}

export function decodeAccel(d: Uint8Array): Accel {
  const tri = (v: number) => (v === 1 ? 1 : v === 0 ? 0 : 255);
  return { x: u16(d, 0), y: u16(d, 2), z: u16(d, 4), isMoving: tri(d[6] & 3), isAccelerating: tri((d[6] >> 2) & 3) };
}

export interface EcuFaults {
  heightSensorLimit: number[];
  heightSensorNotPresent: number[];
  pressureSensor: number[]; // 4 springs + tank
  factoryCal: number;
  heightLimitCal: number;
  pressureCal: number;
  heightCal: number;
  accelCal: number;
  compressorFreeze: number;
  compressorOverrun: number;
  tankPressureLow: number;
  invalidMount: number;
  highVoltage: number;
  lowVoltage: number;
  ecuOverTemp: number;
  valve: number[];
  heightSensorRange: number[];
  leakDetect: number[];
  btFault: number;
  minHeight: number;
  versionFault: number;
}

export function decodeFaults(d: Uint8Array): EcuFaults {
  const b2 = bits(d[2], 5);
  const b3 = bits(d[3], 3);
  const b4 = bits(d[4], 4);
  const b7 = bits(d[7], 7);
  return {
    heightSensorLimit: bits(d[0], 4),
    heightSensorNotPresent: bits(d[0] >> 4, 4),
    pressureSensor: bits(d[1], 5),
    factoryCal: b2[0],
    heightLimitCal: b2[1],
    pressureCal: b2[2],
    heightCal: b2[3],
    accelCal: b2[4],
    compressorFreeze: b3[0],
    compressorOverrun: b3[1],
    tankPressureLow: b3[2],
    invalidMount: b4[0],
    highVoltage: b4[1],
    lowVoltage: b4[2],
    ecuOverTemp: b4[3],
    valve: bits(d[5], 6),
    heightSensorRange: bits(d[6], 4),
    leakDetect: b7.slice(0, 4),
    btFault: b7[4],
    minHeight: b7[5],
    versionFault: b7[6],
  };
}

export interface RecordReply {
  action: number;
  recordId: number;
  variableId: number;
  value: number;
}

export function decodeRecordReply(d: Uint8Array): RecordReply {
  return { action: d[0], recordId: d[1], variableId: d[2], value: u32(d, 3) };
}

export interface VariableReply {
  action: number;
  variableId: number;
  value: number;
}

export function decodeVariableReply(d: Uint8Array): VariableReply {
  return { action: d[0], variableId: d[1], value: u32(d, 2) };
}

export interface SectorReply {
  action: number;
  recordId: number;
  /** values[i] is the value of variable i in this record (31 entries). */
  values: number[];
}

export function decodeSectorReply(d: Uint8Array): SectorReply {
  const values: number[] = [];
  for (let i = 0; i < 31 && 2 + i * 4 + 3 < d.length; i++) values.push(u32(d, 2 + i * 4));
  return { action: d[0], recordId: d[1], values };
}

/** Versions are packed major.minor.patch in the top three bytes of a u32. */
export function decodeVersion(value: number): string {
  return `${(value >>> 24) & 0xff}.${(value >>> 16) & 0xff}.${(value >>> 8) & 0xff}`;
}

/** Live variables readable with buildGetVariable(). */
export const Variable = {
  ECU_API_VERSION: 0, // 1.3.x on known manifolds
  ECU_FIRMWARE_VERSION: 1,
  DISPLAY_API_VERSION: 2,
  DISPLAY_FIRMWARE_VERSION: 3,
  HEIGHT_SENSOR_AD_MODE: 144, // write 1 to stream raw A/D on SPRING_HEIGHT_AD
} as const;

/** EEPROM records / sectors this client reads and writes. [recordId, variableId] pairs. */
export const Record = {
  /** Sector 6: height presets. Preset p (0-4), corner c -> variable 1 + p*4 + c. */
  HEIGHT_PRESETS: 6,
  /** Sector 8: pressure presets (0.1 psi). Same layout as HEIGHT_PRESETS. */
  PRESSURE_PRESETS: 8,
  /** Sector 12: display settings, see DisplaySetting. */
  DISPLAY: 12,
  SERIAL_NUMBER: 18, // variables 1-12, one ASCII char each
  MAC_SUFFIX: 18, // variables 17-20, one ASCII char each
} as const;

export const DisplaySetting = { ROTATION: 6, UNITS: 7, ALL_UP: 8, ALL_DOWN: 9, REFRESH_RATE: 10, PRESET_MODE: 12 } as const;

export function presetVariableId(preset: number, corner: number): number {
  return 1 + preset * 4 + corner;
}

export const PSI_TO_BAR = 0.0689475729;
