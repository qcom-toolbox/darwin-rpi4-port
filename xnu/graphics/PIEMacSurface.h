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
// What the GPU has drawn for a surface (PIEV3D.cpp), readable by the CPU: the surface's own pixels, or a buffer that holds the
// same picture in the display's format. False: the GPU has nothing to do with it. "picture.object" is to be released.
bool PIEGPUPicture(const PIESurfaceView &surface, PIESurfaceView &picture);
bool PIEDisplayStart(IOService *provider);
bool PIEInputStart(IOService *provider);
