import { type ComponentType, Component, type ReactNode, Suspense, lazy, useEffect, useRef, useState } from 'react';
import { type Failure, engineState, failureOf, restartEngine } from './lib/engine';
import { detect, live } from './lib/live';
import { pause } from './lib/recording';
import { GROUPS, type Mode, SCREENS, type Screen, address, choose, settings } from './lib/settings';
import { useStore } from './lib/store';
import Overview from './screens/overview';
import { AsideContext, Choice, Failed, Segments } from './ui/kit';

const PAGES: Record<Screen, ComponentType> = {
  overview: Overview, workloads: lazy(() => import('./screens/workloads')), layouts: lazy(() => import('./screens/layouts')), memory: lazy(() => import('./screens/memory')), race: lazy(() => import('./screens/race')),
  evidence: lazy(() => import('./screens/evidence')), book: lazy(() => import('./screens/book')), recovery: lazy(() => import('./screens/recovery')), system: lazy(() => import('./screens/system')),
};

/** Keeps the navigation alive when one screen fails, or cannot be fetched. */
class Boundary extends Component<{ children: ReactNode }, { failure: Failure | null }> {
  override state = { failure: null };
  static getDerivedStateFromError(e: unknown): { failure: Failure } {
    const failure = failureOf(e);
    return { failure: e instanceof TypeError && /import|fetch|load/i.test(e.message) ? { code: 'offline', message: 'this screen could not be fetched' } : failure };
  }
  override render(): ReactNode {
    // A failed import is remembered by the browser, so only a reload fetches it again.
    return this.state.failure ? <Failed failure={this.state.failure} what="This screen cannot be shown" retry={() => location.reload()} retryLabel="Reload" /> : this.props.children;
  }
}

type Theme = 'system' | 'dark' | 'light';
function useTheme(): [Theme, (t: Theme) => void] {
  const [theme, setTheme] = useState<Theme>(() => (document.documentElement.dataset.theme as Theme | undefined) ?? 'system');
  return [theme, (t) => {
    if (t === 'system') delete document.documentElement.dataset.theme;
    else document.documentElement.dataset.theme = t;
    try {
      localStorage.setItem('bf.theme', t);
    } catch {
      // The choice then lasts until the page closes.
    }
    setTheme(t);
  }];
}

const Mark = () => <svg width="28" height="28" viewBox="0 0 32 32" aria-hidden="true"><path d="M3 9h15M3 16h10M3 23h18" stroke="var(--s3)" strokeWidth="4" /><path d="M22 9h7M25 23h4" stroke="var(--s2)" strokeWidth="4" /><path d="M17 16h12" stroke="currentColor" strokeWidth="4" strokeDasharray="2 2" /></svg>;

export function App() {
  const s = useStore(settings, (x) => x);
  const connected = useStore(live, (l) => l.phase === 'connected' || l.phase === 'lost');
  const engine = useStore(engineState, (e) => e);
  const [theme, setTheme] = useTheme();
  const [open, setOpen] = useState(false);
  const [details, setDetails] = useState(false); // a drawer, on screens without room for a side panel
  const [aside, setAside] = useState<HTMLElement | null>(null);
  const main = useRef<HTMLElement>(null);
  const first = useRef(true);
  const Page = PAGES[s.screen];
  useEffect(() => { void detect(); }, []);
  useEffect(() => {
    document.title = s.screen === 'overview' ? 'BookForge' : `${SCREENS[s.screen]}, BookForge`;
    pause();
    setOpen(false);
    setDetails(false);
    if (first.current) {
      first.current = false;
      return;
    }
    scrollTo({ top: 0 });
    main.current?.focus({ preventScroll: true });
  }, [s.screen]);
  const modes: { value: Mode; label: string }[] = [{ value: 'explore', label: 'Explore in browser' }, { value: 'native', label: 'Measured native runs' }, ...(connected ? [{ value: 'live' as const, label: 'Live local engine' }] : [])];
  return (
    <AsideContext.Provider value={aside}>
      <a className="skip" href="#main" onClick={(e) => { e.preventDefault(); main.current?.focus(); }}>Skip to the content</a>
      <div className="shell">
        <header className="rail" data-open={open}>
          <div className="bar">
            <a className="brand" href={address({ ...s, screen: 'overview' })}><Mark />BookForge</a>
            <button className="menu" aria-expanded={open} aria-controls="screens" onClick={() => setOpen(!open)}>{open ? 'Close menu' : 'Menu'}</button>
          </div>
          <nav id="screens" aria-label="Screens">
            {GROUPS.map((g, i) => (
              <div key={g.name}>
                <span id={`group-${i}`}>{g.name}</span>
                <ul aria-labelledby={`group-${i}`}>{g.screens.map((k) => <li key={k}><a href={address({ ...s, screen: k })} aria-current={k === s.screen ? 'page' : undefined}>{SCREENS[k]}</a></li>)}</ul>
              </div>
            ))}
          </nav>
          <p className="foot fine muted">Synthetic data. Research software, not a trading system. MIT licence.</p>
        </header>
        <div>
          <div className="top" role="region" aria-label="Settings of the view">
            <Segments label="What the page shows" value={s.mode} options={modes} onChange={(mode) => choose({ mode })} />
            <div className="end"><Choice label="Theme" value={theme} options={[['system', 'System'], ['dark', 'Dark'], ['light', 'Light']]} onChange={setTheme} /></div>
          </div>
          <div className="page">
            <main id="main" ref={main} tabIndex={-1}>
              {engine.phase === 'failed' && <Failed failure={engine.failure!} what="The engine stopped" retry={() => void restartEngine().catch(() => undefined)} retryLabel="Start the engine again" />}
              <Boundary key={s.screen}><Suspense fallback={<p className="muted small" style={{ minHeight: '100vh' }}>Loading {SCREENS[s.screen].toLowerCase()}…</p>}><Page /></Suspense></Boundary>
            </main>
            <aside className="aside" aria-label="Details of the selection" data-open={details}>
              <button className="drawer" aria-expanded={details} aria-controls="details" onClick={() => setDetails(!details)}>Details of the selection<span aria-hidden="true">{details ? '▾' : '▴'}</span></button>
              <div id="details" ref={setAside} />
            </aside>
          </div>
        </div>
      </div>
    </AsideContext.Provider>
  );
}
