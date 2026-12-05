// Prints what happened and the call stack when the program crashes. Installed
// before the game's static initialisers run, so crashes there are reported too.
#ifdef _WIN32
// Windows: an unhandled-exception filter. It prints the exception, the faulting address
// and the return addresses on the stack as offsets into d3.exe, which
// `llvm-symbolizer --obj=d3.exe` (or addr2line) turns into functions and lines.
#include <windows.h>
#include <stdio.h>

static const char * ExceptionName(DWORD code)
{
    switch (code)
    {
    case EXCEPTION_ACCESS_VIOLATION: return "invalid memory access";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_BREAKPOINT: return "trap (a failed check in the game)";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer division by zero";
    default: return "exception";
    }
}

static LONG WINAPI OnCrash(EXCEPTION_POINTERS * info)
{
    HMODULE exe = GetModuleHandleW(NULL);
    void * frames[48];
    USHORT count = RtlCaptureStackBackTrace(0, 48, frames, NULL);
    fprintf(stderr, "\nCrash: %s (0x%08lx) at %p (d3.exe+0x%llx)\nCall stack (offsets into d3.exe):\n",
            ExceptionName(info->ExceptionRecord->ExceptionCode), (unsigned long)info->ExceptionRecord->ExceptionCode,
            info->ExceptionRecord->ExceptionAddress,
            (unsigned long long)((char *)info->ExceptionRecord->ExceptionAddress - (char *)exe));
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2)
    {
        ULONG_PTR kind = info->ExceptionRecord->ExceptionInformation[0];
        fprintf(stderr, "  %s address %p\n", kind == 0 ? "reading" : kind == 1 ? "writing" : "running at",
                (void *)info->ExceptionRecord->ExceptionInformation[1]);
    }
    const CONTEXT * c = info->ContextRecord;
    fprintf(stderr, "  rax %016llx rbx %016llx rcx %016llx rdx %016llx\n"
                    "  rsi %016llx rdi %016llx rbp %016llx rsp %016llx\n"
                    "  r8  %016llx r9  %016llx r10 %016llx r11 %016llx\n",
            c->Rax, c->Rbx, c->Rcx, c->Rdx, c->Rsi, c->Rdi, c->Rbp, c->Rsp, c->R8, c->R9, c->R10, c->R11);
    for (USHORT i = 0; i < count; i++)
    {
        HMODULE module = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)frames[i], &module);
        if (module == exe)
            fprintf(stderr, "  d3.exe+0x%llx\n", (unsigned long long)((char *)frames[i] - (char *)exe));
        else
            fprintf(stderr, "  %p\n", frames[i]);
    }
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}

__attribute__((constructor(101))) static void InstallCrashHandler(void)
{
    SetUnhandledExceptionFilter(OnCrash);
}

#elif defined(__ANDROID__)
// Android: no handler of our own. The system's crash reporter (debuggerd) writes the
// stack, with libmain.so's function names, to logcat and a tombstone; a handler that
// ended the process itself would stop it.
#else
#include <execinfo.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>
#include <unistd.h>

static char g_altStack[64 * 1024];

static void OnCrash(int sig, siginfo_t * info, void * context)
{
    void * frames[48];
    char line[128];
    int count;

    snprintf(line, sizeof line, "\nCrash: %s at address %p\nCall stack:\n",
             sig == SIGSEGV ? "invalid memory access" : sig == SIGBUS ? "bus error" : sig == SIGILL ? "illegal instruction"
             : sig == SIGTRAP ? "trap (a failed check in the game)" : sig == SIGABRT ? "abort" : "arithmetic error",
             info->si_addr);
    write(STDERR_FILENO, line, strlen(line));
#if defined(__APPLE__) && defined(__aarch64__)
    {
        // The faulting function itself is often missing from the stack below.
        ucontext_t * uc = (ucontext_t *)context;
        void * pc[2] = {(void *)uc->uc_mcontext->__ss.__pc, (void *)uc->uc_mcontext->__ss.__lr};
        write(STDERR_FILENO, "Faulting instruction, then its caller:\n", 39);
        backtrace_symbols_fd(pc, 2, STDERR_FILENO);
        for (int i = 0; i < 29; i++)
        {
            snprintf(line, sizeof line, "x%-2d %016llx%s", i, (unsigned long long)uc->uc_mcontext->__ss.__x[i], i % 4 == 3 ? "\n" : "  ");
            write(STDERR_FILENO, line, strlen(line));
        }
        write(STDERR_FILENO, "\n", 1);
    }
#else
    (void)context;
#endif
    count = backtrace(frames, 48);
    backtrace_symbols_fd(frames, count, STDERR_FILENO);
#ifdef __APPLE__
    // For source lines: atos -o build/macos/d3 -s <slide> <address>...
    snprintf(line, sizeof line, "Image slide: 0x%lx\n", (unsigned long)_dyld_get_image_vmaddr_slide(0));
    write(STDERR_FILENO, line, strlen(line));
#endif
    _exit(128 + sig);
}

__attribute__((constructor(101))) static void InstallCrashHandler(void)
{
    stack_t stack;
    struct sigaction action;

    stack.ss_sp = g_altStack;
    stack.ss_size = sizeof g_altStack;
    stack.ss_flags = 0;
    sigaltstack(&stack, NULL);

    memset(&action, 0, sizeof action);
    action.sa_sigaction = OnCrash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, NULL);
    sigaction(SIGBUS, &action, NULL);
    sigaction(SIGILL, &action, NULL);
    sigaction(SIGFPE, &action, NULL);
    sigaction(SIGTRAP, &action, NULL);
    sigaction(SIGABRT, &action, NULL);
}
#endif
