#ifndef RENDER_H
#define RENDER_H

#include "raylib.h"
#include "sim.h"
#include <stdbool.h>

typedef struct {
    Camera2D camera;
    Font ui_font;
    bool custom_font_loaded;

    Shader glow_shader;
    Texture2D white_tex;
    bool shader_ready;

    bool show_blockade_rings;
    bool show_aod_crossbars;

    bool dropdown_open;
    Rectangle dropdown_btn_rect;
} RenderState;

void render_init(RenderState *rs, const SimState *sim, int screen_w, int screen_h);
void render_unload(RenderState *rs);
void render_fit_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h);
void render_update_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h);
void render_frame(const RenderState *rs, const SimState *sim, int screen_w, int screen_h);

#endif // RENDER_H
