// Dual Blades Speed (DualBladesSpeed), the version for Stracker's Loader.
//
// Plays the attack motions of the own hunter faster while Dual Blades are equipped. An action counts as an attack when it is in the
// weapon's own action list (set 3) and its number is from MinActionId to MaxActionId (moving, evading, the slinger and the clutch claw have
// lower numbers), or when it is in ExtraActions; not when it is in ExcludeActions. 3:100 is standing in Demon Mode, 3:101 to 3:104 are
// walking, the end of walking, turning and turning while walking in Demon Mode: these four have a speed of their own.
//
// The game's function that starts an action is hooked (exe+0x269CE0), so the speed is set at the moment an action is asked for, before
// its motion begins. The speed is held until another action is asked for that is not an attack, until something else has been running for
// 3 frames, or until the weapon is changed, the quest is left, the hunter is gone or the mod is switched off. Then the speed from before
// is put back (1 when that was not between 0.9 and 1.1). Only the playback speed is changed, no attack value.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <locale.h>

namespace {

using namespace lwy;
using std::uint64_t;

constexpr int kDualBlades = 2, kDemonSet = 3, kDemonFirst = 101, kDemonLast = 104;
constexpr int kIdleFrames = 3, kMaxFailures = 5;
constexpr int kSlowest = 1, kFastest = 10;

char gExtraText[1024] = "", gExcludeText[1024] = "3:100", gSpecialText[1024] = "";

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "Speed", .kind = Kind::Float, .value = 2, .low = kSlowest, .high = kFastest, .step = 0.5,
     .en = "Attack speed", .ja = "攻撃の速さ", .helpEn = "x1 is the game's own speed.", .helpJa = "1 倍はゲームのままの速さです。",
     .formatEn = "x%.3g", .formatJa = "%.3g 倍"},
    {.section = "Settings", .key = "DemonModeMovement", .kind = Kind::Float, .value = 2, .low = kSlowest, .high = kFastest, .step = 0.5,
     .en = "Demon Mode movement", .ja = "鬼人化中の移動", .helpEn = "Walking and turning in Demon Mode. x1 is the game's own speed.",
     .helpJa = "鬼人化中に歩く速さと、向きを変える速さです。1 倍はゲームのままです。", .formatEn = "x%.3g", .formatJa = "%.3g 倍"},
    {.section = "Actions", .key = "ActionSet", .kind = Kind::Int, .flags = kIniOnly, .value = 3, .low = -1, .high = 99999,
     .en = "Action list", .ja = "技の一覧", .helpEn = "The list of the next two numbers: 3 = the weapon's own, 1 = shared by all weapons."},
    {.section = "Actions", .key = "MinActionId", .kind = Kind::Int, .flags = kIniOnly, .value = 70, .low = -1, .high = 99999,
     .en = "First attack", .ja = "攻撃の初めの番号", .helpEn = "Lowest action number that counts as an attack."},
    {.section = "Actions", .key = "MaxActionId", .kind = Kind::Int, .flags = kIniOnly, .value = 999, .low = -1, .high = 99999,
     .en = "Last attack", .ja = "攻撃の終わりの番号", .helpEn = "Highest action number that counts as an attack."},
    {.section = "Actions", .key = "ExtraActions", .kind = Kind::Text, .flags = kIniOnly, .en = "More actions", .ja = "ほかに速くする技",
     .helpEn = "Actions outside of these numbers that get the attack speed too, written as list:number, for example 3:45, 1:20",
     .text = gExtraText, .textSize = sizeof gExtraText},
    {.section = "Actions", .key = "ExcludeActions", .kind = Kind::Text, .flags = kIniOnly, .en = "Left out", .ja = "速くしない技",
     .helpEn = "Actions that keep the game's own speed. 3:100 is standing in Demon Mode.",
     .text = gExcludeText, .textSize = sizeof gExcludeText},
    {.section = "Actions", .key = "SpecialSpeeds", .kind = Kind::Text, .flags = kIniOnly, .en = "Own speeds", .ja = "技ごとの速さ",
     .helpEn = "Actions with a speed of their own (1 to 10), for example 3:92=1.5, 3:101=3. "
               "The Demon Mode movement is 3:101 to 3:104; what is written here goes before it.",
     .text = gSpecialText, .textSize = sizeof gSpecialText},
    {.section = "Actions", .key = "LogActions", .flags = kIniOnly, .value = 0, .en = "Log every action", .ja = "技をすべて記録に書く",
     .helpEn = "Writes every Dual Blades action (number, name, speed) to DualBladesSpeed.log. Use it to find action numbers."},
};
enum { kEnabled, kSpeed, kDemon, kActionSet, kMinId, kMaxId, kExtra, kExclude, kSpecial, kLogActions, kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);

// ---------- which action gets which speed ----------
struct Entry { int set, id; float speed; };
struct List {
    Entry at[256] = {};                  // no text of 1023 letters has more: the shortest entry is "1:1,"
    int count = 0;
    const Entry* Find(int set, int id) const {
        for (int i = 0; i < count; ++i)
            if (at[i].set == set && at[i].id == id) return &at[i];
        return nullptr;
    }
};
struct Rules {
    bool enabled = false, logActions = false;
    float speed = 1, demon = 1;
    int set = 0, first = 0, last = 0;
    List extra, exclude, special;

    float SpeedFor(int s, int id) const {        // 0 = the game's own speed
        if (exclude.Find(s, id)) return 0;
        if (const Entry* e = special.Find(s, id)) return e->speed;
        if (s == kDemonSet && id >= kDemonFirst && id <= kDemonLast) return demon;
        return extra.Find(s, id) || (s == set && id >= first && id <= last) ? speed : 0;
    }
};

const char* SkipBlanks(const char* p, const char* end) {
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    return p;
}

// Read one number with blanks around it; they give the place behind it, null when there is none.
const char* Number(const char* p, const char* end, int& value) {
    char* behind;
    const long long v = std::strtoll(p, &behind, 10);
    if (behind == p || behind > end || v != static_cast<int>(v)) return nullptr;
    value = static_cast<int>(v);
    return SkipBlanks(behind, end);
}

const char* Number(const char* p, const char* end, float& value) {
    static _locale_t plain;                      // a decimal point, whatever another plugin has set
    if (!plain) plain = _create_locale(LC_ALL, "C");
    char* behind;
    value = static_cast<float>(_strtod_l(p, &behind, plain));
    return behind != p && behind <= end ? SkipBlanks(behind, end) : nullptr;
}

bool ReadEntry(const char* p, const char* end, bool withSpeed, Entry& e) {
    e.speed = 0;
    p = Number(p, end, e.set);
    if (!p || p == end || *p != ':') return false;
    p = Number(p + 1, end, e.id);
    if (!p || !withSpeed) return p == end;
    if (p == end || *p != '=') return false;
    p = Number(p + 1, end, e.speed);
    if (!(e.speed >= kSlowest)) e.speed = kSlowest;
    if (e.speed > kFastest) e.speed = kFastest;
    return p == end;
}

void ReadList(const Setting& s, List& list, bool withSpeed) {
    list.count = 0;
    const bool full = std::strlen(s.text) + 1 >= s.textSize;     // then the last entry may be only a part of one: 1:1 of 1:150
    for (const char* p = s.text; *p;) {
        const char* end = p + std::strcspn(p, ",");
        if (full && !*end) {
            Log("%s is too long: from letter %d on it is ignored", s.key, static_cast<int>(p - s.text) + 1);
            break;
        }
        Entry e;
        if (ReadEntry(p, end, withSpeed, e)) {
            if (const Entry* same = list.Find(e.set, e.id)) list.at[same - list.at] = e;
            else if (list.count < static_cast<int>(std::size(list.at))) list.at[list.count++] = e;
        } else if (std::strspn(p, " \t") < static_cast<std::size_t>(end - p)) {
            Log("ignored a bad entry in %s: %.*s", s.key, static_cast<int>(end - p), p);
        }
        p = *end ? end + 1 : end;
    }
}

// ---------- the speed ----------
// While a speed is held: what it is about, and what the log says at the end.
struct Held {
    uint64_t unit = 0, weapon = 0, layer = 0;    // unit 0 = no speed is held
    Action first;
    float speed = 0, before = 0;
    int idle = 0;                                // frames in a row in which no attack was running
    int attacks = 0, frames = 0, right = 0;      // log: attacks, frames, frames in which the layer had the speed
    float place = 0;                             // log: frame of the motion at the last look
    double since = 0, look = 0, motion = 0, seconds = 0;
};
enum class What { Asked, NotHeld, Ended };
struct Line {
    What what;
    uint64_t unit;
    Action action;
    float speed;
    const char* why;
    Held held;
};

// The hook runs whenever the game starts an action, perhaps in another thread than tick(). Everything from here to gLeftOut is only used
// under gTurn. The hook writes no log: it leaves a line for tick().
SRWLOCK gTurn = SRWLOCK_INIT;
struct Turn {
    Turn() { AcquireSRWLockExclusive(&gTurn); }
    ~Turn() { ReleaseSRWLockExclusive(&gTurn); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};
bool gWorks;                                     // false before start() and after stop(): the hook only passes the calls on
Rules gRules;
Held gHeld;
uint64_t gCheckUnit, gCheckLayer;                // log: the speed half a second after the end
double gCheckAt;
Line gLines[32];
int gLineCount, gLeftOut;

bool (*gStartAction)(uint64_t controller, const std::int32_t* setAndId);

void Tell(What what, uint64_t unit, Action action, float speed, const char* why = "") {
    if (gLineCount == static_cast<int>(std::size(gLines))) ++gLeftOut;
    else gLines[gLineCount++] = {what, unit, action, speed, why, gHeld};
}

void End(const char* why, Action next = {}) {
    if (!gHeld.unit) return;
    UnlockMotionSpeed(gHeld.unit);               // leaves it alone when another mod has set its own speed in the meantime
    float now = -1;
    if (Ptr(gHeld.unit + addr::Hunter::kAnimLayer) == gHeld.layer) Read(gHeld.layer + addr::AnimLayer::kSpeed, now);
    if (gRules.logActions || gDetail.load(std::memory_order_relaxed)) {
        gHeld.look = Seconds();
        Tell(What::Ended, gHeld.unit, next, now, why);
        gCheckUnit = gHeld.unit;
        gCheckLayer = gHeld.layer;
        gCheckAt = Seconds() + 0.5;
    }
    gHeld = {};
}

// The own hunter is asked for an action.
void Asked(uint64_t unit, Action action) {
    Turn turn;
    if (!gWorks) return;
    const uint64_t weapon = WeaponOf(unit);
    if (WeaponType(weapon) != kDualBlades) {
        End("another weapon");
        return;
    }
    const float speed = gRules.SpeedFor(action.set, action.id);
    if (gRules.logActions) Tell(What::Asked, unit, action, speed);
    if (!(speed > 0) || !gRules.enabled) {
        End("next action", action);
        return;
    }
    const uint64_t layer = Ptr(unit + addr::Hunter::kAnimLayer);
    if (!layer) return;
    if (gHeld.unit && (gHeld.unit != unit || gHeld.layer != layer || gHeld.weapon != weapon)) End("another hunter, weapon or model");

    float before = 1, now = 0;
    Read(layer + addr::AnimLayer::kSpeed, before);
    LockMotionSpeed(unit, speed);
    if (!MotionSpeedLocked(unit, now) || now != speed) {
        Tell(What::NotHeld, unit, action, speed);
        return;
    }
    if (!gHeld.unit) {
        gHeld = {.unit = unit, .weapon = weapon, .layer = layer, .first = action, .before = before};
        gHeld.since = gHeld.look = Seconds();
        gCheckUnit = 0;
    }
    gHeld.speed = speed;
    gHeld.idle = 0;
    ++gHeld.attacks;
}

bool OnStartAction(uint64_t controller, const std::int32_t* setAndId) {
    const uint64_t unit = MainPlayer();
    if (unit && controller == unit + addr::Hunter::kActions) Asked(unit, {setAndId[0], setAndId[1]});
    return gStartAction(controller, setAndId);
}

// For the log: does the layer have the speed, and how far does the motion get.
void Measure() {
    float speed, place, last;
    ++gHeld.frames;
    if (Read(gHeld.layer + addr::AnimLayer::kSpeed, speed) && speed == gHeld.speed) ++gHeld.right;
    const double now = Seconds();
    if (MotionFrame(gHeld.unit, place, last)) {
        const float step = place - gHeld.place;
        if (gHeld.frames > 1 && step > 0 && step < 40) {         // not when another motion has begun
            gHeld.motion += step;
            gHeld.seconds += now - gHeld.look;
        }
        gHeld.place = place;
    }
    gHeld.look = now;
}

// Once per frame while a speed is held.
void Follow(uint64_t player, bool questLeft) {
    const uint64_t weapon = player ? WeaponOf(player) : 0;
    Action now;
    if (!player) End("no hunter");
    else if (questLeft) End("quest left");
    else if (!gRules.enabled) End("switched off");
    else if (WeaponType(weapon) != kDualBlades) End("another weapon");
    else if (player != gHeld.unit || weapon != gHeld.weapon) End("another hunter or weapon");
    else {
        if (gDetail.load(std::memory_order_relaxed)) Measure();
        // an action that cannot be read counts as an attack
        const bool attack = !CurrentAction(player, now) || gRules.SpeedFor(now.set, now.id) > 0;
        gHeld.idle = attack ? 0 : gHeld.idle + 1;
        if (gHeld.idle >= kIdleFrames) End("attack over", now);
    }
}

// ---------- the log ----------
void Print(const Line& l) {
    char name[48] = "?";
    const Action a = l.what == What::Ended ? l.held.first : l.action;
    if (!ActionName(l.unit, a.set, a.id, name, sizeof name)) std::strcpy(name, "?");
    if (l.what == What::Asked) {
        char speed[24] = "";
        if (l.speed > 0) std::snprintf(speed, sizeof speed, " (x%.3g)", static_cast<double>(l.speed));
        Log("action %d:%d %s%s", a.set, a.id, name, speed);
        return;
    }
    if (l.what == What::NotHeld) {
        static int failures;
        if (++failures > kMaxFailures) return;
        Log("the speed for %d:%d %s could not be set%s", a.set, a.id, name, failures == kMaxFailures ? " (not logged any more)" : "");
        return;
    }
    const Held& h = l.held;
    char why[64], now[48] = "not known (the hunter or its model is gone)";
    if (l.action.set >= 0) std::snprintf(why, sizeof why, "%s %d:%d", l.why, l.action.set, l.action.id);
    else std::snprintf(why, sizeof why, "%s", l.why);
    if (l.speed >= 0) std::snprintf(now, sizeof now, "x%.3g", static_cast<double>(l.speed));
    Log("%d:%d %s and what followed: %d attacks in %.2f s, speed x%.3g before, x%.3g set, now %s (%s)", a.set, a.id, name, h.attacks,
        h.look - h.since, static_cast<double>(h.before), static_cast<double>(h.speed), now, why);
    if (h.frames) Detail("  the set speed was there in %d of %d frames; %.0f frames of motion in %.2f s", h.right, h.frames, h.motion, h.seconds);
}

QuestWatch gQuest;

void Tick() {
    bool left = false;
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) left |= e == QuestEvent::Left;

    static Line lines[std::size(gLines)] = {};
    int count, leftOut;
    uint64_t check = 0;
    {
        Turn turn;
        if (gHeld.unit) Follow(MainPlayer(), left);
        count = gLineCount;
        leftOut = gLeftOut;
        std::copy(gLines, gLines + count, lines);
        gLineCount = gLeftOut = 0;
        if (gCheckUnit && !gHeld.unit && Seconds() >= gCheckAt) {
            check = Ptr(gCheckUnit + addr::Hunter::kAnimLayer) == gCheckLayer ? gCheckLayer : 0;
            gCheckUnit = 0;
        }
    }
    for (int i = 0; i < count; ++i) Print(lines[i]);
    if (leftOut) Log("%d more lines were left out", leftOut);
    float speed;
    if (check && Read(check + addr::AnimLayer::kSpeed, speed)) Detail("  half a second later the speed is x%.3g", static_cast<double>(speed));
}

void Changed() {
    static Rules next;                   // game thread
    static char known[3][1024];
    static bool first = true;
    List* const lists[] = {&next.extra, &next.exclude, &next.special};
    for (int i = 0; i < 3; ++i) {        // only a list that is new: a slider that moves calls this in every frame
        const Setting& s = gSettings[kExtra + i];
        if (!first && !std::strcmp(known[i], s.text)) continue;
        ReadList(s, *lists[i], i == 2);
        std::snprintf(known[i], sizeof known[i], "%s", s.text);
    }
    first = false;
    next.enabled = gSettings[kEnabled].On();
    next.logActions = gSettings[kLogActions].On();
    next.speed = gSettings[kSpeed].F();
    next.demon = gSettings[kDemon].F();
    next.set = gSettings[kActionSet].I();
    next.first = gSettings[kMinId].I();
    next.last = gSettings[kMaxId].I();
    Turn turn;
    gRules = next;
}

bool Start() {
    HookRequest hook{SpotOf(addr::kStartAction, 7), reinterpret_cast<void*>(&OnStartAction), reinterpret_cast<void**>(&gStartAction),
                     "start of an action", HookState::Busy};
    if (!PrepareMotionSpeed() || !InstallHooks(&hook, 1)) return false;
    Turn turn;
    gWorks = true;
    return true;
}

void Stop() {
    {
        Turn turn;
        End("stopped");
        gWorks = false;
        gCheckUnit = 0;
    }
    Tick();                              // the last lines
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "DualBladesSpeed", .version = MOD_VERSION, .splDll = "DualBladesSpeed.dll",
    .titleEn = "Dual Blades Speed", .titleJa = "双剣の攻撃を速く",
    .aboutEn = "Faster attacks while you have Dual Blades equipped.", .aboutJa = "双剣を持っている間、攻撃が速くなります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
