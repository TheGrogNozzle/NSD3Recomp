// The mods' settings (src/host/mod_settings.cpp), switched in the game from the Mods menu.
//
// Each setting is a name and a text value. <save folder>/mods.txt holds the ones chosen in
// the game, one "name = value" line each ("name value" is read too); a name not in it takes the build's value (the
// D3_MOD_* CMake options), and with neither it is unset. The file is read again within a
// second of changing, so a mod that asks each time it acts follows the menu at once.
//
// Included before every decomp source file (src/compat/d3_host_prefix.h) and usable from
// the platform layer, so a patched line can ask, for example,
//   d3_mod_has("qol", "InstantPortal")
// without declaring anything. All are safe to call from any thread.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The setting's value, or "" when it is unset. The text stays valid for the whole run.
const char * d3_mod_str(const char * name);
// The value as a number, or <fallback> when it is unset or not a number.
int d3_mod_int(const char * name, int fallback);
float d3_mod_float(const char * name, float fallback);
// 1 when the value is anything but unset, "0", "-", "off" or "false".
int d3_mod_on(const char * name);
// 1 when the value, a comma-separated list, names <item> (any case).
int d3_mod_has(const char * name, const char * item);
// The values the game started with, for settings that take effect at the next start.
const char * d3_mod_start_str(const char * name);
int d3_mod_start_int(const char * name, int fallback);
int d3_mod_start_on(const char * name);
int d3_mod_start_has(const char * name, const char * item);
// One number of a "WIDTHxHEIGHT" value as the game started (index 0 or 1), or <fallback>.
int d3_mod_start_dim(const char * name, int index, int fallback);
// Chooses a value: saved in mods.txt, and seen by every caller from now on. An empty value
// goes back to the build's.
void d3_mod_set(const char * name, const char * value);
// A value for this run only, over mods.txt's and never saved: the command line's
// --set name=value (src/host/main.cpp). Choosing the setting in the game drops it.
void d3_mod_override(const char * name, const char * value);
// Adds or removes one item of a comma-separated list. A list left empty is saved as "-".
void d3_mod_set_item(const char * name, const char * item, int on);
// Counts every change to the settings, so a mod can tell when to look again.
unsigned d3_mod_generation(void);
// Safe start (src/host/mod_settings.cpp): a start that never got to the title screen has its
// untested changes undone at the next start. d3_mods_started_ok() is called once the game
// has drawn for a while, d3_mods_clean_exit() as the process ends normally.
// d3_mods_reverted(): 0, or 1 when this start went back to the last good settings, 2 to the
// build's (the settings tried are in mods-failed.txt).
void d3_mods_started_ok(void);
void d3_mods_clean_exit(void);
int d3_mods_reverted(void);
// Rotating seasons (setting season_rotate): 1 with the season this start is in and the whole
// days until the next begins (at 00:00 UTC), or 0 when the rotation is off.
int d3_season_rotation(int * season, int * days_left);
// Opens the Mods menu for a controller (src/mods/designer_menu.inc), as F8 does.
void d3_mod_open_menu(int controller);
// 1 when the Mods menu can open: the game's screens are loaded (in a game).
int d3_mod_menu_ready(void);
// Opens the Mods menu of mod categories (the game's Options pages) for a controller.
// fromPause selects the pause menu's "next screen" path instead of the main menu's.
void D3ModOpenModsMenu(int controller, int fromPause);

#ifdef __cplusplus
}
#endif
