#!/bin/bash
# Build what a ps3-pogue release publishes into dist/<tag>/, and write downloads_ps3.txt for it.
# usage: scripts/release.sh [--no-arm64] <tag>    on a clean checkout, tagged <tag>
# Then publish dist/<tag>/* as the GitHub release <tag> and commit downloads_ps3.txt.
set -euo pipefail
cd "$(dirname "$0")/.."
arm64=1; [ "${1:-}" != --no-arm64 ] || { arm64=; shift; }
arches="x86_64${arm64:+ aarch64}"
tag=$1 out=dist/$1
[ "$(git describe --tags --always --dirty)" = "$tag" ] || { echo "not a clean checkout of $tag" >&2; exit 1; }
[ -x upstream/pogue-overlay/update/release_deltas.py ] || { echo "upstream/pogue-overlay is too old: it has no update/release_deltas.py" >&2; exit 1; }
upstream/pogue-overlay/update/release_deltas.py --check || exit 1
scripts/build.sh $arches
# for resolving crash reports later
scripts/keep-unstripped.sh "$tag" build/cmake/bin/ps3-pogue=ps3-pogue=dist/ps3-pogue/ps3-pogue \
    ${arm64:+build/cmake-aarch64/bin/ps3-pogue=aarch64/ps3-pogue=dist/ps3-pogue-aarch64/ps3-pogue}
scripts/ffmpeg-source.sh
scripts/libraries-source.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"
pack() { tar --owner=0 --group=0 --mtime=@0 --sort=name -cJf "$@"; }
# the source as it is built here, with FFmpeg ready-made and as source. That of the libraries from the containers is a file of its own, since it is large
git ls-files > "$work/files"
find build/ffmpeg-*.zip build/ffmpeg-source -type f >> "$work/files"
pack "$out/ps3-pogue-source.tar.xz" --transform "s#^#ps3-pogue-$tag/#" -T "$work/files"
tar --owner=0 --group=0 --mtime=@0 --sort=name -cf "$out/ps3-pogue-libraries-source.tar" --transform "s#^build/libraries-source#ps3-pogue-$tag-libraries#" build/libraries-source
one() { # ARCHITECTURE FOLDER BUILD
    cp -r "$2" "$work/$1"
    cp LICENSE NOTICE "$work/$1/"
    scripts/licences.sh "$tag" "$3" > "$work/$1/THIRD-PARTY"
    pack "$out/ps3-pogue-$1.tar.xz" -C "$work/$1" .
}
one x86_64 dist/ps3-pogue build/cmake
[ -z "$arm64" ] || one aarch64 dist/ps3-pogue-aarch64 build/cmake-aarch64
line() { echo "$1 $tag $(sha256sum "$out/$2" | cut -d' ' -f1) 0 https://github.com/geoffwoollams/ps3-pogue/releases/download/$tag/$2"; }
{
    sed -n '1,/^# ---- entries/p' downloads_ps3.txt
    echo
    line runtime ps3-pogue-x86_64.tar.xz
    [ -z "$arm64" ] || line runtime/arm64 ps3-pogue-aarch64.tar.xz
    grep '^firmware ' downloads_ps3.txt
} > "$work/list"
# the deltas from the release before, SHA256SUMS, and the list's lines about what is in each .xz
upstream/pogue-overlay/update/release_deltas.py ps3-pogue "$tag" "$out" ps3-pogue-x86_64.tar.xz ${arm64:+ps3-pogue-aarch64.tar.xz} --list "$work/list"
cp "$work/list" downloads_ps3.txt
ls -l "$out"
