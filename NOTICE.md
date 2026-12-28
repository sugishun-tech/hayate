# 外部データと配布条件

## 同梱

[Debian の mecab-ipadic 2.7.0-20070801+main](https://deb.debian.org/debian/pool/main/m/mecab-ipadic/mecab-ipadic_2.7.0-20070801+main.orig.tar.gz) から辞書の CSV、matrix.def、unk.def、char.def と COPYING をそのまま抽出。配布元アーカイブの SHA-256 は `b62f527d881c504576baed9c6ef6561554658b175ce6ae0096a60307e49e3523`。char.def は比較・参照用で、分類処理は本体で独自実装した。エンジンのコードや既存の辞書コンパイラは同梱していない。

Copyright 2000, 2001, 2002, 2003 Nara Institute of Science and Technology. All Rights Reserved.

IPADIC とその加工物には [原文の条件および無保証条項](vendor/ipadic/COPYING) が適用される。再配布の際はこの原文を添付すること。末尾の非 ASCII 文字を含め原物のバイトを維持した。Debian パッケージには /usr/share/doc/hayate/IPADIC-COPYING として収録。独自の mini 辞書だけを用いるビルドは IPADIC を読み込まない。

## 学習済みファイル

`models/refine.bin`、`models/balanced.bin`、`models/tags.bin` には [mecab-jumandic 7.0-20130310](https://distfiles.macports.org/mecab/mecab-jumandic-7.0-20130310.tar.gz) 由来の変換辞書、語彙または辞書情報を含む。Copyright (c) 2005 University of Tokyo. All rights reserved. [配布条件と免責条項の全文](tags/JUMAN-COPYING)を添付した。Debian パッケージでは /usr/share/doc/hayate/JUMAN-COPYING に配置。辞書の補正に使用したパッチ・変換方法は [取得手順](docs/jagger.md) を参照。

境界分類とタグの推定には [京都大学ウェブ文書リードコーパス KWDLC](https://github.com/ku-nlp/KWDLC/tree/c6ae49d29eca4e1134c6676d682adf5ed6a25f5a) の訓練部分を使用。タグ用の表層は辞書と生成した数詞から採り、訓練例による属性選択・決定木と量子化した境界スコアを収録した。コーパスの文書、文ごとの注釈、文をキーとした出力表、Jagger のソース、実行ファイル、パターン表は収録していない。配布元は自然言語処理研究への貢献を目的とし、ウェブ文書の権利者から個別に許可を取得していないこと、権利者からの要請に応じて差し替えることを明記している。再学習には配布元の注意事項と更新状況を確認すること。プロジェクトの LICENSE が外部資料の権利まで付与するものではない。

## 計測時のみ使用

次の外部コーパスの原文と競合のモデル・バイナリは含めない。再計測には利用者が各配布条件を確認し、ローカルに用意する。

- [日本語版 Wikipedia「ネコ」](https://ja.wikipedia.org/w/index.php?title=ネコ&oldid=112209559)。記事の執筆者は[履歴](https://ja.wikipedia.org/w/index.php?title=ネコ&action=history)を参照。HTML の本文段落のみ抽出して計時。[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) 等の表示は原サイトを参照。HTML は同じ版でも再生成で変わり得る。原文と抽出後のハッシュは results/native.json に保存。
- [ロンウイット配布の livedoor ニュースコーパス](https://www.rondhuit.com/download.html) の ldcc-20140209.tar.gz。各媒体の LICENSE.txt と配布元 README を参照。記事の冒頭 URL と日付を除き、見出しと本文を使用。
- MeCab、Jagger、mecab-python3 は比較専用。開発時に取得した。解析、ビルド、同梱テストはネットワーク不要。
