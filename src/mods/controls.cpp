// Controller button remapping (issue #39): which button uses the potion, target lock, Town
// Portal and the skill bar's skills, per player, from the Options menu's "Mods: Controls" page
// (src/mods/options_page.inc).
//
// The game reads these bindings from a control scheme (ControlSchemeDefinition,
// X/Client/Definitions/ControllerSchemeDefinition.cpp): SkillSlotBindings, PotionQuickUse,
// TownPortalBinding and TargetLockBinding. No player has a scheme of its own, so the file's
// defaults are used, which are the Switch's: potion on R, target lock on L. A patched copy of
// that file (cmake/DecompSources.cmake) asks D3ModControlsButton for each binding instead, so
// the game's own prompts (the potion's button on the HUD, the skill bar's and skills screen's
// buttons) and the PS4 data's Options > Controller screen follow. The menus' own buttons
// (confirm, back, tabs on the shoulders) are the scheme's other table, arBindings, and stay.
//
// The primary skill keeps the confirm button: the game also picks things up and talks with
// it, and asks for "the skill on that button" by number. The other eight actions share the
// other eight buttons they start on (the other three face buttons, the four shoulders and
// the d-pad's right): choosing a button for one gives that one's old button to whichever
// action had it, so each button still does one thing.
//
// Settings (mods.txt): controls (player one), controls_p2, controls_p3, controls_p4. A value
// is a layout, "switch" or "playstation", or a list such as "potion=lb,lock=lt,skill6=rb"
// over the "playstation" layout (or "switch:potion=...": the layout first). Buttons are named
// as on an Xbox pad in the Xbox scheme: a b x y lb rb lt rt right. Unset, the game's data
// picks: the Switch's layout with the Switch's data, the PlayStation/Xbox one with the PS4's.
// On touch screens the on-screen pad is player one's: its buttons are the pad's, so the
// layout applies to them as to a real pad.
#include "X/Sigma/RefString.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

bool D3ModNonSwitchData();  // src/mods/switch_pages.cpp
extern "C" int d3_controller_scheme(void);  // src/host/window.cpp

namespace {

enum { kPlayers = 4 };

// The actions, in the page's order. slot: the skill bar's slot (SkillSlotBindings), or -1.
// The skills are numbered as the game's controller screen numbers them.
enum Action { POTION, LOCK, PORTAL, SKILL2, SKILL3, SKILL4, SKILL5, SKILL6, kActions };
struct ActionInfo
{
    const char * szKey;
    const char * szLabel;
    int nSlot;
};
const ActionInfo kActionInfo[kActions] = {
    {"potion", "Health potion", -1},
    {"lock", "Target lock", -1},
    {"portal", "Town Portal", -1},
    {"skill2", "Skill 2", 4},
    {"skill3", "Skill 3", 3},
    {"skill4", "Skill 4", 2},
    {"skill5", "Skill 5", 5},
    {"skill6", "Skill 6", 1},
};

// The buttons they share, by the game's InputButton numbers, and their names.
const int kButtons[] = {1, 2, 3, 4, 5, 6, 7, 11};
enum { kButtonCount = sizeof kButtons / sizeof kButtons[0] };
struct ButtonName
{
    int nButton;
    const char * szKey;      // in mods.txt
    const char * szIcon;     // the game's picture, named the Xbox way as its prompts are
    const char * szSwitch, * szXbox, * szPlayStation;
    const char * szPs4Switch;  // the PS4's pad in the Switch scheme, where 0 is on the right
};
const ButtonName kNames[] = {
    {0, "a", "button1", "A", "A", "Cross", "Circle"},
    {1, "b", "button2", "B", "B", "Circle", "Cross"},
    {2, "x", "button3", "Y", "X", "Square", "Square"},
    {3, "y", "button4", "X", "Y", "Triangle", "Triangle"},
    {4, "lb", "l1", "L", "LB", "L1", "L1"},
    {5, "rb", "r1", "R", "RB", "R1", "R1"},
    {6, "lt", "l2", "ZL", "LT", "L2", "L2"},
    {7, "rt", "r2", "ZR", "RT", "R2", "R2"},
    {11, "right", "right", "D-pad right", "D-pad right", "D-pad right", "D-pad right"},
};

// The layouts. The Switch's is the game's own (ControllerSchemeDefinition.cpp's defaults).
// The PlayStation/Xbox one is the PS4 and Xbox One versions': potion on L1, target lock on
// L2, skills on R1 and R2.
enum Layout { LAYOUT_SWITCH, LAYOUT_PLAYSTATION, kLayouts };
const char * const kLayoutKeys[kLayouts] = {"switch", "playstation"};
const int kLayoutButtons[kLayouts][kActions] = {
    //  potion lock portal skill2 skill3 skill4 skill5 skill6
    {5, 4, 11, 1, 3, 2, 6, 7},
    {4, 6, 11, 1, 3, 2, 5, 7},
};

struct Player_
{
    unsigned nGeneration;  // of the settings it was read at, plus one
    int arButton[kActions];
};
Player_ sgarPlayers[kPlayers];

const char * SettingName(int nPlayer)
{
    static const char * const kNamesP[kPlayers] = {"controls", "controls_p2", "controls_p3", "controls_p4"};
    return kNamesP[nPlayer];
}

int DefaultLayout()
{
    return D3ModNonSwitchData() ? LAYOUT_PLAYSTATION : LAYOUT_SWITCH;
}

const ButtonName * NameByKey(const char * sz, size_t n)
{
    for (const ButtonName & t : kNames)
    {
        if (strlen(t.szKey) == n && strncasecmp(t.szKey, sz, n) == 0)
        {
            return &t;
        }
    }
    return NULL;
}

const ButtonName * NameOf(int nButton)
{
    for (const ButtonName & t : kNames)
    {
        if (t.nButton == nButton)
        {
            return &t;
        }
    }
    return NULL;
}

bool Shared(int nButton)
{
    for (int b : kButtons)
    {
        if (b == nButton)
        {
            return true;
        }
    }
    return false;
}

// Gives action a the button, and a's old button to the action that had it.
void Assign(int * arButton, int a, int nButton)
{
    for (int i = 0; i < kActions; i++)
    {
        if (i != a && arButton[i] == nButton)
        {
            arButton[i] = arButton[a];
        }
    }
    arButton[a] = nButton;
}

// Reads a setting's value ("playstation", "switch:potion=lb", "potion=lb,lock=lt").
void Parse(const char * szValue, int * arButton)
{
    int nLayout = DefaultLayout();
    const char * sz = szValue;
    for (int l = 0; l < kLayouts; l++)
    {
        const size_t n = strlen(kLayoutKeys[l]);
        if (strncasecmp(sz, kLayoutKeys[l], n) == 0 && (sz[n] == 0 || sz[n] == ':' || sz[n] == ','))
        {
            nLayout = l;
            sz += n;
            break;
        }
    }
    memcpy(arButton, kLayoutButtons[nLayout], sizeof(int) * kActions);
    while (*sz)
    {
        while (*sz == ':' || *sz == ',' || *sz == ' ')
        {
            sz++;
        }
        const char * szEq = strchr(sz, '=');
        if (!szEq)
        {
            break;
        }
        const char * szEnd = szEq + strcspn(szEq, ", ");
        for (int a = 0; a < kActions; a++)
        {
            if ((size_t)(szEq - sz) == strlen(kActionInfo[a].szKey) && strncasecmp(sz, kActionInfo[a].szKey, szEq - sz) == 0)
            {
                const ButtonName * ptName = NameByKey(szEq + 1, szEnd - szEq - 1);
                if (ptName && Shared(ptName->nButton))
                {
                    Assign(arButton, a, ptName->nButton);
                }
            }
        }
        sz = szEnd;
    }
}

const int * Buttons(int nPlayer)
{
    if (nPlayer < 0 || nPlayer >= kPlayers)
    {
        nPlayer = 0;
    }
    Player_ & t = sgarPlayers[nPlayer];
    const unsigned nGeneration = d3_mod_generation() + 1;
    if (t.nGeneration != nGeneration)
    {
        Parse(d3_mod_str(SettingName(nPlayer)), t.arButton);
        t.nGeneration = nGeneration;
    }
    return t.arButton;
}

// The value to save: a layout's name, or the layout with the buttons that differ from it.
void Save(int nPlayer, const int * arButton)
{
    int nBest = 0, nBestSame = -1;
    for (int l = 0; l < kLayouts; l++)
    {
        int nSame = 0;
        for (int a = 0; a < kActions; a++)
        {
            nSame += arButton[a] == kLayoutButtons[l][a];
        }
        if (nSame > nBestSame || (nSame == nBestSame && l == DefaultLayout()))
        {
            nBest = l;
            nBestSame = nSame;
        }
    }
    char szValue[256];
    int n = snprintf(szValue, sizeof szValue, "%s", kLayoutKeys[nBest]);
    char cSep = ':';
    for (int a = 0; a < kActions; a++)
    {
        if (arButton[a] != kLayoutButtons[nBest][a])
        {
            n += snprintf(szValue + n, sizeof szValue - n, "%c%s=%s", cSep, kActionInfo[a].szKey, NameOf(arButton[a])->szKey);
            cSep = ',';
        }
    }
    d3_mod_set(SettingName(nPlayer), szValue);
    fprintf(stderr, "controls: player %d = %s\n", nPlayer + 1, szValue);
}

// The button's name as the prompts show it: by the scheme, and in the Switch scheme from the
// PS4's data, by the PS4 pad's pictures that data draws.
const char * SchemeName(const ButtonName & t)
{
    const int nScheme = d3_controller_scheme();
    return nScheme == 1 ? t.szXbox : nScheme == 2 ? t.szPlayStation : D3ModNonSwitchData() ? t.szPs4Switch : t.szSwitch;
}

}  // namespace

// The patched ControllerSchemeDefinition.cpp: the button a player's binding is on.
// nController is the player's controller (the game's player number), or -1 for none (the
// first player's). nWhat: 0 potion, 1 target lock, 2 Town Portal, 10 + n skill slot n.
int D3ModControlsButton(int nController, int nWhat, int nDefault)
{
    const int * arButton = Buttons(nController);
    if (nWhat >= 0 && nWhat <= PORTAL)
    {
        return arButton[nWhat];
    }
    const int nSlot = nWhat - 10;
    for (int a = SKILL2; a < kActions; a++)
    {
        if (kActionInfo[a].nSlot == nSlot)
        {
            return arButton[a];
        }
    }
    return nDefault;  // the primary skill
}

// What a button does for a player, as the game's controller screen names it
// ("Console:ControllerLayoutPotion"), or NULL when it is not one of the shared buttons.
const char * D3ModControlsLayoutString(int nController, int nButton)
{
    static const char * const kStrings[kActions] = {
        "Console:ControllerLayoutPotion", "Console:ControllerLayoutLock", "Console:ControllerLayoutPortal",
        "Console:ControllerLayoutSkill2", "Console:ControllerLayoutSkill3", "Console:ControllerLayoutSkill4",
        "Console:ControllerLayoutSkill5", "Console:ControllerLayoutSkill6",
    };
    if (nButton == 0)
    {
        return "Console:ControllerLayoutSkill1";  // the primary skill, which doesn't move
    }
    const int * arButton = Buttons(nController);
    for (int a = 0; a < kActions; a++)
    {
        if (arButton[a] == nButton)
        {
            return kStrings[a];
        }
    }
    return NULL;
}

// For the Options page (src/mods/options_page.inc).
int D3ModControlsActions()
{
    return kActions;
}

const char * D3ModControlsActionLabel(int nAction)
{
    return kActionInfo[nAction].szLabel;
}

int D3ModControlsButtonCount()
{
    return kButtonCount;
}

// A button's name in a selector: the game's picture of it, then its name in the scheme.
void D3ModControlsButtonText(int nIndex, CRefString & sText)
{
    const ButtonName * ptName = NameOf(kButtons[nIndex]);
    sText.Format("{icon:%s,1.6} %s", ptName->szIcon, SchemeName(*ptName));
}

int D3ModControlsButtonIndex(int nPlayer, int nAction)
{
    const int nButton = Buttons(nPlayer)[nAction];
    for (int i = 0; i < kButtonCount; i++)
    {
        if (kButtons[i] == nButton)
        {
            return i;
        }
    }
    return 0;
}

void D3ModControlsChoose(int nPlayer, int nAction, int nIndex)
{
    int arButton[kActions];
    memcpy(arButton, Buttons(nPlayer), sizeof arButton);
    Assign(arButton, nAction, kButtons[nIndex]);
    Save(nPlayer, arButton);
}

// The layout row: 0 Switch, 1 PlayStation/Xbox, 2 Custom (neither; only shown, not chosen).
int D3ModControlsLayout(int nPlayer)
{
    const int * arButton = Buttons(nPlayer);
    for (int l = 0; l < kLayouts; l++)
    {
        if (memcmp(arButton, kLayoutButtons[l], sizeof(int) * kActions) == 0)
        {
            return l;
        }
    }
    return kLayouts;
}

void D3ModControlsSetLayout(int nPlayer, int nLayout)
{
    if (nLayout < 0 || nLayout >= kLayouts)
    {
        return;
    }
    d3_mod_set(SettingName(nPlayer), kLayoutKeys[nLayout]);
    fprintf(stderr, "controls: player %d = %s\n", nPlayer + 1, kLayoutKeys[nLayout]);
}

// The description of an action's row: which button it starts on in each layout, each named
// as on its own pads.
void D3ModControlsDescription(int nAction, CRefString & sText)
{
    const ButtonName * ptSwitch = NameOf(kLayoutButtons[LAYOUT_SWITCH][nAction]);
    const ButtonName * ptPs = NameOf(kLayoutButtons[LAYOUT_PLAYSTATION][nAction]);
    char szPs[32];
    if (strcmp(ptPs->szPlayStation, ptPs->szXbox) == 0)
    {
        snprintf(szPs, sizeof szPs, "%s", ptPs->szXbox);
    }
    else
    {
        snprintf(szPs, sizeof szPs, "%s/%s", ptPs->szPlayStation, ptPs->szXbox);
    }
    sText.Format("Switch layout: %s. PlayStation/Xbox: %s. Taking another action's button swaps the two.", ptSwitch->szSwitch, szPs);
}

// A button's name in the scheme, by the game's InputButton number (0 A, 1 B, 2 X, 3 Y as
// named on an Xbox pad, 4 to 7 the shoulders, 11 the d-pad's right), or NULL. For the
// Options page's "Mods: Keyboard and mouse".
const char * D3ModControlsButtonName(int nButton)
{
    const ButtonName * ptName = NameOf(nButton);
    return ptName ? SchemeName(*ptName) : NULL;
}
