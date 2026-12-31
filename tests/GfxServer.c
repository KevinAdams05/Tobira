/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */

/* An RDP server for tests that uses the graphics pipeline, as Windows does. It shows a
 * picture (a binary PPM) with a moving bar, and follows requests for another size.
 *
 *   gfx-server PICTURE.ppm FOLDER PORT [OPTION...]
 *
 * Options: /gfx, /gfx-progressive, /gfx-rfx, /gfx-planar, and /redraw, each with :on or
 * :off. There is no login. FOLDER/shadow has the certificate, in shadow.crt and shadow.key. */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <freerdp/server/shadow.h>
#include <freerdp/freerdp.h>
#include <winpr/collections.h>
#include <winpr/interlocked.h>
#include <winpr/ssl.h>
#include <winpr/synch.h>
#include <winpr/sysinfo.h>
#include <winpr/thread.h>
#include <winpr/winsock.h>

typedef struct {
	rdpShadowSubsystem common;
	HANDLE thread;
	HANDLE stop;
} Picture;

static BYTE* sPixels;
static int sWidth, sHeight;
static bool sRedraw;	/* the whole desktop, every time */
static volatile LONG sScreen[2], sWanted[2];


static UINT32
EnumMonitors(MONITOR_DEF* monitors, UINT32 max)
{
	if (max < 1)
		return 0;
	memset(monitors, 0, sizeof(*monitors));
	monitors->right = sScreen[0] - 1;
	monitors->bottom = sScreen[1] - 1;
	monitors->flags = 1;
	return 1;
}


static void
Fill(rdpShadowSurface* surface, UINT32 top, UINT32 bottom)
{
	for (UINT32 y = top; y < bottom && y < surface->height; y++) {
		UINT32* out = (UINT32*)(surface->data + (size_t)y * surface->scanline);
		const BYTE* in = sPixels + (size_t)(y % sHeight) * sWidth * 3;
		for (UINT32 x = 0; x < surface->width; x++) {
			const BYTE* p = in + (x % sWidth) * 3;
			out[x] = 0xff000000u | (p[0] << 16) | (p[1] << 8) | p[2];
		}
	}
}


static DWORD WINAPI
Run(LPVOID data)
{
	Picture* picture = data;
	rdpShadowServer* server = picture->common.server;
	bool all = true;
	UINT32 frames = 0;
	UINT64 since = GetTickCount64();
	for (UINT32 step = 0; WaitForSingleObject(picture->stop, 50) == WAIT_TIMEOUT;
			step++) {
		wMessage message;
		while (MessageQueue_Peek(picture->common.MsgPipe->In, &message, TRUE)) {
			all = true;
			if (message.Free)
				message.Free(&message);
		}
		if (sWanted[0] != 0 && (sWanted[0] != sScreen[0]
				|| sWanted[1] != sScreen[1])) {
			sScreen[0] = sWanted[0];
			sScreen[1] = sWanted[1];
			picture->common.numMonitors = EnumMonitors(picture->common.monitors, 16);
			picture->common.virtualScreen = picture->common.monitors[0];
			printf("screen %d %d %s\n", (int)sScreen[0], (int)sScreen[1],
				shadow_screen_resize(server->screen) ? "ok" : "failed");
			all = true;
		}

		rdpShadowSurface* surface = server->surface;
		EnterCriticalSection(&surface->lock);
		RECTANGLE_16 rect = { 0, 0, (UINT16)surface->width, (UINT16)surface->height };
		if (all)
			Fill(surface, 0, surface->height);
		else {
			rect.top = (UINT16)(surface->height / 2);
			rect.bottom = rect.top + 24;
		}
		UINT32 mid = surface->height / 2;
		for (UINT32 y = mid; y < mid + 24; y++) {
			UINT32* out = (UINT32*)(surface->data + (size_t)y * surface->scanline);
			for (UINT32 x = 0; x < surface->width; x++)
				out[x] = (x + step * 16) % 400 < 200 ? 0xffe05020 : 0xff2080e0;
		}
		(void)region16_union_rect(&surface->invalidRegion, &surface->invalidRegion,
			&rect);
		LeaveCriticalSection(&surface->lock);
		all = sRedraw;
		if (++frames == 100) {
			printf("%.1f frames/s\n", 100000.0 / (double)(GetTickCount64() - since));
			since = GetTickCount64();
			frames = 0;
		}
		if (ArrayList_Count(server->clients) > 0)
			shadow_subsystem_frame_update(&picture->common);
		EnterCriticalSection(&surface->lock);
		region16_clear(&surface->invalidRegion);
		LeaveCriticalSection(&surface->lock);
	}
	return 0;
}


static BOOL
Key(rdpShadowSubsystem* s, rdpShadowClient* c, UINT16 flags, UINT8 code)
{
	(void)s; (void)c;
	printf("key %02x flags %04x\n", code, flags);
	return TRUE;
}


static BOOL
Mouse(rdpShadowSubsystem* s, rdpShadowClient* c, UINT16 flags, UINT16 x, UINT16 y)
{
	(void)s; (void)c;
	if (flags != 0x0800)
		printf("mouse %d %d flags %04x\n", x, y, flags);
	return TRUE;
}


static BOOL
Resize(rdpShadowSubsystem* s, rdpShadowClient* c, UINT32 width, UINT32 height)
{
	(void)s; (void)c;
	printf("wanted %u %u\n", width, height);
	InterlockedExchange(&sWanted[1], height);
	InterlockedExchange(&sWanted[0], width);
	return TRUE;
}


static BOOL
Connected(rdpShadowSubsystem* s, rdpShadowClient* c)
{
	(void)s; (void)c;
	printf("client\n");
	return TRUE;
}


static int
Init(rdpShadowSubsystem* subsystem)
{
	subsystem->numMonitors = EnumMonitors(subsystem->monitors, 16);
	subsystem->virtualScreen = subsystem->monitors[0];
	subsystem->KeyboardEvent = Key;
	subsystem->MouseEvent = Mouse;
	subsystem->ClientResize = Resize;
	subsystem->ClientConnect = Connected;
	return 1;
}


static int
Uninit(rdpShadowSubsystem* subsystem)
{
	(void)subsystem;
	return 1;
}


static int
Start(rdpShadowSubsystem* subsystem)
{
	Picture* picture = (Picture*)subsystem;
	picture->stop = CreateEvent(NULL, TRUE, FALSE, NULL);
	picture->thread = CreateThread(NULL, 0, Run, picture, 0, NULL);
	return picture->thread != NULL ? 1 : -1;
}


static int
Stop(rdpShadowSubsystem* subsystem)
{
	Picture* picture = (Picture*)subsystem;
	SetEvent(picture->stop);
	WaitForSingleObject(picture->thread, INFINITE);
	return 1;
}


static rdpShadowSubsystem*
New(void)
{
	return calloc(1, sizeof(Picture));
}


static void
Free(rdpShadowSubsystem* subsystem)
{
	free(subsystem);
}


static int
Entry(RDP_SHADOW_ENTRY_POINTS* points)
{
	points->New = New;
	points->Free = Free;
	points->Init = Init;
	points->Uninit = Uninit;
	points->Start = Start;
	points->Stop = Stop;
	points->EnumMonitors = EnumMonitors;
	return 1;
}


int
main(int argc, char** argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	FILE* file = argc > 3 ? fopen(argv[1], "rb") : NULL;
	if (file == NULL || fscanf(file, "P6 %d %d 255", &sWidth, &sHeight) != 2) {
		fprintf(stderr, "Usage: gfx-server PICTURE.ppm FOLDER PORT "
			"[OPTION...]\n");
		return 1;
	}
	fgetc(file);
	size_t size = (size_t)sWidth * sHeight * 3;
	sPixels = malloc(size);
	if (sPixels == NULL || fread(sPixels, 1, size, file) != size)
		return 1;
	sScreen[0] = sWidth;
	sScreen[1] = sHeight;

	WSADATA wsa;
	winpr_InitializeSSL(WINPR_SSL_INIT_DEFAULT);
	WSAStartup(MAKEWORD(2, 2), &wsa);
	shadow_subsystem_set_entry(Entry);
	rdpShadowServer* server = shadow_server_new();
	server->port = atoi(argv[3]);
	server->authentication = FALSE;
	for (int i = 4; i < argc; i++) {
		bool on = strstr(argv[i], ":on") != NULL;
		if (strncmp(argv[i], "/redraw", 7) == 0)
			sRedraw = on;
		else if (strncmp(argv[i], "/gfx-progressive", 16) == 0)
			(void)freerdp_settings_set_bool(server->settings,
				FreeRDP_GfxProgressive, on);
		else if (strncmp(argv[i], "/gfx-rfx", 8) == 0)
			(void)freerdp_settings_set_bool(server->settings,
				FreeRDP_RemoteFxCodec, on);
		else if (strncmp(argv[i], "/gfx-planar", 11) == 0)
			(void)freerdp_settings_set_bool(server->settings, FreeRDP_GfxPlanar, on);
		else if (strncmp(argv[i], "/gfx:", 5) == 0)
			(void)freerdp_settings_set_bool(server->settings,
				FreeRDP_SupportGraphicsPipeline, on);
	}
	bool oldSecurity = false;
	for (int i = 4; i < argc; i++)
		oldSecurity |= strcmp(argv[i], "/sec:rdp") == 0;
	server->ConfigPath = _strdup(argv[2]);
	if (shadow_server_init(server) < 0
		|| !freerdp_settings_set_bool(server->settings, FreeRDP_NlaSecurity, FALSE)
		|| !freerdp_settings_set_bool(server->settings, FreeRDP_ExtSecurity, FALSE)
		|| !freerdp_settings_set_bool(server->settings, FreeRDP_TlsSecurity,
			!oldSecurity)
		|| !freerdp_settings_set_bool(server->settings, FreeRDP_RdpSecurity,
			oldSecurity)
		|| shadow_server_start(server) < 0) {
		fprintf(stderr, "cannot start\n");
		return 1;
	}
	printf("listening\n");
	WaitForSingleObject(server->thread, INFINITE);
	return 0;
}
