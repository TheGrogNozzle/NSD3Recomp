// The mods' settings (src/compat/d3_mod_settings.h): <save>/mods.txt over the build's values.
//
// The settings are kept as one immutable table at a time. Whoever reads a setting more
// than a second after the last check looks at the file's time; when it has changed, a new
// table is read and swapped in. Old tables are kept, never freed: changes are rare (a few
// per menu visit), and so a caller's text stays valid with no locking on the read side.
//
// Nothing here uses the game's heap (its operator new and malloc): the game's allocator reads
// mod settings while it sets itself up (D3ModGraphicsBudget), so a first read that allocated
// from it, under g_mutex, would wait on g_mutex forever. Everything is on the host's heap.
#include "../compat/d3_mod_settings.h"
#include "../compat/d3_host_malloc.h"
#include "season_rotation.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#elif defined(__APPLE__)
#include <crt_externs.h>
#endif

#include <atomic>
#include <mutex>
#include <new>
#include <string>
#include <utility>
#include <vector>

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp

namespace {

template <class T>
struct HostAllocator {
    using value_type = T;
    HostAllocator() = default;
    template <class U>
    HostAllocator(const HostAllocator<U> &) {}
    T * allocate(size_t n)
    {
        void * p = d3_host_malloc(n * sizeof(T));
        if (!p)
        {
            abort();
        }
        return static_cast<T *>(p);
    }
    void deallocate(T * p, size_t) { d3_host_free(p); }
    template <class U>
    bool operator==(const HostAllocator<U> &) const { return true; }
    template <class U>
    bool operator!=(const HostAllocator<U> &) const { return false; }
};

using Str = std::basic_string<char, std::char_traits<char>, HostAllocator<char>>;
using Pair = std::pair<Str, Str>;
using Pairs = std::vector<Pair, HostAllocator<Pair>>;

template <class T>
T * HostNew()
{
    return new (HostAllocator<T>().allocate(1)) T();
}

// The build's values (the D3_MOD_* options), written by CMakeLists.txt.
const char * const kDefaults[][2] = {
#include "mod_defaults.inc"
    {nullptr, nullptr},
};

struct Table {
    Pairs values;
};

std::atomic<const Table *> g_table{nullptr};
const Table * g_start;              // as the game started
std::atomic<unsigned> g_generation{0};
std::atomic<long long> g_checked{0};
std::mutex g_mutex;                 // reading or writing the file
long long g_fileTime = -1;
// The file's lines. Made on first use: the game's static initialisers may ask for a setting
// before this file's own would have run.
Pairs & Chosen()
{
    static Pairs * chosen = HostNew<Pairs>();
    return *chosen;
}
#define g_chosen Chosen()
// Values given on the command line (--set name=value, src/host/main.cpp): over the file's for
// this run only, never written to mods.txt.
Pairs & Overrides()
{
    static Pairs * overrides = HostNew<Pairs>();
    return *overrides;
}

Str Path()
{
    // D3_MODS_FILE: one mods.txt for several save folders. RecompLauncher's games list
    // (recomplauncher.json) gives its Switch and PS4 games a save folder each, as their saves
    // differ, and one settings file, which its settings page writes.
    const char * file = getenv("D3_MODS_FILE");
    if (file && *file)
        return Str(file);
    return Str(d3_save_dir()) + "/mods.txt";
}

long long NowMs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

long long FileTime(const Str & path)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
    {
        return 0;
    }
#ifdef __APPLE__
    return st.st_mtimespec.tv_sec * 1000000000LL + st.st_mtimespec.tv_nsec;
#elif defined(_WIN32)
    return static_cast<long long>(st.st_mtime) * 1000000000LL + st.st_size;
#else
    return st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
#endif
}

Str Trim(const Str & s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace(static_cast<unsigned char>(s[a])))
    {
        a++;
    }
    while (b > a && isspace(static_cast<unsigned char>(s[b - 1])))
    {
        b--;
    }
    return s.substr(a, b - a);
}

// Whether this is a Steam Deck: Steam sets SteamDeck=1 in its games' environment there, and the
// board is Valve's Jupiter (LCD) or Galileo (OLED). D3_STEAM_DECK=1 or 0 says so instead.
bool IsSteamDeck()
{
    static const bool deck = [] {
        const char * forced = getenv("D3_STEAM_DECK");
        if (forced && *forced)
        {
            return strcmp(forced, "0") != 0;
        }
        const char * steam = getenv("SteamDeck");
        if (steam && strcmp(steam, "1") == 0)
        {
            return true;
        }
#if defined(__linux__) && !defined(__ANDROID__)
        char vendor[64] = {}, board[64] = {};
        if (FILE * f = fopen("/sys/devices/virtual/dmi/id/board_vendor", "r"))
        {
            if (!fgets(vendor, sizeof vendor, f))
                vendor[0] = 0;
            fclose(f);
        }
        if (FILE * f = fopen("/sys/devices/virtual/dmi/id/board_name", "r"))
        {
            if (!fgets(board, sizeof board, f))
                board[0] = 0;
            fclose(f);
        }
        return strncmp(vendor, "Valve", 5) == 0 && (strncmp(board, "Jupiter", 7) == 0 || strncmp(board, "Galileo", 7) == 0);
#else
        return false;
#endif
    }();
    return deck;
}

// Defaults for the machine, over the build's and under the player's choices (issue #162): a
// Steam Deck's 15 W chip holds 60 in rifts with MSAA and ambient occlusion off, FSR 1 on and
// dynamic resolution taking the busiest fights.
const char * const kSteamDeckDefaults[][2] = {
    {"msaa", "1"}, {"filter_ao", "0"}, {"fsr", "1"}, {"dynamic_res", "1"}, {nullptr, nullptr},
};

// The chosen values over the build's. Called with g_mutex held.
void Publish()
{
    Table * t = HostNew<Table>();
    for (int i = 0; kDefaults[i][0]; i++)
    {
        t->values.emplace_back(kDefaults[i][0], kDefaults[i][1]);
    }
    if (IsSteamDeck())
    {
        static bool said;
        if (!said)
        {
            said = true;
            fprintf(stderr, "settings: Steam Deck: MSAA and ambient occlusion off, FSR 1 and dynamic resolution on "
                            "unless chosen otherwise\n");
        }
        for (int i = 0; kSteamDeckDefaults[i][0]; i++)
        {
            bool found = false;
            for (auto & existing : t->values)
            {
                if (existing.first == kSteamDeckDefaults[i][0])
                {
                    existing.second = kSteamDeckDefaults[i][1];
                    found = true;
                }
            }
            if (!found)
            {
                t->values.emplace_back(kSteamDeckDefaults[i][0], kSteamDeckDefaults[i][1]);
            }
        }
    }
    Pairs all = g_chosen;
    for (const auto & kv : Overrides())
    {
        all.push_back(kv);
    }
    for (const auto & kv : all)
    {
        bool found = false;
        for (auto & existing : t->values)
        {
            if (existing.first == kv.first)
            {
                existing.second = kv.second;
                found = true;
            }
        }
        if (!found)
        {
            t->values.push_back(kv);
        }
    }
    if (!g_start)
    {
        g_start = t;
    }
    g_table.store(t);
    g_generation++;
}

// Called with g_mutex held.
void ReadFile()
{
    Str path = Path();
    g_fileTime = FileTime(path);
    g_chosen.clear();
    if (FILE * f = fopen(path.c_str(), "r"))
    {
        char line[1024];
        while (fgets(line, sizeof line, f))
        {
            Str s = Trim(line);
            // "name value", or "name = value" as RecompLauncher writes it (an INI file).
            if (s.empty() || s[0] == '#' || s[0] == ';' || s[0] == '[')
            {
                continue;
            }
            size_t space = s.find_first_of(" \t=");
            Str name = s.substr(0, space);
            Str value = space == Str::npos ? "" : Trim(s.substr(space));
            if (!value.empty() && value[0] == '=')
            {
                value = Trim(value.substr(1));
            }
            bool found = false;
            for (auto & kv : g_chosen)
            {
                if (kv.first == name)
                {
                    kv.second = value;
                    found = true;
                }
            }
            if (!found)
            {
                g_chosen.emplace_back(name, value);
            }
        }
        fclose(f);
    }
    Publish();
}

void WriteFile()
{
    Str path = Path();
    Str temp = path + ".tmp";
    if (FILE * f = fopen(temp.c_str(), "w"))
    {
        fputs("# The mods' settings, chosen in the game's Options menu (Mods pages) or in RecompLauncher. One\n"
              "# \"name = value\" a line (\"name value\" is read too); a name left out takes the build's value.\n", f);
        for (const auto & kv : g_chosen)
        {
            fprintf(f, "%s = %s\n", kv.first.c_str(), kv.second.c_str());
        }
        fclose(f);
        remove(path.c_str());
        rename(temp.c_str(), path.c_str());
    }
    g_fileTime = FileTime(path);
}

// ---- safe start ----
// A setting that only takes effect at the next start (render size, sharper textures, the
// season...) could stop the game before its menus show, and with them the way to change it
// back. So each start leaves mods-starting.txt in the save folder until it has drawn for a
// while (d3_mods_started_ok), then keeps the settings it started with as mods-lastgood.txt.
// A start that finds mods-starting.txt still there (the last one crashed, hung or was closed
// before getting that far) and settings that differ from the last good ones puts those
// back, or the build's when no start has got that far yet; the settings tried are kept as
// mods-failed.txt and the Options menu's Mods pages say so (d3_mods_reverted).

Str Sibling(const char * name)
{
    return Str(d3_save_dir()) + "/" + name;
}

bool ReadAll(const Str & path, Str & text)
{
    text.clear();
    FILE * f = fopen(path.c_str(), "rb");
    if (!f)
    {
        return false;
    }
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, f)) > 0)
    {
        text.append(buffer, n);
    }
    fclose(f);
    return true;
}

void WriteAll(const Str & path, const Str & text)
{
    Str temp = path + ".tmp";
    if (FILE * f = fopen(temp.c_str(), "wb"))
    {
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
        remove(path.c_str());
        rename(temp.c_str(), path.c_str());
    }
}

// The settings in a mods.txt's text, without its comments, blank lines and spacing.
Str Settings(const Str & text)
{
    Str out, line;
    for (size_t i = 0; i <= text.size(); i++)
    {
        if (i < text.size() && text[i] != '\n')
        {
            line += text[i];
            continue;
        }
        Str s = Trim(line);
        line.clear();
        if (!s.empty() && s[0] != '#' && s[0] != ';' && s[0] != '[')
        {
            out += s + "\n";
        }
    }
    return out;
}

std::atomic<int> g_reverted{0};
Str * g_startText;              // mods.txt as this start read it
std::atomic<bool> g_startOk{false};

// One --set argument's "name=value" into the overrides, as d3_mod_override does.
void EarlyOverride(const char * setting)
{
    const char * equals = strchr(setting, '=');
    if (!equals || equals == setting)
    {
        return;
    }
    Str name(setting, equals);
    for (auto & kv : Overrides())
    {
        if (kv.first == name)
        {
            kv.second = equals + 1;
            return;
        }
    }
    Overrides().emplace_back(name, Str(equals + 1));
}

// The command line's --set settings (src/host/main.cpp), with g_mutex held, before the first
// read. The game's allocator reads settings while it sets itself up, before main() has taken
// them, and sizes its graphics heap then (D3ModGraphicsBudget): a render size or shadow size
// given with --set has to count already, or the heap is too small for it.
void EarlyOverrides()
{
    static bool taken;
    if (taken)
    {
        return;
    }
    taken = true;
    Pairs args;
#if defined(_WIN32)
    int argc = 0;
    LPWSTR * argvW = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 0; argvW && i < argc; i++)
    {
        int n = WideCharToMultiByte(CP_UTF8, 0, argvW[i], -1, nullptr, 0, nullptr, nullptr);
        Str arg(n > 0 ? n - 1 : 0, '\0');
        if (n > 1)
        {
            WideCharToMultiByte(CP_UTF8, 0, argvW[i], -1, &arg[0], n, nullptr, nullptr);
        }
        args.emplace_back(arg, Str());
    }
    if (argvW)
    {
        LocalFree(argvW);
    }
#elif defined(__APPLE__)
    int argc = *_NSGetArgc();
    char ** argv = *_NSGetArgv();
    for (int i = 0; argv && i < argc; i++)
    {
        args.emplace_back(Str(argv[i] ? argv[i] : ""), Str());
    }
#elif defined(__linux__) && !defined(__ANDROID__)
    FILE * f = fopen("/proc/self/cmdline", "rb");
    if (f)
    {
        Str arg;
        int c;
        while ((c = fgetc(f)) != EOF)
        {
            if (c == 0)
            {
                args.emplace_back(arg, Str());
                arg.clear();
            }
            else
            {
                arg += static_cast<char>(c);
            }
        }
        fclose(f);
    }
#endif
    for (size_t i = 1; i < args.size(); i++)
    {
        const Str & arg = args[i].first;
        if (arg == "--set" && i + 1 < args.size())
        {
            EarlyOverride(args[++i].first.c_str());
        }
        else if (arg.compare(0, 6, "--set=") == 0)
        {
            EarlyOverride(arg.c_str() + 6);
        }
    }
}

// With g_mutex held, before the first read.
void SafeStart()
{
    g_startText = HostNew<Str>();
    // The setup's run that writes the data layouts and quits (D3_DUMP_TYPES) never draws.
    if (getenv("D3_DUMP_TYPES"))
    {
        ReadAll(Path(), *g_startText);
        return;
    }
    const Str marker = Sibling("mods-starting.txt");
    Str mods, good, unused;
    const bool haveMods = ReadAll(Path(), mods);
    const bool haveGood = ReadAll(Sibling("mods-lastgood.txt"), good);
    const bool unfinished = ReadAll(marker, unused);
    if (unfinished && haveMods && Settings(mods) != Settings(good))
    {
        WriteAll(Sibling("mods-failed.txt"), mods);
        if (haveGood)
        {
            WriteAll(Path(), good);
        }
        else
        {
            remove(Path().c_str());
        }
        mods = haveGood ? good : Str();
        g_reverted = haveGood ? 1 : 2;
        fprintf(stderr, "mods: the last start did not get to the title screen; its settings are kept in "
                        "mods-failed.txt and %s are used\n",
                haveGood ? "the last ones it started with" : "the build's");
    }
    *g_startText = mods;
    WriteAll(marker, "This start of the game has not got to the title screen yet (mods.txt's safe start).\n");
}

// ---- rotating seasons ----
// With season_rotate set to a number of days, each start works out which season it is
// (season_rotation.h) and, when a new one has begun, sets season to it before anything reads
// the settings, so the game starts in the new season. season_started keeps "<season>:<day>",
// the season the rotation last set and the UTC day it began; a season chosen by hand since
// has no recorded start and is counted from the day it was chosen.
int g_rotationSeason;  // the season rotation chose at this start (0: rotation off)
long g_rotationEnds;   // the UTC day its successor starts

Pair * FindChosen(const char * name)
{
    for (auto & kv : g_chosen)
    {
        if (kv.first == name)
        {
            return &kv;
        }
    }
    return nullptr;
}

const char * ChosenOrDefault(const char * name)
{
    if (const Pair * kv = FindChosen(name))
    {
        return kv->second.c_str();
    }
    for (int i = 0; kDefaults[i][0]; i++)
    {
        if (strcmp(kDefaults[i][0], name) == 0)
        {
            return kDefaults[i][1];
        }
    }
    return "";
}

void SetChosen(const char * name, const Str & value)
{
    if (Pair * kv = FindChosen(name))
    {
        kv->second = value;
    }
    else
    {
        g_chosen.emplace_back(name, value);
    }
}

// With g_mutex held, after the first ReadFile and before the table is published as the start's.
// Returns true when it changed the settings.
bool RotateSeason()
{
    const int days = atoi(ChosenOrDefault("season_rotate"));
    if (days <= 0)
    {
        return false;
    }
    const long today = static_cast<long>(time(nullptr) / 86400);
    D3SeasonRotation::State now{atoi(ChosenOrDefault("season")), -1};
    int recordedSeason = 0;
    // Days as int in the formats: Windows builds make long 64 bits (tools/lp64_launcher.py)
    // while its C library's %ld is 32, so a %ld would read or print half of one.
    int recordedDay = -1;
    if (sscanf(ChosenOrDefault("season_started"), "%d:%d", &recordedSeason, &recordedDay) == 2 &&
        recordedSeason == now.nSeason)
    {
        now.nStarted = recordedDay;
    }
    const D3SeasonRotation::State next = D3SeasonRotation::Rotate(days, today, now);
    g_rotationSeason = next.nSeason;
    g_rotationEnds = next.nStarted + days;
    char started[48];
    snprintf(started, sizeof started, "%d:%d", next.nSeason, static_cast<int>(next.nStarted));
    const bool changed = next.nSeason != now.nSeason || strcmp(ChosenOrDefault("season_started"), started) != 0;
    if (next.nSeason != now.nSeason)
    {
        fprintf(stderr, "mods: season %d ended; season %d began (season_rotate %d days)\n", now.nSeason, next.nSeason, days);
        SetChosen("season", std::to_string(next.nSeason).c_str());
    }
    SetChosen("season_started", started);
    fprintf(stderr, "mods: season %d, %d day(s) left in it\n", next.nSeason, static_cast<int>(g_rotationEnds - today));
    return changed;
}

const Table & Current()
{
    const Table * t = g_table.load();
#ifdef D3_DEDICATED_PROBE
    // Game initializers ask for mods before the executable validates its
    // scratch save. The probe neither reads nor changes any settings file.
    if (!t)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_table.load())
            Publish();
        t = g_table.load();
    }
#else
    long long now = NowMs();
    long long checked = g_checked.load();
    if (!t || (now - checked > 1000 && g_checked.compare_exchange_strong(checked, now)))
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_table.load())
        {
            EarlyOverrides();
            SafeStart();
            ReadFile();
            if (RotateSeason())
            {
                WriteFile();
                ReadAll(Path(), *g_startText);  // kept as the last good settings once started
                g_start = nullptr;  // the start's table is the one with the new season
                Publish();
            }
            for (const auto & kv : g_table.load()->values)
            {
                if (!kv.second.empty())
                {
                    fprintf(stderr, "mods: %s %s\n", kv.first.c_str(), kv.second.c_str());
                }
            }
        }
        else if (FileTime(Path()) != g_fileTime)
        {
            ReadFile();
            fprintf(stderr, "mods: settings read again\n");
        }
        t = g_table.load();
    }
#endif
    return *t;
}

const char * Find(const Table & t, const char * name)
{
    for (const auto & kv : t.values)
    {
        if (kv.first == name)
        {
            return kv.second.c_str();
        }
    }
    return "";
}

}  // namespace

extern "C" const char * d3_mod_str(const char * name)
{
    return Find(Current(), name);
}

extern "C" const char * d3_mod_start_str(const char * name)
{
    Current();
    return Find(*g_start, name);
}

namespace {

int ToInt(const char * s, int fallback)
{
    char * end;
    long n = strtol(s, &end, 10);
    return *s && end != s ? static_cast<int>(n) : fallback;
}

}  // namespace

extern "C" int d3_mod_int(const char * name, int fallback)
{
    return ToInt(d3_mod_str(name), fallback);
}

extern "C" int d3_mod_start_int(const char * name, int fallback)
{
    return ToInt(d3_mod_start_str(name), fallback);
}

extern "C" float d3_mod_float(const char * name, float fallback)
{
    const char * s = d3_mod_str(name);
    char * end;
    float f = strtof(s, &end);
    return *s && end != s ? f : fallback;
}

namespace {

int IsOn(const char * s)
{
    return *s && strcmp(s, "0") != 0 && strcmp(s, "-") != 0 && strcasecmp(s, "off") != 0 && strcasecmp(s, "false") != 0;
}

int ListHas(const char * s, const char * item)
{
    size_t n = strlen(item);
    while (*s)
    {
        const char * comma = strchr(s, ',');
        size_t len = comma ? static_cast<size_t>(comma - s) : strlen(s);
        if (len == n && strncasecmp(s, item, n) == 0)
        {
            return 1;
        }
        if (!comma)
        {
            break;
        }
        s = comma + 1;
    }
    return 0;
}

}  // namespace

extern "C" int d3_mod_on(const char * name)
{
    return IsOn(d3_mod_str(name));
}

extern "C" int d3_mod_start_dim(const char * name, int index, int fallback)
{
    const char * s = d3_mod_start_str(name);
    int w = 0, h = 0;
    if (sscanf(s, "%dx%d", &w, &h) != 2 || w <= 0 || h <= 0)
    {
        return fallback;
    }
    return index == 0 ? w : h;
}

extern "C" int d3_mod_start_on(const char * name)
{
    return IsOn(d3_mod_start_str(name));
}

extern "C" int d3_mod_start_has(const char * name, const char * item)
{
    return ListHas(d3_mod_start_str(name), item);
}

extern "C" int d3_mod_has(const char * name, const char * item)
{
    return ListHas(d3_mod_str(name), item);
}

extern "C" void d3_mod_set(const char * name, const char * value)
{
#ifndef D3_DEDICATED_PROBE
    Current();
    std::lock_guard<std::mutex> lock(g_mutex);
    // A value chosen in the game wins over one from the command line from now on.
    for (auto it = Overrides().begin(); it != Overrides().end(); ++it)
    {
        if (it->first == name)
        {
            Overrides().erase(it);
            break;
        }
    }
    bool found = false;
    for (auto it = g_chosen.begin(); it != g_chosen.end(); ++it)
    {
        if (it->first == name)
        {
            if (*value)
            {
                it->second = value;
            }
            else
            {
                g_chosen.erase(it);
            }
            found = true;
            break;
        }
    }
    if (!found && *value)
    {
        g_chosen.emplace_back(name, value);
    }
    WriteFile();
    Publish();
    fprintf(stderr, "mods: %s set to \"%s\"\n", name, value);
#endif
}

extern "C" void d3_mod_override(const char * name, const char * value)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    bool found = false;
    for (auto & kv : Overrides())
    {
        if (kv.first == name)
        {
            kv.second = value;
            found = true;
        }
    }
    if (!found)
    {
        Overrides().emplace_back(name, value);
    }
    fprintf(stderr, "mods: %s %s (from the command line, for this run only)\n", name, value);
    // Usually before anything has read a setting. If something has, the start's values are
    // made again too: the game itself has not started yet, so settings read at the start
    // (render size, frame cap) still follow the command line.
    if (g_table.load())
    {
        const bool atStart = g_table.load() == g_start;
        Publish();
        if (atStart)
        {
            g_start = g_table.load();
        }
    }
}

extern "C" void d3_mod_set_item(const char * name, const char * item, int on)
{
    Str list;
    const char * s = d3_mod_str(name);
    bool had = false;
    while (*s)
    {
        const char * comma = strchr(s, ',');
        Str entry = comma ? Str(s, comma) : Str(s);
        if (strcasecmp(entry.c_str(), item) == 0)
        {
            had = true;
            if (!on)
            {
                entry.clear();
            }
        }
        if (!entry.empty())
        {
            list += (list.empty() ? "" : ",") + entry;
        }
        if (!comma)
        {
            break;
        }
        s = comma + 1;
    }
    if (on && !had)
    {
        list += (list.empty() ? "" : ",") + Str(item);
    }
    // An empty list is written as "-", so that it is not taken for "the build's value".
    d3_mod_set(name, list.empty() ? "-" : list.c_str());
}

extern "C" unsigned d3_mod_generation(void)
{
    Current();
    return g_generation.load();
}

extern "C" void d3_mods_started_ok(void)
{
#ifndef D3_DEDICATED_PROBE
    Current();
    if (g_startOk.exchange(true))
    {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    WriteAll(Sibling("mods-lastgood.txt"), *g_startText);
    remove(Sibling("mods-starting.txt").c_str());
    fprintf(stderr, "mods: started fine; its settings are kept as the last good ones\n");
#endif
}

extern "C" void d3_mods_clean_exit(void)
{
#ifndef D3_DEDICATED_PROBE
    if (g_table.load())
    {
        remove(Sibling("mods-starting.txt").c_str());
    }
#endif
}

extern "C" int d3_season_rotation(int * season, int * days_left)
{
    Current();
    if (!g_rotationSeason)
    {
        return 0;
    }
    *season = g_rotationSeason;
    const long left = g_rotationEnds - static_cast<long>(time(nullptr) / 86400);
    *days_left = left > 0 ? static_cast<int>(left) : 0;
    return 1;
}

extern "C" int d3_mods_reverted(void)
{
    return g_reverted.load();
}
