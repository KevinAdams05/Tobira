/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef APP_H
#define APP_H

#include <Application.h>

#include <atomic>

#include "Storage.h"
#include "Vault.h"

#define kSignature "application/x-vnd.Tobira"

enum {
	kMsgConnect = 'conn',		// "connection", optional "password"
	kMsgSessionClosed = 'sscl',
	kMsgConnectionsChanged = 'cnch'
};

class App : public BApplication {
public:
							App();
							~App();

	virtual	void			ReadyToRun();
	virtual	void			MessageReceived(BMessage* message);
	virtual	void			AboutRequested();
	virtual	void			ArgvReceived(int32 argc, char** argv);
	virtual	bool			QuitRequested();

			// Both can be used from any thread.
			ConnectionList&	Connections() { return fConnections; }
			Vault&			Passwords() { return fPasswords; }

			void			SessionOpened() { fSessions++; }
			int				CountSessions() const { return fSessions; }
			bool			IsQuitting() const { return fQuitting; }

private:
			ConnectionList	fConnections;
			status_t		fLoadStatus;
			std::string		fMovedTo;
			Vault			fPasswords;
			BWindow*		fMainWindow;
			std::atomic<int> fSessions;
			std::atomic<bool> fQuitting;
};

#define my_app ((App*)be_app)

#endif
