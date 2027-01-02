#ifndef GPS_VIEW_MODEL_H
#define GPS_VIEW_MODEL_H

/*
 * What the GPS tab shows: the readings as lines, and three charts over one
 * time axis.
 *
 * **Where the receiver is has a model of its own below**, so that the message
 * everybody on the tab gets has no field it could be put in (ADR-0033).
 */
#define GPS_VIEW_ROWS 8
#define GPS_VIEW_POINTS 360

enum gps_tone { GPS_TONE_PLAIN = 0, GPS_TONE_GOOD, GPS_TONE_BAD, GPS_TONE_NONE };

static inline const char *gps_tone_name(enum gps_tone tone) {
    switch (tone) {
    case GPS_TONE_GOOD: return "good";
    case GPS_TONE_BAD:  return "bad";
    case GPS_TONE_NONE: return "none";
    case GPS_TONE_PLAIN: break;
    }
    return "plain";
}

struct gps_view_row {
    const char *label;
    char text[96];
    enum gps_tone tone;
};

/* One look at the GPS or several in a row: lowest and highest, so that a short
   spike in a long day is still there. */
struct gps_view_point {
    double age;                    /* seconds ago */
    int fix;                       /* in every one of them */
    int satellites;                /* the fewest in use */
    int have_hdop, have_crystal, have_clock;
    double hdop;                   /* the worst */
    double crystal_low, crystal_high;
    double correction;
    double clock_low, clock_high;  /* milliseconds ahead of GPS */
};

struct gps_view_model {
    struct gps_view_row rows[GPS_VIEW_ROWS];
    int row_count;
    char advice[200];              /* what to do about it, or empty */
    struct gps_view_point points[GPS_VIEW_POINTS];
    int point_count;
};

struct gps_position_view {
    int known;
    double latitude, longitude, altitude_m;
    int has_altitude;
    char note[96];                 /* why not, when it is not */
};

struct receiver_clock;
struct gps_history;

/* `now` is the clock the history's looks are on. */
void gps_view_model_build(const struct receiver_clock *clock,
                          const struct gps_history *history,
                          double applied_ppm, double now,
                          struct gps_view_model *out);

void gps_position_view_build(const struct receiver_clock *clock,
                             struct gps_position_view *out);

#endif
