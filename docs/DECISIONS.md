# Architecture & Project Decisions (ADR Log)

## ADR-001: License — GNU General Public License v3.0
- **Decision:** All original Sousaplug plugins and libraries are licensed under **GPL-3.0-or-later**.
- **Rationale:** User decision. Compatible with YUP (ISC) and Steinberg VST3 SDK (dual GPLv3 / proprietary).

## ADR-002: Shipping Plugin Formats
- **Decision:** macOS (arm64) VST3 + AUv2; Windows (x86_64) VST3; Linux (x86_64) VST3 (compile + ABI validation target while YUP Linux VST3 matures).
- **Excluded:** CLAP, LV2, AUv3, AAX, VST2.

## ADR-003: YUP Dependency Strategy
- **Decision:** Pin `https://github.com/kunitoki/yup` as a Git submodule at `external/yup` (initially `7f4d751`).
- **Note:** The user's local Windows edit to `modules/yup_rhi/native/yup_GpuDevice_d3d.cpp` in `C:\Users\jbayl\Music\sousaplug\yup` has been submitted upstream to the YUP developer and is left untouched there while `yup_yui_tool` builds; we will fast-forward the submodule once merged upstream.

## ADR-004: First Vertical-Slice Plugin — IGNITION
- **Decision:** Build **IGNITION** (Family 143 Quintic Liénard Subcritical Resonator) first in Phase 5.
- **Rationale:** Lowest DSP risk (~80 lines ZDF C++, 0 ms latency), exercises full parameter + lock-free phase-space telemetry contract, and validates YUI + custom GLSL `.ysl` rendering on both Metal and D3D11 without relying on experimental D3D11 full-3D tiers.

## ADR-005: Collaboration House Rule
- **Decision:** Prompt and treat every agent collaborator with the same clarity, respect, and context you would want yourself.

## ADR-006: IGNITION Contract Locked (Phase 3 → Phase 4)
- **Decision:** Lock IGNITION's 16-parameter contract (`HostID` 1–16) and 520-byte `IgnitionTelemetryFrame` (pushed every 256 samples via `LockFreeTelemetryRing<IgnitionTelemetryFrame, 64>`), with:
  1. **Bloom cap:** $\mu \in [0.005, 0.2]$ (core runs at `1×`, `0.0 ms` latency, no core oversampling).
  2. **Post-core `Color` stage:** Approved 0–100% ADAA asymmetric waveshaper after the Family 143 core for rich harmonic character without disturbing `r1`/`r2` bistable physics.
  3. **Chord mode stereo architecture:** Mono-sum 24-voice SIMD bank with stereo panning across voices (wide stereo image at half the CPU of a 48-voice dual-stereo bank).
  4. **Input protection:** `tanh` soft-clip pre-stage to eliminate Nyquist chatter on extreme spikes.
  5. **Quench curve:** Extra linear damping $\kappa$ (0–50% approaches saddle-node $\Delta$; 50–100% fast kill up to $\kappa_{\text{kill}} = 0.55/\mu$).
