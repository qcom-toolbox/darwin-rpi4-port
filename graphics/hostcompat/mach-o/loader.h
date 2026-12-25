/* SPDX-License-Identifier: BSD-2-Clause
 * Stand-ins, so that ProjectMalum's mfv3d_shader.c also compiles on Linux, for the tests on the PC. No program has a
 * UUID there, which turns the shader cache on disk off. */
#pragma once
#include <stdint.h>
#include <sys/stat.h>
struct mach_header_64 { uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved; };
struct load_command { uint32_t cmd, cmdsize; };
struct uuid_command { uint32_t cmd, cmdsize; uint8_t uuid[16]; };
#define MH_MAGIC_64 0xfeedfacf
#define LC_UUID 0x1b
#define _CS_DARWIN_USER_CACHE_DIR 65538
#define st_mtimespec st_mtim
