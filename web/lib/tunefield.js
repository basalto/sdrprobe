// A centre-frequency field, spelled the way the window's are: "948.4" or
// "948.4M", both 948.4 MHz. The Scope, FM and SRD each have one.
//
// Null when it is not a frequency. The server takes whole hertz and refuses
// anything else, so the caller sends what was typed and lets it say so.
function parseMHz(text) {
  const t = text.trim();
  if (!/^\d*\.?\d+[Mm]?$|^\d+\.[Mm]?$/.test(t)) return null;
  const hz = Math.round(parseFloat(t) * 1e6);
  return hz > 0 ? hz : null;
}

// `onTune(text)` is handed whole hertz, or what was typed when it is not a
// frequency. `show(hz)` keeps the field in step with the receiver without
// taking a half-typed entry away.
function createTuneField(opts) {
  let shownHz = null;
  function commit() {
    const hz = parseMHz(opts.input.value);
    opts.input.blur();
    opts.onTune(hz === null ? opts.input.value.trim() : String(hz));
  }
  opts.input.addEventListener('keydown', (ev) => {
    if (ev.key === 'Enter') commit();
  });
  opts.button.addEventListener('click', commit);
  return {
    show(hz) {
      if (hz !== shownHz && document.activeElement !== opts.input)
        opts.input.value = (hz / 1e6).toFixed(4);
      shownHz = hz;
    },
  };
}

// The field and its button, as `<id>-freq` and `<id>-tune` inside
// `<id>-tuning`, which a view hides on a capture: a capture holds one tuning.
// `before` and `after` are for the buttons that sit either side of it.
const TOOL_BUTTON = 'background:#16202c;color:#8291a0;border:1px solid '
  + '#232f3b;font:14px monospace;padding:6px 16px;cursor:pointer;';

// One button for each band there is to scan, the picked one lit.
function bandButtons(bands, picked) {
  return bands.map((b) => '<button data-band="' + b + '" aria-pressed="'
    + (b === picked) + '" style="' + TOOL_BUTTON + 'margin-right:8px'
    + (b === picked ? ';color:#63e4aa;border-color:#63e4aa' : '')
    + '">Band ' + b + '</button>').join('');
}

function tuneFieldMarkup(id, before, after) {
  return '<span id="' + id + '-tuning" style="margin-left:16px;display:none">'
    + (before || '')
    + '<input id="' + id + '-freq" size="9" aria-label="centre frequency, MHz" '
    + 'style="background:#0f1822;color:#c7d3dc;border:1px solid #232f3b;'
    + 'font:14px monospace;padding:6px 8px"> <span class="label">MHz</span> '
    + (after || '')
    + '<button id="' + id + '-tune" style="' + TOOL_BUTTON + 'margin-left:6px">'
    + 'Tune</button></span>';
}

// A button that is on or off, as the window's option buttons are.
function setSwitch(button, on) {
  button.setAttribute('aria-pressed', on);
  button.style.color = on ? '#63e4aa' : '#8291a0';
}
