// lwy_game.cpp - see lwy_game.h.
#include "lwy_game.h"
#include "lwy_pad.h"
#include "lwy_shared.h"

#include <cmath>
#include <cstring>

namespace lwy {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// a unit that the game still uses: its own test everywhere
bool Alive(u64 unit) {
    u32 state;
    return unit && Read(unit + addr::Unit::kState, state) && (state & 0xE);
}

bool Finite(float v) { return v - v == 0; }

bool ReadByte(u64 object, int place, bool otherwise) {       // a yes-or-no byte
    u8 v;
    return object && Read(object + static_cast<unsigned>(place), v) ? v != 0 : otherwise;
}

}  // namespace

std::uint64_t Singleton(std::uint64_t place) { return Ptr(Exe() + place); }

// ---------- calling and hooking game functions ----------
void* GameCode(const addr::Code& code, const char* whatFor) {
    u8 now[32];
    const u64 at = Exe() + code.rva;
    const bool read = Read(at, now);
    const bool jump = read && (now[0] == 0xE9 || (now[0] == 0xFF && (now[1] == 0x25 || (now[1] == 0x24 && now[2] == 0x25))));
    if (read && !std::memcmp(now + 16, code.head + 16, 16) && (jump || !std::memcmp(now, code.head, 16))) return reinterpret_cast<void*>(at);
    Log("%s: the game's function at exe+0x%llX is not the expected one", whatFor, static_cast<unsigned long long>(code.rva));
    return nullptr;
}

HookSpot SpotOf(const addr::Code& code, int cut) {
    HookSpot s{Exe() + code.rva, {}, cut};
    std::memcpy(s.start, code.head, sizeof s.start);
    return s;
}

bool InstallHooks(HookRequest* requests, int count) {
    if (count <= 0) return count == 0;
    HookJob jobs[kMaxHookJobs] = {};
    if (count > kMaxHookJobs) {
        Log("too many hooks in one call (%d)", count);
        return false;
    }
    for (int i = 0; i < count; ++i) jobs[i] = {requests[i].spot, requests[i].detour, requests[i].original, HookState::Busy};
    const bool done = InstallTogether(jobs, count);
    for (int i = 0; i < count; ++i) {
        requests[i].state = jobs[i].state;
        Log("hook %s: %s", requests[i].name, HookText(jobs[i].state));
    }
    return done;
}

// ---------- hunter ----------
namespace {

// the object that the game keeps for an action of a unit; 0 = no such action
u64 ActionObject(u64 unit, int set, int id) {
    struct { u64 entries; i32 count; } list;
    if (set < 0 || set > 3 || id < 0) return 0;
    if (!Read(unit + addr::Hunter::kActions + addr::Actions::kLists + static_cast<unsigned>(set) * addr::Actions::kListSize, list)) return 0;
    return Plausible(list.entries) && id < list.count ? Ptr(list.entries + static_cast<unsigned>(id) * 8ull) : 0;
}

bool ReadAction(u64 unit, int place, Action& a) {
    i32 v[2];
    if (!unit || !Read(unit + addr::Hunter::kActions + static_cast<unsigned>(place), v)) return false;
    a.set = v[0];
    a.id = v[1];
    return true;
}

}  // namespace

bool StartAction(std::uint64_t unit, int set, int id) {
    static void* function;
    static bool looked;
    if (!looked) function = GameCode(addr::kStartAction, "starting an action");
    looked = true;
    // The game's function checks the number against the list, but neither the set nor the action that runs now, which it looks into.
    const u64 controller = unit + addr::Hunter::kActions;
    Action now;
    u8 object[0x18];
    if (!function || !Alive(unit) || Ptr(controller + addr::Actions::kOwner) != unit || !ActionObject(unit, set, id) ||
        !ReadAction(unit, addr::Actions::kCurrent, now) || (now.set != -1 && now.id != -1 && !Read(ActionObject(unit, now.set, now.id), object)))
        return false;
    const i32 wanted[2] = {set, id};
    return reinterpret_cast<bool (*)(u64, const i32*)>(function)(controller, wanted);
}

bool ActionWatch::Poll(std::uint64_t unit, Action& before, Action& now) {
    Action a;
    int step;
    if (!ReadAction(unit, addr::Actions::kCurrent, a) || !Read(unit + addr::Hunter::kActions + addr::Actions::kStep, step)) {
        unit_ = 0;
        return false;
    }
    const bool known = unit == unit_, other = !known || a.set != last_.set || a.id != last_.id;
    if (other) time_ = -1;
    bool again = false;
    float time;
    if (step == 1) {                                     // it starts with the next step; its clock still shows the last time
        again = step_ != 1;
        time_ = -1;
    } else if (step == 2 && ActionTime(unit, time)) {
        again = time < time_;
        time_ = time;
    }
    before = known ? last_ : a;
    now = last_ = a;
    unit_ = unit;
    step_ = step;
    return known && (other || again);
}

bool QueuedAction(std::uint64_t unit, Action& a) {
    return ReadAction(unit, addr::Actions::kQueued, a) && a.set >= 0 && a.id >= 0;
}

bool ActionName(std::uint64_t unit, int set, int id, char* to, int size) {
    u64 text;
    to[0] = 0;
    const u64 action = ActionObject(unit, set, id);
    return action && Read(action + addr::Actions::kActionName, text) && ReadText(text, to, size);
}

bool ActionTime(std::uint64_t unit, float& seconds) {
    Action a;
    if (!ReadAction(unit, addr::Actions::kCurrent, a)) return false;
    const u64 action = ActionObject(unit, a.set, a.id);
    float v;
    if (!action || !Read(action + addr::Actions::kActionTime, v) || !Finite(v)) return false;
    seconds = v;
    return true;
}

bool MotionFrame(std::uint64_t unit, float& now, float& last) {
    const u64 layer = Ptr(unit + addr::Hunter::kAnimLayer);
    float a, b;
    if (!layer || !Read(layer + addr::AnimLayer::kFrame, a) || !Read(layer + addr::AnimLayer::kLastFrame, b) || !Finite(a) || !Finite(b)) return false;
    now = a;
    last = b;
    return true;
}

std::uint32_t MotionId(std::uint64_t unit) {
    u32 id;
    return unit && Read(unit + addr::Hunter::kMotion, id) ? id : 0;
}

bool PositionOf(std::uint64_t unit, float (&xyz)[3]) {
    float v[3];
    if (!unit || !Read(unit + addr::Unit::kPosition, v) || !Finite(v[0]) || !Finite(v[1]) || !Finite(v[2])) return false;
    std::memcpy(xyz, v, sizeof v);
    return true;
}

bool HealthOf(std::uint64_t unit, bool monster, float& now, float& most) {
    const u64 health = Ptr(unit + (monster ? addr::Monster::kHealth : addr::Hunter::kHealth));
    float v[2];                                          // most, now
    if (!health || !Read(health + 0x60, v) || !Finite(v[0]) || !Finite(v[1]) || v[0] <= 0) return false;
    most = v[0];
    now = v[1];
    return true;
}

bool WeaponDrawn(std::uint64_t player) { return ReadByte(player, addr::Hunter::kDrawn, false); }

bool WeaponWatch::Poll(std::uint64_t player) {
    const u64 weapon = player ? WeaponOf(player) : 0;
    const int type = WeaponType(weapon);
    const bool other = player != player_ || weapon != weapon_ || type != type_;
    player_ = player;
    weapon_ = weapon;
    type_ = type;
    return other;
}

// ---------- motion speed ----------
namespace {

// One table for all DLLs, offered under this name by the one that has the hook. A FIXED AGREEMENT: never change these two structs, only
// the name. Written under the lock, read by the game's animation threads without it:
//   word  = bits 4..35 of the layer's address | the speed. One load gives a speed that belongs to its address.
//   layer = the whole address; 0 = the place is free. Written last when a lock is made and first when it ends.
constexpr char kSpeedTableName[] = "MotionSpeed.1";
constexpr int kMaxLocks = 32;
struct SpeedLock {
    std::atomic<u64> word, layer;
    std::atomic<u64> owner;          // what the layer says about its unit (layer+0x60): a layer that was built anew somewhere else is not touched
    u64 unit;
    const void* by;                  // which DLL
    float before;                    // the speed when the lock was made
    u32 reserved;
};
struct SpeedTable {
    SRWLOCK lock;
    std::atomic<u32> used;           // places [0, used) are looked at
    u32 reserved;
    SpeedLock place[kMaxLocks];
};
SpeedTable gOwnTable;                // only used when this DLL has the hook
std::atomic<SpeedTable*> gTable{nullptr};

using LayerStep = void (*)(u64 layer, int, u32, void*, void*, void*, void*, void*);
LayerStep gLayerStep;

u32 ShortOf(u64 layer) { return static_cast<u32>(layer >> 4); }

// Called up to 12 times per unit and frame, by several threads, for everything that is animated.
void OnLayerStep(u64 layer, int a, u32 b, void* c, void* d, void* e, void* f, void* g) {
    const u32 used = gOwnTable.used.load(std::memory_order_acquire);
    for (u32 i = 0; i < used && i < kMaxLocks; ++i) {
        const SpeedLock& l = gOwnTable.place[i];
        const u64 word = l.word.load(std::memory_order_acquire);
        if (static_cast<u32>(word >> 32) != ShortOf(layer) || l.layer.load(std::memory_order_acquire) != layer) continue;
        if (*reinterpret_cast<const u64*>(layer + addr::AnimLayer::kOwner) != l.owner.load(std::memory_order_relaxed)) continue;
        *reinterpret_cast<u32*>(layer + addr::AnimLayer::kSpeed) = static_cast<u32>(word);      // the game reads and writes this object now anyway
        break;
    }
    gLayerStep(layer, a, b, c, d, e, f, g);
}

struct TableTurn {
    SpeedTable* table;
    explicit TableTurn(SpeedTable* t) : table(t) { AcquireSRWLockExclusive(&t->lock); }
    ~TableTurn() { ReleaseSRWLockExclusive(&table->lock); }
};

u64 LayerOf(u64 unit) { return unit ? Ptr(unit + addr::Hunter::kAnimLayer) : 0; }

SpeedLock* LockOf(SpeedTable& t, u64 unit) {
    for (SpeedLock& l : t.place) if (l.unit == unit && l.layer.load(std::memory_order_relaxed)) return &l;
    return nullptr;
}

// the same unit with the same layer as when the lock was made
bool StillValid(const SpeedLock& l) {
    const u64 layer = l.layer.load(std::memory_order_relaxed);
    return Alive(l.unit) && LayerOf(l.unit) == layer && Ptr(layer + addr::AnimLayer::kOwner) == l.owner.load(std::memory_order_relaxed);
}

void Free(SpeedTable& t, SpeedLock& l) {
    l.layer.store(0, std::memory_order_release);
    l.word.store(0, std::memory_order_release);
    l.unit = 0;
    u32 used = t.used.load(std::memory_order_relaxed);
    while (used && !t.place[used - 1].layer.load(std::memory_order_relaxed)) --used;
    t.used.store(used, std::memory_order_release);
}

}  // namespace

bool PrepareMotionSpeed() {
    if (gTable.load(std::memory_order_relaxed)) return true;
    if (void* other = Find(kSpeedTableName)) {
        gTable.store(static_cast<SpeedTable*>(other), std::memory_order_release);
        Log("motion speed: the hook of another mod of this author is used");
        return true;
    }
    HookRequest hook{SpotOf(addr::kAnimLayerStep, 7), reinterpret_cast<void*>(&OnLayerStep), reinterpret_cast<void**>(&gLayerStep), "motion speed", HookState::Busy};
    if (!InstallHooks(&hook, 1)) return false;
    gTable.store(&gOwnTable, std::memory_order_release);
    Offer(kSpeedTableName, &gOwnTable);
    return true;
}

void LockMotionSpeed(std::uint64_t unit, float speed) {
    SpeedTable* const t = gTable.load(std::memory_order_acquire);
    if (!t || !Alive(unit) || !(speed >= 0 && speed <= 100)) return;
    const u64 layer = LayerOf(unit), owner = layer ? Ptr(layer + addr::AnimLayer::kOwner) : 0;
    float before;
    if (!owner || !Read(layer + addr::AnimLayer::kSpeed, before)) return;
    u32 bits;
    std::memcpy(&bits, &speed, sizeof bits);
    const u64 word = static_cast<u64>(ShortOf(layer)) << 32 | bits;

    TableTurn turn(t);
    SpeedLock* l = LockOf(*t, unit);
    if (l && l->layer.load(std::memory_order_relaxed) == layer && l->owner.load(std::memory_order_relaxed) == owner) {
        l->by = &gOwnTable;
        l->word.store(word, std::memory_order_release);
        return;
    }
    if (l) Free(*t, *l);                                 // the unit got another layer
    int free = -1;
    for (int i = 0; i < kMaxLocks && free < 0; ++i) if (!t->place[i].layer.load(std::memory_order_relaxed)) free = i;
    for (int i = 0; i < kMaxLocks && free < 0; ++i)      // full: a unit that is gone
        if (!StillValid(t->place[i])) {
            Free(*t, t->place[i]);
            free = i;
        }
    if (free < 0) {
        static std::atomic<bool> told{false};
        if (!told.exchange(true)) Log("motion speed: %d units are locked already; the others keep their own speed", kMaxLocks);
        return;
    }
    SpeedLock& n = t->place[free];
    n.unit = unit;
    n.by = &gOwnTable;
    n.before = before;
    n.owner.store(owner, std::memory_order_relaxed);
    n.word.store(word, std::memory_order_release);
    n.layer.store(layer, std::memory_order_release);
    if (t->used.load(std::memory_order_relaxed) <= static_cast<u32>(free)) t->used.store(static_cast<u32>(free) + 1, std::memory_order_release);
}

void UnlockMotionSpeed(std::uint64_t unit) {
    SpeedTable* const t = gTable.load(std::memory_order_acquire);
    if (!t || !unit) return;
    TableTurn turn(t);
    SpeedLock* const l = LockOf(*t, unit);
    if (!l || l->by != &gOwnTable) return;
    const bool valid = StillValid(*l);
    const u64 layer = l->layer.load(std::memory_order_relaxed);
    const float back = l->before >= 0.9f && l->before <= 1.1f ? l->before : 1.0f;
    Free(*t, *l);
    if (valid) Write(layer + addr::AnimLayer::kSpeed, back);
}

bool MotionSpeedLocked(std::uint64_t unit, float& speed) {
    SpeedTable* const t = gTable.load(std::memory_order_acquire);
    if (!t || !unit) return false;
    TableTurn turn(t);
    const SpeedLock* const l = LockOf(*t, unit);
    if (!l || l->layer.load(std::memory_order_relaxed) != LayerOf(unit)) return false;
    const u32 bits = static_cast<u32>(l->word.load(std::memory_order_relaxed));
    std::memcpy(&speed, &bits, sizeof speed);
    return true;
}

// The game sets the factor back to 1 when it has used it, and the dual blades write their own number afterwards. A number that is still the
// one written last was not used yet: then only a DLL that is not in it yet multiplies. speedTurn counts the numbers that came from the game.
namespace {
u32 gFactorTurn;                         // the turn whose number has this DLL's factor in it, 0 = none
float gFactor = 1;                       // by so much it really changed the number

Shared& SpeedRecord() {
    static constinit Shared own{};       // only used when there is no block for all
    Shared* const s = SharedBlock();
    return s ? *s : own;
}
}  // namespace

void SpeedFactor(std::uint64_t player, float factor) {
    constexpr float kMost = 10;
    float now;
    // While the game stands still it uses no number. A SharpPluginLoader version (LancePierceFlurry) only knows what it wrote itself, so
    // the two would multiply each other's numbers in every frame.
    if (factor == 1 || !(factor >= 0.05f && factor <= kMost) || !player || Paused()) return;
    if (!Read(player + addr::Hunter::kSpeedFactor, now) || !(now > 0 && now <= kMost)) return;
    Shared& s = SpeedRecord();
    if (now != s.speedWritten) {
        if (!++s.speedTurn) ++s.speedTurn;
        s.speedGame = now;
        s.speedIn = 0;
    } else if (gFactorTurn == s.speedTurn) return;
    // one step beside the exact product, so that a number of the game is never taken for this one
    const float next = std::nextafter(now * factor < kMost ? now * factor : kMost, 0.0f);
    if (!Write(player + addr::Hunter::kSpeedFactor, next)) return;
    s.speedWritten = next;
    ++s.speedIn;
    gFactorTurn = s.speedTurn;
    gFactor = next / now;
}

bool UndoSpeedFactor(std::uint64_t player) {
    Shared& s = SpeedRecord();
    const bool mine = gFactorTurn && gFactorTurn == s.speedTurn;
    gFactorTurn = 0;
    float now;
    if (!mine || !player || !Read(player + addr::Hunter::kSpeedFactor, now) || now != s.speedWritten) return false;
    // the last one in it: the game's own number, and nobody has written anything. Otherwise the record has to know the new number, or the next DLL
    // would take it for one of the game and multiply once more
    const bool last = s.speedIn <= 1;
    const float next = last ? s.speedGame : std::nextafter(now / gFactor, 0.0f);
    if (!Write(player + addr::Hunter::kSpeedFactor, next)) return false;
    s.speedWritten = last ? 0 : next;
    if (s.speedIn) --s.speedIn;
    return true;
}

// ---------- quest and place ----------
bool GetQuest(QuestState& q) {
    q = {};
    const u64 quest = Singleton(addr::kSQuestPtr);
    struct { i32 phase, other[4], id, rank, state; } v;                       // +0x38 .. +0x57
    static_assert(addr::Quest::kId == addr::Quest::kPhase + 0x14 && addr::Quest::kState == addr::Quest::kPhase + 0x1C);
    i32 active, left;
    if (!quest || !Read(quest + addr::Quest::kPhase, v) || !Read(quest + addr::Quest::kActiveIndex, active) || !Read(quest + addr::Quest::kFramesLeft, left))
        return false;
    q.phase = v.phase;
    q.id = v.id;
    q.state = v.state;
    q.framesLeft = left;
    q.active = active != -1;
    return true;
}

bool InQuest() {
    QuestState q;
    return GetQuest(q) && q.state == addr::Quest::Running;
}

bool QuestDeparting() {
    QuestState q;
    return GetQuest(q) && q.state == addr::Quest::Accepted && ReadByte(Singleton(addr::kSMhAreaPtr), addr::Area::kChangePending, false);
}

// Between two calls the state can go more than one step (from one quest to the next: 3 -> 1), so the steps in between are added.
// The end is told once, when the state leaves 2: later it goes on from 3 to 4, and from 5 to 7 after some failures.
QuestEvent QuestWatch::Poll() {
    if (!waiting_) {
        QuestState q;
        if (!GetQuest(q) || q.state < 0 || q.state > addr::Quest::Returned) return QuestEvent::None;
        if (q.state != addr::Quest::None && q.id == -1) return QuestEvent::None;       // it is being accepted just now, by another thread
        auto tell = [&](QuestEvent e, int which) {
            wait_[waiting_] = e;
            waitId_[waiting_++] = which;
        };
        int from = last_.state;
        if (!known_) {
            over_ = q.state > addr::Quest::Running;
        } else {
            const bool otherQuest = q.id != last_.id;
            if (from >= addr::Quest::Running && (q.state <= addr::Quest::Accepted || otherQuest)) {
                tell(QuestEvent::Left, last_.id);
                from = addr::Quest::None;
            } else if (from == addr::Quest::Accepted && q.state == addr::Quest::None) {
                tell(QuestEvent::Cancelled, last_.id);
            }
            if (q.state >= addr::Quest::Accepted && (from == addr::Quest::None || otherQuest)) {
                tell(QuestEvent::Accepted, q.id);
                from = addr::Quest::Accepted;
            }
            if (q.state >= addr::Quest::Running && (from == addr::Quest::Accepted || (q.state == addr::Quest::Running && from > addr::Quest::Running))) {
                tell(QuestEvent::Entered, q.id);
                over_ = false;
            }
            if (q.state > addr::Quest::Running && !over_) {
                tell(q.state == addr::Quest::Failed ? QuestEvent::Failed : q.state == addr::Quest::Abandoned ? QuestEvent::Abandoned :
                     q.state == addr::Quest::Returned ? QuestEvent::Returned : QuestEvent::GoalReached, q.id);
                over_ = true;
            }
        }
        known_ = true;
        last_ = q;
        if (!waiting_) return QuestEvent::None;
    }
    const QuestEvent e = wait_[0];
    id = waitId_[0];
    --waiting_;
    for (int i = 0; i < waiting_; ++i) {
        wait_[i] = wait_[i + 1];
        waitId_[i] = waitId_[i + 1];
    }
    return e;
}

int Stage() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    i32 stage;
    return area && Read(area + addr::Area::kStage, stage) && stage >= 0 ? stage : -1;
}

bool InTown() { return ReadByte(Singleton(addr::kSMhAreaPtr), addr::Area::kTown, false); }

bool StageChanging() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    return ReadByte(area, addr::Area::kChangePending, true) || ReadByte(area, addr::Area::kRebuild, true);
}

bool StageLoaded() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    i32 stage, before, count;
    if (StageChanging() || !Read(area + addr::Area::kStage, stage) || !Read(area + addr::Area::kStageBefore, before) || stage != before || stage <= 0 ||
        !Read(area + addr::Area::kAreaCount, count) || count < 1 || count > 8)
        return false;
    for (int i = 0; i < count; ++i)
        if (!ReadByte(Ptr(area + addr::Area::kAreas + static_cast<unsigned>(i) * 8), addr::Area::kAreaLoaded, false)) return false;
    return true;
}

// The game leaves out all moving things when the first byte is set and the second one is not (exe+0x221B37F, 0x221B410).
bool Paused() {
    const u64 main = Singleton(addr::kSMhMainPtr);
    return ReadByte(main, addr::Main::kPaused, true) && !ReadByte(main, addr::Main::kPauseIgnored, false);
}

int SaveSlot() {
    const u64 data = Singleton(addr::kSUserDataPtr);
    i32 slot;
    return data && Read(data + addr::Save::kSlot, slot) && slot >= 0 ? slot : -1;
}

bool SaveWatch::Poll() {
    const int slot = SaveSlot(), stage = Stage();
    if (stage == 0) title_ = true;
    if (slot < 0 || stage <= 0 || !MainPlayer() || (!title_ && slot == slot_)) return false;
    slot_ = slot;
    title_ = false;
    return true;
}

// ---------- monsters ----------
// The game's own walk (exe+0x1A5B970): the list holds the AI objects; the AI and its monster are alive, and the AI has been set up.
int Monsters(std::uint64_t* to, int most) {
    const u64 enemies = Singleton(addr::kSEnemyPtr);
    u64 list[addr::Enemies::kListSize];
    if (!enemies || !Read(enemies + addr::Enemies::kList, list)) return 0;
    int n = 0;
    for (u64 ai : list) {
        if (n >= most) break;
        if (!Plausible(ai) || !Alive(ai) || !ReadByte(ai, addr::Enemies::kAiReady, false)) continue;
        const u64 monster = Ptr(ai + addr::Enemies::kAiMonster);
        if (Alive(monster) && Ptr(monster + addr::Monster::kHealth)) to[n++] = monster;
    }
    return n;
}

int MonsterType(std::uint64_t monster) {
    i32 type;
    return monster && Read(monster + addr::Monster::kType, type) && type >= 0 ? type : -1;
}

// 57, 58 barrels, 59, 60 training dummies, 98 nothing, 101 the last one
bool IsLargeMonster(int type) { return type >= 0 && type <= 101 && !(type >= 57 && type <= 60) && type != 98; }

// ---------- keys and buttons ----------
namespace {

constexpr u64 kKeys = 0x138;                             // sMhKeyboard: On, Old, Trg; 256 bits each, by virtual key code
constexpr u64 kKeyList = 0x3511E20;                      // 114 pairs: virtual key code, DirectInput number (exe+0x22E7AD0 reads by them)
constexpr u64 kWindowInFront = 0x29AD;                   // sApp, byte
constexpr u64 kPads = 0x38, kPadSize = 0x2D8, kPadButtons = 0x160, kPadInUse = 0x1518;         // sMhPad: 4 pads
constexpr u64 kLockA = 0xE68, kLockB = 0xE88;            // sMhPad: bit 1 = a menu has the input
enum { kDownNow = 0, kPressed = 2, kReleased = 3 };      // the numbers of a pad: down, before, pressed, released

bool MayRead() { return GameInFront() && !MenuIsOpen(); }

bool Has(const u32 (&bits)[8], int k) { return ((bits[k >> 5] >> (k & 31)) & 1) != 0; }

// the key together with its modifiers
bool Held(const u32 (&bits)[8], int key) {
    return Has(bits, key & 0xFF) && (!(key & kCtrl) || Has(bits, VK_CONTROL)) && (!(key & kShift) || Has(bits, VK_SHIFT)) && (!(key & kAlt) || Has(bits, VK_MENU));
}

struct Keys { u32 down[8], before[8], pressed[8]; };

// The game numbers the keys by their place, as on a Japanese keyboard. On other ones it calls ";" (US) or "Z" (German) by another number than
// Windows, the ini file and the menu do, and some keys have none. true = the game and Windows mean the same key.
bool GameHasKey(int k) {
    struct Pair { u8 key, place; };                      // the game's own list; place = DirectInput number = scan code for the keys asked here
    static Pair list[0x72];
    static bool looked, read;
    if (!looked) {
        read = Read(Exe() + kKeyList, list);
        looked = true;
    }
    if (k <= VK_XBUTTON2 || (k >= VK_SHIFT && k <= VK_MENU)) return true;                  // the game adds these by itself
    if (k == VK_OEM_102) return false;                   // the game gives this number to two keys
    const bool byLayout = (k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z') || (k >= VK_OEM_1 && k <= VK_OEM_3) || (k >= VK_OEM_4 && k <= VK_OEM_102);
    const u32 place = byLayout ? MapVirtualKeyW(static_cast<UINT>(k), MAPVK_VK_TO_VSC) : 0;
    for (const Pair& p : list) if (read && p.key == k && (!byLayout || p.place == place)) return true;
    return false;
}

// The other keys: asked from Windows, once per frame. A key that nobody asked for in the last frame has no "before": no press, no release.
void AskWindows(int k, Keys& keys) {
    static struct { u32 frame; bool down, before; } seen[256];
    auto& s = seen[k];
    const u32 frame = OwnRecord()->ticks.load(std::memory_order_relaxed);
    if (s.frame != frame) {
        const bool down = (GetAsyncKeyState(k) & 0x8000) != 0;
        s.before = s.frame + 1 == frame ? s.down : down;
        s.down = down;
        s.frame = frame;
    }
    const u32 bit = 1u << (k & 31);
    auto set = [&](u32& word, bool on) { word = on ? word | bit : word & ~bit; };
    set(keys.down[k >> 5], s.down);
    set(keys.before[k >> 5], s.before);
    set(keys.pressed[k >> 5], s.down && !s.before);
}

bool ReadKeys(int key, Keys& k) {
    const u64 keyboard = Singleton(addr::kSMhKeyboardPtr);
    if ((key & 0xFF) == 0 || !keyboard || !MayRead() || !Read(keyboard + kKeys, k)) return false;
    if (!GameHasKey(key & 0xFF)) AskWindows(key & 0xFF, k);
    return true;
}

bool PadBit(u32 button, int which) {
    const u64 pads = Singleton(addr::kSMhPadPtr);
    u32 index, bits[4];
    if (!pads || !MayRead() || !Read(pads + kPadInUse, index)) return false;
    if (index > 3) index = 0;
    return Read(pads + kPads + index * kPadSize + kPadButtons, bits) && (bits[which] & button) != 0;
}

}  // namespace

bool GameInFront() { return ReadByte(Singleton(addr::kSAppPtr), kWindowInFront, false); }

bool KeyDown(int key) {
    Keys k;
    return ReadKeys(key, k) && Held(k.down, key);
}
bool KeyPressed(int key) {                               // the key itself went down, the modifiers may have been there before
    Keys k;
    return ReadKeys(key, k) && Has(k.pressed, key & 0xFF) && Held(k.down, key);
}
bool KeyReleased(int key) {
    Keys k;
    return ReadKeys(key, k) && !Held(k.down, key) && Held(k.before, key);
}

bool PadDown(std::uint32_t button) { return PadBit(button, kDownNow); }
bool PadPressed(std::uint32_t button) { return PadBit(button, kPressed); }
bool PadReleased(std::uint32_t button) { return PadBit(button, kReleased); }

// SharpPluginLoader's names. The number is the key's place on the keyboard: its scan code, +0x80 = the extended keys.
namespace {
struct Place { const char* name; int place; };
constexpr Place kPlaces[] = {
    {"Escape", 1}, {"D1", 2}, {"D2", 3}, {"D3", 4}, {"D4", 5}, {"D5", 6}, {"D6", 7}, {"D7", 8}, {"D8", 9}, {"D9", 10}, {"D0", 11}, {"Minus", 12},
    {"Equals", 13}, {"Back", 14}, {"BackSpace", 14}, {"Tab", 15}, {"Q", 16}, {"W", 17}, {"E", 18}, {"R", 19}, {"T", 20}, {"Y", 21}, {"U", 22},
    {"I", 23}, {"O", 24}, {"P", 25}, {"LeftBracket", 26}, {"RightBracket", 27}, {"Enter", 28}, {"LeftControl", 29}, {"A", 30}, {"S", 31},
    {"D", 32}, {"F", 33}, {"G", 34}, {"H", 35}, {"J", 36}, {"K", 37}, {"L", 38}, {"SemiColon", 39}, {"Apostrophe", 40}, {"Grave", 41},
    {"LeftShift", 42}, {"BackSlash", 43}, {"Z", 44}, {"X", 45}, {"C", 46}, {"V", 47}, {"B", 48}, {"N", 49}, {"M", 50}, {"Comma", 51},
    {"Period", 52}, {"Slash", 53}, {"RightShift", 54}, {"Multiply", 55}, {"NumPadStar", 55}, {"LeftAlt", 56}, {"LeftMenu", 56}, {"Space", 57},
    {"Capital", 58}, {"CapsLock", 58}, {"F1", 59}, {"F2", 60}, {"F3", 61}, {"F4", 62}, {"F5", 63}, {"F6", 64}, {"F7", 65}, {"F8", 66},
    {"F9", 67}, {"F10", 68}, {"Numlock", 69}, {"Scroll", 70}, {"NumPad7", 71}, {"NumPad8", 72}, {"NumPad9", 73}, {"NumPadMinus", 74},
    {"Subtract", 74}, {"NumPad4", 75}, {"NumPad5", 76}, {"NumPad6", 77}, {"Add", 78}, {"NumPadPlus", 78}, {"NumPad1", 79}, {"NumPad2", 80},
    {"NumPad3", 81}, {"NumPad0", 82}, {"Decimal", 83}, {"NumPadPeriod", 83}, {"Oem102", 86}, {"F11", 87}, {"F12", 88}, {"F13", 100},
    {"F14", 101}, {"F15", 102}, {"Kana", 112}, {"AbntC1", 115}, {"Convert", 121}, {"NoConvert", 123}, {"Yen", 125}, {"AbntC2", 126},
    {"NumPadEquals", 141}, {"Circumflex", 13}, {"PrevTrack", 144}, {"At", 26}, {"Colon", 40}, {"Underline", 147}, {"Kanji", 148},
    {"Stop", 149}, {"Ax", 150}, {"Unlabeled", 151}, {"NextTrack", 153}, {"NumPadEnter", 156}, {"RightControl", 157}, {"Mute", 160},
    {"Calculator", 161}, {"PlayPause", 162}, {"MediaStop", 164}, {"VolumeDown", 174}, {"VolumeUp", 176}, {"WebHome", 178},
    {"NumPadComma", 179}, {"Divide", 181}, {"NumPadSlash", 181}, {"SysRq", 183}, {"RightAlt", 184}, {"RightMenu", 184}, {"Pause", 197},
    {"Home", 199}, {"Up", 200}, {"UpArrow", 200}, {"PageUp", 201}, {"Prior", 201}, {"Left", 203}, {"LeftArrow", 203}, {"Right", 205},
    {"RightArrow", 205}, {"End", 207}, {"Down", 208}, {"DownArrow", 208}, {"Next", 209}, {"PageDown", 209}, {"Insert", 210}, {"Delete", 211},
    {"LeftWindows", 219}, {"RightWindows", 220}, {"Apps", 221}, {"Power", 222}, {"Sleep", 223}, {"Wake", 227}, {"WebSearch", 229},
    {"WebFavorites", 230}, {"WebRefresh", 231}, {"WebStop", 232}, {"WebForward", 233}, {"WebBack", 234}, {"MyComputer", 235}, {"Mail", 236},
    {"MediaSelect", 237}};
}  // namespace

const char* SplKeyName(const char* name) {
    for (const Place& k : kPlaces) if (!_stricmp(name, k.name)) return k.name;
    return nullptr;
}

int KeyFromSplName(const char* name) {
    constexpr int kNumberPad[] = {82, 79, 80, 81, 75, 76, 77, 71, 72, 73};      // 0..9; Windows would give Insert, End ... for them
    for (const Place& k : kPlaces) {
        if (_stricmp(name, k.name) != 0) continue;
        for (int i = 0; i < 10; ++i) if (k.place == kNumberPad[i]) return VK_NUMPAD0 + i;
        if (k.place == 83) return VK_DECIMAL;
        if (k.place == 197) return VK_PAUSE;
        const UINT code = MapVirtualKeyW(static_cast<UINT>(k.place & 0x80 ? 0xE000 | (k.place & 0x7F) : k.place), MAPVK_VSC_TO_VK_EX);
        return code < 256 ? static_cast<int>(code) : 0;
    }
    const int other = KeyFromName(name);
    return other < 256 ? other : 0;
}

std::uint32_t PadFromNames(const char* names) {
    static constexpr const char* kNames[] = {"Share", "L3", "R3", "Options", "Up", "Right", "Down", "Left", "L1", "R1", "L2", "R2",
                                             "Triangle", "Circle", "Cross", "Square", "LsUp", "LsRight", "LsDown", "LsLeft", "RsUp", "RsRight", "RsDown", "RsLeft"};
    static_assert(sizeof kNames / sizeof *kNames == 24 && kPadRightStickLeft == 1u << 23);
    u32 bits = 0;
    for (const char* p = names; *p;) {
        const std::size_t skip = std::strspn(p, " ,;+\t"), n = std::strcspn(p + skip, " ,;+\t");
        p += skip;
        u32 bit = 0;
        for (int i = 0; i < 24; ++i) if (std::strlen(kNames[i]) == n && !_strnicmp(p, kNames[i], n)) bit = 1u << i;
        if (n && !bit) Log("\"%.*s\" is not the name of a controller button", static_cast<int>(n), p);
        bits |= bit;
        p += n;
    }
    return bits;
}

bool InputLocked() {
    const u64 pads = Singleton(addr::kSMhPadPtr);
    u32 a, b;
    return !pads || !Read(pads + kLockA, a) || !Read(pads + kLockB, b) || ((a | b) & 2) != 0;
}

// ---------- classes ----------
namespace {

constexpr u64 kExeSize = 0x55D3000;
bool InExe(u64 address) { return address >= Exe() && address < Exe() + kExeSize; }

struct ClassData { u64 name, next, child, parent, sameHash; u32 size, id; };       // DTI +0x08 .. +0x37
static_assert(addr::Dti::kId == addr::Dti::kName + offsetof(ClassData, id) && addr::Dti::kParent == addr::Dti::kName + offsetof(ClassData, parent));

bool IsNamed(const ClassData& c, const char* name) {
    char text[128];
    return c.id == addr::Dti::IdOf(name) && ReadText(c.name, text, sizeof text) && !std::strcmp(text, name);
}

}  // namespace

// Entry 4 of the method table is only "lea rax, [the class]; ret": read, not called.
std::uint64_t ClassInfo(std::uint64_t object) {
    const u64 table = object ? Ptr(object) : 0;
    u64 function;
    u8 code[8];
    if (!table || !Read(table + addr::Dti::kMethod * 8, function) || !InExe(function) || !Read(function, code)) return 0;
    if (code[0] != 0x48 || code[1] != 0x8D || code[2] != 0x05 || code[7] != 0xC3) return 0;
    i32 d;
    std::memcpy(&d, code + 3, 4);
    const u64 info = function + 7 + static_cast<u64>(static_cast<std::int64_t>(d));
    return InExe(info) ? info : 0;
}

bool IsClass(std::uint64_t object, const char* name) {
    ClassData c;
    u64 info = ClassInfo(object);
    for (int depth = 0; info && depth < 32 && Read(info + addr::Dti::kName, c); ++depth, info = Plausible(c.parent) ? c.parent : 0)
        if (IsNamed(c, name)) return true;
    return false;
}

std::uint64_t FindClass(const char* name) {
    ClassData c;
    u64 info = Ptr(Exe() + addr::kDtiHashTable + (addr::Dti::IdOf(name) & 0xFF) * 8ull);
    for (int i = 0; info && i < 2000 && Read(info + addr::Dti::kName, c); ++i, info = Plausible(c.sameHash) ? c.sameHash : 0)
        if (IsNamed(c, name)) return info;
    return 0;
}

// ---------- messages ----------
bool ChatMessage(const char* utf8, bool important) {
    static void* function;
    static bool looked;
    if (!looked) function = GameCode(addr::kChatMessage, "chat line");
    looked = true;
    constexpr std::size_t kMost = 383;                   // the game cuts there, also in the middle of a character
    constexpr u64 kWaiting = 0x28A20;                    // lines that wait, at most 64
    if (!function || !utf8 || !*utf8) return false;
    const u64 chat = Singleton(addr::kSChatPtr);
    u64 table, waiting;
    // the game's function also looks into sMhGUI, without a check
    if (!chat || !Read(chat, table) || table != Exe() + addr::ksChatTable || !Read(chat + kWaiting, waiting) || waiting > 64 || !Singleton(addr::kSMhGUIPtr))
        return false;
    char text[kMost + 1];
    std::size_t n = strnlen(utf8, kMost + 1);
    if (n > kMost) {
        n = kMost;
        while (n && (utf8[n] & 0xC0) == 0x80) --n;
    }
    std::memcpy(text, utf8, n);
    text[n] = 0;
    reinterpret_cast<void (*)(u64, const char*, float, u32, u8)>(function)(chat, text, 0.0f, 0, important ? 1 : 0);
    return true;
}

}  // namespace lwy
