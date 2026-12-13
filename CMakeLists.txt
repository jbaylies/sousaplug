# Sousaplug — Multi-Plugin Suite Root CMakeLists.txt
# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required (VERSION 3.31)

project (sousaplug
    VERSION 0.1.0
    DESCRIPTION "Nine original mathematical real-time audio effects plugins"
    LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)
set (CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Shipping format policy (ADR-002):
#   macOS:   VST3 + AUv2
#   Windows: VST3
#   Linux:   VST3 (compile + ABI validation target)
#   Excluded: CLAP, LV2, AUv3, AAX, VST2
option (SOUSA_BUILD_VST3 "Build VST3 plugins" ON)
option (SOUSA_BUILD_AU "Build AUv2 plugins (macOS only)" ${APPLE})
option (SOUSA_BUILD_STANDALONE "Build standalone dev utilities" OFF)
option (SOUSA_BUILD_TESTS "Build Sousaplug unit tests" ON)
option (SOUSA_COPY_AFTER_BUILD "Copy built plugins to local system plugin folders" OFF)

# Plugin enable toggles (vertical slice first, remaining 8 added as implemented)
option (SOUSA_PLUGIN_IGNITION "Build IGNITION plugin" ON)
option (SOUSA_PLUGIN_PHANTOM_TRANSIENT "Build PHANTOM TRANSIENT plugin" ON)
option (SOUSA_PLUGIN_DIMENSIONAL_SHATTER "Build DIMENSIONAL SHATTER plugin" ON)
option (SOUSA_PLUGIN_TRIADIC_PHANTASM "Build TRIADIC PHANTASM plugin" ON)
option (SOUSA_PLUGIN_BLOOM_MATRIX "Build BLOOM MATRIX plugin" ON)
option (SOUSA_PLUGIN_SALEM_FRACTALIZER "Build SALEM FRACTALIZER plugin" ON)
option (SOUSA_PLUGIN_VELVET_TORUS "Build VELVET TORUS plugin" ON)
option (SOUSA_PLUGIN_VORTEX_SHEET "Build VORTEX SHEET plugin" ON)
option (SOUSA_PLUGIN_ECOSYSTEM_GLASS "Build ECOSYSTEM GLASS plugin" ON)

# Pinned YUP submodule (never build YUP's own tests/examples from Sousaplug)
set (YUP_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set (YUP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory (external/yup)

# Shared suite libraries
add_subdirectory (libs/sousa_params)
add_subdirectory (libs/sousa_dsp)
add_subdirectory (libs/sousa_ui)

# Plugin targets
if (SOUSA_PLUGIN_IGNITION)
    add_subdirectory (plugins/ignition)
endif()
if (SOUSA_PLUGIN_PHANTOM_TRANSIENT)
    add_subdirectory (plugins/phantom_transient)
endif()
if (SOUSA_PLUGIN_DIMENSIONAL_SHATTER)
    add_subdirectory (plugins/dimensional_shatter)
endif()
if (SOUSA_PLUGIN_TRIADIC_PHANTASM)
    add_subdirectory (plugins/triadic_phantasm)
endif()
if (SOUSA_PLUGIN_BLOOM_MATRIX)
    add_subdirectory (plugins/bloom_matrix)
endif()
if (SOUSA_PLUGIN_SALEM_FRACTALIZER)
    add_subdirectory (plugins/salem_fractalizer)
endif()
if (SOUSA_PLUGIN_VELVET_TORUS)
    add_subdirectory (plugins/velvet_torus)
endif()
if (SOUSA_PLUGIN_VORTEX_SHEET)
    add_subdirectory (plugins/vortex_sheet)
endif()
if (SOUSA_PLUGIN_ECOSYSTEM_GLASS)
    add_subdirectory (plugins/ecosystem_glass)
endif()

# Unit tests
if (SOUSA_BUILD_TESTS)
    enable_testing()
    add_subdirectory (tests)
endif()
