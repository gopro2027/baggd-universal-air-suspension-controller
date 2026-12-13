// Session engine for the DOWN manifold module. TypeScript port of
// firmware/lib/down/src/down_session.*, with time passed in so it can be tested without timers:
//
//   session.begin(now)            when the BLE link is up
//   session.onBytes(bytes, now)   for every notification
//   session.tick(now)             every ~10-20 ms
//   session.end()                 when the link drops
//
// The module needs no login and no keep-alive: it streams telemetry by itself. Jogs are resent
// every 100 ms while held and nothing is sent on release. On connect the session only reads
// (PIN state, settings, the five gears); it never writes persistent state unless asked to.

import { Direction } from '../protocol.ts';
import type { Quad } from '../suspension.ts';
import {
  FrameParser,
  GEAR_COUNT,
  Header,
  Target,
  buildApplyGear,
  buildJog,
  buildLieDown,
  buildReadGear,
  buildReadPin,
  buildReadSettings,
  buildSaveGear,
  buildSetPin,
  buildSettingsWrite,
  decodeGear,
  decodePin,
  decodeSettings,
  decodeTelemetry,
  isGearRecord,
  isPinRecord,
  withDropOnIgnitionOff,
  withGearEnabled,
  withIgnition,
} from './protocol.ts';
import type { Settings, SettingsBytes } from './protocol.ts';

/** The module keeps a valve open only briefly per jog, so a held move stutters at 200 ms. */
export const JOG_REPEAT_MS = 100;
export const PRESET_COOLDOWN_MS = 3000;
export const REREAD_DELAY_MS = 500;
export const RX_TIMEOUT_MS = 4000;
/** If no telemetry has arrived this long after connecting, poke the module with a PIN read. */
export const WAKE_AFTER_MS = 2000;
export const SAVE_TIMEOUT_MS = 2500;

const LF = 0;
const RF = 1;
const LR = 2;
const RR = 3;
export const CORNER_MASK_ALL = 0x0f;
export const CORNER_MASK_FRONT = (1 << LF) | (1 << RF);
export const CORNER_MASK_REAR = (1 << LR) | (1 << RR);

const isUp = (d: number) => d === Direction.UP || d === Direction.FULL_UP;

/** Corner indexes (LF RF LR RR = 0..3) to a corner bit mask. */
export const cornerMask = (corners: readonly number[]) => corners.reduce((m, c) => m | (1 << c), 0) & CORNER_MASK_ALL;

export type DownPhase = 'idle' | 'sync' | 'running';

export interface DownSessionState {
  phase: DownPhase;
  /** Corners with a jog held, as a bit mask (bit 0 = LF). */
  springs: number;
  direction: number;
  /** 0.1 psi, LF RF LR RR */
  pressure: Quad | null;
  /** 0.1 psi */
  tank: number | null;
  /** Active gear 1-5, 0 for none. */
  gear: number;
  /** Gear presets in 0.1 psi, LF RF LR RR; null until read. */
  presets: Array<Quad | null>;
  pinKnown: boolean;
  pinSet: boolean;
  settings: Settings | null;
  framesRx: number;
  parseErrors: number;
  requestFailures: number;
  lastFrameAt: number;
}

const initialState = (): DownSessionState => ({
  phase: 'idle',
  springs: 0,
  direction: Direction.NONE,
  pressure: null,
  tank: null,
  gear: 0,
  presets: Array.from({ length: GEAR_COUNT }, () => null),
  pinKnown: false,
  pinSet: false,
  settings: null,
  framesRx: 0,
  parseErrors: 0,
  requestFailures: 0,
  lastFrameAt: 0,
});

interface PendingSave {
  gear: number;
  /** lf lr rr rf as sent (psi) */
  v: [number, number, number, number];
  deadline: number;
  done?: (ok: boolean) => void;
}

const toPsi = (tenths: number) => Math.min(255, Math.floor((Math.max(0, tenths) + 5) / 10));

export class DownSession {
  state: DownSessionState = initialState();
  /** Bumped on every state change. */
  revision = 0;
  /**
   * False while earlier frames still wait to go out. Jog repeats wait for it, so a slow link
   * never piles up jogs that would keep the car moving after release.
   */
  txIdle: () => boolean = () => true;

  private readonly writer: (frame: Uint8Array) => void;
  private readonly onRx?: (frame: Uint8Array) => void;
  private readonly parser: FrameParser;
  private now = 0;
  private begunAt = 0;
  private woke = false;
  private telemetrySeen = false;
  private lastJog = 0;
  private lastPreset = 0;
  private presetSent = false;
  private queue: Array<{ due: number; frame: Uint8Array }> = [];
  private save: PendingSave | null = null;
  /**
   * Corners jogged by manualMixed(): some up and some down at the same time, as the official app
   * does with its separate corner buttons. Kept apart from state.springs so manual() is unchanged.
   */
  private mixedUp = 0;
  private mixedDown = 0;

  /** `writer` gets exactly one whole frame per call. */
  constructor(writer: (frame: Uint8Array) => void, onRx?: (frame: Uint8Array) => void) {
    this.writer = writer;
    this.onRx = onRx;
    this.parser = new FrameParser((f) => {
      this.state.framesRx++;
      this.state.lastFrameAt = this.now;
      this.onRx?.(f);
      this.handle(f);
    });
  }

  // ------------------------------------------------------------------ lifecycle

  begin(now: number): void {
    this.end();
    this.now = now;
    this.begunAt = now;
    this.state.phase = 'sync';
    this.state.lastFrameAt = now;

    // Read-only start-up: PIN state, settings, then each stored gear.
    this.send(buildReadPin());
    this.schedule(500, buildReadSettings());
    for (let g = 1; g <= GEAR_COUNT; g++) this.schedule(500 + 250 * g, buildReadGear(g));
    this.changed();
  }

  end(): void {
    this.mixedUp = 0;
    this.mixedDown = 0;
    const save = this.save;
    this.state = initialState();
    this.parser.reset();
    this.queue = [];
    this.woke = false;
    this.telemetrySeen = false;
    this.presetSent = false;
    this.save = null;
    save?.done?.(false);
    this.changed();
  }

  onBytes(bytes: ArrayLike<number>, now: number): void {
    this.now = now;
    this.parser.push(bytes);
    if (this.parser.errors !== this.state.parseErrors) {
      this.state.parseErrors = this.parser.errors;
      this.changed();
    }
  }

  tick(now: number): void {
    this.now = now;
    if (this.state.phase === 'idle') return;

    const due = this.queue.filter((q) => now >= q.due);
    if (due.length) {
      this.queue = this.queue.filter((q) => now < q.due);
      for (const q of due) this.send(q.frame);
    }

    if (!this.telemetrySeen && !this.woke && now - this.begunAt >= WAKE_AFTER_MS) {
      this.woke = true;
      this.send(buildReadPin());
    }

    if (this.state.springs && now - this.lastJog >= JOG_REPEAT_MS && this.txIdle()) this.sendJogs();
    else if ((this.mixedUp | this.mixedDown) && now - this.lastJog >= JOG_REPEAT_MS && this.txIdle()) this.sendMixedJogs();

    if (this.save && now >= this.save.deadline) {
      const done = this.save.done;
      this.save = null;
      this.state.requestFailures++;
      this.changed();
      done?.(false);
    }
  }

  rxTimedOut(now: number): boolean {
    return this.state.phase !== 'idle' && now - this.state.lastFrameAt > RX_TIMEOUT_MS;
  }

  // ------------------------------------------------------------------ driving

  /** Jog the corners in `mask` until manualRelease(). False if not running or the direction conflicts. */
  manual(mask: number, direction: number): boolean {
    const s = this.state;
    if (s.phase !== 'running' || mask === 0 || direction === Direction.NONE) return false;
    if (this.mixedUp | this.mixedDown) return false;
    const cur = s.direction;
    if (!(cur === Direction.NONE || cur === direction || isUp(cur) === isUp(direction))) return false;
    const before = s.springs;
    s.springs |= mask & CORNER_MASK_ALL;
    if (direction > s.direction) s.direction = direction;
    if (s.springs !== before || before === 0) this.sendJogs(); // react at once; tick() keeps repeating
    this.changed();
    return true;
  }

  manualRelease(mask: number = CORNER_MASK_ALL): void {
    const s = this.state;
    if (s.phase === 'idle') return;
    s.springs &= ~mask & CORNER_MASK_ALL;
    if (s.springs === 0) s.direction = Direction.NONE;
    this.mixedUp &= ~mask & CORNER_MASK_ALL;
    this.mixedDown &= ~mask & CORNER_MASK_ALL;
    // Nothing goes on the wire: the module stops when the repeats stop.
    this.changed();
  }

  releaseAll(): void {
    this.manualRelease(CORNER_MASK_ALL);
  }

  /**
   * Jog `upMask` corners up and `downMask` corners down together until changed or released,
   * using only the same jog frames manual() sends. Replaces the previous mixed set; (0, 0)
   * releases it. False if not running, the masks overlap, or a manual() hold is active.
   */
  manualMixed(upMask: number, downMask: number): boolean {
    const s = this.state;
    const up = upMask & CORNER_MASK_ALL;
    const down = downMask & CORNER_MASK_ALL;
    if (s.phase !== 'running' || (up & down) !== 0) return false;
    if (s.springs) return false;
    const changed = up !== this.mixedUp || down !== this.mixedDown;
    this.mixedUp = up;
    this.mixedDown = down;
    if (changed && (up | down)) this.sendMixedJogs(); // react at once; tick() keeps repeating
    if (changed) this.changed();
    return true;
  }

  /** Corners held by manualMixed(), as bit masks. */
  get mixed(): { up: number; down: number } {
    return { up: this.mixedUp, down: this.mixedDown };
  }

  /** Apply gear preset 0-4. False without telemetry, for an unreported gear or within 3 s. */
  recallPreset(preset: number): boolean {
    if (this.state.phase !== 'running' || preset < 0 || preset >= GEAR_COUNT || !this.state.presets[preset]) return false;
    if (this.presetSent && this.now - this.lastPreset < PRESET_COOLDOWN_MS) return false;
    this.releaseAll();
    this.presetSent = true;
    this.lastPreset = this.now;
    const gear = preset + 1;
    this.send(buildApplyGear(gear));
    this.schedule(REREAD_DELAY_MS, buildReadGear(gear));
    this.changed();
    return true;
  }

  /** Milliseconds until another preset may be recalled (0 if now). */
  presetCooldownLeft(): number {
    return this.presetSent ? Math.max(0, PRESET_COOLDOWN_MS - (this.now - this.lastPreset)) : 0;
  }

  lieDown(): boolean {
    if (this.state.phase !== 'running') return false;
    this.releaseAll();
    this.send(buildLieDown());
    return true;
  }

  // ------------------------------------------------------------------ stored on the module

  /** Store values (0.1 psi, LF RF LR RR) as preset 0-4. done(ok) once read back. */
  savePreset(preset: number, values: Quad, done?: (ok: boolean) => void): void {
    if (this.state.phase !== 'running' || preset < 0 || preset >= GEAR_COUNT || this.save) {
      done?.(false);
      return;
    }
    const gear = preset + 1;
    const lf = toPsi(values[LF]);
    const lr = toPsi(values[LR]);
    const rr = toPsi(values[RR]);
    const rf = toPsi(values[RF]);
    this.save = { gear, v: [lf, lr, rr, rf], deadline: this.now + SAVE_TIMEOUT_MS, done };
    this.send(buildSaveGear(gear, lf, lr, rr, rf));
    this.schedule(REREAD_DELAY_MS, buildReadGear(gear));
  }

  setIgnition(enabled: boolean, gear: number): boolean {
    const st = this.state.settings;
    if (this.state.phase !== 'running' || !st || gear < 0 || gear > GEAR_COUNT) return false;
    return this.writeSettings(withIgnition(st.raw, enabled, gear));
  }

  setGearEnabled(gear: number, on: boolean): boolean {
    const st = this.state.settings;
    if (this.state.phase !== 'running' || !st || gear < 1 || gear > GEAR_COUNT) return false;
    return this.writeSettings(withGearEnabled(st.raw, gear, on));
  }

  setDropOnIgnitionOff(on: boolean): boolean {
    const st = this.state.settings;
    if (this.state.phase !== 'running' || !st) return false;
    return this.writeSettings(withDropOnIgnitionOff(st.raw, on));
  }

  /** 0-9999; 0 clears the PIN. */
  setPin(pin: number): boolean {
    if (this.state.phase !== 'running' || !Number.isInteger(pin) || pin < 0 || pin > 9999) return false;
    this.send(buildSetPin(Math.floor(pin / 100), pin % 100));
    this.schedule(REREAD_DELAY_MS, buildReadPin());
    return true;
  }

  // ------------------------------------------------------------------ internals

  private writeSettings(raw: SettingsBytes): boolean {
    this.send(buildSettingsWrite(raw));
    this.schedule(REREAD_DELAY_MS, buildReadSettings());
    return true;
  }

  private send(frame: Uint8Array) {
    this.writer(frame);
  }

  private schedule(delayMs: number, frame: Uint8Array) {
    this.queue.push({ due: this.now + delayMs, frame });
  }

  private changed() {
    this.revision++;
  }

  private sendJogs() {
    this.lastJog = this.now;
    const up = isUp(this.state.direction);
    const m = this.state.springs;
    if ((m & CORNER_MASK_FRONT) === CORNER_MASK_FRONT) this.send(buildJog(Target.FRONT, up));
    else {
      if (m & (1 << LF)) this.send(buildJog(Target.LF, up));
      if (m & (1 << RF)) this.send(buildJog(Target.RF, up));
    }
    if ((m & CORNER_MASK_REAR) === CORNER_MASK_REAR) this.send(buildJog(Target.REAR, up));
    else {
      if (m & (1 << LR)) this.send(buildJog(Target.LR, up));
      if (m & (1 << RR)) this.send(buildJog(Target.RR, up));
    }
  }

  private sendMixedJogs() {
    this.lastJog = this.now;
    for (const [mask, up] of [
      [this.mixedUp, true],
      [this.mixedDown, false],
    ] as const) {
      if (!mask) continue;
      if ((mask & CORNER_MASK_FRONT) === CORNER_MASK_FRONT) this.send(buildJog(Target.FRONT, up));
      else {
        if (mask & (1 << LF)) this.send(buildJog(Target.LF, up));
        if (mask & (1 << RF)) this.send(buildJog(Target.RF, up));
      }
      if ((mask & CORNER_MASK_REAR) === CORNER_MASK_REAR) this.send(buildJog(Target.REAR, up));
      else {
        if (mask & (1 << LR)) this.send(buildJog(Target.LR, up));
        if (mask & (1 << RR)) this.send(buildJog(Target.RR, up));
      }
    }
  }

  private handle(f: Uint8Array) {
    const s = this.state;
    switch (f[0]) {
      case Header.TELEMETRY: {
        const t = decodeTelemetry(f);
        s.pressure = [t.lf * 10, t.rf * 10, t.lr * 10, t.rr * 10];
        s.tank = t.tank * 10;
        s.gear = t.gear;
        if (!this.telemetrySeen) {
          this.telemetrySeen = true;
          s.phase = 'running';
        }
        this.changed();
        break;
      }
      case Header.SLOT:
        if (isPinRecord(f)) {
          const p = decodePin(f);
          s.pinKnown = true;
          s.pinSet = p.set;
          this.changed();
        } else if (isGearRecord(f)) {
          const g = decodeGear(f);
          s.presets = s.presets.slice();
          s.presets[g.gear - 1] = [g.lf * 10, g.rf * 10, g.lr * 10, g.rr * 10];
          const save = this.save;
          const finished = save && save.gear === g.gear;
          const ok = !!save && g.lf === save.v[0] && g.lr === save.v[1] && g.rr === save.v[2] && g.rf === save.v[3];
          if (finished) {
            this.save = null;
            if (!ok) s.requestFailures++;
          }
          this.changed();
          if (finished && save) save.done?.(ok);
        }
        break;
      case Header.SETTINGS:
        s.settings = decodeSettings(f);
        this.changed();
        break;
      default:
        break; // 02 / 04 echoes, if any
    }
  }
}
