# Task T-011: 03 DIMENSIONAL SHATTER — Math Validation, 2D→3D Anderson Waveguide Mesh DSP, YUP Processor & Models Fixture

- **Task ID:** `T-011`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-011-dimensional-shatter` (`wt-dsp`)
- **Allowed Paths:** `plugins/dimensional_shatter/`, `libs/sousa_dsp/`, `tests/CMakeLists.txt`, `tests/dsp/`, `CMakeLists.txt`, `coordination/handoffs/T-011-dimensional-shatter-report.md`

## Context
Both **01 IGNITION** and **02 PHANTOM TRANSIENT** are built, passing 5/5 CTest + `pluginval` strictness-5, and auditioned live in Ableton Live 12! The user authorized us to proceed autonomously through the remaining plugins overnight, trusting our engineering and musical judgment.

**Plugin #3: `03 DIMENSIONAL SHATTER`** (reserved accent `palette.dimensionalShatter` `#a8a1ff` in `libs/sousa_ui/yui/tokens.yui`):
- **Math source:** Family 261 (`Pure-Point-Spectrum-for-the-Two-Dimensional-Anderson-Model-at-Every-Positive-Disorder-September-23-2026` & `Absolutely-Continuous-Spectrum-for-Weak-Disorder-Anderson-Models-in-Dimensions-at-Least-Three-September-23-2026` in `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/`).
- **Brief concept:** 144-junction Digital Waveguide Mesh (DWM) continuously morphing between a **2D sheet (`12×12×1`)** and a **3D folded volume (`6×6×4`)** via energy-preserving interlayer scattering coupling $g_z \in [0, 1]$ (`Dimension 2.00 → 3.00`), with site-specific micro-disordered stub impedances $Y_0(x) = h\,\omega_x$ (`Disorder`) so 2D traps crystal-like localized modes while 3D delocalizes into a lush diffuse reverb cloud.

## Goals & Acceptance Criteria (Combined Validation + Vertical-Slice Processor)
1. **Independent Math & Passivity Validation:**
   - Verify exact passivity (energy conservation / strict contraction $|S| \le 1$) of the scattering junction with disordered stub impedance $Y_0(x)$ AND continuous 2D↔3D coupling $g_z \in [0, 1]$ — note: if $Y_0(x)$ can go negative (`ω_x ∈ [-1, 1]`), a naive denominator `sum(g_k) + Y_0(x) + G_loss` could violate passivity! Ensure **strictly passive** positive stub admittances (or passive reactive/allpass/delay-length disorder) so the mesh is **mathematically guaranteed stable (zero blow-up, zero NaN/Inf)** at every parameter setting and automation rate!
   - Empirically verify the audible/measurable 2D→3D delocalization contrast (e.g., spatial participation ratio / IPR or modal density / stereo energy spread at `Dimension = 2.0` vs `3.0` with positive `Disorder`).
   - Design musically great controls (e.g., `Dimension` 2.00–3.00, `Disorder` 0–100%, `Decay / RT60` 0.2–12 s or damping, `Size` scaling short prime delays, `Damp` HF absorption, `Width`, `Mix` 0–100%, `Output`, `Bypass` — use your best DSP judgment!).
2. **Framework-Free Engine + YUP `AudioProcessor` & `YuiView` Editor Shell:**
   - Keep pure C++20 DSP in `plugins/dimensional_shatter/dsp/` (zero audio-thread allocations/locks, `0.0 ms` latency, smooth parameter ramps, bit-exact settled bypass, M4 CPU benchmark `< 2%` stereo at 48 kHz).
   - Wire `plugins/dimensional_shatter/source/` (`DimensionalShatterProcessor`, `DimensionalShatterEditor`, `ShatterTelemetryModel`) following the exact proven pattern of `plugins/ignition/` and `plugins/phantom_transient/`:
     - Explicit permanent `HostID`s (`1..N`, `withBypass(true)` on last param, `OutputGain` category on Output).
     - Versioned `DataTree` state (`version = 1`).
     - Lock-free `ShatterTelemetryFrame` (trivially copyable, ≤ 1024 bytes, pushed every 256 samples) carrying per-node energy/localization telemetry (e.g. `12×12` or `6×6×4` energy grid / 36-to-144 normalized node energies, spatial localization index / IPR, `dimension`, `disorder`, stereo peak/RMS meters) so Codex Windows can render a gorgeous 2D lattice → 3D volumetric crystal-shatter visualization!
     - `plugins/dimensional_shatter/CMakeLists.txt` (`TARGET_NAME dimensional_shatter`, `PLUGIN_NAME "DIMENSIONAL SHATTER"`, `PLUGIN_ID "com.sousaplug.dimensional_shatter"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "DmSh"`, VST3 + AUv2 only, embedding `plugins/dimensional_shatter/ui/shatter.yui` importing `"../../../libs/sousa_ui/yui/controls.yui"`, linking `sousa_shatter_ui` directly into format targets!).
     - Add `option (SOUSA_PLUGIN_DIMENSIONAL_SHATTER "Build DIMENSIONAL SHATTER plugin" ON)` to root `CMakeLists.txt` and register the DSP test executable in `tests/CMakeLists.txt`.
3. **Real-Engine UI Fixtures:**
   - Generate `plugins/dimensional_shatter/ui/shatter.models.json` (2D localized crystal state, `dimension = 2.0`, high disorder) AND `plugins/dimensional_shatter/ui/shatter_3d.models.json` (3D delocalized hall state, `dimension = 3.0`) from real engine runs, with numeric `"bypass": 0`!
4. **Verification:**
   - Compile & run standalone `clang++ -std=c++20 -O2 -Wall -Wextra` DSP + passivity + localization + block-size-invariance + CPU benchmark tests.
   - Syntax-check all `plugins/dimensional_shatter/source/*.cpp` with `-Werror` against `/Users/jbaylies/Documents/yup` headers (embedded + fallback modes).
   - Do **not** run full YUP CMake builds on this Mac.
5. **Deliverable:** Write `coordination/handoffs/T-011-dimensional-shatter-report.md` (including exact parameter & telemetry tables for Codex Windows) and commit cleanly on `dsp/T-011-dimensional-shatter`.
