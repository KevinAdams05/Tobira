#!/usr/bin/env python3
"""Tests the RDP engine on the workstation against RenkuRemoteDesktop's test server.

    python3 tests/engine-test.py PROBE RRD_TEST_SERVER

RRD_TEST_SERVER is build/Linux/rrd-test-server of the RenkuRemoteDesktop project.
"""
import hashlib
import os
import queue
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

PASSWORD = "test pässword 1"
failures = 0
SUPPRESSIONS = tempfile.NamedTemporaryFile("w", suffix=".supp")
SUPPRESSIONS.write("leak:aad_clouds_init\n")
SUPPRESSIONS.flush()


def check(name, ok, detail=""):
    global failures
    failures += not ok
    print(f"{'PASS' if ok else 'FAIL'} {name}" + (f"  {detail}" if detail and not ok else ""),
          flush=True)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Process:
    def __init__(self, args, **kwargs):
        env = dict(os.environ, **kwargs)
        # FreeRDP allocates this once and never frees it.
        env["LSAN_OPTIONS"] = "print_suppressions=0:suppressions=" + SUPPRESSIONS.name
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, env=env, errors="replace")
        self.lines = queue.Queue()
        self.seen = []
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.p.stdout:
            self.lines.put(line.rstrip("\n"))
        self.lines.put(None)

    def expect(self, pattern, timeout=8):
        end = time.time() + timeout
        while True:
            try:
                line = self.lines.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                return None
            if line is None:
                return None
            self.seen.append(line)
            m = re.search(pattern, line)
            if m:
                return m

    def say(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()

    def end(self):
        try:
            self.say("quit")
        except OSError:
            pass
        try:
            return self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
            return None


def digest(folder):
    result = {}
    for root, dirs, files in os.walk(folder):
        for name in dirs + files:
            path = os.path.join(root, name)
            data = open(path, "rb").read() if os.path.isfile(path) else b"dir"
            result[os.path.relpath(path, folder)] = hashlib.sha256(data).hexdigest()
    return result


def main():
    probe, server_binary = map(os.path.abspath, sys.argv[1:3])
    top = tempfile.mkdtemp(prefix="tobira-engine-")
    home = os.path.join(top, "server")
    settings = os.path.join(top, "settings")
    os.makedirs(home)
    os.makedirs(settings)
    # The server's password prompt wants a terminal.
    import pty
    pid, fd = pty.fork()
    if pid == 0:
        os.execv(server_binary, [server_binary, "--dir", home, "--set-password"])
    for _ in range(2):
        time.sleep(0.4)
        os.write(fd, (PASSWORD + "\n").encode())
    time.sleep(0.5)
    try:
        os.read(fd, 1000)
    except OSError:
        pass
    os.waitpid(pid, 0)

    with open(home + "/settings", "a") as f:
        f.write("resize = match-client\n")

    port = free_port()
    server = Process([server_binary, "--dir", home, "--port", str(port), "-v"])
    time.sleep(0.5)
    address = f"127.0.0.1:{port}"

    def client(password=PASSWORD, size=("1280", "800"), extra=(), **env):
        return Process([probe, settings, address, "PC\\ann", password, *size, *extra], **env)

    c = client(PROBE_REJECT="1")
    check("a rejected certificate ends the session", c.expect("^certificate .* new")
          and c.expect("^ended 3 "), c.seen)
    c.end()

    if any("configuration error" in line for line in c.seen):
        sys.exit("the engine does not start, stopping")

    c = client(PROBE_ONCE="1")
    check("trusting once connects", c.expect("^certificate .* new") and c.expect("^connected"),
          c.seen)
    status = c.end()
    c.expect("^never$", 1)
    check("Stop() ends a live session without leaks", status == 0, "\n".join(c.seen[-40:]))

    c = client(password="wrong password")
    check("trusting once is not remembered", c.expect("^certificate .* new"), c.seen)
    check("a wrong password is reported as such", c.expect("^ended 2 "), c.seen)
    c.end()

    c = client()
    m = c.expect("^(certificate|connected|ended)")
    check("a trusted certificate is remembered", m and m.group(1) == "connected", c.seen)
    if not m or m.group(1) != "connected":
        sys.exit("no connection, stopping")
    check("the picture arrives", c.expect("^painted"), c.seen)
    time.sleep(1)
    c.say(f"save {top}/frame.ppm")
    check("the picture can be saved", c.expect("^saved"), c.seen)
    data = open(top + "/frame.ppm", "rb").read()
    header, pixels = data[:16], data[-1280 * 800 * 3:]
    at = lambda x, y: tuple(pixels[(y * 1280 + x) * 3:][:3])
    check("the picture is upright and has the right colors",
          header.startswith(b"P6\n1280 800\n") and at(5, 5) == (255, 0, 0)
          and at(600, 5) == (40, 60, 120) and at(1000, 200) == (199, 63, 128),
          f"{at(5, 5)} {at(600, 5)} {at(1000, 200)}")
    check("pointer shapes arrive", c.expect("^pointer shape 16 16", 7), c.seen)

    c.say("key 30 1")
    c.say("key 30 0")
    c.say("key 285 1")
    c.say("key 285 0")
    check("keys", server.expect("key 0x1e down") and server.expect("key 0x1e up")
          and server.expect("key 0x1d E0 down"), server.seen[-5:])
    c.say("mouse 100 200")
    c.say("button 1 1 100 200")
    c.say("button 1 0 101 201")
    check("mouse", server.expect("pointer 100,200 buttons 0x0")
          and server.expect("pointer 100,200 buttons 0x1")
          and server.expect("pointer 101,201 buttons 0x0"), server.seen[-5:])
    c.say("wheel 1 0")
    c.say("wheel -0.5 0")
    c.say("wheel -0.5 0")
    c.say("wheel 0 1")
    check("wheel", server.expect("vertical wheel 120") and server.expect("vertical wheel -60")
          and server.expect("vertical wheel -60") and server.expect("horizontal wheel 120"),
          server.seen[-5:])

    text = "Grüße 😀 from here"
    c.say("text " + text)
    check("text to the server", server.expect("clipboard from the client"))
    time.sleep(0.3)
    check("text to the server is identical",
          open(home + "/clipboard-from-client.txt", encoding="utf-8").read() == text)
    with open(home + "/clipboard-local.txt", "w", encoding="utf-8") as f:
        f.write("Grüße 😀 from there\nline two\n")
    m = c.expect("^text (\\d+) \\d+ (.*)")
    check("text from the server", m and m.group(1) == "33" and "😀" in m.group(2), c.seen[-3:])

    # Files, both ways: a folder with an empty one in it, an empty file, and 5 MB.
    source = os.path.join(top, "source")
    os.makedirs(source + "/box/empty")
    open(source + "/box/none.txt", "w").close()
    with open(source + "/box/big.bin", "wb") as f:
        f.write(os.urandom(5 * 1024 * 1024 + 7))
    with open(source + "/umlaut-ä.txt", "w") as f:
        f.write("x" * 1000)
    c.say(f"files {source}/box {source}/umlaut-ä.txt")
    check("files to the server", server.expect("files from the client: (.*)", 20))
    incoming = os.path.join(home, "incoming")
    time.sleep(0.3)
    got = os.path.join(incoming, sorted(os.listdir(incoming))[-1]) if os.path.isdir(incoming) else ""
    check("files to the server are identical", got and digest(got) == digest(source))

    with open(home + "/clipboard-files.txt", "w") as f:
        f.write(f"{source}/box\n{source}/umlaut-ä.txt\n")
    m = c.expect("^offered (\\d+) (\\d+) (\\d+)")
    check("files from the server are offered, not fetched",
          m and m.group(1) == "3" and int(m.group(2)) == 5 * 1024 * 1024 + 1007, c.seen[-3:])
    target = os.path.join(top, "target")
    os.makedirs(target)
    offer = int(m.group(3))
    c.say(f"fetch {offer} {target}")
    check("files from the server", c.expect("^files 2 $", 20), c.seen[-3:])
    check("files from the server are identical", digest(target) == digest(source))
    c.say(f"fetch {offer} {target}")
    check("existing files are not overwritten", c.expect("^files \\d+ .*cannot be created"),
          c.seen[-3:])
    # The server replaces the list before the answer about the first one arrives.
    with open(home + "/clipboard-files.txt", "w") as f:
        f.write(f"{source}/box\n")
    m = c.expect("^offered 2 \\d+ (\\d+)")
    check("another copy is another offer", m and int(m.group(1)) != offer, c.seen[-3:])
    swapped = os.path.join(top, "swapped")
    os.makedirs(swapped)
    c.say(f"fetch {offer} {swapped}")
    check("files that replaced an offer are not fetched",
          c.expect("^files 0 .*clipboard has changed") and not os.listdir(swapped), c.seen[-3:])

    # The most that the server sends, which is a little over 32 MB in UTF-16.
    os.remove(home + "/clipboard-files.txt")
    with open(home + "/clipboard-local.txt", "w") as f:
        f.write("x" * (16 << 20))
    check("text that is too large is refused", c.expect("^refused .*too large", 15)
          and not any(line.startswith("text 1677") for line in c.seen), [l[:80] for l in c.seen[-3:]])
    with open(home + "/clipboard-local.txt", "w") as f:
        f.write("after")
    check("the clipboard works after that", c.expect("^text 5 \\d+ after"), c.seen[-3:])
    c.say("files /does/not/exist")
    check("a file that is gone is refused", c.expect("^refused .*cannot be read"), c.seen[-3:])

    c.say("resize 1600 900 100")
    c.say("resize 1024 768 100")
    check("the remote desktop follows the window, once", c.expect("^resized 1024 768")
          and not any("resized 1600" in line for line in c.seen), c.seen[-3:])
    server.p.send_signal(signal.SIGTERM)
    check("a server that goes away ends the session", c.expect("^ended (1 .|4 The connection was lost)"), c.seen[-3:])
    c.end()
    server.p.wait(10)
    os.remove(home + "/certificate.pem")
    os.remove(home + "/key.pem")
    server = Process([server_binary, "--dir", home, "--port", str(port)])
    time.sleep(0.7)
    c = client(PROBE_REJECT="1")
    check("a changed certificate is reported", c.expect("^certificate .* changed"), c.seen)
    c.end()
    server.p.send_signal(signal.SIGTERM)

    c = client()
    check("nobody listening is an error", c.expect("^ended 4 .*does not answer"), c.seen)
    c.end()
    c = Process([probe, settings, "no-such-host.invalid", "u", "p", "800", "600"])
    check("an unknown name is an error", c.expect("^ended 4 .*name was not found"), c.seen)
    c.end()

    subprocess.run(["rm", "-rf", top])
    print(f"{failures} failed")
    sys.exit(failures != 0)


main()
