// Everything a view builds out of text: table cells, rows, panels, marks. Text
// goes in and markup comes out, and it is escaped here, because what fills
// these tables comes off the air: a station's radio text is whatever it sends.
// A view that wants markup in a cell asks for it by name (`html`).

// One cell: its text and colour, and in `more` what is rarer: `style` (added to
// the colour), `span` (columns), `cls`, and `html`, markup that goes after the
// text as it is. A cell that is only text need not be one of these.
function cell(text, color, more) {
  return Object.assign({ text, color }, more);
}

function cellMarkup(c) {
  if (c === null || typeof c !== 'object') return '<td>' + escapeHtml(c) + '</td>';
  const style = (c.style || '') + (c.color ? 'color:' + c.color : '');
  return '<td' + (c.span ? ' colspan="' + c.span + '"' : '')
    + (c.cls ? ' class="' + c.cls + '"' : '')
    + (style ? ' style="' + style + '"' : '') + '>'
    + escapeHtml(c.text) + (c.html || '') + '</td>';
}

// Put markup in an element, unless it is what this put there last. True when
// it was put. A click spans two messages at twenty a second, and it is lost if
// the element it began on is replaced before it ends.
function setMarkup(el, markup) {
  if (el.shownMarkup === markup) return false;
  el.shownMarkup = markup;
  el.innerHTML = markup;
  return true;
}

// `rows` into a <tbody>, each an array of cells. `rowStyle(i)` is a row's own
// style, which is how a table lights the picked one. True when they were
// rebuilt: the same rows again are left alone, so a click lands.
const PICKED_ROW = ';background:#1b3a2e';
function renderRows(tbody, rows, rowStyle) {
  return setMarkup(tbody, rows.map((cells, i) =>
    '<tr' + (rowStyle ? ' style="' + rowStyle(i) + '"' : '') + '>'
    + cells.map(cellMarkup).join('') + '</tr>').join(''));
}

// What makes a view's label and value rows, in its own two colours. The value
// may have another, and may span columns.
function labelRow(labelColor, valueColor, span) {
  return (label, value, color) => [cell(label, labelColor),
    cell(value, color || valueColor, span ? { span } : undefined)];
}

// The mark of one carrier at the top of a waterfall, `percent` across it.
function markerPill(percent, text, color) {
  return '<div style="position:absolute;top:0;left:' + percent
    + '%;transform:translateX(-50%);white-space:nowrap;font:11px monospace;'
    + 'padding:1px 4px;border:1px solid ' + color + ';border-radius:2px;'
    + 'background:#133;font-weight:bold;color:' + color + '">'
    + escapeHtml(text) + '</div>';
}

// One cell of a charts grid: a label over a canvas that fills the rest.
// `labelId` is for a label that changes.
function chartCell(canvasId, label, labelId) {
  return '<div style="min-width:0;min-height:0;display:flex;'
    + 'flex-direction:column"><div class="label"'
    + (labelId ? ' id="' + labelId + '"' : '') + '>' + escapeHtml(label)
    + '</div><canvas id="' + canvasId + '" style="flex:1 1 0;min-height:0;'
    + 'width:100%"></canvas></div>';
}

// The three cells that say whose a cell is, or why that is not known: the same
// in the LTE scan's list and the 5G one.
function ownerCells(read, operators, area, identity) {
  return [cell(operators, read ? '#ffca69' : '#788c9b'),
          cell(area, '#e2ecf3'), cell(identity, '#e2ecf3')];
}

// A cell's system information blocks: the same table in the LTE view and the
// 5G one. `blocks` is what the server sends, a row an array in the order of
// these columns.
const BLOCKS_MARKUP = (id) =>
  '<table><thead><tr><th>BLOCK</th><th title="which message brings it">MSG'
  + '</th><th>EVERY</th><th>SENT</th><th>WHAT IT HOLDS</th></tr></thead>'
  + '<tbody id="' + id + '-rows"></tbody></table>'
  + '<div id="' + id + '-note" style="font-size:12px;margin-top:4px;'
  + 'color:#788c9b"></div>';

function renderBlocks(id, blocks) {
  const colors = ['#e2ecf3', '#849cac', '#849cac', '#849cac', '#bbcdd8'];
  renderRows(document.getElementById(id + '-rows'),
    blocks.rows.map((row) => row.text.map((text, i) =>
      cell(text, i === 3 && row.on_demand ? '#fabe4a' : colors[i],
           { style: 'vertical-align:top;'
                    + (i < 4 ? 'white-space:nowrap;' : '') }))));
  document.getElementById(id + '-note').textContent = blocks.note;
}

// A panel of the row under a waterfall, in the LTE view and the 5G one. `grow`
// is its share of the width.
function panelMarkup(caption, bodyHtml, grow) {
  return '<div style="flex:' + grow + ' 1 0;min-width:0;background:#111a25;'
    + 'border:1px solid #2c3e50;padding:8px 10px 10px;overflow:auto;'
    + 'display:flex;flex-direction:column">'
    + '<div style="color:#bbcdd8;font-size:14px;margin-bottom:6px">' + caption
    + '</div>' + bodyHtml + '</div>';
}
