#pragma once

// Read-only views of game state, each returned as the value of one key in the view's message.
namespace game
{
	std::string Clean(std::string_view a_text);
	std::string Equipment(RE::PlayerCharacter* a_player);
	// How much of each bar is held back, by disease-like effects and by the given Survival Mode shares.
	std::string Locks(RE::PlayerCharacter* a_player, const std::array<float, 3>& a_penalties);
	std::string Vitals(RE::PlayerCharacter* a_player);    // "hp":..,"mp":..  (key/value list)
	std::string Place(RE::PlayerCharacter* a_player);     // location, clock, moon
	std::string Compass(RE::PlayerCharacter* a_player);   // "heading":..,"markers":[..]
	std::string Prompt(RE::PlayerCharacter* a_player);    // "prompt":{..}|null
	std::string Target(RE::PlayerCharacter* a_player);    // "target":{..}|null
}
