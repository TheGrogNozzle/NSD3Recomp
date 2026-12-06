// Checks local co-op's per-controller profiles (src/nn/account/account.cpp): which profile each
// player's controller signs in with, that a controller keeps its profile on the next start and
// in another player slot, that profile 1 stays player 1's, that two pads of one model with no
// serial number get a profile each, the guest setting, and names from profiles.txt. No game
// files are needed:
//
//   c++ -std=c++17 -g -fsanitize=address,undefined -I src -I src/compat tools/test_profiles.cpp \
//       src/nn/account/account.cpp -pthread -o build/test_profiles && build/test_profiles
#include "nn/nn_types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <unistd.h>

namespace nn { namespace account {
struct UserSelectionSettings {
    Uid invalidUidList[8];
    bool isSkipEnabled;
    bool isNetworkServiceAccountRequired;
    bool showSkipButton;
    bool additionalSelect;
};
Result ShowUserSelector(Uid * out, const UserSelectionSettings & settings);
Result GetNickname(Nickname * out, const Uid & user);
}}
namespace Console { namespace GamerProfile { void D3AccountSigningIn(int32_t player); }}

// What account.cpp asks the rest of the port.
static std::string g_saveDir;
static const char * g_keys[4];
static const char * g_coopSaves = "";
extern "C" const char * d3_save_dir(void) { return g_saveDir.c_str(); }
extern "C" int d3_input_player_key(int player, char * out, int size)
{
    snprintf(out, size, "%s", player >= 0 && player < 4 && g_keys[player] ? g_keys[player] : "");
    return out[0] != 0;
}
extern "C" const char * d3_mod_str(const char *) { return g_coopSaves; }

static int g_failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #x); g_failures++; } } while (0)

// The players signed in, by profile number (0 = nobody), as SignIn's list of ids to leave out.
static int g_signedIn[4];

// Player <player> joins, as GamerProfile::SignIn does it; the profile they get, 0 for a guest.
static int Join(int player)
{
    nn::account::UserSelectionSettings settings;
    memset(&settings, 0, sizeof settings);
    int n = 0;
    for (int p = 0; p < 4; p++)
    {
        if (g_signedIn[p])
        {
            settings.invalidUidList[n++] = nn::account::Uid{{static_cast<uint64_t>(g_signedIn[p]), 0x4433000000000000ull}};
        }
    }
    Console::GamerProfile::D3AccountSigningIn(player);
    nn::account::Uid user;
    nn::account::ShowUserSelector(&user, settings);
    const int profile = user.data[0] == 0 && user.data[1] == 0 ? 0 : static_cast<int>(user.data[0]);
    CHECK(profile == 0 || user.data[1] == 0x4433000000000000ull);
    g_signedIn[player] = profile;
    return profile;
}

static void LeaveAll()
{
    memset(g_signedIn, 0, sizeof g_signedIn);
}

static std::string Name(int profile)
{
    nn::account::Nickname name;
    nn::account::GetNickname(&name, nn::account::Uid{{static_cast<uint64_t>(profile), 0x4433000000000000ull}});
    return name.name;
}

int main()
{
    char dir[] = "/tmp/d3-profiles-XXXXXX";
    if (!mkdtemp(dir))
    {
        perror("mkdtemp");
        return 1;
    }
    g_saveDir = dir;

    // Player 1 is always profile 1 (the save folder earlier versions used).
    g_keys[0] = "model:xbox";
    g_keys[1] = "serial:aa";
    g_keys[2] = "serial:bb";
    CHECK(Join(0) == 1);
    CHECK(Join(1) == 2);
    CHECK(Join(2) == 3);
    // Player 3 leaves and joins again: same profile.
    g_signedIn[2] = 0;
    CHECK(Join(2) == 3);

    // Next start: the pads come up in the other order. Each keeps its own profile.
    LeaveAll();
    g_keys[1] = "serial:bb";
    g_keys[2] = "serial:aa";
    CHECK(Join(0) == 1);
    CHECK(Join(2) == 2);
    CHECK(Join(1) == 3);

    // A new pad gets the lowest profile nobody's pad has, not one bound to a pad that is away.
    LeaveAll();
    g_keys[1] = "serial:cc";
    g_keys[2] = nullptr;
    CHECK(Join(0) == 1);
    CHECK(Join(1) == 4);

    // Two pads of one model and no serial: the first is bound to the model, the second still
    // gets a profile of its own (unbound, so it is given by order on each start).
    LeaveAll();
    g_keys[1] = "model:pro";
    g_keys[2] = "model:pro";
    CHECK(Join(0) == 1);
    CHECK(Join(1) == 5);
    CHECK(Join(2) == 6);
    LeaveAll();
    CHECK(Join(0) == 1);
    CHECK(Join(1) == 5);
    CHECK(Join(2) == 6);

    // A player without a controller (the keyboard) and no player named: a free profile.
    LeaveAll();
    g_keys[1] = nullptr;
    CHECK(Join(0) == 1);
    CHECK(Join(1) == 6);

    // Once everyone has signed out, player 2 signing in first from the title screen still plays
    // their own profile (the very first sign-in at start-up is the game's preselected user,
    // profile 1, and does not come here); player 1 then gets profile 1.
    LeaveAll();
    g_keys[1] = "serial:aa";
    CHECK(Join(1) == 2);
    CHECK(Join(0) == 1);

    // Guests: players 2-4 join with no account, player 1 keeps profile 1.
    LeaveAll();
    g_coopSaves = "guest";
    CHECK(Join(0) == 1);
    CHECK(Join(1) == 0);
    g_coopSaves = "own";

    // Every profile in use (the list SignIn passes holds up to 8): a guest, never someone else's.
    {
        nn::account::UserSelectionSettings settings;
        memset(&settings, 0, sizeof settings);
        for (int n = 1; n <= 8; n++)
        {
            settings.invalidUidList[n - 1] = nn::account::Uid{{static_cast<uint64_t>(n), 0x4433000000000000ull}};
        }
        Console::GamerProfile::D3AccountSigningIn(1);
        nn::account::Uid user = {{1, 1}};
        nn::account::ShowUserSelector(&user, settings);
        CHECK(user.data[0] == 0 && user.data[1] == 0);
    }

    // Names: "Player N", or the name written in profiles.txt.
    CHECK(Name(2) == "Player 2");
    std::string path = g_saveDir + "/profiles.txt";
    FILE * f = fopen(path.c_str(), "r");
    CHECK(f != nullptr);
    std::string text;
    if (f)
    {
        char line[256];
        while (fgets(line, sizeof line, f))
        {
            text += line;
        }
        fclose(f);
    }
    CHECK(text.find("2 serial:aa -\n") != std::string::npos);
    CHECK(text.find("3 serial:bb -\n") != std::string::npos);
    CHECK(text.find("5 model:pro -\n") != std::string::npos);
    CHECK(text.find("6 ") == std::string::npos);

    unlink(path.c_str());
    rmdir(dir);
    if (g_failures)
    {
        fprintf(stderr, "%d checks failed\n", g_failures);
        return 1;
    }
    printf("profiles: all checks passed\n");
    return 0;
}
