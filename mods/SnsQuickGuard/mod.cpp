// SnS Quick Guard (SnsQuickGuard), the version for Stracker's Loader.
//
// Sword & Shield: pressing guard during an attack, a roll, a landing and similar actions starts the normal guard start action (3:75) at once,
// so the timing of Offensive Guard can be used in the middle of a combo. Letting go skips the motion that lowers the shield (3:77, about
// 0.27 s): the idle stance (3:0) is asked for instead. Only the action of the own hunter is changed, with the game's own function for that
// (exe+0x269CE0).
//
// The game often answers the release with its own request for 3:77 in the same frame, and the last request of a frame wins. So the idle stance
// is asked for again in the next frames, until it is the action that runs (ReleaseRetryFrames). A release during the guard start or while the
// hunter is pushed back by a guarded hit waits until that action is over, as in the unmodded game.
//
// The same function is hooked, but only to look: CancelAfterBurstShot must know what was asked for just before, and LogActions writes it down.
//
// The mod does not know the game's own key settings. What counts as guard is in GuardButtons, GuardKeys and GuardMouseButtons.
#include "../../base/lwy_game.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using std::uint64_t;

constexpr int kSwordAndShield = 1;
constexpr int kSearchAgainFrames = 600, kSearchAgainTimes = 5;       // the lists of actions may not be ready right after loading
constexpr double kLongestWait = 3;                                   // for the end of the guard start (it takes about 0.6 s)
constexpr double kLookFor = 0.5;                                     // for the log: a guard that was asked for should begin within this time

char gButtonText[1024] = "R2", gKeyText[1024] = "", gMouseText[1024] = "XButton2", gGuardText[64] = "auto";
char gCancelText[1024] = "3:5, 3:7, 3:12, 3:18-22, 3:25-28, 3:34-40, 3:70-74, 3:77, 3:79-91, 3:94-95, 3:98, 3:102, 3:107, 3:110, "
                          "3:124-128, 3:133-134";
char gFromText[1024] = "3:75-78", gIdleText[64] = "3:0", gAfterText[1024] = "3:35-40";

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "QuickRelease", .flags = kMenuOnly, .en = "Quick release", .ja = "すぐ解く",
     .helpEn = "The guard ends the moment you let go of the button, even while it is still starting.",
     .helpJa = "ボタンを離した瞬間に、構え始めの途中でもガードを解きます。"},
    {.section = "Settings", .key = "LogActions", .flags = kIniOnly, .value = 0, .en = "Log every action", .ja = "技をすべて記録に書く",
     .helpEn = "Every Sword & Shield action (number and name) and every guard and release of this mod is written to SnsQuickGuard.log."},

    {.section = "Guard", .key = "GuardButtons", .kind = Kind::Text, .flags = kIniOnly, .en = "Controller buttons", .ja = "コントローラーのボタン",
     .helpEn = "Buttons that count as guard: R2, R1, L1 ... (PlayStation names). Empty = no controller. "
               "Set this and the next two to what you use for guard in the game: another button here would start a guard too.",
     .text = gButtonText, .textSize = sizeof gButtonText},
    {.section = "Guard", .key = "GuardKeys", .kind = Kind::Text, .flags = kIniOnly, .en = "Keys", .ja = "キー",
     .helpEn = "Keys that count as guard: LeftShift, LeftControl, C ... Empty = none.", .text = gKeyText, .textSize = sizeof gKeyText},
    {.section = "Guard", .key = "GuardMouseButtons", .kind = Kind::Text, .flags = kIniOnly, .en = "Mouse buttons", .ja = "マウスのボタン",
     .helpEn = "Mouse buttons that count as guard: Left, Right, Middle, XButton1 (back), XButton2 (forward). Empty = none.",
     .text = gMouseText, .textSize = sizeof gMouseText},
    {.section = "Guard", .key = "GuardAction", .kind = Kind::Text, .flags = kIniOnly, .en = "Guard start", .ja = "ガードを始める動き",
     .helpEn = "auto = found by its name (it is 3:75). Or one action of the lists 0 to 3, as list:number.",
     .text = gGuardText, .textSize = sizeof gGuardText},
    {.section = "Guard", .key = "CancelActions", .kind = Kind::Text, .flags = kIniOnly, .en = "Guard from", .ja = "ガードで止められる動き",
     .helpEn = "Actions that guard can cut, as list:number or list:first-last. List 3 is Sword & Shield. "
               "The default has only actions on the ground: drawing, rolls, landings, bouncing off, being pushed back, attacks, lowering the shield.",
     .text = gCancelText, .textSize = sizeof gCancelText},

    {.section = "Release", .key = "ReleaseToIdle", .flags = kIniOnly, .value = 1, .en = "Skip lowering the shield", .ja = "盾を下ろす動きを飛ばす",
     .helpEn = "0 = the shield is lowered as in the unmodded game."},
    {.section = "Release", .key = "ReleaseWaitGuardStart", .flags = kIniOnly, .value = 1, .en = "Play the guard start to its end",
     .ja = "構え始めの動きは最後まで出す", .helpEn = "1 = as in the unmodded game after a short tap. 0 = it is cut too when you let go. "
                                                       "\"Quick release\" in the menu is the opposite of this."},
    {.section = "Release", .key = "ReleaseFrom", .kind = Kind::Text, .flags = kIniOnly, .en = "Release from", .ja = "離したことを見る動き",
     .helpEn = "Actions during which letting go returns you to idle. 3:75-78 are the guard start, guard, guard end and guard walk.",
     .text = gFromText, .textSize = sizeof gFromText},
    {.section = "Release", .key = "ReleaseAction", .kind = Kind::Text, .flags = kIniOnly, .en = "Action after letting go", .ja = "離したあとに移る動き",
     .helpEn = "3:0 is the idle stance. One action of the lists 0 to 3; with anything else the shield is lowered as in the unmodded game.",
     .text = gIdleText, .textSize = sizeof gIdleText},
    {.section = "Release", .key = "ReleaseRetryFrames", .kind = Kind::Int, .flags = kIniOnly, .value = 4, .low = 0, .high = 600,
     .en = "Frames to ask again", .ja = "頼み直すコマ数の上限",
     .helpEn = "In how many more frames the idle stance is asked for when the game asked for something else."},
    {.section = "Release", .key = "ReleaseAfter", .kind = Kind::Text, .flags = kIniOnly, .en = "Release after", .ja = "終わってから解く動き",
     .helpEn = "When you let go during one of these, it plays to its end and only the lowering of the shield after it is skipped. "
               "3:35-40 = being pushed back by a guarded hit.",
     .text = gAfterText, .textSize = sizeof gAfterText},

    {.section = "Slinger", .key = "CancelFromSlinger", .flags = kIniOnly, .value = 0, .en = "Guard from the slinger", .ja = "スリンガーの動きも止める",
     .helpEn = "1 = guard also cuts aiming and shooting the slinger with the weapon drawn (not in the air), burst shots too."},
    {.section = "Slinger", .key = "CancelAfterBurstShot", .flags = kIniOnly, .value = 0, .en = "Guard after a burst shot",
     .ja = "強化撃ちのあとも止める", .helpEn = "1 = guard also cuts a burst shot after BurstShotGuardDelay, and the jump attack that follows it. "
                                              "When the burst shot is cut, the jump attack does not come."},
    {.section = "Slinger", .key = "BurstShotGuardDelay", .kind = Kind::Float, .flags = kIniOnly, .value = 0.3, .low = 0, .high = 99999, .step = 0.05,
     .en = "Seconds before that", .ja = "強化撃ちから止められるまでの秒数",
     .helpEn = "Seconds from the start of the burst shot. If guard stops the shot itself, use a higher number."},
};
enum {
    kEnabled, kQuickRelease, kLogActions, kButtons, kKeys, kMouse, kGuard, kCancel,
    kToIdle, kWaitStart, kFrom, kIdle, kRetryFrames, kAfter, kSlinger, kAfterBurst, kBurstDelay, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

// Guards and releases are written with LogActions as well as with WriteLog.
bool Telling() { return gDetail.load(std::memory_order_relaxed) || gSettings[kLogActions].On(); }

// ---------- actions ----------
bool Same(Action a, Action b) { return a.set == b.set && a.id == b.id; }
bool Is(Action a, int first, int last) { return a.set == 3 && a.id >= first && a.id <= last; }
bool Is(Action a, int id) { return Is(a, id, id); }
bool BurstShot(Action a) { return Is(a, 46, 47); }          // the second one with reloading
bool BurstJump(Action a) { return Is(a, 123); }             // the jump attack that follows a burst shot
bool GuardEnd(Action a) { return Is(a, 77); }               // the shield is lowered
bool OfSlinger(Action a) { return Is(a, 44, 51) || Is(a, 135, 137); }        // weapon drawn; not 3:52, which is in the air

struct List {
    struct { int set, first, last; } at[256] = {};          // no text of 1023 letters has more: the shortest entry is "1:1,"
    int count = 0;
    bool Has(Action a) const {
        for (int i = 0; i < count; ++i)
            if (a.set == at[i].set && a.id >= at[i].first && a.id <= at[i].last) return true;
        return false;
    }
};

struct Name {
    char text[48];
    explicit Name(Action a) {
        if (!ActionName(MainPlayer(), a.set, a.id, text, sizeof text)) std::strcpy(text, "?");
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

// Reads one number with blanks around it and gives the place behind it, null when there is none.
const char* Number(const char* p, int& value) {
    char* behind;
    value = static_cast<int>(std::strtol(p, &behind, 10));
    return behind == p || value < 0 ? nullptr : behind + std::strspn(behind, " \t");
}

// "3:5" or "3:18-22"
void ReadList(const Setting& s, List& list) {
    constexpr int kLongest = 4000;
    list.count = 0;
    EachEntry(s, [&](const char* entry) {
        int set, first = 0, last = 0;
        const char* p = Number(entry, set);
        p = p && *p == ':' ? Number(p + 1, first) : nullptr;
        if (p && *p == '-') p = Number(p + 1, last);
        else last = first;
        if (!p || *p || last < first || last - first > kLongest) Log("ignored a bad entry in %s: %s", s.key, entry);
        else if (list.count < static_cast<int>(std::size(list.at))) list.at[list.count++] = {set, first, last};
    });
}

// One action. The game's function does not check the number of the list, so only 0 to 3 may go there.
bool ReadAction(const Setting& s, Action& a) {
    Action read;
    const char* p = Number(s.text, read.set);
    p = p && *p == ':' ? Number(p + 1, read.id) : nullptr;
    const bool good = p && !*p && read.set <= 3;
    a = good ? read : Action{};
    return good;
}

// ---------- the guard input ----------
struct Key { const char* name; int code; };
constexpr Key kMouseNames[] = {{"Left", VK_LBUTTON}, {"Right", VK_RBUTTON}, {"Middle", VK_MBUTTON},
                               {"XButton1", VK_XBUTTON1}, {"XButton2", VK_XBUTTON2}};

int MouseCode(const char* name) {
    for (const Key& k : kMouseNames) if (!_stricmp(name, k.name)) return k.code;
    return 0;
}

struct Codes {
    std::uint8_t at[256] = {};
    int count = 0;
    void Add(int code) {
        for (int i = 0; i < count; ++i) if (at[i] == code) return;
        at[count++] = static_cast<std::uint8_t>(code);
    }
};
std::uint32_t gButtons;          // of the controller
Codes gKeys, gMouse;
bool gMouseDown[8];              // by code; the mouse buttons have 1 to 6
bool gWasHeld;                   // some guard input was held in the last frame that counted

void ReadCodes(const Setting& s, Codes& codes, int (*code)(const char*)) {
    codes.count = 0;
    EachEntry(s, [&](const char* entry) {
        if (const int c = code(entry)) codes.Add(c);
        else Log("%s in %s is not known", entry, s.key);
    });
}

struct Input { bool pressed = false, held = false, released = false; };

// As in the C# version: controller and keys from the game's tables, which are those of the frame before; mouse buttons from Windows, as they
// are now, so a press is seen before the game's own update sees it.
Input LookAtGuard() {
    Input in;
    const bool front = GameInFront(), menu = MenuIsOpen();
    for (int i = 0; i < gMouse.count; ++i) {
        const int code = gMouse.at[i];
        const bool down = front && (GetAsyncKeyState(code) & 0x8000) != 0;
        // A button that is still held when the menu closes was not pressed for the guard, so the menu only hides it.
        in.pressed |= down && !gMouseDown[code] && !menu;
        in.held |= down && !menu;
        gMouseDown[code] = down;
    }
    for (int i = 0; i < gKeys.count; ++i) {              // every key in every frame: some are asked from Windows, see lwy_game.h
        in.pressed |= KeyPressed(gKeys.at[i]);
        in.held |= KeyDown(gKeys.at[i]);
    }
    in.pressed |= PadPressed(gButtons);
    in.held |= PadDown(gButtons);

    // Nothing is held while the game is not in front, but that is no letting go.
    const bool counts = front || !gMouse.count;
    in.released = gWasHeld && !in.held && counts;
    if (in.held || counts) gWasHeld = in.held;
    return in;
}

// ---------- what is asked for ----------
// The hook runs whenever something asks for an action, perhaps in another thread than Tick(). What is between here and OnStartAction is only
// used under gTurn.
SRWLOCK gTurn = SRWLOCK_INIT;
struct Turn {
    Turn() { AcquireSRWLockExclusive(&gTurn); }
    ~Turn() { ReleaseSRWLockExclusive(&gTurn); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};
bool gBurst;                     // the last request was a burst shot, or the jump attack straight after one
double gBurstSince;              // the request for the burst shot
Action gAsked[64];               // for LogActions; Tick() writes them down
int gAskedCount;

std::atomic<bool> gWorks{false}, gKeepAsked{false};
bool (*gStartAction)(uint64_t controller, const std::int32_t* setAndId);

bool OnStartAction(uint64_t controller, const std::int32_t* setAndId) {
    const uint64_t unit = gWorks.load(std::memory_order_relaxed) ? MainPlayer() : 0;
    if (unit && controller == unit + addr::Hunter::kActions && WeaponType(WeaponOf(unit)) == kSwordAndShield) {
        const Action action{setAndId[0], setAndId[1]};
        Turn turn;
        if (BurstShot(action)) {
            gBurst = true;
            gBurstSince = Seconds();
        } else if (!BurstJump(action)) {
            gBurst = false;
        }
        if (gKeepAsked.load(std::memory_order_relaxed) && gAskedCount < static_cast<int>(std::size(gAsked))) gAsked[gAskedCount++] = action;
    }
    return gStartAction(controller, setAndId);
}

void WriteAsked() {
    Action asked[std::size(gAsked)];
    int count;
    {
        Turn turn;
        count = gAskedCount;
        for (int i = 0; i < count; ++i) asked[i] = gAsked[i];
        gAskedCount = 0;
    }
    for (int i = 0; i < count; ++i) Log("action %d:%d %s", asked[i].set, asked[i].id, Name(asked[i]).text);
}

// ---------- the guard ----------
// Everything from here on is only used by the game thread.
List gCancelList, gFromList, gAfterList;
Action gGuard, gIdle;            // set -1 = not known
bool gGuardFixed;                // given in the ini, not searched for
bool gSearched;                  // for the weapon in use
int gSearchAgain, gSearchFrames;

struct {                         // for the log: the last guard that was asked for
    bool open = false;
    double since = 0;
    int frames = 0;
} gLook;
int gGuards, gBegan, gReleases, gApplied, gStopped;

// The first action with "guard" and "start" in its name: the list of the weapon (3), then the common ones.
Action FindGuard(uint64_t player) {
    for (int set : {3, 1, 2}) {
        const uint64_t list = player + addr::Hunter::kActions + addr::Actions::kLists + static_cast<unsigned>(set * addr::Actions::kListSize);
        int count;
        if (!Read(list + addr::Actions::kListCount, count) || count > 4000) continue;
        for (int id = 0; id < count; ++id) {
            char name[128];
            if (!ActionName(player, set, id, name, sizeof name)) continue;
            _strlwr_s(name);
            if (std::strstr(name, "guard") && std::strstr(name, "start")) return {set, id};
        }
    }
    return {};
}

void Search(uint64_t player) {
    if (gGuardFixed) return;
    const Action found = FindGuard(player);
    if (found.set < 0) {                                 // the one from before is kept: Sword & Shield always has the same list
        if (gGuard.set < 0) Log("the guard start was not found by its name; it can be set in the ini file (GuardAction=3:75)");
        return;
    }
    if (!Same(found, gGuard)) Log("guard start: %d:%d %s", found.set, found.id, Name(found).text);
    gGuard = found;
}

void SearchWhenNeeded(uint64_t player) {
    if (!gSearched) {
        gSearched = true;
        gSearchAgain = gSearchFrames = 0;
        Search(player);
    } else if (gGuard.set < 0 && gSearchAgain < kSearchAgainTimes && ++gSearchFrames > kSearchAgainFrames) {
        ++gSearchAgain;
        gSearchFrames = 0;
        Search(player);
    }
}

bool MayCancel(Action now) {
    if (gCancelList.Has(now) || (gSettings[kSlinger].On() && OfSlinger(now))) return true;
    if (!gSettings[kAfterBurst].On() || (!BurstShot(now) && !BurstJump(now))) return false;
    Turn turn;
    return gBurst && (BurstJump(now) || Seconds() - gBurstSince >= gSettings[kBurstDelay].value);
}

void StartGuard(uint64_t player, Action now) {
    if (gGuard.set < 0 || Same(now, gGuard) || !MayCancel(now)) return;
    const bool taken = StartAction(player, gGuard.set, gGuard.id);
    if (Telling()) Log("guard from %d:%d %s%s", now.set, now.id, Name(now).text, taken ? "" : ": REFUSED");
    if (!taken) return;
    ++gGuards;
    gLook = {.open = true, .since = Seconds()};
}

// For the log: the game takes the guard with the hunter's next step.
void LookForGuard(uint64_t player) {
    Action now;
    if (!gLook.open || !CurrentAction(player, now)) return;
    ++gLook.frames;
    const double after = Seconds() - gLook.since;
    if (Same(now, gGuard)) {
        ++gBegan;
        if (Telling()) Log("  the guard began %d frames (%.3f s) after that", gLook.frames, after);
    } else if (after < kLookFor) {
        return;
    } else if (Telling()) {
        Log("  the guard did not begin; now %d:%d %s", now.set, now.id, Name(now).text);
    }
    gLook.open = false;
}

// ---------- letting go ----------
struct {                         // from the moment of letting go until the idle stance runs, or something else does
    bool open = false;
    int requests = 0, frames = 0;
    double since = 0;
    bool waiting = false;        // for the end of this action
    Action waitFor = {};
    double waitSince = 0;
} gRelease;

void StopRelease(const char* why, Action action = {}) {
    if (!gRelease.open) return;
    gRelease.open = false;
    ++gStopped;
    if (!Telling()) return;
    char which[80] = "";
    if (action.set >= 0) std::snprintf(which, sizeof which, " %d:%d %s", action.set, action.id, Name(action).text);
    Log("  release stopped after %d frames, %d requests: %s%s", gRelease.frames, gRelease.requests, why, which);
}

// One frame of it.
void StepRelease(uint64_t player, Action now) {
    if (!gRelease.open) return;
    if (!gSettings[kToIdle].On() || gIdle.set < 0) {
        StopRelease("switched off");
        return;
    }
    if (Same(now, gIdle)) {
        gRelease.open = false;
        ++gApplied;
        if (Telling()) Log("  released: idle after %d frames (%.3f s), %d requests", gRelease.frames, Seconds() - gRelease.since, gRelease.requests);
        return;
    }
    // 3:77 always belongs to it, whatever ReleaseFrom says: that is the motion to skip
    if (!gFromList.Has(now) && !GuardEnd(now) && !gAfterList.Has(now)) {
        StopRelease("another action runs,", now);         // a dodge, a hit, or the idle stance that has already turned into walking
        return;
    }
    ++gRelease.frames;

    const bool starting = gSettings[kWaitStart].On() && gGuard.set >= 0 && Same(now, gGuard);
    if (starting || gAfterList.Has(now)) {
        // It ends as in the unmodded game, and nothing is asked for meanwhile. What the game starts after it is cut then.
        if (!gRelease.waiting || !Same(now, gRelease.waitFor)) {
            gRelease.waiting = true;
            gRelease.waitFor = now;
            gRelease.waitSince = Seconds();
        }
        gRelease.requests = 0;
        if (Seconds() - gRelease.waitSince > kLongestWait) StopRelease("it did not end,", now);
        return;
    }
    gRelease.waiting = false;

    Action next;
    if (QueuedAction(player, next)) {
        if (Same(next, gIdle)) return;                   // starts with the hunter's next step
        if (!GuardEnd(next)) {                           // of the game or another mod: not replaced
            StopRelease("another action was asked for,", next);
            return;
        }
    }
    if (gRelease.requests >= 1 + gSettings[kRetryFrames].I()) {
        StopRelease("gave up, still", now);
        return;
    }
    ++gRelease.requests;                                 // a refused one counts too
    StartAction(player, gIdle.set, gIdle.id);
}

void StartRelease(uint64_t player, Action now) {
    if (!gSettings[kToIdle].On() || gIdle.set < 0 || Same(now, gIdle) || (!gFromList.Has(now) && !gAfterList.Has(now))) return;
    gRelease = {.open = true, .since = Seconds()};
    ++gReleases;
    if (Telling()) Log("release from %d:%d %s", now.set, now.id, Name(now).text);
    StepRelease(player, now);
}

// ---------- every frame ----------
void Play(uint64_t player) {
    SearchWhenNeeded(player);
    const Input in = LookAtGuard();
    if (in.held) StopRelease(in.pressed ? "guard was pressed again" : "guard is held again");
    Action now;
    if ((!in.pressed && !in.released && !gRelease.open) || !CurrentAction(player, now)) return;
    if (in.released) StartRelease(player, now);
    else if (in.pressed) StartGuard(player, now);
    else StepRelease(player, now);
}

void Summary(const char* when) {
    Detail("%s: %d guards started (%d seen beginning), %d releases (%d ended in the idle stance, %d stopped)", when, gGuards, gBegan, gReleases,
           gApplied, gStopped);
}

QuestWatch gQuest;
WeaponWatch gWeapon;

void Tick() {
    WriteAsked();
    const uint64_t player = MainPlayer();
    bool left = false, other = gWeapon.Poll(player);
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        left |= e == QuestEvent::Left;
        other |= e == QuestEvent::Left || e == QuestEvent::Entered;
    }
    if (other) {
        gSearched = false;
        gLook.open = false;
        StopRelease("another weapon, or a quest began or ended");
        Turn turn;
        gBurst = false;
    }
    if (left) Summary("quest left");
    if (!player || WeaponType(WeaponOf(player)) != kSwordAndShield) return;
    LookForGuard(player);
    if (gSettings[kEnabled].On()) Play(player);
}

// "Quick release" is only in the menu. The ini file has ReleaseWaitGuardStart, as the C# version, which says the opposite.
void SetQuickRelease() {
    static double known = -1;    // of ReleaseWaitGuardStart
    Setting &quick = gSettings[kQuickRelease], &wait = gSettings[kWaitStart];
    const bool on = quick.On(), same = on == wait.On();  // read once: the menu may change it in this moment, on another thread
    if (same && wait.value == known) {                   // the box in the menu was clicked
        wait.value = !on;
        SettingChanged();
    } else if (same) {
        quick.value = !wait.On();
    }
    known = wait.value;
}

// true when the text is another one than at the last call
bool IsNew(int which) {
    static char known[kSettingCount][1024];
    static bool seen[kSettingCount];
    if (seen[which] && !std::strcmp(known[which], gSettings[which].text)) return false;
    seen[which] = true;
    std::snprintf(known[which], sizeof known[which], "%s", gSettings[which].text);
    return true;
}

void Changed() {
    SetQuickRelease();
    gKeepAsked = gSettings[kLogActions].On();
    if (IsNew(kButtons)) gButtons = PadFromNames(gButtonText);
    if (IsNew(kKeys)) ReadCodes(gSettings[kKeys], gKeys, KeyFromSplName);
    if (IsNew(kMouse)) {
        ReadCodes(gSettings[kMouse], gMouse, MouseCode);
        std::memset(gMouseDown, 0, sizeof gMouseDown);
    }
    if (IsNew(kCancel)) ReadList(gSettings[kCancel], gCancelList);
    if (IsNew(kFrom)) ReadList(gSettings[kFrom], gFromList);
    if (IsNew(kAfter)) ReadList(gSettings[kAfter], gAfterList);
    if (IsNew(kGuard)) {
        const bool search = !_stricmp(gGuardText, "auto");
        gGuardFixed = ReadAction(gSettings[kGuard], gGuard);
        gSearched = false;
        if (!gGuardFixed && !search) Log("GuardAction \"%s\" is not one action of the lists 0 to 3; it is searched for by its name", gGuardText);
    }
    if (IsNew(kIdle) && !ReadAction(gSettings[kIdle], gIdle))
        Log("ReleaseAction \"%s\" is not one action of the lists 0 to 3; the shield is lowered as in the unmodded game", gIdleText);
}

bool Start() {
    if (!GameCode(addr::kStartAction, "starting an action")) return false;
    HookRequest hook{SpotOf(addr::kStartAction, 7), reinterpret_cast<void*>(&OnStartAction), reinterpret_cast<void**>(&gStartAction),
                     "start of an action", HookState::Busy};
    if (!InstallHooks(&hook, 1)) Log("only CancelAfterBurstShot and LogActions need this hook: these two do nothing, everything else works");
    gWorks = true;
    return true;
}

void Stop() {
    gWorks = false;
    gRelease.open = false;
    Summary("stopped");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SnsQuickGuard", .version = MOD_VERSION, .splDll = "SnsQuickGuard.dll",
    .titleEn = "SnS Quick Guard", .titleJa = "片手剣のすぐガード",
    .aboutEn = "Guard at once, even in the middle of a Sword & Shield attack.",
    .aboutJa = "片手剣の攻撃の途中でも、すぐガードできます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .changedWhileOff = true};
