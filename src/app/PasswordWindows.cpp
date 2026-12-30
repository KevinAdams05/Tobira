/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "PasswordWindows.h"

#include <Alert.h>
#include <Button.h>
#include <CheckBox.h>
#include <LayoutBuilder.h>
#include <String.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>

#include <ctype.h>
#include <math.h>
#include <string.h>

#include "App.h"

enum {
	kMsgOk = 'okay',
	kMsgCancel = 'cncl',
	kMsgChanged = 'chng',
	kMsgTrust = 'trst',
	kMsgTrustOnce = 'trs1'
};


static BTextControl*
PasswordControl(const char* name, const char* label)
{
	BTextControl* control = new BTextControl(name, label, "",
		new BMessage(kMsgChanged));
	control->SetModificationMessage(new BMessage(kMsgChanged));
	control->TextView()->HideTyping(true);
	control->SetExplicitMinSize(BSize(control->StringWidth("M") * 22,
		B_SIZE_UNSET));
	return control;
}


// The window would not make space for wrapped lines by itself.
static void
SetWrappedText(BTextView* view, const BString& text, float width)
{
	view->ResizeTo(width, 10);
	view->SetTextRect(BRect(0, 0, width, 10));
	view->SetText(text);
	view->SetExplicitSize(BSize(width,
		ceilf(view->TextHeight(0, view->CountLines() - 1)) + 2));
}


// Text that wraps, in the window's own color.
static BTextView*
TextBlock(const char* name, const BString& text, float widthInEms)
{
	float width = ceilf(be_plain_font->StringWidth("M") * widthInEms);
	BTextView* view = new BTextView(name);
	view->SetInsets(0, 0, 0, 0);
	view->MakeEditable(false);
	view->MakeSelectable(false);
	view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	rgb_color color = ui_color(B_PANEL_TEXT_COLOR);
	view->SetFontAndColor(be_plain_font, B_FONT_ALL, &color);
	SetWrappedText(view, text, width);
	return view;
}


static BStringView*
ErrorView()
{
	BStringView* view = new BStringView("error", " ");
	view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
	view->SetHighUIColor(B_FAILURE_COLOR);
	return view;
}


// #pragma mark - DialogWindow


DialogWindow::DialogWindow(const char* title, BWindow* owner,
	const BMessage& answer)
	:
	BWindow(BRect(0, 0, 100, 100), title, B_TITLED_WINDOW_LOOK,
		B_MODAL_SUBSET_WINDOW_FEEL, B_NOT_RESIZABLE | B_NOT_ZOOMABLE
			| B_NOT_MINIMIZABLE | B_ASYNCHRONOUS_CONTROLS
			| B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
	fAnswer(answer),
	fOwner(owner),
	fAnswered(false)
{
	AddToSubset(owner);
}


void
DialogWindow::DispatchMessage(BMessage* message, BHandler* target)
{
	// The answer cannot reach anybody after the owner is gone.
	if (!fOwner.IsValid() && message->what != B_QUIT_REQUESTED)
		PostMessage(B_QUIT_REQUESTED);
	BWindow::DispatchMessage(message, target);
}


bool
DialogWindow::QuitRequested()
{
	if (!fAnswered) {
		fAnswered = true;
		fAnswer.SetBool("ok", false);
		fOwner.SendMessage(&fAnswer);
	}
	return true;
}


void
DialogWindow::Answer(bool ok)
{
	if (fAnswered)
		return;
	fAnswered = true;
	fAnswer.SetBool("ok", ok);
	fOwner.SendMessage(&fAnswer);
	PostMessage(B_QUIT_REQUESTED);
}


void
DialogWindow::ShowError(BStringView* view, const char* text)
{
	view->SetText(text);
}


// #pragma mark - MasterPasswordWindow


MasterPasswordWindow::MasterPasswordWindow(Mode mode, BWindow* owner,
	const BMessage& answer)
	:
	DialogWindow(mode == kUnlock ? "Unlock saved passwords"
		: mode == kCreate ? "Choose a master password"
		: "Change master password", owner, answer),
	fMode(mode),
	fCurrent(NULL),
	fNew(NULL),
	fRepeat(NULL)
{
	BString text;
	if (mode == kUnlock) {
		text = "Enter the master password to use your saved passwords. They stay "
			"unlocked until you quit Tobira or lock them.";
	} else if (mode == kCreate) {
		text = "Tobira encrypts your saved passwords with a master password. It "
			"asks for it once each time you use Tobira. Nobody can recover it, so "
			"pick one that you will remember.";
	} else
		text = "Your saved passwords stay as they are.";

	fError = ErrorView();
	fOk = new BButton("ok", mode == kUnlock ? "Unlock"
		: mode == kCreate ? "Set password" : "Change password",
		new BMessage(kMsgOk));
	BButton* cancel = new BButton("cancel", "Cancel", new BMessage(kMsgCancel));

	BGridView* grid = new BGridView(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING);
	BLayoutBuilder::Grid<> fields(grid);
	int row = 0;
	auto add = [&](BTextControl* control) {
		fields.AddTextControl(control, 0, row++, B_ALIGN_RIGHT);
		return control;
	};
	if (mode != kCreate) {
		fCurrent = add(PasswordControl("current", mode == kUnlock
			? "Master password:" : "Current password:"));
	}
	if (mode != kUnlock) {
		fNew = add(PasswordControl("new", "New password:"));
		fRepeat = add(PasswordControl("repeat", "Repeat:"));
	}

	BLayoutBuilder::Group<>(this, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(TextBlock("text", text, 30))
		.Add(grid)
		.Add(fError)
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(cancel)
			.Add(fOk)
		.End();

	SetDefaultButton(fOk);
	(fCurrent != NULL ? fCurrent : fNew)->MakeFocus(true);
	_Update();
	CenterIn(owner->Frame());
}


void
MasterPasswordWindow::_Update()
{
	const char* error = " ";
	bool ok = fCurrent == NULL || fCurrent->TextLength() > 0;
	if (fNew != NULL) {
		bool isLong = BString(fNew->Text()).CountChars()
			>= (int32)Vault::kMinMasterLength;
		bool same = strcmp(fNew->Text(), fRepeat->Text()) == 0;
		if (!isLong && fNew->TextLength() > 0)
			error = "Use at least 8 characters.";
		else if (!same && fRepeat->TextLength() > 0)
			error = "The two passwords are different.";
		ok = ok && isLong && same;
	}
	fOk->SetEnabled(ok);
	ShowError(fError, error);
}


void
MasterPasswordWindow::_Apply()
{
	Vault& vault = my_app->Passwords();
	Vault::Result result;
	if (fMode == kUnlock)
		result = vault.Unlock(fCurrent->Text());
	else if (fMode == kCreate) {
		result = vault.Create(fNew->Text());
		// Another window may have set one while this one was open.
		if (result == Vault::kExists)
			result = vault.Unlock(fNew->Text());
	} else
		result = vault.ChangeMasterPassword(fCurrent->Text(), fNew->Text());

	switch (result) {
		case Vault::kOk:
			Answer(true);
			break;
		case Vault::kWrongPassword:
			if (fMode == kCreate) {
				ShowError(fError, "Another window has set a master password. "
					"Enter that one.");
				break;
			}
			fCurrent->SetText("");
			fCurrent->MakeFocus(true);
			UpdateIfNeeded();
			// SetText() sends kMsgChanged, which would clear the text again.
			PostMessage('wrng');
			break;
		case Vault::kFileError:
			ShowError(fError, "The passwords cannot be saved on this disk.");
			break;
		case Vault::kDamaged:
			ShowError(fError, "The file with the saved passwords is damaged.");
			break;
		default:
			ShowError(fError, "There is not enough free memory.");
			break;
	}
}


void
MasterPasswordWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgChanged:
			_Update();
			break;
		case 'wrng':
			ShowError(fError, "That is not the master password.");
			break;
		case kMsgOk:
			_Apply();
			break;
		case kMsgCancel:
			Answer(false);
			break;
		default:
			DialogWindow::MessageReceived(message);
			break;
	}
}


// #pragma mark - LoginWindow


LoginWindow::LoginWindow(const Connection& connection, const char* error,
	bool canSave, BWindow* owner, const BMessage& answer)
	:
	DialogWindow("Log in", owner, answer)
{
	BString text;
	text.SetToFormat("Log in to %s", connection.Title().c_str());
	BStringView* title = new BStringView("title", text);
	title->SetFont(be_bold_font);

	fUser = new BTextControl("user", "User name:", connection.user.c_str(),
		new BMessage(kMsgChanged));
	fUser->SetModificationMessage(new BMessage(kMsgChanged));
	fPassword = PasswordControl("password", "Password:");
	fSave = new BCheckBox("save", "Save the password", NULL);
	fOk = new BButton("ok", "Log in", new BMessage(kMsgOk));
	fOk->SetEnabled(!connection.user.empty());
	BButton* cancel = new BButton("cancel", "Cancel", new BMessage(kMsgCancel));
	BStringView* problem = ErrorView();
	problem->SetText(error != NULL ? error : " ");

	BLayoutBuilder::Group<>(this, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(title)
		.AddGrid(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
			.AddTextControl(fUser, 0, 0, B_ALIGN_RIGHT)
			.AddTextControl(fPassword, 0, 1, B_ALIGN_RIGHT)
			.Add(fSave, 1, 2)
		.End()
		.Add(problem)
		.AddGroup(B_HORIZONTAL)
			.AddGlue()
			.Add(cancel)
			.Add(fOk)
		.End();
	if (!canSave)
		fSave->Hide();

	SetDefaultButton(fOk);
	(connection.user.empty() ? fUser : fPassword)->MakeFocus(true);
	CenterIn(owner->Frame());
}


void
LoginWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgChanged:
			fOk->SetEnabled(fUser->TextLength() > 0);
			break;
		case kMsgOk:
			fAnswer.SetString("user", BString(fUser->Text()).Trim());
			fAnswer.SetString("password", fPassword->Text());
			fAnswer.SetBool("save", fSave->Value() == B_CONTROL_ON);
			Answer(true);
			break;
		case kMsgCancel:
			Answer(false);
			break;
		default:
			DialogWindow::MessageReceived(message);
			break;
	}
}


// #pragma mark - CertificateWindow


// Eight bytes per line, so that people can compare it.
static BString
FormatFingerprint(const std::string& fingerprint)
{
	BString text;
	int digits = 0;
	for (char c : fingerprint) {
		if (c == ':')
			continue;
		if (digits > 0 && digits % 16 == 0)
			text << "\n";
		else if (digits > 0 && digits % 2 == 0)
			text << " ";
		text << (char)toupper(c);
		digits++;
	}
	return text;
}


CertificateWindow::CertificateWindow(const ServerCertificate& certificate,
	BWindow* owner, const BMessage& answer)
	:
	DialogWindow(certificate.changed ? "The computer’s identity has changed"
		: "Unknown computer", owner, answer)
{
	BString text;
	if (certificate.changed) {
		text.SetToFormat("%s showed a different certificate than before. That "
			"happens after Windows is installed again, but it can also mean that "
			"another computer is pretending to be this one to get your password. "
			"Connect only if you know the reason.", certificate.host.c_str());
	} else {
		text.SetToFormat("Tobira cannot tell whether this is really %s, because "
			"the computer made its certificate itself. That is normal for "
			"Windows computers at home. To be sure, compare the fingerprint with "
			"the one on that computer.", certificate.host.c_str());
	}

	BTextView* fingerprint = TextBlock("fingerprint",
		FormatFingerprint(certificate.fingerprint), 36);
	rgb_color color = ui_color(B_PANEL_TEXT_COLOR);
	fingerprint->SetFontAndColor(be_fixed_font, B_FONT_ALL, &color);
	SetWrappedText(fingerprint, FormatFingerprint(certificate.fingerprint),
		ceilf(be_plain_font->StringWidth("M") * 36));
	fingerprint->MakeSelectable(true);

	BString issuedTo("Certificate for: ");
	issuedTo << certificate.subject.c_str();
	BStringView* subject = new BStringView("subject", issuedTo);
	subject->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
	subject->SetTruncation(B_TRUNCATE_END);

	BButton* cancel = new BButton("cancel", "Cancel", new BMessage(kMsgCancel));
	BButton* once = new BButton("once", "Connect once",
		new BMessage(kMsgTrustOnce));
	BButton* trust = new BButton("trust", certificate.changed
		? "Trust the new certificate" : "Always trust this computer",
		new BMessage(kMsgTrust));

	BLayoutBuilder::Group<>(this, B_VERTICAL)
		.SetInsets(B_USE_WINDOW_INSETS)
		.Add(TextBlock("text", text, 36))
		.Add(subject)
		.AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
			.Add(new BStringView(NULL, "SHA-256 fingerprint:"))
			.Add(fingerprint)
		.End()
		.AddGroup(B_HORIZONTAL)
			.Add(trust)
			.AddGlue()
			.Add(once)
			.Add(cancel)
		.End();

	// Cancel is the safe choice if the certificate changed.
	SetDefaultButton(certificate.changed ? cancel : once);
	CenterIn(owner->Frame());
}


void
CertificateWindow::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case kMsgTrust:
			fAnswer.SetInt32("decision", kTrustCertificate);
			Answer(true);
			break;
		case kMsgTrustOnce:
			fAnswer.SetInt32("decision", kTrustCertificateOnce);
			Answer(true);
			break;
		case kMsgCancel:
			Answer(false);
			break;
		default:
			DialogWindow::MessageReceived(message);
			break;
	}
}
