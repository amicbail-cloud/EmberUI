#include "Carry.h"

#include "Game.h"
#include "Rules.h"
#include "Settings.h"

namespace
{
	constexpr int kPackWidth = 12, kPackHeight = 13;
	constexpr int kPouchWidth = 12, kPouchHeight = 5;

	struct Have
	{
		RE::TESBoundObject* object{};
		rules::Kind         kind{ rules::Kind::kNoRoom };
		int                 count{};
		int                 worn{};  // copies worn or in a hand
		bool                right{}, left{};
	};

	std::map<RE::FormID, int> arrived;  // new to the player since the last check
	std::map<RE::FormID, int> removed;  // taken off since the last check
	std::set<RE::FormID>      chosen;   // of those, taken off by the player in a menu
	rules::Spots              spots;    // where things sit in the grid, for this session
	std::atomic_bool          queued = false;
	std::atomic_bool          suspended = false;

	int Mode() { return Settings::Get().carryMode; }

	// A werewolf or a vampire lord: the change strips and re-arms the player, so leave everything be.
	bool Changed(RE::PlayerCharacter* a_player)
	{
		const auto* race = a_player->GetRace();
		return race && !race->GetPlayable();
	}
	int Width() { return Mode() == carry::kHardcore ? kPouchWidth : kPackWidth; }
	int Height() { return Mode() == carry::kHardcore ? kPouchHeight : kPackHeight; }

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

	std::vector<Have> Read(RE::PlayerCharacter* a_player)
	{
		std::vector<Have> out;
		for (auto& [object, data] : a_player->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !object->GetPlayable() || object->Is(RE::FormType::LeveledItem)) continue;
			Have have{ object, entry->IsQuestObject() ? rules::Kind::kNoRoom : KindOf(object), count };
			if (entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (!list) continue;
					const bool right = list->HasType(RE::ExtraDataType::kWorn);
					const bool left = list->HasType(RE::ExtraDataType::kWornLeft);
					have.right = have.right || right;
					have.left = have.left || left;
					// Worn ammunition is the whole stack.
					have.worn += have.kind == rules::Kind::kAmmo && (right || left) ? count : static_cast<int>(right) + static_cast<int>(left);
				}
			}
			have.worn = std::min(have.worn, count);
			if (have.kind != rules::Kind::kNoRoom) out.push_back(have);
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
		return loose <= 0 ? 0 : rules::Stacks(a_have.kind) ? 1 : loose;
	}

	// In the grid at all: everything not worn in Grid; in Hardcore only the small things, in the pouch.
	bool InGrid(const Have& a_have) { return Mode() == carry::kGrid || !(rules::IsGear(a_have.kind) || rules::IsArmour(a_have.kind)); }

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

	// ---------- Grid, and the pouch of Hardcore ----------

	void CheckGrid(RE::PlayerCharacter* a_player, const std::vector<Have>& a_haves)
	{
		std::vector<rules::Tile>              old, fresh;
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
		for (const auto key : rules::Arrive(old, fresh, Width(), Height(), spots)) {
			const auto* have = whose[key];
			refused[have->object] += rules::Stacks(have->kind) ? have->count - have->worn : 1;
		}
		for (const auto& [object, count] : refused) {
			SetDown(a_player, object, count, "No room. Set down: ");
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

	// Takes it up in a free hand. False if it needs more hands than are free.
	bool TakeUp(RE::PlayerCharacter* a_player, const Have& a_have, Hands& a_hands)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (!equip) return false;
		using rules::Kind;
		const auto slot = [](bool a_left) { return RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? 0x13F43 : 0x13F42); };
		const bool both = a_have.kind == Kind::kGreatsword || a_have.kind == Kind::kBattleaxe || a_have.kind == Kind::kBow || a_have.kind == Kind::kCrossbow;
		if (both) {
			if (a_hands.right || a_hands.left) return false;
			equip->EquipObject(a_player, a_have.object);
			a_hands = { true, true };
		} else if (a_have.kind == Kind::kShield || a_have.kind == Kind::kTorch) {
			if (a_hands.left) return false;
			equip->EquipObject(a_player, a_have.object);
			a_hands.left = true;
		} else if (a_have.kind == Kind::kAmmo) {
			return false;
		} else if (!a_hands.right) {
			equip->EquipObject(a_player, a_have.object, nullptr, 1, slot(false));
			a_hands.right = true;
		} else if (!a_hands.left) {
			equip->EquipObject(a_player, a_have.object, nullptr, 1, slot(true));
			a_hands.left = true;
		} else {
			return false;
		}
		return true;
	}

	struct Loadout
	{
		rules::Stowed                             stowed;
		std::vector<const Have*>                  held;       // in a hand, with nowhere to hang
		std::vector<std::pair<const Have*, bool>> homeless;   // came or came off, with no slot; true if it came off
	};

	// Hangs things in the order: what was already there, what is in the hands, then what is new.
	Loadout Assign(const std::vector<Have>& a_haves)
	{
		Loadout out;
		std::map<std::uint64_t, const Have*> whose;
		struct New
		{
			const Have* have;
			std::uint64_t key;
			bool cameOff;
		};
		std::vector<New> later;
		for (const auto& have : a_haves) {
			if (!rules::IsGear(have.kind)) continue;
			const auto id = have.object->GetFormID();
			const int  came = arrived.contains(id) ? arrived[id] : 0;
			const int  off = removed.contains(id) ? removed[id] : 0;
			const int  loose = Tiles(have);
			const int  added = std::min(came + off, loose);
			for (int i = 0; i < loose; ++i) {
				if (i >= loose - added) {
					later.push_back({ &have, Key(have, i), came == 0 });
				} else {
					out.stowed.Take(Key(have, i), have.kind);
				}
			}
		}
		// What is worn or in hand sheathes to its own place, if that is free. Arrows in use come first.
		for (const auto& have : a_haves) {
			if (!rules::IsGear(have.kind) || have.worn <= 0) continue;
			const int copies = have.kind == rules::Kind::kAmmo ? 1 : have.worn;
			for (int i = 0; i < copies; ++i) {
				if (!out.stowed.Take(Key(have, 128 + i), have.kind)) out.held.push_back(&have);
			}
		}
		for (const auto& item : later) {
			if (!out.stowed.Take(item.key, item.have->kind)) out.homeless.emplace_back(item.have, item.cameOff);
		}
		return out;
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

	void CheckGear(RE::PlayerCharacter* a_player, const std::vector<Have>& a_haves)
	{
		const auto loadout = Assign(a_haves);
		auto       hands = HandsNow(a_player);
		for (const auto& [have, cameOff] : loadout.homeless) {
			// Something just taken off goes to a free hand only if a swap took its place: with both hands
			// empty the player put it away on purpose, and there is nowhere for it.
			const bool swapped = hands.right || hands.left;
			if ((!cameOff || swapped) && TakeUp(a_player, *have, hands)) {
				Notify("Nowhere to hang it. In your hand: " + Name(have->object));
			} else {
				SetDown(a_player, have->object, have->kind == rules::Kind::kAmmo ? have->count - have->worn : 1, "Nowhere to carry it. Set down: ");
			}
		}
		std::uint32_t claimed = 0;
		for (const auto& have : a_haves) {
			if (!rules::IsArmour(have.kind)) continue;
			const auto id = have.object->GetFormID();
			const int  came = std::min(arrived.contains(id) ? arrived[id] : 0, Tiles(have));
			const int  off = std::min(removed.contains(id) ? removed[id] : 0, Tiles(have) - came);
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

	void Run()
	{
		queued = false;
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* ui = RE::UI::GetSingleton();
		if (suspended || Mode() == carry::kNormal || (player && Changed(player))) {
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
		if (arrived.empty() && removed.empty()) return;
		auto haves = Read(player);
		// Stripped by the game and not by the player: it stays in the inventory. A weapon that something
		// else has taken the hand of is still dealt with.
		const auto hands = HandsNow(player);
		for (const auto& have : haves) {
			const auto id = have.object->GetFormID();
			if (!chosen.contains(id) && !(rules::IsGear(have.kind) && (hands.right || hands.left))) removed.erase(id);
		}
		if (Mode() == carry::kHardcore) CheckGear(player, haves);
		// Read again: the gear check may have dropped or put on things.
		CheckGrid(player, Read(player));
		arrived.clear();
		removed.clear();
		chosen.clear();
	}

	// Weapons put away: anything in hand with nowhere to hang is let go.
	void Sheathed()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (suspended || Mode() != carry::kHardcore || !player || !equip || Changed(player)) return;
		const auto haves = Read(player);
		const auto loadout = Assign(haves);
		for (const auto* have : loadout.held) {
			equip->UnequipObject(player, have->object, nullptr, 1, nullptr, false, true, true, true);
			SetDown(player, have->object, 1, "You can't stow it. Dropped: ");
		}
	}

	class Events :
		public RE::BSTEventSink<RE::TESContainerChangedEvent>,
		public RE::BSTEventSink<RE::TESEquipEvent>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
		public RE::BSTEventSink<SKSE::ActionEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
		{
			if (a_event && !suspended && Mode() != carry::kNormal && a_event->newContainer == 0x14 && a_event->itemCount > 0) {
				SKSE::GetTaskInterface()->AddTask([id = a_event->baseObj, count = a_event->itemCount]() {
					arrived[id] += count;
					carry::Check();
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
		{
			if (a_event && !suspended && Mode() != carry::kNormal && !a_event->equipped && a_event->actor && a_event->actor->IsPlayerRef()) {
				const auto* ui = RE::UI::GetSingleton();
				const bool  byPlayer = ui && (ui->GameIsPaused() || ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME));
				SKSE::GetTaskInterface()->AddTask([id = a_event->baseObject, byPlayer]() {
					removed[id] += 1;
					if (byPlayer) chosen.insert(id);
					carry::Check();
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && !a_event->opening && Mode() != carry::kNormal) carry::Check();
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const SKSE::ActionEvent* a_event, RE::BSTEventSource<SKSE::ActionEvent>*) override
		{
			if (a_event && a_event->actor && a_event->actor->IsPlayerRef() && a_event->type == SKSE::ActionEvent::Type::kEndSheathe) {
				SKSE::GetTaskInterface()->AddTask(Sheathed);
			}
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
		if (auto* actions = SKSE::GetActionEventSource()) actions->AddEventSink(events);
	}

	void Suspend() { suspended = true; }

	void Reset()
	{
		arrived.clear();
		removed.clear();
		chosen.clear();
		spots.clear();
		suspended = false;
	}

	void Check()
	{
		if (!queued.exchange(true)) SKSE::GetTaskInterface()->AddTask(Run);
	}

	std::string Describe(RE::PlayerCharacter* a_player)
	{
		const int mode = Mode();
		if (mode == kNormal) return {};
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
		const auto  over = rules::Pack(tiles, Width(), Height(), spots);
		std::string list;
		for (const auto& tile : tiles) {
			const auto found = spots.find(tile.key);
			if (found == spots.end()) continue;
			const auto  size = rules::Turned(rules::SizeOf(tile.kind), found->second.turned);
			const auto* have = whose[tile.key];
			list += std::format(R"({}{{"key":{},"id":"{:08X}","x":{},"y":{},"w":{},"h":{},"turned":{},"n":{}}})", list.empty() ? "" : ",",
				tile.key, have->object->GetFormID(), found->second.x, found->second.y, size.w, size.h,
				found->second.turned ? "true" : "false", rules::Stacks(have->kind) ? have->count - have->worn : 1);
		}
		std::string slots, loose;
		if (mode == kHardcore) {
			const auto loadout = Assign(haves);
			for (int i = 0; i < rules::kSlots; ++i) {
				if (loadout.stowed.slot[i]) {
					// Only what is really hung there, not what is in a hand and would be.
					const bool inHand = (loadout.stowed.slot[i] & 0xFF) >= 128;
					if (!inHand || i == rules::kQuiver) {
						slots += std::format(R"({}"{}":"{:08X}")", slots.empty() ? "" : ",", rules::SlotName(i), loadout.stowed.slot[i] >> 8);
					}
				}
			}
			for (const auto* have : loadout.held) {
				loose += std::format(R"({}"{:08X}")", loose.empty() ? "" : ",", have->object->GetFormID());
			}
		}
		return std::format(R"("mode":{},"gw":{},"gh":{},"over":{},"tiles":[{}],"slots":{{{}}},"loose":[{}],)", mode, Width(), Height(),
			over.size(), list, slots, loose);
	}

	bool CanStow(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object)
	{
		const auto kind = KindOf(a_object);
		if (!rules::IsGear(kind)) return true;
		auto loadout = Assign(Read(a_player));
		// It already has a place kept for it if it sheathes somewhere.
		for (int i = 0; i < rules::kSlots; ++i) {
			if (loadout.stowed.slot[i] >> 8 == a_object->GetFormID() && (loadout.stowed.slot[i] & 0xFF) >= 128) return true;
		}
		return loadout.stowed.Take(1, kind);
	}

	bool Place(RE::PlayerCharacter* a_player, std::uint64_t a_key, int a_x, int a_y, bool a_turned)
	{
		if (Mode() == kNormal) return false;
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
