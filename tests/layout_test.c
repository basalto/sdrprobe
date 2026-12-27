#include "gui/adsb_layout.h"
#include "gui/tetra_layout.h"
#include "gui/lte_layout.h"
#include "gui/calibration_layout.h"
#include "gui/fm_layout.h"
#include "gui/row_list.h"
#include "gui/chrome_layout.h"
#include "gui/startup_layout.h"
#include "runtime/version.h"
#include "gui/gsm_layout.h"
#include "gui/scope_layout.h"
#include "gui/help_layout.h"
#include "gui/scan_layout.h"
#include "gui/settings_layout.h"
#include "gui/survey_layout.h"
#include "gui/srd_layout.h"

#include "check.h"

/* What an R820T reaches: bands 28, 20 and 8. The layouts take a count now,
   because an E4000 reaches five and a capture none. */
#define LTE_R820T_BANDS 3
#include <math.h>
#include <stdio.h>
#include <string.h>

/*
 * Golden-rect check for the layouts: the GSM decode view, the ADS-B decode
 * view, the band survey, and the window chrome shared by every screen.
 *
 * Every rectangle, at several window sizes, pinned to the value it had when
 * the layout was consolidated into gsm_layout_for(). Layout had no test before
 * this and was tuned by eye, which is how panels ended up overlapping: a
 * change that moved one of them moved others silently.
 *
 * A failure here is not automatically a bug. It means geometry moved. If the
 * move was intended, re-bless the numbers below in the same commit that makes
 * the change, so the diff shows exactly what shifted and by how much.
 */

#define RECTS 12

struct expected {
    const char *name;
    float x, y, w, h;
};

struct window_case {
    float width, height;
    struct expected rect[RECTS];
};

static const struct window_case cases[] = {
    { 1100.0f, 720.0f, {
        { "scan_button", 22.00f, 84.00f, 150.00f, 30.00f },
        { "waterfall", 82.00f, 196.00f, 988.00f, 208.56f },
        { "scan", 82.00f, 524.56f, 818.56f, 145.44f },
        { "burst", 82.00f, 196.00f, 988.00f, 208.56f },
        { "view_toggle", 950.00f, 100.00f, 130.00f, 26.00f },
        { "constellation", 924.56f, 524.56f, 145.44f, 145.44f },
        { "const_amp_button", 936.00f, 528.56f, 62.00f, 22.00f },
        { "const_derot_button", 1002.00f, 528.56f, 64.00f, 22.00f },
        { "record_button", 182.00f, 84.00f, 130.00f, 30.00f },
        { "opt_button[0]", 396.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[1]", 468.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[2]", 540.00f, 134.00f, 66.00f, 20.00f },
    } },
    { 1280.0f, 800.0f, {
        { "scan_button", 22.00f, 84.00f, 150.00f, 30.00f },
        { "waterfall", 82.00f, 196.00f, 1168.00f, 243.76f },
        { "scan", 82.00f, 559.76f, 953.76f, 190.24f },
        { "burst", 82.00f, 196.00f, 1168.00f, 243.76f },
        { "view_toggle", 1130.00f, 100.00f, 130.00f, 26.00f },
        { "constellation", 1059.76f, 559.76f, 190.24f, 190.24f },
        { "const_amp_button", 1116.00f, 563.76f, 62.00f, 22.00f },
        { "const_derot_button", 1182.00f, 563.76f, 64.00f, 22.00f },
        { "record_button", 182.00f, 84.00f, 130.00f, 30.00f },
        { "opt_button[0]", 396.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[1]", 468.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[2]", 540.00f, 134.00f, 66.00f, 20.00f },
    } },
    { 1920.0f, 1080.0f, {
        { "scan_button", 22.00f, 84.00f, 150.00f, 30.00f },
        { "waterfall", 82.00f, 196.00f, 1808.00f, 366.96f },
        { "scan", 82.00f, 682.96f, 1436.96f, 347.04f },
        { "burst", 82.00f, 196.00f, 1808.00f, 366.96f },
        { "view_toggle", 1770.00f, 100.00f, 130.00f, 26.00f },
        { "constellation", 1542.96f, 682.96f, 347.04f, 347.04f },
        { "const_amp_button", 1756.00f, 686.96f, 62.00f, 22.00f },
        { "const_derot_button", 1822.00f, 686.96f, 64.00f, 22.00f },
        { "record_button", 182.00f, 84.00f, 130.00f, 30.00f },
        { "opt_button[0]", 396.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[1]", 468.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[2]", 540.00f, 134.00f, 66.00f, 20.00f },
    } },
    { 2560.0f, 1440.0f, {
        { "scan_button", 22.00f, 84.00f, 150.00f, 30.00f },
        { "waterfall", 82.00f, 196.00f, 2448.00f, 525.36f },
        { "scan", 82.00f, 841.36f, 1875.36f, 548.64f },
        { "burst", 82.00f, 196.00f, 2448.00f, 525.36f },
        { "view_toggle", 2410.00f, 100.00f, 130.00f, 26.00f },
        { "constellation", 1981.36f, 841.36f, 548.64f, 548.64f },
        { "const_amp_button", 2396.00f, 845.36f, 62.00f, 22.00f },
        { "const_derot_button", 2462.00f, 845.36f, 64.00f, 22.00f },
        { "record_button", 182.00f, 84.00f, 130.00f, 30.00f },
        { "opt_button[0]", 396.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[1]", 468.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[2]", 540.00f, 134.00f, 66.00f, 20.00f },
    } },
    { 1000.0f, 540.0f, {
        { "scan_button", 22.00f, 84.00f, 150.00f, 30.00f },
        { "waterfall", 82.00f, 196.00f, 888.00f, 129.36f },
        { "scan", 82.00f, 445.36f, 819.36f, 44.64f },
        { "burst", 82.00f, 196.00f, 888.00f, 129.36f },
        { "view_toggle", 850.00f, 100.00f, 130.00f, 26.00f },
        { "constellation", 925.36f, 445.36f, 44.64f, 44.64f },
        { "const_amp_button", 925.36f, 449.36f, 62.00f, 22.00f },
        { "const_derot_button", 925.36f, 449.36f, 64.00f, 22.00f },
        { "record_button", 182.00f, 84.00f, 130.00f, 30.00f },
        { "opt_button[0]", 396.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[1]", 468.00f, 134.00f, 66.00f, 20.00f },
        { "opt_button[2]", 540.00f, 134.00f, 66.00f, 20.00f },
    } },
};

static void check(float width, float height, const char *name,
                  Rectangle got, const struct expected *want) {
    const float tol = 0.01f;
    check_msg(fabsf(got.x - want->x) <= tol && fabsf(got.y - want->y) <= tol &&
                  fabsf(got.width - want->w) <= tol &&
                  fabsf(got.height - want->h) <= tol,
              "%.0fx%.0f %s: got %.2f %.2f %.2f %.2f, expected "
              "%.2f %.2f %.2f %.2f\n",
              width, height, name, got.x, got.y, got.width, got.height, want->x,
              want->y, want->w, want->h);
    (void)name;
}

struct chrome_case {
    float width, height;
    struct expected settings, calibration, tab0, tab1, tab2;
    float status_left;
};

/* The chrome buttons sit at the window's right edge and the status text runs
   up to status_left. Pinned together because they must agree: text that
   assumes the wrong edge draws underneath a button. */
static const struct chrome_case chrome_cases[] = {
    { 1100.0f, 720.0f,
      { "settings_button", 970.00f, 16.00f, 108.00f, 34.00f },
      { "calibration_button", 970.00f, 58.00f, 108.00f, 34.00f },
      { "tab[0]", 460.00f, 14.00f, 118.00f, 36.00f },
      { "tab[1]", 588.00f, 14.00f, 118.00f, 36.00f },
      { "tab[2]", 716.00f, 14.00f, 118.00f, 36.00f },
      958.00f },
    { 1280.0f, 800.0f,
      { "settings_button", 1150.00f, 16.00f, 108.00f, 34.00f },
      { "calibration_button", 1150.00f, 58.00f, 108.00f, 34.00f },
      { "tab[0]", 640.00f, 14.00f, 118.00f, 36.00f },
      { "tab[1]", 768.00f, 14.00f, 118.00f, 36.00f },
      { "tab[2]", 896.00f, 14.00f, 118.00f, 36.00f },
      1138.00f },
    { 1920.0f, 1080.0f,
      { "settings_button", 1790.00f, 16.00f, 108.00f, 34.00f },
      { "calibration_button", 1790.00f, 58.00f, 108.00f, 34.00f },
      { "tab[0]", 1280.00f, 14.00f, 118.00f, 36.00f },
      { "tab[1]", 1408.00f, 14.00f, 118.00f, 36.00f },
      { "tab[2]", 1536.00f, 14.00f, 118.00f, 36.00f },
      1778.00f },
    { 2560.0f, 1440.0f,
      { "settings_button", 2430.00f, 16.00f, 108.00f, 34.00f },
      { "calibration_button", 2430.00f, 58.00f, 108.00f, 34.00f },
      { "tab[0]", 1920.00f, 14.00f, 118.00f, 36.00f },
      { "tab[1]", 2048.00f, 14.00f, 118.00f, 36.00f },
      { "tab[2]", 2176.00f, 14.00f, 118.00f, 36.00f },
      2418.00f },
    { 1000.0f, 540.0f,
      { "settings_button", 870.00f, 16.00f, 108.00f, 34.00f },
      { "calibration_button", 870.00f, 58.00f, 108.00f, 34.00f },
      { "tab[0]", 360.00f, 14.00f, 118.00f, 36.00f },
      { "tab[1]", 488.00f, 14.00f, 118.00f, 36.00f },
      { "tab[2]", 616.00f, 14.00f, 118.00f, 36.00f },
      858.00f },
};

/* raylib's own CheckCollisionRecs would do, but this check links no raylib --
   it compiles against the headers and nothing else, which is what lets it run
   with no window. */
static int overlaps(Rectangle a, Rectangle b) {
    return a.x < b.x + b.width && a.x + a.width > b.x &&
           a.y < b.y + b.height && a.y + a.height > b.y;
}

/* Whether a rectangle is wholly on screen. Off the edge is worse than absent:
   a panel drawn past the bottom is invisible and looks like a fault in what
   it was meant to report. */
static int inside(Rectangle r, float width, float height) {
    return r.x >= 0.0f && r.y >= 0.0f && r.x + r.width <= width &&
           r.y + r.height <= height;
}

/*
 * The calibration overlay: everything in it, against everything else.
 *
 * The previous version of this checked the LTE controls against each other and
 * nothing else, because the rest of the overlay was still literals in the draw
 * call. It passed, and what shipped had the band buttons on the status line,
 * the band caption running under the Scan button, and the cell list over three
 * rows of text. A check that covers half a screen is not half a check -- it is
 * a false negative with a green tick next to it.
 *
 * Text widths need a font and cannot be measured without a window, so what is
 * compared is the *band* each line occupies. That is what a collision is made
 * of, and it needs no font.
 */
static void check_calibration_overlay(void) {
    const float sizes[][2] = { { 1100.0f, 720.0f }, { 1280.0f, 800.0f },
                               { 1000.0f, 540.0f }, { 1920.0f, 1080.0f } };
    unsigned c;
    int lte;

    for (c = 0; c < sizeof(sizes) / sizeof(sizes[0]); c++)
    for (lte = 0; lte <= 1; lte++) {
        struct calibration_layout l =
            calibration_layout_for(sizes[c][0], sizes[c][1], lte,
                                   LTE_R820T_BANDS);
        /* Eighteen in the 4G arrangement; sized with room rather than to fit,
           because a check that overruns its own array reports whatever was
           next in the stack -- which it did, as 'back runs off the side'. */
        Rectangle all[24];
        const char *names[24];
        int n = 0, a, b, i;

        all[n] = l.back;        names[n++] = "back";
        all[n] = l.exit;        names[n++] = "exit";
        for (i = 0; i < 3; i++) {
            all[n] = l.tech[i]; names[n++] = "tech";
        }
        all[n] = l.scan;        names[n++] = "scan";
        all[n] = l.channel;     names[n++] = "channel";
        all[n] = l.start;       names[n++] = "start";
        all[n] = l.apply_ppm;   names[n++] = "apply";
        all[n] = l.claim_ppm;   names[n++] = "claim";
        if (lte) {
            for (i = 0; i < l.lte_band_count; i++) {
                all[n] = l.lte_band[i]; names[n++] = "lte band";
            }
            all[n] = l.lte_scan; names[n++] = "lte scan";
        }
        all[n] = l.band_label;  names[n++] = "band caption";
        for (i = 0; i < CALIBRATION_STATUS_ROWS; i++) {
            all[n] = l.status[i]; names[n++] = "status";
        }
        all[n] = l.chart;       names[n++] = "chart";

        for (a = 0; a < n; a++)
            for (b = a + 1; b < n; b++)
                if (all[a].width > 0.0f && all[b].width > 0.0f &&
                    overlaps(all[a], all[b]))
                    check_msg(0, "%.0fx%.0f %s: '%s' overlaps '%s'\n",
                              sizes[c][0], sizes[c][1], lte ? "4G" : "2G",
                              names[a], names[b]);

        /* Everything drawn sits inside the window. */
        for (a = 0; a < n; a++) {
            if (all[a].width <= 0.0f)
                continue;
            check_msg(all[a].x >= 0.0f &&
                      all[a].x + all[a].width <= sizes[c][0] + 0.01f,
                      "%.0fx%.0f %s: '%s' runs off the side\n", sizes[c][0],
                      sizes[c][1], lte ? "4G" : "2G", names[a]);
            check_msg(all[a].y + all[a].height <= sizes[c][1] + 0.01f,
                      "%.0fx%.0f %s: '%s' runs off the bottom\n", sizes[c][0],
                      sizes[c][1], lte ? "4G" : "2G", names[a]);
        }

        /* The chart is last, below every row, or a row is drawn over it. */
        for (a = 0; a + 1 < n; a++)
            if (all[a].width > 0.0f)
                check_msg(all[a].y < l.chart.y + 0.01f,
                          "%.0fx%.0f %s: '%s' is below the chart's top\n",
                          sizes[c][0], sizes[c][1], lte ? "4G" : "2G",
                          names[a]);

        /* Selecting 4G adds a row, so everything under it must move down. */
        if (lte) {
            struct calibration_layout gsm =
                calibration_layout_for(sizes[c][0], sizes[c][1], 0,
                                       LTE_R820T_BANDS);
            check_msg(l.status[0].y > gsm.status[0].y,
                      "%.0fx%.0f the 4G row does not push the status down\n",
                      sizes[c][0], sizes[c][1]);
            check_msg(l.chart.y > gsm.chart.y,
                      "%.0fx%.0f the 4G row does not push the chart down\n",
                      sizes[c][0], sizes[c][1]);
        }

        /*
         * And the picker's rows map back to themselves. Getting this wrong
         * calibrates the receiver against a cell the operator did not choose,
         * and the number it produces looks perfectly reasonable.
         */
        {
            int rows = calibration_cell_rows(l.cell_list);
            int r;
            check_msg(rows >= 4, "%.0fx%.0f the picker shows only %d rows\n",
                      sizes[c][0], sizes[c][1], rows);
            for (r = 0; r < rows; r++) {
                Vector2 mid;
                mid.x = l.cell_list.x + l.cell_list.width / 2.0f;
                mid.y = l.cell_list.y + 30.0f +
                        CALIBRATION_CELL_ROW_H * ((float)r + 0.5f);
                check_msg(calibration_cell_row_at(l.cell_list, rows, mid) == r,
                          "%.0fx%.0f picker row %d of %d does not map back\n",
                          sizes[c][0], sizes[c][1], r, rows);
            }
            check_msg(calibration_cell_row_at(l.cell_list, 4,
                          (Vector2){ l.cell_list.x + 10.0f,
                                     l.cell_list.y + 10.0f }) == -1,
                      "%.0fx%.0f the picker's caption strip selects a row\n",
                      sizes[c][0], sizes[c][1]);
            check_msg(calibration_cell_row_at(l.cell_list, 0,
                          (Vector2){ l.cell_list.x + 10.0f,
                                     l.cell_list.y + 40.0f }) == -1,
                      "%.0fx%.0f an empty picker selects a row\n",
                      sizes[c][0], sizes[c][1]);
        }
    }
}

static void check_chrome(void) {
    for (unsigned c = 0; c < sizeof(chrome_cases) / sizeof(chrome_cases[0]); c++) {
        const struct chrome_case *w = &chrome_cases[c];
        struct chrome_layout l = chrome_layout_for(w->width, w->height);
        check(w->width, w->height, "settings_button", l.settings_button, &w->settings);
        check(w->width, w->height, "calibration_button", l.calibration_button,
              &w->calibration);
        check(w->width, w->height, "tab[0]", l.tab[0], &w->tab0);
        check(w->width, w->height, "tab[1]", l.tab[1], &w->tab1);
        check(w->width, w->height, "tab[2]", l.tab[2], &w->tab2);
        check_msg(fabsf(l.status_left - w->status_left) <= 0.01f,
                  "%.0fx%.0f status_left: got %.2f, expected %.2f\n", w->width,
                  w->height, l.status_left, w->status_left);
        {
            /*
             * The two calibration banners, which the widget used to place
             * itself -- both of them at the literal `22, 178`, two lines under
             * the comment explaining why a widget must not choose its own
             * position. They could not collide only because GSM's checking
             * state requires the calibration overlay closed and LTE's
             * requires it open, and that is an accident of two unrelated
             * conditions rather than a rule.
             */
            check_msg(!overlaps(l.gsm_banner, l.lte_banner),
                      "%.0fx%.0f the two calibration banners overlap\n",
                      w->width, w->height);
            check_msg(inside(l.gsm_banner, w->width, w->height),
                      "%.0fx%.0f the GSM banner leaves the window\n",
                      w->width, w->height);
            check_msg(inside(l.lte_banner, w->width, w->height),
                      "%.0fx%.0f the LTE banner leaves the window\n",
                      w->width, w->height);
            /* The hover panel says what the receiver is corrected by. It is
               drawn over whatever is behind it, so it only has to stay on
               screen and clear of the buttons it describes. */
            check_msg(inside(l.hover, w->width, w->height),
                      "%.0fx%.0f the calibration hover leaves the window\n",
                      w->width, w->height);
            check_msg(!overlaps(l.hover, l.settings_button) &&
                          !overlaps(l.hover, l.calibration_button),
                      "%.0fx%.0f the hover covers a chrome button\n",
                      w->width, w->height);
        }
        {
            /*
             * The tabs, all three of them, in order and not overlapping.
             * Survey leads because it is where a session starts, and it is a
             * tab rather than a button under Scope because the four Scope
             * views draw whatever the receiver is pointed at while this one
             * walks the receiver across a band.
             */
            int tab;
            /*
             * Each index gives its own rectangle. Obvious, and it was wrong:
             * the lookup masked the index with 1, which is a bounds check for
             * exactly two tabs, so the third drew on top of the first. Every
             * rectangle was correct and distinct and the check above passed.
             */
            for (tab = 0; tab < TAB_COUNT; tab++) {
                Rectangle got = chrome_tab_rect(&l, tab);
                check_msg(got.x == l.tab[tab].x && got.width == l.tab[tab].width,
                          "%.0fx%.0f tab %d is looked up as another one\n",
                          w->width, w->height, tab);
            }
            check_msg(chrome_tab_rect(&l, TAB_COUNT).width == 0.0f,
                      "%.0fx%.0f an index past the end names a tab\n",
                      w->width, w->height);
            check_msg(chrome_tab_rect(&l, -1).width == 0.0f,
                      "%.0fx%.0f a negative index names a tab\n",
                      w->width, w->height);
            for (tab = 0; tab + 1 < TAB_COUNT; tab++)
                check_msg(l.tab[tab].x + l.tab[tab].width <= l.tab[tab + 1].x,
                          "%.0fx%.0f tab %d overlaps the next\n", w->width,
                          w->height, tab);
            check_msg(l.tab[TAB_COUNT - 1].x + l.tab[TAB_COUNT - 1].width <=
                          l.settings_button.x,
                      "%.0fx%.0f the tabs reach the Settings button\n",
                      w->width, w->height);
            /* And the option row clears them, on the narrowest window. */
            check_msg(l.option_row_left < l.tab[0].x,
                      "%.0fx%.0f the options reach the tab bar\n", w->width,
                      w->height);
        }
        /*
         * The two calibration circles. One per reference, and two widgets each
         * choosing their own position would be two widgets that can land on
         * each other -- which is why the position is here and not inside the
         * widget.
         */
        {
            float gap = l.lte_dot.y - l.gsm_dot.y;
            check_msg(gap >= 18.0f,
                      "%.0fx%.0f the calibration dots overlap: %.0f px apart\n",
                      w->width, w->height, gap);
            check_msg(l.gsm_dot.x == l.lte_dot.x,
                      "%.0fx%.0f the calibration dots are not in a column\n",
                      w->width, w->height);
            /* Both clear of the buttons they sit beside, captions and all. */
            check_msg(l.gsm_dot.x + 12.0f < l.settings_button.x,
                      "%.0fx%.0f a calibration dot reaches the buttons\n",
                      w->width, w->height);
            check_msg(l.lte_dot.y + 12.0f <= l.calibration_button.y +
                          l.calibration_button.height,
                      "%.0fx%.0f the LTE dot hangs below the button column\n",
                      w->width, w->height);
        }
    }
}

/* The ADS-B view, whose analysis mode packs three charts over a log and a
   square scatter. The 1000x540 case is the app's minimum window: the GSM
   layout's comment records that a panel that small pushes its own button out
   of itself, so hold_button is pinned there too. */
#define ADSB_RECTS 11

struct adsb_case {
    float width, height;
    struct expected rect[ADSB_RECTS];
    float header_left;
    float header_right;
};

static const struct adsb_case adsb_cases[] = {
    { 1100.0f, 720.0f, {
        { "record_button", 810.00f, 100.00f, 130.00f, 26.00f },
        { "retune_button", 470.00f, 82.00f, 220.00f, 30.00f },
        { "view_toggle", 950.00f, 100.00f, 130.00f, 26.00f },
        { "hold_button", 954.00f, 400.28f, 112.00f, 22.00f },
        { "chart[0]", 82.00f, 156.00f, 320.00f, 224.28f },
        { "chart[1]", 416.00f, 156.00f, 320.00f, 224.28f },
        { "chart[2]", 750.00f, 156.00f, 320.00f, 224.28f },
        { "waterfall", 82.00f, 138.00f, 988.00f, 287.04f },
        { "log_full", 82.00f, 439.04f, 988.00f, 250.96f },
        { "log_split", 82.00f, 396.28f, 670.28f, 293.72f },
        { "scatter", 776.28f, 396.28f, 293.72f, 293.72f },
    }, 22.00f, 798.00f },
    { 1280.0f, 800.0f, {
        { "record_button", 990.00f, 100.00f, 130.00f, 26.00f },
        { "retune_button", 470.00f, 82.00f, 220.00f, 30.00f },
        { "view_toggle", 1130.00f, 100.00f, 130.00f, 26.00f },
        { "hold_button", 1134.00f, 433.88f, 112.00f, 22.00f },
        { "chart[0]", 82.00f, 156.00f, 380.00f, 257.88f },
        { "chart[1]", 476.00f, 156.00f, 380.00f, 257.88f },
        { "chart[2]", 870.00f, 156.00f, 380.00f, 257.88f },
        { "waterfall", 82.00f, 138.00f, 1168.00f, 328.64f },
        { "log_full", 82.00f, 480.64f, 1168.00f, 289.36f },
        { "log_split", 82.00f, 429.88f, 803.88f, 340.12f },
        { "scatter", 909.88f, 429.88f, 340.12f, 340.12f },
    }, 22.00f, 978.00f },
    { 1000.0f, 540.0f, {
        { "record_button", 710.00f, 100.00f, 130.00f, 26.00f },
        { "retune_button", 470.00f, 82.00f, 220.00f, 30.00f },
        { "view_toggle", 850.00f, 100.00f, 130.00f, 26.00f },
        { "hold_button", 854.00f, 324.68f, 112.00f, 22.00f },
        { "chart[0]", 82.00f, 156.00f, 286.67f, 148.68f },
        { "chart[1]", 382.67f, 156.00f, 286.67f, 148.68f },
        { "chart[2]", 683.33f, 156.00f, 286.67f, 148.68f },
        { "waterfall", 82.00f, 138.00f, 888.00f, 193.44f },
        { "log_full", 82.00f, 345.44f, 888.00f, 164.56f },
        { "log_split", 82.00f, 320.68f, 674.68f, 189.32f },
        { "scatter", 780.68f, 320.68f, 189.32f, 189.32f },
    }, 22.00f, 698.00f },
};

static void check_adsb(void) {
    for (unsigned c = 0; c < sizeof(adsb_cases) / sizeof(adsb_cases[0]); c++) {
        const struct adsb_case *w = &adsb_cases[c];
        struct adsb_layout l = adsb_layout_for(w->width, w->height);
        Rectangle got[ADSB_RECTS] = {
            l.record_button, l.retune_button, l.view_toggle, l.hold_button,
            l.chart[0], l.chart[1], l.chart[2], l.waterfall, l.log_full, l.log_split,
            l.scatter
        };
        for (int i = 0; i < ADSB_RECTS; i++)
            check(w->width, w->height, w->rect[i].name, got[i], &w->rect[i]);
        check_msg(fabsf(l.header_left - w->header_left) <= 0.01f,
                  "%.0fx%.0f header_left: got %.2f, expected %.2f\n", w->width,
                  w->height, l.header_left, w->header_left);
        /* The header text has to stop before the buttons on its rows, which
           is the property header_right exists for. */
        check_msg(l.header_right <= l.record_button.x,
                  "%.0fx%.0f header text runs under record_button\n", w->width,
                  w->height);
        check_msg(l.record_button.x + l.record_button.width <= l.view_toggle.x,
                  "%.0fx%.0f record_button runs into view_toggle\n", w->width,
                  w->height);
        /* Both lower panels start on the same row and end on the same one, so
           the log and the scatter read as a pair rather than as two panels
           that happen to be adjacent. */
        check_msg(fabsf(l.log_split.y - l.scatter.y) <= 0.01f &&
                      fabsf((l.log_split.y + l.log_split.height) -
                            (l.scatter.y + l.scatter.height)) <= 0.01f,
                  "%.0fx%.0f log_split and scatter are not aligned\n", w->width,
                  w->height);
        check_msg(fabsf(l.header_right - w->header_right) <= 0.01f,
                  "%.0fx%.0f header_right: got %.2f, expected %.2f\n", w->width,
                  w->height, l.header_right, w->header_right);
        /* The two panels that share the lower row must not overlap, whatever
           the numbers above say -- that is the property the pins are there to
           protect, and it is worth stating once rather than inferring. */
        check_msg(l.log_split.x + l.log_split.width <= l.scatter.x + 0.01f,
                  "%.0fx%.0f log_split runs into scatter\n", w->width,
                  w->height);
        check_msg(l.hold_button.x >= l.scatter.x - 0.01f &&
                      l.hold_button.x + l.hold_button.width <=
                          l.scatter.x + l.scatter.width + 0.01f,
                  "%.0fx%.0f hold_button escapes the scatter\n", w->width,
                  w->height);
    }
}

/* The band survey. Its lower row is a pair like the ADS-B view's, and its
   inspect button lives inside a panel that a short window shrinks. */
#define SURVEY_RECTS 19

struct survey_case {
    float width, height;
    struct expected rect[SURVEY_RECTS];
    float header_left;
    float header_right;
};

static const struct survey_case survey_cases[] = {
    { 1100.0f, 720.0f, {
        { "from_field", 82.00f, 128.00f, 120.00f, 30.00f },
        { "to_field", 218.00f, 128.00f, 120.00f, 30.00f },
        { "dwell_field", 354.00f, 128.00f, 80.00f, 30.00f },
        { "sweep_button", 596.00f, 128.00f, 110.00f, 30.00f },
        { "reset_button", 722.00f, 128.00f, 130.00f, 30.00f },
        { "stop_button", 868.00f, 128.00f, 80.00f, 30.00f },
        { "site_field", 82.00f, 180.00f, 164.00f, 30.00f },
        { "site_menu_button", 248.00f, 180.00f, 26.00f, 30.00f },
        { "antenna_field", 288.00f, 180.00f, 180.00f, 30.00f },
        { "antenna_menu_button", 470.00f, 180.00f, 26.00f, 30.00f },
        { "save_button", 510.00f, 180.00f, 120.00f, 30.00f },
        { "confirm_button", 646.00f, 180.00f, 150.00f, 30.00f },
        { "watch_button", 812.00f, 180.00f, 110.00f, 30.00f },
        { "chart", 82.00f, 248.00f, 988.00f, 198.90f },
        { "peak_list", 82.00f, 472.90f, 414.96f, 217.10f },
        { "detail", 516.96f, 472.90f, 553.04f, 217.10f },
        { "scan_button", 528.96f, 614.00f, 258.52f, 28.00f },
        { "waterfall_button", 799.48f, 614.00f, 258.52f, 28.00f },
        { "inspect_button", 528.96f, 650.00f, 529.04f, 28.00f },
    }, 82.00f, 950.00f },
    { 1280.0f, 800.0f, {
        { "from_field", 82.00f, 128.00f, 120.00f, 30.00f },
        { "to_field", 218.00f, 128.00f, 120.00f, 30.00f },
        { "dwell_field", 354.00f, 128.00f, 80.00f, 30.00f },
        { "sweep_button", 596.00f, 128.00f, 110.00f, 30.00f },
        { "reset_button", 722.00f, 128.00f, 130.00f, 30.00f },
        { "stop_button", 868.00f, 128.00f, 80.00f, 30.00f },
        { "site_field", 82.00f, 180.00f, 164.00f, 30.00f },
        { "site_menu_button", 248.00f, 180.00f, 26.00f, 30.00f },
        { "antenna_field", 288.00f, 180.00f, 180.00f, 30.00f },
        { "antenna_menu_button", 470.00f, 180.00f, 26.00f, 30.00f },
        { "save_button", 510.00f, 180.00f, 120.00f, 30.00f },
        { "confirm_button", 646.00f, 180.00f, 150.00f, 30.00f },
        { "watch_button", 812.00f, 180.00f, 110.00f, 30.00f },
        { "chart", 82.00f, 248.00f, 1168.00f, 234.90f },
        { "peak_list", 82.00f, 508.90f, 490.56f, 261.10f },
        { "detail", 592.56f, 508.90f, 657.44f, 261.10f },
        { "scan_button", 604.56f, 694.00f, 310.72f, 28.00f },
        { "waterfall_button", 927.28f, 694.00f, 310.72f, 28.00f },
        { "inspect_button", 604.56f, 730.00f, 633.44f, 28.00f },
    }, 82.00f, 1130.00f },
    { 1000.0f, 540.0f, {
        { "from_field", 82.00f, 128.00f, 120.00f, 30.00f },
        { "to_field", 218.00f, 128.00f, 120.00f, 30.00f },
        { "dwell_field", 354.00f, 128.00f, 80.00f, 30.00f },
        { "sweep_button", 596.00f, 128.00f, 110.00f, 30.00f },
        { "reset_button", 722.00f, 128.00f, 130.00f, 30.00f },
        { "stop_button", 868.00f, 128.00f, 80.00f, 30.00f },
        { "site_field", 82.00f, 180.00f, 164.00f, 30.00f },
        { "site_menu_button", 248.00f, 180.00f, 26.00f, 30.00f },
        { "antenna_field", 288.00f, 180.00f, 180.00f, 30.00f },
        { "antenna_menu_button", 470.00f, 180.00f, 26.00f, 30.00f },
        { "save_button", 510.00f, 180.00f, 120.00f, 30.00f },
        { "confirm_button", 646.00f, 180.00f, 150.00f, 30.00f },
        { "watch_button", 812.00f, 180.00f, 110.00f, 30.00f },
        { "chart", 82.00f, 248.00f, 888.00f, 117.90f },
        { "peak_list", 82.00f, 391.90f, 372.96f, 118.10f },
        { "detail", 474.96f, 391.90f, 495.04f, 118.10f },
        { "scan_button", 486.96f, 434.00f, 229.52f, 28.00f },
        { "waterfall_button", 728.48f, 434.00f, 229.52f, 28.00f },
        { "inspect_button", 486.96f, 470.00f, 471.04f, 28.00f },
    }, 82.00f, 850.00f },
};

static void check_survey(void) {
    for (unsigned c = 0; c < sizeof(survey_cases) / sizeof(survey_cases[0]);
         c++) {
        const struct survey_case *w = &survey_cases[c];
        struct survey_layout l = survey_layout_for(w->width, w->height);
        Rectangle got[SURVEY_RECTS] = {
            l.from_field, l.to_field, l.dwell_field, l.sweep_button,
            l.reset_button, l.stop_button,
            l.site_field, l.site_menu_button, l.antenna_field,
            l.antenna_menu_button, l.save_button,
            l.confirm_button, l.watch_button,
            l.chart, l.peak_list, l.detail,
            l.scan_button, l.waterfall_button, l.inspect_button
        };
        for (int i = 0; i < SURVEY_RECTS; i++)
            check(w->width, w->height, w->rect[i].name, got[i], &w->rect[i]);
        check_msg(fabsf(l.header_left - w->header_left) <= 0.01f &&
                      fabsf(l.header_right - w->header_right) <= 0.01f,
                  "%.0fx%.0f survey header bounds moved\n", w->width,
                  w->height);
        /*
         * And the whole row fits the narrowest window this program is checked
         * at. Adding the band selector to a row that already held three
         * fields and three buttons is what made this worth asserting: it did
         * not fit, and the fields had to give up the width they were not
         * using.
         */
        {
            Rectangle last = l.stop_button;
            check_msg(last.x + last.width <= w->width,
                      "%.0fx%.0f the controls row runs off the side by "
                      "%.0f px\n", w->width, w->height,
                      last.x + last.width - w->width);
            check_msg(l.band_button.width > 0.0f &&
                      l.band_button.height > 0.0f,
                      "%.0fx%.0f the band selector has no area\n", w->width,
                      w->height);
        }

        /* The properties the numbers protect. */
        check_msg(l.peak_list.x + l.peak_list.width <= l.detail.x + 0.01f,
                  "%.0fx%.0f peak_list runs into detail\n", w->width,
                  w->height);
        check_msg(fabsf(l.peak_list.y - l.detail.y) <= 0.01f &&
                      fabsf((l.peak_list.y + l.peak_list.height) -
                            (l.detail.y + l.detail.height)) <= 0.01f,
                  "%.0fx%.0f the lower panels are not aligned\n", w->width,
                  w->height);
        check_msg(l.scan_button.x + l.scan_button.width <=
                      l.waterfall_button.x + 0.01f,
                  "%.0fx%.0f the panel's upper buttons overlap\n", w->width,
                  w->height);
        /*
         * Nothing the panel writes may reach the buttons. This is the
         * rectangle that was missing: the detail panel's text is prose whose
         * length depends on what was measured, positioned by `y +=` between
         * draw calls, and adding a block of findings pushed the band plan
         * straight through the "Scan this frequency" button on air. A
         * rectangle is what check-layout can see; a running total is not.
         */
        check_msg(l.detail_text.y + l.detail_text.height <=
                      l.scan_button.y + 0.01f,
                  "%.0fx%.0f the panel's text reaches its buttons by "
                  "%.0f px\n", w->width, w->height,
                  (l.detail_text.y + l.detail_text.height) - l.scan_button.y);
        check_msg(l.detail_text.height >= 0.0f,
                  "%.0fx%.0f the panel's text region has negative height\n",
                  w->width, w->height);
        check_msg(fabsf(l.detail_text.x - l.detail.x) <= 0.01f &&
                      l.detail_text.width <= l.detail.width + 0.01f &&
                      l.detail_text.y >= l.detail.y - 0.01f,
                  "%.0fx%.0f the panel's text region is not inside it\n",
                  w->width, w->height);
        /* The handoff sits on its own row, below the pair. */
        check_msg(l.inspect_button.y >=
                          l.scan_button.y + l.scan_button.height ||
                      l.detail.height <= 80.0f,
                  "%.0fx%.0f inspect_button overlaps the row above\n", w->width,
                  w->height);
        Rectangle panel_buttons[3] = { l.scan_button, l.waterfall_button,
                                       l.inspect_button };
        for (int b = 0; b < 3; b++) {
            if (panel_buttons[b].x < l.detail.x ||
                panel_buttons[b].x + panel_buttons[b].width >
                    l.detail.x + l.detail.width + 0.01f ||
                panel_buttons[b].y < l.detail.y ||
                panel_buttons[b].y + panel_buttons[b].height >
                    l.detail.y + l.detail.height + 0.01f) {
                check_msg(0, "%.0fx%.0f panel button %d escapes the panel\n",
                          w->width, w->height, b);
            }
        }
        if (l.inspect_button.x < l.detail.x ||
            l.inspect_button.x + l.inspect_button.width >
                l.detail.x + l.detail.width + 0.01f ||
            l.inspect_button.y < l.detail.y ||
            l.inspect_button.y + l.inspect_button.height >
                l.detail.y + l.detail.height + 0.01f) {
            check_msg(0, "%.0fx%.0f inspect_button escapes the panel\n",
                      w->width, w->height);
        }
        /*
         * The controls row, in the order it is read and used: three fields,
         * then the band that fills them in, then the sweep it starts, then
         * backing out of a zoom -- and Stop last, because it is the only one
         * that is not always drawn and a gap opening in the middle of a row
         * would shift everything after it while a sweep was running.
         */
        Rectangle row[7] = { l.from_field, l.to_field, l.dwell_field,
                             l.band_button, l.sweep_button, l.reset_button,
                             l.stop_button };
        for (int i = 1; i < 7; i++) {
            check_msg(row[i].x >= row[i - 1].x + row[i - 1].width,
                      "%.0fx%.0f control %d overlaps the one before\n",
                      w->width, w->height, i);
        }
        /* The second row: where the sweep will be recorded, and the button
           that records it. */
        Rectangle second[7] = { l.site_field, l.site_menu_button,
                                l.antenna_field, l.antenna_menu_button,
                                l.save_button, l.confirm_button,
                                l.watch_button };
        for (int i = 0; i < 7; i++) {
            check_msg(i == 0 ||
                      second[i].x >= second[i - 1].x + second[i - 1].width,
                      "%.0fx%.0f second-row control %d overlaps\n",
                      w->width, w->height, i);
            check_msg(second[i].y >= l.from_field.y + l.from_field.height,
                      "%.0fx%.0f second-row control %d sits on the first row\n",
                      w->width, w->height, i);
            check_msg(second[i].y + second[i].height <= l.status_y,
                      "%.0fx%.0f second-row control %d runs into the status\n",
                      w->width, w->height, i);
            check_msg(second[i].x + second[i].width <= w->width,
                      "%.0fx%.0f second-row control %d runs off the edge\n",
                      w->width, w->height, i);
        }
        /*
         * The site list. It is drawn over the chart, so a hit test one row out
         * silently selects a place the operator did not point at -- and a
         * wrong site is worse than no site, because it files a sweep under
         * somewhere it was not taken.
         */
        Rectangle pickers[2] = { l.site_field, l.antenna_field };
        for (int pick = 0; pick < 2; pick++)
        for (int n = 1; n <= 6; n++) {
            Rectangle field = pickers[pick];
            Rectangle menu = survey_menu_rect(field, n);
            check_msg(menu.y >= field.y + field.height,
                      "%.0fx%.0f picker with %d rows covers its own field\n",
                      w->width, w->height, n);
            check_msg(menu.width >= field.width,
                      "%.0fx%.0f site menu with %d rows is narrower than the "
                      "field\n", w->width, w->height, n);
            /* Every row maps back to itself: the point in the middle of where
               row r is drawn must select row r. */
            for (int r = 0; r < n; r++) {
                Vector2 mid;
                mid.x = menu.x + menu.width / 2.0f;
                mid.y = menu.y + 4.0f + SURVEY_SITE_ROW_H * ((float)r + 0.5f);
                check_msg(survey_menu_row_at(field, n, mid) == r,
                          "%.0fx%.0f site menu row %d of %d does not map back "
                          "to itself\n", w->width, w->height, r, n);
            }
            /* And nothing outside it selects anything. */
            check_msg(survey_menu_row_at(field, n,
                          (Vector2){ menu.x - 4.0f, menu.y + 10.0f }) == -1,
                      "%.0fx%.0f a point left of the site menu selects a row\n",
                      w->width, w->height);
            check_msg(survey_menu_row_at(field, n,
                          (Vector2){ menu.x + 10.0f,
                                     menu.y + menu.height + 4.0f }) == -1,
                      "%.0fx%.0f a point below the site menu selects a row\n",
                      w->width, w->height);
        }
        check_msg(survey_menu_row_at(l.site_field, 0,
                      (Vector2){ l.site_field.x + 10.0f,
                                 l.site_field.y + 40.0f }) == -1,
                  "%.0fx%.0f an empty site menu selects a row\n",
                  w->width, w->height);

        /*
         * Nothing written may land on anything drawn.
         *
         * This is the check that was missing. check-layout compared the
         * rectangles the layout returned and was blind to text, so a caption
         * strip could sit on the row above it and the sweep's progress line
         * could be drawn at a literal coordinate that became the caption
         * strip. Both happened. Text is geometry, so the layout owns its
         * baselines and they are compared here like anything else.
         */
        {
            Rectangle controls[13] = {
                l.from_field, l.to_field, l.dwell_field, l.sweep_button,
                l.reset_button, l.stop_button, l.site_field,
                l.site_menu_button, l.antenna_field, l.antenna_menu_button,
                l.save_button, l.confirm_button, l.watch_button
            };
            /* Each caption, as the box it actually occupies. */
            Rectangle captioned[5] = { l.from_field, l.to_field, l.dwell_field,
                                       l.site_field, l.antenna_field };
            int a, b;
            for (a = 0; a < 5; a++) {
                Rectangle caption;
                caption.x = captioned[a].x;
                caption.y = captioned[a].y - l.label_offset;
                caption.width = captioned[a].width;
                caption.height = l.label_height;
                for (b = 0; b < 13; b++) {
                    if (overlaps(caption, controls[b]))
                        check_msg(0, "%.0fx%.0f a caption lands on control %d\n",
                                  w->width, w->height, b);
                }
            }
            /* And the status line, which doubles as the sweep's progress
               readout: one line, and for a while it had two coordinates. */
            {
                Rectangle status;
                status.x = l.header_left;
                status.y = l.status_y;
                status.width = l.header_right - l.header_left;
                status.height = 17.0f;
                for (b = 0; b < 13; b++)
                    if (overlaps(status, controls[b]))
                        check_msg(0, "%.0fx%.0f the status line lands on "
                                  "control %d\n", w->width, w->height, b);
                check_msg(status.y + status.height <= l.chart.y,
                          "%.0fx%.0f the status line lands on the chart\n",
                          w->width, w->height);
            }
        }

        /* And the status still clears the chart it sits above. */
        check_msg(l.status_y + 17.0f <= l.chart.y,
                  "%.0fx%.0f the status line overlaps the chart\n",
                  w->width, w->height);
        check_msg(row[5].x + row[5].width <= w->width,
                  "%.0fx%.0f the control row runs off the window\n", w->width,
                  w->height);
        check_msg(l.chart.y + l.chart.height <= l.peak_list.y + 0.01f,
                  "%.0fx%.0f the chart overlaps the row below\n", w->width,
                  w->height);
    }
}


/*
 * The LTE view is pinned by property rather than by number.
 *
 * Its three panels are a row -- what a scan found, what the synchronisation
 * signals found, and what the broadcast said -- and what must hold at every
 * window size is that they read as one: same top, same bottom, in order, no
 * overlap, and all of them under the waterfall and inside the window. Pinning
 * coordinates would say the same thing less directly and would have to be
 * rewritten whenever a margin moved.
 */
static void check_lte(void) {
    static const struct { float width, height; } sizes[] = {
        { 1100.0f, 720.0f }, { 1000.0f, 540.0f }, { 1600.0f, 900.0f },
        { 640.0f, 400.0f }, { 480.0f, 320.0f }
    };
    for (unsigned c = 0; c < sizeof(sizes) / sizeof(sizes[0]); c++) {
        float w = sizes[c].width, h = sizes[c].height;
        struct lte_layout l = lte_layout_for(w, h, LTE_R820T_BANDS);
        Rectangle row[3] = { l.found_panel, l.cell_panel, l.mib_panel };

        for (int i = 0; i < 3; i++) {
            check_msg(fabsf(row[i].y - row[0].y) <= 0.01f &&
                          fabsf(row[i].height - row[0].height) <= 0.01f,
                      "%.0fx%.0f: panel %d is not on the panel row\n", w, h, i);
            check_msg(row[i].width > 0.0f && row[i].height > 0.0f,
                      "%.0fx%.0f: panel %d collapsed\n", w, h, i);
        }
        for (int i = 0; i + 1 < 3; i++)
            check_msg(row[i].x + row[i].width <= row[i + 1].x + 0.01f,
                      "%.0fx%.0f: panel %d runs into panel %d\n", w, h, i,
                      i + 1);
        check_msg(l.waterfall.y + l.waterfall.height <= row[0].y + 0.01f,
                  "%.0fx%.0f: the waterfall runs into the panels\n", w, h);
        /*
         * The rows inside each panel. These used to be computed between draw
         * calls, so a panel that held six rows was given ten and nothing
         * could see it. Every row a caller is allowed to draw must land
         * inside the rectangle, and the footer under them must too.
         */
        for (int i = 0; i < 3; i++) {
            struct lte_panel_rows rows = lte_panel_rows_for(row[i]);
            float last = rows.row.first_y + (float)(rows.row.capacity - 1) * rows.row.step;
            check_msg(rows.row.capacity >= 0,
                      "%.0fx%.0f: panel %d has a negative row capacity\n", w,
                      h, i);
            if (rows.row.capacity > 0)
                check_msg(last + rows.row.step <= row[i].y + row[i].height + 0.01f,
                          "%.0fx%.0f: panel %d's last row leaves the panel\n",
                          w, h, i);
            check_msg(rows.row.footer_y + LTE_PANEL_FOOTER_HEIGHT <=
                          row[i].y + row[i].height + 0.01f,
                      "%.0fx%.0f: panel %d's footer leaves the panel\n", w, h,
                      i);
            check_msg(rows.row.first_y >= row[i].y + LTE_PANEL_CAPTION_DROP - 0.01f,
                      "%.0fx%.0f: panel %d's first row is under the caption\n",
                      w, h, i);
            /* Label and value must not overlap, and both must have room. */
            check_msg(rows.row.label_x + rows.row.label_width <= rows.row.value_x + 0.01f,
                      "%.0fx%.0f: panel %d's label runs into its value\n", w,
                      h, i);
            check_msg(rows.row.value_x + rows.row.value_width <=
                          row[i].x + row[i].width - 12.0f + 0.01f,
                      "%.0fx%.0f: panel %d's value leaves the panel\n", w, h,
                      i);
            check_msg(rows.row.value_width > 0.0f && rows.row.label_width > 0.0f,
                      "%.0fx%.0f: panel %d has a collapsed column\n", w, h, i);
            /* The three statistics columns share the value column's span and
               must not overlap each other or leave it. */
            for (int c = 0; c < 3; c++) {
                check_msg(rows.stat_x[c] >= rows.row.value_x - 0.01f,
                          "%.0fx%.0f: panel %d stat column %d starts before "
                          "the value column\n", w, h, i, c);
                check_msg(rows.stat_x[c] + rows.stat_width <=
                              rows.row.value_x + rows.row.value_width + 0.01f,
                          "%.0fx%.0f: panel %d stat column %d leaves the "
                          "value column\n", w, h, i, c);
                if (c + 1 < 3)
                    check_msg(rows.stat_x[c] + rows.stat_width <=
                                  rows.stat_x[c + 1] + 0.01f,
                              "%.0fx%.0f: panel %d stat column %d runs into "
                              "the next\n", w, h, i, c);
            }
            check_msg(rows.stat_width > 0.0f,
                      "%.0fx%.0f: panel %d has collapsed statistics "
                      "columns\n", w, h, i);
        }
        /* The waterfall spans the row, so the screen reads as one column of
           content rather than two that happen to be stacked. */
        check_msg(fabsf(l.waterfall.x - l.found_panel.x) <= 0.01f,
                  "%.0fx%.0f: the waterfall does not start with the row\n",
                  w, h);
        check_msg(fabsf((l.waterfall.x + l.waterfall.width) -
                        (l.mib_panel.x + l.mib_panel.width)) <= 0.01f,
                  "%.0fx%.0f: the waterfall does not end with the row\n",
                  w, h);
        /* The header text must stop before the button on its row, and the
           band buttons must not run into the scan button beside them. */
        check_msg(l.header_right <= l.record_button.x,
                  "%.0fx%.0f: header text runs under the record button\n",
                  w, h);
        for (int i = 0; i < l.band_count; i++) {
            Rectangle next = (i + 1 < l.band_count) ? l.band_button[i + 1]
                                                    : l.scan_button;
            check_msg(l.band_button[i].x + l.band_button[i].width <= next.x,
                      "%.0fx%.0f: band button %d runs into the next\n", w, h,
                      i);
        }
        /* Analysis mode reuses the same space: the charts on the row the
           waterfall had, and a square constellation below them. */
        for (int i = 0; i < LTE_LAYOUT_CHARTS; i++) {
            check_msg(fabsf(l.chart[i].y - l.chart[0].y) <= 0.01f,
                      "%.0fx%.0f: chart %d is off the chart row\n", w, h, i);
            check_msg(l.chart[i].width > 0.0f && l.chart[i].height > 0.0f,
                      "%.0fx%.0f: chart %d collapsed\n", w, h, i);
            if (i + 1 < LTE_LAYOUT_CHARTS)
                check_msg(l.chart[i].x + l.chart[i].width <= l.chart[i + 1].x,
                          "%.0fx%.0f: chart %d runs into chart %d\n", w, h, i,
                          i + 1);
        }
        check_msg(fabsf(l.constellation.width - l.constellation.height) <=
                      0.01f,
                  "%.0fx%.0f: the constellation is not square\n", w, h);
        check_msg(l.constellation.y >= l.chart[0].y + l.chart[0].height,
                  "%.0fx%.0f: the constellation runs into the charts\n", w, h);
        check_msg(l.constellation.x + l.constellation.width <=
                      l.waterfall.x + l.waterfall.width + 0.01f,
                  "%.0fx%.0f: the constellation escapes the content\n", w, h);
    }
}


/*
 * The FM decode view: three panels in a row under a waterfall, and a controls
 * strip above it. Same all-against-all as the calibration overlay, and for
 * the same reason -- a header that models half a screen puts a green tick
 * over the half it does not model.
 */
/*
 * Every row a panel is allowed to draw, and the footer under them, inside the
 * panel.
 *
 * This is what could not be checked while the rows were `y += 20` between
 * draw calls. Measured before it existed: the FM signal panel wants eight
 * rows and holds four on a 640x400 window, so 101 pixels of it were drawn off
 * the bottom edge, and check-layout passed because it only ever saw the
 * rectangle.
 */
static void check_panel_rows(const char *what, Rectangle panel,
                             float caption_drop, float step,
                             float footer_height, float gutter_fraction,
                             float gutter_cap, float w, float h) {
    struct panel_rows rows = panel_rows_for(panel, caption_drop, step,
                                            footer_height, gutter_fraction,
                                            gutter_cap);
    check_msg(rows.capacity >= 0, "%.0fx%.0f: %s has negative capacity\n", w,
              h, what);
    if (rows.capacity > 0) {
        float last = panel_row_y(&rows, rows.capacity - 1);
        check_msg(last + step <= panel.y + panel.height + 0.01f,
                  "%.0fx%.0f: %s's last row leaves the panel\n", w, h, what);
        check_msg(panel_row_visible(&rows, rows.capacity - 1) &&
                      !panel_row_visible(&rows, rows.capacity),
                  "%.0fx%.0f: %s admits a row past its capacity\n", w, h,
                  what);
    }
    check_msg(panel_footer_after(&rows, 99) + footer_height <=
                  panel.y + panel.height + 0.01f,
              "%.0fx%.0f: %s's footer leaves the panel\n", w, h, what);
    check_msg(rows.first_y >= panel.y + caption_drop - 0.01f,
              "%.0fx%.0f: %s's first row is under its caption\n", w, h, what);
    if (gutter_fraction > 0.0f) {
        check_msg(rows.label_x + rows.label_width <= rows.value_x + 0.01f,
                  "%.0fx%.0f: %s's label runs into its value\n", w, h, what);
        check_msg(rows.value_x + rows.value_width <=
                      panel.x + panel.width - 12.0f + 0.01f,
                  "%.0fx%.0f: %s's value leaves the panel\n", w, h, what);
        check_msg(rows.value_width > 0.0f && rows.label_width > 0.0f,
                  "%.0fx%.0f: %s has a collapsed column\n", w, h, what);
    }
}

static void check_fm_view(void) {
    const float sizes[][2] = { { 1100.0f, 720.0f }, { 1280.0f, 800.0f },
                               { 1000.0f, 540.0f }, { 1920.0f, 1080.0f } };
    unsigned c;
    int scanning;

    for (c = 0; c < sizeof(sizes) / sizeof(sizes[0]); c++)
    for (scanning = 0; scanning <= 1; scanning++) {
        struct fm_layout l = fm_layout_for(sizes[c][0], sizes[c][1], scanning);
        Rectangle all[18];
        /* The rows the two field panels draw, which used to run off the
           bottom of both at 1000x540 and below. */
        check_panel_rows("fm signal panel", l.signal_panel,
                         FM_PANEL_CAPTION_DROP, FM_PANEL_ROW_HEIGHT, 0.0f,
                         0.50f, 128.0f, sizes[c][0], sizes[c][1]);
        check_panel_rows("fm station panel", l.station_panel,
                         FM_PANEL_CAPTION_DROP, FM_PANEL_ROW_HEIGHT, 0.0f,
                         0.50f, 128.0f, sizes[c][0], sizes[c][1]);
        const char *names[18];
        int n = 0, a, b, i;

        all[n] = l.frequency_field; names[n++] = "frequency";
        all[n] = l.tune_button;     names[n++] = "tune";
        all[n] = l.scan_button;     names[n++] = "scan";
        all[n] = l.play_button;     names[n++] = "play";
        all[n] = l.view_toggle;     names[n++] = "view toggle";
        all[n] = l.waterfall;       names[n++] = "waterfall";
        if (scanning) {
            all[n] = l.scan_list;   names[n++] = "scan list";
        }
        all[n] = l.signal_panel;    names[n++] = "signal";
        all[n] = l.station_panel;   names[n++] = "station";
        all[n] = l.funnel_panel;    names[n++] = "funnel";

        for (a = 0; a < n; a++)
            for (b = a + 1; b < n; b++)
                check_msg(!overlaps(all[a], all[b]),
                          "%.0fx%.0f: '%s' overlaps '%s'\n", sizes[c][0],
                          sizes[c][1], names[a], names[b]);

        for (a = 0; a < n; a++) {
            check_msg(all[a].x >= 0.0f &&
                      all[a].x + all[a].width <= sizes[c][0] + 0.01f,
                      "%.0fx%.0f: '%s' runs off the side\n", sizes[c][0],
                      sizes[c][1], names[a]);
            check_msg(all[a].y + all[a].height <= sizes[c][1] + 0.01f,
                      "%.0fx%.0f: '%s' runs off the bottom\n", sizes[c][0],
                      sizes[c][1], names[a]);
            check_msg(all[a].width > 0.0f && all[a].height > 0.0f,
                      "%.0fx%.0f: '%s' has no area\n", sizes[c][0],
                      sizes[c][1], names[a]);
        }

        /* The three panels share a row: same top, same height, or one of them
           is a different shape from its neighbours for no reason a reader can
           see. */
        check_msg(l.signal_panel.y == l.station_panel.y &&
                  l.station_panel.y == l.funnel_panel.y,
                  "%.0fx%.0f: the three panels are not on one row\n",
                  sizes[c][0], sizes[c][1]);
        check_msg(l.signal_panel.height == l.funnel_panel.height,
                  "%.0fx%.0f: the panels are different heights\n",
                  sizes[c][0], sizes[c][1]);
        /* And they are below the waterfall, not over it. */
        check_msg(l.signal_panel.y >= l.waterfall.y + l.waterfall.height,
                  "%.0fx%.0f: the panels start above the waterfall's bottom\n",
                  sizes[c][0], sizes[c][1]);
        /* The controls clear the chrome the header owns down to y = 92. */
        check_msg(l.frequency_field.y >= 92.0f,
                  "%.0fx%.0f: the controls are under the header chrome\n",
                  sizes[c][0], sizes[c][1]);

        /*
         * The analysis arrangement: four charts that tile the same space,
         * checked against each other and against the controls above them.
         * Not against the signal arrangement's panels -- the two are never
         * drawn together, and asserting that would forbid the one thing this
         * layout is supposed to do.
         */
        {
            /* Sized with room rather than to fit: an array overrun here
               reports whatever was next on the stack, which it did -- as
               "(null) overlaps (null)". */
            Rectangle charts[12];
            const char *chart_names[12];
            int cn = 0, x, y2;

            for (i = 0; i < FM_LAYOUT_CHARTS; i++) {
                charts[cn] = l.chart[i];
                chart_names[cn++] = "chart";
            }
            charts[cn] = l.frequency_field; chart_names[cn++] = "frequency";
            charts[cn] = l.view_toggle;     chart_names[cn++] = "view toggle";

            for (x = 0; x < cn; x++)
                for (y2 = x + 1; y2 < cn; y2++)
                    check_msg(!overlaps(charts[x], charts[y2]),
                              "%.0fx%.0f analysis: '%s' overlaps '%s'\n",
                              sizes[c][0], sizes[c][1], chart_names[x],
                              chart_names[y2]);
            for (x = 0; x < FM_LAYOUT_CHARTS; x++) {
                check_msg(l.chart[x].width > 0.0f && l.chart[x].height > 0.0f,
                          "%.0fx%.0f: chart %d has no area\n", sizes[c][0],
                          sizes[c][1], x);
                check_msg(l.chart[x].x + l.chart[x].width <=
                              sizes[c][0] + 0.01f,
                          "%.0fx%.0f: chart %d runs off the side\n",
                          sizes[c][0], sizes[c][1], x);
                check_msg(l.chart[x].y + l.chart[x].height <=
                              sizes[c][1] + 0.01f,
                          "%.0fx%.0f: chart %d runs off the bottom\n",
                          sizes[c][0], sizes[c][1], x);
            }
            /*
             * The scan list sits beside the waterfall, not over it and not
             * instead of it: the list says which carriers the band holds and
             * the waterfall says what the one being listened to looks like,
             * and choosing from the list without the second is choosing
             * blind.
             */
            if (scanning) {
                check_msg(!overlaps(l.scan_list, l.waterfall),
                          "%.0fx%.0f: the scan list is over the waterfall\n",
                          sizes[c][0], sizes[c][1]);
                check_msg(l.scan_list.y == l.waterfall.y &&
                          l.scan_list.height == l.waterfall.height,
                          "%.0fx%.0f: the list and the waterfall are not on "
                          "one row\n", sizes[c][0], sizes[c][1]);
                check_msg(l.scan_list.width > 0.0f && l.waterfall.width > 0.0f,
                          "%.0fx%.0f: one of them has no width\n",
                          sizes[c][0], sizes[c][1]);
                check_msg(l.scan_list.width + l.waterfall.width <
                              sizes[c][0],
                          "%.0fx%.0f: together they are wider than the "
                          "window\n", sizes[c][0], sizes[c][1]);
            } else {
                /* With no scan, the waterfall has the row to itself. */
                check_msg(l.scan_list.width == 0.0f,
                          "%.0fx%.0f: a scan list with no scan\n",
                          sizes[c][0], sizes[c][1]);
            }

            /* The list must hold rows at every size, or a scan finds
               stations nobody can click. */
            if (scanning) {
                int fits = row_list_rows(l.scan_list, FM_SCAN_LIST_METRICS);
                check_msg(fits >= 3,
                          "%.0fx%.0f: the scan list holds only %d rows\n",
                          sizes[c][0], sizes[c][1], fits);
            }
        }
    }
}

/*
 * The Scope's control row.
 *
 * Its first version put the centre frequency in a field that was never filled
 * in, because "focused" happened to be the zero value the state initialises
 * to. That one is a check below rather than here -- it is not geometry -- but
 * the row is the reason this block exists at all: it is the first thing ever
 * drawn between the statistics and the chart, and there was nothing asserting
 * the chart moved out of its way.
 */
static void check_scope_header(void) {
    static const struct { float width, height; } sizes[] = {
        { 1100.0f, 720.0f }, { 1280.0f, 800.0f },
        { 1500.0f, 950.0f }, { 1920.0f, 1080.0f }
    };
    size_t n;

    for (n = 0; n < sizeof(sizes) / sizeof(sizes[0]); n++) {
        float width = sizes[n].width, height = sizes[n].height;
        struct scope_header_layout l = scope_header_layout_for(width, 1);
        Rectangle all[6];
        int count = 0, a, b;

        all[count++] = l.start_field;
        all[count++] = l.centre_field;
        all[count++] = l.end_field;
        if (l.fft_next.width > 0.0f) {
            all[count++] = l.fft_previous;
            all[count++] = l.fft_value;
            all[count++] = l.fft_next;
        }

        for (a = 0; a < count; a++) {
            check_msg(all[a].x >= 0.0f,
                      "%.0fx%.0f control %d starts off the left edge\n",
                      width, height, a);
            check_msg(all[a].x + all[a].width <= width,
                      "%.0fx%.0f control %d runs past the right edge\n",
                      width, height, a);
            for (b = a + 1; b < count; b++)
                if (overlaps(all[a], all[b]))
                    check_msg(0, "%.0fx%.0f control %d overlaps %d\n",
                              width, height, a, b);
        }

        /* start, centre, end -- in the order they appear on the axis. */
        check_msg(l.start_field.x < l.centre_field.x,
                  "%.0fx%.0f start is not left of centre\n", width, height);
        check_msg(l.centre_field.x < l.end_field.x,
                  "%.0fx%.0f centre is not left of end\n", width, height);

        /* Every label has somewhere to go. The drawing right-aligns into the
           gap, so a field flush against the one before it would have its
           caption drawn over that field's contents. */
        check_msg(l.centre_field.x - (l.start_field.x + l.start_field.width) >=
                      l.label_gap * 2.0f,
                  "%.0fx%.0f no room for the centre label\n", width, height);
        check_msg(l.end_field.x - (l.centre_field.x + l.centre_field.width) >=
                      l.label_gap * 2.0f,
                  "%.0fx%.0f no room for the end label\n", width, height);

        /* And the chart clears the row. This is the one that would have
           caught a row added above a plot that did not move down. */
        check_msg(SCOPE_ROW_Y + SCOPE_ROW_H <= SCOPE_ROW_BOTTOM,
                  "the control row overruns what the plot leaves it\n");
    }

    /* A view with no frequency axis shows the centre alone, and shows it at
       the left rather than leaving a hole where start would have been. */
    {
        struct scope_header_layout l = scope_header_layout_for(1500.0f, 0);
        check_true("no window, no edge fields", l.has_window == 0);
        check_close("start is not drawn", (double)l.start_field.width, 0.0, 0.01);
        check_close("nor the stepper", (double)l.fft_next.width, 0.0, 0.01);
        check_true("and the centre moves to the left",
                   l.centre_field.x <
                       scope_header_layout_for(1500.0f, 1).centre_field.x);
    }
}

/*
 * scope_plot_split() -- the combined Spectrum+Waterfall view's one plot
 * rectangle divided into a spectrum half on top and a waterfall half below,
 * with a gap between them. No test covered calculate_plot() or this split
 * before: calculate_plot() itself needs a window (GetScreenWidth()), but the
 * split it feeds does not, so this pins the split's own arithmetic against a
 * handful of plot rectangles built by hand.
 */
static void check_scope_plot_split(void) {
    static const Rectangle plots[] = {
        { 16.0f, 90.0f, 1468.0f, 615.0f },   /* the default window, roughly */
        { 16.0f, 90.0f, 300.0f, 40.0f },     /* squeezed to almost nothing */
        { 0.0f, 0.0f, 100.0f, 2.0f }         /* smaller than the gap itself */
    };
    size_t p;

    for (p = 0; p < sizeof(plots) / sizeof(plots[0]); p++) {
        Rectangle plot = plots[p];
        struct scope_plot_layout l = scope_plot_split(plot);
        char name[96];

        snprintf(name, sizeof(name), "plot %zu: same x", p);
        check_close(name, (double)l.spectrum.x, (double)plot.x, 0.01);
        snprintf(name, sizeof(name), "plot %zu: same width", p);
        check_close(name, (double)l.spectrum.width, (double)plot.width, 0.01);
        snprintf(name, sizeof(name), "plot %zu: waterfall shares the x", p);
        check_close(name, (double)l.waterfall.x, (double)plot.x, 0.01);
        snprintf(name, sizeof(name), "plot %zu: and the width", p);
        check_close(name, (double)l.waterfall.width, (double)plot.width, 0.01);

        snprintf(name, sizeof(name), "plot %zu: spectrum starts at the top",
                 p);
        check_close(name, (double)l.spectrum.y, (double)plot.y, 0.01);
        snprintf(name, sizeof(name), "plot %zu: waterfall below the spectrum",
                 p);
        check_true(name, l.waterfall.y >= l.spectrum.y + l.spectrum.height);
        snprintf(name, sizeof(name), "plot %zu: neither is empty", p);
        check_true(name, l.spectrum.height >= 1.0f &&
                             l.waterfall.height >= 1.0f);
        snprintf(name, sizeof(name), "plot %zu: waterfall ends at the plot", p);
        check_true(name,
                   l.waterfall.y + l.waterfall.height <= plot.y + plot.height +
                                                              0.01f);
    }
}

/*
 * What a field says. Trailing rubbish is the case worth having: strtod stops
 * at the first character it cannot use, so "948.4x" parses as 948.4 and a
 * field that accepted it would retune somewhere nobody typed.
 */
static void check_scope_fields(void) {
    check_close("a plain frequency", scope_field_hz("948.4"), 948.4e6, 1.0);
    check_close("and a whole one", scope_field_hz("100"), 100e6, 1.0);
    check_true("an empty field is not one", scope_field_hz("") < 0.0);
    check_true("nor a lone point", scope_field_hz(".") < 0.0);
    check_true("nor half-typed", scope_field_hz("948.") >= 0.0);
    check_true("trailing rubbish is refused", scope_field_hz("948.4x") < 0.0);
    check_true("so is leading", scope_field_hz("x948.4") < 0.0);
    check_true("and zero is not a frequency", scope_field_hz("0") < 0.0);
    check_true("nor a negative one", scope_field_hz("-10") < 0.0);
}

/*
 * The Settings panel.
 *
 * The reason this block exists is a caption: the resolution row went in at
 * y + 262 where the checkbox above runs to y + 272, it shipped in a build,
 * and a screenshot was the only thing that could say so. check-layout had
 * never seen this screen -- and the panel's ten rectangles were each written
 * out twice, once in the input handler and once in the draw, with nothing but
 * simultaneous editing keeping the two copies equal.
 */
static void check_settings_panel(void) {
    static const struct { float width, height; } sizes[] = {
        { 1100.0f, 720.0f }, { 1280.0f, 800.0f },
        { 1500.0f, 950.0f }, { 1920.0f, 1080.0f }
    };
    static const char *names[] = {
        "ppm", "gain_previous", "gain_value", "gain_next",
        "dc_toggle", "drift_toggle", "fft_previous", "fft_value", "fft_next",
        "cancel", "apply"
    };
    size_t n;

    for (n = 0; n < sizeof(sizes) / sizeof(sizes[0]); n++) {
        float width = sizes[n].width, height = sizes[n].height;
        struct settings_layout l = settings_layout_for(width, height);
        Rectangle all[11];
        int count = 0, a, b;

        all[count++] = l.ppm;
        all[count++] = l.gain_previous;
        all[count++] = l.gain_value;
        all[count++] = l.gain_next;
        all[count++] = l.dc_toggle;
        all[count++] = l.drift_toggle;
        all[count++] = l.fft_previous;
        all[count++] = l.fft_value;
        all[count++] = l.fft_next;
        all[count++] = l.cancel;
        all[count++] = l.apply;

        for (a = 0; a < count; a++) {
            /* Everything inside the panel. The controls are positioned from
               it, so a row added past the bottom runs out of the panel rather
               than over another control -- which makes this the check that
               catches the next row, not the last one. */
            check_msg(all[a].x >= l.panel.x &&
                          all[a].x + all[a].width <= l.panel.x + l.panel.width,
                      "%.0fx%.0f '%s' is outside the panel horizontally\n",
                      width, height, names[a]);
            check_msg(all[a].y >= l.panel.y &&
                          all[a].y + all[a].height <=
                              l.panel.y + l.panel.height,
                      "%.0fx%.0f '%s' is outside the panel vertically\n",
                      width, height, names[a]);
            for (b = a + 1; b < count; b++)
                if (overlaps(all[a], all[b]))
                    check_msg(0, "%.0fx%.0f '%s' overlaps '%s'\n", width,
                              height, names[a], names[b]);
        }

        /*
         * And every caption clears whatever is above it. This is the one the
         * panel actually got wrong, and comparing controls alone cannot see
         * it: a caption is not a control, so two rows can be a comfortable
         * distance apart while the lower one's caption sits on the upper one.
         *
         * Four controls carry a caption above them. The two checkboxes label
         * themselves to the right and the buttons carry their text inside, so
         * asking those for a caption would be asking about a rectangle
         * nothing draws into.
         */
        {
            Rectangle captioned[3];
            const char *captioned_names[3] = { "ppm", "gain", "resolution" };
            int c;

            captioned[0] = l.ppm;
            captioned[1] = l.gain_previous;
            captioned[2] = l.fft_previous;

            for (c = 0; c < 3; c++) {
                Rectangle caption = settings_caption_of(captioned[c]);
                check_msg(caption.y >= l.panel.y,
                          "%.0fx%.0f '%s' caption is above the panel\n",
                          width, height, captioned_names[c]);
                for (b = 0; b < count; b++)
                    if (overlaps(caption, all[b]))
                        check_msg(0, "%.0fx%.0f '%s' caption lands on '%s'\n",
                                  width, height, captioned_names[c],
                                  names[b]);
            }
        }

        /* The rejection message has a line of its own. It used to be drawn at
           a fixed offset from the panel's top, which put it straight onto the
           resolution caption the moment that row was added. */
        check_msg(l.error.y >= l.fft_next.y + l.fft_next.height,
                  "%.0fx%.0f the error line is up among the controls\n",
                  width, height);
        for (a = 0; a < count; a++)
            if (overlaps(l.error, all[a]) && a < count - 2)
                check_msg(0, "%.0fx%.0f the error line lands on '%s'\n",
                          width, height, names[a]);

        /* The panel is centred on the screen, which is what makes it an
           overlay rather than a corner of one. */
        check_close("centred horizontally",
                    (double)(l.panel.x + l.panel.width / 2.0f),
                    (double)width / 2.0, 0.51);
        check_close("centred vertically",
                    (double)(l.panel.y + l.panel.height / 2.0f),
                    (double)height / 2.0, 0.51);

        /* The buttons clear the last row: the failure that made this panel
           420 px tall, worked out by hand and then asserted by nobody. */
        check_msg(l.apply.y > l.fft_next.y + l.fft_next.height,
                  "%.0fx%.0f the buttons overlap the resolution row\n",
                  width, height);
        check_msg(l.cancel.x + l.cancel.width < l.apply.x,
                  "%.0fx%.0f Cancel runs into Apply\n", width, height);
    }

    /* The panel is the same size whatever the screen is: it is a fixed dialog
       that moves, not one that stretches. A screen too small for it is a real
       case and it stays whole rather than being squashed. */
    {
        struct settings_layout small = settings_layout_for(600.0f, 400.0f);
        struct settings_layout large = settings_layout_for(1920.0f, 1080.0f);
        check_close("the panel keeps its width", (double)small.panel.width,
                    (double)large.panel.width, 0.01);
        check_close("and its height", (double)small.panel.height,
                    (double)large.panel.height, 0.01);
    }
}

/*
 * The signature in the corner, and the version it carries.
 *
 * Two things worth pinning. The corner is the one place on screen every view
 * reaches -- the charts run to within about sixty pixels of the bottom -- so
 * it has to stay inside the window and clear of what the chrome draws. And
 * the version has to stay a version: SemVer is three dot-separated numbers
 * and nothing else, and a string that quietly stopped being one would still
 * render perfectly in the corner while breaking anything that parses it.
 */
static void check_footer_and_version(void) {
    static const struct { float width, height; } sizes[] = {
        { 900.0f, 600.0f }, { 1100.0f, 720.0f },
        { 1500.0f, 950.0f }, { 1920.0f, 1080.0f }
    };
    size_t n;

    for (n = 0; n < sizeof(sizes) / sizeof(sizes[0]); n++) {
        float width = sizes[n].width, height = sizes[n].height;
        struct chrome_layout l = chrome_layout_for(width, height);
        int i;

        check_msg(l.footer.x >= 0.0f &&
                      l.footer.x + l.footer.width <= width,
                  "%.0fx%.0f the signature runs off the side\n", width,
                  height);
        check_msg(l.footer.y >= 0.0f &&
                      l.footer.y + l.footer.height <= height,
                  "%.0fx%.0f the signature runs off the bottom\n", width,
                  height);
        /* Bottom right, not merely somewhere: it is a corner or it is
           clutter. */
        check_msg(l.footer.x + l.footer.width > width * 0.6f,
                  "%.0fx%.0f the signature is not in the right corner\n",
                  width, height);
        check_msg(l.footer.y > height * 0.8f,
                  "%.0fx%.0f the signature is not at the bottom\n", width,
                  height);
        check_msg(l.notice.x >= 0.0f && l.notice.width > width * 0.5f &&
                      !overlaps(l.notice, l.footer),
                  "%.0fx%.0f the recording notice meets the signature\n",
                  width, height);
        /* And clear of the chrome above it. */
        check_msg(!overlaps(l.footer, l.settings_button) &&
                      !overlaps(l.footer, l.calibration_button),
                  "%.0fx%.0f the signature lands on a chrome button\n",
                  width, height);
        for (i = 0; i < TAB_COUNT; i++)
            if (overlaps(l.footer, chrome_tab_rect(&l, i)))
                check_msg(0, "%.0fx%.0f the signature lands on tab %d\n",
                          width, height, i);
    }

    /* The version is three numbers, in order, with a leading v. Parsed rather
       than compared to a literal, so bumping it does not mean editing a
       check -- the shape is the invariant, not the value. */
    {
        const char *v = SDRPROBE_VERSION;
        int major = -1, minor = -1, patch = -1, consumed = 0;

        check_true("the version begins with v", v[0] == 'v');
        check_int("and is three dot-separated numbers",
                  sscanf(v + 1, "%d.%d.%d%n", &major, &minor, &patch,
                         &consumed), 3);
        check_true("with nothing after them",
                   consumed > 0 && v[1 + consumed] == '\0');
        check_true("none of them negative",
                   major >= 0 && minor >= 0 && patch >= 0);
        check_int("and the string agrees with the numbers it is built from",
                  major, SDRPROBE_VERSION_MAJOR);
        check_int("minor too", minor, SDRPROBE_VERSION_MINOR);
        check_int("and patch", patch, SDRPROBE_VERSION_PATCH);
    }

    /* The signature is the contact and the version, in that order, so what a
       screenshot shows and what --version prints cannot drift apart. */
    {
        const char *sig = SDRPROBE_SIGNATURE;
        check_true("the signature leads with the contact",
                   strncmp(sig, SDRPROBE_CONTACT,
                           strlen(SDRPROBE_CONTACT)) == 0);
        check_true("and ends with the version",
                   strstr(sig, SDRPROBE_VERSION) != NULL);
    }
}

/*
 * The channel scan overlay's two buttons, and the help overlay.
 *
 * Two rectangles is not much, and that is the point: they were declared once
 * in the draw and again in the input handler with the same four literals in
 * both. Two is where the Settings panel started.
 */
static void check_scan_and_help(void) {
    static const struct { float width, height; } sizes[] = {
        { 900.0f, 600.0f }, { 1100.0f, 720.0f },
        { 1500.0f, 950.0f }, { 1920.0f, 1080.0f }
    };
    size_t n;

    for (n = 0; n < sizeof(sizes) / sizeof(sizes[0]); n++) {
        float width = sizes[n].width, height = sizes[n].height;
        struct scan_layout s = scan_layout_for(width);
        struct help_layout h = help_layout_for(width, height);
        struct chrome_layout c = chrome_layout_for(width, height);
        int i, j;

        /* Scan: on screen, apart, and Rescan to the left of Back. */
        check_msg(s.rescan.x >= 0.0f && s.back.x + s.back.width <= width,
                  "%.0fx%.0f a scan button is off screen\n", width, height);
        check_msg(!overlaps(s.rescan, s.back),
                  "%.0fx%.0f Rescan runs into Back\n", width, height);
        check_msg(s.rescan.x + s.rescan.width <= s.back.x,
                  "%.0fx%.0f Rescan is not left of Back\n", width, height);
        /*
         * They sit exactly where the chrome's Settings button does, and that
         * is fine rather than a collision: the scan overlay is drawn instead
         * of the chrome, not over it, and owns the input while it is up. Said
         * here because it looks like a bug until you check, and the next
         * person to add a button in that corner should know which it is.
         */
        check_msg(overlaps(s.back, c.settings_button),
                  "%.0fx%.0f the scan buttons have moved out of the chrome's "
                  "corner; if the overlay now draws the chrome too, this "
                  "check is the wrong way round\n", width, height);

        /* Help: the panel holds everything, and nothing inside it collides. */
        check_msg(h.panel.x >= 0.0f && h.panel.y >= 0.0f,
                  "%.0fx%.0f the help panel starts off screen\n", width,
                  height);
        check_msg(!overlaps(h.body, h.close),
                  "%.0fx%.0f the help body runs under its close button\n",
                  width, height);
        for (i = 0; i < HELP_TOPIC_COUNT; i++) {
            check_msg(!overlaps(h.entry[i], h.body),
                      "%.0fx%.0f topic %d overlaps the body\n", width, height,
                      i);
            check_msg(!overlaps(h.entry[i], h.close),
                      "%.0fx%.0f topic %d overlaps the close button\n", width,
                      height, i);
            for (j = i + 1; j < HELP_TOPIC_COUNT; j++)
                if (overlaps(h.entry[i], h.entry[j]))
                    check_msg(0, "%.0fx%.0f topics %d and %d overlap\n",
                              width, height, i, j);
        }
        /*
         * Every topic is reachable. The sidebar is a fixed column of fifteen
         * entries in a panel that shrinks with the window, so the last ones
         * are what fall off the bottom -- and a topic drawn past the panel is
         * one nobody can click.
         */
        check_msg(h.entry[HELP_TOPIC_COUNT - 1].y +
                          h.entry[HELP_TOPIC_COUNT - 1].height <=
                      h.panel.y + h.panel.height,
                  "%.0fx%.0f the last help topic is below the panel\n", width,
                  height);
        /* And the body, which scrolls, stays inside it. */
        check_msg(h.body.x + h.body.width <= h.panel.x + h.panel.width &&
                      h.body.y + h.body.height <= h.panel.y + h.panel.height,
                  "%.0fx%.0f the help body runs outside the panel\n", width,
                  height);
    }
}

/*
 * The TETRA decode view.
 *
 * check-layout compares rectangles and cannot see two panels drawing into the
 * same one, so overlap is the thing to assert here -- it is exactly what a
 * screenshot catches and arithmetic does not, unless the arithmetic is asked.
 * overlaps() is already defined above, for the same reason.
 */
static void test_tetra_layout(void) {
    static const struct { float width, height; const char *name; } windows[] = {
        { 936.0f, 1018.0f, "the default window" },
        { 1920.0f, 1080.0f, "a wide one" },
        { 800.0f, 600.0f, "a small one" },
        { 640.0f, 480.0f, "smaller than anything sensible" }
    };
    size_t w;

    for (w = 0; w < sizeof(windows) / sizeof(*windows); w++) {
        struct tetra_layout l = tetra_layout_for(windows[w].width,
                                                 windows[w].height);
        char name[96];

        /* The identity panel's five fields, which needed 146 px in a panel
           holding 133 at 1000x540 and were drawn off its bottom edge. */
        check_panel_rows("tetra identity", l.identity,
                         TETRA_PANEL_CAPTION_DROP, TETRA_PANEL_ROW_HEIGHT,
                         0.0f, 0.0f, 0.0f, windows[w].width,
                         windows[w].height);

        snprintf(name, sizeof(name), "%s: the toggle is on screen",
                 windows[w].name);
        check_true(name, l.view_toggle.x + l.view_toggle.width <=
                             windows[w].width);
        snprintf(name, sizeof(name), "%s: the header stops before the toggle",
                 windows[w].name);
        check_true(name, l.header_right <= l.view_toggle.x);
        snprintf(name, sizeof(name), "%s: and starts before it stops",
                 windows[w].name);
        check_true(name, l.header_left < l.header_right);

        /* The four analysis panels must not share a pixel. */
        snprintf(name, sizeof(name), "%s: constellation clear of the profile",
                 windows[w].name);
        check_true(name, !overlaps(l.constellation, l.profile));
        snprintf(name, sizeof(name), "%s: charts clear of the identity",
                 windows[w].name);
        check_true(name, !overlaps(l.constellation, l.identity) &&
                             !overlaps(l.profile, l.identity));
        snprintf(name, sizeof(name), "%s: charts clear of the log",
                 windows[w].name);
        check_true(name, !overlaps(l.constellation, l.log_split) &&
                             !overlaps(l.profile, l.log_split));
        snprintf(name, sizeof(name), "%s: identity clear of the log",
                 windows[w].name);
        check_true(name, !overlaps(l.identity, l.log_split));
        snprintf(name, sizeof(name), "%s: nothing under the toggle",
                 windows[w].name);
        check_true(name, !overlaps(l.view_toggle, l.log_full) &&
                             !overlaps(l.view_toggle, l.waterfall) &&
                             !overlaps(l.waterfall, l.log_full) &&
                             !overlaps(l.view_toggle, l.constellation) &&
                             !overlaps(l.view_toggle, l.profile));

        /* The constellation is square, or the four phase steps are drawn on an
           ellipse and read as drift that is not there. */
        snprintf(name, sizeof(name), "%s: the constellation is square",
                 windows[w].name);
        check_msg(fabsf(l.constellation.width - l.constellation.height) < 0.5f,
                  "%s: %.1f by %.1f\n", windows[w].name,
                  (double)l.constellation.width,
                  (double)l.constellation.height);

        /* Every panel has room to draw something. */
        snprintf(name, sizeof(name), "%s: every panel has positive size",
                 windows[w].name);
        check_true(name, l.waterfall.width > 0.0f && l.waterfall.height > 0.0f &&
                             l.log_full.width > 0.0f && l.log_full.height > 0.0f &&
                             l.identity.width > 0.0f &&
                             l.identity.height > 0.0f &&
                             l.profile.width > 0.0f &&
                             l.profile.height > 0.0f &&
                             l.log_split.width > 0.0f &&
                             l.log_split.height > 0.0f);
    }
}


/*
 * The startup form.
 *
 * ADR-0024, and the reason it gets the full treatment: it is the first screen
 * an operator sees and the only one that is modal, so a control that lands
 * off the panel is a session that cannot be started rather than a panel that
 * looks wrong.
 */
static void check_startup(void) {
    static const float sizes[][2] = { { 1100.0f, 720.0f }, { 1280.0f, 800.0f },
                                      { 1920.0f, 1080.0f }, { 900.0f, 600.0f },
                                      { 640.0f, 400.0f } };
    unsigned c;

    for (c = 0; c < sizeof(sizes) / sizeof(sizes[0]); c++) {
        float w = sizes[c][0];
        float h = sizes[c][1];
        struct startup_layout l = startup_layout_for(w, h);
        Rectangle all[16];
        const char *names[16];
        int n = 0, a, b, i;

        for (i = 0; i < STARTUP_FIELD_COUNT; i++) {
            all[n] = l.field[i];      names[n++] = "field";
            all[n] = l.field_menu[i]; names[n++] = "field menu";
        }
        all[n] = l.gain_down;  names[n++] = "gain down";
        all[n] = l.gain_value; names[n++] = "gain value";
        all[n] = l.gain_up;    names[n++] = "gain up";
        all[n] = l.band_down;  names[n++] = "band down";
        all[n] = l.band_value; names[n++] = "band value";
        all[n] = l.band_up;    names[n++] = "band up";
        all[n] = l.report;     names[n++] = "report";
        all[n] = l.skip;       names[n++] = "skip";
        all[n] = l.cont;       names[n++] = "continue";

        for (i = 0; i < n; i++) {
            check_msg(inside(all[i], w, h),
                      "%.0fx%.0f: startup %s leaves the window\n", w, h,
                      names[i]);
            /* And inside the panel, which is the stronger claim: a control
               drawn on the dimmed background behind a modal form reads as
               belonging to the screen underneath it. */
            check_msg(all[i].x >= l.panel.x - 0.01f &&
                          all[i].y >= l.panel.y - 0.01f &&
                          all[i].x + all[i].width <=
                              l.panel.x + l.panel.width + 0.01f &&
                          all[i].y + all[i].height <=
                              l.panel.y + l.panel.height + 0.01f,
                      "%.0fx%.0f: startup %s leaves the panel\n", w, h,
                      names[i]);
        }
        for (a = 0; a < n; a++)
            for (b = a + 1; b < n; b++)
                check_msg(!overlaps(all[a], all[b]),
                          "%.0fx%.0f: startup %s overlaps %s\n", w, h,
                          names[a], names[b]);

        check_msg(inside(l.panel, w, h),
                  "%.0fx%.0f: the startup panel leaves the window\n", w, h);
        check_msg(inside(l.status, w, h),
                  "%.0fx%.0f: the startup status line leaves the window\n",
                  w, h);
        /* Skip sits left of Continue and they do not touch. */
        check_msg(l.skip.x + l.skip.width <= l.cont.x + 0.01f,
                  "%.0fx%.0f: the startup buttons run together\n", w, h);
        /* And the rows of the report panel, which is where adding three to a
           capacity has to fail. */
        check_panel_rows("startup report", l.report,
                         STARTUP_REPORT_CAPTION_DROP,
                         STARTUP_REPORT_ROW_HEIGHT,
                         STARTUP_REPORT_FOOTER_HEIGHT,
                         STARTUP_REPORT_GUTTER_FRACTION,
                         STARTUP_REPORT_GUTTER_CAP, w, h);
        check_msg(l.report_rows.capacity > 0,
                  "%.0fx%.0f: the startup report holds no rows\n", w, h);
    }
}

static void test_srd_layout(void) {
    static const struct { float width, height; const char *name; } windows[] = {
        { 936.0f, 1018.0f, "the default window" },
        { 1920.0f, 1080.0f, "a wide one" },
        { 800.0f, 600.0f, "a small one" },
        { 640.0f, 480.0f, "smaller than anything sensible" }
    };
    size_t w;

    for (w = 0; w < sizeof(windows) / sizeof(*windows); w++) {
        struct srd_layout l = srd_layout_for(windows[w].width,
                                             windows[w].height);
        char name[96];

        snprintf(name, sizeof(name), "srd %s: toggle on screen", windows[w].name);
        check_true(name, l.view_toggle.x + l.view_toggle.width <= windows[w].width);

        snprintf(name, sizeof(name), "srd %s: header stops before toggle", windows[w].name);
        check_true(name, l.header_right <= l.view_toggle.x);

        snprintf(name, sizeof(name), "srd %s: envelope clear of chips", windows[w].name);
        check_true(name, !overlaps(l.envelope, l.chips));

        snprintf(name, sizeof(name), "srd %s: identity clear of log", windows[w].name);
        check_true(name, !overlaps(l.identity, l.log_split));

        snprintf(name, sizeof(name), "srd %s: upper row clear of lower row", windows[w].name);
        check_true(name, !overlaps(l.envelope, l.identity) &&
                         !overlaps(l.chips, l.log_split));

        /* The waterfall, record button and duration field: each on screen,
           clear of the others, and clear of the widened toggle -- the three
           controls added beside the log/analysis toggle. */
        snprintf(name, sizeof(name), "srd %s: record field on screen",
                 windows[w].name);
        check_true(name, l.record_seconds.x >= 0.0f &&
                         l.record_seconds.x + l.record_seconds.width <=
                             windows[w].width);

        snprintf(name, sizeof(name), "srd %s: record button on screen",
                 windows[w].name);
        check_true(name, l.record_button.x + l.record_button.width <=
                             windows[w].width);

        snprintf(name, sizeof(name),
                 "srd %s: record field, button and toggle in order, clear of each other",
                 windows[w].name);
        check_true(name,
                  l.record_seconds.x + l.record_seconds.width <=
                      l.record_button.x + 0.01f &&
                  l.record_button.x + l.record_button.width <=
                      l.view_toggle.x + 0.01f);

        snprintf(name, sizeof(name), "srd %s: header stops before record field",
                 windows[w].name);
        check_true(name, l.header_right <= l.record_seconds.x);

        snprintf(name, sizeof(name), "srd %s: waterfall on screen",
                 windows[w].name);
        check_true(name, l.waterfall.x >= 0.0f && l.waterfall.y >= 0.0f &&
                         l.waterfall.x + l.waterfall.width <=
                             windows[w].width + 0.01f &&
                         l.waterfall.y + l.waterfall.height <=
                             windows[w].height + 0.01f);

        snprintf(name, sizeof(name), "srd %s: waterfall clear of log_full",
                 windows[w].name);
        check_true(name, !overlaps(l.waterfall, l.log_full));

        snprintf(name, sizeof(name), "srd %s: waterfall above log_full",
                 windows[w].name);
        check_true(name, l.waterfall.y + l.waterfall.height <= l.log_full.y);

        /* The retune affordance: on screen, clear of the header text, and
           shown on the same row the transmission count/error would occupy,
           the way ADS-B's own retune button sits beside its header line. */
        snprintf(name, sizeof(name), "srd %s: retune button on screen",
                 windows[w].name);
        check_true(name, l.retune_button.x >= 0.0f &&
                         l.retune_button.x + l.retune_button.width <=
                             windows[w].width);

        /*
         * Against Auto-save, which is the leftmost control on that row --
         * not against `record_seconds`, which is what this compared with
         * until 2026-09-15. Auto-save was added to record_seconds' left
         * afterwards and the assertion did not follow, so a 220 px retune
         * button at x=22 ran to 242 while Auto-save sat at 220: **an overlap
         * at 640x480 with a green check-layout**, which is the exact fault
         * check-layout exists to catch.
         */
        snprintf(name, sizeof(name),
                 "srd %s: retune button clear of the record row",
                 windows[w].name);
        check_true(name, l.retune_button.width <= 0.0f ||
                         l.retune_button.x + l.retune_button.width <=
                             l.auto_save_button.x + 0.01f);

        /*
         * The tuning group: an arrow, a field and an arrow, in that order,
         * clear of each other and of everything to their right.
         */
        snprintf(name, sizeof(name), "srd %s: tuning group is in order",
                 windows[w].name);
        check_true(name,
                   l.freq_down.x + l.freq_down.width <= l.freq_field.x + 0.01f &&
                   l.freq_field.x + l.freq_field.width <= l.freq_up.x + 0.01f);

        snprintf(name, sizeof(name), "srd %s: tuning group is on screen",
                 windows[w].name);
        check_true(name, l.freq_down.x >= 0.0f &&
                         l.freq_up.x + l.freq_up.width <= windows[w].width);

        /*
         * After the group *and* after the "MHz" that follows it. The unit
         * label is part of the group's footprint even though it is text
         * rather than a rectangle: drawn at a bare offset and left out of the
         * layout, it ran straight into the transmission count -- a collision
         * check-layout could not see, because nothing in the layout knew the
         * label was there.
         */
        snprintf(name, sizeof(name),
                 "srd %s: the second header line starts after the tuning group",
                 windows[w].name);
        check_true(name,
                   l.header_right - l.header_second_left <= 0.01f ||
                   l.header_second_left >=
                       l.freq_up.x + l.freq_up.width + SRD_FREQ_UNIT_W);

        snprintf(name, sizeof(name),
                 "srd %s: tuning group clear of the record row",
                 windows[w].name);
        check_true(name, l.freq_up.x + l.freq_up.width <=
                             l.auto_save_button.x + 0.01f);

        snprintf(name, sizeof(name),
                 "srd %s: the retune button starts after the tuning group",
                 windows[w].name);
        check_true(name, l.retune_button.width <= 0.0f ||
                         l.retune_button.x >= l.freq_up.x + l.freq_up.width);

        /*
         * A button too narrow to read its own caption is not drawn. The rule
         * is panel_rows.h's -- absent beats clipped -- and the frequency
         * field beside it reaches 434 MHz in two keystrokes, so nothing
         * becomes unreachable.
         */
        snprintf(name, sizeof(name),
                 "srd %s: the retune button is readable or absent",
                 windows[w].name);
        check_true(name, l.retune_button.width <= 0.0f ||
                         l.retune_button.width >= SRD_RETUNE_MIN_W);

        /*
         * It never runs past its own right edge -- at a narrow enough window
         * it has no width at all and is not drawn, which is deliberate.
         */
        snprintf(name, sizeof(name),
                 "srd %s: the second header line never overruns",
                 windows[w].name);
        check_true(name, l.header_second_left <= l.header_right + 0.01f);

        /* And at any window somebody would actually use, it has room. */
        if (windows[w].width >= 800.0f) {
            snprintf(name, sizeof(name),
                     "srd %s: the second header line has room to say something",
                     windows[w].name);
            check_true(name, l.header_right - l.header_second_left >= 120.0f);
        }

        /* The identity panel's field rows, the same walk the FM and TETRA
           panels needed once their rows stopped being `y +=` between draw
           calls -- and the reason to have this at all: it is what caught
           both of those drawing past their own bottom edge with check-layout
           reporting nothing wrong. */
        check_panel_rows("srd identity", l.identity, SRD_PANEL_CAPTION_DROP,
                         SRD_PANEL_ROW_HEIGHT, 0.0f, 0.0f, 0.0f,
                         windows[w].width, windows[w].height);
    }
}

int main(void) {
    check_chrome();
    check_startup();
    check_calibration_overlay();
    check_fm_view();
    check_adsb();
    check_lte();
    check_survey();
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        float w = cases[c].width, h = cases[c].height;
        struct gsm_layout l = gsm_layout_for(w, h);
        const struct expected *e = cases[c].rect;
        Rectangle got[RECTS] = {
            l.scan_button, l.waterfall, l.scan, l.burst, l.view_toggle,
            l.constellation, l.const_amp_button, l.const_derot_button,
            l.record_button, l.opt_button[0], l.opt_button[1], l.opt_button[2]
        };
        for (int i = 0; i < RECTS; i++)
            check(w, h, e[i].name, got[i], &e[i]);
    }
    check_footer_and_version();
    check_scan_and_help();
    check_settings_panel();
    check_scope_header();
    check_scope_plot_split();
    check_scope_fields();

    test_tetra_layout();
    test_srd_layout();

    return check_report("view layout");
}
