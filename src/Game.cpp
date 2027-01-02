#include "Game.h"
#include "Inventory.h"
#include "Effects.h"
#include "Icons.h"
#include "Json.h"
#include "Quests.h"
#include "Settings.h"

#include <Windows.h>

namespace
{
	constexpr float kUnitsPerMetre = 70.0f;
	constexpr float kDegrees = 180.0f / std::numbers::pi_v<float>;

	// Maximum includes temporary changes (potions, enchantments, survival penalties).
	std::pair<float, float> Attribute(RE::Actor* a_player, RE::ActorValue a_value)
	{
		auto*       owner = a_player->AsActorValueOwner();
		const float current = owner->GetActorValue(a_value);
		const float maximum = owner->GetPermanentActorValue(a_value) +
		                      a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, a_value);
		return { (std::max)(current, 0.0f), (std::max)(maximum, 1.0f) };
	}

	float Heading(RE::PlayerCharacter* a_player)
	{
		if (const auto* camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
			const auto& rotate = camera->cameraRoot->world.rotate;
			return std::atan2(rotate.entry[0][1], rotate.entry[1][1]) * kDegrees;
		}
		return a_player->data.angle.z * kDegrees;
	}

	float Relative(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to, float a_heading)
	{
		float angle = std::atan2(a_to.x - a_from.x, a_to.y - a_from.y) * kDegrees - a_heading;
		while (angle > 180.0f) angle -= 360.0f;
		while (angle < -180.0f) angle += 360.0f;
		return angle;
	}

	float Flat(const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
	{
		return std::hypot(a_to.x - a_from.x, a_to.y - a_from.y);
	}

	// Positions only compare inside one interior cell or one worldspace.
	bool SameSpace(RE::TESObjectREFR* a_player, RE::TESObjectREFR* a_other)
	{
		const auto* mine = a_player->GetParentCell();
		const auto* theirs = a_other->GetParentCell();
		if (mine && mine->IsInteriorCell()) {
			return mine == theirs;
		}
		if (theirs && theirs->IsInteriorCell()) {
			return false;
		}
		return a_player->GetWorldspace() == a_other->GetWorldspace();
	}

	const char* WeaponIcon(const RE::TESObjectWEAP* a_weapon)
	{
		switch (a_weapon->GetWeaponType()) {
		case RE::WEAPON_TYPE::kOneHandDagger:
			return "dagger";
		case RE::WEAPON_TYPE::kOneHandAxe:
		case RE::WEAPON_TYPE::kOneHandMace:
		case RE::WEAPON_TYPE::kTwoHandAxe:
			return "axe";
		case RE::WEAPON_TYPE::kBow:
		case RE::WEAPON_TYPE::kCrossbow:
			return "bow";
		case RE::WEAPON_TYPE::kStaff:
			return "gem";
		default:
			return "sword";
		}
	}

	// The look for an arrow or bolt that explodes with an enchantment (the elemental kinds).
	const char* AmmoLook(RE::TESAmmo* a_ammo)
	{
		const auto* projectile = a_ammo->GetRuntimeData().data.projectile;
		const auto* explosion = projectile ? projectile->data.explosionType : nullptr;
		return explosion && explosion->formEnchanting ? fx::Of(explosion->formEnchanting) : "";
	}

	// One hand's contents, or an empty string for an empty hand.
	std::string Hand(RE::PlayerCharacter* a_player, bool a_left)
	{
		auto* form = a_player->GetEquippedObject(a_left);
		if (!form) {
			return {};
		}
		const char* label = a_left ? "Left hand" : "Right hand";
		const char* icon = "gem";
		const char* colour = "var(--ink)";
		std::string name = form->GetName();
		std::string sub;
		std::string charge = "null";
		const char* look = "";
		bool        poisoned = false;

		if (auto* spell = form->As<RE::SpellItem>()) {
			look = fx::Of(spell);
			const auto school = spell->GetAssociatedSkill();
			if (school == RE::ActorValue::kDestruction) {
				icon = "flame";
				colour = "var(--sp-fire,#e8864e)";
			} else if (school == RE::ActorValue::kRestoration) {
				icon = "heal";
				colour = "var(--acc)";
			}
			const auto cost = std::lround(spell->CalculateMagickaCost(a_player));
			sub = cost > 0 ? std::format("{} magicka", cost) : "";
		} else if (auto* weapon = form->As<RE::TESObjectWEAP>()) {
			icon = WeaponIcon(weapon);
			if (weapon->formEnchanting) {
				look = fx::Of(weapon->formEnchanting);
			}
			if (auto* entry = a_player->GetEquippedEntryData(a_left)) {
				name = entry->GetDisplayName();
				poisoned = entry->IsPoisoned();
				if (const auto* enchantment = entry->GetEnchantment()) {
					sub = enchantment->GetName();
					look = fx::Of(enchantment);
					float maximum = static_cast<float>(weapon->amountofEnchantment);
					if (entry->extraLists) {
						for (auto* list : *entry->extraLists) {
							const auto* extra = list ? list->GetByType<RE::ExtraEnchantment>() : nullptr;
							if (extra && extra->charge) {
								maximum = static_cast<float>(extra->charge);
							}
						}
					}
					if (maximum > 0.0f) {
						const float current = a_player->AsActorValueOwner()->GetActorValue(
							a_left ? RE::ActorValue::kLeftItemCharge : RE::ActorValue::kRightItemCharge);
						charge = std::format("{:.2f}", std::clamp(current / maximum, 0.0f, 1.0f));
					}
				}
			}
		} else if (form->Is(RE::FormType::Armor)) {
			icon = "shield";
			if (auto* entry = a_player->GetEquippedEntryData(a_left)) {
				name = entry->GetDisplayName();
				if (const auto* enchantment = entry->GetEnchantment()) {
					look = fx::Of(enchantment);
				}
			}
		} else if (form->Is(RE::FormType::Light)) {
			icon = "torch";
			look = "fire";
		} else if (auto* scroll = form->As<RE::ScrollItem>()) {
			look = fx::Of(scroll);
		}

		return std::format(R"({{"hand":"{}","n":{},"s":{},"i":"{}","c":"{}","charge":{},"fx":"{}","poisoned":{},"m":"{}"}})",
			label, json::Str(game::Clean(name)), json::Str(game::Clean(sub)), icon, colour, charge, look, json::Bool(poisoned),
			icons::Id(form, icons::kHud));
	}
}

namespace game
{
	const char* ItemIcon(RE::TESBoundObject* a_object)
	{
		if (a_object->IsGold()) return "coin";
		if (a_object->IsLockpick()) return "pick";
		if (const auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			switch (weapon->GetWeaponType()) {
			case RE::WEAPON_TYPE::kOneHandDagger:
				return "dagger";
			case RE::WEAPON_TYPE::kOneHandAxe:
			case RE::WEAPON_TYPE::kOneHandMace:
			case RE::WEAPON_TYPE::kTwoHandAxe:
				return "axe";
			case RE::WEAPON_TYPE::kBow:
			case RE::WEAPON_TYPE::kCrossbow:
				return "bow";
			case RE::WEAPON_TYPE::kStaff:
				return "gem";
			default:
				return "sword";
			}
		}
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) {
			return armor->IsShield() ? "shield" : "armor";
		}
		switch (a_object->GetFormType()) {
		case RE::FormType::Ammo:
			return "arrow";
		case RE::FormType::AlchemyItem:
			return a_object->As<RE::AlchemyItem>()->IsFood() ? "food" : "potion";
		case RE::FormType::Ingredient:
			return "leaf";
		case RE::FormType::Book:
		case RE::FormType::Scroll:
			return "book";
		case RE::FormType::KeyMaster:
			return "key";
		case RE::FormType::SoulGem:
			return "gem";
		case RE::FormType::Light:
			return "torch";
		default:
			return "bag";
		}
	}

	std::string Clean(std::string_view a_text)
	{
		std::string out;
		bool        tag = false;
		for (const char c : a_text) {
			if (c == '<') {
				tag = true;
			} else if (c == '>') {
				tag = false;
			} else if (!tag) {
				out += (c == '\n' || c == '\r') ? ' ' : c;
			}
		}
		return out;
	}

	std::string ButtonName(RE::INPUT_DEVICE a_device, std::uint32_t a_code)
	{
		if (a_device == RE::INPUT_DEVICE::kGamepad) {
			switch (a_code) {
			case 0x0002:
				return "D-PAD DOWN";
			case 0x0009:
				return "LT";
			case 0x000A:
				return "RT";
			case 0x0100:
				return "LB";
			case 0x0200:
				return "RB";
			case 0x0040:
				return "LS";
			case 0x0080:
				return "RS";
			case 0x2000:
				return "B";
			case 0x4000:
				return "X";
			case 0x8000:
				return "Y";
			default:
				return "A";
			}
		}
		if (a_device == RE::INPUT_DEVICE::kMouse) {
			return a_code == 0 ? "LMB" : a_code == 1 ? "RMB" : a_code == 2 ? "MMB" : "Mouse";
		}
		char name[32]{};
		if (GetKeyNameTextA(static_cast<LONG>(a_code << 16), name, sizeof(name)) > 0) {
			return name;
		}
		return "E";
	}

	std::string KeyName(const char* a_event)
	{
		auto* controls = RE::ControlMap::GetSingleton();
		auto* input = RE::BSInputDeviceManager::GetSingleton();
		if (!controls || !input) {
			return "E";
		}
		const auto device = input->IsGamepadEnabled() ? RE::INPUT_DEVICE::kGamepad : RE::INPUT_DEVICE::kKeyboard;
		return ButtonName(device, controls->GetMappedKey(a_event, device));
	}

	std::string LowMagicka(RE::PlayerCharacter* a_player)
	{
		const float current = a_player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kMagicka);
		float       cost = 0.0f;
		// The cheapest equipped spell that cannot be paid for. Concentration spells have no one-off cost to mark.
		for (const bool left : { true, false }) {
			auto* form = a_player->GetEquippedObject(left);
			auto* spell = form && form->Is(RE::FormType::Spell) ? form->As<RE::SpellItem>() : nullptr;
			if (!spell || spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration) {
				continue;
			}
			const float needs = spell->CalculateMagickaCost(a_player);
			if (needs > current && (cost == 0.0f || needs < cost)) {
				cost = needs;
			}
		}
		return std::format(R"("lowmp":{{"cost":{}}})", std::lround(cost));
	}

	std::string Equipment(RE::PlayerCharacter* a_player)
	{
		const auto* state = a_player->AsActorState();
		const bool  drawn = state && state->IsWeaponDrawn();

		auto*       right = a_player->GetEquippedObject(false);
		const auto* weapon = right ? right->As<RE::TESObjectWEAP>() : nullptr;
		const bool  twoHands = weapon && (weapon->IsBow() || weapon->IsCrossbow() || weapon->IsTwoHandedSword() ||
                                            weapon->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe);

		std::string hands;
		if (!twoHands) {
			hands = Hand(a_player, true);
		}
		if (const auto one = Hand(a_player, false); !one.empty()) {
			if (!hands.empty()) hands += ',';
			hands += one;
		}

		std::string ammo = "null";
		if (auto* arrows = a_player->GetCurrentAmmo(); arrows && weapon && (weapon->IsBow() || weapon->IsCrossbow())) {
			std::int32_t count = 0;
			for (const auto& [object, amount] : a_player->GetInventoryCounts()) {
				if (object == arrows) {
					count = amount;
				}
			}
			ammo = std::format(R"({{"n":{},"count":{},"fx":"{}","m":"{}"}})", json::Str(arrows->GetName()), count, AmmoLook(arrows), icons::Id(arrows, icons::kHud));
		}

		std::string shout = "null";
		if (const auto* power = a_player->GetActorRuntimeData().selectedPower) {
			// The longest wait seen since the shout was used sets the full length of the ring.
			static float longest = 0.0f;
			const float  wait = (std::max)(a_player->GetVoiceRecoveryTime(), 0.0f);
			longest = wait > 0.0f ? (std::max)(longest, wait) : 0.0f;
			shout = std::format(R"({{"name":{},"m":"{}","cd":{},"max":{}}})", json::Str(power->GetName()), icons::Id(const_cast<RE::TESForm*>(power), icons::kHud),
				static_cast<int>(std::ceil(wait)), static_cast<int>(std::ceil((std::max)(longest, 1.0f))));
		}

		return std::format(R"("weapon":{{"drawn":{},"two":{},"hands":[{}],"ammo":{}}},"shout":{})", json::Bool(drawn), json::Bool(twoHands), hands, ammo, shout);
	}

	std::string Locks(RE::PlayerCharacter* a_player, const std::array<float, 3>& a_penalties)
	{
		constexpr std::array values{ RE::ActorValue::kHealth, RE::ActorValue::kMagicka, RE::ActorValue::kStamina };
		std::array<float, 3> drained{};

		// Effects that lower an attribute until they are cured (diseases and the like), not ordinary damage.
		if (auto* effects = a_player->AsMagicTarget()->GetActiveEffectList()) {
			for (const auto* active : *effects) {
				if (!active || !active->effect || !active->effect->baseEffect ||
					active->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled)) {
					continue;
				}
				using Flag = RE::EffectSetting::EffectSettingData::Flag;
				const auto& data = active->effect->baseEffect->data;
				if (!data.flags.all(Flag::kDetrimental) || !data.flags.all(Flag::kRecover)) {
					continue;
				}
				for (std::size_t i = 0; i < values.size(); ++i) {
					if (data.primaryAV == values[i]) {
						drained[i] += std::abs(active->magnitude);
					}
				}
			}
		}

		std::array<float, 3> share{};
		for (std::size_t i = 0; i < values.size(); ++i) {
			const float maximum = Attribute(a_player, values[i]).second;
			const float whole = maximum + drained[i];
			const float left = whole > 0.0f ? maximum / whole : 1.0f;
			share[i] = std::clamp(1.0f - left * (1.0f - a_penalties[i]), 0.0f, 0.9f);
		}
		return std::format(R"("lock":{{"hp":{:.3f},"mp":{:.3f},"sp":{:.3f}}})", share[0], share[1], share[2]);
	}

	std::string Vitals(RE::PlayerCharacter* a_player)
	{
		const auto [hp, hpMax] = Attribute(a_player, RE::ActorValue::kHealth);
		const auto [mp, mpMax] = Attribute(a_player, RE::ActorValue::kMagicka);
		const auto [sp, spMax] = Attribute(a_player, RE::ActorValue::kStamina);

		float xp = 0.0f;
		if (const auto* skills = a_player->GetInfoRuntimeData().skills; skills && skills->data && skills->data->levelThreshold > 0.0f) {
			xp = std::clamp(skills->data->xp / skills->data->levelThreshold, 0.0f, 1.0f);
		}

		auto* owner = a_player->AsActorValueOwner();
		return std::format(
			R"("combat":{},"hp":{},"hpMax":{},"mp":{},"mpMax":{},"sp":{},"spMax":{},"level":{},"xp":{:.2f},"gold":{},"weight":{{"cur":{},"max":{}}})",
			json::Bool(a_player->IsInCombat()), std::lround(hp), std::lround(hpMax), std::lround(mp), std::lround(mpMax), std::lround(sp), std::lround(spMax),
			a_player->GetLevel(), xp, a_player->GetGoldAmount(),
			std::lround(owner->GetActorValue(RE::ActorValue::kInventoryWeight)),
			std::lround(owner->GetActorValue(RE::ActorValue::kCarryWeight)));
	}

	std::string Needs(RE::PlayerCharacter* a_player)
	{
		if (!inventory::Survival()) {
			return R"("survival":false,"needs":null)";
		}
		// Survival Mode gives the player an ability for the stage each need is at, named in the game's language.
		// Sleep has no better-than-fine stage of its own.
		struct Need
		{
			const char*                  key;
			std::array<RE::FormID, 6>    stages;
			RE::FormID                   value, most;
			std::array<RE::SpellItem*, 6> spells{};
			RE::TESGlobal*               now{};
			RE::TESGlobal*               max{};
		};
		static auto needs = []() {
			constexpr auto file = "ccqdrsse001-survivalmode.esl"sv;
			std::array     all{
				Need{ "hunger", { 0x876, 0x87E, 0x880, 0x881, 0x886, 0x885 }, 0x81A, 0x80C },
				Need{ "sleep", { 0, 0x878, 0x879, 0x87A, 0x87B, 0x87D }, 0x816, 0x84A },
				Need{ "cold", { 0x890, 0x86E, 0x891, 0x86D, 0x870, 0x871 }, 0x81B, 0x84B }
			};
			auto* data = RE::TESDataHandler::GetSingleton();
			int   found = 0;
			for (auto& need : all) {
				for (std::size_t i = 0; data && i < need.stages.size(); ++i) {
					need.spells[i] = need.stages[i] ? data->LookupForm<RE::SpellItem>(need.stages[i], file) : nullptr;
					found += need.spells[i] ? 1 : 0;
				}
				need.now = data ? data->LookupForm<RE::TESGlobal>(need.value, file) : nullptr;
				need.max = data ? data->LookupForm<RE::TESGlobal>(need.most, file) : nullptr;
			}
			logger::info("Survival needs: {} of 17 stages found", found);
			return all;
		}();
		std::string out;
		for (const auto& need : needs) {
			int         stage = -1;
			std::string name;
			for (int i = 0; i < 6; ++i) {
				if (need.spells[i] && a_player->HasSpell(need.spells[i])) {
					stage = i;
					name = Clean(need.spells[i]->GetName());
				}
			}
			if (!need.now || !need.max || need.max->value <= 0.0f) {
				continue;
			}
			const float share = std::clamp(need.now->value / need.max->value, 0.0f, 1.0f);
			if (stage < 0) {
				stage = static_cast<int>(share * 5.0f);
			}
			// In fiftieths: a finer reading would only be sent more often.
			out += std::format(R"({}"{}":[{},{:.2f},{}])", out.empty() ? "" : ",", need.key, stage, std::round(share * 50.0f) / 50.0f, json::Str(name));
		}
		return R"("survival":true,"needs":{)" + out + "}";
	}

	std::string Stats(RE::PlayerCharacter* a_player)
	{
		struct Figure
		{
			const char*    key;
			RE::ActorValue value;
		};
		constexpr std::array figures{ Figure{ "armour", RE::ActorValue::kDamageResist }, Figure{ "fire", RE::ActorValue::kResistFire },
			Figure{ "frost", RE::ActorValue::kResistFrost }, Figure{ "shock", RE::ActorValue::kResistShock },
			Figure{ "poison", RE::ActorValue::kPoisonResist }, Figure{ "speed", RE::ActorValue::kSpeedMult } };

		// Raised or lowered by something that will wear off: a potion, a blessing, a spell.
		std::array<float, figures.size()> moved{};
		if (auto* effects = a_player->AsMagicTarget()->GetActiveEffectList()) {
			for (const auto* active : *effects) {
				if (!active || !active->effect || !active->effect->baseEffect || active->duration <= 0.0f ||
					active->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled)) {
					continue;
				}
				const auto& data = active->effect->baseEffect->data;
				const bool  worse = data.flags.all(RE::EffectSetting::EffectSettingData::Flag::kDetrimental);
				for (std::size_t i = 0; i < figures.size(); ++i) {
					if (data.primaryAV == figures[i].value || data.secondaryAV == figures[i].value) {
						moved[i] += worse ? -std::abs(active->magnitude) : std::abs(active->magnitude);
					}
				}
			}
		}

		// Hardcore takes its slowing off for a moment while a save is made, which is not worth showing.
		static long speed = 0;
		static auto since = std::chrono::steady_clock::now();
		const auto  now = std::chrono::steady_clock::now();
		auto*       owner = a_player->AsActorValueOwner();
		const long  fast = std::lround(owner->GetActorValue(RE::ActorValue::kSpeedMult));
		if (fast <= speed || speed == 0) {
			speed = fast;
			since = now;
		} else if (now - since > 3s) {
			speed = fast;
		}

		std::string out, up, down;
		for (std::size_t i = 0; i < figures.size(); ++i) {
			const long value = figures[i].value == RE::ActorValue::kSpeedMult ? speed : std::lround(owner->GetActorValue(figures[i].value));
			out += std::format(R"({}"{}":{})", i ? "," : "", figures[i].key, value);
			if (moved[i] != 0.0f) {
				auto& list = moved[i] > 0.0f ? up : down;
				list += std::format(R"({}"{}")", list.empty() ? "" : ",", figures[i].key);
			}
		}
		return std::format(R"("stats":{{{},"up":[{}],"down":[{}]}})", out, up, down);
	}

	std::string Place(RE::PlayerCharacter* a_player)
	{
		std::string name;
		std::string region;
		if (const auto* location = a_player->GetCurrentLocation()) {
			name = location->GetName();
			if (location->parentLoc) {
				region = location->parentLoc->GetName();
			}
		}
		if (name.empty()) {
			if (const auto* cell = a_player->GetParentCell()) {
				name = cell->GetName();
			}
		}
		if (name.empty()) {
			name = "Skyrim";
		}

		std::string clock;
		if (const auto* calendar = RE::Calendar::GetSingleton()) {
			// Shown to the nearest minute, so the message only changes once a game minute.
			const float hour = std::floor(calendar->GetHour() * 60.0f) / 60.0f + 0.001f;
			// The moons move on every 3 days through 8 phases, starting at full. The view counts from new.
			const int phase = (static_cast<int>(calendar->GetDaysPassed()) % 24 / 3 + 4) % 8;
			const auto date = std::format("{} {}", static_cast<int>(calendar->GetDay()), calendar->GetMonthName());
			clock = std::format(R"(,"time":{{"hour":{:.4f}}},"date":{},"phase":{})", hour, json::Str(date), phase);
		}

		return std::format(R"("location":{},"region":{}{})", json::Str(name), json::Str(region), clock);
	}

	std::string Compass(RE::PlayerCharacter* a_player)
	{
		const float heading = Heading(a_player);
		const auto  origin = a_player->GetPosition();
		std::string markers;
		const auto  add = [&](const std::string& a_marker) {
			if (!markers.empty()) markers += ',';
			markers += a_marker;
		};

		const auto& settings = Settings::Get();
		const auto  metres = [](float a_units) { return std::lround(a_units / kUnitsPerMetre); };
		// Above or below by more than about three floors (9 metres).
		const auto height = [&](const RE::NiPoint3& a_to) {
			const float rise = a_to.z - origin.z;
			return !settings.compassHeight || std::abs(rise) <= 9.0f * kUnitsPerMetre ? 0 : rise > 0.0f ? 1 : -1;
		};

		// Discovered and nearby map locations.
		for (const auto& handle : a_player->GetPlayerRuntimeData().currentMapMarkers) {
			const auto ref = handle.get();
			if (!ref || ref->IsDisabled() || !SameSpace(a_player, ref.get()) || Flat(origin, ref->GetPosition()) > 25000.0f) {
				continue;
			}
			const auto* extra = ref->extraList.GetByType<RE::ExtraMapMarker>();
			if (!extra || !extra->mapData) {
				continue;
			}
			const bool found = extra->mapData->flags.all(RE::MapMarkerData::Flag::kCanTravelTo);
			// Undiscovered: not on your map at all. Places you have heard of but not visited are on it.
			const bool unknown = !found && !extra->mapData->flags.all(RE::MapMarkerData::Flag::kVisible);
			if (unknown && settings.undiscovered == 2) {
				continue;
			}
			const auto  type = extra->mapData->type.get();
			const bool  town = type == RE::MARKER_TYPE::kCity || type == RE::MARKER_TYPE::kTown || type == RE::MARKER_TYPE::kSettlement;
			const char* full = unknown ? "Undiscovered" : extra->mapData->locationName.GetFullName();
			add(std::format(R"({{"t":"{}","b":{},"disc":{},"n":{},"dist":{},"dz":{}}})",
				unknown && settings.undiscovered == 0 ? "unknown" : town ? "town" : "cave",
				std::lround(Relative(origin, ref->GetPosition(), heading)), json::Bool(found),
				json::Str(full ? Clean(full) : ""), metres(Flat(origin, ref->GetPosition())), height(ref->GetPosition())));
		}

		// Targets of tracked quests. The nearest one carries the label.
		struct Quest
		{
			float         bearing;
			float         distance;
			int           height;
			std::string   name;
			std::string   target;
			RE::TESQuest* quest;
		};
		std::vector<Quest> tracked;
		for (const auto& instance : a_player->GetPlayerRuntimeData().objectives) {
			auto* objective = instance.Objective;
			if (!objective || instance.InstanceState != RE::QUEST_OBJECTIVE_STATE::kDisplayed) {
				continue;
			}
			auto* quest = objective->ownerQuest;
			if (!quest || !quest->IsActive()) {
				continue;
			}
			for (std::uint32_t i = 0; i < objective->numTargets; ++i) {
				auto* target = objective->targets ? objective->targets[i] : nullptr;
				if (!target) {
					continue;
				}
				RE::ObjectRefHandle handle;
				target->GetTrackingRef(handle, quest);
				const auto ref = handle.get();
				if (!ref || !SameSpace(a_player, ref.get())) {
					continue;
				}
				// A door on the way there is not the thing you are looking for, so leave it unnamed.
				const auto* base = ref->GetBaseObject();
				const char* called = base && !base->Is(RE::FormType::Door) ? ref->GetDisplayFullName() : "";
				tracked.push_back({ Relative(origin, ref->GetPosition(), heading), Flat(origin, ref->GetPosition()), height(ref->GetPosition()),
					quest->GetName(), called ? Clean(called) : "", quest });
			}
		}
		std::ranges::sort(tracked, {}, &Quest::distance);
		for (std::size_t i = 0; i < tracked.size() && i < 8; ++i) {
			const auto& found = tracked[i];
			add(std::format(R"({{"t":"quest","b":{},"dist":{},"label":{},"active":{},"n":{},"dz":{},"obj":[{}]}})",
				std::lround(found.bearing), metres(found.distance), json::Str(found.name), json::Bool(i == 0),
				json::Str(found.target), found.height, settings.compassQuest ? quests::Current(a_player, found.quest) : ""));
		}

		// Enemies in combat with you.
		if (const auto* lists = RE::ProcessLists::GetSingleton(); lists && Settings::Get().compassEnemies && a_player->IsInCombat()) {
			for (const auto& handle : lists->highActorHandles) {
				const auto actor = handle.get();
				if (!actor || actor->IsDead() || !actor->IsInCombat() || !actor->IsHostileToActor(a_player) ||
					Flat(origin, actor->GetPosition()) > 5000.0f) {
					continue;
				}
				add(std::format(R"({{"t":"enemy","b":{}}})", std::lround(Relative(origin, actor->GetPosition(), heading))));
			}
		}

		return std::format(R"("heading":{},"markers":[{}])", std::lround(heading + 360.0f) % 360, markers);
	}

	std::string Prompt(RE::PlayerCharacter* a_player)
	{
		const auto* pick = RE::CrosshairPickData::GetSingleton();
		const auto  ref = pick ? pick->GetActiveTarget().get() : RE::NiPointer<RE::TESObjectREFR>{};
		auto*       base = ref ? ref->GetBaseObject() : nullptr;
		if (!base) {
			return R"("prompt":null)";
		}
		RE::BSString text;
		// The engine describes the reference passed in here, so it must be the target, not the player.
		if (!base->GetActivateText(ref.get(), text)) {
			return R"("prompt":null)";
		}
		const auto clean = Clean(text.c_str() ? text.c_str() : "");
		if (clean.empty()) {
			return R"("prompt":null)";
		}
		return std::format(R"("prompt":{{"key":{},"text":{},"steal":{}}})",
			json::Str(KeyName("Activate")), json::Str(clean), json::Bool(ref->IsCrimeToActivate()));
	}

	std::string Target(RE::PlayerCharacter* a_player)
	{
		RE::NiPointer<RE::Actor> actor;
		if (const auto* pick = RE::CrosshairPickData::GetSingleton()) {
			if (const auto ref = pick->GetActiveTarget().get()) {
				if (auto* aimed = ref->As<RE::Actor>(); aimed && !aimed->IsDead() && aimed->IsHostileToActor(a_player)) {
					actor.reset(aimed);
				}
			}
		}
		if (!actor && a_player->IsInCombat()) {
			actor = a_player->GetActorRuntimeData().currentCombatTarget.get();
		}
		if (!actor || actor->IsDead()) {
			return R"("target":null)";
		}
		const auto [hp, maximum] = Attribute(actor.get(), RE::ActorValue::kHealth);
		const auto level = Settings::Get().enemyLevel ? std::to_string(actor->GetLevel()) : std::string("null");
		return std::format(R"("target":{{"name":{},"level":{},"pct":{:.3f}}})",
			json::Str(actor->GetDisplayFullName()), level, std::clamp(hp / maximum, 0.0f, 1.0f));
	}
}
