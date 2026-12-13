# T-020 · 07 VELVET TORUS & THORP BUTTERFLY

Implemented the 960 × 600 editor in `plugins/velvet_torus/ui/velvet.yui` on `gui-win/T-020-velvet-ui`. Uses shared controls, all 11 parameters and both fixtures’ telemetry fields. Numeric bypass dims the plots and leaves the meters active. Tone entry uses kHz.

- Fixed torus projection with discrete fading iterates. The butterfly uses measured pairs, squared sine and cosine weights, and L/R tap energy.
- The badge follows pitchLock. The stationary strobe follows absolute 440 Hz gain. Signed probes and history use x / (1 + |x|) to preserve polarity without clipping.
- Display offers signal details, reduced motion (hides trails and wet history, fixes strobe brightness), and reduced GPU (coarser mesh, no halos). The editor timer is unchanged.

## Windows headless checks

Both real-engine models passed `yup_yui_tool.exe verify`, `lint --strict` and `inspect --size 960x600` with zero diagnostics and layout warnings. Both rendered at 960 × 600 and 1920 × 1200 on RTX 3080. Only the 1× previews are tracked.

| Preview | Badge | Readings |
|---|---|---|
| [Ensemble](../../plugins/velvet_torus/ui/previews/velvet_ensemble.png) | PITCH-EXACT | Phase error 1.7e−14, spread 9.6 lines |
| [Cloud](../../plugins/velvet_torus/ui/previews/velvet_cloud.png) | CLOUD · MODULATED | Loop gain 0.899, RT60 2.93 s |

Additional headless renders covered wet-only lock, bypass, control endpoints, details and reduced settings. Reconfigure to pick up the new embedded entry. Host interaction, plugin validation and integrated-GPU timing remain untested.
