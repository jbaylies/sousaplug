# Copyright (C) 2026 John Baylies (Sousaplug)
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Pure-DSP validation harnesses (no YUP dependency: building these never builds YUP).
#
# From the suite build:      ctest --preset <preset>            (functional tests)
#                            ctest --preset <preset> -L benchmark  (CPU benchmarks, slow, opt-in)
# Without configuring YUP:   cmake -S tests -B build/dsp-tests -DCMAKE_BUILD_TYPE=Release
#                            cmake --build build/dsp-tests && ctest --test-dir build/dsp-tests
#
# Each harness takes section IDs as arguments (no arguments = every section). The functional sections
# are registered by default (label `functional`, ~10 s total at -O2). The CPU benchmark sections (T9,
# T15: 3 x 10 s timing loops each) are registered only with -DSOUSA_DSP_BENCHMARKS=ON (label `benchmark`);
# run them in Release, on an idle machine.

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # Standalone configuration of the DSP tests only.
    cmake_minimum_required (VERSION 3.31)
    project (sousaplug_dsp_tests LANGUAGES CXX)
    set (CMAKE_CXX_STANDARD 20)
    set (CMAKE_CXX_STANDARD_REQUIRED ON)
    set (CMAKE_CXX_EXTENSIONS OFF)
    enable_testing()
    add_subdirectory ("${CMAKE_CURRENT_LIST_DIR}/../libs/sousa_params" sousa_params)
    add_subdirectory ("${CMAKE_CURRENT_LIST_DIR}/../libs/sousa_dsp" sousa_dsp)
endif()

option (SOUSA_DSP_BENCHMARKS "Register the CPU benchmark sections of the DSP harnesses as tests" OFF)

get_filename_component (sousa_repo_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

function (sousa_add_dsp_harness name source)
    add_executable (${name} "${source}")
    target_compile_features (${name} PRIVATE cxx_std_20)
    # Harnesses include "plugins/ignition/dsp/..." and "tests/dsp/..." relative to the repository root.
    target_include_directories (${name} PRIVATE "${sousa_repo_root}")
    target_link_libraries (${name} PRIVATE sousa::dsp sousa::params)
    if (MSVC)
        target_compile_options (${name} PRIVATE /W4 /permissive- /Zc:__cplusplus /fp:precise)
        target_compile_definitions (${name} PRIVATE _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options (${name} PRIVATE -Wall -Wextra)
    endif()
    set_target_properties (${name} PROPERTIES FOLDER "Sousaplug/Tests")
endfunction()

# ---- T-001/T-002: scalar Family 143 core (T1-T9) -------------------------------------------------
sousa_add_dsp_harness (ignition_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/ignition_validation.cpp")
add_test (NAME ignition_validation
          COMMAND ignition_validation T1 T2 T3 T3b T4 T5 T6 T7 T8)
set_tests_properties (ignition_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 300)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME ignition_validation_cpu COMMAND ignition_validation T9)
    set_tests_properties (ignition_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-002: 24-voice SIMD bank, Color, telemetry (T10-T15) ---------------------------------------
sousa_add_dsp_harness (ignition_bank_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/ignition_bank_validation.cpp")
add_test (NAME ignition_bank_validation
          COMMAND ignition_bank_validation T10 T11 T12 T13 T14)
set_tests_properties (ignition_bank_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 300)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME ignition_bank_validation_cpu COMMAND ignition_bank_validation T15)
    set_tests_properties (ignition_bank_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-005: engine, chord allocator, parameter contract, GUI telemetry consumer (E1-E11) ----------
sousa_add_dsp_harness (ignition_engine_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/ignition_engine_validation.cpp")
add_test (NAME ignition_engine_validation COMMAND ignition_engine_validation)
set_tests_properties (ignition_engine_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 300)

# ---- T-007: PHANTOM TRANSIENT FFT, convolver, kernels, engine, contract (P1-P9; P10 = CPU benchmark) --------
sousa_add_dsp_harness (phantom_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/phantom_validation.cpp")
add_test (NAME phantom_validation
          COMMAND phantom_validation P1 P2 P3 P4 P5 P6 P7 P8 P9)
set_tests_properties (phantom_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME phantom_validation_cpu COMMAND phantom_validation P10)
    set_tests_properties (phantom_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-009: PHANTOM TRANSIENT async kernel worker, processor core, GUI telemetry consumer (Q1-Q9) -----------
# Spawns the design worker thread; RUN_SERIAL keeps the audio-thread timing checks (Q2) off a loaded machine.
find_package (Threads REQUIRED)
sousa_add_dsp_harness (phantom_processor_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/phantom_processor_validation.cpp")
target_link_libraries (phantom_processor_validation PRIVATE Threads::Threads)
add_test (NAME phantom_processor_validation COMMAND phantom_processor_validation)
set_tests_properties (phantom_processor_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 300 RUN_SERIAL TRUE)

# ---- T-011: DIMENSIONAL SHATTER mesh passivity, localization, engine, contract, telemetry (S1-S10; S11 = CPU) ----
sousa_add_dsp_harness (shatter_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/shatter_validation.cpp")
add_test (NAME shatter_validation
          COMMAND shatter_validation S1 S2 S3 S4 S5 S6 S7 S8 S9 S10)
set_tests_properties (shatter_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME shatter_validation_cpu COMMAND shatter_validation S11)
    set_tests_properties (shatter_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-013: TRIADIC PHANTASM trilinear Hilbert symbol, selectivity vs x^3, level law, aliasing, latency, ------------
# ----        block size, bypass, sidechain, telemetry, contract, real time (V1-V12; V13 = CPU benchmark) ---------------
sousa_add_dsp_harness (triadic_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/triadic_validation.cpp")
add_test (NAME triadic_validation
          COMMAND triadic_validation V1 V2 V3 V4 V5 V6 V7 V8 V9 V10 V11 V12)
set_tests_properties (triadic_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME triadic_validation_cpu COMMAND triadic_validation V13)
    set_tests_properties (triadic_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-015: BLOOM MATRIX Ramanujan core, scattering, numerical radius + Crouzeix bound, findings-doc counterexamples, -
# ----        bloom envelope vs energy model, RT60, non-explosion, stability certificate, block size, bypass, telemetry, -
# ----        contract, real time (B1-B13; B14 = CPU benchmark) --------------------------------------------------------
sousa_add_dsp_harness (bloom_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/bloom_validation.cpp")
add_test (NAME bloom_validation
          COMMAND bloom_validation B1 B2 B3 B4 B5 B6 B7 B8 B9 B10 B11 B12 B13)
set_tests_properties (bloom_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME bloom_validation_cpu COMMAND bloom_validation B14)
    set_tests_properties (bloom_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-017: SALEM FRACTALIZER quartic Salem catalogue + traces + beta-expansions, findings-doc claims tested as stated, -
# ----        choir crystallisation (and its absence at the Salem detents), detent magnet, clean silence, aliasing,       -
# ----        latency, DC / stereo, non-explosion, block size, bypass, telemetry, contract, real time (F1-F14; F15 = CPU) -
sousa_add_dsp_harness (salem_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/salem_validation.cpp")
add_test (NAME salem_validation
          COMMAND salem_validation F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12 F13 F14)
set_tests_properties (salem_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME salem_validation_cpu COMMAND salem_validation F15)
    set_tests_properties (salem_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-019: VELVET TORUS Thorp butterfly passivity + exact Thorp layers, T^3 map bijection / Lyapunov-vs-spectrum,  ---
# ----        pure-AM theorem + strobe tuner vs classic chorus, piano chord, constant power, Lyapunov storage under    ---
# ----        automation, RT60, latency, block size, bypass, clicks, telemetry, contract, real time (W1-W13; W14 = CPU) ---
sousa_add_dsp_harness (velvet_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/velvet_validation.cpp")
add_test (NAME velvet_validation
          COMMAND velvet_validation W1 W2 W3 W4 W5 W6 W7 W8 W9 W10 W11 W12 W13)
set_tests_properties (velvet_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME velvet_validation_cpu COMMAND velvet_validation W14)
    set_tests_properties (velvet_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-021: VORTEX SHEET fixed-point XY sheet + exact winding, stationary law vs Metropolis (and the findings-doc SDE), --
# ----        BKT crossover (vortex density, Arrhenius, stiffness), charge-sorted vortex drift, directional Hilbert       --
# ----        readout (quadrature, barberpole direction), gain bounds, Lipschitz-clamp Doppler, musical metrics,          --
# ----        latency, block size, bypass, non-explosion, telemetry, contract, real time (X1-X15; X16 = CPU)               --
sousa_add_dsp_harness (vortex_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/vortex_validation.cpp")
add_test (NAME vortex_validation
          COMMAND vortex_validation X1 X2 X3 X4 X5 X6 X7 X8 X9 X10 X11 X12 X13 X14 X15)
set_tests_properties (vortex_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME vortex_validation_cpu COMMAND vortex_validation X16)
    set_tests_properties (vortex_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()

# ---- T-023: ECOSYSTEM GLASS weakly reversible organism (deficiency 0, Patankar positivity / conservation, measured     --
# ----        uniform permanence under adversarial and audio-driven rates, groove breathing), LR4 tree, critical SK glass --
# ----        (spectrum, thaw guarantee, two-time function, literal Ising heat-bath B_n(s, t) aging), audible hold-age    --
# ----        fossilisation, bounds / clicks, latency, block size, non-explosion, telemetry, contract, real time          --
# ----        (E1-E16; E17 = CPU)                                                                                          --
sousa_add_dsp_harness (ecosystem_validation "${CMAKE_CURRENT_LIST_DIR}/dsp/ecosystem_validation.cpp")
add_test (NAME ecosystem_validation
          COMMAND ecosystem_validation E1 E2 E3 E4 E5 E6 E7 E8 E9 E10 E11 E12 E13 E14 E15 E16)
set_tests_properties (ecosystem_validation PROPERTIES LABELS "dsp;functional" TIMEOUT 600)
if (SOUSA_DSP_BENCHMARKS)
    add_test (NAME ecosystem_validation_cpu COMMAND ecosystem_validation E17)
    set_tests_properties (ecosystem_validation_cpu PROPERTIES LABELS "dsp;benchmark" TIMEOUT 600 RUN_SERIAL TRUE)
endif()
