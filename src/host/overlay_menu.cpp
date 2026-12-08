// The overlay menu's pages (overlay.h): the Mods settings rows the Options menu shows
// (src/mods/mod_rows.h), then pages from menu files in <save>/menus/*.json, which players
// and mods write (docs/OVERLAY.md). Render thread only (ImGui).
//
// A menu file is one page, or {"pages": [page, ...]}. A page:
//   {"page": "My build",
//    "rows": [
//      {"text": "Words shown as they are, such as a heading"},
//      {"label": "Soul shards", "command": "item theme SoulShards", "help": "Shown below the list."},
//      {"label": "Frame cap", "command": "set fps_cap -1=60|120|0=none"},
//      {"label": "Level 70", "button": "cheat level 70"}]}
// "command" is a settings row's command (mod_rows.h): "set", "on" or "item", with "*" for a
// setting that takes effect at the next start and "!" for one saved with heroes. "button"
// runs, when pressed: "cheat <line>" (src/mods/cheats.cpp), "theme <request>"
// (src/mods/theme.cpp), "set <name> <value>" (chooses that value), or "restart".
#include "host/overlay.h"
#include "host/window.h"

#include "imgui.h"
#include "imgui_internal.h"  // GImGui->NavId (ImGui is pinned in cmake/Overlay.cmake)

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

typedef const char * LPCSTR;
#include "compat/d3_mod_settings.h"
#include "mods/mod_rows.h"

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp
extern "C" void d3_request_restart(void);   // src/host/restart.cpp
// The game's (absent from builds without it, such as the dedicated probe).
__attribute__((weak)) void D3ModCheatsQueue(const char * szLine);   // src/mods/cheats.cpp
__attribute__((weak)) void D3ModThemeRequest(const char * szRequest);  // src/mods/theme.cpp

using namespace D3ModRows;

namespace {

// ---- a small JSON reader, enough for menu files ----

struct Json
{
    enum Kind { NUL, BOOL, NUM, STR, ARR, OBJ } kind = NUL;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> items;                             // ARR
    std::vector<std::pair<std::string, Json>> fields;    // OBJ

    const Json * Get(const char * key) const
    {
        for (const auto & f : fields)
        {
            if (f.first == key)
            {
                return &f.second;
            }
        }
        return nullptr;
    }
    std::string Str(const char * key) const
    {
        const Json * v = Get(key);
        return v && v->kind == STR ? v->s : std::string();
    }
};

struct JsonReader
{
    const char * p;
    const char * end;
    std::string error;

    void Space()
    {
        while (p < end && (isspace(static_cast<unsigned char>(*p)) || *p == '/'))
        {
            if (*p == '/' && p + 1 < end && p[1] == '/')  // comments, which people will write anyway
            {
                while (p < end && *p != '\n')
                {
                    p++;
                }
            }
            else if (*p == '/')
            {
                return;
            }
            else
            {
                p++;
            }
        }
    }
    bool Fail(const char * what)
    {
        if (error.empty())
        {
            error = what;
        }
        return false;
    }
    bool String(std::string & out)
    {
        if (p >= end || *p != '"')
        {
            return Fail("expected a string");
        }
        p++;
        while (p < end && *p != '"')
        {
            char c = *p++;
            if (c == '\\' && p < end)
            {
                c = *p++;
                switch (c)
                {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': break;
                case 'b': case 'f': break;
                case 'u':
                {
                    unsigned code = 0;
                    for (int i = 0; i < 4 && p < end; i++, p++)
                    {
                        code = code * 16 + (isdigit(static_cast<unsigned char>(*p)) ? *p - '0' : (tolower(*p) - 'a' + 10) & 15);
                    }
                    if (code < 0x80)
                    {
                        out += static_cast<char>(code);
                    }
                    else if (code < 0x800)
                    {
                        out += static_cast<char>(0xC0 | (code >> 6));
                        out += static_cast<char>(0x80 | (code & 0x3F));
                    }
                    else
                    {
                        out += static_cast<char>(0xE0 | (code >> 12));
                        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                        out += static_cast<char>(0x80 | (code & 0x3F));
                    }
                    break;
                }
                default: out += c; break;
                }
            }
            else
            {
                out += c;
            }
        }
        if (p >= end)
        {
            return Fail("a string has no closing quote");
        }
        p++;
        return true;
    }
    bool Value(Json & v, int depth)
    {
        Space();
        if (depth > 32 || p >= end)
        {
            return Fail("the file ends too soon");
        }
        if (*p == '"')
        {
            v.kind = Json::STR;
            return String(v.s);
        }
        if (*p == '{' || *p == '[')
        {
            const bool object = *p == '{';
            v.kind = object ? Json::OBJ : Json::ARR;
            p++;
            Space();
            if (p < end && *p == (object ? '}' : ']'))
            {
                p++;
                return true;
            }
            for (;;)
            {
                if (object)
                {
                    Space();
                    std::string key;
                    if (!String(key))
                    {
                        return false;
                    }
                    Space();
                    if (p >= end || *p != ':')
                    {
                        return Fail("expected ':' after a name");
                    }
                    p++;
                    v.fields.emplace_back(key, Json());
                    if (!Value(v.fields.back().second, depth + 1))
                    {
                        return false;
                    }
                }
                else
                {
                    v.items.emplace_back();
                    if (!Value(v.items.back(), depth + 1))
                    {
                        return false;
                    }
                }
                Space();
                if (p < end && *p == ',')
                {
                    p++;
                    Space();
                    if (p < end && *p == (object ? '}' : ']'))  // a trailing comma is forgiven
                    {
                        p++;
                        return true;
                    }
                    continue;
                }
                if (p < end && *p == (object ? '}' : ']'))
                {
                    p++;
                    return true;
                }
                return Fail(object ? "expected ',' or '}'" : "expected ',' or ']'");
            }
        }
        if (strncmp(p, "true", std::min<size_t>(4, end - p)) == 0 && end - p >= 4)
        {
            v.kind = Json::BOOL;
            v.b = true;
            p += 4;
            return true;
        }
        if (strncmp(p, "false", std::min<size_t>(5, end - p)) == 0 && end - p >= 5)
        {
            v.kind = Json::BOOL;
            p += 5;
            return true;
        }
        if (strncmp(p, "null", std::min<size_t>(4, end - p)) == 0 && end - p >= 4)
        {
            p += 4;
            return true;
        }
        char * after = nullptr;
        std::string number(p, std::min<size_t>(64, end - p));
        v.n = strtod(number.c_str(), &after);
        if (after == number.c_str())
        {
            return Fail("unexpected text");
        }
        v.kind = Json::NUM;
        p += after - number.c_str();
        return true;
    }
};

// ---- pages ----

struct Row
{
    enum Kind { TEXT, SETTING, BUTTON } kind = TEXT;
    std::string label, command, help;
};

struct Page
{
    std::string name, file;   // file: the menu file it came from, or empty for the built-in ones
    std::vector<Row> rows;
};

std::vector<Page> g_pages;
std::vector<std::string> g_problems;   // menu files that could not be read, and why
size_t g_builtIn;                      // how many of g_pages are the built-in ones
int g_page;
std::string g_help;                    // the description of the row the cursor is on
const char * g_confirm;                // a saved-with-heroes row asked once to turn off
double g_confirmAt;
double g_restartAskedAt;

std::string MenuFolder()
{
    const char * save = d3_save_dir();
    return std::string(save ? save : ".") + "/menus";
}

template <size_t N>
void AddBuiltIn(const char * name, const char * const (&rows)[N][3])
{
    Page page;
    page.name = name;
    for (size_t i = 0; i < N; i++)
    {
        if (!sRowShown(rows[i][1]))
        {
            continue;
        }
        Row row;
        row.kind = Row::SETTING;
        row.label = rows[i][0];
        row.command = rows[i][1];
        row.help = rows[i][2] ? rows[i][2] : "";
        page.rows.push_back(row);
    }
    if (!page.rows.empty())
    {
        g_pages.push_back(page);
    }
}

void AddPage(const Json & j, const std::string & file)
{
    if (j.kind != Json::OBJ)
    {
        g_problems.push_back(file + ": a page must be an object with \"page\" and \"rows\"");
        return;
    }
    Page page;
    page.name = j.Str("page");
    page.file = file;
    if (page.name.empty())
    {
        page.name = file;
    }
    const Json * rows = j.Get("rows");
    if (!rows || rows->kind != Json::ARR)
    {
        g_problems.push_back(file + ": \"" + page.name + "\" has no \"rows\" list");
        return;
    }
    for (const Json & r : rows->items)
    {
        Row row;
        row.help = r.Str("help");
        if (!r.Str("command").empty())
        {
            D3ModRow tRow;
            row.kind = Row::SETTING;
            row.command = r.Str("command");
            if (!sParseRow(row.command.c_str(), tRow) || !*tRow.szName)
            {
                g_problems.push_back(file + ": \"" + row.command + "\" is not a set, on or item command");
                continue;
            }
        }
        else if (!r.Str("button").empty())
        {
            row.kind = Row::BUTTON;
            row.command = r.Str("button");
        }
        row.label = r.Str("label");
        if (row.kind == Row::TEXT)
        {
            row.label = r.Str("text");
        }
        if (row.label.empty())
        {
            row.label = row.command;
        }
        page.rows.push_back(row);
    }
    g_pages.push_back(page);
}

void LoadFile(const std::string & path, const std::string & name)
{
    FILE * f = fopen(path.c_str(), "rb");
    if (!f)
    {
        return;
    }
    std::string text;
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, f)) > 0 && text.size() < (1u << 20))
    {
        text.append(buffer, n);
    }
    fclose(f);
    JsonReader reader = {text.data(), text.data() + text.size(), {}};
    Json root;
    if (text.size() >= 3 && memcmp(text.data(), "\xEF\xBB\xBF", 3) == 0)  // Notepad's byte-order mark
    {
        reader.p += 3;
    }
    if (!reader.Value(root, 0))
    {
        const int line = 1 + static_cast<int>(std::count(static_cast<const char *>(text.data()), reader.p, '\n'));
        g_problems.push_back(name + ", line " + std::to_string(line) + ": " + reader.error);
        return;
    }
    const Json * pages = root.Get("pages");
    if (pages && pages->kind == Json::ARR)
    {
        for (const Json & p : pages->items)
        {
            AddPage(p, name);
        }
    }
    else
    {
        AddPage(root, name);
    }
}

// The built-in pages and every menu file, read again (each time the menu opens, and with
// the Reload button).
void Load()
{
    const std::string current = g_page >= 0 && g_page < static_cast<int>(g_pages.size()) ? g_pages[g_page].name : "";
    g_pages.clear();
    g_problems.clear();
    AddBuiltIn("Gameplay", kD3ModGameplayRows);
    AddBuiltIn("World and events", kD3ModWorldRows);
    AddBuiltIn("Looks", kD3ModLooksRows);
    AddBuiltIn("Video", kD3ModVideoRows);
    AddBuiltIn("Multiplayer", kD3ModMultiplayerRows);
    AddBuiltIn("Crusader", kD3ModCrusaderRows);
    AddBuiltIn("Accessibility", kD3ModAccessibilityRows);
    g_builtIn = g_pages.size();

    const std::string folder = MenuFolder();
    std::vector<std::string> names;
    if (DIR * dir = opendir(folder.c_str()))
    {
        while (dirent * e = readdir(dir))
        {
            const std::string name = e->d_name;
            if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
            {
                names.push_back(name);
            }
        }
        closedir(dir);
    }
    std::sort(names.begin(), names.end());
    for (const std::string & name : names)
    {
        LoadFile(folder + "/" + name, name);
    }
    for (const std::string & p : g_problems)
    {
        fprintf(stderr, "overlay: menu file %s\n", p.c_str());
    }
    fprintf(stderr, "overlay: %zu pages (%zu from %zu menu files in %s)\n", g_pages.size(), g_pages.size() - g_builtIn,
            names.size(), folder.c_str());
    g_page = 0;
    for (size_t i = 0; i < g_pages.size(); i++)
    {
        if (g_pages[i].name == current)
        {
            g_page = static_cast<int>(i);
        }
    }
}

// Writes an example menu file the first time, so there is something to copy.
void WriteExample()
{
    const std::string folder = MenuFolder();
    const std::string path = folder + "/example.json.txt";
    struct stat st;
    if (stat(folder.c_str(), &st) == 0)
    {
        return;  // the folder is theirs once it exists
    }
    mkdir(folder.c_str(), 0755);
    if (FILE * f = fopen(path.c_str(), "wb"))
    {
        fputs("// Rename this file to end in .json to add its page to the overlay menu (F10).\n"
              "// Every .json file in this folder is a page; docs/OVERLAY.md lists what a row can do.\n"
              "{\n"
              "  \"page\": \"My page\",\n"
              "  \"rows\": [\n"
              "    {\"text\": \"Settings\"},\n"
              "    {\"label\": \"Run speed\", \"command\": \"set run_speed 1|1.5|2|3\", \"help\": \"Walk and run faster.\"},\n"
              "    {\"label\": \"Pick up legendaries\", \"command\": \"item qol AutoPickup\"},\n"
              "    {\"text\": \"Cheats\"},\n"
              "    {\"label\": \"Level 70\", \"button\": \"cheat level 70\", \"help\": \"Takes the hero in the game to level 70.\"}\n"
              "  ]\n"
              "}\n",
              f);
        fclose(f);
    }
}

void RunButton(const std::string & command)
{
    fprintf(stderr, "overlay: %s\n", command.c_str());
    if (command.compare(0, 6, "cheat ") == 0)
    {
        if (D3ModCheatsQueue)
        {
            D3ModCheatsQueue(command.c_str() + 6);
        }
    }
    else if (command.compare(0, 6, "theme ") == 0)
    {
        if (D3ModThemeRequest)
        {
            D3ModThemeRequest(command.c_str() + 6);
        }
    }
    else if (command.compare(0, 4, "set ") == 0)
    {
        std::string rest = command.substr(4);
        const size_t space = rest.find(' ');
        const std::string name = rest.substr(0, space), value = space == std::string::npos ? "" : rest.substr(space + 1);
        d3_mod_set(name.c_str(), value.empty() ? "-" : value.c_str());
    }
    else if (command == "restart")
    {
        d3_request_restart();
    }
    else
    {
        fprintf(stderr, "overlay: \"%s\" is not a button command (cheat, theme, set or restart)\n", command.c_str());
    }
}

// Remembers a row's description for the help line while the cursor (mouse or controller) is on it.
void HelpFor(const Row & row)
{
    if (ImGui::IsItemHovered() || ImGui::IsItemFocused())
    {
        g_help = row.help;
    }
}

void DrawSetting(const Row & row, int index)
{
    D3ModRow tRow;
    if (!sParseRow(row.command.c_str(), tRow))
    {
        return;
    }
    ImGui::PushID(index);
    if (strcmp(tRow.szKind, "set") == 0)
    {
        const int chosen = sSetIndex(tRow, d3_mod_str(tRow.szName));
        char value[64], label[64];
        sSetValue(tRow.szArg, chosen, value, label, sizeof value);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(row.label.c_str());
        HelpFor(row);
        ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.55f);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##value", label))
        {
            for (int i = 0; sSetValue(tRow.szArg, i, value, label, sizeof value); i++)
            {
                if (ImGui::Selectable(label, i == chosen))
                {
                    d3_mod_set(tRow.szName, *value ? value : "-");
                    fprintf(stderr, "overlay: %s = %s\n", tRow.szName, *value ? value : "-");
                }
                if (i == chosen)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        HelpFor(row);
    }
    else
    {
        bool on = sRowOn(tRow, false);
        const bool asking = g_confirm && strcmp(g_confirm, tRow.szName) == 0 && ImGui::GetTime() - g_confirmAt < 5;
        std::string text = asking ? row.label + ": press again to turn off; heroes holding its items will not load" : row.label;
        if (ImGui::Checkbox((text + "##row").c_str(), &on))
        {
            if (!on && tRow.bSaved && !asking)
            {
                static char s_name[48];
                snprintf(s_name, sizeof s_name, "%s", tRow.szName);
                g_confirm = s_name;
                g_confirmAt = ImGui::GetTime();
            }
            else
            {
                g_confirm = nullptr;
                if (strcmp(tRow.szKind, "item") == 0)
                {
                    sSetItem(tRow, on);  // theme rows go through src/mods/theme.cpp
                }
                else
                {
                    d3_mod_set(tRow.szName, on ? "1" : "0");
                }
                fprintf(stderr, "overlay: %s%s%s %s\n", tRow.szName, strcmp(tRow.szKind, "item") == 0 ? " " : "",
                        strcmp(tRow.szKind, "item") == 0 ? tRow.szArg : "", on ? "on" : "off");
            }
        }
        HelpFor(row);
    }
    // A setting read at start: say so once it differs from what the game started with.
    if (tRow.bRestart)
    {
        const bool changed = strcmp(tRow.szKind, "set") == 0
                                 ? sSetIndex(tRow, d3_mod_str(tRow.szName)) != sSetIndex(tRow, d3_mod_start_str(tRow.szName))
                                 : sRowOn(tRow, false) != sRowOn(tRow, true);
        if (changed)
        {
            ImGui::TextDisabled("    takes effect when the game restarts");
        }
    }
    ImGui::PopID();
}

void DrawPage(const Page & page)
{
    int index = 0;
    for (const Row & row : page.rows)
    {
        switch (row.kind)
        {
        case Row::TEXT:
            ImGui::Spacing();
            ImGui::SeparatorText(row.label.c_str());
            break;
        case Row::SETTING:
            DrawSetting(row, index);
            break;
        case Row::BUTTON:
            ImGui::PushID(index);
            if (ImGui::Button(row.label.c_str()))
            {
                RunButton(row.command);
            }
            HelpFor(row);
            ImGui::PopID();
            break;
        }
        index++;
    }
}

}  // namespace

void D3OverlayMenu(bool & open)
{
    // Opened again (no frame drawn last time): read the menu files, which may have changed.
    static int s_lastFrame = -10;
    if (ImGui::GetFrameCount() != s_lastFrame + 1)
    {
        WriteExample();
        Load();
    }
    s_lastFrame = ImGui::GetFrameCount();

    const ImGuiIO & io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.6f, io.DisplaySize.y * 0.72f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Mods  (F10, or the controller's two middle buttons, closes)###overlay", nullptr, ImGuiWindowFlags_NoCollapse))
    {
        ImGui::End();
        return;
    }
    g_help.clear();
    const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing() * 3.2f;

    // The pages down the left; the chosen page's rows on the right. The keys and the controller
    // move only through the rows: Left / Right (or L1 / R1) change the page and put the cursor on
    // its first row. The list is for the mouse. (ImGui's own move between the two lists lost
    // the cursor at the list's edge, so the list takes no part in it.)
    static bool s_focusRows;
    static bool s_onButtons;  // the cursor was on the bottom buttons last frame: Left / Right move along them
    const bool listOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) || ImGui::IsAnyItemActive();
    const int pages = static_cast<int>(g_pages.size());
    if (!listOpen && pages > 0)
    {
        const bool sideways = !s_onButtons;
        const bool previous = ImGui::IsKeyPressed(ImGuiKey_GamepadL1) ||
                              (sideways && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft) ||
                                            ImGui::IsKeyPressed(ImGuiKey_LeftArrow)));
        const bool next = ImGui::IsKeyPressed(ImGuiKey_GamepadR1) ||
                          (sideways && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight) ||
                                        ImGui::IsKeyPressed(ImGuiKey_RightArrow)));
        if (previous || next)
        {
            g_page = (g_page + (next ? 1 : pages - 1)) % pages;
            s_focusRows = true;
        }
    }
    ImGui::BeginChild("pages", ImVec2(ImGui::GetContentRegionAvail().x * 0.24f, -footer), ImGuiChildFlags_Borders);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    for (size_t i = 0; i < g_pages.size(); i++)
    {
        if (i == g_builtIn && i > 0)
        {
            ImGui::SeparatorText("Menu files");
        }
        if (ImGui::Selectable((g_pages[i].name + "##" + std::to_string(i)).c_str(), g_page == static_cast<int>(i)))
        {
            g_page = static_cast<int>(i);
            s_focusRows = true;  // the list can't hold the cursor, so the keys carry on in the rows
        }
        if (g_page == static_cast<int>(i) && s_focusRows)
        {
            ImGui::SetScrollHereY();
        }
    }
    ImGui::PopItemFlag();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("rows", ImVec2(0, -footer), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    if (s_focusRows)
    {
        ImGui::SetScrollY(0);
        // Forget the item the cursor was on first: if it is one of the buttons below, drawing it
        // later this frame would pull the cursor back out of the rows.
        GImGui->NavId = 0;
        ImGui::SetKeyboardFocusHere();  // the page's first setting or button
        ImGui::SetNavCursorVisible(true);  // after a mouse click too, so confirm works at once
        s_focusRows = false;
    }
    if (g_page >= 0 && g_page < static_cast<int>(g_pages.size()))
    {
        DrawPage(g_pages[g_page]);
    }
    for (const std::string & p : g_problems)
    {
        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "Menu file %s", p.c_str());
    }
    ImGui::EndChild();

    // The help line, then the buttons.
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("%s", g_help.empty() ? "Left and Right (or L1 and R1) change page. The confirm button chooses, back closes."
                                                : g_help.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - ImGui::GetFrameHeightWithSpacing() - ImGui::GetStyle().WindowPadding.y * 0.5f);
    s_onButtons = false;
    if (ImGui::Button("Reload menu files"))
    {
        Load();
    }
    s_onButtons |= ImGui::IsItemFocused();
    ImGui::SameLine();
    const bool asking = g_restartAskedAt > 0 && ImGui::GetTime() - g_restartAskedAt < 5;
    if (ImGui::Button(asking ? "Press again to restart" : "Restart now"))
    {
        if (asking)
        {
            d3_request_restart();
        }
        else
        {
            g_restartAskedAt = ImGui::GetTime();
        }
    }
    s_onButtons |= ImGui::IsItemFocused();
    ImGui::SameLine();
    if (ImGui::Button("Close"))
    {
        open = false;
    }
    s_onButtons |= ImGui::IsItemFocused();
    ImGui::End();
}
