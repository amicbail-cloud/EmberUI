#include "Settings.h"

#include <Windows.h>
#include <cstring>

namespace
{
	bool Read(const char* a_key, bool a_default, const std::filesystem::path& a_file)
	{
		return GetPrivateProfileIntW(L"Main", std::wstring(a_key, a_key + std::strlen(a_key)).c_str(), a_default ? 1 : 0, a_file.c_str()) != 0;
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

	const auto value = [&](const char* a_key) { return Read(a_key, Read(a_key, true, defaults), user); };

	health = value("bHealth");
	magicka = value("bMagicka");
	stamina = value("bStamina");
	level = value("bLevel");
	carryGold = value("bCarryGold");
	clock = value("bClock");
	location = value("bLocation");
	compass = value("bCompass");
	crosshair = value("bCrosshair");
	prompt = value("bPrompt");
	enemy = value("bEnemy");
	notifications = value("bNotifications");
}
