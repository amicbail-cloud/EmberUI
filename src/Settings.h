#pragma once

// How each part of the HUD shows. MCM Helper writes the player's choices to Data/MCM/Settings/EmberUI.ini.
struct Settings
{
	enum Mode : int
	{
		kDynamic = 0,  // appears when it matters, then fades
		kOn = 1,
		kOff = 2
	};

	int health{ kDynamic };
	int magicka{ kDynamic };
	int stamina{ kDynamic };
	int level{ kDynamic };
	int carryGold{ kDynamic };
	int clock{ kDynamic };
	int location{ kDynamic };
	int compass{ kOn };
	int crosshair{ kOn };
	int equipment{ kDynamic };
	int prompt{ kOn };
	int enemy{ kOn };
	int notifications{ kOn };
	int calmDelay{ 5 };  // seconds a Dynamic part stays after it last mattered

	static Settings& Get();
	void             Load();
};
