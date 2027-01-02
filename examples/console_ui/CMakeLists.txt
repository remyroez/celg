if(EMSCRIPTEN)
    # Built from source by cmake/EmscriptenDeps.cmake.
    set(sdl_targets SDL3_ttf::SDL3_ttf SDL3::SDL3)
else()
    find_package(SDL3 CONFIG QUIET)
    find_package(SDL3_ttf CONFIG QUIET)
    if(TARGET SDL3::SDL3 AND TARGET SDL3_ttf::SDL3_ttf)
        set(sdl_targets SDL3_ttf::SDL3_ttf SDL3::SDL3)
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL_DEPS REQUIRED IMPORTED_TARGET sdl3-ttf sdl3)
        set(sdl_targets PkgConfig::SDL_DEPS)
    endif()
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

if(EMSCRIPTEN)
    # Substituted into web/demo.html.in.
    set(CELG_WEB_TITLE "celg console UI")
    set(CELG_WEB_SUBTITLE "Overlapping windows, proportional text and a live hit-test inspector.")
    set(CELG_WEB_SIBLING_HREF "../roguelike/")
    set(CELG_WEB_SIBLING_NAME "Roguelike")
    set(CELG_WEB_WIDTH 960)
    set(CELG_WEB_HEIGHT 768)
    set(CELG_WEB_CONTROLS [=[
<dt>Arrows / WASD / HJKL</dt><dd>Move focus</dd>
<dt>Enter / Space</dt><dd>Activate</dd>
<dt>O</dt><dd>Cell overlay</dd>
<dt>P</dt><dd>Grid overlap policy</dd>
<dt>V</dt><dd>Line advance mode</dd>
<dt>M</dt><dd>Open / close modal</dd>
<dt>F</dt><dd>TTF / bitmap font</dd>
<dt>R</dt><dd>Reset</dd>
<dt>Esc</dt><dd>Close modal</dd>
<dt>Mouse</dt><dd>Hover to inspect, click to activate, drag title bars</dd>]=])
    configure_file("${CMAKE_SOURCE_DIR}/web/demo.html.in"
        "${CMAKE_CURRENT_BINARY_DIR}/shell.html" @ONLY)

    set_target_properties(celg_console_ui PROPERTIES
        OUTPUT_NAME index
        SUFFIX ".html"
        LINK_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shell.html;${CELG_WEB_PROP_FONT}")
    target_link_options(celg_console_ui PRIVATE
        -sALLOW_MEMORY_GROWTH=1
        -sEXIT_RUNTIME=0
        "SHELL:--shell-file \"${CMAKE_CURRENT_BINARY_DIR}/shell.html\""
        "SHELL:--preload-file \"${CELG_WEB_PROP_FONT}@/fonts/DejaVuSans.ttf\"")
endif()

if(CELG_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_test(NAME console_ui_smoke COMMAND celg_console_ui --headless-smoke)
    set_tests_properties(console_ui_smoke PROPERTIES LABELS "sdl_example")
endif()
