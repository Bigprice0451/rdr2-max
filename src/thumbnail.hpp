// Turns a screen capture (ReShade's effect_runtime::capture_screenshot, in
// the back buffer's own pixel format) into a small sRGB RGBA8 thumbnail.
//
// RDR2's back buffer is 8-bit sRGB in SDR and 10-bit (BT.2020 + PQ, "HDR10")
// in HDR; FP16 scRGB is handled too. Each thumbnail pixel averages a grid of
// up to 4x4 samples of its source area in linear light, then HDR is tone
// mapped (paper white 203 nits) and everything is encoded as sRGB, so HDR
// captures don't come out washed out. Sampling instead of reading every
// pixel keeps a 4K capture to well under a million samples.
//
// Portable C++17, unit-tested on Linux.
#pragma once

#include "save_library.hpp"
#include <cstdint>

namespace rdr2max::thumbnail
{
	enum class PixelFormat
	{
		Rgba8,   // R, G, B, A bytes (sRGB)
		Bgra8,   // B, G, R, A bytes (sRGB)
		Rgb10a2, // u32 LE: R bits 0-9, G 10-19, B 20-29 (HDR10 PQ)
		Bgr10a2, // u32 LE: B bits 0-9, G 10-19, R 20-29 (HDR10 PQ)
		Rgba16f, // four IEEE half floats (scRGB, linear, 1.0 = 80 nits)
	};

	unsigned bytes_per_pixel(PixelFormat format);

	inline constexpr uint32_t kMaxWidth = 320;
	inline constexpr uint32_t kMaxHeight = 180;

	// `pixels` holds width * height * bytes_per_pixel(format) bytes, rows
	// packed. Fits within max_w x max_h keeping the aspect ratio, never
	// upscales. Returns an invalid (empty) thumbnail for bad input.
	save_library::Thumbnail make(const uint8_t *pixels, uint32_t width, uint32_t height, PixelFormat format,
		uint32_t max_w = kMaxWidth, uint32_t max_h = kMaxHeight);
}
