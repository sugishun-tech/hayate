# practical — 日本語と英数字が混在する文章の形態素解析

> 旧版の記録。以下のコマンドや設計は [0.4.0 以前](https://github.com/sugishun-tech/hayate/tree/0.4.0) のもの。現行版は[利用ガイド](../usage.md)と[ベンチマーク](../benchmark.md)を参照。

求人票や商品説明など、文章の一部に識別子、金額、日時、連絡先が現れる入力を想定した精度優先モード。通常の日本語には JUMAN 系の活用を使い、「働いた」は原形「働く」の1語とする。無指定時のモードは従来どおり `full`。

## 使い方

```sh
make -j2
echo 'Ｃ＋＋の求人、時給1,500円。' | build/hayate -m practical -w
# Ｃ＋＋ の 求人 、 時給 1,500 円 。
echo '東京で働いた。' | build/hayate -m practical
```

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer

with Analyzer(mode="practical") as a:
    text = "Ｃ＋＋で時給1,500円のｱﾙﾊﾞｲﾄを探す。"
    for t in a.analyze(text):
        assert text.encode()[t["start"]:t["end"]].decode() == t["surface"]
        print(t["surface"], t["key"], t["lemma"], t["pos"], t["reading"])
    print(a.wakati(text))
    print(a.batch(["東京で働いた。", "9:00〜18:00"], threads=2))
    print(list(a.stream([b"C+", b"+\n"])))
    print(a.analyze(text, mode="practical-segment"))  # 区間のみ
PY
```

既存の `Analyzer()` にも各呼び出しで `mode="practical"` を渡せる。通常解析は `start`、`end`、`surface`、`lemma`、`pos`、`reading`、`ctype`、`cform`、`unknown`、`key` を返す。CLI は従来の7列 TSV と EOS を維持し、`-w` では表層だけを返す。

- 原文の表層と UTF-8 バイト区間は保持する。`ｱﾙﾊﾞｲﾄ` の `lemma` と `key` は `アルバイト`、読みは `あるばいと`。原形は辞書の表記を使うので、`Python` のような語で全角になることがある。
- 検索用の `key` は表層から作る。全角 ASCII を半角にし、英字 A〜Z を小文字にし、半角カナと結合濁点・半濁点をまとめる。`Ｃ＋＋` は `c++` になる。URL のパスや識別子など大文字小文字を区別する用途では `surface` を使う。索引とクエリには同じモードと辞書を使う。
- `wakati` と `practical-segment` は属性の推定を省く。境界の再判定に使うため、どの出力でも `refine.bin` と `tags.bin` が必要。欠損時はエラーを返す。両方とも同梱済みで、追加のダウンロードや学習は不要。`Analyzer` は既存の学習型モデルとワーカーを共有する。Python の通常構成は従来どおり `build/hayate.hyd` も開く。
- C では `hy_open_learned(NULL,"models/refine.bin",NULL,"models/tags.bin",&m)` を使い、`HY_PRACTICAL` または `HY_PRACTICAL_SEG` を指定する。検索キーは `hy_practical_key_n` で取得できる。未知のカナ語はそのキーを `hy_kana_reading` に渡す。両関数の出力用に表層バイト数＋1バイトを用意する。[C API](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/usage.md#c) も参照。

## 専門用語を追加する

標準辞書に混ぜず、[追加したい語だけの TSV](https://github.com/sugishun-tech/hayate/blob/0.4.0/examples/user.tsv) から作る。表層、原形、品詞、読み、活用型、活用形、コストの7列。カナは全角・濁点合成済みで登録する。英数字は文字幅と大小を区別する。

```sh
tools/hayate-dict -o build/user.hyd examples/user.tsv
echo '求人検索エンジンを作った。' | build/hayate -m practical -u build/user.hyd -w
# 求人検索エンジン を 作った 。
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer
with Analyzer(mode="practical", user_dictionary="build/user.hyd") as a:
    print(a.analyze("求人検索エンジンを作った。")[0])
PY
```

C は `hy_open_learned_with_user(NULL,"models/refine.bin",NULL,"models/tags.bin","build/user.hyd",&m)` を使う。指定したファイルはモデルと一緒に読み込む。適用範囲は practical の2モード。`--ipa` で作った辞書の指定はエラーになる。従来の `-d` や Python の `dictionary` は辞書型モード用。

左から走査して同じ開始位置では最長一致を採り、同じ表層なら最小コスト、同額なら辞書 ID が小さい語を選ぶ。コストは異なる長さの語の比較には使わない。1語はカナをまとめた後で最大128文字。空白をまたげず、保護した URL や識別子の内部だけを切り出す登録も効かない。周辺の文脈タグを推定した後に、登録した語の属性を適用する。

## 境界を決める手順

1. UTF-8 を検証し、空白で区切った各部分のカナを整える。元のバイト位置を対応付けた上で、[refine](https://github.com/sugishun-tech/hayate/blob/0.4.0/precision/README.md) の各境界の符号付きスコアを得る。
2. スコアの絶対値が80以下で、左右の候補を合わせて16文字以内のときに限り、[タグ辞書](https://github.com/sugishun-tech/hayate/blob/0.4.0/tags/README.md) を参照する。初めの分割を基準とし、前の変更を隣の判断に持ち込まない。訓練時に観測した語や語幹の共通決定木を使う語を強い候補とする。左右とも強い候補で全体が未知なら分ける。ただし2文字以下の語や左右が同じ文字列の反復はこの規則で分けない。全体が既知で左右どちらかが強い候補でないときは結合する。
3. [文字種と書式に基づく処理](https://github.com/sugishun-tech/hayate/blob/0.4.0/src/spans.c) で `Python3.12`、`C++`、`C#`、`Node.js`、`2026-12-29`、`9:00`、`1,500`、`350万`、HTTP(S) URL、メールアドレス、SNS 表記、絵文字の連結などを保護する。`20kg` は `20 kg`、`350万円` は `350万 円` とする。次に追加語を反映して区間を確定する。
4. 通常出力では確定した語列から文脈タグを推定する。原文の見出しが見つからない場合、カナの合成や ASCII の全角化をした表記も照合する。別表記の照合は変換前後とも192バイト以内の語が対象。辞書で解決できない語は未知語とし、読みを決定できない場合は `*` とする。

書式の認識は分割のための近似で、URL の有効性やカレンダー上の日付は検証しない。日本語を含む URL、ひらがなを含むハッシュタグ、記号と数式の区別、複合語、固有名詞の読みには限界がある。Unicode 全体の NFKC や書記素境界規則の完全実装ではない。

## 評価

2026-12-29、追加辞書なし。境界しきい値や規則は開発用データと作例で検討し、固定後に評価用データを採点した。学習済みファイルは 0.3.0 と同じ。KWDLC の評価用データは過去のリリースでも使用している。通常出力と分かち書きの全語列の一致、空白を除く入力の復元を確認した。

| データ | 文数 | 語数 | refine 語 F1 | practical 語 F1 | refine 語＋5属性 F1 | practical 語＋5属性 F1 |
|---|---:|---:|---:|---:|---:|---:|
| [KWDLC 開発](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.4.0/dev-accuracy.json) | 1,585 | 22,625 | 97.829% | 97.990% | 94.409% | 94.597% |
| [KWDLC 評価](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.4.0/test-accuracy.json) | 2,195 | 35,869 | 98.120% | 98.246% | 95.585% | 95.729% |
| [混在文](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.4.0/practical-accuracy.json) | 56 | 371 | 88.298% | 98.387% | — | — |
| [既存の追加例](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.4.0/gold_holdout-accuracy.json) | 80 | 516 | 85.714% | 85.714% | — | — |

語は開始・終了位置の完全一致。5属性は品詞大分類、原形、読み、活用型、活用形。[採点規約](https://github.com/sugishun-tech/hayate/blob/0.4.0/bench/race/README.md) に従ったマイクロ F1。KWDLC 評価の700文書を単位に2,000回再標本化した差の95%区間は、語で +0.043〜+0.200 ポイント、語＋5属性で +0.078〜+0.211 ポイント。訓練との重複と評価内の重複を除いた2,168文の語 F1 は 98.126% と 98.248%。境界の誤検出と見逃しの合計は全評価文で495件から471件になった。

[混在文](https://github.com/sugishun-tech/hayate/blob/0.4.0/tests/practical.tsv) は求人、技術語、数値、Web、記号、絵文字、文字幅、一般文を各7文ずつ作り、出力照合前に正解例を決めた。このモードの目的に沿った小規模な作例で、実際の求人データの精度を推定する標本ではない。分割規約の違いも誤りに数えた。たとえば「28万円」の正解例は「28 万 円」、実装は「28万 円」。[既存の追加例](https://github.com/sugishun-tech/hayate/blob/0.4.0/tests/gold_holdout.tsv) は IPADIC 寄りの分割を含む。

| CLI 入力 | refine 分かち書き | practical 分かち書き | refine タグ付き | practical タグ付き |
|---|---:|---:|---:|---:|
| [KWDLC 評価](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.4.0/test-speed.json) | 50.53 | 29.46 | 24.14 | 19.07 |
| [自作9分野](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.4.0/mixed9-speed.json) | 57.30 | 25.51 | 22.86 | 15.75 |

単位は入力 MB/s。Debian 13 x86-64、GCC 14.2.0、Xeon Platinum 8573C 表示の共有環境。論理 CPU 2 に固定し、各文集合を4 MiB 以上に反復して1回予熱後、走行順を変えた7回の中央値。CLI の起動から出力・終了を含む。`practical` は分割にもタグ辞書の読み込みと照合が加わる。データや環境で速度は変わる。

### 再計測

```sh
make -j2
unset HAYATE_MODELS
# 以下2件は同梱データだけで実行できる
python3 -B bench/race/run.py --dataset practical --engines refine,practical
python3 -B bench/race/run.py --dataset gold_holdout --engines refine,practical

# KWDLC の配置後に実行
export JAGGER_ROOT=../research/jagger-2026-12-03
for dataset in dev test; do
    python3 -B bench/race/run.py --dataset "$dataset" --engines refine,practical \
        --bootstrap 2000 > "build/$dataset-accuracy.json"
done
for dataset in test mixed9; do
    python3 -B bench/race/run.py --task speed --dataset "$dataset" --engines refine,practical \
        --mib 4 --rounds 7 > "build/$dataset-speed.json"
done
python3 -B bench/race/compare.py build/test-accuracy.json build/test-speed.json --mode practical
```

KWDLC の配置と分割は[ベンチマークの手順](https://github.com/sugishun-tech/hayate/blob/0.4.0/bench/race/README.md)を参照。論理 CPU 2 を使えない環境では各コマンドに同じ `--cpu` を指定する。
