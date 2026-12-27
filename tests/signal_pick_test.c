/*
 * A signal picked off a waterfall: which samples are held, and what they
 * still say after the ring has moved on.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "runtime/signal_pick.h"

#define RATE 256000u
#define TUNED 100000000u
#define TONE 20000.0

static struct iq_ring ring;
static struct signal_pick pick;
static char error[160];

static void configure(uint32_t hz) {
    iq_ring_configure(&ring, RATE, SAMPLE_FORMAT_U8, 127.5f, hz, 0,
                      GAIN_UNIT_TENTHS_DB, 0, 0, "test", "test");
}

/* `seconds` of a tone, or of the middle of the scale. */
static void push(double seconds, int tone) {
    size_t n = (size_t)(seconds * RATE), k;
    unsigned char *b = malloc(2 * n);

    for (k = 0; k < n; k++) {
        double p = 2.0 * M_PI * TONE * (double)k / RATE;

        b[2 * k] = (unsigned char)(127.5 + (tone ? 60.0 * cos(p) : 0.0)
                                   + rand() % 5 - 2);
        b[2 * k + 1] = (unsigned char)(127.5 + (tone ? 60.0 * sin(p) : 0.0)
                                       + rand() % 5 - 2);
    }
    iq_ring_push(&ring, b, 2 * n, 0.0);
    free(b);
}

static const char *text_of(const struct signal_view_model *m,
                           const char *label) {
    int i;

    for (i = 0; i < m->line_count; i++)
        if (strcmp(m->lines[i].label, label) == 0)
            return m->lines[i].text;
    return "no such line";
}

static void test_a_row_the_ring_has_lost_is_refused(void) {
    struct signal_view_model m;

    configure(TUNED);
    check_int("an empty ring has nothing",
              signal_pick_open(&pick, &ring, TUNED, 0.0, "scope", error,
                               sizeof(error)), -1);
    push(4.0, 1);
    check_int("nor has it a row older than it is",
              signal_pick_open(&pick, &ring, TUNED, 9.0, "scope", error,
                               sizeof(error)), -1);
    check_str("and it says how far back it goes", error,
              "that row is 9.0 s old and the samples kept go back 4.0 s");
    check_int("with no menu", pick.menu_open, 0);
    check_int("and nothing to save",
              signal_pick_save(&pick, 1.0, error, sizeof(error)), -1);
    check_int("or report on",
              signal_pick_report(&pick, error, sizeof(error)), -1);
    signal_view_model_build(&pick, 1.0, &m);
    check_int("nor to draw", m.picked, 0);
}

/* The menu is up while the receiver is retuned and goes on receiving. */
static void test_what_was_clicked_survives_a_retune(void) {
    struct signal_view_model m;

    configure(TUNED);
    push(4.0, 1);
    check_int("picked", signal_pick_open(&pick, &ring, TUNED + TONE, 2.0,
                                         "srd", error, sizeof(error)), 0);
    check_int("the menu opens", pick.menu_open, 1);
    configure(200000000u);
    push(4.0, 0);
    check_int("reported", signal_pick_report(&pick, error, sizeof(error)), 0);
    check_int("the menu gives way", pick.menu_open, 0);
    signal_view_model_build(&pick, 1.0, &m);
    check_int("to the report", m.reported, 1);
    check_str("at the frequency it was heard on", text_of(&m, "Frequency"),
              "100.020000 MHz  (+20.0 kHz)");
    check_str("when it was heard", text_of(&m, "Timestamp"),
              "2.00 s ago  (span 2.0 s)");
    check_str("and it is the tone, not what came after",
              text_of(&m, "Modulation"), "Bare carrier");
    check_int("with what the view adds", m.line_count, 8);
    signal_pick_close(&pick);
    signal_view_model_build(&pick, 1.0, &m);
    check_int("closed is gone", m.picked, 0);
}

/* A 16-bit receiver answers a retune with 50 ms of exact zeros. */
static void test_the_silence_after_a_retune_is_not_the_signal(void) {
    size_t quiet = RATE / 20, n = RATE, k;
    int16_t *b = calloc(2 * (quiet + n), sizeof(*b));
    struct signal_view_model m;

    iq_ring_configure(&ring, RATE, SAMPLE_FORMAT_S16, 2047.5f, TUNED, 0,
                      GAIN_UNIT_TENTHS_DB, 0, 0, "test", "test");
    for (k = 0; k < n; k++) {
        double p = 2.0 * M_PI * TONE * (double)k / RATE;

        b[2 * (quiet + k)] = (int16_t)(900.0 * cos(p) + rand() % 21 - 10);
        b[2 * (quiet + k) + 1] = (int16_t)(900.0 * sin(p) + rand() % 21 - 10);
    }
    iq_ring_push(&ring, (unsigned char *)b, 4 * (quiet + n), 0.0);
    free(b);
    signal_pick_open(&pick, &ring, TUNED + TONE, 0.9, "scope", error,
                     sizeof(error));
    signal_pick_report(&pick, error, sizeof(error));
    signal_view_model_build(&pick, 1.0, &m);
    check_str("the tone is found behind it", text_of(&m, "Modulation"),
              "Bare carrier");
    signal_pick_close(&pick);
}

static void test_a_save_says_where(void) {
    struct signal_view_model m;
    char here[256], dir[] = "/tmp/signal_pick_XXXXXX", path[64];
    struct stat st;

    if (!getcwd(here, sizeof(here)) || !mkdtemp(dir) || chdir(dir) < 0) {
        check_true("a place to write", 0);
        return;
    }
    configure(TUNED);
    push(4.0, 1);
    signal_pick_open(&pick, &ring, TUNED, 1.0, "scope", error, sizeof(error));
    signal_pick_report(&pick, error, sizeof(error));
    check_int("saved from the report",
              signal_pick_save(&pick, 10.0, error, sizeof(error)), 0);
    check_int("which stays up", pick.report_open, 1);
    check_int("a refused row", signal_pick_open(&pick, &ring, TUNED, 9.0,
                                                "scope", error,
                                                sizeof(error)), -1);
    check_int("leaves it up too", pick.report_open, 1);
    signal_view_model_build(&pick, 11.0, &m);
    check_int("the path is said",
              sscanf(m.notice, "saved %63s 2.0 s", path), 1);
    check_int("and is there", stat(path, &st), 0);
    check_int("two seconds of it", (int)st.st_size, (int)(2 * 2 * RATE));
    signal_view_model_build(&pick, 10.0 + SIGNAL_NOTICE_SECONDS, &m);
    check_str("said for a while", m.notice, "");
    unlink(path);
    memcpy(path + strlen(path) - 4, ".json", 6);
    check_int("and the sidecar beside it", unlink(path), 0);

    signal_pick_open(&pick, &ring, TUNED, 1.0, "scope", error, sizeof(error));
    rmdir("captures");
    fclose(fopen("captures", "w"));
    check_int("a failure is refused",
              signal_pick_save(&pick, 10.0, error, sizeof(error)), -1);
    check_true("in words", strstr(error, "cannot write captures/") != NULL);
    signal_pick_close(&pick);
    unlink("captures");
    if (chdir(here) < 0 || rmdir(dir) < 0)
        check_true("cleared up", 0);
}

int main(void) {
    iq_ring_init(&ring, 10.0);
    test_a_row_the_ring_has_lost_is_refused();
    test_what_was_clicked_survives_a_retune();
    test_the_silence_after_a_retune_is_not_the_signal();
    test_a_save_says_where();
    iq_ring_free(&ring);
    return check_report("a signal picked off a waterfall");
}
