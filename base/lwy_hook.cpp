// lwy_hook.cpp - see lwy_hook.h.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lwy_hook.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace lwy {
namespace {

// ---------- may these bytes be moved? ----------
// Length of the instruction at c. 0 = not known here, a branch, or an address relative to the instruction itself.
int MovableLength(const std::uint8_t* c) {
    int n = 0;
    bool small = false, wide = false;
    for (; c[n] == 0x66 || c[n] == 0xF2 || c[n] == 0xF3; ++n) small |= c[n] == 0x66;
    if ((c[n] & 0xF0) == 0x40) wide = (c[n++] & 8) != 0;
    const int number = small && !wide ? 2 : 4;       // size of a full number behind the instruction
    const int op = c[n++];
    int behind = 0;
    bool operand = true;
    if (op == 0x0F) {
        const int o = c[n++];
        if ((o >= 0x70 && o <= 0x73) || o == 0xA4 || o == 0xAC || o == 0xBA || o == 0xC2 || (o >= 0xC4 && o <= 0xC6)) behind = 1;
        else if (!((o >= 0x10 && o <= 0x17) || o == 0x1F || (o >= 0x28 && o <= 0x2F) || (o >= 0x40 && o <= 0x4F) || (o >= 0x51 && o <= 0x6F) ||
                   (o >= 0x74 && o <= 0x76) || o == 0x7E || o == 0x7F || (o >= 0x90 && o <= 0x9F) || o == 0xA3 || o == 0xAB || o == 0xAF ||
                   o == 0xB3 || o == 0xB6 || o == 0xB7 || (o >= 0xBB && o <= 0xBF) || (o >= 0xD0 && o <= 0xFE)))
            return 0;
    } else if (op < 0x40) {                          // add, or, adc, sbb, and, sub, xor, cmp
        if ((op & 7) > 5) return 0;
        operand = (op & 7) < 4;
        if (!operand) behind = (op & 7) == 4 ? 1 : number;
    } else if (op >= 0x50 && op <= 0x5F) {
        operand = false;                             // push, pop
    } else if (op >= 0xB0 && op <= 0xBF) {
        operand = false;                             // mov register, number
        behind = op < 0xB8 ? 1 : wide ? 8 : number;
    } else {
        switch (op) {
            case 0x63: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8D:
            case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xFE: break;
            case 0x80: case 0x83: case 0x6B: case 0xC0: case 0xC1: behind = 1; break;
            case 0x81: case 0x69: behind = number; break;
            case 0xC6: case 0xC7:
                if (c[n] & 0x38) return 0;
                behind = op == 0xC6 ? 1 : number;
                break;
            case 0xF6: case 0xF7: behind = (c[n] & 0x38) >= 0x10 ? 0 : op == 0xF6 ? 1 : number; break;
            case 0xFF:                               // inc, dec, push; the others are calls and jumps
                if ((c[n] & 0x38) != 0 && (c[n] & 0x38) != 0x08 && (c[n] & 0x38) != 0x30) return 0;
                break;
            case 0x6A: case 0xA8: operand = false; behind = 1; break;
            case 0x68: case 0xA9: operand = false; behind = number; break;
            case 0x90: case 0x98: case 0x99: operand = false; break;
            default: return 0;
        }
    }
    if (operand) {
        const int kind = c[n] >> 6;
        int base = c[n++] & 7;
        if (kind != 3) {
            if (kind == 0 && base == 5) return 0;    // relative to the instruction
            if (base == 4) base = c[n++] & 7;
            n += kind == 1 ? 1 : kind == 2 || base == 5 ? 4 : 0;
        }
    }
    return n + behind;
}

// How many bytes are moved: "cut", which must end behind an instruction, and at least everything that starts in the first 7 bytes.
// SharpPluginLoader overwrites those when it comes later. It does not correct what stands behind a jump, and it finds the jump back into them
// only in the newest hook; so no way station may lead back there. 0 = these bytes cannot be moved.
int MovedBytes(const HookSpot& s) {
    if (s.cut < 5 || s.cut > 12) return 0;
    std::uint8_t code[32] = {};
    std::memcpy(code, s.start, sizeof s.start);
    bool ends = false;
    int at = 0;
    while (at < s.cut || at < 7) {
        const int n = MovableLength(code + at);
        if (!n) return 0;
        at += n;
        ends |= at == s.cut;
    }
    return ends && at <= static_cast<int>(sizeof s.start) ? at : 0;         // only bytes that were compared
}

// ---------- the way stations ----------
// One slot of 64 bytes, near the game's code (reach of a jmp rel32):
//   +00 jmp [rip -> +30]   (the entry the game jumps to)
//   +10 the moved instructions, then a jump behind them (this is "original")
//   +30 address of the detour,  +38 address for the jump of a taken-over hook
// Code first and data last: Reloaded.Hooks (SharpPluginLoader) decodes the bytes from the entry on when it hooks on top of this one.
constexpr int kSlot = 64, kMoved = 0x10, kDetour = 0x30, kOther = 0x38, kPage = 0x1000;
std::uint8_t* gPage;
int gUsed = kPage;                    // bytes of gPage; a full page stays, the next one is taken

std::uint8_t* AllocateNear(std::uint64_t target) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const std::uint64_t step = si.dwAllocationGranularity, low = target > 0x7FF00000 ? target - 0x7FF00000 : step;
    for (std::uint64_t at = target & ~(step - 1); at > low;) {          // downwards, below the exe
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof m)) return nullptr;
        if (m.State == MEM_FREE)
            if (void* p = VirtualAlloc(reinterpret_cast<void*>(at), kPage, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE))
                return static_cast<std::uint8_t*>(p);
        const std::uint64_t start = m.State == MEM_FREE ? at : reinterpret_cast<std::uint64_t>(m.AllocationBase);
        if (start < step) return nullptr;
        at = (start - 1) & ~(step - 1);
    }
    return nullptr;
}

std::uint8_t* NextSlot(std::uint64_t target) {
    if (gUsed + kSlot > kPage) {
        std::uint8_t* page = AllocateNear(target);
        if (!page) return nullptr;
        gPage = page;
        gUsed = 0;
    }
    const std::int64_t gap = reinterpret_cast<std::int64_t>(gPage) - static_cast<std::int64_t>(target);
    if (gap > 0x7FFF0000 || gap < -0x7FFF0000) return nullptr;
    std::uint8_t* slot = gPage + gUsed;
    gUsed += kSlot;
    return slot;
}

void JumpThrough(std::uint8_t* code, std::uint8_t* pointer, std::uint64_t to) {        // jmp [rip+d]
    std::memcpy(pointer, &to, 8);
    code[0] = 0xFF;
    code[1] = 0x25;
    const std::int32_t d = static_cast<std::int32_t>(pointer - (code + 6));
    std::memcpy(code + 2, &d, 4);
}

void JumpNear(std::uint8_t* code, std::uint64_t at, std::uint64_t to) {                // jmp rel32, for the place "at"
    code[0] = 0xE9;
    const std::int32_t d = static_cast<std::int32_t>(static_cast<std::int64_t>(to - (at + 5)));
    std::memcpy(code + 1, &d, 4);
}

bool ReadHere(std::uint64_t address, void* to, SIZE_T size) {
    SIZE_T done = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), to, size, &done) && done == size;
}

// ---------- one function, everything but the change itself ----------
struct Plan {
    std::uint64_t target;
    std::uint8_t* slot;
    int cut;
    bool above;                       // on top of somebody else's hook
    LONG64 before, after;             // the first 8 bytes
    DWORD protection;                 // of the page, while it is open
};

HookState Prepare(const HookJob& job, Plan& p) {
    const std::uint64_t target = job.spot.address;
    p.cut = MovedBytes(job.spot);
    if (!target || (target & 7) != 0 || !job.detour || !p.cut) return HookState::BadSpot;
    std::uint8_t now[16];
    if (!ReadHere(target, now, sizeof now)) return HookState::OtherBytes;
    if (!p.slot) p.slot = NextSlot(target);
    if (!p.slot) return HookState::NoMemoryNear;
    std::uint8_t* const moved = p.slot + kMoved;
    std::memset(p.slot, 0xCC, kDetour);
    std::memset(p.slot + kDetour, 0, 16);

    p.target = target;
    p.above = std::memcmp(now, job.spot.start, sizeof now) != 0;
    if (!p.above) {
        std::memcpy(moved, now, static_cast<std::size_t>(p.cut));
        JumpNear(moved + p.cut, reinterpret_cast<std::uint64_t>(moved + p.cut), target + static_cast<unsigned>(p.cut));
    } else {                                                 // another hook is there: only its jump is taken over
        std::uint64_t to = 0;
        std::int32_t d;
        if (now[0] == 0xE9) {                                // jmp rel32: MinHook, SafetyHook, this one in another DLL
            std::memcpy(&d, now + 1, 4);
            to = target + 5 + static_cast<std::uint64_t>(static_cast<std::int64_t>(d));
            p.cut = 5;
            JumpThrough(moved, p.slot + kOther, to);
        } else if (now[0] == 0xFF && now[1] == 0x24 && now[2] == 0x25) {      // jmp [abs32]: Reloaded.Hooks (SharpPluginLoader)
            std::memcpy(&d, now + 3, 4);
            if (!ReadHere(static_cast<std::uint64_t>(static_cast<std::int64_t>(d)), &to, 8)) return HookState::OtherBytes;
            p.cut = 7;                                       // does not depend on its place; the pointer stays theirs
            std::memcpy(moved, now, 7);
        } else if (now[0] == 0xFF && now[1] == 0x25) {       // jmp [rip+d32]
            std::memcpy(&d, now + 2, 4);
            if (!ReadHere(target + 6 + static_cast<std::uint64_t>(static_cast<std::int64_t>(d)), &to, 8)) return HookState::OtherBytes;
            p.cut = 6;
            JumpThrough(moved, p.slot + kOther, to);
        }
        std::uint8_t there;
        if (!to || !ReadHere(to, &there, 1)) return HookState::OtherBytes;
    }
    JumpThrough(p.slot, p.slot + kDetour, reinterpret_cast<std::uint64_t>(job.detour));

    std::uint8_t head[8];
    std::memcpy(&p.before, now, 8);
    std::memcpy(head, now, 8);
    JumpNear(head, target, reinterpret_cast<std::uint64_t>(p.slot));
    for (int i = 5; i < p.cut && i < 8; ++i) head[i] = 0x90;                  // so that a later hook can decode what follows the jump
    std::memcpy(&p.after, head, 8);
    return p.above ? HookState::OkOnTopOfAnother : HookState::Ok;
}

// ---------- the other threads ----------
// Between StopOthers() and LetGo() nothing may allocate, log or take a lock: one of the stopped threads may hold it. (VirtualProtect only
// asks the kernel.)
constexpr int kMaxThreads = 1024;
struct Stopped { DWORD id; HANDLE handle; std::uint64_t at; };         // at: the instruction that comes next
Stopped gStopped[kMaxThreads];
int gStoppedCount;

// Another hooker of this kind (MinHook) can stop this thread in the same moment in which this one stops his: then both would stand still for
// good. So one more thread watches, which is never stopped from here: when this one has not come through in time, it lets it go on.
struct Guard {                         // from the heap; the watching thread frees it
    HANDLE done, whom;
};
DWORD gGuard;                          // the id of that thread
std::atomic<DWORD> gWatching{0};       // the id of the one that has begun to watch

DWORD WINAPI Watch(void* given) {
    const Guard g = *static_cast<Guard*>(given);
    HeapFree(GetProcessHeap(), 0, given);
    gWatching = GetCurrentThreadId();                    // from here on it needs no lock that a stopped thread could hold
    while (WaitForSingleObject(g.done, 100) == WAIT_TIMEOUT)
        for (DWORD stops = 1; stops != 0 && stops != static_cast<DWORD>(-1);) stops = ResumeThread(g.whom);
    CloseHandle(g.whom);
    CloseHandle(g.done);
    return 0;
}

// Gives the event that ends the watch, or null when there is none. Must be called before the first thread is stopped.
HANDLE StartGuard() {
    Guard g{CreateEventW(nullptr, TRUE, FALSE, nullptr), nullptr};
    void* room = HeapAlloc(GetProcessHeap(), 0, sizeof g);
    HANDLE done = nullptr, thread = nullptr;             // "done" is this side's own handle
    if (g.done && room && DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g.whom, 0, FALSE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(GetCurrentProcess(), g.done, GetCurrentProcess(), &done, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        std::memcpy(room, &g, sizeof g);
        thread = CreateThread(nullptr, 0x10000, Watch, room, CREATE_SUSPENDED, &gGuard);
    }
    if (thread) {
        SetThreadPriority(thread, THREAD_PRIORITY_TIME_CRITICAL);            // it only sleeps, and it must wake up when all processors are busy
        ResumeThread(thread);
        CloseHandle(thread);
        // A thread begins with the lock of the loader. When a thread that has it is stopped first (one that is just starting or ending), this one
        // would never come to its watching. That takes a millisecond; only on a computer with far too much to do it was more than 2 seconds.
        const ULONGLONG end = GetTickCount64() + 10000;
        while (gWatching != gGuard && GetTickCount64() < end) Sleep(1);
        if (gWatching == gGuard) return done;
        SetEvent(done);
        CloseHandle(done);
        return nullptr;
    }
    if (done) CloseHandle(done);
    if (g.whom) CloseHandle(g.whom);
    if (g.done) CloseHandle(g.done);
    if (room) HeapFree(GetProcessHeap(), 0, room);
    return nullptr;
}

// The next thread of this process. A list of all threads of the computer (Toolhelp) takes 50 ms and more, with the game standing still.
using NextThreadFn = LONG (NTAPI*)(HANDLE process, HANDLE thread, ACCESS_MASK access, ULONG attributes, ULONG flags, HANDLE* next);
NextThreadFn gNextThread;
constexpr LONG kNoMoreThreads = static_cast<LONG>(0x8000001A);

bool IsStopped(DWORD id) {
    for (int i = 0; i < gStoppedCount; ++i) if (gStopped[i].id == id) return true;
    return false;
}

// Stops one thread and waits until it really stands still. false = its place is not known. The handle is kept or closed.
bool Stop(HANDLE thread) {
    const DWORD id = GetThreadId(thread);
    if (id == GetCurrentThreadId() || id == gGuard || IsStopped(id) || SuspendThread(thread) == static_cast<DWORD>(-1)) {       // the last one: it is just ending
        CloseHandle(thread);
        return true;
    }
    CONTEXT c;
    c.ContextFlags = CONTEXT_CONTROL;
    const bool known = gStoppedCount < kMaxThreads && GetThreadContext(thread, &c);
    if (known) {
        gStopped[gStoppedCount++] = {id, thread, c.Rip};
    } else {
        ResumeThread(thread);
        CloseHandle(thread);
    }
    return known;
}

// true when all of them stand still: a last walk, taken while they did, found no new one
bool StopOthers() {
    for (int round = 0; round < 10; ++round) {
        const int before = gStoppedCount;
        HANDLE last = nullptr;
        bool all = true;
        while (all) {
            HANDLE next = nullptr, own = nullptr;                            // "next" is needed for the walk, so Stop() gets a second handle
            const LONG status = gNextThread(GetCurrentProcess(), last, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, 0, 0, &next);
            if (status < 0) {
                all = status == kNoMoreThreads;
                break;
            }
            all = DuplicateHandle(GetCurrentProcess(), next, GetCurrentProcess(), &own, 0, FALSE, DUPLICATE_SAME_ACCESS) && Stop(own);
            if (last) CloseHandle(last);
            last = next;
        }
        if (last) CloseHandle(last);
        if (!all) return false;
        if (gStoppedCount == before) return true;
    }
    return false;
}

void LetGo() {
    for (int i = 0; i < gStoppedCount; ++i) {
        ResumeThread(gStopped[i].handle);
        CloseHandle(gStopped[i].handle);
    }
    gStoppedCount = 0;
}

// no thread stands between two of the instructions that are about to disappear
bool NobodyInside(const Plan* plans, int count) {
    for (int i = 0; i < gStoppedCount; ++i)
        for (int k = 0; k < count; ++k)
            if (gStopped[i].at > plans[k].target && gStopped[i].at < plans[k].target + static_cast<unsigned>(plans[k].cut)) return false;
    return true;
}

// While the others stand still. The pages are opened and closed in here too: another hooker (SharpPluginLoader, MinHook) that is just
// changing a function on the same page would otherwise close it under this write, or find it closed for its own.
HookState ChangeNow(HookJob* jobs, Plan* plans, int count) {
    for (int i = 0; i < count; ++i)
        if (*reinterpret_cast<volatile LONG64*>(plans[i].target) != plans[i].before) return HookState::Changed;
    int open = 0;
    while (open < count && VirtualProtect(reinterpret_cast<void*>(plans[open].target), 8, PAGE_EXECUTE_READWRITE, &plans[open].protection)) ++open;
    const bool all = open == count;
    if (!all) jobs[open].state = HookState::Protected;
    for (int i = 0; i < count && all; ++i)                                   // 8 aligned bytes at once
        InterlockedExchange64(reinterpret_cast<volatile LONG64*>(plans[i].target), plans[i].after);
    DWORD unused;
    while (open--) VirtualProtect(reinterpret_cast<void*>(plans[open].target), 8, plans[open].protection, &unused);
    return all ? HookState::Ok : HookState::HeldBack;
}

HookState ChangeAll(HookJob* jobs, Plan* plans, int count) {
    HookState result = HookState::Busy;
    if (!gNextThread) gNextThread = reinterpret_cast<NextThreadFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtGetNextThread")));
    if (!gNextThread) return result;
    HANDLE watched = StartGuard();
    for (int round = 0; watched && round < 200 && result == HookState::Busy; ++round) {
        if (round) Sleep(1);
        if (StopOthers() && NobodyInside(plans, count)) result = ChangeNow(jobs, plans, count);
        LetGo();
    }
    if (watched) {
        SetEvent(watched);
        CloseHandle(watched);
    }
    return result;
}

bool Try(HookJob* jobs, Plan* plans, int count) {
    bool ready = true;
    for (int i = 0; i < count; ++i) {
        jobs[i].state = Prepare(jobs[i], plans[i]);
        for (int k = 0; k < i; ++k) if (jobs[k].spot.address == jobs[i].spot.address) jobs[i].state = HookState::BadSpot;       // twice the same
        ready &= jobs[i].state <= HookState::OkOnTopOfAnother;
    }
    HookState result = HookState::HeldBack;
    if (ready) {
        for (int i = 0; i < count; ++i) *jobs[i].original = plans[i].slot + kMoved;           // before the game can enter a detour
        FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
        result = ChangeAll(jobs, plans, count);
        FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    }
    if (result == HookState::Ok) return true;
    for (int i = 0; i < count; ++i) {
        *jobs[i].original = nullptr;
        if (jobs[i].state <= HookState::OkOnTopOfAnother) jobs[i].state = result;
    }
    return false;
}

}  // namespace

bool InstallTogether(HookJob* jobs, int count) {
    if (count <= 0) return count == 0;
    for (int i = 0; i < count; ++i) {
        *jobs[i].original = nullptr;
        jobs[i].state = HookState::Busy;
    }
    if (count > kMaxHookJobs) return false;
    char name[96];                                            // one at a time, over all DLLs that use this part
    std::snprintf(name, sizeof name, "Local\\LoneWolfYamamoto.MHW.Hook.%lu", GetCurrentProcessId());
    HANDLE turn = CreateMutexA(nullptr, FALSE, name);
    if (!turn) return false;
    bool done = false;
    const DWORD wait = WaitForSingleObject(turn, 5000);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
        std::uint8_t* const page = gPage;
        const int used = gUsed;
        Plan plans[kMaxHookJobs] = {};
        for (int i = 0; i < 3 && !done; ++i) {
            done = Try(jobs, plans, count);
            if (!done && jobs[0].state != HookState::Changed) break;          // Changed: somebody else was faster, look again
        }
        if (!done) gUsed = gPage == page ? used : 0;          // nobody has seen these slots
        ReleaseMutex(turn);
    }
    CloseHandle(turn);
    return done;
}

HookState InstallHook(const HookSpot& spot, void* detour, void** original) {
    HookJob job{spot, detour, original, HookState::Busy};
    InstallTogether(&job, 1);
    return job.state;
}

const char* HookText(HookState s) {
    switch (s) {
        case HookState::Ok: return "set";
        case HookState::OkOnTopOfAnother: return "set on top of another mod's hook";
        case HookState::BadSpot: return "the place cannot be hooked";
        case HookState::OtherBytes: return "the function starts with other bytes than expected";
        case HookState::NoMemoryNear: return "no free memory near the game's code";
        case HookState::Protected: return "the game's code cannot be made writable";
        case HookState::Busy: return "the game's threads could not be stopped at a safe place";
        case HookState::Changed: return "another mod changed the function at the same moment";
        case HookState::HeldBack: return "not set, because another one could not be set";
    }
    return "?";
}

}  // namespace lwy
