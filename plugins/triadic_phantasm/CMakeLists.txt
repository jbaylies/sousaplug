# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #4: TRIADIC PHANTASM (Phase 6, T-013). Same structure as plugins/dimensional_shatter/CMakeLists.txt.
#
#   source/   YUP AudioProcessor (main stereo + optional auxiliary stereo sidechain) + YuiView editor shell
#   dsp/      framework-free DSP: trilinear Hilbert operator, engine, parameter contract, telemetry frame
#             (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds triadic.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so triadic.yui can import the
# shared suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/triadic_phantasm/ui/triadic.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/triadic_phantasm/ui/triadic.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/triadic_phantasm/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/triadic_phantasm/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/triadic_phantasm/ui/ (ASSETS; previews/ is excluded).

set (triadic_root "${sousaplug_SOURCE_DIR}")
set (triadic_ui_dir "${triadic_root}/plugins/triadic_phantasm/ui")
set (triadic_suite_ui_dir "${triadic_root}/libs/sousa_ui/yui")
set (triadic_ui_main_rel "plugins/triadic_phantasm/ui/triadic.yui")

option (SOUSA_TRIADIC_EMBED_UI "Embed the TRIADIC PHANTASM .yui interface when its files are present" ON)
option (SOUSA_TRIADIC_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_TRIADIC_UI_HOT_RELOAD "Load the TRIADIC PHANTASM .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (triadic_ui_modules "")
set (triadic_ui_definitions "")
set (triadic_ui_required
    "${triadic_root}/${triadic_ui_main_rel}"
    "${triadic_suite_ui_dir}/tokens.yui"
    "${triadic_suite_ui_dir}/controls.yui")

set (triadic_ui_missing "")
foreach (required_file IN LISTS triadic_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND triadic_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_TRIADIC_UI_HOT_RELOAD)
    message (STATUS "TRIADIC PHANTASM: UI hot reload from ${triadic_root}")
    list (APPEND triadic_ui_definitions "SOUSA_TRIADIC_UI_SOURCE_DIR=\"${triadic_root}\"")
    list (APPEND triadic_ui_modules glslang spirv_cross)
elseif (SOUSA_TRIADIC_EMBED_UI AND NOT triadic_ui_missing)
    file (GLOB_RECURSE triadic_ui_yui CONFIGURE_DEPENDS
        "${triadic_ui_dir}/*.yui"
        "${triadic_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE triadic_ui_shaders CONFIGURE_DEPENDS
        "${triadic_ui_dir}/*.frag")
    file (GLOB_RECURSE triadic_ui_assets CONFIGURE_DEPENDS
        "${triadic_ui_dir}/*.png"
        "${triadic_ui_dir}/*.jpg"
        "${triadic_ui_dir}/*.svg"
        "${triadic_ui_dir}/*.glb")
    list (FILTER triadic_ui_assets EXCLUDE REGEX "/previews/")

    set (triadic_ui_verify "")
    if (SOUSA_TRIADIC_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/triadic.models.json).
        set (triadic_ui_verify VERIFY)
    endif()

    set (triadic_ui_args
        BASE_DIR "${triadic_root}"
        NAMESPACE sousa
        ${triadic_ui_verify}
        FILES ${triadic_ui_yui})
    if (triadic_ui_shaders)
        list (APPEND triadic_ui_args SHADERS ${triadic_ui_shaders})
    endif()
    if (triadic_ui_assets)
        list (APPEND triadic_ui_args ASSETS ${triadic_ui_assets})
    endif()

    # Generates <sousa_triadic_ui.h> declaring sousa::sousa_triadic_ui_find().
    yup_add_yui_resources (sousa_triadic_ui ${triadic_ui_args})

    list (LENGTH triadic_ui_yui triadic_ui_yui_count)
    list (LENGTH triadic_ui_shaders triadic_ui_shader_count)
    message (STATUS "TRIADIC PHANTASM: embedding ${triadic_ui_yui_count} .yui files, ${triadic_ui_shader_count} shaders")
    list (APPEND triadic_ui_modules sousa_triadic_ui)
    list (APPEND triadic_ui_definitions SOUSA_TRIADIC_HAS_EMBEDDED_UI=1)
else()
    if (triadic_ui_missing)
        string (REPLACE ";" "\n    " triadic_ui_missing_text "${triadic_ui_missing}")
        message (WARNING "TRIADIC PHANTASM: UI files not found, building the fallback editor (add triadic.yui to embed the UI):\n    ${triadic_ui_missing_text}")
    endif()
    list (APPEND triadic_ui_definitions SOUSA_TRIADIC_HAS_EMBEDDED_UI=0)
endif()

list (APPEND triadic_ui_definitions "SOUSA_TRIADIC_UI_MAIN=\"${triadic_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME triadic_phantasm
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.triadic_phantasm"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.triadic_phantasm"
    PLUGIN_NAME "TRIADIC PHANTASM"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "Trilinear Hilbert exciter and sidechain cross-synthesizer: quadrature phantom overtones from triads of the signal."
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
    PLUGIN_AU_SUBTYPE "TrPh"
    PLUGIN_VST3_CATEGORIES "Fx"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${triadic_ui_modules})

file (GLOB triadic_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${triadic_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (triadic_phantasm_shared PRIVATE ${triadic_sources})
target_link_libraries (triadic_phantasm_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_triadic_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_triadic_ui_find is unresolved at link time.
    target_link_libraries (triadic_phantasm_shared PUBLIC sousa_triadic_ui)
    foreach (format_target IN ITEMS triadic_phantasm_vst3_plugin triadic_phantasm_au_plugin triadic_phantasm_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_triadic_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (triadic_phantasm_shared PRIVATE ${triadic_ui_definitions})
