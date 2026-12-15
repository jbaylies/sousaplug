# Sousaplug

An experimental suite of **nine real-time C++20 audio effects plugins** built with the [YUP](https://github.com/kunitoki/yup) framework, testing whether nine recent theoretical mathematics results (dynamical systems, harmonic analysis, mathematical physics, and random matrices) translate into genuinely inspiring real-time DAW plugins.

Gemini 4 Neon Medium orchestrated development, with Claude Opus 5.5 Medium for the DSP and GPT-6.3 Astra Medium for the GUI.

All nine plugins compile cleanly, pass **12/12 CTest DSP validation suites** and **`pluginval` strictness-level 5**, and ship with custom hardware-accelerated `.yui` interfaces.

> **Experiment Verdict:** Auditioning all nine plugins live in Ableton Live 12 yielded **a couple of genuinely nice reverbs**, **one nice guitar-amp-style feedback simulator**, and a healthy dose of *"huh, neato"* rather than producer-melting "OMG" breakthroughs. That's a successful experiment: it produced useful musical starting points (especially the reverbs and feedback sim) while honestly documenting where abstract theorems shine in real-time audio—and where asymptotic or infinite-volume math quietly loses its magic at 48 kHz.

---

## Try the Windows VST3 Release

Prebuilt **Windows x64 VST3** bundles for all nine plugins are available on the [Releases page](https://github.com/jbaylies/sousaplug/releases/latest) (`sousaplug-v0.1.0-win-x64-vst3.zip`).

**Install (Windows):**
1. Download and unzip `sousaplug-v0.1.0-win-x64-vst3.zip`.
2. Copy the `.vst3` folders you want to try into `C:\Program Files\Common Files\VST3\`.
3. Rescan plugins in your DAW.

*(macOS arm64 VST3/AUv2 and Linux x64 VST3 build targets are configured in CMake; prebuilt binaries in `v0.1.0` are Windows x64 VST3.)*

---

## Honest Listening Reviews & DSP Findings

| # | Plugin | Listening Review (Ableton Live 12) | Math & DSP Reality Check | Latency |
|---|---|---|---|:---:|
| **03** | **DIMENSIONAL SHATTER** | *"Super nice reverb"* | **Held up.** Strictly passive 144-node 2D→3D disordered waveguide mesh (`4.4e-16` passivity error) genuinely transitions from spatially localized 2D crystalline islands to a diffuse 3D cloud (`×2.65–3.24` delocalization contrast). | `0.0 ms` |
| **07** | **VELVET TORUS & THORP BUTTERFLY** | *"Decent reverb and looks cool"* | **Redesigned to work.** Fixed single taps still warbled (`0.83–18 c`); switching to symmetric tap pairs (`D ± δ`) made the wet path provably pure-AM pitch-exact (`0.00004 c` p99 at 440 Hz). The `T³` map needed `λ > 0` (`K = 2`) for a flat spectrum. | `0.0 ms` |
| **05** | **BLOOM MATRIX** | *"Decent reverb"* | **Redesigned to work.** Crouzeix's `w(A) < 1` bound doesn't guarantee stability under unequal delays or switching, and the literal normalized matrix wouldn't bloom (`≤ +0.4 dB`). Replaced with a provably stable 3-stage shear cascade into a `C32(1,4)` Ramanujan core that genuinely swells forward in time (`80–400 ms`, `+4` to `+18 dB`). | `0.0 ms` |
| **01** | **IGNITION** | *"Amp feedback sim, ok but not special"* | **Held up.** ZDF quintic Liénard resonator stays dead silent below threshold `r₁` and latches cleanly into a singing `r₂` limit cycle (plus 24-voice MIDI chord mode). Musically useful as a controllable feedback/sustain engine. | `0.0 ms` |
| **02** | **PHANTOM TRANSIENT** | *"Sounds like basic allpass filtering"* | **Partially held up.** Stationary-phase FIR dispersion is genuinely ultraflat (`±0.01 dB`) and collapses peaks with zero harmonic distortion, but to the ear it still reads as clean allpass phase smearing. True `±1` Littlewood binary kernels had `10–17 dB` spectral ripple (kept as a lo-fi "Littlewood Grain" mode). | `0.0 ms` |
| **06** | **SALEM FRACTALIZER** | *"Meh resonant comb"* | **Asymptotic theorem didn't survive audio.** The Bernoulli-convolution singularity at quartic Salem numbers (`1.7220838`, `1.8832035` — the only two in `(1, 2)`) only appears at fold depths `ξ ≥ 395` (clearest near `5×10⁹`), invisible at audio fold depths. Replaced with an algebraic-detent 5-voice Galois choir + 4× OS wavefolder (`-108 dBc` aliasing). | `0.79 ms` |
| **04** | **TRIADIC PHANTASM** | *"Meh lofi dist"* | **Held up mathematically, subtle musically.** Odd-lag discrete Hilbert + 2× OS (`-101.5 dB` aliasing) delivers `+17.2 dB` tonal-vs-noise rejection, but in a mix it mostly reads as lo-fi/intermod distortion rather than a magical chord exciter. | `4.06 ms` |
| **08** | **VORTEX SHEET** | *"Twitchy auto-pan"* | **Finite-size physics vs. ears.** Integer-exact `10×10` XY rotor lattice matches Metropolis physics to `0.0015` and produces real charge-sorted vortex drift and directional Hilbert notches, but musically the unbound vortex crossings read mostly as twitchy stereo modulation. | `1.50 ms` |
| **09** | **ECOSYSTEM & GLASS MEMORY** | *"Looks cool, doesn't do much of anything"* | **Math bounded the drama away.** Deficiency-0 mass-action networks cannot self-oscillate (forced breathing only), and keeping the permanence floor musically safe (`2:1` rate box) kept band swings modest (`1–3 dB`). The 64-spin SK glass achieved a `6.9×` hold-time aging ratio (`0.23 s` pluck → `1.6–3.4 s` chord), though subtle in practice. | `0.0 ms` |

---

## Visual Gallery

| 03 DIMENSIONAL SHATTER (3D Delocalized) | 07 VELVET TORUS & THORP BUTTERFLY |
| :---: | :---: |
| ![Dimensional Shatter](plugins/dimensional_shatter/ui/previews/shatter_3d.png) | ![Velvet Torus](plugins/velvet_torus/ui/previews/velvet_ensemble.png) |

| 05 BLOOM MATRIX (Forward Swell Crest) | 01 IGNITION (24-Voice MIDI Chord Latch) |
| :---: | :---: |
| ![Bloom Matrix](plugins/bloom_matrix/ui/previews/bloom_crest.png) | ![Ignition](plugins/ignition/ui/previews/ignition_chord.png) |

| 06 SALEM FRACTALIZER (Salem I) | 08 VORTEX SHEET (Hot BKT Phase) |
| :---: | :---: |
| ![Salem Fractalizer](plugins/salem_fractalizer/ui/previews/salem_detent.png) | ![Vortex Sheet](plugins/vortex_sheet/ui/previews/vortex_hot.png) |

| 09 ECOSYSTEM & GLASS MEMORY (Aged) | 04 TRIADIC PHANTASM · 02 PHANTOM TRANSIENT |
| :---: | :---: |
| ![Ecosystem Glass](plugins/ecosystem_glass/ui/previews/ecosystem_aged.png) | ![Triadic Phantasm](plugins/triadic_phantasm/ui/previews/triadic_self.png) |

---

## Key Takeaways from the Experiment

1. **Reverb & physical-modeling topologies won.** Spatial waveguide meshes (`DIMENSIONAL SHATTER`), symmetric unitary delay butterflies (`VELVET TORUS`), and non-normal shear FDNs (`BLOOM MATRIX`) translated directly into musical spaces because their underlying math governs energy flow, dispersion, and modal density.
2. **Asymptotic theorems rarely survive finite-time, finite-bandwidth audio.** Infinite-volume singularities (BKT on `10×10` sites, GOE-edge aging at `N = 64`), `N → ∞` spectral limits (smooth `T³` zero-Lyapunov Lebesgue maps), and astronomical frequency regimes (quartic Salem Bernoulli convolutions at `ξ ~ 10⁹`) require honest engineering redesigns—or simply don't sound dramatic at 48 kHz.
3. **Full validation reports & ADRs:** Every mathematical verification, counterexample, and architectural decision is documented in [docs/DECISIONS.md](docs/DECISIONS.md) (`ADR-001`–`ADR-016`) and [coordination/handoffs/](coordination/handoffs/).

---

## Building from Source

Sousaplug uses CMake presets and [`just`](https://github.com/casey/just) with [YUP](https://github.com/kunitoki/yup) pinned as a Git submodule at `external/yup`.

```bash
git clone --recursive https://github.com/jbaylies/sousaplug.git
cd sousaplug

# Configure, build, and run all 12 CTest DSP validation suites (example: Windows x64 Release)
cmake --preset win-x64-release
cmake --build --preset win-x64-release
ctest --preset win-x64-release --output-on-failure
```

See [CMakePresets.json](CMakePresets.json) and [justfile](justfile) for macOS (`macos-arm64-*`), Windows (`win-x64-*`), and Linux (`linux-x64-*`) presets.

---

## License

Licensed under the **GNU General Public License v3.0 (GPL-3.0-or-later)**. See [LICENSE](LICENSE).
[YUP](https://github.com/kunitoki/yup) is used under the ISC license (GPLv3-compatible).
