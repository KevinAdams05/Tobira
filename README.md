# Tobira

A remote desktop client for RenkuOS.

Menu showing saved connections
![A 4K desktop scaled down to a window](docs/images/screenshot1.png)

Tobira connecting to a RenkuOS machine (running RenkuRemoteDesktop, a separate server not included with Tobira)
![A 4K desktop scaled down to a window](docs/images/screenshot2.png)

**Status: early development (0.1.1).** Tobira has been tested against test servers and xrdp in virtual
machines. Basic testing against Windows, Linux, and RenkuOS clients has started.

*Tobira* (扉) is Japanese for "door".

## What it does

- Saves connections, or connects to a computer name or address that you type.
- Saves passwords if you want, encrypted with a master password.
- Copies and pastes text and files in both directions.
- Scales the remote desktop to fit the window, or shows it at its actual size with scroll bars.
- Asks the remote computer for the size of the window and follows it when the window changes, or
  uses a fixed size.
- Works in a window or in full screen.
- Warns about certificates that it does not know and about certificates that have changed.

Tobira logs in with Network Level Authentication or with TLS. If a computer offers only the old RDP
encryption, Tobira asks before it connects.

It has no sound, printers, shared folders, Remote Desktop Gateway, multiple monitors, or H.264 video.

## Using it

**Full screen:** press Ctrl+Alt+Enter to enter and leave it. Rest the pointer at the top edge of the
screen to show the menu.

**Shortcuts:** while the remote desktop has the focus, shortcuts such as Alt+W go to the remote
computer. The Keys menu sends combinations that RenkuOS keeps for itself, such as Ctrl+Alt+Delete.

**Files:** copy files in Tracker and paste them on the remote computer, or the other way around. Files
from the remote computer are fetched as soon as you copy them there. Tobira asks first if their size is
unknown or if they would bring the files fetched without asking to more than 50 MB. The fetched files are in the cache folder and are deleted after a day.

## Old RDP encryption

Some computers offer neither TLS nor Network Level Authentication. One example is xrdp on Linux when it
cannot read its TLS key. The old encryption does not show which computer you reached, so somebody on the
network could pretend to be it and read your password. Tobira warns you and connects only if you agree.
To allow it for a saved connection, turn on "Allow the old RDP encryption" in its settings.

It is better to fix the server. On Debian, Ubuntu, and Linux Mint, let xrdp read the key and restart it,
which ends its open sessions:

```sh
sudo adduser xrdp ssl-cert
sudo systemctl restart xrdp
```

## Saved passwords

RenkuOS's own keystore does not encrypt what it stores, so Tobira has its own. Passwords are encrypted
with AES-256-GCM. The key is derived from your master password, which is stored nowhere. You type it
once each time you start Tobira, when a saved password is first needed. "Lock now" in the Passwords menu
locks them again.

If you forget the master password, the saved passwords are lost. "Delete all saved passwords" in the
same menu starts over and keeps your connections.

This protects the file. It does not protect against a program that runs on your computer while the
passwords are unlocked.

## Building

Tobira uses [FreeRDP](https://www.freerdp.com) 3.35 for the protocol and links it statically, with
the small patches in `third_party/patches`. The build has been tried only on Linux, with the RenkuOS SDK
that `setup-sdk.sh` of the `renku-app` skill makes:

```sh
third_party/build-deps.sh      # FreeRDP for the three architectures, once
make -j8 packages              # x86_64, 32-bit, and arm64 packages in build/<arch>/
```

Tests on Linux:

```sh
make test                                                         # unit tests
third_party/build-deps.sh host && make probe                      # the engine without a window
python3 tests/engine-test.py build/host/probe RRD_TEST_SERVER     # needs RenkuRemoteDesktop
tests/build-gfx-server.sh
python3 tests/gfx-test.py build/host/probe build/host/gfx-server  # 4K pictures, all codecs
```

## License

MIT. See [LICENSE](LICENSE). FreeRDP is under the Apache License 2.0.
