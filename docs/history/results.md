# 検証報告 0.1.0

> 旧版の記録。以下のコマンドや設計は [0.4.0 以前](https://github.com/sugishun-tech/hayate/tree/0.4.0) のもの。現行版は[利用ガイド](../usage.md)と[ベンチマーク](../benchmark.md)を参照。

2026-12-28。Debian 13、x86-64 共有仮想環境。速度目標は未達。特に Jagger に対しては速度と KWDLC 上の分割精度の両方に差が残る。「最速」は実証していない。

## 何を比較したか

- [CLI 実測と KWDLC](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/jagger.md) は起動、標準入力、出力整形と書き込みまで含む。厳密版の分かち書きは自作9分野で 6.86 MB/s、MeCab 4.98 MB/s、Jagger 125.18 MB/s。KWDLC の文内境界 F1 はそれぞれ 93.414%、93.323%、98.968%。KWDLC は JUMAN 系の分割で、Jagger だけがその訓練部分を使用。汎用的な優劣を直接決める評価ではない。
- 本ページの C API はメモリ上の入力から結果を走査するまで。CPU 4 に固定、1スレッド、GCC 14.2.0 -O3 -g、CPU 表示 2.30 GHz、標準辞書は 33,800,164 byte。入力と辞書を読み、全件1回のウォームアップ後、コーパスを整数回反復した試行を7回。時計は CLOCK_MONOTONIC。改行バイトは除く。入力全体のキャッシュは使わない。計時時に CPU 周波数・物理コアの専有や他ジョブの負荷は固定できず、実験ごとの絶対値は動く。
- exact、segment、point は出力トークンの長さを合算。full と fast はさらに全属性の長さと未知フラグを合算する。search は正規化を実行してキー長を加算。MeCab は同じ元データで構築した UTF-8 辞書を用い mecab_sparse_tonode2 の全非番兵ノードの長さを合算。比較の近い組は exact と MeCab。タグ出力、境界だけの分類、Python の dict 生成の速度は区別する。

## 単一ワーカー

自作9分野は270行、入力 21,396 byte、7,555 文字。各試行は 1,500,000 byte 以上。± は中央絶対偏差（MAD）。P50/95/99 は別計時の1文書ごとの μs。短文では時計のオーバーヘッドを含む。RSS は入力・辞書・バッファを含むプロセスの最大値であり、メモリを専有する量とは一致しない。

| 条件 | MB/s ± MAD | GB/s | 百万字/s | 百万語/s | 文書/s | P50 / P95 / P99 μs | RSS KiB |
|---|---:|---:|---:|---:|---:|---:|---:|
| exact | 9.934 ± 0.386 | 0.00993 | 3.508 | 2.110 | 125,355 | 5.77 / 14.38 / 38.56 | 28,396 |
| full | 9.238 ± 0.117 | 0.00924 | 3.262 | 1.962 | 116,582 | 6.65 / 17.24 / 153.54 | 33,772 |
| fast | 30.943 ± 1.220 | 0.03094 | 10.926 | 6.337 | 390,475 | 1.51 / 3.73 / 4.48 | 33,004 |
| search | 38.381 ± 2.059 | 0.03838 | 13.552 | 7.778 | 484,334 | 1.51 / 3.58 / 4.73 | 27,628 |
| MeCab | 6.828 ± 0.050 | 0.00683 | 2.411 | 1.453 | 86,163 | 8.67 / 23.29 / 71.46 | 23,336 |

厳密版はこの測定で MeCab の約1.45倍。fast は同じ精度を保っていない。標準の厳密版と同じ経路を返す segment は 10.03 MB/s。実験用 point は 160.12 MB/s だが独立80文の境界 F1 は 82.11%。別途、[KWDLC で学習した文字境界分類器](https://github.com/sugishun-tech/hayate/blob/0.4.0/bench/pointwise/README.md)では、辞書なしの int8 SSE2 版が 89.85 MB/s、境界 F1 98.05%。この値はタグとオフセットを返す本体の性能に含めない。

| 入力 | 件数 | exact MB/s | fast MB/s | search MB/s | full MB/s | MeCab MB/s |
|---|---:|---:|---:|---:|---:|---:|
| 求人 | 24 | 14.51 | 90.97 | 108.68 | 13.24 | 9.64 |
| 検索クエリ | 64 | 30.16 | 112.46 | 112.95 | 24.29 | 11.68 |
| Wikipedia「ネコ」 | 131 | 9.95 | 38.94 | 40.99 | 8.86 | 5.55 |
| livedoor ニュース | 288 | 6.09 | 25.34 | 37.56 | 7.32 | 5.01 |
| 1,369,344 byte の1行 | 1 | 9.69 | 39.22 | — | — | — |
| 「生」8,192字 | 1 | 38.18 | 163.60 | — | — | — |
| ASCII 同字 1 MiB | 1 | 187.14 | 337.66 | — | — | — |

ニュースで full が exact を超えた。同じ経路に属性参照を加えており、別時刻でのゲスト負荷やキャッシュ状態が影響する。小規模な反復入力は非常に温まりやすい。同じ話題・同じクエリの繰り返しを初見文書の速度と解釈しない。[全条件と個別試行](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/native.json) は9分野それぞれの結果も含む。求人検索用の近似では C++ や全角英数を扱えるが検索品質や再現率の評価は別途必要。

## 属性の精度

[自作の独立80文](https://github.com/sugishun-tech/hayate/blob/0.4.0/tests/gold_holdout.tsv) は516語、文内境界429か所。生成 AI が正解を作成し人による二重確認なし。一般化の保証には使えない。分割を誤った語も各属性の不正解に含める。読みは正解を指定した458語のみ。未知は辞書未収録の正解表層に対して区間と未知フラグの両方が合う割合。辞書を変えると分母も変わる。文完全は区間、品詞、原形と評価対象の読みをすべて満たす割合。単位は %。

| モデル | 境界 P | 境界 R | 境界 F1 | 品詞 | 原形 | 読み | 未知 | 分割一致文 | 文完全 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| IPADIC full | 97.48 | 99.07 | 98.27 | 96.51 | 96.71 | 94.10 | 70.00 | 87.50 | 68.75 |
| MeCab IPADIC | 97.48 | 99.07 | 98.27 | 96.51 | 96.71 | 94.10 | 70.00 | 87.50 | 68.75 |
| fast | 96.88 | 94.17 | 95.51 | 87.60 | 88.18 | 85.37 | 75.00 | 70.00 | 43.75 |
| search | 96.88 | 94.17 | 95.51 | 87.60 | 88.18 | 85.37 | 75.00 | 70.00 | 43.75 |
| mini full | 91.26 | 94.87 | 93.03 | 85.66 | 85.85 | 75.11 | 55.17 | 58.75 | 21.25 |

標準 full は境界 425/436、再現 425/429、品詞 498/516、原形 499/516、読み 431/458、未知 14/20、文完全 55/80。未知の分母は小さい。定番40文では境界 F1 94.69%、分割一致 33/40、文完全 28/40。難しい例で正解を強制する例外処理は入れていない。

同じ IPADIC から作成した MeCab 辞書に照合すると定番40文と独立80文で全比較属性が一致した。自作速度用270文書では区間一致268件、品詞・原形・読み・活用型・活用形・未知フラグまで含む一致262件。完全互換は主張しない。[比較データ](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/accuracy/comparison.json) と [分野別結果](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/accuracy/gold_holdout-full.json) を参照。

## 起動、並列、密な候補

[追加測定](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/extra-merged.json) では、別 inode のモデルを使った Python からのモデルオープン＋短文初回分割（import 除外）が通常時 7.25 ms、POSIX_FADV_DONTNEED を個別ファイルに助言した時 20.21 ms。各7回の中央値。助言がすべて反映される保証はなく、物理ディスクの完全なコールドスタートとは呼べない。C 単体のモデル open と初回1周は native.json の open_ms と first_pass_ms に記録した。

同一入力を64セット（17,280行）にして C の hy_batch を Python から呼んだ。スレッド生成・結果コピーを含み、入力の用意・Python への結果展開を除く。ワーカー数を昇順・降順に入れ替え、1回のウォームアップ後に7回計時し、全トークンがバイト単位で一致することを確認。CPU 集合は 0, 1, 3, 5。1スレッド 10.36 MB/s、2スレッド 19.34、4スレッド 29.43。4スレッドで2.84倍、Amdahl 式へ代入した見かけの並列化率は約86%。スレッド生成とゲスト負荷を含む参考値。

長さ1〜64の「語」の連続を、異なる4接続 ID で登録した辞書に6,800字を入力した。候補は1,732,736個。通常版の 0.0175 MB/s に対し、右 ID をまとめる HY_MERGE は 0.8953 MB/s。どちらも107語。通常文では縮約の探索コストがかかる。繰り返しが極端に多い辞書では `make build/hayate-compact` を選択できる。先に行った通常版のみの追加試行も extra.json に残した。

## 最適化の再検証と回帰検査

追加の [混合9分野](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/paired.json) と [実ニュース](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/paired-news.json) では、5条件を1組として実行順序を回転・反転させ10組ずつ測定した。各組で標準の速度を比較対象の速度で割った比の中央値と、組を復元抽出した5,000回のブートストラップのパーセンタイル95%区間。1より大きいと標準が速い。各組は同じゲストで連続実行しており独立性は限定的。ニュース測定の一部では他の再検査と CPU 4 の利用時間が重なった。キャッシュ状態や VM の変動を含む探索結果として扱う。

| 変更した対照条件 | 混合の比 [区間] | ニュースの比 [区間] |
|---|---:|---:|
| 前駆を毎回リスト走査 | 1.16 [0.95, 1.42] | 1.15 [0.92, 1.29] |
| 同一端点・右 ID で縮約 | 1.29 [1.01, 1.57] | 1.03 [0.59, 1.40] |
| 全辺を整列配列で検索 | 1.16 [1.08, 1.36] | 1.02 [0.75, 1.19] |
| 支配候補も保持 | 1.13 [0.98, 1.43] | 0.93 [0.64, 0.97] |

標準の辞書は支配候補を除くことで 34,242,092 → 33,800,164 byte、未知テンプレート込み 392,150 → 378,867 候補になった。ニュースでは削減前が速い結果もあり、一律に高速化する根拠はない。削減は辞書サイズと候補数を抑える目的でも採用した。条件を切り替えられる。標準、整列、削減なし、右状態縮約で混合・Wikipedia・ニュースの全属性 CLI 出力の SHA-256 が一致した。[照合記録](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/model-equivalence.txt)

固定値による回帰検査は**警告あり**。同一の build/speed を再実行しても、初回計測の80%を下回る条件が2回ともあった。混合 exact は初回比0.775、再検0.767。出力数は同じ。バイナリを再コンパイルして SHA-256 が一致することを確認し、交互に実行した混合 exact の比は [1.011、95%区間 0.987〜1.185](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/recompile.json)。コード変更に起因する退行とは識別できない。固定しきい値を緩めて合格扱いにはしていない。比較には同一ホストの旧版を保存し paired.py で順序を入れ替えて測定する方法を推奨する。

[GCC と Clang の比較](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/compiler.md) は別の CPU に固定し、LTO、PGO、native とその同時適用を評価した。測定時刻と負荷が異なるため本表とは別集計とした。

## 検査状況

- C の単体・並列・全バイト分割のストリーム検査、Python 10テスト、882入力×2種類の辞書による全経路照合、破損辞書16種類に合格。テスト結果は [tests.txt](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/tests.txt)。
- 決定的シードの有効文字列10万件と変異・任意バイト列10万件を検査。[fuzz.txt](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/fuzz.txt) に記録。固定の混合文を各モードで予熱した後、同じワーカーで計1万回の解析中、リンカーで捕捉した malloc/calloc/realloc は0回。Python や CLI やスレッドの生成、予熱より大きな入力はこの保証に含まない。
- [初回のサニタイザ](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/sanitizers.txt) で TSan は通過。LSan は終了処理でゲストの制約により失敗。検出器を分け、ASan＋UBSan は leak 検査を無効にして6万件完走。[Valgrind Memcheck](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/memcheck.txt) は272確保、272解放、終了時0 byte、0エラー。LSan 単独の正常終了は未確認。
- Debian 13 amd64 で dpkg-deb が生成したファイルを作業領域に展開。全14ファイルの検算、C サンプル、CLI、システム Python と展開したライブラリ、ユーザー辞書再構築を確認した。[展開検査](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/deb.txt)。実機の apt インストール・アンインストールは行っていない。

## 再現

基本テストと標準ベンチはオフラインで動く。速度単位は十進 MB/s、GB/s。プロジェクトのルートで実行する。CPU 番号は実機の割当てに合わせる。大きい辞書を複数同時生成するとメモリが増えるため、比較用は順次ビルドを推奨する。

```sh
make test
make fuzz
make sanitize
make tsan
make memcheck
make bench
make extra
make profile
make perf
```

LSan が使えない場合の分離測定は `make sanitize ASAN_OPTIONS=detect_leaks=0:halt_on_error=1` と `make memcheck`。最後の2つのプロファイルには binutils と linux-perf が必要。PMU が利用できないと make perf は停止する。Cachegrind は `bench/cache.sh`。コピー帯域は `make build/bandwidth && taskset -c 5 build/bandwidth`。検証した GCC/Clang の版と追加コマンドは [コンパイラ比較](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/compiler.md) に記載。

以下は外部コーパスと比較用 MeCab を用意した実験。任意の外部入力は [出典一覧](https://github.com/sugishun-tech/hayate/blob/0.4.0/NOTICE.md)、MeCab ビルドは [CLI 比較](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/jagger.md) を参照。Wikipedia は保存 HTML の p 要素から40文字超を取り、注・スクリプト等を除外。ニュースはアーカイブ内の各媒体でファイル名順先頭32件、計288件を使用。外部入力を省くときは prepare.py のオプション、MECAB_DIC と build/compare、run.py の --mecab を省略する。bench/accuracy.sh の MeCab 参照には mecab-python3 1.0.12 を使った。

```sh
make all mini build/speed build/merged build/linked build/sorted.hyd build/all.hyd
python3 bench/prepare.py --wiki /path/to/neko.html --news /path/to/ldcc-20140209.tar.gz
export MECAB_DIC=../research/mecab-bench/dic
export MECAB_FLAGS=-I../research/mecab-bench/mecab-0.996/src
export MECAB_LIBS='../research/mecab-bench/mecab-0.996/src/.libs/libmecab.a -lstdc++ -lm'
make build/compare
python3 bench/run.py --cpu 4 --variants --mecab "$MECAB_DIC" --target 1500000 --rounds 7 --out build/native.json
python3 bench/extra.py --cpus 0,1,3,5 > build/extra.json
python3 bench/paired.py --cpu 4 > build/paired.json
python3 bench/paired.py --cpu 4 --corpus livedoor > build/paired-news.json
bench/accuracy.sh
```

回帰テストは測定を保存し、変更後に `python3 bench/regression.py --cpu 4 --baseline build/native.json`。旧 build/speed を別名で保存した場合は `python3 bench/paired.py --cpu 4 --baseline /path/to/old-speed`。後者は同一フォーマットの辞書とハーネスが必要。比較用 JSON は build/ 以下に保存し、配布時の results/ を上書きしない。

## 範囲の限界

独自エンジンは CPU の汎用命令を使用。SSE2 は別の境界分類器で検証した。すべてのアルゴリズムや SIMD 命令セットを実装して順位付けしたわけではない。特に BOLT、AVX2 / AVX-512 の DP、ARM NEON、Huge Pages、NUMA、専用コード生成と全体変換器へのコンパイルは未実測。Jagger・MeCab 以外の競合は文献調査。辞書追加はオフラインでの再構築、ストリーミングは行単位という範囲。未知の分野や大規模運用では別に精度とメモリの検査が必要。
