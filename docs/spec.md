# celg Phase 1〜3 詳細 API・データ構造仕様書

本ドキュメントは、描画非依存のセルベース・レイアウト＆空間ナビゲーション管理ライブラリ **`celg`（Cell Grid）** の **Phase 1〜3 を経て v0.4.0 時点で実装済み** の範囲における詳細 API・データ構造・挙動契約を定義します。

設計コンセプト・責務境界については [`architecture.md`](architecture.md) を参照してください。本仕様書と実装に差異が生じた場合は、実際のコード・ビルド・テスト結果を正として同期更新します。

---

## 1. 基本規約

* **言語標準**: コアライブラリ（`include/celg/`, `src/`）は純粋な **ISO C11**（`CMAKE_C_EXTENSIONS OFF`）。
* **外部依存ゼロ**: 公開ヘッダ `include/celg/celg.h` がインクルードするのは `<stdbool.h>`, `<stddef.h>`, `<stdint.h>` のみ。OS 固有ヘッダ・描画ライブラリ・フォントライブラリをコアに一切含めない。
* **C++ 互換**: 公開ヘッダは `#ifdef __cplusplus extern "C" { #endif` / `#ifdef __cplusplus } #endif` ガードを備える。マクロ・定数も C11 / C++20 の双方で警告なくコンパイルできること。
* **命名規則**: すべての公開シンボル・型・列挙子・マクロの接頭辞を `celg_` または `CELG_` に統一する。
* **暗黙のグローバル状態禁止**: すべての実行時状態は明示的な `celg_grid` インスタンス内に閉じ込める。
* **座標系**:
  * 左上 `(0, 0)` を原点とし、右方向が `+X`、下方向が `+Y`。
  * セル座標は整数 `int32_t`、ピクセル座標は `float`。
  * 矩形 `(x, y, w, h)` は半開区間 `[x, x + w) × [y, y + h)` を表す。
* **バージョン定数**:
  * `CELG_VERSION_MAJOR = 0`, `CELG_VERSION_MINOR = 4`, `CELG_VERSION_PATCH = 0`
* **スレッド安全性**:
  * 異なる `celg_grid` インスタンス同士は独立して並列操作可能（グローバル状態を持たないため）。
  * 同一 `celg_grid` インスタンスに対する書き込みは呼び出し側で排他制御すること。読み取り専用 API（`const celg_grid *`）同士の同時呼び出しは安全。

---

## 2. ステータス・ハンドル・基本型

### 2.1 ステータスコード（`celg_status`）

```c
typedef enum celg_status {
    CELG_OK = 0,
    CELG_ERR_INVALID_ARG = 1,
    CELG_ERR_INVALID_HANDLE = 2,
    CELG_ERR_OUT_OF_MEMORY = 3,
    CELG_ERR_OUT_OF_BOUNDS = 4,
    CELG_ERR_UNSUPPORTED = 5,
    CELG_ERR_BUFFER_TOO_SMALL = 6
} celg_status;

const char *celg_status_name(celg_status status);
```

* `celg_status_name`:
  * 定義済みの値には列挙子名そのもの（`"CELG_OK"`、`"CELG_ERR_INVALID_ARG"` など）を返す。
  * それ以外の値には `"CELG_STATUS_UNKNOWN"` を返す。
  * 戻り値は常に非 `NULL` の静的文字列であり、呼び出し側は解放・変更しないこと。

### 2.2 世代付きハンドル（`celg_group_id`, `celg_chunk_id`）

```c
typedef struct celg_group_id {
    uint32_t index;
    uint32_t generation;
} celg_group_id;

typedef struct celg_chunk_id {
    uint32_t index;
    uint32_t generation;
} celg_chunk_id;
```

* `index == 0` は常に無効値（`NONE`）を表す。
* 有効なハンドルは常に `index >= 1` かつ `generation >= 1`。
* スロットが破棄・クリアされるたびに該当スロットの `generation` をインクリメントする。`UINT32_MAX` から桁上がりする場合は `0` をスキップして `1` に戻す。
* 互換マクロ・インライン関数:
  * `CELG_GROUP_NONE`（`{0u, 0u}` 相当。C++20 と C11 の双方で安全に使えるよう `#ifdef __cplusplus` 分岐する）
  * `CELG_CHUNK_NONE`（`{0u, 0u}` 相当）
  * `static inline bool celg_group_id_is_none(celg_group_id id)`（`id.index == 0u`）
  * `static inline bool celg_group_id_eq(celg_group_id a, celg_group_id b)`
  * `static inline bool celg_chunk_id_is_none(celg_chunk_id id)`（`id.index == 0u`）
  * `static inline bool celg_chunk_id_eq(celg_chunk_id a, celg_chunk_id b)`

### 2.3 座標・矩形

```c
typedef struct celg_cell_pos {
    int32_t x;
    int32_t y;
} celg_cell_pos;

typedef struct celg_rect_i32 {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
} celg_rect_i32;

typedef struct celg_rect_f32 {
    float x;
    float y;
    float w;
    float h;
} celg_rect_f32;

typedef struct celg_vec2_f32 {
    float x;
    float y;
} celg_vec2_f32;
```

### 2.4 カスタムアロケータ（`celg_allocator`）

```c
typedef struct celg_allocator {
    void *(*alloc)(size_t size, void *user_ctx);
    void *(*realloc)(void *ptr, size_t old_size, size_t new_size, void *user_ctx);
    void (*free)(void *ptr, size_t size, void *user_ctx);
    void *user_ctx;
} celg_allocator;
```

* `alloc`, `realloc`, `free` の **すべてが `NULL`** の場合、標準の `malloc` / `realloc` / `free` を使用する（`user_ctx` は無視）。
* 一部の関数ポインタのみ `NULL`（部分的指定）の場合は `CELG_ERR_INVALID_ARG` を返す。
* カスタムアロケータの契約:
  * `alloc` / `realloc` / `free` の実行中は、別名経由も含め、処理中のグリッドへの再入を全面禁止する（読み取り・変更・破棄すべて）。再確保や破棄の途中では内部状態が不整合になり、解放済み領域を参照するおそれがある。
  * `alloc` / `realloc` が返すポインタは `_Alignof(max_align_t)` 以上のアライメントを満たすこと。
  * コア側は新規確保に `alloc` を使い（`realloc(NULL, ...)` を呼ばない）、`realloc` および `free` には常に直前の割当と一致する `old_size` / `size` を渡す。
  * 要素数計算では必ずサイズオーバーフローを検証し、オーバーフロー時は `CELG_ERR_OUT_OF_MEMORY`（または引数不正なら `CELG_ERR_INVALID_ARG`）を返す。

---

## 3. Phase 1〜3 共通列挙型と `Span` 受け皿

将来の破壊的変更を避けるため、Phase 2/3 向けの列挙値・型・`celg_span` 構造体は Phase 1 の時点から公開ヘッダに定義してきた。現在は Phase 1〜3 のすべてが実装済みである。

```c
typedef enum celg_layout_mode {
    CELG_LAYOUT_CELL_SNAP = 0,
    CELG_LAYOUT_PIXEL_CONTINUOUS = 1 /* Phase 3: ピクセル連続配置＋占有セル逆算 */
} celg_layout_mode;

typedef enum celg_wrap_mode {
    CELG_WRAP_NONE = 0,
    CELG_WRAP_CELL = 1 /* Phase 2: セル境界での右端折り返し */
} celg_wrap_mode;

typedef enum celg_line_advance_mode {
    CELG_LINE_ADVANCE_MAX_HEIGHT = 0,    /* デフォルト: 行内最大高さ（CELL_SNAP: セル、PIXEL_CONTINUOUS: px） */
    CELG_LINE_ADVANCE_FIXED = 1,         /* 固定行送り（CELL_SNAP: line_height、PIXEL_CONTINUOUS: line_height * cell_h） */
    CELG_LINE_ADVANCE_CELL_ROW_SNAP = 2  /* PIXEL_CONTINUOUS: 改行後を ceil(y / cell_h) * cell_h へスナップ */
} celg_line_advance_mode;

typedef enum celg_overlap_policy {
    CELG_OVERLAP_LATER_WINS = 0,  /* デフォルト: 後配置優先 */
    CELG_OVERLAP_EARLIER_WINS = 1 /* 先配置優先 */
} celg_overlap_policy;

typedef enum celg_group_overlap_policy {
    CELG_GROUP_OVERLAP_INHERIT = 0,      /* デフォルト: グリッドの overlap_policy を継承 */
    CELG_GROUP_OVERLAP_LATER_WINS = 1,   /* このグループ内は後配置優先 */
    CELG_GROUP_OVERLAP_EARLIER_WINS = 2  /* このグループ内は先配置優先 */
} celg_group_overlap_policy;

typedef enum celg_dir {
    CELG_DIR_N = 0,
    CELG_DIR_NE = 1,
    CELG_DIR_E = 2,
    CELG_DIR_SE = 3,
    CELG_DIR_S = 4,
    CELG_DIR_SW = 5,
    CELG_DIR_W = 6,
    CELG_DIR_NW = 7
} celg_dir;

typedef enum celg_hit_kind {
    CELG_HIT_NONE = 0,             /* グリッド外など */
    CELG_HIT_EMPTY_CELL = 1,       /* グリッド内の空きセル */
    CELG_HIT_GROUP_BACKGROUND = 2, /* 不透明グループの余白セル */
    CELG_HIT_CHUNK = 3             /* チャンク占有セル */
} celg_hit_kind;

typedef enum celg_nav_scope {
    CELG_NAV_SCOPE_ALL = 0,
    CELG_NAV_SCOPE_GROUP = 1
} celg_nav_scope;
```

### 3.1 サイズ計測コールバック型

```c
typedef struct celg_measure_result {
    float width_px;
    float height_px;
    float advance_x_px; /* CELG_LAYOUT_CELL_SNAP では無視。PIXEL_CONTINUOUS では送り幅（0 時は width_px） */
    size_t elem_count;
} celg_measure_result;

typedef celg_status (*celg_measure_fn)(
    const void *user_data,
    size_t user_data_size,
    size_t elem_offset,
    size_t elem_count,
    float available_width_px,
    celg_measure_result *out_result,
    void *ctx
);
```

計測関数は呼び出し側の `ctx` を更新でき、対象グリッドの読み取り専用 API を呼び出せる。別名経由も含め、対象グリッドの変更・破棄は禁止する。計測中は対象カーソル、記述子、入力データの寿命と内容を保つこと（§6.2）。

### 3.2 スパン（`celg_span`）

```c
typedef struct celg_span {
    celg_rect_i32 cell_rect;
    celg_rect_f32 pixel_rect;
    size_t elem_offset;
    size_t elem_length;
} celg_span;
```

* Phase 2〜3 では 1 チャンクが 1 個以上のスパン（`span_count >= 1`）を保持する。
* `CELG_LAYOUT_CELL_SNAP` では、`pixel_rect` は `{ cell_rect.x * cell_w, cell_rect.y * cell_h, cell_rect.w * cell_w, cell_rect.h * cell_h }`。
* `CELG_LAYOUT_PIXEL_CONTINUOUS` では、`pixel_rect` は精密なピクセル矩形として保持され、`cell_rect` は `celg_pixel_rect_to_cells` により逆算される。
* 極端なセル寸法（`FLT_MAX` など）で `cell_rect.w * cell_w` 等の積が `float` の範囲を超える場合、`pixel_rect` の値が `inf` になることがある。

---

## 4. グリッド管理 API

```c
typedef struct celg_grid celg_grid;

typedef struct celg_grid_config {
    int32_t cols;
    int32_t rows;
    float cell_w;
    float cell_h;
    celg_overlap_policy overlap_policy;
    celg_allocator allocator;
} celg_grid_config;

typedef struct celg_grid_metrics {
    int32_t cols;
    int32_t rows;
    float cell_w;
    float cell_h;
    float total_width_px;
    float total_height_px;
} celg_grid_metrics;

celg_grid_config celg_grid_config_default(void);

celg_status celg_grid_create(const celg_grid_config *config, celg_grid **out_grid);
void celg_grid_destroy(celg_grid *grid);
void celg_grid_clear(celg_grid *grid);

celg_status celg_grid_resize(
    celg_grid *grid,
    int32_t cols,
    int32_t rows,
    float cell_w,
    float cell_h
);
celg_status celg_grid_get_metrics(const celg_grid *grid, celg_grid_metrics *out_metrics);
celg_status celg_grid_set_overlap_policy(celg_grid *grid, celg_overlap_policy policy);
celg_status celg_grid_get_overlap_policy(const celg_grid *grid, celg_overlap_policy *out_policy);
celg_status celg_grid_set_modal_group(celg_grid *grid, celg_group_id group);
celg_status celg_grid_get_modal_group(const celg_grid *grid, celg_group_id *out_group);
```

### 4.1 契約・バリデーション

* `celg_grid_config_default()`:
  * `cols = 80`, `rows = 24`, `cell_w = 16.0f`, `cell_h = 16.0f`, `overlap_policy = CELG_OVERLAP_LATER_WINS`, `allocator = {0}`（標準アロケータ）。
* `celg_grid_create` / `celg_grid_resize`:
  * `cols <= 0 || rows <= 0 || !(cell_w > 0.0f) || !(cell_h > 0.0f)` または `cell_w` / `cell_h` が NaN・Inf の場合は `CELG_ERR_INVALID_ARG`。
  * `celg_grid_create` で `overlap_policy` が未定義値、または `allocator` が部分指定の場合も `CELG_ERR_INVALID_ARG`。
  * `celg_grid_create` が失敗した場合、`out_grid != NULL` であれば `*out_grid = NULL` を書き込む。
  * `celg_grid_resize` は既存グループおよびチャンクを破棄せず、`CELG_LAYOUT_CELL_SNAP` チャンクは `cell_rect` → `pixel_rect` を再計算し、`CELG_LAYOUT_PIXEL_CONTINUOUS` チャンクは `pixel_rect` → `cell_rect` を再逆算する。再逆算が 1 件でも `int32_t` 範囲を超える場合は、グリッド寸法も既存チャンクも変更せず `CELG_ERR_OUT_OF_BOUNDS` を返す（トランザクション性）。
  * 正の有限値であればセル寸法に上限は設けない。`cols * cell_w` / `rows * cell_h` が `float` の範囲を超える場合（`cell_w = FLT_MAX` など）、`total_width_px` / `total_height_px` が `inf` になることがある。`cell_rect` との積である `pixel_rect` も同様（§3.2）。
* `celg_grid_destroy(NULL)` および `celg_grid_clear(NULL)` は安全な no-op。
* `celg_grid_clear`:
  * 全グループ・全チャンクを破棄し、`user_data` 等の確保済みメモリを解放する。モーダルグループ設定も `CELG_GROUP_NONE` へ解除する。
  * スロットの `generation` は**リセットせずインクリメント**し、クリア前に発行された全ハンドルを確実に無効化する。
  * `overlap_policy` やグリッド寸法（`cols`, `rows`, `cell_w`, `cell_h`）は保持する。
* `celg_grid_set_overlap_policy`: 未定義列挙値は `CELG_ERR_INVALID_ARG`。
* `celg_grid_set_modal_group` / `celg_grid_get_modal_group`:
  * `CELG_GROUP_NONE` を渡すとモーダル制限を解除する。非 `NONE` で無効なグループハンドルは `CELG_ERR_INVALID_HANDLE`。
  * モーダル指定中のグループが `celg_group_destroy` または `celg_grid_clear` で破棄された場合、自動的に `CELG_GROUP_NONE` へ解除する。
  * モーダルグループ `M` が設定されており `M.visible == true` の間、ヒットテスト（§7）および方向ナビゲーション（§8）は、`M` 自身および `layer > M.layer` のグループ／チャンクのみを対象とする（`M.visible == false` の間はモーダル遮断を行わない）。

---

## 5. グループ管理 API

```c
typedef struct celg_group_desc {
    celg_rect_i32 bounds;
    int32_t layer;
    bool visible;
    bool opaque;
    celg_layout_mode layout_mode;
    celg_wrap_mode wrap_mode;
    uint64_t tag;
    celg_group_overlap_policy overlap_policy;
} celg_group_desc;

typedef struct celg_group_info {
    celg_group_id id;
    celg_rect_i32 bounds;
    celg_rect_i32 effective_bounds;
    int32_t layer;
    bool visible;
    bool opaque;
    celg_layout_mode layout_mode;
    celg_wrap_mode wrap_mode;
    uint64_t order_seq;
    uint64_t tag;
    size_t chunk_count;
    celg_group_overlap_policy overlap_policy;
} celg_group_info;

celg_group_desc celg_group_desc_default(void);

celg_status celg_group_create(
    celg_grid *grid,
    const celg_group_desc *desc,
    celg_group_id *out_id
);
celg_status celg_group_destroy(celg_grid *grid, celg_group_id id);
celg_status celg_group_clear_chunks(celg_grid *grid, celg_group_id id);
bool celg_group_is_valid(const celg_grid *grid, celg_group_id id);

celg_status celg_group_get_info(
    const celg_grid *grid,
    celg_group_id id,
    celg_group_info *out_info
);
celg_status celg_group_set_bounds(celg_grid *grid, celg_group_id id, celg_rect_i32 bounds);
celg_status celg_group_set_layer(celg_grid *grid, celg_group_id id, int32_t layer);
celg_status celg_group_set_visible(celg_grid *grid, celg_group_id id, bool visible);
celg_status celg_group_set_opaque(celg_grid *grid, celg_group_id id, bool opaque);
celg_status celg_group_set_layout_mode(celg_grid *grid, celg_group_id id, celg_layout_mode layout_mode);
celg_status celg_group_set_wrap_mode(celg_grid *grid, celg_group_id id, celg_wrap_mode wrap_mode);
celg_status celg_group_set_overlap_policy(
    celg_grid *grid,
    celg_group_id id,
    celg_group_overlap_policy policy
);
celg_status celg_group_bring_to_front(celg_grid *grid, celg_group_id id);

size_t celg_grid_group_count(const celg_grid *grid);
celg_status celg_grid_get_groups(
    const celg_grid *grid,
    celg_group_id *out_ids,
    size_t capacity,
    size_t *out_total
);
```

### 5.1 契約・バリデーション

* `celg_group_desc_default()`:
  * `bounds = {0, 0, 0, 0}`（グリッド全体）, `layer = 0`, `visible = true`, `opaque = false`, `layout_mode = CELG_LAYOUT_CELL_SNAP`, `wrap_mode = CELG_WRAP_NONE`, `tag = 0`, `overlap_policy = CELG_GROUP_OVERLAP_INHERIT`。
* `bounds` 検証と `effective_bounds`:
  * `bounds.w == 0 && bounds.h == 0` はグリッド全体 `[0, 0, cols, rows)` を意味する（`effective_bounds` には `{0, 0, cols, rows}` を設定する）。
  * `bounds.w < 0 || bounds.h < 0`、または片方のみ `0`（`w == 0 && h > 0` や `w > 0 && h == 0`）は `CELG_ERR_INVALID_ARG`。
  * `bounds.w > 0 && bounds.h > 0` の場合、`effective_bounds` は `bounds` とそのまま一致させる。グリッド外への一部はみ出しは許容する（ヒット判定・ナビゲーションのスコープ矩形はグリッド `[0, 0, cols, rows)` との交差で評価する）。
* `layout_mode` / `wrap_mode` / `overlap_policy`:
  * `layout_mode`: Phase 3 で `CELG_LAYOUT_CELL_SNAP` および `CELG_LAYOUT_PIXEL_CONTINUOUS` の双方を受理する。それ以外の未定義列挙値は `CELG_ERR_INVALID_ARG`。
  * `wrap_mode`: Phase 2 以降、`CELG_WRAP_NONE` および `CELG_WRAP_CELL` の双方を受理する。それ以外の未定義列挙値は `CELG_ERR_INVALID_ARG`。
  * `overlap_policy`: `CELG_GROUP_OVERLAP_INHERIT` / `CELG_GROUP_OVERLAP_LATER_WINS` / `CELG_GROUP_OVERLAP_EARLIER_WINS` を受理する。未定義値は `CELG_ERR_INVALID_ARG`。
  * `celg_group_set_layout_mode` / `celg_group_set_wrap_mode` / `celg_group_set_overlap_policy`: 無効ハンドルは `CELG_ERR_INVALID_HANDLE`、未定義列挙値は `CELG_ERR_INVALID_ARG`。`layout_mode` / `wrap_mode` 変更は以降に `celg_cursor_init_in_group` で初期化するカーソルに反映され、配置済みチャンクは変更しない。`overlap_policy` 変更は以降のヒットテスト・遮蔽・ナビゲーションに即時反映される。
* `celg_group_create`:
  * 単調増加シーケンス `order_seq` を発番する。`out_id == NULL` を許容する（ID を保持しない配置を許可）。失敗時、`out_id != NULL` なら `CELG_GROUP_NONE` を書き込む。
* スロット数の上限:
  * グループ・チャンクの各スロット数は最大 `UINT32_MAX - 1`。上限を超える作成は `CELG_ERR_OUT_OF_MEMORY`。
* `order_seq` の枯渇と再採番:
  * `order_seq` はグループとチャンクで共有する。`UINT64_MAX` を発番し終えた場合、次の発番（作成・前面化）の直前に、生存中の全グループ・全チャンクの `order_seq` を相対順を保ったまま `1..N` に再採番する（追加のメモリ確保は行わず、失敗しない）。
  * 再採番をまたいで、以前に取得した `order_seq` の値を現在の値と比較してはならない。
* `celg_group_destroy`:
  * 所属する全チャンクも破棄し、グループおよび各チャンクスロットの `generation` をインクリメントする。モーダルグループ指定中であれば自動的に `CELG_GROUP_NONE` へ解除する。
  * 無効ハンドル時は `CELG_ERR_INVALID_HANDLE`。
* `celg_group_clear_chunks`:
  * グループ自体は維持し、所属する全チャンクのみ破棄（各チャンクの `generation` をインクリメント）する。
* `celg_group_bring_to_front`:
  * グループの `order_seq` を新しい単調増加値に更新する（`layer` は変更しない）。
* `celg_grid_get_groups`（および同型の配列取得 API 共通規則）:
  * `grid == NULL` は `CELG_ERR_INVALID_ARG`。
  * `out_ids == NULL && capacity > 0` は `CELG_ERR_INVALID_ARG`。
  * `out_ids == NULL && capacity == 0` の場合、件数照会のみ行い `out_total != NULL` なら総数を書き込んで `CELG_OK` を返す。
  * `out_ids != NULL && capacity < total` の場合、先頭 `capacity` 件を書き込み、`out_total != NULL` なら総数を書き込んで `CELG_ERR_BUFFER_TOO_SMALL` を返す。
  * `out_ids != NULL && capacity >= total` の場合、全件を書き込み、`out_total != NULL` なら総数を書き込んで `CELG_OK` を返す。
  * 列挙順はスロット番号順とし、スロット再利用後は作成順・描画順と一致しない（順序が必要な場合はホスト側で `layer` / `order_seq` を基準に整列するか、`celg_grid_get_stack`（§7.4）を用いる）。

---

## 6. チャンク管理＆カーソル配置 API

```c
typedef struct celg_chunk_desc {
    celg_group_id group;
    celg_rect_i32 cell_rect;
    size_t elem_offset;
    size_t elem_length;
    bool visible;
    bool interactive;
    const void *user_data;
    size_t user_data_size;
    uint64_t tag;
    int32_t z_order;
} celg_chunk_desc;

typedef struct celg_chunk_info {
    celg_chunk_id id;
    celg_group_id group;
    celg_rect_i32 cell_rect;
    celg_rect_f32 pixel_rect;
    size_t span_count;
    size_t user_data_size;
    bool visible;
    bool interactive;
    uint64_t order_seq;
    uint64_t tag;
    int32_t z_order;
    celg_layout_mode layout_mode;
} celg_chunk_info;

celg_chunk_desc celg_chunk_desc_default(void);

celg_status celg_chunk_create(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_chunk_id *out_id
);
celg_status celg_chunk_create_from_pixels(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    float width_px,
    float height_px,
    celg_chunk_id *out_id
);
celg_status celg_chunk_create_spans(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
);
celg_status celg_pixel_rect_to_cells(
    const celg_grid *grid,
    celg_rect_f32 pixel_rect,
    celg_rect_i32 *out_cell_rect
);
celg_status celg_chunk_create_pixel_rect(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    celg_rect_f32 pixel_rect,
    celg_chunk_id *out_id
);
celg_status celg_chunk_create_pixel_spans(
    celg_grid *grid,
    const celg_chunk_desc *desc,
    const celg_span *spans,
    size_t span_count,
    celg_chunk_id *out_id
);
celg_status celg_chunk_destroy(celg_grid *grid, celg_chunk_id id);
bool celg_chunk_is_valid(const celg_grid *grid, celg_chunk_id id);

celg_status celg_chunk_get_info(
    const celg_grid *grid,
    celg_chunk_id id,
    celg_chunk_info *out_info
);
celg_status celg_chunk_get_spans(
    const celg_grid *grid,
    celg_chunk_id id,
    celg_span *out_spans,
    size_t capacity,
    size_t *out_total
);

const void *celg_chunk_user_data(
    const celg_grid *grid,
    celg_chunk_id id,
    size_t *out_size
);
void *celg_chunk_user_data_mut(
    celg_grid *grid,
    celg_chunk_id id,
    size_t *out_size
);
celg_status celg_chunk_set_user_data(
    celg_grid *grid,
    celg_chunk_id id,
    const void *user_data,
    size_t user_data_size
);

celg_status celg_chunk_set_cell_rect(
    celg_grid *grid,
    celg_chunk_id id,
    celg_rect_i32 cell_rect
);
celg_status celg_chunk_set_pixel_rect(
    celg_grid *grid,
    celg_chunk_id id,
    celg_rect_f32 pixel_rect
);
celg_status celg_chunk_set_z_order(celg_grid *grid, celg_chunk_id id, int32_t z_order);
celg_status celg_chunk_set_visible(celg_grid *grid, celg_chunk_id id, bool visible);
celg_status celg_chunk_set_interactive(celg_grid *grid, celg_chunk_id id, bool interactive);
celg_status celg_chunk_bring_to_front(celg_grid *grid, celg_chunk_id id);

size_t celg_grid_chunk_count(const celg_grid *grid);
celg_status celg_grid_get_chunks(
    const celg_grid *grid,
    celg_chunk_id *out_ids,
    size_t capacity,
    size_t *out_total
);
size_t celg_group_chunk_count(const celg_grid *grid, celg_group_id group);
celg_status celg_group_get_chunks(
    const celg_grid *grid,
    celg_group_id group,
    celg_chunk_id *out_ids,
    size_t capacity,
    size_t *out_total
);
```

### 6.1 契約・バリデーション

* `celg_chunk_desc_default()`:
  * `group = CELG_GROUP_NONE`, `cell_rect = {0, 0, 1, 1}`, `elem_offset = 0`, `elem_length = 0`, `visible = true`, `interactive = true`, `user_data = NULL`, `user_data_size = 0`, `tag = 0`, `z_order = 0`。
* `desc->group`:
  * `celg_group_id_is_none(desc->group)` でない場合、有効なグループハンドルでなければ `CELG_ERR_INVALID_HANDLE`。
* `desc->cell_rect` および `celg_chunk_set_cell_rect`:
  * `w <= 0 || h <= 0` は `CELG_ERR_INVALID_ARG`。
  * グリッド範囲外への配置や部分的なはみ出しは許容する。ヒットテスト・遮蔽判定はグリッド `[0, cols) × [0, rows)` との交差で行う。
  * `cell_rect.x + cell_rect.w` や `cell_rect.y + cell_rect.h` の計算は `int64_t` で行い、符号付きオーバーフロー（UB）を起こさない。
* `celg_chunk_create_from_pixels`:
  * `width_px` または `height_px` が NaN・Inf・負値（`< 0.0f`）の場合は `CELG_ERR_INVALID_ARG`。
  * セル境界スナップ切り上げ算出: `cells_w = max(1, ceil(width_px / cell_w))`, `cells_h = max(1, ceil(height_px / cell_h))`（`0.0f` 指定時も最低 1 セル）。
  * 除算は `ceil` の前に両オペランドを `double` に拡張して行う。結果のセル範囲（`cells * cell_size`、`double` 評価）は要求ピクセル寸法を必ず覆う。
  * 算出結果が `INT32_MAX` を超える場合は `CELG_ERR_OUT_OF_BOUNDS`。
  * `desc->cell_rect.x`, `desc->cell_rect.y` を左上セル位置とし、`{x, y, cells_w, cells_h}` でチャンクを生成する（`desc->cell_rect.w` / `h` は無視する）。
* `user_data` コピー保持とアライメント・強い例外安全性:
  * `user_data_size > 0 && user_data == NULL` は `CELG_ERR_INVALID_ARG`。
  * `user_data_size == 0` のときは `user_data` の値にかかわらずコピーせずサイズ 0 として扱う（`celg_chunk_user_data` / `celg_chunk_user_data_mut` は `NULL` を返し、`out_size != NULL` なら `0` を格納する）。
  * コアが保持する `user_data` の内部領域は、`_Alignof(max_align_t)` 以上のアライメントを保証する。
  * `celg_chunk_set_user_data` は、新規バッファ確保（`user_data_size > 0` のとき）および内容コピーに成功してから旧バッファを破棄・差し替える。失敗時（`CELG_ERR_INVALID_ARG` / `CELG_ERR_OUT_OF_MEMORY` 等）は既存の `user_data` およびサイズを一切破壊しない。
* `celg_chunk_user_data` / `celg_chunk_user_data_mut`:
  * `grid == NULL` または無効な `id` の場合は `NULL` を返し、`out_size != NULL` なら `0` を格納する。
* `celg_chunk_create_spans`:
  * `spans == NULL || span_count == 0`、または各 `spans[i].cell_rect.w <= 0 || spans[i].cell_rect.h <= 0` は `CELG_ERR_INVALID_ARG`。
  * `out_id == NULL` を許容する（失敗時、`out_id != NULL` なら `CELG_CHUNK_NONE` を書き込む）。
  * Phase 2（`CELG_LAYOUT_CELL_SNAP`）では、各スパンの `pixel_rect` は `spans[i].cell_rect` と `(cell_w, cell_h)` からコア側で再算出して格納する。
  * `celg_chunk_info.span_count` は実スパン数（`>= 1`）、`celg_chunk_info.cell_rect` は全スパンの外接セル矩形（`int64_t` で計算し、外接幅または高さが `INT32_MAX` を超える場合は `CELG_ERR_OUT_OF_BOUNDS` として作成を拒否する）。`celg_chunk_info.pixel_rect` は外接 `cell_rect` から算出する。
  * 単一スパン（`span_count == 1`）はチャンクスロット内にインライン保持して追加確保を行わず、`span_count > 1` の場合のみグリッドのアロケータで動的確保する。
  * `span_count * sizeof(celg_span)` が `size_t` をオーバーフローする場合は、配列を読み取らず `CELG_ERR_OUT_OF_MEMORY` を返す。
* `celg_pixel_rect_to_cells`:
  * `grid == NULL || out_cell_rect == NULL`、または `pixel_rect` のいずれかが NaN・Inf、または `pixel_rect.w < 0.0f || pixel_rect.h < 0.0f` は `CELG_ERR_INVALID_ARG`。
  * `double` 精度で `x0 = floor(px.x / cell_w)` を算出し、`px.w == 0.0f` または `double` 加算で端点が一致する極小幅の場合は `x1 = x0 + 1.0`（最低 1 セル）、そうでなければ `x1 = ceil((px.x + px.w) / cell_w)` とし、カバレッジガード（`x1 * cell_w < px.x + px.w` なら `x1 += 1.0`）を適用する（Y 軸も同様）。
  * `x0`, `y0`, `x1 - x0`, `y1 - y0` のいずれかが `int32_t` 範囲外または幅・高さが `INT32_MAX` を超える場合は `CELG_ERR_OUT_OF_BOUNDS`。
  * 厳密包含不変条件（`pixel_rect ⊆ cell_rect * cell_size`）を守るため丸め許容誤差は設けない。そのため `13.3` や `1.1` など 2 進浮動小数で厳密表現できない `cell_h` と `CELG_LINE_ADVANCE_CELL_ROW_SNAP` を組み合わせた場合、ちょうど 1 セル高の要素でも行境界の 1-ULP 切り上げにより `cell_rect.h == 2` と逆算されることがある（精密ピクセルヒットテスト `celg_hit_test_pixel` には影響しない）。
* `celg_chunk_create_pixel_rect` / `celg_chunk_create_pixel_spans`:
  * `layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS` のチャンクを作成する。`desc->cell_rect` は無視する。
  * 各スパンの `pixel_rect` を検証（NaN・Inf 不可、`w >= 0 && h >= 0`）し、`celg_pixel_rect_to_cells` で `cell_rect` を逆算する。
  * `celg_chunk_info.pixel_rect` は全スパンの `pixel_rect` の外接矩形、`celg_chunk_info.cell_rect` は全スパンの `cell_rect` の外接矩形（外接幅/高さが `INT32_MAX` 超なら `CELG_ERR_OUT_OF_BOUNDS`）。
  * 複数スパンの場合、`celg_chunk_info.pixel_rect` の幅・高さは、`double` 精度の半開区間が全スパンの右端・下端を覆う最小の `float` へ上向きに丸める（`FLT_MAX` を超える場合は `inf`）。単一スパンでは `pixel_rect` をそのまま保持する。
  * `out_id == NULL` 許容。`span_count == 1` はインライン保持、`span_count * sizeof(celg_span)` オーバーフローは `CELG_ERR_OUT_OF_MEMORY`。確保順序（`user_data` → スパン配列 → スロット拡張）と失敗時ロールバックは `celg_chunk_create_spans` と同じ。
* `celg_chunk_set_cell_rect`:
  * 複数スパンを持つチャンクに対しても使用可能とし、先頭スパンの `elem_offset` / `elem_length` を維持した `CELG_LAYOUT_CELL_SNAP` の単一スパン（`span_count = 1`）へリセットして、動的確保していたスパン配列を解放する。
* `celg_chunk_set_pixel_rect`:
  * `pixel_rect` を検証・逆算し、先頭スパンの `elem_offset` / `elem_length` を維持した `CELG_LAYOUT_PIXEL_CONTINUOUS` の単一スパン（`span_count = 1`）へリセットして、動的確保していたスパン配列を解放する。
* `celg_chunk_set_z_order`:
  * 同一明示グループ内でのローカル優先度 `z_order` を更新する（大きいほど優先）。無効ハンドルは `CELG_ERR_INVALID_HANDLE`。`CELG_GROUP_NONE` 所属チャンクでも値は保持するが、優先度比較には影響しない。
* `celg_chunk_create` / `celg_chunk_create_from_pixels` 失敗時:
  * `out_id == NULL` を許容する（`celg_cursor_put_cells` / `celg_cursor_put_measured` も同様）。失敗時、`out_id != NULL` なら `CELG_CHUNK_NONE` を書き込む。
* `celg_group_chunk_count`:
  * `grid == NULL` または無効な `group` の場合は `0` を返す。
* `celg_group_get_chunks`:
  * 無効な `group` の場合は `CELG_ERR_INVALID_HANDLE`。それ以外は `celg_grid_get_groups` と同じ配列取得規則。
* `celg_chunk_get_spans`:
  * 無効な `id` の場合は `CELG_ERR_INVALID_HANDLE`。それ以外は `celg_grid_get_groups` と同じ配列取得規則。
* `celg_chunk_bring_to_front`:
  * チャンクの `order_seq` を新しい単調増加値に更新する。
* スロット数の上限（`UINT32_MAX - 1`）と `order_seq` 枯渇時の再採番は §5.1 と同じ規則に従う。

### 6.2 カーソル配置・計測折り返し API（`celg_cursor`）

```c
typedef struct celg_cursor {
    celg_cell_pos origin;
    celg_cell_pos pos;
    int32_t line_height;
    int32_t current_line_height;
    celg_rect_i32 bounds;
    celg_wrap_mode wrap_mode;
    celg_line_advance_mode advance_mode;
    celg_layout_mode layout_mode;
    celg_vec2_f32 origin_px;
    celg_vec2_f32 pos_px;
    float current_line_height_px;
    celg_rect_f32 bounds_px;
    float cell_w;
    float cell_h;
} celg_cursor;

celg_status celg_cursor_init(
    celg_cursor *cursor,
    int32_t origin_x,
    int32_t origin_y,
    int32_t line_height
);
celg_status celg_cursor_init_in_group(
    const celg_grid *grid,
    celg_group_id group,
    int32_t line_height,
    celg_cursor *out_cursor
);
celg_status celg_cursor_init_pixels(
    const celg_grid *grid,
    celg_vec2_f32 origin_px,
    celg_rect_f32 bounds_px,
    int32_t line_height,
    celg_wrap_mode wrap_mode,
    celg_cursor *out_cursor
);
celg_status celg_cursor_set_origin(celg_cursor *cursor, int32_t x, int32_t y);
celg_status celg_cursor_set_bounds(celg_cursor *cursor, celg_rect_i32 bounds);
celg_status celg_cursor_set_bounds_px(celg_cursor *cursor, celg_rect_f32 bounds_px);
celg_status celg_cursor_set_layout_mode(celg_cursor *cursor, celg_layout_mode layout_mode);
celg_status celg_cursor_set_wrap_mode(celg_cursor *cursor, celg_wrap_mode wrap_mode);
celg_status celg_cursor_set_line_advance_mode(
    celg_cursor *cursor,
    celg_line_advance_mode mode
);
celg_status celg_cursor_newline(celg_cursor *cursor);
celg_status celg_cursor_put_cells(
    celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    int32_t cell_w,
    int32_t cell_h,
    celg_chunk_id *out_id
);
celg_status celg_cursor_put_measured(
    celg_grid *grid,
    celg_cursor *cursor,
    const celg_chunk_desc *desc,
    celg_measure_fn measure,
    void *measure_ctx,
    celg_chunk_id *out_id
);
```

* `celg_cursor_init`:
  * `cursor == NULL` または `line_height <= 0` は `CELG_ERR_INVALID_ARG`。
  * `origin = pos = {origin_x, origin_y}`, `line_height = line_height`, `current_line_height = 0`, `bounds = {0, 0, 0, 0}`（無制限）, `wrap_mode = CELG_WRAP_NONE`, `advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT`, `layout_mode = CELG_LAYOUT_CELL_SNAP`, `origin_px = pos_px = {0.0f, 0.0f}`, `current_line_height_px = 0.0f`, `bounds_px = {0.0f, 0.0f, 0.0f, 0.0f}`, `cell_w = cell_h = 0.0f`。
* `celg_cursor_init_in_group`:
  * `grid == NULL || out_cursor == NULL` または `line_height <= 0` は `CELG_ERR_INVALID_ARG`。
  * `celg_group_id_is_none(group)` の場合はグリッド全体 `[0, 0, cols, rows)`、`CELG_LAYOUT_CELL_SNAP`、`CELG_WRAP_NONE` で初期化する。
  * 非 `NONE` で無効な `group` の場合は `CELG_ERR_INVALID_HANDLE`。有効な場合はそのグループの `effective_bounds`、`layout_mode`、`wrap_mode`（`origin = pos = {effective_bounds.x, effective_bounds.y}`）で初期化する。
  * いずれの場合も `cell_w = grid->cell_w`, `cell_h = grid->cell_h`, `origin_px = pos_px = {bounds.x * cell_w, bounds.y * cell_h}`, `bounds_px = {0}`（`bounds` から算出）、`advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT`。
* `celg_cursor_init_pixels`:
  * `grid == NULL || out_cursor == NULL || line_height <= 0`、`origin_px` / `bounds_px` が NaN・Inf、または `bounds_px.w < 0 || bounds_px.h < 0`、または片方のみ `0`、未定義 `wrap_mode` は `CELG_ERR_INVALID_ARG`。
  * `layout_mode = CELG_LAYOUT_PIXEL_CONTINUOUS` で初期化し、`bounds_px.w == 0 && bounds_px.h == 0` は無制限扱いとする。`origin` / `pos` は `floor(origin_px / cell)` に同期する（`int32_t` 範囲外なら `CELG_ERR_OUT_OF_BOUNDS`）。
* `celg_cursor` の扱い: メンバの読み取りは可、変更は必ず関数経由で行う（直接書き込みは非サポート）。`celg_grid_resize` 後はカーソルを初期化し直すこと。0.x の間は構造体レイアウトが変わり得る。
* `celg_cursor_set_origin`（セル座標指定）:
  * 成功時は `origin = pos = {x, y}` とし、`current_line_height = 0`・`current_line_height_px = 0.0f` にリセットする。`bounds` / `bounds_px` は変更しない。
  * `cursor == NULL` または未定義の `layout_mode` は `CELG_ERR_INVALID_ARG`。
  * `CELG_LAYOUT_PIXEL_CONTINUOUS`: セル左上へスナップする（サブセル指定不可）。`cell_w` / `cell_h` が正の有限値でなければ（`celg_cursor_init` 後に本モードへ切り替えた `cell_w/h == 0` を含む）`CELG_ERR_INVALID_ARG`。`origin_px = pos_px = {x * cell_w, y * cell_h}` は、`floor(pos_px / cell)` が手前のセルへずれないよう X/Y とも上向きに `float` へ丸める。`float` の範囲を超える場合、および有限であっても単精度 `float` の精度上指定セルを正確に表せない（`floor(pos_px / cell)` が `(x, y)` と一致しない）場合は `CELG_ERR_OUT_OF_BOUNDS`。
  * `CELG_LAYOUT_CELL_SNAP`: `cell_w == 0 && cell_h == 0`（`celg_cursor_init` 直後）ならピクセル座標は変更しない。両方が正の有限値なら上記と同じ丸めで `origin_px` / `pos_px` を同期する（範囲外・精度上表せない場合は `CELG_ERR_OUT_OF_BOUNDS`）。片方のみ 0、負、非有限は `CELG_ERR_INVALID_ARG`。
  * 失敗時はカーソルを一切変更しない。
* `celg_cursor_set_bounds` / `celg_cursor_set_bounds_px`:
  * `w == 0 && h == 0` は無制限扱い。負値または片方のみ `0`、NaN・Inf（`bounds_px`）は `CELG_ERR_INVALID_ARG`。
* `celg_cursor_set_layout_mode` / `celg_cursor_set_wrap_mode` / `celg_cursor_set_line_advance_mode`:
  * `cursor == NULL` または未定義列挙値は `CELG_ERR_INVALID_ARG`。`celg_cursor_set_layout_mode` はモードのみ変更し、座標換算は行わない。
* `celg_cursor_newline`:
  * `cursor == NULL` は `CELG_ERR_INVALID_ARG`。
  * `layout_mode == CELG_LAYOUT_CELL_SNAP` の場合: `advance_mode == CELG_LINE_ADVANCE_FIXED` なら `step = cursor->line_height`、それ以外（`MAX_HEIGHT` / `CELL_ROW_SNAP`）なら `step = max(cursor->line_height, cursor->current_line_height)`。`pos.y + step` が `int32_t` 範囲外なら変更せず `CELG_ERR_OUT_OF_BOUNDS`。成功時 `pos.x = origin.x; pos.y += step; current_line_height = 0;`。
  * `layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS` の場合: `cell_w` / `cell_h` が正の有限値でなければ `CELG_ERR_INVALID_ARG`。`min_h = (double)line_height * (double)cell_h` に対し、`FIXED` なら `next_y = pos_px.y + min_h`、`MAX_HEIGHT` なら `next_y = pos_px.y + max(min_h, (double)current_line_height_px)`。`CELL_ROW_SNAP` の場合は、非二進小数 `cell_h` での行飛ばしを防ぐため、現在の `pos_px.y` が `cur_row = floor((double)pos_px.y / cell_h)` に対する格納境界値（`exact = cur_row * cell_h` 以上の最小 `float`、`row_to_float_ceil`）と一致していれば `cur_y = cur_row * cell_h` を起点とし（そうでなければ `cur_y = (double)pos_px.y`）、`next_row = ceil((cur_y + max(min_h, (double)current_line_height_px)) / cell_h)` を求めて `row_to_float_ceil(next_row * cell_h)` を格納する（2 進厳密表現可能な `cell_h` では単純式と一致する）。非有限または `floor(next_y / cell_h)` が `int32_t` 範囲外なら変更せず `CELG_ERR_OUT_OF_BOUNDS`。成功時 `pos_px = {origin_px.x, stored_next_y}; current_line_height_px = 0.0f;`、`pos` を `floor(pos_px / cell)` へ同期する（`CELL_ROW_SNAP` で境界一致時は `pos.y = (int32_t)next_row`）。
* `celg_cursor_put_cells`:
  * `grid == NULL || cursor == NULL || desc == NULL` または `cell_w <= 0 || cell_h <= 0`、不正な `cursor` 設定（`wrap_mode` / `advance_mode` / `bounds`）は `CELG_ERR_INVALID_ARG`。
  * `out_id == NULL` を許容する（失敗時、`out_id != NULL` なら `CELG_CHUNK_NONE` を書き込む）。
  * セル座標側メンバのみを使用し、`pos_px` は変更しない（ピクセルカーソルと混用して続けて `celg_cursor_put_measured` を呼ぶと重なり得る）。
  * `wrap_mode == CELG_WRAP_CELL` のとき、実効折り返し領域（`cursor->bounds`、無制限なら所属グループ `effective_bounds`、未所属ならグリッド全体 `[0, 0, cols, rows)`）に対して `region_right = (int64_t)region.x + region.w` を求め、`pos.x >= region_right` または（行途中 `pos.x > origin.x` で `(int64_t)pos.x + cell_w > region_right`）なら仮想改行してから配置する（行頭で `cell_w > region.w` の場合は分割不可要素としてそのまま配置）。
  * `pos.x + cell_w` が `int32_t` を超える場合、または自動改行時の `pos.y + step` が `int32_t` 範囲を超える場合はチャンク生成前・カーソル変更前に `CELG_ERR_OUT_OF_BOUNDS`。
  * 成功時のみ `cursor->pos` を更新し（`pos.x += cell_w`）、`current_line_height = max(current_line_height, cell_h)` を反映する。`cursor->line_height` 自体は自動変更しない。
* `celg_cursor_put_measured`:
  * §3.1 の契約は最初の計測から最後の計測まで適用する。`measure_ctx` の更新と対象グリッドの読み取り照会は許可するが、別名経由でもグリッドを変更・破棄せず、`cursor`、`desc`、入力の `user_data` の寿命と内容を保つこと。
  * `out_id == NULL` を許容する（失敗時、`out_id != NULL` なら `CELG_CHUNK_NONE` を書き込む）。
  * `grid == NULL || cursor == NULL || desc == NULL || measure == NULL || desc->elem_length == 0`、`elem_offset + elem_length` の `size_t` オーバーフロー、不正な `cursor` 設定は `CELG_ERR_INVALID_ARG`。
  * 無効な `desc->group` は `CELG_ERR_INVALID_HANDLE`。
  * **トランザクション性（強い例外安全性）**: 仮想カーソル上で全 `Span` の計測・スパン配列構築・`user_data` コピー・スロット確保を完了してから一括コミットし `*cursor` を更新する。途中失敗時は `grid` と `*cursor` を一切変更せず、一時メモリをすべて解放する。
  * 計測ループ（`cur_off = desc->elem_offset`, `rem = desc->elem_length`、`rem > 0` の間継続）:
    * `CELG_WRAP_NONE` のとき `available_width_px = INFINITY` を渡す。
    * `CELG_WRAP_CELL` のとき実効折り返し領域の残り列数 `rem_cols = region_right - sim.pos.x` を算出し、`rem_cols <= 0` の場合、`cursor->origin.x >= region_right`（どの行にも余地がない）なら `CELG_ERR_OUT_OF_BOUNDS` を返し、そうでなければ自動改行して再評価する。`available_width_px = min((double)rem_cols * (double)cell_w, (double)FLT_MAX)` を渡す。
    * `measure(desc->user_data, desc->user_data_size, cur_off, rem, available_width_px, &mr, measure_ctx)` を呼び、非 `CELG_OK` が返った場合はそのステータスをそのまま返す。
    * `!isfinite(mr.width_px) || mr.width_px < 0.0f || !isfinite(mr.height_px) || mr.height_px < 0.0f || mr.elem_count > rem` は `CELG_ERR_INVALID_ARG`。
    * `mr.elem_count == 0` の場合（`CELG_WRAP_NONE` を含む）: 行途中（`sim.pos.x > sim.origin.x`）なら自動改行して再計測、行頭（`sim.pos.x == sim.origin.x`）なら `CELG_ERR_OUT_OF_BOUNDS` で安全中断する。
    * `double` 精度切り上げ（§6.1 カバレッジ保護付き）で `(cells_w, cells_h)` を算出する。`CELG_WRAP_CELL` かつ `cells_w > rem_cols` の場合、`mr.width_px <= available_width_px` なら `available_width_px` の `float` 丸めによる 1 セル超過を防ぐため `cells_w = rem_cols` にクランプする（それ以外で、行途中なら配置せず自動改行して再計測、行頭ならそのまま配置許容）。
    * `Span`（`cell_rect = {sim.pos.x, sim.pos.y, cells_w, cells_h}`, `elem_offset = cur_off`, `elem_length = mr.elem_count`）を追加し、`sim.pos.x += cells_w`、`sim.current_line_height = max(sim.current_line_height, cells_h)`、`cur_off += mr.elem_count`、`rem -= mr.elem_count` と進める。
    * `CELG_WRAP_CELL` かつ `rem > 0` の場合は現在行分が完了したため、自動改行してから次行先頭で残り要素を継続計測する。
  * `layout_mode == CELG_LAYOUT_PIXEL_CONTINUOUS` の場合:
    * `cell_w` / `cell_h` は `grid->cell_w` / `grid->cell_h` を使用し（`sim.cell_w` / `sim.cell_h` へ同期）、実効折り返し領域は `cursor->bounds_px`（無制限なら `cursor->bounds`、さらに無制限なら所属グループ `effective_bounds` またはグリッド全体に `(cell_w, cell_h)` を乗じた矩形）を用いる。
    * `CELG_WRAP_CELL` 時は `rem_px = region_right_px - sim.pos_px.x` を算出し、`rem_px <= 0.0` なら（`origin_px.x >= region_right_px` なら `CELG_ERR_OUT_OF_BOUNDS`）自動改行して再評価。`available_width_px = min(rem_px, (double)FLT_MAX)` を渡す。
    * `!isfinite(mr.advance_x_px) || mr.advance_x_px < 0.0f` は `CELG_ERR_INVALID_ARG`。送り幅 `adv_px = mr.advance_x_px > 0.0f ? mr.advance_x_px : mr.width_px`。
    * `mr.elem_count == 0` の処理は `CELL_SNAP` と同様（行途中 `sim.pos_px.x > sim.origin_px.x` なら自動改行して再計測、行頭なら `CELG_ERR_OUT_OF_BOUNDS`）。
    * `CELG_WRAP_CELL` で行途中かつ描画幅 `mr.width_px > available_width_px` の場合は配置せず自動改行して再計測する（`advance_x_px` のみが右端を越えても折り返さない）。
    * `Span`（`pixel_rect = {sim.pos_px.x, sim.pos_px.y, mr.width_px, mr.height_px}`, `elem_offset = cur_off`, `elem_length = mr.elem_count`）を追加し、`sim.pos_px.x += adv_px`、`sim.current_line_height_px = max(sim.current_line_height_px, mr.height_px)`、`cur_off += mr.elem_count`、`rem -= mr.elem_count` と進める。配置後は `sim.pos` を `floor(sim.pos_px / cell)` に同期し（`int32_t` 超過時は `CELG_ERR_OUT_OF_BOUNDS`）、最終コミットは `celg_chunk_create_pixel_spans` で行う（単一スパン時の一時ヒープ確保 0 回および失敗時の完全ロールバックを保証）。

---

## 7. ヒットテスト API

ヒットテストはグループとチャンクの既使用スロットを全走査する（破棄後の空きスロットを含む）。

```c
typedef struct celg_hit_result {
    celg_hit_kind kind;
    celg_cell_pos cell;
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index;
    size_t elem_offset;
    size_t elem_length;
} celg_hit_result;

celg_status celg_pixel_to_cell(
    const celg_grid *grid,
    float px,
    float py,
    celg_cell_pos *out_cell
);
celg_status celg_hit_test_cell(
    const celg_grid *grid,
    int32_t cell_x,
    int32_t cell_y,
    celg_hit_result *out_result
);
celg_status celg_hit_test_pixel(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_result
);
celg_status celg_hit_test_cell_all(
    const celg_grid *grid,
    int32_t cell_x,
    int32_t cell_y,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
);
celg_status celg_hit_test_pixel_all(
    const celg_grid *grid,
    float px,
    float py,
    celg_hit_result *out_hits,
    size_t capacity,
    size_t *out_total
);

typedef struct celg_stack_entry {
    celg_hit_kind kind; /* CELG_HIT_CHUNK or CELG_HIT_GROUP_BACKGROUND */
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index;
    celg_span span;
} celg_stack_entry;

celg_status celg_grid_get_stack(
    const celg_grid *grid,
    celg_stack_entry *out_entries,
    size_t capacity,
    size_t *out_total
);
```

### 7.1 座標変換・対象外判定

* `celg_pixel_to_cell`:
  * `grid == NULL || out_cell == NULL` → `CELG_ERR_INVALID_ARG`。
  * `px` または `py` が NaN・Inf・負値（`< 0.0f`）、または算出セル座標が `[0, cols) × [0, rows)` 外 → `CELG_ERR_OUT_OF_BOUNDS`。
  * 範囲判定は半開区間 `[0, cols * (double)cell_w)` × `[0, rows * (double)cell_h)` を `double` 精度で評価する。
  * セル座標は `floor((double)px / (double)cell_w)`（`py` も同様）で算出し、範囲内の点で商が `cols` / `rows` に丸め上がった場合は `cols - 1` / `rows - 1` とする。`int32_t` への変換は範囲検証後に行う（未定義動作防止）。
  * `float` に丸めた `total_width_px` は、この判定境界と一致しない場合がある。
* `celg_hit_test_cell`:
  * `grid == NULL || out_result == NULL` → `CELG_ERR_INVALID_ARG`。
  * `(cell_x, cell_y)` がグリッド外（`< 0` または `>= cols` / `>= rows`）の場合、`out_result->kind = CELG_HIT_NONE`、`cell = {cell_x, cell_y}`、他はゼロ／`NONE` で `CELG_OK` を返す。
  * グリッド内でヒット対象が存在しない場合、`out_result->kind = CELG_HIT_EMPTY_CELL`、`cell = {cell_x, cell_y}`、他はゼロ／`NONE` で `CELG_OK` を返す。
  * 逆算済みの `cell_rect` を用いて判定する（`PIXEL_CONTINUOUS` チャンクも逆算セル範囲でヒットする）。
* `celg_hit_test_pixel` / `celg_hit_test_pixel_all`:
  * `grid == NULL || out_result == NULL`（`pixel_all` は `out_hits == NULL && capacity > 0`）→ `CELG_ERR_INVALID_ARG`。
  * `celg_pixel_to_cell` が `CELG_ERR_OUT_OF_BOUNDS` を返した場合は、グリッド外として `CELG_HIT_NONE`（`cell = {0, 0}`）または `*out_total = 0` で `CELG_OK` を返す。
  * `CELG_LAYOUT_PIXEL_CONTINUOUS` スパンについては `double` 精度の半開区間 `[pixel_rect.x, pixel_rect.x + pixel_rect.w) × [pixel_rect.y, pixel_rect.y + pixel_rect.h)` で精密包含判定を行う（`w == 0.0f || h == 0.0f` のスパンはピクセルヒットしない）。
  * `CELG_LAYOUT_CELL_SNAP` スパンおよび不透明グループ背景は従来どおり該当セル包含で判定する。
* 対象除外ルール:
  * 非表示グループ（`group.visible == false`）のチャンクおよび不透明背景はヒット対象外。
  * 非表示チャンク（`chunk.visible == false`）および非対話チャンク（`chunk.interactive == false`）はヒット対象外。
  * 可視のモーダルグループ `M` が設定されている場合、`M` 自身および `layer > M.layer` に属するグループ／チャンク以外はヒット対象外（§4.1）。
  * `opaque == true` かつ `visible == true` のグループについて、`(cell_x, cell_y)` がそのグループの `effective_bounds` 内であれば、チャンクがそのセルに存在しなくても `CELG_HIT_GROUP_BACKGROUND` の候補となる。

### 7.2 決定論的優先度比較ルール（厳密全順序・降順で最上位が勝つ）

同じセル `(cell_x, cell_y)` またはピクセル `(px, py)` 上に複数候補が重なる場合、以下の順序で比較する。

1. **所属グループの `layer`**: 値が大きいほど優先（`CELG_GROUP_NONE` 所属チャンクは `layer = 0`）。
2. **コンテナ順序キー（`container_seq`）**:
   * 明示グループ内の要素（チャンクおよび不透明背景）は、所属グループの `group.order_seq` を用いる。
   * `CELG_GROUP_NONE` 所属のチャンクは、自身の `chunk.order_seq` を用いる。
   * グリッドの `overlap_policy` が `CELG_OVERLAP_LATER_WINS` なら `container_seq` が**大きい**方を優先、`CELG_OVERLAP_EARLIER_WINS` なら**小さい**方を優先する。
   * これにより、同 `layer` 上で前面グループの不透明余白が背面グループのチャンクへの貫通を確実に遮断できる。
3. **同一明示グループ内の種別**: `CELG_HIT_CHUNK` を `CELG_HIT_GROUP_BACKGROUND` より優先する。
4. **同一明示グループ内のチャンクの `z_order`**: 値が大きいほど優先（デフォルト `0`）。
5. **同一明示グループ内のチャンク同士の `chunk.order_seq`**: グループの実効 `overlap_policy`（`CELG_GROUP_OVERLAP_INHERIT` ならグリッドの `overlap_policy`、それ以外はグループの指定値）に従って比較する（`LATER_WINS` は大きい方が優先、`EARLIER_WINS` は小さい方が優先）。
6. **同一チャンク内の複数スパン同士**: `span_index` をグループの実効 `overlap_policy` に従って比較する（`LATER_WINS` は大きい方が優先、`EARLIER_WINS` は小さい方が優先）。
7. **最終タイブレーク**: 候補の `chunk.index`（不透明背景は `0`）の降順。

* 複数スパンを持つチャンクでは、全 `Span` を個別にヒット判定し、命中した `Span` の `span_index`、`elem_offset`、`elem_length` を `celg_hit_result` に格納する（`celg_hit_test_cell_all` / `celg_hit_test_pixel_all` でも該当する全 `Span` を優先度降順で返す）。

### 7.3 `celg_hit_test_cell_all` / `celg_hit_test_pixel_all`

* `grid == NULL` または `out_hits == NULL && capacity > 0` → `CELG_ERR_INVALID_ARG`。
* グリッド外の場合、`out_total != NULL` なら `0` を書き込んで `CELG_OK`。
* グリッド内の全該当候補（`CELG_HIT_CHUNK` と `CELG_HIT_GROUP_BACKGROUND` のみ。`CELG_HIT_EMPTY_CELL` は含めない）を上記優先度降順で返す。
* `out_hits == NULL && capacity == 0` は件数照会のみ、`capacity < total` は先頭 `capacity` 件を書き込んで `CELG_ERR_BUFFER_TOO_SMALL`。
* 注記: コア内で一時バッファが必要な場合、グリッドのアロケータを使用する。メモリ確保失敗時は `CELG_ERR_OUT_OF_MEMORY`。

### 7.4 重なり順の照会（`celg_grid_get_stack`）

グリッド全体の重なり順を、§7.2 と同一基準の優先度降順（`[0]` が最前面、末尾が最背面）で返す照会 API。描画順を強制するものではなく、描画の有無・順序・間に挟む演出等の決定はホスト側が行う（この順で奥から描くホストは逆順に走査する）。

* 対象要素:
  * 可視グループまたは `CELG_GROUP_NONE` に属する可視チャンク（`chunk.visible == true`）の全スパン（`CELG_HIT_CHUNK`、スパンごとに 1 件）。
  * 可視かつ不透明なグループの背景（`CELG_HIT_GROUP_BACKGROUND`）。
* ヒットテストとの違い: 画面に描かれ得る要素を返すため、`chunk.interactive == false` のチャンク、モーダルグループに遮断される要素、グリッド外の要素も含め、矩形の切り落としも行わない。
* モーダル状態は順序に影響しない。モーダルグループと同じ `layer` の非モーダル要素は、ヒット不可であっても §7.2 の比較（`order_seq` とグリッドの `overlap_policy`）に従い、モーダルグループより手前になり得る。
* `span` の内容:
  * `CELG_HIT_CHUNK`: 当該チャンクの `span_index` 番目の `celg_span`（`celg_chunk_get_spans` と同じ値）。
  * `CELG_HIT_GROUP_BACKGROUND`: `chunk = CELG_CHUNK_NONE`、`span_index = 0`、`span.cell_rect` はグループの `effective_bounds`（グリッドで切り落とさない）、`span.pixel_rect` はそのセル寸法倍、`span.elem_offset = span.elem_length = 0`。
* 引数と配列取得は `celg_grid_get_groups` の共通規則（§5.1）に従う。`capacity < total` の場合は優先度の高い `capacity` 件を降順で書き込んで `CELG_ERR_BUFFER_TOO_SMALL` を返す（落ちるのは背面側）。`out_entries != NULL && capacity == 0` も同様で、総数が `0` なら `CELG_OK`。
* 呼び出し側のバッファ内で整列し、追加のメモリ確保を行わない（`CELG_ERR_OUT_OF_MEMORY` は発生しない）。計算量は `O(H + N log(min(N, capacity) + 1))`（最大 `O(H + N log(N + 1))`）。`N` は対象要素の総数、`H` はグループとチャンクの既使用スロット数の合計で、破棄や `celg_grid_clear` の後も再利用のために残るスロットを含む（走査対象になるため、`N` が小さくても `H` に比例する時間がかかる）。

---

## 8. 方向ナビゲーション API

```c
typedef bool (*celg_nav_filter_fn)(
    const celg_grid *grid,
    celg_chunk_id chunk,
    void *ctx
);

typedef struct celg_nav_options {
    celg_nav_scope scope;
    celg_group_id group;
    bool wrap;
    bool respect_occlusion;
    celg_nav_filter_fn filter;
    void *filter_ctx;
} celg_nav_options;

typedef struct celg_nav_result {
    bool found;
    bool wrapped;
    celg_cell_pos cell;
    celg_hit_kind hit;
    celg_group_id group;
    celg_chunk_id chunk;
    size_t span_index;
} celg_nav_result;

celg_status celg_dir_delta(celg_dir dir, int32_t *out_dx, int32_t *out_dy);
celg_nav_options celg_nav_options_default(void);

celg_status celg_nav_step_cell(
    const celg_grid *grid,
    celg_cell_pos from,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
);
celg_status celg_nav_move_chunk(
    const celg_grid *grid,
    celg_chunk_id from,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
);
celg_status celg_nav_move_from_cell(
    const celg_grid *grid,
    celg_cell_pos from_cell,
    celg_dir dir,
    const celg_nav_options *options,
    celg_nav_result *out_result
);
```

### 8.1 方向デルタ・デフォルト設定

* `celg_dir_delta`:
  * `N`: `(0, -1)`, `NE`: `(1, -1)`, `E`: `(1, 0)`, `SE`: `(1, 1)`, `S`: `(0, 1)`, `SW`: `(-1, 1)`, `W`: `(-1, 0)`, `NW`: `(-1, -1)`
  * `out_dx == NULL || out_dy == NULL` または未定義 `dir` → `CELG_ERR_INVALID_ARG`。
* `celg_nav_options_default()`:
  * `scope = CELG_NAV_SCOPE_ALL`, `group = CELG_GROUP_NONE`, `wrap = false`, `respect_occlusion = true`, `filter = NULL`, `filter_ctx = NULL`。
* どのナビゲーション関数も `options == NULL` を許可し、その場合は `celg_nav_options_default()` 相当として扱う。

### 8.2 セル 1 歩移動（`celg_nav_step_cell`）

* `grid == NULL || out_result == NULL` または未定義 `dir` → `CELG_ERR_INVALID_ARG`。
* スコープ矩形の決定:
  * `scope == CELG_NAV_SCOPE_ALL`: `[0, 0, cols, rows)`。
  * `scope == CELG_NAV_SCOPE_GROUP`: `options->group` が無効ハンドルなら `CELG_ERR_INVALID_HANDLE`。有効な場合はそのグループの `effective_bounds` とグリッド `[0, 0, cols, rows)` の交差矩形。交差が空なら `found = false` で `CELG_OK`。
  * `scope` が未定義値なら `CELG_ERR_INVALID_ARG`。
* `(nx, ny) = (from.x + dx, from.y + dy)` を `int64_t` で算出する。
* スコープ矩形外の場合:
  * `wrap == false` なら `found = false`, `wrapped = false` で `CELG_OK`。
  * `wrap == true` なら各軸で正の剰余を用いてスコープ矩形内へ折り返す（例: `rx = rect.x + (((nx - rect.x) % rect.w) + rect.w) % rect.w`、`int64_t` で計算）し、`wrapped = true` とする。
* 移動先セルが確定したら `celg_hit_test_cell` を実行し、`out_result->found = true`, `cell`, `hit`, `group`, `chunk`, `span_index` を設定して `CELG_OK` を返す（チャンク以外は `span_index = 0`）。

### 8.3 チャンク空間フォーカスジャンプ（`celg_nav_move_chunk` / `celg_nav_move_from_cell`）

* 共通バリデーション:
  * `grid == NULL || out_result == NULL` または未定義 `dir` / 未定義 `scope` → `CELG_ERR_INVALID_ARG`。
  * `celg_nav_move_chunk`: `from` が無効ハンドルなら `CELG_ERR_INVALID_HANDLE`。
    * `scope == CELG_NAV_SCOPE_GROUP` かつ `celg_group_id_is_none(options->group)` の場合、`from` の所属グループをスコープとする（`from` が未所属ならグリッド全体 `[0, 0, cols, rows)`）。
    * `scope == CELG_NAV_SCOPE_GROUP` かつ `options->group` が非 `NONE` の場合、無効なら `CELG_ERR_INVALID_HANDLE`、有効ならそのグループをスコープとする。
  * `celg_nav_move_from_cell`:
    * `scope == CELG_NAV_SCOPE_GROUP` の場合、`options->group` が無効なら `CELG_ERR_INVALID_HANDLE`、有効ならそのグループをスコープとする。
* 起点の 2 倍整数中心座標（`int64_t`）および除外チャンク:
  * `celg_nav_move_chunk`: `origin_cx2 = 2 * from.x + from.w`, `origin_cy2 = 2 * from.y + from.h`。除外チャンク = `from`。
  * `celg_nav_move_from_cell`: `origin_cx2 = 2 * from_cell.x + 1`, `origin_cy2 = 2 * from_cell.y + 1`。`celg_hit_test_cell(from_cell)` が `CELG_HIT_CHUNK` ならそのチャンクを除外、そうでなければ除外なし。
* 候補チャンク条件:
  1. 除外チャンク自身でないこと。
  2. `chunk.visible == true && chunk.interactive == true`。
  3. 明示グループに所属している場合、`group.visible == true`。また、可視のモーダルグループ `M` が設定されている場合、`M` 自身または `layer > M.layer` のグループに属していること（`CELG_GROUP_NONE` 所属チャンクも `layer = 0` として `0 > M.layer` のときのみ対象）。
  4. `scope == CELG_NAV_SCOPE_GROUP` で対象グループが非 `NONE` の場合、そのグループに所属していること。
  5. `options->filter != NULL` の場合、`options->filter(grid, candidate_id, options->filter_ctx) == true`。フィルタは呼び出し側の `filter_ctx` の更新と対象グリッドの読み取り照会が可能だが、別名経由も含め対象グリッドの変更・破棄は禁止する。暫定最良候補を上回り得る候補にのみ呼ばれる場合があるため、判定結果を呼び出し順序や回数に依存させないこと。
  6. `options->respect_occlusion == true` の場合、候補の**全 `Span` のうち少なくとも 1 つの `Span`**について、その `cell_rect` とグリッド `[0, 0, cols, rows)` の交差領域内に「`celg_hit_test_cell` が `CELG_HIT_CHUNK` かつその候補チャンク自身を返すセル」が少なくとも 1 セル存在すること（遮蔽者側の複数 `Span` チャンクも各 `Span` 単位で正確に遮蔽判定する）。
* 遮蔽判定では、遮蔽者が見つかるまでグループとチャンクの既使用スロットを走査し、見つからなければ全走査する。
* 候補選定アルゴリズム（すべて `int64_t` で計算しオーバーフローを防止）:
  * 起点の全 `Span`（`move_from_cell` は 1×1 セル矩形 `[from_cell.x, from_cell.y, 1, 1]` の 1 個）× 候補の全 `Span` のペアをすべて評価し、最良の `(tier, score)` を持つ候補・該当スパンを選定する。
  * 各ペアの起点スパンを `origin`、候補スパンを `r` とし、候補の 2 倍整数中心座標 `cand_cx2 = 2 * r.x + r.w`, `cand_cy2 = 2 * r.y + r.h`、起点の 2 倍整数中心座標 `origin_cx2 = 2 * origin.x + origin.w`, `origin_cy2 = 2 * origin.y + origin.h` を用いて差分を算出する。
  * 差分ベクトル `vx = cand_cx2 - origin_cx2`, `vy = cand_cy2 - origin_cy2`。
  * 進行方向射影 `primary = vx * dx + vy * dy`（`primary <= 0` のペアは対象外）。
  * 直交成分 `perp = vx * (-dy) + vy * dx`。
  * 2 段階優先度（Tier 0 が Tier 1 より常に優先）:
    * **Tier 0（理想コーン内）**:
      * 軸平行 4 方向（N/E/S/W）: 起点スパン矩形と候補スパン矩形が直交軸で重なっていること（`overlap_ortho`: 横方向移動なら Y 区間が重なる、縦方向移動なら X 区間が重なる）。
      * 斜め 4 方向（NE/SE/SW/NW）: `vx * dx > 0 && vy * dy > 0`（厳密象限内）。
    * **Tier 1（一般半空間）**: Tier 0 以外で `primary > 0` を満たすペア。
  * 同 Tier 内のスコア（小さいほど優先）:
    * `score = primary * primary + 4 * perp * perp`（ただし `int64_t` 上限に近い極端座標で乗算がオーバーフローしないよう、飽和計算または 64bit×64bit 安全比較を用いること）。
  * 完全同点時の決定論的タイブレーク:
    1. グリッドの `overlap_policy` に従う `chunk.order_seq`（`LATER_WINS` なら大きい方、`EARLIER_WINS` なら小さい方）。
    2. `chunk.index` 昇順。
    3. 同一チャンク内の `span_index` 昇順。
* ラップ処理（`options->wrap == true`）:
  * 通常の起点で候補が見つからなかった場合、スコープ矩形 `[sx, sy, sw, sh]`（`ALL` なら `[0, 0, cols, rows)`、`GROUP` なら実効交差矩形。空なら探索終了）のサイズだけ各起点スパンの中心を逆方向へシフトした仮想起点 `(origin_cx2 - 2 * dx * sw, origin_cy2 - 2 * dy * sh)` を用いて、同じ候補条件（除外チャンク自身を除く）・Tier/スコア基準で再探索する。
  * 仮想起点探索で候補が見つかった場合、`out_result->wrapped = true` とする。なお仮想起点探索時の Tier 0（直交軸重なり）は元の起点スパン矩形の直交座標を基準に判定する。
* 出力 `out_result`:
  * 見つかった場合: `found = true`, `wrapped`（通常 `false` / ラップ `true`）, `cell = {best_span.x, best_span.y}`, `hit = CELG_HIT_CHUNK`, `group = candidate.group`, `chunk = candidate.id`, `span_index = best_span_index`。
  * 見つからなかった場合: `found = false`, `wrapped = false`, `hit = CELG_HIT_NONE`, 他はゼロ／`NONE`。

---

## 9. ロードマップ達成状況

* **Phase 1（v0.1.0・実装済み）**: 固定幅セルグリッド、チャンク＆値コピー `user_data`、不透明グループ遮断、ヒットテスト、8 方向ナビゲーション、C++20 ローグライクサンプル。
* **Phase 2（v0.2.0・実装済み）**: `CELG_WRAP_CELL`、`celg_measure_fn`、`celg_cursor_put_measured`、`celg_chunk_create_spans`、`celg_line_advance_mode`、複数 `Span` ヒット／遮蔽／方向ナビゲーション対応。
* **Phase 3（v0.3.0・実装済み）**: `CELG_LAYOUT_PIXEL_CONTINUOUS`、`CELG_LINE_ADVANCE_CELL_ROW_SNAP`、`celg_pixel_rect_to_cells`、`celg_chunk_create_pixel_rect` / `_pixel_spans`、`celg_cursor_init_pixels`、`celg_hit_test_pixel` 精密判定＆`celg_hit_test_pixel_all`、グループ別 `overlap_policy`・チャンク `z_order`・モーダルグループ制御、レトロコンソール風マルチウィンドウ UI サンプル（`examples/console_ui/`）。
* **v0.4.0（実装済み）**: `celg_grid_get_stack`（優先度順の重なり照会、`celg_stack_entry` に `celg_span` を同梱、追加確保なし）、`celg_cursor_set_origin`（セル座標での原点設定とピクセル同期）、`celg_status_name`（状態名の文字列化）、`celg_cursor_put_cells` の `out_id == NULL` 許可、C11 最小例 `examples/minimal/main.c`、CMake サブプロジェクト既定値（`PROJECT_IS_TOP_LEVEL`）と `celg::celg` エイリアス、再入契約の明確化・UBSan 厳格化・テスト強化。
