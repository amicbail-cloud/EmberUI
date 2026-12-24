#pragma once

namespace draw3d
{
	// Draws the game's item preview. When asked to measure, it writes to the log what the draw call
	// did and returns how many pixels changed in the middle of the screen; otherwise returns -1.
	int Model(RE::Inventory3DManager* a_preview, bool a_measure);
}
