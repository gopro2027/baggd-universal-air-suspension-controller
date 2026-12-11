'use client';

import { useCallback, useEffect, useRef, useState } from 'react';
import { ControlMode, Direction, PGN, PSI_TO_BAR } from 'baggd-ble';
import type { ManifoldState, EcuFaults, Quad } from 'baggd-ble';
import { HoldButton } from './HoldButton';
import { useManifold } from './useManifold';
import type { LogEntry } from './useManifold';

type Units = 'psi' | 'bar';

const CORNERS = [
  { id: 0, short: 'LF', name: 'Left front' },
  { id: 1, short: 'RF', name: 'Right front' },
  { id: 2, short: 'LR', name: 'Left rear' },
  { id: 3, short: 'RR', name: 'Right rear' },
] as const;

const GROUPS = [
  { id: 'front', label: 'Front', corners: [0, 1] },
  { id: 'rear', label: 'Rear', corners: [2, 3] },
  { id: 'all', label: 'All', corners: [0, 1, 2, 3] },
] as const;

const PGN_NAMES: Record<number, string> = Object.fromEntries(Object.entries(PGN).map(([k, v]) => [v, k]));
const MODE_NAMES: Record<number, string> = Object.fromEntries(
  Object.entries(ControlMode).map(([k, v]) => [v, k.replace(/_/g, ' ').toLowerCase()]),
);

const isUp = (d: number) => d === Direction.UP || d === Direction.FULL_UP;

function formatPressure(raw: number | undefined, units: Units) {
  if (raw === undefined) return '–';
  // Round to whole psi first, then convert.
  const psi = Math.floor(raw / 10);
  return units === 'psi' ? String(psi) : (psi * PSI_TO_BAR).toFixed(1);
}

const heightPct = (raw: number | undefined) => (raw === undefined ? '–' : `${Math.round(raw / 10)}%`);

export function Dashboard() {
  const mfd = useManifold();
  const { state, phase } = mfd;
  const [units, setUnits] = useState<Units>('psi');

  useEffect(() => {
    try {
      const u = localStorage.getItem('baggd.units');
      if (u === 'psi' || u === 'bar') setUnits(u);
    } catch {}
  }, []);
  const changeUnits = (u: Units) => {
    setUnits(u);
    try {
      localStorage.setItem('baggd.units', u);
    } catch {}
  };

  return (
    <div className="shell">
      <header className="topbar">
        <div className="brand">
          <span className="brand-mark" aria-hidden />
          <div>
            <h1>baggd</h1>
            <p>Air Lift Performance manifold over Web Bluetooth</p>
          </div>
        </div>
        <div className="topbar-actions">
          <div className="seg" role="group" aria-label="Pressure units">
            {(['psi', 'bar'] as const).map((u) => (
              <button key={u} type="button" aria-pressed={units === u} onClick={() => changeUnits(u)}>
                {u}
              </button>
            ))}
          </div>
          {phase === 'connected' ? (
            <>
              <StatusPill state={state} name={mfd.deviceName} simulated={mfd.isSimulator} />
              <button type="button" className="btn btn-ghost" onClick={() => void mfd.disconnect()}>
                Disconnect
              </button>
            </>
          ) : null}
        </div>
      </header>

      {phase === 'connected' && state ? (
        <Connected mfd={mfd} state={state} units={units} />
      ) : (
        <ConnectScreen mfd={mfd} />
      )}
    </div>
  );
}

// ------------------------------------------------------------------------------------------------

function ConnectScreen({ mfd }: { mfd: ReturnType<typeof useManifold> }) {
  const busy = mfd.phase === 'connecting';
  return (
    <main className="connect">
      <section className="connect-card">
        <h2>Connect to your manifold</h2>
        <p className="muted">
          Turn the ignition on so the manifold is powered, and close the official app on your phone (the manifold
          only talks to one controller at a time). Then pick the device from Chrome&apos;s Bluetooth chooser.
        </p>

        {mfd.bluetoothAvailable === false ? (
          <div className="notice notice-warn">
            This browser doesn&apos;t support Web Bluetooth. Use Chrome or Edge on desktop or Android, served from{' '}
            <code>localhost</code> or HTTPS. On Linux you may need to enable{' '}
            <code>chrome://flags/#enable-experimental-web-platform-features</code>.
          </div>
        ) : null}

        {mfd.error ? <div className="notice notice-error">{mfd.error}</div> : null}

        <div className="connect-actions">
          <button
            type="button"
            className="btn btn-primary"
            disabled={busy || mfd.bluetoothAvailable === false}
            onClick={() => void mfd.connectBluetooth()}
          >
            {busy ? 'Connecting…' : 'Connect via Bluetooth'}
          </button>
          <button type="button" className="btn" disabled={busy} onClick={() => void mfd.connectSimulator()}>
            Try the simulator
          </button>
        </div>

        <label className="field">
          <span>Client ID</span>
          <input
            value={mfd.clientId}
            maxLength={8}
            spellCheck={false}
            onChange={(e) => mfd.setClientId(e.target.value)}
            disabled={busy}
          />
          <small className="muted">
            8 characters sent in the CONNECT message. Keep it the same between sessions. The Android app uses the
            first 8 characters of the phone&apos;s Android ID.
          </small>
        </label>
      </section>
    </main>
  );
}

// ------------------------------------------------------------------------------------------------

function StatusPill({ state, name, simulated }: { state: ManifoldState | null; name: string | null; simulated: boolean }) {
  const ok = state?.haveControl;
  return (
    <span className={`pill ${ok ? 'pill-ok' : 'pill-wait'}`} title={name ?? undefined}>
      <span className="dot" />
      {simulated ? 'Simulator' : (name ?? 'Manifold')} · {ok ? 'in control' : 'taking control…'}
    </span>
  );
}

// ------------------------------------------------------------------------------------------------

function Connected({ mfd, state, units }: { mfd: ReturnType<typeof useManifold>; state: ManifoldState; units: Units }) {
  const client = mfd.client;
  const pressureMode = (state.status?.pressureState ?? 0) > 0;
  const ready = state.haveControl;

  // Active press-and-hold buttons: id -> corners + direction. Enforces the rule that you can't
  // raise one corner while lowering another.
  const holds = useRef(new Map<string, { corners: readonly number[]; dir: number }>());

  const startHold = useCallback(
    (id: string, corners: readonly number[], dir: number) => {
      const c = client.current;
      if (!c) return false;
      for (const h of holds.current.values()) if (isUp(h.dir) !== isUp(dir)) return false;
      holds.current.set(id, { corners, dir });
      void c.startManual(corners, dir);
      return true;
    },
    [client],
  );

  const endHold = useCallback(
    (id: string) => {
      const h = holds.current.get(id);
      if (!h) return;
      holds.current.delete(id);
      const stillHeld = new Set([...holds.current.values()].flatMap((x) => x.corners));
      void client.current?.stopManual(h.corners.filter((c) => !stillHeld.has(c)));
    },
    [client],
  );

  const target = pressureMode ? state.targetPressure : state.targetHeight;

  return (
    <main className="grid">
      <section className="panel vehicle" aria-label="Corners">
        <div className="panel-head">
          <h2>Ride</h2>
          <span className="mode-tag">{pressureMode ? 'Pressure mode' : 'Height mode'}</span>
        </div>
        <div className="corners">
          {CORNERS.map((c) => (
            <CornerCard
              key={c.id}
              corner={c}
              pressure={state.pressure?.[c.id]}
              height={state.height?.[c.id]}
              target={target?.[c.id]}
              pressureMode={pressureMode}
              units={units}
              disabled={!ready}
              onStart={(dir) => startHold(`corner-${c.id}`, [c.id], dir)}
              onEnd={() => endHold(`corner-${c.id}`)}
            />
          ))}
          <CarOutline />
        </div>

        <div className="groups">
          {GROUPS.map((g) => (
            <div className="group" key={g.id}>
              <span className="group-label">{g.label}</span>
              <HoldButton
                label={`${g.label} up`}
                disabled={!ready}
                onStart={() => startHold(`group-${g.id}`, g.corners, Direction.UP)}
                onEnd={() => endHold(`group-${g.id}`)}
              >
                <Arrow up /> Up
              </HoldButton>
              <HoldButton
                label={`${g.label} down`}
                disabled={!ready}
                onStart={() => startHold(`group-${g.id}`, g.corners, Direction.DOWN)}
                onEnd={() => endHold(`group-${g.id}`)}
              >
                <Arrow /> Down
              </HoldButton>
            </div>
          ))}
        </div>
        <p className="hint">Press and hold to inflate or deflate. Valves close as soon as you let go.</p>
      </section>

      <Presets mfd={mfd} state={state} units={units} pressureMode={pressureMode} ready={ready} />

      <aside className="side">
        <section className="panel">
          <h2>Tank</h2>
          <div className="tank">
            <span className="big">{formatPressure(state.analog?.tank, units)}</span>
            <span className="unit">{units}</span>
          </div>
          <Meter value={(state.analog?.tank ?? 0) / 10} max={200} />
          <dl className="kv">
            <dt>Output 1</dt>
            <dd>{state.io ? (state.io.outputs[0] ? 'on' : 'off') : '–'}</dd>
            <dt>Output 2</dt>
            <dd>{state.io ? (state.io.outputs[1] ? 'on' : 'off') : '–'}</dd>
          </dl>
        </section>

        <section className="panel">
          <h2>Status</h2>
          <dl className="kv">
            <dt>ECU mode</dt>
            <dd>{state.status ? (MODE_NAMES[state.status.controlMode] ?? state.status.controlMode) : '–'}</dd>
            <dt>Controller</dt>
            <dd>{state.status ? `source ${state.status.controlSource}${state.haveControl ? ' (this controller)' : ''}` : '–'}</dd>
            <dt>Moving</dt>
            <dd>{state.accel ? (state.accel.isMoving === 1 ? 'yes' : state.accel.isMoving === 0 ? 'no' : '?') : '–'}</dd>
          </dl>
          <Faults faults={state.faults} />
        </section>

        <section className="panel">
          <h2>Device</h2>
          <dl className="kv">
            <dt>Serial</dt>
            <dd>{state.serial || '–'}</dd>
            <dt>MAC suffix</dt>
            <dd>{state.macSuffix || '–'}</dd>
            <dt>ECU firmware</dt>
            <dd>{state.versions.ecu ?? '–'}</dd>
            <dt>ECU API</dt>
            <dd>
              {state.versions.ecuApi ?? '–'}
              {state.versions.ecuApi && !state.versions.ecuApi.startsWith('1.3.') ? ' ⚠' : ''}
            </dd>
            <dt>Display firmware</dt>
            <dd>{state.versions.display ?? '–'}</dd>
            <dt>Client ID</dt>
            <dd>
              <code>{mfd.clientId}</code>
            </dd>
          </dl>
        </section>
      </aside>

      <LogPanel log={mfd.log} onClear={mfd.clearLog} />
    </main>
  );
}

// ------------------------------------------------------------------------------------------------

interface CornerProps {
  corner: (typeof CORNERS)[number];
  pressure?: number;
  height?: number;
  target?: number;
  pressureMode: boolean;
  units: Units;
  disabled: boolean;
  onStart: (dir: number) => boolean;
  onEnd: () => void;
}

function CornerCard({ corner, pressure, height, target, pressureMode, units, disabled, onStart, onEnd }: CornerProps) {
  const level = pressureMode ? (pressure ?? 0) / 1500 : (height ?? 0) / 1000;
  const targetLevel = target === undefined ? null : pressureMode ? target / 1500 : target / 1000;
  return (
    <div className={`corner corner-${corner.short.toLowerCase()}`}>
      <div className="corner-head">
        <span className="corner-name">{corner.short}</span>
        <span className="muted small">{corner.name}</span>
      </div>
      <div className="corner-body">
        <div className="readout">
          <span className="big">{formatPressure(pressure, units)}</span>
          <span className="unit">{units}</span>
          <span className="sub">height {heightPct(height)}</span>
        </div>
        <div className="bar" role="img" aria-label={`${corner.name} ${pressureMode ? 'pressure' : 'height'} level`}>
          <div className="bar-fill" style={{ height: `${Math.min(100, Math.max(0, level * 100))}%` }} />
          {targetLevel !== null ? (
            <div className="bar-target" style={{ bottom: `${Math.min(100, Math.max(0, targetLevel * 100))}%` }} />
          ) : null}
        </div>
        <div className="corner-buttons">
          <HoldButton label={`${corner.name} up`} disabled={disabled} onStart={() => onStart(Direction.UP)} onEnd={onEnd}>
            <Arrow up />
          </HoldButton>
          <HoldButton label={`${corner.name} down`} disabled={disabled} onStart={() => onStart(Direction.DOWN)} onEnd={onEnd}>
            <Arrow />
          </HoldButton>
        </div>
      </div>
    </div>
  );
}

// ------------------------------------------------------------------------------------------------

function Presets({
  mfd,
  state,
  units,
  pressureMode,
  ready,
}: {
  mfd: ReturnType<typeof useManifold>;
  state: ManifoldState;
  units: Units;
  pressureMode: boolean;
  ready: boolean;
}) {
  const [saving, setSaving] = useState(false);
  const [busy, setBusy] = useState<number | null>(null);
  const [message, setMessage] = useState<string | null>(null);
  const presets = pressureMode ? state.pressurePresets : state.heightPresets;
  const activePreset =
    state.status &&
    (state.status.controlMode === ControlMode.HEIGHT_PRESET || state.status.controlMode === ControlMode.PRESSURE_PRESET)
      ? state.status.modeParam
      : null;

  const describe = (p: Quad) => {
    const front = (p[0] + p[1]) / 2;
    const rear = (p[2] + p[3]) / 2;
    return pressureMode
      ? `F ${formatPressure(front, units)} · R ${formatPressure(rear, units)} ${units}`
      : `F ${heightPct(front)} · R ${heightPct(rear)}`;
  };

  const onPreset = async (i: number) => {
    const c = mfd.client.current;
    if (!c) return;
    if (!saving) {
      await c.recallPreset(i);
      return;
    }
    const current = pressureMode ? state.pressure : state.height;
    if (!current) return;
    setBusy(i);
    setMessage(null);
    const ok = await c.savePreset(i, current, pressureMode ? 'pressure' : 'height');
    setBusy(null);
    setSaving(false);
    setMessage(ok ? `Saved current ride to preset ${i + 1}.` : `Saving preset ${i + 1} failed.`);
  };

  return (
    <section className="panel presets" aria-label="Presets">
      <div className="panel-head">
        <h2>Presets</h2>
        <button
          type="button"
          className={`btn btn-small ${saving ? 'btn-warn' : 'btn-ghost'}`}
          disabled={!ready || busy !== null}
          onClick={() => {
            setSaving((s) => !s);
            setMessage(null);
          }}
        >
          {saving ? 'Cancel save' : 'Save current…'}
        </button>
      </div>
      {saving ? (
        <div className="notice notice-warn">
          Pick a preset to overwrite with the current {pressureMode ? 'pressures' : 'heights'}.
        </div>
      ) : null}
      {message ? <div className="notice">{message}</div> : null}
      <div className="preset-row">
        {Array.from({ length: 5 }, (_, i) => (
          <button
            key={i}
            type="button"
            className={`preset ${activePreset === i && !saving ? 'is-active' : ''} ${saving ? 'is-saving' : ''}`}
            disabled={!ready || busy !== null}
            onClick={() => void onPreset(i)}
          >
            <span className="preset-num">{busy === i ? '…' : i + 1}</span>
            <span className="preset-values">{presets?.[i] ? describe(presets[i]) : 'loading…'}</span>
          </button>
        ))}
      </div>
    </section>
  );
}

// ------------------------------------------------------------------------------------------------

const FAULT_LABELS: Array<[keyof EcuFaults, string]> = [
  ['compressorFreeze', 'Compressor freeze'],
  ['compressorOverrun', 'Compressor overrun'],
  ['tankPressureLow', 'Tank pressure low'],
  ['invalidMount', 'Invalid mount'],
  ['highVoltage', 'High voltage'],
  ['lowVoltage', 'Low voltage'],
  ['ecuOverTemp', 'ECU over temperature'],
  ['factoryCal', 'Factory calibration'],
  ['heightLimitCal', 'Height limit calibration'],
  ['pressureCal', 'Pressure calibration'],
  ['heightCal', 'Height calibration'],
  ['accelCal', 'Accelerometer calibration'],
  ['btFault', 'Bluetooth fault'],
  ['minHeight', 'Below minimum height'],
  ['versionFault', 'Version mismatch'],
];

function Faults({ faults }: { faults: EcuFaults | null }) {
  if (!faults) return null;
  const active: string[] = FAULT_LABELS.filter(([k]) => faults[k] === 1).map(([, l]) => l);
  const perCorner: Array<[keyof EcuFaults, string]> = [
    ['heightSensorLimit', 'height sensor at limit'],
    ['heightSensorNotPresent', 'height sensor missing'],
    ['heightSensorRange', 'height sensor out of range'],
    ['leakDetect', 'leak detected'],
  ];
  for (const [k, l] of perCorner) {
    (faults[k] as number[]).forEach((v, i) => v && active.push(`${CORNERS[i].short} ${l}`));
  }
  faults.pressureSensor.forEach((v, i) => v && active.push(`${i < 4 ? CORNERS[i].short : 'Tank'} pressure sensor`));
  faults.valve.forEach((v, i) => v && active.push(`Valve ${i + 1}`));

  return active.length === 0 ? (
    <p className="faults-ok">No faults reported</p>
  ) : (
    <ul className="faults">
      {active.map((f) => (
        <li key={f}>{f}</li>
      ))}
    </ul>
  );
}

function LogPanel({ log, onClear }: { log: LogEntry[]; onClear: () => void }) {
  const [filter, setFilter] = useState('');
  const shown = log
    .filter((e) => !filter || (e.pgn !== undefined ? PGN_NAMES[e.pgn] ?? String(e.pgn) : e.text ?? '').toLowerCase().includes(filter.toLowerCase()))
    .slice(-80)
    .reverse();
  return (
    <details className="panel log">
      <summary>
        <h2>Frame log</h2>
        <span className="muted small">last {log.length} frames received</span>
      </summary>
      <div className="log-tools">
        <input placeholder="Filter, e.g. SPRING or REPLY" value={filter} onChange={(e) => setFilter(e.target.value)} />
        <button type="button" className="btn btn-small btn-ghost" onClick={onClear}>
          Clear
        </button>
      </div>
      <ol className="log-list">
        {shown.map((e) => (
          <li key={e.id} className={`log-${e.dir}`}>
            <time>{new Date(e.t).toLocaleTimeString([], { hour12: false })}</time>
            {e.dir === 'rx' ? (
              <>
                <span className="log-pgn">{PGN_NAMES[e.pgn!] ?? e.pgn}</span>
                <code>{e.data}</code>
              </>
            ) : (
              <span>{e.text}</span>
            )}
          </li>
        ))}
      </ol>
    </details>
  );
}

// ------------------------------------------------------------------------------------------------

function Meter({ value, max }: { value: number; max: number }) {
  return (
    <div className="meter" role="meter" aria-valuemin={0} aria-valuemax={max} aria-valuenow={value}>
      <div style={{ width: `${Math.min(100, (value / max) * 100)}%` }} />
    </div>
  );
}

function Arrow({ up }: { up?: boolean }) {
  return (
    <svg viewBox="0 0 24 24" width="18" height="18" aria-hidden style={{ transform: up ? undefined : 'rotate(180deg)' }}>
      <path d="M12 5l7 8h-4.5v6h-5v-6H5z" fill="currentColor" />
    </svg>
  );
}

function CarOutline() {
  return (
    <svg className="car" viewBox="0 0 120 220" aria-hidden>
      <rect x="22" y="10" width="76" height="200" rx="30" className="car-body" />
      <rect x="32" y="52" width="56" height="34" rx="8" className="car-glass" />
      <rect x="32" y="140" width="56" height="26" rx="8" className="car-glass" />
      <rect x="10" y="36" width="14" height="34" rx="5" className="car-wheel" />
      <rect x="96" y="36" width="14" height="34" rx="5" className="car-wheel" />
      <rect x="10" y="150" width="14" height="34" rx="5" className="car-wheel" />
      <rect x="96" y="150" width="14" height="34" rx="5" className="car-wheel" />
    </svg>
  );
}
