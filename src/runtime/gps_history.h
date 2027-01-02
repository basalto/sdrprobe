#ifndef GPS_HISTORY_H
#define GPS_HISTORY_H

#include <string.h>

/*
 * What each look at the GPS found, for this run and no longer: a day of them
 * at one every five seconds (receiver_clock.h), then the oldest goes.
 *
 * No position in it.
 */
#define GPS_HISTORY_LOOKS 17280

struct gps_look {
    double at;               /* monotonic seconds */
    float crystal_ppm;       /* against the pulse, when `crystal` */
    float applied_ppm;       /* the correction in force */
    float hdop;              /* 0 when it was not said */
    float clock_seconds;     /* the computer ahead of GPS, when `clock` */
    short satellites;
    unsigned char answered, fix, pulse, crystal, clock;
};

struct gps_history {
    struct gps_look looks[GPS_HISTORY_LOOKS];
    long long count;         /* ever; the ring holds the last of them */
};

static inline void gps_history_add(struct gps_history *h,
                                   const struct gps_look *look) {
    h->looks[h->count++ % GPS_HISTORY_LOOKS] = *look;
}

static inline int gps_history_held(const struct gps_history *h) {
    return h->count < GPS_HISTORY_LOOKS ? (int)h->count : GPS_HISTORY_LOOKS;
}

/* Look `number`, counted from the first ever: the last is `count` - 1. */
static inline const struct gps_look *
gps_history_look(const struct gps_history *h, long long number) {
    return &h->looks[number % GPS_HISTORY_LOOKS];
}

#endif /* GPS_HISTORY_H */
