// react-native-ble-manager transport (React Native / Expo development build, iOS + Android).
//
//   import BleManager from 'react-native-ble-manager';
//   await BleManager.start({ showAlert: false });
//   const stop = scanManifolds(BleManager, (d) => list.push(d));
//   const transport = await connectBleManager(BleManager, d.id, d.brand, onLost);
//
// Android 12+ needs BLUETOOTH_SCAN / BLUETOOTH_CONNECT runtime permissions; older Android needs
// ACCESS_FINE_LOCATION. iOS needs NSBluetoothAlwaysUsageDescription (the library's config plugin
// adds it).

import { PROFILES, detectBrand, normalizeUuid } from '../gatt.ts';
import type { Brand, ConnectedTransport } from '../suspension.ts';

// Structural types so this package doesn't depend on react-native-ble-manager.
interface Subscription {
  remove(): void;
}
interface BmPeripheral {
  id: string;
  rssi?: number;
  name?: string | null;
  advertising?: {
    localName?: string;
    serviceUUIDs?: string[];
    serviceData?: Record<string, unknown> | null;
  };
}
interface BmCharacteristic {
  service: string;
  characteristic: string;
  properties: Record<string, string | undefined> | string[];
}
export interface BleManagerLike {
  scan(options?: { serviceUUIDs?: string[]; seconds?: number; allowDuplicates?: boolean }): Promise<void>;
  stopScan(): Promise<void>;
  connect(peripheralId: string): Promise<void>;
  disconnect(peripheralId: string, force?: boolean): Promise<void>;
  retrieveServices(peripheralId: string, serviceUUIDs?: string[]): Promise<{ characteristics?: BmCharacteristic[] }>;
  startNotification(peripheralId: string, service: string, characteristic: string): Promise<void>;
  write(peripheralId: string, service: string, characteristic: string, data: number[], maxByteSize?: number): Promise<void>;
  writeWithoutResponse(
    peripheralId: string,
    service: string,
    characteristic: string,
    data: number[],
    maxByteSize?: number,
    queueSleepTime?: number,
  ): Promise<void>;
  requestConnectionPriority?(peripheralId: string, priority: number): Promise<boolean>;
  onDiscoverPeripheral(cb: (p: BmPeripheral) => void): Subscription;
  onStopScan(cb: (e: { status?: number }) => void): Subscription;
  onDisconnectPeripheral(cb: (e: { peripheral: string }) => void): Subscription;
  onDidUpdateValueForCharacteristic(
    cb: (e: { peripheral: string; service: string; characteristic: string; value: number[] }) => void,
  ): Subscription;
}

export interface FoundManifold {
  id: string;
  name: string;
  brand: Brand;
  rssi: number | null;
}

/**
 * Scans for supported manifolds of either brand. No service filter is used, because DOWN modules
 * may not advertise their service; every result is classified with detectBrand(). Calls onDevice
 * for each manifold (again when its RSSI updates) and onStop when the scan ends. Returns a stop
 * function.
 */
export function scanManifolds(
  mgr: BleManagerLike,
  onDevice: (d: FoundManifold) => void,
  options: { seconds?: number; brands?: readonly Brand[]; onStop?: () => void } = {},
): () => void {
  const brands = options.brands ?? ['3p', 'down'];
  let stopped = false;
  const subs = [
    mgr.onDiscoverPeripheral((p) => {
      const name = p.advertising?.localName ?? p.name ?? null;
      const brand = detectBrand({
        name,
        serviceUUIDs: p.advertising?.serviceUUIDs,
        serviceDataUUIDs: p.advertising?.serviceData ? Object.keys(p.advertising.serviceData) : [],
      });
      if (brand && brands.includes(brand)) {
        onDevice({ id: p.id, name: name ?? p.id, brand, rssi: typeof p.rssi === 'number' ? p.rssi : null });
      }
    }),
    mgr.onStopScan(() => {
      if (!stopped) stop();
      options.onStop?.();
    }),
  ];
  const stop = () => {
    if (stopped) return;
    stopped = true;
    subs.forEach((s) => s.remove());
    void mgr.stopScan().catch(() => {});
  };
  mgr.scan({ serviceUUIDs: [], seconds: options.seconds ?? 10, allowDuplicates: true }).catch(() => {
    stop();
    options.onStop?.();
  });
  return stop;
}

const hasProp = (c: BmCharacteristic, name: string) =>
  Array.isArray(c.properties) ? c.properties.includes(name) : !!c.properties[name];

/** Connects to a scanned manifold and returns a transport for its brand's GATT profile. */
export async function connectBleManager(
  mgr: BleManagerLike,
  id: string,
  brand: Brand,
  onDisconnect?: () => void,
  name: string = id,
): Promise<ConnectedTransport> {
  const profile = PROFILES[brand];
  await mgr.connect(id);
  const info = await mgr.retrieveServices(id);
  await mgr.requestConnectionPriority?.(id, 1)?.catch(() => false); // high (Android only)

  const chars = info.characteristics ?? [];
  const find = (uuid: string) =>
    chars.find((c) => normalizeUuid(c.service) === profile.service && normalizeUuid(c.characteristic) === uuid);
  const notifyChar = find(profile.notify);
  const writeChar = find(profile.write);
  if (!notifyChar || !writeChar) {
    await mgr.disconnect(id).catch(() => {});
    throw new Error(`This device doesn't have the ${brand === '3p' ? '3P' : 'DOWN'} manifold service`);
  }

  const listeners = new Set<(b: Uint8Array) => void>();
  const subs: Subscription[] = [
    mgr.onDidUpdateValueForCharacteristic((e) => {
      if (e.peripheral !== id || normalizeUuid(e.characteristic) !== profile.notify) return;
      const bytes = Uint8Array.from(e.value);
      for (const l of listeners) l(bytes);
    }),
  ];
  let closed = false;
  subs.push(
    mgr.onDisconnectPeripheral((e) => {
      if (e.peripheral !== id || closed) return;
      closed = true;
      subs.forEach((s) => s.remove());
      onDisconnect?.();
    }),
  );

  await mgr.startNotification(id, notifyChar.service, notifyChar.characteristic);
  if (profile.control) {
    const control = find(profile.control);
    if (control && hasProp(control, 'Notify')) {
      await mgr.startNotification(id, control.service, control.characteristic).catch(() => {});
    }
  }

  const noResponse = profile.writeMode === 'auto' && hasProp(writeChar, 'WriteWithoutResponse');
  return {
    name,
    brand,
    async write(bytes) {
      const data = Array.from(bytes);
      if (noResponse) await mgr.writeWithoutResponse(id, writeChar.service, writeChar.characteristic, data, 20, 0);
      else await mgr.write(id, writeChar.service, writeChar.characteristic, data, 20);
    },
    onData(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
    async disconnect() {
      closed = true;
      subs.forEach((s) => s.remove());
      await mgr.disconnect(id).catch(() => {});
    },
  };
}
