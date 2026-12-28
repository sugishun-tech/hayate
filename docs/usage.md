# hayate 利用ガイド

Linux 向けの日本語形態素解析器。辞書コンパイラは Python、解析エンジンは C17。辞書を含むソース一式からオフラインでビルドできる。既存エンジンの呼び出しは比較実験に限る。

[practical の使い方と評価](practical.md) ・ [0.3.0 の速度・精度と初期化コスト](benchmark.md) ・ [学習型の設計](learned.md) ・ [再計測の手順](../bench/race/README.md)

## すぐに試す

Debian 13 amd64 で検証。GCC または Clang、GNU make、Python 3.9 以降と標準ライブラリを使う。標準辞書をコンパイルする際は一時的に大きなメモリを使う。通常ビルドに pip、MeCab、ネット接続は不要。以下はすべて展開した hayate ディレクトリから実行する。

```sh
# 学習済みモデルの CLI を先に試せる
make build/hayate
printf '%s\n' 'Ｃ＋＋の求人、時給1,500円。' | build/hayate -m practical -w
printf '%s\n' '東京で働いた。' | build/hayate -m refine
printf '%s\n' '東京で働いた。' | build/hayate -m balanced -w
printf '%s\n' '東京で働いた。' | build/hayate -m swift -w

# 標準辞書と Python 用の共有ライブラリもビルド
make -j2
printf '%s\n' 'すもももももももものうち' | build/hayate -w
printf '%s\n' '猫が走った。' | build/hayate -m full
printf '%s\n' 'Ｐｙｔｈｏｎ３ C++ 求人' | build/hayate -m search
make test
```

```text
すもも も もも も もも の うち
```

「も」が7個の「すももももももものうち」も別の入力として検査する。定番の8個版、庭には二羽、貴社の記者、東京特許許可局、ここではきもの等は [定番40文](../tests/gold.tsv) に収録。別途 [追加80文](../tests/gold_holdout.tsv) を用意した。分かち方が一意に決まらない例もある。

## モード

| -m | 経路・用途 | CLI |
|---|---|---|
| [practical](practical.md) | 精度優先。refine の境界をタグ辞書で再判定し、英数字や日時、連絡先などを保護 | 全項目、-w で分かち書き。-u で追加語を指定 |
| refine | 辞書の最長一致情報と前後の文字から境界を判定。精度優先 | 全項目、-w で分かち書き |
| balanced | 1〜4文字の辞書情報と境界スコアを同じ表に圧縮 | 全項目、-w で分かち書き |
| swift | 辞書照合なしの境界判定。分かち書き速度優先 | 全項目、-w で分かち書き |
| segment | 厳密解。Python では UTF-8 の開始・終了位置だけ返す | 空白区切り |
| exact | 同梱モデルでの最小費用経路。C は ID と区間を返し、必要な属性だけ参照できる | 全項目、-w で分かち書き |
| full | exact と同一の経路を属性付きで使用 | 全項目。既定 |
| fast | 最長一致と直前の接続コストによる近似 | 全項目、-w で分かち書き |
| search | 近似分割後、英数字・記号を一部連結し、全角 ASCII と大文字を正規化 | 検索キー |
| point | 実験用の手書き境界分類器。タグなし | 空白区切り |

学習型の各モードは JUMAN 系の分割・活用を使用し、タグ付け器を共有する。`swift`、`balanced`、`refine` の CLI は `-w` でタグモデルを読み込まない。`practical` は分割にも辞書を使うので `-w` でも `refine.bin` と `tags.bin` の両方が必要。モデルの場所は `-M models` または環境変数 `HAYATE_MODELS`。従来の `-d` や IPADIC のユーザー辞書は学習型には効かない。学習型の未知語フラグは、辞書照合で見出しが見つからなかった語を表す。`practical` は表記を変えた再照合や追加語も含めて判定する。

全項目は「表層、原形、品詞大分類、読み、活用型、活用形、未知語フラグ」の TSV。文末は EOS。欠落情報は *、原形欠落時には CLI と Python が表層を使う。入力は UTF-8 で1行1文書。空白は経路の区切りとなり出力に含まれない。不正な UTF-8 はエラー。標準入力がバイナリで NUL を含む場合も長さで処理する。入力途中の逐次確定は行わず、改行か EOF まで1行分を保留する。

検索例では `python3 c++ 求人` を返す。正規化は全角 ASCII の半角化と英小文字化。カナ統一、Unicode 全体の NFKC、検索順位付け、複合語の全部分列展開は行わない。索引と検索クエリには同じ辞書・モードを使う。職種名や会社名の固定はユーザー辞書を推奨。

## Python

`Analyzer(mode="practical")` は `analyze`、`wakati`、`batch`、`stream` の共通設定になる。呼び出し時の `mode` が優先される。無指定の `Analyzer()` は従来どおり `full` の語列を返す。`practical` の辞書型の各行には検索用の `key` も入る。区間だけなら `mode="practical-segment"` を使う。

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer

with Analyzer() as a:
    print(a.analyze("東京で働いた。", mode="balanced"))
    print(a.wakati("週休二日制の求人", mode="balanced"))
    print(a.batch(["新宿駅","在宅勤務"], mode="balanced", threads=2))
    print(a.wakati("東京で働いた"))
    print(a.analyze("猫が走った。")[2])
    print([t["key"] for t in a.analyze("Ｐｙｔｈｏｎ３ C++ 求人", mode="search")])
    print(a.batch(["新宿駅", "完全在宅勤務"], mode="segment", threads=2))
    raw = "東京駅\n猫が走る".encode()
    print(list(a.stream([raw[:2], raw[2:]])))
PY
```

`start` と `end` は原文 UTF-8 のバイト区間 [start, end)。Python の文字添字とは異なる。str または UTF-8 の bytes を受け付ける。解析器は再利用できる。同一インスタンスの呼び出しはロックで直列化する。batch の経路計算は C 側で並列化し、結果は入力順に返す。大量の文書は一定件数に分けるとピークメモリを抑えられる。

`Analyzer(models="models")` で学習済みファイルの場所を指定できる。通常の構成では生成時に IPADIC と学習型3方式、共通のタグモデルを読み込む。解析器はループの外で1回作り、複数回使い回す。タグ付きと分割専用の両方で同じ学習モデルを使う。初期化の詳細は[事前処理](#事前処理)を参照。

区間だけ必要なら `analyze(s, mode="refine-segment")` のように指定する。`wakati` は自動的に対応する分割専用モードを選ぶ。学習型に最小経路コストの概念はなく `cost` は 0。

## 事前処理

`Analyzer()` では辞書と各モデルの検証を行い、読み取り専用の mmap 領域をページごとに一度読む。OS が後でページを回収する可能性はある。CPU に合う UTF-8 処理と境界分類の関数を選び、字種・辞書照合・文脈判定用の表を準備する。学習型では三つの分割器を1個のハンドルにまとめ、タグ辞書の検証や表の構築を1回で済ませる。辞書用と学習型用にそれぞれ1個のワーカーを確保する。

- C 側は短文用に512バイト分の作業領域を先に確保する。長文や候補数の多い格子は必要な分だけ拡張する。Python 側の分かち書きには初期サイズ4 KiBの再利用バッファを使う。
- モデルごとに8,192枠を確保し、辞書の先頭256件と学習型の ID 1〜1,023 の属性を上限に先に文字列化する。未登録の属性は一度に最大256語分を C から取得し、ID を照合して再利用する。文全体の入力や解析結果はキャッシュしない。
- 設置済みのモデルに形式エラーがあれば生成時に例外を返す。学習モデルを置かない辞書専用の構成も使える。初期化時にファイルがなかった方式だけは、利用要求時に読み込みを試みる。更新後のモデルに切り替える場合はファイルを別名で作って置換し、解析器を作り直す。利用中のファイルを直接切り詰めない。
- UTF-8 の検証、辞書の候補探索、境界と文脈の推定、返却する Python オブジェクトの生成は入力ごとに行う。並列バッチのスレッドと専用作業領域はバッチ単位で確保する。メモリ量と起動時間は[実測値](benchmark.md)を参照。

## C

```sh
cc -std=c17 -Iinclude examples/cli.c -Lbuild -lhayate -o build/example
LD_LIBRARY_PATH=build build/example
```

[公開ヘッダー](../include/hayate.h) と [サンプル](../examples/cli.c) を参照。モデルはスレッド間で共有できる。ワーカーは各スレッドに1個用意し、再利用する。hy_analyze の結果は次の呼び出しまで有効。表層は呼び出し側の入力を参照し、属性文字列はモデルを閉じるまで有効。hy_batch は呼び出し側の配列へ結果をコピーし、各文書の status にも成否を返す。hy_feed は任意のバイトで分割した入力を受け、改行でコールバックを呼ぶ。最後は last=1。エラー後はストリームを作り直す。

学習型の C API は `hy_open_learned` へ swift・refine・balanced・tags の順でモデルファイル名を渡す。使わないファイルには NULL を渡せる。分割専用の `hy_wakati` もある。[プログラム例](../examples/learned.c) は `cc -std=c17 -Iinclude examples/learned.c -Lbuild -lhayate -o build/example-learned && LD_LIBRARY_PATH=build build/example-learned` で実行できる。

C から常駐プロセスで使う場合は、開いたモデルに `hy_prefault(m)` を1回呼ぶと全マッピングのページを先読みできる。`hy_new(m)` がワーカー用の初期領域を確保する。`hy_get_many` は区間列に対応する属性を一括取得し、`hy_get_range` は連続した ID について取得できた件数を返す。文字列はモデルが所有する。

## 辞書とユーザー語

学習型の `practical` に語を追加する手順は[専用の追加辞書](practical.md#専門用語を追加する)を参照。以下は `full`、`search` などの辞書型モード向け。

標準辞書は IPADIC 2.7.0-20070801。古い固有名詞や表記の偏りがあり、新しい語を十分に含まない。`-d` または環境変数 HAYATE_DICT で切り替える。標準モデルへ語を追加する場合はコンパイル時に結合する。

```sh
tools/hayate-dict --ipa vendor/ipadic -o build/custom.hyd build/ipa.tsv examples/user.tsv
echo '求人検索エンジンを作る' | build/hayate -d build/custom.hyd -w
```

TSV はヘッダーなしで表層形、原形、品詞、読み、活用型、活用形、整数コストの7列。必要に応じて左 ID、右 ID を加えた9列。標準辞書で ID 省略時は名詞一般の 1285 を両側に使う。コストは ±1,000,000 以内で小さい値を優先。同じ表層の別候補も追加できる。空白を含む表層や空欄は不可。例の負コストは分割を強く誘導するので実データで調整する。元の辞書を利用中に上書き・切り詰めしないこと。コンパイラは一時ファイルから置換する。

```sh
make mini
echo '東京都で働く' | build/hayate -d build/mini.hyd -w
```

[独自 mini 辞書](../dict/README.md) は外部データ不要。低メモリのビルドや独自の品詞コスト設計に使える。巨大な数の同一接頭辞を含む辞書では `make build/hayate-compact` も試せる。

## Debian

```sh
make deb
sudo apt install ./build/hayate_0.4.0_amd64.deb
echo '求人を探す' | hayate -m refine -w
/usr/bin/python3 -c 'import hayate; print(hayate.Analyzer().wakati("求人を探す"))'
```

dpkg-dev、gzip、xz-utils を使う。パッケージの既定辞書は /usr/share/hayate/hayate.hyd。Debian のシステム Python にモジュールを配置する。インストール後は `gzip -dc /usr/share/hayate/ipa.tsv.gz > ipa.tsv` として、`hayate-dict --ipa /usr/share/hayate/ipadic -o custom.hyd ipa.tsv user.tsv` で追加辞書を作れる。

## 検証と資料

- [0.4.0 の practical と refine の比較](practical.md#評価)
- [0.3.0 の同一モード比較](benchmark.md) ・ [測定と照合](../bench/race/README.md)
- [0.2.0 対 Jagger の測定](race.md) ・ [設計と学習](learned.md) ・ [再現・回帰テスト](validation.md)
- [比較スクリプト](../bench/race/README.md) ・ [学習済みモデルのハッシュ](../models/SHA256SUMS)
- [辞書つき境界分類](../precision/README.md) ・ [タグ推定と未知語処理](../tags/README.md)

### 初版の設計・比較資料と共通の配布条件

- [設計と厳密性](design.md) ・ [競合と研究](competition.md) ・ [性能上限](limits.md)
- [ベンチマークと再現手順](results.md) ・ [CLI 比較](jagger.md) ・ [コンパイラ比較](compiler.md)
- [文字境界分類の独立実験](../bench/pointwise/README.md) ・ [精度データの由来](../bench/data/README.md)
- [ライセンス](../LICENSE) ・ [辞書の配布条件](../NOTICE.md) ・ [変更履歴](../CHANGELOG.md)

このリリースで確認した環境は Linux x86-64。64 bit リトルエンディアンの AArch64 を想定して本体は x86 専用命令に依存しないが、ARM 実機は未検証。
