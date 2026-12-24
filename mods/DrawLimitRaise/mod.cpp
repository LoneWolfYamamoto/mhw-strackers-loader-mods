// Guiding Lands Draw Limit Raise (DrawLimitRaise), the version for Stracker's Loader.
//
// Every frame the game's unit manager (sMhUnit) builds a list of the things to draw: one list of units and three job lists. They are made
// once, at game start, with room for 10000 entries each, and the code that fills them does not look at the limit. When a heavily modded
// game needs more in the Guiding Lands, it writes behind the end and crashes. This mod gives the game larger lists.
//
// The SharpPluginLoader version changes four numbers in the code that makes the lists. Stracker's Loader can load a plugin after the lists
// were made, so this version does not change any code. Before the game's very first frame it takes room for four larger lists from the
// game's own memory pool, puts them in, and gives the old ones back.
//
// Why this is safe at that moment, and only then:
//   - The lists are filled only during the game's per-frame update (exe+0x2219840 and exe+0x2219230), and start() runs before the first
//     one. The game's clock of the last frame (sMhMain+0xAF600) is 0 until then; when it is not 0, nothing is changed.
//   - While the numbers of entries are 0, no code of the game looks into the lists. This is checked too.
//   - When the game closes it gives each list back to the pool whose number stands next to it. The new lists come from the same pools.
//   - The limits next to the lists are written by the game, but never read. They are set to the new number, as the game does it.
// More entries than Entries still go over the end, as before.
#include "../../base/lwy_game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;

constexpr int kGameEntries = 10000, kMostEntries = 30000, kStep = 1000;

char gEntriesText[32] = "20000";       // a text, so that a number outside the range is set to the nearest end and a typing error changes nothing

void ShowState(char* to, int size, bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .flags = kNextStart, .value = 1, .en = "Enabled", .ja = "入れる",
     .helpEn = "It works from the start of the game.", .helpJa = "ゲームの起動のときから働きます。"},
    {.section = "Settings", .key = "Entries", .kind = Kind::Text, .flags = kIniOnly | kNextStart, .en = "Limit of the draw list",
     .ja = "描画リストの上限",
     .helpEn = "10000 to 30000, rounded to a multiple of 1000. 10000 is the game's own value and changes nothing. 20000 takes about 1 MB more "
               "memory, 30000 about 2 MB.",
     .helpJa = "10000～30000 で、1000 の倍数に丸めます。10000 はゲームのままで、何も変えません。", .text = gEntriesText,
     .textSize = sizeof gEntriesText},
    {.kind = Kind::Status, .status = ShowState},
};
Setting& gEnabled = gSettings[0];

// ---------- the game's lists ----------
struct List {
    std::uint64_t entries;             // the memory
    std::uint32_t limit, pool;         // room for so many entries; number of the memory pool
};
struct DrawLists {
    List list[4];                      // units, then the three job lists
    std::uint32_t count[3];            // entries in use: units and first job list, second, third
};
constexpr std::uint64_t kLists = 0x3DDE70;             // in sMhUnit
constexpr std::uint32_t kEntrySize[4] = {8, 0x20, 0x20, 0x20};
constexpr std::uint64_t kLastFrame = 0xAF600;          // in sMhMain: float, seconds; 0 before the first frame

// The code that makes the lists. When another mod has changed it, that mod does the same job, and nothing is done here.
constexpr std::uint64_t kMakesUnits = 0x2218695, kMakesJobs = 0x2218717;
constexpr std::uint8_t kUnitsCode[] = {0xBA, 0x80, 0x38, 0x01, 0x00, 0x89, 0x6C, 0x24, 0x28, 0x49, 0x8B, 0x0C,
                                       0xFF, 0xC7, 0x83, 0x78, 0xDE, 0x3D, 0x00, 0x10, 0x27, 0x00, 0x00};
constexpr std::uint8_t kJobsCode[] = {0xBA, 0x00, 0xE2, 0x04, 0x00, 0x44, 0x89, 0x74, 0x24, 0x28, 0x49,
                                      0x8B, 0x0C, 0xF7, 0xC7, 0x47, 0xFC, 0x10, 0x27, 0x00, 0x00};

// ---------- the game's memory pools ----------
constexpr std::uint64_t kPools = 0x50EC920;            // 64 pointers to pools
constexpr int kPoolCount = 64, kTakeSlot = 7, kGiveSlot = 13;       // entries of a pool's method table
using TakeFn = void* (*)(std::uint64_t pool, std::uint64_t size, std::uint32_t align, std::uint32_t, std::uint32_t, std::uint32_t, std::uint64_t);
using GiveFn = void (*)(std::uint64_t pool, void* memory);
struct PoolClass { std::uint64_t table; addr::Code take, give; };
constexpr PoolClass kPoolClasses[] = {
    {0x34DF340,        // MtDefaultAllocator
     {0x21F1CC0, false, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48,
                         0x89, 0x7C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x0F, 0xB7, 0x41, 0x5A, 0x4C, 0x8B}},
     {0x21F1DA0, false, {0x48, 0x85, 0xD2, 0x0F, 0x84, 0x89, 0x00, 0x00, 0x00, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x0F, 0xB7,
                         0x41, 0x5A, 0x48, 0x8B, 0xF9, 0x48, 0x89, 0x5C, 0x24, 0x30, 0x48, 0x89, 0x6C, 0x24, 0x38, 0x48}}},
    {0x32575B0,        // MtScalableAllocator
     {0x21F2BB0, false, {0x4C, 0x8B, 0xDC, 0x45, 0x89, 0x43, 0x18, 0x55, 0x56, 0x57, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x78,
                         0x44, 0x8B, 0x91, 0x4C, 0x06, 0x00, 0x00, 0x41, 0x8B, 0xF0, 0x4C, 0x8B, 0xFA, 0x48, 0x8B, 0xF9}},
     {0x21F3150, false, {0x48, 0x85, 0xD2, 0x0F, 0x84, 0x08, 0x01, 0x00, 0x00, 0x53, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48,
                         0x8D, 0x05, 0xFA, 0x01, 0xF3, 0x02, 0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xD9, 0x48, 0x3B, 0xD0, 0x0F}}},
    {0x3502760,        // MtHeapAllocator
     {0x21F99B0, false, {0x40, 0x53, 0x55, 0x41, 0x54, 0x48, 0x83, 0xEC, 0x60, 0x41, 0x8B, 0xE8, 0x45, 0x8B, 0xE1, 0x48,
                         0x8B, 0xD9, 0x48, 0x85, 0xD2, 0x75, 0x10, 0x48, 0x8D, 0x05, 0x92, 0x99, 0xF2, 0x02, 0x48, 0x83}},
     {0x21FA630, false, {0x48, 0x85, 0xD2, 0x0F, 0x84, 0x5D, 0x03, 0x00, 0x00, 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48,
                         0x83, 0xEC, 0x60, 0x48, 0x8D, 0x05, 0x16, 0x8D, 0xF2, 0x02, 0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xD9}}},
};

struct Pool {
    std::uint64_t object = 0;
    TakeFn take = nullptr;
    GiveFn give = nullptr;
};

bool FindPool(std::uint32_t number, Pool& pool) {
    if (number >= kPoolCount) return false;
    pool.object = Ptr(Exe() + kPools + number * 8ull);
    const std::uint64_t table = pool.object ? Ptr(pool.object) : 0;
    for (const PoolClass& c : kPoolClasses) {
        std::uint64_t take, give;
        if (table != Exe() + c.table) continue;
        if (!Read(table + kTakeSlot * 8, take) || !Read(table + kGiveSlot * 8, give) || take != Exe() + c.take.rva || give != Exe() + c.give.rva)
            return false;
        pool.take = GameFunction<TakeFn>(c.take, "taking memory");
        pool.give = GameFunction<GiveFn>(c.give, "giving memory back");
        return pool.take && pool.give;
    }
    return false;
}

// ---------- raising the limit ----------
int gRaisedTo;                         // 0 = not raised in this start of the game
std::uint64_t gUnits;                  // sMhUnit, when it was raised
DrawLists gNew;                        // what was put in

// The number in the ini as the SharpPluginLoader version reads it: a whole number, set into the range and rounded. 0 = not a number.
int EntriesWanted() {
    const char* digits = gEntriesText[0] == '-' ? gEntriesText + 1 : gEntriesText;
    const std::size_t n = std::strlen(digits);
    if (n == 0 || n > 10 || std::strspn(digits, "0123456789") != n) return 0;
    const long long number = std::atoll(gEntriesText);
    if (number < INT32_MIN || number > INT32_MAX) return 0;
    const int inside = number < kGameEntries ? kGameEntries : number > kMostEntries ? kMostEntries : static_cast<int>(number);
    const int rounded = (inside + kStep / 2) / kStep * kStep;
    if (inside != number) Log("Entries %lld is outside %d..%d; %d is used", number, kGameEntries, kMostEntries, inside);
    if (rounded != inside) Log("Entries %d is not a multiple of %d; %d is used", inside, kStep, rounded);
    return rounded;
}

template <std::size_t N> bool CodeIs(std::uint64_t place, const std::uint8_t (&expected)[N]) {
    std::uint8_t now[N];
    return Read(Exe() + place, now, N) && !std::memcmp(now, expected, N);
}

// null = the lists can be exchanged now; otherwise the reason why not
const char* WhyNot(std::uint64_t units, DrawLists& now) {
    std::uint32_t lastFrame;
    const std::uint64_t main = Ptr(Exe() + kMainPtr);
    if (!units || !main || !Read(main + kLastFrame, lastFrame) || !Read(units + kLists, now)) return "the game's lists could not be read";
    if (!CodeIs(kMakesUnits, kUnitsCode) || !CodeIs(kMakesJobs, kJobsCode)) return "another mod has changed the code that makes the lists";
    for (const List& l : now.list) {
        if (l.limit != kGameEntries) return "the limit is not the game's own 10000";
        if (!Plausible(l.entries)) return "a list is missing";
    }
    if (lastFrame || now.count[0] || now.count[1] || now.count[2])
        return "too late: the game has drawn already when this mod came to work, so it does not work in this start";
    return nullptr;
}

void Raise(int entries) {
    const std::uint64_t units = Ptr(Exe() + kUnitPtr);
    DrawLists old;
    if (const char* why = WhyNot(units, old)) {
        Log("not raised: %s. Nothing was changed.", why);
        return;
    }
    Pool pool[4];
    for (int i = 0; i < 4; ++i)
        if (!FindPool(old.list[i].pool, pool[i])) {
            Log("not raised: the game's memory pool %u is not a known one. Nothing was changed.", old.list[i].pool);
            return;
        }

    // all four or none
    DrawLists larger = old;
    int got = 0;
    for (; got < 4; ++got) {
        const std::uint64_t size = static_cast<std::uint64_t>(entries) * kEntrySize[got];
        void* memory = pool[got].take(pool[got].object, size, 16, 0, 0, 0, 0);
        if (!memory) break;
        larger.list[got].entries = reinterpret_cast<std::uint64_t>(memory);
        larger.list[got].limit = static_cast<std::uint32_t>(entries);
    }
    const bool put = got == 4 && Write(units + kLists, larger.list);
    const DrawLists& unused = put ? old : larger;
    for (int i = 0; i < got; ++i) pool[i].give(pool[i].object, reinterpret_cast<void*>(unused.list[i].entries));
    if (!put) {
        Log("not raised: %s. The game keeps its own lists.",
            got == 4 ? "the new lists could not be put in" : "the game gave no memory for the larger lists");
        return;
    }
    gRaisedTo = entries;
    gUnits = units;
    gNew = larger;
    Log("OK: the draw list now holds %d entries instead of %d", entries, kGameEntries);
    for (int i = 0; i < 4; ++i)
        Detail("  list %d: 0x%llX -> 0x%llX, %u bytes, memory pool %u", i, static_cast<unsigned long long>(old.list[i].entries),
               static_cast<unsigned long long>(larger.list[i].entries), entries * kEntrySize[i], old.list[i].pool);
}

// Only shown when the lists were raised.
void ShowState(char* to, int size, bool ja) {
    if (gRaisedTo) std::snprintf(to, static_cast<std::size_t>(size), ja ? "いまの上限は %d です。" : "The limit is %d now.", gRaisedTo);
}

// false = not raised: the menu then says that the mod does not work in this start and that the log says why, as in the other version.
bool Start() {
    const int entries = EntriesWanted();
    if (!gEnabled.On()) Log("not raised: Enabled is 0. Nothing was changed.");
    else if (!entries) Log("not raised: Entries=%s is not a whole number. Nothing was changed.", gEntriesText);
    else if (entries == kGameEntries) Log("not raised: Entries is 10000, the game's own value. Nothing was changed.");
    else Raise(entries);
    return gRaisedTo != 0;
}

// ---------- detail log ----------
double gCheckAt = -1;                  // half a second after the first frame; 0 = done
std::uint32_t gMostSeen;               // rounded down to a multiple of 1000

void Tick() {
    if (!gRaisedTo || !gDetail.load(std::memory_order_relaxed)) return;
    DrawLists now;                     // the numbers of entries are those of the frame before
    if (!Read(gUnits + kLists, now)) return;
    const double seconds = Seconds();
    if (gCheckAt < 0) gCheckAt = seconds + 0.5;
    if (gCheckAt > 0 && seconds >= gCheckAt) {
        gCheckAt = 0;
        const bool same = !std::memcmp(now.list, gNew.list, sizeof now.list);
        Detail("half a second later: %s, limits %u/%u/%u/%u, entries %u/%u/%u",
               same ? "the larger lists are still in use" : "THE LISTS ARE OTHER ONES", now.list[0].limit, now.list[1].limit, now.list[2].limit,
               now.list[3].limit, now.count[0], now.count[1], now.count[2]);
    }
    if (now.count[0] < gMostSeen + kStep) return;
    gMostSeen = now.count[0] / kStep * kStep;
    Detail("most entries in one frame so far: %u of %d%s", now.count[0], gRaisedTo,
           now.count[0] > kGameEntries ? " (more than the game's own 10000: without this mod it would write behind the end of the list)" : "");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "DrawLimitRaise", .version = MOD_VERSION, .splDll = "DrawLimitRaise.dll",
    .titleEn = "Guiding Lands Draw Limit Raise", .titleJa = "導きの地の描く数を広げる",
    .aboutEn = "Helps against crashes in the Guiding Lands.", .aboutJa = "導きの地でゲームが落ちるのを防ぎます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = nullptr, .start = Start, .tick = Tick, .stop = nullptr};      // no stop: the larger lists stay, as in the other version
