// A header row and n data rows into a <tbody> -- generalised from the
// Survey's candidate table rather than copied into it, since every one of
// ticket 07's remaining decode views wants the same shape (a header the
// view's own markup already draws, and rows built from whatever fields
// that decode carries). Plain data and geometry: `rows` is an array of
// arrays of already-formatted cell HTML, one array per row; this file
// never sees a message, a socket or a view.
// `rowStyle`, when given, is called with each row's index and returns the
// value for that <tr>'s `style` attribute -- which is how a table highlights a
// selected row (the SRD frame log) without each caller re-implementing the
// map. Omitted, the rows carry no style, exactly as before.
function renderRows(tbody, rows, rowStyle) {
  tbody.innerHTML = rows.map((cells, i) =>
    '<tr' + (rowStyle ? ' style="' + rowStyle(i) + '"' : '') + '>'
    + cells.join('') + '</tr>').join('');
}

// The three cells that say whose a cell is, or why that is not known: the same
// in the LTE scan's list and the 5G one.
function ownerCells(read, operators, area, identity) {
  const cell = (color, text) =>
    '<td style="color:' + color + '">' + escapeHtml(text) + '</td>';
  return [cell(read ? '#ffca69' : '#788c9b', operators),
          cell('#e2ecf3', area), cell('#e2ecf3', identity)];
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
      '<td style="vertical-align:top;' + (i < 4 ? 'white-space:nowrap;' : '')
      + 'color:' + (i === 3 && row.on_demand ? '#fabe4a' : colors[i]) + '">'
      + escapeHtml(text) + '</td>')));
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
