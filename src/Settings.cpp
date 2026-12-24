#include "Settings.h"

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
}

Settings& Settings::Get()
{
	static Settings instance;
	return instance;
}

void Settings::Load()
{
	std::error_code ec;
	const auto      defaults = std::filesystem::absolute("Data/MCM/Config/EmberUI/settings.ini", ec);
	const auto      user = std::filesystem::absolute("Data/MCM/Settings/EmberUI.ini", ec);

	Values values;
	Read(defaults, values);
	Read(user, values);  // the player's choices win
	logger::info("Settings read: {} values", values.size());

	const auto value = [&](const char* a_key, int a_default) {
		const auto found = values.find(Clean(a_key));
		return found == values.end() ? a_default : found->second;
	};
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
	calmDelay = std::clamp(value("iCalmDelay", 5), 1, 15);

	// The member initialisers hold the defaults, so read them from a fresh copy.
	const Settings fresh;
	for (std::size_t i = 0; i < places.size(); ++i) {
		const std::string name = places[i].name;
		places[i].zone = std::clamp(value(("i" + name + "Zone").c_str(), fresh.places[i].zone), 0, 7);
		places[i].order = std::clamp(value(("i" + name + "Order").c_str(), fresh.places[i].order), 1, 11);
	}
}
