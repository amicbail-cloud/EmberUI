#pragma once

// The layout of the Packed style and the carrying rules of Hardcore, with nothing from the game in them, so they can be checked on their own.

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rules
{
	enum class Kind
	{
		kDagger,
		kSword,
		kAxe,
		kMace,
		kGreatsword,
		kBattleaxe,
		kStaff,
		kBow,
		kCrossbow,
		kTorch,
		kShield,
		kAmmo,
		kBody,
		kHead,
		kHands,
		kFeet,
		kJewellery,
		kPotion,
		kFood,
		kBook,
		kScroll,
		kSoulGem,
		kIngot,
		kHeavy,  // other things of some bulk
		kSmall,
		kNoRoom  // gold, keys, lockpicks and quest items take none
	};

	struct Size
	{
		int w;
		int h;
	};

	inline Size SizeOf(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kDagger: return { 1, 2 };
		case Kind::kSword: return { 1, 4 };
		case Kind::kAxe:
		case Kind::kMace: return { 2, 3 };
		case Kind::kGreatsword:
		case Kind::kBattleaxe: return { 2, 5 };
		case Kind::kStaff: return { 1, 5 };
		case Kind::kBow: return { 2, 4 };
		case Kind::kCrossbow:
		case Kind::kShield: return { 3, 3 };
		case Kind::kTorch:
		case Kind::kAmmo: return { 1, 3 };
		case Kind::kBody: return { 3, 4 };
		case Kind::kHead:
		case Kind::kHands:
		case Kind::kFeet:
		case Kind::kBook:
		case Kind::kHeavy: return { 2, 2 };
		case Kind::kPotion:
		case Kind::kScroll:
		case Kind::kSoulGem: return { 1, 2 };
		case Kind::kFood:
		case Kind::kIngot: return { 2, 1 };
		case Kind::kNoRoom: return { 0, 0 };
		default: return { 1, 1 };
		}
	}

	// Weapons and armour take room copy by copy; everything else takes one place per kind of thing.
	inline bool Stacks(Kind a_kind) { return !(a_kind <= Kind::kShield || (a_kind >= Kind::kBody && a_kind <= Kind::kFeet)); }

	// ---------- the grid ----------

	struct Tile
	{
		std::uint64_t key;  // stays the same from one reading to the next
		Kind          kind;
	};

	struct Spot
	{
		int  x{};
		int  y{};
		bool turned{};
	};

	using Spots = std::map<std::uint64_t, Spot>;

	class Grid
	{
	public:
		Grid(int a_width, int a_height) :
			width(a_width), height(a_height), used(static_cast<std::size_t>(a_width * a_height), false) {}

		bool Fits(int a_x, int a_y, Size a_size) const
		{
			if (a_x < 0 || a_y < 0 || a_x + a_size.w > width || a_y + a_size.h > height) return false;
			for (int y = a_y; y < a_y + a_size.h; ++y) {
				for (int x = a_x; x < a_x + a_size.w; ++x) {
					if (used[static_cast<std::size_t>(y * width + x)]) return false;
				}
			}
			return true;
		}

		void Fill(int a_x, int a_y, Size a_size)
		{
			for (int y = a_y; y < a_y + a_size.h; ++y) {
				for (int x = a_x; x < a_x + a_size.w; ++x) {
					used[static_cast<std::size_t>(y * width + x)] = true;
					++filled;
				}
			}
		}

		bool Place(Size a_size, Spot& a_out)
		{
			for (const bool turned : { false, true }) {
				const Size size = turned ? Size{ a_size.h, a_size.w } : a_size;
				for (int y = 0; y < height; ++y) {
					for (int x = 0; x < width; ++x) {
						if (Fits(x, y, size)) {
							Fill(x, y, size);
							a_out = { x, y, turned };
							return true;
						}
					}
				}
			}
			return false;
		}

		int Filled() const { return filled; }

	private:
		int               width;
		int               height;
		int               filled{};
		std::vector<bool> used;
	};

	inline Size Turned(Size a_size, bool a_turned) { return a_turned ? Size{ a_size.h, a_size.w } : a_size; }

	// Puts every tile in the grid, keeping those in a_spots where they were. Returns what does not fit.
	inline std::vector<std::uint64_t> Pack(const std::vector<Tile>& a_tiles, int a_width, int a_height, Spots& a_spots)
	{
		Grid                      grid(a_width, a_height);
		Spots                     placed;
		std::vector<const Tile*>  rest;
		for (const auto& tile : a_tiles) {
			const auto found = a_spots.find(tile.key);
			if (found != a_spots.end()) {
				const Size size = Turned(SizeOf(tile.kind), found->second.turned);
				if (grid.Fits(found->second.x, found->second.y, size)) {
					grid.Fill(found->second.x, found->second.y, size);
					placed[tile.key] = found->second;
					continue;
				}
			}
			rest.push_back(&tile);
		}
		std::stable_sort(rest.begin(), rest.end(), [](const Tile* a, const Tile* b) {
			const Size x = SizeOf(a->kind), y = SizeOf(b->kind);
			return x.w * x.h != y.w * y.h ? x.w * x.h > y.w * y.h : a->key < b->key;
		});
		std::vector<std::uint64_t> over;
		for (const auto* tile : rest) {
			Spot spot;
			if (grid.Place(SizeOf(tile->kind), spot)) {
				placed[tile->key] = spot;
			} else {
				over.push_back(tile->key);
			}
		}
		a_spots = std::move(placed);
		return over;
	}

	// Whether the new tiles can join what is already carried: in the gaps, or by packing it all afresh.
	// Old things that already did not fit are not counted against the new ones.
	inline std::vector<std::uint64_t> Arrive(const std::vector<Tile>& a_old, const std::vector<Tile>& a_new, int a_width, int a_height, Spots& a_spots)
	{
		std::vector<Tile> kept = a_old;
		const auto        already = Pack(kept, a_width, a_height, a_spots);
		std::erase_if(kept, [&](const Tile& a_tile) { return std::find(already.begin(), already.end(), a_tile.key) != already.end(); });
		std::vector<std::uint64_t> refused;
		for (const auto& tile : a_new) {
			kept.push_back(tile);
			Spots trial = a_spots;
			if (Pack(kept, a_width, a_height, trial).empty()) {
				a_spots = std::move(trial);
				continue;
			}
			trial.clear();
			if (Pack(kept, a_width, a_height, trial).empty()) {
				a_spots = std::move(trial);
				continue;
			}
			kept.pop_back();
			refused.push_back(tile.key);
		}
		return refused;
	}

	// ---------- the stow slots of Hardcore, as Immersive Equipment Displays has them ----------

	enum Slot
	{
		kBack1,
		kBack2,
		kBowSlot,
		kShieldSlot,
		kQuiver,
		kHipL,
		kHipR,
		kDagL,
		kDagR,
		kHelm,  // one piece of armour of any kind, on the belt. Hardcore has no such place: armour hangs on the hips
		kSlots
	};

	inline bool apart = false;  // Hardcore: armour takes a hip, in place of a weapon, and arrows are kept in a row of their own

	// Hardcore's rows under the pouch.
	inline constexpr int kBottles = 10;     // potions and poisons, each on its own
	inline constexpr int kArrowKinds = 10;  // kinds of arrows and bolts,
	inline constexpr int kArrows = 100;     // and how many of each

	// How many more of it there is room for. a_total: bottles there are, or kinds of arrows. a_same: of this kind.
	inline int RowRoom(Kind a_kind, int a_total, int a_same, int a_count)
	{
		if (a_kind == Kind::kPotion) return std::clamp(kBottles - a_total, 0, a_count);
		if (a_kind != Kind::kAmmo) return a_count;
		return a_same > 0 ? std::clamp(kArrows - a_same, 0, a_count) : a_total < kArrowKinds ? std::min(a_count, kArrows) : 0;
	}

	inline const char* SlotName(int a_slot)
	{
		static const char* names[kSlots]{ "back1", "back2", "bow", "shield", "ammo", "hipL", "hipR", "dagL", "dagR", "helm" };
		return names[a_slot];
	}

	inline std::vector<int> SlotsFor(Kind a_kind)
	{
		switch (a_kind) {
		case Kind::kSword:
		case Kind::kAxe:
		case Kind::kMace: return { kHipL, kHipR };
		case Kind::kTorch: return { kHipR };
		case Kind::kDagger: return { kDagL, kDagR };
		case Kind::kGreatsword:
		case Kind::kBattleaxe:
		case Kind::kStaff: return { kBack1, kBack2 };
		case Kind::kBow:
		case Kind::kCrossbow: return { kBowSlot };
		case Kind::kShield: return { kShieldSlot };
		case Kind::kAmmo: return apart ? std::vector<int>{} : std::vector<int>{ kQuiver };
		// A helmet hangs well on the right, and the rest on the left.
		case Kind::kHead: return { apart ? kHipR : kHelm };
		case Kind::kBody:
		case Kind::kHands:
		case Kind::kFeet: return { apart ? kHipL : kHelm };
		default: return {};
		}
	}

	inline bool IsGear(Kind a_kind) { return a_kind <= Kind::kAmmo; }
	inline bool IsArmour(Kind a_kind) { return a_kind >= Kind::kBody && a_kind <= Kind::kFeet; }
	inline bool Stows(Kind a_kind) { return IsGear(a_kind) || IsArmour(a_kind); }  // has a slot it can go in

	// ---------- what it all does to your speed in Hardcore ----------

	// How much of a burden a thing is, by its size. Armour on the belt is awkward whatever it is.
	inline int Burden(Kind a_kind, bool a_worn)
	{
		switch (a_kind) {
		case Kind::kDagger:
		case Kind::kAmmo:
		case Kind::kTorch: return 1;
		case Kind::kGreatsword:
		case Kind::kBattleaxe: return 3;
		case Kind::kBody: return a_worn ? 3 : 2;
		case Kind::kHead:
		case Kind::kHands:
		case Kind::kFeet: return a_worn ? 1 : 2;
		default: return IsGear(a_kind) ? 2 : 0;
		}
	}

	inline constexpr int kFreely = 10;  // a full set of armour, a sword and a shield

	// How much slower, in whole percent. Fifteen points over is 30 at 100 stamina, 20 at 200 and 15 at 300.
	inline int Slowdown(int a_points, float a_stamina, int a_strength)
	{
		const float most = 60.0f / (1.0f + std::max(a_stamina, 100.0f) / 100.0f);
		const float slow = most * static_cast<float>(std::max(0, a_points - kFreely)) / 15.0f * static_cast<float>(a_strength) / 100.0f;
		return std::min(static_cast<int>(slow + 0.5f), 75);
	}

	// Something that wants a slot. Lower ranks choose first.
	struct Hang
	{
		std::uint64_t key;   // the top part is what kind of thing it is, the bottom byte which copy
		Kind          kind;
		int           rank;
	};

	struct Stowed
	{
		std::uint64_t slot[kSlots]{};  // the key hung there, or 0

		// Everything goes back to the slot it had, then the rest take what is left. Returns those with no slot, in order.
		std::vector<std::uint64_t> Fill(std::vector<Hang> a_things, const std::uint32_t (&a_had)[kSlots])
		{
			std::stable_sort(a_things.begin(), a_things.end(), [](const Hang& a, const Hang& b) { return a.rank < b.rank; });
			std::vector<Hang> rest;
			for (const auto& thing : a_things) {
				bool home = false;
				for (const int i : SlotsFor(thing.kind)) {
					if (!slot[i] && a_had[i] && a_had[i] == static_cast<std::uint32_t>(thing.key >> 8)) {
						slot[i] = thing.key;
						home = true;
						break;
					}
				}
				if (!home) rest.push_back(thing);
			}
			std::vector<std::uint64_t> without;
			for (const auto& thing : rest) {
				if (!Take(thing.key, thing.kind) && !Nudge(thing, a_things)) without.push_back(thing.key);
			}
			return without;
		}

		// A sword can go on either hip and a helmet on only one, so what is in the way moves over if it can.
		bool Nudge(const Hang& a_thing, const std::vector<Hang>& a_things)
		{
			for (const int i : SlotsFor(a_thing.kind)) {
				const auto there = std::ranges::find(a_things, slot[i], &Hang::key);
				if (there == a_things.end()) continue;
				for (const int other : SlotsFor(there->kind)) {
					if (slot[other]) continue;
					slot[other] = slot[i];
					slot[i] = a_thing.key;
					return true;
				}
			}
			return false;
		}

		bool Take(std::uint64_t a_key, Kind a_kind)
		{
			for (const int i : SlotsFor(a_kind)) {
				if (!slot[i]) {
					slot[i] = a_key;
					return true;
				}
			}
			return false;
		}
	};

	// ---------- where a weapon can go in Hardcore ----------

	// What is held takes no slot. To put it away there has to be one free.
	struct Thing
	{
		std::uint32_t id{};  // 0 for nothing, or a spell
		Kind          kind{ Kind::kSmall };
	};

	struct Board
	{
		Thing slot[kSlots]{};
		Thing right{}, left{};  // a two-handed weapon is in the right
	};

	enum From : int
	{
		kFromThem = -1,
		kFromRight = -2,
		kFromLeft = -3  // or a slot
	};

	struct Shift
	{
		std::uint32_t id;
		int           to;  // a slot
	};

	struct Option
	{
		int                        slot{ -1 };  // goes to this slot,
		int                        hand{};      // or this hand: 1 right, 2 left, 3 both
		Board                      after{};     // the hands too
		std::vector<Shift>         moves{};     // from slot to slot
		std::vector<Shift>         stows{};     // out of a hand and into a slot
		std::vector<std::uint32_t> drops{};     // from a slot
		std::vector<std::uint32_t> lets{};      // dropped from a hand
		bool                       trade{};     // the two hands change over

		bool Costs() const { return !drops.empty() || !lets.empty(); }
	};

	inline bool TwoHanded(Kind a_kind) { return a_kind == Kind::kGreatsword || a_kind == Kind::kBattleaxe || a_kind == Kind::kBow || a_kind == Kind::kCrossbow; }
	inline bool LeftOnly(Kind a_kind) { return a_kind == Kind::kShield || a_kind == Kind::kTorch; }

	// The first free slot that suits it, or -1.
	inline int FreeSlot(const Board& a_board, Kind a_kind)
	{
		for (const int i : SlotsFor(a_kind)) {
			if (!a_board.slot[i].id) return i;
		}
		return -1;
	}

	// Everywhere it can go, hands first. Nothing at all means it cannot be picked up: every slot for it is full and
	// so are the hands, with nowhere to put what they hold.
	inline std::vector<Option> Options(const Board& a_now, Thing a_thing, int a_from)
	{
		std::vector<Option> out;
		Board               base = a_now;
		if (a_from == kFromRight) base.right = {};
		if (a_from == kFromLeft) base.left = {};
		if (a_from >= 0) base.slot[a_from] = {};

		const auto hold = [&](int a_hand) {
			Option option;
			option.hand = a_hand;
			option.after = base;
			auto&      after = option.after;
			const bool wide = TwoHanded(after.right.kind) && after.right.id;
			std::vector<Thing> away;
			if (after.right.id && (wide || (a_hand & 1))) away.push_back(std::exchange(after.right, {}));
			if (after.left.id && (a_hand & 2)) away.push_back(std::exchange(after.left, {}));
			(a_hand == 2 ? after.left : after.right) = a_thing;
			for (const auto& thing : away) {
				if ((a_from == kFromRight || a_from == kFromLeft) && a_hand != 3 && !LeftOnly(thing.kind) && !TwoHanded(thing.kind)) {
					(a_from == kFromRight ? after.right : after.left) = thing;
					option.trade = true;
				} else if (const int to = FreeSlot(after, thing.kind); to >= 0) {
					after.slot[to] = thing;
					option.stows.push_back({ thing.id, to });
				} else {
					option.lets.push_back(thing.id);
				}
			}
			out.push_back(std::move(option));
		};
		if (a_thing.kind != Kind::kAmmo && !IsArmour(a_thing.kind)) {
			if (TwoHanded(a_thing.kind)) {
				if (a_from != kFromRight && a_from != kFromLeft) hold(3);
			} else {
				if (!LeftOnly(a_thing.kind) && a_from != kFromRight) hold(1);
				if (a_from != kFromLeft) hold(2);
			}
		}
		for (const int i : SlotsFor(a_thing.kind)) {
			if (i == a_from) continue;
			Option option;
			option.slot = i;
			option.after = base;
			const auto there = std::exchange(option.after.slot[i], a_thing);
			if (there.id) {
				if (const int to = FreeSlot(option.after, there.kind); to >= 0) {
					option.after.slot[to] = there;
					option.moves.push_back({ there.id, to });
				} else {
					option.drops.push_back(there.id);
				}
			}
			out.push_back(std::move(option));
		}
		if (a_from == kFromThem && a_thing.kind != Kind::kAmmo && !IsArmour(a_thing.kind) && std::all_of(out.begin(), out.end(), [](const Option& a_option) { return a_option.Costs(); })) out.clear();
		return out;
	}
}
