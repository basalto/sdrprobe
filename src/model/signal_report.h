#ifndef SIGNAL_REPORT_H
#define SIGNAL_REPORT_H

/*
 * A signal picked off a waterfall, as both readers are told it.
 *
 * The report is a list of lines rather than a set of figures, so the window
 * and a Viewer show the same fields in the same words. Built by
 * `signal_pick.c`.
 */

enum signal_report_tone {
    SIGNAL_REPORT_PLAIN = 0,
    SIGNAL_REPORT_VERDICT,      /* what the signal is */
    SIGNAL_REPORT_EVIDENCE      /* what the view's own technology adds */
};

#define SIGNAL_REPORT_LINES 8

struct signal_report_line {
    char label[16];
    char text[96];
    enum signal_report_tone tone;
};

struct signal_view_model {
    int picked;                 /* samples are held for a signal */
    double hz;
    int reported;               /* and `lines` say what they hold */
    int line_count;
    struct signal_report_line lines[SIGNAL_REPORT_LINES];
    char notice[384];           /* the last thing done, for a few seconds */
};

static inline const char *signal_report_tone_name(enum signal_report_tone t) {
    switch (t) {
    case SIGNAL_REPORT_VERDICT:  return "verdict";
    case SIGNAL_REPORT_EVIDENCE: return "evidence";
    case SIGNAL_REPORT_PLAIN:    break;
    }
    return "plain";
}

#endif
