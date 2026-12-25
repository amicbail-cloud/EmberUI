#pragma once

#include "Settings.h"

// Hides the parts of the game's own HUD that EmberUI is drawing, and listens to the messages it posts.
namespace vanilla
{
	void Apply(const Settings& a_settings, bool a_covered, bool a_looting);  // every HUD frame; looting hides the game's prompt too

	// The share (0 to 1) of the health, magicka and stamina bars that the game's HUD shows as held back by Survival Mode.
	std::array<float, 3> Penalties();

	// "stealth":{..} while the player is sneaking, otherwise "stealth":null. Read from the game's own sneak meter,
	// so it says what the game would, in the game's language.
	std::string Sneak(bool a_sneaking);

	// Calls back with each corner message and each quest, skill or discovery notice the game posts.
	using Message = void (*)(const std::string& a_text);
	using Notice = void (*)(const std::string& a_text, const std::string& a_status, int a_type, const std::vector<std::string>& a_objectives);
	// Called when the game blinks its magicka bar: a spell was tried without enough magicka.
	using Blink = void (*)();
	void Listen(Message a_message, Notice a_notice, Blink a_lowMagicka);
}
