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
//     scene <name> <x> <y> [fill]           a scene's corner; fill: scenery only
//     start <x> <y> <angle>                 where heroes arrive
//     place <actor> <x> <y> <angle> [scale [z]]
//
// Angles are in degrees, 0 facing down the minimap (+x) and 90 to its right (+y). Heights come
// from the scene's walkable ground. A name the player's game lacks is skipped and reported.
//
// Ways in: the Mods menu's "Go to your hideout", the Cheats mod's "hideout" command, and
// D3_LOAD_WORLD=D3Mod_Hideout for tests.
#include "X/Common/Definitions/Definitions.h"
#include "X/Common/Definitions/GlobalDefinition.h"
#include "X/Common/GlobalSNO.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Server/LuaScript/ScriptUtil.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <fstream>
#include <map>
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

namespace
{
const char * const kWorld = "D3Mod_Hideout";
const char * const kLevelArea = "A1_D3Mod_Hideout";  // LevelAreaGetAct reads the act off the name
const uint32 kFirstSno = 930000;                     // above every number the game uses
const uint32 kTownStart = 172;                       // the number of every town's return start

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

# The landing: arrival, stash, armory, rifts.
start 412 292 180
place Waypoint 428 280 0
place hearthPortal 440 258 0
place Player_Shared_Stash 396 244 90
place EquipmentManagerTest 396 318 -90
place x1_OpenWorld_LootRunObelisk_B 462 290 180
place X1_LR_Nephalem 455 312 200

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
    float x = 0, y = 0;
    bool bFill = false;
    SNO snoSource = SNO_NONE;
    uint32 uScene = 0;       // the copy's number, or the source's for a fill
    uint32 uMarkers = 0;     // our marker set's
    float w = 0, h = 0;      // along x and y
    struct Cell
    {
        float x0, y0, z0, x1, y1, z1;
    };
    std::vector<Cell> aCells;
};

struct Placed
{
    std::string sActor;
    float x = 0, y = 0, flAngle = 0, flScale = 0, z = 0;
    bool bHasZ = false;
    bool bStart = false;
};

struct Layout
{
    std::string sWorld, sTitle;
    std::vector<Scene> aScenes;
    std::vector<Placed> aPlaced;
};

typedef std::vector<uint8> Bytes;

const uint32 kHeader = 0x10;  // the file header; offsets in a file count from its end

std::map<uint64, std::string> gFiles;      // (group, number) -> path in the d3hideout mount
std::map<uint32, SNO> gSource;             // one of our numbers -> the game's file it was made from
Layout gLayout;
bool gMine;                                // it is the player's own layout.txt
bool gReady;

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
        else if (sWord == "scene")
        {
            Scene t;
            std::string sFill;
            bOk = !!(s >> t.sName >> t.x >> t.y);
            s >> sFill;
            t.bFill = sFill == "fill";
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
    gFiles[((uint64)(uint32)snoGroup << 32) | uSno] = "d3hideout:/" + sFile;
    return true;
}

// Marker (X/Common/Marker/Marker.h): 0x58 bytes.
enum
{
    MARKER = 0x58,
    M_HASH = 0x0,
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
Bytes BuildMarkerSet(uint32 uSno, const std::vector<MarkerData> & aMarkers, const Scene & tScene)
{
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
        Put<int32>(b, o + M_SNONAME, ACTOR_SNO);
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

Bytes CopyScene(const Scene & tScene)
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
        Put<float>(c, 0x20, 0.0f);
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
        aMine.insert(aMine.end(), c.begin(), c.end());
    }
    Put<uint32>(b, 0, uSno);
    Put<uint64>(b, 0x20, 0);      // serMarkerSets: none of the template's
    PutArray(b, 0x10, aServer);
    uint32 uServer = Get<uint32>(b, 0x10);
    Put<uint64>(b, uServer + 0x0, 0);    // serDRLGParams
    Put<uint32>(b, uServer + 0x20, 0);   // tLabelRuleSet
    Put<uint64>(b, uServer + 0x30, 0);   // its array, when there is one
    Put<uint32>(b, uServer + 0x38, 0);
    for (uint32 o = 0x40; o < 0x58; o += 4)  // tSceneClusterSet
    {
        Put<uint32>(b, uServer + o, 0);
    }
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
            std::string sName = "D3Mod_Hideout_" + std::to_string(t.uScene - kFirstSno);
            SNOFileAddEntry(SNOTOC::TT_CORE, SCENE_SNO, t.uScene, sName.c_str());
            SNOFileAddEntry(SNOTOC::TT_CORE, MARKERSET_SNO, t.uMarkers, sName.c_str());
        }
    }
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
        i++;
    }

    std::map<const Scene *, std::vector<MarkerData>> tMarkers;
    uint32 uHash = 0x48440000;
    int nPlaced = 0;
    for (const Placed & p : tLayout.aPlaced)
    {
        SNO snoActor = SNOFileLookupGUID(ACTOR_SNO, p.sActor.c_str());
        Scene * ptScene = SceneAt(tLayout, p.x, p.y);
        if (snoActor == SNO_NONE || !ptScene)
        {
            fprintf(stderr, "hideout: %s: %s\n", p.sActor.c_str(), ptScene ? "no such actor in this game's data" : "outside the layout's scenes");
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
        t.snoActor = snoActor;
        t.uHash = uHash++;
        t.x = p.x - ptScene->x;
        t.y = p.y - ptScene->y;
        t.z = p.z;
        t.flAngle = p.flAngle;
        if (!p.bHasZ && !Height(*ptScene, t.x, t.y, t.z))
        {
            fprintf(stderr, "hideout: %s at %g, %g is not on walkable ground\n", p.sActor.c_str(), p.x, p.y);
        }
        std::vector<MarkerData> & aOut = tMarkers[ptScene];
        if (p.bStart)
        {
            // The same spot under each number a hero may arrive by: a town's (the mod's own warp,
            // and a rift's way back), and 0, which a game started in this world uses.
            for (uint32 uStart : {kTownStart, 0u})
            {
                MarkerData s = t;
                s.uHash = uHash++;
                s.aTags.push_back({7, 0x80a04, uStart});  // PORTAL_DEST_ENTRANCE_NUMBER
                aOut.push_back(s);
            }
            nPlaced++;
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
                    c.uHash = uHash++;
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
        nPlaced++;
    }

    Bytes aWorld = BuildWorld(tLayout, uWorld, uLevelArea);
    Bytes aLevelArea = BuildLevelArea(uLevelArea);
    if (aWorld.empty() || aLevelArea.empty())
    {
        fprintf(stderr, "hideout: not made\n");
        return;
    }
    gSource[uWorld] = SNOFileLookupGUID(WORLD_SNO, tLayout.sWorld.c_str());
    gSource[uLevelArea] = SNOFileLookupGUID(LEVELAREA_SNO, "X1_Westm_Hub");
    bool bOk = Save(LEVELAREA_SNO, uLevelArea, aLevelArea);
    for (const Scene & t : tLayout.aScenes)
    {
        if (t.bFill)
        {
            continue;
        }
        gSource[t.uScene] = t.snoSource;
        bOk = bOk && Save(MARKERSET_SNO, t.uMarkers, BuildMarkerSet(t.uMarkers, tMarkers[&t], t));
        bOk = bOk && Save(SCENE_SNO, t.uScene, CopyScene(t));
    }
    bOk = bOk && Save(WORLD_SNO, uWorld, aWorld);
    gReady = bOk;
    gTown.clear();
    fprintf(stderr, "hideout: %s, %zu scenes, %d things placed (layout: %s)\n", bOk ? "ready" : "not made", tLayout.aScenes.size(), nPlaced, gMine ? "layout.txt" : "the default");
}
}  // namespace

// Once the game's file list is read (src/mods/loose_files.cpp).
void D3ModHideoutRegister()
{
    if (d3_mod_start_on("hideout") && gLayout.aScenes.empty())
    {
        Register();
    }
}

// Once the game has started, before its menus (src/mods/dev.cpp). While the file list is read
// the game still opens some files in an older form (a PS4 game's, from before its update).
void D3ModHideoutBuild()
{
    if (d3_mod_start_on("hideout") && !gReady)
    {
        Build();
    }
}

// The path of one of the hideout's files, or NULL.
const char * D3ModHideoutFile(int32 snoGroup, uint32 uGuid)
{
    if (!gReady)
    {
        return NULL;
    }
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
    auto it = gSource.find((uint32)sno);
    return it == gSource.end() ? sno : it->second;
}

// The hideout's waypoint is on no map, and such a one opens nothing: it counts as the first,
// the town's.
int32 D3ModHideoutWaypoint(SNO snoLevelArea, int32 nWaypoint)
{
    return nWaypoint == -1 && (uint32)snoLevelArea == kLevelAreaSno && gReady ? 0 : nWaypoint;
}

// The area's name.
const char * D3ModHideoutString(SNO snoStringList, const char * szLabel)
{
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

// Sends a hero, and the others on this machine, to the hideout. False when it was not made.
bool D3ModHideoutGo(ACDID idACDPlayer)
{
    if (!gReady)
    {
        return false;
    }
    PlayerWarpToWorld(idACDPlayer, kWorld, StartingLocationGUIDToName(kTownStart), 0.0f, (PlayerWarpReason)10);
    return true;
}
