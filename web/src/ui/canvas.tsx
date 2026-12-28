import { useEffect, useRef } from 'react';
import { Store, useStore } from '../lib/store';
import { useWidth } from './kit';

export type Ink = (name: 'canvas' | 'panel' | 'raised' | 'text' | 'muted' | 'rule' | 'good' | 'warn' | 'bad' | 'link' | 's1' | 's2' | 's3' | 's4' | 'heat') => string;

const theme = new Store({ version: 0 });
const changed = (): void => theme.set({ version: theme.get().version + 1 });
new MutationObserver(changed).observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
matchMedia('(prefers-color-scheme: light)').addEventListener('change', changed);

/** Milliseconds from new data to its drawing on the screen, newest last. */
export const drawDelays: number[] = [];

export type Draw = (g: CanvasRenderingContext2D, width: number, height: number, ink: Ink) => void;

/** Draws once per animation frame, however often its data changes. `draw` must be stable between changes. */
export function Drawing({ draw, height, label, onPick }: { draw: Draw; height: number; label: string; onPick?: (x: number, y: number, width: number) => void }) {
  const [attach, width] = useWidth();
  const canvas = useRef<HTMLCanvasElement>(null);
  const version = useStore(theme, (t) => t.version);
  useEffect(() => {
    if (width === 0) return;
    const asked = performance.now();
    const frame = requestAnimationFrame(() => {
      const c = canvas.current;
      const g = c?.getContext('2d');
      if (!c || !g) return;
      const density = Math.min(devicePixelRatio, 2);
      if (c.width !== Math.round(width * density) || c.height !== Math.round(height * density)) {
        c.width = Math.round(width * density);
        c.height = Math.round(height * density);
      }
      const style = getComputedStyle(document.documentElement);
      const cache = new Map<string, string>();
      const ink: Ink = (name) => {
        let v = cache.get(name);
        if (v === undefined) cache.set(name, (v = style.getPropertyValue(`--${name}`).trim()));
        return v;
      };
      g.setTransform(density, 0, 0, density, 0, 0);
      g.clearRect(0, 0, width, height);
      g.font = `12px ${style.getPropertyValue('--sans')}`;
      g.textBaseline = 'middle';
      draw(g, width, height, ink);
      if (drawDelays.push(performance.now() - asked) > 2000) drawDelays.shift();
    });
    return () => cancelAnimationFrame(frame);
  }, [draw, width, height, version]);
  return (
    <div ref={attach} style={{ height }}>
      <canvas ref={canvas} role="img" aria-label={label} style={{ height, cursor: onPick ? 'pointer' : undefined }}
        onClick={(e) => { const r = e.currentTarget.getBoundingClientRect(); onPick?.(e.clientX - r.left, e.clientY - r.top, r.width); }} />
    </div>
  );
}

/** Diagonal lines, so a state is recognizable without its colour. */
export function hatch(g: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, colour: string, gap = 6): void {
  g.save();
  g.beginPath();
  g.rect(x, y, w, h);
  g.clip();
  g.strokeStyle = colour;
  g.lineWidth = 1.5;
  g.beginPath();
  for (let i = Math.floor((x - h) / gap) * gap; i < x + w; i += gap) {
    g.moveTo(i, y + h);
    g.lineTo(i + h, y);
  }
  g.stroke();
  g.restore();
}
