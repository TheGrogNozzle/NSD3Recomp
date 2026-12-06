// Checks rotating offline seasons: the calendar in src/host/season_rotation.h, and that
// src/host/mod_settings.cpp moves the season setting on at a start (and only then). No game
// files are needed:
//
//   mkdir -p build/test_season && : > build/test_season/mod_defaults.inc
//   c++ -std=c++17 -g -fsanitize=address,undefined -I src -I src/compat -I build/test_season \
//       tools/test_season_rotation.cpp src/host/mod_settings.cpp -pthread -o build/test_season_rotation
//   build/test_season_rotation          (a child process per simulated start)
#include "compat/d3_mod_settings.h"
#include "host/season_rotation.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

using namespace D3SeasonRotation;

static int sgnFailed;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #x); sgnFailed++; } } while (0)

static std::string sgsSave;
extern "C" const char * d3_save_dir(void) { return sgsSave.c_str(); }

static void sWrite(const char * szName, const std::string & sText)
{
    FILE * f = fopen((sgsSave + "/" + szName).c_str(), "w");
    fputs(sText.c_str(), f);
    fclose(f);
}

static std::string sRead(const char * szName)
{
    std::string s;
    if (FILE * f = fopen((sgsSave + "/" + szName).c_str(), "r"))
    {
        char b[256];
        while (fgets(b, sizeof b, f))
            s += b;
        fclose(f);
    }
    return s;
}

static void sCalendar()
{
    const long kToday = 20793;  // 2026-12-06
    // The calendar: season 38 from 1 December, the next every <days>.
    CHECK(Calendar(15, kEpochDay).nSeason == 38);
    CHECK(Calendar(15, kEpochDay - 100).nSeason == 38);
    CHECK(Calendar(15, kEpochDay + 14).nSeason == 38);
    CHECK(Calendar(15, kEpochDay + 15).nSeason == 39);
    CHECK(Calendar(15, kEpochDay + 15).nStarted == kEpochDay + 15);
    CHECK(Calendar(90, kEpochDay + 365).nSeason == 42);

    // Turning it on from a season chosen by hand (37, the default) joins the calendar.
    State t = Rotate(30, kToday, State{37, -1});
    CHECK(t.nSeason == 38 && t.nStarted == kEpochDay);
    // From no season at all, too.
    t = Rotate(30, kToday, State{0, -1});
    CHECK(t.nSeason == 38);
    // Two players on the same rotation agree, whatever they had before.
    CHECK(Rotate(15, kToday + 40, State{20, -1}).nSeason == Rotate(15, kToday + 40, State{38, kEpochDay}).nSeason);

    // Never down: a save already past the calendar keeps its own count.
    t = Rotate(90, kEpochDay + 100, State{44, kEpochDay + 95});
    CHECK(t.nSeason == 44 && t.nStarted == kEpochDay + 95);
    t = Rotate(90, kEpochDay + 185, State{44, kEpochDay + 95});
    CHECK(t.nSeason == 45 && t.nStarted == kEpochDay + 185);
    // Seasons missed while not playing are passed over, one a rotation.
    t = Rotate(90, kEpochDay + 95 + 90 * 3 + 5, State{44, kEpochDay + 95});
    CHECK(t.nSeason == 47 && t.nStarted == kEpochDay + 95 + 270);
    // A hand-chosen season past the calendar with no recorded start counts from today.
    t = Rotate(30, kToday, State{50, -1});
    CHECK(t.nSeason == 50 && t.nStarted == kToday);
    // A clock set back does not take the season back.
    t = Rotate(30, kEpochDay + 10, State{40, kEpochDay + 60});
    CHECK(t.nSeason == 40);

    // Each day of five years, on each length: the season never goes down, and it changes
    // exactly when <days> have passed since it started.
    for (int nDays : {15, 30, 60, 90})
    {
        State tNow{37, -1};
        for (long nDay = kToday; nDay < kToday + 5 * 365; nDay++)
        {
            State tNext = Rotate(nDays, nDay, tNow);
            CHECK(tNext.nSeason >= tNow.nSeason);
            CHECK(tNext.nSeason == tNow.nSeason || nDay == tNext.nStarted || nDay == kToday);
            CHECK(nDay - tNext.nStarted >= 0 && nDay - tNext.nStarted < nDays);
            tNow = tNext;
        }
    }
}

// One start of the game: a child process, as each start reads mods.txt afresh.
static void sStart(void (*pfnCheck)())
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0)
    {
        sgnFailed = 0;
        pfnCheck();
        d3_mods_started_ok();
        _exit(sgnFailed ? 1 : 0);
    }
    int nStatus = 0;
    waitpid(pid, &nStatus, 0);
    if (!WIFEXITED(nStatus) || WEXITSTATUS(nStatus) != 0)
    {
        fprintf(stderr, "FAILED: a start's checks failed\n");
        sgnFailed++;
    }
}

static long sToday() { return (long)(time(NULL) / 86400); }

int main()
{
    sCalendar();

    char szDir[] = "/tmp/d3seasonXXXXXX";
    sgsSave = mkdtemp(szDir);

    // Rotation off: nothing changes.
    sWrite("mods.txt", "season = 37\n");
    sStart([] {
        CHECK(d3_mod_start_int("season", 0) == 37);
        int n, d;
        CHECK(!d3_season_rotation(&n, &d));
    });
    CHECK(sRead("mods.txt") == "season = 37\n");

    // Turned on: the start is in the calendar's season, and mods.txt records it.
    sWrite("mods.txt", "season = 37\nseason_rotate = 30\n");
    sStart([] {
        const State t = Calendar(30, sToday());
        CHECK(d3_mod_start_int("season", 0) == t.nSeason);
        CHECK(d3_mod_int("season", 0) == t.nSeason);
        int n = 0, d = 0;
        CHECK(d3_season_rotation(&n, &d) && n == t.nSeason && d == t.nStarted + 30 - sToday());
    });
    {
        const State t = Calendar(30, sToday());
        char szWant[128];
        snprintf(szWant, sizeof szWant, "season = %d\n", t.nSeason);
        CHECK(sRead("mods.txt").find(szWant) != std::string::npos);
        snprintf(szWant, sizeof szWant, "season_started = %d:%d\n", t.nSeason, (int)t.nStarted);
        CHECK(sRead("mods.txt").find(szWant) != std::string::npos);
    }

    // A season that started 31 days ago ends at this start: the next one begins.
    {
        const State t = Calendar(30, sToday());
        char szMods[160];
        snprintf(szMods, sizeof szMods, "season = %d\nseason_rotate = 30\nseason_started = %d:%d\n", t.nSeason + 5, t.nSeason + 5, (int)(sToday() - 31));
        sWrite("mods.txt", szMods);
        static int s_nWant;
        s_nWant = t.nSeason + 6;
        sStart([] {
            CHECK(d3_mod_start_int("season", 0) == s_nWant);
            int n = 0, d = 0;
            CHECK(d3_season_rotation(&n, &d) && n == s_nWant && d == 29);
        });
    }

    // Turned off again: the season stays where the rotation left it.
    {
        std::string s = sRead("mods.txt");
        size_t at = s.find("season_rotate = 30");
        CHECK(at != std::string::npos);
        s.replace(at, strlen("season_rotate = 30"), "season_rotate = 0");
        sWrite("mods.txt", s);
        static int s_nWant;
        s_nWant = Calendar(30, sToday()).nSeason + 6;
        sStart([] {
            CHECK(d3_mod_start_int("season", 0) == s_nWant);
            int n, d;
            CHECK(!d3_season_rotation(&n, &d));
        });
    }

    std::string sRm = "rm -rf '" + sgsSave + "'";
    system(sRm.c_str());
    if (sgnFailed)
    {
        fprintf(stderr, "%d check(s) failed\n", sgnFailed);
        return 1;
    }
    printf("season rotation: all checks passed\n");
    return 0;
}
