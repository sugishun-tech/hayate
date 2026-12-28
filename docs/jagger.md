# Jagger・MeCab・hayate の同一環境 CLI 比較

このページは 0.1.0 の記録。新しい比較は [0.2.0 の報告](race.md) に、更新した辞書・モデル配布条件は [NOTICE.md](../NOTICE.md) に記載した。外部資料の準備手順は両版で共通。

## 測定条件

2026-12-28、Debian 13 の共有ゲスト。CPU 表示は Intel Xeon Platinum 8573C 2.30 GHz、9 vCPU。各 CLI を `taskset -c 2` で論理 CPU 2 に固定し、1プロセス・1スレッドで逐次実行した。物理周波数、他のゲストによる負荷、ページ常駐は制御できない。各実装とも GCC 系 14.2.0、最適化は `-O3`。同一ホストでも条件によりばらつくので最小値だけを採らない。

| CLI | 解析資源 | ビルドと保存量 |
|---|---|---|
| Jagger 2026-12-03 | 作者配布の補正パッチ適用後の jumandic 7.0、KWDLC の訓練部分。公式 `make model-benchmark` で721,707パターンを生成 | g++ `-O3 -DNDEBUG`。patterns.cp2i, patterns.da, patterns.fs 合計 108,362,588 byte |
| MeCab 0.996 | IPADIC 2.7.0-20070801 を mecab-dict-index で UTF-8 に変換 | g++、UTF-8専用、静的ライブラリ。生成 Makefile が最終的に使った `CXXFLAGS` は `-O3 -Wall`。辞書4ファイルと dicrc で 52,931,622 byte |
| hayate | 同じ IPADIC の CSV、接続表と未知語定義を独自変換。文字の分類、空白、同点規則等に独自の処理がある | gcc `-std=c17 -O3 -g`。モデル 33,800,164 byte |

保存量は上記のファイルの合計であり RSS は別指標。Jagger の訓練用テキスト等は数えていない。各解析器の初期化方式の違いはそのまま計時対象に含む。

### 計時範囲とデータ

`bench/jagger.sh` が実行前にコーパスを一時ファイルに反復書き込みする。各条件で1セット分の出力を別途検査し、行数または EOS 数とファイルのバイト数・SHA-256 を確認する。続いて全量を処理するウォームアップを各条件1回、計時5回。各周で開始する条件をずらす。計時は Python の単調時計 `perf_counter_ns` でプロセス生成直前から終了まで。taskset、初期化、辞書読み込み、UTF-8 の入力、解析、標準出力への整形・書き込みを含む。標準出力の送り先は全条件で `/dev/null`。初期化を除く C API の計測とは異なる。

- **自作9分野** は `bench/data/*.txt` のファイル名順。270行、21,666 byte を775回繰り返す。合計 16,791,150 byte。
- **KWDLC** は Jagger の評価用に切り出したウェブ文。2,195行、197,279 byte を86回繰り返す。合計 16,965,994 byte。空白を含む本文がなく、候補分割の相違に集中できる。
- MB/s は改行込みの入力 byte 数を実時間と10⁶で割る。文字数は改行を除く Unicode コードポイント数。文書/s の1件はここでは入力の1行。反復によりキャッシュに偏りが生じる。各回とも新規プロセスであり、ページキャッシュは消去しない。完全な冷間条件の数字には使えない。

## 実測結果

速度は MB/s の中央値、括弧内は速度の中央絶対偏差（MAD）。出力 byte 数は反復前の元データ1セットについて計測した。

| CLI | 自作9分野 MB/s | 出力 byte | KWDLC MB/s | 出力 byte |
|---|---:|---:|---:|---:|
| Jagger -w | 125.18 (8.10) | 25,851 | 59.20 (21.98) | 231,059 |
| MeCab -Owakati | 4.98 (0.33) | 26,139 | 3.44 (0.32) | 235,339 |
| hayate exact -w | 6.86 (1.53) | 25,837 | 6.61 (0.23) | 233,205 |
| hayate fast -w | 28.61 (2.80) | 25,674 | 27.48 (5.82) | 231,046 |
| hayate point（境界のみ） | 90.11 (6.50) | 24,710 | 81.47 (11.53) | 221,688 |
| Jagger 通常 | 78.58 (19.56) | 228,099 | 35.86 (20.42) | 1,970,194 |
| MeCab 通常 | 4.24 (0.83) | 246,718 | 3.84 (0.14) | 2,179,368 |
| hayate full | 6.44 (0.14) | 163,212 | 4.00 (0.71) | 1,453,711 |

分かち書きでの hayate exact の中央値は自作9分野で MeCab の 1.38 倍、Jagger の 0.055 倍。KWDLC ではそれぞれ 1.92 倍、0.112 倍。単一スレッド1 GB/s、MeCab 比10倍、最速競合比2倍のいずれも満たさなかった。5試行かつ共有ゲストでばらつきがあり、小差の解釈は避ける。

分かち書きは同じ処理目的で比較したが、MeCab は末尾空白を付加し、Jagger は入力の空白を語として扱う場合がある。hayate は空白を境界として読み飛ばす。通常出力は実装ごとに項目も整形も違い、Jagger の追加情報、MeCab の細分類や発音、hayate の未知語フラグなどが含まれる。通常出力の値から同一の仕事量での速度比を主張できない。point は独立の境界分類実験でタグを推定しない。

### KWDLC での精度

[Kyoto University Web Document Leads Corpus](https://github.com/ku-nlp/KWDLC) の `id/split_for_pas/test.id` にある700文書。Jagger の変換結果で訓練 12,271 文、開発 1,585 文、テスト 2,195 文。テスト中の全文を1回ずつ使った。分かち書きから原文が復元できることを全条件で検査し、空白挿入位置を文内境界として集計した。正解は 65,028 字、文末を除く 33,674 境界、35,869 語。各語の開始・終了位置が両方合った場合のみ語の正解とする。P、R、F1 はマイクロ集計。完全一致は全語の区切りが一致した文の割合。単位は %。

| 条件 | 境界 P | 境界 R | 境界 F1 | 語 F1 | 完全一致（文） | 完全一致率 |
|---|---:|---:|---:|---:|---:|---:|
| Jagger 分かち | 98.813 | 99.124 | 98.968 | 97.653 | 1,773 | 80.774 |
| MeCab 分かち | 90.473 | 96.359 | 93.323 | 82.631 | 365 | 16.629 |
| hayate exact | 90.486 | 96.537 | 93.414 | 82.773 | 365 | 16.629 |
| hayate fast | 89.051 | 89.297 | 89.174 | 76.429 | 214 | 9.749 |
| hayate point | 94.789 | 68.709 | 79.669 | 57.779 | 68 | 3.098 |

提供元の文書単位分割を維持した場合でも、訓練中にまったく同じ表層文があるテスト文は20件あった。それらを外し、評価側の同一文も最初の1件に絞ると2,168文。境界 F1 は Jagger 98.970%、MeCab 93.329%、hayate exact 93.420%、fast 89.185%、point 79.682% となった。文書と文を混同せず、表では提供元に近い全件の結果を採用した。

Jagger は JUMAN 系の辞書と同コーパスの訓練データを使っている。IPADIC の語分割と JUMAN の語分割は基準が異なる。Jagger の優位にはこの条件差が含まれる。文完全一致率には助動詞などの分割規約のわずかな違いが強く効く。この実験の数値で解析エンジンだけの優劣や一般の日本語での正解率を断定しない。品詞・原形・読みはタグ体系とアノテーションの差があるため、この比較では採点対象外とした。

hayate exact と MeCab の境界 F1 差は +0.091 ポイント。原文書ごとに各実装の正解数と分母を集計し、同じ700文書を復元抽出する対応ありブートストラップを2,000回実行した。毎回マイクロ F1 を再計算し、差の95%パーセンタイル区間は +0.050〜+0.135 ポイントとなった。これはこの標本と分割規約での再標本化の幅で、辞書の違いや他分野への適用誤差は含まない。Jagger の語単位 TP=35,079、FP=896、FN=790 は upstream の `tools/eval.py` で得た LEVEL 0 と一致した。

同時に他のプロセスが走る共有ゲストで、専有コアでの追試が望ましい。たとえば自作9分野の MeCab 分かちの各回は 3.16〜7.72 秒に分散した。遅い試行も除外していない。

全試行の時間・出力サイズは [自作9分野](../results/jagger-mixed.json)、[KWDLC](../results/jagger-kwdlc.json)、精度の分母・分子は [集計結果](../results/jagger-gold.json) に保存した。

## 再現手順

比較を行う場合だけ以下の外部資料が必要になる。通常の hayate の解析・テスト・インストールに競合実装は不要。比較スクリプトは外部通信を行わない。Jagger、MeCab、それらの実行ファイル、jumandic、KWDLC の原文・注釈・生成モデルは配布物から除いた。KWDLC は自然言語処理研究向けの公開で、収録ウェブ文の権利に関する配布元の注意事項がある。自己の用途に応じて提供元の条件を確認すること。

1. [Jagger 配布ページ](https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/) の [2026-12-03 版](https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/jagger-2026-12-03.tar.gz) と [辞書訂正パッチ](https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/mecab-jumandic-7.0-20130310.patch) を使う。
2. [KWDLC](https://github.com/ku-nlp/KWDLC/tree/c6ae49d29eca4e1134c6676d682adf5ed6a25f5a) は上記コミットのフォルダを KWDLC として置く。今回の master アーカイブ名は KWDLC-master。最新版で更新や削除がある場合は提供元の指示に従い、データが変わった分は再測定する。
3. [jumandic](https://distfiles.macports.org/mecab/mecab-jumandic-7.0-20130310.tar.gz)、[IPADIC](https://distfiles.macports.org/mecab/mecab-ipadic-2.7.0-20070801.tar.gz)、[MeCab 0.996](https://deb.debian.org/debian/pool/main/m/mecab/mecab_0.996.orig.tar.gz) を用意する。比較用の MeCab には dicrc を含む配布元の IPADIC が必要。使用した CSV、matrix.def、unk.def、char.def が同梱版と同じバイト列であることを確認した。

入力の SHA-256 を記す。GitHub が再梱包した場合はコミット ID と展開内容、生成された test と test.JAG のハッシュも照合できる。

```text
ca0c0ad363e92074b993d4dd90aad19ecb20e42aaef0a5754e0357b56eb47298  jagger-2026-12-03.tar.gz
eaf216758edee9a159bc3d02507007318686b9537943268c4565cc1f9ef07f15  mecab-jumandic-7.0-20130310.tar.gz
ec257e4b908142825272b328e515a537348ee14bc6c9808bd3c8eb990aa964ee  mecab-jumandic-7.0-20130310.patch
dfd99b44cfeb493a8b2d5e44fe795d7375c95525181d79944c56e2128fecfc34  KWDLC-master.tar.gz
b62f527d881c504576baed9c6ef6561554658b175ce6ae0096a60307e49e3523  mecab-ipadic-2.7.0-20070801.tar.gz
e073325783135b72e666145c781bb48fada583d5224fb2490fb6c1403ba69c59  mecab_0.996.orig.tar.gz
```

上記ファイルをリポジトリと同階層の新しい `research/` に置き、リポジトリのルートから開始する。Debian の build-essential、patch、Python 3、awk、taskset、UTF-8 ロケールが必要。

```sh
set -eu
export LC_ALL=C.UTF-8
make
(
  cd ../research
  tar xzf jagger-2026-12-03.tar.gz
  (
    cd jagger-2026-12-03
    tar xzf ../mecab-jumandic-7.0-20130310.tar.gz
    patch -p0 < ../mecab-jumandic-7.0-20130310.patch
    mkdir KWDLC
    tar xzf ../KWDLC-master.tar.gz -C KWDLC --strip-components=1
    ./configure CXXFLAGS='-O3 -DNDEBUG'
    make -j2
    make model-benchmark
  )
  tar xzf mecab-ipadic-2.7.0-20070801.tar.gz
  mkdir -p mecab-bench/dic
  cd mecab-bench
  tar xzf ../mecab_0.996.orig.tar.gz
  (
    cd mecab-0.996
    ./configure --disable-shared --enable-static --enable-utf8-only CXXFLAGS='-O3 -DNDEBUG -std=gnu++11'
    make -j2
  )
  ipa=../mecab-ipadic-2.7.0-20070801
  mecab-0.996/src/mecab-dict-index -d "$ipa" -o dic -f EUC-JP -t UTF-8
  cp "$ipa/dicrc" dic/
)
bench/jagger.sh --all > build/cli-mixed.json
bench/jagger.sh --all --kwdlc > build/cli-kwdlc.json
bench/jagger.sh --all --gold > build/cli-accuracy.json
```

Jagger だけなら `--all` を外す。単体の別コマンドは `bench/jagger.sh build/hayate -m exact -w` のように渡せる。`--gold` に渡す単体コマンドは分かち書きを1文1行で返す必要がある。パスは `JAGGER_ROOT`、`MECAB_BIN`、`MECAB_DIC` で変更可能。CPU 2 が割当範囲にないときは `JAGGER_CPU`、試行数には `JAGGER_ROUNDS` を設定する。

文献上の評価は [競合比較](competition.md) を参照。KWDLC の出典は萩行正嗣・河原大輔・黒橋禎夫「[多様な文書の書き始めに対する意味関係タグ付きコーパスの構築とその分析](https://doi.org/10.5715/jnlp.21.213)」、Jagger は Naoki Yoshinaga, [Back to Patterns](https://aclanthology.org/2023.acl-short.2/), ACL 2023。
