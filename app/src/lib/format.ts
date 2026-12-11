import { PSI_TO_BAR } from 'baggd-ble';

export type Units = 'psi' | 'bar';

/** raw is 0.1 psi. Rounds to whole psi first, then converts, like the old web controller. */
export function formatPressure(raw: number | undefined | null, units: Units): string {
  if (raw === undefined || raw === null) return '–';
  const psi = Math.floor(raw / 10);
  return units === 'psi' ? String(psi) : (psi * PSI_TO_BAR).toFixed(1);
}

/** raw is 0.1 % of travel. */
export const heightPct = (raw: number | undefined | null) =>
  raw === undefined || raw === null ? '–' : `${Math.round(raw / 10)}%`;

export const clamp01 = (v: number) => Math.min(1, Math.max(0, v));

export function clockTime(t: number): string {
  const d = new Date(t);
  const p = (n: number) => String(n).padStart(2, '0');
  return `${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}`;
}
