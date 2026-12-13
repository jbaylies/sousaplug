# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #8: VORTEX SHEET (T-021). Same structure as plugins/velvet_torus/CMakeLists.txt.
#
#   source/   YUP AudioProcessor (stereo in/out, 1.5 ms latency) + YuiView editor shell
#   dsp/      framework-free DSP: fixed-point 10 x 10 XY rotor sheet (Langevin, exact plaquette winding), allpass
#             dispersion sheet, Lipschitz-horizon directional Hilbert readout, engine, parameter contract, telemetry
#             frame (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds vortex.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so vortex.yui can import the shared
# suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/vortex_sheet/ui/vortex.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/vortex_sheet/ui/vortex.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/vortex_sheet/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/vortex_sheet/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/vortex_sheet/ui/ (ASSETS; previews/ is excluded).

set (vortex_root "${sousaplug_SOURCE_DIR}")
set (vortex_ui_dir "${vortex_root}/plugins/vortex_sheet/ui")
set (vortex_suite_ui_dir "${vortex_root}/libs/sousa_ui/yui")
set (vortex_ui_main_rel "plugins/vortex_sheet/ui/vortex.yui")

option (SOUSA_VORTEX_EMBED_UI "Embed the VORTEX SHEET .yui interface when its files are present" ON)
option (SOUSA_VORTEX_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_VORTEX_UI_HOT_RELOAD "Load the VORTEX SHEET .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (vortex_ui_modules "")
set (vortex_ui_definitions "")
set (vortex_ui_required
    "${vortex_root}/${vortex_ui_main_rel}"
    "${vortex_suite_ui_dir}/tokens.yui"
    "${vortex_suite_ui_dir}/controls.yui")

set (vortex_ui_missing "")
foreach (required_file IN LISTS vortex_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND vortex_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_VORTEX_UI_HOT_RELOAD)
    message (STATUS "VORTEX SHEET: UI hot reload from ${vortex_root}")
    list (APPEND vortex_ui_definitions "SOUSA_VORTEX_UI_SOURCE_DIR=\"${vortex_root}\"")
    list (APPEND vortex_ui_modules glslang spirv_cross)
elseif (SOUSA_VORTEX_EMBED_UI AND NOT vortex_ui_missing)
    file (GLOB_RECURSE vortex_ui_yui CONFIGURE_DEPENDS
        "${vortex_ui_dir}/*.yui"
        "${vortex_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE vortex_ui_shaders CONFIGURE_DEPENDS
        "${vortex_ui_dir}/*.frag")
    file (GLOB_RECURSE vortex_ui_assets CONFIGURE_DEPENDS
        "${vortex_ui_dir}/*.png"
        "${vortex_ui_dir}/*.jpg"
        "${vortex_ui_dir}/*.svg"
        "${vortex_ui_dir}/*.glb")
    list (FILTER vortex_ui_assets EXCLUDE REGEX "/previews/")

    set (vortex_ui_verify "")
    if (SOUSA_VORTEX_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/vortex.models.json).
        set (vortex_ui_verify VERIFY)
    endif()

    set (vortex_ui_args
        BASE_DIR "${vortex_root}"
        NAMESPACE sousa
        ${vortex_ui_verify}
        FILES ${vortex_ui_yui})
    if (vortex_ui_shaders)
        list (APPEND vortex_ui_args SHADERS ${vortex_ui_shaders})
    endif()
    if (vortex_ui_assets)
        list (APPEND vortex_ui_args ASSETS ${vortex_ui_assets})
    endif()

    # Generates <sousa_vortex_ui.h> declaring sousa::sousa_vortex_ui_find().
    yup_add_yui_resources (sousa_vortex_ui ${vortex_ui_args})

    list (LENGTH vortex_ui_yui vortex_ui_yui_count)
    list (LENGTH vortex_ui_shaders vortex_ui_shader_count)
    message (STATUS "VORTEX SHEET: embedding ${vortex_ui_yui_count} .yui files, ${vortex_ui_shader_count} shaders")
    list (APPEND vortex_ui_modules sousa_vortex_ui)
    list (APPEND vortex_ui_definitions SOUSA_VORTEX_HAS_EMBEDDED_UI=1)
else()
    if (vortex_ui_missing)
        string (REPLACE ";" "\n    " vortex_ui_missing_text "${vortex_ui_missing}")
        message (WARNING "VORTEX SHEET: UI files not found, building the fallback editor (add vortex.yui to embed the UI):\n    ${vortex_ui_missing_text}")
    endif()
    list (APPEND vortex_ui_definitions SOUSA_VORTEX_HAS_EMBEDDED_UI=0)
endif()

list (APPEND vortex_ui_definitions "SOUSA_VORTEX_UI_MAIN=\"${vortex_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME vortex_sheet
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.vortex_sheet"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.vortex_sheet"
    PLUGIN_NAME "VORTEX SHEET"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "BKT topological phaser: a live 10 x 10 XY rotor sheet steers short directional Hilbert readouts of an allpass dispersion sheet. Cold: a liquid barberpole phaser. Hot: free vortices rip across the stereo field. Lipschitz-clamped horizons, 1.5 ms latency."
    PLUGIN_IS_SYNTH OFF
    PLUGIN_IS_MONO OFF
    PLUGIN_CREATE_VST3 ${SOUSA_BUILD_VST3}
    PLUGIN_CREATE_AU ${SOUSA_BUILD_AU}
    PLUGIN_CREATE_CLAP OFF
    PLUGIN_CREATE_AUv3 OFF
    PLUGIN_CREATE_LV2 OFF
    PLUGIN_CREATE_AAX OFF
    PLUGIN_CREATE_STANDALONE ${SOUSA_BUILD_STANDALONE}
    PLUGIN_AU_MANUFACTURER "Susa" # the manufacturer code (YUP has no separate PLUGIN_MANUFACTURER_CODE keyword)
    PLUGIN_AU_SUBTYPE "VxSh"
    PLUGIN_VST3_CATEGORIES "Fx" "Modulation"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${vortex_ui_modules})

file (GLOB vortex_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${vortex_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (vortex_sheet_shared PRIVATE ${vortex_sources})
target_link_libraries (vortex_sheet_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_vortex_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_vortex_ui_find is unresolved at link time.
    target_link_libraries (vortex_sheet_shared PUBLIC sousa_vortex_ui)
    foreach (format_target IN ITEMS vortex_sheet_vst3_plugin vortex_sheet_au_plugin vortex_sheet_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_vortex_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (vortex_sheet_shared PRIVATE ${vortex_ui_definitions})
