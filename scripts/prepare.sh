#!/bin/bash
# Lay a copy of upstream/xbased into build/xbased, with patches/ over it, and one of upstream/deps/SDL3 into build/SDL3 with
# patches/sdl/. Changes made in build/xbased that scripts/save-patches.sh hasn't saved are lost, and any made in build/SDL3.
# scripts/build.sh does this if there is no copy yet.
# usage: scripts/prepare.sh [xbased|SDL3]    both, unless one is named
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
new=
trap 'rm -rf "${new:?}"' EXIT
lay() { # FROM TO PATCH...
    new=$(mktemp -d "$PWD/build/laid.XXXXXX")
    cp -r "$1/." "$new/"
    for p in "${@:3}"; do
        echo "== $p"
        # (as in a folder of its own: git apply passes over files outside the repository it is in without a word)
        GIT_CEILING_DIRECTORIES=$PWD/build git -C "$new" apply --whitespace=nowarn "$PWD/$p"
    done
    # only files that changed, so that what is built from the others stays
    rsync -rlEc --delete "$new/" "$2/"
    rm -rf "${new:?}"
}
[ "${1:-}" = SDL3 ] || lay upstream/xbased build/xbased patches/*.patch
[ "${1:-}" = xbased ] || lay upstream/deps/SDL3 build/SDL3 patches/sdl/*.patch
