// Opening an online server's ports on the home router with UPnP (docs/HOSTING.md), so its
// owner need not forward them by hand. Only a server that players reach over the internet
// (D3_SERVER_CODE or D3_SERVER_RELAY) asks; D3_SERVER_UPNP=0 turns it off.
//
// The router is found with SSDP (a multicast search on the local network); its description
// names the WANIPConnection (or WANPPPConnection) service, whose AddPortMapping maps each
// port to this computer for an hour at a time, renewed while the server runs and removed
// when it stops. GetExternalIPAddress gives the public address to tell players.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace d3upnp {

struct Port {
    bool tcp;
    uint16_t port;      // the same outside and on this computer
};

struct Url {
    std::string host;
    uint16_t port = 80;
    std::string path = "/";
};

// What the router said, for the log.
struct Outcome {
    bool found = false;               // a router with UPnP answered
    std::string router;               // its description's address
    std::vector<Port> mapped;         // the ports it opened
    std::string failures;             // the ports it refused, and why
    std::string publicAddress;        // empty if it would not say
    bool publicIsPrivate = false;     // another router (or the provider's NAT) is in front
    // For renewing and removing them.
    Url control;
    std::string serviceType;
    std::string localAddress;
};

// Maps the ports on a thread of its own, renewing them until Stop; calls done once with
// the first answer (from that thread). Returns at once.
void Start(const std::vector<Port> & ports, const std::string & description, std::function<void(const Outcome &)> done);
// Removes the mappings (waits a few seconds at most).
void Stop();

// ---- The pieces, for tools/test_upnp.cpp ----

bool ParseUrl(const std::string & text, Url * out);
// The LOCATION of an SSDP answer, or empty.
std::string SsdpLocation(const std::string & answer);
// The control URL and service type of the first WAN connection service in a device
// description fetched from base.
bool FindService(const std::string & xml, const Url & base, Url * control, std::string * serviceType);
// One request's SOAP body.
std::string SoapBody(const std::string & serviceType, const std::string & action,
                     const std::vector<std::pair<std::string, std::string>> & arguments);
// An element's text in a reply (first match, namespace prefixes ignored), or empty.
std::string XmlValue(const std::string & xml, const std::string & name);
// The body of an HTTP reply, chunked or not; its status in *status.
bool HttpBody(const std::string & reply, int * status, std::string * body);
bool IsPrivate(const std::string & address);

// Everything after discovery against a router whose description is at location (the
// tests' fake router); ports mapped to localAddress (empty: the address that reaches the
// router).
Outcome MapAt(const std::string & location, const std::vector<Port> & ports, const std::string & description,
              const std::string & localAddress, unsigned lease);
bool UnmapAt(const Url & control, const std::string & serviceType, const std::vector<Port> & ports);

}  // namespace d3upnp
