/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef CONNECTION_H
#define CONNECTION_H

#include <stdint.h>
#include <string>

static const uint16_t kDefaultPort = 3389;

// Limits of the display control channel ([MS-RDPEDISP] 2.2.2.2.1).
static const int kMinDesktopSize = 200;
static const int kMaxDesktopSize = 8192;

struct Connection {
	std::string	id;				// random, names the saved password
	std::string	name;
	std::string	host;
	uint16_t	port = kDefaultPort;
	std::string	user;			// "user", "DOMAIN\user", or "user@domain"

	bool		matchWindow = true;	// the remote desktop follows the window's size
	int			width = 1920;		// otherwise it has this size
	int			height = 1080;
	bool		scaleToFit = true;	// shrink or enlarge the picture to the window
	int			textScale = 100;	// percent, for text and controls on the remote side
	bool		fullScreen = false;

	bool		shareText = true;
	bool		shareFiles = true;
	// The encryption from before TLS. It does not show who the server is.
	bool		allowOldSecurity = false;
	uint32_t	keyboardLayout = 0;	// a Windows layout, or 0 to follow the keymap

	std::string	Title() const;
	std::string	Address() const;	// the port only if it is not the default
	void		Validate();			// puts numbers from a file into their ranges
};

// Accepts "host", "host:port", "[IPv6]:port", and a bare IPv6 address.
bool ParseAddress(const std::string& text, std::string& host, uint16_t& port);

void SplitUser(const std::string& text, std::string& domain, std::string& user);

#endif
