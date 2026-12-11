// DOWN-only controls: lie down, the module's stored settings and its PIN. Nothing here is written
// on connect; every write asks first. All of it is untested on a real module.
import { useState } from 'react';
import type { ReactNode } from 'react';
import { Pressable, StyleSheet, TextInput, View } from 'react-native';
import type { ManifoldState } from 'baggd-ble';
import { downClient } from '../hooks/useSuspension';
import type { Suspension } from '../hooks/useSuspension';
import { confirm } from '../lib/confirm';
import { colors } from '../theme';
import { Btn, H2, Muted, Notice, Panel, PanelHead, Seg, T, s } from './ui';

type IgnitionValue = 'off' | 1 | 2 | 3 | 4 | 5;

const IGNITION_OPTIONS: ReadonlyArray<{ value: IgnitionValue; label: string }> = [
  { value: 'off', label: 'Off' },
  { value: 1, label: '1' },
  { value: 2, label: '2' },
  { value: 3, label: '3' },
  { value: 4, label: '4' },
  { value: 5, label: '5' },
];

const ON_OFF = [
  { value: 'on', label: 'On' },
  { value: 'off', label: 'Off' },
] as const;

const UNTESTED = 'This is untested on a real DOWN module and may be inverted.';

export function DownModulePanel({ sus, state }: { sus: Suspension; state: ManifoldState }) {
  const [message, setMessage] = useState<string | null>(null);
  const [pin, setPin] = useState('');
  const d = state.down;
  const settings = d?.settings ?? null;
  const ready = state.haveControl;

  const report = (sent: boolean, what: string) =>
    setMessage(sent ? `${what} sent. The value below is what the module reports back.` : `${what} was not sent: the module isn’t ready.`);

  const write = async (title: string, detail: string, run: () => boolean) => {
    const ok = await confirm(title, `${detail}\n\nThis writes to the module’s memory. ${UNTESTED}`, 'Write');
    if (!ok) return;
    const dc = downClient(sus);
    report(!!dc && run(), title.replace(/\?$/, ''));
  };

  const lieDown = async () => {
    const ok = await confirm(
      'Lie down?',
      'Drops the car to its lowest position. Make sure nothing and nobody is under or next to the car.',
      'Lie down',
    );
    if (!ok) return;
    const dc = downClient(sus);
    setMessage(dc?.lieDown() ? 'Lie down sent.' : 'Lie down was not sent: the module isn’t ready.');
  };

  const ignitionValue: IgnitionValue | null = settings
    ? settings.ignitionEnabled && settings.ignitionGear >= 1 && settings.ignitionGear <= 5
      ? (settings.ignitionGear as IgnitionValue)
      : settings.ignitionEnabled
        ? null
        : 'off'
    : null;

  const pinValid = /^\d{4}$/.test(pin) && pin !== '0000';

  return (
    <Panel label="DOWN module">
      <PanelHead>
        <H2>DOWN module</H2>
        <Btn small variant="warn" disabled={!ready} onPress={() => void lieDown()}>
          Lie down
        </Btn>
      </PanelHead>

      <Notice kind="warn">
        Untested on a real DOWN module. The settings bits (ignition gear, enabled gears, drop on ignition off) may turn
        out to be inverted, and lie down and PIN changes haven&apos;t been tried on hardware either.
      </Notice>
      {message ? <Notice>{message}</Notice> : null}

      {settings ? (
        <View style={styles.rows}>
          <Row label="Gear on ignition" help="Gear the module applies when the ignition comes on.">
            <Seg
              label="Gear on ignition"
              options={IGNITION_OPTIONS}
              value={ignitionValue}
              disabled={!ready}
              onChange={(v) =>
                void write(
                  'Change gear on ignition?',
                  v === 'off' ? 'Stop applying a gear when the ignition comes on.' : `Apply gear ${v} when the ignition comes on.`,
                  () => downClient(sus)!.setIgnition(v !== 'off', v === 'off' ? settings.ignitionGear : v),
                )
              }
            />
          </Row>

          <Row label="Enabled gears" help="Gears the module's own buttons cycle through.">
            <View style={styles.chips}>
              {settings.gearEnabled.map((on, i) => (
                <Pressable
                  key={i}
                  role="switch"
                  aria-checked={on}
                  aria-label={`Gear ${i + 1} enabled`}
                  disabled={!ready}
                  onPress={() =>
                    void write(
                      on ? `Disable gear ${i + 1}?` : `Enable gear ${i + 1}?`,
                      on ? `Turn gear ${i + 1} off on the module.` : `Turn gear ${i + 1} on on the module.`,
                      () => downClient(sus)!.setGearEnabled(i + 1, !on),
                    )
                  }
                  style={[styles.chip, on && styles.chipOn, !ready && s.disabled]}
                >
                  <T style={[styles.chipText, on && styles.chipTextOn]}>{i + 1}</T>
                </Pressable>
              ))}
            </View>
          </Row>

          <Row label="Drop on ignition off" help="Lower the car when the ignition turns off.">
            <Seg
              label="Drop on ignition off"
              options={ON_OFF}
              value={settings.dropOnIgnitionOff ? 'on' : 'off'}
              disabled={!ready}
              onChange={(v) =>
                void write(
                  'Change drop on ignition off?',
                  v === 'on' ? 'Lower the car when the ignition turns off.' : 'Stop lowering the car when the ignition turns off.',
                  () => downClient(sus)!.setDropOnIgnitionOff(v === 'on'),
                )
              }
            />
          </Row>

          <Muted style={s.small}>Raw settings bytes: {settings.raw.map((b) => b.toString(16).padStart(2, '0')).join(' ')}</Muted>
        </View>
      ) : (
        <Muted>Reading the module settings…</Muted>
      )}

      <View style={styles.pin}>
        <T style={styles.rowLabel}>PIN</T>
        <Muted style={s.small}>
          {d?.pinKnown ? (d.pinSet ? 'A PIN is set on the module.' : 'No PIN is set.') : 'PIN state not read yet.'}
        </Muted>
        <View style={styles.pinRow}>
          <TextInput
            value={pin}
            onChangeText={(t) => setPin(t.replace(/\D/g, '').slice(0, 4))}
            placeholder="4 digits"
            placeholderTextColor={colors.muted}
            keyboardType="number-pad"
            maxLength={4}
            editable={ready}
            style={[s.input, styles.pinInput]}
            aria-label="New PIN"
          />
          <Btn
            small
            disabled={!ready || !pinValid}
            onPress={() =>
              void write('Set PIN?', `Set the module PIN to ${pin}.`, () => {
                const ok = downClient(sus)!.setPin(parseInt(pin, 10));
                if (ok) setPin('');
                return ok;
              })
            }
          >
            Set PIN
          </Btn>
          <Btn
            small
            variant="ghost"
            disabled={!ready || !d?.pinSet}
            onPress={() => void write('Clear PIN?', 'Remove the PIN from the module.', () => downClient(sus)!.setPin(0))}
          >
            Clear PIN
          </Btn>
        </View>
      </View>
    </Panel>
  );
}

function Row({ label, help, children }: { label: string; help: string; children: ReactNode }) {
  return (
    <View style={styles.row}>
      <View style={styles.rowText}>
        <T style={styles.rowLabel}>{label}</T>
        <Muted style={s.small}>{help}</Muted>
      </View>
      {children}
    </View>
  );
}

const styles = StyleSheet.create({
  rows: { gap: 14 },
  row: { flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center', justifyContent: 'space-between', gap: 10 },
  rowText: { flexGrow: 1, flexShrink: 1, flexBasis: 200 },
  rowLabel: { fontWeight: '600' },
  chips: { flexDirection: 'row', gap: 6 },
  chip: {
    width: 38,
    height: 34,
    borderRadius: 8,
    borderWidth: 1,
    borderColor: colors.line,
    alignItems: 'center',
    justifyContent: 'center',
  },
  chipOn: { backgroundColor: colors.accentSoft, borderColor: colors.accent },
  chipText: { color: colors.muted, fontWeight: '600' },
  chipTextOn: { color: colors.text },
  pin: { marginTop: 18, paddingTop: 14, borderTopWidth: 1, borderTopColor: colors.line, gap: 6 },
  pinRow: { flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center', gap: 8, marginTop: 4 },
  pinInput: { width: 110 },
});
