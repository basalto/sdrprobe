// The LTE view (web-visualization/07): the waterfall, and the window's three
// panels -- what the band scan found, what the synchronisation signals found,
// and what the cell says about itself -- wrapped in an IIFE so `LteView` is
// the only name this file adds to the shared global scope.
//
// The largest of the seven views, and the one where the least is decided
// here: the statistics table, the findings' sentences, the PHICH wording, the
// scan's progress line and its four empty-table notes all arrive already
// chosen (`model/lte_view_model.h`). This picks colours and lays out rows.
const LteView = (function () {
  let els = null;

  function elements() {
    if (!els) {
      const cv = (id) => {
        const c = document.getElementById(id);
        return { c: c, x: c.getContext('2d') };
      };
      els = {
        wf: document.getElementById('lte-waterfall'),
        wfWrap: document.getElementById('lte-waterfall-wrap'),
        markers: document.getElementById('lte-markers'),
        grid: document.getElementById('lte-charts-grid'),
        charts: document.getElementById('lte-charts'),
        scan: document.getElementById('lte-scan'),
        bands: document.getElementById('lte-bands'),
        cc: {
          pss: cv('lte-c-pss'), sss: cv('lte-c-sss'),
          channel: cv('lte-c-channel'), ports: cv('lte-c-ports'),
          scatter: cv('lte-c-scatter'),
        },
        axis: document.getElementById('lte-axis'),
        head: document.getElementById('lte-head'),
        funnel: document.getElementById('lte-funnel'),
        scanRows: document.getElementById('lte-scan-rows'),
        scanNote: document.getElementById('lte-scan-note'),
        cellRows: document.getElementById('lte-cell-rows'),
        cellNote: document.getElementById('lte-cell-note'),
        mibRows: document.getElementById('lte-mib-rows'),
        mibNote: document.getElementById('lte-mib-note'),
        sib1Note: document.getElementById('lte-sib1-note'),
        again: document.getElementById('lte-again'),
        here: document.getElementById('lte-here'),
        findings: document.getElementById('lte-findings'),
        nr: document.getElementById('lte-nr'),
      };
      els.wfCtx = els.wf.getContext('2d');
      els.charts.onclick = () => showCharts(!charting);
      els.record = createRecordButton(
        document.getElementById('lte-record'), () => 'lte record');
      // The scan list is empty
      // until a walk runs, and a walk takes a live receiver (the server says
      // so if there is none). It toggles on what the last lte_state reported,
      // so the same button stops a sweep. `scan lte`/`scan stop` are commands
      // like `tune` -- the program starts and stops the sweep; this only asks.
      els.scan.onclick = () =>
        sendCommand(scanning ? 'scan stop' : 'scan lte');
      els.here.onclick = (ev) => {
        const button = ev.target.closest('button');
        if (!button) return;
        sendCommand(button.dataset.picked ? 'lte any'
          : 'lte cell ' + button.dataset.pci);
      };
      els.again.onclick = () => sendCommand('lte again');
      els.nr.onclick = (ev) => {
        const button = ev.target.closest('button');
        if (button) sendCommand('nr at ' + button.dataset.hz);
      };
      els.bands.onclick = (ev) => {
        if (ev.target.dataset.band)
          sendCommand('lte band ' + ev.target.dataset.band);
      };
      // Click a scan row to park on that cell -- the window's own row click
      // (`scan_select`). The row index is its position in the tbody, which is
      // the order `found` travels in. One handler on the tbody, and the rows
      // are rebuilt only when they change (below), so a click lands on a row
      // that is still there rather than on the tbody mid-rebuild -- the race
      // the FM table hit.
      els.scanRows.onclick = (ev) => {
        const button = ev.target.closest('button');
        if (button) {
          sendCommand('nr at ' + button.dataset.hz);
          return;
        }
        const tr = ev.target.closest('tr');
        if (!tr) return;
        const i = Array.prototype.indexOf.call(els.scanRows.children, tr);
        if (i >= 0) sendCommand('select cell ' + i);
      };
    }
    return els;
  }

  // The bands this receiver reaches, as the server lists them, the picked one
  // lit. None on a capture.
  let bandSig = null;
  function renderBands(s) {
    const sig = s.band + ':' + s.bands.join();
    if (sig === bandSig) return;
    bandSig = sig;
    elements().bands.innerHTML = bandButtons(s.bands, s.band);
  }

  // The cells of this carrier, as the server lists them: the one the panels
  // are about is lit, and one the reader picked is pressed. Rebuilt only when
  // that changes, so that a click lands on a button still there.
  let hereSig = null;
  function renderHere(cells) {
    const sig = JSON.stringify(cells);
    if (sig === hereSig) return;
    hereSig = sig;
    elements().here.innerHTML = 'Cells here: ' + (cells.length
      ? cells.map((c) => '<button data-pci="' + c.pci + '" data-picked="'
          + (c.picked ? '1' : '') + '" aria-pressed="' + c.picked + '" style="'
          + TOOL_BUTTON + 'font-size:12px;padding:1px 8px;margin-right:6px'
          + (c.shown ? ';color:#63e4aa' : '')
          + (c.picked ? ';border-color:#63e4aa' : '') + '">' + c.pci
          + (c.operators ? ' &middot; ' + escapeHtml(c.operators) : '')
          + '</button>').join('')
      : '--');
  }

  // A 5G frequency: a button where the 5G view can look, and otherwise its text
  // and why not.
  function nrFrequency(f, text) {
    return f.refused
      ? '<div>' + escapeHtml(text) + ' <span style="color:' + ROW_MUTED
        + '">(' + escapeHtml(f.refused) + ')</span></div>'
      : '<div><button data-hz="' + f.hz + '" title="look there in the 5G tab" '
        + 'style="' + TOOL_BUTTON + 'font-size:12px;padding:1px 8px;margin:2px '
        + '0">' + escapeHtml(text) + '</button></div>';
  }

  // The 5G frequencies the cell names. Rebuilt only when that changes, so
  // that a click lands on a button still there.
  let nrSig = null;
  function renderNr(nr) {
    const sig = JSON.stringify(nr);
    if (sig === nrSig) return;
    nrSig = sig;
    elements().nr.innerHTML = '<div style="margin-bottom:4px"><span style='
      + '"color:' + ROW_LABEL + '">5G here, says the cell: </span>'
      + escapeHtml(nr.offer) + '</div><div style="color:' + ROW_LABEL
      + '">5G frequencies it names: '
      + (nr.no_list ? '<span style="color:' + ROW_VALUE + '">'
         + escapeHtml(nr.no_list) + '</span>' : '') + '</div>'
      + nr.frequencies.map((f) => nrFrequency(f, f.label)).join('');
  }

  // The scan's column: what the cell says, and its frequencies in MHz or why
  // there are none, said once when both are waited for.
  function nrCell(nr) {
    return '<td style="color:' + ROW_LABEL + '">' + escapeHtml(nr.offer)
      + (nr.no_list && nr.no_list !== nr.offer
         ? '<div style="color:' + ROW_MUTED + '">frequencies: '
           + escapeHtml(nr.no_list) + '</div>' : '')
      + nr.frequencies.map((f) => nrFrequency(f, (f.hz / 1e6).toFixed(2)
        + ' MHz')).join('') + '</td>';
  }

  // A signature of what the scan rows show, so they rebuild only when the
  // found cells change -- not every lte_state, which would destroy the row
  // under a click.
  let scanSig = null;

  const TRACE = '#5adcc8';
  const LTEBAR = '#a9c5d6';
  let charting = false;
  // What the last lte_state said the band walk is doing, so the Scan button
  // knows whether its next press starts or stops one.
  let scanning = false;
  // The received span and tuned centre, from the last receiver_state -- the
  // cell marker is positioned against the span. And the cell mark itself, from
  // the last lte_state: where it sits and what it says, empty until a cell is
  // found (a marker is a claim that something is there).
  let lastLowerHz = 0, lastUpperHz = 0;
  let markerHz = 0, markerLabel = '';
  // The stream set, swapped on the toggle. lte_state is in both, so the three
  // panels are always fed; the five chart streams and not the waterfall are
  // the charts view's. Mutated in place.
  const SIGNAL_STREAMS = ['lte_state', 'waterfall'];
  const CHART_STREAMS = ['lte_state', 'lte_pss', 'lte_sss', 'lte_channel',
                         'lte_ports', 'lte_scatter'];
  const streams = SIGNAL_STREAMS.slice();

  function showCharts(on) {
    const e = elements();
    charting = on;
    e.wfWrap.hidden = on;
    e.wfWrap.style.display = on ? 'none' : 'flex';
    e.grid.hidden = !on;
    e.grid.style.display = on ? 'grid' : 'none';
    e.charts.textContent = on ? 'Show waterfall' : 'Show charts';
    const want = on ? CHART_STREAMS : SIGNAL_STREAMS;
    streams.length = 0;
    for (const s of want) streams.push(s);
    if (typeof subscribeToActiveView === 'function') subscribeToActiveView();
    resizeCanvases();
    // The mark belongs to the waterfall, so it clears with the charts and
    // comes back with the signal view.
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
  }

  // The window's own scales. Fixed, so that a cell found weakly looks weak.
  const SERIES = {
    pss: { lower: 0, upper: 1, color: TRACE,
           name: (i) => 'sample ' + (i - 96 > 0 ? '+' : '') + (i - 96)
             + ' from the peak' },
    sss: { lower: 0, upper: 1, color: TRACE, name: (i) => 'N_ID_1 ' + i },
    channel: { lower: -25, upper: 15, color: TRACE, unit: ' dB',
               name: (i) => 'subcarrier ' + (i + 1) + ' of 72' },
    // From chance up: a port that is silent draws no bar.
    ports: { lower: 0.3, upper: 1, color: LTEBAR, bars: true,
             name: (i) => 'port ' + i },
  };
  function drawSeries(key, data) {
    drawSeriesChart(elements().cc[key].c, data, SERIES[key]);
  }

  // The PBCH constellation: two clusters is a clean QPSK decode.
  function drawScatter(px, py) {
    drawPointsChart(elements().cc.scatter.c, px, py, { xMax: 1.4, yMax: 1.4,
      round: true, color: TRACE,
      name: (i, q) => 'I ' + i.toFixed(2) + '   Q ' + q.toFixed(2) });
  }

  // view_lte.c's own Color constants, as the hex of their exact RGB.
  const PANEL_FILL = '#111a25';
  const PANEL_EDGE = '#2c3e50';    /* 44, 62, 80 */
  const PANEL_CAPTION = '#bbcdd8'; /* 187, 205, 216 */
  const ROW_LABEL = '#849cac';     /* 132, 156, 172 */
  const ROW_VALUE = '#e2ecf3';     /* 226, 236, 243 */
  const ROW_MUTED = '#788c9b';     /* 120, 140, 155 */
  const WARNING = '#fabe4a';       /* 250, 190, 74 */
  const HEAD_COLOR = '#97aebc';    /* 151, 174, 188 */

  // The waterfall, its axes and the zoom/pan/scale gestures (lib/freqchart.js),
  // the Scope's controller -- retune on (the server refuses it over a capture,
  // and only ever moves the centre, never LTE's 1.92 MS/s rate).
  const chart = createFreqChart({ retune: true });

  function renderAxis(state) {
    const { axis } = elements();
    lastLowerHz = state.center_hz - state.sample_rate_hz / 2;
    lastUpperHz = state.center_hz + state.sample_rate_hz / 2;
    chart.setCaption(axis, (lastLowerHz / 1e6).toFixed(3) + ' - '
      + (lastUpperHz / 1e6).toFixed(3) + ' MHz   (newest at top)');
    chart.onReceiver(state);
    // The span moved, so the cell mark moves with it without waiting for the
    // next lte_state.
    renderMarkers();
  }

  /* The window's waterfall-mark colour, {80, 220, 240}: one pill over the
     found cell at the top of the waterfall, the same mark `view_lte.c` draws
     into the canvas, here as HTML over it so the scrolling picture never
     erases it. */
  const MARKER_COLOR = '#50dcf0';

  // The cell marker: one pill at the cell's own frequency across the received
  // span, from `marker_hz`/`marker` on lte_state -- empty when there is no
  // cell, and cleared while the charts are up (the mark belongs to the
  // waterfall). The window draws exactly one, highlighted; so does this.
  function renderMarkers() {
    const e = elements();
    const pct = chart.markerPercent(markerHz);
    if (charting || !markerLabel || pct === null) {
      e.markers.innerHTML = '';
      return;
    }
    e.markers.innerHTML = '<div style="position:absolute;top:0;left:' + pct
      + '%;transform:translateX(-50%);white-space:nowrap;font:11px monospace;'
      + 'padding:1px 4px;border:1px solid ' + MARKER_COLOR + ';border-radius:2px;'
      + 'background:#133;font-weight:bold;color:' + MARKER_COLOR + '">'
      + escapeHtml(markerLabel) + '</div>';
  }

  // The column grid the cell-search and broadcast tables are laid out on: a
  // wide label column and three equal numeric columns (min/mean/max). With
  // `table-layout:fixed` these widths are the whole truth -- cell content no
  // longer gets a vote, so a value changing length cannot move a column.
  const COLS = '<colgroup><col style="width:46%"><col style="width:18%">'
    + '<col style="width:18%"><col style="width:18%"></colgroup>';

  // A label/value row, the shape every panel here uses. The value spans the
  // three numeric columns the stat rows use, so it reads against the same left
  // edge whether its table is the four-column cell search or the mib panel --
  // and, with the table laid out `fixed` (below), a value that changes length
  // ("first half" to "second half", a wider sample number) no longer resizes a
  // column and slides every stat row sideways.
  function row(label, value, color) {
    return [
      '<td style="color:' + ROW_LABEL + '">' + label + '</td>',
      '<td colspan="3" style="color:' + (color || ROW_VALUE) + '">'
        + value + '</td>',
    ];
  }

  // One line of the statistics table: smallest, mean, largest, and how many
  // readings are behind them. The count is not decoration -- a mean of one
  // reading is that reading, and the table exists to say which.
  function statRow(label, st, digits, sign) {
    const fmt = (v) => (sign && v > 0 ? '+' : '') + v.toFixed(digits);
    if (!st.count)
      return [
        '<td style="color:' + ROW_LABEL + '">' + label + '</td>',
        '<td colspan="3" style="color:' + ROW_MUTED + '">--</td>',
      ];
    return [
      '<td style="color:' + ROW_LABEL + '">' + label + '</td>',
      '<td style="color:' + ROW_MUTED + '">' + fmt(st.min) + '</td>',
      '<td style="color:' + ROW_VALUE + '">' + fmt(st.mean) + '</td>',
      '<td style="color:' + ROW_MUTED + '">' + fmt(st.max) + '</td>',
    ];
  }

  function renderState(s) {
    const e = elements();

    // The Scan button's label and the cell mark -- both from this state,
    // re-decided by nobody. `marker`/`marker_hz` are empty and 0 until a cell
    // has been found.
    renderBands(s);
    renderHere(s.here || []);
    scanning = !!s.scanning;
    e.scan.textContent = scanning ? 'Stop' : 'Scan band';
    markerLabel = s.marker || '';
    markerHz = s.marker_hz || 0;
    renderMarkers();

    e.head.textContent = 'LTE   '
      + (s.earfcn ? 'EARFCN ' + s.earfcn : 'off the EARFCN raster')
      + (s.tuned_band ? '   band ' + s.tuned_band + ' (' + s.tuned_band_name
        + ')' : '')
      + '   ' + (s.centre_hz / 1e6).toFixed(3) + ' MHz'
      + (s.on_grid ? '' : '   [wrong sample rate]');
    // The window's own rule: a carrier with cells and no confirmed broadcast
    // is the case worth colouring, because it is the one a reader acts on.
    e.head.style.color =
      (!s.on_grid || (s.cells_found > 0 && s.mibs_confirmed === 0))
        ? WARNING : HEAD_COLOR;

    e.funnel.textContent = s.blocks_seen + ' block(s)   '
      + s.cells_found + ' cell   ' + s.mibs_decoded + ' broadcast decoded   '
      + s.mibs_confirmed + ' confirmed';

    // --- the scan, left column -------------------------------------------
    // Rebuilt only when the found cells change, so a click lands on a row that
    // is still there (the FM Band II lesson, one table over).
    const selected = (s.scan_selected === undefined) ? -1 : s.scan_selected;
    const sig = selected + JSON.stringify(s.found);
    if (sig !== scanSig) {
      scanSig = sig;
      renderRows(e.scanRows, s.found.map((f) => [
        '<td style="color:' + ROW_VALUE + '">'
          + (f.hz / 1e6).toFixed(1) + '</td>',
        '<td style="color:' + ROW_LABEL + '">' + f.earfcn + '</td>',
        '<td style="color:' + ROW_VALUE + '">' + f.pci + '</td>',
        ...ownerCells(f.operators_read, f.operators, f.tracking_area,
                      f.cell_identity),
        nrCell(f.nr),
        '<td style="color:' + ROW_MUTED + '">' + f.pss.toFixed(2)
          + ' / ' + f.sss_margin.toFixed(2) + '</td>',
      // The row the receiver is parked on, highlighted the way the window
      // highlights its selected found cell. The selection is the server's
      // (`scan_select`), so it survives a reconnect and agrees with the window.
      ]), (i) => 'cursor:pointer'
        + (i === selected ? ';background:#1b3a2e' : ''));
    }
    // Both sentences arrive chosen: which of four reasons the table is
    // empty, and how far along a running pass is.
    // Three sentences, all chosen by the server: why the table is empty,
    // how far along a running pass is, and -- while one could be started --
    // what pressing Scan would cost.
    e.scanNote.textContent = s.scan_progress
      || [s.scan_note, s.scan_cost].filter((t) => t).join('   ');
    e.scanNote.style.color = s.scanning ? WARNING : ROW_MUTED;

    // --- what PSS and SSS found ------------------------------------------
    if (!s.cell_valid) {
      renderRows(e.cellRows, []);
      e.cellNote.textContent = s.status || 'Waiting for samples...';
      // Off the 1.92 MS/s grid nothing could have decoded, which is a
      // different answer from "nothing is transmitting" (ADR-0014).
      e.cellNote.style.color = s.on_grid ? ROW_MUTED : WARNING;
    } else {
      const st = s.stats;
      const rows = [
        row('Cell identity', s.pci),
        row('N_ID_1 / N_ID_2', s.n_id_1 + ' and ' + s.n_id_2),
        row('Cyclic prefix', s.extended_cp ? 'extended' : 'normal'),
        row('Subframe 0 at', 'sample ' + s.subframe_sample + ', '
            + (s.second_half ? 'second' : 'first') + ' half'),
        // Parts per million only: the hertz are in the table below, and
        // printing both puts the same measurement on screen twice. The ppm
        // is the figure that transfers -- it is a property of the
        // receiver's crystal, not of this carrier.
        row('Crystal error', (s.crystal_ppm >= 0 ? '+' : '')
            + s.crystal_ppm.toFixed(1) + ' ppm  ('
            + (s.crystal_subcarriers >= 0 ? '+' : '')
            + s.crystal_subcarriers + ' sc)'),
        [
          '<td></td>',
          '<td style="color:' + ROW_LABEL + '">min</td>',
          '<td style="color:' + ROW_LABEL + '">mean</td>',
          '<td style="color:' + ROW_LABEL + '">max</td>',
        ],
        statRow('Freq offset kHz', st.frequency_khz, 1, true),
        statRow('PSS correlation', st.pss, 2, false),
        statRow('SSS correlation', st.sss, 2, false),
        statRow('RSRP dBFS', st.rsrp_dbfs, 1, false),
        statRow('RSRQ dB', st.rsrq_db, 1, false),
        statRow('RS-SINR dB', st.sinr_db, 1, false),
        statRow('Delay ns', st.delay_ns, 0, true),
        statRow('Spread ns', st.spread_ns, 0, false),
        statRow('Drift Hz', st.drift_hz, 0, true),
        statRow('Antenna ports', st.ports, 0, false),
      ];
      renderRows(e.cellRows, rows);
      e.cellNote.textContent = st.rsrp_dbfs.count + ' blocks, last seen '
        + s.cell_age_seconds.toFixed(1) + ' s ago'
        + (s.cell_under ? '. ' + s.cell_under : '');
      e.cellNote.style.color = ROW_MUTED;
    }

    // --- what the cell says about itself ---------------------------------
    if (!s.mib_valid) {
      renderRows(e.mibRows, []);
      e.mibNote.textContent = s.cell_valid
        ? 'A cell is there; its broadcast has not survived its parity yet.'
        : 'Nothing to read until a cell is found.';
    } else {
      renderRows(e.mibRows, [
        row('Bandwidth', s.bandwidth_rb + ' blocks, '
            + s.bandwidth_mhz.toFixed(2) + ' MHz'),
        row('PHICH', s.phich),
        row('Frame number', s.frame_number + '  (quarter ' + s.quarter + ')'),
        row('Antenna ports', s.antenna_ports),
      ].concat(s.sib1_valid ? [
        row('MCC / MNC', escapeHtml(s.operators)),
        row('Tracking area code', s.tracking_area),
        row('LTE cell identity', s.lte_cell_identity),
        row('Cell barred', s.barred ? 'yes' : 'no',
            s.barred ? WARNING : undefined),
        row('Band the cell names', s.sib1_band),
      ] : []));
      e.mibNote.textContent = 'last read ' + s.mib_age_seconds.toFixed(1)
        + ' s ago';
    }
    e.mibNote.style.color = ROW_MUTED;
    renderNr(s.nr);
    renderBlocks('lte-blocks', s.blocks);

    // What there is instead of an operator, in the server's words. Lit while
    // the rate is borrowed, because every other number here has stopped.
    e.sib1Note.textContent = s.sib1_note;
    e.sib1Note.style.color = s.sib1_reading ? WARNING : ROW_MUTED;
    e.sib1Note.hidden = !s.sib1_note;
    e.again.style.display = s.sib1_can_read_again ? '' : 'none';

    // The findings are sentences `lte_findings_from()` chose, printed whole.
    // One of them is a refusal and that is the point -- a reader who is not
    // told cannot know the question was asked.
    e.findings.innerHTML = s.findings.length
      ? s.findings.map((line) =>
          '<div style="margin-bottom:3px">' + escapeHtml(line) + '</div>')
        .join('')
      : '<div style="color:' + ROW_MUTED
        + '">Nothing measured yet, so nothing claimed.</div>';
  }

  // One grid cell: a label over a canvas that fills the rest.
  function lteChartCell(canvasId, label) {
    return '<div style="min-width:0;min-height:0;display:flex;'
      + 'flex-direction:column"><div class="label">' + label + '</div>'
      + '<canvas id="' + canvasId + '" style="flex:1 1 0;min-height:0;'
      + 'width:100%"></canvas></div>';
  }

  function panel(caption, bodyHtml, grow) {
    return '<div style="flex:' + grow + ' 1 0;min-width:0;background:'
      + PANEL_FILL + ';border:1px solid ' + PANEL_EDGE
      + ';padding:8px 10px 10px;overflow:auto;display:flex;'
      + 'flex-direction:column">'
      + '<div style="color:' + PANEL_CAPTION
      + ';font-size:14px;margin-bottom:6px">' + caption + '</div>'
      + bodyHtml + '</div>';
  }

  return {
    id: 'lte',
    label: 'LTE',
    streams: streams,
    resize: resizeCanvases,
    mounted() {
      const e = elements();
      chart.mount({
        wfCanvas: e.wf,
        isActive: () => {
          const p = document.getElementById('panel-lte');
          if (!p || p.hidden || charting) return false;
          const a = document.activeElement;
          return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA'));
        },
        onRedraw: renderMarkers,
      });
    },
    // Three panels across the bottom in the window's own order -- what a
    // scan found, what the synchronisation signals found, what the cell says
    // -- with the first widest because its rows say whose each cell is.
    // The waterfall keeps a share rather than the window's larger one: this
    // screen's substance is the numbers, and a browser column is taller than
    // it is wide.
    markup:
      '<div style="margin-bottom:8px;flex:0 0 auto">'
      + '<span id="lte-bands"></span>'
      + '<button id="lte-scan" style="background:#16202c;color:#8291a0;'
      + 'border:1px solid #232f3b;font:14px monospace;padding:6px 16px;'
      + 'cursor:pointer;margin-right:8px">Scan band</button>'
      + '<button id="lte-charts" style="background:#16202c;color:#8291a0;'
      + 'border:1px solid #232f3b;font:14px monospace;padding:6px 16px;'
      + 'cursor:pointer">Show charts</button>'
      + recordButtonMarkup('lte') + '</div>'
      + '<div id="lte-waterfall-wrap" style="flex:2 1 0;min-height:34%;'
      + 'position:relative;display:flex;flex-direction:column">'
      + '<canvas id="lte-waterfall" style="flex:1 1 0;min-height:0;'
      + 'width:100%"></canvas>'
      + '<div id="lte-markers" style="position:absolute;top:0;left:0;right:0;'
      + 'height:0;pointer-events:none"></div>'
      + '<div class="label" id="lte-axis">awaiting receiver_state...</div>'
      + '</div>'
      // The cell-search charts, a 3x2 grid taking the waterfall's room when it
      // is hidden: the PSS correlation, the SSS candidate scores, the channel
      // over 72 subcarriers, the antenna-port coherence and the PBCH
      // constellation.
      + '<div id="lte-charts-grid" hidden style="display:none;flex:2 1 0;'
      + 'min-height:34%;grid-template-columns:repeat(3,1fr);'
      + 'grid-template-rows:repeat(2,1fr);gap:10px">'
      + lteChartCell('lte-c-pss', 'PSS correlation around its peak')
      + lteChartCell('lte-c-sss', 'SSS score of each of the 168 N_ID_1')
      + lteChartCell('lte-c-channel', 'Channel over 72 subcarriers (dB)')
      + lteChartCell('lte-c-ports', 'Antenna ports: coherence above chance (0.30)')
      + lteChartCell('lte-c-scatter', 'PBCH constellation')
      + '</div>'
      + '<div id="lte-head" style="font-size:14px;margin:4px 0 2px;color:'
      + HEAD_COLOR + '">awaiting lte_state...</div>'
      + '<div id="lte-funnel" style="font-size:12px;margin-bottom:6px;'
      + 'color:' + ROW_LABEL + '"></div>'
      + '<div id="lte-here" style="flex:0 0 auto;min-height:24px;'
      + 'font-size:12px;margin-bottom:6px;color:' + ROW_LABEL + '"></div>'
      + '<div style="display:flex;gap:10px;flex:3 1 0;min-height:0">'
      + panel('Scan -- which cells there are, and whose',
              '<table><thead><tr><th>MHz</th><th>EARFCN</th><th>PCI</th>'
              + '<th>OPERATOR</th><th>TAC</th><th>CELL IDENTITY</th>'
              + '<th>5G</th><th>PSS / MARGIN</th></tr></thead>'
              + '<tbody id="lte-scan-rows"></tbody></table>'
              + '<div id="lte-scan-note" style="font-size:12px;'
              + 'margin-top:6px;color:' + ROW_MUTED + '"></div>', 4)
      + panel('Cell search -- what PSS and SSS found',
              '<table style="table-layout:fixed;width:100%">' + COLS
              + '<tbody id="lte-cell-rows"></tbody></table>'
              + '<div id="lte-cell-note" style="font-size:12px;'
              + 'margin-top:6px;color:' + ROW_MUTED + '"></div>', 3)
      + panel('Broadcast -- what the cell says about itself',
              '<table style="table-layout:fixed;width:100%">' + COLS
              + '<tbody id="lte-mib-rows"></tbody></table>'
              + '<div style="flex:0 0 auto;display:flex;align-items:center;'
              + 'margin:6px 0 8px"><span id="lte-mib-note" style="flex:1;'
              + 'font-size:12px;color:' + ROW_MUTED + '"></span>'
              + '<button id="lte-again" style="' + TOOL_BUTTON
              + 'font-size:12px;padding:2px 10px;display:none">Read again'
              + '</button></div>'
              + '<div id="lte-sib1-note" style="font-size:12px;'
              + 'margin-bottom:8px"></div>'
              + '<div id="lte-nr" style="font-size:12px;margin-bottom:8px;'
              + 'color:' + ROW_VALUE + '"></div>'
              + BLOCKS_MARKUP('lte-blocks')
              + '<div style="font-size:12px;margin-top:10px;color:' + ROW_LABEL
              + '">Findings</div>'
              + '<div id="lte-findings" style="font-size:12px;line-height:1.4;'
              + 'color:' + ROW_VALUE + '"></div>', 3)
      + '</div>',
    render(msg) {
      if (msg.kind === 'waterfall_row') {
        if (!charting) chart.renderRow(msg.row, msg.at);
      } else if (msg.kind === 'lte_pss') {
        if (charting) drawSeries('pss', msg.data);
      } else if (msg.kind === 'lte_sss') {
        if (charting) drawSeries('sss', msg.data);
      } else if (msg.kind === 'lte_channel') {
        if (charting) drawSeries('channel', msg.data);
      } else if (msg.kind === 'lte_ports') {
        if (charting) drawSeries('ports', msg.data);
      } else if (msg.kind === 'lte_scatter') {
        if (charting) drawScatter(msg.x, msg.y);
      } else if (msg.kind === 'state') {
        if (msg.state.type === 'lte_state') renderState(msg.state);
        else if (msg.state.type === 'receiver_state') {
          elements().record.show(msg.state);
          renderAxis(msg.state);
        }
      }
    },
  };
})();
