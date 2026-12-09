#include "raylib.h"
#include "render.h"
#include "sim.h"
#include <stdint.h>

int main(void) {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_WINDOW_HIGHDPI);
    InitWindow(1440, 900, "Neutral-Atom QPU Visualizer");
    SetTargetFPS(60);

    SimState sim;
    sim_init(&sim, PRESET_256);

    RenderState render;
    render_init(&render, &sim, GetScreenWidth(), GetScreenHeight());

    uint32_t seed_counter = 0x9E3779B9u;
    bool scrubbing_timeline = false;

    while (!WindowShouldClose()) {
        int screen_w = GetScreenWidth();
        int screen_h = GetScreenHeight();
        float canvas_w = (float)screen_w - UI_SIDEBAR_W;
        float canvas_h = (float)screen_h - UI_TIMELINE_H;

        if (IsWindowResized()) {
            render_fit_camera(&render, &sim, screen_w, screen_h);
        }

        Vector2 mouse = GetMousePosition();

        // 1. State Selector Dropdown Interaction (Top-Right Sidebar)
        bool consumed_click = false;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (CheckCollisionPointRec(mouse, render.dropdown_btn_rect)) {
                render.dropdown_open = !render.dropdown_open;
                consumed_click = true;
            } else if (render.dropdown_open) {
                const float item_h = 32.0f;
                Rectangle list_rect = {
                    render.dropdown_btn_rect.x,
                    render.dropdown_btn_rect.y + render.dropdown_btn_rect.height + 4.0f,
                    render.dropdown_btn_rect.width, item_h * (float)CHOREO_COUNT + 8.0f};
                if (CheckCollisionPointRec(mouse, list_rect)) {
                    int idx = (int)((mouse.y - (list_rect.y + 4.0f)) / item_h);
                    if (idx >= 0 && idx < CHOREO_COUNT) {
                        sim_set_choreography(&sim, (ChoreographyMode)idx);
                    }
                }
                render.dropdown_open = false;
                consumed_click = true;
            }
        }

        // 2. Bottom Timeline Scrubber Interaction
        if (!consumed_click) {
            Rectangle scrub_hit = {
                render.timeline_track_rect.x, render.timeline_track_rect.y - 8.0f,
                render.timeline_track_rect.width, render.timeline_track_rect.height + 16.0f};
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                CheckCollisionPointRec(mouse, scrub_hit)) {
                scrubbing_timeline = true;
                sim.playing = false;
                consumed_click = true;
            }
            if (scrubbing_timeline) {
                if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    float t_norm =
                        (mouse.x - render.timeline_track_rect.x) / render.timeline_track_rect.width;
                    if (t_norm < 0.0f)
                        t_norm = 0.0f;
                    if (t_norm > 1.0f)
                        t_norm = 1.0f;
                    sim_scrub_to_time(&sim, (double)t_norm * sim.total_schedule_us);
                } else {
                    scrubbing_timeline = false;
                }
            }
        }

        // 3. Array Presets (1: 256, 2: 512, 3: 1190)
        if (IsKeyPressed(KEY_ONE)) {
            sim_load_preset(&sim, PRESET_256);
            render_fit_camera(&render, &sim, screen_w, screen_h);
        } else if (IsKeyPressed(KEY_TWO)) {
            sim_load_preset(&sim, PRESET_512);
            render_fit_camera(&render, &sim, screen_w, screen_h);
        } else if (IsKeyPressed(KEY_THREE)) {
            sim_load_preset(&sim, PRESET_1180);
            render_fit_camera(&render, &sim, screen_w, screen_h);
        }

        // 4. Qubit Basis State Initialization ([C] cycles selected atom or all qubits)
        if (IsKeyPressed(KEY_C)) {
            if (sim.selected_atom_id >= 0 && sim.selected_atom_id < sim.atom_count) {
                QubitBasisState next =
                    (QubitBasisState)((sim.atoms[sim.selected_atom_id].basis_state + 1) % 4);
                sim_init_qubit_state(&sim, sim.selected_atom_id, next);
            } else {
                QubitBasisState next = (sim.atom_count > 0)
                                           ? (QubitBasisState)((sim.atoms[0].basis_state + 1) % 4)
                                           : QSTATE_PLUS;
                sim_init_all_qubits(&sim, next);
            }
        }

        // 5. Execution & Layer Toggles
        if (IsKeyPressed(KEY_SPACE))
            sim.playing = !sim.playing;
        if (IsKeyPressed(KEY_RIGHT)) {
            sim.playing = false;
            sim_step_one_op(&sim);
        }
        if (IsKeyPressed(KEY_BACKSPACE))
            sim_reset_execution(&sim);
        if (IsKeyPressed(KEY_D))
            sim_toggle_defect_free(&sim);
        if (IsKeyPressed(KEY_N)) {
            seed_counter += 0x9E3779B9u;
            sim_reseed_atoms(&sim, seed_counter);
        }
        if (IsKeyPressed(KEY_R))
            render.show_blockade_rings = !render.show_blockade_rings;
        if (IsKeyPressed(KEY_G))
            render.show_aod_crossbars = !render.show_aod_crossbars;

        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) {
            sim.playback_speed *= 1.5f;
            if (sim.playback_speed > 20.0f)
                sim.playback_speed = 20.0f;
        }
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) {
            sim.playback_speed /= 1.5f;
            if (sim.playback_speed < 0.05f)
                sim.playback_speed = 0.05f;
        }

        // 6. Camera & Site Click Selection (Retina HiDPI coordinate aligned)
        if (!consumed_click && !scrubbing_timeline) {
            render_update_camera(&render, &sim, screen_w, screen_h);

            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && mouse.x < canvas_w &&
                mouse.y < canvas_h) {
                float dpi = (screen_w > 0) ? ((float)GetRenderWidth() / (float)screen_w) : 1.0f;
                Vector2 world_pos =
                    GetScreenToWorld2D((Vector2){mouse.x * dpi, mouse.y * dpi}, render.camera);
                int atom_hit = sim_find_atom_at(&sim, world_pos.x, world_pos.y, 1.9f);
                if (atom_hit >= 0) {
                    sim.selected_atom_id = atom_hit;
                    sim.selected_trap_id = sim.atoms[atom_hit].home_trap_id;
                } else {
                    int trap_hit = sim_find_trap_at(&sim, world_pos.x, world_pos.y, 1.9f);
                    sim.selected_trap_id = trap_hit;
                    sim.selected_atom_id = (trap_hit >= 0 && sim.traps[trap_hit].occupied)
                                               ? sim.traps[trap_hit].atom_id
                                               : -1;
                }
            }
        }

        sim_step_dt(&sim, GetFrameTime());
        render_frame(&render, &sim, screen_w, screen_h);
    }

    render_unload(&render);
    CloseWindow();
    return 0;
}
