/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "MainWindow.h"

#include <Alert.h>
#include <Button.h>
#include <ControlLook.h>
#include <LayoutBuilder.h>
#include <ListItem.h>
#include <ListView.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <ScrollView.h>
#include <String.h>
#include <TextControl.h>

#include "App.h"
#include "EditWindow.h"
#include "PasswordWindows.h"

enum {
	kMsgNew = 'newc',
	kMsgEdit = 'edit',
	kMsgDuplicate = 'dupl',
	kMsgDelete = 'delt',
	kMsgReallyDelete = 'rdel',
	kMsgOpen = 'open',
	kMsgQuick = 'quic',
	kMsgSelected = 'slct',
	kMsgAddress = 'addr',
	kMsgLock = 'lock',
	kMsgChange = 'chmp',
	kMsgForget = 'frgt',
	kMsgReallyForget = 'rfrg',
	kMsgIgnore = 'ignr'
};


// The name, and below it the user and computer.
class ConnectionItem : public BListItem {
public:
	ConnectionItem(const Connection& connection)
		:
		fConnection(connection)
	{
	}

	const Connection& Get() const { return fConnection; }

	virtual void Update(BView* owner, const BFont* font)
	{
		BListItem::Update(owner, font);
		font_height height;
		font->GetHeight(&height);
		fAscent = ceilf(height.ascent);
		fLine = ceilf(height.ascent + height.descent + height.leading);
		fSpace = be_control_look->DefaultLabelSpacing();
		SetHeight(fLine * 2 + fSpace * 1.5);
	}

	virtual void DrawItem(BView* owner, BRect frame, bool)
	{
		rgb_color background = ui_color(IsSelected()
			? B_LIST_SELECTED_BACKGROUND_COLOR : B_LIST_BACKGROUND_COLOR);
		rgb_color text = ui_color(IsSelected()
			? B_LIST_SELECTED_ITEM_TEXT_COLOR : B_LIST_ITEM_TEXT_COLOR);
		owner->SetLowColor(background);
		owner->FillRect(frame, B_SOLID_LOW);

		BFont font;
		owner->GetFont(&font);
		BFont bold(font);
		bold.SetFace(B_BOLD_FACE);
		BString line(fConnection.Title().c_str());
		float width = frame.Width() - 2 * fSpace;
		float left = frame.left + fSpace;
		float top = frame.top + fSpace * 0.75;
		bold.TruncateString(&line, B_TRUNCATE_END, width);
		owner->SetFont(&bold);
		owner->SetHighColor(text);
		owner->DrawString(line, BPoint(left, top + fAscent));

		line = fConnection.user.c_str();
		if (!line.IsEmpty())
			line << " on ";
		line << fConnection.Address().c_str();
		font.TruncateString(&line, B_TRUNCATE_END, width);
		owner->SetFont(&font);
		owner->SetHighColor(mix_color(text, background, 80));
		owner->DrawString(line, BPoint(left, top + fLine + fAscent));
	}

private:
	Connection	fConnection;
	float		fAscent = 0;
	float		fLine = 0;
	float		fSpace = 0;
};


class ConnectionView : public BListView {
public:
	ConnectionView()
		:
		BListView("connections", B_SINGLE_SELECTION_LIST, B_WILL_DRAW
			| B_NAVIGABLE | B_FRAME_EVENTS | B_FULL_UPDATE_ON_RESIZE)
	{
	}

	virtual ~ConnectionView()
	{
		Clear();
	}

	void Clear()
	{
		for (int32 i = CountItems(); i-- > 0;)
			delete RemoveItem(i);
	}

	virtual void Draw(BRect update)
	{
		BListView::Draw(update);
		if (CountItems() > 0)
			return;
		const char* text = "Click “New” to save a connection";
		BRect bounds = Bounds();
		font_height height;
		GetFontHeight(&height);
		SetLowUIColor(B_LIST_BACKGROUND_COLOR);
		SetHighColor(mix_color(ui_color(B_LIST_ITEM_TEXT_COLOR),
			ui_color(B_LIST_BACKGROUND_COLOR), 110));
		DrawString(text, BPoint((bounds.Width() - StringWidth(text)) / 2,
			(bounds.Height() + height.ascent) / 2));
	}

	virtual void KeyDown(const char* bytes, int32 count)
	{
		if (bytes[0] == B_DELETE)
			Window()->PostMessage(kMsgDelete);
		else
			BListView::KeyDown(bytes, count);
	}
};


MainWindow::MainWindow()
	:
	BWindow(BRect(0, 0, 420, 380), "Tobira", B_TITLED_WINDOW,
		B_AUTO_UPDATE_SIZE_LIMITS | B_ASYNCHRONOUS_CONTROLS)
{
	BMenuBar* menuBar = new BMenuBar("menu");
	_BuildMenu(menuBar);

	fAddress = new BTextControl("address", "Computer:", "", NULL);
	fAddress->SetModificationMessage(new BMessage(kMsgAddress));
	fAddress->SetToolTip("Connect once, without saving. A name or IP address, "
		"with a port if it is not 3389.");
	fQuick = new BButton("quick", "Connect", new BMessage(kMsgQuick));
	fAddress->SetMessage(new BMessage(kMsgQuick));

	fList = new ConnectionView();
	fList->SetSelectionMessage(new BMessage(kMsgSelected));
	fList->SetInvocationMessage(new BMessage(kMsgOpen));
	BScrollView* scroller = new BScrollView("scroller", fList, 0, false, true);
	fList->SetExplicitMinSize(BSize(be_plain_font->StringWidth("M") * 26,
		be_plain_font->Size() * 14));

	fNew = new BButton("new", "New" B_UTF8_ELLIPSIS, new BMessage(kMsgNew));
	fEdit = new BButton("edit", "Edit" B_UTF8_ELLIPSIS, new BMessage(kMsgEdit));
	fConnect = new BButton("connect", "Connect", new BMessage(kMsgOpen));

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(menuBar)
		.AddGroup(B_VERTICAL)
			.SetInsets(B_USE_WINDOW_INSETS)
			.AddGroup(B_HORIZONTAL)
				.Add(fAddress)
				.Add(fQuick)
			.End()
			.Add(scroller)
			.AddGroup(B_HORIZONTAL)
				.Add(fNew)
				.Add(fEdit)
				.AddGlue()
				.Add(fConnect)
			.End()
		.End();

	_Reload(NULL);
	if (fList->CountItems() > 0) {
		fList->Select(0);
		fList->MakeFocus(true);
	} else
		fAddress->MakeFocus(true);
	_Update();

	BRect frame = LoadFrame("main");
	if (frame.IsValid()) {
		MoveTo(frame.LeftTop());
		ResizeTo(frame.Width(), frame.Height());
		MoveOnScreen();
	} else
		CenterOnScreen();
}


void
MainWindow::_BuildMenu(BMenuBar* menuBar)
{
	BMenu* menu = new BMenu("File");
	menu->AddItem(new BMenuItem("New connection" B_UTF8_ELLIPSIS,
		new BMessage(kMsgNew), 'N'));
	menu->AddItem(fConnectItem = new BMenuItem("Connect", new BMessage(kMsgOpen),
		'O'));
	menu->AddSeparatorItem();
	BMenuItem* about = new BMenuItem("About Tobira",
		new BMessage(B_ABOUT_REQUESTED));
	about->SetTarget(be_app);
	menu->AddItem(about);
	menu->AddSeparatorItem();
	BMenuItem* quit = new BMenuItem("Quit", new BMessage(B_QUIT_REQUESTED), 'Q');
	quit->SetTarget(be_app);
	menu->AddItem(quit);
	menuBar->AddItem(menu);

	menu = new BMenu("Edit");
	menu->AddItem(fEditItem = new BMenuItem("Edit connection" B_UTF8_ELLIPSIS,
		new BMessage(kMsgEdit), 'E'));
	menu->AddItem(fDuplicateItem = new BMenuItem("Duplicate",
		new BMessage(kMsgDuplicate), 'D'));
	menu->AddItem(fDeleteItem = new BMenuItem("Delete" B_UTF8_ELLIPSIS,
		new BMessage(kMsgDelete)));
	menuBar->AddItem(menu);

	menu = new BMenu("Passwords");
	menu->AddItem(fLockItem = new BMenuItem("Lock now", new BMessage(kMsgLock),
		'L'));
	menu->AddItem(fChangeItem = new BMenuItem("Change master password"
		B_UTF8_ELLIPSIS, new BMessage(kMsgChange)));
	menu->AddSeparatorItem();
	menu->AddItem(fForgetItem = new BMenuItem("Delete all saved passwords"
		B_UTF8_ELLIPSIS, new BMessage(kMsgForget)));
	menuBar->AddItem(menu);
}


void
MainWindow::MenusBeginning()
{
	Vault& vault = my_app->Passwords();
	fLockItem->SetEnabled(vault.IsUnlocked());
	fChangeItem->SetEnabled(vault.Exists());
	fForgetItem->SetEnabled(vault.Exists());
}


void
MainWindow::_Reload(const char* select)
{
	Connection selected;
	std::string id;
	if (select != NULL)
		id = select;
	else if (_Selected(selected))
		id = selected.id;
	((ConnectionView*)fList)->Clear();
	for (const Connection& connection : my_app->Connections().All()) {
		fList->AddItem(new ConnectionItem(connection));
		if (connection.id == id)
			fList->Select(fList->CountItems() - 1);
	}
	fList->ScrollToSelection();
	fList->Invalidate();
	_Update();
}


bool
MainWindow::_Selected(Connection& connection) const
{
	ConnectionItem* item
		= (ConnectionItem*)fList->ItemAt(fList->CurrentSelection());
	if (item != NULL)
		connection = item->Get();
	return item != NULL;
}


void
MainWindow::_Update()
{
	bool selected = fList->CurrentSelection() >= 0;
	fEdit->SetEnabled(selected);
	fConnect->SetEnabled(selected);
	fEditItem->SetEnabled(selected);
	fDuplicateItem->SetEnabled(selected);
	fDeleteItem->SetEnabled(selected);
	fConnectItem->SetEnabled(selected);
	std::string host;
	uint16_t port;
	fQuick->SetEnabled(ParseAddress(fAddress->Text(), host, port));
}


void
MainWindow::_Connect(const Connection& connection)
{
	BMessage saved;
	ConnectionToMessage(connection, saved);
	BMessage message(kMsgConnect);
	message.AddMessage("connection", &saved);
	be_app->PostMessage(&message);
}


void
MainWindow::_QuickConnect()
{
	Connection connection;
	if (ParseAddress(fAddress->Text(), connection.host, connection.port))
		_Connect(connection);
}


void
MainWindow::_Delete(const std::string& id)
{
	my_app->Passwords().Remove(id);
	my_app->Connections().Remove(id);
	_Reload(NULL);
}


static void
Ask(BWindow* window, const BString& text, const char* action, BMessage* message)
{
	BAlert* alert = new BAlert("", text, action, "Cancel", NULL,
		B_WIDTH_AS_USUAL, B_WARNING_ALERT);
	alert->SetShortcut(1, B_ESCAPE);
	alert->Go(new BInvoker(message, window));
}


void
MainWindow::MessageReceived(BMessage* message)
{
	Connection connection;
	switch (message->what) {
		case kMsgNew:
			connection.id = NewId();
			(new EditWindow(connection, true, this))->Show();
			break;

		case kMsgEdit:
			if (_Selected(connection))
				(new EditWindow(connection, false, this))->Show();
			break;

		case kMsgDuplicate:
			if (_Selected(connection)) {
				// Without the password: it is sealed for the original.
				connection.id = NewId();
				connection.name = connection.Title() + " copy";
				my_app->Connections().Save(connection);
				_Reload(connection.id.c_str());
			}
			break;

		case kMsgDelete:
			if (_Selected(connection)) {
				BString text;
				text.SetToFormat("“%s” and its saved password will be deleted. "
					"This cannot be undone.", connection.Title().c_str());
				BMessage* really = new BMessage(kMsgReallyDelete);
				really->AddString("id", connection.id.c_str());
				Ask(this, text, "Delete", really);
			}
			break;

		case kMsgReallyDelete:
			if (message->GetInt32("which", 1) == 0)
				_Delete(message->GetString("id", ""));
			break;

		case kMsgOpen:
			if (_Selected(connection))
				_Connect(connection);
			break;

		case kMsgQuick:
			_QuickConnect();
			break;

		case kMsgSelected:
		case kMsgAddress:
			_Update();
			break;

		case kMsgConnectionsChanged:
			_Reload(message->GetString("select", NULL));
			if (message->HasString("select"))
				fList->MakeFocus(true);
			break;

		case kMsgLock:
			my_app->Passwords().Lock();
			break;

		case kMsgChange:
			(new MasterPasswordWindow(MasterPasswordWindow::kChange, this,
				BMessage(kMsgIgnore)))->Show();
			break;

		case kMsgForget:
			Ask(this, "All saved passwords and the master password will be "
				"deleted. The connections stay. This cannot be undone.",
				"Delete passwords", new BMessage(kMsgReallyForget));
			break;

		case kMsgReallyForget:
			if (message->GetInt32("which", 1) == 0)
				my_app->Passwords().DeleteAll();
			break;

		case kMsgIgnore:
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}


bool
MainWindow::QuitRequested()
{
	SaveFrame("main", Frame());
	if (my_app->IsQuitting())
		return true;
	// Open sessions go on. The app quits after the last one.
	if (my_app->CountSessions() > 0)
		Hide();
	else
		be_app->PostMessage(B_QUIT_REQUESTED);
	return false;
}
