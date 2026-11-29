# Showcase capture tools

Scripts that drive the macOS build to capture the feature showcase (offline seasons, Challenge
Rifts, community buffs, PvP, the 1.0 arenas, the secret areas, whole-world orbits and flat maps) at 2560x1440.
Everything they read and write stays inside this repo in folders git ignores, so nothing here
is ever committed except the scripts:

| Folder | What | Where it came from |
| --- | --- | --- |
| `build/showcase-2k` | the build (`build.sh`) | |
| `game/showcase/loose26` | loose SNO files: the 1.0 PvP arenas ported to 2.7.7 | `tools/port10` from your own 1.0 data |
| `game/showcase/rift_data` | saved `challengerift_*.dat` files | the d3hack project's challenge data (GPL; kept outside git) |
| `save/showcase` | a save of its own, with `cheats/` (rules.txt) and `theme/` | made by the build; `rifts 70` applied |
| `cache/showcase` | the shader cache | made by the build |
| `out/showcase` | `raw/<label>/` frames and logs, `clips/`, `maps/`, `stills/`, `sheet/` | the scripts |

Game files and converted data are never committed. Only one game runs at a time: every run
kills any earlier one first and force-closes its own when its time is up.

## Scripts

- `build.sh` configures and builds (cheats, developer tools, loose files, Season 22, live theme
  switching, offline Challenge Rifts, graphics options, no achievement pop-ups).
- `cap.sh <label> <seconds> <frames> [VAR=value...]` is one run; the listed frames go to
  `raw/<label>/f-N.png` and the log, with timestamps, to `raw/<label>/log.txt`.
- `encode.sh <label> [fps]` makes `clips/<label>.mp4`; `VF="..."` adds an ffmpeg filter.
- `still.sh`, `sheet.sh`, `themeseq.sh`: single stills, contact sheets, the theme-switch clip.
- `arenas.sh <worlds...>`: a 15-second orbit of each arena.
- `worldmap.sh <label> <world> [orbit|map|both]`: a whole world loaded at once, orbited and mapped.
- `worlds.sh`: `worldmap.sh` for every town and special world, with the settings that worked.
- `secrets.sh`: `worldmap.sh` for the worlds the game ships but nothing in its data leads to
  (Pages of Fate, the rift hub, Development Hell and others), each lit by `D3_FULLBRIGHT`.
- `fight.sh <label> <A> <B> <world>`: two monsters fight each other while a follow camera films it
  (`diablo_vs_butcher Pandemonium_Diablo Butcher PvP_Zolt_Arena`); the hero takes no damage.

## Input scripts (`D3_INPUT_SCRIPT`)

Entries are `t:BUTTON[*fraction][@hold]`. Times are seconds from start; entries after a `|`
are timed from when the hero is first in a game, so load times don't matter. Menu presses
need `@0.08` holds or the menus miss them. On the stick, `LSLEFT` is screen up-right and
`LSUP` screen up-left; both together is straight up.

- Season Journey: `12:A 16:DOWN@0.08 16.8:DOWN@0.08 17.6:DOWN@0.08 18.4:DOWN@0.08 19.5:A 23:Y@0.08 27:B@0.08 29:DOWN@0.08 30.5:A 35:DOWN@0.08 37:DOWN@0.08 39:DOWN@0.08`
- Challenge Rift (Game Settings, then the rift; the save needs `rifts 70`):
  `13.5:A 18:DOWN@0.08 19.5:A 23:DOWN@0.08 24.5:A 29:A@0.08 33:A@0.08 | 10:LSRIGHT@1.6 10:LSUP@1.6 12:A@0.1 13.5:A@0.1 15:A@0.1 17:A@0.1`,
  then cycles of ZR/R/A/X/Y with moves for the fight. Challenge mode does not survive a killed
  run, so always go through the menu.
- Theme switch from the F8 designer menu: `13.5:A 18:A | 4:F8 6:DOWN@0.1 6.6:DOWN@0.1 7.4:A@0.1`,
  then DOWN every 0.45 s (13 times for theme 22, 18 for theme 28), then `16:A 19:B 20:B`.

## Whole worlds

`KEEP_ALL_SCENES_ACTIVE on` in `save/showcase/cheats/rules.txt` keeps every scene of the world
loaded (`worldmap.sh` sets it and puts the file back). With `D3_LOAD_WORLD=<SNO name>` (the name, such as `trOUT_Town`; a number or unknown
name leaves the game at the title screen) a big world
takes up to a minute to load; F9 then turns the free camera on. `worldmap.sh` times F9 from the hero entering the game (after the `|`).

- Orbit: `D3_FREECAM_CENTER=-0.85,38,30,4` (distance, negative meaning times the world's width;
  degrees down; yaw; degrees a second) and `D3_FREECAM_NOFOG=1`, script `60:F9 60.5:X`. The
  game runs at about 25 fps with everything loaded, so frames from about 60 x 60 on are the
  orbit. Encode with `VF="eq=gamma=1.7:saturation=1.2"`.
- Map: `D3_FREECAM_CENTER=300,89.5,90,0 D3_MAP_SIZE=world D3_MAP_HEIGHT=500 D3_PHOTO_MAX=16384`,
  script `| 20:F9 21:MINUS`. `D3_MAP_SIZE` is also a width or `WxH` in world units. ffmpeg can't
  read the 16k PNG, so shrink it with `sips -Z 4096` first, then `eq=gamma=1.5:saturation=1.15`.
- Arenas: foggy ones read better closer, `DIST=120`.
- Dungeons: most have no light of their own and draw black away from the hero, so their
  maps and orbits come out black. `D3_FULLBRIGHT=1` puts the editor's manual sun lights
  (light SNOs 20171 and 20170) over the whole world, pointing down, when the free camera comes
  on; `D3_FULLBRIGHT=<sno>,<sno>` picks other lights. 2.7.7's data leaves the game's own debug
  full-bright light unset, so it can't be used.

Town and special worlds (2.7.7 SNOs): Act 1 `trOUT_Town` 71150 (New Tristram), Act 2 `caOUT_RefugeeCamp` 161472 (the Hidden Camp),
Act 3 `a3dun_hub_keep` 172909 (Bastion's Keep), Act 5 `X1_Westmarch_Hub` 304235 (Act 4 has no town), the cow
level `p2_TotallyNotACowLevel` 434649, the goblin realms `p1_TGoblin_Realm` 379962,
`p1_TGoblin_Realm_BossRoom` 380753, `p1_TGoblin_Realm_Ancient` 483057 and
`p1_TGoblin_Realm_BossRoom_Ancient` 483086, and Whimsydale (the Whimsyshire goblin's portal)
`p1_a1Dun_Random_Level_Goblin` 409093. The developer joke areas: Development Hell
`a1dun_crypt_dev_hell` 222591 (its Unburied are named after the developers; Jay Wilson is
`Unburied_A_TMUnique_01`) and the Quality Well `a1trDun_Cave_QA_Well` 230288. Act 4's last area before Diablo, the Crystal Arch, is
`a4dun_spire_DiabloEntrance`.

## What the build changes for this

- `X/Client/Scene.cpp`: the visible sub-object list holds 32768, not 2560, so a whole-world
  view doesn't trap.
- `KnownList`: `GPF_KEEP_ALL_SCENES_ACTIVE` treats the world as one scene.
- Cheats: `fight <A> <B> [distance [at <x> <y>]]` puts two monsters on teams 15 and 16 (hostile to
  each other, friendly to players), forces each onto the other, keeps both vulnerable and
  targetable, and `D3_FIGHT_HP=a,b` starts them at part of their life.
- Developer tools: `D3_FREECAM_FOLLOW=fight` keeps the free camera on the fight; the free camera's centre and orbit, `D3_MAP_SIZE=world`/`WxH`, and PNG
  encoding off the render thread.
