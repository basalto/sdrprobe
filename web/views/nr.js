// The 5G view: the waterfall, a button that walks band 78, and the cells it
// found with whose they are. Wrapped in an IIFE so `NrView` is the only name
// this file adds to the shared global scope.
//
// Every sentence here arrives chosen (`model/nr_view_model.h`): where the scan
// is, why there is none, what came of a cell's broadcast, why it has no
// operator, and every line of the panel beside the list. This picks colours,
// lays out rows, and keeps which row the reader is on.
const NrView = (function () {
  let els = null;

  function elements() {
    if (!els) {
      els = {
        wf: document.getElementById('nr-waterfall'),
        markers: document.getElementById('nr-markers'),
        axis: document.getElementById('nr-axis'),
        scan: document.getElementById('nr-scan'),
        head: document.getElementById('nr-head'),
        note: document.getElementById('nr-note'),
        rows: document.getElementById('nr-rows'),
        count: document.getElementById('nr-count'),
        which: document.getElementById('nr-which'),
        facts: document.getElementById('nr-facts'),
      };
      els.rows.onclick = (ev) => {
        const tr = ev.target.closest('tr');
        if (!tr || !last) return;
        selected = keyOf(last.cells[tr.sectionRowIndex]);
        renderCells(last);
      };
      els.scan.onclick = () => sendCommand(scanning ? 'scan stop' : 'scan nr');
    }
    return els;
  }

  const LABEL = '#849cac';
  const VALUE = '#e2ecf3';
  const MUTED = '#788c9b';
  const OPERATOR = '#ffca69';
  const WARNING = '#fabe4a';
  const MARKER = '#50dcf0';

  let scanning = false;
  let marks = [];
  // What the rows show, so that they are rebuilt only when that changes.
  let rowSig = null;
  let last = null;
  // The cell in the panel, by what it is: rows move as a scan finds more.
  let selected = null;

  const keyOf = (c) => c.hz + ':' + c.pci;

  const chart = createFreqChart({ retune: true });

  function resizeCanvases() {
    const { wf } = elements();
    const box = measure(wf);
    fitCanvas(wf, box.width, box.height);
    chart.resize();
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
    marks = s.marks;
    renderMarkers();
    last = s;
    renderCells(s);
  }

  function renderCells(s) {
    const e = elements();
    // The first until the reader picks one, and again if theirs is dropped.
    const at = Math.max(0, s.cells.findIndex((c) => keyOf(c) === selected));
    const sig = at + JSON.stringify(s.cells);

    if (sig === rowSig) return;
    rowSig = sig;
    const cell = s.cells[at];
    e.which.textContent = cell ? 'PCI ' + cell.pci + ' at '
      + (cell.hz / 1e6).toFixed(2) + ' MHz' : 'no cell yet';
    renderRows(e.facts, s.fact_names.map((name, i) => [
      '<td style="color:' + LABEL + '">' + escapeHtml(name) + '</td>',
      '<td style="color:' + VALUE + '">'
        + (cell ? escapeHtml(cell.facts[i]) : '--') + '</td>',
    ]));
    renderRows(e.rows, s.cells.map((c) => [
      '<td style="color:' + VALUE + '">' + (c.hz / 1e6).toFixed(2) + '</td>',
      '<td style="color:' + VALUE + '">' + c.pci + '</td>',
      '<td style="color:' + (c.operators_read ? OPERATOR : MUTED) + '">'
        + escapeHtml(c.operators) + '</td>',
      '<td style="color:' + VALUE + '">' + escapeHtml(c.tracking_areas)
        + '</td>',
      '<td style="color:' + VALUE + '">' + escapeHtml(c.cell_identities)
        + '</td>',
      '<td style="color:' + LABEL + '">' + c.pss.toFixed(2) + ' / '
        + c.sss.toFixed(2) + '</td>',
      '<td style="color:' + LABEL + '">' + escapeHtml(c.broadcast) + '</td>',
    ]), (i) => 'cursor:pointer' + (i === at ? ';background:#1b3a2e' : ''));
  }

  return {
    id: 'nr',
    label: '5G',
    streams: ['nr_state', 'waterfall'],
    resize: resizeCanvases,
    mounted() {
      const e = elements();
      chart.mount({
        wfCanvas: e.wf,
        isActive: () => {
          const p = document.getElementById('panel-nr');
          if (!p || p.hidden) return false;
          const a = document.activeElement;
          return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA'));
        },
        onRedraw: renderMarkers,
      });
    },
    // A band here fills about ten rows, so the waterfall takes the larger
    // share. The columns are fixed: a cell's words change while a scan runs,
    // and the table would move with them.
    markup:
      '<div style="margin-bottom:8px;flex:0 0 auto">'
      + '<button id="nr-scan" style="' + TOOL_BUTTON + '">Scan band 78</button>'
      + '</div>'
      + '<div style="flex:3 1 0;min-height:34%;position:relative;display:flex;'
      + 'flex-direction:column">'
      + '<canvas id="nr-waterfall" style="flex:1 1 0;min-height:0;width:100%">'
      + '</canvas>'
      + '<div id="nr-markers" style="position:absolute;top:0;left:0;right:0;'
      + 'height:0;pointer-events:none"></div>'
      + '<div class="label" id="nr-axis">awaiting receiver_state...</div>'
      + '</div>'
      + '<div id="nr-head" style="font-size:14px;margin:4px 0 2px;color:'
      + LABEL + '">awaiting nr_state...</div>'
      + '<div id="nr-note" style="font-size:12px;margin-bottom:6px;'
      + 'min-height:2.6em;color:' + LABEL + '"></div>'
      + '<div style="flex:2 1 0;min-height:0;display:flex;gap:16px">'
      + '<div style="flex:1 1 0;min-width:0;overflow:auto">'
      + '<div class="label">cells (<span id="nr-count">0</span>)</div>'
      + '<table style="table-layout:fixed;width:100%"><colgroup>'
      + '<col style="width:11%"><col style="width:7%"><col style="width:21%">'
      + '<col style="width:12%"><col style="width:17%"><col style="width:14%">'
      + '<col style="width:18%"></colgroup>'
      + '<thead><tr><th>MHz</th><th>PCI</th><th>OPERATOR</th>'
      + '<th>TAC</th><th>CELL IDENTITY</th>'
      + '<th>PSS / SSS</th><th>BROADCAST</th></tr></thead>'
      + '<tbody id="nr-rows"></tbody></table></div>'
      + '<div style="flex:0 0 340px;overflow:auto">'
      + '<div class="label" id="nr-which">no cell yet</div>'
      + '<table><tbody id="nr-facts"></tbody></table></div></div>',
    render(msg) {
      if (msg.kind === 'waterfall_row') chart.renderRow(msg.row, msg.at);
      else if (msg.kind === 'state') {
        if (msg.state.type === 'nr_state') renderState(msg.state);
        else if (msg.state.type === 'receiver_state') renderAxis(msg.state);
      }
    },
  };
})();
