#ifndef VIEWER_MODELS_H
#define VIEWER_MODELS_H

#include "server/viewer_message.h"

struct app;
struct viewer_link;
struct viewer_schedule;

/*
 * What the messages are made of, filled from the program's state.
 *
 * A chart is paced on time and goes out on passes with no block, so these
 * outlive the pass that filled them; zeroed they have nothing to say. There is
 * one session, so there is one of each, and they are too large for a stack.
 *
 * **When each is made.** The receiver's and the Scope's on every pass. What a
 * block is made into, on a pass that brought one, whatever tab is open: a page
 * may ask at any moment, and its charts go out before the next block. The
 * magnitudes, the scatter and 5G wait to be asked for. What the clock is made
 * into, when its stream is due and a page asks for it. What a view cannot know about itself is its own
 * runtime's to say (`lte_view_context_from()`), and not gathered here.
 */
struct viewer_models *viewer_models_begin(double began_seconds);

void viewer_models_build(struct viewer_models *models, struct app *app,
                         const struct viewer_link *link,
                         const struct viewer_schedule *schedule,
                         int spectrum_updated, double now);

#endif
