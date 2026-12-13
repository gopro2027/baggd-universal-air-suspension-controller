// Synchronous view of the AirPlayground settings (dance limits, recordings, phone presets, accent,
// layout), loaded once from storage at startup and written through on every change.
import type { KV } from './automation';
import { load, save } from './storage';

const KEYS = ['ap.limits', 'ap.recordings', 'ap.presets', 'ap.presetTolerance', 'ap.accent', 'ap.layout'];
const cache = new Map<string, unknown>();

export const prefsReady: Promise<void> = Promise.all(
  KEYS.map(async (k) => {
    const raw = await load(k);
    if (raw === null) return;
    try {
      cache.set(k, JSON.parse(raw));
    } catch {}
  }),
).then(() => undefined);

export const prefs: KV = {
  get<T>(key: string, fallback: T): T {
    return cache.has(key) ? (cache.get(key) as T) : fallback;
  },
  set(key: string, value: unknown) {
    cache.set(key, value);
    void save(key, JSON.stringify(value));
  },
};
