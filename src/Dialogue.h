#pragma once

// EmberUI's conversation screen. The game's dialogue menu still opens and takes all the input, but is drawn clear:
// its choices, subtitle and speaker are copied to the view each frame.
namespace dialogue
{
	void Install(bool (*a_viewReady)(), void (*a_send)(const std::string&));  // once, at kDataLoaded
	bool Active();                                                            // the view is standing in for the game's menu
}
