# T-016 — 05 BLOOM MATRIX UI

Completed on `gui-win/T-016-bloom-ui`. The 960 × 600 entry imports the shared controls, binds all 10 parameters and references all 39 telemetry fields. No changes to fixtures, DSP, editor code or build files.

- **Envelope** plots predicted amplitude with relative dB ticks over 0–1200 ms. The blue bars show a separate rolling 1.07 s wet history, newest at right. The swell-path crest flags “limited by Decay” when more than 2 ms below target.
- **Tank** uses the +1 and +4 neighbour entries for all 64 undirected edges. Outer S0 and inner S1 surround the core. Inhale tracks swell share.
- **Detail** includes raw loop gain. The strip reports margin as 100 × (1 − loopGain) percent and the proven energy bound separately.
- **Display** independently removes scrolling history and radial motion, or removes plot glows and flattens the envelope fill. The existing C++ timer remains at 60 Hz. Preference-driven rate limits require editor integration.

## Windows headless checks

Ran the requested yup_yui_tool on RTX 3080. Both fixtures passed verify, strict lint and 960 × 600 inspect with zero errors, warnings or layout warnings. Both rendered at 1× and 2×. Checked dimensions, downscaled agreement and grayscale legibility. Only 1× previews are tracked.

| Preview | Wet crest | Depth | Inhale | Active lines |
| --- | ---: | ---: | ---: | ---: |
| [Crest](../../plugins/bloom_matrix/ui/previews/bloom_crest.png) | 250 ms | +12.1 dB | 73% | 48 |
| [Hall](../../plugins/bloom_matrix/ui/previews/bloom_tight.png) | 0 ms | +0.7 dB | 0% | 32 |

A temporary render also checked numeric bypass on, Detail, both display preferences together, the Decay limit and maximum Decay and Low Cut readouts. Host gestures, automation, GPU timing and plugin builds remain untested. For integration enable `SOUSA_BLOOM_UI_VERIFY=ON`.
