// The Windows definitions behind src/compat/win32/d3_posix.h.
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <io.h>
#include <stddef.h>

long long d3_pread(int fd, void * buf, size_t count, long long offset)
{
    HANDLE file = (HANDLE)_get_osfhandle(fd);
    OVERLAPPED at = {0};
    DWORD done = 0;
    at.Offset = (DWORD)offset;
    at.OffsetHigh = (DWORD)(offset >> 32);
    if (!ReadFile(file, buf, (DWORD)count, &done, &at))
    {
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    }
    return done;
}

long long d3_pwrite(int fd, const void * buf, size_t count, long long offset)
{
    HANDLE file = (HANDLE)_get_osfhandle(fd);
    OVERLAPPED at = {0};
    DWORD done = 0;
    at.Offset = (DWORD)offset;
    at.OffsetHigh = (DWORD)(offset >> 32);
    return WriteFile(file, buf, (DWORD)count, &done, &at) ? (long long)done : -1;
}

void arc4random_buf(void * buf, size_t count)
{
    BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)count, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}
#endif

#ifdef _WIN32
void * mmap(void * addr, size_t length, int prot, int flags, int fd, long long offset)
{
    (void)addr; (void)prot; (void)flags; (void)offset;
    if (fd != -1)
    {
        return (void *)-1;
    }
    void * p = VirtualAlloc(NULL, length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return p ? p : (void *)-1;
}

int munmap(void * addr, size_t length)
{
    (void)length;
    return VirtualFree(addr, 0, MEM_RELEASE) ? 0 : -1;
}
#endif
