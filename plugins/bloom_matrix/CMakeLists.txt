# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #5: BLOOM MATRIX (Phase 6, T-015). Same structure as plugins/triadic_phantasm/CMakeLists.txt.
#
#   source/   YUP AudioProcessor (stereo in/out, zero latency) + YuiView editor shell
#   dsp/      framework-free DSP: Ramanujan / shear tank, energy model, engine, parameter contract, telemetry frame
#             (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds bloom.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so bloom.yui can import the shared
# suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/bloom_matrix/ui/bloom.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/bloom_matrix/ui/bloom.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/bloom_matrix/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/bloom_matrix/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/bloom_matrix/ui/ (ASSETS; previews/ is excluded).

set (bloom_root "${sousaplug_SOURCE_DIR}")
set (bloom_ui_dir "${bloom_root}/plugins/bloom_matrix/ui")
set (bloom_suite_ui_dir "${bloom_root}/libs/sousa_ui/yui")
set (bloom_ui_main_rel "plugins/bloom_matrix/ui/bloom.yui")

option (SOUSA_BLOOM_EMBED_UI "Embed the BLOOM MATRIX .yui interface when its files are present" ON)
option (SOUSA_BLOOM_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_BLOOM_UI_HOT_RELOAD "Load the BLOOM MATRIX .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (bloom_ui_modules "")
set (bloom_ui_definitions "")
set (bloom_ui_required
    "${bloom_root}/${bloom_ui_main_rel}"
    "${bloom_suite_ui_dir}/tokens.yui"
    "${bloom_suite_ui_dir}/controls.yui")

set (bloom_ui_missing "")
foreach (required_file IN LISTS bloom_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND bloom_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_BLOOM_UI_HOT_RELOAD)
    message (STATUS "BLOOM MATRIX: UI hot reload from ${bloom_root}")
    list (APPEND bloom_ui_definitions "SOUSA_BLOOM_UI_SOURCE_DIR=\"${bloom_root}\"")
    list (APPEND bloom_ui_modules glslang spirv_cross)
elseif (SOUSA_BLOOM_EMBED_UI AND NOT bloom_ui_missing)
    file (GLOB_RECURSE bloom_ui_yui CONFIGURE_DEPENDS
        "${bloom_ui_dir}/*.yui"
        "${bloom_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE bloom_ui_shaders CONFIGURE_DEPENDS
        "${bloom_ui_dir}/*.frag")
    file (GLOB_RECURSE bloom_ui_assets CONFIGURE_DEPENDS
        "${bloom_ui_dir}/*.png"
        "${bloom_ui_dir}/*.jpg"
        "${bloom_ui_dir}/*.svg"
        "${bloom_ui_dir}/*.glb")
    list (FILTER bloom_ui_assets EXCLUDE REGEX "/previews/")

    set (bloom_ui_verify "")
    if (SOUSA_BLOOM_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/bloom.models.json).
        set (bloom_ui_verify VERIFY)
    endif()

    set (bloom_ui_args
        BASE_DIR "${bloom_root}"
        NAMESPACE sousa
        ${bloom_ui_verify}
        FILES ${bloom_ui_yui})
    if (bloom_ui_shaders)
        list (APPEND bloom_ui_args SHADERS ${bloom_ui_shaders})
    endif()
    if (bloom_ui_assets)
        list (APPEND bloom_ui_args ASSETS ${bloom_ui_assets})
    endif()

    # Generates <sousa_bloom_ui.h> declaring sousa::sousa_bloom_ui_find().
    yup_add_yui_resources (sousa_bloom_ui ${bloom_ui_args})

    list (LENGTH bloom_ui_yui bloom_ui_yui_count)
    list (LENGTH bloom_ui_shaders bloom_ui_shader_count)
    message (STATUS "BLOOM MATRIX: embedding ${bloom_ui_yui_count} .yui files, ${bloom_ui_shader_count} shaders")
    list (APPEND bloom_ui_modules sousa_bloom_ui)
    list (APPEND bloom_ui_definitions SOUSA_BLOOM_HAS_EMBEDDED_UI=1)
else()
    if (bloom_ui_missing)
        string (REPLACE ";" "\n    " bloom_ui_missing_text "${bloom_ui_missing}")
        message (WARNING "BLOOM MATRIX: UI files not found, building the fallback editor (add bloom.yui to embed the UI):\n    ${bloom_ui_missing_text}")
    endif()
    list (APPEND bloom_ui_definitions SOUSA_BLOOM_HAS_EMBEDDED_UI=0)
endif()

list (APPEND bloom_ui_definitions "SOUSA_BLOOM_UI_MAIN=\"${bloom_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME bloom_matrix
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.bloom_matrix"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.bloom_matrix"
    PLUGIN_NAME "BLOOM MATRIX"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "Zero-latency swell reverb: a non-normal shear cascade feeding a 32-line Ramanujan-graph tank that blooms forward in time and provably never runs away."
    PLUGIN_IS_SYNTH OFF
    PLUGIN_IS_MONO OFF
    PLUGIN_CREATE_VST3 ${SOUSA_BUILD_VST3}
    PLUGIN_CREATE_AU ${SOUSA_BUILD_AU}
    PLUGIN_CREATE_CLAP OFF
    PLUGIN_CREATE_AUv3 OFF
    PLUGIN_CREATE_LV2 OFF
    PLUGIN_CREATE_AAX OFF
    PLUGIN_CREATE_STANDALONE ${SOUSA_BUILD_STANDALONE}
    PLUGIN_AU_MANUFACTURER "Susa"
    PLUGIN_AU_SUBTYPE "BlMx"
    PLUGIN_VST3_CATEGORIES "Fx" "Reverb"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${bloom_ui_modules})

file (GLOB bloom_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${bloom_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (bloom_matrix_shared PRIVATE ${bloom_sources})
target_link_libraries (bloom_matrix_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_bloom_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_bloom_ui_find is unresolved at link time.
    target_link_libraries (bloom_matrix_shared PUBLIC sousa_bloom_ui)
    foreach (format_target IN ITEMS bloom_matrix_vst3_plugin bloom_matrix_au_plugin bloom_matrix_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_bloom_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (bloom_matrix_shared PRIVATE ${bloom_ui_definitions})
