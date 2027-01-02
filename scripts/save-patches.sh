#!/bin/bash
# Write the changes made in build/xbased back to patches/ (scripts/prepare.sh throws them away otherwise).
set -euo pipefail
cd "$(dirname "$0")/.."
# upstream/xbased in a repository that is gone again after this, to compare with
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
export GIT_DIR=$work/git GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
git init -q --bare "$GIT_DIR"
echo '* -text' > "$GIT_DIR/info/attributes"
git --work-tree=upstream/xbased add -Af
git --work-tree=build/xbased add -AfN
changes() { git --work-tree="$PWD/build/xbased" -C build/xbased -c core.abbrev=10 diff --no-color "$@"; }
save() { # <patch> <path>...
    changes -- "${@:2}" > "patches/$1"
}
save 01-title-bar.patch hw/xbox/hle/vk/swapchain.c hw/xbox/hle/vk/swapchain.h
save 02-filter.patch native/dev/apu/vp/svf.h
save 03-memory.patch native/core/vm.c
save 04-quiet.patch native/core/mmio.c
save 05-state-picture.patch hw/xbox/hle/pb/pb{mode,draw,state}.* native/state
save 06-graphics.patch hw/xbox/hle/vk/{draw,surf,back}.c hw/xbox/hle/vk/back_int.h hw/xbox/hle/vk/{drvcrash,gpl,pcache,pipeasync}.*
save 12-lost-graphics.patch hw/xbox/hle/vk/timeline.c hw/xbox/hle/vk/back.h
save 07-processor.patch native/cpu native/compat native/hle native/core/{core,fault_win,xdvdfs}.c
save 08-kernel.patch native/kernel
save 09-sound-and-controllers.patch native/dev/apu/vp/vp.c native/dev/apu/state.c native/dev/apu/dsp native/dev/{ohci,xid}.c native/dev/usb.h
save 10-game-patches.patch native/app/{win_mods,mod_jmp,mod_fit}.* native/core/{mods,xcheat}.c mods
save 11-network.patch native/net native/dev/nvnet.c
# nothing left out
left=$(comm -23 <(changes --name-only | sort) <(sed -n 's|^diff --git a/.* b/||p' patches/*.patch | sort))
[ -z "$left" ] || { echo "in no patch: $left" >&2; exit 1; }
