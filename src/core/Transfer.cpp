/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "Transfer.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>

static const int kMaxDepth = 64;


std::string
Utf16ToUtf8(const uint16_t* text, size_t length)
{
	std::string result;
	for (size_t i = 0; i < length; i++) {
		uint32_t c = text[i];
		if (c >= 0xd800 && c < 0xdc00 && i + 1 < length
			&& text[i + 1] >= 0xdc00 && text[i + 1] < 0xe000)
			c = 0x10000 + ((c - 0xd800) << 10) + (text[++i] - 0xdc00);
		else if (c >= 0xd800 && c < 0xe000)
			c = 0xfffd;

		if (c < 0x80)
			result += (char)c;
		else if (c < 0x800) {
			result += (char)(0xc0 | c >> 6);
			result += (char)(0x80 | (c & 63));
		} else if (c < 0x10000) {
			result += (char)(0xe0 | c >> 12);
			result += (char)(0x80 | (c >> 6 & 63));
			result += (char)(0x80 | (c & 63));
		} else {
			result += (char)(0xf0 | c >> 18);
			result += (char)(0x80 | (c >> 12 & 63));
			result += (char)(0x80 | (c >> 6 & 63));
			result += (char)(0x80 | (c & 63));
		}
	}
	return result;
}


std::vector<uint16_t>
Utf8ToUtf16(const std::string& text)
{
	static const uint32_t kSmallest[] = { 0, 0, 0x80, 0x800, 0x10000 };
	std::vector<uint16_t> result;
	size_t i = 0;
	while (i < text.size()) {
		uint8_t lead = text[i];
		int length = lead < 0x80 ? 1 : lead >= 0xc2 && lead < 0xe0 ? 2
			: lead >= 0xe0 && lead < 0xf0 ? 3
			: lead >= 0xf0 && lead < 0xf5 ? 4 : 0;
		uint32_t c = length == 1 ? lead : lead & (0x7f >> length);
		bool valid = length > 0 && i + length <= text.size();
		for (int j = 1; valid && j < length; j++) {
			uint8_t next = text[i + j];
			valid = (next & 0xc0) == 0x80;
			c = c << 6 | (next & 63);
		}
		if (!valid || (length > 1 && c < kSmallest[length]) || c > 0x10ffff
			|| (c >= 0xd800 && c < 0xe000)) {
			result.push_back(0xfffd);
			i++;
			continue;
		}
		if (c >= 0x10000) {
			result.push_back(0xd800 + ((c - 0x10000) >> 10));
			result.push_back(0xdc00 + ((c - 0x10000) & 0x3ff));
		} else
			result.push_back(c);
		i += length;
	}
	return result;
}


std::vector<uint8_t>
TextToWindows(const std::string& text)
{
	std::vector<uint8_t> result;
	uint16_t previous = 0;
	auto add = [&result](uint16_t c) {
		result.push_back(c & 0xff);
		result.push_back(c >> 8);
	};
	for (uint16_t c : Utf8ToUtf16(text)) {
		if (c == '\n' && previous != '\r')
			add('\r');
		if (c != 0)
			add(c);
		previous = c;
	}
	add(0);
	return result;
}


std::string
TextFromWindows(const uint8_t* data, size_t size)
{
	std::vector<uint16_t> text;
	for (size_t i = 0; i + 1 < size; i += 2) {
		uint16_t c = data[i] | data[i + 1] << 8;
		if (c == 0)
			break;
		if (c == '\n' && !text.empty() && text.back() == '\r')
			text.back() = '\n';
		else
			text.push_back(c);
	}
	return Utf16ToUtf8(text.data(), text.size());
}


static bool
Collect(const std::string& path, const std::string& name, int depth,
	std::vector<LocalFile>& files, std::string& error)
{
	struct stat st;
	if ((depth == 0 ? stat(path.c_str(), &st) : lstat(path.c_str(), &st)) != 0) {
		error = "“" + path + "” cannot be read: " + strerror(errno) + ".";
		return false;
	}
	if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))
		return true;
	if (files.size() >= kMaxFiles) {
		error = "There are more than " + std::to_string(kMaxFiles) + " files.";
		return false;
	}
	if (depth > kMaxDepth || Utf8ToUtf16(name).size() > kMaxRemoteName) {
		error = "“" + path + "” is too deep in its folder for Windows.";
		return false;
	}

	LocalFile file;
	file.path = path;
	file.name = name;
	file.folder = S_ISDIR(st.st_mode);
	file.size = file.folder ? 0 : st.st_size;
	file.modified = st.st_mtime;
	files.push_back(file);
	if (!file.folder)
		return true;

	DIR* dir = opendir(path.c_str());
	if (dir == NULL) {
		error = "“" + path + "” cannot be read: " + strerror(errno) + ".";
		return false;
	}
	std::vector<std::string> names;
	while (struct dirent* entry = readdir(dir)) {
		if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0)
			names.push_back(entry->d_name);
	}
	closedir(dir);
	std::sort(names.begin(), names.end());
	for (std::string& leaf : names) {
		std::string there = leaf;
		// These cannot be in a name on Windows.
		for (char& c : there) {
			if (strchr("\\:*?\"<>|", c) != NULL || (uint8_t)c < 32)
				c = '_';
		}
		if (!Collect(path + "/" + leaf, name + "\\" + there, depth + 1, files,
				error))
			return false;
	}
	return true;
}


bool
CollectFiles(const std::vector<std::string>& paths,
	std::vector<LocalFile>& files, std::string& error)
{
	files.clear();
	for (const std::string& path : paths) {
		std::string name = path.substr(path.find_last_of('/') + 1);
		for (char& c : name) {
			if (strchr("\\:*?\"<>|", c) != NULL || (uint8_t)c < 32)
				c = '_';
		}
		if (name.empty())
			continue;
		if (!Collect(path, name, 0, files, error)) {
			files.clear();
			return false;
		}
	}
	return true;
}


std::string
SafeRelativePath(const std::string& name)
{
	std::string result;
	std::string part;
	int depth = 0;
	for (size_t i = 0; i <= name.size(); i++) {
		char c = i < name.size() ? name[i] : '\\';
		if (c == '\\' || c == '/') {
			// An absolute path, "..", or an empty part: not a relative name.
			if (part.empty() || part == "." || part == ".." || part.size() > 255
				|| ++depth > kMaxDepth)
				return "";
			result += (result.empty() ? "" : "/") + part;
			part.clear();
		} else if ((uint8_t)c < 32 || c == 127)
			part += '_';
		else
			part += c;
	}
	return result;
}


// 100 ns units since 1601.
uint64_t
ToFileTime(int64_t unixSeconds)
{
	return (uint64_t)(unixSeconds + 11644473600LL) * 10000000;
}


int64_t
FromFileTime(uint64_t fileTime)
{
	return (int64_t)(fileTime / 10000000) - 11644473600LL;
}


std::string
SizeText(uint64_t bytes)
{
	static const char* kUnits[] = { "KB", "MB", "GB", "TB" };
	if (bytes < 1024)
		return std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes");
	double value = bytes / 1024.0;
	int unit = 0;
	while (value >= 1023.95 && unit < 3) {
		value /= 1024;
		unit++;
	}
	char text[32];
	snprintf(text, sizeof(text), value < 10 ? "%.1f %s" : "%.0f %s", value,
		kUnits[unit]);
	return text;
}


bool
FetchAllowance::Take(const FileOffer& offer)
{
	// Empty files and folders take space as well.
	static const uint64_t kItemSize = 4096;
	uint64_t left = kLimit - fUsed;
	uint64_t items = (uint64_t)std::max(offer.items, 0) * kItemSize;
	if (!offer.sizeKnown || items > left || offer.bytes > left - items)
		return false;
	fUsed += items + offer.bytes;
	return true;
}


bool
AddParentFolders(const std::string& path, std::set<std::string>& folders)
{
	size_t slash = path.size();
	while (slash > 0 && (slash = path.rfind('/', slash - 1)) != std::string::npos) {
		// If one is known, so are the ones that it is in.
		if (!folders.insert(path.substr(0, slash)).second)
			break;
	}
	return folders.size() <= kMaxFiles;
}
