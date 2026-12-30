/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef TRANSFER_H
#define TRANSFER_H

#include <stdint.h>
#include <string>
#include <vector>

// Clipboard text. Windows has UTF-16 with CR LF line ends and a final NUL. Data that is
// not valid becomes U+FFFD.
std::vector<uint8_t> TextToWindows(const std::string& text);
std::string TextFromWindows(const uint8_t* data, size_t size);

std::string Utf16ToUtf8(const uint16_t* text, size_t length);
std::vector<uint16_t> Utf8ToUtf16(const std::string& text);

// A file or folder that this side offers to the other one.
struct LocalFile {
	std::string	path;		// here
	std::string	name;		// there, with backslashes, relative
	bool		folder = false;
	uint64_t	size = 0;
	int64_t		modified = 0;	// seconds since 1970
};

// Files and everything in the folders. Links are followed only at the top level. False,
// with a reason, if something cannot be offered.
bool CollectFiles(const std::vector<std::string>& paths,
	std::vector<LocalFile>& files, std::string& error);

static const size_t kMaxFiles = 20000;
static const size_t kMaxRemoteName = 259;	// UTF-16 units in a FILEDESCRIPTORW

// Turns a name that the other computer sent ("folder\file") into a relative path that
// stays inside the target folder. Empty if that is not possible.
std::string SafeRelativePath(const std::string& name);

uint64_t ToFileTime(int64_t unixSeconds);
int64_t FromFileTime(uint64_t fileTime);

std::string SizeText(uint64_t bytes);

#endif
