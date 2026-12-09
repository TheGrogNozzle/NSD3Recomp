// Included before every decomp source file (see cmake/DecompSources.cmake).
// It makes the host's basic types and libc names look like the Switch's where the
// game's source depends on the difference. Keep it small: each entry says why.
#pragma once

// The mods' settings (d3_mod_*), so a mod's patched line can ask for one without declaring it.
#include "d3_mod_settings.h"

#ifdef __cplusplus
// All followers at once (src/mods/followers.cpp, setting all_followers; issue #107), for the
// game's patched lines. Ids are the game's ACDIDs passed as int.
//   D3ModFollowersList   the hero's followers out now: all of them with the setting on, else the
//                        game's one (PlayerGetHireling); returns how many.
//   D3ModFollowersPick   which follower PlayerGetHireling answers with: on the server the hero's
//                        chosen one, on the client the one the follower screen shows.
//   D3ModFollowersNext   the class (HirelingClass) the follower screen would show next, or 0.
//   D3ModFollowersCycle  shows that one; returns its class, or 0 when there is no other.
int D3ModFollowersList(int idACDPlayer, int * pidACDFollowers, int nMax);
int D3ModFollowersPick(int idACDPlayer, int idACDFirst);
int D3ModFollowersNext(int idACDPlayer, int nStep);
int D3ModFollowersCycle(int idACDPlayer, int nStep);
#endif

// 64-bit integer types. On the Switch (and Linux) int64_t is `long`; macOS makes it
// `long long`. Both are 64 bits, but they are different types to the compiler, and
// the game's source relies on uint64 and `unsigned long` being the same type
// (overloads, references, template arguments). The macOS SDK defines these two
// typedefs behind the guards below, so claiming the guards first is enough.
//
// On Apple silicon, <arm_neon.h> must see the SDK's own `long long` first: with Apple clang
// 2100.3 and later (and LLVM 23), a NEON vector of `long` crashes the compiler as it names a
// function taking any NEON type (the Domino physics' dmMath). So it is included here with
// the two typedefs under other names, which also claims their guards.
#if defined(__APPLE__) && defined(__LP64__)
#if defined(__aarch64__)
#define int64_t d3_sdk_int64_t
#define uint64_t d3_sdk_uint64_t
#include <arm_neon.h>
#undef int64_t
#undef uint64_t
#else
#define _INT64_T
#define _UINT64_T
#endif
typedef long int64_t;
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

// Android (bionic): glibc's name for mbstate_t (blz/char_traits.h), and aligned_alloc, which
// bionic declares only from API 28 (the game defines it; MainNX64.cpp).
#ifdef __ANDROID__
#include <wchar.h>
typedef mbstate_t __mbstate_t;
#ifdef __cplusplus
extern "C"
#endif
void * aligned_alloc(size_t alignment, size_t size);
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
