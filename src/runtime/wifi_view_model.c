#include "model/wifi_view_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ago(double now, double last) {
    return now > last ? (int)(now - last) : 0;
}

/* One of 11.0 Mb/s is 11, and one of 5.5 is not 5. */
static void rate_text(int kbps, char *out, size_t cap) {
    snprintf(out, cap, "%g", kbps / 1000.0);
}

static void facts(const struct wifi_known_network *k,
                  char fact[WIFI_FACT_COUNT][WIFI_VIEW_TEXT]) {
    const struct wifi_network *says = &k->says;
    char slow[16], fast[16];
    int n;

    for (n = 0; n < WIFI_FACT_COUNT; n++)
        snprintf(fact[n], WIFI_VIEW_TEXT, "--");
    snprintf(fact[WIFI_FACT_FRAMES], WIFI_VIEW_TEXT, "%u", k->frames);
    if (!k->described)
        return;
    snprintf(fact[WIFI_FACT_WIDTH], WIFI_VIEW_TEXT, "%d MHz", says->width_mhz);
    if (says->interval > 0)
        snprintf(fact[WIFI_FACT_BEACON], WIFI_VIEW_TEXT, "%.0f ms",
                 says->interval * 1.024);
    if (says->fastest_kbps > 0) {
        rate_text(says->slowest_kbps, slow, sizeof(slow));
        rate_text(says->fastest_kbps, fast, sizeof(fast));
        snprintf(fact[WIFI_FACT_RATES], WIFI_VIEW_TEXT, "%s to %s Mb/s", slow,
                 fast);
    }
    if (says->country[0])
        snprintf(fact[WIFI_FACT_COUNTRY], WIFI_VIEW_TEXT, "%s", says->country);
    if (says->stations >= 0)
        snprintf(fact[WIFI_FACT_STATIONS], WIFI_VIEW_TEXT, "%d",
                 says->stations);
    if (says->load_percent >= 0)
        snprintf(fact[WIFI_FACT_LOAD], WIFI_VIEW_TEXT, "%d%%",
                 says->load_percent);
}

static void network_name(const struct wifi_known_network *k, char *out,
                         size_t cap) {
    if (!k->described)
        snprintf(out, cap, "no beacon heard");
    else if (!k->says.name_length)
        snprintf(out, cap, "hidden");
    else
        wifi_name_text(k->says.name, k->says.name_length, out, cap);
}

/* By channel and then by name, which do not move about as levels do. */
static int in_order(const void *a, const void *b) {
    const struct wifi_view_network *x = a, *y = b;
    int order;

    if (x->channel != y->channel)
        return x->channel < y->channel ? -1 : 1;
    if (x->named != y->named)
        return y->named - x->named;
    order = strcmp(x->name, y->name);
    return order ? order : strcmp(x->address, y->address);
}

static int row_of(const struct wifi_view_model *out, const uint8_t *address) {
    char text[18];
    int n;

    wifi_address_text(address, text);
    for (n = 0; n < out->network_count; n++)
        if (!strcmp(out->network[n].address, text))
            return n;
    return -1;
}

static void tables(const struct wifi_session *s, double now,
                   struct wifi_view_model *out) {
    int n, k;

    out->network_count = wifi_session_networks(s);
    for (n = 0; n < out->network_count; n++) {
        const struct wifi_known_network *from = wifi_session_network(s, n);
        struct wifi_view_network *to = &out->network[n];

        wifi_address_text(from->address, to->address);
        network_name(from, to->name, sizeof(to->name));
        to->named = from->described && from->says.name_length > 0;
        to->channel = wifi_network_channel(from);
        to->security = from->described
                           ? wifi_security_name(from->says.security) : "--";
        to->has_level = from->frames > 0;
        to->level_dbfs = from->level_dbfs;
        to->seconds_ago = ago(now, from->last);
        facts(from, to->fact);
    }
    qsort(out->network, (size_t)out->network_count, sizeof(out->network[0]),
          in_order);

    out->device_count = wifi_session_devices(s);
    for (n = 0; n < out->device_count; n++) {
        const struct wifi_known_device *from = wifi_session_device(s, n);
        struct wifi_view_device *to = &out->device[n];

        wifi_address_text(from->address, to->address);
        to->random = wifi_address_random(from->address);
        to->network = from->has_network ? row_of(out, from->network) : -1;
        to->frames = from->frames;
        to->sent_to = from->sent_to;
        to->has_level = from->frames > 0;
        to->level_dbfs = from->level_dbfs;
        to->seconds_ago = ago(now, from->last);
        to->asked_count = from->asked_count;
        for (k = 0; k < from->asked_count; k++)
            wifi_name_text(from->asked[k], from->asked_length[k],
                           to->asked[k], sizeof(to->asked[k]));
    }
}

static void say_where(const struct wifi_view_context *c,
                      const struct wifi_totals *t,
                      struct wifi_view_model *out) {
    const struct wifi_scan_session *scan = c->scan;
    double all = t->heard_seconds + t->skipped_seconds;
    char *note = out->note;
    size_t cap = sizeof(out->note), used;

    out->warning = 1;
    if (out->scanning) {
        snprintf(note, cap, "Scanning: channel %d, %d of %d done.",
                 scan->channels[scan->index < scan->count ? scan->index : 0],
                 scan->done, scan->count);
        return;
    }
    if (c->problem[0]) {
        snprintf(note, cap, "%s", c->problem);
        return;
    }
    if (!c->listening) {
        snprintf(note, cap, "Not listening.");
        return;
    }
    if (c->elsewhere) {
        snprintf(note, cap, "The receiver was moved off channel %d. Pick a "
                            "channel to listen again.", c->channel);
        return;
    }
    if (c->starved) {
        snprintf(note, cap, "No samples are coming from the receiver.");
        return;
    }
    out->warning = 0;
    snprintf(note, cap, "Listening to channel %d, %.0f MHz.", c->on,
             wifi_channel_hz(c->on) / 1e6);
    used = strlen(note);
    if (t->skipped_seconds > 0.0) {
        /* Time that nobody listened to is not quiet air. */
        snprintf(note + used, cap - used, " %.1f%% of the time was passed by, "
                 "because this computer could not keep up.",
                 100.0 * t->skipped_seconds / all);
        out->warning = 1;
    } else if (scan->problem[0]) {
        snprintf(note + used, cap - used, " %.150s", scan->problem);
        out->warning = 1;
    } else if (scan->count) {
        snprintf(note + used, cap - used, " The last scan heard %d of %d "
                 "channels%s.", scan->done, scan->count,
                 scan->stopped ? " and was stopped" : "");
    }
}

static void say_look(const struct wifi_look *look,
                     struct wifi_view_model *out) {
    char rate[16];

    if (!look)
        return;
    rate_text(look->rate_kbps, rate, sizeof(rate));
    snprintf(out->look, sizeof(out->look),
             "802.11%s at %s Mb/s, %.0f dB over the noise, %+.1f kHz off",
             wifi_format_name(look->format), rate, (double)look->snr_db,
             look->offset_hz / 1e3);
    out->points = look->trace.points;
    memcpy(out->point_i, look->trace.point_i,
           (size_t)out->points * sizeof(float));
    memcpy(out->point_q, look->trace.point_q,
           (size_t)out->points * sizeof(float));
    out->carriers = look->trace.carriers;
    memcpy(out->channel_db, look->trace.channel_db,
           (size_t)out->carriers * sizeof(float));
}

void wifi_view_model_build(const struct wifi_session *s,
                           const struct wifi_view_context *c,
                           struct wifi_view_model *out) {
    struct wifi_totals t;
    double busy = 0.0;
    int n;

    memset(out, 0, sizeof(*out));
    memset(&t, 0, sizeof(t));
    out->scanning = wifi_scan_on(c->scan);
    /* A problem may be a channel's, so another can still be tried. */
    out->can_move = c->receiver_mode && c->channel_count > 0 && !out->scanning;
    out->channel = out->scanning ? c->on : c->channel;
    out->channel_count = c->channel_count;
    memcpy(out->channels, c->channels, sizeof(out->channels));
    out->band = c->band;
    out->band_count = c->band_count;
    memcpy(out->bands, c->bands, sizeof(out->bands));
    snprintf(out->notice, sizeof(out->notice), "%s", c->notice);
    if (s) {
        wifi_session_totals(s, &t);
        tables(s, c->now, out);
        out->can_save = wifi_session_logged(s) > 0;
        out->funnel = t.funnel;
        say_look(wifi_session_look(s), out);
    }
    say_where(c, &t, out);
    if (t.dropped_networks || t.dropped_devices)
        snprintf(out->full, sizeof(out->full),
                 "The tables are full: %llu networks and %llu devices not "
                 "heard for longest were dropped.",
                 (unsigned long long)t.dropped_networks,
                 (unsigned long long)t.dropped_devices);

    out->have_use = s && t.share[0] >= 0.0f;
    for (n = 0; out->have_use && n < WIFI_SHARE_COUNT; n++) {
        out->percent[n] = 100.0f * t.share[n];
        busy += (double)out->percent[n];
    }
    if (out->have_use)
        snprintf(out->use, sizeof(out->use), "Channel %d is busy %.0f%% of "
                 "the time", c->on, fmin(busy, 100.0));
    else
        snprintf(out->use, sizeof(out->use), "Nothing heard yet");
}

static void address_of(const struct wifi_frame *f, int which, char out[18]) {
    static const uint8_t all[WIFI_ADDRESS_OCTETS] = { 255, 255, 255,
                                                      255, 255, 255 };

    if (which < 0)
        return;
    if (!memcmp(f->address[which], all, sizeof(all)))
        snprintf(out, 18, "everyone");
    else
        wifi_address_text(f->address[which], out);
}

static void row(const struct wifi_session *s, const struct wifi_log_entry *e,
                struct wifi_view_row *out) {
    const struct wifi_known_network *k = NULL;

    out->at = e->at;
    out->length = e->length;
    out->level_dbfs = e->level_dbfs;
    out->channel = e->channel;
    if (!e->believed) {
        out->kind = "header not read";
        snprintf(out->rate, sizeof(out->rate), "802.11%s, %u us",
                 wifi_format_name(e->format), e->air_us);
        return;
    }
    snprintf(out->rate, sizeof(out->rate), "%g Mb/s", e->rate_kbps / 1000.0);
    out->kind = wifi_kind_name(e->frame.kind);
    address_of(&e->frame, e->frame.from, out->from);
    address_of(&e->frame, e->frame.to, out->to);
    if (e->frame.has_details) {
        wifi_name_text(e->frame.details.name, e->frame.details.name_length,
                       out->name, sizeof(out->name));
    } else if (e->frame.asks_name) {
        wifi_name_text(e->frame.asked, e->frame.asked_length, out->name,
                       sizeof(out->name));
    } else if (e->frame.network >= 0) {
        k = wifi_session_find(s, e->frame.address[e->frame.network]);
        if (k)
            wifi_name_text(k->says.name, k->says.name_length, out->name,
                           sizeof(out->name));
    }
}

/* Longer ago than this the last message was to a page that has gone. */
#define SAME_PAGE_SECONDS 2.0

void wifi_log_view_build(const struct wifi_session *s, double now,
                         struct wifi_log_view *v) {
    uint64_t before = v->logged;
    struct wifi_totals t;
    int n;

    v->count = 0;
    if (!s) {
        v->logged = 0;
        snprintf(v->note, sizeof(v->note), "No frame yet.");
        return;
    }
    wifi_session_totals(s, &t);
    if (now - v->built > SAME_PAGE_SECONDS || t.logged < before)
        v->passed_by = 0;
    else if (t.logged - before > WIFI_VIEW_ROWS)
        v->passed_by += t.logged - before - WIFI_VIEW_ROWS;
    v->built = now;
    v->logged = t.logged;
    v->count = wifi_session_logged(s);
    if (v->count > WIFI_VIEW_ROWS)
        v->count = WIFI_VIEW_ROWS;
    memset(v->row, 0, sizeof(v->row));
    for (n = 0; n < v->count; n++) {
        v->row[n].number = t.logged - (uint64_t)n;
        row(s, wifi_session_entry(s, n), &v->row[n]);
    }
    if (!t.logged)
        snprintf(v->note, sizeof(v->note), "No frame yet.");
    else if (v->passed_by)
        snprintf(v->note, sizeof(v->note), "%llu frames. %llu came faster "
                 "than they can be listed and are left out here.",
                 (unsigned long long)t.logged,
                 (unsigned long long)v->passed_by);
    else
        snprintf(v->note, sizeof(v->note), "%llu frames.",
                 (unsigned long long)t.logged);
}
