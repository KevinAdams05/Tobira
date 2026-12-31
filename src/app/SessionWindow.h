/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef SESSION_WINDOW_H
#define SESSION_WINDOW_H

#include <Messenger.h>
#include <Window.h>

#include <condition_variable>
#include <memory>
#include <mutex>

#include "Connection.h"
#include "Keys.h"
#include "RdpSession.h"
#include "Transfer.h"

class BButton;
class BGroupView;
class BMenu;
class BMenuBar;
class BMenuItem;
class BMessageRunner;
class BStringView;
class RemoteView;

// One remote desktop, from asking for the password to the end of the connection.
class SessionWindow : public BWindow, private SessionListener {
public:
							SessionWindow(const Connection& connection);
	virtual					~SessionWindow();

	virtual	void			DispatchMessage(BMessage* message, BHandler* target);
	virtual	void			MessageReceived(BMessage* message);
	virtual	void			FrameResized(float width, float height);
	virtual	void			WindowActivated(bool active);
	virtual	void			MenusBeginning();
	virtual	bool			QuitRequested();

private:
	enum State { kIdle, kConnecting, kConnected, kEnded };

	// SessionListener, in the session's threads.
	virtual	void			SessionConnected(int width, int height);
	virtual	void			SessionResized(int width, int height);
	virtual	void			SessionPainted(const uint32_t* pixels, size_t stride,
								int width, int height,
								const std::vector<PixelRect>& changed);
	virtual	void			SessionPointer(const uint32_t* pixels, int width,
								int height, int hotX, int hotY);
	virtual	void			SessionBell();
	virtual	CertificateAnswer SessionCertificate(
								const ServerCertificate& certificate);
	virtual	void			SessionEnded(EndReason reason,
								const std::string& text);
	virtual	void			SessionText(const std::string& text);
	virtual	void			SessionFilesOffered(const FileOffer& offer);
	virtual	void			SessionFilesProgress(uint64_t done, uint64_t total);
	virtual	void			SessionFilesDone(
								const std::vector<std::string>& paths,
								const std::string& error);
	virtual	void			SessionClipboardError(const std::string& error);

			status_t		_Send(BMessage& message);

			BMenuBar*		_MakeMenu();
			void			_Begin();
			void			_AskForLogin(const char* error);
			void			_Start(const std::string& password);
			void			_StopSession();
			void			_Ended(EndReason reason, const char* text);
			void			_SavePassword();
			void			_ShowDialog(BWindow* dialog);
			void			_AskForOldSecurity();
			void			_AnswerCertificate(CertificateAnswer answer);

			void			_SetInfo(const char* text, const char* button = NULL,
								uint32 what = 0, const char* second = NULL,
								uint32 secondWhat = 0);
			void			_DesktopSize(int& width, int& height) const;
			void			_SetFullScreen(bool full);
			void			_ShowMenu(bool show);
			void			_CheckTopEdge();

			bool			_HandleKey(BMessage* message);
			void			_ReleaseKeys();
			void			_SyncLocks();

			void			_ClipboardChanged();
			void			_FilesOffered();
			void			_FetchFiles();
			void			_FilesDone(BMessage* message);

			Connection		fConnection;
			State			fState;
			std::unique_ptr<RdpSession> fSession;
			std::string		fPassword;		// until it was saved
			bool			fSaveLogin;
			std::string		fRetryPassword;	// until it is connected
			bool			fOldSecurityOnce;
			BMessenger		fDialog;

			BMenuBar*		fMenuBar;
			BMenuItem*		fSaveItem;
			BMenuItem*		fDisconnectItem;
			BMenuItem*		fFullScreenItem;
			BMenuItem*		fScaleItem;
			BMenu*			fKeysMenu;
			BGroupView*		fInfoBar;
			BStringView*	fInfoText;
			BButton*		fInfoButton;
			BButton*		fInfoSecond;
			bool			fInfoShown;
			std::unique_ptr<BMessageRunner> fInfoTimer;
			RemoteView*		fView;

			bool			fScaleToFit;
			bool			fFullScreen;
			bool			fMenuShown;
			BRect			fNormalFrame;
			std::unique_ptr<BMessageRunner> fEdgeTimer;

			KeyTracker		fKeys;
			bool			fIgnoreKeys;	// until all of them are released

			uint32			fOwnClipboard;
			FileOffer		fOffer;			// the last one
			bool			fFilesOffered;	// the user is being asked
			bool			fOfferWaits;	// for the end of the current copy
			FetchAllowance	fAllowance;
			std::string		fIncoming;		// being filled

			std::mutex		fCertificateLock;
			std::condition_variable fCertificateAnswered;
			ServerCertificate fCertificate;
			int				fCertificateAnswer;	// -1 while it is open
			bool			fClosing;
};

#endif
