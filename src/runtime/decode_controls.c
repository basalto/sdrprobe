/*
 * The decode views' controls, for a frontend that is not the window.
 *
 * The window's handlers read a click and act; these are asked by name, over a
 * link, and have to say why when they do not. No raylib here.
 */

#include <stdio.h>

#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * Whether this view may move the receiver now. It has borrowed it only while
 * it is the screen that is up, so a command arriving after a change of tab
 * would move somebody else's.
 */
static int view_has_receiver(const struct app *app, enum decode_kind kind,
                             const char *name, char *error, size_t cap) {
    if (app->tab != TAB_DECODE || app->decode != kind || app->cal.open ||
        app->set.open) {
        snprintf(error, cap, "the %s view is not the screen that is up", name);
        return 0;
    }
    if (!app->receiver_mode) {
        snprintf(error, cap, "a capture holds one tuning; this needs a live "
                             "receiver");
        return 0;
    }
    return 1;
}

static int refused(const struct app *app, char *error, size_t cap) {
    snprintf(error, cap, "%s", app->receiver_error[0]
                                   ? app->receiver_error
                                   : "the receiver would not move");
    return -1;
}

int decode_fm_tune(struct app *app, uint32_t hz, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_FM, "FM", error, cap))
        return -1;
    if (!fm_typed_in_range((double)hz)) {
        snprintf(error, cap, "FM takes a frequency from %.0f to %.0f MHz",
                 FM_TYPED_LOWER_HZ / 1e6, FM_TYPED_UPPER_HZ / 1e6);
        return -1;
    }
    /* Asking for a station ends the walk, which would otherwise tune away
       from it on its next step. */
    if (app->fm.scan.running)
        fm_scan_stop(app);
    return fm_tune(app, (double)hz) < 0 ? refused(app, error, cap) : 0;
}

int decode_srd_tune(struct app *app, uint32_t hz, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_SRD, "SRD", error, cap))
        return -1;
    if ((double)hz < app->device.tune_lower_hz ||
        (double)hz > app->device.tune_upper_hz) {
        snprintf(error, cap, "this receiver tunes %.0f to %.0f MHz",
                 app->device.tune_lower_hz / 1e6,
                 app->device.tune_upper_hz / 1e6);
        return -1;
    }
    return srd_tune(app, hz) < 0 ? refused(app, error, cap) : 0;
}

int decode_srd_step(struct app *app, int direction, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_SRD, "SRD", error, cap))
        return -1;
    return srd_tune_arrow(app, direction) < 0 ? refused(app, error, cap) : 0;
}

int decode_srd_home(struct app *app, char *error, size_t cap) {
    return decode_srd_tune(app, SRD_CENTER_HZ, error, cap);
}

int decode_adsb_home(struct app *app, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_ADSB, "ADS-B", error, cap))
        return -1;
    return retune_receiver(app, DEFAULT_FREQUENCY, app->applied.ppm) < 0
               ? refused(app, error, cap) : 0;
}
