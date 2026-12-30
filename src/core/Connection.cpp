/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "Connection.h"

#include <algorithm>


static std::string
Trim(const std::string& text)
{
	size_t start = text.find_first_not_of(" \t\r\n");
	if (start == std::string::npos)
		return "";
	return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}


std::string
Connection::Title() const
{
	return name.empty() ? Address() : name;
}


std::string
Connection::Address() const
{
	if (port == kDefaultPort)
		return host;
	std::string text = host.find(':') != std::string::npos
		? "[" + host + "]" : host;
	return text + ":" + std::to_string(port);
}


void
Connection::Validate()
{
	if (port == 0)
		port = kDefaultPort;
	width = std::clamp(width, kMinDesktopSize, kMaxDesktopSize) & ~1;
	height = std::clamp(height, kMinDesktopSize, kMaxDesktopSize);
	// Windows ignores scale factors outside this range ([MS-RDPEDISP]).
	textScale = std::clamp(textScale, 100, 500);
}


bool
ParseAddress(const std::string& input, std::string& host, uint16_t& port)
{
	std::string text = Trim(input);
	std::string name = text;
	std::string number;

	if (!text.empty() && text[0] == '[') {
		size_t end = text.find(']');
		if (end == std::string::npos)
			return false;
		name = text.substr(1, end - 1);
		if (end + 1 < text.size()) {
			if (text[end + 1] != ':')
				return false;
			number = text.substr(end + 2);
			if (number.empty())
				return false;
		}
	} else if (std::count(text.begin(), text.end(), ':') == 1) {
		size_t colon = text.find(':');
		name = text.substr(0, colon);
		number = text.substr(colon + 1);
		if (number.empty())
			return false;
	}

	if (name.empty() || name.size() > 255
		|| name.find_first_of(" \t\r\n/\\[]@") != std::string::npos)
		return false;

	unsigned long value = kDefaultPort;
	if (!number.empty()) {
		if (number.size() > 5
			|| number.find_first_not_of("0123456789") != std::string::npos)
			return false;
		value = std::stoul(number);
		if (value == 0 || value > 65535)
			return false;
	}
	host = name;
	port = (uint16_t)value;
	return true;
}


void
SplitUser(const std::string& text, std::string& domain, std::string& user)
{
	// "user@domain" goes to the server as it is.
	size_t slash = text.find('\\');
	domain = slash == std::string::npos ? "" : text.substr(0, slash);
	user = slash == std::string::npos ? text : text.substr(slash + 1);
}
