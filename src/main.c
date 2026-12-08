#include "raylib.h"
#include "render.h"
#include "sim.h"
#include <stdint.h>

int main(void) {
    const int initial_w = 1440;
    const int initial_h = 900;

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    InitWindow(initial_w, initial_h, "Neutral-Atom QPU Visualizer");
    SetTargetFPS(60);

    SimState sim;
    sim_init(&sim, PRESET_256);

    RenderState render;
    render_init(&render, &sim, initial_w, initial_h);

    int prev_w = initial_w;
    int prev_h = initial_h;
    uint32_t seed_counter = 100u;

    while (!WindowShouldClose()) {
        int screen_w = GetScreenWidth();
        int screen_h = GetScreenHeight();

        if (screen_w != prev_w || screen_h != prev_h) {
            render_fit_camera(&render, &sim, screen_w, screen_h);
            prev_w = screen_w;
            prev_h = screen_h;
        }

        // Playback controls
        if (IsKeyPressed(KEY_SPACE)) {
            if (sim.current_op_idx >= sim.op_count) {
                sim_reset_execution(&sim);
            }
            sim.playing = !sim.playing;
        }
        if (IsKeyPressed(KEY_RIGHT)) {
            sim.playing = false;
            sim_step_one_op(&sim);
        }
        if (IsKeyPressed(KEY_BACKSPACE)) {
            sim.playing = false;
            sim_reset_execution(&sim);
        }

        // Cycle Choreography
        if (IsKeyPressed(KEY_C)) {
            ChoreographyMode next = (ChoreographyMode)((sim.choreo_mode + 1) % CHOREO_COUNT);
            sim_set_choreography(&sim, next);
        }

        // Playback speed multiplier
        if (IsKeyPressed(KEY_MINUS)) {
            sim.playback_speed *= 0.5f;
            if (sim.playback_speed < 0.25f)
                sim.playback_speed = 0.25f;
        }
        if (IsKeyPressed(KEY_EQUAL)) {
            sim.playback_speed *= 2.0f;
            if (sim.playback_speed > 8.0f)
                sim.playback_speed = 8.0f;
        }

        // Array presets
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

        // Visual & loading toggles
        if (IsKeyPressed(KEY_D))
            sim_toggle_defect_free(&sim);
        if (IsKeyPressed(KEY_N)) {
            seed_counter += 17u;
            sim_reseed_atoms(&sim, seed_counter);
        }
        if (IsKeyPressed(KEY_R))
            render.show_blockade_rings = !render.show_blockade_rings;
        if (IsKeyPressed(KEY_G))
            render.show_aod_crossbars = !render.show_aod_crossbars;

        // Handle State Dropdown Menu clicks first
        Vector2 click_pos = GetMousePosition();
        bool consumed_by_dropdown = false;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (CheckCollisionPointRec(click_pos, render.dropdown_btn_rect)) {
                render.dropdown_open = !render.dropdown_open;
                consumed_by_dropdown = true;
            } else if (render.dropdown_open) {
                const float item_h = 30.0f;
                Rectangle list_rect = {
                    render.dropdown_btn_rect.x,
                    render.dropdown_btn_rect.y + render.dropdown_btn_rect.height + 4.0f,
                    render.dropdown_btn_rect.width, item_h * (float)CHOREO_COUNT + 8.0f};
                if (CheckCollisionPointRec(click_pos, list_rect)) {
                    int idx = (int)((click_pos.y - (list_rect.y + 4.0f)) / item_h);
                    if (idx >= 0 && idx < CHOREO_COUNT) {
                        sim_set_choreography(&sim, (ChoreographyMode)idx);
                    }
                }
                render.dropdown_open = false;
                consumed_by_dropdown = true;
            }
        }

        // Timeline scrubbing & viewport interaction
        if (!consumed_by_dropdown) {
            Vector2 mouse = GetMousePosition();
            float track_y = (float)screen_h - 58.0f;
            bool over_timeline = (mouse.y >= track_y - 8.0f && mouse.y <= track_y + 22.0f);

            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && over_timeline &&
                sim.total_schedule_us > 0.0) {
                float frac = (mouse.x - 16.0f) / ((float)screen_w - 32.0f);
                if (frac < 0.0f)
                    frac = 0.0f;
                if (frac > 1.0f)
                    frac = 1.0f;
                sim_scrub_to_time(&sim, (double)frac * sim.total_schedule_us);
            } else {
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && mouse.y > 84.0f &&
                    mouse.y < (float)screen_h - 68.0f) {
                    Vector2 world_pos = GetScreenToWorld2D(mouse, render.camera);
                    int atom_hit = sim_find_atom_at(&sim, world_pos.x, world_pos.y, 1.9f);
                    if (atom_hit >= 0) {
                        sim.selected_atom_id = atom_hit;
                        sim.selected_trap_id = sim.atoms[atom_hit].home_trap_id;
                    } else {
                        int trap_hit = sim_find_trap_at(&sim, world_pos.x, world_pos.y, 1.9f);
                        if (trap_hit >= 0) {
                            sim.selected_atom_id = -1;
                            sim.selected_trap_id = trap_hit;
                        }
                    }
                }
                render_update_camera(&render, &sim, screen_w, screen_h);
            }
        }

        sim_step_dt(&sim, GetFrameTime());
        render_frame(&render, &sim, screen_w, screen_h);
    }

    render_unload(&render);
    CloseWindow();
    return 0;
}
