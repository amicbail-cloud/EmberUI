#include "Dialogue.h"

#include "Inventory.h"
#include "Json.h"
#include "Settings.h"
#include "Subtitles.h"

namespace
{
	bool (*viewReady)() = nullptr;
	void (*send)(const std::string&) = nullptr;

	std::string last;    // what the view has; empty when it shows nothing
	std::string lastAt;  // where the speaker's head was last sent

	void Clear()
	{
		if (!last.empty()) {
			last.clear();
			lastAt.clear();
			send(R"("dialogue":null)");
		}
	}

	std::string Text(const RE::GFxValue& a_value)
	{
		return a_value.IsString() && a_value.GetString() ? a_value.GetString() : "";
	}

	double Number(RE::GFxMovieView* a_movie, const char* a_path, double a_default)
	{
		RE::GFxValue value;
		return a_movie->GetVariable(&value, a_path) && value.IsNumber() ? value.GetNumber() : a_default;
	}

	// Instance names read from the game's dialoguemenu.swf. A replacer that renames them is left alone.
	std::string Read(RE::GFxMovieView* a_movie)
	{
		RE::GFxValue entries, subtitle, speaker, faded;
		if (!a_movie->GetVariable(&entries, "_root.DialogueMenu_mc.TopicListHolder.List_mc.EntriesA") || !entries.IsArray() ||
			!a_movie->GetVariable(&subtitle, "_root.DialogueMenu_mc.SubtitleText.text") ||
			!a_movie->GetVariable(&speaker, "_root.DialogueMenu_mc.SpeakerName.text")) {
			return {};
		}
		// The menu is fading out.
		if (a_movie->GetVariable(&faded, "_root.DialogueMenu_mc.bFadedIn") && faded.IsBool() && !faded.GetBool()) {
			return {};
		}

		// 1 the list is up, 3 it is sliding in; otherwise the other person is talking.
		const auto state = Number(a_movie, "_root.DialogueMenu_mc.eMenuState", 0.0);
		std::string list;
		if (state == 1.0 || state == 3.0) {
			for (std::uint32_t i = 0; i < entries.GetArraySize(); ++i) {
				RE::GFxValue entry, text, fresh;
				if (!entries.GetElement(i, &entry) || !entry.IsObject() || !entry.GetMember("text", &text)) {
					continue;
				}
				bool said = false;
				if (entry.GetMember("topicIsNew", &fresh)) {
					said = (fresh.IsBool() && !fresh.GetBool()) || (fresh.IsNumber() && fresh.GetNumber() == 0.0);
				}
				list += std::format(R"({}{{"t":{},"said":{}}})", list.empty() ? "" : ",", json::Str(Text(text)), json::Bool(said));
			}
		}

		double selected = Number(a_movie, "_root.DialogueMenu_mc.TopicListHolder.List_mc.iSelectedIndex", -1.0);
		if (selected < 0.0) {
			selected = Number(a_movie, "_root.DialogueMenu_mc.TopicListHolder.List_mc.iScrollPosition", 0.0);
		}

		const auto& settings = Settings::Get();
		auto* input = RE::BSInputDeviceManager::GetSingleton();
		auto* player = RE::PlayerCharacter::GetSingleton();
		return std::format(R"("dialogue":{{"who":{},"line":{},"sel":{},"left":{},"pad":{},"gold":{},"choices":[{}]}})",
			json::Str(settings.dialogueName ? Text(speaker) : ""), json::Str(Text(subtitle)), static_cast<int>(selected),
			json::Bool(settings.dialogueSide == 1), json::Bool(input && input->IsGamepadEnabled()), player ? player->GetGoldAmount() : 0, list);
	}

	struct AdvanceMovie
	{
		static void Thunk(RE::DialogueMenu* a_menu, float a_interval, std::uint32_t a_time)
		{
			original(a_menu, a_interval, a_time);
			auto* movie = a_menu->uiMovie.get();
			// Trading, or a follower's things, open over the conversation, which waits unseen behind them.
			if (const bool behind = inventory::IsOpen(); movie && (behind || hidden)) {
				movie->SetVisible(!behind);
				hidden = behind;
				if (behind) {
					Clear();
					return;
				}
			}
			if (!movie || !Settings::Get().dialogue || !viewReady()) {
				return;
			}
			auto next = Read(movie);
			if (next.empty()) {
				Clear();
				return;
			}
			// Clear rather than hidden, so the mouse still works as it does in the game.
			movie->SetVariable("_root.DialogueMenu_mc._alpha", RE::GFxValue(0.0));
			if (next != last) {
				last = std::move(next);
				send(last);
			}
			// Sent on its own, as the camera moves while the lines stay the same.
			std::string at = R"("talkat":null)";
			const auto* topics = RE::MenuTopicManager::GetSingleton();
			if (topics && Settings::Get().talkPlace == Settings::kAboveSpeaker) {
				at = R"("talkat":)" + subtitles::Above(topics->speaker.get().get());
			}
			if (at != lastAt) {
				lastAt = std::move(at);
				send(lastAt);
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;
		static inline bool hidden = false;
	};

	// What is pressed in our screen is not for the conversation behind it.
	struct ProcessMessage
	{
		static RE::UI_MESSAGE_RESULTS Thunk(RE::DialogueMenu* a_menu, RE::UIMessage& a_message)
		{
			const auto type = a_message.type.get();
			if (inventory::IsOpen() && (type == RE::UI_MESSAGE_TYPE::kScaleformEvent || type == RE::UI_MESSAGE_TYPE::kUserEvent)) {
				return RE::UI_MESSAGE_RESULTS::kPassOn;
			}
			return original(a_menu, a_message);
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	class Events : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && !a_event->opening && a_event->menuName == RE::DialogueMenu::MENU_NAME) {
				Clear();
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};
}

namespace dialogue
{
	void Install(bool (*a_viewReady)(), void (*a_send)(const std::string&))
	{
		viewReady = a_viewReady;
		send = a_send;
		REL::Relocation<std::uintptr_t> menu{ RE::VTABLE_DialogueMenu[0] };
		ProcessMessage::original = menu.write_vfunc(0x4, ProcessMessage::Thunk);
		AdvanceMovie::original = menu.write_vfunc(0x5, AdvanceMovie::Thunk);
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
		}
	}

	bool Active()
	{
		auto* ui = RE::UI::GetSingleton();
		return !last.empty() && ui && ui->IsShowingMenus() && !ui->GameIsPaused() && ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
	}
}
