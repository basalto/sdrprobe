// The Calibration view (web-visualization/17): the staged reference, the
// residual buffer filling, the verdict, and what the references make of
// each other -- wrapped in an IIFE so `CalibrationView` is the only name
// this file adds to the shared global scope.
//
// It can *start* a measurement and stop one. It cannot apply the result:
// a calibration writes a standing fact about this receiver at this site
// (ADR-0018, ADR-0022), so applying is `calibrate stage` plus `apply` on the
// Settings tab -- one more deliberate act. `stage` and not `set ppm`: only the
// server can say a number was measured, and only a measured one is saved.
const CalibrationView = (function () {
  let els = null;

  function elements() {
    if (!els) {
      els = {
        head: document.getElementById('cal-head'),
        status: document.getElementById('cal-status'),
        rows: document.getElementById('cal-rows'),
        refs: document.getElementById('cal-refs'),
        health: document.getElementById('cal-health'),
        notice: document.getElementById('cal-notice'),
        passed: document.getElementById('cal-passed'),
        auto: document.getElementById('cal-auto'),
        search: document.getElementById('cal-search'),
        wf: document.getElementById('cal-waterfall'),
        marks: document.getElementById('cal-marks'),
        axis: document.getElementById('cal-axis'),
        stop: document.getElementById('cal-stop'),
        arfcn: document.getElementById('cal-arfcn'),
        earfcn: document.getElementById('cal-earfcn'),
        scanGsm: document.getElementById('cal-scan-gsm'),
        scan: document.getElementById('cal-scan'),
        bands: document.getElementById('cal-bands'),
        cells: document.getElementById('cal-cells'),
        stage: document.getElementById('cal-stage'),
        claim: document.getElementById('cal-claim'),
        gpsBox: document.getElementById('cal-gps-box'),
        claimBox: document.getElementById('cal-claim-box'),
        staged: document.getElementById('cal-staged'),
      };
    }
    return els;
  }

  // overlay_calibration.c's own colours, as the hex of their exact RGB.
  const PANEL_FILL = '#0c141d';
  const PANEL_EDGE = '#6f8b9a';
  const CAPTION = '#ebf2f6';
  const LABEL = '#a6bcc9';
  const VALUE = '#ebf2f6';
  const MUTED = '#7e97a6';
  const LOCKED = '#63e4aa';
  const WAITING = '#fabe4a';
  const CONTROL = 'background:#1b2836;color:' + CAPTION + ';border:1px solid '
    + PANEL_EDGE + ';padding:4px 10px;font:inherit;cursor:pointer;'
    + 'margin:0 8px 4px 0;';

  // The health indicator's own four states, arriving by name. Nothing here
  // dismisses itself on a timer: a correction is a standing fact about the
  // receiver, and a surface that erased itself could not answer "what am I
  // corrected by?" a minute later.
  const HEALTH_COLOR = {
    good: LOCKED, drifting: '#ff6964', checking: WAITING, unknown: MUTED,
  };

  // Why it has not locked, in words. The *names* are the server's -- one
  // per clause of the gate, in the order the gate ands them, so the one
  // shown is the reason that will clear first. Only the wording is here.
  const UNMET_TEXT = {
    'too-soon': 'listening; the gate wants a few more seconds',
    'too-few-measurements': 'too few readings so far',
    'too-few-residuals': 'the residual buffer is still filling',
    'scatter-too-wide': 'the scatter is too wide to mean anything yet '
      + '— this one will not clear by waiting',
    'weak-cell': 'the cell search barely found a cell',
    'no-fix': 'the GPS has no fix',
    'weak-carrier': 'the carrier barely stands clear of its floor',
  };

  function send(line) {
    if (typeof sendCommand === 'function') sendCommand(line);
  }

  // The channels the GSM scan measured and the cells the LTE one found. Both
  // come from those views' own streams, because it is the same scan.
  let gsm = null;
  function renderGsm(s) {
    const e = elements();
    gsm = s;
    e.scan.style.display = s.have_scan || s.scanning ? '' : 'none';
    if (e.scan.style.display === '') {
      const box = measure(e.scan);
      fitCanvas(e.scan, box.width, box.height);
      drawChannelScan(e.scan, e.scan.getContext('2d'),
        Object.assign({}, s, { arfcn: 0 }));
    }
  }

  let listSig = null, found = [];
  function renderLte(s) {
    const e = elements();
    const sig = s.bands.join() + '|' + s.found.map((f) => f.earfcn + ':'
      + f.pci + ':' + f.pss.toFixed(2)).join();
    if (sig === listSig) return;
    listSig = sig;
    e.bands.innerHTML = s.bands.map((b) => '<button data-band="' + b
      + '" style="' + CONTROL + '">Scan band ' + b + '</button>').join('');
    renderRows(e.cells, s.found.map((f) => [
      '<td>EARFCN ' + f.earfcn + '</td>',
      '<td>' + (f.hz / 1e6).toFixed(1) + ' MHz</td>',
      '<td>cell ' + f.pci + '</td>',
      '<td style="color:' + MUTED + '">PSS ' + f.pss.toFixed(2) + '</td>',
    ]), () => 'cursor:pointer');
    found = s.found;
  }

  // The tuning as it is, because a measurement moves the receiver itself and a
  // pan must not.
  const chart = createFreqChart({ retune: false });
  // CALIBRATION_VIEW_HALF_WIDTH_HZ: what the window shows either side of where
  // the carrier should be.
  const HALF_WIDTH_HZ = 250000;
  const EXPECTED = '#57e5ad', MEASURED = '#ffb53b';
  let framed = '';
  let centreHz = 0;

  // Close in on the carrier when it is a new one, and leave a reader's own
  // zoom alone after that.
  function frameCarrier() {
    const hz = cal ? cal.expected_hz : 0;
    const key = hz + '@' + centreHz;
    if (key === framed || !centreHz) return;
    framed = key;
    if (hz > 0) chart.zoomTo(hz - HALF_WIDTH_HZ, hz + HALF_WIDTH_HZ);
  }

  function renderMarks() {
    const e = elements();
    const mark = (hz, name, color, top) => {
      const at = hz > 0 ? chart.markerPercent(hz) : null;
      return at === null ? '' : '<div style="position:absolute;top:0;bottom:0;'
        + 'left:' + at + '%;border-left:1px solid ' + color + '"><span '
        + 'style="position:absolute;top:' + top + 'px;left:3px;'
        + 'background:rgba(10,15,22,.8);color:' + color + '">' + name
        + '</span></div>';
    };
    e.marks.style.height = 100 * chart.plotHeightFraction() + '%';
    e.marks.innerHTML = cal
      ? mark(cal.expected_hz, 'expected', EXPECTED, 2)
        + mark(cal.measured_hz, 'measured', MEASURED, 18) : '';
  }

  let shownChannel = '';     // the last one put in its field

  // One Stop for a measurement and for either scan.
  let cal = null;
  function renderStop() {
    const busy = !!(cal && (cal.running || cal.scanning
                           || cal.searching));
    elements().stop.disabled = !busy;
    elements().stop.style.opacity = busy ? '1' : '0.45';
  }

  function row(label, value, color) {
    return [
      '<td style="color:' + LABEL + '">' + label + '</td>',
      '<td style="color:' + (color || VALUE) + '">' + value + '</td>',
    ];
  }

  function signed(v, digits) {
    return (v >= 0 ? '+' : '') + v.toFixed(digits === undefined ? 2 : digits);
  }

  // A correction as it is held, to a hundredth: 32 and not 32.00.
  function correction(ppm) {
    return (ppm >= 0 ? '+' : '') + Number(ppm.toFixed(2));
  }

  function renderState(s) {
    const e = elements();

    e.head.textContent = s.locked
      ? 'Locked — ' + correction(s.suggested_ppm) + ' ppm suggested'
      : (s.searching ? 'Searching for a reference…'
        : s.running ? 'Measuring…'
        : s.scanning ? 'Scanning…' : 'Not measuring');
    e.head.style.color = s.locked ? LOCKED
      : (s.running || s.searching ? WAITING : MUTED);

    // The server's own status line, verbatim.
    e.status.textContent = s.status || '';

    const onPulses = s.source === 'gps';
    const mhz = (hz) => hz > 0 ? (hz / 1e6).toFixed(6) + ' MHz' : '--';
    renderRows(e.rows, [
      row('Expected at', mhz(s.expected_hz), EXPECTED),
      row('Measured at', mhz(s.measured_hz) + (s.measured_hz > 0
        ? '   ' + signed(s.offset_hz / 1e3, 1) + ' kHz off' : ''), MEASURED),
      row('Level', s.have_level ? s.peak_dbfs.toFixed(1) + ' dBFS, '
        + s.prominence_db.toFixed(1) + ' dB over its floor' : '--'),
      // Both numbers, because the sequence is what shows whether the
      // scatter is the estimator or the crystal -- which is why
      // `--calibrate` prints every residual rather than a summary.
      row(onPulses ? 'This pulse' : 'This block',
        signed(s.observed_ppm) + ' ppm'),
      row('Median of the run', signed(s.centre_ppm) + ' ppm'),
      row('Standard error', s.sem_ppm.toFixed(2) + ' ppm'),
      row('Spread', s.spread_ppm.toFixed(2) + ' ppm'),
      // ADR-0004: a buffer mixing two sources passes the gate while
      // suggesting a correction belonging to neither, so what measured
      // these is not a detail.
      row('Measured by', s.source),
      row('Readings', s.residuals + ' of ' + s.measurements
        + (onPulses ? ' pulses' : ' blocks')),
      row('Verdict', s.locked
        ? 'locked'
        : (UNMET_TEXT[s.unmet] || s.unmet || 'not measuring'),
        s.locked ? LOCKED : WAITING),
      row('Suggests', correction(s.suggested_ppm) + ' ppm', MUTED),
      row('Applied now', correction(s.applied_ppm) + ' ppm', MUTED),
    ]);

    // They measure one crystal: when they agree the correction
    // is worth trusting, and when they do not that is the most useful thing
    // any of them has said. One that has measured is *not* a
    // disagreement, which is why `have_both` is its own field.
    const refs = [];
    if (s.gsm.valid)
      refs.push('GSM ARFCN ' + s.gsm.arfcn + ': ' + correction(s.gsm.ppm)
        + ' ppm');
    if (s.lte.valid)
      refs.push('LTE EARFCN ' + s.lte.earfcn + ': ' + correction(s.lte.ppm)
        + ' ppm');
    if (s.gps.valid)
      refs.push('GPS pulse: ' + correction(s.gps.ppm) + ' ppm');
    if (s.have_both)
      refs.push(s.apart_ppm <= 2
        ? '— they agree to ' + s.apart_ppm.toFixed(1) + ' ppm'
        : '— they disagree by ' + s.apart_ppm.toFixed(1)
          + ' ppm, which is the most useful thing any has said');
    e.refs.textContent = refs.length ? refs.join('   ')
      : 'no reference has measured this receiver yet';

    e.health.textContent = 'correction health: ' + s.health;
    e.health.style.color = HEALTH_COLOR[s.health] || MUTED;
    e.notice.textContent = s.notice || '';
    const passed = s.passed || [], n = s.passed_count || 0;
    const text = n ? ['Auto passed over ' + n + (n === 1 ? ' channel'
        : ' channels') + (n > passed.length ? ', the last of them' : '') + ':']
      .concat(passed).join('\n') : '';
    if (e.passed.textContent !== text) e.passed.textContent = text;

    cal = s;
    renderStop();
    frameCarrier();
    renderMarks();
    // The channel being measured, unless somebody is typing another.
    const field = s.technology === 1 ? e.earfcn : e.arfcn;
    if (s.channel && (s.running || s.searching) && s.channel !== shownChannel
        && document.activeElement !== field) {
      field.value = s.channel;
      shownChannel = s.channel;
    }
    // Only a lock can be staged, the same rule as the window's Apply PPM.
    e.stage.disabled = !s.locked;
    e.stage.style.opacity = s.locked ? '1' : '0.45';
    e.staged.textContent = s.staged_note || '';
    e.gpsBox.hidden = !s.gps.offered;
    e.claimBox.hidden = !s.claim_label;
    if (s.claim_label && e.claim.textContent !== s.claim_label)
      e.claim.textContent = s.claim_label;
  }

  function button(id, label) {
    return '<button id="' + id + '" style="' + CONTROL + '">' + label
      + '</button>';
  }

  function channelField(id, label, value) {
    return '<label for="' + id + '" style="color:' + LABEL
      + ';display:inline-block;width:110px">' + label + '</label>'
      + '<input id="' + id + '" size="6" value="' + value + '" style="'
      + CONTROL + 'cursor:text;background:#0f1822"> ';
  }

  return {
    id: 'calibration',
    label: 'Calibration',
    streams: ['cal_state', 'gsm_state', 'lte_state', 'waterfall'],
    resize() {
      const e = elements();
      const box = measure(e.wf);
      fitCanvas(e.wf, box.width, box.height);
      chart.resize();
    },
    mounted() {
      const e = elements();
      const measureOn = (id, field, kind) => {
        const go = () => {
          field.blur();
          send('calibrate ' + kind + ' ' + field.value.trim());
        };
        document.getElementById(id).addEventListener('click', go);
        field.addEventListener('keydown', (ev) => {
          if (ev.key === 'Enter') go();
        });
      };
      measureOn('cal-gsm', e.arfcn, 'arfcn');
      measureOn('cal-lte', e.earfcn, 'earfcn');
      chart.mount({ wfCanvas: e.wf, onRedraw: renderMarks,
        isActive: () => {
          const p = document.getElementById('panel-calibration');
          return !!p && !p.hidden
            && document.activeElement.tagName !== 'INPUT';
        } });
      bindReadout(e.scan, (x) => channelScanText(e.scan, x, gsm));
      e.auto.addEventListener('click', () => send('calibrate auto'));
      document.getElementById('cal-gps').addEventListener('click',
        () => send('calibrate gps'));
      e.scanGsm.addEventListener('click', () => send('calibrate scan-gsm'));
      e.scan.addEventListener('click', (ev) => {
        const a = gsm && !gsm.scanning ? channelScanAt(e.scan, ev, gsm) : 0;
        if (a) send('calibrate arfcn ' + a);
      });
      e.bands.addEventListener('click', (ev) => {
        if (ev.target.dataset.band)
          send('calibrate scan-lte ' + ev.target.dataset.band);
      });
      e.cells.addEventListener('click', (ev) => {
        const tr = ev.target.closest('tr');
        if (tr) send('calibrate earfcn ' + found[tr.sectionRowIndex].earfcn);
      });
      elements().stop.addEventListener('click',
        () => send('calibrate stop'));
      // Applying is deliberately not here: it is `apply` on the Settings tab,
      // and the button says where rather than doing it.
      e.claim.addEventListener('click', () => send('calibrate claim'));
      elements().stage.addEventListener('click',
        () => send('calibrate stage'));
    },
    markup:
      // Shrinks and scrolls inside itself on a page too short for it.
      '<div style="flex:1 1 0;min-height:0;display:flex;gap:12px;'
      + 'align-items:stretch">'
      + '<div style="flex:1 1 0;min-width:0;max-width:640px;'
      + 'align-self:flex-start;max-height:100%;box-sizing:border-box;'
      + 'overflow:auto;background:'
      + PANEL_FILL + ';border:1px solid '
      + PANEL_EDGE + ';padding:14px 16px 16px">'
      + '<div id="cal-head" style="font-size:17px;margin-bottom:4px;color:'
      + CAPTION + '">awaiting cal_state...</div>'
      + '<div id="cal-status" style="font-size:13px;margin-bottom:12px;'
      + 'color:' + MUTED + ';min-height:2.6em"></div>'
      + '<div id="cal-search">' + button('cal-auto', 'Auto')
      + '<span style="color:' + MUTED + ';font-size:12px">measure against a '
      + 'cell it finds, and check it on a second</span></div>'
      + '<div id="cal-gps-box" hidden>' + button('cal-gps', 'Measure on GPS')
      + '<span style="color:' + MUTED + ';font-size:12px">about 35 s, with a '
      + 'GPS fix and no cell needed</span></div>'
      + '<div>' + channelField('cal-arfcn', 'GSM ARFCN', '113')
      + button('cal-gsm', 'Measure')
      + button('cal-scan-gsm', 'Scan GSM 900') + '</div>'
      + '<canvas id="cal-scan" title="click a green channel to measure on it" '
      + 'style="display:none;width:100%;height:90px;margin:2px 0 8px;'
      + 'cursor:pointer"></canvas>'
      + '<div>' + channelField('cal-earfcn', 'LTE EARFCN', '6200')
      + button('cal-lte', 'Measure')
      + '<span id="cal-bands"></span></div>'
      + '<table style="margin:2px 0 8px"><tbody id="cal-cells"></tbody></table>'
      + '<div style="margin-bottom:14px">' + button('cal-stop', 'Stop')
      + '</div>'
      + '<table style="margin-bottom:12px">'
      + '<tbody id="cal-rows"></tbody></table>'
      + '<div id="cal-refs" style="font-size:13px;color:' + LABEL + ';'
      + 'margin-bottom:10px"></div>'
      + '<div style="margin-bottom:10px">'
      + button('cal-stage', 'Stage the suggestion')
      + '<span style="color:' + MUTED + ';font-size:12px;margin-left:10px">'
      + 'once locked, then press Apply on the Settings tab to use it and '
      + 'save it, if this receiver and site are named'
      + '</span></div>'
      + '<div id="cal-claim-box" hidden style="margin-bottom:10px">'
      + button('cal-claim', 'Claim')
      + '<span style="color:' + MUTED + ';font-size:12px">saved for this site '
      + 'before corrections named a receiver: use it, and keep it, for this '
      + 'one</span></div>'
      + '<div id="cal-staged" style="font-size:13px;margin-bottom:10px;'
      + 'color:' + LOCKED + ';min-height:1.3em"></div>'
      + '<div id="cal-health" style="font-size:13px"></div>'
      + '<div id="cal-notice" style="font-size:12px;color:' + MUTED + ';'
      + 'min-height:1.2em"></div>'
      // Last, so that a longer list moves nothing.
      + '<div id="cal-passed" style="font-size:12px;color:' + LABEL + ';'
      + 'margin-top:10px;white-space:pre-line"></div>'
      + '</div>'
      + '<div style="flex:1 1 0;min-width:0;display:flex;'
      + 'flex-direction:column">'
      + '<div style="flex:1 1 0;min-height:0;position:relative">'
      + '<canvas id="cal-waterfall" style="position:absolute;inset:0;'
      + 'width:100%;height:100%"></canvas>'
      + '<div id="cal-marks" style="position:absolute;inset:0 0 auto 0;'
      + 'overflow:hidden;pointer-events:none"></div></div>'
      + '<div class="label" id="cal-axis">awaiting receiver_state...</div>'
      + '</div></div>',
    render(msg) {
      if (msg.kind === 'waterfall_row') chart.renderRow(msg.row, msg.at);
      if (msg.kind !== 'state') return;
      if (msg.state.type === 'cal_state') renderState(msg.state);
      else if (msg.state.type === 'gsm_state') renderGsm(msg.state);
      else if (msg.state.type === 'lte_state') renderLte(msg.state);
      else if (msg.state.type === 'receiver_state') {
        const e = elements();
        e.scanGsm.style.display = e.search.style.display =
          msg.state.live ? '' : 'none';
        centreHz = msg.state.center_hz;
        chart.setCaption(e.axis, 'tuned to ' + (centreHz / 1e6).toFixed(6)
          + ' MHz');
        chart.onReceiver(msg.state);
        frameCarrier();
      }
    },
  };
})();
