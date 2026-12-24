// Quick Guard with Any Guard Weapon (QuickGuard), the version for Stracker's Loader.
//
// Pressing guard in the middle of an attack cuts the attack and starts a guard at once, like the quick guard of the Sword & Shield, with the
// Great Sword, Sword & Shield, Lance, Gunlance and Charge Blade (sword mode). Letting go of guard goes straight back to the idle stance.
//
// How: once per frame the mod reads what the own hunter does and the game's own guard input, so there is no button to set. At the right moment
// it asks the game to start its own guard action (or the idle stance) with the game's own function (exe+0x269CE0). The game keeps one request
// and starts it with the hunter's next update; a later one in the same frame, for example a hit, replaces it. Nothing is hooked and no value of
// the game is changed, so there is nothing to put back.
//
// The actions that can be cut are listed by the game's own names. Their numbers are looked up in the hunter's action list while the game runs.
//
// While SnsQuickGuard (Sword & Shield only, by the same author) is on, the Sword & Shield is left to it.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- the settings ----------
void ShowState(char* to, int size, bool ja);

#define WEAPON(name, english, japanese) {.section = "Weapons", .key = name, .value = 1, .en = english, .ja = japanese}
#define WAIT(name, normal, english, japanese) \
    {.section = "Wait", .key = name, .kind = Kind::Float, .flags = kAdvanced, .value = normal, .low = 0, .high = 0.3, .step = 0.01, \
     .en = english, .ja = japanese, .helpEn = "Time between the press and the guard, so that guard + attack still works as a combo.", \
     .helpJa = "ガードを押してから構えるまでの間です。ガードと攻撃を同時に押す技を出しやすくします。", .formatEn = "%.2f s", .formatJa = "%.2f 秒"}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = ShowState},

    {.section = "Weapons", .kind = Kind::Heading, .flags = kOpen, .en = "Weapons", .ja = "使う武器"},
    WEAPON("GreatSword", "Great Sword", "大剣"),
    WEAPON("SwordAndShield", "Sword & Shield", "片手剣"),
    WEAPON("Lance", "Lance", "ランス"),
    WEAPON("Gunlance", "Gunlance", "ガンランス"),
    WEAPON("ChargeBlade", "Charge Blade", "チャージアックス"),

    {.section = "GuardCutsShort", .kind = Kind::Heading, .flags = kOpen, .en = "Guard cuts short", .ja = "ガードで止める動き"},
    {.section = "GuardCutsShort", .key = "CutAttacks", .value = 1, .en = "Attacks", .ja = "攻撃",
     .helpEn = "Attacks, draw attacks and landing attacks.", .helpJa = "ふつうの攻撃と、武器を抜く攻撃、着地の攻撃です。"},
    {.section = "GuardCutsShort", .key = "CutCharging", .value = 1, .en = "Charging", .ja = "溜め",
     .helpEn = "Holding a charge. The charge is lost.", .helpJa = "溜めている間です。溜めはなくなります。"},
    {.section = "GuardCutsShort", .key = "CutEvades", .value = 1, .en = "Evades and hops", .ja = "回避とステップ",
     .helpEn = "Rolls, hops and landings.", .helpJa = "転がる回避、ステップ、着地です。"},
    {.section = "GuardCutsShort", .key = "CutGunlanceReloads", .value = 0, .en = "Gunlance reloads and wyrmstake", .ja = "ガンランスのリロードと竜杭砲",
     .helpEn = "When off, guard cannot cancel a reload or the wyrmstake.", .helpJa = "切ってあると、リロードや竜杭砲がガードで取り消されません。"},
    {.section = "GuardCutsShort", .key = "CutSlingerBurst", .value = 0, .en = "Slinger burst", .ja = "スリンガーの強化撃ち",
     .helpEn = "From 0.3 seconds after the burst began, so that the shot still comes out.",
     .helpJa = "弾が出てから止まるように、出し始めて 0.3 秒後から止められます。"},

    {.section = "Settings", .kind = Kind::Heading},      // a gap: this one belongs to neither of the two parts above
    {.section = "Settings", .key = "LowerAtOnce", .value = 1, .en = "Lower guard at once", .ja = "ガードをすぐ解く",
     .helpEn = "Letting go of guard skips the motion that lowers the shield, so you can move right away.",
     .helpJa = "ガードを離すと、盾を下ろす動きを飛ばして、すぐ動けます。"},

    WAIT("WaitLance", 0.08, "Wait, Lance", "待ち時間、ランス"),
    WAIT("WaitOthers", 0.05, "Wait, other weapons", "待ち時間、ほかの武器"),
};
enum {
    kEnabled, kStateLine,
    kWeaponHeading, kGreatSwordOn, kSwordAndShieldOn, kLanceOn, kGunlanceOn, kChargeBladeOn,
    kCutHeading, kCutAttacks, kCutCharging, kCutEvades, kCutReloads, kCutBurst,
    kGap, kLowerAtOnce,
    kWaitLance, kWaitOthers, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

// ---------- which actions can be cut ----------
// Left out on purpose (the game decides there, as without the mod):
//   everything in the air, on ledges, walls and slopes, on a monster, with the clutch claw, while aiming the slinger, while sheathing, and
//   being hit or pushed back; drawing the weapon straight into a guard (SP_ON, WALK_SP_ON);
//   Lance: the counter stance, the power guard, the rush and the guard dashes; Gunlance: wyvern's fire;
//   Charge Blade: charging the phials or the shield (guard is part of their input), and the whole axe mode.
enum Group : u8 { None = 0, Attack = 1, Charge = 2, Evade = 4, Reload = 8, Burst = 16 };
constexpr int kSwordAndShield = 1, kLance = 6, kChargeBlade = 9;             // the game's weapon numbers

struct Weapon {
    int number, setting;
    const char *key, *en, *ja;
    const char *start, *hold, *walk, *end;       // of the guard; walk "" = none
    const char *attack, *charge, *evade, *reload, *burst;
    const char* pushBack;                        // blocked hits: a guard let go here ends after them
    // attacks in which guard + triangle or guard + circle is a move of its own that a guard started first would take away
    const char* comboTriangle;
    bool comboCircle;                            // in all attacks and charges
    const char* guardMoves;                      // attacks of the lists that are begun with guard + attack
};

#define COMMON_ATTACK "WP_ON WALK_ON ATTACK_RECOIL "
#define COMMON_EVADE \
    "DODGE DODGE_STRAIGHT DODGE_L DODGE_R DODGE_B LAND_LOW LAND_HIGH LAND_LOW_TO_RUN LAND_HIGH_TO_RUN ASKILL_UTSUSEMI_DODGE_WP_ON "
#define PUSHED_NORMAL "DAMAGE_GUARD_S DAMAGE_GUARD_M DAMAGE_GUARD_L "
#define PUSHED_SPECIAL "DAMAGE_SGUARD_S DAMAGE_SGUARD_M DAMAGE_SGUARD_L "

constexpr Weapon kWeapons[] = {
    {.number = 0, .setting = kGreatSwordOn, .key = "GreatSword", .en = "Great Sword", .ja = "大剣",
     .start = "GUARD", .hold = "GUARD_IDLE", .walk = "", .end = "GUARD_END",
     .attack = COMMON_ATTACK
         "LANDING_JUMP_ATTACK VSLASH SSLASH SSLASH_2 DODGE_SSLASH USLASH USLASH_2 STRIKE STRIKE_2 KICK STRONG_VSLASH STRONG_SSLASH "
         "ROTATION_SLASH SPIRIT_VSLASH SPIRIT_TACKLE SPIRIT_TACKLE_2 SPIRIT_SSLASH DODGE_TO_VSLASH LAND_AIR_CHARGE LAND_SLIDING_ATTACK "
         "LAND_SLIDING_ATTACK2 ASKILL_UTSUSEMI_ATTACK SPIRIT_VSLASH_FINISH_1_EX SPIRIT_VSLASH_FINISH_2_EX SPIRIT_VSLASH_FINISH_3_EX",
     .charge = "IDLE_TO_CHARGE CHARGE STRONG_CHARGE CHARGE_TURN STRONG_CHARGE_TURN SIDE_CHARGE SIDE_CHARGE_FROM_SPIRIT",
     .evade = COMMON_EVADE, .reload = "",
     .burst =
         "SLINGER_COMBO_VSLASH SLINGER_COMBO_SSLASH SLINGER_COMBO_SPIRIT_SSLASH SLINGER_COMBO_USLASH "
         "SLINGER_COMBO_VSLASH2 SLINGER_COMBO_SSLASH2 SLINGER_COMBO_USLASH2 "
         "SLINGER_COMBO_VSLASH_FRONT SLINGER_COMBO_SSLASH_FRONT SLINGER_COMBO_SPIRIT_SSLASH_FRONT SLINGER_COMBO_USLASH_FRONT "
         "SLINGER_COMBO_VSLASH2_FRONT SLINGER_COMBO_SSLASH2_FRONT SLINGER_COMBO_USLASH2_FRONT "
         "SLINGER_COMBO_VSLASH_LEFT SLINGER_COMBO_SSLASH_LEFT SLINGER_COMBO_SPIRIT_SSLASH_LEFT SLINGER_COMBO_USLASH_LEFT "
         "SLINGER_COMBO_VSLASH2_LEFT SLINGER_COMBO_SSLASH2_LEFT SLINGER_COMBO_USLASH2_LEFT "
         "SLINGER_COMBO_VSLASH_RIGHT SLINGER_COMBO_SSLASH_RIGHT SLINGER_COMBO_SPIRIT_SSLASH_RIGHT SLINGER_COMBO_USLASH_RIGHT "
         "SLINGER_COMBO_VSLASH2_RIGHT SLINGER_COMBO_SSLASH2_RIGHT SLINGER_COMBO_USLASH2_RIGHT",
     .pushBack = PUSHED_NORMAL PUSHED_SPECIAL,
     .comboTriangle = "SPIRIT_TACKLE SPIRIT_TACKLE_2",       // the side blow after a tackle; from a guard it would be the kick
     .comboCircle = false, .guardMoves = "STRIKE STRIKE_2 KICK"},

    {.number = kSwordAndShield, .setting = kSwordAndShieldOn, .key = "SwordAndShield", .en = "Sword & Shield", .ja = "片手剣",
     .start = "GUARD_START", .hold = "GUARD", .walk = "GUARD_WALK", .end = "GUARD_END",
     .attack = COMMON_ATTACK
         "LANDING_JUMP_ATTACK COMBO_ATTACK1 COMBO_ATTACK2 COMBO_ATTACK3 GUARD_SLASH UPPER_SLASH SLIDE_SLASH HIGH_UPPER_SLASH SPIN_SLASH "
         "TURN_SLASH TURN_SLASH2 SHIELD_ATTACK SHIELD_ATTACK2 SHIELD_ATTACK3 TACKLE CHARGE_SLASH WALL_CLIMB_SLASH_LAND "
         "EM_STEP_SHIELD_ATTACK_LAND SHORYUKEN_SLASH_END STRIKE DASH_JUMP_ATTACK_NEUTRAL RUSH0_SHIELD_BASH RUSH0_SHIELD_BASH_JUST "
         "RUSH3_SHIELD_UPPER RUSH3_SHIELD_UPPER_JUST RUSH5_CONST_STAB_LAND RUSH5_CONST_STAB_LAND_JUST",
     .charge = "BACKSTEP_TO_CHARGE",
     .evade = COMMON_EVADE "DODGE_TO_MOVE DODGE_TO_TURN WALK_TO_SLOW SLOW_WALK", .reload = "",
     .burst = "SLINGER_WP_ON_SHOT SLINGER_WP_ON_SHOT_RELOAD",
     .pushBack = PUSHED_NORMAL PUSHED_SPECIAL,
     .comboTriangle = "", .comboCircle = false, .guardMoves = "GUARD_SLASH UPPER_SLASH BACKSTEP_TO_CHARGE"},

    {.number = kLance, .setting = kLanceOn, .key = "Lance", .en = "Lance", .ja = "ランス",
     .start = "GUARD_START", .hold = "GUARD", .walk = "GUARD_WALK", .end = "GUARD_END",
     .attack = COMMON_ATTACK
         "LANDING_JUMP_ATTACK STAB1 STAB2 STAB3 STAB_COUNTER STAB_UP1 STAB_UP2 STAB_UP3 STAB_UP_COUNTER FULL_SWING1 FULL_SWING2 FULL_SWING3 "
         "CHARGE_START_STAB CHARGE_COUNTER_S_STAB CHARGE_COUNTER_S_STAB_UP CHARGE_COUNTER_M_STAB CHARGE_COUNTER_M_STAB_UP CHARGE_END_STAB "
         "RUSH_STOP SHIELD_BASH RUSH_TO_TURN_STAB RUSH_TO_TURN_STAB_END STINGER SSTINGER STEP_STINGER JUMP_STAB_LANDING_STAB "
         "JUMP_GUARD_LANDING JUMP_STAB_LANDING RUSH_HIT_WALL",
     .charge = "",
     .evade = COMMON_EVADE "DODGE_F2 DODGE_L2 DODGE_R2 DODGE_B2 DODGE_F3 DODGE_L3 DODGE_R3 DODGE_B3 DODGE_LONG", .reload = "", .burst = "",
     .pushBack = PUSHED_NORMAL,                              // the special ones belong to the power guard
     .comboTriangle = "", .comboCircle = false, .guardMoves = ""},

    {.number = 7, .setting = kGunlanceOn, .key = "Gunlance", .en = "Gunlance", .ja = "ガンランス",
     .start = "GUARD_START", .hold = "GUARD", .walk = "GUARD_WALK", .end = "GUARD_END",
     .attack = COMMON_ATTACK
         "LANDING_JUMP_ATTACK STAB1 STAB2 STAB3 UPPER1 UPPER2 STRIKE FULL_SWING DASH_STAB_UP SHOT SHOT_SKEW SHOT_UP FULL_BURST STEP_SHOT "
         "NO_AMMO PILE_NO_AMMO PILE_NO_AMMO_SKEW PILE_NO_AMMO_UP GUARD_STAB1 GUARD_STAB2 GUARD_STAB3 JUMP_SHOT_LANDING "
         "AIR_FULL_BURST_LANDING_AFTER_SHOT",
     .charge = "CHARGE_SHOT CHARGE_SHOT_SKEW CHARGE_SHOT_UP",
     .evade = COMMON_EVADE "DODGE_F2 DODGE_B2 DODGE_L2 DODGE_R2 DODGE_B_LONG1 DODGE_B_LONG2",
     .reload =
         "RELOAD RELOAD_SLINGER_PILE IDLE_QR LANDING_JUMP_ATTACK_QR STAB1_QR STAB2_QR STAB3_QR UPPER1_QR UPPER2_QR STRIKE_QR FULL_SWING_QR "
         "DASH_STAB_UP_QR SHOT_QR SHOT_SKEW_QR SHOT_UP_QR CHARGE_SHOT_QR CHARGE_SHOT_SKEW_QR CHARGE_SHOT_UP_QR FULL_BURST_QR STEP_SHOT_QR "
         "GUARD_STAB1_QR GUARD_STAB2_QR GUARD_STAB3_QR PILE_STAB PILE_STAB_SKEW PILE_STAB_UP PILE_BUNKER PILE_BUNKER_QR PILE_BUNKER_SKEW "
         "PILE_BUNKER_SKEW_QR PILE_BUNKER_UP PILE_BUNKER_UP_QR SLINGER_PILE_BUNKER SLINGER_PILE_BUNKER_SKEW SLINGER_PILE_BUNKER_UP",
     .burst = "",
     .pushBack = PUSHED_NORMAL PUSHED_SPECIAL "GUARD_STAB_AFTER",
     .comboTriangle = "", .comboCircle = true,               // quick reload; from a guard it would be the slow reload
     .guardMoves = "GUARD_STAB1 GUARD_STAB2 GUARD_STAB3"},

    {.number = kChargeBlade, .setting = kChargeBladeOn, .key = "ChargeBlade", .en = "Charge Blade", .ja = "チャージアックス",
     .start = "GUARD_START", .hold = "GUARD_IDLE", .walk = "GUARD_WALK", .end = "GUARD_END",
     .attack = COMMON_ATTACK
         "SWORD_DOWN_SLASH SWORD_UP_SLASH SWORD_UP_SLASH_FROM_SHIELD SWORD_SWEEP_SLASH SWORD_SWEEP_SLASH_FROM_AXE SWORD_CHARGE_FAIL_SLASH "
         "SWORD_CHARGE_SLASH SWORD_DASH_SLASH SWORD_MOVE_SLASH_FRONT SWORD_MOVE_SLASH_BACK SWORD_MOVE_SLASH_LEFT SWORD_MOVE_SLASH_RIGHT "
         "SWORD_BOTTLE_CHARGE_SLASH SHIELD_STAB BOTTLE_RELOAD_FAIL",
     .charge = "SWORD_CHARGE SWORD_BOTTLE_CHARGE",
     .evade = COMMON_EVADE "SWORD_DODGE_TO_MOVE SWORD_DODGE_TO_TURN", .reload = "",
     .burst = "SLINGER_COMBO_GUARD SLINGER_COMBO_GUARD_FRONT SLINGER_COMBO_GUARD_LEFT SLINGER_COMBO_GUARD_RIGHT",
     .pushBack = PUSHED_NORMAL PUSHED_SPECIAL,
     .comboTriangle = "", .comboCircle = false, .guardMoves = ""},
};

// ---------- the lists of one weapon as numbers of the hunter's own action list (action set 3) ----------
constexpr int kWeaponSet = 3;
constexpr int kFewest = 100, kMost = 1000;       // actions in the list of a weapon
constexpr int kNameRoom = 96;

struct Table {
    const Weapon* weapon = nullptr;              // null = there is no table now
    int count = 0;
    int start = -1, hold = -1, walk = -1, end = -1, idle = -1;
    struct Entry {
        char name[kNameRoom];                    // without the weapon in front; "" = not readable
        Group group;
        bool pushBack, comboTriangle, comboCircle, guardMove;
    } at[kMost] = {};

    const Entry* Of(int id) const { return id >= 0 && id < count ? &at[id] : nullptr; }
    const char* NameOf(int id) const { return Of(id) && at[id].name[0] ? at[id].name : "?"; }
    Group GroupOf(int id) const { return Of(id) ? at[id].group : None; }
    bool IsGuard(int id) const { return id == start || id == hold || id == end || (walk >= 0 && id == walk); }
    bool IsPushBack(int id) const { return Of(id) && at[id].pushBack; }
    bool IsGuardMove(int id) const { return Of(id) && at[id].guardMove; }
    int Find(const char* name, std::size_t length) const {                   // the first one with this name, -1 = none
        for (int i = 0; i < count; ++i) if (!std::strncmp(at[i].name, name, length) && !at[i].name[length]) return i;
        return -1;
    }
} gTable;

// Reads all names. "WP_06::GUARD_START" -> weapon 6; -1 when the names are not those of one weapon.
int ReadNames(const u64* actions, int count) {
    int weapon = -1, good = 0;
    gTable.count = count;
    for (int i = 0; i < count; ++i) {
        char full[kNameRoom + 1];
        u64 text;
        gTable.at[i] = {};
        if (!Plausible(actions[i]) || !Read(actions[i] + addr::Actions::kActionName, text) || !ReadText(text, full, sizeof full)) continue;
        const std::size_t length = std::strlen(full);
        if (length >= kNameRoom) continue;
        const auto digit = [&](int k) { return full[k] >= '0' && full[k] <= '9'; };
        if (length < 8 || std::memcmp(full, "WP_", 3) || full[5] != ':' || full[6] != ':' || !digit(3) || !digit(4)) return -1;
        const int number = (full[3] - '0') * 10 + full[4] - '0';
        if (weapon >= 0 && number != weapon) return -1;
        weapon = number;
        ++good;
        std::memcpy(gTable.at[i].name, full + 7, length - 6);
    }
    return good >= count * 9 / 10 ? weapon : -1;
}

struct Missing {                                 // names of the lists that this action list does not have, for the log
    char text[700] = "";
    void Add(const char* name, int length) {
        const std::size_t used = std::strlen(text);
        std::snprintf(text + used, sizeof text - used, " %.*s", length, name);
    }
};

template <class F> void Each(const char* list, Missing& missing, F use) {
    for (const char* p = list; *(p += std::strspn(p, " "));) {
        const std::size_t length = std::strcspn(p, " ");
        const int id = gTable.Find(p, length);
        if (id >= 0) use(gTable.at[id]);
        else missing.Add(p, static_cast<int>(length));
        p += length;
    }
}

// null when the table is complete, otherwise the action that the mod has to start or to recognise and that is not there
const char* BuildTable(const Weapon& w, Missing& missing) {
    const char* lacks = nullptr;
    const auto need = [&](const char* name) {
        const int id = gTable.Find(name, std::strlen(name));
        if (id < 0) lacks = name;
        return id;
    };
    gTable.idle = need("IDLE");
    gTable.start = need(w.start);
    gTable.hold = need(w.hold);
    gTable.end = need(w.end);
    gTable.walk = *w.walk ? need(w.walk) : -1;
    if (lacks) return lacks;

    const struct { const char* list; Group group; } groups[] = {
        {w.attack, Attack}, {w.charge, Charge}, {w.evade, Evade}, {w.reload, Reload}, {w.burst, Burst}};
    for (const auto& g : groups) Each(g.list, missing, [&](Table::Entry& e) { e.group = g.group; });
    Each(w.pushBack, missing, [](Table::Entry& e) { e.pushBack = true; });
    Each(w.comboTriangle, missing, [](Table::Entry& e) { e.comboTriangle = true; });
    Each(w.guardMoves, missing, [](Table::Entry& e) { e.guardMove = true; });
    for (int i = 0; i < gTable.count; ++i) {
        Table::Entry& e = gTable.at[i];
        e.comboCircle = w.comboCircle && (e.group == Attack || e.group == Charge);
        if (i == gTable.idle || gTable.IsGuard(i) || e.pushBack) e.group = None;     // never cut what the mod itself starts or waits for
    }
    gTable.weapon = &w;
    return nullptr;
}

// ---------- what the hunter does in this frame ----------
struct Snapshot {
    double time = 0;                             // seconds
    Action now, next;                            // the running action, and the one already queued behind it (-1 = none)
    bool guard = false, triangle = false, circle = false, dodge = false, aim = false;        // the game's own inputs
    // The game has a guard + attack press for a move that this action leads to: only just seen (armed), or stored. The same for a dodge.
    bool moveArmed = false, moveStored = false, dodgeStored = false;
    bool guarding = false;                       // the running motion already guards
    bool drawn = false;                          // the weapon is in the hand

    bool NextEmpty() const { return next.set < 0 || next.id < 0; }
    bool Runs(int id) const { return now.set == kWeaponSet && now.id == id; }
    bool Next(int id) const { return next.set == kWeaponSet && next.id == id; }
};
struct Options {
    int cut;                                     // the groups that may be cut
    double wait;                                 // seconds after the press
    bool lower;                                  // lower the guard at once
};

// ---------- what happened, for the log and for the check that the requests have an effect ----------
enum What {
    Pressed, PressIgnored, Delayed, CarriedOver, GuardStarted, DroppedLetGo, DroppedOtherAction, DroppedNoEffect,
    LowerBegan, LowerDone, LowerDroppedHeld, LowerDroppedOtherAction, LowerDroppedQueued, LowerDroppedNoEffect, LowerDroppedTooLong, kWhats
};
constexpr const char* kWhatNames[] = {
    "guard pressed", "guard pressed, this action is not cut", "guard waits", "still wanted in the next action", "GUARD",
    "given up, guard was let go", "given up, another action began", "given up, the game did not start the guard",
    "guard let go", "back in the idle stance", "not lowered, guard is down again", "not lowered, another action began",
    "not lowered, another action is queued", "not lowered, the game did not start the idle stance", "not lowered, it took too long"};
static_assert(std::size(kWhatNames) == kWhats);

enum class Reason { No, ShortWait, OwnCombo, DodgeStored, AttackHeld, AimHeld, AlreadyGuarding, NotDrawn, BurstShot, ActionQueued };
constexpr const char* kReasonNames[] = {
    "", "short wait", "guard + attack belongs to the game", "a dodge is stored", "attack is held", "aim is held", "already guarding",
    "weapon not drawn", "the slinger shot is not out yet", "another action is queued"};
static_assert(std::size(kReasonNames) == static_cast<std::size_t>(Reason::ActionQueued) + 1);

void Tell(What what, const Snapshot& s, double since, int requests, Reason why = Reason::No);

// ---------- the decisions ----------
// Quick guard: pressing guard during an action of the lists leaves a request. It is sent once the short wait is over and as soon as nothing
// speaks against it. It ends when the guard has started, when another action starts, or when guard is let go (a short tap still counts once).
// An attack or a charge that the player had asked for before pressing guard does not end it while guard stays down.
// Guard + attack moves: a press that the game has stored for one of them is left to the game, which carries it out at its own time.
// Lowering at once: when guard is let go, the motion that lowers the shield is replaced by the idle stance. A guard that has only just been
// raised, and a blocked hit, are first played to their end as in the game.
enum class Ask { Nothing, Guard, Idle };

class Decisions {
public:
    // forget everything: another hunter, another weapon, switched off
    void Reset() { primed_ = wanted_ = lowering_ = playingOut_ = false; }

    Ask Step(const Snapshot& s, const Options& o) {
        if (!primed_) {                          // a button that is already down when this begins is not a press
            primed_ = true;
            guardWas_ = s.guard;
            triangleWas_ = s.triangle;
            circleWas_ = s.circle;
            dodgeWas_ = s.dodge;
            action_ = s.now;
            actionAt_ = s.time;
            comboAt_ = -1e300;
            return Ask::Nothing;
        }
        const bool pressed = s.guard && !guardWas_, letGo = !s.guard && guardWas_;
        const bool triangle = s.triangle && !triangleWas_, circle = s.circle && !circleWas_, dodge = s.dodge && !dodgeWas_;
        guardWas_ = s.guard;
        triangleWas_ = s.triangle;
        circleWas_ = s.circle;
        dodgeWas_ = s.dodge;
        if (s.now.set != action_.set || s.now.id != action_.id) {
            action_ = s.now;
            actionAt_ = s.time;
        }
        const Table::Entry* const e = s.now.set == kWeaponSet ? gTable.Of(s.now.id) : nullptr;
        const bool ownCombo = e && ((triangle && e->comboTriangle) || (circle && e->comboCircle));
        if (ownCombo) comboAt_ = s.time;

        const Ask ask = StepGuard(s, o, pressed, ownCombo, triangle || circle, dodge), lower = StepLower(s, o, letGo);
        return ask != Ask::Nothing ? ask : lower;
    }

private:
    static constexpr int kMaxRequests = 5;       // the game can put its own action over a request in the same frame
    static constexpr double kTapGrace = 0.10;    // a tap lives this much longer than the wait
    static constexpr double kComboHold = 0.25;   // guard + attack that the game did not store: a guard only when guard stays held this long
    static constexpr double kMaxStored = 1.0;    // longest time to leave a stored press to the game: it may have no use for it after all
    static constexpr double kBurstAge = 0.30;    // a slinger burst is not cut before the shot is out
    static constexpr double kMaxPlayOut = 3.0;   // longest time to wait for the end of a raised guard or a blocked hit
    static constexpr double kTiny = 0.002;

    static bool CanCut(const Snapshot& s, const Options& o) { return s.now.set == kWeaponSet && (gTable.GroupOf(s.now.id) & o.cut) != 0; }

    Ask Drop(What what, const Snapshot& s) {
        wanted_ = false;
        Tell(what, s, pressAt_, requests_);
        return Ask::Nothing;
    }

    Ask StepGuard(const Snapshot& s, const Options& o, bool pressed, bool ownCombo, bool attack, bool dodged) {
        const Group group = gTable.GroupOf(s.now.id);
        if (pressed) {
            wanted_ = CanCut(s, o);
            pressAt_ = s.time;
            from_ = s.now.id;
            requests_ = 0;
            reason_ = Reason::No;
            pressedAfter_ = false;
            storedAt_ = -1;
            combo_ = s.time - comboAt_ <= o.wait + kTiny;
            Tell(wanted_ ? Pressed : PressIgnored, s, pressAt_, 0);
        } else if (dodged || (attack && s.time - pressAt_ > o.wait + kTiny)) pressedAfter_ = true;
        if (!wanted_) return Ask::Nothing;

        const double age = s.time - pressAt_;
        if (s.Runs(gTable.start)) {
            Drop(GuardStarted, s);
            if (!s.guard && o.lower) BeginLower(s);          // it was a tap
            return Ask::Nothing;
        }
        if (!s.Runs(from_)) {
            // the next attack or charge had been asked for before guard: guard is still down, so it is still wanted
            const bool carry = s.guard && !combo_ && !pressedAfter_ && CanCut(s, o) && (group == Attack || group == Charge) &&
                               !gTable.IsGuardMove(s.now.id);
            if (!carry) return Drop(DroppedOtherAction, s);
            Tell(CarriedOver, s, pressAt_, requests_);
            from_ = s.now.id;
            requests_ = 0;
            storedAt_ = -1;
            reason_ = Reason::No;
        }
        if (s.Next(gTable.start)) return Ask::Nothing;       // queued: it starts with the hunter's next update

        // A press that the game has stored would be lost if the guard began first. A press that it has only just seen counts for a short time
        // only: it stays like that when guard is let go too early. A stored dodge is left to the game only when evades are not to be cut;
        // otherwise the guard, pressed later, wins.
        const bool move = s.moveStored || (s.moveArmed && age < kComboHold - kTiny), dodge = s.dodgeStored && !(o.cut & Evade);
        if (!move && !dodge) storedAt_ = -1;
        else if (storedAt_ < 0) storedAt_ = s.time;
        const bool leave = storedAt_ >= 0 && s.time - storedAt_ < kMaxStored - kTiny;

        if (move || (ownCombo && age <= o.wait + kTiny)) combo_ = true;
        if (!s.guard && (combo_ || age > o.wait + kTapGrace)) return Drop(DroppedLetGo, s);

        const Reason why =
            age < o.wait - kTiny ? Reason::ShortWait :
            (leave && move) || (combo_ && age < kComboHold - kTiny) ? Reason::OwnCombo :
            leave ? Reason::DodgeStored :
            (s.triangle || s.circle) && group != Charge ? Reason::AttackHeld :
            s.aim ? Reason::AimHeld :
            s.guarding ? Reason::AlreadyGuarding :
            !s.drawn ? Reason::NotDrawn :
            group == Burst && s.time - actionAt_ < kBurstAge - kTiny ? Reason::BurstShot :
            !s.NextEmpty() ? Reason::ActionQueued : Reason::No;
        if (why != Reason::No) {
            if (why != reason_ && why != Reason::ShortWait) Tell(Delayed, s, pressAt_, requests_, why);
            reason_ = why;
            return Ask::Nothing;
        }
        if (requests_ >= kMaxRequests) return Drop(DroppedNoEffect, s);
        ++requests_;
        return Ask::Guard;
    }

    void BeginLower(const Snapshot& s) {
        lowering_ = true;
        playingOut_ = false;
        lowerRequests_ = 0;
        letGoAt_ = s.time;
        Tell(LowerBegan, s, letGoAt_, 0);
    }

    Ask EndLower(What what, const Snapshot& s) {
        lowering_ = false;
        Tell(what, s, letGoAt_, lowerRequests_);
        return Ask::Nothing;
    }

    Ask StepLower(const Snapshot& s, const Options& o, bool letGo) {
        if (!o.lower) {
            lowering_ = false;
            return Ask::Nothing;
        }
        const bool pushedBack = gTable.IsPushBack(s.now.id), ours = s.now.set == kWeaponSet && (gTable.IsGuard(s.now.id) || pushedBack);
        if (letGo && ours && !lowering_) BeginLower(s);
        if (!lowering_) return Ask::Nothing;
        if (s.guard) return EndLower(LowerDroppedHeld, s);
        if (s.Runs(gTable.idle)) return EndLower(LowerDone, s);
        if (!ours) return EndLower(LowerDroppedOtherAction, s);

        if (s.now.id == gTable.start || pushedBack) {
            if (!playingOut_ || playOutId_ != s.now.id) {
                playingOut_ = true;
                playOutId_ = s.now.id;
                playOutAt_ = s.time;
            }
            lowerRequests_ = 0;
            return s.time - playOutAt_ > kMaxPlayOut ? EndLower(LowerDroppedTooLong, s) : Ask::Nothing;
        }
        playingOut_ = false;
        if (!s.NextEmpty()) {
            if (s.Next(gTable.idle)) return Ask::Nothing;    // queued already
            if (!s.Next(gTable.end)) return EndLower(LowerDroppedQueued, s);
        }
        if (lowerRequests_ >= kMaxRequests) return EndLower(LowerDroppedNoEffect, s);
        ++lowerRequests_;
        return Ask::Idle;
    }

    bool primed_ = false, guardWas_ = false, triangleWas_ = false, circleWas_ = false, dodgeWas_ = false;
    Action action_;
    double actionAt_ = 0, comboAt_ = 0;

    // the request for a guard
    bool wanted_ = false, combo_ = false;
    bool pressedAfter_ = false;                  // a dodge was pressed after guard, or an attack after the short wait
    double storedAt_ = -1;                       // since when the game has a press that the guard leaves to it, -1 = none
    int from_ = 0, requests_ = 0;
    double pressAt_ = 0;
    Reason reason_ = Reason::No;

    // lowering
    bool lowering_ = false, playingOut_ = false;
    int lowerRequests_ = 0, playOutId_ = 0;
    double letGoAt_ = 0, playOutAt_ = 0;
} gDecisions;

// ---------- reading the game ----------
constexpr int kWeaponActions = addr::Hunter::kActions + addr::Actions::kLists + kWeaponSet * addr::Actions::kListSize;
constexpr int kStateBits = 0x894C;               // of the hunter
constexpr u32 kGuardBits = 0x18;                 // the running motion guards: normal, special (guard point, power guard)
constexpr int kAxeMode = 0x20E2;                 // of a Charge Blade

// The object that turns the pad into the game's commands. A button is one after the player's own key settings: down now, inside the short
// wait the game gives buttons that are also part of combinations, and accepted.
constexpr int kCommands = 0x14F8, kCommandPart = 0x10, kOwner = 0x30, kButtons = 0x48, kButtonSize = 0x28;
constexpr int kButtonDown = 8, kButtonWaiting = 0x20, kButtonHeld = 0x22;
constexpr int kDodgeButton = 2, kAimButton = 3, kTriangleButton = 6, kCircleButton = 7, kGuardButton = 8;
// Commands made from the buttons, one bit each. A press that comes before the running motion allows it is armed, then stored, and carried out
// as soon as the motion allows it; it is lost when another motion begins first. Asked: the commands that the running action looks for (the last
// update and the one before). A stored press that no one asks for leads to nothing.
constexpr int kStored = 0x7C0, kArmed = 0x800, kAsked = 0x8A0, kAskedBefore = 0x8C0, kCommandWords = 5;
constexpr int kDodgeFirst = 0x11, kDodgeLast = 0x18;             // dodge, with and without a direction, and with guard
constexpr int kGuardMoveFirst = 0x35, kGuardMoveLast = 0x49;     // guard + triangle, guard + circle, guard + both, each with directions
constexpr int kStickUsed = 0x958;                                // is a direction held?

struct Commands {
    u8 buttons[kButtons + (kGuardButton + 1) * kButtonSize], store[kAskedBefore + kCommandWords * 4 - kStored];

    bool Down(int button) const { return buttons[kButtons + button * kButtonSize + kButtonDown] != 0; }
    bool Any(int button) const {
        const u8* const b = buttons + kButtons + button * kButtonSize;
        return b[kButtonDown] || b[kButtonWaiting] || b[kButtonHeld];
    }
    bool Bit(int words, int command) const { return store[words - kStored + (command >> 3)] >> (command & 7) & 1; }
    // is one of these commands set in the words at this place, and does the running action look for it?
    bool Kept(int words, int first, int last) const {
        for (int c = first; c <= last; ++c) if (Bit(words, c) && (Bit(kAsked, c) || Bit(kAskedBefore, c))) return true;
        return false;
    }
};

// false when something cannot be read, or the object does not say that it belongs to this hunter: then its layout is not the expected one
bool ReadHunter(u64 hunter, bool lance, Snapshot& s) {
    const u64 commands = Ptr(hunter + kCommands);
    Commands c;
    u64 owner;
    u32 bits;
    u8 drawn, stick;
    if (!CurrentAction(hunter, s.now) || !Read(hunter + addr::Hunter::kActions + addr::Actions::kQueued, s.next)) return false;
    if (!commands || !Read(commands + kCommandPart, c.buttons)) return false;
    std::memcpy(&owner, c.buttons + kOwner, sizeof owner);
    if (owner != hunter || !Read(commands + kCommandPart + kStored, c.store)) return false;
    if (!Read(hunter + kStateBits, bits) || !Read(hunter + addr::Hunter::kDrawn, drawn)) return false;

    s.guard = c.Down(kGuardButton);
    s.triangle = c.Any(kTriangleButton);
    s.circle = c.Any(kCircleButton);
    s.dodge = c.Any(kDodgeButton);
    s.aim = c.Any(kAimButton);
    // The Lance looks for guard + triangle all the time, but it only has the guard dash, which needs a direction. Without one the press leads to
    // nothing, so the guard must not wait for it.
    const bool noDash = lance && Read(commands + kCommandPart + kStickUsed, stick) && !stick;
    const int first = noDash ? kGuardMoveFirst + 1 : kGuardMoveFirst;
    s.moveStored = c.Kept(kStored, first, kGuardMoveLast);
    s.moveArmed = c.Kept(kArmed, first, kGuardMoveLast);
    s.dodgeStored = c.Kept(kStored, kDodgeFirst, kDodgeLast);
    s.guarding = (bits & kGuardBits) != 0;
    s.drawn = drawn == 1;
    return true;
}
static_assert(sizeof(Action) == 8);              // two ints, as in the game

// ---------- the state, also shown in the menu ----------
enum class State { NotStarted, BadCode, Waiting, Disabled, OtherWeapon, WeaponOff, AxeMode, LeftToSns, UnknownActions, NoInput, Stopped, On };
constexpr const char* kStateNames[] = {
    "not started", "the game's code is not as expected", "waiting", "switched off", "a weapon without a guard to start", "weapon switched off",
    "axe mode", "left to SnsQuickGuard", "unknown actions", "no input", "stopped until the next quest", "on"};
static_assert(std::size(kStateNames) == static_cast<std::size_t>(State::On) + 1);

std::atomic<State> gState{State::NotStarted};
std::atomic<const Weapon*> gWeaponNow{nullptr};

const Weapon* FindWeapon(int number) {
    for (const Weapon& w : kWeapons) if (w.number == number) return &w;
    return nullptr;
}

void Warn(const char* text) {                    // not twice in a row
    static char last[256];
    if (!std::strcmp(last, text)) return;
    std::snprintf(last, sizeof last, "%s", text);
    Log("%s", text);
}

// ---------- the weapon's action list ----------
u64 gHunter, gList, gListNow[kMost];
int gListCount, gListKind = -1;                  // the weapon the list belongs to, also when it is not one of ours; -1 = not known yet
double gListAgainAt, gOtherModAt;
bool gSnsQuickGuardOn;
double gTime, gTimeWas;                          // gTime leaves out long frames (loading, a frozen window)
double gNoInputSince = -1;
int gNoEffect;                                   // requests in a row that the game never carried out

void ForgetList() {
    gTable.weapon = nullptr;
    gWeaponNow = nullptr;
    gListKind = -1;
    gList = 0;
    gListCount = 0;
    gListAgainAt = 0;
    gNoInputSince = -1;
    gNoEffect = 0;
    gDecisions.Reset();
}

// The list is compared as a whole every frame (one read), so the numbers of one weapon are never used with another.
void CheckActionList(u64 hunter) {
    static u64 read[kMost];
    struct { u64 entries; int count; } list = {};
    const bool ok = Read(hunter + kWeaponActions, list) && Plausible(list.entries) && list.count >= kFewest && list.count <= kMost &&
                    Read(list.entries, read, static_cast<std::size_t>(list.count) * sizeof *read);
    const auto same = [&] { return !std::memcmp(read, gListNow, static_cast<std::size_t>(list.count) * sizeof *read); };
    if (ok && gListKind >= 0 && list.entries == gList && list.count == gListCount && same()) return;
    if (gListKind >= 0) {
        ForgetList();
        if (gState == State::Stopped) gState = State::Waiting;
    }
    const double now = Seconds();
    if (!ok || now < gListAgainAt) return;
    gListAgainAt = now + 0.5;
    const int kind = ReadNames(read, list.count);
    if (kind < 0) return;                        // not complete yet: read again in half a second
    std::memcpy(gListNow, read, sizeof gListNow);
    gList = list.entries;
    gListCount = list.count;
    gListKind = kind;
    const Weapon* const weapon = FindWeapon(kind);
    gWeaponNow = weapon;
    if (!weapon) return;
    Missing missing;
    if (const char* lacks = BuildTable(*weapon, missing)) {
        char text[200];
        std::snprintf(text, sizeof text, "the weapon's actions are not as expected, so nothing is done: %s has no action %s", weapon->key, lacks);
        Warn(text);
        return;
    }
    Detail("%s: %d actions, guard start 3:%d, hold 3:%d, walk 3:%d, end 3:%d, idle 3:%d%s%s", weapon->key, list.count, gTable.start, gTable.hold,
           gTable.walk, gTable.end, gTable.idle, missing.text[0] ? "; not in this game:" : "", missing.text);
}

// What the hunter is doing, or the reason why the mod does nothing in this frame.
State Look(u64 hunter, Snapshot& s) {
    if (!hunter) {
        gWeaponNow = nullptr;
        return State::Waiting;
    }
    CheckActionList(hunter);
    if (Seconds() >= gOtherModAt) {
        gOtherModAt = Seconds() + 1;
        const bool on = ModSwitchedOn("SnsQuickGuard");
        if (on != gSnsQuickGuardOn)
            Detail(on ? "SnsQuickGuard is on: the Sword & Shield is left to it" : "SnsQuickGuard is off: the Sword & Shield belongs to this mod");
        gSnsQuickGuardOn = on;
    }
    if (!gSettings[kEnabled].On()) return State::Disabled;
    if (gListKind < 0) return State::Waiting;
    const Weapon* const weapon = FindWeapon(gListKind);
    if (!weapon) return State::OtherWeapon;
    if (!gTable.weapon) return State::UnknownActions;
    if (gState == State::Stopped) return State::Stopped;
    if (!gSettings[weapon->setting].On()) return State::WeaponOff;
    if (gListKind == kSwordAndShield && gSnsQuickGuardOn) return State::LeftToSns;
    // the weapon object and the action list change one after the other when the weapon is changed
    const u64 object = WeaponOf(hunter);
    if (WeaponType(object) != gListKind) return State::Waiting;
    u8 axe = 0;
    if (gListKind == kChargeBlade && !Read(object + kAxeMode, axe)) return State::Waiting;
    if (axe) return State::AxeMode;
    if (!ReadHunter(hunter, gListKind == kLance, s)) {
        if (gNoInputSince < 0) gNoInputSince = gTime;
        if (gTime - gNoInputSince < 3) return State::Waiting;
        Warn("the game's own guard input could not be read, so nothing is done");
        return State::NoInput;
    }
    gNoInputSince = -1;
    return State::On;
}

// ---------- the log ----------
struct Tally { int weapon, id, count, requests; double seconds, longest; char name[48]; };
Tally gGuards[64];                               // the guards out of each action
int gGuardKinds, gCounts[kWhats];
int gFromId = -1;                                // the action that the request is about
double gCheckAt = -1;                            // half a second after a guard began; -1 = no check wanted

void CountGuard(double seconds, int requests) {
    int i = 0;
    while (i < gGuardKinds && (gGuards[i].weapon != gListKind || gGuards[i].id != gFromId)) ++i;
    if (i == static_cast<int>(std::size(gGuards))) return;
    Tally& t = gGuards[i];
    if (i == gGuardKinds) {
        ++gGuardKinds;
        t = {};
        t.weapon = gListKind;
        t.id = gFromId;
        std::snprintf(t.name, sizeof t.name, "%s", gTable.NameOf(gFromId));
    }
    ++t.count;
    t.requests += requests;
    t.seconds += seconds;
    t.longest = std::max(t.longest, seconds);
}

struct ActionText {
    char text[kNameRoom + 32];
    explicit ActionText(Action a) {
        std::snprintf(text, sizeof text, "%d:%d%s%s", a.set, a.id, a.set == kWeaponSet ? " " : "", a.set == kWeaponSet ? gTable.NameOf(a.id) : "");
    }
};

void Tell(What what, const Snapshot& s, double since, int requests, Reason why) {
    if (what == GuardStarted || what == LowerDone) gNoEffect = 0;
    if (what == DroppedNoEffect || what == LowerDroppedNoEffect) ++gNoEffect;
    if (!gDetail.load(std::memory_order_relaxed)) return;

    if (what == PressIgnored && s.now.set != kWeaponSet) return;
    if (what == Pressed || what == CarriedOver) gFromId = s.now.id;
    ++gCounts[what];
    const double seconds = s.time - since;
    if (what == GuardStarted) {
        CountGuard(seconds, requests);
        gCheckAt = s.time + 0.5;
    }
    const Action about = what == GuardStarted ? Action{kWeaponSet, gFromId} : s.now;
    Detail("%s%s%s, %s%s, after %.0f ms, %d request(s) | down:%s%s%s%s%s%s", kWhatNames[what], why != Reason::No ? ": " : "",
           kReasonNames[static_cast<int>(why)], what == GuardStarted ? "out of " : "", ActionText(about).text, seconds * 1000, requests,
           s.guard ? " guard" : "", s.triangle ? " triangle" : "", s.circle ? " circle" : "", s.dodge ? " dodge" : "", s.aim ? " aim" : "",
           s.moveStored ? "; the game stored guard + attack" : s.moveArmed ? "; the game saw guard + attack" : "");
}

void CheckLater(const Snapshot& s) {
    if (gCheckAt < 0 || s.time < gCheckAt) return;
    gCheckAt = -1;
    Detail("  half a second after the guard began: %s, %s, the guard button is %s", ActionText(s.now).text, s.guarding ? "guarding" : "not guarding",
           s.guard ? "down" : "up");
}

void Summary(const char* why) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    Detail("SUMMARY since the game started (%s): %d guards out of other actions", why, gCounts[GuardStarted]);
    for (int i = 0; i < gGuardKinds; ++i) {
        const Tally& t = gGuards[i];
        Detail("  %4d x %s %s (3:%d): after %.0f ms on average, %.0f ms at most, %.1f requests", t.count, FindWeapon(t.weapon)->key, t.name, t.id,
               t.seconds / t.count * 1000, t.longest * 1000, static_cast<double>(t.requests) / t.count);
    }
    for (int i = 0; i < kWhats; ++i) if (gCounts[i] && i != GuardStarted) Detail("  %4d x %s", gCounts[i], kWhatNames[i]);
}

// ---------- every frame ----------
constexpr double kLongestFrame = 0.1;
constexpr int kNoEffectLimit = 5;                // so often without an effect means that something is not as expected

Options OptionsFor(int weapon) {
    const auto group = [](int setting, Group g) { return gSettings[setting].On() ? static_cast<int>(g) : 0; };
    return {.cut = group(kCutAttacks, Attack) | group(kCutCharging, Charge) | group(kCutEvades, Evade) | group(kCutReloads, Reload) |
                   group(kCutBurst, Burst),
            .wait = gSettings[weapon == kLance ? kWaitLance : kWaitOthers].F(), .lower = gSettings[kLowerAtOnce].On()};
}

void Play(u64 hunter) {
    if (hunter != gHunter) {
        gHunter = hunter;
        ForgetList();
    }
    Snapshot s;
    s.time = gTime;
    const State state = Look(hunter, s), before = gState.exchange(state);
    if (state != before) Detail("state: %s -> %s", kStateNames[static_cast<int>(before)], kStateNames[static_cast<int>(state)]);
    if (state != State::On) {
        gDecisions.Reset();
        gCheckAt = -1;
        return;
    }
    CheckLater(s);
    const Ask ask = gDecisions.Step(s, OptionsFor(gListKind));
    if (ask != Ask::Nothing && !StartAction(hunter, kWeaponSet, ask == Ask::Guard ? gTable.start : gTable.idle))
        Detail("the game refused the request for the %s", ask == Ask::Guard ? "guard" : "idle stance");
    if (gNoEffect < kNoEffectLimit) return;
    gDecisions.Reset();
    gState = State::Stopped;
    Warn("the game did not start the action 5 times in a row; the mod does nothing until the next quest or weapon change");
}

QuestWatch gQuest;

void Tick() {
    const double now = Seconds();
    gTime += std::clamp(now - gTimeWas, 0.0, kLongestFrame);
    gTimeWas = now;
    bool left = false;
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        if (e != QuestEvent::Entered && e != QuestEvent::Left) continue;
        left |= e == QuestEvent::Left;
        gNoEffect = 0;
        if (gState == State::Stopped) gState = State::Waiting;
    }
    Play(MainPlayer());
    if (left) Summary("quest left");
}

bool Start() {
    const bool good = GameCode(addr::kStartAction, "starting an action") != nullptr;
    gState = good ? State::Waiting : State::BadCode;
    return good;
}

void Stop() {
    gState = State::NotStarted;
    Summary("stopped");
}

// The line in the menu. The page itself says it when the mod is switched off or stopped.
void ShowState(char* to, int size, bool ja) {
    const Weapon* const w = gWeaponNow;
    const char* const name = w ? (ja ? w->ja : w->en) : ja ? "武器" : "weapon";
    const char *en = "", *japanese = "";
    switch (gSettings[kEnabled].On() ? gState.load() : State::Disabled) {
    case State::NotStarted: case State::Disabled: break;
    case State::BadCode:
        en = "The game's code is not as expected, so nothing is changed.";
        japanese = "ゲームの中身が思ったものと違うので、何も変えていません。";
        break;
    case State::Waiting: en = "Waiting for your hunter."; japanese = "ハンターが出るのを待っています。"; break;
    case State::OtherWeapon:
        en = "Your weapon has no guard to start, so nothing is changed.";
        japanese = "いまの武器には使えないので、何も変えていません。";
        break;
    case State::WeaponOff: en = "Switched off for the %s."; japanese = "%sでは切ってあります。"; break;
    case State::AxeMode:
        en = "Axe mode cannot guard. It works in sword mode.";
        japanese = "斧モードではガードできません。剣モードで働きます。";
        break;
    case State::LeftToSns:
        en = "Your Sword & Shield is left to the mod SnS Quick Guard, which is on.";
        japanese = "片手剣は、入っている MOD「SnS Quick Guard」に任せています。";
        break;
    case State::UnknownActions:
        en = "This weapon's actions are not as expected, so nothing is changed.";
        japanese = "この武器の動きの一覧が思ったものと違うので、何も変えていません。";
        break;
    case State::NoInput:
        en = "The game's guard button could not be read, so nothing is changed.";
        japanese = "ゲームのガードのボタンが読めないので、何も変えていません。";
        break;
    case State::Stopped:
        en = "Stopped until the next quest: the game did not start the guard.";
        japanese = "ゲームがガードを始めなかったので、次のクエストまで止めています。";
        break;
    case State::On: en = "Working with your %s."; japanese = "%sで働いています。"; break;
    }
    const char* const text = ja ? japanese : en;
    const char* const place = std::strstr(text, "%s");
    if (place) std::snprintf(to, static_cast<std::size_t>(size), "%.*s%s%s", static_cast<int>(place - text), text, name, place + 2);
    else std::snprintf(to, static_cast<std::size_t>(size), "%s", text);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "QuickGuard", .version = MOD_VERSION, .splDll = "QuickGuard.dll",
    .titleEn = "Quick Guard with Any Guard Weapon", .titleJa = "どのガード武器でもすぐガード",
    .aboutEn = "Guard at once in the middle of an attack: Great Sword, Sword & Shield, Lance, Gunlance and Charge Blade.",
    .aboutJa = "攻撃の途中でも、すぐガードできます。大剣、片手剣、ランス、ガンランス、チャージアックスで使えます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = nullptr, .start = Start, .tick = Tick, .stop = Stop};
