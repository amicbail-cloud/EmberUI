#pragma once

// The game's message boxes, drawn by EmberUI. The game's own still opens behind, unseen, and is told which button was
// picked just as its own file would tell it. If anything about a box is not as expected, the game's is left to show.
namespace messages
{
	void Install(bool (*a_viewReady)(), void (*a_send)(const std::string&), void (*a_show)());  // once, at kDataLoaded
	bool Active();                                                                              // a box of ours is up
	bool Waiting();                                                                             // the game has a box to show, or is showing one
	void Answer(int a_button);                                                                  // the inventory page: this button was picked
	void Picked(const char* a_what);                                                            // the page: "h2" the mouse is over a button, "c2" it was clicked
}
