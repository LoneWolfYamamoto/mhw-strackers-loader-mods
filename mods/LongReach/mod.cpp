// Long Reach with Any Color Aura (LongReach), the version for Stracker's Loader.
//
// Melee weapons hit farther: the tip end of the blade's hitboxes moves out, the end near the hunter stays. The bow and the bowguns get a longer
// critical distance. The longer part is shown as a glowing aura in a color of your choice.
//
// Melee: the shapes of the hitboxes are data of the weapon type. The game reads them again on every pass, so a change is used at once, also in
//   the middle of a swing. Only the tip end moves out, by (factor - 1) x the length of the weapon; the thickness, the kind of shape and all the
//   rest stay. Shapes that are no blade (kicks, shield, handle, kinsect, shots) are not in the lists below and are never changed.
//   The data is one resource per weapon type, shared by all hunters with that weapon on this PC. Every changed number is remembered as the game
//   loaded it, and is written back when the mod is switched off, another weapon is taken or the mod stops. New lengths are always worked out from
//   the loaded numbers, so nothing adds up. Numbers of another mod are left alone.
// Bow and bowguns: every arrow and bullet has its own limits. When it starts, one function works them out: near and far end of the critical
//   distance, the longest flight, where it begins to drop. The hook multiplies the numbers of the own hunter's shots right before that, so
//   nothing has to be put back. Three more hooks do the same for the mark of the reticle, which would keep showing the old distance otherwise.
// Aura: tick() reads the camera and the weapon together, once per frame, and keeps finished pictures. They are drawn when the game shows its
//   picture, as one mesh per glow whose colors come from a soft falloff.
//
// The parts are independent: when the game's code for the shots or the reticle is not as expected, or another mod hooks it, that part stays off,
// the log and the menu say so, and the rest works. No function of the game is called except those that are hooked.
//
// SnsLongReach (Sword & Shield only, for SharpPluginLoader) changes the same numbers: while it is installed, the Sword & Shield is left to it.
#include "../../base/lwy_game.h"
#include "../../base/lwy_shared.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>

#undef far                                       // windows.h makes these two words empty
#undef near

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
constexpr int kWeapons = 14, kBlades = 11;       // weapon types: 0..10 melee, 11 bow, 12 heavy bowgun, 13 light bowgun
constexpr const char* kWhenEn[] = {"While the weapon is drawn", "Only while attacking", nullptr};
constexpr const char* kWhenJa[] = {"武器を抜いている間", "攻撃している間だけ", nullptr};

void StateLine(char* to, int size, bool ja);
void DrawWarning(const Ui& ui);
void DrawColor(const Ui& ui);
void DrawWhen(const Ui& ui);
void DrawOwn(const Ui& ui);
const char* IfAura(bool);
const char* IfTrail(bool);

#define PERCENT .formatEn = "%.0f%%", .formatJa = "%.0f%%", .menuTimes = 100
#define TIMES .formatEn = "x%.3g", .formatJa = "%.3g 倍"
#define PRIMARY(name, normal, english) \
    {.section = "Aura", .key = name, .kind = Kind::Int, .flags = kInPanel, .value = normal, .low = 0, .high = 255, .en = "Aura colour, " english}
#define OWN(name, english, follows) \
    {.section = "WeaponReach", .key = name, .kind = Kind::Float, .flags = kInPanel, .value = 0, .low = 0, .high = 3, .step = 0.1, .en = english, \
     .iniHelp = "0 = the same as " follows ", otherwise 1 to 3."}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = StateLine},
    {.section = "Settings", .key = "Warning", .kind = Kind::Panel, .panel = DrawWarning},
    {.section = "Settings", .kind = Kind::Heading},
    {.section = "Settings", .key = "Reach", .kind = Kind::Float, .value = 1.5, .low = 1, .high = 3, .step = 0.1, .en = "Reach", .ja = "届く距離",
     .helpEn = "Melee weapons. x1 is the game's own reach.", .helpJa = "近接武器の届く距離です。1 倍はゲームのままです。", TIMES,
     .iniHelp = "Melee weapons. 1 is the game's own reach."},
    {.section = "Settings", .key = "CriticalDistance", .kind = Kind::Float, .value = 1.5, .low = 1, .high = 3, .step = 0.1,
     .en = "Critical distance", .ja = "クリティカル距離",
     .helpEn = "Bow and bowguns: the farthest distance for full damage. Shots fly farther and the reticle follows, but not the special scope's "
               "display. Dragon ammo gains only up to about x1.6.",
     .helpJa = "弓とボウガンの、威力が落ちない一番遠い距離です。弾や矢の飛ぶ距離も伸び、照準の表示も合わせて変わります。"
               "スペシャルスコープの表示は元のままです。滅龍弾は 1.6 倍くらいまでしか伸びません。", TIMES},
    {.section = "Settings", .key = "SpareHunters", .value = 1, .en = "Spare other hunters", .ja = "仲間に当てない",
     .helpEn = "Your blade passes through other hunters, so the longer reach does not trip them.",
     .helpJa = "刃が仲間をすり抜けます。伸びたぶんで仲間を転ばせません。"},
    {.section = "Aura", .kind = Kind::Heading},
    {.section = "Aura", .key = "Aura", .value = 1, .en = "Show the aura", .ja = "オーラを出す",
     .helpEn = "A glow on the longer part of the weapon. With a bow or bowgun it marks the longer critical distance while you aim. Only you see it.",
     .helpJa = "武器の伸びたぶんが光ります。弓とボウガンでは、狙っている間、伸びたクリティカル距離に印が出ます。見えるのは自分だけです。"},
    {.section = "Aura", .key = "ColorPanel", .kind = Kind::Panel, .panel = DrawColor},
    PRIMARY("AuraRed", 60, "red"),
    PRIMARY("AuraGreen", 170, "green"),
    PRIMARY("AuraBlue", 255, "blue"),
    {.section = "Aura", .key = "AuraWidth", .kind = Kind::Float, .value = 1, .low = 0.3, .high = 3, .step = 0.1, .en = "Aura width",
     .ja = "オーラの太さ", PERCENT, .grey = IfAura},
    {.section = "Aura", .key = "AuraStrength", .kind = Kind::Float, .value = 1, .low = 0.1, .high = 2, .step = 0.05, .en = "Aura strength",
     .ja = "オーラの濃さ", PERCENT, .grey = IfAura},
    {.section = "Aura", .key = "AuraTrail", .value = 1, .en = "Motion trail", .ja = "振ったあとの残像", .grey = IfAura},
    {.section = "Aura", .key = "AuraTrailSeconds", .kind = Kind::Float, .value = 0.15, .low = 0.1, .high = 1, .step = 0.05,
     .en = "Trail stays for", .ja = "残像が残る時間", .helpEn = "How long the swing stays visible behind the weapon.",
     .helpJa = "振った跡が、消えるまでに残る長さです。", .formatEn = "%.2f s", .formatJa = "%.2f 秒", .defaultEn = "0.15 s", .defaultJa = "0.15 秒",
     .iniHelp = "How long the swing stays visible behind the weapon, in seconds.", .grey = IfTrail},
    {.section = "Aura", .key = "WhenPanel", .kind = Kind::Panel, .panel = DrawWhen},
    {.section = "Aura", .key = "AuraWhen", .kind = Kind::Choice, .flags = kInPanel, .value = 0, .en = "When the aura is shown",
     .choicesEn = kWhenEn, .choicesJa = kWhenJa},
    {.section = "WeaponReach", .key = "OwnPanel", .kind = Kind::Panel, .flags = kAdvanced, .panel = DrawOwn},
    OWN("GreatSword", "Great Sword", "Reach"),
    OWN("LongSword", "Long Sword", "Reach"),
    OWN("SwordAndShield", "Sword & Shield", "Reach"),
    OWN("DualBlades", "Dual Blades", "Reach"),
    OWN("Hammer", "Hammer", "Reach"),
    OWN("HuntingHorn", "Hunting Horn", "Reach"),
    OWN("Lance", "Lance", "Reach"),
    OWN("Gunlance", "Gunlance", "Reach"),
    OWN("SwitchAxe", "Switch Axe", "Reach"),
    OWN("ChargeBlade", "Charge Blade", "Reach"),
    OWN("InsectGlaive", "Insect Glaive", "Reach"),
    OWN("LightBowgun", "Light Bowgun", "CriticalDistance"),
    OWN("HeavyBowgun", "Heavy Bowgun", "CriticalDistance"),
    OWN("Bow", "Bow", "CriticalDistance"),
    {.section = "Settings", .kind = Kind::Heading},
    {.section = "Settings", .key = "NearLimit", .kind = Kind::Float, .flags = kAdvanced, .value = 1, .low = 0, .high = 1, .step = 0.05,
     .en = "Closest critical distance", .ja = "一番近いクリティカル距離",
     .helpEn = "Bow and bowguns. Lower values give full damage closer to the monster; 0% is point blank.",
     .helpJa = "弓とボウガンの設定です。下げると、近くでも威力が落ちなくなります。0% なら、目の前でも落ちません。", PERCENT,
     .iniHelp = "Bow and bowguns. 1 is the game's own; lower values give full damage closer to the monster, 0 from point blank."},
    {.section = "Aura", .kind = Kind::Heading},
    {.section = "Aura", .key = "AuraDelay", .kind = Kind::Int, .flags = kAdvanced, .value = 0, .low = 0, .high = 2, .en = "Aura timing",
     .ja = "オーラの遅れ", .helpEn = "Raise it when the aura runs ahead of the weapon in fast swings.",
     .helpJa = "速く振ったときに、オーラが武器より先に動くようなら上げてください。", .formatEn = "%.0f frames later", .formatJa = "%.0f コマ遅く",
     .defaultEn = "0", .defaultJa = "0",
     .iniHelp = "Draws the aura so many frames later. Raise it when the aura runs ahead of the weapon in fast swings.",
     .grey = IfAura},
};
enum { kEnabled, kState, kWarning, kGap1, kReach, kCritical, kSpare, kGap2, kAura, kColorPanel, kRed, kGreen, kBlue, kWidth, kStrength, kTrail,
       kTrailSeconds, kWhenPanel, kWhen, kOwnPanel, kOwn, kGap3 = kOwn + kWeapons, kNear, kGap4, kDelay, kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);

// the rows of WeaponReach, in the game's own order; the numbers are the game's weapon types
struct WeaponName { int type; const char *en, *ja; };
constexpr WeaponName kNames[kWeapons] = {
    {0, "Great Sword", "大剣"}, {3, "Long Sword", "太刀"}, {1, "Sword & Shield", "片手剣"}, {2, "Dual Blades", "双剣"}, {4, "Hammer", "ハンマー"},
    {5, "Hunting Horn", "狩猟笛"}, {6, "Lance", "ランス"}, {7, "Gunlance", "ガンランス"}, {8, "Switch Axe", "スラッシュアックス"},
    {9, "Charge Blade", "チャージアックス"}, {10, "Insect Glaive", "操虫棍"}, {13, "Light Bowgun", "ライトボウガン"},
    {12, "Heavy Bowgun", "ヘビィボウガン"}, {11, "Bow", "弓"}};

int RowOf(int type) {
    for (int i = 0; i < kWeapons; ++i) if (kNames[i].type == type) return i;
    return -1;
}
bool IsRanged(int type) { return type >= kBlades && type < kWeapons; }

// the factor that counts for a weapon: its own one, or the common one
float FactorOf(int type) {
    const float own = gSettings[kOwn + RowOf(type)].F();
    return std::clamp(own > 0 ? own : gSettings[IsRanged(type) ? kCritical : kReach].F(), 1.0f, 3.0f);
}

// ---------- the game's data (offsets from the object) ----------
constexpr u64 kHunterPosition = 0x160, kHunterDemo = 0x561;                  // the byte: a cutscene controls the hunter
constexpr u64 kHunterCamera = 0x7690, kWeaponParam = 0x7810, kSkills = 0x7D20;
constexpr u64 kAimPoint = 0x7D30, kAimDirection = 0x7DB0;                    // where the aim line meets something; its direction
constexpr u64 kReticleFlags = 0x13619;           // bytes: in range, clearly outside of it, (unused), beyond the longest flight
constexpr u64 kCameraTable = 0x138C;             // which table the camera's setting is from: 1 = the weapon's own, while aiming
constexpr u64 kUnitScale = 0x180, kUnitMatrix = 0x1D0, kUnitCollision = 0x6A8;     // the matrix: three axes and the place, as the hit shapes use it
constexpr u64 kWeaponShells = 0x1D90;            // the list of shot data
constexpr u64 kSecondBlade = 0x2350;             // Dual Blades: the other blade
constexpr u64 kViewCamera = 0x58, kViewActive = 0x70, kViewMatrix = 0xF0, kProjection = 0x130;      // sMhCamera, the first viewport
constexpr u64 kPadLockA = 0xE68, kPadLockB = 0xE88;                          // bit 1 of one of them: a menu takes the input
constexpr u64 kExeSize = 0x55D3000;

bool InExe(u64 p) { return p >= Exe() && p < Exe() + kExeSize; }

// the object's method table; 0 when it cannot be read or is not inside the exe
u64 TableOf(u64 object) {
    u64 table;
    return Read(object, table) && InExe(table) ? table : 0;
}

// The class name of an object, read without calling anything: entry 4 of its method table is "lea rax, [description]; ret". null = unknown
const char* TypeName(u64 object) {
    constexpr int kKept = 64;
    static struct { u64 table; char name[64]; } known[kKept];
    static int count;
    const u64 table = TableOf(object);
    if (!table) return nullptr;
    for (int i = 0; i < std::min(count, kKept); ++i) if (known[i].table == table) return known[i].name;
    u64 function, text;
    u8 code[8];
    i32 distance;
    char name[64];
    if (!Read(table + 0x20, function) || !InExe(function) || !Read(function, code) || code[0] != 0x48 || code[1] != 0x8D || code[2] != 0x05 ||
        code[7] != 0xC3) return nullptr;
    std::memcpy(&distance, code + 3, sizeof distance);
    if (!Read(function + 7 + static_cast<u64>(static_cast<std::int64_t>(distance)) + 8, text) || !ReadText(text, name, sizeof name)) return nullptr;
    auto& place = known[count++ % kKept];
    place.table = table;
    std::memcpy(place.name, name, sizeof name);
    return place.name;
}

bool Is(u64 object, const char* type) {
    const char* const name = TypeName(object);
    return name && !std::strcmp(name, type);
}

bool Alive(u64 unit) {
    u8 state;
    return Read(unit + addr::Unit::kState, state) && (state & 0xE);
}

// ---------- small mathematics: single precision, the same steps as in the SharpPluginLoader version ----------
struct V2 { float x, y; };
struct V3 { float x, y, z; };
struct Matrix { float m[4][4]; };                // rows; a point is multiplied from the left
V2 operator+(V2 a, V2 b) { return {a.x + b.x, a.y + b.y}; }
V2 operator-(V2 a, V2 b) { return {a.x - b.x, a.y - b.y}; }
V2 operator*(V2 a, float f) { return {a.x * f, a.y * f}; }
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float f) { return {a.x * f, a.y * f, a.z * f}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(V2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
float Length(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Lerp(V3 a, V3 b, float t) { return a * (1.0f - t) + b * t; }
bool Finite(V3 v) { return std::isfinite(v.x + v.y + v.z); }
bool Finite(const Matrix& m) {
    for (const auto& row : m.m) if (!std::isfinite(row[0] + row[1] + row[2] + row[3])) return false;
    return true;
}
float Coordinate(V3 v, const Matrix& m, int column) { return v.x * m.m[0][column] + v.y * m.m[1][column] + v.z * m.m[2][column] + m.m[3][column]; }
V3 Transform(V3 v, const Matrix& m) { return {Coordinate(v, m, 0), Coordinate(v, m, 1), Coordinate(v, m, 2)}; }
V3 Turn(V3 v, const Matrix& m) {                 // a direction: without the place
    const auto at = [&](int c) { return v.x * m.m[0][c] + v.y * m.m[1][c] + v.z * m.m[2][c]; };
    return {at(0), at(1), at(2)};
}

// ---------- notes that are written once ----------
bool FirstTime(const char* text) {               // game thread; when the list is full nothing new is told any more
    static u64 told[128];
    static int count;
    u64 hash = 14695981039346656037ull;
    for (; *text; ++text) hash = (hash ^ static_cast<u8>(*text)) * 1099511628211ull;
    for (int i = 0; i < count; ++i) if (told[i] == hash) return false;
    if (count == std::size(told)) return false;
    told[count++] = hash;
    return true;
}

// ---------- melee: which hitboxes belong to the blade, and how they get longer ----------
struct Shape {                                   // one shape as it is in the game's memory
    u8 kind = 0, option = 0, used = 0;           // kind: 0 sphere, 1 capsule, 2 box
    i16 joint0 = 0, joint1 = 0;
    float radius = 0, x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
};
constexpr u8 kSphere = 0, kCapsule = 1;
constexpr int kMostNodes = 8, kMostShapes = 64;  // the game's own files have at most 6 shapes in a hitbox

// the hitboxes (numbers of the nodes) of the blade itself
struct NodeList { int count; int node[kMostNodes]; };
constexpr NodeList kNodes[kBlades] = {
    {5, {0, 1, 2, 3, 4}},                        // Great Sword
    {4, {0, 3, 4, 5}},                           // Sword & Shield: not the unnamed ones and not the body in the rush
    {4, {0, 1, 2, 3}},                           // Dual Blades
    {8, {0, 1, 4, 5, 6, 8, 9, 12}},              // Long Sword: not the thin ones that only touch other hunters, nor left-overs
    {4, {0, 1, 2, 3}},                           // Hammer
    {4, {0, 1, 3, 4}},                           // Hunting Horn: not the poke with the handle
    {1, {0}},                                    // Lance
    {2, {0, 1}},                                 // Gunlance
    {6, {0, 1, 2, 3, 4, 5}},                     // Switch Axe
    {6, {0, 1, 2, 3, 4, 5}},                     // Charge Blade
    {5, {0, 2, 3, 4, 5}},                        // Insect Glaive: not the marking hit with the rear end
};
// where the blade starts and ends in the normal attacks, along the weapon's Z axis
constexpr float kBladeStart[kBlades] = {0, 0, 21, 3, 90, 10, 50, 25, 25, 23, 50};
constexpr float kBladeTip[kBlades] = {200, 110, 110, 240, 150, 213, 330, 220, 200, 190, 200};
constexpr int kChargeBlade = 9;
constexpr float kAxeTip = 260;                   // Charge Blade in the axe form
bool IsAxe(int node) { return node == 1 || node == 2 || node == 3 || node == 5; }      // Charge Blade: which form a hitbox belongs to
float TipOf(int type, bool axe) { return type == kChargeBlade && axe ? kAxeTip : kBladeTip[type]; }

constexpr float kTipSphere = 40;                 // a sphere belongs to the tip when it is this close to the end of the capsule
constexpr float kOverlap = 0.75f;                // two spheres without a capsule may move apart until this share of the sum of their radii
constexpr float kMostSideways = 6;               // the blade shapes lie on the Z axis; anything farther beside it is no blade

struct Longer {                                  // what is written for one hitbox
    float z0[kMostShapes], z1[kMostShapes];
    float added;                                 // how far the tip moved out
    float tip;                                   // the new end of the farthest shape that is in use
};

// The shapes of one hitbox with the tip moved out by "far". false = this hitbox is not one of a blade and stays as it is.
bool Lengthen(const Shape* s, int count, float far, Longer& r) {
    if (count <= 0) return false;
    int capsules = 0, last = -1, next = -1;      // last = the farthest sphere, next = the one before it
    float end = std::numeric_limits<float>::lowest();                        // of the farthest capsule
    for (int i = 0; i < count; ++i) {
        const Shape& g = s[i];
        if (!g.used) continue;
        if (g.kind > kCapsule || (g.option & 6)) return false;
        if (std::fabs(g.x0) > kMostSideways || std::fabs(g.y0) > kMostSideways) return false;
        if (g.kind == kCapsule) {
            if (std::fabs(g.x1) > kMostSideways || std::fabs(g.y1) > kMostSideways) return false;
            ++capsules;
            end = std::max(end, std::max(g.z0, g.z1));
        } else if (last < 0 || g.z0 > s[last].z0) {
            next = last;
            last = i;
        } else if (next < 0 || g.z0 > s[next].z0) next = i;
    }
    if (!capsules && last < 0) return false;

    r.added = 0;
    r.tip = std::numeric_limits<float>::lowest();
    for (int i = 0; i < count; ++i) {
        r.z0[i] = s[i].z0;
        r.z1[i] = s[i].z1;
    }
    if (capsules) {
        r.added = far;
        for (int i = 0; i < count; ++i) {
            if (!s[i].used) continue;
            if (s[i].kind == kCapsule) (s[i].z0 > s[i].z1 ? r.z0[i] : r.z1[i]) += far;
            else if (i == last && end - s[i].z0 <= kTipSphere) r.z0[i] += far;
        }
    } else if (next >= 0) {
        // Spheres only (two hits of the Charge Blade's axe): a single one cannot reach farther without leaving the monster right in front of the
        // hunter, so it stays; of two, the outer one moves as long as they still overlap.
        const float room = (s[last].radius + s[next].radius) * kOverlap - (s[last].z0 - s[next].z0);
        r.added = std::clamp(far, 0.0f, std::max(0.0f, room));
        r.z0[last] += r.added;
    }
    for (int i = 0; i < count; ++i) if (s[i].used) r.tip = std::max(r.tip, s[i].kind == kCapsule ? std::max(r.z0[i], r.z1[i]) : r.z0[i]);
    return true;
}

// The mask of a hitbox: 1 = monsters, 2 = other hunters, 0x200 = the sweep of round shapes. The game itself uses 0x201 for blade hits that pass
// through other hunters. Anything else stays: without 0x200 the game would also drop the sweep.
constexpr u32 kMonsters = 0x201, kMonstersAndHunters = 0x203;
u32 MaskFor(u32 loaded, bool spare) { return spare && loaded == kMonstersAndHunters ? kMonsters : loaded; }

// ---------- melee: the hitboxes in the game's memory ----------
// weapon +0x6A8 collision component -> +0xD0 rObjCollision (path at +0x0C) -> +0xB0 rCollNode, the list of nodes
//   node: +0x08 rCollGeom, the list of its shapes; +0x50 hit mask
//   shape: +0x08 kind, +0x09 option, +0x10 and +0x12 joints, +0x18 radius, +0x30 and +0x40 its two ends (x, y, z), +0x60 used
constexpr u64 kFiles = 0xD0, kFilePath = 0x0C, kFileNodes = 0xB0, kNodeCount = 0xB8, kNodeData = 0xC8, kNodeShapes = 0x08, kNodeMask = 0x50;
constexpr u64 kShapeCount = 0xB0, kShapeData = 0xC0, kZ0 = 0x38, kZ1 = 0x48;
constexpr double kScanSeconds = 0.5, kSettleSeconds = 0.3;

struct Ends { u32 z0, z1; };                     // the bits of the two z numbers
bool operator==(Ends a, Ends b) { return a.z0 == b.z0 && a.z1 == b.z1; }
u32 Bits(float f) {
    u32 b;
    std::memcpy(&b, &f, sizeof b);
    return b;
}
Ends EndsOf(const Shape& s) { return {Bits(s.z0), Bits(s.z1)}; }

// One changed number: the ends of a shape, or the mask of a node (then only z0 counts).
struct Change {
    u64 object, table;                           // table: its method table
    u64 owner, ownerTable;                       // the list the object is in
    u64 countAt, dataAt;                         // where that list keeps its count and its data
    int slot;                                    // the object's place in it
    Ends loaded, written;
    bool isMask;
    u32 seen;                                    // number of the last look at the hitboxes that found it
};
constexpr int kMostChanges = 1024;
Change gChanges[kMostChanges];
int gChangeCount;

// The numbers as the game loaded them, taken the first time a hitbox is seen, and the pairs this mod has written there since. A shape is only
// ever written when it holds one of these, so a changed one is never lengthened again, and another mod's numbers are left alone. Of the
// written pairs the last ones are kept: a shape can only still hold one of the latest.
constexpr int kKeptPairs = 16;
struct Known {
    bool there;
    Shape loaded;
    Ends written[kKeptPairs];
    int count;
    bool Has(Ends e) const { return std::find(written, written + std::min(count, kKeptPairs), e) != written + std::min(count, kKeptPairs); }
    void Add(Ends e) { if (!Has(e)) written[count++ % kKeptPairs] = e; }
};
Known gKnown[kBlades][kMostNodes][kMostShapes];
struct { bool there; u32 mask; } gKnownMask[kBlades][kMostNodes];

struct HitNode { u64 object; int index; float added, tip; };                 // the hitboxes in use, for the aura
struct {
    int type = -1;                               // the weapon whose shapes are changed now, -1 = none
    float factor = 1;                            // for that weapon
    char problem[200] = "";                      // why nothing is changed although it should be
    int written = 0, restored = 0, again = 0;    // numbers, since the start
    HitNode nodes[kMostNodes];
    int nodeCount = 0;
    double nextScan = 0, wantSince = 0;
    u64 weapon = 0;
    float want = -1;
    bool spare = false;
    u32 scan = 0;
    char lastLine[200] = "";
    bool tellStay = false;
} gMelee;

Change* ChangeOf(u64 object) {
    for (int i = 0; i < gChangeCount; ++i) if (gChanges[i].object == object) return &gChanges[i];
    return nullptr;
}
void Forget(u64 object) { if (Change* const c = ChangeOf(object)) *c = gChanges[--gChangeCount]; }
void Remember(const Change& c) {                 // there is room: Scan() looks before
    if (Change* const old = ChangeOf(c.object)) *old = c;
    else if (gChangeCount < kMostChanges) gChanges[gChangeCount++] = c;
}

const HitNode* HitNodeOf(u64 object) {
    for (int i = 0; i < gMelee.nodeCount; ++i) if (gMelee.nodes[i].object == object) return &gMelee.nodes[i];
    return nullptr;
}

bool ReadShape(u64 at, Shape& s) {
    u8 b[0x61];
    if (!Read(at, b)) return false;
    const auto take = [&](auto& to, int from) { std::memcpy(&to, b + from, sizeof to); };
    take(s.kind, 0x08), take(s.option, 0x09), take(s.joint0, 0x10), take(s.joint1, 0x12), take(s.radius, 0x18), take(s.used, 0x60);
    take(s.x0, 0x30), take(s.y0, 0x34), take(s.z0, 0x38), take(s.x1, 0x40), take(s.y1, 0x44), take(s.z1, 0x48);
    for (float f : {s.radius, s.x0, s.y0, s.z0, s.x1, s.y1, s.z1}) if (!(std::fabs(f) < 100000.0f)) return false;
    return s.radius >= 0;
}

bool SameButZ(const Shape& a, const Shape& b) {
    return a.kind == b.kind && a.option == b.option && a.used == b.used && a.joint0 == b.joint0 && a.joint1 == b.joint1 && a.radius == b.radius &&
           a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

bool HoldsEnds(u64 shape, Ends e) {
    u32 a, b;
    return Read(shape + kZ0, a) && a == e.z0 && Read(shape + kZ1, b) && b == e.z1;
}

bool WriteEnds(u64 shape, Ends from, Ends to) {
    const bool first = from.z0 == to.z0 || Write(shape + kZ0, to.z0), second = from.z1 == to.z1 || Write(shape + kZ1, to.z1);
    if (first && second && HoldsEnds(shape, to)) return true;
    Write(shape + kZ0, from.z0);                 // half of it may have been written
    Write(shape + kZ1, from.z1);
    return false;
}

struct ShapeText {
    char s[80];
    explicit ShapeText(const Shape& g) {
        if (g.kind == kCapsule) std::snprintf(s, sizeof s, "capsule r %g z %g / %g", g.radius, g.z0, g.z1);
        else if (g.kind == kSphere) std::snprintf(s, sizeof s, "sphere r %g z %g", g.radius, g.z0);
        else std::snprintf(s, sizeof s, "shape %d", g.kind);
    }
};

// The object is still at the same place of the same list and still holds exactly what was written. After a weapon change the data may be gone
// and the memory in use for something else; then nothing is written.
bool StillThere(const Change& c) {
    i32 count;
    if (!c.ownerTable || TableOf(c.owner) != c.ownerTable || !c.table || TableOf(c.object) != c.table) return false;
    if (!Read(c.owner + c.countAt, count) || c.slot >= count) return false;
    const u64 data = Ptr(c.owner + c.dataAt);
    if (!data || Ptr(data + static_cast<u64>(c.slot) * 8) != c.object) return false;
    u32 mask;
    return c.isMask ? Read(c.object + kNodeMask, mask) && mask == c.written.z0 : HoldsEnds(c.object, c.written);
}

// Everything goes back to the numbers that the game loaded.
void RestoreMelee(const char* why) {
    int good = 0, gone = 0;
    for (int i = 0; i < gChangeCount; ++i) {
        const Change& c = gChanges[i];
        ++(StillThere(c) && (c.isMask ? Write(c.object + kNodeMask, c.loaded.z0) : WriteEnds(c.object, c.written, c.loaded)) ? good : gone);
    }
    gChangeCount = 0;
    gMelee.nodeCount = 0;
    gMelee.restored += good;
    if (good + gone) Detail("melee: written back (%s): %d numbers; %d were gone with the weapon's data", why, good, gone);
    gMelee.type = -1;
    gMelee.factor = 1;
    gMelee.weapon = 0;
    gMelee.lastLine[0] = 0;
    gMelee.tellStay = false;
}

void Problem(const char* text) {
    if (*text && std::strcmp(gMelee.problem, text) != 0) Detail("melee: nothing is changed: %s", text);
    std::snprintf(gMelee.problem, sizeof gMelee.problem, "%s", text);
}
void NoHitboxes(const char* why) {
    gMelee.nodeCount = 0;
    Problem(why);
}

void LeftAlone(int type, int node, const char* why) {    // told once per hitbox and reason
    char line[300];
    std::snprintf(line, sizeof line, "melee: weapon %d, hitbox %d is left as it is: %s", type, node, why);
    if (gDetail.load(std::memory_order_relaxed) && FirstTime(line)) Detail("%s", line);
}

bool IsHitboxFile(const char* path, int type) {
    char expected[48];
    std::snprintf(expected, sizeof expected, "hm\\wp\\wp%02d\\collision\\wp%02d", type, type);
    return !_stricmp(path, expected);
}

struct Counts { int shapes = 0, masks = 0, odd = 0, wrote = 0, strange = 0; };

// One hitbox of the blade: compares it, writes what is to be changed, and remembers it. place = its place in kNodes.
void LengthenNode(u64 list, u64 listTable, u64 data, int type, int place, Counts& n) {
    const int index = kNodes[type].node[place];
    const auto leave = [&](const char* why) {
        ++n.strange;
        LeftAlone(type, index, why);
    };
    const u64 node = Ptr(data + static_cast<u64>(index) * 8);
    const char* const name = node ? TypeName(node) : nullptr;
    u32 mask;
    i32 count;
    const u64 shapes = node ? Ptr(node + kNodeShapes) : 0;
    // A weapon's nodes are of the class cCollNodePl, which is a cCollNode with nothing added.
    if (!name || (std::strcmp(name, "cCollNodePl") != 0 && std::strcmp(name, "cCollNode") != 0) || !Read(node + kNodeMask, mask) || !shapes ||
        !Is(shapes, "rCollGeom") || !Read(shapes + kShapeCount, count) || count <= 0 || count > kMostShapes) return leave("another form");
    const u64 places = Ptr(shapes + kShapeData);
    if (!places) return leave("another form");

    // the shapes as they are now and as loaded
    u64 at[kMostShapes];
    Shape now[kMostShapes], loaded[kMostShapes];
    for (int i = 0; i < count; ++i) {
        at[i] = Ptr(places + static_cast<u64>(i) * 8);
        if (!at[i] || !Is(at[i], "cCollGeom") || !ReadShape(at[i], now[i])) return leave("a shape could not be read");
    }
    bool fits = true;
    for (int i = 0; i < count; ++i) {
        Known& k = gKnown[type][place][i];
        if (!k.there) {
            k.loaded = now[i];
            k.there = true;
        }
        loaded[i] = k.loaded;
        fits = fits && SameButZ(now[i], k.loaded) && (EndsOf(now[i]) == EndsOf(k.loaded) || k.Has(EndsOf(now[i])));
    }
    auto& known = gKnownMask[type][place];
    if (!known.there) known = {true, mask};
    const u32 loadedMask = known.mask;
    if ((loadedMask & kMonsters) != kMonsters) return leave("its hit mask is not the one of a blade");
    static Longer plan;
    if (!Lengthen(loaded, count, (gMelee.factor - 1.0f) * TipOf(type, IsAxe(index)), plan)) return leave("it has not the form of a blade");
    if (gChangeCount + count + 1 > kMostChanges) return leave("too many numbers");
    if (!fits) {                                 // numbers that this mod did not write and the game did not load: another mod is at work here
        ++n.odd;
        char line[120];
        std::snprintf(line, sizeof line, "melee: weapon %d, hitbox %d has other numbers than the loaded ones and is left as it is", type, index);
        if (gDetail.load(std::memory_order_relaxed) && FirstTime(line)) Detail("%s", line);
        return;
    }

    for (int i = 0; i < count; ++i) {
        const Ends to = {Bits(plan.z0[i]), Bits(plan.z1[i])}, from = EndsOf(loaded[i]), is = EndsOf(now[i]);
        Change* const old = ChangeOf(at[i]);
        if (old) old->seen = gMelee.scan;
        const bool same = to == from;
        n.shapes += !same;
        if (is == to && (same || old)) {
            if (same) Forget(at[i]);
            continue;
        }
        if (old && to == old->written) ++gMelee.again;       // something put the loaded number back
        gKnown[type][place][i].Add(to);
        if (!WriteEnds(at[i], is, to)) {
            ++n.strange;
            Detail("melee: weapon %d, hitbox %d, shape %d could not be written", type, index, i);
            continue;
        }
        ++n.wrote;
        if (same) {
            Forget(at[i]);
            ++gMelee.restored;
        } else Remember({at[i], TableOf(at[i]), shapes, TableOf(shapes), kShapeCount, kShapeData, i, from, to, false, gMelee.scan});
        Detail("melee: weapon %d, hitbox %d, shape %d: %s -> z %g / %g", type, index, i, ShapeText(loaded[i]).s, plan.z0[i], plan.z1[i]);
    }

    const u32 wanted = MaskFor(loadedMask, gMelee.spare);
    n.masks += wanted != loadedMask;
    Change* const old = ChangeOf(node);
    if (old) old->seen = gMelee.scan;
    if (mask != wanted && (mask == loadedMask || (old && mask == old->written.z0))) {
        if (Write(node + kNodeMask, wanted) && Read(node + kNodeMask, mask) && mask == wanted) {
            ++n.wrote;
            Detail("melee: weapon %d, hitbox %d: hit mask is 0x%X now", type, index, wanted);
        } else ++n.strange;
    }
    if (wanted == loadedMask) Forget(node);
    else if (Read(node + kNodeMask, mask) && mask == wanted)
        Remember({node, TableOf(node), list, listTable, kNodeCount, kNodeData, index, {loadedMask, 0}, {wanted, 0}, true, gMelee.scan});
    gMelee.nodes[gMelee.nodeCount++] = {node, index, plan.added, plan.tip};
}

void ScanHitboxes(u64 weapon, int type) {
    const u64 component = Ptr(weapon + kUnitCollision), file = component ? Ptr(component + kFiles) : 0;
    if (!file) return NoHitboxes("the hitbox file is not loaded yet");
    char path[97];
    const bool readable = ReadText(file + kFilePath, path, sizeof path);
    if (!Is(file, "rObjCollision") || !readable || !IsHitboxFile(path, type)) {
        char text[200];
        std::snprintf(text, sizeof text, "the weapon's hitbox file is not the expected one (%s)", readable ? path : "unreadable");
        return NoHitboxes(text);
    }
    const u64 list = Ptr(file + kFileNodes), data = list ? Ptr(list + kNodeData) : 0;
    u32 count;
    if (!data || !Is(list, "rCollNode") || !Read(list + kNodeCount, count) || !count || count > 256)
        return NoHitboxes("the hitbox file has another form than expected");

    Counts n;
    ++gMelee.scan;
    gMelee.nodeCount = 0;
    const u64 listTable = TableOf(list);
    for (int i = 0; i < kNodes[type].count; ++i)
        if (static_cast<u32>(kNodes[type].node[i]) < count) LengthenNode(list, listTable, data, type, i, n);
    // what is no longer in the file (it was loaded again): nothing to write back
    for (int i = gChangeCount - 1; i >= 0; --i)
        if (gChanges[i].seen != gMelee.scan && !StillThere(gChanges[i])) gChanges[i] = gChanges[--gChangeCount];

    gMelee.written += n.wrote;
    Problem(gMelee.nodeCount ? "" : n.odd ? "the hitboxes have other numbers than the game's own; another mod changes them"
                                          : "none of the weapon's hitboxes has the expected form");
    char line[200];
    std::snprintf(line, sizeof line, "melee: weapon %d, x%g: %d hitboxes, %d shapes longer, %d masks for monsters only, "
                  "other numbers %d, not as expected %d", type, gMelee.factor, gMelee.nodeCount, n.shapes, n.masks, n.odd, n.strange);
    if (n.wrote || std::strcmp(line, gMelee.lastLine) != 0) Detail("%s", line);
    std::snprintf(gMelee.lastLine, sizeof gMelee.lastLine, "%s", line);
    if (gMelee.tellStay && !n.wrote) Detail("melee: %.1f s later all %d changed numbers are still there", kScanSeconds, gChangeCount);
    gMelee.tellStay = n.wrote != 0;
}

// Every frame. type -1 = change nothing (switched off, no melee weapon ...).
void StepMelee(double now, u64 weapon, int type, float factor, bool spare, const char* why) {
    if (type < 0 || !weapon) {
        if (gMelee.type >= 0 || gChangeCount) RestoreMelee(why);
        gMelee.want = -1;
        gMelee.problem[0] = 0;
        return;
    }
    if (type != gMelee.type || weapon != gMelee.weapon) {
        if (gMelee.type >= 0 && type != gMelee.type) RestoreMelee("another weapon");
        gMelee.weapon = weapon;
        gMelee.nextScan = now;
        gMelee.want = factor;
        gMelee.wantSince = -1e9;                 // nothing to wait for
    }
    if (factor != gMelee.want) {
        gMelee.want = factor;
        gMelee.wantSince = now;
    }
    const bool settled = now - gMelee.wantSince >= kSettleSeconds;           // a slider that is being dragged: wait until it rests
    if (settled && (factor != gMelee.factor || spare != gMelee.spare)) gMelee.nextScan = now;
    if (now < gMelee.nextScan) return;
    gMelee.nextScan = now + kScanSeconds;
    if (settled) gMelee.factor = factor;
    gMelee.spare = spare;
    gMelee.type = type;
    ScanHitboxes(weapon, type);
}

// ---------- bow and bowguns: the places in the game's code ----------
// Shots, gunlance shells, phials and slinger ammo all start through the same function. Only a shot that belongs to the own hunter and comes
// from the shot list of the bow or bowgun in his hands is changed.
struct Place { u64 rva; int cut; const char *what, *bytes; };                // cut: whole instructions that the hook moves; "?" = any byte
constexpr Place kShotStart = {
    0x20F1150, 9, "the function that starts a shot",                         // up to where it has worked out the longest flight
    "40 57 48 81 EC 40 01 00 00 48 8B F9 0F 29 B4 24 30 01 00 00 48 83 C1 70 48 8D 15 ? ? ? ? 45 33 C0 E8 ? ? ? ? "
    "F3 0F 10 87 90 32 00 00 0F 57 F6 0F 2F B7 94 32 00 00 48 89 87 68 31 00 00 F3 0F 58 87 00 32 00 00 F3 0F 59 87 FC 31 00 00 "
    "F3 0F 11 87 0C 32 00 00"};
constexpr Place kInRange = {
    0x19A33B0, 9, "the reticle's distance test",                             // up to the use of its arguments on the stack
    "40 53 48 83 EC 70 49 8B 00 41 8B D1 0F 29 74 24 60 49 8B C8 0F 29 7C 24 50 44 0F 29 44 24 40 44 0F 28 C0 44 0F 29 4C 24 30 "
    "44 0F 28 C9 44 0F 29 5C 24 20 FF 90 88 00 00 00 48 8D 15 ? ? ? ? 48 8B 40 08 48 8D 98 F8 03 00 00 48 8B CB E8 ? ? ? ? "
    "0F 28 F8 45 0F 57 DB F3 0F 59 BC 24 A8 00 00 00 F3 0F 58 BC 24 B8 00 00 00 F3 0F 59 BC 24 B0 00 00 00"};
constexpr Place kBowFlight = {0x21440A0, 10, "the bow's longest flight",
                              "48 89 5C 24 08 57 48 83 EC 20 33 FF 48 8B D9 8B 89 0C 24 00 00 8B D7 85 C9 74 22 83 F9 01 75 31"};
constexpr Place kGunFlight = {0x214D950, 7, "the bowguns' longest flight",
                              "40 53 57 48 83 EC 38 8B B9 D0 27 00 00 48 8B D9 81 FF FF 00 00 00 75 1D 8B B9 C8 27 00 00"};

// true when the game's code there is the expected one. start = its first 16 bytes, for the hook
bool AsExpected(const Place& p, u8 (&start)[16]) {
    u8 now[160];
    int n = 0;
    const auto digit = [](char c) { return static_cast<unsigned>(c <= '9' ? c - '0' : c - 'A' + 10); };
    for (const char* s = p.bytes; *s; s += *s == ' ') {
        if (*s != '?' && (!Read(Exe() + p.rva + static_cast<u64>(n), now[n]) || now[n] != (digit(s[0]) << 4 | digit(s[1])))) return false;
        ++n;
        s += *s == '?' ? 1 : 2;
    }
    std::memcpy(start, now, sizeof start);
    return true;
}

// ---------- bow and bowguns: what the hooks need, published by tick() ----------
constexpr double kStoppedSeconds = 1.5;          // without tick() for this long nothing is changed
struct Aim {
    u64 player, weapon;
    u64 list;                                    // of the shots; 0 = change nothing
    bool bow;
    float far, near;
};
SRWLOCK gAimLock = SRWLOCK_INIT;                 // for gAim and gAmmo
Aim gAim;
std::atomic<bool> gAimSet{false};
std::atomic<double> gBeat{-100.0};
std::atomic<u32> gShots{0};                      // changed ones
const char* gShotsOff = "not started";           // why the shots or the reticle are not changed; null = they work. Game thread
const char* gReticleOff = "not started";

bool CurrentAim(Aim& a) {                        // any thread
    if (!gAimSet.load(std::memory_order_acquire) || Seconds() - gBeat.load(std::memory_order_relaxed) > kStoppedSeconds) return false;
    AcquireSRWLockShared(&gAimLock);
    a = gAim;
    ReleaseSRWLockShared(&gAimLock);
    return a.list != 0;
}

struct Ammo { u64 data; float near, far, max; };
Ammo gAmmo;                                      // the one read last

// a named number in the data of an ammo; 0 when it is not there, like the game's own
float AmmoValue(u64 data, const char* name) {
    constexpr u64 kCount = 0x408, kEntries = 0x418, kName = 0x10, kValue = 0x40;
    u32 count;
    const u64 list = Ptr(data + kEntries);
    if (!list || !Read(data + kCount, count) || count > 1024) return 0;
    for (u32 i = 0; i < count; ++i) {
        const u64 entry = Ptr(list + i * 8ull), text = entry ? Ptr(entry + kName) : 0;
        char is[65];
        float value;
        if (!text || !ReadText(text + 8, is, sizeof is) || std::strcmp(is, name) != 0) continue;
        return Read(entry + kValue, value) && std::isfinite(value) ? value : 0;
    }
    return 0;
}

// The numbers of the ammo that the next shot uses. false = no ammo. Reads only; any thread
bool AmmoInUse(const Aim& a, Ammo& m, u32& number) {
    // the bow. Kind: 0 = arrows, 1 = the slinger's ammo; the tables in the exe give the number of the shot in the list
    constexpr u64 kShotKind = 0x240C, kShotLevel = 0x23B4, kSlingerAmmo = 0x8208, kArrowTable = 0x34D6260, kSlingerTable = 0x34D62C0;
    constexpr u32 kArrows = 24, kSlingers = 31;
    constexpr u64 kLoadedNow = 0x27D0, kLoadedNext = 0x27C8;                 // the bowguns
    constexpr u32 kNoAmmo = 0xFF;
    number = 0;
    if (a.bow) {
        i32 kind;
        u32 which;
        if (!Read(a.weapon + kShotKind, kind)) return false;
        if (kind == 0 || kind == 1) {
            if (!Read(kind ? a.player + kSlingerAmmo : a.weapon + kShotLevel, which) || which >= (kind ? kSlingers : kArrows) ||
                !Read(Exe() + (kind ? kSlingerTable : kArrowTable) + which * 4ull, number)) return false;
        }
    } else {
        if (!Read(a.weapon + kLoadedNow, number) || (number == kNoAmmo && !Read(a.weapon + kLoadedNext, number)) || number == kNoAmmo) return false;
    }
    // the list is an array of 16-byte entries, the ammo's data is the second half
    u32 count;
    const u64 entries = Ptr(a.list + 0xA8), data = entries && Read(a.list + 0xB0, count) && number < count ? Ptr(entries + number * 16ull + 8) : 0;
    if (!data) return false;
    AcquireSRWLockShared(&gAimLock);
    m = gAmmo;
    ReleaseSRWLockShared(&gAimLock);
    if (m.data == data) return true;
    m = {data, AmmoValue(data, "CriticalBeginRange"), AmmoValue(data, "CriticalEndRange"), AmmoValue(data, "MaxRange")};
    AcquireSRWLockExclusive(&gAimLock);
    gAmmo = m;
    ReleaseSRWLockExclusive(&gAimLock);
    return true;
}

// ---------- bow and bowguns: the hooks (any thread of the game) ----------
constexpr u64 kShotOwner = 0xB40, kShotSpeed = 0xBD0, kShotFlown = 0xE24, kShotFlownAtHit = 0xE28, kShotList = 0x3160;
constexpr u64 kAddMax = 0x3200, kAddNear = 0x3204, kAddFar = 0x3208, kShotNear = 0x3284, kShotFar = 0x3288, kShotMax = 0x3290, kShotDrop = 0x3294;

using ShotStartFn = void (*)(u64 shot);
// squared distance, margin, shot list, number of the ammo; then: added to the longest flight, factor for everything, factor of the near end, added
// to the near end, added to the far end, share cut off the near end, share the far end moves towards the longest flight
using InRangeFn = u8 (*)(float distance2, float margin, u64 list, u32 ammo, float addMax, float factor, float nearFactor, float addNear, float addFar,
                         float nearCut, float farStretch);
using FlightFn = float (*)(u64 weapon);
ShotStartFn gShotStart;
InRangeFn gInRange;
FlightFn gBowFlight, gGunFlight;

float& ShotNumber(u64 shot, u64 at) { return *reinterpret_cast<float*>(shot + at); }
bool Used(u64 shot, u64 at) { return ShotNumber(shot, at) >= 0 && ShotNumber(shot, at) < 1e7f; }         // below 0 means "not used"
void Multiply(u64 shot, u64 at, float by) { if (const float v = ShotNumber(shot, at) * by; std::isfinite(v)) ShotNumber(shot, at) = v; }

// The numbers of a shot, right before the game puts them together: longest flight = (max + addMax) x m, near end = (near + addNear) x m x (1 - cut),
// far end = (far + addFar) x m, then a share of the way to the longest flight. The three added numbers come from the bowgun's parts and may be
// below 0, so they always follow their number. A shot without a far end has no critical distance (the bow's arc shot, a thrown wyvernblast) and
// flies as in the game.
void StretchShot(u64 shot, float far, float near) {
    if (far != 1 && Used(shot, kShotFar) && ShotNumber(shot, kShotFar) > 0) {
        if (Used(shot, kShotMax)) {
            Multiply(shot, kShotMax, far);
            Multiply(shot, kAddMax, far);
        }
        Multiply(shot, kShotFar, far);
        Multiply(shot, kAddFar, far);
        if (Used(shot, kShotDrop)) Multiply(shot, kShotDrop, far);
    }
    // things that do not fly (a blast, a stuck bomb) have a near end that is there on purpose
    if (near != 1 && Used(shot, kShotNear) && ShotNumber(shot, kShotSpeed) > 0) {
        Multiply(shot, kShotNear, near);
        Multiply(shot, kAddNear, near);
    }
}

// notes about shots for the log: at most a few per second, because pellets and rapid fire would fill it
struct ShotNote { u64 shot, table; double at; float near, far, max, drop, speed, flown; int hits; };
constexpr int kNewNotes = 8, kFollowed = 8;
SRWLOCK gNoteLock = SRWLOCK_INIT;
ShotNote gNewNotes[kNewNotes];
int gNewNoteCount;
double gNextNote;
std::atomic<bool> gNoteShots{false};

void NoteShot(const ShotNote& n) {
    AcquireSRWLockExclusive(&gNoteLock);
    if (n.at >= gNextNote && gNewNoteCount < kNewNotes) {
        gNextNote = n.at + 0.7;
        gNewNotes[gNewNoteCount++] = n;
    }
    ReleaseSRWLockExclusive(&gNoteLock);
}

void OnShotStart(u64 shot) {
    Aim a;
    // the game's function reads these numbers of the shot itself, so they can be read directly
    if (CurrentAim(a) && shot && *reinterpret_cast<u64*>(shot + kShotOwner) == a.player && *reinterpret_cast<u64*>(shot + kShotList) == a.list) {
        const auto was = [&](u64 at) { return ShotNumber(shot, at); };
        const ShotNote note = {shot, *reinterpret_cast<u64*>(shot), Seconds(), was(kShotNear), was(kShotFar), was(kShotMax), was(kShotDrop),
                               was(kShotSpeed), 0, 0};
        StretchShot(shot, a.far, a.near);
        gShots.fetch_add(1, std::memory_order_relaxed);
        if (gNoteShots.load(std::memory_order_relaxed)) NoteShot(note);
    }
    gShotStart(shot);
}

// The game's test: near = ((near x factor + addNear) x nearFactor) x (1 - cut), far = (far + addFar) x factor, then a share of the way to
// (max + addMax) x factor. Multiplying three arguments stretches exactly those distances.
u8 OnInRange(float distance2, float margin, u64 list, u32 ammo, float addMax, float factor, float nearFactor, float addNear, float addFar,
             float nearCut, float farStretch) {
    Aim a;
    if (CurrentAim(a) && list == a.list) {
        factor *= a.far;
        nearFactor *= a.near / a.far;
        addNear *= a.far;
    }
    return gInRange(distance2, margin, list, ammo, addMax, factor, nearFactor, addNear, addFar, nearCut, farStretch);
}

// The game asks this first and does not test the distance at all when the aimed point is farther away than the answer (-1 = no ammo). The answer
// grows only for ammo that really flies farther.
float LongestFlight(float game, u64 weapon) {
    Aim a;
    Ammo m;
    u32 number;
    return CurrentAim(a) && weapon == a.weapon && game > 0 && AmmoInUse(a, m, number) && m.far > 0 ? game * a.far : game;
}
float OnBowFlight(u64 weapon) { return LongestFlight(gBowFlight(weapon), weapon); }
float OnGunFlight(u64 weapon) { return LongestFlight(gGunFlight(weapon), weapon); }

template <class F> HookRequest HookOf(const Place& p, F* detour, F** original, const char* name) {
    return {{Exe() + p.rva, {}, p.cut}, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original), name, HookState::Busy};
}

// The shots come first: the reticle must not promise more than they do. A function that another mod has hooked is left alone, as in the
// SharpPluginLoader version: two mods that multiply the same numbers would add up.
void InstallShotHooks() {
    HookRequest hooks[] = {
        HookOf(kShotStart, &OnShotStart, &gShotStart, "start of a shot"), HookOf(kInRange, &OnInRange, &gInRange, "reticle"),
        HookOf(kBowFlight, &OnBowFlight, &gBowFlight, "flight of arrows"), HookOf(kGunFlight, &OnGunFlight, &gGunFlight, "flight of bullets")};
    constexpr const Place* kPlaces[] = {&kShotStart, &kInRange, &kBowFlight, &kGunFlight};
    static_assert(std::size(kPlaces) == std::size(hooks));
    const auto fits = [&](int i) {
        if (AsExpected(*kPlaces[i], hooks[i].spot.start)) return true;
        Log("%s is not as expected; another mod may hook it", kPlaces[i]->what);
        return false;
    };
    gReticleOff = "the shots are not changed";
    gShotsOff = "the game's code is not as expected, or another mod changes it";
    if (!fits(0)) return;
    int found = 0;
    for (int i : {1, 2, 3}) found += fits(i);
    const bool all = found == 3 && InstallHooks(hooks, 4);
    if (!all && !InstallHooks(hooks, 1)) {
        gShotsOff = "the hook could not be set";
        return;
    }
    if (hooks[0].state != HookState::Ok) return;             // another mod was faster in this very moment: this hook only passes the calls on
    gShotsOff = nullptr;
    gReticleOff = all ? nullptr : "the game's code for it is not as expected, or another mod changes it";
}

// Every frame. weapon = the bow or bowgun of the own hunter, 0 = change nothing.
void StepShots(u64 player, u64 weapon, float far, float near) {
    gBeat.store(Seconds(), std::memory_order_relaxed);
    const Aim next = {player, weapon, weapon && player ? Ptr(weapon + kWeaponShells) : 0, weapon && WeaponType(weapon) == 11, far, near};
    if (!next.list || (far == 1 && near == 1)) return gAimSet.store(false, std::memory_order_release);
    const bool set = gAimSet.load(std::memory_order_relaxed);
    if (set && next.player == gAim.player && next.weapon == gAim.weapon && next.list == gAim.list && next.bow == gAim.bow && next.far == gAim.far &&
        next.near == gAim.near) return;
    AcquireSRWLockExclusive(&gAimLock);
    gAim = next;
    gAmmo = {};
    ReleaseSRWLockExclusive(&gAimLock);
    gAimSet.store(true, std::memory_order_release);
}

// ---------- the critical distance of the ammo in use, for the aura ----------
// Worked out from the same numbers as the reticle's, because the game tests the distance only while the aimed point lies on a target. Reads only.
struct Reach { float oldEnd, newEnd, oldMax; };  // newEnd is the end with this mod, the others are the game's own

// the bowgun's parts: which column of their table counts, 0 = none. In a column: longest flight +0, near end +4, far end +8
constexpr u64 kPartA = 0x2394, kPartB = 0x2398, kBonusA = 0x10AC, kBonusB = 0x10BC;
u64 PartBonus(u64 weapon) {
    const u64 parts = Ptr(Exe() + addr::kSAuthorityPtr);
    u8 on;
    i32 a, b;
    if (!parts || !Read(parts + 0x38, on) || !on || !Read(weapon + kPartA, a) || !Read(weapon + kPartB, b)) return 0;
    return a && !b ? kBonusA : !a && b ? kBonusB : 0;
}

// the skill that moves the far end towards the longest flight (Ballistics): the share of the way, 0 = the hunter does not have it
float SkillShare(const Aim& a) {
    struct Skill { u32 id, level; };
    constexpr Skill kLongRange[] = {{0xA3, 1}, {0xD0, 0}, {0x87, 1}, {0x9C, 0}, {0xBD, 1}};
    const u64 skills = Ptr(a.player + kSkills), owner = skills ? Ptr(skills + 8) : 0;
    u8 ready;
    if (!owner || !Read(owner + 0x60, ready) || !(ready & 1)) return 0;
    const u64 levels = Ptr(owner + 0x126D8), table = Ptr(Exe() + addr::kSkillPoints), entries = table ? Ptr(table + 0xC8) : 0;
    const u64 numbers = Ptr(Exe() + addr::kSkillNumbers);
    u32 count;
    if (!levels || !entries || !numbers || !Read(table + 0xB8, count)) return 0;
    for (const Skill& s : kLongRange) {
        u32 at;
        i16 points;
        float share;
        if (!Read(levels + 0x84 + s.id * 24ull, at) || !at || at >= count) continue;
        const u64 entry = Ptr(entries + at * 8ull);
        if (!entry || !Read(entry + 0x24 + s.level * 2ull, points) || points <= 0) continue;
        return Read(numbers + (a.bow ? 0x318 : 0x310), share) && share > 0 && share <= 1 ? share : 0;
    }
    return 0;
}

// false = no ammo, or ammo without a critical distance
bool CriticalReach(Reach& r) {
    constexpr u64 kCoating = 0x23C8, kCloseRange = 0xED8;                    // the bow: 0 = close-range coating; its factor, in the parameters
    constexpr u64 kRangeFactor = 0x800, kPartGroups = 0x33D83F0, kPartSize = 0x28;     // bowguns; in the exe, the group of each ammo
    constexpr u32 kGroups = 41, kNoGroup = 25;
    Aim a;
    Ammo m;
    u32 number;
    if (!CurrentAim(a) || !AmmoInUse(a, m, number) || !(m.far > 0)) return false;
    const u64 param = Ptr(a.player + kWeaponParam);
    if (!param) return false;
    float factor = 1, addFar = 0, addMax = 0;
    if (a.bow) {
        i32 coating;
        if (!Read(a.weapon + kCoating, coating)) return false;
        if (coating == 0) {
            if (!Read(param + kCloseRange, factor)) return false;
            addFar = -m.near;
        }
    } else {
        u32 group;
        if (!Read(param + kRangeFactor, factor) || !Read(Exe() + kPartGroups + std::min(number, kGroups - 1) * 4ull, group)) return false;
        const u64 bonus = number < kGroups && group < kNoGroup ? PartBonus(a.weapon) : 0;
        if (bonus && !(Read(param + bonus + group * kPartSize, addMax) && Read(param + bonus + 8 + group * kPartSize, addFar))) return false;
    }
    float end = (m.far + addFar) * factor;
    const float max = (m.max + addMax) * factor;
    end += (max - end) * SkillShare(a);
    r = {end, end * a.far, max};
    return end > 0 && end < 1e6f;
}

// ---------- what is drawn for one frame ----------
// All positions are world positions in cm. width = of the bright part of the glow.
struct Blade { int id; V3 start, oldTip, newTip; float width; bool attacking; };
// the critical distance of a shot on the aim line; the ends are distances from "from"
struct Mark { V3 from, aim; float oldEnd, newEnd; bool inRange; };
constexpr int kMostBlades = 2;                   // Dual Blades
struct Picture {
    double time;
    Matrix view, projection;
    Blade blades[kMostBlades];
    int bladeCount;
    bool hasMark;
    Mark mark;
};
constexpr int kKeptPictures = 320;               // for the trail: the longest one at 300 frames per second
Picture gRing[kKeptPictures];
int gRingNext, gRingCount;
double gShownAt = -100;                          // the last picture with something in it

void PublishNothing() { gRingCount = 0; }        // nothing is to be shown; the trail is forgotten too
const Picture& Kept(int back) { return gRing[(gRingNext + kKeptPictures * 2 - 1 - back) % kKeptPictures]; }
void Publish(const Picture& p) {
    if (gRingCount && p.time < Kept(0).time) gRingCount = 0;                 // a clock that jumped back starts a new history
    gRing[gRingNext] = p;
    gRingNext = (gRingNext + 1) % kKeptPictures;
    gRingCount = std::min(gRingCount + 1, kKeptPictures);
    if (p.bladeCount || p.hasMark) gShownAt = p.time;
}

// ---------- where the longer part of the weapon is now ----------
constexpr u64 kLiveCount = 0x158, kLiveData = 0x168;                         // the collision component: its live hit nodes
constexpr u64 kLiveShapeCount = 0x58, kLiveShapes = 0x68, kLiveSource = 0xA0, kLiveActive = 0xB1;
constexpr u64 kShapeWorld = 0x18, kWorldEnds = 0x20;                         // the shape in the world: its ends at +0x20 and +0x30, or its middle
constexpr int kMostLive = 64;
constexpr double kNever = -1e9;
constexpr double kAttackHold = 0.12;             // the glow outlasts an attack by this, so that combos do not blink
// Attacks have hitboxes of different lengths. The glow glides to a new length (two thirds of the way in kGlide seconds) instead of jumping along
// the blade when an attack begins or ends. After a pause of kRest seconds it starts at the right length.
constexpr double kGlide = 0.025, kRest = 0.1;
constexpr float kGlowWidth[kBlades] = {26, 17, 14, 16, 30, 28, 20, 22, 22, 22, 15};      // of the bright part in cm

struct {
    bool axe = false;                            // Charge Blade: the form of the last attack
    u64 weapon = 0;
    double attackAt[kMostBlades] = {kNever, kNever}, shownAt[kMostBlades] = {kNever, kNever};
    struct { float tip, added; } shown[kMostBlades] = {};                    // along the blade, in cm of the unscaled weapon
    const char* noted = nullptr;                 // what the log says about it
    // does the worked-out tip agree with the game's?
    float worst = -1;
    int compared = 0, worstHitbox = 0;
} gPose;

const char* WhyAreaNotReady() {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    if (!area) return nullptr;                   // the other checks have to do
    u8 a[0x50], b[0x4C];
    if (!Read(area + addr::Area::kRebuild, a) || !Read(area + addr::Area::kAreaCount, b)) return "the area cannot be read";
    const auto number = [](const u8* from, int at) {
        i32 v;
        std::memcpy(&v, from + at, sizeof v);
        return v;
    };
    constexpr int kFrom = addr::Area::kRebuild;
    if (a[addr::Area::kChangePending - kFrom]) return "stage change";
    if (a[0]) return "the areas are being built";
    if (a[addr::Area::kToTitle - kFrom]) return "back to the title";
    if (number(a, addr::Area::kStage - kFrom) != number(a, addr::Area::kStageBefore - kFrom)) return "the stage has just changed";
    constexpr int kJump = addr::Area::kJump - addr::Area::kAreaCount;
    if (number(b, kJump) || number(b, kJump + 4)) return "area change";
    return number(b, 0) < 1 ? "no area" : nullptr;
}

// null when the camera shows the hunt in the normal way, otherwise why nothing should be drawn over the picture. Some attacks bring a camera of
// their own (Sword & Shield: Perfect Rush); that one belongs to the hunt too.
const char* WhyHidden(u64 player, Matrix& view, Matrix& projection) {
    u8 demo, active;
    u64 own;
    if (!Read(player + kHunterDemo, demo) || demo) return "cutscene";
    const u64 cameras = Singleton(addr::kSMhCameraPtr);
    if (!cameras) return "camera system not found";
    if (!Read(cameras + kViewActive, active) || !active) return "the view is off";
    const u64 camera = Ptr(cameras + kViewCamera);
    if (!camera || !Read(player + kHunterCamera, own) || (own != camera && !Is(camera, "uMhMotionCamera"))) return "another camera is in use";
    if (const char* const why = WhyAreaNotReady()) return why;
    // unreadable counts as not locked: the aura is then shown over the menus, which does no harm
    const u64 pads = Singleton(addr::kSMhPadPtr);
    u32 a, b;
    if (pads && Read(pads + kPadLockA, a) && Read(pads + kPadLockB, b) && ((a | b) & 2)) return "a menu has the input";
    if (!Read(cameras + kViewMatrix, view) || !Read(cameras + kProjection, projection)) return "the camera cannot be read";
    return Finite(view) && Finite(projection) && projection.m[1][1] != 0 ? nullptr : "the camera values are not usable";
}

// The farthest end of the blade's hit shapes that are switched on now, as the game placed them in the world. true = the weapon attacks
bool ActiveTip(u64 unit, int type, V3 root, V3 axis, float size, V3& tip, float& added) {
    const u64 component = Ptr(unit + kUnitCollision), data = component ? Ptr(component + kLiveData) : 0;
    i32 count;
    u64 live[kMostLive];
    added = 0;
    if (!data || !Read(component + kLiveCount, count) || count <= 0) return false;
    count = std::min(count, kMostLive);
    if (!Read(data, live, static_cast<std::size_t>(count) * sizeof *live)) return false;
    bool any = false;
    float best = std::numeric_limits<float>::lowest();
    const HitNode* farthest = nullptr;
    for (int i = 0; i < count; ++i) {
        const u64 node = live[i];
        u8 on;
        u64 source;
        u32 shapes;
        if (!Plausible(node) || !Read(node + kLiveActive, on) || on != 1 || !Read(node + kLiveSource, source)) continue;
        const HitNode* const hit = HitNodeOf(source);
        if (!hit) continue;
        any = true;
        if (type == kChargeBlade) gPose.axe = IsAxe(hit->index);
        const u64 list = Ptr(node + kLiveShapes);
        if (!list || !Read(node + kLiveShapeCount, shapes) || !shapes || shapes > 32) continue;
        for (u32 k = 0; k < shapes; ++k) {
            const u64 shape = Ptr(list + k * 8ull), world = shape ? Ptr(shape + kShapeWorld) : 0;
            if (!world) continue;
            const int ends = Is(world, "MtGeomCapsule") ? 2 : Is(world, "MtGeomSphere") ? 1 : 0;
            for (int e = 0; e < ends; ++e) {
                V3 p;
                if (!Read(world + kWorldEnds + static_cast<u64>(e) * 0x10, p) || !Finite(p)) continue;
                const float along = Dot(p - root, axis) / size;
                if (!(along > best) || along > 3000 || !(Length(p - root) < 3000)) continue;
                best = along;
                tip = p;
                added = hit->added;
                farthest = hit;
            }
        }
    }
    // when no shape could be read, "added" is still 0 and the normal length is used
    if (farthest && gDetail.load(std::memory_order_relaxed)) {
        const float off = Length(tip - (root + axis * farthest->tip));
        ++gPose.compared;
        if (off > gPose.worst) {
            gPose.worst = off;
            gPose.worstHitbox = farthest->index;
        }
    }
    return any;
}

void AddBlade(Picture& to, int id, double now, u64 player, u64 unit, int type, bool onlyAttacks) {
    Matrix m;
    V3 hunter;
    if (!Read(unit + kUnitMatrix, m)) return;
    const V3 axis = {m.m[2][0], m.m[2][1], m.m[2][2]};                       // the blade's direction, with the size of the weapon in it
    const V3 root = {m.m[3][0], m.m[3][1], m.m[3][2]};
    const float size = Length(axis);
    if (!Finite(axis) || !Finite(root) || !(size > 0.2f && size < 5)) return;
    if (!Read(player + kHunterPosition, hunter) || !(Length(hunter - root) < 1500)) return;

    V3 tip;
    float added;
    const bool attacking = ActiveTip(unit, type, root, axis, size, tip, added);
    if (attacking) gPose.attackAt[id] = now;
    const float length = TipOf(type, gPose.axe);
    if (!attacking || added < 1) {               // the length of the normal attacks, also for the few hits that stay as they are
        added = (gMelee.factor - 1.0f) * length;
        tip = root + axis * (length + added);
    }
    if (onlyAttacks && !(now - gPose.attackAt[id] < kAttackHold)) return;
    // glide from the length shown last
    const float wanted = Dot(tip - root, axis) / (size * size);
    float shown = wanted;
    const double passed = now - gPose.shownAt[id];
    if (passed >= 0 && passed < kRest) {
        const float step = 1.0f - static_cast<float>(std::exp(-passed / kGlide));
        shown = gPose.shown[id].tip + (wanted - gPose.shown[id].tip) * step;
        added = gPose.shown[id].added + (added - gPose.shown[id].added) * step;
    }
    gPose.shown[id] = {shown, added};
    gPose.shownAt[id] = now;
    tip = tip + axis * (shown - wanted);
    const V3 old = tip - axis * added;
    // the glow starts inside the blade, on the last quarter of it, also when the hitbox was longer than the blade from the start
    const float over = std::max(0.0f, shown - added - length);
    const V3 start = old - axis * (over + 0.25f * (length - kBladeStart[type]));
    to.blades[to.bladeCount++] = {id, start, old, tip, kGlowWidth[type], attacking};
}

// The game measures from this point in front of the hunter to the point that the aim line meets.
bool ReadMark(u64 player, Mark& to) {
    constexpr float kAhead = 75, kUp = 100;
    // while the player aims, the hunter's camera uses the weapon's own table of settings
    const u64 camera = Ptr(player + kHunterCamera);
    i32 table;
    Reach r;
    if (!camera || !Read(camera + kCameraTable, table) || table != 1 || !CriticalReach(r) || !(r.newEnd - r.oldEnd > 1)) return false;
    V3 at, way, aim;
    if (!Read(player + kHunterPosition, at) || !Read(player + kAimDirection, way) || !Read(player + kAimPoint, aim) || !Finite(at) || !Finite(way) ||
        !Finite(aim)) return false;
    const float flat = std::sqrt(way.x * way.x + way.z * way.z);
    if (flat >= 0.0001f) {
        way.x /= flat;
        way.z /= flat;
    }
    const V3 from = {at.x + way.x * kAhead, at.y + kUp, at.z + way.z * kAhead};
    const float far = Length(from - aim);
    // the reticle's own mark: the game clears it when the aimed point is not on a target or not in range
    u8 mark;
    to = {from, aim, r.oldEnd, r.newEnd, Read(player + kReticleFlags, mark) && mark != 0};
    return far > 1 && far < 1e6f;
}

const char* NothingLonger(int type) {
    if (gMelee.type != type) return "the weapon is not looked at yet";
    return gMelee.problem[0] ? "its hitboxes are not changed" : gMelee.factor > 1 ? nullptr : "the weapon is not longer";
}

// Reads the camera and the weapon together, so both belong to the same moment. Not even the rest of a trail is shown while it is hidden.
void StepAura(double now, u64 player, u64 weapon, int type) {
    if (weapon != gPose.weapon) {
        gPose.weapon = weapon;
        gPose.axe = false;
        for (int i = 0; i < kMostBlades; ++i) gPose.attackAt[i] = gPose.shownAt[i] = kNever;
    }
    static Picture p;
    u8 drawn;
    const bool inHand = Read(player + addr::Hunter::kDrawn, drawn) && drawn == 1;
    const char* const why = inHand ? WhyHidden(player, p.view, p.projection) : "the weapon is not drawn";
    const char* const nothing = !why && !IsRanged(type) ? NothingLonger(type) : nullptr;
    const char* const note = why ? why : nothing ? nothing : "on";
    if (note != gPose.noted && gDetail.load(std::memory_order_relaxed)) {
        gPose.noted = note;
        Detail("aura: %s%s", why ? "hidden, " : nothing ? "nothing to show, " : "", note);
    }
    if (why) return PublishNothing();

    p.time = now;
    p.bladeCount = 0;
    p.hasMark = false;
    const bool onlyAttacks = gSettings[kWhen].I() == 1;
    if (IsRanged(type)) p.hasMark = ReadMark(player, p.mark);
    else if (!nothing) {
        AddBlade(p, 0, now, player, weapon, type, onlyAttacks);
        const u64 second = type == 2 ? Ptr(weapon + kSecondBlade) : 0;
        if (second && Alive(second)) AddBlade(p, 1, now, player, second, type, onlyAttacks);
    }
    Publish(p);
}

// ---------- drawing: the picture that is being drawn ----------
constexpr float kEye = 12;                       // cm in front of the eye where shapes are cut
constexpr float kLongestTrail = 1;               // seconds
constexpr float kFadeIn = 0.14f, kFadeOut = 0.10f, kStale = 0.35f, kTau = 6.283185307f, kPi = 3.14159265f;

const Canvas* gCanvas;
const Picture* gPictures[kKeptPictures];         // [0] = the one that is shown, then older ones
int gPictureCount;
Matrix gView, gProjection;
V2 gSize, gCorner;                               // the game's picture inside the window, in pixels
float gPixels;                                   // pixels per cm at a distance of 1 cm
V3 gHalo, gBody, gHot;                           // colors
float gStrength, gTrail;                         // gTrail: seconds until the trail is gone, 0 = no trail
double gNow;
V2 gDrift;                                       // pixels the tip has moved lately, backwards: flames are left behind
float gInRangeShown;                             // 0..1, moves smoothly
double gInRangeAt;

struct { int glows, inside, corners; } gDrawn;   // since the last report in the log

float Unit(float x) { return x > 0 ? std::min(x, 1.0f) : 0.0f; }             // what is no number becomes 0
float Smooth(float a, float b, float x) {
    x = Unit((x - a) / (b - a));
    return x * x * (3.0f - 2.0f * x);
}

// The game fits its picture into the middle of the window and leaves black bars when the window has another shape. The projection knows the shape.
void Fit(V2 window) {
    gSize = window;
    gCorner = {};
    const float shape = std::fabs(gProjection.m[1][1] / gProjection.m[0][0]), own = window.x / window.y;
    if (!(shape > 0.5f && shape < 8) || !(own > 0) || std::fabs(shape / own - 1.0f) < 0.005f) return;
    gSize = shape > own ? V2{window.x, window.x / shape} : V2{window.y * shape, window.y};
    gCorner = (window - gSize) * 0.5f;
}

void SetColors(V3 rgb) {
    rgb = {Unit(rgb.x), Unit(rgb.y), Unit(rgb.z)};
    const float top = std::max(rgb.x, std::max(rgb.y, rgb.z));
    const V3 white = {1, 1, 1};
    // the rim is a little deeper than the chosen color and the middle goes towards white, like a real flame
    gHalo = {rgb.x * (0.58f + 0.42f * rgb.x), rgb.y * (0.58f + 0.42f * rgb.y), rgb.z * (0.58f + 0.42f * rgb.z)};
    gBody = Lerp(rgb, white, 0.10f * top);
    gHot = Lerp(rgb, white, 0.45f + 0.47f * top);
}

u32 Pack(V3 c, float a) {
    const auto byte = [](float v) { return static_cast<u32>(Unit(v) * 255.0f + 0.5f); };
    return byte(c.x) | byte(c.y) << 8 | byte(c.z) << 16 | byte(a) << 24;
}

// Puts a hot middle over the body over the rim and gives one color that looks the same.
u32 Mix(float rim, float body, float hot, float gain) {
    rim = Unit(rim);
    body = Unit(body);
    hot = Unit(hot);
    const float kb = body * (1.0f - hot), kr = rim * (1.0f - hot) * (1.0f - body), a = hot + kb + kr;
    if (!(a > 0.0005f)) return Pack(gHalo, 0);
    const V3 sum = gHot * hot + gBody * kb + gHalo * kr;
    // strength works like more or fewer layers, so it never clips to a flat color
    return Pack({sum.x / a, sum.y / a, sum.z / a}, (1.0f - std::pow(1.0f - std::min(a, 0.995f), gStrength)) * Unit(gain));
}

// ---------- drawing: noise. Smooth, repeats every 256 units, so a long running clock can be wrapped ----------
struct RandomTable {
    float at[256];
    constexpr RandomTable() : at() {
        u32 s = 2463534242u;
        for (float& f : at) {
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            f = static_cast<float>(s >> 8) / 16777215.0f;
        }
    }
};
constexpr RandomTable kRandom;

float Random(int a, int b) { return kRandom.at[(a * 73 + static_cast<int>(kRandom.at[b & 255] * 255.0f)) & 255]; }
float Noise(float x, float y) {                  // -1..1
    const float fx = std::floor(x), fy = std::floor(y);
    const int ix = static_cast<int>(fx) & 255, iy = static_cast<int>(fy) & 255;
    float u = x - fx, v = y - fy;
    u = u * u * (3.0f - 2.0f * u);
    v = v * v * (3.0f - 2.0f * v);
    const auto& r = kRandom.at;
    const int row0 = static_cast<int>(r[iy] * 255.0f) * 7, row1 = static_cast<int>(r[(iy + 1) & 255] * 255.0f) * 7;
    const float a = r[(ix + row0) & 255], b = r[(ix + 1 + row0) & 255], c = r[(ix + row1) & 255], d = r[(ix + 1 + row1) & 255];
    return 2.0f * (a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v) - 1.0f;
}
float Phase(double perSecond) { return static_cast<float>(std::fmod(gNow * perSecond, 256.0)); }

// ---------- drawing: the mesh ----------
constexpr int kMostPoints = 2048;
CanvasPoint gPoints[kMostPoints];
u16 gCorners[kMostPoints * 6];
int gPointCount, gCornerCount;

void BeginMesh() { gPointCount = gCornerCount = 0; }
void Add(V2 p, u32 color) { if (gPointCount < kMostPoints) gPoints[gPointCount++] = {p.x, p.y, color}; }
void AddNowhere() {                              // behind the eye: the triangles at this point are left out
    constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
    Add({kNone, kNone}, 0);
}
void Triangle(int a, int b, int c) {
    if (gCornerCount + 3 > static_cast<int>(std::size(gCorners)) || a >= gPointCount || b >= gPointCount || c >= gPointCount) return;
    const CanvasPoint &p = gPoints[a], &q = gPoints[b], &r = gPoints[c];
    if (!((p.color | q.color | r.color) & 0xFF000000)) return;               // nothing to see
    if (!std::isfinite(p.x + q.x + r.x + (p.y + q.y + r.y))) return;
    for (int i : {a, b, c}) gCorners[gCornerCount++] = static_cast<u16>(i);
}
// Joins rows of points to a surface. The diagonals are mirrored at the middle so that both sides look alike.
void Grid(int start, int rows, int columns) {
    for (int r = 0; r + 1 < rows; ++r)
        for (int c = 0; c + 1 < columns; ++c) {
            const int a = start + r * columns + c, b = a + 1, d = a + columns, e = d + 1;
            if (c < columns / 2) {
                Triangle(a, b, e);
                Triangle(a, e, d);
            } else {
                Triangle(a, b, d);
                Triangle(b, e, d);
            }
        }
}
void EndMesh() {
    if (!gCornerCount) return;
    gDrawn.corners += gPointCount;
    gCanvas->mesh(gPoints, gPointCount, gCorners, gCornerCount);
}

// ---------- drawing: space ----------
float Depth(V3 eye) { return Coordinate(eye, gProjection, 3); }
// a point in eye space to pixels. false when it is behind the cutting plane
bool Project(V3 eye, V2& s, float& w) {
    w = Depth(eye);
    s = {};
    if (!(w >= kEye * 0.99f)) return false;
    s = gCorner + V2{(Coordinate(eye, gProjection, 0) / w * 0.5f + 0.5f) * gSize.x, (0.5f - Coordinate(eye, gProjection, 1) / w * 0.5f) * gSize.y};
    return std::isfinite(s.x + s.y) && std::fabs(s.x) < 60000 && std::fabs(s.y) < 60000;
}
bool Inside(V2 p) { return p.x >= gCorner.x && p.y >= gCorner.y && p.x <= gCorner.x + gSize.x && p.y <= gCorner.y + gSize.y; }

// ---------- drawing: a glow ----------
// a glow along a line on the screen: where it begins, its directions, its length in pixels, the depth of its two ends, its thickness
struct Line { V2 from, along, side; float span, wa, wb, radius, biggest, slim, gain; int seed; };
struct Spot { float s, w, size; };               // a place on the line: on the blade itself (0..1), its depth, the size of the glow there in pixels
Spot SpotAt(const Line& l, float g) {
    const float s = g * l.wa / std::max(l.wb + g * (l.wa - l.wb), 0.001f), w = l.wa + (l.wb - l.wa) * s;
    return {s, w, std::clamp(l.radius * gPixels / w, 3.0f, l.biggest)};
}

// small flames that leave the glow, curl away and die
void Tongues(const Line& l, float gain) {
    constexpr int kCount = 12, kRows = 7;
    constexpr float kAcross[] = {-1.0f, -0.45f, 0.0f, 0.45f, 1.0f};
    if (l.slim < 0.3f) return;                   // seen from its end the round glow is enough
    gain *= Smooth(0.3f, 0.95f, l.slim);
    for (int k = 0; k < kCount; ++k) {
        const double beat = gNow * (1.7 + 1.1 * Random(k, l.seed)) + k * 0.618;
        const int turn = static_cast<int>(std::fmod(std::floor(beat), 65536.0));
        const float life = static_cast<float>(beat - std::floor(beat));
        const float show = Smooth(0, 0.25f, life) * (1.0f - Smooth(0.45f, 1, life)) * gain;
        if (show < 0.02f) continue;

        const float r1 = Random(turn, l.seed + k * 5), r2 = Random(turn + 31, l.seed + k * 5 + 1), r3 = Random(turn + 77, l.seed + k * 5 + 2);
        const float g = 0.12f + 0.54f * r1;
        const Spot at = SpotAt(l, g);
        const float size = at.size;
        const V2 outward = l.side * ((k & 1) == 0 ? 1.0f : -1.0f);
        const float reach = size * (0.9f + 1.5f * r3) * (0.3f + 0.7f * l.slim) * (0.6f + 0.6f * life);
        const float open = size * (0.22f + 0.38f * r2) * (0.6f + 0.6f * life) * (1.0f - 0.4f * g);
        const float thick = size * (0.17f + 0.15f * r3) * (1.1f - 0.75f * g) * (1.0f - 0.3f * life);
        const V2 root = l.from + l.along * (l.span * g + size * 0.5f * life) + outward * (size * (0.10f + 0.16f * r2) * (1.1f - g));
        const int start = gPointCount;
        for (int r = 0; r < kRows; ++r) {
            const float e = static_cast<float>(r) / (kRows - 1.0f);
            const float curl = std::sin(e * 3.4f + r1 * 6.0f + life * 3.0f) * size * 0.11f * e;
            const V2 p = root + l.along * (reach * e) + outward * (open * e * e + curl) + gDrift * (e * e * g);
            V2 t = l.along * reach + outward * (2.0f * open * e) + gDrift * (2.0f * e * g);
            const float length = std::max(Length(t), 0.001f);
            t = {t.x / length, t.y / length};
            const V2 normal = {-t.y, t.x};
            const float shape = Smooth(0, 0.42f, e) * (1.0f - Smooth(0.35f, 1, e));
            const float h = thick * (0.30f + 0.70f * shape) * (1.0f - 0.25f * e);
            for (const float v : kAcross) {
                const float f = (1.0f - v * v) * (1.0f - v * v) * shape;
                Add(p + normal * (v * h), Mix(0.36f * f, 0.62f * f * (1.0f - 0.5f * e), 0.20f * f * f * (1.0f - e), show * Smooth(kEye, 70, at.w)));
            }
        }
        Grid(start, kRows, static_cast<int>(std::size(kAcross)));
    }
}

void Sparks(const Line& l, float gain) {
    if (l.slim < 0.3f) return;
    for (int k = 0; k < 8; ++k) {
        const double beat = gNow * (0.9 + 0.8 * Random(k + 50, l.seed)) + k * 0.381;
        const int turn = static_cast<int>(std::fmod(std::floor(beat), 65536.0));
        const float life = static_cast<float>(beat - std::floor(beat));
        const int own = l.seed + k * 3 + 100;
        const float r1 = Random(turn, own), r2 = Random(turn + 13, own + 1), r3 = Random(turn + 29, own + 2);
        const float g = 0.15f + 0.8f * r1;
        const Spot at = SpotAt(l, g);
        const float away = (r2 * 2.0f - 1.0f) * (0.25f + 0.95f * life) + 0.12f * std::sin(life * 9.0f + r3 * 6.0f);
        const V2 p = l.from + l.along * (l.span * g + at.size * life * (0.6f + 1.8f * r3) * l.slim) + l.side * (away * at.size);
        const float h = std::clamp(at.size * (0.045f + 0.05f * r3), 1.6f, 14.0f) * (1.0f - 0.5f * life);
        const float show = Smooth(0, 0.15f, life) * (1.0f - Smooth(0.4f, 1, life)) * gain * Smooth(kEye, 70, at.w);
        if (show < 0.02f) continue;
        const int first = gPointCount;           // a small round dot
        Add(p, Mix(0, 0.85f, 0.45f, show));
        for (int c = 0; c < 6; ++c) {
            const float angle = static_cast<float>(c) * kTau / 6.0f;
            Add(p + V2{std::cos(angle), std::sin(angle)} * h, Pack(gBody, 0));
        }
        for (int c = 0; c < 6; ++c) Triangle(first, first + 1 + c, first + 1 + (c + 1) % 6);
    }
}

// A flame along a line: soft beginning, hot core, thin tip. Seen from its end it becomes a round glow.
void DrawGlow(V3 from, V3 to, float radius, float gain, int seed, int rows, bool flames) {
    // distance from the middle of the glow for each column of the mesh
    constexpr float kAcross[] = {-1.0f, -0.80f, -0.61f, -0.44f, -0.30f, -0.19f, -0.095f, 0.0f, 0.095f, 0.19f, 0.30f, 0.44f, 0.61f, 0.80f, 1.0f};
    const V3 a = Transform(from, gView), b = Transform(to, gView);
    const float length = Length(a - b);
    if (!Finite(a) || !Finite(b) || !(length > 0.5f) || length > 20000) return;

    // cut at the plane in front of the eye instead of dropping the shape
    float wa = Depth(a), wb = Depth(b), cut0 = 0, cut1 = 1;
    if (!(wa >= kEye) && !(wb >= kEye)) return;
    if (wa < kEye) cut0 = (kEye - wa) / (wb - wa);
    else if (wb < kEye) cut1 = (kEye - wa) / (wb - wa);
    V2 pa, pb;
    if (!Project(Lerp(a, b, cut0), pa, wa) || !Project(Lerp(a, b, cut1), pb, wb)) return;
    ++gDrawn.glows;
    gDrawn.inside += Inside(pa) || Inside(pb);

    Line l{pa, pb - pa, {}, 0, wa, wb, radius, gSize.y * 0.45f, 0, gain, seed};
    l.span = Length(l.along);
    const float span = l.span;
    const float ra = std::max(std::min(radius * gPixels / wa, l.biggest), 3.0f), rb = std::max(std::min(radius * gPixels / wb, l.biggest), 3.0f);
    l.along = span > 0.01f ? V2{l.along.x / span, l.along.y / span} : V2{0, -1};
    l.side = {-l.along.y, l.along.x};
    l.slim = Smooth(0.3f, 3.2f, span / std::max(ra, rb));                    // 1 = seen from the side, 0 = pointing at the eye
    const float slim = l.slim;
    const float capA = ra * (1.0f - 0.35f * slim), capB = rb * (1.0f - 0.72f * slim);
    const float riseA = capA + span * 0.34f * slim, fallB = capB + span * 0.58f * slim, whole = span + capA + capB;

    const float run = Phase(3.1), run2 = Phase(5.3), sway = Phase(1.7), seedF = static_cast<float>(seed);
    const float cell = std::max(radius * 1.7f, length / 14.0f);              // size of the flame pattern in cm
    BeginMesh();
    if (flames) Tongues(l, gain);
    const int start = gPointCount;
    for (int r = 0; r < rows; ++r) {
        const float x = -capA + whole * static_cast<float>(r) / static_cast<float>(rows - 1);
        const float g = Unit(x / std::max(span, 0.001f));                    // place on the screen, 0..1
        const Spot at = SpotAt(l, g);
        const float w = at.w, size = at.size;
        const float cm = (cut0 + (cut1 - cut0) * at.s) * length + (x - g * span) * w / gPixels;

        // q: 0 inside, 1 at the outermost end
        const float qa = 1.0f - Unit((x + capA) / riseA), qb = 1.0f - Unit((whole - capA - x) / fallB);
        const float q = 1.0f - (1.0f - qa) * (1.0f - qb);
        const float round = std::sqrt(std::max(0.0f, 1.0f - q * q));
        // the light holds on longer than the shape: the hot core runs on into the tip
        const float lit = 1.0f - (1.0f - std::pow(qa, 1.0f + 0.7f * slim)) * (1.0f - std::pow(qb, 1.0f + 2.6f * slim));
        const float faint = std::pow(q, 1.0f + 0.4f * slim);

        const float grow = 0.25f + 0.75f * Unit(g);                          // the flame gets livelier towards the tip
        const float wave = Noise(cm / cell - run, seedF * 0.37f + sway) * 0.20f + Noise(cm / cell * 2.1f - run2, seedF) * 0.08f;
        const float bend = wave * grow * slim * size;
        const float left = 1.0f + 0.55f * grow * Noise(cm / cell * 1.9f - run2, seedF + 40.5f);
        const float right = 1.0f + 0.55f * grow * Noise(cm / cell * 1.9f - run2, seedF + 90.5f);
        const float flick = 1.0f + 0.10f * Noise(run2, seedF + 3.0f);
        const V2 middle = pa + l.along * x + l.side * (bend * round);
        const float close = Smooth(kEye, 70, w) * gain;
        for (const float v : kAcross) {
            const float half = size * round * (v < 0 ? left : right);
            const float rho = std::sqrt(v * v * (1.0f - lit * lit) + lit * lit);
            const float grain = 1.0f + 0.36f * Noise(cm / cell * 2.3f - run2, seedF + 7.0f + v * 2.6f);
            const float edge = 1.0f - rho * rho;                             // exactly 0 at the rim
            const float outer = (1.0f - v * v) * (1.0f - faint * faint);
            const float rim = 0.38f * outer * outer * grain;
            const float body = 0.80f * std::exp(-rho * rho * 8.5f / (grain * grain)) * edge;
            const float hot = 0.96f * std::exp(-rho * rho * 46.0f / (flick * grain)) * edge;
            Add(middle + l.side * (v * half), Mix(rim, body, hot, close));
        }
    }
    Grid(start, rows, static_cast<int>(std::size(kAcross)));
    if (flames) Sparks(l, gain);
    EndMesh();
}

// ---------- drawing: the trail ----------
Blade gPast[kKeptPictures];                      // one blade through time, [0] = newest
float gAge[kKeptPictures], gWay[kKeptPictures];  // gWay: cm the tip went since the oldest pose

V3 PastEnd(int k, bool tip) { return tip ? gPast[k].newTip : gPast[k].start; }
V3 Slope(int n, int k, bool tip) {
    const auto between = [&](int a, int b, float times) {
        const float t = gAge[b] - gAge[a];
        const V3 d = (PastEnd(b, tip) - PastEnd(a, tip)) * times;
        return V3{d.x / t, d.y / t, d.z / t};
    };
    if (n < 3) return between(0, 1, 1);
    if (k > 0 && k < n - 1) return between(k - 1, k + 1, 1);
    const int a = k == 0 ? 0 : n - 2;
    return between(a, a + 1, 2) - between((k == 0 ? 1 : n - 2) - 1, (k == 0 ? 1 : n - 2) + 1, 1);
}
V3 Curve(V3 a, V3 b, V3 da, V3 db, float h, float u) {
    const float u2 = u * u, u3 = u2 * u;
    return a * (2.0f * u3 - 3.0f * u2 + 1.0f) + da * ((u3 - 2.0f * u2 + u) * h) + b * (3.0f * u2 - 2.0f * u3) + db * ((u3 - u2) * h);
}

// a smooth curve through the known poses, so that a swing stays round at 30 frames per second
void Sample(int n, int k, float age, V3& root, V3& tip, V3& speed) {
    const float h = gAge[k + 1] - gAge[k], u = Unit((age - gAge[k]) / h);
    root = Curve(gPast[k].start, gPast[k + 1].start, Slope(n, k, false), Slope(n, k + 1, false), h, u);
    tip = Curve(gPast[k].newTip, gPast[k + 1].newTip, Slope(n, k, true), Slope(n, k + 1, true), h, u);
    // the blade does not change its length between two poses
    const float l0 = Length(gPast[k].start - gPast[k].newTip), l1 = Length(gPast[k + 1].start - gPast[k + 1].newTip);
    const V3 d = tip - root;
    const float l = Length(d);
    if (l > 1) tip = root + d * ((l0 + (l1 - l0) * u) / l);
    speed = Lerp(Slope(n, k, true), Slope(n, k + 1, true), u);
}

// The surface that the glowing part passed through: a crescent that gets thinner towards its tail. It fades with time, not with frames.
void DrawTrail(int n, int id, float radius, float wide, float gain) {
    // place between the inner (0) and the outer rim (1) of the trail, and how strong the trail is there
    constexpr float kAlong[] = {0.0f, 0.18f, 0.35f, 0.50f, 0.63f, 0.74f, 0.84f, 0.91f, 0.96f, 1.0f};
    constexpr float kPower[] = {0.0f, 0.07f, 0.19f, 0.34f, 0.50f, 0.66f, 0.88f, 1.0f, 0.60f, 0.0f};
    constexpr int kColumns = static_cast<int>(std::size(kAlong)), kFront = 4;                    // kFront: rows ahead of the blade, a soft front
    const int rows = std::clamp(static_cast<int>(36.0f + 125.0f * (gTrail - 0.15f)), 30, kMostPoints / kColumns);     // a longer trail has more bends
    const float band = wide < 1 ? 0.35f + 0.65f * wide : 1.0f + 0.14f * (wide - 1.0f);           // the width also counts for the crescent
    const float last = std::min(gAge[n - 1], gTrail);
    if (!(last - gAge[0] > 0.001f)) return;
    gWay[n - 1] = 0;
    for (int k = n - 2; k >= 0; --k) gWay[k] = gWay[k + 1] + Length(gPast[k].newTip - gPast[k + 1].newTip);

    BeginMesh();
    int seg = 0;
    for (int r = 0; r < rows; ++r) {
        const float ahead = r < kFront ? 1.0f - static_cast<float>(r) / static_cast<float>(kFront) : 0.0f;
        const float age = gAge[0] + (last - gAge[0]) * std::max(0.0f, static_cast<float>(r - kFront)) / (static_cast<float>(rows) - 1.0f - kFront);
        while (seg < n - 2 && gAge[seg + 1] < age) ++seg;
        V3 root, tip, speed;
        Sample(n, seg, age, root, tip, speed);
        root = Transform(root, gView);
        tip = Transform(tip, gView);
        speed = Turn(speed, gView);

        const float fast = Length(speed);
        const V3 blade = tip - root, normal = Cross(blade, speed);
        const float facing = std::fabs(Dot(normal, tip)) / std::max(Length(normal) * Length(tip), 0.001f);
        // no trail for slow moves, a soft beginning, and nothing where the surface is seen from its edge
        const float way = gWay[seg] + (gWay[seg + 1] - gWay[seg]) * Unit((age - gAge[seg]) / (gAge[seg + 1] - gAge[seg]));
        float row = gain * Smooth(0, 130, way) * Smooth(150, 1100, fast) * Smooth(0.02f, 0.28f, facing);
        const V3 lead = speed * (-ahead * radius * 0.9f / std::max(fast, 1.0f));                 // speed points into the past
        row *= (1.0f - ahead) * (1.0f - ahead);
        const float inner = std::max(0.02f, 1.0f - (0.78f - 0.70f * std::pow(Unit(age / gTrail), 0.8f)) * band), outer = 1.03f - 0.10f * ahead;
        const float when = static_cast<float>(std::fmod((gPictures[0]->time - age) * 24.0, 256.0));
        for (int c = 0; c < kColumns; ++c) {
            const float s = inner + (outer - inner) * kAlong[c];
            V2 p;
            float w;
            if (!Project(root + blade * s + lead * s, p, w)) {
                AddNowhere();
                continue;
            }
            // streaks: every ring of the trail lives for a different time
            const float ring = Noise(s * 19.0f, static_cast<float>(id) * 3.3f + 5.0f), life = Unit(age / (gTrail * (0.80f + 0.20f * ring)));
            const float fade = (1.0f - life) * (1.0f - life), grain = 1.0f + 0.50f * Noise(s * 21.0f, when * 0.35f);
            const float k = kPower[c] * fade * row * Smooth(kEye, 90, w);
            Add(p, Mix(0.42f * k * grain, 0.62f * k * grain, 0.40f * k * k * k * grain, 1));
        }
    }
    Grid(0, rows, kColumns);
    EndMesh();
}

// ---------- drawing: one blade ----------
const Blade* BladeOf(const Picture& p, int id) {
    for (int i = 0; i < p.bladeCount; ++i) if (p.blades[i].id == id) return &p.blades[i];
    return nullptr;
}

void DrawBlade(int id, int first, float wide) {
    // the way of this blade through the last frames, without gaps and jumps
    int n = 0;
    const double zero = gPictures[0]->time;
    for (int f = first; f < gPictureCount; ++f) {
        const Blade* const one = BladeOf(*gPictures[f], id);
        if (!one) break;
        const float age = static_cast<float>(zero - gPictures[f]->time);
        if (n > 1 && gAge[n - 1] - gAge[0] > std::max(gTrail, kFadeIn)) break;                   // older poses are not needed
        if (!Finite(one->start) || !Finite(one->oldTip) || !Finite(one->newTip)) break;
        if (n > 0) {
            if (age - gAge[n - 1] < 0.0005f) continue;                       // the same moment twice
            if (age - gAge[n - 1] > 0.12f || Length(one->start - gPast[n - 1].start) > 700) break;
        }
        gPast[n] = *one;
        gAge[n++] = age;
    }
    if (!n) return;

    const Blade& now = gPast[0];
    float gain = Smooth(0, 1, 1.0f - gAge[0] / kFadeOut);
    const bool full = first + n >= gPictureCount && gPictureCount >= kKeptPictures - 2;          // the history is too short to see the beginning
    if (!full) gain *= 0.15f + 0.85f * Smooth(0, kFadeIn, gAge[n - 1] - gAge[0]);
    float attack = 0, seen = 0;
    for (int k = 0; k < n && gAge[k] - gAge[0] < 0.1f; ++k) {
        ++seen;
        if (gPast[k].attacking) ++attack;
    }
    attack = seen > 0 ? attack / seen : 0;

    const float width = now.width > 0 ? std::clamp(now.width, 2.0f, 200.0f) : 20.0f;
    const float radius = width * wide * (1.55f + 0.2f * attack);
    gDrift = {};
    if (n > 1) {
        int back = 1;
        while (back < n - 1 && gAge[back] - gAge[0] < 0.045f) ++back;
        V2 p0, p1;
        float w0, w1;
        if (Project(Transform(now.newTip, gView), p0, w0) && Project(Transform(gPast[back].newTip, gView), p1, w1)) {
            gDrift = (p1 - p0) * std::min(1.0f, 0.045f / (gAge[back] - gAge[0]));
            const float most = std::min(radius * gPixels / w0, gSize.y * 0.2f) * 1.3f, l = Length(gDrift);
            if (l > most) gDrift = gDrift * (most / l);
        }
    }
    if (gTrail > 0 && n > 1) DrawTrail(n, id, radius, wide, 0.82f + 0.18f * attack);
    if (gain > 0.01f) DrawGlow(now.start, now.newTip, radius, gain * (0.88f + 0.12f * attack), id * 37 + 11, 44, true);
}

// ---------- drawing: bow and bowguns ----------
template <int kColumns> void DrawRing(V3 centre, V3 x, V3 y, float size, float thick, float body, float hot, float gain,
                                      const float (&across)[kColumns], int steps) {
    const float turn = Phase(0.0625) * kTau, run = Phase(2.4);
    BeginMesh();
    for (int r = 0; r < steps; ++r) {
        const float angle = kTau * static_cast<float>(r) / static_cast<float>(steps - 1), sine = std::sin(angle), cosine = std::cos(angle);
        const V3 arm = x * cosine + y * sine;
        // two bright places wander around the ring; noise on a circle has no seam
        const float sweep = 0.5f + 0.5f * std::cos((angle - turn) * 2.0f);
        const float wave = Noise(cosine * 2.2f + 20.0f, sine * 2.2f + 20.0f + run);
        const float bright = 0.55f + 0.45f * sweep * sweep + 0.15f * wave;
        for (const float v : across) {
            const float f = (1.0f - v * v) * (1.0f - v * v);
            V2 p;
            float w;
            if (!Project(centre + arm * (size + v * thick * (1.0f + 0.25f * wave)), p, w)) {
                AddNowhere();
                continue;
            }
            Add(p, Mix(0.36f * f, 0.80f * body * std::exp(-v * v * 9.0f) * f * bright, 0.92f * hot * std::exp(-v * v * 60.0f) * bright,
                       gain * Smooth(kEye, 90, w)));
        }
    }
    Grid(0, steps, kColumns);
    EndMesh();
}

// a glow on the longer part of the critical distance, and a ring at its new end
void DrawMark(const Mark& mark, float wide) {
    constexpr float kAcross[] = {-1.0f, -0.72f, -0.46f, -0.25f, -0.11f, 0.0f, 0.11f, 0.25f, 0.46f, 0.72f, 1.0f};
    constexpr float kThin[] = {-1.0f, -0.42f, 0.0f, 0.42f, 1.0f};
    const float step = static_cast<float>(std::clamp(gNow - gInRangeAt, 0.0, 0.1));
    gInRangeAt = gNow;
    gInRangeShown = mark.inRange ? std::min(1.0f, gInRangeShown + step * 8.0f) : std::max(0.0f, gInRangeShown - step * 5.0f);
    const float on = gInRangeShown * gInRangeShown * (3.0f - 2.0f * gInRangeShown);

    V3 line = mark.aim - mark.from;
    const float far = Length(line);
    if (!Finite(mark.from) || !(far > 1) || !std::isfinite(far) || !(mark.newEnd > 1) || !(mark.newEnd < 60000)) return;
    line = {line.x / far, line.y / far, line.z / far};
    const V3 end = mark.from + line * mark.newEnd, centre = Transform(end, gView);
    const float gain = 0.62f + 0.38f * on;
    if (!Finite(centre)) return;
    V2 middle, there;
    float depth, other;
    const bool seen = Project(centre, middle, depth);
    const float cm = depth / gPixels;                                        // one pixel in cm at the ring
    const float across = std::clamp(55.0f / cm, 30.0f, 120.0f);              // radius of the ring in pixels
    const bool longer = mark.oldEnd >= 0 && mark.newEnd - mark.oldEnd > 5;
    if (longer) {
        // at least some pixels wide in the distance; when the line points away from the eye only the ring is left
        const V3 begin = mark.from + line * mark.oldEnd;
        const float radius = std::max(20.0f * wide, seen ? 13.0f * wide * cm : 0.0f);
        float show = gain * 0.85f;
        if (seen && Project(Transform(begin, gView), there, other)) show *= Smooth(across * 0.9f, across * 1.8f, Length(there - middle));
        if (show > 0.02f) DrawGlow(begin, end, radius, show, 5, 30, false);
    }
    if (!seen) return;

    const V3 axis = Turn(line, gView);
    V3 x = Cross(axis, std::fabs(axis.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0});
    const float length = std::max(Length(x), 0.001f);
    x = {x.x / length, x.y / length, x.z / length};
    const V3 y = Cross(axis, x);
    const float size = across * cm, thick = std::clamp(20.0f / cm, 13.0f, 40.0f) * std::sqrt(wide) * cm * (0.9f + 0.25f * on);
    if (longer) {
        // faint rings run along the longer part: they show its depth when it points away from the eye
        const V3 back = axis * (mark.newEnd - mark.oldEnd);
        for (int k = 0; k < 2; ++k) {
            const float go = static_cast<float>(std::fmod(gNow * 0.55 + k * 0.5, 1.0)), show = gain * 0.40f * std::sin(kPi * go);
            DrawRing(centre - back * (1.0f - go), x, y, size * (0.55f + 0.35f * go), thick * 0.8f, 0.7f, 0.15f, show, kThin, 41);
        }
    }
    DrawRing(centre, x, y, size, thick, 1, 0.45f + 0.55f * on, gain, kAcross, 57);
}

// ---------- drawing: called when the game shows its picture, in the game's thread ----------
void Draw(const Canvas& canvas) {
    const double now = Seconds();
    const float strength = gSettings[kStrength].F();
    if (!gRingCount || !gSettings[kEnabled].On() || !gSettings[kAura].On() || !(strength > 0.01f)) return;
    gPictureCount = 0;
    for (int k = std::min(std::clamp(gSettings[kDelay].I(), 0, 2), gRingCount - 1); k < gRingCount; ++k) gPictures[gPictureCount++] = &Kept(k);
    const Picture& shown = *gPictures[0];
    if (!(std::fabs(now - shown.time) < static_cast<double>(kStale))) return;

    gCanvas = &canvas;
    gView = shown.view;
    gProjection = shown.projection;
    Fit({canvas.width, canvas.height});
    gPixels = std::fabs(gProjection.m[1][1]) * gSize.y * 0.5f;
    if (!(gSize.x > 1 && gSize.y > 1) || !(gPixels > 1 && gPixels < 1e6f)) return;
    gNow = now;
    gStrength = std::min(strength, 2.0f);
    gTrail = gSettings[kTrail].On() ? std::clamp(gSettings[kTrailSeconds].F(), 0.1f, kLongestTrail) : 0.0f;
    SetColors({gSettings[kRed].F() / 255.0f, gSettings[kGreen].F() / 255.0f, gSettings[kBlue].F() / 255.0f});
    const float wide = std::clamp(gSettings[kWidth].F(), 0.3f, 3.0f);
    const bool bars = gCorner.x != 0 || gCorner.y != 0;
    if (bars) canvas.clip(gCorner.x, gCorner.y, gCorner.x + gSize.x, gCorner.y + gSize.y);

    bool done[kMostBlades] = {};
    for (int f = 0; f < gPictureCount; ++f) {
        if (f > 0 && shown.time - gPictures[f]->time > std::max(gTrail, kFadeOut)) break;       // a blade that vanished a moment ago still dies away
        for (int b = 0; b < gPictures[f]->bladeCount; ++b) {
            const int id = gPictures[f]->blades[b].id;
            if (done[id]) continue;
            done[id] = true;
            DrawBlade(id, f, wide);
        }
    }
    if (shown.hasMark) DrawMark(shown.mark, wide);
    else gInRangeShown = 0;
    if (bars) canvas.clip(0, 0, 0, 0);
}

// ---------- the log. Only while it is on; what is written tells from a played hunt whether the mod works ----------
ShotNote gFollowed[kFollowed];
int gFollowedCount;

// the damage factor of the band that a distance lies in, as the game picks it (without the bowgun's close and long range parts)
float DamageFactor(u64 shot, float distance) {
    constexpr u64 kHasRange = 0x327F, kHasScope = 0x3280, kScopeLow = 0x3218;          // the scope's band: two numbers, from and to
    constexpr u64 kIn = 0x3298, kBefore = 0x329C, kAfter = 0x32A0, kScope = 0x32A4;    // the factors
    u8 has, scope;
    float near, far, band[2], factor;
    u64 at = kIn;
    if (Read(shot + kHasRange, has) && has && Read(shot + kShotNear, near) && Read(shot + kShotFar, far)) {
        if (distance < near) at = kBefore;
        else if (distance > far) at = kAfter;
        else if (Read(shot + kHasScope, scope) && scope && Read(shot + kScopeLow, band) && distance > band[0] && distance < band[1]) at = kScope;
    }
    return Read(shot + at, factor) ? factor : 0;
}

float NumberAt(u64 address) {
    float v;
    return Read(address, v) ? v : -1;
}

// writes the new shots and follows them until they are gone
void FollowShots(double now) {
    constexpr u64 kFlight = 0x320C;              // the longest flight as the game worked it out
    ShotNote fresh[kNewNotes];
    AcquireSRWLockExclusive(&gNoteLock);
    const int count = gNewNoteCount;
    std::memcpy(fresh, gNewNotes, static_cast<std::size_t>(count) * sizeof *fresh);
    gNewNoteCount = 0;
    ReleaseSRWLockExclusive(&gNoteLock);
    for (int i = 0; i < count; ++i) {
        const ShotNote& n = fresh[i];
        Detail("shot %llX: loaded near %g far %g max %g drop %g speed %g; now near %g far %g max %g drop %g",
               static_cast<unsigned long long>(n.shot), n.near, n.far, n.max, n.drop, n.speed, NumberAt(n.shot + kShotNear),
               NumberAt(n.shot + kShotFar), NumberAt(n.shot + kFlight), NumberAt(n.shot + kShotDrop));
        if (gFollowedCount < kFollowed) gFollowed[gFollowedCount++] = n;
    }
    for (int i = gFollowedCount - 1; i >= 0; --i) {
        ShotNote& n = gFollowed[i];
        u64 table;
        float flown, hit;
        const bool there = Read(n.shot, table) && table == n.table && Alive(n.shot) && Read(n.shot + kShotFlown, flown) && flown >= n.flown;
        if (there && Read(n.shot + kShotFlownAtHit, hit) && hit > 0 && n.hits < 3 && flown != n.flown) {
            ++n.hits;
            Detail("shot %llX: hit after %.0f, damage factor %.3g", static_cast<unsigned long long>(n.shot), hit, DamageFactor(n.shot, hit));
        }
        if (there) n.flown = flown;
        if (there && now - n.at < 12) continue;
        Detail("shot %llX: gone after %.0f, %.2f s", static_cast<unsigned long long>(n.shot), n.flown, now - n.at);
        n = gFollowed[--gFollowedCount];
    }
}

void Summary(const char* why) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    Detail("SUMMARY (%s): hitbox numbers written %d (%d of them again), written back %d; shots changed %u; aura: %d glows drawn, %d of them inside "
           "the picture; tips compared: %d, biggest difference %.1f cm (hitbox %d)", why, gMelee.written, gMelee.again, gMelee.restored,
           gShots.load(std::memory_order_relaxed), gDrawn.glows, gDrawn.inside, gPose.compared, std::max(gPose.worst, 0.0f), gPose.worstHitbox);
    gDrawn = {};
    gPose.compared = 0;
    gPose.worst = -1;
}

void WriteNotes(double now, u64 player, u64 weapon, int type) {
    static u64 noted;
    static bool quest;
    static u8 marks[4];
    static double marksAt;
    const bool on = gDetail.load(std::memory_order_relaxed);
    gNoteShots.store(on && IsRanged(type), std::memory_order_relaxed);
    if (!on) {
        noted = 0;
        gPose.noted = nullptr;
        return;
    }
    FollowShots(now);
    const bool inQuest = InQuest();
    if (quest && !inQuest) Summary("the quest is over");
    quest = inQuest;
    if (weapon && weapon != noted) {
        if (noted) Summary("another weapon");
        noted = weapon;
        Matrix m;
        V3 scale;
        if (Read(weapon + kUnitMatrix, m) && Read(weapon + kUnitScale, scale))
            Detail("weapon type %d, x%g, scale (%.3g, %.3g, %.3g), blade along (%.3f, %.3f, %.3f) from (%.0f, %.0f, %.0f)", type, FactorOf(type),
                   scale.x, scale.y, scale.z, m.m[2][0], m.m[2][1], m.m[2][2], m.m[3][0], m.m[3][1], m.m[3][2]);
    }
    // the reticle's marks, when they change
    u8 is[4];
    if (!IsRanged(type) || now < marksAt || !Read(player + kReticleFlags, is) || !std::memcmp(is, marks, sizeof is)) return;
    std::memcpy(marks, is, sizeof marks);
    marksAt = now + 0.25;
    V3 at, aim;
    Reach r = {};
    const bool known = CriticalReach(r), aimed = Read(player + kHunterPosition, at) && Read(player + kAimPoint, aim);
    Detail("reticle: in range %d, clearly outside %d, beyond the flight %d; aimed point %.0f away%s; far end %.0f -> %.0f", is[0], is[1], is[3],
           aimed ? Length(at - aim) : -1.0f, known ? "" : ", no critical distance", r.oldEnd, r.newEnd);
}

// ---------- SnsLongReach, by the same author, only for SharpPluginLoader ----------
// Both mods change the same numbers. Whether that one is switched on cannot be seen from here, so the Sword & Shield is left to it while it is
// installed. When it is taken out of the running game it writes its numbers back; taken over earlier, they would be mistaken for the game's own.
// So this mod waits a moment. Only time with a hunter counts, and a long frame counts as a short one.
constexpr const char* kSns = "SnsLongReach";
constexpr double kAfterSns = 1.5, kLongFrame = 0.1;
bool gSnsThere;
double gSnsWait, gSnsAt;                         // seconds left to wait; when this was asked last

bool LeaveSns(double now, bool hunter) {
    const bool there = ModActive(kSns);
    const double passed = std::clamp(now - gSnsAt, 0.0, kLongFrame);
    gSnsAt = now;
    if (there) gSnsWait = kAfterSns;
    else if (hunter && gSnsWait > 0) gSnsWait -= passed;
    if (there != gSnsThere) {
        gSnsThere = there;
        Log("SnsLongReach is %s", there ? "installed: the Sword & Shield is left to it" : "gone: this mod takes the Sword & Shield over");
    }
    return there || gSnsWait > 0;
}

// ---------- the game's thread ----------
enum class State { Waiting, Disabled, NoWeapon, SnsLeft, MeleeStuck, ShotsOff, On };
State gState = State::Waiting;
int gType = -1;                                  // the weapon in the hunter's hands, also while it is on his back

void Tick() {
    const double now = Seconds();
    const bool enabled = gSettings[kEnabled].On();
    const u64 player = MainPlayer();
    u64 weapon = player ? WeaponOf(player) : 0;
    const int type = WeaponType(weapon);
    if (type < 0) weapon = 0;
    gType = type;
    const bool snsLeft = LeaveSns(now, player != 0) && type == 1, ranged = IsRanged(type);
    const float factor = type >= 0 ? FactorOf(type) : 1.0f;

    const bool melee = enabled && type >= 0 && !ranged && !snsLeft;
    StepMelee(now, melee ? weapon : 0, melee ? type : -1, factor, gSettings[kSpare].On(),
              !enabled ? "switched off" : snsLeft ? "SnsLongReach is installed" : type < 0 ? "no weapon" : "bow or bowgun");
    StepShots(player, enabled && ranged && !gShotsOff ? weapon : 0, factor, std::clamp(gSettings[kNear].F(), 0.0f, 1.0f));
    if (enabled && gSettings[kAura].On() && type >= 0 && !snsLeft) StepAura(now, player, weapon, type);
    else PublishNothing();
    const bool visible = gRingCount && now - gShownAt < 1.5;                 // a trail stays for at most one second
    if (gRingCount && !visible) gInRangeShown = 0;                           // as an empty picture would do it
    SetOverlay(visible ? Draw : nullptr);

    gState = !enabled ? State::Disabled : !player ? State::Waiting : type < 0 ? State::NoWeapon : snsLeft ? State::SnsLeft
           : ranged ? (gShotsOff ? State::ShotsOff : State::On) : gMelee.problem[0] ? State::MeleeStuck : State::On;
    if (gState == State::MeleeStuck && !std::strstr(gMelee.problem, "yet") && FirstTime(gMelee.problem))
        Log("the reach is not changed: %s", gMelee.problem);
    WriteNotes(now, player, weapon, type);
}

bool Start() {
    InstallShotHooks();
    if (gShotsOff) Log("bow and bowguns stay as they are: %s", gShotsOff);
    else if (gReticleOff) Log("the reticle keeps showing the old distance: %s", gReticleOff);
    return true;                                 // the melee weapons do not need the hooks
}

void Stop() {                                    // the hooks then only pass the calls on
    gAimSet.store(false, std::memory_order_release);
    gNoteShots.store(false, std::memory_order_relaxed);
    PublishNothing();
    SetOverlay(nullptr);
    RestoreMelee("stop");
}

void Changed() {                                 // a weapon's own factor is 0 or 1 to 3
    for (int i = 0; i < kWeapons; ++i) {
        double& own = gSettings[kOwn + i].value;
        if (!(own > 0 && own < 1)) continue;
        own = 1;
        SettingChanged();
    }
}

// ---------- the menu ----------
const char* IfAura(bool) { return gSettings[kAura].On() ? nullptr : ""; }
const char* IfTrail(bool) { return gSettings[kAura].On() && gSettings[kTrail].On() ? nullptr : ""; }

struct Short {                                   // a factor (1 to 3) with at most two decimals and no zeros at its end
    char s[32];
    explicit Short(double v) {
        std::snprintf(s, sizeof s, "%.2f", v + 5e-7);        // a 5 behind them rounds up: 1.125 is 1.13, also when it is stored as 1.1249999
        char* end = s + std::strlen(s);
        while (end[-1] == '0') *--end = 0;
        if (end[-1] == '.') end[-1] = 0;
    }
};

void StateLine(char* to, int size, bool ja) {    // what the mod does right now
    const auto n = static_cast<std::size_t>(size);
    const auto say = [&](const char* en, const char* japanese) { std::snprintf(to, n, "%s", ja ? japanese : en); };
    const int row = RowOf(gType);
    switch (gState) {
    case State::On: {
        if (row < 0) return say("Working.", "働いています。");
        const Short x(FactorOf(gType));
        const bool ranged = IsRanged(gType);
        if (ja) std::snprintf(to, n, "いまの武器は%s：%s %s 倍。", kNames[row].ja, ranged ? "クリティカル距離" : "届く距離", x.s);
        else std::snprintf(to, n, "You hold the %s: %s x%s.", kNames[row].en, ranged ? "critical distance" : "reach", x.s);
        return;
    }
    case State::Waiting: return say("Waiting for your hunter.", "ハンターが出るのを待っています。");
    case State::NoWeapon: return say("Waiting for your weapon.", "武器が出るのを待っています。");
    case State::Disabled: return say("Off. All weapons are as in the game.", "切ってあります。どの武器もゲームのままです。");
    case State::SnsLeft:
        if (!gSnsThere)
            return say("SnS Long Reach is gone. This mod takes over in a few seconds.",
                       "「片手剣のリーチを伸ばす」がなくなりました。数秒で、この MOD に切り替わります。");
        return say("Your Sword & Shield is left to the mod SnS Long Reach, which is installed. This mod shows no aura for it either. For this mod's "
                   "reach and aura, close the game and remove SnS Long Reach.",
                   "片手剣は、入っている MOD「片手剣のリーチを伸ばす」に任せているので、オーラも出ません。"
                   "この MOD のリーチとオーラを使うには、ゲームを閉じて、そちらを外してください。");
    case State::MeleeStuck: return say("This weapon is not longer right now.", "いまは、この武器の届く距離は変わっていません。");
    case State::ShotsOff: return say("This weapon is as in the game.", "この武器は、ゲームのままです。");
    }
}

const char* Say(const Ui& ui, const char* en, const char* ja) { return ui.ja ? ja : en; }

void DrawWarning(const Ui& ui) {                 // a part that could not start
    if (gShotsOff) ui.warn(Say(ui, "Bow and bowguns are not changed. LongReach.log says why.", "弓とボウガンは変えていません。わけは LongReach.log に出ています。"));
    else if (gReticleOff)
        ui.warn(Say(ui, "The critical distance is longer, but the reticle still shows the old one.", "クリティカル距離は伸びていますが、照準の表示はゲームのままです。"));
    else if (OwnRecord()->overlayError.load(std::memory_order_relaxed))
        ui.warn(Say(ui, "The aura stopped with an error. Restart the game to see it again.", "オーラはエラーで止まりました。ゲームを起動し直すと、また出ます。"));
}

void DrawColor(const Ui& ui) {
    static constexpr UiColor kEn[] = {{Rgba(60, 170, 255), "Blue"}, {Rgba(150, 90, 255), "Purple"}, {Rgba(255, 60, 60), "Red"},
                                      {Rgba(255, 150, 40), "Orange"}, {Rgba(255, 215, 80), "Gold"}, {Rgba(70, 230, 120), "Green"},
                                      {Rgba(240, 245, 255), "White"}};
    static constexpr UiColor kJa[] = {{kEn[0].color, "青"}, {kEn[1].color, "紫"}, {kEn[2].color, "赤"}, {kEn[3].color, "オレンジ"},
                                      {kEn[4].color, "金"}, {kEn[5].color, "緑"}, {kEn[6].color, "白"}};
    u32 color = Rgba(gSettings[kRed].I(), gSettings[kGreen].I(), gSettings[kBlue].I());
    const bool usable = gSettings[kAura].On();
    if (!ui.color("colour", Say(ui, "Aura colour", "オーラの色"), &color, ui.ja ? kJa : kEn, static_cast<int>(std::size(kEn)), nullptr, usable)) return;
    gSettings[kRed].value = color & 255;
    gSettings[kGreen].value = color >> 8 & 255;
    gSettings[kBlue].value = color >> 16 & 255;
    SettingChanged();
}

void DrawWhen(const Ui& ui) {
    const char* const* const names = ui.ja ? kWhenJa : kWhenEn;
    for (int i = 0; i < 2; ++i) {
        if (i) ui.sameLineIfFits(ui.boxWidth(names[i], nullptr));
        if (!ui.pick(i ? "attacking" : "drawn", names[i], gSettings[kWhen].I() == i, nullptr, gSettings[kAura].On())) continue;
        gSettings[kWhen].value = i;
        SettingChanged();
    }
}

void DrawOwn(const Ui& ui) {
    constexpr double kFollow = 0.8;              // the left end of a slider: no value of its own
    ui.note(Say(ui, "A value of its own for single weapons. All the way to the left, a weapon follows the sliders at the top.",
                "武器ごとに変えたいときの設定です。左の端にすると、上の設定と同じになります。"));
    for (int i = 0; i < kWeapons; ++i) {
        double &own = gSettings[kOwn + i].value, at = own > 0 ? own : kFollow;
        char id[8], text[80];
        std::snprintf(id, sizeof id, "w%d", kNames[i].type);
        const Short x(FactorOf(kNames[i].type));
        if (ui.ja) std::snprintf(text, sizeof text, "上と同じ、%s 倍", x.s);
        else std::snprintf(text, sizeof text, "as above, x%s", x.s);
        const char* const format = own > 0 ? Say(ui, "x%.3g", "%.3g 倍") : text;
        if (!ui.slider(id, Say(ui, kNames[i].en, kNames[i].ja), &at, kFollow, 3, 0.1, format, nullptr, nullptr, true)) continue;
        own = at < 0.95 ? 0 : std::round(at * 10) / 10;
        SettingChanged();
    }
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "LongReach", .version = MOD_VERSION, .splDll = "LongReach.dll",
    .titleEn = "Long Reach with Any Color Aura", .titleJa = "全武器のリーチと好きな色のオーラ",
    .aboutEn = "All 14 weapons reach farther, and an aura shows the longer part.",
    .aboutJa = "全 14 武器が遠くまで届きます。伸びたぶんは、オーラで光ります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
