// Web: Web Bluetooth (Chrome and Edge on desktop and Android). Safari and Firefox don't have it.
import { connectWebBluetooth, webBluetoothAvailable } from 'baggd-ble';
import type { BleApi } from './types';

const unavailable = (): Error => new Error('Native Bluetooth scanning is only in the iOS and Android apps.');

export const ble: BleApi = {
  picker: 'chooser',
  async support() {
    if (webBluetoothAvailable()) return { ok: true };
    return {
      ok: false,
      reason: 'unsupported',
      message:
        'This browser doesn’t support Web Bluetooth. Use Chrome or Edge on desktop or Android, or the Bluefy browser on iPhone and iPad.',
    };
  },
  choose: (onLost) => connectWebBluetooth(onLost),
  scan: () => Promise.reject(unavailable()),
  connect: () => Promise.reject(unavailable()),
};
