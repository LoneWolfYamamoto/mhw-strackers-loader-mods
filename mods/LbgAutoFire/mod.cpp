// Bowgun Auto Fire (LbgAutoFire), the version for Stracker's Loader.
//
// Hold the fire button with a Light or Heavy Bowgun: it goes on shooting, and reloads by itself when the magazine is empty.
//
// How it works
//   The game sets the command "fire" only for the one frame in which the button goes down, and another bit as long as it is held. Two functions
//   of the game ask for "fire": the one that decides whether a shot begins, and the one that decides whether a reload begins (with an empty
//   magazine, "fire" means reload). Both are hooked. While the button is held, and only for the time of that one question, the bit "fire" is set
//   too and then taken back. Everything else is the game's: when the motion lets the next shot in, the recoil, the ammo, the damage.
//   Only a hold that began with a press the game took goes on: after a menu closes with the button down, the game drops that press on purpose.
//   Keyboard, mouse and controller all come together in one word of buttons before that, so "fire" and "held" are the same two bits for all.
//   Other mods (Better Input Detection) set "fire" as long as the button is held. Then the game goes on by itself, and for the ammo that is
//   switched off here the bit is taken away for the question once the press has had its shot.
//
// What it leaves alone
//   Every weapon but the bowguns; other hunters; a short press; special ammo (it has a command of its own); ammo of a kind that is switched
//   off (cluster, wyvern and support ammo at first): those stay at one shot per press.
//   Heavy Bowgun: while its special ammo is in, nothing is touched, and a hold from that time does not go on with the ordinary ammo afterwards.
//   A press after its last round, while the motion of its end still runs, is one for the ordinary ammo.
//
// With other hunters it works the same. The shots are ordinary shots.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "LbgAutoFire"
#define TITLE_EN "Bowgun Auto Fire"
#define TITLE_JA "ボウガンの自動射撃"

#include "../../base/lwy_game.h"

#include <algorithm>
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

// ---------- the settings ----------
void ShowState(char* to, int size, bool ja);

#define AMMO(name, on, english, japanese, ...) \
    {.section = "Ammo", .key = name, .value = on, .en = english, .ja = japanese __VA_OPT__(,) __VA_ARGS__}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = ShowState},
    {.section = "Settings", .key = "AutoReload", .value = 1, .en = "Reload by itself", .ja = "自動で装填する",
     .helpEn = "When the magazine is empty and you still hold the button.", .helpJa = "弾倉が空になっても、押したままなら装填して続けます。"},
    {.section = "Settings", .key = "HeavyBowgun", .value = 1, .en = "Heavy Bowgun too", .ja = "ヘビィボウガンも",
     .helpEn = "With the same ammo as below. Special ammo stays as it is.", .helpJa = "弾の種類は、下の設定と同じです。特殊弾は変わりません。"},

    {.section = "Ammo", .kind = Kind::Heading, .flags = kOpen, .en = "Ammo that keeps firing (the rest: one shot per press)",
     .ja = "撃ち続ける弾（ほかは、押すたびに 1 発）"},
    AMMO("Normal", 1, "Normal", "通常弾"),
    AMMO("Pierce", 1, "Pierce", "貫通弾"),
    AMMO("Spread", 1, "Spread", "散弾"),
    AMMO("Sticky", 1, "Sticky", "徹甲榴弾"),
    AMMO("Slicing", 1, "Slicing", "斬裂弾"),
    AMMO("Element", 1, "Elemental", "属性弾"),
    AMMO("Status", 1, "Status", "状態異常弾", .helpEn = "Poison, paralysis, sleep, exhaust.", .helpJa = "毒、麻痺、睡眠、減気です。"),
    AMMO("Cluster", 0, "Cluster, wyvern", "拡散弾・竜撃弾"),
    AMMO("Support", 0, "Support", "補助の弾", .helpEn = "Recover, demon, armor, tranq.", .helpJa = "回復、鬼人、硬化、捕獲用麻酔弾です。"),
};
enum {
    kEnabled, kStateLine, kAutoReload, kHeavyBowgun, kAmmoHeading,
    kNormalOn, kPierceOn, kSpreadOn, kStickyOn, kSlicingOn, kElementOn, kStatusOn, kClusterOn, kSupportOn, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount && kSettingCount <= 32);

std::atomic<u32> gOn;                                // one bit per setting: the game may ask its questions on another thread
bool On(int setting) { return gOn.load(std::memory_order_relaxed) >> setting & 1; }

void Changed() {
    u32 on = 0;
    for (int i = 0; i < kSettingCount; ++i) on |= static_cast<u32>(gSettings[i].kind == Kind::Bool && gSettings[i].On()) << i;
    gOn.store(on, std::memory_order_relaxed);
}

// ---------- the kinds of ammo ----------
struct Group { const char* name; int setting; };     // setting -1: never goes on
constexpr Group kNoGroup{"None", -1}, kNormal{"Normal", kNormalOn}, kPierce{"Pierce", kPierceOn}, kSpread{"Spread", kSpreadOn},
    kCluster{"Cluster", kClusterOn}, kSticky{"Sticky", kStickyOn}, kSlicing{"Slicing", kSlicingOn}, kElement{"Element", kElementOn},
    kStatus{"Status", kStatusOn}, kSupport{"Support", kSupportOn}, kSpecial{"Special", -1};      // the last one: a Heavy Bowgun's wyvernheart and so on
constexpr int kAmmoKinds = 41;

const Group& GroupOf(int ammo) {                     // the numbers of the game's ammo table (exe+0x33D8340)
    return ammo < 0 || ammo >= kAmmoKinds ? kNoGroup : ammo <= 2 ? kNormal : ammo <= 5 ? kPierce : ammo <= 8 ? kSpread : ammo <= 12 ? kCluster :
           ammo <= 15 ? kSticky : ammo == 16 ? kSlicing : ammo <= 21 ? kElement : ammo <= 29 ? kStatus : ammo <= 36 ? kSupport : kSpecial;
}
bool Chosen(int ammo) {
    const int setting = GroupOf(ammo).setting;
    return setting >= 0 && On(setting);
}

// ---------- the game's data ----------
// The question: the hunter, and the object with his commands. In that one: the hunter again, and the words with one bit per command
constexpr u64 kQuestionHunter = 0x10, kQuestionCommands = 0x20, kQuestionNot = 0x30;
constexpr u64 kCommandsHunter = 0x30, kHeldTime = 0x104, kCommandWord = 0x780, kKeptPress = 0x7C0, kKeptPress2 = 0x820;
constexpr u64 kControl = 0x14F8, kControlCommands = 0x10;                    // the hunter's control object, and the commands in it
constexpr u32 kFire = 1 << 0, kHeld = 1 << 1;
// The hunter's weapon. Both bowguns keep their ammo at the same places
constexpr u64 kWeapon = 0x76B0, kAlive = 0x0C, kOwner = 0x9B0, kType = 0x9F8, kAmmo = 0x27C8;
constexpr u64 kSpecialMode = 0x2350, kSpecialKind = 0x2354, kHeartLeft = 0x2358, kSnipeLeft = 0x235C;
constexpr u64 kSlots = 0x23A0, kSlotSize = 0x18, kLoaded = 0x08, kCarried = 0x0C, kMagazine = 0x10;
constexpr int kHeavy = 12, kLight = 13, kNoAmmo = 0xFF;

// The weapon in the hands or on the back. For other weapons only the type is filled in.
// special: a Heavy Bowgun with its special ammo in (wyvernheart, wyvernsnipe). left: how much of it is left. With nothing left it stays in until
// the motion of its end is over (0.6 s for wyvernheart in a play log).
struct Gun {
    int type = 0, ammo = 0, loaded = 0, size = 0, carried = 0;
    bool special = false;
    float left = 0;
    bool Used() const { return special && left <= 0; }
    bool Bowgun() const { return type == kLight || type == kHeavy; }
    const char* Name() const { return type == kHeavy ? "Heavy" : "Light"; }
};

bool ReadGun(u64 hunter, Gun& to) {                  // false when there is none, or it is not his
    to = {};
    Gun g;
    u64 weapon, owner;
    u8 alive, mode = 0;
    if (!hunter || !Read(hunter + kWeapon, weapon) || !weapon || !Read(weapon + kAlive, alive) || !(alive & 0xE)) return false;
    if (!Read(weapon + kOwner, owner) || owner != hunter || !Read(weapon + kType, g.type)) return false;
    if (!g.Bowgun()) {
        g.ammo = kNoAmmo;
        to = g;
        return true;
    }
    if (!Read(weapon + kAmmo, g.ammo) || (g.type == kHeavy && !Read(weapon + kSpecialMode, mode))) return false;
    if (g.ammo >= 0 && g.ammo < kAmmoKinds) {
        const u64 slot = weapon + kSlots + static_cast<u64>(g.ammo) * kSlotSize;
        if (!Read(slot + kLoaded, g.loaded) || !Read(slot + kMagazine, g.size) || !Read(slot + kCarried, g.carried)) return false;
    }
    g.special = g.type == kHeavy && (mode || &GroupOf(g.ammo) == &kSpecial);
    if (g.special) {                                 // the same look as the game's own (exe+0x214B8F0): wyvernheart (kind 1) has a float, the others an int
        int kind, rounds;
        if (!Read(weapon + kSpecialKind, kind)) return false;
        if (kind == 1) {
            if (!Read(weapon + kHeartLeft, g.left)) return false;
        } else {
            if (!Read(weapon + kSnipeLeft, rounds)) return false;
            g.left = static_cast<float>(rounds);
        }
    }
    to = g;
    return true;
}

bool Wanted(const Gun& gun) { return gun.type == kLight || (gun.type == kHeavy && On(kHeavyBowgun)); }

// ---------- the commands. "at" is always the place of the word with the bits "fire" and "held" ----------
// Of this question, when it is this hunter's. False for every other one, and for the kind that asks "is it NOT pressed": the bit would turn that
// answer around.
bool CommandsOf(u64 question, u64 hunter, u64& at, u32& word) {
    u64 asks, commands, whose;
    u8 turned;
    if (!Read(question + kQuestionHunter, asks) || asks != hunter || !Read(question + kQuestionCommands, commands) || commands & 7) return false;
    if (!Read(question + kQuestionNot, turned) || turned) return false;
    if (!Read(commands + kCommandsHunter, whose) || whose != hunter || !Read(commands + kCommandWord, word)) return false;
    at = commands + kCommandWord;
    return true;
}
u64 WordOf(u64 hunter) {                             // where this hunter's commands stand, or 0
    u64 control;
    return hunter && Read(hunter + kControl, control) && control && !(control & 7) ? control + kControlCommands + kCommandWord : 0;
}
bool WordAt(u64 at, u64 hunter, u32& word) {         // false when it is not this hunter's (any more)
    u64 whose;
    return at && hunter && Read(at - kCommandWord + kCommandsHunter, whose) && whose == hunter && Read(at, word);
}
// The frame in which the button really went down: the time it is held starts at 0 there. A repeat by another mod sets the same bit later.
bool JustPressed(u64 at) {
    float held;
    return Read(at - kCommandWord + kHeldTime, held) && held == 0;
}
// The game keeps a press that came a little too early, and answers yes to it by itself.
bool PressKept(u64 at) {
    u32 a, b;
    return Read(at - kCommandWord + kKeptPress, a) && Read(at - kCommandWord + kKeptPress2, b) && (a | b) & kFire;
}
bool Writable(u64 address, std::size_t size) {
    constexpr DWORD kCanWrite = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    for (u64 at = address, end = address + size; at < end;) {
        MEMORY_BASIC_INFORMATION m;
        if (address < 0x10000 || !VirtualQuery(reinterpret_cast<const void*>(at), &m, sizeof m) || m.State != MEM_COMMIT ||
            m.Protect & (PAGE_GUARD | PAGE_NOACCESS) || !(m.Protect & kCanWrite))
            return false;
        at = reinterpret_cast<u64>(m.BaseAddress) + m.RegionSize;
    }
    return true;
}

// ---------- counts for the summary in the log, in the order of their names ----------
bool LogOn() { return gDetail.load(std::memory_order_relaxed); }

enum Count { kKept, kOther, kHeldBack, kSinceSpecial, kSpecialLeft, kNoPress, kNoReload, kOneShot, kNotNow, kYes, kYesByOther, kNotWritable, kNoGun, kTooLong, kCounts };
constexpr const char* kCountNames[kCounts] = {
    "a press that the game has kept", "a question of another hunter, or of another kind", "another mod's repeat held back",
    "held since the special ammo was in", "held, but special ammo is left to the game", "held, but the hold did not begin with a press (a menu was closed)",
    "held, but the reload is not wanted", "held, but this ammo is one shot per press", "held: the game said not now", "held: the game said yes",
    "held: the game said yes, by another mod's repeat", "the commands can not be written", "the gun can not be read", "too long since the last frame"};
std::atomic<int> gCounts[kCounts];
void Add(Count what) { if (LogOn()) ++gCounts[what]; }

struct Line {                                        // a line of the log in parts
    char s[1600] = {};
    int length = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(s + length, sizeof s - static_cast<std::size_t>(length), format, args);
        va_end(args);
        length = std::min(length + std::max(n, 0), static_cast<int>(sizeof s) - 1);
    }
    void Counts(const char* format, const char* between) {       // of those that are not 0
        const int start = length;
        for (int i = 0; i < kCounts; ++i)
            if (const int n = gCounts[i]) {
                if (length != start) Add("%s", between);
                char one[120];
                std::snprintf(one, sizeof one, format, kCountNames[i], n);
                Add("%s", one);
            }
    }
};

// ---------- the hold: how the button went down, and whether that press has had its shot (or reload) already ----------
// Looked at in every frame and at every question, perhaps on different threads at the same time: each of these is a value of its own
std::atomic<u64> gTarget;                            // the own hunter while he has a bowgun and the mod may work, else 0
std::atomic<double> gLastTick{-100};
std::atomic<int> gTick;                              // counts the frames
std::atomic<bool> gPressed;                          // this hold began with a press that the game took
std::atomic<bool> gSpecial;                          // a Heavy Bowgun's special ammo was in, with rounds, during this hold: it does not go on with other ammo
std::atomic<bool> gFresh;                            // the last look was at the very frame of a press
std::atomic<int> gSpentAt{-1};                       // the frame in which the game said yes for the first time in this hold; -1 = not yet
std::atomic<u64> gCommandsAt;                        // where his commands stood at the last question
std::atomic<u64> gWritable;                          // a place that was found writable

void Follow(u32 word, u64 at) {
    const bool fresh = (word & (kFire | kHeld)) == (kFire | kHeld) && JustPressed(at);
    if (!(word & kHeld)) {
        gPressed = gSpecial = false;
        gSpentAt = -1;
    } else if (fresh && (!gPressed || (gSpecial && !gFresh))) {  // the press that shot the last special round is not a new one at the next look
        gPressed = true;
        gSpecial = false;
    }
    gFresh = fresh;
}

// ---------- the two questions of the game: does a shot begin, does a reload begin ----------
// Both bowguns ask the same two. A question is an object; the answer is a number, -1 = no.
struct Asked {                                       // own: a question of the own hunter. held: it was answered for the held button, not for a press
    bool own = false, held = false, shot = false;
    int answer = 0, ammo = 0, loaded = 0, size = 0, carried = 0;
    double time = 0;
};
constexpr int kMostNotes = 200;
SRWLOCK gNoteLock = SRWLOCK_INIT;
Asked gNotes[kMostNotes];                            // answers for the log: a question must not write to a file, the next frame does
int gNoteCount;
std::atomic<double> gYesShot{-100}, gYesReload{-100};            // when the game last said yes because of the held button
std::atomic<bool> gByOther;                          // and whether another mod's repeat did it

enum class Do { Nothing, Set, Take };                // what is done to the bit "fire" for the time of one question

Do Judge(u64 question, bool shot, Asked& asked, u64& at) {
    const u64 hunter = gTarget;
    if (!hunter) return Do::Nothing;
    if (Seconds() - gLastTick > 1) return Add(kTooLong), Do::Nothing;
    u32 word;
    if (!CommandsOf(question, hunter, at, word)) return Add(kOther), Do::Nothing;
    gCommandsAt = at;
    Follow(word, at);
    if (!(word & kHeld)) {
        asked.own = true;
        return Do::Nothing;
    }
    Gun gun;
    if (!ReadGun(hunter, gun) || !Wanted(gun)) return Add(kNoGun), Do::Nothing;
    if (gun.special) {
        if (!gun.Used()) gSpecial = true;
        return Add(kSpecialLeft), Do::Nothing;
    }
    const int spent = gSpentAt;
    const bool fire = word & kFire, used = gSpecial || (spent != -1 && spent != gTick);
    asked = {true, false, shot, 0, gun.ammo, gun.loaded, gun.size, gun.carried, Seconds()};
    if (fire && gPressed && !used) return Do::Nothing;                       // a press, or one that still waits for its shot
    if (!fire && PressKept(at)) return Add(kKept), Do::Nothing;
    if (shot ? gun.loaded <= 0 : gun.loaded > 0) return Do::Nothing;         // the other question is the one that counts
    const bool goesOn = Chosen(gun.ammo) && (shot || On(kAutoReload));
    if (fire && goesOn) {                            // another mod's repeat does it already
        asked.held = true;
        return Do::Nothing;
    }
    if (!fire && !goesOn) return Add(shot ? kOneShot : kNoReload), Do::Nothing;
    if (!fire && !gPressed) return Add(kNoPress), Do::Nothing;
    if (!fire && gSpecial) return Add(kSinceSpecial), Do::Nothing;
    if (at & 3 || (at != gWritable && !Writable(at, 4))) return Add(kNotWritable), Do::Nothing;
    gWritable = at;
    if (fire) return Add(kHeldBack), Do::Take;
    asked.held = true;
    return Do::Set;
}

// The game has answered. It asks more than once for one shot, so shots are counted from the magazine (see Magazine).
void Answered(Asked& a, Do what) {
    if (a.answer != -1) {
        int none = -1;
        gSpentAt.compare_exchange_strong(none, gTick);
    }
    if (!a.held) return;
    Add(a.answer == -1 ? kNotNow : what == Do::Set ? kYes : kYesByOther);
    if (a.answer == -1) return;
    gByOther = what != Do::Set;
    const double before = (a.shot ? gYesShot : gYesReload).exchange(a.time);
    if (a.time - before < 0.05 || !LogOn()) return;
    AcquireSRWLockExclusive(&gNoteLock);
    if (gNoteCount < kMostNotes) gNotes[gNoteCount++] = a;
    ReleaseSRWLockExclusive(&gNoteLock);
}

// The game's function is called exactly once, with its own argument, and the bit is always put back. The game changes other bits of the word, so it
// is only changed with single atomic instructions.
using AskFn = i32 (*)(u64 question);
AskFn gGameShoot, gGameReload;

i32 Ask(u64 question, AskFn game, bool shot) {
    Asked asked;
    u64 at = 0;
    const Do what = Judge(question, shot, asked, at);
    if (what == Do::Nothing) {
        asked.answer = game(question);
    } else {
        auto* const word = reinterpret_cast<u32*>(at);
        if (what == Do::Set) __atomic_fetch_or(word, kFire, __ATOMIC_SEQ_CST);
        else __atomic_fetch_and(word, ~kFire, __ATOMIC_SEQ_CST);
        asked.answer = game(question);
        if (what == Do::Set) __atomic_fetch_and(word, ~kFire, __ATOMIC_SEQ_CST);
        else __atomic_fetch_or(word, kFire, __ATOMIC_SEQ_CST);
    }
    if (asked.own) Answered(asked, what);
    return asked.answer;
}
i32 OnShoot(u64 question) { return Ask(question, gGameShoot, true); }
i32 OnReload(u64 question) { return Ask(question, gGameReload, false); }

// ---------- the magazine: shots and reloads by holding ----------
int gShots, gReloads, gAllShots, gShotsOf[2], gReloadsOf[2];     // in this quest; all; for each bowgun: Light, Heavy
int gGunType = -1, gAmmo = -1, gLoaded = -1;
double gLastShot;
bool gSaidWaiting;

bool Magazine(const Gun& gun, double now, char (&what)[80]) {    // what happened to the magazine since the last look; false = nothing
    const int heavy = gun.type == kHeavy;
    what[0] = 0;
    if (gun.ammo != gAmmo) {
        std::snprintf(what, sizeof what, "ammo changed");
    } else if (gun.loaded < gLoaded) {
        std::snprintf(what, sizeof what, "SHOT by a press");
        gLastShot = now;
        gSaidWaiting = false;
        if (now - gYesShot < 1) {
            ++gShots;
            ++gAllShots;
            gYesShot = -100;                         // one yes, one shot
            std::snprintf(what, sizeof what, "SHOT by holding, number %d%s", gShots, gByOther ? " (by the other mod's repeat)" : "");
            if (++gShotsOf[heavy] == 5) Detail("STEP 3 ok (%s): five shots while the button was held", gun.Name());
        }
    } else if (gun.loaded > gLoaded) {
        std::snprintf(what, sizeof what, "RELOADED");
        gLastShot = now;
        if (now - gYesReload < 6) {
            ++gReloads;
            gYesReload = -100;
            std::snprintf(what, sizeof what, "RELOADED by holding, number %d%s", gReloads, gByOther ? " (by the other mod's repeat)" : "");
            if (++gReloadsOf[heavy] == 1) Detail("STEP 4 ok (%s): reloaded while the button was held", gun.Name());
        }
    }
    gAmmo = gun.ammo;
    gLoaded = gun.loaded;
    return what[0];
}

// ---------- quest and place: only for the summary in the log ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The
// field starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on
// an expedition.
QuestWatch gQuestWatch;
bool gFirstLook = true, gInQuest, gInField;
int gQuestId = -1, gStage = -1;
double gFieldFrom;

bool IsField(int stage) { return stage >= 101 && stage <= 109; }             // the open regions, 109 = the Guiding Lands

void Summary(const char* why) {
    if (!LogOn()) return;
    Line t;
    t.Add("SUMMARY %s, quest %d | shots by holding %d, reloads by holding %d (Heavy %d and %d) | counts:", why, gQuestId, gShots, gReloads, gShotsOf[1], gReloadsOf[1]);
    const int empty = t.length;
    t.Counts(" [%s]=%d", "");
    Detail("%s%s", t.s, t.length == empty ? " none" : "");
    for (auto& n : gCounts) n = 0;
}

void Begin(int quest, bool field) {
    gQuestId = quest;
    gInQuest = true;
    gInField = field;
    for (auto& n : gCounts) n = 0;
    if (field) Detail("QUEST -1 start (in the field without a quest, stage %d)", gStage);
    else Detail("QUEST %d start", quest);
    gShots = gReloads = gShotsOf[0] = gShotsOf[1] = gReloadsOf[0] = gReloadsOf[1] = 0;
}

void End(const char* why) {
    if (!gInQuest) return;
    gInQuest = gInField = false;
    gFieldFrom = Seconds() + 10;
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
    if (!gInQuest && hunter && IsField(stage) && now >= gFieldFrom && StageLoaded()) Begin(-1, true);
}

// ---------- every frame ----------
bool gLogWasOn, gWasEnabled = true;
double gNextLook;

struct Seen {                                        // what the log has said last
    int type = -1, held = 0, repeats = 0;
    bool wanted = false, repeat = false, special = false, used = false;
    double note = 0, downSince = 0;
} gSeen;

void WriteNotes() {
    static Asked notes[kMostNotes];
    AcquireSRWLockExclusive(&gNoteLock);
    const int count = gNoteCount;
    std::copy(gNotes, gNotes + count, notes);
    gNoteCount = 0;
    ReleaseSRWLockExclusive(&gNoteLock);
    if (!LogOn()) return;
    for (int i = 0; i < count; ++i) {
        const Asked& a = notes[i];
        Detail("YES to a %s by holding: answer %d, ammo %d (%s), loaded %d of %d, carried %d, %.3f s after the one before", a.shot ? "shot" : "reload", a.answer,
               a.ammo, GroupOf(a.ammo).name, a.loaded, a.size, a.carried, gSeen.note == 0 ? 0 : a.time - gSeen.note);
        gSeen.note = a.time;
    }
}

// what: what happened to the magazine, or null. held: the button, -1 = not known
void WriteFrame(bool there, const Gun& gun, bool bowgun, const char* what, int held, double now) {
    const int type = there ? gun.type : -1;
    if (type != gSeen.type || bowgun != gSeen.wanted) {
        gSeen.type = type;
        gSeen.wanted = bowgun;
        if (!there) Detail("WEAPON none");
        else if (bowgun) Detail("WEAPON type %d: a %s Bowgun, STEP 2 ok (%s)", type, gun.Name(), gun.Name());
        else Detail("WEAPON type %d%s", type, type == kHeavy ? ": a Heavy Bowgun, switched off in the settings" : "");
    }
    WriteNotes();
    if (!bowgun) return;
    if (gun.special != gSeen.special) {
        gSeen.special = gun.special;
        gSeen.used = false;
        if (gun.special) {
            Detail("SPECIAL ammo %d is in, %g left: left to the game", gun.ammo, std::nearbyint(static_cast<double>(gun.left) * 100) / 100);
        } else {
            gLastShot = now + 2;                     // the motion back to the ordinary ammo takes 2 s, no "HELD" for that
            Detail("SPECIAL ammo is out: %s", held <= 0 ? "the next press counts again" : gSpecial ? "the button is held from before, only the next press counts" :
                                                          "the button was pressed again after the last round, so it goes on");
        }
    }
    if (gun.Used() != gSeen.used) {
        gSeen.used = gun.Used();
        Detail("SPECIAL ammo %d %s", gun.ammo, gSeen.used ? "is used up: a press from here on counts for the ordinary ammo" : "has rounds again");
    }
    if (what)
        Detail("GUN %s: ammo %d (%s%s), loaded %d of %d, carried %d", what, gun.ammo, GroupOf(gun.ammo).name,
               gun.special ? ", left to the game" : Chosen(gun.ammo) ? "" : ", one shot per press", gun.loaded, gun.size, gun.carried);
    if (held != gSeen.held) {
        gSeen.held = held;
        Detail("BUTTON %s", held < 0 ? "not known (no question of the game yet)" : !held ? "up" : gPressed ? "down" : "down, but not by a press that the game took");
    }
    if (gSeen.repeats == 12 && !gSeen.repeat) {
        gSeen.repeat = true;
        Detail("REPEAT: another mod sets \"fire\" as long as the button is held, so the game goes on by itself. This mod then only holds back the ammo that is switched off");
    }
    if (!gSaidWaiting && held > 0 && gun.loaded > 0 && Chosen(gun.ammo) && now - std::max(gSeen.downSince, gLastShot) > 2) {
        gSaidWaiting = true;
        Line t;
        t.Counts("%s=%d", ", ");
        Detail("HELD for 2 s with %d rounds and no shot. The hold began with a press: %s%s. Counts so far: %s", gun.loaded, gPressed ? "True" : "False",
               gSpecial ? ", while the special ammo was in" : "", t.s);
    }
}

void Tick() {
    const double now = Seconds();
    gLastTick = now;
    StepQuest();
    const u64 player = MainPlayer();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        StepField(now, player != 0);
        if (On(kEnabled) != gWasEnabled) {
            gWasEnabled = !gWasEnabled;
            Detail("the mod was turned %s", gWasEnabled ? "on" : "off");
        }
    }

    Gun gun;
    const bool there = ReadGun(player, gun), bowgun = there && Wanted(gun);
    if (LogOn() != gLogWasOn) {
        gLogWasOn = !gLogWasOn;
        if (there) Detail("STATE when the log was opened: weapon type %d, ammo %d, loaded %d of %d", gun.type, gun.ammo, gun.loaded, gun.size);
        else Detail("STATE when the log was opened: no weapon");
    }
    // the training area counts too, so the mod does not ask for a quest
    const u64 target = bowgun && On(kEnabled) ? player : 0;
    if (there && gun.type != gGunType) {             // the other gun has a magazine of its own
        gGunType = gun.type;
        gAmmo = -1;
        gPressed = gSpecial = false;
    }
    ++gTick;
    if (target != gTarget) {
        gCommandsAt = 0;
        gPressed = gSpecial = false;
        gSpentAt = -1;
        gTarget = target;
    }

    // a press can fall into a frame without a question (in a roll, in the recoil), so the button is followed here too
    u32 word = 0;
    u64 at = WordOf(target);
    if (!WordAt(at, target, word)) at = gCommandsAt;             // else where the last question had them
    const bool seen = WordAt(at, target, word);
    if (seen) Follow(word, at);
    else word = 0;
    const bool held = word & kHeld;
    if (gun.special && !gun.Used() && held) gSpecial = true;
    gSeen.repeats = held && word & kFire ? gSeen.repeats + 1 : 0;
    char what[80];
    const bool changed = bowgun && Magazine(gun, now, what);
    if (!held) {
        gSeen.downSince = now;
        gSaidWaiting = false;
    }
    if (LogOn()) WriteFrame(there, gun, bowgun, changed ? what : nullptr, seen ? held : -1, now);
    else WriteNotes();                               // forgets them
}

// ---------- start and stop ----------
struct CodePlace { const char* name; u64 rva; const char* bytes; };
constexpr u64 kShoot = 0xF0C630, kReload = 0xF12A50;
constexpr CodePlace kCode[] = {                      // of the two functions the part behind their first 16 bytes, where the jump of another mod may stand
    {"whether a shot begins", kShoot + 16, "8B 41 10 48 8B F9 48 8B 98 B0 76 00 00 48 85 DB 74 1B F6 43 0C 0E"},
    {"the command that a shot asks for", 0xF0C6F7, "48 8B CF 83 F8 05 74 10 33 D2 E8 1A 0A 8B 00 84 C0 75 2D"},
    {"whether a reload begins", kReload + 16, "48 83 EC 20 33 DB C7 41 3C FF FF FF FF 48 8B E9 89 59 38 8D 53 19"},
    {"the rounds in the magazine", 0xF12AED, "8B 9F C8 27 00 00 81 FB FF 00 00 00 0F 84 0B 01 00 00 48 8D 14 5B 83 BC D7 A8 23 00 00 00"},
    {"how a command is asked for", 0x17BD120, "48 89 5C 24 08 57 48 83 EC 30 8B FA 48 8B D9 48 8B 49 20 BA 8D 00 00 00"},
    {"the bit of a command", 0x122FEB3, "B8 01 00 00 00 D3 E0 85 84 BB 80 07 00 00"},
    {"the hunter of the commands", 0x1230000, "48 89 5C 24 08 57 48 83 EC 20 48 8B 49 30 8B DA"},
    {"the bit of the held button", 0x123268A, "41 8B 87 80 07 00 00 0F BA E8 01 EB 0B 41 8B 87 80 07 00 00 0F BA F0 01 41 89 87 80 07 00 00"},
    {"the ammo in use", 0x214D8B0, "8B 81 C8 27 00 00 3D FF 00 00 00 75 08 48 8D 81 88 27 00 00"},
};

bool IsExpected(const CodePlace& place) {
    const auto digit = [](char c) { return c >= 'A' ? c - 'A' + 10 : c - '0'; };
    u64 at = Exe() + place.rva;
    for (const char* p = place.bytes;; p += 3, ++at) {
        u8 now;
        if (!Read(at, now) || now != digit(p[0]) * 16 + digit(p[1])) return false;
        if (!p[2]) return true;
    }
}

const char *gOffReason, *gOffReasonJa;               // why it does nothing until the game is restarted, or null

bool Off(const char* why, const char* ja) {
    gOffReason = why;
    gOffReasonJa = ja;
    StopWorking(why);
    return false;
}

bool Start() {
    for (const CodePlace& place : kCode)
        if (!IsExpected(place)) {
            Log("the game's code is not as expected: %s at +0x%llX", place.name, place.rva);
            return Off("another mod changes the same part of the game, or this is another version of the game.",
                       "ほかの MOD が、ゲームの同じ所を変えているか、ゲームの版が違います。");
        }
    HookRequest hooks[] = {
        {{Exe() + kShoot, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48}, 10},
         reinterpret_cast<void*>(&OnShoot), reinterpret_cast<void**>(&gGameShoot), "whether a shot begins", HookState::Busy},
        {{Exe() + kReload, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57}, 10},
         reinterpret_cast<void*>(&OnReload), reinterpret_cast<void**>(&gGameReload), "whether a reload begins", HookState::Busy},
    };
    if (!InstallHooks(hooks, static_cast<int>(std::size(hooks)))) return Off("the hooks could not be set", "ゲームの処理に割り込めませんでした。");
    gLogWasOn = LogOn();
    Detail("STEP 1 ok: the code is as expected, two hooks set at +0x%llX and +0x%llX, for %s", kShoot, kReload, On(kHeavyBowgun) ? "Light and Heavy" : "Light");
    return true;
}

// The SharpPluginLoader version is here. Between two questions nothing in the game is changed, so there is nothing to put back.
void Stop() {
    gTarget = 0;                                     // the hooks then only pass the questions on
    Summary("the end");
}

// The line in the menu. The page itself says it when the mod is switched off.
void ShowState(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    if (gOffReason) std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", ja ? gOffReasonJa : gOffReason);
    else if (!gSettings[kEnabled].On()) to[0] = 0;
    else if (!gTarget && gSettings[kHeavyBowgun].On()) std::snprintf(to, n, "%s", ja ? "ボウガンを持つと働きます。" : "Waits for a bowgun.");
    else if (!gTarget) std::snprintf(to, n, "%s", ja ? "ライトボウガンを持つと働きます。" : "Waits for a Light Bowgun.");
    else if (ja) std::snprintf(to, n, "使えます。押しっぱなしで %d 発撃ちました。", gAllShots);
    else std::snprintf(to, n, "Ready. %d shots by holding so far.", gAllShots);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Hold the fire button to keep shooting.", .aboutJa = "撃つボタンを押している間、撃ち続けます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
