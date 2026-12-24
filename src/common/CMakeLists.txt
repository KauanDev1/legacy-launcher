# SPDX-License-Identifier: MIT
add_library(lr_common STATIC error.cpp log.cpp sha256.cpp sha1.cpp paths.cpp fs_util.cpp controls.cpp graphics.cpp skins.cpp player.cpp)
# src/ is the include root: #include "common/result.h"
target_include_directories(lr_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# skins.cpp: stb_image and stb_image_write (thirdparty/stb, ADR 0002); a system include, its warnings are not ours.
target_include_directories(lr_common SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
lr_configure_target(lr_common)
