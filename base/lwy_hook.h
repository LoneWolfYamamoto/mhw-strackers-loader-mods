// lwy_hook.h - detours for the start of game functions (build 421810 only).
//
// The caller says which 16 bytes a function starts with and how many of them are moved away (cut). There is no search and no full
// disassembler: a small length decoder only checks that these bytes can be moved, and refuses everything that it does not know.
//
// Works together with other hooks on the same function:
//   - somebody else was first (SharpPluginLoader, MinHook, SafetyHook, another DLL of this author): their jump is taken over;
//   - somebody comes later: the first bytes become a plain "jmp rel32" that all of them understand. SharpPluginLoader overwrites 7 bytes,
//     without correcting addresses in what follows the jump. So every instruction that starts in the first 7 bytes is moved away, also when
//     "cut" is smaller, and a function is refused when one of them is a branch or uses an address relative to itself
//     (SaveData:SelectSlot exe+0x1B8F190 and cSystem:Ctor exe+0x225B4B0 are such ones).
// One order is NOT safe and cannot be made safe from here: MinHook or SafetyHook first with only 5 or 6 bytes moved, then this one, then
// SharpPluginLoader. SharpPluginLoader corrects the way back only in the newest hook, and the oldest one leads into the bytes it overwrites.
//
// There is no "remove": putting the old bytes back would break whoever came later. The detour itself looks at a flag and passes the call
// on. The DLL must be pinned (the base does that).
#pragma once
#include <cstdint>

namespace lwy {

struct HookSpot {
    std::uint64_t address;            // start of the function; must be a multiple of 8
    std::uint8_t start[16];           // the game's own bytes there
    int cut;                          // whole instructions, 5..12 bytes, none of them with a rip-relative operand or a branch.
                                      // Below 7 it is raised to the next end of an instruction
};

enum class HookState {
    Ok, OkOnTopOfAnother,
    BadSpot, OtherBytes, NoMemoryNear, Protected, Busy, Changed,       // why this one could not be set
    HeldBack                                                            // this one could be set, but another one of the same call could not
};
const char* HookText(HookState s);

struct HookJob { HookSpot spot; void* detour; void** original; HookState state; };

// All or nothing: the other threads are stopped once, and either all functions are changed or none is.
// *original can be called as soon as the detour can be entered (it is set before the game's code is changed); it is null when nothing was
// set. Detours may be entered from any thread. At most kMaxHookJobs at a time.
constexpr int kMaxHookJobs = 32;
bool InstallTogether(HookJob* jobs, int count);
HookState InstallHook(const HookSpot& spot, void* detour, void** original);        // a single one

}  // namespace lwy
