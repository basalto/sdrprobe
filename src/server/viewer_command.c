#define _POSIX_C_SOURCE 200809L

#include "server/viewer_command.h"
#include "core/hertz.h"
#include "core/ppm.h"
#include "tech/srd_record.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_error(char *error, size_t error_cap, const char *msg) {
    if (!error || error_cap == 0)
        return;
    snprintf(error, error_cap, "%s", msg);
}

/*
 * The screen names, as a table rather than a chain of `strcmp`s.
 *
 * Two names were two `if`s, which was unremarkable; ticket 07 already
 * recorded what the same shape costs one file over, where
 * `handle_subscribe_line()`'s hand-matched list "had no branch for
 * survey_spectrum or survey_state, so a client subscribing to them received
 * nothing, silently". A table is what a check can walk, and adding a screen
 * is then a row rather than a branch somebody has to remember to write.
 */
static const struct {
    const char *name;
    enum viewer_screen screen;
} viewer_screens[] = {
    { "scope",  VIEWER_SCREEN_SCOPE },
    { "survey", VIEWER_SCREEN_SURVEY },
    { "fm",     VIEWER_SCREEN_FM },
    { "gsm",    VIEWER_SCREEN_GSM },
    { "adsb",   VIEWER_SCREEN_ADSB },
    { "tetra",  VIEWER_SCREEN_TETRA },
    { "srd",    VIEWER_SCREEN_SRD },
    { "lte",    VIEWER_SCREEN_LTE },
    { "nr",     VIEWER_SCREEN_NR },
    { "wifi",   VIEWER_SCREEN_WIFI },
    { "settings", VIEWER_SCREEN_SETTINGS },
    { "calibration", VIEWER_SCREEN_CALIBRATION },
    { "gps", VIEWER_SCREEN_GPS }
};

const char *viewer_screen_name(enum viewer_screen screen) {
    size_t i;

    for (i = 0; i < sizeof(viewer_screens) / sizeof(viewer_screens[0]); i++)
        if (viewer_screens[i].screen == screen)
            return viewer_screens[i].name;
    return NULL;
}

/*
 * The Settings fields `set` can name, and what each accepts.
 *
 * A table for the reason the screen names are one: a hand-written branch per
 * name is what left the subscribe parser two names short, silently
 * (`web-visualization/12`). `lo`/`hi` bound the value, and `boolean` says
 * the field takes `on`/`off` as well as 1/0 -- typing `set dc on` is what a
 * person does, and refusing it to save a line of parsing would be a rule
 * nobody wants.
 */
static const struct {
    const char *name;
    enum viewer_setting setting;
    int lo, hi;
    int boolean;
} viewer_settings[] = {
    /* A decimal, and bounded by `ppm_parse()` as Apply is. */
    { "ppm",   VIEWER_SETTING_PPM,       0, 0, 0 },
    { "fft",   VIEWER_SETTING_FFT,     256, 16384, 0 },
    /* An index into the device's own gain list, where 0 is automatic. The
       upper bound is the device's and cannot be stated here, so it is left
       wide and refused by the applier, which has the profile. */
    { "gain",  VIEWER_SETTING_GAIN,      0, 1000, 0 },
    { "dc",    VIEWER_SETTING_DC,        0, 1, 1 },
    { "drift", VIEWER_SETTING_DRIFT,     0, 1, 1 }
};

/* The views' own controls, and what each takes after its name. */
enum action_value {
    ACTION_BARE,
    ACTION_HZ,
    ACTION_NUMBER,
    ACTION_SWITCH,      /* on or off */
    ACTION_SECONDS,     /* a recording's duration, or nothing for the default */
    ACTION_ROW          /* a frequency, and the timestamp of a waterfall row */
};

static const struct {
    const char *view;
    const char *name;
    enum viewer_action action;
    enum action_value value;
} viewer_actions[] = {
    { "fm",   "tune", VIEWER_ACTION_FM_TUNE,   ACTION_HZ },
    { "srd",  "tune", VIEWER_ACTION_SRD_TUNE,  ACTION_HZ },
    { "srd",  "down", VIEWER_ACTION_SRD_DOWN,  ACTION_BARE },
    { "srd",  "up",   VIEWER_ACTION_SRD_UP,    ACTION_BARE },
    { "srd",  "home", VIEWER_ACTION_SRD_HOME,  ACTION_BARE },
    { "adsb", "home", VIEWER_ACTION_ADSB_HOME, ACTION_BARE },
    { "gsm",  "back", VIEWER_ACTION_GSM_BACK,  ACTION_BARE },
    { "lte",  "band", VIEWER_ACTION_LTE_BAND,  ACTION_NUMBER },
    { "lte",  "again", VIEWER_ACTION_LTE_READ_AGAIN, ACTION_BARE },
    { "lte",  "cell", VIEWER_ACTION_LTE_CELL,  ACTION_NUMBER },
    { "lte",  "any",  VIEWER_ACTION_LTE_ANY,   ACTION_BARE },
    { "nr",   "band", VIEWER_ACTION_NR_BAND,   ACTION_NUMBER },
    { "nr",   "cell", VIEWER_ACTION_NR_CELL,   ACTION_NUMBER },
    { "nr",   "at",   VIEWER_ACTION_NR_AT,     ACTION_HZ },
    { "wifi", "channel", VIEWER_ACTION_WIFI_CHANNEL, ACTION_NUMBER },
    { "wifi", "band", VIEWER_ACTION_WIFI_BAND, ACTION_NUMBER },
    { "wifi", "save", VIEWER_ACTION_WIFI_SAVE, ACTION_BARE },
    { "gsm",  "record", VIEWER_ACTION_GSM_RECORD,  ACTION_BARE },
    { "lte",  "record", VIEWER_ACTION_LTE_RECORD,  ACTION_BARE },
    { "adsb", "record", VIEWER_ACTION_ADSB_RECORD, ACTION_BARE },
    { "srd",  "record", VIEWER_ACTION_SRD_RECORD,  ACTION_SECONDS },
    { "srd",  "autosave", VIEWER_ACTION_SRD_AUTOSAVE, ACTION_SWITCH },
    { "signal", "open",   VIEWER_ACTION_SIGNAL_OPEN,   ACTION_ROW },
    { "signal", "save",   VIEWER_ACTION_SIGNAL_SAVE,   ACTION_BARE },
    { "signal", "report", VIEWER_ACTION_SIGNAL_REPORT, ACTION_BARE },
    { "signal", "close",  VIEWER_ACTION_SIGNAL_CLOSE,  ACTION_BARE },
    { "gsm",  "filter",  VIEWER_ACTION_GSM_FILTER,  ACTION_SWITCH },
    { "gsm",  "fncfo",   VIEWER_ACTION_GSM_FNCFO,   ACTION_SWITCH },
    { "gsm",  "trellis", VIEWER_ACTION_GSM_TRELLIS, ACTION_SWITCH },
    { "adsb", "hold",    VIEWER_ACTION_ADSB_HOLD,   ACTION_SWITCH }
};

#define VIEWER_ACTION_ROWS \
    (sizeof(viewer_actions) / sizeof(viewer_actions[0]))

/* A frequency in whole hertz and nothing after it. strtoull() rather than
   sscanf's %lu, whose overflow is undefined behaviour (C11 7.21.6.2p10), and
   these bytes come from outside the process. */
static int parse_hz(const char *text, hertz *out, char *error, size_t cap) {
    char *end;
    unsigned long long value;

    if (!isdigit((unsigned char)*text)) {
        set_error(error, cap, "frequency must be a positive integer");
        return -1;
    }
    errno = 0;
    value = strtoull(text, &end, 10);
    if (*end != '\0') {
        set_error(error, cap, "unexpected trailing field");
        return -1;
    }
    if (errno == ERANGE || value > HERTZ_MAX) {
        set_error(error, cap, "frequency out of range");
        return -1;
    }
    *out = value;
    return 0;
}

/* A channel, a band or a row: a count, and nothing after it. */
static int parse_number(const char *text, int *out, char *error, size_t cap) {
    char *end;
    long value;

    errno = 0;
    value = strtol(text, &end, 10);
    if (end == text || value < 0 || value > 1000000 || errno == ERANGE) {
        set_error(error, cap, "that takes a whole number");
        return -1;
    }
    if (*end != '\0') {
        set_error(error, cap, "unexpected trailing field");
        return -1;
    }
    *out = (int)value;
    return 0;
}

/* "<hz> <timestamp_ms>": where on a waterfall somebody clicked. */
static int parse_row(const char *text, struct viewer_command *out,
                     char *error, size_t cap) {
    char hz[16];
    char *end;
    int consumed = 0;

    if (sscanf(text, "%15s%n", hz, &consumed) != 1) {
        set_error(error, cap, "that takes a frequency and a row");
        return -1;
    }
    if (parse_hz(hz, &out->hz, error, cap) < 0)
        return -1;
    text += consumed;
    while (*text == ' ' || *text == '\t')
        text++;
    if (!isdigit((unsigned char)*text)) {
        set_error(error, cap, "that takes a frequency and a row");
        return -1;
    }
    errno = 0;
    out->row_ms = strtoull(text, &end, 10);
    if (*end != '\0' || errno == ERANGE) {
        set_error(error, cap, "a row is a timestamp in milliseconds");
        return -1;
    }
    return 0;
}

/*
 * One of a view's own controls. Returns 1 when the line is not one of these at
 * all, so the caller carries on: a view's word may also be a command of its
 * own.
 */
static int parse_action(const char *word, const char *rest,
                        struct viewer_command *out, char *error, size_t cap) {
    char name[16];
    int consumed = 0, known = 0;
    size_t i;

    if (sscanf(rest, "%15s%n", name, &consumed) != 1)
        name[0] = '\0';
    rest += consumed;
    while (*rest == ' ' || *rest == '\t')
        rest++;
    for (i = 0; i < VIEWER_ACTION_ROWS; i++) {
        if (strcmp(word, viewer_actions[i].view) != 0)
            continue;
        known = 1;
        if (strcmp(name, viewer_actions[i].name) != 0)
            continue;
        out->type = VIEWER_COMMAND_ACTION;
        out->action = viewer_actions[i].action;
        switch (viewer_actions[i].value) {
        case ACTION_HZ:
            if (*rest == '\0') {
                set_error(error, cap, "tune requires one frequency in Hz");
                return -1;
            }
            return parse_hz(rest, &out->hz, error, cap);
        case ACTION_NUMBER:
            return parse_number(rest, &out->value, error, cap);
        case ACTION_SWITCH:
            out->value = strcmp(rest, "on") == 0;
            if (!out->value && strcmp(rest, "off") != 0) {
                set_error(error, cap, "that takes on or off");
                return -1;
            }
            return 0;
        case ACTION_SECONDS:
            if (srd_record_seconds(rest, &out->seconds) < 0) {
                snprintf(error, cap, "a recording takes %.1f to %.0f seconds",
                         SRD_RECORD_SECONDS_MIN, SRD_RECORD_SECONDS_MAX);
                return -1;
            }
            return 0;
        case ACTION_ROW:
            return parse_row(rest, out, error, cap);
        case ACTION_BARE:
            break;
        }
        if (*rest != '\0') {
            set_error(error, cap, "unexpected trailing field");
            return -1;
        }
        return 0;
    }
    if (!known)
        return 1;
    set_error(error, cap, "that view has no such control");
    return -1;
}

int viewer_command_parse(const char *line, size_t len, struct viewer_command *out,
                         char *error, size_t error_cap) {
    char buf[VIEWER_COMMAND_LINE_MAX];
    char word[32];
    int word_consumed = 0;
    size_t trimmed_len;
    size_t i;
    char *value_start;
    int parsed;

    /* Zero every field first, so a command carries only the fields it names and
       a reader never sees another command's leftovers (or stack garbage) in one
       it did not set -- `sweep`'s range form, say, leaving `sweep_stop` unset. */
    memset(out, 0, sizeof(*out));

    /* Trailing whitespace or control bytes only -- a Viewer typing into a
       text box can leave a trailing \r or \n even though the WebSocket
       frame boundary already ended the message; leading whitespace is
       sscanf's problem below, not this parser's to strip twice. */
    trimmed_len = len;
    while (trimmed_len > 0 && (unsigned char)line[trimmed_len - 1] <= ' ')
        trimmed_len--;
    if (trimmed_len == 0) {
        set_error(error, error_cap, "empty command");
        return -1;
    }
    if (trimmed_len >= sizeof(buf)) {
        set_error(error, error_cap, "command line too long");
        return -1;
    }
    memcpy(buf, line, trimmed_len);
    buf[trimmed_len] = '\0';

    if (sscanf(buf, "%31s%n", word, &word_consumed) != 1) {
        set_error(error, error_cap, "malformed command");
        return -1;
    }
    parsed = parse_action(word, buf + word_consumed, out, error, error_cap);
    if (parsed <= 0)
        return parsed;
    if (strcmp(word, "view") == 0) {
        char screen[32];
        int screen_consumed = 0;
        size_t i;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", screen, &screen_consumed) != 1) {
            set_error(error, error_cap, "view requires a screen name");
            return -1;
        }
        for (i = 0; value_start[screen_consumed + i] != '\0'; i++) {
            if (!isspace((unsigned char)value_start[screen_consumed + i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        }
        for (i = 0; i < sizeof(viewer_screens) / sizeof(viewer_screens[0]);
             i++) {
            if (strcmp(screen, viewer_screens[i].name) == 0) {
                out->type = VIEWER_COMMAND_VIEW;
                out->screen = viewer_screens[i].screen;
                return 0;
            }
        }
        set_error(error, error_cap, "unrecognized screen");
        return -1;
    }
    if (strcmp(word, "calibrate") == 0) {
        static const struct {
            const char *name;
            enum viewer_calibrate reference;
            int numbered;
        } references[] = {
            { "gsm",      VIEWER_CALIBRATE_GSM,      0 },
            { "lte",      VIEWER_CALIBRATE_LTE,      0 },
            { "gps",      VIEWER_CALIBRATE_GPS,      0 },
            { "arfcn",    VIEWER_CALIBRATE_GSM,      1 },
            { "earfcn",   VIEWER_CALIBRATE_LTE,      1 },
            { "auto",     VIEWER_CALIBRATE_AUTO,     0 },
            { "scan-gsm", VIEWER_CALIBRATE_SCAN_GSM, 0 },
            { "scan-lte", VIEWER_CALIBRATE_SCAN_LTE, 1 },
            { "stop",     VIEWER_CALIBRATE_STOP,     0 },
            { "stage",    VIEWER_CALIBRATE_STAGE,    0 },
            { "claim",    VIEWER_CALIBRATE_CLAIM,    0 }
        };
        char which[32];
        int which_consumed = 0;
        size_t k;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", which, &which_consumed) != 1) {
            set_error(error, error_cap,
                      "calibrate requires auto, gsm, lte, gps, a channel, a scan, "
                      "stop or stage");
            return -1;
        }
        value_start += which_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        for (k = 0; k < sizeof(references) / sizeof(references[0]); k++) {
            if (strcmp(which, references[k].name) != 0)
                continue;
            out->type = VIEWER_COMMAND_CALIBRATE;
            out->reference = references[k].reference;
            out->value = 0;
            if (references[k].numbered) {
                if (parse_number(value_start, &out->value, error,
                                 error_cap) < 0)
                    return -1;
                if (out->value == 0) {
                    set_error(error, error_cap, "that is not a channel");
                    return -1;
                }
                return 0;
            }
            if (*value_start != '\0') {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
            return 0;
        }
        snprintf(error, error_cap, "no calibration reference called %s",
                 which);
        return -1;
    }
    if (strcmp(word, "apply") == 0 || strcmp(word, "cancel") == 0) {
        for (i = (size_t)word_consumed; buf[i] != '\0'; i++) {
            if (!isspace((unsigned char)buf[i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        }
        out->type = word[0] == 'a' ? VIEWER_COMMAND_APPLY
                                   : VIEWER_COMMAND_CANCEL;
        return 0;
    }
    if (strcmp(word, "set") == 0) {
        char field[32], text[32];
        int field_consumed = 0, text_consumed = 0;
        size_t k;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", field, &field_consumed) != 1) {
            set_error(error, error_cap,
                      "set requires a field and a value");
            return -1;
        }
        value_start += field_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", text, &text_consumed) != 1) {
            set_error(error, error_cap, "set requires a value");
            return -1;
        }
        for (i = 0; value_start[text_consumed + i] != '\0'; i++) {
            if (!isspace((unsigned char)value_start[text_consumed + i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        }
        for (k = 0; k < sizeof(viewer_settings) / sizeof(viewer_settings[0]);
             k++) {
            long v;
            char *end;

            if (strcmp(field, viewer_settings[k].name) != 0)
                continue;
            out->type = VIEWER_COMMAND_SET;
            out->setting = viewer_settings[k].setting;
            if (viewer_settings[k].setting == VIEWER_SETTING_PPM) {
                if (ppm_parse(text, &out->ppm) == 0)
                    return 0;
                set_error(error, error_cap,
                          "ppm must be a number from -1000 to 1000");
                return -1;
            }
            if (viewer_settings[k].boolean) {
                if (strcmp(text, "on") == 0 || strcmp(text, "1") == 0)
                    v = 1;
                else if (strcmp(text, "off") == 0 || strcmp(text, "0") == 0)
                    v = 0;
                else {
                    set_error(error, error_cap, "value must be on or off");
                    return -1;
                }
            } else {
                errno = 0;
                v = strtol(text, &end, 10);
                if (end == text || *end != '\0' || errno == ERANGE) {
                    set_error(error, error_cap, "value must be an integer");
                    return -1;
                }
                if (v < viewer_settings[k].lo || v > viewer_settings[k].hi) {
                    set_error(error, error_cap, "value out of range");
                    return -1;
                }
            }
            out->value = (int)v;
            return 0;
        }
        set_error(error, error_cap, "unrecognized setting");
        return -1;
    }
    if (strcmp(word, "fft") == 0) {
        /* The Scope header's this-run-only transform size, a command of its
           own because it persists nothing where `set fft` + `apply` does. An
           integer here; which sizes the program actually offers is the
           session's to judge (sdr_dsp_fft_choice_of), the same split `set fft`
           uses -- parser checks the shape, applier the value. */
        char text[32];
        int consumed = 0;
        long v;
        char *end;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", text, &consumed) != 1) {
            set_error(error, error_cap, "fft requires a transform size");
            return -1;
        }
        for (i = (size_t)consumed; value_start[i] != '\0'; i++)
            if (!isspace((unsigned char)value_start[i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        errno = 0;
        v = strtol(text, &end, 10);
        if (end == text || *end != '\0' || errno == ERANGE) {
            set_error(error, error_cap, "transform size must be an integer");
            return -1;
        }
        out->type = VIEWER_COMMAND_FFT;
        out->value = (int)v;
        return 0;
    }
    if (strcmp(word, "scan") == 0) {
        static const struct {
            const char *name;
            enum viewer_scan scan;
        } targets[] = {
            { "fm",   VIEWER_SCAN_FM },
            { "lte",  VIEWER_SCAN_LTE },
            { "nr",   VIEWER_SCAN_NR },
            { "gsm",  VIEWER_SCAN_GSM },
            { "wifi", VIEWER_SCAN_WIFI },
            { "stop", VIEWER_SCAN_STOP }
        };
        char which[32];
        int which_consumed = 0;
        size_t k;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", which, &which_consumed) != 1) {
            set_error(error, error_cap, "scan requires fm, gsm, lte, nr, wifi or stop");
            return -1;
        }
        for (i = 0; value_start[which_consumed + i] != '\0'; i++) {
            if (!isspace((unsigned char)value_start[which_consumed + i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        }
        for (k = 0; k < sizeof(targets) / sizeof(targets[0]); k++)
            if (strcmp(which, targets[k].name) == 0) {
                out->type = VIEWER_COMMAND_SCAN;
                out->scan = targets[k].scan;
                return 0;
            }
        set_error(error, error_cap, "unrecognized scan target");
        return -1;
    }
    if (strcmp(word, "sweep") == 0) {
        char a[24], b[24], c[12];
        int consumed = 0;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        /* `sweep stop` first, since it is one word where the range form is
           three. */
        if (sscanf(value_start, "%23s%n", a, &consumed) == 1 &&
            strcmp(a, "stop") == 0) {
            for (i = (size_t)consumed; value_start[i] != '\0'; i++)
                if (!isspace((unsigned char)value_start[i])) {
                    set_error(error, error_cap, "unexpected trailing field");
                    return -1;
                }
            out->type = VIEWER_COMMAND_SWEEP;
            out->sweep_stop = 1;
            return 0;
        }
        consumed = 0;
        if (sscanf(value_start, "%23s %23s %11s%n", a, b, c, &consumed) != 3) {
            set_error(error, error_cap,
                      "sweep requires 'from to dwell' or 'stop'");
            return -1;
        }
        for (i = (size_t)consumed; value_start[i] != '\0'; i++)
            if (!isspace((unsigned char)value_start[i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        /* The three stay as text; survey_start() validates them with the same
           parse_frequency/parse_seconds `--survey-range` uses, and reports a
           bad value in the survey's own status line. */
        out->type = VIEWER_COMMAND_SWEEP;
        snprintf(out->sweep_from, sizeof(out->sweep_from), "%s", a);
        snprintf(out->sweep_to, sizeof(out->sweep_to), "%s", b);
        snprintf(out->sweep_dwell, sizeof(out->sweep_dwell), "%s", c);
        return 0;
    }
    if (strcmp(word, "survey") == 0) {
        /* The actions that are one word and carry nothing. */
        static const struct {
            const char *name;
            enum viewer_survey_action action;
        } plain[] = {
            { "save",      VIEWER_SURVEY_SAVE },
            { "back",      VIEWER_SURVEY_BACK },
            { "waterfall", VIEWER_SURVEY_WATERFALL },
            { "inspect",   VIEWER_SURVEY_INSPECT }
        };
        char action[16];
        int ac = 0;
        size_t k;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%15s%n", action, &ac) != 1) {
            set_error(error, error_cap,
                      "survey requires an action");
            return -1;
        }
        for (k = 0; k < sizeof(plain) / sizeof(plain[0]); k++) {
            if (strcmp(action, plain[k].name) != 0)
                continue;
            for (i = (size_t)ac; value_start[i] != '\0'; i++)
                if (!isspace((unsigned char)value_start[i])) {
                    set_error(error, error_cap, "unexpected trailing field");
                    return -1;
                }
            out->type = VIEWER_COMMAND_SURVEY;
            out->survey_action = plain[k].action;
            return 0;
        }
        if (strcmp(action, "around") == 0) {
            /* The dwell in the page's field, as `sweep` carries it. */
            int dc = 0;

            if (sscanf(value_start + ac, "%11s%n", out->sweep_dwell, &dc) == 1)
                ac += dc;
            for (i = (size_t)ac; value_start[i] != '\0'; i++)
                if (!isspace((unsigned char)value_start[i])) {
                    set_error(error, error_cap, "unexpected trailing field");
                    return -1;
                }
            out->type = VIEWER_COMMAND_SURVEY;
            out->survey_action = VIEWER_SURVEY_AROUND;
            return 0;
        }
        if (strcmp(action, "zoom") == 0) {
            int zc = 0;

            if (sscanf(value_start + ac, "%23s %23s %11s%n", out->sweep_from,
                       out->sweep_to, out->sweep_dwell, &zc) != 3) {
                set_error(error, error_cap,
                          "survey zoom requires 'from to dwell'");
                return -1;
            }
            for (i = (size_t)(ac + zc); value_start[i] != '\0'; i++)
                if (!isspace((unsigned char)value_start[i])) {
                    set_error(error, error_cap, "unexpected trailing field");
                    return -1;
                }
            out->type = VIEWER_COMMAND_SURVEY;
            out->survey_action = VIEWER_SURVEY_ZOOM;
            return 0;
        }
        /* The two that go on until they are told to stop. */
        if (strcmp(action, "watch") == 0 || strcmp(action, "ask") == 0) {
            int watch = action[0] == 'w';
            char *after = value_start + ac;
            char sub[16];
            int sc = 0;

            while (*after == ' ' || *after == '\t')
                after++;
            if (*after == '\0') {
                out->type = VIEWER_COMMAND_SURVEY;
                out->survey_action = watch ? VIEWER_SURVEY_WATCH
                                           : VIEWER_SURVEY_ASK;
                return 0;
            }
            if (sscanf(after, "%15s%n", sub, &sc) == 1 &&
                strcmp(sub, "stop") == 0) {
                for (i = (size_t)sc; after[i] != '\0'; i++)
                    if (!isspace((unsigned char)after[i])) {
                        set_error(error, error_cap, "unexpected trailing field");
                        return -1;
                    }
                out->type = VIEWER_COMMAND_SURVEY;
                out->survey_action = watch ? VIEWER_SURVEY_WATCH_STOP
                                           : VIEWER_SURVEY_ASK_STOP;
                return 0;
            }
            set_error(error, error_cap,
                      watch ? "survey watch takes nothing or 'stop'"
                            : "survey ask takes nothing or 'stop'");
            return -1;
        }
        if (strcmp(action, "site") == 0 || strcmp(action, "antenna") == 0) {
            char *rest = value_start + ac;

            while (*rest == ' ' || *rest == '\t')
                rest++;
            /* The rest of the line is the value, spaces and all -- a site name
               is "home sala estar" as readily as one word. The whole line's
               trailing whitespace was already trimmed, so `rest` ends clean. */
            if (*rest == '\0') {
                set_error(error, error_cap,
                          "survey site/antenna needs a name");
                return -1;
            }
            out->type = VIEWER_COMMAND_SURVEY;
            out->survey_action = strcmp(action, "site") == 0
                                     ? VIEWER_SURVEY_SITE
                                     : VIEWER_SURVEY_ANTENNA;
            snprintf(out->survey_text, sizeof(out->survey_text), "%s", rest);
            return 0;
        }
        set_error(error, error_cap,
                  "survey takes ask, watch[ stop], save, around, back, "
                  "waterfall, inspect, site or antenna");
        return -1;
    }
    if (strcmp(word, "select") == 0) {
        static const struct {
            const char *name;
            enum viewer_select select;
        } kinds[] = {
            { "arfcn",     VIEWER_SELECT_ARFCN },
            { "cell",      VIEWER_SELECT_CELL },
            { "candidate", VIEWER_SELECT_CANDIDATE }
        };
        char kind[32], text[32];
        int kind_consumed = 0, text_consumed = 0;
        size_t k;
        long v;
        char *end;

        value_start = buf + word_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", kind, &kind_consumed) != 1) {
            set_error(error, error_cap,
                      "select requires a kind and an index");
            return -1;
        }
        value_start += kind_consumed;
        while (*value_start == ' ' || *value_start == '\t')
            value_start++;
        if (sscanf(value_start, "%31s%n", text, &text_consumed) != 1) {
            set_error(error, error_cap, "select requires an index");
            return -1;
        }
        for (i = 0; value_start[text_consumed + i] != '\0'; i++) {
            if (!isspace((unsigned char)value_start[text_consumed + i])) {
                set_error(error, error_cap, "unexpected trailing field");
                return -1;
            }
        }
        errno = 0;
        v = strtol(text, &end, 10);
        if (end == text || *end != '\0' || errno == ERANGE || v < 0 ||
            v > 100000) {
            set_error(error, error_cap, "index must be a non-negative integer");
            return -1;
        }
        for (k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++)
            if (strcmp(kind, kinds[k].name) == 0) {
                out->type = VIEWER_COMMAND_SELECT;
                out->select = kinds[k].select;
                out->value = (int)v;
                return 0;
            }
        set_error(error, error_cap, "unrecognized select kind");
        return -1;
    }
    if (strcmp(word, "tune") != 0) {
        set_error(error, error_cap, "unrecognized command");
        return -1;
    }

    value_start = buf + word_consumed;
    while (*value_start == ' ' || *value_start == '\t')
        value_start++;
    if (*value_start == '\0') {
        set_error(error, error_cap, "tune requires one frequency in Hz");
        return -1;
    }
    if (parse_hz(value_start, &out->hz, error, error_cap) < 0)
        return -1;
    out->type = VIEWER_COMMAND_TUNE;
    return 0;
}

/* No `default` in either switch: a command added without an answer here is a
   compiler warning rather than a silent no. */
int viewer_command_moves_receiver(const struct viewer_command *cmd) {
    switch (cmd->type) {
    case VIEWER_COMMAND_VIEW:
        return cmd->screen != VIEWER_SCREEN_GPS;
    case VIEWER_COMMAND_TUNE:
    case VIEWER_COMMAND_SELECT:
    case VIEWER_COMMAND_SWEEP:
    case VIEWER_COMMAND_SCAN:
        return 1;
    case VIEWER_COMMAND_CALIBRATE:
        return cmd->reference != VIEWER_CALIBRATE_STAGE &&
               cmd->reference != VIEWER_CALIBRATE_CLAIM;
    case VIEWER_COMMAND_SURVEY:
        /* Going back restores measurements, and leaves the tuning. */
        return cmd->survey_action != VIEWER_SURVEY_BACK &&
               cmd->survey_action != VIEWER_SURVEY_SAVE &&
               cmd->survey_action != VIEWER_SURVEY_SITE &&
               cmd->survey_action != VIEWER_SURVEY_ANTENNA &&
               cmd->survey_action != VIEWER_SURVEY_WATCH_STOP;
    case VIEWER_COMMAND_ACTION:
        switch (cmd->action) {
        case VIEWER_ACTION_FM_TUNE:
        case VIEWER_ACTION_SRD_TUNE:
        case VIEWER_ACTION_SRD_DOWN:
        case VIEWER_ACTION_SRD_UP:
        case VIEWER_ACTION_SRD_HOME:
        case VIEWER_ACTION_ADSB_HOME:
        case VIEWER_ACTION_GSM_BACK:
        case VIEWER_ACTION_LTE_BAND:
        case VIEWER_ACTION_LTE_READ_AGAIN:
        case VIEWER_ACTION_NR_CELL:
        case VIEWER_ACTION_NR_AT:
        case VIEWER_ACTION_WIFI_CHANNEL:
        case VIEWER_ACTION_WIFI_BAND:
            return 1;
        /* Which one Scan walks. */
        case VIEWER_ACTION_NR_BAND:
        /* Which cell is shown, on the tuning there is. */
        case VIEWER_ACTION_LTE_CELL:
        case VIEWER_ACTION_LTE_ANY:
        case VIEWER_ACTION_WIFI_SAVE:
        case VIEWER_ACTION_GSM_RECORD:
        case VIEWER_ACTION_LTE_RECORD:
        case VIEWER_ACTION_ADSB_RECORD:
        case VIEWER_ACTION_SRD_RECORD:
        case VIEWER_ACTION_SRD_AUTOSAVE:
        case VIEWER_ACTION_SIGNAL_OPEN:
        case VIEWER_ACTION_SIGNAL_SAVE:
        case VIEWER_ACTION_SIGNAL_REPORT:
        case VIEWER_ACTION_SIGNAL_CLOSE:
        case VIEWER_ACTION_GSM_FILTER:
        case VIEWER_ACTION_GSM_FNCFO:
        case VIEWER_ACTION_GSM_TRELLIS:
        case VIEWER_ACTION_ADSB_HOLD:
            return 0;
        }
        return 0;
    case VIEWER_COMMAND_SET:
    case VIEWER_COMMAND_APPLY:
    case VIEWER_COMMAND_CANCEL:
    case VIEWER_COMMAND_FFT:
        return 0;
    }
    return 0;
}
