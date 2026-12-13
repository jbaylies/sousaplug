# DSP Engineering Guidelines (Claude Opus Domain)

1. **Real-Time Safety:** Zero heap allocations, zero locks, zero file/network I/O, zero logging in `processBlock()`. Preallocate all buffers in `prepareToPlay()`.
2. **Sample Rates & Buffers:** Support `44.1 / 48 / 88.2 / 96 kHz` and arbitrary block sizes up to `maxBlockSize` (including short/odd blocks).
3. **Numerical Stability:** Guard against NaN/Inf, denormals (YUP wrappers enable FTZ/DAZ; use `yup::ScopedNoDenormals` in standalone/test runners), and extreme parameter modulation.
4. **Parameter Smoothing:** Smooth zipper-prone parameters via `yup::AudioParameterHandle` or per-sample one-pole/linear ramps; support sample-accurate automation where meaningful.
5. **Independent Proof:** Validate every mathematical claim from `REALTIME_DSP_FINDINGS.md` numerically in C++ unit tests before building plugin wrappers. Flag any edge cases, aliasing, or stability limits honestly.
6. **Telemetry:** Push compact, trivially copyable telemetry structs to `sousa::LockFreeTelemetryRing` at a decimated rate suitable for 60 fps visualization.
