#pragma once

#include "PrismaUI_API.h"

#include <functional>

// Moving the HUD's parts about on the frozen screen. Asked for in the MCM; the page does the moving and hands back the result.
namespace placing
{
	void Install(PRISMA_UI_API::IVPrismaUI1* a_prisma, PrismaView a_view, std::function<void()> a_closed);
	void Watch();   // something was chosen in the MCM: if it was our button, close the menu
	void Ask();     // open as soon as the HUD is back on screen
	bool Due();     // asked for and not open yet
	void Open();
	bool Active();  // the game is frozen with the HUD on show
	void Reset();   // after a load or a new game: close without saving
}
