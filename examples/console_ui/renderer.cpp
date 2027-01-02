#include "renderer.hpp"

#include "bitmap_font.hpp"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <span>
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

void Renderer::draw_cells(std::span<const celg_stack_entry> entries)
{
    for (const celg_stack_entry &entry : entries | std::views::reverse) {
        if (entry.kind != CELG_HIT_CHUNK) {
            continue;
        }
        const celg_rect_i32 &c = entry.span.cell_rect;
        const SDL_FRect cells{static_cast<float>(c.x) * kCellW, static_cast<float>(c.y) * kCellH,
                              static_cast<float>(c.w) * kCellW, static_cast<float>(c.h) * kCellH};
        fill(cells, {0, 220, 255}, 22);
        outline(cells, {0, 220, 255}, 170);
        const celg_rect_f32 &p = entry.span.pixel_rect;
        outline({p.x, p.y, p.w, p.h}, {255, 230, 60}, 210);
    }
}

void Renderer::draw(const App &app)
{
    const celg_grid *grid = app.grid();
    std::size_t total = 0;
    check(celg_grid_get_stack(grid, nullptr, 0, &total), "count stack");
    std::vector<celg_stack_entry> entries(total);
    check(celg_grid_get_stack(grid, entries.data(), entries.size(), nullptr), "get stack");
    const std::span<const celg_stack_entry> stack(entries);

    SDL_SetRenderDrawBlendMode(sdl_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(sdl_, 8, 8, 12, 255);
    SDL_RenderClear(sdl_);

    // The stack starts at the front, so draw it in reverse.
    bool dimmed = false;
    std::size_t front = stack.size(); // Entries drawn since the dimming, or all of them
    for (std::size_t i = stack.size(); i-- > 0;) {
        const celg_stack_entry &entry = stack[i];
        // The modal window is opaque: its background is the first thing it draws.
        if (!dimmed && celg_group_id_eq(entry.group, app.window(kModal))) {
            if (app.show_cells()) {
                draw_cells(stack.subspan(i + 1)); // Dimmed along with the windows below
            }
            fill({0.0f, 0.0f, kCellW * kCols, kCellH * kRows}, {0, 0, 0}, 140);
            dimmed = true;
            front = i + 1;
        }
        if (entry.kind == CELG_HIT_CHUNK) {
            if (const CellData *data = cell_data(grid, entry.chunk)) {
                draw_span(*data, entry.span);
            }
            continue;
        }
        celg_group_info info;
        check(celg_group_get_info(grid, entry.group, &info), "group info");
        const celg_rect_f32 &r = entry.span.pixel_rect;
        fill({r.x, r.y, r.w, r.h}, group_background(info.tag));
        outline({r.x, r.y, r.w, r.h}, {90, 100, 130});
    }
    if (app.show_cells()) {
        draw_cells(stack.first(front));
    }
}

} // namespace cui
