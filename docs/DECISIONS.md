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

## ADR-007: IGNITION Transition Refinements & Grid-Locking Policy (T-002)
- **Decision:** Accept Claude Opus's three T-002 refinements:
  1. **Latch state tracking during Quench:** "Latched" tracks the actual singing cycle as Quench pulls it inward so a singing voice at Quench 45% remains visibly Latched rather than flickering to Igniting.
  2. **Smooth energy-based voice gain compensation:** Count active voices by energy rather than a hard latched integer to eliminate the `+9.5 dB` step jump when an 8-voice chord crosses Quench 50%.
  3. **Sample-grid locking at `fs/6, fs/4, fs/3`:** Accept and document the `+0.59 dB` / `-0.66 dB` amplitude and `3–10 cent` pull at exact submultiples (`8, 12, 16 kHz` at 48 kHz); normal musical pitches sit `≥ 21` cents away and do not lock at default Bloom.

## ADR-008: PHANTOM TRANSIENT Contract Locked (Phase 6 — Plugin #2)
- **Decision:** Lock PHANTOM TRANSIENT's 6-parameter contract (`HostID` 1–6: `shape`, `smear_ms`, `focus_hz`, `stereo`, `output_db`, `bypass`) and `PhantomTelemetryFrame` (pushed every 256 samples via `LockFreeTelemetryRing<PhantomTelemetryFrame, 64>`, plus static `KernelResponse` curves refreshed on `kernelGeneration` change):
  1. **Positioning:** Ultraflat (`±0.01 dB` at $N \ge 256$), zero-latency (`0.0 ms`), 0%-distortion finite-window transient disperser. **No Mix knob** (avoids `-84 dB` comb nulls) and **no post-clipper**.
  2. **Shapes (`HostID 1`):** `Fall`, `Rise`, `Scatter` (flat/near-flat real-valued stationary-phase FIR kernels), plus `Littlewood` (explicitly labeled **"Littlewood Grain"** character mode using the searched `±1` binary bank with `10–17 dB` lo-fi coloration).
  3. **Stereo (`HostID 4`):** `Linked` (default, `0.00 dB` flat, mono-safe) and `M/S Wide` (`0.00 dB` flat mono sum, wide side dispersion).
  4. **Off-thread kernel design:** Parameter changes affecting kernel design (`shape`, `smear_ms`, `focus_hz`, `stereo`) are quantized and designed asynchronously on a background worker thread, then crossfaded clicklessly over `30 ms` on the audio thread.

## ADR-009: Deterministic Offline-Bounce Kernel Wait (PHANTOM TRANSIENT)
- **Decision:** Allow `processBlock()` to wait for the background kernel worker **exclusively when `isOfflineProcessing()` is true** (never during real-time playback), ensuring bit-identical offline bounces when kernel parameters are automated.

## ADR-010: 03 DIMENSIONAL SHATTER Contract Locked (Phase 6 — Plugin #3)
- **Decision:** Lock DIMENSIONAL SHATTER's 9-parameter contract (`HostID` 1–9 in `shatter_params.h`, default `Dimension = 2.00D`, `Size` min `50%`, `Disorder` default `50%`) and `ShatterTelemetryFrame` (144-node lattice energies + participation ratio + precomputed 2D/3D node layout arrays).
- **Passivity guarantee:** Strictly non-negative stub admittances $Y_0 = h \cdot 12 \cdot (1 + \omega)/2$ guarantee energy preservation (`4.4e-16`) across all parameter settings and automation rates.

## ADR-011: 04 TRIADIC PHANTASM Contract Locked (Phase 6 — Plugin #4)
- **Decision:** Lock TRIADIC PHANTASM's 9-parameter contract (`HostID` 1–9 in `triadic_params.h`, including odd/even `Resonance` blend, `Law` 1–3 dynamic scaling, slope ratio morph, Self/Ghost/Imprint sidechain modes) and `TriadicTelemetryFrame` (45 fields).
- **DSP Architecture:** Exact odd-lag discrete Hilbert kernel (flat to `0.0003`), `2×` halfband oversampling below 64 kHz (`-101.5 dB` aliasing), `195`-sample (`4.06 ms` @ 48 kHz) reported latency with bit-exact latency-aligned Mix and Bypass, and automatic sidechain activation on first non-silent auxiliary buffer.

## ADR-012: 05 BLOOM MATRIX Contract & Non-Normal Stability Architecture (Phase 6 — Plugin #5)
- **Decision:** Lock BLOOM MATRIX's 10-parameter contract (`HostID` 1–10 in `bloom_params.h`: `bloom`, `swell_ms`, `decay_s`, `damping`, `predelay_ms`, `low_cut_hz`, `width`, `mix`, `output_db`, `bypass`) and `BloomTelemetryFrame` (39 fields in `BloomTelemetryModel`).
- **DSP Architecture & Findings-Doc Corrections:**
  1. **Block lower-triangular shear cascade (`S0 (8) → S1 (8) → C32(1,4) Ramanujan core (32)`):** Replaces the literal `A = (U + σN)/w(U + σN)` proposal, which yields `max_k ‖A^k‖ ≤ 1.044` and crests at 2 ms. The 3-stage shear cascade achieves genuine forward-time bloom cresting at `78–412 ms` (`+4.3` to `+18.1 dB` swell depth) with `0.0 ms` latency and `0.57%` M4 CPU.
  2. **Rigorous Diagonal-Similarity Lyapunov Certificate:** Crouzeix's numerical-radius bound `w(A) ≤ r < 1` holds for fixed matrices with equal delays, not arbitrary unequal delays or time-varying switching (counterexamples verified in `bloom_validation.cpp` B4). Instead, stability under arbitrary unequal delays and per-sample automation is proved via a closed-form diagonal stage-weight Lyapunov energy `V` (0 increases across all tests) with passive one-pole damping and rounded-down Givens/Hadamard factors. No SDP or worker thread is needed.
  3. **Scattering cost:** Deterministic nonbipartite 4-regular Ramanujan circulant `C32(1,4)` uses 4 Givens matching layers (`8` multiplies/channel, exact orthogonality) rather than `4` multiply-adds/channel (a symmetric 0/±1 weighing matrix `W(32,4)` cannot be connected on 32 vertices).

## ADR-013: 06 SALEM FRACTALIZER Contract & Algebraic Detents Architecture (Phase 6 — Plugin #6)
- **Decision:** Lock SALEM FRACTALIZER's 11-parameter contract (`HostID` 1–11 in `salem_params.h`: `beta`, `detent`, `crush`, `fold`, `crystal`, `root_hz`, `ring_ms`, `spread`, `mix`, `output_db`, `bypass`), default `beta = 1.7220838` (Salem I, preserving Family 153 identity), and adaptive halfband oversampling latency (`38` samples @ 44.1/48 kHz, `31` @ 88.2/96 kHz, `0` @ 176.4/192 kHz, `≤ 0.87 ms`, `-108.4 dBc` aliasing).
- **Findings-Doc Corrections & Honest Positioning:**
  1. **Exact Quartic Salem Count:** There are **exactly two** quartic Salem numbers in `(1, 2)`: `1.7220838` (`x⁴ - x³ - x² - x + 1`, `a = 1, b = -1`) and `1.8832035` (`x⁴ - 2x³ + x² - 2x + 1`, `a = 2, b = 1`). The conjugate angle formula is `cos θ = (a - β - β⁻¹)/2` (`a = 2` for Salem II).
  2. **Audible Crystallization Mechanism:** Bernoulli-convolution Fourier singularity at Salem reciprocals is asymptotic (measurable only at fold depths `ξ ≥ 395`, clearest near `5e9`), not audible at audio wavefolder depths (`ξ ≤ 16`). Audible, measurable spectral locking comes from the 5-voice folded Galois choir (`Root · β^k`, `k = -2..2`), which locks strongly at low-degree algebraic landmarks (Golden Ratio, `√3`, `3:2`). The plugin markets its 15 landmarks honestly as **algebraic detents**, highlighting Salem I & II as the signature Family 153 pair with exact integer reciprocal-quartic constellations.

## ADR-014: 07 VELVET TORUS & THORP BUTTERFLY Contract & Symmetric-Tap Pitch Theorem (Phase 6 — Plugin #7)
- **Decision:** Lock VELVET TORUS's 11-parameter contract (`HostID` 1–11 in `velvet_params.h`: `rate`, `depth`, `diffusion`, `size`, `cloud`, `tone_hz`, `width`, `bass_lock_hz`, `mix`, `output_db`, `bypass`) and `0.0 ms` latency.
- **DSP Architecture & Findings-Doc Corrections:**
  1. **Symmetric Tap Pairs (`D ± δ_j`):** Fixed single taps with a moving unitary matrix still produce `0.83–18 c` phase warble. Reading every line at a symmetric pair `D ± δ_j` makes the shuffled transfer function strictly real times `e^{-iωD}`, yielding **provable pure-AM pitch-exactness** (`0.00004 c` p99 at 440 Hz, `≤ 0.023 c` on piano chord partials at 100% wet, vs. `9.25 c` for a classic chorus).
  2. **Fixed-Point `T³` Twist-and-Jitter Map (`K = 2`):** A runnable finite map cannot simultaneously have `λ = 0` and a flat Lebesgue spectrum (that holds only in the non-constructive Family 144 limit). `K = 2` (`λ = 0.50`, spectral flatness `0.97`, exact bijection on `(Z/2³²)³`) gives bit-identical, non-repeating `C²` B-spline modulation across Mac and Windows.
  3. **Passivity & Cost:** Exact 5-stage Thorp hypercube Givens butterfly (`κ = 1 - 2⁻¹⁶`) + balanced one-pole Tone + `κ_fade`-scaled Size crossfade gives a per-sample Lyapunov energy proof under arbitrary automation (`1.10%` M4 CPU, `1.28%` with Cloud; findings doc's `~0.3%` was optimistic).

## ADR-015: 08 VORTEX SHEET Contract & BKT / Directional-Hilbert Architecture (Phase 6 — Plugin #8)
- **Decision:** Lock VORTEX SHEET's 11-parameter contract (`HostID` 1–11 in `vortex_params.h`: `heat`, `flow`, `spin`, `horizon`, `size_ms`, `tone_hz`, `resonance`, `width`, `mix`, `output_db`, `bypass`), Heat → `T/Tc = 0.30 + 1.40·heat` (`Tc` at 50%), `1.5 ms` reported latency (`72` samples @ 48 kHz), and Lipschitz clamp constants (`a* = 1.5`, `ε = 0.05`, horizon slew limit `4` lattice units/lattice time).
- **DSP Architecture & Findings-Doc Corrections:**
  1. **Fixed-Point Underdamped XY Sheet:** Replaced the findings-doc SDE `√(2K/b) dW` (which samples `b²` instead of `b`) with an integer fixed-point underdamped Langevin integrator matching Metropolis bond energy to `≤ 0.0015` (pinned cross-platform checksum `19e20a635a7a1335`).
  2. **Heat/Flow/Spin Drive:** Replaced audio-phase edge drive (which aliases at lattice rate) with Heat + Flow + top-row Spin torque, creating charge-sorted vortex drift across the stereo field and a finite-size BKT crossover centered at `Tc` (`0.90%` M4 CPU).
  3. **Lipschitz Horizon Clamp Role:** A finite discrete directional Hilbert readout is already `L²`-bounded (`≤ 1.56` frozen); the Family 083 `a*/(|∇θ| + ε)` clamp specifically bounds **Doppler tap-speed spikes** (`3.5×` lower p99, `3.3×` lower peak on hot sheets) when vortex cores cross a pickup.

## ADR-016: 09 ECOSYSTEM & GLASS MEMORY Contract & Permanence/Aging Architecture (Phase 6 — Plugin #9)
- **Decision:** Lock ECOSYSTEM GLASS's 15-parameter contract (`HostID` 1–15 in `ecosystem_params.h`: `metabolism_hz`, `hunger`, `depth_db`, `drive`, `xover_low_hz`, `xover_mid_hz`, `xover_high_hz`, `glass`, `age_time_s`, `freeze`, `decay_s`, `tune_cents`, `mix`, `output_db`, `bypass`), `0.0 ms` latency, rate box `L = 0.35` (2:1 rate span), default `Depth = 18 dB`, fixed SK glass seed `0x5EC0C1A57D7`, and held-tonal-presence detection.
- **DSP Architecture & Findings-Doc Corrections:**
  1. **Weakly Reversible Organism (Family 149):** Deficiency 0 guarantees a unique complex-balanced equilibrium per fixed rate vector (no free self-oscillation; musical groove breathing is driven along a `Q = 0.62` damped spiral with `r ≥ 0.994` groove lock). Bounding rate span to `L = 0.35` keeps the Patankar-integrated permanence floor musically useful (`ε_P = 0.118` adversarial, `≥ 0.56` on real audio at `+40 dBFS`, `Σx = 4` exact).
  2. **Critical SK Spin-Glass Aging (Family 227):** Paramagnetic TAP dynamics on the 64-spin `±1` SK sample at `β = 1` guarantees every frozen glass thaws (`m = 0` unique fixed point at `h = 0`) while achieving `6.9×` T30 aging (`0.23 s` on 80 ms plucks → `1.59 s` on 2 s holds, up to `3.44 s` at Freeze 100%) using slowest-edge-coordinate readout and tonal-presence gating so drums/noise stay young (`φ ≤ 0.04`).
