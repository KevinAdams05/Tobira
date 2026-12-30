/*
 * Copyright 2026 Kevin Adams
 * SPDX-License-Identifier: MIT
 */
#ifndef VAULT_H
#define VAULT_H

#include <stdint.h>
#include <map>
#include <mutex>
#include <string>
#include <vector>

struct Connection;

// The saved passwords, in a file that is useless without the master password.
//
// Each password is sealed with AES-256-GCM under a random key. That key is sealed
// under a second one, which scrypt derives from the master password. The connection's
// computer, port, and user are authenticated with each password, so nobody can get a
// password sent to another computer by changing the list of connections.
class Vault {
public:
	enum Result {
		kOk,
		kWrongPassword,		// or the file was changed
		kLocked,
		kNotFound,
		kExists,
		kDamaged,
		kFileError,
		kError
	};

	explicit				Vault(const std::string& path);
							~Vault();

			Result			Load();		// kNotFound if there is no file yet

			bool			Exists() const;
			bool			IsUnlocked() const;
			bool			Has(const std::string& id) const;

			// Fails with kExists if there is a file, even one that cannot be read.
			Result			Create(const std::string& masterPassword);
			Result			Unlock(const std::string& masterPassword);
			void			Lock();
			Result			ChangeMasterPassword(const std::string& current,
								const std::string& replacement);
			Result			DeleteAll();

			Result			Get(const Connection& connection,
								std::string& password) const;
			Result			Set(const Connection& connection,
								const std::string& password);
			Result			Remove(const std::string& id);

	static	const size_t	kMinMasterLength = 8;

private:
			typedef std::vector<uint8_t> Bytes;

			struct Kdf {
				uint64_t	n = 1 << 16;	// 64 MB
				uint32_t	r = 8;
				uint32_t	p = 1;
				Bytes		salt;
			};

			Result			_Unwrap(const std::string& masterPassword,
								Bytes& key) const;
			Result			_Wrap(const std::string& masterPassword,
								const Bytes& key, Kdf& kdf, Bytes& wrapped) const;
			Result			_Save(const Kdf& kdf, const Bytes& wrapped,
								const std::map<std::string, Bytes>& entries) const;
			void			_Forget();

	mutable	std::mutex		fLock;
			std::string		fPath;
			bool			fExists;
			Kdf				fKdf;
			Bytes			fWrappedKey;
			Bytes			fKey;		// empty while locked
			std::map<std::string, Bytes> fEntries;
};

void WipeString(std::string& text);

// A random name for a new connection.
std::string NewId();

#endif
