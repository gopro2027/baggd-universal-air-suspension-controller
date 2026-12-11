// GATT profiles of the supported manifolds and how to tell them apart from advertising data.

import { MLDP_CONTROL_CHAR_UUID, MLDP_DATA_CHAR_UUID, MLDP_SERVICE_UUID } from './protocol.ts';
import {
  ADV_NAME as DOWN_ADV_NAME,
  ADV_SERVICE_DATA_UUID as DOWN_ADV_SERVICE_DATA_UUID,
  NOTIFY_CHAR_UUID as DOWN_NOTIFY_CHAR_UUID,
  SERVICE_UUID as DOWN_SERVICE_UUID,
  WRITE_CHAR_UUID as DOWN_WRITE_CHAR_UUID,
} from './down/protocol.ts';
import type { Brand } from './suspension.ts';

export interface GattProfile {
  brand: Brand;
  service: string;
  /** Characteristic the device notifies on. */
  notify: string;
  /** Characteristic the controller writes to. */
  write: string;
  /** Extra characteristic to enable notifications on, if present. */
  control?: string;
  /** 'auto': without response when the characteristic allows it. */
  writeMode: 'auto' | 'response';
}

export const PROFILES: Record<Brand, GattProfile> = {
  '3p': {
    brand: '3p',
    service: MLDP_SERVICE_UUID,
    notify: MLDP_DATA_CHAR_UUID,
    write: MLDP_DATA_CHAR_UUID,
    control: MLDP_CONTROL_CHAR_UUID,
    writeMode: 'auto',
  },
  down: {
    brand: 'down',
    service: DOWN_SERVICE_UUID,
    notify: DOWN_NOTIFY_CHAR_UUID,
    write: DOWN_WRITE_CHAR_UUID,
    writeMode: 'response',
  },
};

export { DOWN_ADV_NAME, DOWN_ADV_SERVICE_DATA_UUID };

const BASE_SUFFIX = '-0000-1000-8000-00805f9b34fb';

/** Lower-case 128-bit form of a UUID; 16- and 32-bit forms are expanded with the Bluetooth base. */
export function normalizeUuid(uuid: string): string {
  const u = uuid.toLowerCase().replace(/^0x/, '');
  if (/^[0-9a-f]{4}$/.test(u)) return `0000${u}${BASE_SUFFIX}`;
  if (/^[0-9a-f]{8}$/.test(u)) return `${u}${BASE_SUFFIX}`;
  return u;
}

export interface Advertisement {
  name?: string | null;
  /** Advertised service UUIDs, any length form. */
  serviceUUIDs?: readonly string[] | null;
  /** UUIDs that carry service data (keys of a service-data map). */
  serviceDataUUIDs?: readonly string[] | null;
}

/**
 * Which manifold an advertisement belongs to, or null. 3P: the MLDP service UUID. DOWN: the local
 * name "DOWN" or service data under FFE1 (the same rules as the firmware).
 */
export function detectBrand(adv: Advertisement): Brand | null {
  const services = (adv.serviceUUIDs ?? []).map(normalizeUuid);
  if (services.includes(MLDP_SERVICE_UUID)) return '3p';
  if (adv.name === DOWN_ADV_NAME) return 'down';
  if ((adv.serviceDataUUIDs ?? []).map(normalizeUuid).includes(DOWN_ADV_SERVICE_DATA_UUID)) return 'down';
  return null;
}
