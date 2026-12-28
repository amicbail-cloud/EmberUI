#include "Carry.h"

#include "Body.h"

#include "Game.h"
#include "Inventory.h"
#include "Rules.h"
#include "Settings.h"

#include <mutex>

namespace
{
	constexpr int kPackWidth = 12, kPackHeight = 13;  // without Hardcore it grows downwards to hold everything
	constexpr int kPouchWidth = 12, kPouchHeight = 5;

	struct Have
	{
		RE::TESBoundObject* object{};
		rules::Kind         kind{ rules::Kind::kNoRoom };
		int                 count{};
		int                 worn{};  // copies worn or in a hand
		bool                right{}, left{};
		int                 split{ 1 };  // parts the game keeps separate, which each show on their own
		int                 parts{ 1 };  // places a stack takes: the pack gives each part the game keeps separate its own
	};

	std::map<RE::FormID, int> arrived;  // new to the player since the last check
	std::map<RE::FormID, int> removed;  // taken off since the last check
	std::set<RE::FormID>      chosen;   // of those, taken off by the player in a menu
	rules::Spots              spots;    // where things sit in the grid, for this session
	std::uint32_t             hung[rules::kSlots]{};  // what each slot has. Without Hardcore only what the player put there
	struct
	{
		RE::FormID id{};
		int        hand{};  // 1 right, 2 left, 3 both, 4 worn
		std::chrono::steady_clock::time_point since{};
	} wanted;                 // to go straight to a hand once it arrives, as chosen
	int                       packRows = kPackHeight;  // how far down the pack goes now
	struct Event
	{
		RE::FormID id;
		int        count;  // arrived, or 0 for a thing taken off
		bool       byPlayer;
	};
	std::atomic<std::chrono::steady_clock::rep> tookUp = 0;  // when something was last put in a hand
	std::mutex                lock;
	std::vector<Event>        incoming;  // noted by the game's events, on whatever thread they come
	std::atomic_bool          queued = false;
	std::atomic_bool          suspended = false;

	int  CarryMode() { return Settings::Get().hardcore ? carry::kHardcore : carry::kNormal; }
	bool Packed() { return Settings::Get().inventoryStyle == 2; }

	void Note(Event a_event)
	{
		{
			std::scoped_lock guard(lock);
			incoming.push_back(a_event);
		}
		carry::Check();
	}

	void Drain()
	{
		std::scoped_lock guard(lock);
		for (const auto& event : incoming) {
			if (event.count > 0) {
				arrived[event.id] += event.count;
			} else {
				removed[event.id] += 1;
				if (event.byPlayer) chosen.insert(event.id);
			}
		}
		incoming.clear();
	}

	// A werewolf or a vampire lord: the change strips and re-arms the player, so leave everything be.
	bool Changed(RE::PlayerCharacter* a_player)
	{
		const auto* race = a_player->GetRace();
		return race && !race->GetPlayable();
	}
	int Width() { return CarryMode() == carry::kHardcore ? kPouchWidth : kPackWidth; }
	int Height() { return CarryMode() == carry::kHardcore ? kPouchHeight : packRows; }

	rules::Kind KindOf(RE::TESBoundObject* a_object)
	{
		using rules::Kind;
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			if (weapon->IsBound()) return Kind::kNoRoom;
			if (weapon->IsBow()) return Kind::kBow;
			if (weapon->IsCrossbow()) return Kind::kCrossbow;
			if (weapon->IsStaff()) return Kind::kStaff;
			if (weapon->IsOneHandedDagger()) return Kind::kDagger;
			if (weapon->IsOneHandedSword()) return Kind::kSword;
			if (weapon->IsOneHandedAxe()) return Kind::kAxe;
			if (weapon->IsOneHandedMace()) return Kind::kMace;
			if (weapon->IsTwoHandedSword()) return Kind::kGreatsword;
			if (weapon->IsTwoHandedAxe()) return Kind::kBattleaxe;
			return Kind::kNoRoom;
		}
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) {
			using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
			if (armor->IsShield()) return Kind::kShield;
			if (armor->HasPartOf(Slot::kBody)) return Kind::kBody;
			if (armor->HasPartOf(Slot::kHead) || armor->HasPartOf(Slot::kHair) || armor->HasPartOf(Slot::kCirclet)) return Kind::kHead;
			if (armor->HasPartOf(Slot::kHands)) return Kind::kHands;
			if (armor->HasPartOf(Slot::kFeet)) return Kind::kFeet;
			if (armor->HasPartOf(Slot::kAmulet) || armor->HasPartOf(Slot::kRing)) return Kind::kJewellery;
			return Kind::kHeavy;
		}
		if (a_object->IsGold() || a_object->Is(RE::FormType::KeyMaster)) return Kind::kNoRoom;
		if (a_object->Is(RE::FormType::Light)) return Kind::kTorch;
		if (a_object->Is(RE::FormType::Ammo)) return Kind::kAmmo;
		if (const auto* potion = a_object->As<RE::AlchemyItem>()) return potion->IsFood() ? Kind::kFood : Kind::kPotion;
		if (a_object->Is(RE::FormType::Ingredient)) return Kind::kSmall;
		if (a_object->Is(RE::FormType::Book)) return a_object->GetWeight() > 0.0f ? Kind::kBook : Kind::kNoRoom;
		if (a_object->Is(RE::FormType::Scroll)) return Kind::kScroll;
		if (a_object->Is(RE::FormType::SoulGem)) return Kind::kSoulGem;
		if (a_object->GetWeight() <= 0.0f) return Kind::kNoRoom;  // lockpicks and the like
		if (a_object->HasKeywordByEditorID("VendorItemOreIngot")) {
			return Kind::kIngot;
		}
		return a_object->GetWeight() >= 5.0f ? Kind::kHeavy : Kind::kSmall;
	}

	// a_all: with the things that take no room too.
	std::vector<Have> Read(RE::PlayerCharacter* a_player, bool a_all = false)
	{
		std::vector<Have> out;
		for (auto& [object, data] : a_player->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !object->GetPlayable() || object->Is(RE::FormType::LeveledItem)) continue;
			Have have{ object, entry->IsQuestObject() ? rules::Kind::kNoRoom : KindOf(object), count };
			// Nothing in the pack is without a place, so that all of it can be picked out. Only the pouch leaves things out.
			const bool all = CarryMode() == carry::kNormal;
			if (all && have.kind == rules::Kind::kNoRoom) have.kind = rules::Kind::kSmall;
			int apart = 0, copies = 0;  // parts kept separate, such as one favourite potion of five, and how many are in them
			if (entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (!list) continue;
					const bool right = list->HasType(RE::ExtraDataType::kWorn);
					const bool left = list->HasType(RE::ExtraDataType::kWornLeft);
					have.right = have.right || right;
					have.left = have.left || left;
					if (inventory::Distinct(list)) {
						copies += list->GetCount();
						if (!right && !left) ++apart;
					}
					// Worn ammunition is the whole stack.
					have.worn += have.kind == rules::Kind::kAmmo && (right || left) ? count : static_cast<int>(right) + static_cast<int>(left);
				}
			}
			have.worn = std::min(have.worn, count);
			have.split = std::max(1, apart + (count > copies ? 1 : 0));
			if (all) have.parts = have.split;
			if (a_all || have.kind != rules::Kind::kNoRoom) out.push_back(have);
		}
		// The same order every time, whatever the game's own.
		std::sort(out.begin(), out.end(), [](const Have& a, const Have& b) { return a.object->GetFormID() < b.object->GetFormID(); });
		return out;
	}

	std::uint64_t Key(const Have& a_have, int a_copy) { return (static_cast<std::uint64_t>(a_have.object->GetFormID()) << 8) | static_cast<std::uint64_t>(a_copy & 0xFF); }

	// Places the grid takes for one kind of thing that is not worn.
	int Tiles(const Have& a_have)
	{
		const int loose = a_have.count - a_have.worn;
		return loose <= 0 ? 0 : rules::Stacks(a_have.kind) ? a_have.parts : loose;
	}

	// In the grid at all: everything not worn; in Hardcore only the small things, in the pouch.
	bool InGrid(const Have& a_have) { return CarryMode() != carry::kHardcore || !(rules::IsGear(a_have.kind) || rules::IsArmour(a_have.kind) || a_have.kind == rules::Kind::kPotion); }

	// In one of Hardcore's rows.
	bool InRow(rules::Kind a_kind) { return CarryMode() == carry::kHardcore && (a_kind == rules::Kind::kPotion || a_kind == rules::Kind::kAmmo); }

	// Bottles there are, or kinds of arrows.
	int RowCount(const std::vector<Have>& a_haves, rules::Kind a_kind)
	{
		int out = 0;
		for (const auto& have : a_haves) {
			if (have.kind == a_kind) out += a_kind == rules::Kind::kAmmo ? 1 : have.count;
		}
		return out;
	}

	void Notify(const std::string& a_text) { RE::SendHUDMessage::ShowHUDMessage(a_text.c_str()); }

	std::string Name(RE::TESBoundObject* a_object) { return game::Clean(a_object->GetName()); }

	void SetDown(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count, const char* a_why)
	{
		if (a_count <= 0) return;
		// A copy that is not worn, if the game keeps one apart.
		RE::ExtraDataList* extra = nullptr;
		auto               inventory = a_player->GetInventory([&](RE::TESBoundObject& a_other) { return &a_other == a_object; });
		if (const auto found = inventory.find(a_object); found != inventory.end() && found->second.second && found->second.second->extraLists) {
			for (auto* list : *found->second.second->extraLists) {
				if (list && !list->HasType(RE::ExtraDataType::kWorn) && !list->HasType(RE::ExtraDataType::kWornLeft)) {
					extra = list;
					break;
				}
			}
		}
		Notify(std::string(a_why) + Name(a_object));
		a_player->RemoveItem(a_object, a_count, RE::ITEM_REMOVE_REASON::kDropping, extra, nullptr);
	}

	// ---------- the pouch of Hardcore ----------

	// Which of what goes in the grid would be turned away, and whose each is.
	std::map<RE::TESBoundObject*, int> Refused(const std::vector<Have>& a_haves, rules::Spots& a_spots)
	{
		std::vector<rules::Tile>             old, fresh;
		std::map<std::uint64_t, const Have*> whose;
		for (const auto& have : a_haves) {
			if (!InGrid(have)) continue;
			const auto id = have.object->GetFormID();
			const int  came = (arrived.contains(id) ? arrived[id] : 0) + (removed.contains(id) ? removed[id] : 0);
			const int  tiles = Tiles(have);
			const int  loose = have.count - have.worn;
			const int  added = rules::Stacks(have.kind) ? (came >= loose && tiles > 0 ? 1 : 0) : std::min(came, tiles);
			for (int i = 0; i < tiles; ++i) {
				const auto key = Key(have, i);
				whose[key] = &have;
				(i >= tiles - added ? fresh : old).push_back({ key, have.kind });
			}
		}
		std::map<RE::TESBoundObject*, int> refused;
		for (const auto key : rules::Arrive(old, fresh, Width(), Height(), a_spots)) {
			const auto* have = whose[key];
			refused[have->object] += rules::Stacks(have->kind) ? have->count - have->worn : 1;
		}
		return refused;
	}

	void CheckGrid(RE::PlayerCharacter* a_player, const std::vector<Have>& a_haves)
	{
		for (const auto& [object, count] : Refused(a_haves, spots)) {
			SetDown(a_player, object, count, "No room. Set down: ");
		}
	}

	// What came some other way than by being picked up, such as by brewing it, and is more than the rows hold.
	void CheckRows(RE::PlayerCharacter* a_player, const std::vector<Have>& a_haves)
	{
		int bottles = RowCount(a_haves, rules::Kind::kPotion), kinds = RowCount(a_haves, rules::Kind::kAmmo);
		for (const auto& have : a_haves) {
			const auto found = arrived.find(have.object->GetFormID());
			if (found == arrived.end() || !InRow(have.kind)) continue;
			const int came = std::min(found->second, have.count);
			int       drop = 0;
			if (have.kind == rules::Kind::kPotion) {
				drop = std::clamp(bottles - rules::kBottles, 0, came);
				bottles -= drop;
			} else if (kinds > rules::kArrowKinds && came >= have.count && have.worn <= 0) {
				drop = have.count;
				--kinds;
			} else {
				drop = std::clamp(have.count - rules::kArrows, 0, came);
			}
			SetDown(a_player, have.object, drop, "No room. Set down: ");
		}
	}

	// ---------- Hardcore's weapons and armour ----------

	struct Hands
	{
		bool right{}, left{};  // taken
	};

	Hands HandsNow(RE::PlayerCharacter* a_player)
	{
		return { a_player->GetEquippedObject(false) != nullptr, a_player->GetEquippedObject(true) != nullptr };
	}

	// The hands a thing would take, if they are free. False if they are not.
	bool Claim(rules::Kind a_kind, Hands& a_hands)
	{
		using rules::Kind;
		if (a_kind == Kind::kGreatsword || a_kind == Kind::kBattleaxe || a_kind == Kind::kBow || a_kind == Kind::kCrossbow) {
			if (a_hands.right || a_hands.left) return false;
			a_hands = { true, true };
		} else if (a_kind == Kind::kShield || a_kind == Kind::kTorch) {
			if (a_hands.left) return false;
			a_hands.left = true;
		} else if (a_kind == Kind::kAmmo) {
			return false;
		} else if (!a_hands.right) {
			a_hands.right = true;
		} else if (!a_hands.left) {
			a_hands.left = true;
		} else {
			return false;
		}
		return true;
	}

	// Takes it up in a free hand. False if it needs more hands than are free.
	bool TakeUp(RE::PlayerCharacter* a_player, const Have& a_have, Hands& a_hands)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		const auto before = a_hands;
		if (!equip || !Claim(a_have.kind, a_hands)) return false;
		using rules::Kind;
		const bool oneHanded = a_have.kind == Kind::kDagger || a_have.kind == Kind::kSword || a_have.kind == Kind::kAxe ||
		                       a_have.kind == Kind::kMace || a_have.kind == Kind::kStaff;
		const RE::BGSEquipSlot* slot = oneHanded ? RE::TESForm::LookupByID<RE::BGSEquipSlot>(before.right ? 0x13F43 : 0x13F42) : nullptr;
		equip->EquipObject(a_player, a_have.object, nullptr, 1, slot);
		return true;
	}

	struct Loadout
	{
		rules::Stowed                             stowed;
		std::vector<std::pair<const Have*, bool>> homeless;   // came or came off, with no slot; true if it came off
	};

	// Hangs things in the order: what was already there, then what is new.
	Loadout Assign(const std::vector<Have>& a_haves)
	{
		Loadout                                               out;
		std::map<std::uint64_t, std::pair<const Have*, bool>> whose;  // and whether it only just came off
		std::vector<rules::Hang>                              things;
		for (const auto& have : a_haves) {
			if (!rules::Stows(have.kind) || InRow(have.kind)) continue;
			const auto id = have.object->GetFormID();
			const int  came = arrived.contains(id) ? arrived[id] : 0;
			const int  off = removed.contains(id) ? removed[id] : 0;
			const int  loose = Tiles(have);
			const int  added = std::min(came + off, loose);
			for (int i = 0; i < loose; ++i) {
				const auto key = Key(have, i);
				whose[key] = { &have, came == 0 };
				things.push_back({ key, have.kind, i >= loose - added ? 2 : 0 });
			}
			// What is in a hand takes no slot. Arrows in use are still in the quiver.
			if (have.worn > 0 && have.kind == rules::Kind::kAmmo) {
				const auto key = Key(have, 128);
				whose[key] = { &have, false };
				things.push_back({ key, have.kind, 1 });
			}
		}
		std::map<std::uint64_t, int> rank;
		for (const auto& thing : things) rank[thing.key] = thing.rank;
		for (const auto key : out.stowed.Fill(things, hung)) {
			if (rank[key] == 2 && rules::IsGear(whose[key].first->kind)) out.homeless.emplace_back(whose[key]);
		}
		return out;
	}

	// The slot that something in hand goes to when put away, which is the game's choice. -1 if it stays in the hand.
	int Sheath(rules::Kind a_kind, bool a_left)
	{
		using rules::Kind;
		switch (a_kind) {
		case Kind::kSword: return a_left ? rules::kHipR : rules::kHipL;
		case Kind::kAxe:
		case Kind::kMace: return a_left ? rules::kHipL : rules::kHipR;
		case Kind::kDagger: return a_left ? rules::kDagR : rules::kDagL;
		case Kind::kStaff: return a_left ? rules::kBack2 : rules::kBack1;
		case Kind::kGreatsword:
		case Kind::kBattleaxe: return rules::kBack1;
		case Kind::kBow:
		case Kind::kCrossbow: return rules::kBowSlot;
		case Kind::kAmmo: return rules::kQuiver;
		default: return -1;
		}
	}

	void Remember(const Loadout& a_loadout)
	{
		for (int i = 0; i < rules::kSlots; ++i) hung[i] = static_cast<std::uint32_t>(a_loadout.stowed.slot[i] >> 8);
	}

	// Copies of this that hang in a slot.
	int Hanging(const Loadout& a_loadout, const Have& a_have)
	{
		return static_cast<int>(std::ranges::count_if(a_loadout.stowed.slot, [&](std::uint64_t a_key) { return a_key && (a_key >> 8) == a_have.object->GetFormID(); }));
	}

	bool PlacesFree(RE::PlayerCharacter* a_player, const RE::TESObjectARMO* a_armor, std::uint32_t a_claimed)
	{
		const auto wanted = a_armor->GetSlotMask().underlying();
		if (wanted & a_claimed) return false;
		for (const auto& [object, data] : a_player->GetInventory()) {
			const auto* worn = object ? object->As<RE::TESObjectARMO>() : nullptr;
			if (worn && data.second && data.second->IsWorn() && (worn->GetSlotMask().underlying() & wanted)) return false;
		}
		return true;
	}

	void CheckGear(RE::PlayerCharacter* a_player, const std::vector<Have>& a_haves, bool a_swapped)
	{
		const auto loadout = Assign(a_haves);
		auto       hands = HandsNow(a_player);
		for (const auto& [have, cameOff] : loadout.homeless) {
			// Taken out of the hand on purpose, with nothing in its place: it stays there. If something else took its
			// place it has to go.
			if ((!cameOff || !a_swapped) && TakeUp(a_player, *have, hands)) {
				Notify((cameOff ? "Nowhere to stow it, so you keep hold of: " : "Nowhere to stow it. In your hand: ") + Name(have->object));
			} else {
				SetDown(a_player, have->object, have->kind == rules::Kind::kAmmo ? have->count - have->worn : 1, "Nowhere to stow it. Dropped: ");
			}
		}
		std::uint32_t claimed = 0;
		for (const auto& have : a_haves) {
			if (!rules::IsArmour(have.kind)) continue;
			const auto id = have.object->GetFormID();
			const int  spare = Tiles(have) - Hanging(loadout, have);  // a helmet can be on the belt
			const int  came = std::min(arrived.contains(id) ? arrived[id] : 0, spare);
			const int  off = std::min(removed.contains(id) ? removed[id] : 0, spare - came);
			int        drop = off;  // taken off: there is no pack to put it in
			if (came > 0) {
				const auto* armor = have.object->As<RE::TESObjectARMO>();
				auto*       equip = RE::ActorEquipManager::GetSingleton();
				int         wear = 0;
				if (armor && equip && PlacesFree(a_player, armor, claimed)) {
					claimed |= armor->GetSlotMask().underlying();
					equip->EquipObject(a_player, have.object);
					wear = 1;
				}
				drop += came - wear;
			}
			SetDown(a_player, have.object, drop, "No pack for it. Set down: ");
		}
	}

	// ---------- out of the hands ----------

	struct Going
	{
		RE::FormID                            id{};
		bool                                  left{};
		bool                                  swapped{};  // something else is taking its place, so give that the time to
		bool                                  asked{};    // to be unequipped
		int                                   worn{ -1 };  // copies in use at the start
		std::chrono::steady_clock::time_point since{};
	};
	std::mutex         goingLock;
	std::vector<Going> going;

	bool InHand(RE::TESBoundObject* a_object)
	{
		const auto* armor = a_object->As<RE::TESObjectARMO>();
		return a_object->Is(RE::FormType::Weapon) || a_object->Is(RE::FormType::Light) || (armor && armor->IsShield());
	}

	bool IsGoing(RE::FormID a_id)
	{
		std::scoped_lock guard(goingLock);
		return std::ranges::any_of(going, [&](const Going& a_going) { return a_going.id == a_id; });
	}

	void Add(RE::FormID a_id, bool a_left, bool a_swapped)
	{
		std::scoped_lock guard(goingLock);
		going.push_back({ a_id, a_left, a_swapped });
		logger::info("Letting go of {:08X}, left {}, swapped {}", a_id, a_left, a_swapped);
	}

	// One at a time. True once there is no more to do for it.
	bool Let(RE::PlayerCharacter* a_player, Going& a_going)
	{
		const auto now = std::chrono::steady_clock::now();
		if (a_going.since == std::chrono::steady_clock::time_point{}) {
			a_going.since = now;  // timed from when the game runs on
			return false;
		}
		const auto age = now - a_going.since;
		auto*      object = RE::TESForm::LookupByID<RE::TESBoundObject>(a_going.id);
		if (!object || age < 100ms) return !object;
		int                count = 0, worn = 0;
		RE::ExtraDataList* used = nullptr;
		auto               inventory = a_player->GetInventory([&](RE::TESBoundObject& a_other) { return &a_other == object; });
		if (const auto found = inventory.find(object); found != inventory.end()) {
			count = found->second.first;
			if (found->second.second && found->second.second->extraLists) {
				for (auto* list : *found->second.second->extraLists) {
					if (!list) continue;
					const bool right = list->HasType(RE::ExtraDataType::kWorn), left = list->HasType(RE::ExtraDataType::kWornLeft);
					worn += static_cast<int>(right) + static_cast<int>(left);
					if ((a_going.left ? left : right) || (!used && (left || right))) used = list;
				}
			}
		}
		if (count <= 0) return true;
		if (a_going.worn < 0) a_going.worn = worn;
		if (count > worn && age >= 500ms && (worn < a_going.worn || !a_going.worn || age >= 1500ms)) {
			logger::info("Hand is free of {:08X}, so it is dropped", a_going.id);
			SetDown(a_player, object, 1, "Dropped: ");
			logger::info("Dropped");
			return true;
		}
		if (!a_going.asked && worn && (!a_going.swapped || age >= 1200ms)) {
			a_going.asked = true;
			auto*      equip = RE::ActorEquipManager::GetSingleton();
			const auto kind = KindOf(object);
			const bool either = rules::IsGear(kind) && !rules::TwoHanded(kind) && !rules::LeftOnly(kind);
			const auto* slot = either ? RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_going.left ? 0x13F43 : 0x13F42) : nullptr;
			if (equip) equip->UnequipObject(a_player, object, used, 1, slot);
		}
		if (age < 5s) return false;
		logger::warn("{:08X} would not leave the hand, so it is kept", a_going.id);
		return true;
	}

	// ---------- names ----------

	const char* const labels[rules::kSlots]{ "Left of back", "Right of back", "Bow, on back", "Shield, on back", "Quiver", "Left hip", "Right hip", "Left dagger", "Right dagger", "On belt" };

	// ---------- speed ----------

	int                                   slowed = 0;       // percent taken off the player's speed at this moment
	bool                                  told = false;     // that carrying slows you, once for each character
	std::atomic_bool                      saving = false;
	std::mutex                            working;          // the check may run on another thread than the HUD
	std::chrono::steady_clock::time_point weighed{};

	int BurdenOf(RE::TESBoundObject* a_object, rules::Kind a_kind, bool a_worn)
	{
		const auto* armor = a_object->As<RE::TESObjectARMO>();
		return armor && !armor->IsShield() && armor->IsClothing() ? 0 : rules::Burden(a_kind, a_worn);
	}

	int Points(RE::PlayerCharacter* a_player)
	{
		const auto haves = Read(a_player);
		const auto loadout = Assign(haves);
		int        out = 0;
		for (const auto& have : haves) {
			if (!rules::Stows(have.kind)) continue;
			// Each kind of arrow is as much of a burden as a quiver, however many there are of it.
			out += have.kind == rules::Kind::kAmmo ? 1 : have.worn * BurdenOf(have.object, have.kind, true);
			out += Hanging(loadout, have) * BurdenOf(have.object, have.kind, false);
		}
		return out;
	}

	int SlowdownFor(RE::PlayerCharacter* a_player, int a_points)
	{
		return rules::Slowdown(a_points, a_player->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kStamina), Settings::Get().slowdown);
	}

	void SlowTo(RE::PlayerCharacter* a_player, int a_percent)
	{
		if (a_percent == slowed) return;
		auto* values = a_player->AsActorValueOwner();
		values->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kSpeedMult, static_cast<float>(slowed - a_percent));
		slowed = a_percent;
		// The game only looks at speed again when something like the weight you can carry changes.
		values->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kCarryWeight, 1.0f);
		values->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kCarryWeight, -1.0f);
		logger::info("Hardcore: slowed by {} percent, speed now {}", slowed, values->GetActorValue(RE::ActorValue::kSpeedMult));
	}

	// How many things would be set down if the game ran the check now. Changes nothing.
	int Overflow(RE::PlayerCharacter* a_player, const std::vector<Have>& a_haves)
	{
		int out = 0;
		if (CarryMode() == carry::kHardcore) {
			const auto loadout = Assign(a_haves);
			auto       hands = HandsNow(a_player);
			for (const auto& [have, cameOff] : loadout.homeless) {
				if (!Claim(have->kind, hands)) ++out;
			}
			std::uint32_t claimed = 0;
			for (const auto& have : a_haves) {
				if (!rules::IsArmour(have.kind)) continue;
				const auto id = have.object->GetFormID();
				const int  came = std::min(arrived.contains(id) ? arrived[id] : 0, Tiles(have) - Hanging(loadout, have));
				if (came <= 0) continue;
				const auto* armor = have.object->As<RE::TESObjectARMO>();
				const bool  wear = armor && PlacesFree(a_player, armor, claimed);
				if (wear) claimed |= armor->GetSlotMask().underlying();
				out += came - (wear ? 1 : 0);
			}
		}
		auto trial = spots;
		for (const auto& [object, count] : Refused(a_haves, trial)) out += count;
		return out;
	}

	void Run()
	{
		queued = false;
		std::scoped_lock busy(working);
		Drain();
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* ui = RE::UI::GetSingleton();
		if (suspended || CarryMode() == carry::kNormal || (player && Changed(player))) {
			arrived.clear();
			removed.clear();
			chosen.clear();
			return;
		}
		// Wait for the menus that move things about. Closing one asks again.
		if (!player || !player->Is3DLoaded() || !ui || ui->GameIsPaused() || ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME) ||
			ui->IsMenuOpen(RE::BarterMenu::MENU_NAME) || ui->IsMenuOpen(RE::ContainerMenu::MENU_NAME)) {
			return;
		}
		// What is on its way to the ground is not to be found a place, or taken up again.
		std::erase_if(removed, [](const auto& a_removed) { return IsGoing(a_removed.first); });
		if (arrived.empty() && removed.empty()) return;
		if (wanted.id && std::chrono::steady_clock::now() - wanted.since > std::chrono::seconds(3)) wanted = {};
		if (wanted.id && arrived.contains(wanted.id)) {
			auto*       object = RE::TESForm::LookupByID<RE::TESBoundObject>(wanted.id);
			const auto* slot = wanted.hand == 3 ? nullptr : RE::TESForm::LookupByID<RE::BGSEquipSlot>(wanted.hand == 2 ? 0x13F43 : 0x13F42);
			if (auto* equip = RE::ActorEquipManager::GetSingleton(); equip && object) {
				const bool hands = object->Is(RE::FormType::Weapon) && wanted.hand != 3;  // a shield or torch knows its own hand
				equip->EquipObject(player, object, nullptr, 1, hands ? slot : nullptr, false, false, true, true);
			}
			// It has been seen to, so it is not looked at again as something newly picked up.
			if (--arrived[wanted.id] <= 0) arrived.erase(wanted.id);
			wanted = {};
			// With no slot for it there is nowhere for it to be but out and ready.
			SKSE::GetTaskInterface()->AddTask([]() {
				auto*       me = RE::PlayerCharacter::GetSingleton();
				const auto* state = me ? me->AsActorState() : nullptr;
				if (state && !state->IsWeaponDrawn() && carry::MustHold(me)) me->DrawWeaponMagicHands(true);
			});
		}
		const bool swapped = std::chrono::steady_clock::now().time_since_epoch().count() - tookUp < std::chrono::steady_clock::duration(1s).count();
		auto haves = Read(player);
		// Stripped by the game and not by the player: it stays in the inventory. A weapon that something
		// else has taken the hand of is still dealt with.
		const auto hands = HandsNow(player);
		for (const auto& have : haves) {
			const auto id = have.object->GetFormID();
			if (!chosen.contains(id) && !(rules::IsGear(have.kind) && (hands.right || hands.left))) removed.erase(id);
		}
		if (CarryMode() == carry::kHardcore) CheckGear(player, haves, swapped);
		// Read again: the gear check may have dropped or put on things.
		haves = Read(player);
		CheckGrid(player, haves);
		if (CarryMode() == carry::kHardcore) CheckRows(player, haves);
		if (CarryMode() == carry::kHardcore) Remember(Assign(haves));
		arrived.clear();
		removed.clear();
		chosen.clear();
	}

	class Events :
		public RE::BSTEventSink<RE::TESContainerChangedEvent>,
		public RE::BSTEventSink<RE::TESEquipEvent>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
		{
			if (a_event && !suspended && CarryMode() != carry::kNormal && a_event->newContainer == 0x14 && a_event->itemCount > 0) {
				Note({ a_event->baseObj, a_event->itemCount, false });
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
		{
			if (a_event && a_event->equipped && a_event->actor && a_event->actor->IsPlayerRef()) {
				const auto* form = RE::TESForm::LookupByID(a_event->baseObject);
				const auto* armor = form ? form->As<RE::TESObjectARMO>() : nullptr;
				if (form && (form->Is(RE::FormType::Weapon) || form->Is(RE::FormType::Light) || form->Is(RE::FormType::Spell) || form->Is(RE::FormType::Scroll) || (armor && armor->IsShield()))) {
					tookUp = std::chrono::steady_clock::now().time_since_epoch().count();
				}
			}
			if (a_event && !suspended && CarryMode() != carry::kNormal && !a_event->equipped && a_event->actor && a_event->actor->IsPlayerRef()) {
				auto*       ui = RE::UI::GetSingleton();
				const bool  byPlayer = ui && (ui->GameIsPaused() || ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME));
				Note({ a_event->baseObject, 0, byPlayer });
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && !a_event->opening && CarryMode() != carry::kNormal) carry::Check();
			return RE::BSEventNotifyControl::kContinue;
		}
	};
}

namespace carry
{
	void Install()
	{
		auto* events = Events::Get();
		if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
			holder->AddEventSink<RE::TESContainerChangedEvent>(events);
			holder->AddEventSink<RE::TESEquipEvent>(events);
		}
		if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(events);
	}

	void Suspend()
	{
		suspended = true;
		if (auto* player = RE::PlayerCharacter::GetSingleton()) SlowTo(player, 0);
	}

	void Saving()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;
		saving = true;
		SlowTo(player, 0);
	}

	// Without Hardcore a weapon can always be put away. If its place on the body is taken, with no other free, what was
	// there goes back to the inventory.
	void MakeRoom(RE::PlayerCharacter* a_player)
	{
		const auto* ui = RE::UI::GetSingleton();
		const auto* state = a_player->AsActorState();
		if (CarryMode() != kNormal || !body::HasIED() || !ui || const_cast<RE::UI*>(ui)->GameIsPaused() || !state || state->GetWeaponState() != RE::WEAPON_STATE::kSheathed) return;
		std::vector<Hung> crowded;
		Body(a_player, &crowded);
		for (const auto& [slot, id, kind] : crowded) {
			auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(id);
			if (!object) continue;
			const char* where = slot == rules::kHipL || slot == rules::kHipR ? "hips" : slot == rules::kDagL || slot == rules::kDagR ? "belt" : "back";
			Forget(id, rules::SlotName(slot));
			Notify(std::format("No space on your {}. Back in your inventory: {}", where, Name(object)));
			logger::info("No space for {:08X} in {}, so it is back in the inventory", id, rules::SlotName(slot));
		}
		if (!crowded.empty()) body::Check();
	}

	void Tick(RE::PlayerCharacter* a_player)
	{
		const auto now = std::chrono::steady_clock::now();
		if (auto* ui = RE::UI::GetSingleton(); LettingGo() && !suspended && a_player->Is3DLoaded() && ui && !ui->GameIsPaused()) {
			Going first;
			{
				std::scoped_lock guard(goingLock);
				first = going.front();
			}
			// Off the list only after it has been dropped, so that the check leaves it be until then.
			const bool over = Let(a_player, first);
			std::scoped_lock guard(goingLock);
			if (!going.empty()) {
				if (over) going.erase(going.begin());
				else going.front() = first;
			}
		}
		// The save is left to finish before speed is seen to again.
		if (saving.exchange(false)) weighed = now + 2s;
		if (suspended || now < weighed || !a_player->Is3DLoaded()) return;
		const std::unique_lock busy(working, std::try_to_lock);
		if (!busy) return;
		weighed = now + 500ms;
		const int percent = Slowed(a_player);
		SlowTo(a_player, percent);
		MakeRoom(a_player);
		if (percent > 0 && !told) {
			told = true;
			Notify("What you wear and carry is slowing you down. More stamina lessens it.");
		}
	}

	void LetGo(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, bool a_left)
	{
		if (a_player && a_object) Add(a_object->GetFormID(), a_left, false);
	}

	bool LettingGo()
	{
		std::scoped_lock guard(goingLock);
		return !going.empty();
	}

	int Slowed(RE::PlayerCharacter* a_player)
	{
		if (CarryMode() != kHardcore || !Settings::Get().slowdown || Changed(a_player)) return 0;
		return SlowdownFor(a_player, Points(a_player));
	}

	int SlowedAfter(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const Plan& a_plan)
	{
		if (CarryMode() != kHardcore || !Settings::Get().slowdown || Changed(a_player)) return 0;
		int points = Points(a_player) + BurdenOf(a_object, KindOf(a_object), a_plan.to == "wear" || a_plan.hand != 0);
		for (const auto& drop : a_plan.drops) {
			if (auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(drop.id)) points -= BurdenOf(object, KindOf(object), drop.worn);
		}
		// What you had on goes on the belt, where it counts for something else.
		for (const auto& [id, to] : a_plan.stows) {
			if (auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(id)) points += BurdenOf(object, KindOf(object), false) - BurdenOf(object, KindOf(object), true);
		}
		return SlowdownFor(a_player, points);
	}

	void Reset()
	{
		{
			std::scoped_lock guard(lock);
			incoming.clear();
		}
		arrived.clear();
		removed.clear();
		chosen.clear();
		spots.clear();
		wanted = {};
		slowed = 0;  // the save has none of it
		{
			std::scoped_lock guard(goingLock);
			going.clear();
		}
		saving = false;
		weighed = {};
		suspended = false;
	}

	void Check()
	{
		if (!queued.exchange(true)) SKSE::GetTaskInterface()->AddTask(Run);
	}

	std::string Describe(RE::PlayerCharacter* a_player)
	{
		const int mode = CarryMode();
		if (mode == kNormal && !Packed()) return {};
		Drain();
		const auto                           haves = Read(a_player);
		std::vector<rules::Tile>             tiles;
		std::map<std::uint64_t, const Have*> whose;
		for (const auto& have : haves) {
			if (!InGrid(have)) continue;
			for (int i = 0; i < Tiles(have); ++i) {
				tiles.push_back({ Key(have, i), have.kind });
				whose[Key(have, i)] = &have;
			}
		}
		if (mode == kNormal) {
			// Nothing is turned away, so there are always as many rows as it takes, and one to move things about in.
			int area = 0;
			for (const auto& tile : tiles) {
				const auto size = rules::SizeOf(tile.kind);
				area += size.w * size.h;
			}
			for (packRows = std::max({ kPackHeight, packRows, area / kPackWidth + 1 });; packRows += 6) {
				auto trial = spots;
				if (rules::Pack(tiles, kPackWidth, packRows, trial).empty()) break;
			}
		}
		const auto over = rules::Pack(tiles, Width(), Height(), spots);
		if (mode == kNormal) {
			int last = 0;
			for (const auto& tile : tiles) {
				if (const auto found = spots.find(tile.key); found != spots.end()) {
					last = std::max(last, found->second.y + rules::Turned(rules::SizeOf(tile.kind), found->second.turned).h);
				}
			}
			packRows = std::max(kPackHeight, last + 1);
		}
		std::string list;
		for (const auto& tile : tiles) {
			const auto found = spots.find(tile.key);
			if (found == spots.end()) continue;
			const auto  size = rules::Turned(rules::SizeOf(tile.kind), found->second.turned);
			const auto* have = whose[tile.key];
			list += std::format(R"({}{{"key":{},"id":"{:08X}","x":{},"y":{},"w":{},"h":{},"turned":{},"stack":{},"n":{}}})", list.empty() ? "" : ",",
				tile.key, have->object->GetFormID(), found->second.x, found->second.y, size.w, size.h,
				found->second.turned ? "true" : "false", rules::Stacks(have->kind) ? "true" : "false", rules::Stacks(have->kind) ? have->count - have->worn : 1);
		}
		std::string slots, loose, put;
		int         rows = Height();
		if (mode == kHardcore) {
			const auto  loadout = Assign(haves);
			Remember(loadout);
			// What takes no room, such as keys and quest things, and anything not yet found a place, sits under the
			// pouch's own squares, so that all of it is in the one grid.
			std::vector<rules::Tile>          under;
			std::map<std::uint64_t, RE::FormID> theirs;
			const auto add = [&](std::uint64_t a_key, rules::Kind a_kind, RE::FormID a_id) {
				under.push_back({ a_key, a_kind == rules::Kind::kNoRoom ? rules::Kind::kSmall : a_kind });
				theirs[a_key] = a_id;
			};
			const auto everything = Read(a_player, true);
			for (const auto& have : everything) {
				const auto id = have.object->GetFormID();
				const int  spare = have.count - have.worn;
				if (spare <= 0 || have.object->IsGold()) continue;
				if (have.kind == rules::Kind::kNoRoom) {
					for (int i = 0; i < have.split; ++i) add(Key(have, 160 + i), have.kind, id);
				} else if (InRow(have.kind)) {
					// Shown in its row.
				} else if (InGrid(have)) {
					for (int i = 0; i < Tiles(have); ++i) {
						if (std::ranges::find(over, Key(have, i)) != over.end()) add(Key(have, i), have.kind, id);
					}
					for (int i = rules::Stacks(have.kind) ? 1 : have.split; i < have.split; ++i) add(Key(have, 160 + i), rules::Kind::kSmall, id);
				} else {
					for (int i = Hanging(loadout, have); i < Tiles(have); ++i) add(Key(have, i), have.kind, id);
				}
			}
			rules::Spots places;
			int          deep = 6;
			while (!under.empty() && !rules::Pack(under, kPouchWidth, deep, places).empty() && deep < 200) {
				places.clear();
				deep += 6;
			}
			for (const auto& tile : under) {
				const auto found = places.find(tile.key);
				if (found == places.end()) continue;
				const auto size = rules::Turned(rules::SizeOf(tile.kind), found->second.turned);
				rows = std::max(rows, kPouchHeight + found->second.y + size.h);
				list += std::format(R"({}{{"key":{},"id":"{:08X}","x":{},"y":{},"w":{},"h":{},"turned":{},"stack":{},"n":1,"free":true}})", list.empty() ? "" : ",", tile.key,
					theirs[tile.key], found->second.x, kPouchHeight + found->second.y, size.w, size.h, found->second.turned ? "true" : "false",
					rules::IsGear(tile.kind) && tile.kind != rules::Kind::kAmmo && tile.kind != rules::Kind::kTorch || rules::IsArmour(tile.kind) ? "false" : "true");
			}
			for (int i = 0; i < rules::kSlots; ++i) {
				const auto id = static_cast<RE::FormID>(loadout.stowed.slot[i] >> 8);
				if (id) slots += std::format(R"({}"{}":"{:08X}")", slots.empty() ? "" : ",", rules::SlotName(i), id);
			}
		}
		std::string row;
		if (mode == kHardcore) {
			std::string bottles, arrows;
			for (const auto& have : haves) {
				if (!InRow(have.kind)) continue;
				auto& to = have.kind == rules::Kind::kPotion ? bottles : arrows;
				to += std::format(R"({}"{:08X}")", to.empty() ? "" : ",", have.object->GetFormID());
			}
			row = std::format(R"("row":{{"p":[{}],"pn":{},"pm":{},"a":[{}],"an":{},"am":{}}},)", bottles, RowCount(haves, rules::Kind::kPotion), rules::kBottles, arrows,
				RowCount(haves, rules::Kind::kAmmo), rules::kArrowKinds);
		}
		return row + std::format(R"("slow":{},"mode":{},"gw":{},"gh":{},"cap":{},"over":{},"tiles":[{}],"slots":{{{}}},"loose":[{}],"put":[{}],)", Slowed(a_player), mode, Width(), rows, Height(),
			over.size(), list, slots, loose, put);
	}

	std::vector<Hung> Body(RE::PlayerCharacter* a_player, std::vector<Hung>* a_crowded)
	{
		std::vector<Hung> out;
		if (!a_player || Changed(a_player)) return out;
		Drain();
		const auto                           haves = Read(a_player);
		std::map<std::uint32_t, const Have*> whose;
		bool                                 used[rules::kSlots]{};
		for (const auto& have : haves) {
			if (!rules::Stows(have.kind)) continue;
			whose[have.object->GetFormID()] = &have;
			for (const bool left : { false, true }) {
				const int slot = have.worn > 0 && (left ? have.left : have.right) ? Sheath(have.kind, left) : -1;
				if (slot >= 0) used[slot] = true;
			}
		}
		std::uint64_t hangs[rules::kSlots]{};
		if (CarryMode() == kHardcore) {
			const auto loadout = Assign(haves);
			for (int i = 0; i < rules::kSlots; ++i) {
				if ((loadout.stowed.slot[i] & 0xFF) < 128) hangs[i] = loadout.stowed.slot[i];
			}
		} else {
			std::map<std::uint32_t, int> left;
			for (const auto& have : haves) left[have.object->GetFormID()] = have.count - have.worn;
			for (int i = 0; i < rules::kSlots; ++i) {
				if (hung[i] && !whose.contains(hung[i])) hung[i] = 0;  // no longer carried
				// Out in a hand, it keeps its slot to go back to.
				if (hung[i] && --left[hung[i]] >= 0) hangs[i] = static_cast<std::uint64_t>(hung[i]) << 8;
			}
		}
		// What is in use hangs where the game puts it, so what was there moves over if it can. If not, both are seen.
		for (int i = 0; i < rules::kSlots; ++i) {
			if (!hangs[i] || !used[i] || !whose.contains(static_cast<std::uint32_t>(hangs[i] >> 8))) continue;
			for (const int other : rules::SlotsFor(whose[static_cast<std::uint32_t>(hangs[i] >> 8)]->kind)) {
				if (used[other] || hangs[other]) continue;
				hangs[other] = std::exchange(hangs[i], 0);
				break;
			}
			if (const auto id = static_cast<std::uint32_t>(hangs[i] >> 8); id && a_crowded && i != rules::kQuiver) {
				a_crowded->push_back({ i, id, static_cast<int>(whose[id]->kind) });
			}
		}
		for (int i = 0; i < rules::kSlots; ++i) {
			const auto id = static_cast<std::uint32_t>(hangs[i] >> 8);
			if (id && whose.contains(id)) out.push_back({ i, id, static_cast<int>(whose[id]->kind) });
		}
		return out;
	}

	int Room(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count)
	{
		if (CarryMode() == kNormal || Changed(a_player) || !a_object->GetPlayable()) return a_count;
		const auto kind = KindOf(a_object);
		if (kind == rules::Kind::kNoRoom) return a_count;
		Drain();
		const auto haves = Read(a_player);
		if (InRow(kind)) {
			const auto same = std::ranges::find_if(haves, [&](const Have& a_have) { return a_have.object == a_object; });
			return rules::RowRoom(kind, RowCount(haves, kind), same == haves.end() ? 0 : same->count, a_count);
		}
		const int  before = Overflow(a_player, haves);
		const auto id = a_object->GetFormID();
		for (int take = a_count; take > 0; --take) {
			auto       trial = haves;
			const auto found = std::find_if(trial.begin(), trial.end(), [&](const Have& a_have) { return a_have.object == a_object; });
			if (found != trial.end()) {
				found->count += take;
			} else {
				trial.push_back({ a_object, kind, take });
			}
			const auto saved = arrived;
			arrived[id] += take;
			const bool fits = Overflow(a_player, trial) <= before;
			arrived = saved;
			if (fits) return take;
		}
		return 0;
	}

	bool Rowed(RE::TESBoundObject* a_object) { return a_object && a_object->GetPlayable() && InRow(KindOf(a_object)); }

	std::vector<RE::FormID> Bottles(RE::PlayerCharacter* a_player)
	{
		std::vector<RE::FormID> out;
		if (CarryMode() != kHardcore || !a_player || Changed(a_player)) return out;
		for (const auto& have : Read(a_player)) {
			if (have.kind != rules::Kind::kPotion) continue;
			for (int i = 0; i < have.count && static_cast<int>(out.size()) < rules::kBottles; ++i) out.push_back(have.object->GetFormID());
		}
		return out;
	}

	std::vector<Plan> Swaps(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count)
	{
		std::vector<Plan> out;
		const auto        kind = KindOf(a_object);
		if (!InRow(kind)) return out;
		const auto haves = Read(a_player);
		const bool arrows = kind == rules::Kind::kAmmo;
		// More of a kind there are already a hundred of can't be made room for.
		if (arrows && std::ranges::any_of(haves, [&](const Have& a_have) { return a_have.object == a_object; })) return out;
		for (const auto& have : haves) {
			if (have.kind != kind || have.object == a_object) continue;
			const int  count = arrows ? have.count : std::min(std::max(a_count, 1), have.count);
			const auto id = have.object->GetFormID();
			Plan       plan{ std::format("swap{:08X}", id), "Swap out: " + Name(have.object) };
			plan.drops.push_back({ id, count, arrows && have.worn > 0 });
			plan.note = have.count == 1 ? "Drops the only one you have" : count == have.count ? std::format("Drops all {}", have.count) : std::format("Drops {} of your {}", count == 1 ? "one" : std::to_string(count), have.count);
			out.push_back(std::move(plan));
		}
		return out;
	}

	std::string RowFull(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object)
	{
		const auto kind = KindOf(a_object);
		if (!InRow(kind)) return {};
		const int count = RowCount(Read(a_player), kind);
		return kind == rules::Kind::kPotion ? std::format("Potions {} / {}: full", count, rules::kBottles) : std::format("Arrows {} / {} kinds: full", count, rules::kArrowKinds);
	}

	bool Big(RE::TESBoundObject* a_object)
	{
		const auto kind = a_object ? KindOf(a_object) : rules::Kind::kNoRoom;
		return CarryMode() == kHardcore && a_object->GetPlayable() && (rules::IsArmour(kind) || (rules::IsGear(kind) && kind != rules::Kind::kAmmo));
	}

	void Forget(RE::FormID a_id, const std::string& a_slot)
	{
		for (int i = 0; i < rules::kSlots; ++i) {
			if (hung[i] == a_id && a_slot == rules::SlotName(i)) {
				hung[i] = 0;
				return;
			}
		}
		// Shown on the other side, because something in use has its place.
		for (auto& id : hung) {
			if (id == a_id) {
				id = 0;
				return;
			}
		}
	}

	std::vector<Plan> Plans(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const std::string& a_from, bool a_slots)
	{
		using rules::Kind;
		std::vector<Plan> out;
		if (Changed(a_player)) return out;
		Drain();
		const bool hard = CarryMode() == kHardcore;
		const auto kind = KindOf(a_object);
		const auto id = a_object->GetFormID();
		const auto haves = Read(a_player);
		const auto carried = [&](RE::FormID a_id) {
			const auto found = std::ranges::find_if(haves, [&](const Have& a_have) { return a_have.object->GetFormID() == a_id; });
			return found == haves.end() ? nullptr : &*found;
		};
		const auto* right = a_player->GetEquippedObject(false);
		const auto* left = a_player->GetEquippedObject(true);

		if (hard && rules::IsArmour(kind)) {
			const auto* armor = a_object->As<RE::TESObjectARMO>();
			const auto  parts = armor ? armor->GetSlotMask().underlying() : 0u;
			const auto  loadout = Assign(haves);
			rules::Board board;
			int          from = rules::kFromThem;
			for (int i = 0; i < rules::kSlots; ++i) {
				const auto  there = static_cast<RE::FormID>(loadout.stowed.slot[i] >> 8);
				const auto* have = there ? carried(there) : nullptr;
				if (have) board.slot[i] = { there, have->kind };
				if (a_from == rules::SlotName(i)) from = i;
			}
			if (a_from == "them" || from >= 0) {
				Plan plan{ "wear", "Wear it" };
				auto after = board;
				if (from >= 0) after.slot[from] = {};
				for (const auto& [object, data] : a_player->GetInventory()) {
					const auto* worn = object ? object->As<RE::TESObjectARMO>() : nullptr;
					if (!worn || !data.second || !data.second->IsWorn() || !(worn->GetSlotMask().underlying() & parts)) continue;
					const auto other = KindOf(object);
					const int  place = rules::IsArmour(other) ? rules::FreeSlot(after, other) : -1;
					if (place >= 0) {
						after.slot[place] = { object->GetFormID(), other };
						plan.stows.push_back({ object->GetFormID(), labels[place] });
					} else if (rules::IsArmour(other)) {
						plan.drops.push_back({ object->GetFormID(), 1, true });
					} else {
						plan.off.push_back(object->GetFormID());
					}
				}
				for (const auto& slot : after.slot) plan.after.push_back(slot.id);
				out.push_back(std::move(plan));
			}
			// On either hip, in place of a weapon or of other armour, which moves to the other if that is free.
			for (const auto& option : rules::Options(board, { id, kind }, from)) {
				Plan plan{ rules::SlotName(option.slot), labels[option.slot] };
				plan.self = a_from != "them" && from < 0;
				for (const auto& slot : option.after.slot) plan.after.push_back(slot.id);
				for (const auto& move : option.moves) plan.moves.push_back({ move.id, labels[move.to] });
				for (const auto drop : option.drops) plan.drops.push_back({ drop, 1, false });
				out.push_back(std::move(plan));
			}
			return out;
		}
		if (!hard && rules::IsArmour(kind)) {
			const int own = rules::SlotsFor(kind).front();
			if (a_from == "pack") {
				Plan wear{ "wear", "Wear it" };
				wear.after.assign(std::begin(hung), std::end(hung));
				out.push_back(std::move(wear));
			}
			Plan plan;
			plan.after.assign(std::begin(hung), std::end(hung));
			auto& belt = plan.after[own];
			if (a_from == rules::SlotName(own)) {
				plan.to = "wear";
				plan.text = "Wear it";
				belt = 0;
			} else {
				plan.to = rules::SlotName(own);
				plan.text = "On belt";
				plan.self = a_from != "pack";
				if (belt && belt != id && carried(belt)) plan.pack.push_back(belt);
				belt = id;
			}
			if (a_slots) out.push_back(std::move(plan));
			return out;
		}
		if (!rules::IsGear(kind) || InRow(kind)) return out;

		if (hard) {
			const auto   loadout = Assign(haves);
			rules::Board board;
			for (int i = 0; i < rules::kSlots; ++i) {
				const auto  there = static_cast<RE::FormID>(loadout.stowed.slot[i] >> 8);
				const auto* have = there ? carried(there) : nullptr;
				if (have) board.slot[i] = { there, have->kind };
			}
			const auto held = [&](const RE::TESForm* a_form) {
				const auto* have = a_form ? carried(a_form->GetFormID()) : nullptr;
				return have ? rules::Thing{ a_form->GetFormID(), have->kind } : rules::Thing{};
			};
			board.right = held(right);
			if (!(board.right.id && rules::TwoHanded(board.right.kind))) board.left = held(left);
			int from = a_from == "R" ? rules::kFromRight : a_from == "L" ? rules::kFromLeft : rules::kFromThem;
			for (int i = 0; i < rules::kSlots; ++i) {
				if (a_from == rules::SlotName(i)) from = i;
			}
			for (const auto& option : rules::Options(board, { id, kind }, from)) {
				Plan plan{ option.slot >= 0 ? rules::SlotName(option.slot) : option.hand == 2 ? "L" : "R",
					option.slot >= 0 ? labels[option.slot] : option.hand == 3 ? "Both hands" : option.hand == 2 ? "Left hand" : "Right hand" };
				plan.hand = option.hand;
				plan.self = option.slot >= 0 && (from == rules::kFromRight || from == rules::kFromLeft);
				for (const auto& slot : option.after.slot) plan.after.push_back(slot.id);
				for (const auto& move : option.moves) plan.moves.push_back({ move.id, labels[move.to] });
				for (const auto& stow : option.stows) plan.stows.push_back({ stow.id, labels[stow.to] });
				for (const auto drop : option.drops) {
					const auto* have = carried(drop);
					plan.drops.push_back({ drop, have && have->kind == Kind::kAmmo ? have->count : 1, have && have->kind == Kind::kAmmo && have->worn > 0 });
				}
				for (const auto drop : option.lets) plan.drops.push_back({ drop, 1, true });
				if (option.trade) plan.other = from == rules::kFromRight ? board.left.id : board.right.id;
				// A spell only leaves the hand.
				for (const auto* form : { right, left }) {
					const bool this_ = form == right ? (option.hand & 1) != 0 : (option.hand & 2) != 0;
					if (form && this_ && form->Is(RE::FormType::Spell) && std::ranges::find(plan.off, form->GetFormID()) == plan.off.end()) plan.off.push_back(form->GetFormID());
				}
				out.push_back(std::move(plan));
			}
			return out;
		}

		std::uint32_t now[rules::kSlots]{};
		for (int i = 0; i < rules::kSlots; ++i) now[i] = carried(hung[i]) ? hung[i] : 0;
		// Where it is now: a slot, or a hand, which may have a slot kept for it.
		const bool fromHand = a_from == "R" || a_from == "L";
		const bool fromSlot = !fromHand && a_from != "pack" && a_from != "them";
		int        home = -1;
		for (int i = 0; i < rules::kSlots; ++i) {
			if (now[i] != id || (!fromHand && !fromSlot)) continue;
			if (home < 0 || a_from == rules::SlotName(i)) home = i;
		}

		for (const int i : a_slots ? rules::SlotsFor(kind) : std::vector<int>{}) {
			if ((fromSlot && i == home) || kind == Kind::kAmmo) continue;
			Plan plan{ rules::SlotName(i), labels[i] };
			plan.after.assign(std::begin(now), std::end(now));
			plan.self = fromHand;
			const auto there = i == home ? 0u : now[i];
			if (home >= 0) plan.after[static_cast<std::size_t>(home)] = 0;
			plan.after[static_cast<std::size_t>(i)] = id;
			if (const auto* other = there ? carried(there) : nullptr) {
				const auto fits = rules::SlotsFor(other->kind);
				int        to = -1;
				if (home >= 0 && std::ranges::find(fits, home) != fits.end()) to = home;
				for (const int j : fits) {
					if (to < 0 && j != i && !now[j]) to = j;
				}
				if (to >= 0) {
					plan.after[static_cast<std::size_t>(to)] = there;
					plan.moves.push_back({ there, labels[to] });
				} else {
					plan.pack.push_back(there);
				}
			}
			out.push_back(std::move(plan));
		}
		if (kind == Kind::kAmmo) return out;

		const bool both = kind == Kind::kGreatsword || kind == Kind::kBattleaxe || kind == Kind::kBow || kind == Kind::kCrossbow;
		const bool leftOnly = kind == Kind::kShield || kind == Kind::kTorch;
		const auto wide = [](const RE::TESForm* a_form) {
			const auto* weapon = a_form ? a_form->As<RE::TESObjectWEAP>() : nullptr;
			return weapon && (weapon->IsBow() || weapon->IsCrossbow() || weapon->IsTwoHandedSword() || weapon->IsTwoHandedAxe());
		};
		const auto hold = [&](int a_hand) {
			Plan plan{ a_hand == 2 ? "L" : "R", a_hand == 3 ? "Both hands" : a_hand == 2 ? "Left hand" : "Right hand" };
			plan.hand = a_hand;
			plan.after.assign(std::begin(now), std::end(now));
			std::vector<const RE::TESForm*> others;
			if (((a_hand & 1) || wide(right)) && a_from != "R") others.push_back(right);
			if (((a_hand & 2) || wide(left)) && a_from != "L" && (left != right || !wide(left))) others.push_back(left);
			for (const auto* form : others) {
				if (!form) continue;
				const auto* have = carried(form->GetFormID());
				const auto* weapon = form->As<RE::TESObjectWEAP>();
				if (fromHand && weapon && have && !wide(form)) {
					plan.other = form->GetFormID();  // the two change hands
					continue;
				}
				plan.off.push_back(form->GetFormID());
			}
			out.push_back(std::move(plan));
		};
		if (both) {
			if (!fromHand) hold(3);
		} else {
			if (!leftOnly && a_from != "R") hold(1);
			if (a_from != "L") hold(2);
		}
		return out;
	}

	void Begin(RE::PlayerCharacter* a_player, const Plan& a_plan)
	{
		Shed(a_player, a_plan);
		for (std::size_t i = 0; i < a_plan.after.size() && i < rules::kSlots; ++i) hung[i] = a_plan.after[i];
	}

	void Save(SKSE::SerializationInterface* a_save)
	{
		if (!a_save->OpenRecord('HUNG', 1) || !a_save->WriteRecordData(hung, sizeof(hung))) logger::error("The slots could not be saved");
		if (told && !a_save->OpenRecord('TOLD', 1)) logger::error("That slowing down was explained could not be saved");
	}

	void Load(SKSE::SerializationInterface* a_save, std::uint32_t a_length)
	{
		// There have been more slots than now, and fewer.
		std::uint32_t old[32]{};
		if (a_length > sizeof(old) || a_save->ReadRecordData(old, a_length) != a_length) return;
		for (int i = 0; i < rules::kSlots; ++i) {
			RE::FormID id = 0;
			hung[i] = old[i] && a_save->ResolveFormID(old[i], id) ? id : 0;
		}
	}

	void Told() { told = true; }

	void Revert()
	{
		std::ranges::fill(hung, 0u);
		told = false;
	}

	bool MustHold(RE::PlayerCharacter* a_player)
	{
		if (suspended || CarryMode() != kHardcore || !a_player || Changed(a_player)) return false;
		auto stowed = Assign(Read(a_player)).stowed;
		for (const bool left : { false, true }) {
			auto* form = a_player->GetEquippedObject(left);
			auto* object = form ? form->As<RE::TESBoundObject>() : nullptr;
			if (!object || (left && form == a_player->GetEquippedObject(false) && rules::TwoHanded(KindOf(object)))) continue;
			const auto kind = KindOf(object);
			if (rules::IsGear(kind) && kind != rules::Kind::kTorch && !stowed.Take(1, kind)) return true;
		}
		return false;
	}

	bool CanStow(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object)
	{
		if (CarryMode() != kHardcore) return true;
		const auto kind = KindOf(a_object);
		if (!rules::Stows(kind) || kind == rules::Kind::kAmmo) return true;
		return Assign(Read(a_player)).stowed.Take(1, kind);
	}

	bool Ask(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count, std::vector<Plan>& a_choices)
	{
		a_choices.clear();
		if (CarryMode() != kHardcore || !a_object->GetPlayable() || Changed(a_player)) return false;
		const auto kind = KindOf(a_object);
		if (kind == rules::Kind::kNoRoom) return false;
		if (InRow(kind)) {
			// They just go in, until the row is full.
			if (Room(a_player, a_object, a_count) > 0) return false;
			a_choices = Swaps(a_player, a_object, a_count);
			return true;
		}
		if (!rules::IsGear(kind) && !rules::IsArmour(kind)) return Room(a_player, a_object, a_count) <= 0;  // the pouch is full: nothing to offer
		a_choices = Plans(a_player, a_object, "them", true);
		return !(kind == rules::Kind::kAmmo && a_choices.empty());  // arrows like those in the quiver just go in
	}

	std::string WhyNot(RE::TESBoundObject* a_object)
	{
		if (Rowed(a_object)) {
			return KindOf(a_object) == rules::Kind::kPotion ? std::format("You can't carry more than {} potions and poisons", rules::kBottles) : std::format("You can't carry more than {} of those", rules::kArrows);
		}
		return rules::IsGear(KindOf(a_object)) ? "Can't pick up. No free slots, and nowhere to stow what's in your hands" : "No room in your pouch";
	}

	void Reserve(RE::TESBoundObject* a_object, const Plan& a_plan)
	{
		for (std::size_t i = 0; i < a_plan.after.size() && i < rules::kSlots; ++i) hung[i] = a_plan.after[i];
		wanted = {};
		if (a_plan.to == "wear") wanted = { a_object->GetFormID(), 4, std::chrono::steady_clock::now() };
		if (a_plan.hand) wanted = { a_object->GetFormID(), a_plan.hand, std::chrono::steady_clock::now() };
		logger::info("Hardcore: {:08X} to {}, dropping {}", a_object->GetFormID(), a_plan.text, a_plan.drops.size());
	}

	void Shed(RE::PlayerCharacter* a_player, const Plan& a_plan)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		for (const auto& drop : a_plan.drops) {
			auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(drop.id);
			if (!object || !equip) continue;
			if (drop.worn && InHand(object)) {
				Add(drop.id, a_player->GetEquippedObject(true) == object && a_player->GetEquippedObject(false) != object, a_plan.hand != 0);
				continue;
			}
			if (drop.worn) equip->UnequipObject(a_player, object, nullptr, object->Is(RE::FormType::Ammo) ? drop.count : 1, nullptr, false, true, true, true);
			SetDown(a_player, object, drop.count, "Dropped: ");
		}
	}

	bool Place(RE::PlayerCharacter* a_player, std::uint64_t a_key, int a_x, int a_y, bool a_turned)
	{
		if (CarryMode() == kNormal && !Packed()) return false;
		const auto   haves = Read(a_player);
		rules::Grid  grid(Width(), Height());
		rules::Kind  kind{};
		bool         found = false;
		for (const auto& have : haves) {
			if (!InGrid(have)) continue;
			for (int i = 0; i < Tiles(have); ++i) {
				const auto key = Key(have, i);
				if (key == a_key) {
					kind = have.kind;
					found = true;
				} else if (const auto spot = spots.find(key); spot != spots.end()) {
					grid.Fill(spot->second.x, spot->second.y, rules::Turned(rules::SizeOf(have.kind), spot->second.turned));
				}
			}
		}
		if (!found || !grid.Fits(a_x, a_y, rules::Turned(rules::SizeOf(kind), a_turned))) return false;
		spots[a_key] = { a_x, a_y, a_turned };
		return true;
	}
}
