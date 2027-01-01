# celg Phase 1〜2 詳細 API・データ構造仕様書

本ドキュメントは、描画非依存のセルベース・レイアウト＆空間ナビゲーション管理ライブラリ **`celg`（Cell Grid）** の **Phase 1〜2（v0.2.0）** における詳細 API・データ構造・挙動契約を定義します。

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
  * `CELG_VERSION_MAJOR = 0`, `CELG_VERSION_MINOR = 2`, `CELG_VERSION_PATCH = 0`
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
```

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
  * `alloc` / `realloc` が返すポインタは `_Alignof(max_align_t)` 以上のアライメントを満たすこと。
  * コア側は新規確保に `alloc` を使い（`realloc(NULL, ...)` を呼ばない）、`realloc` および `free` には常に直前の割当と一致する `old_size` / `size` を渡す。
  * 要素数計算では必ずサイズオーバーフローを検証し、オーバーフロー時は `CELG_ERR_OUT_OF_MEMORY`（または引数不正なら `CELG_ERR_INVALID_ARG`）を返す。

---

## 3. Phase 1〜3 共通列挙型と `Span` 受け皿

将来の破壊的変更を避けるため、Phase 2/3 で実装予定の列挙値・型・`celg_span` 構造体を Phase 1 から公開ヘッダに定義する。

```c
typedef enum celg_layout_mode {
    CELG_LAYOUT_CELL_SNAP = 0,
    CELG_LAYOUT_PIXEL_CONTINUOUS = 1 /* Phase 3 予約: CELG_ERR_UNSUPPORTED */
} celg_layout_mode;

typedef enum celg_wrap_mode {
    CELG_WRAP_NONE = 0,
    CELG_WRAP_CELL = 1 /* Phase 2: セル境界での右端折り返し */
} celg_wrap_mode;

typedef enum celg_line_advance_mode {
    CELG_LINE_ADVANCE_MAX_HEIGHT = 0, /* デフォルト: 行内最大占有セル高さを自動追跡 */
    CELG_LINE_ADVANCE_FIXED = 1       /* 常に cursor.line_height 分だけ進める */
} celg_line_advance_mode;

typedef enum celg_overlap_policy {
    CELG_OVERLAP_LATER_WINS = 0,  /* デフォルト: 後配置優先 */
    CELG_OVERLAP_EARLIER_WINS = 1 /* 先配置優先 */
} celg_overlap_policy;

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

### 3.1 サイズ計測コールバック予約型（Phase 2/3 用）

```c
typedef struct celg_measure_result {
    float width_px;
    float height_px;
    float advance_x_px;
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

### 3.2 スパン（`celg_span`）

```c
typedef struct celg_span {
    celg_rect_i32 cell_rect;
    celg_rect_f32 pixel_rect;
    size_t elem_offset;
    size_t elem_length;
} celg_span;
```

* Phase 2 では 1 チャンクが 1 個以上のスパン（`span_count >= 1`）を保持する。
* `pixel_rect` は `{ cell_rect.x * cell_w, cell_rect.y * cell_h, cell_rect.w * cell_w, cell_rect.h * cell_h }`。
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
```

### 4.1 契約・バリデーション

* `celg_grid_config_default()`:
  * `cols = 80`, `rows = 24`, `cell_w = 16.0f`, `cell_h = 16.0f`, `overlap_policy = CELG_OVERLAP_LATER_WINS`, `allocator = {0}`（標準アロケータ）。
* `celg_grid_create` / `celg_grid_resize`:
  * `cols <= 0 || rows <= 0 || !(cell_w > 0.0f) || !(cell_h > 0.0f)` または `cell_w` / `cell_h` が NaN・Inf の場合は `CELG_ERR_INVALID_ARG`。
  * `celg_grid_create` で `overlap_policy` が未定義値、または `allocator` が部分指定の場合も `CELG_ERR_INVALID_ARG`。
  * `celg_grid_create` が失敗した場合、`out_grid != NULL` であれば `*out_grid = NULL` を書き込む。
  * `celg_grid_resize` は既存グループおよびチャンクを破棄せず、`cell_w` / `cell_h` 変更に応じて全チャンクの全 `celg_span` の `pixel_rect` を再計算する。
  * 正の有限値であればセル寸法に上限は設けない。`cols * cell_w` / `rows * cell_h` が `float` の範囲を超える場合（`cell_w = FLT_MAX` など）、`total_width_px` / `total_height_px` が `inf` になることがある。`cell_rect` との積である `pixel_rect` も同様（§3.2）。
* `celg_grid_destroy(NULL)` および `celg_grid_clear(NULL)` は安全な no-op。
* `celg_grid_clear`:
  * 全グループ・全チャンクを破棄し、`user_data` 等の確保済みメモリを解放する。
  * スロットの `generation` は**リセットせずインクリメント**し、クリア前に発行された全ハンドルを確実に無効化する。
  * `overlap_policy` やグリッド寸法（`cols`, `rows`, `cell_w`, `cell_h`）は保持する。
* `celg_grid_set_overlap_policy`: 未定義列挙値は `CELG_ERR_INVALID_ARG`。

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
celg_status celg_group_set_wrap_mode(celg_grid *grid, celg_group_id id, celg_wrap_mode wrap_mode);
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
  * `bounds = {0, 0, 0, 0}`（グリッド全体）, `layer = 0`, `visible = true`, `opaque = false`, `layout_mode = CELG_LAYOUT_CELL_SNAP`, `wrap_mode = CELG_WRAP_NONE`, `tag = 0`。
* `bounds` 検証と `effective_bounds`:
  * `bounds.w == 0 && bounds.h == 0` はグリッド全体 `[0, 0, cols, rows)` を意味する（`effective_bounds` には `{0, 0, cols, rows}` を設定する）。
  * `bounds.w < 0 || bounds.h < 0`、または片方のみ `0`（`w == 0 && h > 0` や `w > 0 && h == 0`）は `CELG_ERR_INVALID_ARG`。
  * `bounds.w > 0 && bounds.h > 0` の場合、`effective_bounds` は `bounds` とそのまま一致させる。グリッド外への一部はみ出しは許容する（ヒット判定・ナビゲーションのスコープ矩形はグリッド `[0, 0, cols, rows)` との交差で評価する）。
* `layout_mode` / `wrap_mode`:
  * `layout_mode`: `CELG_LAYOUT_CELL_SNAP` のみ対応。予約値 `CELG_LAYOUT_PIXEL_CONTINUOUS` は Phase 3 予約のため `CELG_ERR_UNSUPPORTED`、それ以外の未定義列挙値は `CELG_ERR_INVALID_ARG`。
  * `wrap_mode`: Phase 2 で `CELG_WRAP_NONE` および `CELG_WRAP_CELL` の双方を受理する。それ以外の未定義列挙値は `CELG_ERR_INVALID_ARG`。
  * `celg_group_set_wrap_mode`: 有効なグループに対して `CELG_WRAP_NONE` / `CELG_WRAP_CELL` を更新する（未定義値は `CELG_ERR_INVALID_ARG`、無効ハンドルは `CELG_ERR_INVALID_HANDLE`）。
* `celg_group_create`:
  * 単調増加シーケンス `order_seq` を発番する。`out_id == NULL` を許容する（ID を保持しない配置を許可）。失敗時、`out_id != NULL` なら `CELG_GROUP_NONE` を書き込む。
* スロット数の上限:
  * グループ・チャンクの各スロット数は最大 `UINT32_MAX - 1`。上限を超える作成は `CELG_ERR_OUT_OF_MEMORY`。
* `order_seq` の枯渇と再採番:
  * `order_seq` はグループとチャンクで共有する。`UINT64_MAX` を発番し終えた場合、次の発番（作成・前面化）の直前に、生存中の全グループ・全チャンクの `order_seq` を相対順を保ったまま `1..N` に再採番する（追加のメモリ確保は行わず、失敗しない）。
  * 再採番をまたいで、以前に取得した `order_seq` の値を現在の値と比較してはならない。
* `celg_group_destroy`:
  * 所属する全チャンクも破棄し、グループおよび各チャンクスロットの `generation` をインクリメントする。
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
  * 列挙順はスロット番号順とし、スロット再利用後は作成順・描画順と一致しない（順序が必要な場合はホスト側で `layer` / `order_seq` を基準に整列する）。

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
  * `group = CELG_GROUP_NONE`, `cell_rect = {0, 0, 1, 1}`, `elem_offset = 0`, `elem_length = 0`, `visible = true`, `interactive = true`, `user_data = NULL`, `user_data_size = 0`, `tag = 0`。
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
* `celg_chunk_set_cell_rect`:
  * 複数スパンを持つチャンクに対しても使用可能とし、先頭スパンの `elem_offset` / `elem_length` を維持した単一スパン（`span_count = 1`）へリセットして、動的確保していたスパン配列を解放する。
* `celg_chunk_create` / `celg_chunk_create_from_pixels` 失敗時:
  * `out_id == NULL` を許容する（`celg_cursor_put_cells` のみ `out_id` 必須）。失敗時、`out_id != NULL` なら `CELG_CHUNK_NONE` を書き込む。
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
celg_status celg_cursor_set_bounds(celg_cursor *cursor, celg_rect_i32 bounds);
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
  * `origin = pos = {origin_x, origin_y}`, `line_height = line_height`, `current_line_height = 0`, `bounds = {0, 0, 0, 0}`（無制限）, `wrap_mode = CELG_WRAP_NONE`, `advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT`。
* `celg_cursor_init_in_group`:
  * `grid == NULL || out_cursor == NULL` または `line_height <= 0` は `CELG_ERR_INVALID_ARG`。
  * `celg_group_id_is_none(group)` の場合はグリッド全体 `[0, 0, cols, rows)` と `CELG_WRAP_NONE` で初期化する。
  * 非 `NONE` で無効な `group` の場合は `CELG_ERR_INVALID_HANDLE`。有効な場合はそのグループの `effective_bounds` と `wrap_mode`（`origin = pos = {effective_bounds.x, effective_bounds.y}`）で初期化する。`advance_mode = CELG_LINE_ADVANCE_MAX_HEIGHT`。
* `celg_cursor_set_bounds`:
  * `bounds.w == 0 && bounds.h == 0` は無制限扱い。`bounds.w < 0 || bounds.h < 0` または片方のみ `0` は `CELG_ERR_INVALID_ARG`。
* `celg_cursor_set_wrap_mode` / `celg_cursor_set_line_advance_mode`:
  * `cursor == NULL` または未定義列挙値は `CELG_ERR_INVALID_ARG`。
* `celg_cursor_newline`:
  * `cursor == NULL` は `CELG_ERR_INVALID_ARG`。
  * `advance_mode == CELG_LINE_ADVANCE_MAX_HEIGHT` のとき `step = max(cursor->line_height, cursor->current_line_height)`、`CELG_LINE_ADVANCE_FIXED` のとき `step = cursor->line_height`。
  * `pos.y + step` が `int32_t` 範囲を超える場合は状態を変更せず `CELG_ERR_OUT_OF_BOUNDS`。
  * 成功時 `pos.x = origin.x; pos.y += step; current_line_height = 0;`。
* `celg_cursor_put_cells`:
  * `grid == NULL || cursor == NULL || desc == NULL || out_id == NULL` または `cell_w <= 0 || cell_h <= 0`、不正な `cursor` 設定（`wrap_mode` / `advance_mode` / `bounds`）は `CELG_ERR_INVALID_ARG`。
  * `wrap_mode == CELG_WRAP_CELL` のとき、実効折り返し領域（`cursor->bounds`、無制限なら所属グループ `effective_bounds`、未所属ならグリッド全体 `[0, 0, cols, rows)`）に対して `region_right = (int64_t)region.x + region.w` を求め、`pos.x >= region_right` または（行途中 `pos.x > origin.x` で `(int64_t)pos.x + cell_w > region_right`）なら仮想改行してから配置する（行頭で `cell_w > region.w` の場合は分割不可要素としてそのまま配置）。
  * `pos.x + cell_w` が `int32_t` を超える場合、または自動改行時の `pos.y + step` が `int32_t` 範囲を超える場合はチャンク生成前・カーソル変更前に `CELG_ERR_OUT_OF_BOUNDS`。
  * 成功時のみ `cursor->pos` を更新し（`pos.x += cell_w`）、`current_line_height = max(current_line_height, cell_h)` を反映する。`cursor->line_height` 自体は自動変更しない。
* `celg_cursor_put_measured`:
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

---

## 7. ヒットテスト API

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
* `celg_hit_test_pixel`:
  * `grid == NULL || out_result == NULL` → `CELG_ERR_INVALID_ARG`。
  * `celg_pixel_to_cell` が `CELG_ERR_OUT_OF_BOUNDS` を返した場合は、`out_result->kind = CELG_HIT_NONE`（`cell = {0, 0}`）で `CELG_OK` を返す。
  * それ以外は該当セルに対して `celg_hit_test_cell` と同じ結果を返す。
* 対象除外ルール:
  * 非表示グループ（`group.visible == false`）のチャンクおよび不透明背景はヒット対象外。
  * 非表示チャンク（`chunk.visible == false`）および非対話チャンク（`chunk.interactive == false`）はヒット対象外。
  * `opaque == true` かつ `visible == true` のグループについて、`(cell_x, cell_y)` がそのグループの `effective_bounds` 内であれば、チャンクがそのセルに存在しなくても `CELG_HIT_GROUP_BACKGROUND` の候補となる。

### 7.2 決定論的優先度比較ルール（降順で最上位が勝つ）

同じセル `(cell_x, cell_y)` 上に複数候補が重なる場合、以下の順序で比較する。

1. **所属グループの `layer`**: 値が大きいほど優先（`CELG_GROUP_NONE` 所属チャンクは `layer = 0`）。
2. **コンテナ順序キー（`container_seq`）**:
   * 明示グループ内の要素（チャンクおよび不透明背景）は、所属グループの `group.order_seq` を用いる。
   * `CELG_GROUP_NONE` 所属のチャンクは、自身の `chunk.order_seq` を用いる。
   * グリッドの `overlap_policy` が `CELG_OVERLAP_LATER_WINS` なら `container_seq` が**大きい**方を優先、`CELG_OVERLAP_EARLIER_WINS` なら**小さい**方を優先する。
   * これにより、同 `layer` 上で前面グループの不透明余白が背面グループのチャンクへの貫通を確実に遮断できる。
3. **同一明示グループ内の種別**: `CELG_HIT_CHUNK` を `CELG_HIT_GROUP_BACKGROUND` より優先する。
4. **同一明示グループ内のチャンク同士**: `chunk.order_seq` を `overlap_policy`（`LATER_WINS` は大きい方が優先、`EARLIER_WINS` は小さい方が優先）で比較する。
5. **同一チャンク内の複数スパン同士**: `span_index` を `overlap_policy`（`LATER_WINS` は大きい方が優先、`EARLIER_WINS` は小さい方が優先）で比較する。
6. **最終タイブレーク**: 候補の `chunk.index`（不透明背景は `0`）の降順。

* 複数スパンを持つチャンクでは、全 `Span` を個別にヒット判定し、命中した `Span` の `span_index`、`elem_offset`、`elem_length` を `celg_hit_result` に格納する（`celg_hit_test_cell_all` でも該当する全 `Span` を優先度降順で返す）。

### 7.3 `celg_hit_test_cell_all`

* `grid == NULL` または `out_hits == NULL && capacity > 0` → `CELG_ERR_INVALID_ARG`。
* グリッド外の場合、`out_total != NULL` なら `0` を書き込んで `CELG_OK`。
* グリッド内の全該当候補（`CELG_HIT_CHUNK` と `CELG_HIT_GROUP_BACKGROUND` のみ。`CELG_HIT_EMPTY_CELL` は含めない）を上記優先度降順で返す。
* `out_hits == NULL && capacity == 0` は件数照会のみ、`capacity < total` は先頭 `capacity` 件を書き込んで `CELG_ERR_BUFFER_TOO_SMALL`。
* 注記: コア内で一時バッファが必要な場合、グリッドのアロケータを使用する。メモリ確保失敗時は `CELG_ERR_OUT_OF_MEMORY`。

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
  3. 明示グループに所属している場合、`group.visible == true`。
  4. `scope == CELG_NAV_SCOPE_GROUP` で対象グループが非 `NONE` の場合、そのグループに所属していること。
  5. `options->filter != NULL` の場合、`options->filter(grid, candidate_id, options->filter_ctx) == true`（`filter` は副作用のない純粋な判定関数を前提とし、呼び出し順序および回数は未規定とする。暫定最良候補を上回り得る候補にのみ呼ばれる場合がある）。
  6. `options->respect_occlusion == true` の場合、候補の**全 `Span` のうち少なくとも 1 つの `Span`**について、その `cell_rect` とグリッド `[0, 0, cols, rows)` の交差領域内に「`celg_hit_test_cell` が `CELG_HIT_CHUNK` かつその候補チャンク自身を返すセル」が少なくとも 1 セル存在すること（遮蔽者側の複数 `Span` チャンクも各 `Span` 単位で正確に遮蔽判定する）。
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

## 9. Phase 3 拡張方針

Phase 1〜2 で公開ヘッダに組み込まれた受け皿を活用し、後方互換を保ったまま以下を拡張する。

* **Phase 2（実装対象・本仕様 v0.2.0）**:
  * `CELG_WRAP_CELL`、`celg_measure_fn`、`celg_cursor_put_measured`、`celg_chunk_create_spans`、`celg_line_advance_mode`、複数 `Span` のヒットテスト・遮蔽・方向ナビゲーション対応。
* **Phase 3（ピクセル連続配置・重なり高度化）**:
  * `CELG_LAYOUT_PIXEL_CONTINUOUS` を有効化し、サブセル・ピクセル連続配置からの占有セル逆算と `pixel_rect` 精度のヒット判定を追加する。
