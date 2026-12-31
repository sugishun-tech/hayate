#!/bin/sh
set -eu
model=${1:?specify an HPLEX002 file}
dest=$(mktemp -d)
trap 'rm -rf "$dest"' EXIT
for kind in scalar auto; do
    opts=
    if [ "$kind" = scalar ]; then opts=-DHP_SCALAR; fi
    ${CC:-cc} -std=c17 -O3 -Wall -Wextra -Wpedantic ${CFLAGS:-} $opts -UNDEBUG \
        precision/precision.c precision/check.c -o "$dest/$kind"
    "$dest/$kind" "$model" >"$dest/$kind.out"
done
cmp "$dest/auto.out" "$dest/scalar.out"
python3 - "$model" "$dest" <<'PY'
from pathlib import Path
import struct
import subprocess
import sys
model=Path(sys.argv[1]).read_bytes()
work=Path(sys.argv[2])
bad=work/'broken.hpb'
for which in ['magic','features','profile','tail','truncated','header']:
    b=bytearray(model)
    if which=='tail': b[-4:]=b'\xff'*4
    elif which=='features': struct.pack_into('<I',b,8,3)
    elif which=='profile': struct.pack_into('<I',b,12,2)
    elif which=='magic': b[0]^=1
    elif which=='truncated': b.pop()
    else: b=b[:64]
    bad.write_bytes(b)
    p=subprocess.run([str(work/'auto'),str(bad)],stdout=subprocess.DEVNULL)
    if p.returncode!=1: sys.exit('malformed model check failed: '+which)
print('HP: signed margins, scalar/vector equality, block halos, six malformed inputs OK')
PY
