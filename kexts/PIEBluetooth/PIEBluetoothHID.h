// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stdint.h>

// A Bluetooth keyboard or mouse. See PIEBluetoothHID.cpp.
struct PIEBluetoothHID;
PIEBluetoothHID *PIEBluetoothHIDCreate(const uint8_t *descriptor, uint32_t length);     // nullptr: it has no keys and does not point
void PIEBluetoothHIDReport(PIEBluetoothHID *, const uint8_t *report, uint32_t length);
void PIEBluetoothHIDDestroy(PIEBluetoothHID *);                                         // lets go of everything that is held down
