import { useState } from 'react';
import { Pressable, ScrollView, StyleSheet, TextInput, View } from 'react-native';
import type { LogEntry } from '../hooks/useSuspension';
import { clockTime } from '../lib/format';
import { colors, mono } from '../theme';
import { Btn, H2, Muted, Panel, T, s } from './ui';

export function LogPanel({ log, onClear, narrow }: { log: LogEntry[]; onClear: () => void; narrow: boolean }) {
  const [open, setOpen] = useState(false);
  const [filter, setFilter] = useState('');
  const f = filter.toLowerCase();
  const shown = open
    ? log
        .filter((e) => !f || (e.label ?? e.text ?? '').toLowerCase().includes(f))
        .slice(-80)
        .reverse()
    : [];

  return (
    <Panel label="Frame log">
      <Pressable role="button" aria-expanded={open} onPress={() => setOpen((o) => !o)} style={styles.summary}>
        <H2>{`${open ? '▾' : '▸'} Frame log`}</H2>
        <Muted style={s.small}>last {log.length} frames</Muted>
      </Pressable>
      {open ? (
        <>
          <View style={styles.tools}>
            <TextInput
              placeholder="Filter, e.g. SPRING or REPLY"
              placeholderTextColor={colors.muted}
              value={filter}
              onChangeText={setFilter}
              autoCapitalize="none"
              autoCorrect={false}
              style={[s.input, { flex: 1 }]}
              aria-label="Filter frames"
            />
            <Btn small variant="ghost" onPress={onClear}>
              Clear
            </Btn>
          </View>
          <ScrollView style={styles.list} nestedScrollEnabled>
            {shown.map((e) => (
              <View key={e.id} style={styles.row}>
                <T style={[styles.cell, styles.time]}>{clockTime(e.t)}</T>
                {e.dir === 'info' ? (
                  <T style={[styles.cell, styles.info]}>{e.text}</T>
                ) : (
                  <>
                    <T style={[styles.cell, styles.label, narrow && styles.labelNarrow, e.dir === 'tx' && styles.tx]} numberOfLines={1}>
                      {e.dir === 'tx' ? '→ ' : '← '}
                      {e.label}
                    </T>
                    <T style={[styles.cell, styles.hex]}>{e.hex}</T>
                  </>
                )}
              </View>
            ))}
          </ScrollView>
        </>
      ) : null}
    </Panel>
  );
}

const styles = StyleSheet.create({
  summary: { flexDirection: 'row', alignItems: 'baseline', gap: 12 },
  tools: { flexDirection: 'row', gap: 8, marginVertical: 12 },
  list: { maxHeight: 320 },
  row: {
    flexDirection: 'row',
    gap: 8,
    paddingVertical: 3,
    borderBottomWidth: 1,
    borderBottomColor: colors.logLine,
  },
  cell: { fontFamily: mono, fontSize: 12, lineHeight: 16 },
  time: { width: 64, color: colors.muted },
  label: { width: 170, color: colors.accent },
  labelNarrow: { width: 120 },
  tx: { color: colors.up },
  hex: { flex: 1, minWidth: 0 },
  info: { flex: 1, color: colors.warn },
});
