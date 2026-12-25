#include "Subtitles.h"

#include "Json.h"

namespace
{
	std::string Trim(std::string_view a_text)
	{
		const auto first = a_text.find_first_not_of(" \t\r\n");
		if (first == std::string_view::npos) {
			return {};
		}
		return std::string(a_text.substr(first, a_text.find_last_not_of(" \t\r\n") - first + 1));
	}

	// The line the game's HUD is showing, or empty.
	std::string Shown()
	{
		auto*      ui = RE::UI::GetSingleton();
		const auto hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
		if (!hud || !hud->uiMovie) {
			return {};
		}
		RE::GFxValue holder, visible, text;
		auto*        movie = hud->uiMovie.get();
		static bool  checked = false;
		if (!checked) {
			checked = true;
			RE::GFxValue clip, field;
			logger::info("Subtitles: HUD holder found {}, text field found {}",
				movie->GetVariable(&clip, "_root.HUDMovieBaseInstance.SubtitleTextHolder") && !clip.IsUndefined(),
				movie->GetVariable(&field, "_root.HUDMovieBaseInstance.SubtitleTextHolder.textField") && !field.IsUndefined());
		}
		if (movie->GetVariable(&holder, "_root.HUDMovieBaseInstance.SubtitleTextHolder._visible") && holder.IsBool() && !holder.GetBool()) {
			return {};
		}
		if (movie->GetVariable(&visible, "_root.HUDMovieBaseInstance.SubtitleTextHolder.textField._visible") && visible.IsBool() && !visible.GetBool()) {
			return {};
		}
		if (!movie->GetVariable(&text, "_root.HUDMovieBaseInstance.SubtitleTextHolder.textField.text") || !text.IsString() || !text.GetString()) {
			return {};
		}
		return Trim(text.GetString());
	}

	// Who is saying it, matched against the game's list of lines being spoken.
	RE::NiPointer<RE::TESObjectREFR> Speaker(const std::string& a_line)
	{
		auto* manager = RE::SubtitleManager::GetSingleton();
		if (!manager) {
			return nullptr;
		}
		RE::BSSpinLockGuard guard(manager->lock);
		for (const auto& info : manager->subtitles) {
			const auto said = Trim(info.subtitle.c_str());
			if (!said.empty() && a_line.ends_with(said)) {
				return info.speaker.get();
			}
		}
		return manager->currentSpeaker.get();
	}
}

namespace subtitles
{
	std::string Above(RE::TESObjectREFR* a_speaker)
	{
		auto* camera = RE::Main::WorldRootCamera();
		auto* model = a_speaker ? a_speaker->Get3D() : nullptr;
		if (!camera || !model) {
			return "null";
		}
		// The head bone follows people who sit or lie down; other things get a fixed height.
		RE::NiPoint3 point = a_speaker->GetPosition();
		if (auto* head = model->GetObjectByName("NPC Head [Head]")) {
			point = head->world.translate;
			point.z += 24.0f;
		} else {
			point.z += 100.0f;
		}
		float x = 0.0f, y = 0.0f, z = 0.0f;
		if (!camera->WorldPtToScreenPt3(point, x, y, z, 1e-5f) || z < 0.0f || x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f) {
			return "null";
		}
		return std::format("[{},{}]", json::Num(x), json::Num(1.0f - y));
	}

	std::string Update(const Settings& a_settings)
	{
		const auto line = a_settings.subtitles ? Shown() : std::string();
		if (line.empty()) {
			return R"("subtitle":null,"subat":null)";
		}
		const auto  speaker = Speaker(line);
		static std::string logged;
		static int         count = 0;
		if (line != logged && count < 20) {
			logged = line;
			++count;
			logger::info("Subtitles: read a line of {} characters, speaker {}, lettering {}", line.size(), speaker ? "found" : "not found", a_settings.font);
		}
		std::string who;
		if (speaker && a_settings.dialogueName) {
			if (const auto* name = speaker->GetDisplayFullName()) {
				who = name;
			}
		}
		// Some lines arrive with the name already in front.
		auto said = line;
		if (!who.empty() && said.starts_with(who + ":")) {
			said = Trim(std::string_view(said).substr(who.size() + 1));
		}
		const auto at = a_settings.subtitlePlace == Settings::kAboveSpeaker ? Above(speaker.get()) : std::string("null");
		return std::format(R"("subtitle":{{"who":{},"line":{}}},"subat":{})", json::Str(who), json::Str(said), at);
	}
}
