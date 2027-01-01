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
	int32_t        place = -1;      // in the display's own memory (PIEScanoutOwn)
};

bool PIESurfaceHold(task_t task, uint32_t id, PIESurfaceView &view);
void PIESurfaceDrop(PIESurfaceView &view);
OSObject *PIESurfaceCopy(task_t task, uint32_t id, IOMemoryDescriptor **pixels);       // for the GPU; to be released
int PIESurfacePlace(const OSObject *surface);           // in the display's own memory; -1: elsewhere
int32_t PIESurfaceBusy(const PIESurfaceView &view);     // locks for writing that are held
IOReturn PIESurfacePort(task_t task, const PIESurfaceView &view, mach_port_name_t *name);
// What the GPU has drawn for a surface (PIEV3D.cpp), readable by the CPU: the surface's own pixels, or a buffer that holds the
// same picture in the display's format. False: the GPU has nothing to do with it. "picture.object" is to be released.
bool PIEGPUPicture(const PIESurfaceView &surface, PIESurfaceView &picture);
bool PIEGPUShow(const PIESurfaceView &surface);         // a surface in the display's own memory, as soon as the GPU is done with it
bool PIEGPUDrawsScreen(task_t task);                    // this is WindowServer, and it draws with the GPU
// Pictures and pointer straight from memory to the screen (PIEMacScanout.cpp). For the display:
void PIEScanoutInit(uint32_t width, uint32_t height, uint32_t pitch, uint64_t physical, const void *framebuffer);
bool PIEScanoutSwitch(int mode);
int PIEScanoutMode();
void PIEScanoutBlank(bool blank);
bool PIEScanoutSwap(uint32_t surface);
void PIEScanoutFirmware();
void PIEScanoutPointer(const uint32_t *pixels, int32_t x, int32_t y, int32_t w, int32_t h);
const void *PIEScanoutPicture();
static constexpr unsigned kPIEJobs = 256;               // of the GPU that can wait at the same time
// For a surface that is a full-screen buffer of WindowServer's:
int PIEScanoutOwn(uint32_t width, uint32_t height, uint32_t pitch, uint64_t bytes, IOMemoryDescriptor **memory);
void PIEScanoutReturn(int place);
const uint8_t *PIEScanoutBytes(int place);
// And for the GPU's driver, with its lock held:
bool PIEScanoutSize(uint32_t &width, uint32_t &height, uint32_t &pitch);               // false: finished pictures are to be copied
IOMemoryDescriptor *PIEScanoutMemory(unsigned index);
uint64_t PIEScanoutPending();
bool PIEScanoutShow(int place, uint32_t surface, uint64_t job);
void PIEScanoutWait(int place);                        // without the lock
IOReturn PIEScanoutTake(uint32_t surface, uint32_t width, uint32_t height, uint32_t pitch, unsigned &index, bool &lost);
bool PIEScanoutGive(uint32_t surface, unsigned index, bool drawn, uint64_t job, bool over);
void PIEScanoutForget(uint32_t surface);
void PIEScanoutLeave();
void PIEScanoutJobDone(uint64_t job, bool good);
// For screenshots: a row of what is on the screen, with the pointer. False: the firmware's framebuffer is all there is.
extern "C" bool PIEScreenRow(uint32_t row, uint32_t *pixels);
bool PIEDisplayStart(IOService *provider);
bool PIEInputStart(IOService *provider);
