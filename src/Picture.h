#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Turns two drawings of a model, one over black and one over white, into a small see-through picture.
// Nothing here touches the game, so it can be tested on its own.
namespace picture
{
	constexpr int kSize = 160;  // pixels each way in the finished picture

	struct Cut
	{
		std::vector<std::uint8_t> rgba;  // kSize x kSize, empty if there was nothing to see
		int                       covered = 0;  // pixels of the drawing that had something in them
		bool                      clipped = false;  // it ran off the edge of the square that was read
		int                       wide = 0, high = 0;  // of the drawing, before it was made to fit
	};

	// Both are a_side x a_side RGBA. What shows equally over black and white is solid; what lets the
	// background through is not. The colour over black is already multiplied by how solid it is.
	inline Cut CutOut(const std::vector<std::uint8_t>& a_black, const std::vector<std::uint8_t>& a_white, int a_side)
	{
		Cut        out;
		const auto pixels = static_cast<std::size_t>(a_side) * static_cast<std::size_t>(a_side);
		if (a_side < 8 || a_black.size() != pixels * 4 || a_white.size() != pixels * 4) {
			return out;
		}

		std::vector<std::uint8_t> solid(pixels);
		int                       left = a_side, right = -1, top = a_side, bottom = -1;
		for (int y = 0; y < a_side; ++y) {
			for (int x = 0; x < a_side; ++x) {
				const auto at = static_cast<std::size_t>(y) * a_side + x;
				int        through = 255;
				for (int c = 0; c < 3; ++c) {
					through = std::min(through, std::max(0, a_white[at * 4 + c] - a_black[at * 4 + c]));
				}
				solid[at] = static_cast<std::uint8_t>(255 - through);
				if (solid[at] > 12) {
					++out.covered;
					left = std::min(left, x);
					right = std::max(right, x);
					top = std::min(top, y);
					bottom = std::max(bottom, y);
				}
			}
		}
		// Next to nothing means no model was drawn. Everything means the background was not ours to change.
		if (out.covered < 40 || static_cast<std::size_t>(out.covered) > pixels * 97 / 100) {
			return out;
		}
		out.wide = right - left + 1;
		out.high = bottom - top + 1;
		out.clipped = left == 0 || top == 0 || right == a_side - 1 || bottom == a_side - 1;

		// A square round the thing, with a little room, so everything fills its picture alike.
		const double wide = std::max(right - left + 1, bottom - top + 1) * 1.06;
		const double x0 = (left + right + 1) / 2.0 - wide / 2.0;
		const double y0 = (top + bottom + 1) / 2.0 - wide / 2.0;
		const double step = wide / kSize;

		out.rgba.resize(static_cast<std::size_t>(kSize) * kSize * 4);
		for (int y = 0; y < kSize; ++y) {
			for (int x = 0; x < kSize; ++x) {
				const int  fromX = static_cast<int>(std::floor(x0 + x * step));
				const int  fromY = static_cast<int>(std::floor(y0 + y * step));
				const int  toX = std::max(fromX + 1, static_cast<int>(std::floor(x0 + (x + 1) * step)));
				const int  toY = std::max(fromY + 1, static_cast<int>(std::floor(y0 + (y + 1) * step)));
				int        sum[4]{};
				for (int sy = std::max(fromY, 0); sy < std::min(toY, a_side); ++sy) {
					for (int sx = std::max(fromX, 0); sx < std::min(toX, a_side); ++sx) {
						const auto at = static_cast<std::size_t>(sy) * a_side + sx;
						for (int c = 0; c < 3; ++c) {
							sum[c] += a_black[at * 4 + c];
						}
						sum[3] += solid[at];
					}
				}
				const int  count = (toX - fromX) * (toY - fromY);
				const auto to = (static_cast<std::size_t>(y) * kSize + x) * 4;
				const int  alpha = (sum[3] + count / 2) / count;
				if (alpha > 0) {
					for (int c = 0; c < 3; ++c) {
						out.rgba[to + c] = static_cast<std::uint8_t>(std::min(255, (sum[c] * 255 + sum[3] / 2) / sum[3]));
					}
					out.rgba[to + 3] = static_cast<std::uint8_t>(alpha);
				}
			}
		}
		return out;
	}

	// Something long and thin that lies along an edge is turned to lie from corner to corner, as it then comes
	// out half as large again. What pointed up, or right, ends up pointing up and right.
	inline bool Thin(const Cut& a_cut, double a_most)
	{
		return !a_cut.rgba.empty() && std::min(a_cut.wide, a_cut.high) < a_most * std::max(a_cut.wide, a_cut.high);
	}

	inline std::vector<std::uint8_t> Slant(const std::vector<std::uint8_t>& a_rgba, int a_side, int a_outSide, bool a_clockwise, std::uint8_t a_empty)
	{
		std::vector<std::uint8_t> out(static_cast<std::size_t>(a_outSide) * a_outSide * 4, a_empty);
		const double              half = std::sqrt(0.5), sine = a_clockwise ? half : -half;
		const double              from = (a_side - 1) / 2.0, to = (a_outSide - 1) / 2.0;
		for (int y = 0; y < a_outSide; ++y) {
			for (int x = 0; x < a_outSide; ++x) {
				// Where this came from: the turn, undone.
				const double sx = (x - to) * half + (y - to) * sine + from, sy = -(x - to) * sine + (y - to) * half + from;
				const int    x0 = static_cast<int>(std::floor(sx)), y0 = static_cast<int>(std::floor(sy));
				if (x0 < 0 || y0 < 0 || x0 + 1 >= a_side || y0 + 1 >= a_side) {
					continue;
				}
				const double u = sx - x0, v = sy - y0;
				const auto   at = (static_cast<std::size_t>(y0) * a_side + x0) * 4, row = static_cast<std::size_t>(a_side) * 4;
				const auto   put = (static_cast<std::size_t>(y) * a_outSide + x) * 4;
				for (int c = 0; c < 4; ++c) {
					const double top = a_rgba[at + c] * (1 - u) + a_rgba[at + 4 + c] * u;
					const double low = a_rgba[at + row + c] * (1 - u) + a_rgba[at + row + 4 + c] * u;
					out[put + c] = static_cast<std::uint8_t>(top * (1 - v) + low * v + 0.5);
				}
			}
		}
		return out;
	}

	// Lifts a dark picture, as one taken in a cave or at night comes out dark. The curve leaves black and
	// white where they are, and the lift is limited so that dark things stay dark.
	// The curve is Elerium UI's (AlhimikPh, GPL-3.0): f(c) = g*c / (1 + (g-1)*c).
	inline void Brighten(std::vector<std::uint8_t>& a_rgba, double a_target = 0.40, double a_most = 3.0)
	{
		std::array<double, 256> seen{};  // how much of the picture has each brightness
		double                  all = 0.0;
		for (std::size_t i = 0; i + 3 < a_rgba.size(); i += 4) {
			if (a_rgba[i + 3] >= 128) {
				const int light = (54 * a_rgba[i] + 183 * a_rgba[i + 1] + 19 * a_rgba[i + 2]) >> 8;
				seen[static_cast<std::size_t>(light)] += a_rgba[i + 3];
				all += a_rgba[i + 3];
			}
		}
		if (all < 16.0 * 255.0) {
			return;
		}
		const auto curve = [](double a_gain, double a_light) { return a_gain * a_light / (1.0 + (a_gain - 1.0) * a_light); };
		const auto mean = [&](double a_gain) {
			double sum = 0.0;
			for (std::size_t i = 0; i < seen.size(); ++i) {
				sum += seen[i] * curve(a_gain, static_cast<double>(i) / 255.0);
			}
			return sum / all;
		};
		if (mean(1.0) >= a_target) {
			return;
		}
		double low = 1.0, high = a_most;
		for (int i = 0; i < 16; ++i) {
			const double middle = (low + high) / 2.0;
			(mean(middle) < a_target ? low : high) = middle;
		}
		for (std::size_t i = 0; i < a_rgba.size(); ++i) {
			if (i % 4 != 3) {
				a_rgba[i] = static_cast<std::uint8_t>(std::lround(curve(low, a_rgba[i] / 255.0) * 255.0));
			}
		}
	}

	namespace detail
	{
		// Bits go out lowest first, as deflate wants them.
		struct Bits
		{
			std::string   out;
			std::uint32_t held = 0;
			int           count = 0;

			void Put(std::uint32_t a_value, int a_bits)
			{
				held |= a_value << count;
				count += a_bits;
				while (count >= 8) {
					out += static_cast<char>(held & 0xFF);
					held >>= 8;
					count -= 8;
				}
			}
			void Code(std::uint32_t a_code, int a_bits)  // Huffman codes go highest bit first
			{
				std::uint32_t turned = 0;
				for (int i = 0; i < a_bits; ++i) {
					turned |= ((a_code >> i) & 1) << (a_bits - 1 - i);
				}
				Put(turned, a_bits);
			}
			void Symbol(int a_symbol)  // the fixed table
			{
				if (a_symbol < 144) {
					Code(0x30 + a_symbol, 8);
				} else if (a_symbol < 256) {
					Code(0x190 + a_symbol - 144, 9);
				} else if (a_symbol < 280) {
					Code(a_symbol - 256, 7);
				} else {
					Code(0xC0 + a_symbol - 280, 8);
				}
			}
		};

		inline std::string Deflate(const std::vector<std::uint8_t>& a_data)
		{
			constexpr int bases[]{ 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
			constexpr int extras[]{ 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
			constexpr int backBases[]{ 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
				8193, 12289, 16385, 24577 };
			constexpr int backExtras[]{ 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

			Bits bits;
			bits.out = "\x78\x01";
			bits.Put(1, 1);
			bits.Put(1, 2);
			std::vector<int>  latest(1 << 15, -1), before(a_data.size(), -1);
			const int         size = static_cast<int>(a_data.size());
			const auto        hash = [&](int a_at) { return ((a_data[a_at] << 10) ^ (a_data[a_at + 1] << 5) ^ a_data[a_at + 2]) & 0x7FFF; };
			for (int at = 0; at < size;) {
				int best = 0, back = 0;
				if (at + 2 < size) {
					int tries = 48;
					for (int seen = latest[hash(at)]; seen >= 0 && at - seen <= 32768 && tries-- > 0; seen = before[seen]) {
						int length = 0;
						while (length < 258 && at + length < size && a_data[seen + length] == a_data[at + length]) {
							++length;
						}
						if (length > best) {
							best = length;
							back = at - seen;
						}
					}
				}
				const int used = best >= 3 ? best : 1;
				if (best >= 3) {
					int code = 28;
					while (bases[code] > best) {
						--code;
					}
					bits.Symbol(257 + code);
					bits.Put(best - bases[code], extras[code]);
					code = 29;
					while (backBases[code] > back) {
						--code;
					}
					bits.Code(code, 5);
					bits.Put(back - backBases[code], backExtras[code]);
				} else {
					bits.Symbol(a_data[at]);
				}
				for (int i = 0; i < used; ++i, ++at) {
					if (at + 2 < size) {
						const int key = hash(at);
						before[at] = latest[key];
						latest[key] = at;
					}
				}
			}
			bits.Symbol(256);
			if (bits.count > 0) {
				bits.Put(0, 8 - bits.count);
			}
			std::uint32_t a = 1, b = 0;
			for (const auto byte : a_data) {
				a = (a + byte) % 65521;
				b = (b + a) % 65521;
			}
			for (const auto part : { b >> 8, b, a >> 8, a }) {
				bits.out += static_cast<char>(part & 0xFF);
			}
			return bits.out;
		}

		inline std::uint32_t Crc(std::string_view a_text)
		{
			static const auto table = []() {
				std::array<std::uint32_t, 256> made{};
				for (std::uint32_t i = 0; i < 256; ++i) {
					std::uint32_t c = i;
					for (int k = 0; k < 8; ++k) {
						c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
					}
					made[i] = c;
				}
				return made;
			}();
			std::uint32_t c = 0xFFFFFFFFu;
			for (const char byte : a_text) {
				c = table[(c ^ static_cast<std::uint8_t>(byte)) & 0xFF] ^ (c >> 8);
			}
			return ~c;
		}

		inline std::string Four(std::uint32_t a_value)
		{
			return { static_cast<char>(a_value >> 24), static_cast<char>(a_value >> 16), static_cast<char>(a_value >> 8), static_cast<char>(a_value) };
		}

		inline std::string Chunk(const std::string& a_name, const std::string& a_data)
		{
			return Four(static_cast<std::uint32_t>(a_data.size())) + a_name + a_data + Four(Crc(a_name + a_data));
		}
	}

	inline std::string Png(const std::vector<std::uint8_t>& a_rgba)
	{
		constexpr int             row = kSize * 4;
		std::vector<std::uint8_t> lines;
		lines.reserve(static_cast<std::size_t>(row + 1) * kSize);
		const auto at = [&](int a_x, int a_y) { return a_x < 0 || a_y < 0 ? 0 : static_cast<int>(a_rgba[static_cast<std::size_t>(a_y) * row + a_x]); };
		for (int y = 0; y < kSize; ++y) {
			lines.push_back(4);  // each byte as the difference from its best neighbour
			for (int x = 0; x < row; ++x) {
				const int a = at(x - 4, y), b = at(x, y - 1), c = x < 4 ? 0 : at(x - 4, y - 1);
				const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
				lines.push_back(static_cast<std::uint8_t>(at(x, y) - (pa <= pb && pa <= pc ? a : pb <= pc ? b : c)));
			}
		}
		return "\x89PNG\r\n\x1a\n" + detail::Chunk("IHDR", detail::Four(kSize) + detail::Four(kSize) + std::string("\x08\x06\x00\x00\x00", 5)) +
		       detail::Chunk("IDAT", detail::Deflate(lines)) + detail::Chunk("IEND", {});
	}

	// Whole, as we write them: a file cut short is made again.
	inline bool Whole(std::string_view a_png)
	{
		return a_png.size() > 57 && a_png.starts_with("\x89PNG") && a_png.substr(a_png.size() - 8, 4) == "IEND";
	}

	inline std::string Base64(std::string_view a_bytes)
	{
		constexpr auto digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string    out;
		out.reserve((a_bytes.size() + 2) / 3 * 4);
		const auto byte = [&](std::size_t a_at) { return a_at < a_bytes.size() ? static_cast<std::uint8_t>(a_bytes[a_at]) : 0u; };
		for (std::size_t i = 0; i < a_bytes.size(); i += 3) {
			const std::uint32_t three = byte(i) << 16 | byte(i + 1) << 8 | byte(i + 2);
			out += digits[three >> 18 & 63];
			out += digits[three >> 12 & 63];
			out += i + 1 < a_bytes.size() ? digits[three >> 6 & 63] : '=';
			out += i + 2 < a_bytes.size() ? digits[three & 63] : '=';
		}
		return out;
	}
}
