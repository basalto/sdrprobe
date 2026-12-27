#include <stdio.h>

#include "runtime/app.h"
#include "runtime/runtime.h"
#include "gui/view.h"
#include "gui/overlay_signal_report.h"
#include "gui/sdrgui.h"

static int point_in_rec(Vector2 p, Rectangle r) {
    return p.x >= r.x && p.x <= r.x + r.width &&
           p.y >= r.y && p.y <= r.y + r.height;
}

static int button_clicked(Rectangle r) {
    return point_in_rec(GetMousePosition(), r) &&
           IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

#define MENU_WIDTH 200.0f
#define MENU_HEIGHT 95.0f
#define REPORT_WIDTH 460.0f
#define REPORT_HEIGHT 320.0f

struct menu_layout { Rectangle box, save, report; };

static struct menu_layout menu_layout(const struct app *app) {
    Vector2 at = app->gui->wf_menu_pos;
    struct menu_layout l = {
        { at.x, at.y, MENU_WIDTH, MENU_HEIGHT },
        { at.x + 8.0f, at.y + 32.0f, 184.0f, 26.0f },
        { at.x + 8.0f, at.y + 62.0f, 184.0f, 26.0f }
    };

    return l;
}

struct report_layout { Rectangle box, save, close; };

static struct report_layout report_layout(void) {
    float x = ((float)GetScreenWidth() - REPORT_WIDTH) / 2.0f;
    float y = ((float)GetScreenHeight() - REPORT_HEIGHT) / 2.0f;
    struct report_layout l = {
        { x, y, REPORT_WIDTH, REPORT_HEIGHT },
        { x + 20.0f, y + REPORT_HEIGHT - 38.0f, 150.0f, 26.0f },
        { x + REPORT_WIDTH - 100.0f, y + REPORT_HEIGHT - 38.0f, 80.0f, 26.0f }
    };

    return l;
}

/* A refusal is said where a save is. */
static void say_if_refused(struct app *app, int rc, const char *error) {
    if (rc < 0)
        signal_pick_say(&app->signal, error, monotonic_seconds());
}

void waterfall_context_menu_open(struct app *app, Vector2 mouse,
                                 double freq_hz, double age_seconds) {
    float right = (float)GetScreenWidth() - MENU_WIDTH - 10.0f;
    float bottom = (float)GetScreenHeight() - MENU_HEIGHT - 10.0f;
    char error[160];

    if (mouse.x > right)
        mouse.x = right;
    if (mouse.y > bottom)
        mouse.y = bottom;
    app->gui->wf_menu_pos = mouse;
    say_if_refused(app, decode_signal_open(app, freq_hz, age_seconds, error,
                                           sizeof(error)), error);
}

int handle_waterfall_context_input(struct app *app) {
    struct signal_pick *pick = &app->signal;
    int pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    char error[160];

    if (pick->menu_open) {
        struct menu_layout l = menu_layout(app);

        if (button_clicked(l.save))
            say_if_refused(app, signal_pick_save(pick, monotonic_seconds(),
                                                 error, sizeof(error)),
                           error);
        else if (button_clicked(l.report))
            say_if_refused(app, signal_pick_report(pick, error,
                                                   sizeof(error)), error);
        else if ((pressed || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) &&
                 !point_in_rec(GetMousePosition(), l.box))
            signal_pick_close(pick);
        return 1;
    }
    if (pick->report_open) {
        struct report_layout l = report_layout();

        if (button_clicked(l.save))
            say_if_refused(app, signal_pick_save(pick, monotonic_seconds(),
                                                 error, sizeof(error)),
                           error);
        else if (button_clicked(l.close) || IsKeyPressed(KEY_ESCAPE) ||
                 (pressed && !point_in_rec(GetMousePosition(), l.box)))
            signal_pick_close(pick);
        return 1;
    }
    return 0;
}

static Color report_colour(enum signal_report_tone tone) {
    switch (tone) {
    case SIGNAL_REPORT_VERDICT:  return (Color){ 250, 210, 110, 255 };
    case SIGNAL_REPORT_EVIDENCE: return (Color){ 120, 230, 255, 255 };
    case SIGNAL_REPORT_PLAIN:    break;
    }
    return (Color){ 190, 215, 235, 255 };
}

static void draw_menu(const struct app *app, const struct signal_view_model *m) {
    struct menu_layout l = menu_layout(app);
    char title[64];

    DrawRectangleRec(l.box, (Color){ 18, 28, 38, 250 });
    DrawRectangleLinesEx(l.box, 1.0f, (Color){ 90, 130, 160, 255 });
    snprintf(title, sizeof(title), "Signal %.3f MHz", m->hz / 1e6);
    DrawText(title, (int)l.box.x + 10, (int)l.box.y + 9, 14,
             (Color){ 210, 230, 245, 255 });
    draw_button(l.save, "Save Signal (2.0s)", 0);
    draw_button(l.report, "Run Signal Report", 0);
}

static void draw_report(const struct signal_view_model *m) {
    struct report_layout l = report_layout();
    int x = (int)l.box.x + 20, y = (int)l.box.y + 54;
    int i;

    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                  (Color){ 0, 0, 0, 150 });
    DrawRectangleRec(l.box, (Color){ 16, 26, 36, 255 });
    DrawRectangleLinesEx(l.box, 1.5f, (Color){ 90, 140, 180, 255 });
    DrawText("Signal Analysis Report", x, (int)l.box.y + 16, 20,
             (Color){ 230, 242, 252, 255 });
    for (i = 0; i < m->line_count; i++, y += 26) {
        const struct signal_report_line *line = &m->lines[i];
        Color colour = report_colour(line->tone);

        DrawText(line->label, x, y, 16, colour);
        DrawText(line->text, line->label[0] ? x + 110 : x, y,
                 line->label[0] ? 16 : 14, colour);
    }
    draw_button(l.save, "Save Capture", 0);
    draw_button(l.close, "Close", 0);
}

void draw_waterfall_context(struct app *app) {
    struct signal_view_model m;

    signal_view_model_build(&app->signal, monotonic_seconds(), &m);
    if (m.notice[0]) {
        int tw = MeasureText(m.notice, 16);
        float bx = ((float)GetScreenWidth() - (float)tw) / 2.0f - 16.0f;

        DrawRectangle((int)bx, 48, tw + 32, 28, (Color){ 20, 36, 48, 240 });
        DrawRectangleLines((int)bx, 48, tw + 32, 28,
                           (Color){ 100, 220, 140, 255 });
        DrawText(m.notice, (int)bx + 16, 54, 16,
                 (Color){ 140, 240, 180, 255 });
    }
    if (app->signal.menu_open)
        draw_menu(app, &m);
    if (m.reported)
        draw_report(&m);
}
