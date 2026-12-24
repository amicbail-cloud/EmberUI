#pragma once

// Which visual effect a spell, enchantment, poison or magic effect gets. Names match the view's.
namespace fx
{
	const char* Of(const RE::EffectSetting* a_effect);

	// The strongest look among an item's effects. "arcane" when nothing more specific fits, so no magic is left plain.
	const char* Of(const RE::MagicItem* a_item);
}
