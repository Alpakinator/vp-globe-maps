// globe_stack.cpp - see globe_stack.h
#include <windows.h>
#include <float.h>
#include <string.h>
#include <xmmintrin.h>

#include "globe_stack.h"

namespace {

typedef void (__fastcall* StepFn)(void* self);           // no arguments: a register is all it could be given

const SIZE_T kStack = 16 * 1024 * 1024;                  // address space, given back after the step
const float kWide = 64.0f * 160;                         // from this width on (a flat map of the usual shape overflows at 180)

StepFn s_step;
DWORD* s_slot;
const volatile float* s_period;
void (*s_log)(const char* fmt, ...);

struct Run { void* self; void* back; unsigned csr; unsigned short cw; };

void CALLBACK OnFiber(void* p)
{
	Run& r = *(Run*)p;
	// a fiber starts with the default rounding and precision; the EXE set its own
	unsigned short cw = r.cw;
	__asm fldcw cw
	_mm_setcsr(r.csr);
	s_step(r.self);
	SwitchToFiber(r.back);
}

void __fastcall Step(void* self)
{
	if (!(*s_period >= kWide)) { s_step(self); return; }
	const bool already = IsThreadAFiber() != FALSE;
	Run r = { self, already ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH), _mm_getcsr(), 0 };
	unsigned short cw;
	__asm fnstcw cw
	r.cw = cw;
	void* const f = r.back ? CreateFiberEx(64 * 1024, kStack, FIBER_FLAG_FLOAT_SWITCH, OnFiber, &r) : nullptr;
	if (f)
	{
		s_log("wide map (%.0f plots across): laying it out on a stack of %u MB", (*s_period + 1) / 64, (unsigned)(kStack >> 20));
		SwitchToFiber(f);
		DeleteFiber(f);
		s_log("wide map: laid out");
	}
	else s_log("wide map: no larger stack (error %lu): the game may end here", GetLastError());
	if (r.back && !already) ConvertFiberToThread();
	if (!f) s_step(self);
}

const IMAGE_SECTION_HEADER* Section(uintptr_t base, const char* name)
{
	const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const IMAGE_SECTION_HEADER* h = IMAGE_FIRST_SECTION(nt);
	for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
		if (strncmp((const char*)h[i].Name, name, IMAGE_SIZEOF_SHORT_NAME) == 0) return &h[i];
	return nullptr;
}

// -1: any byte. The frame it makes, then the map's bounds and size read from globals.
const short kFirst[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x81, 0xEC, 0x90, 0x02, 0x00, 0x00, 0x8B, 0x15, -1, -1, -1, -1,
	0x8B, 0x0D, -1, -1, -1, -1, 0xA1, -1, -1, -1, -1, 0x53, 0x8B, 0x1D, -1, -1, -1, -1, 0x55, 0x8B, 0x2D };
const int kFirstLen = sizeof kFirst / sizeof *kFirst;

}  // namespace

void GlobeStack_Install(uintptr_t base, const volatile float* period, void (*log)(const char* fmt, ...))
{
	if (s_step) return;
	__try
	{
		const IMAGE_SECTION_HEADER* const text = Section(base, ".text");
		const IMAGE_SECTION_HEADER* const rdata = Section(base, ".rdata");
		if (!text || !rdata) return;
		uintptr_t at = 0;
		int found = 0, named = 0;
		const unsigned char* const t = (const unsigned char*)(base + text->VirtualAddress);
		for (DWORD i = 0; i + kFirstLen <= text->Misc.VirtualSize; ++i)
		{
			if (t[i] != kFirst[0] || t[i + 7] != kFirst[7]) continue;
			int k = 0;
			while (k < kFirstLen && (kFirst[k] < 0 || t[i + k] == kFirst[k])) ++k;
			if (k == kFirstLen) { at = (uintptr_t)(t + i); ++found; }
		}
		DWORD* const d = (DWORD*)(base + rdata->VirtualAddress);
		DWORD* slot = nullptr;
		if (found == 1)
			for (DWORD i = 0; i < rdata->Misc.VirtualSize / 4; ++i)
				if (d[i] == (DWORD)at) { slot = &d[i]; ++named; }
		if (found != 1 || named != 1)
		{
			log("wide map: the step that lays out the map was not recognised (%d, %d): maps of about 21,800 plots and more end the game", found, named);
			return;
		}
		s_period = period;
		s_log = log;
		s_slot = slot;
		DWORD old;
		if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return;
		s_step = (StepFn)at;
		InterlockedExchange((volatile LONG*)slot, (LONG)&Step);
		VirtualProtect(slot, 4, old, &old);
		log("wide map: ready to lay it out on a larger stack");
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { log("wide map: looking for the step that lays out the map failed (0x%08lX)", GetExceptionCode()); }
}
