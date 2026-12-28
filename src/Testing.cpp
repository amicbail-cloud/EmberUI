#include "Testing.h"

#include "Game.h"

#include <random>

namespace
{
	std::atomic_int                  asked = 0;
	std::vector<RE::ObjectRefHandle> placed;  // everything put down since the game was loaded

	struct Thing
	{
		const char*  name;
		RE::FormID   id;  // in Skyrim.esm, for when the name is not found, as in another language
		std::int32_t count{ 1 };
	};

	constexpr Thing kLeatherThings[]{ { "Leather Armor", 0x3619E }, { "Leather Helmet", 0x13922 }, { "Leather Bracers", 0x13921 }, { "Leather Boots", 0x13920 } };

	constexpr Thing kSteelThings[]{ { "Steel Armor", 0x13952 }, { "Steel Helmet", 0x13954 }, { "Steel Nordic Gauntlets", 0x13953 }, { "Steel Cuffed Boots", 0x13951 } };

	// One for each place on the body.
	constexpr Thing kSlotThings[]{ { "Iron Sword", 0x12EB7 }, { "Steel War Axe", 0x13983 }, { "Iron Dagger", 0x1397E }, { "Steel Dagger", 0x13986 },
		{ "Steel Greatsword", 0x13987 }, { "Staff of Flames", 0x29B73 }, { "Hunting Bow", 0x13985 }, { "Steel Shield", 0x13955 }, { "Iron Arrow", 0x1397D, 30 } };

	// More of each kind, to be asked about once the places are full.
	constexpr Thing kExtraThings[]{ { "Steel Sword", 0x13989 }, { "Iron Sword", 0x12EB7 }, { "Steel Mace", 0x13988 }, { "Steel Battleaxe", 0x13984 }, { "Crossbow", 0 }, { "Iron Shield", 0x12EB6 },
		{ "Torch", 0x1D4EC }, { "Steel Arrow", 0x1397F, 30 } };

	constexpr Thing kChestThings[]{ { "Potion of Minor Healing", 0x3EADD, 5 }, { "Potion of Minor Magicka", 0x3EADE, 5 }, { "Potion of Minor Stamina", 0x39BE8, 5 },
		{ "Iron Ingot", 0x5ACE4, 10 }, { "Steel Ingot", 0x5ACE5, 10 }, { "Leather", 0xDB5D2, 10 }, { "Leather Strips", 0x800E4, 10 }, { "Firewood", 0x6F993, 5 },
		{ "Blue Mountain Flower", 0x77E1C, 6 }, { "Wheat", 0x4B0BA, 6 }, { "Giant's Toe", 0x3AD64, 3 }, { "Butterfly Wing", 0x727DE, 3 }, { "Grand Soul Gem", 0, 2 },
		{ "Petty Soul Gem", 0, 2 }, { "Salt Pile", 0x34CDF, 6 }, { "Venison", 0x669A2, 4 }, { "Raw Beef", 0x65C99, 4 }, { "Cabbage", 0x64B3F, 4 }, { "Potato", 0x64B41, 4 },
		{ "Red Apple", 0x64B2E, 4 }, { "Garlic", 0x34D22, 4 }, { "Leek", 0x669A4, 4 }, { "Spell Tome: Flames", 0x9CD51 }, { "Spell Tome: Healing", 0x9CD53 },
		{ "Spell Tome: Fireball", 0xA2706 }, { "Ruby", 0x63B42, 2 }, { "Gold Ring", 0x1CF2B }, { "Steel Sword", 0x13989 }, { "Leather Armor", 0x3619E },
		{ "Weak Poison", 0x3A5A4, 2 }, { "Iron Arrow", 0x1397D, 120 }, { "Steel Arrow", 0x1397F, 20 }, { "Orcish Arrow", 0x139BB, 20 }, { "Dwarven Arrow", 0x139BC, 20 }, { "Elven Arrow", 0x139BD, 20 },
		{ "Glass Arrow", 0x139BE, 20 }, { "Ebony Arrow", 0x139BF, 20 }, { "Daedric Arrow", 0x139C0, 20 }, { "Ancient Nord Arrow", 0x34182, 20 }, { "Falmer Arrow", 0x38341, 20 }, { "Steel Bolt", 0, 20 } };

	bool Plain(RE::TESBoundObject* a_object)
	{
		if (!a_object->GetPlayable()) return false;
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) return !weapon->IsBound() && (weapon->IsStaff() || !weapon->formEnchanting);
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) return !armor->formEnchanting;
		return true;
	}

	// By name among the game's own things, the oldest of any that share it.
	RE::TESBoundObject* Find(const Thing& a_thing)
	{
		static std::unordered_map<std::string, RE::TESBoundObject*> known;
		if (const auto found = known.find(a_thing.name); found != known.end()) return found->second;
		auto*               data = RE::TESDataHandler::GetSingleton();
		RE::TESBoundObject* best = nullptr;
		const auto          look = [&]<class T>(T*) {
			for (auto* form : data->GetFormArray<T>()) {
				if (!form || !form->GetName() || std::string_view(form->GetName()) != a_thing.name || !Plain(form)) continue;
				const auto* file = form->GetFile(0);
				const auto  plugin = file ? std::string_view(file->fileName) : std::string_view{};
				if ((plugin == "Skyrim.esm" || plugin == "Dawnguard.esm") && (!best || form->GetFormID() < best->GetFormID())) best = form;
			}
		};
		look(static_cast<RE::TESObjectWEAP*>(nullptr));
		look(static_cast<RE::TESObjectARMO*>(nullptr));
		look(static_cast<RE::TESAmmo*>(nullptr));
		look(static_cast<RE::AlchemyItem*>(nullptr));
		look(static_cast<RE::IngredientItem*>(nullptr));
		look(static_cast<RE::TESObjectMISC*>(nullptr));
		look(static_cast<RE::TESSoulGem*>(nullptr));
		look(static_cast<RE::TESObjectBOOK*>(nullptr));
		look(static_cast<RE::TESObjectLIGH*>(nullptr));
		if (!best && a_thing.id) {
			best = RE::TESForm::LookupByID<RE::TESBoundObject>(a_thing.id);
			logger::info("Test: {} not found by name, using {:08X}: {}", a_thing.name, a_thing.id, best && best->GetName() ? best->GetName() : "nothing");
		} else if (!best) {
			logger::info("Test: {} not found", a_thing.name);
		}
		return known[a_thing.name] = best;
	}

	// Six potions and four poisons out of all the game has, no two the same.
	std::vector<RE::TESBoundObject*> Mixed()
	{
		std::vector<RE::TESBoundObject*> potions, poisons;
		for (auto* form : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::AlchemyItem>()) {
			if (!form || form->IsFood() || !form->GetPlayable() || form->GetWeight() <= 0.0f || form->GetGoldValue() <= 0) continue;
			const char* name = form->GetName();
			const char* model = form->GetModel();
			const auto* file = form->GetFile(0);
			if (!name || !*name || !model || !*model || !file || std::string_view(file->fileName) != "Skyrim.esm") continue;
			(form->IsPoison() ? poisons : potions).push_back(form);
		}
		static std::mt19937 dice{ std::random_device{}() };
		std::ranges::shuffle(potions, dice);
		std::ranges::shuffle(poisons, dice);
		potions.resize(std::min<std::size_t>(potions.size(), 6));
		poisons.resize(std::min<std::size_t>(poisons.size(), 4));
		potions.insert(potions.end(), poisons.begin(), poisons.end());
		return potions;
	}

	// A soul gem has to be full to be of use.
	RE::TESBoundObject* Full(const char* a_name)
	{
		for (auto* gem : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESSoulGem>()) {
			if (gem && gem->GetName() && std::string_view(gem->GetName()) == a_name && gem->GetContainedSoul() != RE::SOUL_LEVEL::kNone) return gem;
		}
		return nullptr;
	}

	RE::TESObjectREFR* Put(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, float a_ahead, float a_right, float a_up, RE::TESForm* a_owner)
	{
		auto* cell = a_player->GetParentCell();
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!a_object || !cell || !data) return nullptr;
		const float  way = a_player->data.angle.z;
		RE::NiPoint3 where = a_player->GetPosition();
		where.x += std::sin(way) * a_ahead + std::cos(way) * a_right;
		where.y += std::cos(way) * a_ahead - std::sin(way) * a_right;
		// On a slope, above the ground there rather than under it.
		if (float land = 0.0f; cell->IsExteriorCell() && RE::TES::GetSingleton() && RE::TES::GetSingleton()->GetLandHeight(where, land)) {
			where.z = std::max(where.z, land);
		}
		where.z += a_up;
		const auto handle = data->CreateReferenceAtLocation(a_object, where, { 0.0f, 0.0f, way }, cell, a_player->GetWorldspace(), nullptr, nullptr,
			RE::ObjectRefHandle(), false, true);
		const auto ref = handle.get();
		if (!ref) return nullptr;
		// Without an owner of its own a thing in a shop belongs to the shop.
		if (a_owner) ref->extraList.SetOwner(a_owner);
		placed.push_back(handle);
		return ref.get();
	}

	// An empty chest, whichever the game has.
	RE::TESBoundObject* Chest()
	{
		RE::TESBoundObject* any = nullptr;
		for (auto* box : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESObjectCONT>()) {
			const auto* file = box ? box->GetFile(0) : nullptr;
			if (!file || std::string_view(file->fileName) != "Skyrim.esm" || !box->GetModel() || !box->GetName() || !*box->GetName()) continue;
			std::string model = box->GetModel();
			std::ranges::transform(model, model.begin(), [](char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c + 32) : a_c; });
			if (box->numContainerObjects != 0) continue;
			if (model.find("chest") != std::string::npos) return box;
			if (!any && (model.find("barrel") != std::string::npos || model.find("sack") != std::string::npos)) any = box;
		}
		return any;
	}

	void Clear()
	{
		int gone = 0;
		for (const auto& handle : placed) {
			const auto ref = handle.get();
			if (!ref || ref->IsDeleted()) continue;
			ref->Disable();
			ref->SetDelete(true);
			++gone;
		}
		placed.clear();
		logger::info("Test: {} things cleared", gone);
		RE::SendHUDMessage::ShowHUDMessage(gone ? "Test things cleared." : "There were no test things left to clear.");
	}

	// One of each kind of message box. The last asked for comes up first.
	void Boxes()
	{
		const auto said = +[](std::uint8_t a_button) { logger::info("Test: message box answered with {}", a_button); };
		RE::MessageBoxMenu::Create("Camping\nWhat would you like to do?", said, 0, 25, 10, "Set up the tent", "Build a fire", "Cook something", "Check the weather", "Sit down for a while",
			"Pack everything away", "Settings", "Never mind");
		RE::MessageBoxMenu::Create("This bed belongs to someone else. Sleep in it anyway?", said, 0, 25, 10, "Yes", "No", "Look around first");
		RE::MessageBoxMenu::Create("You feel well rested. Your skills will improve faster for a while.", said, 0, 25, 10, "OK");
	}

	void Lay(RE::PlayerCharacter* a_player, int a_wants)
	{
		auto*                  mine = a_player->GetActorBase();
		std::vector<Thing>     things;
		if (a_wants & testing::kSlots) things.insert(things.end(), std::begin(kSlotThings), std::end(kSlotThings));
		if (a_wants & testing::kExtras) things.insert(things.end(), std::begin(kExtraThings), std::end(kExtraThings));
		if (a_wants & testing::kLeather) things.insert(things.end(), std::begin(kLeatherThings), std::end(kLeatherThings));
		if (a_wants & testing::kSteel) things.insert(things.end(), std::begin(kSteelThings), std::end(kSteelThings));
		int n = 0;
		for (const auto& thing : things) {
			auto* ref = Put(a_player, Find(thing), 110.0f + static_cast<float>(n / 6) * 55.0f, static_cast<float>(n % 6) * 45.0f - 112.0f, 25.0f, mine);
			if (ref && thing.count > 1) ref->extraList.SetCount(static_cast<std::uint16_t>(thing.count));
			if (ref) ++n;
		}
		if (a_wants & testing::kPotions) {
			for (auto* bottle : Mixed()) {
				if (Put(a_player, bottle, 110.0f + static_cast<float>(n / 6) * 55.0f, static_cast<float>(n % 6) * 45.0f - 112.0f, 25.0f, mine)) ++n;
			}
		}
		if (a_wants & testing::kOwned) {
			// Belongs to the people of Whiterun, so taking it is stealing.
			if (Put(a_player, Find({ "Gold Ring", 0x1CF2B }), 90.0f, 0.0f, 25.0f, RE::TESForm::LookupByID(0x267EA))) ++n;
		}
		if (a_wants & testing::kChest) {
			if (auto* chest = Put(a_player, Chest(), 130.0f, 190.0f, 0.0f, mine)) {
				for (const auto& thing : kChestThings) {
					const bool gem = std::string_view(thing.name).ends_with("Soul Gem");
					if (auto* object = gem ? Full(thing.name) : Find(thing)) chest->AddObjectToContainer(object, nullptr, thing.count, nullptr);
				}
				++n;
			}
		}
		if (a_wants & testing::kGold) {
			if (auto* gold = RE::TESForm::LookupByID<RE::TESBoundObject>(0xF)) a_player->AddObjectToContainer(gold, nullptr, 2000, nullptr);
			if (auto* pick = RE::TESForm::LookupByID<RE::TESBoundObject>(0xA)) a_player->AddObjectToContainer(pick, nullptr, 20, nullptr);
			RE::SendHUDMessage::ShowHUDMessage("2,000 gold and 20 lockpicks added.");
		}
		logger::info("Test: asked for {}, {} things put down", a_wants, n);
		if (n > 0) RE::SendHUDMessage::ShowHUDMessage("The test things are on the ground in front of you.");
	}
}

namespace testing
{
	void Ask(int a_wants) { asked |= a_wants; }

	void Tick()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!asked || !player || !player->Is3DLoaded()) return;
		const int wants = asked.exchange(0);
		if (wants & kClear) Clear();
		if (wants & kMessages) Boxes();
		if (wants & ~(kClear | kMessages)) Lay(player, wants);
	}

	void Reset()
	{
		asked = 0;
		placed.clear();
	}
}
