// What is under the pointer, beside the pointer: one small box for every
// chart on the page. `textAt(x, y)` is asked in the canvas's own pixels and
// answers with the lines to show, or null where there is nothing to say.
//
// Returns a function that asks again without the pointer having moved, for a
// chart whose data changes underneath it.
let readoutOwner = null;

function bindReadout(canvas, textAt) {
  const box = document.getElementById('readout');
  let at = null;

  const hide = () => {
    at = null;
    if (readoutOwner === canvas) { readoutOwner = null; box.hidden = true; }
  };
  const show = () => {
    if (!at) return;
    const rect = canvas.getBoundingClientRect();
    // The tab changed under a pointer that did not move.
    if (rect.width === 0) { hide(); return; }
    const text = textAt((at.x - rect.left) * canvas.width / rect.width,
                        (at.y - rect.top) * canvas.height / rect.height);
    if (!text) {
      if (readoutOwner === canvas) box.hidden = true;
      return;
    }
    readoutOwner = canvas;
    if (box.textContent !== text) box.textContent = text;
    box.hidden = false;
    // On the side with room, so that it never makes the page wider.
    const right = at.x + 16 + box.offsetWidth <= window.innerWidth;
    const below = at.y + 16 + box.offsetHeight <= window.innerHeight;
    box.style.left = Math.max(0, right ? at.x + 16
                                       : at.x - 12 - box.offsetWidth) + 'px';
    box.style.top = Math.max(0, below ? at.y + 16
                                      : at.y - 12 - box.offsetHeight) + 'px';
  };
  canvas.addEventListener('mousemove', (ev) => {
    at = { x: ev.clientX, y: ev.clientY };
    show();
  });
  canvas.addEventListener('mouseleave', hide);
  return show;
}
