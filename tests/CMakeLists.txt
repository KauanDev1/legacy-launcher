# SPDX-License-Identifier: MIT
include(Catch)
add_executable(lr_tests test_result.cpp test_sha256.cpp test_paths.cpp test_data_root.cpp test_xdvdfs.cpp test_stfs.cpp test_xex2.cpp test_integration_formats.cpp test_runner.cpp test_game_config.cpp test_process.cpp test_doctor.cpp test_toolchain.cpp test_extract_verify.cpp test_recomp_config.cpp test_integration_pipeline.cpp test_switch_scan.cpp test_function_discovery.cpp test_runtime_core.cpp test_write_watch.cpp test_loader.cpp test_kernel_registry.cpp test_kernel_abi.cpp test_kernel_glue.cpp test_kernel_memory.cpp test_kernel_variables.cpp test_kernel_objects.cpp test_kernel_sync.cpp test_kernel_threads.cpp test_kernel_time.cpp test_kernel_critsec.cpp test_kernel_debug.cpp test_kernel_vfs.cpp test_kernel_files.cpp test_kernel_lzx.cpp test_kernel_rtl.cpp test_kernel_xex_config.cpp test_kernel_xam.cpp test_kernel_input.cpp test_key_glyphs.cpp test_kernel_content.cpp test_skins.cpp test_player.cpp test_worlds.cpp test_kernel_skins.cpp test_kernel_audio_ui.cpp test_sha1.cpp test_import_stubs.cpp test_guest_thread.cpp test_page_heap.cpp test_physical_heap.cpp test_fake_game.cpp test_build_stage.cpp test_integration_e2e.cpp test_integration_m3.cpp test_cli_args.cpp test_progress_bar.cpp test_queue_sink.cpp test_gui_model.cpp test_brand.cpp test_controls.cpp test_graphics.cpp test_dialog.cpp test_lan.cpp test_online.cpp test_text_entry.cpp test_guest_menu.cpp test_game_exit.cpp test_gpu_vk_device.cpp test_gpu_registers.cpp test_gpu_pm4.cpp test_gpu_memory.cpp test_gpu_system.cpp test_gpu_shader_cache.cpp test_gpu_shader_decode.cpp test_gpu_shader_builder.cpp test_gpu_shader_translate.cpp test_gpu_shader_cf.cpp test_gpu_shader_alu_vector.cpp test_gpu_shader_alu_scalar.cpp test_gpu_shader_vfetch.cpp test_gpu_shader_tfetch.cpp test_gpu_vk_blit.cpp test_gpu_screen.cpp test_gpu_edram.cpp test_gpu_textures.cpp test_gpu_draw.cpp test_gpu_stream.cpp test_audio_mix.cpp test_audio_driver.cpp test_audio_xma_stream.cpp test_audio_ffmpeg.cpp test_audio_xma_decoder.cpp ${CMAKE_SOURCE_DIR}/src/runtime/audio/ffmpeg_decoder.cpp support/vk_shader_harness.cpp)
target_include_directories(lr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/support)
# stb_image (test-only PNG decoder, thirdparty/stb): system include, its warnings are not ours.
target_include_directories(lr_tests SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
# lr_runtime_core is linked --whole-archive, as the game template does (see lr_fake_game below).
target_link_libraries(lr_tests PRIVATE lr_common lr_formats lr_pipeline lr_cli lr_gui_core lr_vulkan "$<LINK_LIBRARY:WHOLE_ARCHIVE,lr_runtime_core>" XenonUtils tomlplusplus::tomlplusplus Catch2::Catch2WithMain)
lr_configure_target(lr_tests)
catch_discover_tests(lr_tests ADD_TAGS_AS_LABELS PROPERTIES TIMEOUT 3600)
target_compile_definitions(lr_tests PRIVATE LR_SOURCE_DIR="${CMAKE_SOURCE_DIR}" LR_RESOURCES_DIR="${LR_RESOURCES_DIR}"
  LR_CLI_PATH="$<TARGET_FILE:legacyrecomp>")
add_dependencies(lr_tests legacyrecomp)
add_dependencies(lr_tests lr_resources)

# --- fake game: main.cpp + hand-written "generated" code + stubs rendered by render_import_stubs ---
find_package(SDL2 QUIET)
if(TARGET SDL2::SDL2)
  set(LR_FAKE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/support/fake_generated)
  add_executable(lr_gen_import_stubs support/gen_import_stubs.cpp)
  target_link_libraries(lr_gen_import_stubs PRIVATE lr_pipeline lr_common)
  lr_configure_target(lr_gen_import_stubs)
  set(LR_FAKE_STUBS ${CMAKE_CURRENT_BINARY_DIR}/fake_import_stubs.cpp)
  add_custom_command(OUTPUT ${LR_FAKE_STUBS}
    COMMAND lr_gen_import_stubs ${LR_FAKE_DIR}/ppc_recomp_shared.h ${LR_FAKE_STUBS}
    DEPENDS lr_gen_import_stubs ${LR_FAKE_DIR}/ppc_recomp_shared.h VERBATIM)
  add_executable(lr_fake_game ${CMAKE_SOURCE_DIR}/src/runtime/main.cpp ${CMAKE_SOURCE_DIR}/src/runtime/audio/sdl_output.cpp
    ${CMAKE_SOURCE_DIR}/src/runtime/audio/ffmpeg_decoder.cpp
    ${LR_FAKE_DIR}/ppc_func_mapping.cpp
    ${LR_FAKE_DIR}/fake_recomp.cpp ${LR_FAKE_DIR}/fake_kernel.cpp ${LR_FAKE_STUBS})
  # tests/ too: the textured-quad guest (Task 21) builds its microcode with support/xenos_shader_builder.h and tiles
  # its texture with the test reference support/xenos_tiling.h (both header-only, std only).
  target_include_directories(lr_fake_game PRIVATE ${LR_FAKE_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
  # --whole-archive like the game template, so LR_KERNEL registrations inside lr_runtime_core are linked exactly as
  # in the real game (an object nothing references is otherwise dropped with its registration).
  # lr_vulkan: the Vulkan backend main.cpp selects by default (--gpu vulkan), as the template links liblr_vulkan.a.
  target_link_libraries(lr_fake_game PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,lr_runtime_core>" lr_vulkan XenonUtils
    SDL2::SDL2)
  # The same forced include as the game template, so the fake game exercises the real PPC_CALL_INDIRECT_FUNC.
  target_compile_options(lr_fake_game PRIVATE "SHELL:-include runtime/indirect_call.h" "SHELL:-include runtime/mmio_store.h")
  lr_configure_target(lr_fake_game)
  add_dependencies(lr_tests lr_fake_game)
  target_compile_definitions(lr_tests PRIVATE LR_FAKE_GAME_PATH="$<TARGET_FILE:lr_fake_game>")

  # --- template guard: the STAGED main.cpp and rendered thunks compile with the staged headers only ---
  # lr_fake_game above compiles src/runtime/main.cpp with lr_runtime_core's include dirs (src/), so it cannot see
  # a header resources.cmake forgot to stage; this test uses the game template's include path instead. It also
  # compiles each staged runtime/gpu/vk/*.h on its own and links the fake game from the staged runtime libraries
  # (liblr_runtime_core.a, liblr_vulkan.a, libXenonUtils.a), as the template links the real one.
  file(GLOB _lr_vk_headers RELATIVE "${CMAKE_SOURCE_DIR}/src" CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/runtime/gpu/vk/*.h")
  list(JOIN _lr_vk_headers "|" _lr_vk_headers)
  set(_lr_x86 0)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set(_lr_x86 1)
  endif()
  add_test(NAME template_compiles_with_staged_headers
    COMMAND ${CMAKE_COMMAND} "-DCXX=${CMAKE_CXX_COMPILER}"
            "-DSOURCES=${LR_RESOURCES_DIR}/runtime/src/main.cpp|${LR_RESOURCES_DIR}/runtime/src/sdl_output.cpp|${LR_RESOURCES_DIR}/runtime/src/ffmpeg_decoder.cpp|${LR_FAKE_STUBS}|${LR_FAKE_DIR}/fake_recomp.cpp"
            "-DGENERATED=${LR_FAKE_DIR}" "-DPPC_CONTEXT_DIR=${LR_RESOURCES_DIR}/tools"
            "-DRUNTIME_INCLUDE=${LR_RESOURCES_DIR}/runtime/include"
            "-DEXTRA_INCLUDES=$<JOIN:$<TARGET_PROPERTY:SDL2::SDL2,INTERFACE_INCLUDE_DIRECTORIES>,|>|${CMAKE_CURRENT_SOURCE_DIR}"
            "-DMARCH=${_lr_x86}"
            "-DHEADERS=${_lr_vk_headers}"
            "-DLINK_SOURCES=${LR_RESOURCES_DIR}/runtime/src/main.cpp|${LR_RESOURCES_DIR}/runtime/src/sdl_output.cpp|${LR_RESOURCES_DIR}/runtime/src/ffmpeg_decoder.cpp|${LR_FAKE_STUBS}|${LR_FAKE_DIR}/fake_recomp.cpp|${LR_FAKE_DIR}/fake_kernel.cpp|${LR_FAKE_DIR}/ppc_func_mapping.cpp"
            "-DRUNTIME_LIB=${LR_RESOURCES_DIR}/runtime/lib" "-DSDL2_LIB=$<TARGET_LINKER_FILE:SDL2::SDL2>"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/template_guard"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/support/check_template_compiles.cmake)
  set_tests_properties(template_compiles_with_staged_headers PROPERTIES LABELS unit)
endif()

# The game template compiles ffmpeg_decoder.cpp on machines with and without FFmpeg (ADR 0006): the other branch.
add_test(NAME "ffmpeg_decoder builds without FFmpeg"
  COMMAND ${CMAKE_CXX_COMPILER} -std=c++20 -Wall -Wextra -Werror -fsyntax-only -DLR_NO_FFMPEG
          -I${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/runtime/audio/ffmpeg_decoder.cpp)
set_tests_properties("ffmpeg_decoder builds without FFmpeg" PROPERTIES LABELS unit)

# --- GPL tripwire: the binutils disassembler (GPL-2.0-or-later) must stay out of our binaries (ADR 0002) ---
set(_lr_tripwire_bins "$<TARGET_FILE:legacyrecomp>")
foreach(_t legacyrecomp-gui lr_fake_game legacyrecomp-vkprobe)
  if(TARGET ${_t})
    string(APPEND _lr_tripwire_bins "|$<TARGET_FILE:${_t}>")
  endif()
endforeach()
add_test(NAME no_gpl_disassembler_in_binaries
  COMMAND ${CMAKE_COMMAND} "-DNM=${CMAKE_NM}" "-DBINARIES=${_lr_tripwire_bins}"
          "-DRUNTIME_LIB_DIR=${LR_RESOURCES_DIR}/runtime/lib"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/support/check_no_gpl_disassembler.cmake)
set_tests_properties(no_gpl_disassembler_in_binaries PROPERTIES LABELS unit)
add_subdirectory(recomp)

# --- patch mechanism (cmake/LrSubmodulePatches.cmake), XenonRecomp ---
add_test(NAME submodule_patches_mechanism
  COMMAND ${CMAKE_COMMAND} "-DREPO=${CMAKE_SOURCE_DIR}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/submodule_patches"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/support/check_submodule_patches.cmake)
set_tests_properties(submodule_patches_mechanism PROPERTIES LABELS unit)

# --- packaging/appimage/build.sh refuses to start without glslangValidator (Task 16) ---
find_program(LR_BASH bash)
if(LR_BASH)
  add_test(NAME appimage_build_refuses_without_glslangvalidator
    COMMAND ${CMAKE_COMMAND} "-DBASH=${LR_BASH}" "-DSCRIPT=${CMAKE_SOURCE_DIR}/packaging/appimage/build.sh"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/appimage_glslang"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/support/check_appimage_glslang.cmake)
  set_tests_properties(appimage_build_refuses_without_glslangvalidator PROPERTIES LABELS unit)
endif()

# --- cmake/LrSpvEmbed.cmake survives an empty shader list (Task 16 review) ---
add_test(NAME spv_embed_empty_list
  COMMAND ${CMAKE_COMMAND} "-DCMAKE=${CMAKE_COMMAND}" "-DCXX=${CMAKE_CXX_COMPILER}"
          "-DSCRIPT=${CMAKE_SOURCE_DIR}/cmake/LrSpvEmbed.cmake" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/spv_embed_empty"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/support/check_spv_embed_empty.cmake)
set_tests_properties(spv_embed_empty_list PROPERTIES LABELS unit)

# --- tools/frame_stats.py measures a frame without anyone viewing it (Task 22) ---
find_program(LR_PYTHON3 python3)
if(LR_PYTHON3)
  add_test(NAME "frame_stats on a synthetic PNG"
    COMMAND ${LR_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/support/check_frame_stats.py
            ${CMAKE_SOURCE_DIR}/tools/frame_stats.py ${CMAKE_CURRENT_BINARY_DIR}/frame_stats)
  set_tests_properties("frame_stats on a synthetic PNG" PROPERTIES LABELS unit)
  # tools/wav_stats.py judges the game's --audio-wav without anyone listening.
  add_test(NAME "wav_stats on a synthetic WAV"
    COMMAND ${LR_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/support/check_wav_stats.py
            ${CMAKE_SOURCE_DIR}/tools/wav_stats.py ${CMAKE_CURRENT_BINARY_DIR}/wav_stats)
  set_tests_properties("wav_stats on a synthetic WAV" PROPERTIES LABELS unit)
  # tools/func_profile.py: a guest function's instruction classes, never its code (Task 22).
  add_test(NAME "func_profile on a synthetic image"
    COMMAND ${LR_PYTHON3} -I ${CMAKE_CURRENT_SOURCE_DIR}/support/check_func_profile.py
            ${CMAKE_SOURCE_DIR}/tools/func_profile.py ${CMAKE_CURRENT_BINARY_DIR}/func_profile)
  set_tests_properties("func_profile on a synthetic image" PROPERTIES LABELS unit)
else()
  # Never drop them silently: registered as disabled, ctest lists them under "did not run".
  message(WARNING "python3 not found: the frame_stats and func_profile tests are disabled")
  foreach(_lr_py_test "frame_stats on a synthetic PNG" "wav_stats on a synthetic WAV" "func_profile on a synthetic image")
    add_test(NAME "${_lr_py_test}" COMMAND ${CMAKE_COMMAND} -E echo "python3 not found")
    set_tests_properties("${_lr_py_test}" PROPERTIES LABELS unit DISABLED TRUE)
  endforeach()
endif()
