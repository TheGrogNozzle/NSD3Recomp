// Included before every decomp source file (see cmake/DecompSources.cmake).
// It makes the host's basic types and libc names look like the Switch's where the
// game's source depends on the difference. Keep it small: each entry says why.
#pragma once

// The mods' settings (d3_mod_*), so a mod's patched line can ask for one without declaring it.
#include "d3_mod_settings.h"

// 64-bit integer types. On the Switch (and Linux) int64_t is `long`; macOS makes it
// `long long`. Both are 64 bits, but they are different types to the compiler, and
// the game's source relies on uint64 and `unsigned long` being the same type
// (overloads, references, template arguments). The macOS SDK defines these two
// typedefs behind the guards below, so claiming the guards first is enough.
#if defined(__APPLE__) && defined(__LP64__)
#define D3_SWITCH_LP64_TYPES 1
#define _INT64_T
typedef long int64_t;
#define _UINT64_T
typedef unsigned long uint64_t;
#endif

// Headers the Switch libc pulled in indirectly and the source uses without including.
#include <stdarg.h>
#include <string.h>

#ifdef __cplusplus
#include <cstring>
// macOS defines the byte-order functions as macros; the game declares its own
// functions with these names (Blizzard/Config/Platform/NX64.h). Include the header
// that defines the macros now, so its guard stops them coming back, then drop them.
// (Not <arpa/inet.h>: the game has its own struct sockaddr.)
#ifdef __APPLE__
#include <sys/_endian.h>
#endif
#undef htons
#undef htonl
#undef ntohs
#undef ntohl
#endif

// Windows (MinGW): names the source takes from the Switch's newlib or from glibc.
#ifdef _WIN32
#include <wchar.h>
typedef mbstate_t __mbstate_t;   // blz/char_traits.h
#include "win32/d3_posix.h"      // gmtime_r, timegm, ...
// C11 aligned_alloc: the game defines it (MainNX64.cpp) and calls it from C++11 code
// (NX64NVNCore.cpp), where MinGW's headers do not declare it.
#ifdef __cplusplus
extern "C"
#endif
void * aligned_alloc(size_t alignment, size_t size);
#endif
