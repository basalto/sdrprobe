// The logs: rows that arrive newest first, one of them picked, and a mark for
// each on the waterfall. `createLog()` is what a view uses.
//
// A log may be longer than the server sends. It repeats its newest few rows on every
// message, so that a lost message loses nothing; the page keeps the ones that
// have dropped off the end.
//
// `logMerge()` is the part that is only data: two arrays, newest first, and how
// to tell two rows are one.

// What `sent` adds to `kept`, as a new array, or `kept` itself when that is
// nothing. Rows already kept stay the objects they were, so a selection can
// hold on to one, and take whatever the server says of them now: TETRA counts
// bursts in a row it has already sent. `time(row)` is when a row was heard.
//
// The rows are lined up rather than looked for one by one, because a frame can
// be heard twice and both are rows. Where they do not line up at all, more
// arrived than were sent and the gap is lost -- unless the newest is older than
// what is kept, which is a server that has started again.
function logMerge(kept, sent, same, limit, time) {
  const when = time || ((row) => row.time);
  let fresh = 0;

  if (sent.length === 0) return kept.length ? [] : kept;
  for (; fresh < sent.length; fresh++) {
    const n = Math.min(sent.length - fresh, kept.length);
    let i = 0;
    while (i < n && same(sent[fresh + i], kept[i])) i++;
    if (n > 0 && i === n) {
      while (i-- > 0) Object.assign(kept[i], sent[fresh + i]);
      break;
    }
  }
  if (fresh === 0) return kept;
  if (fresh === sent.length && kept.length && when(sent[0]) < when(kept[0]))
    return sent.slice(0, limit);
  return sent.slice(0, fresh).concat(kept).slice(0, limit);
}

// One log with a cursor. The row a reader picks stays theirs while others
// arrive on top of it, which is why it is held by the row and not by its place.
//
// `o` is what differs between views:
//   rows(), markers()   the <tbody>, and the layer over the waterfall if any
//   chart, hidden()     where a frequency and an age land, and whether the
//                       waterfall is away
//   same(a, b), time(row)   when two rows are one, and when one was heard
//   limit               how many to keep; as many as were sent without it
//   cells(row)          its cells, for renderRows()
//   mark(row)           { hz, color, title } of its mark
//   picked(row)         told when a row is clicked and picked, and not when its
//                       mark is, or when one is let go
function createLog(o) {
  let list = [], selected = null;
  // The session's clock at the last message, which is the one the rows are
  // stamped with, carried on between messages so that the marks move smoothly.
  let clock = 0, clockAt = 0;

  function drawMarks() {
    const layer = o.markers && o.markers();
    if (!layer) return;
    if (o.hidden()) { setMarkup(layer, ''); return; }
    setMarkup(layer, list.map((row, i) => {
      const m = o.mark(row);
      return '<div data-i="' + i + '" title="' + escapeHtml(m.title)
        + '" style="position:absolute;left:0;transform:translate(-50%,-50%);'
        + 'width:9px;height:9px;border:1px solid ' + m.color
        + ';border-radius:2px;background:'
        + (row === selected ? m.color : 'rgba(10,15,22,0.55)')
        + ';cursor:pointer;pointer-events:auto"></div>';
    }).join(''));
    position();
  }

  // Each mark across to its frequency and down to its age. Every waterfall row
  // calls this, so it moves the marks and never rebuilds them.
  function position() {
    const layer = o.markers && o.markers();
    if (!layer || o.hidden()) return;
    const now = clock + (performance.now() - clockAt) / 1000;
    for (const dot of layer.children) {
      const row = list[+dot.dataset.i];
      const left = row ? o.chart.markerPercent(o.mark(row).hz) : null;
      const top = row ? o.chart.markerTop(now - o.time(row)) : null;
      const seen = left !== null && top !== null;
      dot.style.display = seen ? '' : 'none';
      if (!seen) continue;
      dot.style.left = left + '%';
      dot.style.top = top.toFixed(1) + 'px';
    }
  }

  function draw() {
    renderRows(o.rows(), list.map(o.cells), (i) => 'cursor:pointer'
      + (list[i] === selected ? PICKED_ROW : ''));
    drawMarks();
  }

  function pick(row, onMark) {
    if (!row) return;
    selected = row === selected ? null : row;
    draw();
    if (selected && !onMark && o.picked) o.picked(selected);
  }

  // A click is of the row it was pressed on, wherever the rows have gone by the
  // time it is let go: TETRA's newest changes with every message.
  function bindClicks(el, indexOf, onMark) {
    let pressed = -1, row = null;
    el.onmousedown = (ev) => {
      pressed = indexOf(ev.target);
      row = list[pressed] || null;
    };
    el.onclick = (ev) => {
      const at = indexOf(ev.target);
      const was = row;
      row = null;
      if (!was) pick(list[at], onMark);
      else if ((at < 0 || at === pressed) && list.includes(was))
        pick(was, onMark);
    };
  }

  return {
    update(sent, now) {
      if (now !== undefined) { clock = now; clockAt = performance.now(); }
      list = logMerge(list, sent, o.same, o.limit || sent.length, o.time);
      if (!list.includes(selected)) selected = null;
      draw();
    },
    // Once, when the view's markup is in the page.
    mounted() {
      bindClicks(o.rows(), (el) => {
        const tr = el.closest('tr');
        return tr ? Array.prototype.indexOf.call(o.rows().children, tr) : -1;
      }, false);
      if (o.markers) bindClicks(o.markers(), (el) => {
        const dot = el.closest('[data-i]');
        return dot ? +dot.dataset.i : -1;
      }, true);
    },
    drawMarks,
    position,
    selected: () => selected,
    length: () => list.length,
  };
}
