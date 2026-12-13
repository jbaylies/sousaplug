# Task T-023: 09 ECOSYSTEM & GLASS MEMORY — Math Validation, Permanence-Guaranteed Multiband Dynamics & SK Spin-Glass Aging Freeze DSP, YUP Processor & Fixtures

- **Task ID:** `T-023`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-023-ecosystem-glass` (`/Users/jbaylies/Documents/sousaplug_mac/wt-dsp`)
- **Allowed Paths:** `plugins/ecosystem_glass/`, `libs/sousa_dsp/` (only if adding genuinely reusable headers), `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/dsp/ecosystem_*`, `tests/dsp/tools/ecosystem_*`, `coordination/handoffs/T-023-ecosystem-glass-report.md`

## Context
**08 VORTEX SHEET** (`T-021`) is merged into `main` and heading to Codex Windows (`T-022`). Now we build the **9th and final plugin in the Sousaplug suite**: **09 ECOSYSTEM & GLASS MEMORY** — Permanence-Guaranteed Living Multiband Dynamics & Spin-Glass Aging Freeze (**Family 149** Uniform Permanence in Weakly Reversible Mass-Action Systems + **Family 227** Universal Critical-Quench Aging in the Sherrington–Kirkpatrick Model; reserved accent `palette.ecosystem` `#b3d978` — bioluminescent moss-lime).

Please consult:
- `/Users/jbaylies/Documents/sousaplug_mac/REALTIME_DSP_FINDINGS.md` (§9 LIVING ECOSYSTEM & GLASS MEMORY)
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/Uniform-Permanence-in-Weakly-Reversible-Mass-Action-Systems-October-5-2026/`
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/Universality-of-critical-quench-autocorrelations-in-the-Sherrington-Kirkpatrick-model-October-5-2026/`
- Existing plugins (`plugins/vortex_sheet/`, `plugins/velvet_torus/`, `plugins/bloom_matrix/`) for exact YUP, CMake (`PLUGIN_NAME "ECOSYSTEM GLASS"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "EcGl"`, `SOUSA_PLUGIN_ECOSYSTEM_GLASS`, `VST3_CATEGORIES "Fx" "Dynamics"`, linking `sousa_ecosystem_ui` directly into vst3/au/standalone targets), parameter, telemetry, and test conventions.

## Goals & Acceptance Criteria
1. **Independent Mathematical Validation & Musical Prototyping:**
   - **Part A — Weakly Reversible 4-Band Ecosystem (Family 149):**
     - Split audio into 4 clean, phase-coherent bands (e.g., Sub, Low-Mid, Presence, Air via LR4 crossovers) whose dynamic VCA / soft-saturation gains $x_1, x_2, x_3, x_4 > 0$ evolve under a **weakly reversible mass-action reaction network** with rate constants $k_{y \to y'}(t) \in [k_{\min}, k_{\max}]$ driven by the 4 band envelopes!
     - Rigorously verify **uniform permanence** ($\varepsilon_P \le x_i(t) \le \varepsilon_P^{-1}$, strictly positive and bounded without hard clippers, zero `NaN`/`Inf`, zero band extinction) under extreme inputs (+40 dBFS, silence, rapid impulse trains, extreme parameter automation), AND verify that predator-prey / cyclic energy transfer across bands is genuinely audible and musical ("living groove breathing")!
     - Use a stable positive-preserving integrator (e.g., log-space / Patankar / adaptive sub-stepping) so discrete-time updates inherit continuous-time permanence rigorously.
   - **Part B — Critical SK Spin-Glass Aging Freeze ("Glass Memory", Family 227):**
     - Couple $N = 64$ tuned micro-resonators / modes (or a passive 64-mode frustrated spin-glass network with deterministic symmetric $J_{ij} = J_{ji} \in \{\pm 1\} / \sqrt{N}$ at/near critical coupling $\beta_c = 1$) whose **relaxation/decay time explicitly depends on how long a sound was held** (two-time aging $B(s, t)$: short staccato plucks $s$ evaporate quickly, while sustained chords held for 1–2 seconds "age" deeper into the frustrated energy landscape and linger dramatically longer!).
     - Rigorously verify the **two-time aging curve**: measure decay half-life / `T30` after a short 80 ms excitation vs. a long 2.0 s excitation and verify genuine, measurable hold-time-dependent fossilization, while staying strictly bounded / non-explosive!
     - Be completely honest about finite-$N$ (`N = 64`) SK spin-glass physics vs. the $N \to \infty$ GOE-edge universality limit, and tune the interplay between **Ecosystem** (living multiband dynamics) and **Glass Memory** (hold-dependent aging sustain) so the combined plugin is an unforgettable grand finale to the 9-plugin suite!
2. **Production Header-Only DSP + YUP Shell (`plugins/ecosystem_glass/`):**
   - Clean, RT-safe, zero-allocation C++20 DSP engine (`dsp/ecosystem_*.h`), `0.0 ms` latency (or exact reported latency), block-size invariant, bit-exact `Mix 0%` and `Bypass` (20 ms clickless crossfade), target CPU `≤ 1.0–1.5%` at 48 kHz stereo.
   - `EcosystemGlassProcessor.{h,cpp}`, `EcosystemGlassEditor.{h,cpp}` (960 × 600, `YuiView` + fallback), `EcosystemTelemetryModel.{h,cpp}`, `ecosystem_telemetry_consumer.h`.
   - `plugins/ecosystem_glass/CMakeLists.txt` (`PLUGIN_NAME "ECOSYSTEM GLASS"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "EcGl"`, `SOUSA_PLUGIN_ECOSYSTEM_GLASS`, linking `sousa_ecosystem_ui` directly into `ecosystem_glass_vst3_plugin`, `ecosystem_glass_au_plugin`, `ecosystem_glass_standalone_plugin`).
3. **Standalone Validation Harness & Real-Engine UI Fixtures:**
   - `tests/dsp/ecosystem_validation.cpp` registered in `tests/CMakeLists.txt` (with `_WIN32` `_aligned_malloc`/`_aligned_free` `std::align_val_t` `operator new`/`delete` overloads and clamped partial final blocks for MSVC, no `M_PI`/`__int128`/VLAs).
   - Generate two real-engine fixtures in `plugins/ecosystem_glass/ui/`: e.g., `ecosystem.models.json` (active 4-band predator-prey cycle + aged spin-glass chord freeze) and `ecosystem_pluck.models.json` (fresh staccato pluck, young glass age, brisk decay) — both with numeric `"bypass": 0`.
   - Verify YUP `-Werror` syntax checks across all 3 configurations.
4. **Handoff Report (`coordination/handoffs/T-023-ecosystem-glass-report.md`):**
   - Exact parameter table (`params.*`), exact telemetry table (`telemetry.*`), validation results (permanence bounds, two-time aging curve for short vs. long holds, CPU benchmark), and concrete UI visual notes for Codex Windows (`ecosystem.yui`, e.g., 4-node cyclic reaction-network organism diagram with live band flux arrows + 8×8 frustrated spin-glass aging lattice + hold-age / relaxation gauge).
