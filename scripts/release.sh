#!/bin/bash
# Build what an xbox-pogue release publishes into dist/<tag>/, and write downloads_xbox.txt for it.
# usage: scripts/release.sh [--no-arm64] <tag>    on a clean checkout, tagged <tag>. ARM64_ROOT as for tests/aarch64.sh
# Then publish dist/<tag>/* as the GitHub release <tag> and commit downloads_xbox.txt.
set -euo pipefail
cd "$(dirname "$0")/.."
arm64=1; [ "${1:-}" != --no-arm64 ] || { arm64=; shift; }
arches="x86_64${arm64:+ aarch64}"
tag=$1 out=dist/$1
[ "$(git describe --tags --always --dirty)" = "$tag" ] || { echo "not a clean checkout of $tag" >&2; exit 1; }
[ -x upstream/pogue-overlay/update/release_deltas.py ] || { echo "upstream/pogue-overlay is too old: it has no update/release_deltas.py" >&2; exit 1; }
upstream/pogue-overlay/update/release_deltas.py --check || exit 1
scripts/prepare.sh
scripts/build.sh $arches
# for resolving crash reports later
scripts/keep-unstripped.sh "$tag" build/release/xbox-pogue=xbox-pogue=dist/xbox-pogue \
    ${arm64:+build/release-aarch64/xbox-pogue=aarch64/xbox-pogue=dist/xbox-pogue-aarch64}
tests/run.sh
[ -z "$arm64" ] || tests/aarch64.sh
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
mkdir -p "$out" "$work/xbox-pogue" "$work/source"
pack() { # <folder> <archive>
    tar -C "$1" --owner=0 --group=0 --mtime=@0 --sort=name -cJf "$2" .
}
cp -r dist/xbox-pogue dist/mods LICENSE NOTICE "$work/xbox-pogue/"
scripts/licences.sh "$tag" > "$work/xbox-pogue/THIRD-PARTY"
pack "$work/xbox-pogue" "$out/xbox-pogue-x86_64.tar.xz"
if [ -n "$arm64" ]; then
    cp dist/xbox-pogue-aarch64 "$work/xbox-pogue/xbox-pogue"
    scripts/licences.sh "$tag" aarch64 > "$work/xbox-pogue/THIRD-PARTY"
    pack "$work/xbox-pogue" "$out/xbox-pogue-aarch64.tar.xz"
fi
# The source as it was built, all of it: the repository has everything but the container's packages
git archive --prefix="xbox-pogue-$tag/" "$tag" | tar -C "$work/source" -xf -
echo "$tag" > "$work/source/xbox-pogue-$tag/VERSION"
pack "$work/source" "$out/xbox-pogue-source.tar.xz"
{
    sed -n '1,/^# ---- entries/p' downloads_xbox.txt
    echo
    for each in runtime:x86_64 ${arm64:+runtime/arm64:aarch64}; do
        file=xbox-pogue-${each#*:}.tar.xz
        echo "${each%:*} $tag $(sha256sum "$out/$file" | cut -d' ' -f1) 0 https://github.com/geoffwoollams/xbox-pogue/releases/download/$tag/$file"
    done
} > "$work/list"
# the deltas from the release before, SHA256SUMS, and the list's lines about what is in each .xz
upstream/pogue-overlay/update/release_deltas.py xbox-pogue "$tag" "$out" xbox-pogue-x86_64.tar.xz ${arm64:+xbox-pogue-aarch64.tar.xz} --list "$work/list"
cp "$work/list" downloads_xbox.txt
ls -l "$out"
