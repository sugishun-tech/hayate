# Hayate 0.5.0・MeCab・Jagger を同じ辞書入力で再学習する

[測定結果](results/REPORT.md) ・ [集計 TSV](results/summary.tsv) ・ [同一条件での差](results/paired.tsv) ・ [全測定値](results/native.jsonl) ・ [環境・ハッシュ](results/environment.json) ・ [従来の配布版比較](../../docs/benchmark.md)

C 版 Hayate と MeCab 0.996、Jagger 2026-12-03 の標準出力付き CLI を比較する。各コーパスの train、dev、test と各規模の辞書は、同時に更新した [Elasticsearch 版の比較](https://github.com/sugishun-tech/elasticsearch-analysis-hayate) と同じファイルを使う。Java は起動しない。この比較に Elasticsearch の品詞除去・数字正規化等のフィルターは含めない。

## 主要な結果

学習量100%、辞書70万見出し、seed 317 の結果を示す。MB/s は解析器の標準出力を含み、検索の時間を含まない。

| コーパス | 解析器 | 分割 F1（%） | 原形 F1（%） | MB/s | nDCG@10 |
|---|---|---:|---:|---:|---:|
| KWDLC | Hayate | 97.30 | 96.52 | 11.45 | 0.4475 |
| KWDLC | MeCab | 90.85 | 79.26 | 3.61 | 0.4614 |
| KWDLC | Jagger | 97.31 | 96.34 | 45.19 | 0.4550 |
| UD Japanese GSD | Hayate | 96.81 | 93.44 | 10.78 | 0.4298 |
| UD Japanese GSD | MeCab | 73.71 | 56.07 | 5.91 | 0.4656 |
| UD Japanese GSD | Jagger | 95.11 | 92.94 | 30.04 | 0.4539 |

この設定では Jagger が両コーパスで最も速い。Hayate と Jagger の分割 F1 の差は KWDLC で −0.004 ポイント、GSD で +1.705 ポイント。検索の平均値は両方で MeCab が最高だった。とくに GSD で Hayate の分割 F1 が MeCab を23.10ポイント上回る一方、検索の差は −0.0358 で、問ごとのブートストラップ95%区間は [−0.0650, −0.0086]。分割精度だけから検索順位の改善は推定できない。ここでは32問、1 seed の比較に限られる。

学習量100%、辞書1万の5 seed では、Hayate と Jagger の分割 F1 の平均差は KWDLC で −0.87 ポイント、GSD で +1.36 ポイント。両コーパスで seed を変えると優劣が逆転した。辞書10万に増やすと KWDLC の平均差は −0.175 ポイントで、各 seed の差は −0.30～+0.03 ポイント。GSD の平均差は +1.579 ポイントで、各 seed の差は +1.01～+1.94 ポイントだった。辞書70万の単一試行から一律の優劣は判断しない。

## 評価範囲

- KWDLC と UD Japanese GSD の学習量を 1・5・10・25・50・100% の6段階に変えた。辞書は1万見出し、各条件で5 seed を共有した。全学習データを使った場合、seed 間では入力順が変わる。
- 学習量を100%に固定し、1万・2万・5万・10万・30万・70万見出しを seed 317 で比較した。10万ではさらに seed 318～321 も試した。nDCG@10 の対象はこの20条件。辞書規模別の値には学習乱数による変動が残る。
- 上記の実測は2コーパス、重複を除く78条件。京都大学テキストコーパスや、辞書規模と学習量と seed をすべて掛け合わせた結果は含まない。540条件を指定するコマンドを下に記載した。
- [従来の評価](../race/README.md) は既存辞書や配布版のモデルを使い、空白や記号の扱い、計測量、コーパスの重複除外も異なる。表の数値を直接比較して改良幅を推定できない。

[同一条件での差](results/paired.tsv) では、同じコーパス・辞書・学習量・seed の組で Hayate から比較相手を引く。F1 の差は百分率のポイント、速度と RSS は Hayate を相手で割った比の中央値。分割 F1 の最小・最大差は観測した seed 間の幅を表す。1 seed では両端が一致し、学習に伴う変動は推定できない。

nDCG@10 は各問の差を seed 間で平均した後、32問を単位として2,000回、復元抽出した。乱数は Python の Random(20261230) を使い、各回の平均差の小さい順に50番目と1,950番目を95%区間の両端とした。これは質問の標本変動だけを捉える。問題数が少なく、多重比較補正もしていないため、結果は探索的に読む。

## 同じ入力での学習

KWDLC は train 12,271文、dev 1,574文、test 2,168文。GSD はそれぞれ 7,050文、507文、543文。train を残し、dev と test から先行分割と同じ本文および分割内重複を除外した。各 seed（317〜321）について train を並べ替え、先頭から所定割合を四捨五入した文数を採用する。学習用には原文の語間スペースを入れず、評価時は原文を渡す。

学習量100%かつ辞書1万と10万の5 seed では、両コーパスで MeCab のコンパイル済みモデルの SHA-256 が同一条件内で一致した。学習順を変えて再学習したが、異なる5モデルを得たわけではない。Hayate と Jagger の同じ条件では5つすべてのハッシュが異なった。

共通辞書は JUMAN 7.0 と同梱 IPADIC の表層を統合し、事前学習された単語コスト・接続 ID をゼロにしたもの。1表層1項目、最大8文字。供給元の優先順位、表層長とハッシュで選ぶため、小さい辞書では短語の比率も変わる。外部辞書と評価コーパスの出典の重なりは排除していない。学習時に配る語彙と、推論時に各手法が利用できる語彙は異なる。例えば Jagger は train の語からパターンを学習できる。MeCab は訓練時に辞書で表現できない正解に仮想ノードを使うが、その語が自動でシステム辞書に増えるわけではない。

[語彙の照合結果](results/REPORT.md)では、70万辞書でも train の表層と品詞4項目がすべて一致する割合は KWDLC 69.23%、GSD 32.49%。表層のみの一致率はそれぞれ98.31%、93.84%。この差は、正解の属性を辞書項目から選ぶ学習器にとって制約になり得る。未知語候補や手法固有の学習があるため、照合率を解析 F1 の上限とはみなせない。

各コーパスの train 100%、辞書1万、seed 317 で各手法2候補だけを学習し、dev の語区間 F1 が高い方を全条件に固定した。同点なら先頭候補を採用。候補数を揃え、計算時間は制限していない。低学習量でも設定決定には100%条件の情報を使っている。test と検索の適合判定は選択に使わない。

| 手法 | 2候補と固定条件 |
|---|---|
| Hayate | 境界学習 cost 0.018 / 0.18、1 epoch、seed ごとの学習順乱数、元のタグ決定木（深さ16、gain 0.9）。合成数字の辞書追加を無効化。10万見出し以上は共通スクリプトの高速なタグ表書き出しを使う。 |
| MeCab | 公式 mecab-cost-train で CRF 学習。cost 0.1 / 1.0、停止許容値 0.02、1スレッド。JUMAN の文字種、未知語候補、素性テンプレート、書換規則を使用。元の辞書コスト・行列を除去し、mecab-dict-gen と mecab-dict-index で構築。 |
| Jagger | 公式 train_jagger で学習。辞書と訓練列の品詞・細分類・活用型・活用形を使う full / 活用型と活用形を * にする coarse。 |

停止条件、語彙表現、規則による未知語処理、GSD の品詞と原形を各実装に写す際の差は残る。配布版の性能や各手法を十分調整した場合の到達点とは異なる。

## 指標

- **分割 F1** は文内の UTF-16 区間が一致した語のマイクロ F1。空白・句読点・記号だけの区間を除く。表層とオフセットは原文に戻して照合し、未知語属性は採点に使わない。
- **辞書外 F1** は正解と予測の双方で表層が共通辞書にない語に限定した分割 F1。**原形 F1** は区間と原形の一致を要求する。原形が * の出力には表層を使う。予測数・正解数・一致数は native.jsonl の pred、gold、tp。
- **MB/s** は test の全文を改行込みで 1 MiB 以上になる最小回数だけ反復し、入力バイト数を実時間と100万で割る。フル出力の正解照合を済ませてから、各解析器を別プロセスで3回起動する。ファイル読み込み、起動、辞書読み込み、属性を含む出力整形、/dev/null への書き込みを含む。出力形式と出力量は各実装で異なる。標準入力は同じ内容の一時ファイル。各 seed の値は3回の中央値。summary.tsv の MB_s_min と MB_s_max は seed をまたぐ全試行の最小・最大値。
- **RSS** は Linux の wait4 で各 CLI プロセスの最大常駐量を測定。学習時のメモリ、未参照の mmap 領域や Python 親プロセスを含まない。CLI 起動後に参照したページ数に依存する。
- **nDCG@10** は JQaRA の固定順の先頭32問、各100候補、重複を除く3,198文書。各 CLI の分かち書きで空白・記号のみの語を除外し、Python の BM25（k1=1.2、b=0.75、全3,198文書の統計）で候補を並べ替える。同点は資料 ID の昇順。適合度は二値。小規模な参考値で、Lucene の文書長の量子化や標準アナライザーは使わない。Java 版の検索スコアとは直接比較できない。

GSD の 1%・seed 321・1万語では、Jagger が534文で最終トークンに属性を出さず、表層の直後に EOS を出力した。全543文について原文および別に実行した -w の分割と一致を確認し、表層区間だけ採用した。欠落した原形は正解扱いしない。いずれの文も除外していない。

## 再現

C 版の基点は af1e50c1064272171cc37998bf6f328e123002e5。Linux x86_64、Python 3.12、GNU make、C17/C++ コンパイラ、taskset、tar を使う。C 版のリポジトリの隣に、対応するパッチを適用した elasticsearch-analysis-hayate を置く。2つのパッチはデータ準備と Hayate の学習コードを共有する。空き容量に余裕のある作業先を使う。入力生成は一度だけ行い、他の実験が書き込んでいる作業先は使わない。

```sh
ES=../elasticsearch-analysis-hayate
GRID="$PWD/build/shared-inputs"
python3 -m venv build/venv
. build/venv/bin/activate
python -m pip install -r "$ES/benchmarks/analysis/requirements.txt"
python -B "$ES/benchmarks/analysis/matched/factorial/run_grid.py" prepare \
  --work "$GRID" --hayate "$PWD" --cache "$PWD/build/native-cache" --retrieval
python -B bench/factorial/run.py --java-repo "$ES" --grid "$GRID"
```

計測先は build/native-grid。既定は1 CPU で逐次処理。速度測定時は1万語の KWDLC と GSD を CPU 7、8 に固定して並走させ、2万語以上は CPU 7 で順次処理した。1万語の検索実験は後から両コーパスとも CPU 7 で再学習し、モデルのハッシュと全 F1 の集計が一致することを確認してから加えた。異なる辞書規模の速度差には、CPU や並走負荷の違いも含まれる。他の CPU でも実験が並走した。例えば GSD の辞書10万、seed 319 の Hayate は3回の速度が12.3、6.6、6.4 MB/s とばらついた。遅い試行も集計に含めた。--cpus 7,8 などで指定できる。最初に定めた実行ファイルと入力で続行する場合は同じコマンドで再開可能。条件やコードを変更する際は --work に新しいディレクトリを指定する。

全コーパスを準備した場合の全540条件の指定例を示す。京都大学テキストコーパスは利用者が用意した復元済みの本文と注釈を使う。事前の prepare にも --kyoto を渡し、3コーパスのデータを生成しておく。

```sh
python -B bench/factorial/run.py --java-repo "$ES" --grid "$GRID" \
  --work build/native-all --corpora kwdlc,gsd,kyoto --full
```

`--sizes 10000,20000 --rates 1,10 --seeds 317` などで対象を絞れる。いずれかを指定すると、未指定の軸は全水準から選ぶ。`--full` を付けると全指定条件で検索も計測する。掲載した集計表は次のコマンドでコーパスなしで検証・再生成できる。

```sh
python3 -B bench/factorial/test_native.py
python3 -B bench/factorial/report.py
```

両パッチを適用した状態で以下を実行すると、C 版と Java 版が同じ学習文、辞書、2つの Hayate モデルを使ったことを SHA-256 で照合する。分割と辞書外の一致数・予測数・正解数がすべて同じ条件数も表示する。今回の78条件ではハッシュも分割・辞書外の集計もすべて一致した。

```sh
python3 -B bench/factorial/check_java.py "$ES/benchmarks/analysis/matched/factorial/results/pairs.jsonl"
```

KWDLC は[配布元の利用案内](https://github.com/ku-nlp/KWDLC)、UD Japanese GSD は [UD Japanese GSD contributors](https://github.com/UniversalDependencies/UD_Japanese-GSD)、[JQaRA](https://huggingface.co/datasets/hotchpotch/JQaRA) は Yuichi Tateno、JAQKET と日本語版 Wikipedia の各執筆者による。[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) 等の配布条件を確認する。原文、辞書、モデル、外部ツールはパッチに含めない。
