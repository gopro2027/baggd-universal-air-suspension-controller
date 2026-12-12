import { StyleSheet, View } from 'react-native';
import { BRAND_NAMES, ControlMode } from 'baggd-ble';
import type { EcuFaults, ManifoldState } from 'baggd-ble';
import type { Suspension } from '../hooks/useSuspension';
import { formatPressure } from '../lib/format';
import type { Units } from '../lib/format';
import { colors } from '../theme';
import { CORNERS } from '../lib/corners';
import { H2, KV, Meter, Mono, Panel, T, s } from './ui';

const MODE_NAMES: Record<number, string> = Object.fromEntries(
  Object.entries(ControlMode).map(([k, v]) => [v, k.replace(/_/g, ' ').toLowerCase()]),
);

const onOff = (v: boolean | number | undefined) => (v === undefined ? '–' : v ? 'on' : 'off');

export function TankPanel({ state, units, showOutputs }: { state: ManifoldState; units: Units; showOutputs: boolean }) {
  // Index 4 of the pressure sensor faults is the tank sensor.
  const fault = !!state.faults?.pressureSensor[4];
  return (
    <Panel label="Tank">
      <H2 style={styles.title}>Tank</H2>
      {fault ? (
        <T style={styles.sensorFault}>sensor fault</T>
      ) : (
        <View style={styles.tank}>
          <T style={s.big}>{formatPressure(state.analog?.tank, units)}</T>
          <T style={s.unit}>{units}</T>
        </View>
      )}
      <Meter value={fault ? 0 : (state.analog?.tank ?? 0) / 10} max={200} />
      {showOutputs ? (
        <KV
          rows={[
            ['Output 1', state.io ? onOff(state.io.outputs[0]) : '–'],
            ['Output 2', state.io ? onOff(state.io.outputs[1]) : '–'],
          ]}
        />
      ) : null}
    </Panel>
  );
}

export function StatusPanel({ sus, state }: { sus: Suspension; state: ManifoldState }) {
  if (sus.brand === 'down') {
    const d = state.down;
    return (
      <Panel label="Status">
        <H2 style={styles.title}>Status</H2>
        <KV
          rows={[
            ['Active gear', d ? (d.gear ? String(d.gear) : 'none') : '–'],
            ['Gears read', d ? `${d.presetKnown.filter(Boolean).length} of 5` : '–'],
            ['PIN', d?.pinKnown ? (d.pinSet ? 'set' : 'not set') : 'unknown'],
          ]}
        />
      </Panel>
    );
  }
  return (
    <Panel label="Status">
      <H2 style={styles.title}>Status</H2>
      <KV
        rows={[
          ['ECU mode', state.status ? (MODE_NAMES[state.status.controlMode] ?? String(state.status.controlMode)) : '–'],
          [
            'Controller',
            state.status ? `source ${state.status.controlSource}${state.haveControl ? ' (this controller)' : ''}` : '–',
          ],
          ['Moving', state.accel ? (state.accel.isMoving === 1 ? 'yes' : state.accel.isMoving === 0 ? 'no' : '?') : '–'],
        ]}
      />
      <Faults faults={state.faults} />
    </Panel>
  );
}

export function DevicePanel({ sus, state }: { sus: Suspension; state: ManifoldState }) {
  const protocol = sus.brand ? BRAND_NAMES[sus.brand] : '–';
  if (sus.brand === 'down') {
    return (
      <Panel label="Device">
        <H2 style={styles.title}>Device</H2>
        <KV
          rows={[
            ['Name', sus.isSimulator ? 'Simulator' : (sus.deviceName ?? '–')],
            ['Protocol', protocol],
          ]}
        />
      </Panel>
    );
  }
  const api = state.versions.ecuApi;
  return (
    <Panel label="Device">
      <H2 style={styles.title}>Device</H2>
      <KV
        rows={[
          ['Protocol', protocol],
          ['Serial', state.serial || '–'],
          ['MAC suffix', state.macSuffix || '–'],
          ['ECU firmware', state.versions.ecu ?? '–'],
          ['ECU API', api ? `${api}${api.startsWith('1.3.') ? '' : ' ⚠'}` : '–'],
          ['Display firmware', state.versions.display ?? '–'],
          ['Client ID', <Mono key="id">{sus.clientId}</Mono>],
        ]}
      />
    </Panel>
  );
}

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

const PER_CORNER: Array<[keyof EcuFaults, string]> = [
  ['heightSensorLimit', 'height sensor at limit'],
  ['heightSensorNotPresent', 'height sensor missing'],
  ['heightSensorRange', 'height sensor out of range'],
  ['leakDetect', 'leak detected'],
];

function Faults({ faults }: { faults: EcuFaults | null }) {
  if (!faults) return null;
  const active: string[] = FAULT_LABELS.filter(([k]) => faults[k] === 1).map(([, l]) => l);
  for (const [k, l] of PER_CORNER) {
    (faults[k] as number[]).forEach((v, i) => v && active.push(`${CORNERS[i].short} ${l}`));
  }
  faults.pressureSensor.forEach((v, i) => v && active.push(`${i < 4 ? CORNERS[i].short : 'Tank'} pressure sensor`));
  faults.valve.forEach((v, i) => v && active.push(`Valve ${i + 1}`));

  if (active.length === 0) return <T style={styles.ok}>No faults reported</T>;
  return (
    <View style={styles.faults} role="list">
      {active.map((f) => (
        <View key={f} style={styles.fault} role="listitem">
          <T style={styles.faultText}>{f}</T>
        </View>
      ))}
    </View>
  );
}

const styles = StyleSheet.create({
  title: { marginBottom: 10 },
  tank: { flexDirection: 'row', alignItems: 'baseline', gap: 6, marginBottom: 10 },
  sensorFault: { fontSize: 16, lineHeight: 22, fontWeight: '600', color: colors.error, marginBottom: 10 },
  ok: { marginTop: 12, color: colors.up, fontSize: 14 },
  faults: { marginTop: 12, gap: 4 },
  fault: {
    backgroundColor: colors.errorSoft,
    borderWidth: 1,
    borderColor: 'rgba(255, 107, 107, 0.3)',
    borderRadius: 8,
    paddingVertical: 4,
    paddingHorizontal: 8,
  },
  faultText: { fontSize: 13, lineHeight: 18, color: colors.error },
});
