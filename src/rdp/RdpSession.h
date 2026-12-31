/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef RDP_SESSION_H
#define RDP_SESSION_H

#include <stdint.h>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Connection.h"
#include "Scaler.h"
#include "Transfer.h"

class RdpClipboard;
struct TobiraContext;
typedef struct s_disp_client_context DispClientContext;

struct ServerCertificate {
	std::string	host;
	uint16_t	port = 0;
	std::string	subject;
	std::string	issuer;
	std::string	fingerprint;	// SHA-256
	std::string	oldFingerprint;
	bool		changed = false;	// another one was trusted before
	bool		wrongName = false;	// it is for another computer
};

enum CertificateAnswer {
	kRejectCertificate = 0,
	kTrustCertificate = 1,
	kTrustCertificateOnce = 2
};

enum EndReason {
	kEndedByUser,		// here
	kEndedByServer,		// logged off, taken over by another client, and so on
	kEndedLoginFailed,	// ask for the password again
	kEndedCertificate,	// rejected here
	kEndedError,
	kEndedOldSecurity	// the server has only what Connection::allowOldSecurity allows
};

// Called from the session's threads, never with a lock of the session held.
class SessionListener {
public:
	virtual					~SessionListener() {}

	virtual	void			SessionConnected(int width, int height) = 0;
	virtual	void			SessionResized(int width, int height) = 0;
	// The picture is 32-bit BGRX. It is valid only during the call.
	virtual	void			SessionPainted(const uint32_t* pixels, size_t stride,
								int width, int height,
								const std::vector<PixelRect>& changed) = 0;
	// 32-bit BGRA. No pixels: hidden. Width 0: the system's own pointer.
	virtual	void			SessionPointer(const uint32_t* pixels, int width,
								int height, int hotX, int hotY) = 0;
	virtual	void			SessionBell() {}
	virtual	CertificateAnswer SessionCertificate(const ServerCertificate&) = 0;
	virtual	void			SessionEnded(EndReason reason,
								const std::string& text) = 0;

	virtual	void			SessionText(const std::string& text) = 0;
	// Files were copied on the remote computer. FetchFiles() gets them.
	virtual	void			SessionFilesOffered(const FileOffer& offer) = 0;
	virtual	void			SessionFilesProgress(uint64_t done,
								uint64_t total) = 0;
	// With an error text, nothing was put into the folder that is still there.
	virtual	void			SessionFilesDone(
								const std::vector<std::string>& paths,
								const std::string& error) = 0;
	// Something that was copied here or there cannot be passed on.
	virtual	void			SessionClipboardError(const std::string& error) = 0;
};

// One connection. It runs in a thread of its own; all calls return at once, except
// Stop() and the destructor, which wait for that thread.
class RdpSession {
public:
							RdpSession(SessionListener& listener,
								const std::string& settingsFolder);
							~RdpSession();

			bool			Start(const Connection& connection,
								const std::string& password, int width,
								int height);
			void			Stop();
			// Asks the session to end. SessionEnded() follows.
			void			RequestStop();

			void			SendKey(uint32_t scancode, bool down);
			void			SendLocks(bool caps, bool num, bool scroll);
			void			SendMouse(int x, int y);
			void			SendButton(int button, bool down, int x, int y);
				// 1 left, 2 right, 3 middle, 4 back, 5 forward
			void			SendWheel(double vertical, double horizontal);
				// in notches; positive is up and right

			void			ResizeDesktop(int width, int height, int textScale);

			void			OfferText(const std::string& text);
			void			OfferFiles(const std::vector<std::string>& paths);
			void			OfferNothing();
			// Ends with SessionFilesDone(). Fails if the offer is not the last one.
			void			FetchFiles(uint32_t offer, const std::string& folder);
			void			CancelFiles();

private:
	friend class RdpClipboard;
	friend struct TobiraContext;

			void			_Run();
			void			_Post(std::function<void()> call, int delay = 0);
			int				_RunPosted();
				// returns the time until the next one, or -1
			bool			_Configure();
			void			_SendResize();
			void			_FlushMouse();

			SessionListener& fListener;
			std::string		fSettingsFolder;
			Connection		fConnection;
			std::string		fPassword;
			int				fWidth;
			int				fHeight;

			TobiraContext*	fContext;
			std::unique_ptr<RdpClipboard> fClipboard;
			std::thread		fThread;
			std::atomic<bool> fStopping;
			std::atomic<bool> fCertificateRejected;

			std::mutex		fDisplayLock;
			DispClientContext* fDisplay;
			bool			fDisplayReady;

			struct Posted {
				int64_t		due;
				std::function<void()> call;
			};
			std::mutex		fPostedLock;
			std::deque<Posted> fPosted;
			void*			fWake;

			// Only used in the session's thread.
			bool			fMouseMoved;
			int				fMouseX;
			int				fMouseY;
			double			fWheelRest[2];
			int				fWantedWidth;
			int				fWantedHeight;
			int				fWantedScale;
			bool			fResizePosted;
};

#endif
