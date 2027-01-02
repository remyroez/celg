// SDL3 drawing of the celg grid, in the library's hit priority order.
#pragma once

#include "app.hpp"

#include <SDL3/SDL.h>

#include <map>
#include <memory>
#include <span>
#include <string>
#include <tuple>

namespace cui {

struct TextureDeleter {
    void operator()(SDL_Texture *t) const { SDL_DestroyTexture(t); }
};

// Draws through an SDL_Renderer it does not own. Destroy it before the renderer.
class Renderer {
public:
    Renderer(SDL_Renderer *sdl, const Fonts &fonts) : sdl_(sdl), fonts_(fonts) {}

    void draw(const App &app);

private:
    struct Text {
        std::unique_ptr<SDL_Texture, TextureDeleter> texture;
        float w = 0.0f;
        float h = 0.0f;
    };

    void fill(const SDL_FRect &rect, Rgb color, std::uint8_t alpha = 255);
    void outline(const SDL_FRect &rect, Rgb color, std::uint8_t alpha = 255);
    void draw_span(const CellData &data, const celg_span &span);
    void draw_text(std::string_view text, int size, Rgb color, float x, float y);
    void draw_cells(std::span<const celg_stack_entry> entries);

    SDL_Renderer *sdl_;
    const Fonts &fonts_;
    std::map<std::tuple<int, std::string>, Text> cache_;
};

} // namespace cui
