# 19 - One way to publish on the Viewer link

Status: resolved

## What to build

One bounded JSON writer, one path from a message to its subscribers, and one
table in which each stream has its name, its pacing and its type.

Each of twelve JSON publishers had its own buffer, its own margins and its own
copy of the send loop, and each of 45 streams was wired by hand in about ten
places. A message that outgrew its buffer was dropped without a word. Once a
length passed the end of its buffer, `sizeof(json) - used` wrapped to a huge
size, and only the margins kept it from getting there.

What goes over the wire stays as it was, and so do ADR-0027's rules.

## What it is not

The page, `scripts/viewer_client.py` and the list in
`tests/viewer_link_test.c` still spell the streams. The last does so on purpose:
a renamed row has to fail somewhere.

## Comments

Done in 0.93.2. `viewer_stream.h` is the table, `viewer_message.c` says what each
stream's message holds, `json_writer.c` writes it, `viewer_link_publish()` is
the one call, and `struct viewer_schedule` says what is due.

- The old and new code were given the same made-up view models, 600 rounds of 43
  streams. With plain text in every string all 25 800 were identical, and the new
  code ran clean under the address and undefined-behaviour sanitizers.
- With quotes, backslashes and control characters in every string they differ
  where the old message was not valid JSON or had a field it did not escape, and
  where it cut a signal's notice short. The new ones all parse. Whether any of
  those fields can hold such a character today was not looked into.
- Served side by side over the GSM and the FM capture, twice each: the same
  messages a second on every stream and the same processor time, 115 to 119
  ticks against 116 to 119 and 404 against 404 to 406.
- A message may now be as long as its slot, 131 092 bytes, where the buffers were
  2 KB to 128 KB. A list that outgrew its buffer holds more rows than it did.
- One that is still too long is said once on stderr and in the debug log, and
  counted in `link->too_long`.
- A list that stops early is not reported: the message that holds it is whole. The
  survey's has the full count beside it.
- A chart is a row and a line in `chart_of()`, not a row alone: what it draws
  depends on the view model's own state. `check-viewer-message` fails for a row
  without one.
- The result of a command that was long and refused at length was JSON cut off at
  255 bytes, which the page could not parse. Its limit is 352 now, which the
  longest of both fits.
