/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "EditWindow.h"

#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Screen.h>
#include <String.h>
#include <StringView.h>
#include <TabView.h>
#include <TextControl.h>
#include <TextView.h>

#include <stdlib.h>
#include <string.h>

#include "App.h"
#include "Keys.h"
#include "PasswordWindows.h"

enum {
	kMsgChanged = 'chng',
	kMsgSave = 'save',
	kMsgCancel = 'cncl',
	kMsgUnlocked = 'unlk',
	kMsgSizeChosen = 'size'
};

static const int kSizes[][2] = {
	{ 1280, 720 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 },
	{ 1920, 1200 }, { 2560, 1440 }, { 2560, 1600 }, { 3840, 2160 }
};
static const int kTextScales[] = { 100, 125, 150, 175, 200, 250, 300 };


static BTextControl*
Field(const char* name, const char* label, const std::string& text)
{
	BTextControl* control = new BTextControl(name, label, text.c_str(), NULL);
	control->SetModificationMessage(new BMessage(kMsgChanged));
	control->SetExplicitMinSize(BSize(control->StringWidth("M") * 30,
		B_SIZE_UNSET));
	return control;
}


static BCheckBox*
Box(const char* name, const char* label, bool on)
{
	BCheckBox* box = new BCheckBox(name, label, new BMessage(kMsgChanged));
	box->SetValue(on ? B_CONTROL_ON : B_CONTROL_OFF);
	return box;
}


static int32
MarkedValue(const BMenuField* field, const char* name)
{
	BMenuItem* item = field->Menu()->FindMarked();
	return item != NULL ? item->Message()->GetInt32(name, 0) : 0;
}


EditWindow::EditWindow(const Connection& connection, bool isNew, BWindow* near)
	:
	BWindow(BRect(0, 0, 100, 100), isNew ? "New connection" : "Edit connection",
		B_TITLED_WINDOW, B_NOT_RESIZABLE | B_NOT_ZOOMABLE
			| B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS
			| B_CLOSE_ON_ESCAPE),
	fOriginal(connection),
	fIsNew(isNew),
	fHasPassword(my_app->Passwords().Has(connection.id))
{
	BTabView* tabs = new BTabView("tabs", B_WIDTH_FROM_LABEL);
	tabs->SetBorder(B_NO_BORDER);
	tabs->AddTab(_ComputerTab());
	tabs->AddTab(_DisplayTab());
	tabs->AddTab(_SharingTab());

	fHint = new BStringView("hint", " ");
	fHint->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	BButton* cancel = new BButton("cancel", "Cancel", new BMessage(kMsgCancel));
	fSaveButton = new BButton("save", "Save", new BMessage(kMsgSave));

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.SetInsets(0, B_USE_DEFAULT_SPACING, 0, 0)
		.Add(tabs)
		.AddGroup(B_HORIZONTAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.Add(fHint)
			.Add(cancel)
			.Add(fSaveButton)
		.End();

	SetDefaultButton(fSaveButton);
	fAddress->MakeFocus(true);
	_Update();
	CenterIn(near->Frame());
}


BView*
EditWindow::_ComputerTab()
{
	fAddress = Field("address", "Computer:",
		fOriginal.host.empty() ? "" : fOriginal.Address());
	fAddress->SetToolTip("A name or IP address, with a port if it is not 3389: "
		"office-pc, 192.168.1.20, or example.com:3390");
	fName = Field("name", "Name:", fOriginal.name);
	fName->SetToolTip("How the connection is called in the list");
	fUser = Field("user", "User name:", fOriginal.user);
	fUser->SetToolTip("For a domain account: DOMAIN\\user or user@domain");
	fSavePassword = Box("savepassword", "Save the password", fHasPassword);
	fPassword = Field("password", "Password:", "");
	fPassword->TextView()->HideTyping(true);
	fOldSecurity = Box("oldsecurity", "Allow the old RDP encryption (less secure)",
		fOriginal.allowOldSecurity);
	fOldSecurity->SetToolTip("For computers that offer neither TLS nor Network "
		"Level Authentication. Tobira cannot check that it is talking to the right "
		"computer then. Use it only on a network that you trust.");

	BView* view = new BView("Computer", 0);
	BLayoutBuilder::Group<>(view, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
			.AddTextControl(fAddress, 0, 0, B_ALIGN_RIGHT)
			.AddTextControl(fName, 0, 1, B_ALIGN_RIGHT)
			.AddTextControl(fUser, 0, 2, B_ALIGN_RIGHT)
			.Add(fSavePassword, 1, 3)
			.AddTextControl(fPassword, 0, 4, B_ALIGN_RIGHT)
			.Add(fOldSecurity, 1, 5)
		.End()
		.AddGlue();
	return view;
}


BView*
EditWindow::_DisplayTab()
{
	BPopUpMenu* sizes = new BPopUpMenu("sizes");
	auto addSize = [&](const char* label, int width, int height) {
		BMessage* message = new BMessage(kMsgSizeChosen);
		message->AddInt32("width", width);
		message->AddInt32("height", height);
		BMenuItem* item = new BMenuItem(label, message);
		sizes->AddItem(item);
		return item;
	};
	BMenuItem* marked = addSize("Same as the window", 0, 0);
	bool found = fOriginal.matchWindow;
	BRect screen = BScreen(this).Frame();
	BString label;
	label.SetToFormat("This screen (%d × %d)", (int)screen.IntegerWidth() + 1,
		(int)screen.IntegerHeight() + 1);
	BMenuItem* whole = addSize(label, screen.IntegerWidth() + 1,
		screen.IntegerHeight() + 1);
	if (!found && fOriginal.width == screen.IntegerWidth() + 1
		&& fOriginal.height == screen.IntegerHeight() + 1) {
		marked = whole;
		found = true;
	}
	sizes->AddSeparatorItem();
	for (const auto& size : kSizes) {
		label.SetToFormat(size[0] == 3840 ? "%d × %d (4K)" : "%d × %d", size[0],
			size[1]);
		BMenuItem* item = addSize(label, size[0], size[1]);
		if (!found && fOriginal.width == size[0]
			&& fOriginal.height == size[1]) {
			marked = item;
			found = true;
		}
	}
	sizes->AddSeparatorItem();
	BMenuItem* custom = addSize("Custom", -1, -1);
	(found ? marked : custom)->SetMarked(true);
	fSize = new BMenuField("size", "Desktop size:", sizes);

	auto number = [](const char* name, const char* label, int value) {
		BTextControl* control = Field(name, label, std::to_string(value));
		for (uint32 c = 32; c < 256; c++) {
			if (c < '0' || c > '9')
				control->TextView()->DisallowChar(c);
		}
		control->TextView()->SetMaxBytes(4);
		control->SetExplicitMinSize(BSize(control->StringWidth(label)
			+ control->StringWidth("000000") * 1.6f, B_SIZE_UNSET));
		return control;
	};
	fWidth = number("width", "Width:", fOriginal.width);
	fHeight = number("height", "Height:", fOriginal.height);

	fScaleToFit = Box("scale", "Scale to fit the window",
		fOriginal.scaleToFit);

	BPopUpMenu* scales = new BPopUpMenu("scales");
	bool scaleFound = false;
	for (int scale : kTextScales) {
		BMessage* message = new BMessage(kMsgChanged);
		message->AddInt32("scale", scale);
		label.SetToFormat("%d%%", scale);
		BMenuItem* item = new BMenuItem(label, message);
		scales->AddItem(item);
		if (scale == fOriginal.textScale) {
			item->SetMarked(true);
			scaleFound = true;
		}
	}
	if (!scaleFound)
		scales->ItemAt(0)->SetMarked(true);
	fTextScale = new BMenuField("textscale", "Size of text and controls:", scales);
	fTextScale->SetToolTip("Windows applies this when you log in. A desktop that "
		"is larger than this screen is easier to read with 150% or more.");
	fFullScreen = Box("fullscreen", "Start in full screen", fOriginal.fullScreen);

	BView* view = new BView("Display", 0);
	BLayoutBuilder::Group<>(view, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
			.AddMenuField(fSize, 0, 0, B_ALIGN_RIGHT)
			.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING, 1, 1)
				.Add(fWidth)
				.Add(fHeight)
			.End()
			.Add(fScaleToFit, 1, 2)
			.AddMenuField(fTextScale, 0, 3, B_ALIGN_RIGHT)
			.Add(fFullScreen, 1, 4)
		.End()
		.AddGlue();
	return view;
}


BView*
EditWindow::_SharingTab()
{
	fShareText = Box("sharetext", "Copy and paste text", fOriginal.shareText);
	fShareFiles = Box("sharefiles", "Copy and paste files",
		fOriginal.shareFiles);

	BPopUpMenu* layouts = new BPopUpMenu("layouts");
	auto add = [&](const char* label, uint32 id) {
		BMessage* message = new BMessage(kMsgChanged);
		message->AddInt32("layout", id);
		BMenuItem* item = new BMenuItem(label, message);
		item->SetMarked(id == fOriginal.keyboardLayout);
		layouts->AddItem(item);
	};
	add("Same as my keymap", 0);
	layouts->AddSeparatorItem();
	for (const KeyboardLayout* layout = kKeyboardLayouts; layout->name != NULL;
			layout++)
		add(layout->name, layout->id);
	if (layouts->FindMarked() == NULL)
		layouts->ItemAt(0)->SetMarked(true);
	fKeyboard = new BMenuField("keyboard", "Keyboard layout:", layouts);

	BView* view = new BView("Sharing", 0);
	BLayoutBuilder::Group<>(view, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(fShareText)
		.Add(fShareFiles)
		.AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
			.AddMenuField(fKeyboard, 0, 0)
		.End()
		.AddGlue();
	return view;
}


bool
EditWindow::_Collect(Connection& c) const
{
	c = fOriginal;
	if (!ParseAddress(fAddress->Text(), c.host, c.port))
		return false;
	c.name = BString(fName->Text()).Trim().String();
	c.user = BString(fUser->Text()).Trim().String();
	int32 width = MarkedValue(fSize, "width");
	c.matchWindow = width == 0;
	if (width > 0) {
		c.width = width;
		c.height = MarkedValue(fSize, "height");
	} else if (width < 0) {
		c.width = atoi(fWidth->Text());
		c.height = atoi(fHeight->Text());
	}
	c.scaleToFit = fScaleToFit->Value() == B_CONTROL_ON;
	c.textScale = MarkedValue(fTextScale, "scale");
	c.fullScreen = fFullScreen->Value() == B_CONTROL_ON;
	c.allowOldSecurity = fOldSecurity->Value() == B_CONTROL_ON;
	c.shareText = fShareText->Value() == B_CONTROL_ON;
	c.shareFiles = fShareFiles->Value() == B_CONTROL_ON;
	c.keyboardLayout = MarkedValue(fKeyboard, "layout");
	return true;
}


void
EditWindow::_Update()
{
	Connection c;
	bool valid = _Collect(c);
	const char* hint = " ";

	int32 width = MarkedValue(fSize, "width");
	bool custom = width < 0;
	fWidth->SetEnabled(custom);
	fHeight->SetEnabled(custom);
	fScaleToFit->SetEnabled(width != 0);
	if (valid && custom && (c.width < kMinDesktopSize || c.height
			< kMinDesktopSize || c.width > kMaxDesktopSize
			|| c.height > kMaxDesktopSize)) {
		valid = false;
		hint = "A desktop can have 200 to 8192 pixels each way.";
	} else if (!valid && fAddress->TextLength() > 0)
		hint = "This is not a valid name or address.";

	// A saved password belongs to one computer and user.
	bool save = fSavePassword->Value() == B_CONTROL_ON;
	bool keeps = fHasPassword && valid && c.host == fOriginal.host
		&& c.port == fOriginal.port && c.user == fOriginal.user;
	fPassword->SetEnabled(save);
	if (valid && save && c.user.empty()) {
		valid = false;
		hint = "A saved password needs a user name.";
	} else if (valid && save && fPassword->TextLength() == 0) {
		if (keeps)
			hint = "The saved password stays the same.";
		else {
			valid = false;
			hint = fHasPassword ? "Enter the password for this computer and user."
				: "Enter the password to save.";
		}
	}
	fSaveButton->SetEnabled(valid);
	if (strcmp(fHint->Text(), hint) != 0)
		fHint->SetText(hint);
}


void
EditWindow::_Save()
{
	Connection c;
	if (!_Collect(c))
		return;
	c.Validate();
	Vault& vault = my_app->Passwords();
	bool save = fSavePassword->Value() == B_CONTROL_ON;
	bool newPassword = save && fPassword->TextLength() > 0;
	if (newPassword && !vault.IsUnlocked()) {
		(new MasterPasswordWindow(vault.Exists() ? MasterPasswordWindow::kUnlock
			: MasterPasswordWindow::kCreate, this, BMessage(kMsgUnlocked)))
			->Show();
		return;
	}

	Vault::Result result = Vault::kOk;
	if (newPassword) {
		std::string password = fPassword->Text();
		result = vault.Set(c, password);
		WipeString(password);
	} else if (!save && fHasPassword)
		result = vault.Remove(c.id);
	status_t status = result != Vault::kOk ? B_ERROR
		: my_app->Connections().Save(c);
	if (status != B_OK) {
		BAlert* alert = new BAlert("", "The connection could not be saved. Check "
			"that the disk is not full or read-only.", "OK", NULL, NULL,
			B_WIDTH_AS_USUAL, B_STOP_ALERT);
		alert->Go(NULL);
		return;
	}
	BMessage changed(kMsgConnectionsChanged);
	changed.AddString("select", c.id.c_str());
	be_app->PostMessage(&changed);
	Quit();
}


void
EditWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgSizeChosen:
			if (message->GetInt32("width", 0) > 0) {
				BString text;
				text << message->GetInt32("width", 0);
				fWidth->SetText(text);
				text = "";
				text << message->GetInt32("height", 0);
				fHeight->SetText(text);
			}
			_Update();
			break;
		case kMsgChanged:
			_Update();
			break;
		case kMsgSave:
			_Save();
			break;
		case kMsgUnlocked:
			if (message->GetBool("ok", false))
				_Save();
			break;
		case kMsgCancel:
			PostMessage(B_QUIT_REQUESTED);
			break;
		default:
			BWindow::MessageReceived(message);
			break;
	}
}
