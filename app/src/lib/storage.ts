// Small persisted settings. On web, AsyncStorage stores raw keys in localStorage, so these are the
// same keys the old web controller used and existing users keep their client ID and units.
import AsyncStorage from '@react-native-async-storage/async-storage';

export const CLIENT_ID_KEY = 'baggd.clientId';
export const UNITS_KEY = 'baggd.units';
export const LAST_DEVICE_KEY = 'baggd.lastDevice';

export async function load(key: string): Promise<string | null> {
  try {
    return await AsyncStorage.getItem(key);
  } catch {
    return null;
  }
}

export async function save(key: string, value: string): Promise<void> {
  try {
    await AsyncStorage.setItem(key, value);
  } catch {
    // Storage is best-effort.
  }
}

export function randomClientId(): string {
  const bytes = new Uint8Array(4);
  const c = (globalThis as { crypto?: { getRandomValues?: (a: Uint8Array) => Uint8Array } }).crypto;
  if (c?.getRandomValues) c.getRandomValues(bytes);
  else for (let i = 0; i < bytes.length; i++) bytes[i] = Math.floor(Math.random() * 256);
  return Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
}
