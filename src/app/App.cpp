/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "App.h"

#include <AboutWindow.h>
#include <Alert.h>
#include <String.h>

#include <signal.h>
#include <stdio.h>
#include <string.h>

#include "MainWindow.h"
#include "SessionWindow.h"


App::App()
	:
	BApplication(kSignature),
	fPasswords(SettingsFolder() + "/passwords"),
	fMainWindow(NULL),
	fSessions(0),
	fQuitting(false)
{
	signal(SIGPIPE, SIG_IGN);
	fLoadStatus = fConnections.Load(fMovedTo);
	fPasswords.Load();
	RemoveOldIncomingFolders();
}


App::~App()
{
}


void
App::ReadyToRun()
{
	fMainWindow = new MainWindow();
	fMainWindow->Show();
	if (fLoadStatus == B_OK)
		return;
	BString text;
	text << "Your saved connections could not be read (" << strerror(fLoadStatus) << ").";
	if (!fMovedTo.empty())
		text << " The file was kept as " << fMovedTo.c_str() << ".";
	else
		text << " Tobira cannot save connections until this is fixed.";
	BAlert* alert = new BAlert("Tobira", text, "OK", NULL, NULL, B_WIDTH_AS_USUAL,
		B_WARNING_ALERT);
	alert->Go(NULL);
}


// A second start only brings the window to the front.
void
App::ArgvReceived(int32, char**)
{
	if (fMainWindow != NULL && fMainWindow->Lock()) {
		if (fMainWindow->IsHidden())
			fMainWindow->Show();
		if (fMainWindow->IsMinimized())
			fMainWindow->Minimize(false);
		fMainWindow->Activate();
		fMainWindow->Unlock();
	}
}


bool
App::QuitRequested()
{
	fQuitting = true;
	fQuitting = BApplication::QuitRequested();
	return fQuitting;
}


void
App::MessageReceived(BMessage* message)
{
	switch (message->what) {
		case B_SILENT_RELAUNCH:
			ArgvReceived(0, NULL);
			break;

		case kMsgConnect:
		{
			BMessage saved;
			Connection connection;
			if (message->FindMessage("connection", &saved) == B_OK
				&& ConnectionFromMessage(saved, connection) == B_OK)
				(new SessionWindow(connection))->Show();
			break;
		}

		case kMsgSessionClosed:
			// The main window was closed before, so this was the last one.
			if (--fSessions == 0 && fMainWindow->Lock()) {
				bool hidden = fMainWindow->IsHidden();
				fMainWindow->Unlock();
				if (hidden)
					PostMessage(B_QUIT_REQUESTED);
			}
			break;

		case kMsgConnectionsChanged:
			if (fMainWindow != NULL)
				fMainWindow->PostMessage(message);
			break;

		default:
			BApplication::MessageReceived(message);
			break;
	}
}


void
App::AboutRequested()
{
	BAboutWindow* about = new BAboutWindow("Tobira", kSignature);
	about->AddDescription("Remote desktop client for Windows computers.");
	about->AddText("Copyright © 2026 Kevin Adams");
	about->AddText("Distributed under the terms of the MIT License.");
	about->AddText("Uses FreeRDP, which is distributed under the terms of the "
		"Apache License 2.0, and OpenSSL.");
	about->Show();
}


int
main(int argc, char** argv)
{
	if (argc > 1) {
		if (strcmp(argv[1], "--version") == 0) {
			puts("Tobira " APP_VERSION);
			return 0;
		}
		bool help = strcmp(argv[1], "--help") == 0;
		fprintf(help ? stdout : stderr, "Usage: Tobira [--version]\n");
		return help ? 0 : 1;
	}

	App app;
	app.Run();
	return 0;
}
