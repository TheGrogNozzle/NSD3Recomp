// nn::account: user profiles. The port has no Nintendo network account.
//
// Profile 1 is the one local user the port always had: player 1 (the keyboard and first
// controller) signs in with it at start-up, and its save folder is the one earlier versions
// used, so nothing moves. D3_PLAYER_NAME sets its nickname.
//
// Local co-op: when player 2, 3 or 4 joins, the game asks the Switch's user picker for an account
// (ShowUserSelector, from GamerProfile::SignIn). The port answers with that player's own profile,
// bound to the controller ("Local co-op saves", setting coop_saves): each profile has a save
// folder of its own, so every pad keeps its own heroes, stash and Paragon levels. The save
// folder's profiles.txt remembers which controller plays which profile, by serial number where
// the controller reports one, else by model; a controller seen for the first time gets the
// lowest free profile from 2 up. Its lines are "<profile> <controller> <name>": a name written
// there (read once a run, so edit it with the game closed) or D3_PLAYER_NAME_<profile> names the
// profile, else it is "Player <profile>".
//
// coop_saves "guest" answers with no account instead: the joining player is the game's guest,
// whose heroes are not kept. Earlier versions signed every player in as profile 1, so two
// players shared one save folder and each saved over the other's account.
#include "nn/nn_types.h"

#include "compat/d3_mod_settings.h"
#include "host/window.h"

#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp

namespace {

const int kProfiles = 8;  // the user picker's list of profiles already signed in holds 8

// Profile <n> (1-8). Profile 1 is the port's original user; its save folder keeps its name.
nn::account::Uid ProfileUid(int n)
{
    return nn::account::Uid{{static_cast<uint64_t>(n), 0x4433000000000000ull}};
}

const nn::account::Uid kLocalUser = ProfileUid(1);

// The profile a user id is, or 0.
int ProfileOf(const nn::account::Uid & user)
{
    return user.data[1] == 0x4433000000000000ull && user.data[0] >= 1 && user.data[0] <= kProfiles
        ? static_cast<int>(user.data[0]) : 0;
}

// The player SignIn is choosing an account for (GamerProfileNX64.cpp, patched in by
// cmake/DecompSources.cmake), or -1 when nothing said so.
int g_signingIn = -1;

// profiles.txt, in the save folder: one line a profile from 2 up, "<n> <controller key> <name>",
// "-" for a key or name not given yet.
struct Profile
{
    char key[80];
    char name[33];
};

std::mutex g_profilesLock;
Profile g_profiles[kProfiles + 1];  // by number, 2..kProfiles used
bool g_profilesRead;

void ProfilesPath(char * path, size_t size)
{
    snprintf(path, size, "%s/profiles.txt", d3_save_dir());
}

void ReadProfiles()
{
    if (g_profilesRead)
    {
        return;
    }
    g_profilesRead = true;
    memset(g_profiles, 0, sizeof g_profiles);
    char path[4200];
    ProfilesPath(path, sizeof path);
    FILE * f = fopen(path, "r");
    if (!f)
    {
        return;
    }
    char line[256];
    while (fgets(line, sizeof line, f))
    {
        int n = 0, used = 0;
        char key[80] = "";
        if (line[0] == '#' || sscanf(line, "%d %79s %n", &n, key, &used) < 2 || n < 2 || n > kProfiles)
        {
            continue;
        }
        Profile & profile = g_profiles[n];
        snprintf(profile.key, sizeof profile.key, "%s", strcmp(key, "-") == 0 ? "" : key);
        const char * name = used > 0 ? line + used : "";
        size_t length = strcspn(name, "\r\n");
        if (length >= sizeof profile.name)
        {
            length = sizeof profile.name - 1;
        }
        memcpy(profile.name, name, length);
        profile.name[length] = 0;
        if (strcmp(profile.name, "-") == 0)
        {
            profile.name[0] = 0;
        }
    }
    fclose(f);
}

// Writes profiles.txt whole, through a new file, so a crash midway leaves the old one.
void WriteProfiles()
{
    char path[4200], temp[4300];
    ProfilesPath(path, sizeof path);
    snprintf(temp, sizeof temp, "%s.new", path);
    FILE * f = fopen(temp, "w");
    if (!f)
    {
        fprintf(stderr, "profiles: cannot write %s\n", temp);
        return;
    }
    fprintf(f, "# Local co-op: which controller plays which save profile (profile 1 is player 1's).\n"
               "# <profile> <controller> <name>. Change a name here; delete a line to free its profile.\n");
    for (int n = 2; n <= kProfiles; n++)
    {
        const Profile & profile = g_profiles[n];
        if (profile.key[0] || profile.name[0])
        {
            fprintf(f, "%d %s %s\n", n, profile.key[0] ? profile.key : "-", profile.name[0] ? profile.name : "-");
        }
    }
    fclose(f);
    remove(path);
    if (rename(temp, path) != 0)
    {
        fprintf(stderr, "profiles: cannot replace %s\n", path);
    }
}

bool InList(const nn::account::Uid * list, int count, int n)
{
    for (int i = 0; i < count; i++)
    {
        if (ProfileOf(list[i]) == n)
        {
            return true;
        }
    }
    return false;
}

// Whether a controller with this key is attached for a player other than <player>.
bool KeyAttachedElsewhere(const char * key, int player)
{
    char other[80];
    for (int p = 0; p < 4; p++)
    {
        if (p != player && d3_input_player_key(p, other, sizeof other) && strcmp(other, key) == 0)
        {
            return true;
        }
    }
    return false;
}

// The profile player <player> (0-3) plays, not one of the <taken> already signed in; 0 if none.
int PickProfile(int player, const nn::account::Uid * taken, int takenCount)
{
    // Player 1, or a sign-in the patch did not name: profile 1 when it is free.
    if (player <= 0 && !InList(taken, takenCount, 1))
    {
        return 1;
    }
    char key[80] = "";
    if (player >= 0)
    {
        d3_input_player_key(player, key, sizeof key);
    }
    std::lock_guard<std::mutex> lock(g_profilesLock);
    ReadProfiles();
    // The profile this controller played before.
    if (key[0])
    {
        for (int n = 2; n <= kProfiles; n++)
        {
            if (strcmp(g_profiles[n].key, key) == 0 && !InList(taken, takenCount, n))
            {
                return n;
            }
        }
    }
    // Else the lowest free profile no controller has; then one whose controller is not here.
    int pick = 0;
    for (int pass = 0; pass < 2 && !pick; pass++)
    {
        for (int n = 2; n <= kProfiles && !pick; n++)
        {
            const Profile & profile = g_profiles[n];
            if (InList(taken, takenCount, n))
            {
                continue;
            }
            if (pass == 0 ? !profile.key[0] : !KeyAttachedElsewhere(profile.key, player))
            {
                pick = n;
            }
        }
    }
    if (!pick)
    {
        return 0;
    }
    // Bind the controller to it, unless another profile already has its key (a second pad of
    // the same model with no serial number): then it plays the profile it is given each time.
    bool bound = !key[0];
    for (int n = 2; n <= kProfiles && !bound; n++)
    {
        bound = strcmp(g_profiles[n].key, key) == 0;
    }
    if (!bound && !g_profiles[pick].key[0])
    {
        snprintf(g_profiles[pick].key, sizeof g_profiles[pick].key, "%s", key);
        WriteProfiles();
    }
    return pick;
}

// What the network-account calls answer: module 124 (account), "not available".
nn::Result NoNetworkAccount()
{
    return nn::Result{124u | 100u << 9};
}

}  // namespace

// GamerProfileNX64.cpp's SignIn names the player before it asks for an account
// (cmake/DecompSources.cmake). Its hook sits inside namespace Console::GamerProfile.
void D3AccountSigningIn(int player)
{
    g_signingIn = player;
}

namespace Console { namespace GamerProfile {
void D3AccountSigningIn(int32_t player)
{
    ::D3AccountSigningIn(player);
}
}}  // namespace Console::GamerProfile

namespace nn { namespace account {

struct UserHandle {
    uint64_t data[2];
    uintptr_t context;
};

class AsyncContext {
public:
    AsyncContext();
    ~AsyncContext();
    Result HasDone(bool * done);
    Result GetResult();

private:
    uint64_t m_storage[4];
};

AsyncContext::AsyncContext() : m_storage{}
{
}

AsyncContext::~AsyncContext()
{
}

// Nothing here is ever started, so it is always finished, with a failure.
Result AsyncContext::HasDone(bool * done)
{
    *done = true;
    return ResultSuccess();
}

Result AsyncContext::GetResult()
{
    return NoNetworkAccount();
}

void Initialize()
{
}

Result ListAllUsers(int * count, Uid * users, int capacity)
{
    *count = 0;
    if (capacity > 0)
    {
        users[0] = kLocalUser;
        *count = 1;
    }
    return ResultSuccess();
}

Result GetNickname(Nickname * out, const Uid & user)
{
    memset(out, 0, sizeof(*out));
    const int n = ProfileOf(user);
    if (n <= 1)
    {
        const char * name = getenv("D3_PLAYER_NAME");
        strncpy(out->name, name && *name ? name : "Player", sizeof(out->name) - 1);
        return ResultSuccess();
    }
    char variable[32];
    snprintf(variable, sizeof variable, "D3_PLAYER_NAME_%d", n);
    const char * name = getenv(variable);
    if (name && *name)
    {
        strncpy(out->name, name, sizeof(out->name) - 1);
        return ResultSuccess();
    }
    {
        std::lock_guard<std::mutex> lock(g_profilesLock);
        ReadProfiles();
        if (g_profiles[n].name[0])
        {
            strncpy(out->name, g_profiles[n].name, sizeof(out->name) - 1);
            return ResultSuccess();
        }
    }
    snprintf(out->name, sizeof(out->name), "Player %d", n);
    return ResultSuccess();
}

Result OpenUser(UserHandle * out, const Uid & user)
{
    out->data[0] = user.data[0];
    out->data[1] = user.data[1];
    out->context = 0;
    return ResultSuccess();
}

Result OpenPreselectedUser(UserHandle * out)
{
    return OpenUser(out, kLocalUser);
}

void CloseUser(const UserHandle &)
{
}

Result GetUserId(Uid * out, const UserHandle & handle)
{
    out->data[0] = handle.data[0];
    out->data[1] = handle.data[1];
    return ResultSuccess();
}

// The Switch would show its user picker. The port picks for the player: their controller's own
// profile, or the guest (an all-zero id, the picker's Skip) with coop_saves "guest" or when all
// profiles are in use. The settings start with the 8 ids already signed in (zero past the last).
struct UserSelectionSettings {
    Uid invalidUidList[8];
    bool isSkipEnabled;
    bool isNetworkServiceAccountRequired;
    bool showSkipButton;
    bool additionalSelect;
};

Result ShowUserSelector(Uid * out, const UserSelectionSettings & settings)
{
    const int player = g_signingIn;
    g_signingIn = -1;
    int taken = 0;
    while (taken < 8 && (settings.invalidUidList[taken].data[0] || settings.invalidUidList[taken].data[1]))
    {
        taken++;
    }
    const char * mode = d3_mod_str("coop_saves");
    const bool guest = mode && strcasecmp(mode, "guest") == 0;
    int n = 0;
    if (!guest || taken == 0)
    {
        n = PickProfile(player, settings.invalidUidList, taken);
    }
    *out = n ? ProfileUid(n) : Uid{{0, 0}};
    if (n)
    {
        Nickname name;
        GetNickname(&name, *out);
        fprintf(stderr, "profiles: player %d plays profile %d (%s)\n", player + 1, n, name.name);
    }
    else
    {
        fprintf(stderr, "profiles: player %d joins as a guest\n", player + 1);
    }
    return ResultSuccess();
}

// ---- Nintendo network account: never available ----

Result IsNetworkServiceAccountAvailable(bool * available, const UserHandle &)
{
    *available = false;
    return ResultSuccess();
}

Result GetNetworkServiceAccountId(NetworkServiceAccountId *, const UserHandle &) { return NoNetworkAccount(); }
Result EnsureNetworkServiceAccountAvailable(const UserHandle &) { return NoNetworkAccount(); }
Result LoadNetworkServiceAccountIdTokenCache(unsigned long *, char *, unsigned long, const UserHandle &) { return NoNetworkAccount(); }
Result ShowLicenseRequirementsForNetworkService(const UserHandle &) { return NoNetworkAccount(); }
Result EnsureNetworkServiceAccountIdTokenCacheAsync(AsyncContext *, const UserHandle &) { return NoNetworkAccount(); }

}}  // namespace nn::account
