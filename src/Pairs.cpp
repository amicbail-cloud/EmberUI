#include "Pairs.h"

#include "Carry.h"
#include "Game.h"

namespace
{
	constexpr std::uint32_t kPlugin = 'EMUI', kRecord = 'PAIR';
	constexpr RE::FormID    kRightSlot = 0x13F42, kLeftSlot = 0x13F43, kBothSlot = 0x13F45;

	pairlist::List list;

	enum class Fit
	{
		kNone,
		kLeft,
		kEither
	};

	Fit FitOf(RE::TESForm* a_form)
	{
		if (!a_form) return Fit::kNone;
		if (const auto* weapon = a_form->As<RE::TESObjectWEAP>()) {
			const bool one = weapon->IsOneHandedSword() || weapon->IsOneHandedDagger() || weapon->IsOneHandedAxe() ||
			                 weapon->IsOneHandedMace() || weapon->IsStaff();
			return one && !weapon->IsBound() ? Fit::kEither : Fit::kNone;
		}
		if (const auto* armor = a_form->As<RE::TESObjectARMO>()) return armor->IsShield() ? Fit::kLeft : Fit::kNone;
		if (a_form->Is(RE::FormType::Light)) return Fit::kLeft;
		if (a_form->Is(RE::FormType::Scroll)) return Fit::kEither;
		if (auto* spell = a_form->As<RE::SpellItem>()) {
			const auto* slot = spell->GetEquipSlot();
			return spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell && !(slot && slot->GetFormID() == kBothSlot) ? Fit::kEither : Fit::kNone;
		}
		return Fit::kNone;
	}

	// Scrolls are spells to the game, but are carried like any item.
	RE::SpellItem* Spell(RE::TESForm* a_form)
	{
		return a_form && a_form->Is(RE::FormType::Spell) ? a_form->As<RE::SpellItem>() : nullptr;
	}

	std::string NameInHand(RE::PlayerCharacter* a_player, RE::TESForm* a_form, bool a_left)
	{
		if (!Spell(a_form)) {
			if (auto* entry = a_player->GetEquippedEntryData(a_left)) return game::Clean(entry->GetDisplayName());
		}
		return game::Clean(a_form->GetName());
	}

	pairlist::Pair Hands(RE::PlayerCharacter* a_player)
	{
		pairlist::Pair hands;
		if (auto* form = a_player->GetEquippedObject(false)) {
			hands.right = form->GetFormID();
			hands.rightName = NameInHand(a_player, form, false);
		}
		if (auto* form = a_player->GetEquippedObject(true)) {
			hands.left = form->GetFormID();
			hands.leftName = NameInHand(a_player, form, true);
		}
		return hands;
	}

	int Count(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object)
	{
		const auto inventory = a_player->GetInventory([&](RE::TESBoundObject& a_other) { return &a_other == a_object; });
		const auto found = inventory.find(a_object);
		return found == inventory.end() ? 0 : found->second.first;
	}

	// The copy with the saved name, so the improved one is taken rather than a plain one.
	RE::ExtraDataList* Copy(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const std::string& a_name)
	{
		auto       inventory = a_player->GetInventory([&](RE::TESBoundObject& a_other) { return &a_other == a_object; });
		const auto found = inventory.find(a_object);
		if (found == inventory.end() || !found->second.second || !found->second.second->extraLists) return nullptr;
		for (auto* extra : *found->second.second->extraLists) {
			const char* name = extra ? extra->GetDisplayName(a_object) : nullptr;
			if (name && game::Clean(name) == a_name) return extra;
		}
		return nullptr;
	}

	bool Has(RE::PlayerCharacter* a_player, RE::TESForm* a_form, int a_copies)
	{
		if (auto* spell = Spell(a_form)) return a_player->HasSpell(spell);
		auto* object = a_form ? a_form->As<RE::TESBoundObject>() : nullptr;
		return object && Count(a_player, object) >= a_copies;
	}

	void Put(RE::PlayerCharacter* a_player, RE::ActorEquipManager* a_equip, RE::TESForm* a_form, const std::string& a_name, bool a_left, bool a_now)
	{
		const auto* slot = RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_left ? kLeftSlot : kRightSlot);
		if (auto* spell = Spell(a_form)) {
			a_equip->EquipSpell(a_player, spell, slot);
		} else if (auto* object = a_form->As<RE::TESBoundObject>()) {
			const bool handed = !object->Is(RE::FormType::Armor) && !object->Is(RE::FormType::Light);
			a_equip->EquipObject(a_player, object, Copy(a_player, object, a_name), 1, handed ? slot : nullptr, !a_now, false, true, a_now);
		}
	}

	void Save(SKSE::SerializationInterface* a_save)
	{
		const auto data = list.Pack();
		if (!a_save->OpenRecord(kRecord, 1) || !a_save->WriteRecordData(data.data(), static_cast<std::uint32_t>(data.size()))) {
			logger::error("The favourite pairs could not be saved");
		}
		carry::Save(a_save);
	}

	void Load(SKSE::SerializationInterface* a_save)
	{
		list.Clear();
		std::uint32_t type = 0, version = 0, length = 0;
		while (a_save->GetNextRecordInfo(type, version, length)) {
			if (type == 'HUNG' && version == 1) {
				carry::Load(a_save, length);
				continue;
			}
			if (type == 'TOLD') {
				carry::Told();
				continue;
			}
			if (type != kRecord || version != 1 || length > 65536) continue;
			std::vector<std::uint8_t> data(length);
			if (a_save->ReadRecordData(data.data(), length) != length) continue;
			list.Unpack(data, [&](std::uint32_t a_old) {
				RE::FormID now = 0;
				return a_old && a_save->ResolveFormID(a_old, now) ? now : RE::FormID{ 0 };
			});
		}
	}

	void Revert(SKSE::SerializationInterface*) {
		list.Clear();
		carry::Revert();
	}
}

namespace pairs
{
	void Register()
	{
		if (const auto* save = SKSE::GetSerializationInterface()) {
			save->SetUniqueID(kPlugin);
			save->SetSaveCallback(Save);
			save->SetLoadCallback(Load);
			save->SetRevertCallback(Revert);
		}
	}

	const std::vector<pairlist::Pair>& All() { return list.All(); }

	std::string WhyNot(RE::PlayerCharacter* a_player)
	{
		auto* right = a_player->GetEquippedObject(false);
		auto* left = a_player->GetEquippedObject(true);
		if (!right || !left) return "Put something in each hand first.";
		if (FitOf(right) != Fit::kEither || FitOf(left) == Fit::kNone) return "Two-handed things can't be paired.";
		if (list.Match(Hands(a_player))) return "That pair is already saved.";
		return {};
	}

	std::string Set(RE::PlayerCharacter* a_player)
	{
		if (auto why = WhyNot(a_player); !why.empty()) return why;
		const auto hands = Hands(a_player);
		return list.Add(hands) ? "Pair saved: " + hands.leftName + " and " + hands.rightName : "No room for more pairs.";
	}

	void Remove(std::uint32_t a_id) { list.Remove(a_id); }

	std::string Missing(RE::PlayerCharacter* a_player, const pairlist::Pair& a_pair)
	{
		auto*      right = RE::TESForm::LookupByID(a_pair.right);
		auto*      left = RE::TESForm::LookupByID(a_pair.left);
		const bool twice = right && right == left && !Spell(right);
		if (!Has(a_player, right, 1)) return "You no longer have " + a_pair.rightName + ".";
		if (!Has(a_player, left, twice ? 2 : 1)) return twice ? "You need two of " + a_pair.leftName + "." : "You no longer have " + a_pair.leftName + ".";
		return {};
	}

	std::string Use(RE::PlayerCharacter* a_player, std::uint32_t a_id, bool a_now)
	{
		const auto* pair = list.Find(a_id);
		auto*       equip = RE::ActorEquipManager::GetSingleton();
		if (!pair || !equip) return "That pair has gone.";
		if (auto why = Missing(a_player, *pair); !why.empty()) return why;
		auto* right = RE::TESForm::LookupByID(pair->right);
		auto* left = RE::TESForm::LookupByID(pair->left);

		// A single weapon in the wrong hand has to leave it before it can cross over.
		const auto free = [&](RE::TESForm* a_wanted, bool a_hand) {
			auto* object = a_wanted->As<RE::TESObjectWEAP>();
			if (object && a_player->GetEquippedObject(a_hand) == a_wanted && Count(a_player, object) < 2) {
				equip->UnequipObject(a_player, object, nullptr, 1,
					RE::TESForm::LookupByID<RE::BGSEquipSlot>(a_hand ? kLeftSlot : kRightSlot), !a_now, false, true, a_now);
			}
		};
		free(right, true);
		free(left, false);
		Put(a_player, equip, right, pair->rightName, false, a_now);
		Put(a_player, equip, left, pair->leftName, true, a_now);
		return {};
	}

	std::uint32_t InHands(RE::PlayerCharacter* a_player)
	{
		const auto* found = list.Match(Hands(a_player));
		return found ? found->id : 0;
	}
}
