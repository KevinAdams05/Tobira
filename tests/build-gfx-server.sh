#!/bin/bash
# build-gfx-server.sh   Builds build/host/gfx-server (tests/GfxServer.c) on the workstation.
#
# Needs FreeRDP's server library, which the app does not use, so it is built here from the
# sources that third_party/build-deps.sh unpacked. Run "third_party/build-deps.sh host" first.
set -euo pipefail
cd "$(dirname "$0")/.."
DEPS=${TOBIRA_DEPS:-${RENKU_BUILD:-/var/tmp/renkuos-build}/tobira-deps}
SRC=$(ls -dt "$DEPS"/src/freerdp-*[0-9a-f] | head -1)
OUT=$DEPS/host/gfx-server-${SRC##*-}
mkdir -p "$OUT" build/host
cmake -S "$SRC" -B "$OUT" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
	-DBUILD_TESTING=OFF -DWITH_SERVER=ON -DWITH_SHADOW=ON -DWITH_SHADOW_SUBSYSTEM=OFF \
	-DWITH_CLIENT=OFF -DWITH_CLIENT_COMMON=OFF -DWITH_PROXY=OFF -DWITH_RDTK=OFF \
	-DWITH_X11=OFF -DWITH_WAYLAND=OFF -DWITH_MANPAGES=OFF -DWITH_WINPR_TOOLS=OFF \
	-DWITH_FFMPEG=OFF -DWITH_SWSCALE=OFF -DWITH_KRB5=OFF -DWITH_PCSC=OFF -DWITH_CUPS=OFF \
	-DWITH_ALSA=OFF -DWITH_PULSE=OFF -DWITH_OSS=OFF -DWITH_AAD=OFF -DWITH_LIBSYSTEMD=OFF \
	-DWITH_FUSE=OFF -DCHANNEL_URBDRC=OFF -DCHANNEL_RDPEWA=OFF -DWITH_INTERNAL_MD4=ON \
	-DWITH_INTERNAL_MD5=ON -DWITH_INTERNAL_RC4=ON > "$OUT/cmake.log" 2>&1 \
	|| { tail -30 "$OUT/cmake.log"; exit 1; }
ninja -C "$OUT" -j "${JOBS:-8}" > "$OUT/build.log" 2>&1 \
	|| { grep -E 'error|FAILED' "$OUT/build.log" | head -20; exit 1; }
gcc -O2 -g -Wall -Wno-deprecated-declarations -I"$SRC/include" -I"$SRC/winpr/include" \
	-I"$OUT/include" -I"$OUT/winpr/include" -o build/host/gfx-server tests/GfxServer.c \
	-Wl,--start-group $(find "$OUT" -name 'lib*3.a') \
	$(find "$OUT/channels" -name '*-common.a') -Wl,--end-group \
	-lssl -lcrypto -lz -licuuc -ldl -lm -lpthread
