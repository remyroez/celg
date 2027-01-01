#include "renderer.hpp"

#include "bitmap_font.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace cui {
namespace {

// Backgrounds come from the group's tag; celg itself stores no visuals.
Rgb group_background(std::uint64_t tag)
{
    switch (static_cast<GroupTag>(tag)) {
    case GroupTag::Toolbar: return {24, 28, 42};
    case GroupTag::Console: return {16, 20, 28};
    case GroupTag::Lab: return {28, 22, 34};
    case GroupTag::Inspector: return {18, 30, 28};
    case GroupTag::Modal: return {48, 34, 40};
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

// Ascending key order is back to front: the mirror image of docs/spec.md 7.2.
struct DrawItem {
    std::int32_t layer = 0;
    std::uint64_t container = 0;
    bool is_chunk = false;
    std::int32_t z = 0;
    std::uint64_t chunk_order = 0;
    std::uint32_t index = 0;
    std::size_t span_order = 0;

    celg_chunk_id chunk{};
    celg_span span{};
    SDL_FRect area{};
    Rgb color;

    [[nodiscard]] auto key() const
    {
        return std::tie(layer, container, is_chunk, z, chunk_order, index, span_order);
    }
};

std::uint64_t ordered(std::uint64_t value, bool earlier_wins)
{
    return earlier_wins ? std::numeric_limits<std::uint64_t>::max() - value : value;
}

} // namespace

void Renderer::fill(const SDL_FRect &rect, Rgb color, std::uint8_t alpha)
{
    SDL_SetRenderDrawColor(sdl_, color.r, color.g, color.b, alpha);
    SDL_RenderFillRect(sdl_, &rect);
}

void Renderer::outline(const SDL_FRect &rect, Rgb color, std::uint8_t alpha)
{
    SDL_SetRenderDrawColor(sdl_, color.r, color.g, color.b, alpha);
    SDL_RenderRect(sdl_, &rect);
}

void Renderer::draw_text(std::string_view text, int size, Rgb color, float x, float y)
{
    if (text.empty()) {
        return;
    }
    if (TTF_Font *font = fonts_.ttf(size)) {
        const std::tuple<int, std::string> id{size, std::string(text)};
        auto found = cache_.find(id);
        if (found == cache_.end()) {
            if (cache_.size() > 512) {
                cache_.clear(); // The inspector produces new strings all the time.
            }
            const SDL_Color white{255, 255, 255, 255};
            SDL_Surface *surface = TTF_RenderText_Blended(font, text.data(), text.size(), white);
            if (surface == nullptr) {
                return;
            }
            Text entry;
            entry.texture.reset(SDL_CreateTextureFromSurface(sdl_, surface));
            entry.w = static_cast<float>(surface->w);
            entry.h = static_cast<float>(surface->h);
            SDL_DestroySurface(surface);
            if (!entry.texture) {
                return;
            }
            found = cache_.emplace(id, std::move(entry)).first;
        }
        const Text &entry = found->second;
        const SDL_FRect dst{x, y, entry.w, entry.h};
        SDL_SetTextureColorMod(entry.texture.get(), color.r, color.g, color.b);
        SDL_RenderTexture(sdl_, entry.texture.get(), nullptr, &dst);
        return;
    }
    const float scale = Fonts::bitmap_scale(size);
    for (const char c : text) {
        const Glyph &glyph = glyph_for(c);
        for (int row = 0; row < kBitmapRows; ++row) {
            for (int col = 0; col < glyph.width; ++col) {
                if ((glyph.rows[static_cast<std::size_t>(row)] >> (glyph.width - 1 - col)) & 1) {
                    // Snap both edges so that fractional scales leave no gaps.
                    const float x0 = std::floor(x + static_cast<float>(col) * scale);
                    const float x1 = std::floor(x + static_cast<float>(col + 1) * scale);
                    const float y0 = std::floor(y + static_cast<float>(row + 1) * scale);
                    const float y1 = std::floor(y + static_cast<float>(row + 2) * scale);
                    fill({x0, y0, x1 - x0, y1 - y0}, color);
                }
            }
        }
        x += static_cast<float>(glyph.width + 1) * scale;
    }
}

void Renderer::draw_span(const CellData &data, const celg_span &span)
{
    const celg_rect_f32 &p = span.pixel_rect;
    const SDL_FRect rect{p.x, p.y, p.w, p.h};
    const bool hovered = (data.flags & kFlagHover) != 0;
    if (data.fill) {
        fill(rect, hovered ? brighten(data.bg, 40) : data.bg);
    } else if (hovered) {
        fill(rect, {255, 255, 255}, 36);
    }

    const std::string_view all(data.text);
    const std::string_view text =
        all.substr(std::min(span.elem_offset, all.size()), span.elem_length);
    float x = p.x + data.pad;
    float y = p.y;
    const float height = fonts_.height(data.size);
    if ((data.flags & kFlagCenter) != 0) {
        x = p.x + std::max(0.0f, std::floor((p.w - fonts_.width(text, data.size)) / 2.0f));
        y = p.y + std::floor((p.h - height) / 2.0f);
    } else if (data.fill && data.pad == 0.0f && p.w > 2.0f * kCellW) {
        x = p.x + 4.0f; // Title bars and lab boxes
        y = (data.flags & kFlagBottom) != 0 ? p.y + p.h - height - 2.0f : p.y + 2.0f;
    }
    const SDL_Rect clip{static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y)),
                        static_cast<int>(std::ceil(p.w)), static_cast<int>(std::ceil(p.h))};
    SDL_SetRenderClipRect(sdl_, &clip);
    draw_text(text, data.size, data.fg, x, y);
    SDL_SetRenderClipRect(sdl_, nullptr);

    if ((data.flags & kFlagFocus) != 0) {
        outline(rect, {255, 255, 255});
        if (p.w > 6.0f) {
            outline({p.x + 1.0f, p.y + 1.0f, p.w - 2.0f, p.h - 2.0f}, {255, 230, 90});
        }
    }
}

void Renderer::draw_cells(const App &app, bool modal_window)
{
    const celg_grid *grid = app.grid();
    for (const celg_chunk_id id : all_chunks(grid)) {
        celg_chunk_info info;
        check(celg_chunk_get_info(grid, id, &info), "chunk info");
        celg_group_info group;
        check(celg_group_get_info(grid, info.group, &group), "group info");
        if (!info.visible || !group.visible ||
            celg_group_id_eq(info.group, app.window(kModal)) != modal_window) {
            continue;
        }
        for (const celg_span &span : spans_of(grid, id)) {
            const celg_rect_i32 &c = span.cell_rect;
            const SDL_FRect cells{static_cast<float>(c.x) * kCellW,
                                  static_cast<float>(c.y) * kCellH,
                                  static_cast<float>(c.w) * kCellW,
                                  static_cast<float>(c.h) * kCellH};
            fill(cells, {0, 220, 255}, 22);
            outline(cells, {0, 220, 255}, 170);
            const celg_rect_f32 &p = span.pixel_rect;
            outline({p.x, p.y, p.w, p.h}, {255, 230, 60}, 210);
        }
    }
}

void Renderer::draw(const App &app)
{
    const celg_grid *grid = app.grid();
    celg_overlap_policy grid_policy;
    check(celg_grid_get_overlap_policy(grid, &grid_policy), "grid policy");
    const bool grid_earlier = grid_policy == CELG_OVERLAP_EARLIER_WINS;

    std::vector<DrawItem> items;
    std::vector<celg_group_id> groups(celg_grid_group_count(grid));
    check(celg_grid_get_groups(grid, groups.data(), groups.size(), nullptr), "get groups");
    for (const celg_group_id id : groups) {
        celg_group_info info;
        check(celg_group_get_info(grid, id, &info), "group info");
        if (!info.visible || !info.opaque) {
            continue;
        }
        const celg_rect_i32 &b = info.effective_bounds;
        DrawItem item;
        item.layer = info.layer;
        item.container = ordered(info.order_seq, grid_earlier);
        item.area = {static_cast<float>(b.x) * kCellW, static_cast<float>(b.y) * kCellH,
                     static_cast<float>(b.w) * kCellW, static_cast<float>(b.h) * kCellH};
        item.color = group_background(info.tag);
        items.push_back(item);
    }

    for (const celg_chunk_id id : all_chunks(grid)) {
        celg_chunk_info info;
        check(celg_chunk_get_info(grid, id, &info), "chunk info");
        DrawItem item;
        item.is_chunk = true;
        item.chunk = id;
        item.index = id.index;
        item.container = ordered(info.order_seq, grid_earlier);
        bool earlier = grid_earlier;
        if (!celg_group_id_is_none(info.group)) {
            celg_group_info group;
            check(celg_group_get_info(grid, info.group, &group), "group info");
            if (!group.visible) {
                continue;
            }
            item.layer = group.layer;
            item.container = ordered(group.order_seq, grid_earlier);
            item.z = info.z_order;
            if (group.overlap_policy != CELG_GROUP_OVERLAP_INHERIT) {
                earlier = group.overlap_policy == CELG_GROUP_OVERLAP_EARLIER_WINS;
            }
        }
        if (!info.visible) {
            continue;
        }
        item.chunk_order = ordered(info.order_seq, earlier);
        const std::vector<celg_span> spans = spans_of(grid, id);
        for (std::size_t i = 0; i < spans.size(); ++i) {
            item.span = spans[i];
            item.span_order = earlier ? spans.size() - 1 - i : i;
            items.push_back(item);
        }
    }

    std::ranges::sort(items, [](const DrawItem &a, const DrawItem &b) { return a.key() < b.key(); });

    SDL_SetRenderDrawBlendMode(sdl_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(sdl_, 8, 8, 12, 255);
    SDL_RenderClear(sdl_);

    celg_group_info modal;
    check(celg_group_get_info(grid, app.window(kModal), &modal), "modal info");
    bool dimmed = false;
    for (const DrawItem &item : items) {
        if (modal.visible && !dimmed && item.layer >= modal.layer) {
            if (app.show_cells()) {
                draw_cells(app, false); // Dimmed along with the windows below
            }
            fill({0.0f, 0.0f, kCellW * kCols, kCellH * kRows}, {0, 0, 0}, 140);
            dimmed = true;
        }
        if (!item.is_chunk) {
            fill(item.area, item.color);
            outline(item.area, {90, 100, 130});
        } else if (const CellData *data = cell_data(grid, item.chunk)) {
            draw_span(*data, item.span);
        }
    }
    if (app.show_cells()) {
        draw_cells(app, dimmed);
    }
}

} // namespace cui
