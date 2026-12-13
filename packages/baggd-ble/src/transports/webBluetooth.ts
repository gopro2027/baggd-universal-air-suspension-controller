// Web Bluetooth transport (Chrome/Edge on desktop and Android, Bluefy on iOS).
// Must be called from a user gesture (button click).

import { DOWN_ADV_NAME, DOWN_ADV_SERVICE_DATA_UUID, PROFILES } from '../gatt.ts';
import type { GattProfile } from '../gatt.ts';
import type { Brand, ConnectedTransport } from '../suspension.ts';

// Web Bluetooth types are not in the default TS DOM lib; keep this file dependency-free.
type AnyChar = any;

export function webBluetoothAvailable(): boolean {
  return typeof navigator !== 'undefined' && 'bluetooth' in navigator;
}

/**
 * Opens the browser's device chooser, listing every supported manifold of the given brands, and
 * connects to the one picked. The brand is detected from the services the device has.
 */
export async function connectWebBluetooth(
  onDisconnect?: () => void,
  brands: readonly Brand[] = ['3p', 'down'],
  showAllDevices = true,
): Promise<ConnectedTransport> {
  const nav = navigator as any;
  if (!nav.bluetooth) throw new Error('Web Bluetooth is not available in this browser');

  const optionalServices = brands.map((b) => PROFILES[b].service);

  let device: any;
  if (showAllDevices) {
    // iOS (Bluefy) — and some Android builds — don't match service, name or serviceData filters
    // for these manifolds, so a filtered chooser comes up empty. Listing every device always
    // works; the manifold is identified by the services it exposes after connecting (below).
    // optionalServices must still be given so those services are reachable post-connect.
    device = await nav.bluetooth.requestDevice({ acceptAllDevices: true, optionalServices });
  } else {
    const filters: object[] = [];
    if (brands.includes('3p')) filters.push({ services: [PROFILES['3p'].service] });
    if (brands.includes('down')) filters.push({ name: DOWN_ADV_NAME });
    if (brands.includes('down')) {
      try {
        device = await nav.bluetooth.requestDevice({
          filters: [...filters, { serviceData: [{ service: DOWN_ADV_SERVICE_DATA_UUID }] }],
          optionalServices,
        });
      } catch (e) {
        // Older browsers reject serviceData filters with a TypeError; retry without.
        if (!(e instanceof TypeError)) throw e;
      }
    }
    if (!device) device = await nav.bluetooth.requestDevice({ filters, optionalServices });
  }

  if (onDisconnect) device.addEventListener('gattserverdisconnected', onDisconnect);
  const server = await device.gatt.connect();

  // Try the profile the name suggests first.
  const preferred: Brand[] = device.name === DOWN_ADV_NAME ? ['down', '3p'] : ['3p', 'down'];
  const order = preferred.filter((b) => brands.includes(b));
  let profile: GattProfile | null = null;
  let service: any = null;
  for (const b of order) {
    try {
      service = await server.getPrimaryService(PROFILES[b].service);
      profile = PROFILES[b];
      break;
    } catch {
      // not this one
    }
  }
  if (!profile || !service) {
    if (device.gatt.connected) device.gatt.disconnect();
    throw new Error('This device has none of the supported manifold services');
  }

  const notifyChar: AnyChar = await service.getCharacteristic(profile.notify);
  const writeChar: AnyChar =
    profile.write === profile.notify ? notifyChar : await service.getCharacteristic(profile.write);

  if (profile.control) {
    try {
      const control: AnyChar = await service.getCharacteristic(profile.control);
      if (control.properties.notify) await control.startNotifications();
    } catch {
      // control characteristic is optional
    }
  }

  const listeners = new Set<(b: Uint8Array) => void>();
  notifyChar.addEventListener('characteristicvaluechanged', (ev: any) => {
    const v: DataView = ev.target.value;
    const bytes = new Uint8Array(v.buffer.slice(v.byteOffset, v.byteOffset + v.byteLength));
    for (const l of listeners) l(bytes);
  });
  await notifyChar.startNotifications();

  const noResponse = profile.writeMode === 'auto' && !!writeChar.properties.writeWithoutResponse;
  return {
    name: device.name ?? device.id,
    brand: profile.brand,
    async write(bytes) {
      if (noResponse) await writeChar.writeValueWithoutResponse(bytes);
      else await writeChar.writeValueWithResponse(bytes);
    },
    onData(listener) {
      listeners.add(listener);
      return () => listeners.delete(listener);
    },
    async disconnect() {
      if (device.gatt.connected) device.gatt.disconnect();
    },
  };
}
