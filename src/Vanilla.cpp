#include "Vanilla.h"

#include "Dialogue.h"
#include "Game.h"
#include "Inventory.h"
#include "Json.h"

namespace
{
	struct Element
	{
		const char* path;
		int Settings::*mode;
		bool          returnsWhenOff{ false };  // so theft warnings and messages are never lost
		bool          returnsWhenCovered{ false };  // the game posts these over menus, where EmberUI is not drawn
		bool          hidden{ false };
		double        scale{ 100.0 };
	};

	// Instance names read from the game's hudmenu.swf. A HUD replacer can rename these.
	Element elements[]{
		{ "_root.HUDMovieBaseInstance.SubtitleTextHolder", &Settings::subtitleMode, true, true },
		{ "_root.HUDMovieBaseInstance.Health", &Settings::health },
		{ "_root.HUDMovieBaseInstance.Magica", &Settings::magicka },
		{ "_root.HUDMovieBaseInstance.Stamina", &Settings::stamina },
		{ "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.Compass", &Settings::compass },
		{ "_root.HUDMovieBaseInstance.Crosshair", &Settings::crosshair },
		{ "_root.HUDMovieBaseInstance.RolloverNameInstance", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.RolloverInfoInstance", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.GrayBarInstance", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.RolloverButton_tf", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.ActivateButton_tf", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.EnemyHealth_mc", &Settings::enemy },
		{ "_root.HUDMovieBaseInstance.StealthMeterInstance", &Settings::sneak },
		{ "_root.HUDMovieBaseInstance.MessagesBlock", &Settings::notifications, true, true },
		{ "_root.HUDMovieBaseInstance.QuestUpdateBaseInstance", &Settings::notifications, true, true },
		{ "_root.HUDMovieBaseInstance.QuestUpdateBaseInstance.LevelMeterBaseInstance", &Settings::level, false, true },
		{ "_root.HUDMovieBaseInstance.LocationLockBase", &Settings::location },
		{ "_root.HUDMovieBaseInstance.BottomLeftLockInstance.LeftHandChargeMeterInstance", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.BottomRightLockInstance.RightHandChargeMeterInstance", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.ArrowInfoInstance", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutMeterInstance", &Settings::equipment },
	};

	vanilla::Message onMessage = nullptr;
	vanilla::Notice  onNotice = nullptr;
	vanilla::Blink   onLowMagicka = nullptr;

	enum class Kind
	{
		kMessage,
		kNotice,
		kLowMagicka
	};

	std::string Text(const RE::GFxValue& a_value)
	{
		return a_value.IsString() && a_value.GetString() ? a_value.GetString() : "";
	}

	// Stands in for one of the HUD's own functions, notes what it was given, then calls the original.
	class Relay : public RE::GFxFunctionHandler
	{
	public:
		Relay(Kind a_kind, const char* a_original) :
			kind(a_kind), original(a_original)
		{}

		void Call(Params& a_params) override
		{
			if (kind == Kind::kLowMagicka) {
				if (onLowMagicka) {
					onLowMagicka();
				}
			} else if (kind == Kind::kMessage) {
				if (onMessage && a_params.argCount > 0) {
					onMessage(Text(a_params.args[0]));
				}
			} else if (onNotice && a_params.argCount > 0) {
				// Arguments: text, status, sound, objective count, type, ...
				std::vector<std::string> objectives;
				RE::GFxValue             list;
				if (a_params.thisPtr && a_params.thisPtr->GetMember("ObjectivesA", &list) && list.IsArray()) {
					for (std::uint32_t i = 0; i < list.GetArraySize() && i < 3; ++i) {
						RE::GFxValue entry;
						if (list.GetElement(i, &entry) && !Text(entry).empty()) {
							objectives.push_back(Text(entry));
						}
					}
				}
				const int type = a_params.argCount > 4 && a_params.args[4].IsNumber() ? static_cast<int>(a_params.args[4].GetNumber()) : 0;
				onNotice(Text(a_params.args[0]), a_params.argCount > 1 ? Text(a_params.args[1]) : "", type, objectives);
			}
			if (a_params.thisPtr) {
				a_params.thisPtr->Invoke(original, a_params.retVal, a_params.args, a_params.argCount);
			}
		}

	private:
		Kind        kind;
		const char* original;
	};

	void Wrap(RE::GFxMovieView* a_movie, const char* a_clip, const char* a_name, const char* a_keep, Relay* a_relay)
	{
		RE::GFxValue clip;
		if (!a_movie->GetVariable(&clip, a_clip) || !clip.IsObject() || clip.HasMember(a_keep)) {
			return;
		}
		RE::GFxValue current;
		if (!clip.GetMember(a_name, &current)) {
			return;
		}
		RE::GFxValue replacement;
		a_movie->CreateFunction(&replacement, a_relay);
		clip.SetMember(a_keep, current);
		clip.SetMember(a_name, replacement);
	}
}

namespace vanilla
{
	std::array<float, 3> Penalties()
	{
		std::array<float, 3> result{};
		auto*                ui = RE::UI::GetSingleton();
		const auto           hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
		if (!hud || !hud->uiMovie) {
			return result;
		}
		// The variables the game's HUD itself keeps for the dark part of each bar, as percentages.
		constexpr std::array paths{
			"_root.HUDMovieBaseInstance.HealthPenaltyPercent",
			"_root.HUDMovieBaseInstance.MagickaPenaltyPercent",
			"_root.HUDMovieBaseInstance.StaminaPenaltyPercent"
		};
		for (std::size_t i = 0; i < paths.size(); ++i) {
			RE::GFxValue value;
			if (hud->uiMovie->GetVariable(&value, paths[i]) && value.IsNumber()) {
				result[i] = std::clamp(static_cast<float>(value.GetNumber()) / 100.0f, 0.0f, 0.9f);
			}
		}
		return result;
	}

	std::string Sneak(bool a_sneaking)
	{
		auto*      ui = RE::UI::GetSingleton();
		const auto hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
		if (!a_sneaking || !hud || !hud->uiMovie) {
			return R"("stealth":null)";
		}
		// The eye has 120 frames: 1 is "invisible", 100 is "visible".
		RE::GFxValue frame, word;
		double       level = 0.0;
		if (hud->uiMovie->GetVariable(&frame, "_root.HUDMovieBaseInstance.StealthMeterInstance.SneakAnimInstance._currentframe") && frame.IsNumber()) {
			level = frame.GetNumber() <= 1.0 ? 0.0 : std::min(frame.GetNumber(), 100.0);
		}
		std::string name;
		if (hud->uiMovie->GetVariable(&word, "_root.HUDMovieBaseInstance.StealthMeterInstance.SneakTextHolder.SneakTextClip.SneakTextInstance.text")) {
			name = game::Clean(Text(word));
		}
		return std::format(R"("stealth":{{"sneaking":true,"level":{:.0f},"word":{}}})", level, json::Str(name));
	}

	void Listen(Message a_message, Notice a_notice, Blink a_lowMagicka)
	{
		onMessage = a_message;
		onNotice = a_notice;
		onLowMagicka = a_lowMagicka;
	}

	void Apply(const Settings& a_settings, bool a_covered, bool a_looting)
	{
		auto*      ui = RE::UI::GetSingleton();
		const auto hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
		if (!hud || !hud->uiMovie) {
			return;
		}
		auto* movie = hud->uiMovie.get();

		// Never freed: the HUD keeps a reference for as long as the game runs.
		static auto* message = new Relay(Kind::kMessage, "EmberShowMessage");
		static auto* notice = new Relay(Kind::kNotice, "EmberShowNotification");
		static auto* lowMagicka = new Relay(Kind::kLowMagicka, "EmberStartMagickaBlinking");
		Wrap(movie, "_root.HUDMovieBaseInstance", "StartMagickaBlinking", "EmberStartMagickaBlinking", lowMagicka);
		Wrap(movie, "_root.HUDMovieBaseInstance", "ShowMessage", "EmberShowMessage", message);
		Wrap(movie, "_root.HUDMovieBaseInstance.QuestUpdateBaseInstance", "ShowNotification", "EmberShowNotification", notice);

		// Scaled to nothing rather than made invisible: the game turns _visible back on by itself (the compass every frame).
		for (auto& element : elements) {
			const bool stoodIn = a_looting && element.mode == &Settings::prompt;
			// Subtitles stay hidden behind EmberUI's own screens, conversations among them.
			const bool waits = element.returnsWhenCovered && a_covered &&
			                   !(element.mode == &Settings::subtitleMode && (dialogue::Active() || inventory::IsOpen()));
			const bool hide = !waits && (stoodIn || !(element.returnsWhenOff && a_settings.*element.mode == Settings::kOff));
			const auto path = std::string(element.path) + "._xscale";
			if (hide) {
				if (!element.hidden) {
					RE::GFxValue was;
					if (movie->GetVariable(&was, path.c_str()) && was.IsNumber() && was.GetNumber() != 0.0) {
						element.scale = was.GetNumber();
					}
					element.hidden = true;
				}
				movie->SetVariable(path.c_str(), RE::GFxValue(0.0));
			} else if (element.hidden) {
				movie->SetVariable(path.c_str(), RE::GFxValue(element.scale));
				element.hidden = false;
			}
		}
	}
}
