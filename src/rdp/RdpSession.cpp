/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "RdpSession.h"

#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <cmath>

#include <freerdp/channels/channels.h>
#include <freerdp/channels/disp.h>
#include <freerdp/client.h>
#include <freerdp/client/channels.h>
#include <freerdp/client/cliprdr.h>
#include <freerdp/client/disp.h>
#include <freerdp/error.h>
#include <freerdp/freerdp.h>
#include <freerdp/gdi/gdi.h>
#include <freerdp/graphics.h>
#include <freerdp/input.h>
#include <winpr/synch.h>
#include <winpr/wlog.h>

#include "Keys.h"
#include "RdpClipboard.h"

static const int kResizeDelay = 300;
	// ms; each resize makes Windows arrange all windows again
static const uint32_t kMaxChannelMessage = 32 << 20;
	// bytes; FreeRDP collects whole messages in memory, however long they are
static const uint32_t kPointerFormat = PIXEL_FORMAT_BGRA32;


struct Pointer {
	rdpPointer	base;
	uint32_t*	pixels;
};


// FreeRDP's callbacks. The structure starts with FreeRDP's own context.
struct TobiraContext {
	rdpClientContext	client;
	RdpSession*			session;
	pReceiveChannelData	receiveChannelData;

	static RdpSession* Session(rdpContext* context)
	{
		return ((TobiraContext*)context)->session;
	}

	static BOOL ClientNew(freerdp* instance, rdpContext*)
	{
		instance->PreConnect = PreConnect;
		instance->PostConnect = PostConnect;
		instance->PostDisconnect = PostDisconnect;
		instance->VerifyCertificateEx = VerifyCertificate;
		instance->VerifyChangedCertificateEx = VerifyChangedCertificate;
		instance->AuthenticateEx = Authenticate;
		return TRUE;
	}

	static void ClientFree(freerdp*, rdpContext*) {}

	// Everything that the user has to type is asked for before the session starts.
	static BOOL Authenticate(freerdp*, char**, char**, char**, rdp_auth_reason)
	{
		return FALSE;
	}

	static BOOL PreConnect(freerdp* instance)
	{
		rdpContext* context = instance->context;
		return PubSub_SubscribeChannelConnected(context->pubSub, ChannelConnected)
				>= 0
			&& PubSub_SubscribeChannelDisconnected(context->pubSub,
				ChannelDisconnected) >= 0;
	}

	// The server decides on the size in the end. No desktop is larger than this, and the
	// picture is in memory twice.
	static bool IsUsableSize(rdpContext* context)
	{
		uint32_t width = freerdp_settings_get_uint32(context->settings,
			FreeRDP_DesktopWidth);
		uint32_t height = freerdp_settings_get_uint32(context->settings,
			FreeRDP_DesktopHeight);
		return width > 0 && height > 0 && width <= (uint32_t)kMaxDesktopSize
			&& height <= (uint32_t)kMaxDesktopSize;
	}

	static BOOL PostConnect(freerdp* instance)
	{
		rdpContext* context = instance->context;
		if (!IsUsableSize(context) || !gdi_init(instance, PIXEL_FORMAT_BGRX32))
			return FALSE;

		rdpPointer pointer = {};
		pointer.size = sizeof(Pointer);
		pointer.New = PointerNew;
		pointer.Free = PointerFree;
		pointer.Set = PointerSet;
		pointer.SetNull = PointerSetNull;
		pointer.SetDefault = PointerSetDefault;
		pointer.SetPosition = PointerSetPosition;
		graphics_register_pointer(context->graphics, &pointer);

		context->update->BeginPaint = BeginPaint;
		context->update->EndPaint = EndPaint;
		context->update->DesktopResize = DesktopResize;
		context->update->PlaySound = PlaySound;
		TobiraContext* self = (TobiraContext*)context;
		if (instance->ReceiveChannelData != ReceiveChannelData) {
			self->receiveChannelData = instance->ReceiveChannelData;
			instance->ReceiveChannelData = ReceiveChannelData;
		}
		Session(context)->fListener.SessionConnected(context->gdi->width,
			context->gdi->height);
		return TRUE;
	}

	static void PostDisconnect(freerdp* instance)
	{
		rdpContext* context = instance->context;
		PubSub_UnsubscribeChannelConnected(context->pubSub, ChannelConnected);
		PubSub_UnsubscribeChannelDisconnected(context->pubSub,
			ChannelDisconnected);
		gdi_free(instance);
	}

	// #pragma mark - channels

	// Drops messages that are too long before any part of them is stored. Only the
	// clipboard has long ones. Dynamic channels come in short pieces here.
	static BOOL ReceiveChannelData(freerdp* instance, UINT16 channel,
		const BYTE* data, size_t size, UINT32 flags, size_t total)
	{
		TobiraContext* self = (TobiraContext*)instance->context;
		if (total <= kMaxChannelMessage)
			return self->receiveChannelData(instance, channel, data, size, flags,
				total);
		if ((flags & CHANNEL_FLAG_FIRST) != 0 && self->session->fClipboard != NULL
			&& channel == freerdp_channels_get_id_by_name(instance,
				CLIPRDR_SVC_CHANNEL_NAME))
			self->session->fClipboard->MessageDropped();
		return TRUE;
	}

	static void ChannelConnected(void* data, const ChannelConnectedEventArgs* e)
	{
		TobiraContext* self = (TobiraContext*)data;
		if (strcmp(e->name, CLIPRDR_SVC_CHANNEL_NAME) == 0) {
			if (self->session->fClipboard != NULL) {
				self->session->fClipboard->Attach(
					(CliprdrClientContext*)e->pInterface);
			}
		} else if (strcmp(e->name, DISP_DVC_CHANNEL_NAME) == 0) {
			DispClientContext* display = (DispClientContext*)e->pInterface;
			display->custom = self;
			display->DisplayControlCaps = DisplayCaps;
			std::lock_guard<std::mutex> lock(self->session->fDisplayLock);
			self->session->fDisplay = display;
			self->session->fDisplayReady = false;
		} else
			freerdp_client_OnChannelConnectedEventHandler(data, e);
	}

	static void ChannelDisconnected(void* data,
		const ChannelDisconnectedEventArgs* e)
	{
		TobiraContext* self = (TobiraContext*)data;
		if (strcmp(e->name, CLIPRDR_SVC_CHANNEL_NAME) == 0) {
			if (self->session->fClipboard != NULL)
				self->session->fClipboard->Detach();
		} else if (strcmp(e->name, DISP_DVC_CHANNEL_NAME) == 0) {
			std::lock_guard<std::mutex> lock(self->session->fDisplayLock);
			self->session->fDisplay = NULL;
			self->session->fDisplayReady = false;
		} else
			freerdp_client_OnChannelDisconnectedEventHandler(data, e);
	}

	static UINT DisplayCaps(DispClientContext* display, UINT32, UINT32, UINT32)
	{
		TobiraContext* self = (TobiraContext*)display->custom;
		{
			std::lock_guard<std::mutex> lock(self->session->fDisplayLock);
			self->session->fDisplayReady = self->session->fDisplay != NULL;
		}
		self->session->_Post([self] { self->session->_SendResize(); });
		return CHANNEL_RC_OK;
	}

	// #pragma mark - picture

	static BOOL BeginPaint(rdpContext* context)
	{
		HGDI_WND window = context->gdi->primary->hdc->hwnd;
		window->invalid->null = TRUE;
		window->ninvalid = 0;
		return TRUE;
	}

	static BOOL EndPaint(rdpContext* context)
	{
		rdpGdi* gdi = context->gdi;
		HGDI_WND window = gdi->primary->hdc->hwnd;
		if (window->invalid->null || window->ninvalid < 1)
			return TRUE;

		std::vector<PixelRect> changed;
		// Many small ones cost more than one large one.
		int count = window->ninvalid > 32 ? 1 : window->ninvalid;
		for (int i = 0; i < count; i++) {
			const GDI_RGN& region = count == 1 ? *window->invalid
				: window->cinvalid[i];
			PixelRect rect;
			rect.x = region.x;
			rect.y = region.y;
			rect.width = region.w;
			rect.height = region.h;
			rect = rect.Clipped(gdi->width, gdi->height);
			if (!rect.IsEmpty())
				changed.push_back(rect);
		}
		window->invalid->null = TRUE;
		window->ninvalid = 0;
		if (!changed.empty()) {
			Session(context)->fListener.SessionPainted(
				(const uint32_t*)gdi->primary_buffer, gdi->stride, gdi->width,
				gdi->height, changed);
		}
		return TRUE;
	}

	static BOOL DesktopResize(rdpContext* context)
	{
		int width = freerdp_settings_get_uint32(context->settings,
			FreeRDP_DesktopWidth);
		int height = freerdp_settings_get_uint32(context->settings,
			FreeRDP_DesktopHeight);
		if (!IsUsableSize(context) || !gdi_resize(context->gdi, width, height))
			return FALSE;
		Session(context)->fListener.SessionResized(width, height);
		return TRUE;
	}

	static BOOL PlaySound(rdpContext* context, const PLAY_SOUND_UPDATE*)
	{
		Session(context)->fListener.SessionBell();
		return TRUE;
	}

	// #pragma mark - mouse pointer

	static BOOL PointerNew(rdpContext* context, rdpPointer* base)
	{
		Pointer* pointer = (Pointer*)base;
		if (base->width == 0 || base->height == 0 || base->width > 384
			|| base->height > 384)
			return FALSE;
		pointer->pixels = (uint32_t*)calloc(base->width * base->height, 4);
		return pointer->pixels != NULL
			&& freerdp_image_copy_from_pointer_data((BYTE*)pointer->pixels,
				kPointerFormat, 0, 0, 0, base->width, base->height,
				base->xorMaskData, base->lengthXorMask, base->andMaskData,
				base->lengthAndMask, base->xorBpp, &context->gdi->palette);
	}

	static void PointerFree(rdpContext*, rdpPointer* base)
	{
		free(((Pointer*)base)->pixels);
		((Pointer*)base)->pixels = NULL;
	}

	static BOOL PointerSet(rdpContext* context, rdpPointer* base)
	{
		Session(context)->fListener.SessionPointer(((Pointer*)base)->pixels,
			base->width, base->height, base->xPos, base->yPos);
		return TRUE;
	}

	static BOOL PointerSetNull(rdpContext* context)
	{
		Session(context)->fListener.SessionPointer(NULL, 1, 1, 0, 0);
		return TRUE;
	}

	static BOOL PointerSetDefault(rdpContext* context)
	{
		Session(context)->fListener.SessionPointer(NULL, 0, 0, 0, 0);
		return TRUE;
	}

	static BOOL PointerSetPosition(rdpContext*, UINT32, UINT32)
	{
		return TRUE;
	}

	// #pragma mark - certificate

	static DWORD Ask(freerdp* instance, const char* host, UINT16 port,
		const char* subject, const char* issuer, const char* fingerprint,
		const char* oldFingerprint, DWORD flags)
	{
		auto text = [](const char* s) { return std::string(s ? s : ""); };
		ServerCertificate certificate;
		certificate.host = text(host);
		certificate.port = port;
		certificate.subject = text(subject);
		certificate.issuer = text(issuer);
		certificate.fingerprint = text(fingerprint);
		certificate.oldFingerprint = text(oldFingerprint);
		certificate.changed = oldFingerprint != NULL;
		certificate.wrongName = (flags & VERIFY_CERT_FLAG_MISMATCH) != 0;

		RdpSession* session = Session(instance->context);
		CertificateAnswer answer
			= session->fListener.SessionCertificate(certificate);
		if (answer == kRejectCertificate)
			session->fCertificateRejected = true;
		return answer;
	}

	static DWORD VerifyCertificate(freerdp* instance, const char* host,
		UINT16 port, const char*, const char* subject, const char* issuer,
		const char* fingerprint, DWORD flags)
	{
		return Ask(instance, host, port, subject, issuer, fingerprint, NULL,
			flags);
	}

	static DWORD VerifyChangedCertificate(freerdp* instance, const char* host,
		UINT16 port, const char*, const char* subject, const char* issuer,
		const char* fingerprint, const char*, const char*,
		const char* oldFingerprint, DWORD flags)
	{
		return Ask(instance, host, port, subject, issuer, fingerprint,
			oldFingerprint ? oldFingerprint : "", flags);
	}
};


static int64_t
Now()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}


static void
Describe(uint32_t error, uint32_t info, EndReason& reason, std::string& text)
{
	reason = kEndedError;
	switch (error) {
		case FREERDP_ERROR_CONNECT_LOGON_FAILURE:
		case FREERDP_ERROR_CONNECT_WRONG_PASSWORD:
		case FREERDP_ERROR_AUTHENTICATION_FAILED:
		case FREERDP_ERROR_CONNECT_NO_OR_MISSING_CREDENTIALS:
			reason = kEndedLoginFailed;
			text = "The user name or password is not correct.";
			return;
		case FREERDP_ERROR_DNS_ERROR:
		case FREERDP_ERROR_DNS_NAME_NOT_FOUND:
			text = "The computer’s name was not found. Check the name, or use its "
				"IP address.";
			return;
		case FREERDP_ERROR_CONNECT_FAILED:
		case FREERDP_ERROR_CONNECT_TRANSPORT_FAILED:
			if (info == 0) {
				text = "The computer does not answer. Check that it is on and "
					"that Remote Desktop is turned on in its Windows settings.";
				return;
			}
			break;
		case FREERDP_ERROR_TLS_CONNECT_FAILED:
			text = "A secure connection could not be made.";
			return;
		case FREERDP_ERROR_SECURITY_NEGO_CONNECT_FAILED:
			reason = kEndedOldSecurity;
			text = "The computer does not accept a secure kind of login that "
				"Tobira supports.";
			return;
		case FREERDP_ERROR_CONNECT_PASSWORD_EXPIRED:
		case FREERDP_ERROR_CONNECT_PASSWORD_CERTAINLY_EXPIRED:
		case FREERDP_ERROR_CONNECT_PASSWORD_MUST_CHANGE:
			text = "The password has expired. Change it on the computer itself "
				"first.";
			return;
		case FREERDP_ERROR_CONNECT_ACCOUNT_DISABLED:
			text = "This user account is disabled.";
			return;
		case FREERDP_ERROR_CONNECT_ACCOUNT_LOCKED_OUT:
			text = "This user account is locked after too many failed logins. "
				"Try again later.";
			return;
		case FREERDP_ERROR_CONNECT_ACCOUNT_EXPIRED:
			text = "This user account has expired.";
			return;
		case FREERDP_ERROR_CONNECT_ACCOUNT_RESTRICTION:
			text = "Windows does not let this account log in. Accounts without a "
				"password cannot be used.";
			return;
		case FREERDP_ERROR_CONNECT_ACCESS_DENIED:
		case FREERDP_ERROR_CONNECT_LOGON_TYPE_NOT_GRANTED:
		case FREERDP_ERROR_INSUFFICIENT_PRIVILEGES:
		case FREERDP_ERROR_SERVER_INSUFFICIENT_PRIVILEGES:
			text = "This user is not allowed to log in with Remote Desktop.";
			return;
	}
	switch (info) {
		case ERRINFO_RPC_INITIATED_LOGOFF:
		case ERRINFO_LOGOFF_BY_USER:
			reason = kEndedByServer;
			text = "You logged off.";
			return;
		case ERRINFO_DISCONNECTED_BY_OTHER_CONNECTION:
			reason = kEndedByServer;
			text = "Somebody else connected to this session.";
			return;
		case ERRINFO_RPC_INITIATED_DISCONNECT:
		case ERRINFO_RPC_INITIATED_DISCONNECT_BY_USER:
			reason = kEndedByServer;
			text = "The remote computer ended the session.";
			return;
		case ERRINFO_IDLE_TIMEOUT:
		case ERRINFO_IDLE_SESSION_LIMIT:
			reason = kEndedByServer;
			text = "The session was idle for too long.";
			return;
	}
	if (info != 0) {
		text = std::string("The remote computer ended the session: ")
			+ freerdp_get_error_info_string(info);
	} else if (error != 0) {
		text = std::string("The connection failed: ")
			+ freerdp_get_last_error_string(error);
	} else
		text = "The connection was lost.";
}


RdpSession::RdpSession(SessionListener& listener,
	const std::string& settingsFolder)
	:
	fListener(listener),
	fSettingsFolder(settingsFolder),
	fWidth(0),
	fHeight(0),
	fContext(NULL),
	fStopping(false),
	fCertificateRejected(false),
	fDisplay(NULL),
	fDisplayReady(false),
	fWake(CreateEventA(NULL, TRUE, FALSE, NULL)),
	fMouseMoved(false),
	fMouseX(0),
	fMouseY(0),
	fWheelRest(),
	fWantedWidth(0),
	fWantedHeight(0),
	fWantedScale(100),
	fResizePosted(false)
{
}


RdpSession::~RdpSession()
{
	Stop();
	if (fContext != NULL)
		freerdp_client_context_free(&fContext->client.context);
	if (fWake != NULL)
		CloseHandle(fWake);
}


bool
RdpSession::Start(const Connection& connection, const std::string& password,
	int width, int height)
{
	if (fContext != NULL || fWake == NULL)
		return false;
	signal(SIGPIPE, SIG_IGN);
	if (getenv("TOBIRA_DEBUG") == NULL)
		(void)WLog_SetLogLevel(WLog_GetRoot(), WLOG_ERROR);

	RDP_CLIENT_ENTRY_POINTS entry = {};
	entry.Size = sizeof(entry);
	entry.Version = RDP_CLIENT_INTERFACE_VERSION;
	entry.ContextSize = sizeof(TobiraContext);
	entry.ClientNew = TobiraContext::ClientNew;
	entry.ClientFree = TobiraContext::ClientFree;
	fContext = (TobiraContext*)freerdp_client_context_new(&entry);
	if (fContext == NULL)
		return false;
	fContext->session = this;

	fConnection = connection;
	fConnection.Validate();
	fPassword = password;
	fWidth = fConnection.matchWindow ? width : fConnection.width;
	fHeight = fConnection.matchWindow ? height : fConnection.height;
	fWidth = std::clamp(fWidth, kMinDesktopSize, kMaxDesktopSize) & ~1;
	fHeight = std::clamp(fHeight, kMinDesktopSize, kMaxDesktopSize);
	if (connection.shareText || connection.shareFiles) {
		fClipboard.reset(new RdpClipboard(*this, connection.shareText,
			connection.shareFiles));
	}
	bool ok = _Configure();
	std::fill(fPassword.begin(), fPassword.end(), '\0');
	fPassword.clear();
	if (ok)
		fThread = std::thread([this] { _Run(); });
	return ok;
}


bool
RdpSession::_Configure()
{
	rdpSettings* s = fContext->client.context.settings;
	std::string domain, user;
	SplitUser(fConnection.user, domain, user);

	uint32_t clipboard = 0;
	if (fConnection.shareText)
		clipboard |= CLIPRDR_FLAG_LOCAL_TO_REMOTE | CLIPRDR_FLAG_REMOTE_TO_LOCAL;
	if (fConnection.shareFiles) {
		clipboard |= CLIPRDR_FLAG_LOCAL_TO_REMOTE_FILES
			| CLIPRDR_FLAG_REMOTE_TO_LOCAL_FILES;
	}

	const struct {
		FreeRDP_Settings_Keys_String	key;
		const char*						value;
	} kStrings[] = {
		{ FreeRDP_ServerHostname, fConnection.host.c_str() },
		{ FreeRDP_Username, user.c_str() },
		{ FreeRDP_Domain, domain.empty() ? NULL : domain.c_str() },
		{ FreeRDP_Password, fPassword.c_str() },
		{ FreeRDP_ConfigPath, fSettingsFolder.c_str() },
	};
	const struct {
		FreeRDP_Settings_Keys_UInt32	key;
		uint32_t						value;
	} kNumbers[] = {
		{ FreeRDP_ServerPort, fConnection.port },
		{ FreeRDP_DesktopWidth, (uint32_t)fWidth },
		{ FreeRDP_DesktopHeight, (uint32_t)fHeight },
		{ FreeRDP_DesktopScaleFactor, (uint32_t)fConnection.textScale },
		{ FreeRDP_DeviceScaleFactor, 100 },
		{ FreeRDP_ColorDepth, 32 },
		{ FreeRDP_KeyboardLayout, fConnection.keyboardLayout },
		{ FreeRDP_KeyboardType, 4 },
		{ FreeRDP_KeyboardFunctionKey, 12 },
		{ FreeRDP_ConnectionType, CONNECTION_TYPE_AUTODETECT },
		{ FreeRDP_ClipboardFeatureMask, clipboard },
		{ FreeRDP_LargePointerFlag, 3 },
		// The thread pool takes twice the CPU time here, for few more frames.
		{ FreeRDP_ThreadingFlags, THREADING_FLAGS_DISABLE_THREADS },
		{ FreeRDP_OsMajorType, OSMAJORTYPE_UNIX },
	};
	const struct {
		FreeRDP_Settings_Keys_Bool		key;
		bool							value;
	} kSwitches[] = {
		// The old RDP encryption does not show who the server is.
		{ FreeRDP_NlaSecurity, true },
		{ FreeRDP_TlsSecurity, true },
		{ FreeRDP_RdpSecurity, fConnection.allowOldSecurity },
		{ FreeRDP_NegotiateSecurityLayer, true },
		{ FreeRDP_AutoLogonEnabled, true },
		{ FreeRDP_IgnoreCertificate, false },
		{ FreeRDP_SoftwareGdi, true },
		{ FreeRDP_NetworkAutoDetect, true },
		{ FreeRDP_SupportGraphicsPipeline, true },
		{ FreeRDP_GfxProgressive, true },
		{ FreeRDP_GfxH264, false },
		{ FreeRDP_GfxAVC444, false },
		{ FreeRDP_RemoteFxCodec, true },
		{ FreeRDP_NSCodec, true },
		{ FreeRDP_FastPathOutput, true },
		{ FreeRDP_FastPathInput, true },
		{ FreeRDP_AllowFontSmoothing, true },
		{ FreeRDP_AllowDesktopComposition, true },
		{ FreeRDP_DynamicResolutionUpdate, true },
		{ FreeRDP_SupportDisplayControl, true },
		{ FreeRDP_SupportDynamicChannels, true },
		{ FreeRDP_RedirectClipboard, clipboard != 0 },
		{ FreeRDP_DeviceRedirection, false },
		{ FreeRDP_AudioPlayback, false },
		{ FreeRDP_AudioCapture, false },
		{ FreeRDP_HasHorizontalWheel, true },
		{ FreeRDP_HasExtendedMouseEvent, true },
		{ FreeRDP_UnicodeInput, true },
	};
	for (const auto& entry : kStrings) {
		if (!freerdp_settings_set_string(s, entry.key, entry.value))
			return false;
	}
	for (const auto& entry : kNumbers) {
		if (!freerdp_settings_set_uint32(s, entry.key, entry.value))
			return false;
	}
	for (const auto& entry : kSwitches) {
		if (!freerdp_settings_set_bool(s, entry.key, entry.value))
			return false;
	}
	return true;
}


void
RdpSession::RequestStop()
{
	fStopping = true;
	if (fContext != NULL)
		(void)freerdp_abort_connect_context(&fContext->client.context);
	SetEvent(fWake);
}


void
RdpSession::Stop()
{
	RequestStop();
	if (fThread.joinable())
		fThread.join();
}


void
RdpSession::_Run()
{
	rdpContext* context = &fContext->client.context;
	freerdp* instance = context->instance;
	bool connected = !fStopping && freerdp_connect(instance);

	while (connected && !fStopping && !freerdp_shall_disconnect_context(context)) {
		int timeout = _RunPosted();
		HANDLE handles[MAXIMUM_WAIT_OBJECTS];
		handles[0] = fWake;
		DWORD count = freerdp_get_event_handles(context, handles + 1,
			MAXIMUM_WAIT_OBJECTS - 1);
		if (count == 0
			|| WaitForMultipleObjects(count + 1, handles, FALSE,
				timeout < 0 ? INFINITE : timeout) == WAIT_FAILED)
			break;
		if (!freerdp_check_event_handles(context))
			break;
	}

	uint32_t error = freerdp_get_last_error(context);
	uint32_t info = freerdp_error_info(instance);
	if (fClipboard != NULL)
		fClipboard->CancelFiles();
	(void)freerdp_disconnect(instance);

	EndReason reason = kEndedByUser;
	std::string text;
	if (fCertificateRejected)
		reason = kEndedCertificate;
	else if (!fStopping)
		Describe(error, info, reason, text);
	// The texts for errors are about a connection that could not be made.
	if (connected && reason == kEndedError && info == 0)
		text = "The connection was lost.";
	fListener.SessionEnded(reason, text);
}


// #pragma mark - calls from other threads


void
RdpSession::_Post(std::function<void()> call, int delay)
{
	{
		std::lock_guard<std::mutex> lock(fPostedLock);
		fPosted.push_back({ Now() + delay, std::move(call) });
	}
	SetEvent(fWake);
}


int
RdpSession::_RunPosted()
{
	ResetEvent(fWake);
	while (true) {
		std::function<void()> call;
		{
			std::lock_guard<std::mutex> lock(fPostedLock);
			int64_t now = Now();
			int64_t next = INT64_MAX;
			auto found = fPosted.end();
			for (auto i = fPosted.begin(); i != fPosted.end(); ++i) {
				next = std::min(next, i->due);
				if (i->due <= now) {
					found = i;
					break;
				}
			}
			if (found == fPosted.end()) {
				return next == INT64_MAX
					? -1 : (int)std::min<int64_t>(next - now, 60000);
			}
			call = std::move(found->call);
			fPosted.erase(found);
		}
		call();
	}
}


void
RdpSession::SendKey(uint32_t scancode, bool down)
{
	_Post([=, this] {
		rdpInput* input = fContext->client.context.input;
		if (scancode == kPauseKey) {
			if (down)
				(void)freerdp_input_send_keyboard_pause_event(input);
		} else {
			(void)freerdp_input_send_keyboard_event_ex(input, down, FALSE,
				scancode);
		}
	});
}


void
RdpSession::SendLocks(bool caps, bool num, bool scroll)
{
	uint16_t flags = (caps ? KBD_SYNC_CAPS_LOCK : 0)
		| (num ? KBD_SYNC_NUM_LOCK : 0) | (scroll ? KBD_SYNC_SCROLL_LOCK : 0);
	_Post([=, this] {
		(void)freerdp_input_send_focus_in_event(fContext->client.context.input,
			flags);
	});
}


void
RdpSession::_FlushMouse()
{
	if (!fMouseMoved)
		return;
	fMouseMoved = false;
	(void)freerdp_input_send_mouse_event(fContext->client.context.input,
		PTR_FLAGS_MOVE, fMouseX, fMouseY);
}


void
RdpSession::SendMouse(int x, int y)
{
	// Only the last of several moves that wait is sent.
	_Post([=, this] {
		if (!fMouseMoved)
			_Post([this] { _FlushMouse(); });
		fMouseMoved = true;
		fMouseX = std::clamp(x, 0, 0xffff);
		fMouseY = std::clamp(y, 0, 0xffff);
	});
}


void
RdpSession::SendButton(int button, bool down, int x, int y)
{
	static const uint16_t kFlags[] = { PTR_FLAGS_BUTTON1, PTR_FLAGS_BUTTON2,
		PTR_FLAGS_BUTTON3, PTR_XFLAGS_BUTTON1, PTR_XFLAGS_BUTTON2 };
	if (button < 1 || button > 5)
		return;
	int left = std::clamp(x, 0, 0xffff);
	int top = std::clamp(y, 0, 0xffff);
	_Post([=, this] {
		_FlushMouse();
		rdpInput* input = fContext->client.context.input;
		uint16_t flags = kFlags[button - 1];
		if (button > 3) {
			(void)freerdp_input_send_extended_mouse_event(input,
				flags | (down ? PTR_XFLAGS_DOWN : 0), left, top);
		} else {
			(void)freerdp_input_send_mouse_event(input,
				flags | (down ? PTR_FLAGS_DOWN : 0), left, top);
		}
	});
}


void
RdpSession::SendWheel(double vertical, double horizontal)
{
	_Post([=, this] {
		_FlushMouse();
		const double turns[2] = { vertical, horizontal };
		for (int i = 0; i < 2; i++) {
			// 120 units are one notch; smooth wheels send less.
			fWheelRest[i] += std::clamp(turns[i], -50.0, 50.0) * 120;
			int units = (int)std::trunc(fWheelRest[i]);
			fWheelRest[i] -= units;
			while (units != 0) {
				int step = std::clamp(units, -120, 120);
				units -= step;
				uint16_t flags = i == 0 ? PTR_FLAGS_WHEEL : PTR_FLAGS_HWHEEL;
				// A 9-bit number in two's complement.
				flags |= step < 0
					? PTR_FLAGS_WHEEL_NEGATIVE | (0x100 + step) : step;
				(void)freerdp_input_send_mouse_event(
					fContext->client.context.input, flags, 0, 0);
			}
		}
	});
}


void
RdpSession::ResizeDesktop(int width, int height, int textScale)
{
	_Post([=, this] {
		fWantedWidth = std::clamp(width, kMinDesktopSize, kMaxDesktopSize) & ~1;
		fWantedHeight = std::clamp(height, kMinDesktopSize, kMaxDesktopSize);
		fWantedScale = textScale;
		if (fResizePosted)
			return;
		fResizePosted = true;
		_Post([this] {
			fResizePosted = false;
			_SendResize();
		}, kResizeDelay);
	});
}


void
RdpSession::_SendResize()
{
	// FreeRDP frees the channel in this thread, so the pointer stays valid here.
	DispClientContext* display;
	{
		std::lock_guard<std::mutex> lock(fDisplayLock);
		display = fDisplayReady ? fDisplay : NULL;
	}
	if (display == NULL || fWantedWidth == 0)
		return;		// DisplayCaps() calls again
	if (fWantedWidth == fWidth && fWantedHeight == fHeight
		&& fWantedScale == fConnection.textScale)
		return;
	DISPLAY_CONTROL_MONITOR_LAYOUT monitor = {};
	monitor.Flags = DISPLAY_CONTROL_MONITOR_PRIMARY;
	monitor.Width = fWantedWidth;
	monitor.Height = fWantedHeight;
	monitor.DesktopScaleFactor = fWantedScale;
	monitor.DeviceScaleFactor = 100;
	if (display->SendMonitorLayout(display, 1, &monitor) == CHANNEL_RC_OK) {
		fWidth = fWantedWidth;
		fHeight = fWantedHeight;
		fConnection.textScale = fWantedScale;
	}
}


void
RdpSession::OfferText(const std::string& text)
{
	_Post([=, this] {
		if (fClipboard != NULL)
			fClipboard->OfferText(text);
	});
}


void
RdpSession::OfferFiles(const std::vector<std::string>& paths)
{
	_Post([=, this] {
		if (fClipboard != NULL)
			fClipboard->OfferFiles(paths);
	});
}


void
RdpSession::OfferNothing()
{
	_Post([this] {
		if (fClipboard != NULL)
			fClipboard->OfferNothing();
	});
}


void
RdpSession::FetchFiles(uint32_t offer, const std::string& folder)
{
	_Post([=, this] {
		if (fClipboard != NULL)
			fClipboard->FetchFiles(offer, folder);
	});
}


void
RdpSession::CancelFiles()
{
	_Post([this] {
		if (fClipboard != NULL)
			fClipboard->CancelFiles();
	});
}
