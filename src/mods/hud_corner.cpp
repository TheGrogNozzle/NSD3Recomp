// Shares the PC-style corner info controls with the console screen manager, so they can be
// hidden whenever a menu (pause, options, inventory, skills, paragon, follower, quests, Mods)
// is open. The HUD update that creates/updates them stops running in those menus.
#include "X/Client/UserInterface/UIID.h"
#include "X/Client/UserInterface/UI.h"
#include "X/Client/UserInterface/Controls/UIWindowControl.h"

namespace Console { namespace Screens {
BOOL IsModalDialogVisible();
BOOL IsScreenSetOpen();
} }

static UIID s_idCorner = GetUIIDNone();
static UIID s_idCornerInfo = GetUIIDNone();

extern "C" void D3ModCornerSetIds(UIID idCorner, UIID idInfo)
{
    s_idCorner = idCorner;
    s_idCornerInfo = idInfo;
}

extern "C" void D3ModCornerShow(BOOL bShow)
{
    if (UI_TestID(s_idCorner)) UI_GetWindowFromID(s_idCorner).SetActive(bShow);
    if (UI_TestID(s_idCornerInfo)) UI_GetWindowFromID(s_idCornerInfo).SetActive(bShow);
}

extern "C" void D3ModCornerRefresh()
{
    const BOOL bShow = d3_mod_on("pcf_corner_info") &&
                       !Console::Screens::IsModalDialogVisible() &&
                       !Console::Screens::IsScreenSetOpen();
    D3ModCornerShow(bShow);
}
