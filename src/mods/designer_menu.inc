// The Mods menu: the developer "designer menu" (F8, or Mods on the main menu), included at the
// end of a patched copy of X/Client/UserInterface/Console/UIConsoleDesignerMenu.cpp, so it sees
// the file's own classes.
//
// The release keeps the menu's layout (ConsoleDesignerMenu), its screen set and the code that
// opens it and handles the buttons, but the linker dropped what nothing called: the globals'
// constructor, the list data sources' item code and the lists of entries, and every command
// the entries ran (ProcessCompoundCommands splits its text and does nothing with it). This
// file supplies those. The entry lists are ours: the original ones are gone. The mods'
// settings (src/compat/d3_mod_settings.h) are pages of the game's Options menu
// (options_page.inc); this menu keeps what is not a setting:
//   Cheats         the Character page's three lists
//   Quests         the game's own quest page, filled from game data
//   Season themes  the Game page's list
//   Music          the game's own music page
// The Console (Picture) and Quick Options (World and events) pages' lists are still filled
// with their settings rows, but no entry opens them.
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
// "theme <request>" switches the season theme (src/mods/theme.cpp), "hideout builder" opens the
// hideout's builder (src/mods/hideout_builder.cpp); anything else (the
// Quest and Music pages' original console commands) is only logged.

#include "X/Client/CPlayer.h"
#include "X/Common/ActorCommonData.h"
#include "X/Client/UserInterface/Console/ControllerActions.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void D3ModCheatsQueue(const char *);    // src/mods/cheats.cpp
const char * D3ModZoneTitle(int) __attribute__((weak));  // src/mods/hideout.cpp, built in with Loose Files
void D3ModThemeRequest(const char *);   // src/mods/theme.cpp
bool D3ModThemeHas(const char *);       // src/mods/theme.cpp
void D3ModHideoutBuilderOpen() __attribute__((weak));  // src/mods/hideout_builder.cpp, built in with Loose Files
extern UIID UIDLG_CONSOLEDESIGNERMENU_CHARACTER;  // X/Client/UserInterface/UIGlobals.cpp
extern UIID UIDLG_CONSOLEDESIGNERMENU_GAME;
extern UIID UIDLG_CONSOLEDESIGNERMENU_CONSOLE;
extern UIID UIDLG_CONSOLEDESIGNERMENU_QUICKOPTIONS;
#include "mod_rows.h"  // the settings rows and how they are read, shared with options_page.inc
namespace UIConsoleDesignerMenu {

using namespace D3ModRows;

static const char * sgszConfirm;   // a saved-with-heroes setting asked once to turn off
static time_t sgtConfirm;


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
            sSetItem(tRow, !bOn);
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
    if (strcmp(szCommand, "hideout builder") == 0 && D3ModHideoutBuilderOpen)
    {
        ::Console::Screens::CloseScreenSet(TRUE, FALSE);
        D3ModHideoutBuilderOpen();
        fprintf(stderr, "mods menu: %s\n", szCommand);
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
        // A theme's row is on while all its buffs are; the list rows while the setting is that word.
        const char * szTheme = d3_mod_str("theme");
        const char * szRow = sCommand.str() + 6;
        const bool bCurrent = *szRow == '+' ? D3ModThemeHas(szRow + 1)
                              : strcmp(szRow, "default") == 0 ? false
                              : strcasecmp(szRow, *szTheme ? szTheme : "off") == 0;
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
// The pages on the menu: the settings pages (Gameplay, Picture, World and events) are the
// Options menu's "Mods:" pages now (options_page.inc), so only these are left.
static const struct { MainMenus eMenu; const UIID * pidDialog; LPCSTR szName; } sgarShownMenus[] = {
    {MENU_CHARACTER, &UIDLG_CONSOLEDESIGNERMENU_CHARACTER, "Cheats"},
    {MENU_QUEST, &UIDLG_CONSOLEDESIGNERMENU_QUEST, "Quests"},
    {MENU_GAME, &UIDLG_CONSOLEDESIGNERMENU_GAME, "Season themes"},
    {MENU_MUSIC, &UIDLG_CONSOLEDESIGNERMENU_GAME, "Music"},  // Music uses the Game page's list
};
static const int32 sgnShownMenus = (int32)(sizeof(sgarShownMenus) / sizeof(sgarShownMenus[0]));

int32 MainMenuListDataSource::GetNumItems() const { return sgnShownMenus; }
UIControlSourceKey MainMenuListDataSource::GetSourceKeyForItem(const int32) const { return sRowKey("MenuDialog.MenuOptionsList.MenuOptionsItem"); }
void MainMenuListDataSource::InitializeItemUI(const UIConsoleListBox &, const UIID &, const int32) {}
void MainMenuListDataSource::UpdateItemUI(const UIConsoleListBox & tListBox, const UIID & idItemUI, const int32 nIndex)
{
    sSetRow(tListBox, idItemUI, nIndex, ".MenuOptionName", m_menuOptionItems[nIndex].m_displayText, FALSE);
}
void MainMenuListDataSource::Initialize()
{
    // Each entry names its page (OnButton1's switch follows m_eMenu, not the position).
    for (int32 i = 0; i < sgnShownMenus; i++)
    {
        m_menuOptionItems[i].m_menuID = *sgarShownMenus[i].pidDialog;
        m_menuOptionItems[i].m_eMenu = sgarShownMenus[i].eMenu;
        m_menuOptionItems[i].m_displayText = sgarShownMenus[i].szName;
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
    if (d3_mod_start_on("hideout") && d3_mod_hideout_built)
    {
        sAdd(m_consoleCommandOptionItems, "Go to your hideout", "cheat hideout");
        sAdd(m_consoleCommandOptionItems, "Hideout builder", "hideout builder");
        for (int32 i = 0; D3ModZoneTitle && i < 5 && D3ModZoneTitle(i); i++)  // the waypoint maps have them all
        {
            CRefString sText, sCommand;
            sText.Format("Go to %s", D3ModZoneTitle(i));
            sCommand.Format("cheat zone %d", i + 1);
            sAdd(m_consoleCommandOptionItems, sText, sCommand);
        }
    }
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

// The rows are in src/mods/mod_rows.h (kD3ModVideoRows, kD3ModLooksRows, then the classes' rows such as
// kD3ModCrusaderRows), shared with the Options menu's pages.

// Season themes (src/mods/theme.cpp). The first three rows choose the whole list; each row
// after them is one theme, toggled on or off on its own, so several stack (issue 99). A
// theme that came back in later seasons has one row, with every season it was in.
static LPCSTR const sgarThemes[][2] = {
    {"Themes: all off", "theme off"},
    {"Themes: the build's", "theme default"},
    {"Themes: only the season's", "theme Season"},
    {"14: double goblins", "theme +DoubleGoblins"},
    {"15: double bounty caches", "theme +DoubleBountyBags"},
    {"16: Royal Grandeur", "theme +RoyalGrandeur"},
    {"17: Legacy of Nightmares", "theme +LegacyOfNightmares"},
    {"18: Triune's Will", "theme +TriunesWill"},
    {"19, 35: Pandemonium", "theme +Pandemonium"},
    {"20, 31, 37: Kanai's powers", "theme +KanaiPowers"},
    {"21: Trials of the Tempests", "theme +TrialsOfTempests"},
    {"22, 33: shadow clones, 4th cube slot", "theme +ShadowClones,FourthKanaisCubeSlot"},
    {"24, 32: ethereal items", "theme +EtherealItems"},
    {"25, 30, 36: soul shards", "theme +SoulShards"},
    {"26: swarm rifts", "theme +SwarmRifts"},
    {"27, 34: sanctified items", "theme +SanctifiedItems"},
    {"28: Altar of Rites", "theme +DarkAlchemy"},
    {"29: nesting portals", "theme +NestingPortals"},
};

// ---- Season themes (the Game page) ----

GameListDataSource::GameListDataSource() {}
D3_DESIGNER_ROWS(GameListDataSource, m_consoleCommandOptionItems, "Game.GameList.GameItem", ".GameName")
void GameListDataSource::Initialize()
{
    for (size_t i = 0; i < sizeof(sgarThemes) / sizeof(sgarThemes[0]); i++)
    {
        sAdd(m_consoleCommandOptionItems, sgarThemes[i][0], sgarThemes[i][1]);
    }
}

// ---- The Quick Options page: no longer on the menu, its settings being in Options ----

QuickToggleListDataSource::QuickToggleListDataSource() {}
int32 QuickToggleListDataSource::GetNumItems() const { return m_consoleCommandOptionItems.size(); }
D3_DESIGNER_ROWS(QuickToggleListDataSource, m_consoleCommandOptionItems, "QuickOptions.QuickOptionsToggleList.QuickOptionsToggleListItem", ".QuickOptionsToggleName")
void QuickToggleListDataSource::Initialize()
{
    for (size_t i = 0; i < sizeof(kD3ModWorldRows) / sizeof(kD3ModWorldRows[0]); i++)
    {
        sAdd(m_consoleCommandOptionItems, kD3ModWorldRows[i][0], kD3ModWorldRows[i][1]);
    }
}

QuickActionsListDataSource::QuickActionsListDataSource() {}
D3_DESIGNER_ROWS(QuickActionsListDataSource, m_consoleCommandOptionItems, "QuickOptions.QuickOptionsActionsList.QuickOptionsActionsListItem", ".QuickOptionsActionsName")
void QuickActionsListDataSource::Initialize()
{
    for (size_t i = 0; i < sizeof(sgarThemes) / sizeof(sgarThemes[0]); i++)
    {
        sAdd(m_consoleCommandOptionItems, sgarThemes[i][0], sgarThemes[i][1]);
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
    // The stick switches the Character and Quick pages' columns: without a delay it stepped
    // a column every frame it was held.
    tStickFilter.SetMinimumInputDelay(200);
    listDataMainMenu.Initialize();
    listDataGameMenu.Initialize();
    listDataQuickToggleMenu.Initialize();
    listDataQuickActionsMenu.Initialize();
    listDataCharacterResetHeroMenu.Initialize();
    listDataCharacterFollowerMenu.Initialize();
    listDataCharacterBoostOptionsMenu.Initialize();
    listDataMusicMenu.Initialize();
    for (size_t i = 0; i < sizeof(kD3ModVideoRows) / sizeof(kD3ModVideoRows[0]); i++)
    {
        MultipleTypeOption tOption;
        tOption.m_displayText = kD3ModVideoRows[i][0];
        tOption.m_command = kD3ModVideoRows[i][1];
        listDataConsoleMenu.m_MultipleTypeItems.push_back(tOption);
    }
    for (size_t i = 0; i < sizeof(kD3ModLooksRows) / sizeof(kD3ModLooksRows[0]); i++)
    {
        MultipleTypeOption tOption;
        tOption.m_displayText = kD3ModLooksRows[i][0];
        tOption.m_command = kD3ModLooksRows[i][1];
        listDataConsoleMenu.m_MultipleTypeItems.push_back(tOption);
    }
    for (size_t i = 0; i < sizeof(kD3ModCrusaderRows) / sizeof(kD3ModCrusaderRows[0]); i++)
    {
        MultipleTypeOption tOption;
        tOption.m_displayText = kD3ModCrusaderRows[i][0];
        tOption.m_command = kD3ModCrusaderRows[i][1];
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
