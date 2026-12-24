#include "Quests.h"

#include "Game.h"
#include "Json.h"

#include <cctype>
#include <map>
#include <set>

namespace
{
	using State = RE::QUEST_OBJECTIVE_STATE;

	bool Same(std::string_view a_left, std::string_view a_right)
	{
		return std::ranges::equal(a_left, a_right, [](char a, char b) {
			return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
		});
	}

	// What an alias is called in this run of the quest.
	std::string AliasName(const RE::TESQuest* a_quest, std::string_view a_alias, std::uint32_t a_instance)
	{
		RE::BSReadLockGuard lock(a_quest->aliasAccessLock);
		for (const auto* alias : a_quest->aliases) {
			if (!alias || !Same(alias->aliasName.c_str(), a_alias)) {
				continue;
			}
			for (const auto* instance : a_quest->instanceData) {
				if (!instance || instance->id != a_instance) {
					continue;
				}
				for (const auto& text : instance->stringData) {
					if (text.aliasID == alias->aliasID) {
						if (const auto* form = RE::TESForm::LookupByID(text.fullNameFormID); form && *form->GetName()) {
							return form->GetName();
						}
					}
				}
			}
			if (const auto found = a_quest->refAliasMap.find(alias->aliasID); found != a_quest->refAliasMap.end()) {
				if (const auto ref = found->second.get()) {
					return ref->GetDisplayFullName();
				}
			}
		}
		return {};
	}

	std::string Global(const RE::TESQuest* a_quest, std::string_view a_name)
	{
		if (a_quest->textGlobals) {
			for (const auto* global : *a_quest->textGlobals) {
				if (global && Same(global->formEditorID.c_str(), a_name)) {
					return std::format("{}", std::lround(global->value));
				}
			}
		}
		return {};
	}

	// Fills in tags such as <Alias=Giver>, <Alias.ShortName=Giver> and <Global=Count>.
	std::string Fill(const RE::TESQuest* a_quest, std::string_view a_text, std::uint32_t a_instance)
	{
		std::string out;
		std::size_t at = 0;
		while (at < a_text.size()) {
			const auto open = a_text.find('<', at);
			const auto close = open == std::string_view::npos ? open : a_text.find('>', open);
			if (close == std::string_view::npos) {
				out += a_text.substr(at);
				break;
			}
			out += a_text.substr(at, open - at);
			const auto tag = a_text.substr(open + 1, close - open - 1);
			if (const auto equals = tag.find('='); equals != std::string_view::npos) {
				const auto kind = tag.substr(0, equals);
				const auto name = tag.substr(equals + 1);
				std::string value;
				if (kind.starts_with("Alias")) {
					value = AliasName(a_quest, name, a_instance);
				} else if (kind.starts_with("Global")) {
					value = Global(a_quest, name);
				}
				out += value.empty() ? "..." : value;
			}
			at = close + 1;
		}
		return game::Clean(out);
	}

	struct Step
	{
		const RE::BGSQuestObjective* objective;
		std::uint32_t                instance;
		State                        state;
	};

	bool Done(State a_state) { return a_state == State::kCompleted || a_state == State::kCompletedDisplayed; }
	bool Failed(State a_state) { return a_state == State::kFailed || a_state == State::kFailedDisplayed; }

	// The objectives the player has been shown, in the order they first appeared.
	std::vector<Step> Shown(RE::PlayerCharacter* a_player)
	{
		std::vector<Step> steps;
		for (const auto& entry : a_player->GetPlayerRuntimeData().objectives) {
			const auto* objective = entry.Objective;
			if (!objective || !objective->ownerQuest) {
				continue;
			}
			const auto state = entry.instanceID == objective->ownerQuest->currentInstanceID ? objective->state.get() : entry.InstanceState;
			const auto found = std::ranges::find_if(steps, [&](const Step& a_step) {
				return a_step.objective == objective && a_step.instance == entry.instanceID;
			});
			if (found == steps.end()) {
				steps.push_back({ objective, entry.instanceID, state });
			} else {
				found->state = state;
			}
		}
		std::erase_if(steps, [](const Step& a_step) { return a_step.state == State::kDormant; });
		return steps;
	}

	// The newest journal entry the player has for this quest.
	std::string Journal(RE::PlayerCharacter* a_player, RE::TESQuest* a_quest)
	{
		std::string text;
		int         newest = -1;
		for (auto* item : a_player->GetPlayerRuntimeData().questLog) {
			if (!item || item->owner != a_quest || !item->hasLogEntry || !item->owningStage) {
				continue;
			}
			const int stage = item->owningStage->data.index;
			// The stage the quest is at wins; otherwise the highest reached.
			const int rank = stage == a_quest->currentStage ? 0x10000 : stage;
			if (rank < newest) {
				continue;
			}
			if (const char* entry = item->GetLogEntry(a_quest); entry && *entry) {
				text = Fill(a_quest, entry, a_quest->currentInstanceID);
				newest = rank;
			}
		}
		return text;
	}

	std::map<std::pair<const RE::BGSQuestObjective*, std::uint32_t>, State> seen;
	std::set<const RE::TESQuest*>                                           finished;
	std::set<const RE::TESQuest*>                                           started;  // had a live or finished objective
	bool                                                                    primed = false;
}

namespace quests
{
	std::string Current(RE::PlayerCharacter* a_player, const RE::TESQuest* a_quest)
	{
		std::string list;
		int         count = 0;
		for (const auto& step : Shown(a_player)) {
			if (step.objective->ownerQuest != a_quest || step.state != State::kDisplayed || ++count > 4) {
				continue;
			}
			const auto text = Fill(a_quest, step.objective->displayText.c_str(), step.instance);
			list += std::format("{}{}", list.empty() ? "" : ",", json::Str(text));
		}
		return list;
	}

	bool IsName(RE::PlayerCharacter* a_player, const std::string& a_text)
	{
		for (const auto& entry : a_player->GetPlayerRuntimeData().objectives) {
			if (entry.Objective && entry.Objective->ownerQuest && a_text == game::Clean(entry.Objective->ownerQuest->GetName())) {
				return true;
			}
		}
		return false;
	}

	std::vector<std::string> Changes(RE::PlayerCharacter* a_player, bool a_startedOnly)
	{
		const auto                     steps = Shown(a_player);
		std::vector<RE::TESQuest*>     changed;
		std::set<const RE::TESQuest*>  known, fresh;
		std::set<const RE::BGSQuestObjective*> moved;

		for (const auto& [key, state] : seen) {
			known.insert(key.first->ownerQuest);
		}
		const auto mark = [&](RE::TESQuest* a_quest) {
			if (std::ranges::find(changed, a_quest) == changed.end()) {
				changed.push_back(a_quest);
			}
		};
		for (const auto& step : steps) {
			auto* quest = step.objective->ownerQuest;
			const auto found = seen.find({ step.objective, step.instance });
			if (found == seen.end() || found->second != step.state) {
				moved.insert(step.objective);
				mark(quest);
				if (!known.contains(quest)) {
					fresh.insert(quest);
				}
			}
			seen[{ step.objective, step.instance }] = step.state;
			// Failing a quest nobody was given (say, by killing its giver) leaves only failed objectives.
			if (step.state == State::kDisplayed || Done(step.state)) {
				started.insert(quest);
			}
			if (quest->IsCompleted() && finished.insert(quest).second) {
				mark(quest);
			}
		}

		std::vector<std::string> out;
		if (!primed) {
			primed = true;
			return out;
		}
		for (auto* quest : changed) {
			const std::string name = game::Clean(quest->GetName());
			if (name.empty()) {
				continue;  // hidden bookkeeping quests have no name
			}
			if (a_startedOnly && !started.contains(quest)) {
				continue;
			}
			std::vector<std::string> list;
			bool                     failed = false, open = false;
			for (const auto& step : steps) {
				if (step.objective->ownerQuest != quest) {
					continue;
				}
				const char* state = Done(step.state) ? "done" : Failed(step.state) ? "failed" : "now";
				failed = failed || Failed(step.state);
				open = open || step.state == State::kDisplayed;
				list.push_back(std::format(R"({{"t":{},"s":"{}","just":{}}})",
					json::Str(Fill(quest, step.objective->displayText.c_str(), step.instance)), state, json::Bool(moved.contains(step.objective))));
			}
			// Enough to fit the screen: the most recent ones.
			std::string joined;
			for (std::size_t i = list.size() > 6 ? list.size() - 6 : 0; i < list.size(); ++i) {
				joined += std::format("{}{}", joined.empty() ? "" : ",", list[i]);
			}
			const char* title = quest->IsCompleted() ? "Quest completed" : fresh.contains(quest) ? "New quest" : failed && !open ? "Quest failed" : "Quest updated";
			out.push_back(std::format(R"("quest":{{"title":"{}","name":{},"text":{},"steps":[{}]}})",
				title, json::Str(name), json::Str(Journal(a_player, quest)), joined));
		}
		return out;
	}

	void Reset()
	{
		seen.clear();
		finished.clear();
		started.clear();
		primed = false;
	}
}
