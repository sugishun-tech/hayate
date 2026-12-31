#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
version=$(sed -n 's/^#define HY_VERSION "\([0-9.]*\)"$/\1/p' include/hayate.h)
test -n "$version"
arch=$(dpkg --print-architecture)
multi=$(dpkg-architecture -qDEB_HOST_MULTIARCH)
stage=$(mktemp -d build/deb.XXXXXX)
trap 'rm -rf "$stage"' EXIT
doc=$stage/usr/share/doc/hayate
share=$stage/usr/share/hayate
mkdir -p "$stage/DEBIAN" "$stage/usr/bin" "$stage/usr/include" "$stage/usr/lib/$multi" \
    "$stage/usr/lib/python3/dist-packages" "$doc" "$share"
install -m755 build/hayate-system "$stage/usr/bin/hayate"
install -m755 tools/hayate-dict "$stage/usr/bin/hayate-dict"
install -m644 build/libhayate.so "$stage/usr/lib/$multi/"
install -m644 include/hayate.h "$stage/usr/include/"
install -m644 python/hayate.py "$stage/usr/lib/python3/dist-packages/"
mkdir -p "$share/models"
install -m644 models/refine.bin models/tags.bin "$share/models/"
install -m644 tags/JUMAN-COPYING "$doc/"
install -m644 models/SHA256SUMS "$doc/model-sha256sums"
for name in ipadic unidic; do
    mkdir -p "$share/models/$name"
    install -m644 "models/$name/refine.bin" "models/$name/tags.bin" "$share/models/$name/"
    sed "s|  |  models/$name/|" "models/$name/SHA256SUMS" >>"$doc/model-sha256sums"
done
mkdir -p "$doc/licenses/extra"
install -m644 licenses/extra/* "$doc/licenses/extra/"
install -m644 LICENSE "$doc/copyright"
install -m644 README.md NOTICE.md "$doc/"
mkdir -p "$doc/docs"
install -m644 docs/*.md "$doc/docs/"
gzip -n -9 -c CHANGELOG.md >"$doc/changelog.gz"
cat > "$stage/DEBIAN/control" <<CONTROL
Package: hayate
Version: $version
Architecture: $arch
Section: text
Priority: optional
Maintainer: Hayate contributors <hayate@example.invalid>
Depends: libc6 (>= 2.34), python3 (>= 3.9)
Installed-Size: $(du -sk "$stage/usr" | cut -f1)
Description: Offline Japanese morphological analyzer
 C17 analyzer, Python bindings, CLI, dictionary compiler and trained models.
CONTROL
( cd "$stage"; find usr -type f -print0 | LC_ALL=C sort -z | xargs -0 md5sum > DEBIAN/md5sums )
chmod 755 "$stage"
dpkg-deb --root-owner-group -Zxz -z3 --threads-max=2 --build "$stage" "build/hayate_${version}_${arch}.deb"
