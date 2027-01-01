#include "renderer.hpp"
#include "smoke.hpp"
#include "ui.hpp"

#include <SDL3/SDL_main.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

#include <charconv>
#include <cstdio>
#include <ctime>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

using namespace rogue;

struct Options {
    std::uint64_t seed = 0;
    std::string font;
    std::string screenshot;
    std::string popup;
    bool bitmap = false;
    bool smoke = false;
};

constexpr const char *kUsage =
    "usage: celg_roguelike [--seed N] [--font PATH] [--bitmap] [--headless-smoke]\n"
    "                      [--screenshot FILE.bmp [--popup inventory|help]]\n";

std::optional<Options> parse(int argc, char **argv)
{
    Options options;
    options.seed = static_cast<std::uint64_t>(std::time(nullptr));
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const char *value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (arg == "--bitmap") {
            options.bitmap = true;
        } else if (arg == "--headless-smoke") {
            options.smoke = true;
        } else if (value == nullptr) {
            return std::nullopt;
        } else if (arg == "--font") {
            options.font = argv[++i];
        } else if (arg == "--screenshot") {
            options.screenshot = argv[++i];
        } else if (arg == "--popup") {
            options.popup = argv[++i];
        } else if (arg == "--seed") {
            const std::string_view text = argv[++i];
            const char *end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, options.seed);
            if (result.ec != std::errc{} || result.ptr != end) {
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }
    }
    return options;
}

int screenshot(const Options &options)
{
    SDL_Surface *surface = SDL_CreateSurface(
        static_cast<int>(kCellW) * kGridCols, static_cast<int>(kCellH) * kGridRows,
        SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *sdl = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    bool ok = false;
    if (sdl != nullptr && TTF_Init()) {
        {
            Renderer renderer(sdl);
            if (renderer.create_bitmap_atlas()) {
                const bool ttf = renderer.load_ttf(options.font);
                Ui ui(options.seed, ttf, options.bitmap ? FontMode::Bitmap : FontMode::Ttf);
                if (options.popup == "inventory") {
                    ui.handle(Input::ToggleInventory);
                } else if (options.popup == "help") {
                    ui.handle(Input::ToggleHelp);
                }
                renderer.draw(ui.grid(), ui.font_mode());
                SDL_FlushRenderer(sdl);
                ok = SDL_SaveBMP(surface, options.screenshot.c_str());
            }
        }
        TTF_Quit();
    }
    if (!ok) {
        std::fprintf(stderr, "screenshot failed: %s\n", SDL_GetError());
    }
    SDL_DestroyRenderer(sdl);
    SDL_DestroySurface(surface);
    return ok ? 0 : 1;
}

// Returns false to quit.
bool handle_key(Ui &ui, const SDL_KeyboardEvent &key)
{
    const bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
    const auto move = [&](celg_dir dir) { ui.handle(Input::Move, dir); };
    // Shift+W and Shift+H are Wait and Help; unshifted they move.
    if (shift && key.key == SDLK_W) {
        ui.handle(Input::Wait);
        return true;
    }
    if ((shift && (key.key == SDLK_H || key.key == SDLK_SLASH)) || key.key == SDLK_F1 ||
        key.key == SDLK_QUESTION) {
        ui.handle(Input::ToggleHelp);
        return true;
    }
    switch (key.key) {
    case SDLK_UP: case SDLK_W: case SDLK_K: case SDLK_KP_8: move(CELG_DIR_N); break;
    case SDLK_DOWN: case SDLK_S: case SDLK_J: case SDLK_KP_2: move(CELG_DIR_S); break;
    case SDLK_LEFT: case SDLK_A: case SDLK_H: case SDLK_KP_4: move(CELG_DIR_W); break;
    case SDLK_RIGHT: case SDLK_D: case SDLK_L: case SDLK_KP_6: move(CELG_DIR_E); break;
    case SDLK_Y: case SDLK_KP_7: move(CELG_DIR_NW); break;
    case SDLK_U: case SDLK_KP_9: move(CELG_DIR_NE); break;
    case SDLK_B: case SDLK_KP_1: move(CELG_DIR_SW); break;
    case SDLK_N: case SDLK_KP_3: move(CELG_DIR_SE); break;
    case SDLK_PERIOD: case SDLK_KP_5: ui.handle(Input::Wait); break;
    case SDLK_I: ui.handle(Input::ToggleInventory); break;
    case SDLK_F: ui.handle(Input::ToggleFont); break;
    case SDLK_R: ui.handle(Input::Restart); break;
    case SDLK_ESCAPE: ui.handle(Input::Cancel); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: ui.handle(Input::Activate); break;
    case SDLK_Q: return false;
    default: break;
    }
    return true;
}

// Returns false to quit.
bool handle_event(Ui &ui, SDL_Renderer *sdl, SDL_Event &event)
{
    SDL_ConvertEventToRenderCoordinates(sdl, &event);
    if (event.type == SDL_EVENT_QUIT) {
        return false;
    }
    if (event.type == SDL_EVENT_KEY_DOWN) {
        return handle_key(ui, event.key);
    }
    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        ui.hover(event.motion.x, event.motion.y);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
               event.button.button == SDL_BUTTON_LEFT) {
        ui.click(event.button.x, event.button.y);
    } else if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        ui.hover(-1.0f, -1.0f);
    }
    return true;
}

#ifdef __EMSCRIPTEN__

// Lives for as long as the page: the browser owns the main loop.
struct WebState {
    explicit WebState(SDL_Renderer *renderer_sdl) : sdl(renderer_sdl), renderer(renderer_sdl) {}

    SDL_Renderer *sdl;
    Renderer renderer;
    std::optional<Ui> ui;
};

void frame_step(void *arg)
{
    WebState &state = *static_cast<WebState *>(arg);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        // There is nothing to quit to in a browser, so Q is ignored.
        static_cast<void>(handle_event(*state.ui, state.sdl, event));
    }
    state.renderer.draw(state.ui->grid(), state.ui->font_mode());
    SDL_RenderPresent(state.sdl);
}

int play(const Options &options)
{
    // Take keys only while the canvas has focus, leaving the rest of the page usable.
    SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
    const int width = static_cast<int>(kCellW) * kGridCols;
    const int height = static_cast<int>(kCellH) * kGridRows;
    SDL_Window *window = nullptr;
    SDL_Renderer *sdl = nullptr;
    if (!SDL_Init(SDL_INIT_VIDEO) ||
        !SDL_CreateWindowAndRenderer("celg roguelike", width, height, SDL_WINDOW_RESIZABLE,
                                     &window, &sdl) ||
        !SDL_SetRenderLogicalPresentation(sdl, width, height,
                                          SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    auto state = std::make_unique<WebState>(sdl);
    if (!state->renderer.create_bitmap_atlas()) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    const bool ttf = TTF_Init() && state->renderer.load_ttf(options.font);
    state->ui.emplace(options.seed, ttf, options.bitmap ? FontMode::Bitmap : FontMode::Ttf);
    std::printf("seed %llu, font %s\n", static_cast<unsigned long long>(options.seed),
                ttf ? state->renderer.ttf_path().c_str() : "built-in bitmap");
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
    const int width = static_cast<int>(kCellW) * kGridCols;
    const int height = static_cast<int>(kCellH) * kGridRows;
    SDL_Window *window = nullptr;
    SDL_Renderer *sdl = nullptr;
    int result = 1;
    const bool ttf_ready = TTF_Init();
    if (SDL_CreateWindowAndRenderer("celg roguelike", width, height, SDL_WINDOW_RESIZABLE,
                                    &window, &sdl) &&
        SDL_SetRenderLogicalPresentation(sdl, width, height,
                                         SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        Renderer renderer(sdl);
        if (renderer.create_bitmap_atlas()) {
            const bool ttf = ttf_ready && renderer.load_ttf(options.font);
            Ui ui(options.seed, ttf, options.bitmap ? FontMode::Bitmap : FontMode::Ttf);
            std::printf("seed %llu, font %s\n", static_cast<unsigned long long>(options.seed),
                        ttf ? renderer.ttf_path().c_str() : "built-in bitmap");
            std::fflush(stdout);
            result = 0;
            bool running = true;
            while (running) {
                renderer.draw(ui.grid(), ui.font_mode());
                SDL_RenderPresent(sdl);
                SDL_Event event;
                if (!SDL_WaitEvent(&event)) {
                    result = 1;
                    break;
                }
                do {
                    running = handle_event(ui, sdl, event) && running;
                } while (SDL_PollEvent(&event));
            }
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
        return rogue::run_headless_smoke();
    }
    return options->screenshot.empty() ? play(*options) : screenshot(*options);
}
