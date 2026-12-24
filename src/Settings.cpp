#include "Settings.h"

#include <Windows.h>
#include <cstring>

namespace
{
	int Read(const char* a_key, int a_default, const std::filesystem::path& a_file)
	{
		return static_cast<int>(GetPrivateProfileIntW(L"Main", std::wstring(a_key, a_key + std::strlen(a_key)).c_str(), a_default, a_file.c_str()));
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

	const auto value = [&](const char* a_key, int a_default) { return Read(a_key, Read(a_key, a_default, defaults), user); };
	const auto mode = [&](const char* a_key, int a_default) { return std::clamp(value(a_key, a_default), 0, 2); };

	health = mode("iHealth", 0);
	magicka = mode("iMagicka", 0);
	stamina = mode("iStamina", 0);
	level = mode("iLevel", 0);
	carryGold = mode("iCarryGold", 0);
	clock = mode("iClock", 0);
	location = mode("iLocation", 0);
	compass = mode("iCompass", 1);
	crosshair = mode("iCrosshair", 1);
	equipment = mode("iEquipment", 0);
	prompt = mode("iPrompt", 1);
	enemy = mode("iEnemy", 1);
	notifications = mode("iNotifications", 1);
	calmDelay = std::clamp(value("iCalmDelay", 5), 1, 15);
}
