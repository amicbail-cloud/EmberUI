#pragma once

namespace hud
{
	void Install();  // once, at kDataLoaded
	void Reset();    // after a load or a new game: send everything again
}
