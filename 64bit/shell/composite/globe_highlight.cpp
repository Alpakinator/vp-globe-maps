// globe_highlight.cpp - see globe_highlight.h
#include <windows.h>
#include <stddef.h>
#include <string.h>

#include "globe_highlight.h"

namespace {

struct Style;
struct Entry { DWORD shade; BYTE a[24]; Style* style; BYTE b[0x188 - 32]; };         // of one plot
struct Table { BYTE a[0x44]; DWORD width, height; Entry entry[32768]; };
struct Node { DWORD next, a, b; Table* self; void* fn; };                            // of a listener list
struct List { BYTE a[8]; Node* node; BYTE b[8]; DWORD count, head; };
static_assert(sizeof(Entry) == 0x188 && offsetof(Entry, style) == 0x1C && offsetof(Table, entry) == 0x4C, "highlight entry");
static_assert(sizeof(Node) == 20 && offsetof(List, count) == 0x14 && offsetof(List, head) == 0x18, "listener list");

typedef void (__cdecl* HandlerFn)(const BYTE* event, List* list);
typedef Style* (__thiscall* ListenerFn)(Table* self, const BYTE* event);
enum Kind { ClearAll, ShadeAll, ClearStyle, Kinds };

void (*s_log)(const char* fmt, ...);
void* s_fn[Kinds];
HandlerFn s_handler[Kinds];
bool s_said;

// The highlight table, when this event is one that would run past it
Table* TooWide(int k, const BYTE* event, const List* list)
{
	if (k == ShadeAll && !event[9]) return nullptr;                                  // one plot, not all
	DWORD at = list->head;
	for (DWORD i = 0; i < list->count && at != 0xFFFFFFF; ++i)
	{
		const Node& n = list->node[at];
		if (n.fn == s_fn[k])
		{
			const DWORD w = n.self->width, h = n.self->height, room = sizeof n.self->entry / sizeof(Entry);
			return w * w > room && h && w <= room && h <= room / w ? n.self : nullptr;
		}
		at = n.next;
	}
	return nullptr;
}

template <int K> void __cdecl Handler(const BYTE* event, List* list)
{
	Table* const t = TooWide(K, event, list);
	if (!t) { s_handler[K](event, list); return; }
	const DWORD width = t->width;
	t->width = 0;
	s_handler[K](event, list);
	// with a width of 0 this only looks the style up and returns it
	const Style* const style = K == ClearStyle ? ((ListenerFn)s_fn[K])(t, event) : nullptr;
	t->width = width;
	for (Entry *e = t->entry, *end = e + width * t->height; e != end; ++e)
	{
		if (K == ShadeAll) e->shade = event[8];
		else if (K == ClearAll || e->style == style) e->style = nullptr;
	}
	if (!s_said) { s_said = true; s_log("wide map: highlights cleared for %u x %u plots", width, t->height); }
}

const HandlerFn kHandler[Kinds] = { Handler<ClearAll>, Handler<ShadeAll>, Handler<ClearStyle> };

// Where each listener loads the width, squares it and starts at the first entry; -1: any byte
const short kClearAll[] = { 0x8B, 0x51, 0x44, 0x0F, 0xAF, 0xD2, 0x85, 0xD2, 0x76, 0x16, 0x8D, 0x41, 0x68, 0x8D, 0x49, 0x00, 0xC7, 0x00,
	0, 0, 0, 0, 0x05, 0x88, 0x01, 0, 0, 0x83, 0xEA, 0x01, 0x75, 0xF0, 0xC2, 0x04, 0x00 };
const short kShadeAll[] = { 0x83, 0xEC, 0x18, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x24, 0x80, 0x7F, 0x09, 0x00, 0x8B, 0xF1, 0x74, 0x29, 0x8B, 0x4E, 0x44,
	0x0F, 0xAF, 0xC9, 0x85, 0xC9, 0x0F, 0x86, -1, -1, -1, -1, 0x8D, 0x46, 0x4C, 0x0F, 0xB6, 0x57, 0x08, 0x89, 0x10, 0x05, 0x88, 0x01, 0, 0 };
const short kClearStyle[] = { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x8B, 0xF1, 0x8B, 0x0D, -1, -1, -1, -1, 0x8B, 0x11, 0x50, 0x8B, 0x42, 0x54, 0xFF, 0xD0,
	0x8B, 0xC8, 0xE8, -1, -1, -1, -1, 0x8B, 0xC8, 0xE8, -1, -1, -1, -1, 0x8B, 0x4E, 0x44, 0x0F, 0xAF, 0xC9, 0x85, 0xC9, 0x76, 0x18, 0x8D, 0x56, 0x68,
	0x39, 0x02, 0x75, 0x06, 0xC7, 0x02, 0, 0, 0, 0, 0x81, 0xC2, 0x88, 0x01, 0, 0, 0x83, 0xE9, 0x01, 0x75, 0xEB, 0x5E, 0xC2, 0x04, 0x00 };
const struct { const short* at; int len; } kShape[Kinds] = {
	{ kClearAll, sizeof kClearAll / 2 }, { kShadeAll, sizeof kShadeAll / 2 }, { kClearStyle, sizeof kClearStyle / 2 } };

const IMAGE_SECTION_HEADER* Section(uintptr_t base, const char* name)
{
	const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const IMAGE_SECTION_HEADER* h = IMAGE_FIRST_SECTION(nt);
	for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
		if (strncmp((const char*)h[i].Name, name, IMAGE_SIZEOF_SHORT_NAME) == 0) return &h[i];
	return nullptr;
}

bool Fits(const BYTE* p, const short* shape, int len)
{
	for (int i = 0; i < len; ++i)
		if (shape[i] >= 0 && p[i] != shape[i]) return false;
	return true;
}

// The code that registers a listener works out where its list hangs: "manager's index x 0x600", then a load at a fixed place
// plus that. The handler stands one word before the list.
DWORD* HandlerOf(const BYTE* helper)
{
	for (int i = 0; i < 0x60; ++i)
	{
		const BYTE* const p = helper + i;
		if (p[0] != 0x69 || (p[1] & 0xC0) != 0xC0 || *(const DWORD*)(p + 2) != 0x600) continue;
		DWORD index = 0;
		for (int b = 1; b <= 12 && b <= i; ++b)                                       // "mov eax, [index]" or "mov ecx, [index]" before it
		{
			if (p[-b] == 0x8B && b >= 6 && p[1 - b] == 0x0D) { index = *(const DWORD*)(p + 2 - b); break; }
			if (p[-b] == 0xA1 && b >= 5) { index = *(const DWORD*)(p + 1 - b); break; }
		}
		if (!index) return nullptr;
		for (int j = 6; j < 24; ++j)                                                  // "mov reg, [that register + list]"
			if (p[j] == 0x8B && (p[j + 1] & 0xC0) == 0x80 && (p[j + 1] & 7) == (p[1] & 7))
				return (DWORD*)(*(const DWORD*)(p + j + 2) + *(const DWORD*)index * 0x600 - 4);
		return nullptr;
	}
	return nullptr;
}

}  // namespace

void GlobeHighlight_Install(uintptr_t base, void (*log)(const char* fmt, ...))
{
	if (s_log) return;
	s_log = log;
	__try
	{
		const IMAGE_SECTION_HEADER* const text = Section(base, ".text");
		const IMAGE_SECTION_HEADER* const data = Section(base, ".data");
		if (!text || !data) return;
		const BYTE* const t = (const BYTE*)(base + text->VirtualAddress);
		const DWORD size = text->Misc.VirtualSize, dataAt = (DWORD)(base + data->VirtualAddress);
		int found[Kinds] = {}, named[Kinds] = {};
		DWORD* slot[Kinds] = {};
		for (DWORD i = 0; i + 80 <= size; ++i)
			for (int k = 0; k < Kinds; ++k)
				if (t[i] == kShape[k].at[0] && t[i + 1] == kShape[k].at[1] && Fits(t + i, kShape[k].at, kShape[k].len)) { s_fn[k] = (void*)(t + i); ++found[k]; }
		for (DWORD i = 0; i + 80 <= size; ++i)                                         // "mov [esp+0Ch], listener" and the call after it
		{
			if (t[i] != 0xC7 || t[i + 1] != 0x44 || t[i + 2] != 0x24 || t[i + 3] != 0x0C) continue;
			for (int k = 0; k < Kinds; ++k)
			{
				if (found[k] != 1 || *(const DWORD*)(t + i + 4) != (DWORD)(uintptr_t)s_fn[k]) continue;
				DWORD c = i + 8;
				while (c < i + 20 && t[c] != 0xE8) ++c;
				const DWORD to = c + 5 + *(const DWORD*)(t + c + 1);
				DWORD* const s = c < i + 20 && to + 0x80 <= size ? HandlerOf(t + to) : nullptr;
				if (!s || (slot[k] && slot[k] != s)) { named[k] = -9; continue; }
				slot[k] = s;
				++named[k];
			}
		}
		int ready = 0;
		for (int k = 0; k < Kinds; ++k)
		{
			const bool ok = named[k] > 0 && (DWORD)(uintptr_t)slot[k] - dataAt < data->Misc.VirtualSize
				&& *slot[k] - (DWORD)(uintptr_t)t < size && *(List**)(slot[k] + 1);
			if (!ok) { log("wide map: highlight listener %d was not recognised (%d, %d): maps of 182 plots across and more can end the game", k, found[k], named[k]); continue; }
			s_handler[k] = (HandlerFn)(uintptr_t)*slot[k];
			InterlockedExchange((volatile LONG*)slot[k], (LONG)(uintptr_t)kHandler[k]);
			++ready;
		}
		if (ready == Kinds) log("wide map: ready to clear the highlights of a map of any width");
	}
	__except (EXCEPTION_EXECUTE_HANDLER) { log("wide map: looking for the highlight listeners failed (0x%08lX)", GetExceptionCode()); }
}
