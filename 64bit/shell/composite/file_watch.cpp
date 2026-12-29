// file_watch.cpp - see file_watch.h
//
// The EXE asks for a change notification on the folder of every UI file it loads, hundreds of them, and answers each on the
// process's shared worker threads: it compares the file's time and asks for the next change. One file written in such a
// folder signals the watches of all files there at once, and each stays signalled until its answer has run. The workers that
// start for them need the loader's lock, the later ones wait for the earlier, and the answers fall ever further behind: under
// Wine a few writes ended in hundreds of threads, gigabytes of memory and a game that stands still.
// The answer is short, so it runs on the thread that waits (WT_EXECUTEINWAITTHREAD): no worker is started, and a changed
// file is still loaded again.
#include <windows.h>

#include "exe_import.h"
#include "file_watch.h"

namespace {

typedef BOOL (WINAPI* RegisterFn)(PHANDLE, HANDLE, WAITORTIMERCALLBACK, PVOID, ULONG, ULONG);
RegisterFn s_register;
uintptr_t s_base, s_end;

BOOL WINAPI Register(PHANDLE wait, HANDLE object, WAITORTIMERCALLBACK answer, PVOID context, ULONG ms, ULONG flags)
{
	// the EXE's own endless repeating waits: the folder watches
	if (ms == INFINITE && flags == WT_EXECUTEDEFAULT && (uintptr_t)answer >= s_base && (uintptr_t)answer < s_end)
		flags = WT_EXECUTEINWAITTHREAD;
	return s_register(wait, object, answer, context, ms, flags);
}

}  // namespace

void FileWatch_Install(uintptr_t base, void (*log)(const char* fmt, ...))
{
	__try
	{
		DWORD* const slot = exe_import::FindSlot(base, "KERNEL32", "RegisterWaitForSingleObject");
		if (!slot || !*slot) { log("file watches: the import slot was not found: left as they are"); return; }
		const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
		s_base = base;
		s_end = base + nt->OptionalHeader.SizeOfImage;
		s_register = (RegisterFn)*slot;
		MemoryBarrier();
		if (!exe_import::Put(slot, (DWORD)(uintptr_t)&Register)) log("file watches: the import slot cannot be written: left as they are");
		else log("file watches: changed files are answered on the waiting threads");
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { log("file watches: exception 0x%08X: left as they are", GetExceptionCode()); }
}
