find_package(SDL3 CONFIG QUIET)
find_package(SDL3_ttf CONFIG QUIET)
if(TARGET SDL3::SDL3 AND TARGET SDL3_ttf::SDL3_ttf)
    set(sdl_targets SDL3_ttf::SDL3_ttf SDL3::SDL3)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL_DEPS REQUIRED IMPORTED_TARGET sdl3-ttf sdl3)
    set(sdl_targets PkgConfig::SDL_DEPS)
endif()

add_executable(celg_console_ui
    app.cpp
    bitmap_font.cpp
    fonts.cpp
    main.cpp
    renderer.cpp
    smoke.cpp)
set_target_properties(celg_console_ui PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)
target_link_libraries(celg_console_ui PRIVATE celg ${sdl_targets})
celg_configure_target(celg_console_ui)

if(CELG_BUILD_TESTS)
    add_test(NAME console_ui_smoke COMMAND celg_console_ui --headless-smoke)
endif()
