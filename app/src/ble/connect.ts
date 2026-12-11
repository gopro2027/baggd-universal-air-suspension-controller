// iOS and Android: react-native-ble-manager (needs a development build, not Expo Go).
// connect.web.ts replaces this file in the web build.
import { PermissionsAndroid, Platform } from 'react-native';
import BleManager from 'react-native-ble-manager';
import { connectBleManager, scanManifolds } from 'baggd-ble';
import type { BleApi, BluetoothSupport } from './types';

let started: Promise<void> | null = null;
const start = () => (started ??= BleManager.start({ showAlert: false }).catch((e) => {
  started = null;
  throw e;
}));

async function androidPermissions(): Promise<boolean> {
  if (Platform.OS !== 'android') return true;
  const api = typeof Platform.Version === 'number' ? Platform.Version : parseInt(String(Platform.Version), 10);
  const wanted =
    api >= 31
      ? [PermissionsAndroid.PERMISSIONS.BLUETOOTH_SCAN, PermissionsAndroid.PERMISSIONS.BLUETOOTH_CONNECT]
      : [PermissionsAndroid.PERMISSIONS.ACCESS_FINE_LOCATION];
  const result = await PermissionsAndroid.requestMultiple(wanted);
  return wanted.every((p) => result[p] === PermissionsAndroid.RESULTS.GRANTED);
}

async function support(): Promise<BluetoothSupport> {
  try {
    await start();
  } catch {
    return { ok: false, reason: 'unsupported', message: 'Bluetooth could not be started on this device.' };
  }
  const state = String(await BleManager.checkState());
  if (state === 'on') return { ok: true };
  if (state === 'unsupported') return { ok: false, reason: 'unsupported', message: 'This device has no Bluetooth LE.' };
  if (state === 'unauthorized')
    return { ok: false, reason: 'unauthorized', message: 'Allow Bluetooth for baggd in your phone’s settings.' };
  if (state === 'off' || state === 'turning_off')
    return { ok: false, reason: 'off', message: 'Bluetooth is off. Turn it on to find your manifold.' };
  // iOS reports "unknown" or "resetting" briefly while starting up.
  return { ok: true };
}

export const ble: BleApi = {
  picker: 'scan',
  support,
  choose: () => Promise.reject(new Error('Use scan() on iOS and Android.')),
  async scan(onDevice, onStop) {
    await start();
    if (!(await androidPermissions())) {
      throw new Error('baggd needs the Nearby devices (Bluetooth) permission to find your manifold.');
    }
    return scanManifolds(BleManager, onDevice, { seconds: 10, onStop });
  },
  async connect(device, onLost) {
    await start();
    if (!(await androidPermissions())) {
      throw new Error('baggd needs the Nearby devices (Bluetooth) permission to connect.');
    }
    return connectBleManager(BleManager, device.id, device.brand, onLost, device.name);
  },
};
