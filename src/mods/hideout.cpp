// The Player hideout mod (D3_MOD_HIDEOUT, setting hideout, at the next start): a place of the
// player's own with a town's services, built when the game starts from the player's own data.
// Nothing of the game's is shipped: the mod holds only names and positions.
//
// What it makes, under SNO numbers of its own (kFirstSno on):
//   a world, D3Mod_Hideout, from a fixed-layout world of the game's (its sky, weather, music)
//   with the layout's scenes in place of its own;
//   a level area that is a town (no monsters, no fighting, the town's own rules);
//   for each scene the hero walks on, a copy that keeps the scenery and lights but not the
//   dungeon's monsters and chests, and has a marker set of ours on top: the services, the
//   starts, the waypoint and the furniture. Scenes marked "fill" are used as they are.
// The services' markers take their tags (size, conversations, scripts) from the marker of the
// same actor in the player's own town scenes, less the ones that hide them outside some part
// of the story, and the rift obelisk brings the three portals it is linked to.
//
// The files are written to <save folder>/hideout/files at each start and are opened through the
// Loose Files mod's hooks (src/mods/loose_files.cpp), which that mod must therefore be built
// in for. They are the player's own data in another order: never pass them on.
//
// The layout is <save folder>/hideout/layout.txt, or, when there is none, the one below, which
// is written to layout-default.txt beside it for copying. One thing per line, positions in the
// world (x runs down the minimap's left edge, y to the right; 1 is about a hero's foot):
//
//     world <name>                          whose sky, weather and music to use
//     title <text>                          the area's name
//     scene <name> <x> <y> [<z>] [fill] [lit]   a scene's corner; fill: scenery only;
//                                           lit: with lanterns over its floor (the builder's are)
//                                           piece <name>: what fills the hole some outdoor tiles have
//     start <x> <y> <angle>                 where heroes arrive
//     place <actor> <x> <y> <angle> [scale [z]]
//
// Angles are in degrees, 0 facing down the minimap (+x) and 90 to its right (+y). Heights come
// from the scene's walkable ground. A name the player's game lacks is skipped and reported.
//
// The builder (src/mods/hideout_builder.cpp, the Mods menu's "Hideout builder") changes the
// layout's scenes and stations from inside the game: the second half of this file reads the list
// of tiles out of the game's random dungeons, adds and removes scenes in the running world, moves
// the services about, and writes layout.txt. Tiles it adds, and those whose services changed, use
// numbers set aside at the start (kSpareSlots).
//
// Ways in: the waypoint map of every act, town portals when "Hideout is home" is on (setting
// hideout_home), the Mods menu's "Go to your hideout", the Cheats mod's "hideout" command, and
// D3_LOAD_WORLD=D3Mod_Hideout for tests.
#include "hideout_builder.h"

#include "X/Client/CPlayer.h"
#include "X/Common/ActorCommonData.h"
#include "X/Common/Definitions/ActDefinition.h"
#include "X/Common/Definitions/Definitions.h"
#include "X/Common/Definitions/GlobalDefinition.h"
#include "X/Common/Definitions/LevelAreaDefinition.h"
#include "X/Common/Definitions/StringListDefinition.h"
#include "X/Common/Definitions/WorldDefinition.h"
#include "X/Common/GlobalSNO.h"
#include "X/Common/InactiveMarker.h"
#include "X/Common/Quests/Quests.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Common/Player.h"
#include "X/Common/SceneCommon.h"
#include "X/Common/Marker/MarkerType.h"
#include "X/Common/Target.h"
#include "X/Common/World.h"
#include "X/Server/Actors/Actors.h"
#include "X/Server/LuaScript/ScriptUtil.h"
#include "X/Server/SPlayer.h"
#include "X/Server/SScene.h"
#include "X/Sigma/MemoryPools.h"
#include "Contrib/Contrib/blz/include/blz/vector.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <random>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

extern "C" const char * d3_save_dir(void);                             // src/nn/fs/fs.cpp
extern "C" void d3_fs_mount(const char * name, const char * folder);   // src/nn/fs/fs.cpp
LPCSTR SNOGroupGetName(const SNOGroup snoGroup);                       // X/Common/SNO/SNOGroups.cpp
LPCSTR SNOGetGroupExtension(SNOGroup snoGroup);                        // X/Common/SNO/SNOGroups.cpp
const SNOGroupInfo * SNOGroupGetInfo(const SNOGroup snoGroup);         // X/Common/SNO/SNOGroups.cpp
void SNOFileAddEntry(SNOTOC::TOCType eType, const SNOGroup snoGroup, const uint32 uGuid, LPCSTR szFileNameNoExtension);  // X/Common/SNO/SNOFiles.cpp
SNOElement * SNOFileOpenForRead(const SNOName & snoname);              // X/Common/SNO/SNOFiles.cpp
void SNOFileClose(SNOElement * ptSNOElement);                          // X/Common/SNO/SNOFiles.cpp

// X/Server/SScene.cpp, X/Common/SceneCommon.cpp, X/Common/World.cpp
SSceneID SSceneAdd(const SNO snoScene, const SceneSpecification & tSceneSpec, const SWorldID idSWorld, const PRTransform & transform, const SSceneID idSSceneParent, const SNO snoSceneGroup, const SNO snoMarkerSetSrc, int32 nMarkerSetSrcIndex, LabelListPooled & listAppliedLabels, BOOL bIsVista);
BOOL SSceneDataArrayIterate(TDataArrayIterator<SScene> & tIterator);
void SceneCommonDataActivate(const SSceneID idSScene);
void WorldCacheSceneValues(SNO snoScene, SceneCachedValues & tCachedValues);
BOOL SPlayerFindGoodSpawnLocation(const WorldPlace & placeStart, WorldPlace & placeResult, float flSearchRadius);  // X/Server/SPlayer.cpp
BOOL ACDWarpToTarget(ActorCommonData & tACDToWarp, const Target & tWarpTarget, const PlayerWarpReason eReason, float flMinWarpRadius, BOOL bFailOnBadLocation);  // X/Server/AI/ActorAI.cpp
void ServerQueueClientUpdate();                    // X/Server/Network/Server.cpp
SNO ActGetLevelAreaByWaypointIndex(int32 nIndex);  // X/Common/Act.cpp
void SGameACDChangeWorld(ACDID idACD, SNO snoWorld, uint32 uEntranceGUID, PlayerWarpReason eReason, float flWarpFadeInSecs,
                         const Player * ptLeadPlayer);  // X/Server/SGame.cpp
SNO ActGetCurrentHubWorldSNO();                    // X/Common/Act.cpp
Act LevelAreaGetAct(SNO snoLevelArea);             // X/Common/Definitions/LevelAreaDefinition.cpp
void ActCacheWaypoints(const Act eAct);            // X/Common/Act.cpp
ACDID D3ModCheatsSpawnBoss(ActorCommonData & tHero, const char * szActor, const Vector3D & wpAt);  // src/mods/cheats.cpp
struct CachedWaypoint  // X/Common/Act.cpp
{
    Act eSourceAct;
    WaypointInfo tInfo;
};
typedef blz::vector<CachedWaypoint, blz::allocator<CachedWaypoint> > CachedWaypointArray;
const CachedWaypointArray & ActGetCachedWaypointArray();  // X/Common/Act.cpp
struct MarkerSetTranslation;
void MarkersCreateInstancesFromMarkerSetSNO(SWorldID idSWorld, const PRTransform & transformSceneToWorld, SSceneID idSScene, SNO snoMarkerSet, const MarkerSetTranslation * ptTranslate, uint32 dwMarkersetCreateOptions, uint16 nAdventureParentIndex);  // X/Common/Marker/Marker.cpp
void InactiveMarkerFree(InactiveBaseMarker * ptInactiveMarker);  // X/Common/InactiveMarker.cpp
void D3ModLooseForget(int32 snoGroup, uint32 uGuid);  // src/mods/loose_files.cpp

namespace
{
const char * const kWorld = "D3Mod_Hideout";
const int kActSix = 6;  // has only zones that were made here; its number on the waypoint map is 500
const char * const kLevelArea = "A1_D3Mod_Hideout";  // LevelAreaGetAct reads the act off the name
const uint32 kFirstSno = 930000;                     // above every number the game uses
const uint32 kTownStart = 172;                       // the number of every town's return start
const uint32 kZoneStart = 199172;                    // the number of a zone's start: one of those the game gives out itself, from 100000 up

// Kulle's archive: a sunken court with his orrery under a small sun, a wing on three sides and the round
// landing on the fourth, over the abyss.
const char * const kDefaultLayout = R"(# The Player hideout's layout (src/mods/hideout.cpp says what the lines mean).
# Copy this file to layout.txt and change that one; this one is written again at each start.
title The Nephalem's Archive
world a2dun_Zolt_Lobby

scene a2dun_Zolt_NSEW_01_CenterpieceA 200 200
scene a2dun_Zolt_N_Portal 400 200
scene a2dun_Zolt_E_01 200 0
scene a2dun_Zolt_W_01 200 400
scene a2dun_Zolt_S_01 0 200
scene a2dun_Zolt_02_Filler_Library 0 0 fill
scene a2dun_Zolt_Filler_Contraption_B 0 400 fill
scene a2dun_Zolt_Filler_Contraption_B 400 0 fill
scene a2dun_Zolt_02_Filler_Library 400 400 fill

# The landing: arrival, stash, armory, rifts, bounties.
start 412 292 180
place Waypoint 428 280 0
place hearthPortal 440 258 0
place Player_Shared_Stash 396 244 90
place EquipmentManagerTest 396 318 -90
place x1_OpenWorld_LootRunObelisk_B 462 290 180
place X1_LR_Nephalem 455 312 200
place Tyrael_Heaven 452 244 150

# West wing: the forge and the mystic.
place Blacksmith_Crafting_Backbone 247 162 90
place PT_Blacksmith 250 184 90
place Mystic_Crafting_Backbone_Keep 312 178 90
place PT_Mystic 310 182 90

# East wing: the jeweler, Kadala and the merchant.
place Jeweler_Crafting_Backbone 238 412 -90
place PT_Jeweler 250 402 -35
place X1_A5_UniqueVendor_Collector 284 432 -90
place X1_RandomItemNPC 314 402 -90

# North wing: Kanai's Cube, Urshi and the followers.
place KanaiCube_Stand 172 280 0
place P1_LR_TieredRift_Nephalem 184 318 0
place Templar 186 240 0
place Scoundrel 176 252 20
place Enchantress 192 228 45

# The court: Kulle's orrery among blue fires.
place a2dun_Zolt_Centerpiece_A 281 279 0
place x1_Pand_Ext_SmallTorch 252 252 0 1.8 -12.5
place x1_Pand_Ext_SmallTorch 252 306 0 1.8 -12.5
place x1_Pand_Ext_SmallTorch 308 252 0 1.8 -12.5
place x1_Pand_Ext_SmallTorch 308 306 0 1.8 -12.5
place x1_Pand_Ext_SmallTorch 281 246 0 1.8 -12.5
place x1_Pand_Ext_SmallTorch 281 313 0 1.8 -12.5
place trOut_OldTristram_Lantern_On 262 262 0 1.3 8
place trOut_OldTristram_Lantern_On 300 298 0 1.3 8
place a2dun_zolt_random_Lightbeam1 281 279 0 1 -5
place a2dun_zolt_centerpiece_orb 281 279 0 1 1

# Lanterns, hanging in the air as everything here does.
place trOut_OldTristram_Lantern_On 414 262 0 1.3 14
place trOut_OldTristram_Lantern_On 414 302 0 1.3 14
place trOut_OldTristram_Lantern_On 452 240 0 1.3 14
place trOut_OldTristram_Lantern_On 446 322 0 1.3 14
place trOut_OldTristram_Lantern_On 360 280 0 1.3 14
place trOut_OldTristram_Lantern_On 280 218 0 1.3 14
place trOut_OldTristram_Lantern_On 262 190 0 1.3 14
place trOut_OldTristram_Lantern_On 296 190 0 1.3 14
place trOut_OldTristram_Lantern_On 280 160 0 1.3 14
place trOut_OldTristram_Lantern_On 280 342 0 1.3 14
place trOut_OldTristram_Lantern_On 255 388 0 1.3 14
place trOut_OldTristram_Lantern_On 305 388 0 1.3 14
place trOut_OldTristram_Lantern_On 262 424 0 1.3 14
place trOut_OldTristram_Lantern_On 304 424 0 1.3 14
place trOut_OldTristram_Lantern_On 218 280 0 1.3 14
place trOut_OldTristram_Lantern_On 196 250 0 1.3 14
place trOut_OldTristram_Lantern_On 196 308 0 1.3 14
place trOut_OldTristram_Lantern_On 170 262 0 1.3 14

# Furniture, for a library that is lived in.
place a2dun_Zolt_Desk_Scrolls_A 280 440 -90
place a2dun_Zolt_Book_Holder_A 164 296 0
place a2dun_Zolt_Table_A_03_Scrolls 200 330 0
place a2dun_Zolt_Books_Full_Wall_A 160 310 0
place a2dun_Zolt_Books_Full_Wall_B 160 250 0
place a2dun_zolt_WeaponRack_A 236 196 90
)";

struct Scene
{
    std::string sName;
    float x = 0, y = 0, z = 0;
    bool bFill = false;
    bool bLit = false;
    SNO snoSource = SNO_NONE;
    uint32 uScene = 0;       // the copy's number, or the source's for a fill
    uint32 uMarkers = 0;     // our marker set's
    float w = 0, h = 0;      // along x and y
    struct Cell
    {
        float x0, y0, z0, x1, y1, z1;
    };
    std::vector<Cell> aCells;
    // Some outdoor tiles have a hole which the game fills with one of several pieces: small scenes.
    std::string sPiece;
    SNO snoPiece = SNO_NONE, snoSlot = SNO_NONE;  // snoSlot: what the tile's marker for it names
    uint32 uPiece = 0;                            // the copy's number, or the game's own for a zone's
    float px = 0, py = 0, pz = 0;                 // where in the tile
    std::vector<uint8> aPieceLabels;              // which events it may have
};

struct Placed
{
    std::string sActor;
    float x = 0, y = 0, flAngle = 0, flScale = 0, z = 0;
    bool bHasZ = false;
    bool bStart = false;
    bool bBoss = false;      // a zone's only, as are these: no marker, the mod adds it (ZoneUpdate)
    std::string sTo;         // where a way out leads: a zone's file, "hideout" or "town"
    int nExit = 0;           // which of the builder's ways out it is, from 1
};

struct Layout
{
    std::string sWorld, sTitle;
    std::string sSpawnLike;  // a zone's only, as are these
    int nAct = 0;
    float flDensity = 1;
    bool bPin = false;       // on the act's map at a place of the player's choice
    int nPinX = 0, nPinY = 0;
    std::vector<Scene> aScenes;
    std::vector<Placed> aPlaced;
    // A zone's only: monsters that take the place of some of the ordinary ones it borrows, as
    // (actor, percent of the ordinary groups). An Asset Studio monster, say (D3_SNO_DIR).
    std::vector<std::pair<std::string, float>> aMonsters;
};

typedef std::vector<uint8> Bytes;

const uint32 kHeader = 0x10;  // the file header; offsets in a file count from its end

std::mutex gFilesMutex;                    // for the two maps, which the loading threads read
std::set<uint32> gLit;                     // the scenes of ours that have lanterns (the server's thread)
std::map<uint64, std::string> gFiles;      // (group, number) -> path in the d3hideout mount
std::map<uint32, SNO> gSource;             // one of our numbers -> the game's file it was made from
Layout gLayout;
bool gMine;                                // it is the player's own layout.txt
bool gReady;

void SetSource(uint32 uSno, SNO snoSource)
{
    std::lock_guard<std::mutex> tLock(gFilesMutex);
    gSource[uSno] = snoSource;
}

template <class T> T Get(const Bytes & b, size_t o)
{
    T v{};
    if (o + sizeof v <= b.size())
    {
        memcpy(&v, b.data() + o, sizeof v);
    }
    return v;
}
template <class T> void Put(Bytes & b, size_t o, T v)
{
    if (o + sizeof v <= b.size())
    {
        memcpy(b.data() + o, &v, sizeof v);
    }
}
// Adds bytes at the end, 8-aligned, and returns where (as a file's offsets count).
uint32 Append(Bytes & b, const Bytes & aData)
{
    while (b.size() % 8)
    {
        b.push_back(0);
    }
    uint32 uAt = (uint32)b.size();
    b.insert(b.end(), aData.begin(), aData.end());
    return uAt;
}
void PutArray(Bytes & b, size_t o, const Bytes & aData)
{
    uint32 uAt = aData.empty() ? 0 : Append(b, aData);
    Put<uint32>(b, o, uAt);
    Put<uint32>(b, o + 4, (uint32)aData.size());
}

// One of the game's files, read by parts. Offsets count from its definition.
class GameFile
{
public:
    GameFile(SNOGroup snoGroup, SNO sno)
    {
        if (sno != SNO_NONE && SNOFileExists(snoGroup, sno))
        {
            m_pt = SNOFileOpenForRead(SNOName(snoGroup, sno));
        }
    }
    ~GameFile()
    {
        if (m_pt)
        {
            SNOFileClose(m_pt);
        }
    }
    GameFile(const GameFile &) = delete;
    GameFile & operator=(const GameFile &) = delete;
    explicit operator bool() const { return m_pt != NULL; }
    Bytes Read(uint32 uOffset, uint32 uSize)
    {
        Bytes b(uSize);
        if (m_pt && uSize)
        {
            SNOFileRead(m_pt, uOffset, uSize, b.data());
        }
        return b;
    }
    // The array a {offset, size} pair at <o> of <b> names.
    Bytes Array(const Bytes & b, size_t o) { return Read(Get<uint32>(b, o), Get<uint32>(b, o + 4)); }

private:
    SNOElement * m_pt = NULL;
};

const char * const kExitActor = "Dungeon_Stone_Portal";  // a zone's way out

// Whether a name has some letters in it, small or capital.
bool HasText(const char * sz, const char * szWhat)
{
    for (; *sz; sz++)
    {
        if (strncasecmp(sz, szWhat, strlen(szWhat)) == 0)
        {
            return true;
        }
    }
    return false;
}

std::string Folder() { return std::string(d3_save_dir()) + "/hideout"; }

bool Parse(std::istream & f, Layout & tLayout)
{
    std::string sLine;
    while (std::getline(f, sLine))
    {
        while (!sLine.empty() && (sLine.back() == '\r' || sLine.back() == ' '))
        {
            sLine.pop_back();
        }
        std::istringstream s(sLine);
        std::string sWord;
        if (!(s >> sWord) || sWord[0] == '#')
        {
            continue;
        }
        bool bOk = true;
        if (sWord == "world")
        {
            bOk = !!(s >> tLayout.sWorld);
        }
        else if (sWord == "title")
        {
            std::getline(s >> std::ws, tLayout.sTitle);
        }
        else if (sWord == "spawnlike")
        {
            bOk = !!(s >> tLayout.sSpawnLike);
        }
        else if (sWord == "act")
        {
            int n = 0;
            bOk = s >> n && n >= 1 && n <= kActSix;
            tLayout.nAct = bOk ? n : 0;
        }
        else if (sWord == "density")
        {
            float fl = 0;
            bOk = s >> fl && fl >= 0 && fl <= 10;
            tLayout.flDensity = bOk ? fl : 1;
        }
        else if (sWord == "monster")
        {
            std::string sActor;
            float fl = 0;
            bOk = s >> sActor >> fl && fl > 0 && fl <= 100 && tLayout.aMonsters.size() < 8;
            if (bOk)
            {
                tLayout.aMonsters.emplace_back(sActor, fl);
            }
        }
        else if (sWord == "pin")
        {
            bOk = tLayout.bPin = !!(s >> tLayout.nPinX >> tLayout.nPinY);
        }
        else if (sWord == "boss")
        {
            Placed t;
            t.bBoss = true;
            bOk = !!(s >> t.sActor >> t.x >> t.y >> t.flAngle);
            if (bOk)
            {
                tLayout.aPlaced.push_back(t);
            }
        }
        else if (sWord == "exit")
        {
            Placed t;
            t.sActor = kExitActor;
            bOk = !!(s >> t.sTo >> t.x >> t.y >> t.flAngle);
            if (bOk)
            {
                t.nExit = 1;
                for (const Placed & p : tLayout.aPlaced)
                {
                    t.nExit += p.nExit != 0;
                }
                tLayout.aPlaced.push_back(t);
            }
        }
        else if (sWord == "scene")
        {
            Scene t;
            std::string sFill;
            bOk = !!(s >> t.sName >> t.x >> t.y);
            while (s >> sFill)
            {
                if (sFill == "fill")
                {
                    t.bFill = true;
                }
                else if (sFill == "lit")
                {
                    t.bLit = true;
                }
                else if (sFill == "piece")
                {
                    bOk = bOk && s >> t.sPiece;
                }
                else
                {
                    t.z = strtof(sFill.c_str(), NULL);
                }
            }
            if (bOk)
            {
                tLayout.aScenes.push_back(t);
            }
        }
        else if (sWord == "start" || sWord == "place")
        {
            Placed t;
            t.bStart = sWord == "start";
            t.sActor = "Start_Location_0";
            bOk = (t.bStart || s >> t.sActor) && s >> t.x >> t.y >> t.flAngle;
            if (bOk && s >> t.flScale && s >> t.z)
            {
                t.bHasZ = true;
            }
            if (bOk)
            {
                tLayout.aPlaced.push_back(t);
            }
        }
        else
        {
            bOk = false;
        }
        if (!bOk)
        {
            fprintf(stderr, "hideout: cannot read the layout's line \"%s\"\n", sLine.c_str());
        }
    }
    return !tLayout.sWorld.empty() && !tLayout.aScenes.empty();
}

bool Save(SNOGroup snoGroup, uint32 uSno, const Bytes & aDefinition)
{
    const SNOGroupInfo * ptInfo = SNOGroupGetInfo(snoGroup);
    if (!ptInfo)
    {
        return false;
    }
    std::string sFile = std::string(SNOGroupGetName(snoGroup)) + "/" + std::to_string(uSno) + SNOGetGroupExtension(snoGroup);
    mkdir((Folder() + "/files/" + SNOGroupGetName(snoGroup)).c_str(), 0755);
    std::ofstream f(Folder() + "/files/" + sFile, std::ios::binary | std::ios::trunc);
    uint32 aHeader[4] = {0xDEADBEEF, (uint32)ptInfo->tVersions.GetVersion(SIGMAPLATFORM_UNKNOWN), 0, 0};
    f.write((const char *)aHeader, sizeof aHeader);
    f.write((const char *)aDefinition.data(), (std::streamsize)aDefinition.size());
    f.close();
    if (!f)
    {
        fprintf(stderr, "hideout: cannot write %s\n", sFile.c_str());
        return false;
    }
    {
        std::lock_guard<std::mutex> tLock(gFilesMutex);
        gFiles[((uint64)(uint32)snoGroup << 32) | uSno] = "d3hideout:/" + sFile;
    }
    D3ModLooseForget(snoGroup, uSno);
    return true;
}

// Marker (X/Common/Marker/Marker.h): 0x58 bytes.
enum
{
    MARKER = 0x58,
    M_HASH = 0x0,
    M_TYPE = 0x8,
    M_ROTATION = 0xc,   // x, y, z, w
    M_POSITION = 0x1c,
    M_SNONAME = 0x28,
    M_TAGS = 0x30,      // a count, then {type, key, value}
    M_LINK_COUNT = 0x40,
    M_LINKS = 0x44,     // {marker's hash, link's name's hash}
};

struct Tag
{
    uint32 uType, uKey, uValue;
};

struct MarkerData
{
    SNO snoActor = SNO_NONE;
    uint32 uHash = 0;
    float x = 0, y = 0, z = 0, flAngle = 0;
    std::vector<Tag> aTags;
    Bytes aLinks;
};

// The player's own town scenes, in the order their markers are looked through.
const char * const kTownSets[] = {
    "X1_Westmarch_Hub_E03_S03 (Encounters)",
    "X1_Westmarch_Hub_E02_S03 (Encounters)",
    "X1_Westmarch_Hub_E03_S02 (Encounters)",
    "trOut_Tristram_E10_S15 (Open World)",
    "a3dun_vendors_A_E01_S02 (Encounters)",
    "a3dun_vendors_A_E01_S02 (Equipment Manager)",
};
std::vector<MarkerData> gTown;

void ReadTowns()
{
    for (const char * szSet : kTownSets)
    {
        GameFile f(MARKERSET_SNO, SNOFileLookupGUID(MARKERSET_SNO, szSet));
        if (!f)
        {
            fprintf(stderr, "hideout: no %s in this game's data\n", szSet);
            continue;
        }
        Bytes aMarkers = f.Array(f.Read(0, 0xc8), 0xc);
        for (size_t o = 0; o + MARKER <= aMarkers.size(); o += MARKER)
        {
            if (Get<int32>(aMarkers, o + M_SNONAME) != ACTOR_SNO)
            {
                continue;
            }
            MarkerData t;
            t.snoActor = Get<int32>(aMarkers, o + M_SNONAME + 4);
            t.uHash = Get<uint32>(aMarkers, o + M_HASH);
            t.x = Get<float>(aMarkers, o + M_POSITION);
            t.y = Get<float>(aMarkers, o + M_POSITION + 4);
            t.z = Get<float>(aMarkers, o + M_POSITION + 8);
            Bytes aTags = f.Array(aMarkers, o + M_TAGS);
            for (size_t k = 0; aTags.size() >= 4 && k < Get<uint32>(aTags, 0); k++)
            {
                t.aTags.push_back(Get<Tag>(aTags, 4 + k * 12));
            }
            t.aLinks = f.Array(aMarkers, o + M_LINKS);
            gTown.push_back(t);
        }
    }
}

// Tags that keep a service to a part of the story or a kind of game (MarkerTags.h).
bool Hides(uint32 uKey)
{
    switch (uKey)
    {
    case 0x80100:  // QUESTRANGE
    case 0x80110:  // UNLOCKED_QUESTRANGE
    case 0x80805:  // DISABLED_IN_OPEN_WORLD
    case 0x806:    // DISABLED_IN_STORY_MODE
    case 0x807:    // ENABLED_IN_DUNGEON_FINDER
    case 0x80400:  // ONLY_SPAWN_IN_LEVEL_AREA
        return true;
    default:
        return false;
    }
}

const MarkerData * FindTown(SNO snoActor)
{
    for (const MarkerData & t : gTown)
    {
        if (t.snoActor == snoActor)
        {
            return &t;
        }
    }
    return NULL;
}

// The ground's height, or false off the scene's walkable ground.
bool Height(const Scene & tScene, float x, float y, float & z)
{
    for (const Scene::Cell & c : tScene.aCells)
    {
        if (x >= c.x0 && x <= c.x1 && y >= c.y0 && y <= c.y1)
        {
            z = c.z1;
            return true;
        }
    }
    return false;
}

// The walkable spot nearest to one that is not, for a service on a tile it was not laid out for.
bool NearestGround(const Scene & tScene, float & x, float & y, float & z)
{
    float flBest = 1e9f, flX = x, flY = y;
    for (const Scene::Cell & c : tScene.aCells)
    {
        float flInX = std::min(5.0f, (c.x1 - c.x0) / 2), flInY = std::min(5.0f, (c.y1 - c.y0) / 2);
        float cx = std::max(c.x0 + flInX, std::min(c.x1 - flInX, x));
        float cy = std::max(c.y0 + flInY, std::min(c.y1 - flInY, y));
        float fl = (cx - x) * (cx - x) + (cy - y) * (cy - y);
        if (fl < flBest)
        {
            flBest = fl;
            flX = cx;
            flY = cy;
            z = c.z1;
        }
    }
    x = flX;
    y = flY;
    return flBest < 1e9f;
}

Scene * SceneAt(Layout & tLayout, float x, float y)
{
    for (Scene & t : tLayout.aScenes)
    {
        if (!t.bFill && x >= t.x && y >= t.y && x < t.x + t.w && y < t.y + t.h)
        {
            return &t;
        }
    }
    return NULL;
}

// MarkerSetDefinition (X/Common/Definitions/MarkerSetDefinition.h): 0xc8 bytes.
// <bSlot>: with the marker for the tile's piece, for a copy that does not have the tile's own.
Bytes BuildMarkerSet(uint32 uSno, std::vector<MarkerData> aMarkers, const Scene & tScene, bool bSlot = true)
{
    const size_t uSlot = bSlot && tScene.snoPiece != SNO_NONE ? aMarkers.size() : (size_t)-1;
    if (uSlot != (size_t)-1)
    {
        MarkerData t;
        t.snoActor = tScene.snoSlot;
        t.uHash = 0x48430000;
        t.x = tScene.px;
        t.y = tScene.py;
        t.z = tScene.pz;
        aMarkers.push_back(t);
    }
    Bytes b(0xc8);
    Put<uint32>(b, 0, uSno);
    Bytes aData(aMarkers.size() * MARKER);
    uint32 uMarkers = Append(b, aData);
    Put<uint32>(b, 0xc, uMarkers);
    Put<uint32>(b, 0x10, (uint32)aData.size());
    Bytes aSpecial;
    for (size_t i = 0; i < aMarkers.size(); i++)
    {
        const MarkerData & t = aMarkers[i];
        size_t o = uMarkers + i * MARKER;
        Put<uint32>(b, o + M_HASH, t.uHash);
        float flHalf = t.flAngle * 3.14159265f / 360.0f;
        Put<float>(b, o + M_ROTATION + 8, sinf(flHalf));
        Put<float>(b, o + M_ROTATION + 12, cosf(flHalf));
        Put<float>(b, o + M_POSITION, t.x);
        Put<float>(b, o + M_POSITION + 4, t.y);
        Put<float>(b, o + M_POSITION + 8, t.z);
        Put<int32>(b, o + M_TYPE, i == uSlot ? MARKERTYPE_SCENE_LOCATION : 0);
        Put<int32>(b, o + M_SNONAME, i == uSlot ? SCENEGROUP_SNO : ACTOR_SNO);
        Put<int32>(b, o + M_SNONAME + 4, t.snoActor);
        Bytes aTags(4 + t.aTags.size() * 12);
        Put<uint32>(aTags, 0, (uint32)t.aTags.size());
        for (size_t k = 0; k < t.aTags.size(); k++)
        {
            Put(aTags, 4 + k * 12, t.aTags[k]);
        }
        PutArray(b, o + M_TAGS, aTags);
        Put<uint32>(b, o + M_LINK_COUNT, (uint32)(t.aLinks.size() / 8));
        PutArray(b, o + M_LINKS, t.aLinks);
        // The special markers are the ones looked at as a world is made: starts, portals,
        // waypoints, town portals. Those that are none of these are passed over.
        aSpecial.push_back((uint8)i);
        aSpecial.push_back((uint8)(i >> 8));
    }
    Put<float>(b, 0x90, tScene.w / 2);  // aabbBounds: centre, half size
    Put<float>(b, 0x94, tScene.h / 2);
    Put<float>(b, 0x98, 0.0f);
    Put<float>(b, 0x9c, tScene.w / 2);
    Put<float>(b, 0xa0, tScene.h / 2);
    Put<float>(b, 0xa4, 50.0f);
    Put<uint32>(b, 0xa8, 3);   // dwMarkerSetFlags, as the towns' sets have
    Put<int32>(b, 0xac, -1);   // nLabel: always used
    Put<int32>(b, 0xb0, (int32)aMarkers.size());
    PutArray(b, 0xb4, aSpecial);
    return b;
}

// SceneDefinition (X/Common/Definitions/SceneDefinition.h): 0x218 bytes, then its arrays.
bool ReadScene(Scene & tScene)
{
    tScene.snoSource = SNOFileLookupGUID(SCENE_SNO, tScene.sName.c_str());
    GameFile f(SCENE_SNO, tScene.snoSource);
    if (!f)
    {
        fprintf(stderr, "hideout: no scene %s in this game's data\n", tScene.sName.c_str());
        return false;
    }
    Bytes b = f.Read(0, 0x218);
    tScene.w = Get<int32>(b, 0x40) * 2.5f;  // navigation squares
    tScene.h = Get<int32>(b, 0x44) * 2.5f;
    Bytes aCells = f.Array(b, 0x190);       // {min, max, flags...}, 0x20 bytes
    for (size_t o = 0; o + 0x20 <= aCells.size(); o += 0x20)
    {
        if (Get<uint16>(aCells, o + 0x18) & 1)  // walkable
        {
            tScene.aCells.push_back(Get<Scene::Cell>(aCells, o));
        }
    }
    return true;
}

struct SubPiece
{
    SNO sno;
    Bytes aLabels;
};
std::map<SNO, std::vector<SubPiece>> gPieces;  // a tile -> what its hole may be filled with

// From every world's clusters (X/Common/Clusters.h): which tiles are in one, and the pieces the
// game has for it when there is nothing special.
void ReadPieces()
{
    PooledSNONameList listWorlds(GetSnoNameListPool());
    SNOFileEnumerateSNOsForGroup(WORLD_SNO, &listWorlds);
    for (POS pos = listWorlds.GetHeadPosition(); pos;)
    {
        const SNO snoWorld = listWorlds.GetNext(pos).snoHandle;
        if ((uint32)snoWorld >= kFirstSno)
        {
            continue;
        }
        GameFile f(WORLD_SNO, snoWorld);
        if (!f)
        {
            continue;
        }
        const Bytes aServer = f.Array(f.Read(0, 0x20), 0x10);
        if (aServer.size() != 0x90)
        {
            continue;
        }
        std::map<uint32, std::vector<SubPiece>> tClusters;
        const Bytes aClusters = f.Array(aServer, 0x50);
        const uint32 CLUSTER = 0xb8, ENTRY = 0x20;
        for (size_t c = 0; c + CLUSTER <= aClusters.size(); c += CLUSTER)
        {
            std::vector<SubPiece> & a = tClusters[Get<uint32>(aClusters, c + 0x80)];
            const Bytes aEntries = f.Array(aClusters, c + 0xb0);
            for (size_t e = 0; e + ENTRY <= aEntries.size(); e += ENTRY)
            {
                const SNO sno = Get<int32>(aEntries, e);
                if (Get<int32>(aEntries, e + 4) > 0 && SNOFileExists(SCENE_SNO, sno))
                {
                    a.push_back({sno, f.Array(aEntries, e + 0x18)});
                }
            }
        }
        auto Use = [&](SNO snoTile, uint32 uCluster) {
            const auto it = tClusters.find(uCluster);
            if (snoTile == SNO_NONE || it == tClusters.end())
            {
                return;
            }
            std::vector<SubPiece> & a = gPieces[snoTile];
            for (const SubPiece & t : it->second)
            {
                if (std::none_of(a.begin(), a.end(), [&](const SubPiece & o) { return o.sno == t.sno; }))
                {
                    a.push_back(t);
                }
            }
        };
        if (tClusters.empty())
        {
            continue;
        }
        const Bytes aParams = f.Array(aServer, 0x0);
        for (size_t p = 0; p + 0x78 <= aParams.size(); p += 0x78)
        {
            const Bytes aTiles = f.Array(aParams, p);
            for (size_t t = 0; t + 0x50 <= aTiles.size(); t += 0x50)
            {
                Use(Get<int32>(aTiles, t + 8), Get<uint32>(aTiles, t + 0x48));
            }
        }
        const Bytes aChunks = f.Array(f.Array(aServer, 0x10), 0);
        for (size_t c = 0; c + 0x100 <= aChunks.size(); c += 0x100)
        {
            Use(Get<int32>(aChunks, c + 4), Get<uint32>(aChunks, c + 0xac));
        }
    }
    for (auto & kv : gPieces)
    {
        // Ways down to places that are not there are only for a tile that has nothing else.
        std::vector<SubPiece> aPlain;
        for (const SubPiece & t : kv.second)
        {
            const CRefString sName = SNOToString(SCENE_SNO, t.sno, FALSE);
            bool bPlain = true;
            for (const char * szWhat : {"Entrance", "Waypoint", "Dungeon", "Cellar"})
            {
                bPlain = bPlain && !HasText(sName.str(), szWhat);
            }
            if (bPlain)
            {
                aPlain.push_back(t);
            }
        }
        if (!aPlain.empty())
        {
            kv.second.swap(aPlain);
        }
    }
    fprintf(stderr, "hideout: %zu tiles have a piece put in\n", gPieces.size());
}

// Finds a tile's hole and the piece for it: the one its line names, or else the <uPick>th. Its floor
// counts as the tile's from then on.
void AddPiece(Scene & t, uint32 uPick = 0)
{
    if (t.bFill)
    {
        return;
    }
    bool bSlot = false;
    GameFile f(SCENE_SNO, t.snoSource);
    const Bytes aSets = f.Array(f.Read(0, 0x218), 0x120);
    for (size_t o = 0; o + 4 <= aSets.size() && !bSlot; o += 4)
    {
        GameFile fSet(MARKERSET_SNO, Get<int32>(aSets, o));
        if (!fSet)
        {
            continue;
        }
        const Bytes bSet = fSet.Read(0, 0xc8);
        const Bytes aSpecial = fSet.Array(bSet, 0xb4);
        for (size_t i = 0; i + 2 <= aSpecial.size() && !bSlot; i += 2)
        {
            const Bytes m = fSet.Read(Get<uint32>(bSet, 0xc) + Get<uint16>(aSpecial, i) * MARKER, MARKER);
            if (Get<int32>(m, M_TYPE) == MARKERTYPE_SCENE_LOCATION)
            {
                bSlot = true;
                t.px = floorf(Get<float>(m, M_POSITION) / 2.5f) * 2.5f;
                t.py = floorf(Get<float>(m, M_POSITION + 4) / 2.5f) * 2.5f;
                t.pz = Get<float>(m, M_POSITION + 8);
                t.snoSlot = Get<int32>(m, M_SNONAME + 4);
            }
        }
    }
    if (!bSlot)
    {
        t.sPiece.clear();
        return;
    }
    static bool sbRead;
    if (!sbRead)
    {
        sbRead = true;
        ReadPieces();
    }
    const std::vector<SubPiece> & a = gPieces[t.snoSource];
    Scene p;
    p.sName = t.sPiece;
    if (p.sName.empty() || SNOFileLookupGUID(SCENE_SNO, p.sName.c_str()) == SNO_NONE)
    {
        if (a.empty())
        {
            return;  // the game leaves it as it is too
        }
        p.sName = SNOToString(SCENE_SNO, a[uPick % a.size()].sno, FALSE).str();
    }
    if (!ReadScene(p))
    {
        return;
    }
    t.sPiece = p.sName;
    t.snoPiece = p.snoSource;
    t.uPiece = (uint32)p.snoSource;
    t.aPieceLabels.clear();
    for (const SubPiece & o : a)
    {
        if (o.sno == t.snoPiece)
        {
            t.aPieceLabels = o.aLabels;
        }
    }
    for (Scene::Cell & c : p.aCells)
    {
        c.x0 += t.px;
        c.x1 += t.px;
        c.y0 += t.py;
        c.y1 += t.py;
        c.z0 += t.pz;
        c.z1 += t.pz;
    }
    t.aCells.insert(t.aCells.begin(), p.aCells.begin(), p.aCells.end());
}

// The clusters of a world of ours: one for each tile with a piece, with that piece in it. The tile's
// chunk has the same number.
uint32 ClusterOf(const Layout & tLayout, const Scene & t)
{
    return t.snoPiece == SNO_NONE ? (uint32)-1 : (uint32)(&t - tLayout.aScenes.data()) + 1;
}

void PutClusters(Bytes & b, uint32 uServer, const Layout & tLayout)
{
    const uint32 CLUSTER = 0xb8;
    Bytes aClusters;
    std::vector<const Scene *> aWith;
    for (const Scene & t : tLayout.aScenes)
    {
        if (t.snoPiece == SNO_NONE)
        {
            continue;
        }
        Bytes c(CLUSTER);
        snprintf((char *)c.data(), 0x80, "Piece %zu", aWith.size() + 1);
        Put<uint32>(c, 0x80, ClusterOf(tLayout, t));
        Put<int32>(c, 0x98, -1);  // no condition
        Put<int32>(c, 0xa0, 1);
        aClusters.insert(aClusters.end(), c.begin(), c.end());
        aWith.push_back(&t);
    }
    for (uint32 o = 0x38; o < 0x58; o += 4)  // nSceneClusterIDNext, tSceneClusterSet
    {
        Put<uint32>(b, uServer + o, 0);
    }
    Put<int32>(b, uServer + 0x38, (int32)tLayout.aScenes.size() + 1);
    Put<int32>(b, uServer + 0x40, (int32)aWith.size());
    PutArray(b, uServer + 0x50, aClusters);
    const uint32 uClusters = Get<uint32>(b, uServer + 0x50);
    for (size_t i = 0; i < aWith.size(); i++)
    {
        Bytes e(0x20);
        Put<uint32>(e, 0, aWith[i]->uPiece);
        Put<int32>(e, 4, 10);
        Put<int32>(e, 8, (int32)(aWith[i]->aPieceLabels.size() / 8));
        const uint32 uGroup = uClusters + (uint32)i * CLUSTER + 0x98;
        PutArray(b, uGroup + 0x18, e);
        PutArray(b, Get<uint32>(b, uGroup + 0x18) + 0x18, aWith[i]->aPieceLabels);
    }
}

// <bAll>: with everything of its own, as a zone's.
Bytes CopyScene(const Scene & tScene, bool bAll = false)
{
    GameFile f(SCENE_SNO, tScene.snoSource);
    Bytes b = f.Read(0, 0x218);
    uint32 uEnd = 0x218;
    for (uint32 o : {0x80, 0x90, 0xa0, 0xe0, 0x120, 0x168, 0x190, 0x1a8, 0x1d0, 0x1e8, 0x200})
    {
        if (Get<uint32>(b, o + 4))
        {
            uEnd = std::max(uEnd, Get<uint32>(b, o) + Get<uint32>(b, o + 4));
        }
    }
    b = f.Read(0, uEnd);
    Put<uint32>(b, 0, tScene.uScene);
    // The scenery's and the lights' marker sets stay; monsters, chests and quests do not.
    Bytes aSets = f.Array(b, 0x120);
    Bytes aKept;
    auto Keep = [&](SNO sno) {
        aKept.resize(aKept.size() + 4);
        Put<int32>(aKept, aKept.size() - 4, sno);
    };
    for (size_t o = 0; o + 4 <= aSets.size(); o += 4)
    {
        SNO sno = Get<int32>(aSets, o);
        if (bAll && sno != SNO_NONE)
        {
            Keep(sno);
            continue;
        }
        for (const char * szWhat : {"", " (Lighting)", " (Props)"})
        {
            if (sno != SNO_NONE && sno == SNOFileLookupGUID(MARKERSET_SNO, (tScene.sName + szWhat).c_str()))
            {
                Keep(sno);
            }
        }
    }
    Keep((SNO)tScene.uMarkers);
    PutArray(b, 0x120, aKept);
    return b;
}

// WorldDefinition (X/Common/Definitions/WorldDefinition.h), as tools/port10/world.py builds one.
Bytes BuildWorld(const Layout & tLayout, uint32 uSno, uint32 uLevelArea)
{
    GameFile f(WORLD_SNO, SNOFileLookupGUID(WORLD_SNO, tLayout.sWorld.c_str()));
    Bytes b = f.Read(0, 0xc0);
    Bytes aServer = f.Array(b, 0x10);
    Bytes aParams = f.Array(aServer, 0x10);
    Bytes aChunks = f.Array(aParams, 0x0);
    if (Get<int32>(b, 0xc) || aServer.size() != 0x90 || aParams.size() != 0x18 || aChunks.size() < 0x100)
    {
        fprintf(stderr, "hideout: %s is not a world with a fixed layout\n", tLayout.sWorld.c_str());
        return Bytes();
    }
    Bytes aMine;
    for (const Scene & t : tLayout.aScenes)
    {
        Bytes c(aChunks.begin(), aChunks.begin() + 0x100);
        Put<int32>(c, 0x0, SCENE_SNO);
        Put<uint32>(c, 0x4, t.uScene);
        for (int i = 0; i < 4; i++)
        {
            Put<float>(c, 0x8 + i * 4, i == 3 ? 1.0f : 0.0f);
        }
        Put<float>(c, 0x18, t.x);
        Put<float>(c, 0x1c, t.y);
        Put<float>(c, 0x20, t.z);
        Put<int32>(c, 0x24, 0);  // SceneSpecification: height, cell 0,0
        Put<int32>(c, 0x28, 0);
        Put<int32>(c, 0x2c, 0);
        for (int i = 0; i < 4; i++)  // arSnoLevelAreas
        {
            Put<int32>(c, 0x30 + i * 4, i == 0 && !t.bFill ? (int32)uLevelArea : -1);
        }
        for (uint32 o : {0x40, 0x44, 0x48, 0x4c, 0x50, 0x54})  // no world before or after
        {
            Put<int32>(c, o, -1);
        }
        Put<uint32>(c, 0xac, ClusterOf(tLayout, t));
        aMine.insert(aMine.end(), c.begin(), c.end());
    }
    Put<uint32>(b, 0, uSno);
    // All its scenes are there at once, and they may have any size (WorldDefinition.h's WDF_*):
    // the builder's camera sees them all and its tiles come from every tileset.
    Put<uint32>(b, 0xb8, Get<uint32>(b, 0xb8) | (1u << WDF_TREAT_AS_ONE_SCENE) | (1u << WDF_WORLD_USES_NON_UNIFORM_SCENE_SIZES));
    Put<uint64>(b, 0x20, 0);      // serMarkerSets: none of the template's
    PutArray(b, 0x10, aServer);
    uint32 uServer = Get<uint32>(b, 0x10);
    Put<uint64>(b, uServer + 0x0, 0);    // serDRLGParams
    Put<uint32>(b, uServer + 0x20, 0);   // tLabelRuleSet
    Put<uint64>(b, uServer + 0x30, 0);   // its array, when there is one
    PutClusters(b, uServer, tLayout);
    Put<int32>(b, uServer + 0x74, -1);   // snoScript
    Put<uint64>(b, uServer + 0x88, 0);   // serWeatherSNOs
    PutArray(b, uServer + 0x10, aParams);
    uint32 uParams = Get<uint32>(b, uServer + 0x10);
    PutArray(b, uParams, aMine);
    Put<int32>(b, uParams + 8, (int32)tLayout.aScenes.size());
    return b;
}

// LevelAreaDefinition: Westmarch's, which is a town with nothing to spawn.
Bytes BuildLevelArea(uint32 uSno)
{
    GameFile f(LEVELAREA_SNO, SNOFileLookupGUID(LEVELAREA_SNO, "X1_Westm_Hub"));
    if (!f)
    {
        return Bytes();
    }
    Bytes b = f.Read(0, 0x28);
    Bytes aServer = f.Array(b, 0x20);
    Put<uint32>(b, 0, uSno);
    Put<uint32>(b, 0xc, 1u << 1);      // LEVEL_AREA_FLAG_TOWN
    Put<int32>(b, 0x10, -1);
    Put<int32>(b, 0x14, -1);
    if (aServer.size() != 0x360 || Get<uint32>(aServer, 0x34c) != 0)
    {
        fprintf(stderr, "hideout: X1_Westm_Hub is not as expected\n");
        return Bytes();
    }
    PutArray(b, 0x20, aServer);
    return b;
}

const uint32 kWorldSno = kFirstSno;
const uint32 kLevelAreaSno = kFirstSno + 1;
const uint32 kSpareSlots = 800;  // pairs of a scene and its marker set, for the builder
uint32 gSpareNext, gSpareEnd;

void AddSceneEntry(uint32 uScene)
{
    std::string sName = "D3Mod_Hideout_" + std::to_string(uScene - kFirstSno);
    SNOFileAddEntry(SNOTOC::TT_CORE, SCENE_SNO, uScene, sName.c_str());
    SNOFileAddEntry(SNOTOC::TT_CORE, MARKERSET_SNO, uScene + 1, sName.c_str());
}

// Reads the layout and adds the files it will need to the game's list.
void Register()
{
    Layout & tLayout = gLayout;
    mkdir(Folder().c_str(), 0755);
    mkdir((Folder() + "/files").c_str(), 0755);
    {
        std::ofstream f(Folder() + "/layout-default.txt", std::ios::trunc);
        f << kDefaultLayout;
    }
    std::ifstream fMine(Folder() + "/layout.txt");
    gMine = fMine && Parse(fMine, tLayout);
    if (!gMine)
    {
        tLayout = Layout();
        std::istringstream s(kDefaultLayout);
        Parse(s, tLayout);
    }
    if (tLayout.sTitle.empty())
    {
        tLayout.sTitle = "Hideout";
    }
    d3_fs_mount("d3hideout", (Folder() + "/files").c_str());
    SNOFileAddEntry(SNOTOC::TT_CORE, WORLD_SNO, kWorldSno, kWorld);
    SNOFileAddEntry(SNOTOC::TT_CORE, LEVELAREA_SNO, kLevelAreaSno, kLevelArea);
    uint32 uNext = kLevelAreaSno + 1;
    for (Scene & t : tLayout.aScenes)
    {
        if (!t.bFill)
        {
            t.uScene = uNext++;
            t.uMarkers = uNext++;
            AddSceneEntry(t.uScene);
        }
    }
    gSpareNext = uNext;
    gSpareEnd = uNext + kSpareSlots * 2;
    for (; uNext < gSpareEnd; uNext += 2)
    {
        AddSceneEntry(uNext);
    }
}

bool Inside(const Scene & t, float x, float y)
{
    return x >= t.x && y >= t.y && x < t.x + t.w && y < t.y + t.h;
}

const char * const kLantern = "trOut_OldTristram_Lantern_On";

// Lanterns over a tile's floor, as far from each other as they can be: a dungeon's tiles have next
// to no light of their own, as the hero's is enough there.
void Light(const Scene & tScene, std::vector<Placed> & aOut)
{
    const float kApart = 50;
    const size_t kMost = 10;
    std::vector<Placed> aSpots;
    for (float x = 15; x < tScene.w - 10; x += 10)
    {
        for (float y = 15; y < tScene.h - 10; y += 10)
        {
            Placed p;
            if (Height(tScene, x, y, p.z))
            {
                p.sActor = kLantern;
                p.x = tScene.x + x;
                p.y = tScene.y + y;
                p.z += 14;
                p.bHasZ = true;
                p.flScale = 1.3f;
                aSpots.push_back(p);
            }
        }
    }
    // The first is the one nearest the middle.
    std::vector<float> aFar(aSpots.size());
    for (size_t i = 0; i < aSpots.size(); i++)
    {
        aFar[i] = 1e6f - hypotf(aSpots[i].x - tScene.x - tScene.w / 2, aSpots[i].y - tScene.y - tScene.h / 2);
    }
    for (size_t n = 0; n < kMost && !aSpots.empty(); n++)
    {
        const size_t uBest = std::max_element(aFar.begin(), aFar.end()) - aFar.begin();
        if (aFar[uBest] < kApart)
        {
            break;
        }
        const Placed tBest = aSpots[uBest];
        aOut.push_back(tBest);
        for (size_t i = 0; i < aSpots.size(); i++)
        {
            aFar[i] = std::min(aFar[i], hypotf(aSpots[i].x - tBest.x, aSpots[i].y - tBest.y));
        }
    }
}

int StationOf(const std::string & sActor);
bool GivePiece(Scene & t);
void ExitTo(const std::string & sTo, uint32 & uWorld, uint32 & uLevelArea, uint32 & uStart);

// The markers for the layout's things that stand on a scene. A station whose spot has no floor (its
// tile was swapped for another) stands on the nearest there is.
uint32 gNextHash = 0x48440000;
std::vector<MarkerData> MarkersFor(const Layout & tLayout, const Scene & tScene)
{
    std::vector<MarkerData> aOut;
    std::vector<Placed> aPlaced = tLayout.aPlaced;
    if (tScene.bLit)
    {
        Light(tScene, aPlaced);
    }
    for (const Placed & p : aPlaced)
    {
        SNO snoActor = SNOFileLookupGUID(ACTOR_SNO, p.sActor.c_str());
        if (snoActor == SNO_NONE || !Inside(tScene, p.x, p.y) || p.bBoss)
        {
            continue;
        }
        MarkerData t;
        const MarkerData * ptTown = p.bStart ? NULL : FindTown(snoActor);
        if (ptTown)
        {
            for (const Tag & g : ptTown->aTags)
            {
                if (!Hides(g.uKey))
                {
                    t.aTags.push_back(g);
                }
            }
        }
        if (p.flScale > 0 || !ptTown)
        {
            float flScale = p.flScale > 0 ? p.flScale : 1.0f;
            uint32 uScale;
            memcpy(&uScale, &flScale, 4);
            t.aTags.erase(std::remove_if(t.aTags.begin(), t.aTags.end(), [](const Tag & g) { return g.uKey == 0x80000; }), t.aTags.end());
            t.aTags.push_back({1, 0x80000, uScale});
        }
        if (!p.sTo.empty())
        {
            uint32 uWorld, uLevelArea, uStart;
            ExitTo(p.sTo, uWorld, uLevelArea, uStart);
            const bool bTown = p.sTo == "town";
            t.aTags.push_back({0, 0x80a01, bTown ? 4u : 0u});  // PORTAL_RESOLVE_METHOD: the act's town, or the world below
            if (!bTown)
            {
                t.aTags.push_back({2, 0x80a02, uWorld});      // PORTAL_SPECIFIED_WORLD
                t.aTags.push_back({7, 0x80a03, uStart});      // PORTAL_ENTRANCE_NUMBER
                t.aTags.push_back({2, 0x80a05, uLevelArea});  // PORTAL_DEST_LEVEL_AREA
            }
        }
        t.snoActor = snoActor;
        t.uHash = gNextHash++;
        t.x = p.x - tScene.x;
        t.y = p.y - tScene.y;
        t.z = p.z;
        t.flAngle = p.flAngle;
        if (!p.bHasZ && !Height(tScene, t.x, t.y, t.z) && !((ptTown || StationOf(p.sActor) >= 0) && NearestGround(tScene, t.x, t.y, t.z)))
        {
            fprintf(stderr, "hideout: %s at %g, %g is not on walkable ground\n", p.sActor.c_str(), p.x, p.y);
        }
        if (p.bStart)
        {
            // The same spot under each number a hero may arrive by: a town's (the mod's own warp,
            // and a rift's way back), and 0, which a game started in this world uses.
            // A zone's has one of its own too, as the tile may have a start with a town's number.
            for (uint32 uStart : {kTownStart, 0u, kZoneStart})
            {
                if (uStart == kZoneStart && tLayout.sSpawnLike.empty())
                {
                    continue;
                }
                MarkerData s = t;
                s.uHash = gNextHash++;
                s.aTags.push_back({7, 0x80a04, uStart});  // PORTAL_DEST_ENTRANCE_NUMBER
                aOut.push_back(s);
            }
            continue;
        }
        if (ptTown && ptTown->aLinks.size() && strcasecmp(p.sActor.c_str(), "x1_OpenWorld_LootRunObelisk_B") == 0)
        {
            // The obelisk opens the portals it is linked to, which stand where it does. They
            // start disabled, as in the towns.
            t.aLinks.clear();
            for (size_t o = 0; o + 8 <= ptTown->aLinks.size(); o += 8)
            {
                for (const MarkerData & l : gTown)
                {
                    if (l.uHash != Get<uint32>(ptTown->aLinks, o) || l.x != ptTown->x || l.y != ptTown->y)
                    {
                        continue;
                    }
                    MarkerData c = t;
                    c.aLinks.clear();
                    c.snoActor = l.snoActor;
                    c.uHash = gNextHash++;
                    c.aTags.clear();
                    for (const Tag & g : l.aTags)
                    {
                        if (!Hides(g.uKey))
                        {
                            c.aTags.push_back(g);
                        }
                    }
                    aOut.push_back(c);
                    t.aLinks.resize(t.aLinks.size() + 8);
                    Put<uint32>(t.aLinks, t.aLinks.size() - 8, c.uHash);
                    Put<uint32>(t.aLinks, t.aLinks.size() - 4, Get<uint32>(ptTown->aLinks, o + 4));
                    break;
                }
            }
        }
        aOut.push_back(t);
    }
    return aOut;
}

void Build()
{
    Layout & tLayout = gLayout;
    const uint32 uWorld = kWorldSno;
    const uint32 uLevelArea = kLevelAreaSno;
    ReadTowns();
    for (size_t i = 0; i < tLayout.aScenes.size();)
    {
        Scene & t = tLayout.aScenes[i];
        if (!ReadScene(t))
        {
            tLayout.aScenes.erase(tLayout.aScenes.begin() + i);
            continue;
        }
        if (t.bFill)
        {
            t.uScene = (uint32)t.snoSource;
        }
        AddPiece(t);
        GivePiece(t);
        i++;
    }

    int nPlaced = 0;
    for (const Placed & p : tLayout.aPlaced)
    {
        bool bActor = SNOFileLookupGUID(ACTOR_SNO, p.sActor.c_str()) != SNO_NONE;
        bool bScene = SceneAt(tLayout, p.x, p.y) != NULL;
        if (!bActor || !bScene)
        {
            fprintf(stderr, "hideout: %s: %s\n", p.sActor.c_str(), bActor ? "outside the layout's scenes" : "no such actor in this game's data");
        }
        nPlaced += bActor && bScene;
    }

    Bytes aWorld = BuildWorld(tLayout, uWorld, uLevelArea);
    Bytes aLevelArea = BuildLevelArea(uLevelArea);
    if (aWorld.empty() || aLevelArea.empty())
    {
        fprintf(stderr, "hideout: not made\n");
        return;
    }
    SetSource(uWorld, SNOFileLookupGUID(WORLD_SNO, tLayout.sWorld.c_str()));
    SetSource(uLevelArea, SNOFileLookupGUID(LEVELAREA_SNO, "X1_Westm_Hub"));
    bool bOk = Save(LEVELAREA_SNO, uLevelArea, aLevelArea);
    for (const Scene & t : tLayout.aScenes)
    {
        if (t.bFill)
        {
            continue;
        }
        SetSource(t.uScene, t.snoSource);
        if (t.bLit)
        {
            gLit.insert(t.uScene);
        }
        bOk = bOk && Save(MARKERSET_SNO, t.uMarkers, BuildMarkerSet(t.uMarkers, MarkersFor(tLayout, t), t));
        bOk = bOk && Save(SCENE_SNO, t.uScene, CopyScene(t));
    }
    bOk = bOk && Save(WORLD_SNO, uWorld, aWorld);
    gReady = bOk;
    fprintf(stderr, "hideout: %s, %zu scenes, %d things placed (layout: %s)\n", bOk ? "ready" : "not made", tLayout.aScenes.size(), nPlaced, gMine ? "layout.txt" : "the default");
}

// ---- Zones: hostile places of the player's own ----
//
// Each file <save folder>/zones/<name>.txt is one (the text below is written there as cathedral-test.txt
// when there is none), in the layout's words and some more:
//
//     spawnlike <level area>      whose monsters, elites, chests and shrines the zone has
//     act <1 to 6>                on which act's map it is (without: the act of that level area)
//     density <number>            how many monsters, 0 to 10: 1 as many as there. The total follows it less
//                                 than in step (0.4 gave 0.66 times as many, 2 gave 1.75). Elites, which
//                                 the game counts by the piece, stay as many.
//     pin <x> <y>                 where on that map (without: the emptiest place)
//     monster <actor> <percent>   that share of the ordinary monster groups is this actor instead, as
//                                 many in each group; up to 8 lines (an Asset Studio monster, say)
//     boss <actor> <x> <y> <angle>            stands there once a hero comes near
//     exit <to> <x> <y> <angle>   a way out to another zone (its file's name), "hideout" or "town"
//
// "world" may be a random dungeon here: its sky, weather, music and rules for events are used. A zone
// differs from the hideout in that its level area is no town and borrows the other's monsters
// (snoLevelAreaOverrideForSpawns) and chests, and in that its scenes are the game's own, with
// everything on them; only those our things stand on are copies, with one marker set more. The game puts
// no chest or shrine within kClear of those things.
const uint32 kZoneSno = kFirstSno + 5000;  // past the hideout's and its spare ones
const uint32 kZoneSnos = 200;              // a zone's numbers: its world, a level area for each act, then kZoneCopies pairs
const uint32 kZoneCopies = 60;             // a scene and its marker set, for those our things stand on
const int kMaxZones = 40;                  // read at the start
const int kZoneSlots = 64;                 // the others are for those finished in the builder meanwhile
const float kClear = 18;                   // a waypoint's plate is about 10 from middle to edge
const char * const kDefaultZone = R"(# A zone (src/mods/hideout.cpp says what the lines mean).
title The Forsaken Nave
act 1
world a1trDun_Level04
spawnlike A1_trDun_Level04
density 1

# The way in, then a ring of eight rooms around a nave, and a wing to the east.
scene trDun_Cath_E_Entrance_02 480 240
scene trDun_Cath_NSW_01 480 480
scene trDun_Cath_SE_02 240 480
scene trDun_Cath_NE_Hall_01 720 480
scene trDun_Cath_SEW_02 240 720
scene trDun_Cath_NS_01 480 720
scene trDun_Cath_NEW_01 720 720
scene trDun_Cath_SW_Hall_01 240 960
scene trDun_Cath_NSE_01 480 960
scene trDun_Cath_NW_Hall_01 720 960
scene trDun_Cath_EW_02 480 1200
scene trDun_Cath_W_01 480 1440

# Dark stone around it, as around every cathedral level.
scene trDun_Cath_01_Filler 0 0 fill
scene trDun_Cath_01_Filler 0 240 fill
scene trDun_Cath_01_Filler 0 480 fill
scene trDun_Cath_01_Filler 0 720 fill
scene trDun_Cath_01_Filler 0 960 fill
scene trDun_Cath_01_Filler 0 1200 fill
scene trDun_Cath_01_Filler 0 1440 fill
scene trDun_Cath_01_Filler 0 1680 fill
scene trDun_Cath_01_Filler 240 0 fill
scene trDun_Cath_01_Filler 240 240 fill
scene trDun_Cath_01_Filler 240 1200 fill
scene trDun_Cath_01_Filler 240 1440 fill
scene trDun_Cath_01_Filler 240 1680 fill
scene trDun_Cath_01_Filler 480 0 fill
scene trDun_Cath_01_Filler 480 1680 fill
scene trDun_Cath_01_Filler 720 0 fill
scene trDun_Cath_01_Filler 720 240 fill
scene trDun_Cath_01_Filler 720 1200 fill
scene trDun_Cath_01_Filler 720 1440 fill
scene trDun_Cath_01_Filler 720 1680 fill
scene trDun_Cath_01_Filler 960 0 fill
scene trDun_Cath_01_Filler 960 240 fill
scene trDun_Cath_01_Filler 960 480 fill
scene trDun_Cath_01_Filler 960 720 fill
scene trDun_Cath_01_Filler 960 960 fill
scene trDun_Cath_01_Filler 960 1200 fill
scene trDun_Cath_01_Filler 960 1440 fill
scene trDun_Cath_01_Filler 960 1680 fill

start 545 400 90
place Waypoint 560 425 0
)";

// Its numbers are set aside at the start. A slot is filled in once, by the server's thread, and
// counts for the others when bReady says so; a zone that is changed in the builder gets a new slot,
// as the game may still use the old one's files.
struct Zone
{
    Layout tLayout;
    std::string sName, sLevelArea;
    uint32 uWorld = 0, uLevelArea = 0;
    Act eAct = ACT_1;  // for the game; the act whose map it is on is MapAct's
    std::atomic<bool> bReady{false}, bGone{false};
};
int MapAct(const Zone & t)
{
    return t.tLayout.nAct == kActSix ? kActSix : (int)t.eAct / 100 + 1;
}
Zone gZones[kZoneSlots];
std::atomic<int> gZoneCount;

const Zone * ZoneByLevelArea(SNO snoLevelArea)
{
    const int nSlot = (int)(((uint32)snoLevelArea - kZoneSno) / kZoneSnos);
    return (uint32)snoLevelArea >= kZoneSno && nSlot < gZoneCount && gZones[nSlot].bReady && (uint32)snoLevelArea == gZones[nSlot].uLevelArea ? &gZones[nSlot] : NULL;
}

const Zone * ZoneByWorld(SNO snoWorld)
{
    const int nSlot = (int)(((uint32)snoWorld - kZoneSno) / kZoneSnos);
    return (uint32)snoWorld >= kZoneSno && nSlot < gZoneCount && gZones[nSlot].bReady && (uint32)snoWorld == gZones[nSlot].uWorld ? &gZones[nSlot] : NULL;
}

// The one a file's name stands for now, made or still to be made.
Zone * ZoneByName(const std::string & sName)
{
    for (int i = gZoneCount - 1; i >= 0; i--)
    {
        if (!gZones[i].bGone && strcasecmp(gZones[i].sName.c_str(), sName.c_str()) == 0)
        {
            return &gZones[i];
        }
    }
    return NULL;
}

void ExitTo(const std::string & sTo, uint32 & uWorld, uint32 & uLevelArea, uint32 & uStart)
{
    const Zone * pt = ZoneByName(sTo);
    uWorld = pt ? pt->uWorld : kWorldSno;
    uLevelArea = pt ? pt->uLevelArea : kLevelAreaSno;
    uStart = pt ? kZoneStart : kTownStart;
}

// The world: the template's surroundings and event rules, with the zone's scenes.
Bytes BuildZoneWorld(const Zone & tZone)
{
    const Layout & tLayout = tZone.tLayout;
    GameFile f(WORLD_SNO, SNOFileLookupGUID(WORLD_SNO, tLayout.sWorld.c_str()));
    if (!f)
    {
        fprintf(stderr, "zone: no world %s in this game's data\n", tLayout.sWorld.c_str());
        return Bytes();
    }
    Bytes b = f.Read(0, 0xc0);
    Bytes aServer = f.Array(b, 0x10);
    if (aServer.size() != 0x90)
    {
        fprintf(stderr, "zone: %s is not as expected\n", tLayout.sWorld.c_str());
        return Bytes();
    }
    Bytes aChunks;
    for (const Scene & t : tLayout.aScenes)
    {
        Bytes c(0x100);  // SceneChunk
        Put<int32>(c, 0x0, SCENE_SNO);
        Put<uint32>(c, 0x4, t.uScene);
        Put<float>(c, 0x14, 1.0f);  // no turn
        Put<float>(c, 0x18, t.x);
        Put<float>(c, 0x1c, t.y);
        Put<float>(c, 0x20, t.z);
        for (uint32 o = 0x30; o < 0x6c; o += 4)  // SceneSpecInitialize: level areas to nDRLGIndex
        {
            Put<int32>(c, o, -1);
        }
        Put<int32>(c, 0x70, -1);  // nSceneChunk
        Put<uint32>(c, 0xac, ClusterOf(tLayout, t));
        if (!t.bFill)
        {
            Put<uint32>(c, 0x30, tZone.uLevelArea);
        }
        // The door back, where a tile has one, leads to the hideout.
        Put<uint32>(c, 0x40, kWorldSno);
        Put<uint32>(c, 0x44, kTownStart);
        Put<uint32>(c, 0x48, kLevelAreaSno);
        aChunks.insert(aChunks.end(), c.begin(), c.end());
    }
    // Which events a level has is up to these rules. One that has to come true (the way down) would
    // have the game give up on the zone, elites and all, when no tile here can have it.
    const uint32 LABEL_RULE = 0xb0, LABEL_ENTRY = 0x14;
    // Those of a place that is always the same, or of a rift, are about its own story.
    const bool bRules = Get<int32>(b, 0xc) && !HasText(tLayout.sWorld.c_str(), "_LR_");
    Bytes aRules = bRules ? f.Array(aServer, 0x30) : Bytes();
    std::vector<Bytes> aEntries;
    for (size_t o = 0; o + LABEL_RULE <= aRules.size(); o += LABEL_RULE)
    {
        Bytes a = f.Array(aRules, o + 0xa8);
        for (size_t e = 0; e + LABEL_ENTRY <= a.size(); e += LABEL_ENTRY)
        {
            Put<uint32>(a, e + 4, Get<uint32>(a, e + 4) & ~4u);  // LABEL_ENTRY_FLAG_MUST_SPAWN
        }
        aEntries.push_back(a);
    }
    Put<uint32>(b, 0, tZone.uWorld);
    Put<int32>(b, 0xc, 0);    // bDRLG: the layout is ours
    Put<uint64>(b, 0x20, 0);  // serMarkerSets
    Put<uint32>(b, 0xb8, (Get<uint32>(b, 0xb8) & ~(1u << WDF_SCENE_VALUES_CACHED)) | (1u << WDF_WORLD_USES_NON_UNIFORM_SCENE_SIZES));
    PutArray(b, 0x10, aServer);
    const uint32 uServer = Get<uint32>(b, 0x10);
    Put<uint64>(b, uServer + 0x0, 0);  // serDRLGParams
    PutArray(b, uServer + 0x30, aRules);
    if (!bRules)
    {
        Put<int32>(b, uServer + 0x20, 0);
        for (uint32 o = 0x68; o < 0x74; o += 4)  // arLootrunTiers
        {
            Put<int32>(b, uServer + o, -1);
        }
    }
    const uint32 uRules = Get<uint32>(b, uServer + 0x30);
    for (size_t i = 0; i < aEntries.size(); i++)
    {
        PutArray(b, uRules + i * LABEL_RULE + 0xa8, aEntries[i]);
    }
    PutClusters(b, uServer, tLayout);
    Put<int32>(b, uServer + 0x74, -1);  // snoScript
    Put<uint64>(b, uServer + 0x88, 0);  // serWeatherSNOs
    PutArray(b, uServer + 0x10, Bytes(0x18));  // SceneParams
    const uint32 uParams = Get<uint32>(b, uServer + 0x10);
    PutArray(b, uParams, aChunks);
    Put<int32>(b, uParams + 8, (int32)tLayout.aScenes.size());
    return b;
}

// The level area: an empty one that points to another for its monsters. Pointing to it for the chests
// and shrines too (snoLevelAreaOverrideForGizmoLocs) gives none, as that is for two areas of one
// world, so their lists are copied.
Bytes BuildZoneLevelArea(const Zone & tZone, SNO snoLike)
{
    GameFile f(LEVELAREA_SNO, snoLike);
    Bytes b = BuildLevelArea(tZone.uLevelArea);
    if (!f || b.empty())
    {
        fprintf(stderr, "zone: no level area %s in this game's data\n", tZone.tLayout.sSpawnLike.c_str());
        return Bytes();
    }
    const uint32 uTown = (1u << 1) | (1u << 2);  // LEVEL_AREA_FLAG_TOWN, LEVEL_AREA_FLAG_HUB_TOWN
    Put<uint32>(b, 0xc, Get<uint32>(f.Read(0, 0x28), 0xc) & ~uTown);
    const uint32 uServer = Get<uint32>(b, 0x20);
    Put<int32>(b, uServer + 0x348, snoLike);  // snoLevelAreaOverrideForSpawns
    Put<int32>(b, uServer + 0x0, SNO_NONE);   // snoLevelAreaOverrideForGizmoLocs
    Bytes aServer = f.Array(f.Read(0, 0x28), 0x20);
    const SNO snoChests = Get<int32>(aServer, 0x0);
    GameFile fOther(LEVELAREA_SNO, snoChests);
    GameFile & fChests = fOther ? fOther : f;
    if (fOther)
    {
        aServer = fOther.Array(fOther.Read(0, 0x28), 0x20);
    }
    const uint32 LOC_TYPES = 52, LOC_TYPE = 0x10, LOC_ENTRY = 0x28;  // X/Common/GizmoLocs.h
    for (uint32 i = 0; i < LOC_TYPES; i++)
    {
        const uint32 o = 0x8 + i * LOC_TYPE + 0x8;  // serEntry
        Bytes aEntries = fChests.Array(aServer, o);
        std::vector<Bytes> aChoices;
        for (size_t e = 0; e + LOC_ENTRY <= aEntries.size(); e += LOC_ENTRY)
        {
            aChoices.push_back(fChests.Array(aEntries, e + 0x20));
        }
        PutArray(b, uServer + o, aEntries);
        const uint32 uEntries = Get<uint32>(b, uServer + o);
        for (size_t e = 0; e < aChoices.size(); e++)
        {
            PutArray(b, uEntries + e * LOC_ENTRY + 0x20, aChoices[e]);
        }
    }
    return b;
}

bool HasThings(const Layout & tLayout, const Scene & t)
{
    for (const Placed & p : tLayout.aPlaced)
    {
        if (Inside(t, p.x, p.y))
        {
            return true;
        }
    }
    return false;
}

std::string ZonesFolder() { return std::string(d3_save_dir()) + "/zones"; }

// The names of a folder's text files, without the ending.
std::vector<std::string> TextFiles(const std::string & sFolder)
{
    std::vector<std::string> aNames;
    if (DIR * ptDir = opendir(sFolder.c_str()))
    {
        while (const dirent * ptEntry = readdir(ptDir))
        {
            const std::string s = ptEntry->d_name;
            if (s.size() > 4 && strcasecmp(s.c_str() + s.size() - 4, ".txt") == 0)
            {
                aNames.push_back(s.substr(0, s.size() - 4));
            }
        }
        closedir(ptDir);
    }
    std::sort(aNames.begin(), aNames.end());
    return aNames;
}

// Reads a zone's file into the next slot. NULL when it cannot be used.
Zone * ReadZone(const std::string & sName)
{
    Layout tLayout;
    std::ifstream f(ZonesFolder() + "/" + sName + ".txt");
    if (!Parse(f, tLayout) || tLayout.sSpawnLike.empty())
    {
        fprintf(stderr, "zone: %s.txt needs a world, a spawnlike and scenes\n", sName.c_str());
        return NULL;
    }
    if (gZoneCount >= kZoneSlots)
    {
        fprintf(stderr, "zone: no room for %s.txt until the next start\n", sName.c_str());
        return NULL;
    }
    const int nSlot = gZoneCount;
    Zone & t = gZones[nSlot];
    t.tLayout = tLayout;
    if (t.tLayout.sTitle.empty())
    {
        t.tLayout.sTitle = sName;
    }
    const SNO snoLike = SNOFileLookupGUID(LEVELAREA_SNO, t.tLayout.sSpawnLike.c_str());
    t.eAct = t.tLayout.nAct && t.tLayout.nAct != kActSix ? (Act)((t.tLayout.nAct - 1) * 100) : snoLike != SNO_NONE ? LevelAreaGetAct(snoLike) : ACT_1;
    if (t.eAct == ACT_INVALID)
    {
        t.eAct = ACT_1;
    }
    const int nAct = (int)t.eAct / 100;
    t.sName = sName;
    t.sLevelArea = "A" + std::to_string(nAct + 1) + "_D3Mod_Zone_" + std::to_string(nSlot + 1);
    t.uWorld = kZoneSno + (uint32)nSlot * kZoneSnos;
    t.uLevelArea = t.uWorld + 1 + (uint32)nAct;
    gZoneCount = nSlot + 1;
    return &t;
}

// Sets every slot's numbers aside, and reads the files. LevelAreaGetAct reads the act off a level
// area's name, so each slot has one for each act.
void RegisterZones()
{
    for (int i = 0; i < kZoneSlots; i++)
    {
        const uint32 uWorld = kZoneSno + (uint32)i * kZoneSnos;
        const std::string sNumber = "_D3Mod_Zone_" + std::to_string(i + 1);
        SNOFileAddEntry(SNOTOC::TT_CORE, WORLD_SNO, uWorld, ("W" + sNumber).c_str());
        for (uint32 n = 0; n < 5; n++)
        {
            SNOFileAddEntry(SNOTOC::TT_CORE, LEVELAREA_SNO, uWorld + 1 + n, ("A" + std::to_string(n + 1) + sNumber).c_str());
        }
        for (uint32 n = 0; n < kZoneCopies; n++)
        {
            AddSceneEntry(uWorld + 10 + n * 2);
        }
    }
    const std::string sFolder = ZonesFolder();
    mkdir(sFolder.c_str(), 0755);
    std::vector<std::string> aNames = TextFiles(sFolder);
    if (aNames.empty() && TextFiles(sFolder + "/drafts").empty())
    {
        std::ofstream(sFolder + "/cathedral-test.txt") << kDefaultZone;
        aNames = TextFiles(sFolder);
    }
    for (const std::string & sName : aNames)
    {
        if (gZoneCount >= kMaxZones)
        {
            fprintf(stderr, "zone: %s.txt is one zone too many\n", sName.c_str());
            continue;
        }
        ReadZone(sName);
    }
}

void BuildZone(Zone & tZone)
{
    Layout & tLayout = tZone.tLayout;
    const SNO snoLike = SNOFileLookupGUID(LEVELAREA_SNO, tLayout.sSpawnLike.c_str());
    bool bOk = true;
    uint32 nOurs = 0;
    for (size_t i = 0; i < tLayout.aScenes.size();)
    {
        if (!ReadScene(tLayout.aScenes[i]))
        {
            tLayout.aScenes.erase(tLayout.aScenes.begin() + i);
            continue;
        }
        AddPiece(tLayout.aScenes[i]);
        i++;
    }
    bool bStart = false;
    for (const Placed & p : tLayout.aPlaced)
    {
        const bool bActor = SNOFileLookupGUID(ACTOR_SNO, p.sActor.c_str()) != SNO_NONE, bScene = SceneAt(tLayout, p.x, p.y) != NULL;
        if (!bActor || !bScene)
        {
            fprintf(stderr, "zone: %s: %s: %s\n", tZone.sName.c_str(), p.sActor.c_str(), bActor ? "outside the zone's scenes" : "no such actor in this game's data");
        }
        bStart = bStart || (p.bStart && bScene);
    }
    if (tLayout.aScenes.empty() || !bStart)
    {
        fprintf(stderr, "zone: %s: not made, as it has no %s\n", tZone.sName.c_str(), bStart ? "scenes" : "start on its scenes");
        return;
    }
    for (Scene & t : tLayout.aScenes)
    {
        if (t.bFill || !HasThings(tLayout, t))
        {
            t.uScene = (uint32)t.snoSource;
            continue;
        }
        if (nOurs == kZoneCopies)
        {
            fprintf(stderr, "zone: %s: not made, as more than %u of its scenes have things on them\n", tZone.sName.c_str(), kZoneCopies);
            return;
        }
        t.uScene = tZone.uWorld + 10 + nOurs * 2;
        t.uMarkers = t.uScene + 1;
        SetSource(t.uScene, t.snoSource);
        bOk = bOk && Save(MARKERSET_SNO, t.uMarkers, BuildMarkerSet(t.uMarkers, MarkersFor(tLayout, t), t, false)) && Save(SCENE_SNO, t.uScene, CopyScene(t, true));
        nOurs++;
    }
    const Bytes aWorld = BuildZoneWorld(tZone), aLevelArea = BuildZoneLevelArea(tZone, snoLike);
    if (bOk && !aWorld.empty() && !aLevelArea.empty())
    {
        SetSource(tZone.uWorld, SNOFileLookupGUID(WORLD_SNO, tLayout.sWorld.c_str()));
        SetSource(tZone.uLevelArea, snoLike);  // its monsters are loaded with it
        tZone.bReady = Save(LEVELAREA_SNO, tZone.uLevelArea, aLevelArea) && Save(WORLD_SNO, tZone.uWorld, aWorld);
    }
    fprintf(stderr, "zone: %s: %s, act %d, density %g, %zu scenes, %u of them with things of ours\n", tZone.sName.c_str(), tZone.bReady ? "ready" : "not made", MapAct(tZone), tLayout.flDensity, tLayout.aScenes.size(), nOurs);
}
}  // namespace

// ---- The workshop: where the builder makes a zone ----
//
// A world like the hideout's, with no monsters, which holds the zone in hand: the draft. The game
// keeps a world it has made, so each zone that is taken in hand gets the next of these numbers.
namespace
{
const uint32 kWorkshopArea = kFirstSno + 4000;
const uint32 kWorkshopSno = kWorkshopArea + 1;
const uint32 kWorkshops = 50;
uint32 gWorkshops;         // used so far
Layout gDraft;
std::string gDraftName;    // its file's, in zones/drafts: the zone's it came from, or new-<number>
std::string gDraftBoss;    // the boss to put down, also when none is yet
uint32 gDraftWorld;
bool gOnDraft;             // the hero is there, not in the hideout (the server's thread)

bool IsWorkshop(SNO snoWorld)
{
    return (uint32)snoWorld >= kWorkshopSno && (uint32)snoWorld < kWorkshopSno + kWorkshops;
}

// What the builder changes.
Layout & Edited()
{
    return gOnDraft ? gDraft : gLayout;
}

void RegisterWorkshop()
{
    SNOFileAddEntry(SNOTOC::TT_CORE, LEVELAREA_SNO, kWorkshopArea, "A1_D3Mod_Workshop");
    for (uint32 i = 0; i < kWorkshops; i++)
    {
        SNOFileAddEntry(SNOTOC::TT_CORE, WORLD_SNO, kWorkshopSno + i, ("D3Mod_Workshop_" + std::to_string(i + 1)).c_str());
    }
}
}  // namespace

// Once the game's file list is read (src/mods/loose_files.cpp).
void D3ModHideoutRegister()
{
    if (d3_mod_start_on("hideout") && gLayout.aScenes.empty())
    {
        Register();
        RegisterWorkshop();
        RegisterZones();
    }
}

// Once the game has started, before its menus (src/mods/dev.cpp). While the file list is read
// the game still opens some files in an older form (a PS4 game's, from before its update).
void D3ModHideoutBuild()
{
    if (d3_mod_start_on("hideout") && !gReady)
    {
        Build();
        for (int i = 0; gReady && i < gZoneCount; i++)
        {
            BuildZone(gZones[i]);
        }
        if (gReady)
        {
            SetSource(kWorkshopArea, SNOFileLookupGUID(LEVELAREA_SNO, "X1_Westm_Hub"));
            Save(LEVELAREA_SNO, kWorkshopArea, BuildLevelArea(kWorkshopArea));
        }
    }
}

// The path of one of the hideout's files, or NULL.
const char * D3ModHideoutFile(int32 snoGroup, uint32 uGuid)
{
    if (!gReady)
    {
        return NULL;
    }
    std::lock_guard<std::mutex> tLock(gFilesMutex);
    auto it = gFiles.find(((uint64)(uint32)snoGroup << 32) | uGuid);
    return it == gFiles.end() ? NULL : it->second.c_str();
}

// The game's file that one of the hideout's was made from, whose map picture (a scene's) and
// list of files to load it shares; any other number is its own.
SNO D3ModHideoutSource(SNO sno)
{
    if ((uint32)sno < kFirstSno)
    {
        return sno;
    }
    std::lock_guard<std::mutex> tLock(gFilesMutex);
    auto it = gSource.find((uint32)sno);
    return it == gSource.end() ? sno : it->second;
}

// The emptiest place on a map around one that is there.
static IVector2D EmptiestPlace(const CachedWaypointArray & aWaypoints, const CachedWaypoint & tBy)
{
    const float kAround = 260;
    IVector2D pointBest = tBy.tInfo.pointMapLocation;
    float flBest = 0;
    for (int x = -400; x <= 400; x += 20)
    {
        for (int y = -400; y <= 400; y += 20)
        {
            IVector2D point = tBy.tInfo.pointMapLocation;
            point.x += x;
            point.y += y;
            if (hypotf((float)x, (float)y) > kAround || point.x < 200 || point.x > 1000 || point.y < 200 || point.y > 800)
            {
                continue;
            }
            float flNearest = 1e9f;
            for (int32 k = 0; k < (int32)aWaypoints.size(); k++)
            {
                const CachedWaypoint & t = aWaypoints[k];
                if (t.eSourceAct == tBy.eSourceAct)  // names are wide and below their places
                {
                    flNearest = std::min(flNearest, hypotf((float)(t.tInfo.pointMapLocation.x - point.x), (float)(t.tInfo.pointMapLocation.y - point.y) * 1.3f));
                }
            }
            if (flNearest > flBest)
            {
                flBest = flNearest;
                pointBest = point;
            }
        }
    }
    return pointBest;
}

// A place on Act VI's map: the pin's, or the middle of the land for the first, or the emptiest by it.
static IVector2D SixthsPlace(const CachedWaypointArray & aWaypoints, Act eSix, const Layout & t)
{
    CachedWaypoint tMiddle = aWaypoints[0];
    tMiddle.eSourceAct = eSix;
    tMiddle.tInfo.pointMapLocation.x = t.bPin ? t.nPinX : 560;
    tMiddle.tInfo.pointMapLocation.y = t.bPin ? t.nPinY : 460;
    bool bFirst = true;
    for (int32 i = 0; i < (int32)aWaypoints.size(); i++)
    {
        bFirst = bFirst && aWaypoints[i].eSourceAct != eSix;
    }
    return t.bPin || bFirst ? tMiddle.tInfo.pointMapLocation : EmptiestPlace(aWaypoints, tMiddle);
}

// Adds the hideout to the waypoint maps as they are read: to the story's act, or to each act's in
// adventure mode, at the emptiest place around the town's.
void D3ModHideoutWaypoints(CachedWaypointArray & aWaypoints)
{
    if (!gReady || !ServerIsLocal())  // in another's game there is none
    {
        return;
    }
    const int32 nGame = (int32)aWaypoints.size();
    CachedWaypoint tHideout{};
    for (int32 i = 0; i < nGame; i++)
    {
        const CachedWaypoint tTown = aWaypoints[i];
        if (i > 0 && aWaypoints[i - 1].eSourceAct == tTown.eSourceAct)
        {
            continue;  // an act's first is its town's
        }
        const IVector2D pointBest = EmptiestPlace(aWaypoints, tTown);
        CachedWaypoint tMine = tTown;
        tMine.tInfo.dwFlags |= 3;  // in the story and in adventure mode
        tMine.tInfo.snoWorld = (SNO)kWorldSno;
        tMine.tInfo.snoLevelArea = (SNO)kLevelAreaSno;
        tMine.tInfo.snoQuestRange = SNO_NONE;
        tMine.tInfo.pointMapLocation = pointBest;
        tHideout = tMine;
        fprintf(stderr, "hideout: act %d's map: town at %d, %d, the hideout at %d, %d\n", (int)tTown.eSourceAct, tTown.tInfo.pointMapLocation.x, tTown.tInfo.pointMapLocation.y, pointBest.x, pointBest.y);
        aWaypoints.push_back(tMine);
    }
    // Each zone: on its act's map, by the place it takes after or else the town. Act VI's map is
    // there in adventure mode, where the maps of all the acts are, and once a zone is on it.
    const Act eSix = (Act)((kActSix - 1) * 100);
    bool bSix = false;
    for (int z = 0; z < gZoneCount; z++)
    {
        const Zone & t = gZones[z];
        if (!t.bReady || t.bGone)
        {
            continue;
        }
        if (MapAct(t) == kActSix)
        {
            if (nGame && GameIsOpenWorld())
            {
                CachedWaypoint tMine = tHideout;
                tMine.eSourceAct = eSix;
                tMine.tInfo.snoWorld = (SNO)t.uWorld;
                tMine.tInfo.snoLevelArea = (SNO)t.uLevelArea;
                tMine.tInfo.pointMapLocation = SixthsPlace(aWaypoints, eSix, t.tLayout);
                aWaypoints.push_back(tMine);
                bSix = true;
                fprintf(stderr, "zone: %s: on act 6's map at %d, %d\n", t.sName.c_str(), tMine.tInfo.pointMapLocation.x, tMine.tInfo.pointMapLocation.y);
            }
            continue;
        }
        const SNO snoLike = SNOFileLookupGUID(LEVELAREA_SNO, t.tLayout.sSpawnLike.c_str());
        int32 nBy = -1;
        for (int32 i = 0; i < nGame; i++)
        {
            if (aWaypoints[i].eSourceAct == t.eAct && (nBy < 0 || aWaypoints[i].tInfo.snoLevelArea == snoLike))
            {
                nBy = i;
            }
        }
        if (nBy < 0)
        {
            continue;
        }
        CachedWaypoint tMine = aWaypoints[nBy];
        tMine.tInfo.dwFlags |= 3;
        tMine.tInfo.snoWorld = (SNO)t.uWorld;
        tMine.tInfo.snoLevelArea = (SNO)t.uLevelArea;
        tMine.tInfo.snoQuestRange = SNO_NONE;
        if (t.tLayout.bPin)
        {
            tMine.tInfo.pointMapLocation.x = t.tLayout.nPinX;
            tMine.tInfo.pointMapLocation.y = t.tLayout.nPinY;
        }
        else
        {
            tMine.tInfo.pointMapLocation = EmptiestPlace(aWaypoints, aWaypoints[nBy]);
        }
        fprintf(stderr, "zone: %s: on act %d's map at %d, %d\n", t.sName.c_str(), (int)t.eAct / 100 + 1, tMine.tInfo.pointMapLocation.x, tMine.tInfo.pointMapLocation.y);
        aWaypoints.push_back(tMine);
    }
    if (bSix)
    {
        tHideout.eSourceAct = eSix;
        tHideout.tInfo.pointMapLocation = SixthsPlace(aWaypoints, eSix, Layout());
        aWaypoints.push_back(tHideout);
    }
}

// How many acts the world map has: six once there is something on the sixth's map.
int D3ModZoneMapActs()
{
    const CachedWaypointArray & a = ActGetCachedWaypointArray();
    return !a.empty() && (int)a.back().eSourceAct == (kActSix - 1) * 100 ? kActSix : 5;
}

// The zones on the sixth's map, a line each; the world map's panel has room for eleven.
CRefString D3ModZoneList()
{
    CRefString s;
    int n = 0;
    const CachedWaypointArray & a = ActGetCachedWaypointArray();
    for (int32 i = 0; i < (int32)a.size(); i++)
    {
        if ((int)a[i].eSourceAct == (kActSix - 1) * 100 && ZoneByLevelArea(a[i].tInfo.snoLevelArea) && ++n <= 10)
        {
            s += LevelAreaGetLocalizedName(a[i].tInfo.snoLevelArea);
            s += "\n";
        }
    }
    if (n > 10)
    {
        s += ("and " + std::to_string(n - 10) + " more").c_str();
    }
    return s;
}

// The act whose map a zone is on, and the one it is in to the rest of the game. eAct: what the game
// makes of it, which is right for everything else.
Act D3ModZoneMapAct(SNO snoLevelArea, Act eAct)
{
    const Zone * pt = ZoneByLevelArea(snoLevelArea);
    return pt && !pt->bGone && MapAct(*pt) == kActSix && D3ModZoneMapActs() == kActSix ? (Act)((kActSix - 1) * 100) : eAct;
}

Act D3ModZoneRealAct(SNO snoLevelArea, Act eAct)
{
    const Zone * pt = ZoneByLevelArea(snoLevelArea);
    return pt ? pt->eAct : eAct;
}

bool D3ModHideoutIsWaypoint(int32 nWaypoint)
{
    const uint32 uLevelArea = gReady && nWaypoint >= 0 ? (uint32)ActGetLevelAreaByWaypointIndex(nWaypoint) : 0;
    return uLevelArea == kLevelAreaSno || ZoneByLevelArea((SNO)uLevelArea);
}

// The hideout is the host's: a guest's copy of the game has other rooms or none.
bool D3ModHideoutClosedTo(SWorldID idSWorld, const Player & tPlayer)
{
    return gReady && !SPlayerIsLocal(tPlayer) && idSWorld != SWORLDID_INVALID &&
        (WorldCommonGetWorldSNO(idSWorld) == (SNO)kWorldSno || IsWorkshop(WorldCommonGetWorldSNO(idSWorld)) || ZoneByWorld(WorldCommonGetWorldSNO(idSWorld)));
}

// Where a hero's town portal leads: from the hideout itself, to the town, which is the way out when
// the story has no waypoint yet.
SNO D3ModHideoutHome(SNO snoHub, const ActorCommonData & tACDHero)
{
    const Player * ptPlayer = PlayerGetByACD(tACDHero.id);
    const bool bHome = gReady && snoHub != SNO_NONE && d3_mod_on("hideout_home") && !GameIsWeeklyChallenge() && ptPlayer && SPlayerIsLocal(*ptPlayer);
    return bHome && WorldCommonGetWorldSNO(tACDHero.GetPlace().idSWorld) != (SNO)kWorldSno ? (SNO)kWorldSno : snoHub;
}

// Whether the hero on this screen is in the hideout, where the weather has no lightning: the sky is
// Kulle's archive's, whose red flashes lit up everything every ten seconds or so.
bool D3ModHideoutCalm()
{
    const ActorCommonData * ptACD = gReady ? ACDTryToGet(LocalPlayerACDGet()) : NULL;
    const SNO snoWorld = ptACD ? WorldCommonGetWorldSNO(ptACD->GetPlace().idSWorld) : SNO_NONE;
    return snoWorld == (SNO)kWorldSno || IsWorkshop(snoWorld);
}

// What Tyrael says in the hideout to hand out the reward for an act's bounties, if they are done.
// Act V's is in his own list of things to say, the others' are in those of the towns' Tyraels.
SNO D3ModHideoutTurnIn(const ActorCommonData & tACDNPC, int32 nAct)
{
    if (!gReady || WorldCommonGetWorldSNO(tACDNPC.GetPlace().idSWorld) != (SNO)kWorldSno || tACDNPC.GetActorSNO() != SNOFileLookupGUID(ACTOR_SNO, "Tyrael_Heaven"))
    {
        return SNO_NONE;
    }
    const GlobalSNO aeQuest[] = {GLOBALSNO_QUEST_BOUNTY_TURNIN_A1, GLOBALSNO_QUEST_BOUNTY_TURNIN_A2, GLOBALSNO_QUEST_BOUNTY_TURNIN_A3, GLOBALSNO_QUEST_BOUNTY_TURNIN_A4};
    const char * const aszSays[] = {"x1_AdventureMode_BountyTurnin", "x1_AdventureMode_BountyTurnin_A2", "x1_AdventureMode_BountyTurnin_A3", "x1_AdventureMode_BountyTurnin_A4"};
    const QuestInstance * ptQuest = nAct >= 1 && nAct <= 4 ? QuestsGetQuestInstance(GlobalSNOGet(aeQuest[nAct - 1]), ACDID_INVALID) : NULL;
    return ptQuest && ptQuest->eInstanceState == QUEST_INSTANCE_ACTIVE ? SNOFileLookupGUID(CONVERSATION_SNO, aszSays[nAct - 1]) : SNO_NONE;
}

// The waypoint of a level area: one that is on no map opens nothing, so the hideout's then counts
// as the first, the town's.
int32 D3ModHideoutWaypoint(SNO snoLevelArea, int32 nWaypoint)
{
    return nWaypoint == -1 && ((uint32)snoLevelArea == kLevelAreaSno || (uint32)snoLevelArea == kWorkshopArea || ZoneByLevelArea(snoLevelArea)) && gReady ? 0 : nWaypoint;
}

namespace
{
// The machine in the middle of Kulle's court, a lock of his in the story.
const char * const kMachine = "a2dun_Zolt_Centerpiece_A";
std::atomic<bool> gHere, gAskedToOpen;
// When the obelisk last turned down a rift in the story (steady clock, ms): the game's
// "can't do that right now" says why for a few seconds (D3ModHideoutString).
std::atomic<long long> gRiftRefusedAt{-1000000};
const char * const kObelisk = "x1_OpenWorld_LootRunObelisk_B";

long long NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

static bool sGo(ACDID idACDPlayer, bool bReady, uint32 uWorld, uint32 uStart);

// The town of a zone's act in adventure mode, whichever the hero came from. False in the story,
// which has one town at a time.
static bool TownOf(const Zone & t, ResolvedPortalDestination & tDest)
{
    if (!GameIsOpenWorld())
    {
        return false;
    }
    ScopedActDefinitionLockR pdefAct(GlobalSNOGet(GLOBALSNO_ACT_OPEN_WORLD));
    tDest = pdefAct->aStartLocOverride[t.eAct == ACT_1 ? 0 : t.eAct == ACT_2 ? 1 : t.eAct == ACT_5 ? 3 : 2].tStartLocation;
    return tDest.snoWorld != SNO_NONE;
}

// A door's destination, which its label names. The game takes its first act's town for ours.
void D3ModZoneDoor(const ActorCommonData & tACDGizmo, ResolvedPortalDestination & tDest)
{
    const WorldPlace & tPlace = tACDGizmo.GetPlace();
    const Zone * pt = gReady && tPlace.idSWorld != SWORLDID_INVALID ? ZoneByWorld(WorldCommonGetWorldSNO(tPlace.idSWorld)) : NULL;
    for (size_t i = 0; pt && i < pt->tLayout.aPlaced.size(); i++)
    {
        const Placed & p = pt->tLayout.aPlaced[i];
        ResolvedPortalDestination tTown;
        if (p.sTo == "town" && hypotf(p.x - tPlace.wp.x, p.y - tPlace.wp.y) <= 8 && tACDGizmo.GetActorSNO() == SNOFileLookupGUID(ACTOR_SNO, kExitActor) && TownOf(*pt, tTown))
        {
            tDest = tTown;
        }
    }
}

// A zone's way out: to the zone as it is now, which may have changed since this one's files were
// made. In the workshop it leads nowhere.
static bool ExitUsed(const ActorCommonData & tACDGizmo, const ActorCommonData * ptACDOperator)
{
    const WorldPlace & tPlace = tACDGizmo.GetPlace();
    const Zone * pt = ZoneByWorld(WorldCommonGetWorldSNO(tPlace.idSWorld));
    for (size_t i = 0; pt && i < pt->tLayout.aPlaced.size(); i++)
    {
        const Placed & p = pt->tLayout.aPlaced[i];
        if (p.sTo.empty() || hypotf(p.x - tPlace.wp.x, p.y - tPlace.wp.y) > 8)
        {
            continue;
        }
        const Player * ptPlayer = ptACDOperator ? PlayerGetByACD(ptACDOperator->id) : NULL;
        if (!ptPlayer)
        {
            return false;
        }
        uint32 uWorld, uLevelArea, uStart;
        ExitTo(p.sTo, uWorld, uLevelArea, uStart);
        if (p.sTo == "town")
        {
            // As a town portal finds it. The game's own use of such a door first asks about leaving
            // "the current dungeon".
            ResolvedPortalDestination tDest;
            if (!TownOf(*pt, tDest))
            {
                tDest.snoWorld = ActGetCurrentHubWorldSNO();
                tDest.uEntranceGUID = kTownStart;
            }
            if (tDest.snoWorld == SNO_NONE)
            {
                return false;
            }
            uWorld = (uint32)tDest.snoWorld;
            uStart = tDest.uEntranceGUID;
        }
        return sGo(ptACDOperator->id, true, uWorld, uStart);
    }
    return pt == NULL;
}

// Something is used, on the server. True when that was all.
bool D3ModHideoutOperate(ActorCommonData & tACDGizmo, ActorCommonData * ptACDOperator)
{
    const SNO snoWorld = gReady ? WorldCommonGetWorldSNO(tACDGizmo.GetPlace().idSWorld) : SNO_NONE;
    if (gReady && (IsWorkshop(snoWorld) || ZoneByWorld(snoWorld)) && tACDGizmo.GetActorSNO() == SNOFileLookupGUID(ACTOR_SNO, kExitActor))
    {
        return ExitUsed(tACDGizmo, ptACDOperator);
    }
    if (snoWorld == (SNO)kWorldSno && !GameIsOpenWorld() && !GameIsWeeklyChallenge() && tACDGizmo.GetActorSNO() == SNOFileLookupGUID(ACTOR_SNO, kObelisk))
    {
        // Rifts are for adventure mode. In the story the game has no rift to make: the portal
        // opened, but led nowhere and its name changed (issue 265). As in the towns, which have
        // no obelisk in the story, the hideout's opens none.
        if (ptACDOperator && PlayerGetByACD(ptACDOperator->id))
        {
            gRiftRefusedAt = NowMs();
            PlayerDisplayErrorMessage(ptACDOperator->id, GAMEERROR_CANNOT_DO_THAT_RIGHT_NOW);
        }
        return true;
    }
    if (snoWorld != (SNO)kWorldSno || tACDGizmo.GetActorSNO() != SNOFileLookupGUID(ACTOR_SNO, kMachine))
    {
        return false;
    }
    const Player * ptPlayer = ptACDOperator ? PlayerGetByACD(ptACDOperator->id) : NULL;
    gAskedToOpen = ptPlayer && SPlayerIsLocal(*ptPlayer);
    return true;
}

// The area's name, and the machine's.
const char * D3ModHideoutString(SNO snoStringList, const char * szLabel)
{
    if (gReady && szLabel && NowMs() - gRiftRefusedAt < 5000 && strcmp(szLabel, "CannotDoThatRightNow") == 0 && snoStringList == GlobalSNOGet(GLOBALSNO_STRINGLIST_GAME_ERRORS))
    {
        return "Nephalem Rifts are only open in Adventure Mode.";
    }
    if (gReady && szLabel && gHere && strcasecmp(szLabel, kMachine) == 0 && snoStringList == GlobalSNOGet(GLOBALSNO_STRINGLIST_GIZMOS))
    {
        return "Hideout Builder";
    }
    if (!gReady && szLabel && strcmp(szLabel, "[sno unknown]") == 0 && snoStringList == GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS))
    {
        return "their hideout";  // a host's, as a guest without the mod is asked to join them there
    }
    if (gReady && szLabel && strstr(szLabel, "_D3Mod_Zone_") && snoStringList == GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS))
    {
        for (int i = 0; i < gZoneCount; i++)
        {
            if (gZones[i].bReady && gZones[i].sLevelArea == szLabel)
            {
                return gZones[i].tLayout.sTitle.c_str();
            }
        }
    }
    if (gReady && szLabel && strcmp(szLabel, "A1_D3Mod_Workshop") == 0 && snoStringList == GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS))
    {
        return "Zone Workshop";
    }
    if (!gReady || !szLabel || strcmp(szLabel, kLevelArea) != 0 || snoStringList != GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS))
    {
        return NULL;
    }
    return gLayout.sTitle.c_str();
}

// Being there tells the menus' rows that the mod is built in (src/mods/mod_rows.h).
extern "C" int d3_mod_hideout_built(void)
{
    return 1;
}

// Sends a hero, and the others on this machine, to one of our worlds.
static bool sGo(ACDID idACDPlayer, bool bReady, uint32 uWorld, uint32 uStart)
{
    const Player * ptPlayer = PlayerGetByACD(idACDPlayer);
    if (!bReady || !ptPlayer)
    {
        return false;
    }
    if (!SPlayerIsLocal(*ptPlayer))
    {
        PlayerDisplayErrorMessage(idACDPlayer, GAMEERROR_PLAYER_NOT_ALLOWED_IN_WORLD);
        return false;
    }
    // As the game's PlayerWarpToWorld, which takes a start's name, and ours has none.
    SGameACDChangeWorld(ptPlayer->idPlayerACD, (SNO)uWorld, uStart, (PlayerWarpReason)10, 0.0f, NULL);
    for (const Player * pt = PlayerGetFirstInGame(); pt; pt = PlayerGetNextInGame(pt))
    {
        if (pt != ptPlayer && PlayersAreLocalToEachOther(*ptPlayer, *pt))
        {
            SGameACDChangeWorld(pt->idPlayerACD, (SNO)uWorld, uStart, (PlayerWarpReason)10, 0.0f, ptPlayer);
        }
    }
    return true;
}

// To the hideout, or to a zone. False when it was not made.
bool D3ModHideoutGo(ACDID idACDPlayer)
{
    return sGo(idACDPlayer, gReady, kWorldSno, kTownStart);
}

// The <nZone>th of the zones there are, from 0, or NULL.
static const Zone * sZoneByNumber(int nZone)
{
    for (int i = 0; i < gZoneCount; i++)
    {
        if (gZones[i].bReady && !gZones[i].bGone && nZone-- == 0)
        {
            return &gZones[i];
        }
    }
    return NULL;
}

// <szZone>: its file's name, its number from 1, or nothing for the first.
bool D3ModZoneGo(ACDID idACDPlayer, const char * szZone)
{
    const Zone * pt = *szZone ? ZoneByName(szZone) : sZoneByNumber(0);
    if (!pt || !pt->bReady)
    {
        pt = sZoneByNumber(atoi(szZone) - 1);
    }
    return pt && sGo(idACDPlayer, true, pt->uWorld, kZoneStart);
}

// How many times the monsters of the level area it borrows from a level area is to have.
float D3ModZoneDensity(SNO snoLevelArea)
{
    const Zone * pt = ZoneByLevelArea(snoLevelArea);
    return pt ? pt->tLayout.flDensity : 1.0f;
}

// An ordinary monster group of a zone with "monster" lines: its actor, or one of those lines' in
// its place for that share of the groups. The actors are looked up by name, so one the game does
// not have (an Asset Studio monster without its D3_SNO_DIR) is skipped and logged once.
void D3ModZoneSpawn(SNO snoLevelArea, int32 eRarity, SNOName & snoname)
{
    const Zone * pt = eRarity == 0 && snoname.snoGroup == ACTOR_SNO ? ZoneByLevelArea(snoLevelArea) : NULL;
    if (!pt || pt->tLayout.aMonsters.empty())
    {
        return;
    }
    static std::set<std::string> sMissing;
    static uint32 sCount;
    uint32 u = ++sCount * 2654435761u ^ (uint32)snoname.snoHandle * 40503u;
    u ^= u >> 15;
    float flRoll = (float)((u * 3266489917u >> 16) % 10000) / 100.0f;
    for (const auto & m : pt->tLayout.aMonsters)
    {
        if (flRoll >= m.second)
        {
            flRoll -= m.second;
            continue;
        }
        const SNO snoActor = SNOFileLookupGUID(ACTOR_SNO, m.first.c_str());
        if (snoActor == SNO_NONE || ActorGetType(SNOName(ACTOR_SNO, snoActor)) != ACTORTYPE_MONSTER)
        {
            if (sMissing.insert(m.first).second)
            {
                fprintf(stderr, "zone: %s: no monster %s in this game's data\n", pt->sName.c_str(), m.first.c_str());
            }
            return;
        }
        fprintf(stderr, "zone: %s: %s in place of %d\n", pt->sName.c_str(), m.first.c_str(), (int)snoname.snoHandle);
        snoname.snoHandle = snoActor;
        return;
    }
}

// Whether a zone with fewer monsters goes without one of its tiles' own groups. It is the same ones
// each time they are looked at.
bool D3ModZoneSkips(SWorldID idSWorld, SSceneID idSScene, SNO snoMarkerSet, int32 nMarker, const SNOName & snoname)
{
    const Zone * pt = gReady && idSWorld != SWORLDID_INVALID && GameActiveGameCommonDataIsServer() ? ZoneByWorld(WorldCommonGetWorldSNO(idSWorld)) : NULL;
    if (!pt || pt->tLayout.flDensity >= 1 || (uint32)snoMarkerSet >= kFirstSno || !(snoname.snoGroup == ENCOUNTER_SNO || (snoname.snoGroup == ACTOR_SNO && ActorGetType(snoname) == ACTORTYPE_MONSTER)))
    {
        return false;
    }
    uint32 u = (uint32)snoMarkerSet * 2654435761u ^ (uint32)idSScene * 40503u ^ (uint32)nMarker * 2246822519u;
    u ^= u >> 15;
    return (u * 3266489917u >> 16) % 1000 >= pt->tLayout.flDensity * 1000;
}

// Whether a place for a chest, shrine or the like, at x, y of a scene, is too near a thing of ours.
bool D3ModZoneKeepsClear(SNO snoLevelArea, SSceneID idSScene, float x, float y)
{
    const Zone * pt = ZoneByLevelArea(snoLevelArea);
    const SceneCommonData * ptSCD = pt ? SceneCommonDataTryToGet(idSScene) : NULL;
    if (!ptSCD)
    {
        return false;
    }
    x += ptSCD->transformWorld.wp.x;  // a zone's scenes are not turned
    y += ptSCD->transformWorld.wp.y;
    for (const Placed & p : pt->tLayout.aPlaced)
    {
        if (hypotf(p.x - x, p.y - y) < kClear)
        {
            return true;
        }
    }
    return false;
}

// To the place of a waypoint that D3ModHideoutIsWaypoint says is one of ours.
bool D3ModHideoutGoWaypoint(ACDID idACDPlayer, int32 nWaypoint)
{
    const Zone * pt = ZoneByLevelArea(ActGetLevelAreaByWaypointIndex(nWaypoint));
    return pt ? sGo(idACDPlayer, true, pt->uWorld, kZoneStart) : D3ModHideoutGo(idACDPlayer);
}

// ---- The builder's side: the list of tiles, and changing the running world ----
//
// All of this runs on the server's thread (D3ModHideoutUpdate, from the Cheats mod's update), but
// for the few functions the screen calls, which copy what they need under gSharedMutex. That lock
// is never held while the game's own code runs.

namespace
{
using namespace D3Hideout;

struct Request
{
    enum Kind
    {
        NONE,
        PREVIEW,
        KEEP,
        REMOVE,
        CLEAR,
        PLACE_STATION,
        REMOVE_STATION,
        NEW_ZONE,     // nStation: the act, 1 to 5; nValue: the tileset
        EDIT_ZONE,    // sTile: the file's name
        GO_ZONE,      // likewise
        SET_MONSTERS, // sTile: the level area
        SET_DENSITY,  // flAngle
        SET_BOSS,     // sTile: the actor, or nothing
        SET_TITLE,    // sTile
        SET_PIN,      // tSpot
        SET_EXIT,     // nStation: which, from 1; sTile: where to
        FINISH        // nStation: whether to go there
    } eKind = NONE;
    int nValue = 0;
    std::string sTile;
    int nStation = 0;
    float flAngle = 0;
    bool bFill = false;
    Spot tSpot;
};

std::mutex gSharedMutex;
std::vector<Request> gRequests;
Status gStatus;
std::vector<Scene> gGround;  // the scenes heroes walk on, for the screen
bool gOpened;

std::atomic<const std::vector<Tileset> *> gCatalogue;
std::map<std::string, int> gMasks;      // scene -> EXIT_*
std::map<std::string, Scene> gRead;     // scenes read so far, without a place
std::map<std::string, uint32> gSlots;   // what a spare slot was given to
std::map<std::string, std::vector<SNO>> gTileWorlds;  // scene -> the random dungeons it is in
std::map<std::string, std::set<SNO>> gTilePlaces;     // scene -> the places it is in, or else the rifts
std::atomic<const std::vector<Area> *> gAreas;
std::atomic<unsigned> gZonesChanged;
std::string gCleared;  // the zone whose boss just died, for the screen to say so; under gSharedMutex

bool gPreview;
Scene gPreviewScene;
std::set<uint32> gHidden;  // the layout's scenes the preview takes the place of, by index
bool gDirty;

// The services, each with what belongs to it: where the others stand from the first, which faces
// "ahead" at its angle, and how far they are turned from it.
struct StationPart
{
    const char * szActor;
    float flAhead, flSide, flTurn;
};
struct StationKind
{
    const char * szName;
    StationPart atParts[3];
};
const StationKind kStations[] = {
    {"Stash", {{"Player_Shared_Stash"}}},
    {"Waypoint", {{"Waypoint"}}},
    {"Rift obelisk and Orek", {{"x1_OpenWorld_LootRunObelisk_B"}, {"X1_LR_Nephalem", 7, -22, 20}}},
    {"Urshi", {{"P1_LR_TieredRift_Nephalem"}}},
    {"Kanai's Cube", {{"KanaiCube_Stand"}}},
    {"Armory", {{"EquipmentManagerTest"}}},
    {"Blacksmith", {{"Blacksmith_Crafting_Backbone"}, {"PT_Blacksmith", 22, -3, 0}}},
    {"Jeweler", {{"Jeweler_Crafting_Backbone"}, {"PT_Jeweler", 10, 12, 55}}},
    {"Mystic", {{"Mystic_Crafting_Backbone_Keep"}, {"PT_Mystic", 4, 2, 0}}},
    {"Merchant", {{"X1_A5_UniqueVendor_Collector"}}},
    {"Kadala", {{"X1_RandomItemNPC"}}},
    {"Tyrael (bounties)", {{"Tyrael_Heaven"}}},
    {"Followers", {{"Templar"}, {"Scoundrel", -10, 12, 20}, {"Enchantress", 6, -12, 45}}},
};
const int kStationCount = sizeof kStations / sizeof kStations[0];

// Which station an actor of the layout's is a part of, or -1.
int StationOf(const std::string & sActor)
{
    for (int i = 0; i < kStationCount; i++)
    {
        for (const StationPart & t : kStations[i].atParts)
        {
            if (t.szActor && strcasecmp(t.szActor, sActor.c_str()) == 0)
            {
                return i;
            }
        }
    }
    return -1;
}

struct TilesetName
{
    const char * szPrefix;
    int nAct;
    const char * szLabel;
};
// The game's names for its tilesets say little; these are the places they make. Longer first
// where one starts another.
const TilesetName kTilesets[] = {
    {"trDun_Cath", 1, "Cathedral"},
    {"trDun_Crypt", 1, "Crypts"},
    {"trDun_Cave", 1, "Caves"},
    {"trDun_ButcherLair", 1, "Butcher's lair"},
    {"a1dun_leor", 1, "Halls of Agony"},
    {"a1dun_random", 1, "Whimsyshire"},
    {"a2dun_spider", 1, "Spider caves"},
    {"trOut_Highlands", 1, "Highlands"},
    {"trOut_Wilderness", 1, "Wilderness"},
    {"trOut_", 1, "Tristram fields"},
    {"px_TristramFields", 1, "Fields of Misery"},
    {"px_FesteringWoods", 1, "Festering Woods"},
    {"a2dun_Zolt", 2, "Archives of Zoltun Kulle"},
    {"a2dun_Aqd", 2, "Aqueducts"},
    {"a2dun_Swr", 2, "Sewers of Caldeum"},
    {"a2dun_Cave", 2, "Desert caves"},
    {"caOut_Boneyard", 2, "Boneyards"},
    {"caOut_Oasis", 2, "Dahlgur Oasis"},
    {"px_caOut", 2, "Oasis paths"},
    {"caOut_Interior", 2, "Cellars"},
    {"px_Desert", 2, "Desert"},
    {"a3dun_Keep", 3, "Bastion's Keep"},
    {"a3dun_IceCaves", 3, "Ice caves"},
    {"px_Battlefield", 3, "Battlefields"},
    {"a4dun_Garden", 4, "Gardens of Hope"},
    {"a4dun_", 4, "Silver Spire"},
    {"x1_westm", 5, "Westmarch"},
    {"x1_BogCave", 5, "Bog caves"},
    {"x1_Bog", 5, "Blood Marsh"},
    {"x1_Catacombs", 5, "Ruins of Corvus"},
    {"x1_Abattoir", 5, "Realm of the Banished"},
    {"x1_Fortress", 5, "Pandemonium Fortress"},
    {"x1_Pand", 5, "Battlefields of Eternity"},
    {"p1_Cesspools", 6, "Plague Tunnels"},
    {"p4_Forest", 6, "Greyhollow Island"},
    {"p4_Ruins", 6, "Ruins of Sescheron"},
    {"p4_IceCaves", 6, "Eternal Woods caves"},
    {"p6_Church", 6, "Temple of the Firstborn"},
    {"p6_Moor", 6, "Shrouded Moors"},
    {"p43_AD", 6, "Darkening of Tristram"},
    {"px_Cave", 6, "Island caves"},
};

void Tell(const std::string & s)
{
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gStatus.sMessage = s;
    gStatus.uMessage++;
    fprintf(stderr, "hideout builder: %s\n", s.c_str());
}

// The exits in a scene's own name (a2dun_Zolt_N_Portal), for one the tile lists lack.
int MaskFromName(const std::string & sName)
{
    std::istringstream s(sName);
    std::string sPart;
    while (std::getline(s, sPart, '_'))
    {
        int nMask = 0;
        for (char c : sPart)
        {
            const char * pt = strchr("NSEW", c);
            if (!pt || nMask & (1 << (pt - "NSEW")))
            {
                nMask = 0;
                break;
            }
            nMask |= 1 << (pt - "NSEW");
        }
        if (nMask)
        {
            return nMask;
        }
    }
    return -1;
}

int MaskOf(const std::string & sName)
{
    auto it = gMasks.find(sName);
    return it != gMasks.end() && it->second > 0 ? it->second : MaskFromName(sName);
}

// Every tile of the game's random dungeons, from the worlds' tile lists (WorldDefinition.h's
// TileInfo): the same scene is in many of them.
void ReadCatalogue()
{
    PooledSNONameList listWorlds(GetSnoNameListPool());
    SNOFileEnumerateSNOsForGroup(WORLD_SNO, &listWorlds);
    std::map<SNO, int> tTiles;
    std::map<SNO, std::vector<SNO>> tWorlds;
    std::map<SNO, std::set<SNO>> tPlaces, tRifts;
    int nWorlds = 0;
    for (POS pos = listWorlds.GetHeadPosition(); pos;)
    {
        SNO snoWorld = listWorlds.GetNext(pos).snoHandle;
        if ((uint32)snoWorld >= kFirstSno)
        {
            continue;
        }
        GameFile f(WORLD_SNO, snoWorld);
        if (!f)
        {
            continue;
        }
        Bytes b = f.Read(0, 0x20);
        const std::string sWorld = SNOToString(WORLD_SNO, snoWorld, FALSE).str();
        const bool bPlain = !HasText(sWorld.c_str(), "_LR_") && !HasText(sWorld.c_str(), "SetDung");  // no rift or set dungeon, which have rules of their own
        Bytes aServer = f.Array(b, 0x10);
        if (!Get<int32>(b, 0xc))  // bDRLG
        {
            const Bytes aChunks = aServer.size() == 0x90 ? f.Array(f.Array(aServer, 0x10), 0) : Bytes();
            for (size_t c = 0; bPlain && c + 0x100 <= aChunks.size(); c += 0x100)
            {
                tPlaces[Get<int32>(aChunks, c + 4)].insert(snoWorld);
            }
            continue;
        }
        nWorlds++;
        for (size_t s = 0; s + 0x90 <= aServer.size(); s += 0x90)
        {
            Bytes aParams = f.Array(aServer, s);
            for (size_t p = 0; p + 0x78 <= aParams.size(); p += 0x78)
            {
                Bytes aTiles = f.Array(aParams, p);
                for (size_t t = 0; t + 0x50 <= aTiles.size(); t += 0x50)
                {
                    int nType = Get<int32>(aTiles, t);
                    SNO snoScene = Get<int32>(aTiles, t + 8);
                    if (snoScene == SNO_NONE)
                    {
                        continue;
                    }
                    if (bPlain)
                    {
                        std::vector<SNO> & a = tWorlds[snoScene];
                        if (a.empty() || a.back() != snoWorld)
                        {
                            a.push_back(snoWorld);
                        }
                    }
                    else if (HasText(sWorld.c_str(), "_LR_"))
                    {
                        tRifts[snoScene].insert(snoWorld);
                    }
                    int nMask = nType >= 0 && nType <= 15 ? nType : -1;
                    auto it = tTiles.insert({snoScene, nMask}).first;
                    if (it->second <= 0 && nMask > 0)
                    {
                        it->second = nMask;
                    }
                }
            }
        }
    }
    std::map<std::string, Tileset> tSets;
    for (const auto & kv : tTiles)
    {
        if (!SNOFileExists(SCENE_SNO, kv.first))
        {
            continue;
        }
        CRefString sScene = SNOToString(SCENE_SNO, kv.first, FALSE);
        Tile t;
        t.sName = sScene.str();
        t.nMask = kv.second;
        const TilesetName * ptSet = NULL;
        for (const TilesetName & n : kTilesets)
        {
            if (strncasecmp(t.sName.c_str(), n.szPrefix, strlen(n.szPrefix)) == 0)
            {
                ptSet = &n;
                break;
            }
        }
        gMasks[t.sName] = t.nMask;
        gTileWorlds[t.sName] = tWorlds[kv.first];
        gTilePlaces[t.sName] = tPlaces[kv.first].empty() ? tRifts[kv.first] : tPlaces[kv.first];
        std::string sKey = ptSet ? std::to_string(ptSet->nAct) + ptSet->szLabel : "7";
        size_t uCut = ptSet ? strlen(ptSet->szPrefix) : 0;
        while (uCut < t.sName.size() && t.sName[uCut] == '_')
        {
            uCut++;
        }
        t.sLabel = uCut < t.sName.size() ? t.sName.substr(uCut) : t.sName;
        std::replace(t.sLabel.begin(), t.sLabel.end(), '_', ' ');
        Tileset & tSet = tSets[sKey];
        tSet.nAct = ptSet ? ptSet->nAct : 6;
        tSet.sLabel = ptSet ? ptSet->szLabel : "Others";
        tSet.aTiles.push_back(t);
    }
    std::vector<Tileset> * paSets = new std::vector<Tileset>;  // for as long as the game runs
    for (auto & kv : tSets)
    {
        std::sort(kv.second.aTiles.begin(), kv.second.aTiles.end(), [](const Tile & a, const Tile & b) { return strcasecmp(a.sLabel.c_str(), b.sLabel.c_str()) < 0; });
        paSets->push_back(kv.second);
    }
    fprintf(stderr, "hideout builder: %zu tiles in %zu tilesets, from %d worlds\n", tTiles.size(), paSets->size(), nWorlds);
    gCatalogue = paSets;
}

// The places of the game's that have monsters, by act and name; one of each name, with the most kinds.
void ReadAreas()
{
    PooledSNONameList listAreas(GetSnoNameListPool());
    SNOFileEnumerateSNOsForGroup(LEVELAREA_SNO, &listAreas);
    std::map<std::pair<int, std::string>, std::pair<int, std::string>> tBest;
    for (POS pos = listAreas.GetHeadPosition(); pos;)
    {
        const SNO sno = listAreas.GetNext(pos).snoHandle;
        const std::string sName = SNOToString(LEVELAREA_SNO, sno, FALSE).str();
        const Act eAct = (uint32)sno < kFirstSno ? LevelAreaGetAct(sno) : ACT_INVALID;
        if (eAct == ACT_INVALID || HasText(sName.c_str(), "_LR_") || HasText(sName.c_str(), "p6_RoF") || HasText(sName.c_str(), "SetDung"))
        {
            continue;
        }
        GameFile f(LEVELAREA_SNO, sno);
        CRefString sLabel;
        if (!f || !StringListFetch(GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS), sName.c_str(), sLabel) || !*sLabel.str() || strchr(sLabel.str(), '[') || strchr(sLabel.str(), '{'))
        {
            continue;
        }
        int nGroups = 0;
        Bytes aPopulations = f.Array(f.Array(f.Read(0, 0x28), 0x20), 0x358);
        for (size_t o = 0; o + 0x98 <= aPopulations.size(); o += 0x98)
        {
            nGroups += Get<int32>(aPopulations, o + 0x6c);
        }
        auto & tOld = tBest[{(int)eAct / 100 + 1, sLabel.str()}];
        if (nGroups > tOld.first)
        {
            tOld = {nGroups, sName};
        }
    }
    std::vector<Area> * pa = new std::vector<Area>;  // for as long as the game runs
    for (const auto & kv : tBest)
    {
        if (kv.second.first)
        {
            Area t;
            t.nAct = kv.first.first;
            t.sLabel = kv.first.second;
            t.sName = kv.second.second;
            pa->push_back(t);
        }
    }
    fprintf(stderr, "zone builder: %zu places with monsters\n", pa->size());
    gAreas = pa;
}

// The floor's height by a place on the edge two scenes share, in the world. Floors stop a little
// short of it.
bool FloorByEdge(const Scene & t, int nDir, float flAlong, float & z)
{
    const float kShort = 4;
    for (const Scene::Cell & c : t.aCells)
    {
        const bool bNS = nDir == EXIT_N || nDir == EXIT_S;
        const float flTo = nDir == EXIT_N ? c.x0 : nDir == EXIT_S ? t.w - c.x1 : nDir == EXIT_W ? c.y0 : t.h - c.y1;
        const float flAt = flAlong - (bNS ? t.y : t.x);
        if (flTo <= kShort && flAt >= (bNS ? c.y0 : c.x0) && flAt <= (bNS ? c.y1 : c.x1))
        {
            z = t.z + c.z1;
            return true;
        }
    }
    return false;
}

const float kStep = 2.5f;       // along an edge
const float kLevel = 4;         // two floors no further apart than this are one
const float kWayThrough = 7.5f;  // how wide a way through has to be

// How two scenes meet along the edge on <a>'s <nDir> side.
std::vector<Join> JoinsOf(const Scene & a, const Scene & b, int nDir)
{
    std::vector<Join> aOut;
    const bool bNS = nDir == EXIT_N || nDir == EXIT_S;
    const float flFrom = bNS ? std::max(a.y, b.y) : std::max(a.x, b.x);
    const float flTo = bNS ? std::min(a.y + a.h, b.y + b.h) : std::min(a.x + a.w, b.x + b.w);
    int nWas = 0;  // 1: floor on one side only, 2: on both
    for (float fl = flFrom + kStep / 2;; fl += kStep)
    {
        int nNow = 0;
        float za = 0, zb = 0;
        if (fl < flTo)
        {
            const bool bA = FloorByEdge(a, nDir, fl, za), bB = FloorByEdge(b, nDir == EXIT_N ? EXIT_S : nDir == EXIT_S ? EXIT_N : nDir == EXIT_E ? EXIT_W : EXIT_E, fl, zb);
            nNow = bA && bB && fabsf(za - zb) <= kLevel ? 2 : bA || bB ? 1 : 0;
            za = bA ? za : zb;
        }
        if (nNow != nWas)
        {
            if (nWas && aOut.back().flLength < kWayThrough)
            {
                aOut.pop_back();
            }
            if (nNow)
            {
                Join j;
                j.bAlongX = !bNS;
                j.bOpen = nNow == 2;
                j.x = bNS ? (nDir == EXIT_N ? a.x : a.x + a.w) : fl - kStep / 2;
                j.y = bNS ? fl - kStep / 2 : (nDir == EXIT_W ? a.y : a.y + a.h);
                j.z = za;
                aOut.push_back(j);
            }
            nWas = nNow;
        }
        if (fl >= flTo)
        {
            break;
        }
        if (nNow)
        {
            aOut.back().flLength += kStep;
        }
    }
    return aOut;
}

// <b>'s side of <a>, when the two lie against each other there, or 0.
int SideOf(const Scene & a, const Scene & b)
{
    const bool bRows = a.y < b.y + b.h && b.y < a.y + a.h, bColumns = a.x < b.x + b.w && b.x < a.x + a.w;
    return bRows && fabsf(b.x + b.w - a.x) < 1 ? EXIT_N : bRows && fabsf(a.x + a.w - b.x) < 1 ? EXIT_S :
        bColumns && fabsf(a.y + a.h - b.y) < 1 ? EXIT_E : bColumns && fabsf(b.y + b.h - a.y) < 1 ? EXIT_W : 0;
}

void AddJoins(const Scene & a, const Scene & b, std::vector<Join> & aOut)
{
    const int nDir = a.bFill || b.bFill ? 0 : SideOf(a, b);
    if (nDir)
    {
        for (const Join & j : JoinsOf(a, b, nDir))
        {
            aOut.push_back(j);
        }
    }
}

// What a zone has in place of a town's services.
const char * const kThings[] = {"Where you arrive", "Waypoint", "Boss", "Way out 1", "Way out 2", "Way out 3", "Way out 4"};
enum
{
    THING_START,
    THING_WAYPOINT,
    THING_BOSS,
    THING_EXIT,
    THINGS = sizeof kThings / sizeof kThings[0]
};

int ThingOf(const Placed & p)
{
    return p.bStart ? THING_START : p.bBoss ? THING_BOSS : p.nExit ? THING_EXIT + p.nExit - 1 : strcasecmp(p.sActor.c_str(), "Waypoint") == 0 ? THING_WAYPOINT : -1;
}

std::string BossLabel(const std::string & sActor)
{
    for (const Boss & t : Bosses())
    {
        if (strcasecmp(t.szActor, sActor.c_str()) == 0)
        {
            return t.szName;
        }
    }
    return sActor;
}

std::string TitleOf(const std::string & sTo)
{
    const Zone * pt = ZoneByName(sTo);
    return pt ? pt->tLayout.sTitle : sTo == "town" ? "the act's town" : "the hideout";
}

std::vector<Station> Things()
{
    std::vector<Station> aOut(THINGS);
    for (int i = 0; i < THINGS; i++)
    {
        aOut[i].szName = kThings[i];
    }
    aOut[THING_BOSS].sNote = BossLabel(gDraftBoss);
    for (const Placed & p : gDraft.aPlaced)
    {
        const int n = ThingOf(p);
        const Scene * pt = n >= 0 && n < THINGS ? SceneAt(gDraft, p.x, p.y) : NULL;
        if (pt)
        {
            Station & s = aOut[n];
            s.bPlaced = true;
            s.x = p.x;
            s.y = p.y;
            s.flAngle = p.flAngle;
            if (Height(*pt, p.x - pt->x, p.y - pt->y, s.z))
            {
                s.z += pt->z;
            }
            if (!p.sTo.empty())
            {
                s.sNote = "to " + TitleOf(p.sTo);
            }
        }
    }
    return aOut;
}

std::vector<Station> Stations()
{
    if (gOnDraft)
    {
        return Things();
    }
    std::vector<Station> aOut(kStationCount);
    for (int i = 0; i < kStationCount; i++)
    {
        Station & s = aOut[i];
        s.szName = kStations[i].szName;
        for (const Placed & p : Edited().aPlaced)
        {
            const Scene * pt = s.bPlaced || strcasecmp(p.sActor.c_str(), kStations[i].atParts[0].szActor) != 0 ? NULL : SceneAt(Edited(), p.x, p.y);
            if (pt)
            {
                s.bPlaced = true;
                s.x = p.x;
                s.y = p.y;
                s.flAngle = p.flAngle;
                float x = p.x - pt->x, y = p.y - pt->y;
                if (Height(*pt, x, y, s.z) || NearestGround(*pt, x, y, s.z))
                {
                    s.x = pt->x + x;  // where it stands, which MarkersFor may have moved
                    s.y = pt->y + y;
                    s.z += pt->z;
                }
            }
        }
    }
    return aOut;
}

void PublishLayout()
{
    std::vector<Piece> aPieces;
    std::vector<Station> aStations = Stations();
    std::vector<Join> aJoins;
    std::vector<Scene> aGround;
    for (size_t i = 0; i < Edited().aScenes.size(); i++)
    {
        for (size_t k = 0; k < i; k++)
        {
            AddJoins(Edited().aScenes[i], Edited().aScenes[k], aJoins);
        }
        if (!Edited().aScenes[i].bFill)
        {
            aGround.push_back(Edited().aScenes[i]);
        }
    }
    for (const Scene & t : Edited().aScenes)
    {
        Piece p;
        p.sName = t.sName;
        p.x = t.x;
        p.y = t.y;
        p.w = t.w;
        p.h = t.h;
        p.bFill = t.bFill;
        p.nMask = t.bFill ? 0 : MaskOf(t.sName);
        aPieces.push_back(p);
    }
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gStatus.aPieces.swap(aPieces);
    gStatus.aStations.swap(aStations);
    gStatus.aJoins.swap(aJoins);
    gGround.swap(aGround);
    gStatus.uLayout++;
}

void PublishPreview()
{
    std::vector<Join> aJoins;
    for (size_t i = 0; gPreview && i < Edited().aScenes.size(); i++)
    {
        if (!gHidden.count((uint32)i))
        {
            AddJoins(gPreviewScene, Edited().aScenes[i], aJoins);
        }
    }
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gStatus.bPreview = gPreview;
    gStatus.tPreview = Piece();
    gStatus.tPreview.sName = gPreviewScene.sName;
    gStatus.tPreview.x = gPreviewScene.x;
    gStatus.tPreview.y = gPreviewScene.y;
    gStatus.tPreview.w = gPreviewScene.w;
    gStatus.tPreview.h = gPreviewScene.h;
    gStatus.tPreview.bFill = gPreviewScene.bFill;
    gStatus.aPreviewJoins.swap(aJoins);
}

bool Overlap(const Scene & a, const Scene & b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

bool HasStart(const Scene & t)
{
    for (const Placed & p : Edited().aPlaced)
    {
        if (p.bStart && Inside(t, p.x, p.y))
        {
            return true;
        }
    }
    return false;
}

// What a tile's files depend on: its scene and what stands on it, but not the numbers markers go by.
std::string SlotKey(const Scene & t, const std::vector<MarkerData> & aMarkers)
{
    std::ostringstream s;
    s << t.sName;
    for (const Placed & p : Edited().aPlaced)
    {
        if (Inside(t, p.x, p.y))
        {
            s << '@' << t.x << ',' << t.y;  // actors are known by the marker set they are from (Sync)
            break;
        }
    }
    for (const MarkerData & m : aMarkers)
    {
        s << '|' << m.snoActor << ' ' << m.x << ' ' << m.y << ' ' << m.z << ' ' << m.flAngle;
        for (const Tag & g : m.aTags)
        {
            s << ' ' << g.uKey << '=' << g.uValue;
        }
    }
    return s.str();
}

// Gives a tile its files: the game's own scene as it is for scenery, else a copy in a spare slot.
// Tiles with the same things on them share one.
bool GiveSlot(Scene & t)
{
    if (t.bFill)
    {
        t.uScene = (uint32)t.snoSource;
        return true;
    }
    if (!GivePiece(t))
    {
        return false;
    }
    std::vector<MarkerData> aMarkers = MarkersFor(Edited(), t);
    const std::string sKey = SlotKey(t, aMarkers);
    auto it = gSlots.find(sKey);
    if (it != gSlots.end())
    {
        t.uScene = it->second;
        t.uMarkers = t.uScene + 1;
        return true;
    }
    if (gSpareNext >= gSpareEnd)
    {
        Tell("That was a lot of tiles: start the game again to look at more");
        return false;
    }
    t.uScene = gSpareNext;
    t.uMarkers = gSpareNext + 1;
    SetSource(t.uScene, t.snoSource);
    if (!Save(MARKERSET_SNO, t.uMarkers, BuildMarkerSet(t.uMarkers, aMarkers, t)) || !Save(SCENE_SNO, t.uScene, CopyScene(t)))
    {
        Tell("Cannot write the tile's files");
        return false;
    }
    if (t.bLit)
    {
        gLit.insert(t.uScene);
    }
    gSpareNext += 2;
    gSlots[sKey] = t.uScene;
    return true;
}

// A tile's piece needs a copy too, without the monsters.
bool GivePiece(Scene & t)
{
    if (t.snoPiece == SNO_NONE)
    {
        return true;
    }
    Scene p;
    p.sName = t.sPiece;
    p.x = p.y = -1e6f;  // nothing of ours stands on it
    if (!ReadScene(p) || !GiveSlot(p))
    {
        return false;
    }
    t.uPiece = p.uScene;
    t.aPieceLabels.clear();
    return true;
}

// The height of the floor by the middle of a scene's edge, in the world.
bool EdgeHeight(const Scene & t, int nDir, float & z)
{
    const float x = nDir == EXIT_N ? 0 : nDir == EXIT_S ? t.w : t.w / 2;
    const float y = nDir == EXIT_W ? 0 : nDir == EXIT_E ? t.h : t.h / 2;
    float flBest = 60 * 60;  // no further from it than this
    bool bFound = false;
    for (const Scene::Cell & c : t.aCells)
    {
        const float dx = std::max(0.0f, std::max(c.x0 - x, x - c.x1)), dy = std::max(0.0f, std::max(c.y0 - y, y - c.y1));
        if (dx * dx + dy * dy < flBest)
        {
            flBest = dx * dx + dy * dy;
            z = t.z + c.z1;
            bFound = true;
        }
    }
    return bFound;
}

// Two tilesets' ways in are seldom at the same place along an edge: looks for where a tile meets
// the one it is put against best, along that edge and in height. False when their floors cannot meet.
bool Align(Scene & t, const Scene & o, int nDir, const std::set<uint32> & tHidden)
{
    const bool bNS = nDir == EXIT_N || nDir == EXIT_S;
    const int nBack = nDir == EXIT_N ? EXIT_S : nDir == EXIT_S ? EXIT_N : nDir == EXIT_E ? EXIT_W : EXIT_E;
    const Scene tAsked = t;
    float flBest = 0;
    for (int i = 0; i < 25; i++)
    {
        Scene c = tAsked;
        const float flSlide = (i + 1) / 2 * (i % 2 ? 10.0f : -10.0f);
        (bNS ? c.y : c.x) += flSlide;
        bool bRoom = true;
        for (size_t k = 0; k < Edited().aScenes.size() && bRoom; k++)
        {
            bRoom = tHidden.count((uint32)k) || !Overlap(c, Edited().aScenes[k]);
        }
        if (!bRoom)
        {
            continue;
        }
        // The heights that would bring floors together, and for how much of the edge.
        c.z = 0;
        std::map<int, float> tHeights;
        const float flFrom = bNS ? std::max(c.y, o.y) : std::max(c.x, o.x);
        const float flTo = bNS ? std::min(c.y + c.h, o.y + o.h) : std::min(c.x + c.w, o.x + o.w);
        for (float fl = flFrom + kStep / 2; fl < flTo; fl += kStep)
        {
            float zo, zc;
            if (FloorByEdge(o, nDir, fl, zo) && FloorByEdge(c, nBack, fl, zc))
            {
                // A step of less than 2 is the floor's own, and the game has whole numbers only.
                tHeights[(int)(fabsf(zo - zc - o.z) < 2 ? o.z : roundf(zo - zc))] += kStep;
            }
        }
        for (const auto & kv : tHeights)
        {
            // As wide as can be, up to a wide gate; then as little moved as can be.
            const float flScore = kv.second < kWayThrough ? 0 : std::min(kv.second, 30.0f) - fabsf(flSlide) * 0.2f;
            if (flScore > flBest)
            {
                flBest = flScore;
                t = c;
                t.z = (float)kv.first;
            }
        }
    }
    return flBest > 0;
}

int OppositeSide(int nDir)
{
    return nDir == EXIT_N ? EXIT_S : nDir == EXIT_S ? EXIT_N : nDir == EXIT_E ? EXIT_W : EXIT_E;
}

// Works out where a tile would go and what it would take the place of.
bool MakePreview(const Request & q, float flHeroX, float flHeroY)
{
    auto it = gRead.find(q.sTile);
    if (it == gRead.end())
    {
        Scene tNew;
        tNew.sName = q.sTile;
        if (!ReadScene(tNew) || tNew.w <= 0 || tNew.h <= 0)
        {
            Tell("This tile cannot be read");
            return false;
        }
        it = gRead.insert({q.sTile, tNew}).first;
    }
    Scene t = it->second;
    t.bFill = q.bFill;
    t.bLit = !q.bFill;
    const Spot & s = q.tSpot;
    AddPiece(t, (uint32)(int)(s.x / 10) * 7 + (uint32)(int)(s.y / 10) * 3);  // another at each spot
    t.x = s.x - (s.nDir == EXIT_N ? t.w : s.nDir == EXIT_S ? 0 : t.w / 2);
    t.y = s.y - (s.nDir == EXIT_W ? t.h : s.nDir == EXIT_E ? 0 : t.h / 2);
    t.x = roundf(t.x / 10) * 10;  // the game's grid for a world of mixed sizes
    t.y = roundf(t.y / 10) * 10;
    if (t.x < 10 - kMargin || t.y < 10 - kMargin || t.x + t.w > kWorldSize - kMargin - 10 || t.y + t.h > kWorldSize - kMargin - 10)
    {
        Tell("The hideout cannot reach any further this way");
        return false;
    }
    std::set<uint32> tHidden;
    for (size_t i = 0; i < Edited().aScenes.size(); i++)
    {
        const Scene & o = Edited().aScenes[i];
        if (!Overlap(t, o) && !(Inside(o, s.cx, s.cy) && !o.bFill))
        {
            continue;
        }
        if (!o.bFill)
        {
            if (!Inside(o, s.cx, s.cy))
            {
                Tell("Too big for this spot");
                return false;
            }
            if (HasStart(o))
            {
                Tell("You arrive on this tile: it stays");
                return false;
            }
            if (Inside(o, flHeroX, flHeroY))
            {
                Tell("You are standing here: step off the tile first");
                return false;
            }
        }
        tHidden.insert((uint32)i);
    }
    // Tilesets have their floors at different heights: make the two sides of the way in level.
    for (const Scene & o : Edited().aScenes)
    {
        const float flIn = 5;
        float flTheirs, flOurs;
        if (o.bFill || t.bFill || s.nDir <= 0 || !Inside(o, s.x + (s.nDir == EXIT_N ? flIn : s.nDir == EXIT_S ? -flIn : 0), s.y + (s.nDir == EXIT_W ? flIn : s.nDir == EXIT_E ? -flIn : 0)))
        {
            continue;
        }
        if (!Align(t, o, s.nDir, tHidden) && EdgeHeight(o, s.nDir, flTheirs) && EdgeHeight(t, OppositeSide(s.nDir), flOurs))
        {
            t.z = fabsf(flTheirs - flOurs - o.z) < 2 ? o.z : roundf(flTheirs - flOurs);
        }
        fprintf(stderr, "hideout builder: %s at %g, %g, height %g beside %s\n", t.sName.c_str(), t.x, t.y, t.z, o.sName.c_str());
        break;
    }
    if (!GiveSlot(t))
    {
        return false;
    }
    gPreviewScene = t;
    gPreview = true;
    gHidden = tHidden;
    gDirty = true;
    return true;
}

void ClearPreview()
{
    gDirty = gDirty || gPreview;
    gPreview = false;
    gHidden.clear();
}

std::string DraftsFolder() { return ZonesFolder() + "/drafts"; }

// A zone as its file has it. <sWorld> "auto": to be chosen when it is finished.
std::string ZoneText(const Layout & tLayout, const std::string & sWorld)
{
    std::ostringstream s;
    s << "# A zone, as the builder left it (src/mods/hideout.cpp says what the lines mean).\n"
      << "title " << tLayout.sTitle << "\nact " << tLayout.nAct << "\nworld " << sWorld << "\nspawnlike " << tLayout.sSpawnLike << "\ndensity " << tLayout.flDensity << "\n";
    if (tLayout.bPin)
    {
        s << "pin " << tLayout.nPinX << " " << tLayout.nPinY << "\n";
    }
    for (const auto & m : tLayout.aMonsters)
    {
        s << "monster " << m.first << " " << m.second << "\n";
    }
    s << "\n";
    for (const Scene & t : tLayout.aScenes)
    {
        s << "scene " << t.sName << " " << t.x << " " << t.y;
        if (t.z != 0)
        {
            s << " " << t.z;
        }
        s << (t.bFill ? " fill" : "") << (t.sPiece.empty() ? "" : " piece " + t.sPiece) << "\n";
    }
    s << "\n";
    std::vector<Placed> aPlaced = tLayout.aPlaced;
    std::stable_sort(aPlaced.begin(), aPlaced.end(), [](const Placed & a, const Placed & b) { return a.nExit < b.nExit; });
    for (const Placed & p : aPlaced)
    {
        if (p.bStart)
        {
            s << "start";
        }
        else if (p.bBoss)
        {
            s << "boss " << p.sActor;
        }
        else if (!p.sTo.empty())
        {
            s << "exit " << p.sTo;
        }
        else
        {
            s << "place " << p.sActor;
        }
        s << " " << p.x << " " << p.y << " " << p.flAngle;
        if (p.bHasZ)
        {
            s << " " << p.flScale << " " << p.z;
        }
        else if (p.flScale > 0)
        {
            s << " " << p.flScale;
        }
        s << "\n";
    }
    return s.str();
}

// In one go, so that a file is never half there.
bool WriteText(const std::string & sFile, const std::string & sText)
{
    std::ofstream f(sFile + ".new", std::ios::binary | std::ios::trunc);
    f << sText;
    f.close();
    if (!f)
    {
        return false;
    }
    remove(sFile.c_str());
    return rename((sFile + ".new").c_str(), sFile.c_str()) == 0;
}

void WriteDraft()
{
    mkdir(DraftsFolder().c_str(), 0755);
    if (!WriteText(DraftsFolder() + "/" + gDraftName + ".txt", ZoneText(gDraft, gDraft.sWorld)))
    {
        Tell("Cannot write the zone's draft: it lasts until the game ends");
    }
}

// The zones and drafts there are, the one in hand, and the maps, for the screen.
void PublishZones()
{
    std::vector<ZoneEntry> aZones;
    std::set<std::string> tDrafts;
    for (const std::string & sName : TextFiles(DraftsFolder()))
    {
        tDrafts.insert(sName);
    }
    for (int i = 0; i < gZoneCount; i++)
    {
        const Zone & t = gZones[i];
        if (!t.bGone)
        {
            ZoneEntry e;
            e.sName = t.sName;
            e.sTitle = t.tLayout.sTitle;
            e.nAct = MapAct(t);
            e.bReady = t.bReady;
            e.bDraft = tDrafts.erase(t.sName) != 0;
            aZones.push_back(e);
        }
    }
    for (const std::string & sName : tDrafts)
    {
        Layout t;
        std::ifstream f(DraftsFolder() + "/" + sName + ".txt");
        if (Parse(f, t))
        {
            ZoneEntry e;
            e.sName = sName;
            e.sTitle = t.sTitle;
            e.nAct = t.nAct;
            e.bDraft = true;
            aZones.push_back(e);
        }
    }
    ZoneInfo tZone;
    tZone.bOn = gOnDraft;
    if (gOnDraft)
    {
        tZone.sName = gDraftName;
        tZone.sTitle = gDraft.sTitle;
        tZone.nAct = gDraft.nAct;
        tZone.sMonsters = gDraft.sSpawnLike;
        tZone.flDensity = gDraft.flDensity;
        tZone.sBoss = gDraftBoss;
        tZone.bPin = gDraft.bPin;
        tZone.nPinX = gDraft.nPinX;
        tZone.nPinY = gDraft.nPinY;
        const CachedWaypointArray & aWaypoints = ActGetCachedWaypointArray();
        for (int32 i = 0; i < (int32)aWaypoints.size(); i++)
        {
            const CachedWaypoint & t = aWaypoints[i];
            const Zone * pt = ZoneByLevelArea(t.tInfo.snoLevelArea);
            if ((int)t.eSourceAct / 100 + 1 == gDraft.nAct && !(pt && pt->sName == gDraftName))
            {
                MapSpot m;
                m.sName = LevelAreaGetLocalizedName(t.tInfo.snoLevelArea).str();
                m.x = t.tInfo.pointMapLocation.x;
                m.y = t.tInfo.pointMapLocation.y;
                tZone.aMap.push_back(m);
            }
        }
    }
    std::vector<Station> aStations = Stations();
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gStatus.tZone = tZone;
    gStatus.aZones.swap(aZones);
    gStatus.aStations.swap(aStations);
    gStatus.uLayout++;
}

// The world whose sky, weather, music and events suit a zone: the random dungeon that has the most of
// its tiles, and the oldest of those. Outdoors there is mostly none, and it is the place they are from,
// or a rift for those only rifts have.
std::string WorldFor(const Layout & tLayout)
{
    std::map<SNO, int> tCount;
    for (const Scene & t : tLayout.aScenes)
    {
        for (SNO sno : gTileWorlds[t.sName])
        {
            tCount[sno]++;
        }
    }
    if (tCount.empty())
    {
        for (const Scene & t : tLayout.aScenes)
        {
            for (SNO sno : gTilePlaces[t.sName])
            {
                tCount[sno]++;
            }
        }
    }
    SNO snoBest = SNO_NONE;
    int nBest = 0;
    for (const auto & kv : tCount)
    {
        if (kv.second > nBest)
        {
            nBest = kv.second;
            snoBest = kv.first;
        }
    }
    return snoBest == SNO_NONE ? "a1trDun_Level04" : SNOToString(WORLD_SNO, snoBest, FALSE).str();
}

// Moves all of a layout, by the game's grid.
void Shift(Layout & tLayout, float x, float y)
{
    for (Scene & t : tLayout.aScenes)
    {
        t.x += x;
        t.y += y;
    }
    for (Placed & p : tLayout.aPlaced)
    {
        p.x += x;
        p.y += y;
    }
}

void Bounds(const Layout & tLayout, float & x0, float & y0, float & x1, float & y1)
{
    x0 = y0 = 1e9f;
    x1 = y1 = -1e9f;
    for (const Scene & t : tLayout.aScenes)
    {
        x0 = std::min(x0, t.x);
        y0 = std::min(y0, t.y);
        x1 = std::max(x1, t.x + t.w);
        y1 = std::max(y1, t.y + t.h);
    }
}

// Takes a zone in hand: a workshop of its own, and the hero in it.
bool OpenDraft(const Layout & tLayout, const std::string & sName, ACDID idACDHero)
{
    if (gWorkshops >= kWorkshops)
    {
        Tell("That was a lot of zones: start the game again to work on more");
        return false;
    }
    Layout t = tLayout;
    bool bStart = false;
    for (size_t i = 0; i < t.aScenes.size();)
    {
        t.aScenes[i].aCells.clear();
        if (!ReadScene(t.aScenes[i]))
        {
            t.aScenes.erase(t.aScenes.begin() + i);
            continue;
        }
        t.aScenes[i].bLit = !t.aScenes[i].bFill;  // in the workshop only
        AddPiece(t.aScenes[i]);
        i++;
    }
    for (const Placed & p : t.aPlaced)
    {
        bStart = bStart || (p.bStart && SceneAt(t, p.x, p.y));
    }
    if (t.aScenes.empty() || !bStart)
    {
        Tell("This zone has no place to arrive at");
        return false;
    }
    float x0, y0, x1, y1;
    Bounds(t, x0, y0, x1, y1);
    if (x1 - x0 > kWorldSize - 100 || y1 - y0 > kWorldSize - 100)
    {
        Tell("This zone is too big for the builder");
        return false;
    }
    const float flMiddle = kWorldSize / 2 - kMargin;
    Shift(t, roundf((flMiddle - (x0 + x1) / 2) / 10) * 10, roundf((flMiddle - (y0 + y1) / 2) / 10) * 10);
    gOnDraft = true;
    gDraft = t;
    gDraftName = sName;
    gDraftBoss.clear();
    for (const Placed & p : gDraft.aPlaced)
    {
        gDraftBoss = p.bBoss ? p.sActor : gDraftBoss;
    }
    for (Scene & tScene : gDraft.aScenes)
    {
        if (!GiveSlot(tScene))
        {
            return false;
        }
    }
    gDraftWorld = kWorkshopSno + gWorkshops;
    Layout tWorld = gDraft;
    tWorld.sWorld = gLayout.sWorld;  // with a fixed layout, as that has to be
    const Bytes aWorld = BuildWorld(tWorld, gDraftWorld, kWorkshopArea);
    SetSource(gDraftWorld, SNOFileLookupGUID(WORLD_SNO, tWorld.sWorld.c_str()));
    if (aWorld.empty() || !Save(WORLD_SNO, gDraftWorld, aWorld))
    {
        Tell("Cannot write the workshop's files");
        return false;
    }
    gWorkshops++;
    fprintf(stderr, "zone builder: %s in hand, in workshop %u\n", sName.c_str(), gWorkshops);
    return sGo(idACDHero, true, gDraftWorld, kZoneStart);
}

// 0 to n - 1.
int Dice(int n)
{
    static std::mt19937 s((unsigned)time(NULL));
    return (int)(s() % (unsigned)n);
}

// Whether a random layout may have a tile: not one with a door of the game's in it, which leads out of
// the zone, nor the Archives' rooms of another realm.
bool ForRandom(const Tile & t)
{
    for (const char * sz : {"exit", "entrance", "portal", "shadow_realm"})
    {
        if (HasText(t.sName.c_str(), sz))
        {
            return false;
        }
    }
    return t.nMask > 0;
}

// Lays out nTiles tiles of a set at random, on a grid, so that every opening meets another: first
// which cells there are and how they join, then for each a tile with just those openings. The hero
// arrives in a dead end beside a waypoint, and a boss waits in the cell that is farthest from it, or
// each in the next cell that has room: some dead ends (trDun_Cave_N_01) are no more than the opening.
bool RandomLayout(const Tileset & tSet, int nTiles, Layout & tLayout)
{
    typedef std::vector<std::pair<Scene, int>> Choices;  // with their openings
    std::map<int, Choices> tBySize;
    for (const Tile & t : tSet.aTiles)
    {
        if (!ForRandom(t))
        {
            continue;
        }
        Scene tScene;
        tScene.sName = t.sName;
        float x = 0, y = 0, z = 0;
        if (ReadScene(tScene) && tScene.w > 0 && tScene.w == tScene.h && NearestGround(tScene, x, y, z))
        {
            tBySize[(int)tScene.w].push_back(std::make_pair(tScene, t.nMask));
        }
    }
    const Choices * pa = NULL;
    for (const auto & kv : tBySize)
    {
        pa = !pa || kv.second.size() > pa->size() ? &kv.second : pa;
    }
    if (!pa)
    {
        return false;
    }
    const float flSize = (*pa)[0].first.w;
    const int nSide = std::min(8, (int)((kWorldSize - 100) / flSize));
    struct Way
    {
        int nDir, nBack, dx, dy;
    };
    const Way aWays[] = {{EXIT_N, EXIT_S, -1, 0}, {EXIT_S, EXIT_N, 1, 0}, {EXIT_E, EXIT_W, 0, 1}, {EXIT_W, EXIT_E, 0, -1}};
    const float kRoom = 2500;  // 50 by 50: more is no better
    std::vector<int> anHave[16], anRoomy[16];
    float aflRoom[16] = {};    // what the tiles in anRoomy have, up to kRoom
    for (size_t i = 0; i < pa->size(); i++)
    {
        anHave[(*pa)[i].second & 15].push_back((int)i);
        float flFloor = 0;
        for (const Scene::Cell & c : (*pa)[i].first.aCells)
        {
            flFloor += (c.x1 - c.x0) * (c.y1 - c.y0);
        }
        flFloor = std::min(flFloor, kRoom);
        const int nMask = (*pa)[i].second & 15;
        if (flFloor > aflRoom[nMask])
        {
            aflRoom[nMask] = flFloor;
            anRoomy[nMask].clear();
        }
        if (flFloor == aflRoom[nMask])
        {
            anRoomy[nMask].push_back((int)i);
        }
    }
    for (int nTry = 0; nTry < 2000; nTry++)
    {
        std::map<std::pair<int, int>, int> tCells;  // and their openings
        std::vector<std::pair<int, int>> aOrder(1, std::make_pair(nSide / 2, nSide / 2));
        tCells[aOrder[0]] = 0;
        for (int nStep = 0; nStep < 1000 && (int)aOrder.size() < nTiles; nStep++)
        {
            // Mostly on from the last cells, which makes passages rather than a block.
            const int nBack = Dice(3) ? std::min(3, (int)aOrder.size()) : (int)aOrder.size();
            const std::pair<int, int> tFrom = aOrder[aOrder.size() - 1 - Dice(nBack)];
            const Way & tWay = aWays[Dice(4)];
            const std::pair<int, int> tTo(tFrom.first + tWay.dx, tFrom.second + tWay.dy);
            if (tTo.first < 0 || tTo.second < 0 || tTo.first >= nSide || tTo.second >= nSide)
            {
                continue;
            }
            const bool bNew = !tCells.count(tTo);
            if (!bNew && Dice(8))
            {
                continue;  // a way round now and then
            }
            if (anHave[(tCells[tFrom] | tWay.nDir) & 15].empty())
            {
                continue;
            }
            tCells[tFrom] |= tWay.nDir;
            tCells[tTo] |= tWay.nBack;
            if (bNew)
            {
                aOrder.push_back(tTo);
            }
        }
        bool bGood = (int)aOrder.size() == nTiles;
        std::vector<std::pair<int, int>> aEnds;
        for (const auto & kv : tCells)
        {
            bGood = bGood && !anHave[kv.second].empty();
            if (__builtin_popcount(kv.second) == 1)
            {
                aEnds.push_back(kv.first);
            }
        }
        if (!bGood || aEnds.empty())
        {
            continue;
        }
        auto Walk = [&](const std::pair<int, int> & tFrom) {  // every cell, the nearest first
            std::vector<std::pair<int, int>> aWalk(1, tFrom);
            std::set<std::pair<int, int>> tSeen(aWalk.begin(), aWalk.end());
            for (size_t i = 0; i < aWalk.size(); i++)
            {
                const std::pair<int, int> tAt = aWalk[i];
                for (const Way & tWay : aWays)
                {
                    const std::pair<int, int> tTo(tAt.first + tWay.dx, tAt.second + tWay.dy);
                    if ((tCells[tAt] & tWay.nDir) && tSeen.insert(tTo).second)
                    {
                        aWalk.push_back(tTo);
                    }
                }
            }
            return aWalk;
        };
        // The first with the most room, in the half of the walk that is nearest its beginning.
        auto Roomiest = [&](const std::vector<std::pair<int, int>> & aWalk) {
            std::pair<int, int> tBest = aWalk[0];
            for (size_t i = 1; i < aWalk.size() / 2; i++)
            {
                tBest = aflRoom[tCells[aWalk[i]]] > aflRoom[tCells[tBest]] ? aWalk[i] : tBest;
            }
            return tBest;
        };
        const std::pair<int, int> tStart = Roomiest(Walk(aEnds[Dice((int)aEnds.size())]));
        std::vector<std::pair<int, int>> aBack = Walk(tStart);
        std::reverse(aBack.begin(), aBack.end());
        const std::pair<int, int> tBoss = Roomiest(aBack);
        tLayout.aScenes.clear();
        tLayout.aPlaced.clear();
        auto Put = [&](const Scene & tScene, const char * szActor, float x, float y) {
            Placed p;
            p.sActor = szActor;
            p.flAngle = 90;
            p.x = x - tScene.x;
            p.y = y - tScene.y;
            float z;
            NearestGround(tScene, p.x, p.y, z);
            p.x = roundf(tScene.x + p.x);
            p.y = roundf(tScene.y + p.y);
            return p;
        };
        for (const auto & kv : tCells)
        {
            const std::vector<int> & an = (kv.first == tStart || kv.first == tBoss ? anRoomy : anHave)[kv.second];
            Scene tScene = (*pa)[an[Dice((int)an.size())]].first;
            tScene.x = kv.first.first * flSize;
            tScene.y = kv.first.second * flSize;
            if (kv.first == tStart)
            {
                const Placed p = Put(tScene, "Start_Location_0", tScene.x + flSize / 2, tScene.y + flSize / 2);
                tLayout.aPlaced.push_back(p);
                tLayout.aPlaced.back().bStart = true;
                Placed tBest = p;
                for (int i = 0; i < 8; i++)  // beside it, where there is the most room
                {
                    const Placed o = Put(tScene, "Waypoint", p.x + 22 * cosf(i * 0.785398f), p.y + 22 * sinf(i * 0.785398f));
                    tBest = hypotf(o.x - p.x, o.y - p.y) > hypotf(tBest.x - p.x, tBest.y - p.y) + 1 ? o : tBest;
                }
                if (hypotf(tBest.x - p.x, tBest.y - p.y) >= 12)
                {
                    tLayout.aPlaced.push_back(tBest);
                }
            }
            if (kv.first == tBoss)
            {
                tLayout.aPlaced.push_back(Put(tScene, Bosses()[Dice((int)Bosses().size())].szActor, tScene.x + flSize / 2, tScene.y + flSize / 2));
                tLayout.aPlaced.back().bBoss = true;
            }
            tLayout.aScenes.push_back(tScene);
        }
        return true;
    }
    return false;
}

// One tile of a tileset, with as many ways on as there is, or nTiles at random, and the hero there.
bool NewZone(int nAct, int nTileset, int nTiles, ACDID idACDHero)
{
    const std::vector<Tileset> & aSets = *gCatalogue.load();
    if (nTileset < 0 || nTileset >= (int)aSets.size() || nAct < 1 || nAct > kActSix)
    {
        return false;
    }
    Layout t;
    int nBest = -1;
    if (nTiles > 1 && !RandomLayout(aSets[nTileset], nTiles, t))
    {
        Tell("These tiles do not make a random zone of that size");
        return false;
    }
    for (const Tile & tTile : aSets[nTileset].aTiles)
    {
        if (nTiles > 1)
        {
            break;
        }
        const int nScore = tTile.nMask > 0 ? __builtin_popcount(tTile.nMask) : 0;
        if (nScore <= nBest)
        {
            continue;
        }
        Scene tScene;
        tScene.sName = tTile.sName;
        Placed tStart;
        tStart.sActor = "Start_Location_0";
        tStart.bStart = true;
        tStart.flAngle = 90;
        if (!ReadScene(tScene) || tScene.w <= 0)
        {
            continue;
        }
        tStart.x = tScene.w / 2;
        tStart.y = tScene.h / 2;
        if (!NearestGround(tScene, tStart.x, tStart.y, tStart.z))
        {
            continue;
        }
        tStart.x = roundf(tStart.x);
        tStart.y = roundf(tStart.y);
        tStart.z = 0;
        nBest = nScore;
        t.aScenes.assign(1, tScene);
        t.aPlaced.assign(1, tStart);
    }
    if (t.aScenes.empty())
    {
        Tell("None of these tiles has a floor to start on");
        return false;
    }
    const char * const aszLike[] = {"A1_trDun_Level04", "A2_dun_Zolt_Level01", "A3_dun_Keep_Level04", "A4_dun_Spire_01", "X1_Catacombs_Level01", "X1_Catacombs_Level01"};
    t.sTitle = "A New Zone";
    t.sWorld = "auto";
    t.nAct = nAct;
    t.sSpawnLike = aszLike[nAct - 1];
    std::string sName;
    for (int i = 1;; i++)
    {
        sName = "new-" + std::to_string(i);
        if (!std::ifstream(DraftsFolder() + "/" + sName + ".txt") && !std::ifstream(ZonesFolder() + "/" + sName + ".txt"))
        {
            break;
        }
    }
    if (!OpenDraft(t, sName, idACDHero))
    {
        return false;
    }
    WriteDraft();
    return true;
}

bool EditZone(const std::string & sName, ACDID idACDHero)
{
    Layout t;
    std::ifstream fDraft(DraftsFolder() + "/" + sName + ".txt");
    std::ifstream fZone(ZonesFolder() + "/" + sName + ".txt");
    if (!Parse(fDraft ? fDraft : fZone, t))
    {
        Tell("This zone's file cannot be read");
        return false;
    }
    if (t.sTitle.empty())
    {
        t.sTitle = sName;
    }
    if (!t.nAct)
    {
        const Zone * pt = ZoneByName(sName);
        t.nAct = pt ? MapAct(*pt) : 1;
    }
    return OpenDraft(t, sName, idACDHero);
}

// A file's name for a title that no other zone has.
std::string FileName(const std::string & sTitle)
{
    std::string s;
    for (char c : sTitle)
    {
        if (isalnum((unsigned char)c))
        {
            s += (char)tolower((unsigned char)c);
        }
        else if (!s.empty() && s.back() != '-' && c != '\'')
        {
            s += '-';
        }
    }
    while (!s.empty() && s.back() == '-')
    {
        s.pop_back();
    }
    s = s.empty() || s == "town" || s == "hideout" ? "zone" : s;
    std::string sFree = s;
    for (int i = 2; std::ifstream(ZonesFolder() + "/" + sFree + ".txt"); i++)
    {
        sFree = s + "-" + std::to_string(i);
    }
    return sFree;
}

// Writes the zone's file and adds it to the running game.
void FinishZone(bool bGo, ACDID idACDHero)
{
    Layout t = gDraft;
    bool bStart = false;
    for (const Placed & p : t.aPlaced)
    {
        const Scene * pt = SceneAt(t, p.x, p.y);
        bStart = bStart || (p.bStart && pt);
    }
    if (!bStart)
    {
        Tell("Put down where you arrive first");
        return;
    }
    if (gZoneCount >= kZoneSlots)
    {
        Tell("That was a lot of zones: start the game again and finish this one then");
        return;
    }
    float x0, y0, x1, y1;
    Bounds(t, x0, y0, x1, y1);
    Shift(t, -x0, -y0);
    const bool bKnown = (bool)std::ifstream(ZonesFolder() + "/" + gDraftName + ".txt");
    const std::string sName = bKnown ? gDraftName : FileName(t.sTitle);
    const std::string sFile = ZonesFolder() + "/" + sName + ".txt";
    if (bKnown)
    {
        std::ifstream f(sFile, std::ios::binary);
        std::stringstream sOld;
        sOld << f.rdbuf();
        f.close();
        if (!WriteText(ZonesFolder() + "/" + sName + ".before", sOld.str()))
        {
            Tell("Cannot keep a copy of the zone as it was, so it stays so");
            return;
        }
    }
    if (!WriteText(sFile, ZoneText(t, t.sWorld == "auto" ? WorldFor(t) : t.sWorld)))
    {
        Tell("Cannot write the zone's file");
        return;
    }
    Zone * ptOld = ZoneByName(sName);
    Zone * ptNew = ReadZone(sName);
    if (ptNew)
    {
        BuildZone(*ptNew);
    }
    if (!ptNew || !ptNew->bReady)
    {
        if (ptNew)
        {
            ptNew->bGone = true;
        }
        Tell("The zone is saved, but the game cannot make it: the log says why");
        return;
    }
    if (ptOld)
    {
        ptOld->bGone = true;
    }
    remove((DraftsFolder() + "/" + gDraftName + ".txt").c_str());
    gDraftName = sName;
    ActCacheWaypoints(GameGetCurrentAct());
    gZonesChanged++;
    const char * const aszActs[] = {"I", "II", "III", "IV", "V", "VI"};
    Tell(t.sTitle + " is on Act " + aszActs[t.nAct - 1] + "'s map");
    PublishZones();
    if (bGo)
    {
        sGo(idACDHero, true, ptNew->uWorld, kZoneStart);
    }
}

// Writes layout.txt: the text it was read from, with the scenes and the placed things as they are
// now. Lines that still hold stay as they were.
void WriteLayout()
{
    if (gOnDraft)
    {
        WriteDraft();
        return;
    }
    std::stringstream sIn;
    if (gMine)
    {
        std::ifstream f(Folder() + "/layout.txt");
        sIn << f.rdbuf();
    }
    else
    {
        const char * szBody = strstr(kDefaultLayout, "title ");
        sIn << "# My hideout, as the builder left it (src/mods/hideout.cpp says what the lines mean).\n"
               "# Delete this file to go back to the one the mod comes with.\n" << szBody;
    }
    std::string sOut, sLine, sScenes;
    for (const Scene & t : Edited().aScenes)
    {
        char sz[512], szHeight[32] = "";
        if (t.z != 0)
        {
            snprintf(szHeight, sizeof szHeight, " %g", t.z);
        }
        snprintf(sz, sizeof sz, "scene %s %g %g%s%s%s%s%s\n", t.sName.c_str(), t.x, t.y, szHeight, t.bFill ? " fill" : "", t.bLit ? " lit" : "", t.sPiece.empty() ? "" : " piece ", t.sPiece.c_str());
        sScenes += sz;
    }
    std::vector<Placed> aLeft = Edited().aPlaced;
    while (std::getline(sIn, sLine))
    {
        std::istringstream s(sLine);
        std::string sWord;
        s >> sWord;
        if (sWord == "scene")
        {
            sOut += sScenes;
            sScenes.clear();
            continue;
        }
        if (sWord == "place")
        {
            Placed p;
            s >> p.sActor >> p.x >> p.y >> p.flAngle;
            auto it = std::find_if(aLeft.begin(), aLeft.end(), [&](const Placed & t) { return !t.bStart && t.sActor == p.sActor && t.x == p.x && t.y == p.y && t.flAngle == p.flAngle; });
            if (it == aLeft.end())
            {
                continue;
            }
            aLeft.erase(it);
        }
        sOut += sLine + "\n";
    }
    sOut += sScenes;
    for (const Placed & p : aLeft)
    {
        if (!p.bStart)
        {
            char sz[256];
            snprintf(sz, sizeof sz, "place %s %g %g %g\n", p.sActor.c_str(), p.x, p.y, p.flAngle);
            sOut += sz;
        }
    }
    const std::string sFile = Folder() + "/layout.txt";
    std::ofstream f(sFile + ".new", std::ios::binary | std::ios::trunc);
    f << sOut;
    f.close();
    if (f)
    {
        remove(sFile.c_str());
    }
    if (!f || rename((sFile + ".new").c_str(), sFile.c_str()) != 0)
    {
        Tell("Cannot write layout.txt: this change lasts until the game ends");
        return;
    }
    gMine = true;
}

void KeepPreview()
{
    std::vector<Scene> aScenes;
    for (size_t i = 0; i < Edited().aScenes.size(); i++)
    {
        if (!gHidden.count((uint32)i))
        {
            aScenes.push_back(Edited().aScenes[i]);
        }
    }
    aScenes.push_back(gPreviewScene);
    Edited().aScenes.swap(aScenes);
    gPreview = false;
    gHidden.clear();
    gDirty = true;
    Tell("Placed " + gPreviewScene.sName);
    WriteLayout();
    PublishLayout();
}

void RemoveAt(float x, float y, float flHeroX, float flHeroY)
{
    int nFound = -1;
    for (size_t i = 0; i < Edited().aScenes.size(); i++)
    {
        const Scene & t = Edited().aScenes[i];
        if (Inside(t, x, y) && (nFound < 0 || Edited().aScenes[nFound].bFill))
        {
            nFound = (int)i;
        }
    }
    if (nFound < 0)
    {
        Tell("Nothing to remove here");
        return;
    }
    const Scene t = Edited().aScenes[nFound];
    if (!t.bFill && Inside(t, flHeroX, flHeroY))
    {
        Tell("You are standing here: step off the tile first");
        return;
    }
    for (const Placed & p : Edited().aPlaced)
    {
        if (t.bFill || !Inside(t, p.x, p.y))
        {
            continue;
        }
        if (gOnDraft && ThingOf(p) >= 0)
        {
            Tell(std::string(kThings[ThingOf(p)]) + " is on this tile: move it first");
            return;
        }
        const int nStation = StationOf(p.sActor);
        if (p.bStart || nStation >= 0 || strcasecmp(p.sActor.c_str(), "hearthPortal") == 0)
        {
            Tell(nStation >= 0 ? std::string(kStations[nStation].szName) + " is on this tile: move it first, or put another tile in its place" : "You arrive on this tile: it stays");
            return;
        }
    }
    if (!t.bFill)  // its furniture goes with it
    {
        std::vector<Placed> & a = Edited().aPlaced;
        a.erase(std::remove_if(a.begin(), a.end(), [&](const Placed & p) { return Inside(t, p.x, p.y); }), a.end());
    }
    Edited().aScenes.erase(Edited().aScenes.begin() + nFound);
    gDirty = true;
    Tell("Removed " + t.sName);
    WriteLayout();
    PublishLayout();
}

// Gives the scenes whose services changed new files. The world's own scenes stay, and only their
// services are made again (Sync).
void StationsChanged(const std::vector<Placed> & aWas)
{
    Layout tWas = Edited();
    tWas.aPlaced = aWas;
    for (Scene & t : Edited().aScenes)
    {
        if (!t.bFill && SlotKey(t, MarkersFor(tWas, t)) != SlotKey(t, MarkersFor(Edited(), t)) && !GiveSlot(t))
        {
            break;
        }
    }
    gDirty = true;
    WriteLayout();
    PublishLayout();
}

void TakeStation(int nStation)
{
    std::vector<Placed> & a = Edited().aPlaced;
    if (gOnDraft)
    {
        a.erase(std::remove_if(a.begin(), a.end(), [&](const Placed & p) { return ThingOf(p) == nStation; }), a.end());
        return;
    }
    a.erase(std::remove_if(a.begin(), a.end(), [&](const Placed & p) { return StationOf(p.sActor) == nStation; }), a.end());
}

bool SetThing(int nThing, float x, float y, float flAngle)
{
    const Scene * pt = SceneAt(gDraft, x, y);
    float z;
    if (!pt || !Height(*pt, x - pt->x, y - pt->y, z))
    {
        Tell("There is no floor to stand on here");
        return false;
    }
    Placed t;
    t.sActor = nThing == THING_START ? "Start_Location_0" : nThing == THING_WAYPOINT ? "Waypoint" : kExitActor;
    t.bStart = nThing == THING_START;
    if (nThing == THING_BOSS)
    {
        gDraftBoss = gDraftBoss.empty() ? Bosses()[0].szActor : gDraftBoss;
        t.sActor = gDraftBoss;
        t.bBoss = true;
    }
    else if (nThing >= THING_EXIT)
    {
        t.nExit = nThing - THING_EXIT + 1;
        t.sTo = "hideout";
        for (const Placed & p : gDraft.aPlaced)
        {
            t.sTo = p.nExit == t.nExit ? p.sTo : t.sTo;
        }
    }
    t.x = roundf(x * 10) / 10;
    t.y = roundf(y * 10) / 10;
    t.flAngle = flAngle;
    const std::vector<Placed> aWas = gDraft.aPlaced;
    TakeStation(nThing);
    gDraft.aPlaced.push_back(t);
    Tell(std::string(kThings[nThing]) + " placed");
    StationsChanged(aWas);
    return true;
}

bool SetStation(int nStation, float x, float y, float flAngle)
{
    if (nStation < 0 || nStation >= (gOnDraft ? (int)THINGS : kStationCount))
    {
        return false;
    }
    if (gOnDraft)
    {
        return SetThing(nStation, x, y, flAngle);
    }
    const StationKind & tKind = kStations[nStation];
    const Scene * pt = SceneAt(Edited(), x, y);
    float z;
    if (!pt || !Height(*pt, x - pt->x, y - pt->y, z))
    {
        Tell("There is no floor to stand on here");
        return false;
    }
    const std::vector<Placed> aWas = Edited().aPlaced;
    TakeStation(nStation);
    const float flCos = cosf(flAngle * 3.14159265f / 180), flSin = sinf(flAngle * 3.14159265f / 180);
    for (const StationPart & t : tKind.atParts)
    {
        if (!t.szActor)
        {
            continue;
        }
        Placed p;
        p.sActor = t.szActor;
        p.x = x + t.flAhead * flCos - t.flSide * flSin;
        p.y = y + t.flAhead * flSin + t.flSide * flCos;
        p.flAngle = remainderf(flAngle + t.flTurn, 360);
        const Scene * ptOn = SceneAt(Edited(), p.x, p.y);
        if (!ptOn || !Height(*ptOn, p.x - ptOn->x, p.y - ptOn->y, z))
        {
            float flX = p.x - pt->x, flY = p.y - pt->y;
            NearestGround(*pt, flX, flY, z);
            p.x = pt->x + flX;
            p.y = pt->y + flY;
        }
        p.x = roundf(p.x * 10) / 10;  // as layout.txt will have them
        p.y = roundf(p.y * 10) / 10;
        Edited().aPlaced.push_back(p);
    }
    Tell(std::string(tKind.szName) + " placed");
    StationsChanged(aWas);
    return true;
}

void DropStation(int nStation)
{
    if (nStation < 0 || nStation >= (gOnDraft ? (int)THINGS : kStationCount))
    {
        return;
    }
    const std::string sName = gOnDraft ? kThings[nStation] : kStations[nStation].szName;
    if (gOnDraft && nStation == THING_START)
    {
        Tell("A zone needs a place to arrive at: move it instead");
        return;
    }
    const std::vector<Placed> aWas = Edited().aPlaced;
    TakeStation(nStation);
    if (Edited().aPlaced.size() == aWas.size())
    {
        Tell(sName + " is not placed");
        return;
    }
    Tell(sName + " removed");
    StationsChanged(aWas);
}

// What the screen sets about the zone in hand, other than where things are.
void SetZone(const Request & q)
{
    const std::vector<Placed> aWas = gDraft.aPlaced;
    switch (q.eKind)
    {
    case Request::SET_MONSTERS:
        gDraft.sSpawnLike = q.sTile;
        break;
    case Request::SET_DENSITY:
        gDraft.flDensity = q.flAngle;
        break;
    case Request::SET_TITLE:
        gDraft.sTitle = q.sTile;
        break;
    case Request::SET_PIN:
        gDraft.bPin = true;
        gDraft.nPinX = (int)q.tSpot.x;
        gDraft.nPinY = (int)q.tSpot.y;
        Tell("The pin is there now");
        break;
    case Request::SET_BOSS:
        gDraftBoss = q.sTile;
        for (Placed & p : gDraft.aPlaced)
        {
            p.sActor = p.bBoss && !q.sTile.empty() ? q.sTile : p.sActor;
        }
        if (q.sTile.empty())
        {
            TakeStation(THING_BOSS);
        }
        break;
    case Request::SET_EXIT:
        for (Placed & p : gDraft.aPlaced)
        {
            p.sTo = p.nExit == q.nStation ? q.sTile : p.sTo;
        }
        StationsChanged(aWas);  // writes the draft too
        PublishZones();
        return;
    default:
        return;
    }
    WriteDraft();
    PublishZones();
}

// The services' actors, by the marker set they came from.
bool OurMarkers(SNO sno)
{
    return (uint32)sno > kLevelAreaSno && (uint32)sno < gSpareEnd;
}

// Makes the world hold the layout's scenes and the preview, and nothing else. Called again and
// again: scenes go first, and the new ones come once those are gone, as they share the grid the
// hero's paths are found on. A new game's world, made from the files written at the start, is put
// right the same way.
void Sync(SWorldID idSWorld)
{
    std::vector<const Scene *> aWant;
    for (size_t i = 0; i < Edited().aScenes.size(); i++)
    {
        if (!gPreview || !gHidden.count((uint32)i))
        {
            aWant.push_back(&Edited().aScenes[i]);
        }
    }
    if (gPreview)
    {
        aWant.push_back(&gPreviewScene);
    }
    std::vector<bool> aThere(aWant.size());
    std::vector<std::pair<SSceneID, const Scene *>> aStay;
    std::vector<SSceneID> aGo;
    SceneSpecification tSpec;
    bool bSpec = false, bWait = false;
    TDataArrayIterator<SScene> tIt;
    while (SSceneDataArrayIterate(tIt))
    {
        const SceneCommonData & tSCD = tIt.ptElement->tSCD;
        if (tSCD.idSWorld != idSWorld || tSCD.idSSceneParent != SSCENEID_INVALID)
        {
            continue;
        }
        if (tSCD.dwSceneFlags & (1 << SCENE_FLAGGED_FOR_DELETE))
        {
            bWait = true;
            continue;
        }
        tSpec = tSCD.tSceneSpec;
        bSpec = true;
        bool bKeep = false;
        for (size_t i = 0; i < aWant.size() && !bKeep; i++)
        {
            const bool bSame = (uint32)tSCD.snoScene == aWant[i]->uScene;
            if (!aThere[i] && (bSame || (!aWant[i]->bFill && D3ModHideoutSource(tSCD.snoScene) == aWant[i]->snoSource && (uint32)tSCD.snoScene >= kFirstSno && (gLit.count((uint32)tSCD.snoScene) != 0) == aWant[i]->bLit)) && fabsf(tSCD.transformWorld.wp.x - aWant[i]->x - kMargin) < 1 &&
                fabsf(tSCD.transformWorld.wp.y - aWant[i]->y - kMargin) < 1 && fabsf(tSCD.transformWorld.wp.z - aWant[i]->z) < 1)
            {
                aThere[i] = bKeep = true;
                if (!aWant[i]->bFill && tSCD.dwSceneFlags & (1 << SCENE_ACTIVATED))
                {
                    aStay.push_back({tIt.ptElement->id, aWant[i]});
                }
            }
        }
        if (!bKeep)
        {
            aGo.push_back(tIt.ptElement->id);
        }
    }
    if (!bSpec)
    {
        return;  // the world is not made yet
    }
    // The services do not leave with their scene, as most things do, and where only they changed
    // the scene stays and they are made again. Those out of sight wait in their scene's lists.
    std::set<SNO> tWanted, tPresent;
    for (const Scene * pt : aWant)
    {
        tWanted.insert((SNO)pt->uMarkers);
    }
    ActorIterator tActorIt;
    while (Actor * ptActor = ActorDataArrayIterate(tActorIt))
    {
        const SNO snoSet = ptActor->tMarkerOwner.snoMarkerSet;
        const ActorCommonData * ptACD = OurMarkers(snoSet) ? ACDTryToGet(ptActor->idACD) : NULL;
        if (!ptACD || ptACD->GetPlace().idSWorld != idSWorld)  // the hideout and the workshop may share one
        {
            continue;
        }
        tPresent.insert(snoSet);
        if (!tWanted.count(snoSet))
        {
            ActorFlagForDeletion(ptActor->id);
            bWait = true;
        }
    }
    for (const auto & kv : aStay)
    {
        SceneCommonData * ptSCD = SceneCommonDataTryToGet(kv.first);
        for (InactiveMarkerList * ptList : {ptSCD->ptMarkerScene, ptSCD->ptMarkersToBeActivated})
        {
            TInactiveMarkerList * pt = ptList ? ptList->ptInactiveMarkerList : NULL;
            for (POS pos = pt ? pt->GetHeadPosition() : NULL; pos;)
            {
                const POS posThis = pos;
                InactiveBaseMarker * ptMarker = pt->GetNext(pos);
                const SNO snoSet = ptMarker->tMarkerOwner.snoMarkerSet;
                if (!OurMarkers(snoSet))
                {
                    continue;
                }
                tPresent.insert(snoSet);
                if (!tWanted.count(snoSet))
                {
                    pt->RemoveAt(posThis);
                    InactiveMarkerFree(ptMarker);
                }
            }
        }
    }
    // The scenes inside a scene have to be asked for too.
    for (size_t i = 0; i < aGo.size(); i++)
    {
        TDataArrayIterator<SScene> tChildIt;
        while (SSceneDataArrayIterate(tChildIt))
        {
            if (tChildIt.ptElement->tSCD.idSSceneParent == aGo[i] && !(tChildIt.ptElement->tSCD.dwSceneFlags & (1 << SCENE_FLAGGED_FOR_DELETE)))
            {
                aGo.push_back(tChildIt.ptElement->id);
            }
        }
    }
    for (size_t i = aGo.size(); i-- > 0;)  // the innermost first
    {
        SSceneFlagForRemoval(aGo[i]);
        bWait = true;
    }
    if (!aGo.empty())
    {
        // The scenes are gone at the end of this update, and the clients have to hear of it first:
        // what they know is gone over only every few updates otherwise, and then it has one that
        // is no longer there.
        for (Player * pt = PlayerGetFirstAll(); pt; pt = PlayerGetNextAll(pt))
        {
            pt->bForceKnownListUpdate = TRUE;
        }
        ServerQueueClientUpdate();
    }
    if (bWait)
    {
        return;
    }
    for (const auto & kv : aStay)
    {
        if (!tPresent.count((SNO)kv.second->uMarkers))
        {
            MarkersCreateInstancesFromMarkerSetSNO(idSWorld, SceneCommonDataTryToGet(kv.first)->transformWorld, kv.first, (SNO)kv.second->uMarkers, NULL, 0, 0xffff);
        }
    }
    for (size_t i = 0; i < aWant.size(); i++)
    {
        if (aThere[i])
        {
            continue;
        }
        const Scene & t = *aWant[i];
        tSpec.dHeight = (int32)t.z;
        tSpec.pointGridLocation.x = (int32)(t.x + kMargin) / 10;
        tSpec.pointGridLocation.y = (int32)(t.y + kMargin) / 10;
        for (int k = 0; k < 4; k++)
        {
            tSpec.arSnoLevelAreas[k] = k == 0 && !t.bFill ? (SNO)(gOnDraft ? kWorkshopArea : kLevelAreaSno) : SNO_NONE;
        }
        WorldCacheSceneValues((SNO)t.uScene, tSpec.tCachedValues);
        LabelListPooled listLabels(MemoryPoolsGetDATAIDListPool());
        SSceneID id = SSceneAdd((SNO)t.uScene, tSpec, idSWorld, PRTransform(cgqIdentity, Vector3D(t.x + kMargin, t.y + kMargin, t.z)), SSCENEID_INVALID, SNO_NONE, SNO_NONE, -1, listLabels, FALSE);
        if (id == SSCENEID_INVALID)
        {
            Tell("The game has no room for another tile");
            break;
        }
        if (t.snoPiece != SNO_NONE)
        {
            WorldCacheSceneValues((SNO)t.uPiece, tSpec.tCachedValues);
            SSceneAdd((SNO)t.uPiece, tSpec, idSWorld, PRTransform(cgqIdentity, Vector3D(t.x + kMargin + t.px, t.y + kMargin + t.py, t.z + t.pz)), id, t.snoSlot, (SNO)t.uMarkers, 0, listLabels, FALSE);
        }
        SceneCommonDataActivate(id);
    }
    gDirty = false;
}
}  // namespace

// A zone's boss is added once a hero comes near its spot, once for each time the game makes the zone.
static void ZoneUpdate(ActorCommonData & tHero)
{
    static std::map<int32, ACDID> stDone;  // the worlds whose boss was added, and the boss while it lives
    static uint32 suTime;
    const uint32 uTime = GameGetServerTime();
    if (uTime < suTime)  // another game
    {
        stDone.clear();
    }
    suTime = uTime;
    const WorldPlace & tPlace = tHero.GetPlace();
    const Zone * pt = ZoneByWorld(WorldCommonGetWorldSNO(tPlace.idSWorld));
    if (!pt)
    {
        return;
    }
    const auto it = stDone.find((int32)tPlace.idSWorld);
    if (it != stDone.end())
    {
        const ActorCommonData * ptBoss = it->second == ACDID_INVALID ? NULL : ACDTryToGet(it->second);
        if (ptBoss && !ptBoss->IsAlive())
        {
            fprintf(stderr, "zone: %s: cleared\n", pt->sName.c_str());
            std::lock_guard<std::mutex> tLock(gSharedMutex);
            gCleared = pt->tLayout.sTitle;
        }
        if (!ptBoss || !ptBoss->IsAlive())
        {
            it->second = ACDID_INVALID;
        }
        return;
    }
    for (const Placed & p : pt->tLayout.aPlaced)
    {
        if (!p.bBoss || hypotf(p.x - tPlace.wp.x, p.y - tPlace.wp.y) > 90)
        {
            continue;
        }
        Vector3D wp = tPlace.wp;
        wp.x = p.x;
        wp.y = p.y;
        for (const Scene & t : pt->tLayout.aScenes)
        {
            float z;
            if (!t.bFill && Inside(t, p.x, p.y) && Height(t, p.x - t.x, p.y - t.y, z))
            {
                wp.z = t.z + z;
            }
        }
        const ACDID idBoss = D3ModCheatsSpawnBoss(tHero, p.sActor.c_str(), wp);
        stDone[(int32)tPlace.idSWorld] = idBoss;
        fprintf(stderr, "zone: %s: boss %s at %g, %g: %s\n", pt->sName.c_str(), p.sActor.c_str(), p.x, p.y, idBoss == ACDID_INVALID ? "the game would not add it" : "there");
        return;
    }
}

// Once a server update, with a hero in a game (src/mods/cheats.cpp).
void D3ModHideoutUpdate(ActorCommonData & tHero)
{
    if (!gReady)
    {
        return;
    }
    static unsigned suUpdates;
    static SWorldID sidWorld = SWORLDID_INVALID;
    const WorldPlace & tPlace = tHero.GetPlace();
    const SNO snoWorld = WorldCommonGetWorldSNO(tPlace.idSWorld);
    gOnDraft = gDraftWorld && (uint32)snoWorld == gDraftWorld;
    const bool bHere = snoWorld == (SNO)kWorldSno || gOnDraft;
    const float x = tPlace.wp.x - kMargin, y = tPlace.wp.y - kMargin;
    gHere = snoWorld == (SNO)kWorldSno;
    ZoneUpdate(tHero);
    std::vector<Request> aRequests;
    bool bRead;
    {
        std::lock_guard<std::mutex> tLock(gSharedMutex);
        gStatus.bHere = bHere;
        gStatus.x = x;
        gStatus.y = y;
        gStatus.z = tPlace.wp.z;
        aRequests.swap(gRequests);
        bRead = gOpened && !gCatalogue.load();
    }
    if (!bHere)
    {
        ClearPreview();
        sidWorld = SWORLDID_INVALID;
        return;
    }
    if (bRead)
    {
        ReadCatalogue();
        ReadAreas();
        PublishLayout();
        PublishZones();
    }
    if (sidWorld != tPlace.idSWorld && gCatalogue.load())  // from the one place to the other
    {
        ClearPreview();
        PublishLayout();
        PublishZones();
    }
    for (size_t i = 0; i < aRequests.size(); i++)
    {
        const Request & q = aRequests[i];
        switch (q.eKind)
        {
        case Request::PREVIEW:
        case Request::KEEP:
            if (q.eKind == Request::PREVIEW && i + 1 < aRequests.size())
            {
                break;  // there is a newer one
            }
            ClearPreview();
            if (MakePreview(q, x, y) && q.eKind == Request::KEEP)
            {
                KeepPreview();
            }
            break;
        case Request::REMOVE:
            ClearPreview();
            RemoveAt(q.tSpot.x, q.tSpot.y, x, y);
            break;
        case Request::PLACE_STATION:
            ClearPreview();
            if (SetStation(q.nStation, q.tSpot.x, q.tSpot.y, q.flAngle) && hypotf(q.tSpot.x - x, q.tSpot.y - y) > 60)
            {
                // The game only shows what is near the hero: along they come.
                WorldPlace tWant = tPlace, tFree;
                const float flTurn = q.flAngle * 3.14159265f / 180;
                tWant.wp.x = q.tSpot.x + kMargin + 25 * cosf(flTurn);
                tWant.wp.y = q.tSpot.y + kMargin + 25 * sinf(flTurn);
                if (SPlayerFindGoodSpawnLocation(tWant, tFree, 40.0f))
                {
                    Target tTarget;
                    tTarget.InitializeFromPlace(tFree);
                    ACDWarpToTarget(tHero, tTarget, (PlayerWarpReason)10, 0.0f, FALSE);
                }
            }
            break;
        case Request::REMOVE_STATION:
            ClearPreview();
            DropStation(q.nStation);
            break;
        case Request::NEW_ZONE:
        case Request::EDIT_ZONE:
            ClearPreview();
            PublishPreview();
            if (gCatalogue.load())
            {
                q.eKind == Request::NEW_ZONE ? NewZone(q.nStation, q.nValue, (int)q.flAngle, tHero.id) : EditZone(q.sTile, tHero.id);
            }
            return;  // the hero is on the way
        case Request::GO_ZONE:
            ClearPreview();
            PublishPreview();
            D3ModZoneGo(tHero.id, q.sTile.c_str());
            return;
        case Request::FINISH:
            ClearPreview();
            PublishPreview();
            if (gOnDraft)
            {
                FinishZone(q.nStation != 0, tHero.id);
            }
            return;
        case Request::SET_MONSTERS:
        case Request::SET_DENSITY:
        case Request::SET_BOSS:
        case Request::SET_TITLE:
        case Request::SET_PIN:
        case Request::SET_EXIT:
            if (gOnDraft)
            {
                SetZone(q);
            }
            break;
        default:
            ClearPreview();
            break;
        }
        PublishPreview();
    }
    if (sidWorld != tPlace.idSWorld)
    {
        sidWorld = tPlace.idSWorld;
        gDirty = true;
    }
    if (gDirty && ++suUpdates % 2 == 0)
    {
        Sync(tPlace.idSWorld);
    }
}

// The hideout's world has room on every side for the builder: its corner and size are these,
// whatever its scenes (X/Common/DRLGWorld.cpp).
void D3ModHideoutOrigin(SNO snoWorld, int32 & x, int32 & y)
{
    if ((uint32)snoWorld == kWorldSno || IsWorkshop(snoWorld))
    {
        x = y = -(int32)kMargin;
    }
}

void D3ModHideoutSize(SNO snoWorld, int32 & x, int32 & y)
{
    if ((uint32)snoWorld == kWorldSno || IsWorkshop(snoWorld))
    {
        x = y = (int32)kWorldSize;
    }
}

// What to take off a world position for the layout's, for the cheats "where" and "at".
float D3ModHideoutMargin(SWorldID idSWorld)
{
    const SNO snoWorld = WorldCommonGetWorldSNO(idSWorld);
    return snoWorld == (SNO)kWorldSno || IsWorkshop(snoWorld) ? kMargin : 0.0f;
}

namespace D3Hideout
{
void GetStatus(Status & tStatus)
{
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    if (tStatus.uLayout != gStatus.uLayout || tStatus.uMessage != gStatus.uMessage)
    {
        tStatus = gStatus;
        return;
    }
    tStatus.bHere = gStatus.bHere;
    tStatus.x = gStatus.x;
    tStatus.y = gStatus.y;
    tStatus.z = gStatus.z;
    tStatus.bPreview = gStatus.bPreview;
    tStatus.tPreview = gStatus.tPreview;
    tStatus.aPreviewJoins = gStatus.aPreviewJoins;
}

bool AskedToOpen()
{
    return gAskedToOpen.exchange(false);
}

bool Ground(float x, float y, float & z)
{
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    for (const Scene & t : gGround)
    {
        if (Inside(t, x, y) && Height(t, x - t.x, y - t.y, z))
        {
            z += t.z;
            return true;
        }
    }
    return false;
}

const std::vector<Tileset> * Catalogue()
{
    return gCatalogue.load();
}

void Open()
{
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gOpened = true;
}

static void sAsk(Request::Kind eKind, const std::string & sTile, bool bFill, const Spot & tSpot)
{
    Request q;
    q.eKind = eKind;
    q.sTile = sTile;
    q.bFill = bFill;
    q.tSpot = tSpot;
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gRequests.push_back(q);
}

void Preview(const std::string & sTile, bool bFill, const Spot & tSpot)
{
    sAsk(Request::PREVIEW, sTile, bFill, tSpot);
}

void Keep(const std::string & sTile, bool bFill, const Spot & tSpot)
{
    sAsk(Request::KEEP, sTile, bFill, tSpot);
}

void Remove(float x, float y)
{
    Spot tSpot;
    tSpot.x = x;
    tSpot.y = y;
    sAsk(Request::REMOVE, "", false, tSpot);
}

void Clear()
{
    sAsk(Request::CLEAR, "", false, Spot());
}

static void sAskStation(Request::Kind eKind, int nStation, float x, float y, float flAngle)
{
    Request q;
    q.eKind = eKind;
    q.nStation = nStation;
    q.tSpot.x = x;
    q.tSpot.y = y;
    q.flAngle = flAngle;
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gRequests.push_back(q);  // SetStation and DropStation look at the number
}

void PlaceStation(int nStation, float x, float y, float flAngle)
{
    sAskStation(Request::PLACE_STATION, nStation, x, y, flAngle);
}

void RemoveStation(int nStation)
{
    sAskStation(Request::REMOVE_STATION, nStation, 0, 0, 0);
}

// ---- Zones ----

const std::vector<Area> * Areas()
{
    return gAreas.load();
}

const std::vector<Boss> & Bosses()
{
    static const std::vector<Boss> saBosses = {
        {"X1_LR_Boss_Angel_Corrupt_A", "Corrupted angel"},
        {"X1_LR_Boss_RatKing_A", "Rat king"},
        {"X1_LR_Boss_MistressofPain", "Spider mistress"},
        {"X1_LR_Boss_TerrorDemon_A", "Terror demon"},
        {"X1_LR_Boss_DeathMaiden", "Death maiden"},
        {"X1_LR_Boss_Dark_Angel", "Dark angel"},
        {"X1_LR_Boss_SandMonster", "Sand dweller"},
        {"X1_LR_Boss_morluSpellcaster_Ice", "Ice Morlu"},
        {"X1_LR_Boss_morluSpellcaster_Fire", "Fire Morlu"},
        {"X1_LR_Boss_SkeletonSummoner_C", "Skeleton summoner"},
        {"X1_LR_Boss_Snakeman_Melee_Belial", "Serpent of Belial"},
        {"X1_LR_Boss_Succubus_A", "Succubus"},
        {"X1_LR_Boss_creepMob_A", "Creeping mob"},
        {"X1_LR_Boss_demonFlyerMega", "Great winged demon"},
        {"X1_LR_Boss_sniperAngel", "Exarch"},
        {"X1_LR_Boss_westmarchBrute", "Westmarch brute"},
        {"X1_LR_Boss_BigRed_Izual", "Frozen hulk"},
        {"x1_LR_Boss_SkeletonKing", "Skeleton King"},
        {"x1_LR_Boss_Butcher", "Butcher"},
        {"X1_LR_Boss_ZoltunKulle", "Zoltun Kulle"},
        {"x1_LR_Boss_Despair", "Rakanoth"},
    };
    return saBosses;
}

// Whether it has a dead end for each side, which the open country's do not.
bool CanBeRandom(const Tileset & tSet)
{
    int nEnds = 0;
    for (const Tile & t : tSet.aTiles)
    {
        nEnds |= ForRandom(t) && __builtin_popcount(t.nMask) == 1 ? t.nMask : 0;
    }
    return nEnds == (EXIT_N | EXIT_S | EXIT_E | EXIT_W);
}

std::string TakeCleared()
{
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    std::string s;
    s.swap(gCleared);
    return s;
}

unsigned ZonesChanged()
{
    return gZonesChanged.load();
}

static void sAskZone(Request::Kind eKind, const std::string & sWhat, int n = 0, int nValue = 0, float fl = 0)
{
    Request q;
    q.eKind = eKind;
    q.sTile = sWhat;
    q.nStation = n;
    q.nValue = nValue;
    q.flAngle = fl;
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gRequests.push_back(q);
}

void NewZone(int nAct, int nTileset, int nTiles) { sAskZone(Request::NEW_ZONE, "", nAct, nTileset, (float)nTiles); }
void EditZone(const std::string & sName) { sAskZone(Request::EDIT_ZONE, sName); }
void GoZone(const std::string & sName) { sAskZone(Request::GO_ZONE, sName); }
void SetMonsters(const std::string & sArea) { sAskZone(Request::SET_MONSTERS, sArea); }
void SetDensity(float flDensity) { sAskZone(Request::SET_DENSITY, "", 0, 0, flDensity); }
void SetBoss(const std::string & sActor) { sAskZone(Request::SET_BOSS, sActor); }
void SetTitle(const std::string & sTitle) { sAskZone(Request::SET_TITLE, sTitle); }
void SetExit(int nExit, const std::string & sTo) { sAskZone(Request::SET_EXIT, sTo, nExit); }
void Finish(bool bGo) { sAskZone(Request::FINISH, "", bGo); }

void SetPin(int x, int y)
{
    Request q;
    q.eKind = Request::SET_PIN;
    q.tSpot.x = (float)x;
    q.tSpot.y = (float)y;
    std::lock_guard<std::mutex> tLock(gSharedMutex);
    gRequests.push_back(q);
}
}  // namespace D3Hideout
