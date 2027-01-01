# The PS5 title build of the game (GOWA_PS5, ascension/CMakeLists.txt; scripts/ps5/build-gowa-ps5.sh), with
# ps5-toolchain.cmake. It reuses the PS4 port's code paths:
#   - __ORBIS__ is defined for the game's and ps3kit's sources: their console backends (libScePad, sceAudioOut,
#     the guest window in direct memory, thread priorities, the D3D12 renderer on vkd3d) are the PS4's and the
#     PS5 keeps those interfaces. __PROSPERO__ (the compiler's) marks what differs. No PS5 SDK, vkd3d or RADV
#     header tests __ORBIS__.
#   - ps4-kit's headers (runtime/ps4_kit.h, gpu/ps4_d3d12.h, gpu/include/d3d): its calls are implemented for the
#     PS5 by ps5/kit/ps5_kit.c and ps5/gpu/ps5_d3d12.c; gpu/ps4_d3dcompile.c (D3DCompile from the shader pack)
#     is compiled as it is.
# The executable is linked by ps5-link.sh: PS5_Vulkan's RADV title link (RADV, the SDK's libc++, the platform
# layer and its wraps), then ps5-native-tool makes eboot.bin.
get_filename_component(GOWA_PS5_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(PS5_BUILD_ROOT "$ENV{HOME}/ps5-build" CACHE PATH "PS5 build tree (scripts/ps5/setup-ps5.sh)")
set(PS5_VULKAN_DIR "${PS5_BUILD_ROOT}/PS5_Vulkan" CACHE PATH "mihawk-99/PS5_Vulkan checkout")
set(PS5_RADV_DIR "${PS5_VULKAN_DIR}/.deps/native/radv-release" CACHE PATH "RADV for the PS5 (PS5_Mesa build)")
set(PS5_VKD3D_DIR "${PS5_BUILD_ROOT}/vkd3d-v0102" CACHE PATH "vkd3d 2.1 built for the PS5 (scripts/ps5/build-vkd3d-ps5.sh)")
set(PS5_VKD3D_SRC "${PS5_BUILD_ROOT}/vkd3d-2.1" CACHE PATH "the patched vkd3d 2.1 source (its include/)")
if(NOT DEFINED PS4_KIT_DIR)
    set(PS4_KIT_DIR "$ENV{HOME}/ps4-kit")
endif()
foreach(_f "${PS5_RADV_DIR}/lib/libvulkan_radeon.ps5.a" "${PS5_VKD3D_DIR}/libvkd3d.a" "${PS4_KIT_DIR}/runtime/ps4_kit.h")
    if(NOT EXISTS "${_f}")
        message(FATAL_ERROR "GOWA_PS5: missing ${_f} (scripts/ps5/setup-ps5.sh, build-vkd3d-ps5.sh)")
    endif()
endforeach()

# v01.02: vkd3d with pthread mutexes (built before ps5/patches/vkd3d-2.1-word-locks.patch) empties libkernel's pool and
# crashes the game after about 40 minutes. GOWA_OLD_VKD3D_OK=ON: link it all the same (a measuring build).
option(GOWA_OLD_VKD3D_OK "link a vkd3d that still uses pthread mutexes" OFF)
find_program(GOWA_NM NAMES llvm-nm-22 llvm-nm nm)
execute_process(COMMAND "${GOWA_NM}" -u "${PS5_VKD3D_DIR}/libvkd3d.a" OUTPUT_VARIABLE _vkd3d_undef ERROR_QUIET)
if(NOT GOWA_OLD_VKD3D_OK AND (_vkd3d_undef MATCHES "pthread_mutex_init" OR NOT _vkd3d_undef MATCHES "_umtx_op"))
    message(FATAL_ERROR "GOWA_PS5: ${PS5_VKD3D_DIR}/libvkd3d.a has the old pthread locks (the 40-minute crash): build it again (build-vkd3d-ps5.sh) or set PS5_VKD3D_DIR")
endif()

# ps3kit's CMake takes these as the PS4's: ps4-kit's runtime headers for the console backends, and D3D12
# through vkd3d for the live renderer (PS3RECOMP_VKD3D).
set(PS4_VKD3D_INCLUDE_DIRS "${PS4_KIT_DIR}/gpu/include/d3d" "${PS5_VKD3D_SRC}/include" "${PS5_RADV_DIR}/include")
add_compile_definitions(__ORBIS__=1)
# Every thread the game's and ps3kit's sources start goes through ps5_kit.c's register (its name, a stack sample on
# request: the lab's "threads", the watchdog's hang.log). The platform layer's pthread_create wrap still makes it.
add_compile_definitions(pthread_create=ps5_kit_pthread_create)
include_directories(BEFORE SYSTEM "${GOWA_PS5_DIR}/kit/include")   # <orbis/Pad.h>, <orbis/AudioOut.h>, ...

# Link-time optimisation (default off). GOWA_PS5_LTO=thin: every source as LLVM 22 bitcode (-flto=thin), and the
# link through LLVM 22's ld.lld (the SDK's prospero-lld runs LLVM 21's, which cannot read LLVM 22's bitcode) with
# GOWA_PS5_LTO_JOBS backends (3: each one holds a lifted PPU file, 2-3 GB as for its compile) and a cache in the
# build folder (a relink after a few changed files redoes only those). Cross-file inlining and the whole program's
# view of what is called; ~the whole build's code generation moves into the link. full: one module, 25+ GB on the
# lifted code: not on this machine. ps5_tls_probe.c stays a native object (its native thread-local must not
# become an emulated one at the link's -emulated-tls).
set(GOWA_PS5_LTO "OFF" CACHE STRING "Link-time optimisation for the PS5 title: OFF, thin or full")
set(GOWA_PS5_LTO_JOBS "3" CACHE STRING "ThinLTO backend jobs at the link")
set(_ps5_lto_env "")
if(GOWA_PS5_LTO STREQUAL "thin" OR GOWA_PS5_LTO STREQUAL "full")
    add_compile_options(-flto=${GOWA_PS5_LTO})
    set(_ps5_lto_env "GOWA_PS5_LTO=${GOWA_PS5_LTO} GOWA_PS5_LTO_JOBS=${GOWA_PS5_LTO_JOBS} GOWA_PS5_EMUTLS=$ENV{GOWA_PS5_EMUTLS}")
    # the options the lifted code is compiled with that are code generation's (the link redoes it)
    if(ASCENSION_PPU_LEAN_STORES OR ASCENSION_PPU_REGCACHE)
        string(APPEND _ps5_lto_env " GOWA_PS5_LTO_MLLVM=-unroll-allow-peeling=false")
    endif()
    message(STATUS "GOWA_PS5_LTO: ${GOWA_PS5_LTO} (${GOWA_PS5_LTO_JOBS} jobs at the link)")
endif()

# The link: ps5-link.sh <out> <objects> --libs <libraries> --flags <flags>
set(CMAKE_CXX_LINK_EXECUTABLE
    "env PS5_RADV_DIR=\"${PS5_RADV_DIR}\" ${_ps5_lto_env} bash \"${GOWA_PS5_DIR}/cmake/ps5-link.sh\" <TARGET> <OBJECTS> --libs <LINK_LIBRARIES> --flags <LINK_FLAGS>")
set(CMAKE_C_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")

function(gowa_ps5_title target)
    # the payload that shows the console's own trophy pop-up, inside the program (kit/ps5_trophy_toast.c)
    # a payload ends without a word on a firmware its kit does not know (14.23: the public kit has it since 27 November 2026): GOWA_TOAST_SDK = another kit for it
    set(_toast_sdk "$ENV{GOWA_TOAST_SDK}")
    if(NOT _toast_sdk)
        set(_toast_sdk "$ENV{PS5_PAYLOAD_SDK}")
    endif()
    set(_toast "${CMAKE_CURRENT_BINARY_DIR}/gowa-toast.elf")
    add_custom_command(OUTPUT "${_toast}"
        COMMAND "${_toast_sdk}/bin/prospero-clang" -std=gnu11 -O2 -Wall -Wextra -Werror -o "${_toast}"
                "${GOWA_PS5_DIR}/trophies/toast.c" -lSceNotification
        DEPENDS "${GOWA_PS5_DIR}/trophies/toast.c" VERBATIM)
    set_source_files_properties("${GOWA_PS5_DIR}/kit/ps5_trophy_toast.c" PROPERTIES COMPILE_OPTIONS "-std=gnu11"
        COMPILE_DEFINITIONS "GOWA_TOAST_ELF=\"${_toast}\"" OBJECT_DEPENDS "${_toast}")
    target_sources(${target} PRIVATE
        "${GOWA_PS5_DIR}/kit/ps5_kit.c"
        "${GOWA_PS5_DIR}/kit/ps5_kobj.c"
        "${GOWA_PS5_DIR}/kit/ps5_gpumem.c"
        "${GOWA_PS5_DIR}/kit/ps5_trophy_toast.c"
        "${GOWA_PS5_DIR}/kit/ps5_trophies.c"
        "${GOWA_PS5_DIR}/gpu/ps5_d3d12.c"
        "${PS4_KIT_DIR}/gpu/ps4_d3dcompile.c")
    target_include_directories(${target} PRIVATE "${PS4_KIT_DIR}/runtime" "${PS4_KIT_DIR}/gpu")
    set_source_files_properties("${GOWA_PS5_DIR}/gpu/ps5_d3d12.c" "${PS4_KIT_DIR}/gpu/ps4_d3dcompile.c" PROPERTIES
        INCLUDE_DIRECTORIES "${PS5_VKD3D_SRC}/include;${PS5_RADV_DIR}/include;${PS4_KIT_DIR}/gpu/include/d3d;${PS4_KIT_DIR}/gpu;${GOWA_PS5_DIR}/gpu"
        COMPILE_OPTIONS "-std=gnu11")
    set_source_files_properties("${GOWA_PS5_DIR}/kit/ps5_kit.c" "${GOWA_PS5_DIR}/kit/ps5_kobj.c" "${GOWA_PS5_DIR}/kit/ps5_gpumem.c" "${GOWA_PS5_DIR}/kit/ps5_trophies.c" PROPERTIES COMPILE_OPTIONS "-std=gnu11")
    # AMD FSR 3 frame generation (ps5/gpu/ps5_fg.cpp, PS5_FSR3_FG): AMD FidelityFX SDK 2.4.0's frame interpolation,
    # optical flow, FSR 3 upscaler and Vulkan backend from the game's tree (MIT; licenses/FidelityFX-MIT.md), their shaders
    # as SPIR-V made by that folder's ps5/gen_ffx_spirv.py; ps5/ffx_ps5_shim.h stands in for MSVC's runtime and the
    # Vulkan loader. AMD's files are compiled without warnings (-w): they are not ours to change.
    set(_ffx "${PS3RECOMP_DIR}/libs/video/third_party/ffx")
    set(_ffx_srcs "${_ffx}/backend/vk/ffx_vk.cpp" "${_ffx}/api/internal/ffx_object_management.cpp"
        "${_ffx}/framegeneration/fsr3/internal/ffx_frameinterpolation.cpp"
        "${_ffx}/framegeneration/fsr3/internal/ffx_frameinterpolation_shaderblobs.cpp"
        "${_ffx}/framegeneration/fsr3/internal/ffx_opticalflow.cpp"
        "${_ffx}/framegeneration/fsr3/internal/ffx_opticalflow_shaderblobs.cpp"
        # v00.92: FSR 3's upscaler at the render size (anti-aliasing, PS5_FSR3_AA; ps5_fg.cpp ps5_aa_*)
        "${_ffx}/upscalers/fsr3/internal/ffx_fsr3upscaler.cpp"
        "${_ffx}/upscalers/fsr3/internal/ffx_fsr3upscaler_shaderblobs.cpp")
    target_sources(${target} PRIVATE ${_ffx_srcs} "${GOWA_PS5_DIR}/gpu/ps5_fg.cpp")
    set_source_files_properties(${_ffx_srcs} "${GOWA_PS5_DIR}/gpu/ps5_fg.cpp" PROPERTIES
        INCLUDE_DIRECTORIES "${_ffx};${_ffx}/ps5/spirv;${_ffx}/ps5/miniz;${PS5_RADV_DIR}/include;${GOWA_PS5_DIR}/gpu"
        COMPILE_DEFINITIONS "FFX_GCC=1;FFXPS5_VK_RENAME=1"
        COMPILE_OPTIONS "-include;${_ffx}/ps5/ffx_ps5_shim.h")
    set_property(SOURCE ${_ffx_srcs} APPEND PROPERTY COMPILE_OPTIONS "-w")
    # v00.72: the title's own __emutls_get_address (compiler-rt's algorithm; a thread the kit made gets its array back
    # when pthread_getspecific loses it). GOWA_PS5_KIT_EMUTLS=OFF: the SDK libc's, as before.
    option(GOWA_PS5_KIT_EMUTLS "ps5/kit/ps5_emutls.c: the title's emulated thread-locals" ON)
    if(GOWA_PS5_KIT_EMUTLS)
        target_sources(${target} PRIVATE "${GOWA_PS5_DIR}/kit/ps5_emutls.c")
        set_source_files_properties("${GOWA_PS5_DIR}/kit/ps5_emutls.c" PROPERTIES COMPILE_OPTIONS "-std=gnu11")
    else()
        target_sources(${target} PRIVATE "${GOWA_PS5_DIR}/kit/ps5_emutls_off.c")
    endif()
    # v00.12: one native thread-local even when the rest are emulated (the console's layout, into the boot trace)
    target_sources(${target} PRIVATE "${GOWA_PS5_DIR}/kit/ps5_tls_probe.c")
    set_source_files_properties("${GOWA_PS5_DIR}/kit/ps5_tls_probe.c" PROPERTIES COMPILE_OPTIONS "-fno-emulated-tls;-fno-lto")
    # ASCENSION_PGO=GEN (the game's CMakeLists.txt: -fprofile-generate everywhere): the profile runtime the SDK lacks,
    # compiler-rt's core and ps5/pgo/gowa_pgo.c (the counters into /data/GOWA/pgo). Not instrumented itself.
    # -U__ORBIS__: compiler-rt takes that for the PS4 and shims getenv/setenv/fork, which collide with the SDK's
    if(ASCENSION_PGO STREQUAL "GEN" OR ASCENSION_PGO STREQUAL "CSGEN")
        file(GLOB _pgo_rt "${GOWA_PS5_DIR}/pgo/compiler-rt/*.c")
        list(APPEND _pgo_rt "${GOWA_PS5_DIR}/pgo/gowa_pgo.c")
        target_sources(${target} PRIVATE ${_pgo_rt})
        set_source_files_properties(${_pgo_rt} PROPERTIES
            COMPILE_OPTIONS "-std=gnu11;-U__ORBIS__;-fno-profile-generate;-fno-profile-use;-fno-lto;-w"
            INCLUDE_DIRECTORIES "${GOWA_PS5_DIR}/pgo/compiler-rt")
    endif()
    target_link_libraries(${target} PRIVATE "${PS5_VKD3D_DIR}/libvkd3d-utils.a" "${PS5_VKD3D_DIR}/libvkd3d.a"
                          "${PS5_VKD3D_DIR}/libvkd3d-shader.a")
    # ps5_kit.c: host thread stacks over 2 MiB come down to the platform's 2 MiB of direct memory; printf and its
    # kin go through stdout/stderr (the console's libc writes them to its own streams, not the redirected ones)
    # (v00.07: every print to stdout/stderr goes into ps5_kit.c's asynchronous log)
    target_link_options(${target} PRIVATE --wrap=pthread_attr_setstacksize
                        --wrap=vkd3d_set_thread_name --wrap=sceAgcSuspendPoint --wrap=sceAgcDriverSubmitDcb
                        --wrap=printf --wrap=vprintf --wrap=puts --wrap=putchar --wrap=perror
                        --wrap=fprintf --wrap=vfprintf --wrap=fputs --wrap=fputc --wrap=fwrite
                        # (v00.08: a title may not chdir: the kit keeps the folder and makes relative paths absolute)
                        --wrap=chdir --wrap=getcwd --wrap=open --wrap=fopen --wrap=freopen --wrap=stat --wrap=lstat
                        --wrap=mkdir --wrap=rmdir --wrap=unlink --wrap=remove --wrap=rename --wrap=opendir
                        --wrap=access --wrap=truncate --wrap=realpath
                        # (v00.60: PS5_MPROTECT_STATS, off by default: who changes page protection, and how long it takes)
                        --wrap=mprotect --wrap=sceKernelMprotect
                        # (v01.02: GOWA_KOBJ, off by default: who empties the thread library's pool; ps5_kobj.c)
                        --wrap=pthread_mutex_init --wrap=pthread_mutex_destroy --wrap=pthread_cond_init
                        --wrap=pthread_cond_destroy --wrap=pthread_rwlock_init --wrap=pthread_rwlock_destroy
                        # (v01.02: the C library's text copies from the title's heap: the library's is that same pool)
                        --wrap=strdup --wrap=strndup --wrap=asprintf --wrap=vasprintf
                        # (v01.07: PS5_GPU_MEM_SMALL: the graphics driver's memory calls; ps5_gpumem.c)
                        --wrap=radv_ps5_memory_alloc --wrap=radv_ps5_memory_free)
    option(GOWA_KOBJ_WIDE "a measuring build: ps5_kobj.c also measures the memory calls" OFF)
    if(GOWA_KOBJ_WIDE)
        set_property(SOURCE "${GOWA_PS5_DIR}/kit/ps5_kobj.c" "${GOWA_PS5_DIR}/kit/ps5_kit.c" APPEND PROPERTY COMPILE_DEFINITIONS GOWA_KOBJ_WIDE=1)
        foreach(_w sceKernelMapDirectMemory sceKernelMunmap sceKernelReserveVirtualRange sceKernelAllocateDirectMemory sceKernelReleaseDirectMemory
                sem_init sem_destroy pthread_attr_init pthread_mutexattr_init pthread_condattr_init sceAgcDriverSubmitDcb
                pthread_key_create pthread_setspecific fread closedir fdopen vsnprintf qsort)
            target_link_options(${target} PRIVATE --wrap=${_w})
        endforeach()
    endif()
    # the link script and the layout it gives lld: a change to either links again (v00.11's first relink did not)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS
                 "${GOWA_PS5_DIR}/cmake/ps5-link.sh" "${GOWA_PS5_DIR}/cmake/ps5-pie-tls.ld"
                 "${PS5_RADV_DIR}/lib/libvulkan_radeon.ps5.a")   # v00.35: a new RADV archive links again
endfunction()
