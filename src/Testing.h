#pragma once

// The MCM's Test page: things to try EmberUI with, put on the ground in front of the player.
namespace testing
{
	enum Want : int
	{
		kSlots = 1 << 0,
		kExtras = 1 << 1,
		kLeather = 1 << 2,
		kSteel = 1 << 3,
		kChest = 1 << 4,
		kOwned = 1 << 5,
		kGold = 1 << 6,
		kClear = 1 << 7,
		kMessages = 1 << 8,
		kPotions = 1 << 9
	};

	void Ask(int a_wants);  // chosen in the MCM; done once the game is running again
	void Tick();
	void Reset();  // after a load or a new game
}
