// Dances, phone presets and the recorder (lib/automation.ts), wired to the connected DOWN module or
// 3P/3H manifold. Moves go through the client's moveMixed(): DOWN sends the same jog frames as the
// touch buttons, 3P the same manual valve frames held at full speed (one direction at a time). While
// a run is going, touch buttons and pads are blocked; leaving the app, losing live data or
// disconnecting stops it.
import { useEffect, useMemo, useRef, useState } from 'react';
import { AppState, Platform } from 'react-native';
import { Automation } from '../lib/automation';
import type { Reading } from '../lib/automation';
import { prefs, prefsReady } from '../lib/prefs';
import type { ManualControl } from './useManualControl';
import { motionClient } from './useSuspension';
import type { Suspension } from './useSuspension';

const TICK_MS = 20;

export function useAutomation(sus: Suspension, manual: ManualControl) {
  const [ready, setReady] = useState(false);
  const [, setRevision] = useState(0);
  // Both change identity on every render; the effects below must not restart because of that.
  const susRef = useRef(sus);
  susRef.current = sus;
  const manualRef = useRef(manual);
  manualRef.current = manual;

  useEffect(() => {
    let live = true;
    void prefsReady.then(() => live && setReady(true));
    return () => {
      live = false;
    };
  }, []);

  const auto = useMemo(() => {
    if (!ready) return null;
    return new Automation(
      {
        reading(): Reading | null {
          const c = motionClient(susRef.current);
          const s = c?.state;
          if (!s || !s.connected || !s.haveControl || !s.pressure) return null;
          const p = s.pressure;
          return {
            t: s.lastFrameAt / 1000,
            psi: [p[0] / 10, p[1] / 10, p[2] / 10, p[3] / 10],
            tank: s.analog ? s.analog.tank / 10 : null,
          };
        },
        move(up: number, down: number) {
          const c = motionClient(susRef.current);
          return c ? c.moveMixed(up, down) : Promise.resolve(false);
        },
        canMix() {
          return motionClient(susRef.current)?.brand === 'down';
        },
      },
      prefs,
    );
  }, [ready]);

  useEffect(() => {
    if (!auto) return;
    auto.log = (text) => susRef.current.note(text);
    const unsub = auto.subscribe(() => {
      manualRef.current.setBlocked(!!auto.busy);
      setRevision(auto.revision);
    });
    const timer = setInterval(() => {
      auto.tick();
      const o = manualRef.current.open();
      auto.recorder.observe(o.up, o.down);
    }, TICK_MS);
    return () => {
      clearInterval(timer);
      unsub();
      auto.stopAll('left the screen');
      manualRef.current.setBlocked(false);
    };
  }, [auto]);

  // Leaving the app, or the browser tab losing focus, stops any run.
  useEffect(() => {
    if (!auto) return;
    const stop = () => auto.stopAll('app left the foreground');
    const sub = AppState.addEventListener('change', (s) => s !== 'active' && stop());
    let undoWeb = () => {};
    if (Platform.OS === 'web' && typeof window !== 'undefined') {
      const onVis = () => document.visibilityState === 'hidden' && stop();
      window.addEventListener('blur', stop);
      document.addEventListener('visibilitychange', onVis);
      undoWeb = () => {
        window.removeEventListener('blur', stop);
        document.removeEventListener('visibilitychange', onVis);
      };
    }
    return () => {
      sub.remove();
      undoWeb();
    };
  }, [auto]);

  // Disconnecting stops any run.
  useEffect(() => {
    if (auto && sus.phase !== 'connected') auto.stopAll('disconnected');
  }, [auto, sus.phase]);

  return auto;
}
