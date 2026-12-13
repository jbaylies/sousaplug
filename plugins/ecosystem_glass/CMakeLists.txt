# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

# Plugin #9: ECOSYSTEM GLASS (T-023). Same structure as plugins/vortex_sheet/CMakeLists.txt.
#
#   source/   YUP AudioProcessor (stereo in/out, 0 latency) + YuiView editor shell
#   dsp/      framework-free DSP: weakly reversible 4-species mass-action organism (modified Patankar-Euler),
#             LR4 band tree, 64-spin critical SK glass (TAP soft spins, critical edge coordinates), 64 chromatic glass
#             voices, engine, parameter contract, telemetry frame (also built by tests/ without YUP)
#   ui/       .yui faceplate, shaders and model fixtures (Codex Windows builds ecosystem.yui)
#
# UI resources are embedded with yup_add_yui_resources, rooted at the repository so ecosystem.yui can import the
# shared suite files in libs/sousa_ui/yui/ by relative path ("../../../libs/sousa_ui/yui/controls.yui").
# Embedded paths are repository-relative, so the editor loads "plugins/ecosystem_glass/ui/ecosystem.yui".
#
# Expected UI files (configure warns and builds a fallback editor if any required one is missing):
#   required: plugins/ecosystem_glass/ui/ecosystem.yui, libs/sousa_ui/yui/tokens.yui, libs/sousa_ui/yui/controls.yui
#   globbed:  every other .yui under plugins/ecosystem_glass/ui/ and libs/sousa_ui/yui/ (FILES),
#             every .frag under plugins/ecosystem_glass/ui/ (SHADERS, compiled to .ysl at build time),
#             images / models under plugins/ecosystem_glass/ui/ (ASSETS; previews/ is excluded).

set (ecosystem_root "${sousaplug_SOURCE_DIR}")
set (ecosystem_ui_dir "${ecosystem_root}/plugins/ecosystem_glass/ui")
set (ecosystem_suite_ui_dir "${ecosystem_root}/libs/sousa_ui/yui")
set (ecosystem_ui_main_rel "plugins/ecosystem_glass/ui/ecosystem.yui")

option (SOUSA_ECOSYSTEM_EMBED_UI "Embed the ECOSYSTEM GLASS .yui interface when its files are present" ON)
option (SOUSA_ECOSYSTEM_UI_VERIFY "Run yup_yui_tool verify on the embedded .yui files while building (builds the host tool)" OFF)
option (SOUSA_ECOSYSTEM_UI_HOT_RELOAD "Load the ECOSYSTEM GLASS .yui files from the source tree and reload on save (development only; adds the GLSL transpiler)" OFF)

# ==== UI resources ===================================================================================
set (ecosystem_ui_modules "")
set (ecosystem_ui_definitions "")
set (ecosystem_ui_required
    "${ecosystem_root}/${ecosystem_ui_main_rel}"
    "${ecosystem_suite_ui_dir}/tokens.yui"
    "${ecosystem_suite_ui_dir}/controls.yui")

set (ecosystem_ui_missing "")
foreach (required_file IN LISTS ecosystem_ui_required)
    if (NOT EXISTS "${required_file}")
        list (APPEND ecosystem_ui_missing "${required_file}")
    endif()
endforeach()

if (SOUSA_ECOSYSTEM_UI_HOT_RELOAD)
    message (STATUS "ECOSYSTEM GLASS: UI hot reload from ${ecosystem_root}")
    list (APPEND ecosystem_ui_definitions "SOUSA_ECOSYSTEM_UI_SOURCE_DIR=\"${ecosystem_root}\"")
    list (APPEND ecosystem_ui_modules glslang spirv_cross)
elseif (SOUSA_ECOSYSTEM_EMBED_UI AND NOT ecosystem_ui_missing)
    file (GLOB_RECURSE ecosystem_ui_yui CONFIGURE_DEPENDS
        "${ecosystem_ui_dir}/*.yui"
        "${ecosystem_suite_ui_dir}/*.yui")
    file (GLOB_RECURSE ecosystem_ui_shaders CONFIGURE_DEPENDS
        "${ecosystem_ui_dir}/*.frag")
    file (GLOB_RECURSE ecosystem_ui_assets CONFIGURE_DEPENDS
        "${ecosystem_ui_dir}/*.png"
        "${ecosystem_ui_dir}/*.jpg"
        "${ecosystem_ui_dir}/*.svg"
        "${ecosystem_ui_dir}/*.glb")
    list (FILTER ecosystem_ui_assets EXCLUDE REGEX "/previews/")

    set (ecosystem_ui_verify "")
    if (SOUSA_ECOSYSTEM_UI_VERIFY)
        # Each .yui is verified with the <name>.models.json beside it (ui/ecosystem.models.json).
        set (ecosystem_ui_verify VERIFY)
    endif()

    set (ecosystem_ui_args
        BASE_DIR "${ecosystem_root}"
        NAMESPACE sousa
        ${ecosystem_ui_verify}
        FILES ${ecosystem_ui_yui})
    if (ecosystem_ui_shaders)
        list (APPEND ecosystem_ui_args SHADERS ${ecosystem_ui_shaders})
    endif()
    if (ecosystem_ui_assets)
        list (APPEND ecosystem_ui_args ASSETS ${ecosystem_ui_assets})
    endif()

    # Generates <sousa_ecosystem_ui.h> declaring sousa::sousa_ecosystem_ui_find().
    yup_add_yui_resources (sousa_ecosystem_ui ${ecosystem_ui_args})

    list (LENGTH ecosystem_ui_yui ecosystem_ui_yui_count)
    list (LENGTH ecosystem_ui_shaders ecosystem_ui_shader_count)
    message (STATUS "ECOSYSTEM GLASS: embedding ${ecosystem_ui_yui_count} .yui files, ${ecosystem_ui_shader_count} shaders")
    list (APPEND ecosystem_ui_modules sousa_ecosystem_ui)
    list (APPEND ecosystem_ui_definitions SOUSA_ECOSYSTEM_HAS_EMBEDDED_UI=1)
else()
    if (ecosystem_ui_missing)
        string (REPLACE ";" "\n    " ecosystem_ui_missing_text "${ecosystem_ui_missing}")
        message (WARNING "ECOSYSTEM GLASS: UI files not found, building the fallback editor (add ecosystem.yui to embed the UI):\n    ${ecosystem_ui_missing_text}")
    endif()
    list (APPEND ecosystem_ui_definitions SOUSA_ECOSYSTEM_HAS_EMBEDDED_UI=0)
endif()

list (APPEND ecosystem_ui_definitions "SOUSA_ECOSYSTEM_UI_MAIN=\"${ecosystem_ui_main_rel}\"")

# ==== Plugin =========================================================================================
yup_audio_plugin (
    TARGET_NAME ecosystem_glass
    TARGET_VERSION ${PROJECT_VERSION}
    TARGET_IDE_GROUP "Sousaplug"
    TARGET_APP_ID "com.sousaplug.ecosystem_glass"
    TARGET_APP_NAMESPACE "com.sousaplug"
    TARGET_CXX_STANDARD 20
    PLUGIN_ID "com.sousaplug.ecosystem_glass"
    PLUGIN_NAME "ECOSYSTEM GLASS"
    PLUGIN_VENDOR "Sousaplug"
    PLUGIN_VERSION ${PROJECT_VERSION}
    PLUGIN_DESCRIPTION "Living multiband dynamics and spin-glass memory: four bands breathe as a weakly reversible reaction network (permanent: no band ever dies or explodes), and a 64-spin critical SK glass remembers how long you held a chord -- plucks evaporate, held chords fossilise. 0 latency."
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
    PLUGIN_AU_SUBTYPE "EcGl"
    PLUGIN_VST3_CATEGORIES "Fx" "Dynamics"
    PLUGIN_COPY_AFTER_BUILD ${SOUSA_COPY_AFTER_BUILD}
    MODULES
        yup::yup_gui
        yup::yup_gui_theme
        yup::yup_gui_widgets
        yup::yup_gui_markup
        yup::yup_audio_processors
        yup::yup_audio_gui
        ${ecosystem_ui_modules})

file (GLOB ecosystem_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/source/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp/*.h")
source_group (TREE "${CMAKE_CURRENT_LIST_DIR}" FILES ${ecosystem_sources})

# Compiled once into the shared core, linked by every format binary. No worker threads in this plugin.
target_sources (ecosystem_glass_shared PRIVATE ${ecosystem_sources})
target_link_libraries (ecosystem_glass_shared PRIVATE sousa::dsp sousa::params)
if (TARGET sousa_ecosystem_ui)
    # Windows: the embedded-resource OBJECT library must also be linked into each format target directly
    # (same fix as IGNITION, 67b83ff), otherwise sousa_ecosystem_ui_find is unresolved at link time.
    target_link_libraries (ecosystem_glass_shared PUBLIC sousa_ecosystem_ui)
    foreach (format_target IN ITEMS ecosystem_glass_vst3_plugin ecosystem_glass_au_plugin ecosystem_glass_standalone_plugin)
        if (TARGET ${format_target})
            target_link_libraries (${format_target} PRIVATE sousa_ecosystem_ui)
        endif()
    endforeach()
endif()
target_compile_definitions (ecosystem_glass_shared PRIVATE ${ecosystem_ui_definitions})
