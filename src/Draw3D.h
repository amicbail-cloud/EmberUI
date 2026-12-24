#pragma once

namespace draw3d
{
	// Draws the game's item preview, and for the first few things shown writes to the log
	// which render target the model's pixels landed in.
	void Model(RE::Inventory3DManager* a_preview, bool a_measure);
}
