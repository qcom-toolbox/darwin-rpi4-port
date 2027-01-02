// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <IOKit/IOService.h>

// What bluetoothd calls the kernel's Bluetooth controller. See PIEBluetoothHCI.cpp.
IOService *PIEBluetoothHCIPublish(IOService *provider);
