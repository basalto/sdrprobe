#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "model/calibration_view_model.h"   /* calibration_health_name */
#include "model/receiver_view_model.h"
#include "runtime/app.h"
#include "runtime/acquisition.h"   /* SPECTRUM_TOP_DBFS */
#include "runtime/receiver_clock.h"
#include "runtime/version.h"
#include "core/device_profile.h"

/*
 * The screen names, in `enum decode_kind`'s own order -- the table is
 * indexed by that enum, so the two agree or nothing does.
 */
static const char *const decode_screens[] = {
    "fm", "adsb", "gsm", "lte", "tetra", "srd"
};

#define DECODE_SCREEN_COUNT \
    ((int)(sizeof(decode_screens) / sizeof(decode_screens[0])))

/* Extending or reordering `enum decode_kind` without touching the table is a
   build error, not a screen that comes back named as its neighbour. */
typedef char decode_screens_match_the_enum
    [(DECODE_SRD + 1 == DECODE_SCREEN_COUNT) ? 1 : -1];

/*
 * Tab plus decode kind, as the one name a reader needs. On the Decode tab the
 * screen *is* the technology; elsewhere it is the tab. Kept here because it is
 * what crosses the wire.
 */
void receiver_screen_name(char *out, size_t size, int tab, int decode,
                          int settings_open, int calibration_open) {
    const char *name = "scope";

    /*
     * An overlay outranks the tab, because that is what is showing: they are
     * full-screen modals over whatever tab is underneath (ADR-0008), so
     * reporting the tab would name a screen the reader is not looking at.
     * Settings outranks calibration for the same reason the frame loop's input
     * chain does -- settings can be opened over calibration and not the other
     * way round.
     */
    if (settings_open) {
        snprintf(out, size, "%s", "settings");
        return;
    }
    if (calibration_open) {
        snprintf(out, size, "%s", "calibration");
        return;
    }
    if (tab == TAB_SURVEY)
        name = "survey";
    else if (tab == TAB_DECODE)
        name = (decode >= 0 && decode < DECODE_SCREEN_COUNT)
                   ? decode_screens[decode] : "decode";
    snprintf(out, size, "%s", name);
}

void receiver_view_model_build(const struct receiver_applied *applied,
                               const struct device_profile *device,
                               int tab, int decode, int settings_open,
                               int calibration_open, int fft_size,
                               float waterfall_floor_dbfs,
                               struct receiver_view_model *out) {
    memset(out, 0, sizeof(*out));

    receiver_screen_name(out->screen, sizeof(out->screen), tab, decode,
                         settings_open, calibration_open);

    out->center_hz = applied->frequency_hz;
    out->sample_rate_hz = applied->sample_rate_hz;
    out->ppm = applied->ppm;
    out->tuning_generation = applied->generation;

    out->full_scale = device->full_scale;
    out->fft_size = fft_size;

    /* The floor is the receiver's (the overlay moves it); the top is a
       constant. */
    out->waterfall_floor_dbfs = waterfall_floor_dbfs;
    out->waterfall_top_dbfs = SPECTRUM_TOP_DBFS;

    snprintf(out->version, sizeof(out->version), "%s", SDRPROBE_VERSION);
}

/* How long ago, the way a person says it. */
static void ago(char *out, size_t size, double seconds) {
    if (seconds < 90.0)
        snprintf(out, size, "%.0f s ago", seconds);
    else if (seconds < 5400.0)
        snprintf(out, size, "%.0f min ago", seconds / 60.0);
    else
        snprintf(out, size, "%.0f h ago", seconds / 3600.0);
}

void receiver_correction_build(const struct calibration *cal, double now,
                               struct receiver_view_model *out) {
    char when[32] = "";

    snprintf(out->correction_health, sizeof(out->correction_health), "%s",
             calibration_health_name(cal->drift_health));
    if (cal->gsm_valid) {
        if (cal->drift_checked_at > 0.0 && now >= cal->drift_checked_at)
            ago(when, sizeof(when), now - cal->drift_checked_at);
        snprintf(out->correction, sizeof(out->correction),
                 "%+d ppm from GSM ARFCN %d%s%s%s%s", cal->gsm_ppm,
                 cal->gsm_arfcn, when[0] ? ", checked " : "", when,
                 cal->drift_notice[0] ? ": " : "", cal->drift_notice);
        return;
    }
    if (cal->gps_valid && cal->gps_ppm == out->ppm) {
        snprintf(out->correction_health, sizeof(out->correction_health), "%s",
                 calibration_health_name(CAL_HEALTH_GOOD));
        snprintf(out->correction, sizeof(out->correction),
                 "%+d ppm from the GPS pulse", cal->gps_ppm);
        return;
    }
    /* Nothing checks an LTE one again, so it cannot say how old it is. */
    if (cal->lte_valid && cal->lte_ppm == out->ppm) {
        snprintf(out->correction_health, sizeof(out->correction_health), "%s",
                 calibration_health_name(CAL_HEALTH_GOOD));
        snprintf(out->correction, sizeof(out->correction),
                 "%+d ppm from LTE EARFCN %d", cal->lte_ppm,
                 cal->lte_earfcn);
        return;
    }
    snprintf(out->correction, sizeof(out->correction),
             "not measured in this run");
}

void receiver_clock_build(const struct receiver_clock *clock,
                          struct receiver_view_model *out) {
    const struct device_clock *c = &clock->last;
    char gps[64] = "";
    const char *pulse = "";

    out->clock[0] = '\0';
    if (!clock->known)
        return;
    if (c->has_gps && !c->gps_answered)
        snprintf(gps, sizeof(gps), ", GPS not answering");
    else if (c->has_gps)
        snprintf(gps, sizeof(gps), ", GPS %s (%d satellite%s in use)",
                 c->gps_fix ? "fix" : "has no fix", c->gps_satellites,
                 c->gps_satellites == 1 ? "" : "s");
    if (clock->pulse == RECEIVER_PULSE_ARRIVING)
        pulse = ", pulse arriving";
    else if (clock->pulse == RECEIVER_PULSE_ABSENT)
        pulse = ", no pulse";
    snprintf(out->clock, sizeof(out->clock), "%s%s%s%s",
             c->external ? c->source : "own crystal",
             !c->external ? "" : c->locked ? ", locked" : ", not locked",
             gps, pulse);
}
