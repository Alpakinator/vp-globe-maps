// proxy_globe.h - globe maps: what the proxy knows of the map being played. Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ProxyGlobe
{
// Whether the map is a globe, from its announcement on (the server writes it into the main shell section). Any thread.
bool OnGlobe();
}
