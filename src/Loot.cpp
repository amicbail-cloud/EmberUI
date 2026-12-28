#include "Loot.h"

#include "Carry.h"
#include "Game.h"
#include "Icons.h"
#include "Json.h"
#include "Rules.h"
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
	// Hardcore's question: where should this go? Asked of a thing lying about, or of one in the container looked into.
	std::atomic_bool           asking = false;
	bool                       lying = false;  // of a thing lying about
	RE::FormID                 asked = 0;      // of this thing in the container
	std::vector<carry::Plan>   choices;
	std::size_t                chosen = 0;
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

	// A single thing under the crosshair that Hardcore has to ask about. Quest things are left to the game.
	RE::TESObjectREFR* Loose(RE::PlayerCharacter* a_player)
	{
		if (!Settings::Get().hardcore) return nullptr;
		const auto* pick = RE::CrosshairPickData::GetSingleton();
		const auto  ref = pick ? pick->GetActiveTarget().get() : RE::NiPointer<RE::TESObjectREFR>{};
		const auto* controls = RE::ControlMap::GetSingleton();
		auto*       base = ref ? ref->GetBaseObject() : nullptr;
		if (!base || a_player->IsInCombat() || !controls || !controls->IsActivateControlsEnabled() || ref->IsDisabled() || ref->IsActivationBlocked() ||
			ref->extraList.HasType(RE::ExtraDataType::kAliasInstanceArray)) {
			return nullptr;
		}
		switch (base->GetFormType()) {
		case RE::FormType::Weapon:
		case RE::FormType::Armor:
		case RE::FormType::Ammo:
		case RE::FormType::Misc:
		case RE::FormType::SoulGem:
		case RE::FormType::AlchemyItem:
		case RE::FormType::Ingredient:
		case RE::FormType::Scroll:
			return ref.get();
		case RE::FormType::Light:
			return base->As<RE::TESObjectLIGH>()->CanBeCarried() ? ref.get() : nullptr;
		default:
			return nullptr;
		}
	}

	// How many of a thing in a container are taken at once when it has to be asked about.
	std::int32_t AtOnce(const Item& a_item) { return a_item.object->Is(RE::FormType::Ammo) ? std::min<std::int32_t>(a_item.count, Settings::Get().hardcore ? rules::kArrows : a_item.count) : 1; }

	std::int32_t Amount(RE::TESObjectREFR* a_ref) { return std::max<std::int32_t>(a_ref->extraList.GetCount(), 1); }

	void StopAsking()
	{
		asking = false;
		asked = 0;
		lying = false;
		chosen = 0;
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
			Item item{ object, count, entry->GetValue(), object->GetWeight(), game::Clean(name), game::ItemIcon(object), "null", false };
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
		auto* input = RE::BSInputDeviceManager::GetSingleton();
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
			list += std::format(R"({}{{"n":{},"i":"{}","m":"{}","v":{},"w":{},"q":{},"stat":{},"better":{}}})", list.empty() ? "" : ",",
				json::Str(item.name), item.icon, icons::Id(item.object, icons::kHud), item.value, std::round(item.weight * 10.0f) / 10.0f, item.count, item.stat, json::Bool(item.better));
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

	// The first that drops nothing.
	void Start()
	{
		const auto first = std::ranges::find_if(choices, [](const carry::Plan& a_plan) { return a_plan.drops.empty(); });
		chosen = first == choices.end() ? 0 : static_cast<std::size_t>(first - choices.begin());
	}

	std::string Question(RE::TESObjectREFR* a_ref, RE::TESBoundObject* a_object, const std::string& a_name, std::int32_t a_count, bool a_owned)
	{
		chosen = choices.empty() ? 0 : std::min(chosen, choices.size() - 1);
		const auto named = [](RE::FormID a_id) {
			const auto* form = RE::TESForm::LookupByID(a_id);
			return form ? game::Clean(form->GetName()) : std::string{};
		};
		auto*       player = RE::PlayerCharacter::GetSingleton();
		const int   slow = carry::Slowed(player);
		std::string list;
		for (const auto& choice : choices) {
			std::string drops, notes;
			const bool swap = !choice.note.empty();
			if (!swap) for (const auto& drop : choice.drops) drops += (drops.empty() ? "" : ", ") + named(drop.id);
			const auto note = [&](const std::string& a_text) { notes += (notes.empty() ? "" : ",") + json::Str(a_text); };
			for (const auto& [id, to] : choice.stows) note("Stows " + named(id) + ": " + to);
			for (const auto& [id, to] : choice.moves) note("Moves " + named(id) + ": " + to);
			for (const auto id : choice.off) note("Unequips " + named(id));
			if (swap) note(choice.note);
			const auto  text = swap || choice.to == "wear" ? choice.text : choice.hand == 3 ? "Equip in both hands" : choice.hand == 2 ? "Equip in left hand" : choice.hand ? "Equip in right hand" : "Stow: " + choice.text;
			const auto  picture = choice.drops.empty() ? static_cast<RE::TESForm*>(a_object) : RE::TESForm::LookupByID(choice.drops.front().id);
			auto*       shown = picture ? picture->As<RE::TESBoundObject>() : nullptr;
			list += std::format(R"({}{{"t":{},"drops":{},"notes":[{}],"slow":{},"i":"{}","m":"{}"}})", list.empty() ? "" : ",", json::Str(text), json::Str(drops), notes, carry::SlowedAfter(player, a_object, choice),
				shown ? game::ItemIcon(shown) : "bag", icons::Id(picture, icons::kHud));
		}
		std::string keys;
		if (!choices.empty()) keys = std::format(R"([{},"{}"])", json::Str(game::KeyName("Activate")), a_owned ? "Steal" : !choices.front().note.empty() ? "Swap" : "Choose");
		if (!lying) keys += std::format(R"({}[{},"Back"])", keys.empty() ? "" : ",", json::Str(game::KeyName(Gamepad() ? "Ready Weapon" : "Toggle POV")));
		return std::format(R"("loot":{{"name":{},"full":{},"slow":{},"ask":[{}],"why":{},"items":[],"i":"{}","m":"{}","w":{},"sel":{},"owned":{},"locked":null,"picks":0,"pad":{},"keys":[{}]}})",
			json::Str(a_count > 1 ? std::format("{} ({})", a_name, a_count) : a_name), json::Str(carry::RowFull(player, a_object)), slow, list, json::Str(choices.empty() ? carry::WhyNot(a_object) : std::string{}), game::ItemIcon(a_object), icons::Id(a_object, icons::kHud),
			std::round(a_object->GetWeight() * static_cast<float>(a_count) * 10.0f) / 10.0f, chosen, json::Bool(a_owned), json::Bool(Gamepad()), keys);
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

	// How many of these can be taken without asking.
	std::int32_t Fit(RE::PlayerCharacter* a_player, const Item& a_item)
	{
		return Settings::Get().hardcore ? carry::Room(a_player, a_item.object, a_item.count) : a_item.count;
	}

	std::int32_t Carried(RE::PlayerCharacter* a_player, RE::FormID a_id)
	{
		const auto inventory = a_player->GetInventory([&](RE::TESBoundObject& a_object) { return a_object.GetFormID() == a_id; });
		return inventory.empty() ? 0 : inventory.begin()->second.first;
	}

	// Something being picked up. If it leaves the world and never comes, it is given instead, so that nothing is lost.
	struct
	{
		RE::ObjectRefHandle                   ref{};
		RE::FormID                            id{};
		std::int32_t                          count{};
		std::int32_t                          total{};  // carried once it has come
		std::chrono::steady_clock::time_point since{};
	} due;

	void Received(RE::PlayerCharacter* a_player)
	{
		if (!due.id || std::chrono::steady_clock::now() - due.since < 700ms) return;
		const auto now = due;
		due = {};
		const auto have = Carried(a_player, now.id);
		const auto ref = now.ref.get();
		const bool gone = !ref || ref->IsDeleted() || ref->IsDisabled();
		logger::info("Hardcore: picked up {:08X}, carrying {} of {}, {}", now.id, have, now.total, gone ? "gone from the ground" : "still on the ground");
		if (have >= now.total || !gone) return;
		if (auto* object = RE::TESForm::LookupByID<RE::TESBoundObject>(now.id)) {
			logger::warn("Hardcore: it never came, so {} are given", std::min(now.count, now.total - have));
			a_player->AddObjectToContainer(object, nullptr, std::min(now.count, now.total - have), nullptr);
		}
	}

	void Answer(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_ref, Action a_action)
	{
		if (a_action == Action::kUp) {
			chosen = chosen > 0 ? chosen - 1 : 0;
		} else if (a_action == Action::kDown) {
			chosen = choices.empty() ? 0 : std::min(chosen + 1, choices.size() - 1);
		} else if (a_action == Action::kSearch && !lying) {
			StopAsking();
		} else if (a_action == Action::kTake) {
			auto*      object = lying ? a_ref->GetBaseObject() : nullptr;
			const Item* item = nullptr;
			if (!lying) {
				Gather(a_player, a_ref);
				for (const auto& each : items) {
					if (each.object->GetFormID() == asked) item = &each;
				}
				object = item ? item->object : nullptr;
			}
			// Worked out again, as what is carried may have changed. Only what was on the screen is done.
			const auto before = chosen < choices.size() ? choices[chosen].text : std::string{};
			const auto count = lying ? Amount(a_ref) : item ? AtOnce(*item) : 0;
			if (!object || !carry::Ask(a_player, object, count, choices) || chosen >= choices.size() || choices[chosen].text != before) {
				if (!lying && !object) StopAsking();
				else if (choices.empty() && object) RE::SendHUDMessage::ShowHUDMessage(carry::WhyNot(object).c_str());
				return;
			}
			const auto choice = choices[chosen];
			carry::Reserve(object, choice);
			if (lying) {
				claiming = false;
				// Only then is anything dropped, so that nothing is lost if it could not be picked up.
				due = { a_ref->GetHandle(), object->GetFormID(), count, Carried(a_player, object->GetFormID()) + count, std::chrono::steady_clock::now() };
				for (const auto& drop : choice.drops) {
					if (drop.id == object->GetFormID()) due.total -= drop.count;
				}
				// How many has to be said: with none, the thing goes from the world and nothing is got for it.
				if (!a_ref->ActivateRef(a_player, 0, nullptr, count, false)) {
					due = {};
					logger::warn("Hardcore: {:08X} could not be picked up, so nothing was dropped", object->GetFormID());
					StopAsking();
					return;
				}
			} else {
				auto one = *item;
				one.count = AtOnce(one);
				Take(a_player, a_ref, one);
			}
			carry::Shed(a_player, choice);
			StopAsking();
		}
	}

	void Perform(Action a_action)
	{
		auto*      player = RE::PlayerCharacter::GetSingleton();
		const auto ref = current.get();
		if (!player || !ref || !claiming || (lying ? Loose(player) : Aimed(player)) != ref.get()) {
			return;
		}
		if (asking) {
			Answer(player, ref.get(), a_action);
			stale = true;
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
				auto item = items[selected];
				// In Hardcore a weapon or armour is always asked about.
				if (const auto fit = Fit(player, item); fit > 0 && !carry::Big(item.object)) {
					item.count = fit;
					Take(player, ref.get(), item);
				} else {
					StopAsking();
					asked = item.object->GetFormID();
					asking = carry::Ask(player, item.object, AtOnce(item), choices);
					Start();
				}
			}
			break;
		case Action::kTakeAll:
			// Never for owned containers: one press should not commit a pile of thefts.
			if (!ref->IsCrimeToActivate()) {
				bool all = true;
				for (auto item : std::vector<Item>(items)) {
					const auto fit = carry::Big(item.object) ? 0 : Fit(player, item);
					all = all && fit == item.count;
					item.count = fit;
					if (fit > 0) Take(player, ref.get(), item);
				}
				if (!all) RE::SendHUDMessage::ShowHUDMessage("Weapons, armour and what there was no room for are left for you to choose.");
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

	// With only a choice of places on show, the other buttons stay the game's.
	Action Meant(const RE::ButtonEvent* a_button)
	{
		const auto action = ActionFor(a_button);
		return asking && (action == Action::kTakeAll || (action == Action::kSearch && lying)) ? Action::kNone : action;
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
			if (claiming && Meant(button) != Action::kNone) {
				taken.insert(id);
				return true;
			}
			taken.erase(id);
			return false;
		}
		return taken.contains(id);
	}

	// Hardcore: a weapon with no slot to go in can't be put away.
	bool KeptOut(RE::InputEvent* a_event)
	{
		static bool held = false;
		const auto* button = a_event ? a_event->AsButtonEvent() : nullptr;
		if (!button || button->QUserEvent() != "Ready Weapon") return false;
		if (button->IsDown()) {
			auto*       player = RE::PlayerCharacter::GetSingleton();
			const auto* state = player ? player->AsActorState() : nullptr;
			held = state && state->IsWeaponDrawn() && !claiming && carry::MustHold(player);
			if (held) RE::SendHUDMessage::ShowHUDMessage("You have no free slot to stow that.");
		}
		return held;
	}

	template <class Handler>
	struct Filter
	{
		static bool Thunk(Handler* a_this, RE::InputEvent* a_event)
		{
			if constexpr (std::is_same_v<Handler, RE::ReadyWeaponHandler>) {
				if (KeptOut(a_event)) return false;
			}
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
					if (const auto action = Meant(button); action != Action::kNone) {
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
		StopAsking();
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
		Received(a_player);
		auto*      ref = Settings::Get().quickLoot ? Aimed(a_player) : nullptr;
		const auto now = std::chrono::steady_clock::now();
		if (auto* thing = ref ? nullptr : Loose(a_player)) {
			// Whether it has to be asked about is worked out as often as a container is read.
			static auto        looked = now;
			static std::string question;
			const bool         fresh = current.get().get() != thing;
			if (fresh) {
				current = thing->GetHandle();
				chosen = 0;
			}
			if (fresh || stale.exchange(false) || now - looked >= 200ms) {
				looked = now;
				auto*      object = thing->GetBaseObject();
				const auto count = Amount(thing);
				lying = asking = carry::Ask(a_player, object, count, choices);
				if (fresh) Start();
				question = asking ? Question(thing, object, game::Clean(thing->GetDisplayFullName()), count, thing->IsCrimeToActivate()) : std::string{};
			}
			if (asking) {
				showing = claiming = true;
				return question;
			}
			showing = claiming = false;
			return R"("loot":null)";
		}
		if (!ref) {
			Close();
			current = {};
			selected = 0;
			return R"("loot":null)";
		}

		// Read again five times a second, and at once after a button, a new target or a change of controller.
		static auto last = std::chrono::steady_clock::now();
		static bool pad = false;
		const bool  moved = current.get().get() != ref;
		if (moved) {
			current = ref->GetHandle();
			selected = 0;
			StopAsking();
		}
		if (moved || stale.exchange(false) || pad != Gamepad() || now - last >= 200ms) {
			last = now;
			pad = Gamepad();
			cached = Build(a_player, ref);
			if (asking) {
				const auto found = std::ranges::find_if(items, [](const Item& a_item) { return a_item.object->GetFormID() == asked; });
				if (found != items.end() && carry::Ask(a_player, found->object, AtOnce(*found), choices)) {
					cached = Question(ref, found->object, found->name, AtOnce(*found), ref->IsCrimeToActivate());
				} else {
					StopAsking();
				}
			}
		}
		showing = true;
		claiming = !ref->IsLocked() && !items.empty();
		return cached;
	}
}
