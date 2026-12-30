/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "Keys.h"

#include <string.h>

#define E(code) (kExtendedKey | (code))

// Indexed by RenkuOS key code. The normal keys are the inverse of the system's own
// table (src/add-ons/input_server/devices/keyboard/ATKeymap.h).
static const uint16_t kScancodes[] = {
	0, 0x01, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40,		// 00: Esc, F1 to F6
	0x41, 0x42, 0x43, 0x44, 0x57, 0x58, E(0x37), 0x46,	// 08: F7 to F12, Print, Scroll
	kPauseKey, 0x29, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,	// 10: Pause, `, 1 to 6
	0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, E(0x52),	// 18: 7 to =, Backspace, Insert
	E(0x47), E(0x49), 0x45, E(0x35), 0x37, 0x4a, 0x0f, 0x10,
		// 20: Home, Page up, Num, KP / * -, Tab, Q
	0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,		// 28: W to O
	0x19, 0x1a, 0x1b, 0x2b, E(0x53), E(0x4f), E(0x51), 0x47,
		// 30: P [ ] \, Delete, End, Page down, KP 7
	0x48, 0x49, 0x4e, 0x3a, 0x1e, 0x1f, 0x20, 0x21,		// 38: KP 8 9 +, Caps, A to F
	0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x1c,		// 40: G to ', Enter
	0x4b, 0x4c, 0x4d, 0x2a, 0x2c, 0x2d, 0x2e, 0x2f,		// 48: KP 4 5 6, Shift, Z to V
	0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, E(0x48),	// 50: B to /, Shift, Up
	0x4f, 0x50, 0x51, E(0x1c), 0x1d, 0x38, 0x39, E(0x38),
		// 58: KP 1 2 3 Enter, Control, Alt, Space, right Alt
	E(0x1d), E(0x4b), E(0x50), E(0x4d), 0x52, 0x53, E(0x5b), E(0x5c),
		// 60: right Control, Left, Down, Right, KP 0 ., Windows keys
	E(0x5d), 0x56, 0, 0x73, 0, 0, 0x70, 0				// 68: Menu, <, Ro, Katakana
};


const KeyboardLayout kKeyboardLayouts[] = {
	{ 0x0416, "Brazilian (ABNT2)" },
	{ 0x0402, "Bulgarian" },
	{ 0x1009, "Canadian French" },
	{ 0x0405, "Czech" },
	{ 0x0406, "Danish" },
	{ 0x0413, "Dutch" },
	{ 0x0809, "English (United Kingdom)" },
	{ 0x0409, "English (United States)" },
	{ 0x20409, "English (United States, international)" },
	{ 0x10409, "English (United States, Dvorak)" },
	{ 0x0425, "Estonian" },
	{ 0x040b, "Finnish" },
	{ 0x040c, "French" },
	{ 0x080c, "French (Belgium)" },
	{ 0x0407, "German" },
	{ 0x0408, "Greek" },
	{ 0x040d, "Hebrew" },
	{ 0x040e, "Hungarian" },
	{ 0x040f, "Icelandic" },
	{ 0x0410, "Italian" },
	{ 0x0411, "Japanese" },
	{ 0x0426, "Latvian" },
	{ 0x0427, "Lithuanian" },
	{ 0x0414, "Norwegian" },
	{ 0x0415, "Polish" },
	{ 0x0816, "Portuguese" },
	{ 0x0418, "Romanian" },
	{ 0x0419, "Russian" },
	{ 0x041b, "Slovak" },
	{ 0x0424, "Slovenian" },
	{ 0x040a, "Spanish" },
	{ 0x080a, "Spanish (Latin America)" },
	{ 0x041d, "Swedish" },
	{ 0x100c, "Swiss French" },
	{ 0x0807, "Swiss German" },
	{ 0x041f, "Turkish (Q)" },
	{ 0x1041f, "Turkish (F)" },
	{ 0x0422, "Ukrainian" },
	{ 0, NULL }
};


static const struct {
	const char*	keymap;
	uint32_t	layout;
} kKeymaps[] = {
	// The first one that the keymap's name starts with is used.
	{ "Belgian", 0x080c }, { "Brazilian", 0x0416 }, { "Bulgarian", 0x0402 },
	{ "Canadian-French", 0x1009 }, { "Czech", 0x0405 }, { "Danish", 0x0406 },
	{ "Dutch", 0x0413 }, { "Dvorak", 0x10409 }, { "Estonian", 0x0425 },
	{ "Finnish", 0x040b }, { "French", 0x040c }, { "German", 0x0407 },
	{ "Greek", 0x0408 }, { "Hebrew", 0x040d }, { "Hungarian", 0x040e },
	{ "Icelandic", 0x040f }, { "Italian", 0x0410 }, { "Japanese", 0x0411 },
	{ "Latin-American", 0x080a }, { "Lithuanian", 0x0427 },
	{ "Norwegian", 0x0414 }, { "Polish", 0x0415 }, { "Portuguese", 0x0816 },
	{ "Romanian", 0x0418 }, { "Russian", 0x0419 }, { "Slovak", 0x041b },
	{ "Slovene", 0x0424 }, { "Spanish", 0x040a }, { "Swedish", 0x041d },
	{ "Swiss-French", 0x100c }, { "Swiss-German", 0x0807 },
	{ "Turkish (Type-F)", 0x1041f }, { "Turkish", 0x041f },
	{ "Ukrainian", 0x0422 }, { "United-Kingdom", 0x0809 },
	{ "US-International", 0x20409 }
};


uint32_t
ScancodeForKey(uint32_t key)
{
	return key < sizeof(kScancodes) / sizeof(kScancodes[0])
		? kScancodes[key] : 0;
}


KeyTracker::KeyTracker()
{
	memset(fStates, 0, sizeof(fStates));
}


std::vector<KeyChange>
KeyTracker::Update(const uint8_t states[16])
{
	std::vector<KeyChange> changes;
	// Releases first, so that a shortcut never gets a key that is already up.
	for (int down = 0; down < 2; down++) {
		for (uint32_t key = 0; key < 128; key++) {
			uint8_t bit = 1 << (7 - (key & 7));
			bool now = (states[key >> 3] & bit) != 0;
			bool before = (fStates[key >> 3] & bit) != 0;
			uint32_t scancode = ScancodeForKey(key);
			if (now != before && now == (down != 0) && scancode != 0)
				changes.push_back({ scancode, now });
		}
	}
	memcpy(fStates, states, sizeof(fStates));
	return changes;
}


std::vector<KeyChange>
KeyTracker::ReleaseAll()
{
	static const uint8_t kNone[16] = {};
	return Update(kNone);
}


bool
KeyTracker::IsDown(uint32_t key) const
{
	return key < 128 && (fStates[key >> 3] & (1 << (7 - (key & 7)))) != 0;
}


uint32_t
LayoutForKeymap(const std::string& name)
{
	for (const auto& entry : kKeymaps) {
		if (name.compare(0, strlen(entry.keymap), entry.keymap) == 0)
			return entry.layout;
	}
	return 0x0409;
}
