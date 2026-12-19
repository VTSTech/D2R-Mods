// The market panel layout JSON, generated at load (cell tiles, dropdown
// states). Kept in its own header so the test harness can build and
// validate the exact same bytes the plugin registers.
//
// v0.9.8 (VTSTech spec: "space things out, use the top left"): one
// top-left-anchored 1150x1100 panel on a single full-panel NineTile
// backdrop (AdvancedCharacterSheet_Cell -- NineTile honours the rect; the
// ornate Modal_BG_XL cannot stretch and ButtonWidget sprites always render
// at NATURAL size, rect width/height is position-only -- measured from
// field screenshots at UI scale 0.5).
//   LEFT column x24: escrow grid (2x5 cells of $ItemCellSize 98), then the
//     create controls (label, currency, quantity). The List / Buy
//     buttons sit at the bottom left inner corner of the art.
//   RIGHT column x280: market rows -- a natural-size loot-filter checkbox
//     (ToggleButtonWidget, onClickMessage in the JSON, the loot-filter
//     rule-list pattern) + text. Empty rows' checkboxes are hidden at
//     runtime (setWidgetVisible).
// Escrow cells use PANEL\AdvancedCharacterSheet\AdvancedCharacterSheet_Cell
// at 98x98 -- the game's actual empty-inventory-cell art, which is the look
// VTSTech asked for ("empty inventory style slots"). The full-panel BACKDROP
// switched to the InputSlot texture so the Cell-texture slots stay visible
// against it (Cell-on-Cell was v0.9.7's invisibility bug).
#pragma once
#include <cstdio>
#include <string>

struct CurrencyChoice {
	const char* display;
	const char* unit;
};

// Mirrors the server rate table (codes verified from items tables); the
// server still validates every unit against its own rate table.
static constexpr CurrencyChoice kCurrencyChoices[] = {
	{ "Gold", "gold" },
	{ "El (r01)", "r01" }, { "Eld (r02)", "r02" }, { "Tir (r03)", "r03" },
	{ "Nef (r04)", "r04" }, { "Eth (r05)", "r05" }, { "Ith (r06)", "r06" },
	{ "Tal (r07)", "r07" }, { "Ral (r08)", "r08" }, { "Ort (r09)", "r09" },
	{ "Thul (r10)", "r10" }, { "Amn (r11)", "r11" }, { "Shael (r12)", "r12" },
	{ "Sol (r13)", "r13" }, { "Dol (r14)", "r14" }, { "Hel (r15)", "r15" },
	{ "Io (r16)", "r16" }, { "Lum (r17)", "r17" }, { "Ko (r18)", "r18" },
	{ "Fal (r19)", "r19" }, { "Lem (r20)", "r20" }, { "Pul (r21)", "r21" },
	{ "Um (r22)", "r22" }, { "Mal (r23)", "r23" }, { "Ist (r24)", "r24" },
	{ "Gul (r25)", "r25" }, { "Vex (r26)", "r26" }, { "Ohm (r27)", "r27" },
	{ "Lo (r28)", "r28" }, { "Sur (r29)", "r29" }, { "Ber (r30)", "r30" },
	{ "Jah (r31)", "r31" }, { "Cham (r32)", "r32" }, { "Zod (r33)", "r33" },
	{ "Perfect Amethyst", "gpv" }, { "Perfect Sapphire", "gpb" },
	{ "Perfect Emerald", "gpg" }, { "Perfect Ruby", "gpr" },
	{ "Perfect Diamond", "gpw" }, { "Perfect Topaz", "gpy" },
	{ "Perfect Skull", "skz" },
	// Lesser gem tiers (codes verified from excel/gems.txt) -- chipped gems
	// have cube uses, so people price in them.
	{ "Chipped Amethyst", "gcv" }, { "Chipped Sapphire", "gcb" },
	{ "Chipped Emerald", "gcg" }, { "Chipped Ruby", "gcr" },
	{ "Chipped Diamond", "gcw" }, { "Chipped Topaz", "gcy" },
	{ "Chipped Skull", "skc" },
	{ "Flawed Amethyst", "gfv" }, { "Flawed Sapphire", "gfb" },
	{ "Flawed Emerald", "gfg" }, { "Flawed Ruby", "gfr" },
	{ "Flawed Diamond", "gfw" }, { "Flawed Topaz", "gfy" },
	{ "Flawed Skull", "skf" },
	{ "Amethyst", "gsv" }, { "Sapphire", "gsb" }, { "Emerald", "gsg" },
	{ "Ruby", "gsr" }, { "Diamond", "gsw" }, { "Topaz", "gsy" },
	{ "Skull", "sku" },
	{ "Flawless Amethyst", "gzv" }, { "Flawless Sapphire", "glb" },
	{ "Flawless Emerald", "glg" }, { "Flawless Ruby", "glr" },
	{ "Flawless Diamond", "glw" }, { "Flawless Topaz", "gly" },
	{ "Flawless Skull", "skl" },
};
static constexpr int kCurrencyChoiceCount = static_cast<int>(sizeof(kCurrencyChoices) / sizeof(kCurrencyChoices[0]));
static constexpr long long kQuantityChoices[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40 };
static constexpr int kQuantityChoiceCount = static_cast<int>(sizeof(kQuantityChoices) / sizeof(kQuantityChoices[0]));
static constexpr long long kGoldQuantities[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40 };
static constexpr int kGoldQuantityCount = static_cast<int>(sizeof(kGoldQuantities) / sizeof(kGoldQuantities[0]));

inline std::string g_panelLayout;

inline void BuildPanelLayout() {
	// Segment 1: root, backdrop, header, status, create label, the two
	// dropdowns. The List + Buy buttons are at the bottom left inner
	// corner of the art. Ends after the pagination +/- buttons; the
	// generated
	// cells, market rows and the escrow grid are appended below. Every
	// raw-string segment below is properly terminated -- an unterminated
	// segment once swallowed the C++ row loop into the JSON (byte-5281 bug).
	g_panelLayout = R"json({
	"type": "Panel", "name": "auction-house/MarketPanel",
	"fields": {
		"rect": { "x": 240, "y": 185, "width": 1500, "height": 1500 },
		"anchor": { "x": 0.0, "y": 0.0 },
		"priority": 8500
	},
	"children": [
		{
			"type": "ClickCatcherWidget", "name": "ClickCatcher",
			"fields": { "fitToParent": true }
		},
		{
			"type": "NineTileImageWidget", "name": "Backdrop",
			"fields": {
				"rect": { "x": 0, "y": 25, "width": 1500, "height": 1500 },
				"filename": "PANEL/AdvancedCharacterSheet/AdvancedCharacterSheet_Cell",
				"tileScale": 1.0
			}
		},
		{
			"type": "TextBoxWidget", "name": "Heading",
			"fields": {
				"rect": { "x": 24, "y": 24, "width": 1500, "height": 48 },
				"text": "Auction House",
				"style": {
					"fontColor": "$FontColorGoldYellow",
					"pointSize": "$LargeFontSize",
					"alignment": { "h": "left", "v": "center" }
				}
			}
		},
		{
			"type": "TextBoxWidget", "name": "Status",
			"fields": {
				"rect": { "x": 24, "y": 80, "width": 1500, "height": 48 },
				"text": "syncing...",
				"style": {
					"fontColor": "$FontColorGoldYellow",
					"pointSize": 26,
					"alignment": { "h": "left", "v": "center" }
				}
			}
		},
		{
			"type": "TextBoxWidget", "name": "CreateLabel",
			"fields": {
				"rect": { "x": 24, "y": 800, "width": 620, "height": 26 },
				"text": "CREATE: drag an item into the grid, pick currency + quantity, press Create",
				"style": {
					"fontColor": "$FontColorGoldYellow",
					"pointSize": 26,
					"alignment": { "h": "left", "v": "center" }
				}
			}
		},
		{
			"type": "DropdownListWidget", "name": "CurrencyDropdown",
			"fields": {
				"rect": { "x": 24, "y": 840, "width": 560, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 560, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["Gold", "El (r01)", "Eld (r02)", "Tir (r03)", "Nef (r04)", "Eth (r05)", "Ith (r06)", "Tal (r07)", "Ral (r08)", "Ort (r09)", "Thul (r10)", "Amn (r11)", "Shael (r12)", "Sol (r13)", "Dol (r14)", "Hel (r15)", "Io (r16)", "Lum (r17)", "Ko (r18)", "Fal (r19)", "Lem (r20)", "Pul (r21)", "Um (r22)", "Mal (r23)", "Ist (r24)", "Gul (r25)", "Vex (r26)", "Ohm (r27)", "Lo (r28)", "Sur (r29)", "Ber (r30)", "Jah (r31)", "Cham (r32)", "Zod (r33)", "Perfect Amethyst", "Perfect Sapphire", "Perfect Emerald", "Perfect Ruby", "Perfect Diamond", "Perfect Topaz", "Perfect Skull", "Chipped Amethyst", "Chipped Sapphire", "Chipped Emerald", "Chipped Ruby", "Chipped Diamond", "Chipped Topaz", "Chipped Skull", "Flawed Amethyst", "Flawed Sapphire", "Flawed Emerald", "Flawed Ruby", "Flawed Diamond", "Flawed Topaz", "Flawed Skull", "Amethyst", "Sapphire", "Emerald", "Ruby", "Diamond", "Topaz", "Skull", "Flawless Amethyst", "Flawless Sapphire", "Flawless Emerald", "Flawless Ruby", "Flawless Diamond", "Flawless Topaz", "Flawless Skull", "None"],
				
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "QtyItemsDropdown",
			"fields": {
				"rect": { "x": 24, "y": 940, "width": 560, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 560, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40"],
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "CurrencyDropdown2",
			"fields": {
				"rect": { "x": 450, "y": 840, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["Gold", "El (r01)", "Eld (r02)", "Tir (r03)", "Nef (r04)", "Eth (r05)", "Ith (r06)", "Tal (r07)", "Ral (r08)", "Ort (r09)", "Thul (r10)", "Amn (r11)", "Shael (r12)", "Sol (r13)", "Dol (r14)", "Hel (r15)", "Io (r16)", "Lum (r17)", "Ko (r18)", "Fal (r19)", "Lem (r20)", "Pul (r21)", "Um (r22)", "Mal (r23)", "Ist (r24)", "Gul (r25)", "Vex (r26)", "Ohm (r27)", "Lo (r28)", "Sur (r29)", "Ber (r30)", "Jah (r31)", "Cham (r32)", "Zod (r33)", "Perfect Amethyst", "Perfect Sapphire", "Perfect Emerald", "Perfect Ruby", "Perfect Diamond", "Perfect Topaz", "Perfect Skull", "Chipped Amethyst", "Chipped Sapphire", "Chipped Emerald", "Chipped Ruby", "Chipped Diamond", "Chipped Topaz", "Chipped Skull", "Flawed Amethyst", "Flawed Sapphire", "Flawed Emerald", "Flawed Ruby", "Flawed Diamond", "Flawed Topaz", "Flawed Skull", "Amethyst", "Sapphire", "Emerald", "Ruby", "Diamond", "Topaz", "Skull", "Flawless Amethyst", "Flawless Sapphire", "Flawless Emerald", "Flawless Ruby", "Flawless Diamond", "Flawless Topaz", "Flawless Skull", "None"],
				
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "QtyItemsDropdown2",
			"fields": {
				"rect": { "x": 450, "y": 940, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40"],
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "CurrencyDropdown3",
			"fields": {
				"rect": { "x": 876, "y": 840, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["Gold", "El (r01)", "Eld (r02)", "Tir (r03)", "Nef (r04)", "Eth (r05)", "Ith (r06)", "Tal (r07)", "Ral (r08)", "Ort (r09)", "Thul (r10)", "Amn (r11)", "Shael (r12)", "Sol (r13)", "Dol (r14)", "Hel (r15)", "Io (r16)", "Lum (r17)", "Ko (r18)", "Fal (r19)", "Lem (r20)", "Pul (r21)", "Um (r22)", "Mal (r23)", "Ist (r24)", "Gul (r25)", "Vex (r26)", "Ohm (r27)", "Lo (r28)", "Sur (r29)", "Ber (r30)", "Jah (r31)", "Cham (r32)", "Zod (r33)", "Perfect Amethyst", "Perfect Sapphire", "Perfect Emerald", "Perfect Ruby", "Perfect Diamond", "Perfect Topaz", "Perfect Skull", "Chipped Amethyst", "Chipped Sapphire", "Chipped Emerald", "Chipped Ruby", "Chipped Diamond", "Chipped Topaz", "Chipped Skull", "Flawed Amethyst", "Flawed Sapphire", "Flawed Emerald", "Flawed Ruby", "Flawed Diamond", "Flawed Topaz", "Flawed Skull", "Amethyst", "Sapphire", "Emerald", "Ruby", "Diamond", "Topaz", "Skull", "Flawless Amethyst", "Flawless Sapphire", "Flawless Emerald", "Flawless Ruby", "Flawless Diamond", "Flawless Topaz", "Flawless Skull", "None"],
				
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "QtyItemsDropdown3",
			"fields": {
				"rect": { "x": 876, "y": 940, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40"],
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},		
		{
			"type": "DropdownListWidget", "name": "CurrencyDropdown4",
			"fields": {
				"rect": { "x": 24, "y": 1040, "width": 560, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 560, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["Gold", "El (r01)", "Eld (r02)", "Tir (r03)", "Nef (r04)", "Eth (r05)", "Ith (r06)", "Tal (r07)", "Ral (r08)", "Ort (r09)", "Thul (r10)", "Amn (r11)", "Shael (r12)", "Sol (r13)", "Dol (r14)", "Hel (r15)", "Io (r16)", "Lum (r17)", "Ko (r18)", "Fal (r19)", "Lem (r20)", "Pul (r21)", "Um (r22)", "Mal (r23)", "Ist (r24)", "Gul (r25)", "Vex (r26)", "Ohm (r27)", "Lo (r28)", "Sur (r29)", "Ber (r30)", "Jah (r31)", "Cham (r32)", "Zod (r33)", "Perfect Amethyst", "Perfect Sapphire", "Perfect Emerald", "Perfect Ruby", "Perfect Diamond", "Perfect Topaz", "Perfect Skull", "Chipped Amethyst", "Chipped Sapphire", "Chipped Emerald", "Chipped Ruby", "Chipped Diamond", "Chipped Topaz", "Chipped Skull", "Flawed Amethyst", "Flawed Sapphire", "Flawed Emerald", "Flawed Ruby", "Flawed Diamond", "Flawed Topaz", "Flawed Skull", "Amethyst", "Sapphire", "Emerald", "Ruby", "Diamond", "Topaz", "Skull", "Flawless Amethyst", "Flawless Sapphire", "Flawless Emerald", "Flawless Ruby", "Flawless Diamond", "Flawless Topaz", "Flawless Skull", "None"],
				
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "QtyItemsDropdown4",
			"fields": {
				"rect": { "x": 24, "y": 1140, "width": 560, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 560, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40"],
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "CurrencyDropdown5",
			"fields": {
				"rect": { "x": 450, "y": 1040, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["Gold", "El (r01)", "Eld (r02)", "Tir (r03)", "Nef (r04)", "Eth (r05)", "Ith (r06)", "Tal (r07)", "Ral (r08)", "Ort (r09)", "Thul (r10)", "Amn (r11)", "Shael (r12)", "Sol (r13)", "Dol (r14)", "Hel (r15)", "Io (r16)", "Lum (r17)", "Ko (r18)", "Fal (r19)", "Lem (r20)", "Pul (r21)", "Um (r22)", "Mal (r23)", "Ist (r24)", "Gul (r25)", "Vex (r26)", "Ohm (r27)", "Lo (r28)", "Sur (r29)", "Ber (r30)", "Jah (r31)", "Cham (r32)", "Zod (r33)", "Perfect Amethyst", "Perfect Sapphire", "Perfect Emerald", "Perfect Ruby", "Perfect Diamond", "Perfect Topaz", "Perfect Skull", "Chipped Amethyst", "Chipped Sapphire", "Chipped Emerald", "Chipped Ruby", "Chipped Diamond", "Chipped Topaz", "Chipped Skull", "Flawed Amethyst", "Flawed Sapphire", "Flawed Emerald", "Flawed Ruby", "Flawed Diamond", "Flawed Topaz", "Flawed Skull", "Amethyst", "Sapphire", "Emerald", "Ruby", "Diamond", "Topaz", "Skull", "Flawless Amethyst", "Flawless Sapphire", "Flawless Emerald", "Flawless Ruby", "Flawless Diamond", "Flawless Topaz", "Flawless Skull", "None"],
				
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "QtyItemsDropdown5",
			"fields": {
				"rect": { "x": 450, "y": 1140, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40"],
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "CurrencyDropdown6",
			"fields": {
				"rect": { "x": 876, "y": 1040, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["Gold", "El (r01)", "Eld (r02)", "Tir (r03)", "Nef (r04)", "Eth (r05)", "Ith (r06)", "Tal (r07)", "Ral (r08)", "Ort (r09)", "Thul (r10)", "Amn (r11)", "Shael (r12)", "Sol (r13)", "Dol (r14)", "Hel (r15)", "Io (r16)", "Lum (r17)", "Ko (r18)", "Fal (r19)", "Lem (r20)", "Pul (r21)", "Um (r22)", "Mal (r23)", "Ist (r24)", "Gul (r25)", "Vex (r26)", "Ohm (r27)", "Lo (r28)", "Sur (r29)", "Ber (r30)", "Jah (r31)", "Cham (r32)", "Zod (r33)", "Perfect Amethyst", "Perfect Sapphire", "Perfect Emerald", "Perfect Ruby", "Perfect Diamond", "Perfect Topaz", "Perfect Skull", "Chipped Amethyst", "Chipped Sapphire", "Chipped Emerald", "Chipped Ruby", "Chipped Diamond", "Chipped Topaz", "Chipped Skull", "Flawed Amethyst", "Flawed Sapphire", "Flawed Emerald", "Flawed Ruby", "Flawed Diamond", "Flawed Topaz", "Flawed Skull", "Amethyst", "Sapphire", "Emerald", "Ruby", "Diamond", "Topaz", "Skull", "Flawless Amethyst", "Flawless Sapphire", "Flawless Emerald", "Flawless Ruby", "Flawless Diamond", "Flawless Topaz", "Flawless Skull", "None"],
				
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "DropdownListWidget", "name": "QtyItemsDropdown6",
			"fields": {
				"rect": { "x": 876, "y": 1140, "width": 550, "height": 105, "scale": 0.75 },
				"background": {
					"rect": { "width": 550, "height": 105 },
					"filename": "PANEL/DropdownButton_Large_Center",
					"leftCap/filename": "PANEL/DropdownButton_Large_Left",
					"rightCap/filename": "PANEL/DropdownButton_Large_Right"
				},
				"pressedFrame": 1,
				"disabledFrame": 2,
				"hoveredFrame": 3,
				"states": ["1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23", "24", "25", "26", "27", "28", "29", "30", "31", "32", "33", "34", "35", "36", "37", "38", "39", "40"],
				"text/rect": { "scale": 1 },
				"text/anchor": { "x": 0, "y": 0 },
				"textMargin": { "left": 24, "right": 88 },
				"text/style": {
					"fontFace": "Exocet",
					"fontColor": "$FontColorLightGold",
					"pointSize": 32,
					"spacing": "$MinimumSpacing",
					"alignment": { "h": "center", "v": "center" },
					"options": { "lineWrap": false }
				},
				"text/truncateWithEllipsis": true,
				"textColor": "$FontColorLightGold"
			}
		},
		{
			"type": "ButtonWidget", "name": "ListButton",
			"fields": {
				"rect": { "x": 215, "y": 1400 },
				"filename": "PANEL/Modals/ModalButton",
				"normalFrame": 0,
				"pressedFrame": 1,
				"hoveredFrame": 3,
				"disabledFrame": 0,
				"textString": "Create Auction",
				"pointSize": "$LargeFontSize",
				"textColor": "$FontColorWhite"
			}
		},
		{
			"type": "ButtonWidget", "name": "BuyButton",
			"fields": {
				"rect": { "x": 745, "y": 1400 },
				"filename": "PANEL/Modals/ModalButton",
				"normalFrame": 0,
				"pressedFrame": 1,
				"hoveredFrame": 3,
				"disabledFrame": 0,
				"textString": "Buy selected",
				"pointSize": "$LargeFontSize",
				"textColor": "$FontColorWhite"
			}
		},
		{
			"type": "ButtonWidget", "name": "NextButton",
			"fields": {
				"rect": { "x": 876, "y": 745 },
				"filename": "PANEL/stash/stash_rightarrow",
				"normalFrame": 0,
				"pressedFrame": 1,
				"hoveredFrame": 3,
				"disabledFrame": 0,
				"textString": "+",
				"pointSize": "$LargeFontSize",
				"textColor": "$FontColorWhite"
			}
		},
		{
			"type": "ButtonWidget", "name": "PrevButton",
			"fields": {
				"rect": { "x": 450, "y": 745 },
				"filename": "PANEL/stash/stash_leftarrow",
				"normalFrame": 0,
				"pressedFrame": 1,
				"hoveredFrame": 3,
				"disabledFrame": 0,
				"textString": "-",
				"pointSize": "$LargeFontSize",
				"textColor": "$FontColorWhite"
			}
		}
)json";

	// Segment 2: the visible escrow cells (2 columns x 5 rows of 98px
	// squares under the InventoryGridWidget). Slot_Large_List nine-tiled --
	// its border is visible on the dark backdrop, unlike the Cell sprite
	// (same texture as the backdrop, which is why v0.9.7's slots vanished).
	char cellBuf[420];
	for (int row = 0; row < 5; ++row) {
		for (int col = 0; col < 2; ++col) {
			std::snprintf(cellBuf, sizeof(cellBuf),
				",\n\t\t{\n\t\t\t\"type\": \"NineTileImageWidget\", \"name\": \"Cell_%d_%d\","
				"\n\t\t\t\"fields\": {\n\t\t\t\t\"rect\": { \"x\": %d, \"y\": %d, \"width\": 98, \"height\": 98 },"
				"\n\t\t\t\t\"filename\": \"PANEL\\\\AdvancedCharacterSheet\\\\AdvancedCharacterSheet_Cell\","
				"\n\t\t\t\t\"tileScale\": 1.0\n\t\t\t}\n\t\t}",
				row, col, 24 + col * 98, 150 + row * 98);
			g_panelLayout += cellBuf;
		}
	}

	// Segment 3: the market row pool -- a natural-size checkbox (the click,
	// onClickMessage in the JSON, loot-filter rule-list pattern) + the
	// split text row: RowText carries the row title (x=340, width 220),
	// RowCurrency the row currency/price line (x=570, width 550), so every
	// row's currency text starts at the same pixel regardless of title length
	// (the font is proportional; space padding cannot align columns).
	// No row background: text sits on the panel backdrop, pitch 50 keeps the
	// ~40-unit checkboxes clear. Buffer is generous: a truncated snprintf
	// here once cut the JSON mid-object.
	char rowBuf[1600];
	for (int i = 0; i < 12; ++i) {
		const int y = 160 + i * 50;
		std::snprintf(rowBuf, sizeof(rowBuf),
			",\n\t\t{\"type\": \"ToggleButtonWidget\", \"name\": \"RowSel_%d\","
			"\n\t\t\t\"fields\": {\n\t\t\t\t\"rect\": { \"x\": 250, \"y\": %d },"
			"\n\t\t\t\t\"filename\": \"PANEL\\\\Loot_Filter\\\\LootFilter_Large_List_Btn_Checkbox\","
			"\n\t\t\t\t\"untoggledFrame\": 0, \"untoggledPressedFrame\": 2, \"untoggledHoveredFrame\": 1, \"untoggledDisabledFrame\": 3,"
			"\n\t\t\t\t\"toggledFrame\": 4, \"toggledPressedFrame\": 6, \"toggledHoveredFrame\": 5,"
			"\n\t\t\t\t\"onClickMessage\": \"auctionhouse:Select%d\""
			"\n\t\t\t}\n\t\t}"
			",\n\t\t{\"type\": \"TextBoxWidget\", \"name\": \"RowText_%d\","
			"\n\t\t\t\"fields\": {\n\t\t\t\t\"rect\": { \"x\": 340, \"y\": %d, \"width\": 220, \"height\": 30 },"
			"\n\t\t\t\t\"text\": \"\","
			"\n\t\t\t\t\"style\": { \"fontColor\": \"$FontColorWhite\", \"pointSize\": 22, \"bold\": true,"
			"\n\t\t\t\t\t\"alignment\": { \"h\": \"left\", \"v\": \"center\" },"
			"\n\t\t\t\t\t\"options\": { \"lineWrap\": false } }\n\t\t\t}\n\t\t}"
			",\n\t\t{\"type\": \"TextBoxWidget\", \"name\": \"RowCurrency_%d\","
			"\n\t\t\t\"fields\": {\n\t\t\t\t\"rect\": { \"x\": 870, \"y\": %d, \"width\": 550, \"height\": 30 },"
			"\n\t\t\t\t\"text\": \"\","
			"\n\t\t\t\t\"style\": { \"fontColor\": \"$FontColorWhite\", \"pointSize\": 22, \"bold\": true,"
			"\n\t\t\t\t\t\"alignment\": { \"h\": \"left\", \"v\": \"center\" },"
			"\n\t\t\t\t\t\"options\": { \"lineWrap\": false } }\n\t\t\t}\n\t\t}"
			, i, y, i, i, y, i, y);
		g_panelLayout += rowBuf;
	}

	// Segment 4: the escrow grid -- a direct child of the panel, as
	// bindPlayerPageGrid requires.
	g_panelLayout += R"json(,
		{
			"type": "InventoryGridWidget", "name": "Escrow",
			"fields": {
				"rect": { "x": 24, "y": 150 },
				"cellCount": { "x": 2, "y": 5 },
				"cellSize": "$ItemCellSize"
			}
		}
	]
})json";
}

