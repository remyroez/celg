# Phase 3 コアレビュー（v0.3.0）

対象は `27a923f7eea47d34ebede35fef12ce9349f660cd` の [公開ヘッダ](../include/celg/celg.h) と [コア全体](../src/)。[仕様書](spec.md) に照らして確認し、[Phase 3 テスト](../tests/test_phase3.c) と CTest 登録を追加した。コア、既存テスト、サンプルは変更していない。

> **現在の状態: 修正済み** — 本レビューの全指摘は対応完了しています（詳細は末尾の「[修正対応結果](#修正対応結果)」を参照）。以下の本文はレビュー当時の記録です。

## レビューサマリー

**判定は要修正。** 4 構成の CTest はすべて成功した。コードレビューで再確保後の旧ポインタの評価を見つけ、別途実行した公開 API の最小例でピクセル外接矩形の欠けを確認した。

| Critical | High | Medium | Low | Note |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 0 | 1 | 1 | 0 |

| ID | 重要度 | 箇所 | 再現条件 | 期待値と実際の差 | 推奨対応 |
| --- | --- | --- | --- | --- | --- |
| P3-01 | Medium | [celg_cursor.c L418–427](../src/celg_cursor.c#L418) | 17 スパン目で一時配列の再確保が成功 | 旧ポインタの評価を避ける必要があるが、L424 で NULL と比較する | 初回確保かどうかを拡張前に保存する |
| P3-02 | Low | [celg_chunk.c L194–196](../src/celg_chunk.c#L194)、[L212–222](../src/celg_chunk.c#L212) | 左端 0、最右スパンの開始 4、幅 `0.1f` | 全スパンを覆うべき外接矩形の右端が内側に丸まり、ヒットする点を除外する | 幅・高さが不足する場合は上側の表現可能値へ補正する |

## 指摘事項

### P3-01 · Medium · 再確保後のポインタの寿命

- **再現経路**　[`allocation_run(true, false, 0)`](../tests/test_phase3.c#L623) は 40 要素を 1 要素ずつ計測する。[ピクセル配置](../src/celg_cursor.c#L602) が呼ぶ `append_span` は、2 件目で 16 件の配列を確保し、17 件目と 33 件目で [配列を拡張](../src/celg_grid.c#L72) する。[追跡アロケータ](../tests/test_allocator.h#L64) は新しい配列にコピーして旧領域を必ず解放する。[標準アロケータ](../src/celg_grid.c#L20) も `realloc` 成功で旧オブジェクトの寿命が終わる。
- **影響**　拡張に成功すると `list->items` は旧領域を指したまま L424 の比較に使われる。C11 §6.2.4 ¶2、§7.22.3.5 に従うと、参照先の寿命が終了したポインタ値は不定になる。旧領域を逆参照しなくても、この値に依存する分岐は移植性を損ない、未定義動作の懸念がある。両レイアウトの計測配置に共通する。今回の実行ではデータ破損やサニタイザの診断は観測していない。
- **修正案**　`celg_internal_grow` の前で `const bool first_growth = list->items == NULL` を保存し、成功後はその真偽値だけで先頭スパンのコピーを判断する。失敗時の既存配列の解放経路は維持できる。

### P3-02 · Low · ピクセル外接矩形の右端・下端の丸め

- **期待**　[§6.1](spec.md#L555) の外接矩形を半開区間として使うとき、個々のスパンに含まれる点を除外しないこと。仕様に外接幅の丸め方向は明記されていないため、包含を優先して判定した。
- **実測**　2 スパン目の右端は `4.0 + (double)0.1f`。幅を `float` に戻すとその下の `4.1f` になり、ちょうどその座標が外接矩形から外れる。[ヒット判定](../src/celg_hit.c#L54) は個別スパンを `double` で判定するため、正しくスパン 1 に当たる。ホストが `celg_chunk_info.pixel_rect` を使って候補を絞ると取りこぼす。同じ計算をする高さにも影響する。
- **修正案**　単一スパンの値を維持し、複数の場合は返却する矩形の右端・下端を各スパンの `double` 端点と比較する。不足時は `nextafterf` で正の無限大方向に補正し、`FLT_MAX` を超える場合の扱いも明記する。
- **再現**　下記は debug ビルド後に実行した単独の確認コマンド。CTest の件数には含めていない。

```sh
printf '%s\n' '#include <celg/celg.h>
#include <stdio.h>
int main(void) {
    celg_grid_config cfg = celg_grid_config_default();
    celg_grid *g = NULL;
    celg_chunk_id id;
    celg_chunk_desc d = celg_chunk_desc_default();
    celg_chunk_info info;
    celg_hit_result hit;
    const celg_span s[] = {
        {.pixel_rect = {0,0,1,1}}, {.pixel_rect = {4,0,0.1f,1}}
    };
    if (celg_grid_create(&cfg,&g) ||
        celg_chunk_create_pixel_spans(g,&d,s,2,&id) ||
        celg_chunk_get_info(g,id,&info) ||
        celg_hit_test_pixel(g,4.099999904632568359375f,0,&hit)) return 1;
    printf("box_right=%.17g span_right=%.17g hit=%d index=%zu\n",
           (double)info.pixel_rect.x+info.pixel_rect.w,4.0+0.1f,(int)hit.kind,hit.span_index);
    celg_grid_destroy(g);
    return 0;
}' | cc -std=c11 -Werror -Wall -Wextra -Iinclude -x c - -x none build/debug/libcelg.a -o build/debug/box_probe
./build/debug/box_probe
```

終了値 0。出力の `hit=3` は `CELG_HIT_CHUNK` を表す。

```text
box_right=4.0999999046325684 span_right=4.1000000014901161 hit=3 index=1
```

## 検証範囲と制約遵守

- **逆算と境界**　[変換テスト](../tests/test_phase3.c#L102) は NULL、非有限値、負の寸法、負座標、空矩形、加算しても端点が変わらない `FLT_MIN`、両軸の `int32_t` 範囲を検査した。6 寸法 × 129 境界 × 3 開始位置 × 6 サイズの 13,932 矩形について、除算を使わず両軸の包含と最小性を `double` の積で照合した。[チャンク](../tests/test_phase3.c#L166) の外接セル幅・高さは `INT32_MAX` で成功し、片軸だけ 1 セル超過すると拒否された。
- **所有権とロールバック**　配列終端の 1 つ先のポインタでサイズ積の事前検査を確認した。スロット確保済み・データなしの単一スパンは直接作成、計測、再計測とも追加確保 0 回。両方向のモード切替で先頭要素範囲を保持し、動的配列を解放した。[失敗注入](../tests/test_phase3.c#L690) は単一矩形 2 回、直接 40 スパン 3 か所 × 空・満杯、計測 40 スパン 6 か所 × 空・満杯の計 20 回。対象に応じて容量・件数・発番・既存データ・カーソルの不変、無効な出力 ID、直後の確保量復元と破棄後の残量 0 バイトを確認した。
- **リサイズ**　[混在グリッド](../tests/test_phase3.c#L242) で各モードの基準矩形を保存し、派生矩形を再計算した。最後のチャンクで座標超過または外接幅超過を起こすと、メトリクス、全スロット、動的スパン、データの内容は元のままだった。
- **カーソル**　[初期化・改行](../tests/test_phase3.c#L309) と [計測配置](../tests/test_phase3.c#L499) でモード変更時の座標、境界指定の優先順、リサイズ後の同期、3 種の行送り、負の開始行、途中の高さ変更、描画幅と送り幅の違い、消費数 0 とコールバック中断を確認した。セル配置では自動改行を挟んでもピクセル位置を保持した。
- **§6.1 の注意事項**　[行 3 から高さ 1 セルを配置](../tests/test_phase3.c#L587) すると、`13.3f`、`1.1f`、`17.6f` では格納位置が境界よりわずかに大きくなり、占有高さは 2。行 4 の先頭ピクセル座標 `4*cell_h` にヒットし、その次の表現可能値では外れた。`19.2f`、`16.0f`、`18.75f` はこの行では高さ 1 で、行 4 先頭は対象外。全 6 寸法とも次の改行先は行 4 だった。
- **ヒットと順序**　[境界とバッファ](../tests/test_phase3.c#L742) で同一セル内の分離、ゼロ寸法、半開区間、範囲外、背景、件数照会と短い配列の先頭部分を確認した。両 `_all` は出力バッファ内で整列し、次の確保を失敗させても確保呼び出しは 0 回。[35 候補](../tests/test_phase3.c#L841) で両ポリシーの非反射性、異なる候補間の比較可能性・非対称性・推移性を検査した。
- **差分検証**　[固定シード `0xCE113003`](../tests/test_phase3.c#L1166) で 60 シーンを作成。各シーンは 3 レイヤー、4 グループ、未所属を含む 20 チャンク各 3 スパン。表示・対話可否、不透明背景、グループ別 3 ポリシー、負の値を含む Z 順、重複スパン、前面化を組み合わせた。入力図形とセルの交差または点の包含から候補を列挙し、独立に整列した。2 ポリシー × モーダル 5 状態 × 8×6 セルで、各 API 28,800 回、計 115,200 回の先頭・全件照合が一致した。
- **ナビゲーション**　[モーダルテスト](../tests/test_phase3.c#L924) は同層・下層・未所属の遮断、上層と負レイヤー時の未所属の通過、非表示、破棄・クリア時の解除を確認した。1 歩移動はセルの最上位を返した。チャンク移動とセル起点移動は遮蔽有効時にグループ別順序・Z 順の変更に追従し、無効時の幾何学的同点はグリッドの順序に従った。
- **C11・描画分離**　C 拡張無効、厳格な C11 リンク、C++20 の公開ヘッダ・NONE マクロ・C リンケージを確認した。可変のグローバル・静的データは検出されず、内部連携用を含む外部定義 86 件の接頭辞はすべて `celg_`。コアの非 celg 参照は標準 C・数学関数とコンパイラの保護処理だけで、第三者ライブラリへの依存は見当たらない。フォント、色、装飾、選択状態、描画順を固定する定義もなかった。

## 検証コマンドと結果

この worktree のルートで `nix develop --command bash -c` に以下のシェル本文を渡した。`uname -sm` は `Darwin arm64`、`cc --version` は Clang 23.1.7、`cmake --version` は 4.5.1。Linux、Windows/MSVC、Intel Mac、32 ビット環境は未検証。サンプルはこの版で CTest に登録されている `roguelike_smoke` のみで、GUI の手動操作は実施していない。

### ビルドと CTest

構成・ビルド・CTest は全行で終了値 0。ASan と UBSan の診断は 0 件。`smoke`、`core`、`edge_cases`、`phase2`、`phase3` が全構成で成功し、サンプル有効時には `roguelike_smoke` も成功した。

| 構成 | ビルド | CTest 成功 / 全件 | phase3 | CTest 実時間 |
| --- | --- | ---: | ---: | ---: |
| debug | 成功 | 6 / 6 | 0.29 秒 | 3.87 秒 |
| sanitize（ASan + UBSan） | 成功 | 6 / 6 | 0.59 秒 | 11.95 秒 |
| release | 成功 | 6 / 6 | 0.25 秒 | 1.77 秒 |
| core-only | 成功 | 5 / 5 | 0.30 秒 | 3.51 秒 |

```sh
set -eo pipefail
for preset in debug sanitize release; do
    cmake --preset "$preset"
    cmake --build --preset "$preset"
    ctest --preset "$preset"
done
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON
cmake --build build/core-only
ctest --test-dir build/core-only --output-on-failure
for preset in debug sanitize release core-only; do
    grep 'test_phase3.c"' build/"$preset"/compile_commands.json | grep -oE -- '-std=c11|-Werror|-fsanitize=address,undefined' | xargs
done
```

各 CTest の集計行と、末尾のフラグ抽出結果を実行順に示す。

```text
100% tests passed out of 6
100% tests passed out of 6
100% tests passed out of 6
100% tests passed out of 5
-std=c11 -Werror
-std=c11 -Werror -fsanitize=address,undefined
-std=c11 -Werror
-std=c11 -Werror
```

### C11・C++20・シンボルと依存関係

次のコンパイル、リンク、実行はすべて終了値 0、警告なし。`./build/debug/test_phase3` の単独実行も出力なしで終了値 0。

```sh
set -eo pipefail
cc -std=c11 -pedantic-errors -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -Iinclude -Isrc src/celg_*.c tests/test_phase3.c -o build/debug/strict_phase3
./build/debug/strict_phase3
printf '%s\n' '#include <celg/celg.h>
int main() {
    auto cfg = celg_grid_config_default();
    celg_grid *g = nullptr;
    if (celg_grid_create(&cfg, &g) != CELG_OK) return 1;
    celg_chunk_id id = CELG_CHUNK_NONE;
    auto d = celg_chunk_desc_default();
    auto status = celg_chunk_create_pixel_rect(g, &d, {0,0,1,1}, &id);
    celg_grid_destroy(g);
    return status != CELG_OK || celg_chunk_id_is_none(id) ||
           !celg_group_id_eq(d.group, CELG_GROUP_NONE);
}' | c++ -std=c++20 -pedantic-errors -Wall -Wextra -Werror -Iinclude -x c++ - -x none build/debug/libcelg.a -o build/debug/header_check
./build/debug/header_check
nm -m build/debug/libcelg.a | awk '/\(__/ {print $2}' | sort | uniq -c
nm -g build/debug/libcelg.a | awk 'NF==3 {n++; if ($2!="T" || $3 !~ /^_celg_/) {print; bad++}} END {print n, bad+0; exit (bad || !n)}'
nm -g build/debug/libcelg.a | awk '$1=="U" && $2 !~ /^_celg_/ {print $2}' | sort -u
grep -h '^#include' include/celg/celg.h src/* | sort -u
```

`nm` とインクルード検査の出力。定義のセクションはコード、読み取り専用定数、アンワインド情報に限られた。`86 0` は外部定義数と命名違反数を示す。

```text
      6 (__LD,__compact_unwind)
      2 (__TEXT,__const)
    212 (__TEXT,__text)
86 0
___memcpy_chk
___stack_chk_fail
___stack_chk_guard
_free
_malloc
_memcpy
_memset
_nextafterf
_realloc
#include "celg_internal.h"
#include <celg/celg.h>
#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
```

## 修正対応結果

修正コミットは `5e9f928`（fix(core): resolve Phase 3 review findings P3-01 and P3-02）。`tests/test_phase3.c` は修正コミットでも今回の検証でも変更なし。

- **P3-01** — `src/celg_cursor.c` で `celg_internal_grow` の呼び出し前に初回確保かどうかを `first_growth` に保存し、拡張成功後はこの真偽値で先頭スパンをコピーするか判断する。これにより、拡張後の旧 `list->items` ポインタの比較を避ける。
- **P3-02** — `src/celg_chunk.c` で単一スパンの `pixel_rect` をそのまま保持する。複数スパンの場合は `covering_extent` が必要に応じて `nextafterf` で幅と高さを上向きに丸め、`celg_chunk_info.pixel_rect` が全スパンの `double` 精度の右端・下端を覆うようにする。幅または高さが `FLT_MAX` を超える場合は該当する寸法を `inf` とする。[仕様書 §6.1](spec.md#61-契約バリデーション) にこの規則を明記し、`tests/test_core.c` に回帰テストを追加した。

CMake の構成・ビルド・CTest と両サンプルのスモークテストは Nix devShell で実行し、Git と gitleaks の検証は通常のシェルで実行した。

| 構成・検証 | 結果 |
| --- | --- |
| `debug` | CTest 7/7 成功（2.65 秒）、終了値 0 |
| `sanitize`（ASan + UBSan） | CTest 7/7 成功（10.80 秒）、終了値 0 |
| `release` | CTest 7/7 成功（0.55 秒）、終了値 0 |
| `core-only`（サンプル無効、警告をエラー扱い） | CTest 5/5 成功（2.50 秒）、終了値 0 |
| `celg_roguelike --headless-smoke` | 2,412 チェック、失敗 0、終了値 0 |
| `celg_console_ui --headless-smoke` | `ok (bitmap and TTF)`、失敗 0、終了値 0 |
| `gitleaks dir --redact .` | 検出 0、終了値 0 |
| `gitleaks git --redact --log-opts=--all .` | 33 コミットをスキャン、検出 0、終了値 0 |
| `git diff --check` | 出力なし、終了値 0 |
| `git status -s` | `README.md`、`README.ja.md`、`docs/architecture.md`、`docs/spec.md`、`docs/review-phase3.md` の 5 件のみ未ステージの変更（` M`）。`tests/test_phase3.c` は変更なし。終了値 0 |
