#ifndef SIGNAL_PICK_H
#define SIGNAL_PICK_H

#include <stddef.h>

#include "core/iq_ring.h"
#include "model/signal_report.h"
#include "runtime/signal_analysis.h"

/*
 * One signal picked off a waterfall, to be saved or reported on.
 *
 * The samples are taken when it is picked, not when the menu's choice is
 * made: the ring moves on while a reader decides, and a retune empties it.
 * So what is saved is what was clicked, at the tuning it was heard at.
 *
 * No `struct app` and no raylib, so `check-signal-pick` drives it over a ring.
 */

#define SIGNAL_PICK_SECONDS 2.0
#define SIGNAL_NOTICE_SECONDS 8.0

struct signal_pick {
    int menu_open;
    int report_open;

    double hz;
    double age_seconds;         /* when it was picked */
    char technology[16];
    struct iq_snapshot *snap;   /* owned; NULL when nothing is picked */
    struct signal_analysis_result result;

    char notice[384];
    double notice_at;
};

/* Take the samples around `age_seconds` ago and open the menu on them.
   Returns -1 with `error` saying why there are none. */
int signal_pick_open(struct signal_pick *pick, struct iq_ring *ring,
                     double hz, double age_seconds, const char *technology,
                     char *error, size_t cap);

/* Write what is held to `captures/`. The menu closes; a report stays. */
int signal_pick_save(struct signal_pick *pick, double now, char *error,
                     size_t cap);

/* Analyse what is held and open the report. */
int signal_pick_report(struct signal_pick *pick, char *error, size_t cap);

/* Put both away and let the samples go. */
void signal_pick_close(struct signal_pick *pick);

void signal_pick_say(struct signal_pick *pick, const char *text, double now);

void signal_view_model_build(const struct signal_pick *pick, double now,
                             struct signal_view_model *out);

#endif
