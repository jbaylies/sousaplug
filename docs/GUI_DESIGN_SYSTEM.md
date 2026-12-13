# Sousaplug GUI Design System (Baseline — Codex macOS Architecture / Codex Windows Implementation)

## Creative Direction
- **Aesthetic:** Precision scientific instrumentation meets generative mathematical visualization and high-end industrial design.
- **Hierarchy:** Clear parameter typography, tactile custom controls, purposeful GPU-accelerated mathematical visualizations that reflect real DSP telemetry.
- **Performance Target:** Smooth 60 fps on integrated GPUs and base Apple Silicon (M-series), with reduced-motion / reduced-GPU fallback modes. Maintain YUP raster-tier compatibility on Windows D3D11.

## Technical Conventions
- Author declarative layouts, tokens, palettes, and bindings in `.yui` (`libs/sousa_ui/yui/` and `plugins/<name>/ui/`).
- Compile custom GLSL 450 shaders via `yup_add_yui_resources` (`SHADERS` / `MATERIAL_SHADERS`) into `.ysl` bundles with `VERIFY` enabled so release plugins require no runtime shader transpiler.
- Verify every `.yui` change with `yup_yui_tool verify`, `lint --strict`, `inspect`, and `render`.

*(Codex macOS will expand this document in Phase 4 with full typography, color tokens, control specifications, and IGNITION's visual design.)*
