# 0.2.0 の動作検証

> 旧版の記録。以下のコマンドや設計は [0.4.0 以前](https://github.com/sugishun-tech/hayate/tree/0.4.0) のもの。現行版は[利用ガイド](../usage.md)と[ベンチマーク](../benchmark.md)を参照。

Debian 13 amd64、GCC 14.2.0。作業ディレクトリは展開後の hayate。ビルドと以下の回帰テストはオフラインで実行できる。Jagger 本体や KWDLC は比較と再学習にだけ使う。

```sh
make -j2 test
make models-check
PYTHONPATH=python python3 -B tests/compare_examples.py > build/examples.json
cmp build/examples.json results/0.2.0/examples.json
make sanitize
make tsan
make memcheck
```

- [通常版テスト](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/test.log) では、3方式に対して無作為入力1万件とスカラー固定2千件を検査した。65,539文字の長文、空白、埋め込み NUL、補助平面、過長列、サロゲート、出力容量の不足、境界分類の独立計算、整形済みタグ、タグ有無の分割一致、並列バッチ、ストリームの分割位置を含む。従来の厳密経路は小辞書2種と全列挙882入力で照合した。
- [モデル検査](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/models.log) で SHA-256、辞書の不正参照や循環、サイズ不一致、長文のブロック境界、スカラー版との一致を検査した。[再学習ログ](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/rebuild.log) 最後の4件が [配布ファイル](https://github.com/sugishun-tech/hayate/blob/0.4.0/models/SHA256SUMS) と一致した。訓練ループの小数表示は量子化前も含むため、配布版の指標には [CLI での評価](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/race.md) を使う。
- [AddressSanitizer・UndefinedBehaviorSanitizer](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/asan.log) と [ThreadSanitizer](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/tsan.log) は別のビルドで完走。前者は新方式で2万件、後者は5千件。検証環境のトレース制約で LeakSanitizer を動かせないため、今回の ASan は `make sanitize ASAN_OPTIONS=detect_leaks=0:halt_on_error=1` で実行した。
- リークは別途 [Valgrind 3.24.0](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/val.log) の Memcheck で確認した。学習型全3方式を含む `build/learned-test 100` の11,052回の確保をすべて解放し、終了時0 byte、エラー0件。実行環境向けにデバッグシンボルの場所を指定した。ほかの全プログラムでリークがないことを示す検査ではない。
- [Debian パッケージ検査](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/package.log) は `dpkg-deb -R` で新しいディレクトリに展開して実施した。制御情報、全ファイルの MD5、4モデルの SHA-256、辞書の配布条件、圧縮済み変更履歴を確認した。展開先を環境変数で指定し、求人24文の4方式×2出力形式をソースビルドとバイト照合。システムの Python からも展開先の共有ライブラリとモジュールでバッチを試した。検証機へのシステムインストールは行っていない。

## C API の実測

自作9分野270行の改行を除いた入力で測定。初期化時間を分け、ウォームアップ後に計2 MB 以上の入力を7回処理した。分割だけのときは区間の長さ、タグ付きでは5属性の長さと未知フラグも読み、チェックサムに加える。分割しながら直接書き出す CLI の `-w` と異なり、C API では区間配列を返す。出力の整形、標準入力の読み取り、Python オブジェクトの構築は速度に含めていない。[測定値](https://github.com/sugishun-tech/hayate/blob/0.4.0/results/0.2.0/native.json) は Jagger との CLI 比較と別に読むこと。

| 方式 | MB/s 中央値 | 1行 p50 µs | p95 µs | p99 µs | 最大 RSS KiB |
|---|---:|---:|---:|---:|---:|
| swift-segment | 262.00 | 0.260 | 0.527 | 0.594 | 11,904 |
| swift | 46.12 | 1.303 | 2.588 | 3.211 | 39,664 |
| balanced-segment | 93.41 | 0.558 | 1.140 | 1.392 | 26,424 |
| balanced | 33.16 | 1.840 | 3.785 | 69.654 | 62,832 |
| refine-segment | 52.30 | 1.077 | 2.242 | 2.693 | 11,904 |
| refine | 23.21 | 2.491 | 4.874 | 6.925 | 43,780 |

balanced の p99 はこの試行で特に大きい。仮想環境とモデル参照のどちらに起因するかは特定できていない。RSS はプロセスの最大値であり、ファイルサイズや専有メモリ量とは異なる。短文の時間には時計を読む費用も入る。

```sh
make build/speed
python3 -B bench/race/native.py --cpu 2 > build/native-02.json
```

### 残るボトルネック

分割のみからタグ付きに移ると、swift の C API は 262.00 から 46.12 MB/s に落ちる。タグ付き出力の速度を伸ばすには、分割の高速化だけでは不足する。表層の照合、決定木、属性文字列へのアクセス、出力整形を個別に測る必要がある。とくに分割だけの最速設定をそのままタグ付きの解析速度として宣伝できない。

[学習型の設計](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/learned.md) ・ [Jagger 比較](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/race.md) ・ [初版の理論上限と前提](https://github.com/sugishun-tech/hayate/blob/0.4.0/docs/limits.md)
