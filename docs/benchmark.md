# hayate 0.3.0 の速度と精度

2026-12-29 に実測。KWDLC では **同じ `balanced` で MeCab＋JUMAN 辞書を語 F1、タグ込み F1、分かち書き速度、タグ付き速度の4項目で上回った**。Jagger を上回った速度は KWDLC の分かち書きに限られた。自作例と初期化コストも下に示す。

## KWDLC の結果

分割規約に合わせて主比較は MeCab 0.996＋JUMAN 辞書 7.0。Jagger は 2026-12-03 版。評価用700文書、2,195文、35,869語で、精度はマイクロ F1（%）。速度は同じ評価文を反復した入力に対する CLI の実時間で、9回の中央値、単位は MB/s。各方式とも通常出力と分かち書きの語列が全件で一致した。

| 方式 | 境界 F1 | 語 F1 | 語＋5属性 F1 | 分かち書き | タグ付き |
|---|---:|---:|---:|---:|---:|
| hayate `balanced` | 98.998 | 97.448 | 94.985 | 80.35 | 24.70 |
| MeCab＋JUMAN | 98.805 | 97.052 | 90.557 | 2.30 | 2.09 |
| MeCab＋IPADIC | 93.323 | 82.631 | — | 3.34 | 2.97 |
| Jagger | 98.968 | 97.653 | 94.633 | 76.01 | 59.22 |

- 語は開始・終了位置、5属性は品詞大分類、原形、読み、活用型、活用形。読みのカタカナをひらがなにそろえた。IPADIC は語分割と活用の規約が異なるためタグは比較から除いた。詳細は[採点規約](../bench/race/README.md)を参照。
- MeCab＋JUMAN に対する語 F1 差は +0.396 ポイント、文書単位の対応ありブートストラップ2,000回による95%区間は [+0.113, +0.686]。5属性込みでは +4.428 ポイント [+4.050, +4.823]。訓練文との重複20文と評価内の重複を除いた2,168文でも、語 F1 は 97.452% 対 97.067% だった。
- hayate と Jagger はこのコーパスの訓練部分を使う。MeCab は配布辞書を使用した。辞書・訓練条件込みの比較であり、エンジン単独の差は分離できない。0.2.0 でも使った評価データで、同梱のモデルと出力は変えていない。精度の改善量を旧版との差として解釈しない。
- `-m balanced -w` はタグ推定を省く。通常出力の比較には `-m balanced` の速度を使う。通常出力の1セット分は hayate が 1,470,883 byte、MeCab＋JUMAN が 2,995,163 byte、Jagger が 1,970,194 byte。各 CLI の列や書式も速度に影響する。

[精度の集計と区間](../results/0.3.0/test-accuracy.json) ・ [各試行とハッシュ](../results/0.3.0/test-speed.json) ・ [照合済みの比較](../results/0.3.0/comparison.json)

## 速度の変動と別データでの確認

主比較は197,279 byte の文集合を22回繰り返した4,340,138 byte。分かち書きの `balanced` は 39.34〜104.49 MB/s、Jagger は 52.93〜96.59 MB/s。各周で比べて hayate のほうが速かったのは9回中5回だった。入力を86回反復した[16,965,994 byte の追試](../results/0.3.0/recheck.json)では、分かち書きの中央値は 105.61 対 90.87 MB/s で9回中7回、タグ付きでは 31.72 対 71.07 MB/s で9回中0回だった。反復でページや表がキャッシュに載りやすくなる。僅差の順位は環境によって変わり得る。

空白・英数字を含む[自作9分野270行の速度](../results/0.3.0/mixed9.json)では、分かち書きは 74.87 対 92.64 MB/s、タグ付きは 23.62 対 63.31 MB/s で両方とも Jagger が速かった。このデータに正解ラベルはない。

IPADIC 寄りの自作例では下表のとおり。語 F1（%）で MeCab＋IPADIC の方が高い。例えば「働いた」は学習型が1語、IPADIC は「働い」「た」と区切る。ほかの規約で作った索引に導入する場合は、手元のデータで分割を確認する。

| 自作例 | balanced | MeCab＋JUMAN | MeCab＋IPADIC | Jagger |
|---|---:|---:|---:|---:|
| [定番40文](../results/0.3.0/gold-accuracy.json) | 82.651 | 86.160 | 92.008 | 82.422 |
| [追加80文](../results/0.3.0/gold_holdout-accuracy.json) | 84.746 | 85.064 | 96.631 | 84.304 |

## Python の事前処理と再利用

同じ環境で [0.2.0](../results/0.3.0/before.json) と [0.3.0](../results/0.3.0/after.json) の `Analyzer()` を比較。各試行で新しいインスタンスを作り、`mode="balanced"` で先頭の1行を処理した。全270行の予熱後、1行1呼び出しで10周した。9試行の各列の中央値。定常速度は改行を除く UTF-8 入力 MB/s、返却値の生成を含む。2版の語列のハッシュは一致した。

| Python API | 版 | 生成 ms | 生成後の初回 ms | 生成から初回完了まで ms | 定常 MB/s |
|---|---|---:|---:|---:|---:|
| `analyze` | 0.2.0 | 9.01 | 8.821 | 17.24 | 1.03 |
| `analyze` | 0.3.0 | 30.79 | 0.133 | 30.89 | 2.62 |
| `wakati` | 0.2.0 | 9.01 | 0.844 | 10.21 | 5.75 |
| `wakati` | 0.3.0 | 28.16 | 0.049 | 28.21 | 14.44 |

新規プロセス3回の `/proc/self/status` の VmRSS 中央値は、生成直後で約32.5 MiB から122.9 MiB に、最初の `analyze("東京で働いた。", mode="balanced")` 後で約63.7 MiB から122.9 MiB になった。Python 本体と共有可能な読み取り専用マッピングも含む。[先読みと表の準備](usage.md#事前処理)で起動コストと常駐量は増える。短い入力ごとにインスタンスを作る使い方は遅くなる。継続利用では `analyze` が約2.55倍、`wakati` が約2.51倍だった。

## 再現手順

Debian 13 amd64、GCC 14.2.0、Python 3.12.16。共有環境の CPU 表示は Intel Xeon Platinum 8573C。AVX-512 対応機で、CLI は1プロセス・1スレッド、同じ論理 CPU 2 に固定した。入出力は UTF-8。全量を1回予熱し、走行順を変えて逐次計時した。時間には起動、読込、解析、整形、`/dev/null` への出力、終了を含む。モデルや辞書のコンパイル時間は含まない。

[配布物の照合とビルド](jagger.md#再現手順)のとおり Jagger、KWDLC、MeCab、IPADIC を用意する。MeCab 用には補正前の JUMAN 辞書を別に展開する。Jagger と hayate は Jagger 配布の補正を適用した辞書を使用。次はリポジトリのルートで実行する。

```sh
set -eu
unset HAYATE_MODELS HAYATE_DICT HAYATE_LIB
export LC_ALL=C.UTF-8
R=../research
export JAGGER_ROOT=$R/jagger-2026-12-03
export MECAB_BIN=$R/mecab-bench/mecab-0.996/src/mecab
export MECAB_DIC=$R/mecab-bench/dic
export MECAB_JUMAN=$R/mecab-bench/jumandic
tar xzf "$R/mecab-jumandic-7.0-20130310.tar.gz" -C "$R"
juman=$R/mecab-jumandic-7.0-20130310
mkdir -p "$MECAB_JUMAN"
"$R/mecab-bench/mecab-0.996/src/mecab-dict-index" \
    -d "$juman" -o "$MECAB_JUMAN" -f UTF-8 -t UTF-8
cp "$juman/dicrc" "$MECAB_JUMAN/"

make -j2
engines=mecab-juman,mecab,jagger,balanced
for data in test gold gold_holdout; do
    taskset -c 2 python3 -B bench/race/run.py --task accuracy --dataset "$data" \
        --engines "$engines" --bootstrap 2000 > "build/$data-accuracy.json"
done
taskset -c 2 python3 -B bench/race/run.py --task speed --dataset test \
    --engines "$engines" --mib 4 --rounds 9 > build/test-speed.json
python3 -B bench/race/compare.py build/test-accuracy.json build/test-speed.json --mode balanced
taskset -c 2 python3 -B bench/race/run.py --task speed --dataset test \
    --engines jagger,balanced --mib 16 --rounds 9 > build/recheck.json
taskset -c 2 python3 -B bench/race/run.py --task speed --dataset mixed9 \
    --engines jagger,balanced --mib 4 --rounds 9 > build/mixed9.json

PYTHONPATH=python taskset -c 2 python3 -B bench/preload.py \
    --mode balanced --rounds 9 --repeat 10 > build/after.json
git worktree add --detach build/before 7973ea106012d0d0290bce1ec6c311c43e1f8f19
make -C build/before -j2
PYTHONPATH=build/before/python HAYATE_LIB=build/before/build/libhayate.so \
    taskset -c 2 python3 -B bench/preload.py \
    --mode balanced --rounds 9 --repeat 10 > build/before.json
```

[比較スクリプト](../bench/race/README.md)は出力の復元、語列、各モデル・実行ファイルの同一性を確認する。CPU 2 が使用できない場合は `taskset` と各 `run.py --cpu` の番号をそろえる。外部コーパス、競合バイナリ、生成辞書はパッチに含めていない。

## 回帰検査

```sh
make -j2 test
make models-check
make sanitize ASAN_OPTIONS=detect_leaks=0:halt_on_error=1
```

検証環境で上の3コマンドを実行した。通常版とスカラー版の境界判定を照合し、タグ付け器は64語のブロック境界をまたぐ入力を含め、短語の照合表と事前計算した決定木44本の結果を通常探索と照合した。Python では生成後に学習ファイルへのリンクを削除しても解析できることや、属性キャッシュが衝突したときの結果を検査した。サニタイザーは AddressSanitizer と UndefinedBehaviorSanitizer を使用し、LeakSanitizer は無効にした。

KWDLC の train・dev・test のそれぞれで、学習型3モードの分かち書きと通常出力が 0.2.0 とバイト単位で一致した。分割器の学習プログラムも再ビルドし、再生成した `balanced.bin` が同梱ファイルと一致することを確認した。
