// Building blocks for the AirPlayground-style screens (@accord): grouped cards with rows, play
// buttons, the accent colour and the bottom tab bar.
import { createContext, useContext } from 'react';
import type { ReactNode } from 'react';
import { Pressable, StyleSheet, Switch, TextInput, View } from 'react-native';
import type { StyleProp, ViewStyle } from 'react-native';
import Svg, { Circle, Path, Rect } from 'react-native-svg';
import { colors } from '../theme';
import { Muted, T, s } from './ui';

// ------------------------------------------------------------------------------------------------
// Accent colour

export const ACCENTS: ReadonlyArray<[string, string]> = [
  ['#ff453a', 'Red'], ['#ffc400', 'Gold'], ['#ffd60a', 'Yellow'], ['#ff9f0a', 'Orange'], ['#ff5c9e', 'Pink'],
  ['#bf5af2', 'Purple'], ['#0a84ff', 'Blue'], ['#30d5c8', 'Teal'], ['#32d74b', 'Green'], ['#f2f2f7', 'White'],
];
export const DEFAULT_ACCENT = ACCENTS[0][0];

/** Text colour that reads on top of the accent. */
export function inkOn(hex: string) {
  const v = parseInt(hex.slice(1), 16);
  const lum = (0.299 * ((v >> 16) & 255) + 0.587 * ((v >> 8) & 255) + 0.114 * (v & 255)) / 255;
  return lum > 0.6 ? '#111111' : '#ffffff';
}

export const AccentContext = createContext<string>(DEFAULT_ACCENT);
export const useAccent = () => useContext(AccentContext);

// ------------------------------------------------------------------------------------------------
// Layout

export function Section({ title, right, children }: { title?: string; right?: ReactNode; children: ReactNode }) {
  return (
    <View style={st.section}>
      {title ? (
        <View style={st.sectionHead}>
          <T role="heading" aria-level={2} style={st.sectionTitle}>
            {title}
          </T>
          {right}
        </View>
      ) : null}
      {children}
    </View>
  );
}

export function Card({ children, style }: { children: ReactNode; style?: StyleProp<ViewStyle> }) {
  return <View style={[st.card, style]}>{children}</View>;
}

export function Row({ children, last, style }: { children: ReactNode; last?: boolean; style?: StyleProp<ViewStyle> }) {
  return <View style={[st.row, !last && st.rowLine, style]}>{children}</View>;
}

export function RowText({ title, desc, lines }: { title: string; desc?: string; lines?: number }) {
  return (
    <View style={st.grow}>
      <T style={st.title}>{title}</T>
      {desc ? (
        <Muted style={st.desc} numberOfLines={lines}>
          {desc}
        </Muted>
      ) : null}
    </View>
  );
}

export function Foot({ children, tone }: { children: ReactNode; tone?: 'warn' | 'ok' }) {
  return (
    <Muted style={[st.foot, tone === 'warn' && { color: colors.down }, tone === 'ok' && { color: colors.up }]}>{children}</Muted>
  );
}

export function Toggle({ value, onChange, label }: { value: boolean; onChange: (v: boolean) => void; label: string }) {
  const accent = useAccent();
  return (
    <Switch
      accessibilityLabel={label}
      value={value}
      onValueChange={onChange}
      trackColor={{ false: colors.wheel, true: accent }}
      thumbColor="#ffffff"
    />
  );
}

export function NumberField({
  value,
  onChange,
  placeholder,
  label,
  width = 96,
}: {
  value: string;
  onChange: (v: string) => void;
  placeholder?: string;
  label: string;
  width?: number;
}) {
  return (
    <TextInput
      accessibilityLabel={label}
      value={value}
      onChangeText={(t) => onChange(t.replace(/[^0-9.]/g, ''))}
      placeholder={placeholder}
      placeholderTextColor={colors.muted}
      keyboardType="numeric"
      inputMode="numeric"
      style={[s.input, st.number, { width }]}
    />
  );
}

export function TextField({ value, onChange, placeholder, label }: { value: string; onChange: (v: string) => void; placeholder?: string; label: string }) {
  return (
    <TextInput
      accessibilityLabel={label}
      value={value}
      onChangeText={onChange}
      placeholder={placeholder}
      placeholderTextColor={colors.muted}
      style={[s.input, st.text]}
    />
  );
}

/** − value + */
export function Stepper({ text, onMinus, onPlus, label }: { text: string; onMinus: () => void; onPlus: () => void; label: string }) {
  return (
    <View style={st.stepper} aria-label={label}>
      <SmallBtn label={`Less ${label}`} onPress={onMinus}>
        −
      </SmallBtn>
      <T style={st.stepperText}>{text}</T>
      <SmallBtn label={`More ${label}`} onPress={onPlus}>
        +
      </SmallBtn>
    </View>
  );
}

export function SmallBtn({
  children,
  onPress,
  label,
  disabled,
  tone,
}: {
  children: ReactNode;
  onPress: () => void;
  label: string;
  disabled?: boolean;
  tone?: 'danger' | 'primary';
}) {
  const accent = useAccent();
  const bg = tone === 'primary' ? accent : tone === 'danger' ? 'rgba(255, 69, 58, 0.16)' : colors.panel2;
  const fg = tone === 'primary' ? inkOn(accent) : tone === 'danger' ? '#ff453a' : colors.text;
  return (
    <Pressable
      role="button"
      aria-label={label}
      disabled={disabled}
      onPress={onPress}
      style={({ pressed }) => [st.smallBtn, { backgroundColor: bg }, pressed && { opacity: 0.8 }, disabled && s.disabled]}
    >
      {typeof children === 'string' ? <T style={[st.smallBtnText, { color: fg }]}>{children}</T> : children}
    </Pressable>
  );
}

/** Round play / stop button for a dance or preset row. */
export function PlayButton({ running, disabled, onPress, label }: { running: boolean; disabled?: boolean; onPress: () => void; label: string }) {
  const accent = useAccent();
  const bg = running ? '#ff453a' : accent;
  const ink = running ? '#ffffff' : inkOn(accent);
  return (
    <Pressable
      role="button"
      aria-label={label}
      disabled={disabled}
      onPress={onPress}
      style={({ pressed }) => [st.play, { backgroundColor: bg }, pressed && { opacity: 0.8 }, disabled && st.playOff]}
    >
      <Svg width={14} height={14} viewBox="0 0 14 14">
        {running ? <Rect x={2} y={2} width={10} height={10} rx={2} fill={ink} /> : <Path d="M3 1.5 L12.5 7 L3 12.5 Z" fill={ink} />}
      </Svg>
    </Pressable>
  );
}

/** "Running" box with a pulsing dot and a Stop button. */
export function StatusBox({ title, desc, onStop }: { title: string; desc?: string; onStop: () => void }) {
  const accent = useAccent();
  return (
    <Card style={[st.statusBox, { borderColor: accent }]}>
      <Row last>
        <View style={[st.led, { backgroundColor: accent }]} />
        <RowText title={title} desc={desc} />
        <SmallBtn tone="danger" label="Stop" onPress={onStop}>
          Stop
        </SmallBtn>
      </Row>
    </Card>
  );
}

// ------------------------------------------------------------------------------------------------
// Tab bar

export type TabId = 'car' | 'dance' | 'presets' | 'controller' | 'settings';

export const TABS: ReadonlyArray<{ id: TabId; label: string }> = [
  { id: 'car', label: 'Car' },
  { id: 'dance', label: 'Dance' },
  { id: 'presets', label: 'Presets' },
  { id: 'controller', label: 'Controller' },
  { id: 'settings', label: 'Settings' },
];

function TabIcon({ id, color }: { id: TabId; color: string }) {
  const p = { stroke: color, strokeWidth: 1.8, fill: 'none', strokeLinecap: 'round' as const, strokeLinejoin: 'round' as const };
  return (
    <Svg width={23} height={23} viewBox="0 0 24 24">
      {id === 'car' ? (
        <>
          <Path d="M4 15 L5.5 9.5 C5.8 8.6 6.6 8 7.6 8 H16.4 C17.4 8 18.2 8.6 18.5 9.5 L20 15" {...p} />
          <Rect x={3} y={15} width={18} height={4} rx={1.5} {...p} />
          <Circle cx={7.5} cy={19.5} r={1.5} {...p} />
          <Circle cx={16.5} cy={19.5} r={1.5} {...p} />
        </>
      ) : id === 'dance' ? (
        <>
          <Path d="M9 18 V6 L19 4 V16" {...p} />
          <Circle cx={6.5} cy={18} r={2.5} {...p} />
          <Circle cx={16.5} cy={16} r={2.5} {...p} />
        </>
      ) : id === 'presets' ? (
        <>
          <Path d="M4 7 H20 M4 12 H20 M4 17 H20" {...p} />
          <Circle cx={9} cy={7} r={2} {...p} fill={colors.bg} />
          <Circle cx={15} cy={12} r={2} {...p} fill={colors.bg} />
          <Circle cx={7} cy={17} r={2} {...p} fill={colors.bg} />
        </>
      ) : id === 'controller' ? (
        <>
          <Path d="M7 8 H17 C19.8 8 21 13 21 16 C21 18 19.5 19 18 17.5 L16 15.5 H8 L6 17.5 C4.5 19 3 18 3 16 C3 13 4.2 8 7 8 Z" {...p} />
          <Path d="M7.5 11 V14 M6 12.5 H9" {...p} />
          <Circle cx={16.5} cy={12.5} r={0.6} {...p} />
        </>
      ) : (
        <>
          <Circle cx={12} cy={12} r={3} {...p} />
          <Path
            d="M12 2.5 V5 M12 19 V21.5 M2.5 12 H5 M19 12 H21.5 M5.3 5.3 L7.1 7.1 M16.9 16.9 L18.7 18.7 M5.3 18.7 L7.1 16.9 M16.9 7.1 L18.7 5.3"
            {...p}
          />
        </>
      )}
    </Svg>
  );
}

export function TabBar({ tab, onTab, bottomInset, badge }: { tab: TabId; onTab: (t: TabId) => void; bottomInset: number; badge?: TabId | null }) {
  const accent = useAccent();
  return (
    <View style={[st.tabbar, { paddingBottom: bottomInset }]} role="tablist">
      {TABS.map((t) => {
        const on = t.id === tab;
        const color = on ? accent : '#5f5f68';
        return (
          <Pressable key={t.id} role="tab" aria-selected={on} aria-label={t.label} onPress={() => onTab(t.id)} style={st.tab}>
            <View>
              <TabIcon id={t.id} color={color} />
              {badge === t.id ? <View style={[st.badge, { backgroundColor: accent }]} /> : null}
            </View>
            <T style={[st.tabText, { color }]}>{t.label}</T>
          </Pressable>
        );
      })}
    </View>
  );
}

const st = StyleSheet.create({
  section: { gap: 7 },
  sectionHead: { flexDirection: 'row', justifyContent: 'space-between', alignItems: 'center', marginHorizontal: 4 },
  sectionTitle: { fontSize: 12, lineHeight: 16, fontWeight: '600', letterSpacing: 0.4, textTransform: 'uppercase', color: colors.muted },
  card: { backgroundColor: colors.panel, borderRadius: 16, overflow: 'hidden' },
  row: { flexDirection: 'row', alignItems: 'center', gap: 10, minHeight: 48, paddingVertical: 10, paddingHorizontal: 14 },
  rowLine: { borderBottomWidth: 1, borderBottomColor: 'rgba(255, 255, 255, 0.08)' },
  grow: { flex: 1, minWidth: 0 },
  title: { fontWeight: '600' },
  desc: { fontSize: 12.5, lineHeight: 17, marginTop: 2 },
  foot: { fontSize: 12.5, lineHeight: 17, marginHorizontal: 4 },
  number: { textAlign: 'right' },
  text: { flex: 1 },
  stepper: { flexDirection: 'row', alignItems: 'center', gap: 8 },
  stepperText: { minWidth: 44, textAlign: 'center', fontWeight: '700', fontVariant: ['tabular-nums'] },
  smallBtn: { minWidth: 36, height: 32, paddingHorizontal: 12, borderRadius: 10, alignItems: 'center', justifyContent: 'center' },
  smallBtnText: { fontWeight: '600', fontSize: 14, lineHeight: 18 },
  play: { width: 36, height: 36, borderRadius: 18, alignItems: 'center', justifyContent: 'center' },
  playOff: { opacity: 0.35 },
  statusBox: { borderWidth: 1 },
  led: { width: 9, height: 9, borderRadius: 5 },
  tabbar: {
    flexDirection: 'row',
    borderTopWidth: 1,
    borderTopColor: 'rgba(255, 255, 255, 0.08)',
    backgroundColor: '#0f0f12',
  },
  tab: { flex: 1, height: 58, alignItems: 'center', justifyContent: 'center', gap: 3 },
  tabText: { fontSize: 10.5, lineHeight: 13, fontWeight: '600' },
  badge: { position: 'absolute', top: -1, right: -3, width: 8, height: 8, borderRadius: 4 },
});
