// Mutually Multiplying Mega Barrels (MultiplyingMegaBarrels), the version for Stracker's Loader.
//
// When a Mega Barrel Bomb that you placed (or shot with the slinger, with the mod SlingerMegaBarrel) blows up, new ones fly in from all sides, two
// at a time. Each is caught in the blast before it and calls the next ones. This goes on for as long as the blasts hit the monster.
//
// How it works:
//   - Two hooks. One on the game's function that makes barrels and similar things (exe+0x16EB8D0), one on the function that makes blasts and
//     shots (exe+0x1AA7A30). Both let the game's function run first and unchanged and then leave a note; Tick() reads the notes one frame later.
//   - A new barrel is made by the game's own function, called in Tick(). Its place, its rotation and the numbers of a placed barrel are written
//     into it, as the game does it when a hunter places one. From then on it is a real barrel, for the other hunters too.
//   - It flies because its place and rotation are written anew in every frame until it lands. Then nothing is written any more: the blasts, the
//     damage and the chain reaction are the game's own.
//   - "Clear leftover barrels" sets the game's own mark for "remove this" on the barrels that this mod made. Between two chains the mod does the
//     same by itself, but leaves the last few standing (StepTidy).
//
// rules.h: numbers and flights. judge.h: hit or miss. chain.h: when the next barrel comes and when the chain ends. This file: the game.
//
// Every barrel is checked right before something is written into it. Whatever is not as expected ends the flights without another write, and no
// more barrels are made until the game is restarted (the log says why).
#include "../../base/lwy_links.h"
#include "chain.h"
#include "judge.h"

#include <intrin.h>
#include <iterator>

namespace {

// ---------- the game's code: the same places as the SharpPluginLoader version checks. "?" is any byte ----------
struct Place { u64 at; const char* bytes; };
constexpr u64 kCreate = 0x16EB8D0, kShell = 0x1AA7A30;
constexpr Place kCode[] = {
    {0x16EB8F2, "44 8B E2 8B E9 48 85 FF 74 30 33 F6 8B DE"},
    {0x1AA7A4D, "4D 8B F9 4D 8B E8 4C 8B F2 48 8B F9 48 85 C9"},
    {0x221909E, "80 79 30 00 48 89 74 24 50 4C 89 74 24 58 75 09 80 3D ? ? ? ? 00 74 0A 48 83 C1 08 FF 15 ? ? ? ? 48 69 F5 F8 00 00 00 4C 8B F5"},
    {0x16EBA24, "8B 4F 20 E8 ? ? ? ? 4C 8B 4F 28 4D 8B C6 48 8B 0D ? ? ? ? 8B D0 40 88 74 24 20 E8"},
    // how the game writes the place, the rotation and the numbers of a barrel that is placed
    {0x1F76DEE, "F3 44 0F 11 83 60 01 00 00 48 8B CB F3 44 0F 11 8B 64 01 00 00 F3 0F 11 BB 68 01 00 00 C7 83 6C 01 00 00 00 00 00 00 "
                "E8 ? ? ? ? 48 8B CE E8 ? ? ? ? 48 8B F8 48 85 C0 0F 84 ? ? ? ? F6 80 38 89 00 00 01 74 0A 81 8B 28 09 00 00 00 00 40 00 "
                "48 8B 13 48 8B CB FF 52 20 8B 0D ? ? ? ? 39 48 34 75 ? BA 80 00 00 00 48 8B CF E8 ? ? ? ? 89 83 20 0C 00 00"},
    {0x222A560, "8B 02 89 81 70 01 00 00 8B 42 04 89 81 74 01 00 00 8B 42 08 89 81 78 01 00 00 8B 42 0C 89 81 7C 01 00 00 C3"},
    {0x1CED420, "8B C2 48 8D 15 ? ? ? ? 8B 04 82 89 81 E4 0B 00 00 C7 81 08 0C 00 00 02 00 00 00 C3"},
};
// the table in which the game finds a placed barrel by its number; without it only one check less is made
constexpr Place kNumberCode[] = {
    {0x1CED718, "48 8B 0D ? ? ? ? 48 8B D7 E8 ? ? ? ? 48 8B 07 4C 8D 05 ? ? ? ? 44 8B 8F E4 08 00 00"},
    {0x1CEB26A, "48 8B 0D ? ? ? ? 48 8B D6 E8 ? ? ? ? 48 8B 8E 30 08 00 00 48 85 C9 74 ? F6 41 0C 0E"},
    {0x1A90F45, "83 BB 08 0C 00 00 00 74 ? 48 63 8B E4 0B 00 00 48 8B 87 68 08 00 00 48 89 1C C8"},
    {0x1A990B9, "83 BB 08 0C 00 00 00 74 ? 48 63 8B E4 0B 00 00 48 8B 87 68 08 00 00 48 C7 04 C8 00 00 00 00"},
};
struct Lead { u64 from, to; };                   // a 4-byte distance in the code, and where it has to lead
constexpr Lead kLeads[] = {{0x221909E + 18, 0x51C4108}, {0x16EBA24 + 18, addr::kSMhUnitPtr}, {0x16EBA24 + 30, 0x2219070},
                           {0x1F76DEE + 0x28, 0x222A560}, {0x1F76DEE + 0xD0, 0x1CED420}};
constexpr Lead kNumberLeads[] = {{0x1CED718 + 3, addr::kSGimmickPtr}, {0x1CEB26A + 3, addr::kSGimmickPtr}, {0x1CED718 + 11, 0x1A90710},
                                 {0x1CEB26A + 11, 0x1A98960}};
// where the blast of a barrel is asked for, by what set it off: the eighth caller of the function that makes the blast
constexpr u64 kByBarrel = 0x12DB0DC, kBySlinger = 0x12DB19F, kByWeapon = 0x12DB262;
constexpr int kCallers = 8;

// ---------- a barrel (class uGm017) ----------
constexpr u64 kBarrelTable = 0x345BB00, kBarrelFirst = 0x1D1C0F0;            // its method table, and the first entry of it
constexpr u32 kMegaBarrel = 0x41;                // the kind that the function is called with
enum : u64 { kState = 0xC, kPosition = 0x160, kRotation = 0x170, kSetA = 0x878, kHealth = 0x888, kSetKind = 0x8D8, kFlags = 0x928, kRemove = 0x92C,
             kSetB = 0xB98, kNumber = 0xBE4, kFloorOf = 0xBF0, kKind = 0xC08, kPlaceOf = 0xC20, kBlastOf = 0xC40, kBlockEnd = 0xC78 };
constexpr u64 kBlastOwner = 0xB70;               // in the blast
constexpr u32 kAlive = 8, kRemoveBit = 0x800, kBadBits = 0x803;              // kRemoveBit: the game takes the thing away within about 40 frames
constexpr u64 kNumberTable = 0x868;              // in sGimmick: a pointer to the barrels by their numbers
constexpr int kGuidingLands = 109;

void ClearNow();
void StateLine(char* to, int size, bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる",
     .helpEn = "Off when the game starts: it can only be switched on again for the next start.",
     .helpJa = "ゲームの起動のときに切だと、次の起動まで働きません。"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = StateLine},
    {.section = "Settings", .key = "ClearNow", .kind = Kind::Button, .en = "Clear leftover barrels", .ja = "残った大タル爆弾G を消す",
     .helpEn = "In a quest or the Guiding Lands. The barrels you placed yourself stay.",
     .helpJa = "クエスト中か、導きの地で使えます。自分で置いた大タル爆弾G は残ります。", .press = ClearNow},
    {.section = "Settings", .key = "ShowStatus", .flags = kAdvanced | kKeep, .value = 0, .en = "Show the state of the chain", .ja = "連鎖の状態を画面に出す",
     .helpEn = "One line in the top left corner, in quests and in the Guiding Lands.", .helpJa = "クエスト中と導きの地で、画面の左上に 1 行出します。"},
};
Setting &sEnabled = gSettings[0], &sShowStatus = gSettings[3];

// ---------- what the hooks and Tick() share ----------
struct Values {                                  // of a barrel
    bool ok = false;
    u32 state = 0, flags = 0, remove = 0, kind = 0, number = 0, floor = 0, place = 0;
    Vec pos;
    Quat quat;
    bool setUp = false;                          // the game has set it up (one frame after it was made)
    float health = std::numeric_limits<float>::quiet_NaN();
};
struct Created { u64 at, hunter; i64 frame, ts; int own; bool isBarrel; };
struct Blown { u64 at; i64 frame, ts; bool mainThread; int epoch, quest; Cause cause; Values v; };
struct Owned { u64 at, owner; i64 frame; };      // the second part of a blast: whose it is

constexpr int kQueue = 64, kMostKnown = 64;
template <class T> struct Queue {                // under gLock
    T item[kQueue] = {};
    int count = 0;
    bool lost = false;
    void Push(const T& v) {
        if (count < kQueue) item[count++] = v;
        else lost = true;
    }
};
SRWLOCK gLock = SRWLOCK_INIT;
Queue<Created> gCreated;
Queue<Blown> gBlown;
Queue<Owned> gOwned;
struct { u64 at; bool member; } gKnown[kMostKnown + 1];                      // addresses of the known barrels; member: of the chain that runs
int gKnownCount = 0;

std::atomic<bool> gReady{false};                 // the hooks only pass the calls on while this is off
std::atomic<bool> gWatchRoots{false};            // the cause of a blast is wanted for all known barrels, not only for those of the chain
std::atomic<i64> gFrame{0}, gForeignFrame{-10};
std::atomic<int> gEpoch{0}, gQuestId{0}, gForeign{0}, gMaking{0};            // gForeign: barrels that the game made itself; gMaking: right now
DWORD gThread = 0;                               // the game's main thread
int gOwnCall = 0, gOwnSeen = 0, gDepth = 0;      // only used in that thread: the barrel this mod is making, seen by the hook; inside of a hook
DWORD gOuter = TLS_OUT_OF_INDEXES;
u64 gTextFrom = 0, gTextTo = 0, gExeSize = 0;

using CreateFn = u64 (*)(u64, u64, u64, u64, u64, u64, u64, u64);
using ShellFn = u64 (*)(u64, u64, u64, u64, i32, i32, u8);
CreateFn gCreate;
ShellFn gShell;

struct Locked {
    Locked() { AcquireSRWLockExclusive(&gLock); }
    ~Locked() { ReleaseSRWLockExclusive(&gLock); }
};

bool IsBarrel(u64 at) {
    u64 table;
    return at && Read(at, table) && table == Exe() + kBarrelTable;
}

// 1 = it has health, 0 = none left, -1 = not readable
int HasHealth(u64 barrel, float& health) {
    const u64 at = Ptr(barrel + kHealth);
    if (!at || !Read(at + 0x64, health)) return -1;
    return health > 0;
}

Values ReadValues(u64 at) {
    static_assert(kBlockEnd % 4 == 0);
    Values v;
    u8 b[kBlockEnd];
    if (!Read(at, b)) return v;
    auto get = [&](u64 place, auto& to) { std::memcpy(&to, b + place, sizeof to); };
    u64 a, c;
    u32 kind;
    get(kState, v.state);
    get(kPosition, v.pos);
    get(kRotation, v.quat);
    get(kSetA, a);
    get(kSetB, c);
    get(kSetKind, kind);
    get(kFlags, v.flags);
    get(kRemove, v.remove);
    get(kNumber, v.number);
    get(kFloorOf, v.floor);
    get(kKind, v.kind);
    get(kPlaceOf, v.place);
    v.setUp = v.state == kAlive && a && c && (v.flags & 6) == 6 && kind == kMegaBarrel;
    float health;
    if (HasHealth(at, health) >= 0) v.health = health;
    v.ok = true;
    return v;
}

// ---------- what set a barrel off ----------
// A return address in the game's code, right behind a call. direct: the call leads to the function that makes blasts.
bool BehindCall(u64 at, bool& direct) {
    direct = false;
    if (at < gTextFrom + 8 || at >= gTextTo) return false;
    u8 b[8];
    std::memcpy(b, reinterpret_cast<const void*>(at - 8), sizeof b);
    i32 distance;
    std::memcpy(&distance, b + 4, sizeof distance);
    if (b[3] == 0xE8) {
        direct = at + static_cast<u64>(static_cast<i64>(distance)) == Exe() + kShell;
        return true;
    }
    auto in = [](u8 v, u8 from) { return v >= from && v <= from + 7 && v != from + 4; };
    return (b[2] == 0xFF && (b[3] == 0x15 || in(b[3], 0x90))) || (b[1] == 0xFF && b[2] == 0x94 && b[3] == 0x24) ||            // far ones
           (b[4] == 0xFF && b[5] == 0x54 && b[6] == 0x24) || (b[5] == 0xFF && in(b[6], 0x50)) ||                             // near ones
           (b[6] == 0xFF && (in(b[7], 0x10) || (b[7] >= 0xD0 && b[7] <= 0xD7)) && b[7] != 0x15);                             // through a register
}

// How much of the stack the function around this address uses, from the game's own table for that; -1 = not known.
i64 FrameSize(u64 at, bool& ownPointer) {
    DWORD64 base = 0;
    const auto* f = RtlLookupFunctionEntry(at - 1, &base, nullptr);
    if (!f || base != Exe()) return -1;
    auto inside = [](u64 from, u64 size) { return from + size <= gExeSize; };
    u32 begin = f->BeginAddress, info = f->UnwindData;
    for (int hop = 0; info & 1; ++hop) {
        const u32 next = info & ~1u;
        if (hop >= 4 || !inside(next, 12)) return -1;
        std::memcpy(&begin, reinterpret_cast<const void*>(base + next), 4);
        std::memcpy(&info, reinterpret_cast<const void*>(base + next + 8), 4);
    }
    i64 total = 0;
    for (int level = 0; level < 32; ++level) {
        if (!inside(info, 4)) return -1;
        const auto* p = reinterpret_cast<const u8*>(base + info);
        const int version = p[0] & 7, count = p[2], size = ((count + 1) & ~1) * 2;
        const bool more = p[0] >> 3 & 4;
        if ((version != 1 && version != 2) || (level == 0 && at - base - begin < p[1]) || !inside(info + 4, static_cast<u64>(size) + 12)) return -1;
        auto slot = [&](int i) { return static_cast<u32>(p[4 + 2 * i] | p[5 + 2 * i] << 8); };
        for (int i = 0; i < count;) {
            const int what = p[5 + 2 * i] & 15, number = p[5 + 2 * i] >> 4;
            switch (what) {
            case 0: total += 8; i += 1; break;
            case 1:
                if (i + (number ? 2 : 1) >= count) return -1;
                total += number ? static_cast<i64>(slot(i + 1) | slot(i + 2) << 16) : static_cast<i64>(slot(i + 1)) * 8;
                i += number ? 3 : 2;
                break;
            case 2: total += number * 8 + 8; i += 1; break;
            case 3: ownPointer = true; i += 1; break;
            case 4: case 8: i += 2; break;
            case 5: case 9: i += 3; break;
            case 6: if (version != 2) return -1; i += 2; break;
            default: return -1;
            }
        }
        if (!more) return total > 0 && total % 8 == 0 && total <= 0x100000 ? total : -1;
        std::memcpy(&info, p + 4 + size + 8, 4);
        info &= ~1u;
    }
    return -1;
}

// slot = where the return address of the hook lies. Another mod's hook on top of this one puts its own frames between: then the call is looked for
// above it, but not beyond "outer", an earlier blast that is still being made in this thread.
Cause FindCause(const u64* slot, const void* outer) {
    const u64 high = reinterpret_cast<u64>(reinterpret_cast<const NT_TIB*>(NtCurrentTeb())->StackBase);
    const auto* end = reinterpret_cast<const u64*>(std::min(high, reinterpret_cast<u64>(slot) + 0x10000));
    if (outer) end = std::min(end, static_cast<const u64*>(outer));
    bool direct = false;
    for (; slot < end; ++slot) if (BehindCall(*slot, direct) && direct) break;
    if (slot >= end) return Cause::Unknown;
    for (int level = 1; level < kCallers; ++level) {
        bool ownPointer = false;
        const i64 size = FrameSize(*slot, ownPointer);
        if (size < 0 || ownPointer) return Cause::Unknown;
        slot += 1 + size / 8;
        if (reinterpret_cast<u64>(slot) + 8 > high || !BehindCall(*slot, direct)) return Cause::Unknown;
    }
    const u64 at = *slot - Exe();
    return at == kByBarrel ? Cause::Barrel : at == kBySlinger ? Cause::Slinger : at == kByWeapon ? Cause::Weapon : Cause::Other;
}

// ---------- the hooks. They may run in any thread ----------
u64 OnCreate(u64 kind, u64 floor, u64 hunter, u64 a, u64 b, u64 c, u64 d, u64 e) {
    const bool barrel = static_cast<u32>(kind) == kMegaBarrel, mainThread = GetCurrentThreadId() == gThread;
    const i64 frame = gFrame.load();
    int own = 0;
    if (barrel) {
        if (mainThread) std::swap(own, gOwnCall);
        if (!own) {
            gForeign.fetch_add(1);
            gForeignFrame.store(frame);
        }
        gMaking.fetch_add(1);
    }
    if (mainThread) ++gDepth;                    // only that thread may touch it
    const u64 made = gCreate(kind, floor, hunter, a, b, c, d, e);
    if (mainThread) --gDepth;
    if (barrel) gMaking.fetch_sub(1);
    if (!made || !gReady.load()) return made;
    const bool isBarrel = IsBarrel(made);
    if (barrel || isBarrel) {
        if (own) gOwnSeen = own;
        const Locked lock;
        gCreated.Push({made, hunter, frame, Now(), own, isBarrel});
    }
    return made;
}

// the blast of a Mega Barrel Bomb has two parts, made in one go: "..._00" and "..._01"
void LookAtBlast(u64 file, u64 barrel, i64 frame, const u64* slot, const void* outer) {
    char path[81] = "";
    if (!IsBarrel(barrel) || !Read(file + 0xC, path, sizeof path - 1)) return;
    const std::size_t n = std::strlen(path);
    if (n < 12) return;
    const bool second = !_stricmp(path + n - 12, "gm017_001_01");
    if (!second && _stricmp(path + n - 12, "gm017_001_00") != 0) return;
    if (second) {
        Owned o{barrel, 0, frame};
        const u64 first = Ptr(barrel + kBlastOf);
        if (!first || !Read(first + kBlastOwner, o.owner)) return;
        const Locked lock;
        gOwned.Push(o);
        return;
    }
    Blown e{barrel, frame, Now(), GetCurrentThreadId() == gThread, gEpoch.load(), gQuestId.load(), Cause::Unknown, {}};
    bool wanted = false;
    {
        const Locked lock;
        for (int i = 0; i < gKnownCount; ++i) wanted |= gKnown[i].at == barrel && (gKnown[i].member || gWatchRoots.load());
    }
    if (wanted) e.cause = FindCause(slot, outer);
    e.v = ReadValues(barrel);
    const Locked lock;
    gBlown.Push(e);
}

u64 OnShell(u64 file, u64 parent, u64 owner, u64 how, i32 a, i32 b, u8 c) {
    const auto* slot = static_cast<const u64*>(_AddressOfReturnAddress());
    const bool mainThread = GetCurrentThreadId() == gThread;
    const i64 frame = gFrame.load();
    void* const outer = TlsGetValue(gOuter);
    TlsSetValue(gOuter, const_cast<u64*>(slot));
    if (mainThread) ++gDepth;                    // only that thread may touch it
    const u64 made = gShell(file, parent, owner, how, a, b, c);
    if (mainThread) --gDepth;
    TlsSetValue(gOuter, outer);
    if (parent && gReady.load()) LookAtBlast(file, parent, frame, slot, outer);
    return made;
}

// ---------- the barrels that are known ----------
enum class Is { Standing, Blown, Old };          // Old: from another area or quest; perhaps it is still there

struct Flight {
    bool planned = false, flying = false, stopped = false, arrived = false;
    Leg leg;
    int run = 0, rotations = 0;                  // rotations: how many were written
    i64 startFrame = -1, startTs = 0, lastFrame = -1, lastTs = 0, arriveFrame = -1;
    Vec followed;                                // how far the spot has moved since the start
    bool spins = false, driven = false;          // driven: the game turns it itself, so its rotation is left alone
    double yaw = 0;
    Quat lastQuat;
    bool Out() const { return planned && !stopped; }
};
struct Barrel {
    Key key;
    int own = 0, number = 0, forMe = -1, run = 0;
    Is is = Is::Standing;
    i64 createTs = 0, writtenTs = std::numeric_limits<i64>::max();
    Vec start;
    bool checked = false, setUp = false, setUpAtBlast = false, early = false;        // early: it blew before the game had set it up
    bool removing = false;                       // the game takes it away, or "Clear" has told it to
    bool seen = false, seenOk = false;           // its flags were read before
    u32 remove = 0, pending = 0;
    Flight f;
};

Barrel gPool[kMostKnown + 1];
Barrel* gList[kMostKnown + 1];                   // in the order in which they came
int gCount = 0;
bool gPoolUsed[kMostKnown + 1];

constinit Chain gChain;
constinit Judge gJudge;

i64 gTickFrame = 0;                              // number of this frame
u64 gHunter = 0;
Vec gHunterAt;
bool gHunterSeen = false;
double gFps = 0;
int gOwnCount = 0, gGameCount = 0;               // numbers given to barrels in this game start
bool gFlightsOff = false, gSurprised = false;
Text<200> gFlightProblem;                        // a flying barrel is gone: the chain is switched off at the next safe place

bool gInQuest = false, gInField = false, gGoalTold = false, gQuestGood = false, gHold = false, gStateKnown = false;
const char* gAreaProblem = nullptr;
const char* gListProblem = nullptr;
i64 gEnteredTs = 0, gStateTs = 0, gReadyFrames = 0, gReadyTs = 0, gFieldNext = 0, gWindDownTs = 0, gLastCreateFrame = -1, gLastCreateTs = 0;
i32 gQuestState = 0;
bool gFieldWaits = false, gClearAsked = false, gOffAtStart = false;
i64 gClearTs = 0, gSwitchedUntil = 0, gStopTs = 0;
Text<200> gStopText, gLine;
QuestWatch gQuest;
int gCreatedInQuest = 0, gChainsInQuest = 0;
bool gNumbersAnew = true;                        // the game's list of placed barrels is looked at from the beginning again

void Unlist(int i) {
    gPoolUsed[gList[i] - gPool] = false;
    --gCount;
    for (; i < gCount; ++i) gList[i] = gList[i + 1];
}
Barrel* FindBarrel(u64 at) {
    for (int i = gCount - 1; i >= 0; --i) if (gList[i]->key.at == at) return gList[i];
    return nullptr;
}
Barrel* FindBarrel(const Key& k) {
    Barrel* b = FindBarrel(k.at);
    return b && b->key == k ? b : nullptr;
}
int LeftOver() {                                 // between two chains: barrels of this mod that still stand
    int n = 0;
    for (int i = 0; i < gCount; ++i) n += gList[i]->own && gList[i]->is != Is::Blown && !gList[i]->removing;
    return n;
}
void Know(u64 at, bool member) {
    const Locked lock;
    for (int i = 0; i < gKnownCount; ++i) if (gKnown[i].at == at) {
        gKnown[i].member |= member;
        return;
    }
    if (gKnownCount <= kMostKnown) gKnown[gKnownCount++] = {at, member};
}
void Forget(u64 at) {
    const Locked lock;
    for (int i = 0; i < gKnownCount; ++i) if (gKnown[i].at == at) {
        gKnown[i] = gKnown[--gKnownCount];
        return;
    }
}
void ForgetMembers() {
    const Locked lock;
    for (int i = 0; i < gKnownCount; ++i) gKnown[i].member = false;
}
Barrel* Add(const Key& key) {                    // the caller has looked whether there is room
    for (int i = 0; i <= kMostKnown; ++i) if (!gPoolUsed[i]) {
        gPoolUsed[i] = true;
        gPool[i] = Barrel{};
        gPool[i].key = key;
        gList[gCount++] = &gPool[i];
        Know(key.at, false);
        return &gPool[i];
    }
    return nullptr;
}

void ShowRoots() { gWatchRoots.store(gChain.CanAct() && !gChain.Active()); }
void OffForStart(const char* why) { gChain.Off(OffFor::Start, why); }

// ---------- flights ----------
const char* FlightHold() {                       // why nothing may be written now. Switching the chain off lets the last ones land
    return gFlightsOff ? "flights are off" : gChain.off != OffFor::None ? "the chain is off" : nullptr;
}

void StopFlight(Barrel& b) {
    if (!b.f.Out()) return;
    b.f.flying = false;
    b.f.stopped = true;
    gChain.Flew(b.key, Phase::Stopped, Now());
}
void StopFlights() {
    for (int i = 0; i < gCount; ++i) StopFlight(*gList[i]);
}

bool Same(const Quat& a, const Quat& b) { return !std::memcmp(&a, &b, sizeof a); }

// null = written, or the game turns the barrel itself (driven)
const char* WriteRotation(Barrel& b, const Quat& q) {
    Quat now;
    if (!Write(b.key.at + kRotation, q)) return "its rotation could not be written";
    if (!Read(b.key.at + kRotation, now)) return "its rotation could not be read back";
    if (Same(now, q)) {
        b.f.lastQuat = q;
        ++b.f.rotations;
        return nullptr;
    }
    b.f.driven = true;
    return IsRotation(now) ? nullptr : "its rotation is another one than was written";
}

// true: it is still exactly the barrel that is flying, seen by reading only
bool Verified(const Barrel& b) {
    u32 state;
    float health;
    return b.is == Is::Standing && IsBarrel(b.key.at) && Read(b.key.at + kState, state) && state == kAlive && HasHealth(b.key.at, health) == 1;
}

void Surprise(const Barrel* b, const char* why) {
    Text<200> text;
    if (b) text.Set("flight surprise: own %d: %s", b->own, why);
    else text.Set("flight surprise: %s", why);
    gFlightsOff = true;
    StopFlights();
    OffForStart(text.s);
}
bool ApplyFlightProblem() {
    if (gFlightProblem.Empty()) return false;
    const Text<200> why = gFlightProblem;
    gFlightProblem.Clear();
    Surprise(nullptr, why.s);
    return true;
}
double Progress(const Flight& f, i64 now) {
    const double s = Ms(now - f.startTs) / 1000.0;
    return !(f.leg.seconds > 0) || !(s > 0) ? 0 : std::min(1.0, s / f.leg.seconds);
}

// One frame of one flight. null = fine, else a surprise.
const char* FlightStep(Barrel& b, i64 now) {
    Flight& f = b.f;
    const u64 at = b.key.at;
    // never jump: after a frame that was left out, or a long one, it stays where it is
    const bool gap = gTickFrame != f.lastFrame + 1 || !(Ms(now - f.lastTs) <= 100) || !(Ms(now - f.startTs) <= f.leg.seconds * 1000 + 100);
    if (gap || b.is != Is::Standing) {
        StopFlight(b);
        return nullptr;
    }
    u32 state;
    float health;
    Vec held;
    if (!IsBarrel(at)) return "it is not a barrel any more";
    if (!Read(at + kState, state) || state != kAlive) return "its state is not the expected one";
    if (HasHealth(at, health) != 1) {            // it is blowing up right now, in another thread
        StopFlight(b);
        return nullptr;
    }
    if (!Read(at + kPosition, held)) return "its place is not readable";
    const double s = Progress(f, now);
    if (f.leg.circles && gChain.Follows(f.run) && Finite(gChain.spot) && Finite(f.leg.spot))
        f.followed = {gChain.spot.x - f.leg.spot.x, 0, gChain.spot.z - f.leg.spot.z};
    const Vec to = FlightPoint(f.leg, s, f.followed);
    if (!Usable(to)) return "the next place is not finite";
    const bool last = s >= 1;
    Quat turn;
    bool turns = f.spins && !f.driven;
    if (turns) {
        Quat now4;
        if (!Read(at + kRotation, now4)) return "its rotation is not readable";
        if (!f.rotations && !Same(now4, f.lastQuat) && IsRotation(now4)) {   // the game set it up a moment later
            f.lastQuat = now4;
            f.yaw = YawOf(now4);
        }
        if (!Same(now4, f.lastQuat)) {
            f.driven = true;
            turns = false;
        } else {
            turn = last ? Upright(f.yaw) : Tumble(f.leg, s, f.yaw, f.followed);
            if (!IsRotation(turn)) return "the next rotation is no rotation";
        }
    }
    if (!Write(at + kPosition, to)) return "its place could not be written";
    if (!Read(at + kPosition, held) || std::memcmp(&held, &to, sizeof to) != 0) return "its place is another one than was written";
    if (turns) if (const char* why = WriteRotation(b, turn)) return why;
    f.lastFrame = gTickFrame;
    f.lastTs = now;
    if (!last) return nullptr;
    f.flying = false;
    f.stopped = f.arrived = true;
    f.arriveFrame = gTickFrame;
    gChain.Flew(b.key, Phase::Arrived, now);
    return nullptr;
}

void StepFlights(i64 now) {
    if (ApplyFlightProblem()) return;
    if (FlightHold()) {
        for (int i = 0; i < gCount; ++i) if (gList[i]->f.flying) return StopFlights();
        return;
    }
    for (int i = 0; i < gCount; ++i) {
        Barrel& b = *gList[i];
        if (!b.f.flying || gTickFrame <= b.f.startFrame) continue;
        if (const char* why = FlightStep(b, now)) return Surprise(&b, why);
    }
}

void StartFlight(Barrel& b, const Values& v, i64 now) {
    Flight& f = b.f;
    if (!f.Out() || f.flying) return;
    if (FlightHold()) return StopFlight(b);
    f.startFrame = f.lastFrame = gTickFrame;
    f.startTs = f.lastTs = now;
    f.flying = true;
    f.lastQuat = v.quat;
    f.yaw = YawOf(v.quat);
    f.spins = IsRotation(v.quat);
    gChain.Flew(b.key, Phase::Flying, now);
}

// A barrel that stands is thrown again. Nothing is written here: its new flight starts where it stands.
const char* RethrowProblem(const Rethrow& r, Barrel*& b, Vec& at, Quat& turn) {
    b = FindBarrel(r.key);
    if (!b || !b->own || b->run != r.run || b->removing || b->is != Is::Standing) return "it does not stand any more";
    if (!b->f.arrived || gTickFrame <= b->f.arriveFrame) return "its flight did not end by arriving";
    if (!Verified(*b)) return "it is not as expected";
    if (!Read(b->key.at + kPosition, at) || !Usable(at) || !Read(b->key.at + kRotation, turn)) return "its place is not readable";
    return nullptr;
}
void StepRethrow(i64 now) {
    Rethrow r;
    if (!gChain.AskRethrow(Now(), r)) return;
    if (FlightHold() || !gFlightProblem.Empty() || gDepth) return gChain.NotRethrown(r, true);
    Barrel* b;
    Vec at;
    Quat turn;
    Leg leg;
    const double seconds = std::clamp(Ms(r.arrivesTs - now) / 1000.0, kRethrowShortest, kRethrowLongest);
    const char* why = RethrowProblem(r, b, at, turn);
    if (!why) why = PlanRethrow(at, r.spot, r.aim, seconds, r.arrives, leg);
    if (why) return gChain.NotRethrown(r, false);
    Flight f;
    f.planned = f.flying = true;
    f.leg = leg;
    f.run = r.run;
    f.startFrame = f.lastFrame = gTickFrame;
    f.startTs = f.lastTs = now;
    f.lastQuat = turn;
    f.yaw = YawOf(turn);
    f.driven = b->f.driven;
    f.spins = !f.driven && IsRotation(turn);
    b->f = f;
    gChain.Rethrown(r, leg.target);
}

// ---------- barrels come and go ----------
void Release(Barrel* b) {                        // its address is not that barrel any more
    if (FindBarrel(b->key.at) == b) Forget(b->key.at);
    const bool flew = b->f.flying;
    Text<200> why;
    if (flew) why.Set("own %d was freed while it flew", b->own);
    else if (!b->removing && b->own && b->is == Is::Standing && !gSurprised && !gFlightsOff)
        why.Set("standing own %d was freed without a blast", b->own);
    for (int i = 0; i < gCount; ++i) if (gList[i] == b) {
        Unlist(i);
        break;
    }
    if (!why.Empty()) {                          // the chain itself is switched off a little later, at a safe place
        gSurprised |= !flew;
        gFlightsOff = true;
        if (gFlightProblem.Empty()) gFlightProblem.Set("%s", why.s);
        StopFlight(*b);
        StopFlights();
    }
    gChain.Gone(b->key);
}

void ListIncomplete(const char* why) {
    if (gListProblem) return;
    gListProblem = why;
    gChain.Off(OffFor::Quest, why);
}

void ReadCreated() {
    static constinit Queue<Created> got;
    {
        const Locked lock;
        got = gCreated;
        gCreated.count = 0;
        gCreated.lost = false;
    }
    if (got.lost) ListIncomplete("more barrels were made at once than can be followed");
    for (int i = 0; i < got.count; ++i) {
        const Created& c = got.item[i];
        if (Barrel* old = FindBarrel(c.at)) {
            if (old->key.made == c.frame && c.own && old->own == c.own) continue;    // made by Create(), known already
            Release(old);
        }
        if (!c.isBarrel) continue;
        if (gCount >= kMostKnown) {
            ListIncomplete("too many barrels");
            continue;
        }
        Barrel* b = Add({c.at, c.frame});
        b->own = c.own;
        b->createTs = c.ts;
        b->forMe = !gHunter ? -1 : c.hunter == gHunter;
        b->is = gAreaProblem || gHold ? Is::Old : Is::Standing;
        if (!c.own) b->number = ++gGameCount;
        if (!c.own) Detail("BARREL %d placed%s", b->number, b->forMe == 1 ? " by you" : b->forMe ? "" : " by somebody else");
    }
}

// one frame after it was made: has the game set it up?
void CheckOwn(i64 now) {
    for (int i = 0; i < gCount; ++i) {
        Barrel& b = *gList[i];
        if (!b.own || b.checked || gTickFrame < b.key.made + 1) continue;
        b.checked = true;
        if (b.is == Is::Old) continue;
        Text<200> why;
        if (b.is == Is::Blown) {
            b.setUp = b.setUpAtBlast;
            if (b.setUp) continue;
            why.Set("own %d blew before the game had set it up", b.own);
            gChain.Off(b.early ? OffFor::Quest : OffFor::Start, why.s);
            continue;
        }
        if (!IsBarrel(b.key.at)) continue;       // freed; StepList() sees it
        const Values v = ReadValues(b.key.at);
        b.setUp = v.ok && v.setUp && v.health > 0;
        if (!b.setUp) {
            why.Set("own %d was not set up by the game (state %u, flags 0x%X, health %.1f)", b.own, v.state, v.flags,
                    static_cast<double>(v.health));
            OffForStart(why.s);
        } else if ((v.remove & kRemoveBit) && !(b.seen && b.seenOk && (b.remove & kRemoveBit))) {        // no ground at its start
            b.removing = true;
            StopFlight(b);
            gChain.RemovedAtStart(b.key);
        } else {
            StartFlight(b, v, now);
        }
    }
}

void StepList() {
    for (int i = 0; i < gCount;) {
        Barrel* b = gList[i];
        if (IsBarrel(b->key.at)) ++i;
        else Release(b);
    }
}

// ---------- the area, the hunter and the quest ----------
const char* AreaProblem() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    u8 b;
    u64 jump;
    i32 stage, before, count;
    if (!area || !Read(area + addr::Area::kStageBefore, before) || !Read(area + addr::Area::kStage, stage)) return "area unreadable";
    if (!Read(area + addr::Area::kChangePending, b) || b) return "stage change requested";
    if (!Read(area + addr::Area::kRebuild, b) || b) return "areas rebuilding";
    if (!Read(area + addr::Area::kToTitle, b) || b) return "returning to title";
    if (!Read(area + addr::Area::kJump, jump) || jump) return "area jump pending";
    if (before != stage) return "stage just changed";
    if (!Read(area + addr::Area::kAreaCount, count) || count < 1) return "no area";
    const u64 last = Ptr(area + addr::Area::kAreas + static_cast<unsigned>(std::min(count, 8) - 1) * 8ull);
    if (!last || !Read(last + addr::Area::kAreaLoaded, b)) return "area loading (no last area)";
    return b ? nullptr : "area loading (not ready)";
}

// everything stops, and what was known about barrels is void
void NewEpoch(const char* why, bool clear, i64 now) {
    gWindDownTs = 0;
    StopFlights();
    gChain.DropAll(why);
    gJudge.Reset();
    gEpoch.fetch_add(1);
    gHold = true;
    gReadyFrames = 0;
    gReadyTs = now;
    if (clear) {
        for (bool& u : gPoolUsed) u = false;
        gCount = 0;
        const Locked lock;
        gKnownCount = 0;
    }
    for (int i = 0; i < gCount; ++i) gList[i]->is = Is::Old;
    ForgetMembers();
    ShowRoots();
    gNumbersAnew = true;
    Detail("EPOCH %d: %s%s", gEpoch.load(), why, clear ? "" : ", known barrels are not trusted any more");
}

void BeginQuest(const char* why, int id, i64 now) {
    NewEpoch(why, true, now);
    gInQuest = true;
    gGoalTold = gStateKnown = gQuestGood = false;
    gQuestId.store(id);
    gEnteredTs = now;
    gListProblem = nullptr;
    gCreatedInQuest = gChainsInQuest = 0;
    gChain.NewQuest();
    gJudge.NewQuest();
}
void EndQuest(const char* why, i64 now) {
    if (gInQuest) Detail("QUEST over: %d chains with %d barrels in it", gChainsInQuest, gCreatedInQuest);
    gFieldWaits = true;                          // the Guiding Lands count again after the next change of the area
    NewEpoch(why, true, now);
    gInQuest = gInField = gQuestGood = false;
}

int FlightsOut() {
    int n = 0;
    for (int i = 0; i < gCount; ++i) n += gList[i]->f.Out();
    return n;
}

// The goal is reached: no more barrels, but the ones in the air still land.
void BeginWindDown(const char* why, i64 now) {
    Text<200> text;
    text.Set("%s: no new launches, the flights already out finish", why);
    gChain.End(false, text.s, "the target is done: the barrels out land, no new ones");
    if (FlightsOut()) gWindDownTs = now;
    else NewEpoch(why, false, now);
}
void StepWindDown(i64 now) {
    if (!gWindDownTs) return;
    if (!FlightsOut() || Ms(now - gWindDownTs) > 2000) NewEpoch("the last barrels of the quest have landed", false, now);
}

// In a quest with a session, also when nobody else has come. The same as the game's own test (exe+0x1B02720).
bool OnlineQuest() {
    const u64 net = Singleton(addr::kSMhNetworkPtr);
    for (const u64 place : {0x258, 0x260}) {
        const u64 session = net ? Ptr(net + place) : 0, data = session ? Ptr(session + 0x10) : 0;
        u8 open;
        if (!data || !Read(data + 0xBFF0, open) || !(open & 1)) return false;
    }
    return true;
}

// SharpPluginLoader tells its mods about a reached goal and a failure only online. Alone, StepQuestState() sees both in the quest's state.
void StepQuest(i64 now) {
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        const char* name = e == QuestEvent::Entered ? "enter" : e == QuestEvent::Left ? "leave" : e == QuestEvent::Cancelled ? "cancel" :
                           e == QuestEvent::Abandoned ? "abandon" : e == QuestEvent::Returned ? "return" : e == QuestEvent::Failed ? "fail" :
                           e == QuestEvent::GoalReached ? "complete" : nullptr;
        if (!name) continue;
        Text<200> why;
        why.Set("quest %s %d", name, gQuest.id);
        if (e == QuestEvent::Entered) {
            gInField = false;
            BeginQuest(why.s, gQuest.id, now);
        } else if (e == QuestEvent::GoalReached) {
            if (!OnlineQuest()) continue;
            gGoalTold = true;
            if (gQuestGood) BeginWindDown(why.s, now);
            else NewEpoch(why.s, false, now);
        } else if (e != QuestEvent::Failed || OnlineQuest()) {
            EndQuest(why.s, now);
        }
    }
}

void StepArea(i64 now) {
    const char* problem = AreaProblem();
    const bool began = problem && !gAreaProblem;
    gAreaProblem = problem;
    if (began) {
        Text<200> why;
        why.Set("area busy (%s)", problem);
        NewEpoch(why.s, false, now);
    }
    if (problem) {
        gReadyFrames = 0;
        gReadyTs = now;
        return;
    }
    ++gReadyFrames;
    if (gHold && gReadyFrames >= 60 && Ms(now - gReadyTs) >= 500) gHold = false;
}

// The Guiding Lands are no quest for the game, but here they count as one with the number 0.
void StepField(i64 now) {
    if (gAreaProblem) {
        gFieldWaits = false;
        return;
    }
    if ((gInQuest && !gInField) || (!gInField && gTickFrame < gFieldNext)) return;
    gFieldNext = gTickFrame + 30;
    const bool there = Stage() == kGuidingLands;
    if (there && !gInField && !gFieldWaits) {
        BeginQuest("field enter (Guiding Lands)", 0, now);
        gInField = true;
    } else if (!there && gInField) {
        EndQuest("field leave (Guiding Lands)", now);
    }
}

void StepHunter(i64 now) {
    const u64 hunter = MainPlayer();
    if (hunter != gHunter) {
        gHunter = hunter;
        const bool left = !hunter && gInQuest;
        NewEpoch("the player changed", left, now);
        if (left) {
            gInQuest = gInField = gQuestGood = false;
            gFieldWaits = true;
        }
    }
    gHunterSeen = hunter && !gAreaProblem && Read(hunter + addr::Unit::kPosition, gHunterAt) && Finite(gHunterAt);
}

constexpr double kQuestWait = 5000, kStateWait = 3000;                       // after the start of a quest; after its state changed

void StepQuestState(i64 now) {
    if (!gInQuest) {
        gQuestGood = false;
        return;
    }
    if (gInField) {
        gQuestGood = Ms(now - gEnteredTs) >= kQuestWait;
        return;
    }
    const u64 quest = Singleton(addr::kSQuestPtr);
    i32 state;
    if (!quest || !Read(quest + addr::Quest::kState, state) || state < 0 || state > 0x10) {
        if (gQuestGood || gWindDownTs) NewEpoch("quest state not readable", false, now);
        gQuestGood = false;
        return;
    }
    if (!gStateKnown || state != gQuestState) {
        const bool was = gQuestGood;
        gStateKnown = true;
        gQuestState = state;
        gStateTs = now;
        Text<200> why;
        why.Set("quest state left 0x2 (now 0x%X)", static_cast<unsigned>(state));
        if (was && state == addr::Quest::GoalReached) {
            gQuestGood = false;
            why.Set("quest state left 0x2 (now 0x3: the target is done)");
            if (!gWindDownTs && !gGoalTold) BeginWindDown(why.s, now);
        } else if ((was && state != addr::Quest::Running) || gWindDownTs) {
            gQuestGood = false;
            NewEpoch(why.s, false, now);
        }
    }
    gQuestGood = state == addr::Quest::Running && Ms(now - gEnteredTs) >= kQuestWait && Ms(now - gStateTs) >= kStateWait;
}

const char* QuestProblem() {                     // null = a chain may run
    return !gInQuest ? "not in a quest" : gGoalTold ? "the quest was completed" : gAreaProblem ? "area busy" :
           gHold ? "waiting for the area" : gListProblem ? gListProblem : !gQuestGood ? "the quest has just begun or is over" : nullptr;
}

// ---------- the monsters ----------
struct { int count = 0; Monster list[kMostMonsters]; } gMonsters;
struct Seen { u64 at = 0; Vec pos; i64 ts = 0; };
Table<Seen, kMostMonsters + 64> gFollowed;       // where the monsters were that the spot may follow

void ReadMonster(Monster& m) {
    m.read = true;
    m.placeRead = Read(m.at + addr::Unit::kPosition, m.pos);
    m.placeGood = m.placeRead && Finite(m.pos);
    m.type = MonsterType(m.at);
    float health[2];
    const u64 at = Ptr(m.at + addr::Monster::kHealth);
    if (!at || !Read(at + 0x60, health)) return;
    m.most = health[0];
    m.health = health[1];
    m.healthGood = Finite(m.most) && Finite(m.health);
}
void ReadMonsters(bool all) {
    u64 at[kMostMonsters];
    gMonsters.count = Monsters(at, kMostMonsters);
    for (int i = 0; i < gMonsters.count; ++i) {
        gMonsters.list[i] = Monster{};
        gMonsters.list[i].at = at[i];
        if (all || gJudge.Watches(at[i])) ReadMonster(gMonsters.list[i]);
    }
}

// the large monsters that a chain may follow, for a barrel that blew in the air
int MonsterFeet(Vec* to) {
    ReadMonsters(true);
    const Stacked stacked = FindStacked(gMonsters.list, gMonsters.count);
    int n = 0;
    for (int i = 0; i < gMonsters.count; ++i) if (!stacked.is[i] && CanFollow(gMonsters.list[i])) to[n++] = gMonsters.list[i].pos;
    return n;
}

void StepJudge(i64 now) {
    if (!gJudge.Needed(now)) return gJudge.Idle(now);
    if (gAreaProblem) {
        gFollowed.Clear();
        gJudge.Step(nullptr, 0, now);
    } else {
        ReadMonsters(gJudge.AllNeeded());
        const Stacked stacked = FindStacked(gMonsters.list, gMonsters.count);
        for (int i = 0; i < gMonsters.count; ++i) {
            const Monster& m = gMonsters.list[i];
            if (!m.read) continue;
            if (!stacked.is[i] && CanFollow(m)) gFollowed.Put({m.at, m.pos, now});
            else gFollowed.Remove(m.at);
        }
        if (gFollowed.count > 64) gFollowed.Clear();
        gJudge.Step(gMonsters.list, gMonsters.count, now);
    }
    if (!gJudge.overflow) return;
    gChain.Off(OffFor::Quest, gJudge.overflow);
    gJudge.Reset();
}

void StepFollow(i64 now) {
    if (!gChain.Active()) return;
    Vec at[kMostMonsters + 64];
    int n = 0;
    for (int i = 0; i < gFollowed.end; ++i)
        if (gFollowed.used[i] && Ms(now - gFollowed.item[i].ts) <= kHomingFresh) at[n++] = gFollowed.item[i].pos;
    gChain.FollowMonster(now, at, n);
}

// ---------- blasts ----------
// SlingerMegaBarrel leaves a note about every fuse that it lights. Only with it a blast counts as one of a barrel shot with the slinger.
bool WasShot(const Barrel& b, i64 blastTs, int& end) {
    auto* fuses = static_cast<links::Fuses*>(Find(links::kFuses));
    if (!fuses) return false;
    bool found = false;
    AcquireSRWLockShared(&fuses->lock);
    const u32 written = fuses->written, count = std::min<u32>(written, links::Fuses::kMost);
    for (u32 i = 1; i <= count && !found; ++i) {
        const auto& n = fuses->note[(written - i) % links::Fuses::kMost];
        if (n.barrel != b.key.at || n.lit <= b.createTs || n.lit > blastTs || Ms(blastTs - n.lit) > kFuse) continue;
        end = n.end == links::RanOut || n.end == links::HitNoMonster ? n.end : links::HitSomething;
        found = true;
    }
    ReleaseSRWLockShared(&fuses->lock);
    return found;
}

const char* InTheAir(const Barrel& b) {          // why an own barrel is not on the ground; null = it is
    if (b.removing) return "own barrel, the game is removing it";
    return b.f.arrived ? nullptr : "own barrel, not on the ground";
}

Blast MakeBlast(const Blown& e, const Barrel* b, const Queue<Owned>& owners) {
    Blast r;
    r.key = b ? b->key : Key{e.at, -1};
    r.tracked = b;
    r.frame = e.frame;
    r.ts = e.ts;
    r.mainThread = e.mainThread;
    r.epoch = e.epoch;
    r.quest = e.quest;
    r.cause = e.cause;
    for (int i = owners.count - 1; i >= 0; --i) if (owners.item[i].at == e.at && owners.item[i].frame == e.frame) {
        r.owner = owners.item[i].owner && owners.item[i].owner == gHunter ? Owner::Own : Owner::Other;
        break;
    }
    const Values& v = e.v;
    r.readable = v.ok && Finite(v.health);
    r.setUp = v.ok && v.setUp;
    r.pos = v.pos;
    r.quat = v.quat;
    r.number4 = v.number;
    r.floor = v.floor;
    r.place = v.place;
    r.kind = v.kind;
    r.flags = v.flags;
    r.state = v.state;
    r.health = v.health;
    if (!b) return r;
    r.own = b->own;
    r.number = b->number;
    r.forMe = b->forMe;
    if (b->own) r.inTheAir = InTheAir(*b);
    else r.shot = WasShot(*b, e.ts, r.shotEnd);
    return r;
}

// It blew in the very frame in which it was made, after everything was written and before the game set it up: that can happen in the middle of
// another blast. Then the chain is only switched off for this quest.
bool IsEarly(const Barrel& b, const Blast& e) {
    return e.frame == b.key.made && !e.setUp && e.readable && e.mainThread && e.ts > b.writtenTs && e.owner == Owner::Own && e.floor <= kMostFloor &&
           (e.cause == Cause::Barrel || e.cause == Cause::Slinger || e.cause == Cause::Weapon) && !ValueProblem(e) && Distance(e.pos, b.start) <= 5;
}

const char* CauseName(Cause c) {
    return c == Cause::Barrel ? "another barrel" : c == Cause::Slinger ? "the slinger" : c == Cause::Weapon ? "a weapon" :
           c == Cause::Other ? "something else" : "unknown";
}

void StepBlasts() {
    static constinit Queue<Blown> got;
    static constinit Queue<Owned> owners;
    static constinit Blast roots[kQueue];
    {
        const Locked lock;
        if (!gBlown.count && !gBlown.lost && !gOwned.count) return;
        got = gBlown;
        owners = gOwned;
        gBlown.count = gOwned.count = 0;
        gBlown.lost = gOwned.lost = false;
    }
    if (got.lost || owners.lost) Detail("more blasts at once than can be read: some were left out");
    int count = 0, order[kQueue];
    for (int i = 0; i < got.count; ++i) {        // the oldest first
        int to = i;
        for (; to > 0 && got.item[order[to - 1]].frame > got.item[i].frame; --to) order[to] = order[to - 1];
        order[to] = i;
    }
    for (int i = 0; i < got.count; ++i) {
        const Blown& e = got.item[order[i]];
        Barrel* b = FindBarrel(e.at);
        const Blast r = MakeBlast(e, b, owners);
        if (b) {
            b->is = Is::Blown;
            b->setUpAtBlast = r.setUp;
            b->early = b->own && IsEarly(*b, r);
            if (b->f.Out()) {
                b->f.flying = false;
                b->f.stopped = true;
            }
        }
        if (gChain.Knows(r.key)) {
            if (gChain.Blew(r)) gJudge.Open(gChain.run, gChain.lastBlastNumber + 1, r.ts, r.frame, gChain.spot);
            gChain.EndIfOver();
        } else if (gChain.on) {
            roots[count++] = r;
        }
    }
    ApplyFlightProblem();
    if (!count) return ShowRoots();
    if (gAreaProblem) {
        gChain.Refused(nullptr, "the area is changing");
        return ShowRoots();
    }
    RootContext c;
    c.questProblem = QuestProblem();
    c.epoch = gEpoch.load();
    c.quest = gQuestId.load();
    c.frame = gTickFrame;
    c.now = Now();
    c.hunter = gHunterSeen ? &gHunterAt : nullptr;
    c.windDown = gWindDownTs != 0;
    static constinit Vec feet[kMostMonsters];
    bool shot = false;
    for (int i = 0; i < count; ++i) shot |= roots[i].shot;
    if (shot && !c.questProblem && !gChain.Active()) c.monsterCount = MonsterFeet(feet);
    c.monsters = feet;
    if (const Blast* r = gChain.ChooseRoot(roots, count, c)) {
        ++gChainsInQuest;
        Detail("CHAIN %d starts: %s %d set off by %s%s, at %.0f %.0f %.0f, place %u in the room, %d left over", gChain.run,
               r->own ? "own" : "barrel", r->own ? r->own : r->number, r->shot ? "its slinger shot" : CauseName(r->cause),
               r->own ? " (left over from an earlier one)" : "",
               static_cast<double>(r->pos.x), static_cast<double>(r->pos.y), static_cast<double>(r->pos.z), r->place, LeftOver());
        gJudge.Begin(gChain.run, r->place != 0);
        gJudge.Open(gChain.run, 1, r->ts, r->frame, r->pos);
        ForgetMembers();
        Know(r->key.at, true);
        if (Barrel* b = FindBarrel(r->key)) b->run = gChain.run;
    }
    ShowRoots();
}

void RunOver(bool dropped) {
    const Chain& c = gChain;
    const Judge::Counts n = gJudge.Count(c.run);
    Detail("CHAIN %d over after %.1f s: %d barrels, %d blown (%d in flight, %d after landing), %d left standing, %d removed at their start "
           "(%d replaced), %d gone", c.run, Ms(c.lastMemberTs - c.rootTs) / 1000, c.made, c.blown, c.inFlight, c.onArrival, c.standing, c.removed,
           c.replaced, c.gone);
    Detail("CHAIN %d: hits %d, misses %d, not seen %d, open %d, most misses in a row %.4g of %d; thrown again %d (%d blew); others in the fire %d; "
           "set off at their start %d; the spot moved %.0f, at most %.0f away; at most %d barrels at once; no more because: %s", c.run, n.hits,
           n.misses, n.unseen, n.waiting, n.longest, kMissStop, c.rethrown, c.rethrownBlown, c.leftOverBlasts + c.placedBlasts, c.strays,
           static_cast<double>(c.moved), static_cast<double>(c.farthest), c.mostLive, c.stopWhy.s);
    if (!dropped) gJudge.End(c.run, c.lastMemberTs);
    ForgetMembers();
    gStopText.Set("run %d stopped: %s, wait %.0f ms", c.run, c.endSaid.s, kFirstWait);
    gStopTs = Now();
}

// ---------- the next barrel ----------
struct Counts {
    int ownBlown = 0, ownStanding = 0, others = 0, old = 0;
    int All() const { return ownBlown + ownStanding + others + old; }
};
Counts CountKnown() {
    Counts c;
    for (int i = 0; i < gCount; ++i) {
        const Barrel& b = *gList[i];
        ++(b.is == Is::Old ? c.old : !b.own ? c.others : b.is == Is::Blown ? c.ownBlown : c.ownStanding);
    }
    return c;
}

const char* RootProblem(const Key& k) {
    if (!FindBarrel(k)) return "the parent is no longer tracked under the same key";
    return IsBarrel(k.at) ? nullptr : "the parent's vtable is no longer uGm017";
}

// The same for the line on the screen, in the words of the SharpPluginLoader version: what is there now.
const char* RootLine(const Key& k) {
    static Text<80> text;
    const char* const why = RootProblem(k);
    u64 table;
    if (!why) return nullptr;
    if (!Read(k.at, table) || table == Exe() + kBarrelTable) text.Set("not usable: %s", why);
    else if (table >= Exe() && table < Exe() + gExeSize) text.Set("now +0x%llX", static_cast<unsigned long long>(table - Exe()));
    else text.Set("now 0x%llX", static_cast<unsigned long long>(table));
    return text.s;
}

Situation Look(i64 now) {
    Situation x;
    x.frame = gTickFrame;
    x.now = now;
    x.questProblem = QuestProblem();
    x.epoch = gEpoch.load();
    x.quest = gQuestId.load();
    x.missStop = gJudge.TooManyMisses(gChain.run);
    x.rootProblem = RootLine(gChain.Root().key);
    x.inFront = GameInFront();
    x.race = gMaking.load() != 0 || gForeignFrame.load() >= gTickFrame - 1;
    x.fps = gFps;
    for (int i = 0; i < gCount;) {
        Barrel* b = gList[i++];
        if (b->is == Is::Blown || b->key == gChain.Root().key || b->removing) continue;
        if (!IsBarrel(b->key.at)) {
            Release(b);
            --i;
            continue;
        }
        u32 number;
        const bool known = Read(b->key.at + kNumber, number);
        x.unreadable += !known;
        x.sharing += !known || (number | 1u) == (gChain.Root().number4 | 1u);
        if (b->is != Is::Standing) continue;
        Vec at;
        if (!b->own) x.placedNear += !Read(b->key.at + kPosition, at) || !Finite(at) || Distance(at, gChain.spot) <= kNearSpot;
        else x.leftOver += !gChain.Stands(b->key);
    }
    const Counts c = CountKnown();
    x.ownBlown = c.ownBlown;
    x.ownStanding = c.ownStanding;
    x.others = c.others;
    x.old = c.old;
    x.full = gCount >= kMostKnown || !gChain.HasRoom();
    {
        const Locked lock;
        x.race |= gCreated.count != 0;
    }
    return x;
}

// The lock that the game takes when things are made by several threads: 1 and 0 are the values of a quiet moment.
bool QuietMoment() {
    const u64 units = Singleton(addr::kSMhUnitPtr);
    u8 lock, busy;
    return units && Read(units + 0x30, lock) && lock == 1 && Read(Exe() + 0x51C4108, busy) && busy == 0;
}

bool MadeMeanwhile(int foreign) {                // the game itself makes a barrel, or has made one since the plan
    if (gMaking.load() || gForeign.load() != foreign) return true;
    const Locked lock;
    return gCreated.count || gCreated.lost;
}

// everything once more, right before the game's function is called
const char* CallProblem(const Plan& p, int foreign) {
    Vec at;
    i32 state;
    if (!gFlightProblem.Empty() || gFlightsOff) return "flights are off";
    if (!gHunter || MainPlayer() != gHunter || !Read(gHunter + addr::Unit::kPosition, at) || !Finite(at)) return "the main player is not readable";
    if (const char* why = QuestProblem()) return why;
    const u64 quest = Singleton(addr::kSQuestPtr);
    if (!gInField && (!quest || !Read(quest + addr::Quest::kState, state) || state != addr::Quest::Running))
        return "the quest state is no longer 0x2";
    if (const char* why = AreaProblem()) return why;
    const double ms = Ms(Now() - p.rootTs);
    if (!(ms >= kFirstWait)) return "too early";
    if (p.rootNeeded && !(ms <= kRootTooOld)) return "the parent's blast is over the bound of 400 ms";
    if (p.rootNeeded) if (const char* why = RootProblem(p.root)) return why;
    if (MadeMeanwhile(foreign)) return "the game is making a barrel itself";
    return CountKnown().All() + 1 > kMostLive ? "too many barrels" : nullptr;
}

struct Field { const char* name; u64 at; u32 value; bool add; bool checked; u32 before; };

// true = written and read back. The bits of a word that other threads may change too are added in one step.
bool WriteField(u64 at, u32 value, bool add, u32& before, bool& same) {
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & PAGE_GUARD) ||
        !(m.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
        return false;
    auto* to = reinterpret_cast<volatile LONG*>(at);
    if (add) {
        before = static_cast<u32>(InterlockedOr(to, static_cast<LONG>(value)));
        value |= before;
    } else {
        before = static_cast<u32>(*to);
        *to = static_cast<LONG>(value);
    }
    same = static_cast<u32>(*to) == value;
    return true;
}

u32 Bits(float v) {
    u32 b;
    std::memcpy(&b, &v, sizeof b);
    return b;
}

// Writes into the new barrel what the game writes into one that a hunter places. null = everything as expected
const char* Fill(u64 at, const Plan& p) {
    const Field fields[] = {
        {"x", kPosition, Bits(p.pos.x), false, true, 0}, {"y", kPosition + 4, Bits(p.pos.y), false, true, 0},
        {"z", kPosition + 8, Bits(p.pos.z), false, true, 0}, {"w", kPosition + 12, 0, false, false, 0},
        {"qx", kRotation, Bits(p.quat.x), false, false, 0}, {"qy", kRotation + 4, Bits(p.quat.y), false, false, 0},
        {"qz", kRotation + 8, Bits(p.quat.z), false, false, 0}, {"qw", kRotation + 12, Bits(p.quat.w), false, false, 0},
        {"flags", kFlags, kSummoned, true, true, 0x2020}, {"place", kPlaceOf, p.place, false, true, 0xFFFFFFFF},
        {"number", kNumber, p.number, false, true, 0}, {"kind", kKind, 2, false, true, 0}};
    const char* problem = nullptr;
    for (const Field& f : fields) {
        u32 before = 0;
        bool same = false;
        if (!WriteField(at + f.at, f.value, f.add, before, same)) return "a field could not be written";
        if (same && (!f.checked || before == f.before)) continue;
        Log("own %d: %s was 0x%X before%s", gOwnCount, f.name, before, same ? "" : " and is another value than was written");
        if (!problem) problem = "a field of the new barrel was not as expected";
    }
    return problem;
}

void Create(const Plan& p, i64 now, int foreign) {
    const int own = gOwnCount + 1;
    if (gDepth) return OffForStart("a barrel was to be made inside of a hook");
    if (gLastCreateFrame == gTickFrame) return OffForStart("a second barrel in one frame");
    if (gLastCreateFrame >= 0 && !(Ms(now - gLastCreateTs) >= kFloor)) return OffForStart("two barrels too close together");
    if (!QuietMoment()) return OffForStart("the game's lock for new things has an unexpected value");
    if (const char* why = CallProblem(p, foreign)) return gChain.NotMade(own, why);
    StepList();                                  // so that an address that the game uses again is not taken for an old barrel
    if (!gFlightProblem.Empty()) return gChain.NotMade(own, "a barrel is gone");
    if (p.rootNeeded && !FindBarrel(p.root)) return gChain.NotMade(own, "the parent is gone");
    if (MadeMeanwhile(foreign)) return gChain.NotMade(own, "the game is making a barrel itself");

    gOwnCount = own;
    gLastCreateFrame = gTickFrame;
    gLastCreateTs = Now();
    ++gCreatedInQuest;
    const i64 ts = Now();
    gOwnSeen = 0;
    gOwnCall = own;
    const u64 at = reinterpret_cast<CreateFn>(Exe() + kCreate)(kMegaBarrel, p.floor, gHunter, 0, 0, 0, 0, 0);
    gOwnCall = 0;
    if (!IsBarrel(at)) return OffForStart("the game's function did not make a barrel");
    const bool known = FindBarrel(at) != nullptr, seen = gOwnSeen == own;
    const char* problem = !seen ? "the hook did not see the own call" : known ? "the new barrel has the address of a living one" : nullptr;
    if (known) Release(FindBarrel(at));
    const char* bad = Fill(at, p);               // always, or the game would have a barrel that is only half there
    if (!problem) problem = bad;

    Barrel* b = Add({at, gTickFrame});
    if (!b) return OffForStart("no room for a barrel");
    b->own = own;
    b->run = p.run;
    b->createTs = ts;
    b->start = p.pos;
    if (!problem) b->writtenTs = Now();
    const bool raced = gForeign.load() != foreign;
    gChain.Made(p, own, b->key, gTickFrame, ts, raced);
    if (gChain.Knows(b->key)) Know(at, true);
    if (!problem) {
        b->f.planned = true;
        b->f.leg = p.leg;
        b->f.run = p.run;
    }
    if (gChain.made <= 6 || gChain.made % 50 == 0)
        Detail("CHAIN %d: own %d made %.0f ms after the first blast, %.0f away, flies %.2f s, lands at +%.0f ms, bearing %.0f to %.0f%s; "
               "%d barrels known", p.run, own, Ms(ts - p.rootTs), static_cast<double>(p.leg.distance), p.leg.seconds, p.leg.arrives, p.leg.bearing,
               p.end, p.replaces ? ", replaces a removed one" : "", gCount);
    if (problem) {
        Text<200> why;
        why.Set("own %d: %s", own, problem);
        OffForStart(why.s);
    }
}

void StepNext() {
    if (ApplyFlightProblem() || gChain.state != State::Due) return;
    const int foreign = gForeign.load();         // before anything is read: a barrel that the game makes from here on is noticed
    const i64 now = Now();
    Plan p;
    if (gChain.Next(Look(now), p)) Create(p, now, foreign);
}

// ---------- a look at the standing barrels ----------
constexpr int kNumbers = 8;                      // two for each of the four hunters
bool gNumbersKnown = false, gNumberGood[kNumbers];       // the list was found; an entry was as expected since the area or quest began

void WatchProblem(const char* why) {
    if (gSurprised || gFlightsOff) return;
    gSurprised = gFlightsOff = true;
    StopFlights();
    OffForStart(why);
}

// Reads only. Something that must not happen to a standing barrel switches the chain off.
void StepWatch() {
    if (!gInQuest || !(gChain.on || gChain.Active()) || gDepth) return;
    bool held[kNumbers] = {};
    int standing = 0;
    Text<200> why;
    for (int i = 0; i < gCount; ++i) {
        Barrel& b = *gList[i];
        if (b.is != Is::Standing || b.removing || !IsBarrel(b.key.at)) continue;
        ++standing;
        const Values v = ReadValues(b.key.at);
        u32 again = 0, fresh = 0;
        if (b.own && v.ok) {
            if (v.number >= kFirstNumber && v.number <= kLastNumber) held[v.number - kFirstNumber] = true;
            if (v.health > 0) again = b.pending & v.remove & kBadBits;       // set for two frames in a row
            fresh = v.remove & ~(b.seen && b.seenOk ? b.remove : 0u) & kBadBits;
        }
        b.pending = again ? 0 : fresh;
        b.seen = true;
        b.seenOk = v.ok;
        if (v.ok) b.remove = v.remove;
        if (!again) continue;
        why.Set("own %d is being taken away (0x%X)", b.own, v.remove);
        WatchProblem(why.s);
    }
    if (!gNumbersKnown || (!standing && !gChain.Active() && !gNumbersAnew)) return;
    const u64 manager = Singleton(addr::kSGimmickPtr), table = manager ? Ptr(manager + kNumberTable) : 0;
    u64 entry[kNumbers];
    if (!table || !Read(table + kFirstNumber * 8, entry)) return;
    if (gNumbersAnew) for (bool& g : gNumberGood) g = false;
    gNumbersAnew = false;
    for (int i = 0; i < kNumbers; ++i) {
        if (!entry[i] || (entry[i] % 8 == 0 && IsBarrel(entry[i]))) {
            gNumberGood[i] |= !entry[i] || FindBarrel(entry[i]);
        } else if (gNumberGood[i] && held[i]) {
            why.Set("the game's list of placed barrels has an unexpected entry (0x%X)", kFirstNumber + static_cast<unsigned>(i));
            WatchProblem(why.s);
        }
    }
}

// ---------- leftover barrels ----------
void ClearNow() { gClearAsked = true; }

// The game takes a standing barrel of this mod away, without a blast. false = something was not as expected and nothing was written.
bool TakeAway(Barrel& b) {
    u32 state, flags;
    bool same = false;
    if (!b.checked || !IsBarrel(b.key.at) || !Read(b.key.at + kState, state) || state != kAlive || !Read(b.key.at + kRemove, flags) ||
        (!(flags & kRemoveBit) && (!WriteField(b.key.at + kRemove, kRemoveBit, true, flags, same) || !same)))
        return false;
    b.removing = true;
    return true;
}

void StepClear(i64 now) {
    if (!gClearAsked) return;
    gClearAsked = false;
    if (gClearTs && Ms(now - gClearTs) < 1000) return;
    gClearTs = now;
    if (!gInQuest || gDepth) return Log("clear: only in a quest or in the Guiding Lands");
    {
        const Locked lock;                       // an address could already belong to a new barrel of a hunter
        if (gMaking.load() || gCreated.count) return Log("clear: a barrel is just being made, press again");
    }
    gChain.End(false, "clear from the menu");
    StopFlights();
    int marked = 0, others = 0, failed = 0;
    for (int i = 0; i < gCount; ++i) {
        Barrel& b = *gList[i];
        if (b.is != Is::Standing || b.removing) continue;
        if (!b.own) {
            ++others;
            continue;
        }
        ++(TakeAway(b) ? marked : failed);
    }
    Log("clear: %d barrels of this mod are taken away%s, %d placed ones stay", marked, failed ? " (some could not be)" : "", others);
}

// Between two chains: of the barrels that earlier chains left standing only the last few stay, so that the next chain has room (kMostLeftOver).
// In the first second a few more may stay: the hunter may be shooting at them already.
// The ones far from the hunter go first, then the oldest. Placed and shot barrels, and ones from before a loading, are never touched.
void StepTidy(i64 now) {
    if (gChain.Active() || !gChain.CanAct() || gDepth || QuestProblem()) return;
    const int most = Ms(now - gStopTs) < kJustLeft ? kMostJustLeft : kMostLeftOver;          // gStopTs: when the last chain ended
    int extra = LeftOver() - most;
    if (extra <= 0) return;
    {
        const Locked lock;                       // an address could already belong to a new barrel of a hunter
        if (gMaking.load() || gCreated.count) return;
    }
    int gone[2] = {};
    for (int near = 0; near < 2; ++near) for (int i = 0; i < gCount && extra > 0; ++i) {
        Barrel& b = *gList[i];
        Vec at;
        if (!b.own || b.removing || b.f.Out() || !Verified(b)) continue;     // Verified: it stands, and is not blowing up right now
        if (!near && !(gHunterSeen && Read(b.key.at + kPosition, at) && Distance(at, gHunterAt) > kFarAway)) continue;
        if (!TakeAway(b)) continue;
        ++gone[near];
        --extra;
    }
    if (gone[0] + gone[1]) Detail("TIDY: %d leftover barrels are taken away (%d far from you, %d near), %d stay", gone[0] + gone[1], gone[0], gone[1],
                                  most + extra);
}

// ---------- the line on the screen ----------
void DrawLine(const Canvas& c) { DrawLabel(c, 10, 10, gLine.s, 0.6f); }

void MakeLine(i64 now) {
    const Chain& c = gChain;
    gLine.Clear();
    if (!gInQuest && now > gSwitchedUntil) return;
    if (!c.on) gLine.Set("Chain: OFF (Enabled = 0)");
    else if (c.off == OffFor::Quest) gLine.Set("Chain: OFF for this quest - see log");
    else if (c.off == OffFor::Start) gLine.Set("Chain: OFF until restart - see log");
    else if (c.Active()) {
        const bool watching = c.state == State::Watching;
        gLine.Set("Chain: ON - stream %d: %d launched%s, %d standing (up to %d)%s", c.run, c.made, watching ? "" : " so far", c.standing,
                  kMostStanding, watching ? ", waiting for them to blow" : "");
    } else if (!gStopText.Empty() && Ms(now - gStopTs) <= 5000) gLine.Set("Chain: ON - %s", gStopText.s);
    else if (gInQuest && QuestProblem()) gLine.Set("Chain: ON - paused: quest/area changing");
    else gLine.Set("Chain: ON - waiting for your barrel");
}

void ShowLine(i64 now) {
    static bool shown = false;
    MakeLine(now);
    const bool show = sShowStatus.On() && !gLine.Empty();
    if (show != shown) SetOverlay(show ? DrawLine : nullptr);
    shown = show;
}

// The line in the menu: only when something does not work.
void StateLine(char* to, int size, bool ja) {
    const char* text = "";
    if (gOffAtStart)
        text = ja ? "起動のときに切れていました。使うときは、入れてから、ゲームを起動し直してください。"
                  : "It was off when the game started. To use it, switch it on and restart the game.";
    else if (gChain.off == OffFor::Start)
        text = ja ? "思わぬことがあったので、ゲームを起動し直すまで、新しいタルは出ません。わけは MultiplyingMegaBarrels.log に出ています。"
                  : "Something unexpected happened: no new barrels until the game is restarted. MultiplyingMegaBarrels.log says why.";
    else if (gChain.off == OffFor::Quest)
        text = ja ? "このクエストの間は、新しいタルは出ません。わけは MultiplyingMegaBarrels.log に出ています。"
                  : "No new barrels in this quest. MultiplyingMegaBarrels.log says why.";
    std::snprintf(to, static_cast<std::size_t>(size), "%s", text);
}

// ---------- every frame ----------
void CountFps(i64 now) {
    static i64 from = 0, frames = 0;
    if (!from) from = now;
    ++frames;
    if (Ms(now - from) < 1000) return;
    gFps = static_cast<double>(frames) * 1000.0 / Ms(now - from);
    from = now;
    frames = 0;
}

void Tick() {
    gThread = GetCurrentThreadId();
    const i64 now = Now();
    gTickFrame = gFrame.fetch_add(1) + 1;
    CountFps(now);
    StepQuest(now);
    StepArea(now);
    StepField(now);
    StepHunter(now);
    StepQuestState(now);
    if (sEnabled.On() != gChain.on) {
        gChain.Switch(sEnabled.On());
        gSwitchedUntil = now + Ticks(5000);
    }
    ShowRoots();
    ReadCreated();
    ApplyFlightProblem();
    StepBlasts();
    StepJudge(now);
    if (!gAreaProblem) {
        StepFollow(now);
        StepNext();
    }
    gChain.Tick(Now());
    ShowRoots();
    if (!gAreaProblem) {
        CheckOwn(now);
        StepFlights(now);
        if (!gWindDownTs) StepRethrow(now);
        StepWatch();
        StepClear(now);
        StepTidy(now);
    } else {
        StopFlights();
    }
    StepWindDown(now);
    if (!gAreaProblem) StepList();
    ShowLine(now);
}

// ---------- start and stop ----------
bool Matches(const Place& p) {
    u8 now[160];
    int n = 0;
    for (const char* c = p.bytes; *c; ++c) n += *c != ' ' && (c == p.bytes || c[-1] == ' ');
    if (n > static_cast<int>(sizeof now) || !Read(Exe() + p.at, now, static_cast<std::size_t>(n))) return false;
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
    int i = 0;
    for (const char* c = p.bytes; *c; ++i) {
        if (*c != '?' && now[i] != digit(c[0]) * 16 + digit(c[1])) return false;
        c += *c == '?' ? 1 : 2;
        c += *c == ' ';
    }
    return true;
}
bool Leads(const Lead& l) {
    i32 distance;
    // the instruction ends right behind the distance, but for the one that compares with a byte
    return Read(Exe() + l.from, distance) && l.from + (l.to == 0x51C4108 ? 5 : 4) + static_cast<u64>(static_cast<i64>(distance)) == l.to;
}

bool ReadSections() {
    u32 header, size, from, length;
    std::uint16_t count, optional;
    if (!Read(Exe() + 0x3C, header) || !Read(Exe() + header + 0x50, size) || !Read(Exe() + header + 6, count) ||
        !Read(Exe() + header + 20, optional))
        return false;
    gExeSize = size;
    for (unsigned i = 0; i < count; ++i) {
        char name[8];
        const u64 at = Exe() + header + 24 + optional + i * 40ull;
        if (!Read(at, name) || std::memcmp(name, ".text\0", 6) != 0 || !Read(at + 8, length) || !Read(at + 12, from)) continue;
        gTextFrom = Exe() + from;
        gTextTo = gTextFrom + length;
        return true;
    }
    return false;
}

const char* Prepare() {
    static constexpr const char* kTaken = "another mod has changed the same part of the game's code";
    u64 first;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    gPerSecond = f.QuadPart;
    if (!ReadSections()) return "the game's code was not found";
    for (const Place& p : kCode) if (!Matches(p)) return "the game's code is not as expected";
    for (const Lead& l : kLeads) if (!Leads(l)) return "the game's code does not lead to the expected places";
    if (!Read(Exe() + kBarrelTable, first) || first != Exe() + kBarrelFirst) return "the class of the barrel is not as expected";
    gNumbersKnown = true;
    for (const Place& p : kNumberCode) gNumbersKnown &= Matches(p);
    for (const Lead& l : kNumberLeads) gNumbersKnown &= Leads(l);
    if (!gNumbersKnown) Log("the game's list of placed barrels is not where it was expected: it is not looked at");
    // together with another mod's hook the function would not do what was checked
    for (const addr::Code* c : {&addr::kCreateBarrelEtc, &addr::kCreateShellCore}) {
        u8 now[16];
        if (!Read(Exe() + c->rva, now) || std::memcmp(now, c->head, sizeof now) != 0) return kTaken;
    }
    gOuter = TlsAlloc();
    if (gOuter == TLS_OUT_OF_INDEXES) return "no thread storage left";
    HookRequest hooks[] = {
        {SpotOf(addr::kCreateShellCore, 5), reinterpret_cast<void*>(&OnShell), reinterpret_cast<void**>(&gShell), "blasts", HookState::Busy},
        {SpotOf(addr::kCreateBarrelEtc, 5), reinterpret_cast<void*>(&OnCreate), reinterpret_cast<void**>(&gCreate), "new barrels", HookState::Busy},
    };
    if (!InstallHooks(hooks, static_cast<int>(std::size(hooks)))) return "the game's functions could not be hooked";
    for (const HookRequest& h : hooks) if (h.state != HookState::Ok) return kTaken;
    return nullptr;
}

bool Start() {
    gThread = GetCurrentThreadId();
    if (!sEnabled.On()) {
        gOffAtStart = true;
        Log("Enabled was 0 when the game started: nothing is hooked until the next start with 1");
        return false;
    }
    if (const char* why = Prepare()) {
        Log("%s", why);
        Notice("Mutually Multiplying Mega Barrels cannot be used. MultiplyingMegaBarrels.log says why.",
               "互乗起爆大タル爆弾：使えません。わけは MultiplyingMegaBarrels.log に出ています。", 10);
        return false;
    }
    gReady.store(true);
    return true;
}

void Stop() {                                    // the hooks then only pass the calls on
    gReady.store(false);
    StopFlights();
    OffForStart("the SharpPluginLoader version is there");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "MultiplyingMegaBarrels", .version = MOD_VERSION, .splDll = "MultiplyingMegaBarrels.dll",
    .titleEn = "Mutually Multiplying Mega Barrels", .titleJa = "互乗起爆大タル爆弾",
    .aboutEn = "When your Mega Barrel Bomb blows up, more fly in for as long as they hit the monster.",
    .aboutJa = "自分の大タル爆弾G が爆発すると、モンスターに当たり続ける間、次の大タル爆弾G が飛んできます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)), .changed = nullptr, .start = Start, .tick = Tick, .stop = Stop};
