// The Mods menu: the developer "designer menu" (F8, or Mods on the main menu), included at the
// end of a patched copy of X/Client/UserInterface/Console/UIConsoleDesignerMenu.cpp, so it sees
// the file's own classes.
//
// The release keeps the menu's layout (ConsoleDesignerMenu), its screen set and the code that
// opens it and handles the buttons, but the linker dropped what nothing called: the globals'
// constructor, the list data sources' item code and the lists of entries, and every command
// the entries ran (ProcessCompoundCommands splits its text and does nothing with it). This
// file supplies those. The entry lists are ours: the original ones are gone. Its six pages are
// the mods' settings (src/compat/d3_mod_settings.h) and the cheats:
//   Cheats            the Character page's three lists
//   Quests            the game's own quest page, filled from game data
//   Gameplay          the Game page's list
//   Picture           the Console page's list
//   World and events  the Quick Options page: events on the left, season themes on the right
//   Music             the game's own music page
//
// An entry's command goes to D3ModDesignerCommand. Settings rows show the setting's value
// and change it, kept in <save>/mods.txt:
//   "set <name> <value>|<value>|..."  steps to the next value; a value may carry a label
//                                     after "=" ("-1=60 (Switch)")
//   "on <name>"                       turns a setting on (1) or off (0)
//   "item <name> <item>"              adds or removes one item of a comma-separated list
// The command word may end in "*" for a setting that takes effect at the next start (the row
// says so when it has changed) and "!" for one whose items are saved with heroes (turning it
// off asks for a second press). "cheat <line>" runs a cheats command (src/mods/cheats.cpp),
// "theme <request>" switches the season theme (src/mods/theme.cpp); anything else (the
// Quest and Music pages' original console commands) is only logged.

#include "X/Client/CPlayer.h"
#include "X/Common/ActorCommonData.h"
#include "X/Client/UserInterface/Console/ControllerActions.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void D3ModCheatsQueue(const char *);    // src/mods/cheats.cpp
void D3ModThemeRequest(const char *);   // src/mods/theme.cpp
extern UIID UIDLG_CONSOLEDESIGNERMENU_CHARACTER;  // X/Client/UserInterface/UIGlobals.cpp
extern UIID UIDLG_CONSOLEDESIGNERMENU_GAME;
extern UIID UIDLG_CONSOLEDESIGNERMENU_CONSOLE;
extern UIID UIDLG_CONSOLEDESIGNERMENU_QUICKOPTIONS;
namespace UIConsoleDesignerMenu {

// A settings command, split up: its kind ("set", "on" or "item"), flags, setting and argument.
struct D3ModRow
{
    char szKind[8];
    bool bRestart, bSaved;
    char szName[48];
    const char * szArg;
};

static bool sParseRow(LPCSTR szCommand, D3ModRow & tRow)
{
    memset(&tRow, 0, sizeof tRow);
    int n = 0;
    while (szCommand[n] && szCommand[n] != ' ' && szCommand[n] != '*' && szCommand[n] != '!' && n < 7)
    {
        tRow.szKind[n] = szCommand[n];
        n++;
    }
    if (strcmp(tRow.szKind, "set") != 0 && strcmp(tRow.szKind, "on") != 0 && strcmp(tRow.szKind, "item") != 0)
    {
        return false;
    }
    for (; szCommand[n] == '*' || szCommand[n] == '!'; n++)
    {
        (szCommand[n] == '*' ? tRow.bRestart : tRow.bSaved) = true;
    }
    while (szCommand[n] == ' ')
    {
        n++;
    }
    int i = 0;
    while (szCommand[n] && szCommand[n] != ' ' && i < (int)sizeof(tRow.szName) - 1)
    {
        tRow.szName[i++] = szCommand[n++];
    }
    tRow.szArg = szCommand[n] == ' ' ? szCommand + n + 1 : szCommand + n;
    return true;
}

// The <nIndex>th value of a set row ("value=label|..."), into szValue and szLabel; false past the end.
static bool sSetValue(const char * szArg, int nIndex, char * szValue, char * szLabel, size_t nSize)
{
    for (int i = 0; ; i++)
    {
        const char * szEnd = strchr(szArg, '|');
        size_t nLen = szEnd ? (size_t)(szEnd - szArg) : strlen(szArg);
        if (i == nIndex)
        {
            const char * szEq = (const char *)memchr(szArg, '=', nLen);
            size_t nValue = szEq ? (size_t)(szEq - szArg) : nLen;
            snprintf(szValue, nSize, "%.*s", (int)nValue, szArg);
            if (szEq)
            {
                snprintf(szLabel, nSize, "%.*s", (int)(nLen - nValue - 1), szEq + 1);
            }
            else
            {
                snprintf(szLabel, nSize, "%.*s", (int)nValue, szArg);
            }
            return true;
        }
        if (!szEnd)
        {
            return false;
        }
        szArg = szEnd + 1;
    }
}

// Which of a set row's values the setting has (unset, "-" and "0" count as the same), or 0.
static int sSetIndex(const D3ModRow & tRow, const char * szCurrent)
{
    char szValue[64], szLabel[64];
    for (int i = 0; sSetValue(tRow.szArg, i, szValue, szLabel, sizeof szValue); i++)
    {
        const bool bEmpty = !*szCurrent || strcmp(szCurrent, "-") == 0 || strcmp(szCurrent, "0") == 0;
        const bool bValueEmpty = !*szValue || strcmp(szValue, "-") == 0 || strcmp(szValue, "0") == 0;
        if (strcasecmp(szValue, szCurrent) == 0 || (bEmpty && bValueEmpty))
        {
            return i;
        }
    }
    return 0;
}

static const char * sgszConfirm;   // a saved-with-heroes setting asked once to turn off
static time_t sgtConfirm;

static bool sRowOn(const D3ModRow & tRow, bool bStart)
{
    if (strcmp(tRow.szKind, "item") == 0)
    {
        return (bStart ? d3_mod_start_has(tRow.szName, tRow.szArg) : d3_mod_has(tRow.szName, tRow.szArg)) != 0;
    }
    return (bStart ? d3_mod_start_on(tRow.szName) : d3_mod_on(tRow.szName)) != 0;
}

extern "C" __attribute__((weak)) void d3_present_size(int * width, int * height);  // the renderer's

// The row's text: its label and the setting's value.
static void sRowText(const D3ModRow & tRow, LPCSTR szLabel, CRefString & sText)
{
    char szValue[64], szShown[64] = "";
    bool bChanged = false;
    if (strcmp(tRow.szKind, "set") == 0)
    {
        sSetValue(tRow.szArg, sSetIndex(tRow, d3_mod_str(tRow.szName)), szValue, szShown, sizeof szShown);
        bChanged = sSetIndex(tRow, d3_mod_str(tRow.szName)) != sSetIndex(tRow, d3_mod_start_str(tRow.szName));
    }
    else
    {
        snprintf(szShown, sizeof szShown, "%s", sRowOn(tRow, false) ? "on" : "off");
        bChanged = sRowOn(tRow, false) != sRowOn(tRow, true);
    }
    if (sgszConfirm && strcmp(sgszConfirm, tRow.szName) == 0 && time(NULL) - sgtConfirm < 5)
    {
        sText.Format("%s: press again to turn off; heroes holding its items will not load", szLabel);
        return;
    }
    // Render size also says the size actually drawn (#9): the window may show it smaller or larger.
    char szDrawn[48] = "";
    if (strcmp(tRow.szName, "render_size") == 0)
    {
        int nWidth = 0, nHeight = 0;
        if (d3_present_size)
        {
            d3_present_size(&nWidth, &nHeight);
        }
        if (nWidth > 0 && nHeight > 0)
        {
            snprintf(szDrawn, sizeof szDrawn, "  drawing at %dx%d", nWidth, nHeight);
        }
    }
    sText.Format("%s  [%s]%s%s", szLabel, szShown, szDrawn, tRow.bRestart && bChanged ? "  at the next start" : "");
}

static void sRefreshLists()
{
    static const UIID * const arLists[] = {&UIDLG_CONSOLEDESIGNERMENU_GAME_GAMELIST, &UIDLG_CONSOLEDESIGNERMENU_CONSOLE_CONSOLELIST,
                                           &UIDLG_CONSOLEDESIGNERMENU_QUICKOPTIONS_TOGGLELIST,
                                           &UIDLG_CONSOLEDESIGNERMENU_QUICKOPTIONS_ACTIONSLIST,
                                           &UIDLG_CONSOLEDESIGNERMENU_CHARACTER_RESETHEROLIST};
    for (const UIID * pid : arLists)
    {
        if (UI_TestID(*pid) && UI_GetWindowFromID(*pid).IsActive())
        {
            UI_GetConsoleListBoxFromID(*pid).RefreshVisibleItems();
        }
    }
}

// A settings row was chosen.
static void sRunRow(const D3ModRow & tRow)
{
    if (strcmp(tRow.szKind, "set") == 0)
    {
        char szValue[64], szLabel[64];
        int nNext = sSetIndex(tRow, d3_mod_str(tRow.szName)) + 1;
        if (!sSetValue(tRow.szArg, nNext, szValue, szLabel, sizeof szValue))
        {
            sSetValue(tRow.szArg, 0, szValue, szLabel, sizeof szValue);
        }
        d3_mod_set(tRow.szName, *szValue ? szValue : "-");
    }
    else
    {
        const bool bOn = sRowOn(tRow, false);
        if (bOn && tRow.bSaved && !(sgszConfirm && strcmp(sgszConfirm, tRow.szName) == 0 && time(NULL) - sgtConfirm < 5))
        {
            static char s_szConfirm[48];
            snprintf(s_szConfirm, sizeof s_szConfirm, "%s", tRow.szName);
            sgszConfirm = s_szConfirm;
            sgtConfirm = time(NULL);
            sRefreshLists();
            return;
        }
        sgszConfirm = NULL;
        if (strcmp(tRow.szKind, "item") == 0)
        {
            d3_mod_set_item(tRow.szName, tRow.szArg, !bOn);
        }
        else
        {
            d3_mod_set(tRow.szName, bOn ? "0" : "1");
        }
    }
    sRefreshLists();
}

static void D3ModDesignerCommand(LPCSTR szCommand)
{
    while (*szCommand == ' ')
    {
        szCommand++;
    }
    if (!*szCommand)
    {
        return;
    }
    D3ModRow tRow;
    if (sParseRow(szCommand, tRow))
    {
        sRunRow(tRow);
        return;
    }
    if (strncmp(szCommand, "cheat ", 6) == 0)
    {
        D3ModCheatsQueue(szCommand + 6);
        fprintf(stderr, "mods menu: %s\n", szCommand + 6);
        return;
    }
    if (strncmp(szCommand, "theme ", 6) == 0)
    {
        D3ModThemeRequest(szCommand + 6);
        fprintf(stderr, "mods menu: %s\n", szCommand);
        sRefreshLists();
        return;
    }
    fprintf(stderr, "mods menu: \"%s\" was a developer console command; this build has no console\n", szCommand);
}

// Rows: each list has its own row template in the layout, with one text control.
static UIControlSourceKey sRowKey(LPCSTR szTemplate)
{
    CRefString sKey;
    sKey.Format("ConsoleDesignerMenu:ConsoleDesignerMenu_main.LayoutRoot.%s", szTemplate);
    return UIControlSourceKey::Parse(sKey, -1, NULL, NULL);
}

static void sSetRow(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex, LPCSTR szTextChild, LPCSTR szText, BOOL bDim)
{
    UIID idText = UIIDCreateFromParent(idItemUI, szTextChild);
    if (!UI_TestID(idText))
    {
        return;
    }
    UIText & tText = UI_GetTextFromID(idText);
    tText.SetText(szText, FALSE);
    tText.SetTextColor(tListBox.GetSelectedIndex() == nIndex ? crgbaWhite : bDim ? crgbaGray : crgbaGold);
}

static void sSetCommandRow(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex, LPCSTR szTextChild,
                           const CRefString & sLabel, const CRefString & sCommand, BOOL bHasBeenSelected)
{
    CRefString sText;
    D3ModRow tRow;
    BOOL bDim = bHasBeenSelected;
    if (sParseRow(sCommand, tRow))
    {
        sRowText(tRow, sLabel, sText);
        bDim = FALSE;
    }
    else if (strncmp(sCommand, "theme ", 6) == 0)
    {
        const char * szTheme = d3_mod_str("theme");
        const bool bCurrent = strcmp(sCommand.str() + 6, "default") == 0 ? false : strcasecmp(sCommand.str() + 6, *szTheme ? szTheme : "off") == 0;
        sText.Format("%s%s", sLabel.str(), bCurrent ? "  [on]" : "");
        bDim = FALSE;
    }
    else
    {
        sText = sLabel;
    }
    sSetRow(tListBox, idItemUI, nIndex, szTextChild, sText, bDim);
}

static void sAdd(blz::vector<ConsoleCommandOption, blz::allocator<ConsoleCommandOption> > & arList, LPCSTR szText, LPCSTR szCommand)
{
    ConsoleCommandOption tOption;
    tOption.m_displayText = szText;
    tOption.m_command = szCommand;
    arList.push_back(tOption);
}

// Every list draws its rows the same way.
#define D3_DESIGNER_ROWS(Class, Items, Template, TextChild)                                                       \
    UIControlSourceKey Class::GetSourceKeyForItem(const int32) const { return sRowKey(Template); }               \
    void Class::InitializeItemUI(const UIConsoleListBox &, const UIID &, const int32) {}                          \
    void Class::UpdateItemUI(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex)       \
    {                                                                                                             \
        sSetCommandRow(tListBox, idItemUI, nIndex, TextChild, Items[nIndex].m_displayText, Items[nIndex].m_command, \
                       Items[nIndex].bHasBeenSelected);                                                           \
    }

MenuOptionItem::MenuOptionItem()
    : m_eMenu(MENU_CHARACTER)
{
}

MultipleTypeOption::MultipleTypeOption()
    : m_bCloseOnSelect(FALSE), bToggledOn(FALSE), bHasBeenSelected(FALSE), eType(TEXT), eID(OTHER)
{
}

MainMenuListDataSource::MainMenuListDataSource() {}
int32 MainMenuListDataSource::GetNumItems() const { return NUM_MENUS; }
UIControlSourceKey MainMenuListDataSource::GetSourceKeyForItem(const int32) const { return sRowKey("MenuDialog.MenuOptionsList.MenuOptionsItem"); }
void MainMenuListDataSource::InitializeItemUI(const UIConsoleListBox &, const UIID &, const int32) {}
void MainMenuListDataSource::UpdateItemUI(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex)
{
    sSetRow(tListBox, idItemUI, nIndex, ".MenuOptionName", m_menuOptionItems[nIndex].m_displayText, FALSE);
}
void MainMenuListDataSource::Initialize()
{
    // In MainMenus order, which OnButton1's switch follows.
    const UIID * arIDs[NUM_MENUS] = {&UIDLG_CONSOLEDESIGNERMENU_CHARACTER, &UIDLG_CONSOLEDESIGNERMENU_QUEST,
                                     &UIDLG_CONSOLEDESIGNERMENU_GAME, &UIDLG_CONSOLEDESIGNERMENU_CONSOLE,
                                     &UIDLG_CONSOLEDESIGNERMENU_QUICKOPTIONS, &UIDLG_CONSOLEDESIGNERMENU_GAME};  // Music uses the Game page's list
    static LPCSTR const arNames[NUM_MENUS] = {"Cheats", "Quests", "Gameplay", "Picture", "World and events", "Music"};
    for (int32 i = 0; i < NUM_MENUS; i++)
    {
        m_menuOptionItems[i].m_menuID = *arIDs[i];
        m_menuOptionItems[i].m_eMenu = (MainMenus)i;
        m_menuOptionItems[i].m_displayText = arNames[i];
    }
}

// ---- Cheats (the Character page) ----

CharacterResetHeroListDataSource::CharacterResetHeroListDataSource() {}
D3_DESIGNER_ROWS(CharacterResetHeroListDataSource, m_consoleCommandOptionItems, "Character.CharacterResetList.CharacterResetListItem", ".CharacterResetName")
void CharacterResetHeroListDataSource::Initialize()
{
    sAdd(m_consoleCommandOptionItems, "Level 70", "cheat level 70");
    sAdd(m_consoleCommandOptionItems, "Unlock Kanai's Cube", "cheat cube");
    sAdd(m_consoleCommandOptionItems, "Greater Rift 150 unlocked", "cheat rifts 150");
    sAdd(m_consoleCommandOptionItems, "Cheat keys F1 to F3", "on cheats");
}

CharacterFollowerListDataSource::CharacterFollowerListDataSource() {}
D3_DESIGNER_ROWS(CharacterFollowerListDataSource, m_consoleCommandOptionItems, "Character.CharacterFollowerList.CharacterFollowerListItem", ".CharacterFollowerName")
void CharacterFollowerListDataSource::Initialize()
{
    sAdd(m_consoleCommandOptionItems, "Spawn Rime (ice Morlu)", "cheat spawn X1_LR_Boss_MorluSpellcaster_Ice boss");
    sAdd(m_consoleCommandOptionItems, "Spawn a champion pack", "cheat spawn X1_LR_Boss_MorluSpellcaster_Ice champion");
    sAdd(m_consoleCommandOptionItems, "Spawn a rare", "cheat spawn X1_LR_Boss_MorluSpellcaster_Ice rare");
    sAdd(m_consoleCommandOptionItems, "Go to the dueling world", "cheat brawl");
}

CharacterBoostOptionsListDataSource::CharacterBoostOptionsListDataSource() {}
D3_DESIGNER_ROWS(CharacterBoostOptionsListDataSource, m_consoleCommandOptionItems, "Character.CharacterBoostList.CharacterBoostListItem", ".CharacterBoostName")
void CharacterBoostOptionsListDataSource::Initialize()
{
    sAdd(m_consoleCommandOptionItems, "+100 Paragon", "cheat paragon 100");
    sAdd(m_consoleCommandOptionItems, "+10,000,000 Gold", "cheat gold 10000000");
    sAdd(m_consoleCommandOptionItems, "5 Act I Horadric Caches", "cheat cache 1 5");
    sAdd(m_consoleCommandOptionItems, "5 Act V Horadric Caches", "cheat cache 5 5");
}

int32 QuestListDataSource::GetNumItems() const { return m_menuOptions.size(); }
UIControlSourceKey QuestListDataSource::GetSourceKeyForItem(const int32) const { return sRowKey("Quest.QuestList.QuestListItem"); }
void QuestListDataSource::InitializeItemUI(const UIConsoleListBox &, const UIID &, const int32) {}
void QuestListDataSource::UpdateItemUI(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex)
{
    sSetRow(tListBox, idItemUI, nIndex, ".QuestName", m_menuOptions[nIndex].m_displayName, FALSE);
}

// The console page's selector rows (voice chat and the like) are not used.
int32 SelectorDataSource::GetNumItems() const { return 0; }
UIControlSourceKey SelectorDataSource::GetSourceKeyForItem(const int32) const { return sRowKey("Console.ConsoleList.SelectorItem.SelectorTemplate"); }
void SelectorDataSource::InitializeItemUI(const UIConsoleSelector &, const UIID &, const int32) {}
void SelectorDataSource::UpdateItemUI(const UIConsoleSelector &, const UIID &, const int32) {}

// ---- Picture (the Console page) ----

UIControlSourceKey ConsoleListDataSource::GetSourceKeyForItem(const int32) const { return sRowKey("Console.ConsoleList.ConsoleItem"); }
void ConsoleListDataSource::InitializeItemUI(const UIConsoleListBox &, const UIID &, const int32) {}
void ConsoleListDataSource::UpdateItemUI(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex)
{
    const MultipleTypeOption & tOption = m_MultipleTypeItems[nIndex];
    sSetCommandRow(tListBox, idItemUI, nIndex, ".ConsoleName", tOption.m_displayText, tOption.m_command, tOption.bHasBeenSelected);
}

static const char * const sgarPicture[][2] = {
    {"Frame counter", "on fps"},
    {"Frame cap", "set fps_cap -1=60 (Switch)|30|120|0=none"},
    {"Vsync", "on vsync"},
    {"Sharpen", "item graphics Sharpen"},
    {"Look", "set filter_look none|vivid|gritty|noir|sepia|warm|cold|bleach"},
    {"Look strength", "set filter_strength 1|0.75|0.5|0.25"},
    {"Vignette", "set filter_vignette 0=off|0.5|1"},
    {"Film grain", "set filter_grain 0=off|0.5|1"},
    {"Colour fringing", "set filter_fringe 0=off|0.5|1"},
    {"Scanlines", "set filter_crt 0=off|0.5|1"},
    {"Pixel art", "set filter_pixel 0=off|2|4|8"},
    {"Tilt-shift", "set filter_tiltshift 0=off|0.5|1"},
    {"Ambient occlusion", "set filter_ao 0=off|0.5|1"},
    {"Fog", "set filter_fog 0=off|0.5|1"},
    {"Outlines", "set filter_outline 0=off|0.5|1"},
    {"Darkening of Tristram look", "on filter_retro"},
    {"MetalFX upscaling", "on filter_upscale"},
    {"Render size", "set* render_size 1600x900|1920x1080|2560x1440|3840x2160"},
    {"Anisotropic filtering", "item* graphics Anisotropic"},
    {"Sharper textures", "item* graphics TextureDetail"},
    {"Sharper shadows", "item* graphics Shadows"},
    {"Reflections", "item* graphics Reflections"},
    {"Controller buttons", "set* controller_icons Switch|Auto|Xbox|PlayStation"},
    {"LAN co-op", "on* lan"},
};

// ---- Gameplay (the Game page) ----

GameListDataSource::GameListDataSource() {}
D3_DESIGNER_ROWS(GameListDataSource, m_consoleCommandOptionItems, "Game.GameList.GameItem", ".GameName")
void GameListDataSource::Initialize()
{
    static const char * const arRows[][2] = {
        {"Run speed", "set run_speed 1|1.5|2|3"},
        {"Camera distance", "set camera_distance 1|1.25|1.5|2"},
        {"Chase camera on F4", "on chase_camera"},
        {"Mouse", "on mouse"},
        {"Instant Town Portal", "item qol InstantPortal"},
        {"Instant identify", "item qol InstantIdentify"},
        {"Instant crafting", "item qol InstantCraft"},
        {"Free Kanai's Cube recipes", "item qol FreeCube"},
        {"Gem upgrades always succeed", "item qol GemUpgrade"},
        {"Gem upgrades go to rank 150", "item qol GemMax"},
        {"Any gem in any socket", "item qol AnySocket"},
        {"Any armour slot", "item qol AnySlot"},
        {"Two of a unique item", "item qol NoUniqueEquip"},
        {"Pick up legendaries", "item qol AutoPickup"},
        {"No achievement banners", "item qol NoAchievementPopups"},
        {"No autosave notice", "item qol NoAutosaveNotice"},
        {"Ancient items", "set ancients -=the game's|NoPrimals=no primals|None=none|Ancient=all ancient|Primal=all primal"},
        {"World drops roll at level", "set item_level 0=the area's|60|65|70"},
        {"Torment items on any difficulty", "item loot NoTormentGate"},
        {"No drop restrictions", "item loot NoRestrictions"},
        {"Kadala sells legendaries", "item loot KadalaLegendaries"},
        {"Challenge rifts", "set challenge -=off|rotate"},
        {"PlayStation exclusives", "on exclusives"},
        {"PvP matches and Griffyth", "on pvp"},
        {"Deckard Cain's gems", "on*! vendor"},
        {"Kanai's Cube corruption", "on*! corrupt"},
        {"Developer keys F5 to F7 and F9", "on dev_tools"},
    };
    for (size_t i = 0; i < sizeof(arRows) / sizeof(arRows[0]); i++)
    {
        sAdd(m_consoleCommandOptionItems, arRows[i][0], arRows[i][1]);
    }
}

// ---- World and events (the Quick Options page) ----

QuickToggleListDataSource::QuickToggleListDataSource() {}
int32 QuickToggleListDataSource::GetNumItems() const { return m_consoleCommandOptionItems.size(); }
D3_DESIGNER_ROWS(QuickToggleListDataSource, m_consoleCommandOptionItems, "QuickOptions.QuickOptionsToggleList.QuickOptionsToggleListItem", ".QuickOptionsToggleName")
void QuickToggleListDataSource::Initialize()
{
    sAdd(m_consoleCommandOptionItems, "Season", "set* season 0=off|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|35|36|37");
    sAdd(m_consoleCommandOptionItems, "World boss", "item events WorldBoss");
    sAdd(m_consoleCommandOptionItems, "World boss every", "set world_boss_minutes 10=10 minutes|15=15 minutes|30=30 minutes|5=5 minutes");
    sAdd(m_consoleCommandOptionItems, "Double blood shards", "item events DoubleBloodShards");
    sAdd(m_consoleCommandOptionItems, "Double rift keystones", "item events DoubleRiftKeystones");
    sAdd(m_consoleCommandOptionItems, "Secret areas", "item events SecretAreas");
    sAdd(m_consoleCommandOptionItems, "Anniversary event", "item* events Anniversary");
    sAdd(m_consoleCommandOptionItems, "Cow level", "item* events CowLevel");
}

QuickActionsListDataSource::QuickActionsListDataSource() {}
D3_DESIGNER_ROWS(QuickActionsListDataSource, m_consoleCommandOptionItems, "QuickOptions.QuickOptionsActionsList.QuickOptionsActionsListItem", ".QuickOptionsActionsName")
void QuickActionsListDataSource::Initialize()
{
    // Season themes (src/mods/theme.cpp): the first season of each, and off.
    static LPCSTR const arThemes[][2] = {
        {"Theme: off", "theme off"},
        {"Theme: the build's", "theme default"},
        {"Theme: the season's", "theme Season"},
        {"14: double goblins", "theme 14"},
        {"15: double bounty caches", "theme 15"},
        {"16: Royal Grandeur", "theme 16"},
        {"17: Legacy of Nightmares", "theme 17"},
        {"18: Triune's Will", "theme 18"},
        {"19: Pandemonium", "theme 19"},
        {"20: Kanai's powers", "theme 20"},
        {"21: Trials of the Tempests", "theme 21"},
        {"22: shadow clones, 4th cube slot", "theme 22"},
        {"24: ethereal items", "theme 24"},
        {"25: soul shards", "theme 25"},
        {"26: swarm rifts", "theme 26"},
        {"27: sanctified items", "theme 27"},
        {"28: Altar of Rites", "theme 28"},
        {"29: nesting portals", "theme 29"},
    };
    for (size_t i = 0; i < sizeof(arThemes) / sizeof(arThemes[0]); i++)
    {
        sAdd(m_consoleCommandOptionItems, arThemes[i][0], arThemes[i][1]);
    }
}

MusicListDataSource::MusicListDataSource() {}
int32 MusicListDataSource::GetNumItems() const { return m_musicOptionItems.size(); }
D3_DESIGNER_ROWS(MusicListDataSource, m_musicOptionItems, "Game.GameList.GameItem", ".GameName")
void MusicListDataSource::Initialize() {}

DesignerMenuGlobals::DesignerMenuGlobals()
    : m_eCurrentMenu(MENU_CHARACTER), m_consoleMenuSelectionId(0), m_gameMenuSelectionId(0), m_quickToggleMenuSelectionId(0),
      m_quickActionsMenuSelectionId(0), m_characterResetHeroMenuSelectionId(0), m_characterFollowersMenuSelectionId(0),
      m_characterBoostOptionsMenuSelectionId(0), m_musicMenuSelectionId(0), eCurrentQuestMenu(QuestMenus_Main), questDifficulty(0),
      questAct(0), bMusicChoosingCategory(FALSE), tStickFilter(::Console::GetDefaultStickInputFilter(::Console::FILTER_DIRECTIONAL)),
      bReseed(FALSE)
{
    listDataMainMenu.Initialize();
    listDataGameMenu.Initialize();
    listDataQuickToggleMenu.Initialize();
    listDataQuickActionsMenu.Initialize();
    listDataCharacterResetHeroMenu.Initialize();
    listDataCharacterFollowerMenu.Initialize();
    listDataCharacterBoostOptionsMenu.Initialize();
    listDataMusicMenu.Initialize();
    for (size_t i = 0; i < sizeof(sgarPicture) / sizeof(sgarPicture[0]); i++)
    {
        MultipleTypeOption tOption;
        tOption.m_displayText = sgarPicture[i][0];
        tOption.m_command = sgarPicture[i][1];
        listDataConsoleMenu.m_MultipleTypeItems.push_back(tOption);
    }
    m_selectedMenu = UIDLG_CONSOLEDESIGNERMENU_CHARACTER;
    m_currentMenu = UIDLG_CONSOLEDESIGNERMENU_MAINMENU;
}

DesignerMenuGlobals::~DesignerMenuGlobals() {}

// F8 (src/mods/dev.cpp) and the main menu's Mods entry: open the menu, or close it.
void D3ModToggle(int32 nControllerIndex)
{
    if (!sgptDesignerMenuGlobals)
    {
        sgptDesignerMenuGlobals = new DesignerMenuGlobals;
    }
    // Not before the game's screens are loaded (the intro): looking the menu up then fails a
    // check in the game.
    if (!UI_TestID(UIDLG_CONSOLEDESIGNERMENU))
    {
        fprintf(stderr, "mods menu: not ready yet\n");
        return;
    }
    if (UI_GetWindowFromID(UIDLG_CONSOLEDESIGNERMENU).IsActive())
    {
        ::Console::Screens::CloseScreenSet(TRUE, FALSE);
        fprintf(stderr, "mods menu: closed\n");
    }
    else
    {
        // From the pause menu: close it first, and its button hints with it.
        if (::Console::Screens::IsScreenSetOpen())
        {
            ::Console::Screens::CloseScreenSet(TRUE, TRUE);
        }
        ::Console::Screens::GetActionManager().ClearAllActions();
        ::Console::Screens::TryOpenToScreen(::Console::Screens::DESIGNER_MENU_SCREEN_SET, 0, nControllerIndex, FALSE);
        ::Console::Screens::GetActionManager().ClearAllActions();
        ::Console::Screens::UpdateButtonLegendText();
        fprintf(stderr, "mods menu: opened\n");
    }
}

}  // namespace UIConsoleDesignerMenu

// The menus' Mods entries (UIConsoleMainMenu.cpp and UIConsolePause.cpp, patched by
// cmake/DecompSources.cmake). The menu opens a few frames later, once the menu the entry was
// on has closed: opened at once, the pause menu's button hints stay on the screen.
static int sgnOpenFrames, sgnOpenController;

extern "C" void d3_mod_open_menu(int nControllerIndex)
{
    sgnOpenController = nControllerIndex;
    sgnOpenFrames = 10;
}

extern "C" int d3_mod_menu_ready(void)
{
    return UI_TestID(UIDLG_CONSOLEDESIGNERMENU) ? 1 : 0;
}

// Each frame (D3ModDevToolsUpdate, src/mods/dev.cpp).
void D3ModMenuUpdate()
{
    if (sgnOpenFrames > 0 && --sgnOpenFrames == 0)
    {
        UIConsoleDesignerMenu::D3ModToggle(sgnOpenController);
    }
}
