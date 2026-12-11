// react-native-ble-plx transport (React Native / Expo dev client, iOS + Android).
//
//   import { BleManager } from 'react-native-ble-plx';
//   const manager = new BleManager();
//   const device = await scanForManifold(manager);
//   const transport = await connectBlePlx(device);
//   const client = new ManifoldClient(transport, { clientId: 'a1b2c3d4' });
//   await client.start();
//
// Android 12+ needs BLUETOOTH_SCAN / BLUETOOTH_CONNECT runtime permissions; older Android needs
// ACCESS_FINE_LOCATION. iOS needs NSBluetoothAlwaysUsageDescription in Info.plist.

import { MLDP_CONTROL_CHAR_UUID, MLDP_DATA_CHAR_UUID, MLDP_SERVICE_UUID } from '../protocol.ts';
import type { ManifoldTransport } from '../client.ts';

// Structural types so this file doesn't need react-native-ble-plx at type-check time.
interface PlxCharacteristic {
  uuid: string;
  isNotifiable: boolean;
  isIndicatable: boolean;
  isWritableWithoutResponse: boolean;
  value: string | null;
}
interface PlxDevice {
  id: string;
  name: string | null;
  connect(opts?: { requestMTU?: number }): Promise<PlxDevice>;
  discoverAllServicesAndCharacteristics(): Promise<PlxDevice>;
  characteristicsForService(service: string): Promise<PlxCharacteristic[]>;
  monitorCharacteristicForService(
    service: string,
    char: string,
    cb: (err: Error | null, c: PlxCharacteristic | null) => void,
  ): { remove(): void };
  writeCharacteristicWithoutResponseForService(service: string, char: string, base64: string): Promise<unknown>;
  writeCharacteristicWithResponseForService(service: string, char: string, base64: string): Promise<unknown>;
  cancelConnection(): Promise<unknown>;
  requestConnectionPriority?(priority: number): Promise<unknown>;
}
interface PlxManager {
  startDeviceScan(uuids: string[] | null, opts: object | null, cb: (err: Error | null, d: PlxDevice | null) => void): void;
  stopDeviceScan(): void;
}

/** Scans for the first device advertising the MLDP service (filtered by service UUID). */
export function scanForManifold(manager: PlxManager, timeoutMs = 15000): Promise<PlxDevice> {
  return new Promise((resolve, reject) => {
    const t = setTimeout(() => {
      manager.stopDeviceScan();
      reject(new Error('No manifold found'));
    }, timeoutMs);
    manager.startDeviceScan([MLDP_SERVICE_UUID], null, (err, device) => {
      if (err) {
        clearTimeout(t);
        manager.stopDeviceScan();
        reject(err);
      } else if (device) {
        clearTimeout(t);
        manager.stopDeviceScan();
        resolve(device);
      }
    });
  });
}

export async function connectBlePlx(device: PlxDevice): Promise<ManifoldTransport> {
  const d = await (await device.connect()).discoverAllServicesAndCharacteristics();
  await d.requestConnectionPriority?.(1); // CONNECTION_PRIORITY_HIGH (Android only)
  const chars = await d.characteristicsForService(MLDP_SERVICE_UUID);
  const data = chars.find((c) => c.uuid.toLowerCase() === MLDP_DATA_CHAR_UUID);
  if (!data) throw new Error('MLDP data characteristic not found');

  const listeners = new Set<(b: Uint8Array) => void>();
  const subs = [
    d.monitorCharacteristicForService(MLDP_SERVICE_UUID, MLDP_DATA_CHAR_UUID, (err, c) => {
      if (err || !c?.value) return;
      const bytes = fromBase64(c.value);
      for (const l of listeners) l(bytes);
    }),
  ];
  const control = chars.find((c) => c.uuid.toLowerCase() === MLDP_CONTROL_CHAR_UUID);
  if (control?.isNotifiable) {
    subs.push(d.monitorCharacteristicForService(MLDP_SERVICE_UUID, MLDP_CONTROL_CHAR_UUID, () => {}));
  }

  const noResponse = data.isWritableWithoutResponse;
  return {
    async write(chunk) {
      const b64 = toBase64(chunk);
      if (noResponse) await d.writeCharacteristicWithoutResponseForService(MLDP_SERVICE_UUID, MLDP_DATA_CHAR_UUID, b64);
      else await d.writeCharacteristicWithResponseForService(MLDP_SERVICE_UUID, MLDP_DATA_CHAR_UUID, b64);
    },
    onData(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
    async disconnect() {
      subs.forEach((s) => s.remove());
      await d.cancelConnection().catch(() => {});
    },
  };
}

const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';

export function toBase64(bytes: Uint8Array): string {
  let out = '';
  for (let i = 0; i < bytes.length; i += 3) {
    const n = (bytes[i] << 16) | ((bytes[i + 1] ?? 0) << 8) | (bytes[i + 2] ?? 0);
    out += B64[(n >> 18) & 63] + B64[(n >> 12) & 63];
    out += i + 1 < bytes.length ? B64[(n >> 6) & 63] : '=';
    out += i + 2 < bytes.length ? B64[n & 63] : '=';
  }
  return out;
}

export function fromBase64(s: string): Uint8Array {
  const clean = s.replace(/[^A-Za-z0-9+/]/g, '');
  const out = new Uint8Array(Math.floor((clean.length * 3) / 4));
  let o = 0;
  for (let i = 0; i < clean.length; i += 4) {
    const n =
      (B64.indexOf(clean[i]) << 18) |
      (B64.indexOf(clean[i + 1]) << 12) |
      ((B64.indexOf(clean[i + 2] ?? 'A') & 63) << 6) |
      (B64.indexOf(clean[i + 3] ?? 'A') & 63);
    out[o++] = (n >> 16) & 255;
    if (o < out.length) out[o++] = (n >> 8) & 255;
    if (o < out.length) out[o++] = n & 255;
  }
  return out;
}
