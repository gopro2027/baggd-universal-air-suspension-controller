// Web Bluetooth transport (Chrome/Edge on desktop and Android, Bluefy on iOS).
// Must be called from a user gesture (button click).

import { MLDP_CONTROL_CHAR_UUID, MLDP_DATA_CHAR_UUID, MLDP_SERVICE_UUID } from '../protocol.ts';
import type { ManifoldTransport } from '../client.ts';

// Web Bluetooth types are not in the default TS DOM lib; keep this file dependency-free.
type AnyChar = any;

export async function connectWebBluetooth(onDisconnect?: () => void): Promise<ManifoldTransport & { name: string }> {
  const nav = navigator as any;
  if (!nav.bluetooth) throw new Error('Web Bluetooth is not available in this browser');
  const device = await nav.bluetooth.requestDevice({
    filters: [{ services: [MLDP_SERVICE_UUID] }],
    optionalServices: [MLDP_SERVICE_UUID],
  });
  if (onDisconnect) device.addEventListener('gattserverdisconnected', onDisconnect);
  const server = await device.gatt.connect();
  const service = await server.getPrimaryService(MLDP_SERVICE_UUID);
  const data: AnyChar = await service.getCharacteristic(MLDP_DATA_CHAR_UUID);

  // Enable notifications on every notifiable characteristic in the service.
  try {
    const control: AnyChar = await service.getCharacteristic(MLDP_CONTROL_CHAR_UUID);
    if (control.properties.notify) await control.startNotifications();
  } catch {
    // control characteristic is optional
  }

  const listeners = new Set<(b: Uint8Array) => void>();
  data.addEventListener('characteristicvaluechanged', (ev: any) => {
    const v: DataView = ev.target.value;
    const bytes = new Uint8Array(v.buffer.slice(v.byteOffset, v.byteOffset + v.byteLength));
    for (const l of listeners) l(bytes);
  });
  if (data.properties.notify) await data.startNotifications();
  else if (data.properties.indicate) await data.startNotifications();

  const noResponse = data.properties.writeWithoutResponse;
  return {
    name: device.name ?? device.id,
    async write(chunk) {
      if (noResponse) await data.writeValueWithoutResponse(chunk);
      else await data.writeValueWithResponse(chunk);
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
