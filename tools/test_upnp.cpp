// UPnP port mapping (src/nn/ldn/upnp.cpp) against a fake router on 127.0.0.1: its
// description (sent chunked, with a relative control URL), AddPortMapping (one port taken
// by another computer, one router that keeps only permanent mappings),
// GetExternalIPAddress and DeletePortMapping; and the parsers on their own.
//
//   c++ -std=c++17 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -I src \
//       tools/test_upnp.cpp src/nn/ldn/upnp.cpp -o build/test_upnp && build/test_upnp
//
// POSIX only.
#include "nn/ldn/upnp.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace d3upnp;

static int g_failures = 0;
#define CHECK(x)                                                         \
    do                                                                   \
    {                                                                    \
        if (!(x))                                                        \
        {                                                                \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            g_failures++;                                                \
        }                                                                \
    } while (0)

namespace {

const char * kService = "urn:schemas-upnp-org:service:WANIPConnection:1";

struct Router {
    int listener = -1;
    uint16_t port = 0;
    std::thread thread;
    std::atomic<bool> stop{false};
    bool permanentOnly = false;
    std::string externalIp = "203.0.113.7";
    std::mutex lock;
    std::vector<std::string> added, deleted;   // "TCP 41750 to 127.0.0.1 for 3600"
};

std::string Between(const std::string & s, const std::string & open, const std::string & close)
{
    const size_t a = s.find(open);
    if (a == std::string::npos)
    {
        return std::string();
    }
    const size_t b = s.find(close, a + open.size());
    return b == std::string::npos ? std::string() : s.substr(a + open.size(), b - a - open.size());
}

std::string Reply(int status, const std::string & body, bool chunked)
{
    std::string r = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Internal Server Error") +
                    "\r\nContent-Type: text/xml\r\nConnection: close\r\n";
    if (!chunked)
    {
        return r + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    }
    r += "Transfer-Encoding: chunked\r\n\r\n";
    for (size_t at = 0; at < body.size(); at += 100)
    {
        const std::string part = body.substr(at, 100);
        char size[16];
        snprintf(size, sizeof(size), "%zx", part.size());
        r += std::string(size) + "\r\n" + part + "\r\n";
    }
    return r + "0\r\n\r\n";
}

std::string Fault(int code)
{
    return "<s:Envelope><s:Body><s:Fault><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>" +
           std::to_string(code) + "</errorCode><errorDescription>Test</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
}

std::string Answer(Router & r, const std::string & request)
{
    if (request.compare(0, 4, "GET ") == 0)
    {
        const std::string xml =
            "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><serviceList>"
            "<service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType><controlURL>/l3f</controlURL></service>"
            "</serviceList><deviceList><device><deviceList><device><serviceList>"
            "<service>\r\n  <serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>\r\n"
            "  <controlURL>ctl/IPConn</controlURL></service>"
            "</serviceList></device></deviceList></device></deviceList></device></root>";
        return Reply(200, xml, true);
    }
    const std::string action = Between(request, "SOAPAction: \"" + std::string(kService) + "#", "\"");
    if (request.find("POST /ctl/IPConn ") != 0 || action.empty())
    {
        return Reply(404, "", false);
    }
    std::lock_guard<std::mutex> lock(r.lock);
    if (action == "AddPortMapping")
    {
        const std::string protocol = Between(request, "<NewProtocol>", "</");
        const std::string port = Between(request, "<NewExternalPort>", "</");
        const std::string lease = Between(request, "<NewLeaseDuration>", "</");
        if (port == "41758" && protocol == "UDP" && !r.permanentOnly)
        {
            return Reply(500, Fault(718), false);     // another computer has it
        }
        if (r.permanentOnly && lease != "0")
        {
            return Reply(500, Fault(725), false);
        }
        r.added.push_back(protocol + " " + port + " to " + Between(request, "<NewInternalClient>", "</") + " for " + lease +
                          " as " + Between(request, "<NewPortMappingDescription>", "</"));
        return Reply(200, "<s:Envelope><s:Body><u:AddPortMappingResponse/></s:Body></s:Envelope>", false);
    }
    if (action == "GetExternalIPAddress")
    {
        return Reply(200,
                     "<s:Envelope><s:Body><u:GetExternalIPAddressResponse xmlns:u=\"" + std::string(kService) +
                         "\"><NewExternalIPAddress>" + r.externalIp + "</NewExternalIPAddress></u:GetExternalIPAddressResponse></s:Body></s:Envelope>",
                     false);
    }
    if (action == "DeletePortMapping")
    {
        r.deleted.push_back(Between(request, "<NewProtocol>", "</") + " " + Between(request, "<NewExternalPort>", "</"));
        return Reply(200, "<s:Envelope/>", false);
    }
    return Reply(500, Fault(401), false);
}

void Serve(Router * r)
{
    while (!r->stop)
    {
        pollfd p = {r->listener, POLLIN, 0};
        if (poll(&p, 1, 50) <= 0)
        {
            continue;
        }
        const int c = accept(r->listener, nullptr, nullptr);
        if (c < 0)
        {
            continue;
        }
        std::string request;
        char buffer[4096];
        // Headers, then Content-Length bytes.
        for (;;)
        {
            pollfd q = {c, POLLIN, 0};
            if (poll(&q, 1, 2000) <= 0)
            {
                break;
            }
            const ssize_t n = recv(c, buffer, sizeof(buffer), 0);
            if (n <= 0)
            {
                break;
            }
            request.append(buffer, static_cast<size_t>(n));
            const size_t end = request.find("\r\n\r\n");
            if (end != std::string::npos)
            {
                const size_t length = static_cast<size_t>(atoi(Between(request, "Content-Length: ", "\r\n").c_str()));
                if (request.size() >= end + 4 + length)
                {
                    break;
                }
            }
        }
        const std::string reply = Answer(*r, request);
        send(c, reply.data(), reply.size(), 0);
        close(c);
    }
}

void StartRouter(Router & r)
{
    r.listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(a);
    CHECK(bind(r.listener, reinterpret_cast<sockaddr *>(&a), sizeof(a)) == 0);
    CHECK(listen(r.listener, 8) == 0);
    getsockname(r.listener, reinterpret_cast<sockaddr *>(&a), &length);
    r.port = ntohs(a.sin_port);
    r.thread = std::thread(Serve, &r);
}

void StopRouter(Router & r)
{
    r.stop = true;
    r.thread.join();
    close(r.listener);
}

}  // namespace

int main()
{
    // ---- Parsers ----
    Url u;
    CHECK(ParseUrl("http://192.168.0.1:5000/rootDesc.xml", &u) && u.host == "192.168.0.1" && u.port == 5000 && u.path == "/rootDesc.xml");
    CHECK(ParseUrl("HTTP://router", &u) && u.host == "router" && u.port == 80 && u.path == "/");
    CHECK(!ParseUrl("https://192.168.0.1/x", &u));
    CHECK(!ParseUrl("http://192.168.0.1:99999/x", &u));
    CHECK(!ParseUrl("http://:80/x", &u));
    CHECK(SsdpLocation("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nlocation:  http://10.0.0.1:1900/igd.xml \r\nST: x\r\n\r\n") ==
          "http://10.0.0.1:1900/igd.xml");
    CHECK(SsdpLocation("HTTP/1.1 200 OK\r\nST: x\r\n\r\n").empty());
    CHECK(XmlValue("<a><u:NewExternalIPAddress>1.2.3.4</u:NewExternalIPAddress></a>", "NewExternalIPAddress") == "1.2.3.4");
    CHECK(XmlValue("<a><b/><b attr=\"1\"> x </b></a>", "b") == "x");
    CHECK(XmlValue("<a>", "a").empty());
    CHECK(XmlValue("<unterminated", "x").empty());
    int status = 0;
    std::string body;
    CHECK(HttpBody("HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n3\r\nabc\r\n2\r\nde\r\n0\r\n\r\n", &status, &body) && status == 200 &&
          body == "abcde");
    CHECK(!HttpBody("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffff\r\nabc", &status, &body));
    CHECK(!HttpBody("nonsense", &status, &body));
    CHECK(HttpBody("HTTP/1.0 500 Oops\r\n\r\n<x/>", &status, &body) && status == 500 && body == "<x/>");
    const std::string soap = SoapBody(kService, "AddPortMapping", {{"NewPortMappingDescription", "a<b&c"}});
    CHECK(soap.find("<u:AddPortMapping xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\">") != std::string::npos);
    CHECK(soap.find("a&lt;b&amp;c") != std::string::npos);
    CHECK(IsPrivate("10.1.2.3") && IsPrivate("172.16.0.1") && IsPrivate("172.31.255.255") && IsPrivate("192.168.1.1") &&
          IsPrivate("100.64.0.1") && IsPrivate("100.127.0.1"));
    CHECK(!IsPrivate("172.32.0.1") && !IsPrivate("8.8.8.8") && !IsPrivate("100.128.0.1") && !IsPrivate("203.0.113.7") &&
          !IsPrivate("not an address"));
    Url control;
    std::string type;
    Url base;
    ParseUrl("http://10.0.0.1:49000/igd.xml", &base);
    CHECK(FindService("<URLBase>http://10.0.0.1:5555</URLBase><service><serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1"
                      "</serviceType><controlURL>/ppp</controlURL></service>",
                      base, &control, &type) &&
          control.host == "10.0.0.1" && control.port == 5555 && control.path == "/ppp" &&
          type == "urn:schemas-upnp-org:service:WANPPPConnection:1");
    CHECK(!FindService("<service><serviceType>urn:other</serviceType><controlURL>/x</controlURL></service>", base, &control, &type));
    // Damaged descriptions are refused, not misread.
    const std::string good = "<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/c</controlURL></service>";
    for (size_t cut = 0; cut < good.size(); cut++)
    {
        FindService(good.substr(0, cut), base, &control, &type);
        XmlValue(good.substr(0, cut), "controlURL");
        HttpBody("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + good.substr(0, cut), &status, &body);
    }

    // ---- A router: one port taken by another computer ----
    {
        Router r;
        StartRouter(r);
        const std::string location = "http://127.0.0.1:" + std::to_string(r.port) + "/rootDesc.xml";
        Outcome o = MapAt(location, {{true, 41750}, {false, 41758}}, "Diablo III server", "", 3600);
        CHECK(o.found && o.mapped.size() == 1 && o.mapped[0].tcp && o.mapped[0].port == 41750);
        CHECK(o.failures == "UDP 41758: another computer already uses that port");
        CHECK(o.publicAddress == "203.0.113.7" && !o.publicIsPrivate);
        CHECK(o.localAddress == "127.0.0.1");
        CHECK(o.control.path == "/ctl/IPConn" && o.serviceType == kService);
        CHECK(r.added.size() == 1 && r.added[0] == "TCP 41750 to 127.0.0.1 for 3600 as Diablo III server");
        CHECK(UnmapAt(o.control, o.serviceType, o.mapped));
        CHECK(r.deleted.size() == 1 && r.deleted[0] == "TCP 41750");
        StopRouter(r);
    }

    // ---- A router that keeps only permanent mappings, behind another NAT ----
    {
        Router r;
        r.permanentOnly = true;
        r.externalIp = "100.70.1.2";
        StartRouter(r);
        Outcome o = MapAt("http://127.0.0.1:" + std::to_string(r.port) + "/rootDesc.xml", {{true, 41750}, {false, 41758}}, "x",
                          "192.168.1.20", 3600);
        CHECK(o.found && o.mapped.size() == 2 && o.failures.empty());
        CHECK(r.added.size() == 2 && r.added[1] == "UDP 41758 to 192.168.1.20 for 0 as x");
        CHECK(o.publicAddress == "100.70.1.2" && o.publicIsPrivate);
        StopRouter(r);
    }

    // ---- A server stopped with kill removes its mappings, then dies of the signal ----
    {
        Router r;
        StartRouter(r);
        setenv("D3_UPNP_ROUTER", ("http://127.0.0.1:" + std::to_string(r.port) + "/rootDesc.xml").c_str(), 1);
        int ready[2];
        CHECK(pipe(ready) == 0);
        const pid_t child = fork();
        if (child == 0)
        {
            Start({{true, 41750}, {false, 41759}}, "x", [&](const Outcome & o) {
                const char c = o.mapped.size() == 2 ? 'y' : 'n';
                write(ready[1], &c, 1);
            });
            for (;;)
            {
                pause();
            }
        }
        char c = 0;
        CHECK(read(ready[0], &c, 1) == 1 && c == 'y');
        usleep(200000);      // past the handlers being set
        kill(child, SIGTERM);
        int how = 0;
        waitpid(child, &how, 0);
        CHECK(WIFSIGNALED(how) && WTERMSIG(how) == SIGTERM);
        {
            std::lock_guard<std::mutex> lock(r.lock);
            CHECK(r.added.size() == 2 && r.deleted.size() == 2);
            CHECK(r.added[0] == "TCP 41750 to 127.0.0.1 for 1200 as x");
        }
        unsetenv("D3_UPNP_ROUTER");
        close(ready[0]);
        close(ready[1]);
        StopRouter(r);
    }

    // ---- And one stopped in the program (the network closed) ----
    {
        Router r;
        StartRouter(r);
        setenv("D3_UPNP_ROUTER", ("http://127.0.0.1:" + std::to_string(r.port) + "/rootDesc.xml").c_str(), 1);
        std::atomic<bool> answered{false};
        Start({{true, 41750}}, "x", [&](const Outcome &) { answered = true; });
        for (int i = 0; i < 300 && !answered; i++)
        {
            usleep(10000);
        }
        Stop();
        {
            std::lock_guard<std::mutex> lock(r.lock);
            CHECK(answered && r.added.size() == 1 && r.deleted.size() == 1);
        }
        unsetenv("D3_UPNP_ROUTER");
        StopRouter(r);
    }

    // ---- No router there ----
    {
        Outcome o = MapAt("http://127.0.0.1:1/rootDesc.xml", {{true, 41750}}, "x", "", 3600);
        CHECK(!o.found && o.mapped.empty());
    }

    if (g_failures)
    {
        fprintf(stderr, "%d checks failed\n", g_failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
