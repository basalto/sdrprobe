#ifndef LTE_CONTROL_H
#define LTE_CONTROL_H

#include <stdint.h>

/*
 * An LTE cell's control region: where its elements are, and what the messages
 * in it say. 36.211 sections 6.2.3, 6.7, 6.8 and 6.9; 36.212 sections 5.1.3.1,
 * 5.1.4.2 and 5.3.3; 36.213 sections 7.1.6, 7.1.7 and 9.1.1.
 *
 * Arithmetic and coding only: no sample and no received grid. lte_sib1.h is
 * what puts the two together. Only what is addressed to everybody is here --
 * the common search space, and formats 1A and 1C -- because that is where
 * System Information Block 1 is announced.
 *
 * FDD and the normal cyclic prefix throughout.
 */

#define LTE_MAX_PRB 100
#define LTE_SC_PER_PRB 12
#define LTE_MAX_SUBCARRIERS (LTE_MAX_PRB * LTE_SC_PER_PRB)
#define LTE_SUBFRAME_SYMBOLS 14

/* The address system information is sent to. */
#define LTE_SI_RNTI 0xffffu

/* What a Master Information Block and a cell search say between them. */
struct lte_control_config {
    int pci;
    int prb;              /* 6, 15, 25, 50, 75 or 100 */
    int ports;            /* 1, 2 or 4 */
    int phich_sixths;     /* 1, 3, 6 or 12, as in struct lte_mib */
    int phich_extended;
};

/* Whether every field is one the standard allows. */
int lte_control_config_valid(const struct lte_control_config *cfg);

/*
 * Whether a subcarrier carries a reference signal of a port this cell has.
 * `symbol` runs over the subframe, 0 to 13. The control region is laid out as
 * though there were always two ports, which is what `as_control` asks for.
 */
int lte_is_reference(const struct lte_control_config *cfg, int symbol,
                     int subcarrier, int as_control);

/* How many symbols a control format indicator stands for: itself, or one more
   in a cell of ten blocks or fewer. */
int lte_control_symbols(int prb, int cfi);

/* The indicator's codeword as 32 bits, and the lowest subcarriers of the four
   element groups that carry it in symbol 0. */
#define LTE_CFI_BITS 32
void lte_cfi_codeword(int cfi, uint8_t bits[LTE_CFI_BITS]);
void lte_cfi_groups(const struct lte_control_config *cfg, int first[4]);

/* One element group: four usable elements, lowest first. */
struct lte_reg {
    int symbol;
    int subcarrier[4];
};
/* The group whose span begins at `first`. Six subcarriers wide where a
   reference symbol takes two of them, four elsewhere. */
void lte_reg_at(const struct lte_control_config *cfg, int symbol, int first,
                struct lte_reg *out);

/*
 * The control channel's groups, in the order its bits were written before
 * interleaving: group n carries bits 8n to 8n+7, and nine make one control
 * channel element. Returns how many, or 0 when nothing fits.
 */
#define LTE_MAX_REGS 800
int lte_control_layout(const struct lte_control_config *cfg, int cfi,
                       struct lte_reg out[LTE_MAX_REGS]);

#define LTE_REGS_PER_CCE 9
#define LTE_BITS_PER_CCE 72

/* The common search space: first element and level of each candidate, for a
   region of `cces` elements. Returns how many, at most six. */
#define LTE_COMMON_CANDIDATES 6
int lte_common_candidates(int cces, int first[LTE_COMMON_CANDIDATES],
                          int level[LTE_COMMON_CANDIDATES]);

/*
 * The tail-biting code of lte_mib.h at any length, with its rate matching.
 * The decoder runs round the block rather than trying all 64 closing states:
 * twelve attempts a subframe is where the exact one stops being cheap.
 */
#define LTE_DCI_MAX_BITS 28
#define LTE_DCI_MAX_BLOCK (LTE_DCI_MAX_BITS + 16)
void lte_dci_encode(const uint8_t *bits, int count, unsigned int rnti,
                    uint8_t *out, int coded_bits);
/* Soft bits in, positive for zero. Returns 1 when the parity fits `rnti`. */
int lte_dci_decode(const float *soft, int coded_bits, int count,
                   unsigned int rnti, uint8_t *bits);

enum lte_dci_format { LTE_DCI_1A, LTE_DCI_1C };
/* 1A is as long as format 0, which depends on the uplink's width. That is not
   known until later, and is taken to be the downlink's. */
int lte_dci_bits(enum lte_dci_format format, int prb);

/* A downlink assignment of system information. */
struct lte_assignment {
    enum lte_dci_format format;
    int distributed;
    int gap2;
    int count;                         /* blocks in each slot */
    int prb[2][LTE_MAX_PRB];           /* by slot */
    int transport_bits;
    int redundancy;                    /* 0 to 3, or -1: the format omits it */
};
/* Returns 0 for a message that is not such an assignment. */
int lte_assignment_parse(enum lte_dci_format format, const uint8_t *bits,
                         int prb, struct lte_assignment *out);

/* The pieces of it, for the checks. */
int lte_vrb_gap(int prb, int gap2);
int lte_vrb_count(int prb, int gap2);
int lte_vrb_to_prb(int prb, int gap2, int vrb, int slot);
int lte_riv_encode(int blocks, int start, int length);
int lte_riv_decode(int blocks, int riv, int *start, int *length);

/* The subcarriers of one symbol that carry an assignment sent in a subframe,
   lowest first, or 0 for a control symbol. */
int lte_data_subcarriers(const struct lte_control_config *cfg, int subframe,
                         int cfi, const struct lte_assignment *a, int symbol,
                         int out[LTE_MAX_SUBCARRIERS]);

#endif
