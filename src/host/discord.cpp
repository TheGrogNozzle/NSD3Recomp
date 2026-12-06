// Discord presence: what the player is doing, on their Discord profile (setting discord, on by
// default; src/mods/presence.cpp works out the text). Only with Discord's desktop program
// running on this computer: this talks to it over its local IPC socket (a named pipe on
// Windows, \\.\pipe\discord-ipc-N; a Unix socket elsewhere, discord-ipc-N in
// XDG_RUNTIME_DIR, TMPDIR or /tmp, or Flatpak's and Snap's folders in them). Nothing goes over
// the network from here, and nothing happens when Discord isn't running.
//
// Discord shows a presence under an application made in its developer portal: its id is the
// setting discord_app (the build's -DD3_MOD_DISCORD_APP=<id>). Without one, nothing is sent.
// Its art (setting discord_image: the name of an image uploaded to that application, shown
// large beside the text) is the application's own, uploaded there: none is in this project.
//
// The protocol: frames of a little-endian opcode and length, then JSON. Opcode 0 is the
// handshake ({"v":1,"client_id":...}), answered by a READY frame; opcode 1 a command,
// SET_ACTIVITY here, each answered by a frame of its own. A thread of its own connects, sends
// the newest presence when it changes, and tries again every 15 seconds while Discord is closed.
#include "../compat/d3_mod_settings.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#if defined(__ANDROID__) || defined(D3_IOS) || defined(D3_HEADLESS_HOST) || defined(D3_DEDICATED_PROBE)
#define D3_NO_DISCORD 1
#endif

#ifndef D3_NO_DISCORD
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif
#endif

namespace {

#ifndef D3_NO_DISCORD

std::mutex g_mutex;
std::condition_variable g_wake;
std::string g_wanted;      // the newest presence, as SET_ACTIVITY's activity (or "null")
bool g_started;
std::atomic<long long> g_since{0};  // when the game started, Unix seconds: Discord shows the time played

std::string Escape(const char * s)
{
    std::string out;
    for (; s && *s; s++)
    {
        const unsigned char c = static_cast<unsigned char>(*s);
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += static_cast<char>(c);
        }
        else if (c < 0x20)
        {
            char hex[8];
            snprintf(hex, sizeof hex, "\\u%04x", c);
            out += hex;
        }
        else
        {
            out += static_cast<char>(c);
        }
    }
    return out;
}

#ifdef _WIN32
using Connection = HANDLE;
const Connection kNone = INVALID_HANDLE_VALUE;

Connection Open()
{
    for (int i = 0; i < 10; i++)
    {
        wchar_t name[64];
        swprintf(name, 64, L"\\\\.\\pipe\\discord-ipc-%d", i);
        HANDLE h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE)
        {
            return h;
        }
    }
    return kNone;
}

bool WriteAll(Connection c, const void * data, size_t n)
{
    DWORD done = 0;
    return WriteFile(c, data, static_cast<DWORD>(n), &done, NULL) && done == n;
}

bool ReadAll(Connection c, void * data, size_t n)
{
    char * p = static_cast<char *>(data);
    while (n)
    {
        DWORD got = 0;
        if (!ReadFile(c, p, static_cast<DWORD>(n), &got, NULL) || got == 0)
        {
            return false;
        }
        p += got;
        n -= got;
    }
    return true;
}

void Close(Connection c)
{
    CloseHandle(c);
}
#else
using Connection = int;
const Connection kNone = -1;

Connection Open()
{
    const char * vars[] = {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"};
    std::string dirs[5];
    int count = 0;
    for (const char * var : vars)
    {
        const char * dir = getenv(var);
        if (dir && *dir)
        {
            dirs[count++] = dir;
        }
    }
    dirs[count++] = "/tmp";
    const char * subs[] = {"", "/app/com.discordapp.Discord", "/snap.discord", "/app/dev.vencord.Vesktop"};
    for (int d = 0; d < count; d++)
    {
        for (const char * sub : subs)
        {
            for (int i = 0; i < 10; i++)
            {
                sockaddr_un address;
                memset(&address, 0, sizeof address);
                address.sun_family = AF_UNIX;
                int n = snprintf(address.sun_path, sizeof address.sun_path, "%s%s/discord-ipc-%d", dirs[d].c_str(), sub, i);
                if (n <= 0 || n >= static_cast<int>(sizeof address.sun_path))
                {
                    continue;
                }
                int s = socket(AF_UNIX, SOCK_STREAM, 0);
                if (s < 0)
                {
                    return kNone;
                }
#ifdef SO_NOSIGPIPE
                int one = 1;
                setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                if (connect(s, reinterpret_cast<sockaddr *>(&address), sizeof address) == 0)
                {
                    return s;
                }
                close(s);
            }
        }
    }
    return kNone;
}

bool WriteAll(Connection c, const void * data, size_t n)
{
    const char * p = static_cast<const char *>(data);
    while (n)
    {
#ifdef MSG_NOSIGNAL
        ssize_t sent = send(c, p, n, MSG_NOSIGNAL);
#else
        ssize_t sent = send(c, p, n, 0);
#endif
        if (sent <= 0)
        {
            return false;
        }
        p += sent;
        n -= static_cast<size_t>(sent);
    }
    return true;
}

bool ReadAll(Connection c, void * data, size_t n)
{
    char * p = static_cast<char *>(data);
    while (n)
    {
        ssize_t got = recv(c, p, n, 0);
        if (got <= 0)
        {
            return false;
        }
        p += got;
        n -= static_cast<size_t>(got);
    }
    return true;
}

void Close(Connection c)
{
    close(c);
}
#endif

bool Send(Connection c, uint32_t op, const std::string & json)
{
    unsigned char head[8];
    const uint32_t n = static_cast<uint32_t>(json.size());
    for (int i = 0; i < 4; i++)
    {
        head[i] = static_cast<unsigned char>(op >> (8 * i));
        head[4 + i] = static_cast<unsigned char>(n >> (8 * i));
    }
    return WriteAll(c, head, 8) && WriteAll(c, json.data(), json.size());
}

// One frame back. Its text is only looked at for an error, which is logged.
bool Receive(Connection c, uint32_t & op, std::string & json)
{
    unsigned char head[8];
    if (!ReadAll(c, head, 8))
    {
        return false;
    }
    op = head[0] | head[1] << 8 | head[2] << 16 | static_cast<uint32_t>(head[3]) << 24;
    const uint32_t n = head[4] | head[5] << 8 | head[6] << 16 | static_cast<uint32_t>(head[7]) << 24;
    if (n > (1u << 20))
    {
        return false;
    }
    json.assign(n, '\0');
    return n == 0 || ReadAll(c, &json[0], n);
}

void Run(std::string app)
{
    Connection c = kNone;
    std::string sent;
    int nonce = 0;
    bool told = false;
    for (;;)
    {
        std::string wanted;
        {
            std::unique_lock<std::mutex> lock(g_mutex);
            g_wake.wait_for(lock, std::chrono::seconds(15), [&] { return g_wanted != sent; });
            wanted = g_wanted;
        }
        if (c == kNone)
        {
            if (wanted == "null")
            {
                sent = wanted;   // nothing to show and nothing connected: nothing to do
                continue;
            }
            c = Open();
            if (c == kNone)
            {
                if (!told)
                {
                    fputs("discord: Discord isn't running (or has no IPC socket); trying again every 15 seconds\n", stderr);
                    told = true;
                }
                std::unique_lock<std::mutex> lock(g_mutex);
                g_wake.wait_for(lock, std::chrono::seconds(15));
                continue;
            }
            uint32_t op = 0;
            std::string reply;
            if (!Send(c, 0, "{\"v\":1,\"client_id\":\"" + Escape(app.c_str()) + "\"}") || !Receive(c, op, reply)
                || op != 1)
            {
                fprintf(stderr, "discord: Discord refused the connection: %s\n", reply.c_str());
                Close(c);
                c = kNone;
                std::unique_lock<std::mutex> lock(g_mutex);
                g_wake.wait_for(lock, std::chrono::seconds(60));
                continue;
            }
            fputs("discord: connected\n", stderr);
            told = false;
            sent.clear();
        }
        if (wanted == sent)
        {
            continue;
        }
#ifdef _WIN32
        const unsigned long pid = GetCurrentProcessId();
#else
        const unsigned long pid = static_cast<unsigned long>(getpid());
#endif
        char head[96];
        snprintf(head, sizeof head, "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"%d\",\"args\":{\"pid\":%lu,\"activity\":", ++nonce,
                 pid);
        uint32_t op = 0;
        std::string reply;
        if (!Send(c, 1, head + wanted + "}}") || !Receive(c, op, reply))
        {
            fputs("discord: the connection closed\n", stderr);
            Close(c);
            c = kNone;
            sent.clear();   // sent again once connected again
            continue;
        }
        if (reply.find("\"evt\":\"ERROR\"") != std::string::npos)
        {
            fprintf(stderr, "discord: %s\n", reply.c_str());
        }
        sent = wanted;
    }
}

#endif  // D3_NO_DISCORD

}  // namespace

// details: the first line (NULL: show nothing); state: the second; party: players in the game
// (0: not shown) of partyMax. Cheap: the text is handed to the presence thread, which sends it
// when it changes.
extern "C" void d3_presence(const char * details, const char * state, int party, int partyMax)
{
#ifdef D3_NO_DISCORD
    (void)details;
    (void)state;
    (void)party;
    (void)partyMax;
#else
    std::string app = d3_mod_str("discord_app");
    if (app.empty())
    {
        return;
    }
    for (char ch : app)
    {
        if (ch < '0' || ch > '9')
        {
            static bool s_told;
            if (!s_told)
            {
                fprintf(stderr, "discord: discord_app \"%s\" isn't an application id (a number)\n", app.c_str());
                s_told = true;
            }
            return;
        }
    }
    if (!g_since)
    {
        g_since = static_cast<long long>(time(NULL));   // only this caller's thread writes it
    }
    std::string activity = "null";
    if (details)
    {
        activity = "{\"details\":\"" + Escape(details) + "\"";
        if (state && *state)
        {
            activity += ",\"state\":\"" + Escape(state) + "\"";
        }
        if (party > 0 && partyMax >= party)
        {
            activity += ",\"party\":{\"size\":[" + std::to_string(party) + "," + std::to_string(partyMax) + "]}";
        }
        const char * image = d3_mod_str("discord_image");
        if (*image)
        {
            activity += ",\"assets\":{\"large_image\":\"" + Escape(image) + "\",\"large_text\":\"Diablo III\"}";
        }
        activity += ",\"timestamps\":{\"start\":" + std::to_string(g_since.load()) + "}}";
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_started)
    {
        if (activity == "null")
        {
            return;
        }
        g_started = true;
        std::thread(Run, app).detach();
    }
    if (activity != g_wanted)
    {
        g_wanted = activity;
        g_wake.notify_all();
    }
#endif
}
