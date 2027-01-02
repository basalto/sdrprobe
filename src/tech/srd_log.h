#ifndef SRD_LOG_H
#define SRD_LOG_H

#include <stdint.h>

#include "core/hertz.h"

/*
 * What an SRD log row means, and what clicking one asks for.
 *
 * Both decisions here once lived inside a drawing, which is the shape
 * `.scratch/testability/issues/09-*` is about: a function that draws may not
 * also decide, and a decision taken inside a draw is reachable by no check.
 *
 * Plain numbers in, plain answers out. No `struct app`, links -lm.
 */

/*
 * Where a burst actually was, fixed when the entry is written.
 *
 * The session reports a carrier as an *offset* from whatever the receiver was
 * tuned to when it heard it, and an offset only means something beside that
 * tuning. The waterfall used to place its marker at `applied.frequency_hz +
 * carrier_hz` every frame, with the *current* tuning -- so once the SRD
 * header's arrows could walk the receiver across a ten-megahertz allocation,
 * retuning dragged every historical label along with it and a burst heard at
 * 434.42 MHz was drawn at 435.42 after one arrow press.
 *
 * It is one addition, and that is the point: it is right by construction only
 * as long as the tuning it is handed is the one that heard the samples, and
 * nothing about a function taking `struct app` said which tuning that was.
 */
static inline double srd_log_absolute_hz(hertz heard_at_hz,
                                         double carrier_hz) {
    return (double)heard_at_hz + carrier_hz;
}

/* What clicking a row asks the input phase to do. */
enum srd_row_action {
    SRD_ROW_NONE = 0,       /* the click was not on a row */
    SRD_ROW_SELECT,         /* select it, and go no further */
    SRD_ROW_SELECT_AND_TUNE /* select it and put the receiver where it was */
};

struct srd_row_intent {
    enum srd_row_action action;
    int row;
    hertz tune_hz;       /* meaningful only for SELECT_AND_TUNE */
};

#endif /* SRD_LOG_H */
