import type { Summary } from '../lib/data';
import { words } from '../lib/format';
import { offered } from '../lib/session';
import { DEMONSTRATION, MAX_SEED, choose, settings } from '../lib/settings';
import { useStore } from '../lib/store';
import { Choice, Whole } from './kit';

export const sessionName = (name: string): string => (name === DEMONSTRATION ? 'Demonstration, 200 live orders' : words(name).replace(/^./, (c) => c.toUpperCase()));

/** The persistent filter. Every book screen shows the session chosen here. */
export function SessionFilter({ data }: { data: Summary }) {
  const session = useStore(settings, (s) => s.session);
  const seed = useStore(settings, (s) => s.seed);
  const names = offered(data);
  return (
    <div className="filters" role="group" aria-label="Session">
      <Choice label="Session" value={names.includes(session) ? session : DEMONSTRATION} options={names.map((n) => [n, sessionName(n)] as const)} onChange={(v) => choose({ session: v })} />
      <Whole key={seed} label="Seed" value={seed} min={0} max={MAX_SEED} onChange={(n) => choose({ seed: n })} />
    </div>
  );
}
