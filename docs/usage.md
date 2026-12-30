# hayate 0.5.0 利用ガイド

1行を1文として UTF-8 の日本語を解析する。分かち書きと通常出力は共通の境界判定を使う。分かち書きでは判定後のタグ推定と属性の整形を省く。

[カスタマイズと自作モデルの配布](customization.md) ・ [解析器の機能比較](comparison.md) ・ [精度と速度](benchmark.md) ・ [計測手順](../bench/race/README.md) ・ [外部データと配布条件](../NOTICE.md)

## 0.4.0 からの移行

旧 practical の仕様を標準とし、解析方式の選択を廃止した。従来の無指定時からは分割や品詞体系が変わる。例えば「働いた」は1語で、原形は「働く」。検索システムでは旧版で構築した索引を更新し、索引とクエリで解析器と追加辞書をそろえる。

| 対象 | 移行方法 |
|---|---|
| CLI | `-m` とその引数を削除。分かち書きは `-w`。追加辞書は `-u` |
| Python | `Analyzer()` を使い、各呼び出しからも `mode` を削除。追加辞書は `user_dictionary=`。スレッド数は `threads=` |
| C | 新しいヘッダーで再ビルド。モデルを `hy_open` で開き、解析・分かち書き・バッチ・ストリームのモード引数を削除 |
| 辞書 | 旧 `-d`、`HAYATE_DICT`、Python の `dictionary`、IPADIC のシステム辞書を使わない。従来の追加語だけの .hyd は再利用可能 |
| 検索 | Python では各語の `key`、C では `hy_key_n`。最小経路コストの API は廃止 |

## ビルドと CLI

64 ビット・リトルエンディアンの Linux、C17 コンパイラ、GNU make を使う。Python バインディング・辞書コンパイラ・テストは Python 3.9 以降と標準ライブラリで動く。同梱の `models/refine.bin` と `models/tags.bin` が両出力に必要。通常のビルド、解析、テストはオフラインで完結する。

```sh
make -j2
printf '%s\n' '東京で働いた。' | build/hayate
printf '%s\n' 'Ｃ＋＋の求人、時給1,500円。' | build/hayate -w
# Ｃ＋＋ の 求人 、 時給 1,500 円 。
printf '%s\n' 'すもももももももものうち' | build/hayate -w
# すもも も もも も もも の うち
```

標準出力は表層・原形・品詞大分類・読み・活用型・活用形・未知語フラグの7列 TSV。未知語は1、既知語は0。文末に単独行で `EOS` を出す。`-w` は表層を半角空白で連結し、1文につき1行を出す。入力の空白は区切りとして読み飛ばす。空行にも対応する。不正な UTF-8 で停止すると、既に処理した行は出力に残る。

モデルのディレクトリは `-M`、環境変数 `HAYATE_MODELS`、既定値の順に決める。ビルド直後の CLI は実行時のカレントディレクトリの `models`、Debian パッケージの CLI は `/usr/share/hayate/models` を使う。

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

- `Analyzer(*, models=None, user_dictionary=None)` は辞書をメモリマップし、全ページを先読みする。境界得点表、頻出語の照合表、決定木の判定表、Python 側の頻出属性、再利用バッファを初期化する。文ごとに作り直さずインスタンスを使い回せる。環境変数 `HAYATE_LIB` で共有ライブラリを指定できる。
- `analyze(text)` は `str` または UTF-8 の `bytes` を受け取る。返り値は辞書のリスト。各語には `start`、`end`、`surface`、`lemma`、`pos`、`reading`、`ctype`、`cform`、`unknown`、`key` がある。位置は原文の UTF-8 バイト単位で、終端は含まない。`wakati(text)` は表層のリストを返す。
- `batch(texts, threads=1)` は C のワーカーで並列解析し、入力順に返す。スレッド数は1〜256。同じインスタンスに対する個別の呼び出しはロックで直列化する。`stream(chunks)` は LF 単位で通常解析の結果を返し、最後に改行がない文も処理する。UTF-8 の途中でチャンクを分割できる。
- `key` は表層の全角 ASCII を半角にし、英字を小文字化し、半角カナと結合濁点・半濁点をまとめる。`Ｃ＋＋` は `c++`、`ｱﾙﾊﾞｲﾄ` は `アルバイト` になる。URL のパスなど大文字小文字を区別する用途では `surface` を使う。

## ユーザー辞書

[例](../examples/user.tsv)のように、表層・原形・品詞・読み・活用型・活用形・コストの7列を UTF-8 のタブ区切りで指定する。分割したくない専門語だけを登録する。表層は空白を含めず128文字まで。カナは全角で濁点を合成済みにする。英数字は文字幅と大小を区別する。コストは絶対値100万以下の整数。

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

左から最長一致で適用し、同じ表層では最小コスト、同額なら最初の行を優先する。URL や識別子などの保護区間の内部を切る登録は適用しない。通常出力では周辺のタグを推定した後に登録語の属性を反映する。

## C

[公開ヘッダー](../include/hayate.h) ・ [通常解析](../examples/cli.c) ・ [分かち書き](../examples/learned.c)

```sh
cc -std=c17 -Iinclude examples/cli.c -Lbuild -lhayate -o build/example
LD_LIBRARY_PATH=build build/example
```

`hy_open("models/refine.bin","models/tags.bin",NULL,&m)` でモデルを作る。第3引数には追加辞書のパスも指定できる。`hy_prefault(m)` でマップ全体を先読みできる。複数のスレッドでモデルを共有する場合はワーカーを `hy_new(m)` で個別に作る。

`hy_analyze` が返す語列は同じワーカーの次の解析・分かち書き・解放まで有効。`hy_get` が返す属性の文字列はモデルを閉じるまで有効。未知語の原形は呼び出し側で表層に置き換え、カナの読みが必要なら `hy_key_n` の結果に `hy_kana_reading` を使う。`hy_wakati` の出力は改行・終端 NUL を含まない。入力バイト数の2倍＋1バイトを用意し、返された長さだけ読む。最後に全ワーカーを `hy_free` で解放してから `hy_close(m)` を呼ぶ。使用中のモデルファイルを直接上書きしない。

ABI は5。呼び出し規約が変わった5関数はヘッダーで `_v5` 付きのシンボルへ対応付ける。Python も `hy_abi_version()` を照合して旧版の混在を検出する。

## 解析の流れと限界

1. 空白で区切った各部分ごとにカナの表記をそろえ、元のバイト位置を保持する。[境界分類器](../precision/README.md)が文字・字種・辞書素性を使って各境界を採点する。
2. 得点の絶対値が80以下で周辺候補が合わせて16文字以内なら、[タグ辞書](../tags/README.md)の収録状況から分割を再検討する。同じ仮名が4文字以上続き、1文字が助詞で2文字が名詞なら、最初の名詞を保ち、後続の助詞と名詞が交互に並ぶ分割を試す。反復表現には複数の読み方があり、強調や言いよどみを誤って区切る場合がある。
3. [書式の規則](../src/spans.c)で技術用語、数値、日時、URL、メール、絵文字などを保護し、追加辞書を適用する。`20kg` は「20 kg」、`350万円` は「350万 円」。日本語入りの URL、ひらがな入りのハッシュタグ、Unicode の全書記素には対応しきれない。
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

`make deb` には Debian のパッケージ作成ツールが必要。成果物は `build/hayate_0.5.0_*.deb`。再学習には[外部資料の準備](jagger.md)を済ませ、`make fit KWDLC=/path/to/jagger-2026-12-03/model/kwdlc` を実行する。出力先は `build/retrained/`。
