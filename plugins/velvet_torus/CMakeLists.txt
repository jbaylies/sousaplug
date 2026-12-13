# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #7: VELVET TORUS & THORP BUTTERFLY (T-019). Same structure as plugins/salem_fractalizer/CMakeLists.txt.
#
#   source/   YUP AudioProcessor (stereo in/out, 0 samples latency) + YuiView editor shell
#   dsp/      framework-free DSP: T^3 twist-and-jitter map (fixed point), continuous Thorp butterfly (80 Givens
#             rotations), engine, parameter contract, telemetry frame (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds velvet.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so velvet.yui can import the shared
# suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/velvet_torus/ui/velvet.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/velvet_torus/ui/velvet.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/velvet_torus/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/velvet_torus/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/velvet_torus/ui/ (ASSETS; previews/ is excluded).

set (velvet_root "${sousaplug_SOURCE_DIR}")
set (velvet_ui_dir "${velvet_root}/plugins/velvet_torus/ui")
set (velvet_suite_ui_dir "${velvet_root}/libs/sousa_ui/yui")
set (velvet_ui_main_rel "plugins/velvet_torus/ui/velvet.yui")

option (SOUSA_VELVET_EMBED_UI "Embed the VELVET TORUS .yui interface when its files are present" ON)
option (SOUSA_VELVET_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_VELVET_UI_HOT_RELOAD "Load the VELVET TORUS .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (velvet_ui_modules "")
set (velvet_ui_definitions "")
set (velvet_ui_required
    "${velvet_root}/${velvet_ui_main_rel}"
    "${velvet_suite_ui_dir}/tokens.yui"
    "${velvet_suite_ui_dir}/controls.yui")

set (velvet_ui_missing "")
foreach (required_file IN LISTS velvet_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND velvet_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_VELVET_UI_HOT_RELOAD)
    message (STATUS "VELVET TORUS: UI hot reload from ${velvet_root}")
    list (APPEND velvet_ui_definitions "SOUSA_VELVET_UI_SOURCE_DIR=\"${velvet_root}\"")
    list (APPEND velvet_ui_modules glslang spirv_cross)
elseif (SOUSA_VELVET_EMBED_UI AND NOT velvet_ui_missing)
    file (GLOB_RECURSE velvet_ui_yui CONFIGURE_DEPENDS
        "${velvet_ui_dir}/*.yui"
        "${velvet_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE velvet_ui_shaders CONFIGURE_DEPENDS
        "${velvet_ui_dir}/*.frag")
    file (GLOB_RECURSE velvet_ui_assets CONFIGURE_DEPENDS
        "${velvet_ui_dir}/*.png"
        "${velvet_ui_dir}/*.jpg"
        "${velvet_ui_dir}/*.svg"
        "${velvet_ui_dir}/*.glb")
    list (FILTER velvet_ui_assets EXCLUDE REGEX "/previews/")

    set (velvet_ui_verify "")
    if (SOUSA_VELVET_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/velvet.models.json).
        set (velvet_ui_verify VERIFY)
    endif()

    set (velvet_ui_args
        BASE_DIR "${velvet_root}"
        NAMESPACE sousa
        ${velvet_ui_verify}
        FILES ${velvet_ui_yui})
    if (velvet_ui_shaders)
        list (APPEND velvet_ui_args SHADERS ${velvet_ui_shaders})
    endif()
    if (velvet_ui_assets)
        list (APPEND velvet_ui_args ASSETS ${velvet_ui_assets})
    endif()

    # Generates <sousa_velvet_ui.h> declaring sousa::sousa_velvet_ui_find().
    yup_add_yui_resources (sousa_velvet_ui ${velvet_ui_args})

    list (LENGTH velvet_ui_yui velvet_ui_yui_count)
    list (LENGTH velvet_ui_shaders velvet_ui_shader_count)
    message (STATUS "VELVET TORUS: embedding ${velvet_ui_yui_count} .yui files, ${velvet_ui_shader_count} shaders")
    list (APPEND velvet_ui_modules sousa_velvet_ui)
    list (APPEND velvet_ui_definitions SOUSA_VELVET_HAS_EMBEDDED_UI=1)
else()
    if (velvet_ui_missing)
        string (REPLACE ";" "\n    " velvet_ui_missing_text "${velvet_ui_missing}")
        message (WARNING "VELVET TORUS: UI files not found, building the fallback editor (add velvet.yui to embed the UI):\n    ${velvet_ui_missing_text}")
    endif()
    list (APPEND velvet_ui_definitions SOUSA_VELVET_HAS_EMBEDDED_UI=0)
endif()

list (APPEND velvet_ui_definitions "SOUSA_VELVET_UI_MAIN=\"${velvet_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME velvet_torus
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.velvet_torus"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.velvet_torus"
    PLUGIN_NAME "VELVET TORUS"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "Pitch-free chaotic chorus and pitchless reverb shuffler: 32 fixed symmetric tap pairs mixed by a continuous 5-stage Thorp hypercube butterfly, steered by a T^3 twist-and-jitter map. Pure amplitude motion, no Doppler, 0 latency."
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
    PLUGIN_AU_SUBTYPE "VlTr"
    PLUGIN_VST3_CATEGORIES "Fx" "Modulation"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${velvet_ui_modules})

file (GLOB velvet_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${velvet_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (velvet_torus_shared PRIVATE ${velvet_sources})
target_link_libraries (velvet_torus_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_velvet_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_velvet_ui_find is unresolved at link time.
    target_link_libraries (velvet_torus_shared PUBLIC sousa_velvet_ui)
    foreach (format_target IN ITEMS velvet_torus_vst3_plugin velvet_torus_au_plugin velvet_torus_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_velvet_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (velvet_torus_shared PRIVATE ${velvet_ui_definitions})
