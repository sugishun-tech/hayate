# hayate

Linux 向けの日本語形態素解析器。リポジトリのルートで実行する。

```sh
make -j2
printf '%s\n' '東京で働いた。' | build/hayate -m practical
printf '%s\n' 'Ｃ＋＋の求人、時給1,500円。' | build/hayate -m practical -w
```

```sh
PYTHONPATH=python python3 - <<'PY'
from hayate import Analyzer

with Analyzer(mode="practical") as a:
    print(a.analyze("東京で働いた。"))
    print(a.wakati("Ｃ＋＋の求人、時給1,500円。"))
PY
```

[使い方・辞書・API](docs/usage.md) ・ [practical の仕様と評価](docs/practical.md) ・ [既存モードの比較](docs/benchmark.md)
