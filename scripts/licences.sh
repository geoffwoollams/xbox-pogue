#!/bin/bash
# Print the licences of everything linked into xbox-pogue or built into it: a release's THIRD-PARTY.
# usage: scripts/licences.sh <tag> [aarch64]    after scripts/build.sh, of the x86_64 program or the ARM64 one
# Fails if one is missing. Adding a library: its name, and its licences' files under upstream/, go in the list.
set -euo pipefail
cd "$(dirname "$0")/.."
build=build/release${2:+-$2}
show() { printf '\n======== %s\n\n' "$1"; cat; }

echo "What is in xbox-pogue besides its own code, and the licences it comes under.

xbox-pogue is under the GPL 3.0 or later (LICENSE), as xbased is, which it is made from. Its own
work has an attribution that must be kept (NOTICE). The complete source of this
program is xbox-pogue-$1-source.tar.xz in the same release: its own, xbased's, and that of all the libraries below, with
the scripts that build it.

The first text is xbased's own list of what in it came from elsewhere. Some of what it names isn't in xbox-pogue: the
filter in vp/svf.h (xbox-pogue has one of its own), the shaders in shaders/, librashader, libslirp, gdox, libusb, libsmb2, and what
is only for Windows or Android.

The small x86 routines that cheat files call (native/core/xcheat_toys.h) are XBMC4Xbox's, GPL 2.0 or later: Team XBMC, and
Team Xored, who gave it the loader. The patches in mods/ are by xbased's authors, under its licence, except mods/4D530004/system-link, which is xbox-pogue's."
show "xbased: LICENSE" < upstream/xbased/LICENSE
while read -r name files; do
    for f in $files; do show "$name: ${f##*/}" < "upstream/$f"; done
done <<'LIST'
xbased xbased/licenses/LGPL-2.1.txt xbased/licenses/GPL-2.0.txt xbased/licenses/adpcm-xq.license.txt xbased/licenses/amd-fsr1.license.txt
glslang deps/glslang/LICENSE.txt
libchdr deps/libchdr/LICENSE.txt xbased/licenses/LZMA-SDK.license.txt xbased/licenses/zstd.license.txt
pogue-overlay pogue-overlay/NOTICE pogue-overlay/COPYING.LIB pogue-overlay/THIRD-PARTY.md
root deps/root/subprojects/nv2a_vsh_cpu/LICENSE
spirv_reflect deps/spirv_reflect/LICENSE
volk deps/volk/LICENSE.md
Vulkan-Headers deps/Vulkan-Headers/LICENSE.md deps/Vulkan-Headers/LICENSES/MIT.txt deps/Vulkan-Headers/LICENSES/Apache-2.0.txt
xxhash deps/xxhash/LICENSE
zydis deps/zydis/LICENSE deps/zydis/dependencies/zycore/LICENSE
LIST
scripts/sdl-licences.sh upstream/deps/SDL3
# (one container for both of what is asked of it)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
docker run --rm --init --network none -u "$(id -u):$(id -g)" -v "$PWD:$PWD:ro" -v "$work:/work" -w "$PWD/$build" xbox-pogue-build \
    sh -c 'cat /usr/share/doc/libstdc++-*-dev/copyright > /work/libstdc++ && ninja -t deps > /work/deps'
show "libstdc++: copyright" < "$work/libstdc++"

# everything that went into the build is either listed above or known not to need it
known=' xbased pogue-overlay SDL3 '
used=$(grep -oP "$PWD/(build|upstream)/(deps/)?\K[^/ ]+(?=/)" "$work/deps" | grep -vxE "release(-aarch64)?" | sort -u)
[ -n "$used" ] || { echo "no build to check against" >&2; exit 1; }
for d in $used; do
    [[ $known == *" $d "* ]] || grep -q "^$d " scripts/licences.sh || { echo "no licence listed for $d" >&2; exit 1; }
done
# pogue-overlay has the crates' licences
for c in upstream/crates/*/; do
    c=$(basename "$c")
    grep -qF "| ${c%-*} | ${c##*-} |" upstream/pogue-overlay/THIRD-PARTY.md || { echo "no licence listed for the crate $c" >&2; exit 1; }
done
