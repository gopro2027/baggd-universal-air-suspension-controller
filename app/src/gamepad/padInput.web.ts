// Web: the browser Gamepad API, polled every 16 ms. Browsers hide a pad until one of its buttons is
// pressed. Polling runs on a timer, not requestAnimationFrame: a browser can slow frames to one a
// second while the page still counts as visible, and a release must not wait for the next frame.
import { neutralPad } from 'baggd-ble';
import type { PadInput, PadSnapshot } from './types';

const available = () => typeof navigator !== 'undefined' && typeof navigator.getGamepads === 'function';

/** "Xbox Wireless Controller (STANDARD GAMEPAD Vendor: 045e ...)" -> "Xbox Wireless Controller" */
const shortName = (id: string) => id.replace(/\s*\(.*$/, '').trim() || 'Game controller';

const pressed = (g: Gamepad, i: number) => !!g.buttons[i]?.pressed;
const value = (g: Gamepad, i: number) => g.buttons[i]?.value ?? 0;

// "standard" layout: https://w3c.github.io/gamepad/#remapping
function snapshot(g: Gamepad): PadSnapshot {
  const s: PadSnapshot = { ...neutralPad(), id: `web-${g.index}`, name: shortName(g.id) };
  s.lx = g.axes[0] ?? 0;
  s.ly = g.axes[1] ?? 0;
  s.rx = g.axes[2] ?? 0;
  s.ry = g.axes[3] ?? 0;
  const bits: Array<[number, number]> = [
    [0, 0x0001], // A / cross
    [1, 0x0002], // B / circle
    [2, 0x0004], // X / square
    [3, 0x0008], // Y / triangle
    [4, 0x0010], // L1
    [5, 0x0020], // R1
    [6, 0x0040], // L2
    [7, 0x0080], // R2
  ];
  for (const [i, bit] of bits) if (pressed(g, i)) s.buttons |= bit;
  s.brake = value(g, 6);
  s.throttle = value(g, 7);
  if (pressed(g, 12)) s.dpad |= 0x01;
  if (pressed(g, 13)) s.dpad |= 0x02;
  if (pressed(g, 15)) s.dpad |= 0x04;
  if (pressed(g, 14)) s.dpad |= 0x08;
  if (pressed(g, 16)) s.misc |= 0x01;
  return s;
}

function same(a: PadSnapshot, b: PadSnapshot) {
  if (a.buttons !== b.buttons || a.dpad !== b.dpad || a.misc !== b.misc || a.name !== b.name) return false;
  const keys = ['lx', 'ly', 'rx', 'ry', 'brake', 'throttle'] as const;
  return keys.every((k) => Math.abs(a[k] - b[k]) < 0.02);
}

export const padInput: PadInput = {
  support: () =>
    available() ? { ok: true } : { ok: false, reason: 'This browser has no game controller support.' },

  subscribe(onChange, onDisconnect) {
    if (!available()) return () => {};
    const last = new Map<string, PadSnapshot>();

    const poll = () => {
      const seen = new Set<string>();
      for (const g of navigator.getGamepads()) {
        if (!g || !g.connected) continue;
        const s = snapshot(g);
        seen.add(s.id);
        const prev = last.get(s.id);
        if (!prev || !same(prev, s)) {
          last.set(s.id, s);
          onChange(s);
        }
      }
      for (const id of [...last.keys()]) {
        if (!seen.has(id)) {
          last.delete(id);
          onDisconnect(id);
        }
      }
    };
    const timer = setInterval(poll, 16);
    poll();

    return () => clearInterval(timer);
  },
};
