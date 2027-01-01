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
      els.charts.onclick = () => analysis.flip();
      els.record = createRecordButton(document.getElementById('srd-record'),
        () => 'srd record '
          + document.getElementById('srd-seconds').value.trim(), 'Record');
      els.autosave = document.getElementById('srd-autosave');
      els.autosave.onclick = () => sendCommand('srd autosave '
        + (autoSaving ? 'off' : 'on'));
    }
    return els;
  }

  let live = false;          // whether there is a receiver to move

  const TRACE = '#5adcc8';
  const BAR = '#a9c5d6';
  let tuneField = null;

  const analysis = createChartSwitch({
    signal: ['srd_state', 'waterfall'],
    charts: ['srd_state', 'srd_envelope', 'srd_chips'],
    els() {
      const e = elements();
      return { button: e.charts, signal: e.wfWrap, grid: e.grid };
    },
    changed(on) {
      // The Parameters panel stands beside the log while the charts are up.
      const { params } = elements();
      params.hidden = !on;
      params.style.display = on ? 'block' : 'none';
      resizeCanvases();
      // The marks belong to the waterfall, so they go with it.
      log.drawMarks();
    },
    clear() {
      drawEnvelope([]);
      drawChips([]);
    },
  });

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
    log.position();
  }

  // The demodulated envelope (the work rate): a flat line is no signal, a
  // burst is the transmission's amplitude over time.
  function drawEnvelope(data) {
    drawSeriesChart(elements().cc.env.c, data, { lower: 0,
      upper: niceCeiling(Math.max(...data)), color: TRACE, digits: 1,
      name: (i) => 'sample ' + i });
  }

  // The discretised chips (preamble, delimiter, data): a bar per chip, 0 or 1.
  function drawChips(data) {
    drawSeriesChart(elements().cc.chips.c, data, { lower: 0, upper: 1,
      color: BAR, bars: true, digits: 0, name: (i) => 'chip ' + (i + 1) });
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
    const half = state.sample_rate_hz / 2;
    chart.setCaption(axis, ((state.center_hz - half) / 1e6).toFixed(3) + ' - '
      + ((state.center_hz + half) / 1e6).toFixed(3) + ' MHz   (newest at top)');
    chart.onReceiver(state);
    // The span moved, so the transmission marks move with it without waiting
    // for the next srd_state.
    log.position();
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
      // decides which (`srd_readiness_name()`), so nothing
      // here words it again.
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
    log.update(s.log || [], s.now_seconds);
    e.count.textContent = log.length();
  }

  /* The window's marker colours (srd_markers_build), by the frame kind and the
     modulation, as the hex of each exact RGB. */
  function markerColor(f) {
    if (f.kind === 'WAKEUP') return '#78a0c8';     /* 120,160,200 */
    if (f.kind === 'UNDECODED') return '#faa050';  /* 250,160,80  */
    if (f.modulation === '2FSK') return '#50dcf0'; /* 80,220,240  */
    return '#64e696';                              /* 100,230,150 */
  }

  // The frames heard, and a mark for each at the frequency it was heard. Its
  // text is the mark's title and not a label: a busy band is a column of dots
  // and not a stack of words over each other.
  const log = createLog({
    rows: () => elements().rows,
    markers: () => elements().markers,
    hidden: () => analysis.on,
    chart,
    same: (a, b) => a.at === b.at && a.hz === b.hz && a.kind === b.kind
      && a.bytes === b.bytes && a.detail === b.detail,
    time: (f) => f.at,
    cells: (f) => [
      cell(f.at.toFixed(1) + 's', ROW_LABEL),
      // The absolute frequency the row was heard at, fixed when it was
      // written -- not the current tuning plus an offset, which would drag
      // the whole history along on the next retune.
      cell((f.hz / 1e6).toFixed(4), ROW_VALUE),
      cell(f.kind, KIND_COLOR[f.kind] || ROW_LABEL),
      cell(f.modulation, ROW_LABEL),
      // What the frame *proves* the device is. `unknown` for everything a
      // decode does not establish, which is most of this band.
      cell(f.device, ROW_LABEL),
      // And what the row says about itself, in the server's words.
      cell(f.detail, ROW_VALUE),
      cell(f.bytes, ROW_LABEL),
    ],
    mark: (f) => ({ hz: f.hz, color: markerColor(f),
                    title: f.marker || f.kind || 'SRD' }),
    // The row's click also goes where it was heard.
    picked: (f) => {
      if (live) sendCommand('srd tune ' + Math.round(f.hz));
    },
  });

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
    streams: analysis.streams,
    resize: resizeCanvases,
    mounted() {
      const e = elements();
      log.mounted();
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
          if (!p || p.hidden || analysis.on) return false;
          const a = document.activeElement;
          return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA'));
        },
        onRedraw: log.position,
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
        if (!analysis.on) chart.renderRow(msg.row, msg.at);
      } else if (msg.kind === 'srd_envelope') {
        if (analysis.on) drawEnvelope(msg.envelope);
      } else if (msg.kind === 'srd_chips') {
        if (analysis.on) drawChips(msg.chips);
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
