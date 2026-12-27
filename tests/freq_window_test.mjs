// The arithmetic every chart's zoom and pan goes through
// (web/lib/freqwindow.js). It came from a C header with a check of its own,
// and the check follows it here: two of these decisions shipped wrong before
// anything could reach them.
import { appendFileSync, readFileSync } from 'node:fs';
import vm from 'node:vm';

const page = vm.createContext({});
vm.runInContext(readFileSync(new URL('../web/lib/freqwindow.js',
                                     import.meta.url), 'utf8'), page);
const { fwZoom, fwPanOverflow, fwReset, fwZoomed, fwHzAt, fwShow } = page;

let checks = 0, failures = 0;
function ok(name, pass, got) {
  checks++;
  if (pass) return;
  failures++;
  console.log(`    FAIL  ${name}: got ${got}`);
}
const close = (name, got, want, within) =>
  ok(`${name} (wanted ${want})`, Math.abs(got - want) <= within, got);

const MIN = 100e3, STEP = 1.6;
const make = (lower, upper, from = 0, to = 0) => ({
  dataLowerHz: lower, dataUpperHz: upper, viewLowerHz: from, viewUpperHz: to });
const full = () => { const w = make(24e6, 1766e6); fwReset(w); return w; };
const span = (w) => w.viewUpperHz - w.viewLowerHz;

// A zoom before anything was drawn starts from the whole range.
let w = make(24e6, 1766e6);
fwZoom(w, 1 / STEP, 0, false, MIN);
close('an unset window zooms from the whole range', span(w), 1742e6 / STEP, 1);
close('about its middle', (w.viewLowerHz + w.viewUpperHz) / 2, 895e6, 1);

w = full();
for (let i = 0; i < 2; i++) fwZoom(w, 1 / STEP, 0, false, MIN);
close('two steps in', span(w), 1742e6 / (STEP * STEP), 1);
for (let i = 0; i < 3; i++) fwZoom(w, STEP, 0, false, MIN);
close('out stops at the bottom of the data', w.viewLowerHz, 24e6, 1);
close('and at its top', w.viewUpperHz, 1766e6, 1);
for (let i = 0; i < 40; i++) fwZoom(w, 1 / STEP, 0, false, MIN);
close('in stops at the floor', span(w), MIN, 1);

// The anchor is what is under the pointer, and it has to stay there.
w = full();
const under = (1090e6 - w.viewLowerHz) / span(w);
for (let i = 0; i < 12; i++) fwZoom(w, 1 / STEP, 1090e6, true, MIN);
close('the anchor keeps its place on the plot',
      (1090e6 - w.viewLowerHz) / span(w), under, 1e-6);

// Panning: what the data cannot absorb is handed back, for a retune.
const pan = (from, to, fraction) => {
  const p = make(88e6, 108e6, from, to);
  return [fwPanOverflow(p, fraction, MIN), p];
};
let [over, p] = pan(94e6, 98e6, 0.5);
close('a pan with room keeps nothing back', over, 0, 1);
close('and moves', p.viewLowerHz, 96e6, 1);
[over, p] = pan(104e6, 108e6, 0.5);
close('one against the edge is all left over', over, 2e6, 1);
close('and moves nothing', p.viewLowerHz, 104e6, 1);
[over, p] = pan(103e6, 107e6, 0.5);
close('one that half fits is half left over', over, 1e6, 1);
[over, p] = pan(88e6, 92e6, -0.5);
close('downwards keeps its sign', over, -2e6, 1);
let lost = 0;
for (let from = 88e6; from < 104e6; from += 1e6)
  for (let f = -1; f <= 1; f += 0.25) {
    const [spill, q] = pan(from, from + 4e6, f);
    if (Math.abs(q.viewLowerHz - from + spill - 4e6 * f) > 1) lost++;
  }
ok('no movement is lost between the two', lost === 0, lost);

ok('no data is no zoom', !fwZoomed(make(0, 0)), 'zoomed');
ok('nor is the whole range', !fwZoomed(full()), 'zoomed');
ok('a narrower view is', fwZoomed(make(24e6, 1766e6, 88e6, 108e6)), 'not');
ok('half a hertz short is not',
   !fwZoomed(make(947.4e6, 949.4e6, 947.4e6 + 0.25, 949.4e6 - 0.25)), 'zoomed');

w = make(88e6, 108e6, 90e6, 100e6);
close('the left edge', fwHzAt(w, 100, 500, 100), 90e6, 1);
close('the middle', fwHzAt(w, 100, 500, 350), 95e6, 1);
close('the right edge', fwHzAt(w, 100, 500, 600), 100e6, 1);
close('a plot with no width', fwHzAt(w, 100, 0, 100), 0, 0);

// A range picked by hand, from either end.
w = full();
ok('a picked range is taken', fwShow(w, 108e6, 88e6, MIN), false);
close('from its lower edge', w.viewLowerHz, 88e6, 1);
close('to its upper one', w.viewUpperHz, 108e6, 1);
fwShow(w, 1e6, 100e6, MIN);
close('past the data it stops at the data', w.viewLowerHz, 24e6, 1);
close('and keeps its other edge', w.viewUpperHz, 100e6, 1);
fwShow(w, 100e6 - 10, 100e6 + 10, MIN);
close('too narrow a pick is widened', span(w), MIN, 1);
close('about its own middle', (w.viewLowerHz + w.viewUpperHz) / 2, 100e6, 1);
ok('a range outside the data is refused', !fwShow(w, 2e9, 3e9, MIN), true);
close('and moves nothing', (w.viewLowerHz + w.viewUpperHz) / 2, 100e6, 1);

// The property the rest are cases of.
w = full();
let seed = 12345, broke = -1;
for (let i = 0; i < 4000 && broke < 0; i++) {
  seed = (Math.imul(seed, 1103515245) + 12345) >>> 0;
  const which = (seed >>> 16) % 4;
  if (which < 2) fwZoom(w, which ? STEP : 1 / STEP, 0, false, MIN);
  else fwPanOverflow(w, which === 2 ? 0.25 : -0.25, MIN);
  if (w.viewLowerHz < w.dataLowerHz - 0.5 ||
      w.viewUpperHz > w.dataUpperHz + 0.5 || span(w) < MIN - 0.5) broke = i;
}
ok('4000 random steps stay inside the data and above the floor',
   broke < 0, `step ${broke}`);

const label = "every chart's zoom and pan";
console.log(`  ${label.padEnd(56)} ${String(checks).padStart(4)} checks   ` +
            (failures ? `${failures} FAILED` : 'ok'));
if (process.env.CHECK_TALLY)
  appendFileSync(process.env.CHECK_TALLY, `${checks} ${failures}\n`);
process.exit(failures ? 1 : 0);
