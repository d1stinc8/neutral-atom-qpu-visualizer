#include "render.h"
#include "raymath.h"
#include <math.h>
#include <stdio.h>

static const Color COL_BG = {11, 14, 20, 255};
static const Color COL_CHIP_BG = {16, 21, 31, 255};
static const Color COL_STORAGE_FILL = {20, 27, 42, 255};
static const Color COL_STORAGE_LINE = {58, 86, 128, 255};
static const Color COL_GATE_FILL = {34, 22, 46, 255};
static const Color COL_GATE_LINE = {162, 94, 224, 255};

static const Color COL_STATE_ZERO = {64, 224, 255, 255};  // |0> Cyan
static const Color COL_STATE_ONE = {186, 110, 255, 255};  // |1> Violet
static const Color COL_STATE_PLUS = {72, 235, 175, 255};  // |+> Mint/Teal
static const Color COL_STATE_MINUS = {255, 136, 78, 255}; // |-> Coral/Orange

static const Color COL_ATOM_AOD = {255, 198, 26, 255};
static const Color COL_ATOM_RAMAN = {80, 250, 145, 255};
static const Color COL_ATOM_RYDBERG = {255, 68, 128, 255};
static const Color COL_BLOCKADE = {255, 68, 128, 45};
static const Color COL_ENTANGLE = {110, 231, 255, 190};
static const Color COL_AOD_BEAM = {255, 198, 26, 85};
static const Color COL_HUD_BG = {13, 17, 26, 240};
static const Color COL_HUD_BORDER = {46, 60, 86, 255};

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

static Font load_clean_system_font(bool *loaded_flag) {
    const char *candidates[] = {"/System/Library/Fonts/SFNS.ttf",
                                "/System/Library/Fonts/SFNSMono.ttf",
                                "/System/Library/Fonts/HelveticaNeue.ttc",
                                "/System/Library/Fonts/Menlo.ttc", "/Library/Fonts/Arial.ttf"};
    const int count = (int)(sizeof(candidates) / sizeof(candidates[0]));

    for (int i = 0; i < count; i++) {
        if (FileExists(candidates[i])) {
            Font f = LoadFontEx(candidates[i], 36, NULL, 250);
            if (f.texture.id != 0) {
                SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                *loaded_flag = true;
                return f;
            }
        }
    }

    *loaded_flag = false;
    return GetFontDefault();
}

static void draw_ui_text(const RenderState *rs, const char *text, float x, float y, float size,
                         Color color) {
    DrawTextEx(rs->ui_font, text, (Vector2){x, y}, size, 0.5f, color);
}

static float measure_ui_text(const RenderState *rs, const char *text, float size) {
    return MeasureTextEx(rs->ui_font, text, size, 0.5f).x;
}

void render_fit_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    const float hud_top_margin = 92.0f;
    const float hud_bottom_margin = 76.0f;
    const float usable_w = (float)screen_w - 80.0f;
    const float usable_h = (float)screen_h - hud_top_margin - hud_bottom_margin;

    float zoom_x = usable_w / sim->chip_bounds.width_um;
    float zoom_y = usable_h / sim->chip_bounds.height_um;
    float zoom = fminf(zoom_x, zoom_y);
    if (zoom < 0.5f)
        zoom = 0.5f;

    rs->camera.target = (Vector2){sim->chip_bounds.x_um + 0.5f * sim->chip_bounds.width_um,
                                  sim->chip_bounds.y_um + 0.5f * sim->chip_bounds.height_um};
    rs->camera.offset = (Vector2){0.5f * (float)screen_w, hud_top_margin + 0.5f * usable_h};
    rs->camera.rotation = 0.0f;
    rs->camera.zoom = zoom;
}

void render_init(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    rs->show_blockade_rings = true;
    rs->show_aod_crossbars = true;
    rs->dropdown_open = false;
    rs->dropdown_btn_rect = (Rectangle){235.0f, 8.0f, 355.0f, 30.0f};

    rs->ui_font = load_clean_system_font(&rs->custom_font_loaded);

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
}

void render_update_camera(RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
        Vector2 delta = GetMouseDelta();
        delta = Vector2Scale(delta, -1.0f / rs->camera.zoom);
        rs->camera.target = Vector2Add(rs->camera.target, delta);
    }

    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) {
        Vector2 mouse_world_before = GetScreenToWorld2D(GetMousePosition(), rs->camera);
        rs->camera.offset = GetMousePosition();
        rs->camera.target = mouse_world_before;

        float scale_factor = 1.0f + (0.15f * fabsf(wheel));
        if (wheel < 0.0f)
            scale_factor = 1.0f / scale_factor;
        rs->camera.zoom = Clamp(rs->camera.zoom * scale_factor, 1.0f, 80.0f);
    }

    if (IsKeyPressed(KEY_F)) {
        render_fit_camera(rs, sim, screen_w, screen_h);
    }
}

static void draw_zone_box(const RenderState *rs, ZoneBounds b, Color fill, Color border,
                          const char *label, float zoom) {
    Rectangle rect = {b.x_um, b.y_um, b.width_um, b.height_um};
    DrawRectangleRec(rect, fill);
    DrawRectangleLinesEx(rect, 1.5f / zoom, border);

    float font_world = 14.0f / zoom;
    DrawTextEx(rs->ui_font, label,
               (Vector2){b.x_um + (2.0f / zoom), b.y_um - font_world - (3.0f / zoom)}, font_world,
               0.5f / zoom, border);
}

static void draw_glow_sprite(const RenderState *rs, float x_um, float y_um, float radius_um,
                             Color tint) {
    Rectangle src = {0.0f, 0.0f, (float)rs->white_tex.width, (float)rs->white_tex.height};
    Rectangle dst = {x_um - radius_um, y_um - radius_um, radius_um * 2.0f, radius_um * 2.0f};
    DrawTexturePro(rs->white_tex, src, dst, (Vector2){0.0f, 0.0f}, 0.0f, tint);
}

void render_frame(const RenderState *rs, const SimState *sim, int screen_w, int screen_h) {
    BeginDrawing();
    ClearBackground(COL_BG);

    BeginMode2D(rs->camera);

    // 1. Optical Chip Boundary
    Rectangle chip_rect = {sim->chip_bounds.x_um, sim->chip_bounds.y_um, sim->chip_bounds.width_um,
                           sim->chip_bounds.height_um};
    DrawRectangleRec(chip_rect, COL_CHIP_BG);
    DrawRectangleLinesEx(chip_rect, 1.0f / rs->camera.zoom, (Color){40, 50, 70, 255});

    // 2. Functional Zones (with Rydberg Global Beam illumination flash)
    Color gate_fill = sim->global_rydberg_beam_on ? (Color){95, 32, 74, 255} : COL_GATE_FILL;
    Color gate_line = sim->global_rydberg_beam_on ? COL_ATOM_RYDBERG : COL_GATE_LINE;
    draw_zone_box(rs, sim->entanglement_bounds, gate_fill, gate_line,
                  "ENTANGLEMENT / RYDBERG GATE ZONE", rs->camera.zoom);
    draw_zone_box(rs, sim->storage_bounds, COL_STORAGE_FILL, COL_STORAGE_LINE,
                  "STATIC SLM STORAGE ZONE", rs->camera.zoom);

    // 3. AOD Crossbar Laser Beams (2D row/column tone lines)
    if (rs->show_aod_crossbars && (sim->aod_x_count > 0 || sim->aod_y_count > 0)) {
        float x_min = sim->chip_bounds.x_um + 2.0f;
        float x_max = sim->chip_bounds.x_um + sim->chip_bounds.width_um - 2.0f;
        float y_min = sim->chip_bounds.y_um + 2.0f;
        float y_max = sim->chip_bounds.y_um + sim->chip_bounds.height_um - 2.0f;
        float line_thick = 1.4f / rs->camera.zoom;

        for (int k = 0; k < sim->aod_x_count; k++) {
            float x = sim->aod_x_tones[k];
            DrawLineEx((Vector2){x, y_min}, (Vector2){x, y_max}, line_thick, COL_AOD_BEAM);
        }
        for (int k = 0; k < sim->aod_y_count; k++) {
            float y = sim->aod_y_tones[k];
            DrawLineEx((Vector2){x_min, y}, (Vector2){x_max, y}, line_thick, COL_AOD_BEAM);
        }
    }

    // 4. Entanglement Correlation Graph Edges
    for (int i = 0; i < sim->edge_count; i++) {
        int a = sim->edges[i].atom_a;
        int b = sim->edges[i].atom_b;
        if (a >= 0 && a < sim->atom_count && b >= 0 && b < sim->atom_count) {
            DrawLineEx((Vector2){sim->atoms[a].x_um, sim->atoms[a].y_um},
                       (Vector2){sim->atoms[b].x_um, sim->atoms[b].y_um}, 2.2f / rs->camera.zoom,
                       COL_ENTANGLE);
        }
    }

    // 5. Smooth Optical Trap Wells & Basis-State Colored Atoms
    if (rs->shader_ready) {
        BeginShaderMode(rs->glow_shader);

        const float trap_outer_um = 1.15f;
        for (int i = 0; i < sim->trap_count; i++) {
            const TrapSite *t = &sim->traps[i];
            Color trap_col = t->occupied ? (Color){64, 96, 140, 140} : (Color){115, 135, 165, 215};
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
                col = COL_ATOM_RYDBERG;
            else if (a->raman_active)
                col = COL_ATOM_RAMAN;
            else if (a->in_aod)
                col = COL_ATOM_AOD;
            col.a = 255;

            draw_glow_sprite(rs, a->x_um, a->y_um, atom_glow_radius_um, col);
        }

        EndShaderMode();
    }

    // 6. Active Rydberg Blockade Disks & Selected Atom Preview Ring
    if (rs->show_blockade_rings) {
        bool drew_active_rb = false;
        for (int i = 0; i < sim->atom_count; i++) {
            if (sim->atoms[i].excited_rydberg) {
                Vector2 c = {sim->atoms[i].x_um, sim->atoms[i].y_um};
                DrawCircleV(c, sim->blockade_radius_um, COL_BLOCKADE);
                DrawRing(c, sim->blockade_radius_um - (0.8f / rs->camera.zoom),
                         sim->blockade_radius_um + (0.8f / rs->camera.zoom), 0.0f, 360.0f, 96,
                         COL_ATOM_RYDBERG);
                drew_active_rb = true;
            }
        }

        if (!drew_active_rb) {
            if (sim->selected_atom_id >= 0 && sim->selected_atom_id < sim->atom_count) {
                Vector2 c = {sim->atoms[sim->selected_atom_id].x_um,
                             sim->atoms[sim->selected_atom_id].y_um};
                DrawCircleV(c, sim->blockade_radius_um, (Color){255, 68, 128, 26});
                DrawRing(c, sim->blockade_radius_um - (0.7f / rs->camera.zoom),
                         sim->blockade_radius_um + (0.7f / rs->camera.zoom), 0.0f, 360.0f, 96,
                         (Color){255, 68, 128, 140});
            }
        }
    }

    // 7. Selection Ring
    if (sim->selected_atom_id >= 0 && sim->selected_atom_id < sim->atom_count) {
        const Atom *sel = &sim->atoms[sim->selected_atom_id];
        DrawRing((Vector2){sel->x_um, sel->y_um}, 1.35f, 1.58f, 0.0f, 360.0f, 48, WHITE);
    } else if (sim->selected_trap_id >= 0 && sim->selected_trap_id < sim->trap_count) {
        const TrapSite *t = &sim->traps[sim->selected_trap_id];
        DrawRing((Vector2){t->x_um, t->y_um}, 1.25f, 1.48f, 0.0f, 360.0f, 48, COL_ATOM_AOD);
    }

    // 8. Scale Bar
    float scale_x = sim->chip_bounds.x_um + 4.0f;
    float scale_y = sim->chip_bounds.y_um + sim->chip_bounds.height_um - 4.0f;
    DrawLineEx((Vector2){scale_x, scale_y}, (Vector2){scale_x + 20.0f, scale_y},
               2.0f / rs->camera.zoom, LIGHTGRAY);
    DrawTextEx(rs->ui_font, "20 um (5 lattice sites)",
               (Vector2){scale_x, scale_y - (16.0f / rs->camera.zoom)}, 14.0f / rs->camera.zoom,
               0.5f / rs->camera.zoom, LIGHTGRAY);

    EndMode2D();

    // 9. Top Telemetry HUD
    DrawRectangle(0, 0, screen_w, 84, COL_HUD_BG);
    DrawLine(0, 84, screen_w, 84, COL_HUD_BORDER);

    char preset_lbl[96];
    snprintf(preset_lbl, sizeof(preset_lbl), "%s  (%d/%d)", sim->preset_name, sim->atom_count,
             sim->trap_count);
    draw_ui_text(rs, preset_lbl, 16.0f, 14.0f, 16.5f, RAYWHITE);

    // Clickable State / Choreography Dropdown Button
    Rectangle btn = rs->dropdown_btn_rect;
    Color btn_bg = rs->dropdown_open ? (Color){44, 62, 94, 255} : (Color){26, 36, 54, 255};
    Color btn_border = rs->dropdown_open ? COL_ATOM_AOD : COL_STORAGE_LINE;
    DrawRectangleRounded(btn, 0.22f, 8, btn_bg);
    DrawRectangleRoundedLinesEx(btn, 0.22f, 8, 1.5f, btn_border);

    char btn_text[128];
    snprintf(btn_text, sizeof(btn_text), "State: %s   %s", sim->choreo_name,
             rs->dropdown_open ? "^" : "v");
    draw_ui_text(rs, btn_text, btn.x + 10.0f, btn.y + 7.0f, 15.0f, COL_ATOM_AOD);

    // Timing & speed readout
    char time_lbl[192];
    snprintf(time_lbl, sizeof(time_lbl),
             "Time: %.1f / %.1f us (Move: %.1f | Pulse: %.2f)  |  Speed: %.2fx",
             sim->elapsed_time_us, sim->total_schedule_us, sim->move_time_us, sim->pulse_time_us,
             sim->playback_speed);
    draw_ui_text(rs, time_lbl, btn.x + btn.width + 16.0f, 14.0f, 15.5f, LIGHTGRAY);

    // Row 2: Active Hardware Operation & T2* Coherence Gauge
    const char *op_label = "IDLE (Ready)";
    if (sim->current_op_idx < sim->op_count) {
        op_label = sim->ops[sim->current_op_idx].label;
    } else if (sim->op_count > 0) {
        op_label = "COMPLETE — Entangled State Prepared";
    }

    char line2[256];
    snprintf(line2, sizeof(line2), "Step %d/%d: %s",
             (sim->current_op_idx < sim->op_count) ? (sim->current_op_idx + 1) : sim->op_count,
             sim->op_count, op_label);
    draw_ui_text(rs, line2, 16.0f, 48.0f, 16.0f, COL_ATOM_AOD);

    // T2* Coherence Remaining Bar (top right)
    float coherence_frac = 1.0f - (float)(sim->elapsed_time_us / (double)sim->t2_star_us);
    if (coherence_frac < 0.0f)
        coherence_frac = 0.0f;

    float bar_w = 220.0f;
    float bar_h = 16.0f;
    float bar_x = (float)screen_w - bar_w - 18.0f;
    float bar_y = 48.0f;

    char coh_text[64];
    snprintf(coh_text, sizeof(coh_text), "T2* Coherence: %.1f%% (%.1f ms)", coherence_frac * 100.0f,
             sim->t2_star_us / 1000.0f);
    draw_ui_text(rs, coh_text, bar_x, 26.0f, 15.0f, LIGHTGRAY);

    DrawRectangle((int)bar_x, (int)bar_y, (int)bar_w, (int)bar_h, (Color){30, 38, 54, 255});
    Color coh_col =
        (coherence_frac > 0.6f) ? (Color){72, 224, 138, 255} : (Color){255, 165, 38, 255};
    DrawRectangle((int)bar_x, (int)bar_y, (int)(bar_w * coherence_frac), (int)bar_h, coh_col);
    DrawRectangleLines((int)bar_x, (int)bar_y, (int)bar_w, (int)bar_h, COL_HUD_BORDER);

    // Inspector Pill (shows atom ket state |0>, |1>, |+>, |->)
    char insp[160];
    Color insp_col = COL_STATE_ZERO;
    if (sim->selected_atom_id >= 0 && sim->selected_atom_id < sim->atom_count) {
        const Atom *sel = &sim->atoms[sim->selected_atom_id];
        const char *ket = "|0>";
        if (sel->basis_state == QSTATE_ONE) {
            ket = "|1>";
            insp_col = COL_STATE_ONE;
        } else if (sel->basis_state == QSTATE_PLUS) {
            ket = "|+>";
            insp_col = COL_STATE_PLUS;
        } else if (sel->basis_state == QSTATE_MINUS) {
            ket = "|->";
            insp_col = COL_STATE_MINUS;
        }

        snprintf(insp, sizeof(insp), "Atom #%d %s | (%.1f, %.1f) um | %s", sel->id, ket, sel->x_um,
                 sel->y_um, sel->in_aod ? "IN AOD" : "SLM");
    } else if (sim->selected_trap_id >= 0 && sim->selected_trap_id < sim->trap_count) {
        const TrapSite *t = &sim->traps[sim->selected_trap_id];
        snprintf(insp, sizeof(insp), "Trap #%d (R%d,C%d) | EMPTY", t->id, t->row, t->col);
        insp_col = COL_ATOM_AOD;
    } else {
        snprintf(insp, sizeof(insp), "Click atom/trap to inspect");
        insp_col = (Color){145, 160, 185, 255};
    }
    float insp_w = measure_ui_text(rs, insp, 15.0f);
    draw_ui_text(rs, insp, bar_x - insp_w - 24.0f, 48.0f, 15.0f, insp_col);

    // 10. Interactive Timeline Scrubber & Bottom Controls Bar
    const float panel_h = 68.0f;
    const float panel_y = (float)screen_h - panel_h;
    DrawRectangle(0, (int)panel_y, screen_w, (int)panel_h, COL_HUD_BG);
    DrawLine(0, (int)panel_y, screen_w, (int)panel_y, COL_HUD_BORDER);

    const float track_x = 16.0f;
    const float track_y = panel_y + 10.0f;
    const float track_w = (float)screen_w - 32.0f;
    const float track_h = 14.0f;
    DrawRectangle((int)track_x, (int)track_y, (int)track_w, (int)track_h, (Color){24, 31, 46, 255});

    if (sim->total_schedule_us > 0.0) {
        double acc_us = 0.0;
        for (int i = 0; i < sim->op_count; i++) {
            float seg_x = track_x + (float)(acc_us / sim->total_schedule_us) * track_w;
            float seg_w = (float)(sim->ops[i].duration_us / sim->total_schedule_us) * track_w;
            if (seg_w < 1.5f)
                seg_w = 1.5f;

            Color seg_col = (Color){80, 100, 130, 180};
            if (sim->ops[i].type == OP_AOD_MOVE)
                seg_col = (Color){255, 198, 26, 170};
            else if (sim->ops[i].type == OP_STATE_PREP)
                seg_col = (Color){186, 110, 255, 235};
            else if (sim->ops[i].type == OP_RAMAN_1Q)
                seg_col = (Color){80, 250, 145, 230};
            else if (sim->ops[i].type == OP_RYDBERG_CZ)
                seg_col = (Color){255, 68, 128, 255};

            DrawRectangle((int)seg_x, (int)track_y, (int)seg_w, (int)track_h, seg_col);
            acc_us += sim->ops[i].duration_us;
        }

        float playhead_x =
            track_x + (float)(sim->elapsed_time_us / sim->total_schedule_us) * track_w;
        DrawRectangle((int)(playhead_x - 2.0f), (int)(track_y - 3.0f), 4, (int)(track_h + 6.0f),
                      WHITE);
    }
    DrawRectangleLines((int)track_x, (int)track_y, (int)track_w, (int)track_h, COL_HUD_BORDER);

    draw_ui_text(
        rs,
        "[SPACE] Play/Pause   [C] Cycle State   [-/=] Speed   [Timeline] Scrub   [1/2/3] Array "
        "Size   [R] Rb   [G] AOD   |   States: |0> Cyan  |1> Violet  |+> Mint  |-> Coral",
        16.0f, (float)screen_h - 32.0f, 14.5f, LIGHTGRAY);

    // 11. State Selector Dropdown Overlay
    if (rs->dropdown_open) {
        static const char *CHOREO_LABELS[CHOREO_COUNT] = {
            "Bell |Phi+> = (|00> + |11>)/sqrt(2)", "Bell |Phi-> = (|00> - |11>)/sqrt(2)",
            "Bell |Psi+> = (|01> + |10>)/sqrt(2)", "Bell |Psi-> = (|01> - |10>)/sqrt(2)",
            "3-Qubit GHZ (|000> + |111>)/sqrt(2)", "4-Qubit GHZ (Parallel Pair + Merge)",
            "16-Qubit GHZ — Serial O(N) Ladder",   "16-Qubit GHZ — Parallel O(log N) Tree"};

        const float item_h = 30.0f;
        Rectangle list_rect = {rs->dropdown_btn_rect.x,
                               rs->dropdown_btn_rect.y + rs->dropdown_btn_rect.height + 4.0f,
                               rs->dropdown_btn_rect.width, item_h * (float)CHOREO_COUNT + 8.0f};
        DrawRectangleRounded(list_rect, 0.08f, 8, (Color){18, 24, 36, 250});
        DrawRectangleRoundedLinesEx(list_rect, 0.08f, 8, 1.5f, COL_ATOM_AOD);

        Vector2 m = GetMousePosition();
        for (int i = 0; i < CHOREO_COUNT; i++) {
            Rectangle row = {list_rect.x + 4.0f, list_rect.y + 4.0f + (float)i * item_h,
                             list_rect.width - 8.0f, item_h - 2.0f};
            bool hovered = CheckCollisionPointRec(m, row);
            bool active = ((int)sim->choreo_mode == i);

            if (active || hovered) {
                Color row_bg = active ? (Color){48, 70, 108, 255} : (Color){32, 44, 68, 255};
                DrawRectangleRounded(row, 0.2f, 6, row_bg);
            }
            Color txt_col = active ? COL_ATOM_AOD : RAYWHITE;
            draw_ui_text(rs, CHOREO_LABELS[i], row.x + 10.0f, row.y + 6.0f, 15.0f, txt_col);
        }
    }

    EndDrawing();
}
