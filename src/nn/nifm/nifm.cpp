// nn::nifm: the console's network connection. The port reports that there is none,
// which keeps the game in its offline paths, except while "LAN Play (PS4)" is chosen: then
// it is this computer's LAN (src/nn/socket/ps4_lan.h).
#include "nn/nn_types.h"
#include "nn/socket/ps4_lan.h"

struct in_addr { unsigned int s_addr; };

namespace {
// Module 110 (nifm), "not connected".
nn::Result NotConnected() { return nn::Result{110u | 1u << 9}; }
}

namespace nn { namespace nifm {

struct ProxySetting;

Result Initialize() { return ResultSuccess(); }
void SubmitNetworkRequest() {}
void SubmitNetworkRequestAndWait() {}
void CancelNetworkRequest() {}
bool IsNetworkRequestOnHold() { return false; }
bool IsNetworkAvailable() { return d3_ps4_lan_active() && d3_ps4_lan_config(nullptr, nullptr, nullptr); }
Result HandleNetworkRequestResult() { return NotConnected(); }
// 2.7.7: shows the system's network error dialog. Like the other console dialogs, nothing.
void HandleNetworkRequestErrorResult() {}
Result GetCurrentPrimaryIpAddress(in_addr * address)
{
    return d3_ps4_lan_active() && d3_ps4_lan_config(&address->s_addr, nullptr, nullptr) ? ResultSuccess() : NotConnected();
}
Result GetCurrentIpConfigInfo(in_addr * address, in_addr * mask, in_addr * gateway, in_addr * dns, in_addr * dns2)
{
    if (!d3_ps4_lan_active() || !d3_ps4_lan_config(&address->s_addr, &mask->s_addr, &gateway->s_addr))
    {
        return NotConnected();
    }
    dns->s_addr = dns2->s_addr = 0;     // a LAN game looks up no names
    return ResultSuccess();
}
Result GetCurrentProxySetting(ProxySetting *) { return NotConnected(); }

}}  // namespace nn::nifm
