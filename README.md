# celg (Cell Grid)

**celg** is a renderer-agnostic, cell-based terminal-style layout and spatial navigation library written in **C11**, designed for traditional roguelikes, TUI-inspired game interfaces, and diegetic in-game console screens.

---

## English Overview

### Concept

Standard terminals partition a screen into uniform character cells: narrow characters take 1 cell, wide characters take 2 cells, and TUI applications arrange interactive views on that discrete grid.

**celg** pushes this model one step further onto an arbitrary logical framebuffer while staying **completely decoupled from rendering**:

* **Zero Rendering Dependency**: `celg` computes cell occupancy, wrapping, hit-testing, and directional navigation, while the host owns all rendering (bitmap fonts, TrueType fonts, texture atlases, graphical tiles, shaders) and draw order.
* **Unified `Chunk` Abstraction & Opaque User Data**: Every placed element—whether a text string, single glyph, graphical tile, icon, or menu item—is represented as a **Chunk**. `celg` stores no built-in font, color, or style attributes; instead, the host attaches arbitrary opaque **user data** (text pointer/length, foreground/background colors, font size, bold/italic/underline flags, selection state, tile IDs, etc.) to each Chunk and passes rendered dimensions via measurement callbacks or explicit sizes.
* **Dual Coordinate Modes (Cell-Snapped & Pixel-Continuous)**: Supports both traditional integer cell-boundary snapping (advancing to the next cell boundary based on occupied cell count) and pixel-continuous placement (flowing elements at pixel precision while reverse-calculating all occupied grid cells).
* **Multi-Span Line Wrapping (`Span`)**: When right-edge wrapping splits a single Chunk across two or more rows, the Chunk holds multiple occupied cell intervals (**Spans**), each recording its cell range together with the element/character `offset` and `length` so the host can draw each slice from the Chunk's user data.
* **Configurable Overlap Priority**: Chunks and layered console windows may overlap. Draw order remains up to the host, while mouse hit-testing priority is configurable—defaulting to **Later Wins**, so clicking the overlap where an oversized left Chunk bleeds into its right neighbor naturally selects the right Chunk.
* **Grouping & Dual Input Queries**: Chunks can be grouped into menus or layered retro-console windows. Hosts can query which cell or Chunk was clicked by mouse coordinates, or which cell/Chunk is reached when moving in an arbitrary direction from the current selection.

### Language & Milestone

* **Core Library**: Pure **C11** (`celg_` API prefix, zero external dependencies, C++-friendly headers).
* **Samples / Demos**: **C++20**.
* **Phase 1 (implemented)**: Fixed-width cell layout powering a minimal playable roguelike operable seamlessly with **both mouse and keyboard**.
* **Phase 2 (v0.2.0, implemented)** adds multi-span right-edge wrapping with `CELG_WRAP_CELL`, measured placement via `celg_measure_fn` and `celg_cursor_put_measured`, mixed-size row advancement via `celg_line_advance_mode`, and direct multi-span creation via `celg_chunk_create_spans`. Hit testing identifies the hit span, and directional navigation reports the destination span in `celg_nav_result.span_index`.
* **Documentation**: [Architecture](docs/architecture.md), [Phase 1–2 API specification](docs/spec.md), [Phase 1 review](docs/review-phase1.md), and [Phase 2 review](docs/review-phase2.md) (Japanese).

### Build & Test

From the repository root, enter the Nix Flake dev shell with `direnv allow` (with direnv installed and hooked into your shell) or `nix develop`. The shell provides CMake, Ninja, and the SDL3 and SDL3_ttf dependencies. With a local toolchain, use CMake and Ninja with a C11 compiler, plus a C++20 compiler and SDL dependencies when building the sample.

The `debug`, `sanitize` (ASan + UBSan), and `release` presets build the core, tests, and sample. The explicit `core-only` configuration builds the C11 core and tests with the sample disabled.

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON && cmake --build build/core-only && ctest --test-dir build/core-only --output-on-failure
```

### Roguelike Sample

Phase 2 adds a word-wrapped multi-span message log that highlights the span under the mouse, a 2×2 Ogre represented by one chunk, and a two-row heading using `CELG_LINE_ADVANCE_MAX_HEIGHT`. The Help popup uses `celg_nav_move_chunk` to move focus between multi-span items.

After building the `debug` preset, launch the sample from the repository root.

```sh
./build/debug/examples/roguelike/celg_roguelike
```

| Option | Behavior |
| --- | --- |
| `--seed N` | Use an unsigned decimal 64-bit seed. Defaults to the current time. |
| `--font PATH` | Try the specified TrueType font first. |
| `--bitmap` | Start with the built-in bitmap font. |
| `--headless-smoke` | Run the sample's smoke checks without opening a window. |
| `--screenshot FILE.bmp` | Render the initial screen to a BMP and exit. |
| `--popup inventory\|help` | Open the specified popup in a screenshot. Use with `--screenshot`. |

- **Move or attack** with the arrow keys, WASD, HJKL, or the numeric keypad. Use Y/U/B/N or keypad 7/9/1/3 for NW/NE/SW/SE. Left-click a map tile to take one step toward it or attack.
- **Wait** with `.`, keypad 5, or Shift+W. Toggle inventory with I and help with F1, ?, or Shift+H.
- **Menus** use the up/down movement keys to change focus. Enter, keypad Enter, or Space activates the focused item. Left-click an item or sidebar button to activate it. Esc or a click elsewhere in the grid dismisses inventory and help.
- **Font** uses F or the `[F] Font` button to switch at runtime between SDL3_ttf and the built-in bitmap font. The sample uses the bitmap font if no TrueType font loads.
- **Restart** with R. Quit with Q.

---

## 日本語概要

**celg（Cell Grid）** は、伝統的ローグライクの開発やゲーム内のターミナル／レトロコンソール風表現に向けた、**描画非依存（Renderer-agnostic）のセルベース・レイアウト＆空間ナビゲーション管理ライブラリ**です。

### 主な特徴

* **フレームバッファ上のセルレイアウト計算（描画完全分離）**: 画面を一定サイズのセル格子として管理しつつ、実際の描画（ビットマップフォント・TrueType・テクスチャ切り出し・グラフィカルなタイル）および描画順はすべてホスト側に委ねます。
* **チャンク（`Chunk`）と任意ユーザーデータ**: 文字列だけでなくタイル画像やUI部品も統一的に扱うため、セルを占有する単位を **チャンク** と定義します。文字色・背景色・文字サイズ・太字／斜体／下線・反転や選択状態などの装飾情報はライブラリ側では一切固定定義せず、ホスト指定サイズの **ユーザーデータ** としてチャンクに保持します。
* **サイズ計測と2つの配置進行モード**: 固定幅文字（半角1セル／全角2セル）だけでなく、プロポーショナルフォントやセルより大きい文字・タイルに対し、ホスト側（コールバックやサイズ指定）が返した描画サイズから占有セル範囲を算出します。「整数セル境界へ毎回スナップする配置」と「ピクセル連続配置＋占有セル逆算」の両方に対応します。
* **右端折り返しと複数スパン（`Span`）分割**: 右端での折り返しにより 1 つのチャンクが複数行（2箇所以上）に分かれる場合、チャンクは複数の占有セル区間（`Span`）を持ち、各区間に占有セル範囲と要素の開始オフセット・長さを記録します。
* **重なりと選択優先度制御**: チャンク同士の被りやメニューウィンドウの重ね合わせに対応します。マウス選択時の優先度は設定変更可能とし、デフォルトは自然な描画順（左の大きいチャンクが右に被っても後配置の右チャンクが手前になる順序）に合わせた **後配置優先（Later Wins）** とします。
* **グループ化とマウス／キーボード操作支援**: チャンクをグループ化してメニューや重ね合わせウィンドウを構築でき、「マウスクリック位置のセル／チャンク取得」および「選択中セル／チャンクから任意方向へ移動した際の遷移先取得」を提供します。

### 言語構成・マイルストーン

* **ライブラリ本体**: **C11**（外部依存なし）
* **サンプル実装**: **C++20**
* **Phase 1（実装済み）**: 固定幅セル構成で、**マウスでもキーボードでも遊べる簡易的なローグライク** を実装しました。
* **Phase 2（v0.2.0、実装済み）**では、`CELG_WRAP_CELL` による右端での複数スパン折り返し、`celg_measure_fn` と `celg_cursor_put_measured` による計測配置、`celg_line_advance_mode` による高さの異なる要素の行送り、`celg_chunk_create_spans` による複数スパンの直接作成に対応しました。ヒットテストでは当たったスパンを取得でき、方向ナビゲーションでは移動先のスパンを `celg_nav_result.span_index` で取得できます。
* **ドキュメント**: [設計概要](docs/architecture.md)、[Phase 1–2 API 仕様](docs/spec.md)、[Phase 1 レビュー](docs/review-phase1.md)、[Phase 2 レビュー](docs/review-phase2.md)。

### ビルドとテスト

リポジトリのルートで、シェルにフック済みの direnv なら `direnv allow`、または `nix develop` で Nix Flake の開発シェルに入ります。CMake、Ninja、SDL3、SDL3_ttf は開発シェルで利用できます。ローカルのツールチェーンを使う場合は CMake、Ninja、C11 コンパイラを用意し、サンプルもビルドする場合は C++20 コンパイラと SDL の依存ライブラリを追加してください。

`debug`、`sanitize`（ASan + UBSan）、`release` の各プリセットでコア・テスト・サンプルをビルドします。`core-only` はサンプルを無効にし、C11 コアとテストをビルドする明示的な構成です。

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON && cmake --build build/core-only && ctest --test-dir build/core-only --output-on-failure
```

### ローグライクサンプル

Phase 2 では、単語単位で折り返してマウス直下のスパンを強調するメッセージログ、1 チャンクで表す 2×2 セルの敵 Ogre、`CELG_LINE_ADVANCE_MAX_HEIGHT` を使う高さ 2 行の見出しを追加しました。ヘルプのポップアップでは、複数スパンの項目間を `celg_nav_move_chunk` で移動します。

`debug` プリセットでビルドした後、リポジトリのルートから起動します。

```sh
./build/debug/examples/roguelike/celg_roguelike
```

| オプション | 動作 |
| --- | --- |
| `--seed N` | 符号なし 64 ビットのシードを 10 進数で指定します。既定値は現在時刻です。 |
| `--font PATH` | 指定した TrueType フォントを優先して読み込みます。 |
| `--bitmap` | 内蔵ビットマップフォントで起動します。 |
| `--headless-smoke` | ウィンドウを開かずスモークテストを実行します。 |
| `--screenshot FILE.bmp` | 初期画面を BMP に保存して終了します。 |
| `--popup inventory\|help` | スクリーンショットに指定のポップアップを表示します。`--screenshot` と併用します。 |

- **移動・攻撃**は矢印キー、WASD、HJKL、テンキーで操作します。斜めは Y/U/B/N またはテンキーの 7/9/1/3 で北西／北東／南西／南東に対応します。マップのセルを左クリックすると、その方向へ 1 歩移動するか攻撃します。
- **待機**は `.`、テンキーの 5、Shift+W。インベントリの開閉は I、ヘルプの開閉は F1、?、Shift+H です。
- **メニュー**は上下移動キーで項目を選び、Enter、テンキーの Enter、Space で実行します。項目やサイドバーのボタンも左クリックで実行できます。Esc またはグリッド内のポップアップ外をクリックするとインベントリやヘルプが閉じます。
- **フォント**は F または `[F] Font` ボタンで、SDL3_ttf と内蔵ビットマップフォントの間を実行中に切り替えます。TrueType フォントが読み込めない場合は内蔵フォントを使います。
- **再スタート**は R、終了は Q です。

---

## License

Released under the [MIT License](LICENSE).
