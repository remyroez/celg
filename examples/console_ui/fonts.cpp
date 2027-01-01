#include "fonts.hpp"

#include "bitmap_font.hpp"

#include <cmath>
#include <cstdlib>
#include <vector>

namespace cui {
namespace {

std::string env(const char *name)
{
    const char *value = std::getenv(name);
    return value != nullptr ? value : "";
}

} // namespace

bool Fonts::load(const std::string &cli_path)
{
    const std::string fallback = env("CELG_DEFAULT_FONT");
    std::string sibling;
    if (const auto slash = fallback.find_last_of("/\\"); slash != std::string::npos) {
        sibling = fallback.substr(0, slash + 1) + "DejaVuSans.ttf";
    }
    const std::vector<std::string> candidates{
        cli_path,
#ifdef __EMSCRIPTEN__
        "/fonts/DejaVuSans.ttf", // Preloaded into the virtual file system.
#endif
        env("CELG_PROPORTIONAL_FONT"),
        env("CELG_FONT_PATH"),
        sibling,
        fallback,
        "/System/Library/Fonts/Helvetica.ttc",
        "/System/Library/Fonts/Menlo.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
    };
    for (const std::string &candidate : candidates) {
        if (candidate.empty()) {
            continue;
        }
        std::unique_ptr<TTF_Font, FontDeleter> font(TTF_OpenFont(candidate.c_str(), 15.0f));
        if (font) {
            path_ = candidate;
            sizes_.clear();
            sizes_[15] = std::move(font);
            return true;
        }
        if (candidate == cli_path) {
            SDL_Log("cannot load font '%s': %s", candidate.c_str(), SDL_GetError());
        }
    }
    return false;
}

TTF_Font *Fonts::ttf(int size) const
{
    if (bitmap()) {
        return nullptr;
    }
    auto &slot = sizes_[size];
    if (!slot) {
        slot.reset(TTF_OpenFont(path_.c_str(), static_cast<float>(size)));
    }
    return slot.get();
}

float Fonts::width(std::string_view text, int size) const
{
    if (text.empty()) {
        return 0.0f; // SDL treats length 0 as NUL-terminated.
    }
    if (TTF_Font *font = ttf(size)) {
        int w = 0;
        int h = 0;
        if (TTF_GetStringSize(font, text.data(), text.size(), &w, &h)) {
            return static_cast<float>(w);
        }
    }
    float total = 0.0f;
    for (const char c : text) {
        total += static_cast<float>(glyph_for(c).width + 1) * bitmap_scale(size);
    }
    return total;
}

float Fonts::height(int size) const
{
    if (TTF_Font *font = ttf(size)) {
        return static_cast<float>(TTF_GetFontHeight(font));
    }
    return std::ceil(static_cast<float>(size) * 1.2f);
}

} // namespace cui
