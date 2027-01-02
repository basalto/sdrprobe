#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

#include <errno.h>
#include <string.h>

/*
 * The decode views' controls as a browser asks for them: which act, which
 * refuse, and that a refusal says why. The receiver is stood in for and writes
 * down where it was sent.
 */

/* Nine megabytes: never a stack local. */
static struct app app;
static uint32_t tuned;
static int refuse;
static int scan_stopped;
static char error[160];

int retune_receiver(struct app *a, hertz frequency, double ppm) {
    (void)ppm;
    if (refuse) {
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no such tune");
        return -1;
    }
    tuned = frequency;
    a->applied.frequency_hz = frequency;
    return 0;
}

int fm_tune(struct app *a, double hz) {
    return retune_receiver(a, (uint32_t)hz, 0);
}

void fm_scan_stop(struct app *a) {
    scan_stopped = fm_scan_session_running(&a->fm.scan);
    a->fm.scan.phase = FM_SCAN_IDLE;
}

int fm_scan_begin(struct app *a) {
    if (refuse) {
        snprintf(a->fm.scan.status, sizeof(a->fm.scan.status), "no FM here");
        return -1;
    }
    a->fm.scan.phase = FM_SCAN_SWEEP;
    return 0;
}

int srd_tune(struct app *a, hertz hz) {
    return retune_receiver(a, hz, 0);
}

int srd_tune_arrow(struct app *a, int direction) {
    return retune_receiver(a, srd_tune_step(a->applied.frequency_hz,
                                            a->applied.sample_rate_hz,
                                            direction), 0);
}

int start_scan(struct app *a) {
    a->bandscan.walk.running = 1;
    return 0;
}

int gsm_scan_begin(struct app *a) {
    return start_scan(a);
}

void gsm_scan_stop(struct app *a) {
    a->bandscan.walk.running = 0;
    scan_stopped = 1;
}

void gsm_back_to_scan(struct app *a) {
    a->gsm.selected_arfcn = 0;
}

void gsm_tune_selected(struct app *a, int arfcn) {
    a->gsm.selected_arfcn = arfcn;
}

void lte_choose_band(struct app *a, int index) {
    a->lte.band_index = index;
}

void scan_stop(struct app *a) {
    a->lte.scan.phase = LTE_SCAN_IDLE;
}

int scan_start(struct app *a, enum lte_scan_purpose purpose, double now) {
    (void)now;
    if (refuse) {
        snprintf(a->lte.scan.problem, sizeof(a->lte.scan.problem),
                 "no LTE here");
        return -1;
    }
    a->lte.scan.purpose = purpose;
    a->lte.scan.phase = LTE_SCAN_SWEEP;
    return 0;
}

static int busy;

int receiver_busy(const struct app *a) {
    (void)a;
    return busy;
}

void scan_select(struct app *a, int row) {
    a->lte.scan.selected = row;
}

void lte_show_cell(struct app *a, int pci) {
    a->lte.session.picked_pci = pci;
}

int nr_view_bands(const struct app *a, int out[NR_BANDS_MAX]) {
    (void)a;
    out[0] = 28;
    out[1] = 78;
    return 2;
}

int nr_scan_running(const struct app *a) {
    return a->nr.scan.phase != NR_SCAN_IDLE;
}

int nr_show_cell(struct app *a, int entry) {
    if (refuse)
        return -1;
    a->nr.watch.pci = a->nr.scan.list.found[entry].cell.pci;
    return 0;
}

const struct nr_band *nr_view_band(const struct app *a) {
    (void)a;
    return nr_band_for_number(78);
}

int nr_scan_begin(struct app *a, const struct nr_band *band) {
    if (refuse) {
        snprintf(a->nr.scan.problem, sizeof(a->nr.scan.problem), "no 5G here");
        return -1;
    }
    a->nr.scan.band = band;
    a->nr.scan.phase = NR_SCAN_SWEEP;
    return 0;
}

static int only_at;

int nr_scan_begin_at(struct app *a, const struct nr_band *band, int gscn) {
    only_at = gscn;
    return nr_scan_begin(a, band);
}

void nr_scan_stop(struct app *a) { a->nr.scan.phase = NR_SCAN_IDLE; }

void show_decode(struct app *a, int kind, double now) {
    (void)now;
    a->decode = (enum decode_kind)kind;
    a->tab = TAB_DECODE;
}

void nr_view_stop(struct app *a) {
    a->nr.scan.phase = NR_SCAN_IDLE;
}

int wifi_scan_running(const struct app *a) {
    return a->wifi.scan.phase != WIFI_SCAN_IDLE;
}

int wifi_view_channels(const struct app *a, int *out) {
    (void)a;
    out[0] = 1;
    out[1] = 6;
    return 2;
}

int wifi_scan_begin(struct app *a) {
    if (refuse) {
        snprintf(a->wifi.problem, sizeof(a->wifi.problem), "no WiFi here");
        return -1;
    }
    a->wifi.scan.phase = WIFI_SCAN_TUNING;
    return 0;
}

int wifi_listen_to(struct app *a, int channel) {
    if (refuse) {
        snprintf(a->wifi.problem, sizeof(a->wifi.problem), "no WiFi here");
        return -1;
    }
    a->wifi.channel = channel;
    return 0;
}

int wifi_listen_to_band(struct app *a, enum wifi_band band) {
    return wifi_listen_to(a, band == WIFI_BAND_5 ? 36 : 6);
}

void wifi_view_stop(struct app *a) { a->wifi.scan.phase = WIFI_SCAN_IDLE; }

int wifi_save_log(struct app *a, char *error, size_t cap) {
    (void)a;
    snprintf(error, cap, "no frame yet");
    return refuse ? -1 : 0;
}

static int rate_given_back;

/* What is being read has the receiver until then. */
int lte_sib1_give_back(struct app *a) {
    (void)a;
    rate_given_back++;
    busy = 0;
    return 0;
}

static int recording, record_fails, record_arfcn;
static double record_seconds;
static char record_name[32];

int acquisition_recording_status(struct acquisition *acq, uint64_t *bytes,
                                 char *path, size_t size) {
    (void)acq;
    (void)bytes;
    if (path)
        snprintf(path, size, "captures/x.bin");
    return recording;
}

int start_capture_record(struct app *a, const char *basename,
                         const char *technology, int arfcn,
                         double carrier_offset_hz, double seconds) {
    (void)a;
    (void)technology;
    (void)carrier_offset_hz;
    if (record_fails) {
        errno = ENOSPC;
        return -1;
    }
    snprintf(record_name, sizeof(record_name), "%s", basename);
    record_arfcn = arfcn;
    record_seconds = seconds;
    return 0;
}

int start_record(struct app *a) {
    return start_capture_record(a, "gsm", "gsm", a->gsm.selected_arfcn, 0.0,
                                2.0);
}

int signal_pick_open(struct signal_pick *pick, struct iq_ring *ring,
                     double hz, double age, const char *technology, char *e,
                     size_t cap) {
    (void)ring; (void)hz; (void)age; (void)e; (void)cap;
    snprintf(pick->technology, sizeof(pick->technology), "%s", technology);
    return 0;
}

static void begin(enum decode_kind kind) {
    memset(&app, 0, sizeof(app));
    app.tab = TAB_DECODE;
    app.decode = kind;
    app.receiver_mode = 1;
    app.applied.frequency_hz = 434000000;
    app.applied.sample_rate_hz = 2000000;
    app.device.tune_lower_hz = 24000000.0;
    app.device.tune_upper_hz = 1766000000.0;
    tuned = 0;
    refuse = 0;
    scan_stopped = 0;
    error[0] = '\0';
}

static void test_fm_takes_a_frequency_in_its_band(void) {
    begin(DECODE_FM);
    check_int("89.5 MHz", decode_fm_tune(&app, 89500000, error,
                                         sizeof(error)), 0);
    check_true("is where it goes", tuned == 89500000);
    tuned = 0;
    check_int("below the band", decode_fm_tune(&app, 75999999, error,
                                               sizeof(error)), -1);
    check_str("it names the band", error,
              "FM takes a frequency from 76 to 108 MHz");
    check_int("above it", decode_fm_tune(&app, 108000001, error,
                                         sizeof(error)), -1);
    check_true("and nothing moved", tuned == 0);

    app.fm.scan.phase = FM_SCAN_SWEEP;
    check_int("during a scan", decode_fm_tune(&app, 89500000, error,
                                              sizeof(error)), 0);
    check_int("the scan ends", scan_stopped, 1);
    refuse = 1;
    check_int("a receiver that will not", decode_fm_tune(&app, 89500000, error,
                                                         sizeof(error)), -1);
    check_str("is quoted", error, "no such tune");
}

static void test_fm_scans_from_its_own_view(void) {
    begin(DECODE_FM);
    check_int("scan", decode_fm_scan(&app, error, sizeof(error)), 0);
    check_int("runs", fm_scan_session_running(&app.fm.scan), 1);
    decode_scan_stop(&app);
    check_int("and the one stop ends it",
              fm_scan_session_running(&app.fm.scan), 0);
    refuse = 1;
    check_int("one that cannot start",
              decode_fm_scan(&app, error, sizeof(error)), -1);
    check_str("is quoted", error, "no FM here");
    refuse = 0;
    app.tab = TAB_SCOPE;
    check_int("not from another screen",
              decode_fm_scan(&app, error, sizeof(error)), -1);
    check_true("which it names", strstr(error, "FM view") != NULL);
    begin(DECODE_FM);
    app.cal.open = 1;
    check_int("nor under a calibration",
              decode_fm_scan(&app, error, sizeof(error)), -1);
    check_int("and nothing runs", fm_scan_session_running(&app.fm.scan), 0);
}

static void test_lte_scans_from_its_own_view(void) {
    begin(DECODE_LTE);
    check_int("scan", decode_lte_scan(&app, 1.0, error, sizeof(error)), 0);
    check_int("runs", app.lte.scan.phase, LTE_SCAN_SWEEP);
    check_int("asking whose each cell is", app.lte.scan.purpose,
              LTE_SCAN_FOR_OPERATORS);
    decode_scan_stop(&app);
    check_int("and the one stop ends it", app.lte.scan.phase, LTE_SCAN_IDLE);
    refuse = 1;
    check_int("one that cannot start",
              decode_lte_scan(&app, 1.0, error, sizeof(error)), -1);
    check_str("is quoted", error, "no LTE here");
    refuse = 0;
    app.tab = TAB_SCOPE;
    check_int("not from another screen",
              decode_lte_scan(&app, 1.0, error, sizeof(error)), -1);
    check_true("which it names", strstr(error, "LTE view") != NULL);
    begin(DECODE_LTE);
    app.cal.open = 1;
    check_int("nor under a calibration",
              decode_lte_scan(&app, 1.0, error, sizeof(error)), -1);
    begin(DECODE_LTE);
    app.receiver_mode = 0;
    check_int("nor on a capture",
              decode_lte_scan(&app, 1.0, error, sizeof(error)), -1);
    check_true("which has one tuning", strstr(error, "one tuning") != NULL);
    begin(DECODE_LTE);
    app.device.tune_upper_hz = 100e6;
    strcpy(app.lte.scan.problem, "the last one ended");
    check_int("nor where there is no band",
              decode_lte_scan(&app, 1.0, error, sizeof(error)), -1);
    check_str("and not for an old reason", error,
              "this receiver reaches no LTE band");
    check_int("and nothing runs", app.lte.scan.phase, LTE_SCAN_IDLE);
}

/* A tuning asked for under a scan would last until its next step. */
static void test_a_tuning_waits_for_what_is_moving_the_receiver(void) {
    begin(DECODE_FM);
    app.tab = TAB_SCOPE;
    check_int("100 MHz", command_tune(&app, 100000000, error, sizeof(error)),
              0);
    check_true("is where it goes", tuned == 100000000);
    busy = 1;
    check_int("one read of a cell makes way for it",
              command_tune(&app, 100500000, error, sizeof(error)), 0);
    busy = 1;
    app.lte.scan.phase = LTE_SCAN_SWEEP;
    check_int("a scan does not",
              command_tune(&app, 101000000, error, sizeof(error)), -1);
    check_true("it says what to do", strstr(error, "stop it first") != NULL);
    check_true("and nothing moved", tuned == 100500000);
    app.lte.scan.phase = LTE_SCAN_IDLE;
    busy = 0;
    refuse = 1;
    check_int("one that will not",
              command_tune(&app, 101000000, error, sizeof(error)), -1);
    check_str("is quoted", error, "no such tune");
}

static void test_5g_scans_from_its_own_view(void) {
    begin(DECODE_NR);
    check_int("scan", decode_nr_scan(&app, error, sizeof(error)), 0);
    check_int("runs", app.nr.scan.phase, NR_SCAN_SWEEP);
    decode_scan_stop(&app);
    check_int("and the one stop ends it", app.nr.scan.phase, NR_SCAN_IDLE);
    refuse = 1;
    check_int("one that cannot start",
              decode_nr_scan(&app, error, sizeof(error)), -1);
    check_str("is quoted", error, "no 5G here");
    begin(DECODE_LTE);
    check_int("not from another view",
              decode_nr_scan(&app, error, sizeof(error)), -1);
    check_true("which it names", strstr(error, "5G view") != NULL);
}

static void test_wifi_channels(void) {
    begin(DECODE_WIFI);
    check_int("a channel", decode_wifi_channel(&app, 6, error, sizeof(error)),
              0);
    check_int("is gone to", app.wifi.channel, 6);
    check_int("not one it does not reach",
              decode_wifi_channel(&app, 48, error, sizeof(error)), -1);
    check_true("which it names", strstr(error, "channel 48") != NULL);
    check_int("a band", decode_wifi_band(&app, 5, error, sizeof(error)), 0);
    check_int("is gone to", app.wifi.channel, 36);
    check_int("there are two", decode_wifi_band(&app, 6, error, sizeof(error)),
              -1);
    check_int("scan", decode_wifi_scan(&app, error, sizeof(error)), 0);
    check_int("during which there is none to choose",
              decode_wifi_channel(&app, 1, error, sizeof(error)), -1);
    check_true("and it says why", strstr(error, "scan") != NULL);
    check_int("nor a band", decode_wifi_band(&app, 2, error, sizeof(error)),
              -1);
    decode_scan_stop(&app);
    check_int("the one stop ends it", app.wifi.scan.phase, WIFI_SCAN_IDLE);
    check_int("the log", decode_wifi_save(&app, error, sizeof(error)), 0);
    refuse = 1;
    check_int("one that cannot be saved",
              decode_wifi_save(&app, error, sizeof(error)), -1);
    check_int("or begun", decode_wifi_scan(&app, error, sizeof(error)), -1);
    check_str("is quoted", error, "no WiFi here");
    begin(DECODE_LTE);
    check_int("not from another view",
              decode_wifi_channel(&app, 6, error, sizeof(error)), -1);
    check_int("nor its log", decode_wifi_save(&app, error, sizeof(error)), -1);
}

static void test_5g_bands_and_cells(void) {
    begin(DECODE_NR);
    check_int("a band", decode_nr_band(&app, 28, error, sizeof(error)), 0);
    check_int("is kept", app.nr.band, 28);
    check_int("not one it does not reach",
              decode_nr_band(&app, 1, error, sizeof(error)), -1);
    check_true("which it names", strstr(error, "band 1") != NULL);
    app.nr.scan.list.count = 2;
    app.nr.scan.list.found[1].cell.pci = 402;
    strcpy(app.nr.scan.problem, "the last one ended");
    check_int("a cell", decode_nr_cell(&app, 1, error, sizeof(error)), 0);
    check_int("is the one followed", app.nr.watch.pci, 402);
    check_str("and what the scan said is over", app.nr.scan.problem, "");
    check_int("not one past the list",
              decode_nr_cell(&app, 2, error, sizeof(error)), -1);
    check_int("nor before it",
              decode_nr_cell(&app, -1, error, sizeof(error)), -1);
    app.nr.scan.phase = NR_SCAN_SWEEP;
    check_int("during a scan too",
              decode_nr_cell(&app, 0, error, sizeof(error)), 0);
    check_int("but not a band", decode_nr_band(&app, 78, error, sizeof(error)),
              -1);
    check_true("which says so", strstr(error, "scan") != NULL);
}

/* A 5G frequency an LTE cell names opens the 5G view on it. */
static void test_5g_from_an_lte_cell(void) {
    begin(DECODE_LTE);
    app.receiver_mode = 1;
    app.nr.scan.phase = NR_SCAN_SWEEP;
    check_int("asked for", decode_nr_at(&app, 783750000, 0.0, error,
                                        sizeof(error)), 0);
    check_int("the 5G view", app.decode, DECODE_NR);
    check_int("its band", app.nr.band, 28);
    check_int("that frequency alone", only_at, nr_gscn_at(783.75e6));
    check_int("being looked at", app.nr.scan.phase, NR_SCAN_SWEEP);

    begin(DECODE_LTE);
    app.receiver_mode = 1;
    check_int("one it does not reach",
              decode_nr_at(&app, 2155350000u, 0.0, error, sizeof(error)), -1);
    check_str("why", error, "2155.35 MHz: out of this receiver's reach");
    check_int("and it stays where it was", app.decode, DECODE_LTE);
    refuse = 1;
    check_int("one that cannot start",
              decode_nr_at(&app, 783750000, 0.0, error, sizeof(error)), -1);
    check_str("is quoted", error, "no 5G here");
    begin(DECODE_GSM);
    check_int("not from another view",
              decode_nr_at(&app, 783750000, 0.0, error, sizeof(error)), -1);
}

static void test_srd_walks_its_allocation(void) {
    begin(DECODE_SRD);
    check_int("up", decode_srd_step(&app, 1, error, sizeof(error)), 0);
    check_true("is half a span", tuned == 435000000);
    check_int("a typed one may leave the allocation",
              decode_srd_tune(&app, 868000000, error, sizeof(error)), 0);
    check_int("but not the tuner", decode_srd_tune(&app, 2000000000u, error,
                                                   sizeof(error)), -1);
    check_str("it names the reach", error, "this receiver tunes 24 to 1766 MHz");
    check_int("home", decode_srd_home(&app, error, sizeof(error)), 0);
    check_true("is 434 MHz", tuned == SRD_CENTER_HZ);
}

static void test_adsb_goes_home(void) {
    begin(DECODE_ADSB);
    check_int("home", decode_adsb_home(&app, error, sizeof(error)), 0);
    check_true("is 1090 MHz", tuned == DEFAULT_FREQUENCY);
}

/* A view that is not up has borrowed nothing, and a capture has nothing to
   borrow. */
static void test_a_view_without_the_receiver_refuses(void) {
    begin(DECODE_FM);
    check_int("another view's control",
              decode_srd_step(&app, 1, error, sizeof(error)), -1);
    check_true("says which", strstr(error, "SRD") != NULL);
    app.cal.open = 1;
    check_int("under an overlay", decode_fm_tune(&app, 89500000, error,
                                                 sizeof(error)), -1);
    begin(DECODE_ADSB);
    app.receiver_mode = 0;
    check_int("on a capture", decode_adsb_home(&app, error, sizeof(error)), -1);
    check_true("says so", strstr(error, "capture") != NULL);
    check_true("and nothing moved", tuned == 0);
}

static void test_gsm_scans_and_goes_back(void) {
    begin(DECODE_GSM);
    app.gsm.selected_arfcn = 69;
    check_int("back", decode_gsm_back(&app, error, sizeof(error)), 0);
    check_int("inspects nothing", app.gsm.selected_arfcn, 0);
    check_true("and stays where it is", tuned == 0);
    check_int("scan", decode_gsm_scan(&app, error, sizeof(error)), 0);
    check_int("is running", app.bandscan.walk.running, 1);
    check_int("a channel meanwhile",
              decode_gsm_select(&app, 73, error, sizeof(error)), -1);
    check_true("says why", strstr(error, "scan is running") != NULL);
    decode_scan_stop(&app);
    check_int("stop", app.bandscan.walk.running, 0);
    check_int("returns the receiver", scan_stopped, 1);
    check_int("a channel after",
              decode_gsm_select(&app, 73, error, sizeof(error)), 0);
    check_int("is chosen", app.gsm.selected_arfcn, 73);
    app.decode = DECODE_FM;
    check_int("not from another view",
              decode_gsm_select(&app, 69, error, sizeof(error)), -1);
    check_int("nor back", decode_gsm_back(&app, error, sizeof(error)), -1);
    check_int("nor a cell",
              decode_lte_select(&app, 0, error, sizeof(error)), -1);
    check_int("and the choice stands", app.gsm.selected_arfcn, 73);
    app.decode = DECODE_GSM;
    app.receiver_mode = 0;
    check_int("a capture has no band to scan",
              decode_gsm_scan(&app, error, sizeof(error)), -1);
}

static void test_lte_offers_only_what_it_reaches(void) {
    begin(DECODE_LTE);
    app.device.tune_lower_hz = 24e6;
    app.device.tune_upper_hz = 900e6;
    check_int("band 20", decode_lte_band(&app, 20, error, sizeof(error)), 0);
    check_int("by its place", app.lte.band_index, 1);
    check_int("band 3", decode_lte_band(&app, 3, error, sizeof(error)), -1);
    check_str("is refused by name", error,
              "this receiver does not reach LTE band 3");
    app.lte.scan.phase = LTE_SCAN_SWEEP;
    check_int("a cell during a scan",
              decode_lte_select(&app, 0, error, sizeof(error)), -1);
}

static void test_lte_shows_a_cell_it_has_read(void) {
    begin(DECODE_LTE);
    app.lte.session.carrier_count = 1;
    app.lte.session.carrier[0].pci = 158;
    check_int("158", decode_lte_cell(&app, 158, error, sizeof(error)), 0);
    check_int("is shown", app.lte.session.picked_pci, 158);
    check_int("157", decode_lte_cell(&app, 157, error, sizeof(error)), -1);
    check_str("is refused", error,
              "cell 157 is not one of the cells listed here");
    check_int("and changes nothing", app.lte.session.picked_pci, 158);
    check_int("any", decode_lte_cell(&app, -1, error, sizeof(error)), 0);
    check_int("of them", app.lte.session.picked_pci, -1);
    app.lte.scan.phase = LTE_SCAN_SWEEP;
    check_int("not during a scan",
              decode_lte_cell(&app, 158, error, sizeof(error)), -1);
    begin(DECODE_GSM);
    check_int("nor from another view",
              decode_lte_cell(&app, -1, error, sizeof(error)), -1);
}

static void test_lte_reads_again_when_it_can(void) {
    struct lte_cell cell;
    struct lte_mib mib;

    begin(DECODE_LTE);
    check_int("no cell", decode_lte_read_again(&app, error, sizeof(error)), -1);
    check_str("says so", error, "no cell here has said how wide it is yet");
    memset(&cell, 0, sizeof(cell));
    memset(&mib, 0, sizeof(mib));
    cell.pci = 7;
    mib.bandwidth_prb = 50;
    lte_sib1_session_observe(&app.lte.sib1, 434000000, &cell, &mib);
    check_int("one being read already",
              decode_lte_read_again(&app, error, sizeof(error)), -1);
    check_str("says that", error, "this cell is already being read");
    app.lte.sib1.cells[0].outcome = LTE_SIB1_ANSWERED;
    app.lte.sib1.cells[0].nr.list_state = LTE_SI_READING;
    check_int("nor one still being read about 5G",
              decode_lte_read_again(&app, error, sizeof(error)), -1);
    app.lte.sib1.cells[0].nr.list_state = LTE_SI_READ;
    recording = 1;
    check_int("not under a recording",
              decode_lte_read_again(&app, error, sizeof(error)), -1);
    recording = 0;
    app.lte.scan.phase = LTE_SCAN_SWEEP;
    check_int("nor under a scan",
              decode_lte_read_again(&app, error, sizeof(error)), -1);
    app.lte.scan.phase = LTE_SCAN_IDLE;
    check_int("then it does", decode_lte_read_again(&app, error,
                                                    sizeof(error)), 0);
    check_int("by forgetting the answer", app.lte.sib1.cells[0].outcome,
              LTE_SIB1_WAITING);
    check_int("and not the cell", app.lte.sib1.cells[0].cell.prb, 50);
}

static void test_each_view_records_as_its_button_does(void) {
    begin(DECODE_GSM);
    app.gsm.selected_arfcn = 69;
    check_int("GSM", decode_record(&app, DECODE_GSM, 0.0, error,
                                   sizeof(error)), 0);
    check_int("with its channel", record_arfcn, 69);
    app.bandscan.walk.running = 1;
    check_int("not while the receiver walks the band",
              decode_record(&app, DECODE_GSM, 0.0, error, sizeof(error)), -1);
    app.bandscan.walk.running = 0;
    check_int("not a view that is not up",
              decode_record(&app, DECODE_LTE, 0.0, error, sizeof(error)), -1);
    begin(DECODE_SRD);
    rate_given_back = 0;
    check_int("SRD", decode_record(&app, DECODE_SRD, 0.5, error,
                                   sizeof(error)), 0);
    check_int("at the rate the view runs at, not a borrowed one",
              rate_given_back, 1);
    check_str("as itself", record_name, "srd");
    check_close("for its time", record_seconds, 0.5, 1e-9);
    recording = 1;
    check_int("a second one",
              decode_record(&app, DECODE_SRD, 2.0, error, sizeof(error)), -1);
    check_str("is refused by name", error,
              "already recording to captures/x.bin");
    recording = 0;
    app.cal.drift_phase = DRIFT_MEASURE;
    check_int("not while the drift check has the receiver",
              decode_record(&app, DECODE_SRD, 2.0, error, sizeof(error)), -1);
    check_str("and says when", error, RECORD_DRIFT_REFUSAL);
    app.cal.drift_phase = DRIFT_IDLE;
    record_fails = 1;
    check_int("no room",
              decode_record(&app, DECODE_SRD, 2.0, error, sizeof(error)), -1);
    check_true("says so", strstr(error, strerror(ENOSPC)) != NULL);
    record_fails = 0;
}

static void test_a_signal_is_picked_off_the_waterfall_that_is_up(void) {
    begin(DECODE_TETRA);
    check_int("TETRA", decode_signal_open(&app, 392e6, 1.0, error,
                                          sizeof(error)), 0);
    check_str("is labelled so", app.signal.technology, "tetra");
    app.tab = TAB_SCOPE;
    decode_signal_open(&app, 392e6, 1.0, error, sizeof(error));
    check_str("and the Scope", app.signal.technology, "scope");
    app.tab = TAB_SURVEY;
    check_int("the survey has none",
              decode_signal_open(&app, 392e6, 1.0, error, sizeof(error)), -1);
    app.tab = TAB_SCOPE;
    app.set.open = 1;
    check_int("nor has an overlay",
              decode_signal_open(&app, 392e6, 1.0, error, sizeof(error)), -1);
    app.set.open = 0;
}

int main(void) {
    test_a_signal_is_picked_off_the_waterfall_that_is_up();
    test_each_view_records_as_its_button_does();
    test_gsm_scans_and_goes_back();
    test_lte_offers_only_what_it_reaches();
    test_lte_shows_a_cell_it_has_read();
    test_lte_reads_again_when_it_can();
    test_fm_takes_a_frequency_in_its_band();
    test_5g_from_an_lte_cell();
    test_srd_walks_its_allocation();
    test_fm_scans_from_its_own_view();
    test_lte_scans_from_its_own_view();
    test_a_tuning_waits_for_what_is_moving_the_receiver();
    test_5g_scans_from_its_own_view();
    test_wifi_channels();
    test_5g_bands_and_cells();
    test_adsb_goes_home();
    test_a_view_without_the_receiver_refuses();
    return check_report("the decode views' controls, asked for by name");
}
