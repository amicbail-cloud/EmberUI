#pragma once

// The player's own character, standing in the free space beside the inventory. Main thread only, but for Stick.
namespace character
{
	void Install();             // once, at kDataLoaded
	bool Begin();               // the inventory has opened; false if they can't be shown just now
	void End();                 // it has closed: the camera and everything else goes back
	bool Active();
	void Tick(bool a_late);     // each frame the screen is up
	void Changed(bool a_inHand);  // something was put on or taken off; a_inHand if it was a weapon, shield or torch
	bool Settling();              // the model was rebuilt so lately that the game should stay stopped             // something was put on or taken off
	void Stick(float a_x, float a_y);
	void Turn(float a_by);      // in radians
	void Zoom(float a_steps);
}
