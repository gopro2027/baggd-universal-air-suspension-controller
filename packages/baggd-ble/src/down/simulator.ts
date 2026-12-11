// In-memory fake DOWN module: frames in, frames out, with rough pressure physics. TypeScript port
// of firmware/lib/down/src/down_simulator.*. DownSimulator takes time as an argument (for tests);
// createDownSimulator() wraps it in timers as a ManifoldTransport for UIs.

import type { ConnectedTransport } from '../suspension.ts';
import { FrameParser, Header, PIN_SLOT, checksum } from './protocol.ts';

const TELEMETRY_MS = 150;
/** A jog stays active this long after its last repeat. */
const JOG_HOLD_MS = 350;
/** psi per second */
const JOG_RATE = 12;
const PRESET_RATE = 15;

function makeFrame(body: number[]): Uint8Array {
  const out = new Uint8Array(body.length + 1);
  out.set(body.map((b) => b & 0xff));
  out[body.length] = checksum(out, body.length);
  return out;
}

const clampPsi = (v: number) => (v < 0 ? 0 : v > 255 ? 255 : Math.floor(v + 0.5));

export interface DownSimulatorOptions {
  /** Never sends anything. */
  silent?: boolean;
  /** Telemetry starts only after the first frame from the controller. */
  needsWake?: boolean;
}

export class DownSimulator {
  options: DownSimulatorOptions;
  /** Every frame the controller sent. */
  received: Uint8Array[] = [];
  pinHi = 0;
  pinLo = 0;
  loweredFlat = false;

  private readonly out: (frame: Uint8Array) => void;
  private readonly rx: FrameParser;
  private now = 0;
  private lastTelemetry = 0;
  private lastPhysics = 0;
  private lastJogAt = 0;
  private awake: boolean;
  /** lf lr rr rf */
  private psi = [60, 58, 58, 61];
  private tank = 150;
  private gears = [
    [40, 40, 40, 40],
    [60, 58, 58, 60],
    [80, 78, 78, 80],
    [95, 92, 92, 95],
    [110, 110, 110, 110],
  ];
  /** ignition on, gear 2; all gears on; drop off */
  private settingsBytes = [0x04, 0x00, 0x00, 0x04];
  private activeGear = 0;
  private jogDir = [0, 0, 0, 0];
  private targeting = false;
  private target = [0, 0, 0, 0];

  constructor(toController: (frame: Uint8Array) => void, options: DownSimulatorOptions = {}) {
    this.out = toController;
    this.options = options;
    this.awake = !options.needsWake;
    this.rx = new FrameParser((f) => {
      this.received.push(f);
      this.awake = true;
      this.handle(f);
    });
  }

  /** psi, lf lr rr rf order */
  pressure(i: number): number {
    return this.psi[i];
  }
  /** Stored gear n (1-5), corner i in lf lr rr rf order. */
  gear(n: number, i: number): number {
    return this.gears[n - 1][i];
  }
  settings(): number[] {
    return this.settingsBytes.slice();
  }

  /** Bytes written by the controller (one or more whole frames). */
  receive(bytes: ArrayLike<number>, now: number): void {
    this.now = now;
    this.rx.push(bytes);
  }

  tick(now: number): void {
    this.now = now;
    const dt = this.lastPhysics ? (now - this.lastPhysics) / 1000 : 0;
    this.lastPhysics = now;

    if (now - this.lastJogAt > JOG_HOLD_MS) this.jogDir = [0, 0, 0, 0];
    for (let i = 0; i < 4; i++) {
      if (this.jogDir[i] > 0 && this.tank > this.psi[i]) {
        this.psi[i] += JOG_RATE * dt;
        this.tank -= 0.3 * JOG_RATE * dt;
      } else if (this.jogDir[i] < 0) {
        this.psi[i] -= JOG_RATE * dt;
      } else if (this.targeting) {
        const diff = this.target[i] - this.psi[i];
        const step = PRESET_RATE * dt;
        this.psi[i] += diff > step ? step : diff < -step ? -step : diff;
      }
      if (this.psi[i] < 0) this.psi[i] = 0;
    }
    if (this.tank < 150) this.tank += 2 * dt; // compressor

    if (this.awake && now - this.lastTelemetry >= TELEMETRY_MS) {
      this.lastTelemetry = now;
      this.emit(
        makeFrame([
          Header.TELEMETRY,
          this.activeGear,
          clampPsi(this.tank),
          clampPsi(this.psi[0]),
          clampPsi(this.psi[1]),
          clampPsi(this.psi[2]),
          clampPsi(this.psi[3]),
        ]),
      );
    }
  }

  private emit(f: Uint8Array) {
    if (!this.options.silent) this.out(f);
  }

  private handle(f: Uint8Array) {
    switch (f[0]) {
      case Header.COMMAND: {
        const a = f[1];
        const b = f[2];
        if (a === 0x18 && b >= 1 && b <= 5) {
          this.activeGear = b;
          this.targeting = true;
          this.target = this.gears[b - 1].slice();
        } else if (a === b && a >= 0xd1 && a <= 0xd5) {
          const n = a - 0xd0;
          this.emit(makeFrame([Header.SLOT, n, ...this.gears[n - 1]]));
        } else if (a === 0xd6 && b === 0xd6) {
          this.emit(makeFrame([Header.SLOT, PIN_SLOT, this.pinHi, this.pinLo, 0, 0]));
        } else if (a === 0x5d && b === 0x5d) {
          this.emit(makeFrame([Header.SETTINGS, ...this.settingsBytes]));
        } else if (a === 0x13 && b === 0x13) {
          this.loweredFlat = true;
          this.activeGear = 0;
          this.targeting = true;
          this.target = [5, 5, 5, 5];
        } else if (a === b && a >= 0x06 && a <= 0x11) {
          // jog: even = up, odd = down. Targets in lf lr rr rf order.
          const d = (a & 1) === 0 ? 1 : -1;
          const base = a & ~1;
          const map: Array<[number, number]> = [
            [0x0a, 1 << 0],
            [0x10, 1 << 1],
            [0x0e, 1 << 2],
            [0x08, 1 << 3],
            [0x06, (1 << 0) | (1 << 3)],
            [0x0c, (1 << 1) | (1 << 2)],
          ];
          for (const [code, mask] of map) {
            if (code === base) for (let i = 0; i < 4; i++) if (mask & (1 << i)) this.jogDir[i] = d;
          }
          this.lastJogAt = this.now;
          this.activeGear = 0;
          this.targeting = false;
        }
        break;
      }
      case Header.SLOT:
        if (f[1] === PIN_SLOT) {
          this.pinHi = f[2];
          this.pinLo = f[3];
        } else if (f[1] >= 1 && f[1] <= 5) {
          this.gears[f[1] - 1] = [f[2], f[3], f[4], f[5]];
        }
        break;
      case Header.SETTINGS_WRITE:
        this.settingsBytes = [f[1], f[2], f[3], f[4]];
        break;
      default:
        break;
    }
  }
}

/** A simulated DOWN module behind a ManifoldTransport, driven by real timers. */
export function createDownSimulator(options: DownSimulatorOptions = {}): ConnectedTransport {
  const listeners = new Set<(b: Uint8Array) => void>();
  let connected = true;
  const sim = new DownSimulator((frame) => {
    if (!connected) return;
    // Deliver asynchronously, like a BLE notification.
    setTimeout(() => listeners.forEach((l) => l(frame)), 5);
  }, options);
  const timer = setInterval(() => sim.tick(Date.now()), 20);

  return {
    name: 'Simulated DOWN module',
    brand: 'down',
    async write(bytes) {
      if (bytes.length > 8) throw new Error('DOWN frames are at most 8 bytes');
      sim.receive(bytes, Date.now());
    },
    onData(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
    async disconnect() {
      connected = false;
      clearInterval(timer);
    },
  };
}
