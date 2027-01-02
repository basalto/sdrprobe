/*
 * The decode views' controls, as a Viewer asks for them.
 *
 * They are asked by name, over a link, and have to say why when they do not
 * act.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "model/receiver_view_model.h"
#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * Whether this view may move the receiver now. It has borrowed it only while
 * it is the screen that is up, so a command arriving after a change of tab
 * would move somebody else's.
 */
static int view_is_up(const struct app *app, enum decode_kind kind,
                      const char *name, char *error, size_t cap) {
    if (app->tab == TAB_DECODE && app->decode == kind && !app->cal.open &&
        !app->set.open)
        return 1;
    snprintf(error, cap, "the %s view is not the screen that is up", name);
    return 0;
}

static int view_has_receiver(const struct app *app, enum decode_kind kind,
                             const char *name, char *error, size_t cap) {
    if (!view_is_up(app, kind, name, error, cap))
        return 0;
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

int command_tune(struct app *app, hertz hz, char *error, size_t cap) {
    /* A cell being read has the wide rate, and nobody can be told to stop it. */
    if (!lte_scan_session_running(&app->lte.scan))
        lte_sib1_give_back(app);
    /* Or the next step of whatever it is would take it away again. */
    if (receiver_busy(app)) {
        snprintf(error, cap, "a scan, a sweep or a calibration is moving the "
                             "receiver; stop it first");
        return -1;
    }
    return retune_receiver(app, hz, app->applied.ppm) < 0
               ? refused(app, error, cap) : 0;
}

int decode_fm_tune(struct app *app, hertz hz, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_FM, "FM", error, cap))
        return -1;
    if (!fm_typed_in_range((double)hz)) {
        snprintf(error, cap, "FM takes a frequency from %.0f to %.0f MHz",
                 FM_TYPED_LOWER_HZ / 1e6, FM_TYPED_UPPER_HZ / 1e6);
        return -1;
    }
    /* Asking for a station ends the walk, which would otherwise tune away
       from it on its next step. */
    fm_scan_stop(app);
    return fm_tune(app, (double)hz) < 0 ? refused(app, error, cap) : 0;
}

int decode_fm_scan(struct app *app, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_FM, "FM", error, cap))
        return -1;
    if (fm_scan_begin(app) < 0) {
        snprintf(error, cap, "%s", app->fm.scan.status);
        return -1;
    }
    return 0;
}

int decode_srd_tune(struct app *app, hertz hz, char *error, size_t cap) {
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

int decode_gsm_scan(struct app *app, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_GSM, "GSM", error, cap))
        return -1;
    if (app->bandscan.walk.running)
        return 0;
    return gsm_scan_begin(app) < 0 ? refused(app, error, cap) : 0;
}

/* No channel can be chosen while they are being measured. */
static int gsm_is_scanning(const struct app *app, char *error, size_t cap) {
    if (!app->bandscan.walk.running)
        return 0;
    snprintf(error, cap, "a channel scan is running; stop it first");
    return 1;
}

int decode_gsm_back(struct app *app, char *error, size_t cap) {
    if (!view_is_up(app, DECODE_GSM, "GSM", error, cap) ||
        gsm_is_scanning(app, error, cap))
        return -1;
    gsm_back_to_scan(app);
    return 0;
}

int decode_gsm_select(struct app *app, int arfcn, char *error, size_t cap) {
    if (!view_is_up(app, DECODE_GSM, "GSM", error, cap) ||
        gsm_is_scanning(app, error, cap))
        return -1;
    gsm_tune_selected(app, arfcn);
    return 0;
}

int decode_lte_scan(struct app *app, double now, char *error, size_t cap) {
    int bands[LTE_BANDS_MAX];

    if (!view_has_receiver(app, DECODE_LTE, "LTE", error, cap))
        return -1;
    if (view_lte_bands(app, bands) <= 0) {
        snprintf(error, cap, "this receiver reaches no LTE band");
        return -1;
    }
    if (scan_start(app, LTE_SCAN_FOR_OPERATORS, now) < 0) {
        snprintf(error, cap, "%s", app->lte.scan.problem);
        return -1;
    }
    return 0;
}

int decode_lte_band(struct app *app, int number, char *error, size_t cap) {
    int bands[LTE_BANDS_MAX];
    int count, i;

    if (!view_has_receiver(app, DECODE_LTE, "LTE", error, cap))
        return -1;
    count = view_lte_bands(app, bands);
    for (i = 0; i < count; i++)
        if (bands[i] == number) {
            lte_choose_band(app, i);
            return 0;
        }
    snprintf(error, cap, "this receiver does not reach LTE band %d", number);
    return -1;
}

int decode_lte_read_again(struct app *app, char *error, size_t cap) {
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);

    if (!view_is_up(app, DECODE_LTE, "LTE", error, cap))
        return -1;
    if (lte_scan_session_running(&app->lte.scan)) {
        snprintf(error, cap, "a band scan is running; stop it first");
        return -1;
    }
    if (!cell) {
        lte_sib1_session_status(&app->lte.sib1, error, cap);
        if (!error[0])
            snprintf(error, cap, "no cell here has said how wide it is yet");
        return -1;
    }
    if (acquisition_recording_status(&app->acq, NULL, NULL, 0)) {
        snprintf(error, cap, "a recording is running, and this moves the "
                             "receiver");
        return -1;
    }
    if (lte_sib1_cell_open(cell)) {
        snprintf(error, cap, "this cell is already being read");
        return -1;
    }
    lte_sib1_session_again(&app->lte.sib1);
    return 0;
}

int decode_lte_select(struct app *app, int row, char *error, size_t cap) {
    if (!view_is_up(app, DECODE_LTE, "LTE", error, cap))
        return -1;
    if (lte_scan_session_running(&app->lte.scan)) {
        snprintf(error, cap, "a band scan is running; stop it first");
        return -1;
    }
    scan_select(app, row);
    return 0;
}

int decode_lte_cell(struct app *app, int pci, char *error, size_t cap) {
    const struct lte_session *s = &app->lte.session;
    int i;

    if (!view_is_up(app, DECODE_LTE, "LTE", error, cap))
        return -1;
    if (lte_scan_session_running(&app->lte.scan)) {
        snprintf(error, cap, "a band scan is running; stop it first");
        return -1;
    }
    for (i = 0; i < s->carrier_count && s->carrier[i].pci != pci; i++)
        ;
    if (pci >= 0 && i == s->carrier_count) {
        snprintf(error, cap, "cell %d is not one of the cells listed here", pci);
        return -1;
    }
    lte_show_cell(app, pci);
    return 0;
}

int decode_nr_scan(struct app *app, char *error, size_t cap) {
    if (!view_is_up(app, DECODE_NR, "5G", error, cap))
        return -1;
    if (nr_scan_begin(app, nr_view_band(app)) < 0) {
        snprintf(error, cap, "%s", app->nr.scan.problem);
        return -1;
    }
    return 0;
}

static int nr_is_scanning(const struct app *app, char *error, size_t cap) {
    if (!nr_scan_running(app))
        return 0;
    snprintf(error, cap, "a band scan is running; stop it first");
    return 1;
}

int decode_nr_band(struct app *app, int number, char *error, size_t cap) {
    int bands[NR_BANDS_MAX];
    int count, i;

    if (!view_has_receiver(app, DECODE_NR, "5G", error, cap) ||
        nr_is_scanning(app, error, cap))
        return -1;
    count = nr_view_bands(app, bands);
    for (i = 0; i < count; i++)
        if (bands[i] == number) {
            app->nr.band = number;
            return 0;
        }
    snprintf(error, cap, "this receiver does not reach 5G band %d", number);
    return -1;
}

int decode_nr_cell(struct app *app, int entry, char *error, size_t cap) {
    if (!view_is_up(app, DECODE_NR, "5G", error, cap))
        return -1;
    if (entry < 0 || entry >= app->nr.scan.list.count) {
        snprintf(error, cap, "there is no cell %d on the list", entry);
        return -1;
    }
    /* It is about a scan, and this is no longer. */
    app->nr.scan.problem[0] = '\0';
    if (nr_show_cell(app, entry) == 0)
        return 0;
    if (!app->nr.scan.problem[0])
        return refused(app, error, cap);
    snprintf(error, cap, "%s", app->nr.scan.problem);
    return -1;
}

int decode_nr_at(struct app *app, hertz hz, double now, char *error,
                 size_t cap) {
    int bands[NR_BANDS_MAX], gscn = 0, count;
    const struct nr_band *band = nr_band_holding((double)hz, &gscn);
    const char *why;

    if (!view_is_up(app, DECODE_LTE, "LTE", error, cap))
        return -1;
    count = nr_view_bands(app, bands);
    why = nr_frequency_refused((double)hz, 0, app->receiver_mode, bands, count);
    if (why[0]) {
        snprintf(error, cap, "%.2f MHz: %s", hz / 1e6, why);
        return -1;
    }
    /* The view it leaves, a scan of its own included, gives the receiver back
       before the other borrows it. The 5G tab's list becomes this one's. */
    show_decode(app, DECODE_NR, now);
    app->nr.band = band->band;
    if (nr_scan_running(app))
        nr_scan_stop(app);
    if (nr_scan_begin_at(app, band, gscn) < 0) {
        snprintf(error, cap, "%s", app->nr.scan.problem);
        return -1;
    }
    return 0;
}

static int wifi_refused(const struct app *app, char *error, size_t cap) {
    if (!app->wifi.problem[0])
        return refused(app, error, cap);
    snprintf(error, cap, "%s", app->wifi.problem);
    return -1;
}

int decode_wifi_scan(struct app *app, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_WIFI, "WiFi", error, cap))
        return -1;
    return wifi_scan_begin(app) < 0 ? wifi_refused(app, error, cap) : 0;
}

static int wifi_cannot_move(struct app *app, char *error, size_t cap) {
    if (!view_has_receiver(app, DECODE_WIFI, "WiFi", error, cap))
        return 1;
    if (!wifi_scan_running(app))
        return 0;
    snprintf(error, cap, "a scan is running; stop it first");
    return 1;
}

int decode_wifi_band(struct app *app, int band, char *error, size_t cap) {
    if (wifi_cannot_move(app, error, cap))
        return -1;
    if (band != WIFI_BAND_24 && band != WIFI_BAND_5) {
        snprintf(error, cap, "WiFi is at 2.4 or 5 GHz");
        return -1;
    }
    return wifi_listen_to_band(app, band) < 0 ? wifi_refused(app, error, cap)
                                              : 0;
}

int decode_wifi_channel(struct app *app, int channel, char *error,
                        size_t cap) {
    int channels[WIFI_CHANNELS_MAX], count, n;

    if (wifi_cannot_move(app, error, cap))
        return -1;
    count = wifi_view_channels(app, channels);
    for (n = 0; n < count && channels[n] != channel; n++)
        ;
    if (n == count) {
        snprintf(error, cap, wifi_channel_known(channel)
                     ? "this receiver does not reach WiFi channel %d"
                     : "WiFi channel %d is not one this program goes to",
                 channel);
        return -1;
    }
    return wifi_listen_to(app, channel) < 0 ? wifi_refused(app, error, cap)
                                            : 0;
}

int decode_wifi_save(struct app *app, char *error, size_t cap) {
    if (!view_is_up(app, DECODE_WIFI, "WiFi", error, cap))
        return -1;
    return wifi_save_log(app, error, cap);
}

void decode_scan_stop(struct app *app) {
    fm_scan_stop(app);
    scan_stop(app);
    nr_view_stop(app);
    wifi_view_stop(app);
    if (app->bandscan.walk.running) {
        gsm_scan_stop(app);
        /* The scan forgot the channel it interrupted. */
        gsm_back_to_scan(app);
    }
}

int decode_record(struct app *app, enum decode_kind kind, double seconds,
                  char *error, size_t cap) {
    char path[ACQUISITION_PATH_MAX];
    const char *name = kind == DECODE_GSM ? "GSM"
                     : kind == DECODE_LTE ? "LTE"
                     : kind == DECODE_SRD ? "SRD" : "ADS-B";
    int started;

    if (!view_is_up(app, kind, name, error, cap))
        return -1;
    /* The receiver is moving, and a recording names one frequency. */
    if (kind == DECODE_GSM && gsm_is_scanning(app, error, cap))
        return -1;
    if (acquisition_recording_status(&app->acq, NULL, path, sizeof(path))) {
        snprintf(error, cap, "already recording to %.100s", path);
        return -1;
    }
    if (receiver_lent_to_recheck(app)) {
        snprintf(error, cap, "%s", RECORD_DRIFT_REFUSAL);
        return -1;
    }
    lte_sib1_give_back(app);
    errno = 0;
    if (kind == DECODE_GSM)
        started = start_record(app);
    else if (kind == DECODE_LTE)
        started = start_capture_record(app, "lte", "lte", 0, 0.0,
                                       ACQUISITION_RECORD_BUTTON_SECONDS);
    else if (kind == DECODE_SRD)
        started = start_capture_record(app, "srd", "srd", 0, 0.0, seconds);
    else
        started = start_capture_record(app, "adsb", "adsb", 0, 0.0,
                                       ACQUISITION_RECORD_BUTTON_SECONDS);
    if (started < 0) {
        snprintf(error, cap, "cannot write the recording: %s",
                 errno ? strerror(errno) : "no reason given");
        return -1;
    }
    return 0;
}

const char *waterfall_technology(const struct app *app) {
    if (app->cal.open || app->set.open)
        return NULL;
    if (app->tab == TAB_SCOPE)
        return "scope";
    return app->tab == TAB_DECODE ? decode_kind_name(app->decode) : NULL;
}

int decode_signal_open(struct app *app, double hz, double age_seconds,
                       char *error, size_t cap) {
    const char *technology = waterfall_technology(app);

    if (!technology) {
        snprintf(error, cap, "no waterfall is up");
        return -1;
    }
    return signal_pick_open(&app->signal, &app->acq.ring, hz, age_seconds,
                            technology, error, cap);
}
