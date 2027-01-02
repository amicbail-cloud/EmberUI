#pragma once

// The favourites wheel. The game's favourites menu still opens, but is not drawn and is given no input while the
// wheel is up: the wheel is built from the player's own favourites and equips them itself.
namespace favourites
{
	void Install(bool (*a_viewReady)(), void (*a_frame)());  // once, at kDataLoaded
	void Reset();                                            // after a load or a new game
	bool Open();                                             // the wheel is standing in for the game's menu
	void ShowWheel();     // open it as the wheel, from the list
	void ShowGameList();  // open the game's own list

	// "favourites":{..} or "favourites":null
	std::string Update(RE::PlayerCharacter* a_player);
}
