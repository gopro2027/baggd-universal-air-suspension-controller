// Connection state for the whole app: finds and connects a manifold of either brand (or a
// simulator), runs the matching client, and publishes its state at most 20 times a second.
// Port of the old web controller's useManifold hook.
import { useCallback, useEffect, useRef, useState } from 'react';
import { AppState, Platform } from 'react-native';
import { activateKeepAwakeAsync, deactivateKeepAwake } from 'expo-keep-awake';
import { DownClient, ManifoldClient, createDownSimulator, createSimulator } from 'baggd-ble';
import type {
  Brand,
  Capabilities,
  ConnectedTransport,
  FoundManifold,
  ManifoldState,
  SuspensionClient,
} from 'baggd-ble';
import { ble } from '../ble/connect';
import type { BluetoothSupport, RememberedDevice } from '../ble/types';
import { CLIENT_ID_KEY, LAST_DEVICE_KEY, load, randomClientId, save } from '../lib/storage';

export type ConnectionPhase = 'idle' | 'connecting' | 'connected' | 'error';

export interface LogEntry {
  id: number;
  t: number;
  dir: 'rx' | 'tx' | 'info';
  label?: string;
  hex?: string;
  text?: string;
}

const LOG_LIMIT = 200;
const KEEP_AWAKE_TAG = 'baggd-connected';

const clone = <T,>(v: T): T =>
  typeof structuredClone === 'function' ? structuredClone(v) : (JSON.parse(JSON.stringify(v)) as T);

const isCancel = (msg: string) => /cancelled|canceled|User cancelled/i.test(msg);

export function useSuspension() {
  const [phase, setPhase] = useState<ConnectionPhase>('idle');
  const [error, setError] = useState<string | null>(null);
  const [state, setState] = useState<ManifoldState | null>(null);
  const [deviceName, setDeviceName] = useState<string | null>(null);
  const [brand, setBrand] = useState<Brand | null>(null);
  const [capabilities, setCapabilities] = useState<Capabilities | null>(null);
  const [isSimulator, setIsSimulator] = useState(false);
  const [log, setLog] = useState<LogEntry[]>([]);
  const [clientId, setClientIdState] = useState('');
  const [support, setSupport] = useState<BluetoothSupport | null>(null);
  const [lastDevice, setLastDevice] = useState<RememberedDevice | null>(null);
  const [scanning, setScanning] = useState(false);
  const [found, setFound] = useState<FoundManifold[]>([]);

  const clientRef = useRef<SuspensionClient | null>(null);
  const clientIdRef = useRef('');
  const stopScanRef = useRef<(() => void) | null>(null);
  const logBuf = useRef<LogEntry[]>([]);
  const logId = useRef(0);
  const dirty = useRef(false);

  const refreshSupport = useCallback(async () => {
    const s = await ble.support();
    setSupport(s);
    return s;
  }, []);

  useEffect(() => {
    void (async () => {
      let id = await load(CLIENT_ID_KEY);
      if (!id || id.length !== 8) {
        id = randomClientId();
        await save(CLIENT_ID_KEY, id);
      }
      clientIdRef.current = id;
      setClientIdState(id);
      const last = await load(LAST_DEVICE_KEY);
      if (last) {
        try {
          const d = JSON.parse(last) as RememberedDevice;
          if (d.id && (d.brand === '3p' || d.brand === 'down')) setLastDevice(d);
        } catch {}
      }
      await refreshSupport();
    })();
  }, [refreshSupport]);

  const pushLog = useCallback((e: Omit<LogEntry, 'id' | 't'>) => {
    logBuf.current.push({ ...e, id: logId.current++, t: Date.now() });
    if (logBuf.current.length > LOG_LIMIT) logBuf.current.splice(0, logBuf.current.length - LOG_LIMIT);
    dirty.current = true;
  }, []);

  // A 3P ECU sends ~40 frames/s; coalesce them into at most 20 renders/s.
  useEffect(() => {
    const timer = setInterval(() => {
      if (!dirty.current) return;
      dirty.current = false;
      const c = clientRef.current;
      if (c) setState(clone(c.state));
      setLog(logBuf.current.slice());
    }, 50);
    return () => clearInterval(timer);
  }, []);

  const stopScan = useCallback(() => {
    stopScanRef.current?.();
    stopScanRef.current = null;
    setScanning(false);
  }, []);

  const attach = useCallback(
    async (transport: ConnectedTransport, simulated: boolean) => {
      const info = (text: string) => pushLog({ dir: 'info', text });
      const client: SuspensionClient =
        transport.brand === 'down'
          ? new DownClient(transport, { log: info })
          : new ManifoldClient(transport, { clientId: clientIdRef.current, log: info });
      clientRef.current = client;
      setDeviceName(transport.name);
      setBrand(client.brand);
      setCapabilities(client.capabilities);
      setIsSimulator(simulated);
      let wasConnected = false;
      client.subscribe((s) => {
        dirty.current = true;
        if (s.connected) wasConnected = true;
        else if (wasConnected && clientRef.current === client) {
          // Dropped after being up (RX timeout or link loss).
          clientRef.current = null;
          setPhase('idle');
          setState(null);
          setError('Connection to the manifold was lost.');
        }
      });
      client.onLog((f) => pushLog(f));
      info(
        client.brand === 'down'
          ? `Connected to ${transport.name}, reading the module`
          : `Connected to ${transport.name}, sending CONNECT as "${clientIdRef.current}"`,
      );
      const ok = await client.start();
      if (clientRef.current !== client) return false; // disconnected meanwhile
      if (!ok) {
        await client.stop();
        clientRef.current = null;
        setPhase('error');
        setError(
          client.brand === 'down'
            ? 'No data from the DOWN module. Check it is powered and not connected to another phone.'
            : client.state.authorized === false
              ? 'The manifold did not accept this app (CONNECT rejected or no reply). It may need to be put in pairing mode.'
              : 'No reply from the manifold.',
        );
        return false;
      }
      setState(clone(client.state));
      setPhase('connected');
      return true;
    },
    [pushLog],
  );

  const onLinkLost = useCallback(() => {
    pushLog({ dir: 'info', text: 'Bluetooth link lost' });
    void clientRef.current?.stop();
  }, [pushLog]);

  const fail = useCallback((e: unknown) => {
    const msg = e instanceof Error ? e.message : String(e);
    // Closing the browser's chooser is not an error worth shouting about.
    if (isCancel(msg)) {
      setPhase('idle');
      return;
    }
    setPhase('error');
    setError(msg);
  }, []);

  /** Web: the browser's device chooser. */
  const connectChooser = useCallback(async () => {
    setError(null);
    setPhase('connecting');
    try {
      const transport = await ble.choose(onLinkLost);
      await attach(transport, false);
    } catch (e) {
      fail(e);
    }
  }, [attach, fail, onLinkLost]);

  /** iOS/Android: scan and list manifolds in the app. */
  const startScan = useCallback(async () => {
    setError(null);
    const s = await refreshSupport();
    if (!s.ok) return;
    stopScan();
    setFound([]);
    setScanning(true);
    try {
      stopScanRef.current = await ble.scan(
        (d) =>
          setFound((list) => {
            const i = list.findIndex((x) => x.id === d.id);
            if (i < 0) return [...list, d];
            const next = list.slice();
            next[i] = d;
            return next;
          }),
        () => setScanning(false),
      );
    } catch (e) {
      setScanning(false);
      fail(e);
    }
  }, [fail, refreshSupport, stopScan]);

  /** iOS/Android: connect to a scanned or remembered device. */
  const connectDevice = useCallback(
    async (device: RememberedDevice) => {
      stopScan();
      setError(null);
      setPhase('connecting');
      try {
        const transport = await ble.connect(device, onLinkLost);
        if (await attach(transport, false)) {
          const remembered = { id: device.id, name: device.name, brand: device.brand };
          setLastDevice(remembered);
          await save(LAST_DEVICE_KEY, JSON.stringify(remembered));
        }
      } catch (e) {
        fail(e);
      }
    },
    [attach, fail, onLinkLost, stopScan],
  );

  const connectSimulator = useCallback(
    async (kind: Brand) => {
      stopScan();
      setError(null);
      setPhase('connecting');
      await attach(kind === 'down' ? createDownSimulator() : createSimulator(), true);
    },
    [attach, stopScan],
  );

  const disconnect = useCallback(async () => {
    const c = clientRef.current;
    clientRef.current = null;
    setPhase('idle');
    setState(null);
    setDeviceName(null);
    if (c) {
      await c.stopManual().catch(() => {});
      await c.stop();
    }
  }, []);

  const setClientId = useCallback((id: string) => {
    clientIdRef.current = id;
    setClientIdState(id);
    void save(CLIENT_ID_KEY, id);
  }, []);

  /** An info line in the log. */
  const note = useCallback((text: string) => pushLog({ dir: 'info', text }), [pushLog]);

  const clearLog = useCallback(() => {
    logBuf.current = [];
    dirty.current = true;
  }, []);

  // Never leave valves open if the app goes to the background or the page goes away.
  useEffect(() => {
    const close = () => void clientRef.current?.stopManual();
    const sub = AppState.addEventListener('change', (s) => s !== 'active' && close());
    let undoWeb = () => {};
    if (Platform.OS === 'web' && typeof window !== 'undefined') {
      const onVis = () => document.visibilityState === 'hidden' && close();
      window.addEventListener('blur', close);
      window.addEventListener('pagehide', close);
      document.addEventListener('visibilitychange', onVis);
      undoWeb = () => {
        window.removeEventListener('blur', close);
        window.removeEventListener('pagehide', close);
        document.removeEventListener('visibilitychange', onVis);
      };
    }
    return () => {
      sub.remove();
      undoWeb();
      stopScanRef.current?.();
      void clientRef.current?.stop();
    };
  }, []);

  // Keep the screen on while connected.
  useEffect(() => {
    if (phase !== 'connected') return;
    activateKeepAwakeAsync(KEEP_AWAKE_TAG).catch(() => {});
    return () => {
      deactivateKeepAwake(KEEP_AWAKE_TAG).catch(() => {});
    };
  }, [phase]);

  return {
    phase,
    error,
    state,
    deviceName,
    brand,
    capabilities,
    isSimulator,
    log,
    clientId,
    setClientId,
    support,
    refreshSupport,
    picker: ble.picker,
    lastDevice,
    scanning,
    found,
    client: clientRef,
    connectChooser,
    startScan,
    stopScan,
    connectDevice,
    connectSimulator,
    disconnect,
    clearLog,
    note,
  };
}

export type Suspension = ReturnType<typeof useSuspension>;

/** The DOWN client, when connected to a DOWN module. */
export function downClient(s: Suspension): DownClient | null {
  const c = s.client.current;
  return c instanceof DownClient ? c : null;
}

/** The connected client when it can run dances and phone presets (DOWN or 3P/3H), else null. */
export function motionClient(s: Suspension): DownClient | ManifoldClient | null {
  const c = s.client.current;
  return c instanceof DownClient || c instanceof ManifoldClient ? c : null;
}
