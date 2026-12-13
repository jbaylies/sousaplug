# Task T-021: 08 VORTEX SHEET — Math Validation, BKT Planar XY Vortex Phaser & Lipschitz Directional Hilbert DSP, YUP Processor & Fixtures

- **Task ID:** `T-021`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-021-vortex-sheet` (`/Users/jbaylies/Documents/sousaplug_mac/wt-dsp`)
- **Allowed Paths:** `plugins/vortex_sheet/`, `libs/sousa_dsp/` (only if adding genuinely reusable headers), `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/dsp/vortex_*`, `tests/dsp/tools/vortex_*`, `coordination/handoffs/T-021-vortex-sheet-report.md`

## Context
**07 VELVET TORUS** (`T-019`) is merged into `main` and heading to Codex Windows (`T-020`). Now we move to Plugin #8: **08 VORTEX SHEET** — BKT Topological Phase-Unbinding Phaser & Vector-Field Warper (**Family 216** Planar XY BKT Transition + **Family 083** Strong $L^2$ Directional Hilbert Transform Along Lipschitz Vector Fields; reserved accent `palette.vortexSheet` `#59ded7` — electric cyan-teal).

Please consult:
- `/Users/jbaylies/Documents/sousaplug_mac/REALTIME_DSP_FINDINGS.md` (§8 VORTEX SHEET)
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/The-critical-logarithmic-correction-for-the-planar-XY-model-October-5-2026/`
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/Essential-Singularity-of-the-Correlation-Length-in-the-Planar-XY-Model-October-5-2026/`
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/A-uniform-Hilbert-transform-estimate-for-Lipschitz-directions-September-25-2026/`
- Existing plugins (`plugins/velvet_torus/`, `plugins/triadic_phantasm/`, `plugins/dimensional_shatter/`) for exact YUP, CMake (`PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "VxSh"`, `SOUSA_PLUGIN_VORTEX_SHEET`, `VST3_CATEGORIES "Fx" "Modulation"`, linking `sousa_vortex_ui` directly into vst3/au/standalone targets), parameter, telemetry, and test conventions.

## Goals & Acceptance Criteria
1. **Independent Mathematical Validation & Musical Prototyping:**
   - **Planar XY BKT Vortex Unbinding (Family 216):** Simulate a live `10×10` coupled planar rotor sheet $\theta_x \in \mathbb{R}/2\pi\mathbb{Z}$ with cosine coupling $b \sum_{y \sim x} \sin(\theta_y - \theta_x)$ + thermal/audio drive. Verify rigorously that:
     - Winding number around each `1×1` plaquette cleanly detects topological `+1` vortices and `-1` antivortices ($\sum_{\square} \operatorname{wrap}(\Delta\theta) = \pm 2\pi$);
     - Sweeping **Heat** ($T = 1/b$) across the BKT transition genuinely transitions from a **cold, bound-pair algebraic-correlation phase** (smooth, cohesive liquid phaser) to a **hot, unbound free-vortex phase** (drifting $\pm 2\pi$ topological phase slips across the stereo field!).
     - Use deterministic, platform-independent PRNG / update cadence so the lattice dynamics are reproducible and RT-safe (note: updating the `10×10` XY sheet at a clean sub-rate like every 4–16 samples or audio rate — measure CPU and keep total stereo 48 kHz CPU comfortably `≤ 1.5–2.0%`!).
   - **Lipschitz-Horizon Directional Hilbert Readout (Family 083):** Implement the 2D directional Hilbert readout steered by local rotor vectors $v_x = (\cos\theta_x, \sin\theta_x)$ with integration horizon clamped inversely by the local Lipschitz gradient $a(x) = \min(a_{\max}, a_* / (\|\nabla\theta_x\| + \epsilon))$. Verify rigorously that:
     - Even when a sharp $\pm 2\pi$ vortex core passes directly over a stereo readout pickup, the Lipschitz horizon clamp prevents singular $L^2$ gain spikes and keeps the barberpole/phaser rip clickless, bounded, and thrillingly musical!
     - Keep latency low (`≤ 2.0 ms`, e.g., `~1.33 ms` / `64` samples, or `0 ms` if causal/minimum-phase — report exact latency in `getLatencySamples()`, with bit-exact latency-aligned `Mix 0%` and `Bypass`).
   - Be completely honest about finite-size `10×10` lattice physics vs. infinite-volume BKT asymptotics (e.g., crossover vs. sharp thermodynamic singularity) and tune the audio processing so **08 VORTEX SHEET** sounds jaw-dropping on synths, guitars, drums, and pads!
2. **Production Header-Only DSP + YUP Shell (`plugins/vortex_sheet/`):**
   - Clean, RT-safe, zero-allocation C++20 DSP engine (`dsp/vortex_*.h`), block-size invariant, bit-exact `Mix 0%` and `Bypass` (20 ms clickless crossfade), finite & bounded under +40 dBFS / NaN / Inf / extreme automation.
   - `VortexSheetProcessor.{h,cpp}`, `VortexSheetEditor.{h,cpp}` (960 × 600, `YuiView` + fallback), `VortexTelemetryModel.{h,cpp}`, `vortex_telemetry_consumer.h`.
   - `plugins/vortex_sheet/CMakeLists.txt` (`PLUGIN_NAME "VORTEX SHEET"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "VxSh"`, `SOUSA_PLUGIN_VORTEX_SHEET`, linking `sousa_vortex_ui` directly into `vortex_sheet_vst3_plugin`, `vortex_sheet_au_plugin`, `vortex_sheet_standalone_plugin`).
3. **Standalone Validation Harness & Real-Engine UI Fixtures:**
   - `tests/dsp/vortex_validation.cpp` registered in `tests/CMakeLists.txt` (with `_WIN32` `_aligned_malloc`/`_aligned_free` `std::align_val_t` `operator new`/`delete` overloads and clamped partial final blocks for MSVC, no `M_PI`/`__int128`/VLAs).
   - Generate two real-engine fixtures in `plugins/vortex_sheet/ui/`: e.g., `vortex.models.json` (hot unbound vortex phase with live `+1`/`-1` topological vortices and active Lipschitz horizon clamping) and `vortex_cold.models.json` (cold bound phase, smooth aligned vector field) — both with numeric `"bypass": 0`.
   - Verify YUP `-Werror` syntax checks across all 3 configurations.
4. **Handoff Report (`coordination/handoffs/T-021-vortex-sheet-report.md`):**
   - Exact parameter table (`params.*`), exact telemetry table (`telemetry.*`), validation results (vortex count vs. Heat curve, Lipschitz horizon spike suppression, stereo correlation/phase-slip metrics), CPU benchmark, and concrete UI visual notes for Codex Windows (`vortex.yui`, e.g., `10×10` live rotor vector field with `+1` cyan / `-1` coral vortex plaquette markers, stereo pickup rings, and live Lipschitz horizon radius indicator).
