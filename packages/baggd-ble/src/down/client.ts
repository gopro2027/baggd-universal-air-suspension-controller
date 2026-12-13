// DownClient: drives a DownSession over a ManifoldTransport with real timers and publishes the
// same ManifoldState the 3P client does, so one UI can render either brand. Pressures and tank
// are in 0.1 psi, the system is always in pressure mode, and the active gear shows as a pressure
// preset. DOWN-only state (PIN, settings, which gears are known) is in state.down.

import { ControlMode } from '../protocol.ts';
import { emptyState, toHex } from '../suspension.ts';
import type {
  Capabilities,
  LoggedFrame,
  ManifoldState,
  ManifoldTransport,
  Quad,
  SuspensionClient,
} from '../suspension.ts';
import { describeFrame } from './protocol.ts';
import { DownSession, cornerMask } from './session.ts';

export interface DownClientOptions {
  /** Session tick period. Default 20 ms. */
  tickMs?: number;
  /** Give up if no telemetry arrives within this long of connecting. Default 6 s. */
  connectTimeoutMs?: number;
  log?: (msg: string) => void;
}

export class DownClient implements SuspensionClient {
  readonly brand = 'down' as const;
  readonly capabilities: Capabilities = {
    heightMode: false,
    faults: false,
    versions: false,
    serial: false,
    clientId: false,
    outputs: false,
    lieDown: true,
    moduleSettings: true,
    pin: true,
  };
  readonly state: ManifoldState = emptyState();
  readonly session: DownSession;

  private readonly transport: ManifoldTransport;
  private readonly opts: Required<Omit<DownClientOptions, 'log'>> & { log: (m: string) => void };
  private readonly listeners = new Set<(s: ManifoldState) => void>();
  private readonly logListeners = new Set<(f: LoggedFrame) => void>();
  private writeChain: Promise<void> = Promise.resolve();
  /** Writes queued behind the one in flight. */
  private waiting = 0;
  private unsubscribe: (() => void) | null = null;
  private timer: ReturnType<typeof setInterval> | null = null;
  private seenRevision = -1;
  private stopped = false;

  constructor(transport: ManifoldTransport, options: DownClientOptions = {}) {
    this.transport = transport;
    this.opts = { tickMs: 20, connectTimeoutMs: 6000, log: () => {}, ...options };
    this.session = new DownSession(
      (frame) => this.write(frame),
      (frame) => this.logFrame('rx', frame),
    );
    this.session.txIdle = () => this.waiting === 0;
  }

  // ------------------------------------------------------------------ lifecycle

  /** Subscribes, sends the read-only start-up reads and waits for the first telemetry frame. */
  async start(): Promise<boolean> {
    this.unsubscribe = this.transport.onData((b) => this.session.onBytes(b, Date.now()));
    this.session.begin(Date.now());
    this.timer = setInterval(() => this.tick(), this.opts.tickMs);

    const deadline = Date.now() + this.opts.connectTimeoutMs;
    while (this.session.state.phase !== 'running') {
      if (this.stopped) return false;
      if (Date.now() > deadline) {
        this.opts.log('No telemetry from the module');
        await this.stop();
        return false;
      }
      await delay(50);
    }
    this.state.connected = true;
    this.state.authorized = true;
    this.sync(true);
    return true;
  }

  async stop(): Promise<void> {
    if (this.stopped) return;
    this.stopped = true;
    if (this.timer) clearInterval(this.timer);
    this.timer = null;
    this.unsubscribe?.();
    this.unsubscribe = null;
    this.session.end();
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

  onLog(listener: (f: LoggedFrame) => void): () => void {
    this.logListeners.add(listener);
    return () => this.logListeners.delete(listener);
  }

  // ------------------------------------------------------------------ control API

  async startManual(corners: readonly number[], direction: number): Promise<boolean> {
    this.session.tick(Date.now());
    const ok = this.session.manual(cornerMask(corners), direction);
    this.sync();
    return ok;
  }

  async stopManual(corners: readonly number[] = [0, 1, 2, 3]): Promise<void> {
    this.session.manualRelease(cornerMask(corners));
    this.sync();
  }

  /**
   * Jog some corners up and others down at the same time (bit masks, LF RF LR RR = bits 0-3)
   * until called again or stopManual(). (0, 0) releases. Used by dances and phone presets; the
   * touch buttons and game controllers keep using startManual().
   */
  async moveMixed(upMask: number, downMask: number): Promise<boolean> {
    this.session.tick(Date.now());
    const ok = this.session.manualMixed(upMask, downMask);
    this.sync();
    return ok;
  }

  /** Apply gear preset 0-4. False for an unknown gear or within 3 s of the last recall. */
  async recallPreset(preset: number): Promise<boolean> {
    this.session.tick(Date.now());
    const ok = this.session.recallPreset(preset);
    this.sync();
    return ok;
  }

  /** Milliseconds until another preset may be recalled. */
  presetCooldownLeft(): number {
    this.session.tick(Date.now());
    return this.session.presetCooldownLeft();
  }

  /** Store corner pressures (0.1 psi, LF RF LR RR) as preset 0-4; true once read back. */
  savePreset(preset: number, values: Quad): Promise<boolean> {
    this.session.tick(Date.now());
    return new Promise((resolve) =>
      this.session.savePreset(preset, values, (ok) => {
        this.sync();
        resolve(ok);
      }),
    );
  }

  /** Drop the car to its lowest position. */
  lieDown(): boolean {
    this.session.tick(Date.now());
    return this.session.lieDown();
  }

  /** UNTESTED on hardware: the settings bit polarity is unverified. */
  setIgnition(enabled: boolean, gear: number): boolean {
    this.session.tick(Date.now());
    return this.session.setIgnition(enabled, gear);
  }

  /** UNTESTED on hardware: the settings bit polarity is unverified. */
  setGearEnabled(gear: number, on: boolean): boolean {
    this.session.tick(Date.now());
    return this.session.setGearEnabled(gear, on);
  }

  /** UNTESTED on hardware: the settings bit polarity is unverified. */
  setDropOnIgnitionOff(on: boolean): boolean {
    this.session.tick(Date.now());
    return this.session.setDropOnIgnitionOff(on);
  }

  /** 0-9999; 0 clears the PIN. UNTESTED on hardware. */
  setPin(pin: number): boolean {
    this.session.tick(Date.now());
    return this.session.setPin(pin);
  }

  // ------------------------------------------------------------------ internals

  private tick() {
    const now = Date.now();
    this.session.tick(now);
    if (this.session.rxTimedOut(now) && this.session.state.phase === 'running') {
      this.opts.log('No data from the module, disconnecting');
      void this.stop();
      return;
    }
    this.sync();
  }

  /** Copies session state into the shared ManifoldState when it changed. */
  private sync(force = false) {
    if (!force && this.session.revision === this.seenRevision) return;
    this.seenRevision = this.session.revision;
    const ss = this.session.state;
    const s = this.state;
    s.haveControl = !this.stopped && ss.phase === 'running';
    s.lastFrameAt = ss.lastFrameAt;
    s.pressure = ss.pressure ? [...ss.pressure] : null;
    s.analog = ss.tank === null ? null : { tank: ss.tank, ext5vSense: 0, pcbTemperature: 0, input1: 0 };
    s.status = {
      okState: 0,
      pressureState: 1, // pressure-only system
      pcState: 0,
      activeMode: 0,
      modeStep: 0,
      controlMode: ss.gear ? ControlMode.PRESSURE_PRESET : ControlMode.VALVES,
      modeParam: ss.gear ? ss.gear - 1 : 0,
      controlSource: 3,
      ecuSeq: 0,
      demoMode: false,
    };
    s.pressurePresets = ss.presets.map((p) => (p ? ([...p] as Quad) : null));
    s.down = {
      pinKnown: ss.pinKnown,
      pinSet: ss.pinSet,
      settings: ss.settings,
      presetKnown: ss.presets.map((p) => p !== null),
      gear: ss.gear,
    };
    this.emit();
  }

  private emit() {
    for (const l of this.listeners) l(this.state);
  }

  private logFrame(dir: 'rx' | 'tx', frame: Uint8Array) {
    if (!this.logListeners.size) return;
    const entry: LoggedFrame = { dir, label: describeFrame(frame), hex: toHex(frame) };
    for (const l of this.logListeners) l(entry);
  }

  /** One whole frame per write, never overlapping (GATT allows one operation at a time). */
  private write(frame: Uint8Array) {
    this.logFrame('tx', frame);
    this.waiting++;
    const run = () => {
      this.waiting--;
      return this.transport.write(frame);
    };
    const p = this.writeChain.then(run, run);
    this.writeChain = p.catch((e) => this.opts.log(`write failed: ${e}`));
  }
}

function delay(ms: number) {
  return new Promise<void>((r) => setTimeout(r, ms));
}
