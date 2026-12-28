#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>

/*
 * The few things that describe the receiver's situation rather than a run.
 *
 * A survey's levels mean nothing without them. The same band swept with a
 * different antenna, or from a different room, produces a different answer,
 * and a reader comparing two sweeps has no way to know unless the sweeps say
 * so. These belong to the installation, not to the command line: they change
 * when the operator changes something physical, and they should still be true
 * next week without being retyped.
 *
 * So they persist. A flag sets one and writes it back, and the next run starts
 * from what the last one left.
 *
 * The file is `$XDG_CONFIG_HOME/sdrprobe/config`, or `~/.config/sdrprobe/
 * config`. One `key value` per line, `#` starts a comment, and the value is
 * the rest of the line so an antenna may have spaces in its name. An unknown
 * key is kept and written back untouched, so a newer version's settings
 * survive an older binary.
 *
 * Parsing and formatting are pure and take no path, which is what lets
 * tests/config_test.c reach every decision without a home directory to write
 * into (ADR-0012).
 */

#define CONFIG_VALUE_MAX 96
#define CONFIG_UNKNOWN_MAX 8
/* How many places this receiver remembers having been. Enough for anyone
   carrying a dongle around; the list is a convenience for picking, not a
   register of everywhere it has ever been. */
#define CONFIG_SITES_MAX 12
/* And how many antennas. A dongle owner accumulates a few -- the whip it came
   with, something on the roof, a loop for the low bands -- and picking one
   beats retyping it. */
#define CONFIG_ANTENNAS_MAX 8

/* What an installation looks like before anyone has said otherwise. A
   telescopic whip is what an RTL-SDR ships with, so it is the honest default
   rather than a flattering one. */
#define CONFIG_ANTENNA_DEFAULT "telescopic"

/*
 * A place, and the tuning correction that was right there.
 *
 * The correction belongs to the receiver, not the room -- but it is measured
 * against whatever reference the room offers, it drifts with temperature, and
 * an operator who calibrates at one site and carries the dongle to another
 * arrives with a number that was true somewhere else. Keeping it per site
 * means walking back to a place restores the correction that was measured
 * there, rather than the last one measured anywhere.
 */
struct config_site {
    char label[CONFIG_VALUE_MAX];
    /*
     * The correction this site had before ADR-0018, and **only** that.
     *
     * A `known_site` line names a site and, since corrections were kept per
     * site, a number. That number cannot say which crystal it compensates, so
     * it is a **legacy, unassigned** value: `installation.h` offers it and
     * will not apply it. A correction measured now is written as a
     * `calibration` line instead, and claiming a legacy one moves it there and
     * clears this.
     */
    double ppm;
};

/*
 * One calibration profile as the file carries it: `calibration <receiver>
 * <ppm> <site>` (ADR-0018).
 *
 * A separate line rather than a wider `known_site`, so a file written by this
 * build still reads correctly in an older one -- it keeps the site list and
 * ignores what it does not know -- and so a legacy value stays visibly legacy
 * rather than being silently given an owner.
 *
 * A correction with hundredths has a `calibration_fine` line before it, for
 * the same reason: an older build finds the whole number.
 */
struct config_calibration {
    char receiver[CONFIG_VALUE_MAX];
    char site[CONFIG_VALUE_MAX];
    double ppm;
};

#define CONFIG_CALIBRATIONS_MAX 32
/* The whole file: every list full, and two lines to a calibration. */
#define CONFIG_FILE_MAX 16384

struct config {
    char antenna[CONFIG_VALUE_MAX];
    /* The Scope's transform size. Kept here because it describes how somebody
       likes to work rather than one run of the program, which is the test
       everything else in this file passes. 0 means the built-in default. */
    int fft_size;
    /* Where the receiver is. Empty until the operator says, because there is
       no default that could be right and a wrong one is worse than none: two
       sweeps both labelled "unknown" would compare as the same place. */
    char site[CONFIG_VALUE_MAX];
    /* Every site named so far, most recent first, so the survey window can
       offer them instead of asking the operator to spell one again --
       and spelling it differently is how one place becomes two. */
    struct config_site sites[CONFIG_SITES_MAX];
    int site_count;
    /* Corrections that know whose crystal they compensate (ADR-0018). */
    struct config_calibration calibrations[CONFIG_CALIBRATIONS_MAX];
    int calibration_count;
    /* Every antenna named so far, most recent first. Same reason as the
       sites: one antenna spelled two ways is two antennas, and levels only
       compare between sweeps taken with the same one. */
    char antennas[CONFIG_ANTENNAS_MAX][CONFIG_VALUE_MAX];
    int antenna_count;
    /* Lines this build did not recognise, kept verbatim so writing the file
       back does not discard a newer version's settings. */
    char unknown[CONFIG_UNKNOWN_MAX][CONFIG_VALUE_MAX * 2];
    int unknown_count;
};

void config_defaults(struct config *config);

/*
 * Note that a site has been used, moving it to the front of the list. Returns
 * 1 when it was not there before. Pure, and the ordering is the point: the
 * place you were last is the place you are most likely to be again.
 */
int config_remember_site(struct config *config, const char *site);

/* The same for antennas, which carry no correction of their own -- only a
   name, and the discipline of using one name for one antenna. */
int config_remember_antenna(struct config *config, const char *antenna);

/* The legacy correction recorded for a site, naming no receiver, or 0. It is
   never what to apply: `installation_ppm()` answers that (ADR-0018). */
double config_site_ppm(const struct config *config, const char *site);

/* Record one against a site, remembering the site if it is new. Returns 1 when
   the value changed and the file is worth writing. */
int config_set_site_ppm(struct config *config, const char *site, double ppm);

/*
 * A correction for one receiver at one site. `config_calibration_ppm` returns
 * 1 and writes `ppm` when there is one, 0 otherwise -- a legacy `known_site`
 * value is deliberately not an answer here (ADR-0018).
 */
int config_calibration_ppm(const struct config *config, const char *receiver,
                           const char *site, double *ppm);
/* Record one, replacing any for the same receiver and site. Returns 1 when
   something changed, 0 when it already said that, -1 when there is no room. */
int config_set_calibration(struct config *config, const char *receiver,
                           const char *site, double ppm);
/* Clear a site's legacy value, which claiming it does. Returns 1 if there was
   one. */
int config_clear_legacy_ppm(struct config *config, const char *site);
/* Returns non-zero when the value changed and the file is worth writing. */
int config_set_fft_size(struct config *config, int size);

/* Text in, settings out. Returns the number of keys recognised. */
int config_parse(const char *text, struct config *config);

/* Settings out as the file's text. Returns the length written, or -1 if it
   did not fit. */
int config_format(const struct config *config, char *out, size_t size);

/* Where the file lives. Returns 0, or -1 when there is no home to put it in.
   Reads the environment, so it is the one part a check cannot pin. */
int config_path(char *out, size_t size);

/* Read it, filling in defaults for anything absent. Returns 0 when a file was
   read, 1 when there was none (defaults stand), -1 on an unreadable one. */
int config_load(struct config *config);

/* Write it, creating the directory if need be. Returns 0, or -1. */
int config_save(const struct config *config);

#endif
