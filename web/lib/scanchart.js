// The GSM 900 channel power scan: one bar per ARFCN, green where the FCCH tone
// detector is confident enough to call it a broadcast carrier. The GSM view
// inspects a channel from it and Calibration picks a reference from it.
//
// ARFCN 1..124 on a 200 kHz raster. The *mapping* is the server's
// (gsm_view_model.h); these are only the axis the chart draws over.
const SCAN_FIRST_ARFCN = 1;
const SCAN_LAST_ARFCN = 124;
const SCAN_BCCH_CONFIDENT = 0.5;
const SCAN_SENTINEL = -300.0;   /* a channel no step has visited */

// Returns the range drawn, or null when there is nothing measured to draw.
function drawChannelScan(canvas, ctx, s) {
  const w = canvas.width, h = canvas.height;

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

  const span = SCAN_LAST_ARFCN - SCAN_FIRST_ARFCN + 1;
  for (let a = SCAN_FIRST_ARFCN; a <= SCAN_LAST_ARFCN; a++) {
    const p = s.power[a];
    if (p <= SCAN_SENTINEL) continue;
    const x = Math.round(w * (a - SCAN_FIRST_ARFCN) / span);
    const bw = Math.max(1, Math.round(w / span) - 1);
    const y = Math.round(h * (1 - (p - lo) / (hi - lo)));
    ctx.fillStyle = s.bcch_confidence[a] >= SCAN_BCCH_CONFIDENT
      ? '#63e4aa' : '#e08a4a';
    ctx.fillRect(x, y, bw, h - y);
  }
  // And the channel being inspected, marked the way the window marks it.
  if (s.arfcn > 0) {
    const x = Math.round(w * (s.arfcn - SCAN_FIRST_ARFCN) / span);
    ctx.fillStyle = '#ffca69';
    ctx.fillRect(x, 0, 2, h);
  }
  return { lo, hi };
}

// The ARFCN under a click, or 0 where the scan measured nothing.
function channelScanAt(canvas, ev, s) {
  if (!s || !s.have_scan) return 0;
  const span = SCAN_LAST_ARFCN - SCAN_FIRST_ARFCN + 1;
  const frac = ev.offsetX / (canvas.clientWidth || canvas.width);
  const a = Math.min(SCAN_LAST_ARFCN, Math.max(SCAN_FIRST_ARFCN,
    SCAN_FIRST_ARFCN + Math.floor(frac * span)));
  return s.power[a] > SCAN_SENTINEL ? a : 0;
}
