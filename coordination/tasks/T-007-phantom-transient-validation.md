# Task T-007: Independent Mathematical, Kernel-Construction & DSP Validation for PHANTOM TRANSIENT (Family 076 + 179)

- **Task ID:** `T-007`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-007-phantom-transient` (`wt-dsp`)
- **Allowed Paths:** `libs/sousa_dsp/`, `plugins/phantom_transient/dsp/`, `tests/dsp/`, `coordination/handoffs/T-007-phantom-transient-dsp-report.md`

## Context (Why This Matters)
With **01 IGNITION** built, passing `pluginval` strictness-5, and verified live in Ableton Live 12, we are starting **Phase 6 — Plugin #2: `02 PHANTOM TRANSIENT`** (accent `#78d9ff` in `libs/sousa_ui/yui/tokens.yui`).

The research brief (`REALTIME_DSP_FINDINGS.md`, Family 076 — Ultraflat Real Littlewood Polynomials + Family 179 — Circulant Hadamard Conjecture) proposes:
- Precomputing a bank of real binary `±1` FIR kernels $H(z) = \frac{1}{\sqrt{N}} \sum_{k=0}^{N-1} \varepsilon_k z^{-k}$, $\varepsilon_k \in \{-1, +1\}$ for lengths $N \in \{64, 128, 256, 512, 1024, 2048\}$ (`~1.3–42 ms` at 48 kHz).
- Claimed behavior: `0.0 ms` causal latency, `< 0.5%` CPU (48 kHz stereo), `0.0 dB` EQ coloration (`1 - ε ≤ |H(e^{iω})| ≤ 1 + ε` across `[0, π]`), `0%` nonlinear harmonic distortion, and `10–16 dB` instantaneous snare/kick crest-factor collapse (plus stereo decorrelation / laser-grain morphing across sign banks).

As with IGNITION, **treat every claim in `REALTIME_DSP_FINDINGS.md` as a hypothesis**. In particular, Family 076 is an asymptotic existence/construction theorem for *sufficiently large $N$*—we need your honest engineering evaluation of what spectral flatness (peak-to-peak dB ripple!) is *actually achievable* at practical audio lengths $N \in \{64..2048\}$, how to construct the best real `±1` kernels (stationary-phase chirp / Newman / Rudin–Shapiro / Golay / Lovett–Meka / local-search refinement), and whether pure `±1` vs. hybrid/minimum-ripple correction is needed for true mastering-grade zero coloration.

## Goals & Acceptance Criteria
1. **Verify Family 076 / 179 Claims & Finite-$N$ Reality:**
   - Inspect `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/Ultraflat-real-Littlewood-polynomials-October-5-2026/` (and `The-circulant-Hadamard-conjecture-September-23-2026/` as needed).
   - Construct and benchmark real `±1` kernels at $N \in \{64, 128, 256, 512, 1024, 2048\}$: measure **exact worst-case magnitude ripple** (`min/max |H(e^{iω})|` in dB across a dense 16k-point FFT grid, including DC and Nyquist), **merit factor**, and **group-delay / phase-dispersion profile**.
   - Be candid: if pure `±1` at $N = 64$ or $N = 256$ has ±2–4 dB ripple (which *would* color audio!), measure it honestly and evaluate options (e.g., longer $N$, optimized binary sequences, or an optional lightweight allpass/equalizer correction, or showcasing the exact flatness vs. $N$ tradeoff).
2. **Measure Real Crest-Factor Reduction & Audible Behavior:**
   - Test on Dirac impulses, synthetic kick/snare transients (exponentially decaying low-mid thump + noisy crack), and pink/white noise. Measure actual peak drop (dB) and RMS preservation.
   - Evaluate **clickless morphing/crossfading** between kernel lengths $N$ and stereo L/R sign banks (and optional feedback/cascade stages for the "laser-grain" mode without runaway instability).
3. **Architecture & M4 CPU Benchmark:**
   - Compare direct SIMD `±1` FIR vs. zero-latency partitioned FFT convolution for $N = 64..2048$ (and `48–96 kHz` sample-rate scaling!).
   - Build a clean header-only C++20 core prototype + standalone test/benchmark harness in `/tmp` (`clang++ -std=c++20 -O2 -Wall -Wextra`) and measure real Apple M4 CPU %.
4. **Propose Parameter & Telemetry Contract:**
   - Exact parameter list (HostIDs, IDs, ranges, units, skews, defaults, smoothing, Host Bypass).
   - Compact, trivially copyable telemetry struct for `sousa::LockFreeTelemetryRing` driving the transient waveform + phase-dispersion / crest-reduction visualization.
5. **Deliverable:** Write `coordination/handoffs/T-007-phantom-transient-dsp-report.md` (plus any clean prototype/tests under `plugins/phantom_transient/dsp/` and `tests/dsp/`), and commit cleanly on branch `dsp/T-007-phantom-transient`.
