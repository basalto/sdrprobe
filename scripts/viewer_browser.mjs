// A real browser on the real page: what check-web-layout measures and
// `make screens` photographs. Starts a `./sdrprobe web --no-browser` and a
// headless Chromium, and stops both however the caller ends.
//
// Over the DevTools protocol with Node's own `fetch` and `WebSocket`: no npm,
// the constraint `web/` itself is under.

import { spawn } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

/* ------------------------------------------------------------------ */
/* CDP, in as much of it as this needs.                                 */
/* ------------------------------------------------------------------ */

// Whether anything already answers on the debug port. A browser left over
// from an earlier run answers exactly like the one this run is about to
// start, and attaching to it is how a check comes to measure a page from
// ten minutes ago -- reporting a failure that is really a stale tab, or,
// worse, a pass.
async function debugPortBusy(port) {
  try {
    await fetch(`http://127.0.0.1:${port}/json/version`,
                { signal: AbortSignal.timeout(500) });
    return true;
  } catch { return false; }
}

// The page target, and it must be *ours*: the URL has to be the server this
// run started. Without that check a stale browser on the same port is
// indistinguishable from the one just launched, which cost a debugging
// session -- every assertion failed with "Cannot read properties of null"
// because the page being measured was some earlier run's.
async function pageTarget(port, wantUrl) {
  for (let i = 0; i < 80; i++) {
    try {
      const list = await (await fetch(`http://127.0.0.1:${port}/json`)).json();
      const page = list.find((t) => t.type === 'page' &&
                                    t.webSocketDebuggerUrl &&
                                    t.url && t.url.startsWith(wantUrl));
      if (page) return page.webSocketDebuggerUrl;
    } catch { /* not listening yet */ }
    await sleep(250);
  }
  throw new Error(`chromium never exposed a page at ${wantUrl} on the `
                  + `debug port ${port}`);
}

function connect(url) {
  const ws = new WebSocket(url);
  const pending = new Map();
  let nextId = 1;
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); }
  };
  const ready = new Promise((r) => { ws.onopen = r; });
  return {
    ready, ws,
    send(method, params = {}) {
      const id = nextId++;
      return new Promise((res) => {
        pending.set(id, res);
        ws.send(JSON.stringify({ id, method, params }));
      });
    },
  };
}

// Every child, killed however this run ends. Killing them at the
// bottom of a run would miss a throw -- so a failing run leaked its
// browser, and the leaked browser then held the debug port and failed the
// *next* run for a different reason. A check that leaks state and then
// fails on its own leak is worse than no check.
let children = [], profiles = [];
export function stopChildren() {
  // Each leads a group of its own, so Chromium's helpers go with it.
  for (const child of children)
    try { process.kill(-child.pid, 'SIGKILL'); } catch { /* gone */ }
  for (const dir of profiles)
    try { rmSync(dir, { recursive: true, force: true, maxRetries: 10 }); }
    catch { /* a few files in the temporary folder */ }
  children = []; profiles = [];
}
process.on('exit', stopChildren);
for (const sig of ['SIGINT', 'SIGTERM', 'SIGHUP'])
  process.on(sig, () => { stopChildren(); process.exit(1); });

// `serve` is what the server is started with after `web --no-browser`.
export async function openViewer({ serve: serveArgs, size, servePort,
                                   debugPort }) {
  const url = `http://127.0.0.1:${servePort}/`;

  if (await debugPortBusy(debugPort))
    throw new Error(`something already answers on debug port ${debugPort} `
                    + `-- a chromium left by an earlier run, most likely. `
                    + `Kill it, or pass --debug-port.`);
  children.push(spawn('./sdrprobe', ['web', '--no-browser', ...serveArgs,
                                     '--serve-port', String(servePort)],
                      { stdio: 'ignore', detached: true }));
  // A capture is up at once; a receiver may take ten seconds to open.
  const deadline = Date.now() + 20000;
  for (;;) {
    if (await fetch(url).then(() => true, () => false)) break;
    if (Date.now() > deadline)
      throw new Error('the server did not answer within 20 s');
    await sleep(250);
  }
  // A profile of its own, or a second browser hands its page to the first.
  const profile = mkdtempSync(join(tmpdir(), 'sdrprobe-browser-'));
  profiles.push(profile);
  children.push(spawn('chromium', [
    '--headless=new', `--user-data-dir=${profile}`, '--no-first-run', `--remote-debugging-port=${debugPort}`,
    `--window-size=${size.w},${size.h}`,
    '--no-sandbox', '--disable-gpu', url,
    // What it leaves in the temporary folder when killed goes with the profile.
  ], { stdio: 'ignore', detached: true,
       env: { ...process.env, TMPDIR: profile } }));

  const cdp = connect(await pageTarget(debugPort, url));
  await cdp.ready;
  await cdp.send('Runtime.enable');
  await cdp.send('Page.enable');
  const evaluate = async (expression) => {
    const r = await cdp.send('Runtime.evaluate',
                             { expression, returnByValue: true, awaitPromise: true });
    if (r.result && r.result.exceptionDetails)
      throw new Error(JSON.stringify(r.result.exceptionDetails));
    return r.result.result.value;
  };
  // Up once the server's first messages are drawn, its counts the last of them.
  const up = `typeof sent === 'number' && sent > 0
              && document.getElementById('health').innerHTML !== ''`;
  for (let i = 0; !await evaluate(up); i++) {
    if (i === 300) throw new Error('the page heard nothing in 30 s');
    await sleep(100);
  }
  return { cdp, evaluate };
}
