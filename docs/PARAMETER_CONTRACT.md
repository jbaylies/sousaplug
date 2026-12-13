# Parameter & Telemetry Contract

## Parameter Stability Rules (YUP)
1. Every parameter MUST have an explicit, permanent `withHostID(uint32_t)` and string `withID(...)`.
2. Never renumber, reuse, or delete a released HostID or string ID. Append new parameters at the end.
3. Every plugin includes a host bypass parameter (`withBypass(true)`).
4. State serialization uses versioned YUP `DataTree` (`version` property, restore by string ID with safe defaults).

## Lock-Free Telemetry
- Use `sousa::LockFreeTelemetryRing<T, Capacity>` from `libs/sousa_params/include/sousa_params/telemetry.h` for streaming waveforms, phase-space coordinates `(x, y)`, or lattice snapshots from audio thread to GUI thread.
- Use `sousa::MeteringSnapshot` for peak levels and active mode counts.
- Every plugin defines a `*.models.json` fixture matching its parameter & telemetry properties so Codex macOS / Codex Windows can verify and render `.yui` files headlessly without live audio.
