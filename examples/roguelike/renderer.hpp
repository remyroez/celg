// SDL3 drawing of a celg grid, with a TrueType or built-in bitmap font.
#pragma once

#include "ui.hpp"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <array>
#include <memory>
#include <string>

namespace rogue {

struct SdlDeleter {
    void operator()(SDL_Texture *t) const { SDL_DestroyTexture(t); }
    void operator()(TTF_Font *f) const { TTF_CloseFont(f); }
};

using Texture = std::unique_ptr<SDL_Texture, SdlDeleter>;

// Draws through an SDL_Renderer it does not own. Destroy it before the renderer.
class Renderer {
public:
    explicit Renderer(SDL_Renderer *sdl) : sdl_(sdl) {}

    bool create_bitmap_atlas();
    // Needs TTF_Init. Tries --font, the environment, then system fonts.
    bool load_ttf(const std::string &cli_path);
    [[nodiscard]] bool has_ttf() const { return ttf_glyphs_[0].texture != nullptr; }
    [[nodiscard]] const std::string &ttf_path() const { return ttf_path_; }

    void draw(const celg_grid *grid, FontMode mode);

private:
    struct TtfGlyph {
        Texture texture;
        float w = 0.0f;
        float h = 0.0f;
    };

    bool try_ttf(const char *path);
    void fill(const SDL_FRect &rect, Rgb color);
    void draw_span(const celg_grid *grid, const celg_stack_entry &entry, FontMode mode);
    void draw_glyph(char c, float x, float y, float scale, Rgb color, FontMode mode);

    SDL_Renderer *sdl_;
    Texture atlas_;
    std::array<TtfGlyph, 95> ttf_glyphs_;
    std::string ttf_path_;
};

} // namespace rogue
