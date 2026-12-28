#ifndef NMEA_H
#define NMEA_H

#include <stdlib.h>
#include <string.h>

/*
 * Whether a GPS has a fix, out of its GGA sentence.
 *
 * **The position is in the same sentence and is deliberately not returned.**
 * What is read here reaches every Viewer, and where the receiver stands is
 * not something a page needs to say.
 *
 *   $GPGGA,time,lat,N,lon,E,quality,satellites,hdop,...*checksum
 */
struct nmea_fix {
    int quality;       /* 0 is no fix */
    int satellites;    /* used in the fix -- not how many can be heard */
};

/* The start of comma-separated field `index`, or NULL. */
static inline const char *nmea_field(const char *text, int index) {
    while (text && index-- > 0) {
        text = strchr(text, ',');
        if (text)
            text++;
    }
    return text;
}

/* 0 when `text` is a GGA sentence with both fields in it, else -1 with
   `out` untouched. */
static inline int nmea_gga_fix(const char *text, struct nmea_fix *out) {
    const char *quality, *satellites;

    /* Two letters of talker: GP, GN, GL... */
    if (!text || !out || text[0] != '$' || strlen(text) < 7 ||
        strncmp(text + 3, "GGA,", 4) != 0)
        return -1;
    quality = nmea_field(text, 6);
    satellites = nmea_field(text, 7);
    if (!quality || !satellites || *quality < '0' || *quality > '9' ||
        *satellites < '0' || *satellites > '9')
        return -1;
    out->quality = atoi(quality);
    out->satellites = atoi(satellites);
    return 0;
}

#endif /* NMEA_H */
