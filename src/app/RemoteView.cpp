/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "RemoteView.h"

#include <Bitmap.h>
#include <Cursor.h>
#include <Region.h>
#include <ScrollBar.h>
#include <Window.h>

#include <algorithm>
#include <math.h>
#include <new>
#include <string.h>

#include "RdpSession.h"

static const size_t kMaxChanged = 32;
static const int kMinPointer = 24;
static const int kMaxPointer = 128;


RemoteView::RemoteView()
	:
	BView("remote", B_WILL_DRAW | B_FRAME_EVENTS),
	fSession(NULL),
	fScaleToFit(true),
	fHorizontal(NULL),
	fVertical(NULL),
	fBarsShown(true),
	fButtons(0),
	fFrameWidth(0),
	fFrameHeight(0),
	fSizeChanged(false),
	fRefreshPending(false),
	fSourceWidth(0),
	fSourceHeight(0),
	fPointerWidth(0),
	fPointerHeight(0),
	fPointerX(0),
	fPointerY(0)
{
	SetViewColor(B_TRANSPARENT_COLOR);
	SetExplicitMinSize(BSize(100, 60));
	SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
	SetExplicitPreferredSize(BSize(800, 600));
}


RemoteView::~RemoteView()
{
}


void
RemoteView::SetScrollBars(BScrollBar* horizontal, BScrollBar* vertical)
{
	fHorizontal = horizontal;
	fVertical = vertical;
	_ShowBars(false);
}


void
RemoteView::SetSession(RdpSession* session)
{
	fSession = session;
	fButtons = 0;
	if (session == NULL) {
		ScrollTo(0, 0);
		_ShowBars(false);
		fCursor.reset();
		SetViewCursor(B_CURSOR_SYSTEM_DEFAULT);
	} else
		_UpdatePointer();
	std::lock_guard<std::mutex> lock(fFrameLock);
	_Layout();
}


void
RemoteView::SetStatus(const std::string& text)
{
	fStatus = text;
	Invalidate();
}


void
RemoteView::SetScaleToFit(bool scale)
{
	fScaleToFit = scale;
	std::lock_guard<std::mutex> lock(fFrameLock);
	_Layout();
}


// #pragma mark - picture


bool
RemoteView::Store(const uint32_t* pixels, size_t stride, int width, int height,
	const std::vector<PixelRect>& changed)
{
	std::lock_guard<std::mutex> lock(fFrameLock);
	bool whole = width != fFrameWidth || height != fFrameHeight;
	if (whole) {
		fFrameWidth = fFrameHeight = 0;
		fSizeChanged = true;
		try {
			fFrame.assign((size_t)width * height, 0);
		} catch (const std::bad_alloc&) {
			// Shows nothing. The next change tries again.
			std::vector<uint32_t>().swap(fFrame);
			fChanged.clear();
			width = height = 0;
		}
		fFrameWidth = width;
		fFrameHeight = height;
	}
	PixelRect all;
	all.width = width;
	all.height = height;
	const std::vector<PixelRect> everything(1, all);
	for (const PixelRect& one : whole ? everything : changed) {
		PixelRect rect = one.Clipped(width, height);
		if (rect.IsEmpty())
			continue;
		for (int y = rect.y; y < rect.y + rect.height; y++) {
			memcpy(&fFrame[(size_t)y * width + rect.x],
				(const uint8_t*)pixels + y * stride + rect.x * 4,
				rect.width * 4);
		}
		if (fChanged.size() < kMaxChanged)
			fChanged.push_back(rect);
		else
			fChanged.back() = fChanged.back().Union(rect);
	}
	if (fRefreshPending)
		return false;
	fRefreshPending = true;
	return true;
}


void
RemoteView::RefreshFailed()
{
	std::lock_guard<std::mutex> lock(fFrameLock);
	fRefreshPending = false;
}


void
RemoteView::Refresh()
{
	std::vector<PixelRect> areas;
	{
		std::lock_guard<std::mutex> lock(fFrameLock);
		fRefreshPending = false;
		if (fSizeChanged || fBitmap == NULL || fSession == NULL) {
			_Layout();
			return;
		}
		for (const PixelRect& changed : fChanged) {
			PixelRect area = fScaler.Affected(changed);
			if (!area.IsEmpty()) {
				_Render(area);
				areas.push_back(area);
			}
		}
		fChanged.clear();
	}
	BPoint origin = _Origin();
	for (const PixelRect& area : areas) {
		BRect rect(area.x, area.y, area.x + area.width - 1,
			area.y + area.height - 1);
		DrawBitmapAsync(fBitmap.get(), rect, rect.OffsetByCopy(origin));
	}
	// The server reads the bitmap, so it must be done before the next change to it.
	Sync();
}


void
RemoteView::_ShowBars(bool show)
{
	if (fHorizontal == NULL || show == fBarsShown)
		return;
	fBarsShown = show;
	for (BScrollBar* bar : { fHorizontal, fVertical }) {
		if (show)
			bar->Show();
		else
			bar->Hide();
	}
}


// Makes the bitmap for the current sizes and draws all of it.
void
RemoteView::_Layout()
{
	fSizeChanged = false;
	fChanged.clear();
	if (fFrameWidth == 0 || fSession == NULL) {
		Invalidate();
		return;
	}

	int viewWidth = Bounds().IntegerWidth() + 1;
	int viewHeight = Bounds().IntegerHeight() + 1;
	int width = fFrameWidth;
	int height = fFrameHeight;
	if (fScaleToFit) {
		FitSize(fFrameWidth, fFrameHeight, std::max(viewWidth, 1),
			std::max(viewHeight, 1), width, height);
	}

	// Showing the bars changes this view's size, which gets here again.
	int barWidth = fBarsShown && fVertical != NULL
		? fVertical->Bounds().IntegerWidth() + 1 : 0;
	int barHeight = fBarsShown && fHorizontal != NULL
		? fHorizontal->Bounds().IntegerHeight() + 1 : 0;
	_ShowBars(!fScaleToFit && (width > viewWidth + barWidth
		|| height > viewHeight + barHeight));
	if (fHorizontal != NULL) {
		float x = std::max<int>(0, width - viewWidth);
		float y = std::max<int>(0, height - viewHeight);
		fHorizontal->SetRange(0, x);
		fHorizontal->SetProportion(std::min(1.0f, (float)viewWidth / width));
		fHorizontal->SetSteps(40, viewWidth * 0.9f);
		fVertical->SetRange(0, y);
		fVertical->SetProportion(std::min(1.0f, (float)viewHeight / height));
		fVertical->SetSteps(40, viewHeight * 0.9f);
	}

	if (fBitmap == NULL || fScaler.Width() != width || fScaler.Height() != height
		|| fSourceWidth != fFrameWidth || fSourceHeight != fFrameHeight) {
		fBitmap.reset(new BBitmap(BRect(0, 0, width - 1, height - 1), B_RGB32));
		if (fBitmap->InitCheck() != B_OK) {
			fBitmap.reset();
			Invalidate();
			return;
		}
		fScaler.SetSizes(fFrameWidth, fFrameHeight, width, height);
		fSourceWidth = fFrameWidth;
		fSourceHeight = fFrameHeight;
	}
	PixelRect all;
	all.width = width;
	all.height = height;
	_Render(all);
	_UpdatePointer();
	Invalidate();
}


void
RemoteView::_Render(const PixelRect& area)
{
	uint8* bits = (uint8*)fBitmap->Bits();
	int32 stride = fBitmap->BytesPerRow();
	if (fScaler.Width() != fFrameWidth || fScaler.Height() != fFrameHeight) {
		fScaler.Scale(fFrame.data(), (size_t)fFrameWidth * 4, (uint32_t*)bits,
			stride, area);
		return;
	}
	for (int y = area.y; y < area.y + area.height; y++) {
		memcpy(bits + (size_t)y * stride + area.x * 4,
			&fFrame[(size_t)y * fFrameWidth + area.x], area.width * 4);
	}
}


// Where the picture's top left corner is. It is centered if there is space left.
BPoint
RemoteView::_Origin() const
{
	return BPoint(
		std::max<int>(0, (Bounds().IntegerWidth() + 1 - fScaler.Width()) / 2),
		std::max<int>(0, (Bounds().IntegerHeight() + 1 - fScaler.Height()) / 2));
}


void
RemoteView::Draw(BRect update)
{
	SetHighColor(0, 0, 0);
	if (fBitmap == NULL || fSession == NULL) {
		FillRect(update);
		SetHighColor(200, 200, 200);
		SetLowColor(0, 0, 0);
		BRect bounds = Bounds();
		DrawString(fStatus.c_str(), BPoint(
			floorf((bounds.left + bounds.right
				- StringWidth(fStatus.c_str())) / 2),
			floorf((bounds.top + bounds.bottom) / 2)));
		return;
	}
	BRect picture = fBitmap->Bounds().OffsetByCopy(_Origin());
	BRect visible = picture & update;
	if (visible.IsValid()) {
		DrawBitmapAsync(fBitmap.get(),
			visible.OffsetByCopy(-picture.left, -picture.top), visible);
	}
	BRegion rest(update);
	rest.Exclude(picture);
	FillRegion(&rest);
	Sync();
}


void
RemoteView::FrameResized(float, float)
{
	std::lock_guard<std::mutex> lock(fFrameLock);
	_Layout();
}


// #pragma mark - pointer


void
RemoteView::SetPointer(const uint32_t* pixels, int width, int height, int hotX,
	int hotY)
{
	if (pixels != NULL)
		fPointer.assign(pixels, pixels + (size_t)width * height);
	else
		fPointer.clear();
	fPointerWidth = width;
	fPointerHeight = height;
	fPointerX = hotX;
	fPointerY = hotY;
	_UpdatePointer();
}


void
RemoteView::_UpdatePointer()
{
	if (fSession == NULL)
		return;
	std::unique_ptr<BCursor> cursor;
	if (fPointer.empty()) {
		cursor.reset(new BCursor(fPointerWidth == 0
			? B_CURSOR_ID_SYSTEM_DEFAULT : B_CURSOR_ID_NO_CURSOR));
	} else {
		// The pointer has the scale of the picture, but it stays easy to see.
		int size = std::max(fPointerWidth, fPointerHeight);
		double scale = fSourceWidth > 0
			? (double)fScaler.Width() / fSourceWidth : 1;
		scale = std::max(scale, std::min(1.0, (double)kMinPointer / size));
		scale = std::min(scale, (double)kMaxPointer / size);
		int width = std::max(1, (int)lround(fPointerWidth * scale));
		int height = std::max(1, (int)lround(fPointerHeight * scale));

		// Colors count by their opacity, or edges would get the color of what is
		// transparent.
		std::vector<uint32_t> source(fPointer);
		for (uint32_t& pixel : source) {
			uint8_t* c = (uint8_t*)&pixel;
			for (int i = 0; i < 3; i++)
				c[i] = c[i] * c[3] / 255;
		}
		std::vector<uint32_t> target((size_t)width * height);
		Scaler scaler;
		scaler.SetSizes(fPointerWidth, fPointerHeight, width, height);
		PixelRect all;
		all.width = width;
		all.height = height;
		scaler.Scale(source.data(), fPointerWidth * 4, target.data(), width * 4,
			all);
		for (uint32_t& pixel : target) {
			uint8_t* c = (uint8_t*)&pixel;
			for (int i = 0; i < 3 && c[3] > 0; i++)
				c[i] = std::min(255, c[i] * 255 / c[3]);
		}

		BBitmap bitmap(BRect(0, 0, width - 1, height - 1), B_RGBA32);
		if (bitmap.InitCheck() != B_OK)
			return;
		for (int y = 0; y < height; y++) {
			memcpy((uint8*)bitmap.Bits() + y * bitmap.BytesPerRow(),
				&target[(size_t)y * width], width * 4);
		}
		cursor.reset(new BCursor(&bitmap, BPoint(
			std::min(width - 1, (int)(fPointerX * scale)),
			std::min(height - 1, (int)(fPointerY * scale)))));
	}
	SetViewCursor(cursor.get());
	fCursor = std::move(cursor);
}


// #pragma mark - mouse


void
RemoteView::_ToRemote(BPoint where, int& x, int& y) const
{
	x = y = 0;
	if (fScaler.Width() <= 0 || fScaler.Height() <= 0)
		return;
	where -= _Origin();
	x = (int)floorf((where.x + 0.5f) * fSourceWidth / fScaler.Width());
	y = (int)floorf((where.y + 0.5f) * fSourceHeight / fScaler.Height());
	x = std::max(0, std::min(fSourceWidth - 1, x));
	y = std::max(0, std::min(fSourceHeight - 1, y));
}


void
RemoteView::_Buttons(BPoint where, uint32 buttons)
{
	int x, y;
	_ToRemote(where, x, y);
	uint32 changed = buttons ^ fButtons;
	for (int i = 0; i < 5; i++) {
		if ((changed & (1 << i)) != 0)
			fSession->SendButton(i + 1, (buttons & (1 << i)) != 0, x, y);
	}
	fButtons = buttons;
}


void
RemoteView::MouseDown(BPoint where)
{
	MakeFocus(true);
	if (fSession == NULL)
		return;
	SetMouseEventMask(B_POINTER_EVENTS, B_NO_POINTER_HISTORY);
	_Buttons(where, Window()->CurrentMessage()->GetInt32("buttons", 0));
}


void
RemoteView::MouseMoved(BPoint where, uint32 transit, const BMessage*)
{
	if (fSession == NULL || (transit == B_EXITED_VIEW && fButtons == 0)
		|| (transit == B_OUTSIDE_VIEW && fButtons == 0))
		return;
	int x, y;
	_ToRemote(where, x, y);
	fSession->SendMouse(x, y);
	// A press that began in another view or window is not for the remote desktop.
	uint32 buttons = Window()->CurrentMessage()->GetInt32("buttons", 0);
	if ((fButtons & ~buttons) != 0)
		_Buttons(where, buttons & fButtons);
}


void
RemoteView::MouseUp(BPoint where)
{
	if (fSession != NULL) {
		_Buttons(where, Window()->CurrentMessage()->GetInt32("buttons", 0)
			& fButtons);
	}
}


void
RemoteView::MessageReceived(BMessage* message)
{
	if (message->what == B_MOUSE_WHEEL_CHANGED && fSession != NULL) {
		fSession->SendWheel(-message->GetFloat("be:wheel_delta_y", 0),
			message->GetFloat("be:wheel_delta_x", 0));
		return;
	}
	BView::MessageReceived(message);
}
