#pragma once

#include <array>
#include <span>

// How each part of the HUD shows. MCM Helper writes the player's choices to Data/MCM/Settings/EmberUI.ini.
struct Settings
{
	enum Mode : int
	{
		kDynamic = 0,  // appears when it matters, then fades
		kOn = 1,
		kOff = 2
	};

	int health{ kOn };
	int magicka{ kOn };
	int stamina{ kOn };
	int level{ kOn };
	int carryGold{ kOn };
	int clock{ kOn };
	int location{ kOn };
	int compass{ kOn };
	int crosshair{ kOn };
	int equipment{ kOn };
	int prompt{ kOn };
	int enemy{ kOn };
	int notifications{ kOn };
	int sneak{ kOn };
	int needs{ kOn };  // hunger, sleep and cold, in Survival Mode
	int stats{ kOn };  // armour, resistances and speed, on the Compact style's card
	int inventory{ 1 };          // EmberUI's inventory in place of the game's Items menu
	int inventoryStyle{ 0 };     // how carried things are shown: 0 Traditional (a list), 1 Pockets (a box each), 2 Packed (boxes by size)
	int hardcore{ 0 };           // Hardcore carry capacity, with any style. Without it only weight counts, as in the game
	int hudStyle{ 0 };           // 0 Classic, 1 Corner: hands, shout and arrows top left with the bars curved round them,
	                             // 2 Compact: bars, level, gold, weight, clock and figures on one card
	int handsStyle{ 0 };         // the hands on the HUD: 0 names and pictures, 1 pictures only, in circles
	int itemPictures{ 1 };       // pictures made from each thing's own 3D model, in place of line icons
	int magicMenu{ 1 };          // EmberUI's magic screen in place of the game's
	int tests{ 0 };              // what was ticked on the Test page
	int tradeMenu{ 1 };
	int character{ 1 };          // your character beside the inventory
	int characterLight{ 2 };     // a light on them: 0 off, 1 only in the dark, 2 always
	int containerMenu{ 1 };      // and for looting and followers; stealing stays with the game
	int inventorySlots{ 0 };     // Worn and readied layout: 0 Classic, 1 IED
	int slowdown{ 100 };         // Hardcore: how strongly what you wear and carry slows you, percent. 0 is not at all
	int bottles{ 1 };            // Hardcore: the potions you have are seen on your belt
	int bottleTop{ 7 };          // how high their tops are,
	int bottleSize{ 100 };       // and their size, percent of a quarter of their real size
	int beltGap{ 11 };           // where armour on the belt hangs: how far out its back is,
	int beltTop{ 4 };            // how high its top is,
	int beltLean{ 0 };           // how far it leans to one side,
	int beltSize{ 100 };         // and how big it is shown, percent of what suits it
	int slotsOnBody{ 1 };        // with IED, what hangs in the slots is seen on the player
	int quickLoot{ 1 };          // container and body contents beside the crosshair
	int lootScale{ 100 };        // and its size, percent
	int favWheel{ 1 };           // the favourites wheel in place of the game's list
	int favView{ 0 };            // favourites open as: 0 wheel, 1 list
	int favSpeed{ 25 };          // game speed percent while the wheel is up; 0 pauses as the game does
	int favModel{ 0 };           // a 3D model in place of the details in the middle of the wheel
	int favModelSize{ 100 };     // percent of the inventory's size
	int favModelHeight{ 0 };     // up or down from the middle
	int messageBoxes{ 1 };       // EmberUI's message boxes in place of the game's
	int dialogue{ 1 };           // EmberUI's conversation screen in place of the game's
	int dialogueSide{ 0 };       // 0 right, 1 left
	int dialogueName{ 1 };       // the speaker's name above the choices
	int subtitles{ 1 };          // EmberUI's subtitles in place of the game's
	int subtitleMode{ kOn };     // the same switch in the form the HUD hiding reads
	int font{ 0 };               // conversation and subtitle lettering
	int subtitleSize{ 100 };     // percent
	int subtitlePlace{ 6 };      // lines spoken around you: a zone, or above the speaker
	int talkPlace{ 6 };          // lines in a conversation: a zone, or above the speaker
	int compassEnemies{ 1 };     // enemies on the compass in combat
	int questStyle{ 0 };         // quest progress: 0 detailed panel, 1 simple notice
	int questStarted{ 1 };       // 1: no panel for quests you never started
	int enemyLevel{ 1 };         // level beside the enemy health bar
	int compassDetails{ 1 };     // name and distance of the marker you face
	int compassHeight{ 1 };      // arrow for targets well above or below
	int compassQuest{ 1 };       // objectives when you face a quest marker
	int units{ 0 };              // 0 metres, 1 feet
	int undiscovered{ 0 };       // 0 question marks, 1 shown, 2 hidden
	int fxStyle{ 1 };            // elemental effects: 0 none, 1 realistic
	int fxWeapons{ kDynamic };   // on weapon, spell and ammo names
	int fxBars{ kDynamic };      // on the bars when something hits you: kDynamic or kOff
	static constexpr int kAboveSpeaker = 8;
	static constexpr int kFonts = 11;
	int calmDelay{ 5 };  // seconds a Dynamic part stays after it last mattered

	// Where each movable part sits: one of 25 positions, five across and five down. 0 to 7 are the eight there were at
	// first (top left, top centre, top right, left centre, right centre, bottom left, bottom centre, bottom right); the
	// view's POS table has them all. Lower order is higher up. Face: 0 by position, 1 left to right, 2 right to left.
	struct Place
	{
		const char* key;   // name the view uses
		const char* name;  // name in the ini keys
		int         zone;
		int         order;
		int         face{ 0 };
	};
	static constexpr int kZones = 25;
	static constexpr int kFar = 3000;  // further than any screen
	std::array<Place, 11> places{ { { "clock", "Clock", 0, 1 }, { "compass", "Compass", 1, 1 }, { "enemy", "Enemy", 1, 2 },
		{ "banner", "Banner", 1, 3 }, { "notifications", "Notifications", 2, 1 }, { "location", "Location", 5, 1 },
		{ "level", "Level", 5, 2 }, { "carrygold", "CarryGold", 5, 3 }, { "bars", "Bars", 5, 4 }, { "shout", "Shout", 7, 1 },
		{ "equipment", "Equipment", 7, 2 } } };
	// The Corner style keeps an arrangement of its own.
	std::array<Place, 9> cornerPlaces{ { { "corner", "CornerHands", 0, 1 }, { "clock", "CornerClock", 2, 1 },
		{ "compass", "CornerCompass", 1, 1 }, { "enemy", "CornerEnemy", 1, 2 }, { "banner", "CornerBanner", 1, 3 },
		{ "notifications", "CornerNotifications", 2, 2 }, { "location", "CornerLocation", 5, 1 },
		{ "level", "CornerLevel", 5, 2 }, { "carrygold", "CornerCarryGold", 5, 3 } } };
	// And so does Compact.
	std::array<Place, 8> compactPlaces{ { { "card", "CompactCard", 5, 2 }, { "compass", "CompactCompass", 1, 1 }, { "enemy", "CompactEnemy", 1, 2 },
		{ "banner", "CompactBanner", 1, 3 }, { "notifications", "CompactNotifications", 2, 1 }, { "location", "CompactLocation", 5, 1 },
		{ "shout", "CompactShout", 7, 1 }, { "equipment", "CompactEquipment", 7, 2 } } };

	// The Compact style's card holds rows, and the rows hold parts.
	struct CardRow
	{
		const char* key;   // name the view uses
		const char* name;  // name in the ini keys
		int         wake;  // when a part of it changes, what shows: 0 that part, 1 the row, 2 the whole card
		int         show{ 0 };  // 0 as the card, or 1 to 3: dynamic, on, off
		int         x{ 0 }, y{ 0 };  // how far it has been moved from its own place
	};
	struct CardPart
	{
		const char*   key;
		const char*   name;
		int           row;    // in cardRows, or -1 for none
		int Settings::*usual;  // the switch on the HUD parts page that it follows when nothing closer says otherwise
		int           show{ 0 };  // 0 as its row, or 1 to 3
		int           x{ 0 }, y{ 0 };
	};
	int cardShow{ 0 };  // the whole card: 0 as the HUD parts page says, or 1 to 3
	std::array<CardRow, 4> cardRows{ { { "top", "Top", 0 }, { "bars", "Bars", 0 }, { "needs", "Needs", 1 }, { "figures", "Figures", 1 } } };
	std::array<CardPart, 17> cardParts{ { { "progress", "Progress", 0, &Settings::level },
		{ "gold", "Gold", 0, &Settings::carryGold },
		{ "load", "Load", 0, &Settings::carryGold },
		{ "diamond", "Diamond", 1, &Settings::level },
		{ "health", "Health", 1, &Settings::health },
		{ "magicka", "Magicka", 1, &Settings::magicka },
		{ "stamina", "Stamina", 1, &Settings::stamina },
		{ "food", "Food", 2, &Settings::needs },
		{ "warmth", "Warmth", 2, &Settings::needs },
		{ "rest", "Rest", 2, &Settings::needs },
		{ "time", "Time", -1, &Settings::clock },
		{ "armour", "Armour", 3, &Settings::stats },
		{ "fire", "Fire", 3, &Settings::stats },
		{ "frost", "Frost", 3, &Settings::stats },
		{ "shock", "Shock", 3, &Settings::stats },
		{ "poison", "Poison", 3, &Settings::stats },
		{ "speed", "Speed", 3, &Settings::stats } } };
	int         ModeOf(const CardPart& a_part) const;
	std::string Card() const;  // "parts":{..} for the view
	bool placeHud{ false };  // the MCM's button for moving them about on screen

	struct Chosen
	{
		std::string key;
		int         zone, order, face;
	};
	struct Moved
	{
		std::string key;
		int         x, y;
	};

	std::span<Place>       Places() { return hudStyle == 1 ? std::span<Place>(cornerPlaces) : hudStyle == 2 ? std::span<Place>(compactPlaces) : std::span<Place>(places); }
	std::span<const Place> Places() const { return hudStyle == 1 ? std::span<const Place>(cornerPlaces) : hudStyle == 2 ? std::span<const Place>(compactPlaces) : std::span<const Place>(places); }
	void                   SetPlaces(const std::vector<Chosen>& a_chosen, const std::vector<Moved>& a_moved);  // for the HUD style in use, and kept by the MCM
	void                   TestsDone();
	void                   PlaceDone();                                     // turns the MCM's button off again
	static bool            PlaceWanted();                                   // that button is on in the file at this moment

	static Settings& Get();
	void             Load();
	void             SetFavView(int a_view);  // chosen in the menu itself, and kept by the MCM
};
