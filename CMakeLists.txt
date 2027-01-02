cmake_minimum_required(VERSION 3.21)
project(celg VERSION 0.4.0 LANGUAGES C)

option(CELG_BUILD_TESTS "Build the C11 tests" ${PROJECT_IS_TOP_LEVEL})
option(CELG_BUILD_EXAMPLES "Build the C++20 examples" ${PROJECT_IS_TOP_LEVEL})
option(CELG_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ${PROJECT_IS_TOP_LEVEL})
option(CELG_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(CELG_BUILD_EXAMPLES)
    enable_language(CXX)
endif()

function(celg_configure_target target)
    if(MSVC)
        # C4056/C4756: UCRT <math.h> defines INFINITY/NAN via a constant overflow,
        # which trips /std:c11 /W4 /WX.
        target_compile_options(${target} PRIVATE /W4 /wd4056 /wd4756
            $<$<BOOL:${CELG_WARNINGS_AS_ERRORS}>:/WX>)
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wconversion
            $<$<COMPILE_LANGUAGE:C>:-Wstrict-prototypes>
            $<$<COMPILE_LANGUAGE:C>:-Wmissing-prototypes>
            $<$<BOOL:${CELG_WARNINGS_AS_ERRORS}>:-Werror>)
    endif()

    if(CELG_ENABLE_SANITIZERS)
        if(MSVC OR NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            message(FATAL_ERROR "ASan + UBSan require GCC or Clang with GNU-style flags")
        endif()
        set(flags -fsanitize=address,undefined -fno-sanitize-recover=undefined
            -fno-omit-frame-pointer)
        target_compile_options(${target} PRIVATE ${flags})
        target_link_options(${target} PUBLIC ${flags})
    endif()
endfunction()

add_library(celg STATIC
    src/celg_chunk.c
    src/celg_cursor.c
    src/celg_grid.c
    src/celg_group.c
    src/celg_hit.c
    src/celg_nav.c)
add_library(celg::celg ALIAS celg)
target_include_directories(celg PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
celg_configure_target(celg)

# <math.h> lives in a separate library on Linux and some other Unixes.
find_library(CELG_MATH_LIB m)
mark_as_advanced(CELG_MATH_LIB)
if(CELG_MATH_LIB)
    target_link_libraries(celg PRIVATE "${CELG_MATH_LIB}")
endif()

# The smallest C11 host; needs neither C++ nor SDL.
if(CELG_BUILD_TESTS OR CELG_BUILD_EXAMPLES)
    add_executable(celg_minimal examples/minimal/main.c)
    target_link_libraries(celg_minimal PRIVATE celg::celg)
    celg_configure_target(celg_minimal)
endif()

if(CELG_BUILD_TESTS)
    enable_testing()
    add_test(NAME minimal COMMAND celg_minimal)
    add_executable(test_smoke tests/test_smoke.c)
    target_link_libraries(test_smoke PRIVATE celg)
    celg_configure_target(test_smoke)
    add_test(NAME smoke COMMAND test_smoke)

    add_executable(test_core tests/test_core.c)
    target_link_libraries(test_core PRIVATE celg)
    # White-box access to slots, for generation rollover.
    target_include_directories(test_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    celg_configure_target(test_core)
    add_test(NAME core COMMAND test_core)

    add_executable(test_edge_cases tests/test_edge_cases.c)
    target_link_libraries(test_edge_cases PRIVATE celg)
    target_include_directories(test_edge_cases PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    celg_configure_target(test_edge_cases)
    add_test(NAME edge_cases COMMAND test_edge_cases)

    add_executable(test_phase2 tests/test_phase2.c)
    target_link_libraries(test_phase2 PRIVATE celg)
    target_include_directories(test_phase2 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    celg_configure_target(test_phase2)
    add_test(NAME phase2 COMMAND test_phase2)

    add_executable(test_phase3 tests/test_phase3.c)
    target_link_libraries(test_phase3 PRIVATE celg)
    target_include_directories(test_phase3 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    celg_configure_target(test_phase3)
    add_test(NAME phase3 COMMAND test_phase3)
endif()

if(CELG_BUILD_EXAMPLES)
    if(EMSCRIPTEN)
        include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmscriptenDeps.cmake")
    endif()
    add_subdirectory(examples/roguelike)
    add_subdirectory(examples/console_ui)
endif()
