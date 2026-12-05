// The host's own allocator, reached by names other than malloc/free: inside this program
// those are the game's (it defines them, as it does on the Switch). Used by the platform
// layer (src/nn/mem/mem.cpp) and the sound code (src/audio/).
#pragma once
#include <stddef.h>

#if defined(__APPLE__)
#include <malloc/malloc.h>
static inline void * d3_host_malloc(size_t size) { return malloc_zone_malloc(malloc_default_zone(), size); }
static inline void * d3_host_calloc(size_t count, size_t size) { return malloc_zone_calloc(malloc_default_zone(), count, size); }
static inline void * d3_host_memalign(size_t alignment, size_t size) { return malloc_zone_memalign(malloc_default_zone(), alignment, size); }
static inline void * d3_host_realloc(void * p, size_t size) { return malloc_zone_realloc(malloc_default_zone(), p, size); }
static inline void d3_host_free(void * p) { malloc_zone_free(malloc_default_zone(), p); }
#elif defined(_WIN32) || defined(__ANDROID__)
// The C runtime's heap, reached past the game's malloc/free (src/libc/host_heap_win32.c,
// src/libc/host_heap_android.c: bionic exports no second name for its allocator).
#ifdef __cplusplus
extern "C" {
#endif
void * d3_host_malloc(size_t size);
void * d3_host_calloc(size_t count, size_t size);
void * d3_host_memalign(size_t alignment, size_t size);
void * d3_host_realloc(void * p, size_t size);
void d3_host_free(void * p);
#ifdef __cplusplus
}
#endif
#elif defined(__GLIBC__) || defined(__linux__)
#ifdef __cplusplus
extern "C" {
#endif
// glibc's allocator under its internal names, which it exports.
void * __libc_malloc(size_t size);
void * __libc_calloc(size_t count, size_t size);
void * __libc_memalign(size_t alignment, size_t size);
void * __libc_realloc(void * p, size_t size);
void __libc_free(void * p);
#ifdef __cplusplus
}
#endif
static inline void * d3_host_malloc(size_t size) { return __libc_malloc(size); }
static inline void * d3_host_calloc(size_t count, size_t size) { return __libc_calloc(count, size); }
static inline void * d3_host_memalign(size_t alignment, size_t size) { return __libc_memalign(alignment, size); }
static inline void * d3_host_realloc(void * p, size_t size) { return __libc_realloc(p, size); }
static inline void d3_host_free(void * p) { __libc_free(p); }
#else
#error "d3_host_malloc.h: name the host allocator for this platform"
#endif
