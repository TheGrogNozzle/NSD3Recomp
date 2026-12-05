// Console bonus items (D3_MOD_BONUS_ITEMS): the rewards the consoles gave for a licence the port
// cannot check (a pre-order, a linked Battle.net account, an add-on, a promotion).
//
// The game's table (X/Common/Console/ConsoleLicenses.cpp, s_arConsoleLicenseItems) pairs each
// licence with a treasure class. When a hero joins, ConsoleUpdateBonusItems gives the treasure
// class's items once per hero for each licence held, and takes back the items of a revokable
// licence that is not. Console::DLCManager::GetLicenses (X/Client/Console/DLCManager.cpp) reports
// the licences: on the Switch, the add-on content found plus Necromancer, which the port always
// has. nn::aoc lists no add-on content here, so without this mod only the Switch's automatic
// bonus and the Necromancer's items arrive. A PlayStation dump's add-ons (the 30th anniversary
// items, the Prime Evil Collection, the Diablo II: Resurrected and Diablo IV pre-order items) and
// the PlayStation's own rewards never did.
//
// With the mod, GetLicenses also reports the licences below (DecompSources.cmake patches the call
// in). A treasure class the data lacks is skipped by the game itself. The audio-language add-ons
// and the cross-platform import licence are left out: one mounts add-on content the port does not
// have, the other makes every licence revokable.
#include "X/Common/Console/ConsoleLicenses.h"

#include <stdint.h>

static const uint32_t kBonusLicenses =
    (1u << LICENSE_LEGACY_PREORDER_BONUS) |       // Console_PS3PreorderItems
    (1u << LICENSE_PREORDER_BONUS_ROS) |          // Console_PreorderItems (and 3 more hero slots)
    (1u << LICENSE_LINKED_BNET_ACCOUNT) |         // Console_LinkedBnetAccountItems (not seasonal)
    (1u << LICENSE_OVERWATCH_CE) |                // Console_OverwatchCEItems
    (1u << LICENSE_LINKED_BNET_ACCOUNT_SWITCH) |  // Console_SwitchPromoAmulet (not seasonal)
    (1u << 26) |                                  // Console_BlizzConlinePromoItems (dlc.30anniversary)
    (1u << 27) |                                  // Console_PrimeEvilCollection
    (1u << 28) |                                  // Console_D2RPreorder
    (1u << 29);                                   // Console_D4Preorder

// Called by DLCManager.cpp's GetLicenses (patched in by DecompSources.cmake).
uint32_t D3ModBonusLicenses()
{
    return d3_mod_on("bonus_items") ? kBonusLicenses : 0;
}

// DLCManager.cpp's hook sits inside namespace Console::DLCManager, so its declaration names this one.
namespace Console { namespace DLCManager {
uint32_t D3ModBonusLicenses()
{
    return ::D3ModBonusLicenses();
}
}}  // namespace Console::DLCManager
