# Changelog

All notable changes to celg are documented here, following [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [0.4.0] - 2027-01-03

### Added

- `celg_grid_get_stack` returns all visible chunk spans and opaque group backgrounds across the grid in hit-testing priority order without allocating. Each `celg_stack_entry` embeds a `celg_span`.
- `celg_cursor_set_origin` resets a cursor's origin and position in cell units and keeps the pixel position in sync with the cell snap.
- `celg_status_name` returns a human-readable name for each `celg_status` value.
- `examples/minimal/main.c` is a pure C11 example that is registered with CTest and checked through `add_subdirectory` in CI.
- The `celg::celg` CMake alias target is available for subproject and `FetchContent` consumers.

### Changed

- `celg_cursor_put_cells` accepts `out_id == NULL`, matching the other creation functions.
- `CELG_BUILD_TESTS`, `CELG_BUILD_EXAMPLES` and `CELG_WARNINGS_AS_ERRORS` default to `PROJECT_IS_TOP_LEVEL`, so a subproject build skips tests and samples unless it enables them.
- The `roguelike` and `console_ui` renderers draw with `celg_grid_get_stack` instead of sorting by priority themselves, and print status names with `celg_status_name`.
- Sanitizer builds use `-fno-sanitize-recover=undefined` and `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`. On Linux, `ASAN_OPTIONS=detect_leaks=0` applies only to the SDL example smoke tests (`sdl_example` CTest label).
- The callback and allocator reentrancy contracts, cursor direct-write and resize rules, non-goals, CI platform scope and review status headers are stated in the docs and READMEs.

### Fixed

- `tests/test_edge_cases.c` no longer writes to stderr on success. RNG calls no longer depend on evaluation order. Randomized and composite tests report more detailed diagnostics.
- Stale version labels and outdated Phase 2 and Phase 3 wording are corrected in the docs and in the roguelike UI and READMEs.

## [0.3.0] - 2027-01-01

### Added

- Phase 3 pixel-continuous layout (`CELG_LAYOUT_PIXEL_CONTINUOUS`) supports proportional text and subcell placement. `CELG_LINE_ADVANCE_CELL_ROW_SNAP` aligns the next line to a cell row.
- `celg_pixel_rect_to_cells` computes cell coverage. Use `celg_chunk_create_pixel_rect` or `celg_chunk_create_pixel_spans` to place pixel chunks directly and `celg_cursor_init_pixels` to start a cursor at a pixel position.
- `celg_hit_test_pixel_all` returns matching chunks and group backgrounds in priority order. Per-group overlap policies, chunk `z_order`, and `celg_grid_set_modal_group` control which chunks receive input.
- The C++20 `console_ui` sample demonstrates draggable windows, proportional text, modal dialogs and live hit inspection.
- WebAssembly builds of both samples and automated GitHub Pages deployment for the v0.3.0 demos.
- GitHub Actions CI for Linux, macOS, Windows and WebAssembly, plus a tag-triggered release workflow that publishes source archives and SHA-256 checksums starting with v0.3.0.

### Changed

- `celg_hit_test_pixel` and `celg_hit_test_pixel_all` use exact span rectangles, so two chunks sharing a cell can be selected independently.
- In `console_ui`, `A` moves focus left and `V` cycles line advance modes.

### Fixed

- Avoided reading a stale pointer after growing the measured span buffer (P3-01).
- Rounded pixel bounds outward when needed to cover the right and bottom edges of every span (P3-02).

## [0.2.0] - 2027-01-01

### Added

- Phase 2 right-edge wrapping with `CELG_WRAP_CELL` preserves the offset and length of each slice. Hosts can supply spans directly with `celg_chunk_create_spans`.
- `celg_measure_fn` and `celg_cursor_put_measured` support host-measured elements. `celg_line_advance_mode` controls spacing for mixed heights.
- The roguelike gained a wrapped log with hover highlighting, a single-chunk 2×2 Ogre, a two-row heading and directional focus between wrapped Help entries.

### Changed

- Hit testing, occlusion and directional navigation account for individual spans. Navigation reports the destination in `celg_nav_result.span_index`.

### Fixed

- Rolled back chunk slot growth on allocation failure (P2-01).
- Removed a temporary allocation for single-span measurements (P2-02).
- Accepted measurements matching the offered width even when rounding at `INT32_MAX` cells (P2-03).

## [0.1.0] - 2027-01-01

### Added

- Phase 1 introduced a dependency-free ISO C11 core with fixed grids, groups, chunks, copied user data, cursor placement, hit testing and eight-direction navigation.
- A playable C++20 roguelike with mouse and keyboard controls, SDL3, SDL3_ttf and a bitmap font fallback.
- A Nix Flakes development shell and CMake presets for debug, release and sanitizer builds.

### Fixed

- Corrected cell coverage rounding (P1-01) and hit testing just inside the bottom-right edge (P1-02).
- Prevented slot iteration from wrapping to zero (P1-03) and preserved stacking order when sequence numbers run out (P1-04).
- Documented when pixel rectangles can exceed the finite range of `float` (P1-05).
