// Starting the game again from inside it, for the settings that take effect at the next start
// (the Options menu's Mods pages, src/mods/options_page.inc).
//
// d3_request_restart() asks to leave the way the Exit Game entry does, so the game saves
// first (src/nn/oe/oe.cpp). Right before the process ends, d3_restart_exit_code() starts it
// again:
//   - Mac and Linux: the program replaces itself (execv) with the same arguments, folder
//     and environment, so a launcher that waits on it, and its output file, carry on.
//   - Windows under NSD3Recomp.exe (tools/release/launcher.c), which sets
//     NSD3RECOMP_RESTART_CODE: the process ends with that code and the launcher starts the
//     game again, into the same log.
//   - Windows otherwise: a new process with the same command line, folder and environment.
//   - Android and iOS: an app cannot replace its own process, so the game just ends; the
//     player starts it again from the launcher or home screen (the settings are saved by then).

#include <atomic>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#if defined(__APPLE__) && !defined(D3_IOS)
#include <mach-o/dyld.h>
#endif
#endif

extern "C" void D3ModRequestExit();
namespace nn { namespace os { char ** GetHostArgv(); } }

static std::atomic<bool> g_restart;

extern "C" void d3_request_restart(void)
{
    fprintf(stderr, "restart: asked for; saving first\n");
    g_restart = true;
    D3ModRequestExit();
}

extern "C" void d3_mods_clean_exit(void);  // src/host/mod_settings.cpp: a normal end, not a failed start

// Called as the process ends normally (src/nn/oe/oe.cpp): the exit code, after starting the
// game again when that was asked for.
extern "C" int d3_restart_exit_code(void)
{
    d3_mods_clean_exit();
    if (!g_restart.load())
    {
        return 0;
    }
#ifdef _WIN32
    if (const char * szCode = getenv("NSD3RECOMP_RESTART_CODE"))
    {
        if (int nCode = atoi(szCode))
        {
            fprintf(stderr, "restart: the launcher starts the game again\n");
            fflush(nullptr);
            return nCode;
        }
    }
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    static wchar_t s_line[32768];
    lstrcpynW(s_line, GetCommandLineW(), 32768);
    fprintf(stderr, "restart: starting the game again\n");
    fflush(nullptr);
    if (CreateProcessW(NULL, s_line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    else
    {
        fprintf(stderr, "restart: could not start the game again (error %lu)\n", GetLastError());
    }
    return 0;
#elif defined(__ANDROID__) || defined(D3_IOS)
    fprintf(stderr, "restart: this system cannot restart the app in place; start the game again\n");
    fflush(nullptr);
    return 0;
#else
    char ** argv = nn::os::GetHostArgv();
    static char s_path[4096];
    const char * szPath = argv ? argv[0] : nullptr;
#ifdef __APPLE__
    uint32_t nSize = sizeof s_path;
    if (_NSGetExecutablePath(s_path, &nSize) == 0)
    {
        szPath = s_path;
    }
#else
    ssize_t n = readlink("/proc/self/exe", s_path, sizeof s_path - 1);
    if (n > 0)
    {
        s_path[n] = 0;
        szPath = s_path;
    }
#endif
    if (szPath && argv)
    {
        fprintf(stderr, "restart: starting the game again\n");
        fflush(nullptr);
        // Files and sockets stay open across execv unless marked close-on-exec: the archives,
        // the shader caches and a LAN host's listening sockets would pile up with each
        // restart. 0-2 stay, so the output carries on into the same log.
        for (int fd = 3, n = (int)sysconf(_SC_OPEN_MAX); fd < n && fd < 65536; fd++)
        {
            fcntl(fd, F_SETFD, FD_CLOEXEC);
        }
        execv(szPath, argv);
    }
    fprintf(stderr, "restart: could not start the game again\n");
    return 0;
#endif
}
