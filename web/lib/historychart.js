// Values over the time of a run: now at the right, the oldest at the left, and
// several of these one above the other share the axis.
//
// `age` is seconds ago, oldest first. Each of `series` is { low, high, color,
// name } with one value per age, null for none: a line that stops where there
// was nothing, and a band from low to high where a point is of several
// readings. `shade` is 1 for a time to mark. `opts` is { lower, upper, unit,
// digits, shadeName }.
const HISTORY_SHADE = 'rgba(250,190,74,0.16)';
const HISTORY_STEPS = [10, 30, 60, 300, 600, 1800, 3600, 7200, 10800, 21600];

function historyAgo(seconds) {
  if (seconds < 60) return Math.round(seconds) + ' s';
  if (seconds < 3600) return Number((seconds / 60).toFixed(1)) + ' min';
  return Number((seconds / 3600).toFixed(1)) + ' h';
}

// A range that holds every value, never narrower than `least`.
function historyRange(series, least) {
  let low = Infinity, high = -Infinity;
  for (const s of series)
    for (const values of [s.low, s.high])
      for (const v of values)
        if (v !== null) { low = Math.min(low, v); high = Math.max(high, v); }
  if (low > high) return null;
  const pad = Math.max((high - low) * 0.1, (least - (high - low)) / 2);
  return { lower: low - pad, upper: high + pad };
}

function drawHistoryChart(canvas, age, series, shade, opts) {
  const x = canvas.getContext('2d');
  const plot = chartArea(canvas.width, canvas.height);
  const n = age.length;
  const span = Math.max(60, n ? age[0] : 0);
  const xAt = (a) => plot.x + plot.width * (1 - a / span);
  const yAt = (v) => plot.y + plot.height
    * (opts.upper - Math.max(opts.lower, Math.min(opts.upper, v)))
    / (opts.upper - opts.lower);

  canvas.history = { age, series, shade, opts, span };
  if (!canvas.reread) canvas.reread = bindReadout(canvas, (px) => {
    const h = canvas.history, area = chartArea(canvas.width, canvas.height);
    const a = h.span * (1 - (px - area.x) / area.width);
    if (!h.age.length || a < 0 || a > h.span) return null;
    let at = 0;
    for (let i = 1; i < h.age.length; i++)
      if (Math.abs(h.age[i] - a) < Math.abs(h.age[at] - a)) at = i;
    // Before the run began.
    if (a > h.age[0] + 10) return null;
    const lines = [historyAgo(h.age[at]) + ' ago'];
    for (const s of h.series) {
      if (s.low[at] === null) continue;
      const low = s.low[at].toFixed(h.opts.digits);
      const high = s.high[at].toFixed(h.opts.digits);
      lines.push(s.name + '   ' + (low === high ? low : low + ' to ' + high)
        + h.opts.unit);
    }
    if (h.shade[at]) lines.push(h.opts.shadeName);
    return lines.join('\n');
  });

  x.fillStyle = '#0a0f16';
  x.fillRect(0, 0, canvas.width, canvas.height);
  x.fillStyle = HISTORY_SHADE;
  // Each point's own stretch, which ends where the next begins.
  const edge = (i) => i <= 0 ? xAt(n ? age[0] : 0) : xAt(age[i - 1]);
  for (let i = 0; i < n; i++)
    if (shade[i])
      x.fillRect(edge(i), plot.y, Math.max(1, xAt(age[i]) - edge(i)),
                 plot.height);
  drawValueAxis(x, plot, opts.lower, opts.upper);

  const step = HISTORY_STEPS.find((s) => span / s <= Math.max(2,
    Math.min(8, plot.width / 90))) || 21600;
  x.strokeStyle = GRID_MAJOR;
  x.fillStyle = AXIS_COLOR;
  x.beginPath();
  for (let a = 0; a <= span; a += step) {
    const px = Math.round(xAt(a)) + 0.5;
    x.moveTo(px, plot.y);
    x.lineTo(px, plot.y + plot.height);
    x.textAlign = a === 0 ? 'right' : a > span * 0.97 ? 'left' : 'center';
    x.fillText(a === 0 ? 'now' : '-' + historyAgo(a),
               a === 0 ? plot.x + plot.width : px, canvas.height - 4);
  }
  x.stroke();
  x.textAlign = 'left';

  for (const s of series) {
    let open = false;
    x.strokeStyle = s.color;
    x.fillStyle = s.color;
    x.beginPath();
    for (let i = 0; i < n; i++) {
      if (s.low[i] === null) { open = false; continue; }
      const px = xAt(age[i]), y = yAt((s.low[i] + s.high[i]) / 2);
      if (open) x.lineTo(px, y); else x.moveTo(px, y);
      // One reading alone draws no line, so it gets a dot.
      if (!open && (i + 1 === n || s.low[i + 1] === null))
        x.fillRect(px - 1, y - 1, 3, 3);
      open = true;
    }
    x.stroke();
    x.globalAlpha = 0.35;
    for (let i = 0; i < n; i++)
      if (s.low[i] !== null && s.high[i] !== s.low[i])
        x.fillRect(xAt(age[i]) - 1, yAt(s.high[i]), 2,
                   yAt(s.low[i]) - yAt(s.high[i]));
    x.globalAlpha = 1;
  }
  canvas.reread();
}
