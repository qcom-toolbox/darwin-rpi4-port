# SPDX-License-Identifier: BSD-2-Clause
# The Bluetooth chip's serial port. Called by build/bluetooth.sh, which sets KEXT_SDK, KEXT_SYSTEM_DIR, KEXT_LIBDIRS and O.
TOOLCHAIN ?= /usr/lib/pietoolchain/toolchain
KEXT := PIEBluetooth
KEXT_OBJ := $(O)/PIEBluetooth
KEXT_SOCS := bcm2711
KEXT_SOURCES := PIEBluetooth.cpp PIEBluetoothHCI.cpp PIEBluetoothHID.cpp
KEXT_CXXFLAGS := -Wall -Werror -Wno-inconsistent-missing-override
include $(TOOLCHAIN)/kernel/kext.mk
