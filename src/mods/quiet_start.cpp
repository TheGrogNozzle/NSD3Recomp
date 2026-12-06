// Quiet start (qol item QuietStart, issue #76): no achievement banners for the catch-up a
// hero's first game brings.
//
// When a hero joins a game, the server checks the account's achievements against what the
// account already has: the console bonus items, the Necromancer's items, transmogs, cosmetics.
// On a new save that awards a dozen or more achievements at once, and the client queues a banner
// (fanfare) for each, so the first minute of play is a row of them. Achievements earned later
// are earned by playing.
//
// ClientMessageReceive.cpp notes when each player joins (SMSG_NEW_PLAYER) and, for each awarded
// achievement, asks D3ModAchievementBanner whether to show its banner (both patched in by
// DecompSources.cmake). With QuietStart on, the banners of achievements awarded in the first
// kQuietSeconds after that player joined are skipped. They are still earned, saved and
// rewarded; the profile award above the banner is untouched. NoAchievementPopups skips them all.
// Each award is logged, shown or not.
#include "BlizzardCore/Include/Blizzard/Time.h"

#include <stdint.h>
#include <stdio.h>

namespace {

const uint32_t kQuietSeconds = 60;
const int kMaxPlayers = 8;

// Blizzard::Time::Seconds() + 1 when each player joined, 0 for never.
uint32_t s_auJoined[kMaxPlayers];

}  // namespace

// Called by ClientMessageReceive.cpp for SMSG_NEW_PLAYER, local or remote.
void D3ModAchievementsOnJoin(int nPlayerIndex)
{
    if (nPlayerIndex >= 0 && nPlayerIndex < kMaxPlayers)
    {
        s_auJoined[nPlayerIndex] = Blizzard::Time::Seconds() + 1;
    }
}

// Called by ClientMessageReceive.cpp for each awarded achievement the game would show a banner
// for. Returns 1 to show it.
int D3ModAchievementBanner(int nPlayerIndex, unsigned long long idAchievement, const char * szNameKey)
{
    const char * szName = szNameKey ? szNameKey : "?";
    if (d3_mod_has("qol", "NoAchievementPopups"))
    {
        fprintf(stderr, "achievement: player %d earned %s (%llu), no banner (NoAchievementPopups)\n", nPlayerIndex, szName, idAchievement);
        return 0;
    }
    uint32_t uSince = UINT32_MAX;
    if (nPlayerIndex >= 0 && nPlayerIndex < kMaxPlayers && s_auJoined[nPlayerIndex] != 0)
    {
        uSince = Blizzard::Time::Seconds() + 1 - s_auJoined[nPlayerIndex];
    }
    if (uSince < kQuietSeconds && d3_mod_has("qol", "QuietStart"))
    {
        fprintf(stderr, "achievement: player %d earned %s (%llu) %us after joining, no banner (QuietStart)\n", nPlayerIndex, szName, idAchievement, uSince);
        return 0;
    }
    fprintf(stderr, "achievement: player %d earned %s (%llu) %us after joining, banner shown\n", nPlayerIndex, szName, idAchievement, uSince);
    return 1;
}
