#pragma once

// Per-element switches. MCM Helper writes the player's choices to Data/MCM/Settings/EmberUI.ini.
struct Settings
{
	bool health{ true };
	bool magicka{ true };
	bool stamina{ true };
	bool level{ true };
	bool carryGold{ true };
	bool clock{ true };
	bool location{ true };
	bool compass{ true };
	bool crosshair{ true };
	bool prompt{ true };
	bool enemy{ true };
	bool notifications{ true };

	static Settings& Get();
	void             Load();
};
