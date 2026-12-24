// lwy_links.h - what some mods of this author offer to each other (Offer / Find of lwy_base.h). A FIXED AGREEMENT between separate DLLs:
// never change a struct here; a new form gets a new name with the next number.
//
// Neither side needs the other. The one that uses a thing looks for it (Find) each time, or at least every second, and does without it when
// there is none. Everything here is for the game's main thread, unless it says otherwise. The one that offers functions keeps them working for
// good: when it is switched off or has stopped, they answer that they did nothing.
#pragma once
#include "lwy_base.h"

namespace lwy::links {

// ---------- PouchResetKey, used by PickupAll ----------
constexpr const char* kPouch = "PouchResetKey.Pouch.1";
struct Pouch {
    // how many of this item the pouch had at the start of the quest (what a reset leaves of it); -1 = a reset would not lower it, or not known
    int (*startCount)(int item);
    // whether a reset would free a slot of the item pouch
    bool (*freesSlot)();
    // puts the pouch back to its state at the start. quiet = no line in the chat, by = the mod that asks. false = nothing was done and "said"
    // is empty; true = done, and "said" tells what, for the log
    bool (*resetNow)(bool quiet, const char* by, char* said, int size);
    // sends materials to the item box. false = nothing was done and asking again will not help now; true: "said" begins with "sent " (at least
    // one item was moved) or with "log only: " (it only wrote what it would send)
    bool (*sendMaterials)(bool quiet, const char* by, char* said, int size);
};

// ---------- SlingerMegaBarrel, used by MultiplyingMegaBarrels ----------
// Which barrels it blew up: one note per barrel, written right before its fuse is lit. Any thread, under the lock.
constexpr const char* kFuses = "SlingerMegaBarrel.Fuses.1";
enum ShotEnd : std::int32_t { RanOut = 0, HitSomething = 1, HitNoMonster = 2 };     // end of its range in the air; a monster, or not known; the ground, a wall, a thing
struct Fuses {
    static constexpr int kMost = 8;
    SRWLOCK lock;
    std::uint32_t written;                    // how many ever; the newest is at (written - 1) % kMost
    struct { std::uint64_t barrel; std::int64_t lit; std::int32_t end, reserved; } note[kMost];     // lit: QueryPerformanceCounter
};

}  // namespace lwy::links
