// exe_import.h - the EXE's import slots: found by the names of the DLL and of the function, and set. Data only, no code.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string.h>

namespace exe_import {

inline DWORD* FindSlot(uintptr_t base, const char* dll, const char* name)
{
	const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (!dir.VirtualAddress) return nullptr;
	for (const IMAGE_IMPORT_DESCRIPTOR* d = (const IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; ++d)
	{
		if (_strnicmp((const char*)(base + d->Name), dll, strlen(dll)) != 0 || !d->OriginalFirstThunk) continue;
		const DWORD* names = (const DWORD*)(base + d->OriginalFirstThunk);
		DWORD* slots = (DWORD*)(base + d->FirstThunk);
		for (int i = 0; names[i]; ++i)
			if (!IMAGE_SNAP_BY_ORDINAL32(names[i]) && strcmp((const char*)(base + names[i] + 2), name) == 0) return &slots[i];
	}
	return nullptr;
}
inline bool Put(DWORD* slot, DWORD value)
{
	DWORD old;
	if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return false;
	InterlockedExchange((volatile LONG*)slot, (LONG)value);
	VirtualProtect(slot, 4, old, &old);
	return true;
}

}  // namespace exe_import
