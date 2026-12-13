# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #2: PHANTOM TRANSIENT (Phase 6, T-009). Same structure as plugins/ignition/CMakeLists.txt.
#
#   source/   YUP AudioProcessor + YuiView editor shell (this file builds them)
#   dsp/      framework-free DSP, kernel design worker, processor core, parameter contract
#             (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex: spec T-008, implementation T-010)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so phantom.yui can import the
# shared suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/phantom_transient/ui/phantom.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/phantom_transient/ui/phantom.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/phantom_transient/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/phantom_transient/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/phantom_transient/ui/ (ASSETS; previews/ is excluded).

set (phantom_root "${sousaplug_SOURCE_DIR}")
set (phantom_ui_dir "${phantom_root}/plugins/phantom_transient/ui")
set (phantom_suite_ui_dir "${phantom_root}/libs/sousa_ui/yui")
set (phantom_ui_main_rel "plugins/phantom_transient/ui/phantom.yui")

option (SOUSA_PHANTOM_EMBED_UI "Embed the PHANTOM TRANSIENT .yui interface when its files are present" ON)
option (SOUSA_PHANTOM_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_PHANTOM_UI_HOT_RELOAD "Load the PHANTOM TRANSIENT .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (phantom_ui_modules "")
set (phantom_ui_definitions "")
set (phantom_ui_required
    "${phantom_root}/${phantom_ui_main_rel}"
    "${phantom_suite_ui_dir}/tokens.yui"
    "${phantom_suite_ui_dir}/controls.yui")

set (phantom_ui_missing "")
foreach (required_file IN LISTS phantom_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND phantom_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_PHANTOM_UI_HOT_RELOAD)
    message (STATUS "PHANTOM TRANSIENT: UI hot reload from ${phantom_root}")
    list (APPEND phantom_ui_definitions "SOUSA_PHANTOM_UI_SOURCE_DIR=\"${phantom_root}\"")
    list (APPEND phantom_ui_modules glslang spirv_cross)
elseif (SOUSA_PHANTOM_EMBED_UI AND NOT phantom_ui_missing)
    file (GLOB_RECURSE phantom_ui_yui CONFIGURE_DEPENDS
        "${phantom_ui_dir}/*.yui"
        "${phantom_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE phantom_ui_shaders CONFIGURE_DEPENDS
        "${phantom_ui_dir}/*.frag")
    file (GLOB_RECURSE phantom_ui_assets CONFIGURE_DEPENDS
        "${phantom_ui_dir}/*.png"
        "${phantom_ui_dir}/*.jpg"
        "${phantom_ui_dir}/*.svg"
        "${phantom_ui_dir}/*.glb")
    list (FILTER phantom_ui_assets EXCLUDE REGEX "/previews/")

    set (phantom_ui_verify "")
    if (SOUSA_PHANTOM_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/phantom.models.json).
        set (phantom_ui_verify VERIFY)
    endif()

    set (phantom_ui_args
        BASE_DIR "${phantom_root}"
        NAMESPACE sousa
        ${phantom_ui_verify}
        FILES ${phantom_ui_yui})
    if (phantom_ui_shaders)
        list (APPEND phantom_ui_args SHADERS ${phantom_ui_shaders})
    endif()
    if (phantom_ui_assets)
        list (APPEND phantom_ui_args ASSETS ${phantom_ui_assets})
    endif()

    # Generates <sousa_phantom_ui.h> declaring sousa::sousa_phantom_ui_find().
    yup_add_yui_resources (sousa_phantom_ui ${phantom_ui_args})

    list (LENGTH phantom_ui_yui phantom_ui_yui_count)
    list (LENGTH phantom_ui_shaders phantom_ui_shader_count)
    message (STATUS "PHANTOM TRANSIENT: embedding ${phantom_ui_yui_count} .yui files, ${phantom_ui_shader_count} shaders")
    list (APPEND phantom_ui_modules sousa_phantom_ui)
    list (APPEND phantom_ui_definitions SOUSA_PHANTOM_HAS_EMBEDDED_UI=1)
else()
    if (phantom_ui_missing)
        string (REPLACE ";" "\n    " phantom_ui_missing_text "${phantom_ui_missing}")
        message (WARNING "PHANTOM TRANSIENT: UI files not found, building the fallback editor (merge T-010 to embed the UI):\n    ${phantom_ui_missing_text}")
    endif()
    list (APPEND phantom_ui_definitions SOUSA_PHANTOM_HAS_EMBEDDED_UI=0)
endif()

list (APPEND phantom_ui_definitions "SOUSA_PHANTOM_UI_MAIN=\"${phantom_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME phantom_transient
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.phantom_transient"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.phantom_transient"
    PLUGIN_NAME "PHANTOM TRANSIENT"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "Zero-latency, ultraflat transient disperser: smears attacks in time without changing the spectrum."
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
    PLUGIN_AU_SUBTYPE "PhTr"
    PLUGIN_VST3_CATEGORIES "Fx"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${phantom_ui_modules})

file (GLOB phantom_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${phantom_sources})

# Compiled once into the shared core, linked by every format binary. The kernel worker uses std::thread.
find_package (Threads REQUIRED)
target_sources (phantom_transient_shared PRIVATE ${phantom_sources})
target_link_libraries (phantom_transient_shared PRIVATE sousa::dsp sousa::params Threads::Threads)
if (TARGET sousa_phantom_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_phantom_ui_find is unresolved at link time.
    target_link_libraries (phantom_transient_shared PUBLIC sousa_phantom_ui)
    foreach (format_target IN ITEMS phantom_transient_vst3_plugin phantom_transient_au_plugin phantom_transient_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_phantom_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (phantom_transient_shared PRIVATE ${phantom_ui_definitions})
