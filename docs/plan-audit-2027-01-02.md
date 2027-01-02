# Grok 監査レポート（2027-01-02）対応計画

本ドキュメントは、Grok により提出された監査レポート [`docs/audit-2027-01-02.md`](audit-2027-01-02.md)（対象: `v0.3.0` / `5d95f1d`）について、**Gemini（リーダー）・Claude（メイン実装・設計・文書）・Codex（安全性・テスト・CI 監査）** の 3 者が独立に実コード・仕様・CI を精査（Round 1）し、さらに統合計画を 3 者で相互確認（Round 2）した上で確定した、次マイルストーン（**v0.4.0 想定**）に向けた対応計画である。

> **基本スタンス（0.x 開発段階のバランス）**
> `celg` は初期開発段階（v0.3.0）であり、外部利用者や実プロダクト組み込みで揉まれた段階ではない。現時点で過剰に仕様・インフラを詰め込むことは避け、**「実用上の明確な穴」「契約・文書のズレ」「サニタイザやビルド導入の実害」** に絞って次フェーズで確実に対処し、需要や実測が前提となる改善は将来へ先送りする。

---

## 1. 3 者精査による事実確認と主要補正

Grok レポートの観察は概ね的確であった一方、3 者がソース・テスト・CI を直接照合した結果、以下の事実確認と重要な補正を得た。

### 1.1 実コードと一致した主要指摘
* **優先度順の再実装コスト（Grok #1）**: 両サンプルが §7.2 の優先度比較キーを自前実装しており、さらに `examples/roguelike/renderer.cpp:45-48` は `z_order`・重なり方針・スパン順を省略しているため、利用者が手本にすると見た目とヒット判定がずれるリスクがある。
* **API の小さな不整合・使い勝手（Grok #2, #6）**: `celg_cursor_put_cells` のみ `out_id` 必須の例外、ステータス文字列化 API の不在、SDL3 不要の純粋 C11 最小例の不在を確認。
* **ドキュメント・版表記のズレ（Grok #3, #4）**:
  * `docs/spec.md:119`（§3 導入に「Phase 2/3 で実装予定」の記述が残存）
  * `examples/roguelike/README.md:5` / `README.ja.md:5` の `v0.2.0` 表記（加えて `examples/roguelike/ui.cpp:351` の画面表示も `celg v0.2.0 demo`）
  * `docs/review-phase1.md` / `review-phase2.md` / `review-phase3.md` 各 L7 の先頭判定が「要修正」のまま（末尾の「修正対応結果」には記載あり）
  * `README.md` / `README.ja.md` に Non-goals（範囲外）、OS 別 CI 対象、セキュリティ報告先の記載なし
  * `AGENTS.md:10` に `docs/spec.md（作成後）` の古い表記が残存
* **テスト出力のノイズ**: `tests/test_edge_cases.c:432-442` が成功時にも stderr へ `FLT_MAX x 2` ログを出力している。

### 1.2 実コード照合による重要な補正・追加発見
1. **CMake サブプロジェクト取り込みの実害（Claude・Codex 発見）**
   * `CMakeLists.txt:4-6` で `CELG_BUILD_TESTS` / `CELG_BUILD_EXAMPLES` / `CELG_WARNINGS_AS_ERRORS` が無条件 `ON` かつ `celg::celg` エイリアスが未定義のため、`add_subdirectory` / `FetchContent` で取り込むだけで SDL3 と C++20 が要求される。`install()` 一式より先に `PROJECT_IS_TOP_LEVEL` 分岐と `celg::celg` ALIAS を整える方が即時効果が高い。
2. **コールバック再入と並行読み取り安全・アロケータ寿命（Claude・Codex 発見）**
   * `src/celg_cursor.c` は計測コールバックをまたいでスロットポインタを保持していない（ただしグリッド破棄・リサイズ・別名 `user_data` 変更や、`src/celg_nav.c` のフィルタ中の構成変更は危険）。
   * Grok 提案の「デバッグ用再入検知フラグ」をグリッドへ置くと、§1 の **`const celg_grid *` 同時読み取り安全** と競合し、正当な並行呼び出しでデータ競合・誤検知を起こす。TLS も暗黙グローバル状態禁止に反するため、**共有再入フラグは導入しない**。
   * **Round 2 で判明した重要制約**: `src/celg_grid.c:75`（`realloc` 中の未更新ポインタ）、`src/celg_grid.c:242-250`（`chunks` 解放後の `groups` 解放）、`src/celg_chunk.c:464-466`（`alive` 解除前の解放）のため、**カスタムアロケータのコールバックからは対象グリッドの読み取り照会も全面禁止**とする。「同一グリッドの読み取り許容」は **計測・ナビゲーションフィルタに限定** する。
3. **UBSan の回復可能エラー見逃しリスク（Codex 発見）**
   * 現行の `sanitize` プリセット／CI には `UBSAN_OPTIONS=halt_on_error=1`（または `-fno-sanitize-recover=undefined`）の指定がなく、回復可能な UB 診断が終了コード 0 で見逃され得る。WP1 へ前倒しして後続 WP の検証にも効かせる。
4. **CI・シンボルの実態補正（Claude・Codex 発見）**
   * macOS CI は CTest 経由で既に両サンプルのスモークを 3 構成（debug / sanitize / release）すべて実行済み（ステップ名で明示すれば十分）。
   * Linux `linux-examples` ジョブの `ASAN_OPTIONS=detect_leaks=0` は同ジョブ内のコア試験 5 件にも及んでいるため、CTest ラベル等で SDL サンプル 2 件のみに限定する。
   * `celg_status_name` を配列テーブルで実装すると PIC 再配置で CI の「可変シンボル禁止」検査に掛かる恐れがあるため、`switch` 文で実装し Debug ビルドの `nm` で確認する。

---

## 2. 対応方針トリアージ（3 区分）

### 区分 A：次マイルストーン（v0.4.0 想定）で対応する項目

#### A-1. 文書・表記・軽微な API 一貫性（低リスク・即効改善）
| ID | 項目 | 対応内容 |
| :--- | :--- | :--- |
| **A1-1** | 古い版表記・仕様文の修正 | `docs/spec.md` §3（L119）の「実装予定」文言、`examples/roguelike/README(.ja).md:5`、`examples/roguelike/ui.cpp:351`、`AGENTS.md:10` の「（作成後）」を更新する。 |
| **A1-2** | レビュー文書冒頭のステータス明示 | `docs/review-phase1..3.md` の履歴本文は残しつつ、冒頭に「現在の状態: 修正済み（末尾の修正対応結果へリンク）」を追記する。 |
| **A1-3** | README の範囲外・CI 対象・報告先明記 | `README.md` / `README.ja.md` に **Non-goals（範囲外: 描画、FOV、経路探索、マップ生成、Unicode 整形、テキスト編集、スクロール等）**、**OS 別 CI 検証範囲（Windows はコアのみ等）**、**セキュリティ報告先（1 行）**、`docs/` リンクへの日本語注記を追加する。 |
| **A1-4** | `celg_cursor_put_cells` の `out_id` 省略許可 | `out_id == NULL` を他の作成系 API と同様に許容する（緩和のため既存利用を壊さない）。ヘッダ・`docs/spec.md` §6.1/§6.2・テスト（`tests/test_core.c:648` 等の期待値更新）を更新する。 |
| **A1-5** | `celg_status_name` の追加 | `const char *celg_status_name(celg_status status)` を公開 API に追加。`switch` 文実装（未知値でも非 `NULL`、例: `"CELG_STATUS_UNKNOWN"`）で可変シンボル禁止検査を遵守（Debug の `nm` で確認）し、両サンプルのエラー出力を数値から名称表示へ改善する。ヘッダ・仕様・単体テストを追加。 |

#### A-2. コア API・設計改善（設計確認の上で実施）
| ID | 項目 | 対応内容 |
| :--- | :--- | :--- |
| **A2-1** | 優先度順の照会 API 追加（仮称: `celg_grid_get_stack`） | **責務境界との整合**: 描画順を強制するのではなく、「§7.2 のヒット優先度と同一基準の重なり順をグリッド全体で照会する API」として提供する（描画有無・順序・暗幕挿入等は引き続きホスト決定）。`AGENTS.md` / `docs/architecture.md` にもその旨を補足する。<br>**仕様案**: `celg_stack_entry { celg_hit_kind kind; celg_group_id group; celg_chunk_id chunk; size_t span_index; celg_span span; }` を受け取る標準配列取得 API（`(NULL, 0)` で総数照会、不足時は上位 `capacity` 件を書き `CELG_ERR_BUFFER_TOO_SMALL` — 落ちるのは背面側）。レンダラ側の毎エントリ全スパン取得（O(S²) 化）を防ぐため **`celg_span span` をエントリに含める**（背景エントリは `cell_rect = effective_bounds` 切り落としなし、`pixel_rect` は算出値、`elem_offset/length = 0`）。<br>**対象と並び順**: 可視グループまたは未所属の可視チャンクの全スパン、および可視・不透明グループの背景を、既存の `_all` 系と同じ優先度降順（手前→奥。奥から描くホストは逆順走査）で返す。画面に描かれ得るため `interactive == false` やモーダル遮蔽要素も含め、グリッド外も切り落とさない（モーダルと同 `layer` の非モーダル要素は、ヒット不可でも stack 上はモーダルより手前になり得る点を仕様に明記）。<br>**実装と検証**: 既存の `celg_internal_key_precedes` を共用し、呼び出し側バッファ上で**最下位（優先度最低）を根とする min-heap＋heapsort** により **追加ヒープ確保なし O(N log N)**（`capacity < total` 時はサイズ `capacity` ヒープで上位件抽出、実格納数で添字制御）を実現する。両サンプルの `DrawItem` 手書きソートキーを削除して本 API へ置き換え、境界テスト（`NULL`/非 `NULL` の `capacity == 0`、空、不正引数、境界番兵、全件独立順序と上位 prefix 一致）および Phase 3 乱数シーンでの性質テスト（§7.1 除外［チャンクは `interactive`、モーダル通過、包含、グリッド内］後に `celg_hit_test_*_all` と 4 フィールド完全一致）を追加する。 |
| **A2-2** | `celg_cursor` の公開構造体維持と setter・契約補強 | 0.x 現段階ではヒープ不透明化を行わず公開構造体を維持し、不足している `celg_cursor_set_origin(celg_cursor *cursor, int32_t x, int32_t y)`（セル座標指定のみ）を追加する。<br>**詳細契約**: `origin` / `pos` を `(x, y)` へ更新し、`current_line_height = 0` および `current_line_height_px = 0.0f` へリセット、`bounds` / `bounds_px` は不変。`PIXEL_CONTINUOUS` ではセル左上へスナップ（サブセル指定不可）し、`cell_w <= 0` または `cell_h <= 0`（例: `celg_cursor_init` 後に `PIXEL_CONTINUOUS` へ切替）は `CELG_ERR_INVALID_ARG`。`x * cell_w` / `y * cell_h` の丸めで `floor(pos_px / cell)` が 1 つ手前へずれないよう `row_to_float_ceil` 相当の上向き丸めを X/Y 両方に用い、表現不可なら無変更でエラー。非二進 `cell` 寸法のテストを追加。<br>ヘッダ・仕様に「メンバ読み取り可・直接書き込み非サポート・グリッドリサイズ後はカーソル再初期化が必要・0.x では構造体レイアウト変更の可能性あり」を明記し、`examples/roguelike/ui.cpp:400, 494` の直接代入 2 箇所を置き換える。またヘッダのチャンク節冒頭に、入力形態別の作成関数選択表（数行）を添える。 |

#### A-3. 導入・コールバック契約・テスト・CI の堅牢化
| ID | 項目 | 対応内容 |
| :--- | :--- | :--- |
| **A3-1** | CMake サブプロジェクト対応と C11 最小サンプル | `CMakeLists.txt` の `CELG_BUILD_TESTS` / `CELG_BUILD_EXAMPLES` / `CELG_WARNINGS_AS_ERRORS` の既定値を `PROJECT_IS_TOP_LEVEL` に変更し、`add_library(celg::celg ALIAS celg)` を追加する。SDL3・C++20 不要の純粋 C11（30〜50 行程度）の最小例（仮配置: `examples/minimal/main.c`）を追加し、**`CELG_BUILD_TESTS=ON`（および `CELG_BUILD_EXAMPLES=ON`）で C++20/SDL 非依存にビルド＋CTest 登録**することで、`core-only` 検証（`CELG_BUILD_EXAMPLES=OFF`）でも常に検証される構成とする。CI に親 CMake プロジェクトから SDL/C++ なしで `add_subdirectory` リンク・実行する確認を追加し、README に `FetchContent` / `add_subdirectory` 手順と最小コードを掲載する。 |
| **A3-2** | コールバック契約の同期と正常系試験 | `docs/spec.md` §3.1・§6.2・§2.4 等へ契約を厳密化・同期する:<br>・**計測・ナビゲーションフィルタ**: 対象グリッドの変更・破棄禁止（別名経由含む）。`ctx` 更新および同一グリッドの読み取り照会は許容。<br>・**カスタムアロケータ**: 対象グリッドへの再入を**読み取り・変更・破棄とも全面禁止**（`realloc` / 破棄途中の不整合・解放済み参照防止）。<br>・仕様へ「ヒット・遮蔽探索は全走査である」旨も 1 行追記。<br>計測中の `metrics` 照会、フィルタ中の候補情報取得、計測中断時のロールバック（既存 ID・カーソル・確保残量不変）をテストで検証する。 |
| **A3-3** | サニタイザ・テスト診断・CI の穴埋め | 1) **［WP1 前倒し］** `sanitize` 構成（`CMakeLists.txt` の `-fno-sanitize-recover=undefined` または `UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1`）で回復可能 UB 診断を確実に失敗させ、Linux 直接 `ctest` にも適用する。<br>2) `linux-examples` の `ASAN_OPTIONS=detect_leaks=0` を CTest ラベル等で SDL サンプル 2 件のみに限定（C11 最小例やコア試験には適用しない）。<br>3) `tests/test_edge_cases.c` の成功時 stderr 出力と古い「未規定」コメントを除去し、現契約に基づくアサーションへ整理（`float` 積の `inf` は全環境必須化せず、NaN でない正値等の契約整合にとどめる）。<br>4) 差分・ランダム試験の失敗ログへシード・操作番号・期待/実値を補い、乱数引き順の引数評価順依存を解消。小規模な複合操作列（作成・再利用・リサイズ・計測中断・失敗注入）および非二進寸法＋モーダル移動のテストを追加。<br>5) macOS CI ステップ名でスモーク包含を明示。（任意・余裕があれば: `flake.nix` の `hardeningDisable = [ "fortify" ]` 理由コメント確認、Pages ワークフロー権限のジョブ限定） |
| **A3-4** | v0.4.0 版番号・CHANGELOG・ドキュメント最終同期 | 実装完了時の締めとして `include/celg/celg.h`（`CELG_VERSION_MINOR 4`）・`CMakeLists.txt`（`VERSION 0.4.0`）・`CHANGELOG.md`・`docs/spec.md` §9・`README.md` / `README.ja.md` の新 API 記述を同期する。 |

---

### 区分 B：将来に回す項目（現段階では詰めない）

| 項目 | 保留理由 | 再検討トリガー |
| :--- | :--- | :--- |
| **`celg_cursor` の型分割または不透明化**（`set_layout_mode` 廃止含む） | 実利用パターンの蓄積前。今すぐ不透明化すると値セマンティクスを損なうか、既存テスト・サンプル広範囲へ破壊的変更が及ぶ。 | v1.0 設計・ABI 安定化を検討する段階 |
| **CMake `install()` / パッケージ設定 / `pkg-config` / 共有ライブラリ** | 当面は `FetchContent` / `add_subdirectory`＋`celg::celg` で実用上十分。再配置テストやシンボル可視性の保守コストを今負わない。 | 外部利用者からシステム導入・パッケージ配布の要望が出たとき（静的 CMake パッケージから着手） |
| **英語ドキュメント本格整備**（英語契約仕様、`architecture.md` 英訳、`spec.md` 宣言再掲削減、`CONTRIBUTING.md`） | 仕様がまだ動く 0.x 段階で日英二重正本を持つと同期負債が跳ね上がる。現時点は英語ヘッダコメント＋英語 README 補強で必要十分。 | 外部コントリビュータや英語圏利用者が増え、API が安定したとき |
| **libFuzzer 導入** | 手書き境界試験＋差分オラクルが厚く、まずは決定論的複合操作列テストの方が全 OS・CI で低コストに再現できる。 | API が固まり、Linux Clang 任意ジョブで継続的ファズ運用を行う段階 |
| **Windows サンプル CI** | Windows コアは Debug/Release とも検証済み。SDL3 / SDL3_ttf＋DLL 配布の CI 維持コストが今期の優先度に見合わない。 | Windows 向けサンプルの動作保証を正式に約束するとき |
| **空間索引（Spatial Index）** | 想定規模（数百〜数千チャンク）で性能問題の実測がない。最適構造はヒットと遮蔽付きナビゲーションの双方を計測して決めるべき。 | 実測プロファイルでヒット／移動がボトルネックと判明したとき |
| **画面更新通知（Dirty Tracking）** | `celg` は `user_data` 変更を検知できず、更新粒度はホストごとに異なる。 | 常時更新・エディタ用途の実利用者が現れたとき |
| **`test_core.c` 大規模分割・ビットマップフォント共通化** | `test_core.c` は役割案内を添えれば追える。フォントは等幅と可変幅で幅の持ち方が異なる。 | 該当テスト群を大きく触るとき／3 つ目のグラフィカルサンプルを追加するとき |
| **細部 CI 強化**（`console_ui_smoke` の TTF 必須化、Emscripten `URL_HASH` 固定、全 Actions SHA 固定） | 現行動作に実害が小さい。 | 次回の CI・Web 依存バージョン更新時 |

---

### 区分 C：やらない項目（現状維持・範囲外）

| 項目 | 見送り理由 |
| :--- | :--- |
| **コアによる描画・描画順の強制** | `AGENTS.md` / `docs/architecture.md` のハード制約（描画完全分離）に反する。 |
| **グリッド共有の可変再入ガードフラグ** | `const celg_grid *` 同時読み取り安全と競合しデータ競合・誤検知を生む。TLS は暗黙グローバル状態禁止に反する。 |
| **チャンク作成関数（7 経路）の統合** | 入力型ごとに責務が分かれており、統合しても無視フィールド問題が 1 関数に集約されるだけ。ヘッダの選択表で解決する。 |
| **`tag` 検索 API** | 既存列挙＋`get_info` で記述可能。一意性や索引の契約をコアへ持ち込まない。 |
| **テストの失敗後一律続行** | 前提条件が壊れた後のカスケード誤報を増やすため、現行の早期終了を維持し、失敗時診断情報の出力を厚くする。 |
| **浮動小数への一律 epsilon 導入** | `pixel_rect ⊆ cell_rect * cell_size` の厳密包含不変条件を守る現行設計が正しい。 |
| **ローグライクのゲーム性拡張**（FOV・成長要素等） | API 検証・デモとしての役割を既に満たしており、コア品質向上に直結しない。 |
| **過去バージョン（`v0.1.0`/`v0.2.0`）の遡及タグ付け・レビュー履歴削除** | 過去ログの書き換えは不要。レビュー文書は冒頭に現在ステータスを追記するのみで十分。 |

---

## 3. 承認後の実行計画（作業分割とモデル／effort 割り当て案）

※ユーザー承認を得るまで実装・修正には一切着手しない。WP1〜WP5 は `docs/spec.md` や公開ヘッダを共有するため、原則**直列**で進める（同一 WP 内の独立した調査・テスト検証のみ必要に応じて並列化）。

| WP | 内容（対象 ID） | 担当エージェント | モデル / effort | 備考 |
| :--- | :--- | :--- | :--- | :--- |
| **WP1** | 軽量な API 一貫性・CMake 導入・UBSan 厳格化・文書整備（A1-1〜A1-5, A3-1 の CMake 部分, A3-3 の UBSan 前倒し） | Claude（実装）<br>Codex（軽量確認） | `claude-sonnet-5-6` (`medium`)<br>`gpt-6.2-sol` (`low`) | 公開 API 変更（`out_id` 緩和、`celg_status_name`）を含むため Claude は Sonnet 固定。UBSan `halt_on_error` をここで先入れし、Debug `nm` で可変シンボル不在も確認 |
| **WP2** | `celg_cursor_set_origin` 追加・契約明記・サンプル置換・C11 最小例（A2-2, A3-1 の最小例・CI 組み込み試験） | Claude（実装）<br>Codex（検証） | `claude-sonnet-5-6` (`medium`)<br>`gpt-6.3-astra` (`medium`) | 非二進セル寸法の上向き丸めテストを含む。最小例は `CELG_BUILD_TESTS` でビルドし `core-only` CI でも検証 |
| **WP3** | 優先度順照会 API `celg_grid_get_stack` 実装＋両レンダラ置換（A2-1） | Claude（実装）<br>Codex（独立監査・性質テスト） | `claude-opus-5-6` (`high`)<br>`gpt-6.3-astra` (`high`) | `celg_span` 同梱エントリ、追加確保なし min-heap＋heapsort、`hit_test_*_all` 整合性を高難度枠で厳密検証 |
| **WP4** | コールバック契約厳密化・テスト診断・複合操作列・CI 調整（A3-2, A3-3 の残り） | Codex（テスト・CI 主担当）<br>Claude（仕様・必要時補助） | `gpt-6.3-astra` (`high` / `medium`)<br>`claude-sonnet-5-6` (`medium`) | アロケータ再入全面禁止・計測/フィルタ正常系入れ子試験、リーク抑制の SDL サンプル限定、`test_edge_cases` 整理 |
| **WP5** | v0.4.0 版上げ・CHANGELOG・README/仕様最終同期・全体検証（A3-4） | Claude（文書同期）<br>Codex（最終回帰確認） | `claude-haiku-5-5` (`low`)<br>`gpt-6.2-sol` (`low`) | `debug` / `sanitize` / `release` / `core-only` の全プリセット確認 |

---

## 4. ユーザー確認結果（確定済み方針）

以下の 4 点についてユーザー承認を得て、本計画（v0.4.0 想定）の方針を確定した：

1. **優先度順の照会 API（`celg_grid_get_stack` 仮称）の導入**: **承認**。「描画順の強制ではなく、ヒット優先度順の重なり照会（`interactive == false` やモーダル遮蔽要素も含む）」として責務境界内に認め、`AGENTS.md` / `docs/architecture.md` への文言補足とともに v0.4.0 で導入する。
2. **`celg_cursor` の扱い**: **承認**。公開構造体を維持し、`celg_cursor_set_origin`（セル座標指定）の追加＋直接書き込み非サポート明記にとどめる（不透明化／型分割は v1.0 前の将来課題）。
3. **C11 最小サンプルの配置**: **承認**。`examples/minimal/` に C11 例外として配置し、`AGENTS.md` へ例外追記のうえ `CELG_BUILD_TESTS` で CTest 登録する。
4. **配布・CI・ファズのスコープ**: **承認**。v0.4.0 は `PROJECT_IS_TOP_LEVEL`＋`celg::celg`＋C11 組み込み確認に絞り、`install()`／パッケージ設定・Windows サンプル CI・libFuzzer は将来送りとする。

---

## 5. Round 2 相互確認ログ（計画レビュー）

| 担当 | モデル / effort | 判定 | 主な確認結果・反映事項 |
| :--- | :--- | :--- | :--- |
| **Codex (ChatGPT)** | `gpt-6.3-astra` / `medium` | 条件付き承認 → **反映済み** | ・A3-2 のアロケータ再入は `src/celg_grid.c:242-250`・`src/celg_chunk.c:464-466` の解放順序上、読み取りも全面禁止に修正。<br>・A2-1 の min-heap 構造（最下位を根・実格納数管理）・境界＆性質テスト条件・レンダラの全スパン反復による O(S²) 化回避を反映。<br>・UBSan の WP1 前倒し、C11 最小例の `TESTS` 側登録＋SDL ラベル限定リーク抑制、`float` 積の `inf` 非必須化を反映。 |
| **Claude** | `claude-sonnet-5-6` / `medium` | 条件付き承認 → **反映済み** | ・A3-2 のアロケータ読み取り禁止（`src/celg_grid.c:75` `realloc` 中の未更新ポインタ）を独立に指摘→反映。<br>・A2-1 の `celg_stack_entry` へ `celg_span span` を同梱する改善案、モーダル同 layer 要素の明記、性質テストの厳密フィルタ条件を反映。<br>・A2-2 の `PIXEL_CONTINUOUS` 時スナップ仕様（`cell_w/h == 0` エラー、X/Y 上向き丸め、`current_line_height_px` リセット）を明記。<br>・WP1 の Sonnet 固定、WP2〜4 直列明記、v0.4.0 版上げ・CHANGELOG・spec §9 同期（WP5）を追加。 |
| **Gemini (リーダー)** | Gemini | **承認（統合完了）** | 両者の条件付き承認事項をすべて本計画書へ反映し、矛盾・抜け漏れ・過剰対応がないことを確認。実装・修正には未着手（新規ドキュメント作成のみ）。ユーザー確認 4 問の回答をもって v0.4.0 着手可否を確定する。 |
