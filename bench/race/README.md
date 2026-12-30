# MeCab・Jagger・hayate の CLI 比較

[測定結果](../../docs/benchmark.md) ・ [計測](run.py) ・ [照合](compare.py)

Linux の `taskset` と Python 3 の標準ライブラリを使う。コマンドはリポジトリのルートで実行する。各スクリプトは手元のデータだけを読む。

## 同じ解析器で精度と速度を測る

KWDLC の分かち方に合わせて MeCab＋JUMAN 辞書を主比較とし、MeCab＋IPADIC と Jagger も同じ入力で測る。「働いた」は JUMAN 系では1語、IPADIC では「働い」「た」の2語になる。辞書や訓練データ、分割規約の差も結果に含まれる。

[外部データの準備](../../docs/jagger.md#再現手順)を参照し、Jagger の `make model-benchmark` と MeCab のビルド、IPADIC の UTF-8 変換まで済ませる。MeCab 用の JUMAN 辞書は Jagger 向けの補正を加える前の配布物を別に展開して作る。

```sh
set -eu
unset HAYATE_MODELS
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

make build/hayate
python3 -B bench/race/run.py --dataset test --task accuracy > build/test-accuracy.json
python3 -B bench/race/run.py --dataset test --task speed --rounds 7 > build/test-speed.json
python3 -B bench/race/compare.py build/test-accuracy.json build/test-speed.json --require minimum

for data in practical gold gold_holdout; do
    python3 -B bench/race/run.py --dataset "$data" > "build/$data-accuracy.json"
done
python3 -B bench/race/run.py --task speed --dataset practical --rounds 7 > build/practical-speed.json
python3 -B bench/race/compare.py build/practical-accuracy.json build/practical-speed.json --require minimum
python3 -B bench/race/run.py --task speed --dataset mixed9 --rounds 7 > build/mixed9-speed.json
```

- `--engines` の既定値は `mecab-juman,mecab,jagger,hayate`。計測時の差と速度比の基準は先頭の解析器。CPU 2 を使えないときは各コマンドで `--cpu` に同じ番号を指定する。
- `mecab-juman` と `mecab` はそれぞれ JUMAN 辞書と IPADIC。実行ファイルは `--mecab` または `MECAB_BIN`（既定 `mecab`）、辞書は `--mecab-juman` または `MECAB_JUMAN`、`--mecab-dic` または `MECAB_DIC` で選ぶ。両出力で `-r /dev/null -d 辞書ディレクトリ` を指定する。
- `jagger` は `--root` または `JAGGER_ROOT` 配下の `src/jagger` と `model/kwdlc` を使う。KWDLC の文書別集計には同じルートに `KWDLC/knp` と `KWDLC/id/split_for_pas` も必要。
- `hayate` は `build/hayate` と `build/hayate -w`。どちらも `HAYATE_MODELS`（既定 `models`）の `refine.bin` と `tags.bin` を使う。実行前後で各解析器の実行ファイル、辞書、モデルの SHA-256 を照合する。
- `dev` は KWDLC の開発用、`test` は評価用。`mixed9` は[自作9分野](../data/README.md)のファイルを名前順に連結した270行で、正解ラベルがなく速度計測に限る。各分野も個別に指定できる。

## 同梱データだけで確認する

```sh
python3 -B bench/race/check.py
make build/hayate
python3 -B bench/race/run.py --engines hayate --dataset practical
python3 -B bench/race/run.py --engines hayate --dataset mixed9 --task speed
```

`practical` は[混在文56文](../../tests/practical.tsv)のデータ名。`gold` は[定番40文](../../tests/gold.tsv)、`gold_holdout` は[追加80文](../../tests/gold_holdout.tsv)。いずれも注釈を除いた本文だけを CLI に渡す。[採点器](../../tests/accuracy.py)は空白語を無視し、空白に接する位置を境界評価から外す。語は元の UTF-8 バイト区間で照合する。集計は境界・語の F1 と分割の完全一致文数。復元抽出の単位は1文。いずれも過去の評価で使った小規模な作例で、一般の日本語に対する性能は推定できない。

## 達成条件

`compare.py` は精度と速度の JSON を照合する。各測定に同じ解析器一式を同じ順序で指定し、`--format both`（既定）を使う。速度の JSON には [cpu_time.py](cpu_time.py) の出力も使える。入力、実行ファイル、辞書、モデル、計測コード、各方式の両出力のハッシュ、CPU、引数が食い違うと集計を中止する。

- `engines` は各解析器の F1（0〜1）と実時間での速度中央値（MB/s）。`hayate_vs` は hayate から各比較対象を引いた F1 差（ポイント）と、同じ周での速度比の中央値。比が1を超えれば hayate が速い。
- `goals.minimum` は、測定した MeCab の各辞書について、語 F1、採点可能な場合は語＋5属性 F1、分かち書きと通常出力それぞれの速度で hayate がすべて上回れば `true`。速度は MB/s の中央値と同じ周の速度比の中央値の両方で判定する。
- `goals.stretch` は最低条件に加え、両出力の速度が Jagger も上回れば `true`。いずれの目標も比較対象が不足すると `null`。同点は未達とする。`--require minimum` または `--require stretch` を指定すると、該当条件が `true` 以外なら結果を表示して終了コード1を返す。
- 判定の対象はその入力と実行条件に限る。精度差の不確実性は精度 JSON の `paired` で確認する。

## 入出力の検査

採点前・計時前に各方式で元データを1回処理し、終了コード、UTF-8、LF、出力文数、通常出力のフィールドと EOS、表層の連結を検査する。KWDLC は空白のない原文の完全復元が条件。空白を含む自作文は、空白を除いて原文と一致することを要求し、空白だけが異なる行数と空白語数を別途記録する。分かち書きは空白で語を区切るため、入力中の空白語は復元できない。

`--format both` では、同一解析器の分かち書きと通常出力で空白を除く語列が文ごとに一致することも確認する。精度測定でこの検査は必須。速度測定で `--format wakati` または `--format full` を選ぶと指定した形式だけを検査・測定する。

- `wakati` は MeCab の `-Owakati`、Jagger・hayate の `-w` による分かち書き。hayate は分かち書きでも境界判定にタグ辞書を使い、タグの出力を省く。タグ付き解析の速度は `full` を見ること。
- `full` では hayate は表層・原形・品詞・読み・活用型・活用形・未知語フラグをタブ区切りで出す。Jagger は表層の後に品詞・細分類・活用型・活用形・原形・読み・追加情報を含む素性列を出す。MeCab の通常出力は表層と辞書固有の素性列。付加情報と整形量が異なるため、通常出力の速度比にはその違いも含まれる。

## KWDLC の採点規約

KWDLC の Jagger 用変換結果（`*.JAG`）を正解にする。文ごとに Unicode コードポイント単位で位置を求め、全体の正解数・予測数・一致数を合計してマイクロ P、R、F1 を計算する。JSON の値は 0 から 1 の比率。精度差をポイント表示するには 100 倍する。

| JSON のキー | 正解とする条件 |
|---|---|
| `boundary` | 文頭・文末を除いた語境界が一致 |
| `word` | 語の開始位置と終了位置の両方が一致 |
| `pos` | 語と品詞大分類が一致 |
| `lemma` | 語と原形が一致。正解・予測ともに原形の `*` は表層として扱う |
| `reading` | 語と読みが一致。カタカナ U+30A1〜U+30F6 は対応するひらがなに変換 |
| `reading_raw` | 語と変換前の読みが一致 |
| `inflection` | 語・活用型・活用形がすべて一致。非活用の `*,*` を含む |
| `active_inflection` | 正解・予測の各集合から `*,*` を除去して同じ判定 |
| `joint` | 語・品詞大分類・原形・読み（かな変換後）・活用型・活用形がすべて一致 |
| `word_sentence`, `joint_sentence` | 各判定で過不足なく全文一致した文の割合 |

`joint` には品詞細分類、意味情報、未知語フラグを含めない。読みの欠損を表層で補完しない。これは共通の項目に限定した採点規約であり、Jagger 標準の全素性評価とは異なる。MeCab の JUMAN 辞書には品詞・細分類・活用型・活用形・原形・読み・追加情報の7列を想定する。IPADIC の品詞や活用名を JUMAN 系の正解に照合すると体系差が誤りとして扱われる。IPADIC 系の方式ではタグ関連の集計を省き、対応ありの差も両方式が採点可能な項目に限る。

全件の集計 `all` に加え、訓練文と表層が完全一致する文を除き、さらに評価側に同文があれば先頭の1件を残した `unseen_unique` も集計する。`by_train_surface` は全件の正解語を、訓練中に同じ表層の語があるかで分けた再現率。辞書に含まれるかは問わない。

`paired` は全件について先頭の方式を引いた F1 差。元の KNP ファイルを文書 ID 順に読み、全文が変換後データの順序と一致することを確認する。元と同じ文書数を復元抽出し、全方式で同じ抽出文書から毎回マイクロ F1 を再計算する。乱数 seed は 20261228、既定の `--bootstrap 2000` で2,000回、95% パーセンタイル区間を記録する。対象は境界・語・品詞付き語・全共通項目。区間はこの標本を再標本化した場合の変動を示し、他分野での誤差や学習の不確実性は含まない。0 を指定すると省略する。

## 計時規約

各条件で入力全体を整数回繰り返して少なくとも `--mib 4` MiB の一時ファイルを作る。同一のファイルを巻き戻して読み、標準出力は全条件で `/dev/null`。1条件につき全量1回の予熱後、各周で開始する方式をずらし、出力形式の順も交互に替える。`--rounds 5` が既定。各試行は `taskset` を介して同じ論理 CPU に固定した新規プロセスで実行する。

`perf_counter_ns` による実時間にプロセスの生成、初期化、辞書の読み込み、入力、解析、出力整形・書き込み、終了を含む。反復入力の生成、検査、ハッシュ計算は含めない。終了後に入力位置が末尾に達したことも確認する。各回の秒数と実行順を保存する。入力の改行込みバイト数を秒数と 1,000,000 で割った MB/s の中央値、中央絶対偏差（MAD）、最小・最大を示す。`paired_speed_ratios` は同じ周での基準方式の秒数を各方式の秒数で割った比の分布。中央値どうしの比とは異なることがある。`output_bytes` は反復前の1セット分。キャッシュは消去せず、繰り返し入力を使うため、初回の応答時間や異なる大量の文を順に処理する速度には換算できない。
