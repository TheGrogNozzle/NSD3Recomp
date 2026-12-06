// The settings' rows of the Options menu (options_page.inc): its Mods pages, and the rows
// added to the game's own Video and Multiplayer pages; and how a row's command is read.
//
// A row is a label, a command and a description (shown below the Options list while the row
// is chosen). Its command names a setting (src/compat/d3_mod_settings.h):
//   "set <name> <value>|<value>|..."  one of the values; a value may carry a label after "="
//                                     ("-1=60 (console)")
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

// Video: rows added to the end of the game's own Options > Video page (issue #53), after its
// brightness and subtitles, as a PC version's display settings would be.
static const char * const kD3ModVideoRows[][3] = {
    {"Render size", "set* render_size 1600x900|1920x1080|2560x1440|3840x2160",
     "The size the game draws its picture at; the window scales it to fit. Larger is sharper and slower. 1600x900 is the console's."},
    {"Frame cap", "set fps_cap -1=60 (console)|30|120|0=none",
     "The most frames a second the game draws. None leaves only the game's own limit of 150. The game plays at the same speed at any rate."},
    {"Vsync", "on vsync",
     "Shows each frame in step with the display so the picture doesn't tear. The display's refresh rate then limits the frame rate too."},
    {"Frame counter", "on fps",
     "Shows the frames a second and the time each frame takes in the window's top-left corner."},
    {"Anisotropic filtering", "item* graphics Anisotropic",
     "16x texture filtering: slanted surfaces such as the ground stay sharp into the distance."},
    {"Sharper textures", "item* graphics TextureDetail",
     "Uses a more detailed level of each texture, so the ground and walls blur less at large render sizes."},
    {"Sharper shadows", "item* graphics Shadows",
     "Draws shadows at twice the console's detail (2048 instead of 1024). Uses a little more graphics memory."},
    {"Reflections", "item* graphics Reflections",
     "Turns on the game's reflection setting, which the console versions leave off."},
    {"Sharpen", "item graphics Sharpen",
     "A light sharpening pass over the finished picture, without halos round edges. Menus and text are left alone."},
    {"MetalFX upscaling", "on filter_upscale",
     "Scales the picture up to the window with Apple's MetalFX when the window is larger than the render size."},
    {"Button prompts", "set* controller_icons Switch|Auto|Xbox|PlayStation",
     "Which controller's buttons the game shows, and which button confirms. Auto follows the first controller attached at start."},
};

// Multiplayer: rows added to the end of the game's own Options > Multiplayer page.
static const char * const kD3ModMultiplayerRows[][3] = {
    {"LAN play", "on* lan",
     "Lets copies of the game on one network or VPN find and join each other: Network Settings > Local Communication. Trusted networks only."},
};

// Looks: the Options menu's "Mods: Looks", effects drawn over the finished 3D picture.
static const char * const kD3ModLooksRows[][3] = {
    {"Look", "set filter_look none|vivid|gritty|noir|sepia|warm|cold|bleach",
     "A colour grade over the 3D picture. The HUD, menus and text keep their colours."},
    {"Look strength", "set filter_strength 1|0.75|0.5|0.25",
     "How much of the look is mixed in: 1 is all of it."},
    {"Vignette", "set filter_vignette 0=off|0.5|1",
     "Darkens the corners of the picture."},
    {"Film grain", "set filter_grain 0=off|0.5|1",
     "Adds moving film grain."},
    {"Colour fringing", "set filter_fringe 0=off|0.5|1",
     "Splits the colours slightly towards the edges, like an old lens."},
    {"Scanlines", "set filter_crt 0=off|0.5|1",
     "Dark lines across the picture, like an old CRT television."},
    {"Pixel art", "set filter_pixel 0=off|2|4|8",
     "Draws the world in big square pixels of this size."},
    {"Tilt-shift", "set filter_tiltshift 0=off|0.5|1",
     "Blurs the top and bottom of the picture, so the world looks like a miniature model."},
    {"Ambient occlusion", "set filter_ao 0=off|0.5|1",
     "Soft shading where surfaces meet, worked out from the depth of the picture."},
    {"Fog", "set filter_fog 0=off|0.5|1",
     "A haze that thickens with distance."},
    {"Outlines", "set filter_outline 0=off|0.5|1",
     "Dark lines round shapes, for a cel-shaded look."},
    {"Darkening of Tristram look", "on filter_retro",
     "Every area in the Diablo 1 look of the 2017 anniversary dungeon: low resolution, dithering, fewer animation frames."},
};

// The classes' own mods: the Options menu's "Mods: Classes" lists the classes that have some,
// and each opens a page of its rows.
static const char * const kD3ModCrusaderRows[][3] = {
    {"Whimsyshire Steed Charge", "on* whimsy_steed",
     "Steed Charge's spirit horse and its rider in Whimsyshire's pastel rainbow instead of the skill's blue."},
};

// Gameplay.
static const char * const kD3ModGameplayRows[][3] = {
    {"Run speed", "set run_speed 1|1.5|2|3",
     "Heroes walk and run at this multiple of the game's speed."},
    {"Experience", "set xp_multiplier 1=normal|2=x2|5=x5|10=x10|100=x100",
     "Multiplies all experience from kills, quests, bounties and rifts, so levels and paragon levels come faster."},
    {"One-hit kills", "on one_hit_kill",
     "Any hit from a hero, pet or follower kills a monster. Bosses still change phase in order; other players in PvP are hurt as usual."},
    {"Camera distance", "set camera_distance 1|1.25|1.5|2",
     "Moves the camera this many times further from the hero, to see more of the area."},
    {"Chase camera on F4", "on chase_camera",
     "F4 switches to a camera behind and above the hero, and back."},
    {"Mouse", "on mouse",
     "A mouse alongside the controller: pointing picks menu entries, the left button walks, the right button uses the primary skill."},
    {"Stick dead zone", "set stick_dead 0=off|0.05=5%|0.1=10%|0.15=15%|0.2=20%|0.3=30%",
     "How far a stick must move before it counts, as a share of full tilt. Raise it if your hero drifts. Off leaves it to the controller."},
    {"Stick sensitivity", "set stick_sens 1=normal|1.25|1.5|2|0.75|0.5",
     "Multiplies the sticks' tilt: above 1 reaches full speed sooner, below 1 later."},
    {"Instant Town Portal", "item qol InstantPortal",
     "Town Portal opens at once, without its 3-second channel."},
    {"Instant identify", "item qol InstantIdentify",
     "Identifying items and reading the Book of Cain take no time."},
    {"Instant crafting", "item qol InstantCraft",
     "The blacksmith, the Mystic and Kanai's Cube skip their waits."},
    {"Free Kanai's Cube recipes", "item qol FreeCube",
     "Cube recipes keep their materials and gold. You still need them to start a recipe."},
    {"Gem upgrades always succeed", "item qol GemUpgrade",
     "Legendary gem upgrades at Urshi never fail."},
    {"Gem upgrades go to rank 150", "item qol GemMax",
     "One upgrade takes a legendary gem straight to rank 150."},
    {"Any gem in any socket", "item qol AnySocket",
     "Any gem fits any socket, legendary gems included."},
    {"Any armour slot", "item qol AnySlot",
     "Armour and jewellery go in any armour or jewellery slot. Heroes saved this way need it left on."},
    {"Two of a unique item", "item qol NoUniqueEquip",
     "Wear two of a legendary that is normally unique-equipped, such as a ring."},
    {"Pick up legendaries", "item qol AutoPickup",
     "Walking over a legendary or set item picks it up, like gold."},
    {"No achievement banners", "item qol NoAchievementPopups",
     "Hides the banner shown for each achievement. Achievements and their rewards are still earned."},
    {"No autosave notice", "item qol NoAutosaveNotice",
     "Skips the start-up screen about autosaving."},
    {"Ancient items", "set ancients -=the game's|NoPrimals=no primals|None=none|Ancient=all ancient|Primal=all primal",
     "How level 70 legendary and set items roll ancient, for drops, Kadala, crafting and the Cube."},
    {"World drops roll at level", "set item_level 0=the area's|60|65|70",
     "World drops roll as if the area were this level. Kadala, crafting and the Cube keep their own."},
    {"Torment items on any difficulty", "item loot NoTormentGate",
     "Items marked Torment-only drop on every difficulty."},
    {"No drop restrictions", "item loot NoRestrictions",
     "Items kept for later acts, rifts, hardcore or a season drop anywhere."},
    {"Kadala sells legendaries", "item loot KadalaLegendaries",
     "Every Kadala purchase is a legendary or set item."},
    {"Challenge rifts", "set challenge -=off|rotate",
     "Challenge Rifts offline, from challenge files you saved yourself in the rift_data folder. Rotate takes turns between them."},
    {"PlayStation exclusives", "on exclusives",
     "The Last of Us rift monsters and the Guise of the Colossi transmog, which were PlayStation's alone."},
    {"Console bonus items", "on bonus_items",
     "The pre-order, promo and collector's rewards the console versions gave, and 3 more hero slots."},
    {"PvP matches and Griffyth", "on pvp",
     "1.0's PvP arena announcer and rewards, and Griffyth the Warmaster, its merchant, at the New Tristram inn."},
    {"Deckard Cain's gems", "on*! vendor",
     "Deckard Cain stands in New Tristram again and sells custom legendary gems."},
    {"Kanai's Cube corruption", "on*! corrupt",
     "A Cube recipe that gives a legendary item a hidden boss skill."},
    {"Developer keys F5 to F7 and F9", "on dev_tools",
     "Views Blizzard's developers used: F5 a front camera for screenshots, F6 target names, F7 stick position, F9 a free camera."},
};

// World and events.
static const char * const kD3ModWorldRows[][3] = {
    {"Season", "set* season 0=off|14|15|16|17|18|19|20|21|22|23|24|25|26|27|28|29|30|31|32|33|34|35|36|37",
     "Makes this season active offline: the Season Journey and seasonal heroes. Changing it turns seasonal heroes into normal ones."},
    {"World boss", "item events WorldBoss",
     "Now and then a rift guardian waits somewhere in your area; the game announces it and marks the spot on the minimap."},
    {"World boss every", "set world_boss_minutes 10=10 minutes|15=15 minutes|30=30 minutes|5=5 minutes",
     "How often a world boss comes, while you are out of town and not in a rift."},
    {"Double blood shards", "item events DoubleBloodShards",
     "Twice the blood shards, as the servers' event gave."},
    {"Double rift keystones", "item events DoubleRiftKeystones",
     "Twice the Greater Rift keystones, as the servers' event gave."},
    {"Secret areas", "item events SecretAreas",
     "Opens Development Hell and the Quality Well in adventure mode."},
    {"Anniversary event", "item* events Anniversary",
     "Opens the Darkening of Tristram all year, with the anniversary buff."},
    {"Cow level", "item* events CowLevel",
     "The game's not-a-cow-level easter egg."},
};

// Whether a row's setting does anything with this renderer: the looks, Sharpen and MetalFX
// are the Metal renderer's (src/gfx/metal/nvn_metal.mm); the Vulkan one has no filter pass.
extern "C" __attribute__((weak)) int d3_renderer_filters(void);

static inline bool sRowShown(const char * szCommand)
{
    if (d3_renderer_filters && d3_renderer_filters())
    {
        return true;
    }
    D3ModRow tRow;
    if (!sParseRow(szCommand, tRow))
    {
        return true;
    }
    if (strcmp(tRow.szName, "graphics") == 0)
    {
        return strcmp(tRow.szArg, "Sharpen") != 0;
    }
    return strncmp(tRow.szName, "filter_", 7) != 0 || strcmp(tRow.szName, "filter_retro") == 0;
}

}  // namespace D3ModRows
