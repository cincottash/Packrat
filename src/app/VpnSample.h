// Made-up VPNs for pictures of the VPN page: no tool is asked, and nothing of the user's own is shown.
#pragma once

#include "OwnVpns.h"
#include "VpnClients.h"

namespace vpnsample {

VpnClient::State express(bool on);
QList<core::vpn::Place> expressPlaces();
core::vpn::Speed speed();
VpnClient::State windscribe(bool on);
QList<core::vpn::Place> windscribePlaces();
QList<OwnVpns::Vpn> own(bool on);

}  // namespace vpnsample
