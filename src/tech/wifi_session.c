#include "tech/wifi_session.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tech/wifi_channel.h"

/* The channel's use is over this many of the stream's stretches: 5 s. */
#define USES 50
#define LOOK_SECONDS 0.2

struct wifi_session {
    struct wifi_stream *stream;
    int channel;
    float full_scale;

    /* Where the samples being fed are on the clock. */
    uint64_t clock_pair;
    double clock_seconds;

    struct wifi_known_network networks[WIFI_NETWORKS_MAX];
    int network_count;
    struct wifi_known_device devices[WIFI_DEVICES_MAX];
    int device_count;
    struct wifi_log_entry log[WIFI_LOG_MAX];
    int log_count, log_next;

    /* By kind, of the stretch being filled and the one after it: a frame near
       its end is heard before it is closed. */
    float filling[2][WIFI_SHARE_COUNT];
    /* Which stretch each of the two is of. One that was partly missed is never
       closed, and what was counted for it is not the next one's. */
    uint64_t filling_of[2];
    float used[USES][WIFI_SHARE_COUNT];
    int used_count, used_next;

    uint64_t heard_pairs, skipped_pairs;
    struct wifi_totals totals;

    struct wifi_look look;
    double looked;
    int has_look;
};

struct wifi_session *wifi_session_make(void) {
    struct wifi_session *s = calloc(1, sizeof(*s));

    if (!s)
        return NULL;
    s->full_scale = 1.0f;
    s->stream = wifi_stream_make();
    if (s->stream)
        return s;
    free(s);
    return NULL;
}

void wifi_session_free(struct wifi_session *s) {
    if (!s)
        return;
    wifi_stream_free(s->stream);
    free(s);
}

void wifi_session_tuned(struct wifi_session *s, int channel,
                        float full_scale) {
    s->channel = channel;
    s->full_scale = full_scale > 0.0f ? full_scale : 1.0f;
    s->used_count = s->used_next = 0;
    s->has_look = 0;
    memset(s->filling, 0, sizeof(s->filling));
    wifi_stream_look_for_b(s->stream,
                           wifi_channel_band(channel) == WIFI_BAND_24);
    wifi_stream_reset(s->stream);
}

void wifi_session_skipped(struct wifi_session *s, uint64_t pairs) {
    s->skipped_pairs += pairs;
    memset(s->filling, 0, sizeof(s->filling));
    wifi_stream_reset(s->stream);
}

void wifi_session_gap(struct wifi_session *s) {
    s->totals.gaps++;
    memset(s->filling, 0, sizeof(s->filling));
    wifi_stream_reset(s->stream);
}

/* ---- Who there is ---- */

static int same(const uint8_t *a, const uint8_t *b) {
    return !memcmp(a, b, WIFI_ADDRESS_OCTETS);
}

static int find_network(const struct wifi_session *s, const uint8_t *address) {
    int n;

    for (n = 0; n < s->network_count; n++)
        if (same(s->networks[n].address, address))
            return n;
    return -1;
}

static int find_device(const struct wifi_session *s, const uint8_t *address) {
    int n;

    for (n = 0; n < s->device_count; n++)
        if (same(s->devices[n].address, address))
            return n;
    return -1;
}

/* An access point is not one of its own devices. It can have been taken for
   one by a frame that was sent to it before its first beacon. */
static void not_a_device(struct wifi_session *s, const uint8_t *address) {
    int n = find_device(s, address);

    if (n >= 0)
        s->devices[n] = s->devices[--s->device_count];
}

static struct wifi_known_network *network_for(struct wifi_session *s,
                                              const uint8_t *address) {
    int n = find_network(s, address), k;

    if (n < 0) {
        n = s->network_count;
        if (n < WIFI_NETWORKS_MAX) {
            s->network_count++;
        } else {
            for (k = 0, n = 0; k < WIFI_NETWORKS_MAX; k++)
                if (s->networks[k].last < s->networks[n].last)
                    n = k;
            s->totals.dropped_networks++;
        }
        memset(s->networks + n, 0, sizeof(s->networks[n]));
        memcpy(s->networks[n].address, address, WIFI_ADDRESS_OCTETS);
        s->networks[n].level_dbfs = -INFINITY;
        not_a_device(s, address);
    }
    return s->networks + n;
}

static struct wifi_known_device *device_for(struct wifi_session *s,
                                            const uint8_t *address) {
    int n = find_device(s, address), k;

    if (n < 0) {
        n = s->device_count;
        if (n < WIFI_DEVICES_MAX) {
            s->device_count++;
        } else {
            for (k = 0, n = 0; k < WIFI_DEVICES_MAX; k++)
                if (s->devices[k].last < s->devices[n].last)
                    n = k;
            s->totals.dropped_devices++;
        }
        memset(s->devices + n, 0, sizeof(s->devices[n]));
        memcpy(s->devices[n].address, address, WIFI_ADDRESS_OCTETS);
        s->devices[n].level_dbfs = -INFINITY;
    }
    return s->devices + n;
}

/* A hidden network's beacon has no name, and its answer to a device that knows
   it does. The name stays once it has been said. */
static void describe(struct wifi_known_network *net,
                     const struct wifi_network *says) {
    struct wifi_network before = net->says;
    int had = net->described && before.name_length > 0;

    net->says = *says;
    if (says->hidden && had) {
        memcpy(net->says.name, before.name, sizeof(before.name));
        net->says.name_length = before.name_length;
    } else if (!says->hidden && net->described && before.hidden) {
        net->says.hidden = 1;
    }
    net->described = 1;
}

static void remember_asked(struct wifi_known_device *d,
                           const struct wifi_frame *f) {
    int n;

    for (n = 0; n < d->asked_count; n++)
        if (d->asked_length[n] == f->asked_length &&
            !memcmp(d->asked[n], f->asked, (size_t)f->asked_length))
            return;
    if (d->asked_count == WIFI_ASKED_MAX) {
        memmove(d->asked, d->asked + 1, sizeof(d->asked) - sizeof(d->asked[0]));
        memmove(d->asked_length, d->asked_length + 1, WIFI_ASKED_MAX - 1);
        d->asked_count--;
    }
    memcpy(d->asked[d->asked_count], f->asked, sizeof(f->asked));
    d->asked_length[d->asked_count++] = (uint8_t)f->asked_length;
}

static void note_parties(struct wifi_session *s, const struct wifi_frame *f,
                         double at, float level) {
    const uint8_t *from = f->from >= 0 ? f->address[f->from] : NULL;
    const uint8_t *to = f->to >= 0 ? f->address[f->to] : NULL;
    const uint8_t *ap = f->network >= 0 ? f->address[f->network] : NULL;
    struct wifi_known_device *d;

    /* An RTS marks the sender of a newer one by the group bit. */
    if (from && wifi_address_group(from))
        from = NULL;
    if (to && wifi_address_group(to))
        to = NULL;
    if (ap && wifi_address_group(ap))
        ap = NULL;
    /* A probe request can name a network that it only looks for. */
    if (f->kind == WIFI_KIND_PROBE_REQUEST)
        ap = NULL;
    if (ap) {
        struct wifi_known_network *net = network_for(s, ap);

        if (f->has_details)
            describe(net, &f->details);
        net->last = at;
        net->heard_on = s->channel;
        if (from && same(from, ap)) {
            net->frames++;
            net->level_dbfs = level;
        }
    }
    if (from && find_network(s, from) < 0) {
        d = device_for(s, from);
        d->frames++;
        d->last = at;
        d->level_dbfs = level;
        if (ap) {
            d->has_network = 1;
            memcpy(d->network, ap, WIFI_ADDRESS_OCTETS);
        }
        if (f->asks_name)
            remember_asked(d, f);
    }
    if (to && find_network(s, to) < 0) {
        d = device_for(s, to);
        d->sent_to++;
        d->last = at;
        if (ap) {
            d->has_network = 1;
            memcpy(d->network, ap, WIFI_ADDRESS_OCTETS);
        }
    }
}

/* ---- What was sent ---- */

static enum wifi_share share_of(const struct wifi_log_entry *e) {
    if (!e->believed)
        return e->rate_kbps ? WIFI_SHARE_FAILED : WIFI_SHARE_UNREAD;
    return e->frame.type == 0 ? WIFI_SHARE_MANAGEMENT
           : e->frame.type == 1 ? WIFI_SHARE_CONTROL : WIFI_SHARE_DATA;
}

static int by_place(const void *a, const void *b) {
    const float *x = a, *y = b;

    return (x[0] > y[0]) - (x[0] < y[0]);
}

/* Keep what this frame looked like. Sorted, because points in the order they
   were sent are the frame's contents written another way. */
static void keep_look(struct wifi_session *s, const struct wifi_heard *heard,
                      double at) {
    float points[WIFI_TRACE_POINTS][2];
    struct wifi_look *look = &s->look;
    int n;

    if (!heard->trace || !heard->read ||
        (s->has_look && at - s->looked < LOOK_SECONDS && at >= s->looked))
        return;
    look->format = heard->format;
    look->rate_kbps = heard->rate_kbps;
    look->snr_db = heard->snr_db;
    look->offset_hz = heard->offset_hz;
    look->trace = *heard->trace;
    for (n = 0; n < look->trace.points; n++) {
        points[n][0] = look->trace.point_i[n];
        points[n][1] = look->trace.point_q[n];
    }
    qsort(points, (size_t)look->trace.points, sizeof(points[0]), by_place);
    for (n = 0; n < look->trace.points; n++) {
        look->trace.point_i[n] = points[n][0];
        look->trace.point_q[n] = points[n][1];
    }
    s->has_look = 1;
    s->looked = at;
}

/* Where this stretch is being counted, from nothing when it is a new one. */
static float *stretch_at(struct wifi_session *s, uint64_t at) {
    uint64_t of = at / WIFI_USE_PAIRS;
    int slot = (int)(of & 1);

    if (s->filling_of[slot] != of)
        memset(s->filling[slot], 0, sizeof(s->filling[slot]));
    s->filling_of[slot] = of;
    return s->filling[slot];
}

static void took(void *context, const struct wifi_heard *heard) {
    struct wifi_session *s = context;
    struct wifi_log_entry entry, *e = &entry;
    double at = s->clock_seconds +
                ((double)heard->at - (double)s->clock_pair) / WIFI_RATE_HZ;

    memset(e, 0, sizeof(*e));
    e->at = at;
    e->format = heard->format;
    e->rate_kbps = heard->rate_kbps;
    e->length = heard->length;
    e->air_us = heard->pairs / (WIFI_RATE_HZ / 1000000);
    e->level_dbfs = (float)(10.0 * log10(heard->power /
                                             (s->full_scale * s->full_scale) +
                                         1e-20));
    e->channel = s->channel;
    e->believed = heard->read && !wifi_frame_read(heard->octets, heard->length,
                                                  &e->frame);
    stretch_at(s, heard->at)[share_of(e)] += (float)heard->pairs / WIFI_USE_PAIRS;
    if (!e->believed && e->rate_kbps)
        return;
    if (e->believed) {
        /* The contents of anything that is not for everybody end here. */
        e->kept_length = wifi_frame_kept(&e->frame, heard->length);
        if (e->kept_length > WIFI_KEPT_MAX)
            e->kept_length = WIFI_KEPT_MAX;
        memcpy(e->kept, heard->octets, (size_t)e->kept_length);
        s->totals.kinds[e->frame.kind]++;
        note_parties(s, &e->frame, at, e->level_dbfs);
        keep_look(s, heard, at);
    }
    s->totals.logged++;
    s->log[s->log_next] = entry;
    s->log_next = (s->log_next + 1) % WIFI_LOG_MAX;
    if (s->log_count < WIFI_LOG_MAX)
        s->log_count++;
}

static void used(void *context, const struct wifi_use *use) {
    struct wifi_session *s = context;
    float *filling = stretch_at(s, use->at);

    filling[WIFI_SHARE_OTHER] = use->other;
    memcpy(s->used[s->used_next], filling, sizeof(s->used[0]));
    memset(filling, 0, sizeof(s->filling[0]));
    s->used_next = (s->used_next + 1) % USES;
    if (s->used_count < USES)
        s->used_count++;
}

void wifi_session_feed(struct wifi_session *s, const float *i, const float *q,
                       size_t count, uint64_t first, double seconds) {
    struct wifi_listener to = { took, used, s };

    s->clock_pair = first;
    s->clock_seconds = seconds;
    s->heard_pairs += count;
    wifi_stream_feed(s->stream, i, q, count, first, &to);
}

/* ---- Asking ---- */

int wifi_session_networks(const struct wifi_session *s) {
    return s->network_count;
}

const struct wifi_known_network *
wifi_session_network(const struct wifi_session *s, int index) {
    return index >= 0 && index < s->network_count ? s->networks + index : NULL;
}

const struct wifi_known_network *
wifi_session_find(const struct wifi_session *s, const uint8_t *address) {
    return wifi_session_network(s, find_network(s, address));
}

int wifi_session_devices(const struct wifi_session *s) {
    return s->device_count;
}

const struct wifi_known_device *
wifi_session_device(const struct wifi_session *s, int index) {
    return index >= 0 && index < s->device_count ? s->devices + index : NULL;
}

int wifi_session_logged(const struct wifi_session *s) {
    return s->log_count;
}

const struct wifi_log_entry *wifi_session_entry(const struct wifi_session *s,
                                                int back) {
    if (back < 0 || back >= s->log_count)
        return NULL;
    return s->log + (s->log_next - 1 - back + 2 * WIFI_LOG_MAX) % WIFI_LOG_MAX;
}

void wifi_session_totals(const struct wifi_session *s,
                         struct wifi_totals *out) {
    int n, k;

    *out = s->totals;
    out->heard_seconds = (double)s->heard_pairs / WIFI_RATE_HZ;
    out->skipped_seconds = (double)s->skipped_pairs / WIFI_RATE_HZ;
    out->funnel = *wifi_stream_funnel(s->stream);
    for (k = 0; k < WIFI_SHARE_COUNT; k++) {
        out->share[k] = s->used_count ? 0.0f : -1.0f;
        for (n = 0; n < s->used_count; n++)
            out->share[k] += s->used[n][k] / s->used_count;
    }
}

const struct wifi_look *wifi_session_look(const struct wifi_session *s) {
    return s->has_look ? &s->look : NULL;
}
