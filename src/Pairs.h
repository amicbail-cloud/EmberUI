#pragma once

#include "PairList.h"

// Pairs: a left and a right hand saved together, kept with each character's save game.
namespace pairs
{
	void Register();  // with the save game, as the plugin loads

	const std::vector<pairlist::Pair>& All();
	// Why what is in the hands can't be saved as a pair, or empty if it can.
	std::string WhyNot(RE::PlayerCharacter* a_player);
	std::string Set(RE::PlayerCharacter* a_player);  // saves the hands; returns what to tell the player
	void        Remove(std::uint32_t a_id);          // only ever at the player's asking
	// Puts the pair in the hands. Returns why not, or empty. a_now when the game is paused.
	std::string Use(RE::PlayerCharacter* a_player, std::uint32_t a_id, bool a_now);
	// The id of the pair now in the hands, or 0.
	std::uint32_t InHands(RE::PlayerCharacter* a_player);
	std::string   Missing(RE::PlayerCharacter* a_player, const pairlist::Pair& a_pair);
}
