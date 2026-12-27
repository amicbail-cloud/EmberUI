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
	// Clears the way for it. Then it can be picked up, and it goes where it was chosen to.
	void Make(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_object, const Choice& a_choice);
	// Move a thing in the grid. False if it does not fit there.
	bool Place(RE::PlayerCharacter* a_player, std::uint64_t a_key, int a_x, int a_y, bool a_turned);
}
