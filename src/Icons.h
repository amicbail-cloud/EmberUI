#pragma once

#include <functional>
#include <string>

// Pictures of things, each photographed once from its own 3D model and then kept on disk.
namespace icons
{
	enum Page : int
	{
		kHud = 0,    // the HUD, quick loot and the favourites wheel
		kMenus = 1,  // the inventory, magic, container and favourites list screens
		kPages
	};

	void Install();
	void Reset();   // a game has loaded
	void Forget();  // throw every picture away and make them again
	void Tick();    // keeps the menu that does the drawing open

	// How a page is given its pictures. Returns false while the page can't take them.
	void Attach(Page a_page, std::function<bool(const std::string&)> a_give);

	// The name the page knows a thing's picture by, asking for the picture if there isn't one yet.
	// Empty when pictures are off or the thing has no model.
	std::string Id(RE::TESForm* a_form, Page a_page);
}
