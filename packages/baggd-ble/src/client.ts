// Transport-agnostic manifold session: authorisation, keep-alive loop, request/response helpers
// and a live state model.

import {
  ACTION,
  BLE_CHUNK_SIZE,
  ControlMode,
  Direction,
  DisplaySetting,
  FrameParser,
  PGN,
  Record,
  UiStatus,
  Variable,
  buildCommitFlash,
  buildConnect,
  buildControllerStatus,
  buildGetRecord,
  buildGetSector,
  buildGetVariable,
  buildManualControl,
  buildSetVariable,
  buildWriteRecord,
  decodeAccel,
  decodeAnalogStatus,
  decodeEcuStatus,
  decodeFaults,
  decodeIoStatus,
  decodeRecordReply,
  decodeSectorReply,
  decodeSpringHeight,
  decodeSpringHeightAD,
  decodeSpringPressure,
  decodeTargetHeight,
  decodeTargetPressure,
  decodeVariableReply,
  decodeVersion,
  presetVariableId,
} from './protocol.ts';
import type { Frame } from './protocol.ts';
import { emptyState, toHex } from './suspension.ts';
import type {
  Capabilities,
  LoggedFrame,
  ManifoldState,
  ManifoldTransport,
  Quad,
  SuspensionClient,
} from './suspension.ts';

export type { ManifoldState, ManifoldTransport, Quad } from './suspension.ts';

const PGN_NAMES: { [pgn: number]: string } = Object.fromEntries(Object.entries(PGN).map(([k, v]) => [v, k]));

/** PGN name for a frame number, e.g. "SPRING_PRESSURE". */
export const pgnName = (pgn: number) => PGN_NAMES[pgn] ?? String(pgn);

export interface ManifoldClientOptions {
  /** 8 bytes sent in the CONNECT frame. Keep it stable so the manifold recognises this client. */
  clientId: string | Uint8Array;
  /** Keep-alive period. Default 250 ms. */
  tickMs?: number;
  /** Per-attempt reply timeout. Default 550 ms, with 3 attempts. */
  replyTimeoutMs?: number;
  retries?: number;
  /** Read presets, settings, versions and serial after taking control. Default true. */
  autoSync?: boolean;
  /** Disconnect when nothing is received for this long. Default ~4 s. */
  rxTimeoutMs?: number;
  log?: (msg: string) => void;
}

type Pending = { match: (f: Frame) => boolean; resolve: (f: Frame) => void };

/** Client for Air Lift Performance 3P/3H compatible manifolds. */
export class ManifoldClient implements SuspensionClient {
  readonly brand = '3p' as const;
  readonly capabilities: Capabilities = {
    heightMode: true,
    faults: true,
    versions: true,
    serial: true,
    clientId: true,
    outputs: true,
    lieDown: false,
    moduleSettings: false,
    pin: false,
  };
  readonly state: ManifoldState = emptyState();

  // Status byte for CONTROLLER_STATUS
  private ui = {
    status: UiStatus.NOT_CONNECTED as number,
    controlMode: 255,
    modeParam: 255,
    commandSeq: 0,
    compressorDisabled: 0,
    compressorForceOn: 0,
  };
  private springs: Quad = [0, 0, 0, 0];
  private direction: number = Direction.NONE;
  private phase: 'sync' | 'status' | 'control' = 'sync';

  private readonly parser: FrameParser;
  private readonly listeners = new Set<(s: ManifoldState) => void>();
  private readonly frameListeners = new Set<(f: Frame) => void>();
  private readonly logListeners = new Set<(f: LoggedFrame) => void>();
  private pending: Pending[] = [];
  private writeChain: Promise<void> = Promise.resolve();
  private requestChain: Promise<unknown> = Promise.resolve();
  private unsubscribe: (() => void) | null = null;
  private timer: ReturnType<typeof setInterval> | null = null;
  private syncing = false;
  private stopped = false;
  private opts: Required<Omit<ManifoldClientOptions, 'log'>> & { log: (m: string) => void };

  private readonly transport: ManifoldTransport;

  constructor(transport: ManifoldTransport, options: ManifoldClientOptions) {
    this.transport = transport;
    this.opts = {
      tickMs: 250,
      replyTimeoutMs: 550,
      retries: 3,
      autoSync: true,
      rxTimeoutMs: 4000,
      log: () => {},
      ...options,
    };
    this.parser = new FrameParser((f) => this.handleFrame(f));
  }

  // ------------------------------------------------------------------ lifecycle

  /** Subscribes to notifications, authorises, and starts the 250 ms keep-alive loop. */
  async start(): Promise<boolean> {
    this.unsubscribe = this.transport.onData((b) => this.parser.push(b));
    const id = typeof this.opts.clientId === 'string' ? asciiBytes(this.opts.clientId) : this.opts.clientId;
    const reply = await this.request(buildConnect(id), (f) => f.pgn === PGN.CONNECT_REPLY);
    this.state.authorized = reply ? reply.data[0] === 1 : false;
    this.emit();
    if (!this.state.authorized) {
      this.opts.log(reply ? 'ECU rejected CONNECT (not authorised)' : 'No CONNECT reply');
      return false;
    }
    this.state.lastFrameAt = Date.now();
    this.state.connected = true;
    this.emit();
    this.timer = setInterval(() => this.tick(), this.opts.tickMs);
    return true;
  }

  /** Stops the loop and disconnects. Safe to call more than once. */
  async stop(): Promise<void> {
    if (this.stopped) return;
    this.stopped = true;
    if (this.timer) clearInterval(this.timer);
    this.timer = null;
    this.unsubscribe?.();
    this.unsubscribe = null;
    this.state.connected = false;
    this.state.haveControl = false;
    this.emit();
    await this.transport.disconnect();
  }

  subscribe(listener: (s: ManifoldState) => void): () => void {
    this.listeners.add(listener);
    listener(this.state);
    return () => this.listeners.delete(listener);
  }

  /** Raw decoded frames, for logging / protocol exploration. */
  onFrame(listener: (f: Frame) => void): () => void {
    this.frameListeners.add(listener);
    return () => this.frameListeners.delete(listener);
  }

  /** Received and sent frames, labelled by PGN name. */
  onLog(listener: (f: LoggedFrame) => void): () => void {
    this.logListeners.add(listener);
    return () => this.logListeners.delete(listener);
  }

  // ------------------------------------------------------------------ control API

  /** Recall preset 0-4 (5 preset slots). Uses pressure or height presets per ECU mode. */
  async recallPreset(preset: number): Promise<boolean> {
    this.ui.controlMode = this.isPressureMode() ? ControlMode.PRESSURE_PRESET : ControlMode.HEIGHT_PRESET;
    this.ui.modeParam = preset;
    this.bumpSequence();
    await this.sendStatus();
    return true;
  }

  /**
   * Start inflating (Direction.UP) or deflating (Direction.DOWN) the given corners. The keep-alive
   * loop repeats the command until stopManual(), like holding a button.
   */
  async startManual(corners: readonly number[], direction: number): Promise<boolean> {
    for (const c of corners) this.springs[c] = 1;
    this.direction = direction;
    // Set the mode param first so the next keep-alive already carries it.
    const enteringManual = this.ui.controlMode !== ControlMode.VALVES;
    this.ui.controlMode = ControlMode.VALVES;
    this.ui.modeParam = 1;
    if (enteringManual) {
      this.bumpSequence();
      await this.sendStatus();
    }
    await this.sendManual();
    return true;
  }

  /** Close valves for the given corners (all corners if omitted). */
  async stopManual(corners: readonly number[] = [0, 1, 2, 3]): Promise<void> {
    for (const c of corners) this.springs[c] = 0;
    this.ui.controlMode = ControlMode.VALVES;
    if (this.springs.every((s) => s === 0)) {
      this.ui.modeParam = 0;
      this.direction = Direction.NONE;
    }
    await this.sendManual();
  }

  /**
   * Hold `upMask` corners open upward or `downMask` corners open downward (bit masks, LF RF LR RR =
   * bits 0-3) until called again. Replaces the whole open set; (0, 0) closes everything. Uses
   * FULL_UP / FULL_DOWN so the valves stay open for the whole move. A 3P has one direction at a
   * time, so asking for both returns false and changes nothing. Used by dances and phone presets;
   * the touch buttons and game controllers keep going through ManualArbiter.
   */
  async moveMixed(upMask: number, downMask: number): Promise<boolean> {
    const up = upMask & 0xf;
    const down = downMask & 0xf;
    if (up && down) return false;
    if (!(up | down)) {
      await this.stopManual();
      return true;
    }
    const mask = up || down;
    this.springs = [mask & 1, (mask >> 1) & 1, (mask >> 2) & 1, (mask >> 3) & 1];
    this.direction = up ? Direction.FULL_UP : Direction.FULL_DOWN;
    const enteringManual = this.ui.controlMode !== ControlMode.VALVES;
    this.ui.controlMode = ControlMode.VALVES;
    this.ui.modeParam = 1;
    if (enteringManual) {
      this.bumpSequence();
      await this.sendStatus();
    }
    await this.sendManual();
    return true;
  }

  /** forceOn: 0 = automatic, 1/2 as used by the compressor settings screen. */
  setCompressor(disabled: number, forceOn: number): Promise<void> {
    this.ui.compressorDisabled = disabled;
    this.ui.compressorForceOn = forceOn;
    return this.sendStatus();
  }

  /** Save the 4 corner values into preset 0-4 (height in 0.1 %, pressure in 0.1 psi). */
  async savePreset(preset: number, values: Quad, kind: 'height' | 'pressure' = this.isPressureMode() ? 'pressure' : 'height'): Promise<boolean> {
    const record = kind === 'pressure' ? Record.PRESSURE_PRESETS : Record.HEIGHT_PRESETS;
    for (let c = 0; c < 4; c++) {
      if (!(await this.writeRecord(record, presetVariableId(preset, c), values[c]))) return false;
    }
    if (!(await this.commitFlash())) return false;
    await this.syncPresets();
    return true;
  }

  // ------------------------------------------------------------------ request/response

  async getVariable(variableId: number): Promise<number | null> {
    const f = await this.request(buildGetVariable(variableId), (f) => {
      if (f.pgn !== PGN.VARIABLE_REPLY) return false;
      const r = decodeVariableReply(f.data);
      return r.variableId === variableId && r.action === ACTION.READ_OK;
    });
    return f ? decodeVariableReply(f.data).value : null;
  }

  async setVariable(variableId: number, value: number): Promise<boolean> {
    const f = await this.request(buildSetVariable(variableId, value), (f) => {
      if (f.pgn !== PGN.VARIABLE_REPLY) return false;
      const r = decodeVariableReply(f.data);
      return r.variableId === variableId && r.value === value && r.action === ACTION.WRITE_OK;
    });
    return f !== null;
  }

  async getRecord(recordId: number, variableId: number): Promise<number | null> {
    const f = await this.request(buildGetRecord(recordId, variableId), (f) => {
      if (f.pgn !== PGN.EE_MEMORY_REPLY) return false;
      const r = decodeRecordReply(f.data);
      return r.recordId === recordId && r.variableId === variableId && r.action === ACTION.READ_OK;
    });
    return f ? decodeRecordReply(f.data).value : null;
  }

  async writeRecord(recordId: number, variableId: number, value: number): Promise<boolean> {
    const f = await this.request(buildWriteRecord(recordId, variableId, value), (f) => {
      if (f.pgn !== PGN.EE_MEMORY_REPLY) return false;
      const r = decodeRecordReply(f.data);
      return r.recordId === recordId && r.variableId === variableId && r.action === ACTION.WRITE_OK;
    });
    return f !== null;
  }

  async commitFlash(): Promise<boolean> {
    const f = await this.request(
      buildCommitFlash(),
      (f) => f.pgn === PGN.EE_MEMORY_REPLY && f.data[0] === ACTION.COMMIT_OK,
    );
    return f !== null;
  }

  async getSector(recordId: number): Promise<number[] | null> {
    const f = await this.request(buildGetSector(recordId), (f) => {
      if (f.pgn !== PGN.EE_SECTOR_REPLY) return false;
      const r = decodeSectorReply(f.data);
      return r.recordId === recordId && r.action === ACTION.READ_OK;
    });
    return f ? decodeSectorReply(f.data).values : null;
  }

  /** Reads versions, serial, presets and settings after connecting. Each part is best-effort. */
  async syncAll(): Promise<void> {
    await this.syncDisplay();
    await this.syncPresets();
    await this.syncVersions();
    await this.syncSerial();
  }

  async syncPresets(): Promise<void> {
    const toPresets = (v: number[] | null) =>
      v && v.length >= 21 ? Array.from({ length: 5 }, (_, p) => v.slice(1 + p * 4, 5 + p * 4) as Quad) : null;
    this.state.heightPresets = toPresets(await this.getSector(Record.HEIGHT_PRESETS)) ?? this.state.heightPresets;
    this.state.pressurePresets = toPresets(await this.getSector(Record.PRESSURE_PRESETS)) ?? this.state.pressurePresets;
    this.emit();
  }

  async syncDisplay(): Promise<void> {
    const v = await this.getSector(Record.DISPLAY);
    if (!v) return;
    this.state.display = {
      rotation: v[DisplaySetting.ROTATION],
      units: v[DisplaySetting.UNITS],
      allUp: v[DisplaySetting.ALL_UP],
      allDown: v[DisplaySetting.ALL_DOWN],
      refreshRate: v[DisplaySetting.REFRESH_RATE],
      presetMode: v[DisplaySetting.PRESET_MODE],
    };
    this.emit();
  }

  async syncVersions(): Promise<void> {
    const read = async (id: number) => {
      const v = await this.getVariable(id);
      return v === null ? undefined : decodeVersion(v);
    };
    this.state.versions = {
      ecuApi: await read(Variable.ECU_API_VERSION),
      ecu: await read(Variable.ECU_FIRMWARE_VERSION),
      displayApi: await read(Variable.DISPLAY_API_VERSION),
      display: await read(Variable.DISPLAY_FIRMWARE_VERSION),
    };
    this.emit();
  }

  async syncSerial(): Promise<void> {
    const readChars = async (from: number, count: number) => {
      let s = '';
      for (let i = 0; i < count; i++) {
        const v = await this.getRecord(Record.SERIAL_NUMBER, from + i);
        const ch = v === null ? 32 : v & 0xff;
        s += ch >= 32 && ch <= 126 ? String.fromCharCode(ch) : ' ';
      }
      return s.replace(/ /g, '');
    };
    this.state.serial = await readChars(1, 12);
    this.state.macSuffix = await readChars(17, 4);
    this.emit();
  }

  // ------------------------------------------------------------------ internals

  isPressureMode(): boolean {
    return (this.state.status?.pressureState ?? 0) > 0;
  }

  private bumpSequence() {
    this.ui.commandSeq = (this.ui.commandSeq + 1) & 0xff;
  }

  private sendStatus(): Promise<void> {
    return this.send(buildControllerStatus(this.ui));
  }

  private sendManual(): Promise<void> {
    return this.send(buildManualControl(this.springs, this.direction));
  }

  /**
   * Keep-alive tick for the authorised states, run every tickMs.
   */
  private tick() {
    if (Date.now() - this.state.lastFrameAt > this.opts.rxTimeoutMs) {
      this.opts.log('No data from ECU, disconnecting');
      void this.stop();
      return;
    }
    const ecu = this.state.status;
    switch (this.phase) {
      case 'sync': {
        if (this.ui.status !== UiStatus.CONNECTED || !ecu) return;
        if (ecu.controlMode >= ControlMode.CAL_LIMITS && ecu.controlMode <= ControlMode.CAL_PRESSURE_MANUAL) {
          // The ECU is mid-calibration: send the all-0xFF "hands off" status.
          this.ui.controlMode = ControlMode.CAL_BUSY;
          this.ui.modeParam = 0;
          this.ui.commandSeq = 0;
          void this.sendStatus();
          return;
        }
        // Echo the ECU's current mode back so taking control doesn't change anything.
        this.ui.controlMode = ecu.controlMode;
        this.ui.modeParam = ecu.modeParam;
        this.ui.commandSeq = ecu.ecuSeq;
        void this.sendStatus();
        if (this.state.haveControl) {
          this.phase = 'status';
          if (this.opts.autoSync && !this.syncing) {
            this.syncing = true;
            this.syncAll()
              .catch((e) => this.opts.log(`sync failed: ${e}`))
              .finally(() => (this.syncing = false));
          }
        }
        return;
      }
      case 'status':
        void this.sendStatus();
        this.phase = 'control';
        return;
      case 'control': {
        const m = this.ui.controlMode;
        if (
          m === ControlMode.VALVES ||
          m === ControlMode.DEMO ||
          m === ControlMode.CAL_HEIGHT_MANUAL ||
          m === ControlMode.CAL_PRESSURE_MANUAL
        ) {
          void this.sendManual();
        }
        this.phase = 'status';
        return;
      }
    }
  }

  private handleFrame(f: Frame) {
    const s = this.state;
    s.lastFrameAt = Date.now();
    for (const l of this.frameListeners) l(f);
    if (this.logListeners.size) {
      const entry: LoggedFrame = { dir: 'rx', label: pgnName(f.pgn), hex: toHex(f.data) };
      for (const l of this.logListeners) l(entry);
    }
    for (const p of this.pending) {
      if (p.match(f)) {
        this.pending = this.pending.filter((x) => x !== p);
        p.resolve(f);
        break;
      }
    }
    switch (f.pgn) {
      case PGN.ECU_STATUS:
        s.status = decodeEcuStatus(f.data);
        s.haveControl = s.status.controlSource === 3;
        if (this.ui.status === UiStatus.NOT_CONNECTED) this.ui.status = UiStatus.CONNECTED;
        break;
      case PGN.SPRING_PRESSURE:
        s.pressure = decodeSpringPressure(f.data);
        break;
      case PGN.SPRING_HEIGHT:
        s.height = decodeSpringHeight(f.data);
        break;
      case PGN.ANALOG_STATUS:
        s.analog = decodeAnalogStatus(f.data);
        break;
      case PGN.IO_STATUS:
        s.io = decodeIoStatus(f.data);
        break;
      case PGN.TARGET_HEIGHT:
        s.targetHeight = decodeTargetHeight(f.data);
        break;
      case PGN.TARGET_PRESSURE:
        s.targetPressure = decodeTargetPressure(f.data);
        break;
      case PGN.ACCEL:
        s.accel = decodeAccel(f.data);
        break;
      case PGN.SPRING_HEIGHT_AD:
        s.heightAD = decodeSpringHeightAD(f.data);
        break;
      case PGN.ECU_FAULT:
        s.faults = decodeFaults(f.data);
        break;
      default:
        return; // replies are handled by pending matchers; no state change to emit
    }
    this.emit();
  }

  private emit() {
    for (const l of this.listeners) l(this.state);
  }

  /** Writes one frame as <=20-byte chunks, never interleaving chunks of different frames. */
  private send(frame: Uint8Array): Promise<void> {
    if (this.logListeners.size) {
      // frame = AA 55 AA 56 | 18 pgnLo pgnHi src len | data | checksum
      const entry: LoggedFrame = {
        dir: 'tx',
        label: pgnName(frame[5] | (frame[6] << 8)),
        hex: toHex(frame.subarray(9, frame.length - 1)),
      };
      for (const l of this.logListeners) l(entry);
    }
    const run = async () => {
      for (let i = 0; i < frame.length; i += BLE_CHUNK_SIZE) {
        await this.transport.write(frame.subarray(i, i + BLE_CHUNK_SIZE));
      }
    };
    const p = this.writeChain.then(run, run);
    this.writeChain = p.catch((e) => this.opts.log(`write failed: ${e}`));
    return p;
  }

  /** Sends `frame` and resolves with the first matching reply, retrying (default 3 x 550 ms). */
  private request(frame: Uint8Array, match: (f: Frame) => boolean): Promise<Frame | null> {
    const run = async (): Promise<Frame | null> => {
      for (let attempt = 0; attempt < this.opts.retries; attempt++) {
        let pending!: Pending;
        const reply = new Promise<Frame>((resolve) => {
          pending = { match, resolve };
          this.pending.push(pending);
        });
        await this.send(frame);
        const got = await Promise.race([reply, delay(this.opts.replyTimeoutMs).then(() => null)]);
        this.pending = this.pending.filter((x) => x !== pending);
        if (got) return got;
        this.opts.log(`retrying PGN ${frame[5] | (frame[6] << 8)}`);
      }
      return null;
    };
    // One request in flight at a time; the manifold handles requests serially.
    const p = this.requestChain.then(run, run);
    this.requestChain = p.catch(() => {});
    return p;
  }
}

function delay(ms: number) {
  return new Promise<void>((r) => setTimeout(r, ms));
}

function asciiBytes(s: string): Uint8Array {
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) out[i] = s.charCodeAt(i) & 0xff;
  return out;
}
