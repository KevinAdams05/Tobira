/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef KEYS_H
#define KEYS_H

#include <stdint.h>
#include <string>
#include <vector>

// Scancodes as RDP sends them: set 1, with this bit for the extended (E0) keys.
static const uint32_t kExtendedKey = 0x100;
static const uint32_t kPauseKey = 0x1d00;	// not a scancode: a sequence of its own

// The scancode of a RenkuOS key code, or 0.
uint32_t ScancodeForKey(uint32_t key);

struct KeyChange {
	uint32_t	scancode;
	bool		down;
};

// Follows the keys that are held down, from the "states" bitmap that every key
// message has. That gives modifiers, normal keys, and unmapped keys in one way, and a
// key message that was missed is made up for by the next one.
class KeyTracker {
public:
							KeyTracker();

			std::vector<KeyChange> Update(const uint8_t states[16]);
			std::vector<KeyChange> ReleaseAll();
			bool			IsDown(uint32_t key) const;

private:
			uint8_t			fStates[16];
};

// The Windows keyboard layout that matches a RenkuOS keymap, by the keymap's name.
// US English if none does.
uint32_t LayoutForKeymap(const std::string& name);

struct KeyboardLayout {
	uint32_t	id;
	const char*	name;
};

// For the menu. The last one has a NULL name.
extern const KeyboardLayout kKeyboardLayouts[];

#endif
