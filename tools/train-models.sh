#!/bin/sh
# Rebuild in a separate directory, never overwrite a mapped model.
set -eu
D=${1:?directory containing dict, train.JAG and dev.JAG}
W=build/retrained
export PYTHONDONTWRITEBYTECODE=1 PYTHONHASHSEED=0
for f in dict train.JAG dev.JAG; do test -s "$D/$f" || { echo "missing $D/$f" >&2; exit 1; }; done
mkdir -p "$W"
sha256sum "$D/dict" "$D/train.JAG" "$D/dev.JAG"
${CC:-cc} -O3 -std=c17 -Wall -Wextra swift/learn.c -lm -o "$W/learn"
python3 swift/train.py "$D" > "$W/gaps"
"$W/learn" "$W/swift.bin" 10 2 120 < "$W/gaps"
python3 -m balanced.lexicon "$D/dict" > "$W/rawlex"
${CC:-cc} -O3 -std=c17 -Wall -Wextra balanced/learn.c -lm -o "$W/fit-balanced"
"$W/fit-balanced" "$W/balanced.bin" 15 "$W/rawlex" 120 < "$W/gaps"
python3 precision/train.py "$D" --work "$W/refine" -o "$W/refine.bin"
python3 tags/train.py "$D/dict" "$D/train.JAG" "$W/tags.bin"
sha256sum "$W"/*.bin
