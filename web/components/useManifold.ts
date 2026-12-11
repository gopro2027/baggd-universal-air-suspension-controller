'use client';

import { useCallback, useEffect, useRef, useState } from 'react';
import { ManifoldClient, connectWebBluetooth, createSimulator } from 'baggd-ble';
import type { ManifoldState, ManifoldTransport, Frame } from 'baggd-ble';

export type ConnectionPhase = 'idle' | 'connecting' | 'connected' | 'error';

export interface LogEntry {
  id: number;
  t: number;
  dir: 'rx' | 'info';
  pgn?: number;
  data?: string;
  text?: string;
}

const LOG_LIMIT = 200;
const CLIENT_ID_KEY = 'baggd.clientId';

function loadClientId(): string {
  try {
    const saved = localStorage.getItem(CLIENT_ID_KEY);
    if (saved && saved.length === 8) return saved;
  } catch {}
  const id = Array.from(crypto.getRandomValues(new Uint8Array(4)), (b) => b.toString(16).padStart(2, '0')).join('');
  try {
    localStorage.setItem(CLIENT_ID_KEY, id);
  } catch {}
  return id;
}

export function useManifold() {
  const [phase, setPhase] = useState<ConnectionPhase>('idle');
  const [error, setError] = useState<string | null>(null);
  const [state, setState] = useState<ManifoldState | null>(null);
  const [deviceName, setDeviceName] = useState<string | null>(null);
  const [isSimulator, setIsSimulator] = useState(false);
  const [log, setLog] = useState<LogEntry[]>([]);
  const [clientId, setClientIdState] = useState('');
  const [bluetoothAvailable, setBluetoothAvailable] = useState<boolean | null>(null);

  const clientRef = useRef<ManifoldClient | null>(null);
  const logBuf = useRef<LogEntry[]>([]);
  const logId = useRef(0);
  const dirty = useRef(false);

  useEffect(() => {
    setClientIdState(loadClientId());
    setBluetoothAvailable(typeof navigator !== 'undefined' && 'bluetooth' in navigator);
  }, []);

  const pushLog = useCallback((e: Omit<LogEntry, 'id' | 't'>) => {
    logBuf.current.push({ ...e, id: logId.current++, t: Date.now() });
    if (logBuf.current.length > LOG_LIMIT) logBuf.current.splice(0, logBuf.current.length - LOG_LIMIT);
    dirty.current = true;
  }, []);

  // The ECU sends ~40 frames/s; coalesce them into at most 20 renders/s.
  useEffect(() => {
    const timer = setInterval(() => {
      if (!dirty.current) return;
      dirty.current = false;
      const c = clientRef.current;
      if (c) setState(structuredClone(c.state));
      setLog(logBuf.current.slice());
    }, 50);
    return () => clearInterval(timer);
  }, []);

  const attach = useCallback(
    async (transport: ManifoldTransport, name: string, simulated: boolean) => {
      const client = new ManifoldClient(transport, {
        clientId,
        log: (text) => pushLog({ dir: 'info', text }),
      });
      clientRef.current = client;
      setDeviceName(name);
      setIsSimulator(simulated);
      let wasConnected = false;
      client.subscribe((s) => {
        dirty.current = true;
        if (s.connected) wasConnected = true;
        else if (wasConnected && clientRef.current === client) {
          // Dropped after being up (RX timeout or link loss).
          setPhase('idle');
          setError('Connection to the manifold was lost.');
          clientRef.current = null;
        }
      });
      client.onFrame((f: Frame) =>
        pushLog({ dir: 'rx', pgn: f.pgn, data: Array.from(f.data, (b) => b.toString(16).padStart(2, '0')).join(' ') }),
      );
      pushLog({ dir: 'info', text: `Connected to ${name}, sending CONNECT as "${clientId}"` });
      const ok = await client.start();
      if (!ok) {
        await client.stop();
        clientRef.current = null;
        setPhase('error');
        setError(
          client.state.authorized === false
            ? 'The manifold did not accept this app (CONNECT rejected or no reply). It may need to be put in pairing mode.'
            : 'No reply from the manifold.',
        );
        return;
      }
      setPhase('connected');
    },
    [clientId, pushLog],
  );

  const connectBluetooth = useCallback(async () => {
    setError(null);
    setPhase('connecting');
    try {
      const transport = await connectWebBluetooth(() => {
        pushLog({ dir: 'info', text: 'GATT server disconnected' });
        void clientRef.current?.stop();
      });
      await attach(transport, transport.name, false);
    } catch (e) {
      const msg = e instanceof Error ? e.message : String(e);
      // User closing the chooser is not an error worth shouting about.
      if (/cancelled|canceled|User cancelled/i.test(msg)) {
        setPhase('idle');
        return;
      }
      setPhase('error');
      setError(msg);
    }
  }, [attach, pushLog]);

  const connectSimulator = useCallback(async () => {
    setError(null);
    setPhase('connecting');
    const sim = createSimulator();
    await attach(sim, sim.name, true);
  }, [attach]);

  const disconnect = useCallback(async () => {
    const c = clientRef.current;
    clientRef.current = null;
    if (c) {
      await c.stopManual().catch(() => {});
      await c.stop();
    }
    setPhase('idle');
    setState(null);
    setDeviceName(null);
  }, []);

  const setClientId = useCallback((id: string) => {
    setClientIdState(id);
    try {
      localStorage.setItem(CLIENT_ID_KEY, id);
    } catch {}
  }, []);

  // Never leave valves open if the page goes away.
  useEffect(() => {
    const close = () => void clientRef.current?.stopManual();
    const onVis = () => document.visibilityState === 'hidden' && close();
    window.addEventListener('blur', close);
    window.addEventListener('pagehide', close);
    document.addEventListener('visibilitychange', onVis);
    return () => {
      window.removeEventListener('blur', close);
      window.removeEventListener('pagehide', close);
      document.removeEventListener('visibilitychange', onVis);
      void clientRef.current?.stop();
    };
  }, []);

  return {
    phase,
    error,
    state,
    deviceName,
    isSimulator,
    log,
    clientId,
    setClientId,
    bluetoothAvailable,
    client: clientRef,
    connectBluetooth,
    connectSimulator,
    disconnect,
    clearLog: () => {
      logBuf.current = [];
      dirty.current = true;
    },
  };
}
