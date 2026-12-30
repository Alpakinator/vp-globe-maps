// hlsl_ahead.h - compiles HLSL before it is needed, on threads of its own.
//
// Some of the globe's programs take the compiler up to two seconds. Compiled by the thread that draws, at their first
// draw, they held the game's first pictures of a globe up for ten seconds in all. Ahead() hands them to a few threads
// while the map still loads; Compile() then gives what they made. It takes the place of D3DCompile: a program nobody
// asked for ahead is compiled there and then, one that is under way is waited for. The code of every program is kept, so
// a second request for the same text is free. All with optimisation level 3.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <d3dcompiler.h>

#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace hlslahead {

const int kThreads = 4;

struct Program {
    pD3DCompile compile;
    std::string source, name, entry, target;
    std::vector<std::pair<std::string, std::string>> macros;
    ID3DBlob *code, *errors;
    HRESULT result;
    int state;      // 0 waits, 1 is being compiled, 2 done
};

struct Store {
    SRWLOCK lock;
    CONDITION_VARIABLE done;
    std::map<std::string, Program> programs;   // never erased: their addresses stay
    std::deque<Program*> queue;
    int threads;
    Store() : threads(0) {
        InitializeSRWLock(&lock);
        InitializeConditionVariable(&done);
    }
};

inline Store& store() {
    static Store* const s = new Store;          // outlives every thread
    return *s;
}

// Under the lock, which is let go meanwhile; p.state is 1.
inline void run(Store& s, Program& p) {
    ReleaseSRWLockExclusive(&s.lock);
    std::vector<D3D_SHADER_MACRO> m;
    for (const auto& x : p.macros) m.push_back(D3D_SHADER_MACRO{x.first.c_str(), x.second.c_str()});
    m.push_back(D3D_SHADER_MACRO{nullptr, nullptr});
    ID3DBlob *code = nullptr, *errors = nullptr;
    const HRESULT h = p.compile(p.source.data(), p.source.size(), p.name.c_str(), m.data(), nullptr, p.entry.c_str(), p.target.c_str(),
                                D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    AcquireSRWLockExclusive(&s.lock);
    p.code = code;
    p.errors = errors;
    p.result = SUCCEEDED(h) && !code ? E_FAIL : h;
    p.state = 2;
    WakeAllConditionVariable(&s.done);
}

inline DWORD WINAPI worker(void* module) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);   // the loading goes first
    Store& s = store();
    AcquireSRWLockExclusive(&s.lock);
    while (!s.queue.empty()) {
        Program* const p = s.queue.front();
        s.queue.pop_front();
        if (p->state) continue;                 // whoever needed it has it
        p->state = 1;
        run(s, *p);
    }
    --s.threads;
    ReleaseSRWLockExclusive(&s.lock);
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

// Under the lock.
inline Program& find(Store& s, pD3DCompile compile, const void* src, size_t size, const char* name, const D3D_SHADER_MACRO* mac,
                     const char* entry, const char* target) {
    std::string key = std::string(entry) + '\n' + target + '\n';
    for (const D3D_SHADER_MACRO* m = mac; m && m->Name; ++m) key += std::string(m->Name) + '=' + m->Definition + '\n';
    key.append(static_cast<const char*>(src), size);
    const auto at = s.programs.find(key);
    if (at != s.programs.end()) return at->second;
    Program p = {};
    p.compile = compile;
    p.source.assign(static_cast<const char*>(src), size);
    p.name = name;
    p.entry = entry;
    p.target = target;
    for (const D3D_SHADER_MACRO* m = mac; m && m->Name; ++m) p.macros.emplace_back(m->Name, m->Definition);
    return s.programs.emplace(std::move(key), std::move(p)).first->second;
}

// Will be needed soon. Ask for the longest first.
inline void Ahead(pD3DCompile compile, const void* src, size_t size, const char* name, const D3D_SHADER_MACRO* mac, const char* entry,
                  const char* target) {
    if (!compile) return;
    Store& s = store();
    AcquireSRWLockExclusive(&s.lock);
    Program& p = find(s, compile, src, size, name, mac, entry, target);
    if (!p.state) {
        s.queue.push_back(&p);
        HMODULE me = nullptr;
        if (s.threads < kThreads && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &me)) {
            const HANDLE t = CreateThread(nullptr, 0, &worker, me, 0, nullptr);
            if (t) {
                ++s.threads;
                CloseHandle(t);
            } else
                FreeLibrary(me);                // without a thread it is compiled when it is needed
        }
    }
    ReleaseSRWLockExclusive(&s.lock);
}

// Everything asked for ahead is compiled.
inline bool Idle() {
    Store& s = store();
    AcquireSRWLockExclusive(&s.lock);
    const bool idle = !s.threads;
    ReleaseSRWLockExclusive(&s.lock);
    return idle;
}

// D3DCompile's answer; both blobs are the caller's to release. waited: the milliseconds this call took.
inline HRESULT Compile(pD3DCompile compile, const void* src, size_t size, const char* name, const D3D_SHADER_MACRO* mac, const char* entry,
                       const char* target, ID3DBlob** code, ID3DBlob** errors, double* waited = nullptr) {
    *code = nullptr;
    if (errors) *errors = nullptr;
    if (waited) *waited = 0;
    if (!compile) return E_FAIL;
    LARGE_INTEGER a, b, f;
    QueryPerformanceCounter(&a);
    Store& s = store();
    AcquireSRWLockExclusive(&s.lock);
    Program& p = find(s, compile, src, size, name, mac, entry, target);
    if (!p.state) {
        p.state = 1;
        run(s, p);
    }
    while (p.state != 2) SleepConditionVariableSRW(&s.done, &s.lock, INFINITE, 0);
    const HRESULT h = p.result;
    if ((*code = p.code) != nullptr) p.code->AddRef();
    if (errors && (*errors = p.errors) != nullptr) p.errors->AddRef();
    ReleaseSRWLockExclusive(&s.lock);
    QueryPerformanceCounter(&b);
    QueryPerformanceFrequency(&f);
    if (waited) *waited = 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(f.QuadPart);
    return h;
}

}  // namespace hlslahead
