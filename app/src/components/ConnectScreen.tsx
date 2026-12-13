import { Linking, Platform, Pressable, StyleSheet, TextInput, View, useWindowDimensions } from 'react-native';
import { BRAND_NAMES } from 'baggd-ble';
import type { FoundManifold } from 'baggd-ble';
import type { Suspension } from '../hooks/useSuspension';
import { colors, radius } from '../theme';
import { Btn, Muted, Notice, T, s } from './ui';

export function ConnectScreen({ sus }: { sus: Suspension }) {
  const { height } = useWindowDimensions();
  const busy = sus.phase === 'connecting';
  const unsupported = sus.support !== null && !sus.support.ok;
  const native = sus.picker === 'scan';

  return (
    <View style={[styles.wrap, { minHeight: Math.max(0, height * 0.7) }]}>
      <View style={styles.card}>
        <T role="heading" style={styles.title}>
          Connect to your manifold
        </T>
        <Muted>
          Turn the ignition on so the manifold is powered, and close the manufacturer&apos;s app on your phone (the
          manifold only talks to one controller at a time).{' '}
          {native
            ? 'Then scan and pick it from the list.'
            : 'Then pick the device from the browser’s Bluetooth chooser.'}
        </Muted>

        {sus.support && !sus.support.ok ? (
          <Notice kind="warn">
            <T style={s.noticeText}>{sus.support.message}</T>
            {native ? (
              <Btn small variant="ghost" style={styles.retry} onPress={() => void sus.refreshSupport()}>
                Check again
              </Btn>
            ) : (
              <IosBrowserNote />
            )}
          </Notice>
        ) : null}

        {sus.error ? <Notice kind="error">{sus.error}</Notice> : null}

        <View style={styles.actions}>
          {native ? (
            <>
              <Btn
                variant="primary"
                disabled={busy || unsupported}
                onPress={() => (sus.scanning ? sus.stopScan() : void sus.startScan())}
              >
                {busy ? 'Connecting…' : sus.scanning ? 'Stop scanning' : 'Scan for manifolds'}
              </Btn>
              {sus.lastDevice && !busy ? (
                <Btn disabled={unsupported} onPress={() => void sus.connectDevice(sus.lastDevice!)}>
                  {`Reconnect to ${sus.lastDevice.name}`}
                </Btn>
              ) : null}
            </>
          ) : (
            <Btn variant="primary" disabled={busy || unsupported} onPress={() => void sus.connectChooser()}>
              {busy ? 'Connecting…' : 'Connect via Bluetooth'}
            </Btn>
          )}
        </View>

        {native && (sus.scanning || sus.found.length > 0) ? (
          <DeviceList found={sus.found} scanning={sus.scanning} disabled={busy} onPick={(d) => void sus.connectDevice(d)} />
        ) : null}

        <View style={styles.simRow}>
          <Muted style={styles.simLabel}>No manifold handy? Try the simulator:</Muted>
          <View style={styles.simButtons}>
            <Btn small disabled={busy} onPress={() => void sus.connectSimulator('3p')}>
              3P / 3H
            </Btn>
            <Btn small disabled={busy} onPress={() => void sus.connectSimulator('down')}>
              DOWN / Airtekk / Maxload / LabAir / ONAIR
            </Btn>
          </View>
        </View>

        <View style={styles.field}>
          <T style={styles.fieldLabel}>Client ID (3P / 3H)</T>
          <TextInput
            value={sus.clientId}
            maxLength={8}
            autoCapitalize="none"
            autoCorrect={false}
            spellCheck={false}
            editable={!busy}
            onChangeText={sus.setClientId}
            style={s.input}
            aria-label="Client ID"
          />
          <Muted style={s.small}>
            8 characters that identify this phone to the manifold. Any letters or digits work; keep it the same
            between sessions.
          </Muted>
        </View>

        <View style={styles.footer}>
          <Muted style={s.small}>
            Works with Air Lift Performance 3P / 3H manifolds and manifolds built on the DOWN BLE module. The DOWN
            module is resold under several brands that share one protocol: Airtekk, Maxload AIRRIDE (AirP1), and The
            Lab Built Air (LabAir). baggd is unofficial and not affiliated with or endorsed by Air Lift Company,
            Airtekk, Maxload, The Lab Built Air or the module&apos;s maker; their names are used only to say what
            baggd works with.
          </Muted>
          <Muted style={s.small}>
            Tested so far: on a bench 3P manifold, the baggd firmware connects, is accepted in pairing mode and drives
            the valves. This app hasn&apos;t been run against a manifold yet, and DOWN support has only been tried with
            the simulator. Keep the vehicle parked and stay near it when testing.
          </Muted>
        </View>
      </View>
    </View>
  );
}

/** Web only: Safari on iOS has no Web Bluetooth, but a few third-party iOS browsers do. */
function IosBrowserNote() {
  const link = (label: string, url: string) => (
    <T role="link" style={styles.iosLink} onPress={() => void Linking.openURL(url)}>
      {label}
    </T>
  );
  return (
    <View style={styles.iosNote}>
      <T style={styles.iosTitle}>On iPhone or iPad?</T>
      <Muted style={s.small}>
        Install the{' '}
        {link('Bluefy', 'https://apps.apple.com/app/bluefy-web-ble-browser/id1492822055')} browser, which supports
        Web Bluetooth, then open this page inside it to connect to your manifold.
      </Muted>
    </View>
  );
}

function DeviceList({
  found,
  scanning,
  disabled,
  onPick,
}: {
  found: FoundManifold[];
  scanning: boolean;
  disabled: boolean;
  onPick: (d: FoundManifold) => void;
}) {
  const sorted = found.slice().sort((a, b) => (b.rssi ?? -999) - (a.rssi ?? -999));
  return (
    <View style={styles.list} role="list" aria-label="Manifolds found">
      {sorted.map((d) => (
        <Pressable
          key={d.id}
          role="button"
          disabled={disabled}
          aria-label={`Connect to ${d.name}`}
          onPress={() => onPick(d)}
          style={({ pressed }) => [styles.device, pressed && { borderColor: colors.accent }]}
        >
          <View style={{ flex: 1 }}>
            <T style={styles.deviceName} numberOfLines={1}>
              {d.name}
            </T>
            <Muted style={s.small}>{BRAND_NAMES[d.brand]}</Muted>
          </View>
          <Muted style={s.small}>{d.rssi === null ? '' : `${d.rssi} dBm`}</Muted>
        </Pressable>
      ))}
      <Muted style={[s.small, { paddingTop: 4 }]}>
        {scanning
          ? found.length
            ? 'Still scanning…'
            : 'Scanning… make sure the manifold is powered.'
          : found.length
            ? 'Scan finished. Tap a manifold to connect.'
            : 'Nothing found. Check the manifold is powered and not connected to another phone.'}
      </Muted>
    </View>
  );
}

const styles = StyleSheet.create({
  wrap: { alignItems: 'center', justifyContent: 'center' },
  card: {
    width: '100%',
    maxWidth: 560,
    backgroundColor: colors.panel,
    borderColor: colors.line,
    borderWidth: 1,
    borderRadius: radius,
    padding: Platform.OS === 'web' ? 28 : 20,
  },
  title: { fontSize: 22, lineHeight: 28, fontWeight: '700', marginBottom: 8 },
  actions: { flexDirection: 'row', flexWrap: 'wrap', gap: 10, marginTop: 20 },
  retry: { alignSelf: 'flex-start', marginTop: 8 },
  iosNote: {
    marginTop: 10,
    padding: 12,
    gap: 4,
    borderRadius: 10,
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel2,
  },
  iosTitle: { fontSize: 13, fontWeight: '600' },
  iosLink: { color: colors.accent, fontWeight: '600', fontSize: 12, lineHeight: 16 },
  simRow: { marginTop: 16, marginBottom: 20, gap: 8 },
  simLabel: { fontSize: 14 },
  simButtons: { flexDirection: 'row', gap: 10 },
  field: { gap: 6 },
  fieldLabel: { fontSize: 13, fontWeight: '600' },
  footer: { marginTop: 24, gap: 8, borderTopWidth: 1, borderTopColor: colors.line, paddingTop: 16 },
  list: { marginTop: 14, gap: 8 },
  device: {
    flexDirection: 'row',
    alignItems: 'center',
    gap: 12,
    padding: 12,
    borderRadius: 10,
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel2,
  },
  deviceName: { fontWeight: '600' },
});
