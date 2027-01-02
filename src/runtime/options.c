#include "core/hertz.h"
#include "core/ppm.h"
#include "runtime/options.h"
#include "core/sdr_dsp.h"

#include "tech/gsm_dsp.h"
#include "tech/nr_scan.h"
#include "tech/wifi_channel.h"
#include "tech/wifi_phy.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The LTE sample grid, spelled here as an integer so this file stays free of
   the DSP headers -- the same reason parse_gsm_features takes its flags as
   arguments. lte_dsp.h derives it from 128 subcarriers of 15 kHz. */
#define LTE_SAMPLE_RATE_HZ_U32 1920000U

void usage(const char *program) {
    /* The description goes under its command rather than beside it: a column
       is aligned by counting the characters of a name an install can change. */
    fprintf(stderr,
            "Commands:\n"
            "  %s [web] [flags]\n"
            "      serves the browser Viewer and opens one at it\n"
            "      (--no-browser to not)\n"
            "  %s headless [flags]\n"
            "      prints to stdout -- pair with --decode, --survey,\n"
            "      --record-seconds, etc.\n"
            "\n", program, program);
    fprintf(stderr,
            "Usage: %s [--frequency Hz|K|M|G] [--sample-rate samples_per_second]\n"
            "          [--gain max|auto|dB] [--ppm number]\n"
            "          [--file capture.bin] [--device index]\n"
            "          [--view scope|survey|fm|gsm|adsb|tetra|srd|lte|nr|\n"
            "                  wifi|settings|calibration|gps]\n"
            "          [--record-seconds n] [--technology gsm|adsb|lte|fm|tetra|srd|wifi|raw]\n"
            "          [--debug-log FILE|-] [--survey-select n] [--fft points]\n"
            "          [--antenna name] [--site name]\n"
            "          [--arfcn 1-124] [--earfcn n] [--lte-scan band]\n"
            "          [--nr-scan band]\n"
            "          [--gsm-features list]\n"
            "          [--dc-filter on|off]\n"
            "          [--survey-range low:high] [--survey-dwell seconds]\n"
            "          [--duration n] [--once] [--decode]\n"
            "          [--list-devices]\n"
            "\n"
            "  --view            web: the tab the browser opens on\n"
            "  --record-seconds  record raw I/Q to captures/ from startup,\n"
            "                    with a .json sidecar describing the tuning\n"
            "  --lte-chain       walk the LTE decode chain over a live cell,\n"
            "                    printing what every stage produced per block\n"
            "  --lte-chain-band  scan this band and walk its strongest cell\n"
            "  --lte-chain-seconds  how long to walk it for\n"
            "  --calibrate       gsm|lte|gps|auto: measure the receiver's\n"
            "                    frequency error, printing\n"
            "                    every step. auto looks for a GSM broadcast\n"
            "                    carrier first and an LTE band only if there\n"
            "                    is none. gps needs a receiver with a GPS\n"
            "                    that has a fix\n"
            "  --calibrate-band  scan this LTE band and use its strongest cell\n"
            "  --calibrate-seconds  give up after this long if it never locks\n"
            "  --survey-watch    keep sweeping this many times, folding each\n"
            "                    into the site's history and saying what changed\n"
            "  --survey-save     write the sweep to surveys/ and fold it into\n"
            "                    what the site has heard, as Save does\n"
            "  --survey-confirm  after a --survey-range sweep, ask again about\n"
            "                    every signal it found, and say which held up\n"
            "  --antenna         name the antenna in use; saved, and reported\n"
            "                    by a survey so two sweeps can be compared\n"
            "  --site            name where the receiver is; saved likewise. A\n"
            "                    survey taken somewhere else is not a baseline\n"
            "  --ppm             apply this correction, to a hundredth, for this\n"
            "                    run only; it does not replace a stored\n"
            "                    calibration\n"
            "  --claim-calibration  store it: --ppm with this writes the\n"
            "                    correction down for this receiver at this\n"
            "                    site, and alone it claims a legacy one\n"
            "  --technology      what that recording is labelled; defaults to\n"
            "                    --view, or raw when there is no view\n"
            "  --duration        quit after n seconds\n"
            "  --arfcn           tune to a GSM 900 downlink channel (its\n"
            "                    carrier sits 400 kHz above the tuned centre)\n"
            "  --earfcn          tune to an LTE downlink carrier, centred on\n"
            "                    it, and set the 1.92 MS/s LTE sample grid; a\n"
            "                    --file may be at 2, 4, 8 or 16 times that\n"
            "  --lte-scan        headless: walk an LTE band's channels and\n"
            "                    print the cells found (band 1, 3, 7, 8, 20 or\n"
            "                    28, as far as the receiver reaches)\n"
            "  --nr-scan         headless: walk a 5G band and print the cells\n"
            "                    found, what their broadcast says and whose\n"
            "                    they are (band 1, 3, 7, 28, 38 or 78). Bands\n"
            "                    38 and 78 need a receiver that samples at\n"
            "                    15.36 MS/s, the others at 7.68, and all of\n"
            "                    them at 30.72 for whose. Or a --file at one\n"
            "                    of those rates, with its --frequency and\n"
            "                    --sample-rate\n"
            "  --wifi-scan 2.4|5 headless: listen to each WiFi channel of a\n"
            "                    band and print the networks heard, without\n"
            "                    their names or addresses. Needs a receiver\n"
            "                    that samples at 20 MS/s, as --technology wifi\n"
            "                    --decode does on the channel of --frequency\n"
            "  --wifi-names      with either, print the names and addresses\n"
            "  --gsm-features    SCH decoder refinements to enable: any of\n"
            "                    filter,finecfo,trellis, or none (default all)\n"
            "  --dc-filter       spectrum/waterfall DC-spike removal\n"
            "  --survey-range    sweep this range, with --survey or on the\n"
            "                    browser's Survey tab, for example 88M:108M\n"
            "  --survey-dwell    seconds to sit on each step; longer catches\n"
            "                    transmitters that are not always on\n"
            "  --once            play a capture through once instead of looping\n"
            "  --decode          headless: print decoded messages to stdout\n"
            "  --serve-port      the `web` Viewer link's port;\n"
            "                    defaults to 8765 (ADR-0027)\n"
            "  --serve-bind      any|ADDRESS -- bind beyond loopback (every\n"
            "                    interface, or one), reaching a LAN; requires\n"
            "                    --serve-token or --no-token, since the bind\n"
            "                    address is no longer the whole authorization\n"
            "                    boundary (ADR-0027's 2026-09-17 amendment)\n"
            "  --serve-token     a shared secret every request must carry as\n"
            "                    ?token=... once --serve-bind leaves loopback;\n"
            "                    at least 8 characters, letters/digits/-/_ only\n"
            "  --no-token       explicitly run --serve-bind with no token at\n"
            "                    all: reachable with no authentication\n"
            "                    whatsoever by anything that can reach the port\n"
            "  --serve-retune-after  SECONDS:HZ -- a scripted one-shot retune\n"
            "                    during `web`, for testing the tuning\n"
            "                    generation; not a Viewer command\n"
            "  --no-browser      web: serve the Viewer, open no browser at it\n"
            "  --driver KIND     auto (default), rtl or soapy -- the backend\n"
            "                    the receiver is opened through; auto prefers an\n"
            "                    RTL-SDR and falls back to soapy (USRP/B210 and\n"
            "                    anything else SoapySDR covers) when none is found\n"
            "  --list-devices    print the receivers found, and exit\n"
            "  --version         print the version, and exit\n",
            program);
    printf("\nThe environment answers the same questions the command line\n"
           "does, for a launcher or a unit file that cannot reach it. A flag\n"
           "beats a variable beats the config file, and a refusal beats a\n"
           "request.\n"
           "  SDRPROBE_SITE             as --site\n"
           "  SDRPROBE_ANTENNA          as --antenna\n"
           "  SDRPROBE_RECEIVER_LABEL   as --receiver-label\n"
           "  SDRPROBE_NO_BROWSER       as --no-browser\n"
           "An empty value is no value: it is ignored, rather than taken as\n"
           "an answer.\n");
}

int parse_int(const char *text, int *value) {
    char *end = NULL;
    long parsed;
    if (!text || !text[0])
        return -1;
    errno = 0;
    parsed = strtol(text, &end, 10);
    if (errno || !end || *end || parsed < INT_MIN || parsed > INT_MAX)
        return -1;
    *value = (int)parsed;
    return 0;
}

int parse_u32(const char *text, uint32_t *value) {
    char *end = NULL;
    unsigned long long parsed;

    if (!text || !text[0] || text[0] == '-' || text[0] == '+')
        return -1;
    errno = 0;
    parsed = strtoull(text, &end, 10);
    if (errno || !end || *end || parsed == 0 || parsed > UINT32_MAX)
        return -1;
    *value = (uint32_t)parsed;
    return 0;
}

int parse_frequency(const char *text, hertz *value) {
    char *end = NULL;
    double parsed;
    double multiplier = 1.0;
    double hz;

    if (!text || !text[0] || text[0] == '-' || text[0] == '+')
        return -1;
    errno = 0;
    parsed = strtod(text, &end);
    if (errno || !end || end == text || !isfinite(parsed) || parsed <= 0.0)
        return -1;
    if (*end) {
        if (end[1])
            return -1;
        switch (*end) {
        case 'k':
        case 'K':
            multiplier = 1000.0;
            break;
        case 'm':
        case 'M':
            multiplier = 1000000.0;
            break;
        case 'g':
        case 'G':
            multiplier = 1000000000.0;
            break;
        default:
            return -1;
        }
    }
    hz = parsed * multiplier;
    if (!isfinite(hz) || hz < 1.0 || hz > HERTZ_MAX ||
        fabs(hz - round(hz)) > 1e-6)
        return -1;
    *value = hertz_of(hz);
    return 0;
}

int parse_numeric_gain(const char *text, int *tenths) {
    const char *p = text;
    char *end = NULL;
    double value;
    double scaled;
    long long rounded;
    int digits = 0;
    int dots = 0;

    if (!p || !*p)
        return -1;
    if (*p == '+' || *p == '-')
        p++;
    for (; *p; p++) {
        if (*p >= '0' && *p <= '9') {
            digits++;
        } else if (*p == '.' && !dots) {
            dots++;
        } else {
            return -1;
        }
    }
    if (!digits)
        return -1;

    errno = 0;
    value = strtod(text, &end);
    if (errno || !end || *end || !isfinite(value))
        return -1;
    scaled = value * 10.0;
    if (scaled < (double)INT_MIN || scaled > (double)INT_MAX)
        return -1;
    rounded = llround(scaled);
    if (fabs(scaled - (double)rounded) > 1e-7)
        return -1;
    *tenths = (int)rounded;
    return 0;
}

int parse_seconds(const char *text, double *value) {
    char *end = NULL;
    double parsed;

    if (!text || !text[0])
        return -1;
    errno = 0;
    parsed = strtod(text, &end);
    if (errno || !end || *end || !isfinite(parsed) || parsed <= 0.0 ||
        parsed > MAX_RUN_SECONDS)
        return -1;
    *value = parsed;
    return 0;
}

int parse_view(const char *text, enum start_view *view) {
    static const struct {
        const char *name;
        enum start_view view;
    } names[] = {
        { "scope", START_VIEW_SCOPE },
        /* What the Scope opens on, by the names it had in the window. */
        { "spectrum", START_VIEW_SCOPE },
        { "waterfall", START_VIEW_SCOPE },
        { "survey", START_VIEW_SURVEY },
        { "gsm", START_VIEW_GSM },
        { "adsb", START_VIEW_ADSB },
        { "lte", START_VIEW_LTE },
        { "nr", START_VIEW_NR },
        { "wifi", START_VIEW_WIFI },
        { "fm", START_VIEW_FM },
        { "tetra", START_VIEW_TETRA },
        { "srd", START_VIEW_SRD },
        { "calibration", START_VIEW_CALIBRATION },
        { "settings", START_VIEW_SETTINGS },
        { "gps", START_VIEW_GPS }
    };

    if (!text)
        return -1;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(text, names[i].name) == 0) {
            *view = names[i].view;
            return 0;
        }
    }
    return -1;
}

int parse_gsm_features(const char *text, int filter_flag, int finecfo_flag,
                       int trellis_flag, int *mask) {
    char buffer[64];
    char *token;
    char *save = NULL;

    if (!text || !text[0] || strlen(text) >= sizeof(buffer))
        return -1;
    snprintf(buffer, sizeof(buffer), "%s", text);
    *mask = 0;
    if (strcmp(buffer, "none") == 0)
        return 0;
    for (token = strtok_r(buffer, ",", &save); token;
         token = strtok_r(NULL, ",", &save)) {
        if (strcmp(token, "filter") == 0)
            *mask |= filter_flag;
        else if (strcmp(token, "finecfo") == 0)
            *mask |= finecfo_flag;
        else if (strcmp(token, "trellis") == 0)
            *mask |= trellis_flag;
        else
            return -1;
    }
    return 0;
}

int parse_switch(const char *text, int *value) {
    if (!text)
        return -1;
    if (strcmp(text, "on") == 0) {
        *value = 1;
        return 0;
    }
    if (strcmp(text, "off") == 0) {
        *value = 0;
        return 0;
    }
    return -1;
}

/* The flags that went with the window, refused by name: "unknown" would leave
   somebody's script looking for a typing mistake. */
static int flag_gone_with_window(const char *option) {
    static const char *const gone[] = {
        "--screenshot", "--analysis", "--zoom", "--fm-play", "--fm-scan",
        "--survey-band", "--survey-bands", "--startup", "--no-startup"
    };

    for (size_t i = 0; i < sizeof(gone) / sizeof(gone[0]); i++)
        if (strcmp(option, gone[i]) == 0)
            return 1;
    return 0;
}

/* Which run was asked for: one, or a refusal that names the second. */
static int settle_run(struct options *options) {
    const struct {
        const char *name;
        int asked;
        enum scripted_run run;
    } runs[] = {
        { "--decode", options->decode, RUN_ACQUIRE },
        { "--survey", options->survey_report, RUN_SURVEY },
        { "--calibrate", options->calibrate != 0, RUN_CALIBRATE },
        { "--lte-chain", options->lte_chain, RUN_LTE_CHAIN },
        { "--lte-scan", options->lte_scan_band, RUN_LTE_SCAN },
        { "--nr-scan", options->nr_scan_band, RUN_NR_SCAN },
        { "--wifi-scan", options->wifi_scan, RUN_WIFI_SCAN }
    };
    const char *first = NULL;
    size_t i;

    for (i = 0; i < sizeof(runs) / sizeof(runs[0]); i++) {
        if (!runs[i].asked)
            continue;
        if (options->command != COMMAND_HEADLESS) {
            snprintf(options->refusal, sizeof(options->refusal),
                     "%s prints what it finds and needs \"headless\" first",
                     runs[i].name);
            return -1;
        }
        if (first) {
            snprintf(options->refusal, sizeof(options->refusal),
                     "%s and %s are each a run of their own; ask for one",
                     first, runs[i].name);
            return -1;
        }
        first = runs[i].name;
        options->run = runs[i].run;
    }
    return 0;
}

int parse_options(int argc, char **argv, struct options *options) {
    int headless;
    int frequency_seen = 0;
    int sample_rate_seen = 0;
    int file_seen = 0;
    int device_seen = 0;
    int driver_seen = 0;
    int view_seen = 0;
    int record_seen = 0;
    int duration_seen = 0;
    int first_flag = 1;

    memset(options, 0, sizeof(*options));
    options->remove_dc = 1;
    options->frequency = DEFAULT_FREQUENCY;
    options->sample_rate = DEFAULT_SAMPLE_RATE;
    options->gain_kind = GAIN_REQUEST_DEFAULT;

    /*
     * The command word, recognised only here: `argv[1]`, and only when it
     * does not begin with `-`. Nowhere else in the line is a bare word ever
     * legal -- the loop's own final `else` already refuses one -- so there
     * is no positional argument this can collide with. `command` stays
     * `COMMAND_WEB` (0, what the memset above already gave it) for everything
     * else, `--frequency 100M` included.
     */
    if (argc >= 2 && argv[1][0] != '-') {
        if (strcmp(argv[1], "headless") == 0) {
            options->command = COMMAND_HEADLESS;
            first_flag = 2;
        } else if (strcmp(argv[1], "web") == 0) {
            options->command = COMMAND_WEB;
            first_flag = 2;
        } else {
            /* Not a flag and not a known command -- refused by name rather
               than folded into the silent "unknown argument" every bad
               `--flag` gets below, because this is the one case the parser
               can say what the reader was reaching for. */
            options->unknown_command = argv[1];
            return -1;
        }
    }

    for (int i = first_flag; i < argc; i++) {
        const char *option = argv[i];
        const char *argument;

        if (strcmp(option, "--frequency") == 0) {
            if (frequency_seen || i + 1 >= argc)
                return -1;
            argument = argv[++i];
            if (parse_frequency(argument, &options->frequency) < 0)
                return -1;
            frequency_seen = 1;
        } else if (strcmp(option, "--sample-rate") == 0) {
            if (sample_rate_seen || i + 1 >= argc)
                return -1;
            argument = argv[++i];
            if (parse_u32(argument, &options->sample_rate) < 0)
                return -1;
            sample_rate_seen = 1;
        } else if (strcmp(option, "--gain") == 0) {
            if (options->gain_seen || i + 1 >= argc)
                return -1;
            argument = argv[++i];
            if (strcmp(argument, "max") == 0) {
                options->gain_kind = GAIN_REQUEST_MAX;
            } else if (strcmp(argument, "auto") == 0) {
                options->gain_kind = GAIN_REQUEST_AUTO;
            } else {
                if (parse_numeric_gain(argument, &options->gain_tenths) < 0)
                    return -1;
                options->gain_kind = GAIN_REQUEST_NUMERIC;
            }
            options->gain_seen = 1;
        } else if (strcmp(option, "--file") == 0) {
            if (file_seen || i + 1 >= argc)
                return -1;
            options->file_path = argv[++i];
            if (!options->file_path[0])
                return -1;
            file_seen = 1;
        } else if (strcmp(option, "--device") == 0) {
            if (device_seen || i + 1 >= argc ||
                parse_int(argv[++i], &options->device_index) < 0 ||
                options->device_index < 0 || options->device_index > 31)
                return -1;
            device_seen = 1;
        } else if (strcmp(option, "--driver") == 0) {
            if (driver_seen || i + 1 >= argc)
                return -1;
            argument = argv[++i];
            if (strcmp(argument, "auto") == 0)
                options->driver = DEVICE_DRIVER_AUTO;
            else if (strcmp(argument, "rtl") == 0 ||
                     strcmp(argument, "rtlsdr") == 0)
                options->driver = DEVICE_DRIVER_RTLSDR;
            else if (strcmp(argument, "soapy") == 0)
                options->driver = DEVICE_DRIVER_SOAPY;
            else
                return -1;
            driver_seen = 1;
        } else if (strcmp(option, "--view") == 0) {
            if (view_seen || i + 1 >= argc ||
                parse_view(argv[++i], &options->view) < 0)
                return -1;
            view_seen = 1;
        } else if (strcmp(option, "--survey-range") == 0) {
            /* LOW:HIGH, each in the same spellings --frequency takes. */
            if (options->survey_seen || i + 1 >= argc)
                return -1;
            const char *text = argv[++i];
            const char *colon = strchr(text, ':');
            char low[32];
            if (!colon || (size_t)(colon - text) >= sizeof(low))
                return -1;
            memcpy(low, text, (size_t)(colon - text));
            low[colon - text] = '\0';
            if (parse_frequency(low, &options->survey_from_hz) < 0 ||
                parse_frequency(colon + 1, &options->survey_to_hz) < 0 ||
                options->survey_to_hz <= options->survey_from_hz)
                return -1;
            options->survey_seen = 1;
            options->view = START_VIEW_SURVEY;
        } else if (strcmp(option, "--survey-dwell") == 0) {
            if (options->survey_dwell_seconds > 0.0 || i + 1 >= argc ||
                parse_seconds(argv[++i], &options->survey_dwell_seconds) < 0)
                return -1;
        } else if (strcmp(option, "--lte-scan") == 0) {
            if (options->lte_scan_band || i + 1 >= argc ||
                parse_int(argv[++i], &options->lte_scan_band) < 0)
                return -1;
            /* Which bands can be scanned is the receiver's to say, and it is
               not open yet; lte_scan_begin() refuses one it cannot reach. */
            if (options->lte_scan_band < 1 || options->lte_scan_band > 100)
                return -1;
        } else if (strcmp(option, "--nr-scan") == 0) {
            if (options->nr_scan_band || i + 1 >= argc ||
                parse_int(argv[++i], &options->nr_scan_band) < 0 ||
                !nr_band_for_number(options->nr_scan_band))
                return -1;
        } else if (strcmp(option, "--wifi-scan") == 0) {
            if (options->wifi_scan || i + 1 >= argc)
                return -1;
            i++;
            if (!strcmp(argv[i], "2.4"))
                options->wifi_scan = WIFI_BAND_24;
            else if (!strcmp(argv[i], "5"))
                options->wifi_scan = WIFI_BAND_5;
            else
                return -1;
        } else if (strcmp(option, "--wifi-names") == 0) {
            options->wifi_names = 1;
        } else if (strcmp(option, "--earfcn") == 0) {
            /* The range is every band the module knows, checked properly
               against the table in main(); this only refuses what could not
               be a channel number at all. */
            if (options->earfcn || i + 1 >= argc ||
                parse_int(argv[++i], &options->earfcn) < 0 ||
                options->earfcn < 0 || options->earfcn > 65535)
                return -1;
            if (options->earfcn == 0)
                return -1;
        } else if (strcmp(option, "--arfcn") == 0) {
            if (options->arfcn || i + 1 >= argc ||
                parse_int(argv[++i], &options->arfcn) < 0 ||
                options->arfcn < 1 || options->arfcn > 124)
                return -1;
        } else if (strcmp(option, "--gsm-features") == 0) {
            if (options->gsm_features_seen || i + 1 >= argc ||
                parse_gsm_features(argv[++i], GSM_OPT_FILTER, GSM_OPT_FINECFO,
                                   GSM_OPT_TRELLIS,
                                   &options->gsm_features) < 0)
                return -1;
            options->gsm_features_seen = 1;
        } else if (strcmp(option, "--dc-filter") == 0) {
            if (i + 1 >= argc || parse_switch(argv[++i], &options->remove_dc) < 0)
                return -1;
        } else if (strcmp(option, "--decode") == 0) {
            if (options->decode)
                return -1;
            options->decode = 1;
        } else if (strcmp(option, "--survey") == 0) {
            if (options->survey_report)
                return -1;
            options->survey_report = 1;
        } else if (strcmp(option, "--serve-port") == 0) {
            uint32_t port;

            if (options->serve_port || i + 1 >= argc ||
                parse_u32(argv[++i], &port) < 0 || port == 0 || port > 65535)
                return -1;
            options->serve_port = (int)port;
        } else if (strcmp(option, "--serve-bind") == 0) {
            /* ADR-0027's amendment: "any" (every interface) or a literal
               IPv4 address (one interface's own). Loopback needs no flag
               and stays the default; this option exists to leave it. */
            struct in_addr parsed;

            if (options->serve_bind_kind != SERVE_BIND_LOOPBACK ||
                i + 1 >= argc) {
                snprintf(options->refusal,
                        sizeof(options->refusal),
                        "--serve-bind needs a value (\"any\" or an IPv4 "
                        "address), and only once");
                return -1;
            }
            options->serve_bind_text = argv[++i];
            if (strcmp(options->serve_bind_text, "any") == 0) {
                options->serve_bind_kind = SERVE_BIND_ANY;
            } else if (inet_pton(AF_INET, options->serve_bind_text,
                                 &parsed) == 1) {
                options->serve_bind_kind = SERVE_BIND_ADDRESS;
                options->serve_bind_addr = ntohl(parsed.s_addr);
            } else {
                /* neither "any" nor a parseable IPv4 address */
                snprintf(options->refusal,
                        sizeof(options->refusal),
                        "--serve-bind \"%.90s\" is neither \"any\" nor a "
                        "parseable IPv4 address",
                        options->serve_bind_text);
                return -1;
            }
        } else if (strcmp(option, "--serve-token") == 0) {
            /* Required alongside --serve-bind (checked once, after the
               loop, rather than here -- the two flags can arrive in
               either order). Every request must then carry this exact
               string as `?token=...`, unescaped, so the charset is
               restricted to what a URL query string needs no encoding
               for: this is not a URL parser and must not become one
               (viewer_link.c's own token_authorized() states the same
               principle about reading one back). */
            const char *p;
            size_t token_len;

            if (options->serve_token || i + 1 >= argc) {
                snprintf(options->refusal,
                        sizeof(options->refusal),
                        "--serve-token needs a value, and only once");
                return -1;
            }
            options->serve_token = argv[++i];
            token_len = strlen(options->serve_token);
            if (token_len < 8 || token_len > 128) {
                /* too short to be a secret, or too long for the fixed
                   buffers a printed URL uses */
                snprintf(options->refusal,
                        sizeof(options->refusal),
                        "--serve-token must be 8-128 characters (got %zu)",
                        token_len);
                return -1;
            }
            for (p = options->serve_token; *p; p++)
                if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                      (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) {
                    snprintf(options->refusal,
                            sizeof(options->refusal),
                            "--serve-token may only contain letters, "
                            "digits, - or _ (found '%c')", *p);
                    return -1;
                }
        } else if (strcmp(option, "--no-token") == 0) {
            /* An explicit acknowledgement, not an inference from silence
               (the same shape --ppm's provenance guard is): --serve-bind
               beyond loopback is refused with neither this nor a real
               token, so reaching it means the operator typed the words
               "run with no authentication at all", not merely omitted
               --serve-token. */
            if (options->serve_allow_no_token)
                return -1;
            options->serve_allow_no_token = 1;
        } else if (strcmp(option, "--serve-retune-after") == 0) {
            /* SECONDS:HZ, the same "A:B" shape --survey-range already
               takes. */
            char text[64];
            char *colon;

            if (options->serve_retune_after_seconds > 0.0 || i + 1 >= argc)
                return -1;
            snprintf(text, sizeof(text), "%s", argv[++i]);
            colon = strchr(text, ':');
            if (!colon)
                return -1;
            *colon = '\0';
            if (parse_seconds(text, &options->serve_retune_after_seconds) < 0 ||
                options->serve_retune_after_seconds <= 0.0 ||
                parse_frequency(colon + 1, &options->serve_retune_to_hz) < 0)
                return -1;
        } else if (strcmp(option, "--once") == 0) {
            if (options->play_once)
                return -1;
            options->play_once = 1;
        } else if (strcmp(option, "--fft") == 0) {
            if (options->fft_size || i + 1 >= argc)
                return -1;
            if (parse_int(argv[++i], &options->fft_size) < 0 ||
                !sdr_dsp_fft_size_valid(options->fft_size))
                return -1;
        } else if (strcmp(option, "--survey-select") == 0) {
            if (options->survey_select || i + 1 >= argc)
                return -1;
            if (parse_int(argv[++i], &options->survey_select) < 0 ||
                options->survey_select < 1)
                return -1;
        } else if (strcmp(option, "--debug-log") == 0) {
            if (options->debug_log || i + 1 >= argc)
                return -1;
            options->debug_log = argv[++i];
            if (!*options->debug_log)
                return -1;
        } else if (strcmp(option, "--technology") == 0) {
            if (options->technology || i + 1 >= argc)
                return -1;
            options->technology = argv[++i];
            if (strcmp(options->technology, "gsm") != 0 &&
                strcmp(options->technology, "adsb") != 0 &&
                strcmp(options->technology, "lte") != 0 &&
                strcmp(options->technology, "tetra") != 0 &&
                strcmp(options->technology, "fm") != 0 &&
                strcmp(options->technology, "srd") != 0 &&
                strcmp(options->technology, "wifi") != 0 &&
                strcmp(options->technology, "raw") != 0)
                return -1;
        } else if (strcmp(option, "--survey-save") == 0) {
            options->survey_save = 1;
        } else if (strcmp(option, "--survey-confirm") == 0) {
            options->survey_confirm = 1;
        } else if (strcmp(option, "--lte-chain") == 0) {
            options->lte_chain = 1;
        } else if (strcmp(option, "--lte-chain-band") == 0) {
            long band;
            char *end;
            if (options->lte_chain_band || i + 1 >= argc)
                return -1;
            band = strtol(argv[++i], &end, 10);
            if (*end || band < 1 || band > 100)
                return -1;
            options->lte_chain_band = (int)band;
        } else if (strcmp(option, "--lte-chain-seconds") == 0) {
            if (options->lte_chain_seconds > 0.0 || i + 1 >= argc ||
                parse_seconds(argv[++i], &options->lte_chain_seconds) < 0 ||
                options->lte_chain_seconds <= 0.0)
                return -1;
        } else if (strcmp(option, "--calibrate") == 0) {
            if (options->calibrate || i + 1 >= argc)
                return -1;
            if (!strcmp(argv[i + 1], "gsm"))
                options->calibrate = CALIBRATE_GSM;
            else if (!strcmp(argv[i + 1], "lte"))
                options->calibrate = CALIBRATE_LTE;
            else if (!strcmp(argv[i + 1], "auto"))
                /* What the browser's Auto runs: GSM 900 for a broadcast
                   carrier, and an LTE band only if there is none. A new value
                   rather than a change to what the two existing ones mean. */
                options->calibrate = CALIBRATE_AUTO;
            else if (!strcmp(argv[i + 1], "gps"))
                options->calibrate = CALIBRATE_GPS;
            else
                return -1;
            i++;
        } else if (strcmp(option, "--calibrate-band") == 0) {
            long band;
            char *end;
            if (options->calibrate_band || i + 1 >= argc)
                return -1;
            band = strtol(argv[++i], &end, 10);
            if (*end || band < 1 || band > 100)
                return -1;
            options->calibrate_band = (int)band;
        } else if (strcmp(option, "--calibrate-seconds") == 0) {
            if (options->calibrate_seconds > 0.0 || i + 1 >= argc ||
                parse_seconds(argv[++i], &options->calibrate_seconds) < 0 ||
                options->calibrate_seconds <= 0.0)
                return -1;
        } else if (strcmp(option, "--survey-watch") == 0) {
            long sweeps;
            char *end;
            if (options->survey_watch || i + 1 >= argc)
                return -1;
            sweeps = strtol(argv[++i], &end, 10);
            if (*end || sweeps < 1 || sweeps > 100000)
                return -1;
            options->survey_watch = (int)sweeps;
        } else if (strcmp(option, "--antenna") == 0) {
            if (options->antenna || i + 1 >= argc || !*argv[i + 1])
                return -1;
            options->antenna = argv[++i];
        } else if (strcmp(option, "--site") == 0) {
            if (options->site || i + 1 >= argc || !*argv[i + 1])
                return -1;
            options->site = argv[++i];
        } else if (strcmp(option, "--receiver-label") == 0) {
            /* ADR-0018: a stable name for a receiver whose USB serial is
               missing or shared, which many of these dongles are. */
            if (options->receiver_label || i + 1 >= argc || !*argv[i + 1])
                return -1;
            options->receiver_label = argv[++i];
        } else if (strcmp(option, "--no-browser") == 0) {
            if (options->no_browser)
                return -1;
            options->no_browser = 1;
        } else if (strcmp(option, "--claim-calibration") == 0) {
            /* ADR-0018: claim a site-only correction for this receiver. The
               operator's explicit act, which is what the ADR requires instead
               of the program guessing. */
            if (options->claim_calibration)
                return -1;
            options->claim_calibration = 1;
        } else if (strcmp(option, "--record-seconds") == 0) {
            if (record_seen || i + 1 >= argc ||
                parse_seconds(argv[++i], &options->record_seconds) < 0)
                return -1;
            record_seen = 1;
        } else if (strcmp(option, "--duration") == 0) {
            if (duration_seen || i + 1 >= argc ||
                parse_seconds(argv[++i], &options->duration_seconds) < 0)
                return -1;
            duration_seen = 1;
        } else if (strcmp(option, "--version") == 0) {
            if (options->show_version)
                return -1;
            options->show_version = 1;
        } else if (strcmp(option, "--list-devices") == 0) {
            if (options->list_devices)
                return -1;
            options->list_devices = 1;
        } else if (strcmp(option, "--ppm") == 0) {
            if (options->ppm_seen || i + 1 >= argc ||
                ppm_parse(argv[++i], &options->ppm) < 0)
                return -1;
            options->ppm_seen = 1;
        } else {
            if (flag_gone_with_window(option))
                options->gone_option = option;
            return -1;
        }
    }

    headless = options->command == COMMAND_HEADLESS;
    options->serve = options->command == COMMAND_WEB;

    /*
     * ADR-0027's amendment: binding beyond loopback owes a token before it
     * allows control, not after -- so this is refused here rather than
     * left to start an unauthenticated listener a firewall happens to be
     * the only thing standing in front of. With `headless` the flag has
     * nothing to do and is left alone.
     */
    if (options->serve && options->serve_bind_kind != SERVE_BIND_LOOPBACK &&
        !options->serve_token && !options->serve_allow_no_token) {
        snprintf(options->refusal, sizeof(options->refusal),
                "--serve-bind beyond loopback requires --serve-token, or "
                "--no-token to say explicitly that none is wanted "
                "(ADR-0027's 2026-09-17 amendment)");
        return -1;
    }
    /* Naming a real token and then also declaring "no token" is a
       contradiction, not a preference between them -- refused rather
       than silently letting one win. */
    if (options->serve_token && options->serve_allow_no_token) {
        snprintf(options->refusal, sizeof(options->refusal),
                "--serve-token and --no-token contradict each other");
        return -1;
    }

    if (settle_run(options) < 0)
        return -1;
    if (options->file_path && options->gain_seen)
        return -1;
    if (options->file_path && device_seen)
        return -1;
    /* There is no browser to open on it. */
    if (headless && view_seen)
        return -1;
    /* --survey-range is what the browser's Survey tab sweeps, or what
       `headless --survey` does. */
    if (headless && options->survey_seen && !options->survey_report)
        return -1;
    if (options->survey_seen && view_seen &&
        options->view != START_VIEW_SURVEY)
        return -1;
    /* Asking again is about what a sweep found, so there has to be one. */
    if (options->survey_confirm && !options->survey_seen)
        return -1;
    /* The chain needs a cell to walk: an EARFCN, or a band to find one in. */
    if (options->lte_chain && !options->earfcn && !options->lte_chain_band)
        return -1;
    if (options->lte_chain && options->earfcn && options->lte_chain_band)
        return -1;
    if ((options->lte_chain_band || options->lte_chain_seconds > 0.0) &&
        !options->lte_chain)
        return -1;
    /*
     * A calibration needs to know what to point at: an ARFCN for GSM, and for
     * LTE either an EARFCN or a band to find one in.
     */
    if (options->calibrate == CALIBRATE_GSM && !options->arfcn)
        return -1;
    if (options->calibrate == CALIBRATE_LTE && !options->earfcn &&
        !options->calibrate_band)
        return -1;
    if (options->calibrate == CALIBRATE_LTE && options->earfcn && options->calibrate_band)
        return -1;   /* two answers to one question */
    if (options->calibrate_band && options->calibrate != CALIBRATE_LTE)
        return -1;
    if (options->calibrate_seconds > 0.0 && !options->calibrate)
        return -1;
    /* Saving is saving a sweep, so there has to be one. */
    if (options->survey_save && !options->survey_report)
        return -1;

    /* And a watch is a sweep repeated, so likewise. */
    if (options->survey_watch && !options->survey_seen)
        return -1;
    /* Both at once would ask again in the middle of a watch, retuning the
       receiver away from a sweep that is about to restart. */
    if (options->survey_watch && options->survey_confirm)
        return -1;
    /* An ARFCN is a frequency; naming both leaves no way to say which wins. */
    if (options->arfcn && frequency_seen)
        return -1;
    if (options->earfcn && frequency_seen)
        return -1;
    if (options->earfcn && options->arfcn)
        return -1;
    /* Looping is a property of playback. */
    if (options->play_once && !options->file_path)
        return -1;
    /* A band scan needs a receiver: a capture holds one tuning. */
    if (options->lte_scan_band && options->file_path)
        return -1;
    if (options->lte_scan_band && (options->earfcn || frequency_seen))
        return -1;
    /* A capture will do for this one, being one tuning of the band. */
    if (options->nr_scan_band) {
        if (options->earfcn || options->arfcn || options->technology ||
            options->record_seconds > 0.0)
            return -1;
        /* It sets a receiver's tuning and rate itself. */
        if (!options->file_path && (frequency_seen || sample_rate_seen))
            return -1;
        if (options->file_path && !frequency_seen)
            return -1;
        if (sample_rate_seen && !nr_scan_rate_ok(
                nr_band_for_number(options->nr_scan_band),
                options->sample_rate))
            return -1;
        if (options->file_path) {
            if (!sample_rate_seen)
                options->sample_rate = (uint32_t)nr_rate_hz(
                    nr_band_for_number(options->nr_scan_band)->spacing_khz);
            /* Asking again has to be of other samples. */
            options->play_once = 1;
        }
    }
    if (options->wifi_scan) {
        /* It sets the tuning and the rate itself, and a capture has one. */
        if (options->file_path || options->earfcn || options->arfcn ||
            options->technology || options->record_seconds > 0.0 ||
            frequency_seen || sample_rate_seen)
            return -1;
        options->technology = "wifi";
    }
    if (options->technology && strcmp(options->technology, "wifi") == 0) {
        if (!sample_rate_seen)
            options->sample_rate = WIFI_RATE_HZ;
        if (options->decode) {
            if (options->sample_rate != WIFI_RATE_HZ) {
                snprintf(options->refusal, sizeof(options->refusal),
                         "WiFi is decoded at 20 MS/s and at no other rate");
                return -1;
            }
            if (frequency_seen && !options->file_path &&
                !wifi_channel_of((double)options->frequency)) {
                snprintf(options->refusal, sizeof(options->refusal),
                         "%.3f MHz is not the middle of a WiFi channel",
                         (double)options->frequency / 1e6);
                return -1;
            }
            options->run = RUN_WIFI;
        }
    }
    if (options->wifi_names && options->run != RUN_WIFI &&
        options->run != RUN_WIFI_SCAN) {
        snprintf(options->refusal, sizeof(options->refusal),
                 "--wifi-names needs --wifi-scan or --technology wifi "
                 "--decode");
        return -1;
    }
    /* Sweeping a receiver needs to be told what to sweep -- the whole tuner
       takes four minutes and is nobody's intended default. A capture holds one
       tuning, so its own span is the only range there is. */
    if (options->survey_report && !options->file_path && !options->survey_seen)
        return -1;
    if (options->survey_report && options->file_path && options->survey_seen)
        return -1;
    /* A decode has to know which decoder to run. --technology names it; a
       channel number implies it. */
    if (options->decode && !options->technology && !options->arfcn &&
        !options->earfcn)
        return -1;
    if (options->arfcn) {
        if (options->technology && strcmp(options->technology, "gsm") != 0)
            return -1;
        options->technology = "gsm";
    }
    /* An EARFCN implies LTE, and LTE implies its own sample rate: 1.92 MS/s
    is 128 subcarriers of 15 kHz, and the module refuses anything else
       rather than resampling (ADR-0014). Setting it here means a capture
       recorded with --earfcn is on the right grid without being asked, and an
       explicit --sample-rate that disagrees is a contradiction rather than
       something to silently override. */
    if (options->earfcn) {
        if (options->technology && strcmp(options->technology, "lte") != 0)
            return -1;
        options->technology = "lte";
    }
    if (options->lte_scan_band) {
        if (options->technology && strcmp(options->technology, "lte") != 0)
            return -1;
        options->technology = "lte";
    }
    if (options->technology && strcmp(options->technology, "lte") == 0) {
        /* A capture may be of the whole cell, at 2, 4, 8 or 16 times that. A live
           run may not ask for it: the program borrows the wide rate itself,
           when it knows how wide the cell is (ADR-0030). */
        if (!sample_rate_seen)
            options->sample_rate = LTE_SAMPLE_RATE_HZ_U32;
        else if (options->sample_rate != LTE_SAMPLE_RATE_HZ_U32 &&
                 (!options->file_path ||
                  (options->sample_rate != 2 * LTE_SAMPLE_RATE_HZ_U32 &&
                   options->sample_rate != 4 * LTE_SAMPLE_RATE_HZ_U32 &&
                   options->sample_rate != 8 * LTE_SAMPLE_RATE_HZ_U32 &&
                   options->sample_rate != 16 * LTE_SAMPLE_RATE_HZ_U32)))
            return -1;
    }
    return 0;
}

int options_apply_environment(struct options *options,
                              const char *(*lookup)(const char *)) {
    const char *value;
    int applied = 0;

    if (!options || !lookup)
        return 0;

    /*
     * An empty variable is **not** a value.
     *
     * `SDRPROBE_SITE=` set by a unit file that forgot to fill it in must
     * leave the config's site alone -- the alternative is a misconfigured
     * launcher silently filing every sweep
     * under whatever site was last used, which is exactly the silent,
     * permanent mistake nobody notices.
     */
    value = lookup("SDRPROBE_SITE");
    if (value && *value && !options->site) {
        options->site = value;
        applied++;
    }
    value = lookup("SDRPROBE_ANTENNA");
    if (value && *value && !options->antenna) {
        options->antenna = value;
        applied++;
    }
    value = lookup("SDRPROBE_RECEIVER_LABEL");
    if (value && *value && !options->receiver_label) {
        options->receiver_label = value;
        applied++;
    }
    /* A flag is a presence rather than a value, so any non-empty setting is
       the request. "0" is deliberately not a way to turn it back on: the flag
       has no negation either. */
    value = lookup("SDRPROBE_NO_BROWSER");
    if (value && *value && !options->no_browser) {
        options->no_browser = 1;
        applied++;
    }
    return applied;
}

int browser_wanted(const struct options *options,
                   const char *(*lookup)(const char *)) {
    const char *display, *wayland;

    if (!options || !lookup)
        return 0;
    /* `headless` has stdout. */
    if (options->command != COMMAND_WEB)
        return 0;
    if (options->no_browser)
        return 0;
    /* `xdg-open` on a machine with nowhere to draw is a child process that
       fails in a way nobody watching stdout or stderr would ever see --
       worse than not trying, because it looks like nothing happened rather
       than like something was declined. */
    display = lookup("DISPLAY");
    wayland = lookup("WAYLAND_DISPLAY");
    if ((!display || !*display) && (!wayland || !*wayland))
        return 0;
    return 1;
}
