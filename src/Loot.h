#pragma once

// Quick loot: the contents of the container or body under the crosshair, with take, take all and search.
namespace loot
{
	void Install();  // once, at kDataLoaded
	void Reset();    // after a load or a new game

	// Call each tick while the HUD is showing. Returns "loot":{..} or "loot":null.
	std::string Update(RE::PlayerCharacter* a_player);
	bool        Showing();  // the panel stands in for the activate prompt
	void        Close();    // the HUD is covered: give every button back to the game
}
