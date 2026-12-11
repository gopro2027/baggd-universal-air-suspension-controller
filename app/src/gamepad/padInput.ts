// iOS and Android: pads come from the BaggdGamepad native module (modules/baggd-gamepad). It is
// missing in Expo Go and in builds made before it was added; the app then says so.
import { requireOptionalNativeModule } from 'expo';
import type { NativeModule } from 'expo';
import type { PadInput, PadSnapshot } from './types';

type Events = {
  onPadChange: (pad: PadSnapshot) => void;
  onPadDisconnect: (e: { id: string }) => void;
};

declare class BaggdGamepadModule extends NativeModule<Events> {}

const native = requireOptionalNativeModule<BaggdGamepadModule>('BaggdGamepad');

export const padInput: PadInput = {
  support: () =>
    native
      ? { ok: true }
      : { ok: false, reason: 'This build of the app has no game controller support. Install the latest baggd build.' },

  subscribe(onChange, onDisconnect) {
    if (!native) return () => {};
    const a = native.addListener('onPadChange', onChange);
    const b = native.addListener('onPadDisconnect', (e) => onDisconnect(e.id));
    return () => {
      a.remove();
      b.remove();
    };
  },
};
