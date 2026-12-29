// What the reader chose. The address holds it, so a view can be shared and reloaded.
import { Store } from './store';

export const SCREENS = {
  overview: 'Overview', book: 'Order book', recovery: 'Recovery', memory: 'Memory inspector', workloads: 'Workloads', layouts: 'Layout studio', race: 'Search race', evidence: 'Evidence lab', system: 'System and methods',
} as const;
export type Screen = keyof typeof SCREENS;
/** The navigation: the engine at work, then the search for its layout. */
export const GROUPS: readonly { name: string; screens: readonly Screen[] }[] = [
  { name: 'Start', screens: ['overview'] }, { name: 'The engine at work', screens: ['book', 'recovery', 'memory'] }, { name: 'The search for a layout', screens: ['workloads', 'layouts', 'race', 'evidence'] }, { name: 'Reference', screens: ['system'] },
];
export type Mode = 'explore' | 'native' | 'live';
export const DEMONSTRATION = 'demonstration'; // the small simulated instrument; every other session is a named workload

export interface Settings {
  screen: Screen;
  mode: Mode;
  session: string;
  seed: number;
  layout: string;
  at: number;
}
const DEFAULTS: Settings = { screen: 'overview', mode: 'explore', session: DEMONSTRATION, seed: 100, layout: 'L199', at: 500 };
export const MAX_SEED = 2 ** 31 - 1;

function parse(hash: string): Settings {
  const [path = '', query = ''] = hash.replace(/^#\/?/, '').split('?');
  const q = new URLSearchParams(query);
  const number = (name: 'seed' | 'at', max: number): number => {
    const value = q.get(name);
    return value !== null && /^\d{1,10}$/.test(value) && Number(value) <= max ? Number(value) : DEFAULTS[name];
  };
  const mode = q.get('mode');
  const session = q.get('session') ?? '';
  const layout = q.get('layout') ?? '';
  return {
    screen: Object.hasOwn(SCREENS, path) ? (path as Screen) : DEFAULTS.screen,
    mode: mode === 'native' ? mode : 'explore', // a live connection cannot be restored from an address
    session: /^[a-z_]{1,40}$/.test(session) ? session : DEFAULTS.session,
    seed: number('seed', MAX_SEED), at: number('at', 1e6),
    layout: /^L\d{3}$/.test(layout) ? layout : DEFAULTS.layout,
  };
}
export function address(s: Settings): string {
  const q = new URLSearchParams();
  for (const k of ['mode', 'session', 'seed', 'layout', 'at'] as const) if (s[k] !== DEFAULTS[k] && s[k] !== 'live') q.set(k, String(s[k]));
  return `#/${s.screen}${q.size ? `?${q}` : ''}`;
}

export const settings = new Store<Settings>(parse(location.hash));
export function choose(patch: Partial<Settings>): void {
  const before = settings.get();
  settings.set(patch);
  const to = address(settings.get());
  // Screens are steps in the history. Adjusting a value is not.
  if (settings.get().screen !== before.screen) history.pushState(null, '', to);
  else history.replaceState(null, '', to);
}
const restore = (): void => {
  const next = parse(location.hash);
  settings.set(settings.get().mode === 'live' ? { ...next, mode: 'live' } : next);
};
addEventListener('popstate', restore);
addEventListener('hashchange', restore);
