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
static double clock_now;
static uint64_t position;
static int refuse, retunes, searches;
static uint32_t widest;

/* The cells on air, and how many searches each stays silent for. */
static struct { int gscn, pci, reads, operator, silent; } there[4];
static int there_count;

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

int retune_receiver_at_rate(struct app *a, uint32_t frequency, uint32_t rate,
                            double ppm) {
    (void)ppm;
    retunes++;
    if (refuse) {
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no such tune");
        return -1;
    }
    a->applied.frequency_hz = frequency;
    a->applied.sample_rate_hz = rate;
    if (rate > widest)
        widest = rate;
    return 0;
}

int retune_receiver(struct app *a, uint32_t frequency, double ppm) {
    return retune_receiver_at_rate(a, frequency, a->applied.sample_rate_hz,
                                   ppm);
}

uint64_t acquisition_stream_position(struct acquisition *acq) {
    (void)acq;
    return position;
}

int nr_cell_search(const float *i_samples, const float *q_samples,
                   size_t pair_count, const double *references, int count,
                   struct nr_cell *cells, int max_cells,
                   struct nr_cell *refused) {
    int i, k, found = 0;

    (void)i_samples; (void)q_samples; (void)refused;
    check_size("a look is four periods", pair_count, NR_SCAN_LOOK_PAIRS);
    searches++;
    for (k = 0; k < count; k++)
        for (i = 0; i < there_count && found < max_cells; i++) {
            if (nr_gscn_at(app.applied.frequency_hz + references[k]) !=
                there[i].gscn)
                continue;
            if (there[i].silent > 0 && there[i].silent--)
                continue;
            memset(&cells[found], 0, sizeof(cells[found]));
            cells[found].pci = there[i].pci;
            cells[found].pss = 0.1f * (float)(i + 1);
            cells[found++].reference_hz = references[k];
        }
    return found;
}

static int entry_of(const struct nr_cell *cell) {
    int i;

    for (i = 0; i < there_count; i++)
        if (there[i].pci == cell->pci)
            return i;
    return 0;
}

int nr_broadcast_read(const float *i_samples, const float *q_samples,
                      size_t pair_count, struct nr_cell *cell) {
    (void)i_samples; (void)q_samples; (void)pair_count;
    cell->reads = there[entry_of(cell)].reads;
    return cell->reads;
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
    return there[entry_of(cell)].operator;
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
    return nr_scan_begin(&app, nr_view_band());
}

static void test_a_scan_from_the_view(void) {
    const struct nr_scan_list *list = &app.nr.scan.list;

    begin();
    enter_nr(&app);
    check_int("the view takes the search's rate", app.applied.sample_rate_hz,
              NR_SAMPLE_RATE_HZ);
    check_int("in the band", nr_gscn_at(app.applied.frequency_hz),
              nr_scan_centre(nr_view_band(), 0));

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
    on_air(nr_scan_centre(nr_view_band(), 0), 5, 4, 0, 0);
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

/* Ended while asking whose, which is at the wider rate. */
static void to_the_wide_pass(void) {
    begin();
    enter_nr(&app);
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

static void test_stopping(void) {
    begin();
    enter_nr(&app);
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
    enter_nr(&app);
    check_int("it is left alone", retunes, 0);
    check_int("Scan is not offered", nr_scan_can_start(&app, nr_view_band()),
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
    check_int("Scan is offered", nr_scan_can_start(&app, nr_view_band()), 1);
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
    check_int("which Scan knows", nr_scan_can_start(&app, nr_view_band()), 0);
}

int main(void) {
    test_a_scan_from_the_view();
    test_what_does_not_come_back_is_dropped();
    test_a_look_waits_for_its_samples();
    test_a_scan_that_cannot_go_on();
    test_the_wider_rate_is_given_back();
    test_stopping();
    test_a_receiver_that_cannot();
    test_a_recording_is_heard_once();
    iq_ring_free(&app.acq.ring);
    return check_report("the 5G scan's steps, and where they leave the "
                        "receiver");
}
