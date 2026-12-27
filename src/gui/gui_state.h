#ifndef GUI_STATE_H
#define GUI_STATE_H

#include <raylib.h>

/*
 * What only a window owns: textures, an audio stream, the plot rectangle,
 * and the right-click menu's context.
 *
 * `app.h` used to hold these six fields itself and so included `<raylib.h>`,
 * which meant every file that touched `struct app` compiled against raylib --
 * the view models, `frame_advance`, and the Viewer link among them, none of
 * which draws anything. `.scratch/layer-boundaries/issues/01-*` is the "why".
 *
 * `struct app` now carries a `struct gui_state *` and nothing else about
 * raylib, and this header is included only by files that draw. **The pointer
 * is NULL under `headless` and `server`**, which is the truth about a session
 * with no window and is the point of the indirection: a runtime path that
 * reaches for a texture crashes at once instead of reading a zeroed handle
 * that happens to look plausible.
 *
 * `run_gui()` is the one allocator, and nothing outside the GUI ever
 * dereferences the pointer.
 */

struct gui_state {
    /*
     * The FM view's output stream. The sound is the window's alone: a Viewer
     * cannot hear it, and `fm_state` carries whether this machine is playing
     * rather than any means of doing so.
     */
    AudioStream fm_audio_stream;

    /*
     * The Scope's two GPU resources and the CPU-side pixels behind one of
     * them. `struct scope_view` keeps the float data -- the waterfall's dBFS
     * history, the scatter history -- because that is what the view model
     * reads and what a browser is sent; only the handles are here.
     */
    RenderTexture2D scatter;
    Texture2D waterfall;
    Color *waterfall_pixels;

    /*
     * Where the main chart sits. `recreate_scatter()` sets it as a side
     * effect (it always has), and the overlays read it to place their own
     * charts.
     */
    Rectangle plot;

    /* Where the waterfall's right-click menu was opened. What it was opened
       on is `app->signal`. */
    Vector2 wf_menu_pos;
};

#endif
