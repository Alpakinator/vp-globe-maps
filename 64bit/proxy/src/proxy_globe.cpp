// proxy_globe.cpp - see proxy_globe.h.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "proxy_rt_internal.h"
#include "proxy_ifaces.gen.h"
#include "proxy_local.h"
#include "proxy_globe.h"
#include "shell_shared.h"

namespace
{
struct Section
{
	CRITICAL_SECTION cs;
	Section() { InitializeCriticalSection(&cs); }   // never deleted: other threads may still ask at the end
} g_section;
long g_generation = -1;             // ProxyLocal::PlotGeneration when g_hdr was opened
const VPShellHeader* g_hdr = NULL;  // the main shell section

// Under the lock: VPShellHeader::globe, 0 on a flat map. With another map its section can be another one.
uint32_t Globe()
{
	const long g = ProxyLocal::PlotGeneration();
	if (g != g_generation)
	{
		g_generation = g;
		if (g_hdr) UnmapViewOfFile(g_hdr);
		g_hdr = NULL;
	}
	if (!g_hdr)
	{
		wchar_t name[256];
		const DWORD n = GetEnvironmentVariableW(L"VPSHELL_SECTION", name, 256);
		if (n == 0 || n >= 256) return 0;
		const HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
		if (!h) return 0;
		g_hdr = static_cast<const VPShellHeader*>(MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(VPShellHeader)));
		CloseHandle(h);
		if (!g_hdr) return 0;
	}
	return g_hdr->globe;
}
}  // namespace

bool ProxyGlobe::OnGlobe()
{
	EnterCriticalSection(&g_section.cs);
	const bool on = Globe() != 0;
	LeaveCriticalSection(&g_section.cs);
	return on;
}
