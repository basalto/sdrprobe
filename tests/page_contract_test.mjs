// What a view reads of a state message, against what the message says. A field
// goes through a view model, its builder, a line of viewer_message.c and a
// view, and nothing ties the last two together: TETRA's fixed symbols were
// measured, filled in and checked, and never sent (`.scratch/deepening/` 31).
//
// Both are read out of the source and not out of one message, because what one
// message holds depends on what was being heard.
import { appendFileSync, readFileSync, readdirSync } from 'node:fs';

const at = (name) => new URL(`../${name}`, import.meta.url);
const text = (name) => readFileSync(at(name), 'utf8');

// Each state message, the file that draws it, and what that calls it.
const DRAWN = {
  receiver_state: ['web/viewer.js', 'state'],
  link_health: ['web/viewer.js', 'h'],
  survey_state: ['web/views/survey.js', 'state'],
  fm_state: ['web/views/fm.js', 's'],
  gsm_state: ['web/views/gsm.js', 's'],
  adsb_state: ['web/views/adsb.js', 's'],
  tetra_state: ['web/views/tetra.js', 's'],
  srd_state: ['web/views/srd.js', 's'],
  lte_state: ['web/views/lte.js', 's'],
  nr_state: ['web/views/nr.js', 's'],
  wifi_state: ['web/views/wifi.js', 's'],
  wifi_log: ['web/views/wifi.js', 'l'],
  settings_state: ['web/views/settings.js', 's'],
  cal_state: ['web/views/calibration.js', 's'],
  gps_state: ['web/views/gps.js', 's'],
  gps_position: ['web/views/gps.js', 'p'],
};

let checks = 0, failures = 0;
function ok(name, good) {
  checks++;
  if (good) return;
  failures++;
  console.log(`    FAIL  ${name}`);
}

const bare = (source) => source.replace(/\/\*[\s\S]*?\*\//g, '')
  .replace(/^\s*\/\/.*$/gm, '');

// Every function of viewer_message.c, and the keys it writes with the ones it
// calls.
// link_health is the link's own, in viewer_link.c.
const writer = bare(text('src/server/viewer_message.c')) + '\n'
  + bare(text('src/server/viewer_link.c'))
    .replace('health_message(', 'link_health(').replaceAll('(&w, ', '(w, ');
const bodies = new Map();
for (const m of writer.matchAll(/^(?:static )?\w[\w *]*?\b(\w+)\([^;{]*\)\s*\{\n([\s\S]*?)^\}/gm))
  bodies.set(m[1], m[2]);
function keysOf(name, seen = new Set()) {
  if (seen.has(name) || !bodies.has(name)) return new Set();
  seen.add(name);
  const body = bodies.get(name);
  const keys = new Set([...body.matchAll(/\(w, "(\w+)"/g)].map((m) => m[1]));
  for (const m of body.matchAll(/\b(\w+)\(/g))
    for (const key of keysOf(m[1], seen)) keys.add(key);
  return keys;
}

const everything = [...readdirSync(at('web/views')).map((n) => 'web/views/' + n),
  ...readdirSync(at('web/lib')).map((n) => 'web/lib/' + n),
  'web/viewer.js', 'web/wire.js'].map((n) => [n, bare(text(n))]);
const readAnywhere = (key, source) =>
  new RegExp(`[.?]${key}\\b|'${key}'|\\b${key}:|[{,] ?${key} ?[,}]`).test(source);

for (const [message, [file, name]] of Object.entries(DRAWN)) {
  const sent = keysOf(message);
  ok(`${message} was found in the server`, sent.size > 4);
  const source = bare(text(file));
  const read = new Set([...source.matchAll(
    new RegExp(`(?<![\\w.])${name}\\.(\\w+)`, 'g'))].map((m) => m[1]));
  ok(`${file} reads ${message}`, read.size > 1);
  for (const key of read)
    ok(`${file} reads ${name}.${key}, which ${message} does not say`,
       key === 'type' || sent.has(key));
  // The receiver's is for every view.
  const readers = message === 'receiver_state' ? everything
    : everything.filter(([n]) => n === file || n.startsWith('web/lib/'));
  // scripts/viewer_client.py tells a message's age by its time.
  for (const key of sent)
    ok(`${message} says ${key}, which nothing reads`,
       key === 'timestamp_ms' ||
       readers.some(([, s]) => readAnywhere(key, s)));
}

const label = 'what the page reads is what is sent';
console.log(`  ${label.padEnd(56)} ${String(checks).padStart(4)} checks   ` +
            (failures ? `${failures} FAILED` : 'ok'));
if (process.env.CHECK_TALLY)
  appendFileSync(process.env.CHECK_TALLY, `${checks} ${failures}\n`);
process.exit(failures ? 1 : 0);
