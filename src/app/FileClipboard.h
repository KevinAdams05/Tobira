/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef FILE_CLIPBOARD_H
#define FILE_CLIPBOARD_H

#include <SupportDefs.h>

#include <string>
#include <vector>

// The system clipboard, with files in the format that Tracker uses. The setters return
// the clipboard's change count after their own change.
bool ClipboardFiles(std::vector<std::string>& paths);
bool ClipboardText(std::string& text);
uint32 SetClipboardFiles(const std::vector<std::string>& paths);
uint32 SetClipboardText(const std::string& text);
uint32 ClipboardCount();

#endif
