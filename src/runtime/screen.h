#ifndef SCREEN_H
#define SCREEN_H

#include <stddef.h>
#include <string.h>

/*
 * The browser's screens: what each is called, and which decode view it is.
 *
 * `--view`, the link's `view` command, `receiver_state.screen`, the debug log
 * and a recording's label all take the name from the one table below.
 */

enum active_tab {
    TAB_SURVEY,
    TAB_SCOPE,
    TAB_DECODE
};

/*
 * The Decode tab's views, in the order they are offered. FM leads, and is the
 * zero-initialised default, because broadcast is on the air every hour of every
 * day, where GSM needs a cell in reach and ADS-B an aircraft overhead.
 */
enum decode_kind {
    DECODE_FM,
    DECODE_ADSB,
    DECODE_GSM,
    DECODE_LTE,
    DECODE_NR,
    DECODE_TETRA,
    DECODE_SRD,
    DECODE_WIFI,
    DECODE_KIND_COUNT
};

/*
 * Somewhere a reader can go. That is not a member of `enum active_tab`: a
 * decode view is the Decode tab with that view chosen, and the last three are
 * full-screen and open over whatever tab is up (ADR-0008).
 */
enum screen {
    SCREEN_NONE = 0,
    SCREEN_SCOPE,
    SCREEN_SURVEY,
    SCREEN_FM,
    SCREEN_GSM,
    SCREEN_ADSB,
    SCREEN_TETRA,
    SCREEN_SRD,
    SCREEN_LTE,
    SCREEN_NR,
    SCREEN_WIFI,
    SCREEN_SETTINGS,
    SCREEN_CALIBRATION,
    SCREEN_GPS,            /* stops nothing, and needs a receiver with one */
    SCREEN_COUNT
};

struct screen_info {
    const char *name;
    int decode;            /* `enum decode_kind`, or -1 */
};

/* NULL for SCREEN_NONE, and for anything that is not a screen. */
static inline const struct screen_info *screen_info(int screen) {
    static const struct screen_info screens[SCREEN_COUNT] = {
        [SCREEN_SCOPE]       = { "scope",       -1 },
        [SCREEN_SURVEY]      = { "survey",      -1 },
        [SCREEN_FM]          = { "fm",          DECODE_FM },
        [SCREEN_GSM]         = { "gsm",         DECODE_GSM },
        [SCREEN_ADSB]        = { "adsb",        DECODE_ADSB },
        [SCREEN_TETRA]       = { "tetra",       DECODE_TETRA },
        [SCREEN_SRD]         = { "srd",         DECODE_SRD },
        [SCREEN_LTE]         = { "lte",         DECODE_LTE },
        [SCREEN_NR]          = { "nr",          DECODE_NR },
        [SCREEN_WIFI]        = { "wifi",        DECODE_WIFI },
        [SCREEN_SETTINGS]    = { "settings",    -1 },
        [SCREEN_CALIBRATION] = { "calibration", -1 },
        [SCREEN_GPS]         = { "gps",         -1 },
    };

    return screen > SCREEN_NONE && screen < SCREEN_COUNT ? &screens[screen]
                                                         : NULL;
}

static inline enum screen screen_named(const char *name) {
    int s;

    for (s = SCREEN_NONE + 1; name && s < SCREEN_COUNT; s++)
        if (strcmp(name, screen_info(s)->name) == 0)
            return (enum screen)s;
    return SCREEN_NONE;
}

/* The decode view a screen is, or -1. */
static inline int screen_decode(enum screen screen) {
    return screen_info(screen) ? screen_info(screen)->decode : -1;
}

/* And by the decode view: what it is called, and the one of that name. NULL
   and -1 when there is none. */
static inline const char *decode_kind_name(int kind) {
    int s;

    for (s = SCREEN_NONE + 1; kind >= 0 && s < SCREEN_COUNT; s++)
        if (screen_info(s)->decode == kind)
            return screen_info(s)->name;
    return NULL;
}

static inline int decode_kind_named(const char *name) {
    return screen_decode(screen_named(name));
}

/*
 * Whether the Scope owns the spectrum this block.
 *
 * There is one spectrum array and five things read it: the Scope's charts, the
 * survey, both band scans and the calibration. The last four had their floors
 * and thresholds chosen against 977 Hz bins, so the Scope may only use another
 * transform size while none of them can run.
 *
 * Asked every block rather than put back when the screen changes, so there is
 * no transition to miss. Calibration opens over a tab and measures in that
 * very array, so the tab alone does not answer it.
 */
static inline int screen_scope_owns_spectrum(int tab, int calibration_open) {
    return tab == TAB_SCOPE && !calibration_open;
}

#endif
