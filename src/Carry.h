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
	std::vector<Hung> Body(RE::PlayerCharacter* a_player);
	// How many of these, out of a_count, there is room to pick up.
	int Room(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count);
	// Whether a weapon in hand has somewhere to hang.
	bool CanStow(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object);
	// One of the places a thing can go in Hardcore, and what has to make way for it.
	struct Choice
	{
		struct Drop
		{
			RE::FormID id;
			int        count;
			bool       worn;
		};
		std::string             text;
		std::vector<Drop>       drops;
		std::vector<RE::FormID> away{};    // put back in their own slots
		int                     slot{ -1 };
		int                     hand{};    // 1 right, 2 left, 3 both
		bool                    loose{};   // held with nowhere to hang, so it falls when put away
	};
	// Whether the player has to be asked where this goes. True with no choices when there is nowhere at all.
	bool Ask(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, int a_count, std::vector<Choice>& a_choices);
	// Says where it is to go, before it is picked up.
	void Make(RE::TESBoundObject* a_object, const Choice& a_choice);
	// Drops what had to make way, once it has been. The game will not pick a thing up in the same moment as it drops another.
	void Shed(RE::PlayerCharacter* a_player, const Choice& a_choice);
	// One of the places a thing can be moved to, and all that would happen if it was.
	struct Plan
	{
		std::string                to;      // a slot, "R", "L" or "wear"
		std::string                text;
		std::vector<Choice::Drop>  drops{};
		std::vector<RE::FormID>    off{};   // taken out of a hand, but kept
		std::vector<RE::FormID>    pack{};  // out of its slot and back to the inventory
		RE::FormID                 moves{};  // to another slot
		std::string                movesTo{};
		RE::FormID                 other{};  // to the hand that this one leaves
		bool                       self{};   // this one leaves your hand
		bool                       loose{};  // held with nowhere to hang
		int                        hand{};   // 1 right, 2 left, 3 both
		std::vector<std::uint32_t> after{};
	};
	// a_from is a slot, "R", "L", "pack" or "them". Slots are left out if a_slots is false.
	std::vector<Plan> Plans(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const std::string& a_from, bool a_slots);
	// Drops what has to go and gives the slots out anew. Moving the thing itself is up to whoever asked.
	void Begin(RE::PlayerCharacter* a_player, const Plan& a_plan);
	// Whether taking this off or out of its slot leaves nowhere for it.
	bool WouldDrop(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, bool a_worn);
	// Weapons and armour in Hardcore, which never go in without the player saying where.
	bool Big(RE::TESBoundObject* a_object);
	void Forget(RE::FormID a_id, const std::string& a_slot);  // out of its slot, back to the inventory
	void Save(SKSE::SerializationInterface* a_save);
	void Load(SKSE::SerializationInterface* a_save, std::uint32_t a_length);
	void Revert();
	// Move a thing in the grid. False if it does not fit there.
	bool Place(RE::PlayerCharacter* a_player, std::uint64_t a_key, int a_x, int a_y, bool a_turned);
}
