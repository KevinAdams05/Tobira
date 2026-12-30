/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef REMOTE_VIEW_H
#define REMOTE_VIEW_H

#include <View.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Scaler.h"

class BBitmap;
class BCursor;
class BScrollBar;
class RdpSession;

// Shows the remote desktop, whole or at its actual size with scroll bars, and sends the
// mouse to it.
class RemoteView : public BView {
public:
							RemoteView();
	virtual					~RemoteView();

			void			SetScrollBars(BScrollBar* horizontal,
								BScrollBar* vertical);
			// NULL while there is no connection.
			void			SetSession(RdpSession* session);
			void			SetStatus(const std::string& text);
			void			SetScaleToFit(bool scale);

			// From the session's thread. True if Refresh() must be called.
			bool			Store(const uint32_t* pixels, size_t stride,
								int width, int height,
								const std::vector<PixelRect>& changed);
			void			RefreshFailed();
			void			Refresh();
			void			SetPointer(const uint32_t* pixels, int width,
								int height, int hotX, int hotY);

	virtual	void			Draw(BRect update);
	virtual	void			FrameResized(float width, float height);
	virtual	void			MessageReceived(BMessage* message);
	virtual	void			MouseDown(BPoint where);
	virtual	void			MouseMoved(BPoint where, uint32 transit,
								const BMessage* dragged);
	virtual	void			MouseUp(BPoint where);

private:
			void			_Layout();		// fFrameLock is held
			void			_Render(const PixelRect& area);	// the same
			void			_ShowBars(bool show);
			BPoint			_Origin() const;
			void			_ToRemote(BPoint where, int& x, int& y) const;
			void			_Buttons(BPoint where, uint32 buttons);
			void			_UpdatePointer();

			RdpSession*		fSession;
			std::string		fStatus;
			bool			fScaleToFit;
			BScrollBar*		fHorizontal;
			BScrollBar*		fVertical;
			bool			fBarsShown;
			uint32			fButtons;

			// The remote desktop as it is.
			std::mutex		fFrameLock;
			std::vector<uint32_t> fFrame;
			int				fFrameWidth;
			int				fFrameHeight;
			std::vector<PixelRect> fChanged;
			bool			fSizeChanged;
			bool			fRefreshPending;

			// As it is shown.
			Scaler			fScaler;
			std::unique_ptr<BBitmap> fBitmap;
			int				fSourceWidth;	// what fBitmap was made from
			int				fSourceHeight;

			std::vector<uint32_t> fPointer;
			int				fPointerWidth;
			int				fPointerHeight;
			int				fPointerX;
			int				fPointerY;
			std::unique_ptr<BCursor> fCursor;
};

#endif
