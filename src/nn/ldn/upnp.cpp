// UPnP port mapping for an online server (upnp.h). Plain HTTP and SSDP over the system's
// sockets: a few short requests to the router on the local network, nothing else.
#include "upnp.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET RawSocket;
static const RawSocket kNoSocket = INVALID_SOCKET;
#define d3_close_socket closesocket
#define d3_poll WSAPoll
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int RawSocket;
static const RawSocket kNoSocket = -1;
#define d3_close_socket close
#define d3_poll poll
#endif

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace d3upnp {

namespace {

const int kTimeoutMs = 3000;
// Renewed every kRenewS while the server runs, so a server that dies without removing them
// leaves them open for kLeaseS at most.
const unsigned kLeaseS = 20 * 60;
const unsigned kRenewS = 5 * 60;

typedef std::chrono::steady_clock Clock;

int MsLeft(Clock::time_point end)
{
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count();
    return ms > 0 ? static_cast<int>(ms) : 0;
}

void Close(RawSocket & s)
{
    if (s != kNoSocket)
    {
        d3_close_socket(s);
        s = kNoSocket;
    }
}

std::string Lower(std::string s)
{
    for (char & c : s)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

// "1.2.3.4" (no other forms), as inet_pton would, which older Windows headers lack.
bool ParseIpv4(const std::string & text, in_addr * out)
{
    unsigned parts[4];
    char extra;
    if (sscanf(text.c_str(), "%u.%u.%u.%u%c", &parts[0], &parts[1], &parts[2], &parts[3], &extra) != 4)
    {
        return false;
    }
    uint32_t ip = 0;
    for (unsigned p : parts)
    {
        if (p > 255)
        {
            return false;
        }
        ip = ip << 8 | p;
    }
    out->s_addr = htonl(ip);
    return true;
}

std::string Ipv4Text(in_addr a)
{
    const uint32_t ip = ntohl(a.s_addr);
    char text[16];
    snprintf(text, sizeof(text), "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
    return text;
}

bool Resolve(const std::string & host, uint16_t port, sockaddr_in * out)
{
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons(port);
    if (ParseIpv4(host, &out->sin_addr))
    {
        return true;
    }
    addrinfo hints = {}, * found = nullptr;
    hints.ai_family = AF_INET;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0 || !found)
    {
        return false;
    }
    out->sin_addr = reinterpret_cast<sockaddr_in *>(found->ai_addr)->sin_addr;
    freeaddrinfo(found);
    return true;
}

void NonBlocking(RawSocket s, bool on)
{
#ifdef _WIN32
    u_long value = on ? 1 : 0;
    ioctlsocket(s, FIONBIO, &value);
#else
    const int flags = fcntl(s, F_GETFL);
    fcntl(s, F_SETFL, on ? flags | O_NONBLOCK : flags & ~O_NONBLOCK);
#endif
}

bool Wait(RawSocket s, short events, Clock::time_point end)
{
    pollfd p = {};
    p.fd = s;
    p.events = events;
    return d3_poll(&p, 1, MsLeft(end)) > 0 && (p.revents & (events | POLLHUP | POLLERR));
}

// One HTTP request (Connection: close), the whole reply read; false on no answer.
bool Http(const Url & url, const std::string & request, std::string * reply)
{
    reply->clear();
    sockaddr_in to;
    if (!Resolve(url.host, url.port, &to))
    {
        return false;
    }
    RawSocket s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == kNoSocket)
    {
        return false;
    }
    const Clock::time_point end = Clock::now() + std::chrono::milliseconds(kTimeoutMs);
    NonBlocking(s, true);
    connect(s, reinterpret_cast<sockaddr *>(&to), sizeof(to));
    if (!Wait(s, POLLOUT, end))
    {
        Close(s);
        return false;
    }
    int error = 0;
    socklen_t length = sizeof(error);
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&error), &length);
    size_t sent = 0;
    while (error == 0 && sent < request.size())
    {
        if (!Wait(s, POLLOUT, end))
        {
            error = 1;
            break;
        }
        const int n = send(s, request.data() + sent, static_cast<int>(request.size() - sent), 0);
        if (n <= 0)
        {
            error = 1;
            break;
        }
        sent += static_cast<size_t>(n);
    }
    char buffer[4096];
    while (error == 0 && reply->size() < (1u << 20) && Wait(s, POLLIN, end))
    {
        const int n = recv(s, buffer, sizeof(buffer), 0);
        if (n <= 0)
        {
            break;
        }
        reply->append(buffer, static_cast<size_t>(n));
    }
    Close(s);
    return error == 0 && !reply->empty();
}

std::string HostHeader(const Url & url)
{
    return url.host + ":" + std::to_string(url.port);
}

bool Get(const Url & url, std::string * body)
{
    std::string reply;
    int status = 0;
    const std::string request = "GET " + url.path + " HTTP/1.1\r\nHost: " + HostHeader(url) +
                                "\r\nConnection: close\r\nUser-Agent: NSD3Recomp UPnP/1.1\r\n\r\n";
    return Http(url, request, &reply) && HttpBody(reply, &status, body) && status == 200;
}

// A SOAP action; *status is the HTTP status (200, or 500 with a UPnP error in the body).
bool Soap(const Url & control, const std::string & serviceType, const std::string & action,
          const std::vector<std::pair<std::string, std::string>> & arguments, int * status, std::string * body)
{
    const std::string content = SoapBody(serviceType, action, arguments);
    const std::string request = "POST " + control.path + " HTTP/1.1\r\nHost: " + HostHeader(control) +
                                "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + serviceType + "#" + action +
                                "\"\r\nContent-Length: " + std::to_string(content.size()) +
                                "\r\nConnection: close\r\nUser-Agent: NSD3Recomp UPnP/1.1\r\n\r\n" + content;
    std::string reply;
    return Http(control, request, &reply) && HttpBody(reply, status, body);
}

// The address of this computer that reaches the router.
std::string LocalAddressFor(const std::string & host)
{
    sockaddr_in to;
    if (!Resolve(host, 1900, &to))
    {
        return std::string();
    }
    RawSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNoSocket)
    {
        return std::string();
    }
    sockaddr_in self = {};
    socklen_t length = sizeof(self);
    std::string result;
    if (connect(s, reinterpret_cast<sockaddr *>(&to), sizeof(to)) == 0 &&
        getsockname(s, reinterpret_cast<sockaddr *>(&self), &length) == 0)
    {
        result = Ipv4Text(self.sin_addr);
    }
    Close(s);
    return result;
}

// The routers' description addresses, from an SSDP search.
std::vector<std::string> Discover()
{
    std::vector<std::string> found;
    RawSocket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNoSocket)
    {
        return found;
    }
#ifdef _WIN32
    DWORD ttl = 2;
#else
    unsigned char ttl = 2;
#endif
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char *>(&ttl), sizeof(ttl));
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(1900);
    ParseIpv4("239.255.255.250", &to.sin_addr);
    const char * targets[] = {
        "urn:schemas-upnp-org:device:InternetGatewayDevice:1",
        "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
        "urn:schemas-upnp-org:service:WANIPConnection:1",
        "urn:schemas-upnp-org:service:WANPPPConnection:1",
    };
    for (int round = 0; round < 2 && found.empty(); round++)
    {
        for (const char * target : targets)
        {
            const std::string search = std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: ") +
                                       target + "\r\n\r\n";
            sendto(s, search.data(), static_cast<int>(search.size()), 0, reinterpret_cast<sockaddr *>(&to), sizeof(to));
        }
        const Clock::time_point end = Clock::now() + std::chrono::milliseconds(2500);
        char buffer[2048];
        while (Wait(s, POLLIN, end))
        {
            const int n = recv(s, buffer, sizeof(buffer) - 1, 0);
            if (n <= 0)
            {
                break;
            }
            const std::string location = SsdpLocation(std::string(buffer, static_cast<size_t>(n)));
            bool known = location.empty();
            for (const std::string & l : found)
            {
                known = known || l == location;
            }
            if (!known)
            {
                found.push_back(location);
            }
        }
    }
    Close(s);
    return found;
}

std::string PortName(const Port & p)
{
    return std::string(p.tcp ? "TCP " : "UDP ") + std::to_string(p.port);
}

bool AddMapping(const Outcome & o, const Port & p, const std::string & description, unsigned lease, std::string * why)
{
    for (int attempt = 0; attempt < 2; attempt++)
    {
        int status = 0;
        std::string body;
        const bool answered = Soap(o.control, o.serviceType, "AddPortMapping",
                                   {{"NewRemoteHost", ""},
                                    {"NewExternalPort", std::to_string(p.port)},
                                    {"NewProtocol", p.tcp ? "TCP" : "UDP"},
                                    {"NewInternalPort", std::to_string(p.port)},
                                    {"NewInternalClient", o.localAddress},
                                    {"NewEnabled", "1"},
                                    {"NewPortMappingDescription", description},
                                    {"NewLeaseDuration", std::to_string(lease)}},
                                   &status, &body);
        if (answered && status == 200)
        {
            return true;
        }
        const std::string code = answered ? XmlValue(body, "errorCode") : std::string();
        if (code == "725" && lease != 0)
        {
            lease = 0;      // this router only keeps mappings until they are removed
            continue;
        }
        *why = !answered ? "no answer"
             : code == "718" ? "another computer already uses that port"
             : code.empty() ? "HTTP " + std::to_string(status)
                            : "error " + code + (XmlValue(body, "errorDescription").empty() ? "" : " (" + XmlValue(body, "errorDescription") + ")");
        return false;
    }
    return false;
}

std::mutex g_lock;
std::condition_variable g_wake;
// Ctrl-C, kill or closing the console: the mappings are removed first (the headless host has
// no other way to hear of it), then the signal does what it would have.
volatile sig_atomic_t g_signal = 0;
#ifdef _WIN32
BOOL WINAPI OnConsoleClose(DWORD)
{
    Stop();
    Sleep(300);         // for its last line to reach the window (main.cpp's D3_SERVER_LOG)
    return FALSE;       // then Windows' own handling: the process ends
}
#else
void OnSignal(int signal)
{
    g_signal = signal;   // the mapping thread sees it within a second
}
#endif

void CatchStop()
{
    static bool caught = false;
    if (caught)
    {
        return;
    }
    caught = true;
#ifdef _WIN32
    SetConsoleCtrlHandler(OnConsoleClose, TRUE);
#else
    struct sigaction action = {};
    action.sa_handler = OnSignal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGHUP, &action, nullptr);
#endif
}
std::thread * g_thread = nullptr;   // never destroyed: a server killed while it runs must not abort
bool g_stop = false;

}  // namespace

bool ParseUrl(const std::string & text, Url * out)
{
    *out = Url();
    if (Lower(text.substr(0, 7)) != "http://")
    {
        return false;
    }
    std::string rest = text.substr(7);
    const size_t slash = rest.find('/');
    std::string hostPort = slash == std::string::npos ? rest : rest.substr(0, slash);
    out->path = slash == std::string::npos ? "/" : rest.substr(slash);
    const size_t colon = hostPort.rfind(':');
    if (colon != std::string::npos)
    {
        const long port = strtol(hostPort.c_str() + colon + 1, nullptr, 10);
        if (port <= 0 || port > 65535)
        {
            return false;
        }
        out->port = static_cast<uint16_t>(port);
        hostPort.erase(colon);
    }
    out->host = hostPort;
    return !out->host.empty();
}

std::string SsdpLocation(const std::string & answer)
{
    size_t at = 0;
    while (at < answer.size())
    {
        size_t end = answer.find("\r\n", at);
        if (end == std::string::npos)
        {
            end = answer.size();
        }
        const std::string line = answer.substr(at, end - at);
        if (Lower(line.substr(0, 9)) == "location:")
        {
            std::string value = line.substr(9);
            while (!value.empty() && (value[0] == ' ' || value[0] == '\t'))
            {
                value.erase(0, 1);
            }
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
            {
                value.pop_back();
            }
            return value;
        }
        at = end + 2;
    }
    return std::string();
}

std::string XmlValue(const std::string & xml, const std::string & name)
{
    // <name>, or <prefix:name>, with or without attributes.
    size_t at = 0;
    while ((at = xml.find('<', at)) != std::string::npos)
    {
        size_t close = xml.find('>', at);
        if (close == std::string::npos)
        {
            break;
        }
        std::string tag = xml.substr(at + 1, close - at - 1);
        const size_t space = tag.find_first_of(" \t\r\n/");
        if (space != std::string::npos)
        {
            tag.erase(space);
        }
        const size_t colon = tag.find(':');
        const std::string local = colon == std::string::npos ? tag : tag.substr(colon + 1);
        if (local == name && xml[close - 1] != '/')
        {
            const size_t end = xml.find("</", close);
            if (end == std::string::npos)
            {
                return std::string();
            }
            std::string value = xml.substr(close + 1, end - close - 1);
            while (!value.empty() && strchr(" \t\r\n", value[0]))
            {
                value.erase(0, 1);
            }
            while (!value.empty() && strchr(" \t\r\n", value.back()))
            {
                value.pop_back();
            }
            return value;
        }
        at = close;
    }
    return std::string();
}

bool FindService(const std::string & xml, const Url & base, Url * control, std::string * serviceType)
{
    // URLBase, when given, is what relative URLs start from (UPnP 1.0).
    Url from = base;
    const std::string urlBase = XmlValue(xml, "URLBase");
    Url parsed;
    if (!urlBase.empty() && ParseUrl(urlBase, &parsed))
    {
        from = parsed;
    }
    const char * wanted[] = {"urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANIPConnection:1",
                             "urn:schemas-upnp-org:service:WANPPPConnection:1"};
    for (const char * type : wanted)
    {
        size_t at = 0;
        while ((at = xml.find("<service>", at)) != std::string::npos)
        {
            const size_t end = xml.find("</service>", at);
            if (end == std::string::npos)
            {
                break;
            }
            const std::string service = xml.substr(at, end - at);
            at = end;
            if (XmlValue(service, "serviceType") != type)
            {
                continue;
            }
            const std::string url = XmlValue(service, "controlURL");
            if (url.empty())
            {
                continue;
            }
            if (Lower(url.substr(0, 7)) == "http://")
            {
                if (!ParseUrl(url, control))
                {
                    continue;
                }
            }
            else
            {
                *control = from;
                control->path = url[0] == '/' ? url : "/" + url;
            }
            *serviceType = type;
            return true;
        }
    }
    return false;
}

std::string SoapBody(const std::string & serviceType, const std::string & action,
                     const std::vector<std::pair<std::string, std::string>> & arguments)
{
    std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" +
                       action + " xmlns:u=\"" + serviceType + "\">";
    for (const auto & a : arguments)
    {
        std::string value;
        for (char c : a.second)
        {
            value += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : std::string(1, c);
        }
        body += "<" + a.first + ">" + value + "</" + a.first + ">";
    }
    return body + "</u:" + action + "></s:Body></s:Envelope>\r\n";
}

bool HttpBody(const std::string & reply, int * status, std::string * body)
{
    body->clear();
    *status = 0;
    if (reply.compare(0, 5, "HTTP/") != 0)
    {
        return false;
    }
    const size_t space = reply.find(' ');
    if (space == std::string::npos)
    {
        return false;
    }
    *status = atoi(reply.c_str() + space + 1);
    const size_t headersEnd = reply.find("\r\n\r\n");
    if (headersEnd == std::string::npos)
    {
        return false;
    }
    const std::string headers = Lower(reply.substr(0, headersEnd));
    std::string rest = reply.substr(headersEnd + 4);
    if (headers.find("transfer-encoding: chunked") == std::string::npos)
    {
        *body = rest;
        return true;
    }
    size_t at = 0;
    while (at < rest.size())
    {
        const size_t line = rest.find("\r\n", at);
        if (line == std::string::npos)
        {
            return false;
        }
        const unsigned long size = strtoul(rest.c_str() + at, nullptr, 16);
        at = line + 2;
        if (size == 0)
        {
            return true;
        }
        if (size > rest.size() - at)
        {
            return false;
        }
        body->append(rest, at, size);
        at += size + 2;
    }
    return false;
}

bool IsPrivate(const std::string & address)
{
    in_addr a;
    if (!ParseIpv4(address, &a))
    {
        return false;
    }
    const uint32_t ip = ntohl(a.s_addr);
    return (ip >> 24) == 10 || (ip >> 20) == (172u << 4 | 1) || (ip >> 16) == (192u << 8 | 168) ||
           (ip >> 22) == (100u << 2 | 1) ||   // 100.64.0.0/10: the provider's NAT
           (ip >> 16) == (169u << 8 | 254) || ip == 0;
}

Outcome MapAt(const std::string & location, const std::vector<Port> & ports, const std::string & description,
              const std::string & localAddress, unsigned lease)
{
    Outcome o;
    Url base;
    std::string xml;
    if (!ParseUrl(location, &base) || !Get(base, &xml) || !FindService(xml, base, &o.control, &o.serviceType))
    {
        return o;
    }
    o.found = true;
    o.router = location;
    o.localAddress = localAddress.empty() ? LocalAddressFor(o.control.host) : localAddress;
    for (const Port & p : ports)
    {
        std::string why;
        if (AddMapping(o, p, description, lease, &why))
        {
            o.mapped.push_back(p);
        }
        else
        {
            o.failures += (o.failures.empty() ? "" : "; ") + PortName(p) + ": " + why;
        }
    }
    int status = 0;
    std::string body;
    if (Soap(o.control, o.serviceType, "GetExternalIPAddress", {}, &status, &body) && status == 200)
    {
        o.publicAddress = XmlValue(body, "NewExternalIPAddress");
        o.publicIsPrivate = IsPrivate(o.publicAddress);
    }
    return o;
}

bool UnmapAt(const Url & control, const std::string & serviceType, const std::vector<Port> & ports)
{
    bool all = true;
    for (const Port & p : ports)
    {
        int status = 0;
        std::string body;
        all = Soap(control, serviceType, "DeletePortMapping",
                   {{"NewRemoteHost", ""}, {"NewExternalPort", std::to_string(p.port)}, {"NewProtocol", p.tcp ? "TCP" : "UDP"}},
                   &status, &body) &&
              status == 200 && all;
    }
    return all;
}

void Start(const std::vector<Port> & ports, const std::string & description, std::function<void(const Outcome &)> done)
{
    Stop();
    std::lock_guard<std::mutex> lock(g_lock);
    g_stop = false;
    g_thread = new std::thread([ports, description, done]() {
        Outcome o;
        // D3_UPNP_ROUTER=http://...: the router's description, for a router that does not
        // answer the search (and for tools/test_upnp.cpp).
        const char * named = getenv("D3_UPNP_ROUTER");
        for (const std::string & location : named && *named ? std::vector<std::string>{named} : Discover())
        {
            o = MapAt(location, ports, description, std::string(), kLeaseS);
            if (o.found)
            {
                break;
            }
        }
        done(o);
        if (o.mapped.empty())
        {
            return;
        }
        CatchStop();
        std::unique_lock<std::mutex> lock(g_lock);
        Clock::time_point renew = Clock::now() + std::chrono::seconds(kRenewS);
        while (!g_stop && !g_signal)
        {
            g_wake.wait_for(lock, std::chrono::seconds(1));
            if (!g_stop && !g_signal && Clock::now() >= renew)
            {
                lock.unlock();
                for (const Port & p : o.mapped)
                {
                    std::string why;
                    AddMapping(o, p, description, kLeaseS, &why);
                }
                lock.lock();
                renew = Clock::now() + std::chrono::seconds(kRenewS);
            }
        }
        lock.unlock();
        const bool removed = UnmapAt(o.control, o.serviceType, o.mapped);
        fprintf(stderr, "ldn: router: %s the ports it opened\n", removed ? "closed" : "could not close all of");
#ifndef _WIN32
        if (g_signal)
        {
            // What the signal would have done: the process ends.
            const int signal = g_signal;
            struct sigaction action = {};
            action.sa_handler = SIG_DFL;
            sigemptyset(&action.sa_mask);
            sigaction(signal, &action, nullptr);
            raise(signal);
        }
#endif
    });
}

void Stop()
{
    std::thread * t;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_stop = true;
        t = g_thread;
        g_thread = nullptr;
    }
    g_wake.notify_all();
    if (t)
    {
        t->join();
        delete t;
    }
}

}  // namespace d3upnp
