// Switch-only start-up pages, left out when the game runs from the PS4's data.
//
// The game's code is the Switch's, so it opens the pages the Switch version shows the first
// time: the "New on Nintendo Switch" panel (UIConsoleWhatsNewNX64.cpp), the What's New pages
// on patches and the Necromancer (UIConsoleWhatsNew.cpp), and the notice about autosaving,
// whose text speaks of the Switch (UIConsoleStartupFlow.cpp). Built from a PS4 copy, they
// made it look as though the wrong version had been built (issue #28). From the PS4's data
// the What's New pages are not opened, and the autosave notice is skipped as the Quality of
// life mod's NoAutosaveNotice does (cmake/DecompSources.cmake patches the three files). The
// season's What's New page opens only from the patch pages' Season Features tab, so it is
// not shown either. From the Switch's data nothing changes.
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"

#include <stdio.h>

// True when the game's files are the PS4's: their file list has the PS4's own button
// pictures, Textures/2DUIFontIcons_PS4, which the Switch's lacks (as src/mods/loose_files.cpp
// tells the host). Asked once the start-up screens open, after the file list is read.
bool D3ModNonSwitchData()
{
    static const bool s_bNonSwitch = [] {
        const bool b = SNOFileLookupGUID(TEXTURE_SNO, "2DUIFontIcons_PS4") != SNO_NONE;
        if (b)
        {
            fprintf(stderr, "start-up: the PS4's data, so the Switch's What's New pages and autosave notice are left out\n");
        }
        return b;
    }();
    return s_bNonSwitch;
}
