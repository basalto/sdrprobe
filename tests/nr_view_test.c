#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

#include <math.h>
#include <string.h>

/*
 * The 5G scan's steps, and where they leave the receiver. The receiver, the
 * clock and the search are stood in for: cells are where `there` says, and
 * each says what it is told to.
 */

#define HOME 100000000u
#define HOME_RATE 2000000u
#define GSCN 7930                    /* 3620.64 MHz */

/* Megabytes: never a stack local. */
static struct app app;
static double clock_now, look_ended;
static uint64_t position;
static int refuse, retunes, searches;
static uint32_t inexact;            /* a rate it gives a little less than */
static uint32_t widest;

/* The cells on air, and how many searches each stays silent for. */
static struct { int gscn, pci, reads, operator, silent; } there[4];
static int there_count;
/* The cell not read while the SIB1 of the one over it is in the samples, and
   that one. */
static int under_pci, over_pci, over_out, removals;
/* A cell that, with `by_name`, is found only when it is asked for. */
static int passed_pci, by_name;
/* How long a search takes. And when in every 160 ms SIB1 is sent, or below 0
   for one that every look has. */
static double search_seconds, sent_at;

double monotonic_seconds(void) { return clock_now; }

void debug_log_write(const char *keyword, const char *fmt, ...) {
    (void)keyword;
    (void)fmt;
}

void ring_follow_tuning(struct app *a) {
    iq_ring_configure(&a->acq.ring, a->applied.sample_rate_hz,
                      a->device.format, a->device.full_scale,
                      a->applied.frequency_hz, 0, a->device.gain_unit, 0, 0.0,
                      "", "");
}

int retune_receiver_at_rate(struct app *a, hertz frequency, uint32_t rate,
                            double ppm) {
    (void)ppm;
    retunes++;
    if (refuse) {
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no such tune");
        return -1;
    }
    a->applied.frequency_hz = frequency;
    a->applied.sample_rate_hz = rate == inexact ? rate - 720000 : rate;
    if (rate > widest)
        widest = rate;
    return 0;
}

int retune_receiver(struct app *a, hertz frequency, double ppm) {
    return retune_receiver_at_rate(a, frequency, a->applied.sample_rate_hz,
                                   ppm);
}

uint64_t acquisition_stream_position(struct acquisition *acq) {
    (void)acq;
    return position;
}

static int entry_of(const struct nr_cell *cell) {
    int i;

    for (i = 0; i < there_count; i++)
        if (there[i].pci == cell->pci)
            return i;
    return 0;
}

static void hear_cell(struct nr_cell *cell, int pci, int spacing_khz,
                      double reference_hz) {
    memset(cell, 0, sizeof(*cell));
    cell->pci = pci;
    cell->spacing_khz = spacing_khz;
    cell->reference_hz = reference_hz;
    cell->pss = 0.1f * (float)(entry_of(cell) + 1);
    cell->reads = there[entry_of(cell)].reads;
    cell->mib.common_spacing_khz = spacing_khz;
}

int nr_cell_search_all(const float *i_samples, const float *q_samples,
                       size_t pair_count, int spacing_khz,
                       const double *references, int count,
                       const struct nr_known_cell *known, int known_count,
                       struct nr_cell *cells, int max_cells) {
    int i, k, n, found = 0;

    (void)i_samples; (void)q_samples;
    check_size("a look is four periods", pair_count,
               4 * nr_period_samples(spacing_khz));
    searches++;
    look_ended = clock_now;
    clock_now += search_seconds;
    over_out = 0;
    for (k = 0; k < count; k++)
        for (i = 0; i < there_count && found < max_cells; i++) {
            int asked = there[i].pci != passed_pci || !by_name;

            if (nr_gscn_at(app.applied.frequency_hz + references[k]) !=
                there[i].gscn)
                continue;
            for (n = 0; n < known_count; n++)
                asked |= known[n].pci == there[i].pci &&
                         fabs(known[n].reference_hz - references[k]) < 1.0;
            if (!asked)
                continue;
            if (there[i].silent > 0 && there[i].silent--)
                continue;
            hear_cell(&cells[found++], there[i].pci, spacing_khz,
                      references[k]);
        }
    return found;
}

int nr_cell_measure(const float *i_samples, const float *q_samples,
                    size_t pair_count, float full_scale,
                    const struct nr_cell *cell, struct nr_measure *out) {
    (void)i_samples; (void)q_samples; (void)pair_count; (void)full_scale;
    memset(out, 0, sizeof(*out));
    out->valid = 1;
    out->snr_db = (float)cell->pci;
    return 1;
}

int nr_control_find(const float *i_samples, const float *q_samples,
                    size_t pair_count, const struct nr_cell *cell,
                    struct nr_control_look *out, int max_looks) {
    (void)i_samples; (void)q_samples; (void)pair_count; (void)cell;
    (void)max_looks;
    memset(out, 0, sizeof(*out));
    out->read = 1;
    return 1;
}

static int asked_pci;

int nr_sib1_read(const float *i_samples, const float *q_samples,
                 size_t pair_count, double centre_hz,
                 const struct nr_cell *cell,
                 const struct nr_control_look *look,
                 struct nr_shared_sum *sum, struct nr_sib1_block *out) {
    (void)i_samples; (void)q_samples; (void)pair_count; (void)centre_hz;
    (void)look; (void)sum;
    memset(out, 0, sizeof(*out));
    asked_pci = cell->pci;
    if (cell->pci == under_pci && !over_out)
        return 0;
    if (sent_at >= 0.0 && fmod(look_ended - sent_at + 1.6, 0.16) >= 0.08)
        return 0;
    return there[entry_of(cell)].operator;
}

int nr_sib1_remove(float *i_samples, float *q_samples, size_t pair_count,
                   const struct nr_cell *cell,
                   const struct nr_control_look *look,
                   const struct nr_sib1_block *block) {
    (void)i_samples; (void)q_samples; (void)pair_count; (void)look;
    (void)block;
    removals++;
    if (cell->pci == over_pci)
        over_out = 1;
    return 0;
}

int nr_sib1_parse(const uint8_t *bits, int count, struct nr_sib1_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->plmn_count = 1;
    snprintf(out->plmn[0].mcc, sizeof(out->plmn[0].mcc), "268");
    snprintf(out->plmn[0].mnc, sizeof(out->plmn[0].mnc), "%02d", asked_pci % 7);
    return 1;
}

size_t lte_decimate(const float *i_in, const float *q_in, size_t pairs,
                    int factor, float *i_out, float *q_out, size_t max_out) {
    (void)i_in; (void)q_in; (void)i_out; (void)q_out; (void)max_out;
    return pairs / (size_t)factor;
}

/* `ms` of silence, received unbroken. */
static void hear(int ms) {
    static unsigned char silence[4 * 31000];
    size_t pairs = app.applied.sample_rate_hz / 1000;

    clock_now += ms / 1e3;
    position += pairs * (size_t)ms;
    while (ms--)
        iq_ring_push(&app.acq.ring, silence,
                     pairs * app.acq.bytes_per_pair, clock_now);
}

static void begin(void) {
    /* What the last view held: 26 MB, and there are 300 of them here. */
    leave_nr(&app);
    iq_ring_free(&app.acq.ring);
    memset(&app, 0, sizeof(app));
    app.device = device_profile_b210("", "");
    app.acq.bytes_per_pair = app.device.bytes_per_pair;
    app.receiver_mode = 1;
    app.applied.frequency_hz = HOME;
    app.applied.sample_rate_hz = HOME_RATE;
    iq_ring_init(&app.acq.ring, 0.2);
    ring_follow_tuning(&app);
    refuse = retunes = searches = there_count = 0;
    inexact = 0;
    under_pci = over_pci = removals = 0;
    passed_pci = by_name = 0;
    search_seconds = 0.0;
    sent_at = -1.0;
    widest = 0;
}

static void on_air(int gscn, int pci, int reads, int operator, int silent) {
    there[there_count].gscn = gscn;
    there[there_count].pci = pci;
    there[there_count].reads = reads;
    there[there_count].operator = operator;
    there[there_count++].silent = silent;
}

static void run_out(void) {
    int guard = 3000;

    while (nr_scan_running(&app) && guard--) {
        hear(20);
        update_nr(&app, 0);
    }
    check_true("the scan comes to an end", guard > 0);
}

static int start(void) {
    return nr_scan_begin(&app, nr_view_band(&app));
}

static void test_a_scan_from_the_view(void) {
    const struct nr_scan_list *list = &app.nr.scan.list;

    begin();
    enter_nr(&app, 0.0);
    check_int("the view takes the search's rate", app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_close("in the band", app.applied.frequency_hz,
                nr_scan_centre_hz(nr_view_band(&app), 0), 1.0);

    on_air(GSCN, 190, 4, 1, 0);
    on_air(GSCN + 74, 981, 4, 0, 0);
    on_air(GSCN + 74, 85, 0, 0, 0);
    on_air(GSCN, 7, 0, 0, 0);
    check_int("it starts", start(), 0);
    run_out();
    check_str("without a complaint", app.nr.scan.problem, "");
    check_int("every tuning is looked at", app.nr.scan.looks, 49);
    check_int("all four are listed", list->count, 4);
    check_str("the one that says so is 268-01's",
              nr_scan_find((struct nr_scan_list *)list, GSCN, 190)
                  ->sib1.plmn[0].mnc, "01");
    check_int("the other was asked eight times",
              nr_scan_find((struct nr_scan_list *)list, GSCN + 74, 981)
                  ->sib1_looks, NR_SCAN_SIB1_LOOKS);
    check_int("which took the wider rate", widest, NR_WIDE_RATE_HZ);
    check_int("it is left at the search's", app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_int("on the strongest cell", nr_gscn_at(app.applied.frequency_hz),
              GSCN);

    leave_nr(&app);
    check_int("and leaving gives the tuning back", app.applied.frequency_hz,
              HOME);
    check_int("with its rate", app.applied.sample_rate_hz, HOME_RATE);
    check_int("what was found is still there", list->count, 4);
}

static void test_what_does_not_come_back_is_dropped(void) {
    begin();
    on_air(GSCN, 190, 0, 0, 0);
    start();
    while (app.nr.scan.phase == NR_SCAN_SWEEP) {
        hear(20);
        nr_scan_step(&app, 0);
    }
    there_count = 0;
    run_out();
    check_int("nothing is left", app.nr.scan.list.count, 0);
    check_int("and it is counted", app.nr.scan.list.dropped, 1);
}

/* A look takes its samples between two calls, and never waits inside one. */
static void test_a_look_waits_for_its_samples(void) {
    begin();
    start();
    check_int("the first step tunes", nr_scan_step(&app, 0), 1);
    check_int("then there is nothing to do", nr_scan_step(&app, 0), 0);
    hear(60);
    check_int("nor with 60 ms", nr_scan_step(&app, 0), 0);
    position += ACQUISITION_BREAK_PAIRS;
    check_int("nor when they break", nr_scan_step(&app, 0), 0);
    hear(60);
    check_int("which starts them over", nr_scan_step(&app, 0), 0);
    check_int("nothing was searched", searches, 0);
    hear(30);
    check_int("80 ms unbroken is a look", nr_scan_step(&app, 0), 1);
    check_int("searched once", searches, 1);
}

static void test_a_scan_that_cannot_go_on(void) {
    begin();
    enter_nr(&app, 0.0);
    on_air(nr_gscn_at(nr_scan_centre_hz(nr_view_band(&app), 0)), 5, 4, 0, 0);
    start();
    nr_scan_step(&app, 0);
    hear(100);
    nr_scan_step(&app, 0);
    nr_scan_step(&app, 0);
    app.applied.frequency_hz = HOME;
    nr_scan_step(&app, 0);
    check_int("moved by somebody else, it ends", nr_scan_running(&app), 0);
    check_true("and says so", strstr(app.nr.scan.problem, "moved") != NULL);
    check_int("keeping what it had", app.nr.scan.list.count, 1);

    /* Between one look and the next. */
    begin();
    enter_nr(&app, 0.0);
    app.applied.frequency_hz = HOME;
    start();
    nr_scan_step(&app, 0);
    check_int("where it was before the scan is no matter",
              nr_scan_running(&app), 1);
    hear(100);
    nr_scan_step(&app, 0);
    check_int("one look", app.nr.scan.looks, 1);
    app.applied.frequency_hz = HOME;
    nr_scan_step(&app, 0);
    check_int("moved after it, the scan ends", nr_scan_running(&app), 0);
    check_int("and does not take it back", (int)app.applied.frequency_hz,
              HOME);

    /* Stopped before the next step could see it. */
    begin();
    enter_nr(&app, 0.0);
    start();
    nr_scan_step(&app, 0);
    app.applied.frequency_hz = HOME;
    app.applied.sample_rate_hz = NR_WIDE_RATE_HZ;
    nr_view_stop(&app);
    check_int("a stop leaves it where somebody put it",
              (int)app.applied.frequency_hz, HOME);
    check_int("without the wider rate", (int)app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_int("which is known", app.nr.elsewhere, 1);

    begin();
    start();
    nr_scan_step(&app, 0);
    clock_now += 4.0;
    nr_scan_step(&app, 0);
    check_int("no samples ends it", nr_scan_running(&app), 0);
    check_true("and says so", strstr(app.nr.scan.problem, "USB 3") != NULL);

    begin();
    refuse = 1;
    start();
    nr_scan_step(&app, 0);
    check_int("a refused tuning ends it", nr_scan_running(&app), 0);
    check_true("quoting why",
               strstr(app.nr.scan.problem, "no such tune") != NULL);
}

/* One that cannot do the wider rate exactly loses whose the cells are. */
static void test_an_inexact_wide_rate(void) {
    begin();
    enter_nr(&app, 0.0);
    on_air(GSCN, 190, 4, 1, 0);
    inexact = NR_WIDE_RATE_HZ;
    start();
    run_out();
    check_true("it says why",
               strstr(app.nr.scan.problem, "samples at 30000000") != NULL);
    check_int("the cell is listed", app.nr.scan.list.count, 1);
    check_int("and followed", app.nr.watch.pci, 190);
    check_int("at the search's rate", (int)app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_int("not elsewhere", app.nr.elsewhere, 0);
}

static void look_for(int ms) {
    for (; ms > 0; ms -= 20) {
        hear(20);
        update_nr(&app, 0);
    }
}

static void test_a_cell_is_followed(void) {
    const struct nr_watch *watch = &app.nr.watch;
    struct nr_scan_list *list = &app.nr.scan.list;
    int k, other = -1, looks;

    begin();
    enter_nr(&app, 0.0);
    update_nr(&app, 0);
    check_int("no cell, no look", searches, 0);
    on_air(GSCN, 190, 4, 1, 0);
    on_air(GSCN + 74, 981, 4, 1, 0);
    start();
    check_int("none before one is found", nr_show_cell(&app, 0), -1);
    run_out();
    check_int("then the strongest", watch->pci, 981);
    check_int("which is where it is tuned",
              nr_gscn_at(app.applied.frequency_hz), GSCN + 74);
    searches = 0;
    look_for(2000);
    check_true("looked at about twice a second",
               searches >= 3 && searches <= 5);
    check_int("each counted", watch->looks, searches);
    check_int("and heard", watch->heard, searches);
    check_close("and measured", watch->now[NR_STAT_SNR_DB], 981.0, 0.1);
    check_true("its broadcasts add up",
               nr_scan_find(list, GSCN + 74, 981)->cell.reads > 4);

    for (k = 0; k < list->count; k++)
        if (list->found[k].cell.pci == 190)
            other = k;
    check_int("another is picked", nr_show_cell(&app, other), 0);
    check_int("the receiver goes there",
              nr_gscn_at(app.applied.frequency_hz), GSCN);
    check_int("and starts over", watch->looks, 0);
    look_for(300);
    check_int("one look", watch->looks, 1);
    check_int("not past the list", nr_show_cell(&app, list->count), -1);

    refuse = 1;
    check_int("one the receiver will not go to", nr_show_cell(&app, !other),
              -1);
    check_int("leaves the last", watch->pci, 190);
    check_int("and its run", watch->looks, 1);
    refuse = 0;
    app.nr.scan.problem[0] = '\0';

    app.applied.ppm = 3.64;
    update_nr(&app, 0);
    check_int("a new correction starts it over", watch->looks, 0);
    check_int("on the same cell", watch->pci, 190);
    look_for(600);
    check_int("and it is looked at", watch->looks, 1);

    /* A drift re-check borrows the receiver, or a reader tunes. */
    app.applied.frequency_hz = HOME;
    look_for(1000);
    check_int("nothing is looked at elsewhere", watch->looks, 1);
    check_int("which is known", app.nr.elsewhere, 1);
    app.applied.frequency_hz = (uint32_t)lround(nr_gscn_hz(GSCN));
    update_nr(&app, 0);
    check_int("back, it waits for samples from there", watch->looks, 1);
    look_for(200);
    check_int("and goes on", watch->looks, 2);
    check_int("no longer elsewhere", app.nr.elsewhere, 0);

    there[0].silent = 1;
    look_for(600);
    check_int("missed once", watch->looks - watch->heard, 1);
    check_int("and it says so", watch->here, 0);

    clock_now += 5.0;
    position += ACQUISITION_BREAK_PAIRS;
    update_nr(&app, 0);
    check_int("no samples", app.nr.starved, 1);
    look_for(200);
    check_int("until they come", app.nr.starved, 0);

    leave_nr(&app);
    looks = watch->looks;
    look_for(1000);
    check_int("not while another view is up", watch->looks, looks);
    enter_nr(&app, 0.0);
    check_int("coming back, the same cell", nr_gscn_at(
                  app.applied.frequency_hz), GSCN);
    look_for(200);
    check_int("is looked at again", watch->looks, looks + 1);
    start();
    check_int("a new scan forgets it", watch->gscn, 0);
    leave_nr(&app);
}

/* A row picked while the scan runs is where the receiver goes after it. */
static void test_a_cell_picked_during_a_scan(void) {
    int k;

    begin();
    on_air(GSCN, 190, 4, 1, 0);
    on_air(GSCN + 74, 981, 4, 1, 0);
    start();
    for (k = 0; k < 4000 && !app.nr.scan.list.count; k++) {
        hear(20);
        update_nr(&app, 0);
    }
    check_int("the first is found", app.nr.scan.list.found[0].cell.pci, 190);
    check_int("and picked", nr_show_cell(&app, 0), 0);
    check_int("the scan goes on", nr_scan_running(&app), 1);
    run_out();
    check_int("then it is that one", app.nr.watch.pci, 190);
    check_int("which is where it is tuned",
              nr_gscn_at(app.applied.frequency_hz), GSCN);

    start();
    for (k = 0; k < 4000 && !app.nr.scan.list.count; k++) {
        hear(20);
        update_nr(&app, 0);
    }
    nr_show_cell(&app, 0);
    app.nr.watch.pci = 7;
    run_out();
    check_int("one not heard again gives way", app.nr.watch.pci, 981);
    leave_nr(&app);
}

/* At 15 kHz everything takes half the rate, but for SIB1. */
static void test_another_band(void) {
    int bands[NR_BANDS_MAX];

    begin();
    check_int("a B210 reaches all six", nr_view_bands(&app, bands), 6);
    app.nr.band = 28;
    enter_nr(&app, 0.0);
    check_int("half the rate", app.applied.sample_rate_hz, 7680000);
    on_air(1902, 930, 4, 1, 0);
    check_int("it starts", start(), 0);
    run_out();
    check_str("without a complaint", app.nr.scan.problem, "");
    check_int("nine tunings", app.nr.scan.looks, 9);
    check_int("found", app.nr.scan.list.count, 1);
    check_int("and whose it is",
              app.nr.scan.list.found[0].sib1.plmn_count, 1);
    check_int("which took the wider rate", widest, NR_WIDE_RATE_HZ);
    check_int("and gave it back", app.applied.sample_rate_hz, 7680000);
    look_for(200);
    check_int("and followed", app.nr.watch.heard, 1);
    app.nr.band = 78;
    leave_nr(&app);
    enter_nr(&app, 0.0);
    check_int("the followed one is kept when the band is changed",
              nr_gscn_at(app.applied.frequency_hz), 1902);
    check_int("at its own rate", app.applied.sample_rate_hz, 7680000);
    leave_nr(&app);

    app.device = device_profile_rtlsdr("", DEVICE_TUNER_R820T, NULL, 0);
    check_int("an RTL-SDR reaches none", nr_view_bands(&app, bands), 0);
}

/* One frequency, which an LTE cell named: a few looks there and nowhere else. */
static void test_one_frequency_alone(void) {
    const struct nr_band *band = nr_band_for_number(78);

    begin();
    enter_nr(&app, 0.0);
    on_air(7930, 402, 4, 1, 0);
    on_air(7800, 9, 4, 1, 0);
    check_int("it starts", nr_scan_begin_at(&app, band, 7930), 0);
    check_int("as that", app.nr.scan.only_gscn, 7930);
    run_out();
    check_int("only what is there", app.nr.scan.list.count, 1);
    check_int("is found", app.nr.scan.list.found[0].cell.pci, 402);
    check_int("and whose it is", app.nr.scan.list.found[0].sib1.plmn_count, 1);

    there_count = 0;
    nr_scan_begin_at(&app, band, 7930);
    run_out();
    check_int("nothing there", app.nr.scan.list.count, 0);
    check_int("takes these many looks", app.nr.scan.looks,
              NR_SCAN_ONLY_LOOKS);
    check_int("a whole scan comes after as ever", start(), 0);
    check_int("of everything", app.nr.scan.only_gscn, 0);
    leave_nr(&app);
}

/* Ended while asking whose, which is at the wider rate. */
static void to_the_wide_pass(void) {
    begin();
    enter_nr(&app, 0.0);
    on_air(GSCN, 190, 4, 0, 0);
    start();
    while (app.applied.sample_rate_hz != NR_WIDE_RATE_HZ) {
        hear(20);
        update_nr(&app, 0);
    }
}

static void test_the_wider_rate_is_given_back(void) {
    to_the_wide_pass();
    app.applied.frequency_hz = 3700000000u;
    update_nr(&app, 0);
    check_int("moved, it ends", nr_scan_running(&app), 0);
    check_int("at the search's rate", app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_size("where it was moved to", app.applied.frequency_hz, 3700000000u);
    check_true("and says so", strstr(app.nr.scan.problem, "moved") != NULL);

    to_the_wide_pass();
    clock_now += 4.0;
    update_nr(&app, 0);
    check_int("without samples too", app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_int("on the strongest cell", nr_gscn_at(app.applied.frequency_hz),
              GSCN);
    check_true("which hides nothing",
               strstr(app.nr.scan.problem, "USB 3") != NULL);

    to_the_wide_pass();
    refuse = 1;
    clock_now += 4.0;
    update_nr(&app, 0);
    check_true("nor does a refusal then",
               strstr(app.nr.scan.problem, "USB 3") != NULL);
    refuse = 0;
    leave_nr(&app);
    check_int("and leaving gives all of it back", app.applied.sample_rate_hz,
              HOME_RATE);
}

/* Two cells of one frequency send SIB1 in one slot, and one's is under the
   other's, whichever the search puts first. */
static void test_a_cell_under_another(void) {
    struct nr_scan_list *list = &app.nr.scan.list;
    int n;

    for (n = 0; n < 4; n++) {
        int late = n % 2, last = n / 2;

        begin();
        enter_nr(&app, 0.0);
        on_air(GSCN, 190, 4, 1, 0);
        on_air(GSCN, 191, 4, 1, 0);
        over_pci = last ? 191 : 190;
        under_pci = last ? 190 : 191;
        start();
        while (app.applied.sample_rate_hz != NR_WIDE_RATE_HZ) {
            hear(20);
            update_nr(&app, 0);
        }
        /* Not in the look that reads the one over it, which is then read again
           only to be taken out. */
        there[!last].silent = late;
        run_out();
        check_int("the one over", nr_scan_find(list, GSCN, over_pci)
                                      ->sib1.plmn_count, 1);
        check_int("the one under", nr_scan_find(list, GSCN, under_pci)
                                       ->sib1.plmn_count, 1);
        check_int("in the first look with both",
                  nr_scan_find(list, GSCN, under_pci)->sib1_looks, 1 + late);
        check_int("one taken out, of that look alone", removals, 1);
        leave_nr(&app);
    }

    begin();
    enter_nr(&app, 0.0);
    on_air(GSCN, 190, 4, 1, 0);
    on_air(GSCN + 3, 191, 4, 0, 0);
    start();
    run_out();
    check_int("nothing for one on another frequency", removals, 0);
    leave_nr(&app);
}

/* What is on the list is asked for by name, at the frequency it was found at.
   Finding one beside another is the search's own: check-nr-dsp. */
static void test_a_cell_asked_for_by_name(void) {
    struct nr_scan_list *list = &app.nr.scan.list;
    const struct nr_found_cell *passed;
    int k;

    begin();
    enter_nr(&app, 0.0);
    on_air(GSCN, 190, 4, 1, 0);
    on_air(GSCN, 191, 4, 1, 0);
    passed_pci = 191;
    start();
    while (app.applied.sample_rate_hz != NR_WIDE_RATE_HZ) {
        hear(20);
        update_nr(&app, 0);
    }
    check_int("both are listed", list->count, 2);
    by_name = 1;
    run_out();
    passed = nr_scan_find(list, GSCN, 191);
    check_int("and whose it is", passed ? passed->sib1.plmn_count : -1, 1);
    for (k = 0; k < list->count; k++)
        if (list->found[k].cell.pci == 191)
            break;
    check_int("picked", nr_show_cell(&app, k), 0);
    look_for(600);
    check_true("it is heard", app.nr.watch.heard > 0);
    check_int("every time", app.nr.watch.heard, app.nr.watch.looks);

    begin();
    enter_nr(&app, 0.0);
    on_air(GSCN, 190, 4, 1, 0);
    on_air(GSCN, 191, 4, 1, 0);
    passed_pci = 191;
    by_name = 1;
    start();
    run_out();
    check_int("not by a name nobody knows", list->count, 1);
    leave_nr(&app);
}

/* One look in two has no SIB1 of a cell that sends it every 160 ms, and with
   two such cycles from a look to the next it would be the same one for ever.
   One frequency alone: a sweep before it costs most of a second and changes
   only when the first look is. */
static void test_looks_that_keep_step(void) {
    struct nr_scan_list *list = &app.nr.scan.list;
    int ms, takes;

    for (takes = 0; takes < 320; takes += 10)
        for (ms = 0; ms < 160; ms += 20) {
            const struct nr_found_cell *found;

            begin();
            search_seconds = takes / 1e3;
            sent_at = ms / 1e3;
            on_air(GSCN, 190, 4, 1, 0);
            nr_scan_begin_at(&app, nr_view_band(&app), GSCN);
            run_out();
            found = nr_scan_find(list, GSCN, 190);
            check_msg(found && found->sib1.plmn_count &&
                          found->sib1_looks <= 4,
                      "sent at %d ms, a search of %d: read %d in %d looks\n",
                      ms, takes, found ? found->sib1.plmn_count : -1,
                      found ? found->sib1_looks : -1);
        }

    /* And with looks at another frequency between them. */
    for (takes = 0; takes < 320; takes += 80) {
        const struct nr_found_cell *found;

        begin();
        search_seconds = takes / 1e3;
        sent_at = 0.04;
        on_air(GSCN, 190, 4, 1, 0);
        on_air(GSCN + 74, 981, 4, 1, 0);
        start();
        run_out();
        found = nr_scan_find(list, GSCN, 190);
        check_msg(found && found->sib1.plmn_count && found->sib1_looks <= 4,
                  "two frequencies, a search of %d: read %d in %d looks\n",
                  takes, found ? found->sib1.plmn_count : -1,
                  found ? found->sib1_looks : -1);
    }
}

static void test_stopping(void) {
    begin();
    enter_nr(&app, 0.0);
    on_air(GSCN, 190, 0, 0, 0);
    start();
    while (!app.nr.scan.list.count) {
        hear(20);
        nr_scan_step(&app, 0);
    }
    nr_view_stop(&app);
    check_int("it stops", nr_scan_running(&app), 0);
    check_int("what was not settled stays", app.nr.scan.list.count, 1);
    check_int("and is where the receiver is left",
              nr_gscn_at(app.applied.frequency_hz), GSCN);
    retunes = 0;
    nr_view_stop(&app);
    check_int("stopping no scan moves nothing", retunes, 0);
    check_int("and it can start again", start(), 0);
    check_int("with nothing on the list", app.nr.scan.list.count, 0);
    leave_nr(&app);
    check_int("leaving stops it", nr_scan_running(&app), 0);
    check_int("and gives the tuning back", app.applied.frequency_hz, HOME);
}

static void test_a_receiver_that_cannot(void) {
    begin();
    app.device = device_profile_rtlsdr("", DEVICE_TUNER_R820T, NULL, 0);
    enter_nr(&app, 0.0);
    check_int("it is left alone", retunes, 0);
    check_int("Scan is not offered",
              nr_scan_can_start(&app, nr_view_band(&app)),
              0);
    check_int("nor taken", start(), -1);
    check_true("and says why",
               strstr(app.nr.scan.problem, "cannot scan") != NULL);
    leave_nr(&app);
}

/* A recording being served goes round, and is gone through once. */
static void test_a_recording_is_heard_once(void) {
    begin();
    app.receiver_mode = 0;
    app.options.file_path = "no-such-capture.bin";
    app.acq.capture_loop = 1;
    app.applied.frequency_hz = 3619000000u;
    app.applied.sample_rate_hz = NR_SAMPLE_RATE_HZ;
    app.acq.capture_bytes = (uint64_t)(0.2 * NR_SAMPLE_RATE_HZ) *
                            app.acq.bytes_per_pair;
    ring_follow_tuning(&app);
    on_air(GSCN, 190, 0, 0, 0);
    check_int("Scan is offered",
              nr_scan_can_start(&app, nr_view_band(&app)), 1);
    check_int("and taken", start(), 0);
    run_out();
    check_int("one look to find it and one to ask again", searches, 2);
    check_int("then the recording is over",
              nr_scan_standing(&app.nr.scan.list.found[0]), NR_CELL_UNASKED);
    check_int("nothing was tuned", retunes, 0);

    /* 90 ms were kept before the scan, and may have the recording's end and
       start in them. */
    hear(90);
    searches = 0;
    start();
    nr_scan_step(&app, 0);
    nr_scan_step(&app, 0);
    check_int("what was kept before the scan is not a look", searches, 0);
    nr_scan_stop(&app);

    /* 80 ms may come while a search runs, and are heard again once the
       recording has gone round. */
    start();
    nr_scan_step(&app, 0);
    hear(90);
    nr_scan_step(&app, 0);
    hear(130);
    run_out();
    check_int("nor is what is heard a second time", searches, 1);

    app.applied.sample_rate_hz = HOME_RATE;
    check_int("not at another rate", start(), -1);
    app.applied.sample_rate_hz = NR_SAMPLE_RATE_HZ;
    app.applied.frequency_hz = HOME;
    check_int("nor from another band", start(), -1);
    check_int("which Scan knows",
              nr_scan_can_start(&app, nr_view_band(&app)), 0);
}

int main(void) {
    test_a_scan_from_the_view();
    test_what_does_not_come_back_is_dropped();
    test_a_look_waits_for_its_samples();
    test_a_scan_that_cannot_go_on();
    test_an_inexact_wide_rate();
    test_the_wider_rate_is_given_back();
    test_a_cell_under_another();
    test_a_cell_asked_for_by_name();
    test_looks_that_keep_step();
    test_stopping();
    test_a_cell_is_followed();
    test_a_cell_picked_during_a_scan();
    test_another_band();
    test_one_frequency_alone();
    test_a_receiver_that_cannot();
    test_a_recording_is_heard_once();
    leave_nr(&app);
    iq_ring_free(&app.acq.ring);
    return check_report("the 5G scan's steps, and where they leave the "
                        "receiver");
}
