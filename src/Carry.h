#pragma once

#include <string>

// Grid and Hardcore: what the player can carry. Off unless chosen in the settings.
namespace carry
{
	enum Mode : int
	{
		kNormal = 0,
		kGrid = 1,
		kHardcore = 2
	};

	void Install();
	void Suspend();  // a game is about to load
	void Reset();    // a game has loaded
	void Check();    // deals with anything that arrived or came off, once the game is running

	// "mode":..,"gw":..,"tiles":[..],"slots":{..}, for the view. Empty in Normal.
	std::string Describe(RE::PlayerCharacter* a_player);
	// How many of these, out of a_count, there is room to pick up.
	int Room(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count);
	// Whether a weapon in hand has somewhere to hang.
	bool CanStow(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object);
	// Move a thing in the grid. False if it does not fit there.
	bool Place(RE::PlayerCharacter* a_player, std::uint64_t a_key, int a_x, int a_y, bool a_turned);
}
