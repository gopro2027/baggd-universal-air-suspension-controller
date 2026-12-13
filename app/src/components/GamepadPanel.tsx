// Game controllers paired with the phone (or connected to the computer, on the web): what is
// connected, whether each is armed and moving anything, and the button layout.
import { Platform, StyleSheet, View } from 'react-native';
import type { ManualControl, PadView } from '../hooks/useManualControl';
import { CORNERS } from '../lib/corners';
import { colors } from '../theme';
import { H2, Muted, Panel, PanelHead, T } from './ui';

const names = (mask: number) => CORNERS.filter((c) => mask & (1 << c.id)).map((c) => c.short).join(' ');

const PAIR_HINT = Platform.select({
  ios: 'Pair a controller in Settings → Bluetooth (hold its pairing button). It shows up here.',
  android: 'Pair a controller in Settings → Connected devices (hold its pairing button). It shows up here.',
  default: 'Connect a controller to this phone or computer and press one of its buttons. It shows up here.',
});

export function GamepadPanel({ manual, isDown }: { manual: ManualControl; isDown: boolean }) {
  const { pads, padSupport } = manual;
  const preset = isDown ? 'gear' : 'preset';
  return (
    <Panel label="Game controller">
      <PanelHead>
        <H2>Game controller</H2>
      </PanelHead>
      {!padSupport.ok ? (
        <Muted style={styles.hint}>{padSupport.reason}</Muted>
      ) : pads.length === 0 ? (
        <Muted style={styles.hint}>{PAIR_HINT}</Muted>
      ) : (
        <View style={styles.pads} role="list">
          {pads.map((p) => (
            <PadRow key={p.id} pad={p} />
          ))}
        </View>
      )}
      <View style={styles.map} role="list" aria-label="Button layout">
        {[
          ['Left stick ↑ / ↓', 'front up / down'],
          ['Left stick ← / →', 'left side up / down'],
          ['Right stick ↑ / ↓', 'rear up / down'],
          ['Right stick → / ←', 'right side up / down'],
          ['B + left stick', 'acts as the right stick'],
          ['L1 + R1', 'arm / disarm'],
          ['R2 + D-pad ↓ ← ↑ →', `${preset} 1–4`],
          ['R2 + Y', `${preset} 5`],
        ].map(([k, v]) => (
          <View key={k} style={styles.mapRow} role="listitem">
            <T style={styles.mapKey}>{k}</T>
            <Muted style={styles.mapVal}>{v}</Muted>
          </View>
        ))}
      </View>
    </Panel>
  );
}

function PadRow({ pad }: { pad: PadView }) {
  const moving = pad.up ? `raising ${names(pad.up)}` : pad.down ? `lowering ${names(pad.down)}` : null;
  const [tag, tagStyle] = pad.waitingForRest
    ? ['let go to start', styles.tagWait]
    : pad.armed
      ? ['armed', styles.tagOn]
      : ['disarmed', styles.tagOff];
  return (
    <View style={styles.pad} role="listitem">
      <View style={styles.padHead}>
        <T style={styles.padName} numberOfLines={1}>
          {pad.name}
        </T>
        <View style={[styles.tag, tagStyle]}>
          <T style={styles.tagText}>{tag}</T>
        </View>
      </View>
      {moving ? <T style={[styles.moving, { color: pad.up ? colors.up : colors.down }]}>{moving}</T> : null}
    </View>
  );
}

const styles = StyleSheet.create({
  hint: { fontSize: 14, lineHeight: 20, marginBottom: 12 },
  pads: { gap: 8, marginBottom: 12 },
  pad: {
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel2,
    borderRadius: 10,
    paddingVertical: 8,
    paddingHorizontal: 12,
    gap: 2,
  },
  padHead: { flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between', gap: 8 },
  padName: { flexShrink: 1, fontWeight: '600' },
  tag: { borderRadius: 999, borderWidth: 1, paddingVertical: 2, paddingHorizontal: 8 },
  tagOn: { borderColor: colors.accentBorder, backgroundColor: colors.accentSoft },
  tagOff: { borderColor: colors.line },
  tagWait: { borderColor: colors.warnBorder, backgroundColor: colors.warnSoft },
  tagText: { fontSize: 12, lineHeight: 16 },
  moving: { fontSize: 13, lineHeight: 18 },
  map: { gap: 4 },
  mapRow: { flexDirection: 'row', gap: 12 },
  mapKey: { width: 150, fontSize: 14, lineHeight: 20 },
  mapVal: { flex: 1, fontSize: 14, lineHeight: 20 },
});
