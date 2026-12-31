// The Scope's magnitude and scatter charts: the same axes and colours as
// sdrgui_magnitude() and sdrgui_scatter(), drawn from plain arrays.
const SCOPE_TRACE = '#48ddbd';

function drawMagnitudeChart(canvas, m, upper) {
  const x = canvas.getContext('2d');
  const plot = chartArea(canvas.width, canvas.height);

  x.fillStyle = '#0a0f16';
  x.fillRect(0, 0, canvas.width, canvas.height);
  drawValueAxis(x, plot, 0, upper);
  if (!m) return;
  // A trace past the top runs along it, a pixel in, so it can be seen.
  const yAt = (v) => plot.y + 1
    + (plot.height - 1) * (1 - Math.min(1, v / upper));
  const n = m.peaks.length;
  x.strokeStyle = SCOPE_TRACE;
  x.beginPath();
  for (let k = 0; k < n; k++) {
    const px = plot.x + (n > 1 ? plot.width * k / (n - 1) : 0);
    if (k === 0) x.moveTo(px, yAt(m.peaks[k]));
    else x.lineTo(px, yAt(m.peaks[k]));
  }
  x.stroke();
  const y = canvas.height - 4;
  x.fillStyle = AXIS_COLOR;
  x.fillText('0 ms', plot.x, y);
  x.textAlign = 'right';
  x.fillText(m.durationMs.toFixed(3) + ' ms', plot.x + plot.width, y);
  x.textAlign = 'left';
}

// One series against a fixed scale, so two bursts or two cells can be compared
// by eye: a chart that rescales itself draws noise as tall as a signal.
// `opts` is { lower, upper, color, bars, name(i), unit, digits, highlight,
// highlightColor }; `name` says what the i-th value is, for the readout, and
// `highlight` is the one bar drawn in the other colour.
function drawSeriesChart(canvas, data, opts) {
  const x = canvas.getContext('2d');
  const plot = { x: CHART_GUTTER, y: 0,
                 width: Math.max(1, canvas.width - CHART_GUTTER),
                 height: canvas.height };
  const n = data ? data.length : 0;
  const yAt = (v) => plot.y + 1 + (plot.height - 2)
    * (opts.upper - Math.max(opts.lower, Math.min(opts.upper, v)))
    / (opts.upper - opts.lower);

  if (!canvas.series) {
    canvas.reread = bindReadout(canvas, (px) => {
      const s = canvas.series, count = s.data ? s.data.length : 0;
      const w = canvas.width - CHART_GUTTER;
      const i = Math.floor((px - CHART_GUTTER) / w * count);
      if (i < 0 || i >= count) return null;
      return s.opts.name(i, count) + '   ' + s.data[i].toFixed(s.opts.digits ?? 2)
        + (s.opts.unit || '');
    });
  }
  canvas.series = { data, opts };
  x.fillStyle = '#0a0f16';
  x.fillRect(0, 0, canvas.width, canvas.height);
  drawValueAxis(x, plot, opts.lower, opts.upper);
  if (n > 0) {
    if (opts.bars) {
      const bw = plot.width / n, base = yAt(opts.lower);
      const gap = bw > 6 ? 2 : 0.25;
      for (let k = 0; k < n; k++) {
        const top = yAt(data[k]);
        x.fillStyle = k === opts.highlight ? opts.highlightColor : opts.color;
        x.fillRect(plot.x + k * bw + gap, top, Math.max(1, bw - 2 * gap),
                   base - top);
      }
    } else {
      x.strokeStyle = opts.color;
      x.beginPath();
      for (let px = 0; px < plot.width; px++) {
        const y = yAt(data[Math.floor(px * n / plot.width)]);
        if (px === 0) x.moveTo(plot.x, y); else x.lineTo(plot.x + px, y);
      }
      x.stroke();
    }
  }
  canvas.reread();
}

// A round number at or above `v`, for a chart whose top follows its data: it
// does not move with every new peak.
function niceCeiling(v) {
  if (!(v > 0)) return 1;
  const mag = Math.pow(10, Math.floor(Math.log10(v)));
  for (const s of [1, 2, 5]) if (v <= s * mag) return s * mag;
  return 10 * mag;
}

// Points about a cross through the middle. `opts` is { xMax, yMax, color,
// round, name(x, y) }: the values at the edges, whether both ways take the
// same scale so that a circle is round, and what a place is called.
function drawPointsChart(canvas, xs, ys, opts) {
  const x = canvas.getContext('2d');
  const scales = () => {
    const w = canvas.width / 2, h = canvas.height / 2, o = canvas.points;
    return o.round
      ? [0.92 * Math.min(w, h) / o.xMax, 0.92 * Math.min(w, h) / o.yMax]
      : [w / o.xMax, h / o.yMax];
  };

  if (!canvas.points) {
    bindReadout(canvas, (px, py) => {
      const [sx, sy] = scales(), o = canvas.points;
      const vx = (px - canvas.width / 2) / sx;
      const vy = (canvas.height / 2 - py) / sy;
      // Past the scale there is nothing drawn to read.
      return Math.abs(vx) > o.xMax * 1.09 || Math.abs(vy) > o.yMax * 1.09
        ? null : o.name(vx, vy);
    });
  }
  canvas.points = opts;
  const [sx, sy] = scales();
  const cx = canvas.width / 2, cy = canvas.height / 2;
  x.fillStyle = '#0a0f16';
  x.fillRect(0, 0, canvas.width, canvas.height);
  x.strokeStyle = '#1b2531';
  x.beginPath();
  x.moveTo(cx + 0.5, 0); x.lineTo(cx + 0.5, canvas.height);
  x.moveTo(0, cy + 0.5); x.lineTo(canvas.width, cy + 0.5);
  x.stroke();
  x.fillStyle = opts.color;
  for (let k = 0; k < xs.length; k++)
    x.fillRect(cx + xs[k] * sx - 1, cy - ys[k] * sy - 1, 2, 2);
}

// Labelled values up the left gutter, with a line across at each.
function drawValueAxis(x, plot, lower, upper) {
  // Five, or as many as a short chart has room for.
  const step = niceStep(upper - lower, Math.max(1, Math.min(5,
    plot.height / 25)));
  const digits = Math.max(0, -Math.floor(Math.log10(step)));

  x.font = '12px monospace';
  x.strokeStyle = GRID_MAJOR;
  x.fillStyle = AXIS_COLOR;
  x.textAlign = 'right';
  x.beginPath();
  for (const v of axisTicks(lower, upper, step)) {
    const y = plot.y + plot.height * (upper - v) / (upper - lower);
    x.moveTo(plot.x, Math.round(y) + 0.5);
    x.lineTo(plot.x + plot.width, Math.round(y) + 0.5);
    x.fillText(v.toFixed(digits), plot.x - 6,
               Math.max(plot.y + 10, Math.min(plot.y + plot.height, y + 4)));
  }
  x.stroke();
  x.textAlign = 'left';
}

// How long a block of scatter points stays: SCATTER_HISTORY_SECONDS.
const SCATTER_SECONDS = 1;
// The window's colour runs with a point's distance from the centre; this many
// steps of it, so a colour is not built per point.
const SCATTER_SHADES = 8;
const SCATTER_COLORS = Array.from({ length: SCATTER_SHADES }, (_, k) => {
  const e = k / (SCATTER_SHADES - 1);
  return 'rgb(255,' + Math.round(145 + 100 * e) + ','
    + Math.round(35 + 45 * e) + ')';
});

// Which points of a block take which shade. Kept on the block: it is drawn
// again with every block that follows, and only the scale changes the answer.
function scatterShades(b, limit) {
  if (b.shadedFor === limit) return b.shades;
  b.shades = Array.from({ length: SCATTER_SHADES }, () => []);
  for (let k = 0; k < b.i.length; k++) {
    const r = Math.sqrt(b.i[k] * b.i[k] + b.q[k] * b.q[k]) / limit;
    b.shades[Math.round(Math.sqrt(Math.min(1, r)) * (SCATTER_SHADES - 1))]
      .push(k);
  }
  b.shadedFor = limit;
  return b.shades;
}

// `blocks` is oldest first, each {i, q, at} with `at` in seconds.
function drawScatterChart(canvas, blocks, limit, now) {
  const x = canvas.getContext('2d');
  const plot = chartArea(canvas.width, canvas.height);
  const cx = plot.x + plot.width / 2, cy = plot.y + plot.height / 2;
  const sx = plot.width / 2 / limit, sy = plot.height / 2 / limit;

  x.fillStyle = '#060a11';
  x.fillRect(0, 0, canvas.width, canvas.height);
  drawValueAxis(x, plot, -limit, limit);
  const step = niceStep(2 * limit, 5);
  const digits = Math.max(0, -Math.floor(Math.log10(step)));
  x.beginPath();
  x.textAlign = 'center';
  for (const v of axisTicks(-limit, limit, step)) {
    const px = Math.round(cx + v * sx) + 0.5;
    x.moveTo(px, plot.y);
    x.lineTo(px, plot.y + plot.height);
    x.fillText(v.toFixed(digits),
               Math.max(plot.x + 16, Math.min(plot.x + plot.width - 16, px)),
               canvas.height - 4);
  }
  x.stroke();
  x.textAlign = 'left';

  x.save();
  x.beginPath();
  x.rect(plot.x, plot.y, plot.width, plot.height);
  x.clip();
  for (const b of blocks) {
    const fade = 0.3 + 0.7 * Math.max(0, 1 - (now - b.at) / SCATTER_SECONDS);
    const shades = scatterShades(b, limit);
    for (let shade = 0; shade < SCATTER_SHADES; shade++) {
      x.fillStyle = SCATTER_COLORS[shade];
      x.globalAlpha =
        fade * (135 + 120 * shade / (SCATTER_SHADES - 1)) / 255;
      for (const k of shades[shade])
        x.fillRect(cx + b.i[k] * sx - 1, cy - b.q[k] * sy - 1, 2, 2);
    }
  }
  x.restore();
}
