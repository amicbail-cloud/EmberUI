#include "Hud.h"

#include "Game.h"
#include "Json.h"
#include "PrismaUI_API.h"
#include "Settings.h"
#include "Vanilla.h"

namespace
{
	PRISMA_UI_API::IVPrismaUI1* prisma = nullptr;
	PrismaView                  view = 0;
	std::atomic_bool            ready = false;
	std::atomic_bool            resend = true;
	bool                        shown = false;

	// Last text sent for each section, so only changes cross to the view.
	std::string lastVitals, lastPlace, lastCompass, lastPrompt, lastTarget, lastShow;

	std::unordered_set<std::string> queued;  // notifications already passed on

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
		auto* ui = RE::UI::GetSingleton();
		return !ui || !ui->IsShowingMenus() || ui->GameIsPaused() ||
		       ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME) || ui->IsMenuOpen(RE::MainMenu::MENU_NAME) ||
		       ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || !ui->IsMenuOpen(RE::HUDMenu::MENU_NAME);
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

	// The game queues its corner messages here before drawing them. Read, never removed.
	void Notifications()
	{
		auto*      ui = RE::UI::GetSingleton();
		const auto menu = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
		if (!menu) {
			return;
		}
		std::unordered_set<std::string> present;
		for (auto* object : menu->GetRuntimeData().objects) {
			auto* notifications = object ? skyrim_cast<RE::HUDNotifications*>(object) : nullptr;
			if (!notifications) {
				continue;
			}
			for (const auto& entry : notifications->queue) {
				const char* text = entry.text.c_str();
				if (!text || !*text) {
					continue;
				}
				present.emplace(text);
				if (!queued.contains(text)) {
					Send(std::format(R"("notify":{{"text":{}}})", json::Str(text)));
				}
			}
		}
		queued = std::move(present);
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
		const auto& settings = Settings::Get();
		const bool  covered = Covered();
		SetShown(!covered);
		vanilla::Apply(settings, !covered);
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
			lastShow.clear();
			body = R"("snapshot":true,"survival":false,"settings":{"fantasy":true})";
		}

		SendIfChanged(lastShow,
			std::format(R"("show":{{"health":{},"magicka":{},"stamina":{},"level":{},"carrygold":{},"clock":{},"location":{},"compass":{},"crosshair":{},"prompt":{},"enemy":{},"notifications":{}}})",
				json::Bool(settings.health), json::Bool(settings.magicka), json::Bool(settings.stamina), json::Bool(settings.level),
				json::Bool(settings.carryGold), json::Bool(settings.clock), json::Bool(settings.location), json::Bool(settings.compass),
				json::Bool(settings.crosshair), json::Bool(settings.prompt), json::Bool(settings.enemy), json::Bool(settings.notifications)),
			body);
		SendIfChanged(lastCompass, game::Compass(player), body);
		SendIfChanged(lastPrompt, game::Prompt(player), body);
		SendIfChanged(lastTarget, game::Target(player), body);

		// The slower-moving parts are read five times a second.
		static int slow = 0;
		if (lastVitals.empty() || ++slow >= 6) {
			slow = 0;
			SendIfChanged(lastPlace, game::Place(player), body);
		}
		SendIfChanged(lastVitals, game::Vitals(player), body);

		if (!body.empty()) {
			Send(body);
		}
		if (settings.notifications) {
			Notifications();
		}
	}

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

	class Events :
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
		public RE::BSTEventSink<RE::SkillIncrease::Event>,
		public RE::BSTEventSink<RE::LevelIncrease::Event>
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
			}
			// The player stops updating while the game is paused, so hide from here.
			SKSE::GetTaskInterface()->AddTask([]() {
				if (Covered()) {
					SetShown(false);
				}
			});
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::SkillIncrease::Event* a_event, RE::BSTEventSource<RE::SkillIncrease::Event>*) override
		{
			if (a_event && a_event->player && Settings::Get().notifications) {
				const auto* info = RE::ActorValueList::GetActorValueInfo(a_event->actorValue);
				const auto  level = a_event->player->AsActorValueOwner()->GetBaseActorValue(a_event->actorValue);
				if (info) {
					const auto text = std::format("{} increased to {}", info->GetFullName(), std::lround(level));
					Send(std::format(R"("notify":{{"text":{},"head":true}})", json::Str(text)));
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event* a_event, RE::BSTEventSource<RE::LevelIncrease::Event>*) override
		{
			if (a_event && Settings::Get().notifications) {
				Send(std::format(R"("banner":{{"eyebrow":"Level up","title":"Level {}","text":"Open your skills menu to choose an attribute."}})", a_event->newLevel));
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

		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
		}
		if (auto* source = RE::SkillIncrease::GetEventSource()) {
			source->AddEventSink(Events::Get());
		}
		if (auto* source = RE::LevelIncrease::GetEventSource()) {
			source->AddEventSink(Events::Get());
		}
		PlayerUpdate::Install();
		logger::info("EmberUI installed");
	}

	void Reset()
	{
		resend = true;
		queued.clear();
	}
}
