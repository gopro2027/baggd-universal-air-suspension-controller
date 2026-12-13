// Gamepad -> manual valve control, shared by every app. TypeScript port of
// firmware/lib/mlink/src/mlink_gamepad.*, so a controller behaves the same on the phone as on the
// baggd Buddy.
//
// GamepadMapper turns one pad's buttons and sticks into corners to raise or lower (OAS-Man's
// layout). ManualArbiter merges every source (touch buttons, each pad) into the client's single
// manual request: both protocols move all open valves in one direction, so the first active
// direction wins and an opposite request waits until it is released.

import { Direction } from './protocol.ts';
import type { SuspensionClient } from './suspension.ts';

/** Bit values match the firmware's (Bluepad32's), so a state can be compared across both. */
export const PadButton = {
  A: 0x0001,
  B: 0x0002,
  X: 0x0004,
  Y: 0x0008,
  L1: 0x0010,
  R1: 0x0020,
  L2: 0x0040,
  R2: 0x0080,
} as const;
export const PadDpad = { UP: 0x01, DOWN: 0x02, RIGHT: 0x04, LEFT: 0x08 } as const;
export const PadMisc = { SYSTEM: 0x01 } as const;

/** One pad's inputs. Buttons use Xbox names by position: A is the bottom face button. */
export interface GamepadState {
  /** Sticks, -1..1. Stick up is negative Y, as on Android and in the Web Gamepad API. */
  lx: number;
  ly: number;
  rx: number;
  ry: number;
  /** PadButton bits */
  buttons: number;
  /** PadDpad bits */
  dpad: number;
  /** PadMisc bits */
  misc: number;
  /** Analog L2 / R2, 0..1 */
  brake: number;
  throttle: number;
}

export function neutralPad(): GamepadState {
  return { lx: 0, ly: 0, rx: 0, ry: 0, buttons: 0, dpad: 0, misc: 0, brake: 0, throttle: 0 };
}

export interface MapperOutput {
  /** Corner bits (LF RF LR RR = 0..3) the pad asks to raise */
  upMask: number;
  /** Corner bits the pad asks to lower */
  downMask: number;
  /** Preset 0-4 to recall, edge-triggered; -1 for none */
  preset: number;
  armToggled: boolean;
  /** System / home button. The firmware drops the pad; an app may ignore it. */
  disconnect: boolean;
}

const LF = 1 << 0;
const RF = 1 << 1;
const LR = 1 << 2;
const RR = 1 << 3;
const ALL = 0x0f;

export class GamepadMapper {
  /** The firmware's 400 of 512. */
  static readonly STICK_THRESHOLD = 400 / 512;
  static readonly TRIGGER_THRESHOLD = 0.5;

  private armedState = true;
  private armHeld = false;
  private lastPresetKeys = 0;

  get armed(): boolean {
    return this.armedState;
  }

  reset(): void {
    this.armedState = true;
    this.armHeld = false;
    this.lastPresetKeys = 0;
  }

  update(s: GamepadState): MapperOutput {
    const out: MapperOutput = { upMask: 0, downMask: 0, preset: -1, armToggled: false, disconnect: false };

    // The system button drops the pad (and re-arms it for next time).
    if (s.misc & PadMisc.SYSTEM) {
      out.disconnect = true;
      this.armedState = true;
      this.armHeld = false;
      return out;
    }

    // L1 + R1 toggles armed, once per press.
    const armCombo = !!(s.buttons & PadButton.L1) && !!(s.buttons & PadButton.R1);
    if (armCombo && !this.armHeld) {
      this.armedState = !this.armedState;
      out.armToggled = true;
    }
    this.armHeld = armCombo;
    if (!this.armedState) {
      this.lastPresetKeys = 0;
      return out;
    }

    // Presets: hold R2 and press D-pad down / left / up / right = presets 1-4, Y = preset 5.
    const r2 = !!(s.buttons & PadButton.R2) || s.throttle > GamepadMapper.TRIGGER_THRESHOLD;
    let keys = 0;
    if (r2) {
      if (s.dpad & PadDpad.DOWN) keys |= 1 << 0;
      if (s.dpad & PadDpad.LEFT) keys |= 1 << 1;
      if (s.dpad & PadDpad.UP) keys |= 1 << 2;
      if (s.dpad & PadDpad.RIGHT) keys |= 1 << 3;
      if (s.buttons & PadButton.Y) keys |= 1 << 4;
    }
    const pressed = keys & ~this.lastPresetKeys;
    this.lastPresetKeys = keys;
    for (let i = 0; i < 5; i++) {
      if (pressed & (1 << i)) {
        out.preset = i;
        break;
      }
    }

    // Sticks. Holding B makes the left stick drive the right stick's corners (one-stick pads).
    let { lx, ly, rx, ry } = s;
    if (s.buttons & PadButton.B) {
      rx = lx;
      ry = ly;
      lx = 0;
      ly = 0;
    }
    stick(lx, ly, false, out);
    stick(rx, ry, true, out);
    return out;
  }
}

// One OAS-Man joystick. Driver = left (LF/LR), passenger = right (RF/RR). Pushing a stick out
// towards its own side raises that side.
function stick(x: number, y: number, right: boolean, out: MapperOutput) {
  const t = GamepadMapper.STICK_THRESHOLD;
  if (!right) {
    if (x <= -t) out.upMask |= LF | LR; // left: driver side up
    if (x >= t) out.downMask |= LF | LR; // right: driver side down
    if (y <= -t) out.upMask |= LF | RF; // up: front up
    if (y >= t) out.downMask |= LF | RF; // down: front down
  } else {
    if (x <= -t) out.downMask |= RF | RR; // left: passenger side down
    if (x >= t) out.upMask |= RF | RR; // right: passenger side up
    if (y <= -t) out.upMask |= LR | RR; // up: rear up
    if (y >= t) out.downMask |= LR | RR; // down: rear down
  }
}

// ------------------------------------------------------------------------------------------------

const isUp = (d: number) => d === Direction.UP || d === Direction.FULL_UP;
const cornersOf = (mask: number) => [0, 1, 2, 3].filter((c) => mask & (1 << c));

/** What the arbiter drives: a SuspensionClient, or null while none is connected. */
export type ManualTargetRef = () => Pick<SuspensionClient, 'startManual' | 'stopManual'> | null;

export class ManualArbiter {
  static readonly MAX_SOURCES = 8;
  static readonly SOURCE_TOUCH = 0;
  /** Pad slot n uses SOURCE_GAMEPAD0 + n. */
  static readonly SOURCE_GAMEPAD0 = 1;
  /**
   * A 3P manifold only gives a short bump of air for UP / DOWN. To keep the valves open while a
   * button is held, the arbiter switches to FULL_UP / FULL_DOWN once a set has been held this
   * long, whoever asked for it (touch or pad), so a quick tap is still a bump.
   */
  static readonly HOLD_FULL_MS = 150;

  private readonly target: ManualTargetRef;
  private readonly holdFullMs: number;
  private readonly now: () => number;
  /** When the running set (in its current direction) was first opened, or -1 if none is open. */
  private holdStart = -1;
  private holdUp = false;
  private holdTimer: ReturnType<typeof setTimeout> | null = null;
  private readonly up = new Array<number>(ManualArbiter.MAX_SOURCES).fill(0);
  private readonly down = new Array<number>(ManualArbiter.MAX_SOURCES).fill(0);
  private readonly full = new Array<boolean>(ManualArbiter.MAX_SOURCES).fill(false);
  /** What has been asked of the client so far. The arbiter must be its only manual driver. */
  private openMask = 0;
  private openDir: number = Direction.NONE;

  /** holdFullMs: hold time before switching to FULL_*; 0 or less never switches on its own. */
  constructor(target: ManualTargetRef, opts: { holdFullMs?: number; now?: () => number } = {}) {
    this.target = target;
    this.holdFullMs = opts.holdFullMs ?? ManualArbiter.HOLD_FULL_MS;
    this.now = opts.now ?? Date.now;
  }

  /** Replace a source's request. fullSpeed = FULL_UP / FULL_DOWN. */
  set(source: number, upMask: number, downMask: number, fullSpeed = false): void {
    if (!valid(source)) return;
    this.up[source] = upMask & ALL;
    this.down[source] = downMask & ALL;
    this.full[source] = fullSpeed;
  }

  clear(source: number): void {
    this.set(source, 0, 0, false);
  }

  clearAll(): void {
    for (let i = 0; i < ManualArbiter.MAX_SOURCES; i++) this.clear(i);
  }

  /** True if a request in this direction would wait (the other direction is running). */
  conflicts(up: boolean): boolean {
    return this.openMask !== 0 && isUp(this.openDir) !== up;
  }

  /** Corners open now and their direction. */
  get open(): { mask: number; direction: number } {
    return { mask: this.openMask, direction: this.openMask ? this.openDir : Direction.NONE };
  }

  /** Forget what is open without sending anything: for a new client, or after a stopManual() elsewhere. */
  forget(): void {
    this.openMask = 0;
    this.openDir = Direction.NONE;
    this.endHold();
  }

  private endHold(): void {
    this.holdStart = -1;
    if (this.holdTimer !== null) {
      clearTimeout(this.holdTimer);
      this.holdTimer = null;
    }
  }

  /** Push the merged request to the client. Only the difference is sent. */
  apply(): void {
    const client = this.target();
    if (!client) {
      this.forget();
      return;
    }
    let ups = 0;
    let downs = 0;
    let fullUp = false;
    let fullDown = false;
    for (let i = 0; i < ManualArbiter.MAX_SOURCES; i++) {
      ups |= this.up[i];
      downs |= this.down[i];
      if (this.up[i] && this.full[i]) fullUp = true;
      if (this.down[i] && this.full[i]) fullDown = true;
    }

    let curMask = this.openMask;
    const curDir = curMask ? this.openDir : Direction.NONE;

    // The direction already running keeps priority while anyone still asks for it.
    let wantUp: boolean;
    if (curDir !== Direction.NONE && isUp(curDir) && ups) wantUp = true;
    else if (curDir !== Direction.NONE && !isUp(curDir) && downs) wantUp = false;
    else wantUp = ups !== 0; // nothing running: raising wins a simultaneous tie
    const mask = wantUp ? ups : downs;

    if (mask !== 0 && this.holdFullMs > 0) {
      const now = this.now();
      if (this.holdStart < 0 || this.holdUp !== wantUp) {
        this.endHold();
        this.holdStart = now;
        this.holdUp = wantUp;
      }
      const left = this.holdStart + this.holdFullMs - now;
      if (left <= 0) {
        if (wantUp) fullUp = true;
        else fullDown = true;
      } else if (this.holdTimer === null) {
        // Nothing else may call apply() while the button stays down, so come back on our own.
        this.holdTimer = setTimeout(() => {
          this.holdTimer = null;
          this.apply();
        }, left);
      }
    }

    if (mask === 0) {
      if (curMask) void client.stopManual(cornersOf(curMask));
      this.forget();
      return;
    }
    const dir = wantUp ? (fullUp ? Direction.FULL_UP : Direction.UP) : fullDown ? Direction.FULL_DOWN : Direction.DOWN;

    let runningDir = curDir;
    if (curMask && isUp(curDir) !== wantUp) {
      // Direction flips: close everything first, then open the new set.
      void client.stopManual(cornersOf(curMask));
      curMask = 0;
      runningDir = Direction.NONE;
    }
    const closeMask = curMask & ~mask;
    if (closeMask) void client.stopManual(cornersOf(closeMask));
    const openMask = mask & ~curMask;
    // A running set only ever speeds up (UP -> FULL_UP), as the DOWN session does.
    if (openMask || dir > runningDir) {
      runningDir = Math.max(runningDir, dir);
      void client.startManual(cornersOf(openMask || mask), runningDir);
    }
    this.openMask = mask;
    this.openDir = runningDir;
  }
}

function valid(source: number) {
  return Number.isInteger(source) && source >= 0 && source < ManualArbiter.MAX_SOURCES;
}
