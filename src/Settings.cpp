#include "Settings.h"

#include "Rules.h"

#include "Testing.h"

#include "Icons.h"

#include <cctype>
#include <fstream>
#include <map>
#include <string>

namespace
{
	using Values = std::map<std::string, int>;  // lower-case key name -> value

	std::string Clean(std::string a_text)
	{
		const auto first = a_text.find_first_not_of(" \t\r");
		if (first == std::string::npos) {
			return {};
		}
		a_text = a_text.substr(first, a_text.find_last_not_of(" \t\r") - first + 1);
		for (auto& c : a_text) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return a_text;
	}

	// Not GetPrivateProfileInt: MCM Helper starts its file with a UTF-8 byte order mark, which stops
	// the Windows reader from finding [Main], so every choice made in the MCM was ignored.
	void Read(const std::filesystem::path& a_file, Values& a_values)
	{
		std::ifstream file(a_file);
		std::string   line;
		bool          first = true, inMain = false;
		while (std::getline(file, line)) {
			if (first && line.starts_with("\xEF\xBB\xBF")) {
				line.erase(0, 3);
			}
			first = false;
			line = Clean(line);
			if (line.starts_with('[')) {
				inMain = line == "[main]";
				continue;
			}
			const auto equals = line.find('=');
			if (!inMain || line.starts_with(';') || equals == std::string::npos) {
				continue;
			}
			a_values[Clean(line.substr(0, equals))] = std::atoi(line.c_str() + equals + 1);
		}
	}

	// Puts every MCM choice back through MCM Helper's own script functions, so its menu and its file agree with us.
	void ResetMenu(const Settings& a_defaults)
	{
		auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		if (!vm) {
			logger::warn("Reset to defaults: the script engine is not ready");
			return;
		}
		const auto set = [&](const std::string& a_key, std::int32_t a_value) {
			auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString((a_key + ":Main").c_str()), std::move(a_value));
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
			vm->DispatchStaticCall("MCM", "SetModSettingInt", args, callback);
		};

		set("iAll", Settings::kOn);
		for (const auto* part : { "Health", "Magicka", "Stamina", "Level", "CarryGold", "Clock", "Location", "Compass",
				 "Crosshair", "Equipment", "Prompt", "Enemy", "Notifications", "Sneak", "Stats" }) {
			set("i"s + part + "Show", 0);
		}
		set("iCalmDelay", a_defaults.calmDelay);
		set("iFxStyle", a_defaults.fxStyle);
		set("iFxWeapons", a_defaults.fxWeapons);
		set("iFxBars", 0);
		set("iQuickLoot", a_defaults.quickLoot);
		set("iLootScale", a_defaults.lootScale);
		set("iInventory", a_defaults.inventory);
		set("iInventorySlots", a_defaults.inventorySlots);
		set("iInventoryStyle", a_defaults.inventoryStyle);
		set("iHardcore", a_defaults.hardcore);
		set("iHudStyle", a_defaults.hudStyle);
		set("iHandsStyle", a_defaults.handsStyle);
		set("iMagicMenu", a_defaults.magicMenu);
		set("iItemPictures", a_defaults.itemPictures);
		set("iContainerMenu", a_defaults.containerMenu);
		set("iTradeMenu", a_defaults.tradeMenu);
		set("iSlowdown", a_defaults.slowdown);
		set("iBottles", a_defaults.bottles);
		set("iBottleTop", a_defaults.bottleTop);
		set("iBottleSize", a_defaults.bottleSize);
		set("iBeltGap", a_defaults.beltGap);
		set("iBeltTop", a_defaults.beltTop);
		set("iBeltLean", a_defaults.beltLean);
		set("iBeltSize", a_defaults.beltSize);
		set("iSlotsOnBody", a_defaults.slotsOnBody);
		set("iCharacter", a_defaults.character);
		set("iCharacterLight", a_defaults.characterLight);
		set("iFavouritesWheel", a_defaults.favWheel);
		set("iFavouritesView", a_defaults.favView);
		set("iFavouritesSpeed", a_defaults.favSpeed);
		set("iFavouritesModel", a_defaults.favModel);
		set("iFavouritesModelSize", a_defaults.favModelSize);
		set("iFavouritesModelHeight", a_defaults.favModelHeight);
		set("iMessageBoxes", a_defaults.messageBoxes);
		set("iDialogue", a_defaults.dialogue);
		set("iDialogueSide", a_defaults.dialogueSide);
		set("iDialogueName", a_defaults.dialogueName);
		set("iSubtitles", a_defaults.subtitles);
		set("iFont", a_defaults.font);
		set("iSubtitleSize", a_defaults.subtitleSize);
		set("iSubtitlePlace", a_defaults.subtitlePlace);
		set("iTalkSubtitlePlace", a_defaults.talkPlace);
		set("iCompassEnemies", a_defaults.compassEnemies);
		set("iQuestStyle", a_defaults.questStyle);
		set("iQuestStarted", a_defaults.questStarted);
		set("iEnemyLevel", a_defaults.enemyLevel);
		set("iCompassDetails", a_defaults.compassDetails);
		set("iCompassHeight", a_defaults.compassHeight);
		set("iCompassQuest", a_defaults.compassQuest);
		set("iUnits", a_defaults.units);
		set("iUndiscovered", a_defaults.undiscovered);
		const auto put = [&](const Settings::Place& a_place) {
			set("i"s + a_place.name + "Zone", a_place.zone);
			set("i"s + a_place.name + "Order", a_place.order);
			set("i"s + a_place.name + "Face", a_place.face);
		};
		std::ranges::for_each(a_defaults.places, put);
		std::ranges::for_each(a_defaults.cornerPlaces, put);
		std::ranges::for_each(a_defaults.compactPlaces, put);
		set("iCompactCardShow", 0);
		const auto card = [&](const auto& a_it) {
			set("iCompact"s + a_it.name + "Show", 0);
			set("iCompact"s + a_it.name + "X", 0);
			set("iCompact"s + a_it.name + "Y", 0);
		};
		for (const auto& row : a_defaults.cardRows) {
			card(row);
			set("iCompact"s + row.name + "Wake", row.wake);
		}
		std::ranges::for_each(a_defaults.cardParts, card);

		auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString("bReset:Main"), false);
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
		vm->DispatchStaticCall("MCM", "SetModSettingBool", args, callback);
	}
}

Settings& Settings::Get()
{
	static Settings instance;
	return instance;
}

void Settings::SetFavView(int a_view)
{
	favView = a_view;
	auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
	if (vm) {
		auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString("iFavouritesView:Main"), std::int32_t{ a_view });
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
		vm->DispatchStaticCall("MCM", "SetModSettingInt", args, callback);
	}
}

int Settings::ModeOf(const CardPart& a_part) const
{
	const int row = a_part.row < 0 ? 0 : cardRows[a_part.row].show;
	const int own = a_part.show ? a_part.show : row ? row : cardShow;
	return own ? own - 1 : this->*a_part.usual;
}

std::string Settings::Card() const
{
	std::string show, wake, at;
	const auto  moved = [&](const auto& a_it) {
		if (a_it.x || a_it.y) {
			at += std::format(R"({}"{}":[{},{}])", at.empty() ? "" : ",", a_it.key, a_it.x, a_it.y);
		}
	};
	for (const auto& row : cardRows) {
		wake += std::format(R"({}"{}":{})", wake.empty() ? "" : ",", row.key, row.wake);
		moved(row);
	}
	for (const auto& part : cardParts) {
		show += std::format(R"({}"{}":{})", show.empty() ? "" : ",", part.key, ModeOf(part));
		moved(part);
	}
	return std::format(R"("parts":{{"show":{{{}}},"wake":{{{}}},"at":{{{}}}}})", show, wake, at);
}

void Settings::SetPlaces(const std::vector<Chosen>& a_chosen, const std::vector<Moved>& a_moved)
{
	auto*      vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
	const auto set = [&](const std::string& a_key, std::int32_t a_value) {
		if (vm) {
			auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString((a_key + ":Main").c_str()), std::move(a_value));
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
			vm->DispatchStaticCall("MCM", "SetModSettingInt", args, callback);
		}
	};
	for (auto& place : Places()) {
		for (const auto& chosen : a_chosen) {
			if (chosen.key != place.key) {
				continue;
			}
			const auto change = [&](int& a_now, int a_next, const char* a_what) {
				if (a_now != a_next) {
					a_now = a_next;
					set("i"s + place.name + a_what, a_next);
				}
			};
			change(place.zone, std::clamp(chosen.zone, 0, kZones - 1), "Zone");
			change(place.order, std::clamp(chosen.order, 1, 11), "Order");
			change(place.face, std::clamp(chosen.face, 0, 2), "Face");
		}
	}
	if (hudStyle != 2) {
		return;
	}
	// What is not named is back in its own place.
	const auto move = [&](auto& a_it) {
		const auto found = std::ranges::find(a_moved, a_it.key, &Moved::key);
		const auto change = [&](int& a_now, int a_next, const char* a_what) {
			a_next = std::clamp(a_next, -kFar, kFar);
			if (a_now != a_next) {
				a_now = a_next;
				set("iCompact"s + a_it.name + a_what, a_next);
			}
		};
		change(a_it.x, found == a_moved.end() ? 0 : found->x, "X");
		change(a_it.y, found == a_moved.end() ? 0 : found->y, "Y");
	};
	std::ranges::for_each(cardRows, move);
	std::ranges::for_each(cardParts, move);
}

static constexpr std::pair<const char*, int> kTests[]{
	{ "bSpawnSlots", testing::kSlots },
	{ "bSpawnExtras", testing::kExtras },
	{ "bSpawnLeather", testing::kLeather },
	{ "bSpawnSteel", testing::kSteel },
	{ "bSpawnChest", testing::kChest },
	{ "bSpawnOwned", testing::kOwned },
	{ "bGiveGold", testing::kGold },
	{ "bSpawnClear", testing::kClear },
	{ "bSpawnMessages", testing::kMessages },
	{ "bSpawnPotions", testing::kPotions }
};

void Settings::TestsDone()
{
	if (auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
		for (const auto& [name, want] : kTests) {
			if (!(tests & want)) continue;
			auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString((std::string(name) + ":Main").c_str()), false);
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
			vm->DispatchStaticCall("MCM", "SetModSettingBool", args, callback);
		}
	}
	tests = 0;
}

void Settings::PlaceDone()
{
	placeHud = false;
	if (auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
		auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString("bPlaceHud:Main"), false);
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
		vm->DispatchStaticCall("MCM", "SetModSettingBool", args, callback);
	}
}

bool Settings::PlaceWanted()
{
	std::error_code ec;
	Values          values;
	Read(std::filesystem::absolute("Data/MCM/Settings/EmberUI.ini", ec), values);
	const auto found = values.find("bplacehud");
	return found != values.end() && found->second != 0;
}

void Settings::Load()
{
	std::error_code ec;
	const auto      defaults = std::filesystem::absolute("Data/MCM/Config/EmberUI/settings.ini", ec);
	const auto      user = std::filesystem::absolute("Data/MCM/Settings/EmberUI.ini", ec);

	Values values;
	Read(defaults, values);
	Read(user, values);  // the player's choices win
	const auto chosen = [&](const char* a_key) { return values.contains(a_key) ? values[a_key] : 0; };
	logger::info("Settings read: {} values, inventory style {}, hardcore {}", values.size(), chosen("iinventorystyle"), chosen("ihardcore"));

	const auto value = [&](const char* a_key, int a_default) {
		const auto found = values.find(Clean(a_key));
		return found == values.end() ? a_default : found->second;
	};
	if (value("bReset", 0) != 0) {
		*this = Settings{};
		ResetMenu(*this);
		logger::info("Settings reset to defaults");
		return;
	}
	if (value("bRemakePictures", 0) != 0) {
		icons::Forget();
		// The switch turns itself off again.
		if (auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
			auto* args = RE::MakeFunctionArguments(RE::BSFixedString("EmberUI"), RE::BSFixedString("bRemakePictures:Main"), false);
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
			vm->DispatchStaticCall("MCM", "SetModSettingBool", args, callback);
		}
	}
	placeHud = value("bPlaceHud", 0) != 0;
	tests = 0;
	for (const auto& [name, want] : kTests) {
		if (value(name, 0) != 0) tests |= want;
	}
	// A part set to 0 follows the "Show everything" switch; 1 to 3 are its own dynamic, on or off.
	const int  all = std::clamp(value("iAll", kOn), 0, 2);
	const auto mode = [&](const char* a_key) {
		const int own = std::clamp(value(a_key, 0), 0, 3);
		return own == 0 ? all : own - 1;
	};

	health = mode("iHealthShow");
	magicka = mode("iMagickaShow");
	stamina = mode("iStaminaShow");
	level = mode("iLevelShow");
	carryGold = mode("iCarryGoldShow");
	clock = mode("iClockShow");
	location = mode("iLocationShow");
	compass = mode("iCompassShow");
	crosshair = mode("iCrosshairShow");
	equipment = mode("iEquipmentShow");
	prompt = mode("iPromptShow");
	enemy = mode("iEnemyShow");
	notifications = mode("iNotificationsShow");
	sneak = mode("iSneakShow");
	needs = mode("iNeedsShow");
	stats = mode("iStatsShow");
	calmDelay = std::clamp(value("iCalmDelay", 5), 1, 15);
	quickLoot = std::clamp(value("iQuickLoot", 1), 0, 1);
	lootScale = std::clamp(value("iLootScale", 100), 60, 180);
	questStyle = std::clamp(value("iQuestStyle", 0), 0, 1);
	questStarted = std::clamp(value("iQuestStarted", 1), 0, 1);
	enemyLevel = std::clamp(value("iEnemyLevel", 1), 0, 1);
	compassDetails = std::clamp(value("iCompassDetails", 1), 0, 1);
	compassHeight = std::clamp(value("iCompassHeight", 1), 0, 1);
	compassQuest = std::clamp(value("iCompassQuest", 1), 0, 1);
	compassEnemies = std::clamp(value("iCompassEnemies", 1), 0, 1);
	inventory = std::clamp(value("iInventory", 1), 0, 1);
	inventorySlots = std::clamp(value("iInventorySlots", 0), 0, 1);
	inventoryStyle = std::clamp(value("iInventoryStyle", 0), 0, 2);
	hardcore = std::clamp(value("iHardcore", 0), 0, 1);
	rules::apart = hardcore != 0;
	bottles = std::clamp(value("iBottles", 1), 0, 1);
	bottleTop = std::clamp(value("iBottleTop", 7), -20, 25);
	bottleSize = std::clamp(value("iBottleSize", 100), 50, 400);
	hudStyle = std::clamp(value("iHudStyle", 0), 0, 2);
	handsStyle = std::clamp(value("iHandsStyle", 0), 0, 1);
	itemPictures = std::clamp(value("iItemPictures", 1), 0, 1);
	magicMenu = std::clamp(value("iMagicMenu", 1), 0, 1);
	containerMenu = std::clamp(value("iContainerMenu", 1), 0, 1);
	tradeMenu = std::clamp(value("iTradeMenu", 1), 0, 1);
	slowdown = std::clamp(value("iSlowdown", 100), 0, 200);
	beltGap = std::clamp(value("iBeltGap", 11), 1, 40);
	beltTop = std::clamp(value("iBeltTop", 4), -30, 30);
	beltLean = std::clamp(value("iBeltLean", 0), -180, 180);
	beltSize = std::clamp(value("iBeltSize", 100), 40, 150);
	slotsOnBody = std::clamp(value("iSlotsOnBody", 1), 0, 1);
	character = std::clamp(value("iCharacter", 1), 0, 1);
	characterLight = std::clamp(value("iCharacterLight", 2), 0, 2);
	favWheel = std::clamp(value("iFavouritesWheel", 1), 0, 1);
	favView = std::clamp(value("iFavouritesView", 0), 0, 1);
	favSpeed = std::clamp(value("iFavouritesSpeed", 25), 0, 100);
	favModel = std::clamp(value("iFavouritesModel", 0), 0, 1);
	favModelSize = std::clamp(value("iFavouritesModelSize", 100), 30, 200);
	favModelHeight = std::clamp(value("iFavouritesModelHeight", 0), -40, 40);
	messageBoxes = std::clamp(value("iMessageBoxes", 1), 0, 1);
	dialogue = std::clamp(value("iDialogue", 1), 0, 1);
	dialogueSide = std::clamp(value("iDialogueSide", 0), 0, 1);
	dialogueName = std::clamp(value("iDialogueName", 1), 0, 1);
	subtitles = std::clamp(value("iSubtitles", 1), 0, 1);
	subtitleMode = subtitles ? kOn : kOff;
	font = std::clamp(value("iFont", 0), 0, kFonts - 1);
	subtitleSize = std::clamp(value("iSubtitleSize", 100), 50, 200);
	subtitlePlace = std::clamp(value("iSubtitlePlace", 6), 0, kAboveSpeaker);
	talkPlace = std::clamp(value("iTalkSubtitlePlace", 6), 0, kAboveSpeaker);
	units = std::clamp(value("iUnits", 0), 0, 1);
	undiscovered = std::clamp(value("iUndiscovered", 0), 0, 2);
	fxStyle = std::clamp(value("iFxStyle", 1), 0, 1);
	fxWeapons = std::clamp(value("iFxWeapons", kDynamic), 0, 2);
	fxBars = value("iFxBars", 0) == 0 ? kDynamic : kOff;  // the menu offers Dynamic and Always off

	// The member initialisers hold the defaults, so read them from a fresh copy.
	const Settings fresh;
	const auto     arrange = [&](auto& a_places, const auto& a_fresh) {
		for (std::size_t i = 0; i < a_places.size(); ++i) {
			const std::string name = a_places[i].name;
			a_places[i].zone = std::clamp(value(("i" + name + "Zone").c_str(), a_fresh[i].zone), 0, kZones - 1);
			a_places[i].order = std::clamp(value(("i" + name + "Order").c_str(), a_fresh[i].order), 1, 11);
			a_places[i].face = std::clamp(value(("i" + name + "Face").c_str(), 0), 0, 2);
		}
	};
	arrange(places, fresh.places);
	arrange(cornerPlaces, fresh.cornerPlaces);
	arrange(compactPlaces, fresh.compactPlaces);
	const auto card = [&](auto& a_it) {
		const auto key = "iCompact"s + a_it.name;
		a_it.show = std::clamp(value((key + "Show").c_str(), 0), 0, 3);
		a_it.x = std::clamp(value((key + "X").c_str(), 0), -kFar, kFar);
		a_it.y = std::clamp(value((key + "Y").c_str(), 0), -kFar, kFar);
	};
	cardShow = std::clamp(value("iCompactCardShow", 0), 0, 3);
	for (std::size_t i = 0; i < cardRows.size(); ++i) {
		card(cardRows[i]);
		cardRows[i].wake = std::clamp(value(("iCompact"s + cardRows[i].name + "Wake").c_str(), fresh.cardRows[i].wake), 0, 2);
	}
	std::ranges::for_each(cardParts, card);
}
