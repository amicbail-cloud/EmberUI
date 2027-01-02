# EmberUI

A HUD for Skyrim Special Edition on PrismaUI. Built for game 1.6.1170.

## Status: 0.1.68

0.1.68: the Compact card in three levels: the card, its rows, and each single part. Every level can be dynamic, on or off by itself, a change
can bring up just that part, its row or the whole card, and rows and parts can be moved freely in Place the HUD.

0.1.67: a third HUD style, Compact, after ScintillaUI's Diamondback card: level in a diamond, progress, gold and weight, the three bars,
food, warmth and rest in Survival Mode, time, armour, resistances and speed. Dark tones and creams, with the rest of the HUD to match.
Numbers count to what they become, and say by colour whether that is better. What a potion or spell raises is gold.

0.1.66: in Hardcore a helmet hangs only from the right hip, and chest pieces, gauntlets and boots only from the left, where each looks
right. Weapons still go on either, and move over to make room.

0.1.65: Better Third Person Selection's floating prompt is hidden while EmberUI's equip and stow box or looting panel is up, so the two no
longer sit on top of each other.

0.1.64: message boxes the game puts up while one of EmberUI's screens is open, such as the one for a poison, now show over that screen
instead of waiting for it to close. A chest piece on a hip hangs neck up whatever its shape: one with wide shoulders hung on its side.

0.1.63: in Hardcore spare armour has no places of its own any more. Any piece hangs from either hip, in place of a sword, axe, mace or
torch. Bottles are a quarter of their real size and follow the line of the belt.

0.1.62: bottles on the belt stand upright, side by side from hip to hip, and no bigger than fits. Two sliders in the MCM for their
height and size. The spare chest piece sits closer to the back. Seen in game: the rows, swapping one potion for another, and the
places on the body.

0.1.61: the MCM's Test page can put down ten random potions and poisons.

0.1.60, all for Hardcore: potions and poisons have a row of ten under the pouch, one to a box, and arrows and bolts a row of ten kinds,
up to a hundred of each. They go in without asking until the row is full, and then the box for picking things up asks which to swap
out. In Traditional and Pockets these are parts of the list with a count each. Spare armour has four places: a helmet and gauntlets
at the sides of the belt, boots at the back of it and a chest piece over the lower back. Potions are seen on the front of the belt,
which can be turned off. Each kind of arrow slows you as a quiver does. Without Hardcore nothing changes. Not yet tried in game.

0.1.59: a chest piece, boots or gauntlets on the belt are measured from their own model, so that each hangs straight down with its flat
side against the hip, and chest pieces and boots are shown a little smaller. Before, all three stuck out at one fixed angle. Four
sliders in the MCM: out from body, height, lean and size. Not yet tried in game.

0.1.58: without Hardcore, putting away a weapon when every place for it on your body is taken sends the one in its spot back to your
inventory, and says so. Not yet tried in game.

0.1.57: dropping what is in your hands froze the game. A report taken while it was stuck showed one of the game's own threads going
round for ever in an actor's update. It puts back in your hands what was there before a two-handed weapon, and the weapon was being
taken away in the same moment, with the game paused. Now the inventory closes, the game unequips it in its own time, and it falls once
the hand is free. The same goes for one dropped to make way for another. With weapons put away the inventory says Equipped, sheathed.
Not yet tried in game.

0.1.56: in Hardcore what you wear, stow and hold slows you down. Each thing counts by its size, 1 to 3, and the first ten points are
free: a full set of armour, a sword and a shield. Each point after that costs 2% of your speed at 100 stamina, 1.3% at 200 and 1% at
300. It is said once, the first time, and after that is only in the box for picking things up and under Worn and readied. This is on
top of the little the game itself takes off for the weight of what you have on. Taken off before each save, so that a save never has
it in it. A slider in the MCM sets how strong it is. Not yet tried in game.

0.1.55: the place on the belt holds one piece of armour of any kind: a helmet, chest piece, boots or gauntlets. In Hardcore armour you
change goes there if it is empty, and is dropped if not. Three sliders in the MCM set how all but a helmet sit. Not yet tried in game.

0.1.53: simpler buttons. In the inventory A is Equip or stow, X Drop, Y Favourite; in Worn and readied A is Equip or Unequip, X Move or
drop, Y Favourite. Where there is more than one thing it could mean, a short list comes up beside the slots. Dropping a drawn weapon
and closing the inventory at once stopped the game: the character's model had just been rebuilt under it. The model is now left alone
while weapons are out, and the inventory waits for a rebuilt one to settle before it closes. Picking things up in Hardcore was seen
working in game.

0.1.51: nothing sits outside the pouch in Packed. Keys, quest things and whatever else takes no room, and armour or weapons with no
place yet, are in the same grid, in rows under the pouch's own sixty squares and not counted in them. Not yet tried in game.

0.1.50: a helmet can hang on the belt, in a place of its own beside the hips, and is seen there with Immersive Equipment Displays.
In Hardcore a helmet you change goes there if it is empty, and is dropped if not. Not yet tried in game.

0.1.49: what you picked up in Hardcore vanished, whichever place was chosen. The game was asked to pick up none of it, and did: the
thing left the ground and nothing was got. The number is now given, and if a thing still leaves the ground without arriving it is
handed over. In Hardcore a weapon with no free slot is drawn as you take it and can't be put away. Stow is in the inventory for any
weapon whenever Immersive Equipment Displays is installed, in every style. Not yet tried in game.

0.1.48: Hardcore's rules written again. What is in your hands takes no slot. Picking up a weapon offers to equip it, which stows what
you held or drops it if no slot fits, or to stow it, which moves what was there to the next slot that fits or drops it if there is
none. If every choice would drop something it can't be picked up, and says so. A weapon can't be taken out of your hands with no
slot free. Nothing is dropped for sheathing any more. In Worn and readied a thing in a slot can be equipped, moved or dropped. The
rules were run through 400,000 made-up situations with nothing lost. Not yet tried in game.

0.1.47: in Hardcore, picking a place that dropped something put the old thing down but left the new one on the ground, as the log of
a play-test showed. The new one is now picked up first, and nothing is dropped if it can't be. Not yet tried in game.

0.1.46: message boxes. Anything that asks you to press OK or choose something is drawn by EmberUI: buttons in a row, or a list if there
are many or they are long. The button that brought a box up cannot also answer it. B closes a box that only says OK, and does
nothing where there is a choice to make. The game's own box is shown on the main menu, and whenever a box is not laid out as
expected. "EmberUI message boxes" in the MCM, under Dialogue, turns it off. Not yet tried in game.

0.1.45: with Immersive Equipment Displays installed, what is in each slot is seen on your body, on the side the inventory says. IED
on its own only shows favourites. "Show slots on your body" in the MCM turns it off.
Without Hardcore everything you pick up goes to the inventory, and a slot holds only what you put there with Place. With Hardcore,
weapons and armour always ask where they go, from the ground, containers and merchants alike; Take all leaves them. Pickpocketing
still finds a place for them by itself.
Worn and readied has Unequip and Move. Move lights up only the places that suit the thing, in red if it would unequip or drop
something, and says what before you agree. The slots are kept in your save.
In conversation your gold is shown by Choose and Leave when a choice has a price. Not yet tried in game.

0.1.44: the Test page came up empty in the game, probably because Skyrim keeps one spelling of a common word like "Test" and the
menu then found no page of that exact name. It is now called "Spawn and test", and has a box each for a weapon for every slot,
extra weapons, leather armour, steel armour, a chest and an owned ring. EmberUI no longer fills TrueHUD's log. The character
beside the inventory was seen working in game.

0.1.43: a Test page in the MCM. Tick what you want and close the menu, and it is put on the ground in front of you: a weapon for
every place on the body with a few more of each kind, sets of leather and steel armour, a chest of supplies, and a ring that
belongs to somebody else. Gold and lockpicks go straight to you. Clear up takes back what was not picked up. Not yet tried in game.

0.1.42: your own character stands beside the inventory, in what they are wearing. The camera moves round to face them, a soft
light is put beside it, anything in the way is hidden, and all of it goes back when the inventory closes. The right stick or
dragging turns them; the stick up and down or the wheel brings them nearer. Not shown on a horse, sitting, swimming or down.
"Your character" and "Light on your character" are in the MCM under Inventory. When a merchant's list is read from the game,
being on it now counts as a yes, so perks that let you sell more are followed. Trading, IED and prices were seen working in
the game's log; the character has not been tried in game.

0.1.41: Hardcore asks where things go. Look at a weapon, shield, torch, arrows or a piece of armour lying about and a list in the
manner of quick loot shows only what is possible: stow in a slot that is free, stow in a taken one and drop what hangs there,
hold it, or wear it. What would be dropped or put away is named beforehand. In a container Take puts a thing in a free place
as before, and the same list opens only when there is none; Take all leaves what has nowhere to go. A full pouch says so and
picking up is stopped. Things now go back to the slot they came from, instead of the first one free. Out of combat only, as
with quick loot; quest things are left to the game. Not yet tried in game.

0.1.40: trading. EmberUI's own screen opens for merchants, with their wares, your inventory and what you wear side by side, in
whichever inventory style you use. Prices, and what each merchant will buy, are read from the game's own menu as it opens
behind ours, or worked out by the game's rules if that can't be read; the log compares the two. A asks how many when there is
more than one, X trades one. It warns before selling what you wear, have readied or made a favourite, and when a merchant
hasn't the gold to pay for it all. Things they won't buy are faded and say why. "Trading" in the MCM turns it off.
A conversation behind one of these screens now waits, unseen, and hears none of the buttons. Not yet tried in game.

0.1.39: set to Dynamic, hunger, sleep and cold show only for a few seconds, when one of them moves to another stage. The one that
moved pulses and shows its name, and no room is kept for them in between. Pressing the favourites button with no favourites,
which opens nothing in the game, now says how to add one. The log notes how favourites opened. Not yet tried in game.

0.1.38: works beside SkyHUD and HUDs built on it, such as Oathvein UI. They wrap or rename the item name, activation prompt,
weight and value, enchantment charge, shout and clock, so those showed behind EmberUI's own. TrueHUD's player bars, shout and
recent loot are hidden too, each with the EmberUI part that does the same job; its boss bars and the bars over enemies stay.
The log lists any part of the game's HUD that EmberUI does not know. Not yet tried in game.

0.1.37: hunger, sleep and cold on the HUD while Survival Mode is on, under carry weight and gold. Each ring empties as things
get worse and turns from green to yellow, amber and red; the game's own name for the stage appears once it holds you back.
"Hunger, sleep and cold" under HUD parts in the MCM shows or hides them. They follow Survival Mode's own values, so Survival
Mode Improved should work too. Quest panels shown one after another now wait for conversations and menus to end, say how many
there are, and are no longer lost when the HUD is refreshed. Not yet tried in game.

0.1.36: from the third play test. LT and RT (Q in a container, X in the inventory) move between panels: the container, the
inventory, and what is worn and readied. LB and RB change category, or go from one group of slots to the next among the worn.
On the inventory screen A now takes something in the right hand and LS in the left. What is worn or readied is no longer listed
in the inventory as well. The D-pad reaches everything in Pockets and Packed. The pack has a tile for everything, keys and
lockpicks included, so "Also carried" is gone; only a Hardcore pouch still lists what is outside it. A red hand marks stolen
things. Spells and shouts have pictures again, larger and given longer to fill out. What food does for hunger in Survival Mode
is shown with an icon, and only while that mode is on. Not yet tried in game.

0.1.35: from the second play test. In the inventory and in containers, View (RS or V) shows the details of what is picked out
in a box beside it: damage or armour against what you have on, speed, reach, critical damage, stagger, charge, what its
enchantment does and which plugin it is from. The card at the bottom right is gone from both. LB and RB (Z and C) go on past
the last category into Worn and readied, where the D-pad or arrows move among the slots. The Corner HUD's bars are solid
shapes with a smooth change of colour, and have no numbers. "Weapon and spell names" sits under HUD style in the MCM; hidden,
the Classic HUD shows only the pictures, with no circle. Long things lie from corner to corner in their pictures, and spells
and shouts keep line icons, in the colour of their element. Pictures from earlier versions are made again once. The game's own
subtitles no longer show behind these screens.

0.1.34: made item pictures in the game for the first time, from the menu that pauses it. The Corner HUD's bars had no colour in the game, so they are drawn in pieces of plain colour instead. Line icons in
the circles are larger.

0.1.33: the first play test of 0.1.32 made no item pictures: each model loaded, but nothing was found where the drawing was
looked for. Every surface the game may draw on is now watched, and if all stay blank a second way of drawing is tried. The
log names the way and the surface that worked. A bar at the bottom right shows how far along the pictures are. Placing the
HUD on screen opened as meant, with the menu closing itself. In Hardcore, a weapon you have put away now shows where it
hangs on the body and not in the hand. Not yet tried in game.

0.1.32: place the HUD on screen. Screen layout in the MCM has a switch that closes the menu, freezes the game and lets you
move the real HUD about on a grid of five rows and five columns. W A S D, the arrows or the D-pad move a part; up and down
swap its order with its neighbours before it leaves them. Q and E (LB and RB) choose a part, F (X) swaps the way it faces,
R (Y) puts everything back, Enter (A) saves and Esc (B) cancels. The mouse can pick and drag. The Classic and Corner styles
each keep an arrangement of their own. On the right of the screen, parts now face right to left unless told otherwise.
Not yet tried in game.

0.1.31: item pictures. Things are shown as pictures taken from their own 3D models, modded ones included, in the
inventory, magic, container and favourites screens, the wheel, quick loot and the hands and ammunition on the HUD.
Each is made once, behind EmberUI's inventory, magic, container or favourites list screen, as the game only draws items
while it is paused, and kept in SKSE/Plugins/EmberUI/Pictures (Overwrite in Mod Organizer 2). Until then line icons show.
An item whose model crashes the game is left out from the next start (pictures-to-skip.txt).
Settings to turn them off or make them again. The log describes the first 12. Not yet tried in game.

Inventory styles: Traditional (the list), Pockets (a box for each thing, as in Morrowind) and Packed (things take up their
real size). These are only how things look: weight is all that limits you, as in the game, and Packed grows to hold
everything. Hardcore carry capacity is a switch of its own that works with any of them, and the only thing that sets
things down. These replace the Carrying setting, so choose again if you had Grid or Hardcore on. Containers follow the
style; magic and favourites stay as lists. Among boxes the arrows move every way, and Z and C change category.

HUD style, a menu under HUD parts: Classic, or Corner. In Corner the hands, shout and arrows are pictures in circles at the
top left, the right hand above and the left below, with health, magicka and stamina curved round them. The one with the
largest maximum is outside. Not yet tried in game.

In Classic, hands on the HUD can be pictures only: each in a circle, the left a little above the right, with an enchantment's charge
round the outer half. Orange means nearly empty, a green ring a poisoned blade. Not yet tried in game.

0.1.30: Grid and Hardcore now reach the inventory: the screen, the pickup limit and moving tiles all read the mode as
Normal before. Not yet tried in game.

0.1.29: the inventory page reports to the log what it drew, to find why Grid shows no change in game.

0.1.28: the HUD hides at crafting stations; the log records the carrying mode. Grid and Hardcore showed no change in
play, cause not yet known.

0.1.27: owned containers open the EmberUI screen too (taking is theft, no Take all), so does pickpocketing (the game's own odds and rolls), and
looting shows the worn slots in their own column. Not yet tried in game.

0.1.26: the row of buttons under the list is gone, and the keys along the bottom can be clicked instead; the favourites
ring is quicker to appear; the log says why the magic or container screen was left to the game. Not yet tried in game.

0.1.25: settings split into sections, each its own page, and a size setting for quick loot. Not yet tried in game.

0.1.24: from the first play test of 0.1.17. Books can be read (spell tomes are learned); the pointer is moved off
screen while a controller is in use; the inventory no longer flashes up as the game starts; the View box is solid.
Not yet tried in game.

0.1.23: the middle of the favourites wheel shows the highlighted thing's icon, what it does and its magicka cost,
ringed by its element's effect. A pair gets half a ring for each hand, and its damage added up where both land the
same way. Figures are base effect strengths (weapon damage includes your skill); perks and resistances are not
counted in spell and enchantment figures. The 3D model is now off by default. Not yet tried in game.

0.1.22: favourites as a list as well as the wheel, and pairs. Switch with V or a right stick click; choose which
opens in the menu (D, or a left stick click) or the MCM. In the list a click takes a thing in the right hand and a
right click in the left, as in the game. Set pair (P, or X on a controller) saves both hands as one favourite, shown
in the list and as a segment of the wheel. A pair is kept with the save and stays until you remove it, even if you
unfavourite or lose what is in it. Not yet tried in game.

Looting shows the container and your own side together. In Grid and Hardcore, what you have no room for stays in the
container.

0.1.20: Grid and Hardcore carrying, chosen under Carrying in the settings (off by default). Not yet tried in game.
Keep a spare save before turning either on: they set things down on the ground. In Grid only what fits the 12 by 13
pack stays with you. In Hardcore weapons and armour are worn, hung in a stow slot or held, small things go in a 12 by
5 pouch, and a held weapon with nowhere to hang drops when you put it away. Only things that arrive or come off are
affected; what you already carry is left alone. Quest items take no room. Things a quest or script hands you follow
the same rules, including gear handed back after jail or a quest that took it. Nothing is set
down while you are a werewolf or vampire lord, or when the game strips you and puts nothing else in your hands.

0.1.18: own screens for magic and for containers and followers (stealing and pickpocketing stay with the game), with
settings for each; value per weight column. Not yet tried in game.

0.1.17: EmberUI's own inventory screen in place of the game's Items menu (a setting turns this off), with keyboard,
mouse and controller, and a Worn and readied panel in Classic or IED layout. No magic, barter, containers, crafting or
grid yet. Not yet compiled or tried in game.

0.1.16: lettering shipped as TrueType; the size setting covers conversation choices; the game's HUD is hidden every frame. Not yet tried in game.

0.1.15: subtitle size setting; lettering written as plain rules; subtitle reading logged. Not yet tried in game.

0.1.14: EmberUI draws all subtitles (the game's subtitle options still decide whether they show), with a choice of 11
letterings for conversations and subtitles, and separate positions for background and conversation lines, including
above the speaker. Lettering covers Latin characters; others fall back to the standard face. Not yet tried in game.

0.1.13: EmberUI's own dialogue screen, with the choices sliding out from the right or left (MCM). The game's menu
still takes the input. Without it: the barter tag (the game does not say which choice trades). Not yet tried in game.

0.1.12: the model is now drawn from a small menu of its own, and the large icon stays in the middle until the
game is seen to draw a model. In 0.1.11 the draw call changed no pixels. Not yet tried in game.

0.1.11: another attempt at the 3D model, which did not show in 0.1.10, with drawing checks written to the log.
Not yet tried in game.

0.1.10: the 3D model should now draw (the menu is marked for custom rendering; 0.1.9 showed none), and d-pad down
opens the game's own list in place of Y. Not yet tried in game.

0.1.9: the wheel holds up to 24 favourites on one page, names round the edge, SkyUI's icons (read from your
install) and a 3D model of the highlighted thing. Not yet tried in game.

0.1.8 adds the favourites wheel. It uses the game's favourites controls (read from its control map), runs the
world at 25% speed while open (adjustable, 0 pauses), and Y / F opens the game's own list for quick keys and
SkyUI groups. Also: a switch to keep enemies off the compass, and elemental effect names now stay white.
Not yet tried in game.

0.1.7 adds Quick Loot: the contents of a container or body beside the crosshair (A / E take, X / F search,
Y / R take all; d-pad, arrows or mouse wheel to choose). It is hidden in combat, and has no Take all for owned
containers. Not yet tried in game.
0.1.6 hides the quest panel for quests never started (a switch, on by default), adds a switch for the enemy level and
makes weapon, spell and ammo names white under their effects. It also adds EmberUI's own sneak eye in place of the
game's. Not yet tried in game.
0.1.5 adds a detailed quest progress panel, compass names, distances, height arrows, objectives and
undiscovered marker options, changes what Dynamic does for weapons and the clock, and adds elemental effects on weapon, spell and ammo names and on the bars when you are hit, with MCM
switches (default: realistic, dynamic).
Sun and chaos effects are recognised by their English names; in other languages they use another effect.
0.1.3 fixes MCM choices being ignored (Always on, Always off and positions). A new Show everything switch
sets all parts at once and starts on Always on. Not yet tried in game.

In this version: health, magicka, stamina, level and experience, carry weight and gold, clock with
date and moon, location, compass with markers, crosshair, activation prompt with theft warning,
enemy health, weapons and spells in each hand with enchantment charge, arrows, shout or power, and
notifications (messages, quest updates, skill increases and level ups). Everything is Always on to start with;
the MCM can set all parts, or each one, to Dynamic, Always on or Always off.
The MCM's Layout page moves each part to one of eight positions and sets the stacking order. The
stat bars move together. The crosshair and activation prompt stay in the centre.

The bars show a pale refill track, with any part blocked by disease or Survival Mode hatched at the
right. Carry weight fills a pack, and gold drops coins into a purse. The shout's name fills with
colour as it recharges and glows when ready, coloured by the kind of shout.
Trying a spell without enough magicka flashes that bar and marks how much the spell needs.

Planned next: quest tracker, followers, effects, stealth, favourites wheel,
quick loot, dialogue, item info, boss and floating bars, recent loot, potion count.

## To build: Hardcore carry capacity

**Say so whenever something is dropped automatically.** Every automatic drop needs a notification that names the item.
There is only a plain "Set down: ..." line in the notification feed now, untested in game, and it does not show if
notifications are turned off.

## Needs

SKSE, Address Library, PrismaUI 1.5.1, Media Keys Fix SKSE, SkyUI and MCM Helper.

## Known limits in 0.1.2

- Compass quest markers show only for targets in your current cell or worldspace.
- The moon phase is worked out from the number of days passed.
- While in dialogue or a pausing menu, EmberUI hides and the game's HUD shows as usual.
- The game's own HUD parts are hidden by name. Turn off other HUD mods.
- Hiding the game's compass also hides its Survival Mode temperature dial. EmberUI shows how cold
  you are, not how cold the place is.
- Shout colours are EmberUI's own grouping, matched on English names. Others show gold.
- The game's quest and skill animations are hidden, including the dragon word of power lettering.

## Release

Push to `main` to build. Push a tag such as `v0.1.0` to get a draft release with the zip.
`tools/make_esp.py` regenerates `mod/EmberUI.esp`.

## Credits

How to use the game's item stage without crashing it, where a model falls on the screen, drawing over black and white
and brightening dark pictures were learned from Grid Inventory by skypia0147 (GPL-3.0 with a modding exception), itself
after Modex by patchulidev, and Elerium UI by AlhimikPh (GPL-3.0). The rules for prices and what merchants take follow both.

The character beside the inventory is Elerium UI's character view, whose camera placement and body framing come from Show Player In
Inventory and FLICK (FUCK) by ItzIvy and Fuzzlesz (GPL-3.0).

## Licence

GPL-3.0 with the CommonLibSSE modding exception (see LICENSE and LICENSE-EXCEPTIONS.md).
Font licences are in `licenses/`.
