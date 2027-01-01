// UI state and celg layout. All visuals travel to the renderer as chunk user
// data; nothing here depends on SDL.
#pragma once

#include "game.hpp"

#include <celg/celg.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rogue {

inline constexpr int kGridCols = 80;
inline constexpr int kGridRows = 30;
inline constexpr float kCellW = 12.0f;
inline constexpr float kCellH = 24.0f;
inline constexpr std::size_t kTextCapacity = 160;

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

enum class CellKind : std::uint8_t { Decoration, MapTile, Label, Button, MenuItem, LogLine };
enum class Command : std::uint8_t {
    None, UseItem, Inventory, Wait, Font, Help, Restart, Close
};

inline constexpr std::uint8_t kFlagBold = 1u;
inline constexpr std::uint8_t kFlagSelected = 2u;
inline constexpr std::uint8_t kFlagHover = 4u;

// The opaque user_data of every chunk.
struct CellData {
    CellKind kind = CellKind::Decoration;
    Command command = Command::None;
    std::uint8_t flags = 0;
    std::int32_t arg = -1; // Inventory index for UseItem.
    std::int32_t focus_index = -1; // Position within the open popup.
    std::int32_t hover_span = -1; // Span under the mouse while kFlagHover is set.
    Rgb fg;
    Rgb bg;
    // The elements of a chunk: spans index into this.
    char text[kTextCapacity + 1] = {};
};

// How many of `rest`'s characters go on a row with `cols` free cells out of
// `row_cols`. Breaks after a space; splits a word only if no row can hold it.
std::size_t wrap_take(std::string_view rest, int cols, int row_cols);

struct WrapContext {
    int row_cols = 1;
    bool fill_row = false; // Spans cover all free cells, not just the text.
};

// celg_measure_fn for CellData::text; `ctx` is a WrapContext.
celg_status measure_words(const void *user_data, std::size_t user_data_size,
                          std::size_t elem_offset, std::size_t elem_count,
                          float available_width_px, celg_measure_result *out_result, void *ctx);

// Stored in celg_group_desc::tag; the renderer derives backgrounds from it.
enum class GroupTag : std::uint64_t { Map = 1, Sidebar = 2, Log = 3, Popup = 4 };

enum class Popup : std::uint8_t { None, Inventory, Help, GameOver };
enum class FontMode : std::uint8_t { Ttf, Bitmap };

enum class Input : std::uint8_t {
    Move, Wait, ToggleInventory, ToggleHelp, ToggleFont, Restart, Cancel, Activate
};

struct GridDeleter {
    void operator()(celg_grid *grid) const { celg_grid_destroy(grid); }
};

class Ui {
public:
    Ui(std::uint64_t seed, bool ttf_available, FontMode font);

    // `dir` is only read for Input::Move.
    void handle(Input input, celg_dir dir = CELG_DIR_N);
    void click(float px, float py);
    // Returns true when the hovered cell changed.
    bool hover(float px, float py);
    // Rebuilds the layout; call after changing `game` directly.
    void rebuild();

    [[nodiscard]] const celg_grid *grid() const { return grid_.get(); }
    [[nodiscard]] Popup popup() const { return popup_; }
    [[nodiscard]] FontMode font_mode() const { return font_; }
    [[nodiscard]] celg_group_id map_group() const { return map_group_; }
    [[nodiscard]] celg_group_id popup_group() const { return popup_group_; }
    [[nodiscard]] int focus() const { return focus_; }
    // Span of the focused item that keyboard navigation landed on.
    [[nodiscard]] std::size_t focus_span() const { return focus_span_; }
    [[nodiscard]] celg_group_id log_group() const { return log_group_; }
    [[nodiscard]] celg_chunk_id heading() const { return heading_; }
    // First row below the heading, as the cursor computed it.
    [[nodiscard]] int heading_next_row() const { return heading_next_row_; }
    [[nodiscard]] const std::string &span_info() const { return span_info_; }
    // Interactive popup entries, top to bottom.
    [[nodiscard]] const std::vector<celg_chunk_id> &popup_items() const { return popup_items_; }
    // Chunk of the first sidebar button or popup item with this command.
    [[nodiscard]] celg_chunk_id find_command(Command command) const;
    [[nodiscard]] const CellData *data(celg_chunk_id id) const;

    Game game;

private:
    celg_group_id add_group(celg_rect_i32 bounds, GroupTag tag, int layer,
                            celg_wrap_mode wrap = CELG_WRAP_NONE);
    celg_chunk_id add(celg_group_id group, celg_rect_i32 rect, const CellData &data,
                      bool interactive);
    celg_chunk_id put_wrapped(celg_cursor &cursor, celg_group_id group, const CellData &data,
                              WrapContext context);
    void label(celg_group_id group, int x, int y, std::string_view text, Rgb fg);
    void build_map();
    void build_sidebar();
    void build_log();
    void build_popup();
    void apply_hover();
    void open(Popup popup);
    void run(Command command, int arg);
    void move(celg_dir dir);
    void step_toward(Pos target);
    void move_focus(celg_dir dir);

    std::unique_ptr<celg_grid, GridDeleter> grid_;
    Popup popup_ = Popup::None;
    FontMode font_;
    bool ttf_available_;
    int focus_ = 0;
    std::size_t focus_span_ = 0;
    std::size_t hovered_span_ = 0;
    int heading_next_row_ = 0;
    int span_info_row_ = 0;
    std::string span_info_;
    float mouse_x_ = -1.0f;
    float mouse_y_ = -1.0f;
    celg_group_id map_group_{};
    celg_group_id popup_group_{};
    celg_group_id log_group_{};
    celg_group_id sidebar_group_{};
    celg_chunk_id heading_{};
    celg_chunk_id hovered_{};
    std::vector<celg_chunk_id> buttons_;
    std::vector<celg_chunk_id> popup_items_;
};

// Aborts with a message on failure: every call in this sample must succeed.
void check(celg_status status, const char *what);
std::vector<celg_chunk_id> all_chunks(const celg_grid *grid);

} // namespace rogue
