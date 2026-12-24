// Monsters Target Only You (TargetOnlyYou), the version for Stracker's Loader.
//
// Every monster keeps a hate meter (0 to 1000) for each hunter and companion and mostly goes for the one with the most hate. Damage builds
// it up, and the Provoker skill doubles what your damage adds. This mod multiplies the effect of the skill (30 by default: 2 x 30 = 60 times
// the hate of the same damage without the skill), so your meter fills after a few hits. With KeepHate it then stays full.
//
// Three hooks:
//   - The function that turns the damage of a slot into hate. When the slot is the own hunter and Provoker is active, the damage given to it
//     is multiplied; the game does the rest. The damage to the monster and the skill data stay as they are. The skill's value is read at
//     every call, and the whole effect is always the normal game's x2 times Multiplier: a mod that changed the skill data does not add up.
//   - KeepHate, the function that adds to a meter or takes from it. The normal game takes 20 to 250 with every attack that the monster
//     starts at you and a little all the time while it does not see you. For the own hunter these falls are left out. A monster takes one of
//     all those with a full meter at random, so while yours is full, the meters of the others stop at 999 on that monster.
//   - KeepHate, the function that sets everybody to 500 or 550 when a monster finds its enemies again after it had lost them. When yours was
//     higher, it is put back. This is the only game value that the mod writes itself.
//
// Left alone: a hunter who has fainted (the hate falls as always until you stand again), a hunter whom the monster does not have in its
// table, a monster that is set up anew. Nothing has to be put back when the mod is switched off: the hate then goes down as it always does.
//
// With other hunters: the game works out the hate only on the PC that runs the monster, usually the host's. As a guest the mod does nothing.
// Other hunters, Palicoes and other companions keep the game's own values, except for the last point before full (see above).
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using i16 = std::int16_t;
using i32 = std::int32_t;
using u8 = std::uint8_t;
using u64 = std::uint64_t;

// ---------- the game's code ----------
// Whole functions are compared: also the places of the data and of the other functions that they use are then the expected ones.
struct Function { const char* name; u64 rva; int size; u64 sum; };            // sum: FNV-1a, 64 bits, of the first "size" bytes

constexpr Function kHateGain{"hate from damage", 0x1CA6A40, 189, 0xC9140B58F54A37FC};          // void(monster, slot, damage, damage)
constexpr Function kLookUps[] = {
    {"hunter in a slot", 0x1B42430, 101, 0xB8D7E27794D6739C}, {"kind of slot", 0x1B0DEE0, 18, 0x60343358EF5FFE69},
    {"value of a skill", 0x1922240, 74, 0x7E874176663204EB},  {"row of an active skill", 0x12F80F0, 14, 0xBBDCFF0A09DC4350},
    {"data of a skill row", 0x462700, 29, 0x9C977F53CB24A31A},
};
constexpr Function kAddHate{"change of the hate", 0x1680E90, 43, 0x53743CDE0DA15A80};          // void(table, slot, amount), keeps it in 0..1000
constexpr Function kStartAnew{"hate started anew", 0x1BB3D20, 165, 0x58CAFBA9FE66AFF9};        // void(AI of the monster)
constexpr Function kMonsterOf{"monster of an AI", 0xA16D00, 21, 0xEE69CAF4063ABAD4};
constexpr u64 kOne = 0x2E4FE58, kHundredth = 0x2F0F354;      // floats: the hate's factor without the skill, the unit of skill values

constexpr unsigned char kHateGainStart[16] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48};
constexpr unsigned char kAddHateStart[16] = {0x48, 0x63, 0xC2, 0x0F, 0x57, 0xC0, 0x48, 0x6B, 0xD0, 0x58, 0xF3, 0x0F, 0x58, 0x54, 0x0A, 0x38};
constexpr unsigned char kStartAnewStart[16] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57};

// ---------- the game's data ----------
constexpr u64 kNetwork = 0x51C46B8, kSlotKind = 0x549BC;                      // which of the two slot numbers of a hunter counts now
constexpr u64 kSkillTable = 0x5012048, kRowCount = 0xB8, kRows = 0xC8;
constexpr u64 kHunterFlags = 0x60, kActiveSkills = 0x126D8, kActiveRow = 0x84, kActiveSize = 0x18;
constexpr int kProvoker = 184;                                                // number of the skill
constexpr int kNormalValue = 200;                                             // of Provoker in the normal game, in hundredths
constexpr u64 kHateTable = 0x12298, kSlotSize = 0x58, kInUse = 0x18, kMeter = 0x38;            // in the monster; 0-3 hunters, 4-7 companions
constexpr int kHunters = 4, kSlots = 8;
constexpr float kFull = 1000.0f, kJustNotFull = 999.0f;
constexpr double kStillAlive = 2.0;      // seconds without a frame after which the hooks only pass the calls on

void State(char* to, int size, bool ja);
void KeepState(char* to, int size, bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "Multiplier", .kind = Kind::Float, .value = 30, .low = 1, .high = 100, .step = 1,
     .en = "Provoker strength", .ja = "陽動攻撃の強さ",
     .helpEn = "How many times stronger Provoker is than in the normal game, where it gives 2 times the hate. "
               "x30: your damage builds up 60 times the hate. x1: as in the normal game.",
     .helpJa = "陽動攻撃の効き目を、元のゲームの何倍にするかです。元のゲームの陽動攻撃は 2 倍なので、30 倍なら、"
               "ダメージで溜まる敵視がスキルなしの 60 倍になります。1 倍なら元のままです。",
     .formatEn = "x%.4g", .formatJa = "x%.4g"},
    {.section = "Settings", .key = "KeepHate", .value = 1, .en = "Hate never goes down", .ja = "敵視が下がらない",
     .helpEn = "What you built up stays, except while you have fainted. While yours is full, everyone else's stops just below full.",
     .helpJa = "溜まった自分の敵視が、力尽きている間のほかは下がりません。満タンの間、ほかのハンターやオトモの敵視は、その手前で止まります。"},
    {.section = "Settings", .key = "KeepState", .kind = Kind::Status, .status = KeepState},
};
Setting &gEnabledSetting = gSettings[0], &gMultiplierSetting = gSettings[2], &gKeepSetting = gSettings[3];

// ---------- what the hooks and the menu read: written in the game's thread ----------
std::atomic<bool> gReady{false}, gEnabled{false}, gKeepWanted{false};
std::atomic<const char*> gKeepOff{nullptr};      // why the hate cannot be kept; null = it can
std::atomic<float> gMultiplier{1.0f};
std::atomic<double> gLastTick{-100.0};
std::atomic<u64> gMe{0};                         // the own hunter; only compared
std::atomic<int> gKeepSlot{-1};                  // the slot whose hate is kept, -1 = none
std::atomic<int> gWorked{0};                     // hate gains of the own hunter with the skill, since the game was started
enum Seen { NoHunter, NotReadable, NoProvoker, WithProvoker };
std::atomic<int> gSeen{NoHunter}, gSkillValue{0};

bool FramesGoOn() { return Seconds() - gLastTick.load(std::memory_order_relaxed) < kStillAlive; }

// ---------- look-ups ----------
template <class T> T Get(u64 address) {          // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

// The hunter that the game would take for this slot, 0 = none.
u64 HunterInSlot(int slot) {
    const u64 players = Singleton(addr::kSPlayerPtr), network = Singleton(kNetwork);
    i32 kind;
    if (!players || !network || !Read(network + kSlotKind, kind) || (kind != 0 && kind != 1)) return 0;
    for (u64 i = 0; i < addr::Players::kPlaces; ++i) {
        const u64 place = players + addr::Players::kFirst + i * addr::Players::kPlaceSize;
        i32 numbers[2];
        if (!Read(place + addr::Players::kPlaceSlots, numbers)) return 0;
        if (numbers[kind] == slot) return Ptr(place + addr::Players::kPlaceUnit);
    }
    return 0;
}

int SlotOf(u64 hunter) {
    for (int slot = 0; hunter && slot < kHunters; ++slot) if (HunterInSlot(slot) == hunter) return slot;
    return -1;
}

struct Skill { int row = 0, level = 0, value = 0; };         // row 0 = not active; value in hundredths

// Provoker as the game reads it. false = it cannot be read or does not look as expected.
bool ReadProvoker(u64 hunter, Skill& s) {
    s = {};
    const u64 active = Get<u8>(hunter + kHunterFlags) & 1 ? Ptr(hunter + kActiveSkills) : 0;
    i32 row, count;
    if (!active || !Read(active + kActiveRow + kProvoker * kActiveSize, row)) return false;
    if (row == 0) return true;
    const u64 table = Singleton(kSkillTable);
    if (!table || row < 0 || !Read(table + kRowCount, count) || row >= count) return false;
    const u64 rows = Ptr(table + kRows), data = rows ? Ptr(rows + static_cast<u64>(row) * 8) : 0;
    if (!data) return false;
    const int number = Get<i16>(data + 8), level = Get<u8>(data + 0xA), value = Get<i16>(data + 0x24);
    if (number != kProvoker || level < 1 || value <= 0) return false;
    s = {row, level, value};
    return true;
}

bool Standing(u64 hunter) {
    const u64 body = Ptr(hunter + addr::Hunter::kHealth);
    float health;
    return body && Read(body + 0x64, health) && std::isfinite(health) && health > 0;
}

bool ReadMeter(u64 table, int slot, float& hate) {
    return slot >= 0 && slot < kSlots && Read(table + static_cast<u64>(slot) * kSlotSize + kMeter, hate) && std::isfinite(hate);
}

bool InUse(u64 table, int slot) { return Get<u8>(table + static_cast<u64>(slot) * kSlotSize + kInUse) != 0; }

// What the damage is multiplied by. The game itself multiplies the hate by value / 100.
float Factor(float multiplier, int value) { return static_cast<float>(static_cast<double>(kNormalValue) * multiplier / value); }

// ---------- notes of the hooks for the log, written there by the next look. Only kept while the log is on ----------
enum Count { Boosted, SameValue, NoSkill, OtherHunter, Companion, WhileOff, Unreadable, Falls, LargeFalls, PutBack, HeldBelow, kCounts };
std::atomic<int> gCounts[kCounts];
std::atomic<long long> gFallSum{0};              // the points that were kept, in thousandths
struct Note {
    Count what;
    u64 monster;
    float before, after;                         // the meter; LargeFalls: the fall, the meter
    float damage = 0, factor = 1, plain = -1;    // plain: the hate of this damage without the skill, < 0 = unknown
    int value = 0;
    bool meter = false;
};
constexpr int kMaxWaiting = 64;
constexpr float kLargeFall = 10.0f;              // the slow falls are only counted
SRWLOCK gNotesLock = SRWLOCK_INIT;               // for the next two
Note gWaiting[kMaxWaiting];
int gWaitingCount;

bool Logging() { return gDetail.load(std::memory_order_relaxed); }

void Add(Count what) {
    if (Logging()) gCounts[what].fetch_add(1, std::memory_order_relaxed);
}

void Keep(const Note& n) {
    AcquireSRWLockExclusive(&gNotesLock);
    if (gWaitingCount < kMaxWaiting) gWaiting[gWaitingCount++] = n;
    ReleaseSRWLockExclusive(&gNotesLock);
}

// damage / the monster's full health x a value of the monster
float PlainHate(u64 monster, float damage) {
    const u64 health = Ptr(monster + addr::Monster::kHealth), data = Ptr(monster + 0x89E0), file = data ? Ptr(data + 0x160) : 0;
    const float most = health ? Get<float>(health + 0x60) : 0;
    return file && most > 0 ? damage / most * Get<float>(file + 0x5A8) : -1.0f;
}

// Only what was really kept counts: the game never goes below 0, and it also lets a meter fall that is at 0 already.
void NoteFall(u64 table, int slot, float amount) {
    float now = 0;
    if (!std::isfinite(amount) || !ReadMeter(table, slot, now) || !(now > 0)) return;
    const float kept = std::min(-amount, now);
    Add(Falls);
    gFallSum.fetch_add(static_cast<long long>(static_cast<double>(kept) * 1000.0), std::memory_order_relaxed);
    if (kept < kLargeFall) return;
    Add(LargeFalls);
    Keep({LargeFalls, table - kHateTable, amount, now});
}

// ---------- the hooks (any thread of the game) ----------
using HateGainFn = void (*)(u64 monster, int slot, float a, float b);
using AddHateFn = void (*)(u64 table, int slot, float amount);
using StartAnewFn = void (*)(u64 ai);
HateGainFn gHateGain;
AddHateFn gAddHate;
StartAnewFn gStartAnew;

// Whose damage this is, and what it is multiplied by.
Count Judge(int slot, float a, float b, float& factor, Skill& skill) {
    if (!gReady.load(std::memory_order_acquire) || !gEnabled.load(std::memory_order_relaxed) || !FramesGoOn()) return WhileOff;
    if (slot < 0 || slot >= kHunters) return Companion;
    const u64 me = gMe.load(std::memory_order_relaxed), hunter = me ? HunterInSlot(slot) : 0;
    if (!hunter || !std::isfinite(a) || !std::isfinite(b)) return Unreadable;
    if (hunter != me) return OtherHunter;
    if (!ReadProvoker(hunter, skill)) return Unreadable;
    if (skill.row == 0) return NoSkill;
    const float f = Factor(gMultiplier.load(std::memory_order_relaxed), skill.value);
    if (!std::isfinite(a * f) || !std::isfinite(b * f)) return SameValue;
    factor = f;
    return f == 1.0f ? SameValue : Boosted;
}

// Called for each slot that did damage to a monster. The game only uses the sum of the two numbers.
void OnHateGain(u64 monster, int slot, float a, float b) {
    float factor = 1.0f, before = 0, after = 0;
    Skill skill;
    const Count what = Judge(slot, a, b, factor, skill);
    const bool log = Logging(), known = log && ReadMeter(monster + kHateTable, slot, before);
    gHateGain(monster, slot, a * factor, b * factor);
    if (what == Boosted || what == SameValue) gWorked.fetch_add(1, std::memory_order_relaxed);
    if (!log) return;
    Add(what);
    if (what > NoSkill) return;
    const bool meter = known && ReadMeter(monster + kHateTable, slot, after);
    Keep({what, monster, before, after, a + b, factor, PlainHate(monster, a + b), what == NoSkill ? 100 : skill.value, meter});
}

// The switches count at once; the skill, the slot and whether the hunter is standing are at most 0.1 s old.
int KeepSlotNow() {
    const int slot = gKeepSlot.load(std::memory_order_relaxed);
    return slot >= 0 && gReady.load(std::memory_order_acquire) && gEnabled.load(std::memory_order_relaxed) &&
           gKeepWanted.load(std::memory_order_relaxed) && FramesGoOn() ? slot : -1;
}

// A meter of the table that the game is about to change, so it can be read directly: this runs many times per frame.
float MeterOf(u64 table, int slot) {
    return *reinterpret_cast<const volatile float*>(table + static_cast<u64>(slot) * kSlotSize + kMeter);
}

void OnAddHate(u64 table, int slot, float amount) {
    const int mine = slot >= 0 && slot < kSlots ? KeepSlotNow() : -1;
    if (mine >= 0 && slot == mine) {
        if (amount < 0) {                        // the fall is left out, the meter stays as it is
            if (Logging()) NoteFall(table, slot, amount);
            return;
        }
    } else if (mine >= 0) {
        const float my = MeterOf(table, mine), room = kJustNotFull - MeterOf(table, slot);
        if (std::isfinite(my) && my >= kFull && std::isfinite(room) && amount > room) {
            amount = room;
            Add(HeldBelow);
        }
    }
    gAddHate(table, slot, amount);
}

void OnStartAnew(u64 ai) {
    const int mine = KeepSlotNow();
    const u64 monster = mine >= 0 ? Ptr(ai + addr::Enemies::kAiMonster) : 0, table = monster + kHateTable;
    float before = 0, after = 0;
    const bool known = monster && Ptr(monster + addr::Monster::kAi) == ai && ReadMeter(table, mine, before);
    gStartAnew(ai);
    if (!known || !InUse(table, mine) || !ReadMeter(table, mine, after) || !(after < before)) return;
    if (!Write(table + static_cast<u64>(mine) * kSlotSize + kMeter, std::clamp(before, 0.0f, kFull)) || !Logging()) return;
    Add(PutBack);
    Keep({PutBack, monster, before, after});
}

// ---------- the log: what happened to the meters and whom the monsters go for. It only reads ----------
enum Line { GainLine, KeepLine, RunsLine, TargetLine, MeterLine, FellLine, kLines };
constexpr const char* kLineNames[] = {"GAIN", "KEEP", "RUNS", "TARGET", "METER", "FELL"};
constexpr int kMostLines[] = {400, 600, 200, 600, 3000, 200};                 // per quest
static_assert(std::size(kLineNames) == kLines && std::size(kMostLines) == kLines);
int gLines[kLines];
int gAsExpected, gNotExpected, gFullAfter;       // gains of the own hunter: the meter afterwards

struct Watch {                                   // one monster, looked at twice a second
    u64 monster = 0, ai = 0, target = 0;
    int type = -1, runBy = -2;
    bool keptLast = false;
    float myLast = 0, myMost = 0;
    double nextMeter = 0;
    int looks = 0, onMe = 0, onHunter = 0, onCompanion = 0, onOther = 0, full = 0, fullOnMe = 0, fullOnOther = 0, otherFullToo = 0, fell = 0;
};
constexpr int kMaxWatched = 64;
Watch gWatched[kMaxWatched];
int gWatchedCount;
bool gLogWasOn;
double gNextProof, gNextSummary;
char gSkillLine[200], gKeepLine[200], gSessionLine[100];
QuestWatch gQuestWatch;

bool Room(Line line) {
    const int n = ++gLines[line];
    if (n == kMostLines[line] + 1) Detail("(no more %s lines until the next quest)", kLineNames[line]);
    return n <= kMostLines[line];
}

struct Name {
    char text[40];
    Name(int type, u64 monster) { std::snprintf(text, sizeof text, "monster %d #%05X", type, static_cast<unsigned>(monster >> 4 & 0xFFFFF)); }
};

void WriteNotes() {
    Note now[kMaxWaiting];
    AcquireSRWLockExclusive(&gNotesLock);
    const int count = gWaitingCount;
    std::copy_n(gWaiting, count, now);
    gWaitingCount = 0;
    ReleaseSRWLockExclusive(&gNotesLock);
    for (int i = 0; i < count; ++i) {
        const Note& n = now[i];
        const Name name(MonsterType(n.monster), n.monster);
        if (n.what == LargeFalls) {
            if (Room(KeepLine)) Detail("KEEP %s: a fall of %.5g was left out, my hate stays %.5g", name.text, -n.before, n.after);
        } else if (n.what == PutBack) {
            if (Room(KeepLine))
                Detail("KEEP %s: it found its enemies again and the game set my hate to %.5g; put back to %.5g", name.text, n.after, n.before);
        } else {
            const float expected = n.plain * n.factor * static_cast<float>(n.value) / 100.0f, added = n.after - n.before;
            const bool check = n.meter && n.plain >= 0, right = std::fabs(added - expected) <= 0.01f + 0.02f * expected;
            if (check) ++(n.after >= kFull ? gFullAfter : right ? gAsExpected : gNotExpected);
            if (Room(GainLine))
                Detail("GAIN mine%s: %s, damage %.5g x %.5g, skill value %d, meter %.5g -> %.5g (added %.5g, expected %.5g, without the skill "
                       "%.5g)",
                       n.what == NoSkill ? " without the skill" : "", name.text, n.damage, n.factor, n.value, n.before, n.after, added, expected,
                       n.plain);
        }
    }
}

void Summary(const char* when) {
    if (!Logging()) return;
    WriteNotes();
    const auto c = [](Count what) { return gCounts[what].load(std::memory_order_relaxed); };
    Detail("SUMMARY (%s), since the log is on | my hate gains multiplied: %d, with factor 1: %d, without the skill: %d | left alone: "
           "other hunters %d, companions %d, while off %d, not readable %d | my meter afterwards: as expected %d, not as expected %d, full %d",
           when, c(Boosted), c(SameValue), c(NoSkill), c(OtherHunter), c(Companion), c(WhileOff), c(Unreadable), gAsExpected, gNotExpected,
           gFullAfter);
    Detail("SUMMARY keeping | falls of my hate left out: %d (%d of 10 points or more), together %.1f points kept | put back: %d | "
           "others stopped just below full: %d", c(Falls), c(LargeFalls),
           static_cast<double>(gFallSum.load(std::memory_order_relaxed)) / 1000.0, c(PutBack), c(HeldBelow));
    for (int i = 0; i < gWatchedCount; ++i) {
        const Watch& w = gWatched[i];
        Detail("SUMMARY %s | looks: %d, after me %d, other hunters %d, companions %d, something else %d | my highest meter %.5g, full in %d looks; "
               "while full and kept: after me %d, after others %d, somebody else full too %d | my hate fell although kept: %d",
               Name(w.type, w.monster).text, w.looks, w.onMe, w.onHunter, w.onCompanion, w.onOther, w.myMost, w.full, w.fullOnMe, w.fullOnOther,
               w.otherFullToo, w.fell);
    }
}

void FollowQuest() {
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        const char* what = nullptr;
        if (e == QuestEvent::Entered) what = "entered";
        if (e == QuestEvent::GoalReached) what = "goal reached";
        if (e == QuestEvent::Failed) what = "failed";
        if (e == QuestEvent::Abandoned) what = "abandoned";
        if (e == QuestEvent::Returned) what = "returned";
        if (e == QuestEvent::Left) what = "left";
        if (!what) continue;
        Detail("QUEST %d %s", gQuestWatch.id, what);
        if (e != QuestEvent::Entered) {
            Summary(what);
            continue;
        }
        gWatchedCount = 0;
        std::fill(std::begin(gLines), std::end(gLines), 0);
    }
}

struct Session { bool readable = false, on = false; int me = -1; };          // with others; which member of it this PC is

Session ReadSession() {
    Session s;
    const u64 network = Singleton(kNetwork);
    if (!network) return s;
    u64 a = Ptr(network + 0x258), b = Ptr(network + 0x260);
    a = a ? Ptr(a + 0x10) : 0;
    b = b ? Ptr(b + 0x10) : 0;
    u8 first = 0, second = 0;
    s.readable = !a || !b || (Read(a + 0xBFF0, first) && Read(b + 0xBFF0, second) && Read(a + 0xBFEC, s.me));
    s.on = s.readable && (first & second & 1);
    return s;
}

int CompanionSlot(u64 unit) {                    // 4..7, -1 = it is none
    i32 number;
    return Get<i32>(unit + 0x60) & 0x4000 && Read(unit + 0xA240, number) && number >= 0 && number < 4 ? number + 4 : -1;
}

Watch& Watched(u64 monster, u64 ai, int type) {      // another monster at the same address gets a new one
    for (int i = 0; i < gWatchedCount; ++i)
        if (Watch& w = gWatched[i]; w.monster == monster && w.ai == ai && w.type == type) return w;
    if (gWatchedCount == kMaxWatched) gWatchedCount = 0;
    Watch& w = gWatched[gWatchedCount++];
    w = {};
    w.monster = monster;
    w.ai = ai;
    w.type = type;
    return w;
}

void LookAtMonster(double now, u64 monster, u64 me, int mySlot, const Session& session) {
    const u64 ai = Ptr(monster + addr::Monster::kAi), table = monster + kHateTable;
    i32 runBy;
    if (!ai || Ptr(ai + addr::Enemies::kAiMonster) != monster || !Read(ai + 0x1D6B4, runBy)) return;
    const u64 aim = Ptr(ai + 0xAA8), target = aim ? Ptr(aim + 0x5D0) : 0;
    float hate[kSlots];
    char meters[200] = "";
    int highest = -1, length = 0;
    bool otherFull = false;
    for (int i = 0; i < kSlots; ++i) {
        if (!ReadMeter(table, i, hate[i])) hate[i] = 0;
        if (hate[i] > 0 && (highest < 0 || hate[i] > hate[highest])) highest = i;
        otherFull |= i != mySlot && hate[i] >= kFull;
        if (hate[i] > 0 || InUse(table, i))
            length += std::snprintf(meters + length, sizeof meters - static_cast<std::size_t>(length), " %d%s:%.5g", i,
                                    i == mySlot ? "(me)" : "", hate[i]);
    }
    if (highest < 0 && !target) return;          // nothing going on between this monster and anyone

    Watch& w = Watched(monster, ai, MonsterType(monster));
    const Name name(w.type, monster);
    if (!session.on) runBy = session.me;         // alone: this PC runs all of them
    if (session.readable && runBy != w.runBy) {
        w.runBy = runBy;
        if (Room(RunsLine)) {
            if (session.on) Detail("RUNS %s: %s (member %d)", name.text, runBy == session.me ? "this PC" : "another PC", runBy);
            else Detail("RUNS %s: this PC", name.text);
        }
    }

    const float mine = mySlot >= 0 ? hate[mySlot] : 0;
    const bool kept = mySlot >= 0 && KeepSlotNow() == mySlot;
    if (kept && w.keptLast && mine < w.myLast - 0.01f) {
        ++w.fell;
        if (Room(FellLine))
            Detail("FELL %s: my hate %.5g -> %.5g although it is kept; I am %sin its table", name.text, w.myLast, mine,
                   InUse(table, mySlot) ? "" : "NOT ");
    }
    w.keptLast = kept;
    w.myLast = mine;
    w.myMost = std::max(w.myMost, mine);
    ++w.looks;
    if (mine >= kFull) {
        ++w.full;
        if (kept) {
            w.otherFullToo += otherFull;
            if (target) ++(target == me ? w.fullOnMe : w.fullOnOther);
        }
    }

    const bool other = target && target != me;
    const int hunter = other ? SlotOf(target) : -1, companion = other && hunter < 0 ? CompanionSlot(target) : -1;
    char who[32] = "nobody";
    if (target == me) std::snprintf(who, sizeof who, "ME");
    else if (hunter >= 0) std::snprintf(who, sizeof who, "hunter in slot %d", hunter);
    else if (companion >= 0) std::snprintf(who, sizeof who, "companion in slot %d", companion);
    else if (target) std::snprintf(who, sizeof who, "something else");
    if (target) ++(target == me ? w.onMe : hunter >= 0 ? w.onHunter : companion >= 0 ? w.onCompanion : w.onOther);
    if (target != w.target && target && Room(TargetLine)) Detail("TARGET %s: %s; hate%s", name.text, who, meters);
    w.target = target;
    if (highest >= 0 && now >= w.nextMeter) {
        w.nextMeter = now + 5;
        if (Room(MeterLine)) Detail("METER %s: after %s; hate%s; mine is %s", name.text, who, meters, kept ? "kept" : "not kept");
    }
}

template <std::size_t N> void OnChange(char (&last)[N], const char* line) {
    if (!std::strcmp(last, line)) return;
    std::snprintf(last, N, "%s", line);
    Detail("%s", line);
}

void Proof(double now, u64 me, const Skill& skill, bool standing) {
    char line[200];
    const int seen = gSeen.load(std::memory_order_relaxed);
    const double multiplier = gMultiplier.load(std::memory_order_relaxed);
    if (seen == WithProvoker)
        std::snprintf(line, sizeof line, "SKILL Provoker level %d, value %d (normal game: %d) x %.5g; enabled %d, multiplier %.5g",
                      skill.level, skill.value, kNormalValue, Factor(static_cast<float>(multiplier), skill.value), gEnabledSetting.On(), multiplier);
    else
        std::snprintf(line, sizeof line, "SKILL %s; enabled %d, multiplier %.5g",
                      seen == NoHunter ? "no hunter" : seen == NotReadable ? "not readable" : "Provoker is not active", gEnabledSetting.On(),
                      multiplier);
    OnChange(gSkillLine, line);

    const int kept = KeepSlotNow();
    const char* off = gKeepOff.load(std::memory_order_relaxed);
    if (!off) off = !gEnabledSetting.On() ? "the mod is switched off" : !gKeepSetting.On() ? "KeepHate is switched off" :
                    seen != WithProvoker ? "no Provoker" : !standing ? "the hunter has fainted" : "my slot is not known";
    if (kept >= 0) std::snprintf(line, sizeof line, "KEEPING on, my slot %d", kept);
    else std::snprintf(line, sizeof line, "KEEPING off: %s", off);
    OnChange(gKeepLine, line);
    if (!me) return;

    const Session session = ReadSession();
    if (session.on) std::snprintf(line, sizeof line, "SESSION on, this PC is member %d", session.me);
    else std::snprintf(line, sizeof line, "SESSION %s", session.readable ? "off (alone)" : "not readable");
    OnChange(gSessionLine, line);
    u64 monsters[addr::Enemies::kListSize];
    const int count = Monsters(monsters, static_cast<int>(std::size(monsters))), mySlot = SlotOf(me);
    for (int i = 0; i < count; ++i) LookAtMonster(now, monsters[i], me, mySlot, session);
    if (now < gNextSummary) return;
    gNextSummary = now + 300;
    Summary("5 minutes");
}

void ForgetLog() {                               // the log was switched on: it starts anew
    AcquireSRWLockExclusive(&gNotesLock);
    gWaitingCount = 0;
    ReleaseSRWLockExclusive(&gNotesLock);
    gSkillLine[0] = gKeepLine[0] = gSessionLine[0] = 0;
    gWatchedCount = 0;
    gQuestWatch = {};
    std::fill(std::begin(gLines), std::end(gLines), 0);
    gNextProof = 0;
    gNextSummary = Seconds() + 300;
}

// ---------- the game's thread ----------
double gNextLook;

void Tick() {
    const double now = Seconds();
    gLastTick.store(now, std::memory_order_relaxed);
    const bool log = Logging();
    if (log && !gLogWasOn) ForgetLog();
    gLogWasOn = log;
    if (log) FollowQuest();
    if (now < gNextLook) return;
    gNextLook = now + 0.1;

    const u64 me = MainPlayer();
    Skill skill;
    const bool read = me && ReadProvoker(me, skill), standing = me && Standing(me);
    gMe.store(me, std::memory_order_relaxed);
    gSeen.store(!me ? NoHunter : !read ? NotReadable : skill.row == 0 ? NoProvoker : WithProvoker, std::memory_order_relaxed);
    gSkillValue.store(skill.value, std::memory_order_relaxed);
    gKeepSlot.store(!gKeepOff.load(std::memory_order_relaxed) && skill.row != 0 && standing ? SlotOf(me) : -1, std::memory_order_relaxed);
    if (!log) return;
    WriteNotes();
    if (now < gNextProof) return;
    gNextProof = now + 0.5;
    Proof(now, me, skill, standing);
}

// The reason why a function cannot be used, or null.
const char* WhyNot(const Function& f) {
    unsigned char now[256] = {};
    u64 sum = 0xCBF29CE484222325;
    if (Read(Exe() + f.rva, now, static_cast<std::size_t>(f.size)))
        for (int i = 0; i < f.size; ++i) sum = (sum ^ now[i]) * 0x100000001B3;
    if (sum == f.sum) return nullptr;
    const bool jump = now[0] == 0xE9 || now[0] == 0xFF;
    Log("the game's function at exe+0x%llX (%s) is not the expected one%s", static_cast<unsigned long long>(f.rva), f.name,
        jump ? ": another mod has a hook on it" : "");
    return jump ? "another mod changes the same function of the game" : "the game's code is not as expected";
}

HookRequest Hook(const Function& f, const unsigned char (&start)[16], int cut, void* detour, void** original) {
    HookRequest r{{Exe() + f.rva, {}, cut}, detour, original, f.name, HookState::Busy};
    std::memcpy(r.spot.start, start, sizeof start);
    return r;
}

bool Start() {
    const char* bad = WhyNot(kHateGain);
    for (const Function& f : kLookUps) if (!bad) bad = WhyNot(f);
    if (!bad && (Get<float>(Exe() + kOne) != 1.0f || Get<float>(Exe() + kHundredth) != 0.01f)) bad = "the game's numbers are not as expected";
    // a problem with the functions for KeepHate only switches KeepHate off
    const char* keepOff = bad;
    for (const Function& f : {kAddHate, kStartAnew, kMonsterOf}) if (!keepOff) keepOff = WhyNot(f);

    if (!bad) {
        HookRequest hooks[] = {Hook(kHateGain, kHateGainStart, 5, reinterpret_cast<void*>(&OnHateGain), reinterpret_cast<void**>(&gHateGain)),
                               Hook(kAddHate, kAddHateStart, 6, reinterpret_cast<void*>(&OnAddHate), reinterpret_cast<void**>(&gAddHate)),
                               Hook(kStartAnew, kStartAnewStart, 5, reinterpret_cast<void*>(&OnStartAnew), reinterpret_cast<void**>(&gStartAnew))};
        if (!keepOff && !InstallHooks(hooks, 3)) keepOff = "the hook could not be set";
        if (keepOff && !InstallHooks(hooks, 1)) bad = "the hook could not be set";
    }
    if (bad) {
        StopWorking(bad);
        return false;
    }
    if (keepOff) Log("KeepHate is not possible: %s. The rest works.", keepOff);
    gKeepOff.store(keepOff, std::memory_order_relaxed);
    gReady.store(true, std::memory_order_release);
    return true;
}

void Stop() {                                    // the hooks then only pass the calls on
    gReady.store(false, std::memory_order_release);
    gKeepSlot.store(-1, std::memory_order_relaxed);
    Summary("stopped");
}

void Changed() {
    gEnabled.store(gEnabledSetting.On(), std::memory_order_relaxed);
    gMultiplier.store(gMultiplierSetting.F(), std::memory_order_relaxed);
    gKeepWanted.store(gKeepSetting.On(), std::memory_order_relaxed);
}

// The lines in the menu. The page itself says it when the mod is switched off or does not work.
void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    const int seen = gSeen.load(std::memory_order_relaxed), worked = gWorked.load(std::memory_order_relaxed);
    const bool other = gSkillValue.load(std::memory_order_relaxed) != kNormalValue;            // another mod changed the skill data
    // when it cannot work the menu says that by itself
    if (!gReady.load(std::memory_order_relaxed) || !gEnabled.load(std::memory_order_relaxed)) std::snprintf(to, n, "%s", "");
    else if (seen == NoHunter) std::snprintf(to, n, "%s", ja ? "ハンターが出ると働きます。" : "Waiting for your hunter.");
    else if (seen == NotReadable)
        std::snprintf(to, n, "%s", ja ? "スキルを読めないので、何も変わりません。" : "Your skills cannot be read, so nothing changes.");
    else if (seen == NoProvoker)
        std::snprintf(to, n, "%s", ja ? "スキルの陽動攻撃が付いていないので、何も変わりません。" : "The skill Provoker is not equipped, so nothing changes.");
    else if (ja)
        std::snprintf(to, n, "陽動攻撃が付いています。%d 回働きました。ゲームを始めてからの回数です。一人のとき、または自分がクエストのホストのときに働きます。%s",
                      worked, other ? "ほかの MOD もこのスキルを変えていますが、二重には掛けません。" : "");
    else
        std::snprintf(to, n, "Provoker is active, worked %d time%s. Counted since the game started. "
                      "It works when you play alone or host the quest.%s",
                      worked, worked == 1 ? "" : "s", other ? " Another mod changes this skill too; the two are not multiplied." : "");
}

void KeepState(char* to, int size, bool ja) {
    const char* off = gKeepOff.load(std::memory_order_relaxed);
    std::snprintf(to, static_cast<std::size_t>(size), "%s%s", !off ? "" : ja ? LWY_WARN "いまは使えません：" : LWY_WARN "Not possible now: ",
                  off ? off : "");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "TargetOnlyYou", .version = MOD_VERSION, .splDll = "TargetOnlyYou.dll",
    .titleEn = "Monsters Target Only You", .titleJa = "自分だけ狙われる",
    .aboutEn = "With the Provoker skill, monsters go for you and stay on you.",
    .aboutJa = "スキルの陽動攻撃を付けると、モンスターが自分を狙い続けます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
