/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */

// The RDP engine without a window, driven by lines on stdin. engine-test.py uses it.
//
//   probe SETTINGS_DIR HOST[:PORT] USER PASSWORD WIDTH HEIGHT [fixed]
//
//   PROBE_REJECT, PROBE_ONCE: the answer to certificates   PROBE_OLD: allow old security
//
//   key CODE 0|1        mouse X Y           button N 0|1 X Y     wheel V H
//   text TEXT           files PATH...       fetch OFFER DIR      cancel
//   resize W H SCALE    save FILE.ppm       locks C N S          quit

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <condition_variable>
#include <iostream>
#include <mutex>
#include <sstream>

#include "RdpSession.h"
#include "Transfer.h"


class Probe : public SessionListener {
public:
	std::mutex				lock;
	std::vector<uint32_t>	frame;
	int						width = 0;
	int						height = 0;
	int						paints = 0;
	bool					ended = false;
	std::condition_variable	changed;
	CertificateAnswer		answer = kTrustCertificate;

	void Say(const std::string& line)
	{
		static std::mutex sLock;
		std::lock_guard<std::mutex> guard(sLock);
		std::cout << line << std::endl;
	}

	virtual void SessionConnected(int w, int h)
	{
		Say("connected " + std::to_string(w) + " " + std::to_string(h));
	}

	virtual void SessionResized(int w, int h)
	{
		Say("resized " + std::to_string(w) + " " + std::to_string(h));
	}

	virtual void SessionPainted(const uint32_t* pixels, size_t stride, int w,
		int h, const std::vector<PixelRect>& rects)
	{
		std::lock_guard<std::mutex> guard(lock);
		if (w != width || h != height) {
			width = w;
			height = h;
			frame.assign(w * h, 0);
		}
		for (const PixelRect& rect : rects) {
			for (int y = rect.y; y < rect.y + rect.height; y++) {
				memcpy(&frame[y * w + rect.x],
					(const uint8_t*)pixels + y * stride + rect.x * 4,
					rect.width * 4);
			}
		}
		if (paints++ == 0)
			Say("painted");
	}

	virtual void SessionPointer(const uint32_t* pixels, int w, int h, int, int)
	{
		Say(std::string("pointer ") + (pixels ? "shape " : "none ")
			+ std::to_string(w) + " " + std::to_string(h));
	}

	virtual CertificateAnswer SessionCertificate(const ServerCertificate& c)
	{
		Say("certificate " + c.fingerprint + (c.changed ? " changed" : " new"));
		return answer;
	}

	virtual void SessionEnded(EndReason reason, const std::string& text)
	{
		Say("ended " + std::to_string(reason) + " " + text);
		std::lock_guard<std::mutex> guard(lock);
		ended = true;
		changed.notify_all();
	}

	virtual void SessionText(const std::string& text)
	{
		Say("text " + std::to_string(text.size()) + " "
			+ std::to_string(std::hash<std::string>()(text)) + " "
			+ text.substr(0, text.find('\n')).substr(0, 60));
	}

	virtual void SessionFilesOffered(const FileOffer& offer)
	{
		Say("offered " + std::to_string(offer.files) + " "
			+ std::to_string(offer.bytes) + " " + std::to_string(offer.id));
	}

	virtual void SessionFilesProgress(uint64_t done, uint64_t total)
	{
		Say("progress " + std::to_string(done) + " " + std::to_string(total));
	}

	virtual void SessionFilesDone(const std::vector<std::string>& paths,
		const std::string& error)
	{
		Say("files " + std::to_string(paths.size()) + " " + error);
	}

	virtual void SessionClipboardError(const std::string& error)
	{
		Say("refused " + error);
	}
};


int
main(int argc, char** argv)
{
	if (argc < 7) {
		fprintf(stderr, "Usage: probe DIR HOST[:PORT] USER PASSWORD W H [fixed]\n");
		return 2;
	}
	Connection connection;
	if (!ParseAddress(argv[2], connection.host, connection.port))
		return 2;
	connection.user = argv[3];
	int width = atoi(argv[5]);
	int height = atoi(argv[6]);
	if (argc > 7) {
		connection.matchWindow = false;
		connection.width = width;
		connection.height = height;
	}
	connection.allowOldSecurity = getenv("PROBE_OLD") != NULL;
	Probe probe;
	if (getenv("PROBE_REJECT") != NULL)
		probe.answer = kRejectCertificate;
	if (getenv("PROBE_ONCE") != NULL)
		probe.answer = kTrustCertificateOnce;
	RdpSession session(probe, argv[1]);
	if (!session.Start(connection, argv[4], width, height))
		return 1;

	std::string line;
	while (std::getline(std::cin, line)) {
		std::istringstream words(line);
		std::string command;
		words >> command;
		int a = 0, b = 0, c = 0, d = 0;
		if (command == "key") {
			words >> a >> b;
			session.SendKey(a, b != 0);
		} else if (command == "mouse") {
			words >> a >> b;
			session.SendMouse(a, b);
		} else if (command == "button") {
			words >> a >> b >> c >> d;
			session.SendButton(a, b != 0, c, d);
		} else if (command == "wheel") {
			double v = 0, h = 0;
			words >> v >> h;
			session.SendWheel(v, h);
		} else if (command == "locks") {
			words >> a >> b >> c;
			session.SendLocks(a, b, c);
		} else if (command == "text") {
			std::string text = line.size() > 5 ? line.substr(5) : "";
			if (text.size() > 1 && text[0] == '@') {
				FILE* file = fopen(text.c_str() + 1, "rb");
				text.clear();
				char buffer[4096];
				size_t got;
				while (file && (got = fread(buffer, 1, 4096, file)) > 0)
					text.append(buffer, got);
				if (file)
					fclose(file);
			}
			session.OfferText(text);
		} else if (command == "files") {
			std::vector<std::string> paths;
			for (std::string path; words >> path;)
				paths.push_back(path);
			session.OfferFiles(paths);
		} else if (command == "fetch") {
			std::string folder;
			words >> a >> folder;
			session.FetchFiles(a, folder);
		} else if (command == "cancel")
			session.CancelFiles();
		else if (command == "resize") {
			words >> a >> b >> c;
			session.ResizeDesktop(a, b, c);
		} else if (command == "save") {
			std::string path;
			words >> path;
			std::lock_guard<std::mutex> guard(probe.lock);
			FILE* file = fopen(path.c_str(), "wb");
			fprintf(file, "P6\n%d %d\n255\n", probe.width, probe.height);
			for (uint32_t pixel : probe.frame) {
				fputc(pixel >> 16, file);
				fputc(pixel >> 8, file);
				fputc(pixel, file);
			}
			fclose(file);
			probe.Say("saved " + std::to_string(probe.paints));
		} else if (command == "quit")
			break;
	}
	session.Stop();
	return 0;
}
