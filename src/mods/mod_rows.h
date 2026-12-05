// The Mods settings' rows, shared by the Mods menu (designer_menu.inc) and the Options
// menu's mod pages (options_page.inc), and how a row's command is read.
//
// A row is a label and a command. Its command names a setting (src/compat/d3_mod_settings.h):
//   "set <name> <value>|<value>|..."  one of the values; a value may carry a label after "="
//                                     ("-1=60 (Switch)")
//   "on <name>"                       a setting on (1) or off (0)
//   "item <name> <item>"              one item of a comma-separated list
// The command word may end in "*" for a setting that takes effect at the next start and "!"
// for one whose items are saved with heroes (turning it off asks for a second press).
// The setting names are also RecompLauncher's setting ids: keep them as they are.
#pragma once

#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace D3ModRows {

// A settings command, split up: its kind ("set", "on" or "item"), flags, setting and argument.
struct D3ModRow
{
    char szKind[8];
    bool bRestart, bSaved;
    char szName[48];
    const char * szArg;
};

static inline bool sParseRow(LPCSTR szCommand, D3ModRow & tRow)
{
    memset(&tRow, 0, sizeof tRow);
    int n = 0;
    while (szCommand[n] && szCommand[n] != ' ' && szCommand[n] != '*' && szCommand[n] != '!' && n < 7)
    {
        tRow.szKind[n] = szCommand[n];
        n++;
    }
    if (strcmp(tRow.szKind, "set") != 0 && strcmp(tRow.szKind, "on") != 0 && strcmp(tRow.szKind, "item") != 0)
    {
        return false;
    }
    for (; szCommand[n] == '*' || szCommand[n] == '!'; n++)
    {
        (szCommand[n] == '*' ? tRow.bRestart : tRow.bSaved) = true;
    }
    while (szCommand[n] == ' ')
    {
        n++;
    }
    int i = 0;
    while (szCommand[n] && szCommand[n] != ' ' && i < (int)sizeof(tRow.szName) - 1)
    {
        tRow.szName[i++] = szCommand[n++];
    }
    tRow.szArg = szCommand[n] == ' ' ? szCommand + n + 1 : szCommand + n;
    return true;
}

// The <nIndex>th value of a set row ("value=label|..."), into szValue and szLabel; false past the end.
static inline bool sSetValue(const char * szArg, int nIndex, char * szValue, char * szLabel, size_t nSize)
{
    for (int i = 0; ; i++)
    {
        const char * szEnd = strchr(szArg, '|');
        size_t nLen = szEnd ? (size_t)(szEnd - szArg) : strlen(szArg);
        if (i == nIndex)
        {
            const char * szEq = (const char *)memchr(szArg, '=', nLen);
            size_t nValue = szEq ? (size_t)(szEq - szArg) : nLen;
            snprintf(szValue, nSize, "%.*s", (int)nValue, szArg);
            if (szEq)
            {
                snprintf(szLabel, nSize, "%.*s", (int)(nLen - nValue - 1), szEq + 1);
            }
            else
            {
                snprintf(szLabel, nSize, "%.*s", (int)nValue, szArg);
            }
            return true;
        }
        if (!szEnd)
        {
            return false;
        }
        szArg = szEnd + 1;
    }
}

// Which of a set row's values the setting has (unset, "-" and "0" count as the same), or 0.
static inline int sSetIndex(const D3ModRow & tRow, const char * szCurrent)
{
    char szValue[64], szLabel[64];
    for (int i = 0; sSetValue(tRow.szArg, i, szValue, szLabel, sizeof szValue); i++)
    {
        const bool bEmpty = !*szCurrent || strcmp(szCurrent, "-") == 0 || strcmp(szCurrent, "0") == 0;
        const bool bValueEmpty = !*szValue || strcmp(szValue, "-") == 0 || strcmp(szValue, "0") == 0;
        if (strcasecmp(szValue, szCurrent) == 0 || (bEmpty && bValueEmpty))
        {
            return i;
        }
    }
    return 0;
}

static inline bool sRowOn(const D3ModRow & tRow, bool bStart)
{
    if (strcmp(tRow.szKind, "item") == 0)
    {
        return (bStart ? d3_mod_start_has(tRow.szName, tRow.szArg) : d3_mod_has(tRow.szName, tRow.szArg)) != 0;
    }
    return (bStart ? d3_mod_start_on(tRow.szName) : d3_mod_on(tRow.szName)) != 0;
}

// Picture: the Mods menu's Picture page and the Options menu's "Mods: Picture".
static const char * const kD3ModPictureRows[][2] = {
    {"Frame counter", "on fps"},
    {"Frame cap", "set fps_cap -1=60 (Switch)|30|120|0=none"},
    {"Vsync", "on vsync"},
    {"Sharpen", "item graphics Sharpen"},
    {"Look", "set filter_look none|vivid|gritty|noir|sepia|warm|cold|bleach"},
    {"Look strength", "set filter_strength 1|0.75|0.5|0.25"},
    {"Vignette", "set filter_vignette 0=off|0.5|1"},
    {"Film grain", "set filter_grain 0=off|0.5|1"},
    {"Colour fringing", "set filter_fringe 0=off|0.5|1"},
    {"Scanlines", "set filter_crt 0=off|0.5|1"},
    {"Pixel art", "set filter_pixel 0=off|2|4|8"},
    {"Tilt-shift", "set filter_tiltshift 0=off|0.5|1"},
    {"Ambient occlusion", "set filter_ao 0=off|0.5|1"},
    {"Fog", "set filter_fog 0=off|0.5|1"},
    {"Outlines", "set filter_outline 0=off|0.5|1"},
    {"Darkening of Tristram look", "on filter_retro"},
    {"MetalFX upscaling", "on filter_upscale"},
    {"Render size", "set* render_size 1600x900|1920x1080|2560x1440|3840x2160"},
    {"Anisotropic filtering", "item* graphics Anisotropic"},
    {"Sharper textures", "item* graphics TextureDetail"},
    {"Sharper shadows", "item* graphics Shadows"},
    {"Reflections", "item* graphics Reflections"},
    {"Controller buttons", "set* controller_icons Switch|Auto|Xbox|PlayStation"},
    {"LAN play", "on* lan"},
};

// The classes' own mods: the Options menu's "Mods: Classes" lists the classes that have some,
// and each opens a page of its rows. The Mods menu shows them at the end of its Picture page.
static const char * const kD3ModCrusaderRows[][2] = {
    {"Whimsyshire Steed Charge", "on* whimsy_steed"},
};

// Gameplay.
static const char * const kD3ModGameplayRows[][2] = {
    {"Run speed", "set run_speed 1|1.5|2|3"},
    {"Experience", "set xp_multiplier 1=normal|2=x2|5=x5|10=x10|100=x100"},
    {"One-hit kills", "on one_hit_kill"},
    {"Camera distance", "set camera_distance 1|1.25|1.5|2"},
    {"Chase camera on F4", "on chase_camera"},
    {"Mouse", "on mouse"},
    {"Stick dead zone", "set stick_dead 0=off|0.05=5%|0.1=10%|0.15=15%|0.2=20%|0.3=30%"},
    {"Stick sensitivity", "set stick_sens 1=normal|1.25|1.5|2|0.75|0.5"},
    {"Instant Town Portal", "item qol InstantPortal"},
    {"Instant identify", "item qol InstantIdentify"},
    {"Instant crafting", "item qol InstantCraft"},
    {"Free Kanai's Cube recipes", "item qol FreeCube"},
    {"Gem upgrades always succeed", "item qol GemUpgrade"},
    {"Gem upgrades go to rank 150", "item qol GemMax"},
    {"Any gem in any socket", "item qol AnySocket"},
    {"Any armour slot", "item qol AnySlot"},
    {"Two of a unique item", "item qol NoUniqueEquip"},
    {"Pick up legendaries", "item qol AutoPickup"},
    {"No achievement banners", "item qol NoAchievementPopups"},
    {"No autosave notice", "item qol NoAutosaveNotice"},
    {"Ancient items", "set ancients -=the game's|NoPrimals=no primals|None=none|Ancient=all ancient|Primal=all primal"},
    {"World drops roll at level", "set item_level 0=the area's|60|65|70"},
    {"Torment items on any difficulty", "item loot NoTormentGate"},
    {"No drop restrictions", "item loot NoRestrictions"},
    {"Kadala sells legendaries", "item loot KadalaLegendaries"},
    {"Challenge rifts", "set challenge -=off|rotate"},
    {"PlayStation exclusives", "on exclusives"},
    {"Console bonus items", "on bonus_items"},
    {"PvP matches and Griffyth", "on pvp"},
    {"Deckard Cain's gems", "on*! vendor"},
    {"Kanai's Cube corruption", "on*! corrupt"},
    {"Developer keys F5 to F7 and F9", "on dev_tools"},
};

// World and events (the Mods menu's left-hand list; the season themes stay there).
static const char * const kD3ModWorldRows[][2] = {
    {"Season", "set* season 0=off|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|35|36|37"},
    {"World boss", "item events WorldBoss"},
    {"World boss every", "set world_boss_minutes 10=10 minutes|15=15 minutes|30=30 minutes|5=5 minutes"},
    {"Double blood shards", "item events DoubleBloodShards"},
    {"Double rift keystones", "item events DoubleRiftKeystones"},
    {"Secret areas", "item events SecretAreas"},
    {"Anniversary event", "item* events Anniversary"},
    {"Cow level", "item* events CowLevel"},
};

}  // namespace D3ModRows
