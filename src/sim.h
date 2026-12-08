#ifndef SIM_H
#define SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_TRAPS 1600
#define MAX_ATOMS 1600
#define MAX_AOD_LINES 64
#define MAX_ENTANGLEMENT_EDGES 2048
#define MAX_SCHEDULE_OPS 512

typedef enum {
    CHOREO_BELL_PHI_PLUS = 0, // |Phi+> = (|00> + |11>)/sqrt(2)
    CHOREO_BELL_PHI_MINUS,    // |Phi-> = (|00> - |11>)/sqrt(2)
    CHOREO_BELL_PSI_PLUS,     // |Psi+> = (|01> + |10>)/sqrt(2)
    CHOREO_BELL_PSI_MINUS,    // |Psi-> = (|01> - |10>)/sqrt(2)
    CHOREO_GHZ_3Q,            // 3-Qubit GHZ: (|000> + |111>)/sqrt(2)
    CHOREO_GHZ_4Q,            // 4-Qubit GHZ (Parallel Pairwise + Merge)
    CHOREO_SERIAL_GHZ16,      // 16-Qubit GHZ — Serial O(N) Ladder
    CHOREO_PARALLEL_GHZ16,    // 16-Qubit GHZ — Parallel O(log N) Tree
    CHOREO_COUNT
} ChoreographyMode;

typedef enum {
    PRESET_256 = 0,  // 16 x 16 = 256 sites (Aquila-class scale)
    PRESET_512 = 1,  // 32 x 16 = 512 sites (Mid-scale zoned array)
    PRESET_1180 = 2, // 35 x 34 = 1190 sites (1,000+ qubit class)
    PRESET_COUNT
} ArrayPreset;

typedef enum { ZONE_STORAGE = 0, ZONE_ENTANGLEMENT = 1 } ZoneType;

typedef struct {
    int id;
    float x_um;
    float y_um;
    int row;
    int col;
    ZoneType zone;
    bool occupied;
    int atom_id;
} TrapSite;

typedef enum {
    QSTATE_ZERO = 0, // |0> hyperfine ground state (Cyan)
    QSTATE_ONE = 1,  // |1> hyperfine clock state (Violet/Indigo)
    QSTATE_PLUS = 2, // |+> = (|0> + |1>)/sqrt(2) superposition (Teal/Mint)
    QSTATE_MINUS = 3 // |-> = (|0> - |1>)/sqrt(2) superposition (Coral/Orange)
} QubitBasisState;

typedef struct {
    int id;
    int home_trap_id;
    float x_um;
    float y_um;
    float start_x_um;
    float start_y_um;
    float target_x_um;
    float target_y_um;
    bool in_aod;
    bool excited_rydberg;
    bool raman_active;
    bool blockade_conflict;
    int entangled_group;
    QubitBasisState basis_state;
} Atom;

typedef struct {
    int atom_a;
    int atom_b;
} EntanglementEdge;

typedef enum {
    OP_AOD_PICKUP = 0, // Ramp up AOD tweezer intensity on selected atoms
    OP_AOD_MOVE,       // Minimum-jerk spatial transport of AOD-held atoms
    OP_AOD_DROP,       // Hand off atoms to static traps / turn off AOD
    OP_STATE_PREP,     // Optical pumping to |0> + initial basis rotation to |1>/|+>/|->
    OP_RAMAN_1Q,       // Single-qubit local/global rotation (Rx / Ry / Hadamard)
    OP_RYDBERG_CZ,     // Two-qubit Rydberg blockade entangling pulse (d < Rb)
    OP_IDLE_WAIT       // Dwell / synchronization buffer
} HardwareOpType;

typedef struct {
    HardwareOpType type;
    const char *label;
    double duration_us;
    int atom_ids[64];
    float target_x[64];
    float target_y[64];
    int atom_count;
    QubitBasisState target_state;
} HardwareOp;

typedef struct {
    float x_um;
    float y_um;
    float width_um;
    float height_um;
} ZoneBounds;

typedef struct {
    ArrayPreset preset;
    const char *preset_name;

    ChoreographyMode choreo_mode;
    const char *choreo_name;
    double total_schedule_us;

    // Hardware physical parameters (micrometers & microseconds)
    float lattice_spacing_um; // Default: 4.0 um
    float blockade_radius_um; // Default: 8.5 um
    float cz_pulse_us;        // Default: 0.4 us
    float raman_1q_us;        // Default: 0.5 us
    float aod_ramp_us;        // Default: 15.0 us
    float aod_speed_um_us;    // Default: 0.55 um/us
    float t2_star_us;         // Default: 2000.0 us (2.0 ms)

    // Array & atom state
    int rows;
    int cols;
    int trap_count;
    int atom_count;
    bool defect_free_loading;
    uint32_t rng_seed;

    TrapSite traps[MAX_TRAPS];
    Atom atoms[MAX_ATOMS];

    // Active AOD crossbar tone coordinates
    int aod_x_count;
    float aod_x_tones[MAX_AOD_LINES];
    int aod_y_count;
    float aod_y_tones[MAX_AOD_LINES];
    bool aod_order_violation;

    // Active laser pulse visual flags
    bool global_rydberg_beam_on;
    int active_raman_atom_count;

    // Entanglement correlation graph
    EntanglementEdge edges[MAX_ENTANGLEMENT_EDGES];
    int edge_count;

    // Hardware execution schedule
    HardwareOp ops[MAX_SCHEDULE_OPS];
    int op_count;
    int current_op_idx;
    double op_elapsed_us;
    bool playing;
    float playback_speed;

    ZoneBounds storage_bounds;
    ZoneBounds entanglement_bounds;
    ZoneBounds chip_bounds;

    // Telemetry counters
    double elapsed_time_us;
    double move_time_us;
    double pulse_time_us;
    int gate_count;
    int move_count;
    int selected_atom_id;
    int selected_trap_id;
} SimState;

void sim_init(SimState *sim, ArrayPreset preset);
void sim_load_preset(SimState *sim, ArrayPreset preset);
void sim_reseed_atoms(SimState *sim, uint32_t new_seed);
void sim_toggle_defect_free(SimState *sim);
void sim_reset_execution(SimState *sim);
void sim_step_dt(SimState *sim, float wall_dt_sec);
void sim_step_one_op(SimState *sim);

void sim_set_choreography(SimState *sim, ChoreographyMode mode);
void sim_scrub_to_time(SimState *sim, double target_us);
void sim_init_qubit_state(SimState *sim, int atom_id, QubitBasisState state);
void sim_init_all_qubits(SimState *sim, QubitBasisState state);

int sim_find_atom_at(const SimState *sim, float x_um, float y_um, float max_radius_um);
int sim_find_trap_at(const SimState *sim, float x_um, float y_um, float max_radius_um);

#endif // SIM_H
