// The SRD view (web-visualization/07): the waterfall over 430-440 MHz, the
// two counters, and the table of decoded frames -- wrapped in an IIFE so
// `SrdView` is the only name this file adds to the shared global scope.
const SrdView = (function () {
  let els = null;

  function elements() {
    if (!els) {
      const cv = (id) => {
        const c = document.getElementById(id);
        return { c: c, x: c.getContext('2d') };
      };
      els = {
        wf: document.getElementById('srd-waterfall'),
        wfWrap: document.getElementById('srd-waterfall-wrap'),
        markers: document.getElementById('srd-markers'),
        grid: document.getElementById('srd-charts-grid'),
        charts: document.getElementById('srd-charts'),
        cc: { env: cv('srd-c-env'), chips: cv('srd-c-chips') },
        axis: document.getElementById('srd-axis'),
        head: document.getElementById('srd-head'),
        params: document.getElementById('srd-params'),
        paramsBody: document.getElementById('srd-params-body'),
        rows: document.getElementById('srd-rows'),
        count: document.getElementById('srd-count'),
      };
      els.wfCtx = els.wf.getContext('2d');
      els.charts.onclick = () => showCharts(!charting);
      els.record = createRecordButton(document.getElementById('srd-record'),
        () => 'srd record '
          + document.getElementById('srd-seconds').value.trim(), 'Record');
      els.autosave = document.getElementById('srd-autosave');
      els.autosave.onclick = () => sendCommand('srd autosave '
        + (autoSaving ? 'off' : 'on'));
      // Click a frame to select it -- the window's own marker click, which
      // sets `selected_log` and highlights that transmission on the waterfall
      // and in the table. It picks nothing on the receiver (an SRD selection
      // is a reader's cursor, not a retune), so unlike GSM/LTE's `select` it
      // stays in the browser rather than travelling as a command. One handler
      // on the tbody, and the rows rebuild only when they change (below), so a
      // click lands on a row that is still there rather than mid-rebuild.
      els.rows.onclick = (ev) => {
        const tr = ev.target.closest('tr');
        if (!tr) return;
        const i = Array.prototype.indexOf.call(els.rows.children, tr);
        if (i < 0) return;
        selectLog(i);
        // The window's row click: select it, and go where it was heard.
        if (live && selectedLog === i)
          sendCommand('srd tune ' + Math.round(lastLog[i].hz));
      };
      // The same selection from the waterfall: a click on a transmission's
      // pill. The marker carries its own log index, since the pills are laid
      // out by frequency and not in log order.
      els.markers.onclick = (ev) => {
        const pill = ev.target.closest('[data-i]');
        if (!pill) return;
        const i = parseInt(pill.dataset.i, 10);
        if (i >= 0) selectLog(i);
      };
    }
    return els;
  }

  // The selected transmission -- the window's `selected_log`, kept here
  // because it is a per-viewer cursor. -1 is none.
  let selectedLog = -1;
  let live = false;          // whether there is a receiver to move
  // The log the last srd_state carried, kept so a click can re-highlight the
  // rows and the marks without waiting for the next state.
  let lastLog = [];

  function selectLog(i) {
    selectedLog = (i === selectedLog) ? -1 : i;
    renderLog();
    renderMarkers();
  }

  const TRACE = '#5adcc8';
  const BAR = '#a9c5d6';
  let charting = false;
  let tuneField = null;
  // The received span, from the last receiver_state -- the transmission marks
  // are positioned against it.
  let lastLowerHz = 0, lastUpperHz = 0;
  // Signatures of what the rows and the marks currently show, so each rebuilds
  // only when it changes rather than on every srd_state -- which is what keeps
  // a click landing on an element that is still there (the FM Band II lesson).
  let rowSig = null, markerSig = null;
  // The session's relative clock at the last srd_state, and the wall time this
  // page read it -- so a marker's age can advance smoothly between states
  // (`now()` below) and scroll each pill down the waterfall the way the window
  // does, rather than pinning them all at the top where same-frequency
  // transmissions pile up and only the last is clickable.
  let lastNowSeconds = 0, lastNowStamp = 0;
  // One waterfall row is one sample block; its duration sets how fast the marks
  // scroll. SAMPLE_BLOCK_PAIRS is the program's block, in pairs.
  const SRD_BLOCK_PAIRS = 131072;
  function now() {
    return lastNowSeconds + (performance.now() - lastNowStamp) / 1000;
  }
  // The stream set, swapped on the toggle: the charts view wants the two
  // analysis streams and not the waterfall (hidden then). srd_state is in
  // both, so the frame table is always fed. Mutated in place.
  const SIGNAL_STREAMS = ['srd_state', 'waterfall'];
  const CHART_STREAMS = ['srd_state', 'srd_envelope', 'srd_chips'];
  const streams = SIGNAL_STREAMS.slice();

  function showCharts(on) {
    const e = elements();
    charting = on;
    e.wfWrap.hidden = on;
    e.wfWrap.style.display = on ? 'none' : 'flex';
    e.grid.hidden = !on;
    e.grid.style.display = on ? 'grid' : 'none';
    // The Parameters panel belongs to the charts arrangement, beside the log.
    e.params.hidden = !on;
    e.params.style.display = on ? 'block' : 'none';
    e.charts.textContent = on ? 'Show waterfall' : 'Show charts';
    const want = on ? CHART_STREAMS : SIGNAL_STREAMS;
    streams.length = 0;
    for (const s of want) streams.push(s);
    if (typeof subscribeToActiveView === 'function') subscribeToActiveView();
    resizeCanvases();
    // The marks belong to the waterfall, so they clear with the charts and
    // come back with the signal view.
    renderMarkers();
  }

  function resizeCanvases() {
    const e = elements();
    const box = measure(e.wf);
    fitCanvas(e.wf, box.width, box.height);
    chart.resize();
    for (const key in e.cc) {
      const g = e.cc[key];
      const b = measure(g.c);
      fitCanvas(g.c, b.width, b.height);
    }
    // The canvas height changed, so the age-to-pixel mapping did too.
    positionMarkers();
  }

  function clearChart(x, w, h) {
    x.fillStyle = '#0a0f16';
    x.fillRect(0, 0, w, h);
  }

  // The demodulated envelope (the work rate): a flat line is no signal, a
  // burst is the transmission's amplitude over time. Normalised to its own
  // peak, the way the window scales its y axis.
  function drawEnvelope(data) {
    const g = elements().cc.env, w = g.c.width, h = g.c.height, n = data.length;
    clearChart(g.x, w, h);
    if (n <= 0) return;
    let max = 0;
    for (let k = 0; k < n; k++) if (data[k] > max) max = data[k];
    if (max <= 0) max = 1;
    g.x.strokeStyle = TRACE;
    g.x.beginPath();
    for (let px = 0; px < w; px++) {
      const i = Math.floor(px * n / w);
      const y = h - (data[i] / max) * (h - 2);
      if (px === 0) g.x.moveTo(px, y); else g.x.lineTo(px, y);
    }
    g.x.stroke();
  }

  // The discretised chips (preamble, delimiter, data): a bar per chip, 0 or 1.
  function drawChips(data) {
    const g = elements().cc.chips, w = g.c.width, h = g.c.height, n = data.length;
    clearChart(g.x, w, h);
    if (n <= 0) return;
    const bw = w / n;
    g.x.fillStyle = BAR;
    for (let k = 0; k < n; k++) {
      const bh = Math.max(0, Math.min(1, data[k])) * (h - 2);
      g.x.fillRect(k * bw, h - bh, Math.max(1, bw - 0.5), bh);
    }
  }

  const ROW_LABEL = '#7e97a6';
  const ROW_VALUE = '#c7d3dc';
  const HEAD_COLOR = '#96b0ca';   /* 150, 176, 202 */
  const WARN_COLOR = '#fabe4a';   /* 250, 190, 74 */
  const PANEL_FILL = '#111a25';
  const PANEL_EDGE = '#304258';   /* 48, 66, 88 -- draw_identity's box edge */
  const PARAM_BRIGHT = '#e2ecf5'; /* 226, 236, 245 */
  const PARAM_VALUE = '#bed2e4';  /* 190, 210, 228 */
  // The window colours a decoded kind apart from a burst that decoded to
  // nothing, because those are different answers.
  const KIND_COLOR = {
    FULL: '#63e4aa', REPEAT: '#63e4aa', GENERIC: '#5adcc8',
    WAKEUP: '#8fb8d8', UNDECODED: '#7e97a6', unknown: '#7e97a6',
  };

  // The waterfall, its axes and the zoom/pan/scale gestures (lib/freqchart.js),
  // the Scope's controller -- retune on, which matters here: the SRD allocation
  // is 10 MHz and the receiver hears two, so a pan off the edge is how the band
  // is walked (the server refuses it over a capture).
  const chart = createFreqChart({ retune: true });

  function renderAxis(state) {
    const { axis } = elements();
    lastLowerHz = state.center_hz - state.sample_rate_hz / 2;
    lastUpperHz = state.center_hz + state.sample_rate_hz / 2;
    chart.setCaption(axis, (lastLowerHz / 1e6).toFixed(3) + ' - '
      + (lastUpperHz / 1e6).toFixed(3) + ' MHz   (newest at top)');
    chart.onReceiver(state);
    // The span moved, so the transmission marks move with it without waiting
    // for the next srd_state.
    renderMarkers();
  }

  let autoSaving = false;
  function renderState(s) {
    const e = elements();
    autoSaving = s.auto_save;
    e.autosave.textContent = s.auto_save ? 'Auto-save: ON' : 'Auto-save';
    setSwitch(e.autosave, s.auto_save);

    // Outside the allocation there is nothing to expect, and an empty table
    // says nothing about the air. The server decides "inside 430-440 MHz at
    // 1 MS/s or more" -- the whole band would need 10 MS/s, so `ready` is
    // about where the receiver is pointed, not about covering it.
    if (!s.ready) {
      // Two answers, not one: a receiver pointed elsewhere can be retuned
      // and a capture holds the one tuning it was taken at. The server
      // decides which (`srd_readiness_name()`), so the window and this page
      // cannot word the same state differently -- this page used to say one
      // sentence for both.
      e.head.textContent = s.readiness === 'receiver-elsewhere'
        ? 'Receiver is outside 430-440 MHz; retune to hear SRD'
        : 'Capture is not 430-440 MHz / >=1 MS/s; no SRD signal expected';
      e.head.style.color = WARN_COLOR;
    } else {
      e.head.textContent = 'SRD 430-440 MHz   OOK / 2-FSK / Manchester   '
        + (s.centre_hz / 1e6).toFixed(4) + ' MHz   '
        + s.transmissions + ' transmission(s) found   '
        + s.frames + ' frame(s) decoded'
        + (s.have_carrier
            ? '   last carrier ' + (s.carrier_offset_hz >= 0 ? '+' : '')
              + (s.carrier_offset_hz / 1e3).toFixed(1) + ' kHz'
            : '')
        // The parameters the window's analysis panel shows, worded by the
        // server: the line code and the chip rate, with the divide-by-zero
        // guard already applied.
        + (s.have_parameters
            ? '   ' + s.line_code + '   ' + s.chip_us.toFixed(1) + ' us ('
              + s.chip_rate_hz.toFixed(0) + ' chip/s)'
            : '');
      e.head.style.color = HEAD_COLOR;
    }

    // Only when there is a receiver and it is somewhere else.
    document.getElementById('srd-home').style.display =
      s.readiness === 'receiver-elsewhere' ? '' : 'none';
    renderParams(s);
    lastLog = s.log || [];
    e.count.textContent = lastLog.length;
    // The clock the marks age against, re-based each state so `now()` advances
    // smoothly between them.
    if (s.now_seconds !== undefined) {
      lastNowSeconds = s.now_seconds;
      lastNowStamp = performance.now();
    }
    // A selection past the end of a log that shrank is no selection.
    if (selectedLog >= lastLog.length) selectedLog = -1;
    renderLog();
    renderMarkers();
  }

  // The frame table, rebuilt only when the log or the selection changes, so a
  // click lands on a row that is still there. The selected row is highlighted
  // the way the window highlights its selected marker.
  function renderLog() {
    const e = elements();
    const sig = selectedLog + '|' + lastLog.map((f) =>
      Math.round(f.hz) + ':' + f.at.toFixed(1) + ':' + f.kind).join('|');
    if (sig === rowSig) return;
    rowSig = sig;
    renderRows(e.rows, lastLog.map((f, i) => [
      '<td style="color:' + ROW_LABEL + '">' + f.at.toFixed(1) + 's</td>',
      // The absolute frequency the row was heard at, fixed when it was
      // written -- not the current tuning plus an offset, which would drag
      // the whole history along on the next retune.
      '<td style="color:' + ROW_VALUE + '">'
        + (f.hz / 1e6).toFixed(4) + '</td>',
      '<td style="color:' + (KIND_COLOR[f.kind] || ROW_LABEL) + '">'
        + f.kind + '</td>',
      '<td style="color:' + ROW_LABEL + '">' + f.modulation + '</td>',
      // What the frame *proves* the device is. `unknown` for everything a
      // decode does not establish, which is most of this band.
      '<td style="color:' + ROW_LABEL + '">' + f.device + '</td>',
      // And what the row says about itself -- chosen by the server, in the
      // same words the window's table uses. This column used to compose its
      // own sentence out of the bit count and the violations, so the two
      // readers said different things about the same frame.
      '<td style="color:' + ROW_VALUE + '">' + f.detail + '</td>',
      '<td style="color:' + ROW_LABEL + '">' + f.bytes + '</td>',
    ]), (i) => 'cursor:pointer'
      + (i === selectedLog ? ';background:#1b3a2e' : ''));
  }

  /* The window's marker colours (srd_markers_build), by the frame kind and the
     modulation, as the hex of each exact RGB. */
  function markerColor(f) {
    if (f.kind === 'WAKEUP') return '#78a0c8';     /* 120,160,200 */
    if (f.kind === 'UNDECODED') return '#faa050';  /* 250,160,80  */
    if (f.modulation === '2FSK') return '#50dcf0'; /* 80,220,240  */
    return '#64e696';                              /* 100,230,150 */
  }

  // The transmission marks: one pill per logged frame at the frequency it was
  // heard (the x), and at its age down the waterfall (the y) -- the window's
  // own marks, as HTML over the canvas so the scrolling picture never erases
  // them, and clickable so a reader can select a transmission from the
  // waterfall.
  //
  // Two steps, deliberately split. `renderMarkers()` rebuilds the pill DOM,
  // but only when the log, the selection or the span changes -- so a click
  // lands on a pill that is still there rather than one destroyed mid-rebuild
  // (the FM Band II race). `positionMarkers()` then moves the existing pills
  // down every waterfall row without touching the DOM, which is what lets them
  // scroll like the window's while staying clickable. The x (frequency) is set
  // at build time; only the y (age) changes between builds.
  function renderMarkers() {
    const e = elements();
    if (charting) { e.markers.innerHTML = ''; markerSig = null; return; }
    // Rebuilt only when the transmissions or the selection change -- the
    // frequency (x) is placed through the chart in positionMarkers now, so a
    // zoom moves the pills without a rebuild and the span no longer enters the
    // signature.
    const sig = selectedLog + '|' + lastLog.map((f) =>
      Math.round(f.hz) + ':' + f.kind).join('|');
    if (sig !== markerSig) {
      markerSig = sig;
      e.markers.innerHTML = lastLog.map((f, i) => {
        const sel = i === selectedLog;
        const col = markerColor(f);
        // Just the mark, no label: a small square coloured by kind, filled
        // when selected and a translucent outline otherwise, the frame's text
        // its hover title -- so a busy band is a column of dots, not a stack of
        // overlapping words. x and y are set in positionMarkers.
        const label = f.marker || f.kind || 'SRD';
        return '<div data-i="' + i + '" id="srd-mark-' + i
          + '" title="' + escapeHtml(label) + '" style="position:absolute;left:0;'
          + 'transform:translate(-50%,-50%);width:9px;height:9px;'
          + 'border:1px solid ' + col + ';border-radius:2px;background:'
          + (sel ? col : 'rgba(10,15,22,0.55)')
          + ';cursor:pointer;pointer-events:auto"></div>';
      }).join('');
    }
    positionMarkers();
  }

  // Move each pill to its frequency (x, through the chart so a zoom shifts it
  // and a transmission panned out of view is hidden) and its age (y, down the
  // plot). The waterfall now reserves a frequency strip, so the age maps across
  // the plot's share of the canvas height. Older than the plot holds, or from
  // the future, is hidden rather than clamped where it would lie.
  function positionMarkers() {
    const e = elements();
    if (charting) return;
    const sampleRate = lastUpperHz - lastLowerHz;
    const cssH = measure(e.wf).height;
    if (sampleRate <= 0 || cssH <= 0 || e.wf.height <= 0) return;
    const pf = chart.plotHeightFraction();
    const visibleSeconds = e.wf.height * pf * (SRD_BLOCK_PAIRS / sampleRate);
    const t = now();
    for (const pill of e.markers.children) {
      const f = lastLog[+pill.dataset.i];
      const left = f ? chart.markerPercent(f.hz) : null;
      const frac = f ? (t - f.at) / visibleSeconds : -1;
      if (left === null || frac < 0 || frac > 1) {
        pill.style.display = 'none';
        continue;
      }
      pill.style.display = '';
      pill.style.left = left + '%';
      pill.style.top = (frac * cssH * pf).toFixed(1) + 'px';
    }
  }

  // The Parameters panel of the window's "Show charts" arrangement
  // (draw_identity), row for row: the modulation (a constant "OOK (ASK)" on the
  // window, mirrored), the line code, the chip period, the carrier, and the
  // framing (also a constant). Every value is one the state already carries, so
  // nothing is re-decided here. Empty until a transmission has been heard,
  // which is the window's own "no transmissions heard yet".
  function renderParams(s) {
    const e = elements();
    if (!s.have_parameters) {
      e.paramsBody.innerHTML = '<tr><td style="color:' + ROW_LABEL
        + '">no transmissions heard yet</td></tr>';
      return;
    }
    const fmt = (v, d) => (v >= 0 ? '+' : '') + v.toFixed(d);
    const rows = [
      ['modulation', 'OOK (ASK)', PARAM_BRIGHT],
      ['line code', s.line_code, PARAM_BRIGHT],
      ['chip period', s.chip_us.toFixed(1) + ' us ('
        + s.chip_rate_hz.toFixed(0) + ' chip/s)', PARAM_VALUE],
      ['carrier', fmt(s.carrier_offset_hz / 1e3, 1) + ' kHz ('
        + fmt(s.over_floor_db, 1) + ' dB)', PARAM_VALUE],
      ['framing', '6x750us sync, 80b/24b', HEAD_COLOR],
    ];
    e.paramsBody.innerHTML = rows.map(([l, v, c]) =>
      '<tr><td style="color:' + ROW_LABEL + ';padding-right:14px">' + l
      + '</td><td style="color:' + c + '">' + escapeHtml(v) + '</td></tr>')
      .join('');
  }

  return {
    id: 'srd',
    label: 'SRD',
    streams: streams,
    resize: resizeCanvases,
    mounted() {
      const e = elements();
      tuneField = createTuneField({
        input: document.getElementById('srd-freq'),
        button: document.getElementById('srd-tune'),
        onTune: (text) => sendCommand('srd tune ' + text) });
      for (const name of ['down', 'up', 'home'])
        document.getElementById('srd-' + name).onclick =
          () => sendCommand('srd ' + name);
      chart.mount({
        wfCanvas: e.wf,
        isActive: () => {
          const p = document.getElementById('panel-srd');
          if (!p || p.hidden || charting) return false;
          const a = document.activeElement;
          return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA'));
        },
        onRedraw: positionMarkers,
      });
    },
    // An even split: a press produces a handful of frames rather than the
    // stream ADS-B carries, and the waterfall is where a reader sees the
    // transmission arrive at all.
    markup:
      '<div style="margin-bottom:8px;flex:0 0 auto">'
      + '<button id="srd-charts" style="background:#16202c;color:#8291a0;'
      + 'border:1px solid #232f3b;font:14px monospace;padding:6px 16px;'
      + 'cursor:pointer">Show charts</button>'
      + tuneFieldMarkup('srd',
          '<button id="srd-down" title="half a span down" style="'
            + TOOL_BUTTON + 'padding:6px 10px">&lt;</button> ',
          '<button id="srd-up" title="half a span up" style="'
            + TOOL_BUTTON + 'padding:6px 10px">&gt;</button>')
      + '<button id="srd-home" style="' + TOOL_BUTTON
      + 'margin-left:16px;display:none">Retune to 434 MHz</button>'
      + recordButtonMarkup('srd', 'Record')
      + ' <input id="srd-seconds" size="3" value="2" '
      + 'aria-label="recording length, seconds" style="' + TOOL_BUTTON
      + 'cursor:text;padding:6px 8px;color:#c7d3dc"> '
      + '<span class="label">s</span>'
      + '<button id="srd-autosave" title="save each undecoded burst to '
      + 'captures/staging as it is heard" style="' + TOOL_BUTTON
      + 'margin-left:8px">Auto-save</button></div>'
      + '<div id="srd-waterfall-wrap" style="flex:2 1 0;min-height:34%;'
      + 'position:relative;display:flex;flex-direction:column">'
      + '<canvas id="srd-waterfall" style="flex:1 1 0;min-height:0;'
      + 'width:100%"></canvas>'
      + '<div id="srd-markers" style="position:absolute;top:0;left:0;right:0;'
      + 'height:0"></div>'
      + '<div class="label" id="srd-axis">awaiting receiver_state...</div>'
      + '</div>'
      // The analysis charts, two across, taking the waterfall's room when it
      // is hidden: the demodulated envelope and the discretised chips.
      + '<div id="srd-charts-grid" hidden style="display:none;flex:2 1 0;'
      + 'min-height:34%;grid-template-columns:repeat(2,1fr);gap:10px">'
      + '<div style="min-width:0;min-height:0;display:flex;'
      + 'flex-direction:column"><div class="label">Demodulated envelope '
      + '(work rate)</div><canvas id="srd-c-env" style="flex:1 1 0;'
      + 'min-height:0;width:100%"></canvas></div>'
      + '<div style="min-width:0;min-height:0;display:flex;'
      + 'flex-direction:column"><div class="label">Discretised chips '
      + '(preamble, delimiter, data)</div><canvas id="srd-c-chips" '
      + 'style="flex:1 1 0;min-height:0;width:100%"></canvas></div>'
      + '</div>'
      + '<div id="srd-head" style="font-size:13px;margin:4px 0 6px;color:'
      + ROW_LABEL + '">awaiting srd_state...</div>'
      // The bottom row mirrors the window's charts arrangement: the Parameters
      // panel on the left, shown only with the charts, and the frame log on the
      // right, always. In the waterfall view the panel is hidden and the log
      // takes the whole width.
      + '<div style="display:flex;gap:10px;flex:2 1 0;min-height:0">'
      + '<div id="srd-params" hidden style="display:none;flex:1 1 0;'
      + 'min-width:0;background:' + PANEL_FILL + ';border:1px solid '
      + PANEL_EDGE + ';padding:8px 10px 10px;overflow:auto">'
      + '<div style="color:' + HEAD_COLOR
      + ';font-size:14px;margin-bottom:6px">Parameters</div>'
      + '<table><tbody id="srd-params-body"></tbody></table></div>'
      + '<div style="flex:2 1 0;min-width:0;display:flex;flex-direction:column;'
      + 'min-height:0">'
      + '<div class="label">decoded frames, newest first '
      + '(<span id="srd-count">0</span>)</div>'
      + '<div style="flex:1 1 0;min-height:0;overflow:auto">'
      + '<table><thead><tr><th>TIME</th><th>MHz</th><th>KIND</th>'
      + '<th>MOD</th><th>TYPE</th><th>DECODED</th><th>RAW (hex)</th>'
      + '</tr></thead>'
      + '<tbody id="srd-rows"></tbody></table></div></div></div>',
    render(msg) {
      if (msg.kind === 'waterfall_row') {
        // A new row is one row's worth of time passing, so the marks step
        // down with it -- positioning only, never a rebuild, so a click in
        // flight survives.
        if (!charting) chart.renderRow(msg.row, msg.at);
      } else if (msg.kind === 'srd_envelope') {
        if (charting) drawEnvelope(msg.envelope);
      } else if (msg.kind === 'srd_chips') {
        if (charting) drawChips(msg.chips);
      } else if (msg.kind === 'state') {
        if (msg.state.type === 'srd_state') renderState(msg.state);
        else if (msg.state.type === 'receiver_state') {
          live = msg.state.live;
          tuneField.show(msg.state.center_hz);
          document.getElementById('srd-tuning').style.display =
            msg.state.live ? '' : 'none';
          elements().record.show(msg.state);
          renderAxis(msg.state);
        }
      }
    },
  };
})();
