# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #3: DIMENSIONAL SHATTER (Phase 6, T-011). Same structure as plugins/phantom_transient/CMakeLists.txt.
#
#   source/   YUP AudioProcessor + YuiView editor shell (this file builds them)
#   dsp/      framework-free DSP: 144-junction waveguide mesh, engine, parameter contract, telemetry frame
#             (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds shatter.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so shatter.yui can import the
# shared suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/dimensional_shatter/ui/shatter.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/dimensional_shatter/ui/shatter.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/dimensional_shatter/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/dimensional_shatter/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/dimensional_shatter/ui/ (ASSETS; previews/ is excluded).

set (shatter_root "${sousaplug_SOURCE_DIR}")
set (shatter_ui_dir "${shatter_root}/plugins/dimensional_shatter/ui")
set (shatter_suite_ui_dir "${shatter_root}/libs/sousa_ui/yui")
set (shatter_ui_main_rel "plugins/dimensional_shatter/ui/shatter.yui")

option (SOUSA_SHATTER_EMBED_UI "Embed the DIMENSIONAL SHATTER .yui interface when its files are present" ON)
option (SOUSA_SHATTER_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_SHATTER_UI_HOT_RELOAD "Load the DIMENSIONAL SHATTER .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (shatter_ui_modules "")
set (shatter_ui_definitions "")
set (shatter_ui_required
    "${shatter_root}/${shatter_ui_main_rel}"
    "${shatter_suite_ui_dir}/tokens.yui"
    "${shatter_suite_ui_dir}/controls.yui")

set (shatter_ui_missing "")
foreach (required_file IN LISTS shatter_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND shatter_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_SHATTER_UI_HOT_RELOAD)
    message (STATUS "DIMENSIONAL SHATTER: UI hot reload from ${shatter_root}")
    list (APPEND shatter_ui_definitions "SOUSA_SHATTER_UI_SOURCE_DIR=\"${shatter_root}\"")
    list (APPEND shatter_ui_modules glslang spirv_cross)
elseif (SOUSA_SHATTER_EMBED_UI AND NOT shatter_ui_missing)
    file (GLOB_RECURSE shatter_ui_yui CONFIGURE_DEPENDS
        "${shatter_ui_dir}/*.yui"
        "${shatter_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE shatter_ui_shaders CONFIGURE_DEPENDS
        "${shatter_ui_dir}/*.frag")
    file (GLOB_RECURSE shatter_ui_assets CONFIGURE_DEPENDS
        "${shatter_ui_dir}/*.png"
        "${shatter_ui_dir}/*.jpg"
        "${shatter_ui_dir}/*.svg"
        "${shatter_ui_dir}/*.glb")
    list (FILTER shatter_ui_assets EXCLUDE REGEX "/previews/")

    set (shatter_ui_verify "")
    if (SOUSA_SHATTER_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/shatter.models.json).
        set (shatter_ui_verify VERIFY)
    endif()

    set (shatter_ui_args
        BASE_DIR "${shatter_root}"
        NAMESPACE sousa
        ${shatter_ui_verify}
        FILES ${shatter_ui_yui})
    if (shatter_ui_shaders)
        list (APPEND shatter_ui_args SHADERS ${shatter_ui_shaders})
    endif()
    if (shatter_ui_assets)
        list (APPEND shatter_ui_args ASSETS ${shatter_ui_assets})
    endif()

    # Generates <sousa_shatter_ui.h> declaring sousa::sousa_shatter_ui_find().
    yup_add_yui_resources (sousa_shatter_ui ${shatter_ui_args})

    list (LENGTH shatter_ui_yui shatter_ui_yui_count)
    list (LENGTH shatter_ui_shaders shatter_ui_shader_count)
    message (STATUS "DIMENSIONAL SHATTER: embedding ${shatter_ui_yui_count} .yui files, ${shatter_ui_shader_count} shaders")
    list (APPEND shatter_ui_modules sousa_shatter_ui)
    list (APPEND shatter_ui_definitions SOUSA_SHATTER_HAS_EMBEDDED_UI=1)
else()
    if (shatter_ui_missing)
        string (REPLACE ";" "\n    " shatter_ui_missing_text "${shatter_ui_missing}")
        message (WARNING "DIMENSIONAL SHATTER: UI files not found, building the fallback editor (add shatter.yui to embed the UI):\n    ${shatter_ui_missing_text}")
    endif()
    list (APPEND shatter_ui_definitions SOUSA_SHATTER_HAS_EMBEDDED_UI=0)
endif()

list (APPEND shatter_ui_definitions "SOUSA_SHATTER_UI_MAIN=\"${shatter_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME dimensional_shatter
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.dimensional_shatter"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.dimensional_shatter"
    PLUGIN_NAME "DIMENSIONAL SHATTER"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "2D-to-3D Anderson waveguide-mesh reverb: crystal-localized droplets melt into a diffuse 3D hall."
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
    PLUGIN_AU_SUBTYPE "DmSh"
    PLUGIN_VST3_CATEGORIES "Fx"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${shatter_ui_modules})

file (GLOB shatter_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${shatter_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (dimensional_shatter_shared PRIVATE ${shatter_sources})
target_link_libraries (dimensional_shatter_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_shatter_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_shatter_ui_find is unresolved at link time.
    target_link_libraries (dimensional_shatter_shared PUBLIC sousa_shatter_ui)
    foreach (format_target IN ITEMS dimensional_shatter_vst3_plugin dimensional_shatter_au_plugin dimensional_shatter_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_shatter_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (dimensional_shatter_shared PRIVATE ${shatter_ui_definitions})
