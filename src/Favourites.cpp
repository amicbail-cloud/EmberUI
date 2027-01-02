#include "Favourites.h"

#include "Draw3D.h"
#include "Icons.h"
#include "Effects.h"
#include "Game.h"
#include "Inventory.h"
#include "Json.h"
#include "Pairs.h"
#include "Settings.h"

namespace
{
	constexpr std::size_t kPerPage = 24;  // the wheel's limit; any more are in the game's own list
	constexpr auto        kIconFile = "Interface/skyui/icons_item_psychosteve.swf";  // SkyUI's own, or the player's replacement

	struct Slot
	{
		RE::TESForm*        form{};
		RE::ExtraDataList*  extra{};  // the favourited copy, for items with their own history
		std::string         name;
		std::string         detail;
		std::string         stats;  // ["DAMAGE",14,45],..
		std::string         hand;   // "", "R", "L" or "LR": where it is equipped now
		const char*         icon = "bag";  // the view's own line icon, if SkyUI's can't be read
		std::string         sky;           // SkyUI's name for its icon
		const char*         tint = "";     // and the colour SkyUI gives it, if any
		std::string         picture;       // its picture, taken from its own model
		const char*         verb = "hand";  // "hand" for things a hand takes, otherwise what the button does
		int                 group = 4;
		int                 key = 0;  // the quick key, 1 to 8, or 0
		std::int32_t        count = 0;
		float               rating = 0.0f;  // damage or armour, for the bar
		std::uint32_t       pair = 0;       // a saved pair of hands; form is then what goes in the right
		std::string         second;         // and the other icon: ,"i2":..
		std::string         look;           // the effect ringed round the middle of the wheel
		std::string         hands;          // what each hand does, for the middle: one entry, or two for a pair
	};

	constexpr int kPairs = 5;  // their group, shown first

	std::uint64_t IdOf(const Slot& a_slot)
	{
		return a_slot.pair ? (1ull << 32) | a_slot.pair : a_slot.form ? a_slot.form->GetFormID() : 0;
	}

	constexpr const char* kGroups[] = { "Weapons", "Magic", "Shouts", "Items", "Apparel", "Pairs" };

	bool (*viewReady)() = nullptr;
	void (*frame)() = nullptr;

	bool             ours = false;     // this opening of the menu is shown as the wheel
	bool             standIn = false;  // this opening only stands for ours while the list takes its place
	bool             nextWheel = false;  // open the next one as the wheel, whatever the default
	bool             toList = false;     // the wheel is closing in favour of the list
	std::uint32_t    armed = 0;          // the pair a first press has marked for removal
	bool             nextFull = false;  // open the next one as the game's own list
	bool             reopen = false;
	std::atomic_bool stale = true;
	std::size_t      selected = 0;
	std::uint64_t    chosen = 0;
	std::vector<Slot> slots;
	std::size_t       more = 0;       // favourites past the limit
	bool              iconsSent = false;
	bool              showing3D = false;  // we have the game's item preview open
	RE::FormID        shown3D = 0;
	bool              hasModel = false;
	bool              previewAsked = false;  // our own menu for the model has been asked to open
	bool              sawPixels = false;     // the game has been seen to draw a model; until then the icon stays
	int               reportAfter = 0;  // frames until what the preview did is written to the log
	std::string      cached = R"("favourites":null)";
	float            slowedTo = 0.0f;  // the game speed we set, or 0
	float            aimX = 0.0f, aimY = 0.0f;
	std::chrono::steady_clock::time_point opened;

	void Stat(Slot& a_slot, const std::string& a_label, const std::string& a_value, int a_percent = -1)
	{
		a_slot.stats += std::format(R"({}[{},{})", a_slot.stats.empty() ? "" : ",", json::Str(a_label), json::Str(a_value));
		a_slot.stats += a_percent >= 0 ? std::format(",{}]", a_percent) : "]";
	}

	std::string Number(float a_value)
	{
		const float rounded = std::round(a_value * 10.0f) / 10.0f;
		return rounded == std::floor(rounded) ? std::format("{}", static_cast<int>(rounded)) : std::format("{:.1f}", rounded);
	}

	// What a potion, food or ingredient does, from its strongest effect.
	std::string Effect(RE::MagicItem* a_item)
	{
		const auto* effect = a_item ? a_item->GetCostliestEffectItem() : nullptr;
		const auto* base = effect ? effect->baseEffect : nullptr;
		if (!base) {
			return {};
		}
		std::string text = game::Clean(base->GetName());
		if (effect->GetMagnitude() > 0.0f) {
			text += " " + Number(effect->GetMagnitude());
		}
		return text;
	}

	// What one thing in a hand does, for the middle of the wheel.
	struct Part
	{
		std::string look;     // its effect, "" for plain steel
		std::string lines;    // [look,kind,name,amount,timing,seconds],..
		float       cost = 0.0f;
		bool        steady = false;  // the cost is paid every second
	};

	void Line(Part& a_part, const char* a_look, const char* a_kind, const std::string& a_name, float a_amount, const char* a_timing, std::uint32_t a_seconds)
	{
		a_part.lines += std::format(R"({}["{}","{}",{},{},"{}",{}])", a_part.lines.empty() ? "" : ",", a_look, a_kind, json::Str(a_name),
			Number(a_amount), a_timing, a_seconds);
	}

	// The effects of a spell, enchantment, poison or potion. Base figures: perks and resistances come on top.
	// A thing can carry the same effect twice, one copy waiting on a perk, so only the strongest of each is kept.
	void Effects(Part& a_part, const RE::MagicItem* a_item)
	{
		if (!a_item) {
			return;
		}
		struct Found
		{
			const char*   look;
			const char*   kind;
			std::string   name;
			float         amount;
			const char*   timing;
			std::uint32_t seconds;
		};
		std::vector<Found> found;
		const bool         steady = a_item->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
		for (const auto* effect : a_item->effects) {
			const auto* base = effect ? effect->baseEffect : nullptr;
			if (!base || base->data.flags.all(RE::EffectSetting::EffectSettingData::Flag::kHideInUI)) {
				continue;
			}
			using Type = RE::EffectArchetypes::ArchetypeID;
			const auto type = base->GetArchetype();
			const bool harmful = base->IsHostile() || base->IsDetrimental();
			const bool health = base->data.primaryAV == RE::ActorValue::kHealth &&
			                    (type == Type::kValueModifier || type == Type::kDualValueModifier || type == Type::kAbsorb);
			const bool  unmeasured = base->data.flags.all(RE::EffectSetting::EffectSettingData::Flag::kNoMagnitude);
			const float amount = unmeasured ? 0.0f : effect->GetMagnitude();
			const char* kind = health && amount > 0.0f ? (harmful ? "dmg" : "heal") : "other";
			const auto  seconds = effect->GetDuration();
			const char* timing = steady ? "s" : seconds > 0 ? "for" : "hit";
			Found       next{ fx::Of(base), kind, kind == std::string_view("other") ? game::Clean(base->GetName()) : "", amount, timing, seconds };
			const auto  same = std::ranges::find_if(found, [&](const Found& a_other) {
				return std::string_view(a_other.look) == next.look && a_other.kind == next.kind && a_other.name == next.name && a_other.timing == next.timing;
			});
			if (same == found.end()) {
				found.push_back(std::move(next));
			} else if (next.amount > same->amount) {
				*same = std::move(next);
			}
		}
		for (const auto& line : found) {
			Line(a_part, line.look, line.kind, line.name, line.amount, line.timing, line.seconds);
		}
	}

	std::string Json(const Part& a_part, const std::string& a_name)
	{
		return std::format(R"({{"n":{},"fx":"{}","c":{},"cs":{},"d":[{}]}})", json::Str(a_name), a_part.look,
			std::lround(a_part.cost), json::Bool(a_part.steady), a_part.lines);
	}

	Part SpellPart(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell)
	{
		Part part;
		part.look = fx::Of(a_spell);
		part.cost = a_spell->CalculateMagickaCost(a_player);
		part.steady = a_spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
		Effects(part, a_spell);
		return part;
	}

	// A carried thing: the steel itself, then what its enchantment and any poison add.
	Part ItemPart(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, RE::InventoryEntryData* a_entry)
	{
		Part part;
		if (auto* magic = a_object->As<RE::MagicItem>()) {  // potions, food, ingredients, scrolls
			part.look = fx::Of(magic);
			Effects(part, magic);
			return part;
		}
		if (a_object->Is(RE::FormType::Weapon) && a_entry) {
			Line(part, "steel", "dmg", "", std::round(a_player->GetDamage(a_entry)), "hit", 0);
		} else if (auto* ammo = a_object->As<RE::TESAmmo>()) {
			Line(part, "steel", "dmg", "", std::round(ammo->GetRuntimeData().data.damage), "hit", 0);
		} else if (a_object->Is(RE::FormType::Armor) && a_entry) {
			Line(part, "steel", "armour", "", std::round(a_player->GetArmorValue(a_entry)), "hit", 0);
		}
		const RE::EnchantmentItem* enchantment = a_entry ? a_entry->GetEnchantment() : nullptr;
		if (enchantment) {
			part.look = fx::Of(enchantment);
			Effects(part, enchantment);
		}
		if (a_entry && a_entry->extraLists) {
			for (auto* list : *a_entry->extraLists) {
				if (const auto* extra = list ? list->GetByType<RE::ExtraPoison>() : nullptr; extra && extra->poison) {
					if (part.look.empty()) {
						part.look = "poison";
					}
					Effects(part, extra->poison);
					break;
				}
			}
		}
		return part;
	}

	// The same names SkyUI uses, so each thing has the icon it has in the inventory and magic menus.
	std::string SchoolIcon(RE::MagicItem* a_item, const char*& a_tint)
	{
		const auto* effect = a_item ? a_item->GetCostliestEffectItem() : nullptr;
		const auto* base = effect ? effect->baseEffect : nullptr;
		if (!base) {
			return "default_effect";
		}
		switch (base->data.resistVariable) {
		case RE::ActorValue::kResistFire:
			a_tint = "#c73636";
			return "magic_fire";
		case RE::ActorValue::kResistFrost:
			a_tint = "#1ffbff";
			return "magic_frost";
		case RE::ActorValue::kResistShock:
			a_tint = "#eaab00";
			return "magic_shock";
		default:
			break;
		}
		switch (base->GetMagickSkill()) {
		case RE::ActorValue::kDestruction:
			return "default_destruction";
		case RE::ActorValue::kRestoration:
			return "default_restoration";
		case RE::ActorValue::kAlteration:
			return "default_alteration";
		case RE::ActorValue::kConjuration:
			return "default_conjuration";
		case RE::ActorValue::kIllusion:
			return "default_illusion";
		default:
			return "default_effect";
		}
	}

	std::string PotionIcon(RE::AlchemyItem* a_potion, const char*& a_tint)
	{
		if (a_potion->IsFood()) {
			return "default_food";
		}
		if (a_potion->IsPoison()) {
			a_tint = "#ad00b3";
			return "potion_poison";
		}
		const auto* effect = a_potion->GetCostliestEffectItem();
		const auto* base = effect ? effect->baseEffect : nullptr;
		switch (base ? base->data.primaryAV : RE::ActorValue::kNone) {
		case RE::ActorValue::kHealth:
			a_tint = "#db2e73";
			return "potion_health";
		case RE::ActorValue::kStamina:
			a_tint = "#51db2e";
			return "potion_stam";
		case RE::ActorValue::kMagicka:
			a_tint = "#2e9fdb";
			return "potion_magic";
		case RE::ActorValue::kResistFire:
			a_tint = "#c73636";
			return "potion_fire";
		case RE::ActorValue::kResistFrost:
			a_tint = "#1ffbff";
			return "potion_frost";
		case RE::ActorValue::kResistShock:
			a_tint = "#eaab00";
			return "potion_shock";
		default:
			return "default_potion";
		}
	}

	std::string ArmourIcon(RE::TESObjectARMO* a_armour)
	{
		const std::string kind = a_armour->IsLightArmor() ? "lightarmor" : a_armour->IsHeavyArmor() ? "armor" : "clothing";
		if (a_armour->IsShield()) {
			return kind + "_shield";
		}
		using Part = RE::BGSBipedObjectForm::BipedObjectSlot;
		const auto parts = a_armour->GetSlotMask().underlying();
		const auto covers = [&](Part a_part) { return (parts & static_cast<std::uint32_t>(a_part)) != 0; };
		if (covers(Part::kBody)) return kind + "_body";
		if (covers(Part::kHead) || covers(Part::kHair)) return kind + "_head";
		if (covers(Part::kHands)) return kind + "_hands";
		if (covers(Part::kForearms)) return kind + "_forearms";
		if (covers(Part::kFeet)) return kind + "_feet";
		if (covers(Part::kCalves)) return kind + "_calves";
		if (covers(Part::kAmulet)) return "armor_amulet";
		if (covers(Part::kRing)) return "armor_ring";
		if (covers(Part::kCirclet)) return "armor_circlet";
		return "default_armor";
	}

	std::string ObjectIcon(RE::TESBoundObject* a_object, const char*& a_tint)
	{
		if (auto* weapon = a_object->As<RE::TESObjectWEAP>()) {
			switch (weapon->GetWeaponType()) {
			case RE::WEAPON_TYPE::kOneHandSword:
				return "weapon_sword";
			case RE::WEAPON_TYPE::kOneHandDagger:
				return "weapon_dagger";
			case RE::WEAPON_TYPE::kOneHandAxe:
				return "weapon_waraxe";
			case RE::WEAPON_TYPE::kOneHandMace:
				return "weapon_mace";
			case RE::WEAPON_TYPE::kTwoHandSword:
				return "weapon_greatsword";
			case RE::WEAPON_TYPE::kTwoHandAxe:
				return weapon->HasKeywordString("WeapTypeWarhammer") ? "weapon_hammer" : "weapon_battleaxe";
			case RE::WEAPON_TYPE::kBow:
				return "weapon_bow";
			case RE::WEAPON_TYPE::kCrossbow:
				return "weapon_crossbow";
			case RE::WEAPON_TYPE::kStaff:
				return "weapon_staff";
			default:
				return "default_weapon";
			}
		}
		if (auto* armour = a_object->As<RE::TESObjectARMO>()) {
			return ArmourIcon(armour);
		}
		if (auto* ammo = a_object->As<RE::TESAmmo>()) {
			return ammo->IsBolt() ? "weapon_bolt" : "weapon_arrow";
		}
		if (auto* potion = a_object->As<RE::AlchemyItem>()) {
			return PotionIcon(potion, a_tint);
		}
		if (a_object->IsGold()) return "misc_gold";
		if (a_object->IsLockpick()) return "misc_lockpick";
		switch (a_object->GetFormType()) {
		case RE::FormType::Ingredient:
			return "default_ingredient";
		case RE::FormType::Scroll:
			return "default_scroll";
		case RE::FormType::Book:
			return "default_book";
		case RE::FormType::Light:
			return "misc_torch";
		case RE::FormType::SoulGem:
			return "misc_soulgem";
		case RE::FormType::KeyMaster:
			return "default_key";
		default:
			return "default_misc";
		}
	}

	const char* SchoolName(RE::ActorValue a_school)
	{
		switch (a_school) {
		case RE::ActorValue::kDestruction:
			return "Destruction spell";
		case RE::ActorValue::kRestoration:
			return "Restoration spell";
		case RE::ActorValue::kAlteration:
			return "Alteration spell";
		case RE::ActorValue::kConjuration:
			return "Conjuration spell";
		case RE::ActorValue::kIllusion:
			return "Illusion spell";
		default:
			return "Spell";
		}
	}

	const char* WeaponName(RE::WEAPON_TYPE a_type)
	{
		switch (a_type) {
		case RE::WEAPON_TYPE::kOneHandSword:
			return "One-handed sword";
		case RE::WEAPON_TYPE::kOneHandDagger:
			return "Dagger";
		case RE::WEAPON_TYPE::kOneHandAxe:
			return "War axe";
		case RE::WEAPON_TYPE::kOneHandMace:
			return "Mace";
		case RE::WEAPON_TYPE::kTwoHandSword:
			return "Two-handed sword";
		case RE::WEAPON_TYPE::kTwoHandAxe:
			return "Two-handed weapon";
		case RE::WEAPON_TYPE::kBow:
			return "Bow";
		case RE::WEAPON_TYPE::kCrossbow:
			return "Crossbow";
		case RE::WEAPON_TYPE::kStaff:
			return "Staff";
		default:
			return "Weapon";
		}
	}

	bool TwoHanded(const RE::TESObjectWEAP* a_weapon)
	{
		return a_weapon->IsBow() || a_weapon->IsCrossbow() || a_weapon->IsTwoHandedSword() ||
		       a_weapon->GetWeaponType() == RE::WEAPON_TYPE::kTwoHandAxe;
	}

	std::string Hands(RE::PlayerCharacter* a_player, const RE::TESForm* a_form)
	{
		std::string hands;
		if (a_player->GetEquippedObject(true) == a_form) {
			hands += "L";
		}
		if (a_player->GetEquippedObject(false) == a_form) {
			hands += "R";
		}
		return hands;
	}

	void Items(RE::PlayerCharacter* a_player)
	{
		for (auto& [object, data] : a_player->GetInventory()) {
			auto& [count, entry] = data;
			if (count <= 0 || !object || !entry || !entry->IsFavorited()) {
				continue;
			}
			Slot slot;
			slot.form = object;
			slot.count = count;
			const char* name = entry->GetDisplayName();
			slot.name = game::Clean(name && *name ? name : object->GetName());
			slot.icon = game::ItemIcon(object);
			slot.picture = icons::Id(object, icons::kHud);
			slot.sky = ObjectIcon(object, slot.tint);
			if (entry->extraLists) {
				for (auto* list : *entry->extraLists) {
					if (const auto* hot = list ? list->GetByType<RE::ExtraHotkey>() : nullptr) {
						const int key = static_cast<int>(hot->hotkey.underlying());
						slot.extra = list;
						slot.key = key >= 0 && key < 8 ? key + 1 : 0;
						break;
					}
				}
			}
			const bool worn = entry->IsWorn();
			if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
				slot.group = 0;
				slot.hand = Hands(a_player, object);
				slot.detail = WeaponName(weapon->GetWeaponType());
				slot.rating = a_player->GetDamage(entry.get());
				if (const auto* enchantment = entry->GetEnchantment()) {
					slot.detail += std::string(" · ") + game::Clean(enchantment->GetName());
				}
			} else if (auto* armor = object->As<RE::TESObjectARMO>()) {
				slot.group = armor->IsShield() ? 0 : 4;
				slot.verb = "Equip";
				slot.hand = worn ? (armor->IsShield() ? "L" : "ON") : "";
				slot.detail = armor->IsShield() ? "Shield" : "Armour";
				slot.rating = a_player->GetArmorValue(entry.get());
				if (const auto* enchantment = entry->GetEnchantment()) {
					slot.detail += std::string(" · ") + game::Clean(enchantment->GetName());
				}
			} else if (auto* ammo = object->As<RE::TESAmmo>()) {
				slot.group = 0;
				slot.verb = "Equip";
				slot.hand = worn ? "ON" : "";
				slot.detail = ammo->IsBolt() ? "Bolt" : "Arrow";
				slot.rating = ammo->GetRuntimeData().data.damage;
			} else if (auto* potion = object->As<RE::AlchemyItem>()) {
				slot.group = 3;
				slot.verb = potion->IsFood() ? "Eat" : "Use";
				slot.detail = Effect(potion);
			} else if (auto* ingredient = object->As<RE::IngredientItem>()) {
				slot.group = 3;
				slot.verb = "Eat";
				slot.detail = Effect(ingredient);
			} else if (auto* scroll = object->As<RE::ScrollItem>()) {
				slot.group = 1;
				slot.verb = "hand";
				slot.hand = Hands(a_player, object);
				slot.detail = Effect(scroll);
			} else if (object->Is(RE::FormType::Light)) {
				slot.group = 0;
				slot.verb = "Equip";
				slot.hand = a_player->GetEquippedObject(true) == object ? "L" : "";
				slot.detail = "Torch";
			} else {
				slot.group = 3;
				slot.verb = "Use";
			}

			if (object->Is(RE::FormType::Weapon) || object->Is(RE::FormType::Ammo)) {
				Stat(slot, "DAMAGE", Number(std::round(slot.rating)), -2);
			} else if (object->Is(RE::FormType::Armor)) {
				Stat(slot, "ARMOUR", Number(std::round(slot.rating)), -2);
			}
			Stat(slot, "WEIGHT", Number(object->GetWeight()));
			Stat(slot, "VALUE", std::to_string(entry->GetValue()));
			const auto part = ItemPart(a_player, object, entry.get());
			slot.look = part.look;
			slot.hands = Json(part, slot.name);
			slots.push_back(std::move(slot));
		}
	}

	void Magic(RE::PlayerCharacter* a_player)
	{
		auto* magic = RE::MagicFavorites::GetSingleton();
		if (!magic) {
			return;
		}
		const auto keyOf = [&](const RE::TESForm* a_form) {
			for (std::uint32_t i = 0; i < magic->hotkeys.size() && i < 8; ++i) {
				if (magic->hotkeys[i] == a_form) {
					return static_cast<int>(i) + 1;
				}
			}
			return 0;
		};
		const auto* power = a_player->GetActorRuntimeData().selectedPower;
		for (auto* form : magic->spells) {
			if (!form) {
				continue;
			}
			Slot slot;
			slot.form = form;
			slot.name = game::Clean(form->GetName());
			slot.key = keyOf(form);
			slot.picture = icons::Id(form, icons::kHud);
			if (auto* shout = form->As<RE::TESShout>()) {
				slot.group = 2;
				slot.icon = "shout";
				slot.sky = "default_shout";
				slot.verb = "Equip";
				slot.hand = power == form ? "ON" : "";
				std::string words, recovery;
				for (const auto& variation : shout->variations) {
					if (variation.word) {
						words += (words.empty() ? "" : " ") + game::Clean(variation.word->GetName());
						recovery += (recovery.empty() ? "" : " / ") + Number(variation.recoveryTime);
					}
				}
				slot.detail = words.empty() ? "Shout" : "Shout · " + words;
				if (!recovery.empty()) {
					Stat(slot, "RECOVERY", recovery + " s");
				}
			} else if (auto* spell = form->As<RE::SpellItem>()) {
				const auto type = spell->GetSpellType();
				if (type == RE::MagicSystem::SpellType::kPower || type == RE::MagicSystem::SpellType::kLesserPower) {
					slot.group = 2;
					slot.icon = "shout";
					slot.sky = "default_power";
					slot.verb = "Equip";
					slot.hand = power == form ? "ON" : "";
					slot.detail = type == RE::MagicSystem::SpellType::kPower ? "Power" : "Lesser power";
				} else {
					slot.group = 1;
					slot.hand = Hands(a_player, form);
					const auto school = spell->GetAssociatedSkill();
					slot.icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
					slot.detail = SchoolName(school);
					slot.sky = SchoolIcon(spell, slot.tint);
					Stat(slot, "MAGICKA", std::to_string(std::lround(spell->CalculateMagickaCost(a_player))));
				}
				if (const auto does = Effect(spell); !does.empty()) {
					Stat(slot, "EFFECT", does);
				}
			} else {
				continue;
			}
			Part part;
			if (auto* spell = form->As<RE::SpellItem>()) {
				part = SpellPart(a_player, spell);
				// Powers cost no magicka.
				if (slot.group == 2) {
					part.cost = 0.0f;
				}
			} else if (auto* shout = form->As<RE::TESShout>()) {
				for (const auto& variation : shout->variations) {
					if (variation.spell) {
						part.look = fx::Of(variation.spell);
						break;
					}
				}
			}
			slot.look = part.look;
			slot.hands = Json(part, slot.name);
			slots.push_back(std::move(slot));
		}
	}

	// The view's line icon and SkyUI's, for one hand of a pair.
	void Look(RE::TESForm* a_form, const char*& a_icon, std::string& a_sky, const char*& a_tint)
	{
		a_icon = "bag";
		a_sky.clear();
		a_tint = "";
		if (auto* spell = a_form && a_form->Is(RE::FormType::Spell) ? a_form->As<RE::SpellItem>() : nullptr) {
			const auto school = spell->GetAssociatedSkill();
			a_icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
			a_sky = SchoolIcon(spell, a_tint);
		} else if (auto* object = a_form ? a_form->As<RE::TESBoundObject>() : nullptr) {
			a_icon = game::ItemIcon(object);
			a_sky = ObjectIcon(object, a_tint);
		}
	}

	// One hand of a pair. An item's figures come from the copy carried; a lost one has none.
	std::string PairPart(RE::PlayerCharacter* a_player, RE::FormID a_form, const std::string& a_name)
	{
		auto* form = RE::TESForm::LookupByID(a_form);
		Part  part;
		if (auto* spell = form && form->Is(RE::FormType::Spell) ? form->As<RE::SpellItem>() : nullptr) {
			part = SpellPart(a_player, spell);
		} else if (auto* object = form ? form->As<RE::TESBoundObject>() : nullptr) {
			RE::InventoryEntryData* entry = nullptr;
			auto carried = a_player->GetInventory([&](RE::TESBoundObject& a_other) { return &a_other == object; });
			for (auto& [item, data] : carried) {
				if (data.first > 0) {
					entry = data.second.get();
				}
			}
			part = ItemPart(a_player, object, entry);
		}
		return Json(part, a_name);
	}

	void Pairs(RE::PlayerCharacter* a_player)
	{
		const auto on = pairs::InHands(a_player);
		for (const auto& pair : pairs::All()) {
			Slot slot;
			slot.pair = pair.id;
			slot.group = kPairs;
			slot.form = RE::TESForm::LookupByID(pair.right);
			slot.name = pair.leftName + " + " + pair.rightName;
			slot.hand = pair.id == on ? "LR" : "";
			slot.verb = "Equip pair";
			const auto missing = pairs::Missing(a_player, pair);
			slot.detail = missing.empty() ? "Pair" : missing;
			Stat(slot, "LEFT", pair.leftName);
			Stat(slot, "RIGHT", pair.rightName);
			// The left hand's icon first, as they are held.
			const char* icon = "bag";
			const char* tint = "";
			std::string sky;
			Look(RE::TESForm::LookupByID(pair.left), slot.icon, slot.sky, slot.tint);
			Look(slot.form, icon, sky, tint);
			slot.picture = icons::Id(RE::TESForm::LookupByID(pair.left), icons::kHud);
			slot.second = std::format(R"(,"i2":"{}","sk2":"{}","tint2":"{}","p2":"{}")", icon, sky, tint, icons::Id(slot.form, icons::kHud));
			slot.hands = PairPart(a_player, pair.left, pair.leftName) + "," + PairPart(a_player, pair.right, pair.rightName);
			slots.push_back(std::move(slot));
		}
	}

	void Gather(RE::PlayerCharacter* a_player)
	{
		slots.clear();
		Items(a_player);
		Magic(a_player);
		Pairs(a_player);
		// Past the limit, the ones with a quick key stay.
		more = 0;
		if (slots.size() > kPerPage) {
			std::ranges::stable_partition(slots, [](const Slot& a_slot) { return a_slot.key != 0 || a_slot.pair != 0; });
			more = slots.size() - kPerPage;
			slots.erase(slots.begin() + kPerPage, slots.end());
		}
		std::ranges::sort(slots, [](const Slot& a_left, const Slot& a_right) {
			const int first = a_left.group == kPairs ? -1 : a_left.group, second = a_right.group == kPairs ? -1 : a_right.group;
			if (first != second) return first < second;
			if (a_left.pair || a_right.pair) return a_left.pair < a_right.pair;
			const int l = a_left.key ? a_left.key : 9, r = a_right.key ? a_right.key : 9;
			if (l != r) return l < r;
			if (a_left.name != a_right.name) return a_left.name < a_right.name;
			return a_left.form->GetFormID() < a_right.form->GetFormID();
		});
		// Keep the same thing highlighted while the list changes around it.
		for (std::size_t i = 0; i < slots.size(); ++i) {
			if (IdOf(slots[i]) == chosen) {
				selected = i;
				break;
			}
		}
		selected = slots.empty() ? 0 : std::min(selected, slots.size() - 1);
		chosen = slots.empty() ? 0 : IdOf(slots[selected]);
	}

	void Select(std::size_t a_index)
	{
		if (a_index < slots.size() && a_index != selected) {
			selected = a_index;
			chosen = IdOf(slots[selected]);
			armed = 0;
			stale = true;
			RE::PlaySound("UIMenuFocus");
		}
	}

	void Step(int a_by)
	{
		if (!slots.empty()) {
			const auto n = static_cast<int>(slots.size());
			Select(static_cast<std::size_t>(((static_cast<int>(selected) + a_by) % n + n) % n));
		}
	}

	// Point at a slot on the page showing. Zero is straight up, clockwise, as the view draws it.
	void Aim(float a_x, float a_up)
	{
		if (slots.empty()) {
			return;
		}
		const std::size_t first = selected / kPerPage * kPerPage;
		const std::size_t n = std::min(kPerPage, slots.size() - first);
		float             turn = std::atan2(a_x, a_up) / (2.0f * std::numbers::pi_v<float>);
		if (turn < 0.0f) {
			turn += 1.0f;
		}
		Select(first + static_cast<std::size_t>(std::lround(turn * static_cast<float>(n))) % n);
	}

	// Actor.UnequipSpell and UnequipShout have no native call in the headers, so ask the script engine.
	template <class Form, class... Args>
	void Script(RE::PlayerCharacter* a_player, const char* a_function, Form* a_form, Args... a_more)
	{
		auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		auto* policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
		if (!policy) {
			return;
		}
		const auto handle = policy->GetHandleForObject(static_cast<RE::VMTypeID>(RE::Actor::FORMTYPE), a_player);
		auto*      args = RE::MakeFunctionArguments(std::move(a_form), std::move(a_more)...);
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
		vm->DispatchMethodCall(handle, "Actor", a_function, args, callback);
	}

	void Use(bool a_left)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* equip = RE::ActorEquipManager::GetSingleton();
		if (!player || !equip) {
			return;
		}
		// Read afresh: the last press may have changed what is carried or worn.
		Gather(player);
		if (selected >= slots.size()) {
			return;
		}
		const auto& slot = slots[selected];
		const auto* hand = RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? 0x13F43 : 0x13F42);
		stale = true;

		if (slot.pair) {
			if (const auto why = pairs::Use(player, slot.pair, Settings::Get().favSpeed == 0); !why.empty()) {
				RE::SendHUDMessage::ShowHUDMessage(why.c_str());
			}
			return;
		}
		if (!slot.form) {
			return;
		}
		if (auto* shout = slot.form->As<RE::TESShout>()) {
			if (slot.hand.empty()) {
				equip->EquipShout(player, shout);
			} else {
				Script(player, "UnequipShout", shout);
			}
			return;
		}
		// Scrolls are a kind of spell to the game, but are carried like any item.
		if (auto* spell = slot.form->Is(RE::FormType::Spell) ? slot.form->As<RE::SpellItem>() : nullptr) {
			const auto type = spell->GetSpellType();
			if (type == RE::MagicSystem::SpellType::kPower || type == RE::MagicSystem::SpellType::kLesserPower) {
				if (slot.hand.empty()) {
					equip->EquipSpell(player, spell, RE::TESForm::LookupByID<RE::BGSEquipSlot>(0x25BEE));
				} else {
					Script(player, "UnequipSpell", spell, std::int32_t{ 2 });
				}
			} else if (player->GetEquippedObject(a_left) == spell) {
				Script(player, "UnequipSpell", spell, std::int32_t{ a_left ? 0 : 1 });
			} else {
				equip->EquipSpell(player, spell, hand);
			}
			return;
		}

		auto* object = slot.form->As<RE::TESBoundObject>();
		if (!object) {
			return;
		}
		if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
			const bool both = TwoHanded(weapon);
			if (both ? !slot.hand.empty() : player->GetEquippedObject(a_left) == object) {
				equip->UnequipObject(player, object, nullptr, 1, both ? nullptr : hand);
			} else {
				equip->EquipObject(player, object, slot.extra, 1, both ? nullptr : hand);
			}
		} else if (object->Is(RE::FormType::Scroll)) {
			equip->EquipObject(player, object, slot.extra, 1, hand);
		} else if (object->Is(RE::FormType::Armor) || object->Is(RE::FormType::Ammo) || object->Is(RE::FormType::Light)) {
			// A second press takes it off again, as in the game's own list.
			if (slot.hand.empty()) {
				equip->EquipObject(player, object, slot.extra);
			} else {
				equip->UnequipObject(player, object);
			}
		} else {
			equip->EquipObject(player, object, slot.extra);
		}
	}

	void Close(bool a_full)
	{
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			reopen = a_full;
			queue->AddMessage(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME), RE::UI_MESSAGE_TYPE::kHide, nullptr);
		}
	}

	bool Gamepad()
	{
		auto* input = RE::BSInputDeviceManager::GetSingleton();
		return input && input->IsGamepadEnabled();
	}

	// The key or button the player's own control map has on an action, or `a_else` if there is none.
	std::uint32_t Mapped(const char* a_event, RE::INPUT_DEVICE a_device, RE::ControlMap::InputContextID a_context, std::uint32_t a_else)
	{
		const auto* controls = RE::ControlMap::GetSingleton();
		const auto  code = controls ? controls->GetMappedKey(a_event, a_device, a_context) : 0xFFu;
		return code == 0xFF || code == 0xFFFFFFFF ? a_else : code;
	}

	// The buttons the game equips each hand with in its item menus: the attack buttons, unless remapped.
	std::uint32_t HandButton(bool a_left, RE::INPUT_DEVICE a_device)
	{
		const std::uint32_t usual = a_device == RE::INPUT_DEVICE::kGamepad ? (a_left ? 0x0009u : 0x000Au) :
		                            a_device == RE::INPUT_DEVICE::kMouse   ? (a_left ? 1u : 0u) :
		                                                                     0xFFFFu;  // no key equips a hand
		return Mapped(a_left ? "LeftEquip" : "RightEquip", a_device, RE::ControlMap::InputContextID::kItemMenu, usual);
	}

	// Save what is in the hands, or take the highlighted pair away. Removing takes two presses.
	void PairButton(bool a_remove, bool a_set)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		Gather(player);
		const auto pair = selected < slots.size() ? slots[selected].pair : 0;
		if (pair && a_remove) {
			if (armed == pair) {
				pairs::Remove(pair);
				armed = 0;
				RE::PlaySound("UIMenuOK");
			} else {
				armed = pair;
				RE::PlaySound("UIMenuFocus");
			}
		} else if (!pair && a_set) {
			RE::SendHUDMessage::ShowHUDMessage(pairs::Set(player).c_str());
		}
		stale = true;
	}

	std::string Build(RE::PlayerCharacter* a_player)
	{
		Gather(a_player);
		const bool pad = Gamepad();

		std::string keys;
		const auto  key = [&](const std::string& a_key, const std::string& a_text) {
			keys += std::format(R"({}[{},{}])", keys.empty() ? "" : ",", json::Str(a_key), json::Str(a_text));
		};
		using Context = RE::ControlMap::InputContextID;
		const auto device = pad ? RE::INPUT_DEVICE::kGamepad : RE::INPUT_DEVICE::kKeyboard;
		if (!slots.empty()) {
			const std::string verb = slots[selected].verb;
			if (slots[selected].pair) {
				key(game::ButtonName(device, Mapped("Accept", device, Context::kFavorites, pad ? 0x1000 : 0x12)), verb);
				key(pad ? game::ButtonName(device, 0x4000) : "DEL", armed == slots[selected].pair ? "Press again to remove" : "Remove pair");
			} else if (verb == "hand") {
				const auto hands = pad ? device : RE::INPUT_DEVICE::kMouse;
				key(game::ButtonName(hands, HandButton(true, hands)), "Left hand");
				key(game::ButtonName(hands, HandButton(false, hands)), "Right hand");
			} else {
				// A second press takes off what is already on, as in the game.
				key(game::ButtonName(device, Mapped("Accept", device, Context::kFavorites, pad ? 0x1000 : 0x12)),
					slots[selected].hand.empty() || slots[selected].group == 3 ? verb : "Unequip");
			}
		}
		if ((slots.empty() || !slots[selected].pair) && pairs::WhyNot(a_player).empty()) {
			key(pad ? game::ButtonName(device, 0x4000) : "P", "Set pair");
		}
		key(pad ? game::ButtonName(device, 0x0080) : "V", "List");
		if (Settings::Get().favView != 0) {
			key(pad ? game::ButtonName(device, 0x0040) : "D", "Make wheel default");
		}
		key(pad ? game::ButtonName(device, 0x0002) : "F", "Game's list");
		key(game::ButtonName(device, Mapped("Cancel", device, Context::kFavorites, pad ? 0x2000 : 0x0F)), "Close");

		const std::size_t first = selected / kPerPage * kPerPage;
		const std::size_t last = std::min(first + kPerPage, slots.size());
		float             top[6]{};
		for (const auto& slot : slots) {
			top[slot.group] = std::max(top[slot.group], slot.rating);
		}

		std::string list;
		for (std::size_t i = first; i < last; ++i) {
			auto& slot = slots[i];
			// Damage and armour get a bar against the best of their group.
			if (const auto mark = slot.stats.find(",-2]"); mark != std::string::npos) {
				const int share = top[slot.group] > 0.0f ? static_cast<int>(std::lround(slot.rating / top[slot.group] * 100.0f)) : 0;
				slot.stats.replace(mark, 4, std::format(",{}]", share));
			}
			list += std::format(R"({}{{"n":{},"i":"{}","g":"{}","hand":"{}","k":{},"a":{},"d":{},"s":[{}])", list.empty() ? "" : ",",
				json::Str(slot.name), slot.icon, kGroups[slot.group], slot.hand, slot.key, json::Str(slot.verb), json::Str(slot.detail), slot.stats);
			list += std::format(R"(,"sk":"{}","tint":"{}","p":"{}")", slot.sky, slot.tint, slot.picture);
			list += slot.second;
			list += std::format(R"(,"h":[{}])", slot.hands);
			if (slot.count > 1) {
				list += std::format(R"(,"c":"x{}")", slot.count);
			}
			list += "}";
		}

		// The middle shows what the right hand holds now.
		std::string equipped = R"({"i":"paw","n":"Fists","c":"","cl":""})";
		if (auto* form = a_player->GetEquippedObject(false)) {
			std::string name = game::Clean(form->GetName()), value, label;
			const char* icon = "gem";
			if (auto* weapon = form->As<RE::TESObjectWEAP>()) {
				icon = game::ItemIcon(weapon);
				if (auto* entry = a_player->GetEquippedEntryData(false)) {
					name = game::Clean(entry->GetDisplayName());
					value = Number(std::round(a_player->GetDamage(entry)));
					label = "DAMAGE";
				}
			} else if (auto* spell = form->As<RE::SpellItem>()) {
				const auto school = spell->GetAssociatedSkill();
				icon = school == RE::ActorValue::kDestruction ? "flame" : school == RE::ActorValue::kRestoration ? "heal" : "gem";
				value = std::to_string(std::lround(spell->CalculateMagickaCost(a_player)));
				label = "MAGICKA";
			}
			equipped = std::format(R"({{"i":"{}","n":{},"c":{},"cl":"{}"}})", icon, json::Str(name), json::Str(value), label);
		}

		return std::format(R"("favourites":{{"model":{},"more":{},"slots":[{}],"selected":{},"page":{},"pages":{},"pad":{},"keys":[{}],"equipped":{}}})",
			json::Bool(hasModel), more, list, slots.empty() ? 0 : selected - first, selected / kPerPage + 1, (slots.size() + kPerPage - 1) / kPerPage,
			json::Bool(pad), keys, equipped);
	}

	// Game speed while the wheel is up, as in the Fallout 4 version: only from normal speed, and only ever
	// put back if it is still what we set, so a slow time effect is left alone.
	void Slow(bool a_on)
	{
		auto*       timer = RE::BSTimer::GetSingleton();
		const float now = RE::BSTimer::QGlobalTimeMultiplier();
		if (!timer) {
			return;
		}
		const int speed = Settings::Get().favSpeed;
		if (a_on) {
			if (slowedTo == 0.0f && speed > 0 && speed < 100 && std::abs(now - 1.0f) < 0.001f) {
				slowedTo = static_cast<float>(speed) / 100.0f;
				timer->SetGlobalTimeMultiplier(slowedTo, true);
			}
		} else if (slowedTo > 0.0f) {
			if (std::abs(now - slowedTo) < 0.001f) {
				timer->SetGlobalTimeMultiplier(1.0f, true);
			}
			slowedTo = 0.0f;
		}
	}

	// The game's own item preview, placed in the middle of the wheel. It reads where to draw from these
	// settings (SkyUI changes the same ones), so they are changed while the wheel is up and then put back.
	std::vector<std::pair<RE::Setting*, float>> changed;

	RE::Setting* Find(const char* a_name)
	{
		auto*        prefs = RE::INIPrefSettingCollection::GetSingleton();
		auto*        ini = RE::INISettingCollection::GetSingleton();
		RE::Setting* found = prefs ? prefs->GetSetting(a_name) : nullptr;
		return found ? found : ini ? ini->GetSetting(a_name) : nullptr;
	}

	void Change(const char* a_name, float a_value, bool a_multiply = false)
	{
		if (auto* setting = Find(a_name)) {
			changed.emplace_back(setting, setting->data.f);
			setting->data.f = a_multiply ? setting->data.f * a_value : a_value;
		}
	}

	void EndPreview()
	{
		if (!showing3D) {
			return;
		}
		if (auto* preview = RE::Inventory3DManager::GetSingleton()) {
			preview->End3D();  // empties the stage by itself; unloading just before it is a known crash
		}
		for (auto& [setting, value] : changed) {
			setting->data.f = value;
		}
		changed.clear();
		showing3D = false;
		shown3D = 0;
		hasModel = false;
	}

	void Message(RE::UI_MESSAGE_TYPE a_type, std::string_view a_menu = {});

	void HidePreview()
	{
		if (previewAsked) {
			previewAsked = false;
			Message(RE::UI_MESSAGE_TYPE::kHide);
		}
	}

	// Run as our preview menu is shown.
	void BeginPreview()
	{
		auto* preview = RE::Inventory3DManager::GetSingleton();
		if (!preview || showing3D) {
			return;
		}
		const float size = static_cast<float>(Settings::Get().favModelSize) / 100.0f;
		const float height = static_cast<float>(Settings::Get().favModelHeight);
		for (const char* wide : { "", "Wide" }) {
			Change(std::format("fInventory3DItemPosX{}:Interface", wide).c_str(), 0.0f);
			Change(std::format("fInventory3DItemPosZ{}:Interface", wide).c_str(), height);
			Change(std::format("fInventory3DItemPosScale{}:Interface", wide).c_str(), size, true);
		}
		preview->Begin3D(RE::INTERFACE_LIGHT_SCHEME::kInventory);
		showing3D = true;
		logger::info("3D preview: our menu opened");
	}

	void Preview()
	{
		auto* preview = RE::Inventory3DManager::GetSingleton();
		if (!preview || !Settings::Get().favModel || selected >= slots.size()) {
			return;
		}
		if (!previewAsked) {
			previewAsked = true;
			Message(RE::UI_MESSAGE_TYPE::kShow);
		}
		if (!showing3D) {
			return;
		}
		const auto& slot = slots[selected];
		if (!slot.form || slot.form->GetFormID() == shown3D) {
			return;
		}
		shown3D = slot.form->GetFormID();
		reportAfter = 60;
		preview->UnloadInventoryItem();

		// Spells and shouts have a model made for the magic menu.
		RE::TESBoundObject* object = nullptr;
		RE::ExtraDataList*  extra = nullptr;
		if (auto* shout = slot.form->As<RE::TESShout>()) {
			object = static_cast<RE::BGSMenuDisplayObject*>(shout)->GetMenuDisplayObject();
		} else if (auto* spell = slot.form->Is(RE::FormType::Spell) ? slot.form->As<RE::SpellItem>() : nullptr) {
			object = spell->GetMenuDisplayObject();
		} else {
			object = slot.form->As<RE::TESBoundObject>();
			extra = slot.extra;
		}
		if (object) {
			preview->LoadInventoryItem(object, extra);
		}
		logger::info("3D preview: asked for {:08X} ({}), model form {:08X}", shown3D, slot.name, object ? object->GetFormID() : 0);
	}

	// Draws the model. Until the game is seen to draw one, the view shows the large icon in its place.
	void DrawPreview()
	{
		auto* preview = RE::Inventory3DManager::GetSingleton();
		if (!preview) {
			return;
		}
		auto&      models = preview->GetRuntimeData().loadedModels;
		const bool loaded = !models.empty() && models.back().spModel;

		// Measured a second after a new thing is shown, once its model has settled.
		if (draw3d::Model(preview, reportAfter == 1 && loaded) > 0) {
			sawPixels = true;
		}
		if ((loaded && sawPixels) != hasModel) {
			hasModel = loaded && sawPixels;
			stale = true;
		}
		if (reportAfter > 0 && --reportAfter == 0) {
			logger::info("3D preview: {} loaded, radius {}, place {} {} {}, scale {}", models.size(),
				loaded ? models.back().spModel->worldBound.radius : 0.0f, preview->itemPos.x, preview->itemPos.y,
				preview->itemPos.z, preview->itemScale);
		}
	}

	// The game draws the item preview from a menu's own drawing step. This one has nothing but the model, set up
	// as the preview menu of a mod where it is known to work.
	class PreviewMenu : public RE::IMenu
	{
	public:
		static constexpr auto NAME = "EmberUIPreview";

		PreviewMenu()
		{
			menuFlags.set(RE::UI_MENU_FLAGS::kCustomRendering, RE::UI_MENU_FLAGS::kUsesMenuContext,
				RE::UI_MENU_FLAGS::kUpdateUsesCursor);
			depthPriority = 11;
		}

		static RE::IMenu* Create() { return new PreviewMenu(); }

		RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& a_message) override
		{
			switch (a_message.type.get()) {
			case RE::UI_MESSAGE_TYPE::kShow:
				BeginPreview();
				break;
			case RE::UI_MESSAGE_TYPE::kHide:
				EndPreview();
				break;
			default:
				break;
			}
			return RE::IMenu::ProcessMessage(a_message);
		}

		void PostDisplay() override
		{
			if (ours && showing3D) {
				DrawPreview();
			}
		}
	};

	void Message(RE::UI_MESSAGE_TYPE a_type, std::string_view a_menu)
	{
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			queue->AddMessage(RE::BSFixedString(a_menu.empty() ? PreviewMenu::NAME : a_menu), a_type, nullptr);
		}
	}

	void UseSoon(bool a_left)
	{
		SKSE::GetTaskInterface()->AddTask([a_left]() { Use(a_left); });
	}

	// The same controls as the game's favourites list, read from its control map so remapping carries over.
	void Pressed(const RE::ButtonEvent* a_button)
	{
		const auto  device = a_button->GetDevice();
		const auto  code = a_button->GetIDCode();
		const auto& event = a_button->QUserEvent();
		const bool  pad = device == RE::INPUT_DEVICE::kGamepad;
		const bool  keyboard = device == RE::INPUT_DEVICE::kKeyboard;
		if (!pad && !keyboard && device != RE::INPUT_DEVICE::kMouse) {
			return;
		}

		if (keyboard && code >= 0x02 && code <= 0x09) {  // 1 to 8: the quick key itself
			const int key = static_cast<int>(code) - 1;
			for (std::size_t i = 0; i < slots.size(); ++i) {
				if (slots[i].key == key) {
					Select(i);
					UseSoon(false);
					break;
				}
			}
			return;
		}
		if ((keyboard && code == 0x21) || (pad && code == 0x0002)) {  // F or d-pad down: the game's own list
			Close(true);
		} else if ((pad && code == 0x0080) || (keyboard && code == 0x2F)) {  // right stick or V: the list
			toList = true;
			Close(false);
		} else if ((pad && code == 0x0040) || (keyboard && code == 0x20)) {  // left stick or D
			SKSE::GetTaskInterface()->AddTask([]() {
				Settings::Get().SetFavView(0);
				stale = true;
			});
		} else if (pad && code == 0x4000) {
			SKSE::GetTaskInterface()->AddTask([]() { PairButton(true, true); });
		} else if (keyboard && code == 0x19) {  // P
			SKSE::GetTaskInterface()->AddTask([]() { PairButton(false, true); });
		} else if (keyboard && code == 0xD3) {  // Delete
			SKSE::GetTaskInterface()->AddTask([]() { PairButton(true, false); });
		} else if (code == HandButton(true, device)) {
			UseSoon(true);
		} else if (code == HandButton(false, device)) {
			UseSoon(false);
		} else if (event == "Accept" || (pad && code == 0x1000) || (keyboard && code == 0x1C)) {
			UseSoon(false);
		} else if (event == "Up" || event == "Left" || (pad && (code == 0x0001 || code == 0x0004)) ||
				   (keyboard && (code == 0xC8 || code == 0xCB)) || (device == RE::INPUT_DEVICE::kMouse && code == 8)) {
			Step(-1);
		} else if ((!pad && event == "Down") || event == "Right" || (pad && code == 0x0008) ||
				   (keyboard && (code == 0xD0 || code == 0xCD)) || (device == RE::INPUT_DEVICE::kMouse && code == 9)) {
			Step(1);
		} else if (event == "Cancel" || (pad && code == 0x2000) || (keyboard && (code == 0x01 || code == 0x0F))) {
			Close(false);
		}
	}

	std::atomic<std::chrono::steady_clock::time_point> pressed{};  // the favourites button, last
	std::atomic_bool                                   waiting = false;  // to see whether it opened anything

	class Events :
		public RE::BSTEventSink<RE::InputEvent*>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_events, RE::BSTEventSource<RE::InputEvent*>*) override
		{
			auto* ui = RE::UI::GetSingleton();
			// Watched for so that a press that opens nothing can be explained.
			if (const auto* names = RE::UserEvents::GetSingleton(); names && ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME)) {
				for (auto* event = a_events ? *a_events : nullptr; event; event = event->next) {
					if (const auto* button = event->AsButtonEvent(); button && button->IsDown() && button->QUserEvent() == names->favorites) {
						pressed = std::chrono::steady_clock::now();
						waiting = true;
					}
				}
			}
			// The press that opened the menu is not a press inside it, and the console has the keyboard when up.
			if (!ours || !ui || ui->IsMenuOpen(RE::Console::MENU_NAME) || std::chrono::steady_clock::now() - opened < 150ms) {
				return RE::BSEventNotifyControl::kContinue;
			}
			for (auto* event = a_events ? *a_events : nullptr; event && ours; event = event->next) {
				if (const auto* button = event->AsButtonEvent()) {
					if (button->IsDown()) {
						Pressed(button);
					}
				} else if (auto* stick = event->AsThumbstickEvent()) {
					if (std::hypot(stick->xValue, stick->yValue) > 0.6f) {
						Aim(stick->xValue, stick->yValue);
					}
				} else if (auto* mouse = event->AsMouseMoveEvent()) {
					aimX += static_cast<float>(mouse->mouseInputX);
					aimY += static_cast<float>(mouse->mouseInputY);
					if (const float length = std::hypot(aimX, aimY); length > 60.0f) {
						aimX *= 60.0f / length;
						aimY *= 60.0f / length;
						Aim(aimX, -aimY);
					}
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && a_event->opening && standIn && a_event->menuName == RE::FavoritesMenu::MENU_NAME) {
				Message(RE::UI_MESSAGE_TYPE::kHide, RE::FavoritesMenu::MENU_NAME);
			}
			if (a_event && !a_event->opening && a_event->menuName == RE::FavoritesMenu::MENU_NAME) {
				armed = 0;
				if (std::exchange(standIn, false) || std::exchange(toList, false)) {
					SKSE::GetTaskInterface()->AddTask([]() {
						if (!inventory::OpenFavourites()) {
							favourites::ShowGameList();
						}
					});
				}
				HidePreview();
				Slow(false);
				ours = false;
				stale = true;
				if (reopen) {
					reopen = false;
					nextFull = true;
					SKSE::GetTaskInterface()->AddTask([]() {
						if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
							queue->AddMessage(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME), RE::UI_MESSAGE_TYPE::kShow, nullptr);
						}
					});
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// SkyUI's icon file, as text, for the view to draw from. Read from the player's own install.
	std::string IconFile()
	{
		RE::BSResourceNiBinaryStream stream(kIconFile);
		if (!stream.good()) {
			logger::warn("{} was not found, so the wheel uses its own line icons.", kIconFile);
			return {};
		}
		std::vector<std::uint8_t> bytes;
		std::uint8_t              next{};
		// The stream has its own buffer, so a byte at a time is fine for a file this small.
		while (bytes.size() < 2 * 1024 * 1024 && stream.get(next)) {
			bytes.push_back(next);
		}
		constexpr auto digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string    out;
		out.reserve((bytes.size() + 2) / 3 * 4);
		for (std::size_t i = 0; i < bytes.size(); i += 3) {
			const std::size_t left = bytes.size() - i;
			const std::uint32_t three = bytes[i] << 16 | (left > 1 ? bytes[i + 1] << 8 : 0) | (left > 2 ? bytes[i + 2] : 0);
			out += digits[three >> 18 & 63];
			out += digits[three >> 12 & 63];
			out += left > 1 ? digits[three >> 6 & 63] : '=';
			out += left > 2 ? digits[three & 63] : '=';
		}
		return out;
	}

	// Chooses, as the game makes the menu, whether this time it is the wheel.
	RE::IMenu* (*makeMenu)() = nullptr;

	RE::IMenu* MakeMenu()
	{
		auto* menu = makeMenu();
		const auto* ui = RE::UI::GetSingleton();
		const bool  full = std::exchange(nextFull, false);
		const bool  wheel = std::exchange(nextWheel, false);
		const bool  mine = menu && !full && Settings::Get().favWheel && ui && ui->IsShowingMenus();
		standIn = mine && !wheel && Settings::Get().favView == 1 && inventory::CanOpenFavourites();
		ours = mine && !standIn && viewReady && viewReady();
		waiting = false;
		logger::info("Favourites: opened as {}", ours ? "the wheel" : standIn ? "the list" : "the game's own list");
		if (ours) {
			// Left unpaused so the world can carry on slowly. At 0% the game stays paused, as normal.
			if (Settings::Get().favSpeed > 0) {
				menu->menuFlags.reset(RE::UI_MENU_FLAGS::kPausesGame);
			}
			opened = std::chrono::steady_clock::now();
			aimX = aimY = 0.0f;
			stale = true;
		}
		return menu;
	}

	struct ProcessMessage
	{
		static RE::UI_MESSAGE_RESULTS Thunk(RE::FavoritesMenu* a_menu, RE::UIMessage& a_message)
		{
			const auto type = a_message.type.get();
			if ((ours || standIn) && (type == RE::UI_MESSAGE_TYPE::kScaleformEvent || type == RE::UI_MESSAGE_TYPE::kUserEvent)) {
				return RE::UI_MESSAGE_RESULTS::kHandled;
			}
			return original(a_menu, a_message);
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	struct AdvanceMovie
	{
		static void Thunk(RE::FavoritesMenu* a_menu, float a_interval, std::uint32_t a_time)
		{
			original(a_menu, a_interval, a_time);
			if (ours) {
				Slow(true);
				Preview();
				// The player stops updating if the game is paused, so the wheel is driven from here too.
				if (frame) {
					frame();
				}
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	struct PostDisplay
	{
		static void Thunk(RE::FavoritesMenu* a_menu)
		{
			if (!ours && !standIn) {
				original(a_menu);
			}
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};

	struct CanProcess
	{
		static bool Thunk(RE::MenuEventHandler* a_handler, RE::InputEvent* a_event)
		{
			return !ours && !standIn && original(a_handler, a_event);
		}
		static inline REL::Relocation<decltype(Thunk)> original;
	};
}

namespace favourites
{
	void Install(bool (*a_viewReady)(), void (*a_frame)())
	{
		viewReady = a_viewReady;
		frame = a_frame;
		auto* ui = RE::UI::GetSingleton();
		if (!ui) {
			return;
		}
		const auto found = ui->menuMap.find(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME));
		if (found == ui->menuMap.end() || !found->second.create) {
			logger::warn("The favourites menu was not found. The game's own list is used.");
			return;
		}
		ui->Register(PreviewMenu::NAME, PreviewMenu::Create);
		makeMenu = found->second.create;
		found->second.create = MakeMenu;

		REL::Relocation<std::uintptr_t> menu{ RE::VTABLE_FavoritesMenu[0] };
		ProcessMessage::original = menu.write_vfunc(0x4, ProcessMessage::Thunk);
		AdvanceMovie::original = menu.write_vfunc(0x5, AdvanceMovie::Thunk);
		PostDisplay::original = menu.write_vfunc(0x6, PostDisplay::Thunk);
		REL::Relocation<std::uintptr_t> handler{ RE::VTABLE_FavoritesMenu[1] };
		CanProcess::original = handler.write_vfunc(0x1, CanProcess::Thunk);

		if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(Events::Get());
		}
		ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
	}

	void Reset()
	{
		HidePreview();
		EndPreview();
		Slow(false);
		iconsSent = false;
		ours = false;
		reopen = false;
		nextFull = false;
		nextWheel = false;
		standIn = false;
		toList = false;
		armed = 0;
		stale = true;
		chosen = 0;
		selected = 0;
		slots.clear();
	}

	void ShowWheel()
	{
		nextWheel = true;
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			queue->AddMessage(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME), RE::UI_MESSAGE_TYPE::kShow, nullptr);
		}
	}

	void ShowGameList()
	{
		nextFull = true;
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			queue->AddMessage(RE::BSFixedString(RE::FavoritesMenu::MENU_NAME), RE::UI_MESSAGE_TYPE::kShow, nullptr);
		}
	}

	bool Open()
	{
		auto* ui = RE::UI::GetSingleton();
		return ours && ui && ui->IsMenuOpen(RE::FavoritesMenu::MENU_NAME);
	}

	// The game opens nothing at all while there are no favourites, which looks like a fault.
	void Explain(RE::PlayerCharacter* a_player)
	{
		if (!waiting || std::chrono::steady_clock::now() - pressed.load() < 700ms) {
			return;
		}
		waiting = false;
		if (!Settings::Get().favWheel) {
			return;
		}
		Gather(a_player);
		logger::info("Favourites: the button was pressed and the menu did not open, with {} favourites", slots.size());
		if (slots.empty()) {
			RE::SendHUDMessage::ShowHUDMessage(std::format("No favourites yet. Press {} on something in your inventory or magic to add it.", Gamepad() ? "Y" : "F").c_str());
		}
	}

	std::string Update(RE::PlayerCharacter* a_player)
	{
		Explain(a_player);
		if (!Open()) {
			return R"("favourites":null)";
		}
		static std::chrono::steady_clock::time_point last;
		const auto                                   now = std::chrono::steady_clock::now();
		if (stale.exchange(false) || now - last >= 150ms) {
			last = now;
			cached = Build(a_player);
		}
		if (!iconsSent) {
			iconsSent = true;
			if (const auto icons = IconFile(); !icons.empty()) {
				return std::format(R"("skyicons":"{}",{})", icons, cached);
			}
		}
		return cached;
	}
}
