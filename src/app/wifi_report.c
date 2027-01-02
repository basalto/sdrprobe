#include "app/wifi_report.h"

#include <stdio.h>
#include <stdlib.h>

#include "runtime/app.h"
#include "runtime/block_loop.h"
#include "runtime/runtime.h"

static int by_channel(const void *a, const void *b) {
    const struct wifi_known_network *x = *(const void *const *)a;
    const struct wifi_known_network *y = *(const void *const *)b;
    int cx = wifi_network_channel(x), cy = wifi_network_channel(y);

    if (cx != cy)
        return cx < cy ? -1 : 1;
    return (x->level_dbfs < y->level_dbfs) - (x->level_dbfs > y->level_dbfs);
}

/* One that was only spoken to has no level. */
static const char *level_text(float dbfs, int heard, char *out, size_t cap) {
    if (!heard)
        return "--";
    snprintf(out, cap, "%.1f", (double)dbfs);
    return out;
}

/* A name is last, since it may hold anything that prints. */
static void print_networks(const struct wifi_session *s, int names) {
    const struct wifi_known_network *list[WIFI_NETWORKS_MAX];
    int count = wifi_session_networks(s), n;

    printf("# network <channel> <width_mhz> <security> <level_dbfs> "
           "frames <n> <named|hidden|undescribed>%s\n",
           names ? " <address> [name]" : "");
    for (n = 0; n < count; n++)
        list[n] = wifi_session_network(s, n);
    qsort(list, (size_t)count, sizeof(list[0]), by_channel);
    for (n = 0; n < count; n++) {
        const struct wifi_known_network *k = list[n];
        char address[18], name[WIFI_NAME_TEXT_MAX], level[16];

        printf("network %d %d \"%s\" %s frames %u %s",
               wifi_network_channel(k), k->described ? k->says.width_mhz : 0,
               wifi_security_name(k->says.security),
               level_text(k->level_dbfs, k->frames > 0, level, sizeof(level)),
               k->frames,
               !k->described ? "undescribed"
                             : k->says.name_length ? "named" : "hidden");
        if (names) {
            wifi_address_text(k->address, address);
            wifi_name_text(k->says.name, k->says.name_length, name,
                           sizeof(name));
            printf(" %s %s", address, name);
        }
        printf("\n");
    }
}

static void print_devices(const struct wifi_session *s, int names) {
    int count = wifi_session_devices(s), made_up = 0, asking = 0, n, k;

    if (names)
        printf("# device <address> <fixed|random> <level_dbfs> sent <n> "
               "received <n>, and an asked line for each name it asked for\n");
    for (n = 0; n < count; n++) {
        const struct wifi_known_device *d = wifi_session_device(s, n);
        int random = wifi_address_random(d->address);
        char address[18], name[WIFI_NAME_TEXT_MAX], level[16];

        made_up += random;
        asking += d->asked_count > 0;
        if (!names)
            continue;
        wifi_address_text(d->address, address);
        printf("device %s %s %s sent %u received %u\n", address,
               random ? "random" : "fixed",
               level_text(d->level_dbfs, d->frames > 0, level, sizeof(level)),
               d->frames, d->sent_to);
        for (k = 0; k < d->asked_count; k++) {
            wifi_name_text(d->asked[k], d->asked_length[k], name,
                           sizeof(name));
            printf("asked %s %s\n", address, name);
        }
    }
    printf("devices %d random %d asking-by-name %d\n", count, made_up, asking);
}

static void print_report(const struct app *app) {
    const struct wifi_session *s = app->wifi.session;
    int names = app->options.wifi_names, n;
    struct wifi_totals t;
    double all;

    wifi_session_totals(s, &t);
    print_networks(s, names);
    print_devices(s, names);
    printf("frames read %llu failed %llu unread %llu preambles %llu "
           "opened %llu\n",
           (unsigned long long)t.funnel.read,
           (unsigned long long)t.funnel.failed,
           (unsigned long long)t.funnel.unread,
           (unsigned long long)t.funnel.preambles,
           (unsigned long long)t.funnel.opened);
    for (n = 0; n < WIFI_KIND_COUNT; n++)
        if (t.kinds[n])
            printf("kind %d \"%s\"\n", t.kinds[n],
                   wifi_kind_name((enum wifi_kind)n));
    all = t.heard_seconds + t.skipped_seconds;
    printf("air heard %.2f skipped %.2f share %.1f%% gaps %llu networks %d%s "
           "devices %d%s\n",
           t.heard_seconds, t.skipped_seconds,
           all > 0.0 ? 100.0 * t.skipped_seconds / all : 0.0,
           (unsigned long long)t.gaps,
           wifi_session_networks(s), t.dropped_networks ? "+" : "",
           wifi_session_devices(s), t.dropped_devices ? "+" : "");
}

/* Of the last seconds on the channel the receiver ends on. */
static void print_use(const struct app *app) {
    struct wifi_totals t;
    int n;

    wifi_session_totals(app->wifi.session, &t);
    if (t.share[0] < 0.0f)
        return;
    for (n = 0; n < WIFI_SHARE_COUNT; n++)
        printf("use %.1f%% \"%s\"\n", (double)t.share[n] * 100.0,
               wifi_share_name((enum wifi_share)n));
}

static int finish(struct app *app, enum block_loop_end end, const char *why) {
    if (end == BLOCK_LOOP_STOPPED)
        fprintf(stderr, "Stopped before the end.\n");
    if (why[0])
        fprintf(stderr, "%s\n", why);
    fflush(stdout);
    return stop_acquisition(app) < 0 || why[0] || end == BLOCK_LOOP_FAILED
               ? -1 : 0;
}

static enum block_next scan_step(struct app *app, const struct block_turn *turn,
                                 void *run) {
    (void)turn;
    (void)run;
    if (!wifi_scan_running(app))
        return BLOCK_DONE;
    return wifi_scan_step(app) ? BLOCK_AGAIN : BLOCK_WAIT;
}

int wifi_scan_report(struct app *app) {
    const struct wifi_scan_session *scan = &app->wifi.scan;
    enum block_loop_end end;
    int result;

    /* The scan is of the band of the channel it would go back to. */
    app->wifi.channel =
        wifi_band_opens_on((enum wifi_band)app->options.wifi_scan);
    if (wifi_scan_begin(app) < 0) {
        result = finish(app, BLOCK_LOOP_DONE, app->wifi.problem);
        wifi_free(app);
        return result;
    }
    fprintf(stderr, "Listening to %d WiFi channels at %s.\n", scan->count,
            wifi_band_name(wifi_channel_band(app->wifi.channel)));
    /* Unprocessed: the samples come from the ring. */
    end = block_loop(app, 0, scan_step, NULL);
    wifi_scan_stop(app);
    print_report(app);
    printf("wifi-scan band %s channels %d of %d\n",
           app->options.wifi_scan == WIFI_BAND_5 ? "5" : "2.4", scan->done,
           scan->count);
    result = finish(app, end, scan->problem);
    wifi_free(app);
    return result;
}

static enum block_next decode_step(struct app *app,
                                   const struct block_turn *turn, void *run) {
    const double *until = run;

    if (*until > 0.0 && turn->now >= *until)
        return BLOCK_DONE;
    return update_wifi(app) ? BLOCK_AGAIN : BLOCK_WAIT;
}

int wifi_decode_report(struct app *app) {
    double until = app->options.duration_seconds;
    enum block_loop_end end;
    int channel = wifi_channel_of(app->options.frequency), result;

    if (wifi_listen_to(app, channel ? channel : wifi_band_opens_on(WIFI_BAND_24)) < 0) {
        result = finish(app, BLOCK_LOOP_DONE, app->wifi.problem);
        wifi_free(app);
        return result;
    }
    fprintf(stderr, "Listening to WiFi channel %d.\n", app->wifi.on);
    if (until > 0.0)
        until += monotonic_seconds();
    end = block_loop(app, 0, decode_step, &until);
    print_report(app);
    print_use(app);
    printf("wifi channel %d\n", app->wifi.on);
    result = finish(app, end == BLOCK_LOOP_STOPPED ? BLOCK_LOOP_DONE : end, "");
    wifi_free(app);
    return result;
}
