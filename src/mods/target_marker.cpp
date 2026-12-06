// Target marker (setting target_marker, issue #55): how the enemy a hero targets is shown.
//
// The consoles draw a red outline round the targeted enemy (RActorHighlight puts it in the
// highlight layer, PostFXHighlight blurs that into the outline) and tint it with a red
// selection light. In local co-op the game also puts a marker in each player's colour under
// that player's target (UIHUD::Console::UpdatePlayerTargetingIndicator, the
// EffectGroup_PlayerTarget_1..4 effects), and leaves it off with one local player.
//
//   outline  (or unset) the game's own: the outline, and the markers in local co-op
//   marker   the marker under the target, with one player too, and no outline or tint
//   both     the outline and the marker, with one player too
//   none     neither
//
// Only hostile actors are affected: NPCs, items and objects keep their outline. A change
// shows from the next target on. The patches are in cmake/DecompSources.cmake.
#include <atomic>
#include <string.h>

// Bit 1: draw the outline and tint on hostile targets. Bit 2: the marker with one player.
// 0 (none) also leaves the co-op markers off.
int D3ModTargetMarker()
{
    static std::atomic<unsigned> s_nGeneration{~0u};
    static std::atomic<int> s_nValue{1};
    const unsigned nGeneration = d3_mod_generation();
    if (nGeneration != s_nGeneration.load(std::memory_order_acquire))
    {
        const char * sz = d3_mod_str("target_marker");
        int nValue = 1;
        if (strcmp(sz, "marker") == 0)
        {
            nValue = 2;
        }
        else if (strcmp(sz, "both") == 0)
        {
            nValue = 3;
        }
        else if (strcmp(sz, "none") == 0)
        {
            nValue = 0;
        }
        s_nValue.store(nValue, std::memory_order_relaxed);
        s_nGeneration.store(nGeneration, std::memory_order_release);
    }
    return s_nValue.load(std::memory_order_relaxed);
}
