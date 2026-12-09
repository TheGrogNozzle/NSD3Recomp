// Events offline (the events setting, D3_MOD_EVENTS). On the Switch, Blizzard's lobby switched these on by
// setting the game's "Perk" and "AnniversaryEvent" cvars; offline they keep their
// defaults, so CMake changes the defaults instead (cmake/DecompSources.cmake):
//
//   Anniversary  AnniversaryEvent.Status = 1 (event running) opens the Darkening of
//                Tristram, and Perk.AnniversaryEnabled gives the anniversary buff (which
//                theme.cpp turns off while any community buff is on, issue 152). Without
//                the mod the dungeon still opens each January, from the game's own dates.
//   CowLevel     Perk.EasterEggWorldEnabled, which the server turns into the game flag
//                TotallyNotACowLevel.
//   SecretAreas  Development Hell (a1dun_crypt_dev_hell, the developers' crypt under the
//                Act 1 graveyard, with Jay Wilson among its named Unburied) and the Quality
//                Well (a1trDun_Cave_QA_Well). Their entrances' scripts, dev_hell_percent and
//                QA_well_percent, keep the entrance in adventure mode only when a random
//                number beats a chance of 0.0, which never happens. D3ModEventsScript
//                changes that 0.0 to 2.0 as the script loads, so the entrance always stays
//                (still in adventure mode only, as the script asks).
//
// The double blood shards and double rift keystones events are community buffs, which the
// season theme mod (theme.cpp) turns on. This file only reports, once a hero is in a game,
// what the game made of the settings.
#include "X/Common/ActorCommonData.h"
#include "X/Common/Player.h"
#include "X/Server/LuaScript/ScriptUtil.h"
#include "X/Sigma/DataStructures/XVar.h"

#include "X/Server/Definitions/ScriptDefinition.h"

#include <stdio.h>
#include <string.h>

extern XVarInt32 s_varAnniversaryEventStatus;     // X/Common/OnlineService/OnlineService.cpp
extern XVarBool s_varAnniversaryPerkEnabled;      // X/Common/CommunityBuffs.cpp
extern XVarBool s_varEasterEggWorldPerkEnabled;

void D3ModEventsUpdate()
{
    static bool bLogged = false;
    if (bLogged || PlayerGetFirstInGame() == NULL)
    {
        return;
    }
    bLogged = true;
    fprintf(stderr, "events: anniversary status %d (dungeon flag %d), anniversary buff %d, cow level %d (flag %d)\n",
            (int)s_varAnniversaryEventStatus.Get(), (int)GameFlagIsSet("RetroAnniversaryEvent_Dungeon"),
            (int)s_varAnniversaryPerkEnabled.Get(), (int)s_varEasterEggWorldPerkEnabled.Get(),
            (int)GameFlagIsSet("TotallyNotACowLevel"));
}

// Called from CustomLuaLoader (X/Server/LuaScript/LuaScript.cpp) before a script is loaded.
// A script changed stays changed until the game is started again.
void D3ModEventsScript(const ScriptDefinition * ptScriptDef)
{
    if (!d3_mod_has("events", "SecretAreas"))
    {
        return;
    }
    const SNO snoDevHell = 222710;   // Script dev_hell_percent
    const SNO snoQAWell = 230287;    // Script QA_well_percent
    const SNO sno = ptScriptDef->tHeader.snoHandle;
    if (sno != snoDevHell && sno != snoQAWell)
    {
        return;
    }
    // A Lua 5.1 number constant: type 3 (LUA_TNUMBER), then the double. Each script has
    // exactly one 0.0 (the chance); once it is 2.0 there is none, so loading again is a no-op.
    static const unsigned char kZero[9] = { 3, 0, 0, 0, 0, 0, 0, 0, 0 };
    unsigned char * pData = (unsigned char *)ptScriptDef->pCompiledData;
    const uint32 dwSize = ptScriptDef->serCompiledData.dwSize;
    unsigned char * pFound = NULL;
    int nFound = 0;
    for (uint32 i = 0; i + sizeof(kZero) <= dwSize; i++)
    {
        if (memcmp(pData + i, kZero, sizeof(kZero)) == 0)
        {
            pFound = pData + i;
            nFound++;
        }
    }
    if (nFound != 1)
    {
        if (nFound > 1)
        {
            fprintf(stderr, "events: script %d has %d zero constants; its chance is left alone\n", (int)sno, nFound);
        }
        return;
    }
    const double flChance = 2.0;
    memcpy(pFound + 1, &flChance, sizeof(flChance));
    fprintf(stderr, "events: %s now always keeps its entrance (in adventure mode)\n",
            sno == snoDevHell ? "Development Hell" : "the Quality Well");
}
