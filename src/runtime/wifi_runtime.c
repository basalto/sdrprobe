#define _POSIX_C_SOURCE 200809L

/*
 * The WiFi view's hands: the receiver at 20 MS/s on one channel, its samples
 * to the session, and the walk along the channels.
 *
 * No name and no address goes from here to the debug log (docs/adr/0033-*).
 */

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "core/capture_sidecar.h"
#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"
#include "model/wifi_view_model.h"
#include "runtime/wifi_listen.h"
#include "tech/wifi_pcap.h"

#define STARVED_SECONDS 3.0

const char *wifi_refusal(const struct app *app, char *out, size_t cap) {
    const struct device_profile *d = &app->device;
    struct capture_sidecar said;

    out[0] = '\0';
    if (app->receiver_mode) {
        if (d->rate_max_hz < WIFI_RATE_HZ)
            snprintf(out, cap, "WiFi takes 20 MS/s, and this receiver gives "
                               "%.2f at most.", d->rate_max_hz / 1e6);
        else if (!wifi_view_channels(app, NULL))
            snprintf(out, cap, "This receiver does not reach the WiFi "
                               "channels.");
        return out;
    }
    if (app->applied.sample_rate_hz != WIFI_RATE_HZ)
        snprintf(out, cap, "WiFi takes 20 MS/s, and this capture is played at "
                           "%.3f.", app->applied.sample_rate_hz / 1e6);
    else if (app->options.file_path &&
             capture_sidecar_read(app->options.file_path, &said) == 0 &&
             said.sample_rate_hz > 0 && said.sample_rate_hz != WIFI_RATE_HZ)
        snprintf(out, cap, "WiFi takes 20 MS/s, and this capture was recorded "
                           "at %.3f.", said.sample_rate_hz / 1e6);
    else if (!wifi_channel_of(app->applied.frequency_hz))
        snprintf(out, cap, "%.3f MHz is not the middle of a WiFi channel.",
                 app->applied.frequency_hz / 1e6);
    return out;
}

int wifi_view_channels(const struct app *app, int *out) {
    const struct device_profile *d = &app->device;
    int n, count = 0;

    for (n = 0; n < wifi_channel_count(); n++) {
        double hz = wifi_channel_hz(wifi_channel_at(n));

        if (!app->receiver_mode
                ? wifi_channel_of(app->applied.frequency_hz) !=
                      wifi_channel_at(n)
                : hz < d->tune_lower_hz || hz > d->tune_upper_hz)
            continue;
        if (out)
            out[count] = wifi_channel_at(n);
        count++;
    }
    return count;
}

int wifi_band_channels(const struct app *app, enum wifi_band band, int *out) {
    int all[WIFI_CHANNELS_MAX], n, count = 0;
    int reached = wifi_view_channels(app, all);

    for (n = 0; n < reached; n++) {
        if (wifi_channel_band(all[n]) != band)
            continue;
        if (out)
            out[count] = all[n];
        count++;
    }
    return count;
}

int wifi_listening(const struct app *app) {
    return app->wifi.listening;
}

int wifi_scan_running(const struct app *app) {
    return wifi_scan_on(&app->wifi.scan);
}

static int make(struct app *app) {
    struct wifi_view *w = &app->wifi;

    if (!w->session)
        w->session = wifi_session_make();
    if (!w->listen)
        w->listen = wifi_listen_make();
    if (w->session && w->listen)
        return 0;
    snprintf(w->problem, sizeof(w->problem), "Out of memory.");
    return -1;
}

void wifi_free(struct app *app) {
    wifi_session_free(app->wifi.session);
    wifi_listen_free(app->wifi.listen);
    app->wifi.session = NULL;
    app->wifi.listen = NULL;
}

/* Go to a channel and hear it from here on. `problem` says why not. */
static int tune(struct app *app, int channel) {
    struct wifi_view *w = &app->wifi;
    double now;

    if (receiver_tune_held(app, &w->lease_token,
                           hertz_of(wifi_channel_hz(channel)),
                           WIFI_RATE_HZ) < 0) {
        snprintf(w->problem, sizeof(w->problem),
                 "Could not tune channel %d at 20 MS/s: %.120s", channel,
                 app->receiver_error);
        return -1;
    }
    now = monotonic_seconds();
    wifi_session_tuned(w->session, channel, app->device.full_scale);
    wifi_listen_restart(w->listen);
    w->on = channel;
    w->elsewhere = 0;
    w->last_samples = now;
    w->listening = 1;
    return 0;
}

int wifi_listen_to(struct app *app, int channel) {
    struct wifi_view *w = &app->wifi;
    int before = w->listening;

    w->problem[0] = '\0';
    if (wifi_refusal(app, w->problem, sizeof(w->problem))[0] || make(app) < 0)
        return -1;
    if (!app->receiver_mode)
        channel = wifi_channel_of(app->applied.frequency_hz);
    w->listening = 0;
    if (tune(app, channel) < 0) {
        /* A refusal leaves the receiver where it was. */
        w->listening = before;
        return -1;
    }
    w->channel = channel;
    if (wifi_channel_band(channel) == WIFI_BAND_5)
        w->channel_5 = channel;
    else
        w->channel_24 = channel;
    debug_log_write("wifi", "listening to channel %d", channel);
    return 0;
}

/* Its channels, or 0 with `problem` saying that there are none. */
static int channels_or_why(struct app *app, enum wifi_band band, int *out) {
    int count = wifi_band_channels(app, band, out);

    if (!count)
        snprintf(app->wifi.problem, sizeof(app->wifi.problem),
                 "This receiver does not reach WiFi at %s.",
                 wifi_band_name(band));
    return count;
}

int wifi_listen_to_band(struct app *app, enum wifi_band band) {
    struct wifi_view *w = &app->wifi;
    int channels[WIFI_CHANNELS_MAX], channel;

    if (!channels_or_why(app, band, channels))
        return -1;
    if (w->channel && wifi_channel_band(w->channel) == band)
        channel = w->channel;
    else if (band == WIFI_BAND_5)
        channel = w->channel_5 ? w->channel_5 : channels[0];
    else
        channel = w->channel_24 ? w->channel_24 : WIFI_VIEW_CHANNEL;
    return wifi_listen_to(app, channel);
}

static void log_totals(const struct app *app) {
    struct wifi_totals t;

    if (!app->wifi.session || !debug_log_active())
        return;
    wifi_session_totals(app->wifi.session, &t);
    debug_log_write("wifi", "heard %.1f s, skipped %.1f, gaps %llu, read %llu, "
                    "failed %llu, unread %llu, networks %d, devices %d",
                    t.heard_seconds, t.skipped_seconds,
                    (unsigned long long)t.gaps,
                    (unsigned long long)t.funnel.read,
                    (unsigned long long)t.funnel.failed,
                    (unsigned long long)t.funnel.unread,
                    wifi_session_networks(app->wifi.session),
                    wifi_session_devices(app->wifi.session));
}

/* ---- The walk ---- */

int wifi_scan_begin(struct app *app) {
    struct wifi_view *w = &app->wifi;
    int channels[WIFI_CHANNELS_MAX], count;

    if (wifi_scan_running(app))
        return 0;
    w->problem[0] = '\0';
    if (!app->receiver_mode) {
        snprintf(w->problem, sizeof(w->problem),
                 "A capture holds one channel; a scan needs a receiver.");
        return -1;
    }
    if (wifi_refusal(app, w->problem, sizeof(w->problem))[0] || make(app) < 0)
        return -1;
    count = channels_or_why(app, wifi_channel_band(w->channel), channels);
    if (wifi_scan_start(&w->scan, channels, count) < 0)
        return -1;
    debug_log_write("wifi-scan", "begin, %d channels at %s", count,
                    wifi_band_name(wifi_channel_band(w->channel)));
    return 0;
}

static void scan_over(struct app *app) {
    const struct wifi_scan_session *scan = &app->wifi.scan;

    debug_log_write("wifi-scan", "end, %d of %d channels%s%s", scan->done,
                    scan->count, scan->stopped ? ", stopped" : "",
                    scan->problem[0] ? ", failed" : "");
    log_totals(app);
}

void wifi_scan_stop(struct app *app) {
    if (!wifi_scan_running(app))
        return;
    wifi_scan_end(&app->wifi.scan);
    scan_over(app);
}

/* Go where the walk wants to be. */
static void scan_go(struct app *app) {
    struct wifi_scan_session *scan = &app->wifi.scan;
    int channel = wifi_scan_wants(scan);

    if (!channel)
        return;
    if (tune(app, channel) < 0) {
        wifi_scan_refused(scan, app->wifi.problem);
        app->wifi.problem[0] = '\0';
        return;
    }
    wifi_scan_arrived(scan, monotonic_seconds());
}

/* Returns how many pairs were heard. */
static size_t hear(struct app *app) {
    struct wifi_view *w = &app->wifi;
    /* A recording that plays for a page goes at the page's pace and one that a
       script reads waits. */
    int live = app->receiver_mode || app->acq.capture_loop;
    double now = monotonic_seconds();
    size_t got = wifi_listen_step(w->listen, &app->acq.ring, &app->device,
                                  w->session, live, now);

    if (got)
        w->last_samples = now;
    return got;
}

size_t wifi_scan_step(struct app *app) {
    struct wifi_scan_session *scan = &app->wifi.scan;
    size_t got = 0;

    if (!wifi_scan_running(app))
        return 0;
    if (scan->phase == WIFI_SCAN_LISTENING &&
        receiver_moved(app, &app->wifi.lease_token)) {
        wifi_scan_refused(scan, "The scan ended because the receiver was "
                                "moved.");
    } else if (scan->phase == WIFI_SCAN_LISTENING) {
        got = hear(app);
        wifi_scan_heard(scan, got, monotonic_seconds());
    }
    scan_go(app);
    if (!wifi_scan_running(app))
        scan_over(app);
    return got;
}

/* ---- The file ---- */

int wifi_save_log(struct app *app, char *error, size_t cap) {
    const struct wifi_session *s = app->wifi.session;
    /* The log is on the clock that only goes forward. */
    double wall = (double)time(NULL) - monotonic_seconds();
    uint8_t octets[WIFI_PCAP_RECORD_MAX];
    char path[64], stamp[32];
    time_t now = time(NULL);
    struct tm local;
    size_t length;
    int back, saved = 0, left_out = 0, fd, bad;
    FILE *f;

    for (back = s ? wifi_session_logged(s) - 1 : -1; back >= 0; back--)
        if (wifi_session_entry(s, back)->believed)
            break;
    if (back < 0) {
        snprintf(error, cap, "there is no frame to save yet");
        return -1;
    }
    mkdir("captures", 0755);
    localtime_r(&now, &local);
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
    snprintf(path, sizeof(path), "captures/wifi_%s.pcap", stamp);
    /* It names other people's devices, so nobody else may read it. */
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    f = fd < 0 ? NULL : fdopen(fd, "wb");
    if (!f) {
        snprintf(error, cap, "cannot write %s: %s", path, strerror(errno));
        if (fd >= 0)
            close(fd);
        return -1;
    }
    length = wifi_pcap_begin(octets);
    fwrite(octets, 1, length, f);
    for (back = wifi_session_logged(s) - 1; back >= 0; back--) {
        const struct wifi_log_entry *e = wifi_session_entry(s, back);

        length = wifi_pcap_record(e, e->at + wall, octets);
        fwrite(octets, 1, length, f);
        if (length)
            saved++;
        else
            left_out++;
    }
    bad = ferror(f);
    if (fclose(f) != 0 || bad) {
        snprintf(error, cap, "could not write all of %s", path);
        return -1;
    }
    if (left_out)
        snprintf(app->wifi.notice, sizeof(app->wifi.notice),
                 "Saved %d frames to %s. %d whose header was not read are not "
                 "in it.", saved, path, left_out);
    else
        snprintf(app->wifi.notice, sizeof(app->wifi.notice),
                 "Saved %d frames to %s.", saved, path);
    debug_log_write("wifi", "saved %d frames", saved);
    return 0;
}

/* ---- The view ---- */

void wifi_view_context_from(const struct app *app, double now,
                            struct wifi_view_context *out) {
    const struct wifi_view *w = &app->wifi;

    memset(out, 0, sizeof(*out));
    out->receiver_mode = app->receiver_mode;
    out->listening = w->listening;
    out->channel = w->channel;
    out->on = w->on;
    out->elsewhere = w->elsewhere;
    out->starved = w->starved;
    out->problem = w->problem;
    out->notice = w->notice;
    out->scan = &w->scan;
    out->now = now;
    out->band = wifi_channel_band(w->channel);
    out->channel_count = wifi_band_channels(app, out->band, out->channels);
    if (wifi_band_channels(app, WIFI_BAND_24, NULL))
        out->bands[out->band_count++] = WIFI_BAND_24;
    if (wifi_band_channels(app, WIFI_BAND_5, NULL))
        out->bands[out->band_count++] = WIFI_BAND_5;
}


/* After a scan, back to the channel that was listened to. Where somebody else
   put the receiver is where it stays. */
static void go_back(struct app *app) {
    if (receiver_moved(app, &app->wifi.lease_token)) {
        app->wifi.elsewhere = 1;
        return;
    }
    wifi_listen_to(app, app->wifi.channel);
}

void enter_wifi(struct app *app, double now) {
    struct wifi_view *w = &app->wifi;
    int here = wifi_channel_of(app->applied.frequency_hz);

    (void)now;
    w->notice[0] = '\0';
    if (!w->channel)
        w->channel = here ? here
                     : wifi_band_channels(app, WIFI_BAND_24, NULL)
                         ? WIFI_VIEW_CHANNEL : 36;
    if (wifi_refusal(app, w->problem, sizeof(w->problem))[0])
        return;
    if (receiver_borrow(app, &w->lease_token, wifi_scan_running) < 0) {
        snprintf(w->problem, sizeof(w->problem), "%s", app->receiver_error);
        return;
    }
    wifi_listen_to(app, w->channel);
}

void leave_wifi(struct app *app) {
    wifi_scan_stop(app);
    if (app->wifi.listening)
        log_totals(app);
    app->wifi.listening = 0;
    receiver_return(app, &app->wifi.lease_token);
}

void wifi_view_stop(struct app *app) {
    if (!wifi_scan_running(app))
        return;
    wifi_scan_stop(app);
    go_back(app);
}

static size_t one_turn(struct app *app) {
    struct wifi_view *w = &app->wifi;
    size_t got;

    if (wifi_scan_running(app)) {
        got = wifi_scan_step(app);
        if (!wifi_scan_running(app))
            go_back(app);
        return got;
    }
    if (!w->listening)
        return 0;
    w->elsewhere = receiver_moved(app, &w->lease_token);
    if (w->elsewhere) {
        wifi_listen_restart(w->listen);
        w->last_samples = monotonic_seconds();
        return 0;
    }
    got = hear(app);
    w->starved = monotonic_seconds() - w->last_samples > STARVED_SECONDS;
    return got;
}

size_t update_wifi(struct app *app) {
    return app->wifi.turn_pairs = one_turn(app);
}
