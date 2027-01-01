// Proportional text metrics: SDL3_ttf fonts or the built-in bitmap atlas.
#pragma once

#include <SDL3_ttf/SDL_ttf.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace cui {

struct FontDeleter {
    void operator()(TTF_Font *f) const { TTF_CloseFont(f); }
};

// Needs no window or renderer. Destroy it before TTF_Quit.
class Fonts {
public:
    // Needs TTF_Init. Tries --font, the environment, then system fonts.
    bool load(const std::string &cli_path);
    [[nodiscard]] bool has_ttf() const { return !path_.empty(); }
    [[nodiscard]] const std::string &path() const { return path_; }

    void use_bitmap(bool bitmap) { bitmap_ = bitmap; }
    [[nodiscard]] bool bitmap() const { return bitmap_ || !has_ttf(); }

    // Null in bitmap mode.
    [[nodiscard]] TTF_Font *ttf(int size) const;
    [[nodiscard]] static float bitmap_scale(int size) { return static_cast<float>(size) / 10.0f; }
    [[nodiscard]] float width(std::string_view text, int size) const;
    [[nodiscard]] float height(int size) const;

private:
    std::string path_;
    bool bitmap_ = false;
    mutable std::map<int, std::unique_ptr<TTF_Font, FontDeleter>> sizes_;
};

} // namespace cui
