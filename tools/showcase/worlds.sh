#!/bin/bash
# worlds.sh: every town and special world in the showcase, one after another (about 12
# minutes each). The settings are the ones that looked right.
H="$(dirname "$0")"
GAMMA=1 "$H/worldmap.sh" act2_hidden_camp caOUT_RefugeeCamp
"$H/worldmap.sh" act3_bastions_keep a3dun_hub_keep
GAMMA=1 "$H/worldmap.sh" act5_westmarch X1_Westmarch_Hub
# The Crystal Arch floats among tall dark blocks; only a close, steep orbit sees the arch.
DIST=-0.45 DOWN=68 "$H/worldmap.sh" act4_crystal_arch a4dun_spire_DiabloEntrance
"$H/worldmap.sh" act4_diablo_arena a4dun_Diablo_Arena
"$H/worldmap.sh" act4_spire_exterior a4dun_spire_exterior
GAMMA=1 "$H/worldmap.sh" cow_level p2_TotallyNotACowLevel
"$H/worldmap.sh" goblin_realm p1_TGoblin_Realm
"$H/worldmap.sh" goblin_vault p1_TGoblin_Realm_BossRoom
# Whimsydale is generated: each load is a new layout.
GAMMA=1 "$H/worldmap.sh" whimsydale p1_a1Dun_Random_Level_Goblin
# The two developer joke areas the game never spawns (D3_MOD_EVENTS=SecretAreas opens their
# entrances; here they are loaded directly).
"$H/worldmap.sh" development_hell a1dun_crypt_dev_hell
"$H/worldmap.sh" quality_well a1trDun_Cave_QA_Well
