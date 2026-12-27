#ifndef SCREEN_H
#define SCREEN_H

/*
 * Which of the browser's tabs is up, as the per-block step needs to know it.
 */

enum active_tab {
    TAB_SURVEY,
    TAB_SCOPE,
    TAB_DECODE
};

/*
 * Whether the Scope owns the spectrum this block.
 *
 * There is one spectrum array and five things read it: the Scope's charts, the
 * survey, both band scans and the calibration. The last four had their floors
 * and thresholds chosen against 977 Hz bins, so the Scope may only use another
 * transform size while none of them can run.
 *
 * Asked every block rather than put back when the screen changes, so there is
 * no transition to miss. Calibration opens over a tab and measures in that
 * very array, so the tab alone does not answer it.
 */
static inline int screen_scope_owns_spectrum(int tab, int calibration_open) {
    return tab == TAB_SCOPE && !calibration_open;
}

#endif
