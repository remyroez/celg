#include "app.hpp"
#include "renderer.hpp"
#include "smoke.hpp"

#include <SDL3/SDL_main.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

using namespace cui;

struct Options {
    std::string font;
    std::string screenshot;
    bool bitmap = false;
    bool smoke = false;
    bool modal = false;
    bool cells = false;
};

constexpr const char *kUsage =
    "usage: celg_console_ui [--font PATH] [--bitmap] [--headless-smoke]\n"
    "                       [--screenshot FILE.bmp [--modal] [--cells]]\n";

constexpr int kWidth = static_cast<int>(kCellW) * kCols;
constexpr int kHeight = static_cast<int>(kCellH) * kRows;

std::optional<Options> parse(int argc, char **argv)
{
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const char *value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (arg == "--bitmap") {
            options.bitmap = true;
        } else if (arg == "--headless-smoke") {
            options.smoke = true;
        } else if (arg == "--modal") {
            options.modal = true;
        } else if (arg == "--cells") {
            options.cells = true;
        } else if (value != nullptr && arg == "--font") {
            options.font = argv[++i];
        } else if (value != nullptr && arg == "--screenshot") {
            options.screenshot = argv[++i];
        } else {
            return std::nullopt;
        }
    }
    return options;
}

int screenshot(const Options &options)
{
    SDL_Surface *surface = SDL_CreateSurface(kWidth, kHeight, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *sdl = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    const bool ttf_ready = TTF_Init();
    bool ok = false;
    if (sdl != nullptr) {
        Fonts fonts;
        if (ttf_ready) {
            fonts.load(options.font);
        }
        fonts.use_bitmap(options.bitmap);
        App app(fonts);
        if (options.cells) {
            app.run(Command::ToggleCells);
        }
        // Probe the shared cell so that the inspector has something to show.
        const celg_rect_f32 r = spans_of(app.grid(), app.find(key::kPairSecond)).front().pixel_rect;
        app.pointer_move(r.x + 0.5f, r.y + r.h / 2.0f);
        if (options.modal) {
            app.run(Command::ToggleModal);
        }
        Renderer renderer(sdl, fonts);
        renderer.draw(app);
        SDL_FlushRenderer(sdl);
        ok = SDL_SaveBMP(surface, options.screenshot.c_str());
        std::printf("font: %s\n", fonts.bitmap() ? "built-in bitmap" : fonts.path().c_str());
    }
    if (!ok) {
        std::fprintf(stderr, "screenshot failed: %s\n", SDL_GetError());
    }
    SDL_DestroyRenderer(sdl);
    SDL_DestroySurface(surface);
    if (ttf_ready) {
        TTF_Quit();
    }
    return ok ? 0 : 1;
}

// Returns false to quit.
bool handle_key(App &app, const SDL_KeyboardEvent &key)
{
    switch (key.key) {
    case SDLK_UP: case SDLK_W: case SDLK_K: app.move_focus(CELG_DIR_N); break;
    case SDLK_DOWN: case SDLK_S: case SDLK_J: app.move_focus(CELG_DIR_S); break;
    case SDLK_LEFT: case SDLK_A: case SDLK_H: app.move_focus(CELG_DIR_W); break;
    case SDLK_RIGHT: case SDLK_D: case SDLK_L: app.move_focus(CELG_DIR_E); break;
    default: break;
    }
    if (key.repeat) {
        return true;
    }
    switch (key.key) {
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: app.activate(); break;
    case SDLK_O: app.run(Command::ToggleCells); break;
    case SDLK_P: app.run(Command::TogglePolicy); break;
    case SDLK_V: app.run(Command::CycleAdvance); break;
    case SDLK_M: app.run(Command::ToggleModal); break;
    case SDLK_F: app.run(Command::ToggleFont); break;
    case SDLK_R: app.run(Command::Reset); break;
    case SDLK_ESCAPE: app.cancel(); break;
    case SDLK_Q: return false;
    default: break;
    }
    return true;
}

// Returns false to quit.
bool handle_event(App &app, SDL_Renderer *sdl, SDL_Event &event)
{
    SDL_ConvertEventToRenderCoordinates(sdl, &event);
    if (event.type == SDL_EVENT_QUIT) {
        return false;
    }
    if (event.type == SDL_EVENT_KEY_DOWN) {
        return handle_key(app, event.key);
    }
    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        app.pointer_move(event.motion.x, event.motion.y);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
               event.button.button == SDL_BUTTON_LEFT) {
        app.pointer_down(event.button.x, event.button.y);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP &&
               event.button.button == SDL_BUTTON_LEFT) {
        app.pointer_up();
    } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        app.pointer_up();
    }
    return true;
}

#ifdef __EMSCRIPTEN__

// Lives for as long as the page: the browser owns the main loop.
struct WebState {
    SDL_Renderer *sdl = nullptr;
    Fonts fonts;
    std::optional<App> app;
    std::optional<Renderer> renderer;
};

void frame_step(void *arg)
{
    WebState &state = *static_cast<WebState *>(arg);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        // There is nothing to quit to in a browser, so Q is ignored.
        static_cast<void>(handle_event(*state.app, state.sdl, event));
    }
    state.renderer->draw(*state.app);
    SDL_RenderPresent(state.sdl);
}

int play(const Options &options)
{
    // Take keys only while the canvas has focus, leaving the rest of the page usable.
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
    SDL_Window *window = nullptr;
    SDL_Renderer *sdl = nullptr;
    if (!SDL_Init(SDL_INIT_VIDEO) ||
        !SDL_CreateWindowAndRenderer("celg console UI", kWidth, kHeight, SDL_WINDOW_RESIZABLE,
                                     &window, &sdl) ||
        !SDL_SetRenderLogicalPresentation(sdl, kWidth, kHeight,
                                          SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    auto state = std::make_unique<WebState>();
    state->sdl = sdl;
    if (TTF_Init()) {
        state->fonts.load(options.font);
    }
    state->fonts.use_bitmap(options.bitmap);
    state->app.emplace(state->fonts);
    state->renderer.emplace(sdl, state->fonts);
    std::printf("font %s\n",
                state->fonts.has_ttf() ? state->fonts.path().c_str() : "built-in bitmap");
    emscripten_set_main_loop_arg(frame_step, state.release(), 0, true);
    return 0;
}

#else

int play(const Options &options)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *window = nullptr;
    SDL_Renderer *sdl = nullptr;
    int result = 1;
    const bool ttf_ready = TTF_Init();
    if (SDL_CreateWindowAndRenderer("celg console UI", kWidth, kHeight, SDL_WINDOW_RESIZABLE,
                                    &window, &sdl) &&
        SDL_SetRenderLogicalPresentation(sdl, kWidth, kHeight,
                                         SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        Fonts fonts;
        if (ttf_ready) {
            fonts.load(options.font);
        }
        fonts.use_bitmap(options.bitmap);
        App app(fonts);
        Renderer renderer(sdl, fonts);
        std::printf("font %s\n", fonts.has_ttf() ? fonts.path().c_str() : "built-in bitmap");
        std::fflush(stdout);
        result = 0;
        bool running = true;
        while (running) {
            renderer.draw(app);
            SDL_RenderPresent(sdl);
            SDL_Event event;
            if (!SDL_WaitEvent(&event)) {
                result = 1;
                break;
            }
            do {
                running = handle_event(app, sdl, event) && running;
            } while (SDL_PollEvent(&event));
        }
    }
    if (result != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
    }
    SDL_DestroyRenderer(sdl);
    SDL_DestroyWindow(window);
    if (ttf_ready) {
        TTF_Quit();
    }
    SDL_Quit();
    return result;
}

#endif

} // namespace

int main(int argc, char **argv)
{
    const std::optional<Options> options = parse(argc, argv);
    if (!options) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    if (options->smoke) {
        return cui::run_headless_smoke(options->font);
    }
    return options->screenshot.empty() ? play(*options) : screenshot(*options);
}
