#include "Inventory.h"

#include "Carry.h"
#include "Character.h"
#include "Favourites.h"
#include "Pairs.h"
#include "Game.h"
#include "Icons.h"
#include "Json.h"
#include "Messages.h"
#include "Rules.h"
#include "Settings.h"

#include <REX/W32/KERNEL32.h>
#include <map>
#include <unordered_map>

namespace
{
	constexpr std::uint32_t kOpenKey = 0x3E;  // F4

	enum class Screen
	{
		kItems,
		kFavourites,
		kContainer,
		kMagic,
		kTrade
	};

	struct Row
	{
		RE::TESBoundObject* object{};  // none for a spell or shout
		RE::ExtraDataList*  extra{};  // set for a copy with its own history: tempered, enchanted, worn, favourited
		std::int32_t        count{};
		std::string         json;
		RE::TESForm*        form{};  // what the view names back to us
		RE::TESObjectREFR*  from{};  // whose it is, among a merchant's wares
		std::int32_t        value{};
		bool                stolen{};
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
	Screen                      screen = Screen::kItems;
	Screen                      wanted = Screen::kItems;  // the screen to open once the game's menu has closed
	RE::ObjectRefHandle         target;                   // the container or follower being looked into
	RE::ContainerMenu::ContainerMode containerMode = RE::ContainerMenu::ContainerMode::kLoot;
	std::unordered_map<RE::TESBoundObject*, std::int32_t> given;  // put into an owned container on this visit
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

	// One copy, or the plain ones of a stack, on its own: its value and owner are not those of the whole stack.
	RE::InventoryEntryData Single(RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra)
	{
		RE::InventoryEntryData one(a_object, 1);
		if (a_extra) one.AddExtraList(a_extra);
		return one;
	}

	using inventory::Distinct;
	using inventory::Survival;

	// What an effect does, in the game's own words, with its numbers filled in.
	std::string Told(const RE::Effect* a_effect)
	{
		if (!a_effect || !a_effect->baseEffect) return {};
		const std::string_view text = a_effect->baseEffect->magicItemDescription.c_str() ? a_effect->baseEffect->magicItemDescription.c_str() : "";
		if (a_effect->baseEffect->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kHideInUI)) return {};
		std::string out;
		for (std::size_t i = 0; i < text.size(); ++i) {
			const auto end = text[i] == '<' ? text.find('>', i) : std::string_view::npos;
			if (end == std::string_view::npos) {
				out += text[i];
				continue;
			}
			std::string word(text.substr(i + 1, end - i - 1));
			std::ranges::transform(word, word.begin(), [](char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c + 32) : a_c; });
			if (word == "mag") {
				out += std::format("{:g}", std::round(a_effect->GetMagnitude() * 10.0f) / 10.0f);
			} else if (word == "dur") {
				out += std::to_string(a_effect->GetDuration());
			} else if (word == "area") {
				out += std::to_string(a_effect->GetArea());
			} else {
				out += word;  // a number written straight in, which the game shows in another colour
			}
			i = end;
		}
		// What only counts in Survival Mode is marked like this. The page takes the mark off and gives it an icon.
		if (!Survival()) {
			for (auto at = out.find("[SURV="); at != std::string::npos; at = out.find("[SURV=")) {
				const auto end = out.find(']', at);
				out.erase(at, end == std::string::npos ? end : end - at + 1);
			}
		}
		return game::Clean(out);
	}

	// Everything the details box adds to what the list already shows.
	std::string Facts(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, RE::InventoryEntryData* a_entry, RE::ExtraDataList* a_extra, bool a_right, bool a_left)
	{
		std::string out;
		const auto  put = [&](std::string_view a_key, const std::string& a_value) { out += std::format(R"({}"{}":{})", out.empty() ? "" : ",", a_key, a_value); };
		const auto* enchantment = a_entry->GetEnchantment();
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			put("speed", json::Num(weapon->weaponData.speed));
			put("reach", json::Num(weapon->weaponData.reach));
			put("crit", std::to_string(weapon->criticalData.damage));
			put("stagger", json::Num(weapon->weaponData.staggerValue));
			const auto skill = weapon->weaponData.skill.get();
			put("skill", skill == RE::ActorValue::kOneHanded ? R"("One-handed")" : skill == RE::ActorValue::kTwoHanded ? R"("Two-handed")" :
			             skill == RE::ActorValue::kArchery   ? R"("Archery")" : R"("")");
			if (enchantment) {
				float full = static_cast<float>(weapon->amountofEnchantment);
				if (const auto* own = a_extra ? a_extra->GetByType<RE::ExtraEnchantment>() : nullptr; own && own->charge) {
					full = static_cast<float>(own->charge);
				}
				float now = full;
				if (a_right || a_left) {
					now = a_player->AsActorValueOwner()->GetActorValue(a_right ? RE::ActorValue::kRightItemCharge : RE::ActorValue::kLeftItemCharge);
				} else if (const auto* left = a_extra ? a_extra->GetByType<RE::ExtraCharge>() : nullptr) {
					now = left->charge;
				}
				if (full > 0.0f) {
					now = std::clamp(now, 0.0f, full);
					put("charge", std::to_string(std::lround(now / full * 100.0f)));
					if (const float each = enchantment->CalculateMagickaCost(a_player); each >= 1.0f) {
						put("hits", std::to_string(static_cast<int>(now / each)));
					}
				}
			}
		} else if (const auto* armor = a_object->As<RE::TESObjectARMO>()) {
			put("skill", armor->IsHeavyArmor() ? R"("Heavy armour")" : armor->IsLightArmor() ? R"("Light armour")" : R"("Clothing")");
		}

		const RE::MagicItem* magic = enchantment ? enchantment : a_object->As<RE::MagicItem>();
		if (magic) {
			// Only what has been learnt of an ingredient.
			const auto* herb = a_object->As<RE::IngredientItem>();
			std::string told;
			for (std::uint32_t i = 0; i < magic->effects.size(); ++i) {
				const bool secret = herb && !(herb->gamedata.knownEffectFlags & (1u << i));
				const auto text = secret ? std::string("Unknown effect") : Told(magic->effects[i]);
				if (!text.empty()) told += (told.empty() ? "" : ",") + json::Str(text);
			}
			put("told", "[" + told + "]");
		}
		if (const auto* plugin = a_object->GetFile(0)) {
			put("from", json::Str(plugin->fileName));
		}
		return out;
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

		auto       value = a_entry->GetValue();
		bool       stolen = !a_entry->IsOwnedBy(a_player);
		if (screen == Screen::kTrade) {
			auto one = Single(a_object, a_extra);
			value = one.GetValue();
			stolen = a_extra && !one.IsOwnedBy(a_player);
		}
		const auto index = rows.size();
		const auto text = std::format(
			R"({{"k":{},"id":"{:08X}","n":{},"i":"{}","cat":"{}","type":"{}","c":{},"w":{},"v":{},"stat":{},"kind":"{}","ench":{},"worn":"{}",)"
			R"("fav":{},"stolen":{},"poisoned":{},"quest":{},"hands":{},"equip":{},"use":{},"read":{},"sub":"{}","slot":"{}","m":"{}","more":{{{}}}}})",
			index, a_object->GetFormID(), json::Str(game::Clean(name)), game::ItemIcon(a_object), Category(a_object), TypeName(a_object), a_count,
			json::Num(a_object->GetWeight()), value, static_cast<int>(stat), kind, json::Str(effect),
			right ? (left ? "LR" : "R") : left ? "L" : "",
			json::Bool(a_extra && a_extra->HasType(RE::ExtraDataType::kHotkey)), json::Bool(stolen),
			json::Bool(a_extra && a_extra->HasType(RE::ExtraDataType::kPoison)), json::Bool(a_entry->IsQuestObject()),
			json::Bool(OneHanded(a_object)), json::Bool(Equippable(a_object)), json::Bool(Consumable(a_object)), json::Bool(a_object->Is(RE::FormType::Book)),
			Carry(a_object), Covers(a_object), icons::Id(a_object, icons::kMenus), Facts(a_player, a_object, a_entry, a_extra, right, left));
		rows.push_back({ a_object, a_extra, a_count, text, a_object, nullptr, value, stolen });
	}

	// What a_holder carries: the player, or the container being looked into.
	bool Picking()
	{
		return containerMode == RE::ContainerMenu::ContainerMode::kPickpocket;
	}

	// What someone is wearing can only be lifted with the perk that allows that very thing.
	bool OutOfReach(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra)
	{
		if (screen != Screen::kContainer || !Picking() || a_holder == a_player || !a_extra ||
			(!a_extra->HasType(RE::ExtraDataType::kWorn) && !a_extra->HasType(RE::ExtraDataType::kWornLeft))) {
			return false;
		}
		float allowed = 0.0f;
		RE::BGSEntryPoint::HandleEntryPoint(RE::BGSEntryPoint::ENTRY_POINT::kCanPickpocketEquippedItem,
			static_cast<RE::Actor*>(a_player), static_cast<RE::TESForm*>(a_holder), static_cast<RE::TESForm*>(a_object), &allowed);
		return allowed == 0.0f;
	}

	// The game's own odds for lifting these from them, or slipping these to them.
	int Odds(RE::PlayerCharacter* a_player, RE::Actor* a_victim, const Row& a_row, std::int32_t a_count, bool a_take)
	{
		RE::TESObjectREFR* from = a_take ? static_cast<RE::TESObjectREFR*>(a_victim) : a_player;
		auto       inventory = from->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == a_row.object; });
		const auto found = inventory.find(a_row.object);
		if (found == inventory.end() || !found->second.second) return 0;
		const auto value = a_victim->GetStealValue(found->second.second.get(), static_cast<std::uint32_t>(a_count), a_take);
		const bool noticed = a_victim->RequestDetectionLevel(a_player) > 0;
		return RE::AIFormulas::ComputePickpocketSuccess(a_player->AsActorValueOwner()->GetClampedActorValue(RE::ActorValue::kPickpocket),
			a_victim->AsActorValueOwner()->GetActorValue(RE::ActorValue::kPickpocket), value,
			a_row.object->GetWeight() * static_cast<float>(a_count), a_player, a_victim, noticed, a_row.object);
	}

	void AddOdds(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, bool a_take)
	{
		auto* victim = a_holder->As<RE::Actor>();
		if (!victim) return;
		for (auto& row : rows) {
			row.json.insert(row.json.size() - 1, std::format(R"(,"chance":{},"chance1":{})", Odds(a_player, victim, row, row.count, a_take),
				Odds(a_player, victim, row, 1, a_take)));
		}
	}

	// A merchant pays for your own things and for stolen ones by different rules, so they are kept apart.
	bool Apart(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, RE::TESBoundObject* a_object, RE::ExtraDataList* a_list)
	{
		return Distinct(a_list) || (screen == Screen::kTrade && a_holder == a_player && !Single(a_object, a_list).IsOwnedBy(a_player));
	}

	void Gather(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, bool a_gold = false)
	{
		rows.clear();
		for (auto& [object, data] : a_holder->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !object->GetPlayable() || (!a_gold && object->IsGold()) || object->Is(RE::FormType::LeveledItem)) {
				continue;
			}
			std::int32_t left = count;
			if (entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (list && left > 0 && Apart(a_player, a_holder, object, list)) {
						const auto amount = std::min<std::int32_t>(std::max<std::int32_t>(list->GetCount(), 1), left);
						if (!OutOfReach(a_player, a_holder, object, list)) Add(a_player, object, entry.get(), list, amount);
						left -= amount;
					}
				}
			}
			if (left > 0) {
				Add(a_player, object, entry.get(), nullptr, left);
			}
		}
	}

	// ---------- trading ----------
	// How the price is worked out, what a merchant takes and how things change hands follow Elerium UI and Grid
	// Inventory, both GPL-3. Where the game's own menu can be read, its figures are used instead.

	struct Trade
	{
		std::string        name;
		RE::TESFaction*    faction{};
		RE::ObjectRefHandle chest;       // where the wares and the gold are: a chest of theirs, or themselves
		float              buy{ 1.0f };  // what a thing's value is multiplied by
		float              sell{ 1.0f };
		bool               purse{};      // the gold on them counts too
		bool               told{};       // the game's menu marks what it will not take, so its word is final
		std::map<std::pair<RE::FormID, bool>, bool> takes;  // by thing and whether it is stolen
	};
	Trade trade;
	int   watching = 0;  // frames spent reading the game's menu; 0 when not

	float GameSetting(const char* a_name, float a_default)
	{
		auto* settings = RE::GameSettingCollection::GetSingleton();
		auto* setting = settings ? settings->GetSetting(a_name) : nullptr;
		return setting ? setting->GetFloat() : a_default;
	}

	// Haggling, Allure and the like. Called only in the shape the game has for these two, the merchant second.
	float Haggled(RE::PlayerCharacter* a_player, RE::Actor* a_merchant, bool a_buy)
	{
		const auto entry = a_buy ? RE::BGSEntryPoint::ENTRY_POINT::kModBuyPrices : RE::BGSEntryPoint::ENTRY_POINT::kModSellPrices;
		const auto* shape = RE::BGSEntryPoint::GetEntryPoint(entry);
		if (!shape || shape->parameters.count != 2) return 1.0f;
		float times = 1.0f;
		RE::BGSEntryPoint::HandleEntryPoint(entry, static_cast<RE::Actor*>(a_player), static_cast<RE::TESForm*>(a_merchant), &times);
		return std::isfinite(times) && times > 0.0f ? times : 1.0f;
	}

	void Meet(RE::Actor* a_merchant)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		trade.name = game::Clean(a_merchant->GetDisplayFullName());
		trade.faction = a_merchant->GetVendorFaction();
		auto* chest = trade.faction ? trade.faction->vendorData.merchantContainer : nullptr;
		trade.chest = chest ? chest->GetHandle() : a_merchant->GetHandle();
		const float high = GameSetting("fBarterMax", 3.3f), low = GameSetting("fBarterMin", 2.0f);
		const float skill = std::clamp(player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kSpeech), 0.0f, 100.0f);
		const float factor = std::max(0.01f, high - (high - low) * skill / 100.0f);
		trade.buy = std::max(factor * Haggled(player, a_merchant, true), GameSetting("fBarterBuyMin", 1.05f));
		trade.sell = std::min(Haggled(player, a_merchant, false) / factor, GameSetting("fBarterSellMax", 0.95f));
	}

	bool Lists(const RE::BGSListForm* a_list, RE::TESBoundObject* a_object, int a_depth = 0)
	{
		if (!a_list || a_depth > 4) return false;
		const auto* words = a_object->As<RE::BGSKeywordForm>();
		bool        found = false;
		a_list->ForEachForm([&](RE::TESForm* a_form) {
			if (a_form) {
				const auto* word = a_form->As<RE::BGSKeyword>();
				const auto* inner = a_form->As<RE::BGSListForm>();
				found = a_form == a_object || (word && words && words->HasKeyword(word)) || (inner && Lists(inner, a_object, a_depth + 1));
			}
			return found ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
		});
		return found;
	}

	// Whether this kind of thing is their business.
	bool Deals(RE::TESBoundObject* a_object)
	{
		if (!trade.faction || !trade.faction->vendorData.vendorSellBuyList) return true;
		return Lists(trade.faction->vendorData.vendorSellBuyList, a_object) != trade.faction->vendorData.vendorValues.notBuySell;
	}

	// The library calls the last of these "buys what is not stolen", but it is set for those who buy only stolen goods.
	bool ByTheRules(RE::TESBoundObject* a_object, bool a_stolen)
	{
		if (!trade.faction) return !a_stolen;
		const auto& values = trade.faction->vendorData.vendorValues;
		if (a_stolen ? !values.buysStolen : values.buysNonStolen) return false;
		static auto* merchant = RE::TESForm::LookupByID<RE::BGSPerk>(0x58F7A);  // sell anything to anyone
		return Deals(a_object) || (merchant && RE::PlayerCharacter::GetSingleton()->HasPerk(merchant));
	}

	// Reads the game's own barter menu: which of the player's things it leaves out. False until its list is filled.
	bool Learn(RE::BarterMenu* a_menu)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* list = a_menu->GetRuntimeData().itemList;
		if (!player || !list || list->items.empty()) return false;
		const auto mine = player->GetHandle().native_handle();
		int        yes = 0, no = 0, odd = 0;
		for (auto* item : list->items) {
			auto* entry = item && item->data.owner == mine ? item->data.objDesc : nullptr;
			if (!entry || !entry->object || entry->object->IsGold()) continue;
			// The seventh of its functions, which the library names but does not provide.
			auto*      data = &item->data;
			const bool takes = (*reinterpret_cast<bool (***)(RE::StandardItemData*)>(data))[6](data);
			const bool stolen = !entry->IsOwnedBy(player);
			trade.takes[{ entry->object->GetFormID(), stolen }] = takes;
			++(takes ? yes : no);
			if (!entry->IsQuestObject() && takes != ByTheRules(entry->object, stolen)) ++odd;
		}
		if (yes + no == 0) return false;
		trade.told = no > 0;
		logger::info("Trade: the game's list has {} of your things it takes and {} it does not; {} differ from the rules", yes, no, odd);
		return true;
	}

	std::int32_t GoldOn(RE::TESObjectREFR* a_holder)
	{
		std::int32_t total = 0;
		if (a_holder) {
			for (auto& [object, data] : a_holder->GetInventory([](RE::TESBoundObject& a_object) { return a_object.IsGold(); })) total += data.first;
		}
		return total;
	}

	std::int32_t TheirGold()
	{
		const auto chest = trade.chest.get();
		const auto merchant = target.get();
		return GoldOn(chest.get()) + (trade.purse && merchant && merchant != chest ? GoldOn(merchant.get()) : 0);
	}

	// Takes over the game's prices and says in the log how they compare with ours.
	void Settle(RE::BarterMenu* a_menu)
	{
		const auto read = [&](const char* a_one, const char* a_other) {
			for (const auto* name : { a_one, a_other }) {
				RE::GFxValue value;
				if (a_menu->uiMovie && a_menu->uiMovie->GetVariable(&value, (std::string("_root.Menu_mc.") + name).c_str()) && value.IsNumber()) {
					return static_cast<float>(value.GetNumber());
				}
			}
			return 0.0f;
		};
		const float buy = read("fBuyMult", "_buyMult"), sell = read("fSellMult", "_sellMult");
		const bool  good = buy > 0.0f && sell > 0.0f && buy < 100.0f && sell < 100.0f && (buy != 1.0f || sell != 1.0f);
		const auto  chest = trade.chest.get();
		const auto  merchant = target.get();
		const auto  held = GoldOn(chest.get()), own = merchant && merchant != chest ? GoldOn(merchant.get()) : 0;
		const auto  shown = a_menu->GetRuntimeData().merchantGold;
		trade.purse = own > 0 && shown == held + own;
		logger::info("Trade with {}: game's prices x{} and x{}{}, ours x{} and x{}; gold {} in the chest, {} on them, {} in the game's menu", trade.name,
			buy, sell, good ? "" : " (not used)", trade.buy, trade.sell, held, own, shown);
		if (good) {
			trade.buy = buy;
			trade.sell = sell;
		}
	}

	std::int32_t Price(const Row& a_row, bool a_buy)
	{
		const auto each = std::floor(static_cast<double>(a_row.value) * (a_buy ? trade.buy : trade.sell) + 0.5);
		return static_cast<std::int32_t>(std::clamp(each, a_row.value > 0 || a_buy ? 1.0 : 0.0, 1.0e6));
	}

	// Why they will not take it, or nothing.
	std::string Refuses(RE::PlayerCharacter* a_player, const Row& a_row)
	{
		auto inventory = a_player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == a_row.object; });
		if (const auto found = inventory.find(a_row.object); found != inventory.end() && found->second.second->IsQuestObject()) {
			return "Quest items can't be sold.";
		}
		if (a_row.value <= 0) return "This is worth nothing.";
		const auto told = trade.takes.find({ a_row.object->GetFormID(), a_row.stolen });
		if (told != trade.takes.end() && (told->second || trade.told) ? told->second : ByTheRules(a_row.object, a_row.stolen)) return {};
		return trade.name + (a_row.stolen ? " won't buy this stolen thing." : " doesn't buy this kind of thing.");
	}

	void PriceMine(RE::PlayerCharacter* a_player)
	{
		for (auto& row : rows) {
			row.json.insert(row.json.size() - 1, std::format(R"(,"p":{},"no":{})", Price(row, false), json::Str(Refuses(a_player, row))));
		}
	}

	// What is in their chest, then what they carry and deal in themselves, but not what they wear.
	void GatherWares(RE::PlayerCharacter* a_player)
	{
		const auto       chest = trade.chest.get();
		const auto       merchant = target.get();
		std::vector<Row> all;
		for (auto* holder : { chest.get(), merchant != chest ? merchant.get() : nullptr }) {
			if (!holder) continue;
			Gather(a_player, holder);
			for (auto& row : rows) {
				if (holder == merchant.get()) {
					const bool worn = row.extra && (row.extra->HasType(RE::ExtraDataType::kWorn) || row.extra->HasType(RE::ExtraDataType::kWornLeft));
					if (worn || row.json.find(R"("quest":true)") != std::string::npos || !Deals(row.object)) continue;
				}
				// Each row starts with its number, which has to follow on.
				row.json.replace(0, row.json.find(','), std::format(R"({{"k":{})", all.size()));
				row.json.insert(row.json.size() - 1, std::format(R"(,"p":{})", Price(row, true)));
				row.from = holder;
				all.push_back(std::move(row));
			}
		}
		rows = std::move(all);
	}

	// Moves copies of one row, list by list: the game moves only the list it is given, however many are asked for.
	std::int32_t Shift(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_from, RE::TESObjectREFR* a_to, const Row& a_row, std::int32_t a_count,
		RE::ITEM_REMOVE_REASON a_reason)
	{
		if (a_row.extra) {
			const auto count = std::min<std::int32_t>(a_count, std::max<std::int32_t>(a_row.extra->GetCount(), 1));
			a_from->RemoveItem(a_row.object, count, a_reason, a_row.extra, a_to);
			return count;
		}
		std::int32_t moved = 0;
		for (int guard = 0; moved < a_count && guard < 200; ++guard) {
			// Looked at afresh each time, as a removal may free the lists.
			auto       inventory = a_from->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == a_row.object; });
			const auto found = inventory.find(a_row.object);
			if (found == inventory.end()) break;
			std::int32_t       loose = found->second.first, have = 0;
			RE::ExtraDataList* pick = nullptr;
			if (auto* entry = found->second.second.get(); entry && entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (!list) continue;
					const auto count = std::max<std::int32_t>(list->GetCount(), 1);
					loose -= count;
					if (!pick && !Apart(a_player, a_from, a_row.object, list)) {
						pick = list;
						have = count;
					}
				}
			}
			if (!pick) have = loose;
			if (have <= 0) break;
			const auto count = std::min(a_count - moved, have);
			a_from->RemoveItem(a_row.object, count, a_reason, pick, a_to);
			moved += count;
		}
		return moved;
	}

	void Send(const std::string& a_message = {});

	std::string Named(const Row& a_row, std::int32_t a_count)
	{
		const char* name = a_row.extra ? a_row.extra->GetDisplayName(a_row.object) : nullptr;
		const auto  clean = game::Clean(name && *name ? name : a_row.object->GetName());
		return a_count > 1 ? std::format("{} ({})", clean, a_count) : clean;
	}

	RE::TESBoundObject* Coin()
	{
		return RE::TESForm::LookupByID<RE::TESBoundObject>(0xF);
	}

	void Buy(RE::PlayerCharacter* a_player, const Row& a_row, std::int32_t a_count, bool a_placed = false)
	{
		const auto chest = trade.chest.get();
		const auto count = a_placed ? a_count : carry::Room(a_player, a_row.object, a_count);
		const auto each = Price(a_row, true);
		if (!chest || !a_row.from || count <= 0) {
			Send("You have no room for that.");
			return;
		}
		if (static_cast<std::int64_t>(each) * count > a_player->GetGoldAmount()) {
			Send("You can't afford that.");
			return;
		}
		const auto name = Named(a_row, count);
		a_player->AddPlayerAddItemEvent(a_row.object, a_row.from->GetOwner(), a_row.from, RE::AQUIRE_TYPE::kBuy);
		const auto moved = Shift(a_player, a_row.from, a_player, a_row, count, RE::ITEM_REMOVE_REASON::kStoreInContainer);
		if (moved <= 0) {
			Send("That item has changed. Try again.");
			return;
		}
		a_row.object->HandleRemoveItemFromContainer(a_row.from);
		const auto pay = each * moved;
		a_player->RemoveItem(Coin(), pay, RE::ITEM_REMOVE_REASON::kRemove, nullptr, chest.get());
		a_player->AddSkillExperience(RE::ActorValue::kSpeech, static_cast<float>(a_row.value) * static_cast<float>(moved));
		a_player->PlayPickUpSound(a_row.object, true, false);
		RE::PlaySound("ITMGoldDown");
		logger::info("Trade: bought {} of {:08X} for {}", moved, a_row.object->GetFormID(), pay);
		Send(moved < a_count ? std::format("You only had room for some. Bought {} for {} gold.", name, pay) : std::format("Bought {} for {} gold.", name, pay));
	}

	// The page has already asked, if it is worn, a favourite or more than they can pay for.
	void Sell(RE::PlayerCharacter* a_player, const Row& a_row, std::int32_t a_count)
	{
		const auto chest = trade.chest.get();
		if (const auto why = chest ? Refuses(a_player, a_row) : std::string("That can't be sold here."); !why.empty()) {
			Send(why);
			return;
		}
		const auto name = Named(a_row, a_count);
		a_player->PlayPickUpSound(a_row.object, false, false);
		const auto moved = Shift(a_player, a_player, chest.get(), a_row, a_count, RE::ITEM_REMOVE_REASON::kSelling);
		if (moved <= 0) {
			Send("That item has changed. Try again.");
			return;
		}
		const auto worth = static_cast<std::int64_t>(Price(a_row, false)) * moved;
		const auto pay = static_cast<std::int32_t>(std::min<std::int64_t>(worth, TheirGold()));
		const auto first = std::min(pay, GoldOn(chest.get()));
		if (first > 0) chest->RemoveItem(Coin(), first, RE::ITEM_REMOVE_REASON::kRemove, nullptr, a_player);
		if (const auto merchant = target.get(); pay > first && merchant) {
			merchant->RemoveItem(Coin(), pay - first, RE::ITEM_REMOVE_REASON::kRemove, nullptr, a_player);
		}
		a_player->AddSkillExperience(RE::ActorValue::kSpeech, static_cast<float>(a_row.value) * static_cast<float>(moved));
		RE::PlaySound("ITMGoldUp");
		logger::info("Trade: sold {} of {:08X} for {} (worth {})", moved, a_row.object->GetFormID(), pay, worth);
		Send(std::format("Sold {} for {} gold.", name, pay));
	}

	const char* School(RE::ActorValue a_skill)
	{
		switch (a_skill) {
		case RE::ActorValue::kDestruction:
			return "destruction";
		case RE::ActorValue::kRestoration:
			return "restoration";
		case RE::ActorValue::kAlteration:
			return "alteration";
		case RE::ActorValue::kConjuration:
			return "conjuration";
		case RE::ActorValue::kIllusion:
			return "illusion";
		default:
			return "other";
		}
	}

	void AddMagic(RE::TESForm* a_form, const char* a_cat, const char* a_type, const char* a_icon, float a_cost, const std::string& a_worn, bool a_hands)
	{
		const auto name = game::Clean(a_form->GetName());
		if (name.empty()) return;
		for (const auto& row : rows) {
			if (row.form == a_form) return;
		}
		bool favourite = false;
		if (auto* favourites = RE::MagicFavorites::GetSingleton()) {
			for (auto* form : favourites->spells) {
				favourite = favourite || form == a_form;
			}
		}
		const auto text = std::format(
			R"({{"k":{},"id":"{:08X}","n":{},"i":"{}","cat":"{}","type":"{}","c":1,"w":0,"v":0,"stat":{},"kind":"{}","ench":"","worn":"{}",)"
			R"("fav":{},"stolen":false,"poisoned":false,"quest":false,"hands":{},"equip":true,"use":false,"sub":"","slot":"","m":"{}"}})",
			rows.size(), a_form->GetFormID(), json::Str(name), a_icon, a_cat, a_type, std::lround(a_cost), a_cost > 0.0f ? "Magicka" : "", a_worn,
			json::Bool(favourite), json::Bool(a_hands), icons::Id(a_form, icons::kMenus));
		rows.push_back({ nullptr, nullptr, 1, text, a_form });
	}

	void AddSpell(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell)
	{
		using Type = RE::MagicSystem::SpellType;
		const auto type = a_spell->GetSpellType();
		if (type == Type::kPower || type == Type::kLesserPower) {
			const bool on = a_player->GetActorRuntimeData().selectedPower == a_spell;
			AddMagic(a_spell, "powers", "Power", "shout", 0.0f, on ? "V" : "", false);
		} else if (type == Type::kSpell) {
			const bool  right = a_player->GetEquippedObject(false) == a_spell;
			const bool  left = a_player->GetEquippedObject(true) == a_spell;
			const auto  school = a_spell->GetAssociatedSkill();
			const char* icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
			AddMagic(a_spell, School(school), "Spell", icon, a_spell->CalculateMagickaCost(a_player),
				right ? (left ? "LR" : "R") : left ? "L" : "", true);
		}
	}

	void GatherMagic(RE::PlayerCharacter* a_player, bool a_keep = false)
	{
		if (!a_keep) rows.clear();
		struct Visitor : RE::Actor::ForEachSpellVisitor
		{
			RE::PlayerCharacter* player;
			RE::BSContainer::ForEachResult Visit(RE::SpellItem* a_spell) override
			{
				if (a_spell) AddSpell(player, a_spell);
				return RE::BSContainer::ForEachResult::kContinue;
			}
		} visitor;
		visitor.player = a_player;
		a_player->VisitSpells(visitor);

		const auto shouts = [&](const RE::TESSpellList::SpellData* a_data) {
			if (!a_data) return;
			for (std::uint32_t i = 0; i < a_data->numShouts; ++i) {
				auto* shout = a_data->shouts[i];
				const auto* word = shout ? shout->variations[0].word : nullptr;
				if (word && word->GetKnown()) {
					AddMagic(shout, "shouts", "Shout", "shout", 0.0f, a_player->GetCurrentShout() == shout ? "V" : "", false);
				}
			}
		};
		if (const auto* base = a_player->GetActorBase()) shouts(base->actorEffects);
		if (const auto* race = a_player->GetRace()) shouts(race->actorEffects);
	}

	// Carried things and magic together; the view shows the favourites among them.
	void GatherFavourites(RE::PlayerCharacter* a_player)
	{
		Gather(a_player, a_player);
		GatherMagic(a_player, true);
	}

	std::string Pairs(RE::PlayerCharacter* a_player)
	{
		const auto icon = [](RE::FormID a_form) -> const char* {
			auto* form = RE::TESForm::LookupByID(a_form);
			if (auto* spell = form && form->Is(RE::FormType::Spell) ? form->As<RE::SpellItem>() : nullptr) {
				const auto school = spell->GetAssociatedSkill();
				return school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
			}
			auto* object = form ? form->As<RE::TESBoundObject>() : nullptr;
			return object ? game::ItemIcon(object) : "bag";
		};
		std::string out;
		for (const auto& pair : pairs::All()) {
			out += std::format(R"({}{{"id":{},"l":{},"r":{},"li":"{}","ri":"{}","lm":"{}","rm":"{}","missing":{}}})", out.empty() ? "" : ",", pair.id,
				json::Str(pair.leftName), json::Str(pair.rightName), icon(pair.left), icon(pair.right),
				icons::Id(RE::TESForm::LookupByID(pair.left), icons::kMenus), icons::Id(RE::TESForm::LookupByID(pair.right), icons::kMenus), json::Str(pairs::Missing(a_player, pair)));
		}
		return std::format(R"("pairs":[{}],"onpair":{},"whynot":{},"favview":{},)", out, pairs::InHands(a_player),
			json::Str(pairs::WhyNot(a_player)), Settings::Get().favView);
	}

	void Send(const std::string& a_message)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !prisma || !ready) {
			return;
		}
		const auto holder = target.get();
		std::string extra;
		const auto  listed = []() {
			std::string out;
			for (const auto& row : rows) {
				out += (out.empty() ? "" : ",") + row.json;
			}
			return out;
		};
		std::string list;
		if (screen == Screen::kFavourites) {
			GatherFavourites(player);
			extra = R"("screen":"favourites",)" + Pairs(player);
			list = listed();
		} else if (screen == Screen::kMagic) {
			GatherMagic(player);
			extra = R"("screen":"magic",)";
			list = listed();
		} else if (screen == Screen::kContainer) {
			if (!holder) return;
			// Both sides at once: theirs as the items, the player's beside them.
			Gather(player, holder.get(), true);
			if (Picking()) AddOdds(player, holder.get(), true);
			list = listed();
			Gather(player, player);
			if (Picking()) AddOdds(player, holder.get(), false);
			extra = std::format(R"("screen":"container","style":{},"who":{},"owned":{},"pick":{},"mine":[{}],)", Settings::Get().inventoryStyle, json::Str(game::Clean(holder->GetDisplayFullName())),
				        json::Bool(containerMode == RE::ContainerMenu::ContainerMode::kSteal), json::Bool(Picking()), listed()) +
			        carry::Describe(player);
		} else if (screen == Screen::kTrade) {
			if (!holder) return;
			GatherWares(player);
			list = listed();
			Gather(player, player);
			PriceMine(player);
			extra = std::format(R"("screen":"trade","style":{},"who":{},"theirgold":{},"mine":[{}],)", Settings::Get().inventoryStyle,
				        json::Str(trade.name), TheirGold(), listed()) +
			        carry::Describe(player);
		} else {
			Gather(player, player);
			extra = std::format(R"("screen":"items","figure":{},"style":{},)", json::Bool(character::Active()), Settings::Get().inventoryStyle) + carry::Describe(player);
			std::string hung;
			for (const auto& [slot, id, kind] : carry::Body(player)) hung += std::format(R"({}"{}":"{:08X}")", hung.empty() ? "" : ",", rules::SlotName(slot), id);
			extra += std::format(R"("hung":{{{}}},"away":{},)", hung, json::Bool(player->AsActorState() && !player->AsActorState()->IsWeaponDrawn()));
			list = listed();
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
		const auto shown = [&](bool a_left) {
			auto*       form = player->GetEquippedObject(a_left);
			const char* icon = "gem";
			if (const auto* spell = form ? form->As<RE::SpellItem>() : nullptr) {
				const auto school = spell->GetAssociatedSkill();
				icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
			} else if (auto* object = form ? form->As<RE::TESBoundObject>() : nullptr) {
				icon = game::ItemIcon(object);
			}
			return std::format(R"({{"i":"{}","m":"{}"}})", icon, icons::Id(form, icons::kMenus));
		};
		auto*       input = RE::BSInputDeviceManager::GetSingleton();
		auto*      values = player->AsActorValueOwner();
		const auto body = std::format(R"({{{}"items":[{}],"rhand":{},"lhand":{},"rpic":{},"lpic":{},"sheet":"{}","ied":{},"pad":{},"carry":{},"max":{},"gold":{},"msg":{}}})", extra, list,
			json::Str(held(false)), json::Str(held(true)), shown(false), shown(true), (sheet < 0 ? setting : sheet) == 1 ? "ied" : "classic", json::Bool(HasIED()),
			json::Bool(input && input->IsGamepadEnabled()),
			std::lround(values->GetActorValue(RE::ActorValue::kInventoryWeight)),
			std::lround(values->GetActorValue(RE::ActorValue::kCarryWeight)), player->GetGoldAmount(), json::Str(a_message));
		prisma->InteropCall(view, "inventoryData", body.c_str());
	}

	// PrismaUI draws its pointer wherever the game's cursor is while a screen has focus, controller or not.
	// So on a controller the cursor is parked off the screen, and put back when the mouse moves.
	void Pointer(bool a_show)
	{
		static bool  parked = false;
		static float x = 0.0f, y = 0.0f;
		auto*        cursor = RE::MenuCursor::GetSingleton();
		if (!cursor) {
			return;
		}
		auto& data = cursor->GetRuntimeData();
		if (!a_show) {
			if (!parked) {
				x = data.cursorPosX;
				y = data.cursorPosY;
				parked = true;
			}
			data.cursorPosX = data.screenWidthX + 200.0f;
			data.cursorPosY = data.screenWidthY + 200.0f;
		} else if (parked) {
			data.cursorPosX = x;
			data.cursorPosY = y;
			parked = false;
		}
	}

	std::atomic_bool closing = false;

	// The inventory stays up for up to a second after the character's model was rebuilt. Asked twice, it closes at once.
	bool Wait()
	{
		if (!open || screen != Screen::kItems || !character::Settling()) return false;
		if (closing.exchange(true)) return false;
		logger::info("Closing once the character's new model has settled");
		return true;
	}

	void Close()
	{
		closing = false;
		if (!open.exchange(false) || !prisma) {
			return;
		}
		logger::info("Screen closing");
		character::End();
		Pointer(true);
		prisma->Unfocus(view);
		prisma->Hide(view);
		rows.clear();
		carry::Check();  // anything taken off or picked up while the screen was open
	}

	void Open(bool a_fromMenu, Screen a_screen = Screen::kItems)
	{
		auto* ui = RE::UI::GetSingleton();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (open || !prisma || !ready || !ui || !player || !player->Is3DLoaded() || (!a_fromMenu && ui->GameIsPaused()) || prisma->HasAnyActiveFocus() ||
			(!a_fromMenu && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME))) {
			logger::info("Screen {} not opened: ours open {}, view ready {}, paused {}, another view focused {}", static_cast<int>(a_screen),
				open.load(), ready.load(), ui && ui->GameIsPaused(), prisma && prisma->HasAnyActiveFocus());
			return;
		}
		// Read again here, in case the menu that changed them had not saved when it closed.
		Settings::Get().Load();
		closing = false;
		open = true;
		screen = a_screen;
		opened = std::chrono::steady_clock::now();
		prisma->Show(view);
		if (!prisma->Focus(view, true)) {
			open = false;
			prisma->Hide(view);
			logger::info("Screen {} not opened: PrismaUI would not give it focus", static_cast<int>(a_screen));
			return;
		}
		logger::info("Screen {} opened, style {}, hardcore {}", static_cast<int>(a_screen), Settings::Get().inventoryStyle,
			Settings::Get().hardcore);
		if (auto* input = RE::BSInputDeviceManager::GetSingleton(); input && input->IsGamepadEnabled()) {
			Pointer(false);
		}
		if (screen == Screen::kItems) character::Begin();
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

	// How many of one of their things the player has room for. Quest items always go.
	std::int32_t Room(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, RE::TESBoundObject* a_object, std::int32_t a_count)
	{
		auto       inventory = a_holder->GetInventory([&](RE::TESBoundObject& a_other) { return &a_other == a_object; });
		const auto found = inventory.find(a_object);
		if (found != inventory.end() && found->second.second && found->second.second->IsQuestObject()) return a_count;
		return carry::Room(a_player, a_object, a_count);
	}

	// Moves a row between the player and the container.
	// Takes from their side. From an owned container that is theft, reported to the game as its own menu does,
	// except for what the player has only just put in.
	void Lift(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, RE::TESBoundObject* a_object, std::int32_t a_count,
		RE::ExtraDataList* a_extra)
	{
		if (containerMode != RE::ContainerMenu::ContainerMode::kSteal) {
			a_holder->RemoveItem(a_object, a_count, RE::ITEM_REMOVE_REASON::kRemove, a_extra, a_player);
			return;
		}
		auto&      mine = given[a_object];
		const auto back = std::min(mine, a_count);
		mine -= back;
		if (back == a_count) {
			a_holder->RemoveItem(a_object, a_count, RE::ITEM_REMOVE_REASON::kRemove, a_extra, a_player);
			return;
		}
		RE::TESForm* owner = a_holder->GetOwner();
		if (!owner) {
			if (auto* cell = a_holder->GetParentCell()) owner = cell->GetOwner();
		}
		if (back > 0) a_holder->RemoveItem(a_object, back, RE::ITEM_REMOVE_REASON::kRemove, a_extra, a_player);
		const auto taken = a_count - back;
		a_holder->RemoveItem(a_object, taken, RE::ITEM_REMOVE_REASON::kSteal, a_extra, a_player);
		a_player->PlayPickUpSound(a_object, true, false);
		a_player->StealAlarm(a_holder, a_object, taken, a_object->GetGoldValue() * taken, owner, true);
	}

	// One try at their pockets, rolled by the game. It hands out the skill and, on a failure, the message and the
	// consequences; all that is left here is to move the thing, or to shut the screen.
	void Pick(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, const Row& a_row, std::int32_t a_count, bool a_take)
	{
		auto*              object = a_row.object;
		RE::TESObjectREFR* from = a_take ? a_holder : static_cast<RE::TESObjectREFR*>(a_player);
		auto       inventory = from->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == object; });
		const auto found = inventory.find(object);
		auto*      victim = a_holder->As<RE::Actor>();
		if (!victim || found == inventory.end() || !found->second.second) {
			Send("That item has changed. Try again.");
			return;
		}
		auto* entry = found->second.second.get();
		if (!a_take && (entry->IsQuestObject() || (a_row.extra && (a_row.extra->HasType(RE::ExtraDataType::kWorn) ||
															   a_row.extra->HasType(RE::ExtraDataType::kWornLeft))))) {
			Send(entry->IsQuestObject() ? "You can't give away a quest item." : "Unequip it first.");
			return;
		}
		const auto value = victim->GetStealValue(entry, static_cast<std::uint32_t>(a_count), a_take);
		if (!a_player->AttemptPickpocket(a_holder, entry, a_count, a_take)) {
			Close();
			return;
		}
		if (a_take) {
			auto* owner = victim->GetOwner();
			a_player->PlayPickUpSound(object, true, false);
			a_holder->RemoveItem(object, a_count, RE::ITEM_REMOVE_REASON::kSteal, a_row.extra, a_player);
			object->HandleRemoveItemFromContainer(a_holder);
			if (object->Is(RE::FormType::Ammo)) victim->ClearExtraArrows();
			a_player->StealAlarm(a_holder, object, a_count, static_cast<std::int32_t>(value), owner, true);
		} else {
			a_player->RemoveItem(object, a_count, RE::ITEM_REMOVE_REASON::kStoreInContainer, a_row.extra, a_holder);
			object->HandleRemoveItemFromContainer(a_player);
			// Poisoned: a poison slipped into a pocket takes effect there and then.
			auto* poison = object->As<RE::AlchemyItem>();
			auto* perk = RE::TESForm::LookupByID<RE::BGSPerk>(0x105F28);
			if (poison && poison->IsPoison() && perk && a_player->HasPerk(perk)) {
				if (auto* caster = a_player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
					caster->CastSpellImmediate(poison, false, victim, 1.0f, false, 0.0f, a_player);
					a_holder->RemoveItem(object, a_count, RE::ITEM_REMOVE_REASON::kRemove, nullptr, nullptr);
				}
			}
		}
		Send();
	}

	void Move(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder, const Row& a_row, std::int32_t a_count, bool a_take, bool a_placed = false)
	{
		auto* object = a_row.object;
		if (a_take) {
			const auto room = a_placed ? a_count : Room(a_player, a_holder, object, a_count);
			if (Picking()) {
				if (room > 0) Pick(a_player, a_holder, a_row, room, true);
				else Send("You have no room for that.");
				return;
			}
			if (room > 0) Lift(a_player, a_holder, object, room, a_row.extra);
			Send(room == a_count ? "" : room > 0 ? "You only had room for some." : "You have no room for that.");
			return;
		}
		if (Picking()) {
			Pick(a_player, a_holder, a_row, a_count, false);
			return;
		}
		auto       inventory = a_player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == object; });
		const auto found = inventory.find(object);
		if (found == inventory.end() || found->second.second->IsQuestObject()) {
			Send("You can't give away a quest item.");
			return;
		}
		const bool follower = containerMode == RE::ContainerMenu::ContainerMode::kNPCMode;
		if (follower) {
			auto* actor = a_holder->As<RE::Actor>();
			if (actor) {
				auto*       values = actor->AsActorValueOwner();
				const float after = values->GetActorValue(RE::ActorValue::kInventoryWeight) + object->GetWeight() * static_cast<float>(a_count);
				if (after > values->GetActorValue(RE::ActorValue::kCarryWeight)) {
					Send("They can't carry that much.");
					return;
				}
			}
		}
		a_player->RemoveItem(object, a_count, follower ? RE::ITEM_REMOVE_REASON::kStoreInTeammate : RE::ITEM_REMOVE_REASON::kStoreInContainer,
			a_row.extra, a_holder);
		if (containerMode == RE::ContainerMenu::ContainerMode::kSteal) given[object] += a_count;
		Send();
	}

	// Everything on their side. Rows are read once: each removal leaves the others' own data in place.
	bool TakeAll(RE::PlayerCharacter* a_player, RE::TESObjectREFR* a_holder)
	{
		bool all = true;
		for (const auto& row : rows) {
			const auto room = carry::Big(row.object) ? 0 : Room(a_player, a_holder, row.object, row.count);
			all = all && room == row.count;
			if (room > 0) a_holder->RemoveItem(row.object, room, RE::ITEM_REMOVE_REASON::kRemove, row.extra, a_player);
		}
		return all;
	}

	void Cast(RE::PlayerCharacter* a_player, RE::ActorEquipManager* a_equip, const std::string& a_verb, RE::TESForm* a_form)
	{
		if (a_verb == "favourite") {
			if (auto* favourites = RE::MagicFavorites::GetSingleton()) {
				bool on = false;
				for (auto* form : favourites->spells) {
					on = on || form == a_form;
				}
				if (on) {
					favourites->RemoveFavorite(a_form);
				} else {
					favourites->SetFavorite(a_form);
				}
			}
			return;
		}
		if (auto* shout = a_form->As<RE::TESShout>()) {
			a_equip->EquipShout(a_player, shout);
		} else if (auto* spell = a_form->As<RE::SpellItem>()) {
			const auto slot = a_verb == "left" ? 0x13F43 : a_verb == "right" ? 0x13F42 : 0x25BEE;
			a_equip->EquipSpell(a_player, spell, RE::TESForm::LookupByID<RE::BGSEquipSlot>(slot));
		}
	}

	// "equip:12:00012EB7" from the view.
	bool reading = false;  // the game's book is open over where our screen was

	// A spell tome is learned and used up, as in the game. Anything else opens in the game's book.
	void Read(RE::PlayerCharacter* a_player, RE::TESObjectBOOK* a_book, const Row& a_row)
	{
		if (a_book->TeachesSpell()) {
			auto* spell = a_book->GetSpell();
			if (!spell || a_player->HasSpell(spell)) {
				Send("You already know that spell.");
				return;
			}
			a_book->Read(a_player);
			if (!a_player->HasSpell(spell)) {
				a_player->AddSpell(spell);
			}
			if (!a_player->HasSpell(spell)) {
				Send("You couldn't learn that.");
				return;
			}
			const auto name = game::Clean(spell->GetName());
			a_player->RemoveItem(a_book, 1, RE::ITEM_REMOVE_REASON::kRemove, a_row.extra, nullptr);
			Send("Learned: " + name + ".");
			return;
		}
		RE::BSString text;
		static_cast<RE::TESDescription*>(a_book)->GetDescription(text, a_book);
		a_book->Read(a_player);  // marks it read, and teaches what a skill book teaches
		Close();
		reading = true;
		// The game's own "open this book", which the library declares but does not provide.
		using OpenBook = void(const RE::BSString&, const RE::ExtraDataList*, RE::TESObjectREFR*, RE::TESObjectBOOK*,
			const RE::NiPoint3&, const RE::NiMatrix3&, float, bool);
		static REL::Relocation<OpenBook*> openBook{ RELOCATION_ID(50122, 51053) };
		openBook(text, a_row.extra, nullptr, a_book, RE::NiPoint3{}, RE::NiMatrix3{}, 1.0f, true);
	}

	bool SlotsShown() { return Settings::Get().hardcore || HasIED(); }

	// Shows where a thing can go and what each place would cost, for the player to choose.
	bool InHand(RE::TESBoundObject* a_object)
	{
		const auto* armor = a_object->As<RE::TESObjectARMO>();
		return a_object->Is(RE::FormType::Weapon) || a_object->Is(RE::FormType::Light) || (armor && armor->IsShield());
	}

	void Offer(std::size_t a_index, const Row& a_row, const std::string& a_from, const std::vector<carry::Plan>& a_plans)
	{
		const auto name = [](RE::FormID a_id) {
			const auto* form = RE::TESForm::LookupByID(a_id);
			return form ? game::Clean(form->GetName()) : std::string{};
		};
		const auto joined = [&](const std::vector<RE::FormID>& a_ids) {
			std::string out;
			for (const auto id : a_ids) out += (out.empty() ? "" : ", ") + name(id);
			return json::Str(out);
		};
		auto*      player = RE::PlayerCharacter::GetSingleton();
		const bool theirs = a_from == "them" || a_from == "shop";
		std::string list;
		for (const auto& plan : a_plans) {
			std::vector<RE::FormID> drops;
			for (const auto& drop : plan.drops) drops.push_back(drop.id);
			std::string notes;
			const auto  note = [&](const std::string& a_text) { notes += (notes.empty() ? "" : ",") + json::Str(a_text); };
			for (const auto& [id, to] : plan.stows) note(name(id) + " is stowed: " + to);
			for (const auto& [id, to] : plan.moves) note(name(id) + " moves to: " + to);
			if (plan.other) note(name(plan.other) + " goes to your other hand");
			for (const auto id : plan.pack) note(name(id) + " goes to your inventory");
			list += std::format(R"({}{{"to":"{}","t":{},"drops":{},"off":{},"notes":[{}],"slow":{},"note":{},"self":{}}})", list.empty() ? "" : ",", plan.to, json::Str(plan.text), joined(drops),
				joined(plan.off), notes, theirs ? carry::SlowedAfter(player, a_row.object, plan) : 0, json::Str(plan.note), json::Bool(plan.self));
		}
		const auto body = std::format(R"({{"k":{},"id":"{:08X}","from":"{}","n":{},"t":[{}]}})", a_index, a_row.object->GetFormID(), a_from, json::Str(Named(a_row, 1)), list);
		prisma->InteropCall(view, "inventoryMoves", body.c_str());
	}

	// Does what was offered.
	void Put(RE::PlayerCharacter* a_player, RE::ActorEquipManager* a_equip, const Row& a_row, const std::string& a_from, const std::string& a_to)
	{
		auto*      object = a_row.object;
		const auto slot = [](bool a_left) { return RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? 0x13F43 : 0x13F42); };
		const bool worn = a_row.extra && (a_row.extra->HasType(RE::ExtraDataType::kWorn) || a_row.extra->HasType(RE::ExtraDataType::kWornLeft));
		const bool wasLeft = worn && a_row.extra->HasType(RE::ExtraDataType::kWornLeft) && (a_from == "L" || !a_row.extra->HasType(RE::ExtraDataType::kWorn));
		const bool theirs = a_from == "them" || a_from == "shop";
		// A copy with a history of its own keeps its list when it leaves the hand. A plain one does not.
		auto*      extra = !worn || Distinct(a_row.extra) ? a_row.extra : nullptr;
		const auto out = [&](RE::TESBoundObject* a_object, RE::ExtraDataList* a_extra, bool a_left) {
			a_equip->UnequipObject(a_player, a_object, a_extra, 1, OneHanded(a_object) ? slot(a_left) : nullptr, false, false, true, true);
		};
		if (a_to == "drop") {
			auto       inventory = a_player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == object; });
			const auto found = inventory.find(object);
			if (theirs || found == inventory.end() || found->second.second->IsQuestObject()) {
				Send("You can't drop a quest item.");
				return;
			}
			const auto* state = a_player->AsActorState();
			logger::info("Dropping {:08X} from {}, worn {}, weapons out {}", object->GetFormID(), a_from, worn, state && state->IsWeaponDrawn());
			if (worn && InHand(object)) {
				// The game has to be running for this, so the inventory closes and you see it fall.
				carry::LetGo(a_player, object, wasLeft);
				Close();
				return;
			}
			if (worn) out(object, a_row.extra, wasLeft);
			else carry::Forget(object->GetFormID(), a_from);
			a_player->RemoveItem(object, 1, RE::ITEM_REMOVE_REASON::kDropping, extra, nullptr);
			logger::info("Dropped");
			character::Changed(InHand(object));
			Send("Dropped: " + game::Clean(object->GetName()) + ".");
			return;
		}
		if (a_to == "pack") {
			carry::Forget(object->GetFormID(), a_from);
			Send();
			return;
		}
		const auto count = object->Is(RE::FormType::Ammo) ? Settings::Get().hardcore ? std::min<std::int32_t>(a_row.count, rules::kArrows) : a_row.count : 1;
		const auto plans = a_to.starts_with("swap") ? carry::Swaps(a_player, object, count) : carry::Plans(a_player, object, theirs ? "them" : a_from, SlotsShown());
		const auto plan = std::ranges::find_if(plans, [&](const carry::Plan& a_plan) { return a_plan.to == a_to; });
		if (plan == plans.end()) {
			Send("That has changed. Try again.");
			return;
		}
		if (a_from == "shop" && Price(a_row, true) > a_player->GetGoldAmount()) {
			Send("You can't afford that.");
			return;
		}
		logger::info("Moving {:08X} from {} to {}, dropping {}", object->GetFormID(), a_from, a_to, plan->drops.size());
		carry::Begin(a_player, *plan);
		if (a_from == "shop") {
			Buy(a_player, a_row, count, true);
		} else if (a_from == "them") {
			const auto holder = target.get();
			if (!holder) return;
			Move(a_player, holder.get(), a_row, count, true, true);
		}
		if (theirs) extra = nullptr;
		// The two hands change over.
		auto*              other = plan->other ? RE::TESForm::LookupByID<RE::TESBoundObject>(plan->other) : nullptr;
		RE::ExtraDataList* otherExtra = nullptr;
		if (other) {
			auto       inventory = a_player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == other; });
			const auto found = inventory.find(other);
			const auto type = a_from == "R" ? RE::ExtraDataType::kWornLeft : RE::ExtraDataType::kWorn;
			if (found != inventory.end() && found->second.second && found->second.second->extraLists) {
				for (auto* list : *found->second.second->extraLists) {
					if (list && list->HasType(type)) otherExtra = list;
				}
			}
			const bool keeps = otherExtra && Distinct(otherExtra);
			out(other, otherExtra, a_from == "R");
			if (!keeps) otherExtra = nullptr;
		}
		if (worn && !theirs) out(object, a_row.extra, wasLeft);
		if (plan->hand) {
			a_equip->EquipObject(a_player, object, extra, 1, OneHanded(object) ? slot(plan->hand == 2) : nullptr, false, false, true, true);
		} else if (plan->to == "wear") {
			a_equip->EquipObject(a_player, object, extra, 1, nullptr, false, false, true, true);
		}
		if (other) a_equip->EquipObject(a_player, other, otherExtra, 1, slot(a_from == "L"), false, false, true, true);
		character::Changed(InHand(object));
		if (screen == Screen::kItems && carry::LettingGo()) {
			Close();
			return;
		}
		if (!theirs || plan->hand || plan->to == "wear") Send();
	}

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

		if (screen == Screen::kFavourites) {
			if (verb == "pairset") {
				Send(pairs::Set(player));
				return;
			}
			if (verb == "pairuse") {
				Send(pairs::Use(player, static_cast<std::uint32_t>(index), true));
				return;
			}
			if (verb == "pairdel") {
				pairs::Remove(static_cast<std::uint32_t>(index));
				Send("Pair removed.");
				return;
			}
			if (verb == "towheel") {
				Close();
				favourites::ShowWheel();
				return;
			}
			if (verb == "setdefault") {
				Settings::Get().SetFavView(Settings::Get().favView == 1 ? 0 : 1);
				Send();
				return;
			}
		}

		// Read afresh, and act only if that row is still the thing the player chose.
		const auto holder = target.get();
		if (screen == Screen::kFavourites) {
			GatherFavourites(player);
		} else if (screen == Screen::kMagic) {
			GatherMagic(player);
		} else if (screen == Screen::kContainer) {
			if (!holder) {
				Close();
				return;
			}
			const bool take = verb.starts_with("take") || verb == "moveto";
			Gather(player, take ? holder.get() : static_cast<RE::TESObjectREFR*>(player), take);
		} else if (screen == Screen::kTrade) {
			if (!holder) {
				Close();
				return;
			}
			if (verb == "buy" || verb == "moveto") {
				GatherWares(player);
			} else {
				Gather(player, player);
				PriceMine(player);
			}
		} else {
			Gather(player, player);
		}
		if (verb == "takeall" && screen == Screen::kContainer) {
			// One press never commits a pile of thefts.
			if (containerMode != RE::ContainerMenu::ContainerMode::kSteal && !Picking()) {
				Send(TakeAll(player, holder.get()) ? "Taken." : Settings::Get().hardcore ? "Taken. Weapons and armour are left for you to choose where they go." : "Taken what you had room for.");
			}
			return;
		}
		if (index >= rows.size() || rows[index].form->GetFormID() != form) {
			Send("That item has changed. Try again.");
			return;
		}
		const Row row = rows[index];
		// Where from, and where to: "moveto:k:id:from:to".
		const auto  third = a_command.find(':', second + 1);
		const auto  fourth = third == std::string::npos ? third : a_command.find(':', third + 1);
		const auto  from = third == std::string::npos ? std::string{} : a_command.substr(third + 1, fourth == std::string::npos ? fourth : fourth - third - 1);
		const auto  to = fourth == std::string::npos ? std::string{} : a_command.substr(fourth + 1);
		if (verb == "moveto" && row.object) {
			Put(player, equip, row, from, to);
			return;
		}
		if (row.object && ((screen == Screen::kContainer && verb.starts_with("take") && !Picking()) || (screen == Screen::kTrade && verb == "buy")) &&
			(carry::Big(row.object) || (carry::Rowed(row.object) && carry::Room(player, row.object, 1) <= 0))) {
			const auto plans = carry::Rowed(row.object) ? carry::Swaps(player, row.object, row.object->Is(RE::FormType::Ammo) ? row.count : 1) : carry::Plans(player, row.object, "them", true);
			if (plans.empty()) {
				Send(carry::WhyNot(row.object) + ".");
			} else {
				Offer(index, row, screen == Screen::kTrade ? "shop" : "them", plans);
			}
			return;
		}
		if (screen == Screen::kMagic || (screen == Screen::kFavourites && !row.object)) {
			Cast(player, equip, verb, row.form);
			Send();
			return;
		}
		if (screen == Screen::kContainer) {
			if (verb == "take" || verb == "takeone" || verb == "store" || verb == "storeone") {
				Move(player, holder.get(), row, verb == "takeone" || verb == "storeone" ? 1 : row.count, verb.starts_with("take"));
			}
			return;
		}
		if (screen == Screen::kTrade) {
			const auto asked = third == std::string::npos ? 1 : std::atoi(a_command.c_str() + third + 1);
			const auto count = std::clamp<std::int32_t>(asked, 1, row.count);
			if (verb == "buy") {
				Buy(player, row, count);
			} else if (verb == "sell") {
				Sell(player, row, count);
			}
			return;
		}
		auto*     object = row.object;
		const bool right = row.extra && row.extra->HasType(RE::ExtraDataType::kWorn);
		const bool left = row.extra && row.extra->HasType(RE::ExtraDataType::kWornLeft);
		const auto slot = [](bool a_left) { return RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? 0x13F43 : 0x13F42); };

		if (auto* book = verb == "read" ? object->As<RE::TESObjectBOOK>() : nullptr) {
			Read(player, book, row);
			return;
		}
		if ((verb == "equip" || verb == "right" || verb == "left") && (Equippable(object) || Consumable(object))) {
			const RE::BGSEquipSlot* hand = verb == "right" ? slot(false) : verb == "left" ? slot(true) : nullptr;
			// The game asks, or says why not, in a box of its own. Once is enough.
			if (const auto* potion = object->As<RE::AlchemyItem>(); potion && potion->IsPoison() && messages::Waiting()) return;
			// Applied at once, not queued: the game is paused.
			equip->EquipObject(player, object, row.extra, 1, hand, false, false, true, true);
			character::Changed(InHand(object));
		} else if (verb == "move" || verb == "hold" || verb == "shift") {
			// Move: everywhere it can go. Hold: out of its slot and into use. Shift: everywhere else, or let go of.
			auto       plans = carry::Plans(player, object, from, SlotsShown());
			const auto used = [](const carry::Plan& a_plan) { return a_plan.hand != 0 || a_plan.to == "wear"; };
			const bool slotted = from != "pack" && from != "R" && from != "L" && !right && !left;
			std::ranges::stable_partition(plans, used);
			if (verb == "hold") std::erase_if(plans, [&](const carry::Plan& a_plan) { return !used(a_plan); });
			if (verb == "shift") {
				if (slotted) std::erase_if(plans, used);
				if (slotted && !Settings::Get().hardcore) plans.push_back({ "pack", "Back to your inventory" });
				auto       inventory = player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == object; });
				const auto found = inventory.find(object);
				if (found != inventory.end() && !found->second.second->IsQuestObject()) plans.push_back({ "drop", "Drop it" });
			}
			if (plans.empty()) {
				Send("There is nowhere else for it.");
				return;
			}
			if (verb == "hold" && plans.size() == 1 && plans.front().drops.empty()) {
				const auto to = plans.front().to;
				Put(player, equip, row, from, to);
				return;
			}
			// The slots have to be on show to be chosen from.
			if (HasIED() && (sheet < 0 ? Settings::Get().inventorySlots : sheet) != 1) {
				sheet = 1;
				Send();
			}
			Offer(index, row, from, plans);
			return;
		} else if (verb == "unequip" && !right && !left) {
			carry::Forget(object->GetFormID(), from);
		} else if (verb == "unequip") {
			if (!carry::CanStow(player, object)) {
				const auto why = object->Is(RE::FormType::Armor) && !object->As<RE::TESObjectARMO>()->IsShield() ? "You have nowhere to put it. Drop it instead." : "You have no free slot to stow it. Drop it, or free a slot.";
				RE::SendHUDMessage::ShowHUDMessage(why);
				Send(why);
				return;
			}
			const RE::BGSEquipSlot* hand = OneHanded(object) ? slot(left && !right) : nullptr;
			equip->UnequipObject(player, object, row.extra, 1, hand, false, false, true, true);
			character::Changed(InHand(object));
		} else if (verb == "drop") {
			const auto name = game::Clean(object->GetName());
			auto       inventory = player->GetInventory([&](RE::TESBoundObject& a_object) { return &a_object == object; });
			const auto found = inventory.find(object);
			if (found == inventory.end() || found->second.second->IsQuestObject()) {
				Send("You can't drop a quest item.");
				return;
			}
			if ((right || left) && InHand(object)) {
				carry::LetGo(player, object, left && !right);
				if (screen == Screen::kItems) Close();
				else Send();
				return;
			}
			// One at a time, as a single press.
			player->RemoveItem(object, 1, RE::ITEM_REMOVE_REASON::kDropping, row.extra, nullptr);
			if (right || left) character::Changed(InHand(object));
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
		const auto which = open ? screen : wanted;
		Close();
		if (which == Screen::kFavourites) {
			favourites::ShowGameList();
			return;
		}
		skipNext = true;
		if (which == Screen::kContainer) {
			if (const auto holder = target.get()) {
				RE::ContainerMenu::OpenMenu(holder.get(), containerMode);
			}
		} else if (which == Screen::kTrade) {
			const auto holder = target.get();
			if (auto* merchant = holder ? holder->As<RE::Actor>() : nullptr) {
				RE::BarterMenu::OpenMenu(merchant);
			}
		} else {
			Queue(which == Screen::kMagic ? RE::MagicMenu::MENU_NAME : RE::InventoryMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kShow);
		}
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
			if (!a_event) {
				return RE::BSEventNotifyControl::kContinue;
			}
			const auto& settings = Settings::Get();
			Screen      which;
			bool        on;
			std::string_view name;
			if (a_event->menuName == RE::InventoryMenu::MENU_NAME) {
				which = Screen::kItems;
				on = settings.inventory;
				name = RE::InventoryMenu::MENU_NAME;
			} else if (a_event->menuName == RE::MagicMenu::MENU_NAME) {
				which = Screen::kMagic;
				on = settings.magicMenu;
				name = RE::MagicMenu::MENU_NAME;
			} else if (a_event->menuName == RE::ContainerMenu::MENU_NAME) {
				which = Screen::kContainer;
				on = settings.containerMenu;
				name = RE::ContainerMenu::MENU_NAME;
			} else if (a_event->menuName == RE::BarterMenu::MENU_NAME) {
				which = Screen::kTrade;
				on = settings.tradeMenu;
				name = RE::BarterMenu::MENU_NAME;
			} else {
				// Back to the list once the book is put down.
				if (a_event->menuName == RE::BookMenu::MENU_NAME && !a_event->opening && std::exchange(reading, false)) {
					SKSE::GetTaskInterface()->AddTask([]() { Open(true, Screen::kItems); });
				}
				return RE::BSEventNotifyControl::kContinue;
			}
			logger::info("{} {}: wanted {}, view ready {}, ours open {}, another view focused {}, taking over {}", name,
				a_event->opening ? "opening" : "closed", on, ready.load(), open.load(), prisma && prisma->HasAnyActiveFocus(), takeOver);
			if (a_event->opening) {
				if (std::exchange(skipNext, false)) {
					logger::info("{} left to the game, as asked", name);
					return RE::BSEventNotifyControl::kContinue;
				}
				// Only take over when our screen can really open; otherwise the game's is left alone.
				if (on && prisma && ready && !open && !prisma->HasAnyActiveFocus()) {
					if (which == Screen::kContainer) {
						const auto mode = RE::ContainerMenu::GetContainerMode();
						RE::NiPointer<RE::TESObjectREFR> ref;
						if (!RE::TESObjectREFR::LookupByHandle(RE::ContainerMenu::GetTargetRefHandle(), ref)) {
							logger::info("{} left to the game: mode {}, no target found", name, static_cast<int>(mode));
							return RE::BSEventNotifyControl::kContinue;
						}
						containerMode = mode;
						given.clear();
						target = ref->GetHandle();
					}
					if (which == Screen::kTrade) {
						RE::NiPointer<RE::TESObjectREFR> ref;
						RE::TESObjectREFR::LookupByHandle(RE::BarterMenu::GetTargetRefHandle(), ref);
						auto* merchant = ref ? ref->As<RE::Actor>() : nullptr;
						if (!merchant || merchant->IsPlayerRef()) {
							logger::info("{} left to the game: no merchant found", name);
							return RE::BSEventNotifyControl::kContinue;
						}
						target = merchant->GetHandle();
						trade = {};
						Meet(merchant);
						takeOver = true;
						wanted = which;
						// Left open, unseen, until the game has worked out its prices. Watch closes it.
						if (const auto menu = RE::UI::GetSingleton()->GetMenu(name); menu && menu->uiMovie) {
							menu->uiMovie->SetVisible(false);
						}
						watching = 1;
						return RE::BSEventNotifyControl::kContinue;
					}
					takeOver = true;
					wanted = which;
					Queue(name, RE::UI_MESSAGE_TYPE::kHide);
					if (which != Screen::kContainer) {
						Queue(RE::TweenMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
					}
				}
			} else if (takeOver && which == wanted) {
				takeOver = false;
				watching = 0;
				SKSE::GetTaskInterface()->AddTask([which]() {
					Open(true, which);
					if (!open) {
						ShowGameMenu();
					}
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// The game's own barter menu, for the moment it is open behind ours.
	struct Watch
	{
		static void Thunk(RE::BarterMenu* a_menu, float a_interval, std::uint32_t a_time)
		{
			original(a_menu, a_interval, a_time);
			if (watching == 0) return;
			if (Learn(a_menu) || ++watching > 20) {
				watching = 0;
				Settle(a_menu);
				Queue(RE::BarterMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;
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
				if (open && event->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
					Pointer(false);
				} else if (open && event->GetDevice() == RE::INPUT_DEVICE::kMouse) {
					Pointer(true);
				}
				if (const auto* button = event->AsButtonEvent()) {
					Button(button);
				} else if (const auto* stick = event->AsThumbstickEvent(); stick && open) {
					if (stick->IsLeft()) {
						Stick(stick->xValue, stick->yValue);
					} else {
						character::Stick(stick->xValue, stick->yValue);
					}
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
				SKSE::GetTaskInterface()->AddTask([]() {
					if (!open) {
						Open(false);
					} else if (!Wait()) {
						Close();
					}
				});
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
				SKSE::GetTaskInterface()->AddTask([]() {
					if (!Wait()) Close();
				});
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
		icons::Attach(icons::kMenus, [](const std::string& a_pictures) {
			if (!ready) {
				return false;
			}
			prisma->InteropCall(view, "itemPictures", a_pictures.c_str());
			return true;
		});
		prisma->RegisterJSListener(view, "inventoryAction", [](const char* a_argument) {
			std::string command = a_argument ? a_argument : "";
			SKSE::GetTaskInterface()->AddTask([command]() {
				if (command.starts_with("log:")) {
					logger::info("Page: {}", command.substr(4));
				} else if (command.starts_with("turn:")) {
					character::Turn(std::clamp(std::strtof(command.c_str() + 5, nullptr), -1.0f, 1.0f));
				} else if (command.starts_with("zoom:")) {
					character::Zoom(command[5] == '-' ? -1.0f : 1.0f);
				} else if (command == "close") {
					if (!Wait()) Close();
				} else if (command.starts_with("box:")) {
					messages::Answer(std::atoi(command.c_str() + 4));
				} else if (command == "vanilla") {
					ShowGameMenu();
				} else if (command.starts_with("place:")) {
					// "place:key:x,y,turned"
					unsigned long long key = 0;
					int                x = 0, y = 0, turned = 0;
					auto*              player = RE::PlayerCharacter::GetSingleton();
					if (open && player && sscanf_s(command.c_str(), "place:%llu:%d,%d,%d", &key, &x, &y, &turned) == 4) {
						Send(carry::Place(player, key, x, y, turned != 0) ? "" : "It does not fit there.");
					}
				} else if (command == "slots:classic" || command == "slots:ied") {
					sheet = command == "slots:ied" ? 1 : 0;
					Send();
				} else {
					Act(command);
				}
			});
		});
		REL::Relocation<std::uintptr_t> barter{ RE::VTABLE_BarterMenu[0] };
		Watch::original = barter.write_vfunc(0x5, Watch::Thunk);
		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(Keys::Get());
		}
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(Menus::Get());
		}
	}

	// Survival Mode is part of the game, and may be on or off.
	bool Survival()
	{
		static const auto switches = []() {
			std::vector<const RE::TESGlobal*> found;
			if (auto* data = RE::TESDataHandler::GetSingleton()) {
				for (const auto* global : data->GetFormArray<RE::TESGlobal>()) {
					const std::string_view name = global && global->GetFormEditorID() ? global->GetFormEditorID() : "";
					if (name == "Survival_ModeEnabled" || name == "Survival_ModeEnabledShared") found.push_back(global);
				}
			}
			logger::info("Survival Mode: {} switches found", found.size());
			return found;
		}();
		return std::ranges::any_of(switches, [](const RE::TESGlobal* a_global) { return a_global->value != 0.0f; });
	}

	bool Distinct(RE::ExtraDataList* a_list)
	{
		using Type = RE::ExtraDataType;
		for (const auto type : { Type::kHealth, Type::kEnchantment, Type::kTextDisplayData, Type::kWorn, Type::kWornLeft, Type::kPoison, Type::kHotkey, Type::kSoul }) {
			if (a_list->HasType(type)) return true;
		}
		return false;
	}

	bool IsOpen() { return open; }

	void Box(const std::string& a_box)
	{
		if (!prisma || !ready) return;
		prisma->InteropCall(view, "inventoryBox", a_box.c_str());
		// What was agreed to may have used something up or changed a weapon.
		if (a_box == "null" && open) Send();
	}

	void Tick()
	{
		if (closing && !character::Settling() && closing.exchange(false)) SKSE::GetTaskInterface()->AddTask([]() { Close(); });
	}

	void ShowPointer(bool a_show) { Pointer(a_show); }

	bool CanOpenFavourites() { return prisma && ready && !open && !prisma->HasAnyActiveFocus(); }

	bool OpenFavourites()
	{
		if (CanOpenFavourites()) Open(true, Screen::kFavourites);
		return open && screen == Screen::kFavourites;
	}

	void Reset()
	{
		reading = false;
		takeOver = skipNext = false;
		watching = 0;
		Close();
	}
}
