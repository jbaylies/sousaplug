# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Vertical-slice plugin #1: IGNITION (Phase 5, T-005).
#
#   source/   YUP AudioProcessor + YuiView editor shell (this file builds them)
#   dsp/      framework-free DSP + parameter contract + chord allocator (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows, T-004)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so ignition.yui can
# import the shared suite files in libs/sousa_ui/yui/ by relative path (e.g. "../../../libs/sousa_ui/yui/
# controls.yui", or "/..." from the main file's folder). Embedded paths are repository-relative, so the
# editor loads "plugins/ignition/ui/ignition.yui".
#
# Expected T-004 files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/ignition/ui/ignition.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/ignition/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/ignition/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/ignition/ui/ (ASSETS; previews/ is excluded).

set (ignition_root "${sousaplug_SOURCE_DIR}")
set (ignition_ui_dir "${ignition_root}/plugins/ignition/ui")
set (ignition_suite_ui_dir "${ignition_root}/libs/sousa_ui/yui")
set (ignition_ui_main_rel "plugins/ignition/ui/ignition.yui")

option (SOUSA_IGNITION_EMBED_UI "Embed the IGNITION .yui interface when its files are present" ON)
option (SOUSA_IGNITION_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_IGNITION_UI_HOT_RELOAD "Load the IGNITION .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (ignition_ui_modules "")
set (ignition_ui_definitions "")
set (ignition_ui_required
    "${ignition_root}/${ignition_ui_main_rel}"
    "${ignition_suite_ui_dir}/tokens.yui"
    "${ignition_suite_ui_dir}/controls.yui")

set (ignition_ui_missing "")
foreach (required_file IN LISTS ignition_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND ignition_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_IGNITION_UI_HOT_RELOAD)
    message (STATUS "IGNITION: UI hot reload from ${ignition_root}")
    list (APPEND ignition_ui_definitions "SOUSA_IGNITION_UI_SOURCE_DIR=\"${ignition_root}\"")
    list (APPEND ignition_ui_modules glslang spirv_cross)
elseif (SOUSA_IGNITION_EMBED_UI AND NOT ignition_ui_missing)
    file (GLOB_RECURSE ignition_ui_yui CONFIGURE_DEPENDS
        "${ignition_ui_dir}/*.yui"
        "${ignition_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE ignition_ui_shaders CONFIGURE_DEPENDS
        "${ignition_ui_dir}/*.frag")
    file (GLOB_RECURSE ignition_ui_assets CONFIGURE_DEPENDS
        "${ignition_ui_dir}/*.png"
        "${ignition_ui_dir}/*.jpg"
        "${ignition_ui_dir}/*.svg"
        "${ignition_ui_dir}/*.glb")
    list (FILTER ignition_ui_assets EXCLUDE REGEX "/previews/")

    set (ignition_ui_verify "")
    if (SOUSA_IGNITION_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/ignition.models.json).
        set (ignition_ui_verify VERIFY)
    endif()

    set (ignition_ui_args
        BASE_DIR "${ignition_root}"
        NAMESPACE sousa
        ${ignition_ui_verify}
        FILES ${ignition_ui_yui})
    if (ignition_ui_shaders)
        list (APPEND ignition_ui_args SHADERS ${ignition_ui_shaders})
    endif()
    if (ignition_ui_assets)
        list (APPEND ignition_ui_args ASSETS ${ignition_ui_assets})
    endif()

    # Generates <sousa_ignition_ui.h> declaring sousa::sousa_ignition_ui_find().
    yup_add_yui_resources (sousa_ignition_ui ${ignition_ui_args})

    list (LENGTH ignition_ui_yui ignition_ui_yui_count)
    list (LENGTH ignition_ui_shaders ignition_ui_shader_count)
    message (STATUS "IGNITION: embedding ${ignition_ui_yui_count} .yui files, ${ignition_ui_shader_count} shaders")
    list (APPEND ignition_ui_modules sousa_ignition_ui)
    list (APPEND ignition_ui_definitions SOUSA_IGNITION_HAS_EMBEDDED_UI=1)
else()
    if (ignition_ui_missing)
        string (REPLACE ";" "\n    " ignition_ui_missing_text "${ignition_ui_missing}")
        message (WARNING "IGNITION: UI files not found, building the fallback editor (merge T-004 to embed the UI):\n    ${ignition_ui_missing_text}")
    endif()
    list (APPEND ignition_ui_definitions SOUSA_IGNITION_HAS_EMBEDDED_UI=0)
endif()

list (APPEND ignition_ui_definitions "SOUSA_IGNITION_UI_MAIN=\"${ignition_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME ignition
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.ignition"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.ignition"
    PLUGIN_NAME "IGNITION"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "Bistable quintic Lienard resonator: strikes ignite sustained orbits, Quench releases them."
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
    PLUGIN_AU_SUBTYPE "Ignt"
    PLUGIN_VST3_CATEGORIES "Fx"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${ignition_ui_modules})

file (GLOB ignition_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${ignition_sources})

# Compiled once into the shared core, linked by every format binary.
target_sources (ignition_shared PRIVATE ${ignition_sources})
target_link_libraries (ignition_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_ignition_ui)
    target_link_libraries (ignition_shared PUBLIC sousa_ignition_ui)
    foreach (format_target IN ITEMS ignition_vst3_plugin ignition_au_plugin ignition_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_ignition_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (ignition_shared PRIVATE ${ignition_ui_definitions})
