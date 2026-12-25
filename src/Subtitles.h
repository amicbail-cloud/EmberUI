#pragma once

#include "Settings.h"

// EmberUI's subtitles. The game still decides what is said and when a line shows; the text is read from its HUD.
namespace subtitles
{
	// "subtitle":{who,line} or null for lines spoken around the player, and "subat":[x,y] or null for where the
	// speaker's head is on screen (only when the subtitle is set to sit above them).
	std::string Update(const Settings& a_settings);

	// "[x,y]" as fractions of the screen for a point just over a speaker's head, or "null" if it is out of view.
	std::string Above(RE::TESObjectREFR* a_speaker);
}
