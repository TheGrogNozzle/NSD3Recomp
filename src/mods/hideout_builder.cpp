// The hideout's builder (a trial): a screen of the mod's own for putting the game's dungeon tiles
// together inside the Player hideout (src/mods/hideout.cpp). The Mods menu's Cheats page opens it.
//
// The list on the left is the game's own tiles, by act, tileset, shape and then each tile; north
// is up on the icons and in the view, which looks down on the hideout from the south. The
// highlighted tile is shown in the world at the cursor's cell until the list moves on, the
// cursor does, or it is kept.
//
//   pad, d-pad or left stick   the list (left and right: back and open)
//        right stick           the cursor, from cell to cell
//        A                     open; on a tile, keep it there
//        B                     back, and out of the builder at the top
//        X                     remove the tile at the cursor
//        Y                     show only tiles whose openings meet the ones beside them, or all
//        L, R                  zoom
//   mouse                      a click on a row opens or keeps, one on the ground moves the
//                              cursor, the wheel scrolls the list, the right button goes back
//
// "Stations" at the top of the list is the town's services. A picked one is put down with a cursor
// of its own: either stick moves it, d-pad left and right turn it (the mouse: a click and the
// wheel), A puts the station there and X takes it away.
//
// Zones (the Mods menu's "Zone builder") are made with the same screen. Its first page lists the
// player's zones; a new one starts with an act and one tile of a tileset, in a world of its own with
// no monsters (src/mods/hideout.cpp's workshop). There the first page has the zone's own rows above the
// tiles: its things (where heroes arrive, waypoint, boss, ways out), whose monsters and how many, its
// name, its place on the act's map, and Finish. In the list of things Y says which boss it is or where
// a way out leads.
//
// Where two tiles meet, a green line on the ground is a way through and an orange one is a floor
// that ends at the other tile's wall.
//
// Tiles are not turned: a corner to the north-west is another tile than one to the south-east,
// and both are in the list. Drawn by the game's debug drawing, each frame, over the game's HUD
// (which is hidden meanwhile); D3ModHideoutBuilderUpdate is called once per input update and
// D3ModHideoutBuilderDraw once per frame, both on the thread that runs the UI.
#include "hideout_builder.h"

#include "X/Client/CGame.h"
#include "X/Client/CPlayer.h"
#include "X/Client/Camera/Camera.h"
#include "X/Client/Camera/CameraManager.h"
#include "X/Client/Font/Font.h"
#include "X/Client/Font/FormattedText.h"
#include "X/Client/Gfx/GfxCommon.h"
#include "X/Client/Gfx/GfxPrimitives.h"
#include "X/Client/Lights.h"
#include "X/Common/Game.h"
#include "X/Common/GlobalSNO.h"
#include "X/Sigma/Math/Ray.h"
#include "X/Sigma/Math/Transform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

LightID LightAdd(const uint32 dwFlags, const SNO sno, const PRTransform & transform, const int32 nPriorityBoost, const RenderContext eContext);  // X/Client/Lights.cpp
void ConvertUICToPixels(const Rect2D & rectUIC, Rect2D & rectPixels);      // X/Client/UserInterface/UIUtils.cpp
void ConvertPixelsToUIC(const Vector2D & vecPixels, Vector2D & vecUIC);    // X/Client/UserInterface/UIUtils.cpp
void CinematographyFixedView(RActorID idTargetRActor);                     // X/Client/Camera/Cinematography.cpp
void CinematographyResetCameras();                                         // X/Client/Camera/Cinematography.cpp
void CinematographyStaticView(const CameraState & cms);                    // X/Client/Camera/Cinematography.cpp
void CinematographyCutTo(const PRTransform & transform);                   // X/Client/Camera/Cinematography.cpp
void AppRenderLayerHide(int32 nFlag, BOOL bValue);                         // X/Common/Game.cpp
void AppDrawFlagSet(int32 nFlag, BOOL bValue);                             // X/Common/Game.cpp
void D3ModCheatsQueue(const char * szLine);                                // src/mods/cheats.cpp
void ActCacheWaypoints(const Act eAct);                                    // X/Common/Act.cpp
namespace UIFloatingMessage
{
void Show(LPCSTR uszMessage, uint32 dwDuration);  // X/Client/UserInterface/Interface/UIGame.cpp
}

extern "C" {
// src/host/window.h
struct d3_pad_state {
    unsigned long long buttons;
    int leftX, leftY, rightX, rightY;
    int connected;
};
enum { D3_PAD_A = 0, D3_PAD_B, D3_PAD_X, D3_PAD_Y, D3_PAD_L = 6, D3_PAD_R, D3_PAD_ZL, D3_PAD_ZR, D3_PAD_PLUS, D3_PAD_MINUS,
       D3_PAD_LEFT, D3_PAD_UP, D3_PAD_RIGHT, D3_PAD_DOWN };
enum { D3_MOUSE_MOVE, D3_MOUSE_DOWN, D3_MOUSE_UP, D3_MOUSE_WHEEL };
enum { D3_MOUSE_LEFT, D3_MOUSE_MIDDLE, D3_MOUSE_RIGHT };
void d3_input_capture(int on);
void d3_input_read_raw(struct d3_pad_state * out);
}

namespace
{
using namespace D3Hideout;

enum { NO_FOG = 17 };     // X/Common/Game.h's draw flags
const int kUILayer = 10;  // RENDERLAYER_UI

enum Shape
{
    SHAPE_DEADEND,
    SHAPE_CORRIDOR,
    SHAPE_CORNER,
    SHAPE_T,
    SHAPE_CROSS,
    SHAPE_ROOM,
    SHAPE_SCENERY,
    SHAPES
};
const char * const kShapes[SHAPES] = {"Dead ends", "Corridors", "Corners", "T-junctions", "Crossings", "Rooms and set pieces", "Scenery, no way in"};
const int kShapeIcon[SHAPES] = {EXIT_S, EXIT_N | EXIT_S, EXIT_S | EXIT_E, EXIT_N | EXIT_S | EXIT_E, 15, -1, 0};
enum Level
{
    LEVEL_ACT,
    LEVEL_TILESET,
    LEVEL_SHAPE,
    LEVEL_TILE,
    LEVEL_STATIONS,  // the list of them
    LEVEL_PLACING,   // the same list, with the cursor for the picked one
    LEVEL_ZONES,     // the player's zones, and a new one
    LEVEL_ZONE,      // one of them: go there or change it
    LEVEL_NEW_ACT,
    LEVEL_NEW_SET,
    LEVEL_NEW_SIZE,
    LEVEL_AREA_ACT,  // the zone in hand: whose monsters, by act
    LEVEL_AREA,
    LEVEL_DENSITY,
    LEVEL_BOSS,
    LEVEL_EXIT,      // where a way out leads
    LEVEL_NAME,
    LEVEL_PIN,
    LEVEL_FINISH,
    LEVELS
};
// Rows of the first page that are no act.
enum
{
    ROW_STATIONS = 100,
    ROW_AREA,
    ROW_DENSITY,
    ROW_NAME,
    ROW_PIN,
    ROW_FINISH
};
const float kDensities[] = {0, 0.25f, 0.5f, 1, 1.5f, 2, 3, 5};
const char * const kDensityNames[] = {"Hardly any", "Very few", "Few", "As usual", "More", "Many", "Very many", "A horde"};
const char * const kActs[] = {"", "Act I", "Act II", "Act III", "Act IV", "Act V", "Later additions"};          // whose tiles
const char * const kMapActs[] = {"", "Act I", "Act II", "Act III", "Act IV", "Act V", "Act VI"};  // whose map

struct Row
{
    std::string sText, sNote;
    bool bIcon = false, bMisfit = false;
    int nIcon = 0;
    int nValue = 0;  // the act, the tileset's index, the shape or the tile's index
};

struct Cell
{
    float x = 0, y = 0, w = 200, h = 200;
    bool bPiece = false;
};

struct Builder
{
    bool bWanted = false;  // the menu asked; it opens once the hero is in the hideout
    bool bZones = false;       // at the list of zones
    bool bWantZone = false;    // or once the hero is in a zone's workshop
    bool bWasZone = false;
    std::vector<std::string> aNames;  // to choose from
    float flPinX = 600, flPinY = 500;
    unsigned uZonesSeen = 0;
    bool bOn = false;
    bool bLetGo = false;   // closed, with a button still down that the game should not see
    double flAsked = 0;
    Status tStatus;
    unsigned uLayoutSeen = 0, uMessageSeen = 0;
    double flMessage = 0;
    // the list
    int nLevel = 0;            // LEVEL_*
    int anPick[LEVELS] = {};   // the rows picked at each level
    int anValue[LEVELS] = {};  // and what they stand for
    std::vector<Row> aRows;
    int nTop = 0;
    bool bRowsOld = true;
    bool bFitsOnly = true;
    bool bNoneFits = false;
    // the cursor
    Cell tCell;
    Spot tSpot;
    int nMust = 0, nMustNot = 0;  // the openings a tile here should have, and should not
    double flPreviewAt = 0;       // when to ask for the highlighted tile, 0 for not
    // the view
    float flX = 0, flY = 0, flZ = 0, flDist = 640;
    // the stations' cursor
    float flStationX = 0, flStationY = 0, flStationZ = 0, flTurn = 0, flNear = 260;
    bool bFloor = false;
    float flEye = 640;  // how far off the camera is, on its way to flDist or flNear
    CameraState cms;
    LightID aidLights[2] = {(LightID)-1, (LightID)-1};
    // the controller
    unsigned long long uLast = ~0ull;
    int nHeld = 0, nHeldCursor = 0;
    double flRepeat = 0, flRepeatCursor = 0, flLastUpdate = 0;
    // the panel, in UIC, for the mouse
    Rect2D rectPanel, rectList;
    float flRow = 1;
    int nShown = 1;
};
Builder st;

double Now()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

bool OnTiles() { return st.nLevel <= LEVEL_TILE; }
bool OnStations() { return st.nLevel == LEVEL_STATIONS || st.nLevel == LEVEL_PLACING; }
bool OnZone() { return st.tStatus.tZone.bOn; }

const char * DensityName(float fl)
{
    int nBest = 0;
    for (int i = 0; i < (int)(sizeof kDensities / sizeof kDensities[0]); i++)
    {
        nBest = fabsf(kDensities[i] - fl) < fabsf(kDensities[nBest] - fl) ? i : nBest;
    }
    return kDensityNames[nBest];
}

// Names for a zone, as a controller cannot type one. Its file's title line takes any.
void MakeNames()
{
    static std::mt19937 s((unsigned)time(NULL));
    static const char * const saFirst[] = {"Forsaken", "Sunken", "Howling", "Ashen", "Silent", "Weeping", "Gilded", "Shattered", "Crimson", "Hollow", "Drowned", "Forgotten", "Burning", "Frozen", "Withered", "Nameless"};
    static const char * const saSecond[] = {"Halls", "Depths", "Passage", "Vault", "Crypt", "Reach", "Labyrinth", "Sanctum", "Warren", "Descent", "Cloister", "Wastes", "Hollows", "Pits", "Causeway", "Refuge"};
    st.aNames.clear();
    while (st.aNames.size() < 12)
    {
        const std::string sName = std::string("The ") + saFirst[s() % 16] + " " + saSecond[s() % 16];
        if (std::find(st.aNames.begin(), st.aNames.end(), sName) == st.aNames.end())
        {
            st.aNames.push_back(sName);
        }
    }
}

int Opposite(int nDir)
{
    return nDir == EXIT_N ? EXIT_S : nDir == EXIT_S ? EXIT_N : nDir == EXIT_E ? EXIT_W : EXIT_E;
}

// The middle of a rectangle's edge, <flOut> further out.
template <class R> void Edge(const R & r, int nDir, float flOut, float & x, float & y)
{
    x = nDir == EXIT_N ? r.x - flOut : nDir == EXIT_S ? r.x + r.w + flOut : r.x + r.w / 2;
    y = nDir == EXIT_W ? r.y - flOut : nDir == EXIT_E ? r.y + r.h + flOut : r.y + r.h / 2;
}

const Piece * PieceAt(float x, float y)
{
    for (const Piece & p : st.tStatus.aPieces)
    {
        if (!p.bFill && x >= p.x && y >= p.y && x < p.x + p.w && y < p.y + p.h)
        {
            return &p;
        }
    }
    return NULL;
}

int ShapeOf(int nMask)
{
    switch (nMask)
    {
    case -1: return SHAPE_ROOM;
    case 0: return SHAPE_SCENERY;
    case EXIT_N: case EXIT_S: case EXIT_E: case EXIT_W: return SHAPE_DEADEND;
    case EXIT_N | EXIT_S: case EXIT_E | EXIT_W: return SHAPE_CORRIDOR;
    case 15: return SHAPE_CROSS;
    default: return __builtin_popcount(nMask) == 2 ? SHAPE_CORNER : SHAPE_T;
    }
}

bool Fits(int nMask)
{
    return nMask <= 0 || ((nMask & st.nMust) == st.nMust && !(nMask & st.nMustNot));
}

// What lies on the cursor's four sides, and the edge a tile there is put against.
void LookAround(int nFrom)
{
    st.nMust = st.nMustNot = 0;
    Spot & s = st.tSpot;
    s.nDir = -1;
    s.cx = s.x = st.tCell.x + st.tCell.w / 2;
    s.cy = s.y = st.tCell.y + st.tCell.h / 2;
    int nBest = 0;
    for (int nDir : {EXIT_N, EXIT_S, EXIT_E, EXIT_W})
    {
        float x, y;
        Edge(st.tCell, nDir, 5, x, y);
        const Piece * pt = PieceAt(x, y);
        if (!pt)
        {
            continue;
        }
        const int nBack = Opposite(nDir);
        const bool bOpen = pt->nMask > 0 && (pt->nMask & nBack);
        if (bOpen)
        {
            st.nMust |= nDir;
        }
        else if (pt->nMask > 0)
        {
            st.nMustNot |= nDir;
        }
        const int nScore = (bOpen ? 4 : 1) + (nDir == nFrom ? 1 : 0);
        if (nScore > nBest)
        {
            nBest = nScore;
            s.nDir = nBack;
            Edge(*pt, nBack, 0, s.x, s.y);
        }
    }
    st.bRowsOld = true;
}

void SetCell(const Piece & p)
{
    st.tCell.x = p.x;
    st.tCell.y = p.y;
    st.tCell.w = p.w;
    st.tCell.h = p.h;
    st.tCell.bPiece = true;
}

// The empty cell on one side of a rectangle, of the rectangle's own size.
template <class R> Cell Beside(const R & r, int nDir)
{
    Cell c;
    c.w = r.w;
    c.h = r.h;
    float x, y;
    Edge(r, nDir, 0, x, y);
    c.x = nDir == EXIT_N ? x - c.w : nDir == EXIT_S ? x : x - c.w / 2;
    c.y = nDir == EXIT_W ? y - c.h : nDir == EXIT_E ? y : y - c.h / 2;
    return c;
}

const Tile * PickedTile()
{
    const std::vector<Tileset> * pa = Catalogue();
    if (!pa || st.nLevel != 3 || st.anPick[3] < 0 || st.anPick[3] >= (int)st.aRows.size())
    {
        return NULL;
    }
    return &(*pa)[st.anValue[1]].aTiles[st.aRows[st.anPick[3]].nValue];
}

void NoPreview()
{
    st.flPreviewAt = 0;
    Clear();
}

void CursorMoved(int nFrom)
{
    LookAround(nFrom);
    NoPreview();
    // The tile in hand comes along, but not over what is already there.
    if (st.nLevel == 3 && !st.tCell.bPiece)
    {
        st.flPreviewAt = Now() + 0.35;
    }
}

void MoveCursor(int nDir)
{
    float x, y;
    Edge(st.tCell, nDir, 5, x, y);
    if (const Piece * pt = PieceAt(x, y))
    {
        SetCell(*pt);
    }
    else
    {
        Cell c = Beside(st.tCell, nDir);
        if (c.x < -kMargin || c.y < -kMargin || c.x + c.w > kWorldSize - kMargin || c.y + c.h > kWorldSize - kMargin)
        {
            return;
        }
        st.tCell = c;
    }
    CursorMoved(Opposite(nDir));
}

void MakeRows()
{
    const std::vector<Tileset> * pa = Catalogue();
    if (!pa)
    {
        st.aRows.clear();
        return;  // try again at the next update
    }
    int & nPick = st.anPick[st.nLevel];
    const int nWas = nPick >= 0 && nPick < (int)st.aRows.size() ? st.aRows[nPick].nValue : -1;
    st.bRowsOld = false;
    st.bNoneFits = false;
    st.aRows.clear();
    char sz[96];
    auto Add = [](const std::string & sText, const std::string & sNote, int nValue) {
        Row r;
        r.sText = sText;
        r.sNote = sNote;
        r.nValue = nValue;
        st.aRows.push_back(r);
    };
    const ZoneInfo & tZone = st.tStatus.tZone;
    const std::vector<Area> * paAreas = Areas();
    if (OnStations())
    {
        for (size_t i = 0; i < st.tStatus.aStations.size(); i++)
        {
            const Station & t = st.tStatus.aStations[i];
            Add(t.szName, !t.bPlaced ? "not placed" : t.sNote.empty() ? "placed" : t.sNote, (int)i);
        }
    }
    else if (st.nLevel == LEVEL_ZONES)
    {
        Add("New zone", "", -1);
        for (size_t i = 0; i < st.tStatus.aZones.size(); i++)
        {
            const ZoneEntry & t = st.tStatus.aZones[i];
            Add(t.sTitle, std::string(t.nAct >= 1 && t.nAct <= 6 ? kMapActs[t.nAct] : "") + (t.bDraft ? ", not finished" : t.bReady ? "" : ", cannot be made"), (int)i);
        }
    }
    else if (st.nLevel == LEVEL_ZONE)
    {
        const int n = st.anValue[LEVEL_ZONES];
        if (n >= 0 && n < (int)st.tStatus.aZones.size())
        {
            if (st.tStatus.aZones[n].bReady)
            {
                Add("Go there", "", 1);
            }
            Add(st.tStatus.aZones[n].bDraft ? "Go on with it" : "Change it", "", 0);
        }
    }
    else if (st.nLevel == LEVEL_NEW_ACT || st.nLevel == LEVEL_AREA_ACT)
    {
        for (int i = 1; i <= (st.nLevel == LEVEL_NEW_ACT ? 6 : 5); i++)
        {
            int nCount = 0;
            for (size_t k = 0; st.nLevel == LEVEL_AREA_ACT && paAreas && k < paAreas->size(); k++)
            {
                nCount += (*paAreas)[k].nAct == i;
            }
            snprintf(sz, sizeof sz, "%d places", nCount);
            Add(kMapActs[i], nCount ? sz : i == 6 ? "has only your zones" : "", i);
        }
    }
    else if (st.nLevel == LEVEL_NEW_SET)
    {
        for (int nPass = 0; nPass < 2; nPass++)  // the act's own first, then the others
        {
            for (size_t i = 0; i < pa->size(); i++)
            {
                if (((*pa)[i].nAct == st.anValue[LEVEL_NEW_ACT]) == (nPass == 0))
                {
                    Add((*pa)[i].sLabel, nPass ? kActs[(*pa)[i].nAct] : "", (int)i);
                }
            }
        }
    }
    else if (st.nLevel == LEVEL_NEW_SIZE)
    {
        Add("One tile", "to build on", 1);
        Add("Random, small", "8 tiles", 8);
        Add("Random, medium", "16 tiles", 16);
        Add("Random, large", "30 tiles", 30);
    }
    else if (st.nLevel == LEVEL_AREA)
    {
        for (size_t i = 0; paAreas && i < paAreas->size(); i++)
        {
            if ((*paAreas)[i].nAct == st.anValue[LEVEL_AREA_ACT])
            {
                Add((*paAreas)[i].sLabel, strcasecmp((*paAreas)[i].sName.c_str(), tZone.sMonsters.c_str()) == 0 ? "chosen" : "", (int)i);
            }
        }
    }
    else if (st.nLevel == LEVEL_DENSITY)
    {
        for (int i = 0; i < (int)(sizeof kDensities / sizeof kDensities[0]); i++)
        {
            Add(kDensityNames[i], kDensities[i] == tZone.flDensity ? "chosen" : "", i);
        }
    }
    else if (st.nLevel == LEVEL_BOSS)
    {
        for (size_t i = 0; i < Bosses().size(); i++)
        {
            Add(Bosses()[i].szName, tZone.sBoss == Bosses()[i].szActor ? "chosen" : "", (int)i);
        }
    }
    else if (st.nLevel == LEVEL_EXIT)
    {
        Add("The hideout", "", -1);
        Add("The act's town", "", -2);
        for (size_t i = 0; i < st.tStatus.aZones.size(); i++)
        {
            if (st.tStatus.aZones[i].bReady && st.tStatus.aZones[i].sName != tZone.sName)
            {
                Add(st.tStatus.aZones[i].sTitle, "zone", (int)i);
            }
        }
    }
    else if (st.nLevel == LEVEL_NAME)
    {
        Add("Other names", "", -1);
        for (size_t i = 0; i < st.aNames.size(); i++)
        {
            Add(st.aNames[i], st.aNames[i] == tZone.sTitle ? "chosen" : "", (int)i);
        }
    }
    else if (st.nLevel == LEVEL_FINISH)
    {
        Add("Finish and go there", "", 1);
        Add("Finish and stay here", "", 0);
    }
    else if (st.nLevel == LEVEL_PIN)
    {
    }
    else if (st.nLevel == 0)
    {
        int nPlaced = 0;
        for (const Station & t : st.tStatus.aStations)
        {
            nPlaced += t.bPlaced;
        }
        snprintf(sz, sizeof sz, "%d of %zu placed", nPlaced, st.tStatus.aStations.size());
        Add(OnZone() ? "Start, waypoint, boss, ways out" : "Stations", sz, ROW_STATIONS);
        if (OnZone())
        {
            std::string sMonsters = tZone.sMonsters;
            for (size_t i = 0; paAreas && i < paAreas->size(); i++)
            {
                sMonsters = strcasecmp((*paAreas)[i].sName.c_str(), tZone.sMonsters.c_str()) == 0 ? (*paAreas)[i].sLabel : sMonsters;
            }
            Add("Monsters of", sMonsters, ROW_AREA);
            Add("How many", DensityName(tZone.flDensity), ROW_DENSITY);
            Add("Name", tZone.sTitle, ROW_NAME);
            Add("Place on the map", tZone.bPin ? "chosen" : "wherever there is room", ROW_PIN);
            Add("Finish", "", ROW_FINISH);
        }
        for (int nAct = 1; nAct <= 6; nAct++)
        {
            int nSets = 0, nTiles = 0;
            for (const Tileset & t : *pa)
            {
                nSets += t.nAct == nAct;
                nTiles += t.nAct == nAct ? (int)t.aTiles.size() : 0;
            }
            if (nSets)
            {
                Row r;
                r.sText = kActs[nAct];
                snprintf(sz, sizeof sz, "%d tilesets, %d tiles", nSets, nTiles);
                r.sNote = sz;
                r.nValue = nAct;
                st.aRows.push_back(r);
            }
        }
    }
    else if (st.nLevel == 1)
    {
        for (size_t i = 0; i < pa->size(); i++)
        {
            if ((*pa)[i].nAct == st.anValue[0])
            {
                Row r;
                r.sText = (*pa)[i].sLabel;
                snprintf(sz, sizeof sz, "%zu tiles", (*pa)[i].aTiles.size());
                r.sNote = sz;
                r.nValue = (int)i;
                st.aRows.push_back(r);
            }
        }
    }
    else
    {
        const Tileset & tSet = (*pa)[st.anValue[1]];
        int anAll[SHAPES] = {}, anFit[SHAPES] = {};
        for (const Tile & t : tSet.aTiles)
        {
            anAll[ShapeOf(t.nMask)]++;
            anFit[ShapeOf(t.nMask)] += Fits(t.nMask);
        }
        if (st.nLevel == 2)
        {
            for (int i = 0; i < SHAPES; i++)
            {
                if (!anAll[i])
                {
                    continue;
                }
                Row r;
                r.sText = kShapes[i];
                if (i < SHAPE_ROOM)
                {
                    snprintf(sz, sizeof sz, "%d of %d fit here", anFit[i], anAll[i]);
                }
                else
                {
                    snprintf(sz, sizeof sz, "%d", anAll[i]);
                }
                r.sNote = sz;
                r.bIcon = true;
                r.nIcon = kShapeIcon[i];
                r.bMisfit = !anFit[i];
                r.nValue = i;
                st.aRows.push_back(r);
            }
        }
        else
        {
            const int nShape = st.anValue[2];
            st.bNoneFits = !anFit[nShape];
            for (size_t i = 0; i < tSet.aTiles.size(); i++)
            {
                const Tile & t = tSet.aTiles[i];
                const bool bFits = Fits(t.nMask);
                if (ShapeOf(t.nMask) != nShape || (st.bFitsOnly && !bFits && !st.bNoneFits))
                {
                    continue;
                }
                Row r;
                r.sText = t.sLabel;
                r.bIcon = true;
                r.nIcon = t.nMask;
                r.bMisfit = !bFits;
                r.nValue = (int)i;
                st.aRows.push_back(r);
            }
        }
    }
    // Stay on the same thing where it is still there. Choices start at the one that holds.
    for (size_t i = 0; i < st.aRows.size(); i++)
    {
        if (st.aRows[i].nValue == nWas)
        {
            nPick = (int)i;
        }
    }
    nPick = std::max(0, std::min(nPick, (int)st.aRows.size() - 1));
}

void Select(int nRow)
{
    const int nCount = (int)st.aRows.size();
    if (!nCount)
    {
        return;
    }
    nRow = (nRow + nCount) % nCount;
    if (nRow == st.anPick[st.nLevel])
    {
        return;
    }
    st.anPick[st.nLevel] = nRow;
    if (st.nLevel == 3)
    {
        st.flPreviewAt = Now() + 0.35;
    }
}

void GoTo(int nLevel)
{
    st.nLevel = nLevel;
    st.aRows.clear();
    st.nTop = 0;
    MakeRows();
    if (nLevel == LEVEL_AREA || nLevel == LEVEL_DENSITY || nLevel == LEVEL_BOSS)
    {
        for (size_t i = 0; i < st.aRows.size(); i++)
        {
            st.anPick[nLevel] = st.aRows[i].sNote == "chosen" ? (int)i : st.anPick[nLevel];
        }
    }
    NoPreview();
    if (nLevel == 3)
    {
        st.flPreviewAt = Now() + 0.35;
    }
}

void MoveStation(float x, float y)
{
    // Not far from the tiles, where there is nothing to see.
    const float kAround = 40;
    float flX0 = x, flY0 = y, flX1 = x, flY1 = y;
    for (size_t i = 0; i < st.tStatus.aPieces.size(); i++)
    {
        const Piece & t = st.tStatus.aPieces[i];
        flX0 = i ? std::min(flX0, t.x - kAround) : t.x - kAround;
        flY0 = i ? std::min(flY0, t.y - kAround) : t.y - kAround;
        flX1 = i ? std::max(flX1, t.x + t.w + kAround) : t.x + t.w + kAround;
        flY1 = i ? std::max(flY1, t.y + t.h + kAround) : t.y + t.h + kAround;
    }
    st.flStationX = std::max(flX0, std::min(flX1, x));
    st.flStationY = std::max(flY0, std::min(flY1, y));
    st.bFloor = Ground(st.flStationX, st.flStationY, st.flStationZ);
}

void PlaceHere()
{
    PlaceStation(st.anValue[LEVEL_STATIONS], st.flStationX, st.flStationY, st.flTurn);
}

void Start();
void Stop(bool bGame);

// Closes the screen until the hero is in a zone's workshop.
void Wait()
{
    Stop(true);
    st.bWanted = st.bWantZone = true;
    st.flAsked = Now();
    st.uMessageSeen = st.tStatus.uMessage;
}

// The pages about zones. False on the others.
bool AcceptZone(int nValue)
{
    const std::vector<ZoneEntry> & aZones = st.tStatus.aZones;
    switch (st.nLevel)
    {
    case LEVEL_ZONES:
        st.anValue[LEVEL_ZONES] = nValue;
        st.anPick[nValue < 0 ? LEVEL_NEW_ACT : LEVEL_ZONE] = 0;
        GoTo(nValue < 0 ? LEVEL_NEW_ACT : LEVEL_ZONE);
        return true;
    case LEVEL_ZONE:
    {
        const std::string sName = aZones[st.anValue[LEVEL_ZONES]].sName;
        if (nValue)
        {
            Stop(true);
            GoZone(sName);
        }
        else
        {
            Wait();
            EditZone(sName);
        }
        return true;
    }
    case LEVEL_NEW_ACT:
    case LEVEL_AREA_ACT:
        st.anValue[st.nLevel] = nValue;
        st.anPick[st.nLevel + 1] = 0;
        GoTo(st.nLevel + 1);
        return true;
    case LEVEL_NEW_SET:
        if (!CanBeRandom((*Catalogue())[nValue]))
        {
            Wait();
            NewZone(st.anValue[LEVEL_NEW_ACT], nValue, 1);
            return true;
        }
        st.anValue[LEVEL_NEW_SET] = nValue;
        st.anPick[LEVEL_NEW_SIZE] = 0;
        GoTo(LEVEL_NEW_SIZE);
        return true;
    case LEVEL_NEW_SIZE:
        Wait();
        NewZone(st.anValue[LEVEL_NEW_ACT], st.anValue[LEVEL_NEW_SET], nValue);
        return true;
    case LEVEL_AREA:
        SetMonsters((*Areas())[nValue].sName);
        GoTo(0);
        return true;
    case LEVEL_DENSITY:
        SetDensity(kDensities[nValue]);
        GoTo(0);
        return true;
    case LEVEL_BOSS:
        SetBoss(Bosses()[nValue].szActor);
        GoTo(LEVEL_STATIONS);
        return true;
    case LEVEL_EXIT:
        SetExit(st.anValue[LEVEL_EXIT], nValue == -1 ? "hideout" : nValue == -2 ? "town" : aZones[nValue].sName);
        GoTo(LEVEL_STATIONS);
        return true;
    case LEVEL_NAME:
        if (nValue < 0)
        {
            MakeNames();
            st.bRowsOld = true;
            return true;
        }
        SetTitle(st.aNames[nValue]);
        GoTo(0);
        return true;
    case LEVEL_FINISH:
        GoTo(0);
        if (nValue)
        {
            Stop(true);
        }
        Finish(nValue != 0);
        return true;
    case 0:
        switch (nValue)
        {
        case ROW_AREA:
            GoTo(LEVEL_AREA_ACT);
            return true;
        case ROW_DENSITY:
            GoTo(LEVEL_DENSITY);
            return true;
        case ROW_NAME:
            MakeNames();
            GoTo(LEVEL_NAME);
            return true;
        case ROW_PIN:
            if (st.tStatus.tZone.bPin)
            {
                st.flPinX = (float)st.tStatus.tZone.nPinX;
                st.flPinY = (float)st.tStatus.tZone.nPinY;
            }
            GoTo(LEVEL_PIN);
            return true;
        case ROW_FINISH:
            st.anPick[LEVEL_FINISH] = 0;
            GoTo(LEVEL_FINISH);
            return true;
        }
        return false;
    default:
        return false;
    }
}

// Y in the list of a zone's things: which boss, and where a way out leads.
void ChooseThing()
{
    const int nRow = st.anPick[LEVEL_STATIONS];
    if (!OnZone() || nRow >= (int)st.tStatus.aStations.size())
    {
        return;
    }
    if (nRow == THING_BOSS_ROW)
    {
        GoTo(LEVEL_BOSS);
    }
    else if (nRow >= THING_EXIT_ROW && st.tStatus.aStations[nRow].bPlaced)
    {
        st.anValue[LEVEL_EXIT] = nRow - THING_EXIT_ROW + 1;
        st.anPick[LEVEL_EXIT] = 0;
        GoTo(LEVEL_EXIT);
    }
}

void Accept()
{
    if (st.nLevel == LEVEL_PIN)
    {
        SetPin((int)st.flPinX, (int)st.flPinY);
        GoTo(0);
        return;
    }
    if (st.aRows.empty())
    {
        return;
    }
    if (AcceptZone(st.aRows[st.anPick[st.nLevel]].nValue))
    {
        return;
    }
    if (st.nLevel == LEVEL_PLACING)
    {
        PlaceHere();
        return;
    }
    if (st.nLevel == LEVEL_STATIONS)
    {
        const int nStation = st.aRows[st.anPick[LEVEL_STATIONS]].nValue;
        st.anValue[LEVEL_STATIONS] = nStation;
        const Station & t = st.tStatus.aStations[nStation];
        if (t.bPlaced)
        {
            MoveStation(t.x, t.y);
            st.flTurn = t.flAngle;
        }
        else
        {
            MoveStation(st.tStatus.x, st.tStatus.y);
        }
        st.anPick[LEVEL_PLACING] = st.anPick[LEVEL_STATIONS];
        GoTo(LEVEL_PLACING);
        return;
    }
    if (st.nLevel == 0 && st.aRows[st.anPick[0]].nValue == ROW_STATIONS)
    {
        GoTo(LEVEL_STATIONS);
        return;
    }
    if (const Tile * pt = PickedTile())
    {
        st.flPreviewAt = 0;
        Keep(pt->sName, pt->nMask == 0, st.tSpot);
        return;
    }
    st.anValue[st.nLevel] = st.aRows[st.anPick[st.nLevel]].nValue;
    st.anPick[st.nLevel + 1] = 0;
    GoTo(st.nLevel + 1);
}

void Start()
{
    const bool bZone = OnZone();
    if (bZone != st.bWasZone || st.bZones || st.bWantZone || st.nLevel >= LEVEL_ZONES)
    {
        memset(st.anPick, 0, sizeof st.anPick);
        st.aRows.clear();
        st.nTop = 0;
        st.nLevel = st.bZones && !bZone ? LEVEL_ZONES : 0;
    }
    st.bWasZone = bZone;
    st.bWanted = st.bWantZone = false;
    st.bOn = true;
    st.flLastUpdate = Now();
    st.uLast = ~0ull;  // buttons held when it starts do nothing until let go
    st.bRowsOld = true;
    st.uLayoutSeen = 0;
    st.flZ = st.tStatus.z;
    st.flEye = st.flDist;
    st.tCell = Cell();
    st.tCell.x = st.tStatus.x - 100;
    st.tCell.y = st.tStatus.y - 100;
    st.flX = st.tStatus.x;
    st.flY = st.tStatus.y;
    d3_input_capture(1);
    AppRenderLayerHide(kUILayer, TRUE);
    AppDrawFlagSet(NO_FOG, TRUE);
    st.cms = CameraManagerGetCameraState(CAMERA_CURRENT);
    st.cms.bPerspective = TRUE;
    st.cms.aFOV = 0.8f;
    fprintf(stderr, "hideout builder: open\n");
}

void Stop(bool bGame)
{
    st.bOn = st.bWanted = st.bWantZone = false;
    NoPreview();
    st.bLetGo = true;
    AppRenderLayerHide(kUILayer, FALSE);
    AppDrawFlagSet(NO_FOG, FALSE);
    for (LightID & id : st.aidLights)
    {
        if (bGame && id != (LightID)-1)
        {
            LightDelete(id);
        }
        id = (LightID)-1;
    }
    if (bGame)
    {
        CinematographyFixedView(LocalPlayerRActorGet());
        CinematographyResetCameras();
    }
    fprintf(stderr, "hideout builder: closed\n");
}

void Back()
{
    switch (st.nLevel)
    {
    case 0:
    case LEVEL_ZONES:
        Stop(true);
        return;
    case LEVEL_TILESET:
    case LEVEL_SHAPE:
    case LEVEL_TILE:
    case LEVEL_PLACING:
    case LEVEL_ZONE:
    case LEVEL_NEW_SET:
    case LEVEL_NEW_SIZE:
    case LEVEL_AREA:
        GoTo(st.nLevel - 1);
        return;
    case LEVEL_NEW_ACT:
        GoTo(LEVEL_ZONES);
        return;
    case LEVEL_BOSS:
    case LEVEL_EXIT:
        GoTo(LEVEL_STATIONS);
        return;
    default:
        GoTo(0);
        return;
    }
}

// The view: from the south and above, north up, with the cursor's cell in the middle of what the
// panel leaves free.
void View(float flDt)
{
    const float flK = std::min(1.0f, flDt * 6);
    const Piece & p = st.tStatus.tPreview;
    const bool bShown = st.tStatus.bPreview;
    float flToX = bShown ? p.x + p.w / 2 : st.tCell.x + st.tCell.w / 2;
    float flToY = bShown ? p.y + p.h / 2 : st.tCell.y + st.tCell.h / 2;
    float flDist = st.flDist;
    if (st.nLevel == LEVEL_PLACING)
    {
        flToX = st.flStationX;
        flToY = st.flStationY;
        flDist = st.flNear;
    }
    st.flEye += (flDist - st.flEye) * flK;
    st.flX += (flToX - st.flX) * flK;
    st.flY += (flToY - st.flY) * flK;
    const float flPitch = -0.96f;  // 55 degrees down
    const Vector3D wvLook(-cosf(flPitch), 0.0f, sinf(flPitch));
    PRTransform t;
    t.q.FromViewVector(wvLook, cgwvZAxis, cgwvInitCameraForward, cgwvInitCameraRight, cgwvInitCameraUp);
    const Vector3D wpAt(st.flX + kMargin, st.flY + kMargin - st.flEye * 0.22f, st.flZ);
    t.wp = Vector3D(wpAt.x - wvLook.x * st.flEye, wpAt.y - wvLook.y * st.flEye, wpAt.z - wvLook.z * st.flEye);
    CinematographyStaticView(st.cms);  // each time: a hero who is moved takes the camera back
    CinematographyCutTo(t);
    // The editor's sun lights, as src/mods/dev.cpp's full-bright has them.
    const PRTransform tLight(Quaternion(Vector3D(1.0f, 0.0f, 0.0f), 0.0f), Vector3D(st.flX + kMargin, st.flY + kMargin, st.flZ));
    const SNO asnoLights[2] = {20171, 20170};
    for (int i = 0; i < 2; i++)
    {
        if (st.aidLights[i] == (LightID)-1)
        {
            st.aidLights[i] = LightAdd(0, asnoLights[i], tLight, 1000, RENDERCONTEXT_DEFAULT);
        }
        else
        {
            LightSetTransform(st.aidLights[i], tLight);
        }
    }
}

int StickDir(int x, int y)
{
    const int kPush = 18000;
    if (abs(x) < kPush && abs(y) < kPush)
    {
        return 0;
    }
    return abs(y) >= abs(x) ? (y > 0 ? EXIT_N : EXIT_S) : (x > 0 ? EXIT_E : EXIT_W);
}

// A direction held repeats.
bool Step(int nDir, int & nHeld, double & flRepeat, double flFirst, double flNext)
{
    const double flNow = Now();
    if (!nDir || nDir != nHeld)
    {
        nHeld = nDir;
        flRepeat = flNow + flFirst;
        return nDir != 0;
    }
    if (flNow < flRepeat)
    {
        return false;
    }
    flRepeat = flNow + flNext;
    return true;
}

// A stick's push, 0 to 1 with nothing near the middle, faster than it is far.
float Push(int n)
{
    const float fl = std::min(1.0f, std::max(0.0f, (abs(n) - 6000) / 24000.0f));
    return n < 0 ? -fl * fl : fl * fl;
}

void ReadPadPlacing(const d3_pad_state & pad, unsigned long long uPressed, float flDt)
{
    auto Down = [&](int n) { return ((pad.buttons >> n) & 1) != 0; };
    auto Pressed = [&](int n) { return ((uPressed >> n) & 1) != 0; };
    const float flRight = std::max(-1.0f, std::min(1.0f, Push(pad.leftX) + Push(pad.rightX)));
    const float flUp = std::max(-1.0f, std::min(1.0f, Push(pad.leftY) + Push(pad.rightY)));
    const float flFast = st.flNear * 0.55f * flDt;
    MoveStation(st.flStationX - flUp * flFast, st.flStationY + flRight * flFast);
    if (Step(Down(D3_PAD_RIGHT) ? EXIT_E : Down(D3_PAD_LEFT) ? EXIT_W : 0, st.nHeld, st.flRepeat, 0.35, 0.08))
    {
        st.flTurn = remainderf(st.flTurn + (st.nHeld == EXIT_E ? -15.0f : 15.0f), 360.0f);
    }
    const float flZoom = (Down(D3_PAD_L) || Down(D3_PAD_ZL) ? 1.0f : 0.0f) - (Down(D3_PAD_R) || Down(D3_PAD_ZR) ? 1.0f : 0.0f);
    st.flNear = std::max(120.0f, std::min(700.0f, st.flNear * expf(flZoom * flDt)));
    if (Pressed(D3_PAD_A))
    {
        PlaceHere();
    }
    else if (Pressed(D3_PAD_X))
    {
        RemoveStation(st.anValue[LEVEL_STATIONS]);
    }
    else if (Pressed(D3_PAD_PLUS))
    {
        Stop(true);
    }
    else if (Pressed(D3_PAD_B))
    {
        Back();
    }
}

// The pin on the act's map. The map's picture shows this much of its coordinates, and the bounties
// cover the corner below and right of the last two.
const float kMapLeft = -100, kMapTop = 0, kMapRight = 1300, kMapBottom = 890, kBountiesX = 1040, kBountiesY = 690;

void MovePin(float x, float y)
{
    st.flPinX = std::max(-20.0f, std::min(1220.0f, x));
    st.flPinY = std::max(80.0f, std::min(st.flPinX > kBountiesX - 40 ? kBountiesY - 40 : 820.0f, y));
}

void ReadPadPin(const d3_pad_state & pad, unsigned long long uPressed, float flDt)
{
    auto Down = [&](int n) { return (float)((pad.buttons >> n) & 1); };
    auto Pressed = [&](int n) { return ((uPressed >> n) & 1) != 0; };
    const float flFast = 420 * flDt;
    const float flRight = Push(pad.leftX) + Push(pad.rightX) + (Down(D3_PAD_RIGHT) - Down(D3_PAD_LEFT)) * 0.5f;
    const float flUp = Push(pad.leftY) + Push(pad.rightY) + (Down(D3_PAD_UP) - Down(D3_PAD_DOWN)) * 0.5f;
    MovePin(st.flPinX + flRight * flFast, st.flPinY - flUp * flFast);
    if (Pressed(D3_PAD_A))
    {
        Accept();
    }
    else if (Pressed(D3_PAD_B))
    {
        Back();
    }
}

void ReadPad(float flDt)
{
    d3_pad_state pad = {};
    d3_input_read_raw(&pad);
    const unsigned long long uPressed = pad.buttons & ~st.uLast;
    st.uLast = pad.buttons;
    auto Down = [&](int n) { return ((pad.buttons >> n) & 1) != 0; };
    auto Pressed = [&](int n) { return ((uPressed >> n) & 1) != 0; };
    int nDir = StickDir(pad.leftX, pad.leftY);
    nDir = Down(D3_PAD_UP) ? EXIT_N : Down(D3_PAD_DOWN) ? EXIT_S : Down(D3_PAD_RIGHT) ? EXIT_E : Down(D3_PAD_LEFT) ? EXIT_W : nDir;
    if (st.nLevel == LEVEL_PLACING)
    {
        ReadPadPlacing(pad, uPressed, flDt);
        return;
    }
    if (st.nLevel == LEVEL_PIN)
    {
        ReadPadPin(pad, uPressed, flDt);
        return;
    }
    const bool bUpDown = nDir == EXIT_N || nDir == EXIT_S;
    if (Step(nDir, st.nHeld, st.flRepeat, bUpDown ? 0.35 : 1e9, 0.07))
    {
        if (bUpDown)
        {
            Select(st.anPick[st.nLevel] + (nDir == EXIT_N ? -1 : 1));
        }
        else if (nDir == EXIT_E && (st.nLevel < LEVEL_TILE || st.nLevel == LEVEL_STATIONS || st.nLevel == LEVEL_NEW_ACT || st.nLevel == LEVEL_AREA_ACT))
        {
            Accept();
        }
        else if (nDir == EXIT_W && st.nLevel > 0 && st.nLevel != LEVEL_ZONES)
        {
            Back();
        }
    }
    const int nCursor = StickDir(pad.rightX, pad.rightY);
    if (OnTiles() && Step(nCursor, st.nHeldCursor, st.flRepeatCursor, 0.45, 0.25))
    {
        MoveCursor(nCursor);
    }
    const float flZoom = (Down(D3_PAD_L) || Down(D3_PAD_ZL) ? 1.0f : 0.0f) - (Down(D3_PAD_R) || Down(D3_PAD_ZR) ? 1.0f : 0.0f);
    st.flDist = std::max(250.0f, std::min(1100.0f, st.flDist * expf(flZoom * flDt)));
    if (Pressed(D3_PAD_A))
    {
        Accept();
    }
    else if (Pressed(D3_PAD_X) && st.nLevel == LEVEL_STATIONS)
    {
        RemoveStation(st.anPick[LEVEL_STATIONS]);
    }
    else if (Pressed(D3_PAD_X) && OnTiles())
    {
        st.flPreviewAt = 0;
        Remove(st.tSpot.cx, st.tSpot.cy);
    }
    else if (Pressed(D3_PAD_Y) && st.nLevel == LEVEL_STATIONS)
    {
        ChooseThing();
    }
    else if (Pressed(D3_PAD_Y) && OnTiles())
    {
        st.bFitsOnly = !st.bFitsOnly;
        st.bRowsOld = true;
    }
    else if (Pressed(D3_PAD_PLUS))
    {
        Stop(true);
    }
    else if (Pressed(D3_PAD_B))
    {
        Back();
    }
}

// ---- Drawing. Positions are in the UI's units: 720 to the screen's height. ----

const float kZPanel = 0.3f, kZMark = 0.2f, kZText = 0.1f;
const RGBAColor kWhite(236, 228, 210), kDim(150, 142, 128), kGold(240, 196, 98), kAmber(236, 140, 60), kGreen(120, 220, 120);

void Box(float x0, float y0, float x1, float y1, const RGBAColor & rgba, float flZ)
{
    Rect2D rectPixels;
    ConvertUICToPixels(Rect2D(x0, y0, x1, y1), rectPixels);
    GfxRectDrawDeferred(rectPixels, rgba, flZ, RENDERLAYER_UI_OVERLAY, FALSE);
}

void Text(float x, float y, const std::string & s, const RGBAColor & rgba, int nSize, bool bRight = false)
{
    if (s.empty())
    {
        return;
    }
    TextRenderProperties tProps(GlobalSNOGet(GLOBALSNO_FONT_SANS_SERIF), nSize, 1.0f, 1.0f);
    FormattedText tText(s.c_str(), PARSE_DEFAULT, TRUE);
    if (bRight)
    {
        Vector2D vecSize;
        FontStringGetRenderedSizeUIC(tProps, tText, vecSize);
        x -= vecSize.x;
    }
    FontStringDrawUIC(tProps, tText, Vector2D(x, y), rgba, NULL, kZText, TRUE, NULL, RENDERLAYER_UI_OVERLAY, FALSE);
}

// A tile's shape: its middle and an arm for each opening. Without known openings, an outline.
void Icon(float x, float y, int nMask, const RGBAColor & rgba)
{
    const float S = 18, A = 6, B = 12;
    Box(x, y, x + S, y + S, RGBAColor(255, 255, 255, 28), kZMark);
    if (nMask <= 0)
    {
        for (float o : {0.0f, S - 1.5f})
        {
            Box(x + o, y, x + o + 1.5f, y + S, rgba, kZText);
            Box(x, y + o, x + S, y + o + 1.5f, rgba, kZText);
        }
        if (nMask < 0)
        {
            Box(x + A, y + A, x + B, y + B, rgba, kZText);
        }
        return;
    }
    Box(x + A, y + A, x + B, y + B, rgba, kZText);
    if (nMask & EXIT_N)
    {
        Box(x + A, y, x + B, y + A, rgba, kZText);
    }
    if (nMask & EXIT_S)
    {
        Box(x + A, y + B, x + B, y + S, rgba, kZText);
    }
    if (nMask & EXIT_W)
    {
        Box(x, y + A, x + A, y + B, rgba, kZText);
    }
    if (nMask & EXIT_E)
    {
        Box(x + B, y + A, x + S, y + B, rgba, kZText);
    }
}

// Where a place in the layout is on the screen, or false behind the camera or the panel.
bool OnScreen(float x, float y, float z, Vector2D & vec)
{
    Vector2D vecScreen;
    if (!WorldPointToScreenPoint(Vector3D(x + kMargin, y + kMargin, z), vecScreen, -1))
    {
        return false;
    }
    ConvertPixelsToUIC(vecScreen, vec);
    return vec.x > st.rectPanel.right + 4;
}

// A dotted line on the ground.
void GroundLine(float x0, float y0, float x1, float y1, const RGBAColor & rgba, float z, int kDots = 40, float flDot = 1.6f)
{
    for (int i = 0; i <= kDots; i++)
    {
        const float k = (float)i / kDots;
        Vector2D vec;
        if (OnScreen(x0 + (x1 - x0) * k, y0 + (y1 - y0) * k, z, vec))
        {
            Box(vec.x - flDot, vec.y - flDot, vec.x + flDot, vec.y + flDot, rgba, kZPanel);
        }
    }
}

void DrawJoins(const std::vector<Join> & a)
{
    for (const Join & j : a)
    {
        GroundLine(j.x, j.y, j.bAlongX ? j.x + j.flLength : j.x, j.bAlongX ? j.y : j.y + j.flLength, j.bOpen ? kGreen : kAmber, j.z, std::max(3, (int)(j.flLength / 3)), 2.6f);
    }
}

// The stations' names where they stand, and the cursor for the picked one.
void DrawStations()
{
    const bool bPlacing = st.nLevel == LEVEL_PLACING;
    const int nPicked = st.anPick[st.nLevel];
    for (size_t i = 0; i < st.tStatus.aStations.size(); i++)
    {
        const Station & t = st.tStatus.aStations[i];
        Vector2D vec;
        if (t.bPlaced && OnScreen(t.x, t.y, t.z, vec))
        {
            const RGBAColor rgba = (int)i == nPicked ? kGold : kWhite;
            Box(vec.x - 3, vec.y - 3, vec.x + 3, vec.y + 3, rgba, kZMark);
            Text(vec.x + 7, vec.y - 8, t.szName, rgba, 13);
        }
    }
    if (!bPlacing)
    {
        return;
    }
    const RGBAColor rgba = st.bFloor ? kGreen : kAmber;
    const float kRound = 9;
    const float x = st.flStationX, y = st.flStationY, z = st.bFloor ? st.flStationZ : st.flZ;
    for (int i = 0; i < 24; i++)
    {
        const float a = i * 6.2831853f / 24, b = (i + 1) * 6.2831853f / 24;
        GroundLine(x + kRound * cosf(a), y + kRound * sinf(a), x + kRound * cosf(b), y + kRound * sinf(b), rgba, z, 2);
    }
    const float flTurn = st.flTurn * 3.14159265f / 180;
    const float tx = x + 2.4f * kRound * cosf(flTurn), ty = y + 2.4f * kRound * sinf(flTurn);
    GroundLine(x, y, tx, ty, rgba, z, 12, 2.0f);
    for (float a : {2.6f, -2.6f})
    {
        GroundLine(tx, ty, tx + 8 * cosf(flTurn + a), ty + 8 * sinf(flTurn + a), rgba, z, 6, 2.0f);
    }
}

// The act's map, without its picture: the places that are on it, and the pin.
void DrawPin(float flLeft, const Rect2D & rectView)
{
    const float flScale = std::min((rectView.right - 24 - flLeft) / (kMapRight - kMapLeft), (rectView.bottom - rectView.top - 90) / (kMapBottom - kMapTop));
    const float x0 = flLeft + 8, y0 = rectView.top + 60;
    auto X = [&](float x) { return x0 + (x - kMapLeft) * flScale; };
    auto Y = [&](float y) { return y0 + (y - kMapTop) * flScale; };
    Box(x0, y0, X(kMapRight), Y(kMapBottom), RGBAColor(58, 44, 28, 255), kZPanel);
    if (st.tStatus.tZone.nAct != 6)  // which has none
    {
        Box(X(kBountiesX), Y(kBountiesY), X(kMapRight), Y(kMapBottom), RGBAColor(38, 28, 18, 255), kZPanel - 0.02f);
        Text(X(kBountiesX) + 10, Y(kBountiesY) + 8, "Bounties", kDim, 11);
    }
    Text(x0 + 12, y0 - 26, std::string(kMapActs[st.tStatus.tZone.nAct]) + "'s map", kGold, 18);
    for (const MapSpot & t : st.tStatus.tZone.aMap)
    {
        const float x = X((float)t.x), y = Y((float)t.y);
        Box(x - 5, y - 5, x + 5, y + 5, kDim, kZMark);
        Text(t.x > kBountiesX - 40 ? x - 9 - 5.4f * t.sName.size() : x + 9, y - 8, t.sName, kDim, 11);  // left of it near the edge
    }
    const float x = X(st.flPinX), y = Y(st.flPinY);
    Box(x - 8, y - 8, x + 8, y + 8, kGold, kZMark - 0.05f);
    Box(x - 1, y - 18, x + 1, y + 18, kGold, kZMark - 0.05f);
    Box(x - 18, y - 1, x + 18, y + 1, kGold, kZMark - 0.05f);
    const std::string & sTitle = st.tStatus.tZone.sTitle;
    Text(st.flPinX > 900 ? x - 14 - 8.0f * sTitle.size() : x + 14, y - 22, sTitle, kGold, 14);
}

template <class R> void GroundBox(const R & r, float flIn, const RGBAColor & rgba)
{
    const float x0 = r.x + flIn, y0 = r.y + flIn, x1 = r.x + r.w - flIn, y1 = r.y + r.h - flIn;
    GroundLine(x0, y0, x0, y1, rgba, st.flZ);
    GroundLine(x1, y0, x1, y1, rgba, st.flZ);
    GroundLine(x0, y0, x1, y0, rgba, st.flZ);
    GroundLine(x0, y1, x1, y1, rgba, st.flZ);
}

void Draw()
{
    Rect2D rectView;
    CGameGetSafeViewportUIC(rectView);
    const float L = rectView.left + 8, T = rectView.top + 8, R = L + 430, B = rectView.bottom - 8;
    st.rectPanel = Rect2D(L, T, R, B);
    Box(L, T, R, B, RGBAColor(14, 11, 9, 225), kZPanel);
    Box(R - 1.5f, T, R, B, RGBAColor(150, 112, 60), kZMark);
    Text(L + 16, T + 12, OnZone() || st.nLevel >= LEVEL_ZONES ? "Zone builder" : "Hideout builder", kGold, 22);

    const std::vector<Tileset> * pa = Catalogue();
    const char * const aszPaths[] = {"Your zones", "", "New zone: which act's map is it on?", "New zone: what are its tiles from?", "New zone: how does it start?", "Monsters of which act?", "", "How many monsters?", "Which boss?", "Where does it lead?", "Name", "Place on the map", "Finish"};
    std::string sPath = OnZone() ? st.tStatus.tZone.sTitle + ", " + kMapActs[st.tStatus.tZone.nAct] : "All acts";
    if (st.nLevel == LEVEL_ZONE)
    {
        const int n = st.anValue[LEVEL_ZONES];
        sPath = n >= 0 && n < (int)st.tStatus.aZones.size() ? st.tStatus.aZones[n].sTitle : "";
    }
    else if (st.nLevel == LEVEL_AREA)
    {
        sPath = std::string("Monsters of ") + kActs[st.anValue[LEVEL_AREA_ACT]];
    }
    else if (st.nLevel >= LEVEL_ZONES)
    {
        sPath = aszPaths[st.nLevel - LEVEL_ZONES];
    }
    else if (OnStations())
    {
        sPath = OnZone() ? "Things in the zone" : "Stations";
        if (st.nLevel == LEVEL_PLACING && st.anPick[LEVEL_PLACING] < (int)st.aRows.size())
        {
            sPath += " > " + st.aRows[st.anPick[LEVEL_PLACING]].sText;
        }
    }
    else if (pa && st.nLevel >= 1)
    {
        sPath = kActs[st.anValue[0]];
    }
    if (pa && st.nLevel >= 2 && st.nLevel <= LEVEL_TILE)
    {
        sPath += " > " + (*pa)[st.anValue[1]].sLabel;
    }
    if (pa && st.nLevel == LEVEL_TILE)
    {
        sPath += std::string(" > ") + kShapes[st.anValue[2]];
    }
    Text(L + 16, T + 44, sPath, kWhite, 14);
    Box(L + 16, T + 66, R - 16, T + 67, RGBAColor(150, 112, 60, 160), kZMark);

    // The list.
    const float flRow = 27, flTop = T + 74, flBottom = B - 176;
    st.flRow = flRow;
    st.nShown = std::max(1, (int)((flBottom - flTop) / flRow));
    st.rectList = Rect2D(L + 8, flTop, R - 8, flTop + st.nShown * flRow);
    const int nPick = st.anPick[st.nLevel], nCount = (int)st.aRows.size();
    st.nTop = std::max(0, std::max(std::min(st.nTop, nPick), nPick - st.nShown + 1));
    if (!pa)
    {
        Text(L + 16, flTop + 4, "Reading the game's tiles...", kDim, 14);
    }
    for (int i = st.nTop; i < nCount && i < st.nTop + st.nShown; i++)
    {
        const Row & r = st.aRows[i];
        const float y = flTop + (i - st.nTop) * flRow;
        if (i == nPick)
        {
            Box(L + 8, y, R - 8, y + flRow - 2, RGBAColor(128, 84, 32, 190), kZMark + 0.05f);
        }
        const RGBAColor rgba = r.bMisfit ? kAmber : kWhite;
        float x = L + 18;
        if (r.bIcon)
        {
            Icon(x, y + 3, r.nIcon, rgba);
            x += 28;
        }
        Text(x, y + 4, r.sText, rgba, 14);
        if (r.bMisfit && st.nLevel == 3)
        {
            Text(R - 18, y + 5, "does not fit", kAmber, 12, true);
        }
        else
        {
            Text(R - 18, y + 5, r.sNote, i == nPick ? kWhite : kDim, 12, true);
        }
    }
    if (nCount > st.nShown)
    {
        char sz[32];
        snprintf(sz, sizeof sz, "%d / %d", nPick + 1, nCount);
        Text(R - 18, T + 20, sz, kDim, 12, true);
    }

    // What is at the cursor, and the buttons.
    float y = B - 168;
    Box(L + 16, y, R - 16, y + 1, RGBAColor(150, 112, 60, 160), kZMark);
    y += 8;
    if (st.nLevel >= LEVEL_ZONES)
    {
        const char * const aszHints[] = {"Pick one, or start a new one", "", "The zone gets a pin there", "Tiles of every act can be added later", "A random one has a boss, and can be changed", "", "Their elites, chests and shrines come too", "", "It waits where you put it in the zone", "", "Any other name: the title line of the zone's file", "Either stick or the d-pad moves the pin", "Your zone gets its pin, its monsters and its loot"};
        Text(L + 16, y, aszHints[st.nLevel - LEVEL_ZONES], kWhite, 13);
        Text(L + 16, y + 40, Now() - st.flMessage < 6 ? st.tStatus.sMessage : "", kGold, 13);
        y += 64;
        Text(L + 16, y, std::string("{icon:button1,1.8} ") + (st.nLevel == LEVEL_PIN ? "Put it here" : "Choose"), kWhite, 13);
        Text(L + 220, y, std::string("{icon:button2,1.8} ") + (st.nLevel == LEVEL_ZONES ? "Close" : "Back"), kWhite, 13);
        if (st.nLevel == LEVEL_PIN)
        {
            DrawPin(R, rectView);
        }
        return;
    }
    if (OnStations())
    {
        const bool bPlacing = st.nLevel == LEVEL_PLACING;
        const int nRow = st.anPick[st.nLevel];
        if (OnZone() && !bPlacing && nRow >= THING_BOSS_ROW && nRow < (int)st.tStatus.aStations.size() && (nRow == THING_BOSS_ROW || st.tStatus.aStations[nRow].bPlaced))
        {
            Text(L + 220, y + 88, std::string("{icon:button3,1.8} ") + (nRow == THING_BOSS_ROW ? "Which boss" : "Where it leads"), kWhite, 13);
        }
        Text(L + 16, y, !bPlacing ? "Pick one to place or move" : st.bFloor ? "There is floor here" : "No floor here: move the cursor onto a tile", bPlacing && !st.bFloor ? kAmber : kWhite, 13);
        Text(L + 16, y + 40, Now() - st.flMessage < 6 ? st.tStatus.sMessage : "", kGold, 13);
        y += 64;
        Text(L + 16, y, std::string("{icon:button1,1.8} ") + (bPlacing ? "Put it here" : "Place or move"), kWhite, 13);
        Text(L + 220, y, "{icon:button2,1.8} Back", kWhite, 13);
        Text(L + 16, y + 24, "{icon:button4,1.8} Take it away", kWhite, 13);
        Text(L + 16, y + 50, bPlacing ? "Stick: move     D-pad left / right: turn     L / R: zoom" : "L / R: zoom", kDim, 12);
        DrawStations();
        return;
    }
    const Piece * ptHere = PieceAt(st.tSpot.cx, st.tSpot.cy);
    Text(L + 16, y, ptHere ? "Here: " + ptHere->sName : "Here: an empty spot", kWhite, 13);
    y += 20;
    std::string sNeeds;
    const char * const aszSides[] = {"north", "south", "east", "west"};
    for (int i = 0; i < 4; i++)
    {
        if (st.nMust & (1 << i))
        {
            sNeeds += std::string(sNeeds.empty() ? "" : ", ") + aszSides[i];
        }
    }
    Text(L + 16, y, sNeeds.empty() ? "No opening leads here" : "Openings to meet: " + sNeeds, kDim, 13);
    y += 20;
    Text(L + 16, y, Now() - st.flMessage < 6 ? st.tStatus.sMessage : st.tStatus.bPreview ? "Preview: not kept yet" : "", kGold, 13);
    y += 24;
    Text(L + 16, y, std::string("{icon:button1,1.8} ") + (st.nLevel == 3 ? "Keep it here" : "Open"), kWhite, 13);
    Text(L + 220, y, std::string("{icon:button2,1.8} ") + (st.nLevel ? "Back" : "Close"), kWhite, 13);
    y += 24;
    Text(L + 16, y, "{icon:button4,1.8} Remove this tile", kWhite, 13);
    Text(L + 220, y, std::string("{icon:button3,1.8} ") + (st.bFitsOnly ? "Show all tiles" : "Only tiles that fit"), kWhite, 13);
    y += 26;
    Text(L + 16, y, "Right stick: move the cursor     L / R: zoom", kDim, 12);

    // The cursor on the ground, and how the tiles meet.
    DrawJoins(st.tStatus.bPreview ? st.tStatus.aPreviewJoins : st.tStatus.aJoins);
    if (st.tStatus.bPreview)
    {
        const Tile * pt = PickedTile();
        GroundBox(st.tStatus.tPreview, 2, pt && !Fits(pt->nMask) ? kAmber : kGreen);
    }
    else
    {
        GroundBox(st.tCell, 2, st.tCell.bPiece ? kWhite : kGold);
    }
}
}  // namespace

// The Mods menu's rows. They go to the hideout first when the hero is elsewhere; in a zone's workshop
// both open that zone.
static void sOpen(bool bZones)
{
    if (st.bOn)
    {
        return;
    }
    st.bZones = bZones;
    st.bWantZone = false;
    Open();
    GetStatus(st.tStatus);
    if (!st.tStatus.bHere)
    {
        D3ModCheatsQueue("hideout");
    }
    st.bWanted = true;
    st.flAsked = Now();
}

void D3ModHideoutBuilderOpen()
{
    sOpen(false);
}

void D3ModZoneBuilderOpen()
{
    sOpen(true);
}

bool D3ModHideoutBuilderOn()
{
    return st.bOn;
}

void D3ModHideoutBuilderClose()
{
    if (st.bOn)
    {
        Stop(true);
    }
}

// Once per input update (src/mods/dev.cpp). True while the builder has the controller.
bool D3ModHideoutBuilderUpdate(bool bInGame)
{
    if (st.bLetGo && !st.bOn)
    {
        d3_pad_state pad = {};
        d3_input_read_raw(&pad);
        if (!pad.buttons)
        {
            st.bLetGo = false;
            d3_input_capture(0);
        }
    }
    if (AskedToOpen() && bInGame)
    {
        D3ModHideoutBuilderOpen();
    }
    const std::string sCleared = bInGame ? TakeCleared() : "";
    if (!sCleared.empty())
    {
        UIFloatingMessage::Show((sCleared + " cleared").c_str(), 300);
    }
    if (bInGame && st.uZonesSeen != ZonesChanged())
    {
        st.uZonesSeen = ZonesChanged();
        ActCacheWaypoints(GameGetCurrentAct());  // the server's maps have the new zone already
    }
    if (!st.bOn && !st.bWanted)
    {
        return false;
    }
    GetStatus(st.tStatus);
    const double flNow = Now();
    if (!st.bOn)
    {
        if (st.bWantZone && !OnZone() && st.tStatus.uMessage != st.uMessageSeen)
        {
            st.bWantZone = false;  // it did not work: back to the list, which says why
            st.bZones = true;
        }
        if (bInGame && st.tStatus.bHere && (!st.bWantZone || OnZone()) && flNow - st.flAsked > 0.5)
        {
            Start();
        }
        else if (flNow - st.flAsked > 60)
        {
            st.bWanted = false;
        }
        return st.bOn;
    }
    if (!bInGame || !st.tStatus.bHere)
    {
        Stop(bInGame);
        return false;
    }
    const float flDt = (float)std::min(0.1, flNow - st.flLastUpdate);
    st.flLastUpdate = flNow;
    if (st.tStatus.uMessage != st.uMessageSeen)
    {
        st.uMessageSeen = st.tStatus.uMessage;
        st.flMessage = flNow;
    }
    if (st.tStatus.uLayout != st.uLayoutSeen)
    {
        st.uLayoutSeen = st.tStatus.uLayout;
        if (const Piece * pt = PieceAt(st.tCell.x + st.tCell.w / 2, st.tCell.y + st.tCell.h / 2))
        {
            SetCell(*pt);
        }
        else
        {
            st.tCell.bPiece = false;
        }
        LookAround(0);
        st.bRowsOld = true;
        if (st.nLevel == LEVEL_PLACING)
        {
            MoveStation(st.flStationX, st.flStationY);
        }
    }
    if (st.bRowsOld)
    {
        MakeRows();
    }
    ReadPad(flDt);
    if (!st.bOn)
    {
        return false;
    }
    if (st.bRowsOld)
    {
        MakeRows();
    }
    if (st.flPreviewAt && flNow >= st.flPreviewAt)
    {
        st.flPreviewAt = 0;
        if (const Tile * pt = PickedTile())
        {
            Preview(pt->sName, pt->nMask == 0, st.tSpot);
        }
    }
    View(flDt);
    return true;
}

// Once per frame (X/Client/CGame.cpp).
void D3ModHideoutBuilderDraw()
{
    if (st.bOn)
    {
        Draw();
    }
}

// The mouse, in the picture's pixels (src/mods/mouse.cpp). True when the builder took it.
bool D3ModHideoutBuilderMouse(int nType, int nButton, int nWheel, int nX, int nY)
{
    if (!st.bOn)
    {
        return false;
    }
    Vector2D vec;
    ConvertPixelsToUIC(Vector2D((float)nX, (float)nY), vec);
    const Rect2D & l = st.rectList;
    int nRow = -1;
    if (vec.x >= l.left && vec.x < l.right && vec.y >= l.top && vec.y < l.bottom)
    {
        nRow = st.nTop + (int)((vec.y - l.top) / st.flRow);
        nRow = nRow < (int)st.aRows.size() ? nRow : -1;
    }
    const bool bPlacing = st.nLevel == LEVEL_PLACING;
    if (bPlacing && nType == D3_MOUSE_WHEEL && nWheel)
    {
        st.flTurn = remainderf(st.flTurn + (nWheel > 0 ? 15.0f : -15.0f), 360.0f);
    }
    else if (nType == D3_MOUSE_WHEEL && nWheel)
    {
        Select(std::max(0, std::min((int)st.aRows.size() - 1, st.anPick[st.nLevel] + (nWheel > 0 ? -1 : 1))));
    }
    else if (bPlacing && nRow >= 0)
    {
        // The list waits until the station in hand is put down.
    }
    else if (nType == D3_MOUSE_MOVE && nRow >= 0)
    {
        Select(nRow);
    }
    else if (nType == D3_MOUSE_DOWN && nButton == D3_MOUSE_RIGHT)
    {
        Back();
    }
    else if (nType == D3_MOUSE_DOWN && nButton == D3_MOUSE_LEFT && nRow >= 0)
    {
        Select(nRow);
        Accept();
    }
    else if (nType == D3_MOUSE_DOWN && nButton == D3_MOUSE_LEFT && vec.x > st.rectPanel.right)
    {
        // Where the pointer meets the ground: a tile there, or the empty cell beside one.
        LineSeg3D tLine;
        ScreenPointToWorldLineSeg(IVector2D(nX, nY), tLine, -1);
        const Vector3D a = tLine.wr.wpOrigin, b = a + tLine.wr.wvDirection * tLine.wdLength;
        if (fabsf(b.z - a.z) < 0.001f)
        {
            return true;
        }
        float z = st.flZ, x = 0, y = 0;
        for (int i = 0; i < (bPlacing ? 3 : 1); i++)  // again at the height of the floor found
        {
            const float k = (z - a.z) / (b.z - a.z);
            x = a.x + (b.x - a.x) * k - kMargin;
            y = a.y + (b.y - a.y) * k - kMargin;
            if (bPlacing && !Ground(x, y, z))
            {
                break;
            }
        }
        if (bPlacing)
        {
            MoveStation(x, y);
            PlaceHere();
            return true;
        }
        if (!OnTiles())
        {
            return true;
        }
        if (const Piece * pt = PieceAt(x, y))
        {
            SetCell(*pt);
            CursorMoved(0);
            return true;
        }
        for (const Piece & p : st.tStatus.aPieces)
        {
            for (int nDir : {EXIT_N, EXIT_S, EXIT_E, EXIT_W})
            {
                const Cell c = Beside(p, nDir);
                if (!p.bFill && x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h)
                {
                    st.tCell = c;
                    CursorMoved(Opposite(nDir));
                    return true;
                }
            }
        }
    }
    return true;
}
