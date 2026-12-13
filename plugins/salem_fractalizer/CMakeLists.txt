# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #6: SALEM FRACTALIZER (T-017). Same structure as plugins/bloom_matrix/CMakeLists.txt.
#
#   source/   YUP AudioProcessor (stereo in/out, 38 / 31 / 0 samples latency) + YuiView editor shell
#   dsp/      framework-free DSP: landmarks + detent magnet, 1-bit beta-encoder / Galois choir / fold engine,
#             parameter contract, telemetry frame (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds salem.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so salem.yui can import the shared
# suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/salem_fractalizer/ui/salem.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/salem_fractalizer/ui/salem.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/salem_fractalizer/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/salem_fractalizer/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/salem_fractalizer/ui/ (ASSETS; previews/ is excluded).

set (salem_root "${sousaplug_SOURCE_DIR}")
set (salem_ui_dir "${salem_root}/plugins/salem_fractalizer/ui")
set (salem_suite_ui_dir "${salem_root}/libs/sousa_ui/yui")
set (salem_ui_main_rel "plugins/salem_fractalizer/ui/salem.yui")

option (SOUSA_SALEM_EMBED_UI "Embed the SALEM FRACTALIZER .yui interface when its files are present" ON)
option (SOUSA_SALEM_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_SALEM_UI_HOT_RELOAD "Load the SALEM FRACTALIZER .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (salem_ui_modules "")
set (salem_ui_definitions "")
set (salem_ui_required
    "${salem_root}/${salem_ui_main_rel}"
    "${salem_suite_ui_dir}/tokens.yui"
    "${salem_suite_ui_dir}/controls.yui")

set (salem_ui_missing "")
foreach (required_file IN LISTS salem_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND salem_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_SALEM_UI_HOT_RELOAD)
    message (STATUS "SALEM FRACTALIZER: UI hot reload from ${salem_root}")
    list (APPEND salem_ui_definitions "SOUSA_SALEM_UI_SOURCE_DIR=\"${salem_root}\"")
    list (APPEND salem_ui_modules glslang spirv_cross)
elseif (SOUSA_SALEM_EMBED_UI AND NOT salem_ui_missing)
    file (GLOB_RECURSE salem_ui_yui CONFIGURE_DEPENDS
        "${salem_ui_dir}/*.yui"
        "${salem_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE salem_ui_shaders CONFIGURE_DEPENDS
        "${salem_ui_dir}/*.frag")
    file (GLOB_RECURSE salem_ui_assets CONFIGURE_DEPENDS
        "${salem_ui_dir}/*.png"
        "${salem_ui_dir}/*.jpg"
        "${salem_ui_dir}/*.svg"
        "${salem_ui_dir}/*.glb")
    list (FILTER salem_ui_assets EXCLUDE REGEX "/previews/")

    set (salem_ui_verify "")
    if (SOUSA_SALEM_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/salem.models.json).
        set (salem_ui_verify VERIFY)
    endif()

    set (salem_ui_args
        BASE_DIR "${salem_root}"
        NAMESPACE sousa
        ${salem_ui_verify}
        FILES ${salem_ui_yui})
    if (salem_ui_shaders)
        list (APPEND salem_ui_args SHADERS ${salem_ui_shaders})
    endif()
    if (salem_ui_assets)
        list (APPEND salem_ui_args ASSETS ${salem_ui_assets})
    endif()

    # Generates <sousa_salem_ui.h> declaring sousa::sousa_salem_ui_find().
    yup_add_yui_resources (sousa_salem_ui ${salem_ui_args})

    list (LENGTH salem_ui_yui salem_ui_yui_count)
    list (LENGTH salem_ui_shaders salem_ui_shader_count)
    message (STATUS "SALEM FRACTALIZER: embedding ${salem_ui_yui_count} .yui files, ${salem_ui_shader_count} shaders")
    list (APPEND salem_ui_modules sousa_salem_ui)
    list (APPEND salem_ui_definitions SOUSA_SALEM_HAS_EMBEDDED_UI=1)
else()
    if (salem_ui_missing)
        string (REPLACE ";" "\n    " salem_ui_missing_text "${salem_ui_missing}")
        message (WARNING "SALEM FRACTALIZER: UI files not found, building the fallback editor (add salem.yui to embed the UI):\n    ${salem_ui_missing_text}")
    endif()
    list (APPEND salem_ui_definitions SOUSA_SALEM_HAS_EMBEDDED_UI=0)
endif()

list (APPEND salem_ui_definitions "SOUSA_SALEM_UI_MAIN=\"${salem_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME salem_fractalizer
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.salem_fractalizer"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.salem_fractalizer"
    PLUGIN_NAME "SALEM FRACTALIZER"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "1-bit crystalline wavefolder and bitcrusher: a beta-encoder whose output is a Bernoulli-convolution sum, a Galois choir tuned by beta and its unit-circle conjugate, and magnetic algebraic detents."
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
    PLUGIN_AU_SUBTYPE "SlFr"
    PLUGIN_VST3_CATEGORIES "Fx" "Distortion"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${salem_ui_modules})

file (GLOB salem_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${salem_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (salem_fractalizer_shared PRIVATE ${salem_sources})
target_link_libraries (salem_fractalizer_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_salem_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_salem_ui_find is unresolved at link time.
    target_link_libraries (salem_fractalizer_shared PUBLIC sousa_salem_ui)
    foreach (format_target IN ITEMS salem_fractalizer_vst3_plugin salem_fractalizer_au_plugin salem_fractalizer_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_salem_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (salem_fractalizer_shared PRIVATE ${salem_ui_definitions})
