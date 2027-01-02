#pragma once

// Read-only views of game state, each returned as the value of one key in the view's message.
namespace game
{
	std::string Clean(std::string_view a_text);
	std::string ButtonName(RE::INPUT_DEVICE a_device, std::uint32_t a_code);  // "RT", "LMB", "Tab"
	std::string KeyName(const char* a_event);  // the button or key a gameplay action is on, e.g. "A" or "E"
	const char* ItemIcon(RE::TESBoundObject* a_object);  // the view's icon for something carried
	std::string Equipment(RE::PlayerCharacter* a_player);
	std::string LowMagicka(RE::PlayerCharacter* a_player);  // the cost of the spell there is not enough magicka for, or 0
	// How much of each bar is held back, by disease-like effects and by the given Survival Mode shares.
	std::string Locks(RE::PlayerCharacter* a_player, const std::array<float, 3>& a_penalties);
	std::string Vitals(RE::PlayerCharacter* a_player);    // "hp":..,"mp":..  (key/value list)
	std::string Needs(RE::PlayerCharacter* a_player);     // hunger, sleep and cold, while Survival Mode is on
	std::string Stats(RE::PlayerCharacter* a_player);     // armour, resistances and speed, and which are raised or lowered for now
	std::string Place(RE::PlayerCharacter* a_player);     // location, clock, moon
	std::string Compass(RE::PlayerCharacter* a_player);   // "heading":..,"markers":[..]
	std::string Prompt(RE::PlayerCharacter* a_player);    // "prompt":{..}|null
	std::string Target(RE::PlayerCharacter* a_player);    // "target":{..}|null
}
