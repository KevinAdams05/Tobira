/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "SessionWindow.h"

#include <Alert.h>
#include <Beep.h>
#include <Button.h>
#include <Clipboard.h>
#include <GroupView.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include <MenuBar.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Screen.h>
#include <ScrollBar.h>
#include <String.h>
#include <StringView.h>

#include <string.h>

#include "App.h"
#include "EditWindow.h"
#include "FileClipboard.h"
#include "PasswordWindows.h"
#include "RemoteView.h"
#include "Transfer.h"

enum {
	kMsgBegin = 'bgin',
	kMsgUnlocked = 'unlk',
	kMsgLogin = 'logn',
	kMsgSaveUnlocked = 'svun',
	kMsgCertificate = 'cert',
	kMsgCertificateDone = 'crtd',
	kMsgOldSecurity = 'olds',
	kMsgConnected = 'cntd',
	kMsgPainted = 'pntd',
	kMsgPointer = 'pntr',
	kMsgEnded = 'endd',
	kMsgText = 'text',
	kMsgFilesOffered = 'fofr',
	kMsgFilesProgress = 'fprg',
	kMsgFilesDone = 'fdon',
	kMsgClipboardError = 'frfs',
	kMsgGetFiles = 'fget',
	kMsgCancelFiles = 'fcnl',
	kMsgHideInfo = 'hinf',
	kMsgSaveConnection = 'svcn',
	kMsgDisconnect = 'dscn',
	kMsgFullScreen = 'full',
	kMsgScale = 'scal',
	kMsgSendKeys = 'keys',
	kMsgTopEdge = 'edge'
};

static const bigtime_t kInfoTime = 6000000;
static const bigtime_t kTopEdgeDelay = 700000;
static const uint32 kEnterKey = 0x47;


SessionWindow::SessionWindow(const Connection& connection)
	:
	BWindow(BRect(0, 0, 1023, 767), connection.Title().c_str(), B_TITLED_WINDOW,
		B_ASYNCHRONOUS_CONTROLS),
	fConnection(connection),
	fState(kIdle),
	fSaveLogin(false),
	fOldSecurityOnce(false),
	fInfoShown(false),
	fScaleToFit(connection.matchWindow || connection.scaleToFit),
	fFullScreen(false),
	fMenuShown(true),
	fIgnoreKeys(false),
	fOwnClipboard(0),
	fFilesOffered(false),
	fOfferWaits(false),
	fCertificateAnswer(-1),
	fClosing(false)
{
	my_app->SessionOpened();
	fMenuBar = _MakeMenu();
	fView = new RemoteView();
	BScrollBar* horizontal = new BScrollBar("horizontal", fView, 0, 0,
		B_HORIZONTAL);
	BScrollBar* vertical = new BScrollBar("vertical", fView, 0, 0, B_VERTICAL);

	fInfoText = new BStringView("info", "");
	fInfoText->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
	fInfoText->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	fInfoText->SetTruncation(B_TRUNCATE_END);
	fInfoButton = new BButton("infobutton", "", NULL);
	fInfoSecond = new BButton("infosecond", "", NULL);
	fInfoBar = new BGroupView(B_HORIZONTAL);
	BLayoutBuilder::Group<>(fInfoBar)
		.SetInsets(B_USE_SMALL_INSETS)
		.Add(fInfoText)
		.Add(fInfoSecond)
		.Add(fInfoButton);

	BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
		.Add(fMenuBar)
		.Add(fInfoBar)
		.AddGrid(0.0f, 0.0f)
			.Add(fView, 0, 0)
			.Add(vertical, 1, 0)
			.Add(horizontal, 0, 1)
		.End();
	fInfoBar->Hide();
	fView->SetScrollBars(horizontal, vertical);
	fView->SetScaleToFit(fScaleToFit);
	fView->MakeFocus(true);
	SetSizeLimits(320, 32767, 240, 32767);

	BRect screen = BScreen((BWindow*)this).Frame();
	BRect frame = LoadFrame(connection.id.empty() ? "session"
		: ("session " + connection.id).c_str());
	if (frame.IsValid()) {
		MoveTo(frame.LeftTop());
		ResizeTo(frame.Width(), frame.Height());
		MoveOnScreen();
	} else {
		ResizeTo(floorf(screen.Width() * 0.8f), floorf(screen.Height() * 0.8f));
		CenterOnScreen();
	}
	if (connection.fullScreen)
		_SetFullScreen(true);

	be_clipboard->StartWatching(BMessenger(this));
	PostMessage(kMsgBegin);
}


SessionWindow::~SessionWindow()
{
	be_clipboard->StopWatching(BMessenger(this));
	_StopSession();
	WipeString(fPassword);
	WipeString(fRetryPassword);
	// What is on the clipboard stays there until the next day.
	if (!fIncoming.empty())
		RemoveIncomingFolder(fIncoming);
	be_app->PostMessage(kMsgSessionClosed);
}


BMenuBar*
SessionWindow::_MakeMenu()
{
	BMenuBar* bar = new BMenuBar("menu");
	BMenu* menu = new BMenu("File");
	menu->AddItem(fSaveItem = new BMenuItem("Save connection" B_UTF8_ELLIPSIS,
		new BMessage(kMsgSaveConnection)));
	menu->AddSeparatorItem();
	menu->AddItem(fDisconnectItem = new BMenuItem("Disconnect",
		new BMessage(kMsgDisconnect)));
	menu->AddItem(new BMenuItem("Close", new BMessage(B_QUIT_REQUESTED)));
	bar->AddItem(menu);

	menu = new BMenu("View");
	menu->AddItem(fFullScreenItem = new BMenuItem("Full screen",
		new BMessage(kMsgFullScreen), B_ENTER, B_CONTROL_KEY));
	menu->AddItem(fScaleItem = new BMenuItem("Scale to fit",
		new BMessage(kMsgScale)));
	bar->AddItem(menu);

	fKeysMenu = new BMenu("Keys");
	static const struct {
		const char*	label;
		int32		keys[3];
	} kCombinations[] = {
		{ "Ctrl+Alt+Del", { 0x1d, 0x38, 0x153 } },
		{ "Windows key", { 0x15b, 0, 0 } },
		{ "Alt+Tab", { 0x38, 0x0f, 0 } },
		{ "Alt+F4", { 0x38, 0x3e, 0 } },
		{ "Ctrl+Esc", { 0x1d, 0x01, 0 } },
		{ "Print Screen", { 0x137, 0, 0 } },
	};
	for (const auto& combination : kCombinations) {
		BMessage* message = new BMessage(kMsgSendKeys);
		for (int32 key : combination.keys)
			message->AddInt32("key", key);
		fKeysMenu->AddItem(new BMenuItem(combination.label, message));
	}
	bar->AddItem(fKeysMenu);
	return bar;
}


// #pragma mark - from the session's threads


status_t
SessionWindow::_Send(BMessage& message)
{
	return BMessenger(this).SendMessage(&message, (BHandler*)NULL, 2000000);
}


void
SessionWindow::SessionConnected(int, int)
{
	BMessage message(kMsgConnected);
	_Send(message);
}


void
SessionWindow::SessionResized(int, int)
{
	// The next picture brings the new size.
}


void
SessionWindow::SessionPainted(const uint32_t* pixels, size_t stride, int width,
	int height, const std::vector<PixelRect>& changed)
{
	if (fView->Store(pixels, stride, width, height, changed)
		&& PostMessage(kMsgPainted) != B_OK)
		fView->RefreshFailed();
}


void
SessionWindow::SessionPointer(const uint32_t* pixels, int width, int height,
	int hotX, int hotY)
{
	BMessage message(kMsgPointer);
	message.AddInt32("width", width);
	message.AddInt32("height", height);
	message.AddInt32("x", hotX);
	message.AddInt32("y", hotY);
	if (pixels != NULL && width > 0 && height > 0) {
		message.AddData("pixels", B_RAW_TYPE, pixels, (size_t)width * height * 4,
			false);
	}
	_Send(message);
}


void
SessionWindow::SessionBell()
{
	beep();
}


CertificateAnswer
SessionWindow::SessionCertificate(const ServerCertificate& certificate)
{
	std::unique_lock<std::mutex> lock(fCertificateLock);
	if (fClosing)
		return kRejectCertificate;
	fCertificate = certificate;
	fCertificateAnswer = -1;
	BMessage message(kMsgCertificate);
	lock.unlock();
	if (_Send(message) != B_OK)
		return kRejectCertificate;
	lock.lock();
	fCertificateAnswered.wait(lock,
		[this] { return fCertificateAnswer >= 0 || fClosing; });
	return fClosing ? kRejectCertificate : (CertificateAnswer)fCertificateAnswer;
}


void
SessionWindow::SessionEnded(EndReason reason, const std::string& text)
{
	BMessage message(kMsgEnded);
	message.AddInt32("reason", reason);
	message.AddString("text", text.c_str());
	_Send(message);
}


void
SessionWindow::SessionText(const std::string& text)
{
	BMessage message(kMsgText);
	message.AddData("text", B_RAW_TYPE, text.data(), text.size(), false);
	_Send(message);
}


void
SessionWindow::SessionFilesOffered(const FileOffer& offer)
{
	BMessage message(kMsgFilesOffered);
	message.AddUInt32("offer", offer.id);
	message.AddInt32("files", offer.files);
	message.AddInt32("items", offer.items);
	message.AddUInt64("bytes", offer.bytes);
	message.AddBool("size known", offer.sizeKnown);
	_Send(message);
}


void
SessionWindow::SessionFilesProgress(uint64_t done, uint64_t total)
{
	BMessage message(kMsgFilesProgress);
	message.AddUInt64("done", done);
	message.AddUInt64("total", total);
	_Send(message);
}


void
SessionWindow::SessionFilesDone(const std::vector<std::string>& paths,
	const std::string& error)
{
	BMessage message(kMsgFilesDone);
	for (const std::string& path : paths)
		message.AddString("path", path.c_str());
	message.AddString("error", error.c_str());
	_Send(message);
}


void
SessionWindow::SessionClipboardError(const std::string& error)
{
	BMessage message(kMsgClipboardError);
	message.AddString("error", error.c_str());
	_Send(message);
}


// #pragma mark - connecting


void
SessionWindow::_ShowDialog(BWindow* dialog)
{
	fDialog = BMessenger(dialog);
	dialog->Show();
}


// Finds the password, or asks for it.
void
SessionWindow::_Begin()
{
	fState = kIdle;
	// The user agreed to one connection. The network may be another one now.
	fOldSecurityOnce = false;
	_SetInfo(NULL);
	fView->SetStatus("");
	Vault& vault = my_app->Passwords();
	if (fConnection.id.empty() || !vault.Has(fConnection.id)) {
		_AskForLogin(NULL);
		return;
	}
	if (!vault.IsUnlocked()) {
		_ShowDialog(new MasterPasswordWindow(MasterPasswordWindow::kUnlock, this,
			BMessage(kMsgUnlocked)));
		return;
	}
	std::string password;
	if (vault.Get(fConnection, password) == Vault::kOk)
		_Start(password);
	else
		_AskForLogin("The saved password cannot be used.");
	WipeString(password);
}


void
SessionWindow::_AskForLogin(const char* error)
{
	_ShowDialog(new LoginWindow(fConnection, error, !fConnection.id.empty(), this,
		BMessage(kMsgLogin)));
}


void
SessionWindow::_Start(const std::string& password)
{
	_StopSession();
	{
		std::lock_guard<std::mutex> lock(fCertificateLock);
		fClosing = false;
	}
	Connection connection = fConnection;
	if (connection.keyboardLayout == 0)
		connection.keyboardLayout = CurrentKeyboardLayout();
	if (fOldSecurityOnce)
		connection.allowOldSecurity = true;
	// "password" may be this string.
	if (&password != &fRetryPassword) {
		WipeString(fRetryPassword);
		fRetryPassword = password;
	}
	int width, height;
	_DesktopSize(width, height);

	BString text;
	text.SetToFormat("Connecting to %s" B_UTF8_ELLIPSIS,
		fConnection.Address().c_str());
	fState = kConnecting;
	fView->SetStatus(text.String());
	_SetInfo(text, "Cancel", kMsgDisconnect);
	fSession.reset(new RdpSession(*this, SettingsFolder()));
	if (!fSession->Start(connection, password, width, height))
		_Ended(kEndedError, "The connection could not be started.");
}


// The password is not sent before this: the server did not get further than saying what
// it supports.
void
SessionWindow::_AskForOldSecurity()
{
	BString text;
	text.SetToFormat("“%s” offers only the old RDP encryption.\n\n"
		"It does not show which computer this really is. Somebody on the network could "
		"pretend to be it, and read your password and everything that you do.\n\n"
		"Connect only if you trust the network.", fConnection.Address().c_str());
	BAlert* alert = new BAlert("", text, "Cancel", "Connect anyway", NULL,
		B_WIDTH_AS_USUAL, B_WARNING_ALERT);
	alert->SetShortcut(0, B_ESCAPE);
	alert->SetDefaultButton(alert->ButtonAt(0));
	fDialog = BMessenger(alert);
	alert->Go(new BInvoker(new BMessage(kMsgOldSecurity), this));
}


// Waits for the session's thread, which may be waiting for an answer from here.
void
SessionWindow::_StopSession()
{
	if (fSession == NULL)
		return;
	fView->SetSession(NULL);
	{
		std::lock_guard<std::mutex> lock(fCertificateLock);
		fClosing = true;
	}
	fCertificateAnswered.notify_all();
	fSession->Stop();
	fSession.reset();
}


void
SessionWindow::_AnswerCertificate(CertificateAnswer answer)
{
	{
		std::lock_guard<std::mutex> lock(fCertificateLock);
		fCertificateAnswer = answer;
	}
	fCertificateAnswered.notify_all();
}


void
SessionWindow::_Ended(EndReason reason, const char* text)
{
	_StopSession();
	_ReleaseKeys();
	fState = kEnded;
	fFilesOffered = false;
	fOfferWaits = false;
	if (!fIncoming.empty()) {
		RemoveIncomingFolder(fIncoming);
		fIncoming = "";
	}
	if (fDialog.IsValid())
		fDialog.SendMessage(B_QUIT_REQUESTED);

	if (reason == kEndedOldSecurity && !fOldSecurityOnce
		&& !fConnection.allowOldSecurity) {
		_SetInfo(text, "Reconnect", kMsgBegin, "Close", B_QUIT_REQUESTED);
		fView->SetStatus("Not connected");
		_AskForOldSecurity();
		return;
	}
	WipeString(fRetryPassword);
	if (reason == kEndedLoginFailed) {
		WipeString(fPassword);
		fSaveLogin = false;
		fView->SetStatus("");
		_SetInfo(NULL);
		_AskForLogin(text);
		return;
	}
	if (reason == kEndedByUser || reason == kEndedCertificate) {
		PostMessage(B_QUIT_REQUESTED);
		return;
	}
	if (fFullScreen)
		_ShowMenu(true);
	fView->SetStatus("Disconnected");
	_SetInfo(text, "Reconnect", kMsgBegin, "Close", B_QUIT_REQUESTED);
}


// After the login worked, so that a wrong password is not saved.
void
SessionWindow::_SavePassword()
{
	if (!fSaveLogin)
		return;
	Vault& vault = my_app->Passwords();
	if (!vault.IsUnlocked()) {
		_ShowDialog(new MasterPasswordWindow(vault.Exists()
			? MasterPasswordWindow::kUnlock : MasterPasswordWindow::kCreate, this,
			BMessage(kMsgSaveUnlocked)));
		return;
	}
	fSaveLogin = false;

	// The connection may have been edited or deleted in the meantime.
	Connection saved;
	if (my_app->Connections().Find(fConnection.id, saved)) {
		saved.host = fConnection.host;
		saved.port = fConnection.port;
		saved.user = fConnection.user;
		if (vault.Set(saved, fPassword) != Vault::kOk
			|| my_app->Connections().Save(saved) != B_OK)
			_SetInfo("The password could not be saved.", "OK", kMsgHideInfo);
		be_app->PostMessage(kMsgConnectionsChanged);
	}
	WipeString(fPassword);
}


// #pragma mark - window


void
SessionWindow::_SetInfo(const char* text, const char* button, uint32 what,
	const char* second, uint32 secondWhat)
{
	fInfoTimer.reset();
	if (text != NULL) {
		fInfoText->SetText(text);
		fInfoText->SetToolTip(text);
		fInfoButton->SetLabel(button);
		fInfoButton->SetMessage(new BMessage(what));
		if (second != NULL) {
			fInfoSecond->SetLabel(second);
			fInfoSecond->SetMessage(new BMessage(secondWhat));
		}
		if ((second != NULL) == fInfoSecond->IsHidden(fInfoSecond)) {
			if (second != NULL)
				fInfoSecond->Show();
			else
				fInfoSecond->Hide();
		}
	}
	if ((text != NULL) != fInfoShown) {
		fInfoShown = text != NULL;
		if (fInfoShown)
			fInfoBar->Show();
		else
			fInfoBar->Hide();
	}
	fView->MakeFocus(true);
}


// The space for the remote desktop. A bar that is shown for a while does not count, or
// the remote desktop would change its size each time.
void
SessionWindow::_DesktopSize(int& width, int& height) const
{
	if (fFullScreen) {
		BRect screen = BScreen((BWindow*)this).Frame();
		width = screen.IntegerWidth() + 1;
		height = screen.IntegerHeight() + 1;
		return;
	}
	width = Bounds().IntegerWidth() + 1;
	height = Bounds().IntegerHeight()
		- (int)fMenuBar->PreferredSize().height;
}


void
SessionWindow::FrameResized(float width, float height)
{
	BWindow::FrameResized(width, height);
	if (fState == kConnected && fConnection.matchWindow) {
		int desktopWidth, desktopHeight;
		_DesktopSize(desktopWidth, desktopHeight);
		fSession->ResizeDesktop(desktopWidth, desktopHeight,
			fConnection.textScale);
	}
}


void
SessionWindow::_ShowMenu(bool show)
{
	if (show == fMenuShown)
		return;
	fMenuShown = show;
	if (show)
		fMenuBar->Show();
	else
		fMenuBar->Hide();
}


void
SessionWindow::_SetFullScreen(bool full)
{
	if (full == fFullScreen)
		return;
	fFullScreen = full;
	fEdgeTimer.reset();
	if (full) {
		fNormalFrame = Frame();
		BRect screen = BScreen((BWindow*)this).Frame();
		SetLook(B_NO_BORDER_WINDOW_LOOK);
		SetFlags(Flags() | B_NOT_RESIZABLE | B_NOT_MOVABLE);
		MoveTo(screen.LeftTop());
		ResizeTo(screen.Width(), screen.Height());
		_ShowMenu(fState == kEnded);
	} else {
		SetLook(B_TITLED_WINDOW_LOOK);
		SetFlags(Flags() & ~(B_NOT_RESIZABLE | B_NOT_MOVABLE));
		MoveTo(fNormalFrame.LeftTop());
		ResizeTo(fNormalFrame.Width(), fNormalFrame.Height());
		_ShowMenu(true);
	}
}


// In full screen, resting at the top edge shows the menu. Just touching it does not:
// that is where the buttons of remote windows are.
void
SessionWindow::_CheckTopEdge()
{
	if (!fFullScreen || fState != kConnected)
		return;
	BPoint where;
	uint32 buttons;
	fView->GetMouse(&where, &buttons, false);
	fView->ConvertToScreen(&where);
	where -= Frame().LeftTop();
	if (!fMenuShown) {
		if (where.y > 0 || buttons != 0)
			fEdgeTimer.reset();
		else if (fEdgeTimer == NULL) {
			BMessage message(kMsgTopEdge);
			fEdgeTimer.reset(new BMessageRunner(BMessenger(this), &message,
				kTopEdgeDelay, 1));
		}
	} else if (where.y > fMenuBar->Bounds().Height() * 2)
		_ShowMenu(false);
}


void
SessionWindow::WindowActivated(bool active)
{
	BWindow::WindowActivated(active);
	if (fState != kConnected)
		return;
	if (active)
		_SyncLocks();
	else
		_ReleaseKeys();
}


void
SessionWindow::MenusBeginning()
{
	_ReleaseKeys();
	bool running = fState == kConnected || fState == kConnecting;
	fSaveItem->SetEnabled(fConnection.id.empty());
	fDisconnectItem->SetEnabled(running);
	fKeysMenu->SetEnabled(fState == kConnected);
	fFullScreenItem->SetMarked(fFullScreen);
	fScaleItem->SetMarked(fScaleToFit);
}


bool
SessionWindow::QuitRequested()
{
	SaveFrame(fConnection.id.empty() ? "session"
		: ("session " + fConnection.id).c_str(),
		fFullScreen ? fNormalFrame : Frame());
	if (fDialog.IsValid())
		fDialog.SendMessage(B_QUIT_REQUESTED);
	// The end can take a moment if the other computer does not answer.
	if (!IsHidden())
		Hide();
	if (fSession != NULL)
		fSession->RequestStop();
	return true;
}


// #pragma mark - keyboard


void
SessionWindow::DispatchMessage(BMessage* message, BHandler* target)
{
	switch (message->what) {
		case B_KEY_DOWN:
		case B_KEY_UP:
		case B_UNMAPPED_KEY_DOWN:
		case B_UNMAPPED_KEY_UP:
		case B_MODIFIERS_CHANGED:
			// Before the window takes its shortcuts.
			if (_HandleKey(message))
				return;
			break;
		case B_MOUSE_MOVED:
			_CheckTopEdge();
			break;
	}
	BWindow::DispatchMessage(message, target);
}


bool
SessionWindow::_HandleKey(BMessage* message)
{
	const uint8_t* states;
	ssize_t size;
	if (fState != kConnected || CurrentFocus() != fView
		|| message->FindData("states", B_UINT8_TYPE, (const void**)&states, &size)
			!= B_OK || size != 16)
		return false;

	if (fIgnoreKeys) {
		for (ssize_t i = 0; i < size; i++) {
			if (states[i] != 0)
				return true;
		}
		fIgnoreKeys = false;
		return true;
	}

	uint32 key = message->GetInt32("key", 0);
	uint32 pressed = message->GetInt32("modifiers", 0);
	if (message->what == B_KEY_DOWN && key == kEnterKey
		&& (pressed & (B_CONTROL_KEY | B_COMMAND_KEY))
			== (B_CONTROL_KEY | B_COMMAND_KEY)) {
		_ReleaseKeys();
		fIgnoreKeys = true;
		_SetFullScreen(!fFullScreen);
		return true;
	}

	for (const KeyChange& change : fKeys.Update(states))
		fSession->SendKey(change.scancode, change.down);
	if ((message->what == B_KEY_DOWN || message->what == B_UNMAPPED_KEY_DOWN)
		&& message->GetInt32("be:key_repeat", 0) > 0) {
		uint32 scancode = ScancodeForKey(key);
		if (scancode != 0)
			fSession->SendKey(scancode, true);
	}
	if (message->what == B_MODIFIERS_CHANGED) {
		uint32 locks = B_CAPS_LOCK | B_NUM_LOCK | B_SCROLL_LOCK;
		if (((pressed ^ message->GetInt32("be:old_modifiers", pressed)) & locks)
				!= 0)
			_SyncLocks();
	}
	return true;
}


void
SessionWindow::_ReleaseKeys()
{
	for (const KeyChange& change : fKeys.ReleaseAll()) {
		if (fSession != NULL && fState == kConnected)
			fSession->SendKey(change.scancode, change.down);
	}
}


void
SessionWindow::_SyncLocks()
{
	uint32 state = modifiers();
	fSession->SendLocks((state & B_CAPS_LOCK) != 0, (state & B_NUM_LOCK) != 0,
		(state & B_SCROLL_LOCK) != 0);
}


// #pragma mark - clipboard


void
SessionWindow::_ClipboardChanged()
{
	if (fState != kConnected || ClipboardCount() == fOwnClipboard)
		return;
	std::vector<std::string> paths;
	std::string text;
	if (fConnection.shareFiles && ClipboardFiles(paths))
		fSession->OfferFiles(paths);
	else if (fConnection.shareText && ClipboardText(text))
		fSession->OfferText(text);
	else
		fSession->OfferNothing();
}


// Files that are not too large are fetched at once, so that Paste just works.
void
SessionWindow::_FilesOffered()
{
	if (!fIncoming.empty()) {
		fOfferWaits = true;		// one at a time
		return;
	}
	fOfferWaits = false;
	if (fAllowance.Take(fOffer)) {
		_FetchFiles();
		return;
	}
	fFilesOffered = true;
	BString text;
	text.SetToFormat(fOffer.files == 1 ? "%d file (%s) was copied on the remote "
		"computer." : "%d files (%s) were copied on the remote computer.",
		fOffer.files, fOffer.sizeKnown ? SizeText(fOffer.bytes).c_str()
			: "unknown size");
	_SetInfo(text, "Get files", kMsgGetFiles, "Ignore", kMsgHideInfo);
	// Another offer may arrive before the click does.
	fInfoButton->Message()->AddUInt32("offer", fOffer.id);
}


void
SessionWindow::_FetchFiles()
{
	fFilesOffered = false;
	fIncoming = NewIncomingFolder();
	if (fIncoming.empty()) {
		_SetInfo("There is no place to store the files.", "OK", kMsgHideInfo);
		return;
	}
	fSession->FetchFiles(fOffer.id, fIncoming);
	_SetInfo("Copying files" B_UTF8_ELLIPSIS, "Cancel", kMsgCancelFiles);
}


void
SessionWindow::_FilesDone(BMessage* message)
{
	std::vector<std::string> paths;
	const char* path;
	for (int32 i = 0; message->FindString("path", i, &path) == B_OK; i++)
		paths.push_back(path);
	BString error = message->GetString("error", "");
	std::string folder = fIncoming;
	fIncoming = "";
	if (!error.IsEmpty() || paths.empty()) {
		RemoveIncomingFolder(folder);
		if (fOfferWaits)
			_FilesOffered();
		else if (error.IsEmpty())
			_SetInfo(NULL);
		else
			_SetInfo(error, "OK", kMsgHideInfo);
		return;
	}
	fOwnClipboard = SetClipboardFiles(paths);
	// The files before these ones are not on the clipboard anymore, but Tracker may
	// still be copying them. They are removed on the next day.
	if (fOfferWaits) {
		_FilesOffered();
		return;
	}

	BString text;
	text.SetToFormat(paths.size() == 1 ? "%d item from the remote computer is ready "
		"to paste in Tracker." : "%d items from the remote computer are ready to "
		"paste in Tracker.", (int)paths.size());
	_SetInfo(text, "OK", kMsgHideInfo);
	BMessage hide(kMsgHideInfo);
	fInfoTimer.reset(new BMessageRunner(BMessenger(this), &hide, kInfoTime, 1));
}


void
SessionWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgBegin:
			if (fState == kIdle || fState == kEnded)
				_Begin();
			break;

		case kMsgUnlocked:
			if (message->GetBool("ok", false))
				_Begin();
			else
				_AskForLogin(NULL);
			break;

		case kMsgLogin:
			if (!message->GetBool("ok", false)) {
				PostMessage(B_QUIT_REQUESTED);
				break;
			}
			fConnection.user = message->GetString("user", "");
			fSaveLogin = message->GetBool("save", false);
			if (fSaveLogin)
				fPassword = message->GetString("password", "");
			_Start(message->GetString("password", ""));
			break;

		case kMsgSaveUnlocked:
			if (message->GetBool("ok", false))
				_SavePassword();
			else {
				fSaveLogin = false;
				WipeString(fPassword);
			}
			break;

		case kMsgCertificate:
		{
			std::unique_lock<std::mutex> lock(fCertificateLock);
			ServerCertificate certificate = fCertificate;
			lock.unlock();
			// A server can also send a connected session to another one.
			if (fState == kConnecting || fState == kConnected) {
				_ShowDialog(new CertificateWindow(certificate, this,
					BMessage(kMsgCertificateDone)));
			} else
				_AnswerCertificate(kRejectCertificate);
			break;
		}

		case kMsgCertificateDone:
			_AnswerCertificate((CertificateAnswer)message->GetInt32("decision",
				kRejectCertificate));
			break;

		case kMsgOldSecurity:
			if (fState != kEnded)
				break;
			if (message->GetInt32("which", 0) != 1) {
				PostMessage(B_QUIT_REQUESTED);
				break;
			}
			fOldSecurityOnce = true;
			_Start(fRetryPassword);
			break;

		case kMsgConnected:
			if (fState != kConnecting)
				break;
			fState = kConnected;
			WipeString(fRetryPassword);
			_SetInfo(NULL);
			fView->SetSession(fSession.get());
			_SyncLocks();
			_ClipboardChanged();
			// The window may have changed its size since Start().
			FrameResized(Bounds().Width(), Bounds().Height());
			_SavePassword();
			break;

		case kMsgPainted:
			fView->Refresh();
			break;

		case kMsgPointer:
		{
			int32 width = message->GetInt32("width", 0);
			int32 height = message->GetInt32("height", 0);
			const void* pixels = NULL;
			ssize_t size = 0;
			message->FindData("pixels", B_RAW_TYPE, &pixels, &size);
			if (pixels != NULL && size != (ssize_t)width * height * 4)
				break;
			fView->SetPointer((const uint32_t*)pixels, width, height,
				message->GetInt32("x", 0), message->GetInt32("y", 0));
			break;
		}

		case kMsgEnded:
			if (fState == kConnecting || fState == kConnected) {
				_Ended((EndReason)message->GetInt32("reason", kEndedError),
					message->GetString("text", ""));
			}
			break;

		case B_CLIPBOARD_CHANGED:
			_ClipboardChanged();
			break;

		case kMsgText:
		{
			const void* text;
			ssize_t size;
			if (message->FindData("text", B_RAW_TYPE, &text, &size) == B_OK) {
				fOwnClipboard = SetClipboardText(
					std::string((const char*)text, size));
			}
			fOfferWaits = false;
			if (fFilesOffered) {
				fFilesOffered = false;
				_SetInfo(NULL);
			}
			break;
		}

		case kMsgFilesOffered:
			if (fState != kConnected)
				break;
			fOffer.id = message->GetUInt32("offer", 0);
			fOffer.files = message->GetInt32("files", 0);
			fOffer.items = message->GetInt32("items", 0);
			fOffer.bytes = message->GetUInt64("bytes", 0);
			fOffer.sizeKnown = message->GetBool("size known", false);
			_FilesOffered();
			break;

		case kMsgGetFiles:
			if (fState == kConnected && fFilesOffered
				&& message->GetUInt32("offer", 0) == fOffer.id) {
				fAllowance.UserAgreed();
				_FetchFiles();
			}
			break;

		case kMsgCancelFiles:
			if (fState == kConnected)
				fSession->CancelFiles();
			break;

		case kMsgFilesProgress:
			if (!fIncoming.empty()) {
				BString text;
				text.SetToFormat("Copying files: %s of %s",
					SizeText(message->GetUInt64("done", 0)).c_str(),
					SizeText(message->GetUInt64("total", 0)).c_str());
				fInfoText->SetText(text);
			}
			break;

		case kMsgFilesDone:
			if (!fIncoming.empty())
				_FilesDone(message);
			break;

		case kMsgClipboardError:
			if (fState == kConnected && fIncoming.empty())
				_SetInfo(message->GetString("error", ""), "OK", kMsgHideInfo);
			break;

		case kMsgHideInfo:
			fFilesOffered = false;
			_SetInfo(NULL);
			break;

		case kMsgSaveConnection:
		{
			Connection connection = fConnection;
			connection.id = NewId();
			(new EditWindow(connection, true, this))->Show();
			break;
		}

		case kMsgDisconnect:
			PostMessage(B_QUIT_REQUESTED);
			break;

		case kMsgFullScreen:
			_SetFullScreen(!fFullScreen);
			break;

		case kMsgScale:
			fScaleToFit = !fScaleToFit;
			fView->SetScaleToFit(fScaleToFit);
			break;

		case kMsgSendKeys:
			if (fState == kConnected) {
				int32 key;
				int32 count = 0;
				while (message->FindInt32("key", count, &key) == B_OK && key != 0) {
					fSession->SendKey(key, true);
					count++;
				}
				while (count-- > 0)
					fSession->SendKey(message->GetInt32("key", count, 0), false);
			}
			break;

		case kMsgTopEdge:
			if (fEdgeTimer != NULL) {
				fEdgeTimer.reset();
				BPoint where;
				uint32 buttons;
				fView->GetMouse(&where, &buttons, false);
				fView->ConvertToScreen(&where);
				if (fFullScreen && where.y <= Frame().top && buttons == 0)
					_ShowMenu(true);
			}
			break;

		default:
			BWindow::MessageReceived(message);
			break;
	}
}
