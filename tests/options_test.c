#include "check.h"
#include "tech/gsm_dsp.h"
#include "runtime/options.h"

#include <arpa/inet.h>
#include <math.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>

/*
 * The command line, checked properly rather than by typing flags at a shell
 * and watching the exit status.
 *
 * This is the program's other user interface and its main one for anything
 * scripted, so a rejection that should happen and does not is a wrong sweep, a
 * wrong tuning, or a capture labelled as something it is not. It is also pure
 * text in and a struct out, which makes it the cheapest thing in the codebase
 * to check exhaustively (ADR-0012, layer 1).
 */

/* A check whose name is a sentence: these assertions read better as "this
   must not happen" than as an expected value. */
static void expect(int ok, const char *what) { check_msg(ok, "%s\n", what); }

/* A failure with no condition left to state -- the guard above it already
   decided. Counted like any other check. */
static void fail(const char *what) { check_msg(0, "%s\n", what); }

/* Parse a command line written as a single string, split on spaces. */
static int parse_line(const char *line, struct options *options) {
    static char buffer[512];
    char *argv[32];
    int argc = 1;

    argv[0] = (char *)"sdrprobe";
    snprintf(buffer, sizeof(buffer), "%s", line);
    for (char *token = strtok(buffer, " "); token && argc < 32;
         token = strtok(NULL, " "))
        argv[argc++] = token;
    return parse_options(argc, argv, options);
}

static void accepts(const char *line) {
    struct options options;

    check_msg(parse_line(line, &options) >= 0, "rejected a valid line: %s\n",
              line);
}

static void rejects(const char *line) {
    struct options options;

    check_msg(parse_line(line, &options) != 0,
              "accepted a line it should not: %s\n", line);
}

static void test_defaults(void) {
    struct options options;

    if (parse_line("", &options) < 0) {
        fail("an empty command line was rejected");
        return;
    }
    expect(options.frequency == DEFAULT_FREQUENCY,
           "default frequency is not 1090 MHz");
    expect(options.sample_rate == DEFAULT_SAMPLE_RATE,
           "default sample rate is not 2 MS/s");
    expect(options.gain_kind == GAIN_REQUEST_DEFAULT,
           "gain does not default to the nearest supported step");
    expect(options.remove_dc == 1, "the DC-spike filter does not default on");
    expect(!options.file_path && !options.decode &&
               !options.list_devices && !options.play_once,
           "a flag defaulted to on");
    expect(!options.arfcn && !options.survey_seen &&
               options.record_seconds == 0.0 && options.duration_seconds == 0.0,
           "an unset option came back set");
}

static void test_frequency_spellings(void) {
    hertz hz;

    expect(parse_frequency("1090000000", &hz) >= 0 && hz == 1090000000U,
           "plain Hz did not parse");
    expect(parse_frequency("1090M", &hz) >= 0 && hz == 1090000000U,
           "1090M did not parse");
    expect(parse_frequency("1.09G", &hz) >= 0 && hz == 1090000000U,
           "1.09G did not parse");
    expect(parse_frequency("88.5M", &hz) >= 0 && hz == 88500000U,
           "a decimal megahertz did not parse");
    expect(parse_frequency("200k", &hz) >= 0 && hz == 200000U,
           "a lower-case suffix did not parse");
    expect(parse_frequency("5240M", &hz) >= 0 && hz == 5240000000U,
           "a frequency past 32 bits did not parse whole");
    expect(parse_frequency("5240000001", &hz) >= 0 && hz == 5240000001U,
           "nor to the hertz");
    expect(parse_frequency("2000G", &hz) != 0,
           "a frequency no receiver is near parsed");
    /* The rejections matter more: a mistyped frequency that parses tunes the
       receiver somewhere unintended and says nothing. */
    expect(parse_frequency("", &hz) != 0, "an empty frequency parsed");
    expect(parse_frequency("-100M", &hz) != 0, "a negative frequency parsed");
    expect(parse_frequency("0", &hz) != 0, "zero parsed as a frequency");
    expect(parse_frequency("100MM", &hz) != 0, "a double suffix parsed");
    expect(parse_frequency("100X", &hz) != 0, "an unknown suffix parsed");
    expect(parse_frequency("abc", &hz) != 0, "letters parsed as a frequency");
}

static void test_gain_and_numbers(void) {
    int tenths;
    int value;
    double seconds;

    expect(parse_numeric_gain("29.7", &tenths) >= 0 && tenths == 297,
           "29.7 dB did not become 297 tenths");
    expect(parse_numeric_gain("0", &tenths) >= 0 && tenths == 0,
           "zero gain did not parse");
    expect(parse_numeric_gain("abc", &tenths) != 0, "letters parsed as a gain");

    expect(parse_int("-42", &value) >= 0 && value == -42,
           "a negative integer did not parse");
    expect(parse_int("12x", &value) != 0,
           "trailing rubbish parsed as an integer");

    expect(parse_seconds("2.5", &seconds) >= 0 && fabs(seconds - 2.5) <= 1e-9,
           "2.5 seconds did not parse");
    expect(parse_seconds("0", &seconds) != 0, "zero seconds parsed");
    expect(parse_seconds("-1", &seconds) != 0, "negative seconds parsed");
    expect(parse_seconds("99999", &seconds) != 0,
           "a duration past the bound parsed");
}

static void test_named_values(void) {
    enum start_view view;
    int mask;
    int on;

    expect(parse_view("survey", &view) >= 0 && view == START_VIEW_SURVEY,
           "--view survey did not parse");
    expect(parse_view("waterfall", &view) >= 0 && view == START_VIEW_SCOPE,
           "--view waterfall did not parse");
    expect(parse_view("nope", &view) != 0, "an unknown view name parsed");

    expect(parse_gsm_features("filter,trellis", GSM_OPT_FILTER, GSM_OPT_FINECFO,
                              GSM_OPT_TRELLIS, &mask) >= 0 &&
               mask == (GSM_OPT_FILTER | GSM_OPT_TRELLIS),
           "a feature list did not parse");
    expect(parse_gsm_features("none", GSM_OPT_FILTER, GSM_OPT_FINECFO,
                              GSM_OPT_TRELLIS, &mask) >= 0 &&
               mask == 0,
           "none did not clear the features");
    expect(parse_gsm_features("filter,bogus", GSM_OPT_FILTER, GSM_OPT_FINECFO,
                              GSM_OPT_TRELLIS, &mask) != 0,
           "an unknown feature parsed");

    expect(parse_switch("off", &on) >= 0 && on == 0, "off did not parse");
    expect(parse_switch("maybe", &on) != 0, "maybe parsed as a switch");
}

/* The combinations the parser exists to refuse. Each one is a way to ask for
   something the program cannot honestly do. */
static void test_conflicting_flags(void) {
    /* Gain belongs to a receiver; a capture already has whatever gain it was
       recorded at. */
    rejects("--file testfiles/adsb_modes1.bin --gain 30");
    rejects("--file testfiles/adsb_modes1.bin --device 1");
    /* A headless run has no screen. */
    rejects("headless --view adsb");
    rejects("headless --survey-range 88M:108M");
    /* Decoding needs a headless run and something to decode. */
    rejects("--decode");
    rejects("--decode --technology adsb");
    rejects("headless --decode");
    /* An ARFCN is a frequency; naming both leaves no way to say which wins. */
    rejects("--arfcn 73 --frequency 900M");
    rejects("--earfcn 6200 --frequency 796M");
    rejects("--earfcn 6200 --arfcn 73");
    rejects("--earfcn 6200 --technology gsm");
    rejects("--earfcn 0");
    /* LTE runs on its own sample grid, so a rate that is not it is a
       contradiction rather than something to quietly override (ADR-0014). */
    rejects("--earfcn 6200 --sample-rate 2M");
    rejects("--technology lte --sample-rate 2400000");
    /* The whole-cell rates are for a capture; live, the rate is borrowed
       (ADR-0030). */
    rejects("--earfcn 6300 --sample-rate 15360000");
    accepts("--earfcn 6300 --sample-rate 15360000 --file x.bin");
    accepts("--technology lte --sample-rate 3840000 --file x.bin");
    accepts("--technology lte --sample-rate 7680000 --file x.bin");
    rejects("--technology lte --sample-rate 5760000 --file x.bin");
    accepts("--technology lte --sample-rate 30720000 --file x.bin");
    rejects("--technology lte --sample-rate 61440000 --file x.bin");
    rejects("--earfcn 6300 --sample-rate 30720000");
    rejects("--technology lte --sample-rate 2M --file x.bin");
    /* A band scan walks the band; a decode reads one tuning; a survey prints
       its own list. No two of them share a stdout or a receiver. */
    rejects("--lte-scan 20");                       /* needs headless */
    rejects("headless --lte-scan 20 --decode");
    rejects("headless --lte-scan 20 --survey --survey-range 791M:821M");
    rejects("headless --lte-scan 20 --earfcn 6200");
    rejects("headless --lte-scan 20 --file testfiles/lte_b20_pci28.bin");
    rejects("headless --lte-scan 0");
    rejects("headless --lte-scan 101");
    rejects("headless --lte-scan 20 --technology gsm");
    /* A 5G scan is a run of its own as well. A capture is one tuning of the
       band and has to say which; a receiver is moved, so may not. */
    rejects("--nr-scan 78");
    rejects("headless --nr-scan 77");
    rejects("headless --nr-scan 78 --lte-scan 20");
    rejects("headless --nr-scan 78 --decode --technology lte");
    rejects("headless --nr-scan 78 --technology lte");
    rejects("headless --nr-scan 78 --earfcn 6200");
    rejects("headless --nr-scan 78 --survey --survey-range 791M:821M");
    rejects("headless --nr-scan 78 --frequency 3564M");
    rejects("headless --nr-scan 78 --sample-rate 15360000");
    rejects("headless --nr-scan 78 --file x.bin");
    rejects("headless --nr-scan 78 --file x.bin --frequency 3564M"
            " --sample-rate 1920000");
    /* And so is a walk along the WiFi channels, which a capture has one of. */
    rejects("--wifi-scan 5");
    rejects("headless --technology wifi --decode --frequency 5745M");
    accepts("headless --technology wifi --decode --frequency 5240M");
    rejects("headless --wifi-scan");
    rejects("headless --wifi-scan 6");
    rejects("headless --wifi-scan 2.4 --file x.bin");
    rejects("headless --wifi-scan 2.4 --frequency 2437M");
    rejects("headless --wifi-scan 2.4 --sample-rate 20M");
    rejects("headless --wifi-scan 2.4 --technology wifi");
    rejects("headless --wifi-scan 2.4 --nr-scan 78");
    /* Names are only for a run that has some. */
    rejects("headless --wifi-names");
    rejects("headless --wifi-names --decode --technology adsb");
    rejects("--wifi-names");
    rejects("headless --technology wifi --decode --frequency 2437M"
            " --sample-rate 2000000");
    rejects("--arfcn 73 --technology adsb");
    rejects("--arfcn 0");
    rejects("--arfcn 125");
    /* Looping is a property of playback. */
    rejects("--once");
    /* Ranges must ascend, and both halves must parse. */
    rejects("--survey-range 108M:88M");
    rejects("--survey-range 88M");
    rejects("--survey-range 88M:");
    /* Repeats are a typo, not an override. */
    rejects("--frequency 100M --frequency 200M");
    /* A command word is recognised only at argv[1] (headless/server/web
       have no flag of their own any more to repeat) -- a second bare word
       afterwards is just an unrecognised argument, the same as any other
       word that is not a `--flag`. */
    rejects("headless headless");
    /* Values that are missing entirely. */
    rejects("--frequency");
    rejects("--survey-dwell");
    rejects("--not-a-flag");

    /* A headless survey prints candidates; the rules around it. */
    rejects("--survey");                       /* needs headless */
    rejects("headless --survey");              /* nothing said about what */
    rejects("headless --survey --decode --technology adsb");
    rejects("headless --survey --survey --survey-range 88M:108M");
    /* A capture holds one tuning, so its own span is the only range there
       is; naming another would be asking it for samples it does not hold. */
    rejects("headless --file testfiles/gsm_arfcn_69.bin --survey"
            " --survey-range 88M:108M");
    /* Without --survey, a range means the Survey tab, which a headless
       run does not have. */
    rejects("headless --survey-range 88M:108M");

    /* And the combinations that must keep working. */
    accepts("headless --survey --survey-range 88M:108M");
    accepts("headless --survey --survey-range 470M:690M --survey-dwell 0.5");
    accepts("headless --file testfiles/gsm_arfcn_69.bin --frequency 948.4M"
            " --survey --once");
    accepts("headless --record-seconds 3 --technology adsb");
    accepts("headless --file testfiles/adsb_cpr_pair.bin --technology adsb"
            " --decode --once");
    accepts("headless --arfcn 73 --decode --gsm-features none");
    accepts("headless --earfcn 6200 --decode --once "
            "--file testfiles/lte_b20_pci28.bin");
    accepts("--earfcn 6200 --sample-rate 1920000");
    accepts("headless --lte-scan 20");
    accepts("headless --nr-scan 78");
    accepts("headless --nr-scan 28");
    accepts("headless --wifi-scan 5");
    accepts("headless --wifi-scan 2.4 --wifi-names");
    accepts("headless --technology wifi --decode --frequency 2437M"
            " --wifi-names");
    accepts("headless --lte-scan 3");        /* the receiver says, later */
    accepts("--view spectrum --duration 5");
    accepts("headless --lte-scan 28 --gain max");
    accepts("headless --technology lte --record-seconds 2");
    accepts("--survey-range 88M:108M --survey-dwell 0.5");
    accepts("--view survey --duration 20 --dc-filter off");
    accepts("--list-devices");
    accepts("--device 3 --gain max --ppm -12");
    accepts("--ppm -3.64");
}

/* One receiver and one stdout, so one run: every pair of them, on a receiver
   and on a capture, and the same one asked for where the browser is. */
static void test_one_run_to_a_command_line(void) {
    static const struct {
        const char *name, *line;
        enum scripted_run run;
    } runs[] = {
        { "--decode", "--decode --technology adsb", RUN_ACQUIRE },
        { "--survey", "--survey --survey-range 88M:108M", RUN_SURVEY },
        { "--survey", "--survey --file x.bin", RUN_SURVEY },
        { "--calibrate", "--calibrate auto", RUN_CALIBRATE },
        { "--lte-chain", "--lte-chain --lte-chain-band 20", RUN_LTE_CHAIN },
        { "--lte-scan", "--lte-scan 20", RUN_LTE_SCAN },
        { "--nr-scan", "--nr-scan 78", RUN_NR_SCAN },
        { "--wifi-scan", "--wifi-scan 5", RUN_WIFI_SCAN },
    };
    const size_t count = sizeof(runs) / sizeof(runs[0]);
    struct options options;
    char line[256];
    size_t i, j;

    for (i = 0; i < count; i++) {
        snprintf(line, sizeof(line), "headless %s", runs[i].line);
        check_msg(parse_line(line, &options) == 0, "%s is refused\n", line);
        check_msg(options.run == runs[i].run, "%s is another run\n", line);
        check_msg(parse_line(runs[i].line, &options) < 0,
                  "%s without headless is not refused\n", runs[i].line);
        check_msg(strstr(options.refusal, runs[i].name) &&
                      strstr(options.refusal, "headless"),
                  "%s: nor told why: \"%s\"\n", runs[i].line,
                  options.refusal);
        for (j = 0; j < count; j++) {
            if (strcmp(runs[i].name, runs[j].name) == 0)
                continue;
            snprintf(line, sizeof(line), "headless %s %s", runs[i].line,
                     runs[j].line);
            check_msg(parse_line(line, &options) < 0, "accepted: %s\n", line);
            check_msg(strstr(options.refusal, runs[i].name) &&
                          strstr(options.refusal, runs[j].name),
                      "%s: names them not: \"%s\"\n", line,
                      options.refusal);
        }
    }
    parse_line("headless --technology adsb --record-seconds 2", &options);
    check_int("a recording is no run of its own", options.run, RUN_ACQUIRE);
}

/* Flags that imply other flags have to actually imply them. */
static void test_implications(void) {
    struct options options;

    expect(parse_line("--ppm -3.64", &options) == 0 && options.ppm == -3.64,
           "--ppm lost its hundredths");
    expect(parse_line("--ppm 0x10", &options) < 0, "--ppm took hexadecimal");
    expect(parse_line("--ppm nan", &options) < 0, "--ppm took a nan");
    expect(parse_line("--ppm 1000.5", &options) < 0, "--ppm has no limit");

    if (parse_line("--arfcn 73", &options) < 0) {
        fail("--arfcn 73 was rejected");
    } else {
        expect(options.technology && strcmp(options.technology, "gsm") == 0,
               "--arfcn did not imply the GSM technology label");
        expect(options.arfcn == 73, "--arfcn did not record the channel");
    }

    if (parse_line("--earfcn 6200", &options) < 0) {
        fail("--earfcn 6200 was rejected");
    } else {
        expect(options.technology && strcmp(options.technology, "lte") == 0,
               "--earfcn did not imply the LTE technology label");
        expect(options.earfcn == 6200, "--earfcn did not record the channel");
        /* The rate is not a default here but a consequence: 128 subcarriers
           of 15 kHz, and the plugin refuses anything else. */
        expect(options.sample_rate == 1920000U,
               "--earfcn did not set LTE's sample grid");
    }

    if (parse_line("headless --lte-scan 8", &options) < 0) {
        fail("--lte-scan 8 was rejected");
    } else {
        expect(options.lte_scan_band == 8, "--lte-scan did not record a band");
        expect(options.technology && strcmp(options.technology, "lte") == 0,
               "--lte-scan did not imply the LTE technology label");
        expect(options.sample_rate == 1920000U,
               "--lte-scan did not set LTE's sample grid");
    }

    if (parse_line("headless --technology wifi --decode --file x.bin"
                   " --frequency 2462M", &options) < 0) {
        fail("--technology wifi --decode was rejected for a capture");
    } else {
        expect(options.run == RUN_WIFI, "WiFi is not a run of its own");
        expect(options.sample_rate == 20000000U,
               "--technology wifi did not set WiFi's rate");
        expect(!options.wifi_names, "names are printed without being asked");
    }
    if (parse_line("headless --nr-scan 78 --file x.bin --frequency 3564M",
                   &options) < 0) {
        fail("--nr-scan was rejected for a capture");
    } else {
        expect(options.nr_scan_band == 78, "--nr-scan did not record a band");
        expect(options.sample_rate == 15360000U,
               "--nr-scan did not set 5G's sample grid for a capture");
        expect(options.play_once == 1,
               "--nr-scan would read the same samples of a capture twice");
    }
    if (parse_line("headless --nr-scan 28 --file x.bin --frequency 761M",
                   &options) < 0)
        fail("--nr-scan 28 was rejected for a capture");
    else
        expect(options.sample_rate == 7680000U,
               "--nr-scan 28 did not set the rate of a 15 kHz band");
    if (parse_line("headless --nr-scan 78 --file x.bin --frequency 3564M"
                   " --sample-rate 30720000", &options) < 0)
        fail("--nr-scan was rejected for a capture with room for SIB1");
    else
        expect(options.sample_rate == 30720000U,
               "--nr-scan did not keep a capture's wider rate");

    if (parse_line("--technology lte", &options) < 0) {
        fail("--technology lte was rejected");
    } else {
        expect(options.sample_rate == 1920000U,
               "--technology lte did not set LTE's sample grid");
    }

    if (parse_line("--survey-range 88M:108M", &options) < 0) {
        fail("--survey-range was rejected");
    } else {
        expect(options.view == START_VIEW_SURVEY,
               "--survey-range did not open the survey view");
        expect(options.survey_from_hz == 88000000U &&
                   options.survey_to_hz == 108000000U,
               "--survey-range did not record its edges");
    }

    if (parse_line("--dc-filter off", &options) < 0)
        fail("--dc-filter off was rejected");
    else
        expect(options.remove_dc == 0, "--dc-filter off left the filter on");

    if (parse_line("--gain auto", &options) < 0)
        fail("--gain auto was rejected");
    else
        expect(options.gain_kind == GAIN_REQUEST_AUTO,
               "--gain auto did not select automatic gain");

    if (parse_line("--gain 29.7", &options) < 0)
        fail("--gain 29.7 was rejected");
    else
        expect(options.gain_kind == GAIN_REQUEST_NUMERIC &&
                   options.gain_tenths == 297,
               "--gain 29.7 did not record 297 tenths");
}

/*
 * --antenna and --site describe the installation rather than the run, and
 * persist. Parsing is all that is checked here: writing the file is
 * check-config's, and where it goes depends on a home directory this cannot
 * assume.
 */
static void test_installation_flags(void) {
    struct options options;
    const char *ok[] = { "sdrprobe", "--antenna", "discone, roof",
                         "--site", "lisbon-office" };
    const char *no_value[] = { "sdrprobe", "--antenna" };
    const char *empty[] = { "sdrprobe", "--site", "" };
    const char *twice[] = { "sdrprobe", "--antenna", "a", "--antenna", "b" };

    check_int("an antenna and a site are accepted",
              parse_options(5, (char **)ok, &options), 0);
    check_str("the antenna is kept whole, commas and all", options.antenna,
              "discone, roof");
    check_str("and the site", options.site, "lisbon-office");

    check_true("a flag with nothing after it is refused",
               parse_options(2, (char **)no_value, &options) < 0);
    /* An empty name would write an empty setting, and an empty site compares
       equal to another empty site -- the mistake the site exists to catch. */
    check_true("so is an empty name",
               parse_options(3, (char **)empty, &options) < 0);
    check_true("and so is saying it twice",
               parse_options(5, (char **)twice, &options) < 0);

    check_int("neither is required",
              parse_options(1, (char **)ok, &options), 0);
    check_true("and unset means whatever the file already says",
               options.antenna == NULL && options.site == NULL);
}

static void test_asking_again_needs_a_sweep(void) {
    struct options options;
    const char *alone[] = { "sdrprobe", "--survey-confirm" };
    const char *withSweep[] = { "sdrprobe", "--survey-range", "88M:108M",
                                "--survey-confirm" };

    /* There is nothing to ask again about without a sweep to have found it. */
    check_true("asking again alone is refused",
               parse_options(2, (char **)alone, &options) < 0);
    check_int("with a range it is accepted",
              parse_options(4, (char **)withSweep, &options), 0);
    check_true("and is off unless asked for", options.survey_confirm == 1);
    parse_options(3, (char **)withSweep, &options);
    check_int("a sweep alone does not ask again", options.survey_confirm, 0);
}

static void test_watching_needs_a_sweep(void) {
    struct options options;
    const char *alone[] = { "sdrprobe", "--survey-watch", "5" };
    const char *ok[] = { "sdrprobe", "--survey-range", "88M:108M",
                         "--survey-watch", "5" };
    const char *both[] = { "sdrprobe", "--survey-range", "88M:108M",
                           "--survey-watch", "5", "--survey-confirm" };
    const char *zero[] = { "sdrprobe", "--survey-range", "88M:108M",
                           "--survey-watch", "0" };
    const char *words[] = { "sdrprobe", "--survey-range", "88M:108M",
                            "--survey-watch", "lots" };

    check_true("a watch with nothing to repeat is refused",
               parse_options(3, (char **)alone, &options) < 0);
    check_int("with a range it is accepted",
              parse_options(5, (char **)ok, &options), 0);
    check_int("and remembers how many", options.survey_watch, 5);
    /* Asking again retunes the receiver away from a sweep that is about to
       restart, so the two cannot both run. */
    check_true("watching and asking again together are refused",
               parse_options(6, (char **)both, &options) < 0);
    check_true("no sweeps is not a watch",
               parse_options(5, (char **)zero, &options) < 0);
    check_true("nor is a word",
               parse_options(5, (char **)words, &options) < 0);
    check_int("and it is off unless asked for",
              parse_options(3, (char **)ok, &options) == 0
                  ? options.survey_watch : -1, 0);
}

/*
 * Running a calibration with no window.
 *
 * The lock gate decides whether a correction may be applied, and until this it
 * could only be reached by somebody clicking Start and reading a status line
 * -- which is what ADR-0012 says a decision must never be.
 */
static void test_headless_calibration(void) {
    struct options options;
    const char *gsm[] = { "sdrprobe", "headless", "--calibrate",
                         "gsm", "--arfcn", "113" };
    const char *gsm_bare[] = { "sdrprobe", "headless", "--calibrate", "gsm" };
    const char *lte[] = { "sdrprobe", "headless", "--calibrate",
                         "lte", "--earfcn", "6200" };
    const char *band[] = { "sdrprobe", "headless", "--calibrate", "lte",
                           "--calibrate-band", "20" };
    const char *both[] = { "sdrprobe", "headless", "--calibrate",
                          "lte", "--earfcn",
                           "6200", "--calibrate-band", "20" };
    const char *gps[] = { "sdrprobe", "headless", "--calibrate", "gps" };
    const char *nonsense[] = { "sdrprobe", "headless", "--calibrate", "5g" };
    const char *stray[] = { "sdrprobe", "headless", "--calibrate-band", "20" };
    const char *clash[] = { "sdrprobe", "headless", "--calibrate",
                           "gsm", "--arfcn", "113",
                            "--survey-range", "88M:108M" };

    check_int("GSM with a channel",
              parse_options(6, (char **)gsm, &options), 0);
    check_int("names the technology", options.calibrate, CALIBRATE_GSM);
    /* Without one there is nothing to point at, and guessing a channel would
       calibrate against whatever happened to be there. */
    check_true("GSM without one is refused",
               parse_options(4, (char **)gsm_bare, &options) < 0);

    check_int("LTE with an EARFCN",
              parse_options(6, (char **)lte, &options), 0);
    check_int("LTE with a band to search",
              parse_options(6, (char **)band, &options), 0);
    check_int("which it remembers", options.calibrate_band, 20);
    check_true("but not both, which is two answers to one question",
               parse_options(8, (char **)both, &options) < 0);

    check_int("the GPS needs no channel",
              parse_options(4, (char **)gps, &options), 0);
    check_int("and is its own reference", options.calibrate, CALIBRATE_GPS);
    check_true("an unknown technology is refused",
               parse_options(4, (char **)nonsense, &options) < 0);
    check_true("a band with nothing to calibrate is refused",
               parse_options(4, (char **)stray, &options) < 0);
    /* It is a run of its own: sharing the block loop with a sweep would have
       the receiver in two places at once. */
    check_true("calibrating and sweeping together are refused",
               parse_options(8, (char **)clash, &options) < 0);
    check_int("and it is off unless asked for",
              parse_options(2, (char **)gsm, &options) == 0
                  ? options.calibrate : -1, 0);
}

/*
 * Walking the LTE chain over a live cell, with no window.
 *
 * probe-lte-chain does this for a capture. A capture is two seconds of one
 * afternoon; a cell that decodes in half its blocks and one that never decodes
 * are indistinguishable in a single block and obvious in sixty.
 */
static void test_headless_lte_chain(void) {
    struct options options;
    const char *earfcn[] = { "sdrprobe", "headless", "--lte-chain",
                            "--earfcn", "6200" };
    const char *band[] = { "sdrprobe", "headless", "--lte-chain",
                          "--lte-chain-band", "20" };
    const char *bare[] = { "sdrprobe", "headless", "--lte-chain" };
    const char *both[] = { "sdrprobe", "headless", "--lte-chain",
                          "--earfcn", "6200",
                           "--lte-chain-band", "20" };
    const char *stray[] = { "sdrprobe", "headless", "--lte-chain-band", "20" };
    const char *clash[] = { "sdrprobe", "headless", "--lte-chain",
                           "--earfcn", "6200",
                            "--calibrate", "lte" };

    check_int("with an EARFCN", parse_options(5, (char **)earfcn, &options), 0);
    check_int("or with a band to find one in",
              parse_options(5, (char **)band, &options), 0);
    check_int("which it remembers", options.lte_chain_band, 20);
    /* Without either there is no cell to walk, and picking one at random
       would report a chain over whatever happened to be tuned. */
    check_true("with neither it is refused",
               parse_options(3, (char **)bare, &options) < 0);
    check_true("and with both, which is two answers to one question",
               parse_options(7, (char **)both, &options) < 0);
    check_true("a band with no chain to walk is refused",
               parse_options(4, (char **)stray, &options) < 0);
    /* One receiver: a chain and a calibration together would have it in two
       places at once. */
    check_true("walking and calibrating together are refused",
               parse_options(7, (char **)clash, &options) < 0);
}

static void test_saving_a_scripted_sweep(void) {
    struct options options;
    /* A survey already needs a range or a file to sweep; saving needs a
       survey on top of that. */
    const char *ok[] = { "sdrprobe", "headless", "--survey",
                         "--survey-range", "88M:108M", "--survey-save" };
    const char *bare[] = { "sdrprobe", "--survey-save" };

    check_int("saving a sweep that happens",
              parse_options(6, (char **)ok, &options), 0);
    check_int("is remembered", options.survey_save, 1);
    check_true("and saving nothing is refused",
               parse_options(2, (char **)bare, &options) < 0);
    check_int("off unless asked for",
              parse_options(5, (char **)ok, &options) == 0
                  ? options.survey_save : -1, 0);
}

/*
 * Every tab of the Viewer can be asked for by name, and no two names open the
 * same one but the Scope's three: spectrum and waterfall are one view.
 */
static void test_every_screen_is_reachable(void) {
    static const char *const screens[] = {
        "scope", "survey", "gsm", "adsb", "lte", "nr", "wifi", "fm", "tetra", "srd",
        "calibration", "settings", "gps"
    };
    enum { COUNT = sizeof(screens) / sizeof(screens[0]) };
    enum start_view seen[COUNT];
    enum start_view view;
    struct options options;
    char line[64];
    int i, j;

    for (i = 0; i < COUNT; i++) {
        snprintf(line, sizeof(line), "web --view %s", screens[i]);
        check_msg(parse_line(line, &options) == 0, "%s is refused\n", line);
        seen[i] = options.view;
        check_msg(seen[i] != START_VIEW_DEFAULT,
                  "--view %s parses to the default\n", screens[i]);
        for (j = 0; j < i; j++)
            check_msg(seen[i] != seen[j],
                      "--view %s and --view %s name the same screen\n",
                      screens[i], screens[j]);
    }
    check_int("spectrum", parse_view("spectrum", &view), 0);
    check_int("is the Scope", (int)view, (int)START_VIEW_SCOPE);
    check_int("waterfall", parse_view("waterfall", &view), 0);
    check_int("is the Scope", (int)view, (int)START_VIEW_SCOPE);
    check_true("and a screen that does not exist is refused",
               parse_view("nonsense", &view) < 0);
}

/*
 * Flags that went with the desktop window say so, instead of reading as a
 * typo: they are what somebody will type from memory.
 */
static void test_the_windows_flags_are_refused_by_name(void) {
    static const char *const gone[] = {
        "--screenshot", "--analysis", "--zoom", "--fm-play", "--fm-scan",
        "--survey-band", "--survey-bands", "--startup", "--no-startup"
    };
    struct options options;
    char line[64];
    unsigned i;

    for (i = 0; i < sizeof(gone) / sizeof(gone[0]); i++) {
        snprintf(line, sizeof(line), "web %s x", gone[i]);
        options.gone_option = NULL;
        check_msg(parse_line(line, &options) < 0, "%s is accepted\n", gone[i]);
        check_msg(options.gone_option &&
                      strcmp(options.gone_option, gone[i]) == 0,
                  "%s is not refused by name\n", gone[i]);
    }
    check_true("a plain typo", parse_line("--not-a-flag", &options) < 0);
    check_true("is not blamed on the window", options.gone_option == NULL);
}

/* --version, which is how a script asks which build it is looking at. */
static void test_version_flag(void) {
    struct options o;
    const char *argv[] = { "sdrprobe", "--version" };

    check_int("--version parses", parse_options(2, (char **)argv, &o), 0);
    check_true("and asks for the version", o.show_version);
    {
        const char *twice[] = { "sdrprobe", "--version", "--version" };
        check_true("but not twice",
                   parse_options(3, (char **)twice, &o) < 0);
    }
    {
        const char *plain[] = { "sdrprobe" };
        check_int("nothing asks for it by default",
                  parse_options(1, (char **)plain, &o), 0);
        check_true("and it stays off", !o.show_version);
    }
}


/* ADR-0018's two flags: a stable receiver name, and claiming a legacy
   correction. Both are the operator saying something the program may not
   guess. */
static void test_receiver_identity_flags(void) {
    struct options o;

    check_int("a label is taken",
              parse_line("--receiver-label rooftop-dongle", &o), 0);
    check_str("and kept", o.receiver_label, "rooftop-dongle");
    check_int("claiming is off unless asked", o.claim_calibration, 0);

    check_int("claiming is taken", parse_line("--claim-calibration", &o), 0);
    check_int("and set", o.claim_calibration, 1);

    check_int("a label twice is a contradiction",
              parse_line("--receiver-label a --receiver-label b", &o), -1);
    check_int("claiming twice too",
              parse_line("--claim-calibration --claim-calibration", &o), -1);
    check_int("a label with no value",
              parse_line("--receiver-label", &o), -1);
}

/* ------------------------------------------------------------------ */

/* The environment, for a launcher that cannot reach the command line. */
static const char *g_env_site;
static const char *g_env_antenna;
static const char *g_env_label;
static const char *g_env_no_browser;
/* Not SDRPROBE_* -- browser_wanted() reads these two directly, the way the
   real environment names them, since they say whether there is anywhere to
   draw rather than answering one of this program's own questions. */
static const char *g_env_display;
static const char *g_env_wayland_display;

static const char *fake_env(const char *name) {
    if (strcmp(name, "SDRPROBE_SITE") == 0)
        return g_env_site;
    if (strcmp(name, "SDRPROBE_ANTENNA") == 0)
        return g_env_antenna;
    if (strcmp(name, "SDRPROBE_RECEIVER_LABEL") == 0)
        return g_env_label;
    if (strcmp(name, "SDRPROBE_NO_BROWSER") == 0)
        return g_env_no_browser;
    if (strcmp(name, "DISPLAY") == 0)
        return g_env_display;
    if (strcmp(name, "WAYLAND_DISPLAY") == 0)
        return g_env_wayland_display;
    return NULL;
}

static void clear_env(void) {
    g_env_site = NULL;
    g_env_antenna = NULL;
    g_env_label = NULL;
    g_env_no_browser = NULL;
    g_env_display = NULL;
    g_env_wayland_display = NULL;
}

static void test_the_environment_answers_the_same_questions(void) {
    struct options options;

    clear_env();
    parse_line("", &options);
    check_int("an empty environment changes nothing",
              options_apply_environment(&options, fake_env), 0);

    clear_env();
    g_env_site = "field-hut";
    g_env_antenna = "discone, roof";
    g_env_label = "dongle-a";
    parse_line("", &options);
    check_int("three values are applied",
              options_apply_environment(&options, fake_env), 3);
    check_str("the site", options.site, "field-hut");
    check_str("the antenna, commas and all", options.antenna, "discone, roof");
    check_str("the label", options.receiver_label, "dongle-a");

    /* A flag beats a variable. One rule, in one direction. */
    clear_env();
    g_env_site = "from-the-environment";
    parse_line("--site from-the-flag", &options);
    options_apply_environment(&options, fake_env);
    check_str("a flag outranks the environment", options.site,
              "from-the-flag");

    /*
     * An empty variable is not a value. A unit file that forgot to fill one
     * in must leave the config alone.
     */
    clear_env();
    g_env_site = "";
    parse_line("", &options);
    check_int("an empty variable applies nothing",
              options_apply_environment(&options, fake_env), 0);
    check_true("and leaves the site unset", options.site == NULL);

    check_int("a null lookup is survivable",
              options_apply_environment(&options, NULL), 0);
    clear_env();
}

/*
 * The command word: none, `web` or `headless`.
 *
 * A command names who is looking and nothing else -- a browser, or a script
 * -- so this checks that it sets exactly the flags a caller could have set
 * directly, that it is recognised only at argv[1], and that everything the
 * Viewer link cannot honour (a different headless mode)
 * is refused rather than silently dropped.
 */
/*
 * Whether `web`'s browser opens -- browser_wanted(), pure over `struct
 * options` and one environment lookup, reaching every row with no process
 * and no display. What is not checked here, and cannot be, is starting the
 * real browser: `browser.h`'s own comment says why, and
 * `.scratch/cli-subcommands/issues/02-*` has the one thing that was
 * verified by hand instead -- a minute of a real `web` run leaving no
 * zombie behind.
 */
static void test_the_browser(void) {
    struct options options;

    clear_env();
    g_env_display = ":0";
    check_int("web parses", parse_line("web", &options), 0);
    check_int("and wants a browser, with somewhere to draw",
              browser_wanted(&options, fake_env), 1);

    clear_env();
    g_env_wayland_display = "wayland-1";
    parse_line("web", &options);
    check_int("Wayland alone is also somewhere to draw",
              browser_wanted(&options, fake_env), 1);

    /* No command at all is the same run. */
    clear_env();
    g_env_display = ":0";
    parse_line("", &options);
    check_int("a bare run wants one too", browser_wanted(&options, fake_env),
              1);
    parse_line("headless", &options);
    check_int("a headless one never does", browser_wanted(&options, fake_env),
              0);

    /* No display, either variable: skipped, not attempted. */
    clear_env();
    parse_line("web", &options);
    check_int("with nowhere to draw, web does not want one",
              browser_wanted(&options, fake_env), 0);

    /* By request, the flag. */
    clear_env();
    g_env_display = ":0";
    check_int("web --no-browser parses",
              parse_line("web --no-browser", &options), 0);
    check_int("and does not want one", browser_wanted(&options, fake_env),
              0);

    /* By request, the variable -- for a launcher that runs web and cannot
       reach the command line either. */
    clear_env();
    g_env_display = ":0";
    g_env_no_browser = "1";
    parse_line("web", &options);
    check_int("the variable is applied",
              options_apply_environment(&options, fake_env), 1);
    check_int("and it refuses same as the flag",
              browser_wanted(&options, fake_env), 0);

    clear_env();
    g_env_display = ":0";
    g_env_no_browser = "";
    parse_line("web", &options);
    check_int("an empty variable is not a request",
              options_apply_environment(&options, fake_env), 0);
    check_int("so the browser is still wanted",
              browser_wanted(&options, fake_env), 1);

    /*
     * What the flag has to keep doing now that it is the only spelling:
     * suppress the browser without touching anything else about `web`.
     */
    clear_env();
    g_env_display = ":0";
    {
        struct options plain, suppressed;

        parse_line("web", &plain);
        parse_line("web --no-browser", &suppressed);
        check_int("web wants a browser", browser_wanted(&plain, fake_env), 1);
        check_int("with the flag it does not",
                  browser_wanted(&suppressed, fake_env), 0);
        check_int("and the flag changes nothing about serve",
                  plain.serve, suppressed.serve);
        check_int("nor the port", plain.serve_port, suppressed.serve_port);
    }
}

static void test_the_command_word(void) {
    struct options options;
    const char *bare[] = { "sdrprobe" };
    const char *bare_flag[] = { "sdrprobe", "--frequency", "100M" };
    const char *web[] = { "sdrprobe", "web" };
    const char *headless[] = { "sdrprobe", "headless" };
    const char *bad[] = { "sdrprobe", "serv" };
    const char *second[] = { "sdrprobe", "--duration", "1", "web" };
    const char *with_port[] = { "sdrprobe", "web", "--serve-port", "9000" };
    const char *serve_view[] = { "sdrprobe", "web", "--view", "lte" };
    const char *serve_calibrate[] = { "sdrprobe", "web", "--calibrate",
                                      "gsm", "--arfcn", "113" };
    const char *serve_survey[] = { "sdrprobe", "web", "--survey" };
    const char *serve_decode[] = { "sdrprobe", "web", "--decode",
                                   "--technology", "gsm" };
    const char *serve_lte_scan[] = { "sdrprobe", "web", "--lte-scan",
                                     "20" };
    const char *serve_lte_chain[] = { "sdrprobe", "web", "--lte-chain",
                                      "--earfcn", "6200" };
    /* Ticket 07: a range no longer refuses alongside a serving command --
       it seeds the Survey tab's own sweep the moment `view survey` selects
       it. */
    const char *serve_survey_range[] = { "sdrprobe", "web",
                                         "--survey-range", "88M:108M" };

    /* No command is the default one: a browser is the live interface
       (ADR-0029). */
    check_int("no command", parse_options(1, (char **)bare, &options), 0);
    check_int("is web", options.command, COMMAND_WEB);
    check_int("and serves", options.serve, 1);
    check_int("on this machine only", options.serve_bind_kind,
              SERVE_BIND_LOOPBACK);

    check_int("a flag with no command is unaffected",
              parse_options(3, (char **)bare_flag, &options), 0);
    check_int("still web", options.command, COMMAND_WEB);

    check_int("web parses", parse_options(2, (char **)web, &options), 0);
    check_int("as COMMAND_WEB", options.command, COMMAND_WEB);
    check_int("serve follows", options.serve, 1);
    check_int("and it wants a browser", options.no_browser, 0);

    /*
     * `server` was a second word for `web --no-browser` and is gone --
     * refused by name, like any other unknown word, rather than quietly
     * meaning something new. That refusal is the check: a word this
     * program used to accept is the one most likely to be typed from
     * memory, so what it does now is worth pinning.
     */
    options.unknown_command = NULL;
    check_true("server is no longer a command",
               parse_options(2, (char **)(const char *[]){ "sdrprobe",
                                                           "server" },
                             &options) < 0);
    check_str("and it says so by name", options.unknown_command, "server");

    check_int("headless parses", parse_options(2, (char **)headless,
                                               &options), 0);
    check_int("as COMMAND_HEADLESS", options.command, COMMAND_HEADLESS);
    check_int("serve does not -- headless alone opens no Viewer link",
             options.serve, 0);

    /* An unrecognised word at argv[1] is refused, and names itself so a
       reader is not left with only the usage dump to go on. */
    options.unknown_command = NULL;
    check_true("an unknown command refuses",
               parse_options(2, (char **)bad, &options) < 0);
    check_true("and says what it saw",
               options.unknown_command &&
                   strcmp(options.unknown_command, "serv") == 0);

    /* Recognised only at argv[1] -- anywhere else it is what it always was,
       an unknown argument, refused with no command recorded. */
    options.unknown_command = NULL;
    check_true("web after another argument is not a command",
               parse_options(4, (char **)second, &options) < 0);
    check_true("and is not reported as one",
               options.unknown_command == NULL);

    check_int("a serving command still takes its own flags",
              parse_options(4, (char **)with_port, &options), 0);
    check_int("the port", options.serve_port, 9000);

    check_int("and a tab to open on",
              parse_options(4, (char **)serve_view, &options), 0);
    check_int("which it remembers", (int)options.view, (int)START_VIEW_LTE);

    /* Serving is its own run, like the calibration and the survey already
       are of each other. */
    check_true("a serving command refuses a calibration",
               parse_options(6, (char **)serve_calibrate, &options) < 0);
    check_true("a headless survey",
               parse_options(3, (char **)serve_survey, &options) < 0);
    check_int("but a survey range is not that survey -- it seeds the tab",
              parse_options(4, (char **)serve_survey_range, &options), 0);
    check_true("a headless decode",
               parse_options(5, (char **)serve_decode, &options) < 0);
    check_true("an LTE band scan",
               parse_options(4, (char **)serve_lte_scan, &options) < 0);
    check_true("and an LTE chain walk",
               parse_options(5, (char **)serve_lte_chain, &options) < 0);
}

/*
 * ADR-0027's amendment (2026-09-17): the bind address is a configuration
 * option now, and binding beyond loopback owes a token before it allows
 * control -- refused at parse time, not left to start an unauthenticated
 * listener a firewall happens to be the only thing standing in front of.
 */
static void test_serve_bind_and_token(void) {
    struct options options;
    const char *bind_any_no_token[] = { "sdrprobe", "web", "--serve-bind",
                                        "any" };
    const char *bind_address_no_token[] = { "sdrprobe", "web",
                                            "--serve-bind", "192.168.1.5" };
    const char *bind_any_with_token[] = { "sdrprobe", "web", "--serve-bind",
                                          "any", "--serve-token",
                                          "eight1234" };
    const char *bind_address_with_token[] = { "sdrprobe", "web",
                                              "--serve-bind", "192.168.1.5",
                                              "--serve-token", "eight1234" };
    const char *bind_not_an_address[] = { "sdrprobe", "web", "--serve-bind",
                                          "not-an-address", "--serve-token",
                                          "eight1234" };
    const char *token_too_short[] = { "sdrprobe", "web", "--serve-bind",
                                      "any", "--serve-token", "seven12" };
    /* 129 characters -- one past the 128-character cap. Built with
       memset() rather than a hand-typed literal: a 124-character literal
       here once, meant to be "over 128", silently tested nothing past
       124 -- counting to 129 by eye is exactly how that happened. */
    char long_token[130];
    const char *token_too_long[] = { "sdrprobe", "web", "--serve-bind",
                                     "any", "--serve-token", long_token };
    const char *token_bad_char[] = { "sdrprobe", "web", "--serve-bind",
                                     "any", "--serve-token", "has a space" };
    const char *token_alone[] = { "sdrprobe", "web", "--serve-token",
                                  "eight1234" };
    const char *bind_twice[] = { "sdrprobe", "web", "--serve-bind", "any",
                                "--serve-bind", "any", "--serve-token",
                                "eight1234" };
    const char *token_twice[] = { "sdrprobe", "web", "--serve-bind", "any",
                                 "--serve-token", "eight1234", "--serve-token",
                                 "eight1234" };
    struct in_addr expected;

    check_true("--serve-bind any with no token is refused",
              parse_options(4, (char **)bind_any_no_token, &options) < 0);
    check_true("and names --serve-token as what is missing",
              strstr(options.refusal, "--serve-token") != NULL);
    check_true("--serve-bind ADDRESS with no token is refused",
              parse_options(4, (char **)bind_address_no_token, &options) < 0);

    check_int("--serve-bind any with a token parses",
             parse_options(6, (char **)bind_any_with_token, &options), 0);
    check_int("as SERVE_BIND_ANY", options.serve_bind_kind, SERVE_BIND_ANY);

    check_int("--serve-bind ADDRESS with a token parses",
             parse_options(6, (char **)bind_address_with_token, &options), 0);
    check_int("as SERVE_BIND_ADDRESS", options.serve_bind_kind,
             SERVE_BIND_ADDRESS);
    check_true("the address round-trips through inet_pton",
              inet_pton(AF_INET, "192.168.1.5", &expected) == 1);
    check_int("into host byte order, exactly what viewer_link_open() takes",
             (int)options.serve_bind_addr, (int)ntohl(expected.s_addr));
    check_str("and the raw text is kept for messages", options.serve_bind_text,
             "192.168.1.5");

    check_true("neither \"any\" nor a parseable address is refused",
              parse_options(6, (char **)bind_not_an_address, &options) < 0);
    check_true("and the refusal names the bad value itself",
              strstr(options.refusal, "not-an-address") != NULL);
    check_true("a token under 8 characters is refused",
              parse_options(6, (char **)token_too_short, &options) < 0);
    check_true("and the refusal says how many characters it counted",
              strstr(options.refusal, "got 7") != NULL);
    memset(long_token, '1', sizeof(long_token) - 1);
    long_token[sizeof(long_token) - 1] = '\0';
    check_int("the long token is exactly 129 characters",
             (int)strlen(long_token), 129);
    check_true("a token over 128 characters is refused",
              parse_options(6, (char **)token_too_long, &options) < 0);
    check_true("and the refusal says how many characters it counted, too",
              strstr(options.refusal, "got 129") != NULL);
    check_true("a token with a character a URL query string cannot carry "
              "unescaped is refused",
              parse_options(6, (char **)token_bad_char, &options) < 0);
    check_true("and the refusal names the offending character",
              strstr(options.refusal, "' '") != NULL);

    /* A token with no --serve-bind at all is pointless but harmless --
       refusing it would only make a future run that adds --serve-bind
       have to remember to re-add the token too. */
    check_int("a token with no --serve-bind is accepted",
             parse_options(4, (char **)token_alone, &options), 0);
    check_int("still SERVE_BIND_LOOPBACK", options.serve_bind_kind,
             SERVE_BIND_LOOPBACK);

    check_true("--serve-bind given twice is refused",
              parse_options(8, (char **)bind_twice, &options) < 0);
    check_true("--serve-token given twice is refused",
              parse_options(8, (char **)token_twice, &options) < 0);
}

/*
 * `--no-token`: an explicit acknowledgement that --serve-bind is
 * reachable with no authentication at all, not an inference from
 * silence -- --serve-bind alone still refuses, exactly as before this
 * flag existed.
 */
static void test_no_token(void) {
    struct options options;
    const char *bind_any_no_token[] = { "sdrprobe", "web", "--serve-bind",
                                         "any", "--no-token" };
    const char *bind_address_no_token[] = { "sdrprobe", "web",
                                             "--serve-bind", "192.168.1.5",
                                             "--no-token" };
    const char *both[] = { "sdrprobe", "web", "--serve-bind", "any",
                          "--serve-token", "eight1234", "--no-token" };
    const char *both_reversed[] = { "sdrprobe", "web", "--serve-bind",
                                   "any", "--no-token", "--serve-token",
                                   "eight1234" };
    const char *twice[] = { "sdrprobe", "web", "--serve-bind", "any",
                           "--no-token", "--no-token" };
    const char *alone[] = { "sdrprobe", "web", "--no-token" };

    check_int("--serve-bind any --no-token parses",
             parse_options(5, (char **)bind_any_no_token, &options), 0);
    check_int("as SERVE_BIND_ANY", options.serve_bind_kind, SERVE_BIND_ANY);
    check_int("with no token", (int)(options.serve_token != NULL), 0);
    check_int("and the acknowledgement recorded",
             options.serve_allow_no_token, 1);

    check_int("--serve-bind ADDRESS --no-token parses",
             parse_options(5, (char **)bind_address_no_token, &options), 0);
    check_int("as SERVE_BIND_ADDRESS", options.serve_bind_kind,
             SERVE_BIND_ADDRESS);

    check_true("--serve-token and --no-token together contradict, refused",
              parse_options(7, (char **)both, &options) < 0);
    check_true("in either order",
              parse_options(7, (char **)both_reversed, &options) < 0);
    check_true("and the refusal names the contradiction",
              strstr(options.refusal, "--no-token") != NULL);

    check_true("--no-token given twice is refused",
              parse_options(6, (char **)twice, &options) < 0);

    /* Harmless alone, on the same principle a token alone is: nothing to
       acknowledge yet without --serve-bind, and a future run that adds
       it should not need to remember to add this too. */
    check_int("--no-token with no --serve-bind is accepted",
             parse_options(3, (char **)alone, &options), 0);
    check_int("still SERVE_BIND_LOOPBACK", options.serve_bind_kind,
             SERVE_BIND_LOOPBACK);
}

static void test_driver_selects_the_backend(void) {
    struct options options;

    /* Default is AUTO: a plain line leaves it zero, the same way COMMAND_WEB
       and SERVE_BIND_LOOPBACK default (options.h). AUTO prefers RTL and falls
       back to SoapySDR, which is what makes a bare launch find a B210. */
    parse_line("", &options);
    expect(options.driver == DEVICE_DRIVER_AUTO,
           "driver did not default to AUTO");

    accepts("--driver auto");
    accepts("--driver rtl");
    accepts("--driver rtlsdr");
    accepts("--driver soapy");

    parse_line("--driver soapy", &options);
    expect(options.driver == DEVICE_DRIVER_SOAPY,
           "--driver soapy did not select SoapySDR");
    parse_line("--driver rtlsdr", &options);
    expect(options.driver == DEVICE_DRIVER_RTLSDR,
           "--driver rtlsdr did not select RTL-SDR");
    parse_line("--driver auto", &options);
    expect(options.driver == DEVICE_DRIVER_AUTO,
           "--driver auto did not select AUTO");

    rejects("--driver");                     /* a value is required */
    rejects("--driver uhd");                 /* not a known backend name */
    rejects("--driver soapy --driver rtl");  /* once only */
}

int main(void) {
    test_receiver_identity_flags();
    test_defaults();
    test_frequency_spellings();
    test_gain_and_numbers();
    test_driver_selects_the_backend();
    test_named_values();
    test_conflicting_flags();
    test_one_run_to_a_command_line();
    test_implications();

    test_installation_flags();

    test_asking_again_needs_a_sweep();

    test_watching_needs_a_sweep();

    test_headless_calibration();

    test_headless_lte_chain();

    test_saving_a_scripted_sweep();

    test_every_screen_is_reachable();

    test_the_windows_flags_are_refused_by_name();

    test_version_flag();

    test_the_environment_answers_the_same_questions();

    test_the_command_word();
    test_the_browser();
    test_serve_bind_and_token();
    test_no_token();

    return check_report("command line");
}
