#include "Vanilla.h"

namespace
{
	struct Element
	{
		const char* path;
		bool Settings::*setting;
		bool        hidden{ false };
	};

	// Instance names from the game's hudmenu.swf. A HUD replacer can rename these.
	Element elements[]{
		{ "_root.HUDMovieBaseInstance.Health", &Settings::health },
		{ "_root.HUDMovieBaseInstance.Magica", &Settings::magicka },
		{ "_root.HUDMovieBaseInstance.Stamina", &Settings::stamina },
		{ "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass", &Settings::compass },
		{ "_root.HUDMovieBaseInstance.Crosshair", &Settings::crosshair },
		{ "_root.HUDMovieBaseInstance.RolloverNameInstance", &Settings::prompt },
		{ "_root.HUDMovieBaseInstance.RolloverInfoInstance", &Settings::prompt },
		{ "_root.HUDMovieBaseInstance.RolloverButton_tf", &Settings::prompt },
		{ "_root.HUDMovieBaseInstance.RolloverGrayBar_mc", &Settings::prompt },
		{ "_root.HUDMovieBaseInstance.ActivateButton_tf", &Settings::prompt },
		{ "_root.HUDMovieBaseInstance.EnemyHealth_mc", &Settings::enemy },
		{ "_root.HUDMovieBaseInstance.MessagesInstance", &Settings::notifications },
	};
}

namespace vanilla
{
	void Apply(const Settings& a_settings, bool a_drawing)
	{
		auto*      ui = RE::UI::GetSingleton();
		const auto hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
		if (!hud || !hud->uiMovie) {
			return;
		}
		for (auto& element : elements) {
			const bool hide = a_drawing && a_settings.*element.setting;
			const auto path = std::string(element.path) + "._visible";
			if (hide) {
				hud->uiMovie->SetVariable(path.c_str(), RE::GFxValue(false));
				element.hidden = true;
			} else if (element.hidden) {
				hud->uiMovie->SetVariable(path.c_str(), RE::GFxValue(true));
				element.hidden = false;
			}
		}
	}
}
