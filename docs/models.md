# 3モデルの学習と評価

[使い方と選択方法](usage.md#モデルの選択) ・ [自作モデル](customization.md) ・ [出典と配布条件](../NOTICE.md)

3組とも境界分類器 `refine.bin` と属性推定用の `tags.bin` を同梱する。通常のビルド・推論には元辞書や学習コーパスの取得、再学習は不要。C 版 0.7.0 と Elasticsearch プラグイン 0.5.0 は同じファイルを使う。Java 版で C 版と同じ分割を得るには `hayate_tokenizer` に `mode: raw` を指定し、後段のフィルターを外す。

| 名前 | 辞書 | 教師データ | 特徴 |
|---|---|---|---|
| `juman` | 修正済み mecab-jumandic 7.0 | KWDLC | 既定。0.5.1 のモデルをそのまま使用 |
| `ipadic` | mecab-ipadic 2.7.0 | UD Japanese-GSD r2.19 | 学習した境界に従来の補正と書式保護を適用 |
| `unidic` | UniDic 2.1.2 | UD Japanese-GSD r2.19 | 短単位を優先し、辞書による境界の再判定、反復補正、書式保護を省略 |

例えば「東京で働いた。C++」の末尾は `juman` と `ipadic` で「C++」、`unidic` で「C + +」になる。3組とも明示した[ユーザー辞書](customization.md#ユーザー辞書)を優先できる。短単位と技術用語の両方を検索する場合は、同じ原文から分割基準ごとに別のフィールドを作れる。

## 追加2モデル

[変換と学習](../tools/train-ud.py)には [Japanese-GSD r2.19](https://github.com/UniversalDependencies/UD_Japanese-GSD/tree/r2.19) の train 7,050 文を使用した。dev 507 文は学習中の診断用。学習スクリプトは test を開かない。

- 辞書の各行から表層、コスト、品詞、活用、原形、読みを変換する。品詞の大分類は原辞書を使い、一部の細分類を共通化する。IPADIC は原形・読み、UniDic は書字形基本形・発音形を使う。例えば「東京」の読みはそれぞれ「とうきょう」「とーきょー」になる。
- 境界の教師信号は各文の整数 ID の FORM を連結して作る。辞書素性をモデルごとに構築し、[境界分類器](../precision/README.md)を cost 0.18、20 エポックで学習して8ビットに量子化する。
- 同じ表層の辞書候補を大分類、XPOS、基本形、発音、低コストの順で照合して教師属性を決める。IPADIC の一部の大分類は両体系の対応関係を使う。辞書にない表層をコーパスからそのまま見出し登録しない。共通の[タグ学習器](../tags/train.py)で数詞を補い、同形語の属性選択と文脈決定木を学習する。生成分を含む表層数は IPADIC 345,860、UniDic 590,119。
- どちらも Hayate の7列出力を使う。UD の UPOS や係り受けは出力しない。MeCab・Kuromoji のコスト計算や品詞体系との一致は保証しない。

## 分割の実測

Japanese-GSD r2.19 の test 543 文、13,034 語、文中の境界 12,491 箇所を使った。句読点を含む FORM を空白なしで連結し、追加辞書なしの CLI で分割した。

| モデル | 単語 F1 | 文中の境界 F1 | 全分割が一致した文 | 全出現で正しく切れた反復語 |
|---|---:|---:|---:|---:|
| juman | 82.4480% | 93.5794% | 87 / 543 | 648 / 857 |
| ipadic | 98.1360% | 99.2821% | 414 / 543 | 822 / 857 |
| unidic | 98.7068% | 99.5075% | 452 / 543 | 828 / 857 |

単語は開始・終了位置の両方、境界は文末を除く切れ目の位置で正誤を判定する。F1 は全文での一致数の2倍を正解数と予測数の合計で割った値。反復語の列は、正解で2回以上現れた2文字以上の表層を集め、全出現で単語区間が一致した異なり語数を示す。これは分割の斉一性を調べるための独自の補助指標で、正解語の外側に生じた誤検出は数えない。

この比較が測るのは GSD の分割基準への適合度。KWDLC と GSD では単位の定義が異なり、モデル間では後処理も異なる。辞書だけの差、品詞・読みの精度、求人検索での適合率や再現率は測っていない。

## 再現手順

既定モデルは [KWDLC からの再学習](customization.md#配布モデルと同じ入力から始める)を参照。追加の2組は Linux で C17 コンパイラ、Python 3.9 以上、curl、unzip を使う。リポジトリ直下で実行する。IPADIC は同梱の CSV を使う。外部入力はスクリプト内の SHA-256 でも照合する。

```sh
set -eu
mkdir -p build/ud build/uni
for part in train dev test; do
    f=ja_gsd-ud-$part.conllu
    curl -fL "https://raw.githubusercontent.com/UniversalDependencies/UD_Japanese-GSD/r2.19/$f" -o "build/ud/$f"
done
curl -fL https://clrd.ninjal.ac.jp/unidic_archive/cwj/2.1.2/unidic-mecab-2.1.2_src.zip -o build/uni/src.zip
echo '6cce98269214ce7de6159f61a25ffc5b436375c098cc86d6aa98c0605cbf90d4  build/uni/src.zip' | sha256sum -c -
unzip -jo build/uni/src.zip '*/lex.csv' -d build/uni
PYTHONHASHSEED=0 python3 tools/train-ud.py --ud build/ud --unidic build/uni
for name in ipadic unidic; do
    (cd "build/ud-models/$name" && sha256sum -c SHA256SUMS)
    for file in refine.bin tags.bin SHA256SUMS; do
        cmp "build/ud-models/$name/$file" "models/$name/$file"
    done
done
make -j2
make models-check
python3 tools/evaluate-ud.py build/ud/ja_gsd-ud-test.conllu
```

`--model ipadic` または `--model unidic` で片方だけを作れる。IPADIC 単独なら UniDic の取得と `--unidic` は不要。既定の出力先は `build/ud-models/`。比較と評価は配布モデルを上書きしない。自作モデルを試す場合は `build/hayate -M build/ud-models --model unidic -w` のようにルートを指定する。配布時には[出典とライセンス](../licenses/extra/MODELS.txt)も添付する。
