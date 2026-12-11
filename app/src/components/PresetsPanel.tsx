import { useState } from 'react';
import { Pressable, StyleSheet, View } from 'react-native';
import { ControlMode } from 'baggd-ble';
import type { ManifoldState, Quad } from 'baggd-ble';
import { downClient } from '../hooks/useSuspension';
import type { Suspension } from '../hooks/useSuspension';
import { formatPressure, heightPct } from '../lib/format';
import type { Units } from '../lib/format';
import { colors } from '../theme';
import { Btn, H2, Muted, Notice, Panel, PanelHead, T } from './ui';

export function PresetsPanel({ sus, state, units, narrow }: { sus: Suspension; state: ManifoldState; units: Units; narrow: boolean }) {
  const [saving, setSaving] = useState(false);
  const [busy, setBusy] = useState<number | null>(null);
  const [message, setMessage] = useState<string | null>(null);
  const isDown = sus.brand === 'down';
  const noun = isDown ? 'gear' : 'preset';
  const pressureMode = (state.status?.pressureState ?? 0) > 0;
  const ready = state.haveControl;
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
    const c = sus.client.current;
    if (!c) return;
    if (!saving) {
      setMessage(null);
      const ok = await c.recallPreset(i);
      if (!ok && isDown) {
        const wait = downClient(sus)?.presetCooldownLeft() ?? 0;
        setMessage(
          wait > 0
            ? `Wait ${Math.ceil(wait / 1000)} s between gear changes.`
            : `Gear ${i + 1} hasn’t been read from the module yet.`,
        );
      }
      return;
    }
    const current = pressureMode ? state.pressure : state.height;
    if (!current) return;
    setBusy(i);
    setMessage(null);
    const ok = await c.savePreset(i, current);
    setBusy(null);
    setSaving(false);
    setMessage(ok ? `Saved current ride to ${noun} ${i + 1}.` : `Saving ${noun} ${i + 1} failed.`);
  };

  return (
    <Panel label={isDown ? 'Gears' : 'Presets'}>
      <PanelHead>
        <H2>{isDown ? 'Gears' : 'Presets'}</H2>
        <Btn
          small
          variant={saving ? 'warn' : 'ghost'}
          disabled={!ready || busy !== null}
          onPress={() => {
            setSaving((v) => !v);
            setMessage(null);
          }}
        >
          {saving ? 'Cancel save' : 'Save current…'}
        </Btn>
      </PanelHead>
      {saving ? (
        <Notice kind="warn">{`Pick a ${noun} to overwrite with the current ${pressureMode ? 'pressures' : 'heights'}.`}</Notice>
      ) : null}
      {message ? <Notice>{message}</Notice> : null}
      <View style={styles.row}>
        {Array.from({ length: 5 }, (_, i) => {
          const active = activePreset === i && !saving;
          const p = presets?.[i];
          const disabled = !ready || busy !== null;
          return (
            <Pressable
              key={i}
              role="button"
              aria-label={`${saving ? 'Save to' : 'Recall'} ${noun} ${i + 1}`}
              aria-disabled={disabled}
              aria-selected={active}
              disabled={disabled}
              onPress={() => void onPreset(i)}
              style={({ pressed }) => [
                styles.preset,
                narrow && styles.presetNarrow,
                active && styles.active,
                saving && styles.saving,
                pressed && styles.pressed,
                disabled && styles.disabled,
              ]}
            >
              <T style={styles.num}>{busy === i ? '…' : i + 1}</T>
              <Muted style={styles.values}>{p ? describe(p) : isDown ? 'not read yet' : 'loading…'}</Muted>
            </Pressable>
          );
        })}
      </View>
    </Panel>
  );
}

const styles = StyleSheet.create({
  row: { flexDirection: 'row', flexWrap: 'wrap', gap: 10 },
  preset: {
    flexGrow: 1,
    flexBasis: 0,
    minWidth: 100,
    gap: 6,
    padding: 12,
    borderRadius: 12,
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel2,
  },
  presetNarrow: { flexBasis: 110 },
  active: { borderColor: colors.accent, backgroundColor: colors.accentSoft },
  saving: { borderStyle: 'dashed', borderColor: colors.warn },
  pressed: { borderColor: colors.accent },
  disabled: { opacity: 0.5 },
  num: { fontSize: 26, lineHeight: 28, fontWeight: '700' },
  values: { fontSize: 12, lineHeight: 16, fontVariant: ['tabular-nums'] },
});
