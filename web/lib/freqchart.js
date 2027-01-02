// A frequency chart's window, vertical scale, waterfall and input, in one
// place -- so the Scope and every decode view get the same zoom, pan, scale,
// axes and gestures from a few lines each rather than six copies that drift.
//
// It owns a spectrum (optional) and a waterfall over one shared frequency
// window: they are two drawings of the same span, and a reader who zoomed one
// and not the other would have two answers to one question. The arithmetic
// is lib/freqwindow.js; the axes and the colour map
// are lib/chart.js and lib/waterfall.js. This file is `lib/`'s contract
// (ADR-0007): plain data, geometry and canvases, never a message or a view --
// a view hands it canvases and two hooks (is my panel the live one, and
// reposition my markers) and otherwise only feeds it traces, rows and the
// tuning.
//
// A pan that runs past the received span becomes a `tune` when `retune` is on
// (the Scope and the decode views, which the server lets move or refuses); a
// chart whose data is not the receiver's own span -- a swept survey, an
// audio-baseband spectrum -- passes `retune:false` and the pan simply stops
// at the edge. `tuneCommand` is for a view whose own tuning does more than
// move the receiver.
function createFreqChart(opts) {
  opts = opts || {};
  const minSpan = opts.minSpanHz || FW_MIN_SPAN_HZ;
  const retune = opts.retune !== false;
  const tuneCommand = opts.tuneCommand || 'tune';
  const hasSpectrum = !!opts.hasSpectrum;
  // Drawn between a spectrum's axes and its traces: the context, the plot, and
  // the pixel a frequency falls on, which may be outside the plot.
  const behind = opts.behind || (() => {});
  // A view with more than one frequency chart (FM's two baseband spectra) can
  // only let the keys act on the one under the pointer; a view with a single
  // chart lets them act whenever its panel is up.
  const keysNeedHover = !!opts.keysNeedHover;
  let hovered = false;

  const fw = { dataLowerHz: 0, dataUpperHz: 0, viewLowerHz: 0, viewUpperHz: 0 };
  let anchorHz = 0, anchorRate = 0;
  let lastCentreHz = null;          // the receiver centre a pan retunes from

  // The spectrum's dBFS axis (top fixed at full scale, floor moved by +/-),
  // and the waterfall's colour floor (the same keys where there is no
  // spectrum -- the window's INPUT_SCALE_WATERFALL).
  const SPEC_BOTTOM = -120, WF_FLOOR = -100;
  let specTop = 0, specBottom = SPEC_BOTTOM;
  let wfFloor = WF_FLOOR, wfTop = -10;
  // The range the program last gave, so a repeat of it is not news.
  let givenFloor = null, givenTop = null;
  let captionEl = null, captionText = '';
  const SCALE_STEP_DB = 6, FLOOR_MIN = -170, FLOOR_MAX = -20;

  const wf = createWaterfall();
  let lastAverage = null, lastPeak = null;
  let channels = null;              // see setChannels()

  let ref = null;                   // attached canvases + contexts
  let isActive = () => false;
  let onRedraw = () => {};
  // What a view does with a click that was not a drag, given the canvas x it
  // landed on. Null for a chart with nothing to click.
  let onClick = null;
  // What a view knows about a place on the chart, given the canvas x: lines
  // to go under the reading, or an empty string.
  let describe = () => '';
  let rereadSpectrum = () => {}, rereadWaterfall = () => {};

  // The frequency and the level under the pointer, and on a waterfall how
  // long ago. Read from the kept data and not from the picture.
  function readingAt(canvas, x, y) {
    const plot = chartArea(canvas.width, canvas.height);
    const span = fw.dataUpperHz - fw.dataLowerHz;
    if (x < plot.x || x >= plot.x + plot.width ||
        y < plot.y || y >= plot.y + plot.height || !(span > 0)) return null;
    const hz = fwHzAt(fw, plot.x, plot.width, x);
    // As the frequency axis: kilohertz for a baseband chart.
    const where = fw.dataUpperHz < 1e6 ? (hz / 1e3).toFixed(2) + ' kHz'
                                       : (hz / 1e6).toFixed(4) + ' MHz';
    const level = (values) => {
      const i = Math.floor((hz - fw.dataLowerHz) / span * values.length);
      return values[Math.max(0, Math.min(values.length - 1, i))].toFixed(1);
    };
    const channel = channels ? channelAt(channels, hz) : 0;
    let text = where + (channel ? '   ' + channels.name + ' ' + channel : '');
    if (canvas === ref.wfCanvas) {
      const back = Math.floor(y - plot.y);
      const row = wf.rows[wf.rows.length - 1 - back];
      const bin = row ? waterfallBinAt(row, hz) : -1;
      if (row) text += '   ' + (bin < 0 ? 'not received'
                                        : row[bin].toFixed(1) + ' dBFS')
        + '   ' + (back * secPerRow()).toFixed(1) + ' s ago';
    } else if (lastAverage) {
      text += '   ' + level(lastAverage) + ' dBFS'
        + (lastPeak ? '   peak ' + level(lastPeak) : '');
    }
    const more = describe(x);
    return more ? text + '\n' + more : text;
  }

  function fracs() {
    const span = fw.dataUpperHz - fw.dataLowerHz;
    if (span <= 0) return [0, 1];
    let lo = (fw.viewLowerHz - fw.dataLowerHz) / span;
    let hi = (fw.viewUpperHz - fw.dataLowerHz) / span;
    lo = Math.max(0, Math.min(1, lo));
    hi = Math.max(0, Math.min(1, hi));
    if (hi <= lo) return [0, 1];
    return [lo, hi];
  }

  // How long one pixel-row of waterfall stands for: one row is one sample block
  // (SAMPLE_BLOCK_PAIRS pairs) at the current rate, so the scale is fixed by the
  // tuning rather than measured from arrival times -- which jittered with block
  // cadence and drops and made the axis wander. `markerTop()` places a log's marks by it.
  const WATERFALL_BLOCK_PAIRS = 131072;
  function secPerRow() {
    return anchorRate > 0 ? WATERFALL_BLOCK_PAIRS / anchorRate : 0;
  }

  function drawSpectrum() {
    if (!hasSpectrum || !ref.specCanvas) return;
    const c = ref.specCanvas, x = ref.specCtx;
    const plot = chartArea(c.width, c.height);
    const [lo, hi] = fracs();

    x.fillStyle = '#0a0f16';
    x.fillRect(0, 0, c.width, c.height);
    behind(x, plot, (hz) => plot.x + plot.width * (hz - fw.viewLowerHz)
                            / (fw.viewUpperHz - fw.viewLowerHz));
    drawDbfsAxis(x, plot, specTop, specBottom);
    if (lastPeak)
      plotWindow(x, plot, lastPeak, '#e8a355', lo, hi, specTop, specBottom);
    if (lastAverage)
      plotWindow(x, plot, lastAverage, '#5adcc8', lo, hi, specTop, specBottom);
    drawFreqAxis(x, plot, c.height, fw.viewLowerHz, fw.viewUpperHz);
  }

  function waterfallAxes(plot) {
    const c = ref.wfCanvas, x = ref.wfCtx;
    // The gutter and the strip carry only axis labels, and the per-row path
    // scrolls just the plot rect -- so wipe the margins each time, or a
    // changing time scale prints over its old labels and the first rows'
    // low-frequency columns linger beside a later, narrower window.
    x.fillStyle = '#0a0f16';
    x.fillRect(0, 0, plot.x, c.height);
    x.fillRect(0, plot.y + plot.height, c.width,
               c.height - (plot.y + plot.height));
    drawTimeAxis(x, plot, secPerRow());
    // Strip ticks, not lines across the plot: the waterfall scrolls.
    if (!channels || !drawChannelAxis(x, plot, c.height, fw.viewLowerHz,
                                      fw.viewUpperHz, channels))
      drawFreqAxis(x, plot, c.height, fw.viewLowerHz, fw.viewUpperHz, false);
  }

  function drawCaption() {
    if (!captionEl) return;
    const text = captionText + '   color ' + wfFloor.toFixed(0) + '..'
      + wfTop.toFixed(0) + ' dBFS';
    if (captionEl.textContent !== text) captionEl.textContent = text;
  }

  function redrawWaterfall() {
    if (!ref.wfCanvas) return;
    drawCaption();
    const c = ref.wfCanvas, x = ref.wfCtx;
    const plot = chartArea(c.width, c.height);

    waterfallRedrawWindow(x, c, wf, plot, fw.viewLowerHz, fw.viewUpperHz,
                          wfFloor, wfTop);
    waterfallAxes(plot);
  }

  function redrawAll() {
    drawSpectrum();
    redrawWaterfall();
    onRedraw();
  }

  function syncTuning(centerHz, rateHz) {
    const half = rateHz / 2;
    const lower = centerHz - half, upper = centerHz + half;

    if (anchorHz !== centerHz || anchorRate !== rateHz) {
      const span = fw.viewUpperHz - fw.viewLowerHz;
      const middle = (fw.viewUpperHz + fw.viewLowerHz) / 2;
      const shift = centerHz - anchorHz;

      fw.dataLowerHz = lower;
      fw.dataUpperHz = upper;
      if (anchorRate === 0 || span <= 0 || span >= anchorRate) {
        fwReset(fw);
      } else {
        const m = middle + shift;
        fw.viewLowerHz = m - span / 2;
        fw.viewUpperHz = m + span / 2;
        fwClamp(fw, minSpan);
      }
      anchorHz = centerHz;
      anchorRate = rateHz;
      return true;
    }
    fw.dataLowerHz = lower;
    fw.dataUpperHz = upper;
    if (fw.viewUpperHz <= fw.viewLowerHz) { fwReset(fw); return true; }
    return false;
  }

  function pan(fraction) {
    const want = fwPanOverflow(fw, fraction, minSpan);
    if (retune && want !== 0 && lastCentreHz) {
      const target = Math.round(lastCentreHz + want);
      if (target > 0 && typeof sendCommand === 'function')
        sendCommand(tuneCommand + ' ' + target);
    }
    redrawAll();
  }

  // +/- move the scale of whatever this chart draws: the spectrum's dBFS floor
  // and the waterfall's colour floor together, so on the Scope one key lifts
  // the noise out of both at once, and on a waterfall-only view it still acts.
  function scale(up) {
    const by = up ? SCALE_STEP_DB : -SCALE_STEP_DB;
    specBottom = Math.max(FLOOR_MIN, Math.min(FLOOR_MAX, specBottom + by));
    wfFloor = Math.max(FLOOR_MIN, Math.min(wfTop - SCALE_STEP_DB, wfFloor + by));
    redrawAll();
  }

  // The whole span, and both scales where they started: for the waterfall that
  // is the program's range once it has said one.
  function reset() {
    fwReset(fw);
    specBottom = SPEC_BOTTOM;
    wfFloor = givenFloor === null ? WF_FLOOR : givenFloor;
    redrawAll();
  }

  function pointerHz(canvas, clientX) {
    const rect = canvas.getBoundingClientRect();
    const plot = chartArea(canvas.width, canvas.height);
    const scaleX = rect.width > 0 ? canvas.width / rect.width : 1;
    return fwHzAt(fw, plot.x, plot.width, (clientX - rect.left) * scaleX);
  }

  let dragCanvas = null, dragLastX = 0, dragging = false;
  // Shift and a drag pick a range instead of panning. Null when none is being
  // picked; otherwise the canvas and where the drag started.
  let picking = null;
  // A press that has not travelled this far is a click -- the window's own
  // threshold (view_survey.c). Asked only of a chart with something to click:
  // every other one pans from the first pixel.
  const CLICK_SLOP_PX = 5;
  let pressX = 0, pressY = 0, pressLeft = false, moved = false;

  function bindMouse(canvas) {
    if (!canvas) return;
    canvas.addEventListener('wheel', (ev) => {
      if (!isActive()) return;
      ev.preventDefault();
      fwZoom(fw, ev.deltaY < 0 ? 1 / FW_ZOOM_STEP : FW_ZOOM_STEP,
             pointerHz(canvas, ev.clientX), true, minSpan);
      redrawAll();
    }, { passive: false });
    canvas.addEventListener('mousedown', (ev) => {
      if (!isActive() || ev.button === 2) return;
      ev.preventDefault();
      if (ev.shiftKey && ev.button === 0) {
        picking = { canvas, x: plotX(canvas, ev.clientX).x };
        return;
      }
      dragCanvas = canvas; dragLastX = ev.clientX; dragging = true;
      pressX = ev.clientX; pressY = ev.clientY;
      pressLeft = ev.button === 0; moved = false;
    });
    canvas.addEventListener('mouseenter', () => { hovered = true; });
    canvas.addEventListener('mouseleave', () => { hovered = false; });
  }

  // Right-click on a row: the menu for the signal there (lib/signalmenu.js).
  // Bound to the wrapper, so a mark lying over the canvas does not hide it.
  function bindSignalMenu(canvas) {
    if (!canvas) return;
    canvas.parentElement.addEventListener('contextmenu', (ev) => {
      if (!isActive()) return;
      const rect = canvas.getBoundingClientRect();
      const plot = chartArea(canvas.width, canvas.height);
      const x = (ev.clientX - rect.left) * canvas.width / rect.width;
      const y = (ev.clientY - rect.top) * canvas.height / rect.height;
      if (x < plot.x || x >= plot.x + plot.width ||
          y < plot.y || y >= plot.y + plot.height) return;
      ev.preventDefault();
      const row = wf.rows[wf.rows.length - 1 - Math.floor(y - plot.y)];
      const hz = pointerHz(canvas, ev.clientX);
      if (row && waterfallBinAt(row, hz) >= 0)
        openSignalMenu(ev.clientX, ev.clientY, hz, row.at);
    });
  }

  // Where a pointer is across the plot, in page pixels and held to the plot.
  function plotX(canvas, clientX) {
    const rect = canvas.getBoundingClientRect();
    const plot = chartArea(canvas.width, canvas.height);
    const scale = rect.width > 0 ? rect.width / canvas.width : 1;
    const left = rect.left + plot.x * scale;
    return { x: Math.max(left, Math.min(left + plot.width * scale, clientX)),
             top: rect.top + plot.y * scale, height: plot.height * scale };
  }

  function showPick(clientX) {
    const band = document.getElementById('zoom-band');
    const at = plotX(picking.canvas, clientX);
    band.style.left = Math.min(at.x, picking.x) + 'px';
    band.style.width = Math.abs(at.x - picking.x) + 'px';
    band.style.top = at.top + 'px';
    band.style.height = at.height + 'px';
    band.hidden = false;
  }

  function endPick(clientX) {
    const { canvas, x } = picking, to = plotX(canvas, clientX).x;

    dropPick();
    if (Math.abs(to - x) < CLICK_SLOP_PX) return;
    if (fwShow(fw, pointerHz(canvas, x), pointerHz(canvas, to), minSpan))
      redrawAll();
  }

  function dropPick() {
    picking = null;
    document.getElementById('zoom-band').hidden = true;
  }

  function onDragMove(ev) {
    if (picking) { showPick(ev.clientX); return; }
    if (!dragging || !dragCanvas) return;
    if (onClick && !moved && Math.abs(ev.clientX - pressX) < CLICK_SLOP_PX)
      return;
    moved = true;
    const rect = dragCanvas.getBoundingClientRect();
    const scaleX = rect.width > 0 ? dragCanvas.width / rect.width : 1;
    const plot = chartArea(dragCanvas.width, dragCanvas.height);
    const dxPix = (ev.clientX - dragLastX) * scaleX;
    const span = fw.viewUpperHz - fw.viewLowerHz;

    dragLastX = ev.clientX;
    if (span <= 0 || plot.width <= 0) return;
    // Grab and drag: the frequency under the pointer stays under it, so moving
    // right shows lower frequencies -- the view shifts left.
    pan(-dxPix / plot.width);
  }

  function onDragEnd(ev) {
    if (picking) { endPick(ev.clientX); return; }
    const canvas = dragCanvas, clicked = dragging && pressLeft && !moved;

    dragging = false; dragCanvas = null;
    if (!clicked || !canvas || !onClick) return;
    const rect = canvas.getBoundingClientRect();
    const scaleX = rect.width > 0 ? canvas.width / rect.width : 1;
    const scaleY = rect.height > 0 ? canvas.height / rect.height : 1;
    const x = (pressX - rect.left) * scaleX, y = (pressY - rect.top) * scaleY;
    const plot = chartArea(canvas.width, canvas.height);
    // The labels around the plot are not the plot.
    if (x >= plot.x && x < plot.x + plot.width &&
        y >= plot.y && y < plot.y + plot.height)
      onClick(x);
  }

  function onKey(ev) {
    if (picking && ev.key === 'Escape') { dropPick(); return; }
    // With one of these held it is the browser's key: Ctrl and + is its zoom.
    if (ev.ctrlKey || ev.metaKey || ev.altKey || !isActive()) return;
    if (keysNeedHover && !hovered) return;
    switch (ev.key) {
      case 'ArrowUp':
        fwZoom(fw, 1 / FW_ZOOM_STEP, 0, false, minSpan); redrawAll(); break;
      case 'ArrowDown':
        fwZoom(fw, FW_ZOOM_STEP, 0, false, minSpan); redrawAll(); break;
      case 'ArrowLeft': pan(-FW_PAN_FRACTION); break;
      case 'ArrowRight': pan(FW_PAN_FRACTION); break;
      case '+': case '=': scale(true); break;
      case '-': case '_': scale(false); break;
      case '0': reset(); break;
      default: return;
    }
    ev.preventDefault();
  }

  return {
    fw,
    // --- the view attaches its canvases and hooks once, at mount ---
    mount(cfg) {
      ref = {
        specCanvas: cfg.specCanvas || null,
        specCtx: cfg.specCanvas ? cfg.specCanvas.getContext('2d') : null,
        wfCanvas: cfg.wfCanvas || null,
        wfCtx: cfg.wfCanvas ? cfg.wfCanvas.getContext('2d') : null,
      };
      if (cfg.isActive) isActive = cfg.isActive;
      if (cfg.onRedraw) onRedraw = cfg.onRedraw;
      if (cfg.onClick) onClick = cfg.onClick;
      if (cfg.describe) describe = cfg.describe;
      if (ref.specCanvas)
        rereadSpectrum = bindReadout(ref.specCanvas,
          (x, y) => readingAt(ref.specCanvas, x, y));
      if (ref.wfCanvas)
        rereadWaterfall = bindReadout(ref.wfCanvas,
          (x, y) => readingAt(ref.wfCanvas, x, y));
      bindMouse(ref.specCanvas);
      bindMouse(ref.wfCanvas);
      bindSignalMenu(ref.wfCanvas);
      window.addEventListener('mousemove', onDragMove);
      window.addEventListener('mouseup', onDragEnd);
      window.addEventListener('keydown', onKey);
    },
    // --- the view feeds it data ---
    // Two traces (the Scope's average + peak) or one (a baseband or swept
    // spectrum, peak omitted). onRedraw runs after, so a view's own marks or
    // landmarks are drawn over the fresh trace.
    renderSpectrum(average, peak) {
      lastAverage = average; lastPeak = peak || null; drawSpectrum(); onRedraw();
      rereadSpectrum();
    },
    // A spectrum whose span is the data itself (a swept range, a baseband
    // multiplex) rather than the receiver's tuning -- set the data edges
    // directly and let the view window follow, with no retune behind a pan.
    onDataSpan(lowerHz, upperHz) {
      if (!(upperHz > lowerHz)) return false;
      const changed = syncTuning((lowerHz + upperHz) / 2, upperHz - lowerHz);
      // A window on another range has nothing to say about this one.
      if (changed) { fwReset(fw); redrawAll(); }
      return changed;
    },
    renderRow(row, at) {
      const c = ref.wfCanvas, x = ref.wfCtx;
      const plot = chartArea(c.width, c.height);
      const had = wf.rows.length;
      const kept = waterfallPush(wf, row, at, fw.dataLowerHz, fw.dataUpperHz);

      // The history was dropped, so what is on the canvas goes too.
      if (wf.rows.length <= had && wf.rows.length === 1) redrawWaterfall();
      else waterfallDrawNewestWindow(x, c, plot, kept, fw.viewLowerHz,
                                     fw.viewUpperHz, wfFloor, wfTop);
      // The axes are not redrawn per row: the scroll touches only the plot
      // rect, so the gutter (time) and strip (frequency) the last redraw drew
      // stay put. They are refreshed by redrawWaterfall on a resize or a
      // window change, which is the only time they move.
      onRedraw();
      rereadWaterfall();
    },
    onTuning(centerHz, rateHz) {
      // A state with no rate yet is not a retune; ignoring it keeps a
      // transient 0 from clearing the waterfall between subscriptions.
      if (!(rateHz > 0)) return false;
      const changed = syncTuning(centerHz, rateHz);
      lastCentreHz = centerHz;
      if (changed) redrawAll();
      return changed;
    },
    resize() { redrawAll(); },
    redraw() { redrawAll(); },
    // The same gestures as the keys, for a view's on-screen buttons.
    scaleUp() { scale(true); },
    scaleDown() { scale(false); },
    resetZoom() { reset(); },
    // Show this much of the span, as far as the data reaches.
    zoomTo(lowerHz, upperHz) {
      if (!fwShow(fw, lowerHz, upperHz, minSpan)) return false;
      redrawAll();
      return true;
    },

    // --- what a view's markers need: where a frequency lands, as a percent of
    // the waterfall canvas's width (gutter included), or null when it is off
    // the current window; and the plot's share of the canvas height, so an
    // age-positioned mark stays above the frequency strip.
    markerPercent(hz) {
      const c = ref.wfCanvas;
      if (!c) return null;
      const plot = chartArea(c.width, c.height);
      const span = fw.viewUpperHz - fw.viewLowerHz;
      if (span <= 0 || hz < fw.viewLowerHz || hz > fw.viewUpperHz) return null;
      return 100 * (plot.x + plot.width * (hz - fw.viewLowerHz) / span) / c.width;
    },
    // How wide a `widthHz` span is as a percent of the waterfall canvas's
    // width (the same basis markerPercent maps a frequency onto), so a view
    // can draw an extent bracket around a mark. Follows a zoom, since the
    // visible span is fw's, not the receiver's.
    markerExtentPercent(widthHz) {
      const c = ref.wfCanvas;
      if (!c) return 0;
      const plot = chartArea(c.width, c.height);
      const span = fw.viewUpperHz - fw.viewLowerHz;
      if (span <= 0) return 0;
      return 100 * plot.width * widthHz / span / c.width;
    },
    // A receiver_state: the program's colour range and the tuning. The range
    // is the server's, so one colour means one level in every Viewer.
    // It arrives four times a second and is taken only when it *changes*:
    // applying every repeat would undo the reader's own +/- a quarter second
    // after the key.
    onReceiver(state) {
      const floor = state.waterfall_floor_dbfs, top = state.waterfall_top_dbfs;
      if (top > floor && (floor !== givenFloor || top !== givenTop)) {
        givenFloor = wfFloor = floor;
        givenTop = wfTop = top;
        redrawWaterfall();
      }
      return this.onTuning(state.center_hz, state.sample_rate_hz);
    },
    // The line under the waterfall: the view's own text, then the range in
    // use as the window words it, kept true through a + or a -.
    setCaption(el, text) {
      captionEl = el;
      captionText = text;
      drawCaption();
    },
    // Read the waterfall's axis in a service's channels: { name, baseHz,
    // spacingHz, last }, channel n sitting at baseHz + n * spacingHz. Outside
    // them it goes on in megahertz.
    setChannels(grid) {
      if (channels && channels.baseHz === grid.baseHz
          && channels.spacingHz === grid.spacingHz) return;
      channels = grid;
      if (ref.wfCanvas) redrawWaterfall();
    },
    // How far down the waterfall something heard `seconds` ago is, in page
    // pixels, or null when it is off the plot.
    markerTop(seconds) {
      const c = ref.wfCanvas;
      if (!c || c.height <= 0) return null;
      const plot = chartArea(c.width, c.height);
      const down = seconds / (secPerRow() * plot.height);
      if (!(down >= 0 && down <= 1)) return null;
      return down * plot.height * measure(c).height / c.height;
    },
    plotHeightFraction() {
      const c = ref.wfCanvas;
      if (!c) return 1;
      return chartArea(c.width, c.height).height / c.height;
    },
    zoomed() { return fwZoomed(fw); },
    viewLowerHz() { return fw.viewLowerHz; },
    viewUpperHz() { return fw.viewUpperHz; },

    // For a spectrum chart that draws its own marks or landmarks into the
    // canvas (the survey's candidates, FM's pilot/stereo/RDS lines): the plot
    // rect and the dBFS range, so the view maps a frequency and a level to the
    // same pixels the trace used. `specX(hz)` is the pixel x, or null when the
    // frequency is off the current window.
    specPlot() {
      const c = ref.specCanvas;
      return c ? chartArea(c.width, c.height) : null;
    },
    specX(hz) {
      const c = ref.specCanvas;
      if (!c) return null;
      const plot = chartArea(c.width, c.height);
      const span = fw.viewUpperHz - fw.viewLowerHz;
      if (span <= 0 || hz < fw.viewLowerHz || hz > fw.viewUpperHz) return null;
      return plot.x + plot.width * (hz - fw.viewLowerHz) / span;
    },
    specHz(canvasX) {
      const plot = chartArea(ref.specCanvas.width, ref.specCanvas.height);
      return fwHzAt(fw, plot.x, plot.width, canvasX);
    },
    specY(dbfs) {
      const c = ref.specCanvas;
      if (!c) return 0;
      const plot = chartArea(c.width, c.height);
      return dbfsToYRange(dbfs, plot.y, plot.height, specTop, specBottom);
    },
  };
}
