// Other editions' cosmetics (D3_MOD_EDITION_COSMETICS): the wings, pets and portrait frames each
// console edition kept for itself.
//
// A cosmetic is known once its item is used (SCosmeticItems_LearnCosmeticItem and
// SCosmeticItems_LearnPet, X/Server/SCosmeticItems.cpp); the account keeps the list
// (CosmeticItemData) and the cosmetics page offers every known one. The other editions' rewards
// are still in the item table, but nothing in this edition's licence table gives them. When a
// hero joins a game, D3ModEditionCosmeticsOnJoin learns the ones below that the data holds, as
// using their items would. An item the data lacks, or one whose effect, pet or frame image is
// missing, is skipped (the learn functions check). Turning the mod off does not take them back.
//
// D3_DUMP_COSMETICS=1 logs every cosmetic item in the data and the treasure classes that give it.
#include "X/Common/CosmeticItems.h"
#include "X/Common/GameBalance.h"
#include "X/Common/Items.h"
#include "X/Common/Player.h"
#include "X/Common/Definitions/GameBalanceDefinition.h"
#include "X/Common/Definitions/TreasureClassDefinition.h"
#include "X/Common/SNO/SNOFiles.h"
#include "X/Common/SNO/SNOName.h"
#include "X/Common/SNO/SNOTOC.h"
#include "X/Server/SCosmeticItems.h"

BOOL SItemCrafting_TryUnlockTransmog(GBID gbidTransmog, Player & tPlayer, BOOL bMustBeInInventory, BOOL bSendFullUpdate);  // X/Server/Crafting/SItemCrafting.cpp
void SItemCrafting_SendPlayerTransmogInfo(const Player & tPlayer, const BOOL bInitialInfo);  // X/Server/Crafting/SItemCrafting.cpp

#include <stdio.h>
#include <stdlib.h>

// Cosmetics, by their item table name, that this copy's rewards may not give. Both data sets hold
// all of them; the Switch's bonus treasure class (Console_SwitchBonusItems) gives the first three,
// the PlayStation's (Console_PS3PreorderItems, Console_PS3PromoItems) the wings.
static const char * const kEditionCosmetics[] = {
    "P7_Cosmetic_Wings_Promo",          // Switch: Echoes of the Mask wings
    "Cosmetic_Pet_Chicken",             // Switch: the Cucco pet
    "Cosmetic_PortraitFrame_Triforce",  // Switch: the Triforce portrait frame
    "Cosmetic_Wings_Blue",              // PlayStation 3 pre-order wings (only PS4 data gives them)
    "Cosmetic_Wings_Red",               // PlayStation 3 promo wings (no licence row gives them)
    nullptr,
};

// Transmog appearances, by item name: the Switch's Ganondorf armour.
static const char * const kEditionTransmogs[] = {
    "p7_Helm_promo_01",
    "p7_shoulderPads_promo_01",
    "p7_chestArmor_promo_01",
    "p7_Gloves_promo_01",
    "p7_pants_promo_01",
    "p7_boots_promo_01",
    nullptr,
};

static void sDumpCosmetics()
{
    static bool s_bDumped = false;
    const char * szDump = getenv("D3_DUMP_COSMETICS");
    if (s_bDumped || !szDump || !*szDump || *szDump == '0')
    {
        return;
    }
    s_bDumped = true;

    static const char * const kTypes[] = {"none", "wings", "pennant", "pet", "frame"};
    GBHandleList listItems(GBGetHandlePool());
    GBEnumerate(GB_ITEMS, listItems);
    int32 nCount = 0;
    for (POS pos = listItems.GetHeadPosition(); pos;)
    {
        const GBID gbid = listItems.GetNext(pos).gbid;
        const CosmeticItemType eType = CosmeticItems_GetCosmeticItemTypeFromGBID(gbid);
        if (eType <= COSMETIC_ITEM_INVALID || eType >= COSMETIC_ITEM_COUNT)
        {
            continue;
        }
        ScopedItemDefinitionLockR pdef(gbid);
        fprintf(stderr, "cosmetics: item %s %d %s actor=%d effect=%d frame=%d\n", kTypes[eType], gbid,
                GBIDToString(gbid, GB_ITEMS, FALSE).str(), pdef ? (int)pdef->snoActor : -1,
                pdef ? (int)pdef->snoMainEffect : -1, pdef ? (int)(pdef->hPortraitFrame != 0) : -1);
        ++nCount;
    }
    fprintf(stderr, "cosmetics: %d cosmetic items\n", nCount);

    PooledSNONameList listTCs(GetSnoNameListPool());
    SNOFileEnumerateSNOsForGroup(52, &listTCs);
    for (POS pos = listTCs.GetHeadPosition(); pos;)
    {
        const SNOName snoName = listTCs.GetNext(pos);
        ScopedTreasureClassDefinitionLockR pdefTC(snoName.snoHandle);
        if (!pdefTC)
        {
            continue;
        }
        // Treasure class names come back as their hashes (FNV-1a 64 of "treasureclass\\" and the
        // lower-case name).
        const CRefString strTC = SNOToString(snoName, FALSE);
        for (int32 n = 0; n < pdefTC->nModifierCount; ++n)
        {
            const GBID gbid = pdefTC->ptModifierList[n].tSpecificItem.gbidItem;
            if (ItemIsCosmeticItem(gbid))
            {
                fprintf(stderr, "cosmetics: tc %s gives %s\n", strTC.str(), GBIDToString(gbid, GB_ITEMS, FALSE).str());
            }
        }
    }
}

// Called by SHero.cpp once a hero's console bonus items are checked (patched in by
// DecompSources.cmake).
void D3ModEditionCosmeticsOnJoin(Player & tPlayer)
{
    sDumpCosmetics();
    if (!d3_mod_on("edition_cosmetics"))
    {
        return;
    }
    for (const char * const * pszName = kEditionCosmetics; *pszName; ++pszName)
    {
        const GBID gbid = StringToGBID(*pszName);
        if (gbid == GBID_NONE || gbid == INVALID_GBID || !GBIDExists(gbid, GB_ITEMS))
        {
            continue;
        }
        const CosmeticItemType eType = CosmeticItems_GetCosmeticItemTypeFromGBID(gbid);
        if (eType == COSMETIC_ITEM_INVALID || CosmeticItems_KnownByPlayer(tPlayer, gbid))
        {
            continue;
        }
        const BOOL bLearned = eType == COSMETIC_ITEM_PET
            ? SCosmeticItems_LearnPet(tPlayer.idPlayerACD, gbid, false)
            : SCosmeticItems_LearnCosmeticItem(tPlayer.idPlayerACD, gbid, eType, false);
        fprintf(stderr, "edition cosmetics: %s %s\n", *pszName, bLearned ? "learned" : "skipped");
    }
    int32 nTransmogs = 0;
    for (const char * const * pszName = kEditionTransmogs; *pszName; ++pszName)
    {
        const GBID gbid = StringToGBID(*pszName);
        if (gbid != GBID_NONE && gbid != INVALID_GBID && GBIDExists(gbid, GB_ITEMS) &&
            SItemCrafting_TryUnlockTransmog(gbid, tPlayer, FALSE, FALSE))
        {
            ++nTransmogs;
        }
    }
    if (nTransmogs > 0)
    {
        SItemCrafting_SendPlayerTransmogInfo(tPlayer, FALSE);
        fprintf(stderr, "edition cosmetics: %d transmog appearances unlocked\n", nTransmogs);
    }
}

// SHero.cpp's hook sits inside namespace SHero, so its declaration names this one.
namespace SHero {
void D3ModEditionCosmeticsOnJoin(Player & tPlayer)
{
    ::D3ModEditionCosmeticsOnJoin(tPlayer);
}
}  // namespace SHero
