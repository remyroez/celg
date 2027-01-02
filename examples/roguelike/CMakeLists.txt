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

add_executable(celg_roguelike
    bitmap_font.cpp
    game.cpp
    main.cpp
    renderer.cpp
    smoke.cpp
    ui.cpp)
set_target_properties(celg_roguelike PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)
target_link_libraries(celg_roguelike PRIVATE celg ${sdl_targets})
celg_configure_target(celg_roguelike)

if(EMSCRIPTEN)
    # Substituted into web/demo.html.in.
    set(CELG_WEB_TITLE "celg roguelike")
    set(CELG_WEB_SUBTITLE "A turn-based dungeon crawl on a celg cell grid.")
    set(CELG_WEB_SIBLING_HREF "../console_ui/")
    set(CELG_WEB_SIBLING_NAME "Console UI")
    set(CELG_WEB_WIDTH 960)
    set(CELG_WEB_HEIGHT 720)
    set(CELG_WEB_CONTROLS [=[
<dt>Arrows / WASD / HJKL / Numpad 8246</dt><dd>Move or attack</dd>
<dt>Y U B N / Numpad 7913</dt><dd>Move diagonally</dd>
<dt>. / Numpad 5 / Shift+W</dt><dd>Wait one turn</dd>
<dt>I</dt><dd>Inventory</dd>
<dt>F1 / ? / Shift+H</dt><dd>Help</dd>
<dt>F</dt><dd>TTF / bitmap font</dd>
<dt>Enter / Space</dt><dd>Activate focused item</dd>
<dt>Esc</dt><dd>Close popup</dd>
<dt>R</dt><dd>Restart</dd>
<dt>Mouse</dt><dd>Hover to inspect, click to move, attack or use buttons</dd>]=])
    configure_file("${CMAKE_SOURCE_DIR}/web/demo.html.in"
        "${CMAKE_CURRENT_BINARY_DIR}/shell.html" @ONLY)

    set_target_properties(celg_roguelike PROPERTIES
        OUTPUT_NAME index
        SUFFIX ".html"
        LINK_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shell.html;${CELG_WEB_MONO_FONT}")
    target_link_options(celg_roguelike PRIVATE
        -sALLOW_MEMORY_GROWTH=1
        -sEXIT_RUNTIME=0
        "SHELL:--shell-file \"${CMAKE_CURRENT_BINARY_DIR}/shell.html\""
        "SHELL:--preload-file \"${CELG_WEB_MONO_FONT}@/fonts/DejaVuSansMono.ttf\"")
endif()

if(CELG_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_test(NAME roguelike_smoke COMMAND celg_roguelike --headless-smoke)
    set_tests_properties(roguelike_smoke PROPERTIES LABELS "sdl_example")
endif()
