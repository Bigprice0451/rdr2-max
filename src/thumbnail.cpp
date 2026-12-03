#include "thumbnail.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace rdr2max::thumbnail
{
	namespace
	{
		constexpr uint32_t kSamplesPerAxis = 4;
		constexpr float kPaperWhiteNits = 203.0f; // ITU-R BT.2408 reference white
		constexpr float kScRgbNits = 80.0f;       // scRGB 1.0

		struct Linear { float r, g, b; }; // linear light, 1.0 = SDR white

		float srgb_to_linear(float v)
		{
			return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
		}

		uint8_t linear_to_srgb8(float v)
		{
			v = std::clamp(v, 0.0f, 1.0f);
			const float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
			return static_cast<uint8_t>(std::lround(s * 255.0f));
		}

		// SMPTE ST 2084 (PQ) code value 0..1 -> nits.
		float pq_to_nits(float e)
		{
			constexpr float m1 = 2610.0f / 16384.0f, m2 = 2523.0f / 4096.0f * 128.0f;
			constexpr float c1 = 3424.0f / 4096.0f, c2 = 2413.0f / 4096.0f * 32.0f, c3 = 2392.0f / 4096.0f * 32.0f;
			const float p = std::pow(std::max(e, 0.0f), 1.0f / m2);
			return 10000.0f * std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
		}

		float half_to_float(uint16_t h)
		{
			const uint32_t sign = (h >> 15) & 1, exponent = (h >> 10) & 0x1f, mantissa = h & 0x3ff;
			float value;
			if (exponent == 0)
				value = std::ldexp(static_cast<float>(mantissa), -24);
			else if (exponent == 31)
				value = mantissa ? 0.0f : 65504.0f; // NaN -> 0, inf -> max
			else
				value = std::ldexp(static_cast<float>(mantissa | 0x400), static_cast<int>(exponent) - 25);
			return sign ? -value : value;
		}

		// Lookup tables: 8-bit sRGB and 10-bit PQ code values -> linear
		// (1.0 = paper white for PQ).
		const std::array<float, 256> &srgb8_table()
		{
			static const std::array<float, 256> table = [] {
				std::array<float, 256> t {};
				for (int i = 0; i < 256; ++i)
					t[i] = srgb_to_linear(i / 255.0f);
				return t;
			}();
			return table;
		}

		const std::array<float, 1024> &pq10_table()
		{
			static const std::array<float, 1024> table = [] {
				std::array<float, 1024> t {};
				for (int i = 0; i < 1024; ++i)
					t[i] = pq_to_nits(i / 1023.0f) / kPaperWhiteNits;
				return t;
			}();
			return table;
		}

		// BT.2020 -> BT.709 primaries (linear).
		Linear bt2020_to_bt709(Linear c)
		{
			return { 1.6605f * c.r - 0.5876f * c.g - 0.0728f * c.b,
				-0.1246f * c.r + 1.1329f * c.g - 0.0083f * c.b,
				-0.0182f * c.r - 0.1006f * c.g + 1.1187f * c.b };
		}

		uint32_t read_u32(const uint8_t *p)
		{
			return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
		}

		Linear sample(const uint8_t *p, PixelFormat format)
		{
			switch (format)
			{
			case PixelFormat::Rgba8: { const auto &t = srgb8_table(); return { t[p[0]], t[p[1]], t[p[2]] }; }
			case PixelFormat::Bgra8: { const auto &t = srgb8_table(); return { t[p[2]], t[p[1]], t[p[0]] }; }
			case PixelFormat::Rgb10a2:
			case PixelFormat::Bgr10a2:
			{
				const auto &t = pq10_table();
				const uint32_t v = read_u32(p);
				const float lo = t[v & 0x3ff], mid = t[(v >> 10) & 0x3ff], hi = t[(v >> 20) & 0x3ff];
				return format == PixelFormat::Rgb10a2 ? Linear { lo, mid, hi } : Linear { hi, mid, lo };
			}
			case PixelFormat::Rgba16f:
			{
				uint16_t h[3];
				std::memcpy(h, p, sizeof(h));
				const float scale = kScRgbNits / kPaperWhiteNits;
				return { half_to_float(h[0]) * scale, half_to_float(h[1]) * scale, half_to_float(h[2]) * scale };
			}
			}
			return { 0, 0, 0 };
		}

		bool is_hdr(PixelFormat format) { return format != PixelFormat::Rgba8 && format != PixelFormat::Bgra8; }

		// Extended Reinhard on luminance (white point 4x paper white): SDR-range
		// values stay close to their original, highlights roll off.
		Linear tone_map(Linear c)
		{
			constexpr float white = 4.0f;
			const float luminance = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
			if (luminance <= 0.0f)
				return { 0, 0, 0 };
			const float mapped = luminance * (1.0f + luminance / (white * white)) / (1.0f + luminance);
			const float scale = mapped / luminance;
			return { c.r * scale, c.g * scale, c.b * scale };
		}
	}

	unsigned bytes_per_pixel(PixelFormat format)
	{
		return format == PixelFormat::Rgba16f ? 8 : 4;
	}

	save_library::Thumbnail make(const uint8_t *pixels, uint32_t width, uint32_t height, PixelFormat format, uint32_t max_w, uint32_t max_h)
	{
		save_library::Thumbnail thumb;
		if (pixels == nullptr || width == 0 || height == 0 || max_w == 0 || max_h == 0)
			return thumb;
		const double scale = std::min({ static_cast<double>(max_w) / width, static_cast<double>(max_h) / height, 1.0 });
		thumb.width = std::max<uint32_t>(1, static_cast<uint32_t>(width * scale));
		thumb.height = std::max<uint32_t>(1, static_cast<uint32_t>(height * scale));
		thumb.rgba.resize(size_t(thumb.width) * thumb.height * 4);
		const unsigned bpp = bytes_per_pixel(format);
		const bool hdr = is_hdr(format);

		for (uint32_t ty = 0; ty < thumb.height; ++ty)
		{
			const uint32_t y0 = static_cast<uint32_t>(uint64_t(ty) * height / thumb.height);
			const uint32_t y1 = std::max(y0 + 1, static_cast<uint32_t>(uint64_t(ty + 1) * height / thumb.height));
			const uint32_t ny = std::min(kSamplesPerAxis, y1 - y0);
			for (uint32_t tx = 0; tx < thumb.width; ++tx)
			{
				const uint32_t x0 = static_cast<uint32_t>(uint64_t(tx) * width / thumb.width);
				const uint32_t x1 = std::max(x0 + 1, static_cast<uint32_t>(uint64_t(tx + 1) * width / thumb.width));
				const uint32_t nx = std::min(kSamplesPerAxis, x1 - x0);
				Linear sum { 0, 0, 0 };
				// Evenly spaced samples inside the source box (all of it when small).
				for (uint32_t sy = 0; sy < ny; ++sy)
				{
					const uint32_t y = y0 + (y1 - y0) * (2 * sy + 1) / (2 * ny);
					for (uint32_t sx = 0; sx < nx; ++sx)
					{
						const uint32_t x = x0 + (x1 - x0) * (2 * sx + 1) / (2 * nx);
						const Linear c = sample(pixels + (size_t(y) * width + x) * bpp, format);
						sum.r += c.r;
						sum.g += c.g;
						sum.b += c.b;
					}
				}
				const float n = static_cast<float>(nx * ny);
				Linear c { sum.r / n, sum.g / n, sum.b / n };
				if (format == PixelFormat::Rgb10a2 || format == PixelFormat::Bgr10a2)
					c = bt2020_to_bt709(c);
				if (hdr)
					c = tone_map(c);
				uint8_t *out = &thumb.rgba[(size_t(ty) * thumb.width + tx) * 4];
				out[0] = linear_to_srgb8(c.r);
				out[1] = linear_to_srgb8(c.g);
				out[2] = linear_to_srgb8(c.b);
				out[3] = 255;
			}
		}
		return thumb;
	}
}
