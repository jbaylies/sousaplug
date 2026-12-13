# T-011 Handoff — 03 DIMENSIONAL SHATTER: Passive 2D↔3D Anderson Waveguide Mesh, Engine, YUP Processor, Fixtures

- **Owner:** Claude Opus (DSP Lead)
- **Branch:** `dsp/T-011-dimensional-shatter`
- **Status:** `COMPLETE` on this Mac. Verified by a standalone harness (61/61 checks), the CPU benchmark, and YUP `-Werror` syntax checks in 3 configurations. Not verified here: a CMake configure, the link, pluginval or any host test (§8).

## 1. Summary

| Acceptance item | Result |
|---|---|
| Passivity with disorder **and** continuous 2D↔3D coupling | **Proven and tested.** Power-normalised junctions are exact Householder reflections, \|S^T S − I\| ≤ 4.4e-16. Stub admittance is ≥ 0 by construction and is also clamped, including for out-of-range or NaN input. With zero input, energy never grew in any of 9000 blocks of adversarial automation (§3) |
| The sketch's signed stub `Y0 = h·ω` | **Ruled out.** It would make 59 of 144 junctions *active* (worst \|Γ\| = 306) |
| 2D localized vs 3D delocalized | Single-node kick, spatial participation ratio: **0.164 vs 0.436 (×2.65)** at Disorder 50 %, **0.066 vs 0.214 (×3.24)** at 100 %. Geometry alone (Disorder 0 %) gives only ×1.16. Participation rises monotonically along the Dimension knob |
| Audible contrast | A hard-left burst stays left in 2D: wet L/R **+6.3 dB (2D) vs +2.5 dB (3D)**. In 3D the wet impulse response excites **35–43 % more modes**. Disorder makes the response ringing and crystalline: the share of FFT bins holding 50 % of the energy drops from 0.051 to 0.023 |
| Real-time rules | 0 allocations in `process()` under automation, no locks, 0 reported latency. Output is bit-identical for 1 / 3 / 64 / 512 / random block sizes. Settled bypass is bit-exact. Non-finite input never reaches the mesh |
| CPU (M4, stereo, 48 kHz) | **1.17 %** at the default Size (100 %), 0.63 % at 200 %, 2.27 % at 50 %. Cost scales with mesh ticks (48 kHz / Size) and barely with the host rate (1.26 % at 96 kHz) |
| YUP processor / editor / telemetry model | `DimensionalShatterProcessor` (9 parameters, HostID 1–9, `OutputGain` on 8, `withBypass(true)` on 9, versioned `DataTree` v1), `DimensionalShatterEditor` (YuiView with embedded / hot-reload / fallback loading), `ShatterTelemetryModel` |
| CMake / CTest | `plugins/dimensional_shatter/CMakeLists.txt` (`dimensional_shatter`, `com.sousaplug.dimensional_shatter`, `Susa`/`DmSh`, VST3 + AUv2, `sousa_shatter_ui` linked into every format target), root option `SOUSA_PLUGIN_DIMENSIONAL_SHATTER`, CTest `shatter_validation` (+ opt-in `shatter_validation_cpu`) |
| Fixtures | `ui/shatter.models.json` (2.00D, localized) and `ui/shatter_3d.models.json` (3.00D, delocalized), both from real engine + consumer runs, `"bypass": 0` (numeric) |

## 2. Design

### 2.1 Mesh (`dsp/shatter_mesh.h`)

**Nodes and lattices.** There are 144 nodes, `n = x + 6y + 36z`. The same node set forms two lattices:
- **3D box** 6×6×4, open faces, up to 6 neighbours per node.
- **2D sheet** 12×12, open edges, up to 4 neighbours. The sheet is folded twice like a map: box layer `z` holds sheet quadrant `q = z ^ (z>>1)`, in Gray order 0, 1, 3, 2. Sheet coordinates are `i = x + 6(q&1)`, `j = y + 6(q>>1)`.

**Edge classes.**
- 240 in-quadrant edges belong to both lattices and have admittance Y = 1.
- 24 sheet seams cut by the fold have Y = 1 − g.
- 108 interlayer edges have Y = g, with **g = (Dimension − 2)²** (§3.3).
- The 2D sheet therefore has 264 edges and the 3D box 348.
- Every edge is a bidirectional waveguide with a prime length from 17 to 103 mesh samples (fixed seed, splitmix64, identical on every platform).

**Junction.** It uses power-normalised waves `a_k = √Y_k · p_k⁺`:
```
P = 2 (Σ u_k a_k + u_s a_s) / (Σ Y_k + Y_s),   b = P·u − a,   u = √Y
S = (2/|u|²) u uᵀ − I
```
S is a Householder reflection, so it is orthogonal for **every** non-negative admittance vector, whether frozen or changing every block. Pressure-wave junctions only conserve energy for frozen admittances; time-varying impedances inject energy. That is why the normalised form is used here.

**Disorder.** Each node has an open-terminated stub with round trip `M_x` = 16–47 samples:
- `Y_s(x) = h · 12 · (1 + ω_x)/2`, with `ω_x ~ U(−1, 1)` and h = Disorder.
- The affine map keeps `Y_s` ≥ 0 for every h, and it is clamped again before the square root.
- The stub acts as the frequency-dependent site potential `j·Y_s·tan(ωM_x/2)`: a random scatterer at every frequency, the waveguide analogue of `v_x` in `H_v`.
- Disorder 0 % means no stubs at all: a clean lattice of prime-length waveguides.

**Losses.** Every outgoing wave, stubs included, passes a 2-tap FIR `y = (1−a)·b[t] + a·b[t−1]` followed by a decay gain `g_L = 10^(−3L/(RT60·fm)) < 1`.
- The FIR is passive with storage `a·s²`, by Jensen's inequality.
- When a coefficient grows, the stored state is rescaled by `√(a_old/a_new)`, so the storage never grows under automation.
- `a` is solved per line length so that **5 kHz decays in `Decay·(1 − 0.95·Damp)`**.

**Passivity statement.** With no input, the energy `E = Σ(samples in flight)² + Σ a·state²` never increases, for any trajectory of Dimension, Disorder, Decay, Damp or Size. It decays strictly because RT60 ≤ 12 s. No delay length ever changes at run time.

**Block processing.** Every line is at least 16 samples long, so a 16-tick block has no internal feedback. Each port reads 16 contiguous samples from its partner's line and writes 16 to its own (the lines carry a 16-sample mirror, so reads never wrap). All arithmetic vectorises over time. This took the mesh from 6.6 % CPU (per-tick gather/scatter) to 1.0 %.

**Injection and pickup.**
- **Injection:** three source points per channel on the sheet, L at (2,2), (4,6), (1,9) and R at (9,9), (7,5), (10,2), with alternating signs. Point sources are what make the dimension audible (§3.4).
- **Pickup:** all 144 nodes, with an equal-power pan across sheet columns and independent random signs for L and R. Mono-input wet L/R correlation is about −0.1, i.e. decorrelated.
- The pickup reads the pressure *before* injection, so the wet path contains no copy of the dry signal.

### 2.2 Engine (`dsp/shatter_engine.h`)

**Size changes the mesh clock, never a delay length.**
- The mesh runs at `fm = 48 kHz / Size`. The input is resampled linearly onto that clock and the output by Catmull-Rom interpolation 18 mesh ticks behind (a 0.4 ms wet pre-delay; reported latency stays 0).
- Each side has two convex one-pole anti-alias filters at 0.45·min(fs, fm).
- Moving Size glides the room like a tape-speed change, and the mesh's passivity proof is untouched.
- Mesh CPU does not depend on the host sample rate.

**Smoothing.** Smoothers run per host sample (Size, Width, Mix, Output) or per mesh block (Dimension 40 ms, Disorder 40 ms, Decay 60 ms, Damp 60 ms). The output therefore does not depend on host block size.

**Mix and gain.** Mix is equal-power (`cos`/`sin`). Output gain applies to the processed path only. Bypass is a 20 ms linear crossfade, and a settled bypass is bit-exact.

**Non-finite input** is replaced by 0 before it enters the mesh. The dry path still passes it through, as before.

## 3. Verification (Apple clang, M4; `-std=c++20 -O2 -Wall -Wextra -Wshadow -Werror`, 0 warnings)

`tests/dsp/shatter_validation.cpp`: **61/61 checks, 5.7 s** (S1–S10 functional, plus S11 CPU).

### 3.1 Passivity and robustness
- **S1, junction.** Max \|SᵀS − I\| = 4.4e-16 over 64 (g, h) settings × 144 nodes, also for disorder inputs of −1, 2, ±∞ and NaN (clamped). Topology checks pass: partner symmetry, opposite ports, one length per edge, all lengths prime and ≥ 17, every node keeps at least 2 always-present edges.
- **S2, zero-input energy** (computed in double from every in-flight sample and FIR state, block to block, 3000 blocks per scenario). Worst E(n+1)/E(n):

  | Scenario | Worst E(n+1)/E(n) |
  |---|---|
  | All five mesh parameters randomised **every block** (mesh rate 24–96 kHz) | 0.99974 |
  | Hard 0/1 switching of g, h and Damp, mesh rate 24↔96 kHz, RT60 12 s | 0.99982 |
  | Frozen, RT60 12 s, Disorder 100 % | 0.99963, decaying at −5.0 dB/s (12 s RT60 = −5 dB/s) |

- **S3, extreme input** at 44.1, 48, 96 and 192 kHz with random automation of every parameter on random 1–2048-sample blocks:
  - Inputs: DC, a +80 dB Nyquist square, +20 dB noise, 1000× impulses, NaN/Inf bursts, sine.
  - Output is always finite, except the NaN/Inf samples the dry path passes through. NaN never poisons the mesh.
  - Peak output was ≤ 1.9e4 for inputs up to 1e4.

### 3.2 Decay and damping (S4)
- **T20 RT60** is within **2.3 %** of the Decay setting at 0.5, 2.5 and 8 s, in both 2D and 3D, and at Size 50 / 100 / 200 %.
- **Damp** controls the 5 kHz decay. Measured with tone bursts at Decay 3 s:

  | Damp | 300 Hz RT60 | 5 kHz RT60 | 5 kHz target |
  |---|---|---|---|
  | 0 % | 2.8 s | 3.1 s | 3.0 s |
  | 40 % | 2.8 s | **1.85 s** | 1.86 s |
  | 100 % | 2.6 s | **0.18 s** | 0.15 s |

### 3.3 Localization: the Family 261 contrast (S5)
Each run kicks one node and averages the per-node energy over 10–500 ms, with 6 source nodes, RT60 8 s and no damping.
- **Participation ratio** `PR = (ΣE)² / (144·ΣE²)` runs from 1/144 (all energy in one node) to 1 (spread evenly).
- **Return probability** is the share of the energy that stays at the source node.

| Disorder | PR 2D | PR 3D | 3D/2D | Return probability 2D | Return probability 3D |
|---|---|---|---|---|---|
| 0 % | 0.726 | 0.845 | ×1.16 (geometry only) | 0.036 | 0.032 |
| 50 % | **0.164** | **0.436** | **×2.65** | 0.158 | 0.114 |
| 100 % | **0.066** | **0.214** | **×3.24** | 0.291 | 0.205 |

- **Dimension knob at Disorder 50 %:** 2.00D 0.164, 2.25D 0.201, 2.50D 0.310, 2.75D 0.405, 3.00D 0.436 (monotonic).
  - With g linear in Dimension, PR jumped most of the way by 2.5, so the knob uses **g = (D − 2)²**.
- **Ymax** (the stub admittance at Disorder 100 %, the 12 in the formula above) = 12 was chosen from a scan of 1.5–12.
  - The 3D/2D contrast grows steadily, from ×1.44 at 1.5 to ×3.2 at 12.
  - **At 50 % (Ys ≈ 6), 3D is still fairly delocalized (PR 0.44)** while 2D is strongly localized.

**Honest scope.**
1. 144 nodes is a mesoscopic sample. The theorem's *every positive disorder* in 2D (where the localization length grows like exp(1/h²)) cannot show up at weak disorder on a 12×12 sheet. What the plugin shows is the finite-size crossover, which is what is audible.
2. At strong disorder **3D localizes too** (PR 0.21 at 100 %). That is correct physics: the 3D Anderson transition happens at finite disorder, and the absolutely-continuous-spectrum result is for *weak* disorder. The default Disorder of 50 % sits in the regime where the contrast is cleanest.

### 3.4 What is audible, and what is not
These are wet impulse responses at Decay 3 s with the final injection design.

**Spatial.** A hard-left noise burst stays on its side:

| Disorder | Dimension | Wet L/R |
|---|---|---|
| 50 % | 2.00D | **+6.3 dB** |
| 50 % | 3.00D | **+2.5 dB** |
| 85 % | 2.00D | +6.1 dB |
| 85 % | 3.00D | +2.7 dB |
| 0 % (clean) | 2.00D | +2.2 dB |

**Spectral: modal sparsity.** This is the share of FFT bins holding 50 % of the impulse-response energy (lower means fewer, stronger modes: ringing and crystalline):

| Disorder | 2.00D | 3.00D |
|---|---|---|
| 0 % | 0.051 | 0.066 |
| 50 % | 0.033 | 0.047 |
| 85 % | 0.023 | 0.031 |

- **Disorder is the strong "crystal" control.** It roughly halves the excited mode set.
- **Dimension re-densifies it by 35–43 %** and spreads the image.

**Temporal.** Echo density (NED, normalised echo density) ≈ 1 everywhere: the mesh is always a dense reverb in time. Dimension does **not** change diffusion speed.

**Steady-state maps are not localization.**
- With sustained *pure tones*, the energy map is dominated by the near field around the sources and by whichever modes sit at the note frequency, in both dimensions. In my bell-figure run, 3D actually came out *more* concentrated.
- The 2D/3D map contrast lives in the **tail of broadband material** (hits, consonants, plucks).
- In a snare tail at Disorder 85 %, PR is 0.45 in 2D vs 0.57–0.61 in 3D. At Disorder 50 % it is 0.61 vs 0.77.
- `participation` / `localization` telemetry should therefore be presented as "how spread the room's energy is right now", not as a pitch-by-pitch localization meter.

**Injection was chosen by measurement.** I compared distributed injection (every node), 1 point per channel, 3 points (chosen) and 6 points:
- Three points per channel gave the best combination of stereo contrast and 3D densification, while keeping 2D crystalline.
- Distributed injection made the 2D and 3D spectra almost identical.

### 3.5 Engine contract (S6–S10)
- **Block size:** bit-identical output for block sizes 1 / 3 / 64 / 512 / random, stereo and mono, with 11 automation events including Size, Dimension and bypass toggles.
- **Bypass:** parameter and host bypass (with Output −6 dB) follow an exact linear 20 ms crossfade (error < 1e-5 against an un-bypassed reference render), then are bit-exact.
- **Mix and Output:** Mix 0 % is the dry signal bit-exactly. Output −12 dB is within 2.5e-7 dB.
- **Tail:** −87.6 dB down after `tailSamples()` (1.25 × Decay).
- **Telemetry (S8):**
  - Exactly 1 frame per 256 samples for random host blocks, with monotonic sequence numbers.
  - All fields stay in range; `nodeLevel` peaks at 1.
  - The consumer accumulates peaks, applies the 250 ms live timeout with a lattice fade-out, and honours `discardPending`.
- **Contract (S9):** HostIDs 1–9, unique IDs, text round trips ("350 ms", "3D", "2.4D", "On", out-of-range clamp), skew centres 1.5492 s (Decay) and 100 % (Size).
- **Real time (S10):** 0 allocations in 2000 automated `process()` calls. An unprepared engine passes audio through. Re-prepare works at 44.1, 96 and 48 kHz.

### 3.6 CPU (S11, M4, best of 3 × 5 s, stereo, 512-sample blocks, noise generation included)

| Case | CPU |
|---|---|
| 48 kHz, Size 100 %, 2D / 3D | **1.18 % / 1.17 %** |
| 48 kHz, Size 50 % (worst case: 96k mesh ticks/s) | 2.27 % |
| 48 kHz, Size 200 % | 0.63 % |
| 44.1 kHz / 96 kHz, Size 100 % | 1.18 % / 1.26 % |

These are M4 numbers. Base Apple Silicon and integrated-GPU laptops are a separate check (§8).

### 3.7 YUP API check
I ran `clang++ -fsyntax-only -Wall -Wextra -Wshadow -Werror` with YUP as `-isystem`, with the module defines plus `WITH_RIVE_TEXT` and `YUP_GLOBAL_MODULE_SETTINGS_INCLUDED=1`.
- **All three `source/*.cpp` files are clean** in each configuration:
  - embedded UI + `DEBUG`,
  - fallback + `NDEBUG`,
  - hot reload (editor).
- **Control:** PHANTOM TRANSIENT's processor and editor pass with the same flags.
- **⚠ Deviation from T-005 / T-009:** the read-only xsimd tree those tasks used is outside this session's allowed directories, and fetching xsimd needed approval nobody was awake to give.
  - I used a 40-line *declaration stub* of the six xsimd names `yup_SIMDRegister.h` uses, plus a stub of the generated `<sousa_shatter_ui.h>` that matches the signature in `cmake/yup_yui_resources.cmake`.
  - Both stubs live in the git-ignored `build/shx/` and are not committed.
  - This checks *our* sources against YUP's API. It says nothing about xsimd itself.

## 4. Parameter table (for `params.*` in shatter.yui; all numbers, display units)

| HostID | ID | Name | Range | Default | Unit / display | Skew centre | Smoothing |
|---|---|---|---|---|---|---|---|
| 1 | `dimension` | Dimension | 2.00 – 3.00 | **2.00** | "2.00D" (typed "2D" / "3D" accepted) | linear | 40 ms |
| 2 | `disorder` | Disorder | 0 – 100 | **50** | "%" | linear | 40 ms |
| 3 | `decay_s` | Decay | 0.2 – 12 | **2.5** | "2.50 s" / "12.0 s" (Seconds; typed "350 ms" accepted) | **1.5492 s** (skew 0.4204) | 60 ms |
| 4 | `size` | Size | 50 – 200 | **100** | "%" (mesh clock 96–24 kHz) | **100 %** (skew 0.6309) | 120 ms (glides) |
| 5 | `damp` | Damp | 0 – 100 | **40** | "%"; 5 kHz decays in Decay·(1 − 0.95·Damp) | linear | 60 ms |
| 6 | `width` | Width | 0 – 150 | **100** | "%" (wet M/S side gain) | linear | 20 ms |
| 7 | `mix` | Mix | 0 – 100 | **35** | "%" (equal-power) | linear | 20 ms |
| 8 | `output_db` | Output | −24 – +12 | **0** | "dB", `Category::OutputGain` | linear | 20 ms |
| 9 | `bypass` | Bypass | 0 / 1 | **0** | Off / On, `withBypass(true)`, stepped; **bind with `params.bypass >= 0.5`** | — | 20 ms crossfade |

- IDs are permanent, and HostID = index + 1. The state type is `DimensionalShatterState`, version 1, restored by string ID.
- **This contract still needs an ADR** (Neon), as ADR-006 and ADR-008 did for the earlier plugins.

## 5. Telemetry table (`telemetry.*`, `ShatterTelemetryModel`; all 35 names are in both fixtures)

The engine pushes one `ShatterTelemetryFrame` (668 bytes, trivially copyable) every 256 host samples, about 188 per second at 48 kHz. The GUI drains them at 60 Hz.

| Name | Type | Range | Meaning |
|---|---|---|---|
| `sequence` | number | 1… | frame counter (drop detection) |
| `sampleRate`, `meshRate` | number | Hz | host rate; mesh clock = 48000 / size |
| `dimension` | number | 2.00–3.00 | **smoothed, as heard**. Drive the morph from this value, not from `params.dimension` |
| `disorder` | number | 0–1 | smoothed |
| `decaySeconds`, `size`, `damp`, `mix` | number | s, 0.5–2, 0–1, 0–1 | smoothed (mix = target) |
| `inputPeak`, `outputPeak` | number | linear | max over the frames drained this tick |
| `inputRms`, `outputRms`, `wetRms` | number | linear | over the newest frame (wet = pre-mix, pre-gain) |
| `participation` | number | 1/144 … 1 | spatial participation ratio of node energy (1 = evenly spread) |
| `localization` | number | 0 … 1 | `1 − (participation·144 − 1)/143` (1 = all energy in one node) |
| `activeNodes` | number | 1 … 144 | `participation × 144` (effective number of ringing nodes) |
| `meshEnergyDb` | number | −120 … ~0 | 10·log10 of the mean node pressure², smoothed over about 80 ms; −120 when silent |
| `centroidI`, `centroidJ` | number | 0 … 11 | energy centroid on the sheet |
| `centroidZ` | number | 0 … 3 | energy centroid across box layers |
| `stereoBalance` | number | −1 … +1 | wet energy balance (−1 = all L) |
| `bypassed` | number | 0 / 1 | |
| `nodeLevel` | number[144] | 0 … 1 | per-node RMS (smoothed over about 80 ms) ÷ the loudest node. Fades to 0 when not live |
| `inputPeakL/R`, `outputPeakL/R` | number | linear | per-channel peaks since the last tick (MeteringSnapshot) |
| `activeVoiceOrModeCount` | number | 0 … 144 | `round(activeNodes)` |
| `live` | boolean | | false 250 ms after the last frame |
| `nodeX`, `nodeY` | number[144] | 0 … 5 | **constant**: 3D box position of node n |
| `nodeZ` | number[144] | 0 … 3 | **constant**: box layer |
| `nodeI`, `nodeJ` | number[144] | 0 … 11 | **constant**: 2D sheet position of node n |

**Node layout.** `n = x + 6y + 36z`. Layer z holds sheet quadrant `q = z ^ (z>>1)`:

| Layer z | Quadrant q | Sheet region |
|---|---|---|
| 0 | 0 | i < 6, j < 6 |
| 1 | 1 | i ≥ 6, j < 6 |
| 2 | 3 | i ≥ 6, j ≥ 6 |
| 3 | 2 | i < 6, j ≥ 6 |

The constant arrays already carry these coordinates, so the .yui needs no index arithmetic.

## 6. Fixtures (`tests/dsp/tools/shatter_gen_models.cpp`)

Both fixtures come from the same snare-like hit (190 Hz body + decorrelated noise + 2 ms crack). Each captures the 60 Hz presentation at **0.40 s**, i.e. the late tail. Parameters: Disorder 85, Decay 4 s, Size 100, Damp 35, Width 100, Mix 40, Output 0, `"bypass": 0`.

| | `shatter.models.json` (2.00D) | `shatter_3d.models.json` (3.00D) |
|---|---|---|
| participation / localization | 0.448 / 0.556 | 0.567 / 0.436 |
| activeNodes | 64.5 | 81.6 |
| nodes with `nodeLevel` > 0.3 | 70 | 99 |
| meshEnergyDb | −9.3 | −9.7 |
| wetRms / outputPeak | 0.305 / 0.644 | 0.154 / 0.226 |
| stereoBalance | +0.89 | −0.88 |

- The two runs hold the same total mesh energy.
- **2D concentrates it into islands under fewer pickups.** Its wet tail is louder and sits hard to one side; that is a few trapped high-Q "impurity" modes ringing.
- 3D spreads it over the volume.

Regenerate both files with the three commands in the generator's header comment.

## 7. Notes for Codex Windows (`shatter.yui`)

1. **Entry and imports.**
   - The entry document is `plugins/dimensional_shatter/ui/shatter.yui`, importing `"../../../libs/sousa_ui/yui/controls.yui"`.
   - Use the accent `palette.dimensionalShatter` (`#a8a1ff`).
   - Until `shatter.yui` exists, configure prints a WARNING and builds the fallback editor.
   - Run the first build with `-DSOUSA_SHATTER_UI_VERIFY=ON` to verify against `shatter.models.json`.
2. **Lattice morph.**
   - Use `t = clamp(telemetry.dimension − 2, 0, 1)`.
   - Sheet position: `(nodeI, nodeJ)` on a 12×12 grid.
   - Box position: `(nodeX, nodeY)` with `nodeZ` as stacked, offset layers (isometric or perspective).
   - Interpolate per node. Easing by `t²` matches the audio, because the coupling itself is g = (D − 2)².
   - Draw edges from the same index pairs:
     - neighbours in the sheet when `t` < 1,
     - interlayer `nodeZ` neighbours fading in with `t`,
     - the 24 fold seams fading out.
3. **Brightness and readouts.**
   - Drive node brightness and size from `nodeLevel` (already normalised to the loudest node).
   - `localization` makes a good "SHATTER" readout, with `activeNodes` as a count.
   - The centroid can place a glow.
   - Expect `nodeLevel` to look concentrated around the six source points on sustained tones in **both** dimensions (§3.4). The clear 2D-islands vs 3D-cloud contrast shows in tails.
4. **Editor size.** The design size is 960×600 (`kDesignWidth` / `kDesignHeight` in `DimensionalShatterEditor.h`), the same as the other two plugins.
5. **Windows link fix.** It is already applied: `sousa_shatter_ui` is linked into the vst3, au and standalone targets. There are no worker threads, so there is no Threads dependency.

## 8. Not run / open items

- **Not run on this Mac:**
  - CMake configure.
  - The plugin build and link.
  - pluginval.
  - Any host test.
  - MSVC.
  The new code is standard C++20; `plugins/dimensional_shatter/CMakeLists.txt` mirrors PHANTOM TRANSIENT's validated file.
- **YUP syntax check used xsimd and generated-header stubs** (§3.7). Please let the first Windows build confirm it.
- **CPU scales with 1/Size:** about 2.3 % at Size 50 %. If the suite budget must hold at every setting, raise Size's minimum to 60 % (≈1.9 %); it is a one-line contract change before the ADR.
- **The 48 kHz mesh clock caps the wet bandwidth** at 24 kHz / Size (12 kHz at Size 200 %). For a reverb tail this is natural air absorption. Disclose it in the docs.
- **The default Dimension is 2.00D**, to show the plugin's signature crystal sound first. Change it to 2.50 in `shatter_params.h` if the morning audition prefers a hall-like first impression.
- **ADR needed** to lock the parameter contract in §4.

## 9. Files

| Path | Change |
|---|---|
| `plugins/dimensional_shatter/dsp/shatter_mesh.h` | new: topology, passive normalised-wave mesh, block processing, test hooks |
| `plugins/dimensional_shatter/dsp/shatter_engine.h` | new: resampled mesh clock, mix / width / gain / bypass, telemetry |
| `plugins/dimensional_shatter/dsp/shatter_params.h` | new: 9-parameter contract, text, skew, `couplingForDimension` |
| `plugins/dimensional_shatter/dsp/shatter_telemetry.h` | new: `ShatterTelemetryFrame` (668 B) |
| `plugins/dimensional_shatter/source/shatter_telemetry_consumer.h` | new: framework-free GUI consumer |
| `plugins/dimensional_shatter/source/DimensionalShatterProcessor.{h,cpp}` | new: YUP processor + `createPluginProcessor()` |
| `plugins/dimensional_shatter/source/DimensionalShatterEditor.{h,cpp}` | new: YuiView editor, fallback, hot reload |
| `plugins/dimensional_shatter/source/ShatterTelemetryModel.{h,cpp}` | new: `telemetry` BindingProvider (35 names) |
| `plugins/dimensional_shatter/CMakeLists.txt` | new |
| `plugins/dimensional_shatter/ui/shatter.models.json`, `shatter_3d.models.json` | new: generated fixtures |
| `CMakeLists.txt` | `SOUSA_PLUGIN_DIMENSIONAL_SHATTER` option + subdirectory |
| `tests/CMakeLists.txt` | `shatter_validation` (+ opt-in `shatter_validation_cpu`) |
| `tests/dsp/shatter_validation.cpp` | new: S1–S11 |
| `tests/dsp/tools/shatter_gen_models.cpp` | new: fixture generator |
