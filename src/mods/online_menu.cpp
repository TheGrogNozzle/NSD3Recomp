// Online servers in the game's Network Settings (docs/ONLINE.md): the list shows the
// servers this copy knows, "Add online server", "Remove an online server" (when there are
// any) and Local Communication. Blizzard's own Online, which a computer cannot reach, is not
// offered.
//
//  - Add asks for the server's address, then its passcode, in the console's OK/Cancel dialog
//    with a text field (src/mods/name_entry.cpp; the passcode shows as stars). The game then
//    checks both with the server (src/nn/ldn/online.h) while a "Connecting" message is up.
//    On a first visit with no key in the address, it shows the server's key fingerprint and
//    asks whether to trust it before the passcode is used; trusted, the key is kept with the
//    address, and the server is refused if its key ever changes.
//  - A server in the list is checked the same way with its saved passcode (asked again if
//    the server refuses it), then chosen: the game switches to Local Communication, which
//    then asks only that server for games.
//  - "LAN addresses" asks for addresses that Local Communication's scans then ask directly,
//    as D3_LDN_PEERS does (host or host:port, separated by commas): for a VPN such as
//    Tailscale, which carries no LAN broadcasts, and for phones, which have no environment.
//    They are kept in lan_peers.txt in the save folder (src/nn/ldn/ldn.cpp reads it).
//  - The list is servers.txt in the save folder, a line for each: name, address (with its
//    #key) and passcode, separated by tabs. Passcodes are remembered, as asked; the file
//    stays on this computer.
//  - "LAN Play (PS4)" (D3_MOD_PS4_LAN) is the game's own LAN play, as the PS4 version has it:
//    the main menu then has Find Game, and PS4s on the LAN find this copy's game.
//
// The patched UIConsoleNetworkOptionsNX64.cpp (cmake/DecompSources.cmake) calls the
// D3OnlineMenu functions below; the dialogs' per-frame work comes through name_entry.cpp's
// g_d3ModalUpdateHook.
#include "X/Client/Battlenet/Subsystems/ModalNotificationManager.h"
#include "X/Client/Console/GamerProfile.h"
#include "X/Client/UserInterface/Console/ConsoleModalNotificationManager.h"
#include "X/Client/UserInterface/Console/ConsoleScreenManager.h"
#include "X/Client/UserInterface/UIID.h"
#include "X/Common/OnlineService/Callback/Callback.h"
#include "X/Sigma/RefString.h"

#include "../nn/ldn/online.h"
#include "../nn/socket/ps4_lan.h"

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

extern "C" const char * d3_save_dir(void);  // src/nn/fs/fs.cpp
bool D3TextPromptShow(int32 nUserIndex, const char * szTitle, const char * szMessage, const char * szInitial, int nMaxChars,
                      bool bSecret, void (*done)(bool accepted, const char * text));  // name_entry.cpp
extern void (*g_d3ModalUpdateHook)();                                                  // name_entry.cpp
void D3OnlineUseLocalCommunication();   // the patched UIConsoleNetworkOptionsNX64.cpp
#ifdef D3_MOD_PS4_LAN
void D3OnlineUsePs4Lan();               // the same file
#endif

namespace {

struct Server {
    std::string name;
    std::string address;      // host[:port][#key]
    std::string passcode;
};

enum Kind { KIND_SERVER, KIND_ADD, KIND_REMOVE, KIND_PEERS, KIND_PS4_LAN, KIND_LOCAL };
enum { NETWORK_STATE_ONLINE = 0, NETWORK_STATE_LOCAL = 1 };   // the file's NetworkState
#ifdef D3_MOD_PS4_LAN
const int kPs4LanItems = 1;
#else
const int kPs4LanItems = 0;
#endif
const int kPartyAdHoc = 1;                                     // Console::Online::PARTY_ADHOC

std::string ListPath()
{
    return std::string(d3_save_dir()) + "/servers.txt";
}

// No tabs or line breaks in what is kept in the list; spaces around it go too, except in
// a passcode.
std::string Clean(const char * text, bool trim = true)
{
    std::string s;
    for (const char * p = text ? text : ""; *p; p++)
    {
        if (*p != '\t' && *p != '\n' && *p != '\r')
        {
            s += *p;
        }
    }
    while (trim && !s.empty() && s[0] == ' ')
    {
        s.erase(0, 1);
    }
    while (trim && !s.empty() && s[s.size() - 1] == ' ')
    {
        s.erase(s.size() - 1);
    }
    return s;
}

std::vector<Server> Load()
{
    std::vector<Server> list;
    FILE * f = fopen(ListPath().c_str(), "rb");
    if (!f)
    {
        return list;
    }
    char line[1024];
    while (fgets(line, sizeof(line), f))
    {
        std::string l = line;
        while (!l.empty() && (l[l.size() - 1] == '\n' || l[l.size() - 1] == '\r'))
        {
            l.erase(l.size() - 1);
        }
        size_t a = l.find('\t');
        size_t b = a == std::string::npos ? std::string::npos : l.find('\t', a + 1);
        if (b == std::string::npos)
        {
            continue;
        }
        Server s;
        s.name = l.substr(0, a);
        s.address = l.substr(a + 1, b - a - 1);
        s.passcode = l.substr(b + 1);
        if (!s.address.empty())
        {
            list.push_back(s);
        }
    }
    fclose(f);
    return list;
}

void Save(const std::vector<Server> & list)
{
    FILE * f = fopen(ListPath().c_str(), "wb");
    if (!f)
    {
        fprintf(stderr, "online: cannot write %s\n", ListPath().c_str());
        return;
    }
    for (const Server & s : list)
    {
        fprintf(f, "%s\t%s\t%s\n", s.name.c_str(), s.address.c_str(), s.passcode.c_str());
    }
    fclose(f);
}

// The address without its key, for people.
std::string Shown(const std::string & address)
{
    return address.substr(0, address.find('#'));
}

// What the dialog shows (read when it opens).
std::vector<Server> g_list;
// The server chosen last (its address), shown as selected when the dialog opens again.
std::string g_chosen;

// The dialog being worked through.
struct Flow {
    int32 controller = 0;
    int pendingKind = -1;          // chosen in the list, started once it closed
    int pendingIndex = -1;
    int editing = -1;              // the list's server being joined, or -1 for a new one
    int removing = -1;             // Remove: the server being asked about
    std::string address, passcode;
    ModalNotificationId waiting = INVALID_MODAL_NOTIFICATION_ID;
    bool checking = false;
    bool probing = false;          // a new server's key asked for, before its passcode
    d3_online_result result;
};
Flow g;

ConsoleModalNotificationManager & Manager()
{
    return ::Console::Screens::GetModalNotificationManager();
}

template <void (*Fn)(const UIID &)>
NotificationCallback Button()
{
    return OnlineService::internal::function_bind_0_1<void, const UIID &, Fn>();
}

void Nothing(const UIID &) {}

// An OK message, or an OK/Cancel question when there is a cancel.
void Tell(const char * title, const std::string & message, NotificationCallback ok, const NotificationCallback * cancel)
{
    NotificationCreationParams tParams;
    tParams.nControllerIndex = g.controller;
    tParams.uszTitle = title;
    tParams.uszMessage = message.c_str();
    tParams.tCallbacks.pfnOnClickOkButton = ok;
    if (cancel)
    {
        tParams.tCallbacks.pfnOnClickCancelButton = *cancel;
        Manager().SetOkCancelNotification(tParams);
    }
    else
    {
        Manager().SetOkNotification(tParams);
    }
}

void StartCheck();
void AskPasscode();

void StartCheck()
{
    if (!d3_online_check_start(g.address.c_str(), g.passcode.c_str()))
    {
        return;
    }
    NotificationCreationParams tParams;
    tParams.nControllerIndex = g.controller;
    tParams.uszTitle = "Online";
    const std::string message = "Connecting to " + Shown(g.address) + "...";
    tParams.uszMessage = message.c_str();
    g.waiting = Manager().SetMessageOnlyNotification(tParams);
    g.checking = true;
}

void OnPasscode(bool accepted, const char * text)
{
    if (!accepted)
    {
        return;
    }
    g.passcode = Clean(text, false);
    StartCheck();
}

void AskPasscode()
{
    const std::string message = "Type the passcode for " + Shown(g.address) + ".";
    if (!D3TextPromptShow(g.controller, "Passcode", message.c_str(), "", 64, true, OnPasscode))
    {
        fprintf(stderr, "online: cannot ask for the passcode now\n");
    }
}

void OnAddress(bool accepted, const char * text)
{
    if (!accepted)
    {
        return;
    }
    g.address = Clean(text);
    // A link as some servers' owners may write it: d3s://host:port#key.
    if (g.address.compare(0, 6, "d3s://") == 0)
    {
        g.address.erase(0, 6);
    }
    if (g.address.empty())
    {
        return;
    }
    g.editing = -1;
    for (size_t i = 0; i < g_list.size(); i++)
    {
        if (Shown(g_list[i].address) == Shown(g.address))
        {
            g.editing = (int)i;     // already in the list: that entry is updated
            if (g.address.find('#') == std::string::npos)
            {
                g.address = g_list[i].address;     // with the key trusted before
            }
        }
    }
    if (g.address.find('#') == std::string::npos)
    {
        // Its key first: the fingerprint is shown before a passcode is typed.
        g.probing = true;
        g.passcode.clear();
        StartCheck();
        return;
    }
    AskPasscode();
}

void OnTrust(const UIID &)
{
    fprintf(stderr, "online: trusted %s (fingerprint %s)\n", Shown(g.address).c_str(), g.result.fingerprint);
    g.address = Shown(g.address) + "#" + g.result.key;
    if (g.probing)
    {
        g.probing = false;
        AskPasscode();
        return;
    }
    StartCheck();
}

void OnRetryPasscode(const UIID &)
{
    AskPasscode();
}

void Chosen()
{
    // Named as the server's party calls itself (its address if it has no name); a name
    // changed in servers.txt is kept.
    Server s;
    s.name = g.result.name[0] ? Clean(g.result.name) : Shown(g.address);
    s.address = g.address;
    s.passcode = g.passcode;
    g_list = Load();
    int at = -1;
    for (size_t i = 0; i < g_list.size(); i++)
    {
        if (Shown(g_list[i].address) == Shown(s.address))
        {
            at = (int)i;
        }
    }
    if (at >= 0)
    {
        if (!g_list[at].name.empty())
        {
            s.name = g_list[at].name;
        }
        g_list[at] = s;
    }
    else
    {
        g_list.push_back(s);
    }
    Save(g_list);
    g_chosen = s.address;
    d3_online_select(s.address.c_str(), s.passcode.c_str());
    d3_ps4_lan_set(0);
    fprintf(stderr, "online: chose '%s' (%s)\n", s.name.c_str(), Shown(s.address).c_str());
    D3OnlineUseLocalCommunication();
    Tell("Online", "Connected to " + s.name + ". Its game is listed with the games nearby.", Button<Nothing>(), NULL);
}

void Checked()
{
    g.checking = false;
    if (g.waiting != INVALID_MODAL_NOTIFICATION_ID)
    {
        Manager().RemoveNotification(g.waiting);
        g.waiting = INVALID_MODAL_NOTIFICATION_ID;
    }
    const d3_online_result & r = g.result;
    const NotificationCallback kCancel = Button<Nothing>();
    fprintf(stderr, "online: %s answered %d%s%s\n", Shown(g.address).c_str(), r.status, r.message[0] ? ": " : "", r.message);
    if (g.probing && r.status != D3_ONLINE_NEW_KEY)
    {
        g.probing = false;
        if (r.status == D3_ONLINE_OK || r.status == D3_ONLINE_WRONG_CODE)
        {
            AskPasscode();      // its key was already known here (or it takes an empty passcode)
            return;
        }
    }
    switch (r.status)
    {
    case D3_ONLINE_OK:
        Chosen();
        break;
    case D3_ONLINE_NEW_KEY:
        Tell("New server",
             "This is the first visit to " + Shown(g.address) + ". Its key's fingerprint is " + r.fingerprint +
                 ". Check it with the server's owner. Trust this server?",
             Button<OnTrust>(), &kCancel);
        break;
    case D3_ONLINE_WRONG_CODE:
        Tell("Wrong passcode", "The server refused the passcode. Type it again?", Button<OnRetryPasscode>(), &kCancel);
        break;
    case D3_ONLINE_KEY_CHANGED:
        Tell("Server key changed",
             "The server at " + Shown(g.address) + " is not the one you trusted before (its key's fingerprint is now " +
                 r.fingerprint + "). If its owner made a new key, remove the server and add it again.",
             Button<Nothing>(), NULL);
        break;
    default:
        Tell("Cannot connect", "Cannot connect to " + Shown(g.address) + ": " + r.message, Button<Nothing>(), NULL);
        break;
    }
}

void AskRemove();

void OnRemoveYes(const UIID &)
{
    g_list = Load();
    if (g.removing >= 0 && g.removing < (int)g_list.size())
    {
        if (g_list[g.removing].address == g_chosen)
        {
            g_chosen.clear();
            d3_online_select(NULL, NULL);
        }
        fprintf(stderr, "online: removed %s\n", Shown(g_list[g.removing].address).c_str());
        g_list.erase(g_list.begin() + g.removing);
        Save(g_list);
    }
    AskRemove();
}

void OnRemoveNo(const UIID &)
{
    g.removing++;
    AskRemove();
}

// One server at a time: Yes removes it, Cancel keeps it and asks about the next.
void AskRemove()
{
    g_list = Load();
    if (g.removing < 0 || g.removing >= (int)g_list.size())
    {
        return;
    }
    const Server & s = g_list[g.removing];
    const NotificationCallback no = Button<OnRemoveNo>();
    const std::string shown = s.name.empty() || s.name == Shown(s.address) ? Shown(s.address) : s.name + " (" + Shown(s.address) + ")";
    Tell("Remove an online server", "Remove " + shown + " from the list?", Button<OnRemoveYes>(), &no);
}

// LAN addresses: kept, then Local Communication (which asks them) is chosen.
void OnPeers(bool accepted, const char * text)
{
    if (!accepted)
    {
        return;
    }
    std::string peers;
    for (char c : Clean(text))
    {
        // "a b", "a;b" and "a, b" all become "a,b".
        const bool cut = c == ' ' || c == ';' || c == ',';
        if (!cut)
        {
            peers += c;
        }
        else if (!peers.empty() && peers[peers.size() - 1] != ',')
        {
            peers += ',';
        }
    }
    while (!peers.empty() && peers[peers.size() - 1] == ',')
    {
        peers.erase(peers.size() - 1);
    }
    if (!d3_lan_peers_set(peers.c_str()))
    {
        Tell("LAN addresses", "Cannot save the LAN addresses in the save folder.", Button<Nothing>(), NULL);
        return;
    }
    g_chosen.clear();
    d3_online_select(NULL, NULL);
    D3OnlineUseLocalCommunication();
    std::string shown = peers;
    for (size_t at = 0; (at = shown.find(',', at)) != std::string::npos; at += 2)
    {
        shown.replace(at, 1, ", ");
    }
    Tell("LAN addresses",
         peers.empty() ? std::string("No LAN addresses: Local Communication finds games on this network only.")
                       : "Local Communication now also asks " + shown + " for games. Their games are listed with the games nearby.",
         Button<Nothing>(), NULL);
}

void AskPeers()
{
    char current[1024];
    d3_lan_peers_get(current, sizeof(current));
    if (!D3TextPromptShow(g.controller, "LAN addresses",
                          "Type the addresses of other players' computers or phones, separated by commas (host or host:port). "
                          "For a VPN such as Tailscale, where games are not found by themselves. Leave it empty for none.",
                          current, 200, false, OnPeers))
    {
        fprintf(stderr, "online: cannot ask for the LAN addresses now\n");
    }
}

void Update()
{
    if (g.checking && d3_online_check_poll(&g.result))
    {
        Checked();
    }
}

struct Install {
    Install() { g_d3ModalUpdateHook = Update; }
} g_install;

Kind KindOf(int index)
{
    const int n = (int)g_list.size();
    if (index < n)
    {
        return KIND_SERVER;
    }
    if (index == n)
    {
        return KIND_ADD;
    }
    if (n > 0 && index == n + 1)
    {
        return KIND_REMOVE;
    }
    if (index == n + (n > 0 ? 2 : 1))
    {
        return KIND_PEERS;
    }
    return kPs4LanItems && index == n + (n > 0 ? 3 : 2) ? KIND_PS4_LAN : KIND_LOCAL;
}

}  // namespace

// The dialog is opening: the list is read again (the file may have been changed by hand).
void D3OnlineMenuOpen()
{
    g_list = Load();
}

// The list's length: the servers, Add, Remove (when there are servers), LAN addresses, LAN
// Play (PS4) (in builds with it), Local Communication.
int D3OnlineMenuItemCount()
{
    return (int)g_list.size() + (g_list.empty() ? 3 : 4) + kPs4LanItems;
}

// Which of the file's two pictures the item shows: Online's or Local Communication's.
int D3OnlineMenuIconKind(int index)
{
    return KindOf(index) == KIND_LOCAL || KindOf(index) == KIND_PEERS || KindOf(index) == KIND_PS4_LAN
        ? NETWORK_STATE_LOCAL : NETWORK_STATE_ONLINE;
}

// The item's words (Local Communication keeps the game's own).
void D3OnlineMenuLabel(int index, CRefString & sText)
{
    switch (KindOf(index))
    {
    case KIND_SERVER:
        if (g_list[index].name.empty() || g_list[index].name == Shown(g_list[index].address))
        {
            sText = Shown(g_list[index].address).c_str();
        }
        else
        {
            sText = (g_list[index].name + "  (" + Shown(g_list[index].address) + ")").c_str();
        }
        break;
    case KIND_ADD:
        sText = "Add online server";
        break;
    case KIND_REMOVE:
        sText = "Remove an online server";
        break;
    case KIND_PEERS:
    {
        // The list's box holds about 34 characters: the first address, and how many more.
        char peers[1024];
        d3_lan_peers_get(peers, sizeof(peers));
        std::vector<std::string> all;
        for (const char * p = peers; *p;)
        {
            const char * end = strchr(p, ',');
            const std::string one(p, end ? (size_t)(end - p) : strlen(p));
            if (!one.empty())
            {
                all.push_back(one);
            }
            p = end ? end + 1 : p + one.size();
        }
        std::string label = "LAN addresses (for VPNs)";
        if (!all.empty())
        {
            label = "LAN addresses: " + all[0];
            if (all.size() > 1)
            {
                label += " +" + std::to_string(all.size() - 1);
            }
            if (label.size() > 32)
            {
                label = "LAN addresses (" + std::to_string(all.size()) + ")";
            }
        }
        sText = label.c_str();
        break;
    }
    case KIND_PS4_LAN:
        sText = "LAN Play (PS4)";
        break;
    case KIND_LOCAL:
        break;
    }
}

// The item selected when the dialog opens: the server chosen, or Local Communication.
int D3OnlineMenuSelectedIndex(int bAdHoc)
{
    (void)bAdHoc;
    const int count = D3OnlineMenuItemCount();
    fprintf(stderr, "online: menu opens with %d servers, chosen '%s'\n", (int)g_list.size(), Shown(g_chosen).c_str());
    if (kPs4LanItems && d3_ps4_lan_active())
    {
        return count - 2;
    }
    if (!g_chosen.empty())
    {
        for (size_t i = 0; i < g_list.size(); i++)
        {
            if (g_list[i].address == g_chosen)
            {
                return (int)i;
            }
        }
    }
    return count - 1;
}

// What the game's own code does with the item: Local Communication's state (the only one
// left to it).
int D3OnlineMenuState(int index)
{
    (void)index;
    return kPartyAdHoc;
}

// The player accepted an item. True when it is this mod's (a server, Add, Remove, LAN addresses): the
// patched code closes the dialog and calls D3OnlineMenuStart. Local Communication goes
// back to the LAN and is left to the game.
bool D3OnlineMenuAccept(int32 nControllerIndex, int index)
{
    const Kind kind = KindOf(index);
    if (kind == KIND_LOCAL)
    {
        g_chosen.clear();
        d3_online_select(NULL, NULL);
        d3_ps4_lan_set(0);
        return false;
    }
    if (g.checking)
    {
        return true;     // still connecting: nothing more until that is answered
    }
    g.controller = nControllerIndex;
    g.pendingKind = kind;
    g.pendingIndex = index;
    return true;
}

void D3OnlineMenuStart()
{
    const int kind = g.pendingKind;
    g.pendingKind = -1;
    switch (kind)
    {
    case KIND_SERVER:
        if (g.pendingIndex < 0 || g.pendingIndex >= (int)g_list.size())
        {
            return;
        }
        g.editing = g.pendingIndex;
        g.probing = false;
        g.address = g_list[g.pendingIndex].address;
        g.passcode = g_list[g.pendingIndex].passcode;
        if (g.passcode.empty())
        {
            AskPasscode();
        }
        else
        {
            StartCheck();
        }
        break;
    case KIND_ADD:
        g.probing = false;
        if (!D3TextPromptShow(g.controller, "Add online server",
                              "Type the server's address (host or host:port), or the link its owner gave you.", "", 200, false,
                              OnAddress))
        {
            fprintf(stderr, "online: cannot ask for the address now\n");
        }
        break;
    case KIND_REMOVE:
        g.removing = 0;
        AskRemove();
        break;
    case KIND_PEERS:
        AskPeers();
        break;
#ifdef D3_MOD_PS4_LAN
    case KIND_PS4_LAN:
        g_chosen.clear();
        d3_online_select(NULL, NULL);
        d3_ps4_lan_set(1);
        D3OnlineUsePs4Lan();
        break;
#endif
    default:
        break;
    }
}
