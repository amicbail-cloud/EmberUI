#include "Hud.h"

#include "Body.h"
#include "Carry.h"
#include "Dialogue.h"
#include "Effects.h"
#include "Favourites.h"
#include "Game.h"
#include "Icons.h"
#include "Json.h"
#include "Loot.h"
#include "Messages.h"
#include "Placing.h"
#include "PrismaUI_API.h"
#include "Quests.h"
#include "Settings.h"
#include "Subtitles.h"
#include "Testing.h"
#include "Vanilla.h"

namespace
{
	PRISMA_UI_API::IVPrismaUI1* prisma = nullptr;
	PrismaView                  view = 0;
	std::atomic_bool            ready = false;
	std::atomic_bool            resend = true;
	std::atomic_bool            loaded = false;  // a save was loaded since the last full message
	bool                        shown = false;

	// Last text sent for each section, so only changes cross to the view.
	std::string lastVitals, lastPlace, lastCompass, lastPrompt, lastTarget, lastShow, lastEquipment, lastLocks, lastNeeds, lastStats, lastLayout, lastCard, lastStealth, lastLoot, lastWheel, lastSubtitle, lastType;

	std::atomic_bool            drawing = false;
	std::vector<std::string>    held;  // quest notices posted while the HUD was covered

	void Send(const std::string& a_body)
	{
		if (prisma && view && ready) {
			prisma->InteropCall(view, "hudUpdate", ("{" + a_body + "}").c_str());
		}
	}

	void SendIfChanged(std::string& a_last, std::string a_next, std::string& a_body)
	{
		if (a_next == a_last) {
			return;
		}
		if (!a_body.empty()) {
			a_body += ',';
		}
		a_body += a_next;
		a_last = std::move(a_next);
	}

	bool Covered()
	{
		if (placing::Active()) {
			return false;  // frozen, with the HUD on show to be moved about
		}
		auto* ui = RE::UI::GetSingleton();
		// The wheel is ours to draw even when the game is paused behind it.
		return !ui || !ui->IsShowingMenus() || (ui->GameIsPaused() && !favourites::Open()) ||
		       ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) ||
		       ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || ui->IsMenuOpen(RE::CraftingMenu::MENU_NAME) ||
		       !ui->IsMenuOpen(RE::HUDMenu::MENU_NAME);
	}

	void SetShown(bool a_shown)
	{
		if (!prisma || !view || !ready || a_shown == shown) {
			return;
		}
		if (a_shown) {
			prisma->Show(view);
		} else {
			prisma->Hide(view);
		}
		shown = a_shown;
	}

	// Tells the view when the player cannot see it, so that quest news waits to be seen.
	void Away(bool a_away)
	{
		static bool last = false;
		if (ready && a_away != last) {
			last = a_away;
			Send(std::format(R"("away":{})", json::Bool(a_away)));
		}
	}

	// A corner message. While the HUD is covered the game shows its own, so it is not repeated.
	void Message(const std::string& a_text)
	{
		const auto text = game::Clean(a_text);
		if (drawing && !text.empty() && Settings::Get().notifications != Settings::kOff) {
			Send(std::format(R"("notify":{{"text":{}}})", json::Str(text)));
		}
	}

	void LowMagicka()
	{
		static std::chrono::steady_clock::time_point last;
		const auto                                   now = std::chrono::steady_clock::now();
		auto*                                        player = RE::PlayerCharacter::GetSingleton();
		if (!drawing || !player || now - last < 700ms || Settings::Get().magicka == Settings::kOff) {
			return;
		}
		last = now;
		Send(game::LowMagicka(player));
	}

	void Post(std::string a_body)
	{
		if (drawing) {
			Send(a_body);
		} else if (held.size() < 6) {
			held.push_back(std::move(a_body));
		}
	}

	// A quest, skill or discovery notice. The game does not show these over menus, so they wait.
	void Notice(const std::string& a_text, const std::string& a_status, int, const std::vector<std::string>& a_objectives)
	{
		if (Settings::Get().notifications == Settings::kOff) {
			return;
		}
		// With detailed quest progress the panel says this, so the short flash is left out.
		if (auto* player = RE::PlayerCharacter::GetSingleton(); Settings::Get().questStyle == 0 && player &&
			(!a_objectives.empty() || quests::IsName(player, game::Clean(a_text)))) {
			return;
		}
		if (const auto text = game::Clean(a_text); !text.empty()) {
			Post(std::format(R"("notify":{{"text":{},"sub":{},"head":true}})", json::Str(text), json::Str(game::Clean(a_status))));
		}
		for (const auto& objective : a_objectives) {
			Post(std::format(R"("notify":{{"text":{}}})", json::Str(game::Clean(objective))));
		}
	}

	void Tick()
	{
		static auto last = std::chrono::steady_clock::now();
		const auto  now = std::chrono::steady_clock::now();
		if (now - last < 33ms) {
			return;
		}
		last = now;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!ready || !player || !player->Is3DLoaded()) {
			return;
		}
		icons::Tick();
		const auto& settings = Settings::Get();
		const bool  covered = Covered();
		drawing = !covered;
		SetShown(!covered || dialogue::Active() || messages::Active());
		Away(covered);
		if (covered) {
			loot::Close();
		}
		if (covered) {
			return;
		}

		std::string body;
		if (resend.exchange(false)) {
			lastVitals.clear();
			lastPlace.clear();
			lastCompass.clear();
			lastPrompt.clear();
			lastTarget.clear();
			lastStealth.clear();
			lastLoot.clear();
			lastShow.clear();
			lastEquipment.clear();
			lastLocks.clear();
			lastNeeds.clear();
			lastStats.clear();
			lastLayout.clear();
			lastCard.clear();
			lastWheel.clear();
			lastSubtitle.clear();
			lastType.clear();
			body = R"("snapshot":true,"settings":{"fantasy":true})";
			if (loaded.exchange(false)) {
				body += R"(,"loaded":true)";
			}
		}

		SendIfChanged(lastShow,
			std::format(R"("compass":{{"details":{},"quest":{},"feet":{}}},"fx":{{"style":{},"weapons":{},"bars":{}}},"modes":{{"health":{},"magicka":{},"stamina":{},"level":{},"carrygold":{},"clock":{},"location":{},"compass":{},"crosshair":{},"equipment":{},"prompt":{},"enemy":{},"notifications":{},"sneak":{},"needs":{},"stats":{}}},"calm":{})",
				json::Bool(settings.compassDetails), json::Bool(settings.compassQuest), json::Bool(settings.units == 1), settings.fxStyle, settings.fxWeapons, settings.fxBars, settings.health, settings.magicka, settings.stamina, settings.level, settings.carryGold, settings.clock, settings.location, settings.compass, settings.crosshair, settings.equipment, settings.prompt, settings.enemy, settings.notifications, settings.sneak, settings.needs, settings.stats, settings.calmDelay),
			body);
		SendIfChanged(lastType,
			std::format(R"("type":{{"font":{},"size":{},"sub":{},"talk":{}}},"lootScale":{},"handsStyle":{},"hudStyle":{})", settings.font, settings.subtitleSize, settings.subtitlePlace, settings.talkPlace, settings.lootScale, settings.handsStyle, settings.hudStyle), body);
		SendIfChanged(lastSubtitle, subtitles::Update(settings), body);
		std::string layout;
		for (const auto& place : settings.Places()) {
			layout += std::format(R"({}"{}":[{},{},{}])", layout.empty() ? "" : ",", place.key, place.zone, place.order, place.face);
		}
		SendIfChanged(lastLayout, R"("layout":{)" + layout + "}", body);
		if (settings.hudStyle == 2) SendIfChanged(lastCard, settings.Card(), body);
		SendIfChanged(lastCompass, game::Compass(player), body);
		const bool wheel = favourites::Open();
		if (wheel) {
			loot::Close();
		}
		SendIfChanged(lastWheel, favourites::Update(player), body);
		SendIfChanged(lastLoot, wheel ? std::string(R"("loot":null)") : loot::Update(player), body);
		SendIfChanged(lastPrompt, wheel || loot::Showing() ? std::string(R"("prompt":null)") : game::Prompt(player), body);
		SendIfChanged(lastTarget, game::Target(player), body);
		SendIfChanged(lastStealth, vanilla::Sneak(player->IsSneaking()), body);

		// The slower-moving parts are read five times a second.
		static int slow = 0;
		if (lastVitals.empty() || ++slow >= 6) {
			slow = 0;
			SendIfChanged(lastPlace, game::Place(player), body);
			SendIfChanged(lastEquipment, game::Equipment(player), body);
			SendIfChanged(lastNeeds, game::Needs(player), body);
			if (settings.hudStyle == 2) SendIfChanged(lastStats, game::Stats(player), body);
			SendIfChanged(lastLocks, game::Locks(player, vanilla::Penalties()), body);
			// Watched even when the panel is off, so switching it on does not replay old news.
			const auto moved = quests::Changes(player, settings.questStarted != 0);
			if (settings.questStyle == 0 && settings.notifications != Settings::kOff) {
				held.insert(held.end(), moved.begin(), moved.end());
			}
		}
		SendIfChanged(lastVitals, game::Vitals(player), body);

		if (!body.empty()) {
			Send(body);
		}
		for (const auto& waiting : held) {
			Send(waiting);
		}
		held.clear();
		testing::Tick();
		body::Tick();
		carry::Tick(player);
		if (placing::Due() && !wheel) {
			placing::Open();
		}
	}

	// The game's HUD is hidden from its own frame, after it has drawn itself, so it never shows through.
	struct HudFrame
	{
		static void Thunk(RE::HUDMenu* a_menu, float a_interval, std::uint32_t a_time)
		{
			original(a_menu, a_interval, a_time);
			if (ready) {
				vanilla::Apply(Settings::Get(), Covered(), loot::Showing());
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;

		static void Install()
		{
			REL::Relocation<std::uintptr_t> table{ RE::VTABLE_HUDMenu[0] };
			original = table.write_vfunc(0x5, Thunk);
		}
	};

	struct PlayerUpdate
	{
		static void Thunk(RE::PlayerCharacter* a_player, float a_delta)
		{
			original(a_player, a_delta);
			Tick();
		}
		static inline REL::Relocation<decltype(Thunk)> original;

		static void Install()
		{
			REL::Relocation<std::uintptr_t> table{ RE::VTABLE_PlayerCharacter[0] };
			original = table.write_vfunc(0xAD, Thunk);
		}
	};

	// Something magical and harmful has just landed on the player: the bars it hurts react.
	void Struck(RE::FormID a_effect, bool a_own)
	{
		const auto* effect = RE::TESForm::LookupByID<RE::EffectSetting>(a_effect);
		const auto& settings = Settings::Get();
		if (!effect || !drawing || settings.fxStyle == 0 || settings.fxBars == Settings::kOff) {
			return;
		}
		if (!effect->IsHostile() && (a_own || !effect->IsDetrimental())) {
			return;
		}
		const std::string look = fx::Of(effect);
		const auto        hurts = [&](RE::ActorValue a_value) {
			return effect->data.primaryAV == a_value || effect->data.secondaryAV == a_value;
		};
		const bool magicka = look == "shock" || look == "drainmp" || hurts(RE::ActorValue::kMagicka);
		const bool stamina = look == "frost" || look == "drainsp" || hurts(RE::ActorValue::kStamina);
		const bool health = look == "fire" || look == "frost" || look == "shock" || hurts(RE::ActorValue::kHealth) || (!magicka && !stamina);

		std::string bars;
		for (const auto& [hit, key] : { std::pair{ health, "hp" }, std::pair{ magicka, "mp" }, std::pair{ stamina, "sp" } }) {
			if (hit) {
				bars += std::format(R"({}"{}")", bars.empty() ? "" : ",", key);
			}
		}

		// Sprays and hazards apply many times a second, and the view only needs to hear now and then.
		static std::unordered_map<std::string, std::chrono::steady_clock::time_point> last;
		const auto                                                                    now = std::chrono::steady_clock::now();
		auto&                                                                         before = last[look + bars];
		if (now - before < 500ms) {
			return;
		}
		before = now;
		Send(std::format(R"("react":{{"fx":"{}","bars":[{}]}})", look, bars));
	}

	class Events :
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
		public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>,
		public RE::BSTEventSink<RE::LevelIncrease::Event>,
		public RE::BSTEventSink<SKSE::ModCallbackEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			// MCM lives inside the journal menu, so read the switches again when it closes.
			if (a_event && !a_event->opening && a_event->menuName == RE::JournalMenu::MENU_NAME) {
				Settings::Get().Load();
				if (Settings::Get().placeHud) {
					Settings::Get().PlaceDone();
					placing::Ask();
				}
				if (const int tests = Settings::Get().tests) {
					Settings::Get().TestsDone();
					testing::Ask(tests);
				}
			}
			// The player stops updating while the game is paused, so hide from here.
			SKSE::GetTaskInterface()->AddTask([]() {
				if (Covered()) {
					loot::Close();
					SetShown(dialogue::Active() || messages::Active());
					Away(true);
				}
			});
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* a_event, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
		{
			const auto* player = RE::PlayerCharacter::GetSingleton();
			if (a_event && player && a_event->target.get() == player) {
				// Scripts raise this from other threads, so hand it to the game's own.
				SKSE::GetTaskInterface()->AddTask([effect = a_event->magicEffect, own = a_event->caster.get() == player]() {
					Struck(effect, own);
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event* a_event, RE::BSTEventSource<RE::LevelIncrease::Event>*) override
		{
			if (a_event && Settings::Get().notifications != Settings::kOff) {
				Post(std::format(R"("banner":{{"eyebrow":"Level up","title":"Level {}","text":"Open your skills menu to choose an attribute."}})", a_event->newLevel));
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		// SkyUI says when anything in an MCM page is clicked.
		RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
		{
			if (a_event && a_event->eventName == "SKICP_optionSelected") {
				placing::Watch();
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};
}

namespace hud
{
	void Install()
	{
		prisma = static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1));
		if (!prisma) {
			logger::error("PrismaUI was not found. EmberUI is off and the game's HUD is unchanged.");
			return;
		}
		Settings::Get().Load();
		view = prisma->CreateView("EmberUI/index.html", [](PrismaView a_view) {
			prisma->Hide(a_view);
			resend = true;
			ready = true;
			logger::info("View ready");
		});
		prisma->RegisterJSListener(view, "emberFonts", [](const char* a_text) {
			logger::info("View lettering {}", a_text ? a_text : "");
		});

		prisma->RegisterJSListener(view, "messagePick", [](const char* a_what) { messages::Picked(a_what); });

		icons::Attach(icons::kHud, [](const std::string& a_pictures) {
			if (!ready) {
				return false;
			}
			prisma->InteropCall(view, "itemPictures", a_pictures.c_str());
			return true;
		});

		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
		}
		if (auto* scripts = RE::ScriptEventSourceHolder::GetSingleton()) {
			scripts->AddEventSink<RE::TESMagicEffectApplyEvent>(Events::Get());
		}
		if (auto* source = RE::LevelIncrease::GetEventSource()) {
			source->AddEventSink(Events::Get());
		}
		if (auto* source = SKSE::GetModCallbackEventSource()) {
			source->AddEventSink(Events::Get());
		}
		placing::Install(prisma, view, []() { resend = true; });
		vanilla::Listen(Message, Notice, LowMagicka);
		PlayerUpdate::Install();
		HudFrame::Install();
		loot::Install();
		favourites::Install([]() { return ready.load(); }, Tick);
		dialogue::Install([]() { return ready.load(); }, Send);
		messages::Install([]() { return ready.load(); }, Send, []() { SetShown(!Covered() || dialogue::Active() || messages::Active()); });
		logger::info("EmberUI installed");
	}

	void Reset()
	{
		resend = true;
		held.clear();
		loaded = true;
		quests::Reset();
		loot::Reset();
		favourites::Reset();
		testing::Reset();
		placing::Reset();
	}
}
