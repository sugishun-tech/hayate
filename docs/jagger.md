# 比較に使う外部データと実行ファイルの準備

## 再現手順

比較を行う場合だけ以下の外部資料が必要になる。通常の hayate の解析・テスト・インストールに競合実装は不要。比較スクリプトは外部通信を行わない。Jagger、MeCab、それらの実行ファイル、jumandic、KWDLC の原文・注釈・生成モデルは配布物から除いた。KWDLC は自然言語処理研究向けの公開で、収録ウェブ文の権利に関する配布元の注意事項がある。自己の用途に応じて提供元の条件を確認すること。

1. [Jagger 配布ページ](https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/) の [2026-12-03 版](https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/jagger-2026-12-03.tar.gz) と [辞書訂正パッチ](https://www.tkl.iis.u-tokyo.ac.jp/~ynaga/jagger/mecab-jumandic-7.0-20130310.patch) を使う。
2. [KWDLC](https://github.com/ku-nlp/KWDLC/tree/c6ae49d29eca4e1134c6676d682adf5ed6a25f5a) は上記コミットのフォルダを KWDLC として置く。[上記コミットの tar.gz](https://codeload.github.com/ku-nlp/KWDLC/tar.gz/c6ae49d29eca4e1134c6676d682adf5ed6a25f5a) を KWDLC-master.tar.gz として保存した。最新版で更新や削除がある場合は提供元の指示に従い、データが変わった分は再測定する。
3. [jumandic](https://distfiles.macports.org/mecab/mecab-jumandic-7.0-20130310.tar.gz)、[IPADIC](https://distfiles.macports.org/mecab/mecab-ipadic-2.7.0-20070801.tar.gz)、[MeCab 0.996](https://deb.debian.org/debian/pool/main/m/mecab/mecab_0.996.orig.tar.gz) を用意する。比較用の MeCab には dicrc を含む配布元の IPADIC が必要。使用した CSV、matrix.def、unk.def、char.def が同梱版と同じバイト列であることを確認した。

入力の SHA-256 を記す。GitHub が再梱包した場合はコミット ID と展開内容、生成された test と test.JAG のハッシュも照合できる。

```text
ca0c0ad363e92074b993d4dd90aad19ecb20e42aaef0a5754e0357b56eb47298  jagger-2026-12-03.tar.gz
eaf216758edee9a159bc3d02507007318686b9537943268c4565cc1f9ef07f15  mecab-jumandic-7.0-20130310.tar.gz
ec257e4b908142825272b328e515a537348ee14bc6c9808bd3c8eb990aa964ee  mecab-jumandic-7.0-20130310.patch
0aec50c1ae4e01258567cdd5edbc794e9885cd776603b05d7da5462dcda6b81f  KWDLC-master.tar.gz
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
```

続いて[計測ガイド](../bench/race/README.md)に従い、MeCab 用 JUMAN 辞書を別に作る。各解析器の速度と精度は[実測結果](benchmark.md)を参照。

文献上の評価は [競合比較](competition.md) を参照。KWDLC の出典は萩行正嗣・河原大輔・黒橋禎夫「[多様な文書の書き始めに対する意味関係タグ付きコーパスの構築とその分析](https://doi.org/10.5715/jnlp.21.213)」、Jagger は Naoki Yoshinaga, [Back to Patterns](https://aclanthology.org/2023.acl-short.2/), ACL 2023。
