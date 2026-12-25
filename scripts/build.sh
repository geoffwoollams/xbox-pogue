#!/bin/bash
# Build dist/xbox-pogue (x86_64) and dist/xbox-pogue-aarch64 (ARM64) in containers (docker/), so they run on glibc 2.35 and later.
# The source is all here (upstream.txt): only the containers' own packages are downloaded, once.
# usage: scripts/build.sh [--fast] [x86_64] [aarch64]    both, unless one is named
#   --fast leaves out link-time optimisation, for trying a change
# JOBS=N changes how many files are compiled at once (6).
# ARM64_IMAGE=NAME takes a container image that is there already, with what docker/arm64/Dockerfile has, for the ARM64 one.
set -euo pipefail
cd "$(dirname "$0")/.."
lto=ON kind=release
if [ "${1:-}" = --fast ]; then lto=OFF kind=fast; shift; fi
[ $# -gt 0 ] || set -- x86_64 aarch64
for arch; do [[ $arch =~ ^(x86_64|aarch64)$ ]] || { echo "no such architecture: $arch" >&2; exit 2; }; done
version=$(cat VERSION 2>/dev/null || git describe --tags --always --dirty 2>/dev/null || echo dev)
for each in xbased SDL3; do [ -d build/$each ] || scripts/prepare.sh $each; done
[ "$*" = aarch64 ] && [ -n "${ARM64_IMAGE:-}" ] || docker build -q -t xbox-pogue-build docker >/dev/null
mkdir -p dist build/cargo
printf '[source.crates-io]\nreplace-with = "upstream"\n[source.upstream]\ndirectory = "%s"\n' "$PWD/upstream/crates" > build/cargo/config.toml
for arch; do
    out=build/$kind image=xbox-pogue-build program=dist/xbox-pogue overlay= more=
    if [ "$arch" = aarch64 ]; then
        out=build/$kind-aarch64 program=dist/xbox-pogue-aarch64 image=${ARM64_IMAGE:-xbox-pogue-build-arm64}
        [ -n "${ARM64_IMAGE:-}" ] || docker build -q -t $image docker/arm64 >/dev/null
        overlay="nice cargo build --locked --release --lib --target aarch64-unknown-linux-gnu --manifest-path upstream/pogue-overlay/core/Cargo.toml --target-dir $PWD/$out/cargo"
        more="-DCMAKE_TOOLCHAIN_FILE=$PWD/docker/arm64/toolchain.cmake -DPOGUE_OVERLAY_LIBRARY=$PWD/$out/cargo/aarch64-unknown-linux-gnu/release/libpogue_overlay.a"
    fi
    mkdir -p $out
    docker run --rm --init --network none -u "$(id -u):$(id -g)" -e HOME=/tmp -e CARGO_HOME="$PWD/build/cargo" -e CARGO_NET_OFFLINE=true -e RUSTFLAGS="--remap-path-prefix=$PWD/=" -e CARGO_BUILD_JOBS="${JOBS:-6}" \
        -v "$PWD:$PWD" -v "$PWD/upstream:$PWD/upstream:ro" -w "$PWD" "$image" bash -euo pipefail -c "
        export PATH=/opt/cargo/bin:\$PATH
        $overlay
        cmake -S src -B $out -G Ninja -DCMAKE_BUILD_TYPE=Release -DLTO=$lto $more \
            -DCMAKE_C_FLAGS=-ffile-prefix-map=$PWD/= -DCMAKE_CXX_FLAGS=-ffile-prefix-map=$PWD/= \
            -DXBASED=$PWD/build/xbased -DDEPS=$PWD/upstream/deps -DSDL3_FOLDER=$PWD/build/SDL3 -DPOGUE_OVERLAY=$PWD/upstream/pogue-overlay \
            -DXBOX_POGUE_VERSION=$version > $out/cmake.log 2>&1 || { tail -40 $out/cmake.log; exit 1; }
        nice ninja -j ${JOBS:-6} -C $out xbox-pogue
        llvm-strip-21 -o $program $out/xbox-pogue"
    ls -l $program
done
# the patches xbased's own authors made, under its licence
rm -rf dist/mods
for mod in build/xbased/mods/*/*/mod.txt; do
    grep -qE '^author: (xbased|crazyriddler .*xbased port)$' "$mod" || continue
    to=dist/${mod#build/xbased/}; mkdir -p "$(dirname "$to")"; cp "$mod" "$to"
done
# and ours
cp -r mods dist/
