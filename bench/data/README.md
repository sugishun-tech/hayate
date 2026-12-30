# 自作の速度測定用テキスト

各ファイルは UTF-8、LF 終端、非空行 1 行が 1 文書。生成 AI がこのプロジェクト用に書き起こした架空の例文で、ニュースや求人の事実性は保証しない。実在の投稿・利用履歴・実際の求人データを集計したものではない。ソース本体と同じライセンスで配布する。

|ファイル|ジャンル|文書数|
|---|---|---:|
|jobs.txt|求人原稿|24|
|mixed.txt|英数字混在、全角・半角や結合文字|24|
|news.txt|架空のニュース|24|
|novel.txt|小説風の地の文と会話|20|
|oov.txt|創作地名・人名・製品名・造語を多く含む文|24|
|query.txt|求人・一般検索クエリ、入力途中の短い語|64|
|sns.txt|絵文字や口語表現を含む短文|40|
|spoken.txt|日常会話|30|
|tech.txt|技術解説|20|

合計 270 文書。小さいセットなので反復計測すると語彙・遷移や分岐履歴が温まりやすい。分野の比率や未知語率を含めて実運用の分布と同一視できない。外部コーパスは別に扱う。テキストの追加時は `bench/prepare.py` が同じディレクトリのすべての `*.txt` を混合する点に注意。

## 精度用の別データ

- `tests/gold.tsv` は定番の文、早口言葉、古典の短い用例など 40 件。夏目漱石『吾輩は猫である』の冒頭、太宰治『走れメロス』の題名、清少納言『枕草子』の冒頭、正岡子規の俳句を含む。表記はテスト用。独自小辞書の開発時にも参照した。
- `tests/gold_holdout.tsv` は速度用とは別に作成した 10 分野各 8 件。生成 AI が原文と正解を作成し、解析出力を使った分割や正解への調整はしていない。注釈の二重確認や評定者間の一致率の測定は行っていない。固有名詞、複合語、副詞的な名詞、補助動詞、口語の縮約などは別の分割・タグもあり得る。
- いずれも現代日本語の大分類を中心に、代名詞や形容動詞語幹を名詞に含めた。助詞「は・へ・を」の読みは「ハ・ヘ・ヲ」。発音の推定は採点しない。読み `*` は正解の指定なし。境界と区間別の属性の採点規則は `tests/accuracy.py` の冒頭に記載。
- 一般に見かける「すもも/も/もも/も/もも/の/うち」は「も」が 8 個。7 個版は意図する語列を一意に決められないため、入力の復元を検査して `unscored_probe` に記録する。

## 照合方法

リポジトリ直下でビルド後に実行する。最初の 2 行は外部パッケージ不要。最後の 2 行は比較専用で、ローカルに `mecab-python3` と UTF-8 版 IPADIC を要する。

```sh
PYTHONPATH=python python3 tests/accuracy.py tests/gold.tsv --errors
PYTHONPATH=python python3 tests/accuracy.py tests/gold_holdout.tsv --by-genre
MECAB_DIC=/path/to/ipadic-utf8 PYTHONPATH=python python3 tests/accuracy.py tests/gold_holdout.tsv --mecab
MECAB_DIC=/path/to/ipadic-utf8 PYTHONPATH=python python3 tests/accuracy.py --compare
```

`--compare` は分割および各属性の文書単位の完全一致件数を返す。MeCab の出力との一致率と、注釈に対する精度は別の指標。MeCab の原形が `*` の場合は双方の API で表層に置き換えて比較する。読みの比較では U+30A1〜U+30F6 を対応する平仮名にそろえる。未知語フラグは `--compare` の照合にのみ使う。辞書により語彙や品詞体系が異なるので、未知語フラグの一致を正解とはみなさない。環境変数が未設定のときは Python の `ipadic` パッケージを使う。参照先のハッシュを JSON に記録する。

分かち書き・通常出力を同じ入力で検証する手順と、混在文56件の採点方法は[CLI ベンチマーク](../race/README.md)を参照。

## C API と Python の測定

```sh
make build/speed build/libhayate.so
python3 bench/prepare.py
python3 bench/run.py --out build/native.json
PYTHONPATH=python python3 bench/preload.py
```

`bench/run.py` は入出力を除いた C API の通常解析を測る。モデル読込と初回の全件処理は別集計で、分子は改行を除いた入力バイト数。変更後に同じ環境で `python3 bench/run.py --baseline build/native.json` を実行すると、語数・属性長などの合計の変化や速度低下を検出する。`bench/preload.py` は Python の初期化と初回呼び出し、再利用時の時間を分けて測る。
