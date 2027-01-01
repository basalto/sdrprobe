#ifndef FM_SCAN_SESSION_H
#define FM_SCAN_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "tech/fm_scan.h"

/*
 * A walk of band II, block by block, with no receiver.
 *
 * fm_scan.h has the rules: the raster, how long each look is and what counts as
 * a carrier. This has the sequence, which is three passes. The sweep measures
 * the whole band and lists the carriers. A visit to each says whether it is in
 * stereo and carries RDS. Those that do are then heard until each says its
 * name, which takes seconds, so nobody else is asked.
 *
 * **It does not touch the receiver**, as lte_scan_session.h does not: it says
 * where it wants the tuning and is told whether it got it. Nor does it decode.
 * It asks for a block to be heard and is told what the station has said so far.
 */

#define FM_SCAN_CHANNELS 206        /* fm_scan_channel_count() */
/* A list that stops short of the band it is a list of is worse than a shorter
   one, and a city has about half this many. */
#define FM_SCAN_MAX_FOUND 48

enum fm_scan_phase {
    FM_SCAN_IDLE,               /* never begun, stopped or over */
    FM_SCAN_SWEEP,
    FM_SCAN_VISIT,
    FM_SCAN_NAME
};

/* What a station said while it was being heard. */
struct fm_scan_heard {
    int stereo;                 /* a pilot, which is sent for no other reason */
    int rds;                    /* groups arrived */
    int pi_valid;
    uint16_t pi;
    char ps[9];                 /* empty unless a whole name repeated */
};

struct fm_found_station {
    int channel;                /* index into the 100 kHz raster */
    double frequency_hz;
    float power_dbfs;
    struct fm_scan_heard heard;
};

struct fm_scan_session {
    enum fm_scan_phase phase;
    struct fm_scan_plan plan;
    int step;                   /* where the sweep is */
    int entry;                  /* the row a later pass is on */
    int last;                   /* the block asked for is this row's last */
    double wanted_hz;
    double step_started;
    float power[FM_SCAN_CHANNELS];
    double floor_dbfs;
    struct fm_found_station found[FM_SCAN_MAX_FOUND];
    int found_count;
    char status[160];           /* what it is doing, or how it ended */
};

/* One block's spectrum, and where the receiver was for it. */
struct fm_scan_block {
    const float *spectrum;
    size_t bins;
    double centre_hz;
    double sample_rate;
};

/* What the adapter is to do now. */
struct fm_scan_event {
    double retune_hz;       /* 0 for none; answer with _tuned() or _refused() */
    int listen;             /* hear this block; answer with _heard() */
    int last;               /* and decode what is left, for it is the last */
    int finished;           /* over, by itself. With a tuning it stays there;
                               without one the receiver goes back */
    /* And for a record of it. */
    int swept;
    int done_with;          /* the row just left, -1 for none */
    double listened;        /* for how long */
};

/* Nothing found and nothing said. */
void fm_scan_session_clear(struct fm_scan_session *s);

/* Begin, which forgets what the last scan found. -1, with the reason in
   `status`, at a rate too low to sweep with. */
int fm_scan_session_begin(struct fm_scan_session *s, double sample_rate,
                          struct fm_scan_event *out);

/* What came of asking for a tuning. A refusal ends the scan and says so: a list
   with a hole in it would read as an absence. */
void fm_scan_session_tuned(struct fm_scan_session *s, double now);
void fm_scan_session_refused(struct fm_scan_session *s, const char *why);

/* Called all the time and not only for a block: a visit is over on time.
   `block` is NULL when none has come. */
void fm_scan_session_tick(struct fm_scan_session *s,
                          const struct fm_scan_block *block, double now,
                          struct fm_scan_event *out);
void fm_scan_session_heard(struct fm_scan_session *s,
                           const struct fm_scan_heard *heard, double now,
                           struct fm_scan_event *out);

/* Stop where it is. What was found stays. */
void fm_scan_session_stop(struct fm_scan_session *s);

static inline int fm_scan_session_running(const struct fm_scan_session *s) {
    return s->phase != FM_SCAN_IDLE;
}

#endif
