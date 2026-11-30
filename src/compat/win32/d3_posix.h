// POSIX names the platform layer uses that MinGW does not have. Force-included into this
// repository's own code on Windows (CMakeLists.txt); the definitions that need Windows
// headers are in src/libc/posix_win32.c, so this header stays light.
#pragma once
#ifdef _WIN32
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>
#include <direct.h>

#ifdef __cplusplus
extern "C" {
#endif

// Read or write at an offset without moving the file position (as POSIX does).
long long d3_pread(int fd, void * buf, size_t count, long long offset);
long long d3_pwrite(int fd, const void * buf, size_t count, long long offset);
#define pread d3_pread
#define pwrite d3_pwrite

// 64-bit file sizes. MinGW's plain stat has a 32-bit st_size, and the game's largest
// archive (Common.cpk) is over 2 GB. The header is included first so that the names below
// only redirect, never redefine, its structures.
#include <sys/stat.h>
#define stat _stat64
#define fstat _fstat64
// No symbolic links to tell apart here.
#define lstat _stat64

// Fills the buffer from the system's random number generator.
void arc4random_buf(void * buf, size_t count);

static inline struct tm * gmtime_r(const time_t * t, struct tm * out) { return gmtime_s(out, t) ? 0 : out; }
static inline struct tm * localtime_r(const time_t * t, struct tm * out) { return localtime_s(out, t) ? 0 : out; }
static inline time_t timegm(struct tm * tm) { return _mkgmtime(tm); }

#ifdef __cplusplus
}
// POSIX mkdir takes the permissions too; Windows has none to set.
static inline int mkdir(const char * path, int) { return _mkdir(path); }
#endif
#endif
