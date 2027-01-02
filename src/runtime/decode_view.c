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

/*
 * `on_block` runs with a block and not without one; `on_pass` runs on every
 * pass and is told. A view has one or the other.
 *
 * TETRA has no frequency of its own to go to, so there is nothing to borrow
 * and nothing to give back. FM goes on being heard under an open calibration
 * until that measures something; every other view stops there.
 */
static const struct decode_view {
    void (*enter)(struct app *app, double now);
    void (*leave)(struct app *app);
    void (*on_block)(struct app *app, double now);
    void (*on_pass)(struct app *app, double now, int have_block, int ended);
    int under_calibration;
} views[DECODE_KIND_COUNT] = {
    [DECODE_FM]    = { enter_fm,   leave_fm,   NULL,       step_fm,  1 },
    [DECODE_ADSB]  = { enter_adsb, leave_adsb, step_adsb,  NULL,     0 },
    [DECODE_GSM]   = { enter_gsm,  leave_gsm,  step_gsm,   NULL,     0 },
    [DECODE_LTE]   = { enter_lte,  leave_lte,  NULL,       step_lte, 0 },
    [DECODE_NR]    = { enter_nr,   leave_nr,   NULL,       step_nr,  0 },
    [DECODE_TETRA] = { NULL,       NULL,       step_tetra, NULL,     0 },
    [DECODE_SRD]   = { enter_srd,  leave_srd,  step_srd,   NULL,     0 },
    [DECODE_WIFI]  = { enter_wifi, leave_wifi, NULL,       step_wifi, 0 },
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
