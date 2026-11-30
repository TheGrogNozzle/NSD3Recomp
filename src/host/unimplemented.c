#include "unimplemented.h"

#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <execinfo.h>
#include <unistd.h>
#endif

// Prints the missing function and who called it, then stops.
void d3_unimplemented(const char * name)
{
    void * frames[24];
    int count;

    fprintf(stderr, "\nNot implemented yet: %s\nCalled from:\n", name);
#ifdef _WIN32
    // Offsets into d3.exe: `llvm-symbolizer --obj=d3.exe 0x...` names them.
    count = RtlCaptureStackBackTrace(2, 24, frames, NULL);
    for (int i = 0; i < count; i++)
    {
        fprintf(stderr, "  d3.exe+0x%llx\n", (unsigned long long)((char *)frames[i] - (char *)GetModuleHandleW(NULL)));
    }
    fflush(stderr);
#else
    count = backtrace(frames, 24);
    if (count > 2)
    {
        backtrace_symbols_fd(frames + 2, count - 2, STDERR_FILENO);
    }
#endif
    abort();
}
