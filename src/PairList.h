#pragma once

// The saved pairs of the favourites menu and their form in the save game, with nothing from the game in them.
// A pair stays until the player removes it: losing or unfavouriting what is in it does not.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pairlist
{
	struct Pair
	{
		std::uint32_t id{};
		std::uint32_t right{};  // form ids
		std::uint32_t left{};
		std::string   rightName;  // as carried, so a tempered or enchanted copy is found again
		std::string   leftName;
	};

	constexpr std::size_t kMost = 64;

	class List
	{
	public:
		const std::vector<Pair>& All() const { return pairs; }

		const Pair* Find(std::uint32_t a_id) const
		{
			const auto found = std::find_if(pairs.begin(), pairs.end(), [&](const Pair& p) { return p.id == a_id; });
			return found == pairs.end() ? nullptr : &*found;
		}

		const Pair* Match(const Pair& a_hands) const
		{
			const auto found = std::find_if(pairs.begin(), pairs.end(), [&](const Pair& p) {
				return p.right == a_hands.right && p.left == a_hands.left && p.rightName == a_hands.rightName && p.leftName == a_hands.leftName;
			});
			return found == pairs.end() ? nullptr : &*found;
		}

		// False if it is already saved, or the list is full.
		bool Add(Pair a_pair)
		{
			if (Match(a_pair) || pairs.size() >= kMost) return false;
			a_pair.id = 1;
			for (const auto& p : pairs) a_pair.id = std::max(a_pair.id, p.id + 1);
			pairs.push_back(std::move(a_pair));
			return true;
		}

		bool Remove(std::uint32_t a_id) { return std::erase_if(pairs, [&](const Pair& p) { return p.id == a_id; }) > 0; }
		void Clear() { pairs.clear(); }

		std::vector<std::uint8_t> Pack() const
		{
			std::vector<std::uint8_t> out;
			const auto number = [&](std::uint32_t a_value) {
				for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(a_value >> (8 * i)));
			};
			const auto text = [&](const std::string& a_text) {
				number(static_cast<std::uint32_t>(a_text.size()));
				out.insert(out.end(), a_text.begin(), a_text.end());
			};
			number(static_cast<std::uint32_t>(pairs.size()));
			for (const auto& p : pairs) {
				number(p.id);
				number(p.right);
				number(p.left);
				text(p.rightName);
				text(p.leftName);
			}
			return out;
		}

		// a_resolve maps a saved form id to this load order, or 0. A damaged record keeps what was read whole.
		template <class Resolve>
		void Unpack(const std::vector<std::uint8_t>& a_data, Resolve a_resolve)
		{
			pairs.clear();
			std::size_t at = 0;
			bool        ok = true;
			const auto  number = [&]() -> std::uint32_t {
				if (a_data.size() - at < 4) {
					ok = false;
					return 0;
				}
				std::uint32_t value = 0;
				for (int i = 0; i < 4; ++i) value |= static_cast<std::uint32_t>(a_data[at++]) << (8 * i);
				return value;
			};
			const auto text = [&]() {
				const auto length = number();
				if (!ok || a_data.size() - at < length) {
					ok = false;
					return std::string{};
				}
				std::string value(a_data.begin() + at, a_data.begin() + at + length);
				at += length;
				return value;
			};
			const auto count = std::min<std::size_t>(number(), kMost);
			for (std::size_t i = 0; ok && i < count; ++i) {
				Pair p;
				p.id = number();
				p.right = number();
				p.left = number();
				p.rightName = text();
				p.leftName = text();
				if (!ok) break;
				p.right = a_resolve(p.right);
				p.left = a_resolve(p.left);
				pairs.push_back(std::move(p));
			}
		}

	private:
		std::vector<Pair> pairs;
	};
}
