// srv_net_detour.h - globe maps: a rebase across a cut of the net. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace srvextras {

// Globe maps: is the straight way over the net from one plot to the other much longer than the way on the globe? It is
// across a cut. False on a flat map. (Its own header: the remote folder is built without the renderer's.)
bool NetIsDetour(int from, int to);

}  // namespace srvextras
