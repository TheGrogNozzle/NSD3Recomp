// Cheat codes (issue 69): players drop the Switch cheat file they already have (the
// Atmosphere format, "[Name]" then lines of hex words) into the save folder, and the codes
// we know switch on the same effect in this build. A Switch code writes ARM instructions at
// an address in the Switch's main; this build is the decomp compiled for the PC, so those
// bytes mean nothing here. Instead each known write (address, width and value, for the
// game version the code was made for: 2.7.7, which the decomp matches, or 2.7.6) is listed
// below with the effect it has, and the effect is one of our own mods, the same one its
// Options row turns on.
//
// Files read, from the save folder:
//   cheats/codes.txt     one cheat file, for example the Switch's <build id>.txt renamed
//   cheats/codes/*.txt   or any number of them, under their own names
// A cheat ("[Name]" and its lines) is on when every write in it is one we know. "{Name}"
// (a master code) is read the same way. Each read writes cheats/codes-status.txt: every
// cheat, on or not supported, and for one not supported the address it writes, so a
// request for it can name it (data/2.7.7/functions.csv in the decomp names the function).
// The setting cheat_codes (Mods: Gameplay, "Cheat codes", on unless turned off) switches
// all of them off at once. The files are read again a few seconds after they change.
//
// No game code or data is in the table: only addresses and the values the community's
// codes write, matched against what the player supplies.
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include "../compat/d3_mod_settings.h"

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp

namespace {

// The effects a known code can have: each is the setting of the mod that does it.
const char * const kEffects[] = {
    "unlimited_resource",  // src/mods/cheats.cpp, D3ModUnlimitedResource
    "no_cooldown",         // D3ModNoCooldown
    "no_paragon_reset",    // D3ModNoParagonReset
    "huge_pickup_radius",  // D3ModPickupRadius
};
const int cnEffects = (int)(sizeof(kEffects) / sizeof(kEffects[0]));

struct KnownWrite
{
    uint64_t uAddress;  // in main, as the code gives it
    unsigned nWidth;    // bytes: 1, 2, 4 or 8
    uint64_t uValue;
    int nEffect;        // into kEffects
    const char * szWhat;
};

// 2.7.7 (the decomp's data/2.7.7). Add a code by its address, width and value; check the
// address against functions.csv so the effect matches the function it patches.
const KnownWrite kKnown[] = {
    // [Unlimited MP] (issue 69): a NOP over the store in ActorCommonData::SpendResource
    // (0x7100'47acb0, 516 bytes), so spending leaves the pool as it was.
    {0x0047ACFC, 4, 0xD503201F, 0, "skills cost no resource"},

    // Jester God's codes, made for 2.7.6, so the functions named here are 2.7.6's and the
    // addresses are a little off from 2.7.7's. Every word of each code is listed.
    // [No cooldown] (issue 171): zero the casting cooldown (PowerGetCastingCooldown), the
    // recharge time of skills with charges (SPlayerGetPowerChargeTime) and both script
    // cooldowns (PowerSetCooldown).
    {0x007396D0, 4, 0x1E2703E0, 1, "skills have no cooldown"},
    {0x007F8960, 4, 0x2A0003E0, 1, "skills have no cooldown"},
    {0x009BC53C, 4, 0x1E2703E8, 1, "skills have no cooldown"},
    {0x009BC828, 4, 0x1E2703E8, 1, "skills have no cooldown"},
    // [No paragon reset (stat cap bypass)] (issue 172): two branches over the resets in
    // SPlayerApplyParagonBuff (a bonus over its cap, a category over its cap).
    {0x007F7230, 4, 0x1400001F, 2, "paragon points over the caps are kept"},
    {0x007F72B0, 4, 0x1400003C, 2, "paragon points over the caps are kept"},
    // [Pickup Radius +10 billion] (issue 173): a branch from ActorCommonData::AttributesGetFloat
    // to code in spare space that returns 1e10 for Gold Pickup Radius (attribute 1076).
    {0x00C72E28, 4, 0x12817962, 3, "pickup radius is 10 billion"},
    {0x00C72E2C, 4, 0x6B02003F, 3, "pickup radius is 10 billion"},
    {0x00C72E30, 4, 0xF940B400, 3, "pickup radius is 10 billion"},
    {0x00C72E34, 4, 0x54000081, 3, "pickup radius is 10 billion"},
    {0x00C72E38, 4, 0x1000000A, 3, "pickup radius is 10 billion"},
    {0x00C72E3C, 4, 0xBD401140, 3, "pickup radius is 10 billion"},
    {0x00C72E40, 4, 0xD65F03C0, 3, "pickup radius is 10 billion"},
    {0x00C72E44, 4, 0x17DFF320, 3, "pickup radius is 10 billion"},
    {0x00C72E48, 4, 0x501502F9, 3, "pickup radius is 10 billion"},
    {0x0046FAC0, 4, 0x14200CDA, 3, "pickup radius is 10 billion"},
};
const size_t cnKnown = sizeof(kKnown) / sizeof(kKnown[0]);

std::atomic<unsigned> gEffectsOn(0);

struct Cheat
{
    std::string sName;
    std::string sFile;
    unsigned uEffects = 0;
    std::vector<std::string> arWhat;
    std::string sUnsupported;  // empty when every write is known
};

bool IsHexWord(const std::string & s)
{
    if (s.size() != 8)
    {
        return false;
    }
    for (char c : s)
    {
        if (!isxdigit((unsigned char)c))
        {
            return false;
        }
    }
    return true;
}

// One cheat's words, as the Atmosphere cheat VM reads them: only type 0 (write a value to
// an address) with the main region and no register offset can be matched.
void ReadWords(Cheat & tCheat, const std::vector<uint32_t> & arWords)
{
    char szWhy[160];
    bool arSeen[cnKnown] = {};
    for (size_t i = 0; i < arWords.size();)
    {
        const uint32_t w0 = arWords[i];
        const unsigned nType = w0 >> 28;
        if (nType != 0)
        {
            snprintf(szWhy, sizeof szWhy, "code type %X (only type 0 writes can be matched)", nType);
            tCheat.sUnsupported = szWhy;
            return;
        }
        const unsigned nWidth = (w0 >> 24) & 0xF;
        const unsigned nRegion = (w0 >> 20) & 0xF;
        const unsigned nRegister = (w0 >> 16) & 0xF;
        const size_t nWords = nWidth == 8 ? 4 : 3;
        if (i + nWords > arWords.size() || (nWidth != 1 && nWidth != 2 && nWidth != 4 && nWidth != 8))
        {
            tCheat.sUnsupported = "a code line is cut short or has a bad width";
            return;
        }
        const uint64_t uAddress = ((uint64_t)(w0 & 0xFF) << 32) | arWords[i + 1];
        const uint64_t uValue = nWidth == 8 ? ((uint64_t)arWords[i + 2] << 32) | arWords[i + 3] : arWords[i + 2];
        i += nWords;
        if (nRegion != 0 || nRegister != 0)
        {
            snprintf(szWhy, sizeof szWhy, "writes to %s memory, not main", nRegion == 1 ? "heap" : "other");
            tCheat.sUnsupported = szWhy;
            return;
        }
        const KnownWrite * ptKnown = NULL;
        for (size_t k = 0; k < cnKnown; k++)
        {
            const KnownWrite & tKnown = kKnown[k];
            if (tKnown.uAddress == uAddress && tKnown.nWidth == nWidth && tKnown.uValue == uValue)
            {
                ptKnown = &tKnown;
                arSeen[k] = true;
            }
        }
        if (!ptKnown)
        {
            snprintf(szWhy, sizeof szWhy, "main+0x%llX = %0*llX is not known yet (look up 0x71%08llX in data/2.7.7/functions.csv)",
                     (unsigned long long)uAddress, (int)nWidth * 2, (unsigned long long)uValue, (unsigned long long)uAddress);
            tCheat.sUnsupported = szWhy;
            return;
        }
        tCheat.uEffects |= 1u << ptKnown->nEffect;
        if (std::find(tCheat.arWhat.begin(), tCheat.arWhat.end(), ptKnown->szWhat) == tCheat.arWhat.end())
        {
            tCheat.arWhat.push_back(ptKnown->szWhat);
        }
    }
    // A code made of several writes (a branch and the code it jumps to) is whole or not on:
    // every known write that belongs with the ones given must be there too.
    for (size_t k = 0; k < cnKnown; k++)
    {
        if (!arSeen[k] && std::find(tCheat.arWhat.begin(), tCheat.arWhat.end(), kKnown[k].szWhat) != tCheat.arWhat.end())
        {
            snprintf(szWhy, sizeof szWhy, "part of a known code: main+0x%llX = %0*llX is missing",
                     (unsigned long long)kKnown[k].uAddress, (int)kKnown[k].nWidth * 2, (unsigned long long)kKnown[k].uValue);
            tCheat.sUnsupported = szWhy;
            tCheat.uEffects = 0;
            tCheat.arWhat.clear();
            return;
        }
    }
}

void ReadFile(const std::string & sPath, const std::string & sShown, std::vector<Cheat> & arCheats)
{
    FILE * file = fopen(sPath.c_str(), "rb");
    if (!file)
    {
        return;
    }
    std::string sText;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, file)) > 0;)
    {
        sText.append(buf, n);
    }
    fclose(file);

    Cheat tCheat;
    std::vector<uint32_t> arWords;
    bool bInCheat = false, bBadText = false;
    auto finish = [&]() {
        if (bInCheat)
        {
            if (bBadText && tCheat.sUnsupported.empty())
            {
                tCheat.sUnsupported = "a line that is not a code";
            }
            if (tCheat.sUnsupported.empty())
            {
                ReadWords(tCheat, arWords);
            }
            if (!arWords.empty() || !tCheat.sUnsupported.empty())  // an empty one (often "{Master Code}") is left out
            {
                arCheats.push_back(tCheat);
            }
        }
        tCheat = Cheat();
        tCheat.sFile = sShown;
        arWords.clear();
        bBadText = false;
    };
    size_t nAt = 0;
    while (nAt <= sText.size())
    {
        size_t nEnd = sText.find('\n', nAt);
        if (nEnd == std::string::npos)
        {
            nEnd = sText.size();
        }
        std::string sLine = sText.substr(nAt, nEnd - nAt);
        nAt = nEnd + 1;
        while (!sLine.empty() && (sLine.back() == '\r' || sLine.back() == ' ' || sLine.back() == '\t'))
        {
            sLine.pop_back();
        }
        size_t nStart = sLine.find_first_not_of(" \t\xEF\xBB\xBF");  // and a UTF-8 BOM
        if (nStart == std::string::npos)
        {
            continue;
        }
        sLine.erase(0, nStart);
        if ((sLine[0] == '[' && sLine.back() == ']') || (sLine[0] == '{' && sLine.back() == '}'))
        {
            finish();
            bInCheat = true;
            tCheat.sName = sLine.substr(1, sLine.size() - 2);
            continue;
        }
        if (sLine[0] == '#' || sLine[0] == ';' || (sLine.size() > 1 && sLine[0] == '/' && sLine[1] == '/'))
        {
            continue;  // ours: a line to keep a cheat's code but leave it out
        }
        if (!bInCheat)
        {
            bInCheat = true;  // codes before any [Name]
            tCheat.sName = "(no name)";
            tCheat.sFile = sShown;
        }
        size_t i = 0;
        while (i < sLine.size())
        {
            while (i < sLine.size() && (sLine[i] == ' ' || sLine[i] == '\t'))
            {
                i++;
            }
            size_t j = i;
            while (j < sLine.size() && sLine[j] != ' ' && sLine[j] != '\t')
            {
                j++;
            }
            if (j > i)
            {
                const std::string sWord = sLine.substr(i, j - i);
                if (IsHexWord(sWord))
                {
                    arWords.push_back((uint32_t)strtoul(sWord.c_str(), NULL, 16));
                }
                else
                {
                    bBadText = true;
                }
            }
            i = j;
        }
    }
    finish();
}

std::string Folder()
{
    return std::string(d3_save_dir()) + "/cheats";
}

// The files to read, with a signature of their sizes and times to tell when one changes.
std::vector<std::string> ListFiles(std::string & sSignature)
{
    std::vector<std::string> arFiles;
    const std::string sFolder = Folder();
    struct stat st;
    if (stat((sFolder + "/codes.txt").c_str(), &st) == 0)
    {
        arFiles.push_back("codes.txt");
    }
    if (DIR * dir = opendir((sFolder + "/codes").c_str()))
    {
        std::vector<std::string> arNames;
        while (struct dirent * entry = readdir(dir))
        {
            const std::string sName = entry->d_name;
            if (sName.size() > 4 && strcasecmp(sName.c_str() + sName.size() - 4, ".txt") == 0)
            {
                arNames.push_back("codes/" + sName);
            }
        }
        closedir(dir);
        std::sort(arNames.begin(), arNames.end());
        arFiles.insert(arFiles.end(), arNames.begin(), arNames.end());
    }
    sSignature.clear();
    for (const std::string & sFile : arFiles)
    {
        if (stat((sFolder + "/" + sFile).c_str(), &st) == 0)
        {
            char szPart[96];
            snprintf(szPart, sizeof szPart, "|%lld:%lld", (long long)st.st_size, (long long)st.st_mtime);
            sSignature += sFile + szPart;
        }
    }
    return arFiles;
}

void Read(const std::vector<std::string> & arFiles)
{
    std::vector<Cheat> arCheats;
    for (const std::string & sFile : arFiles)
    {
        ReadFile(Folder() + "/" + sFile, sFile, arCheats);
    }
    unsigned uEffects = 0;
    std::string sStatus = "Cheat codes for the Switch's Diablo III (2.7.7, and some made for 2.7.6), read from cheats/codes.txt and cheats/codes/*.txt.\n"
                          "A cheat is on when all of its codes are known. Ask for one that is not on GitHub, with its line below.\n\n";
    int nOn = 0;
    for (const Cheat & tCheat : arCheats)
    {
        std::string sLine;
        if (tCheat.sUnsupported.empty())
        {
            uEffects |= tCheat.uEffects;
            nOn++;
            sLine = "on             [" + tCheat.sName + "]: ";
            for (size_t i = 0; i < tCheat.arWhat.size(); i++)
            {
                sLine += (i ? ", " : "") + std::string(tCheat.arWhat[i]);
            }
        }
        else
        {
            sLine = "not supported  [" + tCheat.sName + "]: " + tCheat.sUnsupported;
        }
        sLine += "  (" + tCheat.sFile + ")";
        sStatus += sLine + "\n";
        fprintf(stderr, "cheat codes: %s\n", sLine.c_str());
    }
    if (arCheats.empty() && !arFiles.empty())
    {
        sStatus += "No cheats found in the files.\n";
    }
    fprintf(stderr, "cheat codes: %d of %d on\n", nOn, (int)arCheats.size());
    gEffectsOn.store(uEffects, std::memory_order_relaxed);
    struct stat st;
    if (arFiles.empty())
    {
        sStatus += "No code files: none of the cheats are on.\n";
    }
    if (!arFiles.empty() || stat((Folder() + "/codes-status.txt").c_str(), &st) == 0)  // files removed: say so
    {
        if (FILE * file = fopen((Folder() + "/codes-status.txt").c_str(), "wb"))
        {
            fwrite(sStatus.data(), 1, sStatus.size(), file);
            fclose(file);
        }
    }
}

}  // namespace

// Any thread: whether a cheat code the player supplied has this effect (one of kEffects,
// the same name as the mod's setting), and codes are not switched off.
bool D3ModCheatCodeOn(const char * szEffect)
{
    const unsigned uOn = gEffectsOn.load(std::memory_order_relaxed);
    if (!uOn || d3_mod_float("cheat_codes", -1.0f) == 0.0f)
    {
        return false;
    }
    for (int i = 0; i < cnEffects; i++)
    {
        if ((uOn >> i) & 1 && strcmp(kEffects[i], szEffect) == 0)
        {
            return true;
        }
    }
    return false;
}

// Once per server update (src/mods/cheats.cpp): reads the files at the start and when they
// change, looking every few seconds.
void D3ModCheatCodesUpdate()
{
    static unsigned s_nUpdates;
    static std::string s_sSignature = "\x01";  // nothing read yet
    if (s_nUpdates++ % 180 != 0)
    {
        return;
    }
    std::string sSignature;
    const std::vector<std::string> arFiles = ListFiles(sSignature);
    if (sSignature != s_sSignature)
    {
        s_sSignature = sSignature;
        Read(arFiles);
    }
}
