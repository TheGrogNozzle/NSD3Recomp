// Rotating offline seasons (setting season_rotate, D3_MOD_SEASON_ROTATE): every so many days a
// new season starts by itself, as Blizzard's servers once started them.
//
// The season number only ever goes up. The game moves a save into a new season only when the
// number is higher than the one the account last played (SaveMigration.cpp: the seasonal
// stash, Paragon levels and Season Journey roll into the non-seasonal ones, and the heroes of
// the season that ended become normal heroes). A number that went back down would bring an
// ended season's heroes back as seasonal and skip that roll-over. So after season 37, the last
// the Season row offers, the rotation goes on with 38, 39 and so on; the themes repeat every
// 24 seasons from there (theme.cpp) and the Season Journey's content every 12 (the game's own
// season cycle).
//
// Everyone on the same rotation length is on the same season on the same day: the season
// comes from a calendar that started on 1 December 2026 (00:00 UTC), with season 38 its first.
// So a group playing online together, each with the same rotation, have the same season and
// their seasonal heroes can join each other. A save whose season is already past the calendar
// (after a switch to a longer rotation, say) keeps its own count from its own start instead,
// as the number may not go down.
//
// Pure arithmetic, used by src/host/mod_settings.cpp and tools/test_season_rotation.cpp.
#pragma once

namespace D3SeasonRotation {

const long kEpochDay = 20788;  // 2026-12-01, in days since 1970-01-01 (UTC)
const int kFirstSeason = 38;   // the calendar's first season, one past the last the Season row offers

struct State
{
    int nSeason;    // the season, 0 for none
    long nStarted;  // the UTC day it started (days since 1970-01-01)
};

// The calendar's season on <nToday> for a rotation of <nDays> days, and the day it started.
inline State Calendar(int nDays, long nToday)
{
    const long nIndex = nToday > kEpochDay ? (nToday - kEpochDay) / nDays : 0;
    return State{kFirstSeason + (int)nIndex, kEpochDay + nIndex * nDays};
}

// The season to play on <nToday> with a rotation of <nDays> days (more than 0). <tNow> is the
// season the settings have and the day it started, as last recorded; nStarted is -1 when no
// start was recorded for that season (the season was chosen by hand, or rotation just came on).
inline State Rotate(int nDays, long nToday, State tNow)
{
    const State tCalendar = Calendar(nDays, nToday);
    State tOwn = tNow;
    if (tOwn.nSeason <= 0 || tOwn.nStarted < 0 || tOwn.nStarted > nToday)
    {
        // A season with no recorded start (or one in the future: a clock that went back)
        // starts counting today.
        tOwn.nStarted = nToday;
    }
    else if (nToday - tOwn.nStarted >= nDays)
    {
        // Seasons that ended while the game was not running are passed over, one a rotation.
        const long nPassed = (nToday - tOwn.nStarted) / nDays;
        tOwn.nSeason += (int)nPassed;
        tOwn.nStarted += nPassed * nDays;
    }
    // The calendar's season, unless the save's own is later: the number never goes down.
    return tCalendar.nSeason >= tOwn.nSeason ? tCalendar : tOwn;
}

}  // namespace D3SeasonRotation
