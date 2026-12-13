# Sousaplug — System Architecture

## Monorepo Structure
- `external/yup/` — Pinned YUP C++20 submodule (no per-plugin duplication).
- `libs/sousa_params/` — Parameter definitions, stable HostIDs, DataTree state versioning, and lock-free DSP→GUI telemetry (`LockFreeTelemetryRing`, `MeteringSnapshot`).
- `libs/sousa_dsp/` — Shared real-time DSP building blocks (ZDF solvers, SIMD helpers, oversampling, denormal guards, smoothing).
- `libs/sousa_ui/` — Shared YUI tokens, palettes, custom controls, and portable GLSL shaders compiled into `.ysl` bundles.
- `plugins/<name>/` — Independent plugin targets (`dsp/`, `ui/`, `CMakeLists.txt`). Each plugin compiles its shared core once via `yup_audio_plugin()` and links only VST3 (+ AUv2 on macOS).
- `tests/` — Google Test DSP/contract suites and headless `yup_yui_tool` visual/lint checks.

## DSP-to-GUI Decoupling Contract
1. The audio thread never touches GUI objects, allocates, or locks.
2. Parameters flow host/GUI → DSP via YUP's lock-free `AudioParameter` / `AudioParameterHandle`.
3. Visualization telemetry flows DSP → GUI via `sousa::LockFreeTelemetryRing<SampleT, N>` and atomic snapshots.
4. GUI agents can build and test every plugin UI independently using simulated telemetry JSON models (`*.models.json`) and `yup_yui_tool render`.
