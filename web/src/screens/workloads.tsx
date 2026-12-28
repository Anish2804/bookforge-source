import { type Summary, useData, useLoaded } from '../lib/data';
import { readFile, text } from '../lib/engine';
import { bytes, fixed, share, whole, words } from '../lib/format';
import { EVENTS, type Session, useSession } from '../lib/session';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Facts, Figures, Inspector, Provenance, Ready, Scroll, save } from '../ui/kit';
import { Chart } from '../ui/plot';
import { SessionFilter, sessionName } from '../ui/session';

interface Spread {
  mean: number;
  p50: number;
  p90: number;
  p99: number;
  max: number;
}
interface Profile {
  events: number;
  max_orders: number;
  price_span: number;
  id_span: number;
  levels_at_end: number;
  ids_observed_span: number;
  incomplete_lifetimes: number;
  mix: Record<string, number>;
  best_changes: number;
  best_removed: number;
  levels_created: number;
  live_orders: Spread;
  distance_from_best: Spread;
  lifetime_events: Spread;
  orders_per_level: Spread;
  interarrival_ns: Spread;
}

const SPREADS = [['distance_from_best', 'Distance from the best price', 'ticks'], ['orders_per_level', 'Orders at the touched level', 'orders'], ['lifetime_events', 'Lifetime of an order', 'events'], ['interarrival_ns', 'Time between events', 'ns']] as const;

function Mix({ mix }: { mix: Record<string, number> }) {
  const rows = Object.entries(mix).sort((a, b) => b[1] - a[1]);
  const most = rows[0]![1];
  return (
    <Chart title="What the events are" summary={`${words(rows[0]![0]).replace(/^./, (c) => c.toUpperCase())} is the most frequent, ${share(most)} of the measured events.`}>
      <ul className="rows">
        {rows.map(([k, v]) => (
          <li key={k} className="track"><span className="small">{words(k)} <strong>{share(v)}</strong></span><div className="meter" aria-hidden="true"><div style={{ width: `${(v / most) * 100}%` }} /></div></li>
        ))}
      </ul>
    </Chart>
  );
}

function Explore({ data }: { data: Summary }) {
  const session = useSession(data);
  const key = session.data?.path ?? '';
  const profile = useLoaded<(Session & { profile: Profile }) | null>(async () => (session.data ? { ...session.data, profile: JSON.parse(await text(`profile trace=${session.data.path}`)) as Profile } : null), key);
  const splits = Object.entries(data.splits.splits);
  return (
    <>
      <SessionFilter data={data} />
      <Ready from={session} what="The session" height={700}>
        {(s) => (
          <>
            <Ready from={profile} what="The profile of the session" height={620}>
              {(p) => p && (
                <>
                  <Figures items={[
                    { label: 'Live orders', value: whole(p.profile.live_orders.p50), note: `up to ${whole(p.profile.live_orders.max)} of ${whole(p.profile.max_orders)} allowed` },
                    { label: 'Price levels at the end', value: whole(p.profile.levels_at_end), note: `${share(p.profile.levels_at_end / (2 * p.profile.price_span))} of the legal range` },
                    { label: 'Order ids in use', value: whole(p.profile.ids_observed_span), note: `declared range ${whole(p.profile.id_span)}` },
                    { label: 'Best price changes', value: share(p.profile.best_changes), note: `${share(p.profile.best_removed)} empty the best level` },
                  ]} />
                  <h2 className="hidden">Shape of the session</h2>
                  <div className="split">
                    <div><Mix mix={p.profile.mix} /></div>
                    <div>
                      <Scroll label="Distributions of the session">
                        <table>
                          <caption>Distributions over {whole(p.profile.events)} measured events</caption>
                          <thead><tr><th scope="col">Property</th><th scope="col" className="num">p50</th><th scope="col" className="num">p90</th><th scope="col" className="num">p99</th><th scope="col" className="num">Max</th></tr></thead>
                          <tbody>{SPREADS.map(([k, name, unit]) => <tr key={k}><th scope="row">{name}<br /><span className="fine muted">{unit}</span></th>{(['p50', 'p90', 'p99', 'max'] as const).map((q) => <td key={q} className="num">{whole(p.profile[k][q])}</td>)}</tr>)}</tbody>
                        </table>
                      </Scroll>
                      <p className="fine muted">{whole(p.profile.incomplete_lifetimes)} orders were still alive at the end, so their lifetimes are left out.</p>
                    </div>
                  </div>
                </>
              )}
            </Ready>
            <Inspector>
              <h3>{sessionName(s.spec.name)}</h3>
              <p className="small">{data.workloads[s.spec.name]?.description ?? 'The small instrument used by the recovery laboratory.'}</p>
              <Facts rows={[['Class', 'synthetic, generated in this browser'], ['Opening book', `${whole(s.prefill)} orders`], ['Measured', `${whole(s.events - s.prefill)} events`], ['Prices', `${whole(s.spec.values.price_lo!)} to ${whole(s.spec.values.price_hi!)}`],
                ['Id step', whole(s.spec.values.id_stride!)], ['Memory budget', data.workloads[s.spec.name] ? bytes(s.spec.budget) : 'none declared']]} />
              <div className="actions">
                <button onClick={() => choose({ screen: 'book' })}>Open its order book</button>
                <button onClick={() => void readFile(s.path).then((b) => save(new Blob([b]), `${s.spec.name}-s${s.seed}.bfev`), () => undefined)}>Download the events</button>
              </div>
              <p className="fine muted">The native generator writes the same bytes: <code>build/release/bf_gen --out {s.spec.name}-s{s.seed}.bfev --seed {s.seed} --events {EVENTS} {s.spec.args}</code></p>
            </Inspector>
          </>
        )}
      </Ready>
      <section aria-labelledby="splits">
        <h2 id="splits">Which data may decide what</h2>
        <p>Layouts are ranked on training and validation sessions only. No seed is shared between splits, and four kinds of workload appear only in the final test.</p>
        <Scroll label="Data splits">
          <table>
            <thead><tr><th scope="col">Split</th><th scope="col">Workloads</th><th scope="col">Seeds</th></tr></thead>
            <tbody>{splits.map(([k, s]) => <tr key={k}><th scope="row">{k}</th><td>{s.regimes.map((r) => `${words(r)}${data.splits.reserved_regimes.includes(r) ? ' (reserved)' : ''}`).join(', ')}</td><td>{s.seeds.join(', ')}</td></tr>)}</tbody>
          </table>
        </Scroll>
      </section>
      <Schema />
    </>
  );
}

const Schema = () => (
  <section aria-labelledby="schema">
    <h2 id="schema">What one event holds</h2>
    <Scroll label="Event schema">
      <table>
        <thead><tr><th scope="col">Field</th><th scope="col">Type</th><th scope="col">Rule</th></tr></thead>
        <tbody>
          <tr><th scope="row">sequence</th><td>unsigned, 64 bit</td><td>counts up by one within a session</td></tr>
          <tr><th scope="row">exchange time</th><td>nanoseconds, 64 bit</td><td>never used as the local receive time</td></tr>
          <tr><th scope="row">kind</th><td>add, reduce, delete, replace, trade, clear, status, control</td><td>a field that does not belong to its kind is refused</td></tr>
          <tr><th scope="row">order id</th><td>unsigned, 64 bit</td><td>shown as text here, because a JavaScript number would round it</td></tr>
          <tr><th scope="row">price</th><td>whole ticks, 32 bit</td><td>no floating point anywhere</td></tr>
          <tr><th scope="row">quantity</th><td>unsigned, 32 bit</td><td>zero is refused; level totals use 64 bit</td></tr>
        </tbody>
      </table>
    </Scroll>
  </section>
);

function Native({ data }: { data: Summary }) {
  const d = data.datasets;
  return (
    <>
      <section aria-labelledby="generated">
        <h2 id="generated">Generated sessions</h2>
        <Scroll label="Generated sessions, table">
          <table>
            <thead><tr><th scope="col">Workload</th><th scope="col">Use</th><th scope="col" className="num">Live orders</th><th scope="col" className="num">Prices</th><th scope="col" className="num">Budget</th><th scope="col">Data SHA-256</th></tr></thead>
            <tbody>
              {Object.entries(data.workloads).map(([k, w]) => (
                <tr key={k}><th scope="row">{words(k)}</th><td>{data.splits.reserved_regimes.includes(k) ? 'final test only' : 'all splits'}</td><td className="num">{whole(w.live)}</td><td className="num">{whole(w.price_hi - w.price_lo + 1)}</td><td className="num">{fixed(w.memory_budget_mib, 0)} MiB</td><td><code>{d.workloads[k]?.sha256.slice(0, 12) ?? 'unavailable'}</code></td></tr>
              ))}
            </tbody>
          </table>
        </Scroll>
        <Provenance source={d.generator}>Synthetic, made by this project and free to redistribute.</Provenance>
      </section>
      <section aria-labelledby="lab">
        <h2 id="lab">Recorded lab files</h2>
        <p>{Object.keys(d.lab).length} trade files with declared faults test sequencing and repair. They are not used for order books: {d.mapping.parquet.reason}.</p>
        <ul className="rows">{Object.entries(d.ground_truth).map(([k, ok]) => <li key={k} className="small"><span className={ok ? 'good' : 'bad'}>{ok ? '✓ holds' : '✕ fails'}</span> {k}</li>)}</ul>
        <Provenance source={d.audit}>The files stay on the test machine and are not part of this site.</Provenance>
      </section>
      <Schema />
    </>
  );
}

export default function Workloads() {
  const summary = useData('summary');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header><h1>Workloads</h1><p>{mode === 'native' ? 'The sessions behind the native measurements.' : 'Which layout wins depends on the session. Change it and see what differs.'}</p></header>
      <Ready from={summary} what="The workload list" height={800}>{(data) => (mode === 'native' ? <Native data={data} /> : <Explore data={data} />)}</Ready>
    </>
  );
}
