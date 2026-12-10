// nn::oe: how the console is being used (docked or handheld, focus, exit requests).
// The port presents itself as a docked console that always has focus.
#include <unistd.h>
#include "host/startup.h"
#include "host/window.h"
#include "nn/hid/hid_host.h"
#include "nn/nn_types.h"

#include <pthread.h>
#if defined(_WIN32)
#include <windows.h>
#elif !defined(__APPLE__)
#include <sys/syscall.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>


#ifdef _WIN32
// Set during static initialisation, which runs on the main thread.
static const DWORD g_mainThreadId = GetCurrentThreadId();
#endif
#ifdef __ANDROID__
// On Android the game runs on SDL's thread, not the process's first (Java's UI thread):
// src/host/android.cpp records it as SDL_main starts.
extern "C" long d3_android_main_thread;
#endif

// Whether the caller is the process's first thread (window and input live there).
static bool d3_is_main_thread()
{
#if defined(__APPLE__)
    return pthread_main_np() != 0;
#elif defined(_WIN32)
    return GetCurrentThreadId() == g_mainThreadId;
#elif defined(__ANDROID__)
    return syscall(SYS_gettid) == d3_android_main_thread;
#else
    return syscall(SYS_gettid) == getpid();
#endif
}

namespace nn { namespace settings {

enum Language {
    Language_Japanese, Language_AmericanEnglish, Language_French, Language_German, Language_Italian,
    Language_Spanish, Language_Chinese, Language_Korean, Language_Dutch, Language_Portuguese,
    Language_Russian, Language_Taiwanese, Language_BritishEnglish, Language_CanadianFrench,
    Language_LatinAmericanSpanish, Language_SimplifiedChinese, Language_TraditionalChinese,
    Language_Count
};

struct LanguageCode {
    char string[8];
    static LanguageCode Make(Language language);
};

static const char * const kCodes[Language_Count] = {
    "ja", "en-US", "fr", "de", "it", "es", "zh-CN", "ko", "nl", "pt", "ru", "zh-TW", "en-GB", "fr-CA", "es-419",
    "zh-Hans", "zh-Hant"};

LanguageCode LanguageCode::Make(Language language)
{
    LanguageCode code;
    memset(&code, 0, sizeof(code));
    if (language >= 0 && language < Language_Count)
    {
        strncpy(code.string, kCodes[language], sizeof(code.string) - 1);
    }
    return code;
}

bool operator==(const LanguageCode & left, const LanguageCode & right)
{
    return strncmp(left.string, right.string, sizeof(left.string)) == 0;
}

// Newer SDKs (Diablo III 2.7.7) compare a code with a language directly.
bool operator==(const LanguageCode & left, const Language & right)
{
    return left == LanguageCode::Make(right);
}

}}  // namespace nn::settings

// The main menu's Exit Game entry (D3_MOD_EXIT_GAME, DecompSources.cmake) asks to leave
// the same way closing the window does: the game is sent the exit request below.
static volatile bool g_exitWanted;
extern "C" void D3ModRequestExit()
{
    g_exitWanted = true;
}

// Once the exit request has been sent, the controllers read as idle (nn/hid/hid.cpp) and
// the mouse is ignored (src/mods/mouse.cpp), so the menus stop moving while the game
// saves.
static std::atomic<bool> g_exitSent;
extern "C" int d3_exiting(void)
{
    return g_exitSent.load(std::memory_order_relaxed) ? 1 : 0;
}
bool D3ModExiting()  // for the patched InputNX64.cpp, which declares it in a function
{
    return d3_exiting() != 0;
}

// The game brackets each save, and its save-on-quit, with Enter/LeaveExitRequestHandling-
// Section; on a Switch the system waits for the last Leave before closing the program.
// The same is done here: the process ends as soon as no section is open after the game has
// handled the exit request, or after kExitTimeout if a save never finishes.
static std::atomic<int> g_exitSections;
static std::atomic<bool> g_exitHandled;
static const std::chrono::seconds kExitTimeout(10);

extern "C" int d3_restart_exit_code(void);
extern "C" void d3_frame_log_end(void);

// Work to do as the game closes. The game closes with _exit (below), which skips atexit handlers,
// so code that must save something at the end (the Vulkan pipeline list, the sound statistics)
// registers here too. Handlers also registered with atexit must cope with running twice.
static std::mutex g_quitLock;
static void (*g_quitHandlers[8])(void);
static int g_quitCount;
extern "C" void d3_at_quit(void (*handler)(void))
{
    std::lock_guard<std::mutex> lock(g_quitLock);
    if (g_quitCount < 8)
    {
        g_quitHandlers[g_quitCount++] = handler;
    }
}

static void sRunQuitHandlers()
{
    std::lock_guard<std::mutex> lock(g_quitLock);
    while (g_quitCount > 0)
    {
        g_quitHandlers[--g_quitCount]();
    }
}

static void sExitWhenSaved()
{
    const auto start = std::chrono::steady_clock::now();
    while (!(g_exitHandled.load() && g_exitSections.load() <= 0))
    {
        if (std::chrono::steady_clock::now() - start >= kExitTimeout)
        {
            fprintf(stderr, "exit: a save was still open after %d s; closing anyway\n",
                    static_cast<int>(kExitTimeout.count()));
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    sRunQuitHandlers();     // d3_at_quit above
    d3_frame_log_end();     // the frame-pacing log's summary, when it is on (src/host/frame_log.cpp)
    fprintf(stderr, "exit: closing after %d ms\n", static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
    fflush(nullptr);
    _exit(d3_restart_exit_code());  // src/host/restart.cpp: starts the game again when asked
}

namespace nn { namespace oe {

enum OperationMode { OperationMode_Handheld = 0, OperationMode_Console = 1 };
enum PerformanceMode { PerformanceMode_Invalid = -1, PerformanceMode_Normal = 0, PerformanceMode_Boost = 1 };
enum FocusState { FocusState_InFocus = 1, FocusState_OutOfFocus = 2, FocusState_Background = 3 };
enum CpuBoostMode { CpuBoostMode_Normal = 0, CpuBoostMode_FastLoad = 1 };

// 2.7.7 raises the CPU clock during loads. A desktop has nothing to switch.
void SetCpuBoostMode(CpuBoostMode) {}

enum FocusHandlingMode { FocusHandlingMode_Suspend, FocusHandlingMode_Notify, FocusHandlingMode_SuspendAndNotify, FocusHandlingMode_InFocusOnly };

OperationMode GetOperationMode()
{
    return OperationMode_Console;
}

PerformanceMode GetPerformanceMode()
{
    return PerformanceMode_Boost;
}

void SetPerformanceConfiguration(PerformanceMode, int)
{
}

FocusState GetCurrentFocusState()
{
    return FocusState_InFocus;
}

extern "C" bool d3_game_has_file(const char * relative);   // src/nn/fs/fs.cpp

// The language the game should use. Set D3_LANGUAGE to one of the Switch's codes
// (en-US, fr, de, ja ...); otherwise American English, or the language of a copy with no
// American English archives: British English for the European PS4 release (CUSA00433 has
// enGB_*.cpk and no enUS_*.cpk), Brazilian Portuguese for a Brazilian one (CUSA00243) with no
// English archives ("pt" is the game's ptBR), Russian for the Polish and Russian one (CUSA00434,
// only plPL and ruRU; the Switch has no Polish system language). The game opens the archives of the language it runs
// in, and tools/ps4/ps4pack.py (GAME_LOCALES) picks the same one.
settings::LanguageCode GetDesiredLanguage()
{
    static const settings::Language fallback = [] {
        if (d3_game_has_file("romfs/CPKs/enUS_Common.cpk"))
        {
            return settings::Language_AmericanEnglish;
        }
        if (d3_game_has_file("romfs/CPKs/enGB_Common.cpk"))
        {
            return settings::Language_BritishEnglish;
        }
        if (d3_game_has_file("romfs/CPKs/ptBR_Common.cpk"))
        {
            return settings::Language_Portuguese;
        }
        if (d3_game_has_file("romfs/CPKs/ruRU_Common.cpk"))
        {
            return settings::Language_Russian;
        }
        return settings::Language_AmericanEnglish;
    }();
    const char * wanted = getenv("D3_LANGUAGE");
    for (int i = 0; wanted && i < settings::Language_Count; i++)
    {
        if (strcmp(wanted, settings::kCodes[i]) == 0)
        {
            return settings::LanguageCode::Make(static_cast<settings::Language>(i));
        }
    }
    // Said once, and only when D3_LANGUAGE didn't choose another.
    static const bool said = [] {
        if (fallback == settings::Language_BritishEnglish)
        {
            fprintf(stderr, "language: en-GB (the copy has no enUS archives)\n");
        }
        else if (fallback == settings::Language_Portuguese)
        {
            fprintf(stderr, "language: pt (ptBR; the copy has no English archives)\n");
        }
        else if (fallback == settings::Language_Russian)
        {
            fprintf(stderr, "language: ru (ruRU; the copy has no English or Brazilian Portuguese archives)\n");
        }
        return true;
    }();
    (void)said;
    return settings::LanguageCode::Make(fallback);
}

// The game asks for system messages once per frame from its main loop, which makes
// this the place where the host's window and input are serviced. The only message
// delivered so far is the exit request, sent once when the window is closed or the main
// menu's Exit Game is chosen.
bool TryPopNotificationMessage(unsigned int * message)
{
    if (!d3_is_main_thread())
    {
        return false;
    }
    int quit = d3_window_pump() || g_exitWanted;
    d3_startup_pumped();
    d3_hid_poll();
    if (g_exitSent.load())
    {
        // The game asks again only after it has handled the exit request (saved, or found
        // nothing to save; ShellNX64.cpp's ShellEventLoop).
        g_exitHandled = true;
        return false;
    }
    if (quit)
    {
        g_exitSent = true;
        std::thread(sExitWhenSaved).detach();
        *message = 4;       // MessageExitRequest
        return true;
    }
    return false;
}

void FinishStartupLogo() {}
void SetFocusHandlingMode(FocusHandlingMode) {}
void SetResumeNotificationEnabled(bool) {}
void SetOperationModeChangedNotificationEnabled(bool) {}
void SetPerformanceModeChangedNotificationEnabled(bool) {}
void EnterExitRequestHandlingSection()
{
    g_exitSections.fetch_add(1);
}

void LeaveExitRequestHandlingSection()
{
    g_exitSections.fetch_sub(1);
}

}}  // namespace nn::oe
