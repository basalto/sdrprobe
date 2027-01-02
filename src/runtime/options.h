#ifndef OPTIONS_H
#define OPTIONS_H

#include <stdint.h>

#include "core/hertz.h"

/*
 * Command-line options, and the text parsers behind them.
 *
 * Kept apart from the application because none of it touches application
 * state: these are pure text-to-value functions. The settings and calibration
 * panels reuse parse_int and parse_frequency to read their input fields, so a
 * frequency typed at the prompt and one typed into the UI are parsed by the
 * same code and accept the same spellings.
 */

/* Defaults match dump1090's ADS-B acquisition. */
#define DEFAULT_FREQUENCY 1090000000U
#define DEFAULT_SAMPLE_RATE 2000000U

/* Tenths of a dB. Well below the tuner maximum: a moderate manual gain keeps
   strong nearby signals out of saturation, and the receiver snaps this to the
   nearest gain it supports rather than rejecting it. */
#define DEFAULT_GAIN_TENTHS 300

/* Which tab the browser opens on. */
enum start_view {
    START_VIEW_DEFAULT = 0,     /* the Scope */
    START_VIEW_SCOPE,
    START_VIEW_SURVEY,
    START_VIEW_GSM,
    START_VIEW_ADSB,
    START_VIEW_LTE,
    START_VIEW_NR,
    START_VIEW_WIFI,
    START_VIEW_FM,
    START_VIEW_TETRA,
    START_VIEW_SRD,
    START_VIEW_CALIBRATION,
    START_VIEW_SETTINGS,
    START_VIEW_GPS
};

/*
 * Who is looking: a browser, or a script reading stdout. A command names this
 * and nothing else; every other question (a band, a capture, a technology)
 * stays a flag, because none of it changes who is looking.
 *
 * COMMAND_WEB is 0, so the memset `parse_options()` starts with already means
 * it: running with no command serves the Viewer (ADR-0029).
 *
 * `server` was a second word for this with `no_browser` set. One command and
 * a flag, rather than two words where only one took the flag.
 */
enum start_command {
    COMMAND_WEB = 0,          /* the Viewer link, and a browser at it */
    COMMAND_HEADLESS          /* no link; prints to stdout */
};

/* What `--calibrate` was asked to measure against. */
enum calibrate_request {
    CALIBRATE_NOT_ASKED = 0,
    CALIBRATE_GSM,
    CALIBRATE_LTE,
    CALIBRATE_AUTO,           /* GSM, then LTE where no broadcast carrier is
                                 found */
    CALIBRATE_GPS             /* the GPS's pulse */
};

enum gain_request_kind {
    GAIN_REQUEST_DEFAULT,   /* nearest supported to DEFAULT_GAIN_TENTHS */
    GAIN_REQUEST_MAX,
    GAIN_REQUEST_AUTO,
    GAIN_REQUEST_NUMERIC
};

/* ADR-0027's amendment: what `--serve-bind` asked for. LOOPBACK (0, the
   default -- a plain `struct options` memset to zero means this, same
   reasoning as COMMAND_WEB above) needs no token; ANY and ADDRESS
   both require one, checked once in parse_options() rather than at
   every call site that might otherwise forget. */
enum serve_bind_kind {
    SERVE_BIND_LOOPBACK = 0,
    SERVE_BIND_ANY,
    SERVE_BIND_ADDRESS
};

/* Which backend a live receiver is opened through. AUTO is 0, so a plain
   `struct options` memset to zero means it -- the default, same reasoning as
   COMMAND_WEB and SERVE_BIND_LOOPBACK above. AUTO prefers an RTL-SDR and
   falls back to SoapySDR when none is plugged in, so a bare launch finds
   whatever is connected (a B210 with no RTL present, say). RTLSDR and SOAPY
   name a backend outright; `--driver soapy` on a build without HAVE_SOAPY is
   refused at open with a sentence rather than silently. */
enum device_driver {
    DEVICE_DRIVER_AUTO = 0,
    DEVICE_DRIVER_RTLSDR,
    DEVICE_DRIVER_SOAPY
};

/* What `headless` does. One to a command line: each has the receiver and
   stdout to itself. */
enum scripted_run {
    RUN_ACQUIRE = 0,        /* decode, record, or neither */
    RUN_SURVEY,
    RUN_CALIBRATE,
    RUN_LTE_CHAIN,
    RUN_LTE_SCAN,
    RUN_NR_SCAN,
    RUN_WIFI,               /* --technology wifi --decode */
    RUN_WIFI_SCAN
};

struct options {
    int wifi_scan;            /* walk the channels of this `enum wifi_band` */
    int wifi_names;           /* and say whose they are: names, addresses */
    hertz frequency;
    uint32_t sample_rate;
    enum gain_request_kind gain_kind;
    int gain_tenths;
    const char *file_path;
    int gain_seen;
    double ppm;
    int ppm_seen;

    enum start_command command;
    enum scripted_run run;
    /* A flag that went with the window, when that is why the line was
       refused; NULL otherwise. */
    const char *gone_option;
    /*
     * argv[1] itself, when it looked like an attempted command and was
     * refused for it. NULL for every other kind of refusal, including an
     * ordinary unknown flag, which stays the plain usage dump: a mistyped
     * command is a case where this parser can say what the reader meant.
     */
    const char *unknown_command;

    /* Scripted runs: acquire, record and quit without anyone watching. */
    enum device_driver driver; /* which backend opens the receiver */
    int device_index;         /* receiver to open */
    int list_devices;         /* print the receivers and exit */
    int show_version;         /* print the version and exit */
    double record_seconds;    /* 0 = do not record at startup */
    double duration_seconds;  /* 0 = run until quit */
    enum start_view view;
    /* What a recording is labelled in its sidecar. NULL means take it from
       --view, which `headless` refuses, so it says so here instead. */
    const char *technology;
    /* Where to record what the program was told and what it did.
       NULL for nothing, "-" for stderr. */
    const char *debug_log;
    /*
     * What describes the installation rather than this run. Both persist:
     * given here they are written to the configuration file and stand until
     * changed again, because an antenna and a location are things somebody
     * altered physically, not things they should retype every sweep.
     * NULL means "whatever the configuration already says".
     */
    const char *antenna;
    const char *site;

    /* Decode-side controls, so a capture can be decoded from a script the way
       the views decode it on screen. */
    int arfcn;                /* 0 = none; tunes 400 kHz below the channel */
    /* An LTE channel number. Unlike an ARFCN it tunes to the carrier centre
       and not beside it: the synchronisation signals sit on the middle
       subcarriers, and LTE leaves the very centre unused, so the receiver's
       own DC spike lands where the standard already transmits nothing. */
    int earfcn;
    int decode;               /* headless: print decoded messages to stdout */
    /* headless: sweep and print the candidates found, so an agent can read a
       survey without a person to click one. */
    int survey_report;
    /* Serving the Viewer link (ADR-0027). Set only by `command` being
       COMMAND_WEB; there is no `--serve` flag.
       `serve_port` is the listening port, 0 meaning the link's own
       default. */
    int serve;
    int serve_port;
    /* ADR-0027's amendment, 2026-09-17: the bind address is loopback
       (SERVE_BIND_LOOPBACK) unless `--serve-bind` said otherwise.
       `serve_bind_addr` (host byte order) is only meaningful for
       SERVE_BIND_ADDRESS; `serve_bind_text` is the raw argument, kept
       for messages and tests rather than reconstructed from the parsed
       form. Refused at parse time (see parse_options()) unless
       `serve_token` also names a token, or `serve_allow_no_token` names
       the choice to run without one: the bind address was the whole
       authorization boundary, and one of these two is what stands in
       its place once reaching the socket no longer implies a login on
       this machine. */
    enum serve_bind_kind serve_bind_kind;
    uint32_t serve_bind_addr;
    const char *serve_bind_text;
    const char *serve_token;
    /* `--no-token`: an explicit acknowledgement that --serve-bind is
       reachable with no authentication at all, not an inference from
       silence. Refused together with `serve_token` -- naming a token
       and then also declaring "no token" is a contradiction this ought
       to catch rather than quietly pick a side of. */
    int serve_allow_no_token;
    /* Why the line was refused, when that needs saying. Empty when the usage
       text is the answer. */
    char refusal[160];
    /* A scripted, one-shot retune during a --serve session, for exercising
       the tuning generation without a Viewer command -- retuning from the
       wire is ticket 06's, not this one's. 0 seconds means disabled. */
    double serve_retune_after_seconds;
    hertz serve_retune_to_hz;
    /* Run the confirmation pass as soon as a survey started from the command
       line finishes. The pass is otherwise a button, and a decision reachable
       only by clicking is one no check can reach (ADR-0012). */
    int survey_confirm;
    /* Sweep this many times over, folding each into what the site knows and
       printing what changed. A watch is otherwise a button, and a button is
       not something that can run overnight from a script (ADR-0012). */
    int survey_watch;
    /*
     * Record the sweep: write it to surveys/ and fold it into what the site
     * has heard, exactly as the Survey tab's Save does.
     *
     * Save was the last decision in the survey view that needed a person, and
     * it is the one that makes a sweep worth anything later. It also means a
     * scripted sweep no longer has to be piped through the ingest script to be
     * kept.
     */
    int survey_save;
    /*
     * Run a calibration and print what it measures.
     *
     * An enum calibrate_request.
     */
    int calibrate;
    /* Scan this LTE band and calibrate against the strongest cell, instead of
       being told an EARFCN. 0 = not asked for. */
    int calibrate_band;
    /* Give up after this long even if the gate never opens; a calibration
       that cannot lock is a result worth reporting, not a hang. */
    double calibrate_seconds;
    /*
     * Walk the LTE chain over a live receiver and print what each stage
     * produced, block by block.
     *
     * probe-lte-chain does this for a capture. A capture is two seconds of one
     * afternoon; what a decode chain does over a live cell for a minute is a
     * different question, and the one that matters when it is not working.
     */
    int lte_chain;
    int lte_chain_band;            /* scan this band and take the best cell */
    double lte_chain_seconds;
    /* headless: walk an LTE band's channels and print the cells found, for
       the same reason -- the scan is otherwise a button. 0 = not asked for,
       otherwise the band number. */
    int lte_scan_band;
    /* headless: the same for a 5G band, on a receiver that samples fast
       enough or a capture taken by one. */
    int nr_scan_band;
    int play_once;            /* stop at the end of a capture, do not loop */
    /* ADR-0018: a correction from before calibrations named a receiver is
       held unassigned. This is the operator's explicit claim of one. */
    int claim_calibration;
    /* A stable name for a receiver whose USB serial is missing or shared,
       which many of these dongles are. Beats the serial when set. */
    const char *receiver_label;
    /* `web` without opening a browser. */
    int no_browser;
    int gsm_features;         /* GSM_OPT_* bitmask for the SCH decoder */
    int gsm_features_seen;
    int remove_dc;            /* the DC-spike filter, on unless told otherwise */
    /* Band survey: the range to load into the view, and whether to start
       sweeping it without waiting to be asked. */
    hertz survey_from_hz;
    hertz survey_to_hz;
    int survey_seen;
    /* Pick the nth strongest candidate once a scripted sweep finishes, so the
       detail panel can be photographed without a click. 0 for none. */
    int survey_select;
    /* The Scope's transform size. 0 leaves the default. */
    int fft_size;
    double survey_dwell_seconds;  /* 0 = leave the view's own default */
};

/* An upper bound on the two time flags. Not a limit anyone should meet: it
   exists so a typo cannot ask for a recording measured in days, and so the
   byte count a duration implies stays inside what the arithmetic can hold. */
#define MAX_RUN_SECONDS 3600.0

/* The option reference. */
void usage(const char *program);

/* Each returns 0 and writes *value on success, negative on malformed input. */
int parse_int(const char *text, int *value);
int parse_u32(const char *text, uint32_t *value);
/* Accepts a bare figure in Hz or a K/M/G suffix. */
int parse_frequency(const char *text, hertz *value);
/* Tenths of a dB, as librtlsdr wants them. */
int parse_numeric_gain(const char *text, int *tenths);
/* A positive count of seconds, at most MAX_RUN_SECONDS. */
int parse_seconds(const char *text, double *value);
/* The name of a tab of the browser Viewer. */
int parse_view(const char *text, enum start_view *view);
/* A comma-separated GSM feature list -- filter, finecfo, trellis -- or "none".
   Returns the GSM_OPT_* bitmask; the caller supplies the flag values so this
   file stays free of the DSP headers. */
int parse_gsm_features(const char *text, int filter_flag, int finecfo_flag,
                       int trellis_flag, int *mask);
/* "on" or "off". */
int parse_switch(const char *text, int *value);

int parse_options(int argc, char **argv, struct options *options);

/*
 * The environment's say in the same questions the command line answers, for
 * a launcher that cannot reach it: SDRPROBE_SITE, SDRPROBE_ANTENNA,
 * SDRPROBE_RECEIVER_LABEL and SDRPROBE_NO_BROWSER.
 *
 * It exists because a launcher, a systemd unit or a field script cannot
 * always reach the command line -- and wrapping the binary in a shell script
 * to add a flag is how a deployment acquires a second place to get the
 * answer wrong.
 *
 * **One precedence rule: a flag beats a variable beats the config file.** So
 * a value already set by a flag is left alone here, and a value set here is
 * remembered exactly as a flag's is -- a site named once should be offerable
 * next time however it was named, and a second rule is how one place becomes
 * two.
 *
 * `lookup` is the reader rather than getenv(), so a check can hand it a table
 * and reach every case. Calling getenv() inside the parser would put the one
 * thing a check cannot control in the middle of the one thing every check
 * controls. Returns how many values it applied.
 */
int options_apply_environment(struct options *options,
                              const char *(*lookup)(const char *));

/*
 * Whether `web`'s browser should open.
 *
 * Pure over `options` and one environment lookup -- for `DISPLAY` and
 * `WAYLAND_DISPLAY`, which say whether there is anywhere to draw. Those are
 * not among the questions `options_apply_environment()` answers;
 * `SDRPROBE_NO_BROWSER` is already resolved into `no_browser` by the time this
 * runs.
 *
 * `lookup` is the same shape as `options_apply_environment()`'s, for the
 * same reason: a check can hand it a table and reach every row without a
 * real environment or a real display.
 */
int browser_wanted(const struct options *options,
                   const char *(*lookup)(const char *));

#endif
