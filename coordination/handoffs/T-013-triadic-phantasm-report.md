# T-013 Handoff — 04 TRIADIC PHANTASM: Trilinear Hilbert Exciter & Sidechain Cross-Synthesizer, Engine, YUP Processor, Fixtures

- **Owner:** Claude Opus (DSP Lead)
- **Branch:** `dsp/T-013-triadic-phantasm`
- **Status:** `COMPLETE` on this Mac.
  - **Verified:** standalone harness (99/99 functional checks + 6/6 CPU checks); YUP `-Werror` syntax checks of all three `source/*.cpp` in 3 configurations.
  - **Not verified here:** CMake configure, the link, pluginval, any host test, MSVC (§9).

## 1. Summary

| Acceptance item | Result |
|---|---|
| Exact trilinear response | The block evaluator matches the exact discrete symbol (including interpolation) to **2.75e-7** over 36 random real triads (V1). |
| Kernel | The literal sketch in the findings doc (every integer lag, weight 1/(πk)) has the **sawtooth** symbol `1 − θ/π`: the quadrature gain is only 0.5 at θ = π/2. **Fixed:** odd lags with `2/(πk)` (the standard discrete Hilbert transformer). Its symbol is flat to ±3e-4 on [0.1π, 0.9π], at half the taps. |
| Harmonic triads vs noise, compared with `x³` | **Supported: tonal vs noise.** At equal RMS, the operator passes tonal material over white noise by **+8.4 dB (D)** and **+17.2 dB (S)** more than `x³` does. **Not supported: "chord-aware" in energy.** Harmonic and inharmonic chords respond within 0.01 (§3.3). |
| `A³` level scaling | Envelope-normalised drive with a **Law** control (wet ∝ A^Law). Law 1: a −60 dBFS input gives a **−60.0 dBFS** wet, where the raw cube would give −144. Slopes are exactly 1.000 / 2.000 / 3.000 dB/dB. Loud input is held by a +6 dBFS op-rate ceiling (wet peak ≤ +8.5 dBFS on abuse input). |
| Aliasing of `u·v·w` | **2× is required and sufficient.** Fold-back below 19 kHz: **0 dB re. peak at 1×** vs **−101.5 dB at 2×** (48 kHz). At ≥ 64 kHz host rates the operator runs at 1× (fold-back lands above 24 kHz). |
| Latency | **195 samples = 4.06 ms** at 48 kHz (4.42 ms at 44.1 k; < 3.8 ms at 88.2–192 k), reported via `setLatencySamples()`. The wet energy centroid sits on the reported latency to within **0.034 samples**. Latency never depends on a parameter. |
| Dry path / bypass | Mix 0 % = the input delayed by exactly the latency, **bit-exact**, under automation. Bypass (parameter or host) is a 20 ms crossfade, then the **bit-exact latency-aligned dry**. |
| Sidechain | Optional stereo `Role::Auxiliary` bus. Without sidechain audio, Ghost / Imprint are **bit-identical to Self** (graceful fallback). Once latched, the sidechain **gates** the wet (exact silence when it stops). On a drum sidechain, wet on-beat / off-beat contrast is **+25 dB** (Self: +0.2 dB). |
| Real-time rules | 0 allocations in 2000 automated `process()` calls. Bit-identical output for 1 / 3 / 64 / 512 / random blocks (stereo, mono, with sidechain). NaN never enters the operator. |
| CPU (M4, stereo) | **0.62 %** at 48 kHz, 0.57 % at 44.1 k, 0.67 % at 96 k. Ghost with a stereo sidechain costs the same. |
| YUP shell | `TriadicPhantasmProcessor` (9 params, HostID 1–9, `OutputGain` on 8, `withBypass(true)` on 9, `DataTree` v1), `TriadicPhantasmEditor`, `TriadicTelemetryModel` (45 names). |
| Fixtures | `ui/triadic.models.json` (Self, 4:5:6 triad) and `ui/triadic_sidechain.models.json` (Ghost, golden slopes, drum loop). Both from real engine + consumer runs, with `"bypass": 0`. |

## 2. The operator (`dsp/triadic_operator.h`)

```
P−[c] = Σ_k c_k · u[c − r1·kΔ] · v[c − r2·kΔ] · w[c − kΔ]
P+[c] = Σ_k c_k · u[c + r1·kΔ] · v[c + r2·kΔ] · w[c + kΔ]
D = P− − P+   (trilinear Hilbert transform)
S = P− + P+   (its even, "resonant" companion)
```

- **Lags.**
  - Odd k = 1, 3, …, 63 (32 taps).
  - Weights `c_k = 2/(πk) · cos²(πk/130)` (Hann).
  - The lag step Δ is an integer at the operator rate: 5 at 88.2–96 kHz, 10 at 176.4–192 kHz.
  - The one-sided window is ±315 op samples (3.28 ms at 96 k, 3.57 ms at 88.2 k).
- **Symbols.** For a triad (ω1, ω2, ω3) with θ = Δ(r1ω1 + r2ω2 + ω3):
  - D gives `−i·m(θ)`, with `m(θ) = 2Σ c_k sin kθ ≈ sgn θ`.
  - S gives `s(θ) = 2Σ c_k cos kθ ≈ −(2/π) ln|tan(θ/2)|`.
  - By Parseval, both have mean-square 2Σc² = 0.975.
- **Slopes.**
  - Morph 0 → 1 interpolates α = (1, 2, 3) → (1, φ, φ²).
  - The slopes are normalised to the largest one: r = α/α3, with r3 = 1.
  - Consequences: w is read at integer lags; the window, and so the latency, is the same for every Morph value. Both slope sets have α1 + α2 = α3 (§3.3).
- **Interpolation.** u and v are read at fractional lags with 4-point Lagrange. Per-tap offsets and weights are rebuilt only when Morph moves (once per 16-sample operator block).
- **Evaluation.** Blocks of 16 operator samples. The inner loop runs over time, so it vectorises.
- **Hilbert sign range.**
  - m ≈ sgn holds while |r1 f1 + r2 f2 + f3| < F/(2Δ) = **9.6 kHz**. Above that the ±90° sign alternates every 9.6 kHz. That is a property of any sampled-lag kernel; |m| stays 1.
  - Near an aligned line the null is ~190 Hz wide (in the same r-weighted frequency): m = 0.93 at θ = 0.02π. This width is fixed by the < 5 ms latency budget.

## 3. Independent validation of the REALTIME_DSP_FINDINGS claims

### 3.1 Exact response (V1, V2)

**Aligned triad**, cross configuration (u, v, w distinct), with r1ω1 + r2ω2 − ω3 = 0:

| Output | Result |
|---|---|
| D | **−95.9 dB** (1:2:3) / −94.0 dB (golden), relative to a detuned triad, which passes at exactly \|m\| = 1.00 |
| S | **+9.4 dB** = s(0) |

So the trilinear Hilbert transform **nulls** the arithmetic-progression triads; it does not light them up. The "resonance edge" of the findings doc is real, but it belongs to the even companion S.

### 3.2 Comparison with a memoryless `x³` (V3, operator at 96 kHz, equal input RMS)

| Input | D re. `x³` | S re. `x³` | E[S²]/(E[S²]+E[D²]) |
|---|---|---|---|
| white noise (48 k, upsampled 2×) | −11.3 dB | −11.5 dB | 0.490 |
| 440 Hz tone | −3.0 dB | +6.3 dB | 0.894 |
| harmonic minor-7 chord (6 harmonics each) | −2.9 dB | +5.7 dB | 0.879 |
| inharmonic version (partials h^1.13) | −2.8 dB | +5.4 dB | 0.870 |

**What is true.**
1. The operator is a coherence detector. At distinct times, the three factors of white noise are independent, so the products average out. Measured as tonal-over-noise preference beyond `x³`: **+8.4 dB (D)** and **+17.2 dB (S)**.
   - This is the finite-window analogue of the Gowers cancellation.
   - Audibly: breath, pick noise and hiss excite far less wet than notes do.
2. S keeps the wet on the input's own partials. On an inharmonic 7-partial input, the share of output energy on the input's partials is:

   | Output | Share on the input's partials |
   |---|---|
   | `x³` | 74.6 % |
   | D | 65.5 % |
   | S | **82.1 %** |

   D is the "phantom" mode: it creates the most new lines.
3. In a simultaneous tone + noise mix (0 dB SNR), lattice SNR is:

   | Signal | Lattice SNR |
   |---|---|
   | input | +0.5 dB |
   | `x³` | −3.1 dB |
   | **D** | **−4.8 dB** |
   | **S** | **+3.7 dB** |

   Only S improves on `x³`.

**What is not true.**
1. **"Chord-aware": lighting up harmonic triads while cancelling inharmonic mud.** Harmonic and inharmonic chords differ by 0.01 in the S/D ratio and by 0.1 dB in level.
2. **Why.** Both slope sets satisfy α1 + α2 = α3. So every partial's self-triad (ω, ω, −ω) is exactly aligned, and those triads dominate the resonance. Distinct-partial alignments (e.g. h = 1, 4, 3 for 1:2:3) exist for harmonic spectra, but they are a small energy share.
3. **D in a simultaneous mix.** D is *worse* than `x³` for a tone buried in noise: it has no "noise² × tone → tone" contraction term to help. The noise rejection is temporal (noise-only passages), not simultaneous.

**Design consequence.** The **Resonance** control blends D → S at equal power:

| Resonance | Character |
|---|---|
| 0 % | pure trilinear Hilbert: quadrature halo, most new partials |
| 100 % | resonant: reinforces the input's partials and aligned relatives, cleanest on noisy material |

Default 30 %.

### 3.3 Level law (V4, engine, 48 kHz, chord)

| Law | −60 dBFS in | −40 | −30 | −18 | slope |
|---|---|---|---|---|---|
| 1.00 | **−60.0** | −40.0 | −30.0 | −18.0 | 1.000 |
| 2.00 | −102.1 | −62.1 | −42.1 | −18.1 | 2.000 |
| 3.00 | −144.2 | −84.2 | −54.2 | −18.2 | 3.000 |

**Gain law.**
- `g = e_M^Law · e_ref^(1−Law) / (e_u e_v e_w)`.
- Detector floors: −80 dBFS for the main, **−50 dBFS for the sidechain**. The sidechain floor is the cross-mode gate.
- At Law 3 the wet is the raw cube, independent of the detector.

**Calibration.**
- At Law 1, a −18 dBFS chord gives a wet of **±0.00 dB**, at Resonance 0 % and at 100 %.
- White noise at the same RMS gives **−6.9 dB** (Resonance 0 %) and **−15.5 dB** (100 %).

**Detector.**
- Signal chain: mean square → linear 2 ms → asymmetric 3 ms / 150 ms → linear 2 ms.
- It reads the **newest** input sample, a full window ahead of the operator centre. So a transient is already in the gain before it reaches the heavy central taps.
- **Measured bug, fixed:** without the linear pre-stage, the near-Nyquist components of x² were demodulated by the asymmetric stage into slow gain AM. That produced **−54 dB** sidebands at Law 1 / 44.1 kHz; it is now −91.4 dB, the same floor as Law 3.

**Loud input and silence.**
- A +12 dBFS gated square peaks at 2.67 (**+8.5 dBFS**): the +6 dBFS op-rate tanh ceiling, plus the decimator's Gibbs ripple, plus the DC blocker. This is a safety device and does not engage at normal levels (`limiter` = 0 in both fixtures).
- Digital silence in gives exact silence out.

### 3.4 Aliasing (V5)

**Half-band** (63 taps, Kaiser, 90 dB):
- Passband ripple 0.0003 dB to 0.200·fs2×; −0.007 dB at 20 kHz.
- ≥ 89.6 dB from 0.296·fs2× (28.4 kHz at 48 k).
- Up + down delay: 31 host samples.

**Fold-back:** 9 + 11 kHz two-tone (products up to 33 kHz). The figure is the worst non-cubic line below 19 kHz, re. peak:

| Host rate | 1× | **2× (shipped)** |
|---|---|---|
| 48 kHz, Resonance 0 / 100 % | 0.0 / −16.7 dB | **−101.5 / −103.8 dB** |
| 44.1 kHz, Resonance 0 / 100 % | 0.0 / 0.0 dB | **−91.1 / −95.4 dB** |
| 48 / 44.1 kHz, Law 1 (adds detector) | — | −101.3 / −91.4 dB |

**Why 2× is enough.**
- Products of a ≤ 24 kHz input reach 72 kHz. At 96 kHz they fold to ≥ 24 kHz, and the decimator removes them (the (N+1)/2 rule for a cubic).
- **4× is not needed.** The residual products in the 24–28.4 kHz transition band fold to 19.6–24 kHz, above the audible band.
- At ≥ 64 kHz host rates the operator runs at 1×: fold-backs land above 20 kHz and the cost stays flat.

### 3.5 Latency (V6)

| Host rate | Operator | Lag step Δ | Window (one-sided) | Latency |
|---|---|---|---|---|
| 44.1 kHz | 2× | 5 | 3.57 ms | 195 samples = **4.42 ms** |
| 48 kHz | 2× | 5 | 3.28 ms | 195 samples = **4.06 ms** |
| 88.2 kHz | 1× | 5 | 3.57 ms | 330 = 3.74 ms |
| 96 kHz | 1× | 5 | 3.28 ms | 330 = 3.44 ms |
| 176.4 kHz | 1× | 10 | 3.57 ms | 645 = 3.66 ms |
| 192 kHz | 1× | 10 | 3.28 ms | 645 = 3.36 ms |

**Composition at 2×:** latency = (window + read-back + 2·31 − 1)/2 host samples.
- The read-back (14 or 15 op samples) covers the 16-sample operator block.
- Its parity is chosen so that the total is a whole host sample.

**Checks.**
- Wet energy centroid of a Gaussian burst = input centroid + latency to within **0.034 samples** (1×/2×, Morph 0/100, Resonance 0/100).
- Mix 0 % equals the input delayed by 195 samples bit-exactly, while Mode, Morph, Resonance, Law, Low Cut and Width are automated.

### 3.6 Engine contract (V7–V12)

- **V7, block size:** bit-identical output for blocks of 1 / 3 / 64 / 512 / random. Covered: stereo and mono, with and without a sidechain that appears mid-run, and 14 automation events including mode changes, bypass and host bypass.
- **V8, bypass:** parameter and host bypass follow a linear 20 ms crossfade (error ≤ 1.0e-6 against a reference), then the bit-exact latency-aligned dry. Output −12 dB is exact to 1e-5 dB. Width 0 % makes the wet mono.
- **V9, sidechain:**
  - **Fallback.** No sidechain (null pointers), or a connected but silent one, gives output bit-identical to Self for Ghost and Imprint.
  - **Latch.** The sidechain latches on its first sample above −90 dBFS.
  - **Routing change.** 10 ms fade-out, switch, fade-in. The max wet step around the switch is 0.187, against 0.188 in steady state: no click.
  - **Gate.** When the sidechain stops, the wet reaches exact silence (−476 dBFS).
  - **Level.** Ghost wet is independent of the sidechain level (−24 dB sidechain: same wet to 0.01 dB).
  - **Robustness.** A mono sidechain feeds both sides. NaN/Inf in the sidechain keep the output finite.
- **V10, telemetry:**
  - **Cadence.** 1 frame per 256 samples for random blocks, with a monotonic sequence.
  - **Ranges and fields.** All values stay in range. Slopes read exactly (1, 2, 3) and (1, φ, φ²). The fallback and latch flags are correct.
  - **Bands.** A 1 kHz sine lights band 16 (894–1086 Hz) at −13.5 dBFS.
  - **Triad resonance.** `triadResonance`: chord 0.70, noise 0.00.
  - **Consumer.** Peaks accumulate, the 250 ms live timeout works, bands fade, and `discardPending` clears the ring.
- **V11, contract:** HostIDs 1–9, unique IDs. Text parsing: "Ghost", "golden", "1:2:3", "cubic", "1.2 kHz", clamp, snap, and NaN → default. The skew centre is 200 Hz.
- **V12, real time:**
  - 0 allocations.
  - An unprepared engine passes audio through.
  - At 44.1–192 kHz under +40 dB, NaN/Inf bursts and random automation, the output stays finite; only the dry path passes the NaN, delayed.
  - Re-prepare 44.1 → 96 → 48 kHz gives latencies 195 / 330 / 195.

### 3.7 CPU (V13, M4, best of 3 × 5 s, stereo, 512-sample blocks)

| Case | Self | Ghost + stereo sidechain |
|---|---|---|
| 44.1 kHz | 0.57 % | 0.58 % |
| 48 kHz | **0.62 %** | 0.63 % |
| 96 kHz (1×) | 0.67 % | 0.67 % |

Cost is essentially 32 taps × (4 interpolated reads + 2 direct reads) per operator sample per channel. These are M4 numbers; base Apple Silicon is a separate check (§9).

### 3.8 YUP API check

`clang++ -std=c++20 -fsyntax-only -Wall -Wextra -Wshadow -Werror` with YUP as `-isystem`. All three `source/*.cpp` are clean in each configuration:
- embedded UI + `DEBUG`,
- fallback + `NDEBUG`,
- hot reload.

DIMENSIONAL SHATTER's processor passes with the same flags (control).

**Stubs.** As in T-011, I used the git-ignored xsimd declaration stub (`build/shx/xsimd_stub`) and a stub of the generated `<sousa_triadic_ui.h>` (`build/shx/gen/`). Neither is committed.

## 4. Parameter table (for `params.*` in triadic.yui; all numbers, display units)

| HostID | ID | Name | Range | Default | Unit / display | Skew centre | Smoothing |
|---|---|---|---|---|---|---|---|
| 1 | `mode` | Mode | 0 / 1 / 2 | **0** | "Self" / "Ghost" / "Imprint", stepped (typed names accepted) | — | 10 ms fade-out, switch, fade-in |
| 2 | `morph` | Morph | 0 – 100 | **0** | "%" (0 = 1:2:3, 100 = 1:φ:φ²; typed "harmonic", "1:2:3", "golden") | linear | 50 ms |
| 3 | `resonance` | Resonance | 0 – 100 | **30** | "%" (0 = trilinear Hilbert D, 100 = resonant S, equal power) | linear | 30 ms |
| 4 | `law` | Law | 1.00 – 3.00 | **1.00** | "1.00" (wet ∝ input level^Law; typed "linear" / "cubic") | linear | 50 ms |
| 5 | `low_cut_hz` | Low Cut | 20 – 2000 | **120** | "120 Hz" / "1.20 kHz", Hertz (operator inputs only) | **200 Hz** (skew 0.2891) | 30 ms |
| 6 | `width` | Width | 0 – 150 | **100** | "%" (wet M/S) | linear | 20 ms |
| 7 | `mix` | Mix | 0 – 100 | **35** | "%" (equal power; 0 % = bit-exact latency-aligned dry) | linear | 20 ms |
| 8 | `output_db` | Output | −24 – +12 | **0** | "dB", `Category::OutputGain` | linear | 20 ms |
| 9 | `bypass` | Bypass | 0 / 1 | **0** | Off / On, `withBypass(true)`, stepped; **bind with `params.bypass >= 0.5`** | — | 20 ms crossfade |

**Mode routing** (u · v · w):

| Mode | u | v | w |
|---|---|---|---|
| Self | main | main | main |
| Ghost | main | side | side |
| Imprint | main | main | side |

- **Ghost:** the main chord re-voiced only where the sidechain is active.
- **Imprint:** the sidechain imprinted with the main's harmonics.

**State and contract.**
- IDs are permanent, and HostID = index + 1.
- The state type is `TriadicPhantasmState`, version 1, restored by string ID.
- **An ADR is needed to lock this contract** (Neon).

## 5. Telemetry table (`telemetry.*`, `TriadicTelemetryModel`; all 45 names are in both fixtures)

The engine pushes one `TriadicTelemetryFrame` (508 bytes, trivially copyable) every 256 host samples, about 188 per second at 48 kHz. The GUI drains them at 60 Hz. Values are as heard (smoothed), unless noted.

| Name | Type | Range | Meaning |
|---|---|---|---|
| `sequence` | number | 1… | frame counter (drop detection) |
| `sampleRate`, `operatorRate` | number | Hz | host rate; operator rate = host × oversampling |
| `latencySamples`, `latencyMs` | number | 195 / 4.06 at 48 k | reported latency |
| `windowMs` | number | 3.28–3.57 | one-sided operator window |
| `oversampling` | number | 1 / 2 | |
| `mode` | number | 0 / 1 / 2 | requested routing |
| `effectiveMode` | number | 0 / 1 / 2 | routing heard; **0 while a cross mode falls back** |
| `alpha1`, `alpha2`, `alpha3` | number | 1; 1.618–2; 2.618–3 | smoothed slope triple, α1 = 1 |
| `morph`, `resonance` | number | 0–1 | smoothed |
| `law` | number | 1–3 | smoothed |
| `lowCutHz` | number | 20–2000 | smoothed |
| `mix` | number | 0–1 | target |
| `width` | number | 0–1.5 | smoothed |
| `inputPeak`, `outputPeak`, `sidechainPeak` | number | linear | max over the frames drained this tick |
| `inputRms`, `outputRms`, `wetRms`, `sidechainRms` | number | linear | newest frame; wet = pre-Mix, pre-Output |
| `envelopeDb` | number | −80 … ~+3 | main level detector, dBFS |
| `sidechainEnvDb` | number | −50 … | sidechain detector (−50 = at or below the gate) |
| `normGainDb` | number | dB | level-normalisation gain applied to the product |
| `triadRatio` | number | 0–1 | E[S²]/(E[S²]+E[D²]), smoothed about 100 ms: ≈ 0.5 for noise, → 1 for aligned (tonal) triads |
| `triadResonance` | number | 0–1 | `clamp(2·triadRatio − 1)`: **use this for a "triad lock" meter** (chord ≈ 0.7, noise 0) |
| `limiter` | number | 0–1 | share of operator samples in the safety ceiling (0 in normal use) |
| `bypassed` | number | 0 / 1 | |
| `sidechainConnected` | number | 0 / 1 | the aux bus delivered audio this frame |
| `sidechainActive` | number | 0 / 1 | latched: a sidechain signal has been seen since prepare |
| `sidechainFallback` | number | 0 / 1 | a cross mode is selected but running as Self (show "no sidechain") |
| `inputBands` | number[32] | 0–1 | latency-aligned dry, band RMS mapped over −96…0 dBFS |
| `wetBands` | number[32] | 0–1 | wet, same mapping |
| `phantomBands` | number[32] | 0–1 | wet / (wet + dry) energy per band: **the "phantom overtone" glow** |
| `inputPeakL/R`, `outputPeakL/R` | number | linear | per-channel peaks since the last tick (MeteringSnapshot) |
| `activeVoiceOrModeCount` | number | 0–2 | = effectiveMode |
| `live` | boolean | | false 250 ms after the last frame (bands then fade) |
| `bandHz` | number[32] | 44 … 18 149 | **constant**: geometric band centres (40 Hz – 20 kHz, 32 log bands) |

**Notes on the bands.**
- They come from a 1024-point Hann FFT of the dry and the wet, each refreshed every 4 frames (≈ 47 Hz).
- **Below ~150 Hz a band is narrower than one FFT bin** (47 Hz at 48 k), so bands 0–2 and 3–5 repeat values. Draw them, but don't expect resolution there.

## 6. Fixtures (`tests/dsp/tools/triadic_gen_models.cpp`)

| | `triadic.models.json` | `triadic_sidechain.models.json` |
|---|---|---|
| Params | the defaults (Self, Morph 0, Resonance 30, Law 1, Low Cut 120, Width 100, Mix 35, Output 0, `"bypass": 0`) | Ghost, **Morph 100 (golden)**, Mix 50, others default |
| Input | just 4:5:6 triad on A3 (220 / 275 / 330 Hz, 8 harmonics), −18 dBFS, breath noise 30 dB down | A minor-7 pad, −18 dBFS. Sidechain: 120 BPM drum loop (kick, snare, 8th hats) |
| Captured | 60 Hz tick nearest 0.60 s | tick nearest 1.02 s, just after the kick at 1.00 s |
| α | 1 : 2 : 3 | 1 : 1.618 : 2.618 |
| effectiveMode / sidechain flags | 0 / connected 0, active 0, fallback 0 | 1 / connected 1, active 1, fallback 0 |
| triadRatio / triadResonance | 0.874 / **0.748** | 0.617 / 0.233 |
| wetRms / inputRms | 0.095 / 0.108 | 0.022 / 0.146 (the ghost blooms on the hit) |
| envelopeDb / sidechainEnvDb | −16.3 / −50 | −16.0 / −10.8 |
| bands with phantomBands > 0.5 | 16 of 32 | 26 of 32 |

**What to look for.**
- **Self:** wet difference tones at 55 Hz (275 − 220) sit **below** the 120 Hz Low Cut, because Low Cut filters the operator's inputs only. Its upper bands show new partials above the triad's 8th harmonics.

**Regenerating.** Use the three commands in the generator's header comment.

## 7. Notes for Codex Windows (`triadic.yui`)

1. **Entry and imports.**
   - The entry document is `plugins/triadic_phantasm/ui/triadic.yui`, importing `"../../../libs/sousa_ui/yui/controls.yui"`.
   - Use the accent `palette.triadicPhantasm` (`#f2a1de`).
   - Until `triadic.yui` exists, configure prints a WARNING and builds the fallback editor.
   - Run the first build with `-DSOUSA_TRIADIC_UI_VERIFY=ON` to verify against `triadic.models.json`.
2. **Mode.**
   - `params.mode` is a stepped 0/1/2 number. A 3-way segmented switch (Self / Ghost / Imprint) fits it.
   - When `telemetry.sidechainFallback` is 1, mark Ghost / Imprint as "no sidechain → Self" (e.g. dim the sidechain lane).
3. **Slope visual.**
   - The three slopes are `alpha1..3`. Natural visual: three rays from a centre point with slopes 1 : α2 : α3 (the u, v, w read lines in the (time, lag) plane), mirrored for past and future.
   - Morph glides them from 1:2:3 to the golden set.
4. **Spectrum.**
   - Draw `inputBands` (dim) and `wetBands` (accent) on the `bandHz` log axis.
   - Use `phantomBands` for the "phantom overtone" highlight; it is the wet's share of each band.
5. **Meters.**
   - `triadResonance` is the "triad lock" meter.
   - `limiter` can drive a small clip LED (it should stay dark).
   - Show `latencyMs` as small print.
6. **Editor and link.**
   - The editor is 960 × 600 (`kDesignWidth` / `kDesignHeight`).
   - The Windows link fix is already applied: `sousa_triadic_ui` is linked into the vst3, au and standalone targets. There are no worker threads.

## 8. Sidechain semantics (for docs / QA)

**Bus.**
- The bus is "Sidechain": stereo, `Role::Auxiliary`, **not active by default** (the usual VST3 convention; hosts enable it when routed).
- Mono or disabled layouts are accepted.

**How "no sidechain audio" arrives.**
- AU: an unconnected element.
- VST3: an inactive bus, **or the host's silence flags**.
- In all of these, YUP passes null channel pointers.

**Latch.**
- A null or silent sidechain cannot be told apart from an unconnected one. So the engine latches the sidechain on its **first sample above −90 dBFS**, and keeps it until the next `prepareToPlay`.
- Before the latch, Ghost / Imprint run as Self (bit-identical).
- After the latch, silence on the sidechain gates the wet: correct for cross-synthesis.
- Caveat: a host that never sends sidechain audio leaves cross modes in Self, which telemetry shows.

## 9. Not run / open items

- **Not run on this Mac:** CMake configure, the plugin build and link, pluginval, any host (sidechain routing in Live, Logic, Reaper and Cubase especially), MSVC. The code is standard C++20, and `plugins/triadic_phantasm/CMakeLists.txt` mirrors DIMENSIONAL SHATTER's file.
- **Stubbed syntax check.** The YUP check used the xsimd and generated-header stubs (§3.8). The first Windows build should confirm it.
- **Aux bus registration.** The `isDefaultActive = false` aux bus is the first multi-bus layout in the suite. Please check in pluginval (strictness 5 with bus-layout tests) that:
  - AU validation accepts the 2-element input scope;
  - VST3 hosts offer the sidechain.
- **ADR needed** to lock the parameter contract in §4, and to record the findings-doc corrections:
  - the sawtooth kernel;
  - "chord-aware" not supported in energy;
  - D vs S.
- **Base Apple Silicon / integrated-GPU laptops:** CPU not measured there. The M4 margin is wide (0.62 %).

## 10. Files

| Path | Change |
|---|---|
| `libs/sousa_dsp/include/sousa_dsp/halfband.h` | new: Kaiser half-band design, 2× up / down (allocation-free) |
| `plugins/triadic_phantasm/dsp/triadic_operator.h` | new: odd-lag Hilbert kernel, slopes, tap tables, block evaluator, exact-symbol reference |
| `plugins/triadic_phantasm/dsp/triadic_engine.h` | new: oversampling, level law, D/S blend, sidechain routing + latch, latency-aligned dry, bypass, telemetry + FFT bands |
| `plugins/triadic_phantasm/dsp/triadic_params.h` | new: 9-parameter contract, text, skew |
| `plugins/triadic_phantasm/dsp/triadic_telemetry.h` | new: `TriadicTelemetryFrame` (508 B) |
| `plugins/triadic_phantasm/source/triadic_telemetry_consumer.h` | new: framework-free GUI consumer |
| `plugins/triadic_phantasm/source/TriadicPhantasmProcessor.{h,cpp}` | new: YUP processor with aux sidechain bus + `createPluginProcessor()` |
| `plugins/triadic_phantasm/source/TriadicPhantasmEditor.{h,cpp}` | new: YuiView editor, fallback, hot reload |
| `plugins/triadic_phantasm/source/TriadicTelemetryModel.{h,cpp}` | new: `telemetry` BindingProvider (45 names) |
| `plugins/triadic_phantasm/CMakeLists.txt` | new (`triadic_phantasm`, `Susa` / `TrPh`, VST3 + AUv2) |
| `plugins/triadic_phantasm/ui/triadic.models.json`, `triadic_sidechain.models.json` | new: generated fixtures |
| `CMakeLists.txt` | `SOUSA_PLUGIN_TRIADIC_PHANTASM` option + subdirectory |
| `tests/CMakeLists.txt` | `triadic_validation` (+ opt-in `triadic_validation_cpu`) |
| `tests/dsp/triadic_validation.cpp` | new: V1–V13 |
| `tests/dsp/tools/triadic_gen_models.cpp` | new: fixture generator |
