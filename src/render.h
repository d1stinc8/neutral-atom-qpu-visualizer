#ifndef RENDER_H
#define RENDER_H

#include "raylib.h"
#include "sim.h"
#include <stdbool.h>

#define UI_SIDEBAR_W 368.0f
#define UI_TIMELINE_H 64.0f

typedef struct {
    Camera2D camera;
    Font ui_font;
    Font mono_font;
    bool custom_font_loaded;
    bool mono_font_loaded;

    Shader glow_shader;
    Texture2D white_tex;
    bool shader_ready;

    bool show_blockade_rings;
    bool show_aod_crossbars;

    bool dropdown_open;
    Rectangle dropdown_btn_rect;
    Rectangle timeline_track_rect;
} RenderState;

void render_init(RenderState *rs, const SimState *sim, int screen_w, int screen_h);
void render_unload(RenderState *rs);
void render_fit_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h);
void render_update_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h);
void render_frame(RenderState *rs, const SimState *sim, int screen_w, int screen_h);

#endif // RENDER_H
