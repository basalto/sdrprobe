#ifndef DECODE_VIEW_H
#define DECODE_VIEW_H

struct app;

/*
 * What each decode view does when it is shown, when it is left, and while it
 * is up: one row each, so a view that is missing one shows as an empty cell.
 * What a view is called is `decode_kind_name()`, in receiver_view_model.h.
 */
void decode_view_enter(struct app *app, double now);
void decode_view_leave(struct app *app);

/*
 * One pass of the loop for the view that is up. `have_block` is whether a block
 * came with it, and `ended` whether no more will. Nothing runs off the Decode
 * tab.
 */
void decode_view_step(struct app *app, double now, int have_block, int ended);

#endif
