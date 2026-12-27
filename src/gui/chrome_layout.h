#ifndef CHROME_LAYOUT_H
#define CHROME_LAYOUT_H

#include <raylib.h>

#include "runtime/input_route.h"   /* TAB_COUNT: the tabs are the same list */

/*
 * The window chrome: the tab bar, and the Settings and Calibration buttons
 * anchored to the right edge.
 *
 * These live here for the same reason the GSM view's rectangles do -- one
 * derivation, so the things that must agree cannot drift apart. In this case
 * what must agree is the buttons and the status text drawn on the same rows:
 * the HUD runs left-to-right and the buttons sit at the right edge, so the
 * text has to know where they start or it draws underneath them. Before this
 * it assumed, and the assumption was written out twice.
 *
 * A pure function of the window size, so tests/gsm_layout_test.c can pin every
 * rectangle without opening a window.
 */
struct chrome_layout {
    /*
     * Survey, on the left where the numbered options used to run from.
     *
     * A button rather than a sixth number because it is not a fifth way of
     * looking at the current tuning: the other four all draw whatever the
     * receiver is pointed at, and this one walks the receiver across a band.
     * Numbering it beside them said it was the same kind of thing.
     */
    float option_row_left;   /* x where the numbered options begin */
    float option_row_y;
    Rectangle settings_button;
    Rectangle calibration_button;
    Rectangle tab[TAB_COUNT];   /* Survey, Scope, Decode */
    /* The calibration dots, one per technology. Here rather than inside the
       widget because there are two of them and two widgets each choosing
       their own position are two widgets that can overlap. */
    Vector2 gsm_dot;
    Vector2 lte_dot;
    /*
     * And where each dot's banner goes -- the "checking" line, the drift line,
     * and the hover detail.
     *
     * Here for the same reason the centres are, and it was not: both dots
     * wrote their banner to the literal `22, 178` inside the widget, two
     * lines below the comment explaining why a widget must not choose its own
     * position. They could not collide only because GSM's checking state
     * requires the calibration overlay closed and LTE's requires it open,
     * which is an accident of two unrelated conditions rather than a rule --
     * and the startup sequence runs GSM then LTE within one walk.
     */
    Rectangle gsm_banner;
    Rectangle lte_banner;
    /* Where a dot's hover detail is drawn: what the correction is, what
       measured it, and on which channel. A green dot says a receiver is
       calibrated and, until this, said nowhere by how much. */
    Rectangle hover;
    float status_left;     /* x where the buttons begin: text must stop here */
    /*
     * The signature, bottom right: who to write to and which build this is.
     *
     * A rectangle rather than two numbers because the corner is the one place
     * on screen every view reaches -- the charts run to within about sixty
     * pixels of the bottom -- so it is worth being able to check that nothing
     * else is drawn into it.
     */
    Rectangle footer;
    Rectangle notice;       /* bottom left: a recording that ended badly */
};

/*
 * One tab's rectangle, by index.
 *
 * A function rather than a subscript because the subscript was guarded with
 * `index & 1`, which is a bounds check that happens to be right for exactly
 * two tabs. A third arrived and Decode drew on top of Survey -- the two
 * rectangles were correct and distinct, the layout check said so, and nothing
 * asked whether tab 2 was being drawn in rectangle 2.
 */
static inline Rectangle chrome_tab_rect(const struct chrome_layout *layout,
                                        int index) {
    if (!layout || index < 0 || index >= TAB_COUNT) {
        Rectangle none = { 0.0f, 0.0f, 0.0f, 0.0f };
        return none;
    }
    return layout->tab[index];
}

static inline struct chrome_layout chrome_layout_for(float width,
                                                     float height) {
    struct chrome_layout l;
    const float button_w = 108.0f;
    const float right_inset = 130.0f;  /* button_w plus the window margin */

    /* The numbered options start at the left margin now: the survey button
       that used to sit in front of them is a tab. */
    l.option_row_left = 22.0f;
    l.option_row_y = 50.0f;
    l.settings_button = (Rectangle){ width - right_inset, 16.0f, button_w, 34.0f };
    l.calibration_button =
        (Rectangle){ width - right_inset, 58.0f, button_w, 34.0f };
    for (int i = 0; i < TAB_COUNT; i++)
        l.tab[i] = (Rectangle){ width - 640.0f + (float)i * 128.0f, 14.0f,
                                118.0f, 36.0f };
    l.gsm_dot = (Vector2){ width - 152.0f, 33.0f };
    l.lte_dot = (Vector2){ width - 152.0f, 62.0f };
    /* Stacked, so a GSM banner and an LTE one can be up at once without
       drawing through each other. */
    l.gsm_banner = (Rectangle){ 22.0f, 178.0f, width - 200.0f, 20.0f };
    l.lte_banner = (Rectangle){ 22.0f, 200.0f, width - 200.0f, 20.0f };
    /* Under the dots and right-aligned with them, so it reads as belonging to
       what the pointer is on. */
    l.hover = (Rectangle){ width - 420.0f, 98.0f, 404.0f, 42.0f };
    /* Status text stops a little short of the buttons rather than touching,
       and now short of the captions those dots carry too. */
    l.status_left = width - right_inset - 12.0f;
    /* Bottom right, inside the window margin. The drawing right-aligns into
       it, so the width only has to be enough for the longest signature. */
    l.footer = (Rectangle){ width - 16.0f - 260.0f, height - 22.0f, 260.0f,
                            16.0f };
    l.notice = (Rectangle){ 22.0f, l.footer.y, l.footer.x - 12.0f - 22.0f,
                            16.0f };
    return l;
}

static inline struct chrome_layout chrome_layout_now(void) {
    return chrome_layout_for((float)GetScreenWidth(), (float)GetScreenHeight());
}

#endif
