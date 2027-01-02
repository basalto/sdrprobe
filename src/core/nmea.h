#ifndef NMEA_H
#define NMEA_H

#include <stdlib.h>
#include <string.h>

/*
 * What a GPS says, out of two of its sentences.
 *
 *   $GPGGA,time,lat,N,lon,E,quality,satellites,hdop,altitude,M,...*checksum
 *   $GPRMC,time,status,lat,N,lon,E,speed,course,date,...*checksum
 *
 * Without a fix most fields are empty, which is an answer and not a fault.
 *
 * **The position has a function of its own, and few may call it.** It goes to
 * the page that asked for it and nowhere else: not to a log, a report or a
 * file (ADR-0033).
 */
struct nmea_fix {
    int quality;       /* 0 is no fix */
    int satellites;    /* used in the fix -- not how many can be heard */
    double hdop;       /* 0 when it was not said */
};

struct nmea_position {
    int known;
    double latitude, longitude;    /* degrees, north and east positive */
    int has_altitude;
    double altitude_m;             /* above mean sea level */
};

static inline int nmea_hex(char c) {
    return c >= '0' && c <= '9' ? c - '0'
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
         : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* Whether `text` is a whole sentence of this kind, its checksum right. Two
   letters of talker come before the kind: GP, GN, GL... */
static inline int nmea_is(const char *text, const char *kind) {
    unsigned char sum = 0;
    const char *p;

    if (!text || text[0] != '$' || strlen(text) < 7 ||
        strncmp(text + 3, kind, 3) != 0 || text[6] != ',')
        return 0;
    for (p = text + 1; *p && *p != '*'; p++)
        sum ^= (unsigned char)*p;
    return *p == '*' && nmea_hex(p[1]) == sum >> 4 &&
           nmea_hex(p[2]) == (sum & 15);
}

/* The start of comma-separated field `index`, or NULL. */
static inline const char *nmea_field(const char *text, int index) {
    while (text && index-- > 0) {
        text = strchr(text, ',');
        if (text)
            text++;
    }
    return text;
}

static inline int nmea_digit(const char *field) {
    return field && *field >= '0' && *field <= '9';
}

/* `count` digits as a number, or -1. */
static inline int nmea_digits(const char *p, int count) {
    int value = 0;

    while (count-- > 0) {
        if (!nmea_digit(p))
            return -1;
        value = value * 10 + (*p++ - '0');
    }
    return value;
}

/* A whole field that is a plain number: no exponent, no "inf", no more than
   nine digits before the point. -1 with `out` untouched when it is not. */
static inline int nmea_number(const char *field, double *out) {
    const char *p = field;
    double value = 0.0, place = 1.0;
    int digits = 0, negative = p && *p == '-';

    if (negative)
        p++;
    for (; nmea_digit(p); p++, digits++)
        value = value * 10.0 + (*p - '0');
    if (!digits || digits > 9)
        return -1;
    if (*p == '.')
        for (p++; nmea_digit(p); p++)
            value += (*p - '0') * (place /= 10.0);
    if (*p != ',' && *p != '*')
        return -1;
    *out = negative ? -value : value;
    return 0;
}

/* 0 when `text` is a GGA sentence that says both, else -1 with `out`
   untouched. */
static inline int nmea_gga_fix(const char *text, struct nmea_fix *out) {
    const char *quality, *satellites;

    if (!out || !nmea_is(text, "GGA"))
        return -1;
    quality = nmea_field(text, 6);
    satellites = nmea_field(text, 7);
    if (!nmea_digit(quality) || !nmea_digit(satellites))
        return -1;
    out->quality = atoi(quality);
    out->satellites = atoi(satellites);
    if (nmea_number(nmea_field(text, 8), &out->hdop) < 0 || out->hdop < 0.0)
        out->hdop = 0.0;
    return 0;
}

/*
 * When an RMC sentence is of, in nanoseconds since 1970, or -1. Whether it may
 * be believed is for the fix to say: a GPS without one sends the time its own
 * clock kept while it was off.
 */
static inline long long nmea_rmc_utc(const char *text) {
    const char *time, *date, *p;
    long long days, ns = 0, scale = 100000000LL;
    int hour, minute, second, day, month, year, y;

    if (!nmea_is(text, "RMC"))
        return -1;
    time = nmea_field(text, 1);
    date = nmea_field(text, 9);
    hour = nmea_digits(time, 2);
    minute = hour < 0 ? -1 : nmea_digits(time + 2, 2);
    second = minute < 0 ? -1 : nmea_digits(time + 4, 2);
    day = nmea_digits(date, 2);
    month = day < 0 ? -1 : nmea_digits(date + 2, 2);
    year = month < 0 ? -1 : nmea_digits(date + 4, 2);
    if (second < 0 || year < 0 || hour > 23 || minute > 59 || second > 60 ||
        day < 1 || day > 31 || month < 1 || month > 12)
        return -1;
    if (time[6] == '.')
        for (p = time + 7; nmea_digit(p) && scale; p++, scale /= 10)
            ns += (*p - '0') * scale;
    /* Days since 1970, from years that begin in March so that a leap day is
       the last of one. Good from 2000 to 2099, which is all two digits say. */
    y = 2000 + year - (month <= 2);
    days = 365LL * y + y / 4 - y / 100 + y / 400 +
           (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1 - 719468;
    return (days * 86400 + hour * 3600 + minute * 60 + second) * 1000000000LL +
           ns;
}

/* ddmm.mmmm or dddmm.mmmm, and the letter in the next field. */
static inline int nmea_degrees(const char *field, int digits, char positive,
                               char negative, double *out) {
    const char *letter = nmea_field(field, 1);
    int whole = nmea_digits(field, digits);
    double value, minutes;

    if (whole < 0 || !nmea_digit(field + digits) || !letter ||
        (*letter != positive && *letter != negative) ||
        nmea_number(field + digits, &minutes) < 0 || minutes >= 60.0)
        return -1;
    value = whole + minutes / 60.0;
    if (value > (digits == 2 ? 90.0 : 180.0))
        return -1;
    *out = *letter == negative ? -value : value;
    return 0;
}

/* Where a GGA sentence says the receiver is. Not known without a fix, whatever
   its fields hold. */
static inline void nmea_gga_position(const char *text,
                                     struct nmea_position *out) {
    struct nmea_fix fix;

    memset(out, 0, sizeof(*out));
    if (nmea_gga_fix(text, &fix) < 0 || fix.quality == 0 ||
        nmea_degrees(nmea_field(text, 2), 2, 'N', 'S', &out->latitude) < 0 ||
        nmea_degrees(nmea_field(text, 4), 3, 'E', 'W', &out->longitude) < 0) {
        out->latitude = out->longitude = 0.0;
        return;
    }
    out->has_altitude = nmea_number(nmea_field(text, 9),
                                    &out->altitude_m) == 0;
    out->known = 1;
}

#endif /* NMEA_H */
