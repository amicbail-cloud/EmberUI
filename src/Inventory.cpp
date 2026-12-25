#include "Inventory.h"

#include "Game.h"
#include "Json.h"
#include "Settings.h"

#include <REX/W32/KERNEL32.h>

namespace
{
	constexpr std::uint32_t kOpenKey = 0x3E;  // F4

	struct Row
	{
		RE::TESBoundObject* object{};
		RE::ExtraDataList*  extra{};  // set for a copy with its own history: tempered, enchanted, worn, favourited
		std::int32_t        count{};
		std::string         json;
	};

	PRISMA_UI_API::IVPrismaUI1* prisma = nullptr;
	PrismaView                  view{};
	std::atomic_bool            ready = false;
	std::atomic_bool            open = false;
	std::vector<Row>            rows;
	bool                        takeOver = false;   // the game's Items menu is being closed so that ours can open
	bool                        skipNext = false;   // the player asked for the game's own screen
	int                         sheet = -1;         // layout chosen on the screen, until the setting is changed
	int                         sheetSetting = -1;
	std::chrono::steady_clock::time_point opened{};

	// Immersive Equipment Displays, by its file name.
	bool HasIED()
	{
		return REX::W32::GetModuleHandleW(L"ImmersiveEquipmentDisplays.dll") != nullptr;
	}

	// Which stow slot a thing would hang in.
	const char* Carry(RE::TESBoundObject* a_object)
	{
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			if (weapon->IsBow()) return "bow";
			if (weapon->IsCrossbow()) return "xbow";
			if (weapon->IsStaff()) return "staff";
			if (weapon->IsOneHandedDagger()) return "dagger";
			if (weapon->IsTwoHandedSword()) return "gsword";
			if (weapon->IsTwoHandedAxe()) return "gaxe";
			if (weapon->IsOneHandedSword()) return "sword";
			if (weapon->IsOneHandedAxe()) return "axe";
			if (weapon->IsOneHandedMace()) return "mace";
			return "";
		}
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) return armor->IsShield() ? "shield" : "";
		if (a_object->Is(RE::FormType::Light)) return "torch";
		if (const auto* potion = a_object->As<RE::AlchemyItem>()) return potion->IsFood() || potion->IsPoison() ? "" : "potion";
		return "";
	}

	// The body places a piece of armour covers, as the panel names them.
	std::string Covers(RE::TESBoundObject* a_object)
	{
		const auto* armor = a_object->As<RE::TESObjectARMO>();
		if (!armor || armor->IsShield()) return {};
		using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
		const std::pair<Slot, const char*> places[]{ { Slot::kHead, "head" }, { Slot::kHair, "head" }, { Slot::kCirclet, "head" },
			{ Slot::kAmulet, "amulet" }, { Slot::kBody, "body" }, { Slot::kHands, "hands" }, { Slot::kRing, "ring" }, { Slot::kFeet, "feet" } };
		std::string out;
		for (const auto& [slot, name] : places) {
			if (armor->HasPartOf(slot) && out.find(name) == std::string::npos) {
				out += out.empty() ? name : std::string(" ") + name;
			}
		}
		return out;
	}

	const char* Category(RE::TESBoundObject* a_object)
	{
		if (a_object->Is(RE::FormType::Weapon) || a_object->Is(RE::FormType::Ammo)) return "weapons";
		if (a_object->Is(RE::FormType::Armor)) return "apparel";
		if (const auto* potion = a_object->As<RE::AlchemyItem>()) return potion->IsFood() ? "food" : "potions";
		if (a_object->Is(RE::FormType::Ingredient)) return "ingredients";
		if (a_object->Is(RE::FormType::Book) || a_object->Is(RE::FormType::Scroll)) return "books";
		return "misc";
	}

	const char* TypeName(RE::TESBoundObject* a_object)
	{
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			if (weapon->IsBow()) return "Bow";
			if (weapon->IsCrossbow()) return "Crossbow";
			if (weapon->IsStaff()) return "Staff";
			if (weapon->IsOneHandedDagger()) return "Dagger";
			if (weapon->IsTwoHandedSword() || weapon->IsTwoHandedAxe()) return "Two-handed";
			return "One-handed";
		}
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) return armor->IsShield() ? "Shield" : "Apparel";
		if (a_object->Is(RE::FormType::Ammo)) return "Ammunition";
		if (const auto* potion = a_object->As<RE::AlchemyItem>()) return potion->IsFood() ? "Food" : potion->IsPoison() ? "Poison" : "Potion";
		if (a_object->Is(RE::FormType::Ingredient)) return "Ingredient";
		if (a_object->Is(RE::FormType::Book)) return "Book";
		if (a_object->Is(RE::FormType::Scroll)) return "Scroll";
		if (a_object->Is(RE::FormType::Light)) return "Torch";
		return "Misc";
	}

	// Whether a hand takes it, so the screen offers a choice of hands.
	bool OneHanded(RE::TESBoundObject* a_object)
	{
		if (a_object->Is(RE::FormType::Scroll)) return true;
		const auto* weapon = a_object->As<RE::TESObjectWEAP>();
		return weapon && !weapon->IsBow() && !weapon->IsCrossbow() && !weapon->IsTwoHandedSword() && !weapon->IsTwoHandedAxe();
	}

	bool Equippable(RE::TESBoundObject* a_object)
	{
		switch (a_object->GetFormType()) {
		case RE::FormType::Weapon:
		case RE::FormType::Armor:
		case RE::FormType::Ammo:
		case RE::FormType::Light:
		case RE::FormType::Scroll:
			return true;
		default:
			return false;
		}
	}

	bool Consumable(RE::TESBoundObject* a_object)
	{
		return a_object->Is(RE::FormType::AlchemyItem) || a_object->Is(RE::FormType::Ingredient);
	}

	// A copy the game keeps apart from the rest of its stack.
	bool Distinct(RE::ExtraDataList* a_list)
	{
		using Type = RE::ExtraDataType;
		for (const auto type : { Type::kHealth, Type::kEnchantment, Type::kTextDisplayData, Type::kWorn, Type::kWornLeft, Type::kPoison, Type::kHotkey, Type::kSoul }) {
			if (a_list->HasType(type)) return true;
		}
		return false;
	}

	void Add(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_extra, std::int32_t a_count)
	{
		const char* name = a_extra ? a_extra->GetDisplayName(a_object) : nullptr;
		if (!name || !*name) name = a_object->GetName();
		if (!name || !*name) return;

		const bool right = a_extra && a_extra->HasType(RE::ExtraDataType::kWorn);
		const bool left = a_extra && a_extra->HasType(RE::ExtraDataType::kWornLeft);
		float      stat = 0.0f;
		const char* kind = "";
		if (a_object->Is(RE::FormType::Weapon)) {
			stat = std::round(a_player->GetDamage(a_entry));
			kind = "Damage";
		} else if (const auto* ammo = a_object->As<RE::TESAmmo>()) {
			stat = std::round(ammo->GetRuntimeData().data.damage);
			kind = "Damage";
		} else if (a_object->Is(RE::FormType::Armor)) {
			stat = std::round(a_player->GetArmorValue(a_entry));
			kind = "Armour";
		}

		std::string effect;
		if (const auto* enchantment = a_entry->GetEnchantment()) {
			effect = game::Clean(enchantment->GetName());
		}

		const auto index = rows.size();
		const auto text = std::format(
			R"({{"k":{},"id":"{:08X}","n":{},"i":"{}","cat":"{}","type":"{}","c":{},"w":{},"v":{},"stat":{},"kind":"{}","ench":{},"worn":"{}",)"
			R"("fav":{},"stolen":{},"poisoned":{},"quest":{},"hands":{},"equip":{},"use":{},"sub":"{}","slot":"{}"}})",
			index, a_object->GetFormID(), json::Str(game::Clean(name)), game::ItemIcon(a_object), Category(a_object), TypeName(a_object), a_count,
			json::Num(a_object->GetWeight()), a_entry->GetValue(), static_cast<int>(stat), kind, json::Str(effect),
			right ? (left ? "LR" : "R") : left ? "L" : "",
			json::Bool(a_extra && a_extra->HasType(RE::ExtraDataType::kHotkey)), json::Bool(!a_entry->IsOwnedBy(a_player)),
			json::Bool(a_extra && a_extra->HasType(RE::ExtraDataType::kPoison)), json::Bool(a_entry->IsQuestObject()),
			json::Bool(OneHanded(a_object)), json::Bool(Equippable(a_object)), json::Bool(Consumable(a_object)),
			Carry(a_object), Covers(a_object));
		rows.push_back({ a_object, a_extra, a_count, text });
	}

	void Gather(RE::PlayerCharacter* a_player)
	{
		rows.clear();
		for (auto& [object, data] : a_player->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !object->GetPlayable() || object->IsGold() || object->Is(RE::FormType::LeveledItem)) {
				continue;
			}
			std::int32_t left = count;
			if (entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (list && left > 0 && Distinct(list)) {
						const auto amount = std::min<std::int32_t>(std::max<std::int32_t>(list->GetCount(), 1), left);
						Add(a_player, object, entry.get(), list, amount);
						left -= amount;
					}
				}
			}
			if (left > 0) {
				Add(a_player, object, entry.get(), nullptr, left);
			}
		}
	}

	void Send(const std::string& a_message = {})
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !prisma || !ready) {
			return;
		}
		Gather(player);
		std::string list;
		for (const auto& row : rows) {
			list += (list.empty() ? "" : ",") + row.json;
		}
		const int setting = Settings::Get().inventorySlots;
		if (setting != sheetSetting) {
			sheetSetting = setting;
			sheet = -1;
		}
		// What each hand holds, spells included.
		const auto held = [&](bool a_left) {
			const auto* form = player->GetEquippedObject(a_left);
			return form ? game::Clean(form->GetName()) : std::string{};
		};
		auto*       input = RE::BSInputDeviceManager::GetSingleton();
		auto*      values = player->AsActorValueOwner();
		const auto body = std::format(R"({{"items":[{}],"rhand":{},"lhand":{},"sheet":"{}","ied":{},"pad":{},"carry":{},"max":{},"gold":{},"msg":{}}})", list,
			json::Str(held(false)), json::Str(held(true)), (sheet < 0 ? setting : sheet) == 1 ? "ied" : "classic", json::Bool(HasIED()),
			json::Bool(input && input->IsGamepadEnabled()),
			std::lround(values->GetActorValue(RE::ActorValue::kInventoryWeight)),
			std::lround(values->GetActorValue(RE::ActorValue::kCarryWeight)), player->GetGoldAmount(), json::Str(a_message));
		prisma->InteropCall(view, "inventoryData", body.c_str());
	}

	void Close()
	{
		if (!open.exchange(false) || !prisma) {
			return;
		}
		prisma->Unfocus(view);
		prisma->Hide(view);
		rows.clear();
	}

	void Open(bool a_fromMenu)
	{
		auto* ui = RE::UI::GetSingleton();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (open || !prisma || !ready || !ui || !player || !player->Is3DLoaded() || (!a_fromMenu && ui->GameIsPaused()) || prisma->HasAnyActiveFocus() ||
			ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME)) {
			return;
		}
		open = true;
		opened = std::chrono::steady_clock::now();
		prisma->Show(view);
		if (!prisma->Focus(view, true)) {
			open = false;
			prisma->Hide(view);
			return;
		}
		Send();
	}

	void SetFavourite(RE::PlayerCharacter* a_player, const Row& a_row)
	{
		auto* changes = a_player->GetInventoryChanges();
		if (!changes || !changes->entryList) {
			return;
		}
		for (auto* entry : *changes->entryList) {
			if (entry && entry->object == a_row.object) {
				if (a_row.extra && a_row.extra->HasType(RE::ExtraDataType::kHotkey)) {
					changes->RemoveFavorite(entry, a_row.extra);
				} else {
					changes->SetFavorite(entry, a_row.extra);
				}
				return;
			}
		}
	}

	// "equip:12:00012EB7" from the view.
	void Act(const std::string& a_command)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* equip = RE::ActorEquipManager::GetSingleton();
		const auto first = a_command.find(':');
		const auto second = a_command.find(':', first + 1);
		if (!open || !player || !equip || first == std::string::npos || second == std::string::npos) {
			return;
		}
		const auto verb = a_command.substr(0, first);
		const auto index = std::strtoul(a_command.c_str() + first + 1, nullptr, 10);
		const auto form = static_cast<RE::FormID>(std::strtoul(a_command.c_str() + second + 1, nullptr, 16));

		// Read afresh, and act only if that row is still the thing the player chose.
		Gather(player);
		if (index >= rows.size() || rows[index].object->GetFormID() != form) {
			Send("That item has changed. Try again.");
			return;
		}
		const Row row = rows[index];
		auto*     object = row.object;
		const bool right = row.extra && row.extra->HasType(RE::ExtraDataType::kWorn);
		const bool left = row.extra && row.extra->HasType(RE::ExtraDataType::kWornLeft);
		const auto slot = [](bool a_left) { return RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? 0x13F43 : 0x13F42); };

		if ((verb == "equip" || verb == "right" || verb == "left") && (Equippable(object) || Consumable(object))) {
			const RE::BGSEquipSlot* hand = verb == "right" ? slot(false) : verb == "left" ? slot(true) : nullptr;
			// Applied at once, not queued: the game is paused.
			equip->EquipObject(player, object, row.extra, 1, hand, false, false, true, true);
		} else if (verb == "unequip" && (right || left)) {
			const RE::BGSEquipSlot* hand = OneHanded(object) ? slot(left && !right) : nullptr;
			equip->UnequipObject(player, object, row.extra, 1, hand, false, false, true, true);
		} else if (verb == "drop") {
			const auto name = game::Clean(object->GetName());
			auto       inventory = player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == object; });
			const auto found = inventory.find(object);
			if (found == inventory.end() || found->second.second->IsQuestObject()) {
				Send("You can't drop a quest item.");
				return;
			}
			// One at a time, as a single press.
			player->RemoveItem(object, 1, RE::ITEM_REMOVE_REASON::kDropping, row.extra, nullptr);
			Send("Dropped: " + name + ".");
			return;
		} else if (verb == "favourite") {
			SetFavourite(player, row);
		} else {
			return;
		}
		Send();
	}

	void Queue(std::string_view a_menu, RE::UI_MESSAGE_TYPE a_type)
	{
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			queue->AddMessage(RE::BSFixedString(a_menu), a_type, nullptr);
		}
	}

	void ShowGameMenu()
	{
		Close();
		skipNext = true;
		Queue(RE::InventoryMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kShow);
	}

	class Menus : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Menus* Get()
		{
			static Menus instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (!a_event || a_event->menuName != RE::InventoryMenu::MENU_NAME) {
				return RE::BSEventNotifyControl::kContinue;
			}
			if (a_event->opening) {
				if (std::exchange(skipNext, false)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				// Only take over when our screen can really open; otherwise the game's is left alone.
				if (Settings::Get().inventory && prisma && ready && !open && !prisma->HasAnyActiveFocus()) {
					takeOver = true;
					Queue(RE::InventoryMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
					Queue(RE::TweenMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
				}
			} else if (std::exchange(takeOver, false)) {
				SKSE::GetTaskInterface()->AddTask([]() {
					Open(true);
					if (!open) {
						ShowGameMenu();
					}
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	void Press(const char* a_button)
	{
		SKSE::GetTaskInterface()->AddTask([button = std::string(a_button)]() {
			if (open && prisma) {
				prisma->InteropCall(view, "inventoryPad", button.c_str());
			}
		});
	}

	class Keys : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static Keys* Get()
		{
			static Keys instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			for (auto* event = a_events ? *a_events : nullptr; event; event = event->next) {
				if (const auto* button = event->AsButtonEvent()) {
					Button(button);
				} else if (const auto* stick = event->AsThumbstickEvent(); stick && stick->IsLeft() && open) {
					Stick(stick->xValue, stick->yValue);
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		void Button(const RE::ButtonEvent* a_button)
		{
			const auto code = a_button->GetIDCode();
			if (a_button->GetDevice() == RE::INPUT_DEVICE::kKeyboard && code == kOpenKey && a_button->IsDown()) {
				// Also closes, so there is a way out if the page does not answer.
				SKSE::GetTaskInterface()->AddTask([]() { open ? Close() : Open(false); });
				return;
			}
			if (a_button->GetDevice() != RE::INPUT_DEVICE::kGamepad || !open) {
				return;
			}
			// The press that chose Items is not a press inside the screen.
			if (std::chrono::steady_clock::now() - opened < std::chrono::milliseconds(250)) {
				return;
			}
			const char* direction = code == 0x0001 ? "up" : code == 0x0002 ? "down" : code == 0x0004 ? "left" : code == 0x0008 ? "right" : nullptr;
			if (direction) {
				// Held directions repeat.
				if (a_button->IsDown()) {
					repeatAt = 0.4f;
					Press(direction);
				} else if (a_button->IsPressed() && a_button->HeldDuration() >= repeatAt) {
					repeatAt = a_button->HeldDuration() + 0.1f;
					Press(direction);
				}
				return;
			}
			if (!a_button->IsDown()) {
				return;
			}
			// Start and Back are handled here, so they work even if the page does not.
			if (code == 0x0010) {
				SKSE::GetTaskInterface()->AddTask(Close);
			} else if (code == 0x0020) {
				SKSE::GetTaskInterface()->AddTask(ShowGameMenu);
			} else {
				const char* name = code == 0x1000 ? "a" : code == 0x2000 ? "b" : code == 0x4000 ? "x" : code == 0x8000 ? "y" :
				                   code == 0x0100 ? "lb" : code == 0x0200 ? "rb" : code == 0x0009 ? "lt" : code == 0x000A ? "rt" :
				                   code == 0x0040 ? "ls" : code == 0x0080 ? "rs" : nullptr;
				if (name) {
					Press(name);
				}
			}
		}

		void Stick(float a_x, float a_y)
		{
			const char* direction = std::hypot(a_x, a_y) < 0.6f ? nullptr :
			                        std::abs(a_y) >= std::abs(a_x) ? (a_y > 0 ? "up" : "down") :
			                                                          (a_x > 0 ? "right" : "left");
			const auto now = std::chrono::steady_clock::now();
			if (direction != held) {
				held = direction;
				next = now + std::chrono::milliseconds(400);
			} else if (!direction || now < next) {
				return;
			} else {
				next = now + std::chrono::milliseconds(120);
			}
			if (direction) {
				Press(direction);
			}
		}

		float                                 repeatAt = 0.4f;
		const char*                           held = nullptr;
		std::chrono::steady_clock::time_point next{};
	};
}

namespace inventory
{
	void Install(PRISMA_UI_API::IVPrismaUI1* a_prisma)
	{
		prisma = a_prisma;
		if (!prisma) {
			return;
		}
		view = prisma->CreateView("EmberUI/inventory.html", [](PrismaView a_view) {
			prisma->Hide(a_view);
			ready = true;
		});
		prisma->SetOrder(view, 20);  // above the HUD
		prisma->RegisterJSListener(view, "inventoryAction", [](const char* a_argument) {
			std::string command = a_argument ? a_argument : "";
			SKSE::GetTaskInterface()->AddTask([command]() {
				if (command == "close") {
					Close();
				} else if (command == "vanilla") {
					ShowGameMenu();
				} else if (command == "slots:classic" || command == "slots:ied") {
					sheet = command == "slots:ied" ? 1 : 0;
					Send();
				} else {
					Act(command);
				}
			});
		});
		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(Keys::Get());
		}
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(Menus::Get());
		}
	}

	void Reset()
	{
		takeOver = skipNext = false;
		Close();
	}
}
