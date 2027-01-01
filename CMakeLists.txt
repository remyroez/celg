cmake_minimum_required(VERSION 3.21)
project(celg VERSION 0.1.0 LANGUAGES C)

option(CELG_BUILD_TESTS "Build the C11 tests" ON)
option(CELG_BUILD_EXAMPLES "Build the C++20 examples" ON)
option(CELG_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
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
        target_compile_options(${target} PRIVATE /W4 $<$<BOOL:${CELG_WARNINGS_AS_ERRORS}>:/WX>)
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
        set(flags -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_compile_options(${target} PRIVATE ${flags})
        target_link_options(${target} PUBLIC ${flags})
    endif()
endfunction()

add_library(celg STATIC src/celg_stub.c)
target_include_directories(celg PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
celg_configure_target(celg)

if(CELG_BUILD_TESTS)
    enable_testing()
    add_executable(test_smoke tests/test_smoke.c)
    target_link_libraries(test_smoke PRIVATE celg)
    celg_configure_target(test_smoke)
    add_test(NAME smoke COMMAND test_smoke)
endif()

if(CELG_BUILD_EXAMPLES)
    add_subdirectory(examples/roguelike)
endif()
