# celg Phase 1 コアレビュー

対象は `remyroez/core-tests-audit` の `eb85bb0` にある公開ヘッダと `src/` 全体。判定には [Phase 1 仕様](spec.md)、実装、追加テストの実測値を使用した。コアと公開ヘッダの変更は行っていない。

> **現在の状態: 修正済み** — 本レビューの全指摘は対応完了しています（詳細は末尾の「[修正対応結果](#修正対応結果)」を参照）。以下の本文はレビュー当時の記録です。

## レビューサマリー

**要修正。** ピクセル寸法の切り上げで 1 セル不足する例と、グリッド内側の点が範囲外になる例を公開 API で確認した。後者は §7.1 の式を単精度で評価した結果と §1 の半開区間が一致しないため、仕様上の判断も必要になる。ほかに、極端なスロット数と発番回数で問題が生じる。

| Critical | High | Medium | Low | Note |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 0 | 2 | 2 | 1 |

4 構成ともビルド成功。既存の全テストは通過し、追加した `edge_cases` は P1-01〜04 の 4 条件を報告して失敗した。各条件を最後まで評価し、いずれかの不一致で終了コード 1 を返す。CTest 側で失敗を成功扱いする設定はない。

## 指摘事項

### P1-01　Medium　ピクセル寸法の切り上げで占有範囲が不足する

- **箇所**　`src/celg_chunk.c:140` の `pixels_to_cells`。
- **再現**　`test_pixel_extent`。セル寸法を 3×3 px とし、`celg_chunk_create_from_pixels` に幅・高さとも 33,554,428 px を渡す。両軸とも期待値 11,184,810 に対し 11,184,809 を返す。入力は単精度で正確に表せる整数だが、3 で割った余り 1 が `ceilf` の前の単精度除算で消える。
- **根拠**　§6.1 は各軸を切り上げる。実測のセル数を 3 倍すると入力より 1 px 小さくなる。
- **推奨**　両オペランドを除算前に `double` に拡張し、`ceil` 後に `INT32_MAX` と比較してから整数化する。入力が表現限界に近い場合も切り上げ後の寸法が元の幅・高さを覆うことを確認する。

### P1-02　Medium　右下端の内側が範囲外になる

- **箇所**　`src/celg_hit.c:126–131` の `pixel_to_index`。影響先は `celg_pixel_to_cell` と `celg_hit_test_pixel`。
- **再現**　`test_fractional_edge`。3×3 グリッド、セル幅・高さ `1.1f`、右下セルにチャンクを置く。両軸の座標を `nextafterf(metrics.total_width_px, 0)` とする。点は約 3.299999952、格納済みセル寸法を 3 倍した境界は約 3.300000072。点は境界より小さいが、単精度の商が 3 に丸められ、変換は `CELG_ERR_OUT_OF_BOUNDS`、ヒットは `CELG_HIT_NONE` になる。
- **根拠**　§1 の半開区間に基づき、テストはセル (2, 2) とそのチャンクを期待する。§7.1 の `floorf(px / cell_w)` を文字どおり単精度で評価すれば現実装の結果にもなる。どの段階の丸めを優先するか明記したい。
- **推奨**　格納済みの座標とセル寸法を `double` に拡張してから除算し、`floor` と範囲検査を行う。§7.1 に境界直前の例と演算精度を追記する。

### P1-03　Low　最終スロットの次に走査添字が 0 に戻る

- **箇所**　`src/celg_grid.c:57–64`、`src/celg_group.c:233`、`src/celg_chunk.c:371,401`、`src/celg_hit.c:167,177,263,272`、`src/celg_nav.c:229,236,348`。
- **再現範囲**　`test_slot_limit` は容量 2³¹ からの `celg_internal_grow` が 64 bit 環境で `UINT32_MAX` 個分を要求することを、必ず失敗を返す検査用アロケータで確認する。現行の 1 始まりの走査に必要な「最大添字の次も表現可能」という条件が成立しない。数百 GiB の配列確保や末尾までの実走査は行っていない。
- **影響と根拠**　§2.2 は添字 0 を無効とする。`*_used == UINT32_MAX` になると、`uint32_t i` の `i <= *_used` が増分後も真のままで、次の `i - 1u` が配列の末尾を越える。列挙では出力容量が残っている場合に該当する。§5.1、§6.1、§7、§8 の列挙・検索に影響する。
- **推奨**　現行走査を維持するなら容量上限を `UINT32_MAX - 1u` にし、上限到達後は拡張を拒否する。全添字を使う場合は全走査を 0 始まりの `i < used` に統一し、ID 作成時だけ 1 を足す。その場合は容量を検査する白箱テストも新しい走査の終了条件に合わせる。

### P1-04　Low　発番上限で前面化の優先順位が逆転する

- **箇所**　`src/celg_group.c:77,212`、`src/celg_chunk.c:122,350` の `grid->next_seq++`。
- **再現**　`test_order_rollover`。同じセルに未所属チャンクと不透明グループを作り、内部の次回発番値を `UINT64_MAX` に設定する。グループ、チャンクの順に前面化すると後者の番号が 0 に戻り、後配置優先でもグループ背景が勝つ。通常の操作回数では到達が極めて難しい。
- **根拠**　§5.1、§6.1 の単調増加と §7.2 のコンテナ順。§8.3 の同点比較にも同じ番号を使う。
- **推奨**　発番を 1 関数に集約し、枯渇時のエラーと状態維持を仕様化する。相対順を保つ再採番を許すなら、公開済みの番号の扱いも明記する。

### P1-05　Note　有限なセル寸法から非有限の矩形が返る

- **箇所**　`src/celg_grid.c:83–86,249–250`。
- **再現**　`test_float_limits`。2×2 グリッドを `FLT_MAX` のセル寸法にリサイズし、2×2 のチャンクを置く。この環境ではグリッド全幅とスパン幅がともに `inf` となった。
- **根拠**　§4.1 は正の有限なセル寸法を許容し、§3.2 は積を返す。積が `float` に収まらない場合の扱いは未規定のため、このケースは観測結果だけを出力する。
- **推奨**　積の表現範囲を事前に検査し、範囲を越える場合のステータスや既存状態の扱いを仕様に定める。非有限値が許される場合もホストが判別できるよう明示する。

## テストと実装の確認結果

- **引数・ハンドル**　既存の `core` と追加テストで NULL、無効 ID、任意の出力先、配列の件数照会・不足時の先頭部分・十分な容量、再利用後のスロット順を確認。予約値と未定義値の組み合わせでは未定義値が優先された。グリッドとグループのクリア、個別破棄、所属チャンクの連動破棄、世代の `UINT32_MAX → 1` を確認した。
- **確保と解放**　`tests/test_allocator.h` に追跡処理を共通化。通常作成・ピクセル指定作成の 2 系統で、それぞれ成功時に観測した全確保位置を 1 回ずつ失敗させた。40 組の生成・更新中に配列拡張も発生する。失敗時は既存 ID、件数、所属、データを確認した。再確保の NULL 禁止、旧サイズ、解放サイズ、奇数長 1・3・7・13・17 と構造体のアライメントを検査した。`SIZE_MAX` 近傍は要求サイズを記録してアロケータで拒否した。
- **保持メモリ**　8 回のグリッド生成・破棄ごとに、40 組の生成と一括クリアを 12 回、個別の作成・破棄を 100 回反復。クリア後はグリッドとスロット配列 2 本の計 3 領域で保持量は一定。確保失敗後もグリッド破棄時の残存は 0 件・0 バイト。チャンクのコピー失敗直前に拡張できた配列は次回用に保持される。
- **優先順位・移動**　多層の全ヒット順、短いバッファ、背景、表示・対話フラグ、前面化、8 方向、負座標、空の交差、グループ補完、仮想起点、Tier、64 bit を超えるスコア、同点時の順序と添字を確認した。フィルタは ID のみを見る純粋な述語とし、呼び出し回数を仮定していない。
- **遮蔽**　タイル状・重複・高さの異なる覆い、1 セルだけの隙間、画面外へのはみ出しと不透明背景を検査。`test_random_exposure` は固定シード `0xCE110001` で 7×6 セルに独立したコンテナ 18 個を置く 300 配置を生成。各配置を両ポリシーで評価し、参照側は生成データだけで全セルの勝者を決めた。候補ごとに絞り込んだ検索結果との不一致はなかった。
- **実装の読み取り**　矩形端点と仮想起点は符号付き 64 bit、スコアは標準型の上位・下位 64 bit を使う。遮蔽走査は行内で覆いの右端へ進み、覆いの下端の最小値で次行を決める。調査範囲で別名規則違反や未初期化フィールドの読み取りは確認しなかった。発番・添字・浮動小数点変換の留意点は上記のとおり。

## 制約遵守

| 項目 | 結果 |
| --- | --- |
| ISO C11 | `CMAKE_C_EXTENSIONS OFF`、実際の `-std=c11 -Werror` と追加の `-pedantic-errors` ビルドを確認。独自の整数拡張なし。 |
| 外部依存・描画分離 | 公開ヘッダは標準 3 ヘッダのみ。内部も標準 C のメモリ・数学処理のみ。描画、フォント、色、OS 入力の定義なし。サンプル無効時は C コンパイラのみで構成成功。 |
| 可変グローバル状態 | ソースと `nm -m` の両方でコアに該当なし。ローカル定数とアンワインド情報を可変データから区別した。 |
| 接頭辞 | 公開型・列挙子・マクロ・関数を確認。`nm -g` の定義済み外部関数 62 個は内部用を含め全件 `_celg_` で開始。先頭の下線は Mach-O の表記。 |
| C++20 | 公開ヘッダの `extern "C"` と両 NONE マクロ、インライン判定、C ライブラリとのリンク・実行を確認。 |

## 検証コマンドと結果

ローカル arm64 Darwin、Nix devShell、Clang 23.1.7、CMake 4.5.1。以下の各行を `/nix/var/nix/profiles/default/bin/nix develop --command bash -c '…'` 内で実行した。

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset sanitize && cmake --build --preset sanitize && ctest --preset sanitize
cmake --preset release && cmake --build --preset release && ctest --preset release
cmake -B build/core-only -G Ninja -DCELG_BUILD_EXAMPLES=OFF -DCELG_BUILD_TESTS=ON -DCELG_WARNINGS_AS_ERRORS=ON && cmake --build build/core-only && ctest --test-dir build/core-only --output-on-failure
```

| 構成 | 構成・ビルド | CTest | 失敗 | 終了コード |
| --- | --- | --- | --- | ---: |
| debug | 成功 | 3/4 通過 | edge_cases | 8 |
| sanitize | 成功 | 3/4 通過 | edge_cases | 8 |
| release | 成功 | 3/4 通過 | edge_cases | 8 |
| core-only | 成功 | 2/3 通過 | edge_cases | 8 |

`smoke`、`core` は全構成で通過。`roguelike_smoke` は有効な 3 構成で通過。`sanitize` のコンパイル引数に `-fsanitize=address,undefined` を確認し、実行ログに ASan/UBSan の診断はなかった。

追加検証は以下のとおり。シンボル、C++20、厳密な C11 の各検査は成功した。

```sh
nm -g build/debug/libcelg.a | awk '$2 == "T" {++n; if ($3 !~ /^_celg_/) exit 1} END {print n, "celg functions"}'
nm -m build/debug/libcelg.a | awk '/__DATA|__BSS|__common/ {print; exit 1}'
printf '%s\n' '#include <celg/celg.h>' 'int main() { auto g = CELG_GROUP_NONE; auto c = CELG_CHUNK_NONE; return !(celg_group_id_is_none(g) && celg_chunk_id_is_none(c) && celg_grid_config_default().cols == 80); }' | c++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iinclude -x c++ - -x none build/debug/libcelg.a -o build/debug/check_header
build/debug/check_header
cc -std=c11 -pedantic-errors -Wall -Wextra -Wconversion -Wshadow -Werror -Iinclude src/*.c tests/test_smoke.c -o build/debug/strict_smoke
build/debug/strict_smoke
```

初回の Nix 実行はキャッシュロックの権限不足により再実行した。追加の C11 構文検査のみの実行では、Nix が渡すリンカ引数が未使用警告になったため、上記のリンク・実行まで含む検査で確認した。`git diff --check` は devShell 内で Git が見つからず、通常の作業シェルで実行して通過した。

## 修正対応結果

`0ce8cf5` で P1-01〜P1-05 に対応した。

| 指摘 | 対応 |
| --- | --- |
| P1-01 | `double` 精度で除算・`ceil` を行い、元のピクセル寸法を覆うことを確認するガードを追加した。 |
| P1-02 | ピクセル座標の範囲判定に `double` 精度の半開区間を使用する。 |
| P1-03 | スロットの上限を `CELG_MAX_SLOTS = UINT32_MAX - 1` に設定した。 |
| P1-04 | `celg_internal_next_seq` で発番を集約し、枯渇時は相対順を保って `order_seq` をその場で再採番する。追加のメモリ確保は発生しない。 |
| P1-05 | `float` の表現範囲を超えた場合に `inf` となり得ることを [仕様 §3.2、§4.1](spec.md) に明記した。 |

Nix devShell で上記 4 構成の構成・ビルド・CTest を再実行した。`tests/test_edge_cases.c` は修正前の版から変更せず、全構成で `edge_cases` が通過した。

| 構成 | 構成・ビルド | CTest | 終了コード |
| --- | --- | --- | ---: |
| debug | 成功 | 4/4 通過 | 0 |
| sanitize | 成功 | 4/4 通過 | 0 |
| release | 成功 | 4/4 通過 | 0 |
| core-only | 成功 | 3/3 通過 | 0 |

`./build/debug/examples/roguelike/celg_roguelike --headless-smoke` は 1,038 チェック、失敗 0 件、終了コード 0。
