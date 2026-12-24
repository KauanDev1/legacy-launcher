# SPDX-License-Identifier: MIT
# Stages the runtime resources into ${CMAKE_BINARY_DIR}/share/legacyrecomp (same layout as an install
# prefix's share/legacyrecomp): tools/{XenonAnalyse,XenonRecomp,ppc_context.h}, config/minecraft-tu1/*, and the
# game template inputs under runtime/:
#   runtime/template/CMakeLists.txt   the CMake project the build stage configures
#   runtime/src/main.cpp              game entry point, compiled by the template with the generated headers
#   runtime/include/{runtime,common}/ our headers (same include layout as src/: runtime/, runtime/kernel/,
#                                     runtime/memory/, runtime/gpu/, common/), plus formats/xex2.h. Every header main.cpp or
#                                     the import thunks include, even transitively, must be here: the unit test
#                                     template_compiles_with_staged_headers (tests/CMakeLists.txt) checks it
#   runtime/include/simde/            SIMD Everywhere headers (ppc_context.h includes <x86/avx.h>)
#   runtime/include/spirv/            SPIRV-Headers' spirv.hpp and GLSL.std.450.h (unified1/) and its LICENSE
#   runtime/include/runtime/gpu/vk/   the Vulkan backend's headers (main.cpp includes vk_backend.h, which has no
#                                     Vulkan types; device.h / presenter.h need the next two entries)
#   runtime/include/volk.h            volk (and volk-LICENSE.md)
#   runtime/include/vulkan/, vk_video/ the Vulkan-Headers C headers volk.h includes (vk_platform.h, vulkan_core.h
#                                     and the vk_video codec headers), with LICENSE-Apache-2.0.txt
#   runtime/lib/                      liblr_runtime_core.a (sanitizer-free staged variant, see src/runtime),
#                                     liblr_vulkan.a (staged lr_vulkan: Device, Presenter, VkBackend, volk, VMA and the
#                                     built-in shaders; ruling R-stage), libXenonUtils.a. Not libdisasm.a: XenonUtils'
#                                     PowerPC disassembler is GPL-2.0-or-later (binutils) and the game uses none of it
#                                     (ADR 0002).
# the doctor's Vulkan probe as tools/legacyrecomp-vkprobe (src/runtime/vkprobe.cpp), and the GUI launcher's fonts
# (assets/fonts: Inter, JetBrains Mono and their OFL licence texts) under fonts/.
# ppc_context.h itself is not staged under runtime/: XenonRecomp copies it into work/generated.
set(LR_RESOURCES_DIR "${CMAKE_BINARY_DIR}/share/legacyrecomp" CACHE INTERNAL "Staged resources dir (build tree)")
set(_lr_src_root "${CMAKE_SOURCE_DIR}")

set(_lr_staged "")
foreach(_cfg game.toml recomp.toml)
  set(_dst "${LR_RESOURCES_DIR}/config/minecraft-tu1/${_cfg}")
  add_custom_command(OUTPUT "${_dst}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lr_src_root}/config/minecraft-tu1/${_cfg}" "${_dst}"
    DEPENDS "${_lr_src_root}/config/minecraft-tu1/${_cfg}"
    COMMENT "Staging config/minecraft-tu1/${_cfg}")
  list(APPEND _lr_staged "${_dst}")
endforeach()

foreach(_font Inter-Regular.ttf Inter-SemiBold.ttf Inter-Bold.ttf JetBrainsMono-Regular.ttf
              LICENSE-Inter.txt LICENSE-JetBrainsMono.txt)
  set(_dst "${LR_RESOURCES_DIR}/fonts/${_font}")
  add_custom_command(OUTPUT "${_dst}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lr_src_root}/assets/fonts/${_font}" "${_dst}"
    DEPENDS "${_lr_src_root}/assets/fonts/${_font}"
    COMMENT "Staging fonts/${_font}")
  list(APPEND _lr_staged "${_dst}")
endforeach()

set(_ctx_src "${LR_XENONRECOMP_DIR}/XenonUtils/ppc_context.h")
set(_ctx_dst "${LR_RESOURCES_DIR}/tools/ppc_context.h")
add_custom_command(OUTPUT "${_ctx_dst}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_ctx_src}" "${_ctx_dst}"
  DEPENDS "${_ctx_src}"
  COMMENT "Staging tools/ppc_context.h")
list(APPEND _lr_staged "${_ctx_dst}")

# Runtime headers and the game template: one copy_if_different per file so unchanged files keep their mtime
# (the template's incremental build would otherwise recompile everything after every launcher build).
set(_lr_runtime_dir "${LR_RESOURCES_DIR}/runtime")
file(GLOB _lr_runtime_headers CONFIGURE_DEPENDS RELATIVE "${_lr_src_root}/src"
  "${_lr_src_root}/src/runtime/*.h" "${_lr_src_root}/src/runtime/kernel/*.h" "${_lr_src_root}/src/runtime/memory/*.h"
  "${_lr_src_root}/src/runtime/gpu/*.h" "${_lr_src_root}/src/runtime/gpu/shader/*.h"
  "${_lr_src_root}/src/runtime/gpu/vk/*.h" "${_lr_src_root}/src/runtime/audio/*.h"
  "${_lr_src_root}/src/runtime/net/*.h"
  "${_lr_src_root}/src/common/*.h"
  "${_lr_src_root}/src/formats/xex2.h")
set(_lr_runtime_files "")
foreach(_h IN LISTS _lr_runtime_headers)
  list(APPEND _lr_runtime_files "src/${_h}=include/${_h}")
endforeach()
list(APPEND _lr_runtime_files "src/runtime/main.cpp=src/main.cpp" "src/runtime/audio/sdl_output.cpp=src/sdl_output.cpp"
  "src/runtime/audio/ffmpeg_decoder.cpp=src/ffmpeg_decoder.cpp" "src/runtime/title_hooks.cpp=src/title_hooks.cpp"
  "src/runtime/template/CMakeLists.txt=template/CMakeLists.txt")
# SPIRV-Headers: runtime/gpu/shader/spirv_builder.h includes <spirv/unified1/spirv.hpp>; with its license.
set(_lr_spirv "thirdparty/SPIRV-Headers")
list(APPEND _lr_runtime_files "${_lr_spirv}/include/spirv/unified1/spirv.hpp=include/spirv/unified1/spirv.hpp"
  "${_lr_spirv}/include/spirv/unified1/GLSL.std.450.h=include/spirv/unified1/GLSL.std.450.h"
  "${_lr_spirv}/LICENSE=include/spirv/LICENSE")
# volk and the Vulkan C headers it includes: runtime/gpu/vk/device.h includes volk.h.
list(APPEND _lr_runtime_files "thirdparty/volk/volk.h=include/volk.h" "thirdparty/volk/LICENSE.md=include/volk-LICENSE.md")
set(_lr_vkh "thirdparty/Vulkan-Headers")
list(APPEND _lr_runtime_files "${_lr_vkh}/include/vulkan/vk_platform.h=include/vulkan/vk_platform.h"
  "${_lr_vkh}/include/vulkan/vulkan_core.h=include/vulkan/vulkan_core.h"
  "${_lr_vkh}/LICENSES/Apache-2.0.txt=include/vulkan/LICENSE-Apache-2.0.txt")
file(GLOB _lr_vk_video CONFIGURE_DEPENDS RELATIVE "${_lr_src_root}/${_lr_vkh}/include"
  "${_lr_src_root}/${_lr_vkh}/include/vk_video/*.h")
foreach(_h IN LISTS _lr_vk_video)
  list(APPEND _lr_runtime_files "${_lr_vkh}/include/${_h}=include/${_h}")
endforeach()
foreach(_pair IN LISTS _lr_runtime_files)
  string(REPLACE "=" ";" _pair "${_pair}")
  list(GET _pair 0 _from)
  list(GET _pair 1 _to)
  add_custom_command(OUTPUT "${_lr_runtime_dir}/${_to}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lr_src_root}/${_from}" "${_lr_runtime_dir}/${_to}"
    DEPENDS "${_lr_src_root}/${_from}"
    COMMENT "Staging runtime/${_to}")
  list(APPEND _lr_staged "${_lr_runtime_dir}/${_to}")
endforeach()

# simde: all headers plus its license, one copy_if_different per directory (CMake 3.25 lacks
# copy_directory_if_different); re-run only when one of its files changes, and unchanged files keep their mtime.
set(_lr_simde_src "${LR_XENONRECOMP_DIR}/thirdparty/simde")
file(GLOB_RECURSE _lr_simde_files CONFIGURE_DEPENDS RELATIVE "${_lr_simde_src}" "${_lr_simde_src}/*.h")
list(APPEND _lr_simde_files COPYING)
set(_lr_simde_dirs "")
foreach(_f IN LISTS _lr_simde_files)
  get_filename_component(_d "${_f}" DIRECTORY)
  list(APPEND _lr_simde_dirs "${_d}")
endforeach()
list(REMOVE_DUPLICATES _lr_simde_dirs)
set(_lr_simde_cmds "")
set(_lr_simde_deps "")
foreach(_d IN LISTS _lr_simde_dirs)
  set(_srcs "")
  foreach(_f IN LISTS _lr_simde_files)
    get_filename_component(_fd "${_f}" DIRECTORY)
    if(_fd STREQUAL _d)
      list(APPEND _srcs "${_lr_simde_src}/${_f}")
      list(APPEND _lr_simde_deps "${_lr_simde_src}/${_f}")
    endif()
  endforeach()
  list(APPEND _lr_simde_cmds COMMAND ${CMAKE_COMMAND} -E make_directory "${_lr_runtime_dir}/include/simde/${_d}"
                             COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_srcs} "${_lr_runtime_dir}/include/simde/${_d}")
endforeach()
set(_lr_simde_stamp "${CMAKE_CURRENT_BINARY_DIR}/simde.stamp")
add_custom_command(OUTPUT "${_lr_simde_stamp}"
  ${_lr_simde_cmds}
  COMMAND ${CMAKE_COMMAND} -E touch "${_lr_simde_stamp}"
  DEPENDS ${_lr_simde_deps}
  COMMENT "Staging runtime/include/simde")
list(APPEND _lr_staged "${_lr_simde_stamp}")

add_custom_target(lr_resources ALL
  DEPENDS ${_lr_staged} XenonAnalyse XenonRecomp lr_runtime_core_staged lr_vulkan_staged legacyrecomp-vkprobe XenonUtils
  COMMAND ${CMAKE_COMMAND} -E make_directory "${_lr_runtime_dir}/lib"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:XenonUtils>" "${_lr_runtime_dir}/lib/libXenonUtils.a"
  # Older builds staged libdisasm.a; remove it so `cmake --install` never ships it.
  COMMAND ${CMAKE_COMMAND} -E rm -f "${_lr_runtime_dir}/lib/libdisasm.a"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${LR_RESOURCES_DIR}/tools"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:XenonAnalyse>" "${LR_RESOURCES_DIR}/tools/XenonAnalyse"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:XenonRecomp>" "${LR_RESOURCES_DIR}/tools/XenonRecomp"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:legacyrecomp-vkprobe>"
          "${LR_RESOURCES_DIR}/tools/legacyrecomp-vkprobe"
  COMMENT "Staging XenonAnalyse, XenonRecomp, the Vulkan probe and the runtime libraries")

# Commit of the XenonRecomp submodule: part of the analyse/recompile fingerprints.
execute_process(COMMAND git -C "${_lr_src_root}/thirdparty/XenonRecomp" rev-parse HEAD
  OUTPUT_VARIABLE LR_XENONRECOMP_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE
  RESULT_VARIABLE _lr_git_rc ERROR_QUIET)
if(NOT _lr_git_rc EQUAL 0 OR LR_XENONRECOMP_COMMIT STREQUAL "")
  set(LR_XENONRECOMP_COMMIT "unknown")
  message(WARNING "Could not read the XenonRecomp submodule commit (git -C thirdparty/XenonRecomp rev-parse HEAD). "
                  "The analyse/recompile stage caches will not notice a XenonRecomp update; use --force for those stages.")
endif()
# The LegacyRecomp patches (cmake/LrSubmodulePatches.cmake) change the recompiler too: a new or edited patch
# must invalidate the caches even when the submodule commit stays the same.
if(NOT LR_XENONRECOMP_PATCH_HASH STREQUAL "none")
  string(SUBSTRING "${LR_XENONRECOMP_PATCH_HASH}" 0 16 _lr_patch_hash)
  string(APPEND LR_XENONRECOMP_COMMIT "+patches:${_lr_patch_hash}")
endif()
