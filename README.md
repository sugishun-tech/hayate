# hayate

Linux 向けの日本語形態素解析器。リポジトリのルートで実行する。

```sh
make -j2
printf '%s\n' '東京で働いた。' | build/hayate -m balanced
printf '%s\n' '東京で働いた。' | build/hayate -m balanced -w
```

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer

with Analyzer() as a:
    print(a.analyze("東京で働いた。", mode="balanced"))
    print(a.wakati("求人を探す", mode="balanced"))
PY
```

[使い方・辞書・API](docs/usage.md) ・ [速度と精度](docs/benchmark.md)
