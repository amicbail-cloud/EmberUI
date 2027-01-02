#pragma once

#include "PrismaUI_API.h"

// EmberUI's own inventory screen, opened with a key. It pauses the game while open and leaves the game's menu alone.
namespace inventory
{
	void Install(PRISMA_UI_API::IVPrismaUI1* a_prisma);  // once, at kDataLoaded
	bool IsOpen();
	void Box(const std::string& a_box);  // one of the game's message boxes, over the screen; "null" when it has gone
	void Tick();  // while it is open, with the game stopped  // one of our screens is up, with the game paused behind it
	bool Distinct(RE::ExtraDataList* a_list);  // a copy the game keeps apart from the rest of its stack
	bool Survival();  // Survival Mode is switched on
	void Reset();                                        // after a load or a new game: close it
	bool CanOpenFavourites();                            // the favourites list is able to open
	bool OpenFavourites();
	void ShowPointer(bool a_show);                       // PrismaUI's pointer, for a screen that has focus
}
