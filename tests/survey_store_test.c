#include "check.h"

#include "runtime/survey_store.h"
#include "runtime/survey_record.h"
#include "core/survey_suspect.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


/*
 * Whether every container the file opens is closed, ignoring what is inside
 * a string.
 *
 * Not a parser: it cannot see a missing comma or a duplicated key. It catches
 * exactly the fault this writer has shipped twice in one day -- a field
 * emitted in the wrong place and an array never closed, both of them a format
 * string with a bracket missing -- and both survived every substring
 * assertion in this file, because a substring is there whether or not the
 * thing around it is well formed.
 */
static int json_balanced(const char *text) {
    int curly = 0, square = 0, in_string = 0;
    const char *at;

    for (at = text; *at; at++) {
        if (in_string) {
            if (*at == '\\' && at[1])
                at++;
            else if (*at == '"')
                in_string = 0;
            continue;
        }
        switch (*at) {
        case '"': in_string = 1; break;
        case '{': curly++; break;
        case '}': curly--; break;
        case '[': square++; break;
        case ']': square--; break;
        default: break;
        }
        if (curly < 0 || square < 0)
            return 0;    /* closed something that was never opened */
    }
    return !in_string && curly == 0 && square == 0;
}

/* How many times `needle` appears in `hay`. */
static int count_occurrences(const char *hay, const char *needle) {
    int n = 0;
    const char *at = hay;

    while ((at = strstr(at, needle)) != NULL) {
        n++;
        at++;
    }
    return n;
}


/*
 * The two parts of saving a sweep that can go wrong quietly.
 *
 * Writing the file needs an app, a receiver and a directory; naming it and
 * escaping a string need none of those, and they are where the mistakes are.
 * A name that disagrees with the ingest script's puts two sweeps of the same
 * band in two places, and an unescaped quote in an antenna's name produces
 * JSON nobody can read back -- both silent, both from a person typing
 * something reasonable.
 */

static struct tm at(int year, int month, int day, int hour, int minute) {
    struct tm when;
    memset(&when, 0, sizeof(when));
    when.tm_year = year - 1900;
    when.tm_mon = month - 1;
    when.tm_mday = day;
    when.tm_hour = hour;
    when.tm_min = minute;
    return when;
}

static void test_the_name_matches_the_script(void) {
    struct tm when = at(2026, 9, 2, 18, 57);
    char name[64];

    check_true("a whole-tuner sweep",
               survey_store_filename(24e6, 1766e6, &when, name, sizeof(name)) > 0);
    check_str("named as the ingest script names it", name,
              "2026-09-02-185700-24M-1766M.json");

    check_true("a band", survey_store_filename(791e6, 821e6, &when, name,
                                               sizeof(name)) > 0);
    check_str("same shape", name, "2026-09-02-185700-791M-821M.json");

    /* Not every edge is a whole megahertz, and a name has to survive that
       rather than rounding two different sweeps onto one file. */
    check_true("a fractional edge",
               survey_store_filename(88.5e6, 108e6, &when, name,
                                     sizeof(name)) > 0);
    check_str("keeps its fraction", name, "2026-09-02-185700-88.5M-108M.json");

    check_int("a buffer too small is refused, not overrun",
              survey_store_filename(24e6, 1766e6, &when, name, 8), -1);
    check_int("and so is no clock at all",
              survey_store_filename(24e6, 1766e6, NULL, name, sizeof(name)),
              -1);
}

/* Two sweeps of the same band an hour apart are two files. This is the one
   the directory exists for: four full sweeps in a day once left one file. */
static void test_two_sweeps_in_a_day_are_two_files(void) {
    struct tm morning = at(2026, 9, 3, 0, 6);
    struct tm evening = at(2026, 9, 3, 5, 13);
    char first[64], second[64];

    survey_store_filename(24e6, 1766e6, &morning, first, sizeof(first));
    survey_store_filename(24e6, 1766e6, &evening, second, sizeof(second));
    check_true("the same band on the same day does not overwrite itself",
               strcmp(first, second) != 0);
    check_str("the earlier one", first, "2026-09-03-000600-24M-1766M.json");
    check_str("and the later", second, "2026-09-03-051300-24M-1766M.json");
    /* Still sorting into chronological order in a directory listing, which is
       the order anybody comparing sweeps wants them in. */
    check_true("and they sort in the order they were taken",
               strcmp(first, second) < 0);
}

static void test_the_date_leads(void) {
    struct tm early = at(2026, 1, 5, 7, 3);
    char name[64];
    survey_store_filename(24e6, 1766e6, &early, name, sizeof(name));
    /* Zero-padded, so a directory listing sorts into chronological order --
       which is the order anybody comparing sweeps wants them in. */
    check_str("single digits are padded", name, "2026-01-05-070300-24M-1766M.json");
}

static void test_escaping(void) {
    char out[128];

    check_true("plain text is untouched",
               survey_json_escape("discone, roof", out, sizeof(out)) > 0);
    check_str("exactly as given", out, "discone, roof");

    survey_json_escape("a \"quoted\" name", out, sizeof(out));
    check_str("quotes are escaped", out, "a \\\"quoted\\\" name");

    survey_json_escape("back\\slash", out, sizeof(out));
    check_str("and backslashes", out, "back\\\\slash");

    survey_json_escape("two\nlines", out, sizeof(out));
    check_str("and newlines", out, "two\\nlines");

    survey_json_escape("bell\x07here", out, sizeof(out));
    check_str("and anything else below a space", out, "bell\\u0007here");

    check_int("nothing in, nothing out",
              survey_json_escape(NULL, out, sizeof(out)), 0);
    check_str("and the buffer is still a string", out, "");

    /* An escape can be six characters, so a value that fits unescaped may not
       fit escaped: refused rather than half-written. */
    check_int("a value that will not fit is refused",
              survey_json_escape("\"\"\"\"\"\"", out, 5), -1);
}

static void test_flag_text(void) {
    char buffer[SURVEY_FLAG_TEXT_MAX];

    check_str("no flags", survey_flag_text(0, buffer, sizeof(buffer)), "-");
    check_str("one", survey_flag_text(SURVEY_SUSPECT_REFERENCE, buffer,
                                      sizeof(buffer)), "reference");
    check_str("two, comma separated and in a fixed order",
              survey_flag_text(SURVEY_SUSPECT_REFERENCE |
                               SURVEY_SUSPECT_STEP_CENTRE,
                               buffer, sizeof(buffer)),
              "reference,step-centre");
    /*
     * The two that come from where a candidate *reads* rather than from which
     * multiple it is near. They have names here because they had none at
     * first, which is how a live sweep came back with the flag set and no
     * sign of it in the report -- a feature that works and says nothing is
     * indistinguishable from one that does not work.
     */
    check_str("clock coherence has a name",
              survey_flag_text(SURVEY_SUSPECT_CLOCK_COHERENT, buffer,
                               sizeof(buffer)),
              "clocked-here");
    check_str("and so does unexplained",
              survey_flag_text(SURVEY_SUSPECT_UNEXPLAINED, buffer,
                               sizeof(buffer)),
              "unexplained");
    check_str("beside the comb, which it corroborates",
              survey_flag_text(SURVEY_SUSPECT_REFERENCE |
                                   SURVEY_SUSPECT_UNRESOLVED |
                                   SURVEY_SUSPECT_CLOCK_COHERENT,
                               buffer, sizeof(buffer)),
              "reference,unresolved,clocked-here");
    /*
     * Every flag at once fits the size the header names, and this is why the
     * header names one: four call sites each wrote `char flags[64]`, which was
     * ample for four flags and eight bytes short of six.
     */
    {
        unsigned all = SURVEY_SUSPECT_REFERENCE | SURVEY_SUSPECT_STEP_CENTRE |
                       SURVEY_SUSPECT_UNRESOLVED | SURVEY_SUSPECT_NO_CARRIER |
                       SURVEY_SUSPECT_CLOCK_COHERENT |
                       SURVEY_SUSPECT_UNEXPLAINED;

        check_str("all six, in a fixed order",
                  survey_flag_text(all, buffer, sizeof(buffer)),
                  "reference,step-centre,unresolved,no-carrier,clocked-here,"
                  "unexplained");
        check_true("which does not fit the 64 they used to be given",
                   strlen(buffer) >= 64);
        check_true("and does fit the size the header names",
                   strlen(buffer) < SURVEY_FLAG_TEXT_MAX);
    }

    /*
     * And a buffer too small truncates cleanly instead of running off the end.
     * It used to accumulate snprintf()'s *would-have-been* length, so the
     * first truncation made `size - used` wrap to an enormous size_t and the
     * next write was unbounded. Unreachable with four flags and a 64-byte
     * buffer; reachable the moment either changed.
     */
    {
        char small[12];
        const char *text = survey_flag_text(
            SURVEY_SUSPECT_REFERENCE | SURVEY_SUSPECT_STEP_CENTRE |
                SURVEY_SUSPECT_CLOCK_COHERENT,
            small, sizeof(small));

        check_true("a short buffer stays inside itself",
                   strlen(text) < sizeof(small));
        check_str("with what did fit, cut at the buffer", text,
                  "reference,s");
    }
}

/*
 * And the file itself, written and read back.
 *
 * The pure helpers above cannot catch the way this went wrong the first time:
 * the indent was folded into the key, so "antenna" was written as "  antenna".
 * Valid JSON, no warning, and every reader silently saw an unrecorded antenna.
 * Only looking at the keys catches that, so this looks at the keys.
 *
 * It needs a filesystem and nothing else: the record is built from plain
 * values and the file goes to a temporary directory, so this runs with
 * nobody watching (ADR-0012).
 */
static void test_the_file_it_writes(void) {
    static struct survey_record record;
    struct survey_record_setup setup;
    struct survey_plan plan;
    struct tm when;
    struct survey_candidate c[2];
    char path[256], text[8192], cwd[512];
    const char *tmp = getenv("TMPDIR");
    FILE *file;
    size_t got;

    if (!getcwd(cwd, sizeof(cwd)) || chdir(tmp && *tmp ? tmp : "/tmp") != 0) {
        printf("  (skipping the write check: no temporary directory)\n");
        return;
    }
    memset(&plan, 0, sizeof(plan));
    plan.lower_hz = 88e6;
    plan.upper_hz = 108e6;
    plan.step_count = 13;
    plan.bins = 8192;
    plan.bin_hz = 2441.4;
    /*
     * The receiving setup, which is what a sweep records now -- ADR-0018 and
     * ADR-0022 -- rather than the config file's spelling of it. The antenna
     * still carries a quote, because a name a person typed has to survive
     * being written into JSON.
     *
     * **And no `struct app`.** This check used to `calloc` a whole one to
     * write a single file, which was the clearest measurement that the
     * writer's interface asked its callers to know nearly everything. It
     * builds a record instead, and the writer takes only that.
     */
    memset(&setup, 0, sizeof(setup));
    snprintf(setup.receiver, sizeof(setup.receiver), "receiver-a");
    snprintf(setup.antenna, sizeof(setup.antenna), "a \"quoted\" whip");
    snprintf(setup.site, sizeof(setup.site), "home-desk");
    setup.gain_tenths = 297;
    memset(&when, 0, sizeof(when));
    when.tm_year = 126;
    when.tm_mon = 8;
    when.tm_mday = 10;

    memset(c, 0, sizeof(c));
    c[0].found_hz = 94492310;
    c[0].power_dbfs = -7.7f;
    c[0].prominence_db = 35.9f;
    c[0].allocation = "FM broadcast";
    c[1].found_hz = 100000000;
    c[1].power_dbfs = -40.0f;
    c[1].prominence_db = 12.0f;
    c[1].suspect = SURVEY_SUSPECT_REFERENCE;

    {
        /* One carrier holding both maxima, which is what the window would
           have worked out from them -- and a confirmation pass that asked
           about it and found it still there. */
        struct survey_carrier carrier;
        struct survey_confirm_target target;
        memset(&carrier, 0, sizeof(carrier));
        carrier.centre_hz = 94400000.0;
        carrier.power_centre_hz = 94410000.0;
        carrier.lower_hz = 94300000.0;
        carrier.upper_hz = 94500000.0;
        carrier.width_hz = 200000.0;
        carrier.peak_dbfs = -7.7f;
        carrier.prominence_db = 35.9f;
        carrier.peaks = 2;
        memset(&target, 0, sizeof(target));
        target.hz = 94400000.0;
        target.claim = SURVEY_CLAIM_NEW;
        target.verdict = SURVEY_VERDICT_CONFIRMED;
        target.prominence_db = 33.0f;
        /* The numbers a real pass measured on the 75.000 MHz clock harmonic,
           so the fixture exercises the branch rather than inventing one. */
        target.kind_measured = 1;
        target.carrier.found = 1;
        target.carrier.carrier_over_noise_db = 44.2;
        target.carrier.carrier_power_fraction = 0.923;
        target.envelope.found = 1;
        target.envelope.variation = 0.195;
        target.bursts.verdict = SIGNAL_BURST_LEVEL;
        check_int("the record forms",
                  survey_record_form(&record, &plan, 0.12, &setup, &when, c, 2,
                                     &carrier, 1, &target, 1), 0);
        check_int("it writes", survey_store_write(&record, path,
                                                  sizeof(path)), 0);
    }
    file = fopen(path, "rb");
    check_true("and the file is there", file != NULL);
    if (file) {
        got = fread(text, 1, sizeof(text) - 1, file);
        text[got] = '\0';
        fclose(file);
        remove(path);

        /* The keys, spelled exactly as the reporting tool looks them up. */
        check_true("the receiver names itself, so the sweep can be matched to a "
               "calibration and a baseline",
               strstr(text, "\"id\": \"receiver-a\"") != NULL);
    check_true("antenna is under receiver, spelled plainly",
                   strstr(text, "\"antenna\": \"a \\\"quoted\\\" whip\"") != NULL);
        check_true("the site has a label", strstr(text, "\"label\": \"home-desk\"") != NULL);
        check_true("the gain is a number, not a string",
                   strstr(text, "\"gain_db\": 29.7") != NULL);
        check_true("no key was written with its indent inside it",
                   strstr(text, "\"  ") == NULL);
        check_true("the range is an array", strstr(text, "\"range_hz\": [88000000, 108000000]") != NULL);
        check_true("totals count what went in",
                   strstr(text, "\"candidates\": 2, \"suspicious\": 1") != NULL);
        check_true("an unmeasured candidate says null, not zero",
                   strstr(text, "\"centre_hz\": null") != NULL);
        check_true("a flagged one carries its flag",
                   strstr(text, "\"flags\": [\"reference\"]") != NULL);
        check_true("one with no allocation says null",
                   strstr(text, "\"allocation\": null") != NULL);
        check_true("and one with an allocation names it",
                   strstr(text, "\"allocation\": \"FM broadcast\"") != NULL);
        /* The signals as well as the maxima, and each saying how many it
           accounts for -- a carrier of one peak and one of eleven are
           different claims. */
        check_true("the carriers are written too",
                   strstr(text, "\"carriers\": [") != NULL);
        check_true("with the width they were measured at",
                   strstr(text, "\"width_hz\": 200000") != NULL);
        check_true("and how many maxima each accounts for",
                   strstr(text, "\"maxima\": 2") != NULL);
        check_true("the identity and the power centre are both kept",
                   strstr(text, "\"centre_hz\": 94400000") != NULL &&
                   strstr(text, "\"power_centre_hz\": 94410000") != NULL);
        /*
         * And whether anybody asked again. A sweep's candidate list is a set
         * of claims from a tenth of a second each; without this a reader
         * cannot tell one that held up from one nobody checked.
         */
        check_true("the file says a pass ran and what it found",
                   strstr(text, "\"confirmation\": {\"asked\": 1, "
                                "\"confirmed\": 1, \"intermittent\": 0, "
                                "\"refuted\": 0, \"targets\": [") != NULL);
        check_true("the carrier it asked about carries the verdict",
                   strstr(text, "\"maxima\": 2, \"confirmed\": \"confirmed\"")
                       != NULL);
        /* The far candidate was never asked about, and says so rather than
           borrowing the verdict of the one that was. */
        check_true("a candidate nobody asked about is unconfirmed",
                   strstr(text, "\"confirmed\": \"unconfirmed\"") != NULL);
        /*
         * And what kind of thing the pass found, which is the field that
         * makes "bare in June, modulated in September" answerable at all.
         *
         * The whole object is asserted rather than a fragment of it, because
         * the way this shipped broken was a field emitted in the wrong place:
         * the kind landed after `"allocation": ` had already been written,
         * which is malformed JSON, and every check here passed because no
         * fixture carried one. A branch nothing exercises is a green tick
         * over untested code.
         */
        check_true("the file is well formed", json_balanced(text));
        check_true("the carrier carries what kind of thing it was",
                   strstr(text,
                          "\"kind\": {\"carrier\": \"a bare carrier\", "
                          "\"over_noise_db\": 44.2, "
                          "\"standing_share\": 0.923, "
                          "\"envelope\": 0.195, \"bursts\": \"level\", "
                          "\"occupancy\": 0.0000}, \"allocation\": ")
                       != NULL);
        /* And a carrier the pass never caught has no kind at all, rather
           than a zeroed one: a standing share of 0.000 reads as "heavily
           modulated" and a burst count of zero as "continuous". */
        /* Once on the carrier and once on the target that asked, and nowhere
           else: the one carrier the pass never caught has none. */
        check_int("the kind is written where it belongs and nowhere else",
                  count_occurrences(text, "\"kind\": {"), 2);
        /*
         * And the pass's own evidence, not only its four counts. Which
         * frequencies were asked about, what was claimed, how many looks each
         * was up in, and the width measured at the pass's resolution rather
         * than the sweep's.
         */
        check_true("the confirmation carries its targets",
                   strstr(text, "\"targets\": [") != NULL);
        check_true("each saying what was asked and what came back",
                   strstr(text, "\"claim\": \"new\", "
                                "\"verdict\": \"confirmed\"") != NULL);
        check_true("with the count behind the verdict",
                   strstr(text, "\"hits\": 0, \"looks\": 0") != NULL);
        /*
         * The extent and whether it was resolvable. This writer recorded
         * neither and the ingest script did, so `report` told a reader that a
         * file from here "predates the extent being recorded" -- blaming the
         * sweep for the writer's omission, about a sweep taken that morning.
         */
        check_true("a candidate says how wide it was in the sweep's own bins",
                   strstr(text, "\"extent_hz\":") != NULL);
        check_true("and whether that was a measurement or the floor",
                   strstr(text, "\"resolved\": ") != NULL);
    }

    /* The same record with a gain-table index rather than tenths of a dB -- the
       B210's gain is an index, and writing it as "gain_db" read index 40 as
       40 dB (the sidecars had the same bug). A zeroed carrier and target are
       enough here: only the gain field is under test. */
    struct survey_carrier gain_carrier;
    struct survey_confirm_target gain_target;
    memset(&gain_carrier, 0, sizeof(gain_carrier));
    memset(&gain_target, 0, sizeof(gain_target));
    setup.gain_unit = GAIN_UNIT_INDEX;
    setup.gain_tenths = 40;
    c[1].found_hz = 5240000000.0;        /* past what 32 bits hold */
    if (survey_record_form(&record, &plan, 0.12, &setup, &when, c, 2,
                           &gain_carrier, 1, &gain_target, 1) == 0 &&
        survey_store_write(&record, path, sizeof(path)) == 0) {
        file = fopen(path, "rb");
        if (file) {
            got = fread(text, 1, sizeof(text) - 1, file);
            text[got] = '\0';
            fclose(file);
            remove(path);
            check_true("an index gain is written as gain_index",
                       strstr(text, "\"gain_index\": 40") != NULL);
            check_true("a frequency past 4295 MHz is whole",
                       strstr(text, "5240000000") != NULL);
            check_true("and never mislabelled as decibels",
                       strstr(text, "\"gain_db\"") == NULL);
            check_true("the index-gain file is still well formed",
                       json_balanced(text));
        }
    }

    if (chdir(cwd) != 0)
        exit(2);
}

int main(void) {
    test_the_name_matches_the_script();
    test_two_sweeps_in_a_day_are_two_files();
    test_the_date_leads();
    test_escaping();
    test_flag_text();
    test_the_file_it_writes();

    return check_report("saving a sweep");
}
