# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

add_library (sousa_params INTERFACE)
add_library (sousa::params ALIAS sousa_params)

target_include_directories (sousa_params INTERFACE
    "${CMAKE_CURRENT_LIST_DIR}/include")
target_compile_features (sousa_params INTERFACE cxx_std_20)
