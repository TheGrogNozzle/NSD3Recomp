// The mods' settings (src/compat/d3_mod_settings.h): <save>/mods.txt over the build's values.
//
// The settings are kept as one immutable table at a time. Whoever reads a setting more
// than a second after the last check looks at the file's time; when it has changed, a new
// table is read and swapped in. Old tables are kept, never freed: changes are rare (a few
// per menu visit), and so a caller's text stays valid with no locking on the read side.
#include "../compat/d3_mod_settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp

namespace {

// The build's values (the D3_MOD_* options), written by CMakeLists.txt.
const char * const kDefaults[][2] = {
#include "mod_defaults.inc"
    {nullptr, nullptr},
};

struct Table {
    std::vector<std::pair<std::string, std::string>> values;
};

std::atomic<const Table *> g_table{nullptr};
const Table * g_start;              // as the game started
std::atomic<unsigned> g_generation{0};
std::atomic<long long> g_checked{0};
std::mutex g_mutex;                 // reading or writing the file
long long g_fileTime = -1;
// The file's lines. Made on first use: the game's static initialisers may ask for a setting
// before this file's own would have run.
std::vector<std::pair<std::string, std::string>> & Chosen()
{
    static auto * chosen = new std::vector<std::pair<std::string, std::string>>;
    return *chosen;
}
#define g_chosen Chosen()

std::string Path()
{
    return std::string(d3_save_dir()) + "/mods.txt";
}

long long NowMs()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

long long FileTime(const std::string & path)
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

std::string Trim(const std::string & s)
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

// The chosen values over the build's. Called with g_mutex held.
void Publish()
{
    Table * t = new Table;
    for (int i = 0; kDefaults[i][0]; i++)
    {
        t->values.emplace_back(kDefaults[i][0], kDefaults[i][1]);
    }
    for (const auto & kv : g_chosen)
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
    std::string path = Path();
    g_fileTime = FileTime(path);
    g_chosen.clear();
    if (FILE * f = fopen(path.c_str(), "r"))
    {
        char line[1024];
        while (fgets(line, sizeof line, f))
        {
            std::string s = Trim(line);
            if (s.empty() || s[0] == '#')
            {
                continue;
            }
            size_t space = s.find_first_of(" \t");
            std::string name = s.substr(0, space);
            std::string value = space == std::string::npos ? "" : Trim(s.substr(space));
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
    std::string path = Path();
    std::string temp = path + ".tmp";
    if (FILE * f = fopen(temp.c_str(), "w"))
    {
        fputs("# The mods' settings, chosen in the game's Mods menu (F8). One \"name value\" a line;\n"
              "# a name left out takes the build's value.\n", f);
        for (const auto & kv : g_chosen)
        {
            fprintf(f, "%s %s\n", kv.first.c_str(), kv.second.c_str());
        }
        fclose(f);
        remove(path.c_str());
        rename(temp.c_str(), path.c_str());
    }
    g_fileTime = FileTime(path);
}

const Table & Current()
{
    const Table * t = g_table.load();
    long long now = NowMs();
    long long checked = g_checked.load();
    if (!t || (now - checked > 1000 && g_checked.compare_exchange_strong(checked, now)))
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_table.load())
        {
            ReadFile();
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
    Current();
    std::lock_guard<std::mutex> lock(g_mutex);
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
}

extern "C" void d3_mod_set_item(const char * name, const char * item, int on)
{
    std::string list;
    const char * s = d3_mod_str(name);
    bool had = false;
    while (*s)
    {
        const char * comma = strchr(s, ',');
        std::string entry = comma ? std::string(s, comma) : std::string(s);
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
        list += (list.empty() ? "" : ",") + std::string(item);
    }
    // An empty list is written as "-", so that it is not taken for "the build's value".
    d3_mod_set(name, list.empty() ? "-" : list.c_str());
}

extern "C" unsigned d3_mod_generation(void)
{
    Current();
    return g_generation.load();
}
