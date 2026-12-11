// Game controller input, the same shape on every platform. padInput.ts (iOS/Android, the
// BaggdGamepad native module) and padInput.web.ts (the browser Gamepad API) implement it.
import type { GamepadState } from 'baggd-ble';

/** One pad's state. Sent when it connects and whenever an input changes. */
export interface PadSnapshot extends GamepadState {
  id: string;
  name: string;
}

export type PadSupport = { ok: true } | { ok: false; reason: string };

export interface PadInput {
  support(): PadSupport;
  /** Returns an unsubscribe function. */
  subscribe(onChange: (pad: PadSnapshot) => void, onDisconnect: (id: string) => void): () => void;
}
