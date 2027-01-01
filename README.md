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
* **First Milestone**: Fixed-width cell layout powering a minimal playable roguelike operable seamlessly with **both mouse and keyboard**.
* **Detailed Design Documentation**: [`docs/architecture.md`](docs/architecture.md) (Japanese).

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

### 言語構成・最初の目標

* **ライブラリ本体**: **C11**（外部依存なし）
* **サンプル実装**: **C++20**
* **最初のマイルストーン**: 固定幅セル構成にて、**マウスでもキーボードでも遊べる簡易的なローグライク** を実装すること。
* **設計ドキュメント**: 詳細は [`docs/architecture.md`](docs/architecture.md) を参照してください。

---

## License

Released under the [MIT License](LICENSE).
