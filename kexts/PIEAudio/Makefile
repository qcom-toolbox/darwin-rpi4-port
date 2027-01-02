# SPDX-License-Identifier: BSD-2-Clause
# The sound driver. Called by build/audio.sh, which sets KEXT_SDK, KEXT_SYSTEM_DIR and O.
TOOLCHAIN ?= /usr/lib/pietoolchain/toolchain
KEXT := PIEAudio
KEXT_OBJ := $(O)/PIEAudio
KEXT_SOCS := bcm2711
KEXT_SOURCES := PIEAudio.cpp
KEXT_CXXFLAGS := -Wall -Werror -Wno-inconsistent-missing-override
include $(TOOLCHAIN)/kernel/kext.mk
