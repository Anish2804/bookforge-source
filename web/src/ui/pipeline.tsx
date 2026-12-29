import type { ReactNode } from 'react';
import type { Summary } from '../lib/data';
import { fixed, nanoseconds, whole } from '../lib/format';

/** The way of a message through the engine, each part with one number measured for it. */
export function Pipeline({ data }: { data: Summary }) {
  const e = data.engine;
  const parts: { name: string; does: string; value: ReactNode; of: string }[] = [
    { name: 'Two lines', does: 'carry the same numbered messages, as an exchange sends them.', value: `${whole(e.udp.sustainable_per_s)}/s`, of: 'packets received without loss, on loopback' },
    { name: 'Merge and repair', does: 'takes the first copy, notices a missing number and gets it back.', value: nanoseconds(data.recovery.native.gap.ns.p99), of: 'p99 of closing a gap, in process' },
    { name: 'Book', does: 'one contract, 756 possible layouts, one frozen choice.', value: `${fixed(e.capacity.messages_per_s / 1e6, 1)} million/s`, of: 'messages decoded, applied and published' },
    { name: 'Publish', does: 'gives readers the latest view and never waits for them.', value: nanoseconds(data.tail.subjects.engine.p50), of: 'median from planned arrival to the view' },
    { name: 'Readiness', does: 'lets a strategy act only on complete, current input.', value: `${whole(data.recovery.unsafe_allows)} unsafe`, of: `of ${whole(data.recovery.evaluations)} judged decisions` },
  ];
  return (
    <>
      <ol className="flow" aria-label="From packet to decision">{parts.map((p) => <li key={p.name}><strong>{p.name}</strong><span>{p.does}</span><b>{p.value}</b><span className="fine muted">{p.of}</span></li>)}</ol>
      <ul className="branches" aria-label="Beside the path of a message">
        <li><strong>Journal.</strong> Every input goes to disk on another thread, so any moment can be rebuilt.</li>
        <li><strong>Observers.</strong> Screens read samples from a queue that drops when it is full.</li>
        <li><strong>References.</strong> A readable C++ book and a separate Python book check every layout.</li>
        <li><strong>Layout search.</strong> Generates, builds and races the books before one is chosen.</li>
      </ul>
    </>
  );
}
