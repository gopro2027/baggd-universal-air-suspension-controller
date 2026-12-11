import { useEffect, useRef } from 'react';
import { Animated, Platform, StyleSheet, View } from 'react-native';
import type { Suspension } from '../hooks/useSuspension';
import type { Units } from '../lib/format';
import { colors } from '../theme';
import { BrandMark } from './icons';
import { Btn, Muted, Seg, T } from './ui';

const UNIT_OPTIONS = [
  { value: 'psi', label: 'psi' },
  { value: 'bar', label: 'bar' },
] as const;

export function Header({ sus, units, onUnits }: { sus: Suspension; units: Units; onUnits: (u: Units) => void }) {
  const connected = sus.phase === 'connected';
  return (
    <View style={styles.topbar}>
      <View style={styles.brand}>
        <BrandMark />
        <View style={{ flexShrink: 1 }}>
          <T role="heading" style={styles.h1}>
            baggd
          </T>
          <Muted style={styles.sub}>Air suspension controller for 3P/3H and DOWN manifolds</Muted>
        </View>
      </View>
      <View style={styles.actions}>
        <Seg label="Pressure units" options={UNIT_OPTIONS} value={units} onChange={onUnits} />
        {connected ? (
          <>
            <StatusPill ok={!!sus.state?.haveControl} name={sus.isSimulator ? `Simulator (${sus.brand === 'down' ? 'DOWN' : '3P'})` : (sus.deviceName ?? 'Manifold')} />
            <Btn variant="ghost" onPress={() => void sus.disconnect()}>
              Disconnect
            </Btn>
          </>
        ) : null}
      </View>
    </View>
  );
}

function StatusPill({ ok, name }: { ok: boolean; name: string }) {
  const pulse = useRef(new Animated.Value(1)).current;
  useEffect(() => {
    if (ok) {
      pulse.setValue(1);
      return;
    }
    const loop = Animated.loop(
      Animated.sequence([
        Animated.timing(pulse, { toValue: 0.3, duration: 1000, useNativeDriver: Platform.OS !== 'web' }),
        Animated.timing(pulse, { toValue: 1, duration: 1000, useNativeDriver: Platform.OS !== 'web' }),
      ]),
    );
    loop.start();
    return () => loop.stop();
  }, [ok, pulse]);

  return (
    <View style={styles.pill} aria-label={`${name}, ${ok ? 'in control' : 'taking control'}`}>
      <Animated.View style={[styles.dot, ok ? styles.dotOk : styles.dotWait, { opacity: pulse }]} />
      <T style={styles.pillText} numberOfLines={1}>
        {name} · {ok ? 'in control' : 'taking control…'}
      </T>
    </View>
  );
}

const styles = StyleSheet.create({
  topbar: {
    flexDirection: 'row',
    flexWrap: 'wrap',
    alignItems: 'center',
    justifyContent: 'space-between',
    gap: 12,
    marginBottom: 16,
  },
  brand: { flexDirection: 'row', alignItems: 'center', gap: 12, flexShrink: 1 },
  h1: { fontSize: 18, lineHeight: 22, fontWeight: '700' },
  sub: { fontSize: 13, lineHeight: 18 },
  actions: { flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center', gap: 10, flexShrink: 1, maxWidth: '100%' },
  pill: {
    flexDirection: 'row',
    alignItems: 'center',
    gap: 8,
    paddingVertical: 6,
    paddingHorizontal: 12,
    borderRadius: 999,
    borderWidth: 1,
    borderColor: colors.line,
    backgroundColor: colors.panel,
    maxWidth: 320,
  },
  pillText: { fontSize: 13, lineHeight: 18, fontWeight: '600', flexShrink: 1 },
  dot: { width: 8, height: 8, borderRadius: 4 },
  dotOk: { backgroundColor: colors.up, shadowColor: colors.up, shadowOpacity: 0.9, shadowRadius: 5 },
  dotWait: { backgroundColor: colors.warn },
});
