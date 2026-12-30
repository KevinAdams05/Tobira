/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "FileClipboard.h"

#include <Autolock.h>
#include <Clipboard.h>
#include <Entry.h>
#include <Message.h>
#include <Node.h>
#include <Path.h>

#include <stdio.h>
#include <string.h>

// Tracker stores a ref "r<device>_<node>" and a mode "m<device>_<node>" per file. This
// is its mode for a copy (src/kits/tracker/Commands.h).
static const int32 kCopySelectionTo = 'Tcsl';


bool
ClipboardFiles(std::vector<std::string>& paths)
{
	paths.clear();
	if (!be_clipboard->Lock())
		return false;
	BMessage* data = be_clipboard->Data();
	char* name;
	type_code type;
	int32 count;
	for (int32 i = 0; data != NULL
			&& data->GetInfo(B_REF_TYPE, i, &name, &type, &count) == B_OK; i++) {
		if (name[0] != 'r')
			continue;
		std::string mode = std::string("m") + (name + 1);
		entry_ref ref;
		BPath path;
		if (data->HasInt32(mode.c_str()) && data->FindRef(name, &ref) == B_OK
			&& path.SetTo(&ref) == B_OK)
			paths.push_back(path.Path());
	}
	be_clipboard->Unlock();
	return !paths.empty();
}


bool
ClipboardText(std::string& text)
{
	if (!be_clipboard->Lock())
		return false;
	BMessage* data = be_clipboard->Data();
	const void* bytes;
	ssize_t size;
	bool found = data != NULL && data->FindData("text/plain", B_MIME_TYPE,
		&bytes, &size) == B_OK;
	if (found) {
		// Some applications include a terminating NUL.
		while (size > 0 && ((const char*)bytes)[size - 1] == '\0')
			size--;
		text.assign((const char*)bytes, size);
	}
	be_clipboard->Unlock();
	return found;
}


uint32
SetClipboardFiles(const std::vector<std::string>& paths)
{
	if (!be_clipboard->Lock())
		return 0;
	be_clipboard->Clear();
	BMessage* data = be_clipboard->Data();
	for (const std::string& path : paths) {
		BEntry entry(path.c_str());
		entry_ref ref;
		node_ref node;
		if (data == NULL || entry.GetRef(&ref) != B_OK
			|| entry.GetNodeRef(&node) != B_OK)
			continue;
		char name[64];
		snprintf(name, sizeof(name), "m%" B_PRIdDEV "_%" B_PRIdINO, node.device,
			node.node);
		data->AddInt32(name, kCopySelectionTo);
		name[0] = 'r';
		data->AddRef(name, &ref);
	}
	be_clipboard->Commit();
	uint32 count = be_clipboard->SystemCount();
	be_clipboard->Unlock();
	return count;
}


uint32
SetClipboardText(const std::string& text)
{
	if (!be_clipboard->Lock())
		return 0;
	be_clipboard->Clear();
	if (be_clipboard->Data() != NULL) {
		be_clipboard->Data()->AddData("text/plain", B_MIME_TYPE, text.data(),
			text.size());
	}
	be_clipboard->Commit();
	uint32 count = be_clipboard->SystemCount();
	be_clipboard->Unlock();
	return count;
}


uint32
ClipboardCount()
{
	if (!be_clipboard->Lock())
		return 0;
	uint32 count = be_clipboard->SystemCount();
	be_clipboard->Unlock();
	return count;
}
