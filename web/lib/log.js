// A log longer than the server sends. It repeats its newest few rows on every
// message, so that a lost message loses nothing; the page keeps the ones that
// have dropped off the end.
//
// Plain data: two arrays, newest first, and how to tell two rows are one.

// What `sent` adds to `kept`, as a new array, or `kept` itself when that is
// nothing. Rows already kept stay the objects they were, so a selection can
// hold on to one.
//
// The rows are lined up rather than looked for one by one, because a frame can
// be heard twice and both are rows. Where they do not line up at all, more
// arrived than were sent and the gap is lost -- unless the newest is older than
// what is kept, which is a server that has started again.
function logMerge(kept, sent, same, limit) {
  let fresh = 0;

  if (sent.length === 0) return kept.length ? [] : kept;
  for (; fresh < sent.length; fresh++) {
    const n = Math.min(sent.length - fresh, kept.length);
    let i = 0;
    while (i < n && same(sent[fresh + i], kept[i])) i++;
    if (n > 0 && i === n) break;
  }
  if (fresh === 0) return kept;
  if (fresh === sent.length && kept.length && sent[0].time < kept[0].time)
    return sent.slice(0, limit);
  return sent.slice(0, fresh).concat(kept).slice(0, limit);
}
