#pragma once

// Sokol, fontstash, stb and the audio decoders, compiled once. afterhours.cpp
// includes this. A game with its own sokol file can include it there instead.
#include "../../config.h"

#define SOKOL_IMPL
#define SOKOL_NO_ENTRY // graphics::run() calls sapp_run() itself

#include <sokol/sokol_app.h>
#include <sokol/sokol_gfx.h>
#include <sokol/sokol_glue.h>
#include <sokol/sokol_log.h>
#include <sokol/sokol_time.h>
#include <sokol/sokol_gl.h>
#include <sokol/sokol_audio.h>

#define FONTSTASH_IMPLEMENTATION
#include <fontstash/fontstash.h>
#include <sokol/sokol_fontstash.h>

#include "image_decode.h" // stb_image, switched on by SOKOL_IMPL

// After stb_image, because stb_vorbis defines an L() that breaks its zlib code.
#define STB_VORBIS_IMPLEMENTATION
#include <stb/stb_vorbis.h>
#undef L
#define DR_MP3_IMPLEMENTATION
#include <stb/dr_mp3.h>

#if defined(SOKOL_METAL)
#ifndef AFTER_HOURS_USE_METAL
#define AFTER_HOURS_USE_METAL
#endif
#include "capture_impl.h"
#elif defined(SOKOL_VULKAN)
#ifndef AFTER_HOURS_USE_VULKAN
#define AFTER_HOURS_USE_VULKAN
#endif
#include "vulkan_device.h"
#include "capture_vulkan.h"
#endif
