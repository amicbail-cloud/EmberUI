#include "Favourites.h"

#include "Game.h"
#include "Json.h"
#include "Settings.h"

namespace
{
	constexpr std::size_t kPerPage = 12;

	struct Slot
	{
		RE::TESForm*        form{};
		RE::ExtraDataList*  extra{};  // the favourited copy, for items with their own history
		std::string         name;
		std::string         detail;
		std::string         stats;  // ["DAMAGE",14,45],..
		std::string         hand;   // "", "R", "L" or "LR": where it is equipped now
		const char*         icon = "bag";
		const char*         verb = "hand";  // "hand" for things a hand takes, otherwise what the button does
		int                 group = 4;
		int                 key = 0;  // the quick key, 1 to 8, or 0
		std::int32_t        count = 0;
		float               rating = 0.0f;  // damage or armour, for the bar
	};

	constexpr const char* kGroups[] = { "Weapons", "Magic", "Shouts", "Items", "Apparel" };

	bool (*viewReady)() = nullptr;
	void (*frame)() = nullptr;

	bool             ours = false;     // this opening of the menu is shown as the wheel
	bool             nextFull = false;  // open the next one as the game's own list
	bool             reopen = false;
	std::atomic_bool stale = true;
	std::size_t      selected = 0;
	RE::FormID       chosen = 0;
	std::vector<Slot> slots;
	std::string      cached = R"("favourites":null)";
	float            slowedTo = 0.0f;  // the game speed we set, or 0
	float            aimX = 0.0f, aimY = 0.0f;
	std::chrono::steady_clock::time_point opened;

	void Stat(Slot& a_slot, const std::string& a_label, const std::string& a_value, int a_percent = -1)
	{
		a_slot.stats += std::format(R"({}[{},{})", a_slot.stats.empty() ? "" : ",", json::Str(a_label), json::Str(a_value));
		a_slot.stats += a_percent >= 0 ? std::format(",{}]", a_percent) : "]";
	}

	std::string Number(float a_value)
	{
		const float rounded = std::round(a_value * 10.0f) / 10.0f;
		return rounded == std::floor(rounded) ? std::format("{}", static_cast<int>(rounded)) : std::format("{:.1f}", rounded);
	}

	// What a potion, food or ingredient does, from its strongest effect.
	std::string Effect(RE::MagicItem* a_item)
	{
		const auto* effect = a_item ? a_item->GetCostliestEffectItem() : nullptr;
		const auto* base = effect ? effect->baseEffect : nullptr;
		if (!base) {
			return {};
		}
		std::string text = game::Clean(base->GetName());
		if (effect->GetMagnitude() > 0.0f) {
			text += " " + Number(effect->GetMagnitude());
		}
		return text;
	}

	const char* SchoolName(RE::ActorValue a_school)
	{
		switch (a_school) {
		case RE::ActorValue::kDestruction:
			return "Destruction spell";
		case RE::ActorValue::kRestoration:
			return "Restoration spell";
		case RE::ActorValue::kAlteration:
			return "Alteration spell";
		case RE::ActorValue::kConjuration:
			return "Conjuration spell";
		case RE::ActorValue::kIllusion:
			return "Illusion spell";
		default:
			return "Spell";
		}
	}

	const char* WeaponName(RE::WEAPON_TYPE a_type)
	{
		switch (a_type) {
		case RE::WEAPON_TYPE::kOneHandSword:
			return "One-handed sword";
		case RE::WEAPON_TYPE::kOneHandDagger:
			return "Dagger";
		case RE::WEAPON_TYPE::kOneHandAxe:
			return "War axe";
		case RE::WEAPON_TYPE::kOneHandMace:
			return "Mace";
		case RE::WEAPON_TYPE::kTwoHandSword:
			return "Two-handed sword";
		case RE::WEAPON_TYPE::kTwoHandAxe:
			return "Two-handed weapon";
		case RE::WEAPON_TYPE::kBow:
			return "Bow";
		case RE::WEAPON_TYPE::kCrossbow:
			return "Crossbow";
		case RE::WEAPON_TYPE::kStaff:
			return "Staff";
		default:
			return "Weapon";
		}
	}

	bool TwoHanded(const RE::TESObjectWEAP* a_weapon)
	{
		return a_weapon->IsBow() || a_weapon->IsCrossbow() || a_weapon->IsTwoHandedSword() ||
		       a_weapon->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe;
	}

	std::string Hands(RE::PlayerCharacter* a_player, const RE::TESForm* a_form)
	{
		std::string hands;
		if (a_player->GetEquippedObject(true) == a_form) {
			hands += "L";
		}
		if (a_player->GetEquippedObject(false) == a_form) {
			hands += "R";
		}
		return hands;
	}

	void Items(RE::PlayerCharacter* a_player)
	{
		for (auto& [object, data] : a_player->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !entry->IsFavorited()) {
				continue;
			}
			Slot slot;
			slot.form = object;
			slot.count = count;
			const char* name = entry->GetDisplayName();
			slot.name = game::Clean(name && *name ? name : object->GetName());
			slot.icon = game::ItemIcon(object);
			if (entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (const auto* hot = list ? list->GetByType<RE::ExtraHotkey>() : nullptr) {
						const int key = static_cast<int>(hot->hotkey.underlying());
						slot.extra = list;
						slot.key = key >= 0 && key < 8 ? key + 1 : 0;
						break;
					}
				}
			}
			const bool worn = entry->IsWorn();
			if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
				slot.group = 0;
				slot.hand = Hands(a_player, object);
				slot.detail = WeaponName(weapon->GetWeaponType());
				slot.rating = a_player->GetDamage(entry.get());
				if (const auto* enchantment = entry->GetEnchantment()) {
					slot.detail += std::string(" · ") + game::Clean(enchantment->GetName());
				}
			} else if (auto* armor = object->As<RE::TESObjectARMO>()) {
				slot.group = armor->IsShield() ? 0 : 4;
				slot.verb = "Equip";
				slot.hand = worn ? (armor->IsShield() ? "L" : "ON") : "";
				slot.detail = armor->IsShield() ? "Shield" : "Armour";
				slot.rating = a_player->GetArmorValue(entry.get());
				if (const auto* enchantment = entry->GetEnchantment()) {
					slot.detail += std::string(" · ") + game::Clean(enchantment->GetName());
				}
			} else if (auto* ammo = object->As<RE::TESAmmo>()) {
				slot.group = 0;
				slot.verb = "Equip";
				slot.hand = worn ? "ON" : "";
				slot.detail = ammo->IsBolt() ? "Bolt" : "Arrow";
				slot.rating = ammo->GetRuntimeData().data.damage;
			} else if (auto* potion = object->As<RE::AlchemyItem>()) {
				slot.group = 3;
				slot.verb = potion->IsFood() ? "Eat" : "Use";
				slot.detail = Effect(potion);
			} else if (auto* ingredient = object->As<RE::IngredientItem>()) {
				slot.group = 3;
				slot.verb = "Eat";
				slot.detail = Effect(ingredient);
			} else if (auto* scroll = object->As<RE::ScrollItem>()) {
				slot.group = 1;
				slot.verb = "hand";
				slot.hand = Hands(a_player, object);
				slot.detail = Effect(scroll);
			} else if (object->Is(RE::FormType::Light)) {
				slot.group = 0;
				slot.verb = "Equip";
				slot.hand = a_player->GetEquippedObject(true) == object ? "L" : "";
				slot.detail = "Torch";
			} else {
				slot.group = 3;
				slot.verb = "Use";
			}

			if (object->Is(RE::FormType::Weapon) || object->Is(RE::FormType::Ammo)) {
				Stat(slot, "DAMAGE", Number(std::round(slot.rating)), -2);
			} else if (object->Is(RE::FormType::Armor)) {
				Stat(slot, "ARMOUR", Number(std::round(slot.rating)), -2);
			}
			Stat(slot, "WEIGHT", Number(object->GetWeight()));
			Stat(slot, "VALUE", std::to_string(entry->GetValue()));
			slots.push_back(std::move(slot));
		}
	}

	void Magic(RE::PlayerCharacter* a_player)
	{
		auto* magic = RE::MagicFavorites::GetSingleton();
		if (!magic) {
			return;
		}
		const auto keyOf = [&](const RE::TESForm* a_form) {
			for (std::uint32_t i = 0; i < magic->hotkeys.size() && i < 8; ++i) {
				if (magic->hotkeys[i] == a_form) {
					return static_cast<int>(i) + 1;
				}
			}
			return 0;
		};
		const auto* power = a_player->GetActorRuntimeData().selectedPower;
		for (auto* form : magic->spells) {
			if (!form) {
				continue;
			}
			Slot slot;
			slot.form = form;
			slot.name = game::Clean(form->GetName());
			slot.key = keyOf(form);
			if (auto* shout = form->As<RE::TESShout>()) {
				slot.group = 2;
				slot.icon = "shout";
				slot.verb = "Equip";
				slot.hand = power == form ? "ON" : "";
				std::string words, recovery;
				for (const auto& variation : shout->variations) {
					if (variation.word) {
						words += (words.empty() ? "" : " ") + game::Clean(variation.word->GetName());
						recovery += (recovery.empty() ? "" : " / ") + Number(variation.recoveryTime);
					}
				}
				slot.detail = words.empty() ? "Shout" : "Shout · " + words;
				if (!recovery.empty()) {
					Stat(slot, "RECOVERY", recovery + " s");
				}
			} else if (auto* spell = form->As<RE::SpellItem>()) {
				const auto type = spell->GetSpellType();
				if (type == RE::MagicSystem::SpellType::kPower || type == RE::MagicSystem::SpellType::kLesserPower) {
					slot.group = 2;
					slot.icon = "shout";
					slot.verb = "Equip";
					slot.hand = power == form ? "ON" : "";
					slot.detail = type == RE::MagicSystem::SpellType::kPower ? "Power" : "Lesser power";
				} else {
					slot.group = 1;
					slot.hand = Hands(a_player, form);
					const auto school = spell->GetAssociatedSkill();
					slot.icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
					slot.detail = SchoolName(school);
					Stat(slot, "MAGICKA", std::to_string(std::lround(spell->CalculateMagickaCost(a_player))));
				}
				if (const auto does = Effect(spell); !does.empty()) {
					Stat(slot, "EFFECT", does);
				}
			} else {
				continue;
			}
			slots.push_back(std::move(slot));
		}
	}

	void Gather(RE::PlayerCharacter* a_player)
	{
		slots.clear();
		Items(a_player);
		Magic(a_player);
		std::ranges::sort(slots, [](const Slot& a_left, const Slot& a_right) {
			if (a_left.group != a_right.group) return a_left.group < a_right.group;
			const int l = a_left.key ? a_left.key : 9, r = a_right.key ? a_right.key : 9;
			if (l != r) return l < r;
			if (a_left.name != a_right.name) return a_left.name < a_right.name;
			return a_left.form->GetFormID() < a_right.form->GetFormID();
		});
		// Keep the same thing highlighted while the list changes around it.
		for (std::size_t i = 0; i < slots.size(); ++i) {
			if (slots[i].form->GetFormID() == chosen) {
				selected = i;
				break;
			}
		}
		selected = slots.empty() ? 0 : std::min(selected, slots.size() - 1);
		chosen = slots.empty() ? 0 : slots[selected].form->GetFormID();
	}

	void Select(std::size_t a_index)
	{
		if (a_index < slots.size() && a_index != selected) {
			selected = a_index;
			chosen = slots[selected].form->GetFormID();
			stale = true;
			RE::PlaySound("UIMenuFocus");
		}
	}

	void Step(int a_by)
	{
		if (!slots.empty()) {
			const auto n = static_cast<int>(slots.size());
			Select(static_cast<std::size_t>(((static_cast<int>(selected) + a_by) % n + n) % n));
		}
	}

	// Point at a slot on the page showing. Zero is straight up, clockwise, as the view draws it.
	void Aim(float a_x, float a_up)
	{
		if (slots.empty()) {
			return;
		}
		const std::size_t first = selected / kPerPage * kPerPage;
		const std::size_t n = std::min(kPerPage, slots.size() - first);
		float             turn = std::atan2(a_x, a_up) / (2.0f * std::numbers::pi_v<float>);
		if (turn < 0.0f) {
			turn += 1.0f;
		}
		Select(first + static_cast<std::size_t>(std::lround(turn * static_cast<float>(n))) % n);
	}

	// Actor.UnequipSpell and UnequipShout have no native call in the headers, so ask the script engine.
	template <class Form, class... Args>
	void Script(RE::PlayerCharacter* a_player, const char* a_function, Form* a_form, Args... a_more)
	{
		auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
		if (!policy) {
			return;
		}
		const auto handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(RE::Actor::FORMTYPE), a_player);
		auto*      args = RE::MakeFunctionArguments(std::move(a_form), std::move(a_more)...);
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
		vm->DispatchMethodCall(handle, "Actor", a_function, args, callback);
	}

	void Use(bool a_left)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (!player || !equip) {
			return;
		}
		// Read afresh: the last press may have changed what is carried or worn.
		Gather(player);
		if (selected >= slots.size()) {
			return;
		}
		const auto& slot = slots[selected];
		const auto* hand = RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? 0x13F43 : 0x13F42);
		stale = true;

		if (auto* shout = slot.form->As<RE::TESShout>()) {
			if (slot.hand.empty()) {
				equip->EquipShout(player, shout);
			} else {
				Script(player, "UnequipShout", shout);
			}
			return;
		}
		// Scrolls are a kind of spell to the game, but are carried like any item.
		if (auto* spell = slot.form->Is(RE::FormType::Spell) ? slot.form->As<RE::SpellItem>() : nullptr) {
			const auto type = spell->GetSpellType();
			if (type == RE::MagicSystem::SpellType::kPower || type == RE::MagicSystem::SpellType::kLesserPower) {
				if (slot.hand.empty()) {
					equip->EquipSpell(player, spell, RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x25BEE));
				} else {
					Script(player, "UnequipSpell", spell, std::int32_t{ 2 });
				}
			} else if (player->GetEquippedObject(a_left) == spell) {
				Script(player, "UnequipSpell", spell, std::int32_t{ a_left ? 0 : 1 });
			} else {
				equip->EquipSpell(player, spell, hand);
			}
			return;
		}

		auto* object = slot.form->As<RE::TESBoundObject>();
		if (!object) {
			return;
		}
		if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
			const bool both = TwoHanded(weapon);
			if (both ? !slot.hand.empty() : player->GetEquippedObject(a_left) == object) {
				equip->UnequipObject(player, object, nullptr, 1, both ? nullptr : hand);
			} else {
				equip->EquipObject(player, object, slot.extra, 1, both ? nullptr : hand);
			}
		} else if (object->Is(RE::FormType::Scroll)) {
			equip->EquipObject(player, object, slot.extra, 1, hand);
		} else if (object->Is(RE::FormType::Armor) || object->Is(RE::FormType::Ammo) || object->Is(RE::FormType::Light)) {
			// A second press takes it off again, as in the game's own list.
			if (slot.hand.empty()) {
				equip->EquipObject(player, object, slot.extra);
			} else {
				equip->UnequipObject(player, object);
			}
		} else {
			equip->EquipObject(player, object, slot.extra);
		}
	}

	void Close(bool a_full)
	{
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			reopen = a_full;
			queue->AddMessage(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME), RE::UI_MESSAGE_TYPE::kHide, nullptr);
		}
	}

	bool Gamepad()
	{
		auto* input = RE::BSInputDeviceManager::GetSingleton();
		return input && input->IsGamepadEnabled();
	}

	// The key or button the player's own control map has on an action, or `a_else` if there is none.
	std::uint32_t Mapped(const char* a_event, RE::INPUT_DEVICE a_device, RE::ControlMap::InputContextID a_context, std::uint32_t a_else)
	{
		const auto* controls = RE::ControlMap::GetSingleton();
		const auto  code = controls ? controls->GetMappedKey(a_event, a_device, a_context) : 0xFFu;
		return code == 0xFF || code == 0xFFFFFFFF ? a_else : code;
	}

	// The buttons the game equips each hand with in its item menus: the attack buttons, unless remapped.
	std::uint32_t HandButton(bool a_left, RE::INPUT_DEVICE a_device)
	{
		const std::uint32_t usual = a_device == RE::INPUT_DEVICE::kGamepad ? (a_left ? 0x0009u : 0x000Au) :
		                            a_device == RE::INPUT_DEVICE::kMouse   ? (a_left ? 1u : 0u) :
		                                                                     0xFFFFu;  // no key equips a hand
		return Mapped(a_left ? "LeftEquip" : "RightEquip", a_device, RE::ControlMap::InputContextID::kItemMenu, usual);
	}

	std::string Build(RE::PlayerCharacter* a_player)
	{
		Gather(a_player);
		const bool pad = Gamepad();

		std::string keys;
		const auto  key = [&](const std::string& a_key, const std::string& a_text) {
			keys += std::format(R"({}[{},{}])", keys.empty() ? "" : ",", json::Str(a_key), json::Str(a_text));
		};
		using Context = RE::ControlMap::InputContextID;
		const auto device = pad ? RE::INPUT_DEVICE::kGamepad : RE::INPUT_DEVICE::kKeyboard;
		if (!slots.empty()) {
			const std::string verb = slots[selected].verb;
			if (verb == "hand") {
				const auto hands = pad ? device : RE::INPUT_DEVICE::kMouse;
				key(game::ButtonName(hands, HandButton(true, hands)), "Left hand");
				key(game::ButtonName(hands, HandButton(false, hands)), "Right hand");
			} else {
				// A second press takes off what is already on, as in the game.
				key(game::ButtonName(device, Mapped("Accept", device, Context::kFavorites, pad ? 0x1000 : 0x12)),
					slots[selected].hand.empty() || slots[selected].group == 3 ? verb : "Unequip");
			}
		}
		key(pad ? "Y" : "F", "Game's list");
		key(game::ButtonName(device, Mapped("Cancel", device, Context::kFavorites, pad ? 0x2000 : 0x0F)), "Close");

		const std::size_t first = selected / kPerPage * kPerPage;
		const std::size_t last = std::min(first + kPerPage, slots.size());
		float             top[5]{};
		for (const auto& slot : slots) {
			top[slot.group] = std::max(top[slot.group], slot.rating);
		}

		std::string list;
		for (std::size_t i = first; i < last; ++i) {
			auto& slot = slots[i];
			// Damage and armour get a bar against the best of their group.
			if (const auto mark = slot.stats.find(",-2]"); mark != std::string::npos) {
				const int share = top[slot.group] > 0.0f ? static_cast<int>(std::lround(slot.rating / top[slot.group] * 100.0f)) : 0;
				slot.stats.replace(mark, 4, std::format(",{}]", share));
			}
			list += std::format(R"({}{{"n":{},"i":"{}","g":"{}","hand":"{}","k":{},"a":{},"d":{},"s":[{}])", list.empty() ? "" : ",",
				json::Str(slot.name), slot.icon, kGroups[slot.group], slot.hand, slot.key, json::Str(slot.verb), json::Str(slot.detail), slot.stats);
			if (slot.count > 1) {
				list += std::format(R"(,"c":"x{}")", slot.count);
			}
			list += "}";
		}

		// The middle shows what the right hand holds now.
		std::string equipped = R"({"i":"paw","n":"Fists","c":"","cl":""})";
		if (auto* form = a_player->GetEquippedObject(false)) {
			std::string name = game::Clean(form->GetName()), value, label;
			const char* icon = "gem";
			if (auto* weapon = form->As<RE::TESObjectWEAP>()) {
				icon = game::ItemIcon(weapon);
				if (auto* entry = a_player->GetEquippedEntryData(false)) {
					name = game::Clean(entry->GetDisplayName());
					value = Number(std::round(a_player->GetDamage(entry)));
					label = "DAMAGE";
				}
			} else if (auto* spell = form->As<RE::SpellItem>()) {
				const auto school = spell->GetAssociatedSkill();
				icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
				value = std::to_string(std::lround(spell->CalculateMagickaCost(a_player)));
				label = "MAGICKA";
			}
			equipped = std::format(R"({{"i":"{}","n":{},"c":{},"cl":"{}"}})", icon, json::Str(name), json::Str(value), label);
		}

		return std::format(R"("favourites":{{"slots":[{}],"selected":{},"page":{},"pages":{},"pad":{},"keys":[{}],"equipped":{}}})",
			list, slots.empty() ? 0 : selected - first, selected / kPerPage + 1, (slots.size() + kPerPage - 1) / kPerPage,
			json::Bool(pad), keys, equipped);
	}

	// Game speed while the wheel is up, as in the Fallout 4 version: only from normal speed, and only ever
	// put back if it is still what we set, so a slow time effect is left alone.
	void Slow(bool a_on)
	{
		auto*       timer = RE::BSTimer::GetSingleton();
		const float now = RE::BSTimer::QGlobalTimeMultiplier();
		if (!timer) {
			return;
		}
		const int speed = Settings::Get().favSpeed;
		if (a_on) {
			if (slowedTo == 0.0f && speed > 0 && speed < 100 && std::abs(now - 1.0f) < 0.001f) {
				slowedTo = static_cast<float>(speed) / 100.0f;
				timer->SetGlobalTimeMultiplier(slowedTo, true);
			}
		} else if (slowedTo > 0.0f) {
			if (std::abs(now - slowedTo) < 0.001f) {
				timer->SetGlobalTimeMultiplier(1.0f, true);
			}
			slowedTo = 0.0f;
		}
	}

	void UseSoon(bool a_left)
	{
		SKSE::GetTaskInterface()->AddTask([a_left]() { Use(a_left); });
	}

	// The same controls as the game's favourites list, read from its control map so remapping carries over.
	void Pressed(const RE::ButtonEvent* a_button)
	{
		const auto  device = a_button->GetDevice();
		const auto  code = a_button->GetIDCode();
		const auto& event = a_button->QUserEvent();
		const bool  pad = device == RE::INPUT_DEVICE::kGamepad;
		const bool  keyboard = device == RE::INPUT_DEVICE::kKeyboard;
		if (!pad && !keyboard && device != RE::INPUT_DEVICE::kMouse) {
			return;
		}

		if (keyboard && code >= 0x02 && code <= 0x09) {  // 1 to 8: the quick key itself
			const int key = static_cast<int>(code) - 1;
			for (std::size_t i = 0; i < slots.size(); ++i) {
				if (slots[i].key == key) {
					Select(i);
					UseSoon(false);
					break;
				}
			}
			return;
		}
		if ((keyboard && code == 0x21) || (pad && code == 0x8000)) {  // F or Y: the game's own list
			Close(true);
		} else if (code == HandButton(true, device)) {
			UseSoon(true);
		} else if (code == HandButton(false, device)) {
			UseSoon(false);
		} else if (event == "Accept" || (pad && code == 0x1000) || (keyboard && code == 0x1C)) {
			UseSoon(false);
		} else if (event == "Up" || event == "Left" || (pad && (code == 0x0001 || code == 0x0004)) ||
				   (keyboard && (code == 0xC8 || code == 0xCB)) || (device == RE::INPUT_DEVICE::kMouse && code == 8)) {
			Step(-1);
		} else if (event == "Down" || event == "Right" || (pad && (code == 0x0002 || code == 0x0008)) ||
				   (keyboard && (code == 0xD0 || code == 0xCD)) || (device == RE::INPUT_DEVICE::kMouse && code == 9)) {
			Step(1);
		} else if (event == "Cancel" || (pad && code == 0x2000) || (keyboard && (code == 0x01 || code == 0x0F))) {
			Close(false);
		}
	}

	class Events :
		public RE::BSTEventSink<RE::InputEvent*>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			auto* ui = RE::UI::GetSingleton();
			// The press that opened the menu is not a press inside it, and the console has the keyboard when up.
			if (!ours || !ui || ui->IsMenuOpen(RE::Console::MENU_NAME) || std::chrono::steady_clock::now() - opened < 150ms) {
				return RE::BSEventNotifyControl::kContinue;
			}
			for (auto* event = a_events ? *a_events : nullptr; event && ours; event = event->next) {
				if (const auto* button = event->AsButtonEvent()) {
					if (button->IsDown()) {
						Pressed(button);
					}
				} else if (auto* stick = event->AsThumbstickEvent()) {
					if (std::hypot(stick->xValue, stick->yValue) > 0.6f) {
						Aim(stick->xValue, stick->yValue);
					}
				} else if (auto* mouse = event->AsMouseMoveEvent()) {
					aimX += static_cast<float>(mouse->mouseInputX);
					aimY += static_cast<float>(mouse->mouseInputY);
					if (const float length = std::hypot(aimX, aimY); length > 60.0f) {
						aimX *= 60.0f / length;
						aimY *= 60.0f / length;
						Aim(aimX, -aimY);
					}
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && !a_event->opening && a_event->menuName == RE::FavoritesMenu::MENU_NAME) {
				Slow(false);
				ours = false;
				stale = true;
				if (reopen) {
					reopen = false;
					nextFull = true;
					SKSE::GetTaskInterface()->AddTask([]() {
						if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
							queue->AddMessage(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME), RE::UI_MESSAGE_TYPE::kShow, nullptr);
						}
					});
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// Chooses, as the game makes the menu, whether this time it is the wheel.
	RE::IMenu* (*makeMenu)() = nullptr;

	RE::IMenu* MakeMenu()
	{
		auto* menu = makeMenu();
		const auto* ui = RE::UI::GetSingleton();
		const bool  full = std::exchange(nextFull, false);
		ours = menu && !full && Settings::Get().favWheel && viewReady && viewReady() && ui && ui->IsShowingMenus();
		if (ours) {
			// Left unpaused so the world can carry on slowly. At 0% the game stays paused, as normal.
			if (Settings::Get().favSpeed > 0) {
				menu->menuFlags.reset(RE::UI_MENU_FLAGS::kPausesGame);
			}
			opened = std::chrono::steady_clock::now();
			aimX = aimY = 0.0f;
			stale = true;
		}
		return menu;
	}

	struct ProcessMessage
	{
		static RE::UI_MESSAGE_RESULTS Thunk(RE::FavoritesMenu* a_menu, RE::UIMessage& a_message)
		{
			const auto type = a_message.type.get();
			if (ours && (type == RE::UI_MESSAGE_TYPE::kScaleformEvent || type == RE::UI_MESSAGE_TYPE::kUserEvent)) {
				return RE::UI_MESSAGE_RESULTS::kHandled;
			}
			return original(a_menu, a_message);
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	struct AdvanceMovie
	{
		static void Thunk(RE::FavoritesMenu* a_menu, float a_interval, std::uint32_t a_time)
		{
			original(a_menu, a_interval, a_time);
			if (ours) {
				Slow(true);
				// The player stops updating if the game is paused, so the wheel is driven from here too.
				if (frame) {
					frame();
				}
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	struct PostDisplay
	{
		static void Thunk(RE::FavoritesMenu* a_menu)
		{
			if (!ours) {
				original(a_menu);
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	struct CanProcess
	{
		static bool Thunk(RE::MenuEventHandler* a_handler, RE::InputEvent* a_event)
		{
			return !ours && original(a_handler, a_event);
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};
}

namespace favourites
{
	void Install(bool (*a_viewReady)(), void (*a_frame)())
	{
		viewReady = a_viewReady;
		frame = a_frame;
		auto* ui = RE::UI::GetSingleton();
		if (!ui) {
			return;
		}
		const auto found = ui->menuMap.find(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME));
		if (found == ui->menuMap.end() || !found->second.create) {
			logger::warn("The favourites menu was not found. The game's own list is used.");
			return;
		}
		makeMenu = found->second.create;
		found->second.create = MakeMenu;

		REL::Relocation<std::uintptr_t> menu{ RE::VTABLE_FavoritesMenu[0] };
		ProcessMessage::original = menu.write_vfunc(0x4, ProcessMessage::Thunk);
		AdvanceMovie::original = menu.write_vfunc(0x5, AdvanceMovie::Thunk);
		PostDisplay::original = menu.write_vfunc(0x6, PostDisplay::Thunk);
		REL::Relocation<std::uintptr_t> handler{ RE::VTABLE_FavoritesMenu[1] };
		CanProcess::original = handler.write_vfunc(0x1, CanProcess::Thunk);

		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(Events::Get());
		}
		ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
	}

	void Reset()
	{
		Slow(false);
		ours = false;
		reopen = false;
		nextFull = false;
		stale = true;
		chosen = 0;
		selected = 0;
		slots.clear();
	}

	bool Open()
	{
		auto* ui = RE::UI::GetSingleton();
		return ours && ui && ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME);
	}

	std::string Update(RE::PlayerCharacter* a_player)
	{
		if (!Open()) {
			return R"("favourites":null)";
		}
		static std::chrono::steady_clock::time_point last;
		const auto                                   now = std::chrono::steady_clock::now();
		if (stale.exchange(false) || now - last >= 150ms) {
			last = now;
			cached = Build(a_player);
		}
		return cached;
	}
}
