#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/stat.h>
#include <time.h>

#include "tech/adsb_dsp.h"
#include "runtime/app.h"
#include "runtime/block_loop.h"
#include "core/capture_sidecar.h"
#include "runtime/debug_log.h"
#include "core/device_profile.h"
#include "tech/gsm_dsp.h"
#include "tech/lte_chain_analysis.h"
#include "tech/lte_confirm.h"
#include "tech/lte_findings.h"
#include "tech/lte_stats.h"
#include "runtime/options.h"
#include "runtime/runtime.h"
#include "core/sdr_dsp.h"
#include "tech/tetra_dsp.h"
#include "tech/tetra_sync.h"
#include "runtime/version.h"
#include "server/viewer_session.h"

/*
 * The two kinds of run, `headless` and `web`, once the source is open.
 *
 * `run_headless()` is the one entry point; `main()` is in `app_main.c`.
 */

/* Enumeration is the backend's: UHD enumerates by device args, not by index
   (device_backend.h). */
int list_devices(void) {
    device_backend_rtlsdr_list();
    /* And whatever SoapySDR sees -- a USRP/B210 and the like. Silent in a
       build without SoapySDR, so this line changes nothing there. */
    device_backend_soapy_list();
    return 0;
}


/* Print what one block's worth of decoding produced. The views keep the same
   results on screen; this is the same data as lines, so a capture can be
   checked from a script without a display or a person. */
/*
 * What the cell is saying, when this SCH is the one a broadcast block follows.
 *
 * The BCCH occupies frames 2 to 5 of the 51-multiframe, so only the SCH at
 * frame 1 is followed by one -- one in five of them. The other four are
 * followed by paging and access grants, which this does not read.
 */
static void print_broadcast(struct app *app, const struct gsm_sch_result *sch)
{
    float soft[GSM_BCCH_BURSTS * GSM_BURST_DATA_BITS];
    float bursts[GSM_BCCH_BURSTS][GSM_BURST_DATA_BITS];
    float coded[GSM_BCCH_CODED_BITS];
    struct gsm_bcch_block block;
    struct gsm_si si;
    const struct gsm_arfcn_list *list;

    if (sch->frame_number % 51 != 1)
        return;
    memset(soft, 0, sizeof(soft));
    if (gsm_normal_bursts(app->frame.i_samples, app->frame.q_samples, app->frame.pair_count,
                          (double)app->applied.sample_rate_hz, sch,
                          GSM_BCCH_BURSTS, soft) < GSM_BCCH_BURSTS)
        return; /* the block ran past the end of this sample block */
    for (int b = 0; b < GSM_BCCH_BURSTS; b++)
        memcpy(bursts[b], &soft[b * GSM_BURST_DATA_BITS], sizeof(bursts[b]));
    gsm_bcch_deinterleave((const float (*)[GSM_BURST_DATA_BITS])bursts, coded);
    if (!gsm_bcch_decode_block(coded, &block))
        return; /* the Fire code refused it, so it is not a message */
    if (!gsm_si_parse(block.octets, &si))
        return; /* a broadcast this does not read */

    printf("BCCH %s", gsm_si_type_name(si.type));
    if (si.have_lai)
        printf("  MCC %d MNC %0*d  LAC %d", si.mcc, si.mnc_digits, si.mnc,
               si.lac);
    if (si.have_cell_id)
        printf("  CI %d", si.cell_id);
    /* A message has one list or the other, never both. */
    list = si.channels.count ? &si.channels : &si.neighbours;
    if (list->count)
        printf("  ARFCN");
    for (int i = 0; i < list->count; i++)
        printf(" %d", list->arfcn[i]);
    printf("\n");
}

/* Every operator a cell names, a word each. */
static void print_plmns(const struct lte_sib1_message *said)
{
    for (int n = 0; n < said->plmn_count; n++)
        printf(" %s-%s", said->plmn[n].mcc, said->plmn[n].mnc);
}

/* Whose cell it is, or why that could not be read. Once a cell: the message
   does not change, and it is read once. */
static void print_sib1(const struct app *app)
{
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);
    const struct lte_sib1_message *said = &cell->message;
    char why[160], who[160];

    if (cell->outcome != LTE_SIB1_ANSWERED) {
        lte_sib1_session_status(&app->lte.sib1, why, sizeof(why));
        printf("SIB1  not read. %s\n", why);
        return;
    }
    lte_sib1_operators(said, "MCC ", " MNC ", who, sizeof(who));
    printf("SIB1  %s  TAC %d  cell identity %u  band %d  %s\n", who,
           said->tracking_area, said->cell_identity, said->band,
           said->barred ? "barred" : "not barred");
}

/* Its other blocks, a message to a group: "2,3,5 every 80 ms". */
static void print_lte_blocks(const struct si_schedule *s)
{
    int i, message = 0;

    if (!s->read) {
        printf("SI    the list of the other blocks did not read\n");
        return;
    }
    printf("SI    SIB ");
    for (i = 0; i < s->count; i++) {
        const struct si_block *b = &s->block[i];

        if (message == b->message)
            printf(",");
        else if (message)
            printf(" every %d ms, ", s->block[i - 1].period_ms);
        printf("%d%.1s", b->type, b->letter ? &b->letter : "");
        message = b->message;
    }
    printf(" every %d ms; all broadcast%s\n", s->block[i - 1].period_ms,
           s->more ? "; the list goes on, unread" : "");
}

/* And about 5G, once SIB2 and SIB24 have had their time. */
static void print_lte_nr(const struct app *app)
{
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);
    const char *none = lte_nr_no_list(&cell->nr);
    char offer[160];
    int i;

    print_lte_blocks(&cell->message.schedule);
    lte_nr_offer(&cell->nr, &cell->message, offer, sizeof(offer));
    printf("5G    %s; frequencies: %s", offer, none);
    for (i = 0; !none[0] && i < cell->nr.sib24.count; i++) {
        char label[48];

        lte_nr_label(&cell->nr.sib24.frequency[i], label, sizeof(label));
        printf("%s%s", i ? "; " : "", label);
    }
    printf("\n");
}

/* The run ended while SIB2 or SIB24 was still to come. SIB1 has the list. */
static void print_lte_unfinished(struct app *app)
{
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);

    if (!cell || cell->outcome != LTE_SIB1_ANSWERED ||
        !lte_sib1_cell_open(cell))
        return;
    lte_sib1_session_refused(&app->lte.sib1);
    print_lte_nr(app);
}

/* The same in words for a script: the two states, then 1 or 0 for each operator
   in turn, then the frequencies. */
static void print_nr_words(const struct lte_says_nr *nr, int operators)
{
    int i;

    printf(" sib2 %s", lte_si_state_name(nr->offer_state));
    if (nr->offer_state == LTE_SI_READ) {
        printf(" offered");
        for (i = 0; i < operators; i++)
            printf(" %d", i < nr->sib2.count && nr->sib2.nr_offered[i]);
    }
    printf(" sib24 %s", lte_si_state_name(nr->list_state));
    if (nr->list_state == LTE_SI_READ)
        for (i = 0; i < nr->sib24.count; i++)
            printf(" %.0f/%d/%d", nr->sib24.frequency[i].hz,
                   nr->sib24.frequency[i].band,
                   nr->sib24.frequency[i].spacing_khz);
}

/* Each block with its period in ms, and "asked" for one that is sent only then:
   "2/80 3/80 9/160/asked". It ends in "unread" when the list did not read, and
   in "more" when it goes on past what did. */
static void print_block_words(const struct si_schedule *s)
{
    int i;

    printf(" blocks");
    for (i = 0; i < s->count; i++)
        printf(" %d%.1s/%d%s", s->block[i].type,
               s->block[i].letter ? &s->block[i].letter : "",
               s->block[i].period_ms, s->block[i].on_demand ? "/asked" : "");
    if (!s->read || s->more)
        printf(s->read ? " more" : " unread");
}

/* And for --lte-scan, under each cell. Its tracking area and cell identity are
   left out: they name a mast, and a list of a band's gets pasted. */
static void print_scan_sib1(const struct lte_found_cell *found)
{
    printf("sib1 %u %d %s", found->earfcn, found->pci,
           lte_whose_name(found->whose));
    if (found->whose == LTE_WHOSE_READ) {
        printf(" band %d operator", found->sib1.band);
        print_plmns(&found->sib1);
    }
    printf("\n");
    if (found->whose != LTE_WHOSE_READ)
        return;
    printf("si %u %d", found->earfcn, found->pci);
    print_nr_words(&found->nr, found->sib1.plmn_count);
    print_block_words(&found->sib1.schedule);
    printf("\n");
}

/* The same for --lte-chain, a field to a word. */
static void print_chain_nr(const struct app *app)
{
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);

    printf("lte-chain-si pci %d seconds %.3f", cell->cell.pci, cell->seconds);
    print_nr_words(&cell->nr, cell->message.plmn_count);
    print_block_words(&cell->message.schedule);
    printf("\n");
    fflush(stdout);
}

static void print_chain_sib1(const struct app *app)
{
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);
    const struct lte_sib1_message *said = &cell->message;
    int n;

    printf("lte-chain-sib1 pci %d %s rate_hz %u blocks %llu bad_parity %llu "
           "seconds %.3f", cell->cell.pci, lte_sib1_outcome_name(cell->outcome),
           cell->rate_needed_hz, (unsigned long long)cell->blocks_tried,
           (unsigned long long)cell->parity_failures, cell->seconds);
    if (cell->outcome == LTE_SIB1_ANSWERED) {
        for (n = 0; n < said->plmn_count; n++)
            printf(" plmn %s-%s", said->plmn[n].mcc, said->plmn[n].mnc);
        printf(" tac %d cell_identity %u band %d barred %d",
               said->tracking_area, said->cell_identity, said->band,
               said->barred);
    }
    printf("\n");
    fflush(stdout);
}

static void print_chain_settled(const struct app *app, int settled)
{
    if (settled & LTE_SETTLED_SIB1)
        print_chain_sib1(app);
    if (settled & LTE_SETTLED_NR)
        print_chain_nr(app);
}

/* The carrier's other cells, each once for as long as the tuning stands. */
static void print_other_cells(struct app *app)
{
    const struct lte_session *s = &app->lte.session;
    int i;

    if (app->lte.announced_here_hz != s->carrier_hz) {
        memset(app->lte.announced_here, 0, sizeof(app->lte.announced_here));
        app->lte.announced_here_hz = s->carrier_hz;
    }
    for (i = 0; i < s->carrier_count; i++) {
        const struct lte_carrier_cell *c = &s->carrier[i];

        if (c->pci == s->cell.pci || app->lte.announced_here[c->pci])
            continue;
        app->lte.announced_here[c->pci] = 1;
        printf("LTE  also cell %d here  PSS %.2f  SSS %.2f\n", c->pci,
               (double)c->cell.pss_correlation,
               (double)c->cell.sss_correlation);
    }
}

/*
 * What an LTE block yielded, printed only when it says something new.
 *
 * A cell is announced once and then only when it changes, because the search
 * finds the same one in every block and a line per block would bury the
 * message. The message itself is printed whenever it decodes: its frame number
 * advances, so consecutive lines are the cell's clock ticking rather than
 * repetition.
 */
static void print_lte(struct app *app, double now)
{
    uint64_t cells_before = app->lte.session.cells_found;
    uint64_t confirmed_before = app->lte.session.mibs_confirmed;
    const struct lte_cell *cell = &app->lte.session.cell;
    const struct lte_mib *mib = &app->lte.session.mib;
    int settled;

    settled = update_lte(app, now);

    if (app->lte.session.cells_found > cells_before &&
        cell->pci != app->lte.announced_pci) {
        printf("LTE  cell %d (N_ID_1 %d, N_ID_2 %d)  %s CP"
               "  offset %+.1f kHz (%+d subcarriers)  PSS %.2f  SSS %.2f\n",
               cell->pci, cell->n_id_1, cell->n_id_2,
               cell->extended_cp ? "extended" : "normal",
               cell->frequency_offset_hz / 1e3, cell->integer_offset,
               (double)cell->pss_correlation, (double)cell->sss_correlation);
        app->lte.announced_pci = cell->pci;
    }
    /* Only a message that repeated counts, so this prints at most once per
       cell rather than once per lucky parity. */
    if (app->lte.session.mibs_confirmed > confirmed_before)
        printf("MIB  %d blocks (%.2f MHz)  PHICH %s %s  SFN %d"
               "  %d antenna port%s\n",
               mib->bandwidth_prb,
               lte_mib_occupied_hz(mib->bandwidth_prb) / 1e6,
               mib->phich_extended ? "extended" : "normal",
               lte_phich_resource_name(mib->phich_resource_sixths),
               mib->system_frame_number, mib->antenna_ports,
               mib->antenna_ports == 1 ? "" : "s");
    print_other_cells(app);
    if (settled & LTE_SETTLED_SIB1)
        print_sib1(app);
    if (settled & LTE_SETTLED_NR)
        print_lte_nr(app);
}

/*
 * TETRA: one block of samples to whatever the network says about itself.
 *
 * Stateless per block, unlike the other decoders here, because a TETRA
 * downlink is continuous and every block carries several synchronization
 * bursts -- this base station sends one in every timeslot, about seventy a
 * second. There is nothing to accumulate across blocks and nothing to lose
 * lock on.
 *
 * One line per identity rather than one per burst. The identity repeats
 * seventy times a second and is the same every time; what a reader wants is
 * the network, and how many bursts stood behind it.
 */
/*
 * One block of TETRA, printed.
 *
 * This was a second copy of the whole chain -- coarse offset, filter,
 * demodulate, walk the symbols, decode, pull the fields -- differing from the
 * view's only in spelling: it unrolled four bit loops where the view called a
 * `field()` helper. Both are transcriptions from ETSI EN 300 392-2 and either
 * could have been corrected without the other. Now this is an adapter that
 * prints what a session read.
 */
static void print_tetra(struct app *app, double now)
{
    struct tetra_session_event event;
    struct tetra_session *t = &app->tetra.session;

    (void)now;
    tetra_session_feed(t, app->frame.i_samples, app->frame.q_samples, app->frame.pair_count,
                       (double)app->applied.sample_rate_hz, &event);

    if (event.rate_unsupported) {
        static int complained;
        if (!complained++)
            fprintf(stderr, "TETRA needs a sample rate that is a whole "
                            "multiple of %.0f S/s; %u is not.\n",
                    TETRA_WORK_RATE_HZ, app->applied.sample_rate_hz);
        return;
    }
    if (!event.demodulated)
        return;

    if (t->blocks == 0) {
        printf("TETRA  lock %.2f  %d burst(s), none with the parity "
               "checking\n", (double)t->lock, t->bursts);
        fflush(stdout);
        return;
    }
    /* Only when the network moved: a base station here sends a
       synchronisation burst in every timeslot, about seventy a second, and
       printing each would bury the one line that says something. */
    if (event.identity_changed) {
        printf("TETRA  MCC %d  MNC %d  colour %d%s%d  "
               "(%d burst(s), %d block(s), %d broadcast)\n",
               t->mcc, t->mnc, t->colour, t->la >= 0 ? "  LA " : "  LA unread",
               t->la >= 0 ? t->la : 0, t->bursts, t->blocks, t->broadcast);
        fflush(stdout);
    }
}

static void print_new_decodes(struct app *app, double now,
                              enum decode_kind decoder)
{
    if (decoder == DECODE_TETRA) {
        print_tetra(app, now);
        return;
    }
    if (decoder == DECODE_SRD) {
        struct srd_session_event event;
        double sample_rate = (double)app->applied.sample_rate_hz;
        float full_scale = app->device.full_scale > 0.0f ? app->device.full_scale : 127.5f;

        srd_session_feed(&app->srd.session, app->frame.i_samples, app->frame.q_samples,
                         app->frame.pair_count, sample_rate, full_scale,
                         app->srd.polarity, now, &event);

        for (int i = 0; i < event.undecoded_count; i++) {
            struct srd_session_undecoded_event *ue = &event.undecoded[i];

            /*
             * The kind is the session's, not this adapter's. It used to call
             * every 2-FSK burst a WAKEUP and print "preamble 0 chips" for one
             * that had no chip period at all, while the screen called the same
             * event UNDECODED.
             */
            if (ue->kind == SRD_FRAME_FSK_DETECTED) {
                printf("SRD  2FSK    WAKEUP   %6.1fs  %+.1f kHz  preamble %zu chips (%.0fus)  ",
                       ue->at, ue->carrier_hz / 1e3, ue->chip_count, ue->chip_us);
                uint8_t packed[8] = {0};
                size_t pb = srd_pack_bits(ue->raw_chips, ue->chip_count > 64 ? 64 : ue->chip_count, packed, 8);
                for (size_t b = 0; b < pb; b++)
                    printf("%02X ", packed[b]);
                printf("\n");
            } else {
                printf("SRD  %s  UNDECODED  %6.1fs  %+.1f kHz  "
                       "detected burst (no frame)\n",
                       ue->modulation == SRD_MOD_FSK2 ? "2FSK" : "OOK ",
                       ue->at, ue->carrier_hz / 1e3);
            }
        }

        for (int i = 0; i < event.frame_count; i++) {
            struct srd_session_frame_event *fe = &event.frames[i];
            const struct srd_frame *f = &fe->frame;
            enum srd_device_type device =
                srd_device_type_of(f->kind, f->bytes, f->byte_count);

            printf("SRD  %s  %s  %6.1fs  %+.1f kHz  %-14s  ",
                   f->modulation == SRD_MOD_FSK2 ? "2FSK" : "OOK ",
                   f->kind == SRD_FRAME_FULL ? "FULL   " :
                   f->kind == SRD_FRAME_REPEAT ? "REPEAT " : "GENERIC",
                   fe->at, fe->carrier_hz / 1e3,
                   srd_device_type_name(device));
            /* The prefix test lives in srd_frame.c; this asks it rather than
               spelling it out a third time. */
            if (device == SRD_DEVICE_REMOTE_FSK) {
                uint32_t id = ((uint32_t)f->bytes[4] << 24) |
                              ((uint32_t)f->bytes[5] << 16) |
                              ((uint32_t)f->bytes[6] << 8) |
                              (uint32_t)f->bytes[7];
                uint16_t seq = ((uint16_t)f->bytes[8] << 8) | f->bytes[9];
                uint8_t flags = f->bytes[3];
                printf("id %08X seq %04X flg %02X  ", id, seq, flags);
            }
            for (size_t b = 0; b < f->byte_count; b++)
                printf("%02X ", f->bytes[b]);
            printf("\n");
        }
        fflush(stdout);
        return;
    }
    if (decoder == DECODE_LTE) {
        print_lte(app, now);
        fflush(stdout);
        return;
    }
    if (decoder == DECODE_FM) {
        /*
         * One line whenever the station's account of itself changes, rather
         * than one per block: FM is continuous and a block adds a couple of
         * groups, so per-block output would be four hundred lines saying the
         * same thing. What changes is worth printing; what repeats is not.
         */
        static uint16_t announced_pi;
        static int announced_valid;
        static char announced_ps[9];
        const struct rds_station *s = &app->fm.session.station;

        update_fm(app, now);
        if (s->pi_valid && (!announced_valid || s->pi != announced_pi)) {
            printf("FM   station 0x%04X  %.3f MHz\n", s->pi,
                   app->applied.frequency_hz / 1e6);
            announced_pi = s->pi;
            announced_valid = 1;
            announced_ps[0] = '\0';
        }
        {
            static char announced_rt[65];
            if (s->rt_valid && strcmp(s->rt, announced_rt) != 0) {
                printf("RT   \"%s\"\n", s->rt);
                snprintf(announced_rt, sizeof(announced_rt), "%s", s->rt);
            }
        }
        if (s->ps_valid && strcmp(s->ps, announced_ps) != 0) {
            printf("RDS  \"%s\"  %s, %s  identification 0x%04X "
                   "(%d agreeing)\n", s->ps,
                   rds_pty_name(s->pty) ? rds_pty_name(s->pty) : "?",
                   rds_traffic_name(s->tp, s->ta), s->pi, s->pi_repeats);
            snprintf(announced_ps, sizeof(announced_ps), "%s", s->ps);
        }
        fflush(stdout);
        return;
    }
    if (decoder == DECODE_GSM) {
        int had = app->gsm.session.sch_valid;
        double before = app->gsm.session.sch_time;
        update_gsm_sch(app, now);
        if (!app->gsm.session.sch_valid || (had && app->gsm.session.sch_time == before))
            return;
        const struct gsm_sch_result *sch = &app->gsm.session.sch;
        printf("SCH  BSIC %d (NCC %d, BCC %d)  frame %d (T1/T2/T3 %d/%d/%d)"
               "  match %.2f%s\n",
               sch->bsic, sch->ncc, sch->bcc, sch->frame_number, sch->t1,
               sch->t2, sch->t3, (double)sch->confidence,
               app->gsm.session.continuity.implausible ? "  [T1 JUMPED]" : "");
        print_broadcast(app, sch);
    } else {
        int before = app->adsb.log_count;
        uint64_t frames = app->adsb.session.frames_total;
        update_adsb(app, now);
        int added = (int)(app->adsb.session.frames_total - frames);
        if (added <= 0)
            return;
        (void)before;
        /* The log is newest-first, so walk the new rows back to front to
           print them in the order they arrived. */
        for (int i = added - 1; i >= 0; i--) {
            const struct adsb_log_entry *e = &app->adsb.log[i];
            printf("%s  %s  %-3s  %-42s  %s\n", e->stamp, e->icao, e->label,
                   e->detail, e->raw);
        }
    }
    fflush(stdout);
}

/* An integer as text, for one printf field that takes either an ARFCN or an
   EARFCN. Two %d fields would mean two format strings for one line. */
static const char *int_text(int value) {
    static char buffer[16];

    snprintf(buffer, sizeof(buffer), "%d", value);
    return buffer;
}

/* One residual, and the end of a calibration: one spelling for every source. */
static void print_measure(const struct calibration_tracker *t,
                          double observed_ppm, float quality) {
    printf("cal-measure %d observed_ppm %.2f centre_ppm %.2f "
           "sem_ppm %.2f spread_ppm %.2f source %s quality %.2f\n",
           t->measurements, observed_ppm, t->recent_center, t->recent_sem,
           t->recent_spread, calibration_source_name(t->source),
           (double)quality);
    fflush(stdout);
}

static void print_calibrate_result(const struct calibration_tracker *t,
                                   int locked, double suggested_ppm,
                                   const char *reason) {
    printf("calibrate-result locked %d measurements %d centre_ppm %.2f "
           "sem_ppm %.2f spread_ppm %.2f suggested_ppm %g reason %s\n",
           locked, t->measurements, t->recent_center, t->recent_sem,
           t->recent_spread, suggested_ppm, reason);
    fflush(stdout);
}

static int samples_stopped(enum block_loop_end end) {
    return end == BLOCK_LOOP_FAILED || end == BLOCK_LOOP_ENDED;
}

/* What a run exits with, once its report is out. */
static int finish_run(struct app *app, int failed) {
    return stop_acquisition(app) < 0 || failed ? -1 : 0;
}

struct gps_run {
    double began, limit;
    int reported;
    char said[sizeof(((struct app *)0)->cal.status)];
};

static enum block_next gps_step(struct app *app, const struct block_turn *turn,
                                void *run) {
    struct gps_run *g = run;
    const struct calibration_tracker *t = &app->cal.track;

    update_calibration_measurement(app);
    if (t->measurements < g->reported)
        g->reported = 0;            /* the fix was lost: a new run */
    if (t->measurements != g->reported) {
        g->reported = t->measurements;
        print_measure(t, calibration_tracker_latest(t),
                      app->cal.reference_quality);
    } else if (!g->reported && strcmp(g->said, app->cal.status) != 0) {
        snprintf(g->said, sizeof(g->said), "%s", app->cal.status);
        printf("calibrate %s\n", g->said);
        fflush(stdout);
    }
    return t->stable || turn->now - g->began >= g->limit ? BLOCK_DONE
                                                         : BLOCK_WAIT;
}

/*
 * `--calibrate gps`: the Calibration tab's own measurement, printed. Not one of
 * `startup_session`'s, which are walks across a band; this tunes nothing.
 */
static int calibrate_on_gps(struct app *app) {
    const struct calibration_tracker *t = &app->cal.track;
    struct gps_run run = { 0 };
    enum block_loop_end end;
    const char *why;

    run.limit = app->options.calibrate_seconds > 0.0
                    ? app->options.calibrate_seconds : 90.0;
    run.began = monotonic_seconds();
    if (calibration_measure_on(app, CALIBRATE_ON_GPS, 0) < 0) {
        fprintf(stderr, "%s\n", app->cal.status);
        return finish_run(app, 1);
    }
    printf("calibrate technology gps applied_ppm %g\n", app->applied.ppm);
    end = block_loop(app, 0, gps_step, &run);
    why = calibration_gate_unmet(monotonic_seconds() - app->cal.started_at,
                                 t->measurements, t->recent_count,
                                 t->recent_sem, t->source,
                                 app->cal.reference_quality);
    print_calibrate_result(t, t->stable, app->cal.suggested_ppm,
                           t->stable              ? "locked"
                           : samples_stopped(end) ? startup_reason_name(
                                        STARTUP_REASON_NO_SAMPLES)
                           : why                  ? why
                                                  : "stopped");
    return finish_run(app, samples_stopped(end));
}

/* The operators a 5G cell names. Its tracking area and identity are left out:
   they name a mast, and this output gets pasted. */
static void print_nr_sib1(const struct nr_found_cell *found) {
    const struct nr_sib1_message *sib1 = &found->sib1;
    int k;

    printf("sib1 %d %d %s looks %d", found->gscn, found->cell.pci,
           nr_sib1_standing_name(nr_scan_sib1_standing(found)),
           found->sib1_looks);
    if (sib1->plmn_count)
        printf(" band %d operator", sib1->band);
    for (k = 0; k < sib1->plmn_count; k++)
        printf(" %s-%s", sib1->plmn[k].mcc, sib1->plmn[k].mnc);
    printf("\n");
    if (sib1->plmn_count) {
        printf("si %d %d", found->gscn, found->cell.pci);
        print_block_words(&sib1->schedule);
        printf("\n");
    }
}

static enum block_next nr_step(struct app *app, const struct block_turn *turn,
                               void *run) {
    (void)run;
    if (!nr_scan_running(app))
        return BLOCK_DONE;
    /* The end of a capture is the scan's to call: the ring has looks in it
       still. */
    return nr_scan_step(app, turn->ended) || turn->ended ? BLOCK_AGAIN
                                                         : BLOCK_WAIT;
}

/* `--nr-scan`: the walk, then what it found. Takes the worker running. */
static int nr_scan_report(struct app *app) {
    const struct nr_band *band = nr_band_for_number(app->options.nr_scan_band);
    const struct nr_band_scan *scan = &app->nr.scan;
    const struct nr_scan_list *list = &scan->list;
    enum block_loop_end end = BLOCK_LOOP_DONE;
    int i;

    if (nr_scan_begin(app, band) == 0) {
        fprintf(stderr, "Scanning 5G band %d: %d tunings.\n", band->band,
                scan->tunings);
        /* Unprocessed: the scan reads the ring. */
        end = block_loop(app, 0, nr_step, NULL);
        nr_scan_stop(app);
    }
    if (end == BLOCK_LOOP_STOPPED)
        fprintf(stderr, "Stopped before the end.\n");
    if (scan->problem[0])
        fprintf(stderr, "%s\n", scan->problem);
    if (scan->looks) {
        /* unasked: the scan ended before it could be asked about again. */
        printf("# cell <gscn> <frequency_hz> <pci> <n_id_1> <n_id_2> <pss>"
               " <sss> <sss_next> <offset_hz> <read|unread|unasked>\n");
        printf("# mib <gscn> <pci> block <0-7> offset <k_ssb> spacing <khz>"
               " dmrs <symbol> control <0-15> search <0-15> sib1 <0|1>"
               " barred <0|1>\n");
        /* unread: not in all its looks. unasked: the scan ended before them,
           a capture is too narrow for any, or SIB1 is not at its block's
           spacing. */
        printf("# sib1 <gscn> <pci> <read|unread|unasked|absent> looks <n>"
               " [band <n> operator <mcc>-<mnc> ...]\n");
        printf("# si <gscn> <pci> blocks <sib>/<period_ms>[/asked]..."
               " [more|unread]\n");
        for (i = 0; i < list->count; i++) {
            const struct nr_found_cell *found = &list->found[i];
            const struct nr_cell *cell = &found->cell;
            const struct nr_mib *mib = &cell->mib;
            enum nr_standing standing = nr_scan_standing(found);

            printf("cell %d %.0f %d %d %d %.3f %.3f %.3f %.0f %s\n",
                   found->gscn, nr_gscn_hz(found->gscn), cell->pci,
                   cell->pci / 3, cell->pci % 3, (double)cell->pss,
                   (double)cell->sss, (double)cell->sss_next, cell->offset_hz,
                   nr_standing_name(standing));
            if (standing != NR_CELL_READ)
                continue;
            printf("mib %d %d block %d offset %d spacing %d dmrs %d "
                   "control %d search %d sib1 %d barred %d\n",
                   found->gscn, cell->pci, mib->block_index,
                   mib->subcarrier_offset, mib->common_spacing_khz,
                   mib->first_dmrs_symbol, mib->control_set, mib->search_space,
                   nr_mib_has_sib1(mib), mib->barred);
            print_nr_sib1(found);
        }
        printf("nr-scan band %d tunings %d searched %d found %d dropped %d "
               "block-khz %d\n",
               band->band, scan->tunings, scan->looks, list->count,
               list->dropped, band->spacing_khz);
        fflush(stdout);
    }
    return finish_run(app, scan->problem[0] || end == BLOCK_LOOP_FAILED);
}

static enum block_next lte_scan_step(struct app *app,
                                     const struct block_turn *turn,
                                     void *run) {
    (void)run;
    update_lte_scan(app, turn->now, turn->have_new);
    return lte_scan_session_running(&app->lte.scan) ? BLOCK_WAIT : BLOCK_DONE;
}

/*
 * See a band scan through to its end. STARTUP_REASON_NONE when it got there or
 * was stopped, and otherwise why not. What it had found by then stays.
 */
static enum startup_reason run_lte_scan(struct app *app) {
    if (samples_stopped(block_loop(app, 1, lte_scan_step, NULL)))
        return STARTUP_REASON_NO_SAMPLES;
    if (!app->lte.scan.problem[0])
        return STARTUP_REASON_NONE;
    fprintf(stderr, "%s\n", app->lte.scan.problem);
    return STARTUP_REASON_NO_TUNE;
}

/*
 * The same for a run that wants a band's best carrier, which is the head of the
 * list, strongest first. STARTUP_REASON_NONE when there is one. An unfinished
 * scan does not know.
 */
static enum startup_reason scan_for_carrier(struct app *app, int band_number) {
    enum startup_reason why;

    if (retune_receiver_at_rate(app, app->applied.frequency_hz,
                                LTE_SAMPLE_RATE_HZ, app->applied.ppm) < 0) {
        fprintf(stderr, "Could not start the band scan: %s\n",
                app->receiver_error);
        return STARTUP_REASON_NO_TUNE;
    }
    if (lte_scan_begin(app, band_number, LTE_SCAN_FOR_CARRIERS,
                       monotonic_seconds()) < 0) {
        fprintf(stderr, "Could not start the band scan: %s\n",
                app->lte.scan.problem[0] ? app->lte.scan.problem
                                         : "the receiver does not reach it");
        return STARTUP_REASON_NO_TUNE;
    }
    why = run_lte_scan(app);
    if (why == STARTUP_REASON_NONE && app->lte.scan.found_count < 1)
        why = STARTUP_REASON_NO_CELL;
    return why;
}

/* A band that was walked and has no cell is an answer; the others are not. */
static int is_failure(enum startup_reason why) {
    return why != STARTUP_REASON_NO_CELL;
}

/*
 * A headless band scan is its own run, like the survey: it retunes its
 * way across a band and prints what it found. It exists for the same
 * reason the headless survey does -- the scan is otherwise a button, and
 * a button is not something a script or an agent can press (ADR-0012).
 */
static int lte_scan_report(struct app *app) {
    const struct lte_band *band = NULL;
    int i, failed;

    for (i = 0; i < lte_band_count(); i++)
        if (lte_band_at(i)->band == app->options.lte_scan_band)
            band = lte_band_at(i);
    if (!band || lte_scan_begin(app, app->options.lte_scan_band,
                                LTE_SCAN_FOR_OPERATORS,
                                monotonic_seconds()) < 0) {
        if (app->lte.scan.problem[0])
            fprintf(stderr, "%s\n", app->lte.scan.problem);
        else
            fprintf(stderr,
                    band ? "This receiver does not reach all of LTE "
                           "band %d.\n"
                         : "LTE band %d is not one this program knows.\n",
                    app->options.lte_scan_band);
        return finish_run(app, 1);
    }
    fprintf(stderr, "Scanning band %d (%s): %d channels, about %.0f s.\n",
            band->band, band->name, lte_scan_count(band),
            lte_scan_seconds(band));
    printf("# cell <earfcn> <frequency_hz> <pci> <n_id_1> <n_id_2>"
           " <pss> <sss_margin> <read|unread>\n"
           "# sib1 <earfcn> <pci> <read|unread|no-broadcast|out-of-reach|"
           "refused|unasked> band <n> operator <mcc-mnc>...\n"
           "# si <earfcn> <pci> sib2 <read|missed|unlisted> offered "
           "<0|1>... sib24 <read|absent|missed|unlisted> "
           "<hz>/<band>/<khz>... blocks <sib>/<period_ms>... "
           "[more|unread]\n");
    failed = run_lte_scan(app) != STARTUP_REASON_NONE;
    for (i = 0; i < app->lte.scan.found_count; i++) {
        const struct lte_found_cell *found = &app->lte.scan.found[i];
        printf("cell %u %u %d %d %d %.3f %.3f %s\n", found->earfcn,
               found->frequency_hz, found->pci, found->pci / 3,
               found->pci % 3, (double)found->pss,
               (double)found->sss_margin,
               found->read ? "read" : "unread");
        print_scan_sib1(found);
    }
    /* `found` is what survived; `dropped` is what the confirmation pass
       took away. Reporting only the survivors would hide the difference
       between a quiet band and a noisy one that argued and lost. */
    printf("lte-scan band %d channels %d searched %d found %d "
           "dropped %d\n",
           band->band, lte_scan_count(band), app->lte.scan.candidate,
           app->lte.scan.found_count, app->lte.scan.confirm_dropped);
    fflush(stdout);
    return finish_run(app, failed);
}

/*
 * Everything a walk of the chain accumulates is the shared module's
 * (`.scratch/deepening/issues/14-*`): the block, cell, decode and agreement
 * counts, the per-identity tally, the primary's statistics and the
 * repeated-message rule.
 */
struct chain_report {
    struct lte_chain_run run;
    double began, limit;
    int stuck;                  /* the borrowed rate would not go back */
};

/* One block's lines: which stage stops is the whole diagnosis. */
static void print_chain_block(const struct lte_chain_run *run,
                              const struct lte_chain_result *r) {
    int c;

    printf("chain %lu pss %.3f %.3f n_id_2 %d timing %zu offset_hz "
           "%.0f integer %d\n", run->blocks,
           (double)r->primary.pss_correlation,
           (double)r->primary.pss_runner_up, r->primary.n_id_2,
           r->primary.subframe0_start, r->primary.frequency_offset_hz,
           r->primary.integer_offset);
    printf("chain %lu sss %.3f %.3f n_id_1 %d pci %d cp %s "
           "half_frame %d from %s\n", run->blocks,
           (double)r->primary.sss_correlation,
           (double)r->primary.sss_runner_up, r->primary.n_id_1,
           r->primary.pci,
           r->primary.extended_cp ? "extended" : "normal",
           r->primary.half_frame,
           r->primary_held ? "hold" : "search");
    for (c = 0; c < r->neighbour_count; c++) {
        const struct lte_chain_neighbour *n = &r->neighbour[c];

        printf("chain %lu neighbour pci %d n_id_1 %d n_id_2 %d "
               "at %+ld pss %.3f sss %.3f rsrp_dbfs %.1f "
               "mib %s from %s\n", run->blocks, n->cell.pci, n->cell.n_id_1,
               n->cell.n_id_2, n->timing_from_primary,
               (double)n->cell.pss_correlation,
               (double)n->cell.sss_correlation,
               n->have_power ? (double)n->power.rsrp_dbfs : 0.0,
               n->mib_decoded ? "yes" : "no",
               n->held ? "hold" : "search");
    }
    if (r->have_shape)
        printf("chain %lu channel delay_ns %.0f spread_ns %.0f "
               "drift_hz %.0f\n", run->blocks, (double)r->shape.delay_ns,
               (double)r->shape.delay_spread_ns,
               (double)r->shape.drift_hz);
    if (r->have_power)
        printf("chain %lu power rsrp_dbfs %.1f rssi_dbfs %.1f "
               "rsrq_db %.1f sinr_db %.1f blocks %d\n", run->blocks,
               (double)r->power.rsrp_dbfs, (double)r->power.rssi_dbfs,
               (double)r->power.rsrq_db, (double)r->power.sinr_db,
               r->power.resource_blocks);
    if (r->have_mib) {
        /* The resource as the standard names it -- 1/6, 1/2, 1, 2 --
           not the raw count of sixths, which reads as a different
           number entirely. */
        const char *res =
            lte_phich_resource_name(r->mib.phich_resource_sixths);
        printf("chain %lu mib ports %d prb %d phich %s %s sfn %d "
               "quarter %d combining %d\n", run->blocks,
               r->mib.antenna_ports, r->mib.bandwidth_prb,
               r->mib.phich_extended ? "extended" : "normal",
               res ? res : "?", r->mib.system_frame_number,
               r->mib.quarter, r->mib_ports_combined);
    }
    fflush(stdout);
}

/*
 * One block of the narrow rate, walked. The walk itself is
 * `lte_chain_analysis.{c,h}` and is shared with `probe-lte-chain`
 * (`.scratch/deepening/issues/14-*`). What stays here is the spelling of
 * every line: an adapter formats, it does not decide. Returns what settled of SIB1.
 */
static int walk_chain(struct app *app, struct lte_chain_run *run) {
    struct lte_chain_block input;
    struct lte_chain_result r;
    struct lte_sib1_sighting seen[LTE_CHAIN_CELLS];
    int verdict;

    input.i_samples = app->frame.i_samples;
    input.q_samples = app->frame.q_samples;
    input.pair_count = app->frame.pair_count;
    input.sample_rate_hz = (double)app->applied.sample_rate_hz;
    input.full_scale = app->device.full_scale;
    input.place.known = 1;
    input.place.first_pair = app->acq.raw_first_pair;
    input.place.carrier_hz = app->applied.frequency_hz;
    verdict = lte_chain_analyse(run, &input, &r);
    if (verdict < 0)
        return 0;   /* too short to look at, and counted as nothing */
    if (verdict == 0) {
        printf("chain %lu pss %.3f %.3f n_id_2 %d timing - "
               "offset_hz - integer - no-cell\n", run->blocks,
               (double)r.primary.pss_correlation,
               (double)r.primary.pss_runner_up, r.primary.n_id_2);
        fflush(stdout);
        return 0;
    }
    print_chain_block(run, &r);
    lte_sib1_session_observe_all(&app->lte.sib1, app->applied.frequency_hz,
                                 seen, lte_chain_sightings(&r, seen));
    return lte_sib1_step(app);
}

static enum block_next chain_step(struct app *app,
                                  const struct block_turn *turn, void *run) {
    struct chain_report *c = run;
    int settled;

    /* A borrowed rate's blocks are for SIB1 and are not walked, so the counts
       are of the narrow rate alone. */
    if (!turn->have_new)
        settled = lte_sib1_unstick(app);
    else if (lte_sib1_session_borrowing(&app->lte.sib1))
        settled = lte_sib1_step(app);
    else
        settled = walk_chain(app, &c->run);
    if (settled < 0) {
        fprintf(stderr, "%s\n", app->receiver_error);
        c->stuck = 1;
        return BLOCK_DONE;
    }
    print_chain_settled(app, settled);
    /* A read in progress is let finish; it has a limit of its own. */
    return turn->now - c->began >= c->limit &&
                   !lte_sib1_session_borrowing(&app->lte.sib1)
               ? BLOCK_DONE : BLOCK_WAIT;
}

/* What the walk amounts to, and why it was cut short if it was. */
static void print_chain_summary(const struct app *app,
                                const struct lte_chain_run *run,
                                enum startup_reason why) {
    /*
     * `decoded` and `agreed`, not `parity` and `messages`.
     *
     * This line said "messages" for the agreement count while the
     * per-identity line below said "messages" for the number of blocks
     * whose broadcast decoded -- two different quantities sharing a word
     * in one report. `decoded` now means the same thing in both.
     */
    printf("lte-chain-summary blocks %lu cells %lu decoded %lu agreed "
           "%lu held %lu", run->blocks, run->cells, run->decoded,
           run->agreed, run->held);
    if (why != STARTUP_REASON_NONE)
        printf(" reason %s", startup_reason_name(why));
    printf("\n");
    /*
     * And a verdict per identity, which the per-block lines cannot give.
     * Seeing an identity often is not evidence that it is a cell: the
     * search repeats its mistakes, so a sidelobe reported every block
     * looks exactly like a neighbour. What cannot be repeated into
     * existence is a broadcast channel scrambled with that identity and
     * checked by a CRC.
     */
    /*
     * What each measurement did over the run. The statistics belong to
     * whichever cell was last seen -- lte_stats_for_cell clears them when
     * the identity changes, so on a carrier that alternates these
     * describe the survivor and the `blocks` count says how few that was.
     */
    if (run->stats.valid) {
        static const struct {
            const char *name;
            size_t offset;
            const char *format;
        } columns[] = {
            { "freq_khz", offsetof(struct lte_cell_stats, frequency_khz),
              "%+.2f" },
            { "pss", offsetof(struct lte_cell_stats, pss), "%.3f" },
            { "sss", offsetof(struct lte_cell_stats, sss), "%.3f" },
            { "rsrp_dbfs", offsetof(struct lte_cell_stats, rsrp_dbfs),
              "%.1f" },
            { "rsrq_db", offsetof(struct lte_cell_stats, rsrq_db), "%.1f" },
            { "sinr_db", offsetof(struct lte_cell_stats, sinr_db), "%.1f" },
            { "delay_ns", offsetof(struct lte_cell_stats, delay_ns),
              "%+.0f" },
            { "spread_ns", offsetof(struct lte_cell_stats, spread_ns),
              "%.0f" },
            { "drift_hz", offsetof(struct lte_cell_stats, drift_hz),
              "%+.0f" },
            { "ports", offsetof(struct lte_cell_stats, ports), "%.2f" }
        };
        unsigned c;
        for (c = 0; c < sizeof(columns) / sizeof(columns[0]); c++) {
            const struct lte_stat *st =
                (const struct lte_stat *)((const char *)&run->stats +
                                          columns[c].offset);
            char line[160];
            int n;
            if (!st->count)
                continue;
            n = snprintf(line, sizeof(line),
                         "lte-chain-stat pci %d %s min ", run->stats.pci,
                         columns[c].name);
            n += snprintf(line + n, sizeof(line) - (size_t)n,
                          columns[c].format, (double)st->min);
            n += snprintf(line + n, sizeof(line) - (size_t)n, " mean ");
            n += snprintf(line + n, sizeof(line) - (size_t)n,
                          columns[c].format,
                          (double)lte_stat_mean(st));
            n += snprintf(line + n, sizeof(line) - (size_t)n, " max ");
            n += snprintf(line + n, sizeof(line) - (size_t)n,
                          columns[c].format, (double)st->max);
            snprintf(line + n, sizeof(line) - (size_t)n, " blocks %lu",
                     st->count);
            printf("%s\n", line);
        }
    }
    /*
     * And what the run amounts to. The statistics above are ten rows of
     * numbers; these are the conclusions they support, and two of them
     * are refusals -- a reader who is not told the channel profile cannot
     * be named will assume nobody asked.
     */
    {
        struct lte_findings findings;
        int fi, n = lte_findings_from(&run->stats,
                                      (double)app->applied.frequency_hz,
                                      &findings);
        for (fi = 0; fi < n; fi++)
            printf("lte-chain-finding %s\n", findings.line[fi]);
    }
    {
        int t;
        for (t = 0; t < run->tally.count; t++) {
            const struct lte_cell_sighting *seen = &run->tally.cell[t];
            printf("lte-chain-cell pci %d looks %d decoded %d %s\n",
                   seen->pci, seen->looks, seen->decodes,
                   lte_cell_verdict_name(lte_cell_verdict_for(seen)));
        }
    }
    fflush(stdout);
}

/* A walk that never got to one. */
static int chain_without_a_walk(struct app *app, enum startup_reason why) {
    printf("lte-chain-summary blocks 0 cells 0 decoded 0 agreed 0 reason %s\n",
           startup_reason_name(why));
    fflush(stdout);
    return finish_run(app, is_failure(why));
}

/*
 * Walking the LTE chain over a live cell.
 *
 * probe-lte-chain does this for a capture, and a capture is two seconds of
 * one afternoon. What the chain does over a live cell for a minute is a
 * different question and the one that matters when it is not working: a
 * cell that decodes in half its blocks and a cell that never decodes look
 * identical in a single block, and completely different in sixty.
 *
 * A stage line per block rather than a verdict. Which stage stops is the
 * whole diagnosis -- no PSS is a tuning or a band problem, PSS without SSS
 * was the conjugated-sequence bug, SSS without parity is the broadcast
 * channel, and parity without a repeat is chance.
 */
static int lte_chain_report(struct app *app) {
    struct chain_report chain;
    enum block_loop_end end;
    enum startup_reason why;
    uint32_t carrier = 0;
    int earfcn = app->options.earfcn;

    memset(&chain, 0, sizeof(chain));
    lte_chain_run_reset(&chain.run);
    chain.limit = app->options.lte_chain_seconds > 0.0
                      ? app->options.lte_chain_seconds : 30.0;
    if (app->options.lte_chain_band) {
        printf("lte-chain scanning band %d\n", app->options.lte_chain_band);
        fflush(stdout);
        why = scan_for_carrier(app, app->options.lte_chain_band);
        if (why != STARTUP_REASON_NONE)
            return chain_without_a_walk(app, why);
        earfcn = (int)app->lte.scan.found[0].earfcn;
    }
    if (!lte_earfcn_downlink_hz((unsigned int)earfcn, &carrier)) {
        fprintf(stderr, "EARFCN %d is not a downlink channel\n", earfcn);
        return finish_run(app, 1);
    }
    if (retune_receiver_at_rate(app, carrier, LTE_SAMPLE_RATE_HZ,
                                app->applied.ppm) < 0) {
        fprintf(stderr, "%s\n", app->receiver_error);
        return chain_without_a_walk(app, STARTUP_REASON_NO_TUNE);
    }
    printf("lte-chain earfcn %d carrier_hz %u rate %u ppm %g\n", earfcn,
           carrier, app->applied.sample_rate_hz, app->applied.ppm);
    printf("# chain <block> pss <corr> <runner_up> n_id_2 <n> timing <sample> "
           "offset_hz <hz> integer <subcarriers>\n");
    printf("# chain <block> sss <corr> <runner_up> n_id_1 <n> pci <n> cp "
           "<normal|extended> half_frame <0|1> from <search|hold>\n");
    printf("# chain <block> mib ports <n> prb <n> phich <duration> "
           "<resource> sfn <n> quarter <n> combining <ports>\n");
    fflush(stdout);
    chain.began = monotonic_seconds();
    end = block_loop(app, 1, chain_step, &chain);
    why = samples_stopped(end) ? STARTUP_REASON_NO_SAMPLES
          : chain.stuck        ? STARTUP_REASON_NO_TUNE
                               : STARTUP_REASON_NONE;
    print_chain_summary(app, &chain.run, why);
    return finish_run(app, why != STARTUP_REASON_NONE);
}

struct calibrate_run {
    struct startup_session_event ev;
    double limit;
    int reported;
};

/* What a turn of the machine had to say. */
static void print_calibrate_news(struct calibrate_run *c,
                                 struct startup_session *session) {
    const struct startup_session_event *ev = &c->ev;

    if (ev->scan_finished && session->arfcn > 0)
        printf("calibrate checking arfcn %d fcch %.2f\n",
               session->arfcn, (double)session->arfcn_confidence);
    if (ev->candidate_rejected)
        printf("calibrate rejected arfcn %d: %s\n",
               session->rejected_arfcn, session->rejected_why);
    if (ev->measure_began && session->verified)
        printf("calibrate verified arfcn %d bsic %d tone moved "
               "%+.0f Hz\n", session->arfcn, session->bsic,
               session->tone_moved_hz);
    if (ev->scan_finished && session->earfcn > 0 &&
        session->phase == STARTUP_MEASURE_LTE)
        printf("calibrate chose earfcn %u cell %d pss %.2f\n",
               session->earfcn, session->pci, (double)session->pss);
    if (ev->measure_began) {
        printf("calibrate measuring expected_hz %u\n", session->expected_hz);
        /* The budget is the measurement's, not the search's: a scan
           runs for minutes and would eat the whole of it before a
           single residual was measured. */
        startup_session_set_budget(session, c->limit);
    }
    if (session->track.measurements > c->reported) {
        c->reported = session->track.measurements;
        /* Every measurement, not a summary: the sequence is what shows
           whether the scatter is the estimator or the crystal. */
        print_measure(&session->track,
                      session->expected_hz
                          ? session->offset_hz /
                                (double)session->expected_hz * 1e6
                          : 0.0,
                      session->quality);
    }
    if (ev->finished && session->references >= 2)
        printf("calibrate cross-check arfcn %d %+g ppm, "
               "arfcn %d %+g ppm\n", session->first_arfcn,
               session->first_ppm, session->second_arfcn,
               session->second_ppm);
}

static enum block_next calibrate_step(struct app *app,
                                      const struct block_turn *turn,
                                      void *run) {
    struct calibrate_run *c = run;
    struct startup_session *session = &app->startup.session;
    struct startup_block block;

    memset(&block, 0, sizeof(block));
    block.i_samples = app->frame.i_samples;
    block.q_samples = app->frame.q_samples;
    block.pair_count = app->frame.pair_count;
    block.spectrum = app->frame.spectrum_average;
    block.scratch = app->cal.workspace;
    block.centre_hz = (double)app->applied.frequency_hz;
    block.sample_rate = (double)app->applied.sample_rate_hz;
    startup_session_tick(session, &block, turn->have_spectrum, turn->now,
                         &c->ev);
    startup_obey(app, session, &c->ev);
    print_calibrate_news(c, session);
    return c->ev.finished ? BLOCK_DONE : BLOCK_WAIT;
}

/* A calibration that never got to a reference. */
static int calibrate_without_one(struct app *app, enum startup_reason why) {
    printf("calibrate-result locked 0 reason %s\n", startup_reason_name(why));
    fflush(stdout);
    return finish_run(app, is_failure(why));
}

/*
 * A headless calibration. Its own run, like the survey and the band scan,
 * and for the same reason: the lock gate decides whether a correction may
 * be applied, and a decision reachable only by somebody clicking Start is
 * a decision no check can reach (ADR-0012).
 *
 * It prints every measurement rather than only the verdict. The verdict is
 * one bit; the sequence is what shows *why* -- whether the residuals are
 * converging, and if they are not, whether the scatter is in the estimator
 * or in the crystal.
 *
 * It is the walk the browser's Auto button starts: `startup_session.{c,h}`
 * owns the sequence and the vocabulary, and this is one of its two adapters,
 * `startup_runtime.c` being the other.
 *
 * **No lease, on purpose**: a headless calibration exits when it is
 * done, so there is nobody to give the receiver back to. The Viewer's
 * path borrows because a screen outlives the measurement.
 */
static int calibrate_report(struct app *app) {
    struct startup_session *session = &app->startup.session;
    struct calibrate_run run;
    enum block_loop_end end = BLOCK_LOOP_DONE;
    enum startup_reason why;
    double began = monotonic_seconds();
    int started;

    memset(&run, 0, sizeof(run));
    run.limit = app->options.calibrate_seconds > 0.0
                    ? app->options.calibrate_seconds : 90.0;

    if (app->options.calibrate == CALIBRATE_AUTO) {
        /*
         * The machine's own search: GSM 900 first, an LTE band only if
         * nothing there carried a broadcast carrier.
         */
        started = startup_session_begin(
            session,
            (double)gsm_measuring_rate(app->applied.sample_rate_hz),
            app->applied.ppm,
            app->device.tune_lower_hz <= SCAN_BAND_LOWER_HZ &&
                app->device.tune_upper_hz >= SCAN_BAND_UPPER_HZ,
            selected_band(app), began, &run.ev);
        printf("calibrate searching, gsm first\n");
    } else if (app->options.calibrate == CALIBRATE_LTE &&
               app->options.calibrate_band) {
        /*
         * Find something to calibrate against rather than being told --
         * the decode view's own band scan, because a calibration scan
         * that quietly did something simpler would find different cells
         * than the view finds on the same band.
         */
        printf("calibrate scanning band %d\n", app->options.calibrate_band);
        fflush(stdout);
        why = scan_for_carrier(app, app->options.calibrate_band);
        if (why != STARTUP_REASON_NONE)
            return calibrate_without_one(app, why);
        printf("calibrate chose earfcn %u cell %d pss %.2f\n",
               app->lte.scan.found[0].earfcn, app->lte.scan.found[0].pci,
               (double)app->lte.scan.found[0].pss);
        fflush(stdout);
        /* The budget is for the calibration, not for finding something to
           calibrate against: a band scan runs for minutes and would eat
           the whole of it before a single residual was measured. */
        began = monotonic_seconds();
        started = startup_session_measure_lte(
            session, app->lte.scan.found[0].earfcn, app->applied.ppm,
            began, &run.ev);
    } else if (app->options.calibrate == CALIBRATE_LTE) {
        started = startup_session_measure_lte(
            session, (unsigned int)app->options.earfcn, app->applied.ppm,
            began, &run.ev);
    } else {
        /*
         * A named GSM channel, **with the centroid allowed**.
         *
         * This is the one place the two adapters genuinely differ, and it
         * is a real difference rather than a convenience: a search that
         * chose its own reference refuses a centroid residual, while here
         * an operator is reading every residual as it arrives and a
         * reading that keeps moving between bursts is worth having. The
         * gate already treats the centroid as the weakest source, and
         * `calibration_track()` is the same state machine either way.
         */
        started = startup_session_measure_gsm(
            session, app->options.arfcn, app->applied.ppm, 1, began,
            &run.ev);
    }
    startup_session_set_budget(session, run.limit);

    if (started < 0) {
        fprintf(stderr, "%s\n", session->status);
        return finish_run(app, 1);
    }
    printf("calibrate technology %s channel %s expected_hz %u "
           "applied_ppm %g\n",
           app->options.calibrate == CALIBRATE_GSM ? "gsm"
               : app->options.calibrate == CALIBRATE_LTE ? "lte" : "auto",
           session->arfcn > 0 ? int_text(session->arfcn)
                              : int_text((int)session->earfcn),
           session->expected_hz, app->applied.ppm);
    fflush(stdout);

    startup_obey(app, session, &run.ev);
    if (!run.ev.finished)
        end = block_loop(app, 1, calibrate_step, &run);
    if (session->reason == STARTUP_REASON_NO_TUNE)
        fprintf(stderr, "%s\n", session->status);
    why = run.ev.finished || !samples_stopped(end)
              ? session->reason : STARTUP_REASON_NO_SAMPLES;
    print_calibrate_result(&session->track, session->phase == STARTUP_LOCKED,
                           session->suggested_ppm, startup_reason_name(why));
    return finish_run(app, samples_stopped(end) ||
                               why == STARTUP_REASON_NO_TUNE);
}

static enum decode_kind decoder_named(const char *technology) {
    static const struct {
        const char *name;
        enum decode_kind decoder;
    } decoders[] = {
        { "gsm", DECODE_GSM }, { "lte", DECODE_LTE }, { "fm", DECODE_FM },
        { "tetra", DECODE_TETRA }, { "srd", DECODE_SRD },
    };
    size_t i;

    for (i = 0; technology && i < sizeof(decoders) / sizeof(decoders[0]); i++)
        if (strcmp(technology, decoders[i].name) == 0)
            return decoders[i].decoder;
    return DECODE_ADSB;
}

struct acquire_run {
    double started;
    enum decode_kind decoder;
    int recording;              /* one was begun, and the run ends with it */
};

static enum block_next acquire_step(struct app *app,
                                    const struct block_turn *turn, void *run) {
    const struct acquire_run *a = run;
    double seconds = app->options.duration_seconds;
    uint64_t bytes = 0;
    char path[ACQUISITION_PATH_MAX];

    if (turn->have_new && app->options.decode && app->frame.pair_count > 0)
        print_new_decodes(app, turn->now - a->started, a->decoder);
    if (a->recording && !acquisition_recording_status(&app->acq, &bytes, path,
                                                      sizeof(path))) {
        printf("%s\n", path);
        return BLOCK_DONE;
    }
    return seconds > 0.0 && monotonic_seconds() - a->started >= seconds
               ? BLOCK_DONE : BLOCK_WAIT;
}

/* Acquire: decode if asked to, and stop when the recording finishes, the
   duration elapses, or a signal arrives. Recording tees off inside the
   acquisition thread, upstream of the display's block slot. */
static int acquire(struct app *app, double started, int recording) {
    struct acquire_run run;
    enum block_loop_end end;

    run.started = started;
    run.decoder = decoder_named(app->options.technology);
    run.recording = recording;
    end = block_loop(app, app->options.decode, acquire_step, &run);
    if (end == BLOCK_LOOP_ENDED && app->options.decode)
        fprintf(stderr, "End of capture.\n");
    /* Short, and still what was asked for as far as the capture goes. */
    if (recording && end == BLOCK_LOOP_ENDED) {
        char path[ACQUISITION_PATH_MAX];
        uint64_t bytes = 0;

        acquisition_recording_status(&app->acq, &bytes, path, sizeof(path));
        printf("%s\n", path);
    }
    if (app->options.decode && run.decoder == DECODE_LTE)
        print_lte_unfinished(app);
    if (recording && end == BLOCK_LOOP_STOPPED)
        fprintf(stderr, "Stopped early; the capture is short but its sidecar "
                        "records what was written.\n");
    return finish_run(app, end == BLOCK_LOOP_FAILED);
}

/* Each is a run of its own: it goes its way, prints what it found, and
   returns. */
int run_headless(struct app *app) {
    const char *basename;
    const char *technology;
    int recording_started = 0;
    double started;

    /* Nothing is watching a headless report, so playing a capture at the speed
       of a receiver buys nothing and costs blocks: one that takes longer to
       decode than it lasts has the next overwritten in the slot, and the same
       capture decodes a different number of messages each run. Read it whole
       instead, as fast as `block_loop()` can take it. A live receiver keeps
       the overwriteable slot -- it cannot be asked to wait -- and so does a
       served capture, which somebody is watching: unpaced it played a third
       faster than real time. */
    if (app->options.file_path && !app->options.serve)
        acquisition_set_lossless(&app->acq, 1);

    if (start_acquisition(app) < 0) {
        fprintf(stderr, "Cannot start acquisition: %s\n",
                app->receiver_error[0] ? app->receiver_error : "unknown");
        return -1;
    }
    started = monotonic_seconds();
    if (app->options.record_seconds > 0.0) {
        cli_record_labels(&app->options, &basename, &technology);
        if (start_capture_record(app, basename, technology,
                                 app->options.arfcn,
                                 app->options.arfcn ? 400000.0 : 0.0,
                                 app->options.record_seconds) < 0) {
            stop_acquisition(app);
            return -1;
        }
        recording_started = 1;
    } else if (app->options.duration_seconds <= 0.0 &&
               !app->options.play_once && !app->options.survey_report) {
        fprintf(stderr, "Acquiring headless; Ctrl-C to stop.\n");
    }

    if (app->options.serve)
        return finish_run(app, viewer_session_run(app) < 0);
    sdr_dsp_init(&app->frame.dsp);
    if (app->options.lte_scan_band)
        return lte_scan_report(app);
    if (app->options.nr_scan_band)
        return nr_scan_report(app);
    if (app->options.lte_chain)
        return lte_chain_report(app);
    if (app->options.calibrate == CALIBRATE_GPS)
        return calibrate_on_gps(app);
    if (app->options.calibrate)
        return calibrate_report(app);
    if (app->options.survey_report)
        return finish_run(app, survey_report_run(app) < 0);
    return acquire(app, started, recording_started);
}
