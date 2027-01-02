// The WiFi view: the networks and devices heard on the left, and on the right
// how the channel is used over the frames as they come. Wrapped in an IIFE so
// `WifiView` is the only name this file adds to the shared global scope.
//
// Every name here was sent by a stranger and may be 32 bytes of anything. The
// server makes it text (`wifi_name_text()`) and lib/table.js keeps it text.
//
// Every sentence arrives chosen (`model/wifi_view_model.h`). This picks
// colours, lays out rows, and keeps which network the reader is on.
const WifiView = (function () {
  let els = null;

  function elements() {
    if (!els) {
      const q = (id) => document.getElementById('wifi-' + id);
      els = { channel: q('channel'), bands: q('bands'), scan: q('scan'), charts: q('charts'),
              save: q('save'), note: q('note'), notice: q('notice'),
              networks: q('networks'), networkCount: q('network-count'),
              which: q('which'), facts: q('facts'), devices: q('devices'),
              deviceCount: q('device-count'), full: q('full'),
              use: q('use'), bar: q('bar'), legend: q('legend'),
              log: q('log-wrap'), logNote: q('log-note'), rows: q('rows'),
              grid: q('charts-grid'), look: q('look'), funnel: q('funnel'),
              cc: { scatter: q('c-scatter'), response: q('c-response') } };
      els.channel.onchange = () =>
        sendCommand('wifi channel ' + els.channel.value);
      els.bands.onclick = (ev) => {
        if (ev.target.dataset.band)
          sendCommand('wifi band ' + ev.target.dataset.band);
      };
      els.scan.onclick = () =>
        sendCommand(last && last.scanning ? 'scan stop' : 'scan wifi');
      els.charts.onclick = () => analysis.flip();
      els.save.onclick = () => sendCommand('wifi save');
      onRow(els.networks, pick);
    }
    return els;
  }

  // A click is of the row it was pressed on: how long ago each was heard
  // changes every second, and with it the rows.
  function onRow(tbody, act) {
    let pressed = null;
    const at = (ev) => {
      const tr = ev.target.closest('tr');
      return tr && last ? last.networks[tr.sectionRowIndex] : null;
    };
    tbody.onmousedown = (ev) => { pressed = at(ev); };
    tbody.onclick = (ev) => {
      const network = pressed || at(ev);
      pressed = null;
      if (network) act(network);
    };
  }

  const LABEL = '#849cac';
  const VALUE = '#e2ecf3';
  const MUTED = '#788c9b';
  const WARNING = '#fabe4a';
  const NAME = '#ffca69';
  const TRACE = '#5adcc8';
  // By the name the server gives each part of the channel's time.
  const SHARES = { management: '#50a0dc', control: '#a9c5d6', data: '#63e4aa',
                   'header not read': '#b48cf0', 'check failed': '#f0785a',
                   'no frame found': '#fabe4a' };

  let last = null;
  let selected = null;      // the address of the network in the panel

  const analysis = createChartSwitch({
    signal: ['wifi_state', 'wifi_log'],
    charts: ['wifi_state', 'wifi_scatter', 'wifi_channel'],
    back: 'Show frames',
    els() {
      const e = elements();
      return { button: e.charts, signal: e.log, grid: e.grid };
    },
    changed: resizeCanvases,
    clear() {
      drawScatter([], []);
      drawResponse([]);
    },
  });

  function resizeCanvases() {
    const { cc } = elements();
    for (const key in cc) {
      const box = measure(cc[key]);
      fitCanvas(cc[key], box.width, box.height);
    }
  }

  function drawScatter(x, y) {
    drawPointsChart(elements().cc.scatter, x, y, { xMax: 1.5, yMax: 1.5,
      round: true, color: TRACE,
      name: (i, q) => 'I ' + i.toFixed(2) + '   Q ' + q.toFixed(2) });
  }

  function drawResponse(data) {
    drawSeriesChart(elements().cc.response, data, { lower: -25, upper: 15,
      color: TRACE, unit: ' dB',
      name: (i, n) => 'subcarrier ' + (i < n / 2 ? i - n / 2
                                                 : '+' + (i - n / 2 + 1)) });
  }

  const ago = (seconds) => seconds < 1 ? 'now'
    : seconds < 120 ? seconds + ' s' : Math.round(seconds / 60) + ' min';
  const level = (dbfs) => dbfs === null ? '--' : dbfs + ' dBFS';

  function pick(network) {
    selected = network.address;
    renderNetworks(last);
    if (last.can_move && network.channel !== last.channel)
      sendCommand('wifi channel ' + network.channel);
  }

  function renderState(s) {
    const e = elements();
    last = s;
    e.scan.textContent = s.scanning ? 'Stop' : 'Scan';
    setEnabled(e.scan, s.scanning || s.can_move);
    setEnabled(e.channel, s.can_move);
    setEnabled(e.save, s.can_save);
    // The one the channels are of and that Scan walks is lit.
    setMarkup(e.bands, s.bands.map((b) => '<button data-band="' + b.band
      + '" aria-pressed="' + (b.band === s.band) + '"'
      + (s.can_move ? '' : ' disabled') + ' style="' + TOOL_BUTTON
      + 'margin-right:8px' + (b.band === s.band
        ? ';color:#63e4aa;border-color:#63e4aa' : '')
      + (s.can_move ? '' : ';opacity:0.5;cursor:default') + '">'
      + escapeHtml(b.name) + '</button>').join(''));
    setMarkup(e.channel, s.channels.map((c) =>
      '<option value="' + c + '">Channel ' + c + '</option>').join(''));
    if (document.activeElement !== e.channel || s.scanning)
      e.channel.value = s.channel;
    e.note.textContent = s.note;
    e.note.style.color = s.warning ? WARNING : LABEL;
    e.notice.textContent = s.notice;
    e.full.textContent = s.full;
    renderUse(s);
    renderNetworks(s);
    e.look.textContent = s.look || 'no frame yet';
    renderRows(e.funnel, s.funnel.map((f) => [cell(f.name, LABEL),
      cell(f.count, VALUE, { style: 'text-align:right;' })]));
  }

  function setEnabled(button, on) {
    button.disabled = !on;
    button.style.opacity = on ? '1' : '0.5';
    button.style.cursor = on ? 'pointer' : 'default';
  }

  function renderUse(s) {
    const e = elements();
    e.use.textContent = s.use;
    setMarkup(e.bar, s.shares.map((p) => '<div style="flex:0 0 auto;width:'
      + p.percent + '%;background:' + SHARES[p.name] + '"></div>').join(''));
    setMarkup(e.legend, s.shares.map((p) => '<span style="white-space:nowrap;'
      + 'margin-right:14px"><span style="color:' + SHARES[p.name]
      + '">&#9632;</span> ' + escapeHtml(p.name) + ' ' + p.percent.toFixed(1)
      + '%</span>').join(' '));
  }

  function renderNetworks(s) {
    const e = elements();
    const one = s.networks.find((n) => n.address === selected);

    e.networkCount.textContent = s.network_count;
    renderRows(e.networks, s.networks.map((n) => [
      cell(n.name, n.named ? NAME : MUTED, { cls: 'wifi-name' }),
      cell(n.channel, n.channel === s.channel ? VALUE : MUTED),
      cell(n.security, LABEL),
      cell(n.level_dbfs === null ? '--' : n.level_dbfs, VALUE, { style: 'text-align:right;' }),
      cell(ago(n.seconds_ago), LABEL, { style: 'text-align:right;' }),
    ]), (i) => 'cursor:pointer' + (s.networks[i] === one ? PICKED_ROW : ''));
    e.which.textContent = one ? one.name + '   ' + one.address
                              : 'click a network';
    const row = labelRow(LABEL, VALUE);
    renderRows(e.facts, s.fact_names.map((name, i) =>
      row(name, one ? one.facts[i] : '--')));
    renderDevices(s, one);
  }

  // Those of the network that is picked, then those that no frame tied to one.
  function renderDevices(s, one) {
    const e = elements();
    const row = (d) => [
      cell(d.address, VALUE, { html: d.random
        ? ' <span style="color:' + MUTED + '" title="an address it made up, '
          + 'which does not last">random</span>' : '',
        style: 'white-space:nowrap;' }),
      cell(d.sent + ' / ' + d.received, LABEL),
      cell(level(d.level_dbfs), LABEL, { style: 'white-space:nowrap;' }),
      cell(ago(d.seconds_ago), LABEL),
      cell(d.asked.join(', '), NAME, { cls: 'wifi-name' }),
    ];
    const head = (text) => [cell(text, MUTED, { span: 5 })];
    const of = one ? s.devices.filter((d) => d.network === one.address) : [];
    const free = s.devices.filter((d) => d.network === '');

    e.deviceCount.textContent = s.device_count;
    renderRows(e.devices, [].concat(
      one ? [head('of this network: ' + (of.length || 'none heard'))] : [],
      of.map(row),
      [head('of no network that was heard: ' + (free.length || 'none'))],
      free.map(row)));
  }

  const log = createLog({
    rows: () => elements().rows,
    same: (a, b) => a.number === b.number,
    limit: 500,
    time: (f) => f.time,
    cells: (f) => [
      cell(f.time.toFixed(3), MUTED),
      cell(f.kind, VALUE),
      cell(f.from, VALUE),
      cell(f.to, VALUE),
      cell(f.name, NAME, { cls: 'wifi-name' }),
      cell(f.rate, LABEL),
      cell(f.length || '--', LABEL, { style: 'text-align:right;' }),
      cell(f.level_dbfs, LABEL, { style: 'text-align:right;' }),
      cell(f.channel, LABEL, { style: 'text-align:right;' }),
    ],
  });

  function renderLog(l) {
    elements().logNote.textContent = l.log_note;
    log.update(l.frames);
  }

  const PANEL = 'background:#111a25;border:1px solid #2c3e50;padding:8px 10px;'
    + 'display:flex;flex-direction:column;min-width:0;min-height:0;';
  const CAPTION = '<div style="color:#bbcdd8;font-size:14px;margin-bottom:6px;'
    + 'flex:0 0 auto;overflow-wrap:anywhere">';

  return {
    id: 'wifi',
    label: 'WiFi',
    streams: analysis.streams,
    resize: resizeCanvases,
    mounted() {
      elements();
      log.mounted();
    },
    markup:
      // A name is up to 32 characters with no place to break, in any script and
      // either direction.
      '<style>.wifi-name{overflow-wrap:anywhere;unicode-bidi:isolate}'
      + '#panel-wifi td{vertical-align:top}'
      + '#wifi-rows .wifi-name{min-width:14em}</style>'
      + '<div style="margin-bottom:6px;flex:0 0 auto">'
      + '<span id="wifi-bands"></span>'
      + '<select id="wifi-channel" aria-label="Channel" style="' + TOOL_BUTTON
      + 'margin-right:8px"></select>'
      + '<button id="wifi-scan" style="' + TOOL_BUTTON
      + 'margin-right:8px">Scan</button>'
      + '<button id="wifi-charts" style="' + TOOL_BUTTON
      + 'margin-right:8px">Show charts</button>'
      + '<button id="wifi-save" style="' + TOOL_BUTTON
      + '">Save frames</button></div>'
      + '<div id="wifi-note" style="flex:0 0 auto;font-size:13px;'
      + 'min-height:1.3em;color:' + LABEL + '">awaiting wifi_state...</div>'
      + '<div id="wifi-notice" style="flex:0 0 auto;font-size:12px;'
      + 'min-height:1.3em;margin-bottom:4px;color:' + LABEL + '"></div>'
      + '<div style="display:flex;gap:10px;flex:1 1 0;min-height:0">'
      + '<div style="flex:2 1 0;min-width:0;min-height:0;display:flex;'
      + 'flex-direction:column;gap:10px">'
      + '<div style="' + PANEL + 'flex:3 1 0">' + CAPTION
      + 'Networks (<span id="wifi-network-count">0</span>)</div>'
      + '<div style="flex:1 1 0;min-height:0;overflow:auto">'
      + '<table style="width:100%"><thead><tr><th>NAME</th><th>CH</th>'
      + '<th>SECURITY</th><th style="text-align:right">dBFS</th>'
      + '<th style="text-align:right">HEARD</th></tr></thead>'
      + '<tbody id="wifi-networks"></tbody></table></div>'
      + '<div id="wifi-full" style="flex:0 0 auto;font-size:12px;color:'
      + WARNING + '"></div></div>'
      + '<div style="' + PANEL + 'flex:3 1 0">' + CAPTION
      + '<span id="wifi-which" class="wifi-name">click a network</span></div>'
      + '<div style="flex:1 1 0;min-height:0;overflow:auto">'
      + '<table><tbody id="wifi-facts"></tbody></table>'
      + '<div style="color:#bbcdd8;font-size:13px;margin:8px 0 4px">Devices '
      + '(<span id="wifi-device-count">0</span>)</div>'
      + '<table style="width:100%"><thead><tr><th>ADDRESS</th>'
      + '<th title="frames it sent, and frames for it">SENT / GOT</th>'
      + '<th>LEVEL</th><th>HEARD</th><th>ASKED FOR</th></tr></thead>'
      + '<tbody id="wifi-devices"></tbody></table></div></div>'
      + '</div>'
      + '<div style="flex:3 1 0;min-width:0;min-height:0;display:flex;'
      + 'flex-direction:column;gap:10px">'
      + '<div style="' + PANEL + 'flex:0 0 auto">' + CAPTION
      + '<span id="wifi-use">Nothing heard yet</span></div>'
      + '<div id="wifi-bar" style="display:flex;height:18px;overflow:hidden;'
      + 'background:#0a0f16"></div>'
      + '<div id="wifi-legend" style="font-size:12px;margin-top:6px;'
      + 'min-height:2.6em;color:' + LABEL + '"></div></div>'
      + '<div id="wifi-log-wrap" style="' + PANEL + 'flex:1 1 0">' + CAPTION
      + 'Frames, the newest first. <span id="wifi-log-note" style="font-size:'
      + '12px;color:' + LABEL + '"></span></div>'
      + '<div style="flex:1 1 0;min-height:0;overflow:auto">'
      + '<table style="width:100%"><thead><tr><th>TIME</th><th>KIND</th>'
      + '<th>FROM</th><th>TO</th><th>NAME</th><th>RATE</th>'
      + '<th style="text-align:right">OCTETS</th>'
      + '<th style="text-align:right">dBFS</th>'
      + '<th style="text-align:right">CH</th></tr></thead>'
      + '<tbody id="wifi-rows"></tbody></table></div></div>'
      + '<div id="wifi-charts-grid" hidden style="display:none;flex:1 1 0;'
      + 'min-height:0;grid-template-columns:repeat(2,1fr);'
      + 'grid-template-rows:repeat(2,1fr);gap:10px">'
      + chartCell('wifi-c-scatter', 'Constellation')
      + '<div style="min-width:0;min-height:0;overflow:auto">'
      + '<div class="label">What became of what was heard</div>'
      + '<table><tbody id="wifi-funnel"></tbody></table>'
      + '<div class="label" style="margin-top:10px">The charts are of a frame '
      + 'of</div><div id="wifi-look" style="color:' + VALUE + '"></div></div>'
      + '<div style="grid-column:1 / 3;min-width:0;min-height:0;display:flex">'
      + '<div style="flex:1 1 0;min-width:0;min-height:0;display:grid">'
      + chartCell('wifi-c-response',
          'Channel over the 52 subcarriers (dB), which 802.11b has none of')
      + '</div></div></div>'
      + '</div></div>',
    render(msg) {
      if (msg.kind === 'wifi_scatter') drawScatter(msg.x, msg.y);
      else if (msg.kind === 'wifi_channel') drawResponse(msg.data);
      else if (msg.kind === 'state') {
        if (msg.state.type === 'wifi_state') renderState(msg.state);
        else if (msg.state.type === 'wifi_log') renderLog(msg.state);
      }
    },
  };
})();
