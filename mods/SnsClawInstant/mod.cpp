// SnS Clutch Claw Instant Uppercut (SnsClawInstant), the version for Stracker's Loader.
//
// Sword & Shield: the Clutch Claw Uppercut (3:65 CLAW_UPPER_START) starts the moment the clutch claw is pressed during a dodge. By itself the
// game starts it about 0.43 s after the dodge began. Only the action of the own hunter is changed, with the game's own function for that
// (exe+0x269CE0).
//
// It also plays the wind-up of the uppercut (3:65) and the tenderize stabs on the monster (3:42) faster. The same function is hooked, so the
// speed is set at the moment one of these actions is asked for. The speed goes back to the one from before (1 when that was not between 0.9
// and 1.1) with the next action, after a time limit, or when the weapon is changed, the quest is left or the hunter is gone.
//
// Clutch claw input: ClawButtons, ClawKeys and ClawMouseButtons. While the last two are empty and AutoLearn is on, a fixed list of keys and
// mouse buttons is looked at during dodges, in memory only. When the game itself starts an uppercut from a dodge, the ones pressed in that
// dodge are noted; when LearnNeeded uppercuts in a row have exactly one in common, it is written to the ini as the clutch claw.
//
// The log (WriteLog) never holds raw key, mouse or controller input.
#include "../../base/lwy_game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using std::uint64_t;

constexpr int kSwordAndShield = 1;
constexpr double kTail = 0.8;                // the keys to learn from are looked at this long after a dodge
constexpr double kDodgePress = 0.05;         // a press this close to the start of the dodge is the one for the dodge
constexpr double kLearnLate = 0.10;          // a press this long after the start of the uppercut still counts
constexpr double kBetweenStarts = 0.1;
constexpr double kNever = 1e300;

char gButtonText[1024] = "L2", gKeyText[1024] = "", gMouseText[1024] = "";
char gAllowText[1024] = "3:18-22", gUpperText[64] = "3:65", gWindupText[1024] = "3:65", gTenderizeText[1024] = "3:42";

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "WindupSpeed", .kind = Kind::Float, .flags = kOutsideIsOne, .value = 2, .low = 0.1, .high = 5, .step = 0.1,
     .en = "Uppercut speed", .ja = "昇竜の速さ", .helpEn = "x1 is the game's own speed. This works even while the box above is off.",
     .helpJa = "1 倍はゲームのままの速さです。上の「入れる」を切っていても効きます。", .formatEn = "x%.3g", .formatJa = "%.3g 倍",
     .iniHelp = "1 is the game's own speed. This works even while Enabled is 0."},
    {.section = "Settings", .key = "TenderizeSpeed", .kind = Kind::Float, .flags = kOutsideIsOne, .value = 1.5, .low = 0.1, .high = 5, .step = 0.1,
     .en = "Tenderize speed", .ja = "傷つけ攻撃の速さ", .helpEn = "x1 is the game's own speed. This works even while the box above is off.",
     .helpJa = "1 倍はゲームのままの速さです。上の「入れる」を切っていても効きます。", .formatEn = "x%.3g", .formatJa = "%.3g 倍",
     .iniHelp = "1 is the game's own speed. This works even while Enabled is 0."},
    {.section = "Settings", .key = "LogAllActions", .flags = kIniOnly, .value = 0, .en = "Log every action", .ja = "技をすべて記録に書く",
     .helpEn = "With WriteLog on, every Sword & Shield action is written to SnsClawInstant.log, not only dodges and the uppercut."},

    {.section = "ClutchClaw", .key = "ClawButtons", .kind = Kind::Text, .flags = kIniOnly, .en = "Controller buttons", .ja = "コントローラーのボタン",
     .helpEn = "Buttons that count as the clutch claw: L2, R1, Triangle ... (PlayStation names). Empty = no controller.",
     .text = gButtonText, .textSize = sizeof gButtonText},
    {.section = "ClutchClaw", .key = "ClawKeys", .kind = Kind::Text, .flags = kIniOnly, .en = "Keys", .ja = "キー",
     .helpEn = "Keys that count as the clutch claw: C, Q, LeftShift, LeftControl ...", .text = gKeyText, .textSize = sizeof gKeyText},
    {.section = "ClutchClaw", .key = "ClawMouseButtons", .kind = Kind::Text, .flags = kIniOnly, .en = "Mouse buttons", .ja = "マウスのボタン",
     .helpEn = "Mouse buttons that count as the clutch claw: Left, Right, Middle, XButton1 (back), XButton2 (forward).",
     .text = gMouseText, .textSize = sizeof gMouseText},
    {.section = "ClutchClaw", .key = "AutoLearn", .flags = kIniOnly, .value = 1, .en = "Learn the key", .ja = "キーを自動で覚える",
     .helpEn = "While ClawKeys and ClawMouseButtons are empty: do the uppercut from a dodge the usual way a few times, "
               "and the key or mouse button is written here."},
    {.section = "ClutchClaw", .key = "LearnNeeded", .kind = Kind::Int, .flags = kIniOnly, .value = 2, .low = 1, .high = 99999,
     .en = "Uppercuts to learn from", .ja = "覚えるまでの回数", .helpEn = "This many in a row must have exactly one key or mouse button in common."},

    {.section = "Uppercut", .key = "AllowFrom", .kind = Kind::Text, .flags = kIniOnly, .en = "Start it from", .ja = "昇竜を始めてよい動き",
     .helpEn = "Actions during which the clutch claw starts the uppercut, as list:number or list:first-last. 3:18-22 are the dodges. "
               "Adding 3:94 (the end of a dodge) gets in the way of the slinger.",
     .text = gAllowText, .textSize = sizeof gAllowText},
    {.section = "Uppercut", .key = "MinDelay", .kind = Kind::Float, .flags = kIniOnly, .value = 0.1, .low = 0, .high = 99999, .step = 0.01,
     .en = "Earliest start", .ja = "昇竜までの最小の秒数", .helpEn = "Seconds after the start of the dodge. Less = earlier, but less of the dodge is used."},
    {.section = "Uppercut", .key = "KeepEarlyPress", .flags = kIniOnly, .value = 1, .en = "Keep an early press", .ja = "早く押した分を覚えておく",
     .helpEn = "A press before MinDelay starts the uppercut when MinDelay is reached. 0 = it does nothing."},
    {.section = "Uppercut", .key = "UpperAction", .kind = Kind::Text, .flags = kIniOnly, .en = "Uppercut", .ja = "昇竜の動き",
     .helpEn = "The action that is started. One action of the lists 0 to 3; anything else counts as 3:65.",
     .text = gUpperText, .textSize = sizeof gUpperText},

    {.section = "Speeds", .key = "WindupActions", .kind = Kind::Text, .flags = kIniOnly, .en = "Actions with WindupSpeed", .ja = "昇竜の速さにする動き",
     .helpEn = "3:65 is the wind-up; 3:66 (the claw shot) can be added. Dodges are never sped up.",
     .text = gWindupText, .textSize = sizeof gWindupText},
    {.section = "Speeds", .key = "WindupMaxFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 120, .low = 1, .high = 99999,
     .en = "WindupSpeed limit", .ja = "昇竜の速さの上限のコマ数", .helpEn = "After this many frames the speed goes back to normal in any case."},
    {.section = "Speeds", .key = "TenderizeActions", .kind = Kind::Text, .flags = kIniOnly, .en = "Actions with TenderizeSpeed",
     .ja = "傷つけ攻撃の速さにする動き", .helpEn = "3:42 are the stabs on the monster. Dodges are never sped up.",
     .text = gTenderizeText, .textSize = sizeof gTenderizeText},
    {.section = "Speeds", .key = "TenderizeMaxSeconds", .kind = Kind::Float, .flags = kIniOnly, .value = 6, .low = 0.5, .high = 99999, .step = 0.5,
     .en = "TenderizeSpeed limit", .ja = "傷つけ攻撃の速さの上限の秒数", .helpEn = "After this many seconds the speed goes back to normal in any case."},
};
enum {
    kEnabled, kWindupSpeed, kTenderizeSpeed, kLogAll, kButtons, kKeys, kMouse, kAutoLearn, kLearnNeeded,
    kAllow, kMinDelay, kKeepEarly, kUpper, kWindup, kWindupFrames, kTenderize, kTenderizeSeconds, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

// ---------- actions ----------
bool Same(Action a, Action b) { return a.set == b.set && a.id == b.id; }
bool Is(Action a, int first, int last) { return a.set == 3 && a.id >= first && a.id <= last; }
bool Is(Action a, int id) { return Is(a, id, id); }
constexpr int kDodgeEnd = 94;
bool Dodge(Action a) { return Is(a, 18, 22) || Is(a, kDodgeEnd); }
bool OfUppercut(Action a) { return Is(a, 65, 69); }                     // the wind-up, the claw shot (66), missed (67), latched on (68) ...
bool NoStart(Action a) { return OfUppercut(a) || Is(a, 44) || Is(a, 49); }      // 3:44, 3:49: aiming the slinger, also while walking

struct List {
    struct { int set, first, last; } at[256] = {};       // no text of 1023 letters has more: the shortest entry is "1:1,"
    int count = 0;
    bool Has(Action a) const {
        for (int i = 0; i < count; ++i)
            if (a.set == at[i].set && a.id >= at[i].first && a.id <= at[i].last) return true;
        return false;
    }
};

// ---------- the texts of the settings ----------
// Calls use(entry) for every entry between commas, without the blanks around it.
template <class F> void EachEntry(const Setting& s, F use) {
    const bool full = std::strlen(s.text) + 1 >= s.textSize;                    // then the last entry may be only a part of one
    for (const char* p = s.text; *p;) {
        const char* const end = p + std::strcspn(p, ",");
        if (full && !*end) {
            Log("%s is too long: its last entry is ignored", s.key);
            return;
        }
        const char *from = p + std::strspn(p, " \t"), *to = end;
        while (to > from && (to[-1] == ' ' || to[-1] == '\t')) --to;
        char entry[1024];
        std::snprintf(entry, sizeof entry, "%.*s", static_cast<int>(to - from), from);
        if (from < to) use(entry);
        p = *end ? end + 1 : end;
    }
}

bool IsEmpty(const Setting& s) { return !s.text[std::strspn(s.text, " ,\t")]; }

// Reads one number with blanks around it and gives the place behind it, null when there is none.
const char* Number(const char* p, int& value) {
    char* behind;
    value = static_cast<int>(std::strtol(p, &behind, 10));
    return behind == p || value < 0 ? nullptr : behind + std::strspn(behind, " \t");
}

// "3:65" or "3:18-22"
void ReadList(const Setting& s, List& list) {
    list.count = 0;
    EachEntry(s, [&](const char* entry) {
        int set, first = 0, last = 0;
        const char* p = Number(entry, set);
        p = p && *p == ':' ? Number(p + 1, first) : nullptr;
        if (p && *p == '-') p = Number(p + 1, last);
        else last = first;
        if (!p || *p) Log("ignored a bad entry in %s: %s", s.key, entry);
        else if (list.count < static_cast<int>(std::size(list.at))) list.at[list.count++] = {set, first, last};
    });
}

// ---------- keys and mouse buttons ----------
struct Key { const char* name; int code; };
constexpr Key kMouseNames[] = {{"Left", VK_LBUTTON}, {"Right", VK_RBUTTON}, {"Middle", VK_MBUTTON},
                               {"XButton1", VK_XBUTTON1}, {"XButton2", VK_XBUTTON2}};

int MouseCode(const char* name) {
    for (const Key& k : kMouseNames) if (!_stricmp(name, k.name)) return k.code;
    return 0;
}

// The only inputs that AutoLearn looks at: the mouse buttons and these keys. The keys for walking and the usual one for the dodge (Space)
// are left out on purpose.
constexpr const char* kLearnKeys[] = {"C", "E", "F", "G", "Q", "R", "T", "V", "X", "Z", "Tab", "CapsLock", "LeftShift", "LeftControl", "LeftAlt"};
constexpr int kMouseButtons = std::size(kMouseNames), kCandidates = kMouseButtons + std::size(kLearnKeys);
struct Candidate {
    int code = 0;                // 0 = not on this keyboard
    bool down = false;
    double pressed = kNever;     // seconds from the start of the dodge to its first press in it
    int inRow = 0;               // in how many of the last uppercuts it was pressed, without a gap
} gCandidates[kCandidates];

const char* CandidateName(int i) { return i < kMouseButtons ? kMouseNames[i].name : kLearnKeys[i - kMouseButtons]; }

std::uint32_t gButtons;          // of the controller
bool gClawKey[256], gClawDown[256];

void ReadClawKeys() {
    std::memset(gClawKey, 0, sizeof gClawKey);
    for (int which : {kKeys, kMouse})
        EachEntry(gSettings[which], [&](const char* entry) {
            const int code = which == kKeys ? KeyFromSplName(entry) : MouseCode(entry);
            if (code) gClawKey[code] = true;
            else Log("%s in %s is not known", entry, gSettings[which].key);
        });
}

// Asked from Windows, as in the C# version. The game's own table (KeyDown) is from the frame before: the uppercut would come one frame later.
bool Held(int code) { return (GetAsyncKeyState(code) & 0x8000) != 0; }

bool ClawPressed(bool mayRead) {
    bool pressed = false;
    for (int code = 1; code < 256; ++code) {
        if (!gClawKey[code]) continue;
        const bool down = mayRead && Held(code);
        pressed |= down && !gClawDown[code];
        gClawDown[code] = down;
    }
    return PadPressed(gButtons) || pressed;
}

bool Learning() { return gSettings[kAutoLearn].On() && IsEmpty(gSettings[kKeys]) && IsEmpty(gSettings[kMouse]); }

// ---------- the speed ----------
struct Rules {
    float windupSpeed = 1, tenderizeSpeed = 1;
    List windup, tenderize;

    static bool Changes(float speed) { return speed >= 0.1f && speed <= 5 && (speed < 0.999f || speed > 1.001f); }
    bool IsTenderize(Action a) const { return Changes(tenderizeSpeed) && tenderize.Has(a); }
    float SpeedFor(Action a) const {         // 0 = the game's own speed
        if (Dodge(a)) return 0;              // never the dodges that the uppercut is started from
        if (IsTenderize(a)) return tenderizeSpeed;
        return Changes(windupSpeed) && windup.Has(a) ? windupSpeed : 0;
    }
};
struct HeldSpeed {
    uint64_t unit = 0, weapon = 0, layer = 0;    // unit 0 = no speed is held
    Action action;
    float speed = 0, before = 0;
    bool tenderize = false;
    int frames = 0, right = 0;                   // right: for the log, frames in which the layer had the speed
    double since = 0;
};

// The hook runs whenever the game starts an action, perhaps in another thread than Tick(). It sets the speed and leaves a note; Tick() does
// the rest and writes the log. What is between here and gNoteCount is only used under gTurn; gRules is written by the game thread only.
SRWLOCK gTurn = SRWLOCK_INIT;
struct Turn {
    Turn() { AcquireSRWLockExclusive(&gTurn); }
    ~Turn() { ReleaseSRWLockExclusive(&gTurn); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};
enum class What { Asked, NotSet, Ended };
struct Note {
    What what;
    Action action;               // Asked, NotSet: this one. Ended: the next one, set -1 = none
    double at;
    float speed;                 // Asked, NotSet: the speed for it, 0 = the game's own. Ended: the speed after it, -1 = not known
    bool own;                    // Asked: by this mod
    const char* why;
    HeldSpeed held;
};
bool gWorks;                     // false before Start() and after Stop(): the hook only passes the calls on
Rules gRules;
HeldSpeed gHeld;
Note gNotes[64] = {};
int gNoteCount;

std::atomic<bool> gStarting{false};              // this mod calls the game's function right now
bool (*gStartAction)(uint64_t controller, const std::int32_t* setAndId);

void Tell(What what, Action action, float speed, const char* why = "") {
    if (gNoteCount == static_cast<int>(std::size(gNotes))) return;       // Tick() finds the action that runs by itself
    gNotes[gNoteCount++] = {what, action, Seconds(), speed, gStarting.load(std::memory_order_relaxed), why, gHeld};
}

void End(const char* why, Action next = {}) {
    if (!gHeld.unit) return;
    UnlockMotionSpeed(gHeld.unit);               // leaves it alone when another mod has set its own speed in the meantime
    float now = -1;
    if (Ptr(gHeld.unit + addr::Hunter::kAnimLayer) != gHeld.layer || !Read(gHeld.layer + addr::AnimLayer::kSpeed, now)) now = -1;
    Tell(What::Ended, next, now, why);
    gHeld = {};
}

// The own hunter starts an action: its speed, or the end of the one before.
void SetSpeed(uint64_t unit, uint64_t weapon, Action action) {
    const float speed = gRules.SpeedFor(action);
    if (!(speed > 0)) {
        End("next action", action);
        return;
    }
    const uint64_t layer = Ptr(unit + addr::Hunter::kAnimLayer);
    if (!layer) return;
    if (gHeld.unit && (gHeld.unit != unit || gHeld.layer != layer)) End("another hunter or model");

    float before = 1, now = 0;
    Read(layer + addr::AnimLayer::kSpeed, before);
    LockMotionSpeed(unit, speed);
    if (!MotionSpeedLocked(unit, now) || now != speed) {
        Tell(What::NotSet, action, speed);
        return;
    }
    if (gHeld.unit) before = gHeld.before;
    gHeld = {.unit = unit, .weapon = weapon, .layer = layer, .action = action, .speed = speed, .before = before,
             .tenderize = gRules.IsTenderize(action), .since = Seconds()};
}

bool OnStartAction(uint64_t controller, const std::int32_t* setAndId) {
    const uint64_t unit = MainPlayer();
    if (unit && controller == unit + addr::Hunter::kActions) {
        Turn turn;
        const uint64_t weapon = WeaponOf(unit);
        if (gWorks && WeaponType(weapon) == kSwordAndShield) {
            const Action action{setAndId[0], setAndId[1]};
            Tell(What::Asked, action, gRules.SpeedFor(action));
            SetSpeed(unit, weapon, action);
        }
    }
    return gStartAction(controller, setAndId);
}

// ---------- what the hunter does ----------
// Everything from here on is only used by the game thread.
List gAllow;
Action gUpper{3, 65};

Action gNow;                     // the action that was asked for last
double gNowSince;
double gKept = -1;               // a press before MinDelay: seconds into the dodge; -1 = none
bool gStartedFromIt;             // the uppercut was started from this action
double gLastStart = -10;
Action gStartedFrom;
double gDodgeSince = -1;         // the start of the dodge; 3:94 belongs to it. -1 = none
double gLookUntil = -1;          // the keys to learn from are looked at until then
bool gLooked;                    // they were looked at in the last frame
double gLearnAt = -1, gLearnDodge;               // the uppercut to learn from, and the start of its dodge
int gLearnFrames, gLearned;

struct Uppercut {                // the one that runs, for the log
    int number = 0;              // 0 = none
    double since = 0, windup = -1, into = 0;
    Action from;
    bool own = false;
    float speed = 1;
} gUppercut;
int gCount, gOwn, gLatched, gMissed, gOther, gTenderized;
float gStabSpeed = 1;
bool gStabCut;
double gCheckAt;                 // for the log: the speed half a second after its end; 0 = not wanted
uint64_t gCheckUnit, gCheckLayer;

struct Name {
    char text[48];
    explicit Name(Action a) {
        if (!ActionName(MainPlayer(), a.set, a.id, text, sizeof text)) std::strcpy(text, "?");
    }
};

void Finish(int& counter, const char* how, Action next, double now) {
    const Uppercut u = gUppercut;
    gUppercut = {};
    ++counter;
    char windup[48] = "no 3:66";
    if (u.windup >= 0) std::snprintf(windup, sizeof windup, "wind-up %.3f s at x%.3g", u.windup, static_cast<double>(u.speed));
    Detail("  uppercut %d, started by %s %.3f s into %d:%d: %s (%d:%d %s) after %.3f s; %s", u.number, u.own ? "this mod" : "the game", u.into,
           u.from.set, u.from.id, how, next.set, next.id, Name(next).text, now - u.since, windup);
}

// The hunter was asked for another action, or runs one that nobody was seen asking for.
void Follow(Action action, double now, bool own, float speed, bool seen) {
    const Action before = gNow;
    const double lasted = now - gNowSince;
    if (gSettings[kLogAll].On() || Dodge(action) || OfUppercut(action))
        Detail("action %d:%d %s, after %.3f s of %d:%d%s%s", action.set, action.id, Name(action).text, lasted, before.set, before.id,
               own ? " [started by this mod]" : "", seen ? " (seen running)" : "");

    const bool stabs = gRules.tenderize.Has(action), stabsBefore = gRules.tenderize.Has(before);
    if (stabsBefore && !stabs) {
        ++gTenderized;
        Detail("  tenderize %d:%d took %.3f s at x%.3g%s (about 3.6 s at x1)", before.set, before.id, lasted, static_cast<double>(gStabSpeed),
               gStabCut ? ", the last part at normal speed (TenderizeMaxSeconds)" : "");
    }
    if (stabs && !stabsBefore) {
        gStabSpeed = speed > 0 ? speed : 1;
        gStabCut = false;
    }

    if (Same(action, gUpper)) {
        if (gUppercut.number) Finish(gOther, "not finished, the next one began", action, now);
        gUppercut = {.number = ++gCount, .since = now, .into = lasted, .from = before, .own = own, .speed = speed > 0 ? speed : 1};
        gOwn += own;
        if (!own && Learning() && Dodge(before) && gDodgeSince >= 0) {
            // decided a few frames later, so that a press which the game used at once is noted too
            gLearnAt = now;
            gLearnDodge = gDodgeSince;
            gLearnFrames = 0;
        }
    } else if (gUppercut.number) {
        if (Is(action, 66) && gUppercut.windup < 0) gUppercut.windup = now - gUppercut.since;
        else if (Is(action, 68)) Finish(gLatched, "latched on", action, now);
        else if (Is(action, 67)) Finish(gMissed, "missed", action, now);
        else Finish(gOther, "cut off", action, now);
    }

    if (Dodge(action)) {
        if (!Is(action, kDodgeEnd) || gDodgeSince < 0) {
            gDodgeSince = now;
            for (Candidate& c : gCandidates) c.pressed = kNever;
        }
        gLookUntil = kNever;
    } else {
        if (gLookUntil == kNever) gLookUntil = now + kTail;
        if (!Same(action, gUpper)) gDodgeSince = -1;
    }
    gNow = action;
    gNowSince = now;
    gKept = -1;
    gStartedFromIt = false;
}

void PrintEnd(const Note& n) {
    const HeldSpeed& h = n.held;
    char next[24] = "", after[48] = "not known (the hunter or its model is gone)";
    if (n.action.set >= 0) std::snprintf(next, sizeof next, " %d:%d", n.action.set, n.action.id);
    if (n.speed >= 0) std::snprintf(after, sizeof after, "x%.3g", static_cast<double>(n.speed));
    Detail("  speed of %d:%d: x%.3g before, x%.3g for %.3f s (there in %d of %d frames), now %s (%s%s)", h.action.set, h.action.id,
           static_cast<double>(h.before), static_cast<double>(h.speed), n.at - h.since, h.right, h.frames, after, n.why, next);
    gCheckUnit = h.unit;
    gCheckLayer = h.layer;
    gCheckAt = n.at + 0.5;
}

// What the hook has left since the last call.
void TakeNotes() {
    static Note notes[std::size(gNotes)] = {};
    int count;
    {
        Turn turn;
        count = gNoteCount;
        for (int i = 0; i < count; ++i) notes[i] = gNotes[i];
        gNoteCount = 0;
    }
    for (int i = 0; i < count; ++i) {
        const Note& n = notes[i];
        if (n.what == What::Asked) Follow(n.action, n.at, n.own, n.speed, false);
        else if (n.what == What::Ended) PrintEnd(n);
        else Detail("  the speed x%.3g for %d:%d could not be set", static_cast<double>(n.speed), n.action.set, n.action.id);
    }
}

void Summary(const char* when) {
    Detail("%s: %d uppercuts (%d started by this mod, %d by the game), %d latched on, %d missed, %d others; %d tenderizes", when, gCount, gOwn,
           gCount - gOwn, gLatched, gMissed, gOther, gTenderized);
}

// ---------- learning the clutch claw ----------
void LookAtCandidates(bool mayRead, double now) {
    for (Candidate& c : gCandidates) {
        const bool down = mayRead && c.code && Held(c.code);
        // the first look only shows what was down before
        if (down && !c.down && gLooked && gDodgeSince >= 0 && now - gDodgeSince > kDodgePress && c.pressed == kNever) c.pressed = now - gDodgeSince;
        c.down = down;
    }
    gLooked = true;
}

void Learn() {
    if (!Learning()) return;
    const double limit = gLearnAt - gLearnDodge + kLearnLate;
    bool any = false;
    for (const Candidate& c : gCandidates) any |= c.pressed <= limit;
    if (!any) {
        Detail("  learn: no key or mouse button of the list was pressed in this dodge");
        return;
    }
    const int needed = gSettings[kLearnNeeded].I();
    int common = 0, which = 0;
    for (int i = 0; i < kCandidates; ++i) {
        Candidate& c = gCandidates[i];
        c.inRow = c.pressed <= limit ? c.inRow + 1 : 0;
        if (c.inRow >= needed) {
            ++common;
            which = i;
        }
    }
    ++gLearned;
    if (common != 1) {
        Detail("  learn: %d uppercuts seen, the last %d have %d in common", gLearned, needed, common);
        return;
    }
    gLearned = 0;
    for (Candidate& c : gCandidates) {
        c.inRow = 0;
        c.pressed = kNever;
    }
    const Setting& to = gSettings[which < kMouseButtons ? kMouse : kKeys];
    std::snprintf(to.text, to.textSize, "%s", CandidateName(which));
    SettingChanged();
    Log("learned the clutch claw: %s=%s. From now on it starts the uppercut early", to.key, to.text);
}

// ---------- every frame ----------
void StartUppercut(uint64_t player, double into, double pressed) {
    const Action from = gNow;
    gLastStart = Seconds();
    gStartedFrom = from;
    gStartedFromIt = true;
    gKept = -1;
    gStarting = true;
    const bool taken = StartAction(player, gUpper.set, gUpper.id);
    gStarting = false;
    TakeNotes();
    Detail("  asked for %d:%d %.3f s into %d:%d (pressed at %.3f s): %s", gUpper.set, gUpper.id, into, from.set, from.id, pressed,
           taken ? "the game took it" : "REFUSED");
}

void Play(uint64_t player, uint64_t weapon, bool questLeft) {
    const bool equipped = WeaponType(weapon) == kSwordAndShield;
    {
        Turn turn;
        if (!player) End("no hunter");
        else if (!equipped) End("another weapon");
        else if (player != gHeld.unit || weapon != gHeld.weapon) End("another hunter or weapon");
        else if (questLeft) End("quest left");
    }
    if (!equipped) {
        gNow = {};
        gKept = -1;
        gLooked = false;
        return;
    }
    Action action;
    if (!CurrentAction(player, action)) return;
    const double now = Seconds();
    // The game takes a new action with the hunter's next step: until then the dodge is still the one that runs.
    const bool waiting = Same(gNow, gUpper) && Same(action, gStartedFrom) && now - gLastStart < kBetweenStarts;
    if (!Same(action, gNow) && !waiting) {
        const float speed = gRules.SpeedFor(action);
        const bool own = Same(action, gUpper) && now - gLastStart < 0.2;
        {
            Turn turn;
            SetSpeed(player, weapon, action);
        }
        Follow(action, now, own, speed, true);
    }
    {
        Turn turn;
        if (gHeld.unit) {
            float speed;
            ++gHeld.frames;
            if (Read(gHeld.layer + addr::AnimLayer::kSpeed, speed) && speed == gHeld.speed) ++gHeld.right;
            if (gHeld.frames > 2 && !(gRules.SpeedFor(action) > 0)) End("it is over, now", action);
            else if (gHeld.tenderize ? now - gHeld.since > gSettings[kTenderizeSeconds].value : gHeld.frames > gSettings[kWindupFrames].I()) {
                gStabCut |= gHeld.tenderize;
                End("time limit");
            }
        }
    }

    const bool mayRead = GameInFront() && !MenuTakesKey(), pressed = ClawPressed(mayRead);
    if (Learning() && (Dodge(action) || now < gLookUntil)) LookAtCandidates(mayRead, now);
    else gLooked = false;
    if (gLearnAt >= 0 && ++gLearnFrames >= 3 && now - gLearnAt >= 0.05) {
        Learn();
        gLearnAt = -1;
    }

    if (!gSettings[kEnabled].On() || now - gLastStart < kBetweenStarts) return;
    if (!gAllow.Has(action) || NoStart(action) || gStartedFromIt) {
        gKept = -1;
        return;
    }
    const double into = now - gNowSince, earliest = gSettings[kMinDelay].value;
    if (pressed && into >= earliest) StartUppercut(player, into, into);
    else {
        if (pressed && gSettings[kKeepEarly].On() && gKept < 0) gKept = into;
        if (gKept >= 0 && into >= earliest) StartUppercut(player, into, gKept);
    }
}

QuestWatch gQuest;

void Tick() {
    bool left = false;
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) left |= e == QuestEvent::Left;
    TakeNotes();
    const uint64_t player = MainPlayer();
    Play(player, player ? WeaponOf(player) : 0, left);
    TakeNotes();
    if (left) Summary("quest left");
    if (gCheckAt > 0 && Seconds() >= gCheckAt) {
        gCheckAt = 0;
        bool heldAgain;
        {
            Turn turn;
            heldAgain = gHeld.unit != 0;
        }
        float speed;
        if (!heldAgain && Ptr(gCheckUnit + addr::Hunter::kAnimLayer) == gCheckLayer && Read(gCheckLayer + addr::AnimLayer::kSpeed, speed))
            Detail("  half a second later the speed is x%.3g", static_cast<double>(speed));
    }
}

// true when the text is another one than at the last call: a slider that moves calls Changed() in every frame
bool IsNew(int which) {
    static char known[kSettingCount][1024];
    static bool seen[kSettingCount];
    if (seen[which] && !std::strcmp(known[which], gSettings[which].text)) return false;
    seen[which] = true;
    std::snprintf(known[which], sizeof known[which], "%s", gSettings[which].text);
    return true;
}

void Changed() {
    if (IsNew(kButtons)) gButtons = PadFromNames(gButtonText);
    const bool keys = IsNew(kKeys), mouse = IsNew(kMouse);
    if (keys || mouse) ReadClawKeys();
    if (IsNew(kAllow)) ReadList(gSettings[kAllow], gAllow);
    if (IsNew(kUpper)) {
        // The game's function does not check the number of the list, so only 0 to 3 may go there.
        static List upper;
        ReadList(gSettings[kUpper], upper);
        const auto& a = upper.at[0];
        const bool good = upper.count == 1 && a.set >= 0 && a.set <= 3 && a.first == a.last;
        gUpper = good ? Action{a.set, a.first} : Action{3, 65};
        if (!good && !IsEmpty(gSettings[kUpper])) Log("UpperAction \"%s\" is not one action of the lists 0 to 3; 3:65 is used", gUpperText);
    }
    static Rules next;
    if (IsNew(kWindup)) ReadList(gSettings[kWindup], next.windup);
    if (IsNew(kTenderize)) ReadList(gSettings[kTenderize], next.tenderize);
    next.windupSpeed = gSettings[kWindupSpeed].F();
    next.tenderizeSpeed = gSettings[kTenderizeSpeed].F();
    Turn turn;
    gRules = next;
}

bool Start() {
    for (int i = 0; i < kCandidates; ++i) gCandidates[i].code = i < kMouseButtons ? kMouseNames[i].code : KeyFromSplName(CandidateName(i));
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
    }
    TakeNotes();
    Summary("stopped");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SnsClawInstant", .version = MOD_VERSION, .splDll = "SnsClawInstant.dll",
    .titleEn = "SnS Clutch Claw Instant Uppercut", .titleJa = "クラッチクローの昇竜をすぐ出す",
    .aboutEn = "Use the Clutch Claw while evading to start the uppercut at once.",
    .aboutJa = "回避の最中にクラッチクローを使うと、すぐ昇竜が出ます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
