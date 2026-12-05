// Controller layout screen from the PS4's data (D3_NO_SWITCH): Options > Controller.
//
// The game opens ConsoleControllerLayout_NX64 (UI.cpp) and writes its labels into that
// screen's GripContent and JoyConContent, drawn over pictures of the Switch's controllers
// (UI:ConsoleControllerLayout_SwitchGrip_background, ..._SwitchJoycon_background). The PS4's
// archives carry that screen, but not those two pictures, so the screen was empty (issue #4).
// They also carry Blizzard's own PS4 screen, ConsoleControllerLayout_PS4, with the PS4
// pad's picture (UI:ConsoleControllerLayout_PS4_background) and a label beside each button,
// named after it (button1..button4, l1, r2, l_stick, up, options...). From the PS4's data the
// game opens that screen instead, and D3ModControllerLayoutFill writes into it the labels the
// Switch's screen has, by what each button does on the desktop (src/host/window.cpp maps the
// pads onto the Switch's). The Xbox One screen is in the archives too, but not its picture,
// so the Xbox scheme gets the PS4 screen as well; the d-pad and Share pictures beside the
// labels still follow the scheme (src/mods/controller_icons.cpp).
#include "X/Client/UserInterface/UIID.h"
#include "X/Client/UserInterface/UI.h"
#include "X/Client/UserInterface/Controls/UITextControl.h"
#include "X/Common/Definitions/StringListDefinition.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Sigma/RefString.h"

#include <stdio.h>
#include <string.h>

UIText & UI_GetTextFromID(const UIID & id);  // X/Client/UserInterface/UI.cpp
const char * D3ModControlsLayoutString(int nController, int nButton);  // src/mods/controls.cpp
extern "C" int d3_controller_scheme(void);  // src/host/window.h

namespace {

// The PS4 screen, or SNO_NONE to keep the Switch's.
SNO Ps4Screen()
{
    static const SNO sno = [] {
        const SNO s = SNOFileLookupGUID(UI_SNO, "ConsoleControllerLayout_PS4");
        fprintf(stderr, "controller layout: %s\n", s == SNO_NONE ? "the Switch's screen" : "the PS4's screen");
        return s;
    }();
    return sno;
}

struct Label
{
    const char * control;
    const char * string;
    const char * icon;  // or NULL; a button's picture after the text. The d-pad's labels
                        // stand in a column, with one arrow to the pad for all four.
};

// What each button does, as the Switch's screen labels it (UIConsoleControllerLayout.cpp's
// GRIP fields). The face buttons follow the host: the bottom button is the Switch's A.
// Options is the Switch's minus (the menu); Share ("back") and the touch pad are its plus.
const Label kLabels[] = {
    {"l2", "Console:ControllerLayoutSkill5", NULL},
    {"r2", "Console:ControllerLayoutSkill6", NULL},
    {"l1", "Console:ControllerLayoutLock", NULL},
    {"r1", "Console:ControllerLayoutPotion", NULL},
    {"l_stick", "Console:ControllerLayoutMove", NULL},
    {"r_stick", "Console:ControllerLayoutEvade", NULL},
    {"up", "Console:ControllerLayoutEquip", "up"},
    {"left", "Console:ControllerLayoutSeasonJourney", "left"},
    {"down", "Console:ControllerLayoutMap", "down"},
    {"right", "Console:ControllerLayoutPortal", "right"},
    {"button1", "Console:ControllerLayoutSkill3", NULL},
    {"button2", "Console:ControllerLayoutSkill2", NULL},
    {"button3", "Console:ControllerLayoutSkill1", NULL},
    {"button4", "Console:ControllerLayoutSkill4", NULL},
    {"options", "Console:ControllerLayoutMenu", NULL},
    {"back", "Console:ControllerLayoutInventory", "share"},
    {"l_touchpad", "Console:ControllerLayoutInventory", NULL},
};

// The game's button (InputButton) each of the PS4 screen's labels stands beside
// (src/mods/controls.cpp says what it does). The screen's face buttons are cross, circle,
// square and triangle. The game's first button (confirm, the primary skill) is the right one
// in the Switch scheme, as on a Switch pad, and the bottom one in the others
// (src/host/window.cpp), so cross and circle swap with the scheme.
int ButtonOf(const char * szControl)
{
    const bool bSwitch = d3_controller_scheme() == 0;
    if (strcmp(szControl, "button1") == 0)
    {
        return bSwitch ? 1 : 0;
    }
    if (strcmp(szControl, "button2") == 0)
    {
        return bSwitch ? 0 : 1;
    }
    static const struct { const char * control; int button; } kButtons[] = {
        {"button3", 2}, {"button4", 3},
        {"l1", 4}, {"r1", 5}, {"l2", 6}, {"r2", 7}, {"right", 11},
    };
    for (const auto & t : kButtons)
    {
        if (strcmp(t.control, szControl) == 0)
        {
            return t.button;
        }
    }
    return -1;
}

void SetLabel(const UIID & idRoot, const Label & label)
{
    UIID id;
    id.SetFromParent(idRoot, label.control);
    if (!UI_TestID(id))
    {
        return;
    }
    // What the button does in the player's layout (Mods: Controls).
    const int nButton = ButtonOf(label.control);
    const char * szString = nButton >= 0 ? D3ModControlsLayoutString(UI_GetPrimaryUIController(), nButton) : NULL;
    CRefString sText = StringListFetch(szString ? szString : label.string);
    if (label.icon)
    {
        sText = CRefString().Format("%s {icon:%s,1.6}", sText.str(), label.icon);
    }
    UI_GetTextFromID(id).SetText(sText, FALSE);
}

}  // namespace

// The screen UI.cpp loads as ConsoleControllerLayout_main.
SNO D3ModControllerLayoutSNO()
{
    const SNO sno = Ps4Screen();
    return sno != SNO_NONE ? sno : SNOFileLookupGUID(UI_SNO, "ConsoleControllerLayout_NX64");
}

namespace UIControllerLayout {
namespace Console {

// Called as the screen opens (SetControllerFields, bFill) and as it updates
// (RefreshDisplayedControllerLayout); the patch declares it in their namespace. True when
// the screen is the PS4's: then the Switch's fields, which it does not have, are left alone.
bool D3ModControllerLayoutFill(const UIID & idLayout, bool bFill)
{
    if (Ps4Screen() == SNO_NONE)
    {
        return false;
    }
    if (bFill)
    {
        UIID idRoot;
        idRoot.SetFromParent(idLayout, "LayoutRoot");
        for (const Label & label : kLabels)
        {
            SetLabel(idRoot, label);
        }
    }
    return true;
}

}  // namespace Console
}  // namespace UIControllerLayout
