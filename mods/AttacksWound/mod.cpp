// Normal Attacks Wound Monsters (AttacksWound), the version for Stracker's Loader.
//
// With the skill Clutch Claw Boost (the Shaver Jewel) equipped, your attacks wound too: each time you have dealt n% of a monster's maximum
// health to one of its parts (3% unless you change it), your next hit there wounds (tenderizes) the part, as the clutch claw would.
//
// How it works: two hooks let the game handle each of your hits first and then add up the damage you dealt to every part. When the sum
// reaches n% of the monster's maximum health, the part is due. The next hit on it calls the game's own function that makes a wound, for the
// spot that belongs to the part and hitzone that was hit. It is the game's own wound, with the same look, effect and duration. Its sound is
// played a few more times in the same moment, which is heard as one louder sound.
//
// What counts
//   - All hits the game credits to your hunter: weapon, arrows and ammo, kinsect, slinger, barrels; raw and element damage. Palicoes and
//     other hunters do not count.
//   - Hits on a place that is wounded are not added, so no wound is saved up while one is open.
//   - The sum starts at 0 after each wound, also when the clutch claw or another hunter made it. What was dealt above the limit, and the hit
//     that makes the wound, are not carried over.
//   - The maximum health is read at every hit. It is the monster's real one, raised for a party as the game does it.
//
// With other hunters: one hunter's PC runs a monster. When it is yours, the game itself tells the others about the wound. When it is another
// one, the game does not run its hit function here, so your hits are read where the game shows their damage. The wound is then on your PC
// only: you see it and your hits get its bonus, the others do not have it.
//
// The game's function trusts the data it works on, and a wrong one would end the game. So everything it uses is checked by type and size
// before every call, in the same moment and thread. One check that fails = no call.
#include "../../base/lwy_game.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- the game's code: the same places as the SharpPluginLoader version checks ----------
struct Place {
    u64 rva;
    unsigned size, anyAt;                // the 4 bytes at anyAt may be anything; 0 = there are none
    u8 bytes[88] = {};
    template <std::size_t N>
    constexpr Place(u64 where, const u8 (&code)[N], unsigned any = 0) : rva(where), size(N), anyAt(any) {
        for (std::size_t i = 0; i < N; ++i) bytes[i] = code[i];
    }
};

constexpr u64 kMakeWound = 0xAFC770, kPlaySound = 0x1CC42C0;
constexpr Place kHit{0x2C66B0, {0x48, 0x8B, 0xC4, 0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC,
                                0xB8, 0x00, 0x00, 0x00, 0x4C, 0x8B, 0x6A, 0x28, 0x49, 0x8B, 0xE8, 0x4C, 0x8B, 0x3A, 0x48, 0x8B, 0xF2}};
constexpr Place kShow{0x2C3030, {0x40, 0x55, 0x56, 0x41, 0x55, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xF2,
                                 0x4C, 0x8B, 0xE9, 0x48, 0x8B, 0x51, 0x08, 0x49, 0x8B, 0xE8, 0x48, 0x8B, 0x0D}};
constexpr Place kWoundControl{0xAFC3D0, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x89, 0x91,
                                         0x98, 0x04, 0x00, 0x00, 0x48, 0x8B, 0xDA, 0x48, 0x8B, 0xF9, 0x48, 0x85, 0xD2}};
constexpr int kCut = 5;                  // the hooks move whole instructions from here on

// Compared at the start and again before every wound.
constexpr Place kWoundCode[] = {
    {kMakeWound, {0x85, 0xD2, 0x0F, 0x88, 0xC1, 0x00, 0x00, 0x00, 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC,
                  0x50, 0x45, 0x33, 0xC9, 0x0F, 0x57, 0xD2, 0x8B, 0xFA, 0x48, 0x8B, 0xD9, 0xE8, 0xAE, 0x00, 0x00, 0x00}},
    {0xAFC840, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x81, 0xEC,
                0x50, 0x01, 0x00, 0x00, 0x8B, 0xFA, 0x48, 0x8B, 0xD9, 0xE8, 0xD4, 0xFC, 0xFF, 0xFF}},
    {0xAFC530, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89,
                0x74, 0x24, 0x18, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30}},
    {0x1CB7330, {0x48, 0x8B, 0x81, 0xE0, 0x89, 0x00, 0x00, 0x48, 0x8B, 0x80, 0x08, 0x01, 0x00, 0x00, 0xC3}},
    // the game's answer to "does this PC run the monster?" and the two functions it asks (RunsHere reads the same places)
    {0x1BAFFD0, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x33, 0xD2, 0x48, 0x8B, 0x0D, 0xD6, 0x46, 0x61,
                 0x03, 0xE8, 0x39, 0x27, 0xF5, 0xFF, 0x84, 0xC0, 0x74, 0x1D, 0x48, 0x8B, 0x0D, 0xC6, 0x46, 0x61, 0x03,
                 0x33, 0xD2, 0xE8, 0xF7, 0x07, 0xF5, 0xFF, 0x3B, 0x83, 0xB4, 0xD6, 0x01, 0x00, 0x0F, 0x94, 0xC0}},
    {0x1CBB480, {0x48, 0x8B, 0x89, 0x78, 0x22, 0x01, 0x00, 0x48, 0x85, 0xC9, 0x0F, 0x85, 0x40, 0x4B, 0xEF, 0xFF}},
    {0x1B007F0, {0x81, 0xFA, 0x80, 0x00, 0x00, 0x00, 0x75, 0x06, 0x8B, 0x91, 0xBC, 0x49, 0x05, 0x00, 0x48, 0x8B, 0x05, 0xB3,
                 0x3E, 0x6C, 0x03, 0x8B, 0xCA, 0x48, 0x8B, 0x84, 0xC8, 0x58, 0x02, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x10,
                 0x48, 0x8B, 0x40, 0x10, 0x48, 0x85, 0xC0, 0x74, 0x07, 0x8B, 0x80, 0xEC, 0xBF, 0x00, 0x00, 0xC3}},
    {0x1B02720, {0x81, 0xFA, 0x80, 0x00, 0x00, 0x00, 0x75, 0x06, 0x8B, 0x91, 0xBC, 0x49, 0x05, 0x00, 0x83, 0xFA, 0x02, 0x73,
                 0x60, 0x4C, 0x8B, 0x05, 0x00, 0x00, 0x00, 0x00, 0x33, 0xC0, 0x49, 0x8B, 0x88, 0x58, 0x02, 0x00, 0x00, 0x48,
                 0x85, 0xC9, 0x75, 0x04, 0x8B, 0xC8, 0xEB, 0x04, 0x48, 0x8B, 0x49, 0x10, 0x4D, 0x8B, 0x80, 0x60, 0x02, 0x00,
                 0x00, 0x4D, 0x85, 0xC0, 0x74, 0x04, 0x49, 0x8B, 0x40, 0x10, 0x83, 0xFA, 0x01, 0x75, 0x0F, 0x48, 0x85, 0xC0, 0x74, 0x29,
                 0x0F, 0xB6, 0x80, 0xF0, 0xBF, 0x00, 0x00, 0x22, 0xC2, 0xC3}, 22},
    {0x1CB4060, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x01, 0x8B, 0xDA, 0xFF, 0x90, 0x58,
                 0x09, 0x00, 0x00, 0x48, 0x8B, 0x80, 0x60, 0x03, 0x00, 0x00, 0x48, 0x8B, 0x04, 0xD8}},
};
// Compared at the start and again before every use. When it differs, only the extra sound is left out.
constexpr Place kSoundCode[] = {
    {kPlaySound, {0x40, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xA9, 0x48, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00, 0xF3, 0x0F, 0x10, 0x05, 0xBA, 0xA5, 0x31, 0x02,
                  0x41, 0x8B, 0xC0, 0xF3, 0x0F, 0x10, 0x0D, 0xB3, 0xA5, 0x31, 0x02, 0x45, 0x33, 0xC0, 0x48, 0x8B, 0x89, 0x18, 0x0A, 0x00, 0x00}},
    {kPlaySound + 0xC6, {0x48, 0xC7, 0x45, 0x47, 0x02, 0x00, 0x00, 0x00, 0xE8, 0xAD, 0x85,
                         0x64, 0xFF, 0x48, 0x81, 0xC4, 0xB0, 0x00, 0x00, 0x00, 0x5D, 0xC3}},
    {0x130C940, {0x48, 0x83, 0xC1, 0x60, 0xE9, 0x47, 0x39, 0xFF, 0x00}},
    {0x2300290, {0x4C, 0x8B, 0xDC, 0x56, 0x41, 0x54, 0x41, 0x55, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x58, 0x33, 0xC0, 0x40, 0x32, 0xF6, 0x4D,
                 0x8B, 0xE0, 0x44, 0x8B, 0xFA, 0x4C, 0x8B, 0xE9, 0x89, 0x84, 0x24, 0x98, 0x00, 0x00, 0x00, 0x39, 0x41, 0x10}},
};

// ---------- the game's data ----------
// the hunter
constexpr u64 kSkills = 0x126D8, kSkillRows = 0x84, kSkillRowSize = 0x18;                // one row number per skill, 0 = not equipped
constexpr u64 kClutchClawBoost = 223;
constexpr u64 kClaw = 0x8918, kClawMonster = 0x18A0, kClawSpot = 0x18B8;
// a hit. The attacker is the hunter also for what he shot, threw or placed, and for his kinsect
constexpr u64 kHitAttacker = 0x00, kHitNode = 0x28, kHitClawTear = 0x70, kHitOnWound = 0x9C, kHitPosition = 0xE0;
constexpr u64 kNodePart = 0x60, kNodeZone = 0x70, kNodePart2 = 0x80, kNodeZone2 = 0x90;  // a broken part can hand over to the second pair
constexpr u64 kResultDamage = 0x04, kResultElement = 0x0C;
// the damage side of a monster
constexpr u64 kDamageMonster = 0x08, kPartCount = 0x3EE0, kNoWoundNow = 0x4408, kPartSize = 0x1F8, kPartUsesSecond = 0x208;
// a monster
constexpr u64 kWounds = 0x1C450;                                                         // the wound control, part of the monster
constexpr u64 kTuning = 0x89E0, kHealthMax = 0x60, kHealthNow = 0x64, kState = 0x1EA80, kSpotBits = 0x1CEB8, kEffects = 0x8A30;
constexpr u64 kJointIndex = 0x4B0, kJoints = 0x4A8, kMatrix = 0x1D0, kPosition = 0x240;
constexpr u32 kDying = 0x40400;                                                          // bits of kState
// the wound control: 16 places for active wounds, and a ring of their numbers in the order they were made
constexpr u64 kSlots = 0x08, kRing = 0x408, kOwner = 0x498, kCounter = 0x4A8;
constexpr int kSlotCount = 16;
struct Slot { u8 a[8]; float time; u8 b[0x24]; i32 spot; u32 number; u8 renewed, c[7]; };
struct Ring { u32 slot[kSlotCount]; u64 head, count; };
static_assert(sizeof(Slot) == 0x40 && offsetof(Slot, spot) == 0x30 && offsetof(Slot, renewed) == 0x38 && sizeof(Ring) == 0x50);
// the table of wound spots
constexpr u64 kTable = 0x108, kTableSpots = 0x348, kTableScars = 0x388, kArrayData = 0x18;
constexpr u32 kMaxSpots = 255, kMaxScars = 4096;
struct Spot {                            // a place that can be wounded
    u64 table;
    i32 joint, a;
    float offset[3];
    i32 b;
    u8 mode, c[0x37];                    // 0 = the offset turns with the joint
    i32 bit, d[3];
    struct { i32 number, e[3]; } part[8], zone[8];       // the (part, hitzone) pairs it belongs to; below 0 = empty
    i32 f[2], scar, group, g[2];         // two spots of one group share one wound
};
static_assert(sizeof(Spot) == 0x180 && offsetof(Spot, mode) == 0x20 && offsetof(Spot, bit) == 0x58 && offsetof(Spot, part) == 0x68 &&
              offsetof(Spot, zone) == 0xE8 && offsetof(Spot, scar) == 0x170);
// what the objects must point to: classes, and entries of the monster's method table
constexpr u64 kTuningClass = 0x33E2898, kTableClass = 0x33E3280, kArrayClass = 0x2F0EFF8, kSpotClass = 0x333C3E0, kScarClass = 0x33E3100;
constexpr u64 kSoundsClass = 0x324C3E8;
struct Entry { u64 at, function; };
constexpr Entry kTableGetter{0x958, 0x1CB7330}, kSpotUsable{0x4B8, 0x1CB9050}, kAfterWound{0x8B0, 0x23D430}, kJointMatrix{0x120, 0x2236850};
constexpr Entry kSoundEntry{0x408, kPlaySound};
constexpr u64 kMonsterSounds = 0xA18, kSoundCount = 0x70, kSoundData = 0x80, kMakeEffect = 0x108;
constexpr u64 kExeSize = 0x55D3000;
// which hunter's PC runs a monster
constexpr u64 kFirstSession = 0x258, kSecondSession = 0x260, kSessionData = 0x10, kOnline = 0xBFF0, kMember = 0xBFEC, kRunner = 0x1D6B4;
constexpr u64 kSessionKind = 0x549BC;

// ---------- settings ----------
void State(char* to, int size, bool ja);
constexpr const char* kSoundEn[] = {"Normal", "Louder", "Loudest", nullptr};
constexpr const char* kSoundJa[] = {"ふつう", "大きめ", "もっと大きく", nullptr};
constexpr int kMoreSounds[] = {0, 2, 4};         // on top of the game's own one: 2 more = about twice as loud to the ear

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "HealthPercent", .kind = Kind::Float, .value = 3, .low = 1, .high = 10, .step = 0.5,
     .en = "Damage needed", .ja = "傷が付くまで",
     .helpEn = "Deal this share of the monster's maximum health to one part, and your next hit there wounds it.",
     .helpJa = "同じ部位に、モンスターの最大体力のこの割合のダメージを与えると、次の攻撃で傷が付きます。",
     .formatEn = "%.1f%%", .formatJa = "%.1f%%", .defaultEn = "3%", .defaultJa = "3%"},
    // for those who know the words of the SharpPluginLoader version
    {.section = "Settings", .kind = Kind::Heading, .flags = kIniOnly,
     .helpEn = "WoundSound is a number here, not a word: 1 for \"normal\", 2 for \"louder\", 3 for \"loudest\"."},
    {.section = "Settings", .key = "WoundSound", .kind = Kind::Choice, .value = 1, .low = 1, .en = "Wound sound", .ja = "傷が付いた音",
     .helpEn = "How loud the wounds made by this mod sound. Normal is the game's own loudness.",
     .helpJa = "この MOD で傷が付いたときの音の大きさです。「ふつう」は、ゲームのままの大きさです。",
     .choicesEn = kSoundEn, .choicesJa = kSoundJa},
};
Setting &gOn = gSettings[0], &gHealthPercent = gSettings[2], &gWoundSound = gSettings[4];

// ---------- what the hooks read: written in the game's thread ----------
std::atomic<bool> gReady{false}, gEnabled{false}, gInQuest{false};           // gInQuest: also on an expedition and in the Guiding Lands
std::atomic<bool> gSkill{false};
std::atomic<double> gLastTick{-100.0};
std::atomic<u64> gPlayer{0};
std::atomic<float> gPercent{3.0f};
std::atomic<int> gMoreSounds{2};
std::atomic<const char*> gOffReason{nullptr};                                // why nothing is done until the game is restarted

bool Active() {
    return gReady.load(std::memory_order_acquire) && gEnabled.load(std::memory_order_relaxed) && gInQuest.load(std::memory_order_relaxed) &&
           Seconds() - gLastTick.load(std::memory_order_relaxed) < 1.0;
}

struct Lock {
    SRWLOCK& lock;
    explicit Lock(SRWLOCK& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~Lock() { ReleaseSRWLockExclusive(&lock); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

// ---------- notes of the hooks for the log, written there by the next tick. Only kept while the log is on ----------
enum Count { NotHandled, NoPart, NoHealth, RunHere, RunElsewhere, ByGame, OnWoundHit, BecameDue, NeverAgain, CanNot, HadToWait, NormalSound,
             kCounts };
constexpr const char* kCountNames[] = {
    "your hits that the game did not handle", "hits without a part", "hits on a monster without a usable maximum health",
    "your hits, monster run by this PC", "your hits, monster run by another PC", "wounds by the game itself", "hits on a wound, not added",
    "parts that became due", "due hits on a place that can not be wounded", "places that can not be wounded", "due hits that had to wait",
    "wounds with the normal sound although a louder one is set"};
static_assert(std::size(kCountNames) == kCounts);
std::atomic<int> gCounts[kCounts];
std::atomic<int> gMade{0}, gProved{0}, gLouder{0};                           // of this quest

struct Later { double when; u64 monster; i32 spot; u32 number; };            // look at this wound again then
constexpr int kMaxNotes = 64, kMaxLater = 8;
SRWLOCK gNotesLock = SRWLOCK_INIT;                                           // for the next ones
char gNotes[kMaxNotes][400];
int gNoteCount, gNotesLost;
Later gLater[kMaxLater];
int gLaterCount;
std::atomic<bool> gHaveNotes{false};

void Add(Count what) {
    if (gDetail.load(std::memory_order_relaxed)) gCounts[what].fetch_add(1, std::memory_order_relaxed);
}

__attribute__((format(printf, 1, 2))) void Note(const char* format, ...) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    char line[sizeof gNotes[0]];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    Lock lock(gNotesLock);
    if (gNoteCount < kMaxNotes) std::memcpy(gNotes[gNoteCount++], line, sizeof line);
    else ++gNotesLost;
    gHaveNotes.store(true, std::memory_order_release);
}

void LookLater(u64 monster, i32 spot, u32 number) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    Lock lock(gNotesLock);
    if (gLaterCount < kMaxLater) gLater[gLaterCount++] = {Seconds() + 0.5, monster, spot, number};
}

// ---------- reading ----------
struct Vec { float x, y, z; };

template <class T> T Get(u64 address) {          // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

bool Finite(const Vec& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool ReadVec(u64 address, Vec& v) {
    if (Read(address, v)) return Finite(v);
    v = {};
    return false;
}

bool InExe(u64 address) { return address >= Exe() && address < Exe() + kExeSize; }
bool IsAt(u64 address, u64 rva) {
    u64 v;
    return Read(address, v) && v == Exe() + rva;
}
bool Has(u64 methods, const Entry& e) { return IsAt(methods + e.at, e.function); }

bool Same(const Place& p) {
    u8 now[sizeof p.bytes];
    if (!Read(Exe() + p.rva, now, p.size)) return false;
    if (p.anyAt) std::memcpy(now + p.anyAt, p.bytes + p.anyAt, 4);
    return !std::memcmp(now, p.bytes, p.size);
}
template <std::size_t N> const Place* Different(const Place (&places)[N]) {
    for (const Place& p : places) if (!Same(p)) return &p;
    return nullptr;
}

// Null when both numbers are plausible, else why the monster is refused.
const char* ReadHealth(u64 monster, float& max, float& now) {
    max = now = 0;
    const u64 health = Get<u64>(monster + addr::Monster::kHealth);
    if (!health || !Read(health + kHealthMax, max) || !Read(health + kHealthNow, now)) return "its health cannot be read";
    if (!(max >= 1.0f && max <= 1e7f)) return "its maximum health is not plausible";
    return now <= max * 1.01f ? nullptr : "its health is not plausible";     // also refuses NaN
}

enum class Runs { Here, Elsewhere, Unknown };    // Here: this PC runs the monster, always when offline
Runs RunsHere(u64 monster) {
    const u64 link = Get<u64>(monster + addr::Monster::kAi), network = Get<u64>(Exe() + addr::kSMhNetworkPtr);
    u64 first, second;
    if (!link || !network || !Read(network + kFirstSession, first) || !Read(network + kSecondSession, second)) return Runs::Unknown;
    const u64 one = first ? Get<u64>(first + kSessionData) : 0, two = second ? Get<u64>(second + kSessionData) : 0;
    if (!one || !two) return Runs::Here;
    u8 a, b;
    if (!Read(one + kOnline, a) || !Read(two + kOnline, b)) return Runs::Unknown;
    if (!(a & b & 1)) return Runs::Here;
    i32 me, runner;
    if (!Read(one + kMember, me) || !Read(link + kRunner, runner)) return Runs::Unknown;
    return me == runner ? Runs::Here : Runs::Elsewhere;
}

// ---------- the monsters that are loaded, and the damage sums ----------
struct PartSum {
    u32 serial;                  // of this sum; 0 = no hit yet
    float damage;
    int hits;
    i32 zone;                    // the hitzone of the last hit that was added
    bool due;                    // the next hit makes the wound
    bool taken;                  // a hit that is running now tries it
    bool wounded;                // the last hit was on a wound
    bool elsewhere;              // another hunter's PC runs the monster
    const char* waits;           // why it could not be done at the last try (for the log)
};
struct Identity {                // tells whether another monster was made at the same address
    u64 table = 0, ai = 0;
    i32 type = -1;
    bool operator==(const Identity&) const = default;
};
constexpr int kMaxMonsters = addr::Enemies::kListSize, kMaxParts = 16;
struct Monster {
    u64 at;                      // 0 = this place is free
    Identity is;
    bool noHealth;               // its maximum health was refused (for the log)
    PartSum parts[kMaxParts];
};
struct Spotted {                 // a hitzone of a part of a monster
    u64 monster = 0;
    u32 part = 0;
    i32 zone = 0;
    bool operator==(const Spotted&) const = default;
};
template <int N> class PlaceSet {        // when it is full the oldest one goes: it is found out again then
public:
    bool Has(const Spotted& s) const { return Find(s) >= 0; }
    void Add(const Spotted& s) {
        if (Has(s)) return;
        list_[next_] = s;
        next_ = (next_ + 1) % N;
    }
    bool Remove(const Spotted& s) {
        const int i = Find(s);
        if (i >= 0) list_[i] = {};
        return i >= 0;
    }
    void RemoveAllOf(u64 monster) { for (Spotted& s : list_) if (s.monster == monster) s = {}; }
    void Clear() { for (Spotted& s : list_) s = {}; }
private:
    int Find(const Spotted& s) const {
        for (int i = 0; i < N; ++i) if (list_[i] == s) return i;
        return -1;
    }
    Spotted list_[N];
    int next_ = 0;
};

SRWLOCK gSumLock = SRWLOCK_INIT;         // for the next ones. Only the game's thread adds and removes monsters
Monster gMonsters[kMaxMonsters];
PlaceSet<256> gNever;                    // places that can not be wounded
PlaceSet<64> gToProve;                   // wounds made here, not seen by the game's next hit yet
u64 gLastMonster;                        // your newest hit, for the menu
u32 gLastPart, gSerial;

Monster* MonsterAt(u64 at) {
    for (Monster& m : gMonsters) if (at && m.at == at) return &m;
    return nullptr;
}
PartSum* SumOf(u64 monster, u32 part) {
    Monster* const m = MonsterAt(monster);
    return m && m->parts[part].serial ? &m->parts[part] : nullptr;
}
void StartAgain(PartSum& sum) {
    sum.damage = 0;
    sum.hits = 0;
    sum.due = false;
    sum.waits = nullptr;
}

void ClearSums(Monster& m) {
    m.noHealth = false;
    for (PartSum& p : m.parts) p = {};
}

void ForgetSums() {
    Lock lock(gSumLock);
    for (Monster& m : gMonsters) if (m.at) ClearSums(m);
    gNever.Clear();
    gToProve.Clear();
    gLastMonster = 0;
}

bool ReadIdentity(u64 monster, Identity& is) {
    struct { u64 ai; i32 type; } v;
    static_assert(addr::Monster::kType == addr::Monster::kAi + 8);
    u32 state;
    if (!Read(monster + addr::Unit::kState, state) || !(state & 0xE)) return false;          // the game's own test for "still used"
    if (!Read(monster, is.table) || !Read(monster + addr::Monster::kAi, &v, 12)) return false;
    is.ai = v.ai;
    is.type = v.type;
    return true;
}

// Every frame. A monster can be missing in the game's list for a moment: it is kept as long as the same object is still there.
void LookAtMonsters() {
    for (Monster& m : gMonsters) {
        Identity is;
        if (!m.at || (ReadIdentity(m.at, is) && is == m.is)) continue;
        Lock lock(gSumLock);
        gNever.RemoveAllOf(m.at);
        gToProve.RemoveAllOf(m.at);
        if (gLastMonster == m.at) gLastMonster = 0;
        m = {};
    }
    u64 list[kMaxMonsters];
    const int n = Monsters(list, kMaxMonsters);
    for (int i = 0; i < n; ++i) {
        Identity is;
        if (MonsterAt(list[i]) || !ReadIdentity(list[i], is)) continue;
        Lock lock(gSumLock);
        for (Monster& m : gMonsters) {
            if (m.at) continue;
            m.at = list[i];
            m.is = is;
            break;
        }
    }
}

bool IsLoaded(u64 monster) {
    Lock lock(gSumLock);
    return MonsterAt(monster) != nullptr;
}
bool IsSameMonster(u64 monster) {        // it is in the list and was not taken away since the last frame
    Identity now, known;
    {
        Lock lock(gSumLock);
        const Monster* const m = MonsterAt(monster);
        if (!m) return false;
        known = m->is;
    }
    return ReadIdentity(monster, now) && now == known;
}

// ---------- the table of wound spots ----------
struct Table { u64 monster, methods, spots, scars; int count, scarCount; };

// Null when the monster's table is the known kind, else why not. never = it will not change for this monster.
const char* ReadTable(u64 monster, Table& t, bool& never) {
    t = {monster, Get<u64>(monster), 0, 0, 0, 0};
    never = true;
    if (!InExe(t.methods)) return "the monster's class is not known";
    if (!Has(t.methods, kTableGetter) || !Has(t.methods, kSpotUsable) || !Has(t.methods, kAfterWound)) return "this monster has its own wound rules";
    never = false;
    const u64 tuning = Get<u64>(monster + kTuning);
    if (!tuning || !IsAt(tuning, kTuningClass)) return "the monster's tuning data is not loaded";
    const u64 table = Get<u64>(tuning + kTable);
    if (!table || !IsAt(table, kTableClass)) return "the table of wound spots is not loaded";
    constexpr const char* kOdd = "the table of wound spots is not as expected";
    struct { u64 table; u32 count, capacity; } spots, scars;
    if (!IsAt(table + kTableSpots, kArrayClass) || !IsAt(table + kTableScars, kArrayClass)) return kOdd;
    if (!Read(table + kTableSpots, spots) || !Read(table + kTableScars, scars)) return kOdd;
    t.spots = Get<u64>(table + kTableSpots + kArrayData);
    t.scars = Get<u64>(table + kTableScars + kArrayData);
    if (spots.count < 1 || spots.count > spots.capacity || spots.count > kMaxSpots || scars.count > kMaxScars || !t.spots || !t.scars) return kOdd;
    t.count = static_cast<int>(spots.count);
    t.scarCount = static_cast<int>(scars.count);
    return nullptr;
}

u64 SpotAt(const Table& t, i32 index) {          // its address, or 0
    if (index < 0 || index >= t.count) return 0;
    const u64 spot = Get<u64>(t.spots + static_cast<u64>(index) * 8);
    return spot && IsAt(spot, kSpotClass) ? spot : 0;
}

bool HasPair(const Spot& s, i32 part, i32 zone) {
    if (part < 0 || zone < 0) return false;
    for (int i = 0; i < 8; ++i) if (s.part[i].number == part && s.zone[i].number == zone) return true;
    return false;
}

// The game only wounds a spot whose scar entry names at least one wounded hitzone.
bool HasScar(const Table& t, i32 scar) {
    if (scar < 0 || scar >= t.scarCount) return false;
    const u64 entry = Get<u64>(t.scars + static_cast<u64>(scar) * 8);
    i32 zones[8];
    if (!entry || !IsAt(entry, kScarClass) || !Read(entry + 8, zones)) return false;
    for (const i32 z : zones) if (z >= 0) return true;
    return false;
}

// Where the spot sits on the body now.
bool AttachPoint(const Table& t, const Spot& s, Vec& point) {
    const bool turned = s.mode == 0;
    u64 matrix = 0;
    if (s.joint >= 0) {
        const u64 index = Get<u64>(t.monster + kJointIndex);
        u8 joint;
        if (!index || !Read(index + (static_cast<u32>(s.joint) & 0x1FF), joint)) return false;
        if (joint != 0xFF) {
            const u64 joints = Get<u64>(t.monster + kJoints);
            if (!joints) return false;
            matrix = joints + 0x20 + joint * 0xC0ull;
        }
    }
    if (!matrix) {
        if (!turned) return ReadVec(t.monster + kPosition, point);
        if (!Has(t.methods, kJointMatrix)) return false;
        matrix = t.monster + kMatrix;
    }
    float m[4][4];                               // row vectors: offset * matrix, or only its position plus the offset
    if (!Read(matrix, m)) return false;
    const float x = s.offset[0], y = s.offset[1], z = s.offset[2];
    auto along = [&](int i) { return turned ? x * m[0][i] + y * m[1][i] + z * m[2][i] + m[3][i] : m[3][i] + s.offset[i]; };
    point = {along(0), along(1), along(2)};
    return Finite(point);
}

// ---------- the active wounds ----------
struct Groups {
    i32 of[kSlotCount];
    int count = 0;
    bool Has(i32 group) const {
        for (int i = 0; i < count; ++i) if (of[i] == group) return true;
        return false;
    }
};

// Each used number of the ring names another used slot.
bool RingIsFine(const Ring& ring, const Slot (&slots)[kSlotCount]) {
    if (ring.head > 15 || ring.count > 16) return false;
    u32 seen = 0;
    for (u64 i = 0; i < ring.count; ++i) {
        const u32 slot = ring.slot[(ring.head + i) & 15];
        if (slot > 15 || (seen & (1u << slot)) || slots[slot].spot < 0) return false;
        seen |= 1u << slot;
    }
    return true;
}

// The groups of the active wounds. Not null: one of them is not as the game's function needs it.
const char* ActiveGroups(const Table& t, u64 control, Slot (&slots)[kSlotCount], Groups& groups) {
    Ring ring;
    if (!Read(control + kSlots, slots) || !Read(control + kRing, ring)) return "the active wounds cannot be read";
    for (const Slot& s : slots) {
        if (s.spot == -1) continue;
        const u64 spot = SpotAt(t, s.spot);
        i32 group;
        if (!spot || !Read(spot + offsetof(Spot, group), group)) return "an active wound names an unknown spot";
        groups.of[groups.count++] = group;
    }
    return RingIsFine(ring, slots) ? nullptr : "the list of active wounds is not as expected";
}

// True when the call made or renewed the wound of this spot. The game's function writes the spot, the wound counter and the time 0 into the
// slot it uses, also when it renews a wound of the same group.
bool HasNewWound(const Slot (&now)[kSlotCount], const Slot (&before)[kSlotCount], u32 number, i32 spot, bool& renewed) {
    for (int i = 0; i < kSlotCount; ++i) {
        const Slot &n = now[i], &b = before[i];
        if (n.spot != spot || n.number != number) continue;
        if (b.spot == spot && b.number == number && !(n.time < b.time)) continue;            // it only went on
        renewed = n.renewed == 1;
        return true;
    }
    return false;
}

// ---------- your hit ----------
struct Hit {
    u64 monster, damage, control;
    u32 part, counter;           // the wound counter before the hit
    i32 zone;
    float maxHealth, limit;
    bool elsewhere;              // another hunter's PC runs the monster
    bool clawTear, onWound, hasPosition;
    Vec position;
    u32 due;                     // serial of the sum when this hit tries the wound
    i32 dueZone;

    Spotted Where() const { return {monster, part, zone}; }
};

PartSum* DueOf(const Hit& h) {                   // under gSumLock. Null: it was forgotten in the meantime
    PartSum* const sum = h.due ? SumOf(h.monster, h.part) : nullptr;
    return sum && sum->serial == h.due ? sum : nullptr;
}

// ---------- the choice of the spot ----------
struct Candidate { i32 index; bool groupFree; float distance; };             // distance: from the hit to its attach point; NaN = not known
struct Candidates { Candidate of[kMaxSpots]; int count = 0; };

// Which of the possible spots is wounded: the one your clutch claw holds, else one whose group has no wound yet, nearest to the hit, else the
// first. The list is in the order of the table and not empty. how = the reason, for the log.
Candidate Choose(const Candidates& list, i32 clawSpot, const char*& how) {
    bool anyFree = false;
    for (int i = 0; i < list.count; ++i) {
        if (list.of[i].index == clawSpot) {
            how = "where the clutch claw holds";
            return list.of[i];
        }
        anyFree |= list.of[i].groupFree;
    }
    const Candidate* best = nullptr;
    for (int i = 0; i < list.count; ++i) {
        const Candidate& c = list.of[i];
        if (anyFree && !c.groupFree) continue;
        if (!best || c.distance < best->distance || (std::isnan(best->distance) && !std::isnan(c.distance))) best = &c;
    }
    how = list.count == 1 ? "the only spot" : std::isnan(best->distance) ? "the first spot" : "the spot nearest to the hit";
    return *best;
}

// The spots that belong to the hit part and hitzone and that the game would wound. Empty: gives why.
const char* FindSpots(const Table& t, const Hit& h, const Groups& active, Candidates& list, bool& never) {
    const u32 bits = Get<u32>(t.monster + kSpotBits);
    bool anyPair = false, anyScar = false;
    for (i32 i = 0; i < t.count; ++i) {
        const u64 at = SpotAt(t, i);
        Spot s;
        if (!at || !Read(at, s) || !HasPair(s, static_cast<i32>(h.part), h.zone)) continue;
        anyPair = true;
        if (!HasScar(t, s.scar)) continue;
        anyScar = true;
        if (s.bit >= 0 && ((bits >> (s.bit & 31)) & 1)) continue;            // the game's own test: not usable now
        Vec point;
        float distance = NAN;
        if (h.hasPosition && AttachPoint(t, s, point)) {
            const float x = point.x - h.position.x, y = point.y - h.position.y, z = point.z - h.position.z;
            distance = std::sqrt(x * x + y * y + z * z);
        }
        list.of[list.count++] = {i, !active.Has(s.group), distance};
    }
    never = !anyScar;
    if (!anyPair) return "no wound spot belongs to this part and hitzone";
    return anyScar ? "the wound spot is not usable now" : "the wound spot has no scar data";
}

i32 GroupOf(const Table& t, i32 index) { return Get<i32>(SpotAt(t, index) + offsetof(Spot, group)); }

// ---------- other things the game's function uses. Each gives null when all is well ----------
const char* MonsterProblem(u64 monster) {
    float max, now;
    u32 state;
    if (ReadHealth(monster, max, now) || !(now > 0.0f)) return "the monster is not alive";
    return !Read(monster + kState, state) || (state & kDying) ? "the monster is dying" : nullptr;
}

const char* EffectProblem(u64 monster) {
    const u64 manager = Get<u64>(Exe() + addr::kSMhEffectPtr), methods = manager ? Get<u64>(manager) : 0;
    u64 function, effects;
    if (!methods || !Read(methods + kMakeEffect, function) || !InExe(function)) return "the game's effects are not ready";
    if (!Read(monster + kEffects, effects)) return "the monster's effects cannot be read";
    if (!effects) return nullptr;
    u32 count;
    if (!Read(effects + 0xB0, count) || count > 4096) return "the monster's effects are not as expected";
    const u64 list = count ? Get<u64>(effects + 0xC0) : 0;
    for (u32 i = 0; i < count; ++i) {
        u64 one;
        i32 number;
        if (!Read(list + i * 8ull, one)) return "the monster's effects cannot be read";
        if (!Read(one + 0x10, number)) return "one of the monster's effects cannot be read";
    }
    return nullptr;
}

// Not in the SharpPluginLoader version: two things that the game's function uses without asking whether they are there.
const char* UncheckedProblem(const Table& t, i32 index) {
    i32 kind, joint;
    const u64 network = Get<u64>(Exe() + addr::kSMhNetworkPtr);
    if (!network || !Read(network + kSessionKind, kind)) return "the game's network object is not ready";
    if (!Read(SpotAt(t, index) + offsetof(Spot, joint), joint)) return "the wound spot cannot be read";
    if (joint < 0) return nullptr;
    u8 number;
    float matrix[12];
    if (!Read(Get<u64>(t.monster + kJointIndex) + (static_cast<u32>(joint) & 0x1FF), number)) return "the monster's joints are not loaded";
    const u64 at = number == 0xFF ? 0 : Get<u64>(t.monster + kJoints) + number * 0xC0ull;       // 0: the game takes the monster itself
    return at && !Read(at + 0x20, matrix) ? "the monster's joints are not loaded" : nullptr;
}

// ---------- the louder sound ----------
// The game plays a sound of its own when a wound opens. For a wound made here the same sound is played a few more times in the same moment and
// at the same place, with the game's own function "this monster plays its sound number n here". No volume is changed, so there is nothing to
// put back, and the wounds of the clutch claw and of other hunters sound as always.
const char* SoundProblem(u64 monster) {
    if (!Has(Get<u64>(monster), kSoundEntry)) return "this monster plays its sounds in another way";
    const u64 sounds = Get<u64>(monster + kMonsterSounds);
    if (!sounds || !IsAt(sounds, kSoundsClass)) return "the monster's sounds are not loaded";
    const u32 count = Get<u32>(sounds + kSoundCount);
    if (count < 1 || count > 64 || !Get<u64>(sounds + kSoundData)) return "the monster's sounds are not loaded";
    if (!Get<u64>(Exe() + addr::kSWwiseManagerPtr) || !Get<u64>(Exe() + addr::kSWwiseDriverPtr)) return "the game's sound is not ready";
    return Different(kSoundCode) ? "the game's sound code is not as expected" : nullptr;
}

// The number of the wound sound in the monster's list of sounds: the one that the game plays for this monster comes first, the next ones are
// for a monster that does not have it.
const int* WoundSounds(i32 type) {
    static constexpr int kMost[] = {7501, 7201, 0}, kSome[] = {7201, 7501, 0}, kKulve[] = {4461, 7501, 7201, 0};
    if (type == 21 || type == 22 || type == 29) return kSome;                // Barroth, Uragaan, Jyuratodus
    return type == 38 ? kKulve : kMost;                                      // Kulve Taroth
}

void PlayWoundSound(u64 monster, const Vec& place) {
    const int more = gMoreSounds.load(std::memory_order_relaxed);
    if (!more) return;
    const char* bad = !Finite(place) ? "the place is not known" : SoundProblem(monster);
    if (!bad) {
        // gives 1 when the sound was played and 0 when the monster does not have it
        const auto play = reinterpret_cast<u8 (*)(u64, const float*, i32)>(Exe() + kPlaySound);
        alignas(16) const float where[4] = {place.x, place.y, place.z, 0};
        for (const int* sound = WoundSounds(Get<i32>(monster + addr::Monster::kType)); *sound; ++sound) {
            int played = 0;
            while (played < more && play(monster, where, *sound) == 1) ++played;
            if (!played) continue;
            gLouder.fetch_add(1, std::memory_order_relaxed);
            return Note("SOUND %d played %d more times at %.1f, %.1f, %.1f", *sound, played, place.x, place.y, place.z);
        }
        bad = "the monster has no wound sound";
    }
    Add(NormalSound);
    Note("SOUND only the game's own one: %s", bad);
}

// ---------- making a wound ----------
enum class Outcome { Made, Wait, Never };
std::atomic<bool> gCalling{false};               // one wound at a time, also when hits run in several threads. Guards the next one:
struct Call { u64 monster; i32 group; double when; };
Call gCalls[32];                                 // the newest calls

struct Turn {
    bool mine;
    Turn() : mine(!gCalling.exchange(true, std::memory_order_acquire)) {}
    ~Turn() { if (mine) gCalling.store(false, std::memory_order_release); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};

void ForgetCalls() {
    Turn turn;
    if (turn.mine) for (Call& c : gCalls) c = {};
}

// Where the next call is noted. Null: one for this monster and group is less than a second old (or there are too many new ones).
Call* RoomForCall(u64 monster, i32 group, double now) {
    Call* oldest = gCalls;
    for (Call& c : gCalls) {
        if (c.monster == monster && c.group == group && now - c.when < 1) return nullptr;
        if (!c.monster) return &c;
        if (c.when < oldest->when) oldest = &c;
    }
    return now - oldest->when < 1 ? nullptr : oldest;
}

// Any thread. The next tick tells the base.
void TurnOff(const char* why) {
    const char* none = nullptr;
    gReady.store(false, std::memory_order_release);
    gOffReason.compare_exchange_strong(none, why, std::memory_order_acq_rel);
}

// Wounds the hit place with the game's own function when every check passes. counter = the wound counter after the hit. why = why not.
// place = where the wound is on the body, else where you hit.
Outcome MakeWound(const Hit& h, u32 counter, const char*& why, char (&made)[240], Vec& place) {
    static std::atomic<int> notConfirmed{0};
    const Turn turn;
    if (!turn.mine) {
        why = "another wound is being made";
        return Outcome::Wait;
    }
    Table table;
    Slot before[kSlotCount], now[kSlotCount];
    Groups groups;
    Candidates list;
    bool never;
    if ((why = MonsterProblem(h.monster))) return Outcome::Wait;
    if ((why = ReadTable(h.monster, table, never))) return never ? Outcome::Never : Outcome::Wait;
    if (Get<u64>(h.control + kOwner) != h.monster) {
        why = "the wound control is not ready";
        return Outcome::Wait;
    }
    if ((why = ActiveGroups(table, h.control, before, groups))) return Outcome::Wait;
    why = FindSpots(table, h, groups, list, never);
    if (!list.count) return never ? Outcome::Never : Outcome::Wait;

    const u64 claw = Get<u64>(gPlayer.load(std::memory_order_relaxed) + kClaw);
    const i32 clawSpot = claw && Get<u64>(claw + kClawMonster) == h.monster ? Get<i32>(claw + kClawSpot) : -1;
    const char* how;
    const Candidate spot = Choose(list, clawSpot, how);
    const i32 group = GroupOf(table, spot.index);
    Call* const call = RoomForCall(h.monster, group, Seconds());
    if (!call) {
        why = "a wound was made here a moment ago";
        return Outcome::Wait;
    }
    if ((why = EffectProblem(h.monster)) || (why = UncheckedProblem(table, spot.index))) return Outcome::Wait;
    if (Different(kWoundCode)) {
        why = "the game's wound code is not as expected";
        return Outcome::Wait;
    }
    if (!Active() || !IsSameMonster(h.monster) || Get<u32>(h.control + kCounter) != counter) {
        why = "something changed meanwhile";
        return Outcome::Wait;
    }

    *call = {h.monster, group, Seconds()};
    reinterpret_cast<void (*)(u64, i32)>(Exe() + kMakeWound)(h.control, spot.index);

    // The game counts its wounds; the count is raised by the caller of this function. For a monster that another hunter's PC runs, that PC
    // counts: a higher number here would make this PC ignore the next wounds it is told about.
    if (!h.elsewhere && Get<u32>(h.control + kCounter) == counter) Write(h.control + kCounter, counter + 1);
    bool renewed = false;
    if (!Read(h.control + kSlots, now) || !HasNewWound(now, before, counter, spot.index, renewed)) {
        why = "the game's function made no wound";
        if (notConfirmed.fetch_add(1) + 1 >= 2) TurnOff("two wounds could not be confirmed");
        return Outcome::Wait;
    }
    gMade.fetch_add(1, std::memory_order_relaxed);
    Spot s;
    const u64 at = SpotAt(table, spot.index);
    if (!(at && Read(at, s) && AttachPoint(table, s, place)) && (h.hasPosition || !ReadVec(h.monster + kPosition, place))) place = h.position;
    std::snprintf(made, sizeof made, "spot %d (%s, %d possible, distance %.1f), %s, wounds of this monster %u -> %u", spot.index, how, list.count,
                  spot.distance, renewed ? "an old wound was renewed" : "a new wound", counter, Get<u32>(h.control + kCounter));
    LookLater(h.monster, spot.index, counter);
    return Outcome::Made;
}

// ---------- before and after a hit ----------
// Before the game's function: reads the hit. True when it is your hit on a part of a loaded monster.
bool ReadHit(u64 damage, u64 hit, bool elsewhere, Hit& h) {
    const u64 player = gPlayer.load(std::memory_order_relaxed), monster = Get<u64>(damage + kDamageMonster);
    if (!player || !monster || Get<u64>(hit + kHitAttacker) != player || !IsLoaded(monster)) return false;
    if (elsewhere && RunsHere(monster) != Runs::Elsewhere) {
        Add(NotHandled);
        return false;
    }
    const u64 node = Get<u64>(hit + kHitNode), parts = Get<u64>(damage + kPartCount);
    u32 part;
    i32 zone;
    bool known = node && parts >= 1 && parts <= kMaxParts && Read(node + kNodePart, part) && part < parts;
    if (known && Get<i32>(damage + kPartUsesSecond + part * kPartSize) == 1)
        known = Read(node + kNodePart2, part) && part < parts && Read(node + kNodeZone2, zone);
    else known = known && Read(node + kNodeZone, zone);
    if (!known) {
        Add(NoPart);
        return false;
    }
    float max, now;
    if (const char* bad = ReadHealth(monster, max, now)) {
        Add(NoHealth);
        Lock lock(gSumLock);
        Monster* const m = MonsterAt(monster);
        if (m && !m->noHealth) Note("REFUSED monster 0x%llX: %s (%.3g of %.3g)", monster, bad, now, max);
        if (m) m->noHealth = true;
        return false;
    }

    h.monster = monster;
    h.damage = damage;
    h.control = monster + kWounds;
    h.elsewhere = elsewhere;
    h.part = part;
    h.zone = zone;
    h.maxHealth = max;
    h.limit = max * gPercent.load(std::memory_order_relaxed) / 100.0f;
    h.clawTear = Get<i32>(hit + kHitClawTear) != 0;
    h.onWound = Get<u8>(hit + kHitOnWound) != 0;
    h.hasPosition = ReadVec(hit + kHitPosition, h.position) && (h.position.x != 0 || h.position.y != 0 || h.position.z != 0);
    h.counter = Get<u32>(h.control + kCounter);

    Lock lock(gSumLock);
    if (h.onWound && gToProve.Remove(h.Where())) {
        gProved.fetch_add(1, std::memory_order_relaxed);
        Note("PROOF the game counts this hit as a hit on a wound: monster 0x%llX part %u hitzone %d", monster, part, zone);
    }
    Monster* const m = MonsterAt(monster);
    if (!m) return false;
    PartSum& sum = m->parts[part];
    if (!sum.serial && !(sum.serial = ++gSerial)) sum.serial = ++gSerial;
    sum.wounded = h.onWound;
    sum.elsewhere = elsewhere;
    gLastMonster = monster;
    gLastPart = part;
    if (sum.due && !sum.taken) {
        sum.taken = true;
        h.due = sum.serial;
        h.dueZone = sum.zone;
    }
    return true;
}

// The part is not due, or another hit tries it now: adds the damage.
void AddDamage(u64 result, const Hit& h, bool byGame, const char* place) {
    Lock lock(gSumLock);
    PartSum* const sum = SumOf(h.monster, h.part);
    if (h.onWound || byGame) {
        // a wound made in another way at the place the sum is about: the sum starts again
        if (sum && sum->damage > 0 && (byGame || h.zone == sum->zone)) {
            StartAgain(*sum);
            Note("STARTS AGAIN %s: it was wounded in another way", place);
        }
        return Add(OnWoundHit);
    }
    const float damage = Get<float>(result + kResultDamage) + Get<float>(result + kResultElement);
    if (!(damage > 0 && damage < 1e6f) || !sum || sum->due) return;
    sum->damage += damage;
    ++sum->hits;
    sum->zone = h.zone;
    if (sum->damage < h.limit) return;
    sum->due = true;
    Add(BecameDue);
    Note("DUE %s: %.1f damage in %d hits, limit %.1f = %.1f%% of %.0f%s", place, sum->damage, sum->hits, h.limit,
         gPercent.load(std::memory_order_relaxed), h.maxHealth, h.elsewhere ? ", monster run by another PC" : "");
}

// The hit that is to make the wound.
void TryWound(const Hit& h, u32 counter, bool byGame, const char* place) {
    float sumNow = 0;
    {
        Lock lock(gSumLock);
        PartSum* const sum = DueOf(h);
        // somebody wounded the place first (you with the claw, or another hunter): no second wound is kept for later
        const bool wounded = h.onWound && h.zone == h.dueZone;
        if (!byGame && gNever.Has(h.Where())) return Add(NeverAgain);
        if (byGame || wounded) {
            if (sum) StartAgain(*sum);
            if (!byGame) Note("STARTS AGAIN %s: it was wounded in another way", place);
            return;
        }
        if (sum) sumNow = sum->damage;
    }
    const char* why = nullptr;
    char made[240] = "";
    Vec spot = {};
    Outcome outcome = Outcome::Wait;
    if (h.clawTear) why = "the clutch claw is tearing here";
    else if (h.onWound) why = "this place is wounded already";
    else if (Get<i32>(h.damage + kNoWoundNow) != 0) why = "the game does not allow wounds now";
    else outcome = MakeWound(h, counter, why, made, spot);

    if (outcome == Outcome::Made) {
        {
            Lock lock(gSumLock);
            if (PartSum* const sum = DueOf(h)) StartAgain(*sum);
            gToProve.Add(h.Where());
        }
        Note("WOUND made: %s, %.1f damage, limit %.1f, %s%s", place, sumNow, h.limit, h.elsewhere ? "on this PC only, " : "", made);
        PlayWoundSound(h.monster, spot);
        return;
    }
    const bool never = outcome == Outcome::Never;
    Add(never ? CanNot : HadToWait);
    Lock lock(gSumLock);
    if (never) gNever.Add(h.Where());
    PartSum* const sum = DueOf(h);
    if (sum && sum->waits == why) return;
    if (sum) sum->waits = why;
    Note("%s %s: %s", never ? "NO WOUND possible" : "WAIT", place, why);
}

void AfterHit(u64 result, const Hit& h) {
    Add(h.elsewhere ? RunElsewhere : RunHere);
    const u32 counter = Get<u32>(h.control + kCounter);
    const bool byGame = counter != h.counter && Get<u64>(h.control + kOwner) == h.monster;
    char place[80];
    std::snprintf(place, sizeof place, "monster 0x%llX part %u hitzone %d", h.monster, h.part, h.zone);
    if (byGame) {
        Add(ByGame);
        Note("GAME WOUND the game itself wounded in this hit: %s", place);
    }
    if (h.due) TryWound(h, counter, byGame, place);
    else AddDamage(result, h, byGame, place);
}

// ---------- the hooks (any thread of the game) ----------
// Both functions take (damage side of the monster, hit, result of the hit). The hit function shows the damage at its end, so OnShow runs
// inside OnHit for a monster that this PC runs. Only when it runs alone the hit went to another hunter's PC.
using HitFn = u64 (*)(u64 damage, u64 hit, u64 result);
HitFn gHit, gShow;
thread_local int tInHit;

u64 Around(HitFn original, u64 damage, u64 hit, u64 result, bool elsewhere) {
    Hit h = {};
    const bool mine = Active() && gSkill.load(std::memory_order_relaxed) && ReadHit(damage, hit, elsewhere, h);
    const u64 back = original(damage, hit, result);
    if (mine) AfterHit(result, h);
    if (h.due) {
        Lock lock(gSumLock);
        if (PartSum* const sum = DueOf(h)) sum->taken = false;
    }
    return back;
}

u64 OnHit(u64 damage, u64 hit, u64 result) {
    ++tInHit;
    const u64 back = Around(gHit, damage, hit, result, false);
    --tInHit;
    return back;
}

u64 OnShow(u64 damage, u64 hit, u64 result) {
    return tInHit ? gShow(damage, hit, result) : Around(gShow, damage, hit, result, true);
}

// ---------- the log (the game's thread) ----------
void WriteNotes(double now) {
    if (gHaveNotes.load(std::memory_order_acquire)) {
        static char lines[kMaxNotes][sizeof gNotes[0]];
        int n, lost;
        {
            Lock lock(gNotesLock);
            n = gNoteCount;
            lost = gNotesLost;
            std::memcpy(lines, gNotes, static_cast<std::size_t>(n) * sizeof lines[0]);
            gNoteCount = gNotesLost = 0;
            gHaveNotes.store(false, std::memory_order_relaxed);
        }
        for (int i = 0; i < n; ++i) Detail("%s", lines[i]);
        if (lost) Detail("(%d more lines were left out)", lost);
    }
    // is a wound that was made still there half a second later?
    Later due[kMaxLater];
    int n = 0;
    {
        Lock lock(gNotesLock);
        for (int i = gLaterCount - 1; i >= 0; --i) {
            if (now < gLater[i].when) continue;
            due[n++] = gLater[i];
            gLater[i] = gLater[--gLaterCount];
        }
    }
    for (int i = 0; i < n; ++i) {
        const Later& l = due[i];
        Slot slots[kSlotCount];
        const Slot* wound = nullptr;
        if (IsSameMonster(l.monster) && Read(l.monster + kWounds + kSlots, slots))
            for (const Slot& s : slots) if (s.spot == l.spot && s.number == l.number) wound = &s;
        if (wound) Detail("CHECK half a second later: the wound of spot %d is still there, its time went on to %.2f", l.spot, wound->time);
        else Detail("CHECK half a second later: the wound of spot %d is not there any more", l.spot);
    }
}

void Summary(int quest, const char* why) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    WriteNotes(Seconds());
    char line[760] = " none";
    int n = 0;
    for (int i = 0; i < kCounts; ++i)
        if (const int count = gCounts[i].exchange(0, std::memory_order_relaxed))
            n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " [%s]=%d", kCountNames[i], count);
    Detail("SUMMARY quest %d, %s | wounds made: %d, of these later hit as wounds: %d, with a louder sound: %d | counts:%s", quest, why, gMade.load(),
           gProved.load(), gLouder.load(), line);
}

// ---------- quest and place (the game's thread) ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The
// field starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on
// an expedition.
constexpr double kAfterQuest = 10.0;
QuestWatch gQuestWatch;
bool gFirstLook = true, gInField;
int gQuestId = -1, gStage = -1;
double gFieldFrom, gNextLook;

bool IsField(int stage) { return stage >= 101 && stage <= 109; }             // the open regions, 109 = the Guiding Lands

void Begin(int quest, bool field) {
    gQuestId = quest;
    gInField = field;
    for (std::atomic<int>& c : gCounts) c.store(0, std::memory_order_relaxed);
    ForgetSums();
    ForgetCalls();
    gMade = gProved = gLouder = 0;
    LookAtMonsters();
    gInQuest.store(true, std::memory_order_relaxed);
    if (field) Detail("FIELD start: stage %d without a quest", gStage);
    else Detail("QUEST %d start", quest);
}

void End(const char* why) {
    if (!gInQuest.load(std::memory_order_relaxed)) return;
    gInQuest.store(false, std::memory_order_relaxed);
    gInField = false;
    gFieldFrom = Seconds() + kAfterQuest;
    ForgetSums();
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
        } else if (!gInField) {          // in the field these can only be about a quest that was posted there, and the field goes on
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
void LookAtHunter() {
    const u64 player = MainPlayer(), skills = player ? Get<u64>(player + kSkills) : 0;
    const bool on = skills && Get<i32>(skills + kSkillRows + kClutchClawBoost * kSkillRowSize) != 0;
    gPlayer.store(player, std::memory_order_relaxed);
    if (on != gSkill.exchange(on, std::memory_order_relaxed)) Detail("SKILL Clutch Claw Boost %s", on ? "equipped" : "not equipped");
}

void Tick() {
    const double now = Seconds();
    if (const char* why = gOffReason.load(std::memory_order_acquire)) {
        WriteNotes(now);
        StopWorking(why);
        return;
    }
    StepQuest();
    if (gInQuest.load(std::memory_order_relaxed)) LookAtMonsters();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        LookAtHunter();
        StepField(now, gPlayer.load(std::memory_order_relaxed) != 0);
    }
    WriteNotes(now);
    gLastTick.store(now, std::memory_order_relaxed);
}

const char* CodeProblem() {
    for (const Place* p : {&kHit, &kShow}) if (!Same(*p)) {
        Log("the bytes at exe+0x%llX are not the expected ones", p->rva);
        return "the start of the game's hit functions was changed, probably by another mod";
    }
    const Place* p = Same(kWoundControl) ? Different(kWoundCode) : &kWoundControl;
    if (!p) return nullptr;
    Log("the bytes at exe+0x%llX are not the expected ones", p->rva);
    return "the game's wound code is not as expected";
}

bool Start() {
    const char* bad = CodeProblem();
    if (!bad) {
        if (const Place* p = Different(kSoundCode)) Log("wounds keep their normal sound: the bytes at exe+0x%llX are not the expected ones", p->rva);
        HookRequest hooks[] = {
            {{Exe() + kShow.rva, {}, kCut}, reinterpret_cast<void*>(&OnShow), reinterpret_cast<void**>(&gShow), "shown damage", HookState::Busy},
            {{Exe() + kHit.rva, {}, kCut}, reinterpret_cast<void*>(&OnHit), reinterpret_cast<void**>(&gHit), "monster hit", HookState::Busy}};
        std::memcpy(hooks[0].spot.start, kShow.bytes, sizeof hooks[0].spot.start);
        std::memcpy(hooks[1].spot.start, kHit.bytes, sizeof hooks[1].spot.start);
        if (!InstallHooks(hooks, 2)) bad = "the game's hit functions could not be hooked";
        else if (hooks[0].state != HookState::Ok || hooks[1].state != HookState::Ok) bad = "another mod changes the game's hit functions too";
    }
    if (bad) {
        TurnOff(bad);
        StopWorking(bad);
        return false;
    }
    gReady.store(true, std::memory_order_release);
    return true;
}

// The wounds are the game's own and run out by themselves: nothing to put back. The hooks then only pass the calls on.
void Stop() {
    gReady.store(false, std::memory_order_release);
    ForgetSums();
}

void Changed() {
    // in steps of 0.5; the menu then shows the number that counts
    const float percent = std::nearbyint(gHealthPercent.F() * 2.0f) / 2.0f;
    gHealthPercent.value = percent;
    gPercent.store(percent, std::memory_order_relaxed);
    gMoreSounds.store(kMoreSounds[gWoundSound.I()], std::memory_order_relaxed);
    const bool on = gOn.On();
    if (gEnabled.exchange(on, std::memory_order_relaxed) && !on) ForgetSums();
}

// ---------- the line in the menu ----------
struct Digits { char s[24]; };
Digits Thousands(double v) {                     // 1234567 -> 1,234,567
    char plain[16];
    Digits d;
    const int n = std::snprintf(plain, sizeof plain, "%.0f", v);
    int to = 0;
    for (int i = 0; i < n && to < static_cast<int>(sizeof d.s) - 2; ++i) {
        if (i && (n - i) % 3 == 0) d.s[to++] = ',';
        d.s[to++] = plain[i];
    }
    d.s[to] = 0;
    return d;
}

// the numbers of the monster and part you hit last
void Progress(char* to, std::size_t size, bool ja) {
    u64 monster;
    PartSum sum = {};
    {
        Lock lock(gSumLock);
        monster = gLastMonster;
        if (const PartSum* s = SumOf(monster, gLastPart)) sum = *s;
    }
    float max, now;
    if (!sum.serial || ReadHealth(monster, max, now)) {
        std::snprintf(to, size, "%s", ja ? "モンスターに当てると、ここに数字が出ます。" : "Hit a monster, and its numbers appear here.");
        return;
    }
    const Digits limit = Thousands(std::ceil(max * gPercent.load(std::memory_order_relaxed) / 100.0f)), damage = Thousands(std::floor(sum.damage));
    int n;
    if (sum.due)
        n = std::snprintf(to, size, "%s", ja ? "最後に当てた部位：次に当てると傷が付きます（傷が付く場所のとき）。"
                                             : "The part you hit last: your next hit wounds it, where a wound is possible.");
    else if (sum.wounded) n = std::snprintf(to, size, "%s", ja ? "最後に当てた部位には、いま傷が付いています。" : "The part you hit last is wounded now.");
    else if (ja) n = std::snprintf(to, size, "最後に当てた部位：%s のうち %s ダメージ。", limit.s, damage.s);
    else n = std::snprintf(to, size, "The part you hit last: %s of %s damage.", damage.s, limit.s);
    if (sum.elsewhere && n > 0 && static_cast<std::size_t>(n) < size)
        std::snprintf(to + n, size - static_cast<std::size_t>(n), "\n%s",
                      ja ? "このモンスターは、ほかのハンターの PC が動かしています。傷は、あなたにだけ見えて、効きます。"
                         : "Another hunter's PC runs this monster, so only you see and use the wounds.");
}

// The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    if (const char* why = gOffReason.load(std::memory_order_acquire))
        std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", why);
    else if (!gEnabled.load(std::memory_order_relaxed)) std::snprintf(to, n, "%s", "");
    else if (!gInQuest.load(std::memory_order_relaxed))
        std::snprintf(to, n, "%s", ja ? "クエスト、探索、導きの地で働きます。" : "Works in quests, on expeditions and in the Guiding Lands.");
    else if (!gSkill.load(std::memory_order_relaxed))
        std::snprintf(to, n, "%s", ja ? "スキルのクラッチ攻撃強化が付いていないので、何も変わりません。"
                                      : "The skill Clutch Claw Boost is not equipped, so nothing changes.");
    else Progress(to, n, ja);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "AttacksWound", .version = MOD_VERSION, .splDll = "AttacksWound.dll",
    .titleEn = "Normal Attacks Wound Monsters", .titleJa = "攻撃するだけで傷が付く",
    .aboutEn = "With the Clutch Claw Boost skill, your normal attacks wound monsters too.",
    .aboutJa = "スキルのクラッチ攻撃強化を付けると、攻撃するだけで傷が付きます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
