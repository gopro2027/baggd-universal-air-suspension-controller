// Small building blocks shared by every panel. Colours and sizes follow the old web controller.
import type { ReactNode } from 'react';
import { Pressable, StyleSheet, Text, View } from 'react-native';
import type { StyleProp, TextProps, TextStyle, ViewStyle } from 'react-native';
import { colors, mono, radius } from '../theme';

export function T({ style, ...rest }: TextProps) {
  return <Text {...rest} style={[s.text, style]} />;
}

export function Muted({ style, ...rest }: TextProps) {
  return <T {...rest} style={[s.muted, style]} />;
}

export function Mono({ style, ...rest }: TextProps) {
  return <T {...rest} style={[s.mono, style]} />;
}

/** Section title: small caps, muted. */
export function H2({ children, style }: { children: ReactNode; style?: StyleProp<TextStyle> }) {
  return (
    <T role="heading" aria-level={2} style={[s.h2, style]}>
      {children}
    </T>
  );
}

export function Panel({ children, style, label }: { children: ReactNode; style?: StyleProp<ViewStyle>; label?: string }) {
  return (
    <View style={[s.panel, style]} aria-label={label} role={label ? 'region' : undefined}>
      {children}
    </View>
  );
}

export function PanelHead({ children }: { children: ReactNode }) {
  return <View style={s.panelHead}>{children}</View>;
}

type BtnVariant = 'default' | 'primary' | 'ghost' | 'warn';

export function Btn({
  children,
  onPress,
  disabled,
  variant = 'default',
  small,
  style,
  label,
}: {
  children: ReactNode;
  onPress: () => void;
  disabled?: boolean;
  variant?: BtnVariant;
  small?: boolean;
  style?: StyleProp<ViewStyle>;
  label?: string;
}) {
  return (
    <Pressable
      role="button"
      aria-label={label}
      aria-disabled={disabled}
      disabled={disabled}
      onPress={onPress}
      style={({ pressed }) => [
        s.btn,
        small && s.btnSmall,
        variant === 'primary' && s.btnPrimary,
        variant === 'ghost' && s.btnGhost,
        variant === 'warn' && s.btnWarn,
        pressed && !disabled && s.btnPressed,
        disabled && s.disabled,
        style,
      ]}
    >
      {typeof children === 'string' ? (
        <T
          style={[
            s.btnText,
            small && s.btnTextSmall,
            variant === 'primary' && { color: colors.accentInk },
            variant === 'warn' && { color: colors.warn },
          ]}
        >
          {children}
        </T>
      ) : (
        children
      )}
    </Pressable>
  );
}

export function Notice({ children, kind }: { children: ReactNode; kind?: 'warn' | 'error' }) {
  return (
    <View style={[s.notice, kind === 'warn' && s.noticeWarn, kind === 'error' && s.noticeError]} role={kind === 'error' ? 'alert' : undefined}>
      {typeof children === 'string' ? <T style={s.noticeText}>{children}</T> : children}
    </View>
  );
}

/** Segmented control: one option selected. */
export function Seg<V extends string | number>({
  options,
  value,
  onChange,
  disabled,
  label,
}: {
  options: ReadonlyArray<{ value: V; label: string }>;
  value: V | null;
  onChange: (v: V) => void;
  disabled?: boolean;
  label: string;
}) {
  return (
    <View style={[s.seg, disabled && s.disabled]} role="radiogroup" aria-label={label}>
      {options.map((o, i) => {
        const on = o.value === value;
        return (
          <Pressable
            key={String(o.value)}
            role="radio"
            aria-checked={on}
            disabled={disabled}
            onPress={() => !on && onChange(o.value)}
            style={[s.segItem, i > 0 && s.segDivider, on && s.segOn]}
          >
            <T style={[s.segText, on && s.segTextOn]}>{o.label}</T>
          </Pressable>
        );
      })}
    </View>
  );
}

/** Two-column key/value list. */
export function KV({ rows }: { rows: Array<[string, ReactNode]> }) {
  return (
    <View style={s.kv}>
      {rows.map(([k, v]) => (
        <View key={k} style={s.kvRow}>
          <Muted style={s.kvKey}>{k}</Muted>
          {typeof v === 'string' || typeof v === 'number' ? <T style={s.kvVal}>{v}</T> : <View style={s.kvValBox}>{v}</View>}
        </View>
      ))}
    </View>
  );
}

export function Meter({ value, max }: { value: number; max: number }) {
  const pct = Math.min(100, Math.max(0, (value / max) * 100));
  return (
    <View style={s.meter} role="meter" aria-valuemin={0} aria-valuemax={max} aria-valuenow={value}>
      <View style={[s.meterFill, { width: `${pct}%` }]} />
    </View>
  );
}

export const s = StyleSheet.create({
  text: { color: colors.text, fontSize: 15, lineHeight: 21 },
  muted: { color: colors.muted },
  mono: { fontFamily: mono, fontSize: 13 },
  small: { fontSize: 12, lineHeight: 16 },
  h2: {
    fontSize: 13,
    lineHeight: 18,
    fontWeight: '700',
    textTransform: 'uppercase',
    letterSpacing: 1,
    color: colors.muted,
  },
  panel: {
    backgroundColor: colors.panel,
    borderColor: colors.line,
    borderWidth: 1,
    borderRadius: radius,
    padding: 16,
  },
  panelHead: {
    flexDirection: 'row',
    alignItems: 'center',
    justifyContent: 'space-between',
    marginBottom: 12,
    gap: 8,
  },
  btn: {
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel2,
    paddingVertical: 10,
    paddingHorizontal: 16,
    borderRadius: 10,
    alignItems: 'center',
    justifyContent: 'center',
  },
  btnSmall: { paddingVertical: 6, paddingHorizontal: 10 },
  btnPrimary: { backgroundColor: colors.accent, borderColor: colors.accent },
  btnGhost: { backgroundColor: 'transparent' },
  btnWarn: { backgroundColor: 'rgba(245, 196, 81, 0.15)', borderColor: colors.warn },
  btnPressed: { transform: [{ translateY: 1 }], opacity: 0.85 },
  btnText: { fontWeight: '600' },
  btnTextSmall: { fontSize: 13, lineHeight: 18 },
  disabled: { opacity: 0.45 },
  notice: {
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel2,
    borderRadius: 10,
    paddingVertical: 10,
    paddingHorizontal: 12,
    marginVertical: 12,
  },
  noticeWarn: { borderColor: colors.warnBorder, backgroundColor: colors.warnSoft },
  noticeError: { borderColor: colors.errorBorder, backgroundColor: colors.errorSoft },
  noticeText: { fontSize: 14, lineHeight: 20 },
  seg: {
    flexDirection: 'row',
    borderWidth: 1,
    borderColor: colors.line,
    borderRadius: 10,
    overflow: 'hidden',
    alignSelf: 'flex-start',
  },
  segItem: { paddingVertical: 7, paddingHorizontal: 12 },
  segDivider: { borderLeftWidth: 1, borderLeftColor: colors.line },
  segOn: { backgroundColor: colors.panel2 },
  segText: { color: colors.muted, fontWeight: '600' },
  segTextOn: { color: colors.text },
  kv: { gap: 6 },
  kvRow: { flexDirection: 'row', justifyContent: 'space-between', alignItems: 'flex-start', gap: 12 },
  kvKey: { fontSize: 14 },
  kvVal: { fontSize: 14, textAlign: 'right', flexShrink: 1, fontVariant: ['tabular-nums'] },
  kvValBox: { flexShrink: 1, alignItems: 'flex-end' },
  meter: { height: 8, borderRadius: 4, backgroundColor: colors.well, overflow: 'hidden', marginBottom: 12 },
  meterFill: { height: '100%', backgroundColor: colors.accent },
  big: { fontSize: 40, lineHeight: 44, fontWeight: '700', fontVariant: ['tabular-nums'] },
  unit: { color: colors.muted, fontWeight: '600' },
  input: {
    fontFamily: mono,
    fontSize: 15,
    color: colors.text,
    backgroundColor: colors.bg,
    borderWidth: 1,
    borderColor: colors.line,
    borderRadius: 8,
    paddingVertical: 8,
    paddingHorizontal: 10,
  },
});
