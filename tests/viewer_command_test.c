#include "check.h"

#include "server/viewer_command.h"

#include <string.h>

/*
 * The Viewer command line parser, alone: no socket, no struct app, no
 * receiver. Ticket 06's own words -- "A parser reading bytes from
 * outside the process is checked for what it rejects, not only for what
 * it accepts" -- so every case below is either a line this parser must
 * accept, with the exact value it must read out of it, or one it must
 * refuse, with a reason a Viewer can be shown.
 */

static void test_a_valid_tune_line(void) {
    struct viewer_command cmd;

    check_int("a well-formed tune line is accepted",
             viewer_command_parse("tune 948400000", 14, &cmd, NULL, 0), 0);
    check_int("its type is TUNE", cmd.type, VIEWER_COMMAND_TUNE);
    check_true("its frequency is read exactly",
              cmd.hz == 948400000u);
}

static void test_trailing_whitespace_is_tolerated(void) {
    struct viewer_command cmd;
    const char *line = "tune 948400000   \r\n";

    check_int("trailing whitespace after the value is not a trailing field",
             viewer_command_parse(line, strlen(line), &cmd, NULL, 0), 0);
    check_true("the frequency is still read correctly", cmd.hz == 948400000u);
}

static void test_leading_whitespace_is_tolerated(void) {
    struct viewer_command cmd;
    const char *line = "   tune 948400000";

    check_int("leading whitespace before the command word is accepted",
             viewer_command_parse(line, strlen(line), &cmd, NULL, 0), 0);
    check_true("the frequency is still read correctly", cmd.hz == 948400000u);
}

static void test_empty_line_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("an empty line is refused",
             viewer_command_parse("", 0, &cmd, error, sizeof(error)), -1);
    check_true("it says why", strstr(error, "empty") != NULL);
}

static void test_whitespace_only_line_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a whitespace-only line is refused",
             viewer_command_parse("   \t  ", 6, &cmd, error, sizeof(error)), -1);
    check_true("it says why", strstr(error, "empty") != NULL);
}

static void test_malformed_value_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a non-numeric value is refused",
             viewer_command_parse("tune abc", 8, &cmd, error, sizeof(error)),
             -1);
    check_true("it says why", strlen(error) > 0);
}

static void test_missing_value_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("tune with no value at all is refused",
             viewer_command_parse("tune", 4, &cmd, error, sizeof(error)), -1);
    check_true("it says why", strlen(error) > 0);
}

static void test_negative_value_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a negative value is refused",
             viewer_command_parse("tune -5", 7, &cmd, error, sizeof(error)),
             -1);
    check_true("it says why", strlen(error) > 0);
}

static void test_unrecognized_command_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("an unrecognized command word is refused",
             viewer_command_parse("wobble 100 200", 14, &cmd, error,
                                  sizeof(error)),
             -1);
    check_true("it says why", strstr(error, "unrecognized") != NULL);
}

static void test_trailing_field_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a value followed by another field is refused",
             viewer_command_parse("tune 948400000 extra", 20, &cmd, error,
                                  sizeof(error)),
             -1);
    check_true("it says why", strstr(error, "trailing") != NULL);
}

static void test_frequencies_past_32_bits(void) {
    static const char *const lines[] = { "tune 5240000000",
                                         "fm tune 5240000000",
                                         "srd tune 5240000000",
                                         "nr at 5240000000" };
    struct viewer_command cmd;
    char error[64];
    size_t i;

    for (i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        check_int(lines[i], viewer_command_parse(lines[i], strlen(lines[i]),
                                                 &cmd, error, sizeof(error)),
                  0);
        check_true("is that one and not another", cmd.hz == 5240000000u);
    }
}

static void test_out_of_range_value_is_refused(void) {
    struct viewer_command cmd;
    char error[64];
    const char *line = "tune 99999999999999999999"; /* past any receiver */

    check_int("a value that overflows is refused",
             viewer_command_parse(line, strlen(line), &cmd, error,
                                  sizeof(error)),
             -1);
    check_true("it says why", strstr(error, "range") != NULL);
}

static void test_a_line_at_the_bound_is_refused(void) {
    struct viewer_command cmd;
    char error[64];
    char line[VIEWER_COMMAND_LINE_MAX + 32];
    size_t i;

    /* "tune " followed by digits well past VIEWER_COMMAND_LINE_MAX --
       this parser must refuse it outright rather than reading past its
       own fixed buffer. */
    memcpy(line, "tune ", 5);
    for (i = 5; i < sizeof(line) - 1; i++)
        line[i] = '9';
    line[sizeof(line) - 1] = '\0';

    check_int("a line at or past the bound is refused",
             viewer_command_parse(line, strlen(line), &cmd, error,
                                  sizeof(error)),
             -1);
    check_true("it says why", strstr(error, "long") != NULL);
}

static void test_error_is_truncated_to_fit_rather_than_overflowing(void) {
    struct viewer_command cmd;
    char tiny[4];

    check_int("a refusal still returns -1 with a tiny error buffer",
             viewer_command_parse("", 0, &cmd, tiny, sizeof(tiny)), -1);
    check_true("the tiny buffer is left NUL-terminated",
              tiny[sizeof(tiny) - 1] == '\0' || strlen(tiny) < sizeof(tiny));
}

/*
 * Ticket 07's second command: "view scope" and "view survey", the same
 * shape as "tune <hz>" but naming a screen instead of a value.
 */
static void test_a_valid_view_scope_line(void) {
    struct viewer_command cmd;

    check_int("view scope is accepted",
             viewer_command_parse("view scope", 10, &cmd, NULL, 0), 0);
    check_int("its type is VIEW", cmd.type, VIEWER_COMMAND_VIEW);
    check_int("naming the Scope", cmd.screen, VIEWER_SCREEN_SCOPE);
}

static void test_a_valid_view_survey_line(void) {
    struct viewer_command cmd;

    check_int("view survey is accepted",
             viewer_command_parse("view survey", 11, &cmd, NULL, 0), 0);
    check_int("its type is VIEW", cmd.type, VIEWER_COMMAND_VIEW);
    check_int("naming the Survey", cmd.screen, VIEWER_SCREEN_SURVEY);
}

/*
 * Ticket 14's Phase 4 adds the first screen name that is not a tab: FM is
 * the Decode tab with DECODE_FM chosen, so `viewer_session.c` answers it
 * with `show_decode()` and not `set_tab()`. None of that is this
 * parser's business -- what is, is that the name resolves at all, which it
 * did not until the two hand-written `strcmp`s became a table.
 */
static void test_a_valid_view_fm_line(void) {
    struct viewer_command cmd;

    check_int("view fm is accepted",
             viewer_command_parse("view fm", 7, &cmd, NULL, 0), 0);
    check_int("its type is VIEW", cmd.type, VIEWER_COMMAND_VIEW);
    check_int("naming FM", cmd.screen, VIEWER_SCREEN_FM);
}

/*
 * A prefix of a real screen name, and a real name with something appended.
 * The table is matched with strcmp against a token sscanf already delimited,
 * so neither can pass -- which is worth pinning precisely because a
 * length-prefix match is the plausible way to write this wrong, and `fm`
 * being two characters makes an accidental prefix match cheap to hit.
 */
static void test_a_screen_name_matches_whole_or_not_at_all(void) {
    struct viewer_command cmd;
    char error[64];

    check_true("a prefix of a screen name is refused",
              viewer_command_parse("view f", 6, &cmd, error, sizeof(error)) < 0);
    check_str("and says why", error, "unrecognized screen");
    check_true("a screen name with more after it is refused",
              viewer_command_parse("view fmx", 8, &cmd, error,
                                   sizeof(error)) < 0);
    check_str("and says why", error, "unrecognized screen");
}

static void test_view_tolerates_the_same_whitespace_tune_does(void) {
    struct viewer_command cmd;
    const char *leading = "   view survey";
    const char *trailing = "view survey   \r\n";

    check_int("leading whitespace before the command word",
             viewer_command_parse(leading, strlen(leading), &cmd, NULL, 0), 0);
    check_int("still reads Survey", cmd.screen, VIEWER_SCREEN_SURVEY);
    check_int("trailing whitespace after the screen name",
             viewer_command_parse(trailing, strlen(trailing), &cmd, NULL, 0),
             0);
    check_int("still reads Survey", cmd.screen, VIEWER_SCREEN_SURVEY);
}

static void test_view_with_no_screen_is_refused(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("view with nothing after it is refused",
             viewer_command_parse("view", 4, &cmd, error, sizeof(error)), -1);
    check_true("it says why", strstr(error, "screen") != NULL);
}

/*
 * A name the table does not hold.
 *
 * This asked about `view lte` until the LTE view landed and the table grew a
 * row for it -- the last of ticket 07's seven, so there is no unserved
 * screen left to name. A check written against "the one that is missing" has
 * a shelf life; one written against a name nothing will ever serve does not.
 */
static void test_view_of_an_unrecognized_screen_is_refused(void) {
    struct viewer_command cmd;
    char error[64];
    const char *line = "view nosuchscreen";

    check_int("a screen this link does not serve is refused",
             viewer_command_parse(line, strlen(line), &cmd, error,
                                  sizeof(error)),
             -1);
    check_true("it says why", strstr(error, "screen") != NULL);
}

static void test_view_with_a_trailing_field_is_refused(void) {
    struct viewer_command cmd;
    char error[64];
    const char *line = "view survey now";

    check_int("a third word is refused",
             viewer_command_parse(line, strlen(line), &cmd, error,
                                  sizeof(error)),
             -1);
    check_true("it says why", strstr(error, "trailing") != NULL);
}

/* Two commands, one parser, and each still refuses the word the other
   command owns as a value/screen it does not recognise the other way --
   tune does not accept a screen name, view does not accept a frequency. */
static void test_the_two_commands_do_not_bleed_into_each_other(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("tune with a screen name where a number belongs is refused",
             viewer_command_parse("tune survey", 11, &cmd, error,
                                  sizeof(error)),
             -1);
    check_int("view with a frequency where a screen name belongs is refused",
             viewer_command_parse("view 948400000", 14, &cmd, error,
                                  sizeof(error)),
             -1);
}

static void test_a_null_error_buffer_is_accepted(void) {
    struct viewer_command cmd;

    check_int("a caller that does not want a reason gets -1 with no crash",
             viewer_command_parse("", 0, &cmd, NULL, 0), -1);
}

/* The parser, with the line's length taken for you. */
static int parse(const char *line, struct viewer_command *cmd, char *error) {
    return viewer_command_parse(line, strlen(line), cmd, error, 64);
}

/*
 * `set <field> <value>` stages, and `apply` commits.
 *
 * Two commands rather than one, and that is load-bearing: one step of a
 * stepper must not restart acquisition, and `settings_apply()` validates the
 * staged set *together*, so a rejected PPM must not also lose a transform
 * size the reader had just chosen -- which is already why that function
 * applies the size first (`web-visualization/17`).
 */
static void test_set_stages_one_field(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a signed correction", parse("set ppm -32", &cmd, error), 0);
    check_int("is a set", cmd.type, VIEWER_COMMAND_SET);
    check_int("of the tuning correction", cmd.setting, VIEWER_SETTING_PPM);
    check_close("with its value", cmd.ppm, -32.0, 0.0);
    check_int("one with hundredths", parse("set ppm -3.64", &cmd, error), 0);
    check_close("keeps them", cmd.ppm, -3.64, 1e-9);

    check_int("a transform size", parse("set fft 16384", &cmd, error), 0);
    check_int("names the field", cmd.setting, VIEWER_SETTING_FFT);
    check_int("and the size", cmd.value, 16384);

    check_int("a gain step", parse("set gain 12", &cmd, error), 0);
    check_int("by index", cmd.setting, VIEWER_SETTING_GAIN);
    check_int("into the device's own list", cmd.value, 12);
}

/*
 * `fft <size>` is the Scope header's this-run-only transform size -- a command
 * of its own because it persists nothing where `set fft` + `apply` does. The
 * parser only reads an integer; which sizes the program offers is the session's
 * to judge, the same split `set fft` uses, so a non-offered-but-integer size
 * (1000) parses here and is refused later.
 */
static void test_fft_sets_the_transform_size_this_run(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a transform size", parse("fft 4096", &cmd, error), 0);
    check_int("is an FFT command", cmd.type, VIEWER_COMMAND_FFT);
    check_int("carrying the size in value", cmd.value, 4096);

    /* An integer the applier will reject still parses: shape here, value there. */
    check_int("an integer that is not an offered size still parses",
              parse("fft 1000", &cmd, error), 0);
    check_int("and carries it for the applier to refuse", cmd.value, 1000);

    check_int("no size at all is refused", parse("fft", &cmd, error), -1);
    check_true("and it says what is missing",
               strstr(error, "transform size") != NULL);
    check_int("a non-integer size is refused",
              parse("fft wide", &cmd, error), -1);
    check_true("as an integer problem",
               strstr(error, "integer") != NULL);
    check_int("a trailing field is refused",
              parse("fft 4096 now", &cmd, error), -1);
}

/*
 * A toggle takes `on` and `off` as well as 1 and 0, because typing
 * `set dc on` is what a person does and refusing it to save a line of
 * parsing would be a rule nobody wants.
 */
static void test_a_toggle_takes_words_as_well_as_numbers(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("on", parse("set dc on", &cmd, error), 0);
    check_int("is one", cmd.value, 1);
    check_int("off", parse("set drift off", &cmd, error), 0);
    check_int("is zero", cmd.value, 0);
    check_int("and so is 0", parse("set dc 0", &cmd, error), 0);
    check_int("still zero", cmd.value, 0);

    check_int("but not a number that is neither",
              parse("set dc 7", &cmd, error), -1);
    check_true("and it says why", strstr(error, "on or off") != NULL);
}

/*
 * The bounds are the applier's own, stated in the command table so a value
 * is refused where it was typed rather than two layers later with a
 * different sentence.
 */
static void test_a_value_out_of_range_is_refused_here(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("the applier's own bound", parse("set ppm 1000", &cmd, error),
              0);
    check_int("one past it", parse("set ppm 1001", &cmd, error), -1);
    check_true("and it says so", strstr(error, "-1000 to 1000") != NULL);
    check_int("and the other end", parse("set ppm -1001", &cmd, error), -1);

    check_int("a value that is not a number at all",
              parse("set ppm twelve", &cmd, error), -1);
    check_true("says what is", strstr(error, "number") != NULL);
}

static void test_set_and_apply_are_refused_when_malformed(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a field nobody has", parse("set colour 3", &cmd, error), -1);
    check_true("is named as such", strstr(error, "setting") != NULL);
    check_int("a field with no value", parse("set ppm", &cmd, error), -1);
    check_int("no field at all", parse("set", &cmd, error), -1);
    check_int("and a trailing field", parse("set ppm 3 now", &cmd, error),
              -1);

    check_int("apply takes nothing", parse("apply", &cmd, error), 0);
    check_int("and is an apply", cmd.type, VIEWER_COMMAND_APPLY);
    check_int("so a trailing field is refused",
              parse("apply now", &cmd, error), -1);
    check_int("cancel takes nothing", parse("cancel", &cmd, error), 0);
    check_int("and is a cancel", cmd.type, VIEWER_COMMAND_CANCEL);
    check_int("so a trailing field is refused there too",
              parse("cancel now", &cmd, error), -1);
}

/* The two overlays are screens, because that is what `receiver_state.screen`
   reports when one is up: a full-screen modal over whatever tab is
   underneath (ADR-0008). */
static void test_the_overlays_are_screens(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("settings", parse("view settings", &cmd, error), 0);
    check_int("is a screen", cmd.screen, VIEWER_SCREEN_SETTINGS);
    check_int("calibration", parse("view calibration", &cmd, error), 0);
    check_int("too", cmd.screen, VIEWER_SCREEN_CALIBRATION);
}

/*
 * `calibrate <reference>` starts a measurement, and `calibrate stop` ends
 * one. It does **not** apply the result, and the check says so by what it
 * does not assert: a calibration writes a standing fact about this receiver
 * at this site (ADR-0018, ADR-0022), so applying it is `calibrate stage` plus
 * `apply` -- one more deliberate act, which is what stops a browser
 * silently recalibrating a receiver.
 */
static void test_calibrate_names_its_reference(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("the GSM reference", parse("calibrate gsm", &cmd, error), 0);
    check_int("is a calibrate", cmd.type, VIEWER_COMMAND_CALIBRATE);
    check_int("against a tone", cmd.reference, VIEWER_CALIBRATE_GSM);

    check_int("the LTE one", parse("calibrate lte", &cmd, error), 0);
    check_int("against a cell", cmd.reference, VIEWER_CALIBRATE_LTE);

    check_int("the GPS", parse("calibrate gps", &cmd, error), 0);
    check_int("against its pulse", cmd.reference, VIEWER_CALIBRATE_GPS);
    check_int("which has no channel", parse("calibrate gps 1", &cmd, error),
              -1);
    check_int("and stopping", parse("calibrate stop", &cmd, error), 0);
    check_int("is the same command", cmd.type, VIEWER_COMMAND_CALIBRATE);
    check_int("asking for a stop", cmd.reference, VIEWER_CALIBRATE_STOP);

    /* Its own word and not `set ppm <n>`: the number cannot say it was
       measured, and only a measured one is saved (ticket 18). */
    check_int("and staging a lock", parse("calibrate stage", &cmd, error), 0);
    check_int("is the same command too", cmd.type, VIEWER_COMMAND_CALIBRATE);
    check_int("asking for the suggestion", cmd.reference,
              VIEWER_CALIBRATE_STAGE);
    check_int("which carries no number of its own",
              parse("calibrate stage 32", &cmd, error), -1);

    check_int("and claiming an old one", parse("calibrate claim", &cmd, error),
              0);
    check_int("asking for that", cmd.reference, VIEWER_CALIBRATE_CLAIM);

    check_int("a channel", parse("calibrate arfcn 69", &cmd, error), 0);
    check_int("is GSM's", cmd.reference, VIEWER_CALIBRATE_GSM);
    check_int("by number", cmd.value, 69);
    check_int("a cell's", parse("calibrate earfcn 6200", &cmd, error), 0);
    check_int("is LTE's", cmd.reference, VIEWER_CALIBRATE_LTE);
    check_int("by number too", cmd.value, 6200);
    check_int("no channel", parse("calibrate arfcn", &cmd, error), -1);
    check_int("channel zero", parse("calibrate arfcn 0", &cmd, error), -1);
    check_int("a scan", parse("calibrate scan-gsm", &cmd, error), 0);
    check_int("of GSM", cmd.reference, VIEWER_CALIBRATE_SCAN_GSM);
    check_int("a search", parse("calibrate auto", &cmd, error), 0);
    check_int("for any reference", cmd.reference, VIEWER_CALIBRATE_AUTO);
    check_int("a band", parse("calibrate scan-lte 20", &cmd, error), 0);
    check_int("of LTE", cmd.reference, VIEWER_CALIBRATE_SCAN_LTE);
    check_int("by its number", cmd.value, 20);
    check_int("a scan with no band",
              parse("calibrate scan-lte", &cmd, error), -1);

    check_int("a reference nobody has",
              parse("calibrate nmr", &cmd, error), -1);
    check_true("is named as such", strstr(error, "reference") != NULL);
    check_int("and none at all", parse("calibrate", &cmd, error), -1);
    check_int("nor a trailing field",
              parse("calibrate gsm now", &cmd, error), -1);
}

/*
 * `scan fm` starts the FM band walk and `scan stop` ends it -- the browser's
 * only route to a sweep, since in `web` mode there is no window to press the
 * button. Unlike `calibrate` it applies nothing, so there is no second act to
 * guard; the parser's whole job is to name the target and refuse the rest.
 */
/*
 * `select <kind> <n>` is a click on a view's list or chart -- a GSM channel,
 * an LTE scan row, a survey candidate. The index is bounded by the runtime
 * function it calls, not here; the parser's job is the kind and a non-negative
 * integer.
 */
static void test_select_names_a_kind_and_an_index(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a GSM channel", parse("select arfcn 69", &cmd, error), 0);
    check_int("is a select", cmd.type, VIEWER_COMMAND_SELECT);
    check_int("of an ARFCN", cmd.select, VIEWER_SELECT_ARFCN);
    check_int("carrying the index", cmd.value, 69);

    check_int("an LTE cell row", parse("select cell 3", &cmd, error), 0);
    check_int("by row", cmd.select, VIEWER_SELECT_CELL);
    check_int("carrying the row", cmd.value, 3);

    check_int("a survey candidate", parse("select candidate 0", &cmd, error), 0);
    check_int("by index", cmd.select, VIEWER_SELECT_CANDIDATE);

    check_int("a kind nobody has", parse("select cell_x 1", &cmd, error), -1);
    check_int("a missing index", parse("select arfcn", &cmd, error), -1);
    check_int("a non-numeric index", parse("select arfcn x", &cmd, error), -1);
    check_int("a negative index", parse("select arfcn -1", &cmd, error), -1);
    check_int("a trailing field", parse("select arfcn 1 2", &cmd, error), -1);
}

static void test_scan_names_its_target(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("the FM band", parse("scan fm", &cmd, error), 0);
    check_int("is a scan", cmd.type, VIEWER_COMMAND_SCAN);
    check_int("of band II", cmd.scan, VIEWER_SCAN_FM);

    check_int("the LTE band", parse("scan lte", &cmd, error), 0);
    check_int("is also a scan", cmd.type, VIEWER_COMMAND_SCAN);
    check_int("of an LTE band", cmd.scan, VIEWER_SCAN_LTE);

    check_int("the WiFi channels", parse("scan wifi", &cmd, error), 0);
    check_int("of WiFi", cmd.scan, VIEWER_SCAN_WIFI);
    check_int("the 5G band", parse("scan nr", &cmd, error), 0);
    check_int("is one too", cmd.type, VIEWER_COMMAND_SCAN);
    check_int("of a 5G band", cmd.scan, VIEWER_SCAN_NR);

    check_int("and stopping", parse("scan stop", &cmd, error), 0);
    check_int("is the same command", cmd.type, VIEWER_COMMAND_SCAN);
    check_int("asking for a stop", cmd.scan, VIEWER_SCAN_STOP);

    check_int("a target nobody has", parse("scan dab", &cmd, error), -1);
    check_true("is named as such", strstr(error, "scan") != NULL);
    check_int("and none at all", parse("scan", &cmd, error), -1);
    check_int("nor a trailing field", parse("scan fm now", &cmd, error), -1);
}

static void test_sweep_carries_the_range(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("a range and dwell", parse("sweep 24M 1766M 0.10", &cmd, error),
              0);
    check_int("is a sweep", cmd.type, VIEWER_COMMAND_SWEEP);
    check_str("carrying the from text", cmd.sweep_from, "24M");
    check_str("the to text", cmd.sweep_to, "1766M");
    check_str("and the dwell text", cmd.sweep_dwell, "0.10");
    check_int("not a stop", cmd.sweep_stop, 0);

    /* The three stay text: the server runs them through parse_frequency, so a
       plain-Hz spelling passes through just as the window's field would take. */
    check_int("plain Hz too", parse("sweep 948400000 950000000 0.2", &cmd,
                                     error), 0);
    check_str("as text", cmd.sweep_from, "948400000");

    check_int("stopping", parse("sweep stop", &cmd, error), 0);
    check_int("is the same command", cmd.type, VIEWER_COMMAND_SWEEP);
    check_int("asking for a stop", cmd.sweep_stop, 1);

    check_int("a missing dwell", parse("sweep 24M 1766M", &cmd, error), -1);
    check_int("nothing at all", parse("sweep", &cmd, error), -1);
    check_int("a trailing field", parse("sweep 24M 1766M 0.10 now", &cmd,
                                        error), -1);
    check_int("a trailing field after stop",
              parse("sweep stop now", &cmd, error), -1);
}

static void test_survey_actions(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("ask", parse("survey ask", &cmd, error), 0);
    check_int("is a survey command", cmd.type, VIEWER_COMMAND_SURVEY);
    check_int("asking again", cmd.survey_action, VIEWER_SURVEY_ASK);

    check_int("ask stop", parse("survey ask stop", &cmd, error), 0);
    check_int("ends it", cmd.survey_action, VIEWER_SURVEY_ASK_STOP);

    check_int("watch", parse("survey watch", &cmd, error), 0);
    check_int("starts a watch", cmd.survey_action, VIEWER_SURVEY_WATCH);

    check_int("watch stop", parse("survey watch stop", &cmd, error), 0);
    check_int("stops a watch", cmd.survey_action, VIEWER_SURVEY_WATCH_STOP);

    check_int("save", parse("survey save", &cmd, error), 0);
    check_int("saves the sweep", cmd.survey_action, VIEWER_SURVEY_SAVE);

    check_int("a site", parse("survey site home-desk", &cmd, error), 0);
    check_int("sets the site", cmd.survey_action, VIEWER_SURVEY_SITE);
    check_str("carrying the name", cmd.survey_text, "home-desk");

    /* A site name is free text and keeps its spaces -- "home sala estar" is one
       place, not three trailing fields. */
    check_int("a site with spaces",
              parse("survey site home sala estar", &cmd, error), 0);
    check_str("kept whole", cmd.survey_text, "home sala estar");

    check_int("an antenna", parse("survey antenna telescopic", &cmd, error), 0);
    check_int("sets the antenna", cmd.survey_action, VIEWER_SURVEY_ANTENNA);
    check_str("carrying it", cmd.survey_text, "telescopic");

    /* What can be done with the candidate that is selected. */
    check_int("around", parse("survey around", &cmd, error), 0);
    check_int("sweeps around it", cmd.survey_action, VIEWER_SURVEY_AROUND);
    check_str("at the dwell already set", cmd.sweep_dwell, "");
    check_int("or at one it names",
              parse("survey around 0.50", &cmd, error), 0);
    check_str("carried as typed", cmd.sweep_dwell, "0.50");
    check_int("and nothing after that",
              parse("survey around 0.50 now", &cmd, error), -1);
    check_int("zoom", parse("survey zoom 90M 92.5M 0.10", &cmd, error), 0);
    check_int("sweeps that part", cmd.survey_action, VIEWER_SURVEY_ZOOM);
    check_str("from here", cmd.sweep_from, "90M");
    check_str("to there", cmd.sweep_to, "92.5M");
    check_int("needing all three",
              parse("survey zoom 90M 92.5M", &cmd, error), -1);
    check_int("and nothing after them",
              parse("survey zoom 90M 92.5M 0.10 now", &cmd, error), -1);
    check_int("back", parse("survey back", &cmd, error), 0);
    check_int("goes back", cmd.survey_action, VIEWER_SURVEY_BACK);
    check_int("waterfall", parse("survey waterfall", &cmd, error), 0);
    check_int("opens the waterfall", cmd.survey_action,
              VIEWER_SURVEY_WATERFALL);
    check_int("inspect", parse("survey inspect", &cmd, error), 0);
    check_int("opens its decoder", cmd.survey_action, VIEWER_SURVEY_INSPECT);
    check_int("naming no candidate",
              parse("survey inspect 3", &cmd, error), -1);

    check_int("an action nobody has", parse("survey confirm", &cmd, error), -1);
    check_int("none at all", parse("survey", &cmd, error), -1);
    check_int("a trailing field after ask",
              parse("survey ask now", &cmd, error), -1);
    check_int("a trailing field after watch stop",
              parse("survey watch stop now", &cmd, error), -1);
    check_int("watch with a sub nobody has",
              parse("survey watch forever", &cmd, error), -1);
    check_int("site with no name", parse("survey site", &cmd, error), -1);
    check_int("save takes nothing after it",
              parse("survey save now", &cmd, error), -1);
}

static void test_a_view_has_its_own_controls(void) {
    struct viewer_command cmd;
    char error[64];

    check_int("fm tune", parse("fm tune 89500000", &cmd, error), 0);
    check_int("is an action", cmd.type, VIEWER_COMMAND_ACTION);
    check_int("FM's own", cmd.action, VIEWER_ACTION_FM_TUNE);
    check_true("with its frequency", cmd.hz == 89500000u);
    check_int("srd tune", parse("srd tune 434000000", &cmd, error), 0);
    check_int("SRD's own", cmd.action, VIEWER_ACTION_SRD_TUNE);
    check_int("srd down", parse("srd down", &cmd, error), 0);
    check_int("goes down", cmd.action, VIEWER_ACTION_SRD_DOWN);
    check_int("srd up", parse("srd up", &cmd, error), 0);
    check_int("goes up", cmd.action, VIEWER_ACTION_SRD_UP);
    check_int("srd home", parse("srd home", &cmd, error), 0);
    check_int("goes home", cmd.action, VIEWER_ACTION_SRD_HOME);
    check_int("adsb home", parse("adsb home", &cmd, error), 0);
    check_int("goes home too", cmd.action, VIEWER_ACTION_ADSB_HOME);

    check_int("gsm back", parse("gsm back", &cmd, error), 0);
    check_int("goes back", cmd.action, VIEWER_ACTION_GSM_BACK);
    check_int("lte band", parse("lte band 20", &cmd, error), 0);
    check_int("chooses one", cmd.action, VIEWER_ACTION_LTE_BAND);
    check_int("by number", cmd.value, 20);
    check_int("no number", parse("lte band", &cmd, error), -1);
    check_int("a word for one", parse("lte band b20", &cmd, error), -1);
    check_int("two of them", parse("lte band 20 8", &cmd, error), -1);
    check_int("below zero", parse("lte band -1", &cmd, error), -1);
    check_int("lte again", parse("lte again", &cmd, error), 0);
    check_int("reads again", cmd.action, VIEWER_ACTION_LTE_READ_AGAIN);
    check_int("which moves the receiver", viewer_command_moves_receiver(&cmd),
              1);
    check_int("and takes nothing", parse("lte again 20", &cmd, error), -1);
    check_int("wifi channel", parse("wifi channel 11", &cmd, error), 0);
    check_int("goes to one", cmd.action, VIEWER_ACTION_WIFI_CHANNEL);
    check_int("by number", cmd.value, 11);
    check_int("which one is needed", parse("wifi channel", &cmd, error), -1);
    check_int("wifi band", parse("wifi band 5", &cmd, error), 0);
    check_int("goes to one", cmd.action, VIEWER_ACTION_WIFI_BAND);
    check_int("wifi save", parse("wifi save", &cmd, error), 0);
    check_int("writes the log", cmd.action, VIEWER_ACTION_WIFI_SAVE);
    check_int("and takes no name", parse("wifi save /tmp/x", &cmd, error), -1);
    check_int("nr cell", parse("nr cell 3", &cmd, error), 0);
    check_int("measures it", cmd.action, VIEWER_ACTION_NR_CELL);
    check_int("by its place", cmd.value, 3);
    check_int("nr band", parse("nr band 28", &cmd, error), 0);
    check_int("chooses it", cmd.action, VIEWER_ACTION_NR_BAND);
    check_int("by number", cmd.value, 28);
    check_int("which one is needed", parse("nr band", &cmd, error), -1);
    check_int("nr at", parse("nr at 3620640000", &cmd, error), 0);
    check_int("looks there", cmd.action, VIEWER_ACTION_NR_AT);
    check_true("in hertz", cmd.hz == 3620640000u);
    check_int("which one is needed", parse("nr at", &cmd, error), -1);
    check_int("and it is one", parse("nr at 78 5", &cmd, error), -1);
    check_int("lte cell", parse("lte cell 158", &cmd, error), 0);
    check_int("shows one", cmd.action, VIEWER_ACTION_LTE_CELL);
    check_int("by identity", cmd.value, 158);
    check_int("where the receiver is", viewer_command_moves_receiver(&cmd), 0);
    check_int("which one is needed", parse("lte cell", &cmd, error), -1);
    check_int("lte any", parse("lte any", &cmd, error), 0);
    check_int("goes back to any", cmd.action, VIEWER_ACTION_LTE_ANY);
    check_int("scan gsm", parse("scan gsm", &cmd, error), 0);
    check_int("scans GSM", cmd.scan, VIEWER_SCAN_GSM);

    check_int("record", parse("lte record", &cmd, error), 0);
    check_int("records", cmd.action, VIEWER_ACTION_LTE_RECORD);
    check_int("nobody names the file",
              parse("lte record /tmp/x", &cmd, error), -1);
    check_int("srd record", parse("srd record 0.5", &cmd, error), 0);
    check_close("for as long as typed", cmd.seconds, 0.5, 1e-9);
    check_int("or not typed", parse("srd record", &cmd, error), 0);
    check_close("the default", cmd.seconds, 2.0, 1e-9);
    check_int("too long", parse("srd record 31", &cmd, error), -1);
    check_true("says the bound", strstr(error, "0.1 to 30") != NULL);
    check_int("no time at all", parse("srd record 0", &cmd, error), -1);
    check_int("not a time", parse("srd record ../x", &cmd, error), -1);
    check_int("a decode refinement", parse("gsm trellis off", &cmd, error), 0);
    check_int("by name", cmd.action, VIEWER_ACTION_GSM_TRELLIS);
    check_int("off", cmd.value, 0);
    check_int("another", parse("gsm filter on", &cmd, error), 0);
    check_int("is another", cmd.action, VIEWER_ACTION_GSM_FILTER);
    check_int("and the third", parse("gsm fncfo on", &cmd, error), 0);
    check_int("is the third", cmd.action, VIEWER_ACTION_GSM_FNCFO);
    check_int("one with no setting", parse("gsm filter", &cmd, error), -1);
    check_int("the held frame", parse("adsb hold on", &cmd, error), 0);
    check_int("is ADS-B's", cmd.action, VIEWER_ACTION_ADSB_HOLD);
    check_int("auto-save", parse("srd autosave on", &cmd, error), 0);
    check_int("on", cmd.value, 1);
    check_int("and off", parse("srd autosave off", &cmd, error), 0);
    check_int("is off", cmd.value, 0);
    check_int("nothing else", parse("srd autosave 1", &cmd, error), -1);

    check_int("a signal off a waterfall",
              parse("signal open 948400000 123456789012", &cmd, error), 0);
    check_int("which", cmd.action, VIEWER_ACTION_SIGNAL_OPEN);
    check_int("where", cmd.hz, 948400000);
    check_int("and which row", cmd.row_ms == 123456789012ull, 1);
    check_int("no row", parse("signal open 948400000", &cmd, error), -1);
    check_int("nor half of one",
              parse("signal open 948400000 12.5", &cmd, error), -1);
    check_int("nor before the first",
              parse("signal open 948400000 -1", &cmd, error), -1);
    check_int("nor no frequency", parse("signal open x 1", &cmd, error), -1);
    check_int("saved", parse("signal save", &cmd, error), 0);
    check_int("never under a name", parse("signal save a.bin", &cmd, error),
              -1);
    check_int("reported on", parse("signal report", &cmd, error), 0);
    check_int("put away", parse("signal close", &cmd, error), 0);

    check_int("no frequency", parse("fm tune", &cmd, error), -1);
    check_true("it says why", strstr(error, "requires") != NULL);
    check_int("words for a frequency", parse("fm tune abc", &cmd, error), -1);
    check_int("a unit", parse("srd tune 434M", &cmd, error), -1);
    check_int("two frequencies", parse("fm tune 1 2", &cmd, error), -1);
    check_int("past 32 bits",
              parse("fm tune 99999999999999999999999", &cmd, error), -1);
    check_int("an arrow takes nothing", parse("srd up 2", &cmd, error), -1);
    check_int("a control nobody has", parse("adsb up", &cmd, error), -1);
    check_true("it says why", strstr(error, "no such control") != NULL);
    check_int("none at all", parse("srd", &cmd, error), -1);
}

/* Everything the page can send that ends a drift re-check first, and the
   commands beside them that must not. */
static void test_which_commands_take_the_receiver(void) {
    static const struct {
        const char *line;
        int moves;
    } lines[] = {
        { "tune 948400000", 1 },   { "view gsm", 1 },
        { "view settings", 1 },    { "view gps", 0 },
        { "calibrate auto", 1 },
        { "calibrate stop", 1 },   { "scan lte", 1 },
        { "scan nr", 1 },
        { "scan wifi", 1 },        { "wifi channel 11", 1 },
        { "wifi band 5", 1 },
        { "wifi save", 0 },        { "view wifi", 1 },
        { "nr cell 0", 1 },
        { "nr at 783750000", 1 },
        { "nr band 28", 0 },
        { "select arfcn 69", 1 },  { "sweep 88M 108M 0.1", 1 },
        { "survey ask", 1 },       { "survey waterfall", 1 },
        { "fm tune 89500000", 1 }, { "srd up", 1 },
        { "adsb home", 1 },        { "gsm back", 1 },
        /* These end it themselves, or refuse because of it. */
        { "apply", 0 },            { "survey site roof", 0 },
        { "cancel", 0 },           { "survey zoom 90M 92M 0.1", 1 },
        { "calibrate claim", 0 },  { "gsm record", 0 },
        /* And these touch no receiver. */
        { "set ppm 3", 0 },        { "fft 4096", 0 },
        { "calibrate stage", 0 },  { "survey save", 0 },
        { "survey back", 0 },
        { "signal close", 0 },     { "adsb hold on", 0 }
    };
    size_t i;

    for (i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        struct viewer_command cmd;

        memset(&cmd, 0, sizeof(cmd));
        check_int(lines[i].line,
                  viewer_command_parse(lines[i].line, strlen(lines[i].line),
                                       &cmd, NULL, 0), 0);
        check_int(lines[i].line, viewer_command_moves_receiver(&cmd),
                  lines[i].moves);
    }
}

int main(void) {
    test_which_commands_take_the_receiver();
    test_a_view_has_its_own_controls();
    test_calibrate_names_its_reference();
    test_scan_names_its_target();
    test_sweep_carries_the_range();
    test_survey_actions();
    test_select_names_a_kind_and_an_index();
    test_set_stages_one_field();
    test_fft_sets_the_transform_size_this_run();
    test_a_toggle_takes_words_as_well_as_numbers();
    test_a_value_out_of_range_is_refused_here();
    test_set_and_apply_are_refused_when_malformed();
    test_the_overlays_are_screens();
    test_a_valid_tune_line();
    test_trailing_whitespace_is_tolerated();
    test_leading_whitespace_is_tolerated();
    test_empty_line_is_refused();
    test_whitespace_only_line_is_refused();
    test_malformed_value_is_refused();
    test_missing_value_is_refused();
    test_negative_value_is_refused();
    test_unrecognized_command_is_refused();
    test_trailing_field_is_refused();
    test_frequencies_past_32_bits();
    test_out_of_range_value_is_refused();
    test_a_line_at_the_bound_is_refused();
    test_error_is_truncated_to_fit_rather_than_overflowing();
    test_a_valid_view_scope_line();
    test_a_valid_view_survey_line();
    test_a_valid_view_fm_line();
    test_a_screen_name_matches_whole_or_not_at_all();
    test_view_tolerates_the_same_whitespace_tune_does();
    test_view_with_no_screen_is_refused();
    test_view_of_an_unrecognized_screen_is_refused();
    test_view_with_a_trailing_field_is_refused();
    test_the_two_commands_do_not_bleed_into_each_other();
    test_a_null_error_buffer_is_accepted();
    return check_report("the Viewer command line parser");
}
