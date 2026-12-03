// SPDX-License-Identifier: GPL-3.0-or-later
// NSD3Recomp.exe: the one program the Windows release ships (tools/release/make_release.py).
//
//   NSD3Recomp.exe --prepare --game=<PS4 game folder> [--update=<folder>] [--data=<folder>]
//   NSD3Recomp.exe --prepare --game=<extracted Switch game: exefs and romfs, or a .nup> [--data=<folder>]
//       builds the game from the player's copy: runs tools/release.py with the release's
//       Python, passing its output through, and exits with its exit code.
//   NSD3Recomp.exe [--data=<folder>] [arguments for the game]
//       starts the built game, <data>/build/d3.exe, with its folders (and shader cache) set from <data>, its
//       output in <data>/logs/d3.log (the three before kept as d3-1.log to d3-3.log), and
//       exits with its exit code. --game= and --update= are taken and not passed on, as
//       NSD3Recomp.sh does: RecompLauncher passes them so it knows the game reads the
//       player's copy in place, and asks for it again if it has moved. Under it, they are
//       what the game folder's list of the archives' paths is written from (ListCopy).
//
// <data> is --data, else RECOMPLAUNCHER_DATA (RecompLauncher's {data}), else recompdata
// beside this program. It is a window program, so playing opens no console. Run from a
// console, the setup step writes to it.
//
// Built with llvm-mingw: clang -O2 -municode -mwindows launcher.c -o NSD3Recomp.exe
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

#define LONG_PATH 4096

static wchar_t g_here[LONG_PATH];     // this program's folder
static wchar_t g_data[LONG_PATH];

static void Message(const wchar_t * text)
{
    MessageBoxW(NULL, text, L"Diablo III (NSD3Recomp)", MB_OK | MB_ICONINFORMATION);
}

static int StartsWith(const wchar_t * s, const wchar_t * prefix)
{
    return wcsncmp(s, prefix, wcslen(prefix)) == 0;
}

// Appends one argument to a command line, quoted the way CommandLineToArgvW reads it.
static void AppendArg(wchar_t * line, size_t size, const wchar_t * arg)
{
    size_t n = wcslen(line);
    if (n && n + 1 < size)
    {
        line[n++] = L' ';
    }
    if (*arg && !wcspbrk(arg, L" \t\"") && n + wcslen(arg) < size)
    {
        wcscpy(line + n, arg);
        return;
    }
    if (n + 1 < size)
    {
        line[n++] = L'"';
    }
    for (const wchar_t * p = arg;; p++)
    {
        size_t slashes = 0;
        while (*p == L'\\')
        {
            p++;
            slashes++;
        }
        size_t copies = !*p ? slashes * 2 : *p == L'"' ? slashes * 2 + 1 : slashes;
        for (size_t i = 0; i < copies && n + 1 < size; i++)
        {
            line[n++] = L'\\';
        }
        if (!*p)
        {
            break;
        }
        if (n + 1 < size)
        {
            line[n++] = *p;
        }
    }
    if (n + 1 < size)
    {
        line[n++] = L'"';
    }
    line[n] = 0;
}

static DWORD Run(const wchar_t * program, wchar_t * line, const wchar_t * cwd, HANDLE out, HANDLE err)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    DWORD flags = CREATE_UNICODE_ENVIRONMENT;
    if (out || err)
    {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = out;
        si.hStdError = err;
    }
    // No console window for a console program (Python) when this one has none to share.
    if (!GetConsoleWindow())
    {
        flags |= CREATE_NO_WINDOW;
    }
    if (!CreateProcessW(program, line, NULL, NULL, TRUE, flags, NULL, cwd, &si, &pi))
    {
        return (DWORD)-1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

static int Prepare(int argc, wchar_t ** argv)
{
    // Started by a launcher: its pipes are inherited. Started from a console: write there.
    // Started any other way (a double-click, a shortcut): a console window of its own, kept
    // open at the end until Enter is pressed, so the setup can be followed.
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    int ownConsole = 0;
    if (!out || out == INVALID_HANDLE_VALUE)
    {
        int attached = AttachConsole(ATTACH_PARENT_PROCESS);
        if (!attached && AllocConsole())
        {
            attached = ownConsole = 1;
            SetConsoleTitleW(L"Diablo III (NSD3Recomp) setup");
        }
        if (attached)
        {
            out = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, 0, NULL);
            SetHandleInformation(out, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        }
    }
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (!err || err == INVALID_HANDLE_VALUE)
    {
        err = out;
    }
    static wchar_t python[LONG_PATH], script[LONG_PATH], line[32768];
    _snwprintf(python, LONG_PATH, L"%ls\\toolchain\\python\\python.exe", g_here);
    _snwprintf(script, LONG_PATH, L"%ls\\src\\recomp\\tools\\release.py", g_here);
    line[0] = 0;
    AppendArg(line, 32768, python);
    AppendArg(line, 32768, L"-u");
    AppendArg(line, 32768, script);
    int hasData = 0;
    for (int i = 1; i < argc; i++)
    {
        AppendArg(line, 32768, argv[i]);
        hasData |= StartsWith(argv[i], L"--data=");
    }
    if (!hasData)
    {
        static wchar_t data[LONG_PATH + 8];
        _snwprintf(data, LONG_PATH + 8, L"--data=%ls", g_data);
        AppendArg(line, 32768, data);
    }
    if (GetFileAttributesW(python) == INVALID_FILE_ATTRIBUTES)
    {
        const char * text = "This release's Python is missing (toolchain\\python): download the release again.\n";
        DWORD written;
        if (out && out != INVALID_HANDLE_VALUE)
        {
            WriteFile(out, text, (DWORD)strlen(text), &written, NULL);
        }
        return 1;
    }
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONDONTWRITEBYTECODE", L"1");
    DWORD code = Run(python, line, g_here, out, err);
    if (ownConsole)
    {
        const char * text = code == 0 ? "\nDone. Press Enter to close this window.\n"
                                      : "\nThe setup stopped (the lines above say why). Press Enter to close this window.\n";
        DWORD written;
        WriteFile(out, text, (DWORD)strlen(text), &written, NULL);
        HANDLE in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                OPEN_EXISTING, 0, NULL);
        char c;
        DWORD got;
        if (in != INVALID_HANDLE_VALUE)
        {
            FlushConsoleInputBuffer(in);
            ReadFile(in, &c, 1, &got, NULL);
            CloseHandle(in);
        }
    }
    return code == (DWORD)-1 ? 1 : (int)code;
}

// Sets a variable only when the player has not set it.
static void Default(const wchar_t * name, const wchar_t * sub)
{
    if (GetEnvironmentVariableW(name, NULL, 0))
    {
        return;
    }
    wchar_t value[LONG_PATH];
    _snwprintf(value, LONG_PATH, L"%ls\\%ls", g_data, sub);
    SetEnvironmentVariableW(name, value);
}

// Under RecompLauncher (RECOMPLAUNCHER_DATA set), before each start: the game folder's list of
// the archives' paths, written again from the copy the launcher passes (--game=, --update=) by
// tools/ps4/ps4game.py --list, as the setup step wrote it. A copy the player moved and picked
// again is then read from its new place, and the game's folder holds no links to copy when it
// moves. Its output goes to the game's log.
static void ListCopy(int argc, wchar_t ** argv, HANDLE out)
{
    const wchar_t * game = NULL;
    const wchar_t * update = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (StartsWith(argv[i], L"--game="))
        {
            game = argv[i] + 7;
        }
        else if (StartsWith(argv[i], L"--update="))
        {
            update = argv[i] + 9;
        }
    }
    static wchar_t python[LONG_PATH], script[LONG_PATH], folder[LONG_PATH], line[32768];
    if (!GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", NULL, 0) || !game || !*game
        || !GetEnvironmentVariableW(L"D3_GAME_DIR", folder, LONG_PATH))
    {
        return;
    }
    _snwprintf(python, LONG_PATH, L"%ls\\toolchain\\python\\python.exe", g_here);
    _snwprintf(script, LONG_PATH, L"%ls\\src\\recomp\\tools\\ps4\\ps4game.py", g_here);
    line[0] = 0;
    AppendArg(line, 32768, python);
    AppendArg(line, 32768, script);
    AppendArg(line, 32768, L"--list");
    AppendArg(line, 32768, L"--ps4");
    AppendArg(line, 32768, game);
    if (update && *update)
    {
        AppendArg(line, 32768, L"--ps4");
        AppendArg(line, 32768, update);
    }
    AppendArg(line, 32768, L"--out");
    AppendArg(line, 32768, folder);
    // The list in UTF-8, as the setup step writes it.
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONDONTWRITEBYTECODE", L"1");
    Run(python, line, g_here, out, out);
}

// A Switch build (<data>\build\switch.txt, written by the setup step), before each start: the
// shaders the game met last time are translated (tools/release.py --shaders), so they draw.
static void TranslateShaders(HANDLE out)
{
    static wchar_t mark[LONG_PATH], python[LONG_PATH], script[LONG_PATH], data[LONG_PATH + 8], line[32768];
    _snwprintf(mark, LONG_PATH, L"%ls\\build\\switch.txt", g_data);
    _snwprintf(python, LONG_PATH, L"%ls\\toolchain\\python\\python.exe", g_here);
    if (GetFileAttributesW(mark) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(python) == INVALID_FILE_ATTRIBUTES)
    {
        return;
    }
    _snwprintf(script, LONG_PATH, L"%ls\\src\\recomp\\tools\\release.py", g_here);
    _snwprintf(data, LONG_PATH + 8, L"--data=%ls", g_data);
    line[0] = 0;
    AppendArg(line, 32768, python);
    AppendArg(line, 32768, script);
    AppendArg(line, 32768, L"--shaders");
    AppendArg(line, 32768, data);
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONDONTWRITEBYTECODE", L"1");
    Run(python, line, g_here, out, out);
}

static int Play(int argc, wchar_t ** argv)
{
    static wchar_t exe[LONG_PATH], logs[LONG_PATH], log[LONG_PATH], older[LONG_PATH], newer[LONG_PATH], line[32768];
    _snwprintf(exe, LONG_PATH, L"%ls\\build\\d3.exe", g_data);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES)
    {
        wchar_t text[LONG_PATH + 512];
        _snwprintf(text, LONG_PATH + 512,
                   L"The game is not built yet (no %ls).\n\n"
                   L"Set it up from RecompLauncher with your PS4 or Switch copy, or run:\n"
                   L"NSD3Recomp.exe --prepare --game=<your PS4 game folder> --update=<its update folder>\n"
                   L"NSD3Recomp.exe --prepare --game=<your extracted Switch game, or its .nup>\n\n"
                   L"The README says more.", exe);
        Message(text);
        return 1;
    }
    Default(L"D3_GAME_DIR", L"work\\game");
    Default(L"D3_SAVE_DIR", L"saves");
    Default(L"D3_SNO_DIR", L"pack");
    // A Switch build has no PS4 shaders: without the folder, the game uses the Switch's own.
    static wchar_t ps4Shaders[LONG_PATH];
    _snwprintf(ps4Shaders, LONG_PATH, L"%ls\\work\\shaders", g_data);
    if (GetFileAttributesW(ps4Shaders) != INVALID_FILE_ATTRIBUTES)
    {
        Default(L"D3_PS4_SHADERS", L"work\\shaders");
    }
    Default(L"D3_SHADER_CACHE", L"cache\\shaders");

    // The last four runs' output.
    _snwprintf(logs, LONG_PATH, L"%ls\\logs", g_data);
    CreateDirectoryW(logs, NULL);
    for (int i = 3; i >= 1; i--)
    {
        _snwprintf(newer, LONG_PATH, i == 1 ? L"%ls\\d3.log" : L"%ls\\d3-%d.log", logs, i - 1);
        _snwprintf(older, LONG_PATH, L"%ls\\d3-%d.log", logs, i);
        MoveFileExW(newer, older, MOVEFILE_REPLACE_EXISTING);
    }
    _snwprintf(log, LONG_PATH, L"%ls\\d3.log", logs);
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE out = CreateFileW(log, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, NULL);
    ListCopy(argc, argv, out == INVALID_HANDLE_VALUE ? NULL : out);
    TranslateShaders(out == INVALID_HANDLE_VALUE ? NULL : out);

    line[0] = 0;
    AppendArg(line, 32768, exe);
    for (int i = 1; i < argc; i++)
    {
        if (!StartsWith(argv[i], L"--data=") && !StartsWith(argv[i], L"--game=") && !StartsWith(argv[i], L"--update="))
        {
            AppendArg(line, 32768, argv[i]);
        }
    }
    // The game's "Restart now" (src/host/restart.cpp) ends with this code once it has saved;
    // it is started again, into the same log.
    SetEnvironmentVariableW(L"NSD3RECOMP_RESTART_CODE", L"75");
    DWORD code;
    while ((code = Run(exe, line, g_data, out == INVALID_HANDLE_VALUE ? NULL : out,
                       out == INVALID_HANDLE_VALUE ? NULL : out)) == 75)
    {
    }
    if (out != INVALID_HANDLE_VALUE)
    {
        CloseHandle(out);
    }
    if (code == (DWORD)-1)
    {
        Message(L"The game could not be started.");
        return 1;
    }
    return (int)code;
}

int wmain(int argc, wchar_t ** argv)
{
    GetModuleFileNameW(NULL, g_here, LONG_PATH);
    wchar_t * slash = wcsrchr(g_here, L'\\');
    if (slash)
    {
        *slash = 0;
    }
    int prepare = 0;
    g_data[0] = 0;
    for (int i = 1; i < argc; i++)
    {
        if (wcscmp(argv[i], L"--prepare") == 0)
        {
            prepare = 1;
        }
        else if (StartsWith(argv[i], L"--data="))
        {
            wcsncpy(g_data, argv[i] + 7, LONG_PATH - 1);
        }
    }
    if (!g_data[0] && !GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", g_data, LONG_PATH))
    {
        _snwprintf(g_data, LONG_PATH, L"%ls\\recompdata", g_here);
    }
    return prepare ? Prepare(argc, argv) : Play(argc, argv);
}

// -mwindows with -municode wants wWinMain; hand over to wmain with the parsed arguments.
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show)
{
    (void)instance;
    (void)previous;
    (void)command;
    (void)show;
    int argc = 0;
    wchar_t ** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    return wmain(argc, argv);
}
