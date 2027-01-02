#define _DEFAULT_SOURCE

#include <dirent.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "runtime/app.h"
#include "runtime/runtime.h"
#include "model/wifi_view_model.h"
#include "wifi_frames.h"
#include "wifi_tx.h"

/*
 * The WiFi view on a receiver that is not there: where it goes, where it goes
 * back to, and what it writes. The air has the same invented frames on every
 * channel.
 */
#define EVERY 262144

static struct app app;
static double clock_now;
static int refuse_after = -1;        /* this many retunes from now */
static uint32_t went[64];
static int retunes;
static uint64_t position;
static int16_t *air;
static char logged[65536];

static const char secret[] = "what somebody typed, planted here";
static const char planted[] = "planted-name";

double monotonic_seconds(void) { return clock_now; }

/* All that the debug log would hold. */
int debug_log_active(void) { return 1; }
void debug_log_write(const char *keyword, const char *fmt, ...) {
    size_t used = strlen(logged);
    va_list args;

    used += (size_t)snprintf(logged + used, sizeof(logged) - used, "\n%s ",
                             keyword);
    va_start(args, fmt);
    vsnprintf(logged + used, sizeof(logged) - used, fmt, args);
    va_end(args);
}

static void follow(void) {
    iq_ring_configure(&app.acq.ring, app.applied.sample_rate_hz,
                      app.device.format, app.device.full_scale,
                      app.applied.frequency_hz, 0, app.device.gain_unit, 0,
                      0.0, "", "");
}

int retune_receiver_at_rate(struct app *a, hertz frequency, uint32_t rate,
                            double ppm) {
    (void)ppm;
    if (refuse_after == 0) {
        refuse_after = -1;
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no such tune");
        return -1;
    }
    refuse_after -= refuse_after > 0;
    a->applied.frequency_hz = frequency;
    a->applied.sample_rate_hz = rate;
    if (retunes < 64)
        went[retunes] = (uint32_t)frequency;
    retunes++;
    follow();
    return 0;
}

int retune_receiver(struct app *a, hertz frequency, double ppm) {
    return retune_receiver_at_rate(a, frequency, a->applied.sample_rate_hz,
                                   ppm);
}

static size_t put(struct wifi_octets f, size_t at) {
    struct wifi_tx *tx = wifi_tx_frame(4, f.at, f.length, 33);
    struct wifi_tx_path path = { .size = 4000, .offset_hz = 9e3 };
    size_t pairs = wifi_tx_pairs(tx) + 40, n;
    float *i = calloc(pairs, sizeof(*i)), *q = calloc(pairs, sizeof(*q));

    wifi_tx_send(tx, &path, i, q, pairs, 20);
    for (n = 0; n < pairs; n++) {
        air[2 * (at + n)] += (int16_t)i[n];
        air[2 * (at + n) + 1] += (int16_t)q[n];
    }
    free(tx);
    free(i);
    free(q);
    return at + pairs + 3000;
}

static void build_the_air(void) {
    uint32_t seed = 3;
    size_t at = 20000, n;

    air = malloc(2 * EVERY * sizeof(*air));
    for (n = 0; n < 2 * EVERY; n++)
        air[n] = (int16_t)(20 * wifi_tx_normal(&seed));
    at = put(wifi_beacon(1, planted, 6, 1), at);
    at = put(wifi_data(1, 2, 9, secret, sizeof(secret)), at);
    at = put(wifi_asking(3, planted, 2), at);
    put(wifi_ack(2), at);
}

/* A turn of the serve loop: a block comes, and the view hears it. */
static size_t turn(void) {
    size_t at = (size_t)(position % EVERY);

    iq_ring_push_at(&app.acq.ring, (const unsigned char *)(air + 2 * at),
                    SAMPLE_BLOCK_PAIRS * 4, clock_now, position);
    position += SAMPLE_BLOCK_PAIRS;
    clock_now += SAMPLE_BLOCK_PAIRS / (double)WIFI_RATE_HZ;
    return update_wifi(&app);
}

static void begin(void) {
    wifi_free(&app);
    iq_ring_free(&app.acq.ring);
    memset(&app, 0, sizeof(app));
    memset(logged, 0, sizeof(logged));
    retunes = 0;
    refuse_after = -1;
    clock_now = 100.0;
    position = 0;
    app.device = device_profile_capture("made up", SAMPLE_FORMAT_S16, 2047.5f,
                                        100e6, 2000000);
    app.device.tune_lower_hz = 70e6;
    app.device.tune_upper_hz = 6e9;
    app.device.rate_max_hz = 61440000;
    app.receiver_mode = 1;
    app.applied.frequency_hz = 948400000;
    app.applied.sample_rate_hz = 2000000;
    receiver_lease_reset(&app.lease);
    iq_ring_init(&app.acq.ring, 0.3);
    follow();
}

static int there(const char *what) {
    return strstr(logged, what) != NULL;
}

static void test_opening_and_leaving(void) {
    int n;

    begin();
    enter_wifi(&app, clock_now);
    check_int("channel 6 to begin with", app.applied.frequency_hz,
              2437000000u);
    check_int("at WiFi's rate", app.applied.sample_rate_hz, WIFI_RATE_HZ);
    check_true("listening", wifi_listening(&app));
    check_true("which is not a scan", !receiver_busy(&app));
    for (n = 0; n < 20; n++)
        turn();
    check_int("the one network", wifi_session_networks(app.wifi.session), 1);
    check_int("its devices", wifi_session_devices(app.wifi.session), 2);
    check_int("to channel 11", wifi_listen_to(&app, 11), 0);
    leave_wifi(&app);
    check_int("the receiver is given back", app.applied.frequency_hz,
              948400000);
    check_int("with its rate", app.applied.sample_rate_hz, 2000000);
    check_true("and is not listened to", !wifi_listening(&app));
    check_size("so there is nothing to hear", update_wifi(&app), 0);
    enter_wifi(&app, clock_now);
    check_int("coming back is to the last one", app.applied.frequency_hz,
              2462000000u);
    check_int("and what was heard is there",
              wifi_session_networks(app.wifi.session), 1);
    leave_wifi(&app);

    app.applied.frequency_hz = 2412000000u;
    app.wifi.channel = 0;
    enter_wifi(&app, clock_now);
    check_int("a receiver on a channel stays there", app.wifi.channel, 1);
}

static void test_what_it_cannot_do(void) {
    char why[200];

    begin();
    app.device.rate_max_hz = 3200000;
    enter_wifi(&app, clock_now);
    check_str("too slow, and by how much", app.wifi.problem,
              "WiFi takes 20 MS/s, and this receiver gives 3.20 at most.");
    check_int("before it moved", retunes, 0);
    check_int("nor does a scan begin", wifi_scan_begin(&app), -1);
    check_size("nothing is heard", update_wifi(&app), 0);

    begin();
    app.device.tune_upper_hz = 1766e6;
    wifi_refusal(&app, why, sizeof(why));
    check_str("or it does not go there", why,
              "This receiver does not reach the WiFi channels.");

    begin();
    app.receiver_mode = 0;
    enter_wifi(&app, clock_now);
    check_str("a recording of something else", app.wifi.problem,
              "WiFi takes 20 MS/s, and this capture is played at 2.000.");
    app.applied.sample_rate_hz = WIFI_RATE_HZ;
    enter_wifi(&app, clock_now);
    check_true("or from somewhere else",
               strstr(app.wifi.problem, "not the middle of a WiFi channel")
                   != NULL);
    app.applied.frequency_hz = 2462000000u;
    enter_wifi(&app, clock_now);
    check_int("one of a channel is that channel", app.wifi.channel, 11);
    check_int("the only one", wifi_view_channels(&app, NULL), 1);
    check_int("and there is none to walk to", wifi_scan_begin(&app), -1);

    begin();
    enter_wifi(&app, clock_now);
    refuse_after = 0;
    check_int("a refused channel", wifi_listen_to(&app, 1), -1);
    check_true("says why", strstr(app.wifi.problem, "no such tune") != NULL);
    check_int("and stays on the last", app.wifi.channel, 6);
    check_true("listening", wifi_listening(&app));
}

static void test_a_scan(void) {
    int n, in_order = 1;

    begin();
    enter_wifi(&app, clock_now);
    retunes = 0;
    check_int("begins", wifi_scan_begin(&app), 0);
    check_true("and has the receiver", receiver_busy(&app));
    for (n = 0; n < 5000 && wifi_scan_running(&app); n++)
        turn();
    check_int("every channel heard out", app.wifi.scan.done, 13);
    check_str("with no trouble", app.wifi.scan.problem, "");
    for (n = 0; n < 13; n++)
        in_order &= went[n] == 2412000000u + 5000000u * (unsigned)n;
    check_true("one after another", in_order);
    check_int("and then back", app.applied.frequency_hz, 2437000000u);
    check_true("to listen", wifi_listening(&app) && !receiver_busy(&app));
    check_int("one network from every channel is one",
              wifi_session_networks(app.wifi.session), 1);
    check_int("on the channel it names",
              wifi_network_channel(wifi_session_network(app.wifi.session, 0)),
              6);
}

static void test_the_other_band(void) {
    struct wifi_view_context c;
    int n;

    begin();
    enter_wifi(&app, clock_now);
    wifi_listen_to(&app, 11);
    check_int("to 5 GHz", wifi_listen_to_band(&app, WIFI_BAND_5), 0);
    check_true("which begins at its first",
               app.applied.frequency_hz == 5180000000u);
    check_int("one of them", wifi_listen_to(&app, 48), 0);
    wifi_view_context_from(&app, clock_now, &c);
    check_int("the channels are this band's", c.channel_count, 19);
    check_int("from", c.channels[0], 36);
    check_int("to", c.channels[18], 140);
    check_int("of two bands", c.band_count, 2);
    retunes = 0;
    wifi_scan_begin(&app);
    for (n = 0; n < 9000 && wifi_scan_running(&app); n++)
        turn();
    check_int("and so is the scan", app.wifi.scan.done, 19);
    check_true("which comes back", app.applied.frequency_hz == 5240000000u);
    check_int("the other band", wifi_listen_to_band(&app, WIFI_BAND_24), 0);
    check_int("is where it was left", app.wifi.channel, 11);
    wifi_listen_to_band(&app, WIFI_BAND_5);
    check_int("and so is this", app.wifi.channel, 48);

    begin();
    app.device.tune_upper_hz = 3.8e9;
    enter_wifi(&app, clock_now);
    check_int("a receiver that does not go there",
              wifi_listen_to_band(&app, WIFI_BAND_5), -1);
    check_true("is told so", strstr(app.wifi.problem, "5 GHz") != NULL);
    check_int("and stays", app.applied.frequency_hz, 2437000000u);
    wifi_view_context_from(&app, clock_now, &c);
    check_int("with one band to pick", c.band_count, 1);
    app.wifi.channel = 36;
    check_int("nor does it scan there", wifi_scan_begin(&app), -1);
    check_true("and says so", strstr(app.wifi.problem, "5 GHz") != NULL);

    begin();
    app.device.tune_lower_hz = 4.9e9;
    enter_wifi(&app, clock_now);
    check_int("one that only goes there begins there", app.wifi.channel, 36);
}

static void test_a_scan_that_ends_early(void) {
    begin();
    enter_wifi(&app, clock_now);
    wifi_scan_begin(&app);
    turn();
    turn();
    wifi_view_stop(&app);
    check_true("stopped", !wifi_scan_running(&app) && app.wifi.scan.stopped);
    check_int("it goes back", app.applied.frequency_hz, 2437000000u);

    /* Leaving gives the receiver to whoever had it before. */
    wifi_scan_begin(&app);
    turn();
    leave_wifi(&app);
    check_true("another view ends it", !wifi_scan_running(&app));
    check_int("with the receiver back", app.applied.frequency_hz, 948400000);

    begin();
    enter_wifi(&app, clock_now);
    wifi_scan_begin(&app);
    refuse_after = 2;
    while (wifi_scan_running(&app))
        turn();
    check_int("one channel refused", app.wifi.scan.done, 2);
    check_true("is a sentence",
               strstr(app.wifi.scan.problem, "Could not tune channel 3") &&
                   strstr(app.wifi.scan.problem, "no such tune"));
    check_int("and it goes back", app.applied.frequency_hz, 2437000000u);

    /* Somebody else's tuning is theirs. */
    wifi_scan_begin(&app);
    turn();
    turn();
    app.applied.frequency_hz = 100000000;
    turn();
    check_true("a receiver moved under it ends it",
               !wifi_scan_running(&app) &&
                   strstr(app.wifi.scan.problem, "moved"));
    check_int("and is left alone", app.applied.frequency_hz, 100000000);
    check_true("which the view says", app.wifi.elsewhere);
}

/* The file, as the formats say it lies. */
static void test_the_file(void) {
    static uint8_t file[200000];
    char dir[] = "/tmp/wifi_view_test.XXXXXX", error[200], path[300] = "";
    struct dirent *entry;
    struct stat what;
    size_t size, at = 24, n;
    int records = 0, found = 0, beacons = 0, whole = 1;
    char *here = getcwd(NULL, 0);
    DIR *d;
    FILE *f;

    begin();
    check_int("nothing heard is nothing to save",
              wifi_save_log(&app, error, sizeof(error)), -1);
    enter_wifi(&app, clock_now);
    for (n = 0; n < 40; n++)
        turn();
    if (!mkdtemp(dir) || chdir(dir) < 0) {
        check_true("somewhere to write", 0);
        free(here);
        return;
    }
    check_int("saved", wifi_save_log(&app, error, sizeof(error)), 0);
    d = opendir("captures");
    while (d && (entry = readdir(d)))
        if (strstr(entry->d_name, ".pcap"))
            snprintf(path, sizeof(path), "captures/%.200s", entry->d_name);
    if (d)
        closedir(d);
    check_true("it says where", path[0] && strstr(app.wifi.notice, path));
    check_true("for nobody else to read",
               stat(path, &what) == 0 && (what.st_mode & 0777) == 0600);
    f = fopen(path, "rb");
    size = f ? fread(file, 1, sizeof(file), f) : 0;
    if (f)
        fclose(f);
    while (at + 16 <= size) {
        uint32_t kept = file[at + 8] | (uint32_t)file[at + 9] << 8;
        uint32_t was = file[at + 12] | (uint32_t)file[at + 13] << 8;

        whole &= was >= kept && at + 16 + kept <= size;
        beacons += file[at + 16 + 23] == 0x80;
        at += 16 + kept;
        records++;
    }
    check_true("whole records to the end", whole && at == size);
    check_int("one for each frame", records,
              wifi_session_logged(app.wifi.session));
    check_true("beacons among them", beacons > 5);
    for (n = 0; n + 8 <= size; n++)
        found += !memcmp(file + n, secret, 8);
    check_int("and nothing that a data frame carried", found, 0);
    check_int("a second in the same second is not written over it",
              wifi_save_log(&app, error, sizeof(error)) < 0 ||
                  strstr(app.wifi.notice, path) == NULL, 1);
    d = opendir("captures");
    while (d && (entry = readdir(d)))
        if (strstr(entry->d_name, ".pcap")) {
            snprintf(path, sizeof(path), "captures/%.200s", entry->d_name);
            unlink(path);
        }
    if (d)
        closedir(d);
    rmdir("captures");
    if (chdir(here) < 0 || rmdir(dir) < 0)
        check_true("cleaned up", 0);
    free(here);
}

/* Everything above with the log on, which this has all of. */
static void test_the_debug_log_names_nobody(void) {
    begin();
    enter_wifi(&app, clock_now);
    while (position < 40 * (uint64_t)SAMPLE_BLOCK_PAIRS)
        turn();
    wifi_scan_begin(&app);
    while (wifi_scan_running(&app))
        turn();
    check_int("it was heard", wifi_session_networks(app.wifi.session), 1);
    leave_wifi(&app);
    check_true("the log says what was done", there("networks 1"));
    check_true("and not a name", !there(planted));
    check_true("nor an address", !there("02:00") && !there("0200"));
}

int main(void) {
    build_the_air();
    test_opening_and_leaving();
    test_what_it_cannot_do();
    test_a_scan();
    test_the_other_band();
    test_a_scan_that_ends_early();
    test_the_file();
    test_the_debug_log_names_nobody();
    wifi_free(&app);
    iq_ring_free(&app.acq.ring);
    return check_report("the WiFi view: where the receiver goes, and the file");
}
