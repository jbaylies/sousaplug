# Task T-019: 07 VELVET TORUS & THORP BUTTERFLY — Math Validation, Pitch-Free Unitary Chorus DSP, YUP Processor & Fixtures

- **Task ID:** `T-019`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-019-velvet-torus` (`/Users/jbaylies/Documents/sousaplug_mac/wt-dsp`)
- **Allowed Paths:** `plugins/velvet_torus/`, `libs/sousa_dsp/` (only if adding genuinely reusable headers), `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/dsp/velvet_*`, `tests/dsp/tools/velvet_*`, `coordination/handoffs/T-019-velvet-torus-report.md`

## Context
**06 SALEM FRACTALIZER** (`T-017`) is merged into `main` and heading to Codex Windows (`T-018`). Now we move to Plugin #7: **07 VELVET TORUS & THORP BUTTERFLY** — Pitch-Free Chaotic Chorus & Pitchless Reverb Shuffler (**Family 144** Smooth $\mathbb{T}^3$ Lebesgue-Spectrum Diffeomorphism + **Family 238** $\Theta(\log N)$ Mixing of the Thorp Shuffle; reserved accent `palette.velvetTorus` `#d5a2ff` — ultraviolet iris).

Please consult:
- `/Users/jbaylies/Documents/sousaplug_mac/REALTIME_DSP_FINDINGS.md` (§7 VELVET TORUS & THORP BUTTERFLY)
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/A-smooth-three-torus-diffeomorphism-with-simple-Lebesgue-spectrum-September-23-2026/`
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/Optimal-order-mixing-of-the-Thorp-shuffle-September-26-2026/`
- Existing plugins (`plugins/bloom_matrix/`, `plugins/salem_fractalizer/`) for exact YUP, CMake (`PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "VlTr"`, linking `sousa_velvet_ui` into vst3/au/standalone targets), parameter, telemetry, and test conventions.

## Goals & Acceptance Criteria
1. **Independent Mathematical Validation & Musical Prototyping:**
   - **Zero-Pitch-Warble Guarantee:** Verify rigorously that fixed-length micro-delays + continuous unitary 5-stage Thorp hypercube Givens butterfly (`N = 32` channels, `d = 5`, `80` Givens rotations/sample) produces **0.0 cent pitch drift / zero Doppler warble** on a sustained 440 Hz sine or grand piano chord at 100% wet, while still creating lush, wide, non-repeating stereo chorus / ensemble / velvet cloud motion!
   - **$\mathbb{T}^3$ Smooth Twist-and-Jitter Modulator (Family 144):** Verify that the coupled twist map on $\mathbb{T}^3$ produces smooth, non-periodic modulation angles $\psi_{s,i}(t)$ with flat/broadband low-frequency modulation spectrum (no periodic LFO spikes, no abrupt clicks, zero Lyapunov explosion) compared against standard sine LFOs.
   - **Unitary Energy Conservation & Mixing (Family 238):** Verify `‖v'‖₂ == ‖v‖₂` (unitary Givens butterfly, rounded-down / strictly passive), rapid cross-channel mixing across the 5 hypercube stages, optional subtle feedback ("Cloud" / "Tail") that remains strictly stable under arbitrary automation, and `0.0 ms` latency.
   - Be completely honest about any tradeoffs (e.g., amplitude/phase AM sidebands from rotation rate vs. true pitch-center invariance, comb-filtering coloration vs. velvet diffusion) and tune the musical controls so it sounds **extraordinary** on piano, vocals, synths, and bass!
2. **Production Header-Only DSP + YUP Shell (`plugins/velvet_torus/`):**
   - Clean, RT-safe, zero-allocation C++20 DSP engine (`dsp/velvet_*.h`), `0.0 ms` latency, block-size invariant, `Mix 0%` = bit-exact dry, `Bypass` = smooth 20 ms clickless crossfade.
   - `VelvetTorusProcessor.{h,cpp}`, `VelvetTorusEditor.{h,cpp}` (960 × 600, `YuiView` + fallback), `VelvetTelemetryModel.{h,cpp}`, `velvet_telemetry_consumer.h`.
   - `plugins/velvet_torus/CMakeLists.txt` (`PLUGIN_NAME "VELVET TORUS"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "VlTr"`, `SOUSA_PLUGIN_VELVET_TORUS`, `VST3_CATEGORIES "Fx" "Modulation"`, linking `sousa_velvet_ui` directly into `velvet_torus_vst3_plugin`, `velvet_torus_au_plugin`, `velvet_torus_standalone_plugin`).
3. **Standalone Validation Harness & Real-Engine UI Fixtures:**
   - `tests/dsp/velvet_validation.cpp` registered in `tests/CMakeLists.txt` (with `_WIN32` `_aligned_malloc`/`_aligned_free` `std::align_val_t` `operator new`/`delete` overloads and clamped partial final blocks for MSVC!).
   - Generate two real-engine fixtures in `plugins/velvet_torus/ui/`: e.g., `velvet.models.json` (lush stereo ensemble with active $\mathbb{T}^3$ torus trajectory + 5-stage Thorp butterfly routing) and `velvet_cloud.models.json` (deep velvet feedback cloud mode) — both with numeric `"bypass": 0`.
   - Verify YUP syntax with `-Werror` across all 3 configurations.
4. **Handoff Report (`coordination/handoffs/T-019-velvet-torus-report.md`):**
   - Exact parameter table (`params.*`), exact telemetry table (`telemetry.*`), validation results (including strobe-tuner pitch-invariance measurement & $\mathbb{T}^3$ spectrum flatness), CPU benchmark, and concrete UI visual notes for Codex Windows (`velvet.yui`, e.g., 3D-projected $\mathbb{T}^3$ torus phase trajectory + 5-stage 32-line Thorp hypercube butterfly routing diagram + pitch-lock stability badge).
