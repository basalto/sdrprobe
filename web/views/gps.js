// The GPS tab: what the receiver's GPS says, and three charts of this run. It
// changes nothing. Its one control asks for the receiver's position, which is
// a stream of its own that this page is sent only while it is shown.
const GpsView = (function () {
  const LABEL = '#a6bcc9', VALUE = '#ebf2f6', MUTED = '#7e97a6';
  const TONE = { good: '#63e4aa', bad: '#fabe4a', none: MUTED, plain: VALUE };
  const CRYSTAL = '#48ddbd', CORRECTION = '#ffb53b';
  const SATELLITES = '#48ddbd', HDOP = '#c79bff', CLOCK = '#48ddbd';
  const streams = ['gps_state'];
  let els = null, shown = null;

  function elements() {
    if (!els) {
      const q = (id) => document.getElementById(id);
      els = { rows: q('gps-rows'), advice: q('gps-advice'),
              button: q('gps-position-show'), where: q('gps-where'),
              crystal: q('gps-crystal'), sky: q('gps-sky'),
              clock: q('gps-clock') };
    }
    return els;
  }

  const showing = () => streams.length > 1;

  function showPosition(on) {
    const e = elements();
    streams.length = 1;
    if (on) streams.push('gps_position');
    e.button.textContent = on ? 'Hide position' : 'Show position';
    e.where.textContent = on ? 'asking...' : '';
  }

  function renderPosition(p) {
    // One that was on its way when it was hidden.
    if (!showing()) return;
    const side = (v, plus, minus) => Math.abs(v).toFixed(6) + '° '
      + (v < 0 ? minus : plus);
    elements().where.textContent = p.known
      ? side(p.latitude, 'N', 'S') + '\n' + side(p.longitude, 'E', 'W')
        + (p.altitude_m === null ? ''
          : '\n' + p.altitude_m + ' m above sea level')
      : p.note;
  }

  const row = labelRow(LABEL, VALUE);
  const line = (low, high, color, name) => ({ low, high, color, name });

  function draw() {
    const e = elements(), s = shown;
    if (!s) return;
    const gone = s.fix.map((f) => f ? 0 : 1);
    const none = { lower: -1, upper: 1 };
    const chart = (canvas, series, range, unit, digits) =>
      drawHistoryChart(canvas, s.age, series, gone,
        Object.assign({ unit, digits, shadeName: 'no fix' }, range || none));

    const crystal = [
      line(s.correction, s.correction, CORRECTION, 'correction'),
      line(s.crystal_low, s.crystal_high, CRYSTAL, 'crystal')];
    chart(e.crystal, crystal, historyRange(crystal, 0.2), ' ppm', 2);

    // One scale for both: they are counts of much the same size.
    const sky = [line(s.hdop, s.hdop, HDOP, 'HDOP'),
                 line(s.satellites, s.satellites, SATELLITES, 'satellites')];
    const top = Math.max(5, ...s.satellites,
                         ...s.hdop.map((v) => Math.min(20, v || 0)));
    chart(e.sky, sky, { lower: 0, upper: top * 1.1 }, '', 1);

    const clock = [line(s.clock_low, s.clock_high, CLOCK, 'ahead of GPS')];
    chart(e.clock, clock, historyRange(clock, 2), ' ms', 2);
  }

  function renderState(s) {
    const e = elements();
    renderRows(e.rows, s.rows.map((r) => row(r.label, r.text, TONE[r.tone])));
    e.advice.textContent = s.advice;
    shown = s;
    draw();
  }

  return {
    id: 'gps',
    label: 'GPS',
    streams,
    mounted() {
      const e = elements();
      e.button.addEventListener('click', () => {
        showPosition(!showing());
        subscribeToActiveView();
      });
    },
    hidden() { showPosition(false); },
    resize() {
      const e = elements();
      for (const c of [e.crystal, e.sky, e.clock]) {
        const box = measure(c);
        fitCanvas(c, box.width, box.height);
      }
      draw();
    },
    markup:
      '<div style="flex:1 1 0;min-height:0;display:flex;gap:12px">'
      + '<div style="flex:0 0 330px;min-width:0;align-self:flex-start;'
      + 'max-height:100%;box-sizing:border-box;overflow:auto;'
      + 'background:#0c141d;border:1px solid #6f8b9a;padding:12px 14px">'
      + '<table><tbody id="gps-rows"></tbody></table>'
      + '<div id="gps-advice" style="font-size:13px;color:#fabe4a;'
      + 'margin:10px 0;min-height:2.6em"></div>'
      + '<button id="gps-position-show" style="background:#1b2836;'
      + 'color:#ebf2f6;border:1px solid #6f8b9a;padding:4px 10px;font:inherit;'
      + 'cursor:pointer">Show position</button>'
      + '<div id="gps-where" style="white-space:pre-line;margin-top:8px;'
      + 'min-height:3.9em;color:' + VALUE + '"></div></div>'
      + '<div style="flex:1 1 0;min-width:0;display:grid;gap:6px;'
      + 'grid-template-rows:repeat(3,minmax(0,1fr));'
      + 'grid-template-columns:minmax(0,1fr)">'
      + chartCell('gps-crystal', 'Crystal error, and in orange the correction '
        + 'in force, ppm')
      + chartCell('gps-sky', 'Satellites in use, and in violet HDOP (lower is '
        + 'better)')
      + chartCell('gps-clock', 'This computer\'s clock ahead of GPS, ms')
      + '</div></div>',
    render(msg) {
      if (msg.kind !== 'state') return;
      if (msg.state.type === 'gps_state') renderState(msg.state);
      else if (msg.state.type === 'gps_position') renderPosition(msg.state);
    },
  };
})();
