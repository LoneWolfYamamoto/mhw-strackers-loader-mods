// Auto Guard (AutoGuard), the version for Stracker's Loader.
//
// Guards by itself at the moment a monster's hit lands on the own hunter, with weapons that can guard. Standing, walking or in the middle of an
// attack: the hit is guarded, and the attack is cut by the ordinary push-back.
//
// How: the game asks one bit of the hunter whether he is guarding (hunter+0x894C, 0x08), inside the function that receives a hit (exe+0x1F51800).
// That bit belongs to the motion that is playing and is made anew in every update. The function is hooked. When a hit qualifies (WhyNot below),
// the bit is set, the game's own function runs, and the bit is cleared again. The game then does everything itself: push-back, stamina, sharpness
// and chip damage. No other function of the game is called and nothing else is written.
//
// What it leaves alone: roars, wind and tremors, unless their switches are on (then not when a skill or a mantle stops them anyway); pins and
// pulls, other hits without damage, hits from anything but a monster; unblockable attacks (those that need Guard Up are guarded only with the
// skill); hits from outside the angle of the guard, less 5 degrees; hits that cost more stamina than there is (the game would empty the bar and
// still deal the full damage); evades, reloads, items, ledges, mounts, the claw, the air; and hits that a mantle dodges by itself. When
// something about a hit cannot be read, that hit is left alone too.
//
// Good to know:
//   - Offensive Guard: the game opens the time for a well-timed guard anew whenever the hunter is not guarding. So with that skill nearly every
//     automatic guard counts as well-timed and gives its bonus. That is left as it is.
//   - Charge Blade: a guarded hit also feeds the weapon, as in the game.
//   - Attacks that already have a flinch-free phase (for example the tackle of the Great Sword) are cut by the push-back like any other.
//   - It looks at its own results: when guards do not turn out as expected three times, it guards nothing more until the game is restarted.
//
// With other hunters: only hits on the own hunter, worked out on the own PC. It works the same alone and together.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "AutoGuard"
#define TITLE_EN "Auto Guard"
#define TITLE_JA "自動ガード"

#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using i8 = std::int8_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- the settings ----------
void ShowState(char* to, int size, bool ja);

#define NO_DAMAGE(name, english, japanese) \
    {.section = "AlsoGuardAgainst", .key = name, .value = 0, .en = english, .ja = japanese, \
     .helpEn = "They do no damage, but the guard cuts what you are doing. Nothing is guarded that your skill stops anyway.", \
     .helpJa = "ダメージはありませんが、ガードすると、していた動きは途切れます。スキルで完全に防げるときは、ガードしません。"}
#define WEAPON(name, english, japanese) {.section = "Weapons", .key = name, .value = 1, .en = english, .ja = japanese}
#define UNTRIED(name, english, japanese) \
    {.section = "Weapons", .key = name, .value = 1, .en = english, .ja = japanese, .helpEn = "Not tested in the game yet.", \
     .helpJa = "まだゲームで試していません。"}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = ShowState},
    {.section = "Settings", .key = "GuardDuringAttacks", .value = 1, .en = "Guard during attacks", .ja = "攻撃中もガードする",
     .helpEn = "The guard cuts the attack. Off: only while standing or walking.",
     .helpJa = "ガードすると攻撃は途切れます。切ると、立っているときと歩いているときだけです。"},
    {.section = "Settings", .key = "GuardUnderMantle", .value = 1, .en = "Guard while you cannot flinch", .ja = "ひるまない間もガードする",
     .helpEn = "Off: while a mantle or a move such as the Great Sword's tackle keeps you from flinching, your attacks go through.",
     .helpJa = "切ると、装衣や、大剣のタックルのような技でひるまない間は、攻撃を続けます。"},

    {.section = "AlsoGuardAgainst", .kind = Kind::Heading, .en = "Also guard against", .ja = "これもガードする"},
    NO_DAMAGE("GuardRoars", "Roars", "咆哮"),
    NO_DAMAGE("GuardWind", "Wind pressure", "風圧"),
    NO_DAMAGE("GuardTremors", "Tremors", "振動"),

    {.section = "Weapons", .kind = Kind::Heading, .flags = kOpen, .en = "Weapons", .ja = "武器"},
    WEAPON("GreatSword", "Great Sword", "大剣"),
    WEAPON("Lance", "Lance", "ランス"),
    WEAPON("SwordAndShield", "Sword & Shield", "片手剣"),
    UNTRIED("Gunlance", "Gunlance", "ガンランス"),
    WEAPON("ChargeBlade", "Charge Blade", "チャージアックス"),
};
enum {
    kEnabled, kStateLine, kDuringAttacks, kUnderMantle,
    kAgainstHeading, kRoars, kWind, kTremors,
    kWeaponHeading, kGreatSwordOn, kLanceOn, kSwordAndShieldOn, kGunlanceOn, kChargeBladeOn, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

// ---------- in which actions it may step in ----------
// The game's own action names are used ("WP_06::STAB1"), read from the running action, so a name the game does not have is simply never met.
// Everything that is not listed is left to the game: evades, reloads, slinger bursts, everything in the air, on ledges, walls, slopes and
// monsters, the clutch claw, sheathing, items, being hit or pushed back, guards of any kind, and all actions outside the weapon's own set.
enum class Act { None, Idle, Walk, Attack, Charge };
constexpr int kKinds = 5;
constexpr const char* kKindNames[] = {"other", "idle", "walk", "attack", "charge"};
constexpr int kGreatSword = 0, kSwordAndShield = 1, kLance = 6, kGunlance = 7, kChargeBlade = 9;       // the game's weapon numbers
constexpr int kWeaponSet = 3;                        // the action list of the weapon in hand
constexpr const char* kWeaponNames[] = {"Great Sword", "Sword & Shield", "Dual Blades", "Long Sword", "Hammer", "Hunting Horn", "Lance", "Gunlance",
                                        "Switch Axe", "Charge Blade", "Insect Glaive", "Bow", "Heavy Bowgun", "Light Bowgun"};

struct Weapon { int number, setting; const char *attacks, *charges; };
#define COMMON "WP_ON WALK_ON ATTACK_RECOIL LANDING_JUMP_ATTACK "
constexpr Weapon kWeapons[] = {
    {kGreatSword, kGreatSwordOn,
     COMMON "VSLASH SSLASH SSLASH_2 DODGE_SSLASH USLASH USLASH_2 STRIKE STRIKE_2 KICK STRONG_VSLASH STRONG_SSLASH ROTATION_SLASH SPIRIT_VSLASH "
     "SPIRIT_TACKLE SPIRIT_TACKLE_2 SPIRIT_SSLASH DODGE_TO_VSLASH LAND_AIR_CHARGE LAND_SLIDING_ATTACK LAND_SLIDING_ATTACK2 ASKILL_UTSUSEMI_ATTACK "
     "SPIRIT_VSLASH_FINISH_1_EX SPIRIT_VSLASH_FINISH_2_EX SPIRIT_VSLASH_FINISH_3_EX",
     "IDLE_TO_CHARGE CHARGE STRONG_CHARGE CHARGE_TURN STRONG_CHARGE_TURN SIDE_CHARGE SIDE_CHARGE_FROM_SPIRIT"},
    {kSwordAndShield, kSwordAndShieldOn,
     COMMON "COMBO_ATTACK1 COMBO_ATTACK2 COMBO_ATTACK3 GUARD_SLASH UPPER_SLASH SLIDE_SLASH HIGH_UPPER_SLASH SPIN_SLASH TURN_SLASH TURN_SLASH2 "
     "SHIELD_ATTACK SHIELD_ATTACK2 SHIELD_ATTACK3 TACKLE CHARGE_SLASH WALL_CLIMB_SLASH_LAND EM_STEP_SHIELD_ATTACK_LAND SHORYUKEN_SLASH_END STRIKE "
     "DASH_JUMP_ATTACK_NEUTRAL RUSH0_SHIELD_BASH RUSH0_SHIELD_BASH_JUST RUSH3_SHIELD_UPPER RUSH3_SHIELD_UPPER_JUST RUSH5_CONST_STAB_LAND "
     "RUSH5_CONST_STAB_LAND_JUST",
     "BACKSTEP_TO_CHARGE"},
    {kLance, kLanceOn,
     COMMON "STAB1 STAB2 STAB3 STAB_COUNTER STAB_UP1 STAB_UP2 STAB_UP3 STAB_UP_COUNTER FULL_SWING1 FULL_SWING2 FULL_SWING3 CHARGE_START_STAB "
     "CHARGE_COUNTER_S_STAB CHARGE_COUNTER_S_STAB_UP CHARGE_COUNTER_M_STAB CHARGE_COUNTER_M_STAB_UP CHARGE_END_STAB RUSH_STOP SHIELD_BASH "
     "RUSH_TO_TURN_STAB RUSH_TO_TURN_STAB_END STINGER SSTINGER STEP_STINGER JUMP_STAB_LANDING_STAB JUMP_GUARD_LANDING JUMP_STAB_LANDING "
     "RUSH_HIT_WALL",
     ""},
    {kGunlance, kGunlanceOn,
     COMMON "STAB1 STAB2 STAB3 UPPER1 UPPER2 STRIKE FULL_SWING DASH_STAB_UP SHOT SHOT_SKEW SHOT_UP FULL_BURST STEP_SHOT NO_AMMO PILE_NO_AMMO "
     "PILE_NO_AMMO_SKEW PILE_NO_AMMO_UP GUARD_STAB1 GUARD_STAB2 GUARD_STAB3 JUMP_SHOT_LANDING AIR_FULL_BURST_LANDING_AFTER_SHOT",
     "CHARGE_SHOT CHARGE_SHOT_SKEW CHARGE_SHOT_UP"},
    {kChargeBlade, kChargeBladeOn,
     COMMON "SWORD_DOWN_SLASH SWORD_UP_SLASH SWORD_UP_SLASH_FROM_SHIELD SWORD_SWEEP_SLASH SWORD_SWEEP_SLASH_FROM_AXE SWORD_CHARGE_FAIL_SLASH "
     "SWORD_CHARGE_SLASH SWORD_DASH_SLASH SWORD_MOVE_SLASH_FRONT SWORD_MOVE_SLASH_BACK SWORD_MOVE_SLASH_LEFT SWORD_MOVE_SLASH_RIGHT "
     "SWORD_BOTTLE_CHARGE_SLASH SHIELD_STAB BOTTLE_RELOAD_FAIL",
     "SWORD_CHARGE SWORD_BOTTLE_CHARGE"},
};
// coming to a stop takes up to 0.8 s, and turning on the spot is an action of its own
constexpr const char* kWalks = "WALK WALK_END WALK_TURN TURN SLOW_WALK WALK_TO_SLOW";

const Weapon* WeaponOfKind(int number) {             // null = it has no guard
    for (const Weapon& w : kWeapons) if (w.number == number) return &w;
    return nullptr;
}

bool Has(const char* list, const char* name) {
    const std::size_t length = std::strlen(name);
    for (const char* p = list; *(p += std::strspn(p, " "));) {
        const std::size_t n = std::strcspn(p, " ");
        if (n == length && !std::memcmp(p, name, n)) return true;
        p += n;
    }
    return false;
}

Act KindOf(int weapon, int set, const char* name) {  // None = not an action in which the mod may step in, or not one of the weapon in hand
    const Weapon* const w = WeaponOfKind(weapon);
    if (!w || set != kWeaponSet || std::strlen(name) < 8) return Act::None;
    if (std::memcmp(name, "WP_0", 4) || name[4] != '0' + weapon || name[5] != ':' || name[6] != ':') return Act::None;
    const char* const own = name + 7;
    return !std::strcmp(own, "IDLE") ? Act::Idle : Has(kWalks, own) ? Act::Walk : Has(w->attacks, own) ? Act::Attack :
           Has(w->charges, own) ? Act::Charge : Act::None;
}

bool IsPushBack(const char* name) { return std::strstr(name, "::DAMAGE_GUARD_") || std::strstr(name, "::DAMAGE_SGUARD_"); }

// ---------- the game's code: the same places as the SharpPluginLoader version checks. "??" = any byte ----------
struct CodePlace { const char* name; u64 rva; const char* bytes; };
constexpr CodePlace kProofs[] = {
    {"the test of the guard bits", 0x1218539, "8B 91 4C 89 00 00 8B C2 C1 E8 02 A8 01 0F 85 A3 00 00 00"},
    {"the attacker for the angle", 0x12184CE, "4C 8B 85 B8 01 00 00 4D 8B 40 08 41 8B 40 60 48 C1 E8 0A A8 01 74"},
    {"the direction of a hit", 0x1217472, "4D 8B 48 60 B8 06 00 00 00 49 F7 C1 00 40 10 00"},
    {"the direction types", 0x1217850, "B4 74 21 01 A4 75 21 01 B4 74 21 01 B4 74 21 01 E7 75 21 01 15 76 21 01 32 76 21 01"},
    {"the front of the hunter", 0x12176F4, "48 8B 4B 60 F3 0F 10 81 30 02 00 00"},
    {"the turn while aiming", 0x1F62480, "F3 0F 10 81 20 B2 00 00 F3 0F 5C 81 24 B2 00 00 C3"},
    {"the guard type", 0x121B689, "8B 96 D8 00 00 00 85 D2"},
    {"the angle of a guard", 0x11C99F4, "8B 86 74 03 00 00 48 81 C6 78 03 00 00"},
    {"the stamina of a guard", 0x11C2BC9, "0F 2F B9 90 06 00 00"},
    {"the result of a guard", 0x121D423, "C7 47 6C 25 00 00 00"},
    {"the own hunter", 0x1B4203B, "48 39 81 40 AE 00 00"},
};
// Where the game leaves the push-back of a guard out and writes the code 0: a middle push, a small push, and the mark of the motion that is asked
// for at a small push. A large push always has its code. When these bytes are others, the mod works all the same and concludes nothing from this
constexpr CodePlace kNoPushCode[] = {
    {"a middle push", 0x121D3C6, "8B 81 4C 89 00 00 C1 E8 05 A8 01 74 15 44 89 77 6C"},
    {"a small push", 0x121D3F5, "F6 81 4C 89 00 00 60 75 2E E8"},
    {"the mark of a motion", 0x1F63380, "48 8B 81 70 E4 00 00 8B 40 10 C1 E8 06 24 01 C3"},
};
// The function that receives a hit on a hunter: sub rsp,28 / mov rcx,[rcx+7658] / test rcx,rcx / je / call 1217E50 / xor eax,eax / ...
// The first 11 bytes may hold the jump of another mod
constexpr u64 kHitFunction = 0x1F51800, kHitInner = 0x1217E50, kHitSlot = 0x34A7078;       // the last one: its place in the hunter's method table
constexpr int kHitCut = 11, kHitCall = 16;
constexpr CodePlace kHitRest{"the function of a hit", kHitFunction + kHitCut, "48 85 C9 74 05 E8 ?? ?? ?? ?? 33 C0 48 83 C4 28 C3"};

// ---------- the game's data ----------
constexpr u64 kUpdate = 0x0C, kFlags = 0x60, kPosition = 0x160, kSideVector = 0x210, kFrontVector = 0x230;         // every unit
constexpr u32 kIsHunter = 1, kIsMonster = 1 << 1, kIsShell = 1 << 10, kIsPart = 1 << 25, kHunterLike = 0x104000;
constexpr u64 kShellFile = 0x288, kShellFileKind = 0x3A8, kShellOwner = 0xB40, kShellAim = 0xCD0, kPartOwner = 0x9E0;
constexpr u64 kGuardWord = 0x894C;                   // one of the state words of the hunter
constexpr u32 kGuardBit = 0x08, kGuarding = 0x18, kSpecialGuard = 0x10, kForbidden = 0x04;
constexpr u32 kNoPushToMiddle = 0x20, kNoPushSmall = 0x60;                   // with one of these bits the game asks for no push-back
constexpr u64 kMotionMarks = 0xE470;
constexpr u64 kActionNow = 0x6274, kActionLists = 0x6230, kExeSize = 0x5600000;
constexpr u64 kPlayerParam = 0x5011F58, kStaminaParam = 0x5011F60, kSkillParam = 0x5011F68, kSkillTable = 0x5012048;

// ---------- small helpers ----------
template <class T> T Get(u64 address) {              // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

bool Bit(u32 word, int bit) { return word >> bit & 1; }

template <int N> struct Text {
    char s[N] = {};
    int length = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(s + length, static_cast<std::size_t>(N - length), format, args);
        va_end(args);
        length = std::min(length + std::max(n, 0), N - 1);
    }
};

struct Num {                                         // a number for the log, without zeros at its end
    char s[48];
    explicit Num(double v, int digits = 3) {
        if (std::isnan(v)) {
            std::memcpy(s, "NaN", 4);
            return;
        }
        std::snprintf(s, sizeof s, "%.*f", digits, v);
        if (char* const point = std::strchr(s, '.')) {
            char* end = point + std::strlen(point);
            while (end[-1] == '0') --end;
            *(end[-1] == '.' ? end - 1 : end) = 0;
        }
    }
};

struct Lock {
    SRWLOCK& lock;
    explicit Lock(SRWLOCK& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~Lock() { ReleaseSRWLockExclusive(&lock); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

// ---------- the log: lines wait here, because the hook must not write to a file; the next frame writes them ----------
constexpr int kWaitingLines = 64, kLineSize = 3000;
SRWLOCK gLineLock = SRWLOCK_INIT;
char gLines[kWaitingLines][kLineSize];
int gFirstLine, gLineCount, gLinesLost;

bool LogOn() { return gDetail.load(std::memory_order_relaxed); }

__attribute__((format(printf, 1, 2))) void Say(const char* format, ...) {
    if (!LogOn()) return;
    Lock lock(gLineLock);
    if (gLineCount == kWaitingLines) {
        ++gLinesLost;
        return;
    }
    va_list args;
    va_start(args, format);
    std::vsnprintf(gLines[(gFirstLine + gLineCount++) % kWaitingLines], kLineSize, format, args);
    va_end(args);
}

void WriteLines() {
    static char line[kLineSize];
    while (true) {
        {
            Lock lock(gLineLock);
            if (!gLineCount) break;
            std::memcpy(line, gLines[gFirstLine], kLineSize);
            gFirstLine = (gFirstLine + 1) % kWaitingLines;
            --gLineCount;
        }
        constexpr int kPart = 980;                   // the log takes a little more than this in one line
        const char* at = line;
        for (int left = static_cast<int>(std::strlen(line)); left > 0; at += kPart, left -= kPart)
            Detail("%s%.*s", at == line ? "" : "  ... ", kPart, at);
    }
}

// ---------- one hit: what the game knows about it before its own function runs, and what came of it ----------
// Every address and every rule was read in the game's code (build 421810): the hit function 0x1217E50, its angle 0x1217460, the guard numbers
// 0x11C97A0, the guard check 0x121B5E0 and the stamina factor 0x11C2BA0.
enum class Outcome { Unclear, Died, Ignored, Guarded, GuardedNoPush, Broke, AngleRefused, NotGuarded };
constexpr const char* kOutcomeNames[] = {"Unclear", "Died", "Ignored", "Guarded", "GuardedNoPush", "Broke", "AngleRefused", "NotGuarded"};
constexpr int kNameRoom = 96;

struct Hit {
    int no, frame;
    double at;
    const char* unread;                              // the first thing that could not be read, or null

    // the hunter
    u64 player, healthAt, staminaAt, damageAt, weaponAt, skillsAt;
    bool controlled, drawn, axeMode, hasWeapon;
    int weapon = -1, set, id, sharpness, sharpnessAfter;
    u32 guard, special, mantle;                      // the words 0x894C, 0x8948, 0x8950
    u8 busy, hurt, mark, markAfter;                  // 0x7626, damage + 0x70, 0x14F5
    float health, healthAfter, stamina, staminaAfter, actionTime, boost, boostAfter;
    char action[kNameRoom];
    Act kind;

    // who hits, and with what
    u64 attacker, owner;
    u32 attackerFlags, ownerFlags;
    int shellKind = -1, monster = -1, monsterSet = -1, monsterId = -1;
    char monsterAction[kNameRoom];
    int index, knockback, guardType, directionType;
    float power, damage, fixed, element;

    // the angle, in degrees: worked out before the call, and by the game
    bool angleKnown, gameAngleNew;
    double angle, gameAngle;

    // the guard
    float halfAngle, limit0, limit1, factor = std::numeric_limits<float>::quiet_NaN(), powerGuardLeft = 1, costs[3];
    bool guardUp;
    int resist;                                      // a roar, wind, a tremor: the level of the skill against it
    int level = -1;                                  // the push that is expected: 0 small, 1 middle, 2 large
    bool noPush;                                     // the game asks for no push-back now, so its code stays 0 for a guard, too
    float Cost() const { return level < 0 ? 0 : costs[level]; }      // the full price in stamina, before skills

    // what was done and what came of it
    char why[100];                                   // why it was left alone, "" = guarded for the player
    int codeBefore, code;
    u8 direction[0x14], directionAfter[0x14];
    Outcome outcome;
    int push = -1;
    double cost;                                     // of the mod's own work, in milliseconds
};

// ---------- reads that must work ----------
template <class T> T Need(Hit& h, u64 at, const char* what) {
    T v;
    if (Read(at, v)) return v;
    if (!h.unread) h.unread = what;
    return T{};
}

float Number(Hit& h, u64 at, const char* what) {
    const float v = Need<float>(h, at, what);
    if (!std::isfinite(v) && !h.unread) h.unread = what;
    return v;
}

bool Alive(u64 unit) { return unit && Get<u8>(unit + kUpdate) & 0x0E; }

// The name of an action of a hunter or a monster ("" = none), and how long it has been running.
void NameOf(u64 unit, int set, int id, char (&name)[kNameRoom], float& time) {
    i32 count;
    time = 0;
    name[0] = 0;
    const u64 list = unit + kActionLists + static_cast<u64>(set) * 16;
    if (set < 0 || set > 3 || id < 0 || !Read(list + 8, count) || id >= count) return;
    const u64 action = Get<u64>(Get<u64>(list) + static_cast<u64>(id) * 8);
    if (!action) return;
    time = Get<float>(action + 8);
    const u64 at = Get<u64>(action + 0x20);
    if (at > Exe() && at < Exe() + kExeSize) ReadText(at, name, sizeof name);       // the names stand in the exe
}

void ReadAttack(Hit& h, u64 hit) {
    const u64 a = h.attacker = Need<u64>(h, hit + 0x08, "the attacker"), node = Need<u64>(h, hit + 0x38, "the attacker");
    h.attackerFlags = Need<u32>(h, a + kFlags, "the attacker");
    if (h.attackerFlags & kIsShell) h.shellKind = Need<i32>(h, Need<u64>(h, a + kShellFile, "the shell") + kShellFileKind, "the shell");
    // the owner as the game finds it (0x12DBE50)
    u64 o = 0;
    if (Alive(a)) {
        const u64 box = node ? Get<u64>(node + 0x78) : 0;
        o = box ? Get<u64>(box + 0x1D8) : 0;
        if (!Alive(o)) {
            o = h.attackerFlags & kIsShell ? Get<u64>(a + kShellOwner) : h.attackerFlags & kIsPart ? Get<u64>(a + kPartOwner) : a;
            if (o != a && !Alive(o)) o = 0;
        }
    }
    h.owner = o;
    if (o) h.ownerFlags = Need<u32>(h, o + kFlags, "the owner of the attack");
    if (h.ownerFlags & kIsMonster) {
        float time;
        if (!Read(o + 0x12280, h.monster)) h.monster = -1;
        h.monsterSet = Get<i32>(o + kActionNow);
        h.monsterId = Get<i32>(o + kActionNow + 4);
        NameOf(o, h.monsterSet, h.monsterId, h.monsterAction, time);
    }
    // the copy of the attack that the game made for this one hit
    const u64 attack = Need<u64>(h, hit + 0xB8, "the attack");
    h.index = Need<i32>(h, attack + 0x08, "the attack");
    h.damage = Number(h, attack + 0x20, "the attack");
    h.fixed = Number(h, attack + 0x24, "the attack");
    h.element = Number(h, attack + 0x44, "the attack");
    h.knockback = Need<i32>(h, attack + 0xA0, "the attack");
    h.directionType = Need<i32>(h, attack + 0xC0, "the attack");
    h.power = Number(h, attack + 0xC8, "the attack");
    h.guardType = Need<i32>(h, attack + 0xD8, "the attack");
}

// ---------- the angle ----------
constexpr double kDegrees = 180 / 3.14159265358979323846;
constexpr float kTiny = 1.1920929e-7f;
struct Vec {
    float x = 0, y = 0, z = 0;
    Vec operator-() const { return {-x, -y, -z}; }
};

bool Vector(u64 at, Vec& v) { return Read(at, v) && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// front, turned about the upright axis by turn degrees, against the opposite of d. Degrees, -180 to 180.
double AngleBetween(const Vec& front, float turn, const Vec& d) {
    const float radians = turn * 0.0174532924f, s = std::sin(radians), c = std::cos(radians);
    const float x = front.x * c + front.z * s, z = front.z * c - front.x * s;
    const Vec b = -d;
    const float dot = front.y * b.y + x * b.x + z * b.z;
    if (std::isnan(dot)) return std::numeric_limits<double>::quiet_NaN();
    const double angle = std::acos(static_cast<double>(std::clamp(dot, -1.0f, 1.0f))) * kDegrees;
    return z * b.x - b.z * x < 0 ? -angle : angle;
}

// The angle between the hunter's front and the way the hit comes from, as 0x1217460 works it out (in three dimensions, with the turn of the
// upper body while aiming). The game stores it only inside its own function, which is too late for a decision.
void ReadAngle(Hit& h) {
    const u64 from = h.attackerFlags & kIsShell ? (Alive(h.attacker) ? h.attacker : 0) : h.owner;
    u32 flags;
    if (!from || !Read(from + kFlags, flags)) return;
    Vec d;
    switch (flags & kHunterLike ? 6 : h.directionType) {
        case 0: case 2: case 3:                      // the way the attacker looks, or a shell of a hunter flies
            if (!Vector(from + kFrontVector, d)) return;
            if (flags & kIsShell) {
                const u64 o = Get<u64>(from + kShellOwner);
                Vec aim;
                if (!Alive(o) || !(Get<u32>(o + kFlags) & kIsHunter)) break;
                if (!Vector(from + kShellAim, aim)) return;
                if (aim.x * aim.x + aim.y * aim.y + aim.z * aim.z > kTiny) d = aim;
            }
            break;
        case 1:
            if (!Vector(from + kFrontVector, d)) return;
            d = -d;
            break;
        case 4:
            if (!Vector(from + kSideVector, d)) return;
            break;
        case 5:
            if (!Vector(from + kSideVector, d)) return;
            d = -d;
            break;
        case 6: {                                    // the flat line from the attacker to the hunter
            Vec me, it;
            if (!Vector(h.player + kPosition, me) || !Vector(from + kPosition, it)) return;
            d = {me.x - it.x, 0, me.z - it.z};
            const float length = std::sqrt(d.x * d.x + d.z * d.z);
            if (length >= kTiny) d = {d.x / length, 0, d.z / length};
            break;
        }
        default: return;                             // the game keeps the direction of an earlier hit
    }
    Vec front;
    float turn, turnBase;
    if (!Vector(h.player + kFrontVector, front) || !Read(h.player + 0xB220, turn) || !Read(h.player + 0xB224, turnBase)) return;
    h.angle = AngleBetween(front, turn - turnBase, d);
    h.angleKnown = std::isfinite(h.angle);
}

// ---------- the numbers of the guard ----------
// One number of a skill at the level the hunter has it (0x1922190), or none when he does not have it.
int Skill(Hit& h, int skill, int number, int none) {
    constexpr const char* kWhat = "the skills";
    const u32 row = Need<u32>(h, Need<u64>(h, h.player + 0x126D8, kWhat) + 0x84 + static_cast<u64>(skill) * 24, kWhat);
    if (!row) return none;
    const u64 table = Need<u64>(h, Exe() + kSkillTable, kWhat);
    if (row >= Need<u32>(h, table + 0xB8, kWhat)) {
        if (!h.unread) h.unread = kWhat;
        return none;
    }
    const u64 at = Need<u64>(h, Need<u64>(h, table + 0xC8, kWhat) + row * 8ull, kWhat);
    return Need<std::int16_t>(h, at + 0x24 + static_cast<u64>(number) * 2, kWhat);
}

// By how much skills, food, tools and ailments change the stamina a guard costs, for a hunter with the weapon drawn (0x11C2BA0). Under an
// ailment it can be above 1.
float StaminaFactor(Hit& h, u64 all) {
    constexpr const char* kWhat = "the stamina a guard costs";
    const u64 s = h.skillsAt, tools = Need<u64>(h, Exe() + kStaminaParam, kWhat), skills = Need<u64>(h, Exe() + kSkillParam, kWhat);
    const auto on = [&](u64 at) { return Number(h, s + at, kWhat) > 0; };
    const auto number = [&](u64 at) { return Number(h, at, kWhat); };
    const auto percent = [&](int skill, int which) { return static_cast<float>(Skill(h, skill, which, 100)) * 0.01f; };
    float f = 1;
    if (on(0x690)) f = number(tools + 0xF8);
    if (on(0x694)) f *= number(tools + 0xF4);
    if (on(0x754)) f *= number(skills + 0x6C8);
    if (on(0x50) || on(0x4C)) f *= number(skills + 0xC94);
    if (on(0x13C)) f *= number(skills + 0xC94);
    if (on(0x5F8)) f *= number(all + 0x2988);
    if (on(0x738)) f *= percent(0x3D, 1);
    if (Need<u8>(h, s + 0x751, kWhat)) f *= percent(0x43, 0);
    if (Bit(Need<u32>(h, h.player + 0x8940, kWhat), 9) || Need<u32>(h, h.player + 0x8958, kWhat) & 0xC00) f *= percent(0x6F, 0);
    if (Bit(Need<u32>(h, h.player + 0x1261C, kWhat), 31)) f *= number(all + 0x68A4);
    f *= percent(0x50, 1);
    const float least = number(all + 0x358);
    return std::isnan(f) || std::isnan(least) ? std::numeric_limits<float>::quiet_NaN() : std::max(f, least);
}

// The hits without damage that stop a hunter, each with a switch of its own: 3 tremor, 5 roar, 6 wind (the game sends them to 0x121D610,
// 0x121CB10 and 0x121E340). With them the skill against it and the level at which nothing is left of it.
struct Against { int kind; const char* name; int setting, skill, most; };
constexpr Against kAgainst[] = {{3, "a tremor", kTremors, 13, 3}, {5, "a roar", kRoars, 11, 5}, {6, "wind", kWind, 12, 5}};
const Against* AgainstKind(int kind) {
    for (const Against& a : kAgainst) if (a.kind == kind) return &a;
    return nullptr;
}

bool gNoPushKnown;                                   // the bytes of kNoPushCode are as expected

bool AsksForNoPush(const Hit& h) {
    if (!gNoPushKnown || h.level > 1) return false;
    if (h.level == 1) return h.guard & kNoPushToMiddle;
    return h.guard & kNoPushSmall || Bit(Get<u32>(Get<u64>(h.player + kMotionMarks) + 0x10), 6);
}

void ReadGuard(Hit& h) {
    const u64 p = h.player, param = Need<u64>(h, p + 0x7810, "the numbers of the weapon");
    const u64 all = Need<u64>(h, Exe() + kPlayerParam, "the numbers of the guard");
    h.halfAngle = Number(h, param + 0x374, "the angle of the guard");
    // the limits are signed bytes, and what the Guard skill and a charged shield add wraps around as in the game
    int bonus = Skill(h, 0x50, 0, 0);
    if (h.weapon == kChargeBlade && h.hasWeapon && Need<float>(h, h.weaponAt + 0x2378, "the shield charge") > 0)
        bonus += Need<u8>(h, param + 0x854, "the shield charge");
    h.limit0 = static_cast<i8>(Need<i8>(h, param + 0x380, "the limits of the guard") + bonus);
    h.limit1 = static_cast<i8>(Need<i8>(h, param + 0x390, "the limits of the guard") + bonus);
    for (u64 i = 0; i < 3; ++i) h.costs[i] = Number(h, all + (h.shellKind == 0x70 ? 0x249C : 0x2484 + i * 4), "the stamina a guard costs");
    h.guardUp = Skill(h, 0x8A, 0, 0) > 0 || Skill(h, 0x9D, 0, 0) > 0 || Skill(h, 0xC1, 0, 0) > 0;
    h.factor = StaminaFactor(h, all);
    if (const Against* const a = AgainstKind(h.knockback))
        h.resist = Need<i8>(h, Need<u64>(h, p + 0x126D8, "the skills") + 0x80 + static_cast<u64>(a->skill) * 24, "the skills");
    h.level = h.power > h.limit0 ? h.power > h.limit1 ? 2 : 1 : 0;
    h.noPush = AsksForNoPush(h);
}

// All facts before the game's function runs. When the hunter is not controlled here, nothing else is read.
void ReadHit(Hit& h, u64 player, u64 hit) {
    h.player = player;
    h.controlled = Need<u32>(h, player + 0x8938, "the state of the hunter") & 1;
    if (!h.controlled) return;
    h.guard = Need<u32>(h, player + kGuardWord, "the guard bits");
    h.special = Need<u32>(h, player + 0x8948, "the state of the hunter");
    h.mantle = Need<u32>(h, player + 0x8950, "the state of the mantle");
    h.busy = Need<u8>(h, player + 0x7626, "the state of the hunter");
    h.mark = Get<u8>(player + 0x14F5);
    h.healthAt = Need<u64>(h, player + 0x7630, "the health");
    h.staminaAt = Need<u64>(h, player + 0x7638, "the stamina");
    h.damageAt = Need<u64>(h, player + 0x7658, "the damage part");
    h.skillsAt = Need<u64>(h, player + 0x7D20, "the skills");
    h.health = Number(h, h.healthAt + 0x64, "the health");
    h.stamina = Number(h, h.staminaAt + 0x6C, "the stamina");
    h.codeBefore = Need<i32>(h, h.damageAt + 0x6C, "the damage part");
    h.hurt = Need<u8>(h, h.damageAt + 0x70, "the damage part");
    if (!Read(h.damageAt + 0x90, h.direction)) std::memset(h.direction, 0, sizeof h.direction);
    h.boost = Get<float>(h.skillsAt + 0x79C);

    h.drawn = Need<u8>(h, player + 0x76A8, "whether the weapon is drawn");
    h.weaponAt = Need<u64>(h, player + 0x76B0, "the weapon");
    h.hasWeapon = Alive(h.weaponAt);
    if (h.hasWeapon) {
        h.weapon = Need<i32>(h, h.weaponAt + 0x9F8, "the kind of the weapon");
        h.sharpness = Get<i32>(h.weaponAt + 0x20F8);
        if (h.weapon == kChargeBlade) h.axeMode = Need<u8>(h, h.weaponAt + 0x20E2, "the axe mode");
        if (h.weapon == kLance) h.powerGuardLeft = Number(h, h.weaponAt + 0x23E0, "the power guard");
    }

    h.set = Need<i32>(h, player + kActionNow, "the action");
    h.id = Need<i32>(h, player + kActionNow + 4, "the action");
    NameOf(player, h.set, h.id, h.action, h.actionTime);
    h.kind = KindOf(h.weapon, h.set, h.action);

    ReadAttack(h, hit);
    ReadAngle(h);
    if (WeaponOfKind(h.weapon)) ReadGuard(h);
}

void ReadAfter(Hit& h) {
    h.code = Get<i32>(h.damageAt + 0x6C);
    h.healthAfter = Get<float>(h.healthAt + 0x64);
    h.staminaAfter = Get<float>(h.staminaAt + 0x6C);
    h.markAfter = Get<u8>(h.player + 0x14F5);
    h.boostAfter = Get<float>(h.skillsAt + 0x79C);
    if (h.hasWeapon) h.sharpnessAfter = Get<i32>(h.weaponAt + 0x20F8);
    h.gameAngle = std::numeric_limits<double>::quiet_NaN();
    if (!Read(h.damageAt + 0x90, h.directionAfter)) return;
    h.gameAngleNew = std::memcmp(h.direction, h.directionAfter, sizeof h.direction) != 0;
    float radians;
    std::memcpy(&radians, h.directionAfter + 0x10, sizeof radians);
    h.gameAngle = radians * kDegrees;
}

// ---------- the decision, from the facts alone ----------
constexpr double kAngleMargin = 5;                   // this much inside the game's own limit

bool OneOf(int v, std::initializer_list<int> list) { return std::find(list.begin(), list.end(), v) != list.end(); }

// Why the game leaves its hit function before it looks at the guard (0x1217E71 to 0x1217F77), or null.
const char* Skipped(const Hit& h) {
    if (!(h.health > 0)) return "no health left";
    if (h.busy) return "the game ignores hits now";
    if (h.hurt && !OneOf(h.shellKind, {0x6B, 0x6D, 0x71, 0x72})) return "already hurt since the last update";
    if (Bit(h.special, 25) && h.ownerFlags & kHunterLike) return "the game ignores hits of hunters now";
    if (Bit(h.special, 26) && h.ownerFlags & kIsMonster) return "the game ignores hits of monsters now";
    return nullptr;
}

// What stands against a guard in the game's own check (0x121B5E0) once a guard bit is set, or null. h.level is then the push.
// margin: degrees that are taken off the angle of the guard.
const char* Refused(const Hit& h, double margin) {
    const bool guardUp = h.guardUp || (h.weapon == kLance && h.powerGuardLeft <= 0);
    if (!OneOf(h.guardType, {0, 1, 3, 4})) return "it can not be guarded";
    if (h.guardType >= 3 && !guardUp) return "needs Guard Up";
    if (h.guardType == 0 || h.guardType == 4) {
        if (!h.angleKnown) return "the direction of the hit is not known";
        if (!(std::fabs(h.angle) <= h.halfAngle - margin)) return "from outside the guard";
    }
    if (h.level < 0 || h.level > 2 || !(h.Cost() >= 0) || !(h.factor > 0)) return "the stamina it costs is not known";
    // the full price, although skills nearly always make it cheaper; more when something makes it dearer
    if (!(h.stamina > h.Cost() * std::max(1.0f, h.factor))) return "not enough stamina";
    return nullptr;
}

// Why this hit is left to the game, or null: guard it. "after" is the second half of the reason, or "".
const char* WhyNot(const Hit& h, const char*& after) {
    const auto on = [](int setting) { return gSettings[setting].On(); };
    const Weapon* const weapon = WeaponOfKind(h.weapon);
    after = "";
    if (h.unread) {
        after = h.unread;
        return "could not read ";
    }
    if (!h.controlled) return "not your hunter";
    if (!h.hasWeapon || !weapon) return "this weapon has no guard";
    if (!on(weapon->setting)) return "this weapon is switched off";
    if (!h.drawn) return "the weapon is sheathed";
    if (h.axeMode) return "axe mode";
    if (h.guard & kGuarding) return "already guarding";
    if (h.guard & kForbidden) return "the game forbids a guard now";
    if (const char* const skipped = Skipped(h)) return skipped;
    if (!h.owner || !(h.ownerFlags & kIsMonster)) return "not from a monster";
    if (OneOf(h.shellKind, {0x21, 0x22, 0x65})) return "the game never asks the guard for this shell";
    // 4 is a shake of the ground that does something only in rare states, 7 marks and shoves without damage, 14 is a check between monsters
    if (OneOf(h.knockback, {4, 7})) return "does nothing to a hunter";
    if (OneOf(h.knockback, {14, 15, 25, 26})) return "the game never asks the guard for this kind";
    if (OneOf(h.knockback, {1, 2, 48, 49, 51, 59, 61})) return "a pin or a pull";
    if (const Against* const a = AgainstKind(h.knockback)) {
        if (!on(a->setting)) return a->name;
        // a guard would only cut what the hunter is doing
        after = Bit(h.special, 23) || Bit(h.special, 24) ? " that does not stop you now" : h.resist >= a->most ? " that your skill stops" : "";
        if (*after) return a->name;
    } else if (!(h.damage > 0 || h.fixed > 0 || h.element > 0)) {
        return "no damage";
    }
    if (h.kind == Act::None) return "not during this action";
    if ((h.kind == Act::Attack || h.kind == Act::Charge) && !on(kDuringAttacks)) return "attacks are switched off";
    if (Bit(h.mantle, 31)) return "the mantle dodges by itself";
    if (Bit(h.special, 23) && !on(kUnderMantle)) return "you cannot be made to flinch now (a mantle or the move itself)";
    if (!(h.halfAngle > 0 && h.halfAngle <= 180)) return "the angle of the guard is not known";
    return Refused(h, kAngleMargin);
}

// What the game made of a hit that arrived with a guard bit set. The codes 0x25 to 0x2A and 0x48 to 0x4A are those of a guard.
Outcome ResultOf(const Hit& h, int& push) {
    push = -1;
    const float paid = h.stamina - h.staminaAfter;
    if ((h.code >= 0x25 && h.code <= 0x2A) || (h.code >= 0x48 && h.code <= 0x4A)) {
        // the second hit of one update keeps the code of the first, and another mod can give the stamina back at once
        if (h.code == h.codeBefore && !(paid > 0) && h.markAfter == h.mark) return Outcome::Unclear;
        push = h.code >= 0x48 ? h.code - 0x48 : (h.code - 0x25) % 3;
        return Outcome::Guarded;
    }
    // the damage that comes through a guard took the last health: the game then leaves out the push-back, its code and the stamina
    if (h.health > 0 && h.healthAfter <= 0) return Outcome::Died;
    if (!h.code && paid > 0 && h.staminaAfter > 0) return Outcome::GuardedNoPush;
    if (h.stamina > 0 && h.staminaAfter <= 0) return Outcome::Broke;
    // A guard without a push-back is known by its stamina alone, and Guard Everything gives that back at once when hits come fast. The mark is set
    // by every guard (0x121D00B): without it the hit went through while the hunter could not be made to flinch, and the code is 0, too
    if (!h.code && h.noPush && h.markAfter) return Outcome::Unclear;
    // Nothing came of it: an early exit, or a skill that takes small damage away after the guard has made it small (0x1218BFD)
    if (h.code == h.codeBefore && h.healthAfter == h.health && paid == 0) return Outcome::Ignored;
    return (h.guardType == 0 || h.guardType == 4) && std::fabs(h.gameAngle) > h.halfAngle ? Outcome::AngleRefused : Outcome::NotGuarded;
}

// ---------- what is known: written in the game's thread; the hook asks the first ones on any thread ----------
std::atomic<bool> gReady{false}, gEnabled{false}, gInQuest{false};           // gInQuest: also on an expedition and in the Guiding Lands
std::atomic<double> gLastTick{-100.0};
std::atomic<u64> gHunter{0};
std::atomic<DWORD> gGameThread{0};
std::atomic<const char*> gStopWhy{nullptr};          // why it guards nothing any more until the game is restarted
const char* gOffReason;                              // why the mod could not start
int gFrame, gHits;

constexpr int kMostWrong = 3, kPushBackFrames = 10, kTrustAfter = 5;
constexpr double kPushBackSeconds = 0.15, kSameAngle = 1;

// for the whole game start: the stop conditions
int gWrong, gMissing, gAngleSame, gAngleOff;
// for the summary of the quest, the first four by kind of action
struct Counts {
    int guards[kKinds], pushBacks[kKinds], noPushBacks[kKinds], left[kKinds], pushes[4];
    int angleRefused, ignored, wrong, realRight, realWrong, notWritten, timed;
    double lost, msSum, msMost;
    int Guards() const { return pushes[0] + pushes[1] + pushes[2] + pushes[3]; }
} gCounts;
int gLinesNow;
double gLinesSince;
struct Reason { char name[100]; int count; };
constexpr int kMostReasons = 100;
Reason gReasons[kMostReasons];                       // in the order of their names
int gReasonCount;

void StopGuarding(const char* why) {
    const char* none = nullptr;
    if (gStopWhy.compare_exchange_strong(none, why)) Say("STOPPED: %s. No more guards until the game is restarted; the log goes on", why);
}

// ---------- one line per hit ----------
constexpr const char* kMonsterNames[] = {
    "Anjanath", "Rathalos", "Aptonoth", "Jagras", "ZorahMagdaros", "Mosswine", "Gajau", "GreatJagras", "KestodonM", "Rathian", "PinkRathian",
    "AzureRathalos", "Diablos", "BlackDiablos", "Kirin", "Behemoth", "KushalaDaora", "Lunastra", "Teostra", "Lavasioth", "Deviljho", "Barroth",
    "Uragaan", "Leshen", "Pukei", "Nergigante", "XenoJiiva", "KuluYaKu", "TzitziYaKu", "Jyuratodus", "TobiKadachi", "Paolumu", "Legiana",
    "GreatGirros", "Odogaron", "Radobaan", "VaalHazak", "Dodogama", "KulveTaroth", "Bazelgeuse", "Apceros", "KelbiM", "KelbiF", "Hornetaur",
    "Vespoid", "Mernos", "KestodonF", "Raphinos", "Shamos", "Barnos", "Girros", "AncientLeshen", "Gastodon", "Noios", "Magmacore", "Magmacore2",
    "Gajalaka", "SmallBarrel", "LargeBarrel", "TrainingPole", "TrainingWagon", "Tigrex", "Nargacuga", "Barioth", "SavageDeviljho", "Brachydios",
    "Glavenus", "AcidicGlavenus", "FulgurAnjanath", "CoralPukei", "RuinerNergigante", "ViperTobi", "NightshadePaolumu", "ShriekingLegiana",
    "EbonyOdogaron", "BlackveilVaal", "SeethingBazelgeuse", "Beotodus", "Banbaro", "Velkhana", "Namielle", "Shara", "Popo", "Anteka", "Wulg",
    "Cortos", "Boaboa", "Alatreon", "GoldRathian", "SilverRathalos", "YianGaruga", "Rajang", "FuriousRajang", "BruteTigrex", "Zinogre",
    "StygianZinogre", "RagingBrachy", "SafiJiiva", "Unavailable", "ScarredYianGaruga", "FrostfangBarioth", "Fatalis"};
static_assert(std::size(kMonsterNames) == 102);

struct Short {                                       // "3:65 WP_06::STAB1 (attack)"
    char s[140];
    explicit Short(const Hit& h) { std::snprintf(s, sizeof s, "%d:%d %s (%s)", h.set, h.id, h.action, kKindNames[static_cast<int>(h.kind)]); }
};

double Tenths(double v) { return std::nearbyint(v * 10) / 10; }

void SayHit(const char* what, const Hit& h, const char* verdict) {
    if (!LogOn()) return;
    if (h.at - gLinesSince > 1) {
        gLinesSince = h.at;
        gLinesNow = 0;
    }
    if (++gLinesNow > 40) {
        ++gCounts.notWritten;
        return;
    }
    Text<kLineSize> t;
    t.Add("%s #%d %s | %s", what, h.no, verdict, h.weapon >= 0 && h.weapon < 14 ? kWeaponNames[h.weapon] : "no weapon");
    if (!h.controlled) {
        Say("%s", t.s);
        return;
    }
    t.Add("%s%s, %s at %s s | by ", h.axeMode ? " (axe)" : "", h.drawn ? "" : " sheathed", Short(h).s, Num(h.actionTime).s);
    if (h.monster >= 0)
        t.Add("%s (%d) in %d:%d %s", h.monster < 102 ? kMonsterNames[h.monster] : "?", h.monster, h.monsterSet, h.monsterId, h.monsterAction);
    else if (!h.owner) t.Add("nobody");
    else t.Add("something else, flags 0x%X", h.ownerFlags);
    t.Add(", attack %d, kind %d, guard type %d, power %s, damage %s+%s+%s", h.index, h.knockback, h.guardType, Num(h.power, 2).s, Num(h.damage, 2).s,
          Num(h.fixed, 2).s, Num(h.element, 2).s);
    if (h.shellKind >= 0) t.Add(", shell kind 0x%X", static_cast<u32>(h.shellKind));
    t.Add(" | angle %s, in the game %s%s, direction type %d, half angle %s", h.angleKnown ? Num(Tenths(h.angle)).s : "not known",
          Num(Tenths(h.gameAngle)).s, h.gameAngleNew ? "" : " (from an earlier hit)", h.directionType, Num(h.halfAngle, 1).s);
    if (h.level >= 0)
        t.Add(" | expected push %d (limits %.0f/%.0f, Guard Up %s) for %s stamina x%s", h.level, h.limit0, h.limit1, h.guardUp ? "yes" : "no",
              Num(h.Cost(), 2).s, Num(h.factor).s);
    t.Add(" | code 0x%X -> 0x%X, health %s -> %s, stamina %s -> %s, sharpness %d -> %d", static_cast<u32>(h.codeBefore), static_cast<u32>(h.code),
          Num(h.health, 2).s, Num(h.healthAfter, 2).s, Num(h.stamina, 2).s, Num(h.staminaAfter, 2).s, h.sharpness, h.sharpnessAfter);
    if (h.boost > 0 || h.boostAfter > 0) t.Add(", Offensive Guard %s -> %s", Num(h.boost, 2).s, Num(h.boostAfter, 2).s);
    t.Add(" | 894C 0x%X, 8948 0x%X, 8950 0x%X | %.3f ms", h.guard, h.special, h.mantle, h.cost);
    Say("%s", t.s);
}

void CountReason(const char* name) {
    Reason* const end = gReasons + gReasonCount;
    Reason* const at = std::find_if(gReasons, end, [name](const Reason& r) { return std::strcmp(r.name, name) >= 0; });
    if (at != end && !std::strcmp(at->name, name)) {
        ++at->count;
    } else if (gReasonCount < kMostReasons) {
        std::copy_backward(at, end, end + 1);
        std::snprintf(at->name, sizeof at->name, "%s", name);
        at->count = 1;
        ++gReasonCount;
    }
}

// ---------- the push-back that must follow a guard ----------
struct Wait {
    bool active;
    int no, frame, kind, next;
    double at;
    char from[140], two[120];                        // the action before the hit, and the one 2 frames after it
    bool seen, written;
    int seenAfter;
    double seenSeconds;
} gWait;
Action gLastAction;
float gLastTime;

__attribute__((format(printf, 1, 2))) void EndWait(const char* format, ...) {
    char why[400];
    va_list args;
    va_start(args, format);
    std::vsnprintf(why, sizeof why, format, args);
    va_end(args);
    Say("AFTER #%d: %s, out of %s", gWait.no, why, gWait.from);
    gWait.active = false;
}

void FollowGuard(u64 hunter, double now) {
    Wait& w = gWait;
    const int frames = gFrame - w.frame;
    char name[kNameRoom], text[120];
    float time;
    Action a;
    if (!Read(hunter + kActionNow, a.set) || !Read(hunter + kActionNow + 4, a.id)) return;
    NameOf(hunter, a.set, a.id, name, time);
    const bool other = a.set != gLastAction.set || a.id != gLastAction.id || time < gLastTime - 0.001f;
    gLastAction = a;
    gLastTime = time;
    std::snprintf(text, sizeof text, "%d:%d %s", a.set, a.id, name);
    if (!w.seen && IsPushBack(name)) {
        w.seen = true;
        w.seenAfter = frames;
        w.seenSeconds = now - w.at;
        ++gCounts.pushBacks[w.kind];
    } else if (w.written && other) {
        Say("NEXT #%d: %s s after the guard: %s", w.no, Num(now - w.at).s, text);
        if (++w.next >= 3) {
            w.active = false;
            return;
        }
    }
    if (frames >= 2 && !w.two[0]) std::memcpy(w.two, text, sizeof w.two);
    if (!w.written && w.seen && w.two[0]) {
        w.written = true;
        Say("AFTER #%d: the push-back began after %d frames, %s s; 2 frames after the hit %s, before it %s", w.no, w.seenAfter,
            Num(w.seenSeconds).s, w.two, w.from);
    }
    if (!w.seen && frames >= kPushBackFrames && now - w.at >= kPushBackSeconds) {
        ++gCounts.noPushBacks[w.kind];
        ++gMissing;
        EndWait("NO PUSH-BACK within %d frames (%d of %d); 2 frames after the hit %s, now %s", frames, gMissing, kMostWrong, w.two, text);
        if (gMissing >= kMostWrong) StopGuarding("no push-back followed 3 guards");
    } else if (w.seen && now - w.at > 6) {
        w.active = false;
    }
}

// ---------- the result of a hit ----------
void CompareAngle(const Hit& h) {
    if (!h.angleKnown || !h.gameAngleNew || !std::isfinite(h.gameAngle) || Skipped(h)) return;
    if (std::fabs(std::remainder(h.angle - h.gameAngle, 360)) <= kSameAngle) {
        ++gAngleSame;
        return;
    }
    ++gAngleOff;
    Say("ANGLE of hit #%d: %s worked out, %s in the game (direction type %d). From now on a guard that the game refuses for its angle does not "
        "count as a failure", h.no, Num(h.angle).s, Num(h.gameAngle).s, h.directionType);
}

// The bit was set for this hit. Did the game guard as expected?
void AfterGuard(Hit& h) {
    h.outcome = ResultOf(h, h.push);
    const int kind = static_cast<int>(h.kind);
    ++gCounts.guards[kind];
    Text<200> verdict;
    bool wrong = false;
    switch (h.outcome) {
        case Outcome::Guarded:
            ++gCounts.pushes[h.push];
            wrong = h.push != h.level;
            verdict.Add("GUARDED, push %d", h.push);
            if (wrong) verdict.Add(", expected %d", h.level);
            if (gWait.active && !gWait.seen) EndWait("guard #%d came before the push-back", h.no);
            gWait = {};
            gWait.active = true;
            gWait.no = h.no;
            gWait.frame = h.frame;
            gWait.kind = kind;
            gWait.at = h.at;
            std::memcpy(gWait.from, Short(h).s, sizeof gWait.from);
            break;
        case Outcome::GuardedNoPush:
            ++gCounts.pushes[3];
            verdict.Add("GUARDED, no push-back asked for");
            break;
        case Outcome::Unclear:
            verdict.Add("not clear: %s", h.code ? "the code of a guard was there before this hit" :
                                                  "the game asks for no push-back now, and the stamina did not fall");
            break;
        case Outcome::Died: verdict.Add("the hunter died of this hit (guarded or not cannot be told)"); break;
        case Outcome::Ignored:
            ++gCounts.ignored;
            verdict.Add("the game ignored the hit");
            break;
        case Outcome::Broke:
            wrong = true;
            verdict.Add("THE GUARD BROKE, no stamina");
            break;
        case Outcome::AngleRefused:
            ++gCounts.angleRefused;
            wrong = !gAngleOff && gAngleSame >= kTrustAfter;     // the mod's angle has been the game's own at several hits and never another one
            verdict.Add("NOT GUARDED, from outside the guard%s", wrong ? "" : " (does not count: the angle is not proven yet)");
            break;
        case Outcome::NotGuarded:
            wrong = true;
            verdict.Add("NOT GUARDED");
            break;
    }
    if (h.outcome != Outcome::Guarded && h.outcome != Outcome::GuardedNoPush && h.outcome != Outcome::Unclear)
        gCounts.lost += std::max(0.0f, h.health - h.healthAfter);
    if (wrong) {
        ++gWrong;
        ++gCounts.wrong;
        verdict.Add(" = NOT AS EXPECTED, %d of %d", gWrong, kMostWrong);
    }
    SayHit("AUTO", h, verdict.s);
    if (gWrong >= kMostWrong) StopGuarding("3 guards did not turn out as expected");
}

// The player guarded by himself: the same calculation against what the game really did. Only for the log.
void AfterRealGuard(Hit& h) {
    if (!LogOn()) return;
    h.outcome = ResultOf(h, h.push);
    Text<250> verdict;
    verdict.Add("%s", kOutcomeNames[static_cast<int>(h.outcome)]);
    const bool asked = !(h.guard & kForbidden) && !OneOf(h.shellKind, {0x21, 0x22, 0x65}) && !Skipped(h);
    if (!asked || h.guard & kSpecialGuard || h.unread || !WeaponOfKind(h.weapon) || h.outcome == Outcome::Unclear || h.outcome == Outcome::Died ||
        h.outcome == Outcome::Ignored) {
        verdict.Add(", not compared");
    } else {
        const char* const no = OneOf(h.knockback, {4, 25, 26}) ? "this kind is not guarded" :
                               (h.guardType == 0 || h.guardType == 4) && !h.angleKnown ? "the angle is not known" : Refused(h, 0);
        const bool guarded = h.outcome == Outcome::Guarded || h.outcome == Outcome::GuardedNoPush;
        const bool right = guarded ? !no && (h.push < 0 || h.push == h.level) : no != nullptr;
        ++(right ? gCounts.realRight : gCounts.realWrong);
        if (h.push >= 0) verdict.Add(", push %d", h.push);
        if (no) verdict.Add("; expected no guard, %s", no);
        else verdict.Add("; expected push %d", h.level);
        verdict.Add(" = %s", right ? "right" : "WRONG");
    }
    SayHit("REAL GUARD", h, verdict.s);
}

void AfterLeft(const Hit& h) {
    if (WeaponOfKind(h.weapon) && h.ownerFlags & kIsMonster) gCounts.lost += std::max(0.0f, h.health - h.healthAfter);
    ++gCounts.left[static_cast<int>(h.kind)];
    if (!LogOn()) return;
    CountReason(h.why);
    char because[120];
    std::snprintf(because, sizeof because, "because: %s", h.why);
    SayHit("LEFT", h, because);
}

void After(Hit& h) {
    const double start = Seconds();
    ReadAfter(h);
    CompareAngle(h);
    if (!h.why[0]) {
        AfterGuard(h);
    } else {
        if (h.code && h.code != h.codeBefore && gWait.active && !gWait.seen) EndWait("hit #%d came before the push-back", h.no);
        if (h.guard & kGuarding) AfterRealGuard(h);
        else AfterLeft(h);
    }
    const double ms = h.cost + (Seconds() - start) * 1000;
    gCounts.msSum += ms;
    ++gCounts.timed;
    gCounts.msMost = std::max(gCounts.msMost, ms);
}

// ---------- the hook. The game's function is called exactly once, and the bit is always taken back ----------
using HitFn = u64 (*)(u64 player, u64 hit);
HitFn gGameHit;

// The facts of a hit on the own hunter and the decision (h.why). False for everything else.
bool Before(Hit& h, u64 player, u64 hit) {
    if (!player || !hit || player != gHunter.load(std::memory_order_acquire) || !gReady.load(std::memory_order_acquire) ||
        !gEnabled.load(std::memory_order_relaxed) || !gInQuest.load(std::memory_order_relaxed) ||
        !(Seconds() - gLastTick.load(std::memory_order_relaxed) < 1.0))
        return false;
    if (GetCurrentThreadId() != gGameThread.load(std::memory_order_relaxed)) {
        StopGuarding("a hit came on another thread than the game's updates");
        return false;
    }
    if (gStopWhy.load(std::memory_order_relaxed) && !LogOn()) return false;
    h.no = ++gHits;
    h.frame = gFrame;
    h.at = Seconds();
    ReadHit(h, player, hit);
    const char* after;
    const char* why = WhyNot(h, after);
    if (!why && gStopWhy.load(std::memory_order_relaxed)) why = "stopped";
    if (why) std::snprintf(h.why, sizeof h.why, "%s%s", why, after);
    h.cost = (Seconds() - h.at) * 1000;
    return true;
}

// The word of the hunter with the guard bit. The game changes other bits of it, so it is only changed with single atomic instructions.
u32& GuardWord(u64 player) { return *reinterpret_cast<u32*>(player + kGuardWord); }

u64 OnHit(u64 player, u64 hit) {
    Hit h{};
    const bool looked = Before(h, player, hit);
    bool lent = false;
    if (looked && !h.why[0]) {                       // the word was read just now, so it is there
        lent = !(__atomic_fetch_or(&GuardWord(player), kGuardBit, __ATOMIC_SEQ_CST) & kGuardBit);
        if (!lent) std::snprintf(h.why, sizeof h.why, "already guarding");
    }
    const u64 result = gGameHit(player, hit);
    if (lent && !(__atomic_fetch_and(&GuardWord(player), ~kGuardBit, __ATOMIC_SEQ_CST) & kGuardBit))
        StopGuarding("the guard bit was changed during a hit");
    if (looked) After(h);
    return result;
}

// ---------- quest and place ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The
// field starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on
// an expedition.
constexpr double kAfterQuest = 10.0, kReportEvery = 300.0;
QuestWatch gQuestWatch;
bool gFirstLook = true, gInField, gWasEnabled = true;
int gQuestId = -1, gStage = -1, gHitsReported;
double gFieldFrom, gNextLook, gNextSecond, gNextReport;

bool IsField(int stage) { return stage >= 101 && stage <= 109; }             // the open regions, 109 = the Guiding Lands

void Summary(const char* why, bool clear = true) {
    if (!LogOn()) return;
    const Counts& c = gCounts;
    Text<kLineSize> t;
    t.Add("SUMMARY %s, quest %d | guards %d (push small %d, middle %d, large %d, none %d)", why, gQuestId, c.Guards(), c.pushes[0], c.pushes[1],
          c.pushes[2], c.pushes[3]);
    t.Add(" | by action, bit set / push-back seen / push-back missing / left alone:");
    for (int k = 0; k < kKinds; ++k) t.Add(" %s %d/%d/%d/%d", kKindNames[k], c.guards[k], c.pushBacks[k], c.noPushBacks[k], c.left[k]);
    t.Add(" | not as expected %d, refused for the angle %d, ignored by the game %d; health lost in hits by monsters that were not guarded %s",
          c.wrong, c.angleRefused, c.ignored, Num(c.lost, 1).s);
    t.Add(" | guards of the player: calculation right %d, wrong %d | since the start of the game: angle as in the game %d, other %d; ",
          c.realRight, c.realWrong, gAngleSame, gAngleOff);
    t.Add("not as expected %d, push-back missing %d", gWrong, gMissing);
    if (const char* const stop = gStopWhy.load()) t.Add(", STOPPED: %s", stop);
    t.Add(" | hits not written %d, cost %.3f ms per hit, at most %.2f ms | counts:%s", c.notWritten + gLinesLost, c.timed ? c.msSum / c.timed : 0,
          c.msMost, gReasonCount ? "" : " none");
    for (int i = 0; i < gReasonCount; ++i) t.Add(" [left alone: %s]=%d", gReasons[i].name, gReasons[i].count);
    if (clear) gReasonCount = 0;
    Say("%s", t.s);
}

void Begin(int quest, bool field) {
    gQuestId = quest;
    gInField = field;
    gReasonCount = 0;
    gCounts = {};
    gLinesLost = 0;
    gNextReport = Seconds() + kReportEvery;
    if (field) Say("QUEST -1 start (in the field without a quest, stage %d)", gStage);
    else Say("QUEST %d start", quest);
    gInQuest.store(true, std::memory_order_relaxed);
}

void End(const char* why) {
    if (!gInQuest.load(std::memory_order_relaxed)) return;
    gInQuest.store(false, std::memory_order_relaxed);
    gInField = false;
    gFieldFrom = Seconds() + kAfterQuest;
    Summary(why);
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
            End("quest a new quest started");
            Begin(gQuestWatch.id, false);
        } else if (!gInField) {         // in the field these can only be about a quest that was posted there, and the field goes on
            if (e == QuestEvent::Left) End("quest leave");
            if (e == QuestEvent::Returned) End("quest return");
            if (e == QuestEvent::Abandoned) End("quest abandon");
            if (e == QuestEvent::Cancelled) End("quest cancel");
        }
    }
}

void StepField(double now, bool hunter) {
    const int stage = Stage();
    if (stage != gStage) {
        char why[80];
        std::snprintf(why, sizeof why, "quest field left, stage %d -> %d", gStage, stage);
        if (gInField) End(why);
        gStage = stage;
        gFieldFrom = now;
    }
    if (!gInQuest.load(std::memory_order_relaxed) && hunter && IsField(stage) && now >= gFieldFrom && StageLoaded()) Begin(-1, true);
}

// ---------- every frame ----------
void Tick() {
    const double now = Seconds();
    gLastTick.store(now, std::memory_order_relaxed);
    gGameThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    StepQuest();
    const u64 hunter = MainPlayer();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        StepField(now, hunter != 0);
        const bool enabled = gSettings[kEnabled].On();
        if (enabled != gWasEnabled) {
            gWasEnabled = enabled;
            Say("the mod was turned %s", enabled ? "on" : "off");
            if (!enabled) gWait.active = false;      // nothing in the game is changed between two hits, so there is nothing to put back
        }
    }
    if (now >= gNextSecond) {
        gNextSecond = now + 1;
        if (gNextReport == 0) gNextReport = now + kReportEvery;
        if (now >= gNextReport) {
            gNextReport = now + kReportEvery;
            if (gHits != gHitsReported) Summary("so far", false);
            gHitsReported = gHits;
        }
    }
    ++gFrame;
    if (hunter != gHunter.load(std::memory_order_relaxed)) {
        gHunter.store(hunter, std::memory_order_release);
        gWait.active = false;
        Say("the own hunter is %s", hunter ? "there" : "gone");
    }
    if (gWait.active) FollowGuard(hunter, now);
    WriteLines();
}

// ---------- start and stop ----------
bool IsExpected(const CodePlace& place) {
    const auto digit = [](char c) { return c >= 'A' ? c - 'A' + 10 : c - '0'; };
    u64 at = Exe() + place.rva;
    for (const char* p = place.bytes;; p += 3, ++at) {
        u8 now;
        if (!Read(at, now) || (*p != '?' && now != digit(p[0]) * 16 + digit(p[1]))) return false;
        if (!p[2]) return true;
    }
}

const char* StartWorking() {
    static char why[120];
    for (const CodePlace& place : kProofs)
        if (!IsExpected(place)) {
            std::snprintf(why, sizeof why, "the game's code is not as expected (%s)", place.name);
            return why;
        }
    const u64 at = Exe() + kHitFunction, behindCall = at + kHitCall + 5;
    if (!IsExpected(kHitRest) || behindCall + static_cast<u64>(static_cast<std::int64_t>(Get<i32>(at + kHitCall + 1))) != Exe() + kHitInner)
        return "the function of a hit is not as expected";
    if (Get<u64>(Exe() + kHitSlot) != at) return "another mod has replaced the function of a hit in the hunter's table";
    gNoPushKnown = std::all_of(std::begin(kNoPushCode), std::end(kNoPushCode), IsExpected);
    // The way back into the game's function leads behind these bytes, whoever was there first: both then run. (The C# version refuses every
    // jump but its loader's own; here the other mods of this author leave the same kind of jump as anybody else.)
    HookRequest hook{{at, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x89, 0x58, 0x76, 0x00, 0x00, 0x48, 0x85, 0xC9, 0x74, 0x05}, kHitCut},
                     reinterpret_cast<void*>(&OnHit), reinterpret_cast<void**>(&gGameHit), kHitRest.name, HookState::Busy};
    return InstallHooks(&hook, 1) ? nullptr : "the function of a hit could not be hooked";
}

bool Start() {
    gOffReason = StartWorking();
    if (gOffReason) {
        StopWorking(gOffReason);
        return false;
    }
    gReady.store(true, std::memory_order_release);
    return true;
}

// The SharpPluginLoader version is here. Nothing in the game is changed between two hits, so there is nothing to put back.
void Stop() {
    gReady.store(false, std::memory_order_release);  // the hook then only passes the calls on
    gWait.active = false;
    Summary("the end");
    WriteLines();
}

void Changed() { gEnabled.store(gSettings[kEnabled].On(), std::memory_order_relaxed); }

// The line in the menu. The page itself says it when the mod is switched off.
void ShowState(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    const int guards = gCounts.Guards();
    const char* const stop = gStopWhy.load();
    if (gOffReason) std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", gOffReason);
    else if (!gSettings[kEnabled].On()) to[0] = 0;
    else if (!gInQuest.load(std::memory_order_relaxed))
        std::snprintf(to, n, "%s", ja ? "クエスト、探索、導きの地で働きます。" : "Works in quests, on expeditions and in the Guiding Lands.");
    else if (stop) std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Stopped until the game is restarted: ", stop);
    else if (ja) std::snprintf(to, n, "このクエストで %d 回ガードしました。", guards);
    else std::snprintf(to, n, "Guarded %d times in this quest.", guards);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Your hunter guards by itself when a monster's attack hits, with weapons that can guard.",
    .aboutJa = "モンスターの攻撃が当たる瞬間に、自動でガードします。ガードできる武器で働きます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
