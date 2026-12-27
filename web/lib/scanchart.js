// The GSM 900 channel power scan: one bar per ARFCN, green where the FCCH tone
// detector is confident enough to call it a broadcast carrier. The GSM view
// inspects a channel from it and Calibration picks a reference from it.
//
// ARFCN 1..124 on a 200 kHz raster. The *mapping* is the server's
// (gsm_view_model.h); these are only the axis the chart draws over.
const SCAN_FIRST_ARFCN = 1;
const SCAN_LAST_ARFCN = 124;
const SCAN_SENTINEL = -300.0;   /* a channel no step has visited */

// Returns the range drawn, or null when there is nothing measured to draw.
function drawChannelScan(canvas, ctx, s) {
  const w = canvas.width, h = canvas.height;
  const plot = chartArea(w, h);

  ctx.fillStyle = '#0a0f16';
  ctx.fillRect(0, 0, w, h);
  if (!s || !s.have_scan) {
    ctx.fillStyle = '#7e97a6';
    ctx.font = '14px monospace';
    ctx.fillText(s && s.scanning ? 'scanning...'
      : 'a band scan needs a live receiver', 12, Math.round(h / 2));
    return null;
  }

  // The floor is the weakest channel actually visited, not the sentinel:
  // scaling to -300 dBFS would squash every real bar into one pixel.
  let lo = Infinity, hi = -Infinity;
  for (let a = SCAN_FIRST_ARFCN; a <= SCAN_LAST_ARFCN; a++) {
    const p = s.power[a];
    if (p <= SCAN_SENTINEL) continue;
    if (p < lo) lo = p;
    if (p > hi) hi = p;
  }
  if (!isFinite(lo)) return null;
  if (hi - lo < 1) hi = lo + 1;

  drawValueAxis(ctx, plot, lo, hi);
  const span = SCAN_LAST_ARFCN - SCAN_FIRST_ARFCN + 1;
  const xOf = (a) => plot.x + plot.width * (a - SCAN_FIRST_ARFCN) / span;
  const bw = Math.max(1, Math.round(plot.width / span) - 1);
  for (let a = SCAN_FIRST_ARFCN; a <= SCAN_LAST_ARFCN; a++) {
    const p = s.power[a];
    if (p <= SCAN_SENTINEL) continue;
    const y = Math.round(plot.height * (1 - (p - lo) / (hi - lo)));
    ctx.fillStyle = s.bcch_confidence[a] >= s.bcch_min_confidence
      ? '#63e4aa' : '#e08a4a';
    ctx.fillRect(Math.round(xOf(a)), y, bw, plot.height - y);
  }
  ctx.fillStyle = AXIS_COLOR;
  ctx.textAlign = 'center';
  for (let a = 10; a <= SCAN_LAST_ARFCN; a += 10)
    ctx.fillText(a, xOf(a) + bw / 2, h - 4);
  ctx.textAlign = 'right';
  ctx.fillText('ARFCN', plot.x - 6, h - 4);
  ctx.textAlign = 'left';
  // And the channel being inspected, marked the way the window marks it.
  if (s.arfcn > 0) {
    ctx.fillStyle = '#ffca69';
    ctx.fillRect(Math.round(xOf(s.arfcn)), 0, 2, plot.height);
  }
  return { lo, hi };
}

// The ARFCN at a canvas x, or 0 where the scan measured nothing.
function channelScanAtX(canvas, x, s) {
  if (!s || !s.have_scan) return 0;
  const plot = chartArea(canvas.width, canvas.height);
  const span = SCAN_LAST_ARFCN - SCAN_FIRST_ARFCN + 1;
  const a = SCAN_FIRST_ARFCN + Math.floor((x - plot.x) / plot.width * span);
  if (a < SCAN_FIRST_ARFCN || a > SCAN_LAST_ARFCN) return 0;
  return s.power[a] > SCAN_SENTINEL ? a : 0;
}

// The same under a click.
function channelScanAt(canvas, ev, s) {
  return channelScanAtX(canvas,
    ev.offsetX * canvas.width / (canvas.clientWidth || canvas.width), s);
}

function channelScanText(canvas, x, s) {
  const a = channelScanAtX(canvas, x, s);
  return a ? 'ARFCN ' + a + '   ' + s.power[a].toFixed(1)
    + ' dBFS\nbroadcast tone ' + s.bcch_confidence[a].toFixed(2)
    + (s.bcch_confidence[a] >= s.bcch_min_confidence ? ', a cell'
                                                     : ', not a cell') : null;
}
