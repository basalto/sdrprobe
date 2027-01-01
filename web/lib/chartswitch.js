// A decode view's switch between its waterfall and its charts: what is drawn,
// what the server is asked for, and when a chart is blanked. Each view gives
// its own lists and what is its own to show.
//
// `els()` gives { button, signal, grid }: the button, what stands where the
// charts will, and the charts. `signal` and `charts` are the streams of each;
// the view's state is in both. `changed(on)` lays the view out again, and
// `clear()` draws every chart with nothing in it.
function createChartSwitch(opts) {
  // Changed in place: the shell holds this array and subscribes to it.
  const streams = opts.signal.slice();
  let on = false, subject = null;

  function subscribe() {
    streams.length = 0;
    streams.push(...(on ? opts.charts : opts.signal),
                 ...(opts.also ? opts.also() : []));
    if (typeof subscribeToActiveView === 'function') subscribeToActiveView();
  }

  return {
    streams,
    subscribe,
    get on() { return on; },
    flip() {
      const e = opts.els();
      on = !on;
      // An inline `display` beats the `hidden` attribute, so both are set: a
      // wrapper with only the second kept its room, 136 px of it.
      e.signal.hidden = on;
      e.signal.style.display = on ? 'none' : 'flex';
      e.grid.hidden = !on;
      e.grid.style.display = on ? 'grid' : 'none';
      e.button.textContent = on ? opts.back || 'Show waterfall'
        : opts.open || 'Show charts';
      // Before the canvases are measured: what the view shows beside them
      // takes their room.
      opts.changed(on);
      if (on) opts.clear();
      subscribe();
    },
    // What the charts are of: a channel, a cell, a tuning. Nothing is sent
    // while nothing is measured, so the last one's would stay under the next
    // one's name. A view whose charts are of the last frame heard, ADS-B and
    // SRD, has nothing to say here: that frame is the last until another is.
    of(what) {
      if (what === subject) return;
      subject = what;
      opts.clear();
    },
  };
}
