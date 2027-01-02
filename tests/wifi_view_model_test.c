#include "check.h"
#include "model/wifi_view_model.h"
#include "wifi_air.h"

static struct wifi_view_model vm;
static struct wifi_log_view view;
static struct wifi_scan_session scan;

static struct wifi_view_context listening(double now) {
    struct wifi_view_context c;
    int n;

    memset(&c, 0, sizeof(c));
    memset(&scan, 0, sizeof(scan));
    c.receiver_mode = c.listening = 1;
    c.channel = c.on = 6;
    c.problem = c.notice = "";
    c.scan = &scan;
    for (n = 0; n < 13; n++)
        c.channels[n] = n + 1;
    c.channel_count = 13;
    c.now = now;
    return c;
}

static void test_networks_and_devices(void) {
    struct wifi_air a = wifi_air_make(6);
    struct wifi_view_context c;

    wifi_air_send(&a, wifi_beacon(4, "zebra", 6, 1));
    wifi_air_send(&a, wifi_beacon(3, "", 6, 1));
    wifi_air_send(&a, wifi_beacon(2, "aardvark", 6, 1));
    wifi_air_send(&a, wifi_beacon(1, "zz", 1, 1));
    wifi_air_send(&a, wifi_data(2, 7, 9, "contents", 8));
    wifi_air_send(&a, wifi_data(9, 8, 9, "contents", 8));
    wifi_air_send(&a, wifi_asking(5, "home", 1));
    wifi_air_send(&a, wifi_ack(6));
    wifi_air_quiet(&a, 200000);
    c = listening((double)a.at / 20e6 + 5.0);
    wifi_view_model_build(a.session, &c, &vm);

    /* An order that a level going up and down does not change. */
    check_int("all of them", vm.network_count, 5);
    check_str("by channel", vm.network[0].name, "zz");
    check_str("then name", vm.network[1].name, "aardvark");
    check_str("then name", vm.network[2].name, "zebra");
    check_str("the rest last", vm.network[3].name, "hidden");
    check_int("whose name is not one", vm.network[3].named, 0);
    check_str("and one only talked to", vm.network[4].name,
              "no beacon heard");
    check_str("of which nothing is said", vm.network[4].security, "--");
    check_str("its address", vm.network[1].address, "02:00:00:00:01:02");
    check_str("its security", vm.network[1].security, "WPA2");
    check_int("heard", vm.network[1].seconds_ago, 5);
    check_str("its width", vm.network[1].fact[WIFI_FACT_WIDTH], "20 MHz");
    check_str("its beacon", vm.network[1].fact[WIFI_FACT_BEACON], "102 ms");
    check_str("what it leaves out",
              vm.network[1].fact[WIFI_FACT_COUNTRY], "--");
    check_str("its frames", vm.network[1].fact[WIFI_FACT_FRAMES], "1");

    check_int("the devices", vm.device_count, 4);
    {
        int n, of = 0, free = 0, asks = 0, silent = 0;

        for (n = 0; n < vm.device_count; n++) {
            const struct wifi_view_device *d = &vm.device[n];

            of += d->network == 1 &&
                  !strcmp(d->address, "02:00:00:00:02:07");
            free += d->network == -1;
            asks += d->asked_count == 1 && !strcmp(d->asked[0], "home");
            silent += !d->has_level && !d->frames && d->sent_to == 1;
            check_true("an address it made up", d->random);
        }
        check_int("one is the second network's", of, 1);
        check_int("two are nobody's", free, 2);
        check_int("one asks for a name", asks, 1);
        check_int("one was only written to, and has no level", silent, 1);
    }
    check_true("it can be saved", vm.can_save);
    check_true("it can move", vm.can_move);
    check_str("where", vm.note, "Listening to channel 6, 2437 MHz.");
    check_int("which is no warning", vm.warning, 0);
    check_str("nothing was dropped", vm.full, "");
    check_int("read", (long)vm.funnel.read, 8);
    check_true("the last frame's charts",
               vm.points > 0 && vm.carriers == WIFI_CARRIERS &&
                   strstr(vm.look, "802.11a/g at 24 Mb/s") == vm.look);
    wifi_session_free(a.session);
}

static void test_what_it_says_of_itself(void) {
    struct wifi_view_context c = listening(1.0);
    struct wifi_air a = wifi_air_make(6);

    wifi_view_model_build(NULL, &c, &vm);
    check_str("nothing heard", vm.use, "Nothing heard yet");
    check_true("nothing to save", !vm.can_save);
    check_int("no share", vm.have_use, 0);

    c.problem = "WiFi takes 20 MS/s";
    c.listening = 0;
    wifi_view_model_build(NULL, &c, &vm);
    check_str("a refusal is quoted", vm.note, "WiFi takes 20 MS/s");
    check_int("as one", vm.warning, 1);

    c = listening(1.0);
    c.elsewhere = 1;
    wifi_view_model_build(NULL, &c, &vm);
    check_true("moved", strstr(vm.note, "moved off channel 6") != NULL);
    c.elsewhere = 0;
    c.starved = 1;
    wifi_view_model_build(NULL, &c, &vm);
    check_true("no samples", strstr(vm.note, "No samples") == vm.note);

    c = listening(1.0);
    wifi_scan_start(&scan, c.channels, 13);
    c.on = 4;
    scan.index = 3;
    scan.done = 3;
    wifi_view_model_build(NULL, &c, &vm);
    check_str("a scan", vm.note, "Scanning: channel 4, 3 of 13 done.");
    check_true("which has the receiver", vm.scanning && !vm.can_move);
    check_int("and shows where", vm.channel, 4);
    wifi_scan_refused(&scan, "Could not tune channel 4");
    c.on = 6;
    wifi_view_model_build(NULL, &c, &vm);
    check_true("its failure stays",
               strstr(vm.note, "Could not tune channel 4") && vm.warning);

    /* A tenth of the time passed by is not a tenth of quiet air. */
    c = listening(1.0);
    wifi_air_quiet(&a, 1800000);
    wifi_session_skipped(a.session, 200000);
    wifi_view_model_build(a.session, &c, &vm);
    check_true("time passed by is said",
               strstr(vm.note, "10.0% of the time was passed by") &&
                   vm.warning);
    wifi_session_free(a.session);

    c = listening(1.0);
    c.receiver_mode = 0;
    c.channel_count = 1;
    wifi_view_model_build(NULL, &c, &vm);
    check_true("a recording goes nowhere", !vm.can_move);
}

static void test_the_log(void) {
    struct wifi_air a = wifi_air_make(6);
    static const uint8_t newer[52];
    int n;

    memset(&view, 0, sizeof(view));
    wifi_log_view_build(NULL, 1.0, &view);
    check_str("before any", view.note, "No frame yet.");
    wifi_air_send(&a, wifi_beacon(1, "Invented", 6, 1));
    wifi_air_send(&a, wifi_data(1, 2, 9, "contents", 8));
    wifi_air_send(&a, wifi_ack(2));
    wifi_air_send(&a, wifi_asking(3, "home", 1));
    wifi_air_put(&a, wifi_tx_newer('x', 1000, newer), 2000);
    wifi_air_quiet(&a, 200000);
    wifi_log_view_build(a.session, 1.0, &view);
    check_int("all five", view.count, 5);
    check_str("a beacon", view.row[4].kind, "beacon");
    check_str("from", view.row[4].from, "02:00:00:00:01:01");
    check_str("to", view.row[4].to, "everyone");
    check_str("its name", view.row[4].name, "Invented");
    check_str("its rate", view.row[4].rate, "24 Mb/s");
    check_int("the first of the run", (long)view.row[4].number, 1);
    check_str("data has its network's name", view.row[3].name, "Invented");
    check_int("and its whole length", view.row[3].length, 26 + 8 + 4);
    check_str("who sent an acknowledgement is not said", view.row[2].from,
              "");
    check_str("a request has the name it asks for", view.row[1].name,
              "home");
    check_str("a newer one is not read", view.row[0].kind,
              "header not read");
    check_str("so nobody sent it", view.row[0].from, "");
    check_str("and nobody was sent it", view.row[0].to, "");
    check_true("but how long it was is known",
               strstr(view.row[0].rate, " us") != NULL);
    check_str("counted", view.note, "5 frames.");

    /* More at once than a message holds. */
    for (n = 0; n < WIFI_VIEW_ROWS + 30; n++)
        wifi_air_send(&a, wifi_ack(2));
    wifi_air_quiet(&a, 200000);
    wifi_log_view_build(a.session, 1.2, &view);
    check_int("as many as fit", view.count, WIFI_VIEW_ROWS);
    check_int("the newest", (long)view.row[0].number, WIFI_VIEW_ROWS + 35);
    check_int("the rest counted", (long)view.passed_by, 30);
    check_true("and said", strstr(view.note, "30 came faster") != NULL);
    wifi_log_view_build(a.session, 9.0, &view);
    check_int("a page that comes later has missed none",
              (long)view.passed_by, 0);
    wifi_session_free(a.session);
}

static void test_a_full_table_says_so(void) {
    struct wifi_air a = wifi_air_make(6);
    struct wifi_view_context c;
    int n;

    for (n = 0; n < WIFI_NETWORKS_MAX + 2; n++)
        wifi_air_send(&a, wifi_beacon(n, "many", 6, 1));
    wifi_air_quiet(&a, 200000);
    c = listening((double)a.at / 20e6);
    wifi_view_model_build(a.session, &c, &vm);
    check_int("as many as fit", vm.network_count, WIFI_NETWORKS_MAX);
    check_true("and how many were dropped",
               strstr(vm.full, "2 networks") != NULL);
    wifi_session_free(a.session);
}

int main(void) {
    test_networks_and_devices();
    test_what_it_says_of_itself();
    test_the_log();
    test_a_full_table_says_so();
    return check_report("the WiFi screen's networks, devices, log and words");
}
