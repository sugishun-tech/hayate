# hayate

リポジトリのルートで実行する。

```sh
make -j2
printf '%s\n' '東京で働いた。' | build/hayate
printf '%s\n' 'すもももももももものうち' | build/hayate -w
# すもも も もも も もも の うち
```

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer

with Analyzer() as a:
    print(a.analyze("東京で働いた。"))
    print(a.wakati("Ｃ＋＋の求人、時給1,500円。"))
PY
```

[利用ガイド](docs/usage.md) ・ [辞書・学習・Java 版への移植](docs/customization.md) ・ [解析器の比較](docs/comparison.md) ・ [精度と速度](docs/benchmark.md)
