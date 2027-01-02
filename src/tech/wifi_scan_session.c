#include "tech/wifi_scan_session.h"

#include <stdio.h>
#include <string.h>

#include "tech/wifi_phy.h"

int wifi_scan_start(struct wifi_scan_session *s, const int *channels,
                    int count) {
    memset(s, 0, sizeof(*s));
    if (count < 1)
        return -1;
    if (count > WIFI_CHANNELS_MAX)
        count = WIFI_CHANNELS_MAX;
    memcpy(s->channels, channels, (size_t)count * sizeof(*channels));
    s->count = count;
    s->phase = WIFI_SCAN_TUNING;
    return 0;
}

int wifi_scan_on(const struct wifi_scan_session *s) {
    return s->phase != WIFI_SCAN_IDLE;
}

int wifi_scan_wants(const struct wifi_scan_session *s) {
    return s->phase == WIFI_SCAN_TUNING ? s->channels[s->index] : 0;
}

void wifi_scan_arrived(struct wifi_scan_session *s, double now) {
    if (s->phase != WIFI_SCAN_TUNING)
        return;
    s->phase = WIFI_SCAN_LISTENING;
    s->heard = 0;
    s->progress_at = now;
}

void wifi_scan_refused(struct wifi_scan_session *s, const char *why) {
    if (!wifi_scan_on(s))
        return;
    snprintf(s->problem, sizeof(s->problem), "%s", why);
    s->phase = WIFI_SCAN_IDLE;
}

void wifi_scan_heard(struct wifi_scan_session *s, uint64_t pairs, double now) {
    if (s->phase != WIFI_SCAN_LISTENING)
        return;
    if (pairs)
        s->progress_at = now;
    s->heard += pairs;
    if (now - s->progress_at > WIFI_SCAN_LIMIT_SECONDS) {
        char why[120];

        snprintf(why, sizeof(why), "The scan ended because no samples came on "
                                   "channel %d.", s->channels[s->index]);
        wifi_scan_refused(s, why);
        return;
    }
    if (s->heard < (uint64_t)(WIFI_SCAN_STAY_SECONDS * WIFI_RATE_HZ))
        return;
    s->done++;
    s->phase = ++s->index < s->count ? WIFI_SCAN_TUNING : WIFI_SCAN_IDLE;
}

void wifi_scan_end(struct wifi_scan_session *s) {
    if (!wifi_scan_on(s))
        return;
    s->stopped = 1;
    s->phase = WIFI_SCAN_IDLE;
}
