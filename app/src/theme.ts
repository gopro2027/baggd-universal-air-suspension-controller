import { Platform } from 'react-native';

export const colors = {
  bg: '#0e1116',
  panel: '#161b22',
  panel2: '#1c232d',
  line: '#2a323d',
  lineHover: '#3a4552',
  text: '#e8edf3',
  muted: '#8b96a5',
  accent: '#3fb6ff',
  accentDark: '#1e7fc0',
  accentInk: '#04121c',
  up: '#3ddc97',
  down: '#ff8a4c',
  warn: '#f5c451',
  error: '#ff6b6b',
  well: '#0f141a',
  wheel: '#2c3540',
  logLine: '#1f262f',
  upActive: 'rgba(61, 220, 151, 0.2)',
  downActive: 'rgba(255, 138, 76, 0.2)',
  accentSoft: 'rgba(63, 182, 255, 0.12)',
  accentBorder: 'rgba(63, 182, 255, 0.4)',
  warnSoft: 'rgba(245, 196, 81, 0.08)',
  warnBorder: 'rgba(245, 196, 81, 0.5)',
  errorSoft: 'rgba(255, 107, 107, 0.08)',
  errorBorder: 'rgba(255, 107, 107, 0.5)',
} as const;

export const radius = 14;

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
