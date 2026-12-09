#include "sim.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

static uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0)
        x = 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static float rand_unit(uint32_t *state) {
    return (float)(xorshift32(state) & 0x00FFFFFFu) / (float)0x01000000u;
}

// Minimum-jerk trajectory polynomial s(tau) = 10*tau^3 - 15*tau^4 + 6*tau^5
static float minimum_jerk(float tau) {
    if (tau <= 0.0f)
        return 0.0f;
    if (tau >= 1.0f)
        return 1.0f;
    float t2 = tau * tau;
    float t3 = t2 * tau;
    float t4 = t3 * tau;
    float t5 = t4 * tau;
    return 10.0f * t3 - 15.0f * t4 + 6.0f * t5;
}

static void add_entanglement_edge(SimState *sim, int a, int b) {
    if (a == b || a < 0 || b < 0)
        return;
    for (int i = 0; i < sim->edge_count; i++) {
        if ((sim->edges[i].atom_a == a && sim->edges[i].atom_b == b) ||
            (sim->edges[i].atom_a == b && sim->edges[i].atom_b == a)) {
            return;
        }
    }
    if (sim->edge_count < MAX_ENTANGLEMENT_EDGES) {
        sim->edges[sim->edge_count++] = (EntanglementEdge){.atom_a = a, .atom_b = b};
    }
}

void sim_init_qubit_state(SimState *sim, int atom_id, QubitBasisState state) {
    if (atom_id < 0 || atom_id >= sim->atom_count)
        return;
    sim->atoms[atom_id].basis_state = state;
}

void sim_init_all_qubits(SimState *sim, QubitBasisState state) {
    for (int i = 0; i < sim->atom_count; i++) {
        sim->atoms[i].basis_state = state;
    }
}

static void rebuild_aod_crossbars(SimState *sim) {
    sim->aod_x_count = 0;
    sim->aod_y_count = 0;
    sim->aod_order_violation = false;

    const float eps = 0.25f;
    for (int i = 0; i < sim->atom_count; i++) {
        if (!sim->atoms[i].in_aod)
            continue;

        float ax = sim->atoms[i].x_um;
        float ay = sim->atoms[i].y_um;

        bool found_x = false;
        for (int k = 0; k < sim->aod_x_count; k++) {
            if (fabsf(sim->aod_x_tones[k] - ax) < eps) {
                found_x = true;
                break;
            }
        }
        if (!found_x && sim->aod_x_count < MAX_AOD_LINES) {
            sim->aod_x_tones[sim->aod_x_count++] = ax;
        }

        bool found_y = false;
        for (int k = 0; k < sim->aod_y_count; k++) {
            if (fabsf(sim->aod_y_tones[k] - ay) < eps) {
                found_y = true;
                break;
            }
        }
        if (!found_y && sim->aod_y_count < MAX_AOD_LINES) {
            sim->aod_y_tones[sim->aod_y_count++] = ay;
        }
    }
}

static void update_blockade_conflicts(SimState *sim) {
    for (int i = 0; i < sim->atom_count; i++) {
        sim->atoms[i].blockade_conflict = false;
    }

    const float rb2 = sim->blockade_radius_um * sim->blockade_radius_um;
    for (int i = 0; i < sim->atom_count; i++) {
        if (!sim->atoms[i].excited_rydberg)
            continue;

        int neighbors_in_rb = 0;
        for (int j = 0; j < sim->atom_count; j++) {
            if (i == j)
                continue;
            float dx = sim->atoms[i].x_um - sim->atoms[j].x_um;
            float dy = sim->atoms[i].y_um - sim->atoms[j].y_um;
            if ((dx * dx + dy * dy) <= rb2) {
                neighbors_in_rb++;
            }
        }
        if (neighbors_in_rb > 1) {
            sim->atoms[i].blockade_conflict = true;
        }
    }
}

static void push_op(SimState *sim, HardwareOp op) {
    if (sim->op_count < MAX_SCHEDULE_OPS) {
        sim->ops[sim->op_count++] = op;
    }
}

static void build_bell_state_schedule(SimState *sim, ChoreographyMode bell_mode) {
    sim->op_count = 0;
    sim->current_op_idx = 0;
    sim->op_elapsed_us = 0.0;
    if (sim->atom_count < 2)
        return;

    int q0 = 0;
    int q1 = 1;
    int h0 = sim->atoms[q0].home_trap_id;
    int h1 = sim->atoms[q1].home_trap_id;

    float gate_y = sim->entanglement_bounds.y_um + 0.5f * sim->entanglement_bounds.height_um;
    float pair_sep = 5.2f;

    // 1. Optical pumping reset of active pair into |00> (counts toward pulse_time_us)
    HardwareOp pump0 = {.type = OP_STATE_PREP,
                        .label = "Optical Pumping: Initialize Q0, Q1 -> |00>",
                        .duration_us = sim->raman_1q_us,
                        .atom_count = 2,
                        .target_state = QSTATE_ZERO};
    pump0.atom_ids[0] = q0;
    pump0.atom_ids[1] = q1;
    push_op(sim, pump0);

    // 2. Basis state preparation for the 4 Bell states:
    // |Phi+>: |00>  |Phi->: |10> (X on q0)  |Psi+>: |01> (X on q1)  |Psi->: |11> (X on q0 & q1)
    if (bell_mode == CHOREO_BELL_PHI_MINUS) {
        HardwareOp prep = {.type = OP_STATE_PREP,
                           .label = "Raman Rx(pi) on Q0 -> Initial State |10>",
                           .duration_us = sim->raman_1q_us,
                           .atom_count = 1,
                           .target_state = QSTATE_ONE};
        prep.atom_ids[0] = q0;
        push_op(sim, prep);
    } else if (bell_mode == CHOREO_BELL_PSI_PLUS) {
        HardwareOp prep = {.type = OP_STATE_PREP,
                           .label = "Raman Rx(pi) on Q1 -> Initial State |01>",
                           .duration_us = sim->raman_1q_us,
                           .atom_count = 1,
                           .target_state = QSTATE_ONE};
        prep.atom_ids[0] = q1;
        push_op(sim, prep);
    } else if (bell_mode == CHOREO_BELL_PSI_MINUS) {
        HardwareOp prep = {.type = OP_STATE_PREP,
                           .label = "Raman Rx(pi) on Q0 & Q1 -> Initial State |11>",
                           .duration_us = sim->raman_1q_us,
                           .atom_count = 2,
                           .target_state = QSTATE_ONE};
        prep.atom_ids[0] = q0;
        prep.atom_ids[1] = q1;
        push_op(sim, prep);
    }

    // 3. Pickup & shuttle pair into Entanglement Zone within Rb
    HardwareOp pick = {.type = OP_AOD_PICKUP,
                       .label = "AOD Pickup: Q0 & Q1",
                       .duration_us = sim->aod_ramp_us,
                       .atom_count = 2};
    pick.atom_ids[0] = q0;
    pick.atom_ids[1] = q1;
    push_op(sim, pick);

    float dist = fabsf(sim->traps[h0].y_um - gate_y);
    double move_us = (double)(dist / sim->aod_speed_um_us);

    HardwareOp move_in = {.type = OP_AOD_MOVE,
                          .label = "AOD Shuttle -> Entanglement Zone (d < Rb)",
                          .duration_us = move_us,
                          .atom_count = 2};
    move_in.atom_ids[0] = q0;
    move_in.target_x[0] = -0.5f * pair_sep;
    move_in.target_y[0] = gate_y;
    move_in.atom_ids[1] = q1;
    move_in.target_x[1] = 0.5f * pair_sep;
    move_in.target_y[1] = gate_y;
    push_op(sim, move_in);

    // 4. Hadamard on control Q0 (creates |+> or |->) + CNOT = Ry(pi/2)_1 -> CZ -> Ry(-pi/2)_1
    HardwareOp h_q0 = {
        .type = OP_STATE_PREP,
        .label = "Raman Hadamard on Q0 -> Superposition |+/->",
        .duration_us = sim->raman_1q_us,
        .atom_count = 1,
        .target_state = (bell_mode == CHOREO_BELL_PHI_MINUS || bell_mode == CHOREO_BELL_PSI_MINUS)
                            ? QSTATE_MINUS
                            : QSTATE_PLUS};
    h_q0.atom_ids[0] = q0;
    push_op(sim, h_q0);

    HardwareOp r_pre = {.type = OP_RAMAN_1Q,
                        .label = "Raman Ry(pi/2) on Target Q1",
                        .duration_us = sim->raman_1q_us,
                        .atom_count = 1};
    r_pre.atom_ids[0] = q1;
    push_op(sim, r_pre);

    HardwareOp cz = {.type = OP_RYDBERG_CZ,
                     .label = "Rydberg Blockade CZ (Q0-Q1)",
                     .duration_us = sim->cz_pulse_us,
                     .atom_count = 2};
    cz.atom_ids[0] = q0;
    cz.atom_ids[1] = q1;
    push_op(sim, cz);

    HardwareOp r_post = {.type = OP_RAMAN_1Q,
                         .label = "Raman Ry(-pi/2) on Target Q1",
                         .duration_us = sim->raman_1q_us,
                         .atom_count = 1};
    r_post.atom_ids[0] = q1;
    push_op(sim, r_post);

    // 5. Return to SLM storage
    HardwareOp move_out = {.type = OP_AOD_MOVE,
                           .label = "AOD Return -> Static SLM Storage",
                           .duration_us = move_us,
                           .atom_count = 2};
    move_out.atom_ids[0] = q0;
    move_out.target_x[0] = sim->traps[h0].x_um;
    move_out.target_y[0] = sim->traps[h0].y_um;
    move_out.atom_ids[1] = q1;
    move_out.target_x[1] = sim->traps[h1].x_um;
    move_out.target_y[1] = sim->traps[h1].y_um;
    push_op(sim, move_out);

    HardwareOp drop = {.type = OP_AOD_DROP,
                       .label = "AOD Release -> SLM Traps",
                       .duration_us = sim->aod_ramp_us,
                       .atom_count = 2};
    drop.atom_ids[0] = q0;
    drop.atom_ids[1] = q1;
    push_op(sim, drop);
}

static void build_ghz3_schedule(SimState *sim) {
    sim->op_count = 0;
    sim->current_op_idx = 0;
    sim->op_elapsed_us = 0.0;
    if (sim->atom_count < 3)
        return;

    int q0 = 0, q1 = 1, q2 = 2;
    float gate_y = sim->entanglement_bounds.y_um + 0.5f * sim->entanglement_bounds.height_um;
    float pair_sep = 5.2f;

    HardwareOp pump = {.type = OP_STATE_PREP,
                       .label = "Optical Pumping: Q0..Q2 -> |000>",
                       .duration_us = sim->raman_1q_us,
                       .atom_count = 3,
                       .target_state = QSTATE_ZERO};
    pump.atom_ids[0] = q0;
    pump.atom_ids[1] = q1;
    pump.atom_ids[2] = q2;
    push_op(sim, pump);

    HardwareOp pick = {.type = OP_AOD_PICKUP,
                       .label = "AOD Pickup: Q0, Q1, Q2",
                       .duration_us = sim->aod_ramp_us,
                       .atom_count = 3};
    pick.atom_ids[0] = q0;
    pick.atom_ids[1] = q1;
    pick.atom_ids[2] = q2;
    push_op(sim, pick);

    float dist = fabsf(sim->atoms[q0].y_um - gate_y);
    double move_us = (double)(dist / sim->aod_speed_um_us);

    HardwareOp move1 = {.type = OP_AOD_MOVE,
                        .label = "Shuttle Q0-Q1 within Rb (Q2 parked > Rb)",
                        .duration_us = move_us,
                        .atom_count = 3};
    move1.atom_ids[0] = q0;
    move1.target_x[0] = -8.0f;
    move1.target_y[0] = gate_y;
    move1.atom_ids[1] = q1;
    move1.target_x[1] = -8.0f + pair_sep;
    move1.target_y[1] = gate_y;
    move1.atom_ids[2] = q2;
    move1.target_x[2] = 12.0f;
    move1.target_y[2] = gate_y;
    push_op(sim, move1);

    HardwareOp h0 = {.type = OP_STATE_PREP,
                     .label = "Raman Hadamard on Q0 -> |+>",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1,
                     .target_state = QSTATE_PLUS};
    h0.atom_ids[0] = q0;
    push_op(sim, h0);

    HardwareOp r1 = {.type = OP_RAMAN_1Q,
                     .label = "Raman Ry(pi/2) on Q1",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1};
    r1.atom_ids[0] = q1;
    push_op(sim, r1);

    HardwareOp cz1 = {.type = OP_RYDBERG_CZ,
                      .label = "Rydberg CZ (Q0-Q1)",
                      .duration_us = sim->cz_pulse_us,
                      .atom_count = 2};
    cz1.atom_ids[0] = q0;
    cz1.atom_ids[1] = q1;
    push_op(sim, cz1);

    HardwareOp r2 = {.type = OP_RAMAN_1Q,
                     .label = "Raman Ry(-pi/2) on Q1",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1};
    r2.atom_ids[0] = q1;
    push_op(sim, r2);

    HardwareOp move2 = {.type = OP_AOD_MOVE,
                        .label = "AOD Shift: Bring Q2 within Rb of Q1",
                        .duration_us = 22.0,
                        .atom_count = 3};
    move2.atom_ids[0] = q0;
    move2.target_x[0] = -10.0f;
    move2.target_y[0] = gate_y;
    move2.atom_ids[1] = q1;
    move2.target_x[1] = -2.6f;
    move2.target_y[1] = gate_y;
    move2.atom_ids[2] = q2;
    move2.target_x[2] = -2.6f + pair_sep;
    move2.target_y[2] = gate_y;
    push_op(sim, move2);

    HardwareOp r3 = {.type = OP_RAMAN_1Q,
                     .label = "Raman Ry(pi/2) on Q2",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1};
    r3.atom_ids[0] = q2;
    push_op(sim, r3);

    HardwareOp cz2 = {.type = OP_RYDBERG_CZ,
                      .label = "Rydberg CZ (Q1-Q2) -> 3-Qubit GHZ",
                      .duration_us = sim->cz_pulse_us,
                      .atom_count = 2};
    cz2.atom_ids[0] = q1;
    cz2.atom_ids[1] = q2;
    push_op(sim, cz2);

    HardwareOp r4 = {.type = OP_RAMAN_1Q,
                     .label = "Raman Ry(-pi/2) on Q2",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1};
    r4.atom_ids[0] = q2;
    push_op(sim, r4);

    HardwareOp move_back = {.type = OP_AOD_MOVE,
                            .label = "AOD Return -> SLM Storage",
                            .duration_us = move_us,
                            .atom_count = 3};
    for (int k = 0; k < 3; k++) {
        int tid = sim->atoms[k].home_trap_id;
        move_back.atom_ids[k] = k;
        move_back.target_x[k] = sim->traps[tid].x_um;
        move_back.target_y[k] = sim->traps[tid].y_um;
    }
    push_op(sim, move_back);

    HardwareOp drop = {.type = OP_AOD_DROP,
                       .label = "AOD Release -> SLM Traps",
                       .duration_us = sim->aod_ramp_us,
                       .atom_count = 3};
    drop.atom_ids[0] = q0;
    drop.atom_ids[1] = q1;
    drop.atom_ids[2] = q2;
    push_op(sim, drop);
}

static void build_demo_entanglement_schedule(SimState *sim) {
    sim->op_count = 0;
    sim->current_op_idx = 0;
    sim->op_elapsed_us = 0.0;

    if (sim->atom_count < 4)
        return;

    int q0 = 0, q1 = 1, q2 = 2, q3 = 3;
    float gate_y = sim->entanglement_bounds.y_um + 0.5f * sim->entanglement_bounds.height_um;
    float pair_sep = 5.2f;

    HardwareOp pump = {.type = OP_STATE_PREP,
                       .label = "Optical Pumping: Q0..Q3 -> |0000>",
                       .duration_us = sim->raman_1q_us,
                       .atom_count = 4,
                       .target_state = QSTATE_ZERO};
    pump.atom_ids[0] = q0;
    pump.atom_ids[1] = q1;
    pump.atom_ids[2] = q2;
    pump.atom_ids[3] = q3;
    push_op(sim, pump);

    HardwareOp pickup1 = {.type = OP_AOD_PICKUP,
                          .label = "AOD Pickup: Qubits 0, 1, 2, 3",
                          .duration_us = sim->aod_ramp_us,
                          .atom_count = 4};
    pickup1.atom_ids[0] = q0;
    pickup1.atom_ids[1] = q1;
    pickup1.atom_ids[2] = q2;
    pickup1.atom_ids[3] = q3;
    push_op(sim, pickup1);

    float dist1 = fabsf(sim->atoms[q0].y_um - gate_y);
    double move1_us = (double)(dist1 / sim->aod_speed_um_us);

    HardwareOp shuttle_in = {.type = OP_AOD_MOVE,
                             .label = "AOD Shuttle -> Entanglement Zone (Pairwise)",
                             .duration_us = move1_us,
                             .atom_count = 4};
    shuttle_in.atom_ids[0] = q0;
    shuttle_in.target_x[0] = -14.0f;
    shuttle_in.target_y[0] = gate_y;
    shuttle_in.atom_ids[1] = q1;
    shuttle_in.target_x[1] = -14.0f + pair_sep;
    shuttle_in.target_y[1] = gate_y;
    shuttle_in.atom_ids[2] = q2;
    shuttle_in.target_x[2] = 14.0f - pair_sep;
    shuttle_in.target_y[2] = gate_y;
    shuttle_in.atom_ids[3] = q3;
    shuttle_in.target_x[3] = 14.0f;
    shuttle_in.target_y[3] = gate_y;
    push_op(sim, shuttle_in);

    HardwareOp h0 = {.type = OP_STATE_PREP,
                     .label = "Raman Hadamard on Q0 -> |+>",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1,
                     .target_state = QSTATE_PLUS};
    h0.atom_ids[0] = q0;
    push_op(sim, h0);

    HardwareOp raman_pre = {.type = OP_RAMAN_1Q,
                            .label = "Raman Ry(pi/2) on Target Qubits 1 & 3",
                            .duration_us = sim->raman_1q_us,
                            .atom_count = 2};
    raman_pre.atom_ids[0] = q1;
    raman_pre.atom_ids[1] = q3;
    push_op(sim, raman_pre);

    HardwareOp cz_pairs = {.type = OP_RYDBERG_CZ,
                           .label = "Global Rydberg CZ (Bell Pairs 0-1 & 2-3)",
                           .duration_us = sim->cz_pulse_us,
                           .atom_count = 4};
    cz_pairs.atom_ids[0] = q0;
    cz_pairs.atom_ids[1] = q1;
    cz_pairs.atom_ids[2] = q2;
    cz_pairs.atom_ids[3] = q3;
    push_op(sim, cz_pairs);

    HardwareOp raman_post = {.type = OP_RAMAN_1Q,
                             .label = "Raman Ry(-pi/2) -> Bell States Ready",
                             .duration_us = sim->raman_1q_us,
                             .atom_count = 2};
    raman_post.atom_ids[0] = q1;
    raman_post.atom_ids[1] = q3;
    push_op(sim, raman_post);

    HardwareOp link_move = {.type = OP_AOD_MOVE,
                            .label = "AOD Re-spacing: Bring Q1 & Q2 within Rb",
                            .duration_us = 28.0,
                            .atom_count = 4};
    link_move.atom_ids[0] = q0;
    link_move.target_x[0] = -18.0f;
    link_move.target_y[0] = gate_y;
    link_move.atom_ids[1] = q1;
    link_move.target_x[1] = -0.5f * pair_sep;
    link_move.target_y[1] = gate_y;
    link_move.atom_ids[2] = q2;
    link_move.target_x[2] = 0.5f * pair_sep;
    link_move.target_y[2] = gate_y;
    link_move.atom_ids[3] = q3;
    link_move.target_x[3] = 18.0f;
    link_move.target_y[3] = gate_y;
    push_op(sim, link_move);

    HardwareOp raman_ghz_pre = {.type = OP_RAMAN_1Q,
                                .label = "Raman Ry(pi/2) on Qubit 2",
                                .duration_us = sim->raman_1q_us,
                                .atom_count = 1};
    raman_ghz_pre.atom_ids[0] = q2;
    push_op(sim, raman_ghz_pre);

    HardwareOp cz_ghz = {.type = OP_RYDBERG_CZ,
                         .label = "Rydberg CZ (Q1-Q2) -> 4-Qubit GHZ State",
                         .duration_us = sim->cz_pulse_us,
                         .atom_count = 2};
    cz_ghz.atom_ids[0] = q1;
    cz_ghz.atom_ids[1] = q2;
    push_op(sim, cz_ghz);

    HardwareOp raman_ghz_post = {.type = OP_RAMAN_1Q,
                                 .label = "Raman Ry(-pi/2) on Qubit 2",
                                 .duration_us = sim->raman_1q_us,
                                 .atom_count = 1};
    raman_ghz_post.atom_ids[0] = q2;
    push_op(sim, raman_ghz_post);

    HardwareOp shuttle_back = {.type = OP_AOD_MOVE,
                               .label = "AOD Shuttle -> Return to SLM Storage",
                               .duration_us = move1_us,
                               .atom_count = 4};
    for (int k = 0; k < 4; k++) {
        int aid = k;
        int tid = sim->atoms[aid].home_trap_id;
        shuttle_back.atom_ids[k] = aid;
        shuttle_back.target_x[k] = sim->traps[tid].x_um;
        shuttle_back.target_y[k] = sim->traps[tid].y_um;
    }
    push_op(sim, shuttle_back);

    HardwareOp drop_all = {.type = OP_AOD_DROP,
                           .label = "AOD Release -> Static SLM Traps",
                           .duration_us = sim->aod_ramp_us,
                           .atom_count = 4};
    drop_all.atom_ids[0] = q0;
    drop_all.atom_ids[1] = q1;
    drop_all.atom_ids[2] = q2;
    drop_all.atom_ids[3] = q3;
    push_op(sim, drop_all);
}

static void build_serial_ghz16_schedule(SimState *sim) {
    sim->op_count = 0;
    sim->current_op_idx = 0;
    sim->op_elapsed_us = 0.0;
    if (sim->atom_count < 16)
        return;

    const float gate_y = sim->entanglement_bounds.y_um + 0.5f * sim->entanglement_bounds.height_um;
    const float pair_sep = 5.2f;

    HardwareOp pump = {.type = OP_STATE_PREP,
                       .label = "Optical Pumping: Q0..Q15 -> |0>^16",
                       .duration_us = sim->raman_1q_us,
                       .atom_count = 16,
                       .target_state = QSTATE_ZERO};
    for (int k = 0; k < 16; k++)
        pump.atom_ids[k] = k;
    push_op(sim, pump);

    HardwareOp h0 = {.type = OP_STATE_PREP,
                     .label = "Raman Hadamard on Root Q0 -> |+>",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1,
                     .target_state = QSTATE_PLUS};
    h0.atom_ids[0] = 0;
    push_op(sim, h0);

    for (int step = 0; step < 15; step++) {
        int a = step;
        int b = step + 1;
        int home_a = sim->atoms[a].home_trap_id;
        int home_b = sim->atoms[b].home_trap_id;

        HardwareOp pick = {.type = OP_AOD_PICKUP,
                           .label = "Serial GHZ: AOD Pickup Pair",
                           .duration_us = sim->aod_ramp_us,
                           .atom_count = 2};
        pick.atom_ids[0] = a;
        pick.atom_ids[1] = b;
        push_op(sim, pick);

        float dist = fabsf(sim->traps[home_a].y_um - gate_y);
        double move_us = (double)(dist / sim->aod_speed_um_us);

        HardwareOp move_in = {.type = OP_AOD_MOVE,
                              .label = "Serial GHZ: Shuttle Pair to Gate Zone",
                              .duration_us = move_us,
                              .atom_count = 2};
        move_in.atom_ids[0] = a;
        move_in.target_x[0] = -0.5f * pair_sep;
        move_in.target_y[0] = gate_y;
        move_in.atom_ids[1] = b;
        move_in.target_x[1] = 0.5f * pair_sep;
        move_in.target_y[1] = gate_y;
        push_op(sim, move_in);

        HardwareOp r1 = {.type = OP_RAMAN_1Q,
                         .label = "Serial GHZ: Raman Ry(pi/2)",
                         .duration_us = sim->raman_1q_us,
                         .atom_count = 1};
        r1.atom_ids[0] = b;
        push_op(sim, r1);

        HardwareOp cz = {.type = OP_RYDBERG_CZ,
                         .label = "Serial GHZ: Rydberg CZ Pulse",
                         .duration_us = sim->cz_pulse_us,
                         .atom_count = 2};
        cz.atom_ids[0] = a;
        cz.atom_ids[1] = b;
        push_op(sim, cz);

        HardwareOp r2 = {.type = OP_RAMAN_1Q,
                         .label = "Serial GHZ: Raman Ry(-pi/2)",
                         .duration_us = sim->raman_1q_us,
                         .atom_count = 1};
        r2.atom_ids[0] = b;
        push_op(sim, r2);

        HardwareOp move_out = {.type = OP_AOD_MOVE,
                               .label = "Serial GHZ: Return Pair to Storage",
                               .duration_us = move_us,
                               .atom_count = 2};
        move_out.atom_ids[0] = a;
        move_out.target_x[0] = sim->traps[home_a].x_um;
        move_out.target_y[0] = sim->traps[home_a].y_um;
        move_out.atom_ids[1] = b;
        move_out.target_x[1] = sim->traps[home_b].x_um;
        move_out.target_y[1] = sim->traps[home_b].y_um;
        push_op(sim, move_out);

        HardwareOp drop = {.type = OP_AOD_DROP,
                           .label = "Serial GHZ: Release Pair to SLM",
                           .duration_us = sim->aod_ramp_us,
                           .atom_count = 2};
        drop.atom_ids[0] = a;
        drop.atom_ids[1] = b;
        push_op(sim, drop);
    }
}

static void build_parallel_ghz16_schedule(SimState *sim) {
    sim->op_count = 0;
    sim->current_op_idx = 0;
    sim->op_elapsed_us = 0.0;
    if (sim->atom_count < 16)
        return;

    const float gate_y = sim->entanglement_bounds.y_um + 0.5f * sim->entanglement_bounds.height_um;
    const float pair_sep = 5.2f;
    const float slot_pitch = 16.0f;

    HardwareOp pump = {.type = OP_STATE_PREP,
                       .label = "Optical Pumping: Q0..Q15 -> |0>^16",
                       .duration_us = sim->raman_1q_us,
                       .atom_count = 16,
                       .target_state = QSTATE_ZERO};
    for (int k = 0; k < 16; k++)
        pump.atom_ids[k] = k;
    push_op(sim, pump);

    HardwareOp h0 = {.type = OP_STATE_PREP,
                     .label = "Raman Hadamard on Root Q0 -> |+>",
                     .duration_us = sim->raman_1q_us,
                     .atom_count = 1,
                     .target_state = QSTATE_PLUS};
    h0.atom_ids[0] = 0;
    push_op(sim, h0);

    const int strides[4] = {2, 4, 8, 16};
    const int offsets[4] = {0, 1, 3, 7};

    for (int round = 0; round < 4; round++) {
        int stride = strides[round];
        int off = offsets[round];
        int num_pairs = 16 / stride;

        HardwareOp pick = {.type = OP_AOD_PICKUP,
                           .label = "Parallel GHZ: Batch AOD Pickup",
                           .duration_us = sim->aod_ramp_us,
                           .atom_count = num_pairs * 2};
        HardwareOp move_in = {.type = OP_AOD_MOVE,
                              .label = "Parallel GHZ: Simultaneous Row Shuttle -> Gate Zone",
                              .duration_us = 0.0,
                              .atom_count = num_pairs * 2};
        HardwareOp r1 = {.type = OP_RAMAN_1Q,
                         .label = "Parallel GHZ: Global Target Ry(pi/2)",
                         .duration_us = sim->raman_1q_us,
                         .atom_count = num_pairs};
        HardwareOp cz = {.type = OP_RYDBERG_CZ,
                         .label = "Parallel GHZ: Simultaneous Global Rydberg CZ",
                         .duration_us = sim->cz_pulse_us,
                         .atom_count = num_pairs * 2};
        HardwareOp r2 = {.type = OP_RAMAN_1Q,
                         .label = "Parallel GHZ: Global Target Ry(-pi/2)",
                         .duration_us = sim->raman_1q_us,
                         .atom_count = num_pairs};
        HardwareOp move_out = {.type = OP_AOD_MOVE,
                               .label = "Parallel GHZ: Simultaneous Return -> SLM Storage",
                               .duration_us = 0.0,
                               .atom_count = num_pairs * 2};
        HardwareOp drop = {.type = OP_AOD_DROP,
                           .label = "Parallel GHZ: Batch AOD Release",
                           .duration_us = sim->aod_ramp_us,
                           .atom_count = num_pairs * 2};

        float max_dist = 0.0f;
        float x_start = -0.5f * (float)(num_pairs - 1) * slot_pitch;

        for (int p = 0; p < num_pairs; p++) {
            int a = p * stride + off;
            int b = a + 1;
            int ha = sim->atoms[a].home_trap_id;
            int hb = sim->atoms[b].home_trap_id;

            float cx = x_start + (float)p * slot_pitch;
            float d = fabsf(sim->traps[ha].y_um - gate_y);
            if (d > max_dist)
                max_dist = d;

            pick.atom_ids[2 * p] = a;
            pick.atom_ids[2 * p + 1] = b;

            move_in.atom_ids[2 * p] = a;
            move_in.target_x[2 * p] = cx - 0.5f * pair_sep;
            move_in.target_y[2 * p] = gate_y;
            move_in.atom_ids[2 * p + 1] = b;
            move_in.target_x[2 * p + 1] = cx + 0.5f * pair_sep;
            move_in.target_y[2 * p + 1] = gate_y;

            r1.atom_ids[p] = b;
            cz.atom_ids[2 * p] = a;
            cz.atom_ids[2 * p + 1] = b;
            r2.atom_ids[p] = b;

            move_out.atom_ids[2 * p] = a;
            move_out.target_x[2 * p] = sim->traps[ha].x_um;
            move_out.target_y[2 * p] = sim->traps[ha].y_um;
            move_out.atom_ids[2 * p + 1] = b;
            move_out.target_x[2 * p + 1] = sim->traps[hb].x_um;
            move_out.target_y[2 * p + 1] = sim->traps[hb].y_um;

            drop.atom_ids[2 * p] = a;
            drop.atom_ids[2 * p + 1] = b;
        }

        double move_us = (double)(max_dist / sim->aod_speed_um_us);
        move_in.duration_us = move_us;
        move_out.duration_us = move_us;

        push_op(sim, pick);
        push_op(sim, move_in);
        push_op(sim, r1);
        push_op(sim, cz);
        push_op(sim, r2);
        push_op(sim, move_out);
        push_op(sim, drop);
    }
}

void sim_reset_execution(SimState *sim) {
    sim->elapsed_time_us = 0.0;
    sim->move_time_us = 0.0;
    sim->pulse_time_us = 0.0;
    sim->gate_count = 0;
    sim->move_count = 0;
    sim->edge_count = 0;
    sim->aod_x_count = 0;
    sim->aod_y_count = 0;
    sim->aod_order_violation = false;
    sim->global_rydberg_beam_on = false;
    sim->active_raman_atom_count = 0;

    for (int i = 0; i < sim->atom_count; i++) {
        int tid = sim->atoms[i].home_trap_id;
        sim->atoms[i].x_um = sim->traps[tid].x_um;
        sim->atoms[i].y_um = sim->traps[tid].y_um;
        sim->atoms[i].start_x_um = sim->atoms[i].x_um;
        sim->atoms[i].start_y_um = sim->atoms[i].y_um;
        sim->atoms[i].target_x_um = sim->atoms[i].x_um;
        sim->atoms[i].target_y_um = sim->atoms[i].y_um;
        sim->atoms[i].in_aod = false;
        sim->atoms[i].excited_rydberg = false;
        sim->atoms[i].raman_active = false;
        sim->atoms[i].blockade_conflict = false;
        sim->atoms[i].entangled_group = -1;
        sim->atoms[i].basis_state = QSTATE_ZERO;
    }

    switch (sim->choreo_mode) {
    case CHOREO_BELL_PHI_PLUS:
        sim->choreo_name = "Bell |Phi+> = (|00> + |11>)/sqrt(2)";
        build_bell_state_schedule(sim, CHOREO_BELL_PHI_PLUS);
        break;
    case CHOREO_BELL_PHI_MINUS:
        sim->choreo_name = "Bell |Phi-> = (|00> - |11>)/sqrt(2)";
        build_bell_state_schedule(sim, CHOREO_BELL_PHI_MINUS);
        break;
    case CHOREO_BELL_PSI_PLUS:
        sim->choreo_name = "Bell |Psi+> = (|01> + |10>)/sqrt(2)";
        build_bell_state_schedule(sim, CHOREO_BELL_PSI_PLUS);
        break;
    case CHOREO_BELL_PSI_MINUS:
        sim->choreo_name = "Bell |Psi-> = (|01> - |10>)/sqrt(2)";
        build_bell_state_schedule(sim, CHOREO_BELL_PSI_MINUS);
        break;
    case CHOREO_GHZ_3Q:
        sim->choreo_name = "3-Qubit GHZ (|000> + |111>)/sqrt(2)";
        build_ghz3_schedule(sim);
        break;
    case CHOREO_GHZ_4Q:
        sim->choreo_name = "4-Qubit GHZ (Parallel Pair + Merge)";
        build_demo_entanglement_schedule(sim);
        break;
    case CHOREO_SERIAL_GHZ16:
        sim->choreo_name = "16-Qubit GHZ - Serial O(N) Ladder";
        build_serial_ghz16_schedule(sim);
        break;
    case CHOREO_PARALLEL_GHZ16:
    default:
        sim->choreo_mode = CHOREO_PARALLEL_GHZ16;
        sim->choreo_name = "16-Qubit GHZ - Parallel O(log N) Tree";
        build_parallel_ghz16_schedule(sim);
        break;
    }

    sim->total_schedule_us = 0.0;
    for (int i = 0; i < sim->op_count; i++) {
        sim->total_schedule_us += sim->ops[i].duration_us;
    }
}

void sim_init(SimState *sim, ArrayPreset preset) {
    sim->lattice_spacing_um = 4.0f;
    sim->blockade_radius_um = 8.5f;
    sim->cz_pulse_us = 0.4f;
    sim->raman_1q_us = 0.5f;
    sim->aod_ramp_us = 15.0f;
    sim->aod_speed_um_us = 0.55f;
    sim->t2_star_us = 2000.0f;

    sim->defect_free_loading = true;
    sim->rng_seed = 42u;
    sim->selected_atom_id = -1;
    sim->selected_trap_id = -1;
    sim->playing = false;
    sim->playback_speed = 1.0f;
    sim->choreo_mode = CHOREO_PARALLEL_GHZ16;

    sim_load_preset(sim, preset);
}

void sim_load_preset(SimState *sim, ArrayPreset preset) {
    sim->preset = preset;
    sim->trap_count = 0;
    sim->atom_count = 0;
    sim->selected_atom_id = -1;
    sim->selected_trap_id = -1;

    switch (preset) {
    case PRESET_256:
        sim->preset_name = "256 Qubits (16x16)";
        sim->rows = 16;
        sim->cols = 16;
        break;
    case PRESET_512:
        sim->preset_name = "512 Qubits (16x32)";
        sim->rows = 16;
        sim->cols = 32;
        break;
    case PRESET_1180:
    default:
        sim->preset = PRESET_1180;
        sim->preset_name = "1,190 Qubits (34x35)";
        sim->rows = 34;
        sim->cols = 35;
        break;
    }

    const float a = sim->lattice_spacing_um;
    const float array_w = (float)(sim->cols - 1) * a;
    const float array_h = (float)(sim->rows - 1) * a;

    const float storage_x0 = -0.5f * array_w;
    const float storage_y0 = 0.0f;

    const float zone_gap_um = 18.0f;
    const float gate_zone_h = 24.0f;
    const float gate_zone_w = fmaxf(array_w + 16.0f, 64.0f);

    sim->storage_bounds = (ZoneBounds){.x_um = storage_x0 - 6.0f,
                                       .y_um = storage_y0 - 6.0f,
                                       .width_um = array_w + 12.0f,
                                       .height_um = array_h + 12.0f};

    sim->entanglement_bounds = (ZoneBounds){.x_um = -0.5f * gate_zone_w,
                                            .y_um = storage_y0 - zone_gap_um - gate_zone_h,
                                            .width_um = gate_zone_w,
                                            .height_um = gate_zone_h};

    const float chip_top = sim->entanglement_bounds.y_um - 10.0f;
    const float chip_bottom = sim->storage_bounds.y_um + sim->storage_bounds.height_um + 10.0f;
    const float chip_w =
        fmaxf(sim->storage_bounds.width_um, sim->entanglement_bounds.width_um) + 20.0f;

    sim->chip_bounds = (ZoneBounds){.x_um = -0.5f * chip_w,
                                    .y_um = chip_top,
                                    .width_um = chip_w,
                                    .height_um = chip_bottom - chip_top};

    uint32_t rng = sim->rng_seed;

    for (int r = 0; r < sim->rows; r++) {
        for (int c = 0; c < sim->cols; c++) {
            if (sim->trap_count >= MAX_TRAPS)
                break;

            int tid = sim->trap_count++;
            float tx = storage_x0 + (float)c * a;
            float ty = storage_y0 + (float)r * a;

            bool loaded = sim->defect_free_loading || (rand_unit(&rng) < 0.88f);

            sim->traps[tid] = (TrapSite){.id = tid,
                                         .x_um = tx,
                                         .y_um = ty,
                                         .row = r,
                                         .col = c,
                                         .zone = ZONE_STORAGE,
                                         .occupied = loaded,
                                         .atom_id = -1};

            if (loaded && sim->atom_count < MAX_ATOMS) {
                int aid = sim->atom_count++;
                sim->traps[tid].atom_id = aid;
                sim->atoms[aid] = (Atom){.id = aid,
                                         .home_trap_id = tid,
                                         .x_um = tx,
                                         .y_um = ty,
                                         .start_x_um = tx,
                                         .start_y_um = ty,
                                         .target_x_um = tx,
                                         .target_y_um = ty,
                                         .in_aod = false,
                                         .excited_rydberg = false,
                                         .raman_active = false,
                                         .blockade_conflict = false,
                                         .entangled_group = -1,
                                         .basis_state = QSTATE_ZERO};
            }
        }
    }

    sim_reset_execution(sim);
}

void sim_reseed_atoms(SimState *sim, uint32_t new_seed) {
    sim->rng_seed = new_seed;
    sim_load_preset(sim, sim->preset);
}

void sim_toggle_defect_free(SimState *sim) {
    sim->defect_free_loading = !sim->defect_free_loading;
    sim_load_preset(sim, sim->preset);
}

static void begin_op(SimState *sim, const HardwareOp *op) {
    sim->global_rydberg_beam_on = false;
    sim->active_raman_atom_count = 0;
    for (int i = 0; i < sim->atom_count; i++) {
        sim->atoms[i].excited_rydberg = false;
        sim->atoms[i].raman_active = false;
    }

    if (op->type == OP_AOD_PICKUP) {
        for (int k = 0; k < op->atom_count; k++) {
            int aid = op->atom_ids[k];
            if (aid >= 0 && aid < sim->atom_count) {
                sim->atoms[aid].in_aod = true;
            }
        }
    } else if (op->type == OP_AOD_MOVE) {
        for (int k = 0; k < op->atom_count; k++) {
            int aid = op->atom_ids[k];
            if (aid >= 0 && aid < sim->atom_count) {
                sim->atoms[aid].in_aod = true;
                sim->atoms[aid].start_x_um = sim->atoms[aid].x_um;
                sim->atoms[aid].start_y_um = sim->atoms[aid].y_um;
                sim->atoms[aid].target_x_um = op->target_x[k];
                sim->atoms[aid].target_y_um = op->target_y[k];
            }
        }
    } else if (op->type == OP_RAMAN_1Q || op->type == OP_STATE_PREP) {
        sim->active_raman_atom_count = op->atom_count;
        for (int k = 0; k < op->atom_count; k++) {
            int aid = op->atom_ids[k];
            if (aid >= 0 && aid < sim->atom_count) {
                sim->atoms[aid].raman_active = true;
            }
        }
    } else if (op->type == OP_RYDBERG_CZ) {
        sim->global_rydberg_beam_on = true;
        for (int k = 0; k < op->atom_count; k++) {
            int aid = op->atom_ids[k];
            if (aid >= 0 && aid < sim->atom_count) {
                sim->atoms[aid].excited_rydberg = true;
            }
        }
    }
}

static void finish_op(SimState *sim, const HardwareOp *op) {
    if (op->type == OP_AOD_MOVE) {
        for (int k = 0; k < op->atom_count; k++) {
            int aid = op->atom_ids[k];
            if (aid >= 0 && aid < sim->atom_count) {
                sim->atoms[aid].x_um = op->target_x[k];
                sim->atoms[aid].y_um = op->target_y[k];
            }
        }
        sim->move_count++;
    } else if (op->type == OP_AOD_DROP) {
        for (int k = 0; k < op->atom_count; k++) {
            int aid = op->atom_ids[k];
            if (aid >= 0 && aid < sim->atom_count) {
                sim->atoms[aid].in_aod = false;
            }
        }
    } else if (op->type == OP_STATE_PREP) {
        for (int k = 0; k < op->atom_count; k++) {
            sim_init_qubit_state(sim, op->atom_ids[k], op->target_state);
        }
        sim->gate_count += op->atom_count;
    } else if (op->type == OP_RAMAN_1Q) {
        sim->gate_count += op->atom_count;
    } else if (op->type == OP_RYDBERG_CZ) {
        const float rb2 = sim->blockade_radius_um * sim->blockade_radius_um;
        for (int i = 0; i < op->atom_count; i++) {
            int a = op->atom_ids[i];
            for (int j = i + 1; j < op->atom_count; j++) {
                int b = op->atom_ids[j];
                float dx = sim->atoms[a].x_um - sim->atoms[b].x_um;
                float dy = sim->atoms[a].y_um - sim->atoms[b].y_um;
                if ((dx * dx + dy * dy) <= rb2) {
                    add_entanglement_edge(sim, a, b);
                    sim->gate_count++;
                }
            }
        }
    }

    sim->global_rydberg_beam_on = false;
    sim->active_raman_atom_count = 0;
    for (int i = 0; i < sim->atom_count; i++) {
        sim->atoms[i].excited_rydberg = false;
        sim->atoms[i].raman_active = false;
    }
}

void sim_step_dt(SimState *sim, float wall_dt_sec) {
    if (!sim->playing || sim->current_op_idx >= sim->op_count) {
        rebuild_aod_crossbars(sim);
        update_blockade_conflicts(sim);
        return;
    }

    double sim_dt_us = (double)wall_dt_sec * 40.0 * (double)sim->playback_speed;

    const HardwareOp *cur = &sim->ops[sim->current_op_idx];
    if (cur->type == OP_RYDBERG_CZ || cur->type == OP_RAMAN_1Q || cur->type == OP_STATE_PREP) {
        sim_dt_us = (double)wall_dt_sec * 1.2 * (double)sim->playback_speed;
    }

    while (sim_dt_us > 0.0 && sim->current_op_idx < sim->op_count) {
        HardwareOp *op = &sim->ops[sim->current_op_idx];
        if (sim->op_elapsed_us == 0.0) {
            begin_op(sim, op);
        }

        double rem = op->duration_us - sim->op_elapsed_us;
        if (sim_dt_us >= rem) {
            sim->op_elapsed_us = op->duration_us;
            sim->elapsed_time_us += rem;
            if (op->type == OP_AOD_MOVE || op->type == OP_AOD_PICKUP || op->type == OP_AOD_DROP) {
                sim->move_time_us += rem;
            } else if (op->type == OP_RAMAN_1Q || op->type == OP_RYDBERG_CZ ||
                       op->type == OP_STATE_PREP) {
                sim->pulse_time_us += rem;
            }

            finish_op(sim, op);
            sim_dt_us -= rem;
            sim->current_op_idx++;
            sim->op_elapsed_us = 0.0;
        } else {
            sim->op_elapsed_us += sim_dt_us;
            sim->elapsed_time_us += sim_dt_us;
            if (op->type == OP_AOD_MOVE || op->type == OP_AOD_PICKUP || op->type == OP_AOD_DROP) {
                sim->move_time_us += sim_dt_us;
            } else if (op->type == OP_RAMAN_1Q || op->type == OP_RYDBERG_CZ ||
                       op->type == OP_STATE_PREP) {
                sim->pulse_time_us += sim_dt_us;
            }
            sim_dt_us = 0.0;

            if (op->type == OP_AOD_MOVE && op->duration_us > 0.0) {
                float tau = (float)(sim->op_elapsed_us / op->duration_us);
                float s = minimum_jerk(tau);
                for (int k = 0; k < op->atom_count; k++) {
                    int aid = op->atom_ids[k];
                    if (aid >= 0 && aid < sim->atom_count) {
                        Atom *a = &sim->atoms[aid];
                        a->x_um = a->start_x_um + (a->target_x_um - a->start_x_um) * s;
                        a->y_um = a->start_y_um + (a->target_y_um - a->start_y_um) * s;
                    }
                }
            }
        }
    }

    if (sim->current_op_idx >= sim->op_count) {
        sim->playing = false;
    }

    rebuild_aod_crossbars(sim);
    update_blockade_conflicts(sim);
}

void sim_step_one_op(SimState *sim) {
    if (sim->current_op_idx >= sim->op_count)
        return;
    HardwareOp *op = &sim->ops[sim->current_op_idx];
    if (sim->op_elapsed_us == 0.0) {
        begin_op(sim, op);
    }
    double rem = op->duration_us - sim->op_elapsed_us;
    sim->elapsed_time_us += rem;
    if (op->type == OP_AOD_MOVE || op->type == OP_AOD_PICKUP || op->type == OP_AOD_DROP) {
        sim->move_time_us += rem;
    } else if (op->type == OP_RAMAN_1Q || op->type == OP_RYDBERG_CZ || op->type == OP_STATE_PREP) {
        sim->pulse_time_us += rem;
    }
    finish_op(sim, op);
    sim->current_op_idx++;
    sim->op_elapsed_us = 0.0;

    rebuild_aod_crossbars(sim);
    update_blockade_conflicts(sim);
}

void sim_set_choreography(SimState *sim, ChoreographyMode mode) {
    sim->choreo_mode = mode;
    sim->playing = false;
    sim_reset_execution(sim);
}

void sim_scrub_to_time(SimState *sim, double target_us) {
    if (target_us < 0.0)
        target_us = 0.0;
    if (target_us > sim->total_schedule_us)
        target_us = sim->total_schedule_us;

    sim->playing = false;
    sim_reset_execution(sim);

    double rem_target = target_us;
    while (rem_target > 1e-6 && sim->current_op_idx < sim->op_count) {
        HardwareOp *op = &sim->ops[sim->current_op_idx];
        if (sim->op_elapsed_us == 0.0) {
            begin_op(sim, op);
        }

        if (rem_target >= op->duration_us) {
            sim->elapsed_time_us += op->duration_us;
            if (op->type == OP_AOD_MOVE || op->type == OP_AOD_PICKUP || op->type == OP_AOD_DROP) {
                sim->move_time_us += op->duration_us;
            } else if (op->type == OP_RAMAN_1Q || op->type == OP_RYDBERG_CZ ||
                       op->type == OP_STATE_PREP) {
                sim->pulse_time_us += op->duration_us;
            }
            finish_op(sim, op);
            rem_target -= op->duration_us;
            sim->current_op_idx++;
            sim->op_elapsed_us = 0.0;
        } else {
            sim->op_elapsed_us = rem_target;
            sim->elapsed_time_us += rem_target;
            if (op->type == OP_AOD_MOVE || op->type == OP_AOD_PICKUP || op->type == OP_AOD_DROP) {
                sim->move_time_us += rem_target;
            } else if (op->type == OP_RAMAN_1Q || op->type == OP_RYDBERG_CZ ||
                       op->type == OP_STATE_PREP) {
                sim->pulse_time_us += rem_target;
            }
            if (op->type == OP_AOD_MOVE && op->duration_us > 0.0) {
                float tau = (float)(sim->op_elapsed_us / op->duration_us);
                float s = minimum_jerk(tau);
                for (int k = 0; k < op->atom_count; k++) {
                    int aid = op->atom_ids[k];
                    if (aid >= 0 && aid < sim->atom_count) {
                        Atom *a = &sim->atoms[aid];
                        a->x_um = a->start_x_um + (a->target_x_um - a->start_x_um) * s;
                        a->y_um = a->start_y_um + (a->target_y_um - a->start_y_um) * s;
                    }
                }
            }
            rem_target = 0.0;
        }
    }

    rebuild_aod_crossbars(sim);
    update_blockade_conflicts(sim);
}

int sim_find_atom_at(const SimState *sim, float x_um, float y_um, float max_radius_um) {
    int best_id = -1;
    float best_d2 = max_radius_um * max_radius_um;

    for (int i = 0; i < sim->atom_count; i++) {
        float dx = sim->atoms[i].x_um - x_um;
        float dy = sim->atoms[i].y_um - y_um;
        float d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best_id = i;
        }
    }
    return best_id;
}

int sim_find_trap_at(const SimState *sim, float x_um, float y_um, float max_radius_um) {
    int best_id = -1;
    float best_d2 = max_radius_um * max_radius_um;

    for (int i = 0; i < sim->trap_count; i++) {
        float dx = sim->traps[i].x_um - x_um;
        float dy = sim->traps[i].y_um - y_um;
        float d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best_id = i;
        }
    }
    return best_id;
}
