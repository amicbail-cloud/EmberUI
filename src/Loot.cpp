#include "Loot.h"

#include "Game.h"
#include "Json.h"
#include "Settings.h"

#include <set>

namespace
{
	struct Item
	{
		RE::TESBoundObject* object;
		std::int32_t        count;
		std::int32_t        value;
		float               weight;
		std::string         name;
		const char*         icon;
		std::string         stat;  // "null" or ["dmg",12]
		bool                better;
	};

	enum class Action
	{
		kNone,
		kUp,
		kDown,
		kTake,
		kTakeAll,
		kSearch
	};

	RE::ObjectRefHandle  current;
	std::vector<Item>    items;
	std::size_t          selected = 0;
	std::atomic_bool     showing = false;
	std::atomic_bool     claiming = false;  // the panel has something to act on, so its buttons are ours
	std::atomic_bool     stale = true;
	std::string          cached = R"("loot":null)";

	// The container or body under the crosshair, when the game would let you open it.
	RE::TESObjectREFR* Aimed(RE::PlayerCharacter* a_player)
	{
		const auto* pick = RE::CrosshairPickData::GetSingleton();
		const auto  ref = pick ? pick->GetActiveTarget().get() : RE::NiPointer<RE::TESObjectREFR>{};
		const auto* controls = RE::ControlMap::GetSingleton();
		if (!ref || a_player->IsInCombat() || !controls || !controls->IsActivateControlsEnabled()) {
			return nullptr;
		}
		auto* base = ref->GetBaseObject();
		// Scripted objects that block ordinary activation are left to the game.
		if (!base || ref->IsDisabled() || ref->IsActivationBlocked()) {
			return nullptr;
		}
		if (const auto* actor = ref->As<RE::Actor>()) {
			return actor->IsDead() ? ref.get() : nullptr;
		}
		return base->Is(RE::FormType::Container) ? ref.get() : nullptr;
	}

	const char* Icon(RE::TESBoundObject* a_object)
	{
		if (a_object->IsGold()) return "coin";
		if (a_object->IsLockpick()) return "pick";
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			switch (weapon->GetWeaponType()) {
			case RE::WEAPON_TYPE::kOneHandDagger:
				return "dagger";
			case RE::WEAPON_TYPE::kOneHandAxe:
			case RE::WEAPON_TYPE::kOneHandMace:
			case RE::WEAPON_TYPE::kTwoHandAxe:
				return "axe";
			case RE::WEAPON_TYPE::kBow:
			case RE::WEAPON_TYPE::kCrossbow:
				return "bow";
			case RE::WEAPON_TYPE::kStaff:
				return "gem";
			default:
				return "sword";
			}
		}
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) {
			return armor->IsShield() ? "shield" : "armor";
		}
		switch (a_object->GetFormType()) {
		case RE::FormType::Ammo:
			return "arrow";
		case RE::FormType::AlchemyItem:
			return a_object->As<RE::AlchemyItem>()->IsFood() ? "food" : "potion";
		case RE::FormType::Ingredient:
			return "leaf";
		case RE::FormType::Book:
		case RE::FormType::Scroll:
			return "book";
		case RE::FormType::KeyMaster:
			return "key";
		case RE::FormType::SoulGem:
			return "gem";
		case RE::FormType::Light:
			return "torch";
		default:
			return "bag";
		}
	}

	void Gather(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_ref)
	{
		items.clear();
		const auto* mine = a_player->GetEquippedObject(false);
		const auto* held = mine ? mine->As<RE::TESObjectWEAP>() : nullptr;

		for (auto& [object, data] : a_ref->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !object->GetPlayable() || object->Is(RE::FormType::LeveledItem)) {
				continue;
			}
			const char* name = entry->GetDisplayName();
			if (!name || !*name) {
				continue;
			}
			Item item{ object, count, entry->GetValue(), object->GetWeight(), game::Clean(name), Icon(object), "null", false };
			if (const auto* weapon = object->As<RE::TESObjectWEAP>()) {
				item.stat = std::format(R"(["dmg",{}])", weapon->GetAttackDamage());
				item.better = held && weapon->GetAttackDamage() > held->GetAttackDamage();
			} else if (auto* armor = object->As<RE::TESObjectARMO>()) {
				if (const float rating = armor->GetArmorRating(); rating > 0.0f) {
					item.stat = std::format(R"(["arm",{}])", std::lround(rating));
					const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(armor->GetSlotMask().underlying());
					auto*      worn = a_player->GetWornArmor(slot);
					item.better = worn && rating > worn->GetArmorRating();
				}
			}
			items.push_back(std::move(item));
		}
		// The engine hands these over in no particular order.
		std::ranges::sort(items, [](const Item& a_left, const Item& a_right) {
			return a_left.name != a_right.name ? a_left.name < a_right.name : a_left.object->GetFormID() < a_right.object->GetFormID();
		});
	}

	const char* LockName(RE::LOCK_LEVEL a_level)
	{
		switch (a_level) {
		case RE::LOCK_LEVEL::kVeryEasy:
			return "Novice";
		case RE::LOCK_LEVEL::kEasy:
			return "Apprentice";
		case RE::LOCK_LEVEL::kAverage:
			return "Adept";
		case RE::LOCK_LEVEL::kHard:
			return "Expert";
		case RE::LOCK_LEVEL::kVeryHard:
			return "Master";
		default:
			return "Requires key";
		}
	}

	bool Gamepad()
	{
		const auto* input = RE::BSInputDeviceManager::GetSingleton();
		return input && input->IsGamepadEnabled();
	}

	std::string Build(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_ref)
	{
		const bool  locked = a_ref->IsLocked();
		const bool  owned = a_ref->IsCrimeToActivate();
		std::string lock = "null";
		std::int32_t picks = 0;
		if (locked) {
			items.clear();
			lock = json::Str(LockName(a_ref->GetLockLevel()));
			for (const auto& [object, amount] : a_player->GetInventoryCounts()) {
				if (object->IsLockpick()) {
					picks = amount;
				}
			}
		} else {
			Gather(a_player, a_ref);
		}
		selected = items.empty() ? 0 : std::min(selected, items.size() - 1);

		std::string list;
		for (const auto& item : items) {
			list += std::format(R"({}{{"n":{},"i":"{}","v":{},"w":{},"q":{},"stat":{},"better":{}}})", list.empty() ? "" : ",",
				json::Str(item.name), item.icon, item.value, std::round(item.weight * 10.0f) / 10.0f, item.count, item.stat, json::Bool(item.better));
		}

		std::string keys;
		const auto  key = [&](const std::string& a_key, const char* a_text) {
			keys += std::format(R"({}[{},"{}"])", keys.empty() ? "" : ",", json::Str(a_key), a_text);
		};
		const bool pad = Gamepad();
		if (locked) {
			key(game::KeyName("Activate"), "Pick lock");
		} else if (items.empty()) {
			key(game::KeyName("Activate"), "Open");
		} else {
			key(game::KeyName("Activate"), owned ? "Steal" : "Take");
			key(game::KeyName(pad ? "Ready Weapon" : "Toggle POV"), "Search");
			if (!owned) {
				key(game::KeyName(pad ? "Jump" : "Ready Weapon"), "Take all");
			}
		}

		return std::format(R"("loot":{{"name":{},"items":[{}],"sel":{},"owned":{},"locked":{},"picks":{},"pad":{},"keys":[{}]}})",
			json::Str(game::Clean(a_ref->GetDisplayFullName())), list, selected, json::Bool(owned), lock, picks, json::Bool(pad), keys);
	}

	// Moves one stack to the player. Taking from an owner is reported to the game as theft, as its own menu does.
	void Take(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_ref, const Item& a_item)
	{
		const bool stealing = a_ref->IsCrimeToActivate();
		const auto reason = stealing ? RE::ITEM_REMOVE_REASON::kSteal : RE::ITEM_REMOVE_REASON::kRemove;
		RE::TESForm* owner = a_ref->GetOwner();
		if (!owner) {
			if (auto* cell = a_ref->GetParentCell()) {
				owner = cell->GetOwner();
			}
		}

		// Items with their own history (tempered, enchanted, named) keep it only if moved with their own data.
		std::vector<std::pair<RE::ExtraDataList*, std::int32_t>> parts;
		std::int32_t                                             left = a_item.count;
		auto                                                     inventory = a_ref->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == a_item.object; });
		if (const auto found = inventory.find(a_item.object); found != inventory.end() && found->second.second->extraLists) {
			for (auto* extra : *found->second.second->extraLists) {
				if (extra && left > 0) {
					const auto amount = std::min<std::int32_t>(std::max<std::int32_t>(extra->GetCount(), 1), left);
					parts.emplace_back(extra, amount);
					left -= amount;
				}
			}
		}
		if (left > 0) {
			parts.emplace_back(nullptr, left);
		}
		for (const auto& [extra, amount] : parts) {
			a_ref->RemoveItem(a_item.object, amount, reason, extra, a_player);
		}
		a_player->PlayPickUpSound(a_item.object, true, false);
		if (stealing) {
			a_player->StealAlarm(a_ref, a_item.object, a_item.count, a_item.value * a_item.count, owner, true);
		}
	}

	void Perform(Action a_action)
	{
		auto*      player = RE::PlayerCharacter::GetSingleton();
		const auto ref = current.get();
		if (!player || !ref || !claiming || Aimed(player) != ref.get()) {
			return;
		}
		// Read afresh: a second press can arrive before the list has been rebuilt after the first.
		Gather(player, ref.get());
		selected = items.empty() ? 0 : std::min(selected, items.size() - 1);
		switch (a_action) {
		case Action::kUp:
			selected = selected > 0 ? selected - 1 : 0;
			break;
		case Action::kDown:
			selected = items.empty() ? 0 : std::min(selected + 1, items.size() - 1);
			break;
		case Action::kTake:
			if (selected < items.size()) {
				Take(player, ref.get(), items[selected]);
			}
			break;
		case Action::kTakeAll:
			// Never for owned containers: one press should not commit a pile of thefts.
			if (!ref->IsCrimeToActivate()) {
				for (const auto& item : std::vector<Item>(items)) {
					Take(player, ref.get(), item);
				}
			}
			break;
		case Action::kSearch:
			claiming = false;
			ref->ActivateRef(player, 0, nullptr, 0, false);
			break;
		default:
			return;
		}
		stale = true;
	}

	// Which of our actions a button press stands for, by what the game has it mapped to.
	Action ActionFor(const RE::ButtonEvent* a_button)
	{
		const auto device = a_button->GetDevice();
		const auto code = a_button->GetIDCode();
		if (device == RE::INPUT_DEVICE::kMouse) {
			return code == 8 ? Action::kUp : code == 9 ? Action::kDown : Action::kNone;
		}
		if (device == RE::INPUT_DEVICE::kKeyboard) {
			if (code == 0xC8) return Action::kUp;  // arrow keys
			if (code == 0xD0) return Action::kDown;
		} else if (device == RE::INPUT_DEVICE::kGamepad) {
			if (code == 0x0001) return Action::kUp;  // d-pad
			if (code == 0x0002) return Action::kDown;
		} else {
			return Action::kNone;
		}
		const bool  pad = device == RE::INPUT_DEVICE::kGamepad;
		const auto& event = a_button->QUserEvent();
		if (event == "Activate") return Action::kTake;
		if (event == "Ready Weapon") return pad ? Action::kSearch : Action::kTakeAll;
		if (event == "Jump" && pad) return Action::kTakeAll;
		if (event == "Toggle POV" && !pad) return Action::kSearch;
		return Action::kNone;
	}

	// Whether the game should be kept from seeing this event. A button taken on the way down stays ours
	// until it is pressed again, so its release does not activate anything once the panel has gone.
	bool Blocked(RE::InputEvent* a_event)
	{
		static std::set<std::uint64_t> taken;
		const auto*                    button = a_event ? a_event->AsButtonEvent() : nullptr;
		if (!button) {
			return false;
		}
		const auto id = (static_cast<std::uint64_t>(button->GetDevice()) << 32) | button->GetIDCode();
		if (button->IsDown()) {
			if (claiming && ActionFor(button) != Action::kNone) {
				taken.insert(id);
				return true;
			}
			taken.erase(id);
			return false;
		}
		return taken.contains(id);
	}

	template <class Handler>
	struct Filter
	{
		static bool Thunk(Handler* a_this, RE::InputEvent* a_event)
		{
			return !Blocked(a_event) && original(a_this, a_event);
		}
		static inline REL::Relocation<decltype(Thunk)> original;

		static void Install(REL::VariantID a_table)
		{
			REL::Relocation<std::uintptr_t> table{ a_table };
			original = table.write_vfunc(0x1, Thunk);
		}
	};

	class Buttons : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static Buttons* Get()
		{
			static Buttons instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			for (auto* event = a_events ? *a_events : nullptr; event && claiming; event = event->next) {
				const auto* button = event->AsButtonEvent();
				if (button && button->IsDown()) {
					if (const auto action = ActionFor(button); action != Action::kNone) {
						// Acted on after the game has read this frame's input, so the block above still sees the panel open.
						SKSE::GetTaskInterface()->AddTask([action]() { Perform(action); });
					}
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};
}

namespace loot
{
	void Install()
	{
		Filter<RE::ActivateHandler>::Install(RE::VTABLE_ActivateHandler[0]);
		Filter<RE::ReadyWeaponHandler>::Install(RE::VTABLE_ReadyWeaponHandler[0]);
		Filter<RE::JumpHandler>::Install(RE::VTABLE_JumpHandler[0]);
		Filter<RE::TogglePOVHandler>::Install(RE::VTABLE_TogglePOVHandler[0]);
		// The mouse wheel zooms through the camera, and the d-pad opens favourites through the menus.
		Filter<RE::PlayerInputHandler>::Install(RE::VTABLE_FirstPersonState[1]);
		static REL::Relocation<bool(RE::PlayerInputHandler*, RE::InputEvent*)> thirdOriginal;
		REL::Relocation<std::uintptr_t> third{ RE::VTABLE_ThirdPersonState[1] };
		thirdOriginal = third.write_vfunc(0x1, +[](RE::PlayerInputHandler* a_this, RE::InputEvent* a_event) {
			return !Blocked(a_event) && thirdOriginal(a_this, a_event);
		});
		Filter<RE::FavoritesHandler>::Install(RE::VTABLE_FavoritesHandler[0]);
		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(Buttons::Get());
		}
	}

	void Close()
	{
		showing = false;
		claiming = false;
		stale = true;
	}

	void Reset()
	{
		Close();
		current = {};
		items.clear();
		selected = 0;
	}

	bool Showing()
	{
		return showing;
	}

	std::string Update(RE::PlayerCharacter* a_player)
	{
		auto* ref = Settings::Get().quickLoot ? Aimed(a_player) : nullptr;
		if (!ref) {
			Close();
			current = {};
			selected = 0;
			return R"("loot":null)";
		}

		// Read again five times a second, and at once after a button, a new target or a change of controller.
		static auto last = std::chrono::steady_clock::now();
		static bool pad = false;
		const auto  now = std::chrono::steady_clock::now();
		const bool  moved = current.get().get() != ref;
		if (moved) {
			current = ref->GetHandle();
			selected = 0;
		}
		if (moved || stale.exchange(false) || pad != Gamepad() || now - last >= 200ms) {
			last = now;
			pad = Gamepad();
			cached = Build(a_player, ref);
		}
		showing = true;
		claiming = !ref->IsLocked() && !items.empty();
		return cached;
	}
}
