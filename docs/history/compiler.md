# GCC と Clang の実測比較

> 旧版の記録。以下のコマンドや設計は [0.4.0 以前](https://github.com/sugishun-tech/hayate/tree/0.4.0) のもの。現行版は[利用ガイド](../usage.md)と[ベンチマーク](../benchmark.md)を参照。

Debian 13 の共有ゲストが報告する Intel Xeon Platinum 8573C、2.30 GHz、x86-64 を使用。2026-12-28 に `taskset -c 6` で論理 CPU 6 に固定した。スレッドは1本。物理 CPU の専有、周波数固定、他ジョブの停止、コールドキャッシュの再現はできていない。

## 設定

GCC 14.2.0 と Clang 19.1.7 で同じ C17 ソースをビルドした。GCC は既定のリンカー、Clang は LLD 19.1.7 に統一。比較単位はコンパイラとリンカーの組。共通フラグは `-O3 -std=c17 -Wall -Wextra -Iinclude -pthread`。以下の5条件をそれぞれ測定した。

| 略記 | 追加設定 |
|---|---|
| base | 追加なし |
| lto | リンク時最適化 `-flto` |
| native | 実行機向けの命令選択 `-march=native` |
| pgo | GCC は `-fprofile-generate` → `-fprofile-use`、Clang は `-fprofile-instr-generate` → `llvm-profdata merge` → `-fprofile-instr-use` |
| combined | lto・native・pgo を併用し、訓練バイナリも同じ lto・native 設定で作成 |

PGO は livedoor ニュースコーパスから切り出した 288 文書（改行を除き 939,609 byte）で exact と full を各1プロセスずつ実行し、カウンタを合算した。辞書や分割規則の学習は含まない。評価に用いる mixed9 と Wikipedia には訓練文書と同一の行がない。対象辞書は全条件で 33,800,164 byte の同じ IPADIC モデル。

[測定ハーネス](https://github.com/sugishun-tech/hayate/blob/0.4.0/bench/speed.c) で、文書をメモリに読み込み、辞書を開き、入力全体を一度処理した後に計時する。exact は各語のバイト長を合計する。full ではさらに品詞、原形、読み、活用型、活用形のバイト長と未知フラグを合算する。ファイル出力や Python オブジェクトの組み立ては含まない。

各試行は入力 350,000 byte 以上となる整数回の全件反復。各ビルド・入力・モードにつき4試行を2プロセス、合計8試行。コンパイラを交互に切り替え、2巡目はビルドの順序を反転。プロセス内の4試行はキャッシュや負荷の影響を共有する。表は中央値と中央絶対偏差（MAD）、単位は十進 MB/s。text 列は GNU `size` の text 欄の byte 数で、命令列のほか読み取り専用データ等も含む。

## 実測

|ビルド|text|mixed9 exact|mixed9 full|Wikipedia exact|Wikipedia full|相対比¹|
|---|---:|---:|---:|---:|---:|---:|
|GCC base|20,741|5.06 ± 0.41|3.85 ± 1.54|5.22 ± 0.15|4.98 ± 0.34|1.000×|
|GCC lto|17,529|4.09 ± 1.35|5.04 ± 0.62|5.68 ± 0.65|5.03 ± 0.81|1.038×|
|GCC native|21,017|5.49 ± 0.50|6.09 ± 0.49|4.72 ± 0.77|5.18 ± 0.87|1.127×|
|GCC pgo|20,505|5.56 ± 0.90|5.50 ± 0.76|5.75 ± 0.98|4.79 ± 0.91|1.135×|
|GCC combined|17,862|4.68 ± 2.34|4.82 ± 1.58|5.05 ± 1.59|4.36 ± 1.57|0.994×|
|Clang base|19,952|4.24 ± 0.23|4.61 ± 0.31|3.79 ± 0.79|3.80 ± 0.44|1.000×|
|Clang lto|17,032|5.43 ± 1.03|5.32 ± 0.76|5.34 ± 0.78|4.41 ± 0.71|1.247×|
|Clang native|20,523|6.03 ± 0.81|5.39 ± 0.12|5.57 ± 1.10|5.00 ± 0.63|1.340×|
|Clang pgo|22,907|5.30 ± 2.22|5.01 ± 1.24|4.42 ± 0.94|5.56 ± 1.49|1.234×|
|Clang combined|20,239|5.85 ± 0.98|3.96 ± 0.13|3.81 ± 0.13|3.49 ± 0.06|1.022×|

¹ 各入力・モードごとに同じコンパイラの base の中央値で割り、4条件の比を等しい重みで幾何平均した。± は MAD を表し、信頼区間ではない。

全10ビルドの語数は mixed9 が 270 文書・21,396 byte で 4,545 語、Wikipedia が 131 文書・68,579 byte で 14,194 語。全条件で、同じ入力・モードの処理件数、反復数、語数、検算値が一致した。検算値は長さとフラグの合計なので、異なる語列が同じ値をとる場合がある。バイト単位の同値性や正解率はこの検査では判定できない。

Clang の native は同じコンパイラの base 比で各列 1.17〜1.47 倍を記録した。GCC の pgo は 0.96〜1.43 倍で、Wikipedia の full は低下した。3設定の併用は両コンパイラとも幾何平均で base に近い。LTO 単独では text が GCC で約15%、Clang で約15%縮小した。

測定の順番で速度が大きく変わる。例として GCC の combined・mixed9 exact は初回プロセスの中央値が 6.86 MB/s、逆順での2回目が 2.26 MB/s だった。GCC の base・mixed9 full も同じく 5.15 から 2.17 MB/s に変動した。共有ゲストで得た速度差をコンパイラの効果にすべて帰属させる根拠は乏しい。配布用に特定の CPU 向け命令やプロファイルを必須とする結論は保留し、占有できる環境での再測定を勧める。

生の測定値、コンパイラとオプション、SHA-256、各入力・モードの語数と検算値は [compiler.json](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/compiler.json) に保存した。起動時間や CLI を含む他の計測との速度比は取っていない。

## 生成コードの確認

- GCC の base では `hy_analyze` と `hy_get` が独立したシンボルとして残る。lto では両シンボルが消え、計時ループが呼ぶ `one` のコードが大きくなる。pgo では低頻度の分岐が `hy_analyze.cold` に分離された。
- GCC の native で YMM/ZMM オペランドを持つ命令が見えた箇所は `main`、`hy_get`、`hy_open`。Clang の native では `hy_analyze` 内の同一文字種の連長情報を書き戻す部分にも YMM を使う `vpscatterqd` が現れた。逆アセンブルで確認した命令の存在だけから、実行頻度や高速化への寄与は推定できない。
- GCC の combined で `one` の `n` と `t` に `-Wmaybe-uninitialized` が出た。使用直前に `hy_analyze` を呼び、成功時は必ず両方が設定される。失敗時は `check` から `exit` に到達する。警告を抑制するフラグは指定していない。

## 再現

プロジェクト直下で実行する。比較用に `taskset`、GNU `size`、GCC、Clang、LLD、`llvm-profdata`、プロファイル計測用ランタイムをローカルに用意する。Clang の実行ファイルにバージョン番号が付く環境では LLVM の bin ディレクトリを PATH に追加する。

```sh
make
python3 bench/prepare.py --news /path/to/ldcc-20140209.tar.gz --wiki /path/to/article.html
CPU=6 WITH_CLANG=1 bench/compiler.sh > build/compiler-local.json
```

`WITH_CLANG=0` で GCC 限定、未指定では Clang 関連のコマンドが揃う場合に両方を測定する。CPU 番号は実行環境に合わせて変更できる。外部ファイルを持たない場合、`bench/prepare.py` の引数を省略できる。既存の `build/corpora` に外部データが残っていればそのまま使用する。livedoor がない場合は tech で訓練し、mixed9 に代えて jobs で測定する。Wikipedia がなければその列は測定しない。訓練・評価データの異なる結果は直接比較できない。

同じ設定で逆アセンブルを確認する例を示す。

```sh
mkdir -p build/compiler
gcc -O3 -std=c17 -Wall -Wextra -Iinclude -pthread -march=native src/hayate.c src/io.c src/practical.c src/spans.c swift/swift.c balanced/balanced.c precision/precision.c tags/tags.c bench/speed.c -o build/compiler/check
nm -S --size-sort build/compiler/check
objdump -d -M intel --no-show-raw-insn --disassemble=hy_analyze build/compiler/check
```

Clang を調べる場合は `gcc` を `clang -fuse-ld=lld` に置き換える。
