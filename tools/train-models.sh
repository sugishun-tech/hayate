#!/bin/sh
# Rebuild in a separate directory, never overwrite a mapped model.
set -eu
D=${1:?directory containing dict, train.JAG and dev.JAG}
W=build/retrained
export PYTHONDONTWRITEBYTECODE=1 PYTHONHASHSEED=0
for f in dict train.JAG dev.JAG; do test -s "$D/$f" || { echo "missing $D/$f" >&2; exit 1; }; done
mkdir -p "$W"
sha256sum "$D/dict" "$D/train.JAG" "$D/dev.JAG"
python3 precision/train.py "$D" --work "$W/refine" -o "$W/refine.bin"
python3 tags/train.py "$D/dict" "$D/train.JAG" "$W/tags.bin"
(cd "$W" && sha256sum refine.bin tags.bin > SHA256SUMS && sha256sum -c SHA256SUMS)
