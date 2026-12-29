// file_watch.h - the EXE's own watch on the folders of its UI and mod files, without the runaway of threads
#pragma once
#include <stdint.h>

// Once, on an EXE build that is known. One import slot is changed; when it is not found, nothing is.
void FileWatch_Install(uintptr_t base, void (*log)(const char* fmt, ...));
