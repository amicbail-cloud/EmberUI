#pragma once

// The MCM's Test page: things to try EmberUI with, put on the ground in front of the player.
namespace testing
{
	enum Want : int
	{
		kArmour = 1 << 0,
		kWeapons = 1 << 1,
		kChest = 1 << 2,
		kGold = 1 << 3,
		kOwned = 1 << 4,
		kClear = 1 << 5
	};

	void Ask(int a_wants);  // chosen in the MCM; done once the game is running again
	void Tick();
	void Reset();  // after a load or a new game
}
