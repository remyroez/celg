// Windows, chunks and interaction on top of celg. Knows nothing about drawing.
#pragma once

#include "fonts.hpp"

#include <celg/celg.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cui {

inline constexpr std::int32_t kCols = 80;
inline constexpr std::int32_t kRows = 32;
inline constexpr float kCellW = 12.0f;
inline constexpr float kCellH = 24.0f;
inline constexpr std::int32_t kToolbarRows = 2;

// Index into the groups; Modal is the last one.
enum Win : std::size_t { kToolbar, kConsole, kLab, kInspector, kModal, kWinCount };

// celg_group_desc::tag, from which the renderer picks a background.
enum class GroupTag : std::uint64_t { Toolbar = 1, Console, Lab, Inspector, Modal };

enum class Command : std::uint8_t {
    None,
    Drag,
    ToggleCells,
    TogglePolicy,
    CycleAdvance,
    ToggleModal,
    ToggleFont,
    Reset,
    Tag,
    LabPolicy,
    LabBox,
    Confirm,
    Cancel
};

inline constexpr std::uint8_t kFlagHover = 1;
inline constexpr std::uint8_t kFlagFocus = 2;
inline constexpr std::uint8_t kFlagBottom = 4; // Text sits at the bottom of the rectangle
inline constexpr std::uint8_t kFlagCenter = 8;

// Stable item identities; chunk handles change whenever a window is rebuilt.
namespace key {
inline constexpr std::uint32_t kNone = 0;
inline constexpr std::uint32_t kTitle = 10;          // + Win
inline constexpr std::uint32_t kButton = 20;         // + Command
inline constexpr std::uint32_t kHeading = 100;
inline constexpr std::uint32_t kParagraph = 101;
inline constexpr std::uint32_t kPairFirst = 102;
inline constexpr std::uint32_t kPairSecond = 103;
inline constexpr std::uint32_t kTagAlpha = 104;
inline constexpr std::uint32_t kTagWide = 105;
inline constexpr std::uint32_t kTagTiny = 106;
inline constexpr std::uint32_t kTagBig = 107;
inline constexpr std::uint32_t kNote = 108;
inline constexpr std::uint32_t kBoxA = 200;
inline constexpr std::uint32_t kBoxB = 201;
inline constexpr std::uint32_t kBoxPinned = 202;
} // namespace key

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

// Everything visible or actionable about a chunk; value-copied into user_data.
struct CellData {
    std::uint32_t key = 0;
    Command command = Command::None;
    std::uint8_t size = 15; // Font size in px
    std::uint8_t flags = 0;
    Rgb fg{220, 220, 220};
    Rgb bg{0, 0, 0};
    bool fill = false;
    float pad = 0.0f; // Horizontal padding inside a measured chunk
    float gap = 0.0f; // Extra pen advance after a measured chunk
    char text[200] = {};
};

const CellData *cell_data(const celg_grid *grid, celg_chunk_id id);
void check(celg_status status, const char *what);
std::vector<celg_chunk_id> all_chunks(const celg_grid *grid);
std::vector<celg_span> spans_of(const celg_grid *grid, celg_chunk_id id);

class App {
public:
    explicit App(Fonts &fonts);

    [[nodiscard]] celg_grid *grid() const { return grid_.get(); }
    [[nodiscard]] celg_group_id window(Win w) const { return windows_[w]; }
    [[nodiscard]] celg_rect_i32 bounds(Win w) const;
    // CELG_CHUNK_NONE if no chunk has this key.
    [[nodiscard]] celg_chunk_id find(std::uint32_t item) const;

    void pointer_move(float px, float py);
    void pointer_down(float px, float py);
    void pointer_up() { dragging_ = kWinCount; }

    void run(Command command);
    void activate(); // The focused chunk
    void cancel();   // Closes the modal dialog
    void move_focus(celg_dir dir);

    [[nodiscard]] bool show_cells() const { return show_cells_; }
    [[nodiscard]] bool modal_open() const { return modal_open_; }
    [[nodiscard]] std::uint32_t focus() const { return focus_; }
    [[nodiscard]] celg_line_advance_mode advance_mode() const { return advance_; }
    [[nodiscard]] int confirms() const { return confirms_; }
    [[nodiscard]] int tag_clicks() const { return tag_clicks_; }

private:
    struct GridDeleter {
        void operator()(celg_grid *g) const { celg_grid_destroy(g); }
    };

    void build();
    void rebuild(Win w);
    void rebuild_all();
    void build_toolbar();
    void build_console();
    void build_lab();
    void build_inspector();
    void build_modal();
    void refresh(); // Inspector contents and highlight flags

    celg_chunk_id put_cells(Win w, celg_rect_i32 local, CellData data, bool interactive);
    void put_title(Win w, const char *title);
    [[nodiscard]] celg_hit_result hit(float px, float py) const;
    [[nodiscard]] Win window_of(celg_group_id group) const;
    void perform(Command command, std::uint32_t item);
    void set_modal(bool open);

    Fonts &fonts_;
    std::unique_ptr<celg_grid, GridDeleter> grid_;
    std::array<celg_group_id, kWinCount> windows_{};

    bool show_cells_ = false;
    bool modal_open_ = false;
    celg_line_advance_mode advance_ = CELG_LINE_ADVANCE_MAX_HEIGHT;
    float px_ = -1.0f; // Probed point: the pointer, or the focused chunk
    float py_ = -1.0f;
    std::uint32_t hover_ = key::kNone;
    std::uint32_t focus_ = key::kNone;
    std::uint32_t focus_before_modal_ = key::kNone;
    Win dragging_ = kWinCount;
    celg_cell_pos grab_{};
    int confirms_ = 0;
    int tag_clicks_ = 0;
    std::string status_ = "Click a tag.";
};

} // namespace cui
