import { Platform } from 'react-native';

// Palette from the AirPlayground app (@accord): near-black surfaces, red accent.
export const colors = {
  bg: '#0b0b0d',
  panel: '#16161a',
  panel2: '#1e1e23',
  line: '#27272d',
  lineHover: '#37373f',
  text: '#f3f3f5',
  muted: '#9a9aa3',
  accent: '#ff453a',
  accentDark: '#c7342b',
  accentInk: '#ffffff',
  up: '#32d74b',
  down: '#ff9f0a',
  warn: '#f5c451',
  error: '#ff6b6b',
  well: '#0f0f12',
  wheel: '#2a2a30',
  logLine: '#1c1c21',
  upActive: 'rgba(50, 215, 75, 0.2)',
  downActive: 'rgba(255, 159, 10, 0.2)',
  accentSoft: 'rgba(255, 69, 58, 0.12)',
  accentBorder: 'rgba(255, 69, 58, 0.4)',
  warnSoft: 'rgba(245, 196, 81, 0.08)',
  warnBorder: 'rgba(245, 196, 81, 0.5)',
  errorSoft: 'rgba(255, 107, 107, 0.08)',
  errorBorder: 'rgba(255, 107, 107, 0.5)',
} as const;

export const radius = 16;

export const mono = Platform.select({
  ios: 'Menlo',
  android: 'monospace',
  default: "ui-monospace, 'SFMono-Regular', Menlo, Consolas, monospace",
});

export const sans = Platform.select({
  web: "system-ui, -apple-system, 'Segoe UI', Roboto, sans-serif",
  default: undefined,
});

/** Below this the dashboard is one column. */
export const WIDE = 900;
/** Below this the car outline is hidden and controls stack. */
export const NARROW = 620;
