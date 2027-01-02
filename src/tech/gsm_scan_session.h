#ifndef GSM_SCAN_SESSION_H
#define GSM_SCAN_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "core/hertz.h"
#include "tech/scan_plan.h"

/*
 * One walk of the GSM 900 downlink, block by block, with no receiver.
 *
 * scan_plan.h has the rules: how the band is covered, how long a step is and
 * which channel is chosen from what was measured. This measures: each channel's
 * power, and how sure the tone detector is that it carries a broadcast carrier.
 * The GSM view, the Calibration tab and Auto calibration all walk with it, and
 * what each does with the answer is its own business.
 *
 * **It does not touch the receiver**, as lte_scan_session.h does not: it says
 * where it wants the tuning and is told whether it got it.
 */

struct gsm_scan_session {
    int running;
    int step;
    int tuned;                  /* the step's tuning has been taken */
    double step_started;
    struct scan_plan plan;
    /* By ARFCN directly, so index 0 is unused. SCAN_SENTINEL_DBFS where no
       step has measured. */
    float power[SCAN_ARFCN_LAST + 1];
    float bcch_conf[SCAN_ARFCN_LAST + 1];
    int refused;                /* steps the receiver would not take */
    char why[96];               /* and its reason for the last of them */
};

struct gsm_scan_block {
    const float *i_samples;
    const float *q_samples;
    size_t pair_count;
    const float *spectrum;      /* SDR_DSP_FFT_SIZE bins of dBFS */
    double centre_hz;
    double sample_rate;
};

struct gsm_scan_event {
    hertz retune_hz;         /* 0 for none; answer _tuned() or _refused() */
    int finished;               /* the last step is over */
};

/* Nothing measured. */
void gsm_scan_session_clear(struct gsm_scan_session *s);

/* Begin, which forgets the last walk. -1, with the last one kept, at a rate too
   low for a step to hold a whole channel. */
int gsm_scan_session_begin(struct gsm_scan_session *s, double sample_rate,
                           struct gsm_scan_event *out);

/* What came of asking for a tuning. The settle is timed from the first of them
   and not from the asking, since a retune costs about a tenth of a second. A
   refusal is not the end: the next step is another frequency, and the walk goes
   on to it with that one counted. */
void gsm_scan_session_tuned(struct gsm_scan_session *s, double now);
void gsm_scan_session_refused(struct gsm_scan_session *s, const char *why,
                              struct gsm_scan_event *out);

/* A step is over on time, so this may be called with no block, as NULL. */
void gsm_scan_session_tick(struct gsm_scan_session *s,
                           const struct gsm_scan_block *block, double now,
                           struct gsm_scan_event *out);

#endif
