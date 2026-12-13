# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

add_library (sousa_dsp INTERFACE)
add_library (sousa::dsp ALIAS sousa_dsp)

target_include_directories (sousa_dsp INTERFACE
    "${CMAKE_CURRENT_LIST_DIR}/include")
target_compile_features (sousa_dsp INTERFACE cxx_std_20)
target_link_libraries (sousa_dsp INTERFACE sousa::params)
