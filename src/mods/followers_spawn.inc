// All followers at once (src/mods/followers.cpp): included at the end of a patched copy of
// X/Server/SHireling.cpp, so it can use that file's static helpers.

// Brings out one more follower of <eClass> on open ground beside the hero, with its saved gear and
// skills, as the game does for the hero's own follower when joining a game
// (SHirelingLoadFromStable). A follower never hired before is made new, as SHirelingCreate
// does. The game makes the newest follower the hero's chosen one; the caller sets it back.
ACDID D3ModFollowersSpawn(ActorCommonData & tACDPlayer, HirelingClass eClass)
{
    PowerAPIChooseOpenGround tOpenGroundInfo;
    SigmaMemoryClear(&tOpenGroundInfo, sizeof(tOpenGroundInfo));
    PowerGetNavPlaceFromACD(&tACDPlayer, tOpenGroundInfo.tNavPlace);

    NavMeshHandle tNavMeshHandle;
    WorldPlace placeSummonLocation;
    if (!PowerAPI_DoChooseOpenGround(HirelingGetSNO(eClass, HT_NORMAL), 1.0f, tOpenGroundInfo, placeSummonLocation, tNavMeshHandle))
    {
        return ACDID_INVALID;
    }

    if (HirelingTestValid(tACDPlayer.id, eClass))
    {
        return SHirelingLoadFromStable(tACDPlayer.id, eClass, placeSummonLocation, cgqIdentity, HT_NORMAL);
    }

    PowerAPISummonActor tSummonInfo;
    SigmaMemoryClear(&tSummonInfo, sizeof(tSummonInfo));
    tSummonInfo.placeSummonLocation = placeSummonLocation;
    tSummonInfo.qOrientation = cgqIdentity;
    tSummonInfo.eTeamOverride = -1;
    HirelingSetTypeToCreate(tACDPlayer.id, eClass);
    ACDID idACDHireling = SpellEffect_SummonHireling(tACDPlayer.id, tSummonInfo, HT_NORMAL);
    ActorCommonData * ptACDHireling = ACDTryToGet(idACDHireling);
    if (ptACDHireling)
    {
        sHirelingSetLevelAttributes(*ptACDHireling, ptACDHireling->AttributesGetInt(ATTRIBUTE_LEVEL));
    }
    return idACDHireling;
}
