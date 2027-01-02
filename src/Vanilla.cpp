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
		// SkyHUD, and what is built on it such as Oathvein UI, wraps some of the parts above and adds its own.
		{ "_root.HUDMovieBaseInstance.RolloverName_mc", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.RolloverInfo_mc", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.ActivateButton", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.WeightTranslated", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.ValueTranslated", &Settings::prompt, true },
		{ "_root.HUDMovieBaseInstance.ChargeMeters", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.ChargeMeterBaseAlt", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutMeterBarAlt", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutWarningInstance", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutWarningInstanceAlt", &Settings::equipment },
		{ "_root.HUDMovieBaseInstance.TimeDisplay", &Settings::clock },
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

	// TrueHUD draws in a menu of its own. Its bars over enemies and for bosses have no match here, so they stay.
	Element trueHud[]{
		{ "_root.TrueHUD.playerWidget", &Settings::health },
		{ "_root.TrueHUD.shoutIndicatorWidget", &Settings::equipment },
		{ "_root.TrueHUD.recentLootWidget", &Settings::notifications, true },
	};

	// Said once in the log, so that a HUD with parts of other names can be told apart.
	void Describe(RE::GFxMovieView* a_movie)
	{
		static bool said = false;
		RE::GFxValue hud;
		if (said || !a_movie->GetVariable(&hud, "_root.HUDMovieBaseInstance") || !hud.IsObject()) {
			return;
		}
		said = true;
		std::string others;
		hud.VisitMembers([&](const char* a_name, const RE::GFxValue& a_value) {
			if (!a_name || !a_value.IsDisplayObject()) {
				return;
			}
			const auto path = std::string("_root.HUDMovieBaseInstance.") + a_name;
			if (std::ranges::none_of(elements, [&](const Element& a_element) { return std::string_view(a_element.path).starts_with(path); })) {
				others += std::string(others.empty() ? "" : ", ") + a_name;
			}
		});
		auto* ui = RE::UI::GetSingleton();
		logger::info("The game's HUD: SkyHUD's parts {}, TrueHUD {}, parts left alone: {}",
			hud.HasMember("RolloverName_mc") ? "found" : "not found", ui && ui->GetMenu("TrueHUD") ? "found" : "not found", others.empty() ? "none" : others);
	}

	// Better Third Person Selection floats the game's prompt beside the thing looked at, in a menu of its own.
	// It lets other mods hide that by name, and still picks what is looked at. This is version 0 of what it offers.
	class Floating
	{
	public:
		virtual bool GetSelectionEnabled() noexcept = 0;
		virtual bool GetWidget3DEnabled() noexcept = 0;
		virtual void HideSelectionWidget(std::string a_source) noexcept = 0;
		virtual void ShowSelectionWidget(std::string a_source) noexcept = 0;
	};

	void Float(bool a_hide)
	{
		static auto* floating = []() -> Floating* {
			const auto library = REX::W32::GetModuleHandleW(L"BetterThirdPersonSelection.dll");
			const auto request = library ? reinterpret_cast<void* (*)(int)>(REX::W32::GetProcAddress(library, "RequestPluginAPI")) : nullptr;
			auto*      found = request ? static_cast<Floating*>(request(0)) : nullptr;
			logger::info("Better Third Person Selection: {}", found ? "its prompt is hidden behind EmberUI's own" : library ? "here, but its prompt cannot be hidden" : "not here");
			return found;
		}();
		static bool hidden = false;
		if (!floating || (!a_hide && !hidden)) return;
		// Asked every frame while it has to stay hidden, because it takes no notice until its own parts are ready.
		if (a_hide) {
			floating->HideSelectionWidget("EmberUI");
		} else {
			floating->ShowSelectionWidget("EmberUI");
		}
		hidden = a_hide;
	}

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

		Describe(movie);
		Float(a_looting);
		// Scaled to nothing rather than made invisible: the game turns _visible back on by itself (the compass every frame).
		const auto treat = [&](RE::GFxMovieView* a_movie, Element& element) {
			const bool stoodIn = a_looting && element.mode == &Settings::prompt;
			// Subtitles stay hidden behind EmberUI's own screens, conversations among them.
			const bool waits = element.returnsWhenCovered && a_covered &&
			                   !(element.mode == &Settings::subtitleMode && (dialogue::Active() || inventory::IsOpen()));
			const bool hide = !waits && (stoodIn || !(element.returnsWhenOff && a_settings.*element.mode == Settings::kOff));
			const auto path = std::string(element.path) + "._xscale";
			if (hide) {
				RE::GFxValue was;
				if (!a_movie->GetVariable(&was, path.c_str()) || !was.IsNumber()) {
					return;  // this HUD has no such part, or not yet
				}
				// Another mod may set the size again while it is hidden, and that is the size to give back.
				if (was.GetNumber() != 0.0) {
					element.scale = was.GetNumber();
				}
				element.hidden = true;
				a_movie->SetVariable(path.c_str(), RE::GFxValue(0.0));
			} else if (element.hidden) {
				a_movie->SetVariable(path.c_str(), RE::GFxValue(element.scale));
				element.hidden = false;
			}
		};
		for (auto& element : elements) {
			treat(movie, element);
		}
		if (const auto other = ui->GetMenu("TrueHUD"); other && other->uiMovie) {
			// TrueHUD writes a line in its log for every part asked for that is not there, so only ask for those that are.
			RE::GFxValue parts;
			if (other->uiMovie->GetVariable(&parts, "_root.TrueHUD") && parts.IsObject()) {
				for (auto& element : trueHud) {
					if (parts.HasMember(element.path + "_root.TrueHUD."sv.size())) treat(other->uiMovie.get(), element);
				}
			}
		}
	}
}
