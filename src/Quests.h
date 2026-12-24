#pragma once

// Quest names, journal text and objectives, only ever the parts the journal has already shown.
namespace quests
{
	// The names of the quest's current objectives, as a JSON list's contents.
	std::string Current(RE::PlayerCharacter* a_player, const RE::TESQuest* a_quest);

	// True if a_text is the name of a quest the player has objectives for.
	bool IsName(RE::PlayerCharacter* a_player, const std::string& a_text);

	// A "quest" message for each quest that has moved on since the last call. Silent the first time after Reset.
	std::vector<std::string> Changes(RE::PlayerCharacter* a_player);

	void Reset();
}
