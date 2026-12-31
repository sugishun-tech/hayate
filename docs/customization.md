# Hayate のカスタマイズと自作モデルの配布

[ビルド](../README.md)後、C 版のリポジトリ直下から同じシェルでコマンドを実行する。辞書の作成と学習は Python 3.9 以上と標準ライブラリで行える。

## どこを変更するか

| 目的 | 最初に試す方法 | 再学習 |
|---|---|---|
| 分割の基準や辞書を切り替えたい | [同梱モデルの選択](usage.md#モデルの選択) | 不要 |
| 社名、商品名、職種を1語に固定したい | [ユーザー辞書](#ユーザー辞書) | 不要 |
| 特定語の原形・読みを固定したい | 表層ごとに7列 TSV で登録 | 不要 |
| 同じ表記の読みや品詞を文脈で変えたい | [タグ学習](#学習の調整)用の異なる用例を増やす | タグ |
| 未知語の切り方を業界の規約に合わせたい | [正解の語境界](#自分のデータを用意する)を付ける | 境界、必要に応じてタグ |
| 基礎辞書の語彙や品詞体系を変えたい | 辞書と注釈を同時に変更 | 原則両方 |
| 英数字の扱い、URL 保護、出力の列を変えたい | [実行時設定とコード](#実行時設定とコード) | 通常不要 |
| 自作モデルを Elasticsearch で使いたい | [Java 版への移植](#java-版への移植) | C 版の成果物を使用 |

混同しやすいファイルが3種類ある。

- リポジトリの `dict/` は手製の追加語例。ここを編集しただけでは解析結果は変わらない。
- 学習データディレクトリの `dict` は拡張子のない UTF-8 ファイル。境界学習とタグ学習の両方で読む。
- 実行時には `refine.bin`（辞書素性を含む境界分類器）と `tags.bin`（語彙、属性、文脈決定木）をセットで読み、必要なら追加辞書 `.hyd` を重ねる。`juman` と `ipadic` では `-w` でも境界の再判定にタグ辞書を使う。配布バイナリを直接編集したり、そこから学習を再開したりする機能はない。

## ユーザー辞書

### 単語を登録して差を見る

UTF-8、ヘッダーなし、タブ区切り。次の例はシェルの printf でタブを作る。

```sh
make -j2
printf '夜勤専従スタッフ\t夜勤専従スタッフ\t名詞\tヤキンセンジュウスタッフ\t*\t*\t-5000\n' > build/jobs.tsv
tools/hayate-dict -o build/jobs.hyd build/jobs.tsv examples/user.tsv
printf '%s\n' '夜勤専従スタッフを募集' | build/hayate -M models
printf '%s\n' '夜勤専従スタッフを募集' | build/hayate -M models -u build/jobs.hyd
```

| 列 | 値の例 | 指定方法 |
|---|---|---|
| 1 表層 | 働いた | 正規化前に空白なし、1〜128コードポイント |
| 2 原形 | 働く | `*` なら入力時の表層を使う |
| 3 品詞 | 動詞 | 大分類。追加辞書には細分類欄がない |
| 4 読み | ハタライタ | 表層の読み。未知なら `*` |
| 5 活用型 | 子音動詞カ行 | 活用しない語は `*` |
| 6 活用形 | タ形 | 活用しない語は `*` |
| 7 コスト | -5000 | −1,000,000〜1,000,000 の整数 |

各ファイル先頭の UTF-8 BOM は無視する。空欄、空白だけの列、NUL は不可。コストは区切り記号なしで指定する。空行と `#` の直後に半角空白がある行、単独の `#` を読み飛ばす。`#求人` は見出しにできる。

照合時は半角カナを全角にし、合成可能な濁点・半濁点をまとめる。たとえば `ﾊﾟﾝ` と `パン` は同じ見出しになる。出力の表層と位置は原文を保つ。英数字は文字幅と大小を区別する。

左から最長一致。同じ正規化済み見出しでは低コスト、同額なら先に読んだ行が優先される。コストを下げても短い語が長い語に優先するわけではない。`juman` と `ipadic` では URL などの保護区間の内側には切れ目を入れられない。`unidic` では書式の保護を行わず、内部にも追加辞書を適用できる。登録語に複数の分割を指定する欄はない。削除は元の TSV から該当行を除いて再コンパイルし、別名で開き直す。登録をやめても基礎辞書の候補は残る。

### 語彙をまとめて作る

```sh
mkdir -p build
python3 dict/generate.py > build/vocabulary.tsv
head build/vocabulary.tsv
```

[語彙例の書式](../dict/README.md)に沿って `nouns.txt` に名詞、`verbs.txt` に基本形、`function.txt` に機能語、`irregular.txt` に例外を登録できる。活用展開した行から必要な語だけ選び、上のコンパイラに渡す。短い機能語の一括登録は専門語以外の分割も変え得る。

[コンパイラ](../tools/hayate-dict)の `--keep-all` は重複行も格納する。文脈による候補選択を学習する機能はない。`--sorted` は全遷移を整列配列にする。通常は分岐数が `--threshold`（既定7、最小2）以上の場所でハッシュ表を使う。サイズと実測速度を比較して選ぶ。

## 最小の自作モデル

外部データ不要の動作確認例。配布モデルを変更せず、5見出し、学習2文、開発1文、テスト1文で学習から推論まで試す。この規模で汎用精度は評価できない。例は `build/jobs-data` と `build/retrained` に書き込む。既存の成果物があれば先に別の場所に保存する。

```sh
set -eu
make -j2
D="$PWD/build/jobs-data"
mkdir -p "$D"
python3 - "$D" <<'PY'
from pathlib import Path
import sys
d = Path(sys.argv[1])
words = {
    "求人検索": "名詞,サ変名詞,*,*,求人検索,きゅうじんけんさく",
    "夜勤": "名詞,普通名詞,*,*,夜勤,やきん",
    "を": "助詞,格助詞,*,*,を,を",
    "探す": "動詞,*,子音動詞サ行,基本形,探す,さがす",
    "探した": "動詞,*,子音動詞サ行,タ形,探す,さがした",
}
with (d / "dict").open("w", encoding="utf-8") as f:
    for word, attrs in words.items():
        print(f"{word},0,0,1000,{attrs},*", file=f)
for split, sentences in {
    "train": ["求人検索 を 探す", "夜勤 を 探した"],
    "dev": ["夜勤 を 探す"],
    "test": ["求人検索 を 探した"],
}.items():
    with (d / (split + ".JAG")).open("w", encoding="utf-8") as f:
        for sentence in sentences:
            for word in sentence.split():
                print(word, words[word], sep="\t", file=f)
            print("EOS", file=f)
PY
make fit KWDLC="$D"
M="$PWD/build/retrained"
printf '%s\n' '求人検索を探した' '夜勤を探す' > "$D/input.txt"
build/hayate -M "$M" < "$D/input.txt"
```

1文目は「求人検索」「を」「探した」に分かれ、「探した」の原形は「探す」になる。ここで使う test は動作確認用。実験で調整に使った文を最終評価に再利用しない。

## 自分のデータを用意する

### 配布モデルと同じ入力から始める

以下は既定の `juman` 用。`ipadic` と `unidic` は [UD からの学習手順](models.md#再現手順)を参照。

[外部データの準備](jagger.md)の Jagger 2026-12-03、修正済み JUMAN 辞書、KWDLC を用意し、Jagger 側の `make model-benchmark` まで行う。Hayate の学習自体に Jagger の実行ファイルは不要。既に3ファイルを持っている場合は変換工程を省ける。

```sh
D="$PWD/../research/jagger-2026-12-03/model/kwdlc"
sha256sum "$D/dict" "$D/train.JAG" "$D/dev.JAG"
make fit KWDLC="$D"
M="$PWD/build/retrained"
cmp models/refine.bin "$M/refine.bin"
cmp models/tags.bin "$M/tags.bin"
```

入力ハッシュは[タグ学習の再現記録](../tags/README.md)にある。最後の2行は配布モデルの再現確認専用。入力やパラメータを変えたら差が出る。`KWDLC` は Makefile の引数名で、同じ形式の独自コーパスも指定できる。元データに追記する場合は3ファイルを作業先へコピーし、入力の末尾改行と文末の EOS を確認する。

### 基礎辞書 dict

活用展開済み、ヘッダーなし、次の11列を半角カンマで区切る。

```text
探した,0,0,1000,動詞,*,子音動詞サ行,タ形,探す,さがした,*
```

| 列 | 内容 |
|---|---|
| 1 | 表層。基本形と活用形は別行にする |
| 2、3 | 左右の接続 ID。現行学習器は参照しないため自作時は0でよい |
| 4 | 整数コスト。タグ辞書の未観測語の初期候補に影響する |
| 5〜8 | 品詞、細分類、活用型、活用形 |
| 9、10 | 原形、読み。辞書のカタカナ読みはひらがなに変換される |
| 11 | 末尾の付加情報。未使用なら `*` |

両学習器に共通の入力を作るなら、ダブルクォートによるエスケープに頼らず、各項目の内部にカンマ、改行、タブを入れない。IPADIC の13列やユーザー辞書の7列は列順と品詞体系を変換する。

- [境界用の辞書](../precision/lex.py)は BMP 内の1〜8文字の表層を取り込み、空白だけの語を除外する。同一表層の品詞は先頭行を使う。長い語や補助平面の文字はこの辞書素性から外れる。文字列自体は学習文中に残せる。
- [タグ用の辞書](../tags/train.py)は同一表層で調整後の低コスト候補を初期値にする。語幹・未然形・タ接連用形は +3500、人名・地名・組織名は +1300。0〜9999 の半角・全角表記を補う。学習文に出しただけでは任意の新語が見出しに追加されない。属性も学習したい新語は辞書と訓練例の両方に入れる。

### train.JAG、dev.JAG、test.JAG

1行1語。表層の直後だけタブ、以降は品詞、細分類、活用型、活用形、原形、読みをカンマ区切りで書く。単独の `EOS` で文を閉じる。UTF-8（`dict` と各 JAG ファイルの先頭 BOM は無視）、空行なし、空属性は `*`。読みはひらがなに統一しておく。

```text
夜勤	名詞,普通名詞,*,*,夜勤,やきん
を	助詞,格助詞,*,*,を,を
探した	動詞,*,子音動詞サ行,タ形,探す,さがした
EOS
```

境界学習器は表層を連結して入力文を作る。1文は最大65,535文字。train と dev の双方に内部境界のある文を入れる。タグ学習器は train の正解区間と属性を読む。同じ表記の異なる読みを学習させるには、前後の語と正しい読みを含む複数の用例が必要になる。

求人情報なら、同じ求人の転載やテンプレート違いが分割をまたがないよう求人 ID や企業、掲載時期で分ける。train で学習、dev で設定を選び、最後に未使用の test で測る。test.JAG は `make fit` の入力に含まれない。元の文に空白がある場合は実運用に近い検証用原文も別に残す。

## 学習の調整

`make fit` は [tools/train-models.sh](../tools/train-models.sh) から両学習器を呼ぶ。パラメータを変えるときは直接呼ぶ。以下は上の最小例で作成した入力を使う。自分のデータなら D を置き換える。

```sh
set -eu
D="$PWD/build/jobs-data"
M="$PWD/build/jobs-model"
mkdir -p "$M"
export PYTHONHASHSEED=0
python3 -B precision/train.py "$D" --work "$M/work" -o "$M/refine.bin" --cost 0.18 --epochs 20
python3 -B tags/train.py "$D/dict" "$D/train.JAG" "$M/tags.bin" --depth 16 --gain 0.9
(cd "$M" && sha256sum refine.bin tags.bin > SHA256SUMS && sha256sum -c SHA256SUMS)
```

| 指定 | 既定値 | 何を変えるか |
|---|---:|---|
| `--cost` | 0.18 | 境界学習時の誤りへの重み。0.00001〜100。大きいほど正則化が相対的に弱まる。辞書の単語コストとは別 |
| `--epochs` | 20 | train の反復数。1〜500。保存されるのは最終回の量子化モデル |
| `--work` | build/precision | 境界学習の作業先。辞書、train、dev の中間データが残る。並行実験では別々にする |
| `--depth` | 16 | 語別のタグ決定木の深さ上限。0以上の整数。0で木を使わずに比較できる。語幹の共有木には別の深さ制限がある |
| `--gain` | 0.9 | タグの分岐に必要な不純度の減少量。0以上の有限値。大きいほど分岐が減る傾向がある |

例えば cost を 0.018、0.18、1.8 で比べ、ほかの設定と辞書を固定する。候補ごとに M を変え、入力のハッシュ、コミット、オプション、結果を保存する。タグだけを再学習する場合も、対応する `refine.bin` を出力先にそろえる。分割結果が変わっていないかも確認する。学習中間ファイルは配布物に入れない。

### 検証

```sh
sh precision/check.sh "$M/refine.bin"
python3 -B tags/check.py "$M/tags.bin"
cc -std=c17 -O3 precision/precision.c precision/verify.c -o build/verify
build/verify "$M/refine.bin" "$M/work/dev"
python3 -B tags/evaluate.py "$M/tags.bin" "$D/dev.JAG"
build/hayate -M "$M" < "$D/input.txt"
```

- 上の `work/dev` は直接実行した学習器が生成する。既定の `make fit` では `build/retrained/refine/dev` にある。検証スクリプトには数詞など標準の学習仕様を前提とする検査もある。
- [境界評価](../precision/README.md)は境界 F1、語区間 F1、文完全一致率を出す。[タグ評価](../tags/README.md)は正解分割を与えた場合の精度。どちらも実運用での全処理を含まない。
- 次の例は空白のない文の test.JAG を対象に、実際の Python API で分割から原形まで通したマイクロ F1 を測る。記号も含める。業務用には原文と採点規約を決め、分割、原形、辞書外語、速度、検索順位を分けて比較する。[比較実験](../bench/factorial/README.md)とは採点条件が違う。

```sh
PYTHONPATH=python python3 -B - "$D/test.JAG" "$M" <<'PY'
import sys
from pathlib import Path
from hayate import Analyzer
sys.path.insert(0, "tags")
from train import corpus

hit = gold = predicted = 0
with Analyzer(models=sys.argv[2]) as analyzer:
    for sentence in corpus(Path(sys.argv[1])):
        text = "".join(w for w, _ in sentence)
        if any(c.isspace() for c in text):
            raise ValueError("この例は空白なしの文専用")
        expected, start = set(), 0
        for w, tag in sentence:
            end = start + len(w.encode("utf-8"))
            expected.add((start, end, tag[4]))
            start = end
        actual = {(t["start"], t["end"], t["lemma"]) for t in analyzer.analyze(text)}
        hit += len(expected & actual)
        gold += len(expected)
        predicted += len(actual)
if not gold:
    raise ValueError("test が空")
print("TP, gold, pred, F1", hit, gold, predicted, 2 * hit / (gold + predicted))
PY
```

## 実行時設定とコード

### モデルの切り替え

同梱モデルは CLI の `--model`、Python の `model=`、C の `hy_open_model` で選択する。`ipadic` と `unidic` はモデルのルート内にある同名のディレクトリを使う。

独立した自作モデルを使う場合、CLI の `-M` と Python の `models=` にはディレクトリを、C ではファイルのパスを `hy_open` に指定する。[既定のパスと API](usage.md)も参照。

```sh
HAYATE_MODELS="$M" build/hayate -w < "$D/input.txt"
build/hayate -M "$M" -u build/jobs.hyd < "$D/input.txt"
PYTHONPATH=python python3 - "$M" <<'PY'
import sys
from hayate import Analyzer
with Analyzer(models=sys.argv[1], user_dictionary="build/jobs.hyd") as a:
    for row in a.analyze("夜勤専従スタッフを探す"):
        print(row["surface"], row["lemma"], row["pos"], row["key"])
    print(a.batch(["夜勤を探す", "求人検索を探した"], threads=2))
PY
```

### 設定で足りない場合

| 変更点 | 入口 | 確認する点 |
|---|---|---|
| URL、数字、日時、絵文字などの保護 | [src/spans.c](../src/spans.c) | 前後の句読点、全角文字、追加辞書との競合 |
| 検索キー、カナ、境界の再判定 | [src/practical.c](../src/practical.c) | LIMIT=16、MARGIN=80、濁点、原文位置、長い反復 |
| 追加辞書の照合、解析の呼び出し順 | [src/hayate.c](../src/hayate.c) | 同じ接頭辞、異なるコスト、通常出力と分かち書き |
| 境界素性、字種、辞書品詞 | [precision/](../precision/) | 学習側と推論側を同期し、再学習。スカラーと SIMD の照合 |
| 未知語、数詞補完、タグ候補 | [tags/train.py](../tags/train.py)、[tags/tags.c](../tags/tags.c) | 学習時の辞書と推論時のフォールバックを区別 |
| 独自の出力形式、品詞除去、同義語 | [src/cli.c](../src/cli.c)、[python/hayate.py](../python/hayate.py) | TSV の互換性が必要なら呼び出し側で加工する |

C の最適化設定は `CC`、`CFLAGS`、`CPPFLAGS`、`LDFLAGS` で変えられる。例は `make -B -j2 CFLAGS='-O3 -g' CPPFLAGS=-DHP_SCALAR`。コンパイルフラグ変更時は再ビルドする。配布モデルを残した状態で `make test` と `make models-check` を実行し、変更した規則の正例・反例を追加する。自作モデルの検証は上記の M を明示する。`make clean` は学習結果を含む build 全体を削除する。

### 配布と復旧

モデルごとに新規ディレクトリを作り、2ファイル、ハッシュ、使用した辞書の出典と配布条件、評価結果を保存する。既存のプロセスはマップ済みのモデルを保持する。ファイルを上書きせず、新しいパスで Analyzer を作り、処理中のリクエストが終わったら旧インスタンスを閉じる。戻すときは旧ディレクトリを指定し直す。

`make deb` は [tools/build-deb.sh](../tools/build-deb.sh) でリポジトリの `models/` を取り込む。3組を同梱する。追加の2組は各サブディレクトリ内で `sha256sum refine.bin tags.bin > SHA256SUMS` を実行して更新する。既定モデルを差し替える場合は別の作業ツリーで2ファイルを配置し、ルートで `sha256sum models/refine.bin models/tags.bin > models/SHA256SUMS` を実行してからビルドする。運用時に `-M` を渡すだけならパッケージの作り直しは不要。[配布物の注意事項](../NOTICE.md)を確認し、独自の入力についても必要な表示を添える。

## Java 版への移植

[Elasticsearch プラグイン](https://github.com/sugishun-tech/elasticsearch-analysis-hayate) 0.3.0 以降は `make fit` の出力をそのまま取り込める。必要なファイルは `refine.bin`（HPLEX002）、`tags.bin`（HTAG0001）、`SHA256SUMS`。Java のソースや配布モデルを書き換える必要はない。短単位のフラグを使うには Java 版 0.5.0 以降を用意する。同版の `--models` は既定の `juman` の2ファイルだけを差し替え、ほかの2組も引き続き同梱する。

[最小例](#最小の自作モデル)を実行し、隣に Java 版を用意する。JDK 21 と Python 3.10 以上を使う。初回は Maven Central から依存 JAR を取得する。

```sh
# まだ取得していない場合のみ
git clone https://github.com/sugishun-tech/elasticsearch-analysis-hayate.git ../elasticsearch-analysis-hayate
```

```sh
C="$PWD"
J=../elasticsearch-analysis-hayate
M="$C/build/retrained"
(cd "$M" && sha256sum -c SHA256SUMS) &&
  python3 "$J/tools/build.py" --models "$M" --hayate "$C" --corpus "$C/build/jobs-data/input.txt"
```

両系統で `Parity OK`（最小例は2文6語）を確認する。出力先は `$J/build/custom/distributions/`。コーパスを変える場合は1行1文の UTF-8 原文を指定する。追加辞書の照合には `--dictionary "$C/build/jobs.tsv"` を付ける。実行時には元の7列 TSV を各ノードに配置し、`user_dictionary` で読み込む。`.hyd` は C 版専用。

- [ビルドと検証](https://github.com/sugishun-tech/elasticsearch-analysis-hayate/blob/main/docs/development.md)で同居版の作成、モデルの検査と更新方法を確認する。
- [検索設定](https://github.com/sugishun-tech/elasticsearch-analysis-hayate/blob/main/docs/analysis.md)で辞書、原形、読み、再索引を確認する。C の保護規則や独自の素性を変更した場合は、対応する Java の推論処理も更新する。2ファイルには推論コードが含まれない。
