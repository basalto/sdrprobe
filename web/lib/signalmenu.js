// Right-click on a waterfall: save the two seconds around that row, or have
// them analysed. The server takes the samples when the menu opens, so what is
// saved is what was clicked however long the choice takes, and through a
// retune. The file stays on the machine with the receiver.
//
// The pick is the server's and every page is told of it, so a page shows only
// the one it asked for, and drops it when another replaces it.
const signalPick = { hz: null, held: false };

function signalHide() {
  signalPick.hz = null;
  signalPick.held = false;
  document.getElementById('signal-menu').hidden = true;
  document.getElementById('signal-report').hidden = true;
}

function signalClose() {
  if (signalPick.hz === null) return;
  signalHide();
  sendCommand('signal close');
}

function openSignalMenu(x, y, hz, at) {
  const menu = document.getElementById('signal-menu');

  signalHide();
  signalPick.hz = Math.round(hz);
  menu.innerHTML = '<div>Signal ' + (hz / 1e6).toFixed(3) + ' MHz</div>'
    + '<button id="signal-save">Save Signal (2.0 s)</button>'
    + '<button id="signal-run">Run Signal Report</button>';
  menu.hidden = false;
  const box = menu.getBoundingClientRect();
  menu.style.left = Math.min(x, window.innerWidth - box.width - 10) + 'px';
  menu.style.top = Math.min(y, window.innerHeight - box.height - 10) + 'px';
  document.getElementById('signal-save').onclick = () => {
    signalHide();
    sendCommand('signal save');
  };
  document.getElementById('signal-run').onclick = () => {
    menu.hidden = true;
    sendCommand('signal report');
  };
  sendCommand('signal open ' + signalPick.hz + ' ' + at);
}

// The answer to a command. A pick or a report refused leaves nothing to show.
function signalAnswered(result) {
  if (!result.ok && /^signal (open|report)/.test(result.command || ''))
    signalHide();
}

// `receiver_state`'s `signal`: what the server holds, or null.
function renderSignal(signal) {
  if (signalPick.hz === null) return;
  if (!signal || signal.hz !== signalPick.hz) {
    if (signalPick.held) signalHide();
    return;
  }
  signalPick.held = true;
  const report = document.getElementById('signal-report');
  if (!signal.report || !report.hidden) return;
  report.innerHTML = '<div id="signal-box"><h2>Signal Analysis Report</h2>'
    + '<table>' + signal.report.map((l) => '<tr class="' + l.tone + '">'
      + (l.label ? '<td>' + escapeHtml(l.label) + '</td><td>'
                 : '<td colspan="2">') + escapeHtml(l.text) + '</td></tr>')
      .join('') + '</table>'
    + '<button id="signal-keep">Save Capture</button>'
    + '<button id="signal-done">Close</button></div>';
  document.getElementById('signal-keep').onclick =
    () => sendCommand('signal save');
  document.getElementById('signal-done').onclick = signalClose;
  report.hidden = false;
}

window.addEventListener('mousedown', (ev) => {
  if (signalPick.hz !== null &&
      !ev.target.closest('#signal-menu, #signal-box')) signalClose();
});
window.addEventListener('keydown', (ev) => {
  if (ev.key === 'Escape') signalClose();
});
