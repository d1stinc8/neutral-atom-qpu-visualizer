#include "render.h"
#include "raymath.h"
#include <math.h>
#include <stdio.h>

// =============================================================================
// MONOCHROME BLACK, OFF-WHITE & SIGNAL-RED HARDWARE PALETTE
// =============================================================================
static const Color COL_BG = {8, 8, 10, 255};         // #08080A Pure Obsidian
static const Color COL_PANEL_BG = {13, 13, 16, 255}; // #0D0D10 Telemetry Rail
static const Color COL_CARD_BG = {19, 19, 24, 255};  // #131318 Module Surface
static const Color COL_CARD_ALT = {28, 28, 35, 255}; // #1C1C23 Recessed Track
static const Color COL_HAIRLINE = {44, 44, 52, 255}; // #2C2C34 Structural Rule
static const Color COL_SUBLINE = {30, 30, 36, 255};  // #1E1E24 Subtle Divider

// Typography Hierarchy (Shades of White)
static const Color COL_WHITE = {244, 244, 247, 255};       // #F4F4F7 Primary Off-White
static const Color COL_WHITE_DIM = {168, 168, 178, 255};   // #A8A8B2 Secondary Zinc
static const Color COL_WHITE_MUTED = {104, 104, 114, 255}; // #686872 Eyebrow / Muted

// Optical Chip Zones
static const Color COL_CHIP_BG = {11, 11, 14, 255};
static const Color COL_STORAGE_FILL = {15, 15, 19, 255};
static const Color COL_STORAGE_LINE = {68, 68, 78, 255};
static const Color COL_GATE_FILL = {28, 12, 16, 255};
static const Color COL_GATE_LINE = {215, 38, 64, 255};

// Basis States (Shades of Red + Quiet Ash for |0>)
static const Color COL_STATE_ZERO = {150, 150, 162, 255}; // |0> Quiet Ash-White
static const Color COL_STATE_ONE = {176, 24, 48, 255};    // |1> Deep Crimson
static const Color COL_STATE_PLUS = {255, 42, 75, 255};   // |+> Bright Signal Red
static const Color COL_STATE_MINUS = {255, 116, 96, 255}; // |-> Warm Scarlet-Rose

// Active Hardware Pulses (Strictly Limited Signal Colors)
static const Color COL_PULSE_AOD = {248, 248, 252, 255}; // AOD Tweezer: Pure White
static const Color COL_PULSE_RAMAN = {0, 229, 255, 255}; // Raman 1Q: Electric Cyan
static const Color COL_PULSE_CZ = {255, 26, 60, 255};    // Rydberg CZ: Signal Red
static const Color COL_BLOCKADE = {255, 26, 60, 38};
static const Color COL_ENTANGLE = {255, 72, 98, 210};
static const Color COL_AOD_BEAM = {244, 244, 248, 65};

static const char *GLOW_FRAG_SHADER =
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "in vec4 fragColor;\n"
    "out vec4 finalColor;\n"
    "void main() {\n"
    "    vec2 p = (fragTexCoord - vec2(0.5)) * 2.0;\n"
    "    float r = length(p);\n"
    "    if (r > 1.0) discard;\n"
    "    if (fragColor.a >= 0.95) {\n"
    "        float core = smoothstep(0.46, 0.24, r);\n"
    "        float halo = exp(-r * r * 5.2) * 0.65;\n"
    "        float edge = smoothstep(1.0, 0.85, r);\n"
    "        float intensity = clamp(core + halo, 0.0, 1.0) * edge;\n"
    "        vec3 col = mix(fragColor.rgb, vec3(1.0), core * 0.55);\n"
    "        finalColor = vec4(col, intensity);\n"
    "    } else {\n"
    "        float ring = smoothstep(0.86, 0.72, r) * smoothstep(0.44, 0.58, r);\n"
    "        float well = smoothstep(0.55, 0.0, r) * 0.18;\n"
    "        finalColor = vec4(fragColor.rgb, (ring + well) * fragColor.a);\n"
    "    }\n"
    "}\n";

static float get_dpi_scale(int screen_w) {
    if (screen_w <= 0)
        return 1.0f;
    float scale = (float)GetRenderWidth() / (float)screen_w;
    return (scale > 0.5f) ? scale : 1.0f;
}

static Font load_font_candidates(const char **paths, int count, int size, bool *flag) {
    for (int i = 0; i < count; i++) {
        if (FileExists(paths[i])) {
            Font f = LoadFontEx(paths[i], size, NULL, 250);
            if (f.texture.id != 0) {
                SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                *flag = true;
                return f;
            }
        }
    }
    *flag = false;
    return GetFontDefault();
}

static void draw_sans(const RenderState *rs, const char *text, float x, float y, float size,
                      Color color) {
    DrawTextEx(rs->ui_font, text, (Vector2){roundf(x), roundf(y)}, size, 0.3f, color);
}

static void draw_mono(const RenderState *rs, const char *text, float x, float y, float size,
                      Color color) {
    DrawTextEx(rs->mono_font, text, (Vector2){roundf(x), roundf(y)}, size, 0.2f, color);
}

static float measure_mono(const RenderState *rs, const char *text, float size) {
    return MeasureTextEx(rs->mono_font, text, size, 0.2f).x;
}

static void draw_eyebrow(const RenderState *rs, const char *label, float x, float y) {
    draw_mono(rs, label, x, y, 11.5f, COL_WHITE_MUTED);
}

void render_fit_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    const float dpi = get_dpi_scale(screen_w);
    const float canvas_w = (float)screen_w - UI_SIDEBAR_W;
    const float canvas_h = (float)screen_h - UI_TIMELINE_H;
    const float usable_w = fmaxf(canvas_w - 88.0f, 120.0f);
    const float usable_h = fmaxf(canvas_h - 88.0f, 120.0f);

    float zoom_x = usable_w / sim->chip_bounds.width_um;
    float zoom_y = usable_h / sim->chip_bounds.height_um;
    float zoom = fminf(zoom_x, zoom_y);
    if (zoom < 0.5f)
        zoom = 0.5f;

    rs->camera.target = (Vector2){sim->chip_bounds.x_um + 0.5f * sim->chip_bounds.width_um,
                                  sim->chip_bounds.y_um + 0.5f * sim->chip_bounds.height_um};
    rs->camera.offset = (Vector2){0.5f * canvas_w * dpi, 0.5f * canvas_h * dpi};
    rs->camera.rotation = 0.0f;
    rs->camera.zoom = zoom * dpi;
}

void render_init(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    rs->show_blockade_rings = true;
    rs->show_aod_crossbars = true;
    rs->dropdown_open = false;

    const char *sans_paths[] = {"/Users/anuragangal/Library/Fonts/SpaceGrotesk-Medium.otf",
                                "/Users/anuragangal/Library/Fonts/SpaceGrotesk-Regular.otf",
                                "/System/Library/Fonts/SFNS.ttf"};
    const char *mono_paths[] = {"/Users/anuragangal/Library/Fonts/JetBrainsMono-Regular.ttf",
                                "/Users/anuragangal/Library/Fonts/JetBrainsMono-Medium.ttf",
                                "/System/Library/Fonts/Menlo.ttc"};

    rs->ui_font = load_font_candidates(sans_paths, 3, 64, &rs->custom_font_loaded);
    rs->mono_font = load_font_candidates(mono_paths, 3, 64, &rs->mono_font_loaded);

    Image white_img = GenImageColor(4, 4, WHITE);
    rs->white_tex = LoadTextureFromImage(white_img);
    UnloadImage(white_img);
    SetTextureFilter(rs->white_tex, TEXTURE_FILTER_BILINEAR);

    rs->glow_shader = LoadShaderFromMemory(NULL, GLOW_FRAG_SHADER);
    rs->shader_ready = (rs->glow_shader.id != 0);

    render_fit_camera(rs, sim, screen_w, screen_h);
}

void render_unload(RenderState *rs) {
    if (rs->shader_ready)
        UnloadShader(rs->glow_shader);
    if (rs->white_tex.id != 0)
        UnloadTexture(rs->white_tex);
    if (rs->custom_font_loaded)
        UnloadFont(rs->ui_font);
    if (rs->mono_font_loaded)
        UnloadFont(rs->mono_font);
}

void render_update_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    const float dpi = get_dpi_scale(screen_w);
    Vector2 mouse = GetMousePosition();
    float canvas_w = (float)screen_w - UI_SIDEBAR_W;
    float canvas_h = (float)screen_h - UI_TIMELINE_H;
    bool in_canvas =
        (mouse.x >= 0.0f && mouse.x < canvas_w && mouse.y >= 0.0f && mouse.y < canvas_h);

    if (in_canvas &&
        (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE))) {
        Vector2 delta = GetMouseDelta();
        delta = Vector2Scale(delta, (-1.0f * dpi) / rs->camera.zoom);
        rs->camera.target = Vector2Add(rs->camera.target, delta);
    }

    float wheel = GetMouseWheelMove();
    if (in_canvas && wheel != 0.0f) {
        Vector2 mouse_fb = Vector2Scale(mouse, dpi);
        Vector2 mouse_world_before = GetScreenToWorld2D(mouse_fb, rs->camera);
        rs->camera.offset = mouse_fb;
        rs->camera.target = mouse_world_before;

        float scale_factor = 1.0f + (0.15f * fabsf(wheel));
        if (wheel < 0.0f)
            scale_factor = 1.0f / scale_factor;
        rs->camera.zoom = Clamp(rs->camera.zoom * scale_factor, 1.0f * dpi, 80.0f * dpi);
    }

    if (IsKeyPressed(KEY_F)) {
        render_fit_camera(rs, sim, screen_w, screen_h);
    }
}

static void draw_zone_box(const RenderState *rs, ZoneBounds b, Color fill, Color border,
                          const char *label, float zoom) {
    Rectangle rect = {b.x_um, b.y_um, b.width_um, b.height_um};
    DrawRectangleRec(rect, fill);
    DrawRectangleLinesEx(rect, 1.4f / zoom, border);

    float font_world = 22.0f / zoom;
    DrawTextEx(rs->mono_font, label,
               (Vector2){b.x_um + (2.0f / zoom), b.y_um - font_world - (5.0f / zoom)}, font_world,
               0.3f / zoom, border);
}

static void draw_glow_sprite(const RenderState *rs, float x_um, float y_um, float radius_um,
                             Color tint) {
    Rectangle src = {0.0f, 0.0f, (float)rs->white_tex.width, (float)rs->white_tex.height};
    Rectangle dst = {x_um - radius_um, y_um - radius_um, radius_um * 2.0f, radius_um * 2.0f};
    DrawTexturePro(rs->white_tex, src, dst, (Vector2){0.0f, 0.0f}, 0.0f, tint);
}

void render_frame(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    const float dpi = get_dpi_scale(screen_w);
    const float canvas_w = (float)screen_w - UI_SIDEBAR_W;
    const float canvas_h = (float)screen_h - UI_TIMELINE_H;
    const float sb_x = canvas_w;
    const float pad = 20.0f;
    const float inner_w = UI_SIDEBAR_W - 2.0f * pad;

    BeginDrawing();
    ClearBackground(COL_BG);

    // =========================================================================
    // LEFT PRIMARY VIEWPORT: OPTICAL CHIP & ATOM ARRAY
    // =========================================================================
    BeginScissorMode(0, 0, (int)(canvas_w * dpi), (int)(canvas_h * dpi));
    BeginMode2D(rs->camera);

    Rectangle chip_rect = {sim->chip_bounds.x_um, sim->chip_bounds.y_um, sim->chip_bounds.width_um,
                           sim->chip_bounds.height_um};
    DrawRectangleRec(chip_rect, COL_CHIP_BG);
    DrawRectangleLinesEx(chip_rect, 1.5f / rs->camera.zoom, COL_HAIRLINE);

    Color gate_fill = sim->global_rydberg_beam_on ? (Color){88, 16, 30, 255} : COL_GATE_FILL;
    Color gate_line = sim->global_rydberg_beam_on ? COL_PULSE_CZ : COL_GATE_LINE;
    draw_zone_box(rs, sim->entanglement_bounds, gate_fill, gate_line,
                  "ZONE 01 // RYDBERG ENTANGLEMENT", rs->camera.zoom);
    draw_zone_box(rs, sim->storage_bounds, COL_STORAGE_FILL, COL_STORAGE_LINE,
                  "ZONE 02 // STATIC SLM STORAGE", rs->camera.zoom);

    if (rs->show_aod_crossbars && (sim->aod_x_count > 0 || sim->aod_y_count > 0)) {
        float x_min = sim->chip_bounds.x_um + 2.0f;
        float x_max = sim->chip_bounds.x_um + sim->chip_bounds.width_um - 2.0f;
        float y_min = sim->chip_bounds.y_um + 2.0f;
        float y_max = sim->chip_bounds.y_um + sim->chip_bounds.height_um - 2.0f;
        float line_thick = 1.6f / rs->camera.zoom;

        for (int k = 0; k < sim->aod_x_count; k++) {
            float x = sim->aod_x_tones[k];
            DrawLineEx((Vector2){x, y_min}, (Vector2){x, y_max}, line_thick, COL_AOD_BEAM);
        }
        for (int k = 0; k < sim->aod_y_count; k++) {
            float y = sim->aod_y_tones[k];
            DrawLineEx((Vector2){x_min, y}, (Vector2){x_max, y}, line_thick, COL_AOD_BEAM);
        }
    }

    for (int i = 0; i < sim->edge_count; i++) {
        int a = sim->edges[i].atom_a;
        int b = sim->edges[i].atom_b;
        if (a >= 0 && a < sim->atom_count && b >= 0 && b < sim->atom_count) {
            DrawLineEx((Vector2){sim->atoms[a].x_um, sim->atoms[a].y_um},
                       (Vector2){sim->atoms[b].x_um, sim->atoms[b].y_um}, 2.8f / rs->camera.zoom,
                       COL_ENTANGLE);
        }
    }

    if (rs->shader_ready) {
        BeginShaderMode(rs->glow_shader);

        const float trap_outer_um = 1.15f;
        for (int i = 0; i < sim->trap_count; i++) {
            const TrapSite *t = &sim->traps[i];
            Color trap_col = t->occupied ? (Color){64, 64, 74, 130} : (Color){110, 110, 122, 200};
            draw_glow_sprite(rs, t->x_um, t->y_um, trap_outer_um, trap_col);
        }

        const float atom_glow_radius_um = 1.48f;
        for (int i = 0; i < sim->atom_count; i++) {
            const Atom *a = &sim->atoms[i];
            Color col = COL_STATE_ZERO;
            if (a->basis_state == QSTATE_ONE)
                col = COL_STATE_ONE;
            else if (a->basis_state == QSTATE_PLUS)
                col = COL_STATE_PLUS;
            else if (a->basis_state == QSTATE_MINUS)
                col = COL_STATE_MINUS;

            if (a->excited_rydberg)
                col = COL_PULSE_CZ;
            else if (a->raman_active)
                col = COL_PULSE_RAMAN;
            else if (a->in_aod)
                col = COL_PULSE_AOD;
            col.a = 255;

            draw_glow_sprite(rs, a->x_um, a->y_um, atom_glow_radius_um, col);
        }

        EndShaderMode();
    }

    if (rs->show_blockade_rings) {
        bool drew_active_rb = false;
        for (int i = 0; i < sim->atom_count; i++) {
            if (sim->atoms[i].excited_rydberg) {
                Vector2 c = {sim->atoms[i].x_um, sim->atoms[i].y_um};
                DrawCircleV(c, sim->blockade_radius_um, COL_BLOCKADE);
                DrawRing(c, sim->blockade_radius_um - (1.2f / rs->camera.zoom),
                         sim->blockade_radius_um + (1.2f / rs->camera.zoom), 0.0f, 360.0f, 96,
                         COL_PULSE_CZ);
                drew_active_rb = true;
            }
        }

        if (!drew_active_rb && sim->selected_atom_id >= 0 &&
            sim->selected_atom_id < sim->atom_count) {
            Vector2 c = {sim->atoms[sim->selected_atom_id].x_um,
                         sim->atoms[sim->selected_atom_id].y_um};
            DrawCircleV(c, sim->blockade_radius_um, (Color){255, 26, 60, 24});
            DrawRing(c, sim->blockade_radius_um - (1.0f / rs->camera.zoom),
                     sim->blockade_radius_um + (1.0f / rs->camera.zoom), 0.0f, 360.0f, 96,
                     (Color){255, 26, 60, 160});
        }
    }

    if (sim->selected_atom_id >= 0 && sim->selected_atom_id < sim->atom_count) {
        const Atom *sel = &sim->atoms[sim->selected_atom_id];
        DrawRing((Vector2){sel->x_um, sel->y_um}, 1.38f, 1.62f, 0.0f, 360.0f, 48, COL_WHITE);
    } else if (sim->selected_trap_id >= 0 && sim->selected_trap_id < sim->trap_count) {
        const TrapSite *t = &sim->traps[sim->selected_trap_id];
        DrawRing((Vector2){t->x_um, t->y_um}, 1.28f, 1.50f, 0.0f, 360.0f, 48, COL_STATE_PLUS);
    }

    float scale_x = sim->chip_bounds.x_um + 4.0f;
    float scale_y = sim->chip_bounds.y_um + sim->chip_bounds.height_um - 4.0f;
    DrawLineEx((Vector2){scale_x, scale_y}, (Vector2){scale_x + 20.0f, scale_y},
               2.5f / rs->camera.zoom, COL_WHITE_DIM);
    DrawTextEx(rs->mono_font, "20 um (5 SITES)",
               (Vector2){scale_x, scale_y - (24.0f / rs->camera.zoom)}, 20.0f / rs->camera.zoom,
               0.3f / rs->camera.zoom, COL_WHITE_DIM);

    EndMode2D();
    EndScissorMode();

    // Minimalist Status Pill (Top-Left of Optical Canvas)
    Rectangle pill = {20.0f, 20.0f, 196.0f, 32.0f};
    DrawRectangleRec(pill, COL_CARD_BG);
    DrawRectangleLinesEx(pill, 1.0f, COL_HAIRLINE);
    Color dot_col = sim->playing ? COL_STATE_PLUS : COL_WHITE_DIM;
    DrawCircle(35, 36, 4.0f, dot_col);
    draw_mono(rs, sim->playing ? "SEQ // RUNNING" : "SEQ // STANDBY", 48.0f, 29.0f, 13.0f,
              COL_WHITE);

    // =========================================================================
    // BOTTOM TIMELINE SCRUBBER DOCK (Monochrome Track + Limited Pulse Colors)
    // =========================================================================
    DrawRectangle(0, (int)canvas_h, (int)canvas_w, (int)UI_TIMELINE_H, COL_PANEL_BG);
    DrawLine(0, (int)canvas_h, (int)canvas_w, (int)canvas_h, COL_HAIRLINE);

    rs->timeline_track_rect = (Rectangle){20.0f, canvas_h + 12.0f, canvas_w - 40.0f, 14.0f};
    Rectangle tr = rs->timeline_track_rect;
    DrawRectangleRec(tr, COL_CARD_ALT);

    if (sim->total_schedule_us > 0.0) {
        double acc_us = 0.0;
        for (int i = 0; i < sim->op_count; i++) {
            float seg_x = tr.x + (float)(acc_us / sim->total_schedule_us) * tr.width;
            float seg_w = (float)(sim->ops[i].duration_us / sim->total_schedule_us) * tr.width;
            if (seg_w < 1.5f)
                seg_w = 1.5f;

            Color seg_col = (Color){58, 58, 68, 220};
            if (sim->ops[i].type == OP_AOD_MOVE)
                seg_col = COL_WHITE_DIM;
            else if (sim->ops[i].type == OP_STATE_PREP)
                seg_col = COL_STATE_ONE;
            else if (sim->ops[i].type == OP_RAMAN_1Q)
                seg_col = COL_PULSE_RAMAN;
            else if (sim->ops[i].type == OP_RYDBERG_CZ)
                seg_col = COL_PULSE_CZ;

            DrawRectangle((int)seg_x, (int)tr.y, (int)seg_w, (int)tr.height, seg_col);
            acc_us += sim->ops[i].duration_us;
        }

        float playhead_x = tr.x + (float)(sim->elapsed_time_us / sim->total_schedule_us) * tr.width;
        DrawRectangle((int)(playhead_x - 1.5f), (int)(tr.y - 4.0f), 3, (int)(tr.height + 8.0f),
                      COL_WHITE);
    }
    DrawRectangleLinesEx(tr, 1.0f, COL_HAIRLINE);

    draw_mono(rs,
              "[SPACE] PLAY/PAUSE   [RIGHT] STEP   [BACKSPACE] RESET   [-/=] SPEED   [DRAG] SCRUB",
              20.0f, canvas_h + 36.0f, 12.0f, COL_WHITE_DIM);

    // =========================================================================
    // RIGHT TELEMETRY & HIERARCHICAL CONTROL RAIL (Obsidian + Off-White + Red)
    // =========================================================================
    DrawRectangle((int)sb_x, 0, (int)UI_SIDEBAR_W, screen_h, COL_PANEL_BG);
    DrawLine((int)sb_x, 0, (int)sb_x, screen_h, COL_HAIRLINE);

    float y = 20.0f;

    // --- SECTION 01: ARCHITECTURE HEADER & STATE SELECTOR ---
    draw_eyebrow(rs, "01 // NEUTRAL-ATOM QPU", sb_x + pad, y);
    y += 18.0f;
    draw_sans(rs, "87Rb Rydberg Array", sb_x + pad, y, 22.0f, COL_WHITE);
    y += 28.0f;

    char array_meta[96];
    snprintf(array_meta, sizeof(array_meta), "%s  //  %d/%d SITES", sim->preset_name,
             sim->atom_count, sim->trap_count);
    draw_mono(rs, array_meta, sb_x + pad, y, 12.5f, COL_WHITE_DIM);
    y += 24.0f;

    // State Dropdown Button
    rs->dropdown_btn_rect = (Rectangle){sb_x + pad, y, inner_w, 36.0f};
    Rectangle btn = rs->dropdown_btn_rect;
    DrawRectangleRec(btn, rs->dropdown_open ? COL_CARD_ALT : COL_CARD_BG);
    DrawRectangleLinesEx(btn, 1.0f, rs->dropdown_open ? COL_STATE_PLUS : COL_HAIRLINE);

    char btn_lbl[96];
    snprintf(btn_lbl, sizeof(btn_lbl), "%.32s", sim->choreo_name);
    draw_sans(rs, btn_lbl, btn.x + 12.0f, btn.y + 9.0f, 14.5f, COL_WHITE);
    draw_mono(rs, rs->dropdown_open ? "^" : "v", btn.x + btn.width - 22.0f, btn.y + 10.0f, 14.0f,
              COL_STATE_PLUS);
    y += 50.0f;

    DrawLine((int)sb_x, (int)y, screen_w, (int)y, COL_SUBLINE);
    y += 16.0f;

    // --- SECTION 02: HERO TIMING & COHERENCE TELEMETRY ---
    draw_eyebrow(rs, "02 // WALL-CLOCK & COHERENCE", sb_x + pad, y);
    y += 18.0f;

    char wall_str[64];
    snprintf(wall_str, sizeof(wall_str), "%.1f us", sim->elapsed_time_us);
    draw_mono(rs, wall_str, sb_x + pad, y, 28.0f, COL_WHITE);

    char tot_str[64];
    snprintf(tot_str, sizeof(tot_str), "/ %.1f us (%.2fx)", sim->total_schedule_us,
             sim->playback_speed);
    float wall_w = measure_mono(rs, wall_str, 28.0f);
    draw_mono(rs, tot_str, sb_x + pad + wall_w + 10.0f, y + 10.0f, 12.5f, COL_WHITE_MUTED);
    y += 38.0f;

    // Move (White) vs Pulse (Signal Red) Proportional Bar
    double active_tot = sim->move_time_us + sim->pulse_time_us;
    float move_frac = (active_tot > 0.0) ? (float)(sim->move_time_us / active_tot) : 0.0f;
    float pulse_frac = (active_tot > 0.0) ? (float)(sim->pulse_time_us / active_tot) : 0.0f;

    Rectangle split_bar = {sb_x + pad, y, inner_w, 8.0f};
    DrawRectangleRec(split_bar, COL_CARD_ALT);
    if (move_frac > 0.0f) {
        DrawRectangle((int)split_bar.x, (int)split_bar.y, (int)(split_bar.width * move_frac),
                      (int)split_bar.height, COL_WHITE);
    }
    if (pulse_frac > 0.0f) {
        int px = (int)(split_bar.x + split_bar.width * move_frac);
        int pw = (int)(split_bar.width * pulse_frac);
        if (pw < 3)
            pw = 3;
        DrawRectangle(px, (int)split_bar.y, pw, (int)split_bar.height, COL_PULSE_CZ);
    }
    y += 16.0f;

    // Two Side-by-Side Metric Cards
    float half_w = (inner_w - 10.0f) * 0.5f;
    Rectangle card_move = {sb_x + pad, y, half_w, 54.0f};
    Rectangle card_pulse = {sb_x + pad + half_w + 10.0f, y, half_w, 54.0f};
    DrawRectangleRec(card_move, COL_CARD_BG);
    DrawRectangleLinesEx(card_move, 1.0f, COL_HAIRLINE);
    DrawRectangleRec(card_pulse, COL_CARD_BG);
    DrawRectangleLinesEx(card_pulse, 1.0f, COL_HAIRLINE);

    draw_mono(rs, "AOD SHUTTLE", card_move.x + 10.0f, card_move.y + 8.0f, 11.5f, COL_WHITE_DIM);
    char m_val[32];
    snprintf(m_val, sizeof(m_val), "%.1f us", sim->move_time_us);
    draw_mono(rs, m_val, card_move.x + 10.0f, card_move.y + 26.0f, 17.0f, COL_WHITE);

    draw_mono(rs, "LASER PULSES", card_pulse.x + 10.0f, card_pulse.y + 8.0f, 11.5f, COL_STATE_PLUS);
    char p_val[32];
    snprintf(p_val, sizeof(p_val), "%.2f us", sim->pulse_time_us);
    draw_mono(rs, p_val, card_pulse.x + 10.0f, card_pulse.y + 26.0f, 17.0f, COL_WHITE);
    y += 66.0f;

    // T2* Coherence Remaining Bar (Off-White -> Red when low)
    float coh_frac = 1.0f - (float)(sim->elapsed_time_us / (double)sim->t2_star_us);
    if (coh_frac < 0.0f)
        coh_frac = 0.0f;

    char coh_hdr[64];
    snprintf(coh_hdr, sizeof(coh_hdr), "T2* COHERENCE (%.1f ms)", sim->t2_star_us / 1000.0f);
    draw_mono(rs, coh_hdr, sb_x + pad, y, 11.5f, COL_WHITE_DIM);

    char coh_pct[24];
    snprintf(coh_pct, sizeof(coh_pct), "%.1f%%", coh_frac * 100.0f);
    float pct_w = measure_mono(rs, coh_pct, 12.5f);
    Color coh_col = (coh_frac > 0.35f) ? COL_WHITE : COL_PULSE_CZ;
    draw_mono(rs, coh_pct, sb_x + pad + inner_w - pct_w, y - 1.0f, 12.5f, coh_col);
    y += 16.0f;

    Rectangle coh_bg = {sb_x + pad, y, inner_w, 8.0f};
    DrawRectangleRec(coh_bg, COL_CARD_ALT);
    if (coh_frac > 0.0f) {
        DrawRectangle((int)coh_bg.x, (int)coh_bg.y, (int)(coh_bg.width * coh_frac),
                      (int)coh_bg.height, coh_col);
    }
    y += 22.0f;

    DrawLine((int)sb_x, (int)y, screen_w, (int)y, COL_SUBLINE);
    y += 16.0f;

    // --- SECTION 03: ACTIVE SCHEDULE INSTRUCTION ---
    draw_eyebrow(rs, "03 // ACTIVE SCHEDULE STEP", sb_x + pad, y);
    y += 18.0f;

    Rectangle op_card = {sb_x + pad, y, inner_w, 64.0f};
    DrawRectangleRec(op_card, COL_CARD_BG);
    DrawRectangleLinesEx(op_card, 1.0f, COL_HAIRLINE);

    char step_hdr[64];
    int disp_step =
        (sim->current_op_idx < sim->op_count) ? (sim->current_op_idx + 1) : sim->op_count;
    snprintf(step_hdr, sizeof(step_hdr), "OP %02d/%02d  //  GATES: %d  MOVES: %d", disp_step,
             sim->op_count, sim->gate_count, sim->move_count);
    draw_mono(rs, step_hdr, op_card.x + 12.0f, op_card.y + 9.0f, 11.5f, COL_WHITE_MUTED);

    const char *op_label = "Idle - Press Space to Execute";
    Color op_col = COL_WHITE;
    if (sim->current_op_idx < sim->op_count) {
        op_label = sim->ops[sim->current_op_idx].label;
        HardwareOpType t = sim->ops[sim->current_op_idx].type;
        if (t == OP_AOD_MOVE || t == OP_AOD_PICKUP || t == OP_AOD_DROP)
            op_col = COL_WHITE;
        else if (t == OP_RYDBERG_CZ)
            op_col = COL_PULSE_CZ;
        else if (t == OP_RAMAN_1Q)
            op_col = COL_PULSE_RAMAN;
        else if (t == OP_STATE_PREP)
            op_col = COL_STATE_MINUS;
    } else if (sim->op_count > 0) {
        op_label = "Complete - Entangled State Ready";
        op_col = COL_STATE_PLUS;
    }
    draw_sans(rs, op_label, op_card.x + 12.0f, op_card.y + 32.0f, 14.5f, op_col);
    y += 78.0f;

    DrawLine((int)sb_x, (int)y, screen_w, (int)y, COL_SUBLINE);
    y += 16.0f;

    // --- SECTION 04: SITE & QUBIT STATE INSPECTOR ---
    draw_eyebrow(rs, "04 // SITE & BASIS INSPECTOR", sb_x + pad, y);
    y += 18.0f;

    Rectangle insp_card = {sb_x + pad, y, inner_w, 74.0f};
    DrawRectangleRec(insp_card, COL_CARD_BG);
    DrawRectangleLinesEx(insp_card, 1.0f, COL_HAIRLINE);

    if (sim->selected_atom_id >= 0 && sim->selected_atom_id < sim->atom_count) {
        const Atom *sel = &sim->atoms[sim->selected_atom_id];
        const char *ket = "|0> GROUND";
        Color kcol = COL_STATE_ZERO;
        if (sel->basis_state == QSTATE_ONE) {
            ket = "|1> CLOCK";
            kcol = COL_STATE_ONE;
        } else if (sel->basis_state == QSTATE_PLUS) {
            ket = "|+> PLUS";
            kcol = COL_STATE_PLUS;
        } else if (sel->basis_state == QSTATE_MINUS) {
            ket = "|-> MINUS";
            kcol = COL_STATE_MINUS;
        }

        char id_line[64];
        snprintf(id_line, sizeof(id_line), "QUBIT #%03d", sel->id);
        draw_mono(rs, id_line, insp_card.x + 12.0f, insp_card.y + 10.0f, 14.5f, COL_WHITE);

        float kw = measure_mono(rs, ket, 12.5f);
        draw_mono(rs, ket, insp_card.x + insp_card.width - kw - 12.0f, insp_card.y + 11.0f, 12.5f,
                  kcol);

        char coord_line[80];
        snprintf(coord_line, sizeof(coord_line), "POS: (%.2f, %.2f) um", sel->x_um, sel->y_um);
        draw_mono(rs, coord_line, insp_card.x + 12.0f, insp_card.y + 32.0f, 12.5f, COL_WHITE_DIM);

        const char *trap_mode =
            sel->in_aod ? "CARRIER: DYNAMIC AOD TWEEZER" : "CARRIER: STATIC SLM TRAP";
        draw_mono(rs, trap_mode, insp_card.x + 12.0f, insp_card.y + 50.0f, 11.5f,
                  sel->in_aod ? COL_WHITE : COL_WHITE_MUTED);
    } else if (sim->selected_trap_id >= 0 && sim->selected_trap_id < sim->trap_count) {
        const TrapSite *t = &sim->traps[sim->selected_trap_id];
        char t_line[64];
        snprintf(t_line, sizeof(t_line), "TRAP #%03d (R%d, C%d)", t->id, t->row, t->col);
        draw_mono(rs, t_line, insp_card.x + 12.0f, insp_card.y + 12.0f, 14.0f, COL_WHITE);
        draw_mono(rs, "STATUS: UNOCCUPIED VACANCY", insp_card.x + 12.0f, insp_card.y + 36.0f, 12.5f,
                  COL_WHITE_DIM);
    } else {
        draw_sans(rs, "No site selected", insp_card.x + 12.0f, insp_card.y + 12.0f, 15.0f,
                  COL_WHITE);
        draw_mono(rs, "Click any trap inside the chamber", insp_card.x + 12.0f, insp_card.y + 38.0f,
                  12.0f, COL_WHITE_MUTED);
    }
    y += 88.0f;

    DrawLine((int)sb_x, (int)y, screen_w, (int)y, COL_SUBLINE);
    y += 16.0f;

    // --- SECTION 05: BASIS LEGEND (SHADES OF RED) & CONTROLS ---
    draw_eyebrow(rs, "05 // BASIS LEGEND & CONTROLS", sb_x + pad, y);
    y += 20.0f;

    const struct {
        const char *lbl;
        Color col;
    } legend[4] = {{"|0> Ground", COL_STATE_ZERO},
                   {"|1> Clock", COL_STATE_ONE},
                   {"|+> Plus", COL_STATE_PLUS},
                   {"|-> Minus", COL_STATE_MINUS}};
    for (int i = 0; i < 4; i++) {
        float lx = sb_x + pad + (float)(i % 2) * (half_w + 10.0f);
        float ly = y + (float)(i / 2) * 22.0f;
        DrawCircle((int)(lx + 6.0f), (int)(ly + 6.0f), 4.5f, legend[i].col);
        draw_mono(rs, legend[i].lbl, lx + 18.0f, ly, 12.5f, COL_WHITE_DIM);
    }
    y += 50.0f;

    draw_mono(rs, "[1/2/3] Array: 256 / 512 / 1190", sb_x + pad, y, 12.0f, COL_WHITE_MUTED);
    y += 18.0f;
    draw_mono(rs, "[C] Cycle State   [D] Defect-Free", sb_x + pad, y, 12.0f, COL_WHITE_MUTED);
    y += 18.0f;
    draw_mono(rs, "[R] Rb Disks      [G] AOD Beams", sb_x + pad, y, 12.0f, COL_WHITE_MUTED);
    y += 18.0f;
    draw_mono(rs, "[F] Fit View      [Scroll] Zoom", sb_x + pad, y, 12.0f, COL_WHITE_MUTED);

    // =========================================================================
    // STATE SELECTOR DROPDOWN OVERLAY
    // =========================================================================
    if (rs->dropdown_open) {
        static const char *CHOREO_LABELS[CHOREO_COUNT] = {
            "Bell |Phi+> = (|00> + |11>)/sqrt(2)", "Bell |Phi-> = (|00> - |11>)/sqrt(2)",
            "Bell |Psi+> = (|01> + |10>)/sqrt(2)", "Bell |Psi-> = (|01> - |10>)/sqrt(2)",
            "3-Qubit GHZ (|000> + |111>)/sqrt(2)", "4-Qubit GHZ (Parallel Pair + Merge)",
            "16-Qubit GHZ - Serial O(N) Ladder",   "16-Qubit GHZ - Parallel O(log N) Tree"};

        const float item_h = 32.0f;
        Rectangle list_rect = {rs->dropdown_btn_rect.x,
                               rs->dropdown_btn_rect.y + rs->dropdown_btn_rect.height + 4.0f,
                               rs->dropdown_btn_rect.width, item_h * (float)CHOREO_COUNT + 8.0f};
        DrawRectangleRec(list_rect, COL_CARD_BG);
        DrawRectangleLinesEx(list_rect, 1.2f, COL_STATE_PLUS);

        Vector2 m = GetMousePosition();
        for (int i = 0; i < CHOREO_COUNT; i++) {
            Rectangle row = {list_rect.x + 4.0f, list_rect.y + 4.0f + (float)i * item_h,
                             list_rect.width - 8.0f, item_h - 2.0f};
            bool hovered = CheckCollisionPointRec(m, row);
            bool active = ((int)sim->choreo_mode == i);

            if (active || hovered) {
                Color row_bg = active ? COL_STATE_ONE : COL_CARD_ALT;
                DrawRectangleRec(row, row_bg);
            }
            draw_sans(rs, CHOREO_LABELS[i], row.x + 10.0f, row.y + 7.0f, 14.5f, COL_WHITE);
        }
    }

    EndDrawing();
}
