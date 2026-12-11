// The Loose Files mod (D3_MOD_LOOSE_FILES): game data files read from a folder instead of
// the archives, so data made outside the game (tools/port10 converts the PvP arenas of the
// 1.0 PC release) can replace the game's own files or add new ones.
//
// The folder is <save folder>/loose, or D3_SNO_DIR when that is set. In it, a file is found
// by its group's folder name and its SNO number: Worlds/102100.wrl, Scene/100826.scn,
// Appearance/100823.app. Most groups keep only a hash of each file's name in the game's file
// list (CoreTOC.dat), so the number is what is matched; for the groups that keep names
// (sSNOGroupNeedsName in SNOFiles.cpp) <Group>/<name><ext> is tried as well. A copy for the
// game's language, <Group>/<locale>/<sno><ext> (Font/enUS/72350.fnt), is taken first: the
// game's localized copies of a file share its number (each language's fonts do), so a file
// meant for one language goes there.
//
// A file whose number is already in the game's list replaces the game's copy. A new number
// must also be named in the folder's index.txt, one file per line:
//
//     <group number> <SNO number> <name>
//
// for example "48 102100 PvP_Butcher_Arena_01". The name may hold spaces; lines starting
// with # are skipped. Those files are added to the game's list once it is read, as the
// game's own hotfix lists add theirs, so they can be found by number and by name (a world
// named in D3_LOAD_WORLD, say).
//
// D3_DUMP_TYPES=<file>, with the mod on, writes every type descriptor the game registers to
// <file> as JSON and quits once the file list is read. tools/port10 reads the layouts of
// 2.7.7's data files from it.
//
// D3_LOOSE_LOG=1 prints each file the game opens from the folder.
//
// Text: strings.txt in the folder gives string-list entries, one per line,
//
//     <StringList SNO number>\t<label>\t<text>
//
// for example "52021\tMyMonster\tCinder Wisp" (\n, \t and \\ in the text stand for a new
// line, a tab and a backslash). They are found before the game's own, whether or not the list
// has the label, so a new name needs no copy of the whole list. strings.<locale>.txt
// (strings.frFR.txt) has the game's language's own and is taken first. Read once, when the
// file list is read.
//
// Pictures: icons.txt gives pictures the game looks up by handle (an item's inventory icon,
// ActorDefinition.tInvImages), one per line,
//
//     <collection> <image handle> <Textures SNO number> <frame>
//
// (spaces or tabs between them), collection 0 for item icons (2DInventory), 1 the map's, 2 the interface's; the frame is an
// index into the texture's frames (TextureDefinition.ptFrame). They are found before the
// game's own (src/mods/controller_icons.cpp, D3ModIconsImage, asks D3ModLooseImage).
//
// The brawler in New Tristram (PVP_Dueling_NPC) sends heroes to the dueling world,
// PVP_Duel_Small. When the folder has ported 1.0 arenas, he sends them to those instead,
// taking each in turn from a random one: the arenas arenas.txt marks with 1 (tools/port10
// leaves the unfinished ones out), or, without arenas.txt, every world index.txt adds whose
// name starts with PvP_. D3_DUEL_ARENA=<world name> picks one, and D3_DUEL_ARENA=off keeps
// the game's own world. The arenas are built from PVP_Duel_Small (tools/port10/world.py),
// so they keep its dueling flag and its level area, whose script turns dueling on as a
// hero enters. That area is called Scorched Chapel; in an arena arenas.txt names, the
// area's name is the arena's instead (D3ModLooseString, through the shared string hook).
//
// The decomp's SNOFiles.cpp is patched to ask D3ModSnoOverride for every file it opens,
// SNOTOC.cpp to call D3ModLooseRegister once the game's file list is read, Prefetch.cpp
// to load folder files through D3ModSnoLoadLoose instead of queueing an archive read (which
// would find nothing), and to ask D3ModSnoIsLoose before it reports a file as not loaded,
// and ScriptUtil.cpp's PlayerWarpToWorld to ask D3ModDuelWorld where a warp goes. Sound
// files, which the game opens by path (a bank's samples are files beside it,
// SoundBank/<bank>/0000.ogg), are found through d3_loose_sound_path.
#include "X/Common/Definitions/Definitions.h"
#include "X/Common/Game.h"
#include "X/Common/GlobalSNO.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOGroups.h"
#include "X/Sigma/Files/XFiles.h"
#include "X/Sigma/UnicodeText.h"
#include "X/Sigma/TypeDescriptor/TypeDescriptor.h"
#include "X/Sigma/TypeDescriptor/TypeDescriptorField.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include <atomic>
#include <deque>
#include <thread>
#include <chrono>
#include <mutex>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" const char * d3_save_dir(void);                             // src/nn/fs/fs.cpp
extern "C" void d3_fs_mount(const char * name, const char * folder);  // src/nn/fs/fs.cpp
extern "C" void d3_sound_set_loose_lookup(const char * (*lookup)(const char *));  // src/audio/fmod_host.cpp
extern "C" const char * d3_loose_sound_path(const char * szPath);
extern "C" void d3_fs_set_header_fixup(bool (*fixup)(const char *, unsigned char[16]));  // src/nn/fs/fs.cpp
extern "C" void d3_fs_keep_small_files(const char * folder, const char * suffix, long long maxFile, long long maxAll);  // src/nn/fs/fs.cpp
static bool sLoosePs4Header(const char * szPath, unsigned char aHeader[16]);
extern "C" int d3_fs_list_files(const char * folder, void (*found)(const char * relative, void * context), void * context);  // src/nn/fs/fs.cpp
extern "C" int d3_pack_find(const char * path, int * fd, long long * offset, long long * size);  // src/host/pack.h
LPCSTR SNOGroupGetName(const SNOGroup snoGroup);                      // X/Common/SNO/SNOGroups.cpp
LPCSTR SNOGetGroupExtension(SNOGroup snoGroup);                       // X/Common/SNO/SNOGroups.cpp
const SNOGroupInfo * SNOGroupGetInfo(const SNOGroup snoGroup);        // X/Common/SNO/SNOGroups.cpp
SNOGroup SNOGroupGetByName(LPCSTR szName);                            // X/Common/SNO/SNOGroups.cpp
void SNOFileAddEntry(SNOTOC::TOCType eType, const SNOGroup snoGroup, const uint32 uGuid, LPCSTR szFileNameNoExtension);  // X/Common/SNO/SNOFiles.cpp

// The loose folder, mounted for the game's file code as "d3loose:". Empty if it does not exist.
static const std::string & sLooseFolder()
{
    static std::string * spFolder;
    if (!spFolder)
    {
        const char * szEnv = getenv("D3_SNO_DIR");
        spFolder = new std::string(szEnv && *szEnv ? szEnv : std::string(d3_save_dir()) + "/loose");
        struct stat st;
        if (stat(spFolder->c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
        {
            spFolder->clear();
        }
        else
        {
            d3_fs_mount("d3loose", spFolder->c_str());
            d3_sound_set_loose_lookup(d3_loose_sound_path);
            d3_fs_set_header_fixup(sLoosePs4Header);
            // The sound banks (SoundBank/*.sbk, about 300 bytes each; the sounds are in the
            // folders below) are opened by the game for every sound group a new area brings, on
            // its own thread, only to read a header: over a hundred opens in one frame. They are
            // read into memory once, in the background, and opened from there.
            d3_fs_keep_small_files("d3loose:/SoundBank", ".sbk", 64 << 10, 32ll << 20);
        }
    }
    return *spFolder;
}

// A path in the folder as sLooseHas keys it: '/' between names, and without case on Windows and
// macOS, whose drives usually ignore it.
static std::string sLooseKey(std::string sPath)
{
    for (char & c : sPath)
    {
        if (c == '\\')
        {
            c = '/';
        }
#if defined(_WIN32) || defined(__APPLE__)
        else if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
#endif
    }
    return sPath;
}

// The files on disk in the folder, listed once: the game asks about thousands of files that the
// folder does not have, and asking the system each time (stat) cost tens of milliseconds at
// each new area on Windows. The folder does not change while the game runs.
static void sLooseListed(const char * szRelative, void * pContext)
{
    static_cast<std::unordered_set<std::string> *>(pContext)->insert(sLooseKey(szRelative));
}

static const std::unordered_set<std::string> & sLooseDiskFiles()
{
    static std::unordered_set<std::string> * spFiles;
    static std::once_flag tOnce;
    std::call_once(tOnce, [] {
        std::unordered_set<std::string> * pFiles = new std::unordered_set<std::string>;
        const std::string & sFolder = sLooseFolder();
        if (!sFolder.empty())
        {
            d3_fs_list_files(sFolder.c_str(), sLooseListed, pFiles);
        }
        spFiles = pFiles;
    });
    return *spFiles;
}

// Whether the folder has a file, in its archive (data.d3pack, src/host/pack.h) or on disk.
static bool sLooseHas(const std::string & sFull)
{
    int fd;
    long long llOffset, llSize;
    if (d3_pack_find(sFull.c_str(), &fd, &llOffset, &llSize))
    {
        return true;
    }
    const std::string & sFolder = sLooseFolder();
    if (!sFolder.empty() && sFull.size() > sFolder.size() + 1 && sFull.compare(0, sFolder.size(), sFolder) == 0 &&
        sFull[sFolder.size()] == '/')
    {
        return sLooseDiskFiles().count(sLooseKey(sFull.substr(sFolder.size() + 1))) != 0;
    }
    struct stat st;
    return stat(sFull.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

// <Group>/<locale>/<sno><ext> for the game's language, or <Group>/<sno><ext>, whichever the
// folder has (the first when both), relative to the folder; false when neither.
static bool sLooseFind(int32 snoGroup, uint32 uGuid, char * szFile, size_t nSize)
{
    const std::string & sFolder = sLooseFolder();
    if (sFolder.empty())
    {
        return false;
    }
    snprintf(szFile, nSize, "%s/%s/%u%s", SNOGroupGetName(snoGroup), XLocaleToString(UnicodeText::GetCurrentLocale()), uGuid,
             SNOGetGroupExtension(snoGroup));
    if (sLooseHas(sFolder + "/" + szFile))
    {
        return true;
    }
    snprintf(szFile, nSize, "%s/%u%s", SNOGroupGetName(snoGroup), uGuid, SNOGetGroupExtension(snoGroup));
    return sLooseHas(sFolder + "/" + szFile);
}

// The hideout's files (src/mods/hideout.cpp), which that mod makes as the game starts.
const char * D3ModHideoutFile(int32 snoGroup, uint32 uGuid);
void D3ModHideoutRegister();

BOOL D3ModSnoOverride(int32 snoGroup, uint32 uGuid, LPCSTR szName, FileReference & tRef)
{
    if (const char * szHideout = D3ModHideoutFile(snoGroup, uGuid))
    {
        FileReferenceInit(tRef, szHideout);
        return TRUE;
    }
    const std::string & sFolder = sLooseFolder();
    if (sFolder.empty())
    {
        return FALSE;
    }
    char szFile[512];
    for (int i = 0; i < 2; ++i)
    {
        if (i == 0)
        {
            if (!sLooseFind(snoGroup, uGuid, szFile, sizeof szFile))
            {
                continue;
            }
        }
        else if (szName && *szName)
        {
            snprintf(szFile, sizeof szFile, "%s/%s%s", SNOGroupGetName(snoGroup), szName, SNOGetGroupExtension(snoGroup));
        }
        else
        {
            break;
        }
        if (!sLooseHas(sFolder + "/" + szFile))
        {
            continue;
        }
        char szPath[600];
        snprintf(szPath, sizeof szPath, "d3loose:/%s", szFile);
        static const char * szLog = getenv("D3_LOOSE_LOG");
        if (szLog && *szLog)
        {
            fprintf(stderr, "loose: %s\n", szFile);
        }
        FileReferenceInit(tRef, szPath);
        return TRUE;
    }
    return FALSE;
}

// PS4 data files. The PS4 release's SNO files share the Switch's layout in most groups; only
// the 16-byte header differs: dwVersion is the group's PS4 version (SNOGroups.cpp keeps both),
// usually one below the Switch's, and the asset version and XML hash are 0. The game reads a
// file whose version is below its group's as missing and uses fallback data
// (Definitions.cpp), so a PS4 file in the folder, <Group>/<sno><ext>, is given the Switch's
// version as it is opened (the file itself is not changed). Groups whose bodies differ on the
// PS4 are left alone; they need converting first. Sound banks are not among them: a bank's
// definition (.sbk) has the Switch's layout, and its samples (.fsb, ATRAC9 on the PS4) are read
// by path and decoded by the sound host itself (src/audio/atrac9_bank.cpp).
// Gives a PS4 header (adwHeader, as on disk) the version the game reads for its group, or
// returns false when it is not a PS4 header of a group whose bodies are the same as the
// Switch's. bConverted: the file is the PS4 pack's (the folder's), already in the layout the
// game reads, so its group's version is given whatever the group; the pack's --no-switch mode
// leaves the PS4's headers as they are for this.
static bool sPs4Version(SNOGroup snoGroup, uint32 adwHeader[4], const char * szWhat, bool bConverted = false)
{
    if (snoGroup == SNOGROUP_NONE)
    {
        return false;
    }
    switch (bConverted ? SNOGROUP_NONE : snoGroup)
    {
    case APPEARANCE_SNO:  // models
    case PARTICLE_SNO:
    case SHADER_SNO:
    case TEXTURE_SNO:
    case MATERIAL_SNO:
    case FONT_SNO:
    case UI_SNO:
        return false;
    default:
        break;
    }
    const SNOGroupInfo * ptInfo = SNOGroupGetInfo(snoGroup);
    if (!ptInfo)
    {
        return false;
    }
    uint32 dwPs4 = ptInfo->tVersions.dwVersions[SIGMAPLATFORM_PS4];
    uint32 dwOurs = ptInfo->tVersions.GetVersion(SIGMAPLATFORM_UNKNOWN);
    static const char * szLog = getenv("D3_LOOSE_LOG");
    if (adwHeader[1] != dwPs4 || dwPs4 == dwOurs)
    {
        if (szLog && *szLog && adwHeader[1] != dwOurs)
        {
            fprintf(stderr, "loose: %s (%s) has version %u; the game reads %u, the PS4 %u\n", szWhat, SNOGroupGetName(snoGroup), adwHeader[1], dwOurs, dwPs4);
        }
        return false;
    }
    adwHeader[1] = dwOurs;
    static std::atomic<int> snCount{0};
    if (++snCount == 1 || (szLog && *szLog))
    {
        fprintf(stderr, "loose: %s (%s) is a PS4 file; read as version %u (from %u)\n", szWhat, SNOGroupGetName(snoGroup), dwOurs, dwPs4);
    }
    return true;
}

static bool sLoosePs4Header(const char * szPath, unsigned char aHeader[16])
{
    if (strncmp(szPath, "d3loose:", 8) != 0)
    {
        return false;
    }
    uint32 adwHeader[4];
    memcpy(adwHeader, aHeader, sizeof adwHeader);
    if (adwHeader[0] != 0xDEADBEEF)
    {
        return false;
    }
    const char * szGroup = szPath + 8;
    while (*szGroup == '/')
    {
        szGroup++;
    }
    const char * szSlash = strchr(szGroup, '/');
    if (!szSlash || szSlash - szGroup >= 32)
    {
        return false;
    }
    char szName[32];
    memcpy(szName, szGroup, szSlash - szGroup);
    szName[szSlash - szGroup] = 0;
    if (!sPs4Version(SNOGroupGetByName(szName), adwHeader, szPath, true))
    {
        return false;
    }
    memcpy(aHeader, adwHeader, sizeof adwHeader);
    return true;
}

// The same for a file the game reads from its archives, which are the PS4's when it runs from
// the PS4's data alone (D3_GAME_DIR holding the PS4's CPKs; tools/ps4/ps4game.py). Called
// with the header as it is on disk, before the game takes it in (SNOFiles.cpp, patched).
// The Switch's archives have a few old files too, which the game is to go on reading as missing.
static std::atomic<bool> sbSwitchArchives{false};

void D3ModSnoArchiveHeader(int32 snoGroup, void * pHeader)
{
    if (sbSwitchArchives)
    {
        return;
    }
    uint32 adwHeader[4];
    memcpy(adwHeader, pHeader, sizeof adwHeader);
    if (adwHeader[0] == 0xDEADBEEF && sPs4Version(static_cast<SNOGroup>(snoGroup), adwHeader, "an archive's file"))
    {
        memcpy(pHeader, adwHeader, sizeof adwHeader);
    }
}

// A sound file the game opens by path rather than by SNO (a bank's samples, such as
// SoundBank\<bank>\0000.ogg): the full path of the folder's copy, or null when it has none.
// The FMOD stand-in (src/audio/fmod_host.cpp) asks it once the folder is mounted and reads
// the file itself, as the game's own FMOD file callback opens only files in the archives.
extern "C" const char * d3_loose_sound_path(const char * szPath)
{
    const std::string & sFolder = sLooseFolder();
    if (sFolder.empty() || !szPath || !*szPath)
    {
        return nullptr;
    }
    std::string sFile(szPath);
    for (char & c : sFile)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    // The game's language's copy first, SoundBank/<locale>/<bank>/0000.fsb (its voices: the PS4
    // pack converts each language's, tools/ps4/ps4pack.py bank_sets), then the shared one.
    std::string sFull;
    size_t uSlash = sFile.find('/');
    if (uSlash != std::string::npos)
    {
        sFull = sFolder + "/" + sFile.substr(0, uSlash) + "/" + XLocaleToString(UnicodeText::GetCurrentLocale()) +
                sFile.substr(uSlash);
    }
    if (sFull.empty() || !sLooseHas(sFull))
    {
        sFull = sFolder + "/" + sFile;
    }
    if (!sLooseHas(sFull))
    {
        return nullptr;
    }
    static thread_local char szOut[1200];
    snprintf(szOut, sizeof szOut, "%s", sFull.c_str());
    static const char * szLog = getenv("D3_LOOSE_LOG");
    if (szLog && *szLog)
    {
        fprintf(stderr, "loose: %s\n", sFull.c_str() + sFolder.size() + 1);   // the copy taken
    }
    return szOut;
}

// A file the game opens by path through its own file code, not by SNO (a cutscene,
// Data_D3\Locale\enUS\Cutscenes\<name>.ogv, which the PS4 pack replaces: tools/ps4): the
// folder's copy as a "d3loose:" path, or null when it has none. Cutscene.cpp's AsyncReader
// is patched to ask before it opens one.
extern "C" LPCSTR D3ModLooseFile(LPCSTR szPath)
{
    const std::string & sFolder = sLooseFolder();
    if (sFolder.empty() || !szPath || !*szPath)
    {
        return nullptr;
    }
    std::string sFile(szPath);
    size_t uColon = sFile.find(':');
    if (uColon != std::string::npos)
    {
        sFile.erase(0, uColon + 1);
    }
    for (char & c : sFile)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    while (!sFile.empty() && sFile[0] == '/')
    {
        sFile.erase(0, 1);
    }
    if (sFile.empty() || !sLooseHas(sFolder + "/" + sFile))
    {
        return nullptr;
    }
    static thread_local char szOut[1200];
    snprintf(szOut, sizeof szOut, "d3loose:/%s", sFile.c_str());
    static const char * szLog = getenv("D3_LOOSE_LOG");
    if (szLog && *szLog)
    {
        fprintf(stderr, "loose: %s\n", sFile.c_str());
    }
    return szOut;
}

// What is known of each <Group>/<sno><ext>: whether it is in the folder, and whether the
// prefetcher has had it loaded. Asked from several threads and often.
struct LooseState
{
    bool bLoose;
    bool bTried;
    bool bFailed;           // it was tried and did not load
    bool bReading;          // being read ahead; loaded by D3ModLooseUpdate once read
};
static std::mutex sLooseMutex;
static std::unordered_map<uint64_t, LooseState> sLooseKnown;

static LooseState & sLooseStateLocked(int32 snoGroup, uint32 uGuid)
{
    uint64_t uKey = (static_cast<uint64_t>(static_cast<uint32>(snoGroup)) << 32) | uGuid;
    auto it = sLooseKnown.find(uKey);
    if (it != sLooseKnown.end())
    {
        return it->second;
    }
    char szFile[512];
    bool bLoose = D3ModHideoutFile(snoGroup, uGuid) || sLooseFind(snoGroup, uGuid, szFile, sizeof szFile);
    return sLooseKnown[uKey] = LooseState{bLoose, false, false, false};
}

// A file the hideout's builder has just written (src/mods/hideout.cpp) may have been asked for
// before it was there.
void D3ModLooseForget(int32 snoGroup, uint32 uGuid)
{
    std::lock_guard<std::mutex> tLock(sLooseMutex);
    sLooseKnown.erase((static_cast<uint64_t>(static_cast<uint32>(snoGroup)) << 32) | uGuid);
}

extern "C" void d3_fs_preload(const char * path);       // src/nn/fs/fs.cpp
extern "C" int d3_fs_preloaded(const char * path);
extern "C" void d3_fs_preload_wait(const char * path);
extern "C" void d3_fs_preload_drop(const char * path);
extern "C" int d3_fs_preload_begun(const char * path);

// Loads a file of the folder now, on the calling thread (its bytes come from memory when it was
// read ahead), and notes whether it loaded.
static void sLooseLoadNow(int32 snoGroup, uint32 uGuid)
{
    bool bLoaded = false;
    const auto tStart = std::chrono::steady_clock::now();
    GroupDefinition * ptGroupDef = GameDefinitionGet((SNOGroup)snoGroup);
    if (ptGroupDef)
    {
        void * lpDef = const_cast<void *>(ptGroupDef->LockR((SNO)uGuid, TRUE));
        if (lpDef)
        {
            ptGroupDef->UnlockR(lpDef);
            bLoaded = true;
        }
    }
    // A load long enough to show as a hitch is named in the log (issue #162: hitches entering
    // an area on a Steam Deck).
    const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
    if (flMs >= 12.0)
    {
        char szFile[512];
        const bool bFound = sLooseFind(snoGroup, uGuid, szFile, sizeof szFile);
        fprintf(stderr, "loose: loading %s took %.0f ms\n", bFound ? szFile : "a file", flMs);
    }
    std::lock_guard<std::mutex> tLock(sLooseMutex);
    LooseState & tState = sLooseStateLocked(snoGroup, uGuid);
    tState.bTried = true;
    tState.bFailed = !bLoaded;
    tState.bReading = false;
}

// Files read ahead, waiting for D3ModLooseUpdate to load them.
struct LoosePending
{
    int32 snoGroup;
    uint32 uGuid;
    std::string sPath;
};
static std::deque<LoosePending> sLoosePending;

// The prefetcher reads only from the archives (X/Client/Prefetch.cpp). It is patched to call
// this first, and the call returns TRUE when the file is in the folder (the prefetcher then
// leaves it alone). The game reads its own files on a loader thread and loads them on the
// main thread a little each frame (Prefetch::Update); a file of the folder is likewise read
// on a thread of its own (d3_fs_preload) and loaded by D3ModLooseUpdate, from Prefetch::Update,
// once its bytes are in memory. Meanwhile the prefetcher reports it as loading
// (D3ModSnoIsLooseReading). D3_LOOSE_READ_AHEAD=0 loads it here at once, as before.
BOOL D3ModSnoLoadLoose(int32 snoGroup, uint32 uGuid)
{
    static const char * szAhead = getenv("D3_LOOSE_READ_AHEAD");
    static const bool bAhead = !(szAhead && strcmp(szAhead, "0") == 0);
    std::string sPath;
    {
        std::lock_guard<std::mutex> tLock(sLooseMutex);
        LooseState & tState = sLooseStateLocked(snoGroup, uGuid);
        if (!tState.bLoose)
        {
            return FALSE;
        }
        if (tState.bReading)
        {
            return TRUE;
        }
        char szFile[512];
        if (bAhead && !D3ModHideoutFile(snoGroup, uGuid) && sLooseFind(snoGroup, uGuid, szFile, sizeof szFile))
        {
            sPath = std::string("d3loose:/") + szFile;
            tState.bReading = true;
            sLoosePending.push_back(LoosePending{snoGroup, uGuid, sPath});
        }
        else
        {
            tState.bTried = true;
        }
    }
    if (!sPath.empty())
    {
        d3_fs_preload(sPath.c_str());
        return TRUE;
    }
    sLooseLoadNow(snoGroup, uGuid);
    return TRUE;
}

// From Prefetch::Update (patched): loads the files read ahead whose bytes are in memory, for
// at most 2 ms a call in play. nMode 2: the game is waiting on its loads (a loading screen,
// Prefetch::BeginActiveWait), and sleeps between calls: for up to 33 ms a call. nMode 1
// (Prefetch::BlockUntilPriorityIdle, on arriving after a warp) is the same: that loop waits
// only on the game's own archive reads, and loading every file of the folder still waiting
// there at once froze an arrival for 0.8 s. The game's waits on a file of the folder (its
// status reads LOADING) still finish it.
// Files already read are loaded first, in any order (the game waits on the whole set, and a
// file being read can take a while on a cold drive). Waiting, with none read: the first file
// in order is read here if no thread has begun it; if one has, the call returns rather than
// wait, and the game calls again after its sleep.
void D3ModLooseUpdate(BOOL nMode)
{
    const bool bWaiting = nMode == 1 || nMode == 2;
    int nLoaded = 0;
    const auto tLimit = std::chrono::milliseconds(bWaiting ? 33 : 2);
    const auto tStart = std::chrono::steady_clock::now();
    for (;;)
    {
        LoosePending tNext;
        bool bFound = false;
        {
            std::lock_guard<std::mutex> tLock(sLooseMutex);
            // (They are read in about the order asked, so only the first few are looked at.)
            for (size_t i = 0; i < sLoosePending.size() && i < 64; i++)
            {
                if (d3_fs_preloaded(sLoosePending[i].sPath.c_str()) != 0)
                {
                    tNext = sLoosePending[i];
                    sLoosePending.erase(sLoosePending.begin() + static_cast<ptrdiff_t>(i));
                    bFound = true;
                    break;
                }
            }
            if (!bFound && bWaiting && !sLoosePending.empty() && d3_fs_preload_begun(sLoosePending[0].sPath.c_str()) == 0)
            {
                tNext = sLoosePending[0];
                sLoosePending.pop_front();
                bFound = true;
            }
        }
        if (!bFound)
        {
            return;
        }
        // (A file no thread has begun is read here.)
        d3_fs_preload_wait(tNext.sPath.c_str());
        sLooseLoadNow(tNext.snoGroup, tNext.uGuid);
        d3_fs_preload_drop(tNext.sPath.c_str());
        nLoaded++;
        const auto tTook = std::chrono::steady_clock::now() - tStart;
        if (tTook > tLimit)
        {
            if (tTook > std::chrono::milliseconds(50))
            {
                std::lock_guard<std::mutex> tLock(sLooseMutex);
                fprintf(stderr, "loose: read-ahead update (mode %d) took %.0f ms for %d files, %zu still waiting\n",
                        static_cast<int>(nMode), std::chrono::duration<double, std::milli>(tTook).count(), nLoaded,
                        sLoosePending.size());
            }
            return;
        }
    }
}

// The patch's declaration inside Prefetch::Update names this namespace's.
namespace Prefetch
{
void D3ModLooseUpdate(BOOL bComplete)
{
    ::D3ModLooseUpdate(bComplete);
}
}

// Whether a file of the folder is being read ahead, for the prefetcher's status (patched): it
// is then reported as loading.
BOOL D3ModSnoIsLooseReading(int32 snoGroup, uint32 uGuid)
{
    std::lock_guard<std::mutex> tLock(sLooseMutex);
    const LooseState & tState = sLooseStateLocked(snoGroup, uGuid);
    return tState.bLoose && tState.bReading;
}

// Whether a file in the folder would not load through D3ModSnoLoadLoose, for the
// prefetcher's status (also patched): it is then reported as loaded rather than unloaded, so
// whatever waits on it (a scene on its lightmap) does not wait forever. One that did load
// is not: once a game ends and drops it (DefinitionPurgeNonRequired), it must be reported
// unloaded to be loaded again. (Reporting it loaded kept the shaders a game drops from ever
// coming back, so the next game drew with the error shader.)
BOOL D3ModSnoIsLoose(int32 snoGroup, uint32 uGuid)
{
    std::lock_guard<std::mutex> tLock(sLooseMutex);
    const LooseState & tState = sLooseStateLocked(snoGroup, uGuid);
    return tState.bLoose && tState.bTried && tState.bFailed;
}

// D3_DUMP_TYPES=<file>: the type descriptors as JSON, then quit.
static void sDumpTypes(const char * szOut)
{
    FILE * f = fopen(szOut, "w");
    if (!f)
    {
        fprintf(stderr, "loose: cannot write %s\n", szOut);
        exit(1);
    }
    fprintf(f, "{\n");
    bool bFirst = true;
    for (ComplexTypeDescriptor * t = ComplexTypeDescriptor::GetRegistrationHead(); t; t = t->GetNextRegisteredDescriptor())
    {
        fprintf(f, "%s\"%s@%p\": {\"name\": \"%s\", \"version\": %d, \"fields\": [", bFirst ? "" : ",\n",
                t->szClassName, (void *)t, t->szClassName, t->nVersion);
        bFirst = false;
        for (uint32 i = 0; i < t->nFieldCount; i++)
        {
            const TypeDescriptorField & fd = t->arFields[i];
            const uint32 * raw = (const uint32 *)&fd;
            fprintf(f, "%s{\"name\": %s%s%s, \"type\": \"%s\", \"offset\": %d, \"flags\": %u, \"aux\": \"%s\", \"ser\": %d, \"count\": %d, \"used\": %d, \"raw\": [",
                    i ? ", " : "", fd.szFieldName ? "\"" : "", fd.szFieldName ? fd.szFieldName : "null", fd.szFieldName ? "\"" : "",
                    fd.ptDataType ? fd.ptDataType->szClassName : "", fd.nDataOffset, fd.dwFlags,
                    fd.ptAuxDataType ? fd.ptAuxDataType->szClassName : "", fd.nSerOffset, fd.nCount, fd.nUsedElementsOffset);
            for (int k = 0; k < 48; k++)
            {
                fprintf(f, "%s%u", k ? "," : "", raw[k]);
            }
            fprintf(f, "]}");
        }
        fprintf(f, "]}");
    }
    fprintf(f, "\n}\n");
    fclose(f);
    fprintf(stderr, "loose: type descriptors written to %s\n", szOut);
    exit(0);
}

SNO CGameGetCurrentWorld();  // X/Client/CGame.cpp

// The ported arenas, from index.txt and arenas.txt. Filled once, while the game reads its
// file list, before any game starts.
struct LooseArena
{
    std::string sWorld;
    uint32 uGuid;
    bool bRotation;     // Nek sends heroes here
    std::string sName;  // what the dueling world's area is called here, or empty
};
static std::vector<LooseArena> sArenaList;
static std::vector<std::string> sArenas;  // Nek's rotation

// strings.txt and the game's language's strings.<locale>.txt: "<sno>\t<label>" -> text.
static std::unordered_map<std::string, std::string> sStrings;
static std::unordered_map<std::string, std::string> sLocaleStrings;

static void sReadStrings(const std::string & sPath, std::unordered_map<std::string, std::string> & map)
{
    FILE * f = fopen(sPath.c_str(), "r");
    if (!f)
    {
        return;
    }
    std::string sLine;
    char szBuf[1024];
    while (fgets(szBuf, sizeof szBuf, f))
    {
        sLine += szBuf;
        if (sLine.empty() || (sLine.back() != '\n' && !feof(f)))
        {
            continue;  // a line longer than the buffer: read the rest
        }
        sLine.erase(sLine.find_last_not_of("\r\n") + 1);
        size_t uTab = sLine.find('\t');
        size_t uText = uTab == std::string::npos ? uTab : sLine.find('\t', uTab + 1);
        if (!sLine.empty() && sLine[0] != '#' && uText != std::string::npos)
        {
            std::string sText;
            for (size_t i = uText + 1; i < sLine.size(); i++)
            {
                char c = sLine[i];
                if (c == '\\' && i + 1 < sLine.size())
                {
                    char n = sLine[++i];
                    c = n == 'n' ? '\n' : n == 't' ? '\t' : n;
                }
                sText += c;
            }
            unsigned long uSno = strtoul(sLine.c_str(), NULL, 10);
            map[std::to_string(uSno) + "\t" + sLine.substr(uTab + 1, uText - uTab - 1)] = sText;
        }
        sLine.clear();
    }
    fclose(f);
}

// icons.txt: (collection << 32 | handle) -> (texture, frame).
static std::unordered_map<uint64_t, std::pair<uint32_t, int32_t>> sImages;

static void sReadImages(const std::string & sPath)
{
    FILE * f = fopen(sPath.c_str(), "r");
    if (!f)
    {
        return;
    }
    char szLine[256];
    while (fgets(szLine, sizeof szLine, f))
    {
        unsigned int uCollection = 0, uHandle = 0, uTexture = 0;
        int nFrame = 0;
        if (szLine[0] != '#' && sscanf(szLine, "%u %u %u %d", &uCollection, &uHandle, &uTexture, &nFrame) == 4 && uCollection < 3)
        {
            sImages[(uint64_t)uCollection << 32 | uHandle] = {uTexture, nFrame};
        }
    }
    fclose(f);
}

// A picture icons.txt gives for a handle of a collection: true with its texture and frame.
bool D3ModLooseImage(int eCollection, uint32 hImage, SNO & snoTexture, int32 & nFrame)
{
    if (sImages.empty() || eCollection < 0)
    {
        return false;
    }
    auto it = sImages.find((uint64_t)(uint32)eCollection << 32 | hImage);
    if (it == sImages.end())
    {
        return false;
    }
    snoTexture = (SNO)it->second.first;
    nFrame = it->second.second;
    return true;
}

// A string strings.txt gives, the area name of the dueling world's level area (DuelWorld) in
// a ported arena (the arena's own), or NULL for the game's.
const char * D3ModLooseString(SNO snoStringList, const char * szLabel)
{
    if (szLabel && (!sStrings.empty() || !sLocaleStrings.empty()))
    {
        std::string sKey = std::to_string((uint32)snoStringList) + "\t" + szLabel;
        auto it = sLocaleStrings.find(sKey);
        if (it != sLocaleStrings.end())
        {
            return it->second.c_str();
        }
        it = sStrings.find(sKey);
        if (it != sStrings.end())
        {
            return it->second.c_str();
        }
    }
    if (!szLabel || strcmp(szLabel, "DuelWorld") != 0 || snoStringList != GlobalSNOGet(GLOBALSNO_STRINGLIST_LEVEL_AREAS))
    {
        return NULL;
    }
    SNO snoWorld = CGameGetCurrentWorld();
    for (const LooseArena & a : sArenaList)
    {
        if ((SNO)a.uGuid == snoWorld && !a.sName.empty())
        {
            return a.sName.c_str();
        }
    }
    return NULL;
}

// PlayerWarpToWorld's world name, or the arena to go to instead when it is the dueling world.
LPCSTR D3ModDuelWorld(LPCSTR szWorldName)
{
    if (!szWorldName || strcasecmp(szWorldName, "PVP_Duel_Small") != 0)
    {
        return szWorldName;
    }
    const char * szChoice = getenv("D3_DUEL_ARENA");
    if (szChoice && strcasecmp(szChoice, "off") == 0)
    {
        return szWorldName;
    }
    LPCSTR szArena = szWorldName;
    if (szChoice && *szChoice)
    {
        szArena = szChoice;
    }
    else if (!sArenas.empty())
    {
        static std::atomic<unsigned> snNext{std::random_device{}()};
        szArena = sArenas[snNext++ % sArenas.size()].c_str();
    }
    if (szArena != szWorldName)
    {
        fprintf(stderr, "loose: the dueling world is %s this time\n", szArena);
    }
    return szArena;
}

// Running from the PS4's archives (their file list has the PS4's own button pictures,
// Textures/2DUIFontIcons_PS4, which the Switch's lacks), controllers take the PS4's menu
// buttons (src/host/window.cpp), as the PS4's help text and button pictures name them.
extern "C" void d3_set_ps4_data(void) __attribute__((weak));  // src/host/window.h

// Once the game's file list is read: add the files index.txt names. Returns bRead unchanged.
BOOL D3ModLooseRegister(BOOL bRead)
{
    const bool bPs4 = SNOFileLookupGUID(TEXTURE_SNO, "2DUIFontIcons_PS4") != SNO_NONE;
#ifndef D3_NO_SWITCH
    sbSwitchArchives = !bPs4;
#endif
    if (d3_set_ps4_data && bPs4)
    {
        d3_set_ps4_data();
    }
    const char * szDump = getenv("D3_DUMP_TYPES");
    if (szDump && *szDump)
    {
        sDumpTypes(szDump);
    }
    D3ModHideoutRegister();
    const std::string & sFolder = sLooseFolder();
    if (sFolder.empty())
    {
        return bRead;
    }
    FILE * f = fopen((sFolder + "/index.txt").c_str(), "r");
    int nAdded = 0;
    if (f)
    {
        char szLine[512];
        while (fgets(szLine, sizeof szLine, f))
        {
            szLine[strcspn(szLine, "\r\n")] = 0;
            int nGroup = 0;
            unsigned int uGuid = 0;
            int nNameAt = 0;
            if (szLine[0] == '#' || sscanf(szLine, "%d %u %n", &nGroup, &uGuid, &nNameAt) < 2 || !szLine[nNameAt])
            {
                continue;
            }
            SNOFileAddEntry(SNOTOC::TT_CORE, (SNOGroup)nGroup, uGuid, szLine + nNameAt);
            nAdded++;
            if (nGroup == WORLD_SNO && strncasecmp(szLine + nNameAt, "PvP_", 4) == 0)
            {
                sArenaList.push_back({szLine + nNameAt, uGuid, true, ""});
            }
        }
        fclose(f);
    }
    // arenas.txt: <world>\t<1 if Nek sends heroes there>\t<name>, one arena per line.
    f = fopen((sFolder + "/arenas.txt").c_str(), "r");
    if (f)
    {
        for (LooseArena & a : sArenaList)
        {
            a.bRotation = false;
        }
        char szLine[512];
        while (fgets(szLine, sizeof szLine, f))
        {
            szLine[strcspn(szLine, "\r\n")] = 0;
            char * szTab = strchr(szLine, '\t');
            char * szName = szTab ? strchr(szTab + 1, '\t') : NULL;
            if (szLine[0] == '#' || !szName)
            {
                continue;
            }
            *szTab = 0;
            for (LooseArena & a : sArenaList)
            {
                if (strcasecmp(a.sWorld.c_str(), szLine) == 0)
                {
                    a.bRotation = szTab[1] == '1';
                    a.sName = szName + 1;
                }
            }
        }
        fclose(f);
    }
    for (const LooseArena & a : sArenaList)
    {
        if (a.bRotation)
        {
            sArenas.push_back(a.sWorld);
        }
    }
    if (!sArenaList.empty())
    {
        fprintf(stderr, "loose: %zu arenas, %zu in Nek's rotation\n", sArenaList.size(), sArenas.size());
    }
    sReadImages(sFolder + "/icons.txt");
    if (!sImages.empty())
    {
        fprintf(stderr, "loose: %zu pictures from icons.txt\n", sImages.size());
    }
    sReadStrings(sFolder + "/strings.txt", sStrings);
    sReadStrings(sFolder + "/strings." + XLocaleToString(UnicodeText::GetCurrentLocale()) + ".txt", sLocaleStrings);
    if (!sStrings.empty() || !sLocaleStrings.empty())
    {
        fprintf(stderr, "loose: %zu strings (%zu for %s)\n", sStrings.size(), sLocaleStrings.size(),
                XLocaleToString(UnicodeText::GetCurrentLocale()));
    }
    fprintf(stderr, "loose: files from %s (%d added by index.txt)\n", sFolder.c_str(), nAdded);
    return bRead;
}
