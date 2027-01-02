#ifndef DECODE_VIEW_H
#define DECODE_VIEW_H

#include <stddef.h>

struct app;

/*
 * What each decode view does when it is shown, when it is left, and while it
 * is up: one row each, so a view that is missing one shows as an empty cell.
 * What a view is called is `decode_kind_name()`, in screen.h.
 */
void decode_view_enter(struct app *app, double now);
void decode_view_leave(struct app *app);

/*
 * One pass of the loop for the view that is up. `have_block` is whether a block
 * came with it, and `ended` whether no more will. Nothing runs off the Decode
 * tab.
 */
void decode_view_step(struct app *app, double now, int have_block, int ended);

/*
 * End whichever view's walk is running, if one is, and give back what it
 * borrowed. The view stays: it is the walk that ends, and not the visit.
 *
 * `stop` is a reader pressing Stop, who wants what was found so far.
 * `interrupt` is somebody else needing the receiver, a calibration: what
 * borrowed it between walks gives it back too.
 */
void decode_view_stop_walks(struct app *app);
void decode_view_interrupt_walks(struct app *app);

/*
 * What the decode views ask of the loop around them, every one of them being
 * asked: most want nothing. Blocks are short at the rates two of them borrow, and have to be
 * heard one after another.
 */
struct decode_pace {
    double spectrum_every;   /* seconds between spectra; 0 is every block */
    int wait_ms;             /* the longest the loop may sleep; 0, its own */
    size_t pairs;            /* what the last pass had to keep up with */
};

void decode_view_pace(const struct app *app, struct decode_pace *out);

#endif
