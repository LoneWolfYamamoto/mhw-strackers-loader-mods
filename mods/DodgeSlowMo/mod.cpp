// Dodge Slow Motion (DodgeSlowMo), the version for Stracker's Loader.
//
// Evade a monster's attack at the last moment, and the time slows down for a few seconds, while your own hunter keeps (nearly) his speed.
//
// How it works
//   The game drops a hit on an invulnerable hunter at one place. This mod looks at the contacts just before that place and notes those that would
//   have been a hit. When the hunter was evading, the time of the game goes to a part of its normal speed, and the line of units that he stands in
//   gets the opposite factor. Both numbers go back to 1 at the end, softly. The attack that was dodged is noted among the hits he has already
//   taken, so that the same swing, which now lasts longer than his evade, does not hit him afterwards. Other attacks can. The note is taken back
//   when that attack is over.
//   An attack that only passes close by never comes to that place, because it touches nobody. So the mod also measures, during an evade, the gap
//   between the attacks of that frame and the hunter, and when a near one has passed without a hit, that counts as well. It is noted in the same way.
//
// With other hunters in the session the time of the game is never touched. The same dodge then makes the own attacks faster for that time.
//
// What does not count: roars, wind, tremors and other contacts without damage; attacks of anybody but monsters; an evade that a mantle does by
// itself; being invulnerable without an evade (getting up, mounts, carts, cutscenes). Of the attacks that only pass close by also not: those that
// do 10 damage or less (a monster that walks, eats or pokes around), those that the game marks as hitting again and again, and those that were there
// before and did not come his way.
//
// Good to know
//   - The time limit of the quest, the time of day, monsters, Palicoes, effects, shells (also your own arrows and shots), cloth, and what skills and
//     ailments count in seconds go with the slow world. The sound does not: it runs on its own clock.
//   - It works in quests, on expeditions and in the Guiding Lands.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "DodgeSlowMo"
#define TITLE_EN "Dodge Slow Motion"
#define TITLE_JA "回避でまわりがゆっくり"

#include "../../base/lwy_game.h"
#include "../../base/lwy_shared.h"

#include <algorithm>
#include <cfloat>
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

// ---------- the settings: the same keys and limits as in the C# version 0.1.2. New since then: NearMiss, ShowText, and 2 for Cooldown ----------
void ShowState(char* to, int size, bool ja);
enum Part { kOwnSpeedPart, kNoSecondHitPart, kAttacksPart, kGuardPart, kWellTimedPart, kNearPart, kParts, kAll = -1 };
template <Part part> const char* GreyWithout(bool ja);           // the game's code for this part is another one
const char* GreyNear(bool ja);
constexpr const char* kNearEn[] = {"Off", "Close", "Wider", nullptr};
constexpr const char* kNearJa[] = {"なし", "近く", "広め", nullptr};

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = ShowState},

    {.section = "Settings", .key = "StartsWith", .kind = Kind::Heading, .en = "Starts with", .ja = "始まるとき"},
    {.section = "Settings", .key = "OnEvade", .value = 1, .en = "Evading through an attack", .ja = "攻撃を回避ですり抜けたとき"},
    {.section = "Settings", .key = "NearMiss", .kind = Kind::Choice, .flags = kSub, .value = 1, .en = "Near misses too", .ja = "かすめたときも",
     .helpEn = "An attack passes close by, or over the place where you began. Close: 70 cm, wider: 120 cm.",
     .helpJa = "攻撃がすぐ近くか、回避を始めた場所を通ったときです。近く：70 cm、広め：120 cm。", .choicesEn = kNearEn, .choicesJa = kNearJa,
     .grey = GreyNear},
    {.section = "Settings", .key = "OnInvulnerableAttack", .value = 0, .en = "Attacking through an attack", .ja = "攻撃の技ですり抜けたとき",
     .helpEn = "Moves of your weapon that make you invulnerable.", .helpJa = "技の途中の無敵で、攻撃をすり抜けたときです。"},
    {.section = "Settings", .key = "OnGuard", .value = 0, .en = "Any guard", .ja = "ガードしたとき",
     .helpEn = "Guarded roars and wind count too.", .helpJa = "咆哮や風圧のガードでも始まります。", .grey = GreyWithout<kGuardPart>},
    {.section = "Settings", .key = "OnWellTimedGuard", .value = 0, .en = "Well-timed guard", .ja = "直前のガード",
     .helpEn = "Needs the skill Offensive Guard.", .helpJa = "スキル「攻めの守勢」が必要です。", .grey = GreyWithout<kWellTimedPart>},

    {.section = "Settings", .key = "Alone", .kind = Kind::Heading, .en = "Alone", .ja = "1 人のとき"},
    {.section = "Settings", .key = "WorldSpeed", .kind = Kind::Float, .value = 0.3, .low = 0.1, .high = 0.8, .step = 0.05,
     .en = "Speed of the world", .ja = "まわりの速さ", .formatEn = "%.0f%%", .menuTimes = 100, .iniHelp = "1 is the normal speed."},
    {.section = "Settings", .key = "KeepOwnSpeed", .value = 1, .en = "Keep your own speed", .ja = "自分は速いまま",
     .helpEn = "Off: you are as slow as the world.", .helpJa = "切ると、自分もまわりと同じ遅さになります。", .grey = GreyWithout<kOwnSpeedPart>},
    {.section = "Settings", .key = "OwnSpeed", .kind = Kind::Float, .value = 0.95, .low = 0.3, .high = 1, .step = 0.05,
     .en = "Your own speed", .ja = "自分の速さ", .formatEn = "%.0f%%", .menuTimes = 100,
     .iniHelp = "1 is the normal speed. Never slower than the world."},
    {.section = "Settings", .key = "NoSecondHit", .value = 1, .en = "A dodged attack cannot hit you", .ja = "かわした攻撃には当たらない",
     .helpEn = "A slow attack lasts longer than your evade. Other attacks still hit.",
     .helpJa = "遅くなった攻撃は、回避の無敵より長く残ります。ほかの攻撃には当たります。", .grey = GreyWithout<kNoSecondHitPart>},

    {.section = "Settings", .key = "WithOthers", .kind = Kind::Heading, .en = "With other hunters", .ja = "ほかのハンターがいるとき"},
    {.section = "Settings", .key = "FasterAttacksWithOthers", .value = 1, .en = "Faster attacks instead", .ja = "代わりに攻撃を速くする",
     .helpEn = "The world is never slowed for others. A lobby with other people counts too.",
     .helpJa = "ほかの人の時間は変えません。集会所にほかの人がいるときも同じです。", .grey = GreyWithout<kAttacksPart>},
    {.section = "Settings", .key = "AttackSpeed", .kind = Kind::Float, .value = 1.3, .low = 1.05, .high = 2, .step = 0.05,
     .en = "Attack speed", .ja = "攻撃の速さ", .formatEn = "x%.2f"},
    {.section = "Settings", .key = "ShowText", .value = 1, .en = "Show a short text", .ja = "画面に短い文を出す",
     .helpEn = "Says that it began, because the world stays as it is.", .helpJa = "まわりは遅くならないので、始まったことを文で知らせます。"},

    {.section = "Settings", .key = "Time", .kind = Kind::Heading, .en = "Time", .ja = "時間"},
    {.section = "Settings", .key = "Seconds", .kind = Kind::Float, .value = 2.5, .low = 0.5, .high = 6, .step = 0.1,
     .en = "Lasts", .ja = "続く秒数", .helpEn = "PhotoMode can only start after it.", .helpJa = "PhotoMode は、終わってから使えます。",
     .formatEn = "%.1f s", .formatJa = "%.1f 秒", .iniHelp = "In seconds. PhotoMode can only start after it."},
    {.section = "Settings", .key = "Cooldown", .kind = Kind::Float, .value = 2, .low = 0, .high = 30, .step = 1,
     .en = "Pause before the next one", .ja = "次までの間", .formatEn = "%.0f s", .formatJa = "%.0f 秒", .iniHelp = "In seconds."},
};
enum {
    kEnabled, kStateLine, kStartsWith, kOnEvade, kNearMiss, kOnInvulnerableAttack, kOnGuard, kOnWellTimedGuard, kAlone, kWorldSpeed, kKeepOwnSpeed,
    kOwnSpeed, kNoSecondHit, kWithOthers, kFasterAttacks, kAttackSpeed, kShowText, kTime, kSeconds, kCooldown, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int setting) { return gSettings[setting].On(); }

// ---------- texts ----------
bool LogOn() { return gDetail.load(std::memory_order_relaxed); }

struct Num {                                         // a number without zeros at its end, for one call of printf
    char s[40];
    explicit Num(double v, int digits = 3) {
        const int n = std::snprintf(s, sizeof s, "%.*f", digits, v);
        for (char* p = s + std::clamp(n, 1, static_cast<int>(sizeof s) - 1) - 1; std::strchr(s, '.') && (*p == '0' || *p == '.'); --p) {
            const bool point = *p == '.';
            *p = 0;
            if (point) break;
        }
    }
};

template <int N> struct TextOf {                     // a text that is put together from parts; what does not fit is left out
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

struct Words { const char *en, *ja; };               // a few words for the player
struct Reason {                                      // why the time is not slowed, or goes back to normal
    Words words{nullptr, ""};
    char log[240] = "";                              // the exact words for the log
    explicit operator bool() const { return words.en != nullptr; }
    const char* Log() const { return log[0] ? log : words.en; }
};
__attribute__((format(printf, 2, 3))) Reason Because(const Words& words, const char* format, ...) {
    Reason r{words};
    va_list args;
    va_start(args, format);
    std::vsnprintf(r.log, sizeof r.log, format, args);
    va_end(args);
    return r;
}
constexpr Words kNotReady{"the game is not ready for it", "いまは使えない場面です"},
    kBroken{"the game answers differently than expected", "ゲームの様子が、見込みと違いました"},
    kInTown{"not in a town", "町では使えません"},
    kLoading{"the area is loading or changing", "場所の読み込み中です"},
    kMovie{"a cutscene is on", "ムービーの途中です"},
    kDark{"the screen is dark or fading", "画面が暗くなる途中です"},
    kEnding{"the quest is ending, or you are on the way home", "クエストが終わる所か、帰る途中です"},
    kWindow{"a message window is open", "確認やお知らせの窓が出ています"},
    kNoHunter{"your hunter is not there", "自分のハンターがいません"},
    kTimeUsed{"something else changes the time of the game now", "ほかの物が、ゲームの時間を変えています"},
    kFainted{"your hunter has no health left", "体力がありません"},
    kNotAlone{"other hunters are in your session", "ほかのハンターがいます"},
    kMoved{"the place or the quest changed", "場所かクエストが変わりました"};

// ---------- memory ----------
template <class T> T Get(u64 address) {              // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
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
template <class T> bool Put(u64 address, T value) {  // false when it did not stay
    T back;
    return Writable(address, sizeof value) && Write(address, value) && Read(address, back) && back == value;
}

// ---------- places in the game ----------
constexpr u64 kContactFunction = 0x12D6D20;          // gets every contact of an attack with a body, and drops those with a hunter who is invulnerable
struct Thing { const char* name; u64 at, table; };   // the game's managers: the place of the pointer, and the method table that the object must have
constexpr Thing kThings[] = {
    {"sMhMain", addr::kSMhMainPtr, addr::ksMhMainTable}, {"sMhArea", addr::kSMhAreaPtr, addr::ksMhAreaTable},
    {"sMhGUI", addr::kSMhGUIPtr, addr::ksMhGUITable}, {"sQuest", addr::kSQuestPtr, addr::ksQuestTable},
    {"sMhNetwork", addr::kSMhNetworkPtr, 0x33FBAA0}, {"sEventDemo", addr::kSEventDemoPtr, 0x33F4930}, {"sFade", addr::kSFadePtr, 0x33F4F70},
    {"sPlayer", addr::kSPlayerPtr, addr::ksPlayerTable}};
constexpr u64 kLineTable = 0x3503BB8;
// sMhMain: the time of one frame in 60ths of a second, and the number it is multiplied with
constexpr u64 kStepFrames = 0x88, kPaused = 0x8C, kPauseSwitch = 0x8E, kFrameTime = 0x94, kGameSpeed = 0xA4;
// sUnit: the 64 lines of units. Every line multiplies the time of the frame with a number of its own and hands it to its units
constexpr int kLineCount = 64;
constexpr u64 kLineSize = 0xF8, kLineObject = 0x38, kLineFirst = 0x80, kLineScale = 0x9C;
// every unit
constexpr u64 kUnitState = 0x0C, kUnitLine = 0x10, kNextUnit = 0x30, kUnitFlags = 0x60, kUnitTime = 0x6C, kShellOwner = 0xB40, kPartOwner = 0x9E0;
constexpr u32 kIsHunter = 1, kIsMonster = 1 << 1, kIsShell = 1 << 10, kIsPart = 1 << 25;
// the hunter
constexpr u64 kContacts = 0x6A8, kActionNow = 0x6274, kHealthPart = 0x7630, kHealthNow = 0x64, kDamagePart = 0x7658, kDamageCode = 0x6C;
constexpr u64 kCamera = 0x7690, kWeapon = 0x76B0, kSkillPart = 0x7D20, kWellTimedLeft = 0x79C;
constexpr u64 kStateWord = 0x8938, kSpecialWord = 0x8948, kMantleWord = 0x8950, kEvadeTime = 0xE164, kSpeedFactor = addr::Hunter::kSpeedFactor;
constexpr u32 kInvulnerable = 1u << 27, kMantleDodges = 1u << 31;

bool Alive(u64 unit) {
    u8 state;
    return unit && Read(unit + kUnitState, state) && state & 0xE;
}
// Several mods give sMhMain a copy of its table in which the update of every frame is their own. So a copy counts if at most two of the 20 differ.
bool IsMainTable(u64 table) {
    const u64 expected = Exe() + addr::ksMhMainTable;
    if (table == expected) return true;
    int same = 0;
    for (u64 i = 0; i < 160 && !(table & 7); i += 8)
        if (u64 a, b; Read(table + i, a) && Read(expected + i, b) && a == b && a) ++same;
    return same >= 18;
}
bool IsA(u64 thing, u64 table) {
    u64 t;
    return !(thing & 7) && Read(thing, t) && (t == Exe() + table || (table == addr::ksMhMainTable && IsMainTable(t)));
}
bool IsMain(u64 main) {                              // is this still the game's main object?
    u64 now;
    return Read(Exe() + addr::kSMhMainPtr, now) && now == main && IsA(main, addr::ksMhMainTable);
}
bool IsUnits(u64 units) { return units && Get<u64>(Exe() + addr::kSMhUnitPtr) == units; }

// ---------- may it work now, and is the owner alone? ----------
struct World {                                       // the objects and the place. Two of these are equal when nothing of it has changed
    u64 main = 0, units = 0, player = 0, area = 0, gui = 0, quest = 0, net = 0, movie = 0;
    int phase = 0, questId = 0, stage = 0;
    bool operator==(const World&) const = default;
};
struct Company { bool alone = false; TextOf<160> why, info; };           // alone = surely nobody else is in the session. The texts are for the log

// How many seats of a room are taken; 0 = there is no such room now; -1 = can not be told.
int Taken(u64 at, char (&how)[48]) {
    constexpr u64 kSeats = 16, kSeatSize = 0x130;
    const auto say = [&](int taken, const char* text) {
        std::snprintf(how, sizeof how, "%s", text);
        return taken;
    };
    u64 room, body;
    u8 on, seats[kSeats * kSeatSize];
    if (!Read(at, room)) return say(-1, "not readable");
    if (!room) return say(0, "none (no room object)");
    if (!Read(room + 0x10, body)) return say(-1, "not readable (room)");
    if (!body) return say(0, "none (empty room object)");
    if (!Read(body + 0xBFF0, on)) return say(-1, "not readable (connection)");
    if (!(on & 1)) return say(0, "not connected");
    if (!Read(body + 0x66D0, seats)) return say(-1, "not readable (seats)");
    int taken = 0;
    for (u64 i = 0; i < kSeats; ++i) taken += seats[i * kSeatSize] != 0;
    std::snprintf(how, sizeof how, "connected, %d seat(s) taken", taken);
    return taken ? taken : -1;
}

// Alone means: no other hunter in the game's list, and at most the own seat taken in the quest's room and in the lobby. What can not be read, or
// makes no sense, counts as "others are there". A room that is not there or not connected is how the game looks outside of a quest and offline.
Reason Hunters(u64 players, u64 net, u64& player, Company& company) {
    constexpr const char* kUnreadable = "the list of hunters is not readable";
    company = {};
    company.why.Add("%s", kUnreadable);
    player = 0;
    u64 me;
    if (!Read(players + addr::Players::kOwnId, me)) return Because(kNoHunter, "%s", kUnreadable);
    int others = 0;
    TextOf<160> doubt;
    for (u64 i = 0; i < addr::Players::kPlaces; ++i) {
        struct { u64 id; i32 inQuest, inLobby; u64 hunter; } place;
        if (!Read(players + 0x48 + i * addr::Players::kPlaceSize, place)) return Because(kNoHunter, "%s", kUnreadable);
        if (!place.hunter) continue;
        u8 state;
        if (!Read(place.hunter + kUnitState, state)) {
            doubt = {};
            doubt.Add("cannot tell: a hunter in the list is not readable");
            continue;
        }
        if (!(state & 0xE)) continue;
        if (!player && place.id == me && (place.inQuest >= 0 || place.inLobby >= 0) && IsA(place.hunter, addr::kuPlayerTable)) player = place.hunter;
        else if (place.hunter != player) ++others;
    }
    if (!player) return Because(kNoHunter, "%s", kNoHunter.en);
    if (others && !doubt.length) doubt.Add("%d other hunter(s) are there", others);
    company.info.Add("other hunters in the list %d", others);
    constexpr struct { const char* name; u64 at; } kRooms[] = {{"quest room", 0x258}, {"lobby", 0x260}};
    for (const auto& room : kRooms) {
        char how[48];
        const int taken = Taken(net + room.at, how);
        company.info.Add(", %s: %s", room.name, how);
        if (doubt.length) continue;
        if (taken < 0) doubt.Add("cannot tell: %s %s", room.name, how);
        if (taken > 1) doubt.Add("other hunters are in your session (%s: %s)", room.name, how);
    }
    company.alone = !doubt.length;
    company.why = doubt;
    if (company.alone) company.why.Add("alone");
    return {};
}

Reason AreaProblem(u64 a, int& stage) {
    using namespace addr::Area;
    int before, count;
    u8 change, rebuild, title, town, done;
    u64 jump, part;
    if (!Read(a + kStage, stage) || !Read(a + kStageBefore, before) || !Read(a + kChangePending, change) || !Read(a + kRebuild, rebuild) ||
        !Read(a + 0xD314, title) || !Read(a + 0x8040, jump) || !Read(a + kAreaCount, count) || !Read(a + kTown, town))
        return Because(kNotReady, "the state of the stage is not readable");
    if (change || rebuild || title || jump || before != stage) return Because(kLoading, "the stage is changing");
    if (count < 1 || count > 8) return Because(kLoading, "the stage has %d areas", count);
    for (int i = 0; i < count; ++i)
        if (!Read(a + kAreas + static_cast<u64>(i) * 8, part) || !Read(part + kAreaLoaded, done) || !done)
            return Because(kLoading, "the stage is loading");
    return town ? Because(kInTown, "in a town") : Reason{};
}

// Finds everything and looks whether the mod may work now. An empty reason = yes.
Reason Look(World& w, Company& company) {
    w = {};
    company = {};
    u64 at[std::size(kThings)];
    for (std::size_t i = 0; i < std::size(kThings); ++i) {
        if (!Read(Exe() + kThings[i].at, at[i]) || !at[i]) return Because(kNotReady, "%s is not there", kThings[i].name);
        if (!IsA(at[i], kThings[i].table)) return Because(kNotReady, "%s is not the expected object", kThings[i].name);
    }
    const u64 main = at[0], area = at[1], gui = at[2], quest = at[3], net = at[4], movie = at[5], fade = at[6], players = at[7];
    const u64 units = Get<u64>(Exe() + addr::kSMhUnitPtr);
    if (!units) return Because(kNotReady, "sUnit is not there");

    u64 player, health;
    int stage, movieState, phase, id, step;
    if (Reason why = Hunters(players, net, player, company)) return why;
    if (Reason why = AreaProblem(area, stage)) return why;
    if (!Read(movie + 0x58, movieState)) return Because(kNotReady, "the state of cutscenes is not readable");
    if (movieState) return Because(kMovie, "a cutscene (state %d)", movieState);
    for (u64 part : {0x38, 0x1E8, 0x398}) {
        u8 mode;
        if (!Read(fade + part + 0x1C, mode)) return Because(kNotReady, "the state of the fades is not readable");
        if (mode) return Because(kDark, "the screen is fading or black (fade +0x%llX, state %d)", part, mode);
    }
    if (!Read(quest + addr::Quest::kPhase, phase) || !Read(quest + addr::Quest::kId, id))
        return Because(kNotReady, "the state of the quest is not readable");
    // 13: free in the field, on an expedition or in the Guiding Lands, also with a quest accepted there. 14 to 18: on the way home
    if (phase != 1 && phase != 2 && phase != 13) return Because(kEnding, "the quest is ending or in an unknown state (%d)", phase);
    u8 window, wanted, paused;
    if (!Read(gui + 0x146C0, window)) return Because(kNotReady, "the state of the windows is not readable");
    if (window) return Because(kWindow, "a message or a yes/no window is open or waiting");
    float left;
    if (!Read(player + kHealthPart, health) || !Read(health + kHealthNow, left))
        return Because(kNotReady, "the health of the hunter is not readable");
    if (!(left > 0)) return Because(kFainted, "the hunter has no health");
    // nobody has stopped the time (the game's own pause, or photo mode)
    if (!Read(main + kPauseSwitch, wanted) || !Read(main + kPaused, paused) || !Read(main + kStepFrames, step))
        return Because(kTimeUsed, "the pause switch is not readable");
    if (wanted || paused || step) return Because(kTimeUsed, "the game is paused (switch %d, paused %d, step %d)", wanted, paused, step);
    w = {main, units, player, area, gui, quest, net, movie, phase, id, stage};
    return {};
}

// ---------- what the hunter is doing, told by the game's own names of his actions ("WP_01::DODGE", "Common::DODGE") ----------
constexpr int kWeaponSet = 3;                        // the action list of the weapon in hand
constexpr const char* kAttacks[] = {                 // of each weapon the attacks, also those that draw it. As in Attack Faster with Any Weapon
    // 0 Great Sword
    " VSLASH SSLASH SSLASH_2 DODGE_SSLASH USLASH USLASH_2 STRIKE STRIKE_2 KICK STRONG_VSLASH STRONG_SSLASH ROTATION_SLASH "
    "ROTATION_SLASH_TO_WP_OFF SPIRIT_VSLASH SPIRIT_TACKLE SPIRIT_TACKLE_2 SPIRIT_SSLASH DODGE_TO_VSLASH AIR_SLASH SLIDING_SLASH SLIDING_SLASH2 "
    "LAND_AIR_CHARGE LAND_SLIDING_ATTACK LAND_SLIDING_ATTACK2 ASKILL_UTSUSEMI_ATTACK SLINGER_COMBO_VSLASH SLINGER_COMBO_SSLASH "
    "SLINGER_COMBO_SPIRIT_SSLASH SLINGER_COMBO_USLASH SLINGER_COMBO_VSLASH2 SLINGER_COMBO_SSLASH2 SLINGER_COMBO_USLASH2 "
    "SLINGER_COMBO_VSLASH_FRONT SLINGER_COMBO_SSLASH_FRONT SLINGER_COMBO_SPIRIT_SSLASH_FRONT SLINGER_COMBO_USLASH_FRONT "
    "SLINGER_COMBO_VSLASH2_FRONT SLINGER_COMBO_SSLASH2_FRONT SLINGER_COMBO_USLASH2_FRONT SLINGER_COMBO_VSLASH_LEFT SLINGER_COMBO_SSLASH_LEFT "
    "SLINGER_COMBO_SPIRIT_SSLASH_LEFT SLINGER_COMBO_USLASH_LEFT SLINGER_COMBO_VSLASH2_LEFT SLINGER_COMBO_SSLASH2_LEFT "
    "SLINGER_COMBO_USLASH2_LEFT SLINGER_COMBO_VSLASH_RIGHT SLINGER_COMBO_SSLASH_RIGHT SLINGER_COMBO_SPIRIT_SSLASH_RIGHT "
    "SLINGER_COMBO_USLASH_RIGHT SLINGER_COMBO_VSLASH2_RIGHT SLINGER_COMBO_SSLASH2_RIGHT SLINGER_COMBO_USLASH2_RIGHT SPIRIT_VSLASH_FINISH_1_EX "
    "SPIRIT_VSLASH_FINISH_2_EX SPIRIT_VSLASH_FINISH_3_EX WALK_ON CLIMB_ON LANDING_JUMP_ATTACK ",
    // 1 Sword & Shield
    " COMBO_ATTACK1 COMBO_ATTACK2 COMBO_ATTACK3 GUARD_SLASH UPPER_SLASH SLIDE_SLASH HIGH_UPPER_SLASH SPIN_SLASH TURN_SLASH TURN_SLASH2 "
    "SHIELD_ATTACK SHIELD_ATTACK2 SHIELD_ATTACK3 TACKLE CHARGE_SLASH GLIDE_SLASH EM_STEP_SLASH_START EM_STEP_SHIELD_ATTACK "
    "EM_STEP_SHIELD_ATTACK_LAND SHORYUKEN_SLASH SHORYUKEN_SLASH_AIM_CANCEL STRIKE DASH_JUMP_ATTACK DASH_JUMP_ATTACK_NEUTRAL RUSH0_SHIELD_BASH "
    "RUSH0_SHIELD_BASH_JUST RUSH3_SHIELD_UPPER RUSH3_SHIELD_UPPER_JUST RUSH4_CONST_STAB RUSH4_CONST_STAB_JUST RUSH5_CONST_STAB_EM_STICK "
    "RUSH5_CONST_STAB_EM_STICK_JUST RUSH5_CONST_STAB_LAND RUSH5_CONST_STAB_LAND_JUST WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON "
    "CLIMB_SP_ON LANDING_JUMP_ATTACK ",
    // 2 Dual Blades
    " SWEEP_LEVER AIR_SPIN AIR_SPIN_V SPIN_FINISH TWICE_SLASH TWICE_SLASH_REVERSE WHEEL UPPER KIJIN_UPPER KIJIN_ATTACK1 KIJIN_ATTACK_LEVER_L "
    "KIJIN_ATTACK_LEVER_R KIJIN_ATTACK2 KIJIN_ATTACK3 L_TWICE R_TWICE L_SPIN R_SPIN KIJIN_L_SPIN KIJIN_R_SPIN L_TWICE_SPIN R_TWICE_SPIN "
    "KIJIN_CHAIN SIX_SLASH RANBU KIJIN_FINISH KIJIN_RUSH RUSH JTWICE_SLASH_LAND SPIN_FINISH_LAND KIJIN_SPIN_FINISH_LAND EM_CONST_SPIN "
    "EM_CONST_SPIN_FINISH EM_CONST_SPIN_FINISH_LAND EM_CONST_KIJIN_SPIN_FINISH_LAND COMBO_CLAW_EM_STICK_ATTACK WALK_ON SLOPE_DOWN_ON JUMP_ON "
    "JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK ",
    // 3 Long Sword
    " SP_ON WALK_SP_ON KIJIN_SLASH2 KIJIN_SLASH3 KIJIN_SPIN_SLASH KIJIN_STEP_SLASH KIJIN_STRIKE KIJIN_UPPER KIJIN_JUMP_SLASH "
    "KIJIN_JUMP_TWIN_SLASH KIJIN_JUMP_TRIPLE_SLASH KIJIN_JUMP_SLASH_LANDING KIJIN_JUMP_TWIN_SLASH_LANDING KIJIN_JUMP_TRIPLE_SLASH_LANDING "
    "STRIKE UPPER VSLASH MOVE_LEFT_SLASH MOVE_RIGHT_SLASH SLASH_BACK STEP_SLASH BACK_STEP_ATTACK FINISH_ATTACK FINISH_ATTACK_EX "
    "FINISH_STEP_JUMP FINISH_AIR_ATTACK FINISH_LAND SLIDING_ON SLIDING_SP_ON SLIDING_SP_ON_LAND SLIDING_SP_ON_ADD SLIDING_SP_ON_ADD_LAND "
    "IAIGIRI_V IAIGIRI_H KIJIN1_COMBO_SHOT_F KIJIN1_COMBO_SHOT_L KIJIN1_COMBO_SHOT_R KIJIN2_COMBO_SHOT_F KIJIN2_COMBO_SHOT_L "
    "KIJIN2_COMBO_SHOT_R KIJIN3_COMBO_SHOT_F KIJIN3_COMBO_SHOT_L KIJIN3_COMBO_SHOT_R WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON "
    "CLIMB_SP_ON LANDING_JUMP_ATTACK ",
    // 4 Hammer
    " RAISE VSWING1 WALK_WP_ON2 VSWING2 SSWING BOUNCE_START BOUNCE_ATK1 BOUNCE_ATK2 BOUNCE_ATK3 BOUNCE_FINISH UPPER CATTACK1 CATTACK2 CATTACK3 "
    "SPIN CATTACK1_ADD SPIN_ATTACK1 SPIN_ATTACK2 SPIN_ATTACK3 JCATTACK1 JCATTACK2 JCATTACK3 CJUMP_NON_CHARGE CJUMP_SLIDING LAND_CJUMP_ATTACK1 "
    "LAND_CJUMP_ATTACK2 LAND_CJUMP_ATTACK3 SLIDING_JUMP_ATTACK SLIDING_JUMP_ATTACK_LANDING_C1 SLIDING_JUMP_ATTACK_LANDING_C2 "
    "SLIDING_JUMP_ATTACK_LANDING_C3 CATTACK1_BUFF_ADD CATTACK2_BUFF FESTA7 WALK_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK ",
    // 5 Hunting Horn
    " LEFT_ATTACK RIGHT_ATTACK W_TONE_ATTACK BACK_ATTACK HILT_ATTACK STRIKE FRONT_ATTACK EX_TONE_ATTACK PLAY_FRONT_BEGIN "
    "PLAY_FRONT_BEGIN_MEGA_CRASH PLAY_SIDE_BEGIN PLAY_SIDE_BEGIN_BACK_ATTACK PLAY_BACK_BEGIN PLAY_BACK_BEGIN_HILT PLAY_BEGIN_LEVER_FRONT "
    "PLAY_BEGIN_LEVER_BACK PLAY_BEGIN_LEVER_LEFT PLAY_BEGIN_LEVER_RIGHT PLAY_BEGIN_AIR LINK_PLAY_BEGIN_LEVER_BACK PLAY_W_NEUTRAL_FROM_SIDE "
    "PLAY_W_NEUTRAL_FROM_FB PLAY_W_BACK PLAY_W_LEFT PLAY_W_RIGHT PLAY_W_FRONT PLAY3_W_NEUTRAL PLAY3_W_BACK PLAY3_W_LEFT PLAY3_W_RIGHT "
    "PLAY3_W_FRONT PLAY3_LINK_W_BACK PLAY3_LINK_W_LEFT PLAY3_LINK_W_RIGHT PLAY3_LINK_W_FRONT JUMP_ATK WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON "
    "CLIMB_ON CLIMB_SP_ON SLIDING_ON LANDING_JUMP_ATTACK ",
    // 6 Lance
    " STAB1 STAB2 STAB3 STAB_COUNTER STAB_UP1 STAB_UP2 STAB_UP3 STAB_UP_COUNTER FULL_SWING1 FULL_SWING2 FULL_SWING3 CHARGE_START_STAB "
    "CHARGE_COUNTER_S_STAB CHARGE_COUNTER_S_STAB_UP CHARGE_COUNTER_M_STAB CHARGE_COUNTER_M_STAB_UP CHARGE_END_STAB RUSH_STEP_L RUSH_STEP_R "
    "SHIELD_BASH GUARD_STAB RUSH_TO_TURN_STAB RUSH_TO_TURN_STAB_END STINGER SSTINGER STEP_STINGER JUMP_STAB_LANDING_STAB JUMP_STAB_LANDING "
    "WALK_ON JUMP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK ",
    // 7 Gunlance
    " STAB1 STAB2 STAB3 UPPER1 UPPER2 STRIKE FULL_SWING PILE_STAB PILE_STAB_SKEW PILE_STAB_UP DASH_STAB_UP SHOT SHOT_SKEW SHOT_UP CHARGE_SHOT "
    "CHARGE_SHOT_SKEW CHARGE_SHOT_UP FULL_BURST RYUUGEKI STEP_SHOT PILE_BUNKER PILE_BUNKER_SKEW PILE_BUNKER_UP GUARD_STAB1 GUARD_STAB2 "
    "GUARD_STAB3 JUMP_RELOAD_STRIKE JUMP_SHOT SLIDING_SLASH AIR_FULL_BURST AIR_FULL_BURST_LANDING_PRE_SHOT SLINGER_PILE_BUNKER "
    "SLINGER_PILE_BUNKER_SKEW SLINGER_PILE_BUNKER_UP WALK_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK ",
    // 8 Switch Axe
    " AXE_STAB AXE_DOWN_SLASH AXE_UP_SLASH AXE_SIDE_SLASH AXE_DASH_SLASH AXE_BACK_STEP_SLASH AXE_LOOP_SLASH AXE_LOOP_SLASH_END "
    "AXE_LOOP_SLASH_FINISH AXE_TO_SWORD_DOWN_SLASH AXE_SLIDING_SLASH_LAND SWORD_DOWN_SLASH SWORD_DASH_DOWN_SLASH SWORD_FORWARD_DOWN_SLASH "
    "SWORD_UP_SLASH SWORD_UP_R_SLASH SWORD_SIDE_SLASH SWORD_2_SLASH SWORD_UP_R_SLASH_TO_2_SLASH SWORD_RISING_2_SLASH SWORD_BACK_STEP_SLASH "
    "SWORD_TO_AXE_SIDE_SLASH SWORD_DODGE_TO_AXE_SIDE_SLASH SWORD_BOTTLE_STAB SWORD_BOTTLE_STAB_LOOP SWORD_BOTTLE_STAB_END "
    "SWORD_BOTTLE_STAB_FINISH SWORD_BOTTLE_STAB_FINISH_WEAK SWORD_JUMP_BOTTLE_STAB SWORD_BOTTLE_STAB_EM_STICK "
    "SWORD_BOTTLE_STAB_EM_STICK_FINISH SWORD_BOTTLE_STAB_EM_STICK_FINISH_WEAK SWORD_BOTTLE_STAB_EM_STICK_LAND "
    "SWORD_BOTTLE_STAB_EM_STICK_WEAK_LAND SLINGER_COMBO_AXE_SLASH_LEFT SLINGER_COMBO_AXE_SLASH_RIGHT SWORD_BOTTLE_STAB_EM_STICK_FROM_CLAW "
    "AXE_SLASH_LOOP_FISNISH_LEFT AXE_SLASH_LOOP_FISNISH_RIGHT AXE_SLINGER_COMBO_SLASH_FRONT AXE_SLINGER_COMBO_SLASH_LEFT "
    "AXE_SLINGER_COMBO_SLASH_RIGHT AXE_SLINGER_COMBO_CHANGE_FRONT AXE_SLINGER_COMBO_CHANGE_LEFT AXE_SLINGER_COMBO_CHANGE_RIGHT WALK_ON JUMP_ON "
    "JUMP_SP_ON SLIDING_ON SLIDING_SP_ON LANDING_JUMP_ATTACK SWORD_LANDING_JUMP_ATTACK ",
    // 9 Charge Blade
    " SWORD_DOWN_SLASH SWORD_UP_SLASH SWORD_UP_SLASH_FROM_SHIELD SWORD_SWEEP_SLASH SWORD_SWEEP_SLASH_FROM_AXE SWORD_CHARGE_FAIL_SLASH "
    "SWORD_CHARGE_SLASH SWORD_DASH_SLASH SWORD_MOVE_SLASH_FRONT SWORD_MOVE_SLASH_BACK SWORD_MOVE_SLASH_LEFT SWORD_MOVE_SLASH_RIGHT "
    "SWORD_BOTTLE_CHARGE_SLASH SWORD_SLIDING_SLASH SWORD_JUMP_FROM_DASH_SLASH SWORD_JUMP_SLASH_FAST AXE_JUMP_SLASH_FAST SWORD_JUMP_SLASH_WALL "
    "AXE_JUMP_SLASH_WALL SHIELD_STAB GUARD_TO_AXE_SLASH AXE_UP_SLASH AXE_DOWN_SLASH AXE_DASH_SLASH AXE_STAB AXE_JAB AXE_MOVE_JAB "
    "AXE_BOTTLE_WIELD AXE_BOTTLE_FINISH AXE_BOTTLE_FINISH_MAIN AXE_BOTTLE_SUPER_FINISH AXE_BOTTLE_SUPER_FINISH_MAIN AXE_JUMP_BOTTLE_FINISH "
    "AXE_JUMP_BOTTLE_SUPER_FINISH AXE_CHARGE_BACKSLASH SLINGER_COMBO_USLASH SLINGER_COMBO_USLASH_FRONT SLINGER_COMBO_USLASH_LEFT "
    "SLINGER_COMBO_USLASH_RIGHT SLINGER_COMBO_DSLASH SLINGER_COMBO_DSLASH_FRONT SLINGER_COMBO_DSLASH_LEFT SLINGER_COMBO_DSLASH_RIGHT "
    "SLINGER_COMBO_WIELD SLINGER_COMBO_WIELD_FRONT SLINGER_COMBO_WIELD_LEFT SLINGER_COMBO_WIELD_RIGHT SLINGER_COMBO_BACKSLASH "
    "SLINGER_COMBO_BACKSLASH_FRONT SLINGER_COMBO_BACKSLASH_LEFT SLINGER_COMBO_BACKSLASH_RIGHT WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON "
    "CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK AXE_LANDING_JUMP_ATTACK ",
    // 10 Insect Glaive
    " ATTACK BSLASH STAB VSLASH WSLASH SSLASH USLASH FINISH STAB_S VSLASH_S WSLASH_S SSLASH_S USLASH_S FINISH_S JUMP_SLASH_S JUMP_SLASH "
    "JUMP_SLASH_LAND_SLASH JUMP_SLASH_LAND_SLASH_S JUMP_SLASH_LAND_SLASH_S2 JUMP_SLASH_LAND_SWING JUMP_DIVE_LAND_SLASH JUMP_DIVE_LAND_SLASH2 "
    "AIR_MOVE_ATTACK_LAND AIR_MOVE_ATTACK_LAND_S AIR_DIVE_ATTACK AIR_MOVE_ATTACK AIR_MOVE_ATTACK_S SLIDING_AIR_MOVE_ATTACK "
    "SLIDING_AIR_MOVE_ATTACK_S AIR_DIVE_CLAW AIR_DIVE_CLAW_LAND AIR_DIVE_INSECT_ATTACK_LAND SELF_JUMP_LANDING_ATTACK WALK_ON JUMP_ON "
    "JUMP_SP_ON CLIMB_ON CLIMB_SP_ON SLIDING_WP_ON SLIDING_WP_ON_S LANDING_JUMP_ATTACK ",
    // 11 Bow
    " SHOOT_NORMAL SHOOT_GOSYA SHOOT_KYOKUSYA SHOOT_KONSHIN SHOOT_QUICK STRIKE_1 STRIKE_2 JUMP_STAB LAND_JUMP_STAB AIR_SHOOT "
    "AIR_SHOOT_FROM_STICK_ATTACK EX_SLINGER_TWIN_SHOT_PRE EX_SLINGER_TWIN_SHOT JUMP_ON LANDING_JUMP_ATTACK ",
    // 12 Heavy Bowgun
    " SHOOT_MIDDLE SHOOT_HIGH SHOOT_RAPID_MIDDLE SHOOT_RAPID_HIGH SHOOT_DRAGON SHOOT_MORTAR SHOOT_MORTAR_MIDDLE SHOOT_MORTAR_HIGH "
    "SHOOT_MORTAR_QUICK SHOOT_MORTAR_QUICK_MIDDLE SHOOT_MORTAR_QUICK_HIGH SHOOT_SIT_AIM SHOOT_SIT_AIM_QUICK JUMP_SHOOT STRIKE JUMP_ON "
    "JUMP_SP_ON LANDING_JUMP_ATTACK ",
    // 13 Light Bowgun
    " SHOOT_MIDDLE SHOOT_HIGH SHOOT_RAPID_MIDDLE SHOOT_RAPID_HIGH SHOOT_DRAGON SHOOT_MORTAR SHOOT_MORTAR_MIDDLE SHOOT_MORTAR_HIGH "
    "SHOOT_MORTAR_QUICK SHOOT_MORTAR_QUICK_MIDDLE SHOOT_MORTAR_QUICK_HIGH JUMP_SHOOT STRIKE SET_BOMB SET_BOMB_SHOOT SHOOT_GATLING_LAST JUMP_ON "
    "JUMP_SP_ON LANDING_JUMP_ATTACK ",
};
static_assert(std::size(kAttacks) == 14);

struct ActionText {
    char s[97] = "";
    ActionText() = default;
    ActionText(u64 unit, int set, int id) { ActionName(unit, set, id, s, sizeof s); }
    const char* Shown() const { return s[0] ? s : "?"; }
    bool Has(const char* part) const { return std::strstr(s, part) != nullptr; }
};

// "WP_nn::NAME" gives the weapon nn, "Common::NAME" gives -1. Null for everything else, such as the actions of monsters.
const char* OwnName(const char* full, int& weapon) {
    weapon = -1;
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (!std::strncmp(full, "Common::", 8) || !std::strncmp(full, "WP_CMN::", 8)) return full[8] ? full + 8 : nullptr;
    if (std::strncmp(full, "WP_", 3) || !digit(full[3]) || !digit(full[4]) || std::strncmp(full + 5, "::", 2) || !full[7]) return nullptr;
    weapon = (full[3] - '0') * 10 + full[4] - '0';
    return full + 7;
}

// Rolls, hops, steps and the emergency dive, with what follows them while the hunter is still invulnerable. Not the evades that a mantle does by
// itself, and not getting off a mount.
bool IsEvade(const ActionText& action) {
    int weapon;
    const char* const own = OwnName(action.s, weapon);
    if (!own) return false;
    const auto is = [own](const char* name) { return !std::strcmp(own, name); };
    const auto has = [own](const char* part) { return std::strstr(own, part) != nullptr; };
    if (has("UTSUSEMI") || has("RIDE") || has("BALLISTA") || has("SLASH")) return false;           // SLASH: attacks out of an evade
    if (weapon == 1 && is("BACKSTEP_TO_CHARGE")) return true;                                      // the backstep of the Sword & Shield
    // Light Bowgun. Its STEP_S, _M and _L are ledges
    if (weapon == 13 && (is("STEP_BACK") || is("STEP_FRONT") || is("STEP_FRONT_TURNED") || is("STEP_LEFT") || is("STEP_RIGHT"))) return true;
    return has("DODGE") || has("ESCAPE_DIVE") || !std::strncmp(own, "CHARGE_STEP_", 12);
}
// The evades themselves, for near misses: without running on, landing, putting the weapon away and ledges, where he is only near by chance.
bool IsEvadeMove(const ActionText& action) {
    int weapon;
    const char* const own = OwnName(action.s, weapon);
    if (!own) return false;
    if (!std::strcmp(own, "DODGE_FROM_GATLING_BALLISTA")) return true;                             // a plain roll
    for (const char* no : {"_TO_", "_FROM_", "_OFF", "LAND_", "JUMP_", "WALL_", "WPON_", "ATTACK"})
        if (std::strstr(own, no) && std::strcmp(own, "BACKSTEP_TO_CHARGE")) return false;
    return IsEvade(action);
}
bool IsPushBack(const ActionText& action) { return action.Has("::DAMAGE_GUARD_") || action.Has("::DAMAGE_SGUARD_"); }        // by a hit he guarded
bool IsAttack(int set, const ActionText& action) {
    int weapon;
    const char* const own = OwnName(action.s, weapon);
    if (set != kWeaponSet || !own || weapon < 0 || weapon >= static_cast<int>(std::size(kAttacks)) || std::strchr(own, ' ')) return false;
    char word[100];
    std::snprintf(word, sizeof word, " %s ", own);
    return std::strstr(kAttacks[weapon], word) != nullptr;
}

// ---------- the contacts: a hit that the game drops because the own hunter is invulnerable ----------
// The game's physics call one function for every contact of an attack with a body. It walks through a row of questions. One of them (exe+0x12D6F54):
// is the body that of somebody who is invulnerable now, and is it an attack that hits hunters? Then the contact is dropped, and nothing else in the
// game ever hears of it. Here the same questions are asked before the game's function runs, and in addition those that would have come later: is the
// attack meant for hunters, has it already hit him, does it do damage, does it belong to a monster. When every answer says "this would have been a
// hit", one Dodge is noted for the main thread. Nothing is changed.
// The contacts come from the physics threads, several at a time: this part only reads, keeps counters, never waits and never writes to the log.
struct Dodge {                                       // one attack that went through the invulnerable hunter
    u64 player, attacker, owner, node;
    bool repeats;                                    // it can hit again after a time (a breath, an area)
    int number;                                      // of the running attack: a new one for every swing
    int index, kind, set, id, ownerSet, ownerId;
    float damage, fixed, evadeTime;                  // evadeTime: what is left of the invulnerability when it runs on a timer
    u32 special, mantle, attackGroups, bodyGroups;
    unsigned long thread;
    double at;
};
enum Seen {
    kDodged, kNotDropped, kSwitchedOff, kNotAnAttack, kNotForHunters, kAlreadyHit, kSpecial, kNotAMonster, kHarmless, kUnreadable, kSeenCount
};
constexpr const char* kSeenNames[kSeenCount] = {"Dodged", "NotDropped", "SwitchedOff", "NotAnAttack", "NotForHunters", "AlreadyHit", "Special",
                                                "NotAMonster", "Harmless", "Unreadable"};

// the hunter's part for contacts (and that of every other unit), its list of the 32 last hits, a shape, and the node of a shape
constexpr u64 kCompUnit = 0x1A8, kCompFlags = 0x198, kCompTarget = 0x1C0, kCompOwner = 0x1D8, kCompTeam = 0x1F4;
constexpr u64 kShapeComp = 0x80, kShapeNode = 0xB8, kNodeStates = 0x68, kNodeNumber = 0x70, kNodeComp = 0x78, kNodeGroups = 0xA0, kNodeAttack = 0xA8;
constexpr u64 kTakenHits = 0xA40, kTakenSize = 0x70, kListOnly = 0x830, kListNot = 0x760, kListCount = 0xC8, kNodeRunning = 0xB1;
constexpr int kTakenCount = 32;
constexpr u32 kHitsHunters = 0x20003, kIsBody = 0x4008C;
constexpr u64 kTeamsAt = 0x3249640, kTeamsAt2 = 0x3249600;

// Is this part of the shape switched on? Not known counts as on, and known is false then.
bool IsOn(u64 node, int part, bool& known) {
    u64 states, state;
    u8 on = 0;
    known = Read(node + kNodeStates, states) && Read(states + static_cast<u32>(part) * 8ull, state) && Read(state + 0x38, on);
    return !known || on;
}

// exe+0x12DB5D0: is this one in a list of units? A dead entry equals "nobody".
bool Listed(u64 list, u64 unit) {
    std::int64_t count;
    if (!Read(list + kListCount, count)) return false;
    for (std::int64_t i = 0; i < std::min<std::int64_t>(count, 64); ++i) {
        const u64 one = Get<u64>(list + static_cast<u64>(i) * 24 + 8);
        if ((Alive(one) ? one : 0) == unit) return true;
    }
    return false;
}

// exe+0x12DD040: is an attack of this team meant for a body of that team?
bool MeantFor(u32 attacks, u32 bodies, u32 teams, u32 team, u32 myTeam, bool guest) {
    const auto table = [&](u64 at) { return team && myTeam && team < 8 && myTeam < 8 && Get<u8>(Exe() + at + team * 8 + myTeam); };
    const bool inTeams = teams >> (myTeam & 31) & 1;
    if ((attacks & 1 && bodies & 4) || (attacks & 0x20000 && bodies & 0x40000))
        if (teams ? (guest && myTeam == 7) || inTeams : table(kTeamsAt)) return true;
    return attacks & 2 && bodies & 8 && (teams ? inTeams : table(kTeamsAt2));
}

// exe+0x12DBE50: whose attack it is. A shell belongs to the one who shot it.
u64 OwnerOf(u64 attacker, u64 comp) {
    u64 o = Get<u64>(comp + kCompOwner);
    if (Alive(o)) return o;
    const u32 flags = Get<u32>(attacker + kUnitFlags);
    o = flags & kIsShell ? Get<u64>(attacker + kShellOwner) : flags & kIsPart ? Get<u64>(attacker + kPartOwner) : attacker;
    return Alive(o) ? o : 0;
}

// Kinds without harm: 3 tremor, 4 shaking ground, 5 roar, 6 wind, 7 a mark or a shove, 14 a check between monsters. The others count when they do
// damage; those that hold or pull the hunter count always.
bool Holds(int kind) {
    for (int always : {1, 2, 48, 49, 51, 59, 61}) if (kind == always) return true;
    return false;
}
bool DoesHarm(int kind, float damage, float extra) {
    return Holds(kind) || (!(kind >= 3 && kind <= 7) && kind != 14 && (damage > 0 || extra > 0));
}

std::atomic<u64> gWatchedPlayer, gWatchedComp;       // the own hunter and his part for contacts, 0 = nobody. Set by the main thread

Seen Judge(u64 comp, u32 flags, u64 attackShape, u64 bodyShape, int attackPart, int bodyPart, Dodge& d) {
    const u64 player = gWatchedPlayer.load(std::memory_order_acquire);
    u64 other, me, attacker, node, body, group, bodyGroup, from, to, target, attack;
    u32 attacks, bodies, more, bodyMore, team, myTeam, toFlags, otherFlags, teams, ownerFlags;
    if (!Read(attackShape + kShapeComp, other) || !other || other == comp) return kNotAnAttack;
    if (!Read(comp + kCompUnit, me) || me != player || !Alive(me)) return kUnreadable;
    if (!Read(other + kCompUnit, attacker) || !Alive(attacker)) return kNotAnAttack;
    if (!Read(attackShape + kShapeNode, node) || !Read(bodyShape + kShapeNode, body)) return kUnreadable;
    if (!node || !body) return kNotAnAttack;
    bool known, known2;
    if (!IsOn(node, attackPart, known) || !IsOn(body, bodyPart, known2)) return kSwitchedOff;
    if (!known || !known2) return kUnreadable;
    if (!Read(node + kNodeGroups, group) || !Read(body + kNodeGroups, bodyGroup) || !Read(group + 0x50, attacks) || !Read(bodyGroup + 0x50, bodies) ||
        !Read(group + 0x34, more) || !Read(bodyGroup + 0x34, bodyMore))
        return kUnreadable;
    if (!(attacks & kHitsHunters) || !(bodies & kIsBody)) return kNotAnAttack;
    if (!Read(node + kNodeComp, from) || !Read(body + kNodeComp, to) || !Read(from + kCompTeam, team) || !Read(to + kCompTeam, myTeam) ||
        !Read(to + kCompFlags, toFlags) || !Read(other + kCompFlags, otherFlags))
        return kUnreadable;
    // exe+0x12D6F0F and 0x12D6F1E: dropped for other reasons than invulnerability; 0x12D6F60: not dropped although he is invulnerable
    if (flags & (1u << 9 | 1u << 10) || bodyMore & 0x100) return kSpecial;
    if (flags & 1u << 14 && otherFlags & 0x2000) return kNotDropped;
    // from here on: what the game would have asked if he were not invulnerable
    if (!Read(comp + kCompTarget, target)) return kUnreadable;
    if (!Alive(target)) target = 0;
    if ((otherFlags & 0x100 || more >> 12 & 1) && !Listed(from + kListOnly, target)) return kNotForHunters;
    if (Listed(from + kListNot, target)) return kNotForHunters;
    if (!Read(node + kNodeAttack, attack)) return kUnreadable;
    if (!attack) return kNotAnAttack;
    if (!Read(attack + 0x0C, teams)) return kUnreadable;
    if (attacks & 0x400 && (flags & 0x80 || (teams && !(teams >> (myTeam & 31) & 1)))) return kNotForHunters;
    if (!MeantFor(attacks, bodies, teams, team, myTeam, toFlags & 1u << 11)) return kNotForHunters;
    int number, kind;
    u8 hits[(kTakenCount - 1) * kTakenSize + 4];
    if (!Read(node + kNodeNumber, number) || !Read(comp + kTakenHits, hits)) return kUnreadable;
    for (u64 i = 0; i < kTakenCount; ++i)
        if (!std::memcmp(hits + i * kTakenSize, &number, 4)) return kAlreadyHit;

    const u64 owner = OwnerOf(attacker, from);
    if (!Read(owner + kUnitFlags, ownerFlags) || !(ownerFlags & kIsMonster) || ownerFlags & kIsHunter) return kNotAMonster;
    float damage, extra;
    if (!Read(attack + 0xA0, kind) || !Read(attack + 0x20, damage) || !Read(attack + 0x24, extra)) return kUnreadable;
    if (!DoesHarm(kind, damage, extra)) return kHarmless;
    d = {
        .player = player, .attacker = attacker, .owner = owner, .node = node,
        // exe+0x12D712C to 0x12D71B2: the cases in which the game gives the hit a timer, after which the same attack can hit again
        .repeats = attacks & (0x400 | 0x7000) || Get<u8>(attack + 0xE0),
        .number = number, .index = Get<int>(attack + 8), .kind = kind, .set = Get<int>(player + kActionNow), .id = Get<int>(player + kActionNow + 4),
        .ownerSet = Get<int>(owner + kActionNow), .ownerId = Get<int>(owner + kActionNow + 4),
        .damage = damage, .fixed = extra, .evadeTime = Get<float>(player + kEvadeTime),
        .special = Get<u32>(player + kSpecialWord), .mantle = Get<u32>(player + kMantleWord), .attackGroups = attacks, .bodyGroups = bodies,
        .thread = GetCurrentThreadId(), .at = 0};
    return kDodged;
}

// The dodges that wait for the main thread. A place of the ring is free when it is null; what stands there is one of the notes, and a note belongs to
// the thread that has set "used" until it stands in the ring.
struct DodgeNote {
    std::atomic<bool> used;
    std::atomic<int> number;
    std::atomic<u64> attacker;
    Dodge d;
};
DodgeNote gNotes[64];
std::atomic<DodgeNote*> gRing[16];
std::atomic<long long> gSeen[kSeenCount], gLost, gContacts;

void Keep(const Dodge& d) {
    DodgeNote* note = nullptr;
    for (DodgeNote& n : gNotes)
        if (!n.used.exchange(true, std::memory_order_acquire)) {
            note = &n;
            break;
        }
    if (note) {
        note->d = d;
        note->number = d.number;
        note->attacker = d.attacker;
        for (auto& place : gRing) {
            DodgeNote* there = nullptr;
            if (place.compare_exchange_strong(there, note, std::memory_order_acq_rel)) return;
            if (there->number != d.number || there->attacker != d.attacker) continue;
            note->used.store(false, std::memory_order_release);          // it is waiting already
            return;
        }
        note->used.store(false, std::memory_order_release);
    }
    ++gLost;
}

bool TakeDodge(Dodge& to) {                          // the next dodge. Main thread
    std::atomic<DodgeNote*>* first = nullptr;
    DodgeNote* note = nullptr;
    for (auto& place : gRing)
        if (DodgeNote* const n = place.load(std::memory_order_acquire); n && (!note || n->d.at < note->d.at)) {
            first = &place;
            note = n;
        }
    if (!note) return false;
    to = note->d;
    first->store(nullptr, std::memory_order_release);
    note->used.store(false, std::memory_order_release);
    return true;
}

// Before the game's function, with its own arguments. The first reads are the ones that the function itself makes on the same objects, in the same
// order and behind the same questions; everything after them goes through the safe reads.
void LookAt(u64 listener, int kind, u64 attackShape, u64 bodyShape, int attackPart, int bodyPart) {
    const u64 comp = gWatchedComp.load(std::memory_order_acquire);
    if (!comp || kind || !listener) return;
    const u64 unit = *reinterpret_cast<const u64*>(listener + kCompUnit);
    if (!unit || !(*reinterpret_cast<const u8*>(unit + kUnitState) & 0xE) || !attackShape || !bodyShape) return;
    if (*reinterpret_cast<const u64*>(bodyShape + kShapeComp) != comp) return;
    u32 flags;
    if (!Read(comp + kCompFlags, flags)) return void(++gSeen[kUnreadable]);
    if (!(flags & 2)) return;                        // not invulnerable: the game goes on with this contact
    Dodge d;
    const Seen seen = Judge(comp, flags, attackShape, bodyShape, attackPart, bodyPart, d);
    ++gSeen[seen];
    if (seen != kDodged) return;
    d.at = Seconds();
    Keep(d);
}

// The function reads nine arguments: the listener, the kind of the event (0 = contact), the two shapes, three that it hands on or ignores, and the
// numbers of the parts of the two shapes. It is called exactly once with its own ones.
using ContactFn = u64 (*)(u64 listener, u64 kind, u64 attackShape, u64 bodyShape, u64 a5, u64 a6, u64 a7, u64 attackPart, u64 bodyPart);
ContactFn gGameContact;
std::atomic<bool> gLooking;

u64 OnContact(u64 listener, u64 kind, u64 attackShape, u64 bodyShape, u64 a5, u64 a6, u64 a7, u64 attackPart, u64 bodyPart) {
    if (gLooking.load(std::memory_order_relaxed)) {
        gContacts.fetch_add(1, std::memory_order_relaxed);
        LookAt(listener, static_cast<int>(kind), attackShape, bodyShape, static_cast<int>(attackPart), static_cast<int>(bodyPart));
    }
    return gGameContact(listener, kind, attackShape, bodyShape, a5, a6, a7, attackPart, bodyPart);
}

// ---------- the attack that was dodged can not hit any more ----------
// The attacks that this mod has noted as taken. Each note is taken back after the slow time, as soon as the attack is over. One that hits again and
// again (a breath, an area) is taken back right at the end of the slow time, so that nobody can stand in it unhurt.
class NotedAttacks {
public:
    // Writes the number of an attack among the 32 hits that the hunter has already taken, as the game does after a hit. The same swing then can not
    // hit him; every other attack can. True when the number stands there.
    // The game empties a place by itself only when its timer runs (+0x1C), and an ordinary hit has none. So the list fills up with old hits. Then the
    // oldest one whose attack is over gives its place, as in the game's own function (exe+0x12D5160). Only the number and the age are written: the
    // reference to the unit stays with the game.
    bool Add(u64 comp, const Dodge& d, double now) {
        if (!d.number || count_ == kTakenCount) return false;
        Note free{}, old{};
        float oldest = 0;
        for (u64 i = 0; i < kTakenCount; ++i) {
            const u64 at = comp + kTakenHits + i * kTakenSize;
            Note place{comp, at, d.number, 0, 0, d.node, d.repeats, now};
            u64 unit;
            u8 timer;
            float age;
            if (!Read(at, place.before)) return false;
            if (place.before == d.number) return true;
            if (free.place || IsMine(comp, at)) continue;
            if (!Read(at + kPlaceNode, place.placeNode) || !Read(at + kPlaceUnit, unit) || !Read(at + kPlaceTimer, timer) ||
                !Read(at + kPlaceAge, age))
                return false;
            if (timer) continue;                     // the game empties this one by itself
            if (!place.before) {
                if (!place.placeNode && !unit) free = place;
            } else if (age > oldest && (!Alive(unit) || !IsRunning(place.placeNode))) {
                old = place;
                oldest = age;
            }
        }
        if (!free.place) free = old;
        if (!free.place || !Put(free.place + kPlaceAge, 0.0f) || !Put(free.place, d.number)) return false;
        notes_[count_++] = free;
        return true;
    }

    // Every frame. comp: the body of the own hunter now, 0 = not there.
    void Step(u64 comp, bool slow, double now) {
        if (!comp) return;
        int kept = 0;
        for (int i = 0; i < count_; ++i) {
            const Note& n = notes_[i];
            const bool same = n.comp == comp;        // a new body has a list of its own
            if (same && (slow || (!n.repeats && now - n.at < kLongest && GoesOn(n)))) notes_[kept++] = n;
            else if (same) GiveBack(n);
        }
        count_ = kept;
    }
    void GiveAllBack(u64 comp) { Step(comp, false, INFINITY); }

private:
    static constexpr double kLongest = 15;           // seconds; no note stays longer than this
    static constexpr u64 kPlaceNode = 0ull - 0x48, kPlaceUnit = 0ull - 0x28, kPlaceAge = 0x08, kPlaceTimer = 0x1C;
    struct Note {                                    // the place in the list, and what stood there before
        u64 comp, place;
        int number, before;
        u64 placeNode, node;
        bool repeats;
        double at;
    };

    bool IsMine(u64 comp, u64 place) const {
        for (int i = 0; i < count_; ++i) if (notes_[i].comp == comp && notes_[i].place == place) return true;
        return false;
    }
    static bool IsRunning(u64 node) { return node && Get<u8>(node + kNodeRunning) == 1; }          // its byte goes to 0 at the end (exe+0x12D72EA)
    static bool GoesOn(const Note& n) { return IsRunning(n.node) && Get<int>(n.node + kNodeNumber) == n.number; }
    static void GiveBack(const Note& n) {            // only while the note still stands there as it was written
        int number;
        u64 node;
        if (Read(n.place, number) && number == n.number && Read(n.place + kPlaceNode, node) && node == n.placeNode) Put(n.place, n.before);
    }

    Note notes_[kTakenCount];
    int count_ = 0;
};
NotedAttacks gNoted;

// ---------- near misses: an attack that passes close to the evading hunter without touching him ----------
// Once per frame, in the main thread and after all units have moved, the game works out the contacts of that frame (exe+0x248A2B0). At that moment it
// holds a list of every attack that is switched on, and all shapes stand where they are in this frame. Just before it begins, this part measures the
// gap between the attacks and the own hunter. It only reads. The game itself never notices an attack that misses by a hand's breadth.
constexpr u64 kPhysicsFunction = 0x248A2B0, kCollision = 0x51C4C50, kWorldInIt = 0x84E8;
constexpr float kReach[] = {0, 70, 120};             // centimetres between the shapes, for the choices of the setting
constexpr float kBeside = 300;                       // over the place where the evade began: counts when it is not farther from the hunter than this
constexpr float kLooked = 300;                       // what stays farther away is not looked at closely
constexpr double kEarly = 0.5;                       // seconds of an evade in which an attack counts; longer only while he is invulnerable
constexpr double kPassed = 0.05, kGiveUp = 0.5;      // it has passed when it came no closer for so long; given up when it still comes closer after
constexpr double kFollowed = 1.0;                    // so long after its beginning an evade gets its line in the log
constexpr double kNoLook = 0.3;                      // so long without a look the game stands still: the evade is over then
constexpr int kMostLines = 2000;                     // of evades in one log, about half of what it can hold

struct Round { float a[3], b[3], r; };               // a capsule from a to b; a ball when they are the same
float Gap(const Round& x, const Round& y) {          // below 0: they touch
    float u[3], v[3], w[3];
    for (int i = 0; i < 3; ++i) {
        u[i] = x.b[i] - x.a[i];
        v[i] = y.b[i] - y.a[i];
        w[i] = x.a[i] - y.a[i];
    }
    const auto dot = [](const float* p, const float* q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
    const auto part = [](float t) { return t < 0 ? 0.0f : t > 1 ? 1.0f : t; };
    constexpr float kPoint = 1e-4f;
    const float a = dot(u, u), e = dot(v, v), f = dot(v, w), c = dot(u, w), b = dot(u, v);
    float s = 0, t = 0;
    if (a > kPoint && e > kPoint) {
        const float n = a * e - b * b;
        s = n > 1e-6f * a * e ? part((b * f - c * e) / n) : 0;
        t = (b * s + f) / e;
        if (t < 0 || t > 1) {
            t = part(t);
            s = part((b * t - c) / a);
        }
    } else if (a > kPoint) {
        s = part(-c / a);
    } else if (e > kPoint) {
        t = part(f / e);
    }
    float square = 0;
    for (int i = 0; i < 3; ++i) square += (w[i] + u[i] * s - v[i] * t) * (w[i] + u[i] * s - v[i] * t);
    return std::sqrt(square) - x.r - y.r;
}

// A part of a shape, where the game has put it in this frame. 1 = read, 0 = switched off, -1 = a box, or not readable.
int ReadRound(u64 part, Round& to) {
    struct { u64 table, kind, belongs, now, more[3]; u8 on; } p;
    float v[9] = {};
    u8 kind;
    if (!Read(part, &p, 0x39)) return -1;
    if (!p.on) return 0;
    if (!Read(p.kind + 8, kind) || kind > 1 || !Read(p.now + 0x20, v, kind ? 36 : 16)) return -1;          // 0 a ball, 1 a capsule, 2 a box
    for (int i = 0; i < 3; ++i) {
        to.a[i] = v[i];
        to.b[i] = v[kind ? 4 + i : i];
        if (!(std::fabs(to.a[i]) < 1e7f && std::fabs(to.b[i]) < 1e7f)) return -1;
    }
    to.r = v[kind ? 8 : 3];
    return to.r >= 0 && to.r < 1e5f ? 1 : -1;
}

struct NodeHead {                                    // from +0x58 on
    u32 count, room;
    u64 more, parts;
    int number;
    u32 rest;
    u64 comp, shape, others[3], group, attack;
    u8 a, on, b, c;
    float age;
};
struct ShapeHead { u64 comp, a, key; u32 mask, b; u64 others[3], node; };        // from +0x80 on
struct GroupHead { u32 more, a[6], groups; };                                     // from +0x34 on
static_assert(sizeof(NodeHead) == 0x60 && sizeof(ShapeHead) == 0x40 && sizeof(GroupHead) == 0x20);
constexpr u32 kMostParts = 64;                       // of one shape
constexpr int kMostInFrame = 400;                    // parts of attacks in one frame; about 1 ms at most

struct Body {                                        // the shapes with which the hunter takes hits
    struct One { Round at; u64 shape, key; u32 mask; int part; bool second; };    // second: the game keeps it in its other layer
    One one[12];
    int count = 0;
};
bool ReadBody(u64 comp, Body& to) {
    struct { u32 count, room; u64 more, nodes; } list;
    u64 nodes[kMostParts], parts[kMostParts];
    to.count = 0;
    if (!Read(comp + 0x158, list) || !list.count || list.count > kMostParts || !Read(list.nodes, nodes, list.count * 8)) return false;
    for (u32 i = 0; i < list.count; ++i) {
        NodeHead n;
        GroupHead g;
        ShapeHead s;
        if (!nodes[i] || !Read(nodes[i] + 0x58, n) || !n.on || !n.shape || !Read(n.group + 0x34, g) || !(g.groups & kIsBody) ||
            !Read(n.shape + 0x80, s) || n.count > kMostParts || !Read(n.parts, parts, n.count * 8))
            continue;
        for (u32 k = 0; k < n.count && to.count < static_cast<int>(std::size(to.one)); ++k) {
            Body::One& one = to.one[to.count];
            if (ReadRound(parts[k], one.at) != 1) continue;
            one.shape = n.shape;
            one.key = s.key;
            one.mask = s.mask;
            one.part = static_cast<int>(k);
            one.second = g.more & 2;
            ++to.count;
        }
    }
    return to.count > 0;
}

// A hit first waits in a list (exe+0x12D5370), and only when the hunter's part works through that list it is noted as taken.
bool Waits(u64 comp, int number) {
    u32 count;
    if (!Read(comp + 0x4FF0, count)) return false;
    for (u32 i = 0; i < std::min(count, 0x80u); ++i) if (Get<int>(comp + 0x1840 + i * 0x70ull) == number) return true;
    return false;
}

// Every attack for which the game asks for contacts in this frame: f(shape, second)
template <class F> bool EachAttack(u64 world, const F& f) {
    u32 layers, now;
    u64 table;
    if (!Read(world + 0x10, layers) || !Read(world + 0x28, now) || !Read(world + 0x20, table)) return false;
    for (u32 layer : {2u, 4u}) {                     // exe+0x12DA6FF: the only two for attacks and bodies; a pair must stand in the same one
        struct { u64 table; u32 count, room; u64 more, items; } lists[0x49];     // one for every thread
        u64 steps, cells, cell;
        u32 count;
        u8 on;
        if (layer >= layers || !Read(table + layer * 8, steps) || !steps || !Read(steps + 8, count) || now >= count || !Read(steps + 0x18, cells) ||
            !Read(cells + now * 8ull, cell) || !cell || !Read(cell + 8, on) || !on || !Read(cell + 0x938, lists))
            continue;
        for (const auto& list : lists) {
            u64 items[256];
            const u32 n = std::min<u32>(list.count, 256);
            if (!n || !Read(list.items, items, n * 8)) continue;
            for (u32 i = 0; i < n; ++i) {
                struct { u64 table, shape, listener, function; } ask;
                if (Read(items[i], ask) && ask.function == Exe() + kContactFunction) f(ask.shape, layer == 4);
            }
        }
    }
    return true;
}

// What walks, eats, wakes up or pokes around in the bushes also has shapes that hurt a little, 1 to 10. That is no attack that somebody evades.
bool TooWeak(const Dodge& d) { return d.damage <= 10 && d.fixed <= 10 && !Holds(d.kind); }

struct Swing {                                       // one attack during an evade. Attacks of different kinds can have the same number
    // Past: it has passed, the tick is to be told. Told: it had its chance. Hurt: another attack hit him before this one had passed
    enum State : u8 { Watched, Near, Past, Told, Hit, NotOver, Hurt };
    int number = 0;
    u64 comp = 0, attack = 0;
    State state = Watched;
    bool here = false, before = false;               // it is there in this frame / it was in the frame before
    bool known = false;                              // it was looked at before
    bool old = false;                                // it stood among the hits he has taken before that, or this mod has written it there
    bool judged = false, weak = false, byPlace = false;
    bool came = false;                               // it was on its way to him while he evaded
    bool through = false;                            // it went through him: a DODGE
    Seen seen = kUnreadable;
    Dodge d{};
    float gap = 0, closest = FLT_MAX;
    float counted = FLT_MAX;                         // the closest while it could start something. closest: at any time
    float start = 0, firstStart = FLT_MAX, closestStart = FLT_MAX;               // the same to the place where he stood when the evade began
    double closestAt = 0, countedAt = 0, nearAt = 0, hitAt = 0;
    bool Counts() const { return judged && seen == kDodged && !d.repeats && !weak; }
};

// Everything here runs in the main thread: Look from inside of the game's frame, the rest from the tick.
class NearMisses {
public:
    bool Looking() const { return on_; }

    // Tick: an evade has begun. The shapes of the hunter are still those of its first frame. An attack that is near just now stays as it is, every
    // other one has a new chance.
    void Begin(const ActionText& name, double now, float reach) {
        if (on_) End("the next evade began");
        for (Swing& s : swings_) if (s.state != Swing::Past && !(s.state == Swing::Near && s.here)) s = {};
        on_ = false;
        if (!gWatchedComp || !ReadBody(gWatchedComp, start_)) return;
        name_ = name;
        reach_ = reach;
        on_ = moving_ = true;
        hurt_ = false;
        began_ = lookedAt_ = now;
        safeFrom_ = safeTo_ = -1;
        looks_ = boxes_ = lost_ = 0;
        moved_ = 0;
        ++evades;
    }
    void Moves(bool evading) { moving_ = evading; }
    // Tick: an attack hit him, and he falls or staggers. Nothing starts from this evade any more: a swing often has several attacks at a time.
    void Hurt() {
        hurt_ = true;
        for (Swing& s : swings_) if (s.state == Swing::Near || s.state == Swing::Past) s.state = Swing::Hurt;
    }
    void Through(int number) {                       // it went through him: that is what counts, not that it was near
        for (Swing& s : swings_) if (s.number == number && s.state <= Swing::Told) {
            s.state = Swing::Told;
            s.through = true;
        }
    }
    void Noted(int number) { for (Swing& s : swings_) if (s.number == number) s.old = true; }        // this mod has written it among the hits
    void Pause(double now) {                         // the clock went on, the attacks did not: nothing can be said about them any more
        if (!on_ || now - lookedAt_ < kNoLook) return;
        End(looks_ ? "the game stood still" : "the game worked out no contacts");
        Stop();
    }
    void Stop() {
        on_ = started_ = false;
        result_[0] = 0;
        for (Swing& s : swings_) s = {};
    }

    // Just before the game works out the contacts of this frame.
    void Look(u64 world) {
        const u64 comp = gWatchedComp;
        const double now = Seconds();
        Body body;
        u32 flags;
        u8 taken[(kTakenCount - 1) * kTakenSize + 4];
        if (!on_ || !comp || Get<u64>(Exe() + kCollision) + kWorldInIt != world || !ReadBody(comp, body) || !Read(comp + kCompFlags, flags) ||
            !Read(comp + kTakenHits, taken))
            return;
        const bool safe = flags & 2, early = now - began_ <= kEarly;
        if (safe) {
            if (safeFrom_ < 0) safeFrom_ = now - began_;
            safeTo_ = now - began_;
        }
        ++looks_;
        lookedAt_ = now;
        parts_ = 0;
        if (early) Move(body);
        for (Swing& s : swings_) {
            s.before = s.here;
            s.here = false;
        }
        if (!EachAttack(world, [&](u64 shape, bool second) { Measure(shape, second, comp, flags, body, now); })) return;
        const bool counts = !hurt_ && (early || (safe && moving_));
        for (Swing& s : swings_) {
            if (!s.number) continue;
            bool hit = false;                        // it stands among the hits he has taken
            for (u64 i = 0; i < kTakenCount; ++i) hit |= !std::memcmp(taken + i * kTakenSize, &s.number, 4);
            if (!s.known) s.old = hit;
            s.known = true;
            if (s.old || s.through) hit = false;
            if (hit && !s.hitAt) s.hitAt = now;
            if (counts && s.here && s.state <= Swing::Near && s.gap < s.counted) {
                s.counted = s.gap;
                s.countedAt = now;
            }
            if (s.state == Swing::Watched && s.here && s.Counts() && s.came && counts) {
                s.byPlace = s.gap > reach_;
                if (!s.byPlace || (s.start <= 0 && s.gap <= kBeside && early)) {
                    s.state = Swing::Near;
                    s.nearAt = now;
                }
            }
            if (s.state != Swing::Near) continue;
            if (!hit && Waits(comp, s.number)) {
                hit = true;
                s.hitAt = now;
            }
            if (hit) s.state = Swing::Hit;
            else if (!s.here || now - s.closestAt >= kPassed) s.state = Swing::Past;
            else if (now - s.nearAt > kGiveUp) s.state = Swing::NotOver;
        }
    }

    // Tick: the next attack that has passed him.
    bool Next(Swing& to) {
        for (Swing& s : swings_)
            if (s.state == Swing::Past) {
                s.state = Swing::Told;
                to = s;
                return true;
            }
        return false;
    }
    void Result(int number, const char* text, bool started) {        // for the line of this evade. What started it stays there
        if (!on_ || started_) return;
        started_ = started;
        told_ = number;
        std::snprintf(result_, sizeof result_, "%s", text);
    }
    void Step(double now) {
        if (!on_ || now - began_ < kFollowed) return;
        for (const Swing& s : swings_) if (s.state == Swing::Near && s.here) return;
        End("");
        on_ = false;
        for (Swing& s : swings_) s.here = false;     // the next evade begins without them
    }
    int evades = 0;

private:
    void Move(const Body& body) {                    // how far he is from the place where the evade began, by the same part of his body
        const Body::One& from = start_.one[0];
        for (int k = 0; k < body.count; ++k) {
            const Body::One& to = body.one[k];
            if (to.shape != from.shape || to.part != from.part) continue;
            float way = 0;
            for (int i = 0; i < 3; ++i) way += (to.at.a[i] - from.at.a[i]) * (to.at.a[i] - from.at.a[i]);
            moved_ = std::max(moved_, std::sqrt(way));
            return;
        }
    }
    void Measure(u64 shape, bool second, u64 comp, u32 flags, const Body& body, double now) {
        ShapeHead s;
        NodeHead n;
        GroupHead g;
        u64 parts[kMostParts];
        if (!Read(shape + 0x80, s) || !s.comp || s.comp == comp || !Read(s.node + 0x58, n) || !n.on || !n.number || !Read(n.group + 0x34, g) ||
            !(g.groups & kHitsHunters) || !n.count || !Read(n.parts, parts, std::min(n.count, kMostParts) * 8))
            return;
        Swing* w = nullptr;
        for (Swing& x : swings_) if (x.number == n.number && x.comp == s.comp && x.attack == n.attack) w = &x;
        if (w && w->judged && w->seen != kDodged) return void(w->here = true);          // his own weapon, a roar: known already
        float gap = FLT_MAX, start = FLT_MAX;
        int part = 0;
        const Body::One* with = nullptr;
        const auto meets = [&](const Body::One& b) { return b.second == second && b.key != s.key && b.mask & s.mask; };    // exe+0x246CC7D
        for (u32 i = 0; i < std::min(n.count, kMostParts); ++i) {
            Round r;
            if (++parts_ > kMostInFrame) {
                if (w) w->here = true;               // not looked at, so not gone either
                return void(++lost_);
            }
            const int read = ReadRound(parts[i], r);
            boxes_ += read < 0;
            if (read != 1) continue;
            for (int k = 0; k < body.count; ++k)
                if (const float d = meets(body.one[k]) ? Gap(r, body.one[k].at) : FLT_MAX; d < gap) {
                    gap = d;
                    part = static_cast<int>(i);
                    with = &body.one[k];
                }
            for (int k = 0; k < start_.count; ++k) if (meets(start_.one[k])) start = std::min(start, Gap(r, start_.one[k].at));
        }
        if (!with) return;
        if (!w) {                                    // a free place, or that of one far away that is gone
            for (Swing& x : swings_)
                if (!x.number || (!x.here && !x.before && x.state == Swing::Watched && x.closest > kLooked)) w = &x;
            if (!w) return void(++lost_);
            *w = {};
            w->number = n.number;
            w->comp = s.comp;
            w->attack = n.attack;
            w->came = looks_ > 1;                    // it was switched on after he had begun
        }
        if (w->firstStart == FLT_MAX) w->firstStart = start;
        w->gap = w->here ? std::min(w->gap, gap) : gap;              // more than one shape can have the same number
        w->start = w->here ? std::min(w->start, start) : start;
        w->here = true;
        w->closestStart = std::min(w->closestStart, start);
        w->came |= start < w->firstStart - 5 || start <= 0;
        if (gap < w->closest - 1) {
            w->closest = gap;
            w->closestAt = now;
        }
        if (!w->judged && (gap <= kLooked || start <= 0)) {
            w->seen = Judge(comp, flags, shape, with->shape, part, with->part, w->d);
            w->judged = w->seen != kUnreadable && w->seen != kSwitchedOff;
            w->weak = w->judged && w->seen == kDodged && TooWeak(w->d);
        }
    }

    // One line for every evade: which attack was the closest one, and what became of it.
    void End(const char* why) {
        if (LogOn() && ++lines_ <= kMostLines) {
            const Swing *best = nullptr, *other = nullptr;
            int number = 0;
            const auto rank = [&](const Swing& s) { return result_[0] && s.number == told_ ? 2 : s.state != Swing::Watched; };
            for (const Swing& s : swings_) {
                if (!s.number || s.closest == FLT_MAX) continue;
                ++number;
                const Swing*& to = s.Counts() ? best : other;
                if (!to || rank(s) > rank(*to) || (rank(s) == rank(*to) && s.closest < to->closest)) to = &s;
            }
            TextOf<900> t;
            t.Add("EVADE #%d %s: ", evades, name_.Shown());
            t.Add("%s | invulnerable ", result_[0] ? result_ : best ? Why(*best) : "no attack of a monster came near");
            if (safeFrom_ < 0) t.Add("never");
            else t.Add("%.2f to %.2f s", safeFrom_, safeTo_);
            if (best) Add(t, "", *best);
            if (other) Add(t, SeenName(*other), *other);
            t.Add(" | moved %.0f cm, attacks looked at %d%s%s", moved_, number, why[0] ? ", " : "", why);
            if (boxes_) t.Add(", parts not measured %d", boxes_);
            if (lost_) t.Add(", no room for %d", lost_);
            Detail("%s", t.s);
            if (lines_ == kMostLines) Detail("EVADE: no more of these lines in this log, so that there is room for the rest");
        }
        result_[0] = 0;
        started_ = false;
    }
    const char* Why(const Swing& s) const {
        if (s.state == Swing::Hit) return "it hit him";
        if (s.state == Swing::NotOver) return "it still came closer";
        if (s.state == Swing::Near) return "it had not passed him yet";
        if (s.state == Swing::Past) return "it had just passed him, see the next one";
        if (s.state == Swing::Told) return "it went through him (see DODGE)";
        if (s.state == Swing::Hurt || (hurt_ && s.closest <= reach_)) return "another attack hit him";
        if (s.closest > reach_) return s.closestStart > 0 ? "too far away" : "it went over the place where he began, but too far away from him";
        return s.came ? "too late" : "it was not on its way to him";
    }
    static const char* SeenName(const Swing& s) {
        return !s.judged ? "too far" : s.weak ? "too weak" : s.seen == kDodged ? "hits again and again" : kSeenNames[s.seen];
    }
    template <int N> void Add(TextOf<N>& t, const char* what, const Swing& s) const {
        t.Add(" | %s%s%sclosest %.0f cm at %.2f s, to where it began ", what[0] ? "not counted, " : "", what, what[0] ? ": " : "", s.closest,
              s.closestAt - began_);
        if (s.closestStart == FLT_MAX) t.Add("?");
        else t.Add("%.0f cm", s.closestStart);
        if (s.Counts() && s.counted == FLT_MAX) t.Add(", counted never");
        else if (s.Counts()) t.Add(", counted %.0f cm at %.2f s", s.counted, s.countedAt - began_);
        if (s.hitAt) t.Add(", hit him at %.2f s", s.hitAt - began_);
        if (!s.judged || s.seen != kDodged) return;
        int monster = -1;
        if (!Read(s.d.owner + addr::Monster::kType, monster)) monster = -1;
        t.Add(", monster %d in %d:%d %s, attack %d, kind %d, damage %.0f+%.0f, number %d", monster, s.d.ownerSet, s.d.ownerId,
              ActionText(s.d.owner, s.d.ownerSet, s.d.ownerId).Shown(), s.d.index, s.d.kind, s.d.damage, s.d.fixed, s.number);
    }

    bool on_ = false, moving_ = false, hurt_ = false, started_ = false;          // started_: result_ says so
    ActionText name_;
    int looks_ = 0, parts_ = 0, boxes_ = 0, lost_ = 0, told_ = 0, lines_ = 0;
    float reach_ = 0, moved_ = 0;
    double began_ = 0, lookedAt_ = 0, safeFrom_ = -1, safeTo_ = -1;
    Body start_;
    Swing swings_[64];
    char result_[240] = "";
};
NearMisses gNear;

using PhysicsFn = u64 (*)(u64 world, u64, u64, u64);
PhysicsFn gGamePhysics;
std::atomic<unsigned long> gMainThread;
std::atomic<bool> gOtherThread;                      // the game works in another way than expected: not used then
u64 OnPhysics(u64 world, u64 b, u64 c, u64 d) {
    if (GetCurrentThreadId() != gMainThread) gOtherThread = true;
    else if (gNear.Looking()) gNear.Look(world);
    return gGamePhysics(world, b, c, d);
}

// ---------- the world slowly, the own hunter (nearly) as fast as ever. Only alone ----------
// How the time goes. In every frame the game works out how much time has gone by, multiplies it with one number (sMhMain +0xA4, normally 1) and
// stores it (+0x94). The units of the game stand in 64 lines. Before a line is updated, that time is multiplied with a number of the line (normally
// 1, and nothing in the game ever changes it), and each unit gets the result as its own time of the frame (+0x6C and +0x68). A unit's whole update
// lives on these two: motion, movement, timers, the invulnerability of an evade, the time in which a button counts.
// So: the number of the game goes to 0.3, and the number of the line that the hunter stands in goes to 1 / 0.3. The world gets 0.3 of the time, and
// he gets the full time, in every part of his update alike. The same for the line of his weapon and that of his camera.
//
// Rules: written only where the game's own value (exactly 1) stands; taken back only where this mod's value still stands; when somebody else has
// written there, he keeps it and this mod lets go. The end is measured with the clock of the PC, never with that of the game, and a second thread
// watches it.
//
// Two threads can put it back: the main thread and the watch. Whoever gets "turn_" does it. Nobody ever waits for it: the main thread leaves out one
// frame while the watch puts everything back, and the watch comes again 0.1 s later. "on" goes off last, when everything is back.
class SlowTime {
public:
    std::atomic<bool> on{false};
    char ownProblem[200] = "";                       // why the hunter is slow too, or ""
    double began = 0;
    bool ownProven = false;                          // seen at least once in this game start
    bool ownFailed = false;                          // the numbers of the lines do not do what they should: not used again

    // No reason = the time is slow now. own: 0 = the hunter is slowed too, else his speed (1 = normal).
    Reason Begin(const World& w, float world, double seconds, double own, double now) {
        const Turn turn(turn_);
        float speed;
        if (!turn.mine || on) return Because(kBroken, "it is on already");
        if (!IsMain(w.main) || !Read(w.main + kGameSpeed, speed)) return Because(kBroken, "the speed of the game is not readable");
        if (speed != 1) return Because(kTimeUsed, "the game does not run at its normal speed (%g)", speed);
        main_ = w.main;
        units_ = w.units;
        world_ = world;
        own_ = own;
        soft_ = std::min(0.5, seconds / 3);          // the way back to normal: the last 0.5 s, or the last third of a very short one
        count_ = wrong_ = frames_ = 0;
        nextCamera_ = now + kCameraEvery;
        ownProblem[0] = 0;
        if (own > 0 && !FindLines(w)) count_ = 0;
        worldWritten_ = 1;
        began = now;
        ends_ = now + seconds;
        on = true;
        Reason bad = WriteSpeeds(world);
        if (bad) PutBackInside("it could not begin");
        TellWatch();
        return bad;
    }

    // Every frame, before the game works out the time. No reason = it goes on, or it has just ended by itself (on is then false).
    Reason Step(const World& w, double now) {
        const Turn turn(turn_);
        if (!turn.mine || !on) return {};
        float speed = 0;
        Reason bad;
        if (!Read(main_ + kGameSpeed, speed) || speed != worldWritten_) {
            bad = Because(kTimeUsed, "the speed of the game is %g, this mod had written %g", speed, worldWritten_);
            PutBackInside("somebody else has changed the speed of the game");
        } else {
            CheckEffect(w.player);
            const double left = ends_ - now;
            if (left > 0 && now >= nextCamera_) CheckCamera(now);
            if (left <= 0) PutBackInside("the time is over");
            else if ((bad = WriteSpeeds(WorldAt(left)))) PutBackInside("a speed could not be written");
        }
        TellWatch();
        return bad;
    }

    void PutBack(const char* why) {                  // main thread
        const Turn turn(turn_);
        if (!turn.mine) return;                      // the watch is just doing it
        PutBackInside(why);
        TellWatch();
    }

    // The watch, from its own thread: the end is also looked at from outside of the game's frames.
    void Watch(const std::atomic<double>& lastTick) {
        constexpr double kLateEnd = 0.3, kNoFrames = 0.5;
        const auto late = [&] { return Seconds() > ends_ + kLateEnd; };
        const auto gap = [&] { return Seconds() - lastTick; };
        if (!on && leftCount_) TryAgain();
        if (!on || (!late() && gap() <= kNoFrames)) return;
        const Turn turn(turn_);
        if (!turn.mine) return;                      // the main thread works on it, so it is there
        const bool tooLong = late();                 // asked once more: it may have ended, and begun anew, since then
        const double silent = gap();
        if (!tooLong && silent <= kNoFrames) return;
        char why[80] = "the watch: it lasted too long";
        if (!tooLong) std::snprintf(why, sizeof why, "the watch: no frame for %s s", Num(silent).s);
        PutBackInside(why);
    }

    // What the last end was. The watch does not write to the log itself, so that the main thread never waits for its file.
    void TellWatch() {
        if (!said_.load(std::memory_order_acquire)) return;
        Detail("%s", end_.s);
        said_ = false;
    }

private:
    struct Turn {
        SRWLOCK& lock;
        const bool mine;
        explicit Turn(SRWLOCK& l) : lock(l), mine(TryAcquireSRWLockExclusive(&l)) {}
        ~Turn() { if (mine) ReleaseSRWLockExclusive(&lock); }
    };
    struct Line { int line; bool full; float written; };
    struct Left { u64 pointer, object, at; float written; };     // a number that could not be put back: written stands at "at" in the object

    float WorldAt(double left) const {               // the speed of the world so many seconds before the end
        if (left >= soft_) return world_;
        const double x = 1 - left / soft_;           // 0 to 1
        return static_cast<float>(world_ + (1 - world_) * x * x * (3 - 2 * x));
    }
    // The number for a line, so that its units run at "own" of their normal speed (never slower than the world).
    static float LineAt(float world, double own) { return static_cast<float>(std::max<double>(own, world) / world); }
    u64 AddressOf(const Line& l) const { return units_ + static_cast<u64>(l.line) * kLineSize + kLineScale; }

    // The lines of the hunter, his weapon and his camera. A line with monsters or shells in it can not be used.
    bool FindLines(const World& w) {
        if (!IsUnits(w.units)) return Problem("", "the lines of units are not there"), false;
        if (!AddLine(w, w.player, false)) return Problem("your hunter: ", bad_), false;
        const struct { const char* name; u64 unit; bool full; } others[] = {{"the weapon", Get<u64>(w.player + kWeapon), false},
                                                                           {"the camera", Get<u64>(w.player + kCamera), true}};
        for (const auto& o : others) {
            const bool alive = Alive(o.unit);
            if (!alive || !AddLine(w, o.unit, o.full)) Detail("  %s stays at the speed of the world: %s", o.name, alive ? bad_ : "not there");
        }
        return true;
    }
    void Problem(const char* of, const char* what) { std::snprintf(ownProblem, sizeof ownProblem, "%s%s", of, what); }

    __attribute__((format(printf, 2, 3))) bool No(const char* format, ...) {
        va_list args;
        va_start(args, format);
        std::vsnprintf(bad_, sizeof bad_, format, args);
        va_end(args);
        return false;
    }
    bool AddLine(const World& w, u64 unit, bool full) {          // false = it can not be used, and bad_ says why
        int line = 0;
        if (!Read(unit + kUnitLine, line) || line < 0 || line >= kLineCount) return No("it stands in no usable line (%d)", line);
        for (int i = 0; i < count_; ++i) if (lines_[i].line == line) return true;
        const u64 at = w.units + static_cast<u64>(line) * kLineSize;
        if (!IsA(at + kLineObject, kLineTable)) return No("line %d is not the expected object", line);
        float scale = 0;
        if (!Read(at + kLineScale, scale) || scale != 1) return No("line %d does not have its normal time (%g)", line, static_cast<double>(scale));
        if (!Writable(at + kLineScale, 4)) return No("line %d is not writable", line);
        int units = 0;
        bool found = false;
        for (u64 u = Get<u64>(at + kLineFirst); u; u = Get<u64>(u + kNextUnit)) {
            u32 flags;
            if (++units > 4000) return No("line %d has no end", line);
            found |= u == unit;
            if (!Read(u + kUnitFlags, flags)) return No("a unit of line %d is not readable", line);
            if (flags & (kIsMonster | kIsShell)) return No("line %d also holds monsters or their shots", line);
        }
        if (!found) return No("it does not stand in line %d", line);
        Detail("  line %d: %d unit(s), %s", line, units, full ? "camera, always normal speed" : "speed of the hunter");
        lines_[count_++] = {line, full, 1};
        return true;
    }

    // A shot that comes into the camera's line in the middle of the slow time would fly at its normal speed, while the monster that shot it is slow.
    // Only that line is looked at again: it is short (8 to 17 units), and shots do come into it. The two others are long, and no shot was ever seen
    // in them.
    void CheckCamera(double now) {
        nextCamera_ = now + kCameraEvery;
        for (int i = 0; i < count_; ++i) {
            Line& l = lines_[i];
            if (!l.full || !HasOthers(l.line)) continue;
            TextOf<80> how;
            PutLineBack(l, how);
            Detail("  line %d %s: a monster or a shot has come into it. The camera goes at the speed of the world from now on", l.line, how.s);
            std::copy(lines_ + i + 1, lines_ + count_, lines_ + i);
            --count_;
            return;
        }
    }
    bool HasOthers(int line) const {
        int units = 0;
        u32 flags;
        for (u64 u = Get<u64>(units_ + static_cast<u64>(line) * kLineSize + kLineFirst); u && ++units <= 4000; u = Get<u64>(u + kNextUnit)) {
            if (!Read(u + kUnitFlags, flags)) return false;
            if (flags & (kIsMonster | kIsShell)) return true;
        }
        return false;
    }

    Reason WriteSpeeds(float world) {
        if (!IsMain(main_)) return Because(kBroken, "the main object of the game is another one");
        for (int i = 0; i < count_; ++i) {
            Line& l = lines_[i];
            float now = 0;
            if (!Read(AddressOf(l), now) || now != l.written)
                return Because(kTimeUsed, "the time of line %d is %g, this mod had written %g", l.line, now, l.written);
            l.written = LineAt(world, l.full ? 1 : own_);        // first the note, then the write: what stands there can always be taken back
            if (l.written != now && !Put(AddressOf(l), l.written)) {
                l.written = now;                     // that is what still stands there
                return Because(kBroken, "the time of line %d can not be written", l.line);
            }
        }
        const float before = worldWritten_;
        worldWritten_ = world;
        if (world != before && !Put(main_ + kGameSpeed, world)) {
            worldWritten_ = before;
            return Because(kBroken, "the speed of the game can not be written");
        }
        return {};
    }

    // Does the hunter really get the time that was given to him?
    void CheckEffect(u64 player) {
        constexpr int kLooksWrong = 6;
        if (!count_ || ++frames_ < 3) return;
        // both are from the frame that has just gone by, which ran with the numbers written now
        float game, own;
        if (!Read(main_ + kFrameTime, game) || !Read(player + kUnitTime, own) || !(game > 0)) return;
        const float expected = game * lines_[0].written;
        if (std::fabs(own - expected) <= expected * 0.02f) {
            if (!ownProven)
                Detail("PROVEN: the frame is %s for the world and %s for the hunter (in 60ths of a second)", Num(game, 4).s, Num(own, 4).s);
            ownProven = true;
            wrong_ = 0;
            return;
        }
        if (++wrong_ < kLooksWrong) return;
        Detail("NOT AS EXPECTED: the frame is %s for the world and %s for the hunter, %s was expected. He keeps the speed of the world from now on",
               Num(game, 4).s, Num(own, 4).s, Num(expected, 4).s);
        ownFailed = true;
        TextOf<80> how;
        for (int i = 0; i < count_; ++i) PutLineBack(lines_[i], how);
        count_ = 0;
    }

    void PutBackInside(const char* why) {
        if (!on) return;
        const u64 at = main_ + kGameSpeed;
        float now;
        end_ = {};
        end_.Add("NORMAL TIME: %s. The world ", why);
        // Not IsMain: somebody may have given it another table in the meantime. While the game's pointer names it, the number is the game's speed
        const Left world{Exe() + addr::kSMhMainPtr, main_, at, worldWritten_};
        if (Get<u64>(world.pointer) != main_ || !Read(at, now)) end_.Add("gone"), Keep(world);
        else if (now != worldWritten_) end_.Add("left alone, somebody else wrote %s", Num(now, 4).s);
        else if (now == 1 || Put(at, 1.0f)) end_.Add("back to 1");
        else end_.Add("NOT WRITTEN"), Keep(world);
        for (int i = 0; i < count_; ++i) {
            end_.Add("%s line %d ", i ? "," : ";", lines_[i].line);
            PutLineBack(lines_[i], end_);
        }
        count_ = 0;
        worldWritten_ = 1;
        said_.store(true, std::memory_order_release);
        on = false;
    }
    template <int N> void PutLineBack(Line& l, TextOf<N>& how) {
        const u64 at = AddressOf(l);
        const Left line{Exe() + addr::kSMhUnitPtr, units_, at, l.written};
        float now;
        if (!IsUnits(units_) || !Read(at, now)) how.Add("gone"), Keep(line);
        else if (now != l.written) how.Add("left alone, somebody else wrote %s", Num(now, 4).s);
        else if (now == 1 || Put(at, 1.0f)) how.Add("back to 1");
        else how.Add("NOT WRITTEN"), Keep(line);
    }

    // What could not be put back is tried again by the watch, ten times a second, until somebody else's number stands there or it works.
    void Keep(const Left& what) {
        int i = 0;
        while (i < leftCount_ && left_[i].at != what.at) ++i;
        if (i == static_cast<int>(std::size(left_))) return;
        left_[i] = what;
        leftCount_ = std::max<int>(leftCount_, i + 1);
    }
    void TryAgain() {
        const Turn turn(turn_);
        if (!turn.mine || on) return;
        int kept = 0, back = 0;
        for (int i = 0; i < leftCount_; ++i) {
            const Left what = left_[i];
            const u64 object = Get<u64>(what.pointer);
            float now;
            if (object && object != what.object) continue;       // the game has another one now
            if (!object || !Read(what.at, now)) left_[kept++] = what;
            else if (now == what.written) Put(what.at, 1.0f) ? void(++back) : void(left_[kept++] = what);
        }
        leftCount_ = kept;
        if (!back || said_) return;
        end_ = {};
        end_.Add("NORMAL TIME: %d number(s) back to 1 after all, %d left", back, kept);
        said_.store(true, std::memory_order_release);
    }

    SRWLOCK turn_ = SRWLOCK_INIT;
    std::atomic<double> ends_{0};
    u64 main_ = 0, units_ = 0;
    float world_ = 1, worldWritten_ = 1;
    static constexpr double kCameraEvery = 0.1;
    double own_ = 0, soft_ = 0, nextCamera_ = 0;
    Line lines_[3];
    Left left_[8];
    std::atomic<int> leftCount_{0};
    char bad_[160] = "";
    int count_ = 0, wrong_ = 0, frames_ = 0;
    TextOf<400> end_;
    std::atomic<bool> said_{false};                  // end_ is not in the log yet
};
SlowTime gSlow;

// ---------- the own attacks faster for a time. With other hunters ----------
// The game multiplies the speed of the hunter's motion with a factor (+0xE180) that it sets back to 1 in every frame, right after it was used. So a
// factor written before the frame counts for that frame only: nothing adds up, the short stops when a hit lands stay, and what Attack Faster with Any
// Weapon does comes on top. Lance Pierce Flurry (same author) uses the same factor: the base multiplies the two, whoever comes first.
// A mod that holds the speed of the motion itself (DualBladesSpeed, two claw moves of SnsClawInstant) wins over this factor.
class FastAttacks {
public:
    bool on = false;
    int frames = 0, busy = 0;                        // the factor was written / the factor was in use by somebody else

    void Begin(u64 player, float factor, double seconds, double now) {
        player_ = player;
        factor_ = factor;
        ends_ = now + seconds;
        frames = busy = 0;
        on = true;
    }
    void Step(u64 player, double now) {
        TakeBack();
        if (player != player_ || now >= ends_) return void(on = false);
        const int set = Get<int>(player + kActionNow), id = Get<int>(player + kActionNow + 4);
        float before, after;
        if (!IsAttack(set, ActionText(player, set, id)) || !Read(player + kSpeedFactor, before)) return;
        if (!IsFree(before)) return void(++busy);
        SpeedFactor(player, factor_);
        if (Read(player + kSpeedFactor, after) && after != before) ++frames;
    }
    void Stop() {
        if (on) TakeBack();
        on = false;
    }

private:
    // Only for a frame in which the game did not update the hunter: then the factor still stands there.
    void TakeBack() { if (IsA(player_, addr::kuPlayerTable) && Alive(player_)) UndoSpeedFactor(player_); }
    // The game's own number is 1. Dual Blades in demon mode have another one there: that one is left alone.
    static bool IsFree(float factor) {
        const Shared* const s = SharedBlock();
        return factor == 1 || (s && factor == s->speedWritten && s->speedGame == 1);
    }

    u64 player_ = 0;
    float factor_ = 1;
    double ends_ = 0;
};
FastAttacks gFast;

// ---------- the log: counters for the summary ----------
char gOff[kParts][400];                              // why a part is switched off, "" = it can be used
char gOffReason[400];                                // why the mod does nothing until the game is restarted, "" = it works
bool Usable(Part part) { return !gOff[part][0]; }

struct Count { char what[220]; int n; };
constexpr int kMostCounts = 40;                      // what comes after them is counted together
Count gCounts[kMostCounts + 1];
int gCountsUsed;

__attribute__((format(printf, 1, 2))) void CountOne(const char* format, ...) {
    if (!LogOn()) return;
    char what[sizeof Count::what];
    va_list args;
    va_start(args, format);
    std::vsnprintf(what, sizeof what, format, args);
    va_end(args);
    int at = 0;                                      // in the order of the names
    while (at < gCountsUsed && std::strcmp(gCounts[at].what, what) < 0) ++at;
    if (at < gCountsUsed && !std::strcmp(gCounts[at].what, what)) return void(++gCounts[at].n);
    if (gCountsUsed == kMostCounts) return void(++gCounts[kMostCounts].n);
    std::copy_backward(gCounts + at, gCounts + gCountsUsed, gCounts + gCountsUsed + 1);
    ++gCountsUsed;
    std::memcpy(gCounts[at].what, what, sizeof what);
    gCounts[at].n = 1;
}
void ForgetCounts() {
    for (Count& c : gCounts) c = {};
    gCountsUsed = 0;
}

// what the mod knows and has done
u64 gHunter, gComp;                                  // the own hunter and his part for contacts, both or none
bool gWasSlow, gWasFast;
World gWorld;
double gReadyAt, gLastStart = -100;
u64 gLastAttacker;
int gLastNumber;
Reason gRefused;                                     // why the newest dodge did not start it
int gDodges, gStarts, gFastStarts, gRefusals, gLinesNow, gNotWritten;
double gLinesSince;

void AddSteps(TextOf<900>& t) {                      // how far it has come: the first lines were perhaps written before the log was switched on
    t.Add("STEP 1 ok, hook set; ");
    t.Add("%s; parts switched off:", gHunter ? "STEP 2 ok, the own hunter is there" : "STEP 2 not reached, the own hunter is not found");
    const int empty = t.length;
    constexpr const char* kNames[kParts] = {"OwnSpeed", "NoSecondHit", "Attacks", "Guard", "WellTimed", "NearMiss"};
    for (int i = 0; i < kParts; ++i) if (gOff[i][0]) t.Add("%s %s: %.120s", t.length == empty ? "" : " /", kNames[i], gOff[i]);
    t.Add("%s%s", t.length == empty ? " none" : "", gSlow.ownFailed ? "; own speed FAILED before" : "");
}

int gQuestId = -1;
void Summary(const char* why) {
    if (!LogOn()) return;
    TextOf<900> t;
    AddSteps(t);
    Detail("SUMMARY %s, quest %d | %s", why, gQuestId, t.s);
    t = {};
    t.Add("contacts of all kinds about %lld, with the own hunter while invulnerable:", gContacts.load());
    for (int i = 0; i < kSeenCount; ++i) if (const long long n = gSeen[i]) t.Add(" %s=%lld", kSeenNames[i], n);
    t.Add(" (lost %lld) | dodges %d, slow %d, faster attacks %d, refused %d", gLost.load(), gDodges, gStarts, gFastStarts, gRefusals);
    const char* const own = gSlow.ownFailed ? "FAILED" : gSlow.ownProven ? "proven" : "not seen yet";
    Detail("SUMMARY %s | own speed %s, lines not written %d", t.s, own, gNotWritten);
    t = {};
    for (int i = 0; i < gCountsUsed; ++i) {
        t.Add(" [%s]=%d", gCounts[i].what, gCounts[i].n);
        if (t.length < 600 && i + 1 < gCountsUsed) continue;     // a line of the log has at most 1000 letters
        Detail("SUMMARY counts:%s", t.s);
        t = {};
    }
    if (const int n = gCounts[kMostCounts].n) Detail("SUMMARY counts: [others]=%d", n);
    if (!gCountsUsed) Detail("SUMMARY counts: none");
    if (gNear.evades) Detail("SUMMARY evades %d", gNear.evades);       // evades, not contacts: one evade can have many of these
    ForgetCounts();
}

// ---------- quests and the field ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The field
// starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on an
// expedition.
QuestWatch gQuestWatch;
bool gFirstLook = true, gInQuest, gInField;          // gInQuest: in a quest, an expedition or the Guiding Lands
int gStage = -1;
double gFieldFrom;

bool Allowed() { return On(kEnabled) && gInQuest; }

void PutEverythingBack(const char* why) {
    gLooking = false;
    gSlow.PutBack(why);
    gFast.Stop();
    gNoted.GiveAllBack(gComp);
    gNear.Stop();
}

void BeginQuest(int quest, bool field) {
    gQuestId = quest;
    gInQuest = true;
    gInField = field;
    ForgetCounts();
    if (field) Detail("QUEST -1 start (in the field without a quest, stage %d)", gStage);
    else Detail("QUEST %d start", quest);
    gDodges = gStarts = gFastStarts = gRefusals = gNotWritten = gNear.evades = 0;
    gRefused = {};
    gReadyAt = 0;
    for (auto& n : gSeen) n = 0;
}

void EndQuest(const char* why) {
    if (!gInQuest) return;
    gInQuest = gInField = false;
    gFieldFrom = Seconds() + 10;
    PutEverythingBack(why);
    Summary(why);
}

void StepQuest() {
    if (gFirstLook) {
        QuestState q;
        if (!GetQuest(q)) return;
        gFirstLook = false;
        if (q.state == addr::Quest::Running) BeginQuest(q.id, false);
    }
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        if (e == QuestEvent::Entered) {
            EndQuest("quest a new quest started");
            BeginQuest(gQuestWatch.id, false);
        } else if (!gInField) {         // in the field these can only be about a quest that was posted there, and the field goes on
            if (e == QuestEvent::Left) EndQuest("quest leave");
            if (e == QuestEvent::Returned) EndQuest("quest return");
            if (e == QuestEvent::Abandoned) EndQuest("quest abandon");
            if (e == QuestEvent::Cancelled) EndQuest("quest cancel");
        }
    }
}

void StepField(double now, bool hunter) {
    const int stage = Stage();
    if (stage != gStage) {
        char why[80];
        std::snprintf(why, sizeof why, "quest field left, stage %d -> %d", gStage, stage);
        if (gInField) EndQuest(why);
        gStage = stage;
        gFieldFrom = now;
    }
    const bool field = stage >= 101 && stage <= 109;             // the open regions, 109 = the Guiding Lands
    if (!gInQuest && hunter && field && now >= gFieldFrom && StageLoaded()) BeginQuest(-1, true);
}

// ---------- what starts it ----------
Reason StartInside(const char* cause, double now) {
    World w;
    Company company;
    if (Reason bad = Look(w, company)) return bad;
    if (w.player != gHunter) return Because(kBroken, "the game's own hunter is another one");
    gWorld = w;
    const float seconds = gSettings[kSeconds].F();
    if (company.alone) {
        const float world = gSettings[kWorldSpeed].F(), own = gSettings[kOwnSpeed].F();
        const bool keep = On(kKeepOwnSpeed) && !gSlow.ownFailed && Usable(kOwnSpeedPart);
        if (Reason bad = gSlow.Begin(w, world, seconds, keep ? own : 0, now)) return bad;
        ++gStarts;
        gWasSlow = true;                             // so that an end in the very next frame counts as one too
        TextOf<240> hunter;
        if (keep && !gSlow.ownProblem[0]) hunter.Add("x%s", Num(own).s);
        else hunter.Add("as the world%s%s", keep ? ", because " : "", gSlow.ownProblem);
        Detail("SLOW #%d by %s: world x%s for %s s, hunter %s | %s", gStarts, cause, Num(world).s, Num(seconds).s, hunter.s, company.info.s);
        return {};
    }
    if (!On(kFasterAttacks)) return Because(kNotAlone, "not alone (%s), and the faster attacks are switched off", company.why.s);
    if (!Usable(kAttacksPart)) return Because(kBroken, "not alone, and the part for faster attacks can not be used");
    const float factor = gSettings[kAttackSpeed].F();
    gFast.Begin(gHunter, factor, seconds, now);
    ++gFastStarts;
    gWasFast = true;
    Detail("FASTER ATTACKS #%d by %s: x%s for %s s | %s; %s", gFastStarts, cause, Num(factor).s, Num(seconds).s, company.why.s, company.info.s);
    if (On(kShowText)) {
        char text[40];
        std::snprintf(text, sizeof text, "Faster attacks: %s s", Num(seconds, 1).s);
        Notice(text, nullptr, 1.5f);                 // the texts over the game are English in both languages
    }
    return {};
}

// "" = it has begun, else why not (for the log). The reason for the player goes to the settings screen.
void TryStart(const char* cause, double now, char (&why)[240]) {
    const char* const wait = gSlow.on || gFast.on ? "it is on already" : now < gReadyAt ? "cooldown" : nullptr;
    if (!wait) {
        gRefused = StartInside(cause, now);
        if (gRefused) ++gRefusals;
    }
    std::snprintf(why, sizeof why, "%s", wait ? wait : gRefused ? gRefused.Log() : "");
}

void WriteDodge(const Dodge& d, const ActionText& action, const char* why, const char* noted) {
    const double now = Seconds();
    if (now - gLinesSince > 1) {
        gLinesSince = now;
        gLinesNow = 0;
    }
    if (++gLinesNow > 20) return void(++gNotWritten);
    int monster = -1;
    if (!Read(d.owner + addr::Monster::kType, monster)) monster = -1;
    TextOf<700> t;
    t.Add("DODGE #%d %s%s%s | in %d:%d %s, invulnerable time %s%s, ", gDodges, why[0] ? "did not start it: " : "started it", why, noted, d.set, d.id,
          action.Shown(), Num(d.evadeTime).s, d.repeats ? ", hits again" : "");
    t.Add("8948 0x%X, 8950 0x%X | monster %d in %d:%d ", d.special, d.mantle, monster, d.ownerSet, d.ownerId);
    t.Add("%s, attack %d, kind %d, ", ActionText(d.owner, d.ownerSet, d.ownerId).Shown(), d.index, d.kind);
    t.Add("damage %s+%s, number %d, groups 0x%X/0x%X, ", Num(d.damage, 2).s, Num(d.fixed, 2).s, d.number, d.attackGroups, d.bodyGroups);
    Detail("%sthread %lu, %.1f ms ago", t.s, d.thread, (now - d.at) * 1000);
}

void OnDodge(const Dodge& d, double now) {
    if (!Allowed() || d.player != gHunter) return;
    const ActionText action(d.player, d.set, d.id);
    const bool evade = IsEvade(action), attack = !evade && IsAttack(d.set, action);
    const bool same = d.number == gLastNumber && d.attacker == gLastAttacker && now - gLastStart < 15;
    ++gDodges;
    if (evade) gNear.Through(d.number);
    const char* const no = d.mantle & kMantleDodges ? "the mantle dodged by itself" :
                           !(d.special & kInvulnerable) ? "not the invulnerability of a move" :
                           !evade && !attack ? "no evade" :
                           !On(evade ? kOnEvade : kOnInvulnerableAttack) ? "switched off" : same ? "still the same attack" : nullptr;
    char why[240] = "";
    if (no) std::snprintf(why, sizeof why, "%s", no);
    else TryStart(evade ? "an evade" : "an attack that a hit goes through", now, why);
    if (!why[0]) {
        gLastNumber = d.number;
        gLastAttacker = d.attacker;
        gLastStart = now;
        if (evade) gNear.Result(d.number, "an attack went through him, started it (see DODGE)", true);
    }
    const char* noted = "";
    if (gSlow.on && (evade || attack) && On(kNoSecondHit) && Usable(kNoSecondHitPart))
        noted = gNoted.Add(gComp, d, now) ? ", it can not hit any more" : ", NOT NOTED as taken";
    CountOne("%s%s", why[0] ? "dodges that did not: " : "dodges that started it", why);
    if (LogOn() && !(same && why[0])) WriteDodge(d, action, why, noted);
}

// ---------- near misses, once per frame ----------
ActionWatch gEvadeWatch;

void SwitchNearOff(const char* why) {
    std::snprintf(gOff[kNearPart], sizeof gOff[kNearPart], "%s", why);
    Log("part NearMiss is switched off: %s", why);
}

void WatchEvades(double now) {                       // before the dodges of the last frame: they belong to the evade that has begun in it
    const int choice = std::clamp(gSettings[kNearMiss].I(), 0, static_cast<int>(std::size(kReach)) - 1);
    if (gOtherThread && Usable(kNearPart)) SwitchNearOff("the game works out its contacts in another thread");
    Action before, action;
    const bool changed = gEvadeWatch.Poll(gHunter, before, action);
    if (!Allowed() || !gHunter || !choice || !On(kOnEvade) || !Usable(kNearPart)) return gNear.Stop();
    gNear.Pause(now);
    if (!changed) return;
    const ActionText name(gHunter, action.set, action.id);
    if (IsEvadeMove(name)) return gNear.Begin(name, now, kReach[choice]);
    gNear.Moves(false);
    if (name.Has("::DAMAGE_") && !IsPushBack(name)) gNear.Hurt();
}

void StepNearMisses(double now) {
    for (Swing s; gNear.Next(s);) {
        char why[240] = "still the same attack";
        if (s.number != gLastNumber || s.d.attacker != gLastAttacker || now - gLastStart >= 15) TryStart("a near miss", now, why);
        if (!why[0]) {
            gLastNumber = s.number;
            gLastAttacker = s.d.attacker;
            gLastStart = now;
        }
        const char* noted = "";                      // the same swing, which now lasts longer, can not hit him any more. As after a dodge
        if (!why[0] && gSlow.on && On(kNoSecondHit) && Usable(kNoSecondHitPart)) {
            const bool done = gNoted.Add(gComp, s.d, now);
            noted = done ? ", it can not hit any more" : ", NOT NOTED as taken";
            if (done) gNear.Noted(s.number);
        }
        CountOne("%s%s", why[0] ? "near misses that did not: " : "near misses that started it", why);
        char text[320];
        std::snprintf(text, sizeof text, "%s%s%s%s", why[0] ? "near miss, did not start it: " : "near miss, started it", why, noted,
                      s.byPlace ? " (it went over the place where he began)" : "");
        gNear.Result(s.number, text, !why[0]);
    }
    gNear.Step(now);
}

// ---------- guards: read from what the game leaves behind after a hit ----------
int gCodeBefore;
bool gPushedBefore;
float gLeftBefore = FLT_MAX;
double gLastGuard = -100;

bool IsGuardCode(int code) { return (code >= 0x25 && code <= 0x2A) || (code >= 0x48 && code <= 0x4A); }

void OnGuard(const char* what, bool counts, double now) {
    char why[240] = "switched off";
    if (counts) TryStart(what, now, why);
    CountOne("%s: %s", what, why[0] ? why : "started it");
    Detail("GUARD: %s, %s%s", what, why[0] ? "did not start it: " : "started it", why);
}

void WatchGuards(double now) {
    if (!gHunter || !Allowed() || !(On(kOnGuard) || On(kOnWellTimedGuard) || LogOn())) return;
    // the number of the reaction stands there from the hit until the hunter's next update, so it is seen in between
    const int code = Get<int>(Get<u64>(gHunter + kDamagePart) + kDamageCode);
    const bool pushed = IsPushBack(ActionText(gHunter, Get<int>(gHunter + kActionNow), Get<int>(gHunter + kActionNow + 4)));
    const bool guard = Usable(kGuardPart) && ((IsGuardCode(code) && !IsGuardCode(gCodeBefore)) || (pushed && !gPushedBefore));
    gCodeBefore = code;
    gPushedBefore = pushed;
    // the time that is left of the bonus of Offensive Guard: it jumps up at a well-timed guard, and only then
    float left;
    if (!Read(Get<u64>(gHunter + kSkillPart) + kWellTimedLeft, left) || !std::isfinite(left)) left = FLT_MAX;
    const bool well = Usable(kWellTimedPart) && left != FLT_MAX && left > 0 && left > gLeftBefore + 0.1f;
    gLeftBefore = left;
    if (well) OnGuard("a well-timed guard", On(kOnWellTimedGuard) || On(kOnGuard), now);
    else if (guard && now - gLastGuard > 0.4) OnGuard("a guard", On(kOnGuard), now);
    if (guard) gLastGuard = now;
}

// ---------- every frame, before the game's own update ----------
std::atomic<double> gLastTick;                       // for the watch
u64 gPlayer;
double gNextLook;
bool gWasEnabled = true, gLogWasOn;

void FollowHunter() {
    u64 p = gPlayer, comp = 0;
    if (p && (!IsA(p, addr::kuPlayerTable) || !Alive(p) || !(Get<u32>(p + kStateWord) & 1))) p = 0;
    if (p && (!Read(p + kContacts, comp) || !comp || Get<u64>(comp + kCompUnit) != p)) p = 0;
    if (!p) comp = 0;
    if (p == gHunter && comp == gComp) return;
    gHunter = p;
    gComp = comp;
    gNear.Stop();
    gWatchedComp = 0;
    gWatchedPlayer = p;
    gWatchedComp = comp;
    gCodeBefore = 0;
    gLeftBefore = FLT_MAX;
    gPushedBefore = false;
    Detail("%s", p ? "STEP 2 ok: the own hunter and his body for hits are there" : "the own hunter is gone");
}

void StepEffects(double now) {
    World w;
    Company company;
    if (gSlow.on) {
        Reason stop = Look(w, company);
        if (!stop && w != gWorld) stop = Because(kMoved, "%s", kMoved.en);
        if (!stop && !company.alone) stop = Because(kNotAlone, "%s", company.why.s);
        if (stop) {
            gSlow.PutBack(stop.Log());
        } else if (Reason bad = gSlow.Step(w, now)) {
            gRefused = bad;
            Detail("it ended early: %s", bad.Log());
        }
    }
    if (gWasSlow && !gSlow.on) {
        gSlow.TellWatch();
        gReadyAt = now + gSettings[kCooldown].F();
        Detail("END after %s s of real time; the next one from %s s on", Num(now - gSlow.began).s, Num(gSettings[kCooldown].F()).s);
    }
    gWasSlow = gSlow.on;

    if (gFast.on) {
        if (Look(w, company) || w != gWorld) gFast.Stop();
        else gFast.Step(gHunter, now);
    }
    if (gWasFast && !gFast.on) {
        gReadyAt = now + gSettings[kCooldown].F();
        Detail("END of the faster attacks: %d frame(s) of attacks with the factor written, %d in which another mod or the game used it. "
               "A mod that holds the speed of the motion itself (DualBladesSpeed) wins over it", gFast.frames, gFast.busy);
    }
    gWasFast = gFast.on;
}

void Tick() {
    const double now = Seconds();
    gLastTick = now;
    gMainThread = GetCurrentThreadId();
    gSlow.TellWatch();
    StepQuest();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        gPlayer = MainPlayer();
        StepField(now, gPlayer != 0);
        if (On(kEnabled) != gWasEnabled) {
            gWasEnabled = !gWasEnabled;
            Detail("the mod was turned %s", gWasEnabled ? "on" : "off");
            if (!gWasEnabled) PutEverythingBack("the mod was turned off");
        }
    }
    if (LogOn() != gLogWasOn) {
        gLogWasOn = !gLogWasOn;
        TextOf<900> t;
        AddSteps(t);
        Detail("STATE when the log was opened: %s", t.s);
    }
    FollowHunter();
    gLooking = Allowed() && gHunter && (On(kOnEvade) || On(kOnInvulnerableAttack) || LogOn());
    StepEffects(now);
    gNoted.Step(gComp, gSlow.on, now);
    Dodge d;
    WatchEvades(now);
    for (int i = 0; i < 16 && TakeDodge(d); ++i) OnDodge(d, now);
    StepNearMisses(now);
    WatchGuards(now);
}

// The second look at the end of the slow time. The DLL is never unloaded, so the thread never ends.
DWORD WINAPI WatchThread(void*) {
    for (;;) {
        Sleep(100);
        gSlow.Watch(gLastTick);
    }
}

// ---------- start and stop ----------
// The code of the game that the mod stands on, compared at its known places. part: only this one is switched off when it is another one
struct CodePlace { Part part; const char* name; u64 at; const char* bytes; };
constexpr CodePlace kCode[] = {
    {kAll, "the contact function", kContactFunction,
     "4C 8B DC 41 57 48 81 EC 80 00 00 00 48 8B 81 A8 01 00 00 44 8B D2 4C 8B F9 48 85 C0 0F 84 02 05"},
    {kAll, "the attack and the body of a contact", 0x12D6DCD, "49 8B A8 B8 00 00 00 4D 89 6B E0 4D 8B A9 B8 00 00 00 48 89"},
    {kAll, "a contact that is switched on", 0x12D6DEE, "8B 8C 24 C8 00 00 00 48 8B 45 68 48 8B 04 C8 48 89 44 24 58"},
    {kAll, "the place that drops a hit on an invulnerable hunter", 0x12D6F54,
     "8B BE 98 01 00 00 40 F6 C7 02 74 28 0F BA E7 0E 73 0D 41 F7 86 98 01 00 00 00 20 00 00 75 15 41 F7 C4 03 00 02 00 74 0C F7 C3 8C 00 04 00 "
     "0F 85 90 02 00 00"},
    {kAll, "the hits that were already taken", 0x12D7105,
     "8B 55 70 48 8D 86 40 0A 00 00 33 C9 39 10 0F 84 FF 00 00 00 FF C1 48 83 C0 70 83 F9 20 72 ED F3"},
    {kAll, "whom an attack is meant for", 0x12DD091,
     "49 8B 81 A8 00 00 00 48 85 C0 74 36 8B 48 0C 85 C9 74 14 0F BA E7 0B 73 06 41 83 F8 07 74 23 44 0F A3 C1 73 1F EB 1B 85 D2 74 19 45 85 C0 "
     "74 14 41 8B C0 4A 8D 14 D0 42 80 BC 32 40 96 24 03 00"},
    {kAll, "the invulnerability of an evade", 0x1F6C2AC,
     "8B 47 08 C1 E8 1A A8 01 75 0A 44 0F 2F 83 64 E1 00 00 73 36 8B 8B 48 89 00 00 8B C1 0F BA E8 1B 89 83 48 89 00 00"},
    {kAll, "the own hunter", 0x1B4203B, "48 39 81 40 AE 00 00"},
    {kAll, "the speed of the game", 0x225FFFD,
     "F3 0F 59 B3 A4 00 00 00 48 8D 4C 24 70 33 D2 F3 0F 11 B3 94 00 00 00 F3 0F 5E F3 F3 0F 11 B3 A0 00 00 00"},
    {kOwnSpeedPart, "the time of a line of units", 0x221AD76,
     "F3 0F 10 89 94 00 00 00 F3 0F 10 41 58 48 8B 97 48 4A 00 00 F3 0F 59 8C 3E 9C 00 00 00 41 8B C0 48 C1 E0 04 48 89 95 98 00 00 00 "
     "F3 0F 11 8C 3E A0 00 00 00"},
    {kOwnSpeedPart, "the time of a unit", 0x2228F73,
     "48 63 47 10 48 8B CF 4C 69 C0 F8 00 00 00 48 8B 05 40 A9 EF 02 41 8B 94 00 A0 00 00 00 89 57 6C"},
    {kOwnSpeedPart, "the normal time of a line", 0x2217C82, "48 C7 43 64 00 00 80 3F 89 53 6C"},
    {kOwnSpeedPart, "the units of a line", 0x221B2E0, "48 8B 59 30 0F 18 0B E8 64 DC 00 00 48 8B CB 48 85 DB 75 EC"},
    {kNoSecondHitPart, "a free place for a hit that was taken", 0x12D5109,
     "4C 8D 81 40 0A 00 00 41 8B C1 4C 8B F1 45 39 08 0F 84 31 02 00 00 FF C0 49 83 C0 70 83 F8 20 72 EC"},
    {kNoSecondHitPart, "a place whose attack is over", 0x12D51C4, "45 38 B8 B1 00 00 00 75 48"},
    {kNoSecondHitPart, "the timer of a hit that was taken", 0x12DD592, "44 39 73 F8 74 74 80 7B 14 01 F3 0F 10 B7 E8 09 00 00"},
    {kNoSecondHitPart, "an attack that hits again", 0x12D716E, "80 B9 E0 00 00 00 00"},
    {kAttacksPart, "the speed of the hunter's motion", 0x1F65EC1,
     "F3 41 0F 10 8E 88 E1 00 00 49 8B CE F3 41 0F 59 8E 80 E1 00 00 F3 41 0F 59 8E 8C E1 00 00"},
    {kAttacksPart, "the factor that goes back to 1", 0x1F65F5C, "41 C7 86 80 E1 00 00 00 00 80 3F"},
    {kGuardPart, "the result of a guard", 0x121D423, "C7 47 6C 25 00 00 00"},
    {kNearPart, "the contacts of a frame", 0x248A2B0,
     "48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 83 EC 20"},
    {kNearPart, "the world of the contacts", 0x22D148F,
     "48 8D 8B E8 84 00 00 E8 15 8E 1B 00"},
    {kNearPart, "the layers of the contacts", 0x248A2F0,
     "8B 4B 28 3B FE 73 35 48 8B 43 20 49 8B 04 06 48 85 C0 74 28 3B 48 08 72 04 33 C9 EB 08 48 8B 40 18 48 8B 0C C8 48 85 C9 74 12"},
    {kNearPart, "the lists of the attacks", 0x2489180,
     "48 C1 E5 05 48 81 C5 38 09 00 00 48 03 FD"},
    {kNearPart, "what is noted about an attack", 0x24891B8,
     "48 8B 84 24 98 00 00 00 48 89 43 10 48 8B 84 24 A0 00 00 00 48 89 43 18 48 8B 84 24 A8 00 00 00 48 89 43 20 48 8B 84 24 B0 00 00 00 48 89 "
     "43 28 8B 84 24 B8 00 00 00 89 43 30 8B 84 24 C0 00 00 00 89 43 34 4C 89 63 08 49 8B 04 24"},
    {kNearPart, "the shapes of a unit", 0x12DA600,
     "48 8B 85 68 01 00 00 49 63 CE 48 8B 3C C8 48 85 FF 0F 84 F0 01 00 00 4C 39 AF 80 00 00 00 0F 84 E3 01 00 00"},
    {kNearPart, "a part that is switched on", 0x12DA690,
     "48 8B 47 68 48 63 CA 4C 8B 04 C8 4D 85 C0 74 1D 49 8B 40 08 48 85 C0 74 14 0F B6 48 0C 8B 85 F0 01 00 00 0F A3 C8 0F 92 C0 41 88 40 38"},
    {kNearPart, "an attack that is switched on", 0x12DA6EB,
     "44 38 AF B1 00 00 00 0F 84 08 01 00 00 48 8B 87 A0 00 00 00 8B F3 48 85 C0 74 18 8B 40 34 BE 10 00 00 00 A8 02 0F 44"},
    {kNearPart, "who gets the contacts", 0x12DA767,
     "48 8B 97 80 00 00 00 48 81 C1 E8 84 00 00 89 44 24 30 4C 8B CD 48 8D 05 9D C5 FF FF 44 89 6C 24 28 44 8B C6 48 89 44 24 20 E8 0B E8 1A 01"},
    {kNearPart, "where a capsule is", 0x12E1118,
     "80 78 08 01 0F 85 49 FD FF FF 48 8B 43 18 F3 0F 11 78 20 F3 44 0F 11 40 24 F3 0F 11 70 28 C7 40 2C 00 00 00 00 F3 44 0F 11 48 30 F3 44 0F "
     "11 58 34 F3 44 0F 11 50 38 C7 40 3C 00 00 00 00 F3 44 0F 11 68 40"},
    {kNearPart, "where a ball is", 0x12E11D0,
     "48 8B 43 18 0F 28 44 24 20 0F 11 40 20"},
    {kNearPart, "the hits that wait", 0x12D5496,
     "F0 0F C1 AE F0 4F 00 00 81 FD 80 00 00 00 0F 82 FA 01 00 00 33 D2 48 8D BE 70 18 00 00 41 8B EF 66 66 0F 1F 84 00 00 00 00 00 8B C2 48 6B "
     "C8 70 8B 47 40 39 84 31 40 18 00 00"},
    {kNearPart, "who meets whom", 0x246CC7D,
     "49 8B 86 90 00 00 00 49 39 85 90 00 00 00 0F 84 23 07 00 00 41 8B 86 98 00 00 00 41 C6 07 01 41 85 85 98 00 00 00"},
    {kWellTimedPart, "a well-timed guard", 0x11BE5C0, "40 53 48 83 EC 20 0F 57 C0 48 8B D9 0F 2F 81 98 07 00 00 73 66 C7 81 98 07 00 00 00 00 80 BF"},
};

bool IsExpected(const CodePlace& place, char (&why)[400]) {
    TextOf<240> now;
    for (u64 i = 0, n = (std::strlen(place.bytes) + 1) / 3; i < n; ++i) {
        u8 b;
        if (!Read(Exe() + place.at + i, b)) {
            now = {};
            now.Add("not readable");
            break;
        }
        now.Add(i ? " %02X" : "%02X", b);
    }
    if (!std::strcmp(now.s, place.bytes)) return true;
    std::snprintf(why, sizeof why, "%s at +0x%llX is not as expected, perhaps changed by another plugin (%s)", place.name, place.at, now.s);
    return false;
}

bool Off(const char* why) {
    std::snprintf(gOffReason, sizeof gOffReason, "%s", why);
    StopWorking(gOffReason);
    return false;
}

bool Start() {
    char why[400], text[400];
    for (const CodePlace& place : kCode) {
        if (IsExpected(place, why)) continue;
        if (place.part == kAll) {
            std::snprintf(text, sizeof text, "the game's code is not as expected: %.340s", why);
            return Off(text);
        }
        if (Usable(place.part)) std::memcpy(gOff[place.part], why, sizeof why);
    }
    constexpr const char* kNames[kParts] = {"OwnSpeed", "NoSecondHit", "Attacks", "Guard", "WellTimed", "NearMiss"};
    for (int i = 0; i < kParts; ++i) if (gOff[i][0]) Log("part %s is switched off: %s", kNames[i], gOff[i]);
    HookRequest hook{{Exe() + kContactFunction, {0x4C, 0x8B, 0xDC, 0x41, 0x57, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x81, 0xA8}, 12},
                     reinterpret_cast<void*>(&OnContact), reinterpret_cast<void**>(&gGameContact), "the contacts of attacks",
                     HookState::Busy};
    if (!InstallHooks(&hook, 1)) return Off("the hook could not be set");
    HookRequest physics{{Exe() + kPhysicsFunction,
                         {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56, 0x48, 0x83}, 10},
                        reinterpret_cast<void*>(&OnPhysics), reinterpret_cast<void**>(&gGamePhysics), "the contacts of a frame", HookState::Busy};
    if (Usable(kNearPart) && !InstallHooks(&physics, 1)) SwitchNearOff("the hook could not be set");
    const HANDLE thread = CreateThread(nullptr, 0, WatchThread, nullptr, 0, nullptr);
    if (!thread) return Off("the watch of the end could not be started");        // without it nothing is slowed
    CloseHandle(thread);
    gLogWasOn = LogOn();
    Detail("STEP 1 ok: the code is as expected, hook set at 0x%llX", kContactFunction);
    return true;
}

// The SharpPluginLoader version is here. The hook then only passes the calls on.
void Stop() {
    PutEverythingBack("the plugin is unloaded");
    Summary("unload");
}

// ---------- the settings page ----------
template <Part part> const char* GreyWithout(bool ja) {
    return Usable(part) ? nullptr : ja ? "使えません。ゲームの中身が見込みと違います。" : "Not available: the game's code is not as expected.";
}

const char* GreyNear(bool ja) { return Usable(kNearPart) && !On(kOnEvade) ? "" : GreyWithout<kNearPart>(ja); }

// The page itself says it when the mod is switched off.
void ShowState(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    const int times = gStarts + gFastStarts;
    if (gOffReason[0]) std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", gOffReason);
    else if (!On(kEnabled)) to[0] = 0;
    else if (!gInQuest) std::snprintf(to, n, "%s", ja ? "クエスト、探索、導きの地で働きます。" : "Works in quests, on expeditions and in the Guiding Lands.");
    else if (gRefused && ja) std::snprintf(to, n, "前回は始めませんでした：%s。", gRefused.words.ja);
    else if (gRefused) std::snprintf(to, n, "Not started the last time: %s.", gRefused.words.en);
    else if (gSlow.ownFailed || gSlow.ownProblem[0])
        std::snprintf(to, n, "%s", ja ? "自分の速さを保てませんでした。ゲームの様子が、見込みと違いました。" :
                                        "Your own speed could not be kept: the game answers differently than expected.");
    else std::snprintf(to, n, ja ? "今回は %d 回始まりました。" : "Started %d times on this outing.", times);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Evade an attack at the last moment, and the world slows down for a few seconds.",
    .aboutJa = "攻撃をぎりぎりで回避すると、数秒のあいだ、まわりがゆっくりになります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = nullptr, .start = Start, .tick = Tick, .stop = Stop};
