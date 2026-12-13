# T-024 · 09 ECOSYSTEM & GLASS MEMORY

Windows GUI handoff on `gui-win/T-024-ecosystem-ui`. The 960 × 600 [editor](../../plugins/ecosystem_glass/ui/ecosystem.yui) imports shared controls and uses `palette.ecosystem`. All 15 parameters stay visible. The three crossover dials edit host values while spectrum markers show effective DSP frequencies.

- Reaction nodes show complex coefficients as four dots in band order. Arrow width follows flux, glow follows rate, and the dashed ε line marks the running minimum on the normalized stack.
- Held lights above 0.5 tonal presence. The clock dims the age arc. The four edge bars use gap positions and square-root magnitude for visibility.
- The lattice keeps row-major site order. Signs and colors indicate spin, facets indicate frost, and dots indicate voice level.
- Reduced motion removes the orbit trail and pulse. Reduced GPU removes glows, pulse and frost rays. These editor-local options leave the host telemetry timer unchanged.

## Windows headless checks

Ran the requested standalone YUI tool on D3D11 (RTX 3080) with each original model. Both passed verify and strict lint with zero diagnostics and inspect at 960 × 600 with zero layout warnings. Both rendered at 1× and 2× (1920 × 1200). Sampled mean absolute RGB channel differences after downsampling were below 1/255 for both.

| Preview | Hold age | Ring T60 | Voices | Indicator |
|---|---:|---:|---:|---|
| [Aged](../../plugins/ecosystem_glass/ui/previews/ecosystem_aged.png) | 73% | 3.50 s | 40 | Held |
| [Pluck](../../plugins/ecosystem_glass/ui/previews/ecosystem_pluck.png) | 3% | 0.44 s | 60 | Cooling |

Pluck OVR reflects both output peaks above unity. Additional temporary renders checked numeric bypass, absent telemetry and extreme readout widths. Only the two requested 1× previews are retained.

Integration remains with the host team. No plugin build, CTest, pluginval, interactive control tests or frame-time profiling ran in this UI task. Meter caps follow current peaks without a separate timed hold.
