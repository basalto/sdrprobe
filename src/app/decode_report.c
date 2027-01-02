#include <stdio.h>
#include <string.h>

#include "app/decode_report.h"
#include "runtime/runtime.h"

void decode_report_begin(struct decode_report *r)
{
    memset(r, 0, sizeof(*r));
    r->lte_pci = -1;
}

/*
 * A synchronisation burst, and what the cell was saying when the message after
 * it read. One in five is followed by one: the others come before paging and
 * access grants.
 */
static void report_gsm(struct app *app, double now)
{
    const struct gsm_sch_result *sch = &app->gsm.session.sch;
    struct gsm_session_event event;
    const struct gsm_si *si = &event.si;
    const struct gsm_arfcn_list *list;
    int i;

    update_gsm_sch(app, now, &event);
    if (!event.sch_decoded)
        return;
    printf("SCH  BSIC %d (NCC %d, BCC %d)  frame %d (T1/T2/T3 %d/%d/%d)"
           "  match %.2f%s\n",
           sch->bsic, sch->ncc, sch->bcc, sch->frame_number, sch->t1,
           sch->t2, sch->t3, (double)sch->confidence,
           app->gsm.session.continuity.implausible ? "  [T1 JUMPED]" : "");
    if (!event.broadcast_read)
        return;
    printf("BCCH %s", gsm_si_type_name(si->type));
    if (si->have_lai)
        printf("  MCC %d MNC %0*d  LAC %d", si->mcc, si->mnc_digits, si->mnc,
               si->lac);
    if (si->have_cell_id)
        printf("  CI %d", si->cell_id);
    /* A message has one list or the other, never both. */
    list = si->channels.count ? &si->channels : &si->neighbours;
    if (list->count)
        printf("  ARFCN");
    for (i = 0; i < list->count; i++)
        printf(" %d", list->arfcn[i]);
    printf("\n");
}

/* The log is newest first, so its new rows are walked back to front. */
static void report_adsb(struct app *app, double now)
{
    int i;

    for (i = update_adsb(app, now) - 1; i >= 0; i--) {
        const struct adsb_log_entry *e = &app->adsb.log[i];

        printf("%s  %s  %-3s  %-42s  %s\n", e->stamp, e->icao, e->label,
               e->detail, e->raw);
    }
}

/* A line when the network moves: a base station here sends a synchronisation
   burst in every timeslot, about seventy a second. */
static void report_tetra(struct app *app, double now, struct decode_report *r)
{
    const struct tetra_session *t = &app->tetra.session;
    struct tetra_session_event event;

    update_tetra(app, now, &event);
    if (event.rate_unsupported) {
        if (!r->tetra_complained++)
            fprintf(stderr, "TETRA needs a sample rate that is a whole "
                            "multiple of %.0f S/s; %u is not.\n",
                    TETRA_WORK_RATE_HZ, app->applied.sample_rate_hz);
        return;
    }
    if (!event.demodulated)
        return;
    if (t->blocks == 0)
        printf("TETRA  lock %.2f  %d burst(s), none with the parity "
               "checking\n", (double)t->lock, t->bursts);
    else if (event.identity_changed)
        printf("TETRA  MCC %d  MNC %d  colour %d%s%d  "
               "(%d burst(s), %d block(s), %d broadcast)\n",
               t->mcc, t->mnc, t->colour, t->la >= 0 ? "  LA " : "  LA unread",
               t->la >= 0 ? t->la : 0, t->bursts, t->blocks, t->broadcast);
}

static const char *srd_modulation_word(enum srd_modulation modulation)
{
    return modulation == SRD_MOD_FSK2 ? "2FSK" : "OOK ";
}

static void print_bytes(const uint8_t *bytes, size_t count)
{
    size_t i;

    for (i = 0; i < count; i++)
        printf("%02X ", bytes[i]);
    printf("\n");
}

static void report_srd(struct app *app, double now)
{
    struct srd_session_event event;
    int i;

    update_srd(app, now, &event);
    for (i = 0; i < event.undecoded_count; i++) {
        const struct srd_session_undecoded_event *u = &event.undecoded[i];

        if (u->kind == SRD_FRAME_FSK_DETECTED) {
            uint8_t packed[8] = { 0 };
            size_t n = srd_pack_bits(u->raw_chips,
                                     u->chip_count > 64 ? 64 : u->chip_count,
                                     packed, sizeof(packed));

            printf("SRD  2FSK    WAKEUP   %6.1fs  %+.1f kHz  "
                   "preamble %zu chips (%.0fus)  ",
                   u->at, u->carrier_hz / 1e3, u->chip_count, u->chip_us);
            print_bytes(packed, n);
        } else {
            printf("SRD  %s  UNDECODED  %6.1fs  %+.1f kHz  "
                   "detected burst (no frame)\n",
                   srd_modulation_word(u->modulation), u->at,
                   u->carrier_hz / 1e3);
        }
    }
    for (i = 0; i < event.frame_count; i++) {
        const struct srd_session_frame_event *fe = &event.frames[i];
        const struct srd_frame *f = &fe->frame;
        struct srd_remote_fsk remote;

        printf("SRD  %s  %-7s  %6.1fs  %+.1f kHz  %-14s  ",
               srd_modulation_word(f->modulation),
               srd_frame_kind_name(f->kind), fe->at, fe->carrier_hz / 1e3,
               srd_device_type_name(srd_device_type_of(f->kind, f->bytes,
                                                       f->byte_count)));
        if (srd_remote_fsk_read(f->kind, f->bytes, f->byte_count, &remote))
            printf("id %08X seq %04X flg %02X  ", remote.id, remote.sequence,
                   remote.flags);
        print_bytes(f->bytes, f->byte_count);
    }
}

/* A line when the station's account of itself changes. A block adds a couple of
   groups, and most say what the last ones did. */
static void report_fm(struct app *app, double now, struct decode_report *r)
{
    const struct rds_station *s = &app->fm.session.station;

    update_fm(app, now);
    if (s->pi_valid && (!r->fm_station_said || s->pi != r->fm_pi)) {
        printf("FM   station 0x%04X  %.3f MHz\n", s->pi,
               app->applied.frequency_hz / 1e6);
        r->fm_pi = s->pi;
        r->fm_station_said = 1;
        r->fm_name[0] = '\0';
    }
    if (s->rt_valid && strcmp(s->rt, r->fm_text) != 0) {
        printf("RT   \"%s\"\n", s->rt);
        snprintf(r->fm_text, sizeof(r->fm_text), "%s", s->rt);
    }
    if (s->ps_valid && strcmp(s->ps, r->fm_name) != 0) {
        printf("RDS  \"%s\"  %s, %s  identification 0x%04X "
               "(%d agreeing)\n", s->ps,
               rds_pty_name(s->pty) ? rds_pty_name(s->pty) : "?",
               rds_traffic_name(s->tp, s->ta), s->pi, s->pi_repeats);
        snprintf(r->fm_name, sizeof(r->fm_name), "%s", s->ps);
    }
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
void decode_report_end(struct app *app, enum decode_kind decoder)
{
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);

    if (decoder != DECODE_LTE || !cell || cell->outcome != LTE_SIB1_ANSWERED ||
        !lte_sib1_cell_open(cell))
        return;
    lte_sib1_session_refused(&app->lte.sib1);
    print_lte_nr(app);
}

/* The carrier's other cells, each once for as long as the tuning stands. */
static void print_other_cells(const struct app *app, struct decode_report *r)
{
    const struct lte_session *s = &app->lte.session;
    int i;

    if (r->lte_here_hz != s->carrier_hz) {
        memset(r->lte_here, 0, sizeof(r->lte_here));
        r->lte_here_hz = s->carrier_hz;
    }
    for (i = 0; i < s->carrier_count; i++) {
        const struct lte_carrier_cell *c = &s->carrier[i];

        if (c->pci == s->cell.pci || r->lte_here[c->pci])
            continue;
        r->lte_here[c->pci] = 1;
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
static void report_lte(struct app *app, double now, struct decode_report *r)
{
    uint64_t cells_before = app->lte.session.cells_found;
    uint64_t confirmed_before = app->lte.session.mibs_confirmed;
    const struct lte_cell *cell = &app->lte.session.cell;
    const struct lte_mib *mib = &app->lte.session.mib;
    int settled;

    settled = update_lte(app, now);

    if (app->lte.session.cells_found > cells_before &&
        cell->pci != r->lte_pci) {
        printf("LTE  cell %d (N_ID_1 %d, N_ID_2 %d)  %s CP"
               "  offset %+.1f kHz (%+d subcarriers)  PSS %.2f  SSS %.2f\n",
               cell->pci, cell->n_id_1, cell->n_id_2,
               cell->extended_cp ? "extended" : "normal",
               cell->frequency_offset_hz / 1e3, cell->integer_offset,
               (double)cell->pss_correlation, (double)cell->sss_correlation);
        r->lte_pci = cell->pci;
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
    print_other_cells(app, r);
    if (settled & LTE_SETTLED_SIB1)
        print_sib1(app);
    if (settled & LTE_SETTLED_NR)
        print_lte_nr(app);
}

void decode_report_block(struct app *app, double now, enum decode_kind decoder,
                         struct decode_report *r)
{
    switch (decoder) {
    case DECODE_TETRA: report_tetra(app, now, r); break;
    case DECODE_SRD:   report_srd(app, now); break;
    case DECODE_LTE:   report_lte(app, now, r); break;
    case DECODE_FM:    report_fm(app, now, r); break;
    case DECODE_GSM:   report_gsm(app, now); break;
    case DECODE_ADSB:  report_adsb(app, now); break;
    case DECODE_NR:    /* --nr-scan reports it, and nothing else does */
    case DECODE_WIFI:  /* wifi_report.c, which has no blocks */
    case DECODE_KIND_COUNT: break;
    }
    fflush(stdout);
}
