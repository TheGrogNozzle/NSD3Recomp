#!/bin/bash
# secrets.sh: worldmap.sh (map and orbit) for the worlds the game ships but nothing in its data
# leads to: no portal, waypoint, quest, script, act or rift table names them. D3_FULLBRIGHT
# puts a sun over each, since most are dungeons with no light of their own. About 12 minutes
# each. The list came from scanning every world SNO's references in the 2.7.7 data.
H="$(dirname "$0")"
export D3_FULLBRIGHT=1
# Developer jokes behind entrance scripts with a 0.0 chance (D3_MOD_EVENTS=SecretAreas).
"$H/worldmap.sh" development_hell a1dun_crypt_dev_hell
"$H/worldmap.sh" quality_well a1trDun_Cave_QA_Well
# Pages of Fate, a Reaper of Souls system cut before release (Items_PagesOfFate): a dungeon of
# two levels and a boss world.
"$H/worldmap.sh" pages_of_fate_level_1 X1_POF_DungeonLayout_Level_01
"$H/worldmap.sh" pages_of_fate_level_2 X1_POF_DungeonLayout_Level_02
"$H/worldmap.sh" pages_of_fate_boss X1_POF_DungeonBoss_01
# Loot runs (the rifts' working name): a hub world and a tileset of prototype monsters.
"$H/worldmap.sh" rift_hub X1_LR_HubWorld
"$H/worldmap.sh" rift_monster_prototypes X1_LR_Tileset_Monster_Prototypes
# A temporary Malthael arena, and the challenge test world.
"$H/worldmap.sh" malthael_temp_arena x1_fortress_TEMP_MalthaelArena
"$H/worldmap.sh" challenge_test_world X1_TEST_ChallengeTestWorld
