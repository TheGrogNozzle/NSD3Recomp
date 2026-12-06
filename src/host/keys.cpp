// Keyboard remapping: which keys play player one's controller. The Options menu's "Mods:
// Keyboard and mouse" page (src/mods/options_page.inc) shows the keys and changes them: a row
// is chosen, then the next key pressed becomes its key.
//
// Setting (mods.txt): keys, the rows that differ from the defaults, such as
// "a=f,b=escape+q,l3=none". A row's keys are joined by "+". Keys are SDL's names in lower
// case with "_" for a space ("left_shift", "keypad_2"), or "#" and the scancode for a name
// that has "+", "," or "=" in it. Unset, the keys are the defaults below. A key does one thing:
// choosing a key that another row has gives that row this row's old key.
#include "keys.h"
#include "compat/d3_mod_settings.h"

#include <ctype.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace {

// The rows, in the page's order. A row presses a button, or pushes a stick one way.
enum Stick { NONE, LEFT_X, LEFT_Y, RIGHT_X, RIGHT_Y };
struct Row
{
    const char * name;  // in the setting
    int button;         // D3_PAD_*, or -1 for a stick
    Stick stick;
    int sign;
    SDL_Scancode keys[2];  // the defaults
};
const Row kRows[] = {
    {"up", -1, LEFT_Y, 1, {SDL_SCANCODE_W}},
    {"down", -1, LEFT_Y, -1, {SDL_SCANCODE_S}},
    {"left", -1, LEFT_X, -1, {SDL_SCANCODE_A}},
    {"right", -1, LEFT_X, 1, {SDL_SCANCODE_D}},
    {"rup", -1, RIGHT_Y, 1, {SDL_SCANCODE_I}},
    {"rdown", -1, RIGHT_Y, -1, {SDL_SCANCODE_K}},
    {"rleft", -1, RIGHT_X, -1, {SDL_SCANCODE_J}},
    {"rright", -1, RIGHT_X, 1, {SDL_SCANCODE_L}},
    {"a", D3_PAD_A, NONE, 0, {SDL_SCANCODE_SPACE, SDL_SCANCODE_RETURN}},
    {"b", D3_PAD_B, NONE, 0, {SDL_SCANCODE_ESCAPE}},
    {"x", D3_PAD_X, NONE, 0, {SDL_SCANCODE_E}},
    {"y", D3_PAD_Y, NONE, 0, {SDL_SCANCODE_Q}},
    {"l", D3_PAD_L, NONE, 0, {SDL_SCANCODE_1}},
    {"r", D3_PAD_R, NONE, 0, {SDL_SCANCODE_2}},
    {"zl", D3_PAD_ZL, NONE, 0, {SDL_SCANCODE_3}},
    {"zr", D3_PAD_ZR, NONE, 0, {SDL_SCANCODE_4}},
    {"plus", D3_PAD_PLUS, NONE, 0, {SDL_SCANCODE_TAB}},
    {"minus", D3_PAD_MINUS, NONE, 0, {SDL_SCANCODE_BACKSPACE}},
    {"dup", D3_PAD_UP, NONE, 0, {SDL_SCANCODE_UP}},
    {"ddown", D3_PAD_DOWN, NONE, 0, {SDL_SCANCODE_DOWN}},
    {"dleft", D3_PAD_LEFT, NONE, 0, {SDL_SCANCODE_LEFT}},
    {"dright", D3_PAD_RIGHT, NONE, 0, {SDL_SCANCODE_RIGHT}},
    {"l3", D3_PAD_STICK_L, NONE, 0, {}},
    {"r3", D3_PAD_STICK_R, NONE, 0, {}},
};
const int kCount = sizeof kRows / sizeof kRows[0];
static_assert(kCount == D3_KEY_ROWS, "window.h's D3_KEY_ROWS");
const int kMaxKeys = 4;

struct Keys
{
    int count;
    SDL_Scancode keys[kMaxKeys];
};

std::mutex g_mutex;          // g_keys, g_generation
Keys g_keys[kCount];
unsigned g_generation;       // of the settings g_keys was read at, plus one
std::atomic<int> g_choosing{-1};
std::atomic<Uint32> g_choosingSince{0};
std::atomic<unsigned> g_changes{0};
const Uint32 kChooseMilliseconds = 10000;

void Defaults(Keys * keys)
{
    for (int r = 0; r < kCount; r++)
    {
        keys[r].count = 0;
        for (SDL_Scancode k : kRows[r].keys)
        {
            if (k != SDL_SCANCODE_UNKNOWN)
            {
                keys[r].keys[keys[r].count++] = k;
            }
        }
    }
}

bool Has(const Keys & k, SDL_Scancode key)
{
    return std::find(k.keys, k.keys + k.count, key) != k.keys + k.count;
}

void Remove(Keys & k, SDL_Scancode key)
{
    k.count = static_cast<int>(std::remove(k.keys, k.keys + k.count, key) - k.keys);
}

// The setting's word for a key.
std::string KeyWord(SDL_Scancode key)
{
    const char * name = SDL_GetScancodeName(key);
    char word[64];
    if (!name || !*name || strpbrk(name, "+,=#"))
    {
        snprintf(word, sizeof word, "#%d", static_cast<int>(key));
        return word;
    }
    std::string s;
    for (const char * c = name; *c; c++)
    {
        s += *c == ' ' ? '_' : static_cast<char>(tolower(static_cast<unsigned char>(*c)));
    }
    return s;
}

SDL_Scancode KeyOfWord(const std::string & word)
{
    if (word.empty())
    {
        return SDL_SCANCODE_UNKNOWN;
    }
    if (word[0] == '#')
    {
        int n = atoi(word.c_str() + 1);
        return n > 0 && n < SDL_NUM_SCANCODES ? static_cast<SDL_Scancode>(n) : SDL_SCANCODE_UNKNOWN;
    }
    std::string name = word;
    std::replace(name.begin(), name.end(), '_', ' ');
    return SDL_GetScancodeFromName(name.c_str());
}

// Reads the setting over the defaults. A key given to a row is taken from the others.
void Parse(const char * value, Keys * keys)
{
    Defaults(keys);
    std::string s = value ? value : "";
    size_t at = 0;
    while (at < s.size())
    {
        size_t end = s.find(',', at);
        if (end == std::string::npos)
        {
            end = s.size();
        }
        std::string entry = s.substr(at, end - at);
        at = end + 1;
        size_t eq = entry.find('=');
        if (eq == std::string::npos)
        {
            continue;
        }
        std::string name = entry.substr(0, eq), list = entry.substr(eq + 1);
        int r = 0;
        while (r < kCount && strcasecmp(kRows[r].name, name.c_str()) != 0)
        {
            r++;
        }
        if (r == kCount)
        {
            continue;
        }
        keys[r].count = 0;
        size_t k = 0;
        while (k <= list.size() && list != "none")
        {
            size_t plus = list.find('+', k);
            if (plus == std::string::npos)
            {
                plus = list.size();
            }
            SDL_Scancode key = KeyOfWord(list.substr(k, plus - k));
            k = plus + 1;
            if (key == SDL_SCANCODE_UNKNOWN || keys[r].count == kMaxKeys || Has(keys[r], key))
            {
                continue;
            }
            for (int o = 0; o < kCount; o++)
            {
                Remove(keys[o], key);
            }
            keys[r].keys[keys[r].count++] = key;
        }
    }
}

// With g_mutex held: g_keys as the settings now are.
void Refresh()
{
    const unsigned generation = d3_mod_generation() + 1;
    if (g_generation != generation)
    {
        Parse(d3_mod_str("keys"), g_keys);
        g_generation = generation;
    }
}

// The setting's value for keys: the rows that differ from the defaults.
std::string Value(const Keys * keys)
{
    Keys defaults[kCount];
    Defaults(defaults);
    std::string value;
    for (int r = 0; r < kCount; r++)
    {
        if (keys[r].count == defaults[r].count &&
            std::equal(keys[r].keys, keys[r].keys + keys[r].count, defaults[r].keys))
        {
            continue;
        }
        value += value.empty() ? "" : ",";
        value += kRows[r].name;
        value += '=';
        if (keys[r].count == 0)
        {
            value += "none";
        }
        for (int k = 0; k < keys[r].count; k++)
        {
            value += (k ? "+" : "") + KeyWord(keys[r].keys[k]);
        }
    }
    return value;
}

void Save(const Keys * keys)
{
    std::string value = Value(keys);
    d3_mod_set("keys", value.c_str());
    fprintf(stderr, "keys: %s\n", value.empty() ? "(defaults)" : value.c_str());
    g_changes++;
}

// Gives row r the key alone. The row that had it gets r's old first key.
void Assign(int r, SDL_Scancode key)
{
    Keys keys[kCount];
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Refresh();
        memcpy(keys, g_keys, sizeof keys);
    }
    const SDL_Scancode old = keys[r].count ? keys[r].keys[0] : SDL_SCANCODE_UNKNOWN;
    for (int o = 0; o < kCount; o++)
    {
        if (o != r && Has(keys[o], key))
        {
            Remove(keys[o], key);
            if (old != SDL_SCANCODE_UNKNOWN && old != key && keys[o].count < kMaxKeys)
            {
                keys[o].keys[keys[o].count++] = old;
            }
        }
    }
    keys[r].count = 1;
    keys[r].keys[0] = key;
    fprintf(stderr, "keys: %s = %s\n", kRows[r].name, SDL_GetScancodeName(key));
    Save(keys);
}

bool ChoosingNow()
{
    if (g_choosing.load() < 0)
    {
        return false;
    }
    if (SDL_GetTicks() - g_choosingSince.load() > kChooseMilliseconds)
    {
        g_choosing = -1;  // nobody pressed a key: left as it was
        g_changes++;
        return false;
    }
    return true;
}

int Axis(const Uint8 * down, const Keys * keys, Stick stick)
{
    int value = 0;
    for (int r = 0; r < kCount; r++)
    {
        if (kRows[r].stick != stick)
        {
            continue;
        }
        for (int k = 0; k < keys[r].count; k++)
        {
            if (down[keys[r].keys[k]])
            {
                value += kRows[r].sign * 32767;
                break;
            }
        }
    }
    return std::max(-32767, std::min(32767, value));
}

}  // namespace

void KeysSample(const Uint8 * down, d3_pad_state & s)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    Refresh();
    for (int r = 0; r < kCount; r++)
    {
        if (kRows[r].button < 0)
        {
            continue;
        }
        for (int k = 0; k < g_keys[r].count; k++)
        {
            if (down[g_keys[r].keys[k]])
            {
                s.buttons |= 1ull << kRows[r].button;
            }
        }
    }
    s.leftX = Axis(down, g_keys, LEFT_X);
    s.leftY = Axis(down, g_keys, LEFT_Y);
    s.rightX = Axis(down, g_keys, RIGHT_X);
    s.rightY = Axis(down, g_keys, RIGHT_Y);
}

bool KeysPressed(SDL_Scancode key)
{
    if (!ChoosingNow())
    {
        return false;
    }
    // F1 to F12 stay the hotkeys and full screen: still waiting for a key.
    if (key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12)
    {
        return true;
    }
    const int r = g_choosing.exchange(-1);
    if (r < 0)
    {
        return false;
    }
    if (key == SDL_SCANCODE_ESCAPE && kRows[r].button != D3_PAD_B)
    {
        fprintf(stderr, "keys: choosing %s cancelled\n", kRows[r].name);
        g_changes++;
        return true;
    }
    Assign(r, key);
    return true;
}

bool KeysChoosing()
{
    return g_choosing.load() >= 0;
}

extern "C" {

int d3_keys_text(int row, char * out, int size)
{
    if (size <= 0)
    {
        return 0;
    }
    *out = 0;
    if (row < 0 || row >= kCount)
    {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    Refresh();
    int n = 0;
    for (int k = 0; k < g_keys[row].count && n < size; k++)
    {
        n += snprintf(out + n, size - n, "%s%s", k ? ", " : "", SDL_GetScancodeName(g_keys[row].keys[k]));
    }
    return g_keys[row].count;
}

void d3_keys_choose(int row)
{
    if (row >= 0 && row < kCount)
    {
        g_choosingSince = SDL_GetTicks();
        fprintf(stderr, "keys: choosing %s\n", kRows[row].name);
    }
    g_choosing = row >= 0 && row < kCount ? row : -1;
    g_changes++;
}

int d3_keys_choosing(void)
{
    return ChoosingNow() ? g_choosing.load() : -1;
}

unsigned d3_keys_changes(void)
{
    ChoosingNow();
    return g_changes.load();
}

void d3_keys_reset(void)
{
    g_choosing = -1;
    d3_mod_set("keys", "");
    fprintf(stderr, "keys: defaults\n");
    g_changes++;
}

}  // extern "C"
