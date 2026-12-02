// PlayStation exclusives (D3_MOD_EXCLUSIVES): the two Reaper of Souls extras that were
// PlayStation's alone. The Switch's 2.7.7 data still has both; the game keeps them out.
//
// The Last of Us rift: the Nephalem Rift tables (DungeonFinder X1_DungeonFinderEngine) list a
// population of the infected (Stalkers, Clickers and Bloaters, with their spore clouds and
// weather) on many tilesets, marked PlayStation only. DungeonFinderPickPopulation
// (X/Server/Definitions/DungeonFinderDefinition.cpp) skips those and takes their weight out
// of the roll; DecompSources.cmake patches both out, so the population is rolled at its own
// weight, as on PlayStation. Greater Rifts have no such entry.
//
// Guise of the Colossi: the transmog plan X1_PromoTransmogPlan_03 unlocks its six pieces
// (helm, shoulders, chest, gloves, legs, boots). No Switch reward gives it: the console
// licence table (X/Common/Console/ConsoleLicenses.cpp) has no row for the Sony promo licence.
// When a hero joins a game, D3ModExclusivesOnJoin unlocks the plan's appearances for that
// hero's account (seasonal heroes have their own), as using the plan would.
#include "X/Common/GameBalance.h"
#include "X/Common/Player.h"

#include <stdio.h>
#include <stdlib.h>

BOOL SItemCrafting_TryUnlockSecondaryTransmogs(GBID gbidTransmog, Player & tPlayer);  // X/Server/Crafting/SItemCrafting.cpp

// Called by SHero.cpp once a hero's console bonus items are checked (patched in by
// DecompSources.cmake).
void D3ModExclusivesOnJoin(Player & tPlayer)
{
    if (!d3_mod_on("exclusives"))
    {
        return;
    }
    const GBID gbidPlan = StringToGBID("X1_PromoTransmogPlan_03");
    if (gbidPlan == GBID_NONE)
    {
        fprintf(stderr, "exclusives: no X1_PromoTransmogPlan_03 in this data\n");
        return;
    }
    if (SItemCrafting_TryUnlockSecondaryTransmogs(gbidPlan, tPlayer))
    {
        fprintf(stderr, "exclusives: Guise of the Colossi unlocked for transmog\n");
    }
}

// SHero.cpp's hook sits inside namespace SHero, so its declaration names this one.
namespace SHero {
void D3ModExclusivesOnJoin(Player & tPlayer)
{
    ::D3ModExclusivesOnJoin(tPlayer);
}
}  // namespace SHero
