#include "Effects.h"

#include <cctype>

namespace
{
	// Earlier in the list wins when an item has several effects.
	constexpr std::array kOrder{ "chaos", "fire", "frost", "shock", "sun", "poison", "absorb", "drainmp", "drainsp",
		"soul", "paralyse", "fear", "heal", "conjure", "illusion", "alter", "arcane" };

	std::size_t Rank(std::string_view a_look)
	{
		for (std::size_t i = 0; i < kOrder.size(); ++i) {
			if (a_look == kOrder[i]) {
				return i;
			}
		}
		return kOrder.size();
	}

	// English words only: a few effects (sun damage, chaos) have no marker in their data but their name.
	bool HasWord(std::string_view a_name, std::string_view a_word)
	{
		std::string low;
		for (const char c : a_name) {
			low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		for (auto at = low.find(a_word); at != std::string::npos; at = low.find(a_word, at + 1)) {
			const auto end = at + a_word.size();
			const bool before = at == 0 || !std::isalpha(static_cast<unsigned char>(low[at - 1]));
			const bool after = end == low.size() || !std::isalpha(static_cast<unsigned char>(low[end]));
			if (before && after) {
				return true;
			}
		}
		return false;
	}
}

namespace fx
{
	const char* Of(const RE::EffectSetting* a_effect)
	{
		if (!a_effect) {
			return "arcane";
		}
		using Type = RE::EffectArchetypes::ArchetypeID;
		const auto&            data = a_effect->data;
		const bool             harmful = a_effect->IsHostile() || a_effect->IsDetrimental();
		const std::string_view name = a_effect->GetName();

		if (HasWord(name, "chaos")) return "chaos";
		if (HasWord(name, "sun")) return "sun";
		if (harmful) {
			if (a_effect->HasKeywordString("MagicDamageFire") || data.resistVariable == RE::ActorValue::kResistFire) return "fire";
			if (a_effect->HasKeywordString("MagicDamageFrost") || data.resistVariable == RE::ActorValue::kResistFrost) return "frost";
			if (a_effect->HasKeywordString("MagicDamageShock") || data.resistVariable == RE::ActorValue::kResistShock) return "shock";
			if (data.resistVariable == RE::ActorValue::kPoisonResist || data.resistVariable == RE::ActorValue::kResistDisease) return "poison";
		}

		switch (a_effect->GetArchetype()) {
		case Type::kAbsorb:
			return data.primaryAV == RE::ActorValue::kMagicka ? "drainmp" : data.primaryAV == RE::ActorValue::kStamina ? "drainsp" : "absorb";
		case Type::kSoulTrap:
			return "soul";
		case Type::kParalysis:
			return "paralyse";
		case Type::kDemoralize:
			return "fear";
		case Type::kTurnUndead:
			return "sun";
		case Type::kBanish:
		case Type::kBoundWeapon:
		case Type::kSummonCreature:
		case Type::kReanimate:
		case Type::kCommandSummoned:
			return "conjure";
		case Type::kCalm:
		case Type::kFrenzy:
		case Type::kRally:
		case Type::kInvisibility:
			return "illusion";
		case Type::kLight:
		case Type::kDarkness:
		case Type::kDetectLife:
		case Type::kNightEye:
		case Type::kTelekinesis:
		case Type::kEtherealize:
		case Type::kLock:
		case Type::kOpen:
		case Type::kSlowTime:
			return "alter";
		default:
			break;
		}

		if (harmful) {
			if (data.primaryAV == RE::ActorValue::kMagicka) return "drainmp";
			if (data.primaryAV == RE::ActorValue::kStamina) return "drainsp";
		} else if (data.primaryAV == RE::ActorValue::kHealth) {
			return "heal";
		}

		switch (data.associatedSkill) {
		case RE::ActorValue::kRestoration:
			return "heal";
		case RE::ActorValue::kConjuration:
			return "conjure";
		case RE::ActorValue::kIllusion:
			return "illusion";
		case RE::ActorValue::kAlteration:
			return "alter";
		default:
			return "arcane";
		}
	}

	const char* Of(const RE::MagicItem* a_item)
	{
		if (!a_item) {
			return "";
		}
		if (HasWord(a_item->GetName(), "chaos")) {
			return "chaos";
		}
		const char* best = "arcane";
		for (const auto* effect : a_item->effects) {
			if (effect && effect->baseEffect) {
				const char* look = Of(effect->baseEffect);
				if (Rank(look) < Rank(best)) {
					best = look;
				}
			}
		}
		return best;
	}
}
