// The whole app: header, then the connect screen or the dashboard.
import { useEffect, useState } from 'react';
import { ScrollView, StyleSheet, View } from 'react-native';
import { useSafeAreaInsets } from 'react-native-safe-area-context';
import { useSuspension } from '../hooks/useSuspension';
import type { Units } from '../lib/format';
import { UNITS_KEY, load, save } from '../lib/storage';
import { colors } from '../theme';
import { ConnectScreen } from './ConnectScreen';
import { Dashboard } from './Dashboard';
import { Header } from './Header';

export function Controller() {
  const sus = useSuspension();
  const insets = useSafeAreaInsets();
  const [units, setUnits] = useState<Units>('psi');
  // Width-dependent layout waits for the first client render, so the static web page and the
  // hydrated one match.
  const [mounted, setMounted] = useState(false);

  useEffect(() => {
    setMounted(true);
    void load(UNITS_KEY).then((u) => {
      if (u === 'psi' || u === 'bar') setUnits(u);
    });
  }, []);

  const changeUnits = (u: Units) => {
    setUnits(u);
    void save(UNITS_KEY, u);
  };

  return (
    <ScrollView
      style={styles.scroll}
      contentContainerStyle={[
        styles.content,
        { paddingTop: 16 + insets.top, paddingBottom: 24 + insets.bottom, paddingLeft: 16 + insets.left, paddingRight: 16 + insets.right },
      ]}
      keyboardShouldPersistTaps="handled"
    >
      <View style={styles.shell}>
        <Header sus={sus} units={units} onUnits={changeUnits} />
        {sus.phase === 'connected' && sus.state ? (
          <Dashboard sus={sus} state={sus.state} units={units} mounted={mounted} />
        ) : (
          <ConnectScreen sus={sus} />
        )}
      </View>
    </ScrollView>
  );
}

const styles = StyleSheet.create({
  scroll: { flex: 1, backgroundColor: colors.bg },
  content: { flexGrow: 1 },
  shell: { width: '100%', maxWidth: 1280, alignSelf: 'center' },
});
