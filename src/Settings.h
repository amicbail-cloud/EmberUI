#pragma once

#include <array>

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
	int inventory{ 1 };          // EmberUI's inventory in place of the game's Items menu
	int inventoryStyle{ 0 };     // how carried things are shown: 0 Traditional (a list), 1 Pockets (a box each), 2 Packed (boxes by size)
	int hardcore{ 0 };           // Hardcore carry capacity, with any style. Without it only weight counts, as in the game
	int hudStyle{ 0 };           // 0 Classic, 1 Corner: hands, shout and arrows top left with the bars curved round them
	int handsStyle{ 0 };         // the hands on the HUD: 0 names and pictures, 1 pictures only, in circles
	int itemPictures{ 1 };       // pictures made from each thing's own 3D model, in place of line icons
	int magicMenu{ 1 };          // EmberUI's magic screen in place of the game's
	int containerMenu{ 1 };      // and for looting and followers; stealing stays with the game
	int inventorySlots{ 0 };     // Worn and readied layout: 0 Classic, 1 IED
	int quickLoot{ 1 };          // container and body contents beside the crosshair
	int lootScale{ 100 };        // and its size, percent
	int favWheel{ 1 };           // the favourites wheel in place of the game's list
	int favView{ 0 };            // favourites open as: 0 wheel, 1 list
	int favSpeed{ 25 };          // game speed percent while the wheel is up; 0 pauses as the game does
	int favModel{ 0 };           // a 3D model in place of the details in the middle of the wheel
	int favModelSize{ 100 };     // percent of the inventory's size
	int favModelHeight{ 0 };     // up or down from the middle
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

	// Where each movable part sits. Zones: 0 top left, 1 top centre, 2 top right, 3 left centre,
	// 4 right centre, 5 bottom left, 6 bottom centre, 7 bottom right. Lower order is higher up.
	struct Place
	{
		const char* key;   // name the view uses
		const char* name;  // name in the ini keys
		int         zone;
		int         order;
	};
	std::array<Place, 11> places{ { { "clock", "Clock", 0, 1 }, { "compass", "Compass", 1, 1 }, { "enemy", "Enemy", 1, 2 },
		{ "banner", "Banner", 1, 3 }, { "notifications", "Notifications", 2, 1 }, { "location", "Location", 5, 1 },
		{ "level", "Level", 5, 2 }, { "carrygold", "CarryGold", 5, 3 }, { "bars", "Bars", 5, 4 }, { "shout", "Shout", 7, 1 },
		{ "equipment", "Equipment", 7, 2 } } };

	static Settings& Get();
	void             Load();
	void             SetFavView(int a_view);  // chosen in the menu itself, and kept by the MCM
};
