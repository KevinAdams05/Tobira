/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef MAIN_WINDOW_H
#define MAIN_WINDOW_H

#include <Window.h>

#include "Connection.h"

class BButton;
class BListView;
class BMenuBar;
class BMenuItem;
class BStringView;
class BTextControl;

class MainWindow : public BWindow {
public:
							MainWindow();

	virtual	void			MessageReceived(BMessage* message);
	virtual	void			MenusBeginning();
	virtual	bool			QuitRequested();

private:
			void			_BuildMenu(BMenuBar* menuBar);
			void			_Reload(const char* select);
			bool			_Selected(Connection& connection) const;
			void			_Update();
			void			_Connect(const Connection& connection);
			void			_QuickConnect();
			void			_Delete(const std::string& id);

			BTextControl*	fAddress;
			BButton*		fQuick;
			BListView*		fList;
			BButton*		fNew;
			BButton*		fEdit;
			BButton*		fConnect;
			BMenuItem*		fEditItem;
			BMenuItem*		fDuplicateItem;
			BMenuItem*		fDeleteItem;
			BMenuItem*		fConnectItem;
			BMenuItem*		fLockItem;
			BMenuItem*		fChangeItem;
			BMenuItem*		fForgetItem;
};

#endif
