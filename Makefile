# Tobira
#
#   make                      build for this system (RenkuOS), or only the tests (Linux)
#   make ARCH=x86_64          cross-build on Linux; also ARCH=x86 (32-bit) and ARCH=arm64
#   make package [ARCH=...]   build the .hpkg
#   make packages             all three packages, cross-built
#   make test                 build and run the unit tests on this system
#   make clean
#
# Cross-building needs the SDK that the renku-app skill's setup-sdk.sh makes. Every build
# needs FreeRDP: run third_party/build-deps.sh once.

APP := Tobira
PKG := tobira
VERSION := 0.1.0
REVISION := 1

HOST := $(shell uname)
HOSTCXX := $(CXX)
RENKU_SDK ?= /var/tmp/renkuos-build/app-sdk

ifneq ($(ARCH),)
include $(RENKU_SDK)/$(ARCH)/sdk.mk
export PATH := $(SDK_TOOLS):$(PATH)
else ifeq ($(HOST),Haiku)
# "setarch x86 make" selects the 32-bit compiler on the hybrid.
MACHINE := $(shell $(CXX) -dumpmachine)
ARCH := $(patsubst i%86,x86,$(patsubst aarch64,arm64,$(firstword $(subst -, ,$(MACHINE)))))
NATIVE := 1
endif
STRIP ?= strip

BUILD := build/$(or $(ARCH),none)

DEPS := $(or $(TOBIRA_DEPS),/var/tmp/renkuos-build/tobira-deps)/$(or $(ARCH),host)
FREERDP := $(DEPS)/freerdp
RDP_INCLUDES := -isystem $(FREERDP)/include/freerdp3 -isystem $(FREERDP)/include/winpr3
RDP_LIBS := $(addprefix $(FREERDP)/lib/,libfreerdp-client3.a libfreerdp3.a libwinpr3.a)
LIBS := $(RDP_LIBS) -L$(DEPS)/sysroot/link -lssl -lcrypto -l:libz.so.1 -lbe -ltracker -lnetwork -lbnetapi
CXXFLAGS ?= -O2 -g
FLAGS := -std=c++20 -Wall -Wextra -Wno-multichar -Wno-deprecated-copy \
	-Wno-missing-field-initializers -Isrc/core -Isrc/rdp $(RDP_INCLUDES) \
	-isystem $(DEPS)/sysroot/develop/headers$(if $(filter x86,$(ARCH)),/x86) -MMD -MP \
	-DAPP_VERSION='"$(VERSION)"'

VERSION_PARTS := $(subst ., ,$(VERSION))
RDEF_FLAGS := -DVERSION_MAJOR=$(word 1,$(VERSION_PARTS)) \
	-DVERSION_MIDDLE=$(word 2,$(VERSION_PARTS)) \
	-DVERSION_MINOR=$(word 3,$(VERSION_PARTS))

OBJECTS := $(patsubst %.cpp,$(BUILD)/%.o,$(wildcard src/core/*.cpp src/rdp/*.cpp src/app/*.cpp))
BINARY := $(BUILD)/$(APP)
RSRC := $(BUILD)/$(APP).rsrc
TESTS := build/host/unit-tests
PROBE := build/host/probe

ifneq ($(ARCH),)
all: $(BINARY)
else
all: $(TESTS)
endif

$(BUILD)/%.o: %.cpp Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(SDK_CXXFLAGS) $(CXXFLAGS) -c -o $@ $<

$(RSRC): src/app/App.rdef src/app/Icon.rdef Makefile
	@mkdir -p $(@D)
	$(CXX) -E -P -x c $(RDEF_FLAGS) -o $(BUILD)/$(APP).rdef $<
	rc -o $@ $(BUILD)/$(APP).rdef

# Writes the resources into the binary and copies them to its attributes. The host has
# no mimeset for other architectures, so a cross-build uses resattr and addattr.
ifeq ($(NATIVE),1)
finish = xres -o $(1) $(RSRC) && mimeset -f $(1)
else
finish = xres -o $(1) $(RSRC) && resattr -O -o $(1) $(RSRC) \
	&& addattr -t mime BEOS:TYPE application/x-vnd.Be-elfexecutable $(1)
endif

$(BINARY): $(OBJECTS) $(RSRC) $(RDP_LIBS)
	$(CXX) $(SDK_LDFLAGS) $(LDFLAGS) -o $@ $(OBJECTS) $(LIBS)
	$(call finish,$@)

$(BUILD)/src/core/Scaler.o: CXXFLAGS += -O3

# The 32-bit package is for the x86_gcc2 hybrid, where modern packages end in _x86.
PKG_ARCH := $(if $(filter x86,$(ARCH)),x86_gcc2,$(ARCH))
SUFFIX := $(if $(filter x86,$(ARCH)),_x86,)
STAGE := $(BUILD)/package
HPKG := $(BUILD)/$(PKG)$(SUFFIX)-$(VERSION)-$(REVISION)-$(PKG_ARCH).hpkg

ifneq ($(ARCH),)
package: $(BINARY)
	rm -rf $(STAGE) $(BUILD)/*.hpkg
	mkdir -p $(STAGE)/apps $(STAGE)/data/deskbar/menu/Applications
	cp $(BINARY) $(STAGE)/apps/$(APP)
	$(STRIP) --strip-debug $(STAGE)/apps/$(APP)
	$(call finish,$(STAGE)/apps/$(APP))
	ln -s ../../../../apps/$(APP) $(STAGE)/data/deskbar/menu/Applications/$(APP)
	sed -e 's/@VERSION@/$(VERSION)-$(REVISION)/' -e 's/@PROVIDES@/$(VERSION)/' \
		-e 's/@ARCH@/$(PKG_ARCH)/' -e 's/@SUFFIX@/$(SUFFIX)/' \
		packaging/PackageInfo.in > $(STAGE)/.PackageInfo
	package create -C $(STAGE) $(HPKG)
else
package:
	@echo "Set ARCH to x86_64, x86, or arm64." >&2; false
endif

packages:
	+$(MAKE) ARCH=x86_64 package
	+$(MAKE) ARCH=x86 package
	+$(MAKE) ARCH=arm64 package

$(TESTS): $(wildcard src/core/*) tests/UnitTests.cpp
	@mkdir -p $(@D)
	$(HOSTCXX) -std=c++20 -Wall -Wextra -O2 -g -fsanitize=address,undefined -Isrc/core \
		-o $@ $(wildcard src/core/*.cpp) tests/UnitTests.cpp -lcrypto

test: $(TESTS)
	$(TESTS)

# The RDP engine without a window, for tests/engine-test.py. Linux only.
$(PROBE): $(wildcard src/core/* src/rdp/*) tests/Probe.cpp $(RDP_LIBS)
	@mkdir -p $(@D)
	$(HOSTCXX) -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -O1 -g \
		-fsanitize=address,undefined -Isrc/core -Isrc/rdp $(RDP_INCLUDES) -o $@ \
		$(wildcard src/core/*.cpp src/rdp/*.cpp) tests/Probe.cpp \
		$(RDP_LIBS) -lssl -lcrypto -ldl -lm

probe: $(PROBE)

clean:
	rm -rf build

.PHONY: all package packages test probe clean

-include $(OBJECTS:.o=.d)
