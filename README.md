# hayate

日本語の形態素解析器。64ビットのリトルエンディアン Linux で、C17 コンパイラと GNU make を使う。モデルは `juman`（既定）、`ipadic`、`unidic` の3種類を同梱。

```sh
git clone https://github.com/sugishun-tech/hayate.git
cd hayate
make -j2
printf '%s\n' '東京で働いた。' | build/hayate
printf '%s\n' 'すもももももももものうち' | build/hayate -w
# すもも も もも も もも の うち
printf '%s\n' '東京で働いた。' | build/hayate --model unidic -w
```

UTF-8 で1行1文。通常は形態素の7列 TSV と文末の `EOS`、`-w` では分かち書きを出力する。

Python 3.9 以上ではビルド後に次を実行する。

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer
with Analyzer(model="juman") as a:
    print(a.analyze("東京で働いた。"))
    print(a.wakati("Ｃ＋＋の求人、時給1,500円。"))
PY
```

[モデルの選択](docs/usage.md#モデルの選択) ・ [CLI・Python・C API](docs/usage.md) ・ [辞書・学習・Java 版への移植](docs/customization.md) ・ [性能と比較](docs/benchmark.md)
