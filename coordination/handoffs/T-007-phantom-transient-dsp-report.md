# T-007 — PHANTOM TRANSIENT: Independent Math, Kernel-Construction & DSP Validation

- **Owner:** Claude Opus (DSP Lead) · **Branch:** `dsp/T-007-phantom-transient` · **Date:** 2026-12-13
- **Machine:** Apple M4 (macOS 15 / Darwin 24.6), Apple clang 17, `-std=c++20 -O2` (search tools `-O3`)
- **Status:** Validation complete. Prototype DSP + harness committed. **The brief's headline claims do not survive measurement; a re-scoped design that does work is proposed and prototyped (§7).**

---

## 0. Executive summary (read this first)

| Claim in `REALTIME_DSP_FINDINGS.md` (Family 076/179) | Verdict | What we measured |
|---|---|---|
| Real ±1 kernels at N = 64..2048 with `0.0 dB` coloration (`1−ε ≤ \|H\| ≤ 1+ε`) | **False at every practical N** | Best ±1 kernels found: **10.3–16.7 dB peak-to-peak** ripple (N = 64..4096). Exhaustive global optimum for every N ≤ 28: **≥ 4.4 dB** (Barker-13), typically 6–11 dB. Classical constructions are worse (Rudin–Shapiro has true spectral zeros). |
| Family 076 makes this possible | **Misread** | Theorem 1.1 is asymptotic and ineffective: ε → 0 only for N ≥ N₀(ε), with N₀ never computed (Pippenger–Spencer + Lovett–Meka constants). Nothing is claimed — or achievable by us — at N ≤ 4096. |
| `0.0 ms` latency | **True** (any causal FIR) | Zero-latency partitioned convolver, sample-exact impulse response from n = 0. |
| `< 0.5 %` CPU, 48 kHz stereo | **True** | Full stereo engine, 40 ms kernel: **0.17 % of one M4 core @ 48 kHz**, 0.41 % @ 96 kHz, 1.08 % @ 192 kHz. |
| Multiplication-free ±1 FIR is the efficient path | **False** | On M4 a SIMD FMA FIR is **1.8× faster** than the ±1 sign-flip FIR; partitioned FFT convolution is another **5–9×** faster for N ≥ 1024. |
| `0 %` nonlinear distortion / IMD | **True** (it's a linear filter) | — |
| **10–16 dB** snare/kick crest-factor collapse; "4–6 dB louder into the limiter" | **False** | Dirac: −14 … −30 dB (= 10 log₁₀ N, as stated). Synthetic clicks: −6 … −16 dB. **Kick +0.9…−1.7 dB, snare +1.0…−1.6 dB, drum loop +1.6…−1.8 dB, noise ±1.2 dB** (flat shapes, 1.3–40 ms). Peaks can *increase*. |
| Zero-coloration crossfade/morph between sign banks, L/R banks, feedback "laser" cascades | **False** | Crossfade midpoints and L/R mono sums have **−68 … −86 dB comb nulls**; feedback g = 0.5 → 9.5 dB ripple. Series cascades stay flat (0.01 dB). |

**What does work (and is prototyped):** real-valued stationary-phase chirp FIRs designed by alternating projection are flat to **≤ 0.087 dB at N = 64 and ≤ 0.006 dB at N ≥ 256** (≤ 0.001 dB at N ≥ 1024), keep the Dirac crest within ~3.7 dB of the ±1 ideal, run at zero latency for < 0.2 % CPU, and morph click-free. Interestingly, this *is* the analytic heart of Family 076 (stationary-phase oscillatory waves, `sections/waves.tex`) — it is the final rounding to ±1 signs that fails at finite N.

**Product recommendation:** PHANTOM TRANSIENT is a genuinely zero-coloration, zero-latency **creative disperser** ("laser/pew/smear" on transients, uncoloured to 0.01 dB), not a transparent loudness/crest smasher. The marketing copy must change before the contract is locked. Decisions needed are listed in §8.

---

## 1. The mathematics, read independently

### 1.1 Family 076 — Ultraflat real Littlewood polynomials (`build/sections/introduction.tex`)
- Theorem 1.1: ∀ε ∈ (0,1) ∃N₀ s.t. ∀N ≥ N₀ there are signs with (1−ε)√N ≤ |P(z)| ≤ (1+ε)√N on |z| = 1. Important qualifiers:
  1. **Asymptotic and non-effective.** N₀(ε) comes from a fixed auxiliary torus dimension, Pippenger–Spencer packing and Lovett–Meka partial colouring; the paper never bounds it, and nothing indicates it is anywhere near 10³–10⁴. The construction ("all dimensions … are fixed before the final length tends to infinity") is an existence proof, not an algorithm we can run at N = 64..2048.
  2. **Signs depend on N.** No nested bank / prefix family is implied (and Erdélyi's cited result rules out ultraflat partial sums of one series). So "morphing across lengths" gets no help from the theorem.
- The pipeline is: build a continuous unimodular-ish function B_N from **stationary-phase waves with endpoint curvature boosting**, project to indices 0..N−1, then **round coefficients to ±1** by discrepancy. Engineering-wise, steps 1–2 are exactly what makes a flat dispersive real FIR (§3); step 3 is what costs 10+ dB at practical N (§2).

### 1.2 Family 179 — Circulant Hadamard conjecture
- A circulant Hadamard matrix of order N ⇔ a ±1 sequence whose **N-point DFT has constant magnitude √N** (perfectly flat *periodic* spectrum). The paper proves this exists only for N ∈ {1, 4} (and Barker sequences only up to 13). This is the finite-N theorem most relevant to us, and it points **against** the brief: exact binary flatness is impossible even on the N-point DFT grid, let alone the continuous circle.
- Corollary we confirmed numerically (§2.3): Barker-13 is the flattest ±1 kernel of any length ≤ 28 (4.36 dB pk-pk).

### 1.3 A one-line bound that applies to *every* FIR
The only FIR filters with |H(e^{iω})| ≡ 1 are pure delays ±z^{−k}. So "0.0 dB coloration" with a dispersive FIR is always an ε statement. The engineering question is only how small ε is — ≥ 4 dB for ±1 at the lengths we can use, ≤ 0.01 dB for real-valued taps (§3).

---

## 2. Pure ±1 (Littlewood) kernels — measured

All ripple numbers: worst-case max/min of |H| over a **65 536-point grid of [0, π] including DC and Nyquist** (≥ 16× oversampled at N ≤ 4096), normalised by 1/√N. "pp" = 20 log₁₀(max/min).

### 2.1 Classical constructions (`tests/dsp/tools/littlewood_search.cpp base`)
| N | random (median of 50) | Rudin–Shapiro | Legendre, best rotation + append | chirp-sign sgn cos(απk²/N+φ), best α,φ |
|---|---|---|---|---|
| 64 | 41.4 dB | 61.0 dB | 12.6 dB | 12.3 dB |
| 128 | 48.7 | **∞ (exact zero)** | 28.0 | 16.5 |
| 256 | 53.5 | 42.6 | 19.1 | 18.0 |
| 512 | 56.5 | ∞ | 13.6 | 32.9 |
| 1024 | 57.5 | 44.2 | 15.3 | 20.7 |
| 2048 | 56.1 | ∞ | 17.0 | 24.2 |

Rudin–Shapiro (the textbook "flat" binary sequence) is bounded above (+3.01 dB) but **has exact spectral zeros** — a pure notch filter.

### 2.2 Optimised ±1 kernels (iterated local search, shipped as the Littlewood bank)
Objective Σ(r + 1/r − 2)^q, r = |H|²/N on an 8N (N ≤ 256) / 4N grid, staged q = 1…16, Legendre start, single-flip first-improvement descent + random kicks; 1.5–5 CPU-minutes per length. Simulated annealing was tried first and was worse.

| N | pp ripple (max / min) | merit factor | ms @ 48 kHz |
|---|---|---|---|
| 64 | **10.32 dB** (+4.08 / −6.24) | 4.13 | 1.3 |
| 128 | 13.38 | 3.33 | 2.7 |
| 256 | 12.75 (+5.08 / −7.67) | 3.62 | 5.3 |
| 512 | 12.44 | 4.98 | 10.7 |
| 1024 | 13.41 | 4.37 | 21.3 |
| 2048 | 15.09 | 4.46 | 42.7 |
| 4096 | 16.74 (Legendre start; ILS did not improve it) | 6.24 | 85 / 42.7 @ 96k |

Group delay of every ±1 kernel is erratic: std(τ)/N ≈ 0.30 (≈ uniform over the window) — timbrally a short noise burst, not a chirp.

### 2.3 Exhaustive global optimum, N = 6..28 (`P4`, and `scratch` run to 28)
| N | 6 | 8 | 11 | 12 | **13** | 15 | 16 | 19 | 21 | 23 | 24 | 26 | 28 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| optimum pp (dB) | 10.7 | 7.8 | 6.9 | 6.1 | **4.36** | 5.1 | 7.7 | 7.3 | 6.6 | 6.8 | 7.0 | 7.0 | 7.7 |

No downward trend through N = 28. Barker-13 (the last Barker sequence, per Family 179) is the global winner.

### 2.4 How far could a perfect search go? (honest bound)
For r = |H|²/N with mean 1 confined to [a, b], Bhatia–Davis gives Var(r) = 1/F ≤ (1−a)(b−1), F = merit factor. With the best merit factors known at these lengths (≈ 9.85 at N = 64, the exhaustive LABS optimum, and ~6–9 for larger N — literature values, not re-verified here), this only forces **≥ ~2.9 dB** pk-pk. So the true optimum at N = 64 lies somewhere in 2.9–10.3 dB; the small-N exhaustive data (≥ 4.4 dB, typically 6–8) suggests the upper half. Either way: **a ±1 kernel at audio lengths is an EQ with several dB of fine-grained ripple**, and our search gets *harder*, not easier, as N grows. Mastering-grade (≤ 0.1 dB) binary flatness is not available.

---

## 3. The hybrid that works: real-valued flat dispersive kernels

### 3.1 Method (`plugins/phantom_transient/dsp/phantom_kernels.h`)
Alternating projection between **{|H| = 1 on an 8N-point grid}** and **{real taps, support [0, N)}**, started from a stationary-phase target phase φ(ω) = ∫τ. τ(f) is constant below **Focus** (default 80 Hz) and **linear in frequency** above it, between 0.06N and 0.94N samples (Fall: highs first, lows last; Rise: the reverse). Two details mattered:
- **Nyquist phase alignment.** A real filter's Nyquist response is real, so the whole τ profile is shifted by < 1 sample to make φ(π) a multiple of π. Without it some lengths stalled at 0.45 dB; with it every length converges to ≤ 0.09 dB.
- **Linear, not log, frequency warp.** A log warp sounds "musical" but squeezes the top octaves into a few taps: Dirac reduction at 40 ms fell from −29.2 dB to −20.7 dB, and ripple at small N was worse. Rejected.

Scatter (noise-like) kernels: same projection plus a tap clamp |h_k| ≤ 2/√N.

### 3.2 Measured (`P3`, 48 kHz; 96 kHz in the run log)
| Smear | N @48k | Fall/Rise pp ripple | Fall/Rise Dirac peak | Scatter pp | Scatter Dirac | ±1 ideal Dirac | Littlewood pp |
|---|---|---|---|---|---|---|---|
| 1.0 ms | 48 | 0.045 dB | −13.4 dB | 0.55 dB | −10.8 dB | −16.8 dB | (N=64) 10.3 dB |
| 1.33 ms | 64 | **0.087** | −14.3 | 0.47 | −12.0 | −18.1 | 10.3 |
| 2.67 ms | 128 | 0.021 | −17.3 | 0.44 | −15.1 | −21.1 | 13.4 |
| 5.33 ms | 256 | **0.006** | −20.4 | 0.60 | −18.1 | −24.1 | 12.8 |
| 10.7 ms | 512 | 0.005 | −23.5 | 0.55 | −21.1 | −27.1 | 12.4 |
| 21.3 ms | 1024 | 0.001 | −26.5 | 0.69 | −24.1 | −30.1 | 13.4 |
| 40 ms | 1920 | 0.000 | −29.2 | 0.68 | −26.8 | −32.8 | (N=2048) 15.1 |

At 96 kHz the Fall/Rise figures are ≤ 0.041 dB everywhere (≤ 0.002 dB from 5 ms up). Real-valued chirps pay ~3.7 dB of Dirac crest vs the ±1 ideal (a real sinusoidal sweep has a √2 crest factor of its own); Scatter pays ~6 dB.

### 3.3 Peak-clamped noise kernels: the crest-vs-flatness trade-off (scratch sweep, best of 4 seeds, 300 iterations)
| clamp c (|h_k| ≤ c/√N) | 1.0 | 1.15 | 1.3 | 1.5 | 2.0 | 3.0 | ∞ |
|---|---|---|---|---|---|---|---|
| ripple @ N=256 | 10.0 dB | 5.1 | 3.4 | 1.6 | 0.50 | 0.32 | 0.31 |
| Dirac vs ±1 ideal | +1.1 dB | +1.7 | +2.5 | +3.6 | +6.0 | +9.5 | +10 |
Same shape at every N (c = 1.5 → 1.5–2.0 dB; c = 2 → 0.3–0.6 dB). **Smooth chirps dominate this whole curve**: 0.006 dB at +3.7 dB.

### 3.4 Design cost (non-real-time; must run on a worker thread)
Fall/Rise: 0.7 ms (1 ms) … 35 ms (40 ms @ 48k) … 77 ms (40 ms @ 96k). Scatter: 3 … 172 ms @ 48k, 375 ms @ 96k (≈ 0.8 s @ 192k). Littlewood: table lookup.

---

## 4. Audible behaviour

### 4.1 Crest factor & RMS through the full engine (`P5`, Linked, 48 kHz; pk = out/in peak dB, rms = out/in RMS dB)
| Shape, Smear | Dirac | 0.5 ms click | kick | snare | hat | 2-bar drum loop | white | pink |
|---|---|---|---|---|---|---|---|---|
| Fall 1.33 ms | −14.3 / 0.00 | −0.5 | −0.2 | +0.4 | +1.2 | −0.2 / +0.01 | −0.3 / 0.00 | +1.1 / +0.01 |
| Fall 5.33 ms | −20.4 | −6.2 | −1.3 | +0.9 | +0.5 | −0.7 / 0.00 | −0.6 | +0.1 |
| Fall 21.3 ms | −26.5 | −13.3 | −1.3 | −1.3 | −0.3 | −1.2 / 0.00 | +0.7 | +1.2 |
| Fall 40 ms | −29.2 | −16.3 | −1.7 | −1.6 | −1.0 | −1.3 / 0.00 | −0.2 | +0.2 |
| Rise 40 ms | −29.2 | −15.5 | −1.6 | −1.3 | −1.2 | **−1.8** / 0.00 | 0.0 | +0.5 |
| Scatter 21.3 ms | −24.1 | −11.4 | +0.9 | −1.4 | −0.3 | **+1.6** / +0.03 | −0.9 | +1.0 |
| Littlewood 21.3 ms | −30.1 | −12.8 | −0.4 / −0.16 | −0.3 / +0.54 | −1.1 | −0.3 / −0.08 | −0.5 | +0.5 / **−0.75** |

(Signals: synthetic, peak-normalised: kick = 170→50 Hz swept sine + 3 ms noise click; snare = 190 Hz tone + high-passed noise + 2 ms crack; hat = high-passed noise, 30 ms decay; loop = kick/snare/8th hats at 120 bpm. Full table incl. Rise/Scatter at all lengths in the run log. A reference cascade of 8–32 RBJ 2nd-order IIR allpasses at 200 Hz–1 kHz — exactly flat — gave kick −2.9…+2.1 dB, snare −1.1…+0.5, loop −2.3…+1.8 dB (scratch `hybrid.cpp audio`): the same ballpark, so this is a property of linear dispersion, not of our kernels.)

**Why the brief's 10–16 dB does not happen:**
1. **Real drum peaks are not impulses.** A kick's peak lives in its 50–170 Hz body; a sinusoid's peak is invariant to phase, and 1–40 ms of dispersion barely reshapes a 10–20 ms period. Snare/hat energy is noise-like already; dispersing noise yields noise of the same crest factor. Only genuinely impulsive content (edit clicks, rim ticks, synth attack transients, the first ms of a snare crack) gets large reductions — and only at Smear ≳ 5 ms.
2. **Dispersion can raise peaks.** Any allpass has a worst-case input (the time-reversed kernel) whose peak grows by +10 log₁₀ N dB; on ordinary material we saw +0.4 … +2.7 dB in several cells above.
3. **Transparent vs effective is a contradiction.** Published group-delay audibility thresholds are of the order of 1–2 ms in the mid band (Blauert & Laws 1978; we have not run listening tests). At 1.3 ms we measured essentially zero crest benefit; at ≥ 5 ms, where clicks shrink, the effect is audible as a chirp (Fall/Rise) or a short noise-burst smear (Scatter/Littlewood). That is a great *creative* effect and a poor *transparent loudness* tool.
4. RMS is preserved to ±0.01 dB on noise by the flat shapes (CHECKed), confirming zero coloration; Littlewood shifts RMS by up to −1 dB on kick/pink noise because it is an EQ.

### 4.2 Littlewood (±1) as a sound
10–17 dB of narrowband ripple ≈ a dense, random, static comb EQ. On drums it reads as "phasey/metallic grain". It could be an honest **character** option; it cannot be marketed as uncoloured.

### 4.3 Dry/wet Mix is a comb filter (`P6`)
|(1−m) + m·H| for a flat dispersive H: **m = 50 % → nulls of −84 dB**; m = 25 %/75 % → ±6 dB ripple. A Mix knob — or a DAW parallel bus — turns any disperser into a phaser-like comb. The proposed contract omits Mix; Smear is the "amount" control.

### 4.4 Stereo
- **L/R-decorrelated kernels** (different kernel per side): each side flat, **mono sum has −68…−77 dB nulls**. Rejected.
- **M/S (prototype "M/S Wide")**: mid and side get different kernels. **Mono sum stays flat to 0.00 dB** (CHECKed, hard-left impulse), but an off-centre source's *individual* channel shows −77 dB nulls, and a mono source gets no width at all. There is no linear decorrelator that is flat in both mono and per channel; M/S Wide is a creative option, Linked must be the default.

### 4.5 Morphing, cascades, feedback
- **Kernel changes** (Smear/Shape/Focus/Stereo) are applied by loading the new kernel into the idle convolver slot (full input history → no start-up transient) and crossfading equal-gain over 30 ms. `P7` proves the output is the exact blend of the two full convolutions (max error 3e-7): **no click, no gap**. But the blend itself has comb nulls at mid-fade (−86 dB even between adjacent 1/24-octave Smear steps; −77 dB Fall → Rise), i.e. a ~30 ms "swoosh" on sustained material. Mitigation in the prototype: Smear quantised to 1/24 octave and Focus to 1/12 octave so slow automation does not fade every block. Smooth sweeps of Smear are *not* clean; this is inherent to FIR dispersion.
- **Series cascades stay flat** (3× Fall 10 ms: 0.01 dB) — the safe way to get "more laser".
- **Feedback around a flat kernel is a comb**: 1/(1 − gH) ripples 5.4 / 9.5 / 15.1 dB at g = 0.3 / 0.5 / 0.7 and is unstable at g ≥ 1/max|H| (for ±1 kernels max|H| ≈ 1.7 → g < 0.6). Not proposed for v1; if wanted later, it is a resonator, not a disperser.

---

## 5. Architecture & Apple M4 CPU

### 5.1 Convolver (`libs/sousa_dsp/include/sousa_dsp/zero_latency_convolver.h`)
Head taps [0, B) direct-form (SIMD dot, per sample); tail taps [B, N) uniformly partitioned overlap-save with FFT size 2B. Because the tail is delayed by B taps, its output for block j+1 is computed at the end of block j — **zero added latency, exact linear convolution** (max error 2–3e-7 vs double-precision direct convolution for N up to 3841, B = 32/64/128, random host blocks 1…700). Two kernel slots share one input FDL so a newly loaded kernel is exact from its first sample. `RealFft` (`real_fft.h`) is a small allocation-free real FFT (half-size complex radix-2 + split), error ≤ 1.3e-7.

### 5.2 Benchmark (`P10`, one core, % of real time, **stereo**, host block 256)
| fs | Smear | N | direct SIMD FIR | ±1 sign-flip FIR | conv B=32 | B=64 | B=128 | B=256 |
|---|---|---|---|---|---|---|---|---|
| 48k | 1.33 ms | 64 | 0.03 % | 0.04 % | 0.09 % | 0.03 % | 0.06 % | 0.11 % |
| 48k | 5.33 ms | 256 | 0.12 % | 0.16 % | 0.10 % | 0.11 % | 0.14 % | 0.11 % |
| 48k | 21.3 ms | 1024 | 0.44 % | 0.73 % | 0.15 % | **0.13 %** | 0.14 % | 0.19 % |
| 48k | 40 ms | 1920 | 0.80 % | 1.46 % | 0.20 % | **0.15 %** | 0.15 % | 0.20 % |
| 96k | 21.3 ms | 2048 | 1.74 % | 3.13 % | 0.44 % | **0.30 %** | 0.31 % | 0.40 % |
| 96k | 40 ms | 3840 | 3.19 % | 6.13 % | 0.66 % | 0.40 % | **0.36 %** | 0.43 % |

Full engine (M/S, two convolvers, telemetry), Smear 40 ms: **0.15 % @ 44.1k, 0.17 % @ 48k, 0.41 % @ 96k (B=128), 1.08 % @ 192k (B=256)**; while continuously crossfading, ×2 (0.33 % @ 48k). One caveat for the brief's "multiplication-free" premise: **the ±1 sign-flip FIR is 1.8× slower than an FMA FIR** on M4 — the "no multiplies" property has no CPU value on any current CPU. Not measured on x86 / Windows yet; even a 3× slower machine would stay inside the 0.5 % budget at 48 kHz. Work is bursty (one FFT + P complex MACs + IFFT every B samples per active slot), which is harmless at these sizes but worth knowing for very small host buffers.

---

## 6. Prototype files (all framework-free, header-only, C++20)

| File | Purpose |
|---|---|
| `libs/sousa_dsp/include/sousa_dsp/real_fft.h` | Allocation-free real FFT (float), sizes 2^k |
| `libs/sousa_dsp/include/sousa_dsp/zero_latency_convolver.h` | Zero-latency head + UPOLS tail, 2 kernel slots, SIMD dot (`simd4.h`) |
| `plugins/phantom_transient/dsp/phantom_kernels.h` | Kernel design (Fall/Rise chirp, Scatter, Littlewood), `analyseKernel` → `KernelResponse` (ripple, Dirac, 48-point magnitude + group-delay curves for the GUI) |
| `plugins/phantom_transient/dsp/phantom_littlewood_bank.h` | **Generated** ±1 bank, N = 64…4096, with measured ripple / merit factor |
| `plugins/phantom_transient/dsp/phantom_engine.h` | Stereo engine: M/S routing, lock-free kernel mailbox, slot crossfade, bypass fade, smoothed output gain, telemetry |
| `plugins/phantom_transient/dsp/phantom_params.h` | Proposed parameter contract + Smear/Focus quantisers |
| `plugins/phantom_transient/dsp/phantom_telemetry.h` | `PhantomTelemetryFrame` (556 B, trivially copyable) |
| `tests/dsp/phantom_validation.cpp` | Harness P1–P9 functional (4113 checks), P10 benchmark (explicit only) |
| `tests/dsp/tools/littlewood_search.cpp`, `littlewood_genbank.cpp` | Reproduce the ±1 search and regenerate the bank header (not built by CMake) |

Real-time contract: `process()`, `loadKernel()`, `setOutputGainDb()`, `setBypassed()` are allocation-free and lock-free. Kernel design (`designKernelPair`) allocates and takes up to ~0.4 s → **processor must run it on a worker thread** and call `postKernels()` (single-slot SPSC mailbox, returns false while busy; the worker retries with the latest spec). `prepare()` + `setKernelsImmediately()` for the initial kernel in `prepareToPlay`. The processor should wrap `process()` in a flush-to-zero/denormals-off scope (decaying FDL content). Latency reported to the host: **0**.

**Build registration (outside my allowed paths — please add to `tests/CMakeLists.txt`, Antigravity Neon):**
```cmake
# ---- T-007: PHANTOM TRANSIENT kernels, convolver, engine (P1-P9), CPU benchmark (P10) ----
sousa_add_dsp_harness (phantom_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/phantom_validation.cpp")
add_test (NAME phantom_validation COMMAND phantom_validation P1 P2 P3 P4 P5 P6 P7 P8 P9)
set_tests_properties (phantom_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 300)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME phantom_validation_cpu COMMAND phantom_validation P10)
    set_tests_properties (phantom_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()
```
Standalone (what I ran; no YUP involved):
`clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include tests/dsp/phantom_validation.cpp -o phantom_validation && ./phantom_validation` — clean, no warnings. Not yet compiled with MSVC (uses `std::bit_cast`, `std::countr_zero`, `<numbers>`; all C++20) — please include it in the next Windows CTest run.

Note on tooling: `/tmp` writes needed approval in this session, so scratch work lived in the git-ignored `wt-dsp/scratch/` and binaries in `/tmp/t007_*`.

---

## 7. Proposed contract (PROPOSAL — lock after §8 decisions)

### 7.1 Parameters (`phantom_params.h`)
| HostID | id | Name | Range | Default | Skew centre | Notes |
|---|---|---|---|---|---|---|
| 1 | `shape` | Shape | Fall / Rise / Scatter / Littlewood | Fall | — | kernel change → 30 ms crossfade |
| 2 | `smear_ms` | Smear | 1 – 40 ms | 5 ms | 6.32 ms | quantised to 1/24 oct (129 kernels); the "amount" control |
| 3 | `focus_hz` | Focus | 20 – 1000 Hz | 80 Hz | 141 Hz | Fall/Rise: below this, one common delay (bass moved, not smeared); quantised 1/12 oct |
| 4 | `stereo` | Stereo | Linked / M/S Wide | Linked | — | M/S Wide: mono-safe, per-channel comb for off-centre sources |
| 5 | `output_db` | Output | −24 – +12 dB | 0 dB | linear | 20 ms one-pole smoothing |
| 6 | `bypass` | Bypass | Off / On | Off | — | host bypass; 30 ms dry/wet fade, bit-transparent after |

No Mix (§4.3). Latency 0 at every setting.

### 7.2 Telemetry (`phantom_telemetry.h`, `LockFreeTelemetryRing<PhantomTelemetryFrame, 64>`, one frame / 256 samples)
`sequence`, `kernelGeneration`, `sampleRate`, `smearMs`, `fade` (0..1), `inputPeak`, `outputPeak`, `inputRms`, `outputRms`, `peakReductionDb` (50 ms sliding max, gain-compensated; e.g. 23.2 dB on a Dirac through Fall 10 ms), `shape`, `stereo`, `bypassed`, and 32-point min/max traces of input and output (mid) for the transient-smear waveform view. The dispersion visual (group delay vs frequency, magnitude flatness proof) comes from `KernelResponse` computed with each kernel on the design thread — the processor publishes it next to the kernel and the GUI re-reads it when `kernelGeneration` changes. 556 bytes, static_asserted trivially copyable / standard layout.

---

## 8. Product decisions to confirm before locking

1. **Positioning (most important).** Drop "10–16 dB crest collapse / 4–6 dB louder / zero-coloration crest smasher". Honest pitch: *"zero-latency, mathematically flat (±0.01 dB) transient disperser: laser-zap, pew and smear on any transient without touching the EQ"*. Real loudness gains on drums from linear dispersion are ~0–2 dB and not guaranteed. If loudness is the product goal, the honest architecture is dispersion **followed by** a soft clipper/limiter (the broadcast "phase rotator → clipper" chain) — that is nonlinear and contradicts "0 % THD", so it is a scope decision.
2. **Ship Littlewood (±1) mode?** It is the math story but a 10–17 dB static comb EQ. Options: (a) ship as a labelled "Littlewood / Grain" character mode (prototype does this), (b) drop it. I recommend (a) with honest UI copy, or (b) if the brand promise is "never colours".
3. **Smear automation.** Smooth Smear sweeps produce 30 ms comb swooshes at each quantised step. Accept (document "Smear is a set-and-forget control"), or later add an IIR-allpass "sweepable" mode (exactly flat at every instant, but infinite tails and less shape control).
4. **Stereo.** Keep `Linked` default + `M/S Wide`, or ship Linked only. L/R-decorrelated wide is rejected (mono collapse).
5. **Smear range 1–40 ms** at all rates (192 kHz → 7680 taps, ~1.1 % CPU). Littlewood snaps to the nearest bank length ≤ 4096 (so ≤ 21 ms at 192k).
6. **Scatter design time** (up to ~0.4 s @ 96k, ~0.8 s @ 192k) requires the worker-thread design path; the old kernel keeps playing meanwhile. Confirm the processor owns a background design thread (or a shared Sousaplug job queue).
7. **`REALTIME_DSP_FINDINGS.md`** should be corrected (Family 076 is asymptotic; Family 179 is a finite-N *obstruction*; the 10–16 dB and "multiplication-free saves CPU" lines are refuted). I have not edited it (outside my paths).

---

## 9. Reproduce
- Functional: `./phantom_validation` (P1–P9, 4113/4113 pass). Benchmark: `./phantom_validation P10`.
- ±1 search: `littlewood_search base` (§2.1), `littlewood_search opt N rounds seed kick over > ils_N.txt` (parameters in the file header), then `littlewood_genbank <dir> plugins/phantom_transient/dsp/phantom_littlewood_bank.h`.
- Exhaustive N ≤ 20 is P4; N = 21–28 was run with the scratch `exhaust.cpp` (same algorithm) — results in §2.3.
- Not committed (git-ignored `scratch/`, exploratory): `exhaust.cpp` (N 21–28), `hybrid.cpp` (clamp sweep §3.3, IIR-allpass reference §4.1, early linear-chirp design). Every number used for a decision is either reproduced by `phantom_validation` or by the committed tools; the scratch-only ones are labelled as such above. Happy to promote either file if wanted.
