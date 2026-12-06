// Discord presence (setting discord; src/host/discord.cpp talks to Discord): what the player is
// doing, as their Discord profile shows it. In a game: the hero's level and class, Paragon
// level, and how many players are in the game. Otherwise: in the menus.
//
// D3ModDevToolsUpdate (src/mods/dev.cpp), on the UI's thread once per input update, calls
// D3ModPresenceUpdate. It looks at most every two seconds and hands the text to the host,
// whose own thread sends it to Discord when it changes. Nothing is read from the save or sent
// anywhere but to the Discord program on this computer.
#include "X/Client/CGame.h"
#include "X/Client/CPlayer.h"
#include "X/Common/ActorCommonData.h"
#include "X/Common/Attributes/FastAttribute.h"
#include "X/Common/Player.h"

#include <stdio.h>
#include <time.h>

extern "C" void d3_presence(const char * details, const char * state, int party, int partyMax);  // src/host/discord.cpp

namespace {

const char * sClassName(PlayerClass eClass)
{
    switch (eClass)
    {
    case PLAYER_CLASS_DEMONHUNTER: return "Demon Hunter";
    case PLAYER_CLASS_BARBARIAN: return "Barbarian";
    case PLAYER_CLASS_WIZARD: return "Wizard";
    case PLAYER_CLASS_WITCHDOCTOR: return "Witch Doctor";
    case PLAYER_CLASS_MONK: return "Monk";
    case PLAYER_CLASS_CRUSADER: return "Crusader";
    case PLAYER_CLASS_NECROMANCER: return "Necromancer";
    default: return "hero";
    }
}

double sNow()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

}  // namespace

void D3ModPresenceUpdate()
{
    static double s_flNext;
    const double flNow = sNow();
    if (flNow < s_flNext)
    {
        return;
    }
    s_flNext = flNow + 2.0;
    if (!d3_mod_on("discord"))
    {
        d3_presence(NULL, NULL, 0, 0);
        return;
    }
    ActorCommonData * ptACD = CGameIsValid() ? ACDTryToGet(LocalPlayerACDGet()) : NULL;
    if (!ptACD)
    {
        d3_presence("In the menus", "", 0, 0);
        return;
    }
    const int nLevel = ptACD->AttributesGetInt(FastAttribKey(ATTRIBUTE_LEVEL));
    const int nParagon = ptACD->AttributesGetInt(FastAttribKey(ATTRIBUTE_ALT_LEVEL));
    char szDetails[128];
    if (nParagon > 0)
    {
        snprintf(szDetails, sizeof szDetails, "Level %d %s, Paragon %d", nLevel, sClassName(PlayerGetPlayerClass(ptACD)), nParagon);
    }
    else
    {
        snprintf(szDetails, sizeof szDetails, "Level %d %s", nLevel, sClassName(PlayerGetPlayerClass(ptACD)));
    }
    const int nPlayers = PlayerGetNumPlayers();
    d3_presence(szDetails, nPlayers > 1 ? "In a party" : "Playing solo", nPlayers > 1 ? nPlayers : 0, MAX_PLAYERS);
}
