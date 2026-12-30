/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef STORAGE_H
#define STORAGE_H

#include <Message.h>
#include <Rect.h>

#include <mutex>
#include <string>
#include <vector>

#include "Connection.h"

// The folder with everything that Tobira saves, created if needed.
std::string SettingsFolder();

status_t ConnectionToMessage(const Connection& connection, BMessage& message);
status_t ConnectionFromMessage(const BMessage& message, Connection& connection);

// The saved connections. Every change is written to the disk at once.
class ConnectionList {
public:
			// Moves a file that cannot be read out of the way, to the path in movedTo.
			// If that fails too, nothing can be saved.
			status_t		Load(std::string& movedTo);
			std::vector<Connection> All();
			bool			Find(const std::string& id, Connection& connection);
			// Adds it, or replaces the one with the same ID.
			status_t		Save(const Connection& connection);
			status_t		Remove(const std::string& id);

private:
			status_t		_Write(const std::vector<Connection>& list);

			std::mutex		fLock;
			std::vector<Connection> fList;
			bool			fReadOnly = false;
};

// Window positions, by name.
BRect LoadFrame(const char* name);
void SaveFrame(const char* name, BRect frame);

// Folders for files from remote computers. Tracker copies from there on Paste. The old
// ones are removed when Tobira starts.
std::string NewIncomingFolder();
void RemoveIncomingFolder(const std::string& path);
void RemoveOldIncomingFolders();

// The Windows layout that fits the current keymap.
uint32_t CurrentKeyboardLayout();

#endif
