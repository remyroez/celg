# Phase 2 コアレビュー（v0.2.0）

対象は `1879904276ff1b411f5187a55ceaf3c71d0d0bac` の公開ヘッダと `src/` 全体。判定基準は [仕様書](spec.md) と今回の検証要件。コアには変更を加えていない。

> **現在の状態: 修正済み** — 本レビューの全指摘は対応完了しています（詳細は末尾の「[修正対応結果](#修正対応結果)」を参照）。以下の本文はレビュー当時の記録です。

## レビューサマリー

**判定は要修正。** 最初に P2-01 の確保順序を変更し、失敗直後のメモリ使用量を復元できるようにする。4 構成とも既存テストはすべて通過し、新設の `phase2` で同じ 3 件を再現した。

| Critical | High | Medium | Low | Note |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 0 | 1 | 2 | 0 |

| ID | 重要度 | 観測結果 |
| --- | --- | --- |
| P2-01 | Medium | 確保失敗後もチャンクのスロット配列が拡張されたまま残る |
| P2-02 | Low | 計測結果が 1 スパンでも一時配列を確保する |
| P2-03 | Low | 残り幅が `INT32_MAX` セルのとき、提示幅を返すとクランプ前に失敗する |

## 指摘事項

### P2-01 · Medium · メモリ確保失敗時のロールバック

- **箇所**　[src/celg_chunk.c L154–186](../src/celg_chunk.c#L154)、[src/celg_cursor.c L335–346](../src/celg_cursor.c#L335)
- **再現**　[`test_allocation_rollback` と `allocation_run`](../tests/test_phase2.c#L536) で幅 1 のグループに 40 スパン、5 バイトの `user_data` を配置する。初回確保と既存 16 スロットが満杯の両方で、対象 API の呼び出し開始から数えて k 回目の確保だけを失敗させる。
- **結果**　`celg_chunk_create_spans` は k = 2, 3、`celg_cursor_put_measured` は k = 5, 6 で差が出る。いずれもスロット拡張が成功し、その後のデータコピー用または最終スパン用の確保が失敗する。下表の通り、失敗直後の使用量は各 2,176 バイト増える。固定予算のアロケータでは次の処理に使える容量が減る。

| 呼び出し前 | スロット容量の変化 | 追跡中の総バイト数の変化 |
| --- | ---: | ---: |
| 空 | 0 → 16 | 1,152 → 3,328 |
| 満杯 | 16 → 32 | 3,504 → 5,680 |

- **影響範囲**　全 18 回の失敗注入で `CELG_ERR_OUT_OF_MEMORY`、出力 ID の無効化、カーソル、件数、発番状態、既存データの検査は通過した。上記 8 回ではスロット容量と確保量が変化した。全試行でグリッド破棄後の残量は 0 バイトだった。
- **根拠**　[§6.2 L581](spec.md#L581) は計測失敗時のグリッドとカーソルの完全な不変性を要求する。直接の `create_spans` に対する同等の検査は今回の追加要件。既存の `test_core.c` は計測失敗後にスロット領域が残る場合も許容している。
- **推奨修正**　ローカルの `created` にデータとスパンを先に用意し、失敗し得る操作の最後にスロットを拡張する。拡張失敗時は両方の領域を解放し、成功後に発番・スロット登録・件数更新を行う。

### P2-02 · Low · 単一スパン計測時の余分な確保

- **箇所**　[src/celg_cursor.c L202–219](../src/celg_cursor.c#L202)、[L300–303](../src/celg_cursor.c#L300)、[L335–344](../src/celg_cursor.c#L335)
- **再現**　[`test_single_span_allocations`](../tests/test_phase2.c#L474) でスロットを事前確保し、`user_data_size = 0` のまま 1 要素を 1 回で計測する。呼び出し前後のアロケータ呼び出し数を比較する。
- **結果**　`celg_chunk_create` と 1 スパンの `celg_chunk_create_spans` は追加確保 0 回。計測経由では最初の `append_span` が 16 要素分（この環境で 768 バイト）を 1 回確保する。終了時に解放されるが、この領域を確保できなければ単一スパンの配置も失敗する。
- **根拠**　[§6.1 L490](spec.md#L490) のインライン保持は満たす。計測中の一時領域も含めた追加確保 0 回は今回の検証要件であり、仕様本文では計測中の一時確保について明記されていない。
- **推奨修正**　`span_list` に先頭 1 件を値で保持し、2 件目が必要になった時点で配列を確保して先頭要素を移す。解放対象は動的配列に限定する。

### P2-03 · Low · 最大幅で丸め補正より先に範囲検査が働く

- **箇所**　[src/celg_cursor.c L256–258](../src/celg_cursor.c#L256)、[L281–298](../src/celg_cursor.c#L281)、[src/celg_chunk.c L211–218](../src/celg_chunk.c#L211)
- **再現**　[`test_maximum_offer`](../tests/test_phase2.c#L505) で `cols = INT32_MAX`、`cell_w = 1`、`origin.x = pos.x = 0`、`CELG_WRAP_CELL` とする。1 要素の計測結果に提示された幅をそのまま返す。
- **結果**　この環境の binary32 では 2,147,483,647 が 2,147,483,648 に丸められる。`celg_internal_pixels_to_cells` が先に `CELG_ERR_OUT_OF_BOUNDS`（4）を返すため、残り列数への補正に到達しない。補正後のセル幅と次の X 座標はともに `INT32_MAX` で表現できる。
- **根拠**　[§6.2 L588](spec.md#L588) の `width_px <= available_width_px` なら残り列数にクランプする規則を、計測配置の最終的な幅に適用した。[§6.1 L476](spec.md#L476) の直接ピクセル指定 API には独自の上限エラー規定がある。
- **推奨修正**　折り返し時は `0 < rem_cols <= INT32_MAX` かつ計測幅が提示幅以下で、正確な残りピクセル幅を超える場合に、幅の整数変換前に `rem_cols` を採用する。高さとカーソル加算の範囲検査は維持する。

## 検証範囲と制約遵守

- **配置・計測**　不正なハンドル、列挙値、境界矩形、要素範囲、非有限値、コールバックエラー、両モードでの消費数 0、混在高さ・改行・はみ出しを検証した。コールバック内でも元のカーソル、入力データ、残り要素と提示幅を照合した。`1.1f` の 3 列での丸め補正、`INT32_MIN` 起点、`FLT_MAX` での提示幅制限は通過した。
- **メモリ**　乗算オーバーフロー検査には配列終端の 1 つ先のポインタを渡した。全スパンと外接矩形の再計算、縮約時の先頭要素範囲、各破棄経路のサイズ一致と残量を検査した。失敗注入回数は成功時の確保数から求め、直接作成で 3 か所、計測経由で一時配列の拡張を含む 6 か所を、それぞれ空・満杯の 2 条件で検証した。
- **ヒット・遮蔽・移動**　[`test_reference`](../tests/test_phase2.c#L809) は固定シード `0xCE112002` で 9×7 セルに 2 グループ、10 チャンク各 3 スパンの配置を 100 通り生成する。入力から独立に各セルの全候補をソートし、両ポリシーで 12,600 セルの全ヒット順と 1 歩移動を照合した。最上位セルの有無から各チャンクの露出を求め、フィルタで個別にも検証した。全 8 方向・ラップと遮蔽の 4 設定・チャンク 10 起点とセル 1 起点の計 70,400 回で全ペア探索の結果と一致した。別途、重複スパン、起点チャンク全体の除外、同点時の順序、ラップ時の直交軸、64 ビットを超えるスコアの上位・下位の差を確認した。
- **言語と依存**　`CMAKE_C_EXTENSIONS OFF`、生成コマンドの `-std=c11 -Werror`、厳格な C11 コンパイルを確認した。公開ヘッダの標準ヘッダは `stdbool.h`、`stddef.h`、`stdint.h` だけで、C++20 から NONE マクロと C リンケージの関数を利用できた。コアのインクルードと未解決シンボルに外部描画・OS ライブラリ依存は見当たらず、装飾・描画順の固定定義もなかった。
- **状態と命名**　Darwin の `nm -m` で定義があるセクションは `__TEXT,__text` 162 件、`__TEXT,__const` 2 件、`__LD,__compact_unwind` 6 件。可変グローバル・静的データは検出されなかった。`nm -g` の外部定義 72 件は内部連携用を含めてすべて `T _celg_*` だった。

## 検証コマンドと結果

ローカルの arm64 Darwin、Clang 23.1.7、CMake 4.5.1。以下はすべて `/nix/var/nix/profiles/default/bin/nix develop --command bash -c` で実行したシェル内のコマンド。各構成で構成・ビルドは終了値 0、CTest は終了値 8。失敗は上記 3 件をまとめて検出する `phase2` のみ。サニタイザの診断は出ていない。

| 構成 | ビルド | CTest 成功 / 全件 | 失敗 | CTest 実時間 |
| --- | --- | ---: | --- | ---: |
| debug | 成功 | 4 / 5 | phase2 | 3.12 秒 |
| sanitize（ASan + UBSan） | 成功 | 4 / 5 | phase2 | 9.68 秒 |
| release | 成功 | 4 / 5 | phase2 | 1.45 秒 |
| core-only（C11 のみ） | 成功 | 3 / 4 | phase2 | 2.83 秒 |

`smoke`、`core`、`edge_cases` は全構成で成功。`roguelike_smoke` はサンプルを有効にした 3 構成で成功した。

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON && cmake --build build/core-only && ctest --test-dir build/core-only --output-on-failure
```

個別検証の `cmake --build --preset debug --target celg` と `cmake --build --preset debug --target test_phase2` は成功。`./build/debug/test_phase2` は終了値 1 で上記 3 件を再現した。

厳格なコンパイルの初回は `cc -std=c11 -pedantic-errors -Werror -Wall -Wextra -Iinclude -Isrc -fsyntax-only src/*.c tests/test_phase2.c` に対して Nix ラッパー由来の `-Wl,-lintl` が未使用となり終了値 1。リンクを含めた次の検証はすべて成功した。

```sh
set -eo pipefail
cc -std=c11 -pedantic-errors -Werror -Wall -Wextra -Iinclude -Isrc src/*.c tests/test_phase2.c -o build/debug/strict_phase2
printf '%s\n' '#include <celg/celg.h>' 'int main() { celg_cursor c{}; auto d = celg_chunk_desc_default(); return !celg_group_id_eq(d.group, CELG_GROUP_NONE) || !celg_chunk_id_is_none(CELG_CHUNK_NONE) || celg_cursor_init(&c,0,0,1) != CELG_OK; }' | c++ -std=c++20 -pedantic-errors -Wall -Wextra -Werror -Iinclude -x c++ - -x none build/debug/libcelg.a -o build/debug/header_check
./build/debug/header_check
nm -m build/debug/libcelg.a | awk '/\(__/ {print $2}' | sort | uniq -c
nm -g build/debug/libcelg.a | awk 'NF==3 {n++; if ($2!="T" || $3 !~ /^_celg_/) {print; bad++}} END {print n, bad+0; exit (bad || !n)}'
nm -g build/debug/libcelg.a | awk '$1=="U" && $2 !~ /^_celg_/ {print $2}' | sort -u
grep -h '^#include' include/celg/celg.h src/* | sort -u
grep 'celg_cursor.c"' build/debug/compile_commands.json | head -2
```

## 修正対応結果

修正コミットは `9fab6ba`（fix(core): resolve Phase 2 review findings P2-01 through P2-03）。`tests/test_phase2.c` は修正コミットでも今回の検証でも変更なし。

- **P2-01** — `celg_chunk_create_spans` のスロット配列拡張を最後に移し、拡張に失敗した場合は確保済みの `user_data` とスパンバッファを解放する。
- **P2-02** — 最初のスパンを `span_list` 内に直接格納し、単一スパンの計測配置に必要な一時割り当てを 0 回にした。
- **P2-03** — `width_px <= available` かつ `width_px > exact_width` の場合は、浮動小数点の丸めによる超過を `int32_t` への変換前に検出し、幅を `free_cols` に制限する。

Nix devShell で、4 構成の CMake 構成・ビルド・CTest がすべて終了値 0。

| 構成・検証 | 結果 |
| --- | --- |
| `debug` | 5/5 成功 |
| `sanitize`（ASan + UBSan） | 5/5 成功 |
| `release` | 5/5 成功 |
| `core-only`（サンプル無効、警告をエラー扱い） | 4/4 成功 |
| `celg_roguelike --headless-smoke` | 2,412 チェック、失敗 0、終了値 0 |
| `gitleaks dir --redact .` | 検出 0、終了値 0 |
| `gitleaks git --redact --log-opts=--all .` | 20 コミットをスキャン、検出 0、終了値 0（Nix ストアの Git を使用） |
| `git diff --check` | 出力なし、終了値 0 |
