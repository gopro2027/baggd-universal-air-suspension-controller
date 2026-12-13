// Dances, phone presets and the move recorder, ported from the AirPlayground web app (@accord).
//
// Everything here drives the car through one Driver, which the app backs with moveMixed() on the
// DownClient (the same jog frames the touch buttons send) or the 3P ManifoldClient (the same manual
// valve frames, held at full speed). A 3P opens corners in one direction at a time, so when the
// driver can't mix, dance steps that raise and lower at once run as two halves (down, then up) and
// presets pulse corners going the same way together. Nothing here builds frames,
// writes the module's preset slots or changes its settings. The module's own safeguards stay in
// charge; these are extra limits on top:
// - nothing starts without a max corner PSI from the user (there is no default);
// - every run stops if a corner reads at or over that max, the tank drops under the user's minimum,
//   or a corner reaches its axle minimum, each for two readings in a row;
// - every run stops if live data goes stale, the link drops, or the app leaves the foreground;
// - no single move stays open longer than MAX_HOLD seconds.
//
// No React or React Native imports, so this file can be type-checked and tested on its own.

/** Corner bits, LF RF LR RR = 0..3, as in baggd-ble. */
export const LF = 1 << 0;
export const RF = 1 << 1;
export const LR = 1 << 2;
export const RR = 1 << 3;
export const FRONT = LF | RF;
export const REAR = LR | RR;
export const CORNER_LABELS = ['LF', 'RF', 'LR', 'RR'] as const;
const IDX = [0, 1, 2, 3] as const;
const isFront = (c: number) => c < 2;

export type Dir = 'up' | 'down';
export interface Move {
  /** Corner bits */
  mask: number;
  dir: Dir;
}
export interface Step {
  moves: Move[];
  /** Seconds */
  hold: number;
}
export interface Dance {
  id: string;
  name: string;
  kind: 'timed' | 'flip';
  detail: string;
  steps: Step[];
  /** Recorded dances replay with their own timing: no Move length, no leveling. */
  exact?: boolean;
  recorded?: boolean;
}

/** Latest reading from the car. Pressures in PSI, LF RF LR RR. */
export interface Reading {
  /** Seconds, when the last frame arrived. */
  t: number;
  psi: [number, number, number, number];
  tank: number | null;
}

/** What the runners drive. move() replaces the whole set; (0, 0) releases it. */
export interface Driver {
  reading(): Reading | null;
  move(up: number, down: number): Promise<boolean>;
  /** False when up and down can't be open at the same time (3P/3H). */
  canMix(): boolean;
}

/** Synchronous key/value storage (the hook loads it from AsyncStorage first). */
export interface KV {
  get<T>(key: string, fallback: T): T;
  set(key: string, value: unknown): void;
}

export const now = () => Date.now() / 1000;
const uuid = () => 'id-' + Math.random().toString(36).slice(2) + Date.now().toString(36);

/** Parse a number typed by the user; null when empty or not a number. */
export function num(text: unknown, min = -Infinity): number | null {
  if (text === null || text === undefined) return null;
  const v = parseFloat(String(text).trim());
  return Number.isFinite(v) && v >= min ? v : null;
}

const STALE_AFTER = 1.5;
/** Longest a single move may stay open. */
export const MAX_HOLD = 4.0;

// ------------------------------------------------------------------------------------------------
// Dances

const step = (moves: Move[], hold: number): Step => ({ moves, hold });
const pause = (hold: number): Step => ({ moves: [], hold });
const m = (mask: number, dir: Dir): Move => ({ mask, dir });
const together = (groups: Move[][], hold = 0.4) => groups.map((g) => step(g, hold));

const waveMoves: Array<[number, Dir]> = [
  [LF, 'up'], [RF, 'up'], [RR, 'up'], [LR, 'up'],
  [LF, 'down'], [RF, 'down'], [RR, 'down'], [LR, 'down'],
];

export const DANCES: Dance[] = [
  {
    id: 'wave', name: 'Wave', kind: 'timed',
    detail: 'A ripple around the car: left front, right front, right rear, left rear up, then back down in the same order.',
    steps: waveMoves.flatMap(([c, d]) => [step([m(c, d)], 0.4), pause(0.1)]),
  },
  {
    id: 'sway', name: 'Sway', kind: 'timed',
    detail: 'Rocks side to side: the left side rises while the right drops, then they swap. All four corners at once.',
    steps: together([
      [m(LF | LR, 'up'), m(RF | RR, 'down')],
      [m(LF | LR, 'down'), m(RF | RR, 'up')],
      [m(LF | LR, 'down'), m(RF | RR, 'up')],
      [m(LF | LR, 'up'), m(RF | RR, 'down')],
    ]),
  },
  {
    id: 'nod', name: 'Nod', kind: 'timed',
    detail: 'See-saws: the nose rises while the tail drops, then the other way.',
    steps: together([
      [m(FRONT, 'up'), m(REAR, 'down')],
      [m(FRONT, 'down'), m(REAR, 'up')],
      [m(FRONT, 'down'), m(REAR, 'up')],
      [m(FRONT, 'up'), m(REAR, 'down')],
    ]),
  },
  {
    id: 'twist', name: 'Twist', kind: 'timed',
    detail: 'Lifts opposite corners together, one diagonal then the other.',
    steps: together([
      [m(LF | RR, 'up')],
      [m(LF | RR, 'down')],
      [m(RF | LR, 'up')],
      [m(RF | LR, 'down')],
    ]),
  },
  {
    id: 'flipflop', name: 'Flip-Flop', kind: 'flip',
    detail: 'The right side fills to your high target while the left airs down to your low target, then they swap. It measures pressure as it goes, so it works with slow lines.',
    steps: [],
  },
  {
    id: 'maybach', name: 'Maybach', kind: 'timed',
    detail: 'A full bounce: the front starts up and the rear joins a split second later, so the whole car rises almost together, then drops the same way. Raise Move length for a bigger bounce. It levels itself.',
    steps: [
      step([m(FRONT, 'up')], 0.12),
      step([m(FRONT, 'up'), m(REAR, 'up')], 0.3),
      step([m(REAR, 'up')], 0.12),
      step([m(FRONT, 'down')], 0.12),
      step([m(FRONT, 'down'), m(REAR, 'down')], 0.3),
      step([m(REAR, 'down')], 0.12),
    ],
  },
  {
    id: 'hop', name: 'Hop', kind: 'timed',
    detail: 'The whole car rises and drops together, all four corners at once.',
    steps: [step([m(FRONT, 'up'), m(REAR, 'up')], 0.3), step([m(FRONT, 'down'), m(REAR, 'down')], 0.3)],
  },
  {
    id: 'maybach-classic', name: 'Maybach Classic', kind: 'timed',
    detail: 'The original bounce: front up, rear up, front down, rear down, each right after the other.',
    steps: [
      step([m(FRONT, 'up')], 0.3), step([m(REAR, 'up')], 0.3),
      step([m(FRONT, 'down')], 0.3), step([m(REAR, 'down')], 0.3),
    ],
  },
];

/** True if a step raises some corners while lowering others. */
const mixes = (s: Step) => s.moves.some((mv) => mv.dir === 'up') && s.moves.some((mv) => mv.dir === 'down');

/** For drivers that can't mix: each step that raises and lowers at once becomes two, down then up. */
export function splitMixed(dance: Dance): Dance {
  if (!dance.steps.some(mixes)) return dance;
  return {
    ...dance,
    steps: dance.steps.flatMap((s) =>
      mixes(s)
        ? [
            { moves: s.moves.filter((mv) => mv.dir === 'down'), hold: s.hold },
            { moves: s.moves.filter((mv) => mv.dir === 'up'), hold: s.hold },
          ]
        : [s],
    ),
  };
}

/** The dance's description, with a note when it will run split on this driver. */
export function danceDetail(dance: Dance, canMix: boolean): string {
  return !canMix && dance.steps.some(mixes) ? `${dance.detail} On 3P/3H each side moves in turn.` : dance.detail;
}

/** For drivers that can't mix: keep only corners going the same way as the first (largest error). */
function sameWay<T extends { err: number }>(picks: T[], canMix: boolean): T[] {
  return canMix || !picks.length ? picks : picks.filter((p) => p.err > 0 === picks[0].err > 0);
}

const FLIP = { tolerance: 6, overshoot: 10, settle: 0.6, dwell: 0.8, timeout: 150 };
const LEVEL = { p: 0.006, d: 0.02, stepMax: 0.15 };

// ------------------------------------------------------------------------------------------------
// Limits, shared by dances and phone presets

export interface LimitValues {
  maxCorner: string;
  minTank: string;
  axleOn: boolean;
  frontMin: string;
  rearMin: string;
  flipHigh: string;
  flipLow: string;
  moveLength: number;
  gap: number;
  cycles: number;
  loop: boolean;
}

const LIMIT_DEFAULTS: LimitValues = {
  maxCorner: '', minTank: '', axleOn: false, frontMin: '', rearMin: '',
  flipHigh: '100', flipLow: '0', moveLength: 1, gap: 0.1, cycles: 3, loop: false,
};

export class Limits {
  v: LimitValues;
  constructor(private readonly kv: KV) {
    this.v = { ...LIMIT_DEFAULTS, ...kv.get<Partial<LimitValues>>('ap.limits', {}) };
  }
  set<K extends keyof LimitValues>(key: K, value: LimitValues[K]) {
    this.v = { ...this.v, [key]: value };
    this.kv.set('ap.limits', this.v);
  }
  get maxCorner() { return num(this.v.maxCorner, 1); }
  get minTank() { return num(this.v.minTank, 1); }
  get frontMin() { return this.v.axleOn ? num(this.v.frontMin, 1) : null; }
  get rearMin() { return this.v.axleOn ? num(this.v.rearMin, 1) : null; }
  axleMin(c: number) { return isFront(c) ? this.frontMin : this.rearMin; }
  get flipHigh() { return num(this.v.flipHigh, 0); }
  get flipLow() { return num(this.v.flipLow, 0); }
}

/** Max corner, min tank and axle minimums, each needing two new readings in a row. */
export class Guard {
  private lastT = 0;
  private over = 0;
  private tankLow = 0;
  private low = 0;
  constructor(private readonly limits: Limits) {}
  reset() { this.lastT = 0; this.over = 0; this.tankLow = 0; this.low = 0; }
  check(r: Reading): string | null {
    if (!r.t || r.t === this.lastT) return null;
    this.lastT = r.t;
    const L = this.limits;
    let worst = 0;
    for (const c of IDX) if (r.psi[c] > r.psi[worst]) worst = c;
    this.over = L.maxCorner && r.psi[worst] >= L.maxCorner ? this.over + 1 : 0;
    if (this.over >= 2) return `${CORNER_LABELS[worst]} read ${r.psi[worst]} PSI, your max is ${L.maxCorner}`;
    this.tankLow = L.minTank && r.tank !== null && r.tank <= L.minTank ? this.tankLow + 1 : 0;
    if (this.tankLow >= 2) return `the tank fell to ${r.tank} PSI, your minimum is ${L.minTank}`;
    const low = IDX.find((c) => L.axleMin(c) !== null && r.psi[c] <= (L.axleMin(c) as number));
    this.low = low !== undefined ? this.low + 1 : 0;
    if (low !== undefined && this.low >= 2) {
      return `${CORNER_LABELS[low]} read ${r.psi[low]} PSI, your ${isFront(low) ? 'front' : 'rear'} minimum is ${L.axleMin(low)}`;
    }
    return null;
  }
}

// ------------------------------------------------------------------------------------------------
// Pulser: holds a set of moves open, each for its own time, through the Driver.

class Pulser {
  private moves: Move[] = [];
  private ends: number[] = [];
  private startedAt = 0;
  private sentUp = 0;
  private sentDown = 0;
  /** Called when the driver refuses a move. */
  onRefused: () => void = () => {};

  constructor(private readonly driver: Driver) {}

  get active() { return this.moves.length > 0; }

  /** False if two moves share a corner or there is nothing to do. */
  begin(moves: Move[], durations: number[]): boolean {
    let used = 0;
    for (const mv of moves) {
      if (mv.mask & used) return false;
      used |= mv.mask;
    }
    if (!moves.length) return false;
    const t = now();
    this.moves = moves.slice();
    this.ends = durations.map((d) => t + Math.min(d, MAX_HOLD));
    this.startedAt = t;
    this.sentUp = -1;
    this.sentDown = -1;
    this.tick();
    return true;
  }

  /** Closes everything that is open. */
  end() {
    const wasOpen = this.sentUp > 0 || this.sentDown > 0 || this.moves.length > 0;
    this.moves = [];
    this.ends = [];
    this.sentUp = 0;
    this.sentDown = 0;
    if (wasOpen) void this.driver.move(0, 0);
  }

  tick() {
    if (!this.moves.length) return;
    const t = now();
    if (t - this.startedAt > MAX_HOLD) return this.end();
    let up = 0;
    let down = 0;
    this.moves.forEach((mv, i) => {
      if (t < this.ends[i]) {
        if (mv.dir === 'up') up |= mv.mask;
        else down |= mv.mask;
      }
    });
    if (!(up | down)) return this.end();
    if (up === this.sentUp && down === this.sentDown) return;
    this.sentUp = up;
    this.sentDown = down;
    void this.driver.move(up, down).then((ok) => {
      if (!ok && this.moves.length) {
        this.end();
        this.onRefused();
      }
    });
  }
}

// ------------------------------------------------------------------------------------------------
// One owner for every automated run, so a dance and a preset can't overlap.

export class Automation {
  readonly limits: Limits;
  readonly dances: DanceRunner;
  readonly presets: PresetRunner;
  readonly store: PresetStore;
  readonly recorder: Recorder;
  /** Name of whatever is running, or null. */
  busy: string | null = null;
  /** Bumped on every change, for re-rendering. */
  revision = 0;
  private readonly listeners = new Set<() => void>();
  log: (text: string) => void = () => {};

  constructor(readonly driver: Driver, kv: KV) {
    this.limits = new Limits(kv);
    this.dances = new DanceRunner(this);
    this.presets = new PresetRunner(this, kv);
    this.store = new PresetStore(kv);
    this.recorder = new Recorder(this, kv);
  }

  subscribe(fn: () => void) {
    this.listeners.add(fn);
    return () => { this.listeners.delete(fn); };
  }
  changed() {
    this.revision++;
    for (const fn of [...this.listeners]) fn();
  }

  /** Live data within the last 1.5 s. */
  fresh(): Reading | null {
    const r = this.driver.reading();
    return r && r.t > 0 && now() - r.t < STALE_AFTER ? r : null;
  }

  get canStart() { return !!this.fresh() && !!this.limits.maxCorner && !this.busy; }

  tick() {
    this.dances.tick();
    this.presets.tick();
  }

  /** Stop everything (link lost, app in background, disconnect). */
  stopAll(reason: string) {
    this.dances.stop(reason);
    this.presets.stop(reason);
    if (this.recorder.recording) this.recorder.stop();
  }
}

// ------------------------------------------------------------------------------------------------

interface LevelState {
  ref: number[] | null;
  sum: number[];
  count: number;
  prevErr: { front?: number; rear?: number };
  scale: { front: number; rear: number };
  lastT: number;
}

export class DanceRunner {
  running: Dance | null = null;
  message = '';
  cycle = 0;
  private readonly guard: Guard;
  private readonly pulser: Pulser;
  private stepIndex = 0;
  private stepStart = 0;
  private currentHold = 0;
  private level: LevelState = newLevel();
  private flip = { phase: 0, state: 'choose' as 'choose' | 'pulsing' | 'settling' | 'dwell', until: 0, phaseStart: 0 };

  constructor(private readonly a: Automation) {
    this.guard = new Guard(a.limits);
    this.pulser = new Pulser(a.driver);
    this.pulser.onRefused = () => this.stop('the move was refused', true);
  }

  private note(text: string) {
    this.message = text;
    this.a.log(`DANCE blocked: ${text}`);
    this.a.changed();
  }

  start(dance: Dance) {
    const a = this.a;
    const L = a.limits;
    if (this.running) return;
    if (!a.fresh()) return this.note('Connect and wait for live data first.');
    if (a.busy) return this.note('Another dance or preset is already running.');
    const max = L.maxCorner;
    if (!max) return this.note('Enter your max corner PSI first.');
    if (dance.kind === 'flip') {
      const hi = L.flipHigh;
      const lo = L.flipLow;
      if (hi === null || lo === null || hi < lo + 10) return this.note('Set the Flip-Flop targets. High must be at least 10 PSI above low.');
      if (hi + FLIP.overshoot > max) return this.note(`Your max corner PSI must be at least ${FLIP.overshoot} above the Flip-Flop high target.`);
      const floor = Math.max(L.frontMin || 0, L.rearMin || 0);
      if (floor && lo < floor + FLIP.overshoot) return this.note(`The Flip-Flop low target must be at least ${FLIP.overshoot} above your axle minimums.`);
    }
    this.running = a.driver.canMix() ? dance : splitMixed(dance);
    a.busy = dance.name;
    this.cycle = 1;
    this.stepIndex = 0;
    this.guard.reset();
    this.message = `Running ${dance.name}`;
    this.level = newLevel();
    a.log(`DANCE start: ${dance.name} (${L.v.loop ? 'until stopped' : `${L.v.cycles} cycle(s)`})`);
    if (dance.kind === 'flip') this.flip = { phase: 0, state: 'choose', until: 0, phaseStart: now() };
    else this.beginStep(now());
    a.changed();
  }

  stop(reason = 'stopped', alert = false) {
    if (!this.running) return;
    const name = this.running.name;
    this.pulser.end();
    this.running = null;
    this.a.busy = null;
    this.message = `Stopped: ${reason}`;
    this.a.log(`DANCE end: ${name} (${reason})${alert ? ' !' : ''}`);
    this.a.changed();
  }

  tick() {
    const d = this.running;
    if (!d) return;
    const r = this.a.fresh();
    if (!r) return this.stop('link or live data lost', true);
    const v = this.guard.check(r);
    if (v) return this.stop(v, true);
    this.pulser.tick();
    if (!this.running) return;
    if (d.kind === 'flip') return this.tickFlip(r);
    // Level: average each corner over a cycle.
    if (r.t !== this.level.lastT) {
      this.level.lastT = r.t;
      for (const c of IDX) this.level.sum[c] += r.psi[c];
      this.level.count++;
    }
    if (now() - this.stepStart >= this.currentHold) {
      this.pulser.end();
      this.stepIndex++;
      this.beginStep(this.stepStart + this.currentHold);
    }
  }

  private baseLength(s: Step) {
    const L = this.a.limits.v;
    const exact = !!this.running?.exact;
    if (!s.moves.length) return exact ? s.hold : L.gap;
    return exact ? Math.max(0.1, s.hold) : Math.max(0.1, s.hold * L.moveLength);
  }

  private levelFactor(mv: Move) {
    if (this.running?.exact) return 1;
    const front = (mv.mask & FRONT) !== 0;
    const s = this.level.scale[front ? 'front' : 'rear'];
    return mv.dir === 'up' ? s : 1 / s;
  }

  private updateLevel() {
    const lv = this.level;
    const { count, sum } = lv;
    lv.sum = [0, 0, 0, 0];
    lv.count = 0;
    if (this.running?.exact || count < 3) return;
    const avg = sum.map((x) => x / count);
    if (!lv.ref) {
      lv.ref = avg;
      return;
    }
    for (const end of ['front', 'rear'] as const) {
      const cs = end === 'front' ? [0, 1] : [2, 3];
      const err = cs.reduce((acc, c) => acc + (avg[c] - (lv.ref as number[])[c]), 0) / cs.length; // negative = sinking
      const prev = lv.prevErr[end] ?? err;
      lv.prevErr[end] = err;
      let change = -(LEVEL.p * err + LEVEL.d * (err - prev));
      change = Math.max(-LEVEL.stepMax, Math.min(LEVEL.stepMax, change));
      lv.scale[end] = Math.min(2, Math.max(0.5, lv.scale[end] * (1 + change)));
    }
  }

  private beginStep(boundary: number) {
    const d = this.running;
    if (!d) return;
    const L = this.a.limits;
    if (this.stepIndex >= d.steps.length) {
      this.stepIndex = 0;
      this.updateLevel();
      this.cycle++;
      if (!L.v.loop && this.cycle > L.v.cycles) return this.stop('finished');
      this.a.changed();
    }
    const s = d.steps[this.stepIndex];
    const t = now();
    this.stepStart = t - boundary < 0.1 ? boundary : t;
    if (!s.moves.length) {
      this.currentHold = this.baseLength(s);
      return;
    }
    const r = this.a.fresh();
    if (!r) return this.stop('link or live data lost', true);
    for (const mv of s.moves) {
      for (const c of IDX) {
        if (!(mv.mask & (1 << c))) continue;
        const v = r.psi[c];
        if (mv.dir === 'up' && L.maxCorner && v >= L.maxCorner) {
          return this.stop(`${CORNER_LABELS[c]} was at ${v} PSI before an up-move, your max is ${L.maxCorner}`, true);
        }
        const floor = L.axleMin(c);
        if (mv.dir === 'down' && floor !== null && v <= floor) {
          return this.stop(`${CORNER_LABELS[c]} was at ${v} PSI before a down-move, at its axle minimum`, true);
        }
      }
    }
    const slot = this.baseLength(s);
    const durations = s.moves.map((mv) => slot * this.levelFactor(mv));
    this.currentHold = Math.max(...durations);
    if (!this.pulser.begin(s.moves, durations)) this.stop('the move was refused', true);
  }

  // Flip-Flop: closed loop on pressure, two corners at a time.

  private flipTargets(): number[] {
    const hi = this.a.limits.flipHigh as number;
    const lo = this.a.limits.flipLow as number;
    const rightHigh = this.flip.phase === 0;
    // LF RF LR RR
    return rightHigh ? [lo, hi, lo, hi] : [hi, lo, hi, lo];
  }

  private flipDone(cur: number, target: number) {
    if (target <= (this.a.limits.flipLow ?? 0) + 0.5) return cur <= target + FLIP.tolerance;
    return cur >= target - FLIP.tolerance && cur <= target + FLIP.overshoot;
  }

  private tickFlip(r: Reading) {
    const f = this.flip;
    const L = this.a.limits;
    const t = now();
    if (t - f.phaseStart > FLIP.timeout) return this.stop("couldn't reach the targets in time", true);
    if (f.state === 'pulsing') {
      if (!this.pulser.active || t >= f.until) {
        this.pulser.end();
        f.state = 'settling';
        f.until = t + Math.max(L.v.gap, FLIP.settle);
      }
    } else if (f.state === 'settling') {
      if (t >= f.until && r.t >= f.until) f.state = 'choose';
    } else if (f.state === 'dwell') {
      if (t >= f.until) {
        f.phase = 1 - f.phase;
        f.phaseStart = t;
        f.state = 'choose';
        if (f.phase === 0) {
          this.cycle++;
          if (!L.v.loop && this.cycle > L.v.cycles) return this.stop('finished');
          this.a.changed();
        }
      }
    } else {
      const targets = this.flipTargets();
      const pending = [1, 3, 0, 2] // RF RR LF LR
        .map((c) => ({ c, cur: r.psi[c], err: targets[c] - r.psi[c] }))
        .filter((p) => !this.flipDone(p.cur, targets[p.c]));
      if (!pending.length) {
        f.state = 'dwell';
        f.until = t + FLIP.dwell;
        return;
      }
      const picks = sameWay(pending.sort((x, y) => Math.abs(y.err) - Math.abs(x.err)), this.a.driver.canMix()).slice(0, 2);
      const moves: Move[] = [];
      const durations: number[] = [];
      for (const p of picks) {
        const dir: Dir = p.err > 0 ? 'up' : 'down';
        if (dir === 'up' && p.cur >= (L.maxCorner as number)) return this.stop(`${CORNER_LABELS[p.c]} is at your max PSI`, true);
        const size = Math.abs(p.err);
        const base = size > 30 ? 0.8 : size > 12 ? 0.5 : 0.25;
        moves.push(m(1 << p.c, dir));
        durations.push(Math.max(0.2, base * L.v.moveLength));
      }
      if (!this.pulser.begin(moves, durations)) return this.stop('the move was refused', true);
      f.state = 'pulsing';
      f.until = t + Math.max(...durations);
    }
  }
}

function newLevel(): LevelState {
  return { ref: null, sum: [0, 0, 0, 0], count: 0, prevErr: {}, scale: { front: 1, rear: 1 }, lastT: 0 };
}

// ------------------------------------------------------------------------------------------------
// Recorder: records manual moves (touch or controller) and plays them back with the same timing.

export interface RecordedMove {
  up: number;
  down: number;
  hold: number;
  pauseBefore: number;
}
export interface Recording {
  id: string;
  name: string;
  moves: RecordedMove[];
}

export class Recorder {
  static readonly MAX_MOVES = 60;
  static readonly MAX_SECONDS = 90;
  saved: Recording[];
  recording = false;
  draft: RecordedMove[] = [];
  private current: { up: number; down: number; start: number } | null = null;
  private lastEnd: number | null = null;
  private startedAt = 0;

  constructor(private readonly a: Automation, private readonly kv: KV) {
    this.saved = kv.get<Recording[]>('ap.recordings', []);
  }

  start() {
    if (this.a.busy) return;
    this.recording = true;
    this.draft = [];
    this.current = null;
    this.lastEnd = null;
    this.startedAt = now();
    this.a.changed();
  }

  stop() {
    if (this.current) this.append(this.current, now());
    this.current = null;
    this.recording = false;
    this.a.changed();
  }

  discard() {
    this.recording = false;
    this.draft = [];
    this.current = null;
    this.a.changed();
  }

  /** What the manual controls have open now (corner bits). Called often; only changes count. */
  observe(up: number, down: number) {
    if (!this.recording) return;
    const cur = this.current;
    if (cur && cur.up === up && cur.down === down) return;
    if (!cur && !(up | down)) return;
    const t = now();
    if (cur) this.append(cur, t);
    this.current = up | down ? { up, down, start: t } : null;
    if (this.draft.length >= Recorder.MAX_MOVES || t - this.startedAt > Recorder.MAX_SECONDS) this.stop();
    else this.a.changed();
  }

  private append(c: { up: number; down: number; start: number }, end: number) {
    const pauseBefore = this.lastEnd === null ? 0 : Math.max(0, c.start - this.lastEnd);
    this.draft.push({ up: c.up, down: c.down, hold: Math.max(0.1, end - c.start), pauseBefore: Math.min(pauseBefore, 3) });
    this.lastEnd = end;
  }

  get draftSeconds() {
    return this.draft.reduce((acc, mv) => acc + mv.hold + mv.pauseBefore, 0);
  }

  save(name: string) {
    if (!this.draft.length) return;
    this.saved = [...this.saved, { id: uuid(), name: name.trim() || `Dance ${this.saved.length + 1}`, moves: this.draft }];
    this.kv.set('ap.recordings', this.saved);
    this.draft = [];
    this.a.changed();
  }

  remove(id: string) {
    this.saved = this.saved.filter((x) => x.id !== id);
    this.kv.set('ap.recordings', this.saved);
    this.a.changed();
  }

  danceFrom(rec: Recording): Dance {
    const steps: Step[] = [];
    for (const mv of rec.moves) {
      if (mv.pauseBefore > 0.05) steps.push(pause(mv.pauseBefore));
      const moves: Move[] = [];
      if (mv.up) moves.push(m(mv.up, 'up'));
      if (mv.down) moves.push(m(mv.down, 'down'));
      steps.push(step(moves, mv.hold));
    }
    return { id: rec.id, name: rec.name, kind: 'timed', exact: true, recorded: true, detail: `${rec.moves.length} moves, recorded`, steps };
  }
}

// ------------------------------------------------------------------------------------------------
// Phone presets: extra presets kept on the phone, reached in small checked steps, two corners at a
// time. The car's own presets (gears) are untouched and still applied by the module itself.

export interface PhonePreset {
  id: string;
  name: string;
  /** PSI, LF RF LR RR */
  psi: [number, number, number, number];
}

export class PresetStore {
  list: PhonePreset[];
  constructor(private readonly kv: KV) {
    this.list = kv.get<PhonePreset[]>('ap.presets', []);
  }
  private save() { this.kv.set('ap.presets', this.list); }
  add(name: string, psi: PhonePreset['psi']) {
    this.list = [...this.list, { id: uuid(), name: name.trim() || `Preset ${this.list.length + 1}`, psi }];
    this.save();
  }
  update(id: string, patch: Partial<Omit<PhonePreset, 'id'>>) {
    this.list = this.list.map((p) => (p.id === id ? { ...p, ...patch } : p));
    this.save();
  }
  remove(id: string) {
    this.list = this.list.filter((p) => p.id !== id);
    this.save();
  }
}

const P = { overshoot: 10, settle: 0.6, dwell: 0.8, timeout: 150, maxPulses: 30 };

export class PresetRunner {
  running: PhonePreset | null = null;
  message = '';
  detail = '';
  tolerance: number;
  private readonly guard: Guard;
  private readonly pulser: Pulser;
  private targets: number[] = [0, 0, 0, 0];
  private phase: 'choose' | 'pulsing' | 'settling' | 'dwell' = 'choose';
  private until = 0;
  private startedAt = 0;
  private lastDir: Array<Dir | null> = [null, null, null, null];
  private reversals = [0, 0, 0, 0];
  private pulses = [0, 0, 0, 0];
  private dwellConfirmed = false;

  constructor(private readonly a: Automation, private readonly kv: KV) {
    this.tolerance = kv.get<number>('ap.presetTolerance', 6);
    this.guard = new Guard(a.limits);
    this.pulser = new Pulser(a.driver);
    this.pulser.onRefused = () => this.stop('the move was refused', true);
  }

  setTolerance(v: number) {
    this.tolerance = v;
    this.kv.set('ap.presetTolerance', v);
    this.a.changed();
  }

  private note(text: string) {
    this.message = text;
    this.a.log(`PRESET blocked: ${text}`);
    this.a.changed();
  }

  start(preset: PhonePreset) {
    const a = this.a;
    const max = a.limits.maxCorner;
    if (this.running) return;
    if (!a.fresh()) return this.note('Connect and wait for live data first.');
    if (a.busy) return this.note('A dance or another preset is already running.');
    if (!max) return this.note('Enter your max corner PSI on the Dance tab first.');
    if (preset.psi.some((v) => !(v >= 0))) return this.note('Every target needs a number of 0 or more.');
    const top = Math.max(...preset.psi);
    if (top + P.overshoot > max) return this.note(`Your max corner PSI must be at least ${P.overshoot} above the highest target (${top}).`);
    for (const c of IDX) {
      const floor = a.limits.axleMin(c);
      if (floor !== null && preset.psi[c] <= floor) return this.note(`${CORNER_LABELS[c]}'s target is at or under your axle minimum (${floor}).`);
    }
    this.targets = preset.psi.slice();
    this.running = preset;
    a.busy = preset.name;
    this.phase = 'choose';
    this.until = 0;
    this.startedAt = now();
    this.lastDir = [null, null, null, null];
    this.reversals = [0, 0, 0, 0];
    this.pulses = [0, 0, 0, 0];
    this.dwellConfirmed = false;
    this.guard.reset();
    this.message = '';
    this.detail = '';
    a.log(`PRESET start: ${preset.name}`);
    a.changed();
  }

  stop(reason = 'stopped', alert = false) {
    if (!this.running) return;
    const name = this.running.name;
    this.pulser.end();
    this.running = null;
    this.a.busy = null;
    this.detail = '';
    this.message = reason === 'finished' ? `Done: ${name}` : `Stopped: ${reason}`;
    this.a.log(`PRESET end: ${name} (${reason})${alert ? ' !' : ''}`);
    this.a.changed();
  }

  private window(c: number) {
    return this.reversals[c] >= 1 ? this.tolerance * 1.6 : this.tolerance;
  }

  private isDone(c: number, cur: number) {
    const target = this.targets[c];
    if (target <= 0.5) return cur <= this.window(c);
    return Math.abs(target - cur) <= this.window(c);
  }

  tick() {
    if (!this.running) return;
    const r = this.a.fresh();
    if (!r) return this.stop('link or live data lost', true);
    const v = this.guard.check(r);
    if (v) return this.stop(v, true);
    const t = now();
    if (t - this.startedAt > P.timeout) return this.stop("couldn't reach the targets in time", true);
    this.pulser.tick();
    if (!this.running) return;
    if (this.phase === 'pulsing') {
      if (!this.pulser.active || t >= this.until) {
        this.pulser.end();
        this.phase = 'settling';
        this.until = t + Math.max(this.a.limits.v.gap, P.settle);
      }
    } else if (this.phase === 'settling' || this.phase === 'dwell') {
      if (t >= this.until && r.t >= this.until) this.phase = 'choose';
    } else {
      this.choose(r, t);
    }
  }

  private choose(r: Reading, t: number) {
    const L = this.a.limits;
    const pending: Array<{ c: number; cur: number; err: number }> = [];
    for (const c of IDX) {
      const cur = r.psi[c];
      if (!Number.isFinite(cur)) return this.stop('a corner reading is missing', true);
      if (!this.isDone(c, cur)) pending.push({ c, cur, err: this.targets[c] - cur });
    }
    if (!pending.length) {
      if (this.dwellConfirmed) return this.stop('finished');
      this.dwellConfirmed = true;
      this.phase = 'dwell';
      this.until = t + P.dwell;
      return;
    }
    this.dwellConfirmed = false;
    const picks = sameWay(pending.sort((x, y) => Math.abs(y.err) - Math.abs(x.err)), this.a.driver.canMix()).slice(0, 2);
    const moves: Move[] = [];
    const durations: number[] = [];
    const parts: string[] = [];
    for (const p of picks) {
      if (this.pulses[p.c] >= P.maxPulses) return this.stop(`${CORNER_LABELS[p.c]} would not settle`, true);
      const dir: Dir = p.err > 0 ? 'up' : 'down';
      if (dir === 'up' && p.cur >= (L.maxCorner as number)) return this.stop(`${CORNER_LABELS[p.c]} is at your max PSI`, true);
      const last = this.lastDir[p.c];
      if (last && last !== dir) this.reversals[p.c]++;
      this.lastDir[p.c] = dir;
      this.pulses[p.c]++;
      const size = Math.abs(p.err);
      const base = size > 40 ? 0.8 : size > 20 ? 0.5 : size > 10 ? 0.3 : 0.2;
      durations.push(Math.max(0.2, base * L.v.moveLength));
      moves.push(m(1 << p.c, dir));
      parts.push(`${CORNER_LABELS[p.c]} ${dir} ${p.cur}→${this.targets[p.c]}`);
    }
    if (!this.pulser.begin(moves, durations)) return this.stop('the move was refused', true);
    this.phase = 'pulsing';
    this.until = t + Math.max(...durations);
    this.detail = parts.join(', ');
    this.a.changed();
  }
}
