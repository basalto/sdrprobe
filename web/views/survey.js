// The Survey view (ticket 14, Phase 3's registry shape): `markup`,
// `streams`, `render(msg)` and nothing else -- wrapped in an IIFE so
// `SurveyView` is the only name this file adds to the shared global
// scope (see views/scope.js's comment for why). `lastCandidates` is
// whichever `survey_state` arrived last -- a candidate's mark is decided
// once, server-side (survey_mark_of(), src/model/survey_mark.h), and
// this file only draws it, never recomputing what the server decided.
const SurveyView = (function () {
  let els = null;
  function elements() {
    if (!els) {
      els = {
        surveyChart: document.getElementById('survey-chart'),
        surveyStatus: document.getElementById('survey-status'),
        surveyCount: document.getElementById('survey-count'),
        surveyRows: document.getElementById('survey-rows'),
        surveyDetail: document.getElementById('survey-detail'),
        actions: document.getElementById('survey-actions'),
        around: document.getElementById('survey-around'),
        waterfall: document.getElementById('survey-waterfall'),
        inspect: document.getElementById('survey-inspect'),
        back: document.getElementById('survey-back'),
        from: document.getElementById('survey-from'),
        to: document.getElementById('survey-to'),
        dwell: document.getElementById('survey-dwell'),
        band: document.getElementById('survey-band'),
        sweep: document.getElementById('survey-sweep'),
        ask: document.getElementById('survey-ask'),
        watch: document.getElementById('survey-watch'),
        site: document.getElementById('survey-site'),
        antenna: document.getElementById('survey-antenna'),
        save: document.getElementById('survey-save'),
      };
      els.surveyCtx = els.surveyChart.getContext('2d');
      // Click a candidate to inspect it -- the window's own candidate click
      // (`survey_select`). Candidates travel in peak order, so the row's
      // position is the index the server wants. One handler on the tbody, and
      // the rows rebuild only when they change (below), so a click lands on a
      // row that is still there rather than on the tbody mid-rebuild.
      els.surveyRows.onclick = (ev) => {
        const tr = ev.target.closest('tr');
        if (!tr) return;
        const i = Array.prototype.indexOf.call(els.surveyRows.children, tr);
        if (i >= 0) sendCommand('select candidate ' + i);
      };
    }
    return els;
  }

  // A signature of what the candidate rows show, so they rebuild only when the
  // candidates change -- not every survey_state, which would destroy the row
  // under a click.
  let candidateSig = null;

  // `mark` arrives as survey_mark_name()'s own string, keyed
  // here by name and not by ordinal. It was indexed by the enum's integer
  // in an order this file re-declared wrong -- receiver-like and empty
  // swapped, the pair CLAUDE.md says a reader acts on, green throughout
  // (web-visualization/15). A name cannot be mis-ordered, and one the
  // server adds that this does not know falls back to a signal dot rather
  // than becoming a different mark.
  const MARK_CLASS = {
    signal: 'mark-signal', receiver: 'mark-receiver',
    empty: 'mark-empty', contested: 'mark-contested',
  };
  const MARK_GLYPH = { signal: '●', receiver: '✕', empty: '○', contested: '✕' };
  const MARK_COLOR = {
    signal: '#5adcc8', receiver: '#ff9b64', empty: '#8291a0',
    contested: '#ff6864',
  };
  let lastCandidates = [];
  let lastMissing = [];      // heard here before, and not by this sweep
  // Which candidate the detail panel is about, and the one last scrolled to.
  let selectedIndex = -1, shownIndex = -1;
  let allocations = [];      // what the swept range is set aside for

  // view_survey.c's own button colours, as the hex of their exact RGB, plus the
  // orange a running sweep's button takes.
  const PANEL_EDGE = '#526d7e';    /* 82, 109, 126 */
  const CAPTION = '#ebf2f6';       /* 235, 242, 246 */
  const LABEL = '#a6bcc9';
  const VALUE = '#ebf2f6';
  const ACTIVE = '#fabe4a';        /* 250, 190, 74 -- the window's active button */

  const BUTTON = 'background:#1b2836;color:' + CAPTION + ';border:1px solid '
    + PANEL_EDGE + ';padding:4px 12px;font:inherit;cursor:pointer';

  function send(line) {
    // viewer.js owns the socket; a view never opens one (ADR-0007, restated for
    // JavaScript in the web-view skill).
    if (typeof sendCommand === 'function') sendCommand(line);
  }

  // Whether the last state said a sweep is running, so the one button reads
  // "Sweep" when idle and "Stop" when sweeping -- and sends the matching
  // command. The server owns the truth; this only mirrors it.
  let lastSweeping = false;
  let lastWatching = false;
  let lastAsking = false;
  // The reachable allocations from the last state, and whether the dropdown has
  // been filled from them. The list is constant for a session, so it is built
  // once -- rebuilding it every state would reset a half-open menu.
  let lastBands = [];
  let bandsPopulated = false;

  // A frequency the way the range fields spell it, read back by the same parser:
  // whole megahertz as "24M", otherwise a trimmed decimal, to the hertz.
  function formatMHz(hz) {
    const mhz = hz / 1e6;
    if (Number.isInteger(mhz)) return mhz + 'M';
    return mhz.toFixed(6).replace(/0+$/, '').replace(/\.$/, '') + 'M';
  }

  // The range fields follow what was swept, as the window's do: a sweep around
  // a candidate, or back from one, changes the range nobody typed here. Only
  // when it changes, and never under somebody typing.
  let sweptRange = '';
  let sweptFrom = '', sweptTo = '';     // as the fields spell it
  let sentFrom = null, sentTo = null;   // as they were spelled when sent
  function followSweptRange(lowerHz, upperHz, sweeping) {
    const e = elements();
    const range = lowerHz + '-' + upperHz;
    if (!(upperHz > lowerHz)) return;
    const changed = range !== sweptRange;
    sweptRange = range;
    sweptFrom = formatMHz(lowerHz);
    sweptTo = formatMHz(upperHz);
    // "108m" and Enter leaves the typing in the field: what was sent is not
    // being typed any more, and is respelled once it is what is swept.
    const follow = (field, sent, text) => {
      if ((changed && document.activeElement !== field)
          || ((changed || sweeping) && field.value === sent))
        field.value = text;
    };
    follow(e.from, sentFrom, sweptFrom);
    follow(e.to, sentTo, sweptTo);
    if (sweeping) sentFrom = sentTo = null;
  }

  function chooseBand() {
    const e = elements();
    const i = e.band.selectedIndex - 1;   // 0 is the "Band..." placeholder
    const b = i >= 0 ? lastBands[i] : null;
    if (b) {
      // The window's Band... fills the range and dwell fields; so does this,
      // leaving Sweep to send them. No command: the fields stay authoritative.
      e.from.value = formatMHz(b.from_hz);
      e.to.value = formatMHz(b.to_hz);
      e.dwell.value = b.dwell_s.toFixed(2);
    }
    e.band.selectedIndex = 0;             // back to the placeholder
    showSweep();
  }

  // Zoomed in, Sweep means what the chart shows, and the wider sweep is kept to
  // go back to. A range somebody typed is what they asked for instead.
  function sweepsTheZoom() {
    const e = elements();
    return sweepChart.zoomed() && !!sweptRange
      && e.from.value.trim() === sweptFrom && e.to.value.trim() === sweptTo;
  }
  function showSweep() {
    const { sweep } = elements();
    const text = lastSweeping ? 'Stop'
      : sweepsTheZoom() ? 'Sweep zoomed range' : 'Sweep';
    if (sweep.textContent !== text) sweep.textContent = text;
  }

  function startOrStopSweep() {
    const e = elements();
    if (lastSweeping) { send('sweep stop'); return; }
    const from = e.from.value.trim();
    const to = e.to.value.trim();
    const dwell = e.dwell.value.trim();
    // The three travel as text; the server parses the spellings ("24M", "0.10")
    // with the same parser the window's fields use, and reports a bad range or
    // a missing receiver in the status line.
    if (dwell && sweepsTheZoom())
      send('survey zoom ' + formatMHz(Math.round(sweepChart.viewLowerHz()))
        + ' ' + formatMHz(Math.round(sweepChart.viewUpperHz())) + ' ' + dwell);
    else if (from && to && dwell) {
      sentFrom = e.from.value;
      sentTo = e.to.value;
      send('sweep ' + from + ' ' + to + ' ' + dwell);
    }
  }

  // The site and the antenna: what is in force, and the names used before. One
  // place spelled two ways is two places whose sweeps cannot be compared, so
  // picking an old name has to be as easy as typing a new one.
  const shownPlaces = {};
  // `notes` is what to say of each name beside it, if there is anything.
  function renderPlaces(kind, current, names, notes) {
    const input = document.getElementById('survey-' + kind);
    const menu = document.getElementById('survey-' + kind + '-menu');
    const text = (name, i) => notes[i] ? name + '   ' + notes[i] : name;
    const list = names.map(text).join('\n');
    if (menu.dataset.names !== list) {
      menu.dataset.names = list;
      menu.length = 1;                    // keep the placeholder
      // Built as options, never as markup: these are names somebody typed.
      names.forEach((name, i) => menu.add(new Option(text(name, i), name)));
      menu.disabled = names.length === 0;
    }
    // Only when it changes, and never under somebody typing.
    if (current === shownPlaces[kind]) return;
    if (document.activeElement !== input) {
      shownPlaces[kind] = current;
      input.value = current || '';
    }
  }

  // Commits when the field is left or Enter is pressed, as the window's does.
  function bindPlaces(kind) {
    const input = document.getElementById('survey-' + kind);
    const menu = document.getElementById('survey-' + kind + '-menu');
    const commit = () => {
      const name = input.value.trim();
      if (name) send('survey ' + kind + ' ' + name);
    };
    input.addEventListener('change', commit);
    menu.addEventListener('change', () => {
      input.value = menu.value;
      menu.selectedIndex = 0;             // back to the placeholder
      commit();
    });
  }

  const placeMenu = (kind) => '<select id="survey-' + kind + '-menu" '
    + 'aria-label="' + kind + 's used before" style="background:#16222e;color:'
    + VALUE + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;'
    + 'padding:3px 2px;width:24px;cursor:pointer">'
    + '<option value="" disabled selected hidden></option></select>';

  // The detail panel's tones, keyed by name (survey_detail_tone_name) -- the
  // same RGB view_survey.c's detail_tone_color() draws, so the panel reads the
  // same in both. Never keyed by the enum's ordinal (the swapped-marks lesson).
  const DETAIL_TONE = {
    bright: '#ebf2f6', value: '#d5e2ea', muted: '#7e97a6',
    active: '#fabe4a', info: '#95cde8', warn: '#c8a56e',
  };

  function esc(s) {
    return String(s).replace(/[&<>]/g,
      (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' }[c]));
  }

  // The Selected-candidate panel, rendered from the decided list the server
  // built (survey_detail_view): the browser chooses no sentence, only the
  // colour for a tone it is handed.
  function renderDetail(detail) {
    const { surveyDetail: el, actions, inspect } = elements();
    if (!el) return;
    // The buttons are not in the list below: that is rebuilt on every state,
    // which would take a button out from under a click.
    const label = (detail && detail.inspect_label) || '';
    actions.hidden = !(detail && detail.selected);
    inspect.hidden = !label;
    if (label && inspect.textContent !== label) inspect.textContent = label;
    if (!detail || !detail.selected) {
      el.innerHTML = '<div style="color:' + CAPTION + '">Selected candidate</div>'
        + '<div style="color:' + LABEL + ';margin-top:10px">click a candidate '
        + 'in the chart or the list</div>';
      return;
    }
    el.innerHTML = (detail.lines || []).map((ln) => {
      const color = DETAIL_TONE[ln.tone] || DETAIL_TONE.value;
      const pad = ln.indent ? 'padding-left:16px;' : '';
      return '<div style="color:' + color + ';' + pad + 'margin:2px 0">'
        + esc(ln.text) + '</div>';
    }).join('');
  }

  function renderSurveyState(state) {
    const { surveyStatus, surveyCount, surveyRows, sweep, watch } = elements();
    lastAsking = state.ask_count > 0;
    surveyStatus.textContent = (state.step_count
      ? 'step ' + state.step + ' of ' + state.step_count + '   ' : '')
      + state.status;
    renderDetail(state.detail);
    selectedIndex = state.detail && state.detail.selected
      ? state.detail.index : -1;
    allocations = state.allocations || [];
    followSweptRange(state.lower_hz, state.upper_hz, !!state.sweeping);
    elements().back.hidden = !state.can_go_back;
    lastSweeping = !!state.sweeping;
    lastWatching = !!state.watching;
    if (sweep) {
      showSweep();
      sweep.style.background = lastSweeping ? ACTIVE : '#1b2836';
      sweep.style.color = lastSweeping ? '#0a0f16' : CAPTION;
    }
    // Asking again goes on for a while, so the same button ends it.
    const ask = elements().ask;
    ask.textContent = lastAsking
      ? 'Stop asking ' + state.asking + '/' + state.ask_count
      : 'Ask again' + (state.changes ? ' (' + state.changes + ')' : '');
    ask.style.background = lastAsking ? ACTIVE : '#1b2836';
    ask.style.color = lastAsking ? '#0a0f16' : CAPTION;
    // Watch reads "Stop watching" while a watch is folding each sweep into the
    // site's history, the way the window's button does.
    if (watch) {
      watch.textContent = lastWatching
        ? 'Stop watching (' + (state.watch_sweeps || 0) + ')' : 'Watch';
      watch.style.background = lastWatching ? ACTIVE : '#1b2836';
      watch.style.color = lastWatching ? '#0a0f16' : CAPTION;
    }
    const [site, antenna] = state.installation || [];
    renderPlaces('site', site || '', state.sites || [],
                 state.site_ppm || []);
    renderPlaces('antenna', antenna || '', state.antennas || [], []);
    // The band list is constant for a session, so fill the dropdown once.
    lastBands = state.bands || [];
    if (!bandsPopulated && lastBands.length) {
      elements().band.innerHTML = '<option>Band…</option>'
        + lastBands.map((b) => '<option>' + esc(b.name) + '   '
          + b.from_hz / 1e6 + ' - ' + b.to_hz / 1e6 + ' MHz</option>').join('');
      bandsPopulated = true;
    }
    lastCandidates = state.candidates || [];
    lastMissing = state.missing || [];
    const marked = (mark) => lastCandidates.filter((c) => c.mark === mark).length;
    const odd = [[marked('receiver'), 'like the receiver itself'],
                 [marked('empty'), 'empty']].filter(([n]) => n);
    surveyCount.textContent = state.candidate_count
      + odd.map(([n, what]) => ', ' + n + ' ' + what).join('');
    // Rebuilt only when the candidates change, so a click lands on a row that
    // is still there (the FM Band II lesson).
    const sig = selectedIndex + '|' + lastCandidates.map((c) => Math.round(c.hz) + ':' + c.mark + ':'
      + c.power_dbfs.toFixed(1) + ':' + c.seen).join('|');
    if (sig !== candidateSig) {
      candidateSig = sig;
      renderRows(surveyRows, lastCandidates.map((c) => {
        const cls = MARK_CLASS[c.mark] || 'mark-signal';
        const glyph = MARK_GLYPH[c.mark] || '●';
        return [
          '<td class="' + cls + '">' + glyph + '</td>',
          '<td>' + (c.hz / 1e6).toFixed(4) + ' MHz</td>',
          '<td>' + c.power_dbfs.toFixed(1) + ' dBFS</td>',
          '<td>' + (c.has_carrier ? Math.round(c.width_hz / 1e3) + ' kHz' : '-') + '</td>',
          '<td>' + (c.has_carrier ? c.shape : '-') + '</td>',
          '<td' + (c.seen === 'new' ? ' style="color:' + NEW_HERE + '"' : '')
            + '>' + c.seen + '</td>',
        ];
      }), (i) => 'cursor:pointer'
        + (i === selectedIndex ? ';background:#1b3a2e' : ''));
      if (selectedIndex >= 0 && selectedIndex !== shownIndex) {
        const row = surveyRows.children[selectedIndex];
        if (row) row.scrollIntoView({ block: 'nearest' });
      }
      shownIndex = selectedIndex;
    }
  }

  // The sweep chart as a freqchart (lib/freqchart.js): the same rich axes,
  // zoom, pan and vertical scale as every other spectrum -- view-only, since a
  // sweep is a range of its own, not a receiver tuning, so a pan does not
  // retune. The candidate marks are drawn over the fresh trace through the
  // chart's own x/y mapping (its onRedraw hook), so they follow a zoom and drop
  // off when a candidate is panned out of view.
  const sweepChart = createFreqChart({ hasSpectrum: true, retune: false,
                                       behind: drawAllocations });

  // The allocations, shaded behind the trace, so a peak is read against what
  // was expected there. Two tints in turn, only to keep neighbours apart:
  // neither means anything. A name where there is room for it; the box beside
  // the pointer has the rest.
  const TINT = ['rgba(120,100,170,.16)', 'rgba(90,130,170,.16)'];
  function drawAllocations(ctx, plot, xAt) {
    ctx.font = '11px monospace';
    allocations.forEach((a, i) => {
      const from = Math.max(plot.x, xAt(a.lower_hz));
      const to = Math.min(plot.x + plot.width, xAt(a.upper_hz));
      if (!(to > from)) return;
      ctx.fillStyle = TINT[i % 2];
      ctx.fillRect(from, plot.y, Math.max(1, to - from), plot.height);
      ctx.fillStyle = 'rgba(130,160,190,.35)';
      ctx.fillRect(Math.round(from), plot.y, 1, plot.height);
      if (to - from > ctx.measureText(a.name).width + 10) {
        ctx.fillStyle = 'rgba(156,178,196,.8)';
        ctx.fillText(a.name, from + 5, plot.y + 12);
      }
    });
  }

  // The window's two history marks, along the foot of the plot: what this site
  // has not heard before, and what it has and this sweep did not.
  const NEW_HERE = '#78d68c', GONE_QUIET = '#be8c78';

  function drawHistoryMarks(ctx) {
    const plot = sweepChart.specPlot(), foot = plot.y + plot.height;
    ctx.fillStyle = NEW_HERE;
    for (const c of lastCandidates) {
      const x = c.seen === 'new' ? sweepChart.specX(c.hz) : null;
      if (x === null) continue;
      ctx.beginPath();
      ctx.moveTo(x, foot - 9);
      ctx.lineTo(x - 5, foot);
      ctx.lineTo(x + 5, foot);
      ctx.fill();
    }
    ctx.strokeStyle = GONE_QUIET;
    ctx.beginPath();
    for (const m of lastMissing) {
      const x = sweepChart.specX(m.hz);
      if (x === null) continue;
      ctx.moveTo(x, foot - 9); ctx.lineTo(x, foot - 1);
      ctx.moveTo(x - 5, foot - 1); ctx.lineTo(x + 5, foot - 1);
    }
    ctx.lineWidth = 2;
    ctx.stroke();
    ctx.lineWidth = 1;
  }

  function drawCandidateMarks() {
    const { surveyCtx } = elements();
    drawHistoryMarks(surveyCtx);
    const chosen = lastCandidates[selectedIndex];
    const at = chosen ? sweepChart.specX(chosen.hz) : null;
    if (at !== null) {
      const plot = sweepChart.specPlot();
      surveyCtx.fillStyle = 'rgba(235,242,246,.55)';
      surveyCtx.fillRect(Math.round(at), plot.y, 1, plot.height);
      surveyCtx.strokeStyle = CAPTION;
      surveyCtx.beginPath();
      surveyCtx.arc(at, sweepChart.specY(chosen.power_dbfs) - 6, 6, 0,
                    2 * Math.PI);
      surveyCtx.stroke();
    }
    for (const c of lastCandidates) {
      const x = sweepChart.specX(c.hz);
      if (x === null) continue;
      surveyCtx.fillStyle = MARK_COLOR[c.mark] || '#5adcc8';
      surveyCtx.beginPath();
      surveyCtx.arc(x, sweepChart.specY(c.power_dbfs) - 6, 3, 0, 2 * Math.PI);
      surveyCtx.fill();
    }
  }

  // The candidate nearest a click, within a finger's width rather than exactly
  // under it -- a carrier can be a fraction of a pixel wide here. The window's
  // own reach (sdrgui_survey_chart_peak_at).
  const CLICK_REACH_PX = 8;
  function nearestTo(list, canvasX) {
    let nearest = -1, nearestAway = CLICK_REACH_PX;
    list.forEach((c, i) => {
      const x = sweepChart.specX(c.hz);
      if (x === null) return;
      const away = Math.abs(x - canvasX);
      if (away < nearestAway || (nearest < 0 && away === nearestAway)) {
        nearest = i;
        nearestAway = away;
      }
    });
    return nearest;
  }
  function selectAt(canvasX) {
    const i = nearestTo(lastCandidates, canvasX);
    if (i >= 0) send('select candidate ' + i);
  }

  // The candidate `by` rows along, round from either end to the other.
  function walk(by) {
    const n = lastCandidates.length;
    if (!n) return;
    const next = selectedIndex < 0 ? (by > 0 ? 0 : n - 1)
                                   : (selectedIndex + by + n) % n;
    send('select candidate ' + next);
  }

  const MARK_TEXT = { receiver: 'looks like the receiver', empty: 'empty',
                      contested: 'looks like the receiver, and is not' };
  function describeAt(canvasX) {
    const hz = sweepChart.specHz(canvasX);
    const inside = allocations.filter((a) => hz >= a.lower_hz && hz < a.upper_hz);
    return [describeMark(canvasX)].concat(inside.map((a) => a.name))
      .filter((line) => line).join('\n');
  }
  function describeMark(canvasX) {
    const c = lastCandidates[nearestTo(lastCandidates, canvasX)];
    if (c) return 'candidate at ' + (c.hz / 1e6).toFixed(4) + ' MHz   '
      + c.power_dbfs.toFixed(1) + ' dBFS'
      + (c.has_carrier ? '\n' + Math.round(c.width_hz / 1e3) + ' kHz wide, '
         + c.shape : '')
      + (c.seen !== '-' ? '\nheard here: ' + c.seen : '')
      + (MARK_TEXT[c.mark] ? '\n' + MARK_TEXT[c.mark] : '');
    const m = lastMissing[nearestTo(lastMissing, canvasX)];
    return m ? 'gone quiet: ' + (m.hz / 1e6).toFixed(4) + ' MHz\n' + m.heard
             : '';
  }

  function drawSurveyChart(lowerHz, upperHz, power) {
    sweepChart.onDataSpan(lowerHz, upperHz);
    sweepChart.renderSpectrum(power);   // onRedraw draws the candidate marks
  }

  return {
    id: 'survey',
    label: 'Survey',
    // Where the chart's window starts: what a pan moves, for check-web-layout.
    chartLowerHz() { return sweepChart.viewLowerHz(); },
    streams: ['survey_spectrum', 'survey_state'],
    // The sweep chart is matched to what CSS laid it out at. Clearing it
    // on a resize costs nothing here: unlike a waterfall this canvas is
    // redrawn whole from the next `survey_spectrum`, which carries the
    // entire swept range every time.
    resize() {
      const c = elements().surveyChart;
      const box = measure(c);

      fitCanvas(c, box.width, box.height);
      sweepChart.resize();
    },
    // The chart takes two thirds of the room and the candidate list the
    // rest, scrolling inside itself -- a sweep can find three signals or
    // three hundred, and the page must be the viewport either way.
    //
    // It was an even split, which spent half the panel on a table that is
    // *empty* on a capture (a sweep needs a live receiver) and has a
    // scrollbar when it is not. The chart is the thing being watched.
    // The window's Sweep controls: a range, a dwell, and the button that starts
    // the walk. The survey was otherwise read-only here -- able to watch a
    // sweep but never start one, which is why `./sdrprobe web` could only ever
    // show "press Sweep to survey the range" with no Sweep to press.
    mounted() {
      const e = elements();
      sweepChart.mount({
        specCanvas: e.surveyChart,
        isActive: () => {
          const p = document.getElementById('panel-survey');
          if (!p || p.hidden) return false;
          const a = document.activeElement;
          return !(a && (a.tagName === 'INPUT' || a.tagName === 'TEXTAREA'));
        },
        onRedraw: () => { drawCandidateMarks(); showSweep(); },
        onClick: selectAt,
        describe: describeAt,
      });
      onPageKey('survey', { n: () => walk(1), p: () => walk(-1),
                            a: () => send('survey ask') });
      e.sweep.addEventListener('click', startOrStopSweep);
      // Band... fills the range and dwell from a reachable allocation.
      e.band.addEventListener('change', chooseBand);
      // Enter in any field starts the sweep, the way the window commits a field.
      for (const f of [e.from, e.to]) f.addEventListener('input', showSweep);
      for (const f of [e.from, e.to, e.dwell])
        f.addEventListener('keydown', (ev) => {
          if (ev.key === 'Enter') startOrStopSweep();
        });
      // Ask again (the confirmation pass over what changed) and Watch (keep
      // sweeping, folding each into the site's history). The server refuses
      // with the session's own words -- no receiver, nothing to ask, no site.
      e.ask.addEventListener('click', 
        () => send(lastAsking ? 'survey ask stop' : 'survey ask'));
      e.watch.addEventListener('click',
        () => send(lastWatching ? 'survey watch stop' : 'survey watch'));
      // Where the selected candidate goes next. The server knows which one that
      // is, and moves the page by moving its own screen.
      e.around.addEventListener('click', () => send(('survey around ' + e.dwell.value.trim()).trim()));
      e.waterfall.addEventListener('click', () => send('survey waterfall'));
      e.inspect.addEventListener('click', () => send('survey inspect'));
      e.back.addEventListener('click', () => send('survey back'));
      // Save writes the sweep and folds it into the site history.
      // A site must be named first -- the server refuses an unnamed save in its
      // own words.
      bindPlaces('site');
      bindPlaces('antenna');
      e.save.addEventListener('click', () => {
        // Commit a site typed but not yet entered, so Save does not refuse what
        // the operator has clearly just named.
        if (e.site.value.trim()) send('survey site ' + e.site.value.trim());
        if (e.antenna.value.trim())
          send('survey antenna ' + e.antenna.value.trim());
        send('survey save');
      });
    },
    markup:
      '<div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap;'
      + 'flex:0 0 auto;margin-bottom:6px">'
      + '<label style="color:' + LABEL + '">Range <input id="survey-from" '
      + 'size="7" value="24M" style="background:#16222e;color:' + VALUE
      + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;padding:3px 6px">'
      + '</label>'
      + '<label style="color:' + LABEL + '">to <input id="survey-to" size="7" '
      + 'value="1766M" style="background:#16222e;color:' + VALUE
      + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;padding:3px 6px">'
      + '</label>'
      + '<label style="color:' + LABEL + '">dwell (s) <input id="survey-dwell" '
      + 'size="4" value="0.10" style="background:#16222e;color:' + VALUE
      + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;padding:3px 6px">'
      + '</label>'
      + '<select id="survey-band" style="background:#16222e;color:' + VALUE
      + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;padding:3px 6px;'
      + 'width:110px;cursor:pointer"><option>Band…</option></select>'
      + '<button id="survey-sweep" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;font:inherit;'
      + 'cursor:pointer">Sweep</button>'
      + '<button id="survey-ask" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;font:inherit;'
      + 'cursor:pointer">Ask again</button>'
      + '<button id="survey-watch" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;font:inherit;'
      + 'cursor:pointer">Watch</button>'
      + '<button id="survey-back" hidden style="' + BUTTON
      + '">Back to the wider sweep</button>'
      + '</div>' +
      // A second row for the installation and Save -- the window's site/antenna
      // combos and Save survey button. A sweep is refused a save until the site
      // is named, so levels from two sweeps are only ever compared within one.
      '<div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap;'
      + 'flex:0 0 auto;margin-bottom:6px">'
      + '<label style="color:' + LABEL + '">site <input id="survey-site" '
      + 'size="14" placeholder="name this site" style="background:#16222e;color:'
      + VALUE + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;'
      + 'padding:3px 6px"></label>' + placeMenu('site')
      + '<label style="color:' + LABEL + '">antenna <input id="survey-antenna" '
      + 'size="12" style="background:#16222e;color:' + VALUE
      + ';border:1px solid ' + PANEL_EDGE + ';font:inherit;padding:3px 6px">'
      + '</label>' + placeMenu('antenna')
      + '<button id="survey-save" style="background:#1b2836;color:' + CAPTION
      + ';border:1px solid ' + PANEL_EDGE + ';padding:4px 12px;font:inherit;'
      + 'cursor:pointer">Save survey</button>'
      + '</div>' +
      '<div class="label" id="survey-status">no sweep yet</div>' +
      '<canvas id="survey-chart" style="flex:2 1 0;min-height:120px;width:100%">'
      + '</canvas>' +
      '<div class="label">candidates (<span id="survey-count">0</span>)</div>' +
      // Candidates on the left, the Selected-candidate detail on the right --
      // the window's own two-panel arrangement. Each scrolls inside itself.
      '<div style="flex:1 1 0;min-height:0;display:flex;gap:10px">' +
      '<div style="flex:1 1 0;min-height:0;overflow:auto">' +
      '<table>' +
      '<thead><tr><th></th><th>frequency</th><th>level</th><th>width</th><th>shape</th><th>heard here</th></tr></thead>' +
      '<tbody id="survey-rows"></tbody>' +
      '</table></div>' +
      '<div style="flex:1 1 0;min-height:0;display:flex;flex-direction:column;'
      + 'border:1px solid ' + PANEL_EDGE + ';padding:8px 10px;font-size:12px">'
      + '<div id="survey-detail" style="flex:1 1 0;min-height:0;overflow:auto">'
      + '<div style="color:' + CAPTION + '">Selected candidate</div>'
      + '<div style="color:' + LABEL + ';margin-top:10px">click a candidate in '
      + 'the chart or the list</div></div>'
      // Outside the part that scrolls, so a long reading cannot push them away.
      // A wrapper of its own to hide: an inline `display` beats `hidden`.
      + '<div id="survey-actions" hidden><div style="display:flex;gap:8px;'
      + 'flex-wrap:wrap;margin-top:8px">'
      + '<button id="survey-around" style="' + BUTTON
      + '">Scan this frequency</button>'
      + '<button id="survey-waterfall" style="' + BUTTON
      + '">Open waterfall</button>'
      + '<button id="survey-inspect" hidden style="' + BUTTON + '"></button>'
      + '</div></div></div>' +
      '</div>',
    render(msg) {
      if (msg.kind === 'survey_spectrum') drawSurveyChart(msg.lowerHz, msg.upperHz, msg.power);
      else if (msg.kind === 'state' && msg.state.type === 'survey_state') renderSurveyState(msg.state);
    },
  };
})();
