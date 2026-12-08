// All followers at once (setting all_followers; issue #107).
//
// The game lets a hero have one follower (hireling) out. The Templar, the Scoundrel and the
// Enchantress each keep their own gear, skills and level in the hero's stable
// (Player::tHirelingStable), and the save already stores all three, so nothing about saving
// changes. With the setting on, once the hero's own follower is out, the other followers the
// hero has met come out too (D3ModFollowersSpawn, in the patched SHireling.cpp), one each
// second. The game's rules for followers stay: only alone, not in a Greater Rift, a boss fight,
// PvP or the Challenge Rift.
//
// The game finds "the" follower by taking the first one in the hero's pets (PlayerGetHireling).
// The patches in cmake/DecompSources.cmake make the places where every follower counts (levelling
// up, saving, gear and skill changes, being dismissed or revived, the town followers standing
// aside) go through all of them (D3ModFollowersList), and PlayerGetHireling answer with
// D3ModFollowersPick: on the server the hero's chosen follower (the one saved as active, which
// comes back first when a game starts), on the client the one the follower screen shows. The
// follower screen's triggers switch between them (D3ModFollowersCycle).
//
// Dismissing a follower on the follower screen dismisses all of them; with the setting off,
// the next second the followers that are not the hero's chosen one go back to the stable with
// their gear.
#include "X/Common/ActorCommonData.h"
#include "X/Common/Game.h"
#include "X/Common/GameCommonData.h"
#include "X/Common/GameTemplate.h"
#include "X/Common/Hireling.h"
#include "X/Common/HirelingSwig.h"
#include "X/Common/Player.h"
#include "X/Common/Powers/PowerAPISwig.h"

#include <stdio.h>

BOOL SHirelingCanHire(const Player & tPlayer);                                         // X/Server/SHireling.cpp
void SHirelingSetActive(ACDID idACDPlayer, HirelingClass eClass, BOOL bSave);          // X/Server/SHireling.cpp
ACDID D3ModFollowersSpawn(ActorCommonData & tACDPlayer, HirelingClass eClass);         // src/mods/followers_spawn.inc
void NPCHandleDismissal(ActorCommonData & tACDHireling, BOOL bPlayerDismissed, BOOL bDisplayChatMessage);  // X/Server/SNPC.cpp
ACDID PlayerGetHirelingProxy(ACDID idACDPlayer, HirelingClass eClass);                  // X/Common/Player.cpp
BOOL SPlayerInScriptedSequence(const Player & tPlayer);                                // X/Server/SPlayer.cpp

namespace {

const int kMaxFollowers = 8;

// The class the follower screen shows (client side), or 0 for the game's own choice.
int s_nFocus;

bool sOn()
{
    static unsigned s_nGeneration = ~0u;
    static bool s_bOn;
    const unsigned nGeneration = d3_mod_generation();
    if (nGeneration != s_nGeneration)
    {
        s_nGeneration = nGeneration;
        s_bOn = d3_mod_on("all_followers") != 0;
    }
    return s_bOn;
}

// Every follower (PETTYPE_HIRELING pet) the hero has out, whatever the setting.
int sLive(ACDID idACDPlayer, ACDID * aridFollowers, int nMax)
{
    int nCount = 0;
    int32 nPos;
    for (ACDID idACD = PlayerGetFirstPet(idACDPlayer, PETTYPE_HIRELING, nPos); idACD != ACDID_INVALID && nCount < nMax;
         idACD = PlayerGetNextPet(idACDPlayer, PETTYPE_HIRELING, nPos))
    {
        aridFollowers[nCount++] = idACD;
    }
    return nCount;
}

int sClassOf(ACDID idACD)
{
    ActorCommonData * ptACD = ACDTryToGet(idACD);
    return ptACD ? (int)ACDGetHirelingClass(*ptACD) : 0;
}

const char * sClassName(int nClass)
{
    switch (nClass)
    {
    case HC_TEMPLAR: return "Templar";
    case HC_SCOUNDREL: return "Scoundrel";
    case HC_ENCHANTRESS: return "Enchantress";
    default: return "?";
    }
}

}  // namespace

int D3ModFollowersList(int idACDPlayer, int * pidACDFollowers, int nMax)
{
    if (!sOn())
    {
        const ACDID idACD = PlayerGetHireling((ACDID)idACDPlayer);
        if (idACD == ACDID_INVALID || nMax < 1)
        {
            return 0;
        }
        pidACDFollowers[0] = (int)idACD;
        return 1;
    }
    ACDID aridFollowers[kMaxFollowers];
    const int nCount = sLive((ACDID)idACDPlayer, aridFollowers, nMax < kMaxFollowers ? nMax : kMaxFollowers);
    for (int i = 0; i < nCount; i++)
    {
        pidACDFollowers[i] = (int)aridFollowers[i];
    }
    return nCount;
}

int D3ModFollowersPick(int idACDPlayer, int idACDFirst)
{
    if (!sOn())
    {
        return idACDFirst;
    }
    int nWant = s_nFocus;
    if (GameActiveGameCommonDataIsServer())
    {
        const Player * ptPlayer = PlayerGetByACD((ACDID)idACDPlayer);
        nWant = ptPlayer ? (int)ptPlayer->tHirelingStable.eActiveHireling : 0;
    }
    if (nWant == 0)
    {
        return idACDFirst;
    }
    ACDID aridFollowers[kMaxFollowers];
    const int nCount = sLive((ACDID)idACDPlayer, aridFollowers, kMaxFollowers);
    for (int i = 0; i < nCount; i++)
    {
        if (sClassOf(aridFollowers[i]) == nWant)
        {
            return (int)aridFollowers[i];
        }
    }
    return idACDFirst;
}

int D3ModFollowersNext(int idACDPlayer, int nStep)
{
    if (!sOn())
    {
        return 0;
    }
    // The classes out, in the game's order (Templar, Scoundrel, Enchantress).
    ACDID aridFollowers[kMaxFollowers];
    const int nCount = sLive((ACDID)idACDPlayer, aridFollowers, kMaxFollowers);
    int arnClasses[NUM_HIRELING_CLASSES];
    int nClasses = 0;
    for (int nClass = HC_FIRST; nClass < NUM_HIRELING_CLASSES; nClass++)
    {
        for (int i = 0; i < nCount; i++)
        {
            if (sClassOf(aridFollowers[i]) == nClass)
            {
                arnClasses[nClasses++] = nClass;
                break;
            }
        }
    }
    if (nClasses < 2)
    {
        return 0;
    }
    const int nShown = sClassOf(PlayerGetHireling((ACDID)idACDPlayer));
    int nAt = 0;
    for (int i = 0; i < nClasses; i++)
    {
        if (arnClasses[i] == nShown)
        {
            nAt = i;
        }
    }
    return arnClasses[((nAt + nStep) % nClasses + nClasses) % nClasses];
}

int D3ModFollowersCycle(int idACDPlayer, int nStep)
{
    const int nClass = D3ModFollowersNext(idACDPlayer, nStep);
    if (nClass != 0)
    {
        s_nFocus = nClass;
    }
    return nClass;
}

// Called once per server update (src/mods/cheats.cpp).
void D3ModFollowersUpdate()
{
    static unsigned s_nUpdates;
    if (++s_nUpdates % 30 != 0)
    {
        return;
    }
    const bool bOn = sOn();
    if (!bOn)
    {
        s_nFocus = 0;
    }
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        const ACDID idACDPlayer = ptPlayer->idPlayerACD;
        ActorCommonData * ptACDPlayer = ACDTryToGet(idACDPlayer);
        if (!ptACDPlayer)
        {
            continue;
        }
        const HirelingClass eActive = ptPlayer->tHirelingStable.eActiveHireling;
        ACDID aridFollowers[kMaxFollowers];
        const int nCount = sLive(idACDPlayer, aridFollowers, kMaxFollowers);

        if (!bOn)
        {
            // Turned off: only the hero's chosen follower stays. The game alone never has two.
            if (nCount < 2)
            {
                continue;
            }
            int nKeep = 0;
            for (int i = 0; i < nCount; i++)
            {
                if (sClassOf(aridFollowers[i]) == (int)eActive)
                {
                    nKeep = i;
                }
            }
            for (int i = 0; i < nCount; i++)
            {
                ActorCommonData * ptACDFollower = ACDTryToGet(aridFollowers[i]);
                if (i != nKeep && ptACDFollower)
                {
                    fprintf(stderr, "followers: %s goes back to the stable\n", sClassName(sClassOf(aridFollowers[i])));
                    NPCHandleDismissal(*ptACDFollower, FALSE, FALSE);
                }
            }
            continue;
        }

        // The others follow the hero's own follower: none while it is away (dismissed, or sent
        // off by the game for a while).
        if (eActive == HC_NONE)
        {
            continue;
        }
        bool bMainOut = false;
        for (int i = 0; i < nCount; i++)
        {
            if (sClassOf(aridFollowers[i]) == (int)eActive)
            {
                bMainOut = true;
            }
        }
        if (!bMainOut || !ptACDPlayer->IsAlive() || !SHirelingCanHire(*ptPlayer) || GameIsWeeklyChallenge() ||
            GameTypeIsPvP() || SPlayerInScriptedSequence(*ptPlayer))
        {
            continue;
        }
        for (int nClass = HC_FIRST; nClass < NUM_HIRELING_CLASSES; nClass++)
        {
            bool bOut = false;
            for (int i = 0; i < nCount; i++)
            {
                if (sClassOf(aridFollowers[i]) == nClass)
                {
                    bOut = true;
                }
            }
            if (bOut || !HirelingTestTypeAvailable(idACDPlayer, (HirelingClass)nClass) ||
                PlayerGetHirelingProxy(idACDPlayer, (HirelingClass)nClass) != ACDID_INVALID)
            {
                continue;
            }
            const ACDID idACDFollower = D3ModFollowersSpawn(*ptACDPlayer, (HirelingClass)nClass);
            // The game made the newest follower the chosen one; the hero's own stays chosen.
            if (ptPlayer->tHirelingStable.eActiveHireling != eActive)
            {
                SHirelingSetActive(idACDPlayer, eActive, TRUE);
            }
            if (idACDFollower != ACDID_INVALID)
            {
                fprintf(stderr, "followers: %s joins\n", sClassName(nClass));
            }
            break;  // one a second
        }
    }
}
