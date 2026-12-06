// Prints what happened and the call stack when the program crashes. Installed
// before the game's static initialisers run, so crashes there are reported too.
#ifdef _WIN32
// Windows: an unhandled-exception filter. It prints the exception, the faulting address
// and the return addresses on the stack as offsets into d3.exe, which
// `llvm-symbolizer --obj=d3.exe` (or addr2line) turns into functions and lines.
#include <windows.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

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

// One line for an address: an offset into d3.exe, or the bare address in another module.
static void PrintFrame(HMODULE exe, DWORD64 pc)
{
    HMODULE module = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(ULONG_PTR)pc, &module);
    if (module == exe)
        fprintf(stderr, "  d3.exe+0x%llx\n", (unsigned long long)(pc - (DWORD64)(ULONG_PTR)exe));
    else
        fprintf(stderr, "  %p\n", (void *)(ULONG_PTR)pc);
}

// The stack of the code that crashed, unwound from its registers with the unwind tables in
// d3.exe (RtlCaptureStackBackTrace here would only show this handler and Windows' exception
// dispatch, as v0.4.9's logs did).
static void PrintStack(HMODULE exe, CONTEXT walk)
{
    for (int i = 0; i < 48 && walk.Rip; i++)
    {
        PrintFrame(exe, walk.Rip);
        DWORD64 base = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(walk.Rip, &base, NULL);
        if (function)
        {
            PVOID handlerData = NULL;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, walk.Rip, function, &walk, &handlerData, &establisher, NULL);
        }
        else
        {
            // A leaf function: its return address is on top of the stack.
            if (!walk.Rsp || (walk.Rsp & 7))
                break;
            walk.Rip = *(DWORD64 *)(ULONG_PTR)walk.Rsp;
            walk.Rsp += 8;
        }
    }
    fflush(stderr);
}

static LONG WINAPI OnCrash(EXCEPTION_POINTERS * info)
{
    HMODULE exe = GetModuleHandleW(NULL);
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
    fflush(stderr);
    PrintStack(exe, *info->ContextRecord);
    return EXCEPTION_EXECUTE_HANDLER;
}

// abort() (the game's own aborts, std::terminate) ends in a fast-fail by default, which no
// handler sees, so v0.4.x logged nothing for it. Here it prints the stack first.
static void PrintHere(const char * what)
{
    CONTEXT here;
    RtlCaptureContext(&here);
    fprintf(stderr, "\nCrash: %s\nCall stack (offsets into d3.exe):\n", what);
    PrintStack(GetModuleHandleW(NULL), here);
}

static void OnAbort(int sig)
{
    (void)sig;
    PrintHere("abort");
    _exit(3);
}

// A bad argument to a C library function: the call fails with an error and the game goes on
// (as it did before this handler), but the first few are logged with their stack.
static void OnBadArgument(const wchar_t * expression, const wchar_t * function, const wchar_t * file, unsigned line,
                          uintptr_t reserved)
{
    static volatile LONG count;
    (void)expression, (void)function, (void)file, (void)line, (void)reserved;
    if (InterlockedIncrement(&count) > 3)
        return;
    CONTEXT here;
    RtlCaptureContext(&here);
    fprintf(stderr, "\nC library: a call got an invalid argument and failed (the game goes on)\nCall stack (offsets into d3.exe):\n");
    PrintStack(GetModuleHandleW(NULL), here);
}

// A thread's stack overflow leaves the handler no stack to run on unless some is kept back.
void d3_crash_thread_start(void)
{
    ULONG keep = 64 * 1024;
    SetThreadStackGuarantee(&keep);
}

void d3_crash_thread_end(void) {}

__attribute__((constructor(101))) static void InstallCrashHandler(void)
{
    SetUnhandledExceptionFilter(OnCrash);
    d3_crash_thread_start();
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    signal(SIGABRT, OnAbort);
    _set_invalid_parameter_handler(OnBadArgument);
}

#elif defined(__ANDROID__)
// Android: no handler of our own. The system's crash reporter (debuggerd) writes the
// stack, with libmain.so's function names, to logcat and a tombstone; a handler that
// ended the process itself would stop it.
void d3_crash_thread_start(void) {}
void d3_crash_thread_end(void) {}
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

// Each thread needs a stack of its own for the handler: without one, a thread's stack overflow
// ends the game with no report. Game threads call this as they start (src/nn/os/os_thread.cpp).
void d3_crash_thread_start(void)
{
    stack_t stack;
    stack.ss_sp = malloc(64 * 1024);
    stack.ss_size = 64 * 1024;
    stack.ss_flags = 0;
    if (stack.ss_sp && sigaltstack(&stack, NULL) != 0)
        free(stack.ss_sp);
}

// As the thread ends: its handler stack is given back.
void d3_crash_thread_end(void)
{
    stack_t old, off;
    memset(&off, 0, sizeof off);
    off.ss_flags = SS_DISABLE;
    if (sigaltstack(&off, &old) == 0 && old.ss_sp && old.ss_sp != g_altStack && !(old.ss_flags & SS_DISABLE))
        free(old.ss_sp);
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

// The game's own fatal checks (DisplayInternalError, patched in cmake/DecompSources.cmake)
// end in ExitProgram's trap with no message of their own: this names the check's source line
// and the code that failed it, before the crash report.
#ifdef _WIN32
void d3_report_fatal(const char * message, int line, int code, void * caller)
{
    HMODULE module = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)caller, &module);
    fprintf(stderr, "\nGame check failed: line %d, error %d%s%s, called from d3.exe+0x%llx\n", line, code,
            message ? ": " : "", message ? message : "",
            (unsigned long long)((char *)caller - (char *)(module ? module : GetModuleHandleW(NULL))));
    fflush(stderr);
}
#else
#include <stdio.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
void d3_report_fatal(const char * message, int line, int code, void * caller)
{
#ifdef __APPLE__
    // Without the slide, for atos -o d3 <address>.
    fprintf(stderr, "\nGame check failed: line %d, error %d%s%s, called from %p (0x%lx without the image slide)\n", line,
            code, message ? ": " : "", message ? message : "", caller,
            (unsigned long)((char *)caller - (char *)_dyld_get_image_vmaddr_slide(0)));
#else
    fprintf(stderr, "\nGame check failed: line %d, error %d%s%s, called from %p\n", line, code,
            message ? ": " : "", message ? message : "", caller);
#endif
    fflush(stderr);
}
#endif
