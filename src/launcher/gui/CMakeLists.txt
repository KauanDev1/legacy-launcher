# SPDX-License-Identifier: MIT
# SDL-free core (unit-tested); the executable is only built when SDL2 is available (see top-level CMakeLists).
add_library(lr_gui_core STATIC queue_sink.cpp ui_model.cpp brand.cpp brand_png.cpp)
target_include_directories(lr_gui_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(lr_gui_core PUBLIC lr_common lr_pipeline)
# brand_png.cpp: stb_image_write (thirdparty/stb, ADR 0002); a system include, its warnings are not ours.
target_include_directories(lr_gui_core SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
lr_configure_target(lr_gui_core)

if(TARGET imgui)
  add_executable(legacyrecomp-gui main.cpp app.cpp app_controls.cpp app_graphics.cpp app_skins.cpp app_worlds.cpp theme.cpp widgets.cpp)
  target_link_libraries(legacyrecomp-gui PRIVATE lr_gui_core lr_common lr_pipeline imgui SDL2::SDL2)
  lr_configure_target(legacyrecomp-gui)
endif()
