// Dance tab, from the AirPlayground app (@accord): safety limits, built-in dances, repeat, the
// recorder and recorded dances, for DOWN and 3P/3H; the runners live in lib/automation.ts.
import { useState } from 'react';
import { Pressable, StyleSheet, View } from 'react-native';
import { DANCES, Recorder, danceDetail } from '../lib/automation';
import type { Automation, Dance, LimitValues } from '../lib/automation';
import { confirm } from '../lib/confirm';
import { colors } from '../theme';
import { Card, Foot, NumberField, PlayButton, Row, RowText, Section, SmallBtn, StatusBox, Stepper, TextField, Toggle } from './ap';
import { Muted, T } from './ui';

type NumKey = 'maxCorner' | 'minTank' | 'frontMin' | 'rearMin' | 'flipHigh' | 'flipLow';

export function DancePanel({ auto, recordHint }: { auto: Automation; recordHint: () => void }) {
  const L = auto.limits;
  const d = auto.dances;
  const rec = auto.recorder;
  const [expanded, setExpanded] = useState<Set<string>>(new Set());
  const [name, setName] = useState('');
  const [aboutOpen, setAboutOpen] = useState(false);

  const setLimit = <K extends keyof LimitValues>(k: K, v: LimitValues[K]) => {
    L.set(k, v);
    auto.changed();
  };
  const numRow = (label: string, key: NumKey, placeholder: string, last = false) => (
    <Row last={last}>
      <T style={styles.grow}>{label}</T>
      <NumberField label={label} value={String(L.v[key])} onChange={(v) => setLimit(key, v)} placeholder={placeholder} />
    </Row>
  );

  const toggleExpand = (id: string) =>
    setExpanded((cur) => {
      const next = new Set(cur);
      if (next.has(id)) next.delete(id);
      else next.add(id);
      return next;
    });

  const danceRow = (x: Dance, deletable: boolean, last: boolean) => {
    const running = d.running?.id === x.id;
    const open = expanded.has(x.id);
    return (
      <Row key={x.id} last={last}>
        <PlayButton
          running={running}
          disabled={!running && !auto.canStart}
          label={`${running ? 'Stop' : 'Start'} ${x.name}`}
          onPress={() => (running ? d.stop('stopped') : d.start(x))}
        />
        <Pressable style={styles.grow} onPress={() => toggleExpand(x.id)} aria-label={`${x.name} details`}>
          <RowText title={x.name} desc={danceDetail(x, auto.driver.canMix())} lines={open ? undefined : 1} />
        </Pressable>
        {deletable ? (
          <SmallBtn
            label={`Delete ${x.name}`}
            onPress={() => void confirm(`Delete "${x.name}"?`, 'This recorded dance will be removed.', 'Delete').then((ok) => ok && rec.remove(x.id))}
          >
            Delete
          </SmallBtn>
        ) : null}
      </Row>
    );
  };

  const hint = !L.maxCorner
    ? 'Enter a max corner PSI above to unlock the dances.'
    : !auto.fresh()
      ? 'Connect and wait for live data first.'
      : 'Tap a name for details.';
  const recDances = rec.saved.map((r) => rec.danceFrom(r));

  return (
    <View style={styles.wrap}>
      {d.running ? (
        <StatusBox
          title={`Dancing: ${d.running.name}`}
          desc={`cycle ${d.cycle}${L.v.loop ? '' : ` of ${L.v.cycles}`}`}
          onStop={() => d.stop('stopped')}
        />
      ) : d.message ? (
        <Foot>{d.message}</Foot>
      ) : null}

      <Section title="Safety limits" right={L.maxCorner ? <Foot tone="ok">✓ Set</Foot> : <Foot tone="warn">Required</Foot>}>
        <Card>
          {numRow('Max corner PSI', 'maxCorner', 'your limit')}
          {numRow('Min tank PSI (optional)', 'minTank', 'none')}
          <Row last={!L.v.axleOn && !aboutOpen}>
            <T style={styles.grow}>Axle minimums</T>
            <Toggle label="Axle minimums" value={L.v.axleOn} onChange={(v) => setLimit('axleOn', v)} />
          </Row>
          {L.v.axleOn ? numRow('Front min PSI', 'frontMin', 'none') : null}
          {L.v.axleOn ? numRow('Rear min PSI', 'rearMin', 'none') : null}
          <Pressable onPress={() => setAboutOpen(!aboutOpen)} aria-label="About these limits">
            <Row last={!aboutOpen}>
              <Muted style={styles.grow}>About these limits</Muted>
              <Muted>{aboutOpen ? '▴' : '▾'}</Muted>
            </Row>
          </Pressable>
          {aboutOpen ? (
            <Row last>
              <Muted style={styles.small}>
                There is no default. Enter the ceiling you trust for your bags. Dances and phone presets stop if any corner
                reads at or above it for two readings in a row, and won&apos;t start an up-move from there. Readings spike
                while a valve is open, so a limit right at your normal top end can stop early. The min tank stops them if
                the tank drops below it. Axle minimums stop a dance before a corner on that axle drops to its floor, so the
                car can&apos;t bottom out. The module&apos;s own safeguards are separate and untouched.
              </Muted>
            </Row>
          ) : null}
        </Card>
      </Section>

      <Section title="Dances">
        <Card>
          <Row last={L.v.loop}>
            <RowText title="Repeat until stopped" desc="Keeps dancing until you tap Stop or a limit trips." />
            <Toggle label="Repeat until stopped" value={L.v.loop} onChange={(v) => setLimit('loop', v)} />
          </Row>
          {L.v.loop ? null : (
            <Row last>
              <T style={styles.grow}>Times to play</T>
              <Stepper
                label="times to play"
                text={String(L.v.cycles)}
                onMinus={() => setLimit('cycles', Math.max(1, L.v.cycles - 1))}
                onPlus={() => setLimit('cycles', Math.min(10, L.v.cycles + 1))}
              />
            </Row>
          )}
        </Card>
        <Card>{DANCES.map((x, i) => danceRow(x, false, i === DANCES.length - 1))}</Card>
        <Foot tone={L.maxCorner && auto.fresh() ? undefined : 'warn'}>{hint}</Foot>
      </Section>

      <Section title="Record your own">
        <Card>
          {rec.recording ? (
            <Row last>
              <View style={styles.recDot} />
              <RowText title="Recording" desc={`${rec.draft.length} moves. Move the car on the Car tab or with a controller.`} />
              <SmallBtn tone="danger" label="Stop recording" onPress={() => rec.stop()}>
                Stop
              </SmallBtn>
            </Row>
          ) : rec.draft.length ? (
            <>
              <Row>
                <RowText title={`${rec.draft.length} moves, ${rec.draftSeconds.toFixed(1)} s`} desc="Name it and save." />
              </Row>
              <Row>
                <TextField label="Dance name" value={name} onChange={setName} placeholder="Name" />
              </Row>
              <Row last>
                <SmallBtn label="Discard recording" onPress={() => rec.discard()}>
                  Discard
                </SmallBtn>
                <View style={styles.grow} />
                <SmallBtn
                  tone="primary"
                  label="Save recording"
                  onPress={() => {
                    rec.save(name);
                    setName('');
                  }}
                >
                  Save
                </SmallBtn>
              </Row>
            </>
          ) : (
            <Row last>
              <Muted style={[styles.grow, styles.small]}>
                Tap Record, move the car with the buttons or a controller, then Stop. It replays with the same timing. Up to{' '}
                {Recorder.MAX_MOVES} moves or {Recorder.MAX_SECONDS} s.
              </Muted>
              <SmallBtn
                label="Record"
                disabled={!L.maxCorner || !!auto.busy}
                onPress={() => {
                  rec.start();
                  recordHint();
                }}
              >
                ● Record
              </SmallBtn>
            </Row>
          )}
        </Card>
      </Section>

      {recDances.length ? (
        <Section title="My recorded dances">
          <Card>{recDances.map((x, i) => danceRow(x, true, i === recDances.length - 1))}</Card>
        </Section>
      ) : null}

      <Section title="Feel">
        <Card>
          <Row>
            <RowText title="Move length" desc="Bigger moves, a bit slower. Recorded dances keep their own timing." />
            <Stepper
              label="move length"
              text={`${L.v.moveLength.toFixed(2)}x`}
              onMinus={() => setLimit('moveLength', Math.max(0.5, +(L.v.moveLength - 0.25).toFixed(2)))}
              onPlus={() => setLimit('moveLength', Math.min(4, +(L.v.moveLength + 0.25).toFixed(2)))}
            />
          </Row>
          <Row last>
            <RowText title="Pause between moves" desc="Only affects Wave and Flip-Flop." />
            <Stepper
              label="pause"
              text={`${L.v.gap.toFixed(2)} s`}
              onMinus={() => setLimit('gap', Math.max(0, +(L.v.gap - 0.05).toFixed(2)))}
              onPlus={() => setLimit('gap', Math.min(0.4, +(L.v.gap + 0.05).toFixed(2)))}
            />
          </Row>
        </Card>
      </Section>

      <Section title="Flip-Flop targets">
        <Card>
          {numRow('High PSI', 'flipHigh', '100')}
          {numRow('Low PSI', 'flipLow', '0', true)}
        </Card>
        <Foot>Right side goes to High while the left goes to Low, then they swap. Your max corner PSI must be at least 10 above High.</Foot>
      </Section>
    </View>
  );
}

const styles = StyleSheet.create({
  wrap: { gap: 22 },
  grow: { flex: 1, minWidth: 0 },
  small: { fontSize: 12.5, lineHeight: 17 },
  recDot: { width: 10, height: 10, borderRadius: 5, backgroundColor: colors.error },
});
