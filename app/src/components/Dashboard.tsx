// Connected view: ride controls, presets and the side panels. Layout follows the old web
// controller: two columns from 900 px wide, one column below that.
import { useCallback, useRef } from 'react';
import { StyleSheet, View, useWindowDimensions } from 'react-native';
import { Direction } from 'baggd-ble';
import type { ManifoldState } from 'baggd-ble';
import type { Suspension } from '../hooks/useSuspension';
import { CORNERS } from '../lib/corners';
import { clamp01, formatPressure, heightPct } from '../lib/format';
import type { Units } from '../lib/format';
import { NARROW, WIDE, colors } from '../theme';
import { DownModulePanel } from './DownModulePanel';
import { HoldButton } from './HoldButton';
import { Arrow, CarOutline } from './icons';
import { LogPanel } from './LogPanel';
import { PresetsPanel } from './PresetsPanel';
import { DevicePanel, StatusPanel, TankPanel } from './SidePanels';
import { H2, Muted, Panel, PanelHead, T, s } from './ui';

const GROUPS = [
  { id: 'front', label: 'Front', corners: [0, 1] },
  { id: 'rear', label: 'Rear', corners: [2, 3] },
  { id: 'all', label: 'All', corners: [0, 1, 2, 3] },
] as const;

const isUp = (d: number) => d === Direction.UP || d === Direction.FULL_UP;

export function Dashboard({ sus, state, units, mounted }: { sus: Suspension; state: ManifoldState; units: Units; mounted: boolean }) {
  const { width } = useWindowDimensions();
  const w = mounted ? width : 0;
  const wide = w >= WIDE;
  const narrow = w < NARROW;
  const caps = sus.capabilities;
  const isDown = sus.brand === 'down';

  const side = (
    <View style={[styles.side, wide && styles.sideWide]}>
      <TankPanel state={state} units={units} showOutputs={!!caps?.outputs} />
      <StatusPanel sus={sus} state={state} />
      <DevicePanel sus={sus} state={state} />
    </View>
  );
  const downPanel = isDown ? <DownModulePanel sus={sus} state={state} /> : null;

  return (
    <View style={styles.grid}>
      <View style={[styles.columns, wide && styles.columnsWide]}>
        <View style={styles.main}>
          <RidePanel sus={sus} state={state} units={units} narrow={narrow} />
          <PresetsPanel sus={sus} state={state} units={units} narrow={narrow} />
          {wide ? downPanel : null}
        </View>
        {side}
      </View>
      {wide ? null : downPanel}
      <LogPanel log={sus.log} onClear={sus.clearLog} narrow={narrow} />
    </View>
  );
}

// ------------------------------------------------------------------------------------------------

function RidePanel({ sus, state, units, narrow }: { sus: Suspension; state: ManifoldState; units: Units; narrow: boolean }) {
  const client = sus.client;
  const pressureMode = (state.status?.pressureState ?? 0) > 0;
  const ready = state.haveControl;
  const showHeight = !!sus.capabilities?.heightMode;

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
  const tag =
    sus.brand === 'down'
      ? state.down?.gear
        ? `Gear ${state.down.gear}`
        : 'No gear active'
      : pressureMode
        ? 'Pressure mode'
        : 'Height mode';

  const card = (i: 0 | 1 | 2 | 3) => {
    const c = CORNERS[i];
    return (
      <CornerCard
        key={c.id}
        corner={c}
        pressure={state.pressure?.[c.id]}
        height={state.height?.[c.id]}
        target={target?.[c.id]}
        pressureMode={pressureMode}
        showHeight={showHeight}
        units={units}
        narrow={narrow}
        disabled={!ready}
        onStart={(dir) => startHold(`corner-${c.id}`, [c.id], dir)}
        onEnd={() => endHold(`corner-${c.id}`)}
      />
    );
  };

  return (
    <Panel label="Corners">
      <PanelHead>
        <H2>Ride</H2>
        <View style={styles.modeTag}>
          <T style={styles.modeTagText}>{tag}</T>
        </View>
      </PanelHead>

      {narrow ? (
        <View style={styles.cornersNarrow}>
          <View style={styles.cornerRow}>
            {card(0)}
            {card(1)}
          </View>
          <View style={styles.cornerRow}>
            {card(2)}
            {card(3)}
          </View>
        </View>
      ) : (
        <View style={styles.corners}>
          <View style={styles.cornerCol}>
            {card(0)}
            {card(2)}
          </View>
          <CarOutline style={styles.car} />
          <View style={styles.cornerCol}>
            {card(1)}
            {card(3)}
          </View>
        </View>
      )}

      <View style={[styles.groups, narrow && styles.groupsNarrow]}>
        {GROUPS.map((g) => (
          <View style={[styles.group, !narrow && { flex: 1 }]} key={g.id}>
            <T style={styles.groupLabel}>{g.label}</T>
            <View style={styles.groupButtons}>
              <HoldButton
                grow
                dir="up"
                label={`${g.label} up`}
                disabled={!ready}
                onStart={() => startHold(`group-${g.id}`, g.corners, Direction.UP)}
                onEnd={() => endHold(`group-${g.id}`)}
              >
                <Arrow up />
                <T style={styles.holdText}>Up</T>
              </HoldButton>
              <HoldButton
                grow
                dir="down"
                label={`${g.label} down`}
                disabled={!ready}
                onStart={() => startHold(`group-${g.id}`, g.corners, Direction.DOWN)}
                onEnd={() => endHold(`group-${g.id}`)}
              >
                <Arrow />
                <T style={styles.holdText}>Down</T>
              </HoldButton>
            </View>
          </View>
        ))}
      </View>
      <Muted style={styles.hint}>Press and hold to inflate or deflate. Valves close as soon as you let go.</Muted>
    </Panel>
  );
}

interface CornerProps {
  corner: (typeof CORNERS)[number];
  pressure?: number;
  height?: number;
  target?: number;
  pressureMode: boolean;
  showHeight: boolean;
  units: Units;
  narrow: boolean;
  disabled: boolean;
  onStart: (dir: number) => boolean;
  onEnd: () => void;
}

function CornerCard({ corner, pressure, height, target, pressureMode, showHeight, units, narrow, disabled, onStart, onEnd }: CornerProps) {
  const level = pressureMode ? (pressure ?? 0) / 1500 : (height ?? 0) / 1000;
  const targetLevel = target === undefined ? null : pressureMode ? target / 1500 : target / 1000;
  return (
    <View style={styles.corner}>
      <View style={styles.cornerHead}>
        <T style={styles.cornerName}>{corner.short}</T>
        {narrow ? null : <Muted style={s.small}>{corner.name}</Muted>}
      </View>
      <View style={styles.cornerBody}>
        <View style={styles.readout}>
          <View style={styles.readoutTop}>
            <T style={[s.big, narrow && styles.bigNarrow]}>{formatPressure(pressure, units)}</T>
            <T style={s.unit}>{units}</T>
          </View>
          {showHeight ? <Muted style={styles.sub}>height {heightPct(height)}</Muted> : null}
        </View>
        <View style={styles.bar} role="img" aria-label={`${corner.name} ${pressureMode ? 'pressure' : 'height'} level`}>
          <View style={[styles.barFill, { height: `${clamp01(level) * 100}%` }]} />
          {targetLevel !== null ? <View style={[styles.barTarget, { bottom: `${clamp01(targetLevel) * 100}%` }]} /> : null}
        </View>
        <View style={styles.cornerButtons}>
          <HoldButton dir="up" label={`${corner.name} up`} disabled={disabled} onStart={() => onStart(Direction.UP)} onEnd={onEnd}>
            <Arrow up />
          </HoldButton>
          <HoldButton dir="down" label={`${corner.name} down`} disabled={disabled} onStart={() => onStart(Direction.DOWN)} onEnd={onEnd}>
            <Arrow />
          </HoldButton>
        </View>
      </View>
    </View>
  );
}

const styles = StyleSheet.create({
  grid: { gap: 16 },
  columns: { gap: 16 },
  columnsWide: { flexDirection: 'row', alignItems: 'flex-start' },
  main: { flex: 1, minWidth: 0, gap: 16 },
  side: { gap: 16 },
  sideWide: { width: 320 },
  modeTag: {
    borderWidth: 1,
    borderColor: colors.accentBorder,
    borderRadius: 999,
    paddingVertical: 3,
    paddingHorizontal: 10,
  },
  modeTagText: { fontSize: 12, lineHeight: 16, fontWeight: '600', color: colors.accent },
  corners: { flexDirection: 'row', gap: 14 },
  cornerCol: { flex: 1, minWidth: 0, gap: 14 },
  car: { width: 120, alignSelf: 'center', aspectRatio: 120 / 220, maxHeight: 300 },
  cornersNarrow: { gap: 10 },
  cornerRow: { flexDirection: 'row', gap: 10 },
  corner: {
    flex: 1,
    minWidth: 0,
    backgroundColor: colors.panel2,
    borderWidth: 1,
    borderColor: colors.line,
    borderRadius: 12,
    padding: 12,
  },
  cornerHead: { flexDirection: 'row', alignItems: 'baseline', gap: 8, marginBottom: 8 },
  cornerName: { fontWeight: '700', letterSpacing: 0.6 },
  cornerBody: { flexDirection: 'row', gap: 10, alignItems: 'stretch' },
  readout: { flex: 1, minWidth: 0, justifyContent: 'center', gap: 4 },
  readoutTop: { flexDirection: 'row', alignItems: 'baseline', flexWrap: 'wrap', gap: 6 },
  bigNarrow: { fontSize: 30, lineHeight: 34 },
  sub: { fontSize: 13, lineHeight: 18, fontVariant: ['tabular-nums'] },
  bar: { width: 14, minHeight: 96, backgroundColor: colors.well, borderRadius: 7, overflow: 'hidden' },
  barFill: { position: 'absolute', left: 0, right: 0, bottom: 0, backgroundColor: colors.accent },
  barTarget: { position: 'absolute', left: 0, right: 0, height: 2, backgroundColor: colors.warn },
  cornerButtons: { gap: 8, justifyContent: 'center' },
  groups: { flexDirection: 'row', gap: 12, marginTop: 14 },
  groupsNarrow: { flexDirection: 'column' },
  group: {
    backgroundColor: colors.panel2,
    borderWidth: 1,
    borderColor: colors.line,
    borderRadius: 12,
    padding: 10,
    gap: 8,
  },
  groupLabel: {
    fontSize: 12,
    lineHeight: 16,
    fontWeight: '700',
    color: colors.muted,
    textTransform: 'uppercase',
    letterSpacing: 1,
  },
  groupButtons: { flexDirection: 'row', gap: 8 },
  holdText: { fontWeight: '600' },
  hint: { marginTop: 12, fontSize: 13, lineHeight: 18 },
});
