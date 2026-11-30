// The host heap on Windows (src/compat/d3_host_malloc.h).
//
// Inside this program `malloc` and `free` are the game's, and the game hands every block to
// these functions. The C runtime's own allocator is reached through its import pointers
// (__imp_malloc ...), which the game's names do not shadow. Memory the C runtime itself
// returns (strdup, getcwd ...) and later meets the game's free therefore comes from, and
// goes back to, the same heap.
//
// The runtime's malloc aligns to 16 bytes. Larger alignments come from _aligned_malloc,
// whose blocks must go back to _aligned_free: they are remembered in a small table.
#ifdef _WIN32
#include <windows.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The C runtime's functions, looked up in ucrtbase.dll (loaded with every MinGW UCRT
// program). Linking them by name is not possible: the names are the game's here.
static struct {
    void * (*malloc)(size_t);
    void * (*calloc)(size_t, size_t);
    void * (*realloc)(void *, size_t);
    void (*free)(void *);
} g_crt;

static void LoadCrt(void)
{
    if (g_crt.free)
        return;
    HMODULE ucrt = GetModuleHandleW(L"ucrtbase.dll");
    if (!ucrt)
        ucrt = LoadLibraryW(L"ucrtbase.dll");
    g_crt.malloc = (void * (*)(size_t))GetProcAddress(ucrt, "malloc");
    g_crt.calloc = (void * (*)(size_t, size_t))GetProcAddress(ucrt, "calloc");
    g_crt.realloc = (void * (*)(void *, size_t))GetProcAddress(ucrt, "realloc");
    MemoryBarrier();
    g_crt.free = (void (*)(void *))GetProcAddress(ucrt, "free");
    if (!g_crt.malloc || !g_crt.free)
    {
        fputs("host heap: the C runtime's allocator was not found in ucrtbase.dll\n", stderr);
        abort();
    }
}
#define __imp_malloc (LoadCrt(), g_crt.malloc)
#define __imp_calloc (LoadCrt(), g_crt.calloc)
#define __imp_realloc (LoadCrt(), g_crt.realloc)
#define __imp_free (LoadCrt(), g_crt.free)

// Open-addressed table of the over-aligned blocks: address -> alignment. It never
// allocates, so it is safe to use from inside the allocator.
enum { kSlots = 1 << 16 };
static struct { void * p; size_t alignment; } g_aligned[kSlots];
static SRWLOCK g_lock = SRWLOCK_INIT;
static volatile LONG g_alignedCount;

static size_t Slot(const void * p)
{
    uintptr_t h = (uintptr_t)p >> 4;
    h ^= h >> 17;
    h *= 0x9E3779B97F4A7C15ull;
    return (size_t)(h >> 48) & (kSlots - 1);
}

static void Remember(void * p, size_t alignment)
{
    AcquireSRWLockExclusive(&g_lock);
    size_t i = Slot(p);
    while (g_aligned[i].p && g_aligned[i].p != (void *)1)
        i = (i + 1) & (kSlots - 1);
    g_aligned[i].p = p;
    g_aligned[i].alignment = alignment;
    InterlockedIncrement(&g_alignedCount);
    ReleaseSRWLockExclusive(&g_lock);
}

// The alignment the block was made with, or 0 if it is an ordinary block (removed when take).
static size_t Lookup(void * p, int take)
{
    if (!g_alignedCount)
        return 0;
    size_t alignment = 0;
    if (take)
        AcquireSRWLockExclusive(&g_lock);
    else
        AcquireSRWLockShared(&g_lock);
    for (size_t i = Slot(p), n = 0; g_aligned[i].p && n < kSlots; i = (i + 1) & (kSlots - 1), n++)
    {
        if (g_aligned[i].p == p)
        {
            alignment = g_aligned[i].alignment;
            if (take)
            {
                g_aligned[i].p = (void *)1;     // tombstone, keeps later probes intact
                InterlockedDecrement(&g_alignedCount);
            }
            break;
        }
    }
    if (take)
        ReleaseSRWLockExclusive(&g_lock);
    else
        ReleaseSRWLockShared(&g_lock);
    return alignment;
}

void * d3_host_malloc(size_t size) { return __imp_malloc(size ? size : 1); }
void * d3_host_calloc(size_t count, size_t size) { return __imp_calloc(count ? count : 1, size ? size : 1); }

void * d3_host_memalign(size_t alignment, size_t size)
{
    if (alignment <= 16)
        return d3_host_malloc(size);
    void * p = _aligned_malloc(size ? size : 1, alignment);
    if (p)
        Remember(p, alignment);
    return p;
}

void * d3_host_realloc(void * p, size_t size)
{
    if (!p)
        return d3_host_malloc(size);
    size_t alignment = Lookup(p, 0);
    if (!alignment)
        return __imp_realloc(p, size ? size : 1);
    void * q = _aligned_realloc(p, size ? size : 1, alignment);
    if (q && q != p)
    {
        Lookup(p, 1);
        Remember(q, alignment);
    }
    return q;
}

void d3_host_free(void * p)
{
    if (!p)
        return;
    if (Lookup(p, 1))
        _aligned_free(p);
    else
        __imp_free(p);
}
#endif
