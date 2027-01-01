#include "renderer.hpp"

#include "bitmap_font.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <tuple>
#include <vector>

namespace rogue {
namespace {

static_assert(kGlyphCount == 95);

// Backgrounds come from the group's tag; celg itself stores no visuals.
Rgb group_background(std::uint64_t tag)
{
    switch (static_cast<GroupTag>(tag)) {
    case GroupTag::Map: return {0, 0, 0};
    case GroupTag::Sidebar: return {22, 22, 32};
    case GroupTag::Log: return {14, 14, 18};
    case GroupTag::Popup: return {36, 36, 62};
    }
    return {0, 0, 0};
}

Rgb brighten(Rgb c, int amount)
{
    const auto add = [amount](std::uint8_t v) {
        return static_cast<std::uint8_t>(std::min(255, v + amount));
    };
    return {add(c.r), add(c.g), add(c.b)};
}

struct DrawItem {
    std::int32_t layer = 0;
    std::uint64_t container_seq = 0;
    bool is_chunk = false;
    std::uint64_t chunk_seq = 0;
    celg_chunk_id chunk{};
    SDL_FRect background{};
    Rgb color;

    [[nodiscard]] auto key() const
    {
        return std::tie(layer, container_seq, is_chunk, chunk_seq);
    }
};

} // namespace

bool Renderer::create_bitmap_atlas()
{
    constexpr int width = kGlyphCount * 8;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * kGlyphRows * 4), 0);
    for (int g = 0; g < kGlyphCount; ++g) {
        const Glyph &glyph = glyph_for(static_cast<char>(kFirstGlyph + g));
        for (int row = 0; row < kGlyphRows; ++row) {
            for (int col = 0; col < 5; ++col) {
                if ((glyph[static_cast<std::size_t>(row)] >> (4 - col)) & 1) {
                    const auto at = static_cast<std::size_t>((row * width + g * 8 + col) * 4);
                    std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(at), 4,
                                std::uint8_t{255});
                }
            }
        }
    }
    atlas_.reset(SDL_CreateTexture(sdl_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width,
                                   kGlyphRows));
    return atlas_ && SDL_UpdateTexture(atlas_.get(), nullptr, pixels.data(), width * 4) &&
           SDL_SetTextureBlendMode(atlas_.get(), SDL_BLENDMODE_BLEND) &&
           SDL_SetTextureScaleMode(atlas_.get(), SDL_SCALEMODE_NEAREST);
}

bool Renderer::try_ttf(const char *path)
{
    // Largest size whose monospace cell fits ours.
    std::unique_ptr<TTF_Font, SdlDeleter> font(TTF_OpenFont(path, 20.0f));
    if (!font) {
        return false;
    }
    for (float size = 20.0f; size > 8.0f; size -= 1.0f) {
        int advance = 0;
        if (TTF_SetFontSize(font.get(), size) &&
            TTF_GetGlyphMetrics(font.get(), 'M', nullptr, nullptr, nullptr, nullptr, &advance) &&
            static_cast<float>(advance) <= kCellW &&
            static_cast<float>(TTF_GetFontHeight(font.get())) <= kCellH) {
            break;
        }
    }

    std::array<TtfGlyph, 95> glyphs;
    const SDL_Color white{255, 255, 255, 255};
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        const auto code = static_cast<std::uint32_t>(kFirstGlyph) + static_cast<std::uint32_t>(i);
        SDL_Surface *surface = TTF_RenderGlyph_Blended(font.get(), code, white);
        if (surface == nullptr) {
            return false;
        }
        glyphs[i].texture.reset(SDL_CreateTextureFromSurface(sdl_, surface));
        glyphs[i].w = static_cast<float>(surface->w);
        glyphs[i].h = static_cast<float>(surface->h);
        SDL_DestroySurface(surface);
        if (!glyphs[i].texture) {
            return false;
        }
    }
    ttf_glyphs_ = std::move(glyphs);
    ttf_path_ = path;
    return true;
}

bool Renderer::load_ttf(const std::string &cli_path)
{
    const char *candidates[] = {
        cli_path.empty() ? nullptr : cli_path.c_str(),
#ifdef __EMSCRIPTEN__
        "/fonts/DejaVuSansMono.ttf", // Preloaded into the virtual file system.
#endif
        std::getenv("CELG_FONT_PATH"),
        std::getenv("CELG_DEFAULT_FONT"),
        "/System/Library/Fonts/Menlo.ttc",
        "/System/Library/Fonts/Monaco.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/dejavu-sans-mono-fonts/DejaVuSansMono.ttf",
        "C:\\Windows\\Fonts\\consola.ttf",
    };
    for (const char *path : candidates) {
        if (path == nullptr || *path == '\0') {
            continue;
        }
        if (try_ttf(path)) {
            return true;
        }
        if (cli_path == path) {
            SDL_Log("cannot load font '%s': %s", path, SDL_GetError());
        }
    }
    return false;
}

void Renderer::fill(const SDL_FRect &rect, Rgb color)
{
    SDL_SetRenderDrawColor(sdl_, color.r, color.g, color.b, 255);
    SDL_RenderFillRect(sdl_, &rect);
}

void Renderer::draw_glyph(char c, float x, float y, float scale, Rgb color, FontMode mode)
{
    if (c == ' ') {
        return;
    }
    const int index = (c < kFirstGlyph || c > kLastGlyph) ? '?' - kFirstGlyph : c - kFirstGlyph;
    if (mode == FontMode::Ttf && has_ttf()) {
        const TtfGlyph &glyph = ttf_glyphs_[static_cast<std::size_t>(index)];
        const SDL_FRect dst{x + (kCellW - glyph.w) * scale / 2.0f,
                            y + (kCellH - glyph.h) * scale / 2.0f, glyph.w * scale,
                            glyph.h * scale};
        SDL_SetTextureColorMod(glyph.texture.get(), color.r, color.g, color.b);
        SDL_RenderTexture(sdl_, glyph.texture.get(), nullptr, &dst);
        return;
    }
    // Integer 2x scale of the 6x8 glyph area, centred vertically in the cell.
    const SDL_FRect src{static_cast<float>(index * 8), 0.0f, static_cast<float>(kGlyphColumns),
                        static_cast<float>(kGlyphRows)};
    const SDL_FRect dst{x, y + 4.0f * scale, kCellW * scale, 16.0f * scale};
    SDL_SetTextureColorMod(atlas_.get(), color.r, color.g, color.b);
    SDL_RenderTexture(sdl_, atlas_.get(), &src, &dst);
}

void Renderer::draw_chunk(const celg_grid *grid, celg_chunk_id id, FontMode mode)
{
    std::size_t size = 0;
    const void *bytes = celg_chunk_user_data(grid, id, &size);
    if (size != sizeof(CellData)) {
        return;
    }
    const CellData &cell = *static_cast<const CellData *>(bytes);

    Rgb fg = cell.fg;
    Rgb bg = cell.bg;
    if ((cell.flags & kFlagSelected) != 0) {
        bg = {230, 200, 90};
        fg = {20, 20, 20};
    }
    const bool hovered = (cell.flags & kFlagHover) != 0;

    std::size_t total = 0;
    check(celg_chunk_get_spans(grid, id, nullptr, 0, &total), "count spans");
    std::vector<celg_span> spans(total);
    check(celg_chunk_get_spans(grid, id, spans.data(), spans.size(), nullptr), "get spans");

    const std::string_view text(cell.text);
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const celg_span &span = spans[i];
        // A hovered chunk glows softly, the span under the mouse strongly.
        Rgb span_bg = bg;
        if (hovered) {
            const bool exact =
                spans.size() == 1 || static_cast<std::int32_t>(i) == cell.hover_span;
            span_bg = brighten(bg, exact ? 60 : 24);
        }
        const celg_rect_f32 &r = span.pixel_rect;
        fill({r.x, r.y, r.w, r.h}, span_bg);
        // Two-row spans hold double-size characters.
        const std::int32_t scale = span.cell_rect.h;
        const std::size_t begin = std::min(span.elem_offset, text.size());
        const std::string_view slice = text.substr(begin, span.elem_length);
        for (std::size_t n = 0; n < slice.size(); ++n) {
            const std::int32_t col = static_cast<std::int32_t>(n) * scale;
            if (col + scale > span.cell_rect.w) {
                break; // Only a swallowed space can be left over.
            }
            const float x = r.x + static_cast<float>(col) * kCellW;
            const auto glyph_scale = static_cast<float>(scale);
            draw_glyph(slice[n], x, r.y, glyph_scale, fg, mode);
            if ((cell.flags & kFlagBold) != 0) {
                draw_glyph(slice[n], x + glyph_scale, r.y, glyph_scale, fg, mode);
            }
        }
    }
}

void Renderer::draw(const celg_grid *grid, FontMode mode)
{
    std::vector<DrawItem> items;

    std::vector<celg_group_id> groups(celg_grid_group_count(grid));
    check(celg_grid_get_groups(grid, groups.data(), groups.size(), nullptr), "get groups");
    celg_grid_metrics metrics;
    check(celg_grid_get_metrics(grid, &metrics), "metrics");
    for (const celg_group_id id : groups) {
        celg_group_info info;
        check(celg_group_get_info(grid, id, &info), "group info");
        if (!info.visible || !info.opaque) {
            continue;
        }
        const celg_rect_i32 &b = info.effective_bounds;
        DrawItem item;
        item.layer = info.layer;
        item.container_seq = info.order_seq;
        item.background = {static_cast<float>(b.x) * metrics.cell_w,
                           static_cast<float>(b.y) * metrics.cell_h,
                           static_cast<float>(b.w) * metrics.cell_w,
                           static_cast<float>(b.h) * metrics.cell_h};
        item.color = group_background(info.tag);
        items.push_back(item);
    }

    for (const celg_chunk_id id : all_chunks(grid)) {
        celg_chunk_info info;
        check(celg_chunk_get_info(grid, id, &info), "chunk info");
        DrawItem item;
        item.is_chunk = true;
        item.chunk = id;
        item.chunk_seq = info.order_seq;
        item.container_seq = info.order_seq;
        bool visible = info.visible;
        if (!celg_group_id_is_none(info.group)) {
            celg_group_info group;
            check(celg_group_get_info(grid, info.group, &group), "group info");
            item.layer = group.layer;
            item.container_seq = group.order_seq;
            visible = visible && group.visible;
        }
        if (visible) {
            items.push_back(item);
        }
    }

    std::ranges::sort(items, [](const DrawItem &a, const DrawItem &b) { return a.key() < b.key(); });

    SDL_SetRenderDrawColor(sdl_, 0, 0, 0, 255);
    SDL_RenderClear(sdl_);
    for (const DrawItem &item : items) {
        if (item.is_chunk) {
            draw_chunk(grid, item.chunk, mode);
        } else {
            fill(item.background, item.color);
        }
    }
}

} // namespace rogue
