#include "Placing.h"

#include "Inventory.h"
#include "Json.h"
#include "Settings.h"

#include <thread>

namespace
{
	PRISMA_UI_API::IVPrismaUI1* prisma = nullptr;
	PrismaView                  view = 0;
	std::function<void()>       closed;
	std::atomic_bool            due = false;
	std::atomic_bool            active = false;
	std::atomic_bool            watching = false;

	std::chrono::steady_clock::time_point opened;

	void Close()
	{
		if (!active.exchange(false) || !prisma) {
			return;
		}
		inventory::ShowPointer(true);
		prisma->Unfocus(view);
		closed();
	}

	// "clock,0,1,0;compass,1,1,0;...": the part, its position, its order there and the way it faces.
	// "move:armour,40,-12" is how far a row or part of the stat card is from its own place.
	void Save(const std::string& a_text)
	{
		std::vector<Settings::Chosen> chosen;
		std::vector<Settings::Moved>  moved;
		for (std::size_t at = 0; at < a_text.size();) {
			const auto end = (std::min)(a_text.find(';', at), a_text.size());
			const auto part = a_text.substr(at, end - at);
			at = end + 1;
			char name[32]{};
			int  zone = 0, order = 0, face = 0;
			if (sscanf_s(part.c_str(), "%31[a-z],%d,%d,%d", name, static_cast<unsigned>(sizeof(name)), &zone, &order, &face) == 4) {
				chosen.push_back({ name, zone, order, face });
			} else if (sscanf_s(part.c_str(), "move:%31[a-z],%d,%d", name, static_cast<unsigned>(sizeof(name)), &zone, &order) == 3) {
				moved.push_back({ name, zone, order });
			}
		}
		Settings::Get().SetPlaces(chosen, moved);
		logger::info("HUD placed: {}", a_text);
	}

	void Press(const char* a_button)
	{
		SKSE::GetTaskInterface()->AddTask([button = std::string(a_button)]() {
			if (active) {
				prisma->InteropCall(view, "placePad", button.c_str());
			}
		});
	}

	class Keys : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static Keys* Get()
		{
			static Keys instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			// The press that closed the menu is not a press in here.
			if (!active || std::chrono::steady_clock::now() - opened < 250ms) {
				return RE::BSEventNotifyControl::kContinue;
			}
			for (auto* event = a_events ? *a_events : nullptr; event; event = event->next) {
				if (event->GetDevice() == RE::INPUT_DEVICE::kMouse) {
					inventory::ShowPointer(true);
				} else if (event->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
					inventory::ShowPointer(false);
					if (const auto* button = event->AsButtonEvent()) {
						Button(button);
					} else if (const auto* stick = event->AsThumbstickEvent(); stick && stick->IsLeft()) {
						Stick(stick->xValue, stick->yValue);
					}
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		void Button(const RE::ButtonEvent* a_button)
		{
			const auto code = a_button->GetIDCode();
			if (!a_button->IsDown()) {
				// Held, the D-pad keeps going. The page only takes that where things move a little at a time.
				const char* held = code == 0x0001 ? "up+" : code == 0x0002 ? "down+" : code == 0x0004 ? "left+" : code == 0x0008 ? "right+" : nullptr;
				const auto  now = std::chrono::steady_clock::now();
				if (held && a_button->IsPressed() && a_button->HeldDuration() > 0.35f && now - repeated > 50ms) {
					repeated = now;
					Press(held);
				}
				return;
			}
			// Start always leaves, even if the page does not answer.
			if (code == 0x0010) {
				SKSE::GetTaskInterface()->AddTask(Close);
				return;
			}
			const char* name = code == 0x0001 ? "up" : code == 0x0002 ? "down" : code == 0x0004 ? "left" : code == 0x0008 ? "right" :
			                   code == 0x1000 ? "a" : code == 0x2000 ? "b" : code == 0x4000 ? "x" : code == 0x8000 ? "y" :
			                   code == 0x0100 ? "lb" : code == 0x0200 ? "rb" : code == 0x0009 ? "lt" : code == 0x000A ? "rt" : nullptr;
			if (name) {
				Press(name);
			}
		}

		// One push of the stick is one step.
		void Stick(float a_x, float a_y)
		{
			const auto  reach = std::hypot(a_x, a_y);
			const char* direction = std::abs(a_y) >= std::abs(a_x) ? (a_y > 0 ? "up" : "down") : (a_x > 0 ? "right" : "left");
			if (reach < 0.35f) {
				pushed = false;
			} else if (reach > 0.6f && !pushed) {
				pushed = true;
				Press(direction);
			}
		}

		bool pushed = false;
		std::chrono::steady_clock::time_point repeated;
	};
}

namespace placing
{
	void Install(PRISMA_UI_API::IVPrismaUI1* a_prisma, PrismaView a_view, std::function<void()> a_closed)
	{
		prisma = a_prisma;
		view = a_view;
		closed = std::move(a_closed);
		prisma->RegisterJSListener(view, "hudPlace", [](const char* a_argument) {
			SKSE::GetTaskInterface()->AddTask([command = std::string(a_argument ? a_argument : "")]() {
				if (!active) {
					return;
				}
				if (command.starts_with("save:")) {
					Save(command.substr(5));
				}
				Close();
			});
		});
		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(Keys::Get());
		}
	}

	void Watch()
	{
		if (watching.exchange(true)) {
			return;
		}
		// MCM Helper writes the choice to its file from a script, a moment after the click.
		std::thread([]() {
			for (int i = 0; i < 15; ++i) {
				std::this_thread::sleep_for(100ms);
				if (Settings::PlaceWanted()) {
					SKSE::GetTaskInterface()->AddTask([]() {
						auto* ui = RE::UI::GetSingleton();
						auto* queue = RE::UIMessageQueue::GetSingleton();
						if (ui && queue && ui->IsMenuOpen(RE::JournalMenu::MENU_NAME)) {
							logger::info("Place the HUD: closing the menu");
							queue->AddMessage(RE::JournalMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
						}
					});
					break;
				}
			}
			watching = false;
		}).detach();
	}

	void Ask() { due = true; }

	bool Due() { return due; }

	void Open()
	{
		if (active || !prisma || !view || prisma->HasAnyActiveFocus()) {
			return;
		}
		due = false;
		active = true;  // before the game pauses, which would otherwise hide the HUD
		opened = std::chrono::steady_clock::now();
		if (!prisma->Focus(view, true)) {
			active = false;
			logger::warn("Place the HUD: PrismaUI would not give the HUD focus");
			return;
		}
		auto* input = RE::BSInputDeviceManager::GetSingleton();
		const bool  pad = input && input->IsGamepadEnabled();
		if (pad) {
			inventory::ShowPointer(false);
		}
		prisma->InteropCall(view, "placeStart", std::format(R"({{"pad":{}}})", json::Bool(pad)).c_str());
		logger::info("Place the HUD: open");
	}

	bool Active() { return active; }

	void Reset()
	{
		due = false;
		if (active) {
			prisma->InteropCall(view, "placePad", "b");
			Close();
		}
	}
}
