#include "Carry.h"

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
		int        hand{};  // 1 right, 2 left, 3 both
		std::chrono::steady_clock::time_point since{};
	} wanted;                 // to go straight to a hand once it arrives, as chosen
	int                       packRows = kPackHeight;  // how far down the pack goes now
	struct Event
	{
		RE::FormID id;
		int        count;  // arrived, or 0 for a thing taken off
		bool       byPlayer;
	};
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

	std::vector<Have> Read(RE::PlayerCharacter* a_player)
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
			if (all) have.parts = std::max(1, apart + (count > copies ? 1 : 0));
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
		return loose <= 0 ? 0 : rules::Stacks(a_have.kind) ? a_have.parts : loose;
	}

	// In the grid at all: everything not worn; in Hardcore only the small things, in the pouch.
	bool InGrid(const Have& a_have) { return CarryMode() != carry::kHardcore || !(rules::IsGear(a_have.kind) || rules::IsArmour(a_have.kind)); }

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
		std::vector<const Have*>                  held;       // in a hand, with nowhere to hang
		std::vector<std::pair<const Have*, bool>> homeless;   // came or came off, with no slot; true if it came off
	};

	// Hangs things in the order: what was already there, what is in the hands, then what is new.
	Loadout Assign(const std::vector<Have>& a_haves)
	{
		Loadout                                               out;
		std::map<std::uint64_t, std::pair<const Have*, bool>> whose;  // and whether it only just came off
		std::vector<rules::Hang>                              things;
		for (const auto& have : a_haves) {
			if (!rules::IsGear(have.kind)) continue;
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
			// What is worn or in hand sheathes to its own place.
			const int copies = have.worn <= 0 ? 0 : have.kind == rules::Kind::kAmmo ? 1 : have.worn;
			for (int i = 0; i < copies; ++i) {
				const auto key = Key(have, 128 + i);
				whose[key] = { &have, false };
				things.push_back({ key, have.kind, 1 });
			}
		}
		std::map<std::uint64_t, int> rank;
		for (const auto& thing : things) rank[thing.key] = thing.rank;
		for (const auto key : out.stowed.Fill(things, hung)) {
			if (rank[key] == 1) {
				out.held.push_back(whose[key].first);
			} else if (rank[key] == 2) {
				out.homeless.emplace_back(whose[key]);
			}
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
				const int  came = std::min(arrived.contains(id) ? arrived[id] : 0, Tiles(have));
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
		}
		auto haves = Read(player);
		// Stripped by the game and not by the player: it stays in the inventory. A weapon that something
		// else has taken the hand of is still dealt with.
		const auto hands = HandsNow(player);
		for (const auto& have : haves) {
			const auto id = have.object->GetFormID();
			if (!chosen.contains(id) && !(rules::IsGear(have.kind) && (hands.right || hands.left))) removed.erase(id);
		}
		if (CarryMode() == carry::kHardcore) CheckGear(player, haves);
		// Read again: the gear check may have dropped or put on things.
		haves = Read(player);
		CheckGrid(player, haves);
		if (CarryMode() == carry::kHardcore) Remember(Assign(haves));
		arrived.clear();
		removed.clear();
		chosen.clear();
	}

	// Weapons put away: anything in hand with nowhere to hang is let go.
	void Sheathed()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (suspended || CarryMode() != carry::kHardcore || !player || !equip || Changed(player)) return;
		Drain();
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
			if (a_event && !suspended && CarryMode() != carry::kNormal && a_event->newContainer == 0x14 && a_event->itemCount > 0) {
				Note({ a_event->baseObj, a_event->itemCount, false });
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
		{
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
		{
			std::scoped_lock guard(lock);
			incoming.clear();
		}
		arrived.clear();
		removed.clear();
		chosen.clear();
		spots.clear();
		wanted = {};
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
		if (mode == kHardcore) {
			const auto  loadout = Assign(haves);
			Remember(loadout);
			const auto* state = a_player->AsActorState();
			const bool  drawn = state && state->IsWeaponDrawn();
			for (int i = 0; i < rules::kSlots; ++i) {
				if (loadout.stowed.slot[i]) {
					// Only what is really hung there. The game still counts a weapon as in the hand once it is put
					// away, but then it is on the body. A torch stays in the hand, drawn or not.
					const auto  id = static_cast<RE::FormID>(loadout.stowed.slot[i] >> 8);
					const bool  equipped = (loadout.stowed.slot[i] & 0xFF) >= 128;
					const auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(id);
					const bool  inHand = equipped && i != rules::kQuiver && (drawn || (object && object->Is(RE::FormType::Light)));
					if (!inHand) {
						slots += std::format(R"({}"{}":"{:08X}")", slots.empty() ? "" : ",", rules::SlotName(i), id);
						if (equipped && i != rules::kQuiver) {
							put += std::format(R"({}"{:08X}")", put.empty() ? "" : ",", id);
						}
					}
				}
			}
			for (const auto* have : loadout.held) {
				loose += std::format(R"({}"{:08X}")", loose.empty() ? "" : ",", have->object->GetFormID());
			}
		}
		return std::format(R"("mode":{},"gw":{},"gh":{},"over":{},"tiles":[{}],"slots":{{{}}},"loose":[{}],"put":[{}],)", mode, Width(), Height(),
			over.size(), list, slots, loose, put);
	}

	std::vector<Hung> Body(RE::PlayerCharacter* a_player)
	{
		std::vector<Hung> out;
		if (!a_player || Changed(a_player)) return out;
		Drain();
		const auto                           haves = Read(a_player);
		std::map<std::uint32_t, const Have*> whose;
		bool                                 used[rules::kSlots]{};
		for (const auto& have : haves) {
			if (!rules::IsGear(have.kind)) continue;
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
				const auto key = loadout.stowed.slot[i];
				if (!key || (key & 0xFF) >= 128) continue;
				const auto found = whose.find(static_cast<std::uint32_t>(key >> 8));
				if (found == whose.end()) continue;
				// What is in use has been put where the game puts it, so this goes to the other side.
				if (!used[i] && !hangs[i]) {
					hangs[i] = key;
					continue;
				}
				for (const int other : rules::SlotsFor(found->second->kind)) {
					if (!used[other] && !hangs[other] && !loadout.stowed.slot[other]) {
						hangs[other] = key;
						break;
					}
					// Or it has the slot of the very thing in use.
					if (!used[other] && !hangs[other] && (loadout.stowed.slot[other] & 0xFF) >= 128) {
						hangs[other] = key;
						break;
					}
				}
			}
		} else {
			std::map<std::uint32_t, int> left;
			for (const auto& have : haves) left[have.object->GetFormID()] = have.count - have.worn;
			for (int i = 0; i < rules::kSlots; ++i) {
				if (hung[i] && !whose.contains(hung[i])) hung[i] = 0;  // no longer carried
				// Out in a hand, it keeps its slot to go back to.
				if (hung[i] && --left[hung[i]] >= 0) hangs[i] = static_cast<std::uint64_t>(hung[i]) << 8;
			}
			// What is in use hangs where the game puts it, so what was there moves over if it can.
			for (int i = 0; i < rules::kSlots; ++i) {
				if (!hangs[i] || !used[i]) continue;
				const auto key = hangs[i];
				hangs[i] = 0;
				for (const int other : rules::SlotsFor(whose[static_cast<std::uint32_t>(key >> 8)]->kind)) {
					if (used[other] || hangs[other]) continue;
					hangs[other] = key;
					break;
				}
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
			Plan        plan{ "wear", "Wear it" };
			for (const auto& [object, data] : a_player->GetInventory()) {
				const auto* worn = object ? object->As<RE::TESObjectARMO>() : nullptr;
				if (!worn || !data.second || !data.second->IsWorn() || !(worn->GetSlotMask().underlying() & parts)) continue;
				if (rules::IsArmour(KindOf(object))) plan.drops.push_back({ object->GetFormID(), 1, true });
				else plan.off.push_back(object->GetFormID());
			}
			plan.after.assign(std::begin(hung), std::end(hung));
			out.push_back(std::move(plan));
			return out;
		}
		if (!rules::IsGear(kind)) return out;

		std::uint32_t now[rules::kSlots]{};
		bool          inUse[rules::kSlots]{};
		if (hard) {
			const auto loadout = Assign(haves);
			for (int i = 0; i < rules::kSlots; ++i) {
				now[i] = static_cast<std::uint32_t>(loadout.stowed.slot[i] >> 8);
				inUse[i] = (loadout.stowed.slot[i] & 0xFF) >= 128;
			}
		} else {
			for (int i = 0; i < rules::kSlots; ++i) now[i] = carried(hung[i]) ? hung[i] : 0;
		}
		// Where it is now: a slot, or a hand, which may have a slot kept for it.
		const bool fromHand = a_from == "R" || a_from == "L";
		const bool fromSlot = !fromHand && a_from != "pack" && a_from != "them";
		int        home = -1;
		for (int i = 0; i < rules::kSlots; ++i) {
			if (now[i] != id || (!fromHand && !fromSlot) || (hard && fromHand && !inUse[i]) || (hard && fromSlot && a_from != rules::SlotName(i))) continue;
			if (home < 0 || a_from == rules::SlotName(i)) home = i;
		}
		static const char* labels[rules::kSlots]{ "Left of back", "Right of back", "Bow", "Shield, on back", "Quiver", "Left hip", "Right hip", "Left of belt", "Right of belt" };

		bool free = home >= 0;
		for (const int i : a_slots ? rules::SlotsFor(kind) : std::vector<int>{}) {
			if (!now[i]) free = true;
			if ((fromSlot && i == home) || (kind == Kind::kAmmo && (!hard || now[i] == id))) continue;
			Plan plan{ rules::SlotName(i), labels[i] };
			plan.after.assign(std::begin(now), std::end(now));
			plan.self = fromHand || (hard && fromSlot && home >= 0 && inUse[home]);  // put away, the game still has it in the hand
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
					plan.moves = there;
					plan.movesTo = labels[to];
				} else if (hard) {
					plan.drops.push_back({ there, other->kind == Kind::kAmmo ? other->count : 1, inUse[i] });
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
			if (fromSlot && ((a_hand == 2 ? left : right) == a_object) && home >= 0 && inUse[home]) return;  // there already
			Plan plan{ a_hand == 2 ? "L" : "R", a_hand == 3 ? "Both hands" : a_hand == 2 ? "Left hand" : "Right hand" };
			plan.hand = a_hand;
			plan.after.assign(std::begin(now), std::end(now));
			plan.loose = hard && !free;
			std::vector<const RE::TESForm*> others;
			if (((a_hand & 1) || wide(right)) && a_from != "R") others.push_back(right);
			if (((a_hand & 2) || wide(left)) && a_from != "L" && (left != right || !wide(left))) others.push_back(left);
			std::map<RE::FormID, int> seen;
			for (const auto* form : others) {
				if (!form || (form == a_object && fromSlot && home >= 0 && inUse[home])) continue;
				const auto* have = carried(form->GetFormID());
				const auto* weapon = form->As<RE::TESObjectWEAP>();
				if (fromHand && weapon && have && !wide(form)) {
					plan.other = form->GetFormID();  // the two change hands
					continue;
				}
				int kept = 0;
				for (int i = 0; i < rules::kSlots; ++i) kept += now[i] == form->GetFormID() && inUse[i] ? 1 : 0;
				if (hard && have && seen[form->GetFormID()]++ >= kept) {
					plan.drops.push_back({ form->GetFormID(), 1, true });
				} else {
					plan.off.push_back(form->GetFormID());
				}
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
		Choice first{ a_plan.text };
		first.drops = a_plan.drops;
		if (auto* equip = RE::ActorEquipManager::GetSingleton()) {
			for (const auto& drop : first.drops) {
				auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(drop.id);
				if (!object) continue;
				if (drop.worn) equip->UnequipObject(a_player, object, nullptr, object->Is(RE::FormType::Ammo) ? drop.count : 1, nullptr, false, true, true, true);
				SetDown(a_player, object, drop.count, "Dropped: ");
			}
		}
		for (std::size_t i = 0; i < a_plan.after.size() && i < rules::kSlots; ++i) hung[i] = a_plan.after[i];
	}

	bool WouldDrop(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, bool a_worn)
	{
		if (CarryMode() != kHardcore) return false;
		const auto kind = KindOf(a_object);
		return rules::IsArmour(kind) || (rules::IsGear(kind) && (!a_worn || !CanStow(a_player, a_object)));
	}

	void Save(SKSE::SerializationInterface* a_save)
	{
		if (!a_save->OpenRecord('HUNG', 1) || !a_save->WriteRecordData(hung, sizeof(hung))) logger::error("The slots could not be saved");
	}

	void Load(SKSE::SerializationInterface* a_save, std::uint32_t a_length)
	{
		std::uint32_t old[rules::kSlots]{};
		if (a_length != sizeof(old) || a_save->ReadRecordData(old, sizeof(old)) != sizeof(old)) return;
		for (int i = 0; i < rules::kSlots; ++i) {
			RE::FormID id = 0;
			hung[i] = old[i] && a_save->ResolveFormID(old[i], id) ? id : 0;
		}
	}

	void Revert() { std::ranges::fill(hung, 0u); }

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

	bool Ask(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count, std::vector<Choice>& a_choices)
	{
		a_choices.clear();
		if (CarryMode() != kHardcore || !a_object->GetPlayable() || Changed(a_player)) return false;
		using rules::Kind;
		const auto kind = KindOf(a_object);
		if (kind == Kind::kNoRoom) return false;
		const auto id = a_object->GetFormID();
		if (rules::IsArmour(kind)) {
			const auto* armor = a_object->As<RE::TESObjectARMO>();
			const auto  wanted_ = armor ? armor->GetSlotMask().underlying() : 0u;
			Choice      choice{ "Wear it" };
			for (const auto& [object, data] : a_player->GetInventory()) {
				const auto* worn = object ? object->As<RE::TESObjectARMO>() : nullptr;
				if (worn && data.second && data.second->IsWorn() && (worn->GetSlotMask().underlying() & wanted_)) {
					// A shield is not in the way of armour, and rings and necklaces have the pouch to go in.
					choice.drops.push_back({ object->GetFormID(), 1, true });
				}
			}
			a_choices.push_back(std::move(choice));
			return true;
		}
		if (!rules::IsGear(kind)) return Room(a_player, a_object, a_count) <= 0;  // the pouch is full: nothing to offer

		const auto haves = Read(a_player);
		const auto loadout = Assign(haves);
		const auto name = [](int a_slot) {
			static const char* names[rules::kSlots]{ "on left of back", "on right of back", "with bow slot", "on back", "in quiver", "on left hip", "on right hip",
				"at left of belt", "at right of belt" };
			return names[a_slot];
		};
		const auto carried = [&](RE::FormID a_id) {
			const auto found = std::ranges::find_if(haves, [&](const Have& a_have) { return a_have.object->GetFormID() == a_id; });
			return found == haves.end() ? nullptr : &*found;
		};
		bool                free = false;
		std::vector<Choice> swaps;
		for (const int i : rules::SlotsFor(kind)) {
			const auto key = loadout.stowed.slot[i];
			Choice     choice{ i == rules::kBowSlot ? "Stow on back" : std::string("Stow ") + name(i) };
			choice.slot = i;
			if (!key) {
				free = true;
				a_choices.push_back(std::move(choice));
				continue;
			}
			const auto  there = static_cast<RE::FormID>(key >> 8);
			const auto* have = carried(there);
			if (kind == Kind::kAmmo && there == id) return false;  // more of the same go in with the rest
			const bool worn = (key & 0xFF) >= 128;
			choice.drops.push_back({ there, have && kind == Kind::kAmmo ? have->count : 1, worn });
			swaps.push_back(std::move(choice));
		}
		if (kind != Kind::kAmmo) {
			const bool both = kind == Kind::kGreatsword || kind == Kind::kBattleaxe || kind == Kind::kBow || kind == Kind::kCrossbow;
			const bool leftOnly = kind == Kind::kShield || kind == Kind::kTorch;
			const auto* right = a_player->GetEquippedObject(false);
			const auto* left = a_player->GetEquippedObject(true);
			const auto  wide = [](const RE::TESForm* a_form) {
				const auto* weapon = a_form ? a_form->As<RE::TESObjectWEAP>() : nullptr;
				return weapon && (weapon->IsBow() || weapon->IsCrossbow() || weapon->IsTwoHandedSword() || weapon->IsTwoHandedAxe());
			};
			const auto hold = [&](int a_hand) {
				Choice choice{ a_hand == 3 ? "Hold in both hands" : a_hand == 2 ? "Hold in left hand" : "Hold in right hand" };
				choice.hand = a_hand;
				std::vector<const RE::TESForm*> out;
				if ((a_hand & 1) || wide(right)) out.push_back(right);
				if (((a_hand & 2) || wide(left)) && (left != right || !wide(left))) out.push_back(left);
				std::map<RE::FormID, int> seen;
				for (const auto* form : out) {
					const auto* have = form ? carried(form->GetFormID()) : nullptr;
					if (!have) continue;  // empty, or a spell, which takes no room
					// Put away if a slot is kept for that copy of it, and dropped if not.
					int kept = 0;
					for (const auto key : loadout.stowed.slot) kept += (key >> 8) == form->GetFormID() && (key & 0xFF) >= 128 ? 1 : 0;
					if (seen[form->GetFormID()]++ < kept) {
						choice.away.push_back(form->GetFormID());
					} else {
						choice.drops.push_back({ form->GetFormID(), 1, true });
					}
				}
				choice.loose = !free;
				(choice.drops.empty() ? a_choices : swaps).push_back(std::move(choice));
			};
			if (both) {
				hold(3);
			} else {
				if (!leftOnly) hold(1);
				hold(2);
			}
		}
		std::ranges::move(swaps, std::back_inserter(a_choices));
		return true;
	}

	void Make(RE::TESBoundObject* a_object, const Choice& a_choice)
	{
		if (a_choice.slot >= 0) hung[a_choice.slot] = a_object->GetFormID();
		wanted = {};
		if (a_choice.hand) wanted = { a_object->GetFormID(), a_choice.hand, std::chrono::steady_clock::now() };
		logger::info("Hardcore: {} for {:08X}, dropping {}", a_choice.text, a_object->GetFormID(), a_choice.drops.size());
	}

	void Shed(RE::PlayerCharacter* a_player, const Choice& a_choice)
	{
		auto* equip = RE::ActorEquipManager::GetSingleton();
		for (const auto& drop : a_choice.drops) {
			auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(drop.id);
			if (!object || !equip) continue;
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
