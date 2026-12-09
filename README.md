# Neutral-Atom QPU Hardware & Entanglement Visualizer

> **Built with:** C17, raylib, CMake + Ninja
> **AI Pair-Programming Assistant:** Google Gemini Hydrogen

An interactive, 2D top-down hardware visualizer written in **C17** and **raylib** to demonstrate how neutral-atom quantum processors physically execute circuits, generate multi-qubit entanglement, and hit timing/coherence bottlenecks.

Rather than simulating quantum state vectors or tensor networks, this engine visualizes **deterministic hardware kinematics and pulse schedules**—making it fast enough to render **1,000+ optical tweezer sites** at real-time frame rates while illustrating the exact physical trade-offs faced by platforms like QuEra, Pasqal, and Atom Computing.


---

## Core Concepts Visualized

1. **Zoned Optical Tweezer Architecture:**
   * **Storage Zone:** Static Spatial Light Modulator (SLM) traps holding idle qubits with low crosstalk.
   * **Entanglement (Gate) Zone:** Dedicated interaction region where atoms are brought within the **Rydberg blockade radius ($R_b$)** to execute two-qubit $CZ$ gates.
2. **AOD Shuttling & Crossbar Constraints:**
   * Mobile **Acousto-Optic Deflector (AOD)** tweezers pick up atoms from SLM sites and shuttle them across the chip.
   * Visualizes **row/column order-preservation constraints** (AOD rows and columns cannot cross each other) and shows why parallel row/column moves enable massive parallelism—until routing congestion forces serialization.
3. **Time-Scale Asymmetry & Decoherence ($T_2^*$):**
   * **Rydberg / Raman Laser Pulses:** Sub-microsecond ($\sim 0.2\text{–}0.5\,\mu\text{s}$).
   * **Physical Atom Transport:** Tens to hundreds of microseconds ($\sim 50\text{–}250\,\mu\text{s}$) governed by minimum-jerk trajectories to avoid parametric heating and atom loss.
   * Shows why non-local connectivity inflates gate counts and drains the $T_2^*$ coherence budget.
4. **Entanglement Choreographies:**
   * **Bell Pair Preparation:** Pick up $\rightarrow$ shuttle into $R_b$ $\rightarrow$ $\pi/2 - CZ - \pi/2$ $\rightarrow$ return.
   * **Multi-Qubit GHZ Growth:** Side-by-side comparison of a **serial ladder** ($O(N)$ depth, heavy $T_2^*$ decay) vs. **parallel AOD row/column shuttling** ($O(\log N)$ depth).

---

## Default Hardware Reference Parameters

| Parameter | Default Value | Physical Meaning |
| :--- | :--- | :--- |
| **Array Presets** | 256 ($16\times16$), 512 ($32\times16$), 1,180 ($35\times34$) | Industry QPU scales (Aquila to 1,000+ qubit class) |
| **SLM Lattice Spacing ($a$)** | $4.0\,\mu\text{m}$ | Distance between adjacent static traps |
| **Rydberg Blockade Radius ($R_b$)** | $8.5\,\mu\text{m}$ | Interaction radius for $CZ$ blockade ($R_b > a$) |
| **Rydberg $CZ$ Pulse Duration** | $0.4\,\mu\text{s}$ | Two-qubit entangling laser pulse time |
| **Single-Qubit Raman Pulse** | $0.5\,\mu\text{s}$ | Local/global $R_x, R_y$ rotation time |
| **AOD Transport Speed** | $\sim 0.55\,\mu\text{m}/\mu\text{s}$ | Safe shuttling velocity before heating/loss |
| **Coherence Time ($T_2^*$)** | $2,000\,\mu\text{s}$ ($2.0\,\text{ms}$) | Total phase-coherence budget |

---

## Directory Layout

```text
neutral-atom-viz/
├── CMakeLists.txt
├── .clangd
├── README.md
└── src/
    ├── main.c       # Entry point, window/camera loop, input & HUD dispatch
    ├── sim.h        # Data structures: traps, atoms, AOD crossbars, pulse schedule
    ├── sim.c        # Kinematics, choreographies (Bell, GHZ), timing & T2* tracking
    ├── render.h     # 2D rendering & HUD interface
    └── render.c     # Batched rendering of SLM/AOD traps, blockade rings, timeline
