/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "Storage.h"

#include <Directory.h>
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <Node.h>
#include <Path.h>
#include <String.h>

#include <algorithm>
#include <stdio.h>

#include "Keys.h"
#include "Vault.h"

static const time_t kKeepIncoming = 24 * 60 * 60;


std::string
SettingsFolder()
{
	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path, true) != B_OK
		|| path.Append("Tobira") != B_OK)
		return "";
	create_directory(path.Path(), 0700);
	return path.Path();
}


// Through a temporary file, so that a crash leaves the old or the new one.
static status_t
WriteMessage(const std::string& path, const BMessage& message)
{
	std::string temporary = path + ".new";
	BFile file(temporary.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
	status_t status = file.InitCheck();
	if (status == B_OK)
		status = message.Flatten(&file);
	if (status == B_OK)
		status = file.Sync();
	file.Unset();
	BEntry entry(temporary.c_str());
	if (status == B_OK)
		return entry.Rename(path.c_str(), true);
	entry.Remove();
	return status;
}


status_t
ConnectionToMessage(const Connection& c, BMessage& message)
{
	message.AddString("id", c.id.c_str());
	message.AddString("name", c.name.c_str());
	message.AddString("host", c.host.c_str());
	message.AddInt32("port", c.port);
	message.AddString("user", c.user.c_str());
	message.AddBool("match window", c.matchWindow);
	message.AddInt32("width", c.width);
	message.AddInt32("height", c.height);
	message.AddBool("scale to fit", c.scaleToFit);
	message.AddInt32("text scale", c.textScale);
	message.AddBool("full screen", c.fullScreen);
	message.AddBool("share text", c.shareText);
	message.AddBool("share files", c.shareFiles);
	message.AddBool("allow old security", c.allowOldSecurity);
	return message.AddInt32("keyboard layout", c.keyboardLayout);
}


status_t
ConnectionFromMessage(const BMessage& message, Connection& c)
{
	const Connection defaults;
	c.id = message.GetString("id", "");
	c.name = message.GetString("name", "");
	c.host = message.GetString("host", "");
	c.port = message.GetInt32("port", defaults.port);
	c.user = message.GetString("user", "");
	c.matchWindow = message.GetBool("match window", defaults.matchWindow);
	c.width = message.GetInt32("width", defaults.width);
	c.height = message.GetInt32("height", defaults.height);
	c.scaleToFit = message.GetBool("scale to fit", defaults.scaleToFit);
	c.textScale = message.GetInt32("text scale", defaults.textScale);
	c.fullScreen = message.GetBool("full screen", defaults.fullScreen);
	c.shareText = message.GetBool("share text", defaults.shareText);
	c.shareFiles = message.GetBool("share files", defaults.shareFiles);
	c.allowOldSecurity = message.GetBool("allow old security",
		defaults.allowOldSecurity);
	c.keyboardLayout = message.GetInt32("keyboard layout", 0);
	c.Validate();
	return c.host.empty() ? B_BAD_DATA : B_OK;
}


status_t
ConnectionList::Load(std::string& movedTo)
{
	std::lock_guard<std::mutex> lock(fLock);
	const std::string path = SettingsFolder() + "/connections";
	BFile file(path.c_str(), B_READ_ONLY);
	BMessage all;
	status_t status = file.InitCheck();
	if (status == B_OK)
		status = all.Unflatten(&file);
	if (status == B_ENTRY_NOT_FOUND)
		return B_OK;	// nothing was saved yet
	if (status == B_OK && all.what != 'tcon')
		status = B_BAD_DATA;
	if (status != B_OK) {
		std::string target = path + " (unreadable " + NewId().substr(0, 8) + ")";
		if (rename(path.c_str(), target.c_str()) == 0)
			movedTo = target;
		else
			fReadOnly = true;
		return status;
	}
	BMessage one;
	for (int32 i = 0; all.FindMessage("connection", i, &one) == B_OK; i++) {
		Connection connection;
		if (ConnectionFromMessage(one, connection) == B_OK
			&& !connection.id.empty())
			fList.push_back(connection);
		one.MakeEmpty();
	}
	return B_OK;
}


status_t
ConnectionList::_Write(const std::vector<Connection>& list)
{
	if (fReadOnly)
		return B_NOT_ALLOWED;
	BMessage all('tcon');
	for (const Connection& connection : list) {
		BMessage one;
		ConnectionToMessage(connection, one);
		all.AddMessage("connection", &one);
	}
	return WriteMessage(SettingsFolder() + "/connections", all);
}


std::vector<Connection>
ConnectionList::All()
{
	std::lock_guard<std::mutex> lock(fLock);
	std::vector<Connection> list = fList;
	std::sort(list.begin(), list.end(),
		[](const Connection& a, const Connection& b) {
			return BString(a.Title().c_str()).ICompare(b.Title().c_str()) < 0;
		});
	return list;
}


bool
ConnectionList::Find(const std::string& id, Connection& connection)
{
	std::lock_guard<std::mutex> lock(fLock);
	for (const Connection& one : fList) {
		if (one.id == id) {
			connection = one;
			return true;
		}
	}
	return false;
}


status_t
ConnectionList::Save(const Connection& connection)
{
	std::lock_guard<std::mutex> lock(fLock);
	std::vector<Connection> list = fList;
	auto found = std::find_if(list.begin(), list.end(),
		[&](const Connection& one) { return one.id == connection.id; });
	if (found == list.end())
		list.push_back(connection);
	else
		*found = connection;
	status_t status = _Write(list);
	if (status == B_OK)
		fList.swap(list);
	return status;
}


status_t
ConnectionList::Remove(const std::string& id)
{
	std::lock_guard<std::mutex> lock(fLock);
	std::vector<Connection> list = fList;
	list.erase(std::remove_if(list.begin(), list.end(),
		[&](const Connection& one) { return one.id == id; }), list.end());
	status_t status = _Write(list);
	if (status == B_OK)
		fList.swap(list);
	return status;
}


static BMessage
ReadFrames()
{
	BMessage frames('twin');
	BFile file((SettingsFolder() + "/windows").c_str(), B_READ_ONLY);
	if (file.InitCheck() == B_OK)
		frames.Unflatten(&file);
	return frames;
}


static std::mutex sFramesLock;


BRect
LoadFrame(const char* name)
{
	std::lock_guard<std::mutex> lock(sFramesLock);
	return ReadFrames().GetRect(name, BRect());
}


void
SaveFrame(const char* name, BRect frame)
{
	std::lock_guard<std::mutex> lock(sFramesLock);
	BMessage frames = ReadFrames();
	frames.SetRect(name, frame);
	WriteMessage(SettingsFolder() + "/windows", frames);
}


// #pragma mark - files from remote computers


static std::string
IncomingFolder()
{
	BPath path;
	if (find_directory(B_USER_CACHE_DIRECTORY, &path, true) != B_OK
		|| path.Append("Tobira/files") != B_OK)
		return "";
	return path.Path();
}


std::string
NewIncomingFolder()
{
	std::string folder = IncomingFolder();
	if (folder.empty())
		return "";
	folder += "/" + NewId();
	return create_directory(folder.c_str(), 0700) == B_OK ? folder : "";
}


static void
RemoveTree(BEntry& entry)
{
	// A link is removed, not followed.
	if (entry.IsDirectory()) {
		BDirectory directory(&entry);
		BEntry child;
		while (directory.GetNextEntry(&child) == B_OK)
			RemoveTree(child);
	}
	entry.Remove();
}


void
RemoveIncomingFolder(const std::string& path)
{
	// Never anything outside of the folder that is only for this.
	std::string parent = IncomingFolder() + "/";
	if (parent.size() < 2 || path.compare(0, parent.size(), parent) != 0
		|| path.find('/', parent.size()) != std::string::npos
		|| path.size() == parent.size() || path.find("..") != std::string::npos)
		return;
	BEntry entry(path.c_str());
	RemoveTree(entry);
}


void
RemoveOldIncomingFolders()
{
	BDirectory directory(IncomingFolder().c_str());
	BEntry entry;
	while (directory.GetNextEntry(&entry) == B_OK) {
		time_t modified;
		BPath path;
		if (entry.GetModificationTime(&modified) == B_OK
			&& modified < time(NULL) - kKeepIncoming
			&& entry.GetPath(&path) == B_OK)
			RemoveIncomingFolder(path.Path());
	}
}


uint32_t
CurrentKeyboardLayout()
{
	BPath path;
	BString name;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK
		&& path.Append("Key_map") == B_OK) {
		BNode node(path.Path());
		node.ReadAttrString("keymap:name", &name);
	}
	return LayoutForKeymap(name.String());
}
