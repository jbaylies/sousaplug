# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later

add_library (sousa_ui INTERFACE)
add_library (sousa::ui ALIAS sousa_ui)

target_include_directories (sousa_ui INTERFACE
    "${CMAKE_CURRENT_LIST_DIR}/include")
target_compile_features (sousa_ui INTERFACE cxx_std_20)
