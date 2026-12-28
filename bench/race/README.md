# MeCab・Jagger・hayate の CLI 比較

[0.4.0 の practical](../../docs/practical.md) ・ [0.3.0 の測定結果](../../docs/benchmark.md) ・ [0.2.0 の比較](../../docs/race.md)

[run.py](run.py) は Python 標準ライブラリのみを使う。Linux の `taskset` が必要。インターネットには接続しない。コマンド例の作業ディレクトリはリポジトリのルート。

## 同じモードで速度と精度を測る

KWDLC の分かち方は JUMAN 系なので、まず **MeCab + JUMAN 辞書**を基準にする。MeCab + IPADIC も同じ入力で測定し、IPADIC 寄りの自作例でも確かめる。たとえば「働いた」は JUMAN 系なら1語、IPADIC なら「働い」「た」の2語になる。規約の違いだけでも語 F1 は下がる。

MeCab の実行ファイルと UTF-8 の辞書を用意する。下のパスは各自の環境に合わせる。KWDLC と Jagger の準備方法は[次節](#jagger-との比較)を参照。

```sh
make build/hayate
export MECAB_BIN=mecab
export MECAB_DIC=/path/to/ipadic-utf8
export MECAB_JUMAN=/path/to/jumandic-utf8
export JAGGER_ROOT=../research/jagger-2026-12-03
unset HAYATE_MODELS
engines=mecab-juman,mecab,jagger,balanced
for task in accuracy speed; do
    python3 -B bench/race/run.py --dataset test --engines "$engines" --task "$task" > "build/test-$task.json"
done
python3 -B bench/race/compare.py build/test-accuracy.json build/test-speed.json --mode balanced

# 以下は Jagger と KWDLC がなくても測定できる
python3 -B bench/race/run.py --engines refine,practical --dataset practical > build/practical.json
for data in gold gold_holdout; do
    python3 -B bench/race/run.py --engines mecab,balanced --dataset "$data" > "build/$data.json"
done
python3 -B bench/race/run.py --task speed --dataset mixed9 --engines mecab,balanced > build/mixed9.json
```

- `mecab` は IPADIC、`mecab-juman` は JUMAN 辞書。使う辞書だけ指定できる。実行ファイルは `--mecab` または `MECAB_BIN`（既定 `mecab`）、辞書ディレクトリは `--mecab-dic` または `MECAB_DIC`、`--mecab-juman` または `MECAB_JUMAN` で選ぶ。`-r /dev/null -d 辞書ディレクトリ` を両方の出力に指定する。実行ファイルと各辞書の `dicrc`、`sys.dic`、`unk.dic`、`char.bin`、`matrix.bin` を記録する。
- `--dataset practical` は[混在文56文](../../tests/practical.tsv)で分割だけを評価する。`--engines practical` は通常出力・分かち書きともに `refine.bin` と `tags.bin` を照合する。
- `gold` は[定番40文](../../tests/gold.tsv)、`gold_holdout` は[追加80文](../../tests/gold_holdout.tsv)。注釈を除いた本文だけを CLI に渡す。[既存の採点器](../../tests/accuracy.py)と同じく、空白語を無視し、空白に接する位置を境界評価から外す。語は元の UTF-8 バイト区間で照合する。集計は境界・語の F1 と分割の完全一致文。復元抽出の単位は1文。どちらも過去の評価に使用済みで、小規模な自作例から一般的な性能は推定できない。

### 同じ条件で測ったことを確認する

[compare.py](compare.py) は精度と速度の JSON を照合する。両方で同じ解析器一式と `--format both` を使う。速度の JSON には [cpu_time.py](cpu_time.py) の出力も使える。入力・実行ファイル・辞書・モデル・計測コード・各方式の両出力のハッシュ、CPU、引数が食い違うと集計を中止する。

- `engines` には各解析器の F1（0〜1）と実時間の速度中央値（MB/s）を示す。
- `mode_vs` には `--mode` の方式から各比較対象を引いた F1 差（ポイント）と、同じ周での速度比の中央値を示す。比が1を超えれば指定した方式の方が速い。
- 分かち書きには `wakati` の速度と `word` の F1、タグ付き解析には `full` の速度と `joint` の F1 を使う。異なるタグ体系では語の分割だけを比べる。差の区間は精度 JSON の `paired` で確認できる。

## Jagger との比較

[従来版の測定手順](../../docs/jagger.md) に従って Jagger 2026-12-03 とパッチ済み jumandic 7.0、KWDLC を展開し、Jagger をビルドして `make model-benchmark` を実行する。MeCab のビルドは不要。KWDLC の原文・正解と Jagger 本体・生成モデルはこのディレクトリに含めていない。通常の解析にはどれも不要。

```sh
# 採点と引数のテスト。解析器、辞書、外部コーパス不要
python3 -B bench/race/check.py

# 開発データ上で Jagger / swift / balanced / refine の精度と差を集計
unset HAYATE_MODELS
export JAGGER_ROOT=../research/jagger-2026-12-03
python3 bench/race/run.py --engines jagger,swift,balanced,refine > build/dev-accuracy.json

# 推論・学習・調整を終えてモデルを固定した後に評価用データを使う
python3 bench/race/run.py --engines jagger,swift,balanced,refine --dataset test > build/test-accuracy.json
for d in test mixed9; do
    python3 bench/race/run.py --task speed --engines jagger,swift,balanced,refine --dataset "$d" > "build/$d-speed.json"
done

# 分割だけを特定のジャンルで比較する例
python3 bench/race/run.py --task speed --format wakati --engines jagger,swift --dataset jobs --mib 16 --rounds 9
```

- `--engines` はカンマ区切りで、差と速度比の基準は先頭の方式。既定は `jagger,old,swift,refine`。単独実行も可能。旧版がなければ `old` と `old-fast` を外す。
- `jagger` は `--root` または環境変数 `JAGGER_ROOT` 配下の `src/jagger` と `model/kwdlc` を使う。KWDLC の文書別集計には同じルートに `KWDLC/knp` と `KWDLC/id/split_for_pas` も必要。データやモデルの取得は実行者が各配布元の利用条件に従うこと。
- `old` と `old-fast` は v0.1.0 の `exact` と `fast`。旧版の実行ファイルと辞書は `--old ../initial/hayate --old-dict build/hayate.hyd` が既定。新たにビルドした旧版を使う場合は各パスを指定する。
- `full`、`exact`、`fast` は現行版の IPADIC モード。辞書は `--dictionary` または `HAYATE_DICT`（既定 `build/hayate.hyd`）で指定する。
- 学習型の名前は `--new build/hayate` の `-m` 引数にそのまま渡す。モデルの場所は `HAYATE_MODELS`（既定 `models`）から取得し、`-M` で指定する。記録対象はそのディレクトリの `<モード>.bin` と、通常出力時の `tags.bin`。必要なら `--model-file` を繰り返し指定して記録対象を差し替える。
- 使用可能な論理 CPU に合わせて `--cpu 2` を変更可能。計時前後で実行ファイル・辞書・モデルの SHA-256 を照合し、実行中に変更があれば停止する。入力・出力・スクリプトの SHA-256、実際の引数も JSON に記録する。
- 精度の集計には `dev`、`test`、`gold`、`gold_holdout`、速度測定にはこのほか `mixed9`（[自作9分野](../data/README.md) の全ファイルをファイル名順に連結した270行）、および `jobs`, `mixed`, `news`, `novel`, `oov`, `query`, `sns`, `spoken`, `tech` を個別指定できる。自作9分野には正解ラベルがない。

## 入出力の検査

採点前・計時前に各方式で元データを1回処理し、終了コード、UTF-8、LF、出力文数、通常出力のフィールドと EOS、表層の連結を検査する。KWDLC は空白のない原文の完全復元が条件。空白を含む自作文は、空白を除いて原文と一致することを要求し、空白だけが異なる行数と空白語数を別途記録する。分かち書きは空白で語を区切るため、入力中の空白語は復元できない。

`--format both` では、同一解析器の分かち書きと通常出力で空白を除く語列が文ごとに一致することも確認する。精度測定でこの検査は必須。速度測定で `--format wakati` または `--format full` を選ぶと指定した形式だけを検査・測定する。

- `wakati` は MeCab の `-Owakati`、Jagger・hayate の `-w` による分かち書き。新しい hayate のこの経路ではタグを推定しない。タグ付き解析の速度は `full` を見ること。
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

## 開発データ上での旧版との比較

2026-12-28、Debian 13 の共有ゲスト、CPU 表示は Intel Xeon Platinum 8573C。次のコマンドで比較用の基準値を収集した。バックグラウンドの処理、物理コアの負荷、周波数は制御していない。異なる時点の速度をこの表で直接割らず、同時期に一連の条件として再測定すること。

```sh
taskset -c 2 python3 bench/race/run.py --engines jagger,old,old-fast --bootstrap 2000 > bench/race/baseline-dev.json
taskset -c 2 python3 bench/race/run.py --task speed --dataset dev --engines jagger,old,old-fast > bench/race/baseline-speed-dev.json
```

[精度の全記録](baseline-dev.json) は512文書、1,585文、43,339文字、21,040境界、22,625語。訓練と一致した7文を除外し、評価中の重複を落とすと1,574文。下表の単位は %。

| 方式 | 境界 P | 境界 R | 境界 F1 | 語 F1 | 重複除外後の語 F1 | 分割完全一致文 |
|---|---:|---:|---:|---:|---:|---:|
| Jagger | 98.409 | 99.078 | 98.742 | 97.063 | 97.058 | 1,250 |
| 旧 exact | 88.374 | 96.573 | 92.292 | 80.802 | 80.823 | 327 |
| 旧 fast | 88.902 | 89.895 | 89.396 | 77.102 | 77.116 | 259 |

Jagger の付属ツールでも同じ通常出力を採点した。下のコマンドで得た LEVEL 0 の (TP, FP, FN) は (22,030, 738, 595)、LEVEL 1 は (21,560, 1,208, 1,065)。このスクリプトの `word` と `pos` それぞれの集計に一致した。

```sh
m="$JAGGER_ROOT/model/kwdlc"
taskset -c 2 "$JAGGER_ROOT/src/jagger" -m "$m" < "$m/dev" > build/jagger-dev
python3 "$JAGGER_ROOT/tools/eval.py" -l 1 build/jagger-dev "$m/dev.JAG"
```

Jagger は22,625正解語のうち22,030語で区間が一致し、20,947語で全共通項目が一致した。訓練に語として現れない表層2,195語では、区間一致が1,915語（再現率87.24%）、全共通項目一致が1,503語（同68.47%）だった。この差を調べるには分割の改善に加え、未知の表層に対するタグ推定を独立に評価する必要がある。

[速度の全記録](baseline-speed-dev.json) は131,599 byte を32回繰り返した4,211,168 byte を1試行とした。速度は MB/s の中央値、括弧内は MAD。

| 方式 | 分かち書き | 出力 byte | 通常出力 | 出力 byte |
|---|---:|---:|---:|---:|
| Jagger | 70.80 (10.37) | 152,782 | 42.79 (2.75) | 1,273,177 |
| 旧 exact | 4.75 (0.33) | 154,591 | 2.98 (0.59) | 934,539 |
| 旧 fast | 24.78 (1.94) | 152,874 | 13.89 (2.01) | 890,526 |
