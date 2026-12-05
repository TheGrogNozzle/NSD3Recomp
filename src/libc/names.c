// Two C library names the source uses with the Switch libc's spelling.
// glibc already has both (__errno_location and a variable named stdin), so this is macOS only,
// but for Android's errno accessor (bionic calls it __errno; its stdin is a variable).
#ifdef __ANDROID__
#include <errno.h>

int * __errno_location(void)
{
    return &errno;
}
#endif
#ifdef __APPLE__
#include <errno.h>
#include <stdio.h>

// The Switch libc's (and Linux's) accessor for errno. macOS calls it __error.
int * __errno_location(void)
{
    return &errno;
}

// curl's formdata.c binds to a linker symbol spelled exactly `stdin` (no platform
// prefix); on macOS stdin is a macro for another variable. Give it one, set before
// main runs.
#undef stdin
FILE * d3_stdin __asm__("stdin");
FILE * d3_stdin;

__attribute__((constructor)) static void d3_init_stdin(void)
{
    d3_stdin = __stdinp;
}
#endif
