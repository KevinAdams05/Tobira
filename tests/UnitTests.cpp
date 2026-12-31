/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <fstream>
#include <set>
#include <sstream>

#include "Connection.h"
#include "Keys.h"
#include "Scaler.h"
#include "Transfer.h"
#include "Vault.h"

static int sFailures = 0;
static int sChecks = 0;

#define CHECK(condition) \
	do { \
		sChecks++; \
		if (!(condition)) { \
			sFailures++; \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
		} \
	} while (0)


static std::string
ReadAll(const std::string& path)
{
	std::ifstream file(path, std::ios::binary);
	std::ostringstream text;
	text << file.rdbuf();
	return text.str();
}


static void
WriteAll(const std::string& path, const std::string& text)
{
	std::ofstream(path, std::ios::binary) << text;
}


static void
TestConnection()
{
	std::string host;
	uint16_t port;
	CHECK(ParseAddress(" pc1 ", host, port) && host == "pc1" && port == 3389);
	CHECK(ParseAddress("pc1:3390", host, port) && host == "pc1" && port == 3390);
	CHECK(ParseAddress("fe80::1", host, port) && host == "fe80::1"
		&& port == 3389);
	CHECK(ParseAddress("[fe80::1]:99", host, port) && host == "fe80::1"
		&& port == 99);
	for (const char* bad : { "", " ", "pc1:", "pc1:0", "pc1:65536", "pc1:abc",
			"a b", "[::1", "[::1]x", "[::1]:", "user@pc", "pc1:999999", "a/b" })
		CHECK(!ParseAddress(bad, host, port));

	Connection c;
	c.host = "fe80::1";
	c.port = 99;
	CHECK(c.Address() == "[fe80::1]:99" && c.Title() == c.Address());
	c.name = "Office";
	c.width = 99999;
	c.height = -5;
	c.textScale = 20;
	c.port = 0;
	c.Validate();
	CHECK(c.Title() == "Office" && c.width == 8192 && c.height == 200
		&& c.textScale == 100 && c.port == 3389);

	std::string domain, user;
	SplitUser("CORP\\ann", domain, user);
	CHECK(domain == "CORP" && user == "ann");
	SplitUser("ann@corp.example", domain, user);
	CHECK(domain.empty() && user == "ann@corp.example");
}


static void
TestVault(const std::string& dir)
{
	std::string path = dir + "/passwords";
	Connection a;
	a.id = "a1";
	a.host = "server";
	a.user = "ann";
	Connection b = a;
	b.id = "b2";
	const std::string secret = "correct horse \xc3\xa9";
	std::string got;

	Vault vault(path);
	CHECK(vault.Load() == Vault::kNotFound && !vault.Exists());
	CHECK(vault.Set(a, secret) == Vault::kLocked);
	CHECK(vault.Create("master password") == Vault::kOk && vault.IsUnlocked());
	CHECK(vault.Set(a, secret) == Vault::kOk);
	CHECK(vault.Set(b, "") == Vault::kOk);
	CHECK(vault.Get(a, got) == Vault::kOk && got == secret);
	CHECK(vault.Get(b, got) == Vault::kOk && got.empty());

	struct stat st;
	CHECK(stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
	std::string text = ReadAll(path);
	CHECK(text.find("horse") == std::string::npos
		&& text.find("server") == std::string::npos);
	// Both entries have the same length: the file does not show the password's.
	std::istringstream lines(text);
	std::set<size_t> lengths;
	for (std::string line; std::getline(lines, line);) {
		if (line.compare(0, 9, "password ") == 0)
			lengths.insert(line.size());
	}
	CHECK(lengths.size() == 1);

	// A second window cannot replace the saved passwords.
	CHECK(vault.Create("other password") == Vault::kExists && vault.Has("a1"));
	CHECK(ReadAll(path) == text);

	// Neither can a start when the file could not be read.
	if (geteuid() != 0) {
		chmod(path.c_str(), 0);
		Vault unreadable(path);
		CHECK(unreadable.Load() == Vault::kFileError && unreadable.Exists());
		CHECK(unreadable.Create("other password") == Vault::kExists);
		chmod(path.c_str(), 0600);
	}
	CHECK(ReadAll(path) == text);

	Vault again(path);
	CHECK(again.Load() == Vault::kOk && again.Has("a1") && !again.IsUnlocked());
	CHECK(again.Get(a, got) == Vault::kLocked);
	CHECK(again.Unlock("Master password") == Vault::kWrongPassword
		&& !again.IsUnlocked());
	CHECK(again.Unlock("master password") == Vault::kOk);
	CHECK(again.Get(a, got) == Vault::kOk && got == secret);

	// A saved password does not open for another computer, port, user, or entry.
	Connection moved = a;
	moved.host = "attacker";
	CHECK(again.Get(moved, got) == Vault::kDamaged);
	moved = a;
	moved.port = 1;
	CHECK(again.Get(moved, got) == Vault::kDamaged);
	moved = a;
	moved.user = "bob";
	CHECK(again.Get(moved, got) == Vault::kDamaged);

	CHECK(again.ChangeMasterPassword("wrong", "new master") ==
		Vault::kWrongPassword);
	CHECK(again.ChangeMasterPassword("master password", "new master") ==
		Vault::kOk);
	again.Lock();
	CHECK(again.Unlock("master password") == Vault::kWrongPassword);
	CHECK(again.Unlock("new master") == Vault::kOk);
	CHECK(again.Get(a, got) == Vault::kOk && got == secret);
	CHECK(again.Remove("a1") == Vault::kOk && !again.Has("a1"));
	CHECK(again.Remove("a1") == Vault::kNotFound);

	// Changed bytes are noticed, and a damaged file is never taken for a new one.
	text = ReadAll(path);
	std::string changed = text;
	char& last = changed[changed.size() - 2];
	last = last == '0' ? '1' : '0';
	WriteAll(path, changed);
	Vault damaged(path);
	CHECK(damaged.Load() == Vault::kOk);
	CHECK(damaged.Unlock("new master") == Vault::kOk);
	CHECK(damaged.Get(b, got) == Vault::kDamaged);
	for (const std::string& bad : { std::string(), std::string("x"),
			text.substr(0, 40), std::string("TOBIRA-VAULT 1\n"),
			std::string("TOBIRA-VAULT 1\nscrypt 1073741824 8 1 "
				"00112233445566778899aabbccddeeff\nkey 00\n") }) {
		WriteAll(path, bad);
		CHECK(damaged.Load() == Vault::kDamaged && damaged.Exists());
	}
	CHECK(damaged.DeleteAll() == Vault::kOk && !damaged.Exists());

	Vault nowhere(dir + "/missing/passwords");
	CHECK(nowhere.Create("master password") == Vault::kFileError);
	CHECK(!nowhere.Exists() && !nowhere.IsUnlocked());
}


static void
TestKeys()
{
	CHECK(ScancodeForKey(0x01) == 0x01);				// Escape
	CHECK(ScancodeForKey(0x3c) == 0x1e);				// A
	CHECK(ScancodeForKey(0x47) == 0x1c);				// Enter
	CHECK(ScancodeForKey(0x5b) == (0x1c | kExtendedKey));	// keypad Enter
	CHECK(ScancodeForKey(0x34) == (0x53 | kExtendedKey));	// Delete
	CHECK(ScancodeForKey(0x65) == 0x53);				// keypad .
	CHECK(ScancodeForKey(0x66) == (0x5b | kExtendedKey));	// left Windows
	CHECK(ScancodeForKey(0x69) == 0x56);				// < on ISO keyboards
	CHECK(ScancodeForKey(0) == 0 && ScancodeForKey(500) == 0);
	std::set<uint32_t> used;
	for (uint32_t key = 1; key < 0x6a; key++) {
		CHECK(ScancodeForKey(key) != 0);
		CHECK(used.insert(ScancodeForKey(key)).second);
	}

	KeyTracker tracker;
	uint8_t states[16] = {};
	auto set = [&states](uint32_t key, bool down) {
		uint8_t bit = 1 << (7 - (key & 7));
		states[key >> 3] = down ? states[key >> 3] | bit : states[key >> 3] & ~bit;
	};
	set(0x5c, true);
	auto changes = tracker.Update(states);
	CHECK(changes.size() == 1 && changes[0].scancode == 0x1d && changes[0].down);
	CHECK(tracker.Update(states).empty() && tracker.IsDown(0x5c));
	set(0x5c, false);
	set(0x4e, true);
	changes = tracker.Update(states);
	CHECK(changes.size() == 2 && !changes[0].down && changes[1].down
		&& changes[1].scancode == 0x2e);
	changes = tracker.ReleaseAll();
	CHECK(changes.size() == 1 && !changes[0].down);

	CHECK(LayoutForKeymap("US") == 0x0409);
	CHECK(LayoutForKeymap("US-International") == 0x20409);
	CHECK(LayoutForKeymap("German (Mac)") == 0x0407);
	CHECK(LayoutForKeymap("Turkish (Type-F)") == 0x1041f);
	CHECK(LayoutForKeymap("") == 0x0409);
}


static std::vector<uint32_t>
Scaled(const std::vector<uint32_t>& source, int sw, int sh, int w, int h)
{
	Scaler scaler;
	scaler.SetSizes(sw, sh, w, h);
	std::vector<uint32_t> target(w * h, 0x12345678);
	PixelRect all;
	all.width = w;
	all.height = h;
	scaler.Scale(source.data(), sw * 4, target.data(), w * 4, all);
	return target;
}


static void
TestScaler()
{
	// A flat color stays exactly the same at any ratio.
	std::vector<uint32_t> flat(97 * 61, 0xff123456);
	for (int w : { 1, 10, 48, 96, 97, 98, 200, 333 }) {
		auto result = Scaled(flat, 97, 61, w, w);
		bool same = true;
		for (uint32_t pixel : result)
			same = same && pixel == 0xff123456;
		CHECK(same);
	}

	// Half the size: the average of each 2×2 block, so thin lines stay visible.
	std::vector<uint32_t> lines(8 * 8);
	for (int i = 0; i < 64; i++)
		lines[i] = (i % 8) % 2 == 0 ? 0xffffffff : 0xff000000;
	for (uint32_t pixel : Scaled(lines, 8, 8, 4, 4))
		CHECK((pixel & 0xff) >= 127 && (pixel & 0xff) <= 128);

	// Redoing only the affected part gives the same as redoing everything.
	srand(1);
	for (int round = 0; round < 300; round++) {
		int sw = 1 + rand() % 120, sh = 1 + rand() % 120;
		int w = 1 + rand() % 160, h = 1 + rand() % 160;
		std::vector<uint32_t> source(sw * sh);
		for (uint32_t& pixel : source)
			pixel = 0xff000000 | (rand() & 0xffffff);
		std::vector<uint32_t> partly = Scaled(source, sw, sh, w, h);
		PixelRect dirty;
		dirty.x = rand() % sw;
		dirty.y = rand() % sh;
		dirty.width = 1 + rand() % (sw - dirty.x);
		dirty.height = 1 + rand() % (sh - dirty.y);
		for (int y = dirty.y; y < dirty.y + dirty.height; y++) {
			for (int x = dirty.x; x < dirty.x + dirty.width; x++)
				source[y * sw + x] = 0xff000000 | (rand() & 0xffffff);
		}
		Scaler scaler;
		scaler.SetSizes(sw, sh, w, h);
		scaler.Scale(source.data(), sw * 4, partly.data(), w * 4,
			scaler.Affected(dirty));
		CHECK(partly == Scaled(source, sw, sh, w, h));
	}

	int w, h;
	FitSize(3840, 2160, 1920, 1040, w, h);
	CHECK(w == 1849 && h == 1040);
	FitSize(3840, 2160, 1000, 2000, w, h);
	CHECK(w == 1000 && h == 563);
	FitSize(1920, 1200, 0, 0, w, h);
	CHECK(w == 1 && h == 1);

	std::vector<uint32_t> big(3840 * 2160, 0xff808080);
	Scaler scaler;
	scaler.SetSizes(3840, 2160, 1920, 1080);
	std::vector<uint32_t> target(1920 * 1080);
	PixelRect all;
	all.width = 1920;
	all.height = 1080;
	auto start = std::chrono::steady_clock::now();
	for (int i = 0; i < 10; i++)
		scaler.Scale(big.data(), 3840 * 4, target.data(), 1920 * 4, all);
	printf("a whole 4K frame to 1080p: %.1f ms\n",
		std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - start).count() / 10);
}


static void
TestTransfer(const std::string& dir)
{
	const std::string text = "one\ntw\xc3\xb6\n\xf0\x9f\x98\x80";
	std::vector<uint8_t> windows = TextToWindows(text);
	CHECK(windows.size() == (3 + 2 + 3 + 2 + 2 + 1) * 2);
	CHECK(TextFromWindows(windows.data(), windows.size()) == text);
	CHECK(TextToWindows("a\r\nb").size() == 10);
	CHECK(TextFromWindows((const uint8_t*)"a\0\r\0", 4) == "a\r");
	CHECK(TextFromWindows((const uint8_t*)"a", 1).empty());
	CHECK(TextFromWindows(NULL, 0).empty());
	const uint16_t lone[] = { 0xd800, 'x' };
	CHECK(Utf16ToUtf8(lone, 2) == "\xef\xbf\xbdx");
	for (const char* bad : { "\xff", "\xc0\x80", "\xe2\x82", "\xed\xa0\x80" })
		CHECK(Utf8ToUtf16(bad)[0] == 0xfffd);

	CHECK(SafeRelativePath("a.txt") == "a.txt");
	CHECK(SafeRelativePath("dir\\sub\\a.txt") == "dir/sub/a.txt");
	for (const char* bad : { "", "..", "..\\a", "a\\..\\b", "\\a", "/etc/x",
			"a\\", "a\\\\b", "a/../../b", "." })
		CHECK(SafeRelativePath(bad).empty());
	CHECK(SafeRelativePath("a\nb") == "a_b");
	CHECK(SafeRelativePath("... ") == "... ");

	mkdir((dir + "/f").c_str(), 0755);
	mkdir((dir + "/f/empty").c_str(), 0755);
	WriteAll(dir + "/f/a:b.txt", "hello");
	CHECK(symlink("/", (dir + "/f/root").c_str()) == 0);
	std::vector<LocalFile> files;
	std::string error;
	CHECK(CollectFiles({ dir + "/f" }, files, error) && files.size() == 3);
	CHECK(files.size() == 3 && files[0].name == "f" && files[0].folder
		&& files[1].name == "f\\a_b.txt" && files[1].size == 5
		&& files[2].name == "f\\empty" && files[2].folder);
	CHECK(!CollectFiles({ dir + "/gone" }, files, error) && files.empty()
		&& !error.empty());

	std::set<std::string> folders;
	CHECK(AddParentFolders("a.txt", folders) && folders.empty());
	CHECK(AddParentFolders("a/b/c.txt", folders)
		&& folders == std::set<std::string>({ "a", "a/b" }));
	CHECK(AddParentFolders("a/b/d.txt", folders) && folders.size() == 2);
	CHECK(AddParentFolders("a/x/d.txt", folders) && folders.size() == 3);
	CHECK(AddParentFolders("", folders) && folders.size() == 3);
	bool fits = true;
	for (size_t i = 0; i < 1000 && fits; i++) {
		std::string name = std::to_string(i);
		for (int j = 0; j < 62; j++)
			name += "/a";
		fits = AddParentFolders(name + "/f", folders);
	}
	CHECK(!fits && folders.size() < kMaxFiles + 100);

	FetchAllowance allowance;
	FileOffer offer;
	offer.files = offer.items = 1;
	offer.bytes = 20 << 20;
	CHECK(!allowance.Take(offer));		// unknown size
	offer.sizeKnown = true;
	CHECK(allowance.Take(offer) && allowance.Take(offer));
	CHECK(!allowance.Take(offer));		// 60 MB together
	offer.bytes = 1000;
	CHECK(allowance.Take(offer));
	allowance.UserAgreed();
	offer.bytes = FetchAllowance::kLimit;
	CHECK(!allowance.Take(offer));
	offer.bytes = UINT64_MAX;
	CHECK(!allowance.Take(offer));
	offer.bytes = 0;
	offer.items = kMaxFiles;
	CHECK(!allowance.Take(offer));		// empty files take space as well
	offer.items = 10000;
	CHECK(allowance.Take(offer) && !allowance.Take(offer));

	CHECK(ToFileTime(0) == 116444736000000000ULL);
	CHECK(FromFileTime(ToFileTime(1700000000)) == 1700000000);
	CHECK(SizeText(1) == "1 byte" && SizeText(1536) == "1.5 KB"
		&& SizeText(1ULL << 32) == "4.0 GB" && SizeText(1048575) == "1.0 MB");
}


int
main()
{
	char dir[] = "/tmp/tobira-test-XXXXXX";
	if (mkdtemp(dir) == NULL)
		return 1;
	TestConnection();
	TestVault(dir);
	TestKeys();
	TestScaler();
	TestTransfer(dir);
	if (system((std::string("rm -rf ") + dir).c_str()) != 0)
		return 1;

	printf("%d checks, %d failed\n", sChecks, sFailures);
	return sFailures == 0 ? 0 : 1;
}
