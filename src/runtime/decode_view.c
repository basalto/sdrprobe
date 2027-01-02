#include <stddef.h>

#include "runtime/decode_view.h"
#include "runtime/runtime.h"

/* The scan drives the tuning, so it runs on every pass and not only when a
   block arrives: most of its time is spent waiting for the tuner to settle, and
   nothing arrives worth having then. */
static void step_lte(struct app *app, double now, int have_block, int ended) {
    (void)ended;
    update_lte_scan(app, now, have_block);
    if (have_block && !lte_scan_session_running(&app->lte.scan))
        update_lte(app, now);
    else if (!have_block)
        lte_sib1_unstick(app);
}

static void step_adsb(struct app *app, double now) {
    update_adsb(app, now);
}

static void step_gsm(struct app *app, double now) {
    update_gsm_sch(app, now, NULL);
}

static void step_tetra(struct app *app, double now) {
    update_tetra(app, now, NULL);
}

static void step_srd(struct app *app, double now) {
    update_srd(app, now, NULL);
}

/* On every pass, as LTE's scan is: a cell is looked for in 80 ms of the ring,
   and a block is a tenth of that. */
static void step_nr(struct app *app, double now, int have_block, int ended) {
    (void)now;
    (void)have_block;
    update_nr(app, ended);
}

/* On every pass, for the samples come from the ring. */
static void step_wifi(struct app *app, double now, int have_block, int ended) {
    (void)now;
    (void)have_block;
    (void)ended;
    update_wifi(app);
}

/* The pilot loop is a continuous thing and a block skipped is a quarter second
   of its lock thrown away. While the scan is walking the band it owns the
   receiver and feeds the chain itself. */
static void step_fm(struct app *app, double now, int have_block, int ended) {
    (void)ended;
    update_fm_scan(app, now, have_block);
    if (have_block && !fm_scan_session_running(&app->fm.scan))
        update_fm(app, now);
}

/* How each view's walk ends. What a stopped scan found stays listed; one cut
   short by somebody else is begun again when FM is next shown, so its part of
   a band goes. */
static void end_fm(struct app *app, int stopped) {
    if (stopped)
        fm_scan_stop(app);
    else
        leave_fm(app);
}

static void end_gsm(struct app *app, int stopped) {
    int walking = app->bandscan.walk.running;

    gsm_scan_stop(app);
    /* The scan forgot the channel it interrupted. */
    if (walking && stopped)
        gsm_back_to_scan(app);
}

static void end_lte(struct app *app, int stopped) {
    scan_stop(app);
    if (!stopped)
        lte_sib1_give_back(app);
}

static void end_nr(struct app *app, int stopped) {
    (void)stopped;
    nr_view_stop(app);
}

static void end_wifi(struct app *app, int stopped) {
    (void)stopped;
    wifi_view_stop(app);
}

/* A view under either is left as it was, and is given no turn. */
static int covered(const struct app *app) {
    return app->cal.open || receiver_lent_to_recheck(app);
}

/* As often as a spectrum comes at the house rate. */
#define SHORT_BLOCK_SPECTRUM_SECONDS 0.065

/* A block at the whole-cell rate may last only 4 ms, and a message may begin in
   one and end in the next: the loop's own wait would sleep through two of every
   three. It is held four seconds at most. */
static void pace_lte(const struct app *app, struct decode_pace *out) {
    if (!lte_sib1_session_borrowing(&app->lte.sib1))
        return;
    out->spectrum_every = SHORT_BLOCK_SPECTRUM_SECONDS;
    out->wait_ms = 1;
}

/* Its blocks last 6.5 ms, and a spectrum of each costs more than that. They go
   on for as long as its rate does, which is until a calibration over it, or the
   drift re-check, takes the receiver to a rate of its own and needs every
   block. One turn of the view itself hears several, straight from the ring. */
static void pace_wifi(const struct app *app, struct decode_pace *out) {
    if (!wifi_listening(app) || app->applied.sample_rate_hz != WIFI_RATE_HZ)
        return;
    out->spectrum_every = SHORT_BLOCK_SPECTRUM_SECONDS;
    if (!covered(app) && app->wifi.turn_pairs > out->pairs)
        out->pairs = app->wifi.turn_pairs;
}

/*
 * `on_block` runs with a block and not without one; `on_pass` runs on every
 * pass and is told. A view has one or the other.
 *
 * TETRA has no frequency of its own to go to, so there is nothing to borrow
 * and nothing to give back. FM goes on being heard under an open calibration
 * until that measures something; every other view stops there.
 *
 * `end_walk` is for a view that can walk a band, and `pace` for one that
 * borrows a rate with short blocks. Both are asked of every row and not of the
 * view that is up: a scripted run has no tab.
 */
static const struct decode_view {
    void (*enter)(struct app *app, double now);
    void (*leave)(struct app *app);
    void (*on_block)(struct app *app, double now);
    void (*on_pass)(struct app *app, double now, int have_block, int ended);
    void (*end_walk)(struct app *app, int stopped);
    void (*pace)(const struct app *app, struct decode_pace *out);
    int under_calibration;
} views[DECODE_KIND_COUNT] = {
    [DECODE_FM]    = { enter_fm,   leave_fm,   NULL,       step_fm,
                       end_fm,     NULL,       1 },
    [DECODE_ADSB]  = { enter_adsb, leave_adsb, step_adsb,  NULL,
                       NULL,       NULL,       0 },
    [DECODE_GSM]   = { enter_gsm,  leave_gsm,  step_gsm,   NULL,
                       end_gsm,    NULL,       0 },
    [DECODE_LTE]   = { enter_lte,  leave_lte,  NULL,       step_lte,
                       end_lte,    pace_lte,   0 },
    [DECODE_NR]    = { enter_nr,   leave_nr,   NULL,       step_nr,
                       end_nr,     NULL,       0 },
    [DECODE_TETRA] = { NULL,       NULL,       step_tetra, NULL,
                       NULL,       NULL,       0 },
    [DECODE_SRD]   = { enter_srd,  leave_srd,  step_srd,   NULL,
                       NULL,       NULL,       0 },
    [DECODE_WIFI]  = { enter_wifi, leave_wifi, NULL,       step_wifi,
                       end_wifi,   pace_wifi,  0 },
};

static const struct decode_view *showing(const struct app *app) {
    return app->tab == TAB_DECODE ? &views[app->decode] : NULL;
}

void decode_view_enter(struct app *app, double now) {
    const struct decode_view *view = showing(app);

    if (view && view->enter)
        view->enter(app, now);
}

void decode_view_leave(struct app *app) {
    const struct decode_view *view = showing(app);

    if (view && view->leave)
        view->leave(app);
}

void decode_view_step(struct app *app, double now, int have_block,
                      int ended) {
    const struct decode_view *view = showing(app);

    if (!view || (app->cal.open && !view->under_calibration))
        return;
    if (view->on_pass)
        view->on_pass(app, now, have_block, ended);
    if (view->on_block && have_block)
        view->on_block(app, now);
}

static void end_walks(struct app *app, int stopped) {
    int kind;

    for (kind = 0; kind < DECODE_KIND_COUNT; kind++)
        if (views[kind].end_walk)
            views[kind].end_walk(app, stopped);
}

void decode_view_stop_walks(struct app *app) {
    end_walks(app, 1);
}

void decode_view_interrupt_walks(struct app *app) {
    end_walks(app, 0);
}

void decode_view_pace(const struct app *app, struct decode_pace *out) {
    int kind;

    out->spectrum_every = 0.0;
    out->wait_ms = 0;
    out->pairs = SAMPLE_BLOCK_PAIRS;
    for (kind = 0; kind < DECODE_KIND_COUNT; kind++)
        if (views[kind].pace)
            views[kind].pace(app, out);
}
