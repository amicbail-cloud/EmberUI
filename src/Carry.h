#pragma once

#include <string>
#include <vector>

// Hardcore carry capacity, the only thing besides weight that limits what the player carries, and where things
// sit in the Packed style, which is only a way of showing them. Both off unless chosen in the settings.
namespace carry
{
	enum Mode : int
	{
		kNormal = 0,
		kHardcore = 2
	};

	void Install();
	void Suspend();  // a game is about to load
	void Reset();    // a game has loaded
	void Check();    // deals with anything that arrived or came off, once the game is running

	// "mode":..,"gw":..,"tiles":[..],"slots":{..}, for the view. Empty if there is neither a grid nor Hardcore.
	std::string Describe(RE::PlayerCharacter* a_player);
	// What hangs where on the body and is not in use, in every mode, for the view and for showing it on the player.
	struct Hung
	{
		int        slot;  // rules::Slot
		RE::FormID id;
		int        kind;  // rules::Kind
	};
	// a_crowded: those that share their place with a weapon in use, with nowhere left to move to.
	std::vector<Hung> Body(RE::PlayerCharacter* a_player, std::vector<Hung>* a_crowded = nullptr);
	// How many of these, out of a_count, there is room to pick up.
	int Room(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count);
	// Whether a thing you have on has somewhere to go when it is taken off. Always, without Hardcore.
	bool CanStow(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object);
	// Hardcore: what is in the hands has no slot to go in, so it has to stay there.
	bool MustHold(RE::PlayerCharacter* a_player);
	struct Drop
	{
		RE::FormID id;
		int        count;
		bool       worn;
	};
	// One of the places a thing can be moved to, and all that would happen if it was.
	struct Plan
	{
		std::string                to;      // a slot, "R", "L" or "wear"
		std::string                text;
		std::vector<Drop>          drops{};
		std::vector<RE::FormID>    off{};   // taken out of a hand, but kept
		std::vector<RE::FormID>    pack{};  // out of its slot and back to the inventory
		std::vector<std::pair<RE::FormID, std::string>> moves{};  // to another slot
		std::vector<std::pair<RE::FormID, std::string>> stows{};  // out of a hand and into a slot
		RE::FormID                 other{};  // to the hand that this one leaves
		bool                       self{};   // this one leaves your hand
		int                        hand{};   // 1 right, 2 left, 3 both
		std::vector<std::uint32_t> after{};
		std::string                note{};   // for a swap
	};
	// a_from is a slot, "R", "L", "pack" or "them". Slots are left out if a_slots is false.
	std::vector<Plan> Plans(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const std::string& a_from, bool a_slots);
	// Drops what has to go and gives the slots out anew. Moving the thing itself is up to whoever asked.
	void Begin(RE::PlayerCharacter* a_player, const Plan& a_plan);
	// Hardcore, picking something up. Whether the player has to be asked where it goes: true with no choices when it
	// can't be picked up at all, and WhyNot says why.
	bool        Ask(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count, std::vector<Plan>& a_choices);
	std::string WhyNot(RE::TESBoundObject* a_object);
	// Hardcore's rows of potions and of arrows, which things go into without asking until they are full. After that one
	// can be swapped for another.
	bool              Rowed(RE::TESBoundObject* a_object);
	std::vector<Plan> Swaps(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count);
	std::string       RowFull(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object);  // what to say when it is
	std::vector<RE::FormID> Bottles(RE::PlayerCharacter* a_player);  // each potion and poison in the row
	// Says where it is to go, before it is picked up.
	void Reserve(RE::TESBoundObject* a_object, const Plan& a_plan);
	// Drops what had to make way, once it has been. The game will not pick a thing up in the same moment as it drops another.
	void Shed(RE::PlayerCharacter* a_player, const Plan& a_plan);
	// Weapons and armour in Hardcore, which never go in without the player saying where.
	bool Big(RE::TESBoundObject* a_object);
	// Hardcore: how much slower you are for what you wear, stow and hold, in percent, and how much you would be if the
	// thing was picked up as planned.
	int  Slowed(RE::PlayerCharacter* a_player);
	int  SlowedAfter(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const Plan& a_plan);
	// Drops something out of a hand. Not at once: the game puts back in your hands what was there before, and it stops for
	// good if the thing is taken away in the middle of that, or while a menu holds it still. So it is unequipped as
	// a favourite would be, once the game is running, and dropped when the hand has let go of it.
	void LetGo(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, bool a_left);
	bool LettingGo();  // something is waiting for that
	void Tick(RE::PlayerCharacter* a_player);  // keeps your speed right
	void Saving();                             // a save is about to be made, and is to have none of it in it
	void Forget(RE::FormID a_id, const std::string& a_slot);  // out of its slot, back to the inventory
	void Save(SKSE::SerializationInterface* a_save);
	void Load(SKSE::SerializationInterface* a_save, std::uint32_t a_length);
	void Told();  // the save says that slowing down has been explained
	void Revert();
	// Move a thing in the grid. False if it does not fit there.
	bool Place(RE::PlayerCharacter* a_player, std::uint64_t a_key, int a_x, int a_y, bool a_turned);
}
