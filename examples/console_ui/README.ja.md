# celg コンソール UI サンプル

[English](README.md) | 日本語

**`celg`**（v0.3.0）上に構築した C++20 製のレトロ風マルチウィンドウ・コンソールです。サブセルのピクセル位置に置くプロポーショナル文字、重なり合うドラッグ可能なウィンドウ、重なり優先度の切り替え、モーダルダイアログ、ヒット判定のライブ表示を備えています。

---

## 概要と構成

| ファイル | 役割 |
| --- | --- |
| `app.hpp`, `app.cpp` | グリッド・ウィンドウ・チャンクの構築、ヒット判定、ドラッグ、コマンド、モーダル状態、フォーカス移動。描画は行いません。 |
| `renderer.hpp`, `renderer.cpp` | グループとスパンをライブラリのヒット優先度順に奥から描画し、セルのオーバーレイも描きます。 |
| `fonts.hpp`, `fonts.cpp` | `SDL3_ttf` またはビットマップアトラスのプロポーショナル寸法。`celg_measure_fn` と描画の両方が使います。 |
| `bitmap_font.hpp`, `bitmap_font.cpp` | 内蔵の可変幅 ASCII フォント（5×7 の字形を文字ごとに詰め、`M W m w` は 7 列）。 |
| `smoke.hpp`, `smoke.cpp` | ウィンドウなしの自動テスト（`--headless-smoke`、CTest `console_ui_smoke`）。 |
| `main.cpp` | CLI 解析、SDL3 のライフサイクル、イベントループ、`--screenshot` 出力。 |

`celg` は見た目の属性を一切保持しません。ウィンドウの色は `celg_group_desc::tag`（`GroupTag`）から決め、チャンクの文字列・色・フォントサイズ・フラグ・コマンドは `CellData` として `user_data` に値コピーします。ウィンドウ移動やフォント切り替えではチャンクを作り直すため、フォーカスとホバーはチャンクハンドルではなく固定の `CellData::key` で追跡します。

### 描画順

方針を切り替えても見た目の前後関係がヒット判定と一致するように、`docs/spec.md` §7.2 を反転した順でスパンを整列します: `layer`、ウィンドウの `order_seq`（グリッドが `EARLIER_WINS` なら逆順）、背景→チャンク、`z_order`、チャンクの `order_seq` と `span_index`（ウィンドウの実効方針が `EARLIER_WINS` なら逆順）、チャンク番号。

---

## ウィンドウ

グリッドは **80 × 32** セル、1 セル `12 × 24` px です（論理解像度 `960 × 768`、レターボックス表示）。

| ウィンドウ | レイヤー | 内容 |
| --- | ---: | --- |
| 上部コントロールバー | `5` | 上 2 行に固定したクリック可能なツールバー。 |
| Proportional Console | `0` | `CELG_LAYOUT_PIXEL_CONTINUOUS` + `CELG_WRAP_CELL`。混在サイズ、複数スパンの段落、クリックできるタグ、同じセルから始まる 2 つのタグ（`i` と `l`）。 |
| Overlap & Priority Lab | `0` | ボックス A と B（`z_order = 0`）、固定ボックス（`z_order = 10`）、ウィンドウ単位の重なり方針ボタン。 |
| Live Inspector | `0` | 調査中のピクセルとセル、ヒット結果、スパン範囲、`pixel_rect`、`cell_rect`、`pixel_all` と `cell_all` の件数、現在の状態。 |
| Modal Confirm Dialog | `20` | 開くまで非表示。`celg_grid_set_modal_group` により、ツールバーを含む下位レイヤーをすべて遮断します。 |

## 紹介している `celg` v0.3.0 の機能

* `celg_cursor_init_pixels` と `celg_cursor_put_measured` による実測のプロポーショナル幅と `advance_x_px`。
* `celg_line_advance_mode` の 3 モード全部。`A` で切り替えると、大きな見出しより下の行位置が変わります。
* ピクセル精度の `celg_hit_test_pixel` と、セル単位の `celg_hit_test_cell_all` の違い。
* グリッドとグループの重なり方針、`z_order`、`celg_group_bring_to_front`。
* モーダルグループと `celg_nav_move_chunk` によるフォーカス移動。

グリッドの方針はウィンドウ同士の前後関係にも適用されます。`Grid: Earlier` では、前面化したウィンドウはほかより奥に回ります。Lab のウィンドウ単位の方針は Lab 内のチャンクにだけ効きます。

---

## ビルド・実行・CLI オプション

リポジトリのルートで、Nix Flake の開発シェル（`direnv allow` または `nix develop`）内から実行します。

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/examples/console_ui/celg_console_ui
```

| オプション | 説明 |
| --- | --- |
| `--font PATH` | 最初に試す TrueType フォント。 |
| `--bitmap` | 内蔵のプロポーショナル・ビットマップフォントで起動します。 |
| `--headless-smoke` | ウィンドウを開かずに自動テストを実行します（成功時は `0` で終了）。 |
| `--screenshot FILE.bmp` | ソフトウェアレンダラーで BMP に出力して終了します。 |
| `--modal` | `--screenshot` 時にモーダルダイアログを開きます。 |
| `--cells` | `--screenshot` 時にセルのオーバーレイを表示します。 |

### フォントの探索順

1. `--font PATH`
2. `CELG_PROPORTIONAL_FONT`
3. `CELG_FONT_PATH`
4. `CELG_DEFAULT_FONT` と同じディレクトリの `DejaVuSans.ttf`
5. `CELG_DEFAULT_FONT`
6. システムフォント（`Helvetica.ttc`、`Menlo.ttc`、`DejaVuSans.ttf`、`DejaVuSansMono.ttf`）

どれも読み込めなければビットマップフォントを使います。

---

## 操作

### キーボード

| 操作 | キー |
| --- | --- |
| フォーカス移動 | 矢印キー、`W` `S` `D`、`H` `J` `K` `L`、`Shift+A` |
| フォーカス中のボタン・タグ・ボックスを実行 | `Enter`、`Space` |
| セルのオーバーレイ切り替え | `O` |
| グリッドの重なり方針切り替え | `P` |
| 行送りモード切り替え | `A` |
| モーダルダイアログの開閉 | `M` |
| TTF / ビットマップフォント切り替え | `F` |
| ウィンドウ・方針・モーダル・行送り・カウンタの初期化 | `R` |
| モーダルダイアログを閉じる | `Esc` |
| 終了 | `Q` またはウィンドウを閉じる |

`A` は行送りモードのショートカットのため、`WASD` の左移動には使えません。左移動は `←`、`H`、`Shift+A` です。ダイアログ表示中もショートカットは使えます。

### マウス

* **ホバー**: ポインタ下のチャンクを強調し、インスペクタを更新します。
* **クリック**: ボタン・タグ・ボックスを実行します。ウィンドウ内のどこをクリックしても前面に出ます。
* **ドラッグ**: タイトルバーをつかんで、ツールバーより下の範囲をセル単位で移動できます。

### セルのオーバーレイ

水色の領域は各スパンが占有する `cell_rect`、黄色の枠は `pixel_rect` です。
