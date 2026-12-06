// The Season Cache offline. When a season ends (by hand or by the rotation, season_rotation.h),
// the game puts the ended season's stash items in the Mailbox's Season Cache tab, and deletes
// what is not claimed there within 30 days (SEASONAL_ROLLOVER_ITEM_DURATION_SECONDS). The Mailbox
// opens on its mail tab, which offline only says the player must be signed in, and its OK
// closes the whole Mailbox, so the cache could never be reached. Offline, the Mailbox opens on
// the Season Cache instead (patched in ClientMessageReceive.cpp by DecompSources.cmake); in a
// seasonal game, where the game hides the cache, it opens as before. The mail tab (L1) still
// shows its sign-in box offline.
#include "X/Sigma/SigmaTypes.h"

#include <stdio.h>

namespace Console { namespace GamerProfile { BOOL IsSignedInOnline(int32 nUserIndex); } }  // GamerProfileNX64.cpp

// The screen the Mailbox is opening on, for the screen set's own open (ConsoleScreenManager.cpp):
// that opens the mail tab whatever the screen, and the mail tab's sign-in box with it, so it is
// skipped for the Season Cache. Cleared as it is read.
int gnD3ModMailboxScreen;

// The Mailbox's screen to open for a controller: 0 the mail, 1 the Season Cache.
int D3ModMailboxScreen(int nControllerIndex, int bSeasonalGame)
{
    if (bSeasonalGame || ::Console::GamerProfile::IsSignedInOnline(nControllerIndex))
    {
        return gnD3ModMailboxScreen = 0;
    }
    fprintf(stderr, "mailbox: offline, opening the Season Cache\n");
    return gnD3ModMailboxScreen = 1;
}
