# SDL3, SDL3_ttf and fonts for the WebAssembly build of the examples.
# Included from the top-level CMakeLists.txt only when EMSCRIPTEN is set.
include(FetchContent)

# First explicit setting wins (cache, then environment); it must exist. Without
# one, take the first fallback that does.
function(celg_resolve_web_font var)
    set(path "${${var}}")
    if(path STREQUAL "")
        set(path "$ENV{${var}}")
    endif()
    if(path STREQUAL "")
        foreach(candidate IN LISTS ARGN)
            if(EXISTS "${candidate}")
                set(path "${candidate}")
                break()
            endif()
        endforeach()
    endif()
    if(path STREQUAL "" OR NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
        message(FATAL_ERROR "${var}: font not found ('${path}'). "
            "Set -D${var}=/path/to/font.ttf or the ${var} environment variable, "
            "or use `nix develop .#web`.")
    endif()
    get_filename_component(path "${path}" ABSOLUTE)
    set(${var} "${path}" CACHE FILEPATH "Font preloaded into the web demos" FORCE)
endfunction()

set(celg_default_font "$ENV{CELG_DEFAULT_FONT}")
set(celg_default_sans "")
if(NOT celg_default_font STREQUAL "")
    get_filename_component(celg_default_dir "${celg_default_font}" DIRECTORY)
    set(celg_default_sans "${celg_default_dir}/DejaVuSans.ttf")
endif()
celg_resolve_web_font(CELG_WEB_MONO_FONT
    "${celg_default_font}" /usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf)
celg_resolve_web_font(CELG_WEB_PROP_FONT
    "${celg_default_sans}" /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf)

set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)

set(SDLTTF_SAMPLES OFF CACHE BOOL "" FORCE)
set(SDLTTF_INSTALL OFF CACHE BOOL "" FORCE)
set(SDLTTF_PLUTOSVG OFF CACHE BOOL "" FORCE)
set(SDLTTF_HARFBUZZ OFF CACHE BOOL "" FORCE)
# FreeType comes from the Emscripten port: despite the name, the official
# SDL3_ttf release tarball has no sources in external/, so VENDORED=ON cannot work.
set(SDLTTF_VENDORED OFF CACHE BOOL "" FORCE)
if(NOT TARGET Freetype::Freetype)
    add_library(Freetype::Freetype INTERFACE IMPORTED GLOBAL)
    target_compile_options(Freetype::Freetype INTERFACE -sUSE_FREETYPE=1)
    target_link_options(Freetype::Freetype INTERFACE -sUSE_FREETYPE=1)
endif()
# SDL3_ttf calls find_package(Freetype REQUIRED). The port's files only appear
# once emcc first uses it, so answer with a stub find module instead.
file(WRITE "${CMAKE_BINARY_DIR}/celg-find/FindFreetype.cmake"
    "set(Freetype_FOUND TRUE)\n")
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_BINARY_DIR}/celg-find")

# The project is strict C11, but SDL's Emscripten backend (EM_ASM) needs GNU C.
set(celg_saved_c_extensions "${CMAKE_C_EXTENSIONS}")
set(CMAKE_C_EXTENSIONS ON)

FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(SDL3_ttf
    URL https://github.com/libsdl-org/SDL_ttf/releases/download/release-3.2.2/SDL3_ttf-3.2.2.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(SDL3 SDL3_ttf)

set(CMAKE_C_EXTENSIONS "${celg_saved_c_extensions}")
