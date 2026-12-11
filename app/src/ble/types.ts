import type { Brand, ConnectedTransport, FoundManifold } from 'baggd-ble';

export type BluetoothSupport =
  | { ok: true }
  | { ok: false; reason: 'unsupported' | 'off' | 'unauthorized'; message: string };

export interface RememberedDevice {
  id: string;
  name: string;
  brand: Brand;
}

/**
 * How this platform finds a manifold. Web shows the browser's own chooser ('chooser'); iOS and
 * Android scan and list devices in the app ('scan').
 */
export interface BleApi {
  picker: 'chooser' | 'scan';
  support(): Promise<BluetoothSupport>;
  /** Web: open the browser's device chooser and connect. */
  choose(onLost: () => void): Promise<ConnectedTransport>;
  /** Native: scan for manifolds. Resolves to a stop function. */
  scan(onDevice: (d: FoundManifold) => void, onStop: () => void): Promise<() => void>;
  /** Native: connect to a scanned or remembered device. */
  connect(device: RememberedDevice, onLost: () => void): Promise<ConnectedTransport>;
}
