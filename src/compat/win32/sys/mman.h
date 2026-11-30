// <sys/mman.h> for Windows: the anonymous mappings the platform layer makes
// (nn::os::AllocateAddressRegion), on VirtualAlloc. Definitions in src/libc/posix_win32.c.
#pragma once
#include <stddef.h>
#include <sys/types.h>

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_PRIVATE 2
#define MAP_ANON 0x20
#define MAP_ANONYMOUS MAP_ANON
#define MAP_FAILED ((void *)-1)

#ifdef __cplusplus
extern "C" {
#endif
// Only anonymous, read-write mappings (fd -1) are supported.
void * mmap(void * addr, size_t length, int prot, int flags, int fd, long long offset);
int munmap(void * addr, size_t length);
#ifdef __cplusplus
}
#endif
