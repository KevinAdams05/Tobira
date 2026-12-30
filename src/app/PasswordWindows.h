/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef PASSWORD_WINDOWS_H
#define PASSWORD_WINDOWS_H

#include <Messenger.h>
#include <Window.h>

#include "Connection.h"
#include "RdpSession.h"

class BButton;
class BCheckBox;
class BStringView;
class BTextControl;

// A dialog that sends its answer to a window. It answers exactly once, also when it is
// closed, and it goes away with that window.
class DialogWindow : public BWindow {
public:
							DialogWindow(const char* title, BWindow* owner,
								const BMessage& answer);

	virtual	void			DispatchMessage(BMessage* message, BHandler* target);
	virtual	bool			QuitRequested();

protected:
			void			Answer(bool ok);	// closes the window
			void			ShowError(BStringView* view, const char* text);

			BMessage		fAnswer;

private:
			BMessenger		fOwner;
			bool			fAnswered;
};


// Asks for the master password, for a new one, or for both.
class MasterPasswordWindow : public DialogWindow {
public:
	enum Mode { kUnlock, kCreate, kChange };

							MasterPasswordWindow(Mode mode, BWindow* owner,
								const BMessage& answer);

	virtual	void			MessageReceived(BMessage* message);

private:
			void			_Update();
			void			_Apply();

			Mode			fMode;
			BTextControl*	fCurrent;
			BTextControl*	fNew;
			BTextControl*	fRepeat;
			BStringView*	fError;
			BButton*		fOk;
};


// Asks for the user and password of a computer. The answer has "user", "password", and
// "save".
class LoginWindow : public DialogWindow {
public:
							LoginWindow(const Connection& connection,
								const char* error, bool canSave, BWindow* owner,
								const BMessage& answer);

	virtual	void			MessageReceived(BMessage* message);

private:
			BTextControl*	fUser;
			BTextControl*	fPassword;
			BCheckBox*		fSave;
			BButton*		fOk;
};


// Shows a certificate that no authority vouches for. The answer has "decision".
class CertificateWindow : public DialogWindow {
public:
							CertificateWindow(
								const ServerCertificate& certificate,
								BWindow* owner, const BMessage& answer);

	virtual	void			MessageReceived(BMessage* message);
};

#endif
