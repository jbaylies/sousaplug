# T-010 · PHANTOM TRANSIENT Windows UI

Implemented `plugins/phantom_transient/ui/phantom.yui` with all six host controls, shared suite components, aligned dry and pre-gain mid envelopes, generation-matched dispersion and stereo meters. Shared files and engine fixtures are unchanged.

## Windows headless checks

The prebuilt `yup_yui_tool.exe` ran on an RTX 3080. Both fixtures passed `verify`, `lint --strict` and `inspect --size 960x600` with zero errors, warnings or layout warnings. Both rendered at 960 × 600 and 1920 × 1200. The 1× PNGs are committed.

| Fixture | Preview | Measured result |
|---|---|---|
| Fall / Linked | [Default](../../plugins/phantom_transient/ui/previews/phantom_default.png) | 242 taps, within ±0.01 dB |
| Littlewood Grain / M/S Wide | [Grain](../../plugins/phantom_transient/ui/previews/phantom_grain.png) | 1024 taps, 21.0 ms requested, 21.3 ms actual, 13.41 dB peak-to-peak |

Temporary synthetic renders covered numeric bypass, partial history, missing sample rate, pending response, overload, silence on the RMS readout, Rise, Scatter and a 42% fade. These checked display states only.

## Integration notes

- T-009 supplies 256 right-aligned eight-sample buckets. The time axis uses 2048 samples (42.7 ms at 48 kHz). A 100 ms history needs a longer adapter buffer. Grain delay alone is clamped visually to 0 through 1000 × taps / sample rate.
- Vector rendering needs no optional shader. Reduced GPU skips envelope fills and reduced motion dims them. The editor still publishes at 60 Hz. Separate presentation throttling, meter decay and held peaks require editor support. YUI handlers cannot redirect keyboard focus to Shape when Focus disables.
- No CMake or host runs. For integration, enable `SOUSA_PHANTOM_UI_VERIFY` on the first build and check embedded loading, gestures, automation, keyboard navigation, resizing and performance on target hardware.
