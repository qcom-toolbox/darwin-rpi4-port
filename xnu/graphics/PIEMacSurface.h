// SPDX-License-Identifier: MIT
// Between the two XNU graphics services: a surface, held by the display while it is on screen.
#pragma once
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSObject.h>

struct PIESurfaceView {
	OSObject      *object;
	const uint8_t *bytes;
	uint64_t       length;
	uint32_t       id, width, height, pitch, offset, bytesPerElement, format, planes;
};

bool PIESurfaceHold(task_t task, uint32_t id, PIESurfaceView &view);
void PIESurfaceDrop(PIESurfaceView &view);
OSObject *PIESurfaceCopy(task_t task, uint32_t id, IOMemoryDescriptor **pixels);       // for the GPU; to be released
int32_t PIESurfaceBusy(const PIESurfaceView &view);     // locks for writing that are held
IOReturn PIESurfacePort(task_t task, const PIESurfaceView &view, mach_port_name_t *name);
bool PIEDisplayStart(IOService *provider);
bool PIEInputStart(IOService *provider);
