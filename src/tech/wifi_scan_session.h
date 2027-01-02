#ifndef WIFI_SCAN_SESSION_H
#define WIFI_SCAN_SESSION_H

#include <stdint.h>

#include "tech/wifi_channel.h"

/*
 * The walk along the WiFi channels. It says which channel it wants and is told
 * whether the receiver got there and how much was heard; what was heard is the
 * session's, where a network that reaches two channels is one.
 *
 * A stay is counted in samples heard and not in time, so a computer that
 * cannot keep up takes longer and does not miss more.
 */

/* A beacon comes every 102.4 ms as a rule, and one can be lost. What a longer
   stay finds is in .scratch/wifi/issues/05-*. */
#define WIFI_SCAN_STAY_SECONDS 0.6
/* Samples that have not come by now are not going to. */
#define WIFI_SCAN_LIMIT_SECONDS 3.0

enum wifi_scan_phase {
    WIFI_SCAN_IDLE,
    WIFI_SCAN_TUNING,        /* wants wifi_scan_wants() */
    WIFI_SCAN_LISTENING
};

struct wifi_scan_session {
    enum wifi_scan_phase phase;
    int count;
    int channels[WIFI_CHANNELS_MAX];
    int index;               /* of the one it is on or wants */
    int done;                /* how many were heard out */
    int stopped;
    uint64_t heard;          /* pairs, of this stay */
    double progress_at;      /* when some last came */
    char problem[200];       /* why it ended early, or empty */
};

/* Walk `count` channels. Returns -1 when that is none. */
int wifi_scan_start(struct wifi_scan_session *s, const int *channels,
                    int count);
int wifi_scan_on(const struct wifi_scan_session *s);

/* The channel the receiver should go to, or 0 when it is to stay. */
int wifi_scan_wants(const struct wifi_scan_session *s);
void wifi_scan_arrived(struct wifi_scan_session *s, double now);
void wifi_scan_refused(struct wifi_scan_session *s, const char *why);

/* `pairs` more were heard here, which may be none. */
void wifi_scan_heard(struct wifi_scan_session *s, uint64_t pairs, double now);

void wifi_scan_end(struct wifi_scan_session *s);

#endif
