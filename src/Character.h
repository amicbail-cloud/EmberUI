#pragma once

// The player's own character, standing in the free space beside the inventory. Main thread only, but for Stick.
namespace character
{
	void Install();             // once, at kDataLoaded
	bool Begin();               // the inventory has opened; false if they can't be shown just now
	void End();                 // it has closed: the camera and everything else goes back
	bool Active();
	void Tick(bool a_late);     // each frame the screen is up
	void Changed();             // something was put on or taken off
	void Stick(float a_x, float a_y);
	void Turn(float a_by);      // in radians
	void Zoom(float a_steps);
}
