// Phone presets, from the AirPlayground app (@accord): extra presets kept on the phone, next to the
// car's own presets (gears), which stay on the Car tab and are untouched. Applying one moves the two
// corners furthest from target in short pulses until every corner is within the chosen accuracy.
import { useState } from 'react';
import { StyleSheet, View } from 'react-native';
import { CORNER_LABELS, num } from '../lib/automation';
import type { Automation, PhonePreset } from '../lib/automation';
import { confirm } from '../lib/confirm';
import { Card, Foot, NumberField, PlayButton, Row, RowText, Section, SmallBtn, StatusBox, Stepper, TextField } from './ap';
import { Muted, T } from './ui';

const CORNER_NAMES = ['Left front', 'Right front', 'Left rear', 'Right rear'];
type Form = { name: string; psi: [string, string, string, string] };
const emptyForm = (): Form => ({ name: '', psi: ['', '', '', ''] });

export function PhonePresetsPanel({ auto }: { auto: Automation }) {
  const runner = auto.presets;
  const store = auto.store;
  const [editing, setEditing] = useState<string | null>(null);
  const [form, setForm] = useState<Form>(emptyForm);
  const [error, setError] = useState('');
  const [howOpen, setHowOpen] = useState(false);

  const ok = !!auto.fresh() && !!auto.limits.maxCorner && !auto.busy;

  const fillCurrent = () => {
    const r = auto.fresh();
    if (!r) return setError('Connect first to read the current pressures.');
    setError('');
    setForm({ ...form, psi: r.psi.map((v) => String(Math.round(v))) as Form['psi'] });
  };

  const saveForm = () => {
    const vals: number[] = [];
    for (let c = 0; c < 4; c++) {
      const n = num(form.psi[c], 0);
      if (n === null) return setError(`Enter a PSI for ${CORNER_NAMES[c]}.`);
      vals.push(Math.round(n));
    }
    const max = auto.limits.maxCorner;
    if (max && Math.max(...vals) + 10 > max) return setError(`Every target must be at least 10 under your max corner PSI (${max}).`);
    const psi = vals as PhonePreset['psi'];
    if (editing) store.update(editing, { name: form.name.trim() || 'Preset', psi });
    else store.add(form.name, psi);
    setEditing(null);
    setForm(emptyForm());
    setError('');
    auto.changed();
  };

  const edit = (p: PhonePreset) => {
    setEditing(p.id);
    setForm({ name: p.name, psi: p.psi.map(String) as Form['psi'] });
    setError('');
  };

  return (
    <View style={styles.wrap}>
      {runner.running ? (
        <StatusBox title={`Applying ${runner.running.name}`} desc={runner.detail} onStop={() => runner.stop('stopped')} />
      ) : runner.message ? (
        <Foot>{runner.message}</Foot>
      ) : null}

      <Section title="My presets">
        <Card>
          {store.list.length ? (
            store.list.map((p, i) => {
              const run = runner.running?.id === p.id;
              return (
                <Row key={p.id} last={i === store.list.length - 1}>
                  <PlayButton
                    running={run}
                    disabled={!run && !ok}
                    label={`${run ? 'Stop' : 'Apply'} ${p.name}`}
                    onPress={() => (run ? runner.stop('stopped') : runner.start(p))}
                  />
                  <RowText title={p.name} desc={p.psi.map((v, c) => `${CORNER_LABELS[c]} ${v}`).join(' · ')} />
                  <SmallBtn label={`Edit ${p.name}`} onPress={() => edit(p)}>
                    Edit
                  </SmallBtn>
                  <SmallBtn
                    label={`Delete ${p.name}`}
                    onPress={() =>
                      void confirm(`Delete "${p.name}"?`, 'This phone preset will be removed.', 'Delete').then((yes) => {
                        if (!yes) return;
                        store.remove(p.id);
                        auto.changed();
                      })
                    }
                  >
                    Delete
                  </SmallBtn>
                </Row>
              );
            })
          ) : (
            <Row last>
              <Muted>No phone presets yet. Add one below.</Muted>
            </Row>
          )}
        </Card>
        {!auto.limits.maxCorner ? <Foot tone="warn">Set your max corner PSI on the Dance tab to apply presets.</Foot> : null}
        {!auto.driver.canMix() ? <Foot>Phone presets aim for pressure (PSI), even when the manifold is in height mode.</Foot> : null}
      </Section>

      <Section title={editing ? 'Edit preset' : 'New preset'}>
        <Card>
          <Row>
            <TextField label="Preset name" value={form.name} onChange={(v) => setForm({ ...form, name: v })} placeholder="Name" />
          </Row>
          {CORNER_NAMES.map((n, c) => (
            <Row key={n}>
              <T style={styles.grow}>{n}</T>
              <NumberField
                label={`${n} PSI`}
                value={form.psi[c]}
                placeholder="PSI"
                onChange={(v) => {
                  const psi = form.psi.slice() as Form['psi'];
                  psi[c] = v;
                  setForm({ ...form, psi });
                }}
              />
            </Row>
          ))}
          <Row last>
            <SmallBtn label="Use current pressures" onPress={fillCurrent}>
              Use current
            </SmallBtn>
            <View style={styles.grow} />
            {editing ? (
              <SmallBtn
                label="Cancel editing"
                onPress={() => {
                  setEditing(null);
                  setForm(emptyForm());
                  setError('');
                }}
              >
                Cancel
              </SmallBtn>
            ) : null}
            <SmallBtn tone="primary" label={editing ? 'Save preset' : 'Add preset'} onPress={saveForm}>
              {editing ? 'Save' : 'Add'}
            </SmallBtn>
          </Row>
        </Card>
        {error ? <Foot tone="warn">{error}</Foot> : null}
      </Section>

      <Section title="Accuracy">
        <Card>
          <Row last>
            <RowText title="Within" desc="How close each corner must get. Tighter is more precise but slower on small lines." />
            <Stepper
              label="accuracy"
              text={`${runner.tolerance} PSI`}
              onMinus={() => runner.setTolerance(Math.max(3, runner.tolerance - 1))}
              onPlus={() => runner.setTolerance(Math.min(12, runner.tolerance + 1))}
            />
          </Row>
        </Card>
      </Section>

      <Section>
        <Card>
          <Row last={!howOpen}>
            <RowText title="How this works" />
            <SmallBtn label="How this works" onPress={() => setHowOpen(!howOpen)}>
              {howOpen ? 'Hide' : 'Show'}
            </SmallBtn>
          </Row>
          {howOpen ? (
            <Row last>
              <Muted style={styles.small}>
                The car&apos;s own presets (gears 1 to 5) live in the module and are on the Car tab: the module moves the car
                itself. Presets here live only on this phone and never touch the module&apos;s preset slots. When you apply
                one, the app moves the two corners furthest from target at the same time in short pulses, waits for the
                pressure to settle, and repeats until every corner is within your accuracy. It needs your max corner PSI and
                stops on any safety limit, if live data drops, or if you leave the app.
              </Muted>
            </Row>
          ) : null}
        </Card>
      </Section>
    </View>
  );
}

const styles = StyleSheet.create({
  wrap: { gap: 22 },
  grow: { flex: 1, minWidth: 0 },
  small: { fontSize: 12.5, lineHeight: 17 },
});
