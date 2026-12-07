// Developer starts: ways Blizzard's own builds could start the game that the Switch release
// still has the code for.
//
// D3_MOD_LOAD_WORLD=<world>  skip the menus and start a local game in that world, named by its
//     SNO name. The decomp's MainNX64.cpp still has the loader: when the name is set it makes
//     a local developer account with a new hero of each class and puts the party in that world
//     (Console::Online::CreateDummySetup). An unknown name falls back to the usual menus.
//     Worlds that ship and are not reached in normal play: "X1_TEST_ChallengeTestWorld" and
//     "Axe FlatWorld". Any other world name works too, such as "PvP_Duel_Small", the PvP
//     dueling world. D3_LOAD_WORLD, when starting the game, overrides it (empty for the menus).
//     D3_SCENE_SWAP=<old>:<new> swaps a scene for another (see D3ModSceneSwap below).
//     D3_SUBSCENE=<n> picks sub-scene <n> in every generated cluster (D3ModSubSceneOverride).
//     D3_PLAYERS=<1-4> starts that many local heroes (the -players option of Blizzard's PC
//     builds), one per controller. D3_GAME_TYPE=<type> starts the game as one of the game
//     types the release still has (D3ModDevGameType): tdm, the PvP team deathmatch.
//     D3_CLASS=<class> makes every developer hero that class (-class): dh, barb, wiz, wd,
//     monk, crusader or necro. They start with nothing equipped, so a Monk, whose attacks
//     need no weapon, can fight at once.
// D3_MOD_BLIZZCON=1  the BlizzCon show-floor demo, as the -blizzcon argument starts it: an
//     offline party of level-70 demo heroes, the title screen goes straight to the main menu,
//     and the game starts in a Greater Rift. The demo's title screen loaded fewer UI files
//     than 2.7.7's game screens need (the leaderboard inspect screen's), so DecompSources.cmake
//     has it load the usual set.
//
// D3_MOD_DEV_TOOLS=1  hotkeys for developer views the game still has:
//     F5  the screenshot camera: a fixed camera looking at the hero from the front, as the
//         game's own (unsent) SMSG_SET_SCREENSHOT_VIEW sets it; F5 again goes back to the
//         normal camera;
//     F6  the current target's internal name, at the top of the screen (Console::
//         ToggleTargetName, whose caller the release dropped);
//     F7  the controller view: the left stick's position, magnitude and dead zone
//         (Console::ToggleControllerDebugView, likewise).
//     Both views are drawn by the game every frame already; the keys only switch them.
//     F8  the designer menu (designer_menu.inc).
//     F9  a free camera. It starts where the game's camera is and the controller flies it
//         instead of moving the hero: the left stick moves along the view and sideways, the
//         right stick turns, R or ZR rises and L or ZL sinks, and holding A goes four times
//         as fast. F9 again gives the controller back and returns to the normal camera.
//         Only what the game has loaded around the hero is drawn, so far away there is
//         nothing to see. The camera uses the game's static view (CS_STATIC_VIEW, which
//         nothing else updates) and moves it with CinematographyCutTo every input update.
//         It is also a photo mode: X hides the HUD (the game's AppRenderLayerHide), Plus
//         pauses (GamePause), d-pad up and down change the field of view, left and right
//         toggle grayscale, B held moves slowly, Y takes a photo and Minus a top-down map
//         (see "Photo mode" below).
//
// The decomp's MainNX64.cpp is patched to call D3ModDevStartup() once, after the command line
// is parsed, and with the tools on, InputNX64.cpp to call D3ModDevToolsUpdate() once per input
// update, on the UI's thread.
#include "X/Common/Shell/CmdLine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// The settings (src/compat/d3_mod_settings.h) as the game started.
#define D3_MOD_LOAD_WORLD d3_mod_start_str("load_world")
#define D3_MOD_BLIZZCON d3_mod_start_on("blizzcon")

void D3ModHideoutBuild() __attribute__((weak));  // src/mods/hideout.cpp, built in with Loose Files
bool D3ModHideoutBuilderUpdate(bool bInGame) __attribute__((weak));  // src/mods/hideout_builder.cpp, likewise
bool D3ModHideoutBuilderOn() __attribute__((weak));
void D3ModHideoutBuilderClose() __attribute__((weak));

void D3ModDevStartup(CmdLineParams & tParams)
{
    if (D3ModHideoutBuild)
    {
        D3ModHideoutBuild();
    }
    const char * szWorld = getenv("D3_LOAD_WORLD");
    if (!szWorld)
    {
        szWorld = D3_MOD_LOAD_WORLD;
    }
    if (*szWorld)
    {
        snprintf(tParams.sLoadWorld, sizeof(tParams.sLoadWorld), "%s", szWorld);
        fprintf(stderr, "dev: starting in world %s\n", szWorld);
    }
    const char * szPlayers = getenv("D3_PLAYERS");
    if (szPlayers && *szPlayers)
    {
        int nPlayers = atoi(szPlayers);
        tParams.nTestPlayerNum = nPlayers < 1 ? 1 : nPlayers > 4 ? 4 : nPlayers;
        fprintf(stderr, "dev: %d local player%s\n", tParams.nTestPlayerNum, tParams.nTestPlayerNum == 1 ? "" : "s");
    }
    const char * szClass = getenv("D3_CLASS");
    if (szClass && *szClass)
    {
        static const char * const kClasses[] = {"dh", "barb", "wiz", "wd", "monk", "crusader", "necro"};
        for (int i = 0; i < 7; i++)
        {
            if (strcmp(szClass, kClasses[i]) == 0)
            {
                tParams.eTestClassOverride = (PlayerClass)i;
                fprintf(stderr, "dev: every hero a %s\n", kClasses[i]);
            }
        }
    }
    if (D3_MOD_BLIZZCON)
    {
        tParams.tBitArray.Set(CMDLINE_BLIZZCON_BIT, TRUE);
        fprintf(stderr, "dev: BlizzCon demo\n");
    }
}

// D3_GAME_TYPE=<type>: the game type a D3_LOAD_WORLD start is made with, instead of the
// release's -1 (none). The game templates (GameTemplate.cpp)
// still hold the PvP types 1.0 shipped and 2.7.7 never offers: tdm (4) is the team
// deathmatch, two teams with a pregame countdown, a timed round and a score to 300, run by
// PVPUpdate (X/Server/PVP.cpp). The other PvP numbers (2 dota, 3 arena, 5 ffa) may be given,
// untested. Game.cpp's GamePlayWorld, which starts a D3_LOAD_WORLD game, is patched to ask
// this.
int D3ModDevGameType()
{
    const char * szType = getenv("D3_GAME_TYPE");
    if (!szType || !*szType)
    {
        return -1;
    }
    static const struct { const char * szName; int nType; } kTypes[] = {
        {"dota", 2}, {"arena", 3}, {"tdm", 4}, {"ffa", 5},
    };
    int nType = -1;
    for (const auto & t : kTypes)
    {
        if (strcmp(szType, t.szName) == 0)
        {
            nType = t.nType;
        }
    }
    if (nType < 0 && szType[0] >= '0' && szType[0] <= '9')
    {
        nType = atoi(szType);
    }
    if (nType < 2 || nType > 5)
    {
        fprintf(stderr, "dev: game type %s is not one of dota, arena, tdm, ffa (2-5); ignored\n", szType);
        return -1;
    }
    fprintf(stderr, "dev: game type %d\n", nType);
    return nType;
}

#include "X/Common/Definitions/SceneDefinition.h"

static void D3ModSceneDescribe(unsigned int snoScene)
{
    ScopedSceneDefinitionLockR pdef((SNO)snoScene);
    if (!pdef)
    {
        fprintf(stderr, "dev:   scene %u: not loaded\n", snoScene);
        return;
    }
    const AABB & b = pdef->aabbBounds;
    fprintf(stderr, "dev:   scene %u: appearance %d, centre %.0f,%.0f,%.0f, half-size %.0f,%.0f,%.0f, flags 0x%x\n",
            snoScene, pdef->snoAppearance, b.wp.x, b.wp.y, b.wp.z, b.wvExt.x, b.wvExt.y, b.wvExt.z,
            (unsigned)pdef->dwFlags);
}

#include "X/Common/SNO/SNOFiles.h"

void SNOFileAddEntry(SNOTOC::TOCType eType, const SNOGroup snoGroup, const uint32 uGuid, LPCSTR szFileNameNoExtension);  // X/Common/SNO/SNOFiles.cpp

// Two test scenes ship in Common.cpk with their files, but CoreTOC.dat, the list the game finds
// files by number in, leaves them (and the one scene's appearance and collision mesh) out, so
// a lookup gets a default, empty scene. They are added to the list once the game has read it
// (SNOTOC::ReadIntoFileTable). Group numbers are CoreTOC.dat's: 33 scenes, 9 appearances,
// 61 collision meshes.
void D3ModSceneRegister()
{
    static const struct { SNOGroup snoGroup; uint32 uGuid; const char * szName; } kFiles[] = {
        {33, 345754, "x1_westm_Monster_Affix_Test"},
        {33, 121112, "Test_EventLeavingLevelArea"},
        {9, 121115, "Test_EventLeavingLevelArea"},
        {61, 128638, "Test_EventLeavingLevelArea"},
    };
    for (const auto & tFile : kFiles)
    {
        SNOFileAddEntry(SNOTOC::TT_CORE, tFile.snoGroup, tFile.uGuid, tFile.szName);
    }
}

// D3_SUBSCENE=<n>: the -subscenes option of Blizzard's PC builds, which the Switch release
// still honours but never sets. A random dungeon is built from scene clusters, each of which
// picks one of its sub-scene variants (the rooms and set pieces placed in it) at random;
// with this set, each cluster takes its variant <n> instead, counting through its weighted
// groups and then its default group. AppGlobals.nSubSceneOverride is set from this (Game.cpp),
// and DRLG.cpp is patched to use it only for clusters that have a variant <n>: the release
// leaves a cluster without one empty.
int D3ModSubSceneOverride()
{
    const char * szValue = getenv("D3_SUBSCENE");
    if (!szValue || !*szValue)
    {
        return -1;
    }
    int nIndex = atoi(szValue);
    fprintf(stderr, "dev: sub-scene %d in every cluster that has one\n", nIndex);
    return nIndex < 0 ? -1 : nIndex;
}

// D3_POPULATION=<name>: a level area that has a spawn population of that name takes it, before
// the game's weighted pick, which never takes one of weight 0, such as the rifts' SPECIAL_Team3
// (the Reaper of Souls team's ghosts). LevelArea.cpp asks this about each of an area's
// populations as it picks one.
bool D3ModPopulationWanted(const char * szName)
{
    static const char * s_szWanted = getenv("D3_POPULATION");
    if (!s_szWanted || !*s_szWanted || strcasecmp(szName, s_szWanted) != 0)
    {
        return false;
    }
    static bool s_bSaid;
    if (!s_bSaid)
    {
        s_bSaid = true;
        fprintf(stderr, "dev: population %s\n", szName);
    }
    return true;
}

// D3_SCENE_SWAP=<old>:<new> (scene SNO numbers; <old> may be *) puts scene <new> wherever a
// world places <old>, so a scene no world uses can be seen in a test world. The server's
// SSceneAdd (X/Server/SScene.cpp) asks this for every scene it adds.
unsigned int D3ModSceneSwap(unsigned int snoScene)
{
    static int snState;  // 0 unread, 1 off, 2 on
    static unsigned int snoOld, snoNew;
    static bool sbAny;
    if (snState == 0)
    {
        snState = 1;
        const char * sz = getenv("D3_SCENE_SWAP");
        const char * szColon = sz ? strchr(sz, ':') : NULL;
        if (szColon)
        {
            sbAny = sz[0] == '*';
            snoOld = (unsigned int)strtoul(sz, NULL, 10);
            snoNew = (unsigned int)strtoul(szColon + 1, NULL, 10);
            snState = 2;
        }
    }
    unsigned int snoResult = snoScene;
    if (snState == 2 && (sbAny || snoScene == snoOld))
    {
        snoResult = snoNew;
    }
    if (snoResult != snoScene)
    {
        fprintf(stderr, "dev: scene %u -> %u\n", snoScene, snoResult);
        D3ModSceneDescribe(snoScene);
        D3ModSceneDescribe(snoResult);
    }
    return snoResult;
}

#include "X/Client/CGame.h"
#include "X/Common/Game.h"
#include "X/Client/CPlayer.h"
#include "X/Common/Player.h"
#include "X/Common/ActorCommonData.h"
#include "X/Common/GlobalSNO.h"
#include "X/Common/SceneCommon.h"
#include "X/Common/Nav/NavZone.h"
#include "X/Common/Nav/NavigationMesh.h"
#include "X/Client/Camera/Camera.h"
#include "X/Client/Camera/CameraManager.h"
#include "X/Client/Lights.h"
#include "X/Client/Gfx/GfxCommon.h"
#include "X/Sigma/Math/Transform.h"

LightID LightAdd(const uint32 dwFlags, const SNO sno, const PRTransform & transform, const int32 nPriorityBoost, const RenderContext eContext);  // X/Client/Lights.cpp

#include <math.h>
#include <sys/stat.h>

// MinGW's and glibc's math.h define M_PI only outside strict C++ (this project's -std=c++17).
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <time.h>
#include <unistd.h>

void CinematographyCutToStaticView(const SNO snoObserver, const Vector3D & wpCenter);  // X/Client/Camera/Cinematography.cpp
void CinematographyFixedView(RActorID idTargetRActor);                                 // X/Client/Camera/Cinematography.cpp
void CinematographyResetCameras();                                                     // X/Client/Camera/Cinematography.cpp
void CinematographyStaticView(const CameraState & cms);                                // X/Client/Camera/Cinematography.cpp
void CinematographyCutTo(const PRTransform & transform);                               // X/Client/Camera/Cinematography.cpp
namespace Console {
void ToggleTargetName();            // X/Client/Debug/TargetingDebugView.cpp
void ToggleControllerDebugView();   // X/Client/Debug/ControllerDebugView.cpp
}
namespace UIConsoleDesignerMenu {
void D3ModToggle(int32 nControllerIndex);  // src/mods/designer_menu.inc
}
void D3ModMenuUpdate();  // src/mods/designer_menu.inc

extern "C" {
// src/host/window.h
enum { D3_HOTKEY_CAMERA = 1 << 3, D3_HOTKEY_TARGET_NAME = 1 << 4, D3_HOTKEY_STICK_VIEW = 1 << 5, D3_HOTKEY_DESIGNER = 1 << 6,
       D3_HOTKEY_FREECAM = 1 << 7 };
int d3_hotkeys_take_mask(int mask);
struct d3_pad_state {
    unsigned long long buttons;
    int leftX, leftY, rightX, rightY;
    int connected;
};
enum { D3_PAD_A = 0, D3_PAD_B, D3_PAD_X, D3_PAD_Y, D3_PAD_L = 6, D3_PAD_R, D3_PAD_ZL, D3_PAD_ZR, D3_PAD_PLUS, D3_PAD_MINUS,
       D3_PAD_LEFT, D3_PAD_UP, D3_PAD_RIGHT, D3_PAD_DOWN };
void d3_input_capture(int on);
void d3_input_read_raw(struct d3_pad_state * out);
// src/gfx/metal/nvn_metal.mm
void d3_capture_next(const char * path);
unsigned d3_captures_done(void);
unsigned d3_frames_presented(void);
int d3_image_stitch(const char * out, const char * const * tiles, int cols, int rows, int outWidth, int outHeight, float gamma);
void d3_present_size(int * width, int * height);
}
void AppRenderLayerHide(int32 nFlag, BOOL bValue);  // X/Common/Game.cpp
void AppDrawFlagSet(int32 nFlag, BOOL bValue);      // X/Common/Game.cpp
BOOL AppDrawFlagIsSet(int32 nFlag);                 // X/Common/Game.cpp
BOOL AppRenderLayerIsHidden(int32 nFlag);           // X/Common/Game.cpp
enum { D3MOD_RENDERLAYER_UI = 10, D3MOD_RENDERLAYER_UI_OVERLAY = 19 };  // X/Client/Gfx/GfxCommon.h

// Where the Cheats mod's fight is (cheats.cpp); this stand-in answers when that mod is off.
__attribute__((weak)) bool D3ModFightFocus(float *)
{
    return false;
}

// Where the Cheats mod's last spawn went (cheats.cpp), likewise.
__attribute__((weak)) bool D3ModLastSpawn(float *)
{
    return false;
}

namespace {

bool sbFixedCamera;  // F5's view is on

struct FreeCamera {
    bool bOn;
    Vector3D wp;
    float flYaw, flPitch;  // radians; yaw from the world's X axis toward Y, pitch up from level
    float flFOV;           // radians, vertical
    double flLastTime;
    unsigned long long uLastButtons;
    bool bHidUI, bPaused;  // photo mode's doing, undone when the free camera stops
    Vector3D wpOrbit;      // D3_FREECAM_CENTER: the point the camera circles, how far from it,
    float flOrbitDist;     // and how fast (radians a second; 0 for still)
    float flOrbitRate;
};
FreeCamera stFree;

double sNow()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

// A stick axis as -1..1, with a dead zone.
float sAxis(int nValue)
{
    float fl = nValue / 32767.0f;
    if (fabsf(fl) < 0.15f)
    {
        return 0.0f;
    }
    return fl > 1.0f ? 1.0f : fl < -1.0f ? -1.0f : fl;
}

Vector3D sLook(const FreeCamera & c)
{
    return Vector3D(cosf(c.flPitch) * cosf(c.flYaw), cosf(c.flPitch) * sinf(c.flYaw), sinf(c.flPitch));
}

void sFreeCameraApply()
{
    PRTransform t;
    t.q.FromViewVector(sLook(stFree), cgwvZAxis, cgwvInitCameraForward, cgwvInitCameraRight, cgwvInitCameraUp);
    t.wp = stFree.wp;
    CameraState cms = CameraManagerGetCameraState(CAMERA_CURRENT);
    if (cms.aFOV != stFree.flFOV || !cms.bPerspective)
    {
        cms.bPerspective = TRUE;
        cms.aFOV = stFree.flFOV;
        cms.transform = t;
        CinematographyStaticView(cms);
    }
    CinematographyCutTo(t);
}

void sSetUIHidden(bool bHidden)
{
    AppRenderLayerHide(D3MOD_RENDERLAYER_UI, bHidden);
    AppRenderLayerHide(D3MOD_RENDERLAYER_UI_OVERLAY, bHidden);
}

// ---- Photo mode: captures of several presented frames stitched into one picture ----
//
// A photo is the free camera's view at three times the size (D3_PHOTO_TILES across and
// down): the game's own high-resolution screenshot setting (CameraManagerSetHighResScreenshotMode,
// left over from Blizzard's PC tools) narrows the projection to one tile at a time, and
// each tile is a separate frame. A map is the area around the camera seen straight down
// with no perspective, D3_MAP_SIZE world units across, one tile of D3_MAP_TILE units per
// frame. While either runs the game is paused and the HUD hidden. Pictures go to
// D3_PHOTO_DIR (default ~/Pictures/Diablo III).

enum CaptureKind { CAPTURE_NONE, CAPTURE_PHOTO, CAPTURE_MAP };
enum { D3MOD_APP_DRAW_NO_FOG_BIT = 17 };  // X/Common/Game.h

struct Capture {
    CaptureKind eKind;
    int nCols, nRows, nTile;
    int nWaitFrames;          // presented frames to let pass before the next capture
    unsigned uFrameMark;      // d3_frames_presented when the current tile was set
    unsigned uCaptureMark;    // d3_captures_done when the current tile was asked for
    bool bRequested;
    bool bWasHidden, bWasPaused, bHadNoFog;
    CameraState cmsBefore;    // the free camera's own, put back afterwards
    char szOut[1024];
    char aszTiles[256][1040];
    // map
    Vector3D wpCentre, wvRight, wvUp;
    float flTileW, flTileH, flCameraZ;
};
Capture stCapture;

int sEnvInt(const char * szName, int nDefault, int nMin, int nMax)
{
    const char * sz = getenv(szName);
    int n = sz && *sz ? atoi(sz) : nDefault;
    return n < nMin ? nMin : n > nMax ? nMax : n;
}

void sPhotoPath(char * szOut, size_t cb, const char * szKind)
{
    char szDir[900];
    const char * szEnv = getenv("D3_PHOTO_DIR");
    if (szEnv && *szEnv)
    {
        snprintf(szDir, sizeof szDir, "%s", szEnv);
    }
    else
    {
        const char * szHome = getenv("HOME");
        snprintf(szDir, sizeof szDir, "%s/Pictures", szHome ? szHome : ".");
        mkdir(szDir, 0755);
        snprintf(szDir, sizeof szDir, "%s/Pictures/Diablo III", szHome ? szHome : ".");
    }
    mkdir(szDir, 0755);
    time_t now = time(NULL);
    struct tm tmNow;
    localtime_r(&now, &tmNow);
    char szStamp[32];
    strftime(szStamp, sizeof szStamp, "%Y-%m-%d %H.%M.%S", &tmNow);
    snprintf(szOut, cb, "%s/%s %s.png", szDir, szKind, szStamp);
}

// The box around every scene of a world the client has, and how many there are.
int sWorldBox(SWorldID idSWorld, Vector3D & wpMin, Vector3D & wpMax)
{
    wpMin = Vector3D(1e9f, 1e9f, 0.0f);
    wpMax = Vector3D(-1e9f, -1e9f, 0.0f);
    int nScenes = 0;
    SceneCommonDataIterator tIterator;
    SceneCommonData * ptSCD = NULL;
    while (SceneCommonDataArrayIterate(tIterator, ptSCD, SkipHolodeckScenes))
    {
        if (ptSCD->idSWorld != idSWorld)
        {
            continue;
        }
        Vector3D wpLo = ptSCD->transformWorld.wp + ptSCD->aabbBoundsLocalLogical.wp - ptSCD->aabbBoundsLocalLogical.wvExt;
        Vector3D wpHi = ptSCD->transformWorld.wp + ptSCD->aabbBoundsLocalLogical.wp + ptSCD->aabbBoundsLocalLogical.wvExt;
        wpMin.x = fminf(wpMin.x, wpLo.x);
        wpMin.y = fminf(wpMin.y, wpLo.y);
        wpMax.x = fmaxf(wpMax.x, wpHi.x);
        wpMax.y = fmaxf(wpMax.y, wpHi.y);
        nScenes++;
    }
    return nScenes;
}

// The box around the floor of a world the hero can walk on (its scenes' nav cells that allow
// walking), with the floor's mean height in wpMin.z; 0 if none. A world's scenes often reach
// well past it: an arena on a rock island, or a pit ringed with water.
int sWalkBox(SWorldID idSWorld, Vector3D & wpMin, Vector3D & wpMax)
{
    wpMin = Vector3D(1e9f, 1e9f, 0.0f);
    wpMax = Vector3D(-1e9f, -1e9f, 0.0f);
    int nCells = 0;
    double flArea = 0.0, flZ = 0.0;
    SceneCommonDataIterator tIterator;
    SceneCommonData * ptSCD = NULL;
    while (SceneCommonDataArrayIterate(tIterator, ptSCD, SkipHolodeckScenes))
    {
        if (ptSCD->idSWorld != idSWorld || !ptSCD->ptNavZoneInst)
        {
            continue;
        }
        ScopedNavZoneDefLock tLock(ptSCD->ptNavZoneInst);
        const NavZoneDefinition * ptZone = ptSCD->ptNavZoneInst->GetZoneDef();
        if (!ptZone)
        {
            continue;
        }
        const Vector3D & wpScene = ptSCD->transformWorld.wp;
        for (uint32 i = 0; i < ptZone->uNavCellCount; i++)
        {
            const NavCell & tCell = ptZone->arNavCells[i];
            if (!(tCell.uFlags & (1 << CELL_STATIC_ALLOW_WALK)))
            {
                continue;
            }
            wpMin.x = fminf(wpMin.x, wpScene.x + tCell.tMin.x);
            wpMin.y = fminf(wpMin.y, wpScene.y + tCell.tMin.y);
            wpMax.x = fmaxf(wpMax.x, wpScene.x + tCell.tMax.x);
            wpMax.y = fmaxf(wpMax.y, wpScene.y + tCell.tMax.y);
            const double flA = (double)(tCell.tMax.x - tCell.tMin.x) * (tCell.tMax.y - tCell.tMin.y);
            flArea += flA;
            flZ += flA * (wpScene.z + (tCell.tMin.z + tCell.tMax.z) * 0.5f);
            nCells++;
        }
    }
    wpMin.z = flArea > 0.0 ? (float)(flZ / flArea) : 0.0f;
    return nCells;
}

void sCaptureSetTile()
{
    Capture & c = stCapture;
    if (c.eKind == CAPTURE_PHOTO)
    {
        // The game's tiles count rows from the bottom of the picture; ours from the top.
        int nCol = c.nTile % c.nCols, nRow = c.nTile / c.nCols;
        CameraManagerSetHighResScreenshotMode((uint32)((c.nRows - 1 - nRow) * c.nCols + nCol), (uint32)c.nCols);
        sFreeCameraApply();
    }
    else
    {
        int nCol = c.nTile % c.nCols, nRow = c.nTile / c.nCols;
        float flX = (nCol - (c.nCols - 1) * 0.5f) * c.flTileW;
        float flY = ((c.nRows - 1) * 0.5f - nRow) * c.flTileH;
        PRTransform t;
        t.q.FromViewVector(Vector3D(0.0f, 0.0f, -1.0f), c.wvUp, cgwvInitCameraForward, cgwvInitCameraRight, cgwvInitCameraUp);
        t.wp = Vector3D(c.wpCentre.x + c.wvRight.x * flX + c.wvUp.x * flY, c.wpCentre.y + c.wvRight.y * flX + c.wvUp.y * flY, c.flCameraZ);
        CameraState cms = CameraManagerGetCameraState(CAMERA_CURRENT);
        CameraStateSetOrthographic(cms, t, c.flTileH, cms.flAspectRatio, 1.0f, 2000.0f, cms.rectViewport, cms.vecScale, cms.vecProjectionTranslate);
        CinematographyStaticView(cms);
        CinematographyCutTo(t);
    }
    snprintf(c.aszTiles[c.nTile], sizeof c.aszTiles[c.nTile], "%s.tile%d.png", c.szOut, c.nTile);
    c.uFrameMark = d3_frames_presented();
    c.bRequested = false;
}

void sCaptureStart(CaptureKind eKind, const ActorCommonData & tHero)
{
    Capture & c = stCapture;
    c.eKind = eKind;
    c.nTile = 0;
    c.nWaitFrames = sEnvInt("D3_PHOTO_WAIT", 4, 2, 120);
    c.bWasHidden = AppRenderLayerIsHidden(D3MOD_RENDERLAYER_UI) != FALSE;
    c.bWasPaused = GameIsPaused() != FALSE;
    c.cmsBefore = CameraManagerGetCameraState(CAMERA_CURRENT);
    if (eKind == CAPTURE_PHOTO)
    {
        c.nCols = c.nRows = sEnvInt("D3_PHOTO_TILES", 3, 1, 8);
        sPhotoPath(c.szOut, sizeof c.szOut, "Photo");
    }
    else
    {
        CameraState cms = CameraManagerGetCameraState(CAMERA_CURRENT);
        // D3_MAP_SIZE is the area's width, "<width>x<height>" (across and up the map), or
        // "world": every scene of the hero's world, whatever the camera shows.
        const char * szSize = getenv("D3_MAP_SIZE");
        float flSizeW = (float)sEnvInt("D3_MAP_SIZE", 360, 20, 12000), flSizeH = flSizeW;
        if (const char * szX = szSize ? strchr(szSize, 'x') : NULL)
        {
            int nH = atoi(szX + 1);
            flSizeH = (float)(nH < 20 ? 20 : nH > 12000 ? 12000 : nH);
        }
        Vector3D wpWorldMin, wpWorldMax;
        bool bWholeWorld = szSize && strcmp(szSize, "world") == 0 &&
                           sWorldBox(tHero.GetWorldLocation().idSWorld, wpWorldMin, wpWorldMax) > 0;
        c.flTileH = (float)sEnvInt("D3_MAP_TILE", 60, 5, 2000);
        c.flTileW = c.flTileH * (cms.flAspectRatio > 0.1f ? cms.flAspectRatio : 16.0f / 9.0f);
        c.nCols = (int)ceilf(flSizeW / c.flTileW);
        c.nRows = (int)ceilf(flSizeH / c.flTileH);
        while (c.nCols * c.nRows > 256)
        {
            c.flTileH *= 1.25f;
            c.flTileW *= 1.25f;
            c.nCols = (int)ceilf(flSizeW / c.flTileW);
            c.nRows = (int)ceilf(flSizeH / c.flTileH);
        }
        // Square to the world (whose scenes are laid out on its axes), with the world axis
        // nearest the view's forward at the top.
        float flYaw = roundf(stFree.flYaw / (float)(M_PI / 2)) * (float)(M_PI / 2);
        // Centred where the view's middle meets the ground at the hero's height.
        float flGroundZ = tHero.GetWorldLocation().transform.wp.z;
        Vector3D wvLook = sLook(stFree);
        c.wpCentre = stFree.wp;
        if (wvLook.z < -0.2f && stFree.wp.z > flGroundZ)
        {
            float flT = (stFree.wp.z - flGroundZ) / -wvLook.z;
            c.wpCentre = Vector3D(stFree.wp.x + wvLook.x * flT, stFree.wp.y + wvLook.y * flT, flGroundZ);
        }
        c.wvUp = Vector3D(roundf(cosf(flYaw)), roundf(sinf(flYaw)), 0.0f);
        c.wvRight = Vector3D(c.wvUp.y, -c.wvUp.x, 0.0f);
        if (bWholeWorld)
        {
            float flDX = (wpWorldMax.x - wpWorldMin.x) * 1.02f, flDY = (wpWorldMax.y - wpWorldMin.y) * 1.02f;
            c.wpCentre = Vector3D((wpWorldMin.x + wpWorldMax.x) * 0.5f, (wpWorldMin.y + wpWorldMax.y) * 0.5f, flGroundZ);
            float flW = fabsf(c.wvRight.x) * flDX + fabsf(c.wvRight.y) * flDY;
            float flH = fabsf(c.wvUp.x) * flDX + fabsf(c.wvUp.y) * flDY;
            c.flTileH = fmaxf(c.flTileH, flH / 16.0f);
            c.flTileW = c.flTileH * (cms.flAspectRatio > 0.1f ? cms.flAspectRatio : 16.0f / 9.0f);
            c.nCols = (int)ceilf(flW / c.flTileW);
            c.nRows = (int)ceilf(flH / c.flTileH);
            while (c.nCols * c.nRows > 256)
            {
                c.flTileH *= 1.1f;
                c.flTileW *= 1.1f;
                c.nCols = (int)ceilf(flW / c.flTileW);
                c.nRows = (int)ceilf(flH / c.flTileH);
            }
            fprintf(stderr, "dev: map of the whole world, %.0f by %.0f\n", flW, flH);
        }
        c.flCameraZ = tHero.GetWorldLocation().transform.wp.z + (float)sEnvInt("D3_MAP_HEIGHT", 120, 10, 2000);
        sPhotoPath(c.szOut, sizeof c.szOut, "Map");
    }
    sSetUIHidden(true);
    c.bHadNoFog = AppDrawFlagIsSet(D3MOD_APP_DRAW_NO_FOG_BIT) != FALSE;
    if (eKind == CAPTURE_MAP)
    {
        AppDrawFlagSet(D3MOD_APP_DRAW_NO_FOG_BIT, TRUE);  // straight down from high up, fog would hide everything
    }
    if (!c.bWasPaused)
    {
        GamePause(TRUE);
    }
    fprintf(stderr, "dev: %s, %dx%d tiles, to %s\n", eKind == CAPTURE_PHOTO ? "photo" : "map", c.nCols, c.nRows, c.szOut);
    sCaptureSetTile();
}

void sCaptureFinish()
{
    Capture & c = stCapture;
    if (c.eKind == CAPTURE_PHOTO)
    {
        CameraManagerSetHighResScreenshotMode(0, 0);
    }
    int nWidth = 0, nHeight = 0;
    d3_present_size(&nWidth, &nHeight);
    if (nWidth <= 0 || nHeight <= 0)
    {
        nWidth = 1600;
        nHeight = 900;
    }
    long nOutW = (long)nWidth * c.nCols, nOutH = (long)nHeight * c.nRows;
    long nMax = sEnvInt("D3_PHOTO_MAX", 16384, 1024, 32768);
    if (nOutW > nMax || nOutH > nMax)
    {
        double fl = (double)nMax / (nOutW > nOutH ? nOutW : nOutH);
        nOutW = (long)(nOutW * fl);
        nOutH = (long)(nOutH * fl);
    }
    const char * apszTiles[256];
    for (int i = 0; i < c.nCols * c.nRows; i++)
    {
        apszTiles[i] = c.aszTiles[i];
    }
    // Maps are lit for play, by the hero's light and little else; D3_MAP_GAMMA (percent,
    // default 55) brightens the dark parts so the layout can be read.
    float flGamma = c.eKind == CAPTURE_MAP ? sEnvInt("D3_MAP_GAMMA", 55, 10, 300) / 100.0f : 1.0f;
    d3_image_stitch(c.szOut, apszTiles, c.nCols, c.nRows, (int)nOutW, (int)nOutH, flGamma);
    if (!getenv("D3_PHOTO_KEEP_TILES"))
    {
        for (int i = 0; i < c.nCols * c.nRows; i++)
        {
            unlink(c.aszTiles[i]);
        }
    }
    sSetUIHidden(c.bWasHidden || stFree.bHidUI);
    AppDrawFlagSet(D3MOD_APP_DRAW_NO_FOG_BIT, c.bHadNoFog);
    if (!c.bWasPaused && !stFree.bPaused)
    {
        GamePause(FALSE);
    }
    c.eKind = CAPTURE_NONE;
    CinematographyStaticView(c.cmsBefore);
    sFreeCameraApply();  // back to the free camera's own view
}

// The game's own debug render modes, as photo filters (X/Common/Game.h DebugRenderMode):
// none and grayscale. (DRM_RETRO, the Darkening of Tristram look, draws black here: its
// post effect doesn't yet work on the Metal renderer.)
void sNextFilter()
{
    static const DebugRenderMode keFilters[] = {DRM_DISABLED, DRM_GRAYSCALE};
    static const char * const kszNames[] = {"none", "grayscale"};
    const int kCount = 2;
    int n = 0;
    while (n < kCount && sgtAppGlobals.eDebugRenderMode != keFilters[n])
    {
        n++;
    }
    n = (n + 1) % kCount;
    sgtAppGlobals.eDebugRenderMode = keFilters[n];
    fprintf(stderr, "dev: filter %s\n", kszNames[n]);
}

// One step a frame: wait for the tile's frame to come round, ask for it, wait for it to be saved.
void sCaptureUpdate()
{
    Capture & c = stCapture;
    if (!c.bRequested)
    {
        if (d3_frames_presented() - c.uFrameMark >= (unsigned)c.nWaitFrames)
        {
            c.uCaptureMark = d3_captures_done();
            d3_capture_next(c.aszTiles[c.nTile]);
            c.bRequested = true;
        }
        return;
    }
    if (d3_captures_done() == c.uCaptureMark)
    {
        return;
    }
    if (++c.nTile < c.nCols * c.nRows)
    {
        sCaptureSetTile();
    }
    else
    {
        sCaptureFinish();
    }
}

// D3_FREECAM_CENTER=<distance>,<degrees down>[,<yaw degrees>[,<orbit degrees a second>]]
// starts the free camera looking at the middle of the hero's world (the box around the floor
// it can walk on, or else around its scenes) from that far away, instead of where the game's camera is: for showing a whole
// small world, such as an arena, whose heroes start at its edge. A negative distance is
// that many times the world's width. With an orbit speed the camera circles the middle on
// its own (the sticks still tilt it), for flybys. D3_FREECAM_NOFOG=1 also turns the fog off.
// D3_FULLBRIGHT=1: with the free camera, a sun over the whole world, so dungeons with no
// light of their own, which draw black away from the hero, can be mapped. Blizzard's builds
// had a debug full-bright light for this (GLOBALSNO_LIGHT_DEBUG_FULL_BRIGHT, and a slot for it
// in LightGlobals), but 2.7.7's data leaves that global unset, so the default is the editor's
// manual sun lights instead: ManualSunLightScene (20171) for the scenes and
// ManualSunLightActor (20170) for actors. D3_FULLBRIGHT=<sno>[,<sno>...] picks other lights.
void sFullBrightOn(const Vector3D & wpCentre)
{
    static bool bOn = false;
    if (bOn)
    {
        return;
    }
    bOn = true;
    const char * szList = getenv("D3_FULLBRIGHT");
    if (strcmp(szList, "1") == 0)
    {
        szList = "20171,20170";
    }
    // A light shines along its transform's z axis turned by q: half a turn about x points the
    // sun straight down (with no turn the floors stay dark).
    const Quaternion q(Vector3D(1.0f, 0.0f, 0.0f), 0.0f);
    for (const char * sz = szList; *sz; )
    {
        const SNO snoLight = (SNO)strtol(sz, NULL, 10);
        const LightID idLight = LightAdd(0, snoLight, PRTransform(q, wpCentre), 1000, RENDERCONTEXT_DEFAULT);
        fprintf(stderr, "dev: full-bright light %d (light %d)\n", (int)idLight, (int)snoLight);
        const char * szComma = strchr(sz, ',');
        if (!szComma)
        {
            break;
        }
        sz = szComma + 1;
    }
}

void sFreeCameraCentre()
{
    stFree.flOrbitRate = 0.0f;
    const char * sz = getenv("D3_FREECAM_CENTER");
    float flDist = 0.0f, flDown = 45.0f, flYawDeg = 0.0f, flOrbitDeg = 0.0f;
    int n = sz ? sscanf(sz, "%f,%f,%f,%f", &flDist, &flDown, &flYawDeg, &flOrbitDeg) : 0;
    ActorCommonData * ptHero = ACDTryToGet(LocalPlayerACDGet());
    if (n < 1 || flDist == 0.0f || !ptHero)
    {
        return;
    }
    const WorldPlace & tHero = ptHero->GetPlace();
    Vector3D wpMin, wpMax;
    int nScenes = sWorldBox(tHero.idSWorld, wpMin, wpMax);
    if (!nScenes)
    {
        return;
    }
    // Centred on the floor the hero can walk on, where the world has one.
    const char * szWhat = "world's middle";
    Vector3D wpWalkMin, wpWalkMax;
    float flFloorZ = tHero.wp.z;
    if (sWalkBox(tHero.idSWorld, wpWalkMin, wpWalkMax) > 0)
    {
        szWhat = "walkable floor's middle";
        flFloorZ = wpWalkMin.z;
        wpWalkMin.z = wpWalkMax.z = 0.0f;
        wpMin = wpWalkMin;
        wpMax = wpWalkMax;
    }
    Vector3D wpCentre((wpMin.x + wpMax.x) * 0.5f, (wpMin.y + wpMax.y) * 0.5f, flFloorZ);
    // D3_FREECAM_AT=<dx>,<dy>: the hero, moved that far along the world's x and y, instead (for
    // what the Cheats mod's spawn put near the hero).
    if (const char * szAt = getenv("D3_FREECAM_AT"))
    {
        float flAtX = 0.0f, flAtY = 0.0f, aflSpawn[3];
        if (strncmp(szAt, "spawn", 5) == 0 && D3ModLastSpawn(aflSpawn))
        {
            // spawn[,<height>]: the Cheats mod's last spawn, looking at that height above it.
            sscanf(szAt + 5, ",%f", &flAtX);
            wpCentre = Vector3D(aflSpawn[0], aflSpawn[1], aflSpawn[2] + flAtX);
            szWhat = "last spawn";
        }
        else
        {
            sscanf(szAt, "%f,%f", &flAtX, &flAtY);
            wpCentre = Vector3D(tHero.wp.x + flAtX, tHero.wp.y + flAtY, tHero.wp.z);
            szWhat = "hero";
        }
    }
    if (flDist < 0.0f)
    {
        flDist = -flDist * fmaxf(wpMax.x - wpMin.x, wpMax.y - wpMin.y);
    }
    if (n >= 3)
    {
        stFree.flYaw = flYawDeg * (float)(M_PI / 180.0);
    }
    stFree.flPitch = -flDown * (float)(M_PI / 180.0);
    Vector3D wvLook = sLook(stFree);
    stFree.wp = Vector3D(wpCentre.x - wvLook.x * flDist, wpCentre.y - wvLook.y * flDist, wpCentre.z - wvLook.z * flDist);
    stFree.wpOrbit = wpCentre;
    stFree.flOrbitDist = flDist;
    stFree.flOrbitRate = n >= 4 ? flOrbitDeg * (float)(M_PI / 180.0) : 0.0f;
    if (getenv("D3_FREECAM_NOFOG"))
    {
        AppDrawFlagSet(D3MOD_APP_DRAW_NO_FOG_BIT, TRUE);  // seen from afar, a small world's fog hides it
    }
    if (getenv("D3_FULLBRIGHT"))
    {
        sFullBrightOn(wpCentre);
    }
    fprintf(stderr, "dev: free camera on the %s (%.0f, %.0f, %.0f); its %d scenes, %.0f by %.0f\n", szWhat, wpCentre.x,
            wpCentre.y, wpCentre.z, nScenes, wpMax.x - wpMin.x, wpMax.y - wpMin.y);
}

void sFreeCameraStart()
{
    CameraState cms = CameraManagerGetCameraState(CAMERA_CURRENT);
    Vector3D wvLook = cms.transform.q.Rotate(cgwvInitCameraForward);
    stFree.wp = cms.transform.wp;
    stFree.flYaw = atan2f(wvLook.y, wvLook.x);
    stFree.flPitch = asinf(wvLook.z < -1.0f ? -1.0f : wvLook.z > 1.0f ? 1.0f : wvLook.z);
    stFree.flFOV = cms.bPerspective && cms.aFOV > 0.05f ? cms.aFOV : 0.8f;
    stFree.flLastTime = sNow();
    stFree.uLastButtons = ~0ull;  // buttons held when it starts do nothing until let go
    stFree.bHidUI = stFree.bPaused = false;
    stFree.bOn = true;
    sbFixedCamera = false;
    sFreeCameraCentre();
    CinematographyStaticView(cms);
    d3_input_capture(1);
    sFreeCameraApply();
}

void sFreeCameraStop()
{
    if (stCapture.eKind != CAPTURE_NONE)
    {
        sCaptureFinish();
    }
    if (stFree.bHidUI)
    {
        sSetUIHidden(false);
    }
    if (stFree.bPaused)
    {
        GamePause(FALSE);
    }
    if (sgtAppGlobals.eDebugRenderMode == DRM_GRAYSCALE)
    {
        sgtAppGlobals.eDebugRenderMode = DRM_DISABLED;  // the filter is photo mode's
    }
    stFree.bHidUI = stFree.bPaused = false;
    stFree.bOn = false;
    d3_input_capture(0);
    CinematographyFixedView(LocalPlayerRActorGet());
    CinematographyResetCameras();
}

void sFreeCameraUpdate()
{
    double flNow = sNow();
    float flDt = (float)(flNow - stFree.flLastTime);
    stFree.flLastTime = flNow;
    if (flDt > 0.1f)
    {
        flDt = 0.1f;  // after a hitch, don't jump
    }

    d3_pad_state pad;
    d3_input_read_raw(&pad);
    unsigned long long uPressed = pad.buttons & ~stFree.uLastButtons;
    stFree.uLastButtons = pad.buttons;
    if (stCapture.eKind != CAPTURE_NONE)
    {
        sCaptureUpdate();  // the camera stays put until the picture is done
        return;
    }
    if ((uPressed >> D3_PAD_X) & 1)
    {
        stFree.bHidUI = !stFree.bHidUI;
        sSetUIHidden(stFree.bHidUI);
        fprintf(stderr, "dev: HUD %s\n", stFree.bHidUI ? "hidden" : "shown");
    }
    if ((uPressed >> D3_PAD_LEFT) & 1 || (uPressed >> D3_PAD_RIGHT) & 1)
    {
        sNextFilter();
    }
    if ((uPressed >> D3_PAD_PLUS) & 1)
    {
        stFree.bPaused = !stFree.bPaused;
        GamePause(stFree.bPaused);
        fprintf(stderr, "dev: game %s\n", stFree.bPaused ? "paused" : "running");
    }
    ActorCommonData * ptHero = ACDTryToGet(LocalPlayerACDGet());
    if (((uPressed >> D3_PAD_Y) & 1) && ptHero)
    {
        sCaptureStart(CAPTURE_PHOTO, *ptHero);
        return;
    }
    if (((uPressed >> D3_PAD_MINUS) & 1) && ptHero)
    {
        sCaptureStart(CAPTURE_MAP, *ptHero);
        return;
    }
    const float kTurn = 1.8f;    // radians a second at full stick
    const float kSpeed = 30.0f;  // world units a second at full stick (the hero walks about 20)
    float flSpeed = kSpeed * ((pad.buttons >> D3_PAD_A) & 1 ? 4.0f : (pad.buttons >> D3_PAD_B) & 1 ? 0.25f : 1.0f);
    float flZoom = ((pad.buttons >> D3_PAD_UP) & 1 ? -1.0f : 0.0f) + ((pad.buttons >> D3_PAD_DOWN) & 1 ? 1.0f : 0.0f);
    stFree.flFOV *= expf(flZoom * 0.8f * flDt);  // up narrows the view (zooms in), down widens it
    stFree.flFOV = stFree.flFOV < 0.1f ? 0.1f : stFree.flFOV > 2.2f ? 2.2f : stFree.flFOV;

    stFree.flYaw -= sAxis(pad.rightX) * kTurn * flDt;
    stFree.flPitch += sAxis(pad.rightY) * kTurn * flDt;
    stFree.flPitch = stFree.flPitch > 1.5f ? 1.5f : stFree.flPitch < -1.5f ? -1.5f : stFree.flPitch;

    Vector3D wvLook = sLook(stFree);
    Vector3D wvRight(sinf(stFree.flYaw), -cosf(stFree.flYaw), 0.0f);
    float flForward = sAxis(pad.leftY) * flSpeed * flDt;
    float flSide = sAxis(pad.leftX) * flSpeed * flDt;
    float flUp = 0.0f;
    if ((pad.buttons >> D3_PAD_R) & 1 || (pad.buttons >> D3_PAD_ZR) & 1)
    {
        flUp += flSpeed * flDt;
    }
    if ((pad.buttons >> D3_PAD_L) & 1 || (pad.buttons >> D3_PAD_ZL) & 1)
    {
        flUp -= flSpeed * flDt;
    }
    stFree.wp.x += wvLook.x * flForward + wvRight.x * flSide;
    stFree.wp.y += wvLook.y * flForward + wvRight.y * flSide;
    stFree.wp.z += wvLook.z * flForward + flUp;
    // D3_FREECAM_FOLLOW=fight: the orbit's centre drifts after the Cheats mod's fight.
    static const bool bFollow = getenv("D3_FREECAM_FOLLOW") && strcmp(getenv("D3_FREECAM_FOLLOW"), "fight") == 0;
    float aflFocus[3];
    if (bFollow && D3ModFightFocus(aflFocus))
    {
        float flK = fminf(1.0f, flDt * 1.5f);
        stFree.wpOrbit.x += (aflFocus[0] - stFree.wpOrbit.x) * flK;
        stFree.wpOrbit.y += (aflFocus[1] - stFree.wpOrbit.y) * flK;
        stFree.wpOrbit.z += (aflFocus[2] + 4.0f - stFree.wpOrbit.z) * flK;
    }
    if (stFree.flOrbitRate != 0.0f || bFollow)
    {
        stFree.flYaw += stFree.flOrbitRate * flDt;
        wvLook = sLook(stFree);
        stFree.wp = Vector3D(stFree.wpOrbit.x - wvLook.x * stFree.flOrbitDist, stFree.wpOrbit.y - wvLook.y * stFree.flOrbitDist,
                             stFree.wpOrbit.z - wvLook.z * stFree.flOrbitDist);
    }
    sFreeCameraApply();
}

}  // namespace

bool D3ModPhotoPlainColor()  // asked by PostFX.cpp, on the render thread
{
    return stCapture.eKind != CAPTURE_NONE;
}

// Cutscene.cpp; Cutscene.h does not declare it.
void CutscenePlayActCutscene(const Act eAct, const BOOL fUseNoLogoVersion, void (*pfnOnFinishedCallback)(),
                             int32 nControllerIndex);

void D3ModDevToolsUpdate()
{
    void D3ModPresenceUpdate();  // src/mods/presence.cpp
    D3ModPresenceUpdate();
    // F8, the Mods menu, opens anywhere.
    if (d3_hotkeys_take_mask(D3_HOTKEY_DESIGNER))
    {
        if (D3ModHideoutBuilderOn && D3ModHideoutBuilderOn())
        {
            D3ModHideoutBuilderClose();
        }
        UIConsoleDesignerMenu::D3ModToggle(0);
    }
    D3ModMenuUpdate();
    // The rest in a game only, with the dev_tools setting on; a key pressed before a game
    // waits for one.
    ActorCommonData * ptACD = CGameIsValid() ? ACDTryToGet(LocalPlayerACDGet()) : NULL;
    if (D3ModHideoutBuilderUpdate && !stFree.bOn && D3ModHideoutBuilderUpdate(ptACD != NULL))
    {
        d3_hotkeys_take_mask(D3_HOTKEY_CAMERA | D3_HOTKEY_FREECAM);  // it has the camera
        return;
    }
    // D3_CUTSCENE=<act, 1 to 5> plays that act's cinematic once the hero is first in a game
    // (for checking cutscenes at other frame rates). Only the act the hero is in works: each
    // act's films are in an archive of its own (<locale>_Act<n>Cutscene.cpk) that the game
    // opens only in that act, so another act's film is dropped as it fails to open.
    static bool bCutscenePlayed = false;
    Player * ptPrimary = ptACD ? LocalPlayerGetPrimary() : NULL;
    if (ptPrimary && !bCutscenePlayed && getenv("D3_CUTSCENE"))
    {
        bCutscenePlayed = true;
        const int nAct = atoi(getenv("D3_CUTSCENE"));
        if (nAct >= 1 && nAct <= 5)
        {
            CutscenePlayActCutscene((Act)(nAct - 1), FALSE, NULL, ptPrimary->nControllerIndex);
            fprintf(stderr, "dev: playing act %d's cinematic\n", nAct);
        }
    }
    if (!ptACD)
    {
        if (stFree.bOn)
        {
            stFree.bOn = false;  // the game ended: give the controller back
            stCapture.eKind = CAPTURE_NONE;
            d3_input_capture(0);
        }
        return;
    }
    int keys = d3_hotkeys_take_mask(D3_HOTKEY_CAMERA | D3_HOTKEY_TARGET_NAME | D3_HOTKEY_STICK_VIEW | D3_HOTKEY_FREECAM);
    if (!d3_mod_on("dev_tools"))
    {
        keys = 0;
        if (stFree.bOn)
        {
            sFreeCameraStop();  // the Mods menu turned the tools off
        }
    }
    if (keys & D3_HOTKEY_FREECAM)
    {
        if (!stFree.bOn)
        {
            sFreeCameraStart();
        }
        else
        {
            sFreeCameraStop();
        }
        fprintf(stderr, "dev: free camera %s\n", stFree.bOn ? "on" : "off");
    }
    else if (stFree.bOn)
    {
        sFreeCameraUpdate();
    }
    if (keys & D3_HOTKEY_CAMERA)
    {
        // As ClientMessageReceive.cpp's sSetScreenshotView: front (1), then back to the game (3).
        bool & bFixed = sbFixedCamera;
        if (stFree.bOn)
        {
            sFreeCameraStop();  // the screenshot camera replaces the free one
            bFixed = false;
        }
        if (!bFixed)
        {
            CinematographyCutToStaticView(GlobalSNOGet(GLOBALSNO_OBSERVER_SCREENSHOT_FRONT), ptACD->GetWorldLocation().transform.wp);
        }
        else
        {
            CinematographyFixedView(LocalPlayerRActorGet());
            CinematographyResetCameras();
        }
        bFixed = !bFixed;
        fprintf(stderr, "dev: screenshot camera %s\n", bFixed ? "on" : "off");
    }
    if (keys & D3_HOTKEY_TARGET_NAME)
    {
        Console::ToggleTargetName();
        fprintf(stderr, "dev: target name toggled\n");
    }
    if (keys & D3_HOTKEY_STICK_VIEW)
    {
        Console::ToggleControllerDebugView();
        fprintf(stderr, "dev: controller view toggled\n");
    }
}
