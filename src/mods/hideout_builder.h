// What the hideout's builder screen (src/mods/hideout_builder.cpp, on the thread that runs the
// UI) and the hideout itself (src/mods/hideout.cpp, on the server's) tell each other. The server
// keeps the layout; the screen works on copies and sends requests.
#pragma once

#include <string>
#include <vector>

namespace D3Hideout
{
// A tile's open sides, as the game's tile lists have them. North is up with the minimap's left
// edge running down (-x), east to the right (+y).
enum
{
    EXIT_N = 1,
    EXIT_S = 2,
    EXIT_E = 4,
    EXIT_W = 8
};

struct Tile
{
    std::string sName;   // the scene's
    std::string sLabel;  // without its tileset's part
    int nMask = 0;       // EXIT_*, or -1 when the game's lists do not say
};

struct Tileset
{
    int nAct = 0;  // 1 to 5; 6 for the later additions
    std::string sLabel;
    std::vector<Tile> aTiles;
};

// One of the layout's scenes.
struct Piece
{
    std::string sName;
    float x = 0, y = 0, w = 0, h = 0;
    int nMask = -1;
    bool bFill = false;
};

// Where a tile goes: against the middle of an edge of the piece next to it.
struct Spot
{
    float x = 0, y = 0;  // the middle of the edge, or of the cell when there is no such piece
    int nDir = -1;       // EXIT_*: the side of that piece the tile is on, or -1
    float cx = 0, cy = 0;  // the middle of the cursor's cell: a piece there is replaced
};

// One of a town's services, with all that belongs to it.
struct Station
{
    const char * szName = "";
    std::string sNote;  // a zone's thing: which boss, or where the way out leads
    bool bPlaced = false;
    float x = 0, y = 0, z = 0, flAngle = 0;
};

// One of the game's places with monsters, for a zone to have them too.
struct Area
{
    int nAct = 0;
    std::string sName, sLabel;
};

struct Boss
{
    const char * szActor, * szName;
};

// One of the player's zones, or one that is not finished.
struct ZoneEntry
{
    std::string sName, sTitle;  // sName: its file's
    int nAct = 0;
    bool bReady = false;        // it can be gone to
    bool bDraft = false;        // there are changes that are not in it yet
};

struct MapSpot
{
    std::string sName;
    int x = 0, y = 0;
};

// The zone in hand, when the hero is in its workshop and not in the hideout.
struct ZoneInfo
{
    bool bOn = false;
    std::string sName, sTitle, sMonsters, sBoss;
    int nAct = 0;
    float flDensity = 1;
    bool bPin = false;
    int nPinX = 0, nPinY = 0;
    std::vector<MapSpot> aMap;  // what else is on its act's map
};

// Where two pieces meet, or where one's floor ends at another's wall.
struct Join
{
    float x = 0, y = 0, z = 0;
    float flLength = 0;    // along the edge
    bool bAlongX = false;  // how the edge runs
    bool bOpen = false;    // a hero can walk across
};

struct Status
{
    bool bHere = false;  // the hero is in the hideout
    float x = 0, y = 0, z = 0;  // and stands there
    unsigned uLayout = 0;  // goes up when the layout changes
    std::vector<Piece> aPieces;
    std::vector<Station> aStations;  // always all of them, in the same order
    std::vector<Join> aJoins;        // between the pieces
    bool bPreview = false;  // a tile that is not kept yet is shown
    Piece tPreview;
    std::vector<Join> aPreviewJoins;  // and how it meets those beside it
    ZoneInfo tZone;
    std::vector<ZoneEntry> aZones;
    std::string sMessage;
    unsigned uMessage = 0;  // goes up with each message
};

// For the screen.
void GetStatus(Status & tStatus);
const std::vector<Tileset> * Catalogue();  // NULL until the server has read it
void Open();                               // the screen is open: read the catalogue
void Preview(const std::string & sTile, bool bFill, const Spot & tSpot);
void Keep(const std::string & sTile, bool bFill, const Spot & tSpot);
void Remove(float x, float y);
void Clear();  // no preview
bool AskedToOpen();  // since the last call: the hero used the machine in the hideout
bool Ground(float x, float y, float & z);  // the floor's height there, or false
void PlaceStation(int nStation, float x, float y, float flAngle);
void RemoveStation(int nStation);

// Zones. The stations are then the things of kThings (src/mods/hideout.cpp): where heroes arrive, the
// waypoint, the boss and the ways out.
enum
{
    THING_BOSS_ROW = 2,
    THING_EXIT_ROW = 3
};
const std::vector<Area> * Areas();  // NULL until the server has read them
const std::vector<Boss> & Bosses();
bool CanBeRandom(const Tileset & tSet);
std::string TakeCleared();          // the zone whose boss just died, once
unsigned ZonesChanged();            // goes up when one is added: the maps are to be read again
void NewZone(int nAct, int nTileset, int nTiles);  // one tile, or that many at random
void EditZone(const std::string & sName);
void GoZone(const std::string & sName);
void SetMonsters(const std::string & sArea);
void SetDensity(float flDensity);
void SetBoss(const std::string & sActor);
void SetTitle(const std::string & sTitle);
void SetPin(int x, int y);
void SetExit(int nExit, const std::string & sTo);  // from 1; a zone's file, "hideout" or "town"
void Finish(bool bGo);

// The layout's place in the world, which has room on every side: world = layout + this.
const float kMargin = 1000.0f;
const float kWorldSize = 3000.0f;
}  // namespace D3Hideout
