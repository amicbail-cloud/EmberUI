#include "Messages.h"

#include "Inventory.h"
#include "Json.h"
#include "Settings.h"

namespace
{
	using Clock = std::chrono::steady_clock;

	bool (*viewReady)() = nullptr;
	void (*send)(const std::string&) = nullptr;
	void (*show)() = nullptr;

	std::atomic_bool  active = false;
	std::atomic_bool  mouse = false;  // the mouse moved last, not the controller or keys
	std::string       key;            // which box this is
	std::string       last, lastAt;   // what the page has
	std::vector<std::string> buttons;
	std::string       words;
	int               chosen = 0;
	int               unread = 0;     // frames the box has not been as expected
	int               tries = 0;
	bool              left = false;   // this one is the game's to show
	bool              answered = false;
	std::atomic_bool  within = false;  // it is drawn by the inventory's page, which has the buttons, and not the HUD's
	Clock::time_point since{};        // when it came up, or was answered

	RE::MessageBoxMenu* Menu()
	{
		auto* ui = RE::UI::GetSingleton();
		return ui ? ui->GetMenu<RE::MessageBoxMenu>().get() : nullptr;
	}

	void Clear()
	{
		if (!active.exchange(false)) return;
		last.clear();
		lastAt.clear();
		if (within) {
			inventory::Box("null");
			return;
		}
		send(R"("message":null)");
		show();
	}

	// Plain words, with line breaks kept.
	std::string Plain(const char* a_text)
	{
		std::string out, tag;
		bool        in = false;
		for (const char* at = a_text ? a_text : ""; *at; ++at) {
			if (*at == '<') {
				in = true;
				tag.clear();
			} else if (*at == '>' && in) {
				in = false;
				if (tag.starts_with("br") || tag.starts_with("BR") || tag == "/p" || tag == "/P") out += '\n';
			} else if (in) {
				tag += *at;
			} else if (*at != '\r') {
				out += *at;
			}
		}
		if (in) out += '<' + tag;  // a plain "less than"
		while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
		return out;
	}

	bool Wanted()
	{
		auto*       ui = RE::UI::GetSingleton();
		const auto* player = RE::PlayerCharacter::GetSingleton();
		return Settings::Get().messageBoxes && viewReady() && ui && player && player->Is3DLoaded() &&
		       !ui->IsMenuOpen(RE::MainMenu::MENU_NAME) && !ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
	}

	// The box on show, from the game's own list. False if there is none.
	bool Read(std::string& a_key, std::string& a_words, std::vector<std::string>& a_buttons)
	{
		RE::BSSpinLockGuard guard(RE::MessageBoxMenu::GetQueueLock());
		const auto*         data = RE::MessageBoxMenu::GetCurrentMessageBoxData();
		if (!data) return false;
		a_words = Plain(data->bodyText.c_str());
		a_buttons.clear();
		for (const auto& button : data->buttonText) a_buttons.push_back(Plain(button.c_str()));
		a_key = std::format("{:X}", reinterpret_cast<std::uintptr_t>(data)) + a_words;
		for (const auto& button : a_buttons) a_key += '\n' + button;
		return !a_buttons.empty();
	}

	void Draw()
	{
		std::string list;
		for (const auto& button : buttons) list += (list.empty() ? "" : ",") + json::Str(button);
		if (within) {
			auto box = std::format(R"({{"t":{},"b":[{}]}})", json::Str(words), list);
			if (box != last) {
				last = std::move(box);
				inventory::Box(last);
			}
			return;
		}
		auto*      input = RE::BSInputDeviceManager::GetSingleton();
		const bool pad = input && input->IsGamepadEnabled() && !mouse;
		auto       next = std::format(R"("message":{{"t":{},"b":[{}],"sel":{},"pad":{}}})", json::Str(words), list, chosen, json::Bool(pad));
		if (next != last) {
			last = std::move(next);
			send(last);
		}
		// The page draws the pointer, as it is over the game's.
		std::string at = R"("msgat":null)";
		if (auto* cursor = RE::MenuCursor::GetSingleton(); cursor && mouse) {
			const auto& data = cursor->GetRuntimeData();
			if (data.screenWidthX > 0.0f && data.screenWidthY > 0.0f) {
				at = std::format(R"("msgat":[{:.4f},{:.4f}])", data.cursorPosX / data.screenWidthX, data.cursorPosY / data.screenWidthY);
			}
		}
		if (at != lastAt) {
			lastAt = std::move(at);
			send(lastAt);
		}
	}

	void Frame(RE::GFxMovieView* a_movie)
	{
		std::string              nextKey, nextWords;
		std::vector<std::string> nextButtons;
		if (const bool in = inventory::IsOpen(); in != within) {
			Clear();
			key.clear();
			within = in;
		}
		if (!Wanted() || !Read(nextKey, nextWords, nextButtons)) {
			key.clear();
			Clear();
			a_movie->SetVisible(true);
			return;
		}
		if (nextKey != key) {
			key = nextKey;
			words = nextWords;
			buttons = nextButtons;
			chosen = unread = tries = 0;
			left = answered = false;
			since = Clock::now();
			last.clear();
			logger::info("Message box with {} buttons{}: {}", buttons.size(), within ? ", in the inventory" : "", words.substr(0, 80));
		}
		if (left) {
			Clear();
			a_movie->SetVisible(true);
			return;
		}
		a_movie->SetVisible(false);
		// The game's box has to be showing the same thing before ours stands in for it.
		RE::GFxValue made;
		if (!a_movie->GetVariable(&made, "_root.MessageMenu.MessageButtons") || !made.IsArray() || made.GetArraySize() != buttons.size()) {
			if (++unread > 20) {
				logger::warn("This message box is not laid out as expected, so the game's is shown");
				left = true;
			}
			return;
		}
		if (answered && Clock::now() - since > 500ms) {
			// The same again, or the game did not take the answer.
			answered = false;
			since = Clock::now();
			if (within) last.clear();  // so that the page can answer again
			if (++tries >= 3) {
				logger::warn("The message box did not take the answer, so the game's is shown");
				left = true;
				return;
			}
		}
		const bool fresh = !active.exchange(true);
		if (!answered) Draw();
		if (fresh && !within) show();
	}

	void Choose(int a_button)
	{
		std::string              nowKey, nowWords;
		std::vector<std::string> nowButtons;
		auto*                    menu = Menu();
		if (!active || answered || !menu || !menu->uiMovie || !menu->fxDelegate || a_button < 0 || a_button >= static_cast<int>(buttons.size()) ||
			!Read(nowKey, nowWords, nowButtons) || nowKey != key) {
			return;
		}
		answered = true;
		since = Clock::now();
		RE::PlaySound("UIMenuOK");
		logger::info("Message box: button {} of {}, {}", a_button + 1, buttons.size(), buttons[static_cast<std::size_t>(a_button)]);
		// As the box's own file does it: a number to reply to, which is not used, then the button.
		const RE::GFxValue args[]{ RE::GFxValue(0.0), RE::GFxValue(static_cast<double>(a_button)) };
		const auto         delegate = menu->fxDelegate;
		const auto         movie = menu->uiMovie;
		delegate->Callback(movie.get(), "buttonPress", args, 2);
	}

	enum class Do
	{
		kNone,
		kBack,  // left or up
		kOn,
		kFirst,
		kLast,
		kPick,
		kLeave,
		kClick
	};

	void Perform(Do a_what)
	{
		// What brought the box up must not answer it.
		if (!active || answered || Clock::now() - since < 300ms) return;
		const int  count = static_cast<int>(buttons.size());
		const int  before = chosen;
		switch (a_what) {
		case Do::kBack:
			chosen = std::max(0, chosen - 1);
			break;
		case Do::kOn:
			chosen = std::min(count - 1, chosen + 1);
			break;
		case Do::kFirst:
			chosen = 0;
			break;
		case Do::kLast:
			chosen = count - 1;
			break;
		case Do::kPick:
			Choose(chosen);
			return;
		case Do::kLeave:
			if (count == 1) Choose(0);
			return;
		case Do::kClick:
			send(R"("msgclick":true)");
			return;
		default:
			return;
		}
		if (chosen != before) {
			RE::PlaySound("UIMenuFocus");
			Draw();
		}
	}

	Do Meaning(const RE::ButtonEvent* a_button)
	{
		const auto code = a_button->GetIDCode();
		switch (a_button->GetDevice()) {
		case RE::INPUT_DEVICE::kGamepad:
			switch (code) {
			case 0x0001:
			case 0x0004: return Do::kBack;
			case 0x0002:
			case 0x0008: return Do::kOn;
			case 0x0100: return Do::kFirst;
			case 0x0200: return Do::kLast;
			case 0x1000: return Do::kPick;
			case 0x2000: return Do::kLeave;
			default: return Do::kNone;
			}
		case RE::INPUT_DEVICE::kKeyboard:
			switch (code) {
			case 0xC8:
			case 0xCB:
			case 0x11:
			case 0x1E: return Do::kBack;
			case 0xD0:
			case 0xCD:
			case 0x1F:
			case 0x20: return Do::kOn;
			case 0xC7:
			case 0xC9: return Do::kFirst;
			case 0xCF:
			case 0xD1: return Do::kLast;
			case 0x1C:
			case 0x9C:
			case 0x12: return Do::kPick;
			case 0x01:
			case 0x0F: return Do::kLeave;
			default: return Do::kNone;
			}
		case RE::INPUT_DEVICE::kMouse: return code == 0 ? Do::kClick : code == 8 ? Do::kBack : code == 9 ? Do::kOn : Do::kNone;
		default: return Do::kNone;
		}
	}

	void Later(Do a_what)
	{
		SKSE::GetTaskInterface()->AddTask([a_what]() { Perform(a_what); });
	}

	class Input : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static Input* Get()
		{
			static Input instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			for (auto* event = a_events ? *a_events : nullptr; event && active && !within; event = event->next) {
				if (const auto* button = event->AsButtonEvent()) {
					const auto what = Meaning(button);
					if (what == Do::kNone) continue;
					if (button->IsDown()) {
						if (button->GetDevice() != RE::INPUT_DEVICE::kMouse) mouse = false;
						repeat = Clock::now() + 400ms;
						Later(what);
					} else if (button->IsHeld() && (what == Do::kBack || what == Do::kOn) && Clock::now() >= repeat) {
						repeat = Clock::now() + 110ms;
						Later(what);
					}
				} else if (const auto* stick = event->AsThumbstickEvent(); stick && stick->IsLeft()) {
					const float x = stick->xValue, y = stick->yValue;
					const int   way = std::hypot(x, y) < 0.6f ? 0 : std::abs(y) >= std::abs(x) ? (y > 0 ? -1 : 1) : (x > 0 ? 1 : -1);
					if (way && (way != pushed || Clock::now() >= repeat)) {
						repeat = Clock::now() + (way != pushed ? 400ms : 110ms);
						mouse = false;
						Later(way < 0 ? Do::kBack : Do::kOn);
					}
					pushed = way;
				} else if (event->GetEventType() == RE::INPUT_EVENT_TYPE::kMouseMove) {
					mouse = true;
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		Clock::time_point repeat{};
		int               pushed{};
	};

	struct AdvanceMovie
	{
		static void Thunk(RE::MessageBoxMenu* a_menu, float a_interval, std::uint32_t a_time)
		{
			original(a_menu, a_interval, a_time);
			if (auto* movie = a_menu->uiMovie.get()) Frame(movie);
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	// While ours is up the game's box behind it must not hear the same buttons.
	struct ProcessMessage
	{
		static RE::UI_MESSAGE_RESULTS Thunk(RE::MessageBoxMenu* a_menu, RE::UIMessage& a_message)
		{
			const auto type = a_message.type.get();
			if (active && (type == RE::UI_MESSAGE_TYPE::kScaleformEvent || type == RE::UI_MESSAGE_TYPE::kUserEvent)) {
				return RE::UI_MESSAGE_RESULTS::kHandled;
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
			if (a_event && !a_event->opening && a_event->menuName == RE::MessageBoxMenu::MENU_NAME) {
				SKSE::GetTaskInterface()->AddTask([]() {
					// Another may have come up in its place.
					if (!Menu()) {
						key.clear();
						Clear();
					}
				});
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};
}

namespace messages
{
	void Install(bool (*a_viewReady)(), void (*a_send)(const std::string&), void (*a_show)())
	{
		viewReady = a_viewReady;
		send = a_send;
		show = a_show;
		REL::Relocation<std::uintptr_t> menu{ RE::VTABLE_MessageBoxMenu[0] };
		ProcessMessage::original = menu.write_vfunc(0x4, ProcessMessage::Thunk);
		AdvanceMovie::original = menu.write_vfunc(0x5, AdvanceMovie::Thunk);
		if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) input->AddEventSink(Input::Get());
	}

	bool Active() { return active && !within; }

	bool Waiting()
	{
		RE::BSSpinLockGuard guard(RE::MessageBoxMenu::GetQueueLock());
		return RE::MessageBoxMenu::GetCurrentMessageBoxData() != nullptr;
	}

	void Answer(int a_button)
	{
		if (within) Choose(a_button);
	}

	void Picked(const char* a_what)
	{
		if (!a_what || (a_what[0] != 'h' && a_what[0] != 'c')) return;
		SKSE::GetTaskInterface()->AddTask([click = a_what[0] == 'c', button = std::atoi(a_what + 1)]() {
			if (!active || !mouse || button < 0 || button >= static_cast<int>(buttons.size())) return;
			chosen = button;
			if (click) {
				Choose(button);
			} else {
				Draw();
			}
		});
	}
}
