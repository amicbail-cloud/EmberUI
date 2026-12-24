# EmberUI

A HUD for Skyrim Special Edition on PrismaUI. Built for game 1.6.1170.

## Status: 0.1.0, not yet tried in game

The design has been checked in a browser only. The C++ has not been compiled on the author's
machine; the first compile is the GitHub Actions run.

In this version: health, magicka, stamina, level and experience, carry weight and gold, clock with
date and moon, location, compass with markers, crosshair, activation prompt with theft warning,
enemy health, notifications (including level up and skill increase), and an MCM switch for each.

Planned next: survival needs, quest tracker, weapon and shout, followers, effects, stealth,
favourites wheel, quick loot, dialogue, item info, boss and floating bars, recent loot.

## Needs

SKSE, Address Library, PrismaUI 1.5.1, Media Keys Fix SKSE, SkyUI and MCM Helper.

## Known limits in 0.1.0

- Compass quest markers show only for targets in your current cell or worldspace.
- The moon phase is worked out from the number of days passed.
- While in dialogue or a pausing menu, EmberUI hides and the game's HUD shows as usual.
- The game's own HUD parts are hidden by name. Turn off other HUD mods.

## Release

Push to `main` to build. Push a tag such as `v0.1.0` to get a draft release with the zip.
`tools/make_esp.py` regenerates `mod/EmberUI.esp`.

## Licence

GPL-3.0 with the CommonLibSSE modding exception (see LICENSE and LICENSE-EXCEPTIONS.md).
Font licences are in `licenses/`.
