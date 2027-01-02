// The page's own bookkeeping, as plain data: which frequency a waterfall row
// holds after the receiver has moved (web/lib/waterfall.js), a log longer than
// the server sends and the row picked in it (web/lib/log.js), and text that
// stays text on its way into a table (web/lib/table.js).
import { appendFileSync, readFileSync } from 'node:fs';
import vm from 'node:vm';

const page = vm.createContext({ Float32Array, performance });
for (const name of ['format', 'waterfall', 'table', 'log'])
  vm.runInContext(readFileSync(new URL(`../web/lib/${name}.js`,
                                       import.meta.url), 'utf8'), page);
const { createWaterfall, waterfallPush, waterfallBinAt,
        waterfallDrawRowWindow, logMerge, createLog, cell, labelRow, renderRows,
        markerPill } = page;

let checks = 0, failures = 0;
function is(name, got, want) {
  checks++;
  const a = JSON.stringify(got), b = JSON.stringify(want);
  if (a === b) return;
  failures++;
  console.log(`    FAIL  ${name}: got ${a}, wanted ${b}`);
}

// Four bins over 100-104 MHz, then the receiver moves up by two.
const wf = createWaterfall();
const first = waterfallPush(wf, [-90, -80, -70, -60], 1000, 100e6, 104e6);
const moved = waterfallPush(wf, [-71, -61, -51, -41], 1100, 102e6, 106e6);
is('a retune keeps the rows', wf.rows.length, 2);
is('the old row still knows 102.5 MHz', first[waterfallBinAt(first, 102.5e6)], -70);
is('the new one has its own reading there',
   moved[waterfallBinAt(moved, 102.5e6)], -71);
is('the old row never heard 105 MHz', waterfallBinAt(first, 105e6), -1);
is('nor the new one 101', waterfallBinAt(moved, 101e6), -1);
is('a row has its lower edge', waterfallBinAt(first, 100e6), 0);
is('and not its upper one', waterfallBinAt(first, 104e6), -1);

// Drawn over 102-106 MHz: the half both cover, then background.
const seen = [];
waterfallDrawRowWindow({
  createImageData: (w) => ({ data: new Uint8ClampedArray(4 * w) }),
  putImageData: (img) => seen.push(...img.data),
}, { x: 0, y: 0, width: 4, height: 1 }, 0, first, 102e6, 106e6, -100, 0);
const pixel = (i) => seen.slice(4 * i, 4 * i + 3);
is('the shared half is drawn at its own level', pixel(0)[0], 20 + 220 * 0.3);
is('one bin along', pixel(1)[0], 20 + 220 * 0.4);
is('the rest is background', [pixel(2), pixel(3)], [[10, 15, 22], [10, 15, 22]]);

// What does end the history.
waterfallPush(wf, [-1, -1, -1, -1], 1200, 102e6, 104e6);
is('another sample rate starts again', wf.rows.length, 1);
waterfallPush(wf, [-1, -1, -1, -1], 1300, 102e6, 104e6);
is('a row at the same rate adds to it', wf.rows.length, 2);
waterfallPush(wf, [-1, -1, -1, -1], 9000, 102e6, 104e6);
is('a gap starts again', wf.rows.length, 1);

// The log. Rows are (time, text), newest first.
const row = (time, text) => ({ time, text });
const same = (a, b) => a.time === b.time && a.text === b.text;
const texts = (list) => list.map((r) => r.text).join('');
let kept = logMerge([], [row(3, 'c'), row(2, 'b'), row(1, 'a')], same, 6);
is('an empty log takes what is sent', texts(kept), 'cba');
const b = kept[1];
is('the same again changes nothing',
   logMerge(kept, [row(3, 'c'), row(2, 'b'), row(1, 'a')], same, 6) === kept, true);
kept = logMerge(kept, [row(5, 'e'), row(4, 'd'), row(3, 'c')], same, 6);
is('new rows go on top of the ones no longer sent', texts(kept), 'edcba');
is('and a kept row is still itself', kept[3] === b, true);
kept = logMerge(kept, [row(6, 'f'), row(6, 'f'), row(5, 'e')], same, 6);
is('a frame heard twice is two rows, and the oldest goes', texts(kept), 'ffedcb');
kept = logMerge(kept, [row(6, 'f'), row(6, 'f'), row(6, 'f')], same, 6);
is('and a third is a third', texts(kept), 'fffedc');
kept = logMerge(kept, [row(9, 'i'), row(8, 'h'), row(7, 'g')], same, 6);
is('more than were sent leaves a gap and keeps the rest', texts(kept), 'ihgfff');
is('a server that has started again', texts(
   logMerge(kept, [row(1, 'z')], same, 6)), 'z');
is('a log that was emptied', logMerge(kept, [], same, 6).length, 0);

// Text a station sends is text, whichever way a view asks for the cell.
const HOSTILE = '<img src=x onerror="go()">&';
const SAFE = '&lt;img src=x onerror=&quot;go()&quot;&gt;&amp;';
const tbody = { innerHTML: '' };
renderRows(tbody, [[HOSTILE, cell(HOSTILE, '#fff'), 7]]);
is('a cell is text', tbody.innerHTML, '<tr><td>' + SAFE
   + '</td><td style="color:#fff">' + SAFE + '</td><td>7</td></tr>');
renderRows(tbody, [labelRow('#111', '#222')('name', HOSTILE)]);
is('so is a value beside its label', tbody.innerHTML,
   '<tr><td style="color:#111">name</td><td style="color:#222">' + SAFE
   + '</td></tr>');
renderRows(tbody, [[cell('a', '', { html: '<b>b</b>', span: 3 })]]);
is('markup is asked for by name', tbody.innerHTML,
   '<tr><td colspan="3">a<b>b</b></td></tr>');
is('a pill over the waterfall is text', markerPill(50, HOSTILE, '#fff')
   .endsWith('>' + SAFE + '</div>'), true);
// A click spans two messages, so the row it began on has to still be there.
let built = 0;
const counted = { set innerHTML(text) { built++; } };
renderRows(counted, [['a']]);
renderRows(counted, [['a']]);
is('the same rows again are not rebuilt', built, 1);
renderRows(counted, [['b']]);
is('other rows are', built, 2);

// A log with a row picked in it, as SRD, ADS-B and TETRA each show one.
const shown = { innerHTML: '', children: [] }, dots = { innerHTML: '', children: [] };
const picks = [];
const log = createLog({
  rows: () => shown, markers: () => dots, hidden: () => false,
  chart: { markerPercent: (hz) => hz / 10, markerTop: (age) => age * 2 },
  same: (x, y) => x.at === y.at && x.hz === y.hz, time: (r) => r.at,
  cells: (r) => [r.hz, r.count],
  mark: (r) => ({ hz: r.hz, color: '#abc', title: HOSTILE }),
  picked: (r) => picks.push(r.hz),
});
const at = (when, hz, count) => ({ at: when, hz, count });
// A press and a release on the i-th row, or on what has replaced it.
const target = (i) => ({ target: { closest: () => i === null ? null
  : (shown.children[i] = shown.children[i] || {}) } });
const mark = (i) => ({ target: { closest: () => ({ dataset: { i } }) } });
const click = (i) => { shown.onmousedown(target(i)); shown.onclick(target(i)); };
log.mounted();
log.update([at(2, 433.2, 1), at(1, 433.9, 1)], 2);
click(0);
is('a row can be picked', log.selected().hz, 433.2);
log.update([at(3, 433.3, 1), at(2, 433.2, 5), at(1, 433.9, 1)], 3);
is('and stays picked when another arrives on top', log.selected().hz, 433.2);
is('with what the server says of it now', log.selected().count, 5);
is('the picked row is the lit one', shown.innerHTML.split('<tr')
   .findIndex((r) => r.includes('background')) - 1, 1);
is('a mark says what it is in text', dots.innerHTML.includes(SAFE)
   && !dots.innerHTML.includes('<img'), true);
click(1);
is('a second click lets it go', log.selected(), null);
dots.onclick(mark(1));
dots.onclick(mark(1));
is('the view hears of a row picked, not of a mark or of letting go', picks,
   [433.2]);
click(2);
log.update([at(4, 433.4, 1), at(3, 433.3, 1)], 4);
is('a picked row the server dropped is no longer picked', log.selected(), null);
is('no more rows than were sent', log.length(), 2);
log.update([at(4, 433.4, 1), at(3, 433.3, 1)], 4);
shown.onmousedown(target(1));
log.update([at(5, 433.5, 1), at(4, 433.4, 1), at(3, 433.3, 1)], 5);
shown.onclick(target(null));
is('a click is of the row it was pressed on', log.selected().hz, 433.3);
// Two marks.
dots.children = [0, 1].map((i) => ({ dataset: { i }, style: {} }));
log.update([at(5, 433.5, 1), at(4, 433.4, 1)], 6);
is('a mark is as far down as it is old',
   dots.children.map((d) => Math.round(parseFloat(d.style.top))), [2, 4]);

const label = "the page's rows and logs";
console.log(`  ${label.padEnd(56)} ${String(checks).padStart(4)} checks   ` +
            (failures ? `${failures} FAILED` : 'ok'));
if (process.env.CHECK_TALLY)
  appendFileSync(process.env.CHECK_TALLY, `${checks} ${failures}\n`);
process.exit(failures ? 1 : 0);
