// The 5G view: the waterfall, a button that walks a band, the cells it found
// with whose they are, and one of them measured while the reader looks at it.
// Wrapped in an IIFE so `NrView` is the only name
// this file adds to the shared global scope.
//
// Every sentence here arrives chosen (`model/nr_view_model.h`): where the scan
// is, why there is none, what came of a cell's broadcast, why it has no
// operator, whether it has a SIB1, and every line of the panels beside the list.
// This picks colours, lays out rows, and keeps which row the reader is on.
const NrView = (function () {
  let els = null;

  function elements() {
    if (!els) {
      els = {
        wf: document.getElementById('nr-waterfall'),
        markers: document.getElementById('nr-markers'),
        axis: document.getElementById('nr-axis'),
        wfWrap: document.getElementById('nr-waterfall-wrap'),
        grid: document.getElementById('nr-charts-grid'),
        charts: document.getElementById('nr-charts'),
        bands: document.getElementById('nr-bands'),
        measures: document.getElementById('nr-measures'),
        watch: document.getElementById('nr-watch'),
        sib1: document.getElementById('nr-sib1'),
        cc: {},
        scan: document.getElementById('nr-scan'),
        head: document.getElementById('nr-head'),
        note: document.getElementById('nr-note'),
        rows: document.getElementById('nr-rows'),
        count: document.getElementById('nr-count'),
        which: document.getElementById('nr-which'),
        facts: document.getElementById('nr-facts'),
        searchFacts: document.getElementById('nr-search-facts'),
      };
      els.rows.onclick = (ev) => {
        const tr = ev.target.closest('tr');
        if (!tr || !last) return;
        const cell = last.cells[tr.sectionRowIndex];
        selected = keyOf(cell);
        renderCells(last);
        sendCommand('nr cell ' + cell.entry);
      };
      for (const key of ['pss', 'sss', 'channel', 'index', 'scatter'])
        els.cc[key] = document.getElementById('nr-c-' + key);
      els.charts.onclick = () => showCharts(!charting);
      els.bands.onclick = (ev) => {
        if (ev.target.dataset.band)
          sendCommand('nr band ' + ev.target.dataset.band);
      };
      els.scan.onclick = () => sendCommand(scanning ? 'scan stop' : 'scan nr');
    }
    return els;
  }

  const LABEL = '#849cac';
  const VALUE = '#e2ecf3';
  const MUTED = '#788c9b';
  const WARNING = '#fabe4a';
  const MARKER = '#50dcf0';

  let scanning = false;
  let marks = [];
  // What the rows show, so that they are rebuilt only when that changes.
  let rowSig = null, bandSig = null;
  let last = null;
  // Whether there is anything for the charts to be of.
  let measured = false;
  // The cell the receiver was on when the page last heard, so that the panel
  // goes along when it moves.
  let watched = null;
  // The cell in the panel, by what it is: rows move as a scan finds more.
  let selected = null;

  const keyOf = (c) => c.hz + ':' + c.pci;

  const chart = createFreqChart({ retune: true });

  // Swapped on the toggle: nr_state is in both, and the waterfall is not sent
  // while the charts are up. Mutated in place.
  const SIGNAL_STREAMS = ['nr_state', 'waterfall'];
  const CHART_STREAMS = ['nr_state', 'nr_pss', 'nr_sss', 'nr_channel',
                         'nr_index', 'nr_scatter'];
  const streams = SIGNAL_STREAMS.slice();
  let charting = false;

  function showCharts(on) {
    const e = elements();
    charting = on;
    e.wfWrap.hidden = on;
    e.wfWrap.style.display = on ? 'none' : 'flex';
    e.grid.hidden = !on;
    e.grid.style.display = on ? 'grid' : 'none';
    e.charts.textContent = on ? 'Show waterfall' : 'Show charts';
    streams.length = 0;
    for (const name of on ? CHART_STREAMS : SIGNAL_STREAMS) streams.push(name);
    if (typeof subscribeToActiveView === 'function') subscribeToActiveView();
    resizeCanvases();
    if (on) clearCharts();
    renderMarkers();
  }

  function resizeCanvases() {
    const e = elements();
    const box = measure(e.wf);
    fitCanvas(e.wf, box.width, box.height);
    chart.resize();
    for (const key in e.cc) {
      const b = measure(e.cc[key]);
      fitCanvas(e.cc[key], b.width, b.height);
    }
  }

  // Fixed, so that a cell heard weakly looks weak.
  const TRACE = '#5adcc8';
  const SERIES = {
    nr_pss: { key: 'pss', lower: 0, upper: 1, color: TRACE,
              name: (i, n) => {
                const from = i - (n - 1) / 2;
                return 'sample ' + (from > 0 ? '+' : '') + from
                  + ' from where it was found';
              } },
    nr_sss: { key: 'sss', lower: 0, upper: 1, color: TRACE,
              name: (i) => 'N_ID_1 ' + i },
    nr_channel: { key: 'channel', lower: -25, upper: 15, color: TRACE,
                  unit: ' dB',
                  name: (i, n) => 'subcarrier ' + (i + 1) + ' of ' + n },
    nr_index: { key: 'index', lower: 0, upper: 1, color: '#a9c5d6',
                bars: true, name: (i) => 'reference signal ' + i },
  };

  function drawScatter(x, y) {
    drawPointsChart(elements().cc.scatter, x, y, { xMax: 2, yMax: 2,
      round: true, color: TRACE,
      name: (i, q) => 'I ' + i.toFixed(2) + '   Q ' + q.toFixed(2) });
  }

  // Nothing is sent while there is nothing measured, so what a chart had of
  // the last cell would stay under the next one's name.
  function clearCharts() {
    for (const kind in SERIES)
      drawSeriesChart(elements().cc[SERIES[kind].key], [], SERIES[kind]);
    drawScatter([], []);
  }

  function chartCell(key, label) {
    return '<div style="min-width:0;min-height:0;display:flex;'
      + 'flex-direction:column"><div class="label">' + label + '</div>'
      + '<canvas id="nr-c-' + key + '" style="flex:1 1 0;min-height:0;'
      + 'width:100%"></canvas></div>';
  }

  function renderAxis(state) {
    const lower = state.center_hz - state.sample_rate_hz / 2;
    const upper = state.center_hz + state.sample_rate_hz / 2;
    chart.setCaption(elements().axis, (lower / 1e6).toFixed(3) + ' - '
      + (upper / 1e6).toFixed(3) + ' MHz   (newest at top)');
    chart.onReceiver(state);
    renderMarkers();
  }

  // One pill for each frequency with cells on it, as the server words it.
  function renderMarkers() {
    elements().markers.innerHTML = marks.map((m) => {
      const pct = chart.markerPercent(m.hz);
      return pct === null ? '' : '<div style="position:absolute;top:0;left:'
        + pct + '%;transform:translateX(-50%);white-space:nowrap;'
        + 'font:11px monospace;padding:1px 4px;border:1px solid ' + MARKER
        + ';border-radius:2px;background:#133;font-weight:bold;color:'
        + MARKER + '">' + escapeHtml(m.label) + '</div>';
    }).join('');
  }

  function renderState(s) {
    const e = elements();

    scanning = s.scanning;
    e.scan.textContent = scanning ? 'Stop' : 'Scan band ' + s.band;
    e.scan.disabled = !scanning && !s.can_start;
    e.scan.style.opacity = e.scan.disabled ? '0.5' : '1';
    e.scan.style.cursor = e.scan.disabled ? 'default' : 'pointer';
    e.head.textContent = '5G   band ' + s.band + '   '
      + (s.lower_hz / 1e6).toFixed(0) + ' - ' + (s.upper_hz / 1e6).toFixed(0)
      + ' MHz';
    e.note.textContent = s.note;
    e.note.style.color = scanning || s.ended_badly ? WARNING : LABEL;
    e.count.textContent = s.cells.length;
    renderBands(s);
    marks = s.marks;
    renderMarkers();
    if (measured && !s.measured) clearCharts();
    measured = s.measured;
    last = s;
    renderCells(s);
  }

  // The bands this receiver reaches, the one Scan walks lit.
  function renderBands(s) {
    const sig = s.band + ':' + s.bands.join();
    if (sig === bandSig) return;
    bandSig = sig;
    elements().bands.innerHTML = bandButtons(s.bands, s.band);
  }

  // One cell, in the two panels beside the list. The measurements are of the watched one, so for
  // any other they are left out.
  function renderCell(s, cell) {
    const e = elements();
    const mine = cell && cell.watched;
    e.which.textContent = cell ? 'PCI ' + cell.pci + ' at '
      + (cell.hz / 1e6).toFixed(2) + ' MHz' : 'no cell yet';
    e.sib1.textContent = cell ? cell.sib1_says : '';
    // Before one is measured the two notes are the same.
    e.watch.textContent = mine ? s.watch_note : s.other_note;
    renderRows(e.measures, s.measures.map(([name, ...values]) => [
      '<td style="color:' + LABEL + '">' + escapeHtml(name) + '</td>',
      ...values.map((v, i) => '<td style="text-align:right;color:'
        + (i ? LABEL : VALUE) + '">' + (mine ? escapeHtml(v) : '--')
        + '</td>'),
    ]));
    renderBlocks('nr-blocks', cell ? cell.blocks : { rows: [], note: '' });
    const facts = s.fact_names.map((name, i) => [
      '<td style="color:' + LABEL + '">' + escapeHtml(name) + '</td>',
      '<td style="color:' + VALUE + '">'
        + (cell ? escapeHtml(cell.facts[i]) : '--') + '</td>',
    ]);
    renderRows(e.facts, facts.slice(0, s.facts_said));
    renderRows(e.searchFacts, facts.slice(s.facts_said));
  }

  // The list is rebuilt only when it changes, so that a click lands on a row
  // still there. The panel changes with every look.
  function renderCells(s) {
    const e = elements();
    const on = s.cells.find((c) => c.watched);
    const now = on ? keyOf(on) : null;
    if (now !== watched) {
      watched = now;
      clearCharts();
      if (now) selected = now;
    }
    // The first until the reader picks one, and again if theirs is dropped.
    const at = Math.max(0, s.cells.findIndex((c) => keyOf(c) === selected));
    renderCell(s, s.cells[at]);
    const sig = at + JSON.stringify(s.cells.map((c) =>
      [c.hz, c.pci, c.entry, c.operators, c.tracking_areas, c.cell_identities,
       c.pss, c.sss, c.broadcast, c.watched]));

    if (sig === rowSig) return;
    rowSig = sig;
    renderRows(e.rows, s.cells.map((c) => [
      '<td style="color:' + VALUE + '">' + (c.hz / 1e6).toFixed(2) + '</td>',
      '<td style="color:' + (c.watched ? '#63e4aa' : VALUE) + '">' + c.pci
        + '</td>',
      ...ownerCells(c.operators_read, c.operators, c.tracking_areas,
                    c.cell_identities),
      '<td style="color:' + LABEL + '">' + c.pss.toFixed(2) + ' / '
        + c.sss.toFixed(2) + '</td>',
      '<td style="color:' + LABEL + '">' + escapeHtml(c.broadcast) + '</td>',
    ]), (i) => 'cursor:pointer' + (i === at ? ';background:#1b3a2e' : ''));
  }

  return {
    id: 'nr',
    label: '5G',
    streams: streams,
    resize: resizeCanvases,
    mounted() {
      const e = elements();
      chart.mount({
        wfCanvas: e.wf,
        isActive: () => {
          const p = document.getElementById('panel-nr');
          if (!p || p.hidden || charting) return false;
          const a = document.activeElement;
          return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA'));
        },
        onRedraw: renderMarkers,
      });
    },
    // Three panels across the bottom, as in the LTE view: what the scan found,
    // how one cell is heard, and what it says. The columns are fixed: a cell's
    // words change while a scan runs, and the table would move with them. The
    // operator has what the numbers leave, since it may be a sentence.
    markup:
      '<div style="margin-bottom:8px;flex:0 0 auto">'
      + '<span id="nr-bands"></span>'
      + '<button id="nr-scan" style="' + TOOL_BUTTON
      + 'margin-right:8px">Scan band 78</button>'
      + '<button id="nr-charts" style="' + TOOL_BUTTON
      + '">Show charts</button></div>'
      + '<div id="nr-waterfall-wrap" style="flex:2 1 0;min-height:34%;'
      + 'position:relative;display:flex;flex-direction:column">'
      + '<canvas id="nr-waterfall" style="flex:1 1 0;min-height:0;width:100%">'
      + '</canvas>'
      + '<div id="nr-markers" style="position:absolute;top:0;left:0;right:0;'
      + 'height:0;pointer-events:none"></div>'
      + '<div class="label" id="nr-axis">awaiting receiver_state...</div>'
      + '</div>'
      + '<div id="nr-charts-grid" hidden style="display:none;flex:2 1 0;'
      + 'min-height:34%;grid-template-columns:repeat(3,1fr);'
      + 'grid-template-rows:repeat(2,1fr);gap:10px">'
      + chartCell('pss', 'PSS score around where it was found')
      + chartCell('sss', 'SSS score of each of the 336 N_ID_1')
      + chartCell('channel', 'Channel over the block\'s 240 subcarriers (dB)')
      + chartCell('index', 'Fit of each of the 8 reference signals')
      + chartCell('scatter', 'Broadcast (PBCH) constellation')
      + '</div>'
      + '<div id="nr-head" style="font-size:14px;margin:4px 0 2px;color:'
      + LABEL + '">awaiting nr_state...</div>'
      + '<div id="nr-note" style="font-size:12px;margin-bottom:6px;'
      + 'min-height:2.6em;color:' + LABEL + '"></div>'
      + '<div style="display:flex;gap:10px;flex:3 1 0;min-height:0">'
      + panelMarkup('Scan -- which cells there are, and whose '
          + '(<span id="nr-count">0</span>)',
          '<table style="table-layout:fixed;width:100%;min-width:500px">'
          + '<colgroup><col style="width:58px"><col style="width:38px"><col>'
          + '<col style="width:58px"><col style="width:96px">'
          + '<col style="width:84px"><col style="width:80px"></colgroup>'
          + '<thead><tr><th>MHz</th><th>PCI</th><th>OPERATOR</th>'
          + '<th>TAC</th><th>CELL IDENTITY</th>'
          + '<th>PSS / SSS</th><th>BROADCAST</th></tr></thead>'
          + '<tbody id="nr-rows"></tbody></table>', 2)
      + panelMarkup('Cell search -- <span id="nr-which">no cell yet</span>',
          '<table><thead><tr><th></th>' + ['NOW', 'MIN', 'MEAN', 'MAX'].map(
            (name) => '<th style="text-align:right">' + name + '</th>').join('')
          + '</tr></thead><tbody id="nr-measures"></tbody></table>'
          + '<div id="nr-watch" style="flex:0 0 auto;font-size:12px;margin:6px 0;'
          + 'min-height:2.6em;color:' + LABEL + '"></div>'
          + '<table><tbody id="nr-search-facts"></tbody></table>', 1)
      + panelMarkup('Broadcast -- what the cell says',
          '<div id="nr-sib1" style="flex:0 0 auto;font-size:12px;margin-bottom:6px;'
          + 'min-height:2.6em;color:' + VALUE + '"></div>'
          + '<table><tbody id="nr-facts"></tbody></table>'
          + '<div style="height:10px;flex:0 0 auto"></div>'
          + BLOCKS_MARKUP('nr-blocks'), 1)
      + '</div>',
    render(msg) {
      if (msg.kind === 'waterfall_row') chart.renderRow(msg.row, msg.at);
      else if (SERIES[msg.kind]) {
        const as = SERIES[msg.kind];
        drawSeriesChart(elements().cc[as.key], msg.data, as);
      } else if (msg.kind === 'nr_scatter') drawScatter(msg.x, msg.y);
      else if (msg.kind === 'state') {
        if (msg.state.type === 'nr_state') renderState(msg.state);
        else if (msg.state.type === 'receiver_state') renderAxis(msg.state);
      }
    },
  };
})();
