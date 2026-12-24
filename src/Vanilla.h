#pragma once

#include "Settings.h"

// Hides the parts of the game's own HUD that EmberUI is drawing, and gives them back when switched off.
namespace vanilla
{
	void Apply(const Settings& a_settings, bool a_drawing);
}
