// Lance Pierce and Flurry (LancePierceFlurry), the version for Stracker's Loader.
//
// For the Lance of the own hunter:
//   - a thrust hits up to five times: first the part that the game chooses, then the other parts the lance touches, then the same ones again;
//   - after the third thrust come up to five quick thrusts, which a guard or an evade ends at once;
//   - counter thrusts after a blocked hit, and the Counter Claw, hit harder.
//
// Several hits. In every frame the game puts each touch between the lance and a target into the target's list of contacts, with the number of the
// attack. One function (exe+0x12DEF10) makes a hit of one contact per number and writes the number into the target's history; a number in there
// makes no contacts any more. It is hooked: before it runs, the place in the history gets a short timer, as the game's own repeating attacks have
// it, and contacts that must not become a hit now (too soon, or a part that was hit already) are taken out. The game still makes every hit itself,
// at most one per attack and frame. Three more functions run inside of it, on the same thread, and are hooked too:
//   exe+0x1F66DD0 works out the power of a hit, in a copy of the attack made for that hit: the copy is multiplied afterwards
//   exe+0x1F62A20 gets the answer to a hit: a later hit on a hard part must not make the weapon bounce
//   exe+0x2035720 starts the hit stop: a later hit always gets one, with its own length
//
// The flurry. The third thrust stays the action it is. Behind its hit the game's own function for starting a motion begins another thrust motion
// shortly before its hit, and again, and at last the rest of the third thrust. A started motion switches the hit off and on again, so every quick
// thrust is a new attack. While it runs, in every tick, before the game's own update of the same frame: the game's speed factor for this frame is
// multiplied, the switch "the motion does not move the hunter" is set, and guard, evade and the moves out of the guard are allowed.
//
// Nothing stays behind: what is written holds for one hit or one frame. Other hunters, Palicoes and other weapons are never touched, and only
// monsters get more hits.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
void State(char* to, int size, bool ja);

#define NUMBER(section_, key_, kind_, flags_, normal, least, most, step_, english, japanese, helpEnglish, helpJapanese, formatEnglish, \
               formatJapanese, ...) \
    {.section = section_, .key = key_, .kind = kind_, .flags = flags_, .value = normal, .low = least, .high = most, .step = step_, .en = english, \
     .ja = japanese, .helpEn = helpEnglish, .helpJa = helpJapanese, .formatEn = formatEnglish, .formatJa = formatJapanese \
     __VA_OPT__(,) __VA_ARGS__}
#define SWITCH(section_, key_, flags_, normal, english, japanese, helpEnglish, helpJapanese, ...) \
    {.section = section_, .key = key_, .flags = flags_, .value = normal, .en = english, .ja = japanese, .helpEn = helpEnglish, \
     .helpJa = helpJapanese __VA_OPT__(,) __VA_ARGS__}

// The rows that do nothing now are grey, as in the SharpPluginLoader version.
const char* IfSeveralHits(bool ja);
const char* IfFlurry(bool ja);
const char* IfBoth(bool ja);

// The ini file has the powers as factors, the menu shows them in percent.
Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},

    NUMBER("Hits", "HitsPerThrust", Kind::Int, 0, 3, 1, 5, 1, "Hits per thrust", "1 回の突きで当たる数",
           "The lance hits the part you aim at, then the other parts it goes through. 1 is as in the game.",
           "まず狙った部位に当たり、続けて、槍が突き抜けたほかの部位にも当たります。1 はゲームのままです。", "up to %.0f", "最大 %.0f",
           .lowEn = "1 (off)", .lowJa = "1（切）", .defaultEn = "3", .defaultJa = "3"),
    SWITCH("Hits", "SamePartAgain", 0, 1, "Hit the same part again", "同じ部位にも繰り返し当てる",
           "When no new part is left, the same parts are hit again. Off: each part only once per thrust.",
           "まだ当たっていない部位がなくなったら、同じ部位に繰り返し当たります。切ると、1 回の突きで 1 つの部位に 1 回だけです。",
           .grey = IfSeveralHits),
    NUMBER("Hits", "ExtraHitPower", Kind::Float, 0, 0.5, 0.1, 1, 0.05, "Power of later hits", "2 回目からの威力",
           "The first hit always has full power.", "1 回目はいつも元の威力です。", "%.0f%%", "%.0f%%", .menuTimes = 100,
           .iniHelp = "The first hit always has full power, 1.", .grey = IfSeveralHits),

    {.section = "Flurry", .kind = Kind::Heading},
    NUMBER("Flurry", "ExtraThrusts", Kind::Int, 0, 3, 0, 5, 1, "Flurry thrusts", "連続突きの数",
           "Quick thrusts after the third thrust. Guard or evade to stop them.", "三段目のあとに続く、すばやい突きです。ガードか回避で止まります。",
           "%.0f", "%.0f", .lowEn = "off", .lowJa = "切",
           .iniHelp = "Quick thrusts after the third thrust. Guard or evade to stop them. 0 is off."),
    NUMBER("Flurry", "FlurryPower", Kind::Float, 0, 0.8, 0.1, 1.5, 0.05, "Flurry power", "連続突きの威力",
           "100% is as strong as your first thrust.", "100% で、一段目の突きと同じ威力です。", "%.0f%%", "%.0f%%", .menuTimes = 100,
           .iniHelp = "1 is as strong as your first thrust.", .grey = IfFlurry),
    NUMBER("Flurry", "FlurrySpeed", Kind::Float, 0, 1.3, 1, 1.6, 0.05, "Flurry speed", "連続突きの速さ", "", "", "x%.3g", "%.3g 倍", .grey = IfFlurry),

    {.section = "Counters", .kind = Kind::Heading},
    NUMBER("Counters", "CounterPower", Kind::Float, 0, 1.5, 1, 5, 0.05, "Counter power", "カウンターの威力",
           "The Counter-thrust, and thrusts from Power Guard, right after you block an attack. x1 is as in the game.",
           "攻撃をガードしたすぐあとの、カウンター突きと、パワーガードから出す突きです。1 倍はゲームのままです。", "x%.3g", "%.3g 倍"),
    NUMBER("Counters", "CounterClutchPower", Kind::Float, 0, 1.5, 1, 5, 0.05, "Counter Claw power", "カウンタークローの威力",
           "The Counter Claw, and your attack while you cling to the monster after it.", "カウンタークローと、張り付いたあとに出す攻撃です。", "x%.3g", "%.3g 倍"),

    NUMBER("Hits", "ExtraHitStop", Kind::Float, kAdvanced, 0.7, 0, 1, 0.05, "Hit stop of later hits", "2 回目からのヒットストップ",
           "100% is as long as in the game, 0% is none.", "100% でゲームと同じ長さ、0% でなしです。", "%.0f%%", "%.0f%%", .menuTimes = 100,
           .iniHelp = "1 is as long as in the game, 0 is none.", .grey = IfSeveralHits),
    NUMBER("Hits", "HitGap", Kind::Float, kAdvanced, 3, 2, 6, 1, "Time between hits", "当たる間隔",
           "60 frames are one second. With more, fewer hits fit into a thrust. For 4 or 5 hits it gets shorter by itself, so that they fit.",
           "60 コマで 1 秒です。長くすると、1 回の突きで当たる数が減ります。4 回か 5 回当てる設定のときは、収まるように自動で短くなります。",
           "%.0f frames", "%.0f コマ", .grey = IfSeveralHits),
    SWITCH("Flurry", "FlurryPierce", kAdvanced, 0, "Flurry thrusts pierce too", "連続突きも貫通させる",
           "Each flurry thrust also hits several times. They get a little slower.", "連続突きも、1 回ごとに何度も当たります。少し遅くなります。",
           .grey = IfBoth),
    SWITCH("Flurry", "StepForward", kAdvanced, 0, "Step forward in the flurry", "連続突きで前に進む", "", "", .grey = IfFlurry),
    SWITCH("Flurry", "HoldToContinue", kAdvanced, 0, "Hold the button for the flurry", "ボタンを押している間だけ続ける",
           "Let go of the attack button to end the flurry early.", "攻撃ボタンを離すと、連続突きが途中で終わります。", .grey = IfFlurry),
};
enum {
    kEnabled, kState, kHits, kSamePart, kHitPower, kFlurryGap, kThrusts, kFlurryPower, kFlurrySpeed, kCounterGap, kCounterPower, kClutchPower,
    kHitStop, kHitGap, kFlurryPierce, kStepForward, kHoldToContinue, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);
const char* IfSeveralHits(bool) { return gSettings[kHits].I() > 1 ? nullptr : ""; }
const char* IfFlurry(bool) { return gSettings[kThrusts].I() > 0 ? nullptr : ""; }
const char* IfBoth(bool ja) { return IfFlurry(ja) ? "" : IfSeveralHits(ja); }

// What the hooks and the flurry use, taken over from the table in the game's thread.
struct Options {
    int hits = 3, thrusts = 3;
    bool samePart = true, flurryPierce = false, stepForward = false, hold = false;
    float hitPower = 0.5f, hitStop = 0.7f, gap = 3, flurrySpeed = 1.3f, flurryPower = 0.8f, counterPower = 1.5f, clutchPower = 1.5f;
};
SRWLOCK gOptionsLock = SRWLOCK_INIT;
Options gOptions;

Options OptionsNow() {
    AcquireSRWLockShared(&gOptionsLock);
    const Options o = gOptions;
    ReleaseSRWLockShared(&gOptionsLock);
    return o;
}

// ---------- the game's code: the same places as the SharpPluginLoader version looks for ----------
struct Place {
    const char* name;
    u64 function;                                        // from the start of the exe
    int offset;                                          // the bytes stand so far behind the start of the function
    const char* bytes;                                   // ?? = any
    int cut = 0;                                         // of a hook, see lwy_hook.h
};
constexpr Place kChoose = {"the choice of the hits", 0x12DEF10, 0,
    "4C 8B DC 55 53 49 8D AB C8 F9 FF FF 48 81 EC 28 07 00 00 48 8B 81 A8 01 00 00 48 8B D9", 5};
constexpr Place kPower = {"the power of a hit", 0x1F66DD0, 0,
    "48 8B C4 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 68 98 48 81 EC 28 01 00 00 48 8B BA B8 00 00 00", 7};
constexpr Place kAnswer = {"the answer to a hit", 0x1F62A20, 0,
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 49 8B F8 48 8B F2 48 8B D9 45 84 C9 74 05 E8 ?? ?? ?? ?? 48 8B 46 08", 5};
constexpr Place kStop = {"the hit stop", 0x2035720, 0,
    "48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 4C 8B F2 48 8B F9 48 8B D1 41 8B F0 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0", 5};
// SharpPluginLoader hooks the next two at their start, so the bytes begin a little later
constexpr Place kMotion = {"the start of a motion", 0x1C014F0, 0x18,
    "48 81 EC B0 00 00 00 0F 28 05 ?? ?? ?? ?? 44 8B FA 81 7D 6F FF FF 00 00 8B F2 0F 29 70 D8 41 8B D9 44 0F 45 7D 6F 0F 28 F2"};
constexpr Place kAction = {"the start of an action", 0x269CE0, 0x1C,
    "48 03 C9 49 8B 44 C9 68 4A 83 3C C0 00 0F 84 ?? ?? ?? ?? 41 C6 81 AF 06 00 00 00 41 8B 81 AC 00 00 00 41 89 81 C4 00 00 00"};

bool SameCode(const Place& place) {
    u64 at = Exe() + place.function + static_cast<unsigned>(place.offset);
    bool same = true;
    for (const char* p = place.bytes; *p && same; ++at, p += p[2] ? 3 : 2) {
        u8 now;
        same = Read(at, now) && (*p == '?' || now == std::strtoul(p, nullptr, 16));
    }
    if (!same)
        Log("%s: the game's code at exe+0x%llX is not as expected, probably changed by another mod", place.name,
            static_cast<unsigned long long>(place.function));
    return same;
}

// ---------- the game's data ----------
constexpr u64 kUnitFlags = 0x60;
constexpr u32 kMonster = 1u << 1, kShot = 1u << 10;      // a shot is a shell, such as slinger ammo
// the hunter
constexpr u64 kCurrent = addr::Hunter::kActions + addr::Actions::kCurrent, kQueued = addr::Hunter::kActions + addr::Actions::kQueued;
constexpr u64 kBefore = addr::Hunter::kActions + addr::Actions::kBefore;
constexpr u64 kWeaponList = addr::Hunter::kActions + addr::Actions::kLists + 3 * addr::Actions::kListSize;
constexpr u64 kCutscene = 0x561, kInputBox = 0x14F8, kStamina = 0x7638, kStaminaNow = 0x6C;
constexpr u64 kHold = 0x6158, kHoldNext = 0x615C, kHoldCall = 0x6160;
constexpr int kHoldStepBit = 4;                          // the motion does not move the hunter
constexpr u64 kStopPhase = 0xB2E0, kStopTime = 0xB310;   // phase: -1 = no hit stop is running, 0 = it has just begun
constexpr u64 kPermits = 0xE480;                         // the object with the inputs that the running motion allows, bits from +8 on
constexpr u64 kMotionSlot = 0x298;                       // in the hunter's method table
// the logical buttons (after the player's key settings): one record of 0x28 bytes each, the first byte = down
constexpr u64 kInputOfBox = 0x10, kInputHunter = 0x30, kButtons = 0x50, kButtonSize = 0x28;
enum Button { kEvadeButton = 2, kAimButton = 3, kTriangle = 6, kCircle = 7, kGuardButton = 8 };
// Presses that the game keeps for a move, one bit per command: just seen, kept, and asked for by a move out of the running action. Read from
// command 0x20 on; guard + triangle, guard + circle and guard + both are the commands 0x35 to 0x49.
constexpr u64 kPressSeen = 0x804, kPressKept = 0x7C4, kMovesAsked = 0x8C4;
constexpr u64 kGuardDash = 1ull << 21, kGuardMoves = ((1ull << 21) - 1) << 21;
constexpr u64 kStickUsed = 0x958, kStickSide = 0x9B4;    // side seen from the hunter: 0 front, 1 right, 2 back, 3 left
// the target's collision component, its contacts, and its history, which has the same layout
constexpr u64 kOwnerUnit = 0x1A8, kContacts = 0x17F0, kContactSize = 0x70, kContactCount = 0x4FF0, kHistory = 0x9F0;
constexpr int kMaxContacts = 0x80, kHistorySlots = 32;
constexpr u64 kAttackNode = 0x08, kTargetNode = 0x10, kAttackUnit = 0x28, kNumber = 0x50, kTimer = 0x54, kTimerRuns = 0x6C;
constexpr u64 kNodeInfo = 0xA0, kNodeAttack = 0xA8, kInfoFlags = 0x34, kInfoPart = 0x60;
constexpr u32 kOddNode = 0x2020;                         // nodes with one of these bits are chosen by other rules
// an attack, and its copy for one hit
constexpr u64 kAttackIndex = 0x08, kRaw = 0x20, kElementKind = 0x38, kElement = 0x44, kStatus = 0x50, kStatusEnd = 0x70, kOwnRepeat = 0xE0;
constexpr u64 kDragonSeal = 0x168, kStopSeconds = 0x1F0, kNoSharpness = 0x250;
// one hit
constexpr u64 kHitUnit = 0x08, kHitTarget = 0x20, kHitNode = 0x38, kHitNumber = 0xAC, kHitAttack = 0xB8;

// ---------- the Lance ----------
constexpr int kLance = 6, kCommonSet = 1, kWeaponSet = 3;            // the list that all weapons share, and the one with the weapon's own actions
constexpr int kClawAttack = 42, kThrust1 = 65, kThrust3 = 67, kHighThrust1 = 69, kHighThrust3 = 71, kFullCounter = 83, kLeapingThrust = 107;
constexpr int kGuardStart = 134, kCounterClawHit = 163, kCounterClawStick = 164;
constexpr int kEvadeNeutral = 18, kEvadeFront = 19, kEvadeLeft = 20, kEvadeRight = 21;
constexpr int kEvadeBack = 116;                          // the long hop, as in the game after a thrust
constexpr int kLeapingThrustAttack = 16;

// Actions that this mod starts or takes for a thrust or a counter. When another mod has changed the list the numbers would be wrong, so
// nothing is done with them then.
struct Known { int id; const char* name; };
constexpr Known kKnownActions[] = {
    {kClawAttack, "CLAW_EM_STICK_ATTACK"}, {kThrust1, "STAB1"}, {kThrust3, "STAB3"}, {kHighThrust1, "STAB_UP1"}, {kHighThrust3, "STAB_UP3"},
    {78, "CHARGE_COUNTER_S_STAB"}, {81, "CHARGE_COUNTER_M_STAB_UP"}, {kFullCounter, "CHARGE_END_STAB"}, {kLeapingThrust, "STEP_STINGER"},
    {35, "DAMAGE_GUARD_S"}, {40, "DAMAGE_SGUARD_L"}, {kGuardStart, "GUARD_START"}, {138, "SGUARD_START"}, {139, "SGUARD"},
    {kCounterClawHit, "COUNTER_CLAW_SUCCESS"}, {kCounterClawStick, "COUNTER_CLAW_STICK"}, {kEvadeNeutral, "DODGE"}, {kEvadeFront, "DODGE_STRAIGHT"},
    {kEvadeLeft, "DODGE_L"}, {kEvadeRight, "DODGE_R"}, {kEvadeBack, "DODGE_LONG"}};

// The hunter blocks an attack: with the guard, with the power guard, in the counter stance.
bool IsBlockedHit(int action) { return (action >= 35 && action <= 40) || (action >= 78 && action <= 82); }

// What may lie between a blocked hit and its counter: guard, power guard, and the counter itself.
bool KeepsBlockedHit(int action) { return action == 136 || (action >= 138 && action <= 140) || action == kFullCounter || action == kLeapingThrust; }

// Attacks that hit several times: thrusts, sweep, guard thrust, finishing thrusts, turning attack and counter thrusts. Not the jump attacks, the
// dash attack and the Leaping Thrust (they hit again and again already), the mounted and the claw attacks.
bool Pierces(int attack) {
    return (attack >= 0 && attack <= 6) || attack == 9 || attack == 10 || (attack >= 13 && attack <= 15) || attack == 17 || attack == 18;
}

// The motion frame at which the hit of such an attack ends, as it stands in the game's motion file; 0 = not known.
struct End { u32 motion; int attack; float frame; };
constexpr End kEnds[] = {
    {0xC069, 0, 32}, {0xC083, 1, 32}, {0xC084, 2, 32}, {0xC08E, 1, 32},              // the three thrusts, from 22
    {0xC06A, 3, 25}, {0xC085, 4, 25}, {0xC086, 5, 25}, {0xC08F, 4, 25},              // the three upward thrusts, from 16
    {0xC082, 0, 47},                                                                 // the thrust while drawing the lance, from 36
    {0xC06B, 6, 48}, {0xC087, 6, 48}, {0xC088, 6, 48},                               // sweeps, from 29
    {0xC074, 10, 13},                                                                // guard thrust, from 6
    {0xC079, 15, 32}, {0xC068, 14, 49},                                              // full counter thrust, from 20; turning attack, from 30
    {0xC070, 13, 22}, {0xC0A7, 13, 46},                                              // finishing thrust, from 12 and from 27 (after a dash)
    {0xC0AE, 17, 14}, {0xC0AE, 18, 36}, {0xC0AF, 17, 33}, {0xC0AF, 18, 56}};         // strong finishing thrust, from 9, 29, and after a dash 28, 48

float HitEnd(u32 motion, int attack) {
    for (const End& e : kEnds) if (e.motion == motion && e.attack == attack) return e.frame;
    return 0;
}

// The attack belongs to a thrust of the flurry. The game itself never uses these two during the third thrusts.
bool IsFlurryAttack(int set, int action, int attack) {
    return set == kWeaponSet && ((action == kThrust3 && attack == 1) || (action == kHighThrust3 && attack == 4));
}

template <class T> T Get(u64 address) {                  // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}
template <class T> T Peek(const std::atomic<T>& value) { return value.load(std::memory_order_relaxed); }
bool LogOn() { return Peek(gDetail); }
float FrameOf(u64 hunter) { return Get<float>(Get<u64>(hunter + addr::Hunter::kAnimLayer) + addr::AnimLayer::kFrame); }

// ---------- what the hooks read: written in the game's thread ----------
std::atomic<bool> gReady{false}, gEnabled{false};        // gReady: false before start() and after stop()
std::atomic<bool> gHitsHooked{false}, gPowerHooked{false}, gFlurryReady{false};      // the code was as expected and the hooks are in
std::atomic<bool> gHitsOff{false}, gFlurryOff{false};    // this part stopped itself, until the next quest
std::atomic<const char*> gHitsOffTold{nullptr};          // the reason, for the log
std::atomic<int> gNotInside{0};
std::atomic<ULONGLONG> gBeat{0};                         // the last tick
std::atomic<int> gTicks{0};                              // the number of the frame
std::atomic<u64> gHunter{0}, gLance{0};                  // the own hunter; the lance in his hand, 0 = another weapon or none
std::atomic<bool> gKnownActions{false}, gToldActions{false};         // the action numbers mean what this mod thinks
std::atomic<bool> gAfterBlock{false}, gAfterCounterClaw{false};
constexpr ULONGLONG kStoppedMs = 1500;                   // without a tick for this long the hooks do nothing

bool Fresh() {
    if (!gReady.load(std::memory_order_acquire) || !Peek(gEnabled)) return false;
    const ULONGLONG beat = gBeat.load(std::memory_order_acquire);         // before the clock: a tick may come in between
    return GetTickCount64() - beat < kStoppedMs;
}

// ---------- notes of the hooks for the log: the next tick writes them. Only kept while the log is on ----------
struct HitNote {
    int set, action, beforeSet, before, attack, nth, gameCount;
    u32 motion;
    float frame, raw, rawNow, element, rawFactor, statusFactor;
    bool lance, inside;
    const char* why;                                     // which power, "" = none of the three
};
struct Note {
    enum Kind { Hit, Counted, Touching, ShorterStop } kind = Hit;
    HitNote hit = {};
    int part = 0, touched = 0;                           // Counted, Touching
    bool seen = false;
    float stopWas = 0, stopNow = 0;                      // ShorterStop
};
enum Count { TouchedOnly, NoBounce, StopsShortened, NotWritten, CounterHits, ClawHits, FlurryHits, kCounts };
constexpr const char* kCountNames[] = {"frames without a hit while touching", "bounces of later hits left out", "shorter hit stops",
                                       "numbers that could not be written", "counter hits", "Counter Claw hits", "flurry hits"};
static_assert(std::size(kCountNames) == kCounts);
std::atomic<int> gCounts[kCounts];
std::atomic<DWORD> gHitThread{0};
SRWLOCK gNotesLock = SRWLOCK_INIT;                       // for the next two
Note gNotes[64];
int gNoteCount;                                          // what does not fit into one frame is left out

void Add(Count what) {
    if (LogOn()) gCounts[what].fetch_add(1, std::memory_order_relaxed);
}

void Keep(const Note& n) {
    if (!LogOn()) return;
    AcquireSRWLockExclusive(&gNotesLock);
    if (gNoteCount < static_cast<int>(std::size(gNotes))) gNotes[gNoteCount++] = n;
    ReleaseSRWLockExclusive(&gNotesLock);
}

void WriteNotes() {
    static Note now[std::size(gNotes)];
    AcquireSRWLockExclusive(&gNotesLock);
    const int n = gNoteCount;
    std::copy(gNotes, gNotes + n, now);
    gNoteCount = 0;
    ReleaseSRWLockExclusive(&gNotesLock);
    for (int i = 0; i < n; ++i) {
        const Note& t = now[i];
        const HitNote& h = t.hit;
        if (t.kind == Note::Hit)
            Detail("HIT %d:%d after %d:%d, motion %X frame %.1f, %s attack %d, number %d (game's count %d), raw %.2f -> %.2f, element %.2f, "
                   "factors %.2f/%.2f%s%s%s", h.set, h.action, h.beforeSet, h.before, h.motion, h.frame, h.lance ? "lance" : "other part", h.attack,
                   std::max(h.nth, 1), h.gameCount, h.raw, h.rawNow, h.element, h.rawFactor, h.statusFactor, *h.why ? " " : "", h.why,
                   h.inside ? "" : ", not one of several");
        else if (t.kind == Note::Counted)
            Detail("  counted: part %d, parts touched %d%s", t.part, t.touched, t.seen ? "" : ", but the power was not worked out inside");
        else if (t.kind == Note::Touching) Detail("  touching %d parts, no hit in this frame", t.touched);
        else Detail("  hit stop %.3f s -> %.3f s", t.stopWas, t.stopNow);
    }
}

// ---------- which hits one thrust makes ----------
// Up to 3 hits come at the set gap. 4 or 5 would not fit into most attacks with it, so there the gap gets shorter by itself: the time until the
// hit of the attack ends is shared out among the hits that are still to come. The set gap is the longest one.
struct Pick {                                            // one attack in the list of contacts
    u64 node;                                            // the live attack node
    int id;                                              // the attack number
    int attack;                                          // the entry in the weapon's attack file
    int hits;                                            // of this thrust on this target before now
    int limit;
    float until;                                         // with 4 or 5 hits: the frame by which the last one is planned; 0 = only the set gap counts
    bool leave;                                          // the game's own rules, nothing is changed
    bool seen;                                           // the power was worked out inside this call
};
struct Picks {                                           // the hits that one call of the game's function may make
    static constexpr int kMost = 4;
    int count;
    Pick at[kMost];
    bool Has(u64 node, int id) const {
        for (int i = 0; i < count; ++i) if (at[i].node == node && at[i].id == id) return true;
        return false;
    }
};

struct Thrust {                                          // one thrust on one target
    static constexpr int kMostParts = 8;
    u64 target;
    ULONGLONG tick;
    u64 used;                                            // a running number: the smallest one makes room
    int id, hits, partCount;
    float frame, next;                                   // motion frame of the last hit, and the earliest one for the next
    int part[kMostParts], times[kMostParts];
};
struct Totals { long long first, later, newParts, sameParts, waited, notTaken; int mostParts, mostHits; };

constexpr int kThrustPlaces = 24, kAtSetGap = 3;         // kAtSetGap: so many hits always keep the set gap
constexpr ULONGLONG kForgetMs = 3000;
SRWLOCK gThrustLock = SRWLOCK_INIT;                      // for the next four. No function of the game is called while it is held
Thrust gThrusts[kThrustPlaces];
u64 gUses;
Totals gTotals;
std::atomic<int> gNoStop{-1};                            // the last frame in which no hit stop was running when the lance touched something

struct ThrustTurn {
    ThrustTurn() { AcquireSRWLockExclusive(&gThrustLock); }
    ~ThrustTurn() { ReleaseSRWLockExclusive(&gThrustLock); }
    ThrustTurn(const ThrustTurn&) = delete;
    ThrustTurn& operator=(const ThrustTurn&) = delete;
};

void ForgetThrusts() {
    ThrustTurn turn;
    for (Thrust& t : gThrusts) t = {};
}

// The list and the history belong to the target whose turn it is: the game's function reads and writes them right after this, on this thread.
template <class T> T& Direct(u64 address) { return *reinterpret_cast<T*>(address); }

bool Mine(u64 contact, u64 weapon, int& id, u64& node) {
    id = Direct<int>(contact + kNumber);
    node = Direct<u64>(contact + kAttackNode);
    return id != 0 && node != 0 && Direct<u64>(contact + kTargetNode) != 0 && Direct<u64>(contact + kAttackUnit) == weapon;
}

bool Is(u64 contact, u64 weapon, const Pick& p) {
    int id;
    u64 node;
    return Mine(contact, weapon, id, node) && id == p.id && node == p.node;
}

// The body part of the touched node. When it cannot be read the node itself stands for it.
int PartOf(u64 contact) {
    const u64 node = Direct<u64>(contact + kTargetNode);
    u64 info;
    int part;
    return Read(node + kNodeInfo, info) && Read(info + kInfoPart, part) ? part : static_cast<int>(static_cast<u32>(node >> 4) | 0x80000000u);
}

u64 InHistory(u64 target, int id) {                      // the place, 0 = it is not there
    u64 slot = target + kHistory;
    for (int i = 0; i < kHistorySlots; ++i, slot += kContactSize) if (Direct<int>(slot + kNumber) == id) return slot;
    return 0;
}

int ContactsOf(u64 target) { return std::clamp(Direct<int>(target + kContactCount), 0, kMaxContacts); }

int CountParts(u64 target, u64 weapon) {                 // for the log: how many body parts the lance touches in this frame
    constexpr int kMost = 32;
    const int count = ContactsOf(target);
    int parts[kMost], n = 0;
    for (int i = 0; i < count && n < kMost; ++i) {
        const u64 at = target + kContacts + static_cast<unsigned>(i) * kContactSize;
        int id;
        u64 node;
        if (!Mine(at, weapon, id, node)) continue;
        const int part = PartOf(at);
        if (std::find(parts, parts + n, part) == parts + n) parts[n++] = part;
    }
    return n;
}

// from here to Mark() under gThrustLock
Thrust& ThrustOf(u64 target, int id, ULONGLONG tick) {
    int oldest = 0;
    for (int i = 0; i < kThrustPlaces; ++i) {
        Thrust& t = gThrusts[i];
        if (t.target == target && t.id == id && tick - t.tick < kForgetMs) {
            t.tick = tick;
            t.used = ++gUses;
            return t;
        }
        if (t.used < gThrusts[oldest].used) oldest = i;  // never used = 0
    }
    gThrusts[oldest] = {};
    gThrusts[oldest].target = target;
    gThrusts[oldest].id = id;
    gThrusts[oldest].tick = tick;
    gThrusts[oldest].used = ++gUses;
    return gThrusts[oldest];
}

// The same thrust in another monster that still gets hits.
bool InStep(const Thrust& other, const Thrust& t, float frame, int limit, ULONGLONG tick) {
    return other.id == t.id && other.target != t.target && other.hits > 0 && other.hits < limit && other.frame <= frame &&
           tick - other.tick < kForgetMs;
}

// On slow pictures a hit can only come a little too late. Counting from the planned frame keeps the average gap.
float NextAtGap(const Thrust& t, float frame, float gap, ULONGLONG tick) {
    if (t.hits > 0) return frame >= t.frame ? std::max(t.next + gap, frame + gap * 0.5f) : frame + gap;
    // The lance reaches several monsters one after the other: the new one joins the rhythm of the others, so that the later hits come in the same
    // frames and share their hit stops. The first gap is then between half and one and a half of the setting.
    for (const Thrust& other : gThrusts) {
        if (other.id != t.id || other.target == t.target || other.hits == 0 || other.frame > frame || tick - other.tick >= kForgetMs) continue;
        return other.next + std::max(0.0f, std::ceil((frame + gap * 0.5f - other.next) / gap)) * gap;
    }
    return frame + gap;
}

// The earliest frame for the hit after the one that is made now.
float NextAfter(const Thrust& t, const Pick& p, float frame, float gap, ULONGLONG tick) {
    float next = NextAtGap(t, frame, gap, tick);
    const int left = p.limit - t.hits - 1;
    if (p.until <= 0 || left <= 0) return next;
    const float share = frame + std::max(0.01f, (p.until - frame) / static_cast<float>(left));       // never twice in one frame
    if (share < next) next = share;
    else if (t.hits == 0) return next;
    // several monsters: all of them are hit when the first one is due, so that they share their hit stops
    for (const Thrust& other : gThrusts)
        if (InStep(other, t, frame, p.limit, tick) && other.next > frame && other.next < next) next = other.next;
    return next;
}

int TimesHit(const Thrust& t, int part) {
    for (int i = 0; i < t.partCount; ++i) if (t.part[i] == part) return t.times[i];
    return 0;
}

bool Mark(Thrust& t, int part) {                         // counts a hit on the part. true = it was not the first one
    for (int i = 0; i < t.partCount; ++i) if (t.part[i] == part) return ++t.times[i] > 1;
    if (t.partCount < Thrust::kMostParts) {
        t.part[t.partCount] = part;
        t.times[t.partCount++] = 1;
    }
    return false;
}

// Where the last of 4 or 5 hits is planned: two pictures before the hit of the attack ends, because a hit can only come with a picture and the
// pictures are not all of the same length. 0 when the end is not known.
float PlanUntil(u64 hunter, const Pick& p, float frame, float speed) {
    u32 motion;
    if (p.limit <= kAtSetGap || !Read(hunter + addr::Hunter::kMotion, motion)) return 0;
    const float end = HitEnd(motion, p.attack);
    if (frame >= end) return 0;                          // not known, or another mod changed the motion
    float seconds = Get<float>(hunter + addr::Unit::kDeltaSec);
    if (!(seconds > 0 && seconds < 0.1f)) seconds = 1.0f / 60;
    return end - 120.0f * speed * seconds;
}

// Before the game's function. false when nothing here is to be changed. target = the target's collision component.
bool BeforeHits(u64 target, u64 hunter, u64 weapon, Picks& picks, Options& o) {
    const u64 first = target + kContacts, end = first + static_cast<unsigned>(ContactsOf(target)) * kContactSize;
    bool any = false;
    for (u64 at = first; at < end && !any; at += kContactSize) any = Direct<u64>(at + kAttackUnit) == weapon;
    if (!any) return false;
    o = OptionsNow();
    int phase;
    if (o.hits <= 1 || !Read(hunter + kStopPhase, phase)) return false;
    // A stop that began in this very frame came from another target of the same thrust. As in the game, all hits of a frame share one stop;
    // otherwise every monster would wait for the stops of the others, one after another.
    const int now = Peek(gTicks);
    if (phase < 0) gNoStop.store(now, std::memory_order_relaxed);
    const bool stopped = phase >= 0 && Peek(gNoStop) != now;
    u64 unit, layer;
    u32 flags;
    float frame;
    Action action;
    if (!Read(target + kOwnerUnit, unit) || !Read(unit + kUnitFlags, flags) || !(flags & kMonster)) return false;
    if (!CurrentAction(hunter, action) || !Read(hunter + addr::Hunter::kAnimLayer, layer) || !Read(layer + addr::AnimLayer::kFrame, frame))
        return false;
    float speed = Get<float>(hunter + addr::Hunter::kSpeedProduct);
    if (!(speed >= 0.5f && speed <= 8)) speed = 1;

    // the attacks in the list
    for (u64 at = first; at < end; at += kContactSize) {
        int id;
        u64 node, info, attack;
        u32 odd;
        u8 repeat;
        if (!Mine(at, weapon, id, node) || picks.Has(node, id) || picks.count == Picks::kMost) continue;
        Pick p = {.node = node, .id = id, .attack = 0, .hits = 0, .limit = 0, .until = 0, .leave = true, .seen = false};
        if (Read(node + kNodeInfo, info) && Read(info + kInfoFlags, odd) && !(odd & kOddNode) && Read(node + kNodeAttack, attack) &&
            Read(attack + kAttackIndex, p.attack) && Read(attack + kOwnRepeat, repeat) && repeat == 0 && Pierces(p.attack) &&
            !InHistory(target, id)) {
            p.limit = IsFlurryAttack(action.set, action.id, p.attack) && !o.flurryPierce ? 1 : o.hits;
            p.leave = p.limit <= 1;
            p.until = PlanUntil(hunter, p, frame, speed);
        }
        picks.at[picks.count++] = p;
    }

    const ULONGLONG tick = GetTickCount64();
    bool changed = false;
    for (int i = 0; i < picks.count; ++i) {
        Pick& p = picks.at[i];
        if (p.leave) continue;
        changed = true;
        ThrustTurn turn;
        const Thrust& t = ThrustOf(target, p.id, tick);
        p.hits = t.hits;
        // Too soon, or the hit stop still runs. A frame number that went back means another motion: no reason to wait.
        bool wait = (t.hits > 0 && (stopped || (frame >= t.frame && frame < t.next))) || t.hits >= p.limit;
        int fewest = 0x7FFFFFFF;
        if (!wait) {
            // the parts that were hit least often are allowed: first the new ones
            for (u64 at = first; at < end; at += kContactSize) if (Is(at, weapon, p)) fewest = std::min(fewest, TimesHit(t, PartOf(at)));
            if (fewest > 0 && !o.samePart) wait = true;
        }
        const bool last = t.hits + 1 >= p.limit;
        // The timer only keeps the list short. It is in 1/60 s and ends a little before the next hit is allowed. When the gap gets shorter, the
        // next picture may already be the right one: the timer ends with this frame.
        const float timer = p.until > 0 ? 0.05f : 0.6f * (NextAfter(t, p, frame, o.gap, tick) - frame) / speed;
        for (u64 at = first; at < end; at += kContactSize) {
            if (!Is(at, weapon, p)) continue;
            if (wait || TimesHit(t, PartOf(at)) != fewest) {
                Direct<int>(at + kNumber) = 0;           // the game skips it
            } else if (!last) {
                Direct<float>(at + kTimer) = timer;
                Direct<u8>(at + kTimerRuns) = 1;
            }
        }
        if (wait) ++gTotals.waited;
    }
    return changed;
}

// After the game's function: which contacts became hits? true when there was one.
bool AfterHits(u64 target, u64 hunter, const Options& o, const Picks& picks, int& part) {
    const ULONGLONG tick = GetTickCount64();
    const float frame = FrameOf(hunter);
    bool hit = false;
    part = -1;
    for (int i = 0; i < picks.count; ++i) {
        const Pick& p = picks.at[i];
        if (p.leave) continue;
        const u64 slot = InHistory(target, p.id);
        ThrustTurn turn;
        if (!slot) {
            if (p.seen) ++gTotals.notTaken;              // the target did not take the hit: it may come again, as in the game
            continue;
        }
        hit = true;
        part = PartOf(slot);
        Thrust& t = ThrustOf(target, p.id, tick);
        const bool again = Mark(t, part);
        t.next = NextAfter(t, p, frame, o.gap, tick);
        ++t.hits;
        t.frame = frame;
        if (p.until > 0 && t.hits < p.limit)             // the monsters that would be hit later than this one are hit together with it
            for (Thrust& other : gThrusts) if (InStep(other, t, t.frame, p.limit, tick) && other.next > t.next) other.next = t.next;
        ++(t.hits == 1 ? gTotals.first : gTotals.later);
        ++(again ? gTotals.sameParts : gTotals.newParts);
        gTotals.mostParts = std::max(gTotals.mostParts, t.partCount);
        gTotals.mostHits = std::max(gTotals.mostHits, t.hits);
    }
    return hit;
}

// ---------- the power of a hit ----------
struct Worth { float raw = 1, status = 1; const char* why = ""; };       // factors: raw and element; everything else that builds up

// A thrust that follows a blocked hit: the thrusts out of the counter stance (78 to 81 are the blocked hit itself), and the full counter thrust or
// the Leaping Thrust out of the power guard. The power guard alone is no proof: it can be entered at any time.
bool IsCounter(int action, const Action& before) {
    if (action == kThrust1 || action == kHighThrust1) return before.set == kWeaponSet && before.id >= 78 && before.id <= 81;
    return (action == kFullCounter || action == kLeapingThrust) && Peek(gAfterBlock);
}

// nth: 1 = the first hit of the thrust on this target
Worth WorthOf(const Action& now, const Action& before, int attack, bool lance, int nth, const Options& o) {
    Worth w;
    if (now.set != kWeaponSet) return w;
    float counter = 1, thrust = 1;
    if (lance && IsCounter(now.id, before) && (Pierces(attack) || attack == kLeapingThrustAttack)) {
        counter = o.counterPower;
        w.why = "counter";
    } else if (now.id == kCounterClawStick || (now.id == kClawAttack && Peek(gAfterCounterClaw) && lance)) {
        counter = o.clutchPower;
        w.why = "Counter Claw";
    } else if (lance && IsFlurryAttack(now.set, now.id, attack)) {
        thrust = o.flurryPower;
        w.why = "flurry";
    }
    if (nth > 1) thrust *= o.hitPower;
    w.raw = counter * thrust;
    w.status = thrust;
    return w;
}

// ---------- the hooks (any thread of the game) ----------
// The three inner ones run inside the first one, on the same thread. This note tells them which hit of the thrust it is.
thread_local Picks tPicks;
thread_local bool tInside;

using ChooseFn = u64 (*)(u64 target);
using PowerFn = u64 (*)(u64 hunter, u64 hit, u64 kind);
using AnswerFn = u64 (*)(u64 hunter, u64 hit, u64 answer, u64 sharpness);
using StopFn = u64 (*)(u64 hunter, u64 hit, int answer);
ChooseFn gChoose;
PowerFn gPower;
AnswerFn gAnswer;
StopFn gStop;

bool Own(u64 hunter) { return hunter && hunter == Peek(gHunter) && Peek(gLance); }

int NumberOf(u64 hit) {                                  // 1 for the first hit of a thrust, 2 for the second ...; 0 = not one of ours
    u64 node;
    if (!tInside || !Read(hit + kHitNode, node)) return 0;
    for (int i = 0; i < tPicks.count; ++i) if (tPicks.at[i].node == node && !tPicks.at[i].leave) return tPicks.at[i].hits + 1;
    return 0;
}

void Hit(const Picks& picks, int part, int touched) {
    bool seen = false;
    for (int i = 0; i < picks.count; ++i) seen |= picks.at[i].seen;
    gHitThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    // Without the power hook inside this call the later hits would have full power and could bounce. Better none at all.
    if (!seen && gNotInside.fetch_add(1) + 1 >= 3 && !gHitsOff.exchange(true))
        gHitsOffTold.store("the game made the hits in another place than expected", std::memory_order_release);
    Note n;
    n.kind = Note::Counted;
    n.part = part;
    n.touched = touched;
    n.seen = seen;
    Keep(n);
}

void TouchedWithoutHit(int touched) {                    // too soon, or no new part
    static std::atomic<ULONGLONG> next{0};
    Add(TouchedOnly);
    const ULONGLONG now = GetTickCount64();
    if (now < next.load(std::memory_order_relaxed)) return;
    next.store(now + 1000, std::memory_order_relaxed);
    Note n;
    n.kind = Note::Touching;
    n.touched = touched;
    Keep(n);
}

u64 OnChoose(u64 target) {
    const u64 weapon = Peek(gLance), hunter = Peek(gHunter);
    if (!weapon || !hunter || !target || tInside || !Peek(gHitsHooked) || Peek(gHitsOff) || !Fresh()) return gChoose(target);
    const bool log = LogOn();
    const int touched = log ? CountParts(target, weapon) : 0;
    Picks picks = {};
    Options o;
    if (!BeforeHits(target, hunter, weapon, picks, o)) return gChoose(target);

    tPicks = picks;
    tInside = true;
    const u64 result = gChoose(target);
    picks = tPicks;
    tInside = false;

    int part;
    if (AfterHits(target, hunter, o, picks, part)) Hit(picks, part, touched);
    else if (log && touched > 0) TouchedWithoutHit(touched);
    return result;
}

bool Multiply(u64 at, float factor) {
    float v;
    if (factor == 1 || !Read(at, v) || v == 0 || !std::isfinite(v)) return true;
    return Write(at, v * factor);
}

void ChangePower(u64 hunter, u64 hit) {
    u64 node, unit, copy, target;
    int attack;
    u32 flags;
    Action now;
    i32 previous[2];
    if (!Read(hit + kHitNode, node) || !Read(hit + kHitUnit, unit)) return;
    if (tInside) for (int i = 0; i < tPicks.count; ++i) if (tPicks.at[i].node == node) tPicks.at[i].seen = true;
    if (!Fresh() || !Read(hit + kHitAttack, copy) || !Read(copy + kAttackIndex, attack)) return;
    if (!Read(unit + kUnitFlags, flags) || (flags & kShot)) return;
    if (!Read(hit + kHitTarget, target) || !Read(target + kUnitFlags, flags) || !(flags & kMonster)) return;
    if (!CurrentAction(hunter, now) || !Read(hunter + kBefore, previous)) return;

    const Action before{previous[0], previous[1]};
    const Options o = OptionsNow();
    const int nth = NumberOf(hit);
    const bool lance = unit == Peek(gLance);           // the shield is another unit
    Worth w;
    if (Peek(gKnownActions)) w = WorthOf(now, before, attack, lance, nth, o);
    else if (nth > 1) w.raw = w.status = o.hitPower;
    const float raw = Get<float>(copy + kRaw);
    bool ok = Multiply(copy + kRaw, w.raw);
    ok &= Multiply(copy + kElement, w.raw);
    if (w.status != 1) {
        for (u64 at = kStatus; at < kStatusEnd; at += 4) ok &= Multiply(copy + at, w.status);
        if (Get<i32>(copy + kElementKind) == 5) ok &= Multiply(copy + kDragonSeal, w.status);
    }
    if (nth > 1) ok &= Write(copy + kNoSharpness, u8{1});

    if (!LogOn()) return;
    if (!ok) Add(NotWritten);
    if (*w.why) Add(*w.why == 'c' ? CounterHits : *w.why == 'C' ? ClawHits : FlurryHits);
    Note n;
    n.hit = {.set = now.set, .action = now.id, .beforeSet = before.set, .before = before.id, .attack = attack, .nth = nth,
             .gameCount = Get<i32>(hit + kHitNumber), .motion = MotionId(hunter), .frame = FrameOf(hunter), .raw = raw,
             .rawNow = Get<float>(copy + kRaw), .element = Get<float>(copy + kElement), .rawFactor = w.raw, .statusFactor = w.status,
             .lance = lance, .inside = tInside, .why = w.why};
    Keep(n);
}

u64 OnPower(u64 hunter, u64 hit, u64 kind) {
    const u64 result = gPower(hunter, hit, kind);
    if (Peek(gPowerHooked) && Own(hunter)) ChangePower(hunter, hit);
    return result;
}

u64 OnAnswer(u64 hunter, u64 hit, u64 answer, u64 sharpness) {
    i32 a;                                               // 0 weak, 1 good, 2 very good, 3 bounced
    if (tInside && Own(hunter) && Read(answer, a) && a == 3 && NumberOf(hit) > 1) {
        Write(answer, i32{0});
        Add(NoBounce);
    }
    return gAnswer(hunter, hit, answer, sharpness);
}

u64 OnStop(u64 hunter, u64 hit, int answer) {
    if (!tInside || !hunter || hunter != Peek(gHunter) || NumberOf(hit) <= 1) return gStop(hunter, hit, answer);
    const float length = OptionsNow().hitStop;
    // what is left of the stop of another monster's hit in this frame: it must not become shorter
    int phase;
    const float others = Read(hunter + kStopPhase, phase) && phase == 0 ? Get<float>(hunter + kStopTime) : 0;
    // The game gives thrusts a hit stop only for good hits (1 and 2), not for weak ones (0).
    const u64 result = gStop(hunter, hit, length <= 0 ? 0 : answer == 2 ? 2 : 1);
    if (length <= 0 || length >= 1) return result;
    // shorter, but only when the game has just started this very stop
    u64 node, attack;
    float seconds, left;
    if (Read(hit + kHitNode, node) && Read(node + kNodeAttack, attack) && Read(attack + kStopSeconds, seconds) && Read(hunter + kStopPhase, phase) &&
        phase == 0 && Read(hunter + kStopTime, left) && left == seconds && left > 0) {
        const float now = std::clamp(others, left * length, left);
        if (!Write(hunter + kStopTime, now)) return result;
        Add(StopsShortened);
        Note n;
        n.kind = Note::ShorterStop;
        n.stopWas = left;
        n.stopNow = now;
        Keep(n);
    }
    return result;
}

// ---------- the flurry (the game's thread) ----------
struct Third {                                           // one kind of third thrust
    int action;
    const char* name;
    u32 third, quickA, quickB;                           // motions: the third thrust itself, and the quick ones, in turn
    float thirdLeave, thirdHitEnd, quickFrom, quickLeave, quickHitEnd, endFrom;
    Button holdButton;
};
// Frames: 60 = one second at speed 1. The hit runs from 22 to 32 (straight) and from 16 to 25 (upward); evading is allowed from 36. The motions of
// the first three thrusts are the same movement with different timetables; the quick ones have the attack of the second thrust.
constexpr Third kStraight = {kThrust3, "third thrust", 0xC084, 0xC083, 0xC08E, 30, 32, 14, 28, 32, 33, kTriangle};
constexpr Third kUpward = {kHighThrust3, "third upward thrust", 0xC086, 0xC085, 0xC08F, 24, 25, 7, 21, 25, 27, kCircle};
constexpr float kEvadeFrom = 36, kMovesFrom = 16, kBlend = 4, kEndBlend = 5;

// Allowed inputs of the running motion, one bit each: the lower one of a pair = may be pressed early, the upper one = happens now. The game looks
// at the moves out of the guard before the plain guard. So whenever the guard is allowed, they must be allowed too: otherwise the guard would take
// a press that was meant for one of them. (Guard + triangle: one pair for all four guard dashes.)
constexpr u32 kEarlyEvade = 0x100, kNowEvade = 0x200, kEarlyGuard = 0x1000, kNowGuard = 0x2000, kEarlyDash = 0x100, kNowDash = 0x200;
constexpr u32 kEarlyCounter = 0x400000, kNowCounter = 0x800000, kEarlyRush = 0x10, kNowRush = 0x20;

void OrBits(u64 at, u32 bits) {
    u32 v;
    if (Read(at, v) && (v & bits) != bits) Write(at, v | bits);
}

u64 InputOf(u64 hunter) {                                // the game's own logical buttons, so every key setting works
    const u64 box = Ptr(hunter + kInputBox);
    u64 owner;
    return box && Read(box + kInputOfBox + kInputHunter, owner) && owner == hunter ? box + kInputOfBox : 0;
}

bool IsDown(u64 input, Button b) { return input && Get<u8>(input + kButtons + b * kButtonSize) != 0; }

// The game keeps a press of guard + attack that a move out of the running action asks for. The guard dashes ask for guard + triangle in every
// frame, but start only with the stick: without it nothing would come, so the guard does not wait for them.
bool GuardMoveWaits(u64 hunter) {
    const u64 input = InputOf(hunter);
    u64 asked, seen, kept;
    if (!input || !Read(input + kMovesAsked, asked) || !Read(input + kPressSeen, seen) || !Read(input + kPressKept, kept)) return false;
    return (asked & (seen | kept) & (Get<u8>(input + kStickUsed) ? kGuardMoves : kGuardMoves & ~kGuardDash)) != 0;
}

int EvadeNow(u64 hunter) {                               // the evade that the game would choose for the stick, -1 without stamina
    const u64 input = InputOf(hunter);
    u64 stamina;
    float left;
    if (!input || (Read(hunter + kStamina, stamina) && Read(stamina + kStaminaNow, left) && !(left > 0))) return -1;
    if (!Get<u8>(input + kStickUsed)) return kEvadeNeutral;
    switch (Get<i32>(input + kStickSide)) {
    case 0: return kEvadeFront;
    case 1: return kEvadeRight;
    case 2: return kEvadeBack;
    case 3: return kEvadeLeft;
    default: return kEvadeNeutral;
    }
}

// It is a virtual function: the hunter's method table must name the one that was checked at the start.
bool StartMotion(u64 hunter, u32 motion, float from, float blend) {
    u64 table, function;
    if (!Read(hunter, table) || !Read(table + kMotionSlot, function) || function != Exe() + kMotion.function) return false;
    reinterpret_cast<void (*)(u64, u32, float, u32, u32, float, int)>(function)(hunter, motion, from, 0, 0xFFFF, blend, -1);
    return MotionId(hunter) == motion;
}

class Flurry {
public:
    int flurries = 0, quickThrusts = 0, finished = 0, byGame = 0, byUs = 0, broken = 0, refused = 0;         // for the log

    void Reset(u64 hunter) {                             // forget everything; 0 = the hunter is gone
        if (hunter) TidyUp(hunter);
        step_ = Step::None;
        want_ = Want::None;
        buttonsKnown_ = false;
    }

    void NewQuest() { surprises_ = 0; }

    // Once per tick. ready = the lance is in use, the settings allow it and the game's functions are there.
    void Update(u64 hunter, double dt, bool ready, const Options& o) {
        Now now;
        if (!hunter || !ready || !Look(hunter, now)) {
            if (step_ != Step::None) Reset(hunter);
            return;
        }
        const Third* kind = nullptr;
        if (now.set == kWeaponSet && !now.cutscene)
            for (const Third* k : {&kStraight, &kUpward}) if (now.action == k->action) kind = k;
        Presses(hunter);
        if (!kind || (step_ != Step::None && kind != kind_)) {
            if (step_ != Step::None) ActionChanged(hunter, now);
            if (!kind) return;
        }
        dt = std::isfinite(dt) ? std::clamp(dt, 0.0, 0.2) : 0;
        // the same action from its beginning again, with nothing between that was seen
        if ((step_ == Step::Over || step_ == Step::End) && now.motion == kind->third && now.frame + 5 < lastFrame_ && now.frame < 15) Reset(hunter);
        if (step_ == Step::None) {
            kind_ = kind;
            want_ = Want::None;
            done_ = asked_ = cancelUpdates_ = 0;
            permitted_ = false;
            Expect(kind->third);
            step_ = Step::Third;
            Detail("FLURRY %s begins, motion %X frame %.1f", kind->name, now.motion, now.frame);
        }
        ++updates_;
        stepTime_ += dt;
        switch (step_) {
        case Step::Third: InThird(hunter, now, o); break;
        case Step::Quick: InQuick(hunter, now, dt, o); break;
        case Step::End: InEnd(hunter, now); break;
        case Step::Cancel: InCancel(hunter, now, dt, o); break;
        default: break;
        }
        lastFrame_ = now.frame;
    }

private:
    enum class Step { None, Third, Quick, End, Cancel, Over };
    enum class Want { None, Guard, Evade };
    struct Now {                                         // what the hunter does now
        int set, action, nextSet, nextAction;
        u32 motion;
        float frame;
        bool cutscene;
        bool NextEmpty() const { return nextSet < 0 || nextAction < 0; }
    };

    Step step_ = Step::None;
    Want want_ = Want::None;
    const Third* kind_ = nullptr;
    int done_ = 0;                                       // quick thrusts started
    u32 motion_ = 0;                                     // the motion that must run now
    bool begun_ = false;                                 // its early frames were seen
    int updates_ = 0, cancelUpdates_ = 0, asked_ = 0, surprises_ = 0;
    double cancelTime_ = 0, stepTime_ = 0;
    float lastFrame_ = 0;
    bool guardWas_ = false, evadeWas_ = false, buttonsKnown_ = false, permitted_ = false;
    float measuredFrames_ = 0, firstX_ = 0, firstZ_ = 0; // for the log

    static const char* WantName(Want w) { return w == Want::Guard ? "Guard" : "Evade"; }

    static bool Look(u64 hunter, Now& n) {
        i32 current[2], queued[2];
        u8 scene;
        u64 layer;
        if (!Read(hunter + kCurrent, current) || !Read(hunter + kQueued, queued) || !Read(hunter + addr::Hunter::kMotion, n.motion) ||
            !Read(hunter + kCutscene, scene) || !Read(hunter + addr::Hunter::kAnimLayer, layer) || !Read(layer + addr::AnimLayer::kFrame, n.frame) ||
            !std::isfinite(n.frame))
            return false;
        n.set = current[0];
        n.action = current[1];
        n.nextSet = queued[0];
        n.nextAction = queued[1];
        n.cutscene = scene != 0;
        return true;
    }

    void Presses(u64 hunter) {
        const u64 input = InputOf(hunter);
        if (!input) {
            buttonsKnown_ = false;
            return;
        }
        const bool guard = IsDown(input, kGuardButton) && !IsDown(input, kAimButton), evade = IsDown(input, kEvadeButton);
        if (buttonsKnown_ && step_ != Step::None && step_ != Step::Over) {
            if (evade && !evadeWas_) want_ = Want::Evade;
            else if (guard && !guardWas_) want_ = Want::Guard;
        }
        guardWas_ = guard;
        evadeWas_ = evade;
        buttonsKnown_ = true;
    }

    // ---------- the steps ----------
    void InThird(u64 hunter, const Now& now, const Options& o) {
        // after some moves the game plays a short linking motion first: wait for the thrust itself
        if (now.motion != motion_) return;
        if (now.frame < kind_->thirdLeave) {
            begun_ = true;
            // The game keeps an early press of guard + attack from frame 21 on. The hit stops of the later hits hold the thrust back before that
            // frame, so with guard pressed the hunter gets the time of these stops as well.
            if (want_ == Want::Guard && now.frame >= kMovesFrom) Permit(hunter, 0, 0, kEarlyDash | kEarlyCounter, kEarlyRush);
            return;
        }
        if (want_ == Want::Guard) return BeginCancel("guard pressed during the third thrust");
        // Evade: no flurry. The game keeps a press for itself when it is not too early; it evades as soon as it allows that.
        if (want_ == Want::Evade) {
            if (now.frame >= kEvadeFrom) BeginCancel("evade pressed during the third thrust");
            return;
        }
        // the later hits of the third thrust may still come
        const float leave = o.hits > 1 ? kind_->thirdHitEnd : kind_->thirdLeave;
        if (begun_ && now.frame < leave) return;
        // one tick can jump over many frames (fast attacks, few pictures per second): what counts is that the one before was not late
        if (!begun_ || lastFrame_ >= leave) return Over("the hit of the third thrust was not seen");
        if (!now.NextEmpty()) return Over("the game already has another action in line");
        if (o.hold && !IsDown(InputOf(hunter), kind_->holdButton)) return Over("the attack button is not held");
        done_ = 0;
        ++flurries;
        NextQuick(hunter, now, o);
    }

    void NextQuick(u64 hunter, const Now& now, const Options& o) {
        const u32 motion = done_ % 2 == 0 ? kind_->quickA : kind_->quickB;
        NoteStep(hunter, now, motion);
        if (!StartMotion(hunter, motion, kind_->quickFrom, kBlend)) return Surprise(hunter, "the motion could not be started");
        ++done_;
        ++quickThrusts;
        step_ = Step::Quick;
        Expect(motion);
        EachQuickFrame(hunter, o);
    }

    void InQuick(u64 hunter, const Now& now, double dt, const Options& o) {
        if (now.motion != motion_) return Surprise(hunter, "another motion runs");
        const float leave = o.flurryPierce && o.hits > 1 ? kind_->quickHitEnd : kind_->quickLeave;
        // at a very high speed the first tick after the start is already behind the hit: no surprise when the frame fits to start and speed
        const float speed = Get<float>(hunter + addr::Hunter::kSpeedProduct);
        if (now.frame < leave || (updates_ == 1 && now.frame <= kind_->quickFrom + 2 + 1.5f * static_cast<float>(dt * 60) * speed)) begun_ = true;
        else if (!begun_ && updates_ > 3) return Surprise(hunter, "the motion did not start where it should");
        const bool over = begun_ && now.frame >= leave;
        if (done_ > 1 || over) {
            PermitAll(hunter);
            if (want_ != Want::None) return BeginCancel(want_ == Want::Guard ? "guard pressed" : "evade pressed");
        } else {
            Permit(hunter, kEarlyEvade, kEarlyGuard, kEarlyDash | kEarlyCounter, kEarlyRush);
        }
        if (over && !now.NextEmpty()) return Over("the game has another action in line");
        if (over && done_ >= std::clamp(o.thrusts, 1, 5)) return ToEnd(hunter, now, kind_->endFrom, "all quick thrusts done");
        if (over && o.hold && !IsDown(InputOf(hunter), kind_->holdButton)) return ToEnd(hunter, now, kind_->endFrom, "the attack button was let go");
        if (over) NextQuick(hunter, now, o);
        else EachQuickFrame(hunter, o);
    }

    void ToEnd(u64 hunter, const Now& now, float from, const char* why) {
        NoteStep(hunter, now, kind_->third);
        UndoSpeedFactor(hunter);
        if (!StartMotion(hunter, kind_->third, from, kEndBlend)) return Surprise(hunter, "the end of the thrust could not be started");
        ++finished;
        step_ = Step::End;
        Expect(kind_->third);
        Detail("FLURRY end (%s), %d quick thrusts", why, done_);
    }

    // the end of the third thrust: guard, evade and the moves out of the guard stay allowed until it is over
    void InEnd(u64 hunter, const Now& now) {
        if (now.motion != motion_) {
            Over("another motion runs at the end");
            TidyUp(hunter);
            return;
        }
        PermitAll(hunter);
        if (want_ != Want::None) BeginCancel(want_ == Want::Guard ? "guard pressed at the end" : "evade pressed at the end");
    }

    void BeginCancel(const char* why) {
        step_ = Step::Cancel;
        cancelUpdates_ = asked_ = 0;
        cancelTime_ = 0;
        Detail("FLURRY cancel: %s, after %d quick thrusts", why, done_);
    }

    // First the game gets a moment to start the guard or evade itself (the inputs are allowed). Then it is asked for directly.
    void InCancel(u64 hunter, const Now& now, double dt, const Options& o) {
        PermitAll(hunter);
        if (done_ > 0 && !o.stepForward) StandStill(hunter);
        cancelTime_ += dt;
        if (++cancelUpdates_ < 3 || cancelTime_ < 0.03) return;
        // guard + attack was pressed: the game starts that move itself after its own short wait, and a guard now would come before it
        if (want_ == Want::Guard && cancelTime_ < 0.25 && GuardMoveWaits(hunter)) return;
        if (!now.NextEmpty()) {
            if (cancelTime_ > 0.5) Over("another action stays in line");
            return;
        }
        const int action = want_ == Want::Guard ? kGuardStart : EvadeNow(hunter);
        if (action >= 0 && asked_ < 6) {
            ++asked_;
            const bool accepted = StartAction(hunter, kWeaponSet, action);
            Detail("asked the game for action %d:%d: %s", kWeaponSet, action, accepted ? "accepted" : "refused");
            if (accepted) return;
        }
        // not possible (no stamina, or refused): the end of the thrust, where the game allows everything as usual
        ++refused;
        want_ = Want::None;
        if (done_ == 0) Over("guard or evade was refused");
        else ToEnd(hunter, now, kEvadeFrom, action < 0 ? "no stamina to evade" : "guard or evade was refused");
    }

    void ActionChanged(u64 hunter, const Now& now) {
        const bool cancel = step_ == Step::Cancel;
        if (cancel) ++(asked_ > 0 ? byUs : byGame);
        else if (step_ == Step::Quick) ++broken;
        if (done_ > 0 || cancel)
            Detail("FLURRY left for %d:%d after %d quick thrusts%s", now.set, now.action, done_,
                   !cancel ? step_ == Step::Quick ? ", in a quick thrust" : "" : asked_ > 0 ? " (asked for by the mod)" : " (by the game itself)");
        Reset(hunter);
    }

    void Over(const char* why) {
        Detail("FLURRY over: %s", why);
        step_ = Step::Over;
    }

    void Surprise(u64 hunter, const char* why) {
        TidyUp(hunter);
        ++broken;
        Over(why);
        if (++surprises_ < 3) return;
        surprises_ = 0;
        gFlurryOff.store(true, std::memory_order_relaxed);
        Log("the flurry is off until the next quest: %s", why);
    }

    void Expect(u32 motion) {
        motion_ = motion;
        begun_ = false;
        updates_ = 0;
        stepTime_ = 0;
    }

    void NoteStep(u64 hunter, const Now& now, u32 next) {
        if (!LogOn()) return;
        const float x = Get<float>(hunter + addr::Unit::kPosition), z = Get<float>(hunter + addr::Unit::kPosition + 8);
        char moved[96] = "";
        if (done_ > 0)
            std::snprintf(moved, sizeof moved, ", hunter moved %.1f, %.0f ms for %.1f frames", std::hypot(x - firstX_, z - firstZ_), stepTime_ * 1000,
                          now.frame - measuredFrames_);
        Detail("FLURRY step %d: motion %X frame %.1f -> motion %X%s, speed %.2f", done_, now.motion, now.frame, next, moved,
               Get<float>(hunter + addr::Hunter::kSpeedProduct));
        firstX_ = x;
        firstZ_ = z;
        measuredFrames_ = kind_->quickFrom;
    }

    // ---------- what is written into the hunter, always for one frame only ----------
    void EachQuickFrame(u64 hunter, const Options& o) {
        SpeedFactor(hunter, o.flurrySpeed);              // the game sets it back to 1 in every frame; hit stop and other mods stay in
        if (!o.stepForward) StandStill(hunter);
    }

    // the switch the game itself sets for motions that must not move the hunter; it goes back by itself in the next frame
    static void StandStill(u64 hunter) {
        // the game would call this function when the switch changes. There is none for this switch; if there is one, leave it alone
        u64 call;
        if (!Read(hunter + kHoldCall + kHoldStepBit * 8, call) || call) return;
        OrBits(hunter + kHold, 1u << kHoldStepBit);
        OrBits(hunter + kHoldNext, 1u << kHoldStepBit);
    }

    void Permit(u64 hunter, u32 evade, u32 guard, u32 moves, u32 rush) {
        const u64 box = Ptr(hunter + kPermits);
        if (!box) return;
        OrBits(box + 8, evade);
        OrBits(box + 0xC, guard);
        OrBits(box + 0x10, moves);
        OrBits(box + 0x14, rush);
        permitted_ = true;
    }

    void PermitAll(u64 hunter) {
        Permit(hunter, kEarlyEvade | kNowEvade, kEarlyGuard | kNowGuard, kEarlyDash | kNowDash | kEarlyCounter | kNowCounter, kEarlyRush | kNowRush);
    }

    // The motions write all of these bits themselves in every frame, except the one for an early guard: that one is taken back.
    void TidyUp(u64 hunter) {
        UndoSpeedFactor(hunter);                         // only when the game did not use it yet
        if (!permitted_) return;
        permitted_ = false;
        const u64 box = Ptr(hunter + kPermits);
        u32 v;
        if (box && Read(box + 0xC, v) && (v & kEarlyGuard)) Write(box + 0xC, v & ~kEarlyGuard);
    }
};
Flurry gFlurry;

// ---------- the game's thread ----------
QuestWatch gQuestWatch;
int gQuestId = -1;
double gLookAgainAt, gLastTick;
u64 gListSeen;
Action gActionNow;

void Summary(const char* why) {
    if (!LogOn()) return;
    WriteNotes();
    Totals t;
    {
        ThrustTurn turn;
        t = gTotals;
    }
    Detail("SUMMARY (%s), quest %d, since the start of the game: first hits %lld, later hits %lld (new part %lld, same part %lld), most hits of one "
           "thrust %d, most parts of one thrust %d, frames waited %lld, hits the target did not take %lld", why, gQuestId, t.first, t.later,
           t.newParts - t.first, t.sameParts, t.mostHits, t.mostParts, t.waited, t.notTaken);
    const Flurry& f = gFlurry;
    Detail("  flurries %d, quick thrusts %d, to the end %d, left by the game's guard or evade %d, by the mod's %d, broken off %d, refused %d; "
           "threads: tick %lu, hits %lu", f.flurries, f.quickThrusts, f.finished, f.byGame, f.byUs, f.broken, f.refused, GetCurrentThreadId(),
           Peek(gHitThread));
    char line[400];
    int n = 0;
    for (int i = 0; i < kCounts; ++i)
        n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), "%s%s %d", i ? ", " : "", kCountNames[i], gCounts[i].exchange(0));
    Detail("  since the last summary: %s", line);
}

void ForgetStops() {                                     // every part that stopped itself may work again
    gHitsOff.store(false, std::memory_order_relaxed);
    gHitsOffTold.store(nullptr, std::memory_order_relaxed);
    gFlurryOff.store(false, std::memory_order_relaxed);
    gNotInside.store(0, std::memory_order_relaxed);
    gFlurry.NewQuest();
    ForgetThrusts();
}

void WatchQuests() {
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        const char* const ended = e == QuestEvent::Left ? "quest left" : e == QuestEvent::Returned ? "returned from the quest" :
                                  e == QuestEvent::Abandoned ? "quest abandoned" : e == QuestEvent::Cancelled ? "quest cancelled" : nullptr;
        if (!ended && e != QuestEvent::Entered) continue;
        if (ended) Summary(ended);
        ForgetStops();
        if (ended) continue;
        gQuestId = gQuestWatch.id;
        Detail("QUEST %d entered", gQuestId);
    }
}

// "WP_06::STAB1" -> "STAB1"; null = it cannot be read
const char* NameOf(u64 hunter, const Action& a, char (&full)[96]) {
    if (!ActionName(hunter, a.set, a.id, full, sizeof full)) return nullptr;
    const char* const at = std::strstr(full, "::");
    return at ? at + 2 : full;
}

// Are the action numbers the ones of the unchanged game?
void LookAtActions(u64 hunter, double now) {
    u64 list;
    int count;
    if (!Read(hunter + kWeaponList, list) || !Read(hunter + kWeaponList + addr::Actions::kListCount, count)) return;
    if (list != gListSeen) {
        gListSeen = list;
        gKnownActions.store(false, std::memory_order_relaxed);
        gLookAgainAt = 0;
    }
    if (Peek(gKnownActions) || now < gLookAgainAt) return;
    gLookAgainAt = now + 0.5;
    for (const Known& k : kKnownActions) {
        char full[96];
        const char* const found = NameOf(hunter, {kWeaponSet, k.id}, full);
        if (found && !std::strcmp(found, k.name)) continue;
        if (!found && k.id < count) return;              // still loading: look again
        if (!gToldActions.exchange(true))
            Log("the Lance's actions are not as expected (%d is %s, not %s): the flurry and the stronger counters are off", k.id,
                found ? found : "missing", k.name);
        return;
    }
    gKnownActions.store(true, std::memory_order_relaxed);
    Detail("the Lance's actions are as expected");
}

// Hanging on the monster and moving there. The hunter can fall off and run without any action of the weapon, and a START is a new grapple.
bool Clings(u64 hunter, const Action& a) {
    char full[96];
    const char* const name = NameOf(hunter, a, full);
    return name && !std::strncmp(name, "CLAW_EM_STICK_", 14) && std::strncmp(name, "CLAW_EM_STICK_START", 19) != 0;
}

// What happened just before: a blocked hit, or the Counter Claw until the hunter is off the monster again.
void FollowActions(u64 hunter) {
    Action now;
    if (!CurrentAction(hunter, now) || (now.set == gActionNow.set && now.id == gActionNow.id)) return;
    const bool was = Peek(gAfterCounterClaw), weapon = now.set == kWeaponSet;
    bool claw = was;
    if (weapon) claw = now.id == kCounterClawHit || now.id == kCounterClawStick || (now.id == kClawAttack && was);
    else if (was) claw = now.set == kCommonSet && Clings(hunter, now);
    // One blocked hit counts for one thrust, also when the power guard lies between them.
    const bool used = gActionNow.set == kWeaponSet && (gActionNow.id == kFullCounter || gActionNow.id == kLeapingThrust);
    const bool block = weapon && (IsBlockedHit(now.id) || (Peek(gAfterBlock) && !used && KeepsBlockedHit(now.id)));
    gAfterCounterClaw.store(claw, std::memory_order_relaxed);
    gAfterBlock.store(block, std::memory_order_relaxed);
    if (LogOn() && (weapon || was || gActionNow.set == kWeaponSet)) {
        char full[96];
        const char* const name = NameOf(hunter, now, full);
        Detail("ACTION %d:%d %s%s%s", now.set, now.id, name ? name : "?", block ? " [blocked]" : "", claw ? " [Counter Claw]" : "");
    }
    gActionNow = now;
}

void Follow(u64 hunter, double dt, double now) {
    gTicks.fetch_add(1, std::memory_order_relaxed);
    if (hunter != Peek(gHunter)) {
        gLance.store(0, std::memory_order_relaxed);
        gFlurry.Reset(0);
        ForgetThrusts();
        gAfterBlock.store(false, std::memory_order_relaxed);
        gAfterCounterClaw.store(false, std::memory_order_relaxed);
        gActionNow = {};
        gHunter.store(hunter, std::memory_order_relaxed);
    }
    const u64 weapon = hunter ? WeaponOf(hunter) : 0, lance = weapon && WeaponType(weapon) == kLance ? weapon : 0;
    if (lance != Peek(gLance)) {
        gLance.store(lance, std::memory_order_relaxed);
        gKnownActions.store(false, std::memory_order_relaxed);
        gLookAgainAt = 0;
        gAfterBlock.store(false, std::memory_order_relaxed);
        gAfterCounterClaw.store(false, std::memory_order_relaxed);
        Detail("%s", lance ? "the lance is in use" : "no lance in use");
    }
    const Options& o = gOptions;                         // written in this thread only
    if (!lance) return gFlurry.Update(0, dt, false, o);
    LookAtActions(hunter, now);
    FollowActions(hunter);
    gFlurry.Update(hunter, dt, Peek(gFlurryReady) && !Peek(gFlurryOff) &&
                                   Peek(gKnownActions) && Peek(gEnabled) && o.thrusts > 0, o);
}

void Tick() {
    const double now = Seconds();
    WatchQuests();
    if (const char* why = gHitsOffTold.exchange(nullptr, std::memory_order_acquire))
        Log("several hits per thrust are off until the next quest: %s", why);
    gBeat.store(GetTickCount64(), std::memory_order_release);
    Follow(MainPlayer(), std::max(0.0, now - gLastTick), now);
    gLastTick = now;
    if (LogOn()) WriteNotes();
}

void Changed() {
    const Setting* const s = gSettings;
    AcquireSRWLockExclusive(&gOptionsLock);
    gOptions = {.hits = s[kHits].I(), .thrusts = s[kThrusts].I(), .samePart = s[kSamePart].On(), .flurryPierce = s[kFlurryPierce].On(),
                .stepForward = s[kStepForward].On(), .hold = s[kHoldToContinue].On(), .hitPower = s[kHitPower].F(), .hitStop = s[kHitStop].F(),
                .gap = s[kHitGap].F(), .flurrySpeed = s[kFlurrySpeed].F(), .flurryPower = s[kFlurryPower].F(), .counterPower = s[kCounterPower].F(),
                .clutchPower = s[kClutchPower].F()};
    ReleaseSRWLockExclusive(&gOptionsLock);
    const bool on = s[kEnabled].On();
    if (on && !gEnabled.exchange(on, std::memory_order_relaxed)) ForgetStops();      // switched off and on again: every part gets a new chance
    gEnabled.store(on, std::memory_order_relaxed);
}

HookRequest HookOf(const Place& place, void* detour, void** original) {
    HookRequest r{{Exe() + place.function, {}, place.cut}, detour, original, place.name, HookState::Busy};
    for (unsigned i = 0; i < std::size(r.spot.start); ++i) r.spot.start[i] = static_cast<u8>(std::strtoul(place.bytes + 3 * i, nullptr, 16));
    return r;
}

bool Start() {
    const bool power = SameCode(kPower), answer = SameCode(kAnswer), stop = SameCode(kStop), choose = SameCode(kChoose);
    const bool motion = SameCode(kMotion), action = SameCode(kAction);
    HookRequest hooks[] = {HookOf(kPower, reinterpret_cast<void*>(&OnPower), reinterpret_cast<void**>(&gPower)),
                           HookOf(kAnswer, reinterpret_cast<void*>(&OnAnswer), reinterpret_cast<void**>(&gAnswer)),
                           HookOf(kStop, reinterpret_cast<void*>(&OnStop), reinterpret_cast<void**>(&gStop)),
                           HookOf(kChoose, reinterpret_cast<void*>(&OnChoose), reinterpret_cast<void**>(&gChoose))};
    // Several hits need all four: without the power hook the later hits would be too strong. The power alone is of use for the counters.
    // A hook that ended up on top of another mod's one (put there in this very moment) only passes the calls on.
    bool hits = power && answer && stop && choose && InstallHooks(hooks, static_cast<int>(std::size(hooks)));
    const bool powerIn = (hits || (power && InstallHooks(hooks, 1))) && hooks[0].state == HookState::Ok;
    for (const HookRequest& h : hooks) hits = hits && h.state == HookState::Ok;
    gPowerHooked.store(powerIn, std::memory_order_relaxed);
    gHitsHooked.store(hits, std::memory_order_relaxed);
    gFlurryReady.store(motion && action, std::memory_order_relaxed);
    if (!hits) Log("several hits per thrust do not work in this start of the game");
    if (!powerIn) Log("the power settings do not work in this start of the game");
    if (!motion || !action) Log("the flurry does not work in this start of the game");
    gReady.store(powerIn || (motion && action), std::memory_order_release);
    return Peek(gReady);
}

void Stop() {                                            // the hooks then only pass the calls on
    gReady.store(false, std::memory_order_release);
    gLance.store(0, std::memory_order_relaxed);
    if (const u64 hunter = gHunter.exchange(0)) gFlurry.Reset(hunter == MainPlayer() ? hunter : 0);
    Summary("stopped");
}

// The line in the menu. The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    int n = 0;
    const auto add = [&](const char* english, const char* japanese, const char* mark = "") {         // whole sentences only
        const char* const text = ja ? japanese : english;
        const int length = static_cast<int>(std::strlen(text));
        if (n + length + 3 > size) return;
        n += std::snprintf(to + n, static_cast<std::size_t>(size - n), "%s%s%s", n ? "\n" : "", mark, text);
    };
    const auto warn = [&](const char* english, const char* japanese) { add(english, japanese, LWY_WARN); };
    to[0] = 0;
    if (!gReady.load(std::memory_order_acquire))
        return add("Stopped, nothing is changed. LancePierceFlurry.log says why.",
                   "止まっていて、何も変えていません。わけは LancePierceFlurry.log に出ています。");
    if (!Peek(gEnabled)) return;
    if (!Peek(gHunter)) add("Waiting for your hunter.", "ハンターが出るのを待っています。");
    else if (!Peek(gLance)) add("Works when you hold a Lance.", "ランスを持つと働きます。");
    else add("You hold a Lance: working.", "ランスを持っています。働いています。");
    if (!Peek(gHitsHooked))
        warn("Several hits per thrust do not work: the game's code was not found, or another mod changed it.",
             "突きが何度も当たる働きは使えません。ゲームのプログラムが見つからないか、ほかの MOD が変えています。");
    else if (Peek(gHitsOff))
        warn("Several hits per thrust are off until the next quest because of a problem.", "突きが何度も当たる働きは、問題があったので、次のクエストまで止めています。");
    if (!Peek(gPowerHooked))
        warn("The power settings do not work: the game's code was not found, or another mod changed it.",
             "威力の設定は使えません。ゲームのプログラムが見つからないか、ほかの MOD が変えています。");
    if (!Peek(gFlurryReady))
        warn("The flurry does not work: the game's code was not found, or another mod changed it.",
             "連続突きは使えません。ゲームのプログラムが見つからないか、ほかの MOD が変えています。");
    else if (Peek(gFlurryOff))
        warn("The flurry is off until the next quest because of a problem.", "連続突きは、問題があったので、次のクエストまで止めています。");
    if (Peek(gToldActions) && !Peek(gKnownActions))
        warn("Another mod changed the Lance's actions: the flurry and the stronger counters are off.",
             "ほかの MOD がランスの動きを変えているので、連続突きと、カウンターの威力は止めています。");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "LancePierceFlurry", .version = MOD_VERSION, .splDll = "LancePierceFlurry.dll",
    .titleEn = "Lance Pierce and Flurry", .titleJa = "ランスの貫通と連続突き",
    .aboutEn = "Lance thrusts pierce and hit several times, the third thrust becomes a flurry, and counters hit harder.",
    .aboutJa = "ランスの突きが貫通して何度も当たり、三段目は連続突きになります。カウンターの威力も上がります。",
    .settings = gSettings, .settingCount = kSettingCount,
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
