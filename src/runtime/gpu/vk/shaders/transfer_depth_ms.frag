// SPDX-License-Identifier: MIT
#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_ARB_shader_stencil_export : require
#define SOURCE_MS 1
#define STENCIL_EXPORT 1
#include "transfer_depth_body.glsl"
