import { type ReactNode, createContext, useCallback, useContext, useEffect, useId, useRef, useState } from 'react';
import { createPortal } from 'react-dom';
import type { Loaded, Source } from '../lib/data';
import type { Failure } from '../lib/engine';
import { date, words } from '../lib/format';

/** Width of an element, for drawings that lay themselves out in pixels. */
export function useWidth(): [(e: Element | null) => void, number] {
  const [width, setWidth] = useState(0);
  const observer = useRef<ResizeObserver | null>(null);
  const attach = useCallback((e: Element | null) => {
    observer.current?.disconnect();
    if (!e) return;
    observer.current = new ResizeObserver(([entry]) => setWidth(Math.floor(entry!.contentRect.width)));
    observer.current.observe(e);
  }, []);
  return [attach, width];
}

export function Field({ label, error, children }: { label: string; error?: string | undefined; children: (id: string) => ReactNode }) {
  const id = useId();
  return (
    <div className="field">
      <label htmlFor={id}>{label}</label>
      {children(id)}
      {error && <span className="error" id={`${id}-error`} role="alert">{error}</span>}
    </div>
  );
}

export function Choice<T extends string>({ label, value, options, onChange, disabled }: { label: string; value: T; options: readonly (readonly [T, string])[]; onChange: (v: T) => void; disabled?: boolean }) {
  return (
    <Field label={label}>
      {(id) => (
        <select id={id} value={value} disabled={disabled} onChange={(e) => onChange(e.target.value as T)}>
          {options.map(([v, name]) => <option key={v} value={v}>{name}</option>)}
        </select>
      )}
    </Field>
  );
}

/** A whole number that applies when it is valid, and explains itself when it is not. */
export function Whole({ label, value, min, max, onChange }: { label: string; value: number; min: number; max: number; onChange: (n: number) => void }) {
  const [typed, setTyped] = useState<string | null>(null);
  const shown = typed ?? String(value);
  const valid = /^\d{1,12}$/.test(shown) && Number(shown) >= min && Number(shown) <= max;
  return (
    <Field label={label} error={valid ? undefined : `Enter a whole number from ${min} to ${max}. ${value} stays in use.`}>
      {(id) => (
        <input id={id} type="number" inputMode="numeric" min={min} max={max} value={shown} aria-invalid={!valid} aria-describedby={valid ? undefined : `${id}-error`}
          onChange={(e) => {
            const next = e.target.value;
            setTyped(next);
            if (/^\d{1,12}$/.test(next) && Number(next) >= min && Number(next) <= max) onChange(Number(next));
          }}
          onBlur={() => valid && setTyped(null)} />
      )}
    </Field>
  );
}

export function Segments<T extends string>({ label, value, options, onChange }: { label: string; value: T; options: readonly { value: T; label: string; disabled?: boolean }[]; onChange: (v: T) => void }) {
  const name = useId();
  return (
    <div className="segments" role="radiogroup" aria-label={label}>
      {options.map((o) => (
        <label key={o.value}>
          <input type="radio" name={name} value={o.value} checked={o.value === value} disabled={o.disabled} onChange={() => onChange(o.value)} />
          {o.label}
        </label>
      ))}
    </div>
  );
}

export function Notice({ title, children, tone, actions, alert }: { title: string; children?: ReactNode; tone?: 'warn' | 'bad'; actions?: ReactNode; alert?: boolean }) {
  return (
    <div className={`notice ${tone ? `${tone}-edge` : ''}`} role={alert ? 'alert' : undefined}>
      <strong>{title}</strong>
      {children && <div>{children}</div>}
      {actions && <div className="actions">{actions}</div>}
    </div>
  );
}

const NEXT: Record<string, string> = {
  offline: 'Check the connection, then try again. Everything already on this page keeps working.',
  not_loaded: 'Check the connection, then start the engine again.',
  version_mismatch: 'Reload the page. If this stays, the site mixes files from two builds and has to be published again.',
  damaged_data: 'Try again. If this stays, the site was published incompletely.',
  not_found: 'The rest of the page still works.',
  damaged_archive: 'Export the archive again and choose the new file. The previous recording is unchanged.',
  nothing_recorded: 'Create one with tools/bf export. The previous recording is unchanged.',
  worker_failed: 'Start the engine again. Settings are kept; sessions are generated again from their seeds.',
  module_failed: 'Start the engine again. Settings are kept; sessions are generated again from their seeds.',
  insufficient_memory: 'Choose a session with a smaller id or price range, or a layout with a compact index.',
  answer_too_large: 'Ask for less depth or a shorter range.',
  busy: 'Wait for the running request, then try again.',
};

export function Failed({ failure, what, retry, retryLabel = 'Try again' }: { failure: Failure; what: string; retry?: (() => void) | undefined; retryLabel?: string }) {
  return (
    <Notice alert tone="bad" title={what} actions={retry && <button onClick={retry}>{retryLabel}</button>}>
      <p>Reason: {failure.message}. {NEXT[failure.code] ?? 'Try again, or change the settings above.'}</p>
      <p className="fine muted">Code <code>{failure.code}</code></p>
    </Notice>
  );
}

/** Renders loaded data. The previous content stays while newer data loads. */
export function Ready<T>({ from, what, children, height = 160 }: { from: Loaded<T>; what: string; children: (data: T) => ReactNode; height?: number }) {
  if (from.failure) return <Failed failure={from.failure} what={`${what} is unavailable`} retry={from.retry} />;
  if (from.data === null) return <div style={{ minHeight: height }} aria-busy="true"><p className="muted small">Loading: {what.toLowerCase()}…</p></div>;
  return <>{children(from.data)}</>;
}

export function Provenance({ source, children }: { source: Source; children?: ReactNode }) {
  return (
    <p className="source">
      {children && <>{children} </>}
      Recorded {date(source.recorded_utc)}, commit <code>{source.commit}</code>. <code>{source.command}</code>, <code>{source.file}</code>
    </p>
  );
}

export function Scroll({ label, children }: { label: string; children: ReactNode }) {
  return <div className="scroll" role="region" aria-label={label} tabIndex={0}>{children}</div>;
}

export function Facts({ rows }: { rows: readonly (readonly [string, ReactNode])[] }) {
  return <dl className="facts">{rows.map(([k, v]) => <Pair key={k} k={k} v={v} />)}</dl>;
}
const Pair = ({ k, v }: { k: string; v: ReactNode }) => (<><dt>{k}</dt><dd>{v}</dd></>);

const VERDICTS: Record<string, string> = { VERIFIED: '● verified', PARTIAL: '◐ partial', NOT_STARTED: '○ not started', BLOCKED: '✕ blocked', MET: '● met', MISSED: '✕ missed', INCONCLUSIVE: '◐ inconclusive', PASS: '● passed' };
export const verdict = (status: string): string => VERDICTS[status] ?? words(status);
export const Verdict = ({ of }: { of: string }) => <span className={of === 'MISSED' || of === 'BLOCKED' ? 'bad' : of === 'MET' || of === 'VERIFIED' || of === 'PASS' ? 'good' : 'warn'} style={{ whiteSpace: 'nowrap' }}>{verdict(of)}</span>;

export function Figures({ items }: { items: readonly { label: string; value: ReactNode; note?: ReactNode }[] }) {
  return <dl className="figures">{items.map((x) => <div key={x.label}><dt>{x.label}</dt><dd>{x.value}{x.note && <small>{x.note}</small>}</dd></div>)}</dl>;
}

/** Leads to the sections of a long screen. Buttons, because the address already names the screen. */
export function Contents({ items }: { items: readonly (readonly [string, string])[] }) {
  return (
    <nav className="contents" aria-label="On this screen">
      {items.map(([id, name]) => <button key={id} className="plain" onClick={() => {
        const heading = document.getElementById(id);
        if (!heading) return;
        heading.tabIndex = -1;
        heading.focus({ preventScroll: true });
        heading.scrollIntoView({ block: 'start' });
      }}>{name}</button>)}
    </nav>
  );
}

export const AsideContext = createContext<HTMLElement | null>(null);
/** Details of the current selection, shown beside the page or below it on small screens. */
export function Inspector({ children }: { children: ReactNode }) {
  const target = useContext(AsideContext);
  return target && createPortal(children, target);
}

/** Announces a sentence, at most once a second, so playback does not flood a screen reader. */
export function Announce({ children }: { children: string }) {
  const [spoken, setSpoken] = useState('');
  const last = useRef(0);
  useEffect(() => {
    const wait = Math.max(0, 1000 - (performance.now() - last.current));
    const timer = setTimeout(() => {
      last.current = performance.now();
      setSpoken(children);
    }, wait);
    return () => clearTimeout(timer);
  }, [children]);
  return <p className="hidden" aria-live="polite">{spoken}</p>;
}

/** Every row stays reachable, and only the visible ones exist in the page. */
export function VirtualList({ count, selected, label, row, onSelect }: { count: number; selected: number; label: string; row: (index: number) => ReactNode; onSelect: (index: number) => void }) {
  const HEIGHT = 44;
  const [top, setTop] = useState(0);
  const box = useRef<HTMLDivElement>(null);
  const focusing = useRef(false);
  useEffect(() => {
    const e = box.current;
    if (!e || selected < 0) return;
    const y = selected * HEIGHT;
    if (y < e.scrollTop || y + HEIGHT > e.scrollTop + e.clientHeight) e.scrollTop = Math.max(0, y - e.clientHeight / 2);
  }, [selected, count]);
  useEffect(() => {
    if (!focusing.current) return;
    const target = box.current?.querySelector<HTMLElement>('[aria-current="true"]');
    if (target) {
      focusing.current = false;
      target.focus({ preventScroll: true });
    }
  });
  const first = Math.max(0, Math.floor(top / HEIGHT) - 4);
  const rows = Array.from({ length: Math.max(0, Math.min(count - first, 18)) }, (_, i) => first + i);
  return (
    <div className="list" ref={box} role="group" aria-label={`${label}, ${count.toLocaleString('en-GB')} rows. Up and down arrows move one row.`} onScroll={(e) => setTop(e.currentTarget.scrollTop)}
      onKeyDown={(e) => {
        const by = { ArrowDown: 1, ArrowUp: -1, PageDown: 8, PageUp: -8 }[e.key];
        if (!by) return;
        e.preventDefault();
        focusing.current = true;
        onSelect(Math.max(0, Math.min(count - 1, selected + by)));
      }}>
      <div style={{ height: count * HEIGHT }} />
      {rows.map((i) => (
        <button key={i} style={{ top: i * HEIGHT }} tabIndex={i === selected || (selected < first && i === first) ? 0 : -1} aria-current={i === selected} onClick={() => onSelect(i)}>{row(i)}</button>
      ))}
    </div>
  );
}

export function save(content: Blob, name: string): void {
  const url = URL.createObjectURL(content);
  const a = Object.assign(document.createElement('a'), { href: url, download: name });
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 10_000);
}
export const Meter = ({ value, label }: { value: number; label: string }) => (
  <div className="track"><div className="meter" role="progressbar" aria-label={label} aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round(value * 100)}><div style={{ width: `${value * 100}%` }} /></div></div>
);
