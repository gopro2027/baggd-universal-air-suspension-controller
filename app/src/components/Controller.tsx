// The whole app: header, then the connect screen or the dashboard. Once connected, the
// AirPlayground tab layout is the default; the classic dashboard is one switch away.
import { useEffect, useState } from 'react';
import { ScrollView, StyleSheet, View } from 'react-native';
import { useSafeAreaInsets } from 'react-native-safe-area-context';
import { useSuspension } from '../hooks/useSuspension';
import type { Units } from '../lib/format';
import { prefs, prefsReady } from '../lib/prefs';
import { UNITS_KEY, load, save } from '../lib/storage';
import { colors } from '../theme';
import { ConnectScreen } from './ConnectScreen';
import { Dashboard } from './Dashboard';
import { Header } from './Header';
import { AccentContext, DEFAULT_ACCENT } from './ap';
import { TabbedDashboard } from './TabbedDashboard';
import type { Layout } from './TabbedDashboard';
import { Btn } from './ui';

export function Controller() {
  const sus = useSuspension();
  const insets = useSafeAreaInsets();
  const [units, setUnits] = useState<Units>('psi');
  // Width-dependent layout waits for the first client render, so the static web page and the
  // hydrated one match.
  const [mounted, setMounted] = useState(false);
  const [accent, setAccent] = useState(DEFAULT_ACCENT);
  const [layout, setLayout] = useState<Layout>('tabs');

  useEffect(() => {
    setMounted(true);
    void load(UNITS_KEY).then((u) => {
      if (u === 'psi' || u === 'bar') setUnits(u);
    });
    void prefsReady.then(() => {
      setAccent(prefs.get('ap.accent', DEFAULT_ACCENT));
      const l = prefs.get<string>('ap.layout', 'tabs');
      setLayout(l === 'classic' ? 'classic' : 'tabs');
    });
  }, []);

  const changeUnits = (u: Units) => {
    setUnits(u);
    void save(UNITS_KEY, u);
  };

  const changeAccent = (hex: string) => {
    setAccent(hex);
    prefs.set('ap.accent', hex);
  };
  const changeLayout = (l: Layout) => {
    setLayout(l);
    prefs.set('ap.layout', l);
  };

  const header = <Header sus={sus} units={units} onUnits={changeUnits} />;
  const connected = sus.phase === 'connected' && sus.state;

  if (connected && sus.state && layout === 'tabs') {
    return (
      <AccentContext.Provider value={accent}>
        <TabbedDashboard
          sus={sus}
          state={sus.state}
          units={units}
          mounted={mounted}
          header={header}
          accent={accent}
          onAccent={changeAccent}
          layout={layout}
          onLayout={changeLayout}
        />
      </AccentContext.Provider>
    );
  }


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
        {header}
        {connected && sus.state ? (
          <>
            <Dashboard sus={sus} state={sus.state} units={units} mounted={mounted} />
            <Btn variant="ghost" style={styles.layoutBtn} onPress={() => changeLayout('tabs')}>
              Switch to the tab layout (dances and phone presets)
            </Btn>
          </>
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
  layoutBtn: { marginTop: 16, alignSelf: 'center' },
});
