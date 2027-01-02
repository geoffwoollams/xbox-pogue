# xbox-pogue: the program in this folder around xbased's core (XBASED), the libraries it needs (DEPS, SDL3_FOLDER) and
# pogue-overlay (POGUE_OVERLAY). scripts/build.sh gives the folders. xbased's own CMakeLists.txt builds its whole app, so the parts that run
# a game are listed here; what isn't listed isn't in the program, and standins.c answers for it.
cmake_minimum_required(VERSION 3.22)
project(xbox-pogue C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
if(LTO)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
  add_link_options(-Wl,--thinlto-cache-dir=${CMAKE_BINARY_DIR}/lto-cache -Wl,--thinlto-jobs=6)
endif()

# The console's 4 GiB live at address 0 (core/vm.c): no optimisation may assume that nothing is there.
add_link_options(-fuse-ld=lld)
add_compile_options(-fno-delete-null-pointer-checks -g1 -ffunction-sections -fdata-sections)
if(CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
  set(ARM64 ON)
  add_compile_options(-fsigned-char) # as on x86
else()
  add_compile_options(-msse4.1 -mpopcnt)
endif()
add_compile_definitions(_GNU_SOURCE)

# ---- libraries
set(BUILD_SHARED_LIBS OFF)
set(ZYDIS_BUILD_SHARED_LIB OFF)
set(ZYDIS_BUILD_TOOLS OFF)
set(ZYDIS_BUILD_EXAMPLES OFF)
set(ZYDIS_BUILD_DOXYGEN OFF)
set(ZYDIS_BUILD_MAN OFF)
set(ZYCORE_BUILD_SHARED_LIB OFF)
add_subdirectory(${DEPS}/zydis zydis EXCLUDE_FROM_ALL)

set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST_LIBRARY OFF)
set(SDL_TESTS OFF)
set(SDL_EXAMPLES OFF)
set(SDL_INSTALL OFF)
set(SDL_CAMERA OFF)
set(SDL_GPU OFF)
set(SDL_RENDER OFF)
set(SDL_TRAY OFF)
set(SDL_DIALOG OFF)
add_subdirectory(${SDL3_FOLDER} sdl3 EXCLUDE_FROM_ALL)

set(ENABLE_OPT OFF)
set(ENABLE_HLSL OFF)
set(ENABLE_GLSLANG_BINARIES OFF)
set(ENABLE_SPVREMAPPER OFF)
set(ENABLE_CTEST OFF)
set(GLSLANG_TESTS OFF)
set(GLSLANG_ENABLE_INSTALL OFF)
add_subdirectory(${DEPS}/glslang glslang EXCLUDE_FROM_ALL)

set(WITH_SYSTEM_ZLIB ON)
set(CHDR_WANT_TESTS OFF)
set(INSTALL_STATIC_LIBS OFF)
add_subdirectory(${DEPS}/libchdr libchdr EXCLUDE_FROM_ALL)
target_compile_options(chdr-static PRIVATE -w)

add_library(volk STATIC ${DEPS}/volk/volk.c)
target_include_directories(volk PUBLIC ${DEPS}/Vulkan-Headers/include ${DEPS}/volk)
target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)
add_library(spirv_reflect STATIC ${DEPS}/spirv_reflect/spirv_reflect.c)
target_include_directories(spirv_reflect PUBLIC ${DEPS}/spirv_reflect)

# ---- xbased
set(native ${XBASED}/native)
add_library(xbased STATIC)
# the processor, memory and discs
if(ARM64)
  set(processor core/fault_a64.c core/jmp_a64.c cpu/cpu_common.c cpu/interp/interp.cpp cpu/interp/interp_int.cpp
    cpu/interp/interp_x87.cpp cpu/interp/interp_simd.cpp cpu/interp/interp_mem.c cpu/a64/jit.cpp cpu/a64/translate.cpp
    cpu/a64/translate_fp.cpp dev/apu/dsp/dsp_rec_a64.cpp)
else()
  set(processor core/fault_win.c core/jmp_x64.c cpu/x64emu.cpp compat/linux/seh.c cpu/cpu_x86.cpp dev/apu/dsp/dsp_rec.cpp)
endif()
foreach(f ${processor} core/vm.c compat/linux/linux.c cpu/spin.c core/log.c core/xdvdfs.c core/xbe_load.c core/options.c core/debugopts.c core/core.c core/mmio.c core/irq.c
    core/cci_image.c core/chd_image.c core/fold_image.c core/ram_image.c core/disc_cache.c core/hostmem.c core/memfs.c
    # patches and cheats
    core/mods.c core/cheats.c core/xcheat.c app/win_mods.c app/mod_fit.c app/mod_jmp.c
    # its devices
    dev/nv2a.c dev/ports.c dev/usb.c dev/usb_hub.c dev/xid.c dev/communicator.c dev/sounddev.c dev/xmu.c dev/usbkbd.c dev/ohci.c dev/aci.c dev/nvnet.c
    # playing with others over a network
    net/net.c net/lan.c
    # its kernel
    kernel/kernel.c kernel/pool.c kernel/ob.c kernel/ps.c kernel/ke.c kernel/mm.c kernel/paging.c kernel/ex.c kernel/rtl.c
    kernel/seh.c kernel/fixups.c kernel/x86mmio.c kernel/timer.c kernel/intr.c kernel/apc.c kernel/io.c kernel/xc.c
    kernel/xc_crypto.c kernel/save_addr.c kernel/save_mac.c kernel/save_sig.c kernel/kstate.c
    # save states
    state/state.c state/vm_state.c state/save.c state/cache.c
    # sound
    dev/apu/apu.c dev/apu/fold.c dev/apu/out.c dev/apu/state.c dev/apu/dsp/dsp.c dev/apu/dsp/dsp_cpu.c
    dev/apu/dsp/dsp_dma.c dev/apu/dsp/gp_ep.c dev/apu/vp/resample.c dev/apu/vp/vp.c
    # GLib's names, and the graphics' way to the rest
    compat/glib/glib.c hle/glue.c hle/host_native.c hle/dirty.c
    # showing its picture
    app/present.c app/vsync.c)
  target_sources(xbased PRIVATE ${native}/${f})
endforeach()
# graphics
foreach(f core/xbe.c hle.c hitch.c core/title.c core/probe.c core/xbe_guest.c front/arena.c front/fe.c front/ring.c
    mem/barrier.c mem/guestmem.c mem/pageuse.c pb/kelvin.c pb/pbdraw.c pb/pbmode.c pb/pbres.c pb/pbstate.c pb/pusher.c
    pb/vimm.c pb/kvfmt.c shader/ff_gen.c shader/ffhw.c shader/glsl_compile.c shader/psh.c shader/uber.c shader/vsh.c
    tex/xdk_res.c tex/xg_swizzle.c util/thread.c vk/back.c vk/display.c vk/swapchain.c vk/batch.c vk/compat.c vk/draw.c
    vk/drvcrash.c vk/fit.c vk/gpl.c vk/quirks.c vk/retire.c vk/gamma.c vk/guest_ram.c vk/pcache.c vk/pipeasync.c vk/surf.c
    vk/timeline.c vk/vkdev.c vk/zcheck.c vk/zread.c)
  target_sources(xbased PRIVATE ${XBASED}/hw/xbox/hle/${f})
endforeach()
foreach(f nv2a_vsh_disassembler nv2a_vsh_cpu nv2a_vsh_emulator nv2a_vsh_emulator_execution_state)
  target_sources(xbased PRIVATE ${DEPS}/root/subprojects/nv2a_vsh_cpu/src/${f}.c)
endforeach()
# (xbe.c with the C library alone, as xbased has it)
set_property(SOURCE ${XBASED}/hw/xbox/hle/core/xbe.c PROPERTY COMPILE_DEFINITIONS HLE_HOST_TEST)
target_sources(xbased PRIVATE standins.c peers.c nickname.c names.c)
set_source_files_properties(names.c PROPERTIES COMPILE_DEFINITIONS "NAMES_LIST=\"${CMAKE_CURRENT_SOURCE_DIR}/player_names.txt\""
  COMPILE_OPTIONS -Wno-macro-redefined OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/player_names.txt)
target_include_directories(xbased BEFORE PRIVATE ${native}/compat/linux/include)
target_include_directories(xbased PUBLIC ${XBASED} ${DEPS}/root ${native}/compat/glib ${DEPS}/glslang PRIVATE ${DEPS}/xxhash ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(xbased PUBLIC XBASED_DIAG=0 PRIVATE NC_HAVE_CHD)
target_compile_options(xbased PRIVATE "SHELL:-include nc_linux_compat.h" -Wno-unused-parameter -Wno-sign-compare)
target_link_libraries(xbased PUBLIC Zydis volk spirv_reflect glslang SPIRV glslang-default-resource-limits SDL3::SDL3
  PRIVATE chdr-static pthread dl m z)

# ---- the menu and the title bar
set(POGUE_OVERLAY_DEMO OFF)
add_subdirectory(${POGUE_OVERLAY} pogue-overlay)

# ---- the program
add_executable(xbox-pogue main.cpp common.cpp content.cpp discs.cpp game.cpp icon.cpp input.cpp patches.cpp run.c script.cpp settings.cpp watch.cpp)
target_compile_definitions(xbox-pogue PRIVATE XBOX_POGUE_VERSION="${XBOX_POGUE_VERSION}")
target_compile_options(xbox-pogue PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-unused-function
  -Wno-missing-field-initializers)
target_include_directories(xbox-pogue PRIVATE ${DEPS}/xxhash)
target_link_libraries(xbox-pogue PRIVATE xbased pogue-overlay-sdl3 pogue-update SDL3::SDL3)
# libgcc isn't linked in: with a copy of it inside, a thread that ends is unwound by two copies at once
target_link_options(xbox-pogue PRIVATE -pie -static-libstdc++ -Wl,--gc-sections -Wl,-z,relro,-z,now
  -Wl,-Map=${CMAKE_BINARY_DIR}/xbox-pogue.map)
set_property(SOURCE run.c APPEND PROPERTY COMPILE_OPTIONS -include nc_linux_compat.h -Wno-sign-compare)
set_property(SOURCE run.c APPEND PROPERTY INCLUDE_DIRECTORIES ${native}/compat/linux/include)
