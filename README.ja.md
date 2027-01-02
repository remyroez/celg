# celg (Cell Grid)

[English](README.md) | 日本語

[![CI](https://github.com/remyroez/celg/actions/workflows/ci.yml/badge.svg)](https://github.com/remyroez/celg/actions/workflows/ci.yml)

**celg（Cell Grid）** は、伝統的ローグライクの開発やゲーム内のターミナル／レトロコンソール風表現に向けた、**描画非依存（Renderer-agnostic）のセルベース・レイアウト＆空間ナビゲーション管理ライブラリ**です。

---

## 主な特徴

* **フレームバッファ上のセルレイアウト計算（描画完全分離）**: 画面を一定サイズのセル格子として管理しつつ、実際の描画（ビットマップフォント・TrueType・テクスチャ切り出し・グラフィカルなタイル）および描画順はすべてホスト側に委ねます。
* **チャンク（`Chunk`）と任意ユーザーデータ**: 文字列だけでなくタイル画像やUI部品も統一的に扱うため、セルを占有する単位を **チャンク** と定義します。文字色・背景色・文字サイズ・太字／斜体／下線・反転や選択状態などの装飾情報はライブラリ側では一切固定定義せず、ホスト指定サイズの **ユーザーデータ** としてチャンクに保持します。
* **サイズ計測と2つの配置進行モード**: 固定幅文字（半角1セル／全角2セル）だけでなく、プロポーショナルフォントやセルより大きい文字・タイルに対し、ホスト側（コールバックやサイズ指定）が返した描画サイズから占有セル範囲を算出します。「整数セル境界へ毎回スナップする配置」と「ピクセル連続配置＋占有セル逆算」の両方に対応します。
* **右端折り返しと複数スパン（`Span`）分割**: 右端での折り返しにより 1 つのチャンクが複数行（2箇所以上）に分かれる場合、チャンクは複数の占有セル区間（`Span`）を持ち、各区間に占有セル範囲と要素の開始オフセット・長さを記録します。
* **重なりと選択優先度制御**: チャンク同士の被りやメニューウィンドウの重ね合わせに対応します。マウス選択時の優先度は設定変更可能とし、デフォルトは自然な描画順（左の大きいチャンクが右に被っても後配置の右チャンクが手前になる順序）に合わせた **後配置優先（Later Wins）** とします。
* **グループ化とマウス／キーボード操作支援**: チャンクをグループ化してメニューや重ね合わせウィンドウを構築でき、「マウスクリック位置のセル／チャンク取得」および「選択中セル／チャンクから任意方向へ移動した際の遷移先取得」を提供します。

## Non-goals（範囲外）

次の項目は `celg` のスコープ外であり、ホスト側が担います：描画処理と描画順の決定、視界計算（FOV）、経路探索、マップ生成、Unicode の整形（shaping）と双方向テキスト（BiDi）、テキスト編集、スクロール状態の管理。

## 言語構成・マイルストーン

* **ライブラリ本体**: **C11**（外部依存なし）
* **サンプル実装**: **C++20**
* **Phase 1（実装済み）**: 固定幅セル構成で、**マウスでもキーボードでも遊べる簡易的なローグライク** を実装しました。
* **Phase 2（v0.2.0、実装済み）**では、`CELG_WRAP_CELL` による右端での複数スパン折り返し、`celg_measure_fn` と `celg_cursor_put_measured` による計測配置、`celg_line_advance_mode` による高さの異なる要素の行送り、`celg_chunk_create_spans` による複数スパンの直接作成に対応しました。ヒットテストでは当たったスパンを取得でき、方向ナビゲーションでは移動先のスパンを `celg_nav_result.span_index` で取得できます。
* **Phase 3（v0.3.0、実装済み）**では、`CELG_LAYOUT_PIXEL_CONTINUOUS` によるピクセル連続配置、`CELG_LINE_ADVANCE_CELL_ROW_SNAP` によるセル行境界への行送り、`celg_pixel_rect_to_cells` による占有セルの逆算、`celg_chunk_create_pixel_rect` と `celg_chunk_create_pixel_spans` による直接配置、`celg_cursor_init_pixels` によるピクセル座標でのカーソル初期化に対応しました。さらに、`celg_hit_test_pixel` と `celg_hit_test_pixel_all` による精密なヒット判定、グループ別の重なり方針（`celg_group_overlap_policy`）、チャンクの `z_order`、`celg_grid_set_modal_group` によるモーダルグループ、および `console_ui` サンプルを追加しました。
* **v0.4.0（実装済み）**では、優先度順の重なり照会 `celg_grid_get_stack`、セル座標での原点設定 `celg_cursor_set_origin`、状態名の取得 `celg_status_name` を追加しました。`celg_cursor_put_cells` は `out_id` に `NULL` を渡せるようになりました。C11 最小例（`examples/minimal/`）と、CMake オプションの既定値を `PROJECT_IS_TOP_LEVEL` とする構成および `celg::celg` ターゲットにより、サブプロジェクトとしての組み込みも簡単になりました。
* **ドキュメント**: [設計概要](docs/architecture.md)、[Phase 1–3 API 仕様](docs/spec.md)、[Phase 1 レビュー](docs/review-phase1.md)、[Phase 2 レビュー](docs/review-phase2.md)、[Phase 3 レビュー](docs/review-phase3.md)、[変更履歴](CHANGELOG.md)。

## ビルドとテスト

リポジトリのルートで、シェルにフック済みの direnv なら `direnv allow`、または `nix develop` で Nix Flake の開発シェルに入ります。CMake、Ninja、SDL3、SDL3_ttf は開発シェルで利用できます。ローカルのツールチェーンを使う場合は CMake、Ninja、C11 コンパイラを用意し、サンプルもビルドする場合は C++20 コンパイラと SDL の依存ライブラリを追加してください。

`debug`、`sanitize`（ASan + UBSan）、`release` の各プリセットでコア・テスト・両方のサンプルをビルドします。`core-only` はサンプルを無効にし、C11 コアとテストをビルドする明示的な構成です。

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON && cmake --build build/core-only && ctest --test-dir build/core-only --output-on-failure
```

### CI で検証しているプラットフォーム

| プラットフォーム | 対象 | 構成 |
| --- | --- | --- |
| Linux | C11 コアと C++20 サンプル | debug、sanitize（ASan + UBSan）、release、core-only |
| macOS | C11 コアと C++20 サンプル | debug、sanitize（ASan + UBSan）、release、core-only |
| Windows | C11 コアのみ | Debug、Release |

## CMake からの組み込み

ソースツリーを `add_subdirectory` で取り込み、`celg::celg` をリンクします。サブプロジェクトとして取り込んだ場合（`PROJECT_IS_TOP_LEVEL` がオフ）はテストとサンプルが既定で無効になるため、SDL も C++ コンパイラも不要です。

```cmake
add_subdirectory(third_party/celg)
target_link_libraries(your_app PRIVATE celg::celg)
```

`FetchContent` を使う場合：

```cmake
include(FetchContent)
FetchContent_Declare(celg
    GIT_REPOSITORY https://github.com/remyroez/celg.git
    GIT_TAG main) # 再現性が必要ならコミットかタグに固定してください。
FetchContent_MakeAvailable(celg)
target_link_libraries(your_app PRIVATE celg::celg)
```

ホスト側の要点は次のとおりです（エラーチェックは省略）。完全な C11 プログラムは [`examples/minimal/main.c`](examples/minimal/main.c) を参照してください。

```c
celg_grid_config config = celg_grid_config_default(); /* 80x24 cells */
celg_grid *grid = NULL;
celg_grid_create(&config, &grid);

celg_chunk_desc desc = celg_chunk_desc_default();
desc.cell_rect = (celg_rect_i32){2, 1, 6, 1};
celg_chunk_id start;
celg_chunk_create(grid, &desc, &start);

celg_hit_result hit;
celg_hit_test_cell(grid, 3, 1, &hit); /* hit.chunk is start */

celg_nav_result next;
celg_nav_move_chunk(grid, start, CELG_DIR_E, NULL, &next); /* nothing there yet */

celg_grid_destroy(grid);
```

## ローグライクサンプル

解説・記号一覧・詳細な操作説明はサンプルの README を参照してください：[English](examples/roguelike/README.md) | [日本語](examples/roguelike/README.ja.md)。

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

## コンソール UI サンプル

プロポーショナル文字を配置するマルチウィンドウのコンソールで、重なり優先度、モーダルダイアログ、ヒット判定のライブ表示を試せます。詳細はサンプルガイドを参照してください。[English](examples/console_ui/README.md) | [日本語](examples/console_ui/README.ja.md)

`debug` プリセットでビルドした後、リポジトリのルートから起動します。

```sh
./build/debug/examples/console_ui/celg_console_ui
```

| オプション | 動作 |
| --- | --- |
| `--font PATH` | 指定した TrueType フォントを優先して読み込みます。 |
| `--bitmap` | 内蔵のプロポーショナル・ビットマップフォントで起動します。 |
| `--headless-smoke` | ウィンドウを開かずスモークテストを実行します。 |
| `--screenshot FILE.bmp` | ソフトウェアレンダラーで BMP に出力して終了します。 |
| `--modal` | スクリーンショットにモーダルダイアログを表示します。`--screenshot` と併用します。 |
| `--cells` | スクリーンショットにセルのオーバーレイを表示します。`--screenshot` と併用します。 |

- 矢印キー、`W`／`A`／`S`／`D`、`H`／`J`／`K`／`L` でフォーカスを移動し、`Enter` または `Space` でフォーカス中の項目を実行します。
- `O` でセルのオーバーレイ、`P` でグリッドの重なり方針、`V` で行送りモード、`M` でモーダルダイアログ、`F` で TrueType とビットマップフォントを切り替えます。`R` で初期化、`Esc` でダイアログを閉じ、`Q` で終了します。
- ポインタ下のチャンクを強調してインスペクタを更新します。ウィンドウをクリックすると前面に出ます（`Grid: Earlier` では奥に回ります）。ボタン・タグ・ボックスはクリックで実行します。タイトルバーをドラッグすると、ツールバーより下の範囲でセル単位に移動できます。
- オーバーレイでは各スパンの占有セルを水色、ピクセル矩形を黄色の枠で表示します。

## Web デモ（GitHub Pages）

両方の C++20 サンプルを Emscripten（`SDL3` + `SDL3_ttf` + DejaVu フォント同梱）で WebAssembly 化し、GitHub Pages で公開する構成を用意しています。

* **ランチャー**: [https://remyroez.github.io/celg/](https://remyroez.github.io/celg/)
* **ローグライク**: [https://remyroez.github.io/celg/roguelike/](https://remyroez.github.io/celg/roguelike/)
* **コンソール UI**: [https://remyroez.github.io/celg/console_ui/](https://remyroez.github.io/celg/console_ui/)

ブラウザ上でも `F` キーで同梱 TrueType フォントと内蔵ビットマップフォントを動的に切り替えられます。ローカルでビルド・確認する場合は以下を実行します。

```sh
nix develop .#web -c ./tools/build-web.sh
python3 -m http.server --directory dist
```

## セキュリティ報告

セキュリティ上の問題は、GitHub Security Advisories（リポジトリの Security タブ）が利用できる場合はそちらへ、利用できない場合は Issue で報告してください。

## ライセンス

[MIT License](LICENSE) の下で公開されています。
