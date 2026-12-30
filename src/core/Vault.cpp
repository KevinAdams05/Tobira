/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#include "Vault.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <memory>
#include <sstream>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include "Connection.h"

typedef std::vector<uint8_t> Bytes;

static const char* kMagic = "TOBIRA-VAULT";
static const char* kKeyContext = "tobira vault key 1";
static const size_t kKeySize = 32;
static const size_t kNonceSize = 12;
static const size_t kTagSize = 16;
static const size_t kPadding = 64;
static const size_t kMaxFileSize = 4 << 20;
static const size_t kMaxPassword = 4096;


void
WipeString(std::string& text)
{
	if (!text.empty())
		OPENSSL_cleanse(&text[0], text.size());
	text.clear();
}


static void
Wipe(Bytes& bytes)
{
	if (!bytes.empty())
		OPENSSL_cleanse(bytes.data(), bytes.size());
	bytes.clear();
}


static std::string
ToHex(const uint8_t* data, size_t size)
{
	static const char* kDigits = "0123456789abcdef";
	std::string text;
	text.reserve(size * 2);
	for (size_t i = 0; i < size; i++) {
		text += kDigits[data[i] >> 4];
		text += kDigits[data[i] & 15];
	}
	return text;
}


static bool
FromHex(const std::string& text, Bytes& bytes)
{
	if (text.size() % 2 != 0)
		return false;
	bytes.clear();
	for (size_t i = 0; i < text.size(); i++) {
		char c = text[i];
		int digit = c >= '0' && c <= '9' ? c - '0'
			: c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
		if (digit < 0)
			return false;
		if (i % 2 == 0)
			bytes.push_back(digit << 4);
		else
			bytes.back() |= digit;
	}
	return true;
}


std::string
NewId()
{
	uint8_t bytes[16] = {};
	RAND_bytes(bytes, sizeof(bytes));
	return ToHex(bytes, sizeof(bytes));
}


struct CipherDeleter {
	void operator()(EVP_CIPHER_CTX* c) const { EVP_CIPHER_CTX_free(c); }
};
typedef std::unique_ptr<EVP_CIPHER_CTX, CipherDeleter> Cipher;


// Result: nonce, ciphertext, tag.
static bool
Seal(const Bytes& key, const std::string& context, const Bytes& plain,
	Bytes& sealed)
{
	Cipher cipher(EVP_CIPHER_CTX_new());
	int length;
	sealed.assign(kNonceSize + plain.size() + kTagSize, 0);
	uint8_t* body = sealed.data() + kNonceSize;
	return cipher && key.size() == kKeySize
		&& RAND_bytes(sealed.data(), kNonceSize) == 1
		&& EVP_EncryptInit_ex(cipher.get(), EVP_aes_256_gcm(), NULL,
			key.data(), sealed.data()) == 1
		&& EVP_EncryptUpdate(cipher.get(), NULL, &length,
			(const uint8_t*)context.data(), context.size()) == 1
		&& EVP_EncryptUpdate(cipher.get(), body, &length, plain.data(),
			plain.size()) == 1
		&& EVP_EncryptFinal_ex(cipher.get(), body + length, &length) == 1
		&& EVP_CIPHER_CTX_ctrl(cipher.get(), EVP_CTRL_GCM_GET_TAG, kTagSize,
			body + plain.size()) == 1;
}


static bool
Open(const Bytes& key, const std::string& context, const Bytes& sealed,
	Bytes& plain)
{
	if (key.size() != kKeySize || sealed.size() < kNonceSize + kTagSize)
		return false;
	size_t size = sealed.size() - kNonceSize - kTagSize;
	Bytes tag(sealed.end() - kTagSize, sealed.end());
	Cipher cipher(EVP_CIPHER_CTX_new());
	int length;
	plain.assign(size + 1, 0);
	bool ok = cipher
		&& EVP_DecryptInit_ex(cipher.get(), EVP_aes_256_gcm(), NULL,
			key.data(), sealed.data()) == 1
		&& EVP_DecryptUpdate(cipher.get(), NULL, &length,
			(const uint8_t*)context.data(), context.size()) == 1
		&& EVP_DecryptUpdate(cipher.get(), plain.data(), &length,
			sealed.data() + kNonceSize, size) == 1
		&& EVP_CIPHER_CTX_ctrl(cipher.get(), EVP_CTRL_GCM_SET_TAG, kTagSize,
			tag.data()) == 1
		&& EVP_DecryptFinal_ex(cipher.get(), plain.data() + length, &length)
			== 1;
	if (!ok)
		Wipe(plain);
	else
		plain.resize(size);
	return ok;
}


static std::string
Context(const Connection& connection)
{
	std::string context = "tobira password 1";
	for (const std::string& part : { connection.id, connection.host,
			std::to_string(connection.port), connection.user }) {
		context += '\0';
		context += part;
	}
	return context;
}


Vault::Vault(const std::string& path)
	:
	fPath(path),
	fExists(false)
{
}


Vault::~Vault()
{
	Wipe(fKey);
}


Vault::Result
Vault::Load()
{
	std::lock_guard<std::mutex> lock(fLock);
	_Forget();

	FILE* file = fopen(fPath.c_str(), "r");
	if (file == NULL && errno == ENOENT)
		return kNotFound;
	// The file exists even if it is damaged or cannot be read: do not replace it silently.
	fExists = true;
	if (file == NULL)
		return kFileError;
	std::string text;
	char buffer[4096];
	size_t got;
	while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0
		&& text.size() <= kMaxFileSize)
		text.append(buffer, got);
	bool failed = ferror(file) != 0;
	fclose(file);
	if (failed)
		return kFileError;

	std::istringstream lines(text);
	std::string line;
	if (text.size() > kMaxFileSize || !std::getline(lines, line)
		|| line != std::string(kMagic) + " 1")
		return kDamaged;

	Kdf kdf;
	Bytes wrapped;
	std::map<std::string, Bytes> entries;
	while (std::getline(lines, line)) {
		std::istringstream words(line);
		std::string kind, first, second;
		words >> kind;
		if (kind == "scrypt") {
			// The limits keep a changed file from using up the memory.
			if (!(words >> kdf.n >> kdf.r >> kdf.p >> first)
				|| !FromHex(first, kdf.salt) || kdf.salt.size() < 16
				|| kdf.n < 1 << 14 || kdf.n > 1 << 18
				|| (kdf.n & (kdf.n - 1)) != 0 || kdf.r != 8 || kdf.p < 1
				|| kdf.p > 4)
				return kDamaged;
		} else if (kind == "key") {
			if (!(words >> first) || !FromHex(first, wrapped))
				return kDamaged;
		} else if (kind == "password") {
			if (!(words >> first >> second)
				|| !FromHex(second, entries[first]))
				return kDamaged;
		} else if (!kind.empty())
			return kDamaged;
	}
	if (kdf.salt.empty()
		|| wrapped.size() != kNonceSize + kKeySize + kTagSize)
		return kDamaged;

	fKdf = kdf;
	fWrappedKey = wrapped;
	fEntries = entries;
	return kOk;
}


bool
Vault::Exists() const
{
	std::lock_guard<std::mutex> lock(fLock);
	return fExists;
}


bool
Vault::IsUnlocked() const
{
	std::lock_guard<std::mutex> lock(fLock);
	return !fKey.empty();
}


bool
Vault::Has(const std::string& id) const
{
	std::lock_guard<std::mutex> lock(fLock);
	return fEntries.count(id) != 0;
}


Vault::Result
Vault::Create(const std::string& masterPassword)
{
	std::lock_guard<std::mutex> lock(fLock);
	if (fExists)
		return kExists;
	Bytes key(kKeySize);
	Bytes wrapped;
	Kdf kdf;
	if (RAND_bytes(key.data(), key.size()) != 1)
		return kError;
	Result result = _Wrap(masterPassword, key, kdf, wrapped);
	if (result == kOk)
		result = _Save(kdf, wrapped, {});
	if (result == kOk) {
		_Forget();
		fExists = true;
		fKdf = kdf;
		fWrappedKey = wrapped;
		fKey = key;
	}
	Wipe(key);
	return result;
}


Vault::Result
Vault::Unlock(const std::string& masterPassword)
{
	std::lock_guard<std::mutex> lock(fLock);
	Bytes key;
	Result result = _Unwrap(masterPassword, key);
	if (result == kOk)
		fKey.swap(key);
	Wipe(key);
	return result;
}


void
Vault::Lock()
{
	std::lock_guard<std::mutex> lock(fLock);
	Wipe(fKey);
}


Vault::Result
Vault::ChangeMasterPassword(const std::string& current,
	const std::string& replacement)
{
	std::lock_guard<std::mutex> lock(fLock);
	Bytes key;
	Bytes wrapped;
	Kdf kdf;
	Result result = _Unwrap(current, key);
	if (result == kOk)
		result = _Wrap(replacement, key, kdf, wrapped);
	if (result == kOk)
		result = _Save(kdf, wrapped, fEntries);
	if (result == kOk) {
		fKdf = kdf;
		fWrappedKey = wrapped;
		fKey = key;
	}
	Wipe(key);
	return result;
}


Vault::Result
Vault::DeleteAll()
{
	std::lock_guard<std::mutex> lock(fLock);
	if (unlink(fPath.c_str()) != 0 && errno != ENOENT)
		return kFileError;
	_Forget();
	return kOk;
}


Vault::Result
Vault::Get(const Connection& connection, std::string& password) const
{
	std::lock_guard<std::mutex> lock(fLock);
	auto found = fEntries.find(connection.id);
	if (found == fEntries.end())
		return kNotFound;
	if (fKey.empty())
		return kLocked;

	Bytes plain;
	if (!Open(fKey, Context(connection), found->second, plain))
		return kDamaged;
	size_t size = plain.size() < 2 ? 0 : plain[0] | plain[1] << 8;
	bool ok = plain.size() >= 2 && size <= plain.size() - 2;
	if (ok)
		password.assign((const char*)plain.data() + 2, size);
	Wipe(plain);
	return ok ? kOk : kDamaged;
}


Vault::Result
Vault::Set(const Connection& connection, const std::string& password)
{
	std::lock_guard<std::mutex> lock(fLock);
	if (fKey.empty())
		return kLocked;
	if (password.size() > kMaxPassword || connection.id.empty())
		return kError;

	// Padded, so that the file does not show how long the password is.
	size_t size = password.size() + 2;
	Bytes plain((size + kPadding - 1) / kPadding * kPadding, 0);
	plain[0] = password.size() & 0xff;
	plain[1] = password.size() >> 8;
	memcpy(plain.data() + 2, password.data(), password.size());

	std::map<std::string, Bytes> entries = fEntries;
	bool sealed = Seal(fKey, Context(connection), plain,
		entries[connection.id]);
	Wipe(plain);
	if (!sealed)
		return kError;
	Result result = _Save(fKdf, fWrappedKey, entries);
	if (result == kOk)
		fEntries.swap(entries);
	return result;
}


Vault::Result
Vault::Remove(const std::string& id)
{
	std::lock_guard<std::mutex> lock(fLock);
	std::map<std::string, Bytes> entries = fEntries;
	if (entries.erase(id) == 0)
		return kNotFound;
	Result result = _Save(fKdf, fWrappedKey, entries);
	if (result == kOk)
		fEntries.swap(entries);
	return result;
}


static bool
Derive(const std::string& password, uint64_t n, uint32_t r, uint32_t p,
	const Bytes& salt, Bytes& key)
{
	key.assign(kKeySize, 0);
	return EVP_PBE_scrypt(password.data(), password.size(), salt.data(),
		salt.size(), n, r, p, 128 * n * r + (32 << 20), key.data(),
		key.size()) == 1;
}


Vault::Result
Vault::_Unwrap(const std::string& masterPassword, Bytes& key) const
{
	if (!fExists)
		return kNotFound;
	if (fWrappedKey.empty())
		return kDamaged;
	Bytes outer;
	Result result = kError;
	if (Derive(masterPassword, fKdf.n, fKdf.r, fKdf.p, fKdf.salt, outer))
		result = Open(outer, kKeyContext, fWrappedKey, key)
			? kOk : kWrongPassword;
	Wipe(outer);
	return result;
}


Vault::Result
Vault::_Wrap(const std::string& masterPassword, const Bytes& key, Kdf& kdf,
	Bytes& wrapped) const
{
	kdf.salt.assign(16, 0);
	Bytes outer;
	bool ok = RAND_bytes(kdf.salt.data(), kdf.salt.size()) == 1
		&& Derive(masterPassword, kdf.n, kdf.r, kdf.p, kdf.salt, outer)
		&& Seal(outer, kKeyContext, key, wrapped);
	Wipe(outer);
	return ok ? kOk : kError;
}


// Writes a new file and renames it, so that a crash leaves the old or the new one.
Vault::Result
Vault::_Save(const Kdf& kdf, const Bytes& wrapped,
	const std::map<std::string, Bytes>& entries) const
{
	std::string text = std::string(kMagic) + " 1\nscrypt "
		+ std::to_string(kdf.n) + " " + std::to_string(kdf.r) + " "
		+ std::to_string(kdf.p) + " "
		+ ToHex(kdf.salt.data(), kdf.salt.size()) + "\nkey "
		+ ToHex(wrapped.data(), wrapped.size()) + "\n";
	for (const auto& entry : entries) {
		text += "password " + entry.first + " "
			+ ToHex(entry.second.data(), entry.second.size()) + "\n";
	}

	std::string temporary = fPath + ".new";
	unlink(temporary.c_str());
	int fd = open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0)
		return kFileError;
	size_t written = 0;
	while (written < text.size()) {
		ssize_t count = write(fd, text.data() + written, text.size() - written);
		if (count < 0 && errno == EINTR)
			continue;
		if (count <= 0)
			break;
		written += count;
	}
	bool ok = written == text.size() && fsync(fd) == 0;
	ok = close(fd) == 0 && ok;
	ok = ok && rename(temporary.c_str(), fPath.c_str()) == 0;
	if (!ok)
		unlink(temporary.c_str());
	return ok ? kOk : kFileError;
}


void
Vault::_Forget()
{
	Wipe(fKey);
	fExists = false;
	fKdf = Kdf();
	fWrappedKey.clear();
	fEntries.clear();
}
