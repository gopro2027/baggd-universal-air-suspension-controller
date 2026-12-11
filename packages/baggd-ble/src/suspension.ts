// Brand-agnostic pieces shared by every manifold client: the transport a client writes to, the
// live state a UI renders, and the SuspensionClient interface both clients implement.

import type { Accel, AnalogStatus, EcuFaults, EcuStatus, IoStatus } from './protocol.ts';
import type { Settings as DownSettings } from './down/protocol.ts';

/** Which manifold protocol a device speaks. */
export type Brand = '3p' | 'down';

export const BRAND_NAMES: Record<Brand, string> = {
  '3p': 'Air Lift Performance 3P/3H',
  down: 'DOWN (Airtekk)',
};

/** Minimal BLE link a client needs. See ./transports for Web Bluetooth and react-native-ble-manager. */
export interface ManifoldTransport {
  /**
   * Write bytes to the device. The 3P client sends <= 20-byte chunks; the DOWN client sends one
   * whole frame per call. The transport picks write with or without response.
   */
  write(bytes: Uint8Array): Promise<void>;
  /** Subscribe to notifications. Returns an unsubscribe function. */
  onData(listener: (bytes: Uint8Array) => void): () => void;
  disconnect(): Promise<void>;
}

/** A transport returned by a connect function, with what it found. */
export interface ConnectedTransport extends ManifoldTransport {
  name: string;
  brand: Brand;
}

export type Quad = [number, number, number, number];

/** DOWN-only state, null on 3P. */
export interface DownExtra {
  pinKnown: boolean;
  pinSet: boolean;
  /** Settings record as last read back, null until read. */
  settings: DownSettings | null;
  /** presetKnown[p] once gear p + 1 has been read from the module. */
  presetKnown: boolean[];
  /** Gear the module reports as active, 1-5, or 0 for none. */
  gear: number;
}

export interface ManifoldState {
  /** True between a successful start() and stop() (including stops caused by RX timeout). */
  connected: boolean;
  authorized: boolean | null;
  /** True once this controller is in control (3P: ECU reports source 3; DOWN: always). */
  haveControl: boolean;
  status: EcuStatus | null;
  /** 0.1 psi, LF RF LR RR */
  pressure: Quad | null;
  /** 0.1 % of travel (0-1000), LF RF LR RR */
  height: Quad | null;
  targetPressure: Quad | null;
  targetHeight: Quad | null;
  heightAD: Quad | null;
  analog: AnalogStatus | null;
  io: IoStatus | null;
  accel: Accel | null;
  faults: EcuFaults | null;
  versions: { ecuApi?: string; ecu?: string; displayApi?: string; display?: string };
  /** presets[p][corner], p = 0..4. An entry is null while that preset is unknown. */
  heightPresets: Array<Quad | null> | null;
  pressurePresets: Array<Quad | null> | null;
  display: { rotation: number; units: number; allUp: number; allDown: number; refreshRate: number; presetMode: number } | null;
  serial: string | null;
  macSuffix: string | null;
  lastFrameAt: number;
  down: DownExtra | null;
}

export function emptyState(): ManifoldState {
  return {
    connected: false,
    authorized: null,
    haveControl: false,
    status: null,
    pressure: null,
    height: null,
    targetPressure: null,
    targetHeight: null,
    heightAD: null,
    analog: null,
    io: null,
    accel: null,
    faults: null,
    versions: {},
    heightPresets: null,
    pressurePresets: null,
    display: null,
    serial: null,
    macSuffix: null,
    lastFrameAt: 0,
    down: null,
  };
}

/** What a client can show or do, so a UI can hide what a brand doesn't have. */
export interface Capabilities {
  /** Height sensors, height presets and height/pressure mode. */
  heightMode: boolean;
  faults: boolean;
  /** Firmware versions. */
  versions: boolean;
  /** Serial number and MAC suffix. */
  serial: boolean;
  /** An 8-char client ID is sent when connecting. */
  clientId: boolean;
  /** Outputs 1 and 2, controller source, motion. */
  outputs: boolean;
  lieDown: boolean;
  moduleSettings: boolean;
  pin: boolean;
}

/** One frame, labelled for a log. */
export interface LoggedFrame {
  dir: 'rx' | 'tx';
  label: string;
  hex: string;
}

export interface SuspensionClient {
  readonly brand: Brand;
  readonly capabilities: Capabilities;
  readonly state: ManifoldState;
  /** Connects the session. Resolves false if the manifold refused or never answered. */
  start(): Promise<boolean>;
  /** Stops and disconnects. Safe to call more than once. */
  stop(): Promise<void>;
  subscribe(listener: (s: ManifoldState) => void): () => void;
  onLog(listener: (f: LoggedFrame) => void): () => void;
  /**
   * Start inflating (Direction.UP) or deflating (Direction.DOWN) the given corners until
   * stopManual(). Resolves false if the command was refused.
   */
  startManual(corners: readonly number[], direction: number): Promise<boolean>;
  /** Close valves for the given corners (all corners if omitted). */
  stopManual(corners?: readonly number[]): Promise<void>;
  /** Recall preset 0-4. Resolves false if refused (DOWN: unknown gear or within the cooldown). */
  recallPreset(preset: number): Promise<boolean>;
  /** Save corner values (0.1 psi, or 0.1 % in height mode) as preset 0-4. */
  savePreset(preset: number, values: Quad): Promise<boolean>;
}

export const toHex = (bytes: ArrayLike<number>) =>
  Array.from(bytes, (b) => (b & 0xff).toString(16).padStart(2, '0')).join(' ');
