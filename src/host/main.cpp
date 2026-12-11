// Host entry point: checks that the game's data is present, then runs the game's
// own startup exactly as the Switch's runtime would.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include "startup.h"
#ifdef D3_DEDICATED_PROBE
#include "dedicated_probe.h"
#endif
#ifdef __ANDROID__
// SDL's Java activity loads libmain.so and calls SDL_main, which this makes of main.
#include <SDL_main.h>
extern "C" int d3_android_prepare(void);   // src/host/android.cpp
#endif
#ifdef D3_IOS
// SDL's UIKit start-up (SDL2main) runs the app and calls SDL_main, which this makes of main.
#include <SDL_main.h>
extern "C" int d3_ios_prepare(void);       // src/host/ios.mm
#endif
#ifdef D3_NO_SWITCH
#include <fstream>
#include <string>
#endif
#ifdef D3_HEADLESS_HOST
#include <fcntl.h>
#include <string>
#include <thread>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#endif

namespace fs = std::filesystem;

#ifdef D3_WITH_GAME
extern "C" void d3_mod_override(const char * name, const char * value);  // src/host/mod_settings.cpp

// --set name=value (or --set=name=value), any number of times: a mods.txt setting for this
// run only, over the file's and never saved, as in
//   NSD3Recomp.exe --set fps_cap=120 --set render_size=2560x1440
// The names are mods.txt's (docs/MODS.md). Taken out of the arguments the game sees.
static int take_settings(int argc, char ** argv)
{
    int out = argc > 0 ? 1 : 0;
    for (int i = 1; i < argc; i++)
    {
        const char * setting = nullptr;
        if (std::strcmp(argv[i], "--set") == 0 && i + 1 < argc)
            setting = argv[++i];
        else if (std::strncmp(argv[i], "--set=", 6) == 0)
            setting = argv[i] + 6;
        if (!setting)
        {
            argv[out++] = argv[i];
            continue;
        }
        const char * equals = std::strchr(setting, '=');
        if (!equals || equals == setting)
        {
            std::fprintf(stderr, "--set %s: expected name=value; ignored\n", setting);
            continue;
        }
        const std::string name(setting, equals);
        d3_mod_override(name.c_str(), equals + 1);
    }
    if (out < argc)
        argv[out] = nullptr;
    return out;
}
#endif

#ifdef D3_WITH_GAME
extern "C" void nninitStartup();    // the game's early setup (MainNX64.cpp)
extern "C" void nnMain();           // the game's main
void d3_set_host_args(int argc, char ** argv);
#endif

#ifdef D3_NO_SWITCH
#ifndef D3_DEFAULT_SNO_DIR
#define D3_DEFAULT_SNO_DIR ""
#endif

static bool prepare_desktop_pack()
{
    const char * requested = std::getenv("D3_SNO_DIR");
    const bool explicit_pack = requested && *requested;
    const char * save = std::getenv("D3_SAVE_DIR");
    const fs::path pack = explicit_pack ? fs::path(requested)
        : *D3_DEFAULT_SNO_DIR ? fs::path(D3_DEFAULT_SNO_DIR)
        : fs::path(save ? save : D3_DEFAULT_SAVE_DIR) / "loose";
    std::error_code ec;
    if (!explicit_pack && !*D3_DEFAULT_SNO_DIR && !fs::exists(pack, ec))
        return !ec;

    // An environment override, or a pack changed after configure, cannot
    // bypass the same provenance check made by CMake.
    std::ifstream manifest(pack / "ps4pack.txt", std::ios::binary);
    for (std::string line; std::getline(manifest, line); )
    {
        if (!manifest.eof() && !line.empty() && line.back() == '\r')
            line.pop_back();
        if (line != "#pack\tno-switch")
            continue;
        if (!explicit_pack && *D3_DEFAULT_SNO_DIR)
        {
#ifdef _WIN32
            return _putenv_s("D3_SNO_DIR", D3_DEFAULT_SNO_DIR) == 0;
#else
            return setenv("D3_SNO_DIR", D3_DEFAULT_SNO_DIR, 1) == 0;
#endif
        }
        return true;
    }
    std::fprintf(stderr, "Desktop v1 requires a PS4 pack marked '#pack<TAB>no-switch': %s\n",
                 pack.string().c_str());
    return false;
}

#ifdef D3_CONSOLE_FORMATS
// Built with the console's own save format (from the copy's eboot.bin, see
// NSDiablo3Decomp tools/desktop_console_formats.py). Saves made by a desktop v1 build are
// upgraded once (src/desktop/save_upgrade.cpp), keeping a copy in desktop-v1-backup.
int d3_upgrade_desktop_saves(const fs::path & save, std::string & error);
static const char kDesktopSaveSignature[] = "NSD3Recomp Desktop Save v2";
#else
static const char kDesktopSaveSignature[] = "NSD3Recomp Desktop Save v1";
#endif

// A deliberate format boundary: never initialize a desktop save folder against an existing
// console/Recomp save tree. Empty directories (but for the settings files) become desktop
// saves on first use. The marker names the format: v1 is desktop v1's renumbered schemas,
// v2 the console's own format.
static bool prepare_desktop_save()
{
    const char * setting = std::getenv("D3_SAVE_DIR");
    const fs::path save = setting ? setting : D3_DEFAULT_SAVE_DIR;
    const fs::path mark = save / ".desktop-save-v1";
    std::error_code ec;
    if (save.empty())
        return false;
    if (fs::exists(mark, ec))
    {
        std::string signature;
        {
            std::ifstream file(mark);
            std::getline(file, signature);
        }
        if (signature == kDesktopSaveSignature)
            return true;
#ifdef D3_CONSOLE_FORMATS
        if (signature == "NSD3Recomp Desktop Save v1")
        {
            std::string error;
            const int count = d3_upgrade_desktop_saves(save, error);
            if (count < 0)
            {
                std::fprintf(stderr, "Could not upgrade the saves to the console's format: %s\n"
                             "Nothing was lost: the old saves are in %s.\n", error.c_str(),
                             (save / "desktop-v1-backup").string().c_str());
                return false;
            }
            std::ofstream file(mark, std::ios::trunc);
            file << kDesktopSaveSignature << "\n";
            file.close();
            // stderr: unbuffered, so the line reaches the log although the game ends with _exit().
            std::fprintf(stderr, "saves: upgraded %d save files to the console's format (old copies in %s)\n",
                         count, (save / "desktop-v1-backup").string().c_str());
            return static_cast<bool>(file);
        }
#else
        if (signature == "NSD3Recomp Desktop Save v2")
            std::fputs("These saves are in the console's format, which this build was not made with: "
                       "run setup again with the 2.7.7 update's eboot.bin.\n", stderr);
#endif
        return false;
    }
    if (ec || (!fs::create_directories(save, ec) && ec))
        return false;
    // Holding only the host's own settings counts as empty: RecompLauncher writes mods.txt
    // there when a player changes a setting before the game's first start, and the mods'
    // safe start keeps mods-starting.txt, mods-lastgood.txt and mods-failed.txt beside it
    // (src/host/mod_settings.cpp; a write cut short leaves a .tmp). A test launch (the Asset
    // Studio's) may also have put its zones (zones/) and cheat commands (cheats/) there.
    for (fs::directory_iterator it(save, ec), end; !ec && it != end; it.increment(ec))
    {
        std::string name = it->path().filename().string();
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0)
            name.resize(name.size() - 4);
        const bool mods = name == "mods.txt" || name == "mods-starting.txt" || name == "mods-lastgood.txt" ||
                          name == "mods-failed.txt";
        const bool tools = (name == "zones" || name == "cheats") && it->is_directory(ec);
        if (!mods && !tools && name != "window.txt" && name != "controller.txt")
            return false;
    }
    if (ec)
        return false;
    std::ofstream file(mark);
    file << kDesktopSaveSignature << "\n";
    file.close();
    return static_cast<bool>(file);
}
#endif

#ifdef D3_HEADLESS_HOST
// setenv for every system: Windows has _putenv_s. With overwrite 0, a value already set wins.
static void sSetEnv(const char * name, const char * value, bool overwrite)
{
    if (!overwrite && std::getenv(name))
        return;
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

// D3_SERVER_LOG=<file> (Host Server sets it): everything the server prints goes to that file,
// and only the lines its owner needs (ldn:, server:, online:) to the console. Done here, with a
// pipe, so that Host Server needs nothing running beside the server to show them.
static void sServerLog()
{
    const char * path = std::getenv("D3_SERVER_LOG");
    if (!path || !*path)
        return;
    FILE * file = std::fopen(path, "ab");
    if (!file)
        return;
    int pipeEnds[2];
#ifdef _WIN32
    if (_pipe(pipeEnds, 1 << 16, _O_BINARY) != 0)
#else
    if (pipe(pipeEnds) != 0)
#endif
    {
        std::fclose(file);
        return;
    }
    std::fflush(stdout);
    std::fflush(stderr);
    const int console = dup(fileno(stderr));
    dup2(pipeEnds[1], fileno(stderr));
    dup2(pipeEnds[1], fileno(stdout));
    close(pipeEnds[1]);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    const int input = pipeEnds[0];
    std::thread([input, console, file]() {
        std::string line;
        char buffer[4096];
        for (;;)
        {
            const int n = static_cast<int>(read(input, buffer, sizeof(buffer)));
            if (n <= 0)
                break;
            std::fwrite(buffer, 1, static_cast<size_t>(n), file);
            std::fflush(file);
            for (int i = 0; i < n; i++)
            {
                line += buffer[i];
                if (buffer[i] != '\n')
                    continue;
                if (line.compare(0, 4, "ldn:") == 0 || line.compare(0, 7, "server:") == 0 ||
                    line.compare(0, 7, "online:") == 0)
                {
                    if (write(console, line.data(), static_cast<unsigned>(line.size())) < 0)
                    {
                    }
                }
                line.clear();
            }
        }
    }).detach();
}
#endif

int main(int argc, char ** argv)
{
#ifdef __ANDROID__
    // Settings from d3.cfg, folders and the log, before anything reads them; false when the
    // game's files are not on the device yet (the player has been told).
    if (!d3_android_prepare())
        return 0;
#endif
#ifdef D3_IOS
    // The same from the app's Documents folder (src/host/ios.mm).
    if (!d3_ios_prepare())
        return 0;
#endif
#ifdef D3_RECOMP_VERSION
    // Which source this program was built from (CMakeLists.txt: a release's release.txt, else
    // the checkouts' commits), so a log shows what ran (issue #32).
    std::fprintf(stderr, "version: %s\n", D3_RECOMP_VERSION);
#endif
#ifdef D3_WITH_GAME
    argc = take_settings(argc, argv);
#endif
#ifdef D3_DEDICATED_PROBE
    if (!d3_probe_prepare(argc, argv))
        return 2;
    argc = 1; // The probe switch belongs to the host, not the console command line.
#endif
#ifdef D3_HEADLESS_HOST
    // A LAN host with nobody at it: no window, no sound device. The game's start screen and
    // main menu are patched to sign in, pick Local Communication and enter the game.
    sSetEnv("D3_HEADLESS", "1", true);
    sSetEnv("SDL_AUDIODRIVER", "dummy", false);
    // SDL turns SIGINT and SIGTERM into a quit event, which only the window's event loop
    // reads; with no window the server would ignore Ctrl-C and kill. Let them stop it.
    sSetEnv("SDL_NO_SIGNAL_HANDLERS", "1", true);
    sServerLog();
    std::fputs("server: headless LAN host; nothing is drawn and no sound plays\n", stderr);
#endif
#if defined(D3_WITH_GAME) && !defined(D3_HEADLESS_HOST)
    // (A server has no window and never shows a frame: the watchdog would report it as still
    // starting for as long as it runs.)
    d3_startup_begin();
#endif
    fs::path game = D3_DEFAULT_GAME_DIR;
    if (const char * env = std::getenv("D3_GAME_DIR"))
    {
        game = env;
    }

    const fs::path romfs = game / "romfs";
    std::error_code ec;
#ifdef D3_NO_SWITCH
    if (fs::exists(game / "exefs/main", ec) || fs::exists(romfs / "DiabloIIINX64r.nss", ec))
    {
        std::fputs("Desktop v1 needs a PS4-derived runtime asset tree, not a Switch game root.\n", stderr);
        return 1;
    }
#endif
    if (!fs::is_directory(romfs, ec) || fs::is_empty(romfs, ec))
    {
        std::fprintf(stderr,
                     "No game data at %s\n"
#ifdef D3_NO_SWITCH
                     "Use an isolated PS4-derived runtime asset tree, or set D3_GAME_DIR.\n"
#else
                     "Put your own Diablo III 2.7.7 (Switch) files there, or set D3_GAME_DIR.\n"
#endif
                     "See README.md.\n",
                     romfs.string().c_str());
        return 1;
    }

#ifdef D3_NO_SWITCH
    if (!prepare_desktop_pack())
        return 1;
    if (!prepare_desktop_save())
    {
        std::fputs("Desktop v1 will not open an existing unmarked save directory. Set D3_SAVE_DIR to a fresh folder.\n", stderr);
        return 1;
    }
#endif
#ifdef D3_WITH_GAME
    // Arguments are passed through to the game, as the Switch's host tools do.
    d3_set_host_args(argc, argv);
    d3_startup_mark("the game's early setup");
    nninitStartup();
    d3_startup_mark("the game's main");
    nnMain();
#ifdef D3_DEDICATED_PROBE
    return d3_probe_poll() == 0 ? 0 : 1;
#else
    return 0;
#endif
#else
    (void)argc;
    (void)argv;
    std::printf("Game data: %s\n", romfs.string().c_str());
    std::printf("This build has no game code (no dump was present when it was configured).\n");
    return 0;
#endif
}
