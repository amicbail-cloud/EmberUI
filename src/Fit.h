#pragma once

// How a piece of armour hangs from the hip: its longest side straight down and its flattest against you. Nothing from
// the game in here, so it can be checked on its own.

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace fit
{
	using Vec = std::array<float, 3>;
	using Mat = std::array<Vec, 3>;  // rows

	inline float Dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
	inline Vec   Times(const Vec& a, float b) { return { a[0] * b, a[1] * b, a[2] * b }; }
	inline Vec   Plus(const Vec& a, const Vec& b) { return { a[0] + b[0], a[1] + b[1], a[2] + b[2] }; }
	inline Vec   Cross(const Vec& a, const Vec& b) { return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }; }
	inline Vec   Turn(const Mat& m, const Vec& v) { return { Dot(m[0], v), Dot(m[1], v), Dot(m[2], v) }; }

	// The game's way of turning by three angles, in degrees.
	inline Mat FromAngles(const Vec& a_degrees)
	{
		constexpr float k = 3.14159265f / 180.0f;
		const float     cx = std::cos(a_degrees[0] * k), sx = std::sin(a_degrees[0] * k), cy = std::cos(a_degrees[1] * k), sy = std::sin(a_degrees[1] * k),
		            cz = std::cos(a_degrees[2] * k), sz = std::sin(a_degrees[2] * k);
		return { { { cy * cz, cy * sz, -sy }, { sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy }, { cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy } } };
	}

	inline Vec ToAngles(const Mat& m)
	{
		constexpr float k = 180.0f / 3.14159265f;
		const float     s = std::clamp(-m[0][2], -1.0f, 1.0f);
		if (std::abs(s) > 0.99999f) return { std::atan2(s > 0 ? m[1][0] : -m[1][0], m[1][1]) * k, std::asin(s) * k, 0.0f };
		return { std::atan2(m[1][2], m[2][2]) * k, std::asin(s) * k, std::atan2(m[0][1], m[0][0]) * k };
	}

	// The directions a shape is longest and flattest in, as the ones it is spread out most and least along.
	inline Mat Axes(const std::vector<Vec>& a_points)
	{
		Vec mean{};
		for (const auto& p : a_points) mean = Plus(mean, Times(p, 1.0f / static_cast<float>(a_points.size())));
		float a[3][3]{}, v[3][3]{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
		for (const auto& p : a_points) {
			for (int i = 0; i < 3; ++i) {
				for (int j = 0; j < 3; ++j) a[i][j] += (p[i] - mean[i]) * (p[j] - mean[j]) / static_cast<float>(a_points.size());
			}
		}
		for (int sweep = 0; sweep < 30; ++sweep) {
			for (int p = 0; p < 2; ++p) {
				for (int q = p + 1; q < 3; ++q) {
					if (std::abs(a[p][q]) < 1e-7f) continue;
					const float theta = (a[q][q] - a[p][p]) / (2.0f * a[p][q]);
					const float t = (theta >= 0 ? 1.0f : -1.0f) / (std::abs(theta) + std::sqrt(theta * theta + 1.0f));
					const float c = 1.0f / std::sqrt(t * t + 1.0f), s = t * c;
					for (int k = 0; k < 3; ++k) {
						const float x = a[k][p], y = a[k][q];
						a[k][p] = c * x - s * y;
						a[k][q] = s * x + c * y;
					}
					for (int k = 0; k < 3; ++k) {
						const float x = a[p][k], y = a[q][k];
						a[p][k] = c * x - s * y;
						a[q][k] = s * x + c * y;
					}
					for (int k = 0; k < 3; ++k) {
						const float x = v[k][p], y = v[k][q];
						v[k][p] = c * x - s * y;
						v[k][q] = s * x + c * y;
					}
				}
			}
		}
		std::array<int, 3> order{ 0, 1, 2 };
		std::sort(order.begin(), order.end(), [&](int x, int y) { return a[x][x] > a[y][y]; });
		Mat out;
		for (int i = 0; i < 3; ++i) out[i] = { v[0][order[i]], v[1][order[i]], v[2][order[i]] };
		return out;  // longest first
	}

	// Which way up a chest piece goes. Shoulder plates can make one wider than it is tall, so its longest side says
	// nothing. Its left matches its right, though, and up is the way across from that. a_flat: through it, front to back.
	inline Vec Height(const std::vector<Vec>& a_points, const Vec& a_flat)
	{
		Vec mean{};
		for (const auto& p : a_points) mean = Plus(mean, Times(p, 1.0f / static_cast<float>(a_points.size())));
		// Starting from the model's own side to side, which is nearly always the one.
		Vec one = Plus(Vec{ 1, 0, 0 }, Times(a_flat, -a_flat[0]));
		if (Dot(one, one) < 0.1f) one = Plus(Vec{ 0, 1, 0 }, Times(a_flat, -a_flat[1]));
		one = Times(one, 1.0f / std::sqrt(Dot(one, one)));
		const Vec  two = Cross(a_flat, one);
		const auto step = std::max<std::size_t>(1, a_points.size() / 300);
		const auto side = [&](float a_degrees) {
			const float r = a_degrees * 3.14159265f / 180.0f;
			return Plus(Times(one, std::cos(r)), Times(two, std::sin(r)));
		};
		// How far each point's reflection is from the nearest real one, on average.
		const auto uneven = [&](const Vec& a_side) {
			float low = 1e9f, high = -1e9f, sum = 0.0f;
			int   count = 0;
			for (const auto& p : a_points) {
				low = std::min(low, Dot(p, a_side));
				high = std::max(high, Dot(p, a_side));
			}
			const float middle = (low + high) * 0.5f;
			for (std::size_t i = 0; i < a_points.size(); i += step) {
				const Vec other = Plus(a_points[i], Times(a_side, 2.0f * (middle - Dot(a_points[i], a_side))));
				float     nearest = 1e9f;
				for (std::size_t j = 0; j < a_points.size(); j += step) {
					const Vec off = Plus(a_points[j], Times(other, -1.0f));
					nearest = std::min(nearest, Dot(off, off));
				}
				sum += std::sqrt(nearest);
				++count;
			}
			return sum / static_cast<float>(count);
		};
		float best = 0.0f, least = uneven(side(0.0f)) * 0.75f;  // another has to be clearly better
		for (int at = 5; at < 180; at += 5) {
			if (const float now = uneven(side(static_cast<float>(at))); now < least) {
				least = now;
				best = static_cast<float>(at);
			}
		}
		return Cross(a_flat, side(best));
	}

	struct Place
	{
		Vec   position{}, angles{};
		float scale{ 1.0f };
	};

	inline Mat Times(const Mat& a, const Mat& b)
	{
		Mat out{};
		for (int i = 0; i < 3; ++i) {
			for (int j = 0; j < 3; ++j) out[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
		}
		return out;
	}

	// The turn about the upright that takes one way round the hips to another.
	inline Mat Round(const Vec& a_from, const Vec& a_to)
	{
		const float by = std::atan2(a_to[1], a_to[0]) - std::atan2(a_from[1], a_from[0]);
		return { { { std::cos(by), -std::sin(by), 0 }, { std::sin(by), std::cos(by), 0 }, { 0, 0, 1 } } };
	}

	// Stands a bottle up. Some models lie on their side, and then the longest way is up, with the narrow end on top.
	inline Mat Upright(const std::vector<Vec>& a_points)
	{
		Vec low{ 1e9f, 1e9f, 1e9f }, high{ -1e9f, -1e9f, -1e9f };
		for (const auto& p : a_points) {
			for (int i = 0; i < 3; ++i) {
				low[i] = std::min(low[i], p[i]);
				high[i] = std::max(high[i], p[i]);
			}
		}
		const Mat still{ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };
		if (high[2] - low[2] >= 0.95f * std::max(high[0] - low[0], high[1] - low[1])) return still;
		const Mat axes = Axes(a_points);
		Vec       up = axes[0];
		float     from = 1e9f, to = -1e9f;
		Vec       mean{};
		for (const auto& p : a_points) {
			from = std::min(from, Dot(p, up));
			to = std::max(to, Dot(p, up));
			mean = Plus(mean, Times(p, 1.0f / static_cast<float>(a_points.size())));
		}
		float wide[2]{};  // how far out the last quarter goes at either end
		for (const auto& p : a_points) {
			const float at = (Dot(p, up) - from) / (to - from);
			if (at > 0.25f && at < 0.75f) continue;
			const Vec off = Plus(p, Times(mean, -1.0f));
			const Vec out = Plus(off, Times(up, -Dot(off, up)));
			wide[at > 0.5f] = std::max(wide[at > 0.5f], std::sqrt(Dot(out, out)));
		}
		if (wide[1] > wide[0]) up = Times(up, -1.0f);
		const Vec side = axes[1];
		return { side, Cross(up, side), up };
	}

	// Puts it there with its back that far out and its top that high, in the middle from side to side.
	inline Place Against(const std::vector<Vec>& a_points, const Mat& a_turn, const Vec& a_out, float a_gap, float a_top, float a_scale)
	{
		const Vec up{ 0, 0, 1 }, across = Cross(a_out, up);
		Vec       low{ 1e9f, 1e9f, 1e9f }, high{ -1e9f, -1e9f, -1e9f };
		for (const auto& p : a_points) {
			const Vec at = Times(Turn(a_turn, p), a_scale);
			const Vec in{ Dot(at, a_out), Dot(at, across), at[2] };
			for (int i = 0; i < 3; ++i) {
				low[i] = std::min(low[i], in[i]);
				high[i] = std::max(high[i], in[i]);
			}
		}
		return { Plus(Plus(Times(a_out, a_gap - low[0]), Times(across, -(low[1] + high[1]) * 0.5f)), Times(up, a_top - high[2])), ToAngles(a_turn), a_scale };
	}

	// a_out: away from the hip. a_gap: how far from the middle of the hips its back is. a_top: how high its top is.
	// a_base: the turn it is taken from, which decides which end is up and which side is seen. a_tip: that turn has the
	// end that should hang down pointing away from you. a_even: hang it by its height and not its longest side.
	inline Place Hang(const std::vector<Vec>& a_points, const Mat& a_base, const Vec& a_out, bool a_tip, float a_gap, float a_top, float a_lean, float a_scale, bool a_even = false)
	{
		const Mat   axes = Axes(a_points);
		const Vec   up{ 0, 0, 1 };
		const Vec   down = a_tip ? a_out : Vec{ 0, 0, -1 };  // where these are, as it is turned to begin with
		const Vec   seen = a_tip ? up : a_out;
		Vec         flat = axes[2], length = a_even ? Height(a_points, flat) : axes[0];
		if (Dot(Turn(a_base, length), down) > 0) length = Times(length, -1.0f);
		if (Dot(Turn(a_base, flat), seen) < 0) flat = Times(flat, -1.0f);
		constexpr float k = 3.14159265f / 180.0f;
		const Vec       across = Cross(a_out, up);
		// Leaned to one side or the other, still flat against the hip.
		const Vec top = Plus(Times(up, std::cos(a_lean * k)), Times(across, std::sin(a_lean * k)));
		const Vec side = Cross(flat, length), to = Cross(a_out, top);
		Mat       turn;
		for (int i = 0; i < 3; ++i) {
			for (int j = 0; j < 3; ++j) turn[i][j] = a_out[i] * flat[j] + top[i] * length[j] + to[i] * side[j];
		}
		return Against(a_points, turn, a_out, a_gap, a_top, a_scale);
	}
}
