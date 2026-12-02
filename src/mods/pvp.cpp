// The PvP match mod (D3_MOD_PVP): what 1.0.x's arena script did, which 2.7.7 no longer ships.
//
// 2.7.7 still runs 1.0's team deathmatch (D3_GAME_TYPE=tdm): a pregame countdown, a timed
// round, kills scored per team, a result. It also still has the announcer's 30 voiced
// callouts, Griffyth the Warmaster (1.0.7's PvP merchant) with his model and conversations,
// his token price (100, in the global definitions) and the treasure class he paid out from
// (PvPVendor_TokenRedemption). What tied these together was a Lua script
// (GLOBALSNO_SCRIPT_PVPARENA: AssignRewards, EvaluateEndOfGameAccolades and the callouts),
// which 2.7.7 leaves empty, and the PC's PvP screens (pregame, match summary, vendor),
// which the console client does not have. This file stands in for the script:
//
//   - the announcer: the match's start, countdown, "go", one minute left, first kill, kill
//     streaks of 3, 5, 7 and 10 and the result, as the callout conversations;
//   - rewards at the match's end, from the experience table's PvP rows (gold, experience,
//     Renown, the PvP experience, and tokens), shown as the game's centre text;
//   - Griffyth at New Tristram's inn, where the loading tip puts him (beside the barkeep,
//     or under the inn's sign when the town has no people, as in a game with no quests):
//     talking to him with 100 tokens trades them for a roll of his treasure class, dropped
//     at his feet; with fewer he says his piece and the hero is told the count.
//
// Tokens are saved with the account (PVP_Tokens is in the account's saved attributes) and
// Renown with the hero (PVP_Rank and its experience), as 1.0.7 kept them.
//
// The decomp is patched in four places (cmake/DecompSources.cmake):
//   PVP.cpp   PVPUpdate               D3ModPvpUpdate: the clock's callouts
//   PVP.cpp   PvPTeamDeathmatchGameEnd D3ModPvpMatchEnd: rewards and the result
//   PVP.cpp   PVPOnDeathPvPArena      D3ModPvpOnKill: first kill and streaks
//   SNPC.cpp  NPCOperate              D3ModPvpVendorOperate: Griffyth's trade
// and Griffyth is placed from the shared server update (hooks.cpp, D3ModPvpServerUpdate).
// D3_PVP_TRACE=1 logs what it does. For tests: D3_PVP_TOKENS=<n> gives the hero n tokens
// once; D3_PVP_WARP=1 takes the hero to New Tristram's waypoint, then beside Griffyth;
// D3_PVP_TRADE=<n> talks to him n times; D3_PVP_ACTORS=1 lists the actors near the hero
// once, about twelve seconds in.
#include "X/Common/ActorCommonData.h"
#include "X/Common/ActorCommonDataSwig.h"
#include "X/Common/Definitions/GlobalDefinition.h"
#include "X/Common/Definitions/LevelAreaDefinition.h"
#include "X/Common/Game.h"
#include "X/Common/GameCommonData.h"
#include "X/Common/GameConstants.h"
#include "X/Common/GameSwig.h"
#include "X/Common/GameTemplate.h"
#include "X/Common/GlobalSNO.h"
#include "X/Common/Player.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SceneCommon.h"
#include "X/Server/Actors/Actors.h"
#include "X/Server/AI/ActorAI.h"
#include "X/Server/ConversationMgr.h"
#include "X/Server/SGame.h"
#include "X/Server/SGameManager.h"
#include "X/Server/SScene.h"
#include "X/Sigma/DataStructures/DataArraysTemplated.h"
#include "X/Server/LuaScript/LuaScript.h"
#include "X/Server/LuaScript/ScriptUtil.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <string>

void NPCUpdateConversationIconAndInteraction(ActorCommonData & tACDNPC, const Player & tPlayer);  // X/Server/SNPC.cpp
BOOL D3ModPvpVendorOperate(ActorCommonData & tACDNPC, ActorCommonData & tACDPlayer);  // below
BOOL SPlayerFindGoodSpawnLocation(const WorldPlace & placeStart, WorldPlace & placeResult, float flSearchRadius);  // X/Server/SPlayer.cpp

namespace {

bool Trace()
{
    static int on = -1;
    if (on < 0)
    {
        const char * sz = getenv("D3_PVP_TRACE");
        on = sz && *sz ? 1 : 0;
    }
    return on != 0;
}

// The centre-screen text, by label: the client fetches "PvP:<label>" from the PvP string
// list, which D3ModPvpString answers from here. The server and client are one process, so
// the text is set just before the message that shows it is sent.
std::map<std::string, std::string> gText;

void Show(const std::string & label, const std::string & text, ACDID idACDPlayer = ACDID_INVALID)
{
    gText[label] = text;
    std::string decorated = "PvP:" + label;
    if (idACDPlayer != ACDID_INVALID)
    {
        DisplayGameMessage(idACDPlayer, decorated.c_str(), STRINGLIST_DEFAULT_INT_PARAM, STRINGLIST_DEFAULT_INT_PARAM);
    }
    else
    {
        DisplayGameMessageForAllPlayers(decorated.c_str(), STRINGLIST_DEFAULT_INT_PARAM, STRINGLIST_DEFAULT_INT_PARAM);
    }
    if (Trace())
    {
        fprintf(stderr, "pvp mod: text \"%s\"\n", text.c_str());
    }
}

// One of the announcer's callout conversations (PVP_Callout_<name>), for one hero or all.
void Callout(const char * szName, Player * ptOnly = NULL)
{
    std::string name = std::string("PVP_Callout_") + szName;
    SNO snoConv = SNOFileLookupGUID(CONVERSATION_SNO, name.c_str());
    if (snoConv == SNO_NONE)
    {
        if (Trace())
        {
            fprintf(stderr, "pvp mod: no conversation %s\n", name.c_str());
        }
        return;
    }
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        if (ptOnly && ptPlayer != ptOnly)
        {
            continue;
        }
        BOOL bStarted = ConversationMgr::StartConversation(ptPlayer->nPlayerIndex, snoConv, ptPlayer->idPlayerACD, ACDID_INVALID,
                                                           ACDID_INVALID, ACDID_INVALID, ACDID_INVALID, INT_MAX, TRUE, FALSE);
        if (Trace())
        {
            fprintf(stderr, "pvp mod: callout %s for hero %d: %s\n", name.c_str(), ptPlayer->nPlayerIndex, bStarted ? "started" : "refused");
        }
    }
}

const char * TeamName(int nIndex)
{
    return nIndex == 0 ? "Team 1" : "Team 2";
}

// The match's clock, as PVPUpdate last saw it.
bool gWasPregame = false;
bool gRoundStarted = false;
bool gWarned = false;
bool gFirstKill = false;
int gLastCount = -1;

}  // namespace

// Every server update of a PvP game type, after the game's own.
void D3ModPvpUpdate()
{
    if (!d3_mod_on("pvp"))
    {
        return;
    }
    if (!GameTypeIsPvP())
    {
        return;
    }
    const GameSyncedData & tData = GameGetActiveGameCommonData().tGameSyncedData;
    uint32 dwNow = GameGetServerTime();
    if (tData.bPregame && !tData.dwRoundStart)
    {
        // The pregame starts as the game is made, before any hero has arrived: the
        // announcement waits for the first, and a couple of seconds for its screen.
        Player * ptFirst = PlayerGetFirstInGame();
        static uint32 dwFirstSeen = 0;
        if (!ptFirst || !ACDTryToGet(ptFirst->idPlayerACD))
        {
            dwFirstSeen = 0;
        }
        else if (!dwFirstSeen)
        {
            dwFirstSeen = dwNow;
        }
        if (!gWasPregame && dwFirstSeen && dwNow - dwFirstSeen >= 2 * TICKS_PER_SECOND)
        {
            gWasPregame = true;
            gRoundStarted = gWarned = gFirstKill = false;
            gLastCount = -1;
            Callout("Start");
            int nSeconds = tData.dwPregameEnd > dwNow ? (int)((tData.dwPregameEnd - dwNow) / TICKS_PER_SECOND) : 0;
            Show("D3Mod_PvP_Pregame", "Team deathmatch: the first team to 300 kills, or ahead after ten minutes, wins. The match begins in "
                                       + std::to_string(nSeconds) + " seconds.");
        }
        int nLeft = tData.dwPregameEnd > dwNow ? (int)((tData.dwPregameEnd - dwNow + TICKS_PER_SECOND - 1) / TICKS_PER_SECOND) : 0;
        if (nLeft == 5 && gLastCount != 5)
        {
            Callout("Countdown");
        }
        gLastCount = nLeft;
        return;
    }
    if (tData.dwRoundStart && !gRoundStarted && !tData.bPVPGameOver)
    {
        gRoundStarted = true;
        gWasPregame = false;
        Callout("Go");
    }
    if (gRoundStarted && !gWarned && !tData.bPVPGameOver && tData.dwRoundEnd > dwNow
        && tData.dwRoundEnd - dwNow <= 60 * TICKS_PER_SECOND)
    {
        gWarned = true;
        Callout("EndWarning");
        Show("D3Mod_PvP_Warning", "One minute left.");
    }
}

// After a hero is killed in a PvP game type, and the killer's streak counted.
void D3ModPvpOnKill(ACDID idACDKiller, ACDID idACDVictim)
{
    if (!d3_mod_on("pvp"))
    {
        return;
    }
    Player * ptKiller = PlayerGetByACD(idACDKiller);
    ActorCommonData * ptACD = ACDTryToGet(idACDKiller);
    if (!ptKiller || !ptACD)
    {
        return;
    }
    if (!gFirstKill)
    {
        gFirstKill = true;
        Callout("FirstKill", ptKiller);
        return;
    }
    int nStreak = ptACD->AttributesGetInt(ATTRIBUTE_PVP_CURRENT_KILL_STREAK);
    if (nStreak == 3 || nStreak == 5 || nStreak == 7 || nStreak == 10)
    {
        Callout(("Killstreak_" + std::to_string(nStreak)).c_str(), ptKiller);
    }
}

// As the match ends, once its result is known: what the 1.0 script's AssignRewards gave.
void D3ModPvpMatchEnd()
{
    if (!d3_mod_on("pvp"))
    {
        return;
    }
    if (GlobalSNOGet(GLOBALSNO_SCRIPT_PVPARENA) != SNO_NONE)
    {
        return;  // the game has its own script after all
    }
    GameCommonData & tGCD = GameGetActiveGameCommonData();
    if (tGCD.tGameSyncedData.bPVPAwardsAssigned)
    {
        return;
    }
    tGCD.tGameSyncedData.bPVPAwardsAssigned = TRUE;
    gWasPregame = gRoundStarted = false;
    const GameSyncedData & tData = tGCD.tGameSyncedData;
    std::string text;
    if (tData.ePVPGameResult[0] == PVP_GR_TIE)
    {
        text = "A draw, " + std::to_string(tData.nTeamScore[0]) + " to " + std::to_string(tData.nTeamScore[1]) + ".";
    }
    else
    {
        int nWinner = tData.ePVPGameResult[0] == PVP_GR_WIN ? 0 : 1;
        text = std::string(TeamName(nWinner)) + " wins, " + std::to_string(tData.nTeamScore[nWinner]) + " to "
               + std::to_string(tData.nTeamScore[1 - nWinner]) + ".";
    }
    for (Player * ptPlayer = PlayerGetFirstInGame(); ptPlayer; ptPlayer = PlayerGetNextInGame(ptPlayer))
    {
        ActorCommonData * ptACD = ACDTryToGet(ptPlayer->idPlayerACD);
        if (!ptACD)
        {
            continue;
        }
        int nTeam = ptPlayer->eTeam == TEAM_PLAYER_1 ? 1 : 0;
        PVPGameResult eResult = (PVPGameResult)tData.ePVPGameResult[nTeam];
        uint32 nLevel = (uint32)ptACD->AttributesGetInt(FastAttribKey(ATTRIBUTE_LEVEL));
        uint32 nRank = (uint32)PVPPlayerGetRank(ptACD->id);
        int32 nGold = PVPGetGoldAwardAmount(nLevel, eResult);
        int32 nXP = PVPGetNormalXPAwardAmount(nLevel, eResult);
        int32 nRenown = PVPGetPVPXPAwardAmount(nLevel, eResult);
        int32 nTokens = PVPGetTokensAwardAmount(nRank, eResult);
        if (Trace())
        {
            fprintf(stderr, "pvp mod: hero %d (team %d, level %u, rank %u, result %d): gold %d, xp %d, renown %d, tokens %d\n",
                    ptPlayer->nPlayerIndex, nTeam, nLevel, nRank, (int)eResult, nGold, nXP, nRenown, nTokens);
        }
        if (nGold > 0)
            PVPAwardGold(ptACD->id, nGold);
        if (nXP > 0)
            PVPAwardNormalXP(ptACD->id, nXP);
        if (nRenown > 0)
            PVPAwardPVPXP(ptACD->id, nRenown);
        if (nTokens > 0)
            PVPAwardTokens(ptACD->id, nTokens);
        text += " Hero " + std::to_string(ptPlayer->nPlayerIndex + 1) + ": +" + std::to_string(nGold) + " gold, +" + std::to_string(nRenown)
                + " Renown, +" + std::to_string(nTokens) + " tokens (" + std::to_string(ptACD->AttributesGetInt(ATTRIBUTE_PVP_TOKENS)) + ").";
        Callout(eResult == PVP_GR_WIN ? "WonGame" : eResult == PVP_GR_LOSS ? "LostGame" : "TieGame", ptPlayer);
    }
    Show("D3Mod_PvP_Result", text);
}

namespace {

SNO GriffythSNO()
{
    static SNO sno = SNOFileLookupGUID(ACTOR_SNO, "A1_UniqueVendor_PVP");
    return sno;
}

bool InTown(const ActorCommonData & tACD)
{
    static SNO snoStory = SNOFileLookupGUID(gptGroupDefLevelArea->GetGroup(), "A1_trOUT_NewTristram");
    static SNO snoAdventure = SNOFileLookupGUID(gptGroupDefLevelArea->GetGroup(), "A1_Tristram_Adventure_Mode_Hub");
    SNO snoArea = ACDGetLevelArea(tACD);
    return snoArea == snoStory || snoArea == snoAdventure;
}

ActorCommonData * FindInWorld(SNO snoActor, SWorldID idWorld)
{
    ACDIterator tIt;
    while (ActorCommonDataIterate(tIt))
    {
        ActorCommonData * ptACD = tIt.ptElement;
        if (ptACD && ptACD->snoActor == snoActor && ptACD->tLocation.tWorldLocation.idSWorld == idWorld)
        {
            return ptACD;
        }
    }
    return NULL;
}

// Where Griffyth stands, from the barkeep, in world units.
const float kGriffythOffsetX = -4.0f;
const float kGriffythOffsetY = 4.0f;
// From the inn's sign, when the barkeep is not there: toward the square.
const float kSignOffsetX = 4.0f;
const float kSignOffsetY = 8.0f;

ACDID gGriffyth = ACDID_INVALID;

ActorCommonData * Griffyth(ActorCommonData & tHero)
{
    ActorCommonData * ptGriffyth = ACDTryToGet(gGriffyth);
    if (ptGriffyth && ptGriffyth->snoActor == GriffythSNO())
    {
        return ptGriffyth;
    }
    gGriffyth = ACDID_INVALID;
    if (GriffythSNO() == SNO_NONE)
    {
        return NULL;
    }
    SWorldID idWorld = tHero.tLocation.tWorldLocation.idSWorld;
    if (ActorCommonData * ptExisting = FindInWorld(GriffythSNO(), idWorld))
    {
        gGriffyth = ptExisting->id;
        return ptExisting;
    }
    // He stands by the Slaughtered Calf Inn: beside its barkeep when the town has its
    // people, otherwise (a game with no quests, such as a D3_LOAD_WORLD test) in front of the
    // inn's sign. The town's world runs out along the Old Tristram Road, so it is the
    // anchor, not the hero, that has to be in New Tristram.
    float flDX = kGriffythOffsetX, flDY = kGriffythOffsetY;
    ActorCommonData * ptAnchor = FindInWorld(SNOFileLookupGUID(ACTOR_SNO, "trOut_Barkeep"), idWorld);
    if (!ptAnchor)
    {
        ptAnchor = FindInWorld(SNOFileLookupGUID(ACTOR_SNO, "trOut_NewTristram_Inn_Sign_Post"), idWorld);
        flDX = kSignOffsetX;
        flDY = kSignOffsetY;
    }
    if (!ptAnchor || !InTown(*ptAnchor))
    {
        return NULL;
    }
    ActorCommonData * ptBarkeep = ptAnchor;
    ActorAddStruct tActorAdd;
    tActorAdd.tSNOName.snoGroup = ACTOR_SNO;
    tActorAdd.tSNOName.snoHandle = GriffythSNO();
    tActorAdd.snoActor = GriffythSNO();
    tActorAdd.hGB.gbid = GriffythSNO();
    tActorAdd.hGB.eType = (GameBalanceType)-1;
    tActorAdd.eMonsterRarity = (MonsterRarity)0;
    tActorAdd.tPlace.idSWorld = idWorld;
    tActorAdd.tPlace.wp = ptBarkeep->tLocation.tWorldLocation.transform.wp;
    tActorAdd.tPlace.wp.x += flDX;
    tActorAdd.tPlace.wp.y += flDY;
    WorldPlace tFound;
    if (SPlayerFindGoodSpawnLocation(tActorAdd.tPlace, tFound, 8.0f))
    {
        tActorAdd.tPlace = tFound;
    }
    tActorAdd.qOrientation = ptBarkeep->tLocation.tWorldLocation.transform.q;
    tActorAdd.dwActorAddFlags |= 1 << ACTORADD_DONT_PERTURB;
    ScenesCommonNavMeshNodeFromPlace(tActorAdd.tPlace, &tActorAdd.tNavMeshHandle, FALSE, FALSE);
    ActorID idActor = GBAdd(tActorAdd);
    gGriffyth = idActor != ACTORID_INVALID ? ACDFindByActor(idActor) : ACDID_INVALID;
    ptGriffyth = ACDTryToGet(gGriffyth);
    if (Trace())
    {
        fprintf(stderr, "pvp mod: Griffyth %s at %.1f,%.1f (by %s at %.1f,%.1f)\n", ptGriffyth ? "placed" : "not placed",
                ptGriffyth ? ptGriffyth->GetPlace().wp.x : 0.0f, ptGriffyth ? ptGriffyth->GetPlace().wp.y : 0.0f,
                SNOToString(ACTOR_SNO, ptBarkeep->snoActor).str(), ptBarkeep->GetPlace().wp.x, ptBarkeep->GetPlace().wp.y);
    }
    return ptGriffyth;
}

}  // namespace

// About once a second, on the server's thread (hooks.cpp).
void D3ModPvpServerUpdate()
{
    if (!d3_mod_on("pvp"))
    {
        return;
    }
    Player * ptPlayer = PlayerGetFirstInGame();
    ActorCommonData * ptHero = ptPlayer ? ACDTryToGet(ptPlayer->idPlayerACD) : NULL;
    if (!ptHero || GameTypeIsPvP())
    {
        return;
    }
    static bool bGiven = false;
    if (!bGiven)
    {
        bGiven = true;
        if (const char * sz = getenv("D3_PVP_TOKENS"))
        {
            PVPAwardTokens(ptHero->id, atoi(sz));
            fprintf(stderr, "pvp mod: gave %d tokens; the hero has %d\n", atoi(sz), ptHero->AttributesGetInt(ATTRIBUTE_PVP_TOKENS));
        }
    }
    static int nDumpIn = getenv("D3_PVP_ACTORS") ? 12 : -1;
    if (nDumpIn > 0 && --nDumpIn == 0)
    {
        ACDIterator tIt;
        while (ActorCommonDataIterate(tIt))
        {
            ActorCommonData * ptACD = tIt.ptElement;
            if (ptACD && ptACD->tLocation.tWorldLocation.idSWorld == ptHero->tLocation.tWorldLocation.idSWorld
                && Vector3D::DistanceSquared(ptACD->GetPlace().wp, ptHero->GetPlace().wp) < 120.0f * 120.0f)
            {
                fprintf(stderr, "pvp mod: near: %s at %.1f,%.1f\n", SNOToString(ACTOR_SNO, ptACD->snoActor).str(), ptACD->GetPlace().wp.x,
                        ptACD->GetPlace().wp.y);
            }
        }
    }
    ActorCommonData * ptGriffyth = Griffyth(*ptHero);
    static bool warp = getenv("D3_PVP_WARP") != NULL;
    if (!ptGriffyth)
    {
        // For tests: D3_PVP_WARP first takes the hero to New Tristram's waypoint (0), as the
        // town's actors exist only near a hero.
        static bool bSentToTown = false;
        if (warp && !bSentToTown)
        {
            bSentToTown = true;
            // The game's own waypoint warp needs the act's waypoint table, which a
            // D3_LOAD_WORLD game lacks; the scenes know where their waypoints stand.
            SGame & tSGame = SGameManager::GameGet();
            TDataArrayIterator<SScene> tIt;
            SWorldID idWorld = ptHero->tLocation.tWorldLocation.idSWorld;
            while (tSGame.ptSScenes->Iterate(tIt))
            {
                SScene * ptScene = tIt.ptElement;
                if (!ptScene->bHasWaypoint || ptScene->tSCD.idSWorld != idWorld)
                {
                    continue;
                }
                CRefString sName = SNOToString(SCENE_SNO, ptScene->tSCD.snoScene);
                WorldPlace tPlace;
                tPlace.idSWorld = idWorld;
                tPlace.wp = ptScene->transWaypoint.wp;
                if (Trace())
                {
                    fprintf(stderr, "pvp mod: waypoint in scene %s at %.0f,%.0f\n", sName.str(), tPlace.wp.x, tPlace.wp.y);
                }
                if (strncmp(sName.str(), "trOut_Tristram_", 15) == 0)  // New Tristram's; the others are the fields' and roads'
                {
                    Target tTarget;
                    tTarget.InitializeFromPlace(tPlace);
                    BOOL bWarped = ACDWarpToTarget(*ptHero, tTarget, 0, 0.0f, FALSE);
                    if (Trace())
                    {
                        fprintf(stderr, "pvp mod: warp to it: %s\n", bWarped ? "done" : "refused");
                    }
                    break;
                }
            }
        }
        return;
    }
    // He has conversations of his own, so the server offers to talk; asked until it does.
    if (!ptGriffyth->AttributesGetInt(MakeAttribKey(ATTRIBUTE_NPC_HAS_INTERACT_OPTIONS, ptPlayer->nPlayerIndex)))
    {
        NPCUpdateConversationIconAndInteraction(*ptGriffyth, *ptPlayer);
        if (!ptGriffyth->AttributesGetInt(FastAttribKey(ATTRIBUTE_NPC_IS_OPERATABLE)))
        {
            ptGriffyth->AttributesSetInt(FastAttribKey(ATTRIBUTE_NPC_IS_OPERATABLE), 1);
            ptGriffyth->AttributesSetInt(MakeAttribKey(ATTRIBUTE_NPC_HAS_INTERACT_OPTIONS, ptPlayer->nPlayerIndex), 1);
        }
        if (Trace())
        {
            fprintf(stderr, "pvp mod: Griffyth npc %d operatable %d interact %d\n", ptGriffyth->AttributesGetInt(FastAttribKey(ATTRIBUTE_IS_NPC)),
                    ptGriffyth->AttributesGetInt(FastAttribKey(ATTRIBUTE_NPC_IS_OPERATABLE)),
                    ptGriffyth->AttributesGetInt(MakeAttribKey(ATTRIBUTE_NPC_HAS_INTERACT_OPTIONS, ptPlayer->nPlayerIndex)));
        }
    }
    if (warp)
    {
        warp = false;
        ActorWarpToActor(ptHero->id, ptGriffyth->id);
    }
    // D3_PVP_TRADE=<n>: talk to him n times, a few seconds apart, as a click would.
    static int nTrades = getenv("D3_PVP_TRADE") ? atoi(getenv("D3_PVP_TRADE")) : 0;
    static int nTick = 0;
    if (nTrades > 0 && ++nTick % 4 == 0)
    {
        nTrades--;
        D3ModPvpVendorOperate(*ptGriffyth, *ptHero);
    }
}

// A hero talks to an NPC, after its important conversations: Griffyth trades tokens.
BOOL D3ModPvpVendorOperate(ActorCommonData & tACDNPC, ActorCommonData & tACDPlayer)
{
    if (!d3_mod_on("pvp"))
    {
        return FALSE;
    }
    if (tACDNPC.snoActor != GriffythSNO() || GriffythSNO() == SNO_NONE)
    {
        return FALSE;
    }
    // Starting his conversation can operate him again (the conversation manager falls
    // back to the NPC's menu); that inner call is his own, and does nothing.
    static bool bInside = false;
    if (bInside)
    {
        return TRUE;
    }
    struct Guard { Guard() { bInside = true; } ~Guard() { bInside = false; } } tGuard;
    Player * ptPlayer = PlayerGetByACD(tACDPlayer.id);
    if (!ptPlayer)
    {
        return TRUE;
    }
    int nCost = ScopedGlobalDefinitionLockR()->nPVPTokenRedemptionCost;
    if (nCost <= 0)
    {
        nCost = 100;
    }
    int nTokens = tACDPlayer.AttributesGetInt(ATTRIBUTE_PVP_TOKENS);
    if (nTokens < nCost)
    {
        SNO snoConv = SNOFileLookupGUID(CONVERSATION_SNO, "PvP_Vendor_InTown");
        if (snoConv != SNO_NONE)
        {
            ConversationMgr::StartConversation(ptPlayer->nPlayerIndex, snoConv, tACDNPC.id, ACDID_INVALID, ACDID_INVALID, ACDID_INVALID,
                                               ACDID_INVALID, 0, FALSE, FALSE);
        }
        Show("D3Mod_PvP_Vendor", "Griffyth the Warmaster trades for " + std::to_string(nCost) + " arena tokens. You have "
                                     + std::to_string(nTokens) + ": win team deathmatches to earn more.",
             tACDPlayer.id);
        return TRUE;
    }
    // The items are made before the tokens are taken, and the tokens are taken only if
    // something was made: a failed roll costs nothing.
    ActorIDArray * ptItems = TreasureClassDropAtActorForPlayer(tACDNPC.id, "PvPVendor_TokenRedemption", tACDPlayer.id, 0.0f, 0.0f);
    int nItems = ptItems ? ptItems->nNumActorIDs : 0;
    if (Trace())
    {
        fprintf(stderr, "pvp mod: Griffyth's roll made %d items\n", nItems);
    }
    if (nItems <= 0)
    {
        Show("D3Mod_PvP_Vendor", "Griffyth has nothing for you right now. Your tokens are kept.", tACDPlayer.id);
        return TRUE;
    }
    tACDPlayer.AttributesSetInt(ATTRIBUTE_PVP_TOKENS, nTokens - nCost);
    SNO snoConv = SNOFileLookupGUID(CONVERSATION_SNO, "PvP_Vendor_InTown1");
    if (snoConv != SNO_NONE)
    {
        ConversationMgr::StartConversation(ptPlayer->nPlayerIndex, snoConv, tACDNPC.id, ACDID_INVALID, ACDID_INVALID, ACDID_INVALID,
                                           ACDID_INVALID, 0, FALSE, FALSE);
    }
    Show("D3Mod_PvP_Vendor", "Griffyth takes " + std::to_string(nCost) + " tokens for " + std::to_string(nItems)
                                 + (nItems == 1 ? " item" : " items") + ". " + std::to_string(nTokens - nCost) + " tokens left.",
         tACDPlayer.id);
    return TRUE;
}

// The mod's text, under its own labels in the PvP string list.
const char * D3ModPvpString(SNO snoStringList, const char * szLabel)
{
    if (!d3_mod_on("pvp"))
    {
        return NULL;
    }
    if (!szLabel)
    {
        return NULL;
    }
    // The client's "new round" banner (SMSG_PVP_ARENA_RESTART) asks the callout list's
    // global (721) for NewRound, which 2.7.7's strings no longer have.
    if (strcmp(szLabel, "NewRound") == 0 && snoStringList == GlobalSNOGet((GlobalSNO)721))
    {
        return "Fight!";
    }
    if (strncmp(szLabel, "D3Mod_PvP_", 10) != 0)
    {
        return NULL;
    }
    auto it = gText.find(szLabel);
    return it != gText.end() ? it->second.c_str() : NULL;
}
