// The Record button of the GSM, LTE, ADS-B and SRD views. The file is written
// on the machine with the receiver; the page only asks and is told where.
// `command()` gives the line to send. What the recording is doing is the
// shell's to say, under the tab bar.
const RECORD_LABEL = 'Record 2 s';
function createRecordButton(button, command, label) {
  button.addEventListener('click', () => sendCommand(command()));
  return {
    show(state) {
      const active = !!(state.recording && state.recording.active);
      button.textContent = active ? 'Recording...' : (label || RECORD_LABEL);
      button.disabled = active;
    },
  };
}

function recordButtonMarkup(id, label) {
  return '<button id="' + id + '-record" style="' + TOOL_BUTTON
    + 'margin-left:16px">' + (label || RECORD_LABEL) + '</button>';
}

// One line on the recording under way, or the last one: '' before the first.
function recordingText(r) {
  if (!r || !r.path) return '';
  const length = r.seconds.toFixed(1) + ' s';
  if (r.active) return 'recording ' + r.path + '   ' + length;
  return (r.error ? 'recording ' + r.path + ' ' + r.error
                  : 'saved ' + r.path) + '   ' + length;
}
