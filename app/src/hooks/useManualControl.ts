// Every manual valve request goes through one ManualArbiter: the touch buttons and each game
// controller are separate sources, merged into the client's single request. Both protocols move
// all open valves in one direction, so the direction already running wins and an opposite request
// waits (a pad) or is refused (a touch button, which then doesn't light up).
//
// A controller maps like the baggd Buddy's (baggd-ble GamepadMapper). Safety rules on top:
// - a pad does nothing until it has been seen at rest, after connecting and after the app
//   comes back from the background, so a stale "held" state can never open a valve;
// - leaving the app, or the browser tab losing focus, releases every source;
// - nothing moves unless the manifold has given this app control.
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { AppState, Platform } from 'react-native';
import { Direction, GamepadMapper, ManualArbiter } from 'baggd-ble';
import type { ManifoldState } from 'baggd-ble';
import { padInput } from '../gamepad/padInput';
import type { PadSnapshot } from '../gamepad/types';
import type { Suspension } from './useSuspension';

export interface PadView {
  id: string;
  name: string;
  armed: boolean;
  /** Ignored until it reports no stick, trigger or button held. */
  waitingForRest: boolean;
  /** Corner bits (LF RF LR RR = 0..3) this pad is asking to raise / lower. */
  up: number;
  down: number;
}

interface PadEntry {
  slot: number;
  name: string;
  mapper: GamepadMapper;
  waitingForRest: boolean;
  up: number;
  down: number;
}

const isUp = (d: number) => d === Direction.UP || d === Direction.FULL_UP;
const maskOf = (corners: readonly number[]) => corners.reduce((m, c) => m | (1 << c), 0);

const REST = 0.3;
const atRest = (p: PadSnapshot) =>
  p.buttons === 0 &&
  p.dpad === 0 &&
  p.misc === 0 &&
  Math.abs(p.lx) < REST &&
  Math.abs(p.ly) < REST &&
  Math.abs(p.rx) < REST &&
  Math.abs(p.ry) < REST &&
  p.brake < REST &&
  p.throttle < REST;

const PAD_SLOTS = ManualArbiter.MAX_SOURCES - ManualArbiter.SOURCE_GAMEPAD0;

export function useManualControl(sus: Suspension, state: ManifoldState) {
  const { client, note } = sus;
  const arbiter = useMemo(() => new ManualArbiter(() => client.current), [client]);
  const holds = useRef(new Map<string, { corners: readonly number[]; dir: number }>());
  const pads = useRef(new Map<string, PadEntry>());
  const [padViews, setPadViews] = useState<PadView[]>([]);
  const padSupport = useMemo(() => padInput.support(), []);

  const ready = state.haveControl;
  const readyRef = useRef(ready);
  readyRef.current = ready;
  // True while a dance or phone preset is driving the valves (see useAutomation): touch and pads
  // are ignored so they can't fight it.
  const blocked = useRef(false);

  const viewKey = useRef('');
  const publishViews = useCallback(() => {
    const views: PadView[] = [...pads.current.entries()].map(([id, p]) => ({
      id,
      name: p.name,
      armed: p.mapper.armed,
      waitingForRest: p.waitingForRest,
      up: p.up,
      down: p.down,
    }));
    const key = JSON.stringify(views);
    if (key === viewKey.current) return;
    viewKey.current = key;
    setPadViews(views);
  }, []);

  // ---------------------------------------------------------------- touch

  const applyTouch = useCallback(() => {
    let up = 0;
    let down = 0;
    for (const h of holds.current.values()) {
      if (isUp(h.dir)) up |= maskOf(h.corners);
      else down |= maskOf(h.corners);
    }
    arbiter.set(ManualArbiter.SOURCE_TOUCH, up, down);
    arbiter.apply();
  }, [arbiter]);

  /** A touch button went down. False if refused (no client, or the other direction is running). */
  const startHold = useCallback(
    (id: string, corners: readonly number[], dir: number) => {
      if (!client.current || blocked.current) return false;
      for (const h of holds.current.values()) if (isUp(h.dir) !== isUp(dir)) return false;
      if (arbiter.conflicts(isUp(dir))) return false;
      holds.current.set(id, { corners, dir });
      applyTouch();
      return true;
    },
    [arbiter, applyTouch, client],
  );

  const endHold = useCallback(
    (id: string) => {
      if (!holds.current.delete(id)) return;
      applyTouch();
    },
    [applyTouch],
  );

  // ---------------------------------------------------------------- pads

  useEffect(() => {
    if (!padSupport.ok) return;

    const freeSlot = () => {
      const used = new Set([...pads.current.values()].map((p) => p.slot));
      for (let i = 0; i < PAD_SLOTS; i++) {
        const slot = ManualArbiter.SOURCE_GAMEPAD0 + i;
        if (!used.has(slot)) return slot;
      }
      return -1;
    };

    const onChange = (s: PadSnapshot) => {
      let p = pads.current.get(s.id);
      if (!p) {
        const slot = freeSlot();
        if (slot < 0) return;
        p = { slot, name: s.name, mapper: new GamepadMapper(), waitingForRest: true, up: 0, down: 0 };
        pads.current.set(s.id, p);
        note(`Controller connected: ${s.name}`);
      }
      p.name = s.name;

      if (p.waitingForRest) {
        if (!atRest(s)) {
          publishViews();
          return;
        }
        p.waitingForRest = false;
      }

      const o = p.mapper.update(s);
      if (o.armToggled) note(`${p.name}: ${p.mapper.armed ? 'armed' : 'disarmed (L1 + R1 to arm)'}`);
      if (o.disconnect) {
        // baggd Buddy drops the pad here; an app can't, so the pad just waits until it is at rest.
        p.waitingForRest = true;
      }
      const go = readyRef.current && !blocked.current;
      p.up = go ? o.upMask : 0;
      p.down = go ? o.downMask : 0;
      arbiter.set(p.slot, p.up, p.down);
      arbiter.apply();

      if (go && o.preset >= 0) {
        const preset = o.preset;
        const c = client.current;
        if (c) {
          void c.recallPreset(preset).then((ok) =>
            note(ok ? `${p!.name}: preset ${preset + 1}` : `${p!.name}: preset ${preset + 1} refused`),
          );
        }
      }
      publishViews();
    };

    const onDisconnect = (id: string) => {
      const p = pads.current.get(id);
      if (!p) return;
      pads.current.delete(id);
      arbiter.clear(p.slot);
      arbiter.apply();
      note(`Controller disconnected: ${p.name}`);
      publishViews();
    };

    const unsubscribe = padInput.subscribe(onChange, onDisconnect);
    return () => {
      unsubscribe();
      for (const p of pads.current.values()) arbiter.clear(p.slot);
      pads.current.clear();
      arbiter.apply();
    };
  }, [arbiter, client, note, padSupport.ok, publishViews]);

  // ---------------------------------------------------------------- safety

  const releaseAll = useCallback(() => {
    holds.current.clear();
    for (const p of pads.current.values()) {
      p.waitingForRest = true;
      p.up = 0;
      p.down = 0;
    }
    arbiter.clearAll();
    arbiter.apply();
    publishViews();
  }, [arbiter, publishViews]);

  // Leaving the app or the tab releases everything.
  useEffect(() => {
    const sub = AppState.addEventListener('change', (s) => s !== 'active' && releaseAll());
    let undoWeb = () => {};
    if (Platform.OS === 'web' && typeof window !== 'undefined') {
      const onVis = () => document.visibilityState === 'hidden' && releaseAll();
      window.addEventListener('blur', releaseAll);
      document.addEventListener('visibilitychange', onVis);
      undoWeb = () => {
        window.removeEventListener('blur', releaseAll);
        document.removeEventListener('visibilitychange', onVis);
      };
    }
    return () => {
      sub.remove();
      undoWeb();
    };
  }, [releaseAll]);

  // Losing control (3P) releases the pads; touch buttons disable themselves.
  useEffect(() => {
    if (ready) return;
    for (const p of pads.current.values()) {
      p.up = 0;
      p.down = 0;
      arbiter.clear(p.slot);
    }
    arbiter.apply();
    publishViews();
  }, [arbiter, publishViews, ready]);

  // Leaving the dashboard (disconnect) closes whatever is still open.
  useEffect(
    () => () => {
      holds.current.clear();
      arbiter.clearAll();
      arbiter.apply();
    },
    [arbiter],
  );

  /** Block (or unblock) touch and pads while an automated run drives the valves. */
  const setBlocked = useCallback(
    (on: boolean) => {
      if (blocked.current === on) return;
      blocked.current = on;
      if (on) releaseAll();
    },
    [releaseAll],
  );

  /** Corners the touch buttons and pads have open right now, for the dance recorder. */
  const open = useCallback(() => {
    const o = arbiter.open;
    return isUp(o.direction) ? { up: o.mask, down: 0 } : { up: 0, down: o.mask };
  }, [arbiter]);

  return { startHold, endHold, pads: padViews, padSupport, setBlocked, open };
}

export type ManualControl = ReturnType<typeof useManualControl>;
