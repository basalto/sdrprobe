// The browser page's own layout, measured in a real browser.
//
// Ticket 11 (`.scratch/web-visualization/issues/11-*`) is the "why":
// `CLAUDE.md` says a change that draws is not finished until somebody has
// looked at it, and the browser page -- a tab bar, panels, charts,
// tables -- had no check at all.
//
// Two things were tried before this and neither closed it. A Node DOM shim
// runs the real page against a real server and asserts what it *decided*,
// which is exactly right for behaviour and structurally blind to layout:
// scrolling, stacking and overlap are properties of a layout engine, and a
// shim has none. A headless `--screenshot` produces a PNG in which the
// canvas drew and every JSON-driven value is blank -- ticket 11's own
// finding, and worse than no recipe, because a reviewer diffing two blank
// PNGs sees no difference.
//
// This is the third thing: drive a real browser over the DevTools protocol
// and ask the page about itself. Real layout, so overflow and geometry are
// answerable; the live DOM rather than a picture of it, so text that did
// not render cannot hide behind a canvas that did. For a picture to look at,
// `make screens` (scripts/screens.mjs) drives the same browser.
//
// No Playwright, no MCP, no npm. Node's own `fetch` and `WebSocket` reach
// CDP, which needs two methods here: find a page target, and evaluate an
// expression in it. `web/` is under a standing no-framework, no-CDN,
// no-npm constraint (ticket 01, restated by 13 and 14); its test harness
// pulling in a browser automation stack and a second managed Chromium
// would be that constraint held everywhere except where it is checked.
//
// Usage:
//   node scripts/web_layout.mjs [--sizes WxH,WxH]
//
// Starts its own `./sdrprobe web --no-browser` over a capture and its own headless
// Chromium, and stops both. Nothing here needs a receiver.

import { PLANT_GPS } from './gps_planted.mjs';
import { PLANT_WIFI } from './wifi_planted.mjs';
import { appendFileSync } from 'node:fs';
import { openViewer, sleep, stopChildren } from './viewer_browser.mjs';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 && args[i + 1] ? args[i + 1] : fallback;
};

const SIZES = opt('--sizes', '1400x900').split(',').map((s) => {
  const [w, h] = s.split('x').map(Number);
  return { w, h };
});
const SERVE_PORT = Number(opt('--serve-port', 8930));
const DEBUG_PORT = Number(opt('--debug-port', 9331));

let pass = 0, fail = 0;
const ok = (name, cond, extra = '') => {
  if (cond) { pass++; } else { fail++; console.log(`    FAIL  ${name} ${extra}`); }
};

/* ------------------------------------------------------------------ */
/* What the page is asked about itself.                                 */
/* ------------------------------------------------------------------ */

// Everything read here is read through the DOM the page itself wrote --
// never a script-internal variable, which in a browser's inline <script>
// is not a property of anything reachable from outside it.
const MEASURE = `(() => {
  const d = document.documentElement;
  const q = (id) => document.getElementById(id);
  const box = (el) => {
    const r = el.getBoundingClientRect();
    return { w: Math.round(r.width), h: Math.round(r.height),
             top: Math.round(r.top), bottom: Math.round(r.bottom) };
  };
  const panel = document.querySelector('#panels > div:not([hidden])');
  const panelH = panel ? Math.round(panel.getBoundingClientRect().height) : 0;
  // The tallest *scrollable* block, which for a log-led view is the thing a
  // reader is watching -- the equivalent of a chart for a chart-led one.
  const scrollers = panel
    ? [...panel.querySelectorAll('div')]
        .filter((d) => /auto|scroll/.test(getComputedStyle(d).overflowY))
        .map((d) => Math.round(d.getBoundingClientRect().height))
    : [];
  const canvases = [...document.querySelectorAll('#panels > div:not([hidden]) canvas')]
    .filter((c) => c.getBoundingClientRect().width > 0)
    .map((c) => ({ id: c.id, storeW: c.width, storeH: c.height,
                   boxW: Math.round(c.getBoundingClientRect().width),
                   boxH: Math.round(c.getBoundingClientRect().height) }));
  const shown = [...document.querySelectorAll('#panels > div')]
    .filter((p) => getComputedStyle(p).display !== 'none');
  const signalRows = q('fm-signal-rows');
  const row = signalRows ? signalRows.closest('div[style*="display:flex"]') : null;
  return {
    scrollHeight: d.scrollHeight, clientHeight: d.clientHeight,
    panelH, tallestScroller: Math.max(0, ...scrollers),
    scrollbar: window.innerWidth - d.clientWidth,
    shownPanels: shown.length,
    canvases,
    infoPanels: row ? [...row.children].map(box) : [],
    text: {
      reading: (q('fm-reading') || {}).textContent || '',
      axis: (q('fm-axis') || {}).textContent || '',
      signalRowCount: signalRows ? (signalRows.innerHTML.match(/<tr>/g) || []).length : 0,
      stationRows: (q('fm-station-rows') || {}).innerHTML || '',
      health: (q('health') || {}).innerHTML || '',
    },
  };
})()`;

/* ------------------------------------------------------------------ */

async function run() {
  const { cdp, evaluate } = await openViewer({
    // Long enough for the worst case, which is not the obvious one: the FM
    // tab polls up to 30 s for the station's name, and the server must not
    // exit before the last tab is reached -- the page would then show a
    // correct layout with every field "awaiting".
    serve: ['--file', 'testfiles/fm_rds_tsf.bin', '--sample-rate', '2048000',
            '--frequency', '89.5M',
            '--duration', String(60 + SIZES.length * 35)],
    size: SIZES[0], servePort: SERVE_PORT, debugPort: DEBUG_PORT,
  });

  const settled = async () => {
    const deadline = Date.now() + 5000;
    for (;;) {
      if (await evaluate('pendingScreen === null')) return true;
      if (Date.now() > deadline) return false;
      await sleep(100);
    }
  };

  for (const size of SIZES) {
    // Resizing through CDP rather than relaunching: the page's own resize
    // handling is part of what is under test.
    await cdp.send('Emulation.setDeviceMetricsOverride',
                   { width: size.w, height: size.h, deviceScaleFactor: 1, mobile: false });
    await sleep(600);

    // GSM is visited over an FM capture, so its readouts say "idle" and
    // "none" -- which is the point: a view has to lay out correctly before
    // it has anything to show, and that is the state a reader meets first.
    for (const tab of ['scope', 'survey', 'fm', 'gsm', 'adsb', 'tetra', 'srd',
                     'lte', 'nr', 'settings', 'calibration']) {
      await evaluate(`document.getElementById('tab-${tab}').click(); true`);
      /*
       * Wait for the panel to actually be the one showing, rather than
       * sleeping and hoping -- the same fix, for the same reason, as the
       * TSF wait below.
       *
       * A click shows the panel at once and sends `view <name>`; a
       * `receiver_state` already in flight still names the *old* screen,
       * and `handleState()` switches back to it before the next state
       * corrects it. A flat 1200 ms wait rode through that about one run
       * in four, and the assertions then measured the Scope's canvases
       * while every message said "survey" -- including
       * `exactly one view panel is laid out`, which was true of the wrong
       * panel. A check that measures the wrong screen and passes is worse
       * than one that fails.
       */
      {
        const deadline = Date.now() + 8000;
        for (;;) {
          const shown = await evaluate(
            `(document.querySelector('#panels > div:not([hidden])')||{}).id || ''`);
          if (shown === `panel-${tab}` || Date.now() > deadline) break;
          await sleep(100);
        }
      }
      await sleep(900);
      ok(`${size.w}x${size.h} ${tab}: the panel that is up is the one asked for`,
         (await evaluate(
            `(document.querySelector('#panels > div:not([hidden])')||{}).id || ''`))
             === `panel-${tab}`);
      /*
       * And the *server* agrees, which the panel alone cannot say: a click
       * shows the panel at once whatever comes back. The overlays never
       * closed, so after Calibration every tab looked right in the page
       * while the server stayed on the overlay and ran no decoder
       * (web-visualization/18). `pendingScreen` clears only when
       * `receiver_state` names the screen asked for.
       */
      ok(`${size.w}x${size.h} ${tab}: and the server is on it too`,
         await settled());
      /*
       * On FM, wait for the decode to actually name the station rather than
       * sleeping a fixed span and hoping. A programme service name is four
       * segments seen whole twice, the capture is three seconds long and
       * loops, and how many loops that takes varies -- a flat 7 s wait
       * failed roughly one run in six, which in a gated check is worse than
       * the fault it was looking for.
       */
      if (tab === 'fm') {
        const deadline = Date.now() + 30000;
        for (;;) {
          const named = await evaluate(
            `/TSF/.test((document.getElementById('fm-station-rows')||{}).innerHTML || '')`);
          if (named || Date.now() > deadline) break;
          await sleep(500);
        }
        /*
         * And let the page settle before measuring it.
         *
         * The poll breaks the instant the name appears, which is the same
         * instant the Station panel gains rows -- so the panels row grows,
         * the waterfall above it loses four pixels, and a measurement taken
         * in that tick catches the canvas before its `ResizeObserver` has
         * re-fitted. That read as `store 177 vs box 181` about two runs in
         * five and looked exactly like a layout bug. A frame of stretched
         * canvas after a DOM change is what every page does; demanding it be
         * correct within the same tick is measuring the harness.
         */
      }
      /*
       * Settle, immediately before measuring and for every tab.
       *
       * A view's readouts change *shape* as state arrives -- GSM's BCCH
       * line is an empty div until a broadcast block is read, FM's Station
       * panel gains rows when the name appears -- so the panel resizes and
       * the canvases above it are re-fitted a frame later. Measured in that
       * tick, two of GSM's came out 68 and 22 pixels short of their boxes.
       *
       * It belongs *here* rather than after the name poll below, which is
       * where it first went: the poll is only one of the things that moves
       * the layout, and the measurement is the thing that must not race.
       * A frame of stretched canvas after a DOM change is what every page
       * does; demanding it be correct within the same tick is measuring the
       * harness.
       */
      await sleep(400);
      const m = await evaluate(MEASURE);
      const at = `${size.w}x${size.h} ${tab}`;

      ok(`${at}: does not scroll`, m.scrollHeight <= m.clientHeight,
         `scrollHeight ${m.scrollHeight} > clientHeight ${m.clientHeight}`);
      ok(`${at}: no scrollbar`, m.scrollbar === 0, String(m.scrollbar));
      // The fault that made all three view panels stack down the page: an
      // author `display` beats the `hidden` attribute's own UA rule.
      ok(`${at}: exactly one view panel is laid out`, m.shownPanels === 1,
         String(m.shownPanels));
      /*
       * **And not every view shows a measurement.** Settings is a form: no
       * canvas, and a panel sized to its content rather than to the
       * viewport, because a page of controls stretched to fill 900 px is
       * worse than one that stops. The three properties below are about a
       * view whose job is to *show* something, so a form is held to a
       * different rule -- that its controls are all reachable, which the
       * scroll assertions above already cover for it.
       *
       * Asserting every view is chart-led was wrong twice now: once for
       * ADS-B, whose substance is a table, and once here. The list is kept
       * rather than inferred from `m.canvases.length` so that a view that
       * *should* have a chart and lost it still fails.
       */
      const isForm = tab === 'settings' || tab === 'calibration';

      if (!isForm)
        ok(`${at}: has a canvas`, m.canvases.length > 0);
      // A form on a short page scrolls inside its own panel, so every control
      // can be brought into view. Not scrolling is not enough: the page clips.
      if (isForm) {
        const lost = await evaluate(`[...document.querySelectorAll(
          '#panel-${tab} button, #panel-${tab} input')]
          .filter((c)=>c.offsetParent).filter((c)=>{
            c.scrollIntoView({block:'nearest'});
            const r=c.getBoundingClientRect(), h=document
              .getElementById('panel-${tab}').getBoundingClientRect();
            return r.top<h.top-1||r.bottom>h.bottom+1; })
          .map((c)=>c.id).join()`);
        ok(`${at}: every control can be reached`, lost === '', lost);
      }
      // Every waterfall is on the program's colours and says which.
      const captionId = { scope: 'scope-waterfall-caption' }[tab]
        || `${tab}-axis`;
      if (!isForm && tab !== 'survey') {
        const said = await evaluate(
          `document.getElementById('${captionId}').textContent`);
        ok(`${at}: the waterfall names the program's colour range`,
           /color -120\.\.6 dBFS$/.test(said), said);
      }
      /*
       * The charts are what a reader is here for, and the text around them
       * had been taking the room. Measured at 1400x900 before this was
       * gated: 224 of the 900 pixels went to the title, the tab bar, the
       * hud and the health footer, and GSM's waterfall came out at 195 of a
       * 676px panel -- 29%. Tightening the chrome to 12px and weighting
       * that waterfall 3 to 1 puts it at 359 of 734.
       *
       * A floor with margin rather than a target: the four views now read
       * 47%, 47%, 49% and 65%, so 40% fails on a real regression and not on
       * a font that rendered a pixel taller.
       */
      /*
       * 65% and not 70: the health footer is one line or two depending on
       * whether any stream has dropped yet, and at 1024x600 that is the
       * difference between 420 and 418 pixels of panel. A threshold that a
       * dropped message can cross is measuring the footer, not the layout.
       * Before the chrome was tightened this read 75% at 1400x900; it is
       * 82% now, so 65 has room and still catches a real regression.
       */
      ok(`${at}: the page is mostly the view`, m.panelH >= m.clientHeight * 0.65,
         `panel ${m.panelH} of viewport ${m.clientHeight}`);
      /*
       * Two floors, because the room a view has is not the same at every
       * size and one threshold would have to be the smaller. Measured
       * across four viewports and all four views, tallest canvas over
       * panel height:
       *
       *   1024x600  scope 44  survey 61  fm 42  gsm 33
       *   1280x720  scope 45  survey 62  fm 54  gsm 43
       *   1400x900  scope 47  survey 63  fm 66  gsm 51
       *   1920x1080 scope 47  survey 64  fm 72  gsm 55
       *
       * GSM at 1024x600 is the floor of that, and inherently: its two
       * readout lines and two information panels cost about 200 fixed
       * pixels of a 434-pixel panel whatever the chart does. So 25%
       * everywhere -- which the pre-fix 195-of-676 (29%) would have passed,
       * so it is not the regression detector -- and 40% wherever there is
       * actually room to divide, which is what catches it.
       */
      const tallestChart = Math.max(0, ...m.canvases.map((c) => c.boxH));
      /*
       * **Not every view is chart-led**, and asserting that they all are was
       * wrong: ADS-B is a decoded-message log with a waterfall for context,
       * and the window gives its table the same prominence. So the property
       * is about the view's *main content block* -- the tallest chart or the
       * tallest scrolling region, whichever it is -- and the chart alone
       * only has to not be a sliver.
       */
      const substance = Math.max(tallestChart, m.tallestScroller);
      if (!isForm)
        ok(`${at}: its biggest chart is not a sliver`,
           tallestChart >= m.panelH * 0.25,
           `tallest canvas ${tallestChart} of panel ${m.panelH}`);
      if (!isForm && m.panelH >= 500)
        ok(`${at}: and its main content dominates the panel`,
           substance >= m.panelH * 0.4,
           `biggest chart or list ${substance} of panel ${m.panelH}`);
      /*
       * A mismatch is re-measured before it is believed.
       *
       * FM's Station panel grows as RDS groups arrive -- a traffic line, a
       * radio-text row -- at arbitrary moments, so the panel above it
       * resizes and its canvas is re-fitted a frame later. A single reading
       * can always land in that gap, which showed up as a 12-pixel
       * disagreement about one run in four, in *both* directions.
       *
       * Loosening the comparison to a tolerance was the obvious fix and the
       * wrong one: the real faults this assertion has caught were 22 and 68
       * pixels, and a tolerance wide enough to swallow the race would
       * swallow those too. Asking again is the honest discriminator -- a
       * frame of lag settles, a stretched canvas does not -- and it costs
       * nothing on the runs that pass.
       */
      let canvases = m.canvases;
      if (canvases.some((c) => c.storeW !== c.boxW || c.storeH !== c.boxH)) {
        await sleep(600);
        canvases = (await evaluate(MEASURE)).canvases;
      }
      for (const c of canvases)
        ok(`${at}: ${c.id} store matches its box`,
           c.storeW === c.boxW && c.storeH === c.boxH,
           `${c.storeW}x${c.storeH} vs ${c.boxW}x${c.boxH}`);

      if (tab === 'fm') {
        const w = new Set(m.infoPanels.map((p) => p.w));
        const h = new Set(m.infoPanels.map((p) => p.h));
        const top = new Set(m.infoPanels.map((p) => p.top));
        ok(`${at}: three information panels`, m.infoPanels.length === 3,
           String(m.infoPanels.length));
        ok(`${at}: of one width`, w.size === 1, JSON.stringify([...w]));
        ok(`${at}: of one height`, h.size === 1, JSON.stringify([...h]));
        ok(`${at}: on one row`, top.size === 1, JSON.stringify([...top]));

        // Ticket 11's hardest criterion: a rendered page that shows the
        // JSON-driven text, not only the canvas. A headless screenshot
        // showed the trace and left every value blank; this reads the
        // values out of the live DOM, so blank cannot pass.
        ok(`${at}: the funnel's sentence rendered`,
           m.text.reading.length > 0 && !/awaiting/.test(m.text.reading),
           JSON.stringify(m.text.reading));
        ok(`${at}: the signal panel has rows`, m.text.signalRowCount >= 3,
           String(m.text.signalRowCount));
        ok(`${at}: the station was named`, /TSF/.test(m.text.stationRows),
           m.text.stationRows.slice(0, 120));
        ok(`${at}: the waterfall axis is labelled`, /MHz/.test(m.text.axis),
           JSON.stringify(m.text.axis));
        ok(`${at}: the health footer rendered`, /sent\/dropped/.test(m.text.health));

        /*
         * The Band II rows must survive an unchanged fm_state, or a click on
         * one never tunes: fm_state arrives ~20 Hz, and a tbody rebuilt on
         * each one destroys the row under the cursor between mousedown and
         * mouseup -- the `click` then fires on the surviving tbody,
         * `closest('tr[data-hz]')` is null, and the handler bails. The receiver
         * path a real click retunes through is the half no check reaches
         * (ADR-0012), and a capture carries no scan to populate the table, so a
         * station is injected through the view's own render: two identical
         * states must leave the same <tr> node (the click can land), a changed
         * one must rebuild it (the gate is not simply never-rendering). This is
         * the browser half of the bug that shipped twice.
         */
        const bandii = await evaluate(`(function(){
          const base={type:'fm_state',pilot_locked:false,pilot_coherence:0.5,
            broadcast_stereo:false,pi_valid:false,
            ps_valid:false,ps_segments:0,pty_valid:false,rt_valid:false,bits:0,
            blocks_matched:0,groups:0,identified:0,named:0,reading:'',
            reading_tone:'neutral',scanning:false,scan_status:'x',
            timing_energy:[],groups_by_type:[],
            stations:[{hz:89500000,dbfs:-17.7,stereo:true,rds:true,
              pi_valid:true,pi:33603,name:'TSF'}]};
          FmView.render({kind:'state',state:base});
          const first=document.querySelector('#fm-bandii-rows tr');
          FmView.render({kind:'state',state:base});
          const stable=document.querySelector('#fm-bandii-rows tr')===first;
          const changed=JSON.parse(JSON.stringify(base));
          changed.stations[0].hz=98700000;
          FmView.render({kind:'state',state:changed});
          const rebuilt=document.querySelector('#fm-bandii-rows tr')!==first;
          return {has:!!first,stable:stable,rebuilt:rebuilt};
        })()`);
        ok(`${at}: a Band II row survives an unchanged fm_state (a click can land)`,
           bandii.has && bandii.stable, JSON.stringify(bandii));
        ok(`${at}: and the rows rebuild when a carrier changes`,
           bandii.rebuilt, JSON.stringify(bandii));
      }

      /*
       * And the same charts after a *sibling* grows, which `window`'s
       * resize event does not cover.
       *
       * This is a deterministic stand-in for something the page really
       * does: `renderHealth()` runs once a second and the footer gains a
       * "(x% lost)" span the first time a stream drops, which wraps the
       * line and takes a row off `#panels`. Nothing re-fitted the canvases
       * after that, so their backing stores kept a height the layout no
       * longer had -- and it surfaced as this suite failing about one run
       * in five (312 against 303 on the survey chart), which in a gated
       * check is worse than the fault it was looking for.
       *
       * A `ResizeObserver` on `#panels` is the fix, and this is what says
       * so: forcing the footer taller and asserting the stores followed
       * fails without it every single time, where waiting for a real drop
       * fails one time in five.
       */
      await evaluate(
        `document.getElementById('health').style.paddingBottom = '40px'; true`);
      await sleep(300);
      {
        let grown = await evaluate(MEASURE);
        /* Ask again on a mismatch, exactly as the first reading does --
           growing the footer is one more thing that moves the layout, and
           a canvas is re-fitted a frame after it. */
        if (grown.canvases.some((c) => c.storeW !== c.boxW
                                       || c.storeH !== c.boxH)) {
          await sleep(600);
          grown = await evaluate(MEASURE);
        }
        for (const c of grown.canvases)
          ok(`${at}: ${c.id} store follows a taller footer`,
             c.storeW === c.boxW && c.storeH === c.boxH,
             `${c.storeW}x${c.storeH} vs ${c.boxW}x${c.boxH}`);
        ok(`${at}: still does not scroll with a taller footer`,
           grown.scrollHeight <= grown.clientHeight,
           `scrollHeight ${grown.scrollHeight} > clientHeight ${grown.clientHeight}`);
      }
      await evaluate(
        `document.getElementById('health').style.paddingBottom = ''; true`);
      await sleep(200);
    }
    /*
     * The two halves of saving a calibration. A capture can never lock, so
     * the states are put through the views' own render.
     */
    const calib = await evaluate(`(function(){
      const cal={type:'cal_state',open:true,running:true,status:'',
        source:'fcch',observed_ppm:-32,centre_ppm:-31.84,sem_ppm:0.1,
        spread_ppm:0.4,measurements:80,residuals:64,locked:false,
        unmet:'too-soon',suggested_ppm:32,applied_ppm:0,
        staged_note:'STAGED',
        gsm:{valid:false},lte:{valid:false},references_note:'',
        gps:{offered:false,valid:false,ppm:0},health:'unknown',notice:''};
      const stage=document.getElementById('cal-stage');
      CalibrationView.render({kind:'state',state:cal});
      const early=stage.disabled;
      const box=document.getElementById('cal-gps-box'), unoffered=box.hidden;
      const arfcn=document.getElementById('cal-arfcn').value;
      const sent=[], sendWas=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      CalibrationView.render({kind:'state',state:Object.assign({},cal,{
        technology:2,channel:'',source:'gps',
        gps:{offered:true,valid:true,ppm:-3.64}})});
      document.getElementById('cal-gps').click();
      sendCommand=sendWas;
      const gps={hidden:unoffered,shown:!box.hidden,sent:sent.join(),
        kept:document.getElementById('cal-arfcn').value===arfcn,
        refs:document.getElementById('cal-refs').textContent,
        rows:document.getElementById('cal-rows').textContent};
      // A search: a reference named, and the carrier found beside it.
      CalibrationView.render({kind:'state',state:Object.assign({},cal,{
        running:false,searching:true,expected_hz:89500000,
        measured_hz:89497000,offset_hz:-3000,have_level:true,
        peak_dbfs:-40,prominence_db:12})});
      const search={head:document.getElementById('cal-head').textContent,
        stop:!document.getElementById('cal-stop').disabled,
        marks:document.getElementById('cal-marks').textContent,
        rows:document.getElementById('cal-rows').textContent};
      CalibrationView.render({kind:'state',
        state:Object.assign({},cal,{locked:true,unmet:''})});
      const head=document.getElementById('cal-head').textContent;
      const v={ppm:'32',ppm_note:'NOTE',gain:'a',fft:'f',fft_size:2048};
      SettingsView.render({kind:'state',state:{type:'settings_state',
        dirty:true,staged:v,applied:{ppm:32,gain:'a',fft_size:2048},
        error:'',notice:'SAVED'}});
      const text=(id)=>document.getElementById(id).textContent;
      return {gps,search,early:early,staged:text('cal-staged'),late:stage.disabled,head:head,
        note:text('set-ppm-origin'),notice:text('set-error'),
        apply:document.getElementById('set-apply').disabled};
    })()`);
    const undo = await evaluate(`(function(){
      const q=(id)=>document.getElementById(id), sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const v={ppm:'32',ppm_note:'',gain:'a',fft:'f',fft_size:2048};
      const st=(dirty)=>SettingsView.render({kind:'state',state:{
        type:'settings_state',dirty,staged:v,error:'',notice:'',
        applied:{ppm:32,gain:'a',fft_size:2048}}});
      st(false); const idle=q('set-cancel').disabled;
      st(true); q('set-cancel').click();
      sendCommand=send;
      const cal=(o)=>CalibrationView.render({kind:'state',state:Object.assign(
        {type:'cal_state',status:'',source:'fcch',observed_ppm:0,centre_ppm:0,
         sem_ppm:0,spread_ppm:0,measurements:0,residuals:0,unmet:'',
         suggested_ppm:0,applied_ppm:0,gsm:{},lte:{},gps:{},health:'unknown'},
        o)});
      cal({passed_note:'NOTE:',passed:['ARFCN 17 <b>no</b>','ARFCN 63 no']});
      const passed=q('cal-passed').textContent;
      cal({}); return {idle,sent:sent.join(),passed,
        none:q('cal-passed').textContent}; })()`);
    ok(`${size.w}x${size.h}: Cancel is there when there is something to cancel`,
       undo.idle && undo.sent === 'cancel', JSON.stringify(undo));
    ok(`${size.w}x${size.h}: Auto says which channels it passed over`,
       undo.passed === 'NOTE:\n'
         + 'ARFCN 17 <b>no</b>\nARFCN 63 no' && undo.none === '',
       JSON.stringify(undo));
    ok(`${size.w}x${size.h}: a GPS is measured on where there is one`,
       calib.gps.hidden && calib.gps.shown && calib.gps.kept
         && calib.gps.sent === 'calibrate gps'
         && calib.gps.refs === 'GPS pulse: -3.64 ppm'
         && /80 pulses/.test(calib.gps.rows), JSON.stringify(calib.gps));
    ok(`${size.w}x${size.h}: a search says so, and can be stopped`,
       calib.search.head === 'Searching for a reference…'
         && calib.search.stop, JSON.stringify(calib.search));
    ok(`${size.w}x${size.h}: and shows the carrier it found beside the place `
       + `it should be`,
       calib.search.marks === 'expectedmeasured'
         && /89\.500000 MHz/.test(calib.search.rows)
         && /89\.497000 MHz   -3\.0 kHz off/.test(calib.search.rows)
         && /-40\.0 dBFS, 12\.0 dB over/.test(calib.search.rows),
       JSON.stringify(calib.search));
    ok(`${size.w}x${size.h}: only a lock can be staged`,
       calib.early && !calib.late, JSON.stringify(calib));
    ok(`${size.w}x${size.h}: the headline is the correction, not the residual`,
       /\+32 ppm/.test(calib.head), calib.head);
    ok(`${size.w}x${size.h}: Settings says what Apply will do and what it did`,
       calib.note === 'NOTE' && calib.notice === 'SAVED' && !calib.apply,
       JSON.stringify(calib));
    ok(`${size.w}x${size.h}: Calibration says a correction is staged`,
       calib.staged === 'STAGED', JSON.stringify(calib));
    /*
     * The Survey's candidates, clicked in the chart with a real pointer. A
     * capture is never swept, so the sweep is put through the view's own
     * render, and what the page would have sent is written down instead. The
     * server's own states are held off meanwhile: they say there is no sweep.
     */
    await evaluate(`document.getElementById('tab-survey').click(); true`);
    await settled();
    // The size before this one left the chart zoomed.
    await evaluate(`window.dispatchEvent(
      new KeyboardEvent('keydown',{key:'0'})); true`);
    const survey = await evaluate(`(function(){
      window.__sent=[]; window.__send=sendCommand;
      sendCommand=(line)=>{ window.__sent.push(line); };
      window.__render=SurveyView.render;
      SurveyView.render=()=>{};
      const at=(hz)=>({hz:hz,power_dbfs:-40,has_carrier:false,width_hz:0,
        shape:'-',seen:'new',mark:'signal'});
      const lines=[];
      for(let i=0;i<24;i++) lines.push({text:'line '+i,indent:0,tone:'value'});
      window.__state=(label,back)=>window.__render({kind:'state',state:{
        type:'survey_state',sweeping:false,watching:false,can_go_back:back,
        status:'',lower_hz:88000000,upper_hz:108000000,candidate_count:2,
        candidates:[at(93000000),at(98000000)],bands:[],
        missing:[{hz:103000000,heard:'last heard yesterday'}],
        detail:{selected:true,inspect_label:label,lines:lines}}});
      window.__state('',false);
      window.__render({kind:'survey_spectrum',lowerHz:88e6,upperHz:108e6,
        power:new Float32Array(2048).fill(-90)});
      const shown=(id)=>document.getElementById(id).offsetParent!==null;
      const none=!shown('survey-inspect'), noBack=!shown('survey-back');
      window.__state('Listen in Decode > FM',true);
      const c=document.getElementById('survey-chart');
      const r=c.getBoundingClientRect(), p=chartArea(c.width,c.height);
      const box=(id)=>document.getElementById(id).getBoundingClientRect();
      const panel=document.getElementById('panel-survey')
        .getBoundingClientRect();
      const label=box('survey-inspect');
      return {none:none,noBack:noBack,back:shown('survey-back'),
        offers:shown('survey-inspect')
          &&document.getElementById('survey-inspect').textContent,
        inside:label.bottom<=panel.bottom+1&&label.right<=panel.right+1,
        from:document.getElementById('survey-from').value,
        x:r.left+(p.x+p.width/2)*r.width/c.width, y:r.top+r.height/2,
        scrolls:document.documentElement.scrollHeight
          >document.documentElement.clientHeight};
    })()`);
    const at = `${size.w}x${size.h} survey`;
    ok(`${at}: no decoder, no decoder button`, survey.none);
    ok(`${at}: a decoder's button reads what the server said`,
       survey.offers === 'Listen in Decode > FM', JSON.stringify(survey));
    ok(`${at}: going back is offered only when there is somewhere to go`,
       survey.noBack && survey.back, JSON.stringify(survey));
    ok(`${at}: the buttons stay in the panel under a long reading`,
       survey.inside && !survey.scrolls, JSON.stringify(survey));
    ok(`${at}: the range fields follow the sweep`, survey.from === '88M',
       survey.from);
    const mouse = (type, x, buttons) => cdp.send('Input.dispatchMouseEvent',
      { type, x, y: survey.y, button: type === 'mouseMoved' ? 'none' : 'left',
        buttons, clickCount: type === 'mouseMoved' ? 0 : 1 });
    const press = async (x0, x1) => {
      await evaluate(`window.__sent=[]; true`);
      await mouse('mousePressed', x0, 1);
      await mouse('mouseMoved', x1, 1);
      await mouse('mouseReleased', x1, 0);
      return evaluate(`({sent: window.__sent.slice(),
        lower: SurveyView.chartLowerHz()})`);
    };
    // The second candidate is in the middle of the range; three pixels off.
    const hit = await press(survey.x + 3, survey.x + 5);
    ok(`${at}: a click near a mark selects it`,
       hit.sent.join() === 'select candidate 1', JSON.stringify(hit));
    // What the pointer is over, without a click.
    const hover = async (x, y) => {
      await cdp.send('Input.dispatchMouseEvent',
                     { type: 'mouseMoved', x, y, button: 'none' });
      return evaluate(`(function(){ const b=document
        .getElementById('readout'), r=b.getBoundingClientRect();
        return {text:b.hidden?'':b.textContent, inside:r.right<=innerWidth
          &&r.bottom<=innerHeight&&r.left>=0&&r.top>=0}; })()`);
    };
    const over = await hover(survey.x, survey.y);
    ok(`${at}: the pointer reads the frequency, the level and the candidate`,
       /^98\.0000 MHz   -90\.0 dBFS\ncandidate at 98\.0000 MHz/.test(over.text)
         && /heard here: new/.test(over.text) && over.inside,
       JSON.stringify(over));
    const quarter = await evaluate(`(function(){
      const c=document.getElementById('survey-chart');
      const r=c.getBoundingClientRect(), p=chartArea(c.width,c.height);
      return r.left+(p.x+p.width*0.75)*r.width/c.width; })()`);
    const quiet = await hover(quarter, survey.y);
    ok(`${at}: and what this site used to hear there`,
       /gone quiet: 103\.0000 MHz\nlast heard yesterday/.test(quiet.text),
       JSON.stringify(quiet));
    const away = await hover(survey.x, 5);
    ok(`${at}: and goes when the pointer leaves the chart`, away.text === '',
       JSON.stringify(away));
    // The drawings the decode views' charts share, on a canvas of their own.
    await evaluate(`(function(){
      const c=document.createElement('canvas'); c.id='readout-probe';
      c.width=450; c.height=200;
      c.style.cssText='position:fixed;left:0;top:0;z-index:20';
      document.body.append(c);
      drawSeriesChart(c,[1,2,3,4],{lower:0,upper:5,color:'#fff',bars:true,
        name:(i)=>'bar '+i,unit:' V',digits:1});
      return true; })()`);
    const bar = await hover(300, 100);
    ok(`${at}: a decode chart reads the value under the pointer`,
       /^bar 2   3\.0 V$/.test(bar.text), JSON.stringify(bar));
    await evaluate(`(function(){
      const old=document.getElementById('readout-probe');
      const c=old.cloneNode(); old.replaceWith(c);
      drawPointsChart(c,[0],[0],{xMax:1,yMax:1,color:'#fff',
        name:(x,y)=>x.toFixed(1)+' '+y.toFixed(1)}); return true; })()`);
    const point = await hover(450 * 0.75, 50);
    ok(`${at}: and a cloud of points reads the place`, point.text === '0.5 0.5',
       JSON.stringify(point));
    await evaluate(`document.getElementById('readout-probe').remove(); true`);
    await hover(survey.x, 5);
    const miss = await press(survey.x + 40, survey.x + 40);
    ok(`${at}: a click on nothing selects nothing`, miss.sent.length === 0,
       JSON.stringify(miss));
    await evaluate(`window.__sent=[]; true`);
    for (const type of ['mousePressed', 'mouseReleased'])
      await cdp.send('Input.dispatchMouseEvent', { type, x: survey.x,
        y: survey.y, button: 'middle', clickCount: 1 });
    ok(`${at}: only the left button selects`,
       (await evaluate(`window.__sent.length`)) === 0);
    // Zoomed in, so there is somewhere to pan to.
    await cdp.send('Input.dispatchMouseEvent', { type: 'mouseWheel',
      x: survey.x, y: survey.y, deltaX: 0, deltaY: -240 });
    await sleep(200);
    const before = await evaluate(`SurveyView.chartLowerHz()`);
    const zoomed = await evaluate(`(function(){
      const q=(id)=>document.getElementById(id), b=q('survey-sweep');
      window.__sent=[];
      const label=b.textContent; b.click();
      q('survey-from').value='90M';
      q('survey-from').dispatchEvent(new Event('input'));
      const typed=b.textContent; b.click();
      q('survey-from').value='88M';
      q('survey-from').dispatchEvent(new Event('input'));
      return {label,typed,sent:window.__sent.slice()}; })()`);
    ok(`${at}: zoomed in, Sweep takes the zoomed range, unless one was typed`,
       zoomed.label === 'Sweep zoomed range' && zoomed.typed === 'Sweep'
         && /^survey zoom 9\d[.\d]*M 1?[09]\d[.\d]*M 0\.10$/
              .test(zoomed.sent[0])
         && zoomed.sent[1] === 'sweep 90M 108M 0.10', JSON.stringify(zoomed));
    const spelled = await evaluate(`(function(){
      const q=(id)=>document.getElementById(id), to=q('survey-to');
      const send=sendCommand; sendCommand=()=>{};
      const st=(sweeping,upper)=>window.__render({kind:'state',state:{
        type:'survey_state',status:'',lower_hz:88e6,upper_hz:upper,sweeping,
        candidates:[],allocations:[]}});
      st(false,108e6); to.focus(); to.value='107m'; q('survey-sweep').click();
      st(true,107e6); const swept=to.value;
      to.value='106'; st(true,107e6); const typing=to.value;
      to.value='107M'; q('survey-from').value='88M'; to.blur();
      sendCommand=send; st(false,108e6);
      window.__state('Listen in Decode > FM',true);
      return {swept,typing}; })()`);
    ok(`${at}: a swept range is spelled one way, and typing is left alone`,
       spelled.swept === '107M' && spelled.typing === '106',
       JSON.stringify(spelled));
    const drag = await press(survey.x, survey.x + 60);
    ok(`${at}: a drag from a mark pans and selects nothing`,
       drag.sent.length === 0 && drag.lower < before && before > 88e6,
       JSON.stringify({ before, drag }));
    await evaluate(`window.__sent=[];
      for (const id of ['around','waterfall','inspect','back'])
        document.getElementById('survey-'+id).click(); true`);
    const asked = await evaluate(`window.__sent.join()`);
    ok(`${at}: each button asks for its own action`,
       asked === 'survey around 0.10,survey waterfall,survey inspect,survey back',
       asked);
    const asking = await evaluate(`(function(){
      const b=document.getElementById('survey-ask');
      const st=(o)=>window.__render({kind:'state',state:Object.assign(
        {type:'survey_state',status:'S',candidate_count:0,candidates:[],
         bands:[]},o)});
      window.__sent=[];
      st({changes:3}); const idle=b.textContent; b.click();
      st({asking:2,ask_count:3}); const busy=b.textContent; b.click();
      st({step:4,step_count:13});
      const step=document.getElementById('survey-status').textContent;
      st({});
      return {idle,busy,step,sent:window.__sent.join()}; })()`);
    ok(`${at}: asking again says how many, how far, and can be stopped`,
       asking.idle === 'Ask again (3)' && asking.busy === 'Stop asking 2/3'
         && asking.sent === 'survey ask,survey ask stop'
         && asking.step === 'step 4 of 13   S', JSON.stringify(asking));
    await evaluate(`sendCommand=window.__send;
      SurveyView.render=window.__render; true`);
    // And over the real link: nothing is selected, and the server says so.
    await evaluate(`sendCommand('survey inspect'); true`);
    await sleep(500);
    const nothing = await evaluate(
      `document.getElementById('refusal').textContent`);
    ok(`${at}: with nothing selected the server refuses`,
       /Select a candidate first/.test(nothing), nothing);
    /*
     * The tuning controls. A capture offers none, so the states of a receiver
     * are put through each view's own render.
     */
    const tuning = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const rx=(live)=>({kind:'state',state:{type:'receiver_state',live:live,
        center_hz:434000000,sample_rate_hz:2000000}});
      const on=(id)=>q(id).style.display!=='none';
      const type=(id,text)=>{ q(id).value=text; q(id).dispatchEvent(
        new KeyboardEvent('keydown',{key:'Enter'})); };
      for (const v of [FmView, SrdView]) v.render(rx(false));
      const capture=on('fm-tuning')||on('srd-tuning');
      for (const v of [FmView, SrdView]) v.render(rx(true));
      const live=on('fm-tuning')&&on('srd-tuning');
      const field=q('srd-freq').value;
      type('fm-freq','89.5'); type('fm-freq','89.5M'); type('fm-freq','9x');
      type('srd-freq','433.92');
      for (const id of ['srd-down','srd-up','srd-home','adsb-home'])
        q(id).click();
      type('scope-centre','948.4M');
      sendCommand=send;
      return {capture,live,field,sent:sent.join()};
    })()`);
    ok(`${size.w}x${size.h}: a capture offers no tuning, a receiver does`,
       !tuning.capture && tuning.live && tuning.field === '434.0000',
       JSON.stringify(tuning));
    ok(`${size.w}x${size.h}: and each control asks for its own`,
       tuning.sent === 'fm tune 89500000,fm tune 89500000,fm tune 9x,'
         + 'srd tune 433920000,srd down,srd up,srd home,adsb home,'
         + 'tune 948400000', tuning.sent);
    /*
     * The FM waterfall's marks and its colour scale. A capture is never
     * scanned, so the stations go through the view's own render, with the
     * server's held off as above.
     */
    await evaluate(`document.getElementById('tab-fm').click(); true`);
    await settled();
    const fm = await evaluate(`(function(){
      const render=FmView.render; FmView.render=()=>{};
      const q=(id)=>document.getElementById(id);
      const rx=(hz,floor)=>render({kind:'state',state:{type:'receiver_state',
        live:true,center_hz:hz,sample_rate_hz:2000000,
        waterfall_floor_dbfs:floor,waterfall_top_dbfs:6}});
      const st=(mhz,name)=>({hz:mhz*1e6,name:name,dbfs:-40,stereo:true,rds:true,
        pi:0,pi_valid:false});
      const key=(k)=>window.dispatchEvent(new KeyboardEvent('keydown',{key:k}));
      const range=()=>/color (\\S+) dBFS/.exec(q('fm-axis').textContent)[1];
      const box=(el)=>el.getBoundingClientRect();
      const marks=()=>{ const all=[...q('fm-markers').children];
        return {names:all.filter((d)=>d.textContent),
          sides:all.filter((d)=>!d.textContent&&box(d).height>8),
          bold:all.filter((d)=>d.innerHTML.includes('<')).length}; };
      rx(98000000,-120);
      render({kind:'state',state:{type:'fm_state',pilot_coherence:0,
        stations:[st(97.9,'STATION1'),st(98.0,'STATION2'),st(98.1,'STATION3'),
          st(98.9,'LASTEDGE'),st(98.5,'<b>X</b>'),st(105,'AWAY')]}});
      const out={}, m=marks(), wrap=box(q('fm-waterfall'));
      const plot=chartArea(q('fm-waterfall').width,q('fm-waterfall').height);
      const left=wrap.left+plot.x, right=left+plot.width;
      out.names=m.names.map((d)=>d.textContent).join();
      out.escaped=m.bold===0;
      out.sides=m.sides.length;
      // 150 kHz of 2 MHz, or the least a bracket is drawn at.
      out.wide=box(m.sides[1]).right-box(m.sides[0]).left;
      out.expect=Math.max(20,plot.width*0.075);
      const b=m.names.map(box);
      out.inside=b.every((r)=>r.left>=left-1&&r.right<=right+1);
      out.apart=b.every((r,i)=>b.every((o,j)=>i===j||r.right<=o.left
        ||o.right<=r.left||r.bottom<=o.top||o.bottom<=r.top));
      out.amber=m.names.filter((d)=>getComputedStyle(d).color
        ==='rgb(255, 202, 105)').map((d)=>d.textContent).join();
      out.start=range();
      key('+'); out.raised=range();
      rx(98000000,-120); out.kept=range();
      rx(98000000,-110); out.moved=range(); key('+');
      // Zoomed until a bracket is wider than the plot: neither side is drawn.
      for (let k=0;k<12;k++) key('ArrowUp');
      const near=marks();
      out.zoomed=near.sides.every((d)=>box(d).left>=left-1
        &&box(d).right<=right+1);
      out.near=near.sides.length;
      key('0'); out.reset=range();
      rx(98000000,-120);
      FmView.render=render;
      return out;
    })()`);
    const fmAt = `${size.w}x${size.h} fm`;
    ok(`${fmAt}: a mark for each station in the span, its name as text`,
       fm.names === 'STATION1,STATION2,STATION3,LASTEDGE,<b>X</b>'
         && fm.escaped && fm.sides === 10, JSON.stringify(fm));
    ok(`${fmAt}: a bracket is a station's 150 kHz`,
       Math.abs(fm.wide - fm.expect) < 2, JSON.stringify(fm));
    ok(`${fmAt}: the names neither overlap nor leave the plot`,
       fm.inside && fm.apart, JSON.stringify(fm));
    ok(`${fmAt}: only the station tuned to is amber`,
       fm.amber === 'STATION2', fm.amber);
    ok(`${fmAt}: a bracket pushed off the plot by a zoom is not drawn`,
       fm.zoomed && fm.near < 10, JSON.stringify(fm));
    ok(`${fmAt}: the colours start on the program's range and say so`,
       fm.start === '-120..6', fm.start);
    ok(`${fmAt}: + is kept when the same range arrives again`,
       fm.raised === '-114..6' && fm.kept === fm.raised, JSON.stringify(fm));
    ok(`${fmAt}: 0 goes back to the program's range`,
       fm.reset === '-110..6', fm.reset);
    ok(`${fmAt}: a range that changed is followed`,
       fm.moved === '-110..6', fm.moved);
    /* The Scope's three views: each subscribes only to its own chart, and the
       choice is still there after another tab. */
    const views = await evaluate(`(async function(){
      const q=(id)=>document.getElementById(id), was=activeView;
      const lines=[], send=ws.send.bind(ws);
      const wait=(ms)=>new Promise((r)=>setTimeout(r,ms));
      ws.send=(line)=>{ lines.push(line); send(line); };
      const last=()=>lines.filter((l)=>l.startsWith('subscribe'))
        .pop().replace('subscribe receiver_state link_health ','');
      const lit=(id)=>{ const c=q(id), d=c.getContext('2d')
        .getImageData(0,0,c.width,c.height).data; let n=0;
        for (let k=0;k<d.length;k+=4) if (d[k+1]>120&&d[k+2]<220) n++;
        return n; };
      const go=async(v)=>{ selectView(v,true); await wait(600); };
      await go(ScopeView);
      const out={};
      for (const v of ['magnitude','scatter']) {
        q('scope-view-'+v).click(); await wait(700);
        out[v]=last(); out[v+'Lit']=lit('scope-'+v);
      }
      out.figures=q('scope-figures').textContent;
      await go(FmView); out.away=last();
      await go(ScopeView); out.back=last();
      out.shown=q('scope-scatter-box').style.display;
      q('scope-view-spectrum').click(); out.spectrum=last();
      delete ws.send; await go(was);
      return out; })()`);
    ok(`${size.w}x${size.h}: the Scope subscribes to the chart it shows`,
       views.magnitude === 'magnitude' && views.scatter === 'scatter'
         && views.spectrum === 'spectrum waterfall'
         && !/magnitude|scatter/.test(views.away.replace('fm_scatter', '')),
       JSON.stringify(views));
    ok(`${size.w}x${size.h}: both charts draw, and the choice outlives a tab`,
       views.magnitudeLit > 50 && views.scatterLit > 50
         && /maximum \d/.test(views.figures) && views.back === 'scatter'
         && views.shown === 'flex', JSON.stringify(views));
    // Reset zoom, on the spectrum and the waterfall it shares a scale with.
    const scope = await evaluate(`(async function(){
      const q=(id)=>document.getElementById(id), was=activeView, out={};
      const wait=(ms)=>new Promise((r)=>setTimeout(r,ms));
      const range=()=>/color (\\S+) dBFS/
        .exec(q('scope-waterfall-caption').textContent)[1];
      // The axis labels, which nothing but the scale moves.
      const axis=()=>{ const c=q('spectrum'), p=chartArea(c.width,c.height);
        return c.getContext('2d').getImageData(0,0,p.x-6,p.height).data
          .join(); };
      selectView(ScopeView,true); await wait(800);
      const start=axis(); out.start=range();
      q('scope-scale-up').click(); q('scope-scale-up').click();
      out.raised=range(); out.moved=axis()!==start;
      q('scope-reset').click();
      out.reset=range(); out.same=axis()===start;
      selectView(was,true); await wait(600);
      return out; })()`);
    ok(`${size.w}x${size.h}: Reset zoom puts both of the Scope's scales back`,
       scope.start === '-120..6' && scope.raised === '-108..6' && scope.moved
         && scope.reset === scope.start && scope.same, JSON.stringify(scope));
    const scans = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const on=(id)=>q(id).style.display!=='none';
      const rx=(live)=>({kind:'state',state:{type:'receiver_state',live:live,
        center_hz:948000000,sample_rate_hz:2000000}});
      const gsm=(over)=>GsmView.render({kind:'state',state:Object.assign(
        {type:'gsm_state',sch:'idle',bcch:'none',channels:'',neighbours:'',arfcn:0,
         have_scan:false,scanning:false,step:1,step_count:9},over)});
      GsmView.render(rx(false));
      const capture=on('gsm-rescan')||q('lte-bands').children.length>0;
      GsmView.render(rx(true));
      gsm({}); q('gsm-rescan').click();
      gsm({scanning:true}); q('gsm-rescan').click();
      const hidden=!on('gsm-back');
      gsm({arfcn:69}); q('gsm-back').click();
      const shown=on('gsm-back');
      sendCommand=send;
      const power=new Array(125).fill(-300), conf=new Array(125).fill(0);
      power[69]=-42; conf[69]=0.9;
      gsm({have_scan:true,power,bcch_confidence:conf,bcch_min_confidence:0.6,
           scan_note:'NOTE'});
      const note=q('gsm-scan-caption').textContent;
      gsm({});
      const grid={name:'ARFCN',baseHz:935e6,spacingHz:2e5,last:124};
      const c=document.createElement('canvas'); c.width=700; c.height=200;
      const x=c.getContext('2d'), plot=chartArea(700,200), drawn=[];
      x.fillText=(t)=>drawn.push(String(t));
      const inside=drawChannelAxis(x,plot,200,947.8e6,949.8e6,grid);
      const outside=drawChannelAxis(x,plot,200,88e6,90e6,grid);
      return {capture,hidden,shown,sent:sent.join(),note,inside,outside,
        drawn:drawn.join(),at:channelAt(grid,948.85e6),off:channelAt(grid,9e8)};
    })()`);
    ok(`${size.w}x${size.h}: GSM says what the scan came to, and reads its axis `
       + `in channels`, /NOTE$/.test(scans.note) && scans.inside
         && !scans.outside && scans.at === 69 && scans.off === 0
         && scans.drawn === '64,65,66,67,68,69,70,71,72,73,74,ARFCN',
       JSON.stringify(scans));
    ok(`${size.w}x${size.h}: GSM scans, stops and goes back to its scan`,
       !scans.capture && scans.hidden && scans.shown
         && scans.sent === 'scan gsm,scan stop,gsm back',
       JSON.stringify(scans));
    // The player against an audio clock that is moved by hand.
    const sound = await evaluate(`(function(){
      const opened=[]; let ctx;
      const s=createSound((rate)=>{
        ctx={ rate, currentTime:0, destination:{}, closed:false, started:[],
          resume(){}, close(){ this.closed=true; },
          createBuffer:(ch,n)=>{ const d=[new Float32Array(n),
            new Float32Array(n)]; return { n, getChannelData:(c)=>d[c] }; },
          createBufferSource(){ const me=this, src={ connect(){},
            start(at){ this.at=at; me.started.push(this); },
            stop(){ this.stopped=true; } }; return src; } };
        opened.push(ctx); return ctx; });
      const piece=(generation,rate)=>{ const pcm=new Int16Array(5000*2);
        for (let k=0;k<5000;k++) { pcm[2*k]=16384; pcm[2*k+1]=-16384; }
        return { pcm, rate:rate||50000, generation }; };
      const r={};
      s.push(piece(1)); r.unasked=opened.length;
      s.play();
      // Ten seconds, arriving on time but for one that is 200 ms late.
      let holes=0, end=0;
      for (let k=0;k<100;k++) {
        ctx.currentTime=k*0.1+(k===50?0.2:0);
        s.push(piece(1));
        const at=ctx.started[k].at;
        if (k && Math.abs(at-end)>1e-9) holes++;
        end=at+ctx.started[k].buffer.n/50000;
      }
      r.first=ctx.started[0].at; r.holes=holes; r.waiting=s.waiting();
      const b=ctx.started[99].buffer;
      r.left=b.getChannelData(0)[100]; r.right=b.getChannelData(1)[100];
      // The receiver's clock 200 ppm fast for an hour: the delay holds.
      let worst=0;
      for (let k=100;k<36100;k++) {
        ctx.currentTime+=0.1*(1-200e-6); s.push(piece(1));
        worst=Math.max(worst,Math.abs(s.waiting()-0.4));
      }
      r.drift=worst;
      // A retune silences what was scheduled.
      const before=ctx.started.slice(-3);
      s.push(piece(2));
      r.retuned=before.every((x)=>x.stopped);
      // A stall delivered at once does not become a longer delay for good.
      for (let k=0;k<30;k++) s.push(piece(2));
      r.burst=s.waiting();
      s.push(piece(2,48000)); r.reopened=opened.length===2&&opened[0].closed;
      s.stop(); r.stopped=opened[1].closed&&!s.wanted();
      s.push(piece(2)); r.after=opened.length;
      return r; })()`);
    ok(`${size.w}x${size.h}: sound plays without a hole, and one late piece `
       + 'does not make one', sound.first === 0.3 && sound.holes === 0
         && sound.left === 0.5 && sound.right === -0.5, JSON.stringify(sound));
    ok(`${size.w}x${size.h}: two clocks that disagree do not move the delay`,
       sound.drift < 0.05 && sound.burst < 1.5, JSON.stringify(sound));
    ok(`${size.w}x${size.h}: a retune or a stop leaves nothing playing`,
       sound.unasked === 0 && sound.retuned && sound.reopened && sound.stopped
         && sound.after === 2, JSON.stringify(sound));
    /* The WiFi tab, over networks that are not there. What they are called is
       the strangers' choice, and the page must come to no harm by it. */
    {
      const at = `${size.w}x${size.h} wifi`;
      await evaluate(PLANT_WIFI);
      await sleep(600);
      const m = await evaluate(MEASURE);
      ok(`${at}: one panel, and the page does not scroll`,
         m.shownPanels === 1 && m.scrollHeight <= m.clientHeight,
         JSON.stringify(m));
      ok(`${at}: it is mostly the view, and that mostly lists`,
         m.panelH >= m.clientHeight * 0.65
           && m.tallestScroller >= m.panelH * 0.25, JSON.stringify(m));
      const seen = await evaluate(`(function(){
        const q=(id)=>document.getElementById('wifi-'+id), w=window.__wifi;
        const rows=(id)=>[...q(id).rows], out={};
        const name=(i)=>rows('networks')[i].cells[0].textContent;
        const fits=(id)=>{ const p=q(id).closest('div[style*="overflow:auto"]');
          return p.scrollWidth<=p.clientWidth; };
        out.names=w.networks.every((n,i)=>name(i)===n.name);
        out.harmless=!window.__ran
          && !document.querySelector('#panel-wifi img');
        out.fits=fits('networks') && fits('devices');
        w.show({networks:[]});
        out.none=q('which').textContent+'/'+rows('devices')[0].textContent;
        w.show({}); w.sent.length=0;
        rows('networks')[1].click();
        out.goes=w.sent.join();
        out.which=q('which').textContent.startsWith('<img src=x');
        w.sent.length=0;
        rows('networks')[8].click();
        out.far=w.sent.join();
        w.sent.length=0;
        q('bands').querySelector('[data-band="5"]').click();
        out.band=w.sent.join();
        out.lit=[...q('bands').children].map((b)=>
          b.getAttribute('aria-pressed')).join();
        w.sent.length=0;
        // The list is drawn again between the press and the release.
        const press=(type)=>rows('networks')[2].dispatchEvent(
          new MouseEvent(type,{bubbles:true}));
        press('mousedown');
        w.show({networks:w.networks.slice(1)});
        press('click');
        out.pressed=q('which').textContent.startsWith('planted-two')
          && q('which').textContent.endsWith(w.networks[2].address);
        out.stays=w.sent.join();
        w.show({});
        out.devices=rows('devices').map((r)=>r.cells.length).join('');
        out.head=rows('devices')[0].textContent;
        out.free=rows('devices')[4].textContent;
        out.facts=q('facts').rows.length+q('facts').textContent;
        out.before=rows('rows').length;
        w.frames(200); w.frames(200); w.frames(200);
        out.kept=rows('rows').length;
        out.newest=rows('rows')[0].cells[0].textContent;
        w.show({warning:true,note:'refused',can_move:false,can_save:false,
          networks:[],devices:[],shares:[]});
        out.refused=q('scan').disabled && q('channel').disabled
          && q('save').disabled && q('note').textContent==='refused';
        out.still=q('which').textContent;
        w.show({scanning:true,can_move:false});
        out.stop=q('scan').textContent+q('scan').disabled;
        w.sent.length=0; q('scan').click(); out.stops=w.sent.join();
        w.show({}); w.sent.length=0;
        q('charts').click(); out.streams=w.sent.join(); w.charts();
        out.points=q('c-scatter').series||null;
        return out; })()`);
      ok(`${at}: every name is there as it was sent`, seen.names);
      ok(`${at}: and none of them is markup`, seen.harmless && seen.which,
         JSON.stringify(seen));
      ok(`${at}: the longest of them leave the lists their width`, seen.fits);
      ok(`${at}: with none picked it says so`,
         seen.none === 'click a network/of no network that was heard: 2',
         seen.none);
      ok(`${at}: picking a network goes to its channel`,
         seen.goes === 'wifi channel 1', seen.goes);
      ok(`${at}: in the other band too`, seen.far === 'wifi channel 48',
         seen.far);
      ok(`${at}: a band is picked, and the one in use is lit`,
         seen.band === 'wifi band 5' && seen.lit === 'true,false',
         JSON.stringify(seen));
      ok(`${at}: a click is of the row it was pressed on, and one on this `
           + 'channel moves nothing', seen.pressed && seen.stays === '',
         JSON.stringify(seen));
      ok(`${at}: its devices, and then nobody's`,
         seen.devices === '1555155' && seen.head === 'of this network: 3'
           && seen.free === 'of no network that was heard: 2',
         JSON.stringify(seen));
      ok(`${at}: what it says of itself`, /^7Width20 MHz/.test(seen.facts),
         seen.facts);
      ok(`${at}: the log keeps its last 500`,
         seen.before === 60 && seen.kept === 500 && seen.newest === '21.042',
         JSON.stringify(seen));
      ok(`${at}: a refusal leaves nothing to press`, seen.refused);
      ok(`${at}: a network that is gone is not shown as another`,
         seen.still === 'click a network', seen.still);
      ok(`${at}: a scan can be stopped`, seen.stop === 'Stopfalse'
           && seen.stops === 'scan stop', JSON.stringify(seen));
      ok(`${at}: the charts are asked for, and the log no longer`,
         /wifi_scatter wifi_channel$/.test(seen.streams)
           && !/wifi_log/.test(seen.streams), seen.streams);
      await sleep(600);
      const charts = (await evaluate(MEASURE)).canvases;
      ok(`${at}: two charts, each of its box's size`, charts.length === 2
           && charts.every((c) => c.storeW === c.boxW && c.storeH === c.boxH
                                   && c.boxH > 50), JSON.stringify(charts));
      await evaluate(`document.getElementById('wifi-charts').click();
        window.__wifi.done(); true`);
      await sleep(600);
      await evaluate(`document.getElementById('tab-wifi').click(); true`);
      ok(`${at}: the server opens it`, await settled());
      await sleep(600);
      const why = await evaluate(
        `document.getElementById('wifi-note').textContent`);
      ok(`${at}: over a capture of something else it says why not`,
         /^WiFi takes 20 MS\/s, and this capture/.test(why), why);
      await evaluate(`document.getElementById('tab-scope').click(); true`);
      await settled();
    }
    /* The GPS tab, which a capture has none of: it is not offered, and its
       readings are put through the view. */
    {
      const at = `${size.w}x${size.h} gps`;
      ok(`${at}: no GPS, no tab`,
         await evaluate(`document.getElementById('tab-gps').hidden`));
      await evaluate(PLANT_GPS);
      await sleep(600);
      const m = await evaluate(MEASURE);
      ok(`${at}: one panel, and the page does not scroll`,
         m.shownPanels === 1 && m.scrollHeight <= m.clientHeight,
         JSON.stringify(m));
      for (const c of m.canvases)
        ok(`${at}: ${c.id} store matches its box`,
           c.storeW === c.boxW && c.storeH === c.boxH && c.boxH > 60,
           JSON.stringify(c));
      ok(`${at}: three charts`, m.canvases.length === 3);
      const fits = await evaluate(`(function(){
        const p=document.getElementById('gps-rows')
          .closest('div[style*="overflow:auto"]');
        return {wide:p.scrollWidth<=p.clientWidth,
          rows:document.getElementById('gps-rows').textContent}; })()`);
      ok(`${at}: the readings fit their column`,
         fits.wide && /0\.6 ms ahead of GPS/.test(fits.rows),
         JSON.stringify(fits));
      const spot = (f) => evaluate(`(function(){
        const c=document.getElementById('gps-crystal');
        const r=c.getBoundingClientRect(), p=chartArea(c.width,c.height);
        return {x:r.left+(p.x+p.width*${f})*r.width/c.width,
                y:r.top+r.height/2}; })()`);
      const point = async (f) => {
        const { x, y } = await spot(f);
        return (await hover(x, y)).text;
      };
      const good = await point(0.9), lost = await point(208 / 359);
      ok(`${at}: a chart reads the reading under the pointer`,
         /^3[56] min ago\ncorrection   -3\.64 ppm\ncrystal   -3\.\d\d to -3\.\d\d ppm$/
           .test(good), JSON.stringify(good));
      ok(`${at}: and says there was no fix`,
         /^2\.5 h ago\ncorrection   -3\.64 ppm\nno fix$/.test(lost),
         JSON.stringify(lost));
      await hover(survey.x, 5);
      const where = await evaluate(`(function(){
        const q=(id)=>document.getElementById(id), b=q('gps-position-show');
        const text=()=>q('gps-where').textContent, g=window.__gps;
        const first=b.textContent, none=text();
        g.place({}); const unasked=text();
        b.click(); g.place({}); const shown=text(), label=b.textContent;
        g.place({known:false,note:'NOFIX'}); const lost=text();
        b.click(); const hidden=text(); g.place({}); const late=text();
        b.click(); g.place({});
        selectView(ScopeView,false); selectView(GpsView,false);
        const left=text();
        g.show({age:[0],fix:[0],satellites:[0],hdop:[null],
          crystal_low:[null],crystal_high:[null],correction:[0],
          clock_low:[null],clock_high:[null]});
        return {first,none,unasked,shown,label,lost,hidden,late,left,
                sent:g.sent}; })()`);
      ok(`${at}: the position is not there until it is asked for`,
         where.first === 'Show position' && where.none === ''
           && where.unasked === '', JSON.stringify(where));
      ok(`${at}: then it is, with its letters`,
         where.label === 'Hide position' && where.shown
           === '10.500000° S\n20.250000° E\n12 m above sea level',
         JSON.stringify(where));
      ok(`${at}: a fix that is lost takes it away`, where.lost === 'NOFIX');
      ok(`${at}: and so do hiding it and leaving the tab`,
         where.hidden === '' && where.late === '' && where.left === '',
         JSON.stringify(where));
      const asks = where.sent.filter((l) => /^subscribe/.test(l))
        .map((l) => / gps_position/.test(l));
      ok(`${at}: it is subscribed to while it is shown and no longer`,
         asks.join() === 'false,true,false,true,false,false',
         JSON.stringify(where.sent));
      await evaluate(`window.__gps.done(); true`);
      await sleep(600);
    }
    const help = await evaluate(`(function(){
      const sent=[], send=sendCommand, bad=[];
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const before=activeView;
      for (const v of VIEWS) {
        const entries=(HELP[v.id]||[]).flatMap((s)=>s[1]);
        const named=new Set();
        for (const [name,,ids] of entries)
          for (const id of (ids||'').split(' ').filter(Boolean)) {
            const e=q(id);
            named.add(id);
            if (!e) { bad.push(id+' is not on the page'); continue; }
            const label=e.tagName==='BUTTON' ? e.textContent.trim() : '';
            if (label && !name.includes(label) &&
                !/^(set-|survey-inspect)/.test(id))
              bad.push(name+' does not name '+label);
          }
        for (const e of q('panel-'+v.id).querySelectorAll(
               'button[id],input[id],select[id]'))
          if (!named.has(e.id)) bad.push(e.id+' has no help');
      }
      q('help-open').click();
      const up=!q('help').hidden, box=q('help-box').getBoundingClientRect();
      const inside=box.top>=0 && box.bottom<=innerHeight &&
                   box.left>=0 && box.right<=innerWidth;
      const press=(key)=>q('help-box').dispatchEvent(
        new KeyboardEvent('keydown',{key,bubbles:true,cancelable:true}));
      for (let i=0;i<9;i++) press('ArrowLeft');
      press('Escape');
      sendCommand=send;
      return {bad,up,inside,closed:q('help').hidden,sent,
              same:before===activeView}; })()`);
    ok(`${size.w}x${size.h}: the help names every control and no other`,
       help.bad.length === 0, JSON.stringify(help.bad));
    ok(`${size.w}x${size.h}: and opens and closes without a command sent`,
       help.up && help.inside && help.closed && help.same
         && help.sent.length === 0, JSON.stringify(help));
    const places = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const st=(site,sites)=>window.__render.call(SurveyView,{kind:'state',
        state:{type:'survey_state',status:'',candidate_count:0,candidates:[],
        bands:[],installation:[site,'whip'],sites,antennas:['whip']}});
      const odd='<img src=x onerror=alert(1)>';
      st('desk',['desk',odd]);
      const shown=q('survey-site').value, m=q('survey-site-menu');
      const names=[...m.options].map((o)=>o.value), html=m.querySelector('img');
      m.value=odd; m.dispatchEvent(new Event('change'));
      const picked=q('survey-site').value;
      q('survey-site').value='roof';
      q('survey-site').dispatchEvent(new Event('change'));
      st('roof',['roof','desk',odd]);
      sendCommand=send;
      return {shown,names,html:!!html,picked,sent,odd,
              grown:[...m.options].map((o)=>o.value)[1]}; })()`);
    ok(`${size.w}x${size.h}: a site can be picked, or a new one typed`,
       places.shown === 'desk' && places.names[2] === places.odd
         && places.picked === places.odd && !places.html
         && places.sent.join('|') ===
              'survey site ' + places.odd + '|survey site roof'
         && places.grown === 'roof', JSON.stringify(places));
    const options = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const gsm=(over)=>GsmView.render({kind:'state',state:Object.assign(
        {type:'gsm_state',sch:'idle',bcch:'none',channels:'',neighbours:'',arfcn:0,
         have_scan:false,scanning:false,step:1,step_count:9},over)});
      const adsb=(hold)=>AdsbView.render({kind:'state',state:{type:'adsb_state',
        ready:true,readiness:'ready',log:[],hold,trace:'x',trace_ok:true}});
      gsm({filter:true,fncfo:false,trellis:true});
      const pressed=(id)=>q(id).getAttribute('aria-pressed');
      const state=['filter','fncfo','trellis'].map((n)=>pressed('gsm-'+n));
      for (const n of ['filter','fncfo','trellis']) q('gsm-'+n).click();
      adsb(false); q('adsb-hold').click(); adsb(true); q('adsb-hold').click();
      q('gsm-amp').click(); const amp=pressed('gsm-amp'); q('gsm-amp').click();
      q('gsm-derot').click(); const derot=pressed('gsm-derot');
      q('gsm-derot').click();
      sendCommand=send;
      return {state:state.join(),amp,derot,sent:sent.join()}; })()`);
    ok(`${size.w}x${size.h}: the decode switches show and ask the server`,
       options.state === 'true,false,true' && options.sent === 'gsm filter off,'
         + 'gsm fncfo on,gsm trellis off,adsb hold on,adsb hold off',
       JSON.stringify(options));
    // The reader's cell stays theirs when a scan puts another above it.
    const cells = await evaluate(`(function(){
      const cell=(pci,hz)=>({hz,pci,pss:0.5,sss:0.5,broadcast:'read',
        operators_read:true,operators:'001-01',tracking_areas:'1',
        cell_identities:'2',facts:['fact of '+pci,'so'],entry:pci,
        watched:false,sib1_says:'',blocks:{note:'',rows:[]}});
      const nr=(list)=>NrView.render({kind:'state',state:{type:'nr_state',
        band:78,lower_hz:3.3e9,upper_hz:3.8e9,can_start:true,scanning:false,
        ended_badly:false,note:'',marks:[],watch_note:'',bands:[],
        measures:[],facts_said:1,fact_names:['name','heard'],cells:list}});
      const text=()=>document.getElementById('nr-which').textContent+'/'
        +document.getElementById('nr-facts').textContent+'/'
        +document.getElementById('nr-search-facts').textContent;
      const n=${size.w}, a=cell(n,3.5e9), b=cell(n+1,3.6e9), said=[];
      nr([a,b]); said.push(text());
      document.getElementById('nr-rows').rows[1].click(); said.push(text());
      nr([cell(1,3.4e9),a,b]); said.push(text());
      nr([a]); said.push(text());
      return said.join('|'); })()`);
    ok(`${size.w}x${size.h}: the 5G panel follows the row picked`,
       cells === [[size.w, 5], [size.w + 1, 6], [size.w + 1, 6], [size.w, 5]]
         .map(([pci, at]) => `PCI ${pci} at 3${at}00.00 MHz/namefact of ${pci}/heardso`)
         .join('|'), cells);
    // A pick goes to the receiver, except while a scan has it; and when the
    // receiver goes to another cell the panel goes too.
    const picks = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const cell=(pci,entry,watched)=>({hz:3.5e9,pci,pss:0.5,sss:0.5,
        broadcast:'read',operators_read:true,operators:'001-01',
        tracking_areas:'1',cell_identities:'2',facts:['x','y'],entry,watched,
        sib1_says:'says '+pci,blocks:{note:'more',
          rows:[{on_demand:true,
            text:['SIB'+pci,'1','160 ms','on demand','words']}]}});
      const nr=(scanning,list)=>NrView.render({kind:'state',state:{
        type:'nr_state',band:28,lower_hz:7.5e8,upper_hz:8e8,can_start:true,
        scanning,ended_badly:false,note:'',marks:[],watch_note:'note',
        other_note:'other',measured:false,bands:[28,78],measures:[['m','1','2','3','4']],facts_said:1,fact_names:['name','heard'],
        cells:list}});
      const q=(id)=>document.getElementById(id);
      const n=${size.w}+5000;
      nr(true,[cell(n,4,false),cell(n+1,2,false)]);
      q('nr-rows').rows[1].click();
      nr(false,[cell(n,4,false),cell(n+1,2,false)]);
      q('nr-rows').rows[1].click();
      q('nr-bands').querySelector('button').click();
      const panel=()=>q('nr-measures').textContent+q('nr-watch').textContent;
      const before=panel();
      nr(false,[cell(n,4,true),cell(n+1,2,false)]);
      const after=panel();
      NrView.render({kind:'nr_pss',data:[0.5,1,0.5]});
      const drawn=()=>q('nr-c-pss').series.data.length;
      const charted=drawn();
      nr(false,[cell(n,4,false),cell(n+1,2,true)]);
      const cleared=drawn();
      nr(false,[cell(n,4,true),cell(n+1,2,false)]);
      sendCommand=send;
      return [sent.join(),before,after,
              q('nr-sib1').textContent,charted,cleared,
              q('nr-blocks-rows').textContent+q('nr-blocks-note').textContent]
        .join('|'); })()`);
    ok(`${size.w}x${size.h}: a cell picked on the 5G page is measured`,
       picks === 'nr cell 2,nr cell 2,nr band 28|m--------other|m1234note|says '
         + `${size.w + 5000}|3|0|SIB${size.w + 5000}1160 mson demandwordsmore`,
       picks);
    ok(`${size.w}x${size.h}: and Amp and Derot are the page's own`,
       options.amp === 'false' && options.derot === 'true',
       JSON.stringify(options));
    const refs = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const st=(o)=>CalibrationView.render({kind:'state',state:o});
      // Shown for the click, which needs a laid-out canvas.
      const p=q('panel-calibration'), was=p.hidden;
      p.hidden=false;
      const power=new Array(125).fill(-300), conf=new Array(125).fill(0);
      for (let a=1;a<125;a++) power[a]=-90+a%7;
      const gsm=(scanning)=>st({type:'gsm_state',arfcn:0,have_scan:true,
        scanning,power,bcch_confidence:conf,
        bcch_min_confidence:0.85});
      const lte=(found)=>st({type:'lte_state',bands:[20,8],found});
      st({type:'receiver_state',live:true});
      q('cal-arfcn').value='69'; q('cal-gsm').click();
      q('cal-earfcn').value='3625'; q('cal-lte').click();
      q('cal-auto').click();
      q('cal-scan-gsm').click();
      gsm(true); q('cal-stop').disabled=false; q('cal-stop').click();
      gsm(false);
      const c=q('cal-scan'), r=c.getBoundingClientRect();
      c.dispatchEvent(new MouseEvent('click',{bubbles:true,
        clientX:r.left+52+(r.width-52)*72.5/124,clientY:r.top+9}));
      lte([{earfcn:6200,hz:796e6,pci:28,pss:0.8}]);
      q('cal-bands').querySelector('[data-band="8"]').click();
      q('cal-cells').querySelector('td').click();
      lte([]);
      p.hidden=was;
      sendCommand=send;
      return {sent:sent.join()};
    })()`);
    ok(`${size.w}x${size.h}: Calibration names, scans for and picks a reference`,
       refs.sent === 'calibrate arfcn 69,calibrate earfcn 3625,'
         + 'calibrate auto,calibrate scan-gsm,calibrate stop,calibrate arfcn 73,'
         + 'calibrate scan-lte 8,calibrate earfcn 6200', JSON.stringify(refs));
    const header = await evaluate(`(function(){
      renderCorrection({health:'drifting',text:'<b>x</b>'});
      const c=document.getElementById('correction');
      const out={text:c.textContent,color:getComputedStyle(c).color};
      const rx=(live)=>SrdView.render({kind:'state',state:{
        type:'receiver_state',live,center_hz:434000000,
        sample_rate_hz:2000000}});
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const f={hz:433920000.4,at:1,kind:'FULL',text:'',marker:''};
      SrdView.render({kind:'state',state:Object.assign({},
        window.__srd||{},{type:'srd_state',log:[f],have_parameters:false})});
      const row=()=>document.querySelector('#srd-rows tr td');
      if (row()) {
        rx(true); row().click(); row().click();
        rx(false); row().click(); row().click();
      } else out.none=true;
      sendCommand=send;
      out.sent=sent.join();
      return out; })()`);
    ok(`${size.w}x${size.h}: every tab says what the correction is worth`,
       header.text === 'correction: <b>x</b>'
         && header.color === 'rgb(255, 105, 100)', JSON.stringify(header));
    ok(`${size.w}x${size.h}: an SRD row tunes to where it was heard, once`,
       header.sent === 'srd tune 433920000', JSON.stringify(header));
    // Settings says what is staged four times a second, and not over what
    // somebody is typing.
    const typing = await evaluate(`(function(){
      const ppm=document.getElementById('set-ppm'), was=activeView;
      selectView(SettingsView, true);
      const v={ppm:'5',ppm_note:'',gain:'a',fft:'f',fft_size:2048};
      const say=()=>SettingsView.render({kind:'state',state:{
        type:'settings_state',dirty:false,staged:v,error:'',
        notice:'',applied:{ppm:5,gain:'a',fft_size:2048}}});
      ppm.blur(); say();
      const out=[ppm.value];
      ppm.focus(); ppm.value='-3.'; say(); out.push(ppm.value);
      ppm.blur(); say(); out.push(ppm.value);
      selectView(was, true);
      return out.join(); })()`);
    ok(`${size.w}x${size.h}: a correction being typed is left alone`,
       typing === '5,-3.,5', typing);
    // What a broadcast says is text, wherever it is written.
    const said = await evaluate(`(function(){
      const q=(id)=>document.getElementById(id);
      const bad='<img src=x onerror=1>';
      FmView.render({kind:'state',state:{type:'fm_state',pilot_coherence:0,
        rt_valid:true,rt:bad,ps_valid:true,ps:bad,stations:[{hz:98e6,name:bad,
          dbfs:-40,stereo:true,rds:true,pi:0,pi_valid:false}]}});
      const panel=q('fm-waterfall').closest('#panels > div');
      const times=panel.textContent.split(bad).length-1;
      return {images:panel.querySelectorAll('img').length,times}; })()`);
    ok(`${size.w}x${size.h}: a station name that is markup is drawn as text`,
       said.images === 0 && said.times >= 3, JSON.stringify(said));
    // A picked row stays the picked one as new ones arrive above it.
    const slide = await evaluate(`(function(){
      const out={};
      const row=(n)=>({at:n,hz:433e6+n,kind:'FULL',mcc:n,mnc:1,colour:1,la:1,
        bursts:1,blocks:1,broadcast:1});
      const show=(view,type,list)=>view.render({kind:'state',state:{type,
        have_parameters:false,now_seconds:9,lock:0,offset_hz:0,log:list}});
      for (const [id,view] of [['srd',SrdView],['tetra',TetraView]]) {
        const rows=()=>[...document.getElementById(id+'-rows').children];
        const lit=()=>rows().findIndex((r)=>r.style.background!=='');
        try {
          show(view,id+'_state',[row(2),row(1)]);
          rows()[1].click();
          const before=lit();
          show(view,id+'_state',[row(3),row(2),row(1)]);
          out[id]=before+','+lit();
          rows()[2].click();
        } catch (e) { out[id]=String(e); }
      }
      return out; })()`);
    ok(`${size.w}x${size.h}: a picked row stays picked as the log grows`,
       slide.srd === '1,2' && slide.tetra === '1,2', JSON.stringify(slide));
    const clock = await evaluate(`(function(){
      const hud=document.getElementById('hud');
      const state={type:'receiver_state',screen:activeView.id,live:true,
        center_hz:98e6,sample_rate_hz:2e6,ppm:0,tuning_generation:0,
        recording:{},correction:null,signal:null,clock:'own crystal, <b>x</b>'};
      const was=hud.innerHTML, out={};
      handleState(state);
      out.said=hud.textContent.includes('clock: own crystal, <b>x</b>');
      state.clock=''; handleState(state);
      out.silent=!hud.textContent.includes('clock');
      hud.innerHTML=was;
      return out; })()`);
    ok(`${size.w}x${size.h}: the clock is said by a receiver that can tell`,
       clock && clock.said && clock.silent, JSON.stringify(clock));
    const rec = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const views={gsm:GsmView,lte:LteView,adsb:AdsbView,srd:SrdView};
      const rx=(active)=>({kind:'state',state:{type:'receiver_state',live:true,
        center_hz:434000000,sample_rate_hz:2000000,recording:{active,
        seconds:0.4,path:'captures/x.bin',error:''}}});
      q('srd-seconds').value='0.5';
      let busy=true;
      for (const v in views) {
        views[v].render(rx(false)); q(v+'-record').click();
        views[v].render(rx(true)); busy=busy&&q(v+'-record').disabled;
        views[v].render(rx(false));
      }
      const auto=q('srd-autosave'); auto.click();
      sendCommand=send;
      const r=rx(false).state.recording;
      return {busy,sent:sent.join(),none:recordingText({path:''}),
        done:recordingText(r),bad:recordingText(Object.assign(r,
          {error:'stopped short'}))};
    })()`);
    ok(`${size.w}x${size.h}: four views record, and the page says how it went`,
       rec.busy && rec.none === '' && /^saved captures/.test(rec.done)
         && /stopped short/.test(rec.bad)
         && rec.sent === 'gsm record,lte record,adsb record,srd record 0.5,'
           + 'srd autosave on', JSON.stringify(rec));
    const whose = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const none={min:0,mean:0,max:0,count:0}, stats={};
      for (const n of ['frequency_khz','pss','sss','rsrp_dbfs','rsrq_db',
                       'sinr_db','delay_ns','spread_ns','drift_hz','ports'])
        stats[n]=none;
      const silent={offer:'--',no_list:'--',frequencies:[]};
      const show=(more)=>LteView.render({kind:'state',state:Object.assign({
        type:'lte_state',bands:[],found:[],findings:[],stats,on_grid:true,
        cell_valid:true,pci:1,crystal_ppm:0,cell_age_seconds:0,
        mib_valid:true,bandwidth_rb:50,bandwidth_mhz:9,mib_age_seconds:0,
        sib1_valid:false,sib1_note:'',sib1_reading:false,
        sib1_can_read_again:false,centre_hz:8e8,nr:silent,
        blocks:{note:'',rows:[]}},more)});
      const rows=()=>q('lte-mib-rows').textContent;
      const again=()=>q('lte-again').style.display!=='none';
      show({sib1_note:'reading',sib1_reading:true});
      const out={reading:q('lte-sib1-note').textContent==='reading'
        && !again() && !/MCC/.test(rows())};
      show({sib1_valid:true,sib1_can_read_again:true,operators:'001 / 01',
        tracking_area:7,lte_cell_identity:9,barred:true});
      out.answered=rows().includes('001 / 01') && /barredyes/.test(rows())
        && again() && q('lte-sib1-note').hidden;
      q('lte-again').click();
      show({});
      out.gone=!/MCC/.test(rows()) && !again();
      const cell=(pci,more)=>Object.assign({earfcn:6300,hz:8.06e8,pci,pss:0.5,
        sss_margin:0.1,operators_read:false,operators:'not asked',
        tracking_area:'--',cell_identity:'--',nr:silent},more);
      show({found:[cell(1,{}),cell(2,{})]});
      show({found:[cell(1,{}),cell(2,{operators_read:true,
        operators:'001-01',tracking_area:'7',cell_identity:'9',nr:{offer:'offered',
          no_list:'',frequencies:[{hz:783750000,label:'x',refused:''}]}})]});
      out.listed=[...q('lte-scan-rows').children].map((tr)=>
        [...tr.children].slice(2,6).map((td)=>td.textContent).join()).join('|');
      q('lte-scan-rows').querySelector('button').click();
      out.row=sent.pop();
      show({});
      const here=()=>[...q('lte-here').querySelectorAll('button')];
      sent.push('/');
      show({here:[{pci:59,shown:true,picked:false,operators:'001-01'},
                  {pci:158,shown:false,picked:false,operators:''}]});
      out.here=here().map((b)=>b.textContent).join('|');
      here()[1].click();
      show({cell_under:'Under 59.',
        here:[{pci:59,shown:false,picked:false,operators:'001-01'},
              {pci:158,shown:true,picked:true,operators:''}]});
      out.under=q('lte-cell-note').textContent.endsWith('Under 59.');
      here()[1].click();
      show({});
      out.emptied=q('lte-here').textContent;
      const before=sent.length;
      show({nr:{offer:'offered',no_list:'',frequencies:[
          {hz:3620640000,label:'one',refused:''},
          {hz:4e9,label:'two',refused:'why'}]},
        blocks:{note:'',rows:[{on_demand:false,
          text:['SIB2','1','80 ms','broadcast','words']}]}});
      const named=[...q('lte-nr').querySelectorAll('button')];
      named[0].click();
      out.nr=[named.length,sent.splice(before).join(),
        /offered/.test(q('lte-nr').textContent),
        q('lte-nr').textContent.includes('two (why)'),
        q('lte-blocks-rows').textContent].join('|');
      show({});
      sendCommand=send;
      const at=sent.indexOf('/');
      out.picks=sent.slice(at+1).join();
      return Object.assign(out,{sent:sent.slice(0,at).join()}); })()`);
    ok(`${size.w}x${size.h}: LTE lists the carrier's cells and shows the one `
         + 'picked', whose && whose.here === '59 \u00b7 001-01|158'
         && whose.under && whose.picks === 'lte cell 158,lte any'
         && whose.emptied === 'Cells here: --',
       JSON.stringify(whose));
    ok(`${size.w}x${size.h}: LTE opens a 5G frequency, or says why not`,
       whose && whose.nr === '1|nr at 3620640000|true|true|'
         + 'SIB2180 msbroadcastwords', JSON.stringify(whose));
    ok(`${size.w}x${size.h}: an LTE scan lists whose each cell is`,
       whose && whose.listed === '1,not asked,--,--|2,001-01,7,9'
         && whose.row === 'nr at 783750000',
       JSON.stringify(whose));
    ok(`${size.w}x${size.h}: LTE says whose cell it is, or why not`,
       whose && whose.reading && whose.answered && whose.gone
         && whose.sent === 'lte again', JSON.stringify(whose));
    // Every decode view has the one switch: it changes what is drawn and what
    // is asked for, and a chart does not outlive what it was measured on.
    const switched = await evaluate(`(function(){
      const q=(id)=>document.getElementById(id), out={};
      const none={min:0,mean:0,max:0,count:0}, stats={};
      for (const n of ['frequency_khz','pss','sss','rsrp_dbfs','rsrq_db',
                       'sinr_db','delay_ns','spread_ns','drift_hz','ports'])
        stats[n]=none;
      const silent={offer:'--',no_list:'--',frequencies:[]};
      const st=(v,o)=>v.render({kind:'state',state:o});
      const tuned=(v)=>(n)=>st(v,{type:'receiver_state',live:true,
        center_hz:4e8+n*1e6,sample_rate_hz:2e6,recording:{}});
      // Another channel, or the next message about the same one.
      const gsm=(n)=>st(GsmView,{type:'gsm_state',sch:'idle',bcch:'none',
        channels:'',neighbours:'',arfcn:60+n,carrier_hz:9.4e8+n*2e5,
        have_scan:false,scanning:false,step:1,step_count:9});
      // The same carrier, and a cell the search has not named there.
      const lte=(n)=>st(LteView,{type:'lte_state',bands:[],found:[],
        findings:[],stats,on_grid:true,cell_valid:n!==2,pci:57+n*2,
        marker:n!==2?'PCI '+(57+n*2):'',marker_hz:n!==2?8e8:0,crystal_ppm:0,
        cell_age_seconds:0,mib_valid:false,sib1_valid:false,sib1_note:'',
        sib1_reading:false,sib1_can_read_again:false,centre_hz:8e8,nr:silent,
        here:[],blocks:{note:'',rows:[]}});
      const nr=(n)=>st(NrView,{type:'nr_state',band:78,lower_hz:3.3e9,
        upper_hz:3.8e9,can_start:true,scanning:false,ended_badly:false,note:'',
        marks:[],watch_note:'',other_note:'',measured:true,bands:[],
        measures:[],facts_said:0,fact_names:[],cells:[{hz:3.5e9,pci:n,pss:0.5,
        sss:0.5,broadcast:'read',operators_read:false,operators:'',
        tracking_areas:'',cell_identities:'',facts:[],entry:0,watched:true,
        sib1_says:'',blocks:{note:'',rows:[]}}]});
      const views=[
        ['gsm',GsmView,gsm,{kind:'gsm_corr',data:[0,1,0]},'gsm-c-corr'],
        ['adsb',AdsbView,tuned(AdsbView),
         {kind:'adsb_confidence',data:[0,1,0]},'adsb-c-conf'],
        ['tetra',TetraView,tuned(TetraView),
         {kind:'tetra_profile',profile:[0,1,0]},'tetra-c-profile'],
        ['srd',SrdView,tuned(SrdView),{kind:'srd_chips',chips:[0,1,0]},
         'srd-c-chips'],
        ['lte',LteView,lte,{kind:'lte_pss',data:[0,1,0]},'lte-c-pss'],
        ['nr',NrView,nr,{kind:'nr_pss',data:[0,1,0]},'nr-c-pss'],
        ['fm',FmView,tuned(FmView),{kind:'fm_audio',wave:[0,1,0]},
         'fm-c-wave']];
      for (const [id,view,subject,chart,canvas] of views) {
        const drawn=()=>(q(canvas).series||{data:[]}).data.length;
        const main=q(id==='fm'?'fm-main':id+'-waterfall-wrap');
        const look=()=>[main.style.display,main.hidden,
          q(id+'-charts-grid').style.display,q(id+'-charts-grid').hidden,
          view.streams.includes('waterfall'),
          view.streams.includes(chart.kind),
          q(id+'-charts').textContent].join();
        const said=[look()];
        subject(1);
        q(id+'-charts').click(); said.push(look());
        view.render(chart); said.push(drawn());
        subject(1); said.push(drawn());
        subject(2); said.push(drawn());
        // Two LTE cells can take turns in every block, and each that is heard
        // brings charts of its own: nothing goes blank between them.
        if (id === 'lte') {
          lte(1); view.render(chart); lte(3);
          if (drawn() !== 3) said.push('blank between two cells');
        }
        view.render(chart);
        q(id+'-charts').click(); said.push(look());
        // Nothing is drawn behind the waterfall, so what was there goes.
        q(id+'-charts').click(); said.push(drawn());
        q(id+'-charts').click();
        out[id]=said.join('|');
      }
      return out; })()`);
    for (const id of ['gsm', 'adsb', 'tetra', 'srd', 'lte', 'nr', 'fm']) {
      const open = id === 'gsm' ? 'Show burst charts' : 'Show charts';
      const back = id === 'fm' ? 'Show signal' : 'Show waterfall';
      const signal = 'flex,false,none,true,true,false,' + open;
      ok(`${size.w}x${size.h}: ${id} switches to its charts and back, and a `
           + 'chart goes with what it was of',
         switched && switched[id] === [signal,
           'none,true,grid,false,false,true,' + back, 3, 3,
           // These two draw the last frame heard, wherever that was.
           id === 'adsb' || id === 'srd' ? 3 : 0, signal, 0]
             .join('|'), JSON.stringify(switched && switched[id]));
    }
    // Over the real link: a capture has no lock, so this is refused.
    await evaluate(`sendCommand('calibrate stage'); true`);
    await sleep(500);
    const refused = await evaluate(
      `document.getElementById('refusal').textContent`);
    ok(`${size.w}x${size.h}: a refused command says why`,
       /no stable lock/.test(refused), refused);
    // Calibration is last above, so this is the way out of it.
    await evaluate(`document.getElementById('tab-scope').click(); true`);
    ok(`${size.w}x${size.h}: leaving Calibration leaves it on the server`,
       await settled());
    await sleep(1000);
    // The Scope's gestures: a range picked with shift, the two edges typed,
    // and the keys. The rows of a retune are check-page-data's.
    const zoom = await evaluate(`(function(){
      const sent=[], send=sendCommand, hz=(id)=>+q(id).value;
      function q(id){ return document.getElementById(id); }
      sendCommand=(line)=>{ sent.push(line); };
      const c=q('spectrum'), band=q('zoom-band'), out={};
      const key=(k,more)=>window.dispatchEvent(new KeyboardEvent('keydown',
        Object.assign({key:k,cancelable:true},more)));
      const type=(id,text)=>{ q(id).focus(); q(id).value=text; q(id).blur(); };
      try {
        key('0');
        const box=c.getBoundingClientRect(), plot=chartArea(c.width,c.height);
        const x=(f)=>box.left+plot.x+plot.width*f, y=box.top+20;
        const whole=[hz('scope-start'),hz('scope-end')];
        const at=(f)=>whole[0]+(whole[1]-whole[0])*f;
        const mouse=(on,kind,f)=>on.dispatchEvent(new MouseEvent(kind,
          {bubbles:true,cancelable:true,button:0,shiftKey:true,clientX:x(f),
           clientY:y}));
        mouse(c,'mousedown',0.75); mouse(window,'mousemove',0.25);
        const b=band.getBoundingClientRect();
        out.band=!band.hidden && Math.abs(b.left-x(0.25))<2
          && Math.abs(b.right-x(0.75))<2;
        mouse(window,'mouseup',0.25);
        out.gone=band.hidden;
        out.picked=Math.abs(hz('scope-start')-at(0.25))<0.01
          && Math.abs(hz('scope-end')-at(0.75))<0.01;
        mouse(c,'mousedown',0.4); mouse(window,'mousemove',0.6);
        key('Escape'); mouse(window,'mouseup',0.6);
        out.dropped=band.hidden && Math.abs(hz('scope-start')-at(0.25))<0.01;
        type('scope-start',String(at(0.5)));
        out.typed=Math.abs(hz('scope-start')-at(0.5))<0.001
          && Math.abs(hz('scope-end')-at(0.75))<0.01;
        type('scope-start','nonsense');
        out.refused=Math.abs(hz('scope-start')-at(0.5))<0.001;
        key('+',{ctrlKey:true}); key('0',{ctrlKey:true});
        out.browsers=Math.abs(hz('scope-start')-at(0.5))<0.001;
        key('0');
        out.reset=hz('scope-start')===whole[0] && hz('scope-end')===whole[1];
        out.still=sent.length===0;
      } catch (e) { out.error=String(e); }
      sendCommand=send;
      return out;
    })()`);
    ok(`${size.w}x${size.h}: a range is picked or typed, and nothing retunes`,
       !zoom.error && Object.values(zoom).every((v) => v),
       JSON.stringify(zoom));
    const keys = await evaluate(`(function(){
      const out=[], q=(id)=>document.getElementById(id);
      const key=(k,more)=>window.dispatchEvent(new KeyboardEvent('keydown',
        Object.assign({key:k,cancelable:true},more)));
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      key('4'); out.push(activeView.id);
      key('s'); out.push(activeView.id);
      key('2',{ctrlKey:true}); out.push(activeView.id);
      q('set-ppm').focus(); key('2'); out.push(activeView.id);
      q('set-ppm').blur();
      key('2'); out.push(activeView.id);
      const cand=(hz,mark)=>({hz,power_dbfs:-50,has_carrier:false,width_hz:0,
        shape:'-',seen:'-',mark});
      const show=(index)=>window.__render.call(SurveyView,{kind:'state',state:{
        type:'survey_state',status:'',candidate_count:3,
        candidates:[cand(1e8,'signal'),cand(1.01e8,'receiver'),
                    cand(1.02e8,'empty')],
        bands:[],allocations:[],installation:[],
        detail:{selected:index>=0,index,lines:[],inspect_label:''}}});
      show(-1); key('n'); show(2); key('n'); key('p'); key('a');
      const lit=[...q('survey-rows').children].map((r)=>
        r.style.background!=='').join();
      const count=q('survey-count').textContent;
      key('h'); out.push(q('help').hidden ? 'shut' : 'help');
      closeHelp();
      sendCommand=send;
      key('1'); out.push(activeView.id);
      return {out:out.join(),sent:sent.join(),lit,count}; })()`);
    ok(`${size.w}x${size.h}: the keys open the tabs, and not while typing`,
       keys.out === 'gsm,settings,settings,settings,survey,help,scope',
       JSON.stringify(keys));
    ok(`${size.w}x${size.h}: and walk the candidates, the chosen one lit`,
       keys.sent === 'select candidate 0,select candidate 0,'
         + 'select candidate 1,survey ask' && keys.lit === 'false,false,true'
         && keys.count === '3, 1 like the receiver itself, 1 empty',
       JSON.stringify(keys));
    ok(`${size.w}x${size.h}: and the server follows them back`,
       await settled());
    await sleep(1000);
    // The signal menu: opened off a row, kept to the page that asked, and the
    // report drawn from what the server says.
    const pick = await evaluate(`(function(){
      const sent=[], send=sendCommand;
      sendCommand=(line)=>{ sent.push(line); };
      const q=(id)=>document.getElementById(id);
      const c=q('waterfall');
      const out={};
      try {
        const box=c.getBoundingClientRect();
        const at=(x,y)=>c.dispatchEvent(new MouseEvent('contextmenu',
          {bubbles:true,cancelable:true,button:2,clientX:box.left+x,
           clientY:box.top+y}));
        at(2,2);
        out.gutter=q('signal-menu').hidden;
        at(box.width/2,3);
        out.menu=!q('signal-menu').hidden;
        const open=sent[0].split(' '), hz=+open[2];
        out.asked=open.slice(0,2).join(' ')+' '+(hz>0)+' '+(+open[3]>0);
        renderSignal({hz:hz,report:null});
        q('signal-run').click();
        out.gone=q('signal-menu').hidden;
        renderSignal({hz:hz,report:[{label:'Modulation',text:'<b>x',
          tone:'verdict'}]});
        out.report=!q('signal-report').hidden
          && q('signal-box').textContent.includes('Modulation<b>x');
        q('signal-keep').click();
        renderSignal({hz:hz+1,report:null});
        out.replaced=q('signal-report').hidden;
        at(box.width/2,3);
        signalAnswered({ok:false,command:'signal open 1 1'});
        out.refused=q('signal-menu').hidden;
        at(box.width/2,3);
        window.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape'}));
        out.escaped=q('signal-menu').hidden;
        out.sent=sent.map((l)=>l.split(' ')[1]).join();
      } catch (e) { out.error=String(e); }
      sendCommand=send;
      return out;
    })()`);
    ok(`${size.w}x${size.h}: a waterfall row opens the signal menu`,
       pick.gutter && pick.menu && pick.asked === 'signal open true true'
         && pick.gone, JSON.stringify(pick));
    ok(`${size.w}x${size.h}: and the report, until another is picked`,
       pick.report && pick.replaced && pick.refused && pick.escaped
         && pick.sent === 'open,report,save,open,open,close',
       JSON.stringify(pick));
  }

  cdp.ws.close();
}

try {
  await run();
} catch (e) {
  console.log(`    FAIL  ${e.message}`);
  fail++;
} finally {
  stopChildren();
}

// The same one-line tally every C suite appends through `check_report()`
// (tests/check.h): one open/write/close so it reaches the kernel as a
// single O_APPEND write, which the kernel serialises for a regular file.
// Without it this suite runs in the gate and is missing from the gate's
// own summary -- a suite that does not count itself is a suite whose
// absence nobody notices, which is the `NOT GATED` fault wearing a
// different coat.
const tally = process.env.CHECK_TALLY;
if (tally) {
  try { appendFileSync(tally, `${pass + fail} ${fail}\n`); } catch { /* best effort */ }
}

const label = 'the browser page in a real browser';
console.log(`  ${label.padEnd(56)} ${String(pass + fail).padStart(5)} checks   `
            + (fail ? `${fail} FAILED` : 'ok'));
process.exit(fail ? 1 : 0);
