// AirPlayground layout (@accord): the connected app as five tabs with a bottom tab bar. Every panel
// from the classic dashboard is still here:
//   Car        ride controls, the car's own presets (gears), tank
//   Dance      dances, limits and the recorder (new, DOWN only)
//   Presets    phone presets (new, DOWN only)
//   Controller game controllers
//   Settings   look, DOWN module settings, status, device, log
// The classic one-page dashboard stays available under Settings → Layout.
import { useState } from 'react';
import type { ReactNode } from 'react';
import { Pressable, ScrollView, StyleSheet, View, useWindowDimensions } from 'react-native';
import { useSafeAreaInsets } from 'react-native-safe-area-context';
import type { ManifoldState } from 'baggd-ble';
import { useAutomation } from '../hooks/useAutomation';
import { useManualControl } from '../hooks/useManualControl';
import type { Suspension } from '../hooks/useSuspension';
import type { Units } from '../lib/format';
import { NARROW, colors } from '../theme';
import { ACCENTS, Card, Foot, Row, RowText, Section, StatusBox, TabBar, useAccent } from './ap';
import type { TabId } from './ap';
import { RidePanel } from './Dashboard';
import { DancePanel } from './DancePanel';
import { DownModulePanel } from './DownModulePanel';
import { GamepadPanel } from './GamepadPanel';
import { LogPanel } from './LogPanel';
import { PhonePresetsPanel } from './PhonePresetsPanel';
import { PresetsPanel } from './PresetsPanel';
import { DevicePanel, StatusPanel, TankPanel } from './SidePanels';
import { Muted, Seg, T } from './ui';

export type Layout = 'tabs' | 'classic';

const LAYOUT_OPTIONS = [
  { value: 'tabs', label: 'Tabs' },
  { value: 'classic', label: 'Classic' },
] as const;

export function TabbedDashboard({
  sus,
  state,
  units,
  mounted,
  header,
  accent,
  onAccent,
  layout,
  onLayout,
}: {
  sus: Suspension;
  state: ManifoldState;
  units: Units;
  mounted: boolean;
  header: ReactNode;
  accent: string;
  onAccent: (hex: string) => void;
  layout: Layout;
  onLayout: (l: Layout) => void;
}) {
  const insets = useSafeAreaInsets();
  const { width } = useWindowDimensions();
  const narrow = (mounted ? width : 0) < NARROW;
  const [tab, setTab] = useState<TabId>('car');
  const manual = useManualControl(sus, state);
  const auto = useAutomation(sus, manual);
  const isDown = sus.brand === 'down';
  const caps = sus.capabilities;

  const running = auto?.dances.running ?? null;
  const applying = auto?.presets.running ?? null;
  const recording = !!auto?.recorder.recording;

  const downOnly = (what: string) => (
    <Card>
      <Row last>
        <RowText
          title={`${what} need a DOWN module`}
          desc={
            isDown
              ? 'Loading…'
              : 'They are built on the DOWN module’s corner moves. 3P/3H support can come later once it has been tested on hardware.'
          }
        />
      </Row>
    </Card>
  );

  let body: ReactNode;
  if (tab === 'car') {
    body = (
      <>
        {running || applying || recording ? (
          <StatusBox
            title={running ? `Dancing: ${running.name}` : applying ? `Applying ${applying.name}` : 'Recording a dance'}
            desc={recording ? `${auto?.recorder.draft.length ?? 0} moves. Finish on the Dance tab.` : 'Touch buttons and controllers are paused.'}
            onStop={() => (recording && !running && !applying ? auto?.recorder.stop() : auto?.stopAll('stopped'))}
          />
        ) : null}
        <RidePanel sus={sus} manual={manual} state={state} units={units} narrow={narrow} />
        <PresetsPanel sus={sus} state={state} units={units} narrow={narrow} />
        <TankPanel state={state} units={units} showOutputs={!!caps?.outputs} />
      </>
    );
  } else if (tab === 'dance') {
    body = isDown && auto ? <DancePanel auto={auto} recordHint={() => setTab('car')} /> : downOnly('Dances');
  } else if (tab === 'presets') {
    body = isDown && auto ? <PhonePresetsPanel auto={auto} /> : downOnly('Phone presets');
  } else if (tab === 'controller') {
    body = <GamepadPanel manual={manual} isDown={isDown} />;
  } else {
    body = (
      <>
        <Appearance accent={accent} onAccent={onAccent} layout={layout} onLayout={onLayout} />
        {isDown ? <DownModulePanel sus={sus} state={state} /> : null}
        <StatusPanel sus={sus} state={state} />
        <DevicePanel sus={sus} state={state} />
        <LogPanel log={sus.log} onClear={sus.clearLog} narrow={narrow} />
      </>
    );
  }

  return (
    <View style={styles.root}>
      <ScrollView
        style={styles.scroll}
        contentContainerStyle={{ paddingTop: 16 + insets.top, paddingBottom: 24, paddingLeft: 16 + insets.left, paddingRight: 16 + insets.right }}
        keyboardShouldPersistTaps="handled"
      >
        <View style={styles.shell}>
          {header}
          <View style={styles.body}>{body}</View>
        </View>
      </ScrollView>
      <TabBar tab={tab} onTab={setTab} bottomInset={insets.bottom} badge={running || applying || recording ? (running || recording ? 'dance' : 'presets') : null} />
    </View>
  );
}

function Appearance({
  accent,
  onAccent,
  layout,
  onLayout,
}: {
  accent: string;
  onAccent: (hex: string) => void;
  layout: Layout;
  onLayout: (l: Layout) => void;
}) {
  const current = useAccent();
  return (
    <Section title="Look">
      <Card>
        <Row>
          <RowText title="Accent colour" desc={ACCENTS.find(([h]) => h === accent)?.[1] ?? 'Custom'} />
        </Row>
        <Row>
          <View style={styles.swatches}>
            {ACCENTS.map(([hex, name]) => (
              <Pressable
                key={hex}
                role="radio"
                aria-checked={hex === accent}
                aria-label={name}
                onPress={() => onAccent(hex)}
                style={[styles.swatch, { backgroundColor: hex }, hex === accent && { borderColor: colors.text }]}
              />
            ))}
          </View>
        </Row>
        <Row last>
          <RowText title="Layout" desc="Tabs, or the classic one-page dashboard." />
          <Seg label="Layout" options={LAYOUT_OPTIONS} value={layout} onChange={onLayout} />
        </Row>
      </Card>
      <Foot>
        The accent colours the tab bar, dances and presets right away
        <T style={{ color: current }}> ●</T>. Other panels keep the red theme.
      </Foot>
      <Muted style={styles.credit}>Dances, phone presets and this layout: AirPlayground by @accord</Muted>
    </Section>
  );
}

const styles = StyleSheet.create({
  root: { flex: 1, backgroundColor: colors.bg },
  scroll: { flex: 1 },
  shell: { width: '100%', maxWidth: 720, alignSelf: 'center' },
  body: { gap: 16 },
  swatches: { flexDirection: 'row', flexWrap: 'wrap', gap: 10 },
  swatch: { width: 30, height: 30, borderRadius: 15, borderWidth: 2, borderColor: 'transparent' },
  credit: { fontSize: 12, lineHeight: 16, marginHorizontal: 4, marginTop: 6 },
});
