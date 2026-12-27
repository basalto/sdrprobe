#include "core/band_plan.h"
#include "model/band_plan_view.h"
#include "check.h"

#include <stdio.h>
#include <string.h>

/*
 * The band plan is a table, so most of what can go wrong with it is typing:
 * a transposed digit, an entry that swallows its neighbour, a range written
 * backwards. The structural checks below walk the whole table, so a bad edit
 * fails here rather than quietly shadowing an allocation.
 */

static void check_name(const char *what, double hz, const char *expected) {
    const struct band_plan_entry *entry = band_plan_lookup(hz);
    const char *got = entry ? entry->name : "(none)";
    check_msg(strcmp(got, expected) == 0,
              "%s (%.3f MHz): got \"%s\", expected \"%s\"\n", what, hz / 1e6,
              got, expected);
}

static void check_none(const char *what, double hz) {
    const struct band_plan_entry *entry = band_plan_lookup(hz);
    check_msg(!entry, "%s (%.3f MHz): got \"%s\", expected no entry\n", what,
              hz / 1e6, entry->name);
}

static void test_known_frequencies(void) {
    check_name("FM broadcast", 100100000.0, "FM broadcast");
    check_name("airband", 121500000.0, "VHF airband");
    check_name("ADS-B", 1090000000.0, "Mode S / ADS-B");
    check_name("GSM downlink", 943200000.0, "GSM 900 / LTE B8 downlink");
    check_name("GSM uplink", 890200000.0, "GSM 900 / LTE B8 uplink");
    check_name("DAB", 227360000.0, "VHF band III / DAB+");
    /* The 700 MHz band was cleared for mobile in Portugal in 2020, so UHF
       television stops at 694 rather than at the older 790. */
    check_name("UHF television", 650000000.0, "UHF television");
    check_name("cleared 700 MHz", 763000000.0, "LTE band 28 downlink");
    /* The guard between television and the 700 MHz band is named now rather
       than left blank. It is a real thing -- the APT700 arrangement leaves it
       deliberately empty -- and a survey saying "nothing is allocated here"
       is worth more than one saying "the table does not know". */
    check_name("the 694-703 guard", 700000000.0, "700 MHz guard band");
    check_name("the 700 MHz centre gap", 745000000.0, "700 MHz centre gap");
    check_name("PMR446", 446100000.0, "PMR446");
}

/* A frequency the table says nothing about must come back empty rather than
   attach itself to the nearest neighbour. */
/*
 * The allocations above 1766 MHz, which no RTL-SDR can reach and which
 * therefore had no entries until a wideband device was on the way (ticket 05).
 * Named here so the table cannot lose them quietly.
 */
static void test_above_the_rtl_reach(void) {
    check_name("GSM 1800 downlink", 1842000000.0,
               "GSM 1800 / LTE B3 downlink");
    check_name("DECT", 1890000000.0, "DECT");
    check_name("B1 uplink", 1950000000.0, "UMTS / LTE B1 uplink");
    check_name("B1 downlink", 2140000000.0, "UMTS / LTE B1 downlink");
    check_name("2.4 GHz ISM", 2437000000.0, "2.4 GHz ISM / RLAN");
    check_name("B7 uplink", 2535000000.0, "LTE B7 uplink");
    check_name("B38 unpaired", 2595000000.0, "LTE B38 (TDD)");
    check_name("B7 downlink", 2655000000.0, "LTE B7 downlink");
    check_name("n78", 3600000000.0, "5G NR n78 (TDD)");
    check_name("5 GHz RLAN indoor", 5250000000.0, "5 GHz RLAN (indoor)");
    check_name("5 GHz RLAN DFS", 5600000000.0, "5 GHz RLAN (DFS)");
    check_name("5.8 GHz ISM", 5800000000.0, "5.8 GHz ISM");

    /*
     * The three downlinks that name a decoder are the three lte_dsp.c's
     * E-UTRA table actually holds. A band the EARFCN map does not know must
     * not name the LTE view, and an uplink must never name one at all --
     * there is nothing to decode on an uplink from here.
     */
    const struct band_plan_entry *e;
    e = band_plan_lookup(1842000000.0);
    check_msg(e && e->decoder == BAND_PLAN_LTE, "B3 downlink names LTE\n");
    e = band_plan_lookup(2140000000.0);
    check_msg(e && e->decoder == BAND_PLAN_LTE, "B1 downlink names LTE\n");
    e = band_plan_lookup(2655000000.0);
    check_msg(e && e->decoder == BAND_PLAN_LTE, "B7 downlink names LTE\n");
    e = band_plan_lookup(1950000000.0);
    check_msg(e && e->decoder == BAND_PLAN_NONE,
              "B1 uplink names no decoder\n");
    e = band_plan_lookup(2535000000.0);
    check_msg(e && e->decoder == BAND_PLAN_NONE,
              "B7 uplink names no decoder\n");
    e = band_plan_lookup(3600000000.0);
    check_msg(e && e->decoder == BAND_PLAN_NONE,
              "n78 names no decoder: there is no nr_dsp\n");
    e = band_plan_lookup(2437000000.0);
    check_msg(e && e->decoder == BAND_PLAN_NONE,
              "2.4 GHz ISM names no decoder\n");
}

static void test_gaps(void) {
    check_none("between airband and 2 m", 140000000.0);
    check_none("between GSM up and down", 920000000.0);
    /* Was "above the tuner", which stopped being the reason: the table now
       runs to 5875 MHz and reachability is the profile's business. 2000 MHz
       is a genuine gap -- the 1980-2110 duplex split. */
    check_none("the 2 GHz duplex gap", 2000000000.0);
    check_none("the 1800 MHz duplex gap", 1795000000.0);
    check_none("the 1900-1920 unpaired block", 1910000000.0);
    check_none("between ISM and the 2.6 GHz bands", 2490000000.0);
    check_none("between n78 and 5 GHz RLAN", 4500000000.0);
    check_none("above everything the table knows", 6500000000.0);
    check_none("below everything", 50000.0);
}

/*
 * The entries a decode view can be pointed at.
 *
 * FM used to be asserted as offering *no* decoder, because for a long time
 * there was none -- and that assertion went on being true for a while after
 * there was one, which is exactly the failure it was written to prevent in
 * the other direction.
 */
static void test_decoders(void) {
    const struct band_plan_entry *gsm = band_plan_lookup(943200000.0);
    const struct band_plan_entry *adsb = band_plan_lookup(1090000000.0);
    const struct band_plan_entry *fm = band_plan_lookup(100100000.0);

    check_msg(gsm && gsm->decoder == BAND_PLAN_GSM,
              "GSM 900 downlink does not offer the GSM decoder\n");
    check_msg(adsb && adsb->decoder == BAND_PLAN_ADSB,
              "1090 MHz does not offer the ADS-B decoder\n");
    check_msg(fm && fm->decoder == BAND_PLAN_FM,
              "FM broadcast does not offer the FM decoder\n");
}

static void test_table_is_well_formed(void) {
    int count = band_plan_entry_count();
    const struct band_plan_entry *previous = NULL;

    check_msg(count >= 10, "band plan has only %d entries\n", count);
    for (int i = 0; i < count; i++) {
        const struct band_plan_entry *entry = band_plan_entry_at(i);
        check_msg(entry->name && entry->name[0], "entry %d has no name\n", i);
        if (!entry->name || !entry->name[0])
            continue;
        check_msg(entry->lower_hz < entry->upper_hz,
                  "%s: range is not ascending\n", entry->name);
        check_msg(!previous || entry->lower_hz >= previous->upper_hz,
                  "%s overlaps %s\n", entry->name, previous->name);
        /* Every entry must be findable at its own midpoint: the check that
           catches an entry shadowed by a wider one written earlier. */
        double middle = (entry->lower_hz + entry->upper_hz) / 2.0;
        const struct band_plan_entry *found = band_plan_lookup(middle);
        check_msg(found == entry, "%s is not reachable at its own midpoint\n",
                  entry->name);
        previous = entry;
    }
    check_msg(!band_plan_entry_at(-1) && !band_plan_entry_at(count),
              "band_plan_entry_at accepted an out-of-range index\n");
}


/*
 * Every decoder an allocation names is one this program has.
 *
 * The table points a reader at somewhere to go next, and a row naming a view
 * that does not exist is worse than a row naming none -- it offers a button
 * that cannot work. It is also the other way round: FM broadcast sat here
 * with BAND_PLAN_NONE for as long as there was no FM view, and went on
 * saying so after there was, so the survey could find a station, name it, and
 * offer nothing.
 */
static void test_the_decoders_are_ones_we_have(void) {
    int i, count = band_plan_entry_count();
    int named[BAND_PLAN_DECODER_COUNT];
    int d;

    for (d = 0; d < BAND_PLAN_DECODER_COUNT; d++)
        named[d] = 0;
    for (i = 0; i < count; i++) {
        const struct band_plan_entry *entry = band_plan_entry_at(i);
        check_msg(entry->decoder >= 0 &&
                  entry->decoder < BAND_PLAN_DECODER_COUNT,
                  "'%s' names decoder %d, which is not one of them\n",
                  entry->name, (int)entry->decoder);
        if (entry->decoder >= 0 && entry->decoder < BAND_PLAN_DECODER_COUNT)
            named[entry->decoder]++;
    }
    /* And every decoder this program has is reachable from somewhere in the
       band plan, or the survey can never offer it. */
    check_true("some allocation points at GSM", named[BAND_PLAN_GSM] > 0);
    check_true("and at ADS-B", named[BAND_PLAN_ADSB] > 0);
    check_true("and at LTE", named[BAND_PLAN_LTE] > 0);
    check_true("and at FM", named[BAND_PLAN_FM] > 0);
}

/* The frequencies this program is actually pointed at land on the right one. */
static void test_where_the_decoders_are(void) {
    struct { double hz; enum band_plan_decoder want; const char *what; } cases[] = {
        {   94400000.0, BAND_PLAN_FM,   "a band II station" },
        {   89500000.0, BAND_PLAN_FM,   "another" },
        {  107900000.0, BAND_PLAN_FM,   "the top of the band" },
        {   87400000.0, BAND_PLAN_NONE, "just below it" },
        {  108100000.0, BAND_PLAN_NONE, "just above it" },
        {  948400000.0, BAND_PLAN_GSM,  "a GSM downlink" },
        { 1090000000.0, BAND_PLAN_ADSB, "Mode S" },
        {  806000000.0, BAND_PLAN_LTE,  "an LTE band 20 carrier" }
    };
    unsigned c;

    for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        const struct band_plan_entry *entry = band_plan_lookup(cases[c].hz);
        enum band_plan_decoder got = entry ? entry->decoder : BAND_PLAN_NONE;
        check_msg(got == cases[c].want,
                  "%s at %.3f MHz maps to decoder %d, expected %d\n",
                  cases[c].what, cases[c].hz / 1e6, (int)got,
                  (int)cases[c].want);
    }
}


/*
 * Where Inspect sends a reader, and that it sends them somewhere for every
 * technology this program has.
 *
 * The click handler used to name GSM and ADS-B and fall off the end for the
 * other two, so an LTE carrier offered no button and an FM station offered
 * none -- and nothing could see a case was simply missing, because a missing
 * case is not a wrong value. Here it is a table, and a decoder with no label
 * is a decoder Inspect cannot reach.
 */
static void test_inspect_reaches_every_decoder(void) {
    check_str("GSM", band_plan_inspect_label(BAND_PLAN_GSM),
              "Inspect in Decode > GSM");
    check_str("ADS-B", band_plan_inspect_label(BAND_PLAN_ADSB),
              "Inspect in Decode > ADS-B");
    check_str("LTE", band_plan_inspect_label(BAND_PLAN_LTE),
              "Inspect in Decode > LTE");
    check_str("FM, which listens rather than inspects",
              band_plan_inspect_label(BAND_PLAN_FM), "Listen in Decode > FM");
    check_true("an allocation with no decoder offers nothing",
               band_plan_inspect_label(BAND_PLAN_NONE) == NULL);
    check_true("and so cannot be inspected",
               !band_plan_can_inspect(BAND_PLAN_NONE));

    /*
     * The property: every decoder the band plan can name is one Inspect can
     * reach. Adding a technology to the enum and forgetting this table is
     * exactly how the last two were missed.
     */
    {
        int d, unreachable = 0;
        for (d = 1; d < BAND_PLAN_DECODER_COUNT; d++)
            if (!band_plan_can_inspect((enum band_plan_decoder)d))
                unreachable++;
        check_int("every decoder has somewhere to go", unreachable, 0);
    }
}


/*
 * The channel rasters, and the coupling that makes a second table safe.
 *
 * `.scratch/reading-origin/issues/02-*`. The rasters live in their own list
 * rather than as two more fields on every one of eighty curated rows -- so
 * the four or five that matter are one glance rather than lost among
 * seventy-five pairs of zeroes -- and the price of that is a key that can
 * drift from the table it names. These are the assertions that stop it.
 */
static void test_the_channel_rasters(void) {
    int i;

    check_true("there is at least one raster", band_plan_raster_count() > 0);
    check_true("and out of range is NULL",
               band_plan_raster_at(-1) == NULL &&
                   band_plan_raster_at(band_plan_raster_count()) == NULL);

    for (i = 0; i < band_plan_raster_count(); i++) {
        const struct band_plan_raster *r = band_plan_raster_at(i);
        const struct band_plan_entry *entry;

        check_true("a raster has a spacing", r->raster_hz > 0.0);
        check_true("and a base", r->base_hz > 0.0);

        /* The key: every raster names a real allocation by its exact lower
           edge. An allocation whose edges move without its raster following
           would silently grid the wrong band. */
        entry = band_plan_lookup(r->lower_hz + 1.0);
        check_msg(entry != NULL, "raster %d names no allocation\n", i);
        if (!entry)
            continue;
        check_msg(entry->lower_hz == r->lower_hz,
                  "raster %d is keyed to %.0f but the allocation starts at "
                  "%.0f\n", i, r->lower_hz, entry->lower_hz);

        /*
         * **Only allocations with no decoder may carry one**, which is the
         * whole scope decision. An allocation with a decoder can be asked
         * directly -- gsm_arfcn_hz() and fm_scan.h own those grids -- and a
         * second statement here would be a table that can disagree with the
         * module that decodes it.
         */
        check_msg(entry->decoder == BAND_PLAN_NONE,
                  "raster %d is on %s, which has a decoder\n", i,
                  entry->name);

        /* The base is at or below the allocation, or every channel in it is
           half a step out -- the failure that reads as unexplained
           everywhere. */
        check_msg(r->base_hz >= entry->lower_hz - r->raster_hz &&
                      r->base_hz <= entry->upper_hz,
                  "raster %d's base %.0f is outside %s\n", i, r->base_hz,
                  entry->name);

        /* And coarse enough to be resolved at a confirmation pass's bin,
           977 Hz at 2 MS/s -- a finer grid names channels by rounding. */
        check_msg(r->raster_hz > 2.0 * 977.0,
                  "raster %d's %.1f Hz spacing cannot be resolved\n", i,
                  r->raster_hz);
    }
}

/* The lookup, on the one allocation that has a grid. */
static void test_the_airband_channels(void) {
    check_close("118.000 MHz is a channel", band_plan_channel_hz(118000000.0),
                118000000.0, 1.0);
    /* 25 kHz channels are on the 8.33 kHz grid, because 25000 is exactly
       three steps of 25000/3. */
    check_close("121.500 MHz is one too", band_plan_channel_hz(121500000.0),
                121500000.0, 1.0);
    /* And the one this site has measured. */
    check_close("132.066667 is the channel near 132.0667",
                band_plan_channel_hz(132066000.0), 132066666.7, 0.5);
    /* Outside any rastered allocation, and outside the table entirely. */
    check_close("band II has no raster here",
                band_plan_channel_hz(94400000.0), 0.0, 1e-9);
    check_close("and nowhere the table knows nothing about",
                band_plan_channel_hz(1.0), 0.0, 1e-9);
}

int main(void) {
    test_the_channel_rasters();
    test_the_airband_channels();
    test_above_the_rtl_reach();
    test_known_frequencies();
    test_gaps();
    test_decoders();
    test_table_is_well_formed();

    test_the_decoders_are_ones_we_have();
    test_where_the_decoders_are();
    test_inspect_reaches_every_decoder();

    return check_report("band plan");
}
