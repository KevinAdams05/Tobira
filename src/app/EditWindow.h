/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef EDIT_WINDOW_H
#define EDIT_WINDOW_H

#include <Window.h>

#include "Connection.h"

class BButton;
class BCheckBox;
class BMenuField;
class BStringView;
class BTextControl;

// Makes or changes a saved connection.
class EditWindow : public BWindow {
public:
							EditWindow(const Connection& connection, bool isNew,
								BWindow* near);

	virtual	void			MessageReceived(BMessage* message);

private:
			BView*			_ComputerTab();
			BView*			_DisplayTab();
			BView*			_SharingTab();
			void			_Update();
			bool			_Collect(Connection& connection) const;
			void			_Save();

			Connection		fOriginal;
			bool			fIsNew;
			bool			fHasPassword;

			BTextControl*	fName;
			BTextControl*	fAddress;
			BTextControl*	fUser;
			BCheckBox*		fSavePassword;
			BTextControl*	fPassword;
			BCheckBox*		fOldSecurity;
			BMenuField*		fSize;
			BTextControl*	fWidth;
			BTextControl*	fHeight;
			BCheckBox*		fScaleToFit;
			BMenuField*		fTextScale;
			BCheckBox*		fFullScreen;
			BCheckBox*		fShareText;
			BCheckBox*		fShareFiles;
			BMenuField*		fKeyboard;
			BStringView*	fHint;
			BButton*		fSaveButton;
};

#endif
