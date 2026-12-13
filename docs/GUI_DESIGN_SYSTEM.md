# Sousaplug visual design system

One question should be answerable at a glance in every editor. **What did my last adjustment do to the signal?** Put the measured response in a dark central window, its input controls to the left, its output levels to the right and the controls that shape the response directly below. Keep the window and global controls stationary across modes. See [IGNITION](IGNITION_UI_SPEC.md) for the first implementation.

## Instrument face

Use matte panels with one fine upper edge, recessed plots and flush readouts. Reserve the brightest small mark for the latest measurement. Use a broken line for a threshold, a continuous line for a reference and a moving point or stroke for data. Show units, a scale and a short legend in the window. Distinguish an idle signal (zero) from absent data (dash). Never animate synthetic activity in a live display.

[Shared tokens](../libs/sousa_ui/yui/tokens.yui) are the master values. Colors are opaque sRGB. Use the following roles through `palette` in YUI.

| Roles | Application |
|---|---|
| background, surface, surfaceRaised | Chassis, grouped panel, movable face or entry field |
| outline, grid | Decorative seams and plot subdivisions only |
| plot, boundary | Recess and meaningful edges, including unselected controls and axes |
| text, textMuted | Values and names, then units and secondary labels |
| accent, onAccent | Suite actions in cyan, dark ink on any bright fill |
| focus | Continuous keyboard ring, independent of selection |
| threshold, release, warning | Amber dashed limit, blue downward event, coral overload with explicit text |

Give each product one additional role for its nameplate index, parameter arcs, selected mode and live data. Keep the suite roles unchanged. Pair the index with the full product name in the header. These visual motifs guide future designs subject to available telemetry.

| Index and instrument | Palette key | Signature view |
|---|---|---|
| 01 IGNITION | ignition | Orbit crossing a threshold |
| 02 PHANTOM TRANSIENT | phantomTransient | Aligned input and dispersed impulse |
| 03 DIMENSIONAL SHATTER | dimensionalShatter | Waveguide energy slices |
| 04 TRIADIC PHANTASM | triadicPhantasm | Harmonic triplets |
| 05 BLOOM MATRIX | bloomMatrix | Energy by delay line |
| 06 SALEM FRACTALIZER | salemFractalizer | Folded lattice path |
| 07 VELVET TORUS & THORP BUTTERFLY | velvetTorus | Paired modulation loops |
| 08 VORTEX SHEET | vortexSheet | Phase contours |
| 09 ECOSYSTEM & GLASS MEMORY | ecosystem | Age bands of held energy |

Target contrast of at least 4.5 to 1 for text and 3 to 1 for essential strokes against their immediate background. Use `onAccent` on selected fills. Keep labels off traces. Repeat color distinctions with shape, words or line pattern. Test in grayscale.

## Dimensions and typography

All measurements are logical units at design size. Use the YUP theme sans with a system monospace fallback for figures where tabular digits are unavailable. Ship no new font. Reserve width for the longest signed value and unit. Right-align digits, keep decimal points stable and avoid changing precision on every frame.

| Token | Size / line height | Use |
|---|---|---|
| typeCaption | 12 / 16 | Medium uppercase section tags, scale ticks and units |
| typeLabel | 14 / 20 | Regular sentence case labels and menus |
| typeValue | 16 / 24 | Medium tabular values |
| typeTitle | 20 / 24 | Semibold uppercase product name |
| typeDisplay | 28 / 36 | One prominent tuning or result value |

Use `spaceXs/Sm/Step/Md/Lg/Xl` (4/8/12/16/24/32) for related text, within-control gaps, row gaps, panel padding and gutters, section breaks and large separations respectively. Use `radiusSm/Md/Lg` (4/8/12) for fields, switch groups and panels. Keep plots square at the axes. Stroke weights `lineFine/Focus/Arc` are 1/2/3. Snap straight edges in device coordinates, keeping at least one physical pixel. Leave curves antialiased.

## Control grammar

- **Header** (`headerHeight` 56). Align the suite mark, index and name left. Place mode centrally, display preferences and a persistent host bypass at right. Show “Active” or “Bypassed” with an explicit switch position. Under bypass retain editable controls, mute plot emphasis and keep valid host meters live.
- **Rotary.** Use a YUI Slider with a custom drawing. Diameters `knobSm/Md/Lg` are 48/72/112 including the scale. Inset the arc centerline 4, face 10. Sweep clockwise from 7:30 through noon to 4:30 (270°). Mark ends and the actual default. Fill from minimum or from zero for signed gain. A white radial notch ends at the arc. Use the slider's normalized position including skew. Drag up to increase, 160 units for full travel, Shift for tenfold precision. No wrap.
- **Readout.** Label above, live value below. Double-click the value or press Enter to edit in parameter units, Enter commits, Escape cancels. Reject invalid text and show the allowed range. Double-click the knob face or use Home to restore the parameter default. Arrow keys step by interval or 1% of travel for continuous controls. Accept wheel changes only with focus.
- **Segments and choices.** Equal cells for short mutually exclusive labels. Fill the selected cell and add an inset underline. One Tab stop per group, arrows select, Space activates. Use a menu for longer lists. Inactive fields retain values and explain their dependency. Skip them in tab order.
- **Meters.** Paired L/R bars 6 wide with 4 separation. Map linear peak to 20 log10 with silence at the floor, scale −60 to +6 dBFS, ticks at −60, −24, −12, −6, 0 and +6. Immediate attack, 24 dB/s fall, 600 ms peak hold. At or above 0 show a warning cap and “OVR” for the hold period. Read stereo peaks from MeteringSnapshot.
- **Feedback.** Minimum interactive area 32 × 32. Hover brightens the edge over 80 ms, press darkens the face immediately, keyboard focus gets a 2-unit ring inset from the cell edge. Provide accessible names, units, current values and states. Keep focus visible through automation. Follow reading order and return focus to mode if a focused page disappears. Never require dragging or interpreting a graph to edit a value.

## YUI handoff

Target YUP `7f4d751`. Use shared declarations without a root. Stage a common resource tree for disk and embedded loading so the entry and its imports resolve identically. The examples assume a generated `ui/` folder with the shared file copied unchanged into `ui/shared/`. Use one root per assembled document.

```yui
import "shared/tokens.yui";

style {
    :root { palette: SousaplugDark; backgroundColor: palette.background; }
}

Row {
    padding: spaceMd;
    gap: spaceSm;
    Label { text: "Output"; }
    Slider { sliderType: rotaryVerticalDrag; minimum: -48; maximum: 12; value <=> params.output_db; }
}
```

Declare sizes as `tokens { property spaceMd: number = 16; }` once. Read bare token names in layout. A named palette requires a `colors` seed even with all eight built-in roles overridden. Use `palette.ignition` for a custom color. Keep behavior on widgets, reusable groups in `component` blocks and custom paint in `drawing` blocks. Register models before document load. Use a read-only binding for measured values.

Resource recipe for the staged tree, with staging completed before resource discovery:

```cmake
yup_add_yui_resources (IgnitionUi
    BASE_DIR "${CMAKE_CURRENT_LIST_DIR}/ui"
    VERIFY
    VERIFY_MODELS ui/main.models.json
    FILES
        ui/main.yui
        ui/shared/tokens.yui
    SHADERS
        ui/fx/orbit.frag)
```

List every additional imported file in FILES. Link the generated resources into the editor and load the embedded entry with YuiLoader. Keep the source name in YUI. SHADERS compiles the GLSL 450 fragment to `fx/orbit.frag.ysl` offline. MATERIAL_SHADERS is for 3D materials only. Release builds need no runtime transpiler. See pinned YUP's `docs/ui/yui/{language,documents,styles,drawing,shaders,hot-reload,tooling}.md`.

## Resize, performance and review

Scale uniformly from the product reference rectangle, preserving aspect and centering in surplus host space. Request a minimum that preserves 12-unit captions and 32-unit targets, support up to 2× design size. Apply host logical scaling once, then let YUP handle backing pixels. Recompute paths and caches on size, theme or monitor changes. Check hit testing and type baselines across mixed-DPI moves.

Target 60 fps (16.67 ms per presented frame) on base Apple Silicon Metal and integrated Windows D3D11 raster. Budget one bounded image shader for the plot, vector overlays and cached static furniture. Avoid full-window effects, GPU readback, compute, depth and full-tier 3D. Coalesce updates on the message thread, invalidate only changed areas and suspend painting while hidden. No GUI work on the audio thread.

Expose two independent editor preferences outside host automation. Reduced motion honors OS preference where available, removes transitions, flashes and lingering trails, and samples the plot at 10 Hz. Reduced GPU disables custom shaders and glows, limits visualization to 30 Hz and uses solid vector marks. Combined mode uses both limits at the lower rate. Keep input responsive, drain telemetry independently and retain peak and event information. Fall back to vectors on shader failure.

For each change run verify and strict lint on declarations and assembled entry, then inspect and render the entry with representative models through authorized tooling. Review minimum/default/maximum sizes at 100/125/150/200% Windows scaling and 1×/2× Mac backing. Compare pointer and keyboard edits, host automation, bypass, both preferences and shader failure. Profile 60 seconds of busy audio at default and Retina sizes on both target classes. Record frame-time percentiles, missed presents, idle redraws and device details. Aim for p95 within one refresh and no sustained misses. Confirm AUv2 and VST3 resize/reopen behavior in hosts.
