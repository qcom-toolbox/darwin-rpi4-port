# SPDX-License-Identifier: BSD-2-Clause
# Build the Blueberry Pie OS kernel (Apple xnu-12377.121.6 + Blueberry Pie patches)
# for the BCM2711 only: the kernel, no kexts, no other boards.
#
# Derived from blueberrypieos/xnu debian/rules (tag 12377.121.6+pie17, BSD-2-Clause,
# Copyright (c) 2026 The Blueberry Pie OS Authors): the same steps in the same order,
# limited to what kernel.development.bcm2711 needs. Run through build/xnu-bcm2711.sh.
#
#   make -f build/xnu-bcm2711.mk -C <blueberrypieos/xnu checkout> kernel JOBS=N
include /usr/share/pietoolchain/rules.mk

JOBS ?= 1
K    := $(TOOLCHAIN)/kernel
KSDK := $(W)/sdk/MacOSX.sdk
KB   := $(W)/kernels
T    := $(CURDIR)/debian/build/tree
SOC  := bcm2711
UC   := BCM2711
PATCHED := IONetworkingFamily IOSerialFamily msdosfs openzfs

export PIE_SDKROOT        := $(KSDK)
export KEXT_SOCS          := $(SOC)
export PIE_KERNEL_SOURCES := $(T)/src
export PIE_KERNEL_BUILD   := $(W)/libs
export PIE_XNU_SOURCE     := $(T)/xnu

XNU_MAKE = env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL JOBS=$(JOBS) $(TOOLCHAIN)/xnu-make -C $(T)/xnu ARCH_CONFIGS=ARM64 BUILD_LTO=0
KERNEL_OUT := $(KB)/$(SOC)/obj/DEVELOPMENT_ARM64_$(UC)/kernel.development.$(SOC)

kernel: $(KERNEL_OUT)

# 1. The patched source tree (debian/rules "install", first block).
$(W)/stamp-tree:
	rm -rf $(T)
	mkdir -p $(T)/src
	cp -a --parents xnu $(addprefix src/,$(PATCHED)) $(T)/
	cp -R xnu-overlay/. $(T)/xnu/
	set -e; for c in $(filter-out $(PATCHED),$(notdir $(wildcard src/*))); do ln -s $(CURDIR)/src/$$c $(T)/src/$$c; done
	set -e; for p in patches/*.patch; do echo "patch $$p"; patch -d $(T) -p1 -s -f --no-backup-if-mismatch < $$p; done
	mkdir -p $(W) && touch $@

# 2. The kernel SDK, xnu's headers and the built-in kernel libraries.
$(W)/stamp-libs: $(W)/stamp-tree
	$(K)/make-sdk.sh new
	$(XNU_MAKE) KERNEL_CONFIGS=RELEASE MACHINE_CONFIGS=VMAPPLE ARCH_STRING_FOR_CURRENT_MACHINE_CONFIG=arm64 \
		OBJROOT=$(W)/hdrs/obj SYMROOT=$(W)/hdrs/sym DSTROOT=$(W)/hdrs/dst installhdrs
	$(K)/make-sdk.sh xnu-hdrs $(W)/hdrs/dst
	$(K)/make-sdk.sh firehose
	$(K)/build-cckext.sh
	$(K)/build-pthread-kext.sh
	$(K)/build-hfs-kext.sh
	$(K)/build-piecrypto-kext.sh
	$(K)/build-iostorage-kext.sh
	JOBS=$(JOBS) debian/build-zfs.sh
	touch $@

# 2b. Our own patches (darwin-rpi4-port xnu/patches/*.patch), on top of Blueberry Pie's.
# Each is applied once: a patch that already reverses cleanly counts as applied, so an
# existing tree is patched in place and only what it touches is rebuilt.
OURS ?= $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
OUR_PATCHES := $(sort $(wildcard $(OURS)/xnu/patches/*.patch))
$(W)/stamp-ours: $(W)/stamp-tree $(OUR_PATCHES)
	set -e; for p in $(OUR_PATCHES); do \
		if patch -d $(T) -p1 -R -s -f --dry-run < $$p >/dev/null 2>&1; then echo "ours: $$(basename $$p) already applied"; \
		elif patch -d $(T) -p1 -s -f --dry-run < $$p >/dev/null 2>&1; then echo "ours: applying $$(basename $$p)"; patch -d $(T) -p1 -s -f --no-backup-if-mismatch < $$p; \
		else echo "ours: $$(basename $$p) does not fit, nothing of it applied (a changed patch on a patched tree: tools/xnu_patches.py --tree $(T))"; exit 1; fi; \
	done
	touch $@

# 3. kernel.development.bcm2711.
$(KERNEL_OUT): $(W)/stamp-libs $(W)/stamp-ours FORCE
	PIE_REPRO_OBJROOT=$(KB)/$(SOC)/obj $(XNU_MAKE) KERNEL_CONFIGS=DEVELOPMENT MACHINE_CONFIGS=$(UC) BUILD_DSYM=0 \
		INCFLAGS_EXTERN="-I$(T)/src/piecrypto/include -I$(T)/xnu/EXTERNAL_HEADERS -I$(CURDIR)/kexts/GPIO/include" \
		OBJROOT=$(KB)/$(SOC)/obj SYMROOT=$(KB)/$(SOC)/sym DSTROOT=$(KB)/$(SOC)/dst \
		KERNEL_BUILD_OBJROOT=/usr/src/pie/obj/DEVELOPMENT_ARM64_$(UC)

# 4. M10 Ethernet: System.kext (the kernel's interface kexts, from this build's symbol sets),
# IONetworkingFamily.kext and PIEEthernet.kext (RPiGENET + RPiPHY for the Pi 4), as in
# Blueberry Pie's debian/rules, BCM2711 only. Output: $(KX)/{system/bcm2711,IONetworkingFamily,Ethernet}.
KX := $(W)/kexts
kexts: $(KERNEL_OUT)
	PIE_REPRO_SOURCE=$(T)/src KERNEL_BUILD=$(KB) KEXT_OBJ=$(KX)/IONetworkingFamily KEXT_SOCS=$(SOC) \
		$(K)/build-ionetworking-kext.sh
	$(MAKE) -s -f $(K)/kext.mk KEXT=PIEEthernet KEXT_OBJ=$(KX)/Ethernet KEXT_PLIST=$(CURDIR)/kexts/Ethernet/Info.plist \
		KEXT_SOURCES="$(addprefix $(CURDIR)/kexts/Ethernet/,RPiGENET.cpp RPiGEM.cpp RPiPHY.cpp VirtioMMIONet.cpp)" \
		KEXT_LIBDIRS="$(KX)/IONetworkingFamily" KERNEL_BUILD=$(KB) KEXT_SOCS=$(SOC) all
	$(K)/mksystemkext.sh $(KB)/$(SOC)/obj/DEVELOPMENT_ARM64_$(UC)/config $(KX)/system/$(SOC)

# xnu's own make decides what to rebuild.
FORCE:
.PHONY: kernel kexts FORCE
