#!/usr/bin/env python3
"""Shows a 4K picture through each codec of the graphics pipeline and compares it.

    python3 tests/gfx-test.py PROBE GFX_SERVER

tests/build-gfx-server.sh builds GFX_SERVER. Needs Pillow and the openssl command.
"""
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

from PIL import Image, ImageChops, ImageDraw, ImageStat

SIZE = (3840, 2160)
# The codec's options and the largest mean error per channel (progressive loses some detail).
MODES = [
    (["/gfx:on"], 0),
    (["/gfx-progressive:on"], 1),
    (["/gfx-planar:on"], 0),
    (["/gfx:off"], 0),
]


def picture(path):
    image = Image.new("RGB", SIZE)
    draw = ImageDraw.Draw(image)
    for y in range(SIZE[1]):
        draw.line([(0, y), (SIZE[0], y)], fill=(20, 60 + y // 36, 120 + y // 24))
    for x in (120, 2000):
        draw.rectangle((x, 120, x + 1700, 1900), fill=(250, 250, 250))
        for row in range(70):
            draw.text((x + 30, 140 + row * 25), "The quick brown fox 0123456789 " * 6,
                      fill=(30, 30, 30))
    image.save(path)


def wait_for(log, text, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if re.search(text, open(log, errors="replace").read(), re.M):
            return True
        time.sleep(0.1)
    return False


def run(folder, probe, server, options, limit):
    name = " ".join(options)
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    work = os.path.join(folder, str(port))
    os.mkdir(work)
    log = os.path.join(work, "log")
    serving = subprocess.Popen(
        [server, os.path.join(folder, "4k.ppm"), folder, str(port)] + options,
        stdout=open(os.path.join(work, "gfx-server.log"), "w"), stderr=subprocess.STDOUT)
    client = None
    try:
        time.sleep(1)
        client = subprocess.Popen(
            [probe, work, f"127.0.0.1:{port}", "user", "password", *map(str, SIZE), "fixed"],
            stdin=subprocess.PIPE, stdout=open(log, "w"), stderr=subprocess.STDOUT, text=True,
            env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))

        def save(file):
            path = os.path.join(work, file)
            client.stdin.write(f"save {path}\n")
            client.stdin.flush()
            if not wait_for(log, "^saved", 10):
                return None
            time.sleep(1)
            return Image.open(path).convert("RGB")

        if not wait_for(log, "^painted", 20):
            return name, False, "no picture:\n" + open(log, errors="replace").read()[-1500:]
        time.sleep(4)
        shown = save("full.ppm")
        if shown is None or shown.size != SIZE:
            return name, False, "no picture of the right size"
        # Without the moving bar in the middle.
        box = (0, 0, SIZE[0], 1060)
        sent = Image.open(os.path.join(folder, "4k.ppm")).crop(box)
        error = max(ImageStat.Stat(ImageChops.difference(sent, shown.crop(box))).mean)
        client.stdin.write("resize 1600 900 100\n")
        client.stdin.flush()
        time.sleep(4)
        small = save("small.ppm")
        ok = error <= limit and small is not None and small.size == (1600, 900)
        return name, ok, f"mean error {error:.2f}, then {small and small.size}"
    finally:
        for process in (client, serving):
            if process is not None:
                process.kill()
                process.wait()


def old_security(folder, probe, server):
    """A server without TLS is refused, unless the connection allows it."""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    small = os.path.join(folder, "small.ppm")
    Image.new("RGB", (800, 600), (10, 200, 30)).save(small)
    results = []
    with open(os.path.join(folder, "old.log"), "w") as output:
        serving = subprocess.Popen([server, small, folder, str(port), "/sec:rdp"],
                                   stdout=output, stderr=subprocess.STDOUT)
    try:
        time.sleep(1)
        for allowed, wanted in ((False, "^ended 5 .*secure kind of login"), (True, "^painted")):
            log = os.path.join(folder, f"old-{allowed}.log")
            env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
            if allowed:
                env["PROBE_OLD"] = "1"
            client = subprocess.Popen(
                [probe, folder, f"127.0.0.1:{port}", "user", "password", "800", "600", "fixed"],
                stdin=subprocess.PIPE, stdout=open(log, "w"), stderr=subprocess.STDOUT, env=env)
            ok = wait_for(log, wanted, 15)
            text = open(log, errors="replace").read()
            ok = ok and (allowed or "connected" not in text)
            client.kill()
            client.wait()
            results.append((f"old security, {'allowed' if allowed else 'not allowed'}", ok,
                            text[-600:].strip()))
    finally:
        serving.kill()
        serving.wait()
    return results


def main():
    probe, server = map(os.path.abspath, sys.argv[1:3])
    with tempfile.TemporaryDirectory() as folder:
        os.mkdir(os.path.join(folder, "shadow"))
        subprocess.run(
            ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
             "-subj", "/CN=gfx-test", "-keyout", os.path.join(folder, "shadow/shadow.key"),
             "-out", os.path.join(folder, "shadow/shadow.crt")],
            check=True, capture_output=True)
        picture(os.path.join(folder, "4k.ppm"))
        with ThreadPoolExecutor() as pool:
            old = pool.submit(old_security, folder, probe, server)
            results = list(pool.map(
                lambda mode: run(folder, probe, server, *mode), MODES))
            results += old.result()
    for name, ok, detail in results:
        print(f"{'PASS' if ok else 'FAIL'} {name}: {detail}")
    failed = sum(not ok for _, ok, _ in results)
    print(f"{failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
