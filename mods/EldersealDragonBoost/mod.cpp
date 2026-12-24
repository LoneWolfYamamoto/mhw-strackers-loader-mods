// Elderseal Dragon Boost (EldersealDragonBoost), the version for Stracker's Loader.
//
// Your weapon's dragon element damage is multiplied by its elderseal level: low x1.2, average x1.3, high x1.4 (each 1 to 2).
//
// The game computes the element part of every hit in one function (exe+0x1F50CE0) and writes it into the record of that hit. The hook lets
// the game's function run first and then multiplies the number in the record, only when
//   - the attacker is the own hunter and the element is dragon,
//   - the weapon in hand has elderseal, and the game counts elderseal for this hit or it is a bowgun's dragon ammo,
//   - the function wrote a new number in this very call,
//   - the hunter is in a quest, on an expedition or in the Guiding Lands.
// Elderseal itself is only read. The record is made new for every hit, so there is nothing to put back.
//
// With other hunters: the function also runs here for the hits of others, of Palicoes and of monsters. They are left alone. When another
// PC runs the monster, the game sends the own hit there with the multiplied number.
#include "../../base/lwy_game.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u64 = std::uint64_t;
using i32 = std::int32_t;

// ---------- the game's code: the same places as the SharpPluginLoader version checks ----------
constexpr u64 kElement = 0x1F50CE0;              // element part of a hit: (attack, 2 numbers, 4 flags, pointer)
constexpr unsigned char kElementStart[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74,
                                           0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x60};
constexpr unsigned char kElementBody[] = {0x48, 0x83, 0xEC, 0x60, 0x48, 0x8B, 0x59, 0x08, 0x48, 0x8B, 0xF9, 0x4C, 0x8B, 0x31,
                                          0x41, 0x0F, 0xB6, 0xE9, 0x0F, 0x29, 0x7C, 0x24, 0x40, 0x0F, 0x28, 0xFA};
// these two prove where the weapon keeps its elderseal level; the second one is a part of the first one's function
constexpr unsigned char kBuildUp[] = {0x40, 0x53, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xF1, 0x49, 0x8B, 0xD9,
                                      0x48, 0x8B, 0x49, 0x08, 0x4D, 0x8B, 0xF8, 0x4C, 0x8B, 0xF2, 0x48, 0x8B, 0xB9, 0xB0, 0x76, 0x00, 0x00};
constexpr unsigned char kLevelRead[] = {0x8B, 0x8F, 0x38, 0x1D, 0x00, 0x00, 0x41, 0xBD, 0x02, 0x00, 0x00, 0x00, 0x41, 0x2B, 0xCC, 0x74};
constexpr int kCut = 5;                          // the hook moves whole instructions from here on

// ---------- the game's data ----------
constexpr u64 kWeaponElderseal = 0x1D38;         // 0 none, 1 low, 2 average, 3 high
constexpr u64 kPart = 0x08, kHitSource = 0x08, kHitRecord = 0xB8;            // attack -> part -> hit -> its source, its record
constexpr u64 kElementKind = 0x38, kDamage = 0x44, kHitElderseal = 0x164;    // the record of a hit
constexpr i32 kDragon = 5, kNoElderseal = 3;     // kHitElderseal: 0 low, 1 average, 2 high, 3 none at this hit
// The element of dragon ammo comes from the ammo, not from the bowgun, so the game writes no elderseal level into such a hit; the level of
// the bowgun is used for it.
constexpr u64 kSourceFlags = 0x60, kShotData = 0x288, kShotKind = 0x3A8;
constexpr i32 kIsShot = 1 << 10, kDragonAmmo = 0x20;
constexpr float kLargestDamage = 100000.0f;

void State(char* to, int size, bool ja);

#define MULTIPLIER(name, normal, english, japanese) \
    {.section = "Settings", .key = name, .kind = Kind::Float, .value = normal, .low = 1, .high = 2, .step = 0.01, .en = english, .ja = japanese, \
     .helpEn = "What dragon damage is multiplied by. x1 changes nothing.", .helpJa = "龍属性ダメージに掛ける倍率です。1 倍なら変わりません。", \
     .formatEn = "x%.3g", .formatJa = "%.3g 倍"}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    MULTIPLIER("LowMultiplier", 1.2, "Low elderseal", "龍封力 小"),
    MULTIPLIER("AverageMultiplier", 1.3, "Average elderseal", "龍封力 中"),
    MULTIPLIER("HighMultiplier", 1.4, "High elderseal", "龍封力 大"),
};
constexpr int kFirstMultiplier = 2;

// ---------- what the hook reads: written in the game's thread ----------
std::atomic<bool> gReady{false}, gEnabled{false}, gInQuest{false};           // gInQuest: also on an expedition and in the Guiding Lands
std::atomic<double> gLastTick{-100.0};
std::atomic<u64> gPlayer{0};
std::atomic<int> gWeaponLevel{0};                                            // elderseal of the weapon in hand, 0..3
std::atomic<float> gMultiplier[3] = {1.0f, 1.0f, 1.0f};
std::atomic<const char*> gOffReason{nullptr};                                // why nothing is done until the game is restarted

bool Active() {
    return gReady.load(std::memory_order_acquire) && gEnabled.load(std::memory_order_relaxed) && gInQuest.load(std::memory_order_relaxed) &&
           Seconds() - gLastTick.load(std::memory_order_relaxed) < 1.0;
}

const char* LevelName(int level) { return level == 0 ? "low" : level == 1 ? "average" : level == 2 ? "high" : "none"; }

// ---------- notes of the hook for the log, written there by the next tick. Only kept while the log is on ----------
enum Count { NotDragon, NoNewNumber, AlreadyDone, WithoutElderseal, BadNumber, NotWritten, kCounts };
constexpr const char* kCountNames[] = {"not dragon", "dragon without a new number", "already multiplied", "dragon without elderseal",
                                       "number not usable", "could not write"};
static_assert(std::size(kCountNames) == kCounts);
struct Boosted { float before, after, multiplier; int level, hitLevel; bool ammo; };
constexpr int kMaxWaiting = 64, kMaxLines = 300;     // lines per quest
std::atomic<int> gCounts[kCounts];
SRWLOCK gNotesLock = SRWLOCK_INIT;                   // for the next ones
Boosted gWaiting[kMaxWaiting];
int gWaitingCount, gHits[3];
double gBefore, gAfter;
int gLines;                                          // game thread

void Add(Count what) {
    if (gDetail.load(std::memory_order_relaxed)) gCounts[what].fetch_add(1, std::memory_order_relaxed);
}

void Note(const Boosted& b) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    AcquireSRWLockExclusive(&gNotesLock);
    ++gHits[b.level];
    gBefore += b.before;
    gAfter += b.after;
    if (gWaitingCount < kMaxWaiting) gWaiting[gWaitingCount++] = b;
    ReleaseSRWLockExclusive(&gNotesLock);
}

void WriteNotes() {
    Boosted now[kMaxWaiting];
    AcquireSRWLockExclusive(&gNotesLock);
    const int n = gWaitingCount;
    std::memcpy(now, gWaiting, static_cast<std::size_t>(n) * sizeof *now);
    gWaitingCount = 0;
    ReleaseSRWLockExclusive(&gNotesLock);
    for (int i = 0; i < n && gLines < kMaxLines; ++i, ++gLines)
        Detail("BOOST dragon %.2f -> %.2f (x%.3g, elderseal %s, level read from the hit: %d%s)", now[i].before, now[i].after, now[i].multiplier,
               LevelName(now[i].level), now[i].hitLevel, now[i].ammo ? ", dragon ammo" : "");
}

void ClearNotes() {
    AcquireSRWLockExclusive(&gNotesLock);
    gWaitingCount = gHits[0] = gHits[1] = gHits[2] = 0;
    gBefore = gAfter = 0;
    ReleaseSRWLockExclusive(&gNotesLock);
    for (std::atomic<int>& c : gCounts) c.store(0, std::memory_order_relaxed);
    gLines = 0;
}

void Summary(int quest, const char* why) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    WriteNotes();
    AcquireSRWLockShared(&gNotesLock);
    const int low = gHits[0], average = gHits[1], high = gHits[2];
    const double before = gBefore, after = gAfter;
    ReleaseSRWLockShared(&gNotesLock);
    char line[400];
    int n = 0;
    for (int i = 0; i < kCounts; ++i)
        n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), "%s%s: %d", i ? ", " : "", kCountNames[i],
                           gCounts[i].load(std::memory_order_relaxed));
    Detail("SUMMARY quest %d, %s | hits boosted: %d (low %d, average %d, high %d), dragon damage %.1f -> %.1f (x%.3f) | your other hits: %s",
           quest, why, low + average + high, low, average, high, before, after, before > 0 ? after / before : 1.0, line);
}

// ---------- the hook (any thread of the game) ----------
// The flags are passed on as whole 8-byte places: the game's function reads only their lowest byte.
using ElementFn = u64 (*)(u64* attack, float a, float b, u64 c, u64 d, u64 e, u64 f, void* g);
ElementFn gElement;
unsigned char gHead[8];                              // the first bytes of the function with this hook in place

// Which bonus this thread wrote last. If the game's function ever calls itself for the same hit, the outer call sees its own hit already
// multiplied and leaves it.
thread_local int tDepth;
thread_local u64 tRecord;
thread_local i32 tValue;

template <class T> T Get(u64 address) {              // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

u64 HitOf(u64 attack) { return Get<u64>(Get<u64>(attack + kPart)); }

u64 RecordOf(u64 attack) {
    const u64 hit = HitOf(attack);
    return hit ? Get<u64>(hit + kHitRecord) : 0;
}

// A shot of dragon ammo whose hit was dragon before the game's function ran. The function then always writes the number anew.
bool IsDragonAmmo(u64 attack, u64 record) {
    if (Get<i32>(record + kElementKind) != kDragon) return false;
    const u64 source = Get<u64>(HitOf(attack) + kHitSource);
    if (!source || !(Get<i32>(source + kSourceFlags) & kIsShot)) return false;
    const u64 data = Get<u64>(source + kShotData);
    return data && Get<i32>(data + kShotKind) == kDragonAmmo;
}

// 0 low, 1 average, 2 high, -1 no bonus. The level that the game used for this hit counts; the weapon's level is the fallback, also for ammo.
int BonusLevel(i32 hitLevel, int weaponLevel, bool ammo) {
    if (weaponLevel < 1 || weaponLevel > 3 || (hitLevel == kNoElderseal && !ammo)) return -1;
    return hitLevel >= 0 && hitLevel <= 2 ? hitLevel : weaponLevel - 1;
}

void Boost(u64 attack, u64 record, i32 before, bool ammo) {
    i32 element, now, hitLevel;
    if (RecordOf(attack) != record || !Read(record + kElementKind, element)) return;
    if (element != kDragon) return Add(NotDragon);
    if (!Read(record + kDamage, now) || !Read(record + kHitElderseal, hitLevel)) return;
    if (now == before && !ammo) return Add(NoNewNumber);
    if (tRecord == record && tValue == now) return Add(AlreadyDone);
    const int level = BonusLevel(hitLevel, gWeaponLevel.load(std::memory_order_relaxed), ammo);
    if (level < 0) return Add(WithoutElderseal);
    float damage;
    std::memcpy(&damage, &now, sizeof damage);
    if (!(damage > 0.0f && damage <= kLargestDamage)) return Add(BadNumber);
    const float multiplier = gMultiplier[level].load(std::memory_order_relaxed), boosted = damage * multiplier;
    if (multiplier <= 1.0f) return;
    if (!Write(record + kDamage, boosted)) return Add(NotWritten);
    tRecord = record;
    std::memcpy(&tValue, &boosted, sizeof tValue);
    Note({damage, boosted, multiplier, level, hitLevel, ammo});
}

u64 OnElement(u64* attack, float a, float b, u64 c, u64 d, u64 e, u64 f, void* g) {
    if (tDepth++ == 0) tRecord = 0;
    const u64 at = reinterpret_cast<u64>(attack), player = gPlayer.load(std::memory_order_relaxed);
    u64 record = 0;
    i32 before = 0;
    bool ammo = false;
    // the game's function reads the attacker (the first thing in "attack") itself, so it can be read directly
    if (player && *attack == player && gWeaponLevel.load(std::memory_order_relaxed) > 0 && Active()) {
        record = RecordOf(at);
        if (record && !Read(record + kDamage, before)) record = 0;
        ammo = record && IsDragonAmmo(at, record);
    }
    const u64 result = gElement(attack, a, b, c, d, e, f, g);
    --tDepth;
    if (record && Active()) Boost(at, record, before, ammo);
    return result;
}

// ---------- quest and place ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The
// field starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on
// an expedition.
constexpr double kAfterQuest = 10.0;
QuestWatch gQuestWatch;
bool gFirstLook = true, gInField;
int gQuestId = -1, gStage = -1;
double gFieldFrom, gNextLook, gNextCheck;

bool IsField(int stage) { return stage >= 101 && stage <= 109; }             // the open regions, 109 = the Guiding Lands

void Begin(int quest, bool field) {
    gQuestId = quest;
    gInField = field;
    ClearNotes();
    gInQuest.store(true, std::memory_order_relaxed);
    if (field) Detail("FIELD start: stage %d without a quest", gStage);
    else Detail("QUEST %d start", quest);
}

void End(const char* why) {
    if (!gInQuest.load(std::memory_order_relaxed)) return;
    gInQuest.store(false, std::memory_order_relaxed);
    gInField = false;
    gFieldFrom = Seconds() + kAfterQuest;
    Summary(gQuestId, why);
}

void StepQuest() {
    if (gFirstLook) {
        QuestState q;
        if (!GetQuest(q)) return;
        gFirstLook = false;
        if (q.state == addr::Quest::Running) Begin(q.id, false);
    }
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        if (e == QuestEvent::Entered) {
            End("a new quest started");
            Begin(gQuestWatch.id, false);
        } else if (!gInField) {         // in the field these can only be about a quest that was posted there, and the field goes on
            if (e == QuestEvent::Left) End("left");
            if (e == QuestEvent::Returned) End("returned");
            if (e == QuestEvent::Abandoned) End("abandoned");
            if (e == QuestEvent::Cancelled) End("cancelled");
        }
    }
}

void StepField(double now, bool hunter) {
    const int stage = Stage();
    if (stage != gStage) {
        if (gInField) End("the field was left");
        gStage = stage;
        gFieldFrom = now;
    }
    if (!gInQuest.load(std::memory_order_relaxed) && hunter && IsField(stage) && now >= gFieldFrom && StageLoaded()) Begin(-1, true);
}

// ---------- the game's thread ----------
void TurnOff(const char* why) {
    gReady.store(false, std::memory_order_release);
    gOffReason.store(why, std::memory_order_release);
    StopWorking(why);
}

template <std::size_t N> bool Same(u64 place, const unsigned char (&bytes)[N]) {
    unsigned char now[N];
    return Read(Exe() + place, now) && !std::memcmp(now, bytes, N);
}

void LookAtHunter() {
    const u64 player = MainPlayer(), weapon = player ? WeaponOf(player) : 0;
    int level = weapon ? Get<i32>(weapon + kWeaponElderseal) : 0;
    if (level < 0 || level > 3) level = 0;
    gPlayer.store(player, std::memory_order_relaxed);
    if (level != gWeaponLevel.exchange(level, std::memory_order_relaxed)) Detail("WEAPON elderseal: %s", LevelName(level - 1));
}

void Tick() {
    if (!gReady.load(std::memory_order_relaxed)) return;
    const double now = Seconds();
    gLastTick.store(now, std::memory_order_relaxed);
    StepQuest();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        LookAtHunter();
        StepField(now, gPlayer.load(std::memory_order_relaxed) != 0);
        WriteNotes();
    }
    if (now >= gNextCheck) {
        gNextCheck = now + 1;
        // Two mods that multiply the same number would add up. One that hooks the function after this one changes its first bytes again.
        unsigned char head[8];
        if (Read(Exe() + kElement, head) && std::memcmp(head, gHead, sizeof head) != 0)
            TurnOff("another mod changes the element damage too; use only one of them");
    }
}

bool Start() {
    const char* bad = nullptr;
    if (!Same(kElement + 0x16, kElementBody)) bad = "the game's code is not as expected (element damage)";
    else if (!Same(0x11BB2F0, kBuildUp)) bad = "the game's code is not as expected (elderseal build-up)";
    else if (!Same(0x11BB368, kLevelRead) || !Same(0x11BB379, {0x41, 0x2B, 0xCC})) bad = "the game's code is not as expected (elderseal level)";
    else if (!Same(kElement, kElementStart)) bad = "the start of the element damage function was changed, probably by another mod";
    if (!bad) {
        HookRequest hook{{Exe() + kElement, {}, kCut}, reinterpret_cast<void*>(&OnElement), reinterpret_cast<void**>(&gElement), "element damage",
                         HookState::Busy};
        std::memcpy(hook.spot.start, kElementStart, sizeof hook.spot.start);
        if (!InstallHooks(&hook, 1)) bad = "the element damage function could not be hooked";
        else if (hook.state != HookState::Ok) bad = "another mod changes the element damage too; use only one of them";
        else if (!Read(Exe() + kElement, gHead)) bad = "the element damage function cannot be read";
    }
    if (bad) {
        TurnOff(bad);
        return false;
    }
    gReady.store(true, std::memory_order_release);
    return true;
}

void Stop() { gReady.store(false, std::memory_order_release); }              // the hook then only passes the calls on

void Changed() {
    gEnabled.store(gSettings[0].On(), std::memory_order_relaxed);
    for (int i = 0; i < 3; ++i) gMultiplier[i].store(gSettings[kFirstMultiplier + i].F(), std::memory_order_relaxed);
}

// The line in the menu. The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    const int level = gWeaponLevel.load(std::memory_order_relaxed) - 1;
    if (const char* why = gOffReason.load(std::memory_order_acquire))
        std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", why);
    else if (!gEnabled.load(std::memory_order_relaxed)) std::snprintf(to, n, "%s", "");
    else if (!gInQuest.load(std::memory_order_relaxed))
        std::snprintf(to, n, "%s", ja ? "クエスト、探索、導きの地で働きます。" : "Works in quests, on expeditions and in the Guiding Lands.");
    else if (level < 0)
        std::snprintf(to, n, "%s", ja ? "この武器には龍封力がないので、何も変わりません。" : "This weapon has no elderseal, so nothing changes.");
    else {
        const double x = std::round(gMultiplier[level].load(std::memory_order_relaxed) * 100.0) / 100.0;
        if (ja) std::snprintf(to, n, "この武器の龍封力は「%s」で、龍属性ダメージは %.3g 倍です。", level == 0 ? "小" : level == 1 ? "中" : "大", x);
        else std::snprintf(to, n, "This weapon's elderseal is %s: dragon damage x%.3g.", LevelName(level), x);
    }
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "EldersealDragonBoost", .version = MOD_VERSION, .splDll = "EldersealDragonBoost.dll",
    .titleEn = "Elderseal Dragon Boost", .titleJa = "龍封力で龍属性アップ",
    .aboutEn = "Weapons with elderseal deal more dragon damage.", .aboutJa = "龍封力のある武器の、龍属性ダメージが上がります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
