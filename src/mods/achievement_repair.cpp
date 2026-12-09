// Achievement repair (issue #182): Solo Seasonal challenges that older saves met but never
// recorded.
//
// Before the decomp fix for #182, the second achievement evaluator (set 1, Solo Seasonal heroes)
// reported every award as set 0. The award was saved under set 0, while set 1 kept the
// criteria that earned it, already satisfied. The evaluator never awards an achievement whose
// criteria are already satisfied, so those challenges stayed grey for good, also with the fix.
//
// This is ours only (2.7.7 has no such step). sub_7100468fe0, which the client and the server
// both run on the saved snapshot before loading it, calls D3ModRepairAchievementSets first
// (patched in by DecompSources.cmake). For every set-1 achievement with no set-1 record whose
// set-1 criteria meet it, counted the way AchievementsEvaluator::AccumulateAchievementCriteria-
// Quantity does, and whose award sits under set 0 (the bug's mark), a set-1 record is added with
// the set-0 record's completion time. It only adds records, so a save without the problem is left
// as it is. Loaded records give no banner: they are part of the snapshot the
// game starts from.
#include "X/Common/Achievements/AchievementsEngine/achievements_static_data.h"
#include "X/Common/Achievements/AchievementsEngine/achievements_internal_static_data_structs.h"
#include "X/Common/Achievements/AchievementsEngine/achievements_types.h"
#include "X/Common/Protobuf/Achievements.pb.h"

#include <stdint.h>
#include <stdio.h>

#include <unordered_map>
#include <unordered_set>

namespace {

const uint32_t kSoloSet = 1;
const uint32_t kFlagStatistic = 1;   // AchievementsEngine ACHIEVEMENT_FLAG_STATISTIC
const uint32_t kFlagCumulative = 2;  // AchievementsEngine ACHIEVEMENT_FLAG_CUMULATIVE

}  // namespace

void D3ModRepairAchievementSets(const OnlineService::AchievementsEngine::AchievementsStaticData * ptStaticData,
                                D3::Achievements::Snapshot * ptSnapshot)
{
    using namespace OnlineService::AchievementsEngine;
    if (ptStaticData == NULL || ptSnapshot == NULL)
        return;
    const AchievementsStaticData & tSoloData = ptStaticData[kSoloSet];

    std::unordered_set<uint64_t> soloAwarded;
    std::unordered_map<uint64_t, uint64_t> otherAwarded;  // id -> completion, set 0
    for (int i = 0; i < ptSnapshot->achievement_snapshot_size(); i++)
    {
        const D3::Achievements::AchievementUpdateRecord & tRecord = ptSnapshot->achievement_snapshot(i);
        if (tRecord.achievement_set() == kSoloSet)
            soloAwarded.insert(tRecord.achievement_id());
        else if (tRecord.achievement_set() == 0)
            otherAwarded[tRecord.achievement_id()] = tRecord.completion();
    }

    std::unordered_map<uint64_t, uint64_t> soloCriteria;  // criteria id -> quantity, set 1
    for (int i = 0; i < ptSnapshot->criteria_snapshot_size(); i++)
    {
        const D3::Achievements::CriteriaUpdateRecord & tRecord = ptSnapshot->criteria_snapshot(i);
        if (tRecord.achievement_set() == kSoloSet)
            soloCriteria[ExtractCriteriaId64(tRecord)] = tRecord.quantity_32();
    }
    if (soloCriteria.empty())
        return;

    const AchievementMap & tAchievements = tSoloData.GetAchievementMap();
    for (AchievementMap::const_iterator it = tAchievements.begin(); it != tAchievements.end(); ++it)
    {
        const InternalAchievementDefinition * ptAchievement = it->second;
        if (ptAchievement == NULL || (ptAchievement->m_flags & kFlagStatistic) || ptAchievement->m_criteriaList.size() == 0)
            continue;
        if (soloAwarded.count(ptAchievement->m_id))
            continue;

        uint64_t numExceeded = 0;
        uint64_t total = ptAchievement->m_criteriaList.size();
        bool bAnyTracked = false;
        for (size_t c = 0; c < ptAchievement->m_criteriaList.size(); c++)
        {
            const InternalCriteriaDefinition * ptCriteria = ptAchievement->m_criteriaList[c];
            if ((ptAchievement->m_flags & kFlagCumulative) && ptCriteria->m_uiOrder == 0)
                total = ptCriteria->m_necessaryQuantity;
            std::unordered_map<uint64_t, uint64_t>::const_iterator found = soloCriteria.find(ptCriteria->m_id);
            if (found == soloCriteria.end())
                continue;
            bAnyTracked = true;
            if (ptAchievement->m_flags & kFlagCumulative)
                numExceeded += found->second;
            else if (found->second >= ptCriteria->m_necessaryQuantity)
                ++numExceeded;
        }
        if (!bAnyTracked || total == 0)
            continue;
        bool bMet = (ptAchievement->m_nMinRequiredCriteria != 0 && numExceeded >= ptAchievement->m_nMinRequiredCriteria) ||
                    numExceeded >= total;
        if (!bMet)
            continue;

        // The bug's mark: the award itself sits under set 0. Without it, leave the achievement to
        // the evaluator.
        std::unordered_map<uint64_t, uint64_t>::const_iterator other = otherAwarded.find(ptAchievement->m_id);
        if (other == otherAwarded.end() || other->second == 0)
            continue;
        uint64_t uCompletion = other->second;

        D3::Achievements::AchievementUpdateRecord * ptNew = ptSnapshot->add_achievement_snapshot();
        ptNew->set_achievement_id(ptAchievement->m_id);
        ptNew->set_completion(uCompletion);
        ptNew->set_achievement_set(kSoloSet);
        soloAwarded.insert(ptAchievement->m_id);
        fprintf(stderr, "achievements: repaired %s (%llu) in set 1\n",
                ptAchievement->m_pszNameKey ? ptAchievement->m_pszNameKey : "?",
                (unsigned long long)ptAchievement->m_id);
    }
}
