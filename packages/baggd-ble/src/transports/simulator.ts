// In-memory fake manifold for UI development and tests. Speaks the same wire protocol as the real
// ECU (frames in, frames out) and roughly simulates pressures/heights responding to commands.

import {
  ACTION,
  ControlMode,
  Direction,
  FrameParser,
  PGN,
  SOURCE_ECU,
  SOURCE_PHONE,
  encodeFrame,
} from '../protocol.ts';
import type { Frame } from '../protocol.ts';
import type { ConnectedTransport } from '../suspension.ts';

const le16 = (v: number) => [v & 255, (v >> 8) & 255];
const le32 = (v: number) => [v & 255, (v >> 8) & 255, (v >> 16) & 255, (v >>> 24) & 255];
const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));

export interface SimulatorOptions {
  /** Start in pressure mode instead of height mode. */
  pressureMode?: boolean;
  /** Reply 0 to CONNECT. */
  rejectConnect?: boolean;
}

export function createSimulator(options: SimulatorOptions = {}): ConnectedTransport {
  const listeners = new Set<(b: Uint8Array) => void>();
  const records = new Map<string, number>();
  const key = (r: number, v: number) => `${r}/${v}`;

  // Height presets (0.1 %) and pressure presets (0.1 psi): preset p corner c -> var 1 + 4p + c
  const heightPresets = [
    [150, 150, 150, 150],
    [350, 350, 330, 330],
    [500, 500, 500, 500],
    [650, 650, 640, 640],
    [900, 900, 900, 900],
  ];
  const pressurePresets = [
    [200, 200, 300, 300],
    [450, 450, 550, 550],
    [600, 600, 700, 700],
    [800, 800, 900, 900],
    [1100, 1100, 1200, 1200],
  ];
  heightPresets.forEach((p, i) => p.forEach((v, c) => records.set(key(6, 1 + i * 4 + c), v)));
  pressurePresets.forEach((p, i) => p.forEach((v, c) => records.set(key(8, 1 + i * 4 + c), v)));
  // Display: rotation, units (psi), all-up/all-down = all corners, refresh rate, preset mode single
  [[6, 0], [7, 0], [8, 0], [9, 0], [10, 4], [12, 1]].forEach(([v, x]) => records.set(key(12, v), x));
  'SIM00012345'.padEnd(12, ' ').split('').forEach((ch, i) => records.set(key(18, 1 + i), ch.charCodeAt(0)));
  'A1B2'.split('').forEach((ch, i) => records.set(key(18, 17 + i), ch.charCodeAt(0)));
  // Calibration flags all "done"
  [[5, 14], [5, 15], [9, 1], [1, 9], [11, 17], [7, 26]].forEach(([r, v]) => records.set(key(r, v), r === 9 ? 0 : 1));

  const sim = {
    pressureMode: !!options.pressureMode,
    controller: 0,
    controlMode: ControlMode.HEIGHT_PRESET as number,
    modeParam: 0,
    sequence: 0,
    springs: [0, 0, 0, 0],
    direction: 0,
    lastManualAt: 0,
    height: [480, 480, 470, 470],
    pressure: [600, 600, 700, 700],
    target: null as number[] | null,
    tank: 1450,
    compressor: false,
    connected: true,
  };

  const emit = (pgn: number, data: number[]) => {
    if (!sim.connected) return;
    const f = encodeFrame(pgn, data, SOURCE_ECU);
    // Deliver asynchronously in 20-byte notifications, like BLE.
    for (let i = 0; i < f.length; i += 20) {
      const chunk = f.slice(i, i + 20);
      setTimeout(() => listeners.forEach((l) => l(chunk)), 5);
    }
  };

  const handle = (f: Frame) => {
    const d = f.data;
    switch (f.pgn) {
      case PGN.CONNECT:
        emit(PGN.CONNECT_REPLY, [options.rejectConnect ? 0 : 1, 0, 0, 0, 0, 0, 0, 0]);
        break;
      case PGN.CONTROLLER_STATUS: {
        sim.controller = SOURCE_PHONE;
        if (d[1] === 0xff) break;
        const [, mode, sub, seq] = d;
        const newCommand = seq !== sim.sequence;
        sim.controlMode = mode;
        sim.modeParam = sub;
        sim.sequence = seq;
        sim.compressor = ((d[4] >> 2) & 3) === 1;
        if (newCommand && (mode === ControlMode.HEIGHT_PRESET || mode === ControlMode.PRESSURE_PRESET) && sub < 5) {
          const rec = mode === ControlMode.PRESSURE_PRESET ? 8 : 6;
          sim.target = [0, 1, 2, 3].map((c) => records.get(key(rec, 1 + sub * 4 + c)) ?? 0);
          sim.pressureMode = mode === ControlMode.PRESSURE_PRESET;
        }
        if (mode === ControlMode.VALVES) sim.target = null;
        break;
      }
      case PGN.MANUAL_CONTROL:
        sim.springs = [0, 1, 2, 3].map((c) => (d[0] >> (c * 2)) & 3);
        sim.direction = d[1];
        sim.lastManualAt = Date.now();
        break;
      case PGN.EE_MEMORY:
        if (d[0] === ACTION.READ) {
          emit(PGN.EE_MEMORY_REPLY, [ACTION.READ_OK, d[1], d[2], ...le32(records.get(key(d[1], d[2])) ?? 0)]);
        } else if (d[0] === ACTION.WRITE) {
          records.set(key(d[1], d[2]), d[3] | (d[4] << 8) | (d[5] << 16));
          emit(PGN.EE_MEMORY_REPLY, [ACTION.WRITE_OK, d[1], d[2], d[3], d[4], d[5], d[6], 0]);
        } else if (d[0] === ACTION.COMMIT_FLASH) {
          setTimeout(() => emit(PGN.EE_MEMORY_REPLY, [ACTION.COMMIT_OK, 0, 0, 0, 0, 0, 0, 0]), 150);
        }
        break;
      case PGN.VARIABLE:
        if (d[0] === ACTION.READ) {
          const versions = [0x01030000, 0x02040100, 0x00000000, 0x01020300];
          emit(PGN.VARIABLE_REPLY, [ACTION.READ_OK, d[1], ...le32(versions[d[1]] ?? 0), 0, 0]);
        } else if (d[0] === ACTION.WRITE) {
          emit(PGN.VARIABLE_REPLY, [ACTION.WRITE_OK, d[1], d[2], 0, 0, 0, 0, 0]);
        }
        break;
      case PGN.EE_SECTOR_READ: {
        const out = [ACTION.READ_OK, d[1]];
        for (let i = 0; i < 31; i++) out.push(...le32(records.get(key(d[1], i)) ?? 0));
        emit(PGN.EE_SECTOR_REPLY, out);
        break;
      }
    }
  };

  const rx = new FrameParser(handle, SOURCE_PHONE);

  // Physics: 50 ms steps.
  const physics = setInterval(() => {
    // Valves close if the phone stops repeating the manual command (like a real dead-man switch).
    const manualActive = sim.controlMode === ControlMode.VALVES && Date.now() - sim.lastManualAt < 1200;
    let filling = false;
    for (let c = 0; c < 4; c++) {
      let dir = 0;
      if (manualActive && sim.springs[c]) {
        dir = sim.direction === Direction.UP || sim.direction === Direction.FULL_UP ? 1 : sim.direction ? -1 : 0;
      } else if (sim.target) {
        const err = sim.pressureMode ? sim.target[c] - sim.pressure[c] : sim.target[c] - sim.height[c];
        dir = Math.abs(err) < (sim.pressureMode ? 6 : 3) ? 0 : Math.sign(err);
      }
      if (dir > 0 && sim.tank > sim.pressure[c]) {
        sim.pressure[c] += 9;
        sim.tank -= 2;
        filling = true;
      } else if (dir < 0) {
        sim.pressure[c] -= 11;
      }
      sim.pressure[c] = clamp(sim.pressure[c], 0, 1500);
      // Height loosely follows pressure.
      const h = clamp(Math.round((sim.pressure[c] - (c < 2 ? 100 : 200)) / 1.0), 0, 1000);
      sim.height[c] += Math.round((h - sim.height[c]) * 0.25);
    }
    if (sim.target && !filling && sim.target.every((t, c) => Math.abs(t - (sim.pressureMode ? sim.pressure[c] : sim.height[c])) < 8)) {
      sim.target = null;
    }
    if (sim.tank < 1200 || sim.compressor) sim.tank = Math.min(1500, sim.tank + 3);
  }, 50);

  const broadcast = setInterval(() => {
    const isPressure = sim.pressureMode ? 1 : 0;
    emit(PGN.ECU_STATUS, [
      1 | (isPressure << 2),
      sim.controlMode,
      0,
      sim.controlMode,
      sim.modeParam,
      sim.controller,
      sim.sequence,
      0,
    ]);
    const jitter = () => Math.round((Math.random() - 0.5) * 4);
    emit(PGN.SPRING_PRESSURE, sim.pressure.flatMap((p) => le16(Math.max(0, p + jitter()))));
    emit(PGN.SPRING_HEIGHT, sim.height.flatMap((h) => le16(h)));
    emit(PGN.ANALOG_STATUS, [...le16(sim.tank), ...le16(500), ...le16(310), ...le16(0)]);
    const tgt = sim.target ?? (sim.pressureMode ? sim.pressure : sim.height);
    emit(sim.pressureMode ? PGN.TARGET_PRESSURE : PGN.TARGET_HEIGHT, tgt.flatMap((v) => le16(v)));
    emit(PGN.IO_STATUS, [0, 0, 0, sim.tank < 1200 || sim.compressor ? 1 : 0, 0, 0, 0, 0]);
  }, 100);

  const faults = setInterval(() => emit(PGN.ECU_FAULT, [0, 0, 0, sim.tank < 900 ? 4 : 0, 0, 0, 0, 0]), 1000);

  return {
    name: 'Simulated manifold',
    brand: '3p',
    async write(chunk) {
      if (chunk.length > 20) throw new Error('BLE writes must be <= 20 bytes');
      rx.push(chunk);
    },
    onData(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
    async disconnect() {
      sim.connected = false;
      clearInterval(physics);
      clearInterval(broadcast);
      clearInterval(faults);
    },
  };
}
