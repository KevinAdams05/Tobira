#!/bin/bash
# build-deps.sh [x86_64|x86|arm64|host ...]   (default: the three RenkuOS architectures)
#
# Builds FreeRDP as static libraries with only the parts that Tobira uses, in
# $TOBIRA_DEPS/<arch>/freerdp, and unpacks OpenSSL and zlib from RenkuOS's system
# repository into $TOBIRA_DEPS/<arch>/sysroot. "host" builds FreeRDP for the workstation,
# for the integration tests. Needs the SDK that the renku-app skill's setup-sdk.sh makes.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
VERSION=3.35.0
SHA256=573106e98d0a5cc74d7321ac0966bc0a73a5e02f2c0acca72a2de30fbe39acb8
B=${RENKU_BUILD:-/var/tmp/renkuos-build}
SDK=${RENKU_SDK:-$B/app-sdk}
DEPS=${TOBIRA_DEPS:-$B/tobira-deps}
REPO=${RENKU_REPO:-https://renkuos.freemyip.com/repo}
JOBS=${JOBS:-8}
[ $# -gt 0 ] || set -- x86_64 x86 arm64
die() { echo "build-deps: $*" >&2; exit 1; }

mkdir -p "$DEPS/dl" "$DEPS/src"
TARBALL=$DEPS/dl/freerdp-$VERSION.tar.gz
[ -f "$TARBALL" ] || curl -fsSL -m 300 -o "$TARBALL" \
	"https://github.com/FreeRDP/FreeRDP/releases/download/$VERSION/freerdp-$VERSION.tar.gz"
echo "$SHA256  $TARBALL" | sha256sum -c --quiet || die "the FreeRDP tarball is not the expected one"

# The sources are unpacked again when the patches change.
STAMP=$( (cat "$HERE"/patches/*.patch 2>/dev/null || true) | sha256sum | cut -c1-16)
SRC=$DEPS/src/freerdp-$VERSION-$STAMP
if [ ! -d "$SRC" ]; then
	rm -rf "$SRC.new"
	mkdir "$SRC.new"
	tar xzf "$TARBALL" -C "$SRC.new" --strip-components=1
	for p in "$HERE"/patches/*.patch; do
		[ ! -f "$p" ] || patch -d "$SRC.new" -p1 --no-backup-if-mismatch < "$p"
	done
	mv "$SRC.new" "$SRC"
fi

# Only what a desktop client needs. RDPDR (without devices) and RDPSND (with its silent
# backend) are there because network detection needs them. The built-in decoders cover
# RemoteFX, progressive, planar, NSCodec, and ClearCodec. H.264 would need another library.
OPTIONS=(
	-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF
	-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF
	-DWITH_CLIENT_COMMON=ON -DWITH_CLIENT=OFF -DWITH_SERVER=OFF -DWITH_SAMPLE=OFF
	-DWITH_CHANNELS=ON -DWITH_CLIENT_CHANNELS=ON -DWITH_SERVER_CHANNELS=OFF
	-DWITH_X11=OFF -DWITH_WAYLAND=OFF -DWITH_MANPAGES=OFF -DWITH_WINPR_TOOLS=OFF
	-DWITH_FFMPEG=OFF -DWITH_SWSCALE=OFF -DWITH_CAIRO=OFF -DWITH_JPEG=OFF -DWITH_OPENH264=OFF
	-DWITH_ALSA=OFF -DWITH_PULSE=OFF -DWITH_OSS=OFF -DWITH_SNDIO=OFF -DWITH_CUPS=OFF
	-DWITH_PCSC=OFF -DWITH_PKCS11=OFF -DWITH_KRB5=OFF -DWITH_FUSE=OFF
	-DWITH_SMARTCARD_EMULATE=OFF -DWITH_AAD=OFF -DWITH_WINPR_JSON=OFF
	-DWITH_UNICODE_BUILTIN=ON -DWITH_INTERNAL_RC4=ON -DWITH_INTERNAL_MD4=ON -DWITH_INTERNAL_MD5=ON
	-DWITH_CCACHE=OFF -DWITH_CLANG_FORMAT=OFF
	-DWITH_OPAQUE_SETTINGS=ON -DWITH_URIPARSER=OFF -DWITH_LIBSYSTEMD=OFF
	-DCHANNEL_URBDRC=OFF -DCHANNEL_SMARTCARD=OFF -DCHANNEL_PARALLEL=OFF -DCHANNEL_SERIAL=OFF
	-DCHANNEL_PRINTER=OFF -DCHANNEL_DRIVE=OFF -DCHANNEL_RDPDR=ON -DCHANNEL_RDPSND=ON
	-DCHANNEL_AUDIN=OFF -DCHANNEL_TSMF=OFF -DCHANNEL_VIDEO=OFF -DCHANNEL_GEOMETRY=OFF
	-DCHANNEL_RDPECAM=OFF -DCHANNEL_RDPEWA=OFF -DCHANNEL_SSHAGENT=OFF -DCHANNEL_TELEMETRY=OFF
	-DCHANNEL_RAIL=OFF -DCHANNEL_REMDESK=OFF -DCHANNEL_ENCOMSP=OFF -DCHANNEL_LOCATION=OFF
	-DCHANNEL_ECHO=OFF -DCHANNEL_AINPUT=OFF -DCHANNEL_RDPEI=OFF -DCHANNEL_RDP2TCP=OFF
	-DCHANNEL_CLIPRDR=ON -DCHANNEL_DISP=ON -DCHANNEL_DRDYNVC=ON -DCHANNEL_RDPGFX=ON
)

mkvar() { printf 'include %s\nprint:\n\t@echo $(%s)\n' "$SDK/$1/sdk.mk" "$2" | make -s -f - print; }

build() {
	local arch=$1 out=$DEPS/$1 repo suffix= s= cpu args=() flags f n listing
	mkdir -p "$out"
	if [ "$arch" != host ]; then
		case $arch in
			x86_64) repo=x86_64 cpu=x86_64 ;;
			x86) repo=x86_gcc2 cpu=i686 suffix=_x86 s=/x86 ;;
			arm64) repo=arm64 cpu=aarch64 ;;
			*) die "unknown architecture $arch (x86_64, x86, arm64, host)" ;;
		esac
		[ -f "$SDK/$arch/sdk.mk" ] || die "no SDK for $arch: run setup-sdk.sh first"

		listing=$(curl -fsS -m 60 "$REPO/$repo/" | grep -oE 'packages/[^"]+\.hpkg' \
			| sed 's|packages/||' | sort -uV)
		local files=
		for n in "openssl3$suffix" "openssl3${suffix}_devel" "zlib${suffix}_devel"; do
			f=$(grep -E "^$n-[^-]+-[0-9]+-" <<< "$listing" | tail -1) || true
			[ -n "$f" ] || die "no $n package at $REPO/$repo/"
			files="$files $f"
		done
		if [ "$(cat "$out/sysroot/.packages" 2>/dev/null)" != "$files" ]; then
			rm -rf "$out/sysroot"
			mkdir -p "$out/sysroot"
			for f in $files; do
				[ -s "$DEPS/dl/$f" ] || curl -fsS -m 300 -o "$DEPS/dl/$f" "$REPO/$repo/packages/$f"
				"$SDK/tools/bin/package" extract -C "$out/sysroot" "$DEPS/dl/$f" > /dev/null
			done
			mkdir "$out/sysroot/link"
			for f in "$out/sysroot/lib$s"/lib{ssl,crypto}.so.3; do
				n=${f##*/}
				ln -s "../lib$s/$n" "$out/sysroot/link/$n"
				ln -s "../lib$s/$n" "$out/sysroot/link/${n%.3}"
			done
			printf '%s' "$files" > "$out/sysroot/.packages"
		fi

		local inc=$out/sysroot/develop/headers$s
		flags="-I$inc $(mkvar "$arch" SDK_CXXFLAGS)"
		cat > "$out/toolchain.cmake" <<-END
			set(CMAKE_SYSTEM_NAME Haiku)
			set(CMAKE_SYSTEM_PROCESSOR $cpu)
			set(CMAKE_C_COMPILER $(mkvar "$arch" CC))
			set(CMAKE_CXX_COMPILER $(mkvar "$arch" CXX))
			set(CMAKE_FIND_ROOT_PATH $out/sysroot)
			set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
			set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
			set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
			set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
			set(CMAKE_C_FLAGS_INIT "$flags -D_BSD_SOURCE -D_GNU_SOURCE")
			set(CMAKE_CXX_FLAGS_INIT "$flags -D_BSD_SOURCE -D_GNU_SOURCE")
			set(CMAKE_EXE_LINKER_FLAGS_INIT "$(mkvar "$arch" SDK_LDFLAGS) -L$out/sysroot/link")
		END
		args=(-DCMAKE_TOOLCHAIN_FILE="$out/toolchain.cmake"
			-DOPENSSL_INCLUDE_DIR="$inc"
			-DOPENSSL_SSL_LIBRARY="$out/sysroot/link/libssl.so"
			-DOPENSSL_CRYPTO_LIBRARY="$out/sysroot/link/libcrypto.so"
			-DZLIB_INCLUDE_DIR="$inc" -DZLIB_LIBRARY="$SDK/$arch/link/libz.so.1")
	fi

	cmake -S "$SRC" -B "$out/build-$STAMP" -G Ninja "${OPTIONS[@]}" "${args[@]}" \
		-DCMAKE_INSTALL_PREFIX=/boot/system -DCMAKE_INSTALL_LIBDIR=lib \
		> "$out/cmake.log" 2>&1 || { tail -30 "$out/cmake.log"; die "$arch: cmake failed, see $out/cmake.log"; }
	ninja -C "$out/build-$STAMP" -k 0 -j "$JOBS" > "$out/build.log" 2>&1 \
		|| { grep -E 'error|FAILED' "$out/build.log" | head -40; die "$arch: build failed, see $out/build.log"; }
	# The prefix is where the library looks for files at run time, so it must not be a
	# folder that anyone can write to.
	rm -rf "$out/freerdp" "$out/stage"
	DESTDIR=$out/stage ninja -C "$out/build-$STAMP" install > "$out/install.log" 2>&1
	mv "$out/stage/boot/system" "$out/freerdp"
	rm -rf "$out/stage"
	echo "$arch: FreeRDP $VERSION in $out/freerdp"
}

pids=
for a in "$@"; do build "$a" & pids="$pids $!"; done
rc=0
for p in $pids; do wait "$p" || rc=1; done
exit $rc
