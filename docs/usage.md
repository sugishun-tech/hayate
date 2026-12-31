# hayate 利用ガイド

1行を1文として UTF-8 の日本語を解析する。分かち書きと通常出力は共通の境界判定を使う。分かち書きでは判定後のタグ推定と属性の整形を省く。

[カスタマイズと自作モデルの配布](customization.md) ・ [解析器の機能比較](comparison.md) ・ [精度と速度](benchmark.md) ・ [計測手順](../bench/race/README.md) ・ [外部データと配布条件](../NOTICE.md)

## ビルドと CLI

[ビルドと最初の解析](../README.md)を済ませ、以降はリポジトリ直下で実行する。通常のビルド、解析、テストはオフラインで完結する。辞書コンパイラとテストにも Python 3.9 以上を使う。`build/hayate --version` で実行ファイルのバージョンを確認できる。

標準出力は表層・原形・品詞大分類・読み・活用型・活用形・未知語フラグの7列 TSV。未知語は1、既知語は0。文末に単独行で `EOS` を出す。`-w` は表層を半角空白で連結し、1文につき1行を出す。LF で文を分け、文中の Unicode `White_Space` は読み飛ばす。空行にも対応する。不正な UTF-8 で停止すると、既に処理した行は出力に残る。

## モデルの選択

CLI の `--model` または Python の `model=` で1組を選ぶ。他のモデルは読み込まない。既定は 0.5.1 と同じ `juman`。追加のダウンロードや MeCab のインストールは不要。

| 名前 | 境界の訓練データ | 辞書の由来 | 処理 |
|---|---|---|---|
| `juman` | KWDLC | JUMAN | 従来の分割、表記の保護 |
| `ipadic` | UD Japanese-GSD | IPADIC | 辞書を使った境界補正、表記の保護 |
| `unidic` | UD Japanese-GSD | UniDic | 短単位を優先し、学習した境界を使う |

```sh
for model in juman ipadic unidic; do
    printf '%s\n' '東京で働いた。' | build/hayate --model "$model" -w
done
```

上の例で `juman` は「東京 で 働いた 。」、`ipadic` と `unidic` は「東京 で 働い た 。」を返す。`C++` は `juman` と `ipadic` で1語、`unidic` で「C + +」に分かれる。辞書によって読みの表記も異なる。`unidic` は発音形を使うため「東京」の読みは「とーきょー」になる。

`ipadic` と `unidic` は辞書を変えて学習した Hayate のモデルで、MeCab や Kuromoji との出力の一致は保証しない。モデルを切り替えると区切りや形態素の属性が変わる。検索で使う場合は索引と検索のモデルをそろえ、変更時は再索引する。[学習方法とモデルの違い](models.md)も参照。

モデルのルートは `-M`、環境変数 `HAYATE_MODELS`、既定値の順に決める。ビルド直後の CLI は実行時のカレントディレクトリの `models`、Debian パッケージの CLI は `/usr/share/hayate/models` を使う。Python では `models=`、`HAYATE_MODELS`、既定値の順で、リポジトリでビルドした場合はその直下の `models` が既定になる。

各組は `refine.bin` と `tags.bin` で構成される。`juman` はルート直下、`ipadic` と `unidic` はそれぞれ同名のサブディレクトリを使う。従来の自作モデルは `-M 自作モデルのディレクトリ` または `Analyzer(models=...)` のままで使える。短単位向け処理の有無は境界モデル内のフラグに従う。名前を誤った場合や指定した組が読み込めない場合はエラーにする。

## Python

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer

with Analyzer() as a:
    text = "Ｃ＋＋で時給1,500円のｱﾙﾊﾞｲﾄを探す。"
    rows = a.analyze(text)
    for t in rows:
        raw = text.encode()[t["start"]:t["end"]]
        assert raw.decode() == t["surface"]
        print(t["surface"], t["key"], t["lemma"], t["pos"], t["reading"])
    assert a.wakati(text) == [t["surface"] for t in rows]
    print(a.batch(["東京で働いた。", "9:00〜18:00"], threads=2))
    print(list(a.stream([b"C+", b"+\n"])))
PY
```

- `Analyzer(*, model="juman", models=None, user_dictionary=None)` は辞書をメモリマップし、全ページを先読みする。境界得点表、頻出語の照合表、決定木の判定表、Python 側の頻出属性、再利用バッファを初期化する。文ごとに作り直さずインスタンスを使い回せる。環境変数 `HAYATE_LIB` で共有ライブラリを指定できる。
- `analyze(text)` は `str` または UTF-8 の `bytes` を受け取る。返り値は辞書のリスト。各語には `start`、`end`、`surface`、`lemma`、`pos`、`reading`、`ctype`、`cform`、`unknown`、`key` がある。位置は原文の UTF-8 バイト単位で、終端は含まない。`wakati(text)` は表層のリストを返す。
- `batch(texts, threads=1)` は C のワーカーで並列解析し、入力順に返す。スレッド数は1〜256。同じインスタンスに対する個別の呼び出しはロックで直列化する。`stream(chunks)` は LF 単位で通常解析の結果を返し、最後に改行がない文も処理する。UTF-8 の途中でチャンクを分割できる。
- `key` は表層の全角 ASCII を半角にし、英字を小文字化し、半角カナと結合濁点・半濁点をまとめる。`Ｃ＋＋` は `c++`、`ｱﾙﾊﾞｲﾄ` は `アルバイト` になる。URL のパスなど大文字小文字を区別する用途では `surface` を使う。

複数のモデルを同時に使う場合も、インスタンスごとにモデルを指定できる。

```python
from hayate import Analyzer

with Analyzer(model="ipadic") as ipa, Analyzer(model="unidic") as uni:
    for a in (ipa, uni):
        print(a.wakati("東京で働いた。"))
```

## ユーザー辞書

[例](../examples/user.tsv)をコンパイルして CLI と Python から読み込む。[TSV の各列、照合順、表記の扱い](customization.md#ユーザー辞書)は辞書の作成手順にまとめた。

```sh
tools/hayate-dict -o build/user.hyd examples/user.tsv
printf '%s\n' '求人検索エンジンを作った。' | build/hayate -u build/user.hyd -w
# 求人検索エンジン を 作った 。
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer
with Analyzer(user_dictionary="build/user.hyd") as a:
    print(a.analyze("求人検索エンジンを作った。")[0])
PY
```

追加辞書は全モデルで使える。短単位のモデルは識別子や URL の内部も追加辞書の照合対象になる。保護したい語があれば追加辞書で明示する。

## C

[公開ヘッダー](../include/hayate.h) ・ [通常解析](../examples/cli.c) ・ [分かち書き](../examples/learned.c)

```sh
cc -std=c17 -Iinclude examples/cli.c -Lbuild -lhayate -o build/example
LD_LIBRARY_PATH=build build/example
```

`hy_open_model("models", "unidic", NULL, &m)` でモデルを名前から開く。第2引数は上記の3種類の名前または `NULL`（既定）。第1引数には明示的にルートのパスを渡す。C API は環境変数を参照しない。ファイルを直接指定する従来の `hy_open("models/refine.bin","models/tags.bin",NULL,&m)` も引き続き使える。どちらも第3引数に追加辞書のパスを指定できる。`hy_prefault(m)` でマップ全体を先読みできる。複数のスレッドでモデルを共有する場合はワーカーを `hy_new(m)` で個別に作る。

`hy_analyze` が返す語列は同じワーカーの次の解析・分かち書き・解放まで有効。`hy_get` が返す属性の文字列はモデルを閉じるまで有効。未知語の原形は呼び出し側で表層に置き換え、カナの読みが必要なら `hy_key_n` の結果に `hy_kana_reading` を使う。`hy_wakati` の出力は改行・終端 NUL を含まない。入力バイト数の2倍＋1バイトを用意し、返された長さだけ読む。最後に全ワーカーを `hy_free` で解放してから `hy_close(m)` を呼ぶ。使用中のモデルファイルを直接上書きしない。

ABI は5。呼び出し規約が変わった5関数はヘッダーで `_v5` 付きのシンボルへ対応付ける。Python も `hy_abi_version()` を照合して旧版の混在を検出する。

## 解析の流れと限界

1. 空白で区切った各部分ごとにカナの表記をそろえ、元のバイト位置を保持する。[境界分類器](../precision/README.md)が文字・字種・辞書素性を使って各境界を採点する。
2. `juman` と `ipadic` では、得点の絶対値が80以下で周辺候補が合わせて16文字以内なら、[タグ辞書](../tags/README.md)の収録状況から分割を再検討する。同じ仮名が4文字以上続き、1文字が助詞で2文字が名詞なら、最初の名詞を保ち、後続の助詞と名詞が交互に並ぶ分割を試す。反復表現には複数の読み方があり、強調や言いよどみを誤って区切る場合がある。
3. `juman` と `ipadic` では[書式の規則](../src/spans.c)で技術用語、数値、日時、URL、メール、絵文字などを保護する。`unidic` では手順2とこの保護を省く。最後にどのモデルでも追加辞書を適用する。既定モデルでは `20kg` は「20 kg」、`350万円` は「350万 円」。日本語入りの URL、ひらがな入りのハッシュタグ、Unicode の全書記素には対応しきれない。
4. 通常出力は確定した語列の前後の文脈からタグを推定する。原文の見出しが見つからないときは、カナ合成や ASCII 全角化をした別表記も照合する。別表記は変換前後とも192バイト以内。未知のカナにはひらがなの読みを補い、読みを推定できない語には `*` を返す。

## 検証と配布

```sh
make -j2 test
make models-check
make fuzz
make sanitize
make deb
```

LeakSanitizer が ptrace の制約で起動できない場合は `make sanitize ASAN_OPTIONS=detect_leaks=0:halt_on_error=1` で AddressSanitizer と UndefinedBehaviorSanitizer を実行し、別途 Valgrind を導入して `make memcheck` でリークを調べる。

`make deb` には Debian のパッケージ作成ツールが必要。成果物は `build/hayate_*.deb`。CLI と Debian パッケージは [HY_VERSION](../include/hayate.h) を共有する。移行については[変更履歴](../CHANGELOG.md)、再学習については[最小の自作モデル](customization.md#最小の自作モデル)を参照。
