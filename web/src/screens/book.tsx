import { useCallback, useEffect, useMemo, useState } from 'react';
import { type Summary, useData, useLoaded } from '../lib/data';
import { ask, engineState } from '../lib/engine';
import { fixed, nanoseconds, whole, words } from '../lib/format';
import { type MarketEvent, type Session, describe, eventsPage, useSession } from '../lib/session';
import { choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { type Draw, Drawing } from '../ui/canvas';
import { Facts, Inspector, Notice, Provenance, Ready, Scroll, VirtualList, Whole } from '../ui/kit';
import { SessionFilter } from '../ui/session';

type Side = 'bid' | 'ask';
interface Level {
  price: number;
  total: number;
  /** [order id, remaining quantity, sequence of the event that added it] */
  orders: [string, number, number][];
}
interface Book {
  at: number;
  live_orders: number;
  event?: MarketEvent;
  outcome?: string;
  changed?: number;
  bids: Level[];
  asks: Level[];
  bid_levels: number;
  ask_levels: number;
  executions: number;
  /** [sequence, price, quantity, side of the resting order], newest first */
  tape: [number, number, number, Side][];
}
const BEST_CHANGED = 4;
const DEPTH = 10;

function Ladder({ book, chosen, onChoose }: { book: Book; chosen: { side: Side; price: number } | null; onChoose: (side: Side, price: number) => void }) {
  const most = Math.max(1, ...book.bids.map((l) => l.total), ...book.asks.map((l) => l.total));
  const row = (side: Side) => (l: Level) => (
    <tr key={`${side}${l.price}`} className={side} aria-selected={chosen?.side === side && chosen.price === l.price}>
      <th scope="row"><button className="plain" onClick={() => onChoose(side, l.price)}>{whole(l.price)}</button></th>
      <td>{side}</td>
      <td className="num">{l.orders.length}</td>
      <td style={{ width: '46%' }}><div className="bar" style={{ width: `${(l.total / most) * 100}%` }} aria-hidden="true" /><span>{whole(l.total)}</span></td>
    </tr>
  );
  const spread = book.asks[0] && book.bids[0] ? book.asks[0].price - book.bids[0].price : null;
  return (
    <Scroll label="Price ladder">
      <table className="ladder">
        <caption>Best {DEPTH} of {whole(book.bid_levels)} bid and {whole(book.ask_levels)} ask levels, prices in ticks</caption>
        <thead><tr><th scope="col">Price</th><th scope="col">Side</th><th scope="col" className="num">Orders</th><th scope="col">Quantity</th></tr></thead>
        <tbody>{book.asks.length ? [...book.asks].reverse().map(row('ask')) : <tr><td colSpan={4} className="muted">No ask in the book</td></tr>}</tbody>
        <tbody><tr><td colSpan={4} className="muted small">{spread === null ? 'One side is empty, so there is no spread' : `Spread ${whole(spread)} ${spread === 1 ? 'tick' : 'ticks'}`}</td></tr></tbody>
        <tbody>{book.bids.length ? book.bids.map(row('bid')) : <tr><td colSpan={4} className="muted">No bid in the book</td></tr>}</tbody>
      </table>
    </Scroll>
  );
}

interface Column {
  at: number;
  bids: [number, number][];
  asks: [number, number][];
}
function Heatmap({ session, at, onSeek }: { session: Session; at: number; onSeek: (at: number) => void }) {
  const generation = useStore(engineState, (e) => e.generation);
  const [span, setSpan] = useState(400);
  const from = Math.max(session.prefill, Math.min(session.events - span, at - Math.floor(span / 2)));
  // The window moves in steps, so stepping by one event does not fetch it again.
  const start = Math.max(session.prefill, Math.floor(from / (span / 4)) * (span / 4));
  const end = Math.min(session.events, start + span);
  const map = useLoaded(() => ask<{ columns: Column[] }>(`heatmap trace=${session.path} from=${start} to=${end} columns=200 depth=12`), `${session.path}/${start}/${end}/${generation}`);
  const columns = map.data?.columns;
  const range = useMemo(() => {
    const prices = (columns ?? []).flatMap((c) => [...c.bids, ...c.asks].map(([p]) => p)).sort((a, b) => a - b);
    if (!prices.length) return null;
    const [lo, hi] = [prices[Math.floor(prices.length * 0.02)]!, prices[Math.floor(prices.length * 0.98)]!];
    return { lo, hi: Math.max(hi, lo + 4), most: Math.max(...columns!.flatMap((c) => [...c.bids, ...c.asks].map(([, q]) => q))) };
  }, [columns]);
  const draw = useCallback<Draw>((g, w, h, ink) => {
    if (!columns || !range) return;
    const left = 56;
    const bottom = h - 22;
    const wide = (w - left) / columns.length;
    const tall = bottom / (range.hi - range.lo + 1);
    const y = (p: number): number => (range.hi - p) * tall;
    columns.forEach((c, i) => {
      for (const [p, q] of [...c.bids, ...c.asks]) {
        if (p < range.lo || p > range.hi) continue;
        g.fillStyle = `rgb(${ink('heat')} / ${0.12 + 0.88 * Math.sqrt(q / range.most)})`;
        g.fillRect(left + i * wide, y(p), wide + 0.5, Math.max(1, tall - (tall > 4 ? 1 : 0)));
      }
    });
    for (const [side, colour] of [['bids', 's1'], ['asks', 's2']] as const) {
      g.strokeStyle = ink(colour);
      g.lineWidth = 2;
      g.beginPath();
      let on = false;
      columns.forEach((c, i) => {
        const best = c[side][0]?.[0];
        if (best === undefined || best < range.lo || best > range.hi) {
          on = false; // an empty side is a gap, not a line to the next price
          return;
        }
        const py = y(best) + tall / 2;
        if (on) g.lineTo(left + i * wide, py);
        else g.moveTo(left + i * wide, py);
        g.lineTo(left + (i + 1) * wide, py);
        on = true;
      });
      g.stroke();
    }
    g.fillStyle = ink('muted');
    g.textAlign = 'right';
    const every = Math.max(1, Math.ceil((range.hi - range.lo) / 6));
    for (let p = range.hi; p >= range.lo; p -= every) g.fillText(String(p), left - 8, Math.max(8, y(p) + tall / 2));
    g.fillText(`event ${whole(columns.at(-1)!.at)}`, w, h - 8);
    g.textAlign = 'left';
    g.fillText(`event ${whole(columns[0]!.at)}`, left, h - 8);
    const x = left + ((at - columns[0]!.at) / Math.max(1, columns.at(-1)!.at - columns[0]!.at)) * (w - left);
    if (x >= left && x <= w) {
      g.fillStyle = ink('text');
      g.fillRect(x - 1, 0, 2, bottom);
    }
  }, [columns, range, at]);
  return (
    <figure className="chart">
      <figcaption><h3>Resting quantity over time</h3><p className="small">A stronger colour means more quantity at that price. The lines are the best bid and ask; an empty side leaves a gap.</p></figcaption>
      <ul className="legend">
        <li><svg viewBox="0 0 20 12" aria-hidden="true"><path d="M0 6h20" stroke="var(--s2)" strokeWidth="2" /></svg>best ask</li><li><svg viewBox="0 0 20 12" aria-hidden="true"><path d="M0 6h20" stroke="var(--s1)" strokeWidth="2" /></svg>best bid</li>
      </ul>
      <Ready from={map} what="The heatmap" height={240}>
        {(m) => (
          <Drawing draw={draw} height={240} label={`Quantity by price from event ${start} to ${end}. Best bid ${m.columns.at(-1)?.bids[0]?.[0] ?? 'none'} and best ask ${m.columns.at(-1)?.asks[0]?.[0] ?? 'none'} at the end. The event list below moves through the same range.`}
            onPick={(x, _y, w) => { if (x > 56) onSeek(Math.round(start + ((x - 56) / (w - 56)) * (end - start))); }} />
        )}
      </Ready>
      <div className="actions"><button disabled={span <= 100} onClick={() => setSpan(span / 2)}>Zoom in</button><button disabled={span >= 3200} onClick={() => setSpan(span * 2)}>Zoom out</button><span className="small muted">{whole(end - start)} events shown</span></div>
    </figure>
  );
}

const PAGE = 100;
function EventList({ session, at, onSeek }: { session: Session; at: number; onSeek: (at: number) => void }) {
  const [pages, setPages] = useState<Record<number, MarketEvent[]>>({});
  const [wanted, setWanted] = useState<number[]>([]);
  useEffect(() => setPages({}), [session.path]);
  const near = Math.floor(Math.max(0, at - 1) / PAGE);
  const asked = [...new Set([near, ...wanted])].filter((p) => !pages[p]).join();
  useEffect(() => {
    let current = true;
    for (const p of asked.split(',').filter(Boolean).map(Number)) void eventsPage(session.path, p * PAGE, PAGE).then((r) => current && setPages((all) => ({ ...all, [p]: r.items })), () => undefined);
    return () => {
      current = false;
    };
  }, [asked, session.path]);
  const missing = new Set<number>();
  const row = (i: number) => {
    const e = pages[Math.floor(i / PAGE)]?.[i % PAGE];
    if (!e) missing.add(Math.floor(i / PAGE));
    return <><span className="muted">{whole(i + 1)}</span> {e ? describe(e) : 'loading…'}</>;
  };
  return <Rows count={session.events} at={at} row={row} missing={missing} onMissing={setWanted} onSeek={onSeek} />;
}
/** Asks for missing pages after the rows that need them were drawn. */
function Rows({ count, at, row, missing, onMissing, onSeek }: { count: number; at: number; row: (i: number) => React.ReactNode; missing: Set<number>; onMissing: (pages: number[]) => void; onSeek: (at: number) => void }) {
  useEffect(() => {
    const timer = setInterval(() => { if (missing.size) { onMissing([...missing]); missing.clear(); } }, 80);
    return () => clearInterval(timer);
  }, [missing, onMissing]);
  return <VirtualList count={count} selected={at - 1} label="Events of the session" row={row} onSelect={(i) => onSeek(i + 1)} />;
}

function Explore({ session }: { session: Session }) {
  const generation = useStore(engineState, (e) => e.generation);
  const at = Math.min(useStore(settings, (s) => s.at), session.events);
  const [level, setLevel] = useState<{ side: Side; price: number } | null>(null);
  const [order, setOrder] = useState<string | null>(null);
  const book = useLoaded(() => ask<Book>(`book trace=${session.path} at=${at} depth=${DEPTH} tape=12`), `${session.path}/${at}/${generation}`);
  const seek = (to: number): void => choose({ at: Math.max(0, Math.min(session.events, to)) });
  return (
    <>
      <div className="filters">
        <Whole key={`${session.path}/${at}`} label="Events applied" value={at} min={0} max={session.events} onChange={seek} />
        <button onClick={() => seek(at - 1)} disabled={at === 0}>−1<span className="hidden"> event</span></button>
        <button className="primary" onClick={() => seek(at + 1)} disabled={at === session.events}>Next event</button>
        <button onClick={() => seek(at + 100)} disabled={at === session.events}>+100</button>
        <button onClick={() => seek(session.prefill)} disabled={at === session.prefill}>After the opening book</button>
      </div>
      <Ready from={book} what="The book" height={900}>
        {(b) => {
          const side = level?.side ?? 'bid';
          const levels = side === 'bid' ? b.bids : b.asks;
          const shown = levels.find((l) => l.price === level?.price) ?? levels[0];
          const position = shown?.orders.findIndex(([id]) => id === order) ?? -1;
          const picked = position >= 0 ? shown!.orders[position]! : null;
          return (
            <>
              <p aria-live="polite"><strong>{b.event ? describe(b.event) : 'The book is empty'}</strong>{b.outcome && <span className="muted"> · {words(b.outcome)}{(b.changed ?? 0) & BEST_CHANGED ? ' · the best price changed' : ''}</span>}</p>
              <h2 className="hidden">The book after this event</h2>
              <div className="split">
                <div><Ladder book={b} chosen={shown ? { side, price: shown.price } : null} onChoose={(s, p) => { setLevel({ side: s, price: p }); setOrder(null); }} /></div>
                <div>
                  <h3>{shown ? `Queue at ${side} ${whole(shown.price)}` : 'Queue'}</h3>
                  <p className="small muted">First to execute first. Choose an order to see where it came from.</p>
                  {shown ? <ol className="queue">{shown.orders.slice(0, 40).map(([id, quantity], i) => <li key={id}><button aria-pressed={id === order} onClick={() => setOrder(id === order ? null : id)}><span className="fine muted">{i + 1}. order {id}</span>{whole(quantity)}</button></li>)}</ol> : <p>No level on this side.</p>}
                  {shown && shown.orders.length > 40 && <p className="small">and {whole(shown.orders.length - 40)} more behind them</p>}
                  <Scroll label="Trade tape">
                    <table>
                      <caption>Latest executions, {whole(b.executions)} so far</caption>
                      <thead><tr><th scope="col">Event</th><th scope="col">Resting side</th><th scope="col" className="num">Price</th><th scope="col" className="num">Quantity</th></tr></thead>
                      <tbody>{b.tape.length === 0 ? <tr><td colSpan={4} className="muted">None yet</td></tr> : b.tape.map(([seq, price, quantity, s]) => <tr key={seq}><th scope="row"><button className="plain" onClick={() => seek(seq)}>{whole(seq)}</button></th><td>{s}</td><td className="num">{whole(price)}</td><td className="num">{whole(quantity)}</td></tr>)}</tbody>
                    </table>
                  </Scroll>
                </div>
              </div>
              <Inspector>
                {picked && shown ? (
                  <>
                    <h3>Order {picked[0]}</h3>
                    <Facts rows={[['Position', `${position + 1} of ${shown.orders.length} at ${whole(shown.price)}`], ['Remaining', whole(picked[1])], ['Ahead of it', whole(shown.orders.slice(0, position).reduce((n, o) => n + o[1], 0))], ['Added by', `event ${whole(picked[2])}`]]} />
                    <div className="actions"><button onClick={() => seek(picked[2])}>Go to event {whole(picked[2])}</button></div>
                  </>
                ) : (
                  <>
                    <h3>After event {whole(b.at)}</h3>
                    <Facts rows={[['Live orders', whole(b.live_orders)], ['Best bid', b.bids[0] ? `${whole(b.bids[0].price)} × ${whole(b.bids[0].total)}` : 'none'], ['Best ask', b.asks[0] ? `${whole(b.asks[0].price)} × ${whole(b.asks[0].total)}` : 'none'], ['Book', 'the readable reference every layout is checked against']]} />
                    {b.event && <div className="actions"><button onClick={() => choose({ screen: 'memory', at: b.at - 1 })}>See its effect on memory</button></div>}
                  </>
                )}
              </Inspector>
            </>
          );
        }}
      </Ready>
      <Heatmap session={session} at={at} onSeek={seek} />
      <section aria-labelledby="events"><h2 id="events">Events</h2><EventList session={session} at={at} onSeek={seek} /></section>
    </>
  );
}

function Loaded({ data }: { data: Summary }) {
  const session = useSession(data);
  return <><SessionFilter data={data} /><Ready from={session} what="The session" height={1200}>{(s) => <Explore session={s} />}</Ready></>;
}

export default function OrderBook() {
  const summary = useData('summary');
  const mode = useStore(settings, (s) => s.mode);
  return (
    <>
      <header><h1>Order book</h1><p>Every price, queue and trade leads back to the event that caused it.</p></header>
      <Ready from={summary} what="The session settings" height={1200}>
        {(data) => (
          <>
            {mode === 'native' && (
              <Notice title="Books have no native recording to show" actions={<button onClick={() => choose({ mode: 'explore' })}>Explore in the browser</button>}>
                <p>The native runs keep timings and checks, not every book. What was measured: rebuilding any recorded moment takes {nanoseconds(data.seeks.intervals.find((i) => i.every === 2000)?.seek_ns.p99 ?? data.seeks.intervals[0]!.seek_ns.p99)} at p99, and {whole(data.differential.transitions)} random transitions gave {fixed(data.differential.mismatches, 0)} mismatches between the layouts, the reference and an independent Python book.</p>
                <Provenance source={data.seeks.source} />
              </Notice>
            )}
            <Loaded data={data} />
          </>
        )}
      </Ready>
    </>
  );
}
