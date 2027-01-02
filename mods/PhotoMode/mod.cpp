// Photo Mode (PhotoMode), the version for Stracker's Loader.
//
// One key (Pause) stops the time, hides the displays and lets the camera fly. The same key ends it.
//
// How it works
//   - Time: the game still has a pause switch in its main object. While it is set, every part of the game that moves something skips its work; the
//     picture goes on being drawn, and so do the per-frame call of this mod, the menu and what is drawn over the game. One more number there lets a
//     single frame run.
//   - Camera: right before the game builds the matrices of a picture, the values of its camera are exchanged, and right after that they are put
//     back, in the same call (OnCamera). The game's own camera never keeps them.
//   - Displays and the own hunter: everything the game draws has a bit "draw me"; the game's list of what is drawn looks at it in every frame. The
//     update of a display sets it anew, but that does not run while the time stands still. So the bit is taken away then (DrawBits). While the time
//     runs, two switches of the game make the displays close by themselves, as in a cutscene (HoldHides).
//   - Input: the switch that the game uses for Steam's overlay keeps it from reacting to the keys (GameInput). The keys and the pointer are read
//     from Windows, the wheel from the messages of the game's window while photo mode is on.
//   Nothing is written to the save data, and no function of the game is called.
//
// Alone               the time stands still, the displays are hidden, the camera is free
// With other hunters  the time runs on: only the free camera and the hidden displays. Everything that cannot be told counts as "others are there"
// It ends at once     with its key, when anything that was true at the start is not true any more (cutscene, area, quest, message window, another
//                     camera, an error), and at any hit on the hunter
// Other window        the time stays as it is, the game gets its input back, the keys are not read
//
// A part that the game answers differently than expected is switched off until the game is restarted (gBroken); the rest goes on without it. Every
// value that was changed is given back, and only to the very object it was taken from. When the game stops calling the mod for two seconds, a thread
// of its own puts everything back (Watch).
//
// Threads: the game's main thread and Watch work with everything below only while they hold gWork, one at a time. The camera function never waits
// for that: it gets its orders through gShots and says what happened in single numbers.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "PhotoMode"
#define TITLE_EN "Photo Mode"
#define TITLE_JA "フォトモード"

#include "../../base/lwy_game.h"

#include <xinput.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <intrin.h>
#include <iterator>
#include <utility>

#pragma STDC FP_CONTRACT OFF         // the sums give the same last digit as in the SharpPluginLoader version

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;
using i64 = std::int64_t;

// ---------- settings ----------
enum : int {                         // the order of gSettings
    kEnabled, kState, kGap1, kKey, kCameraSpeed, kMouseSensitivity, kZoomIn, kZoomOut, kPathSeconds, kPathEase, kShowHelp, kGap2, kKeyList,
    kMaxDistance, kSettingCount
};
void Status(char* to, int size, bool ja);
void DrawKeyList(const Ui& ui);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = Status},

    {.section = "Settings", .key = "Gap1", .kind = Kind::Heading},
    {.section = "Settings", .key = "Key", .kind = Kind::Key, .flags = kOneKey, .value = VK_PAUSE, .en = "Key", .ja = "キー",
     .helpEn = "Starts and ends photo mode. Esc cancels picking. Letters, digits, the number pad, F5, F9, F12 and the menu's own key cannot be used.",
     .helpJa = "フォトモードを始める、終えるキーです。選ぶのをやめるときは Esc。文字、数字、テンキー、F5、F9、F12、メニューを開くキーは使えません。",
     .iniHelp = "Starts and ends photo mode: Pause, ScrollLock, Home, End, Insert, Delete, PageUp, PageDown, F1-F4, F6-F8, F10, F11."},
    {.section = "Settings", .key = "CameraSpeed", .kind = Kind::Float, .value = 3, .low = 0.5, .high = 20, .step = 0.5,
     .en = "Camera speed", .ja = "カメラの速さ", .helpEn = "Shift is faster, Ctrl is slower.", .helpJa = "Shift で速く、Ctrl でゆっくり動きます。",
     .formatEn = "%.3g m/s", .formatJa = "%.3g m/s", .iniHelp = "In meters per second. Shift is four times as fast, Ctrl a fifth."},
    {.section = "Settings", .key = "MouseSensitivity", .kind = Kind::Float, .value = 100, .low = 0, .high = 300, .step = 5,
     .en = "Mouse sensitivity", .ja = "マウスの感度",
     .helpEn = "At 0 only the arrow keys turn the camera.", .helpJa = "0 にすると、向きは矢印キーだけで変えます。",
     .formatEn = "%.0f %%", .formatJa = "%.0f %%", .iniHelp = "In percent. At 0 only the arrow keys turn the camera, and the pointer is left alone."},
    {.section = "Settings", .key = "ZoomIn", .kind = Kind::Float, .value = 10, .low = 5, .high = 45, .step = 1,
     .en = "Closest zoom", .ja = "いちばん寄せる", .helpEn = "The angle of view. Less is closer.", .helpJa = "画角です。小さいほど大きく写ります。",
     .formatEn = "%.0f deg", .formatJa = "%.0f 度", .iniHelp = "The angle of view in degrees. Less is closer. The game's own camera has about 53."},
    {.section = "Settings", .key = "ZoomOut", .kind = Kind::Float, .value = 90, .low = 60, .high = 110, .step = 1,
     .en = "Widest zoom", .ja = "いちばん引く", .formatEn = "%.0f deg", .formatJa = "%.0f 度", .iniHelp = "The angle of view in degrees."},
    {.section = "Settings", .key = "PathSeconds", .kind = Kind::Float, .value = 4, .low = 1, .high = 30, .step = 0.5,
     .en = "Time from A to B", .ja = "A から B までの時間", .helpEn = "Mark the points with 1 and 2. 3 plays the way once, 4 back and forth.",
     .helpJa = "1 と 2 で場所を覚えます。3 で 1 回、4 で行き来します。", .formatEn = "%.3g s", .formatJa = "%.3g 秒",
     .iniHelp = "In seconds. Mark the points with 1 and 2. 3 plays the way once, 4 back and forth."},
    {.section = "Settings", .key = "PathEase", .value = 1, .en = "Soft start and stop", .ja = "ゆっくり始めて止まる",
     .helpEn = "For the way from A to B.", .helpJa = "A から B への動きの設定です。"},
    {.section = "Settings", .key = "ShowHelp", .value = 1, .en = "Show the keys at the start", .ja = "始めにキーの一覧を出す",
     .helpEn = "For a few seconds. K shows or hides them.", .helpJa = "数秒で消えます。K でも出し入れできます。"},

    {.section = "Settings", .key = "Gap2", .kind = Kind::Heading},
    {.section = "Settings", .key = "KeyList", .kind = Kind::Panel, .panel = DrawKeyList},

    {.section = "Settings", .key = "MaxDistance", .kind = Kind::Float, .flags = kAdvanced, .value = 30, .low = 5, .high = 100, .step = 5,
     .en = "Farthest from the hunter", .ja = "ハンターから離れる限度",
     .helpEn = "Far away the ground can look rough or be missing.", .helpJa = "遠くでは、地面が粗く見えたり、なかったりすることがあります。",
     .formatEn = "%.0f m", .formatJa = "%.0f m", .iniHelp = "How far the camera may go from the hunter, in meters."},
};
static_assert(std::size(gSettings) == kSettingCount);
bool On(int setting) { return gSettings[setting].On(); }
float Number(int setting) { return gSettings[setting].F(); }

// ---------- texts ----------
template <int N> struct Text {       // made like printf; what does not fit is left out
    char t[N] = {};
    constexpr Text() = default;
    __attribute__((format(printf, 2, 3))) Text(const char* format, ...) {
        va_list args;
        va_start(args, format);
        std::vsnprintf(t, N, format, args);
        va_end(args);
    }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        const std::size_t n = std::strlen(t);
        va_list args;
        va_start(args, format);
        std::vsnprintf(t + n, N - n, format, args);
        va_end(args);
    }
};
using Words = Text<400>;
using Long = Text<960>;              // a line of the log takes no more

struct Num {                         // without zeros at the end: 1.5, 180
    char t[48];
    explicit Num(double v, int decimals = 1) {
        std::snprintf(t, sizeof t, "%.*f", decimals, v);
        std::size_t n = std::strlen(t);
        if (!std::strchr(t, '.')) return;
        while (t[n - 1] == '0') t[--n] = 0;
        if (t[n - 1] == '.') t[--n] = 0;
    }
};

// ---------- why photo mode does not start, or ends ----------
struct Spoken { const char *en, *ja; };          // a few words for the player
constexpr Spoken kNotReady{"the game is not ready for it", "いまは使えない場面です"},
    kOdd{"the game answers differently than expected", "ゲームの様子が、見込みと違いました"},
    kTown{"not in a town", "町では使えません"}, kLoading{"the area is loading or changing", "場所の読み込み中です"},
    kMovie{"a cutscene is on", "ムービーの途中です"}, kDark{"the screen is dark or fading", "画面が暗くなる途中です"},
    kEnding{"the quest is ending, or you are on the way home", "クエストが終わる所か、帰る途中です"},
    kWindow{"a message window is open", "確認やお知らせの窓が出ています"},
    kOtherCamera{"the game uses another camera now", "いまは、ゲームが別のカメラを使っています"},
    kNoHunter{"your hunter is not there", "自分のハンターがいません"},
    kPauseUsed{"something else changes the time of the game now", "ほかの物が、ゲームの時間を変えています"},
    kHit{"you were hit", "攻撃を受けました"}, kNoHealth{"it cannot see whether you are hit", "攻撃を受けたかを見られません"};

struct Reason {                      // no words = there is none, all is well
    const Spoken* say = nullptr;
    Long log;                        // the exact words for the log
    Reason() = default;
    __attribute__((format(printf, 3, 4))) Reason(const Spoken& words, const char* format, ...) : say(&words) {
        va_list args;
        va_start(args, format);
        std::vsnprintf(log.t, sizeof log.t, format, args);
        va_end(args);
    }
    explicit operator bool() const { return say != nullptr; }
};

// ---------- memory ----------
constexpr int kBlock = 0x80;                     // the longest block that is written

template <class T> T Get(u64 address) {          // 0 when it is not readable
    T v{};
    return Read(address, v) ? v : T{};
}

bool Writable(u64 address, u64 size) {           // the whole range is committed, writable memory
    MEMORY_BASIC_INFORMATION m;
    for (const u64 end = address + size; address < end;) {
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_GUARD | PAGE_NOACCESS))
            || !(m.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
        address = reinterpret_cast<u64>(m.BaseAddress) + m.RegionSize;
    }
    return true;
}

bool Put(u64 address, const void* from, u64 size) {      // writes and reads it back: false when it did not stay
    u8 back[kBlock];
    return size <= sizeof back && Writable(address, size) && Write(address, from, size) && Read(address, back, size) &&
           !std::memcmp(back, from, size);
}
template <class T> bool Put(u64 address, const T& value) { return Put(address, &value, sizeof value); }

// One bit, in one step, so that a change made by the game at the same moment is not lost.
__attribute__((noinline)) bool ChangeBit(u64 address, u32 bit, bool set) {
    u32 now;
    if ((address & 3) || !Read(address, now) || !Writable(address, sizeof now)) return false;
    auto* const at = reinterpret_cast<volatile long*>(address);
    __try {
        if (set) _InterlockedOr(at, static_cast<long>(bit));
        else _InterlockedAnd(at, static_cast<long>(~bit));
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }     // its memory was given back in this moment
    return Read(address, now) && ((now & bit) != 0) == set;
}

// ---------- numbers ----------
struct Vec {
    float x = 0, y = 0, z = 0;
    Vec operator+(Vec o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(Vec o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(float f) const { return {x * f, y * f, z * f}; }
    Vec operator/(float f) const { return {x / f, y / f, z / f}; }
};
constexpr Vec kUpright{0, 1, 0};
constexpr double kPi = 3.14159265358979323846;
float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(Vec v) { return std::sqrt(Dot(v, v)); }
Vec Normal(Vec v) { return v / Length(v); }
Vec Cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
bool Finite(Vec v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
Vec VecAt(const u8* bytes) {
    Vec v;
    std::memcpy(&v, bytes, sizeof v);
    return v;
}

// ---------- the parts that can be missing without taking the rest with them ----------
enum Part : int { kTime, kBits, kFlags, kHunter, kNear, kParts, kAll };     // kAll: without it nothing works
constexpr struct { const char *name, *does; } kPartText[kParts] = {
    {"Time", "stopping the time"}, {"Bits", "hiding the displays while the time stands still"}, {"Flags", "hiding the displays while the time runs"},
    {"Hunter", "hiding the hunter"}, {"Near", "keeping near things solid"}};
std::atomic<bool> gBroken[kParts];
Long gBrokenWhy[kParts];

void Break(Part part, const char* why) {
    if (gBroken[part]) return;
    std::snprintf(gBrokenWhy[part].t, sizeof gBrokenWhy[part].t, "%s", why);
    gBroken[part] = true;
    Log("switched off until the game is restarted: %s: %s", kPartText[part].does, why);
}

// ---------- the code of the game that the mod stands on ----------
// The only function that is hooked: the inner part of the camera's update, which builds the matrices of the picture from the camera. It is hooked in
// place of its caller (0x1AC42F0), because a first-person mod may already sit on the caller.
constexpr u64 kCameraFunction = 0x228EB60;
constexpr int kHead = 16, kCut = 10;             // the bytes that are looked at once more when the hook is set; whole instructions that are moved

constexpr struct { Part part; const char* name; u64 at; const char* bytes; } kCode[] = {
    {kAll, "the camera function", kCameraFunction,
     "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 81 EC 90 00 00 00 48 8B 05 C0 55 F3 02 48 8B F9 "
     "0F 29 7C 24 70"},
    {kAll, "the call of the camera function", 0x1AC4316, "E8 45 A8 7C 00"},
    {kAll, "the copy of the matrices", 0x228EC72, "45 84 FF 0F 85 80 01 00 00 8B 83 F0 00 00 00 89 83 70 01 00 00"},
    {kAll, "the switch of the input", 0x22E58E0, "0F B6 81 D9 2C 00 00 C3"},
    {kTime, "the one-frame step", 0x225FA2F, "8B 10 85 D2 74 06 B1 01 FF CA EB 04 32 C9 33 D2 89 10 88 8B 8D 00 00 00"},
    {kTime, "the pause switch", 0x225FA5F, "0F B6 83 8E 00 00 00 88 83 8C 00 00 00"},
    {kBits, "the list of what is drawn", 0x22198F1, "83 7B 0C 08 0F 85 B7 00 00 00 8B 43 14 83 E0 12 3C 12 0F 85 A9 00 00 00"},
    {kBits, "the draw bit of a display", 0x1FB71AC,
     "8B 4B 14 8B C1 4C 8B 64 24 38 41 0F 45 D6 4C 8B 74 24 28 83 E0 EF 83 C9 10 84 D2 0F 44 C8 89 4B 14"},
    {kFlags, "the quest's switch for the displays", 0x1AE9E3B, "80 BB 70 50 01 00 00 74 0A 81 8B 68 50 01 00 00 00 04 00"},
    {kFlags, "the second switch for the displays", 0x1FB4DEC, "40 38 A8 9B 47 01 00 75 0C 81 A3 98 22 00 00 FF FE FF"},
};
constexpr int kMostCode = 48;

int BytesOf(const char* text, u8 (&to)[kMostCode]) {
    int n = 0;
    for (char* end; n < kMostCode && *text; text = end + (*end == ' ')) to[n++] = static_cast<u8>(std::strtoul(text, &end, 16));
    return n;
}

Words HexAt(u64 address, int count) {
    u8 now[kMostCode];
    if (!Read(address, now, static_cast<std::size_t>(count))) return {"not readable"};
    Words w;
    for (int i = 0; i < count; ++i) w.Add(i ? " %02X" : "%02X", now[i]);
    return w;
}

Long NotAsExpected(int place) {
    u8 wanted[kMostCode];
    const auto& c = kCode[place];
    return {"%s at +0x%llX is not as expected, perhaps changed by another plugin (%s)", c.name, c.at,
            HexAt(Exe() + c.at, BytesOf(c.bytes, wanted)).t};
}

// Empty when the needed code of the game is as expected, else what is not. The parts that cannot be used are switched off here.
Long CodeProblem() {
    for (int i = 0; i < static_cast<int>(std::size(kCode)); ++i) {
        u8 wanted[kMostCode], now[kMostCode];
        // The hooked function, too, from its first byte on: with another mod's hook there two mods would move the camera. Then this one stays off,
        // as in the C# version.
        const int n = BytesOf(kCode[i].bytes, wanted);
        if (Read(Exe() + kCode[i].at, now, static_cast<std::size_t>(n)) && std::equal(now, now + n, wanted)) continue;
        const Part part = kCode[i].part;
        if (part == kAll) return NotAsExpected(i);
        if (gBroken[part]) continue;
        gBrokenWhy[part] = NotAsExpected(i);
        gBroken[part] = true;
    }
    if (gBroken[kBits]) {
        gBrokenWhy[kHunter] = gBrokenWhy[kBits];
        gBroken[kHunter] = true;
    }
    for (int p = 0; p < kParts; ++p) if (gBroken[p]) Log("%s is switched off in this game start: %s", kPartText[p].name, gBrokenWhy[p].t);
    return {};
}

// ---------- the objects of the game ----------
struct Thing { const char* name; u64 at, table; };        // place of the pointer, and the method table that the object must have
enum : int { kMain, kCameras, kArea, kGui, kQuest, kNet, kMovies, kFade, kPlayers, kThings };
constexpr Thing kThing[kThings] = {
    {"sMhMain", 0x51C4148, 0x33FA9B8}, {"sMhCamera", 0x51C4400, 0x33F82A8}, {"sMhArea", 0x51C42B8, 0x33F8078}, {"sMhGUI", 0x51C4640, 0x33F9190},
    {"sQuest", 0x500ED30, 0x33FEC20}, {"sMhNetwork", 0x51C46B8, 0x33FBAA0}, {"sEventDemo", 0x500DE70, 0x33F4930}, {"sFade", 0x500DED0, 0x33F4F70},
    {"sPlayer", 0x500ECA0, 0x33FE5B0}};
constexpr Thing kScene{"sMhScene", 0x51C4368, 0x33FC880};
constexpr u64 kUnitsAt = 0x51238C8, kPlayerTable = 0x34A6D18, kCameraTable = 0x3497340, kArmorTable = 0x324A830;

namespace mainly { constexpr int kStepFrames = 0x88, kPaused = 0x8C, kSwitch = 0x8E, kSpeed = 0xA4; }                 // sMhMain
namespace view { constexpr int kCamera = 0x58, kOn = 0x70, kNow = 0xF0, kBefore = 0x170, kSize = 0x80; }     // sMhCamera, screen 0. At kNow the view
                                                                 // matrix and the projection, one after the other, at kBefore those of the last frame
namespace cam { constexpr int kFov = 0x144, kPlace = 0x150, kPlaceSize = 0x30, kOwner = 0x250; }             // the hunter's camera. Place: the place,
                                                                                                             // up and the target, 16 bytes each
namespace hunter {
constexpr int kCamera = 0x7690, kPosition = 0x160, kMotion = 0x468, kMotionFrame = 0x10C, kHealth = 0x7630, kHealthNow = 0x64, kDamage = 0x7658,
              kDamageCode = 0x6C, kArmor = 0x126C8, kWeapon = 0x76B0;
}

// All of these must stay the same as at the start.
struct World {
    u64 main, cameras, camera, player, area, gui, quest, net, movie, fade;
    i32 phase, id, stage;
    i32 none;                        // no hole at the end: two of them are compared byte by byte
    bool operator==(const World& o) const { return !std::memcmp(this, &o, sizeof o); }
    Words Text() const {
        return {"main %llX, cameras %llX, camera %llX, player %llX, area %llX, gui %llX, quest %llX, net %llX, movie %llX, fade %llX, phase %d, "
                "quest %d, stage %d", main, cameras, camera, player, area, gui, quest, net, movie, fade, phase, id, stage};
    }
};

bool InExe(u64 address) { return address >= Exe() + 0x1000 && address < Exe() + 0x5400000; }
bool Alive(u64 unit) { return (Get<u8>(unit + 0xC) & 0xE) != 0; }

// The method table of sMhMain. The base of this mod and SharpPluginLoader give that object a copy of its table in which the update of every frame is
// their own. So a copy counts if at most two of the 20 entries differ.
bool IsMainTable(u64 table, u64 expected) {
    u64 a[20], b[20];
    int same = 0;
    if (table == expected) return true;
    if (!Plausible(table) || !Read(table, a) || !Read(expected, b)) return false;
    for (int i = 0; i < 20; ++i) same += a[i] == b[i] && a[i];
    return same >= 18;
}
bool Is(u64 object, u64 table) {
    u64 t;
    return !(object & 7) && Read(object, t) && (t == Exe() + table || (table == kThing[kMain].table && IsMainTable(t, Exe() + table)));
}
bool StillThere(const Thing& thing, u64 object) {        // is it still the game's object of this kind?
    u64 at;
    return Read(Exe() + thing.at, at) && at == object && Is(object, thing.table);
}

// The name of an object's class, read without calling anything: the fourth entry of its table gives back the place of its description.
Text<64> ClassName(u64 object) {
    Text<64> name("?");
    u64 table, function, code, text;
    if (!Read(object, table) || !InExe(table) || !Read(table + 0x20, function) || !InExe(function) || !Read(function, code)) return name;
    if ((code & 0xFFFFFF) != 0x058D48 || code >> 56 != 0xC3) return name;       // lea rax, [...]; ret
    const i64 away = static_cast<i32>(code >> 24);
    if (!Read(function + 7 + static_cast<u64>(away) + 8, text) || !ReadText(text, name.t, sizeof name.t) || std::strlen(name.t) > 62) return {"?"};
    return name;
}

// ---------- alone or not ----------
// Alone means: no other hunter in the game's list, and at most the own seat taken in the quest's room and in the lobby. What cannot be read, or
// makes no sense, counts as "others are there". A room that is not there or not connected is how the game looks outside of a quest and offline: it
// holds nobody. The text says which case it was.
struct Company {
    bool alone = false;
    Text<128> why{"not looked at"};
    Words info{"not looked at"};
};

// How many seats of a room are taken; 0 = there is no such room now; -1 = cannot be told.
int Taken(u64 at, Text<64>& how) {
    constexpr int kSeats = 16, kSeatSize = 0x130;
    static u8 seats[kSeats * kSeatSize];
    u64 room, body;
    u8 on;
    if (!Read(at, room)) return how = {"not readable"}, -1;
    if (!room) return how = {"none (no room object)"}, 0;
    if (!Read(room + 0x10, body)) return how = {"not readable (room)"}, -1;
    if (!body) return how = {"none (empty room object)"}, 0;
    if (!Read(body + 0xBFF0, on)) return how = {"not readable (connection)"}, -1;
    if (!(on & 1)) return how = {"not connected"}, 0;
    if (!Read(body + 0x66D0, seats)) return how = {"not readable (seats)"}, -1;
    int taken = 0;
    for (int i = 0; i < kSeats; ++i) taken += seats[i * kSeatSize] != 0;
    how = {"connected, %d seat(s) taken", taken};
    return taken ? taken : -1;
}

Reason LookForHunters(u64 players, u64 net, u64& player, Company& company) {
    constexpr int kPlaces = 24;
    u64 me, hunters[kPlaces];
    int count = 0;
    Text<128> doubt;
    const auto because = [&](const Text<128>& why) { if (!doubt.t[0]) doubt = why; };
    player = 0;
    company.alone = false;
    company.why = {"the list of hunters is not readable"};
    company.info = {};
    if (!Read(players + 0xAE40, me)) return {kNoHunter, "the list of hunters is not readable"};
    for (u32 i = 0; i < kPlaces; ++i) {
        struct { u64 id; i32 inQuest, inLobby; u64 hunter; } b;
        u8 state;
        if (!Read(players + 0x48 + i * 0x740ull, b)) return {kNoHunter, "the list of hunters is not readable"};
        if (!b.hunter) continue;
        if (!Read(b.hunter + 0xC, state)) {
            doubt = {"cannot tell: a hunter in the list is not readable"};
            continue;
        }
        if (!(state & 0xE)) continue;
        if (b.id == me && (b.inQuest >= 0 || b.inLobby >= 0) && Is(b.hunter, kPlayerTable)) player = b.hunter;
        hunters[count++] = b.hunter;
    }
    if (!player) return {kNoHunter, "your hunter is not there"};
    company.info = {"hunters in the list %d", count};
    for (int i = 0; i < count; ++i) if (hunters[i] != player) because({"another hunter is there"});
    for (const auto& [name, at] : {std::pair{"quest room", 0x258u}, std::pair{"lobby", 0x260u}}) {
        Text<64> how;
        const int taken = Taken(net + at, how);
        company.info.Add(", %s: %s", name, how.t);
        if (taken < 0) because({"cannot tell: %s %s", name, how.t});
        if (taken > 1) because({"other hunters are in your session (%s: %s)", name, how.t});
    }
    company.alone = !doubt.t[0];
    company.why = company.alone ? Text<128>("alone") : doubt;
    return {};
}

// ---------- may photo mode be on now ----------
Reason AreaProblem(u64 a, i32& stage) {
    i32 before, count;
    u8 change, rebuild, title, town;
    u64 jump;
    if (!Read(a + 0xD328, stage) || !Read(a + 0xD334, before) || !Read(a + 0xD330, change) || !Read(a + 0xD2E8, rebuild) ||
        !Read(a + 0xD314, title) || !Read(a + 0x8040, jump) || !Read(a + 0x803C, count) || !Read(a + 0xD2EA, town))
        return {kNotReady, "the state of the stage is not readable"};
    if (change || rebuild || title || jump || before != stage) return {kLoading, "the stage is changing"};
    if (count < 1 || count > 8) return {kLoading, "the stage has %d areas", count};
    for (int i = 0; i < count; ++i)
        if (!Get<u8>(Get<u64>(a + 0x8048 + static_cast<u64>(i) * 8) + 0x38)) return {kLoading, "the stage is loading"};
    return town ? Reason(kTown, "in a town") : Reason();
}

// Finds everything and looks whether photo mode may be on now. No reason = yes.
Reason Look(World& w, Company& company) {
    u64 at[kThings];
    w = {};
    company = {};
    for (int i = 0; i < kThings; ++i) {
        if (!Read(Exe() + kThing[i].at, at[i]) || !at[i]) return {kNotReady, "%s is not there", kThing[i].name};
        if (!Is(at[i], kThing[i].table)) return {kNotReady, "%s is not the expected object", kThing[i].name};
    }
    const u64 cameras = at[kCameras], quest = at[kQuest];
    u64 player, camera, own, owner;
    i32 stage, movie, phase, id;
    u8 window, on;
    if (Reason why = LookForHunters(at[kPlayers], at[kNet], player, company)) return why;
    if (Reason why = AreaProblem(at[kArea], stage)) return why;

    if (!Read(at[kMovies] + 0x58, movie)) return {kNotReady, "the state of cutscenes is not readable"};
    if (movie) return {kMovie, "a cutscene (state %d)", movie};
    for (u32 part : {0x38, 0x1E8, 0x398}) {
        u8 mode;
        if (!Read(at[kFade] + part + 0x1C, mode)) return {kNotReady, "the state of the fades is not readable"};
        if (mode) return {kDark, "the screen is fading or black (fade +0x%X, state %d)", part, mode};
    }
    if (!Read(quest + 0x38, phase) || !Read(quest + 0x4C, id)) return {kNotReady, "the state of the quest is not readable"};
    // 13: free in the field, on an expedition or in the Guiding Lands, also with a quest accepted there. 14 to 18: on the way home
    if (phase != 1 && phase != 2 && phase != 13) return {kEnding, "the quest is ending or in an unknown state (%d)", phase};
    if (!Read(at[kGui] + 0x146C0, window)) return {kNotReady, "the state of the windows is not readable"};
    if (window) return {kWindow, "a message or a yes/no window is open or waiting"};

    if (!Read(cameras + view::kCamera, camera) || !camera) return {kOtherCamera, "the screen has no camera"};
    if (!Read(cameras + view::kOn, on) || !on) return {kOtherCamera, "the screen is not on"};
    if (!Is(camera, kCameraTable) || !Alive(camera)) return {kOtherCamera, "the screen shows another kind of camera"};
    if (!Read(player + hunter::kCamera, own) || own != camera) return {kOtherCamera, "the screen does not show the hunter's camera"};
    if (!Read(camera + cam::kOwner, owner) || owner != player) return {kOtherCamera, "the camera does not belong to the hunter"};
    w = {at[kMain], cameras, camera, player, at[kArea], at[kGui], quest, at[kNet], at[kMovies], at[kFade], phase, id, stage, 0};
    return {};
}

// The four numbers of the pause before it may be used. Empty = nobody uses it and the game runs at its normal speed.
Words PauseProblem(u64 main) {
    u8 wanted, paused;
    i32 step;
    float speed;
    if (!Read(main + mainly::kSwitch, wanted) || !Read(main + mainly::kPaused, paused) || !Read(main + mainly::kStepFrames, step) ||
        !Read(main + mainly::kSpeed, speed)) return {"the pause switch is not readable"};
    // paused is one frame behind the switch: after the time was let go in this frame it is still 1, and that is no reason
    if (wanted || paused > 1 || step) return {"the pause is already in use (switch %d, paused %d, step %d)", wanted, paused, step};
    if (speed != 1) return {"the game does not run at its normal speed (%.7g)", static_cast<double>(speed)};
    return {};
}

bool ReadMotion(u64 player, float& frame) {
    u64 motion;
    frame = 0;
    return Read(player + hunter::kMotion, motion) && Read(motion + hunter::kMotionFrame, frame);
}

// ---------- a hit on the hunter: health that falls, or a new flinch (every hit that he feels writes a number) ----------
float gHealth, gMostHealth;
i32 gFlinch;

bool ReadHealth(u64 player) {
    u64 health, damage;
    gHealth = 0;
    gFlinch = 0;
    return Read(player + hunter::kHealth, health) && Read(health + hunter::kHealthNow, gHealth) && std::isfinite(gHealth) &&
           Read(player + hunter::kDamage, damage) && Read(damage + hunter::kDamageCode, gFlinch);
}

Reason BeginHits(u64 player) {
    if (!ReadHealth(player)) return {kNoHealth, "the health or the damage part of the hunter is not readable"};
    gMostHealth = gHealth;
    return gHealth > 0 ? Reason() : Reason(kHit, "the hunter has no health");
}

Reason LookForHit(u64 player) {      // since the last look
    const float before = gHealth;
    const i32 flinch = gFlinch;
    if (!ReadHealth(player)) return {kNoHealth, "the health or the damage part of the hunter is not readable any more"};
    gMostHealth = std::max(gMostHealth, gHealth);
    if (gHealth <= before - 1 || gHealth <= gMostHealth - 5 || gHealth <= 0)
        return {kHit, "the health fell from %s to %s (at most %s)", Num(before).t, Num(gHealth).t, Num(gMostHealth).t};
    if (gFlinch != flinch && gFlinch) return {kHit, "a new flinch (0x%X -> 0x%X)", static_cast<u32>(flinch), static_cast<u32>(gFlinch)};
    return {};
}

// ---------- draw bits that were taken away from objects of the game ----------
constexpr int kFlagsAt = 0x14, kParentAt = 0x548, kStateAt = 0x1D04;
constexpr u32 kDraw = 0x10, kDrawn = 0x12;       // the list of what is drawn takes an object with both bits

bool Good(u64 at, u64& table, u32& flags) {
    table = 0;
    flags = 0;
    return at && !(at & 7) && Alive(at) && Read(at, table) && InExe(table) && Read(at + kFlagsAt, flags);
}
bool Good(u64 at) {
    u64 table;
    u32 flags;
    return Good(at, table, flags);
}

template <int kMost> class DrawBits {
public:
    int hidden = 0, unwritable = 0, closed = 0;
    Words back;                      // the last giving back, for the log

    bool Owes() const { return owed_ != 0; }
    void Clear() {                   // forgets what is no longer owed
        if (Owes()) return;
        count_ = 0;
        std::memset(place_, 0, sizeof place_);
    }

    // Takes the bit away wherever it is set. Displays have a state; the parts of the hunter hang on another part. Returns how many had it.
    int Hide(const u64* objects, int n, bool displays, bool afterStep) {
        int had = 0;
        for (int i = 0; i < n; ++i) {
            const u64 at = objects[i];
            u64 table;
            u32 flags;
            i32 state;
            if (!Good(at, table, flags)) continue;
            if (!displays || !Read(at + kStateAt, state)) state = -1;
            Taken* const t = Find(at, table, state);
            if (!t) continue;                    // no room to note it, so it is left alone
            if (flags & kDraw) {
                ++had;
                t->state = state;
                Owe(*t, true);                   // before the write: if anything goes wrong in between, the bit is given back
                ++(ChangeBit(at + kFlagsAt, kDraw, false) ? hidden : unwritable);
            } else if (afterStep && t->owed && state != t->state) {              // closed by itself in that frame
                Owe(*t, false);
                ++closed;
            }
        }
        return had;
    }

    // Gives the bits back. there: the objects that exist now (null: only the object itself is looked at). true when nothing is owed any more.
    bool GiveBack(const u64* there, int n) {
        int again = 0, already = 0, gone = 0, failed = 0;
        for (int i = 0; i < count_; ++i) {
            Taken& t = all_[i];
            u64 table;
            u32 flags;
            if (!t.owed) continue;
            if ((there && std::find(there, there + n, t.at) == there + n) || !Good(t.at, table, flags) || table != t.table) ++gone;
            else if (flags & kDraw) ++already;
            else if (ChangeBit(t.at + kFlagsAt, kDraw, true)) ++again;
            else {
                ++failed;
                continue;
            }
            Owe(t, false);
        }
        back = {"shown again %d, already shown %d, no longer there %d, closed by themselves %d, not writable %d", again, already, gone, closed,
                failed};
        return !failed;
    }

private:
    struct Taken { u64 at, table; i32 state; bool owed; };
    Taken all_[kMost];
    int count_ = 0;
    std::atomic<int> owed_{0};
    u16 place_[kMost * 2] = {};      // where an object stands in all_, + 1

    void Owe(Taken& t, bool owed) {
        owed_ += static_cast<int>(owed) - static_cast<int>(t.owed);
        t.owed = owed;
    }
    Taken* Find(u64 at, u64 table, i32 state) {
        u32 p = static_cast<u32>((at >> 4) * 0x9E3779B97F4A7C15 >> 40) % (kMost * 2);
        for (; place_[p]; p = (p + 1) % (kMost * 2)) {
            Taken& t = all_[place_[p] - 1];
            if (t.at != at) continue;
            if (t.table != table) {              // another object at the same place
                Owe(t, false);
                t = {at, table, state, false};
            }
            return &t;
        }
        if (count_ == kMost) return nullptr;
        all_[count_] = {at, table, state, false};
        place_[p] = static_cast<u16>(count_ + 1);
        return &all_[count_++];
    }
};

// ---------- the displays ----------
constexpr int kMostDisplays = 2048;
constexpr int kDisplayCount = 0x268, kDisplayList = 0x278;       // in sMhGUI
DrawBits<2 * kMostDisplays> gBits;
u64 gDisplaysOf;                                 // sMhGUI at the start of this run
u64 gList[kMostDisplays];
bool gListed;

int ReadDisplays() {                             // into gList; -1 = the list is not as expected
    u32 count;
    u64 list;
    if (!Read(gDisplaysOf + kDisplayCount, count) || !count || count > kMostDisplays || !Read(gDisplaysOf + kDisplayList, list)) return -1;
    return Read(list, gList, count * sizeof gList[0]) ? static_cast<int>(count) : -1;
}

// once in a game start: the material for a better way, if this one leaves something on the picture
void WriteDisplays(int n) {
    for (int i = 0; i < n; ++i) {
        const u64 at = gList[i];
        u64 table;
        u32 flags;
        if (!Good(at, table, flags)) continue;
        Detail("DISPLAY %s: column 0x%X, flags 0x%X, group 0x%llX, state %d, +0x2298 0x%X, hidden when 0x%llX%s", ClassName(at).t,
               Get<u32>(at + 0x10), flags, Get<u64>(at + 0x40), Get<i32>(at + kStateAt), Get<u32>(at + 0x2298), Get<u64>(at + 0x1D60),
               (flags & kDrawn) == kDrawn ? ", DRAWN" : "");
    }
}

int HideBits(bool afterStep) {                   // how many were drawn; -1 = the list is not as expected
    const int n = ReadDisplays();
    if (n < 0) return -1;
    if (!gListed) {
        gListed = true;
        WriteDisplays(n);
    }
    return gBits.Hide(gList, n, true, afterStep);
}

bool GiveBackBits() {
    if (!gBits.Owes()) return true;
    if (!StillThere(kThing[kGui], gDisplaysOf)) {
        Detail("displays: their manager is gone, nothing to give back");
        return gBits.GiveBack(gList, 0);
    }
    const int n = ReadDisplays();
    if (n < 0) {
        Detail("the list of displays is not readable now, trying again");
        return false;
    }
    const bool ok = gBits.GiveBack(gList, n);
    Detail("displays: %s", gBits.back.t);
    return ok;
}

// How many displays are drawn now; -1 = the list is not as expected. names: for the log
int CountDrawn(Long* names = nullptr) {
    constexpr int kMostNames = 40;
    const int n = ReadDisplays();
    if (names) *names = {n < 0 ? "not readable" : "none"};
    if (n < 0) return -1;
    int drawn = 0;
    Long all;
    for (int i = 0; i < n; ++i) {
        u64 table;
        u32 flags;
        if (!Good(gList[i], table, flags) || (flags & kDrawn) != kDrawn) continue;
        if (names && drawn < kMostNames) all.Add("%s%s", drawn ? ", " : "", ClassName(gList[i]).t);
        ++drawn;
    }
    if (names && drawn) *names = {"%d: %.900s", drawn, all.t};
    return drawn;
}

// ---------- the two switches of the game for hidden displays. Each is only used while the game itself does not use it ----------
// The game's quest scripts write 0 or 1 into the first one, and the game only asks whether it is 0. So a 2 is known as this mod's, and a script that
// hides the displays meanwhile is not undone at the end.
constexpr struct { int at; u8 own; } kHide[2] = {{0x15070, 2}, {0x1479B, 1}};        // in sMhGUI
std::atomic<bool> gHideHeld[2];
u64 gHideIn;
bool gHideTold;
bool HidesOwed() { return gHideHeld[0] || gHideHeld[1]; }

bool GiveBackHides() {
    gHideTold = false;
    if (!HidesOwed()) return true;
    if (!StillThere(kThing[kGui], gHideIn)) {
        gHideHeld[0] = gHideHeld[1] = false;
        return true;
    }
    for (int i = 0; i < 2; ++i) {
        const u64 at = gHideIn + static_cast<u64>(kHide[i].at);
        u8 now;
        if (gHideHeld[i] && Read(at, now) && (now != kHide[i].own || Put(at, u8{0}))) gHideHeld[i] = false;
    }
    Detail(HidesOwed() ? "a switch for hidden displays could not be put back, trying again" : "the switches for hidden displays are put back");
    return !HidesOwed();
}

bool HoldHides(u64 gui) {            // in every frame: the displays stay hidden. false = none of the switches can be used
    if (HidesOwed() && gui != gHideIn) GiveBackHides();
    gHideIn = gui;
    bool any = false;
    for (int i = 0; i < 2; ++i) {
        const u64 at = gui + static_cast<u64>(kHide[i].at);
        u8 now;
        if (!Read(at, now)) continue;
        if (now) {
            if (now != kHide[i].own) gHideHeld[i] = false;       // the game's own: it is not given back
            any |= gHideHeld[i] || now == 1;
            continue;
        }
        gHideHeld[i] = true;
        if (Put(at, kHide[i].own)) any = true;
        else gHideHeld[i] = false;
    }
    if (!gHideTold) {
        gHideTold = true;
        const auto value = [&](int i) { return Get<u8>(gui + static_cast<u64>(kHide[i].at)); };
        const auto held = [](int i) { return gHideHeld[i] ? "True" : "False"; };
        Detail("switches for hidden displays: %d %d, set here %s %s", value(0), value(1), held(0), held(1));
    }
    return any;
}

// ---------- the own hunter: his models and everything that hangs on them, only while the time stands still ----------
constexpr int kMostModels = 96;
DrawBits<1024> gModelBits;
u64 gModels[kMostModels];
int gModelCount;

bool HasModel(u64 model) { return std::find(gModels, gModels + gModelCount, model) != gModels + gModelCount; }
void AddModel(u64 model) { if (gModelCount < kMostModels && Good(model) && !HasModel(model)) gModels[gModelCount++] = model; }

// Shield, second blade, mantle and slinger are models of their own whose parent is the hunter or one of his parts. Only reads.
void AddHangingModels() {
    constexpr int kLines = 0x3E38, kFirstLine = 0x80, kLineSize = 0xF8, kMostLines = 63, kNext = 0x30, kMostUnits = 20000;       // in sUnit
    static struct { u64 unit, parent; } hanging[kMostUnits];
    u64 units;
    u32 lines;
    int count = 0, seen = 0;
    if (!Read(Exe() + kUnitsAt, units) || !Read(units + kLines, lines) || !lines || lines > kMostLines)
        return Detail("hunter: the list of all objects is not as expected");
    for (u32 i = 0; i < lines; ++i) {
        u64 at, next, parent;
        if (!Read(units + kFirstLine + i * u64{kLineSize}, at)) continue;
        for (; at && seen < kMostUnits; ++seen, at = next) {
            if ((at & 7) || !Read(at + kNext, next)) break;
            if (Read(at + kParentAt, parent) && parent && parent != at) hanging[count++] = {at, parent};
        }
    }
    for (int round = 0; round < 3; ++round)
        for (int i = 0; i < count; ++i) {
            if (gModelCount >= kMostModels) return;
            if (!HasModel(hanging[i].parent) || HasModel(hanging[i].unit)) continue;
            const Text<64> name = ClassName(hanging[i].unit);
            const auto begins = [&](const char* with) { return !std::strncmp(name.t, with, std::strlen(with)); };
            if (name.t[0] == '?' || begins("uEm") || begins("uGUI") || std::strstr(name.t, "Camera")) continue;
            AddModel(hanging[i].unit);
        }
}

Words HideModels(u64 player) {       // empty = hidden, else why not
    constexpr int kOwner = 0x60, kModelAt[] = {0x70, 0x170, 0x1F0, 0x270, 0x370, 0x3F0};       // helm, arms, waist, legs, hair, face
    u64 armor, owner;
    gModelBits.Clear();
    gModelCount = 0;
    if (!Is(player, kPlayerTable) || !Alive(player)) return {"the hunter is not there"};
    if (!Read(player + hunter::kArmor, armor) || !Is(armor, kArmorTable) || !Read(armor + kOwner, owner) || owner != player)
        return {"the armor of the hunter is not as expected"};
    gModels[gModelCount++] = player;
    for (int part : kModelAt) AddModel(Get<u64>(armor + static_cast<u64>(part)));
    AddModel(Get<u64>(player + hunter::kWeapon));
    const int known = gModelCount;
    AddHangingModels();
    Long names;
    for (int i = 0; i < gModelCount; ++i) names.Add("%s%s", i ? ", " : "", ClassName(gModels[i]).t);
    const int had = gModelBits.Hide(gModels, gModelCount, false, false);
    Detail("hunter: %d of %d models hidden (%d known, the others hang on them): %s", had, gModelCount, known, names.t);
    if (!had) return {"no model of the hunter was drawn"};
    return {};
}

bool GiveBackModels() {
    if (!gModelBits.Owes()) return true;
    const bool ok = gModelBits.GiveBack(nullptr, 0);
    Detail("hunter: %s", gModelBits.back.t);
    return ok;
}

// ---------- the fading of things near the camera ----------
// The game lets things near its camera fade. While the time stands still the two values for that stay as they were for the game's own camera, and
// things near the free camera would be missing. 1 and 1 is the game's own "off".
constexpr int kFadeAt[2] = {0xE948, 0xE94C};     // in sMhScene
float gFadeBefore[2];
std::atomic<u64> gFadeIn;            // the scene whose values were changed; 0 = nothing to put back

bool GiveBackFading() {
    const u64 scene = gFadeIn;
    if (!scene) return true;
    bool ok = true;
    if (StillThere(kScene, scene))
        for (int i = 0; i < 2; ++i) {
            const u64 at = scene + static_cast<u64>(kFadeAt[i]);
            float now;
            if (Read(at, now) && now == 1 && gFadeBefore[i] != 1) ok &= Put(at, gFadeBefore[i]);
        }
    if (ok) gFadeIn = 0;
    return ok;
}

const char* StopFading() {           // null = done, else why not
    if (gFadeIn) return nullptr;
    const u64 scene = Get<u64>(Exe() + kScene.at);
    if (!scene || !Is(scene, kScene.table)) return "the scene is not the expected object";
    for (int i = 0; i < 2; ++i) {
        float& before = gFadeBefore[i];
        if (!Read(scene + static_cast<u64>(kFadeAt[i]), before) || !std::isfinite(before) || std::fabs(before) > 100)
            return "the values for the fading are not as expected";
    }
    gFadeIn = scene;
    bool ok = true;
    for (int at : kFadeAt) ok &= Put(scene + static_cast<u64>(at), 1.0f);
    if (ok) return nullptr;
    GiveBackFading();
    return "the values for the fading could not be written";
}

// ---------- the way of the free camera ----------
// Keys and mouse make it move softly, inside its limits, and it can go from a point A to a point B. Lengths in cm, angles in degrees, times in
// seconds. Yaw: around the upright axis. Pitch: up is more. Roll: clockwise is more. Fov: the angle of view, less is closer.
struct Pose { Vec at; double yaw = 0, pitch = 0, roll = 0, fov = 0; };
// What the player wants in this frame, -1 to 1 each; mouse and wheel as they moved.
struct Wish {
    float right = 0, up = 0, ahead = 0, turnRight = 0, turnUp = 0, roll = 0, zoomOut = 0, mouseX = 0, mouseY = 0, wheel = 0;
    bool fast = false, slow = false;
};
struct Limits { double speed, mouseTurn, fovMin, fovMax, distance; };
// Where the camera has to be in one frame. cut: another number = a jump, not a movement.
struct Shot { World world; double made; Vec at, ahead, up; float fov; int cut; };

// Place, direction and up of the game's camera. false when they make no sense.
bool ReadPlace(const u8* place, Vec& at, Vec& ahead, Vec& up, float& distance) {
    const Vec target = VecAt(place + 32);
    at = VecAt(place);
    up = VecAt(place + 16);
    ahead = target - at;
    distance = Length(ahead);
    if (!Finite(at) || !Finite(up) || !Finite(target) || Length(at) > 1e7f || Length(up) < 0.01f) return false;
    if (!(distance >= 0.1f && distance <= 1e6f)) return false;
    ahead = ahead / distance;
    up = Normal(up);
    return true;
}

struct Fly {
    static constexpr double kMoveSoft = 0.15, kTurnSoft = 0.1, kMouseSoft = 0.05, kWheelSoft = 0.1, kSteepest = 89;
    static constexpr double kTurnSpeed = 60, kRollSpeed = 30, kZoomSpeed = 25, kMouseStep = 0.08, kWheelStep = 4, kNormalFov = 53;

    Pose now, start, a, b;
    bool hasA = false, hasB = false, playing = false;
    int cut = 1;                     // raised at every jump

    // Takes the camera of the game over. false when its values make no sense.
    bool Begin(const u8* place, float fov, Vec middle, int side) {
        Vec at, ahead, up, right, top;
        float distance;
        if (!ReadPlace(place, at, ahead, up, distance) || !std::isfinite(fov) || fov < 5 || fov > 150 || !Finite(middle)) return false;
        side_ = side < 0 ? -1 : 1;
        const double yaw = std::atan2(static_cast<double>(ahead.x), static_cast<double>(ahead.z)) * 180 / kPi;
        const double pitch = std::asin(std::clamp(static_cast<double>(ahead.y), -1.0, 1.0)) * 180 / kPi;
        Pose p{at, yaw, std::clamp(pitch, -kSteepest, kSteepest), 0, fov};
        Axes(p, ahead, right, top);
        const double roll = std::atan2(static_cast<double>(Dot(up, right)), static_cast<double>(Dot(up, top))) * 180 / kPi;
        p.roll = std::isfinite(roll) ? roll : 0;
        start = now = p;
        middle_ = middle;
        hasA = hasB = playing = false;
        Still();
        ++cut;
        return true;
    }

    void Reset() {
        playing = false;
        now = start;
        Still();
        ++cut;
    }

    // Starts the way from A to B; back = there and back again until it is stopped. false when a point is missing.
    bool Play(double time, double seconds, bool ease, bool back) {
        if (!hasA || !hasB) return false;
        from_ = time;
        seconds_ = std::max(0.1, seconds);
        ease_ = ease;
        back_ = back;
        playing = true;
        Still();
        now = a;
        ++cut;
        return true;
    }
    void Stop() {
        playing = false;
        Still();
    }

    void Step(double time, double dt, const Wish& wish, const Limits& limits) {
        if (playing) return OnTheWay(time);
        dt = std::isfinite(dt) ? std::clamp(dt, 0.0, 0.1) : 0;
        const double fovMin = std::min(limits.fovMin, start.fov), fovMax = std::max(limits.fovMax, start.fov);
        const double fast = wish.fast ? 4 : 1, slow = wish.slow ? 0.2 : 1, turnFast = std::min(fast, 2.0);
        const double closeUp = std::clamp(now.fov / kNormalFov, 0.1, 1.5);       // zoomed in, the same turn looks larger

        // the turn first, so that ahead is where the picture looks now
        const double soft = Closer(kTurnSoft, dt), turns = kTurnSpeed * closeUp * turnFast * slow;
        turn_ += (wish.turnRight * turns - turn_) * soft;
        tilt_ += (wish.turnUp * turns - tilt_) * soft;
        roll_ += (wish.roll * kRollSpeed * turnFast * slow - roll_) * soft;
        zoom_ += (wish.zoomOut * kZoomSpeed * turnFast * slow - zoom_) * soft;
        mouseX_ += wish.mouseX * kMouseStep * limits.mouseTurn * closeUp * slow;
        mouseY_ += wish.mouseY * kMouseStep * limits.mouseTurn * closeUp * slow;
        wheel_ += wish.wheel * kWheelStep * slow;
        const double mouse = Closer(kMouseSoft, dt), mx = mouseX_ * mouse, my = mouseY_ * mouse, wz = wheel_ * Closer(kWheelSoft, dt);
        mouseX_ -= mx;
        mouseY_ -= my;
        wheel_ -= wz;
        // the axis (ahead x up) points right when side_ is 1; there a turn to the right makes the yaw smaller
        Pose next;
        next.yaw = std::remainder(now.yaw - side_ * (turn_ * dt + mx), 360.0);
        next.pitch = std::clamp(now.pitch + tilt_ * dt - my, -kSteepest, kSteepest);
        next.roll = std::remainder(now.roll + roll_ * dt, 360.0);
        next.fov = std::clamp(now.fov + zoom_ * dt - wz, fovMin, fovMax);
        if (next.fov <= fovMin || next.fov >= fovMax) wheel_ = 0;

        Vec ahead, right, top;
        Axes({now.at, next.yaw, next.pitch, 0, next.fov}, ahead, right, top);
        Vec way = right * wish.right + kUpright * wish.up + ahead * wish.ahead;
        if (Length(way) > 1) way = Normal(way);
        speed_ = speed_ + (way * static_cast<float>(limits.speed * fast * slow) - speed_) * static_cast<float>(Closer(kMoveSoft, dt));
        next.at = now.at + speed_ * static_cast<float>(dt);

        // not farther from the hunter than allowed; a camera that began farther away may stay there
        const double most = std::max(limits.distance, static_cast<double>(Length(start.at - middle_) + 100));
        const Vec off = next.at - middle_;
        if (Length(off) > most) {
            const Vec outward = Normal(off);
            next.at = middle_ + outward * static_cast<float>(most);
            const float leaving = Dot(speed_, outward);
            if (leaving > 0) speed_ = speed_ - outward * leaving;
        }
        if (Finite(next.at) && std::isfinite(next.yaw + next.pitch + next.roll + next.fov)) now = next;
        else Still();
    }

    Shot ToShot(const World& world, double time) const {
        Vec ahead, right, up;
        Axes(now, ahead, right, up);
        return {world, time, now.at, ahead, up, static_cast<float>(now.fov), cut};
    }

    Words Text() const {
        return {"(%s %s %s) yaw %s pitch %s roll %s view %s, %.1f m from the hunter", Num(now.at.x).t, Num(now.at.y).t, Num(now.at.z).t,
                Num(now.yaw).t, Num(now.pitch).t, Num(now.roll).t, Num(now.fov).t, static_cast<double>(Length(now.at - middle_) / 100)};
    }

private:
    Vec middle_, speed_;             // the limits are measured from the middle
    int side_ = 1;                   // which way is right: see RightSide
    double turn_ = 0, tilt_ = 0, roll_ = 0, zoom_ = 0, mouseX_ = 0, mouseY_ = 0, wheel_ = 0, from_ = 0, seconds_ = 1;
    bool back_ = false, ease_ = false;

    void Still() {
        speed_ = {};
        turn_ = tilt_ = roll_ = zoom_ = mouseX_ = mouseY_ = wheel_ = 0;
    }
    static double Closer(double soft, double dt) { return 1 - std::exp(-dt / soft); }

    // The direction, the right side and the top of the picture; top is before the roll when the pose has none.
    void Axes(const Pose& p, Vec& ahead, Vec& right, Vec& up) const {
        const double yaw = p.yaw * kPi / 180, pitch = p.pitch * kPi / 180, roll = p.roll * kPi / 180;
        const auto f = [](double v) { return static_cast<float>(v); };
        ahead = {f(std::sin(yaw) * std::cos(pitch)), f(std::sin(pitch)), f(std::cos(yaw) * std::cos(pitch))};
        const Vec side{f(-std::cos(yaw)), 0, f(std::sin(yaw))};                  // ahead x up, made without the pitch: safe also when looking steeply
        const Vec top = Normal(Cross(side, ahead));
        right = side * static_cast<float>(side_);
        up = Normal(top * f(std::cos(roll)) + right * f(std::sin(roll)));
    }

    void OnTheWay(double time) {
        const double t = std::max(0.0, (time - from_) / seconds_);
        if (!back_ && t >= 1) {
            now = b;
            return Stop();
        }
        double part = back_ ? 1 - std::fabs(std::fmod(t, 2) - 1) : t;
        if (ease_) part = part * part * part * (part * (part * 6 - 15) + 10);    // slow at both ends
        const auto between = [&](double x, double y) { return x + (y - x) * part; };
        const auto around = [&](double x, double y) { return x + std::remainder(y - x, 360.0) * part; };        // the short way round
        const float f = static_cast<float>(part);
        now = {a.at * (1 - f) + b.at * f, around(a.yaw, b.yaw), between(a.pitch, b.pitch), around(a.roll, b.roll), between(a.fov, b.fov)};
    }
} gFly;

// On which side of (view direction x up) the right edge of the picture is: 1 or -1, read from the matrices of the picture. 0 = it does not follow
// from them.
int RightSide(u64 cameras, Vec ahead) {
    float m[view::kSize / 4];
    if (!Read(cameras + view::kNow, m)) return 0;
    for (float f : m) if (!std::isfinite(f)) return 0;
    // the place of the camera stands in the last row or in the last column: that tells how the matrix is written
    Vec right;
    if (std::fabs(m[3]) + std::fabs(m[7]) + std::fabs(m[11]) < 1e-3f) right = {m[0], m[4], m[8]};
    else if (std::fabs(m[12]) + std::fabs(m[13]) + std::fabs(m[14]) < 1e-3f) right = {m[0], m[1], m[2]};
    else return 0;
    const Vec side = Cross(ahead, kUpright);
    if (Length(side) < 0.02f || Length(right) < 0.5f) return 0;
    const float same = Dot(Normal(side), Normal(right)) * (m[16] < 0 ? -1.0f : 1.0f);
    return same > 0.7f ? 1 : same < -0.7f ? -1 : 0;
}

// ---------- the camera function (any thread, while the game builds a picture) ----------
constexpr double kStale = 1;                     // seconds: an older order is not followed (the mod's own update does not run any more)
constexpr u32 kShots = 8;
struct { std::atomic<u32> number; Shot shot; } gShots[kShots];
std::atomic<u32> gShot{0};                       // number of the order that counts now, 0 = none
u32 gShotsMade;                                  // under gWork
std::atomic<const char*> gCameraProblem{nullptr};
std::atomic<bool> gCameraBusy{false}, gMovedLast{false};
std::atomic<int> gCameraCalls{0}, gMoved{0}, gNotTakenBack{0};
std::atomic<int> gCameraBack{0};     // for the log. 1: the game's own camera is back on the screen, 2: without the matrices of the frame before
int gCutSeen;                                    // only in the function, as is all that follows

void ForgetShot() { gShot = 0; }
void SetShot(const Shot& shot) {
    if (gCameraProblem.load()) return;
    if (!++gShotsMade) ++gShotsMade;
    auto& to = gShots[gShotsMade % kShots];
    to.number = 0;
    to.shot = shot;
    to.number = gShotsMade;
    gShot = gShotsMade;
}
// The order is copied without waiting. Its place is only used again seven frames later; if that has happened in this moment, there is no order.
bool TakeShot(Shot& to) {
    const u32 number = gShot;
    if (!number) return false;
    const auto& from = gShots[number % kShots];
    to = from.shot;
    std::atomic_thread_fence(std::memory_order_acquire);
    return from.number == number;
}

void CameraFailed(const char* why) {             // the first problem counts; the next frame of photo mode ends it
    const char* none = nullptr;
    gCameraProblem.compare_exchange_strong(none, why);
    gShot = 0;
}

struct Kept { u64 camera; u8 place[cam::kPlaceSize]; float fov; bool placeWritten, fovWritten; };

bool BeforeCamera(u64 self, const Shot& shot, Kept& kept) {      // true: something was written, "kept" has to go back
    const auto fail = [](const char* why) { return CameraFailed(why), false; };
    const World& w = shot.world;
    u64 camera;
    if (self != w.cameras) return false;                         // not the camera of the screen
    if (!Read(self + view::kCamera, camera) || camera != w.camera || !Alive(camera)) return fail("the screen has another camera now");
    if (!Read(camera + cam::kPlace, kept.place) || !Read(camera + cam::kFov, kept.fov)) return fail("the camera is not readable");
    Vec at, ahead, up;
    float distance;
    if (!ReadPlace(kept.place, at, ahead, up, distance)) return fail("the camera's values are not as expected");
    if (!Finite(shot.at) || !Finite(shot.ahead) || !Finite(shot.up) || !std::isfinite(shot.fov) || Length(shot.at) > 1e7f ||
        std::fabs(Length(shot.ahead) - 1) > .01f || std::fabs(Length(shot.up) - 1) > .01f || std::fabs(Dot(shot.ahead, shot.up)) > .01f ||
        shot.fov < 1 || shot.fov > 150) return fail("the values for the camera are not as expected");
    u8 moved[cam::kPlaceSize];
    const Vec target = shot.at + shot.ahead * distance;          // the distance to the target stays
    std::memcpy(moved, kept.place, sizeof moved);
    std::memcpy(moved, &shot.at, sizeof target);
    std::memcpy(moved + 16, &shot.up, sizeof target);
    std::memcpy(moved + 32, &target, sizeof target);

    // While the game is paused it does not keep the matrices of the frame before; without them a moving picture smears.
    u8 matrices[view::kSize];
    if (!Read(self + view::kNow, matrices) || !Put(self + view::kBefore, matrices))
        return fail("the matrices of the frame before could not be written");

    kept.camera = camera;
    kept.placeWritten = true;
    kept.fovWritten = false;
    if (!Put(camera + cam::kPlace, moved)) return CameraFailed("the place of the camera could not be written"), true;
    kept.fovWritten = true;
    if (!Put(camera + cam::kFov, shot.fov)) return CameraFailed("the angle of view could not be written"), true;
    ++gMoved;
    return true;
}

void AfterCamera(u64 self, const Kept* kept, const Shot* shot) {
    u8 matrices[view::kSize];
    if (kept) {
        bool ok = !kept->placeWritten || Put(kept->camera + cam::kPlace, kept->place);
        ok &= !kept->fovWritten || Put(kept->camera + cam::kFov, kept->fov);
        if (!ok) {
            ++gNotTakenBack;
            CameraFailed("the camera's own values could not be written back");
        }
        if (!Read(self + view::kNow, matrices)) CameraFailed("the matrices are not readable");
        else {
            for (int i = 0; i < view::kSize; i += 4) {
                float f;
                std::memcpy(&f, matrices + i, sizeof f);
                if (std::isfinite(f)) continue;
                CameraFailed("the matrices are not numbers");
                break;
            }
            if (shot->cut != gCutSeen && Put(self + view::kBefore, matrices)) gCutSeen = shot->cut;     // no smear from a jump
        }
        gMovedLast = true;
        return;
    }
    if (!gMovedLast || (shot && self != shot->world.cameras)) return;
    // the first picture with the game's own camera again: no smear from the jump
    const bool written = Read(self + view::kNow, matrices) && Put(self + view::kBefore, matrices);
    gMovedLast = false;
    gCameraBack = written ? 1 : 2;
}

using CameraFn = void (*)(u64 cameras);
CameraFn gCameraOriginal;

// Around one call of the game's function. It is called exactly once, whatever happens here.
void OnCamera(u64 cameras) {
    if ((!gShot && !gMovedLast) || gCameraBusy.exchange(true)) return gCameraOriginal(cameras);      // a second call at the same time passes through
    Shot shot;
    Kept kept;
    const bool ordered = TakeShot(shot);
    if (ordered && cameras == shot.world.cameras) ++gCameraCalls;                // also with an old order: the function does run
    const bool written = ordered && Seconds() - shot.made <= kStale && BeforeCamera(cameras, shot, kept);
    gCameraOriginal(cameras);
    AfterCamera(cameras, written ? &kept : nullptr, ordered ? &shot : nullptr);
    gCameraBusy = false;
}

void TellOfCamera() {                            // the camera function does not write into the log itself
    if (const int back = gCameraBack.exchange(0))
        Detail("the game's own camera is back on the screen%s", back == 1 ? "" : " (the matrices of the frame before could not be written)");
}

// ---------- the keys ----------
// Those that may start photo mode. No letters and digits (the game and its chat use them), not the keys of the menus (F5, F9) and of Steam (F12).
// Not the number pad: with Shift held (the fast camera) or without NumLock, Windows calls its keys Home, End, arrows and so on.
constexpr int kStartKeys[] = {VK_PAUSE, VK_SCROLL, VK_HOME, VK_END, VK_INSERT, VK_DELETE, VK_PRIOR, VK_NEXT,
                              VK_F1, VK_F2, VK_F3, VK_F4, VK_F6, VK_F7, VK_F8, VK_F10, VK_F11};
bool MayStart(int key) { return std::find(std::begin(kStartKeys), std::end(kStartKeys), key) != std::end(kStartKeys); }

bool IsDown(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
constexpr u64 kApp = 0x51C5320, kWindowAt = 0x148;
HWND GameWindow() { return reinterpret_cast<HWND>(Get<u64>(Get<u64>(Exe() + kApp) + kWindowAt)); }
// The game's own window. Not any window of the game's process: its question whether to close the game (exe+0x47FD50) is one, too, and there the
// pointer and the keys are needed. When the game's window is not known: any of its process.
bool InFront() {
    const HWND window = GetForegroundWindow(), game = GameWindow();
    DWORD process = 0;
    if (game) return window == game;
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId();
}

class Keys {
public:
    Keys() { Forget(); }
    void Forget() { std::fill(std::begin(was_), std::end(was_), true); }         // from now on only new presses count
    bool Pressed(int key) {
        const bool down = IsDown(key), before = was_[key];
        was_[key] = down;
        return down && !before;
    }
    // Like Pressed, and also sees a key that is up again already: some keyboards send the press and the release of Pause in one go. Windows
    // remembers such a press until the next look at the key (the low bit). taps = false: the last look was too long ago for that.
    bool PressedOrTapped(int key, bool taps) {
        const int state = GetAsyncKeyState(key);
        const bool down = (state & 0x8000) != 0, before = was_[key];
        was_[key] = down;
        return !before && (down || (taps && (state & 1)));
    }
    // The same for a key that starts photo mode, with the other name it has while Ctrl is held: Windows calls Pause and ScrollLock "Break" then.
    bool StartPressed(int key, bool taps) {
        const bool held = was_[key];
        bool pressed = PressedOrTapped(key, taps);
        if (key == VK_PAUSE || key == VK_SCROLL) pressed |= PressedOrTapped(VK_CANCEL, taps) && !held;
        return pressed;
    }
private:
    bool was_[256];
};

// ---------- the mouse ----------
// By the way of its pointer: that is put back to the middle of the game's window in every frame, as the game does while playing.
class Mouse {
public:
    void Rest() { on_ = false; }
    POINT Moved() {                  // since the last call. Nothing in the first one after a rest
        constexpr int kSameFrames = 20, kMostOff = 8, kMostStep = 1500;
        POINT now;
        if (!on_) {
            same_ = 0;
            off_ = {};
            on_ = Middle(home_) && Home();
            return {};
        }
        if (!GetCursorPos(&now)) {
            on_ = false;
            return {};
        }
        const POINT d{now.x - from_.x, now.y - from_.y};
        if (d.x || d.y) {
            // The game puts the pointer back to its own middle, which can be a pixel beside this one. That looks like a mouse that
            // creeps on for ever: the same small step many times in a row means that the game's middle is there. A real slow movement
            // loses nothing.
            same_ = d.x == step_.x && d.y == step_.y ? same_ + 1 : 0;
            step_ = d;
            if (same_ >= kSameFrames && std::abs(off_.x + d.x) <= kMostOff && std::abs(off_.y + d.y) <= kMostOff) {
                home_ = {home_.x + d.x, home_.y + d.y};
                off_ = {off_.x + d.x, off_.y + d.y};
                same_ = 0;
            }
            on_ = Home();
        } else same_ = 0;
        return std::abs(d.x) > kMostStep || std::abs(d.y) > kMostStep ? POINT{} : d;
    }

private:
    bool on_ = false;
    POINT home_{}, from_{}, step_{}, off_{};     // where the pointer is put, and where it really was after that
    int same_ = 0;

    static bool Middle(POINT& to) {
        const HWND window = GetForegroundWindow();
        RECT r;
        if (!window || !GetClientRect(window, &r) || r.right < 100 || r.bottom < 100) return false;
        to = {r.right / 2, r.bottom / 2};
        return ClientToScreen(window, &to);
    }
    bool Home() { return SetCursorPos(home_.x, home_.y) && GetCursorPos(&from_); }
};

// The wheel. The game's window has a thread of its own that takes its messages one after the other (exe+0x22E46D5). While photo mode is on, Windows
// calls ReadMessage in that thread with every message that is taken; it only looks for the wheel and changes nothing.
std::atomic<HHOOK> gWheelHook{nullptr};
std::atomic<int> gWheel{0};

LRESULT CALLBACK ReadMessage(int code, WPARAM taken, LPARAM message) {
    const MSG* const m = reinterpret_cast<const MSG*>(message);
    if (code == HC_ACTION && taken == PM_REMOVE && m->message == WM_MOUSEWHEEL) gWheel += GET_WHEEL_DELTA_WPARAM(m->wParam);
    return CallNextHookEx(nullptr, code, taken, message);
}

void LeaveWheel() {
    if (const HHOOK hook = gWheelHook.exchange(nullptr)) UnhookWindowsHookEx(hook);
    gWheel = 0;
}
void FollowWheel() {
    LeaveWheel();
    const HWND window = GameWindow();
    const DWORD thread = window ? GetWindowThreadProcessId(window, nullptr) : 0;
    if (thread) gWheelHook = SetWindowsHookExW(WH_GETMESSAGE, ReadMessage, nullptr, thread);
    if (!gWheelHook) Detail("the wheel of the mouse cannot be read here (error %lu), only R and F zoom", GetLastError());
}

// ---------- the menus of other mods ----------
// The menu of this author's native mods says itself when it is open. The menus of SharpPluginLoader and its mods are drawn by its cimgui.dll. In
// every frame that is asked, as the SharpPluginLoader version does it: is the pointer on a window or a text being typed, or has a window got the
// focus since photo mode began? (One that had it before says nothing.) They are drawn in the game's main thread, too, so nothing changes meanwhile.
// That version also asks SharpPluginLoader itself whether its own menu (F9) is shown. A DLL cannot: when that menu was open before photo mode began,
// it is only noticed while the pointer is on it.
bool gFocusBefore;

__attribute__((noinline)) bool AskOtherMenu(bool& mouse, bool& focus) {
    constexpr int kWantCaptureMouse = 202, kWantTextInput = 204, kAnyWindow = 4;                 // in ImGuiIO of this version
    const HMODULE dll = GetModuleHandleW(L"cimgui.dll");
    if (!dll) return false;
    const auto find = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(dll, name)); };
    const auto context = reinterpret_cast<void* (*)()>(find("igGetCurrentContext"));
    const auto version = reinterpret_cast<const char* (*)()>(find("igGetVersion"));
    const auto io = reinterpret_cast<const u8* (*)()>(find("igGetIO"));
    const auto focused = reinterpret_cast<bool (*)(int)>(find("igIsWindowFocused"));
    __try {
        if (!context || !version || !io || !focused || !context()) return false;
        focus = focused(kAnyWindow);
        const u8* const now = io();
        mouse = !std::strncmp(version(), "1.90.2", 6) && (now[kWantCaptureMouse] || now[kWantTextInput]);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}

bool OtherMenuOpen(bool begins = false) {
    bool mouse = false, focus = false;
    AskOtherMenu(mouse, focus);
    if (begins) gFocusBefore = focus;
    if (!focus) gFocusBefore = false;
    return mouse || (focus && !gFocusBefore);
}

// ---------- the game's switch for its input ----------
// One byte in the object of the game's window: while it is not 0, the game itself empties what it has read from the keyboard, the mouse and the
// controllers, in every frame (six places ask exe+0x22E58E0, and only whether it is 0). Who writes it:
//   0, 1  the game, when Steam's overlay closes and opens (exe+0x22E3140)
//   2     the menu of this author's native mods, in every frame while it is open and until its buttons are let go. At its end it brings back what
//         it found
//   3     the menu of this author's SharpPluginLoader mods, only when it was opened with a controller. At its end it brings back what it found
//         before, but only if it finds a 2 or a 3. It leaves everything above 3 alone
//   4     this mod. Neither menu can take it away for a frame then, and neither can bring it back after photo mode: at the end the byte gets what
//         the game itself wrote last, and a menu that is still open writes its own again and remembers that
enum : u8 { kNobody, kOverlay, kNativeMenu, kOtherMenu, kOwn };

class GameInput {
public:
    bool Held() const { return held_; }
    bool OthersMenu() const { return othersMenu_; }      // Steam's overlay or another menu is open: keys and mouse are meant for it

    bool Hold() {                    // in every frame of photo mode. false = it cannot be done here
        const u64 at = Place();
        u8 now;
        if (!at || !Read(at, now) || now > kOwn) return false;
        now = static_cast<u8>(_InterlockedExchange8(reinterpret_cast<volatile char*>(at), kOwn));
        const bool menu = now == kNativeMenu || now == kOtherMenu;
        if (now <= kOverlay) othersMenu_ = now == kOverlay;
        else if (menu) othersMenu_ = true;
        else if (menuBefore_) othersMenu_ = false;
        menuBefore_ = menu;
        // A menu holds the switch and has taken over what was there. What was known of that is old then: Steam's overlay may have closed
        // since, and nobody would take a 1 away again.
        if (now != kOwn) before_ = now == kOverlay ? kOverlay : kNobody;
        held_ = true;
        return true;
    }

    void GiveBack() {                // any thread, also without gWork
        othersMenu_ = menuBefore_ = false;
        // The mark goes first: when the game's thread holds the switch again in this very moment, it is marked again, too.
        if (!held_.exchange(false)) return;
        const u64 at = Place();
        u8 now;
        if (!at || !Read(at, now)) {                     // tried again
            held_ = true;
            return;
        }
        auto* const byte = reinterpret_cast<volatile char*>(at);
        const char back = static_cast<char>(before_.load());
        for (char mine : {kOwn, kNativeMenu}) if (_InterlockedCompareExchange8(byte, back, mine) == mine) break;
        // (the native menu may hold it, too, and may have taken the 4 for what it has to bring back)
    }

private:
    static u64 Place() {
        const u64 app = Ptr(Exe() + kApp);
        return app ? app + 0x2CD9 : 0;
    }
    std::atomic<bool> held_{false}, othersMenu_{false}, menuBefore_{false};
    std::atomic<u8> before_{kNobody};
} gInput;

// ---------- the end of the block ----------
// Until what is held when photo mode ends is let go (one second at most) the game gets no input, or it would take it as pressed anew.
using PadState = DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
bool gKeyHeld[256], gPadThere[4], gLettingGo;
u32 gPadNow, gPadHeld;
double gLetGoUntil, gNextPadLook;
int gPadLook;

int ReadPad(int place) {                         // its buttons; -1 = there is none
    static PadState read;
    const HMODULE dll = read ? nullptr : GetModuleHandleW(L"XINPUT9_1_0.dll");   // the one that the game itself uses
    if (dll) read = reinterpret_cast<PadState>(reinterpret_cast<void*>(GetProcAddress(dll, "XInputGetState")));
    XINPUT_STATE s{};
    if (!read || read(static_cast<DWORD>(place), &s) != ERROR_SUCCESS) return -1;
    return s.Gamepad.wButtons | (s.Gamepad.bLeftTrigger > 30 || s.Gamepad.bRightTrigger > 30 ? 0x10000 : 0);
}

u32 ReadPads(double now) {
    u32 all = 0;
    for (int i = 0; i < 4; ++i) {
        const int buttons = gPadThere[i] ? ReadPad(i) : -1;
        gPadThere[i] = buttons >= 0;
        if (buttons >= 0) all |= static_cast<u32>(buttons);
    }
    if (now >= gNextPadLook) {                   // one empty place each time: asking for a controller that is not there is slow
        gNextPadLook = now + 0.5;
        if (!gPadThere[gPadLook]) gPadThere[gPadLook] = ReadPad(gPadLook) >= 0;
        gPadLook = (gPadLook + 1) % 4;
    }
    return all;
}

bool HoldInput(double now) {
    gLettingGo = false;
    const bool held = gInput.Hold();
    gPadNow = ReadPads(now);
    return held;
}
void GiveInputBack() {
    gLettingGo = false;
    gInput.GiveBack();
}
void LetInputGo(double now) {                    // the game gets its input as soon as nothing is held any more
    if (!gInput.Held()) return;
    gLettingGo = true;
    gLetGoUntil = now + 1;
    gPadHeld = gPadNow;
    for (int i = 1; i < 255; ++i) gKeyHeld[i] = IsDown(i);
}
void RestInput(double now) {                     // in every frame outside of photo mode
    if (!gInput.Held()) return;
    if (!gLettingGo) return GiveInputBack();
    gPadHeld &= ReadPads(now);
    bool held = gPadHeld != 0;
    for (int i = 1; i < 255; ++i) held |= gKeyHeld[i] = gKeyHeld[i] && IsDown(i);
    if (!held || now > gLetGoUntil || !InFront() || !gInput.Hold()) GiveInputBack();
}

// ---------- the few words on the screen. Nothing of it stays: it goes away by itself ----------
// Under gWork, as they can come from the other thread, too.
struct Screen {
    static constexpr double kHelpSeconds = 7, kNoticeSeconds = 2.5;
    Words help, notice;              // empty = none
    Long shown;
    double helpUntil = 0, noticeUntil = 0, at = 0;

    bool HelpOn(double now) const { return help.t[0] && now < helpUntil; }
    void Help(const Words& text, double now) {
        help = text;
        helpUntil = now + kHelpSeconds;
    }
    void Notice(const Words& text, double now, double seconds = kNoticeSeconds) {
        notice = text;
        noticeUntil = now + seconds;
    }
    void Clear(double now) {
        help = notice = {};
        Tick(now);
    }
    void Tick(double now) {
        if (now >= helpUntil) help = {};
        if (now >= noticeUntil) notice = {};
        shown = {"%s%s%s", notice.t, notice.t[0] && help.t[0] ? "\n" : "", help.t};
        at = now;
    }
} gScreen;
SRWLOCK gWork = SRWLOCK_INIT;        // held while photo mode works or is put back. The camera function never takes it

void DrawScreen(const Canvas& c) {   // at the bottom in the middle
    static Long text;
    if (!TryAcquireSRWLockExclusive(&gWork)) return;             // the other thread puts everything back just now
    text = gScreen.shown;
    const bool old = Seconds() - gScreen.at > 0.5;               // the game's updates stand still
    ReleaseSRWLockExclusive(&gWork);
    if (old || !text.t[0]) return;
    float width, height;
    c.textSize(c.textHeight, text.t, &width, &height);
    DrawLabel(c, c.width * 0.5f, c.height - 30 - height - 16 * c.unit, text.t, 0.55f, true);
}

// ---------- photo mode itself ----------
std::atomic<bool> gOn{false}, gTimeStopped{false}, gOthersHere{false};
std::atomic<const Spoken*> gRefused{nullptr}, gEnded{nullptr};   // why it did not start the last time; why it ended by itself
Keys gKeys;
Mouse gMouse;
World gWorld;
int gRuns, gFrame;
double gStartedAt, gLast, gLastTry = -1e9;
const char* gStep = "";              // the step that is worked on, for the log

// what has to be put back
std::atomic<u64> gPausedMain{0};     // the object whose pause switch this mod set; 0 = nothing to put back
bool gStepWritten;
bool gHide, gHideHunter;             // what the player wants
int gDrawnBefore;                    // the most displays that were drawn in this run when they were about to be hidden
int gPauseFrame, gStepFrame, gHideAgain, gCallsSeen;
double gCallsAt;
bool Owes() { return gPausedMain || gBits.Owes() || HidesOwed() || gModelBits.Owes() || gFadeIn; }

// for the log: does the time really stand still, does the picture really move
struct Tally { int frames, hunter, quest, picture; } gStill, gRunning;
int gSteps;
float gHunterBefore;
i64 gQuestBefore;
u64 gPictureBefore;

void Count() {
    float motion;
    i64 quest = 0;
    u64 view[view::kSize / 8], picture = 17;
    bool read = ReadMotion(gWorld.player, motion);
    read &= Read(gWorld.quest + 0x13180, quest);
    if (Read(gWorld.cameras + view::kNow, view)) for (u64 v : view) picture = picture * 31 + v;
    // the frame that has just passed: a stopped one, a running one, or one in between (not counted)
    Tally* const t = !gTimeStopped ? &gRunning : gFrame > gPauseFrame + 2 && !gStepWritten ? &gStill : nullptr;
    if (t && read && gFrame > 1) {
        ++t->frames;
        t->hunter += motion != gHunterBefore;
        t->quest += quest != gQuestBefore;
        t->picture += picture != gPictureBefore;
    }
    gHunterBefore = motion;
    gQuestBefore = quest;
    gPictureBefore = picture;
}

void WriteCounts() {
    const Tally &s = gStill, &r = gRunning;
    Detail("RUN %d RESULT: while the time stood still, %d frames: the hunter's motion changed in %d, the quest's clock in %d, the picture in "
           "%d; while it ran, %d frames: %d, %d, %d; one-frame steps %d; pictures moved %d, camera not taken back %d; displays: hidden %d times, "
           "closed by themselves %d, not writable %d; put back: %s; pause switch now %d, step %d",
           gRuns, s.frames, s.hunter, s.quest, s.picture, r.frames, r.hunter, r.quest, r.picture, gSteps, gMoved.load(), gNotTakenBack.load(),
           gBits.hidden, gBits.closed, gBits.unwritable, Owes() ? "NOT EVERYTHING, it is tried again" : "everything",
           Get<u8>(gWorld.main + mainly::kSwitch), Get<i32>(gWorld.main + mainly::kStepFrames));
}

// ---------- the displays and the hunter ----------
void HideDisplays(bool afterStep) {
    if (!gBroken[kFlags] && !HoldHides(gWorld.gui)) Break(kFlags, "the two switches of the game for hidden displays are not usable");
    if (!gTimeStopped || gBroken[kBits]) return;
    const int had = HideBits(afterStep);
    if (had < 0) Break(kBits, "the list of displays is not as expected");
    else if (had > 0) Detail("%d displays hidden%s", had, afterStep ? " again after the one-frame step" : "");
}
void ShowDisplays() {
    GiveBackHides();
    GiveBackBits();
}

bool HideHunter() {
    if (gBroken[kHunter]) return false;
    const Words why = HideModels(gWorld.player);
    if (why.t[0]) Break(kHunter, why.t);
    return !why.t[0];
}

// ---------- the time ----------
Reason StopTime(double now) {
    if (gBroken[kTime]) return {kOdd, "%s", gBrokenWhy[kTime].t};
    if (const Words used = PauseProblem(gWorld.main); used.t[0]) return {kPauseUsed, "%s", used.t};
    gPausedMain = gWorld.main;       // before the write: whatever goes wrong now, the switch is put back
    if (!Put(gWorld.main + mainly::kSwitch, u8{1})) return {kOdd, "the pause switch could not be written"};
    gTimeStopped = true;
    gPauseFrame = gFrame;
    gHideAgain = gFrame + 3;
    gCallsSeen = gCameraCalls;
    gCallsAt = now;
    if (!gBroken[kNear]) if (const char* why = StopFading()) Break(kNear, why);
    Detail("the time stands still from here");
    if (gHideHunter) HideHunter();
    return {};
}

void ReleasePause() {
    const u64 main = gPausedMain;
    u8 now;
    i32 step;
    if (!main) return;
    if (!StillThere(kThing[kMain], main)) {
        gPausedMain = 0;
        return Detail("the pause switch: its object is gone, nothing to put back");
    }
    if (!Read(main + mainly::kSwitch, now)) return Detail("the pause switch is not readable, trying again");
    // a step that was asked for and has not run yet is taken back, too
    if (gStepWritten && Read(main + mainly::kStepFrames, step) && step == 1) Put(main + mainly::kStepFrames, i32{0});
    gStepWritten = false;
    if (now > 1) Detail("the pause switch holds %d, which is not from this mod; left as it is", now);
    else if (now == 0) Detail("the pause switch was already off");
    else if (!Put(main + mainly::kSwitch, u8{0})) return Detail("the pause switch could not be written back, trying again");
    else Detail("the pause switch is off");
    gPausedMain = 0;
}

// The time runs again. What was taken from the drawn things goes back first: the game keeps it up itself from now on.
bool LetTimeRun(const char* why) {
    Detail("the time runs again: %s", why);
    gTimeStopped = false;
    bool ok = GiveBackBits();
    ok &= GiveBackModels();
    ok &= GiveBackFading();
    ReleasePause();
    return ok && !gPausedMain;
}

Reason BreakTime(const char* why) {
    Break(kTime, why);
    return {kOdd, "%s", why};
}

Reason TimeProblem() {               // why the stopped time is not as it should be
    const u64 main = gWorld.main;
    float speed = 0;
    u8 wanted = 0;
    if (!Read(main + mainly::kSpeed, speed) || speed != 1)
        return {kPauseUsed, "the speed of the game was changed (%.7g)", static_cast<double>(speed)};
    if (!gTimeStopped) return {};
    if (!Read(main + mainly::kSwitch, wanted) || wanted != 1) return {kPauseUsed, "something else changed the pause switch (%d)", wanted};
    if (gFrame >= gPauseFrame + 2 && Get<u8>(main + mainly::kPaused) != 1) return BreakTime("the game did not take the pause switch over");
    if (gStepWritten && gFrame >= gStepFrame + 1) {
        gStepWritten = false;
        if (const i32 left = Get<i32>(main + mainly::kStepFrames))
            return BreakTime(Words("the game did not take the one-frame step (%d left)", left).t);
        if (gHide) HideDisplays(true);
        if (gHideHunter) gModelBits.Hide(gModels, gModelCount, false, true);     // the game may have shown one again
        gHideAgain = gFrame + 2;
    }
    if (gStill.frames >= 60 && gStill.hunter > gStill.frames / 2)
        return BreakTime(Words("the hunter went on moving in %d of %d frames although the time was stopped", gStill.hunter, gStill.frames).t);
    return {};
}

// ---------- end ----------
// Every part on its own: what fails is tried again later. quick: the game gets its input in this frame, whatever is held.
void PutBack(double now, bool quick) {
    gLastTry = now;
    gTimeStopped = false;
    ForgetShot();
    GiveBackBits();
    GiveBackModels();
    GiveBackFading();
    GiveBackHides();
    ReleasePause();
    gMouse.Rest();
    LeaveWheel();
    if (quick || !InFront()) GiveInputBack();
    else LetInputGo(now);
}

void End(const Reason& why, double now, bool quick = false) {    // no reason: the player ended it
    if (!gOn) return PutBack(now, quick);
    gOn = false;
    gEnded = why.say;
    Detail("RUN %d END after %.1f s, %d frames, at the step \"%s\": %s%s; camera %s", gRuns, now - gStartedAt, gFrame, gStep,
           why ? "STOPPED: " : "by the key", why.log.t, gFly.Text().t);
    PutBack(now, quick);
    gScreen.Help({}, now);
    gScreen.Notice(why ? Words("Photo mode off: %s", why.say->en) : Words(), now);
    WriteCounts();
}

// ---------- start ----------
int gKey = 0, gKeySeen = -1;         // the key that starts and ends it, 0 = none; the setting that was seen last
Words HelpText() {
    char key[48];
    KeyName(gOn && gKey ? gKey : gSettings[kKey].I(), key, sizeof key);
    const bool time = gTimeStopped || (!gOthersHere && !gBroken[kTime]);
    return {"WASD move   Q E down, up   Mouse / arrows turn   Z C roll   Wheel / R F zoom   Shift fast   Ctrl slow\n"
            "%s   1 2 mark A, B   3 A to B   4 back and forth   Backspace reset\nK these keys   %s end%s",
            time ? "T time   . one frame   H displays   J hunter" : "H displays", key,
            gOthersHere ? "   Others are here: time runs on, a hit ends this" : ""};
}

Reason Begin(double now, Company& company) {
    World w;
    if (Reason why = Look(w, company)) return why;
    const bool stop = company.alone && !gBroken[kTime];
    gStep = "looking whether the hunter can be hit";
    if (Reason why = BeginHits(w.player)) return why;
    if (stop) {
        gStep = "looking at the pause switch";
        if (const Words used = PauseProblem(w.main); used.t[0]) return {kPauseUsed, "%s", used.t};
    }
    gStep = "taking over the camera";
    u8 place[cam::kPlaceSize];
    float fov, distance;
    Vec hunter, at, ahead, up;
    if (!Read(w.camera + cam::kPlace, place) || !Read(w.camera + cam::kFov, fov) || !Read(w.player + hunter::kPosition, hunter) ||
        !ReadPlace(place, at, ahead, up, distance))
        return {kOdd, "the camera's values are not as expected, or the place of the hunter is not readable"};
    const int side = RightSide(w.cameras, ahead);
    if (!gFly.Begin(place, fov, hunter, side)) return {kOdd, "the camera's values are not as expected"};
    if (const float away = Length(gFly.start.at - hunter); away > 20000)
        return {kOdd, "the camera is %.0f m from the hunter", static_cast<double>(away / 100)};

    gStep = "blocking the game's input";
    if (!InFront()) return {kNotReady, "the window of the game is not in front"};
    if (!HoldInput(now)) return {kOdd, "the game's input cannot be blocked here"};

    // from here on something is changed
    ++gRuns;
    gWorld = w;
    gStartedAt = gLast = now;
    gFrame = 0;
    gStepWritten = gHideHunter = false;
    gHide = true;
    gBits.Clear();
    gDisplaysOf = w.gui;
    ForgetShot();
    gCameraProblem = nullptr;
    gMoved = gNotTakenBack = 0;
    gStill = gRunning = {};
    gSteps = 0;
    gOthersHere = !company.alone;
    Long drawn;
    CountDrawn(&drawn);
    Detail("RUN %d START: stage %d, quest %d state %d; %s; %s; camera %s; the right side is %s; displays drawn %s", gRuns, w.stage, w.id, w.phase,
           company.why.t, company.info.t, gFly.Text().t, side == 0 ? "not known, taken as usual" : side < 0 ? "-1" : "1", drawn.t);
    if (stop) {
        gStep = "stopping the time";
        if (Reason why = StopTime(now)) return why;
    }
    gStep = "hiding the displays";
    gDrawnBefore = CountDrawn();
    HideDisplays(false);
    gStep = "moving the picture";
    SetShot(gFly.ToShot(w, now));
    gCallsSeen = gCameraCalls;
    gCallsAt = now;
    gKeys.Forget();
    gMouse.Rest();
    FollowWheel();
    OtherMenuOpen(true);
    gOn = true;
    gStep = "running";
    if (On(kShowHelp)) gScreen.Help(HelpText(), now);
    return {};
}

void Press(double now) {             // the key: starts photo mode, or ends it at once
    if (gOn) return End({}, now);
    gEnded = nullptr;
    gStep = "looking";
    Company company;
    const Reason why = Owes() ? Reason(kNotReady, "something of the last time is not put back yet") : Begin(now, company);
    gRefused = why.say;
    if (!why) return;
    Detail("NOT STARTED at the step \"%s\": %s [alone or not: %s; %s]", gStep, why.log.t, company.why.t, company.info.t);
    PutBack(now, false);
    gScreen.Notice({"Photo mode: %s", why.say->en}, now);
}

// ---------- every frame, before the game's own work of this frame ----------
const char* NoTime() {
    return gOthersHere ? "Others are here: time runs on" : gBroken[kTime] ? "The time cannot be stopped here" : nullptr;
}

void NoKeys() {
    gKeys.Forget();
    gMouse.Rest();
    gWheel = 0;
}

Wish ReadWish() {
    const auto two = [](int less, int more) { return static_cast<float>(IsDown(more)) - static_cast<float>(IsDown(less)); };
    const POINT mouse = Number(kMouseSensitivity) > 0 ? gMouse.Moved() : POINT{};
    const float wheel = static_cast<float>(gWheel.exchange(0)) / WHEEL_DELTA;
    if (IsDown(VK_MENU)) return {};  // Alt+Tab and the like are not for the camera
    return {two('A', 'D'), two('Q', 'E'), two('S', 'W'), two(VK_LEFT, VK_RIGHT), two(VK_DOWN, VK_UP), two('Z', 'C'), two('R', 'F'),
            static_cast<float>(mouse.x), static_cast<float>(mouse.y), std::clamp(wheel, -10.0f, 10.0f), IsDown(VK_SHIFT), IsDown(VK_CONTROL)};
}

bool TimeKey(double now) {           // these two give false when photo mode has ended
    if (gTimeStopped) {
        if (LetTimeRun("by the key")) return true;
        End({kOdd, "the time could not be let go"}, now, true);
        return false;
    }
    if (const char* no = NoTime()) {
        gScreen.Notice({"%s", no}, now);
        return true;
    }
    const Reason why = StopTime(now);
    if (!why) return true;
    Detail("the time was not stopped: %s", why.log.t);
    if (gPausedMain) {
        End(why, now, true);
        return false;
    }
    gScreen.Notice({"Time: %s", why.say->en}, now);
    return true;
}

bool StepKey(double now) {
    if (!gTimeStopped) {
        const char* const no = NoTime();
        gScreen.Notice({"%s", no ? no : "Stop the time first (T)"}, now);
        return true;
    }
    if (gStepWritten || gFrame <= gPauseFrame + 2) return true;
    gStepWritten = true;
    gStepFrame = gFrame;
    ++gSteps;
    if (Put(gWorld.main + mainly::kStepFrames, i32{1})) return true;
    End(BreakTime("the one-frame step could not be written"), now, true);
    return false;
}

void DisplaysKey(double now) {
    gHide = !gHide;
    if (gHide) {
        gDrawnBefore = std::max(gDrawnBefore, CountDrawn());
        HideDisplays(false);
        gHideAgain = gFrame + 3;
        return Detail("displays hidden by the key");
    }
    ShowDisplays();
    const int drawn = CountDrawn();
    Detail("displays shown by the key: %d are drawn now, %d were before they were hidden", drawn, gDrawnBefore);
    // those that the game itself closed while its time ran are opened by the game, and that needs time, too
    if (gTimeStopped && drawn >= 0 && drawn < gDrawnBefore) gScreen.Notice({"The displays return when the time runs (T)"}, now);
}

void HunterKey(double now) {
    if (!gTimeStopped) {
        const char* const no = NoTime();
        return gScreen.Notice({"%s", no ? no : "Stop the time first (T)"}, now);
    }
    if (gHideHunter) {
        gHideHunter = false;
        GiveBackModels();
        return;
    }
    gHideHunter = HideHunter();
    if (!gHideHunter) gScreen.Notice({"The hunter cannot be hidden here"}, now);
}

void PathKey(double now, bool back) {
    const float seconds = Number(kPathSeconds);
    if (gFly.playing) return gFly.Stop();
    if (!gFly.Play(now, static_cast<double>(seconds), On(kPathEase), back)) return gScreen.Notice({"Mark A (1) and B (2) first"}, now);
    gScreen.Clear(now);
    Detail("from A to B in %s s%s%s", Num(seconds).t, back ? ", back and forth" : "", On(kPathEase) ? ", soft" : "");
}

// The keys that do one thing at each press. false = photo mode has ended.
bool Commands(double now) {
    enum { kT, kPeriod, kH, kJ, kK, kBack, k1, k2, k3, k4, kCount };
    constexpr int kKeys[kCount] = {'T', VK_OEM_PERIOD, 'H', 'J', 'K', VK_BACK, '1', '2', '3', '4'};
    bool pressed[kCount];
    for (int i = 0; i < kCount; ++i) pressed[i] = gKeys.Pressed(kKeys[i]);
    if (IsDown(VK_MENU)) return true;
    if (pressed[kK]) gScreen.Help(gScreen.HelpOn(now) ? Words() : HelpText(), now);
    if (pressed[kT] && !TimeKey(now)) return false;
    if (pressed[kPeriod] && !StepKey(now)) return false;
    if (pressed[kH]) DisplaysKey(now);
    if (pressed[kJ]) HunterKey(now);
    if (pressed[kBack]) {
        gFly.Reset();
        Detail("the camera is back at its start");
    }
    if (pressed[k1]) {
        gFly.a = gFly.now;
        gFly.hasA = true;
        gScreen.Notice({"A"}, now, 0.8);
        Detail("A: %s", gFly.Text().t);
    }
    if (pressed[k2]) {
        gFly.b = gFly.now;
        gFly.hasB = true;
        gScreen.Notice({"B"}, now, 0.8);
        Detail("B: %s", gFly.Text().t);
    }
    if (pressed[k3] || pressed[k4]) PathKey(now, pressed[k4]);
    return true;
}

void Frame(double now) {
    const auto end = [&](const Reason& why) { End(why, now, true); };
    const double dt = now - gLast;
    World w;
    Company company;
    ++gFrame;
    gLast = now;
    gStep = "looking";
    if (const Reason why = Look(w, company)) return end(why);
    if (!(w == gWorld)) return end({kNotReady, "not the same as at the start (now %s; at the start %s)", w.Text().t, gWorld.Text().t});
    Count();

    gStep = "looking for other hunters";
    if (gOthersHere != !company.alone) Detail("alone or not has changed: %s; %s", company.why.t, company.info.t);
    gOthersHere = !company.alone;
    if (gOthersHere && gPausedMain) {
        if (!LetTimeRun("not alone any more")) return end({kOdd, "the time could not be let go"});
        gScreen.Notice({"Others are here: time runs on"}, now);
    }

    gStep = "looking at the time";
    if (const Reason why = TimeProblem()) return end(why);
    gStep = "looking for a hit";
    if (const Reason why = LookForHit(gWorld.player)) return end(why);
    gStep = "looking at the picture";
    if (const char* problem = gCameraProblem) return end({kOdd, "%s", problem});
    if (const int calls = gCameraCalls; calls != gCallsSeen) {
        gCallsSeen = calls;
        gCallsAt = now;
    } else if (now - gCallsAt > 1 && gFrame > 10)
        return end(gTimeStopped ? BreakTime("the game's camera function does not run while the time stands still")
                                : Reason(kOdd, "the game's camera function does not run"));

    gStep = "keeping the displays hidden";
    if (gHide && (!gTimeStopped || gFrame <= gHideAgain || gFrame % 30 == 0)) HideDisplays(false);
    if (!gTimeStopped && gFrame % 300 == 60) {
        Long drawn;
        CountDrawn(&drawn);
        Detail("displays that are drawn although they are %s: %s", gHide ? "hidden" : "shown", drawn.t);
    }

    gStep = "reading the keys";
    Wish wish;
    const bool menu = OtherMenuOpen() || MenuIsOpen();
    if (!InFront()) {
        GiveInputBack();
        NoKeys();
    } else {
        if (!HoldInput(now)) return end({kOdd, "the game's input cannot be blocked any more"});
        if (menu || gInput.OthersMenu()) NoKeys();
        else {
            if (!Commands(now)) return;
            wish = ReadWish();
        }
    }

    gStep = "moving the camera";
    gFly.Step(now, dt, wish, {Number(kCameraSpeed) * 100, Number(kMouseSensitivity) / 100, Number(kZoomIn), Number(kZoomOut),
                          Number(kMaxDistance) * 100});
    SetShot(gFly.ToShot(gWorld, now));
    gStep = "running";
}

void TickPhoto(double now) {
    if (gOn) Frame(now);
    else {
        RestInput(now);
        if (Owes() && now - gLastTry > 0.1) {
            gLastTry = now;
            GiveBackBits();
            GiveBackModels();
            GiveBackFading();
            GiveBackHides();
            ReleasePause();
        }
    }
    gScreen.Tick(now);
}

// ---------- the key that starts and ends it ----------
Keys gStartKeys;                     // a key that is already held when the game starts does not count
double gKeyReadAt = -99, gMenuKeyAt = -99, gRefusedAt = -99;
const char* gRefusedWhy;             // why the key was not followed the last time

void UseKey() {
    char name[48];
    const int key = gSettings[kKey].I();
    gKeySeen = key;
    if (gOn && !MayStart(key)) return;           // the old key still ends what it has started. Then KeyPressed comes here again
    gKey = MayStart(key) ? key : 0;
    gStartKeys.Forget();
    KeyName(gKeySeen, name, sizeof name);
    if (!gKey) Log("Key in " MOD_NAME ".ini is \"%s\": no key that can be used here", name);
}

// Is it the key that opens the menu of this author's SharpPluginLoader mods? The file is only read when a key was picked.
bool OpensOtherMenu(int key) {
    static char text[32768];
    wchar_t path[MAX_PATH], full[MAX_PATH];
    char name[48], quoted[52];
    HMODULE own = nullptr;
    constexpr DWORD kHow = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleW(L"coreclr.dll") || !GetModuleHandleExW(kHow, reinterpret_cast<LPCWSTR>(&gKeySeen), &own)) return false;
    const DWORD length = GetModuleFileNameW(own, path, MAX_PATH);
    wchar_t* const end = length && length < MAX_PATH ? std::wcsrchr(path, L'\\') : nullptr;
    if (!end) return false;
    end[1] = 0;
    if (_snwprintf_s(full, MAX_PATH, _TRUNCATE, L"%lsCSharp\\ModMenuSettings\\ModMenuSettings.json", path) < 0) return false;
    const HANDLE file = CreateFileW(full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD size = 0;
    if (!ReadFile(file, text, sizeof text - 1, &size, nullptr)) size = 0;
    CloseHandle(file);
    text[size] = 0;
    const char* at = std::strstr(text, "\"MenuKey\"");
    if (at) at = std::strchr(at + 9, ':');
    if (!at) return false;
    KeyName(key, name, sizeof name);
    std::snprintf(quoted, sizeof quoted, "\"%s\"", name);
    return !_strnicmp(at + 1 + std::strspn(at + 1, " \t\r\n"), quoted, std::strlen(quoted));
}

// The menu takes any key but its own. One that cannot be used here leaves the old one, as in the C# version. The news of the key can come a moment
// after the menu has stopped waiting. "No key" in the menu counts, and a key in the ini file stays as it is: the menu says when it cannot be used.
void TakeKeyOfMenu() {
    if (!MenuTakesKey() && Seconds() - gMenuKeyAt > 1) return;
    const int key = gSettings[kKey].I();
    int now = key == VK_CANCEL ? VK_PAUSE : !key || MayStart(key) ? key : gKeySeen;
    if (now && now != gKeySeen && OpensOtherMenu(now)) now = gKeySeen;
    if (now == key) return;
    gSettings[kKey].value = now;
    SettingChanged();
}

bool KeyPressed(double now) {
    if (gSettings[kKey].I() != gKeySeen || (!gOn && gKey && gKey != gKeySeen)) UseKey();
    const bool taps = now - gKeyReadAt < 0.5;    // else it may have been pressed long ago, in a loading
    gKeyReadAt = now;
    if (MenuTakesKey()) {
        gMenuKeyAt = now;
        gStartKeys.Forget();
        return false;
    }
    if (!gKey || !gStartKeys.StartPressed(gKey, taps)) return false;
    // In another window the key is meant for that one, also while photo mode is on: the time must not start to run unnoticed.
    // Shift and Ctrl do not matter (the hunter may be running); Alt+F4 and the like must not start it.
    const char* const why = !InFront() ? "another window is in front" : gOn ? nullptr : !On(kEnabled) ? "the mod is switched off" :
                            IsDown(VK_MENU) ? "Alt is held" : nullptr;
    if (!why) return true;
    if (why != gRefusedWhy || now - gRefusedAt > 10) {
        char name[48];
        KeyName(gKey, name, sizeof name);
        gRefusedWhy = why;
        gRefusedAt = now;
        Detail("the key %s was pressed but not followed: %s", name, why);
    }
    return false;
}

// ---------- the two threads ----------
constexpr double kSilence = 2;                   // seconds without an update of the game before everything is put back
std::atomic<double> gLastUpdate{0};

// The game stopped calling the mod (a loading, or it hangs): everything is put back from here. It is not started again.
DWORD WINAPI Watch(void*) {
    const auto silent = [] { return Seconds() - gLastUpdate; };
    for (;;) {
        Sleep(250);
        if (silent() <= kSilence || (!gOn && !Owes() && !gInput.Held())) continue;
        bool mine = false;
        for (int i = 0; i < 20 && !(mine = TryAcquireSRWLockExclusive(&gWork)); ++i) Sleep(5);
        if (!mine) {                             // the game hangs in the middle of the mod's own work: at least its input goes back
            if (silent() > kSilence) gInput.GiveBack();
            continue;
        }
        if (const double s = silent(); s > kSilence) End({kNotReady, "no update of the game for %.1f s", s}, Seconds(), true);
        ReleaseSRWLockExclusive(&gWork);
    }
}

void Tick() {
    static bool shown;
    const double now = Seconds();
    gLastUpdate = now;
    TellOfCamera();
    const bool pressed = KeyPressed(now);        // the key comes before everything else
    AcquireSRWLockExclusive(&gWork);
    if (pressed) Press(now);
    else if (gOn && !On(kEnabled)) End({}, now);
    TickPhoto(now);
    const bool words = gScreen.shown.t[0] != 0;
    ReleaseSRWLockExclusive(&gWork);
    if (words != shown) SetOverlay(words ? DrawScreen : nullptr);
    shown = words;
}

// ---------- the page in the menu ----------
char gOffReason[960];                            // why the mod does nothing until the game is restarted

void Status(char* to, int size, bool ja) {
    Text<1020> all;
    const Spoken *refused = gRefused, *ended = gEnded;
    const char* const dot = ja ? "。" : ".";
    char key[48];
    KeyName(gSettings[kKey].I(), key, sizeof key);
    if (gOffReason[0]) all.Add(LWY_WARN "%s%.500s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", gOffReason);
    else if (!On(kEnabled)) all.Add("%s", ja ? "切ってあります。" : "Off.");
    else if (!gKey && gKeySeen >= 0) all.Add(LWY_WARN "%s", ja ? "使えるキーが決まっていません。" : "No usable key is set.");
    else if (gOn && gTimeStopped) all.Add("%s", ja ? "入っています。時間は止まっています。" : "On. The time stands still.");
    else if (gOn) all.Add("%s", ja ? "入っています。時間は動いています。" : "On. The time runs.");
    else if (refused) all.Add(LWY_WARN "%s%s%s", ja ? "始まりませんでした：" : "Did not start: ", ja ? refused->ja : refused->en, dot);
    else if (ended) all.Add(LWY_WARN "%s%s%s", ja ? "自動で終わりました：" : "Ended by itself: ", ja ? ended->ja : ended->en, dot);
    else if (ja) all.Add("クエスト、探索、導きの地で %s を押すと始まり、もう一度押すと終わります。", key);
    else all.Add("%s starts and ends it, on a quest, an expedition or in the Guiding Lands.", key);
    if (gBroken[kTime] && !gOffReason[0])
        all.Add("\n" LWY_WARN "%s", ja ? "今回の起動では時間を止められません。カメラを動かすことだけできます。"
                                       : "The time cannot be stopped in this game start: free camera only.");
    all.Add("\n%s", ja ? "ほかの人がいる間は時間が止まりません。カメラと表示を消すことだけでき、攻撃を受けると終わります。"
                       : "With other hunters the time runs on: free camera and hidden displays only, and any hit ends it.");
    std::snprintf(to, static_cast<std::size_t>(size), "%s", all.t);
}

void DrawKeyList(const Ui& ui) {
    if (!ui.fold("keys", ui.ja ? "フォトモードの中のキー" : "Keys in photo mode")) return;
    ui.note(ui.ja ? "W A S D：動く\nQ、E：下、上\nマウスか矢印：向き\nZ、C：傾ける\nホイールか R、F：ズーム\nShift、Ctrl：速く、ゆっくり\nBackspace：始めの位置に戻す\n"
                    "T：時間を止める、動かす\nピリオド：1 コマ進める（表示が一瞬出ることがあります）\nH：画面の表示を消す、出す\nJ：自分のハンターを消す、出す（時間が止まっている間）\n"
                    "1、2：A の場所、B の場所を覚える\n3：A から B へ動かす\n4：行き来する\nK：キーの一覧を出す"
                  : "W A S D: move\nQ, E: down, up\nMouse or arrows: turn\nZ, C: roll\nWheel or R, F: zoom\nShift, Ctrl: faster, slower\n"
                    "Backspace: back to the start\nT: time on or off\nPeriod: one frame further (the displays can flash up)\nH: displays on or off\n"
                    "J: your hunter on or off, while the time stands still\n1, 2: mark point A, point B\n3: play the way from A to B\n"
                    "4: back and forth\nK: show the keys");
}

// ---------- start, changes, stop ----------
void Changed() { if (gSettings[kKey].I() != gKeySeen) TakeKeyOfMenu(); }

bool Off(const char* why) {
    std::snprintf(gOffReason, sizeof gOffReason, "%s", why);
    Log("does nothing in this game start: %s", why);
    return false;
}

bool Start() {
    if (const Long bad = CodeProblem(); bad.t[0]) return Off(bad.t);
    const Long other = NotAsExpected(0);         // before it is changed
    HookRequest hook{{Exe() + kCameraFunction, {}, kCut}, reinterpret_cast<void*>(OnCamera), reinterpret_cast<void**>(&gCameraOriginal),
                     "of the camera function", {}};
    u8 start[kMostCode];
    BytesOf(kCode[0].bytes, start);
    std::memcpy(hook.spot.start, start, kHead);
    if (!InstallHooks(&hook, 1)) return Off(hook.state == HookState::OtherBytes ? other.t : "the hook could not be set");
    Detail("hook set at +0x%llX, first bytes now %s", kCameraFunction, HexAt(Exe() + kCameraFunction, 12).t);
    gLastUpdate = Seconds();
    if (const HANDLE thread = CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr)) CloseHandle(thread);
    else return Off("the thread that puts everything back could not be started");
    return true;
}

// The C# version of this mod has appeared. The camera function passes the calls on from now on, and what cannot be put back yet is tried again by
// Watch.
void Stop() {
    AcquireSRWLockExclusive(&gWork);
    End({kNotReady, "the C# version of the mod is there"}, Seconds(), true);
    for (int i = 0; i < 5 && Owes(); ++i) {
        Sleep(5);
        PutBack(Seconds(), true);
    }
    if (Owes()) Log("not everything could be put back yet");
    ReleaseSRWLockExclusive(&gWork);
    SetOverlay(nullptr);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "Stops the time, hides the displays and lets the camera fly.",
    .aboutJa = "時間を止め、画面の表示を消して、カメラを自由に動かします。",
    .settings = gSettings, .settingCount = kSettingCount,
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
