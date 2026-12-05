// The host heap on Android (src/compat/d3_host_malloc.h).
//
// Inside libmain.so `malloc` and `free` are the game's (cmake/android_exports.map keeps them
// local, so the system's libraries never see them). Bionic, unlike glibc, has no second
// name for its allocator, so its functions are looked up in libc.so itself.
#ifdef __ANDROID__
#include <dlfcn.h>
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

static struct {
    void * (*malloc)(size_t);
    void * (*calloc)(size_t, size_t);
    void * (*memalign)(size_t, size_t);
    void * (*realloc)(void *, size_t);
    void (*free)(void *);
} g_libc;

static void LoadLibc(void)
{
    if (__atomic_load_n(&g_libc.free, __ATOMIC_ACQUIRE))
        return;
    void * libc = dlopen("libc.so", RTLD_NOW | RTLD_NOLOAD);
    if (!libc)
        libc = dlopen("libc.so", RTLD_NOW);
    g_libc.malloc = (void * (*)(size_t))dlsym(libc, "malloc");
    g_libc.calloc = (void * (*)(size_t, size_t))dlsym(libc, "calloc");
    g_libc.memalign = (void * (*)(size_t, size_t))dlsym(libc, "memalign");
    g_libc.realloc = (void * (*)(void *, size_t))dlsym(libc, "realloc");
    void (*f)(void *) = (void (*)(void *))dlsym(libc, "free");
    if (!g_libc.malloc || !g_libc.calloc || !g_libc.memalign || !g_libc.realloc || !f)
    {
        static const char kMessage[] = "host heap: bionic's allocator was not found in libc.so\n";
        write(2, kMessage, sizeof kMessage - 1);
        abort();
    }
    __atomic_store_n(&g_libc.free, f, __ATOMIC_RELEASE);
}

void * d3_host_malloc(size_t size) { LoadLibc(); return g_libc.malloc(size); }
void * d3_host_calloc(size_t count, size_t size) { LoadLibc(); return g_libc.calloc(count, size); }
void * d3_host_memalign(size_t alignment, size_t size) { LoadLibc(); return g_libc.memalign(alignment, size); }
void * d3_host_realloc(void * p, size_t size) { LoadLibc(); return g_libc.realloc(p, size); }
void d3_host_free(void * p) { LoadLibc(); g_libc.free(p); }
#endif
