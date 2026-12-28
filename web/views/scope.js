// The Scope view (ticket 14, Phase 3's registry shape): `markup` is the
// panel's HTML, `streams` the stream names it needs beyond the shell's
// own `receiver_state`/`link_health`, `render(msg)` draws from whatever
// wire.js decoded. Wrapped in an IIFE so `ScopeView` is the only name
// this file adds to the shared global scope every concatenated file
// runs in.
//
// The spectrum, the waterfall, their axes and all the zoom/pan/scale
// gestures are lib/freqchart.js now -- the same controller every decode
// view's waterfall uses, so the gestures mean the same everywhere. This
// file is the Scope's own chrome: the centre field, the FFT stepper, and
// the vertical-scale and reset buttons.
const ScopeView = (function () {
  // The canvases are resolved lazily rather than at load time, because
  // `markup` is not in the document yet when this IIFE runs -- viewer.js
  // inserts it into `#panels` later, at `mountViews()` time.
  let els = null;
  function elements() {
    if (!els) {
      els = {
        specCanvas: document.getElementById('spectrum'),
        wfCanvas: document.getElementById('waterfall'),
        centre: document.getElementById('scope-centre'),
        tune: document.getElementById('scope-tune'),
        start: document.getElementById('scope-start'),
        end: document.getElementById('scope-end'),
        edges: document.getElementById('scope-edges'),
        fftDown: document.getElementById('scope-fft-down'),
        fftValue: document.getElementById('scope-fft'),
        fftUp: document.getElementById('scope-fft-up'),
        wfCaption: document.getElementById('scope-waterfall-caption'),
        scaleDown: document.getElementById('scope-scale-down'),
        scaleUp: document.getElementById('scope-scale-up'),
        reset: document.getElementById('scope-reset'),
        levels: document.getElementById('scope-levels'),
        source: document.getElementById('scope-source'),
        figures: document.getElementById('scope-figures'),
        magnitude: document.getElementById('scope-magnitude'),
        scatter: document.getElementById('scope-scatter'),
      };
    }
    return els;
  }

  // The transform sizes the Scope header steps through -- sdr_dsp_fft_choice()'s
  // own, the same axis settings.js lists. Listed only as the stepper's steps;
  // the server refuses a size it does not offer and says so.
  const FFT_SIZES = [256, 512, 1024, 2048, 4096, 8192, 16384];

  function stepFromList(list, current, by) {
    const i = list.indexOf(current);
    const next = i < 0 ? 0 : Math.min(list.length - 1, Math.max(0, i + by));
    return list[next];
  }

  // The window's Scope header colours, as the hex of their exact RGB, matching
  // the survey view's controls so the two tabs read alike.
  const PANEL_EDGE = '#526d7e';
  const CAPTION = '#ebf2f6';
  const LABEL = '#a6bcc9';
  const VALUE = '#ebf2f6';

  // Which verdict it is, the server decides.
  const LEVEL_COLOR = { healthy: '#5adca4', 'low headroom': '#fabe4a',
                        clipping: '#ff665e' };

  function send(line) {
    if (typeof sendCommand === 'function') sendCommand(line);
  }

  let centreField = null;
  // The transform size the receiver reports in use, so the stepper steps from
  // the server's truth rather than guessing.
  let lastFftSize = null;

  function stepFft(by) {
    const from = lastFftSize || 2048;
    const next = stepFromList(FFT_SIZES, from, by);
    // `fft` is the this-run-only size (view_scope.c's stepper), not `set fft` +
    // `apply`, which persists. The server refuses a size it does not offer.
    if (next !== from) send('fft ' + next);
  }

  // The spectrum, the waterfall and every gesture. retune on: a pan past the
  // received edge retunes the receiver, which on the Scope is always allowed.
  const chart = createFreqChart({ hasSpectrum: true, retune: true });

  // The two edges of what is on screen. They follow every zoom and pan, and
  // typing in one moves it; neither moves the receiver, so the chart goes as
  // far as what is being received and the fields then say how far that was.
  function showEdges() {
    const e = elements();
    for (const [field, hz] of [[e.start, chart.viewLowerHz()],
                               [e.end, chart.viewUpperHz()]]) {
      const text = (hz / 1e6).toFixed(4);
      if (document.activeElement !== field && field.value !== text)
        field.value = text;
    }
  }
  function commitEdges() {
    const e = elements();
    const lower = parseMHz(e.start.value), upper = parseMHz(e.end.value);
    if (lower !== null && upper !== null && lower < upper)
      chart.zoomTo(lower, upper);
    showEdges();
  }

  // Which of the window's three Scope views is up. It is this page's choice:
  // it changes what is subscribed and drawn, never the receiver.
  const STREAMS = { spectrum: ['spectrum', 'waterfall'],
                    magnitude: ['magnitude'], scatter: ['scatter'] };
  const streams = STREAMS.spectrum.slice();
  let shown = 'spectrum';

  // The window's starting scales and step (view_scope_defaults(),
  // SCALE_FACTOR).
  const UPPER = 64, LIMIT = 0.5, SCALE_FACTOR = 0.8;
  let upper = UPPER, limit = LIMIT;
  let block = null;       // the latest magnitude message
  let blocks = [];        // the last second of scatter messages

  function show(name) {
    shown = name;
    block = null; blocks = [];
    elements().edges.style.display = name === 'spectrum' ? '' : 'none';
    for (const k in STREAMS) {
      const on = k === name;
      document.getElementById('scope-' + k + '-box').style.display =
        on ? 'flex' : 'none';
      const b = document.getElementById('scope-view-' + k);
      b.style.background = on ? '#2b4152' : '#1b2836';
      b.setAttribute('aria-pressed', on);
    }
    // In place: the registry holds this array.
    streams.splice(0, streams.length, ...STREAMS[name]);
    if (typeof subscribeToActiveView === 'function') subscribeToActiveView();
    if (typeof resizeActiveView === 'function') resizeActiveView();
    drawShown();
  }

  function drawShown() {
    const e = elements();
    if (shown === 'magnitude') {
      drawMagnitudeChart(e.magnitude, block, upper);
      e.figures.textContent = block ? 'minimum ' + block.min.toFixed(2)
        + '   mean ' + block.mean.toFixed(2)
        + '   maximum ' + block.max.toFixed(2) + ' sample units' : '--';
    } else if (shown === 'scatter') {
      drawScatterChart(e.scatter, blocks, limit, performance.now() / 1000);
    }
  }

  function rescale(up) {
    const by = up ? SCALE_FACTOR : 1 / SCALE_FACTOR;
    if (shown === 'spectrum') {
      if (up) chart.scaleUp(); else chart.scaleDown();
    } else if (shown === 'magnitude') {
      const most = block ? block.physicalMax : upper;
      upper = Math.max(1, Math.min(most, upper * by));
    } else {
      limit = Math.max(0.01, Math.min(1, limit * by));
    }
    drawShown();
  }

  function reset() {
    if (shown === 'spectrum') chart.resetZoom();
    else if (shown === 'magnitude') upper = UPPER;
    else limit = LIMIT;
    drawShown();
  }

  // The scale and reset keys for the two charts lib/freqchart.js does not
  // draw; it answers them itself for the spectrum.
  function onKey(ev) {
    if (shown === 'spectrum' || !active()) return;
    if (ev.key === '+' || ev.key === '=') rescale(true);
    else if (ev.key === '-' || ev.key === '_') rescale(false);
    else if (ev.key === '0') reset();
    else return;
    ev.preventDefault();
  }

  // The keys act only on the Scope, and only when no field is taking typed
  // input -- input_view_keys_live / input_scale_keys, in the browser.
  function active() {
    const p = document.getElementById('panel-scope');
    if (!p || p.hidden) return false;
    const a = document.activeElement;
    return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA' ||
                   a.isContentEditable));
  }

  const BOX = (name, display) => '<div id="scope-' + name + '-box" '
    + 'style="display:' + display + ';flex-direction:column;flex:1 1 0;'
    + 'min-height:0">';

  return {
    id: 'scope',
    label: 'Scope',
    streams: streams,
    // Each canvas is matched to what CSS laid it out at, then everything is
    // redrawn -- a fit clears the canvas, so the traces and both axes have to
    // be drawn again whether or not the geometry changed.
    resize() {
      const { specCanvas, wfCanvas } = elements();
      const spec = measure(specCanvas), wfBox = measure(wfCanvas);

      fitCanvas(specCanvas, spec.width, spec.height);
      fitCanvas(wfCanvas, wfBox.width, wfBox.height);
      chart.resize();
      for (const c of [elements().magnitude, elements().scatter]) {
        const box = measure(c);
        fitCanvas(c, box.width, box.height);
      }
      drawShown();
    },
    mounted() {
      const e = elements();
      centreField = createTuneField({ input: e.centre, button: e.tune,
        onTune: (text) => send('tune ' + text) });
      for (const field of [e.start, e.end]) {
        // Left as it was found, it zooms nowhere: what it shows is rounded.
        let found = '';
        field.addEventListener('focus', () => { found = field.value; });
        field.addEventListener('blur', () => {
          if (field.value !== found) commitEdges(); else showEdges();
        });
        field.addEventListener('keydown', (ev) => {
          if (ev.key === 'Enter') field.blur();
        });
      }
      e.fftDown.addEventListener('click', () => stepFft(-1));
      e.fftUp.addEventListener('click', () => stepFft(1));
      e.scaleDown.addEventListener('click', () => rescale(false));
      e.scaleUp.addEventListener('click', () => rescale(true));
      e.reset.addEventListener('click', reset);
      for (const k in STREAMS)
        document.getElementById('scope-view-' + k)
          .addEventListener('click', () => show(k));
      window.addEventListener('keydown', onKey);
      bindReadout(e.magnitude, (x, y) => {
        const p = chartArea(e.magnitude.width, e.magnitude.height);
        const f = (x - p.x) / p.width;
        if (!block || f < 0 || f >= 1 || y >= p.height) return null;
        return (f * block.durationMs).toFixed(3) + ' ms   '
          + block.peaks[Math.floor(f * block.peaks.length)].toFixed(2);
      });
      bindReadout(e.scatter, (x, y) => {
        const p = chartArea(e.scatter.width, e.scatter.height);
        const i = ((x - p.x) / p.width * 2 - 1) * limit;
        const q = (1 - y / p.height * 2) * limit;
        if (Math.abs(i) > limit || Math.abs(q) > limit) return null;
        return 'I ' + i.toFixed(3) + '   Q ' + q.toFixed(3) + '   magnitude '
          + Math.hypot(i, q).toFixed(3);
      });
      chart.mount({ specCanvas: e.specCanvas, wfCanvas: e.wfCanvas,
                    isActive: () => shown === 'spectrum' && active(),
                    onRedraw: showEdges });
    },
    markup:
      '<div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap;'
      + 'flex:0 0 auto;margin-bottom:6px">'
      + '<span>' + ['magnitude', 'spectrum', 'scatter'].map((k) =>
          '<button id="scope-view-' + k + '" aria-pressed="'
          + (k === 'spectrum') + '" style="background:'
          + (k === 'spectrum' ? '#2b4152' : '#1b2836') + ';color:' + CAPTION
          + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;'
          + 'font:inherit;cursor:pointer">' + k[0].toUpperCase() + k.slice(1)
          + '</button>').join('') + '</span>'
      + '<label style="color:' + LABEL + '">centre <input id="scope-centre" '
      + 'size="10" style="background:#16222e;color:' + VALUE
      + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;padding:3px 6px">'
      + ' MHz</label>'
      + '<button id="scope-tune" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;font:inherit;'
      + 'cursor:pointer">Tune</button>'
      + '<span id="scope-edges">' + ['start', 'end'].map((k) =>
          '<label style="color:' + LABEL + ';margin-right:8px">' + k
          + ' <input id="scope-' + k + '" size="9" style="background:#16222e;'
          + 'color:' + VALUE + ';border:1px solid ' + PANEL_EDGE
          + ';font:inherit;padding:3px 6px"></label>').join('') + '</span>'
      + '<span style="color:' + LABEL + ';margin-left:8px">FFT</span>'
      + '<button id="scope-fft-down" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 10px;font:inherit;'
      + 'cursor:pointer">‹</button>'
      + '<span id="scope-fft" style="color:' + VALUE + ';min-width:48px;'
      + 'display:inline-block;text-align:center">—</span>'
      + '<button id="scope-fft-up" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 10px;font:inherit;'
      + 'cursor:pointer">›</button>'
      + '<span style="color:' + LABEL + '">points</span>'
      + '<span style="color:' + LABEL + ';margin-left:8px">scale</span>'
      + '<button id="scope-scale-down" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 10px;font:inherit;'
      + 'cursor:pointer">−</button>'
      + '<button id="scope-scale-up" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 10px;font:inherit;'
      + 'cursor:pointer">+</button>'
      + '<button id="scope-reset" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;font:inherit;'
      + 'cursor:pointer;margin-left:8px">Reset zoom</button>'
      + '</div>' +
      '<div class="label" style="display:flex;gap:20px;'
      + 'justify-content:space-between;white-space:pre;min-height:1.2em">'
      + '<span id="scope-levels" style="flex:0 1 auto;overflow:hidden"></span>'
      + '<span id="scope-source" style="flex:0 1 auto;min-width:0;'
      + 'overflow:hidden;text-overflow:ellipsis"></span></div>' +
      BOX('spectrum', 'flex') +
      '<div class="label">spectrum (average: cyan, peak hold: orange) — scroll '
      + 'to zoom, drag to pan, shift-drag to pick a range; arrows zoom/pan, '
      + '+/− scale, 0 reset</div>' +
      '<canvas id="spectrum" style="flex:1 1 0;min-height:110px;width:100%;'
      + 'margin-bottom:10px"></canvas>' +
      '<div class="label" id="scope-waterfall-caption">waterfall</div>' +
      '<canvas id="waterfall" style="flex:1 1 0;min-height:110px;width:100%">'
      + '</canvas></div>'
      + BOX('magnitude', 'none')
      + '<div class="label">magnitude over one sample block, the highest in '
      + 'each step -- +/− scale, 0 reset</div>'
      + '<div id="scope-figures" class="label" style="white-space:pre">--</div>'
      + '<canvas id="scope-magnitude" style="flex:1 1 0;min-height:110px;'
      + 'width:100%"></canvas></div>'
      + BOX('scatter', 'none')
      + '<div class="label">scatter, I across and Q up, in units of full scale; '
      + 'the last second, fading -- +/− scale, 0 reset</div>'
      + '<canvas id="scope-scatter" style="flex:1 1 0;min-height:110px;'
      + 'width:100%"></canvas></div>',
    render(msg) {
      if (msg.kind === 'spectrum') chart.renderSpectrum(msg.average, msg.peak);
      else if (msg.kind === 'waterfall_row') chart.renderRow(msg.row, msg.at);
      else if (msg.kind === 'magnitude') {
        // A message sent before the view changed is still on its way.
        if (shown === 'magnitude') { block = msg; drawShown(); }
      } else if (msg.kind === 'scatter') {
        if (shown !== 'scatter') return;
        const now = performance.now() / 1000;
        blocks = blocks.filter((b) => now - b.at <= SCATTER_SECONDS);
        blocks.push({ i: msg.i, q: msg.q, at: now });
        drawShown();
      } else if (msg.kind === 'state' && msg.state.type === 'receiver_state') {
        const e = elements();
        const hz = msg.state.center_hz;
        centreField.show(hz);
        const levels = msg.state.levels || {};
        e.levels.textContent = levels.verdict
          ? levels.verdict + '   ' + levels.text : 'waiting for samples';
        e.levels.style.color = LEVEL_COLOR[levels.verdict] || LABEL;
        if (e.source.textContent !== msg.state.source)
          e.source.textContent = e.source.title = msg.state.source || '';
        const fft = msg.state.fft_size;
        if (fft && fft !== lastFftSize) {
          e.fftValue.textContent = fft;
          lastFftSize = fft;
        }
        chart.setCaption(e.wfCaption, 'waterfall (built from rows in this '
          + 'browser; never re-sent)');
        chart.onReceiver(msg.state);
      }
    },
  };
})();
