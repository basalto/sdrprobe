#include "check.h"

#include "server/viewer_message.h"

/*
 * What each stream says, with no socket. `check-viewer-link` has the fields of
 * each message as a client gets them; this has what is true of all of them.
 */

static struct scope_view_model scope;
static struct scope_charts charts;
static struct survey_view_model survey;
static struct survey_detail_view detail;
static struct fm_view_model fm;
static struct gsm_view_model gsm;
static struct adsb_view_model adsb;
static struct tetra_view_model tetra;
static struct srd_view_model srd;
static struct lte_view_model lte;
static struct nr_view_model nr;
static struct wifi_view_model wifi;
static struct wifi_log_view wifi_log;
static struct settings_view_model settings;
static struct calibration_view_model calibration;
static struct gps_view_model gps;
static struct gps_position_view gps_position;
static struct receiver_view_model receiver;
static uint8_t out[VIEWER_STREAM_MESSAGE_MAX];

static struct viewer_models every_model(void) {
    struct viewer_models m;

    memset(&m, 0, sizeof(m));
    m.receiver = &receiver;
    m.scope = &scope;
    m.charts = &charts;
    m.survey = &survey;
    m.survey_detail = &detail;
    m.fm = &fm;
    m.gsm = &gsm;
    m.adsb = &adsb;
    m.tetra = &tetra;
    m.srd = &srd;
    m.lte = &lte;
    m.nr = &nr;
    m.wifi = &wifi;
    m.wifi_log = &wifi_log;
    m.settings = &settings;
    m.calibration = &calibration;
    m.gps = &gps;
    m.gps_position = &gps_position;
    m.tuning_generation = 7;
    m.now_ms = 99;
    return m;
}

/* Every array at the longest its model holds. */
static void measure_everything(void) {
    static float values[SDR_DSP_FFT_MAX];

    scope.spectrum_ready = 1;
    scope.spectrum_bins = SDR_DSP_FFT_MAX;
    scope.spectrum_average = scope.spectrum_peak = values;
    charts.magnitude_points = charts.scatter_points = SCOPE_CHART_POINTS;
    survey.bins = SURVEY_VIEW_MODEL_MAX_BINS;
    fm.spectrum_bins = fm.audio_spectrum_bins = FM_VIEW_MODEL_MAX_BINS;
    fm.audio_points = FM_VIEW_MODEL_AUDIO_POINTS;
    fm.scatter_points = FM_VIEW_MODEL_SCATTER_POINTS;
    gsm.sch_valid = 1;
    gsm.sch_count = gsm.scatter_count = GSM_SCH_BURST_BITS;
    adsb.trace_valid = 1;
    adsb.landscape_count = ADSB_TRACE_LANDSCAPE;
    adsb.trace_bits = ADSB_LONG_BITS;
    adsb.envelope_count = ADSB_TRACE_SAMPLES;
    tetra.scatter_count = TETRA_VIEW_MODEL_SCATTER;
    tetra.profile_valid = 1;
    srd.envelope_count = SRD_VIEW_MODEL_ENVELOPE;
    srd.chips_count = SRD_VIEW_MODEL_CHIPS;
    lte.trace_valid = lte.port_coherence_valid = 1;
    lte.profile_count = LTE_TRACE_PROFILE;
    lte.candidate_count = LTE_N_ID_1_COUNT;
    lte.channel_count = LTE_PBCH_SUBCARRIERS;
    lte.port_count = LTE_PORT_COUNT;
    lte.element_count = LTE_PBCH_RESOURCE_ELEMENTS;
    nr.chart.valid = 1;
    wifi.points = WIFI_TRACE_POINTS;
    wifi.carriers = WIFI_CARRIERS;
}

/* Those the link makes itself, one client at a time. */
static int made_by_the_link(int stream) {
    return stream == VIEWER_STREAM_LINK_HEALTH ||
           stream == VIEWER_STREAM_COMMAND_RESULT ||
           stream == VIEWER_STREAM_FM_SOUND;
}

/* A row in the table with nothing behind it would be a stream that a page
   subscribes to and never hears. */
static void test_every_stream_has_something_behind_it(void) {
    struct viewer_models m = every_model();
    int s;

    measure_everything();
    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        const struct viewer_stream_info *info = viewer_stream_info(s);
        long length = viewer_message_build(s, &m, out, sizeof(out));

        if (made_by_the_link(s)) {
            check_msg(length == 0, "%s is not made here\n", info->name);
            continue;
        }
        check_msg(length > 0, "%s says something (%ld)\n", info->name,
                  length);
        if (info->message_type) {
            check_msg(out[0] == VIEWER_LINK_PROTOCOL_VERSION &&
                          out[1] == info->message_type && out[4] == 7 &&
                          out[8] == 99,
                      "%s has its type, its tuning and its time\n",
                      info->name);
        } else {
            char begins[64];
            int n = snprintf(begins, sizeof(begins), "{\"type\":\"%s\",",
                             info->name);

            check_msg(memcmp(out, begins, (size_t)n) == 0 &&
                          out[length - 1] == '}',
                      "%s is an object of its own type\n", info->name);
        }
        /* And with one byte fewer it says so. */
        check_msg(viewer_message_build(s, &m, out, (size_t)length - 1) ==
                      VIEWER_MESSAGE_TOO_LONG,
                  "%s does not fit in less than it takes\n", info->name);
    }
}

static void test_a_chart_of_nothing_is_not_sent(void) {
    struct viewer_models m = every_model();
    int s;

    memset(&scope, 0, sizeof(scope));
    memset(&charts, 0, sizeof(charts));
    survey.bins = 0;
    memset(&fm, 0, sizeof(fm));
    memset(&gsm, 0, sizeof(gsm));
    memset(&adsb, 0, sizeof(adsb));
    memset(&tetra, 0, sizeof(tetra));
    memset(&srd, 0, sizeof(srd));
    memset(&lte, 0, sizeof(lte));
    nr.chart.valid = 0;
    memset(&wifi, 0, sizeof(wifi));
    for (s = 0; s < VIEWER_STREAM_COUNT; s++)
        if (viewer_stream_info(s)->message_type)
            check_msg(viewer_message_build(s, &m, out, sizeof(out)) == 0,
                      "%s has nothing to say\n", viewer_stream_info(s)->name);
}

/* A count past its array is refused rather than read. */
static void test_a_count_past_its_array_is_refused(void) {
    struct viewer_models m = every_model();

    measure_everything();
    fm.audio_points++;
    charts.magnitude_points++;
    gsm.scatter_count++;
    check_int("one array", (int)viewer_message_build(
                  VIEWER_STREAM_FM_AUDIO, &m, out, sizeof(out)), 0);
    check_int("one put together here", (int)viewer_message_build(
                  VIEWER_STREAM_MAGNITUDE, &m, out, sizeof(out)), 0);
    check_int("and the one of three runs", (int)viewer_message_build(
                  VIEWER_STREAM_GSM_SCATTER, &m, out, sizeof(out)), 0);
}

static int count_of(const char *needle, long length) {
    size_t n = strlen(needle);
    long i;
    int found = 0;

    for (i = 0; i + (long)n <= length; i++)
        found += memcmp(out + i, needle, n) == 0;
    return found;
}

static int ends_with(const char *text, long length) {
    long n = (long)strlen(text);

    return length >= n && memcmp(out + length - n, text, (size_t)n) == 0;
}

/* The lists that can outgrow a message, as full as they get and every string
   at its longest. */
static void test_a_long_list_stops_at_a_whole_row(void) {
    struct viewer_models m = every_model();
    long length;
    int i, k;

    nr.cell_count = NR_SCAN_MAX_FOUND;
    for (i = 0; i < NR_SCAN_MAX_FOUND; i++) {
        for (k = 0; k < NR_FACT_COUNT; k++)
            memset(nr.cell[i].fact[k], '"', sizeof(nr.cell[i].fact[k]) - 1);
        memset(nr.cell[i].blocks.note, '"', sizeof(nr.cell[i].blocks.note) - 1);
        memset(nr.cell[i].operators, '"', sizeof(nr.cell[i].operators) - 1);
    }
    length = viewer_message_build(VIEWER_STREAM_NR_STATE, &m, out, 40000);
    k = count_of("\"entry\":", length);
    check_true("some of the 5G cells", k > 0 && k < NR_SCAN_MAX_FOUND);
    check_true("and the message closes", ends_with("]}}]}", length));

    survey.candidate_count = SURVEY_MAX_PEAKS;
    length = viewer_message_build(VIEWER_STREAM_SURVEY_STATE, &m, out, 60000);
    k = count_of("\"power_dbfs\":", length);
    check_true("some of the survey's candidates",
               k > 0 && k < SURVEY_MAX_PEAKS);
    check_true("and what follows them", ends_with("\"lines\":[]}}", length));
    length = viewer_message_build(VIEWER_STREAM_SURVEY_STATE, &m, out,
                                  sizeof(out));
    check_int("all of them in the room there is",
              count_of("\"power_dbfs\":", length), SURVEY_MAX_PEAKS);
}

/* A row's time is when the session heard it, and the page takes it from
   `now_seconds` for the mark's age: both are since the session began. */
static void test_a_log_counts_from_the_start_of_the_session(void) {
    struct viewer_models m = every_model();
    long length;

    m.began_seconds = 50000.0;
    m.now_seconds = 50012.5;
    adsb.log_count = tetra.log_count = srd.log_count = 1;
    adsb.log[0].time = tetra.log[0].at =
        srd.log[0].entry.at = 50004.0;
    length = viewer_message_build(VIEWER_STREAM_ADSB_STATE, &m, out,
                                  sizeof(out));
    check_int("ADS-B's row", count_of("\"time\":4.000", length), 1);
    check_int("and its clock", count_of("\"now_seconds\":12.500", length), 1);
    length = viewer_message_build(VIEWER_STREAM_TETRA_STATE, &m, out,
                                  sizeof(out));
    check_int("TETRA's row", count_of("\"at\":4.00", length), 1);
    length = viewer_message_build(VIEWER_STREAM_SRD_STATE, &m, out,
                                  sizeof(out));
    check_int("SRD's row", count_of("\"at\":4.00", length), 1);
    check_int("and its clock", count_of("\"now_seconds\":12.500", length), 1);
}

/* Everybody on a tab is sent its streams, and where the receiver is goes only
   to a page that asks: it has a stream of its own and is in no other. */
static void test_the_position_is_in_one_stream(void) {
    struct viewer_models m = every_model();
    int s, held = 0;

    memset(&gps_position, 0, sizeof(gps_position));
    gps_position.known = 1;
    gps_position.latitude = -12.345678;
    gps_position.longitude = 123.456789;
    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        long length = viewer_message_build(s, &m, out, sizeof(out) - 1);

        if (length <= 0 || viewer_stream_info(s)->message_type)
            continue;
        out[length] = '\0';
        if (!strstr((const char *)out, "12.3456") &&
            !strstr((const char *)out, "123.4567"))
            continue;
        held++;
        check_str("only the one named for it holds it",
                  viewer_stream_info(s)->name, "gps_position");
    }
    check_int("and that one does", held, 1);
}

/* A day of it, every figure at its longest. */
static void test_a_day_of_gps_fits(void) {
    struct viewer_models m = every_model();
    int i;

    gps.point_count = GPS_VIEW_POINTS;
    for (i = 0; i < GPS_VIEW_POINTS; i++) {
        struct gps_view_point *p = &gps.points[i];

        p->have_hdop = p->have_crystal = p->have_clock = 1;
        p->age = 86400;
        p->hdop = 99.9;
        p->crystal_low = p->crystal_high = p->correction = -499.99;
        p->clock_low = p->clock_high = -1e11;
    }
    check_true("a day of GPS fits a message",
               viewer_message_build(VIEWER_STREAM_GPS_STATE, &m, out,
                                    sizeof(out)) > 0);
}

/* A name is whatever somebody sent, and comes as text: a page that is handed
   one has nothing to take apart. */
static void test_wifi_names_are_text(void) {
    static const uint8_t markup[] = "\"}<img src=x>\x1b\n\xff";
    struct viewer_models m = every_model();
    long length;
    int s, held = 0;

    memset(&wifi, 0, sizeof(wifi));
    memset(&wifi_log, 0, sizeof(wifi_log));
    wifi.network_count = wifi.device_count = wifi_log.count = 1;
    wifi.device[0].network = -1;
    wifi.device[0].asked_count = 1;
    wifi.network[0].security = wifi_log.row[0].kind = "x";
    wifi_name_text(markup, sizeof(markup) - 1, wifi.network[0].name,
                   sizeof(wifi.network[0].name));
    strcpy(wifi.device[0].asked[0], wifi.network[0].name);
    strcpy(wifi_log.row[0].name, wifi.network[0].name);
    length = viewer_message_build(VIEWER_STREAM_WIFI_STATE, &m, out,
                                  sizeof(out));
    check_int("the quote does not end the string, and the rest is spelt out",
              count_of("\"\\\"}<img src=x>\\\\x1b\\\\x0a\\\\xff\"",
                       length), 2);

    /* Other people's networks are in the two streams of the tab that shows
       them and in no other. */
    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        length = viewer_message_build(s, &m, out, sizeof(out) - 1);
        if (length <= 0 || viewer_stream_info(s)->message_type)
            continue;
        out[length] = '\0';
        if (!strstr((const char *)out, "<img"))
            continue;
        held++;
        check_msg(s == VIEWER_STREAM_WIFI_STATE ||
                      s == VIEWER_STREAM_WIFI_LOG,
                  "%s has a network's name in it\n",
                  viewer_stream_info(s)->name);
    }
    check_int("which both do", held, 2);
}

/* Every table full of the longest names there are. */
static void test_a_position_without_a_height(void) {
    struct viewer_models m = every_model();
    long length;

    memset(&gps_position, 0, sizeof(gps_position));
    gps_position.known = 1;
    length = viewer_message_build(VIEWER_STREAM_GPS_POSITION, &m, out,
                                  sizeof(out) - 1);
    out[length > 0 ? length : 0] = 0;
    check_true("says none",
               strstr((const char *)out, "\"altitude_m\":null") != NULL);
}

/* Known only from what was sent to it. */
static void test_a_network_not_heard_has_no_level(void) {
    struct viewer_models m = every_model();
    const char *said = (const char *)out;
    long length;

    memset(&wifi, 0, sizeof(wifi));
    wifi.network_count = 1;
    wifi.network[0].security = "--";
    wifi.network[0].level_dbfs = -INFINITY;
    length = viewer_message_build(VIEWER_STREAM_WIFI_STATE, &m, out,
                                  sizeof(out) - 1);
    out[length > 0 ? length : 0] = 0;
    check_true("no level", strstr(said, "\"level_dbfs\":null") != NULL);
    check_true("and no infinity", strstr(said, "inf") == NULL);
}

static void test_full_wifi_tables_fit(void) {
    struct viewer_models m = every_model();
    long length;
    int n, k;

    memset(&wifi, 0, sizeof(wifi));
    memset(&wifi_log, 0, sizeof(wifi_log));
    m.began_seconds = 50000.0;
    wifi.network_count = WIFI_NETWORKS_MAX;
    for (n = 0; n < WIFI_NETWORKS_MAX; n++) {
        struct wifi_view_network *net = &wifi.network[n];

        memset(net->address, 'a', sizeof(net->address) - 1);
        memset(net->name, 'n', sizeof(net->name) - 1);
        net->security = "WPA2 and WPA3";
        for (k = 0; k < WIFI_FACT_COUNT; k++)
            strcpy(net->fact[k], "1 to 54 Mb/s");
    }
    wifi.device_count = WIFI_DEVICES_MAX;
    for (n = 0; n < WIFI_DEVICES_MAX; n++) {
        struct wifi_view_device *d = &wifi.device[n];

        memset(d->address, 'd', sizeof(d->address) - 1);
        d->network = n % WIFI_NETWORKS_MAX;
        d->asked_count = WIFI_ASKED_MAX;
        for (k = 0; k < WIFI_ASKED_MAX; k++)
            memset(d->asked[k], 'n', sizeof(d->asked[k]) - 1);
    }
    length = viewer_message_build(VIEWER_STREAM_WIFI_STATE, &m, out,
                                  sizeof(out));
    check_int("every network", count_of("\"facts\":", length),
              WIFI_NETWORKS_MAX);
    k = count_of("\"asked\":", length);
    check_msg(k >= 100, "most of the devices at their longest (%d)\n", k);
    check_true("and the message closes", ends_with("]}]}", length));

    wifi_log.count = WIFI_VIEW_ROWS;
    for (n = 0; n < WIFI_VIEW_ROWS; n++) {
        struct wifi_view_row *row = &wifi_log.row[n];

        row->number = 1000000000u + (unsigned)n;
        row->at = 50004.0;
        row->kind = "block acknowledgement request";
        memset(row->from, 'a', sizeof(row->from) - 1);
        memset(row->to, 'a', sizeof(row->to) - 1);
        memset(row->name, 'n', sizeof(row->name) - 1);
        memset(row->rate, 'r', sizeof(row->rate) - 1);
    }
    length = viewer_message_build(VIEWER_STREAM_WIFI_LOG, &m, out,
                                  sizeof(out));
    check_int("every row of the log", count_of("\"number\":", length),
              WIFI_VIEW_ROWS);
    check_int("timed from the start of the session",
              count_of("\"time\":4.000", length), WIFI_VIEW_ROWS);
}

int main(void) {
    test_every_stream_has_something_behind_it();
    test_a_chart_of_nothing_is_not_sent();
    test_a_count_past_its_array_is_refused();
    test_a_long_list_stops_at_a_whole_row();
    test_a_log_counts_from_the_start_of_the_session();
    test_the_position_is_in_one_stream();
    test_a_day_of_gps_fits();
    test_wifi_names_are_text();
    test_a_position_without_a_height();
    test_a_network_not_heard_has_no_level();
    test_full_wifi_tables_fit();
    return check_report("what each Viewer stream says, and when it is silent");
}
