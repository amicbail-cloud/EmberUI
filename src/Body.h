#pragma once

// Shows what hangs in each slot on the player's body, through Immersive Equipment Displays if it is installed.
namespace body
{
	void Install();
	void Reset();  // after a load or a new game
	void Check();  // something may have changed place
	void Tick();
	bool HasIED();
}
