# T-004 · IGNITION Windows UI handoff

Branch `gui-win/T-004-ignition-ui` · Phase 4b

[Chord](../../plugins/ignition/ui/previews/ignition_chord.png) uses the unchanged six-active-voice DSP fixture. [Single](../../plugins/ignition/ui/previews/ignition_single.png) uses a synthetic 48 kHz, 93.75 Hz unit orbit with ρ = 0.5 for calibration. Both PNGs are 960 × 600.

## Verified with the prebuilt Windows yup_yui_tool.exe

- `verify` and `lint --strict` passed on tokens.yui, controls.yui and ignition.yui with zero errors or warnings.
- `inspect --size 960x600 --models` reported zero warnings with each fixture. D3D renders passed at scales 1 and 2 on an RTX 3080. Use explicit `--scale 1` for the committed preview dimensions.
- Temporary scenes exercised MIDI, bypass, both reductions together, simultaneous crossings and mask 8388609. Only slots 01 and 24 had filled centers. Pixel sampling showed two halo peaks at q = 0.49, one near radius 95 at 0.50, a weaker peak at 0.51 and no halo at 1.
- All 16 parameters and every supplied telemetry path are referenced. The spec counts 20 frame fields including reserved padding. The model supplies 19 usable fields plus five MeteringSnapshot values.

## Editor integration

Keep the relative import tree or remap the controls import when staging. Package shaders/phase_space.frag through SHADERS. Scale the logical 960 × 600 editor uniformly. Bind real values in fixture units, including 0–100 percentages. Display preferences are local to the header.

The message-thread consumer still owns draining, gap and stale handling, peak hold and decay, event accumulation, presentation rates and preference persistence. Publish matching frames and invalidate stale data with sampleRate = 0. Optional phase.trail holds up to 224 older x, y, age-ms triples, oldest first. Clear on discontinuity. phase.strikeAlpha and phase.releaseAlpha take 24 strengths each for the presented event masks. Without these inputs the view displays the current 32 samples and frozen events.

Headless review covers layout and rendering. Host gestures, keyboard focus transfer, accessibility, missing-shader recovery, mixed-DPI behavior, Metal and integrated-GPU performance remain unverified. No CMake builds or framework changes.
