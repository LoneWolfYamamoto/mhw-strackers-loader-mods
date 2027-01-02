// Hunt in First Person (HuntInFirstPerson), the version for Stracker's Loader.
//
// Shows the game from the hunter's own eyes. F7 switches between first and third person.
//
// How: the game's camera system has one function that turns the hunter's camera into the picture, once per frame (sMhCamera::move,
// exe+0x1AC42F0). Right before it runs, this mod writes a place at the hunter's head and the matching target into that camera; right after it the
// game's own values are put back. So only the picture is first person: aiming, the HUD and everything else that reads the camera keep the
// third-person values.
//
// What would block the view is hidden with the game's own values: the transparency of face, helm, hair, arm, waist and leg armor, and the display
// bits of the hunter's own mesh (the chest armor). Two pairs of numbers of the scene switch the see-through effect off and raise the draw distance.
// Every value is kept and put back when first person ends, and only into an object that the hunter still uses.
//
// First person pauses by itself while the game uses another camera: cutscenes, riding, the clutch claw, being grabbed, fishing, talking, the photo
// camera and changes of the area.
//
// Everything that the camera call reads or writes goes through the safe functions of the base, and every object is looked up again in every frame and
// compared with the class it should have. A wrong address leaves the game's own camera for that frame.
#include "../../base/lwy_game.h"
#include "../../base/lwy_shared.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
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

// ---------- the settings ----------
void ShowState(char* to, int size, bool ja);
const char* ZoomStays(bool ja);
const char* NoShoulders(bool ja);
const char* NoSheathed(bool ja);
char gAimText[512] = "0:90", gBlockedText[1024] = "147, 163, 68, 311, 312, 130, 240, 249, 250, 251";
const char* const kBodyEn[] = {"Weapon only", "Arms and weapon", "Everything", "Nothing", nullptr};
const char* const kBodyJa[] = {"武器だけ", "腕と武器", "全部", "何も見せない", nullptr};
constexpr double kMostDrawDistance = 1.5;

Setting gSettings[] = {
    // the box at the top of the page: only the view of this moment, never in the file
    {.section = "Now", .key = "Enabled", .flags = kMenuOnly, .en = "First person now", .ja = "いま一人称にする",
     .helpEn = "Only for now. \"Start in first person\" decides how the game starts.",
     .helpJa = "いまの見え方だけを変えます。ゲームを始めたときの見え方は「初めから一人称にする」で決めます。"},
    {.section = "Now", .key = "State", .kind = Kind::Status, .status = ShowState},

    {.section = "Now", .key = "AtStart", .flags = kMenuOnly | kKeep, .en = "Start in first person", .ja = "初めから一人称にする",
     .helpEn = "The game starts in first person.", .helpJa = "ゲームを始めたときから一人称にします。"},
    {.section = "Settings", .key = "Enabled", .flags = kIniOnly, .en = "Start in first person", .helpEn = "The game starts in first person."},
    {.section = "Settings", .key = "ToggleKey", .kind = Kind::Key, .flags = kIniOnly, .value = VK_F7, .en = "Key that switches the view",
     .helpEn = "For example F7, Ctrl+Home or NumPad5. Empty = no key."},

    {.section = "View", .kind = Kind::Heading},
    {.section = "View", .key = "Fov", .kind = Kind::Float, .value = 90, .low = 29, .high = 110, .step = 1, .en = "Field of view", .ja = "視野の広さ",
     .formatEn = "%.0f deg", .formatJa = "%.0f 度", .lowEn = "the game's own", .lowJa = "ゲームのまま",
     .iniHelp = "Up and down, in degrees. 29 is the game's own."},
    {.section = "View", .key = "EyeUp", .kind = Kind::Float, .value = 30, .low = -20, .high = 40, .step = 1, .en = "Eye height", .ja = "目の高さ",
     .formatEn = "%.0f cm", .formatJa = "%.0f cm"},
    {.section = "View", .key = "EyeForward", .kind = Kind::Float, .value = -15, .low = -60, .high = 40, .step = 1, .en = "Eye forward", .ja = "目の前後",
     .helpEn = "Below 0 the eye is behind the head, so you see more of your arms and weapon.",
     .helpJa = "0 より小さいと頭のうしろになり、腕と武器がよく見えます。", .formatEn = "%.0f cm", .formatJa = "%.0f cm"},
    {.section = "View", .key = "NoZoom", .flags = kMenuOnly, .value = 1, .en = "No zoom while aiming", .ja = "狙っても拡大しない",
     .helpEn = "Works only with a field of view set above. Bows, Bowguns, Gunlances and Insect Glaives keep the zoom of their own aim.",
     .helpJa = "上で視野の広さを決めているときだけ効きます。弓、ボウガン、ガンランス、操虫棍は、武器ごとの狙うときの拡大が残ります。",
     .grey = ZoomStays},
    {.section = "View", .key = "NoZoomWhenDrawn", .flags = kIniOnly, .value = 1, .en = "No zoom while aiming, weapon drawn",
     .helpEn = "Needs Fov 30 or more. Bows, Bowguns, Gunlances and Insect Glaives keep the zoom of their own aim."},
    {.section = "View", .key = "NoZoomWhenSheathed", .flags = kIniOnly, .value = 1, .en = "No zoom while aiming, weapon sheathed",
     .helpEn = "The aim of the slinger. Needs Fov 30 or more."},

    {.section = "Hide", .kind = Kind::Heading},
    {.section = "Hide", .key = "Body", .kind = Kind::Choice, .flags = kMenuOnly, .en = "What you see of yourself", .ja = "自分の見え方",
     .helpEn = "Your head is always hidden, because it would block the view.\n"
               "With a mantle or a full-body costume, \"Arms and weapon\" shows the body too.",
     .helpJa = "頭は、目の前をふさぐので、いつも隠します。\n装衣や全身の衣装を着ていると、「腕と武器」では体も見えます。",
     .choicesEn = kBodyEn, .choicesJa = kBodyJa},
    {.section = "Hide", .key = "HideHead", .flags = kIniOnly | kReset, .value = 1, .en = "Hide the head", .helpEn = "Face, helm and hair."},
    {.section = "Hide", .key = "HideUpperBody", .flags = kIniOnly | kReset, .value = 1, .en = "Hide the upper body",
     .helpEn = "The chest armor. The arms stay. Does nothing with a mantle or a full-body costume, because the arms are part of those."},
    {.section = "Hide", .key = "HideAllButWeapon", .flags = kIniOnly | kReset, .value = 1,
     .en = "Hide everything but the weapon and the arms",
     .helpEn = "Whatever the two above say. With a mantle or a full-body costume the body stays too, unless HideArms is on."},
    {.section = "Hide", .key = "HideArms", .flags = kIniOnly | kReset, .value = 1, .en = "Hide the arms",
     .helpEn = "Only together with HideAllButWeapon."},
    {.section = "Hide", .key = "HideBody", .flags = kIniOnly | kReset, .en = "Hide the whole hunter", .helpEn = "The weapons too."},
    {.section = "Hide", .key = "HideSheathedWeapon", .en = "Hide the weapon while sheathed", .ja = "しまった武器を隠す",
     .helpEn = "Works with \"Weapon only\". The weapon is shown again when you draw it.",
     .helpJa = "「武器だけ」のときに効きます。武器を抜くと、また見えます。",
     .iniHelp = "Works while only the weapon is shown: HideAllButWeapon=1, HideArms=1 and HideBody=0.", .grey = NoSheathed},

    {.section = "View", .key = "SmoothingPercent", .kind = Kind::Float, .flags = kMenuOnly | kAdvanced, .value = 95, .low = 0, .high = 95, .step = 1,
     .en = "Smoothing", .ja = "揺れをならす", .helpEn = "Takes out the shaking of the head.", .helpJa = "頭の揺れを抑えます。",
     .formatEn = "%.0f %%", .formatJa = "%.0f %%"},
    {.section = "View", .key = "Smoothing", .kind = Kind::Float, .flags = kIniOnly, .value = 0.95, .low = 0, .high = 0.95, .step = 0.01,
     .en = "Smoothing", .helpEn = "Takes out the shaking of the head. 0 = the eye follows every movement of the head."},
    {.section = "View", .key = "TumblePercent", .kind = Kind::Float, .flags = kMenuOnly | kAdvanced, .value = 0, .low = 0, .high = 100, .step = 1,
     .en = "Turn with the head", .ja = "頭と一緒に回す", .helpEn = "In rolls and falls the view turns with your head. This can make you feel sick.",
     .helpJa = "回避や転倒で、頭と一緒に視点が回ります。酔いやすくなります。", .formatEn = "%.0f %%", .formatJa = "%.0f %%",
     .lowEn = "off", .lowJa = "しない"},
    {.section = "View", .key = "HeadTumbleFollow", .kind = Kind::Float, .flags = kIniOnly, .value = 0, .low = 0, .high = 1, .step = 0.01,
     .en = "Turn with the head",
     .helpEn = "In rolls and falls the view turns with your head by this share. 0 = not at all. This can make you feel sick."},
    {.section = "View", .key = "NearClip", .kind = Kind::Float, .flags = kAdvanced, .value = 0, .low = 0, .high = 60, .step = 1,
     .en = "Hide what is nearer than", .ja = "近い物を描かない", .helpEn = "Off leaves the game's own 16 cm.",
     .helpJa = "「しない」なら、ゲームのままの 16 cm です。", .formatEn = "%.0f cm", .formatJa = "%.0f cm", .lowEn = "off", .lowJa = "しない",
     .iniHelp = "0 leaves the game's own 16 cm."},
    {.section = "View", .key = "DrawDistanceScale", .kind = Kind::Float, .flags = kAdvanced, .value = 1, .low = 1, .high = kMostDrawDistance,
     .step = 0.1, .en = "Draw distance", .ja = "遠くまで描く", .helpEn = "Above x1 the game may run slower.", .helpJa = "1 より上げると、動きが重くなることがあります。",
     .formatEn = "x%.3g", .formatJa = "x%.3g"},
    {.section = "View", .key = "NoSeeThrough", .flags = kAdvanced, .value = 1, .en = "Keep near things solid", .ja = "近くの物を透けさせない",
     .helpEn = "The game makes things close to the camera see-through.", .helpJa = "ゲームは、カメラに近い物を透けさせます。"},
    {.section = "Hide", .key = "KeepShoulders", .flags = kAdvanced, .en = "Keep the shoulders", .ja = "肩を残す",
     .helpEn = "Experimental, for \"Arms and weapon\". Not every armor can do it.",
     .helpJa = "試しの機能で、「腕と武器」のときに効きます。できない防具もあります。",
     .iniHelp = "Experimental. Works while the arms are shown and the upper body is hidden, e.g. HideAllButWeapon=1 and HideArms=0. "
                "Not every armor can do it.", .grey = NoShoulders},
    {.section = "Hide", .key = "KeepShouldersSharedWrite", .flags = kIniOnly, .en = "Keep the shoulders with more armors",
     .helpEn = "Experimental: KeepShoulders then changes the loaded model of the chest armor while first person is on. "
               "Other hunters can wear the same one."},
    {.section = "View", .key = "LodFovCompensation", .flags = kIniOnly, .en = "Detail of far things at a wide field of view",
     .helpEn = "They keep more of the detail that they have at the game's own field of view. Together with DrawDistanceScale at most x1.5."},

    {.section = "Cameras", .key = "OffInSpecialCameras", .flags = kIniOnly, .value = 1, .en = "Third person in special cameras",
     .helpEn = "While riding, on the clutch claw, grabbed, fishing, using a ballista and so on."},
    {.section = "Cameras", .key = "OnlyBasicCamera", .flags = kIniOnly, .value = 1, .en = "Third person with the riding and the talking camera"},
    {.section = "Cameras", .key = "AlignWhenAiming", .flags = kIniOnly, .value = 1, .en = "Eye on the aim line",
     .helpEn = "While aiming, so that shots go to the middle of the screen."},
    {.section = "Cameras", .key = "AimCameraSettings", .kind = Kind::Text, .flags = kIniOnly, .en = "Cameras that count as aiming",
     .helpEn = "table:number, with commas between them. Do not change.", .text = gAimText, .textSize = sizeof gAimText},
    {.section = "Cameras", .key = "BlockedCameraSettings", .kind = Kind::Text, .flags = kIniOnly, .en = "Cameras that stay in third person",
     .helpEn = "Numbers of the basic table, with commas between them. Do not change.", .text = gBlockedText, .textSize = sizeof gBlockedText},

    {.section = "Settings", .key = "MarkKey", .kind = Kind::Key, .flags = kIniOnly, .en = "Key that writes a numbered line into the log",
     .helpEn = "Only with WriteLog=1. Empty = no key."},
};
enum {
    kNow, kState, kStartRow, kAtStart, kToggleKey,
    kViewGap, kFov, kEyeUp, kEyeForward, kNoZoom, kNoZoomDrawn, kNoZoomSheathed,
    kHideGap, kBody, kHideHead, kHideUpperBody, kHideAllButWeapon, kHideArms, kHideBody, kHideSheathed,
    kSmoothingPercent, kSmoothing, kTumblePercent, kTumble, kNearClip, kDrawDistance, kNoSeeThrough, kKeepShoulders, kSharedWrite, kLodFov,
    kOffInSpecial, kOnlyBasic, kAlign, kAimCameras, kBlockedCameras, kMarkKey, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

// What the camera call works with: a copy, so that a change in the middle of a call is not seen by halves.
struct Camera { int table, number; };
struct Options {
    float fov, eyeUp, eyeForward, smoothing, tumble, nearClip, drawDistance;
    bool noZoomDrawn, noZoomSheathed, noSeeThrough, lodFov, offInSpecial, onlyBasic, align;
    bool hideHead, hideUpperBody, hideAllButWeapon, hideArms, hideBody, hideSheathed, keepShoulders, sharedWrite;
    Camera aim[128];
    int blocked[512], aimCount, blockedCount;
};
Options gOptions;
SRWLOCK gOptionsLock = SRWLOCK_INIT;
std::atomic<bool> gOn;                           // first person now, as far as the game allows it

// ---------- why nothing is done ----------
enum Off : int { Works, OtherHook, OtherCode, NoHook };
constexpr struct { const char *en, *ja; } kOffText[] = {
    {"", ""},
    {"another mod already uses the same camera function of the game. Keep only one of the two and restart the game",
     "ほかの MOD が、ゲームの同じカメラの部分を使っています。どちらか片方だけを入れて、ゲームを起動し直してください"},
    {"the game's camera function is not the expected one", "ゲームのカメラの中身が、思っていたものと違います"},
    {"the camera hook could not be set", "ゲームのカメラにつなげませんでした"},
};
std::atomic<int> gOff{Works};

// ---------- the log ----------
// The camera call must not wait for a file: it puts its lines here, and tick() writes them. One writer at a time (gBusy).
struct Line { bool always; char text[420]; };
Line gLines[64];
std::atomic<u32> gLinesIn, gLinesOut;
std::atomic<int> gLinesLost;
double gLinesFrom;
int gLinesNow;

bool Logging() { return gDetail.load(std::memory_order_relaxed); }

__attribute__((format(printf, 2, 0))) void PutLine(bool always, const char* format, va_list args) {
    const double now = Seconds();
    if (now >= gLinesFrom + 10) {
        gLinesFrom = now;
        gLinesNow = 0;
    }
    const u32 at = gLinesIn.load(std::memory_order_relaxed);
    if ((!always && ++gLinesNow > 60) || at - gLinesOut.load(std::memory_order_acquire) >= std::size(gLines)) {
        gLinesLost.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    Line& line = gLines[at % std::size(gLines)];
    line.always = always;
    std::vsnprintf(line.text, sizeof line.text, format, args);
    gLinesIn.store(at + 1, std::memory_order_release);
}

__attribute__((format(printf, 1, 2))) void Say(const char* format, ...) {        // for the camera call, only while the log is on
    if (!Logging()) return;
    va_list args;
    va_start(args, format);
    PutLine(false, format, args);
    va_end(args);
}

__attribute__((format(printf, 1, 2))) void SayAlways(const char* format, ...) {
    va_list args;
    va_start(args, format);
    PutLine(true, format, args);
    va_end(args);
}

void WriteLines() {
    u32 at = gLinesOut.load(std::memory_order_relaxed);
    while (at != gLinesIn.load(std::memory_order_acquire)) {
        const Line& line = gLines[at % std::size(gLines)];
        if (line.always) Log("%s", line.text);
        else Detail("%s", line.text);
        gLinesOut.store(++at, std::memory_order_release);
    }
    if (const int lost = gLinesLost.exchange(0, std::memory_order_relaxed)) Detail("(%d lines left out)", lost);
}

struct Counts {
    std::atomic<int> firstPerson, runs, backAsSaved, backDifferent, hidden, shown, given, setAgain, broken, farEye;
    std::atomic<float> farEyeMost;
} gCount;
void Add(std::atomic<int>& n) { n.fetch_add(1, std::memory_order_relaxed); }

// ---------- places in the game ----------
constexpr u64 kMove = 0x1AC42F0;                                 // sMhCamera::move, entry 6 of its method table
constexpr int kMoveEntry = 6, kMoveCut = 7;
constexpr u8 kMoveCode[] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x20, 0x55, 0x48, 0x8D, 0x68, 0xB8, 0x48, 0x81, 0xEC, 0x40, 0x01,
                            0x00, 0x00, 0x48, 0x89, 0x70, 0x08, 0x48, 0x8B, 0xD9, 0x48, 0x89, 0x78, 0x10, 0x4C, 0x89, 0x70, 0x18,
                            0x0F, 0x29, 0x70, 0xE8, 0xE8, 0x45, 0xA8, 0x7C, 0x00, 0x48, 0x8B, 0x8B, 0xB0, 0x1D, 0x00, 0x00};
constexpr int kMoveCall = 39;                                    // these 4 bytes say how far away a called function is: they do not matter
constexpr u64 kExeSize = 0x55D3000;
constexpr u64 kSpecialBodies = 0x33DC3E0;                        // 10 lists of the numbers of full-body costumes, 0x18 bytes each
constexpr u64 kSMhCamera = 0x33F82A8, kUMhCamera = 0x3497340, kUPlayer = 0x34A6D18, kArmorControl = 0x324A830, kFacialModel = 0x3451520,
              kPlayerFace = 0x34A7868, kArmorPart = 0x34A7560, kSMhScene = 0x33FC880, kRModel = 0x3507A18;      // method tables

namespace view { constexpr int kCamera = 0x58, kActive = 0x70, kNow = 0xF0, kBefore = 0x170, kSize = 0x80; }       // sMhCamera, viewport 0.
                                                                 // At kNow the view and the projection matrix, at kBefore those of the last frame
namespace cam {                                                  // uMhCamera
constexpr int kNear = 0x13C, kFov = 0x144, kPlace = 0x150, kOwner = 0x250, kTable = 0x138C, kNumber = 0x13BC;
}
namespace hunter {                                               // uPlayer
constexpr int kParent = 0x138, kPosition = 0x160, kTurn = 0x170, kModel = 0x2A0, kGroups = 0x2D0, kJointCount = 0x4A0, kJoints = 0x4A8,
              kJointMap = 0x4B0, kDemo = 0x561, kCamera = 0x7690, kDrawn = 0x76A8, kWeapon = 0x76B0, kFlags = 0x8938, kFlags2 = 0x893C,
              kFlagsKeep = 0x8968, kSpecialCamera = 0x12623, kArmor = 0x126C8, kBodyReal = 0x13740, kBodyLayered = 0x13758;
constexpr u32 kAimMode = 0x8, kHideAll = 0x10;                   // bits of kFlags2 and kFlags
}
namespace joint { constexpr int kSize = 0xC0, kWorld = 0x20, kId = 0xA0, kParent = 0xA4, kRoot = 0, kHead = 4; }
namespace armor {                                                // the hunter's armor control
constexpr int kState = 0x5C, kOwner = 0x60, kHelm = 0x70, kBody = 0xF0, kArm = 0x170, kWaist = 0x1F0, kLeg = 0x270, kHair = 0x370, kFace = 0x3F0,
              kMantle = 0x570, kMantleOn = 0x571;
constexpr int kPartIndex = 0x544, kPartParent = 0x548, kPartAlpha = 0xA10, kFaceOwner = 0x998, kFaceAlpha = 0xEC4;
}
namespace scene { constexpr int kLodDistance = 0x234, kLodSize = 0x24C, kSeeThrough = 0xE948; }
enum { kBasicTable, kWeaponTable, kRideTable, kTalkTable };

bool IsOf(u64 object, u64 table) {
    u64 t;
    return Read(object, t) && t == Exe() + table;
}
bool Alive(u64 unit) {
    u8 state;
    return Read(unit + 0xC, state) && (state & 0xE);
}
template <class T> T Get(u64 address, T otherwise = {}) {
    T v;
    return Read(address, v) ? v : otherwise;
}

// ---------- numbers ----------
struct Vec {
    float x, y, z;
    Vec operator+(Vec o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(Vec o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator-() const { return {0 - x, 0 - y, 0 - z}; }
    Vec operator*(float f) const { return {x * f, y * f, z * f}; }
    Vec operator/(float f) const { return {x / f, y / f, z / f}; }
};
struct Quat {
    float x, y, z, w;
    Quat operator+(Quat o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    Quat operator-() const { return {0 - x, 0 - y, 0 - z, 0 - w}; }
    Quat operator*(float f) const { return {x * f, y * f, z * f, w * f}; }
};
struct Matrix {                                  // rows; a point is a row in front of it
    float m[4][4];
    Vec Row(int i) const { return {m[i][0], m[i][1], m[i][2]}; }
};
constexpr float kPi = 3.14159274f, kNotANumber = std::numeric_limits<float>::quiet_NaN();
constexpr Quat kUpright{0, 0, 0, 1};

bool Finite(float f) { return std::isfinite(f); }
bool Finite(Vec v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }
bool Finite(Quat q) { return Finite(q.x) && Finite(q.y) && Finite(q.z) && Finite(q.w); }
bool Finite(const Matrix& m) {
    for (const auto& row : m.m) for (float f : row) if (!Finite(f)) return false;
    return true;
}
float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Dot(Quat a, Quat b) { return (a.x * b.x + a.y * b.y) + (a.z * b.z + a.w * b.w); }
float Length(Vec v) { return std::sqrt(Dot(v, v)); }
Vec Cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec Normal(Vec v) { return v / Length(v); }
Quat Normal(Quat q) {
    const float l = std::sqrt(Dot(q, q));
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}
Quat Around(Vec axis, float angle) {
    const float half = angle * 0.5f, s = std::sin(half);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(half)};
}
Vec Turned(Vec v, Quat q) {
    const float x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z;
    const float wx = q.w * x2, wy = q.w * y2, wz = q.w * z2, xx = q.x * x2, xy = q.x * y2, xz = q.x * z2, yy = q.y * y2, yz = q.y * z2, zz = q.z * z2;
    return {v.x * (1.0f - yy - zz) + v.y * (xy - wz) + v.z * (xz + wy), v.x * (xy + wz) + v.y * (1.0f - xx - zz) + v.z * (yz - wx),
            v.x * (xz - wy) + v.y * (yz + wx) + v.z * (1.0f - xx - yy)};
}
Vec Through(Vec v, const Matrix& m) {
    float r[3];
    for (int i = 0; i < 3; ++i) r[i] = m.m[0][i] * v.x + m.m[1][i] * v.y + m.m[2][i] * v.z + m.m[3][i];
    return {r[0], r[1], r[2]};
}
Matrix Product(const Matrix& a, const Matrix& b) {
    Matrix r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r.m[i][j] = b.m[0][j] * a.m[i][0] + b.m[1][j] * a.m[i][1] + b.m[2][j] * a.m[i][2] + b.m[3][j] * a.m[i][3];
    return r;
}
// The inverse from the determinants of the 2x2 parts. false when there is none.
bool Invert(const Matrix& of, Matrix& to) {
    const auto& m = of.m;
    const auto two = [&](int a, int b, int i, int j) { return m[a][i] * m[b][j] - m[b][i] * m[a][j]; };
    const float pairs[2][4] = {{two(0, 2, 2, 3), two(0, 3, 2, 3), two(1, 2, 2, 3), two(1, 3, 2, 3)},
                               {two(0, 2, 0, 1), two(0, 3, 0, 1), two(1, 2, 0, 1), two(1, 3, 0, 1)}};
    const float rest[2][2] = {{two(0, 1, 2, 3), two(2, 3, 2, 3)}, {two(0, 1, 0, 1), two(2, 3, 0, 1)}};
    constexpr int kColumn[4] = {1, 0, 3, 2};
    for (int i = 0; i < 4; ++i) {
        const auto r = [&](int row) { return m[row][kColumn[i]]; };
        const float *p = pairs[i / 2], *q = rest[i / 2];
        if (i % 2 == 0) {
            to.m[i][0] = r(1) * q[1] - r(2) * p[3] + r(3) * p[2];
            to.m[i][1] = r(2) * p[1] - r(3) * p[0] - r(0) * q[1];
            to.m[i][2] = r(0) * p[3] - r(1) * p[1] + r(3) * q[0];
            to.m[i][3] = r(1) * p[0] - r(2) * q[0] - r(0) * p[2];
        } else {
            to.m[i][0] = r(2) * p[3] - r(3) * p[2] - r(1) * q[1];
            to.m[i][1] = r(0) * q[1] - r(2) * p[1] + r(3) * p[0];
            to.m[i][2] = r(1) * p[1] - r(3) * q[0] - r(0) * p[3];
            to.m[i][3] = r(0) * p[2] - r(1) * p[0] + r(2) * q[0];
        }
    }
    const float whole = (to.m[0][0] * m[0][0] + to.m[0][1] * m[1][0]) + (to.m[0][2] * m[2][0] + to.m[0][3] * m[3][0]);
    if (whole == 0) return false;
    const float one = 1.0f / whole;
    for (auto& row : to.m) for (float& f : row) f *= one;
    return true;
}

// The display bits of a unit: one for each of the 512 groups that the parts of its model belong to.
struct Bits {
    u32 w[16];
    bool Has(int g) const { return (w[g >> 5] >> (g & 31)) & 1; }
    void Set(int g) { w[g >> 5] |= 1u << (g & 31); }
    int Count() const {
        int n = 0;
        for (u32 v : w) n += __builtin_popcount(v);
        return n;
    }
    bool operator==(const Bits& o) const { return !std::memcmp(w, o.w, sizeof w); }
};
constexpr u32 kBodyTypeBits = 0xC0000000, kMantleBits = 0x1F;    // of the first word: the game changes them itself
constexpr Bits OfGroups(std::initializer_list<int> groups) {
    Bits b{};
    for (int g : groups) b.w[g >> 5] |= 1u << (g & 31);
    return b;
}
bool ReadGroups(u64 player, Bits& to) { return Read(player + hunter::kGroups, to); }
bool WriteGroups(u64 player, const Bits& from) { return Write(player + hunter::kGroups, from); }
// Nothing set but the bits that the game writes again in every frame (15, 30, 31): something has hidden the whole body before.
bool OnlyGameBits(const Bits& b) {
    bool only = (b.w[0] & ~0xC0008000u) == 0;
    for (int i = 1; i < 16; ++i) only = only && !b.w[i];
    return only;
}

// ---------- the hunter ----------
int gSlot = -1;
u64 HunterIn(u64 list, u64 own, int i) {
    struct { u64 id; i32 used[2]; u64 unit; } place;
    if (!Read(list + 0x48 + static_cast<u64>(i) * 0x740, place)) return 0;
    if ((place.used[0] < 0 && place.used[1] < 0) || place.id != own) return 0;
    return Plausible(place.unit) && Alive(place.unit) && IsOf(place.unit, kUPlayer) ? place.unit : 0;
}
u64 FindHunter() {
    u64 own;
    const u64 list = Ptr(Exe() + kPlayerPtr);
    if (!list || !Read(list + 0xAE40, own)) return 0;
    if (gSlot >= 0)
        if (const u64 unit = HunterIn(list, own, gSlot)) return unit;
    for (int i = 0; i < 24; ++i)
        if (const u64 unit = HunterIn(list, own, i)) {
            gSlot = i;
            return unit;
        }
    return 0;
}

u64 ArmorOf(u64 player) {
    const u64 control = Ptr(player + hunter::kArmor);
    return control && IsOf(control, kArmorControl) && Get<u64>(control + armor::kOwner) == player ? control : 0;
}

int KindOfWeapon(u64 player) {                   // -1 = not known
    const u64 weapon = Ptr(player + hunter::kWeapon);
    return weapon && Alive(weapon) ? Get<i32>(weapon + 0x9F8, -1) : -1;
}

bool ReadJoint(u64 model, int id, Matrix& world) {
    u32 count, number;
    u8 at;
    if (!Read(model + hunter::kJointCount, count) || count == 0 || count > 255) return false;
    const u64 joints = Ptr(model + hunter::kJoints), map = Ptr(model + hunter::kJointMap);
    if (!joints || !map || !Read(map + static_cast<u64>(id), at) || at == 0xFF || at >= count) return false;
    const u64 place = joints + static_cast<u64>(at) * joint::kSize;
    return Read(place + joint::kId, number) && number == static_cast<u32>(id) && Read(place + joint::kWorld, world);
}

// ---------- what the camera call keeps from frame to frame ----------
// All of it belongs to the one camera call that runs (gBusy). tick() only looks at the atomic ones.
std::atomic<bool> gReady, gStopping;
std::atomic<int> gBusy;
std::atomic<double> gTickAt{-10};
i64 gFrame, gRunStart;
u64 gPlayer;                                     // the hunter found in this call, 0 = none
bool gShown, gArmed, gHideNow;                   // the frame before was first person; it only hid the head; hide in this frame
double gFrameAt, gNoArmingUntil;

std::atomic<const char*> gState{""};             // why first person is off right now; "on" = it is not
std::atomic<int> gStateNumber;
double gStateSince;

// ---------- hiding: transparency ----------
// Face +0xEC4, helm, hair and the armor parts +0xA10. The helm and the hair hang on the face, so the face alone would hide all three; the other two
// are written too, as the game's own head fade does. The part's alpha is the one of its parent times this value.
struct Hidden {
    const char* name;
    int offset;
    u64 object;                                  // the model whose value this mod has set to 0; 0 = none
    float saved;
};
struct Group {
    const char* name;
    Hidden part[3];
    u64 player;
    bool lost;                                   // a model was not found, tried again in the next frames
    bool Pending() const { return part[0].object || part[1].object || part[2].object; }
};
Group gHead{"head", {{"face", armor::kFaceAlpha, 0, 1}, {"helm", armor::kPartAlpha, 0, 1}, {"hair", armor::kPartAlpha, 0, 1}}, 0, false};
Group gLimbs{"arms, waist and legs", {{"arm armor", armor::kPartAlpha, 0, 1}, {"waist armor", armor::kPartAlpha, 0, 1},
                                      {"leg armor", armor::kPartAlpha, 0, 1}}, 0, false};

u64 ArmorPart(u64 control, int place, int index, u64 parent) {
    const u64 part = Ptr(control + static_cast<u64>(place));
    return part && Alive(part) && IsOf(part, kArmorPart) && Get<i32>(part + armor::kPartIndex, -1) == index &&
           Get<u64>(part + armor::kPartParent) == parent ? part : 0;
}

// The three models of a group, 0 for one that is not there or is not what it should be.
void FindModels(const Group& g, u64 player, u64 (&to)[3]) {
    to[0] = to[1] = to[2] = 0;
    const u64 control = player ? ArmorOf(player) : 0;
    if (!control) return;
    if (&g == &gLimbs) {
        to[0] = ArmorPart(control, armor::kArm, 2, player);
        to[1] = ArmorPart(control, armor::kWaist, 3, player);
        to[2] = ArmorPart(control, armor::kLeg, 4, player);
        return;
    }
    const u64 face = Ptr(control + armor::kFace);
    if (!face || !Alive(face) || !(IsOf(face, kFacialModel) || IsOf(face, kPlayerFace)) || Get<u64>(face + armor::kFaceOwner) != player) return;
    to[0] = face;
    to[1] = ArmorPart(control, armor::kHelm, 0, face);
    to[2] = ArmorPart(control, armor::kHair, 6, face);
}

void HideOne(Group& g, Hidden& h, u64 object, u64 player) {
    if (!object) return;                         // not there now: an old one waits until it is put back or given up
    if (h.object && h.object != object) {        // the new one starts with its normal value, and the old one is not touched any more
        Say("%s: another model now, the old one is left alone", h.name);
        h.object = 0;
        Add(gCount.given);
    }
    const u64 place = object + static_cast<u64>(h.offset);
    float now;
    if (!Read(place, now) || !Finite(now)) return;
    if (h.object) {
        g.lost = false;
        if (now == 0) return;
        h.saved = now;                           // the game wrote its own value meanwhile (its head fade): that one is put back later
        Add(gCount.setAgain);
        Write(place, 0.0f);
        return;
    }
    h.saved = now > 0 ? now : 1.0f;              // 0 here was left by somebody: the game's value is 1
    if (!Write(place, 0.0f)) return;
    h.object = object;
    g.player = player;
    g.lost = false;
    Add(gCount.hidden);
    Say("%s hidden (was %.2f)", h.name, static_cast<double>(h.saved));
}

void ShowOne(Hidden& h, u64 object, const char* why) {
    if (!h.object || !object) return;
    if (object == h.object) {
        const u64 place = object + static_cast<u64>(h.offset);
        float now;
        if (Read(place, now) && now == 0) Write(place, h.saved);
        Add(gCount.shown);
        Say("%s shown again (%s), now %.2f", h.name, why, static_cast<double>(Get(place, kNotANumber)));
    } else {
        Add(gCount.given);
        Say("%s not put back (%s): another model now, it has its normal value", h.name, why);
    }
    h.object = 0;
}

void GiveUp(Group& g) {
    for (Hidden& h : g.part) {
        if (h.object) Add(gCount.given);
        h.object = 0;
    }
    g.lost = false;
}

// Puts the values back, but only into the models that the hunter still uses. One that cannot be found right now is tried again in the next frames; it
// is given up when its place holds another model, when the hunter is another one, or when this is the last chance.
void ShowGroup(Group& g, const char* why, bool last) {
    if (!g.Pending()) return;
    const u64 player = FindHunter();
    if (player && player != g.player) {
        GiveUp(g);
        Say("%s not put back (%s): another hunter now", g.name, why);
        return;
    }
    u64 models[3];
    FindModels(g, player, models);
    for (int i = 0; i < 3; ++i) ShowOne(g.part[i], models[i], why);
    if (!g.Pending()) {
        g.lost = false;
        return;
    }
    if (!g.lost) Say("%s: not found right now (%s), trying again", g.name, why);
    g.lost = true;
    if (!last) return;
    GiveUp(g);
    Say("%s not put back (%s): not found", g.name, why);
}

void HideHead(u64 player) {
    if (gHead.Pending() && gHead.player != player) ShowGroup(gHead, "another hunter", false);
    u64 models[3];
    FindModels(gHead, player, models);
    for (int i = 0; i < 3; ++i) HideOne(gHead, gHead.part[i], models[i], player);
}

void HideLimbs(u64 player, bool arms) {
    if (gLimbs.Pending() && gLimbs.player != player) ShowGroup(gLimbs, "another hunter", false);
    u64 models[3];
    FindModels(gLimbs, player, models);
    if (arms) HideOne(gLimbs, gLimbs.part[0], models[0], player);
    else ShowOne(gLimbs.part[0], models[0], "HideArms off");
    for (int i = 1; i < 3; ++i) HideOne(gLimbs, gLimbs.part[i], models[i], player);
}

// ---------- hiding: the upper body ----------
// The chest armor is not a model of its own but the hunter's mesh. Its display bits are read when the frame is drawn, so zeros written after the
// camera hide it in this frame. The bits stay as they are: the game sets all of them when the model is made and when a mantle ends, and changes a few
// itself (30 and 31 for one body type, the stage of a mantle in 0-4). What the game writes meanwhile is taken into the value that is put back.
struct Torso {
    bool hidden, lost;
    u64 player;
    Bits saved;
    const char* refused;                         // why it is not hidden
} gTorso;

int gSpecial[10][32], gSpecialCount[10];         // the game's lists of full-body costumes
bool gSpecialRead;

int BodyNumber(u64 player) {
    i32 n;
    if (!Read(player + hunter::kBodyLayered, n)) return -1;
    if (n < 0 && !Read(player + hunter::kBodyReal, n)) return -1;
    return n;
}
int CostumeGroup(u64 player) {                   // -1 = no full-body costume
    const int body = BodyNumber(player);
    if (body < 0) return -1;
    if (!gSpecialRead) {
        gSpecialRead = true;
        for (int i = 0; i < 10; ++i) {
            const u64 list = Get<u64>(Exe() + kSpecialBodies + static_cast<u64>(i) * 0x18);
            if (list < Exe() || list >= Exe() + kExeSize) continue;
            int& count = gSpecialCount[i];
            for (i32 n; count < 32 && Read(list + static_cast<u64>(count) * 4, n) && n >= 0;) gSpecial[i][count++] = n;
        }
    }
    for (int i = 0; i < 10; ++i)
        for (int k = 0; k < gSpecialCount[i]; ++k) if (gSpecial[i][k] == body) return i;
    return -1;
}

// Why the upper body may not be hidden now, null = it may. whole: the arms go too, so it does not matter that a mantle or a costume includes them.
const char* BodyRefused(u64 player, bool whole) {
    if (!IsOf(player, kUPlayer) || !Alive(player)) return "hunter not found";
    const u64 control = ArmorOf(player);
    if (!control) return "armor control not found";
    if (Get<u64>(control + armor::kBody) != player) return "the body model is not the hunter";
    if (!(Get<u8>(control + armor::kState) & 1)) return "armor control not ready";
    if (whole) return nullptr;
    if (Get<u8>(control + armor::kMantle, 1) || Get<u8>(control + armor::kMantleOn, 1)) return "a mantle is worn";
    return CostumeGroup(player) >= 0 ? "a full-body costume is worn" : nullptr;
}

// The game writes the stage of a mantle as a whole: bits 0..n set and the rest of 0-4 clear. So any of them in "now" (what the game wrote since the
// bits were cleared) replaces all five.
void TakeMantleStage(u64 player, const Bits& now, Bits& to) {
    const u32 stage = now.w[0] & kMantleBits;
    if (!stage) return;
    const u64 control = ArmorOf(player);
    u8 mantle, on;
    if (control && Read(control + armor::kMantle, mantle) && Read(control + armor::kMantleOn, on) && (mantle | on))
        to.w[0] = (to.w[0] & ~kMantleBits) | stage;
}
void TakeBodyType(const Bits& now, Bits& to) {
    if (const u32 type = now.w[0] & kBodyTypeBits) to.w[0] = (to.w[0] & ~kBodyTypeBits) | type;
}

void ShowTorso(const char* why, bool last) {
    if (!gTorso.hidden) return;
    const u64 player = FindHunter();
    if (player && player != gTorso.player) {
        gTorso.hidden = gTorso.lost = false;
        Add(gCount.given);
        Say("upper body not put back (%s): another hunter now", why);
        return;
    }
    Bits now;
    if (!player || !ReadGroups(player, now)) {
        if (!gTorso.lost) Say("upper body: hunter not found right now (%s), trying again", why);
        gTorso.lost = true;
        if (!last) return;
        gTorso.hidden = gTorso.lost = false;
        Add(gCount.given);
        Say("upper body not put back (%s): hunter not found", why);
        return;
    }
    gTorso.hidden = gTorso.lost = false;
    Add(gCount.shown);
    if (now.Count() >= 256) return Say("upper body shown again (%s): the game had already done it", why);
    Bits to = gTorso.saved;
    TakeBodyType(now, to);
    TakeMantleStage(player, now, to);
    if (CostumeGroup(player) == 4) to.w[0] &= ~(1u << 21);       // the game clears this one for these costumes
    if (WriteGroups(player, to)) Say("upper body shown again (%s), %d of 512 display bits set", why, to.Count());
    else SayAlways("error: the display bits of the upper body could not be put back (%s)", why);
}

void HideTorso(u64 player, bool whole) {
    if (const char* why = BodyRefused(player, whole)) {
        ShowTorso(why, false);
        if (why != gTorso.refused) Say("upper body not hidden: %s", why);
        gTorso.refused = why;
        return;
    }
    gTorso.refused = nullptr;
    if (gTorso.hidden && gTorso.player != player) ShowTorso("another hunter", false);
    Bits now;
    if (!ReadGroups(player, now)) return;
    const int set = now.Count();
    if (!gTorso.hidden) {
        gTorso.saved = now;
        if (OnlyGameBits(now)) {                 // left hidden by somebody: the game's value is all ones
            for (u32& w : gTorso.saved.w) w = ~0u;
            TakeBodyType(now, gTorso.saved);
        }
        gTorso.hidden = true;
        gTorso.lost = false;
        gTorso.player = player;
        Add(gCount.hidden);
        Say("upper body hidden (%d of 512 display bits were set)", set);
    } else if (set >= 256) {                     // the game set all of them again
        gTorso.saved = now;
        Add(gCount.setAgain);
    } else if (set > 0) {
        TakeBodyType(now, gTorso.saved);
        gTorso.saved.w[0] |= now.w[0] & ~kBodyTypeBits;
        for (int i = 1; i < 16; ++i) gTorso.saved.w[i] |= now.w[i];
        TakeMantleStage(player, now, gTorso.saved);
    }
    if (set) WriteGroups(player, Bits{});
}

// ---------- hiding: the upper body without the shoulders (KeepShoulders) ----------
// The shoulders and upper arms belong to the chest armor (the arm armor covers only elbow to hand). The parts of its model are sorted once per
// model by the joints they hang on, and only the parts of the torso are hidden, by the display group that each part belongs to:
//   1. a group in which every part is hidden: its bit is cleared for this hunter, nothing shared is touched;
//   2. a group with parts of both kinds: its torso parts are moved to group 511 in the loaded model, and bit 511 is cleared for this hunter.
//      Everybody else has bit 511 set and so sees them as before. Only with KeepShouldersSharedWrite, while no other hunter wears the model, and
//      after 30 frames without a change. They are moved back only while this hunter still wears the model; otherwise nothing is written, and nothing
//      looks different. Without this the whole group is hidden;
//   3. a model that is not as expected: the whole upper body is hidden as without this setting.
// Joints have a number in the game's skeletons: 3 neck, 4 head, 5-8 the left arm, 9-12 the right arm.
namespace model {                                                // rModel, the loaded file
constexpr int kPath = 0x0C, kPathSize = 0x50, kBones = 0xA8, kBoneCount = 0xB0, kInverseBind = 0xC0, kParts = 0xC8, kPartCount = 0xD0, kBoxes = 0xD8,
              kGroupCount = 0xF4, kGroups = 0xF8, kJointMap = 0x1F0;
constexpr int kPartSize = 0x50, kPartVertices = 0x02, kPartGroup = 0x04, kPartMaterial = 0x06, kPartDetail = 0x08, kPartBoxCount = 0x29,
              kPartBoxes = 0x48;
constexpr int kBoxSize = 0x90, kBoxJoint = 0x00, kBoxCenter = 0x10, kBoxRadius = 0x1C, kBoxTurn = 0x40, kBoxExtent = 0x80;
constexpr int kBoneSize = 0x18, kGroupSize = 0x20;
}
constexpr int kGroupsMost = 512, kPartsMost = 1024, kBoxesMost = 8192, kGroupTableMost = 1024, kJointsMost = 255;
constexpr int kSpareGroup = 511, kMovedMost = 256, kStableFrames = 30, kOtherHunterFrames = 60;
constexpr float kArmShare = 0.60f;               // a part with at least this share of arm is kept ...
constexpr float kTorsoShare = 0.15f;             // ... and one with at most this share is torso; in between it is mixed, and hidden
constexpr float kCoreShare = 0.10f;              // never kept with more than this share on the spine, neck or head ...
constexpr float kFrontWidth = 0.4f;              // ... or with a torso box in front of the chest, within this x the shoulder's distance
constexpr float kHoleShare = 0.25f;              // one material is hidden whole when more than this share of its arm is in hidden parts
constexpr float kKeptLeast = 0.50f;              // less than this share of the whole arm kept: way 3
constexpr float kSideSlack = 3, kInnerEdge = 0.5f, kSideDrop = 15;                                           // what counts as beside the chest, cm
constexpr float kCollarLeast = 5, kCollarMost = 25, kUpperArmLeast = 18, kUpperArmMost = 40, kShoulderAboveNeck = 15;     // a human skeleton, cm

constexpr Bits kGameGroups = OfGroups({0, 1, 2, 3, 4, 15, 21, 30, 31});      // the game switches these itself (mantles, costumes, body types)
bool GameSwitches(int g) { return g != 0 && g < 32 && kGameGroups.Has(g); }

struct ModelKey {
    u64 player, model, parts;
    int partCount, joints;
    u64 sum;                                     // of each part's group, material, detail levels and vertices
    u8 path[model::kPathSize];
    bool operator==(const ModelKey& o) const {
        return player == o.player && model == o.model && parts == o.parts && partCount == o.partCount && joints == o.joints && sum == o.sum &&
               !std::memcmp(path, o.path, sizeof path);
    }
};
struct Plan {
    ModelKey key;
    const char* whole;                           // why the whole upper body is hidden (way 3), null = the shoulders are kept
    Bits hidden, mixed;                          // the groups of way 1 and of way 2
    int moved;                                   // the parts of way 2
    u16 part[kMovedMost], from[kMovedMost];
    const char* noMove;                          // why they are not moved (any more)
    bool waitTold;
};
struct MovedParts {                                 // the parts that are in the spare group now
    bool on;
    ModelKey key;
    int count;
    u16 part[kMovedMost], from[kMovedMost];
    u16 original[kPartsMost];                    // the group of each part that was moved, 0xFFFF for the others
};

Plan gPlans[10], *gPlanOrder[8];                 // at most 8 are remembered; one more may still be in use, and one is free
int gPlanCount;
Plan gWaiting, gUnreadable;
double gNextSorting;
struct Partial {
    bool on, lost;
    u64 player;
    Plan* plan;
    Bits mask, saved;                            // the bits that are cleared now, and the game's value of those
    Bits setAgain;
    int stable, sinceCheck;
} gPartial;
MovedParts gMoved;
bool gMovedWaits;
u8 gParts[kPartsMost * model::kPartSize], gBoxes[kBoxesMost * model::kBoxSize];

bool PartialPending() { return gPartial.on || gMoved.on; }

template <class T> T At(const u8* bytes, int offset) {
    T v;
    std::memcpy(&v, bytes + offset, sizeof v);
    return v;
}
u16 GroupOfPart(int i) { return At<u16>(gParts, i * model::kPartSize + model::kPartGroup); }

// ----- the sorting -----
bool ArmJoint(int f) {
    return (f >= 6 && f <= 8) || (f >= 10 && f <= 12) || f == 71 || f == 73 || (f >= 80 && f <= 83) || (f >= 30 && f <= 63) || (f >= 100 && f <= 104);
}
bool ShoulderJoint(int f) { return f == 5 || f == 9 || f == 70 || f == 72; }
bool OtherJoint(int f) {                         // legs, skirts, things that hang on the hunter
    return (f >= 14 && f <= 21) || (f >= 64 && f <= 69) || (f >= 74 && f <= 77) || f == 84 || f == 85 || (f >= 247 && f <= 253);
}
bool SpineJoint(int f) { return f == 0 || f == 1 || f == 13; }

enum class Belongs : u8 { Nowhere, Arm, Shoulder, Head, Other, Spine, Chest, Beside };
enum class Sort : u8 { Arm, Torso, Mixed, NoBoxes };

struct Skeleton {
    int count;
    u8 map[512];
    int number[kJointsMost], parent[kJointsMost];
    Matrix bind[kJointsMost];
    bool bindGood[kJointsMost];
    Belongs belongs[kJointsMost];

    int Find(int f) const { return map[f] != 0xFF && map[f] < count && number[map[f]] == f ? map[f] : -1; }
    bool Under(int i, int root) const {          // the joint itself counts too
        for (int steps = 0; i >= 0 && steps <= count; i = parent[i], ++steps) if (i == root) return true;
        return false;
    }
    Vec Place(int i) const { return bind[i].Row(3); }
} gBones;

// The numbers of the shoulders that the sorting measures with.
struct Shoulders { float side, height, chestFront; };

const char* ReadSkeleton(u64 player, const ModelKey& k) {
    static u8 joints[kJointsMost * joint::kSize], bones[kJointsMost * model::kBoneSize];
    static Matrix inverse[kJointsMost];
    const auto n = static_cast<std::size_t>(k.joints);
    gBones.count = k.joints;
    if (Get<u32>(k.model + model::kBoneCount) != n) return "the model has another number of bones than the hunter has joints";
    const u64 jointsAt = Ptr(player + hunter::kJoints), bonesAt = Ptr(k.model + model::kBones), inverseAt = Ptr(k.model + model::kInverseBind);
    if (Ptr(player + hunter::kJointMap) != k.model + model::kJointMap) return "the joints are not from this model";
    if (!jointsAt || !Read(jointsAt, joints, n * joint::kSize) || !Read(k.model + model::kJointMap, gBones.map)) return "the joints cannot be read";
    if (!bonesAt || !Read(bonesAt, bones, n * model::kBoneSize)) return "the bones cannot be read";
    if (!inverseAt || !Read(inverseAt, inverse, n * sizeof(Matrix))) return "the bind pose cannot be read";
    for (int i = 0; i < k.joints; ++i) {
        const u32 number = At<u32>(joints, i * joint::kSize + joint::kId);
        const u16 bone = At<u16>(bones, i * model::kBoneSize);
        gBones.number[i] = number == 0xFFFFFFFF || number == 0xFFFF ? -1 : static_cast<int>(number);
        if (gBones.number[i] != (bone == 0xFFFF ? -1 : bone)) return "a joint and its bone have different numbers";
        const int parent = joints[i * joint::kSize + joint::kParent];
        gBones.parent[i] = parent < k.joints && parent != i ? parent : -1;
        gBones.bindGood[i] = Finite(inverse[i]) && Invert(inverse[i], gBones.bind[i]) && Finite(gBones.bind[i]);
    }
    return nullptr;
}

// Gives every joint its class. The chain of the arms must look like the one of a human, or the model is left alone.
const char* SortJoints(Shoulders& to) {
    const Skeleton& s = gBones;
    const int neck = s.Find(3), chest = neck >= 0 ? s.parent[neck] : -1;
    if (chest < 0) return "no neck joint";
    int arm[13];
    for (int f = 5; f <= 12; ++f) if ((arm[f] = s.Find(f)) < 0) return "a joint of the arms is missing";
    if (s.parent[arm[6]] != arm[5] || s.parent[arm[10]] != arm[9] || !s.Under(arm[7], arm[6]) || !s.Under(arm[11], arm[10]))
        return "the joints of the arms do not follow each other";
    if (s.Under(arm[5], neck) || s.Under(arm[9], neck) || s.Under(neck, arm[5]) || s.Under(neck, arm[9]) || s.Under(arm[9], arm[5]) ||
        s.Under(arm[5], arm[9]))
        return "the arms and the neck hang on each other";
    for (int i : {neck, chest, arm[5], arm[6], arm[7], arm[9], arm[10], arm[11]})
        if (!s.bindGood[i]) return "the bind pose of the arms cannot be used";

    const Vec n = s.Place(neck), p5 = s.Place(arm[5]), p6 = s.Place(arm[6]), p7 = s.Place(arm[7]), p9 = s.Place(arm[9]), p10 = s.Place(arm[10]),
              p11 = s.Place(arm[11]);
    const auto between = [](float v, float low, float high) { return v >= low && v <= high; };
    const auto outwards = [](Vec a, Vec b, Vec c) { return std::fabs(a.x) < std::fabs(b.x) && std::fabs(b.x) < std::fabs(c.x); };
    if (!outwards(p5, p6, p7) || !outwards(p9, p10, p11) || !(p6.x * p10.x < 0)) return "the arms do not lead outwards";
    if (!between(Length(p6 - p5), kCollarLeast, kCollarMost) || !between(Length(p10 - p9), kCollarLeast, kCollarMost))
        return "odd length of the collarbones";
    if (!between(Length(p7 - p6), kUpperArmLeast, kUpperArmMost) || !between(Length(p11 - p10), kUpperArmLeast, kUpperArmMost))
        return "odd length of the upper arms";
    if (!(std::fabs(p6.y - n.y) < kShoulderAboveNeck && std::fabs(p10.y - n.y) < kShoulderAboveNeck))
        return "the shoulders are not at the height of the neck";
    to = {(std::fabs(p6.x) + std::fabs(p10.x)) / 2.0f, (p6.y + p10.y) / 2.0f, s.Place(chest).z};

    static Belongs own[kJointsMost];
    static bool underSpine[kJointsMost];
    for (int i = 0; i < s.count; ++i) {
        const int f = s.number[i];
        own[i] = ArmJoint(f) ? Belongs::Arm : ShoulderJoint(f) ? Belongs::Shoulder : OtherJoint(f) ? Belongs::Other : SpineJoint(f) ? Belongs::Spine :
                 f == 2 ? Belongs::Chest : Belongs::Nowhere;
    }
    own[chest] = Belongs::Chest;
    // a leg, skirt or other joint above the spine counts as spine itself and does not mark what hangs on it
    for (int i = 0; i < s.count; ++i) {
        underSpine[i] = false;
        if (!OtherJoint(s.number[i]) || i == chest) continue;
        underSpine[i] = s.Under(chest, i);
        for (int x = 0; x < s.count && !underSpine[i]; ++x) underSpine[i] = x != i && SpineJoint(s.number[x]) && s.Under(x, i);
        if (underSpine[i]) continue;
        for (int x = 0; x < s.count; ++x) if (s.Under(x, i)) own[x] = Belongs::Other;
    }
    for (int i = 0; i < s.count; ++i) if (underSpine[i]) own[i] = Belongs::Spine;
    for (int i = 0; i < s.count; ++i) {
        if (own[i] != Belongs::Arm && (s.Under(i, arm[5]) || s.Under(i, arm[9]))) own[i] = Belongs::Shoulder;
        if (s.Under(i, arm[6]) || s.Under(i, arm[10])) own[i] = Belongs::Arm;
        if (s.Under(i, neck)) own[i] = Belongs::Head;
    }
    for (int i = 0; i < s.count; ++i) {
        Belongs b = own[i];
        if (b == Belongs::Nowhere) {             // the class of what it hangs on
            for (int x = s.parent[i], steps = 0; b == Belongs::Nowhere && x >= 0 && steps < s.count; x = s.parent[x], ++steps) b = own[x];
            if (b != Belongs::Arm && b != Belongs::Shoulder && b != Belongs::Head && b != Belongs::Other) b = Belongs::Beside;
        }
        gBones.belongs[i] = b;
    }
    return nullptr;
}

// How near to the middle a box comes: the smallest |x| of its 8 corners in the bind pose. false = the box cannot be used.
bool InnerEdge(const u8* box, const Matrix& bind, float ex, float ey, float ez, float& to) {
    const auto turn = At<Matrix>(box, model::kBoxTurn);
    if (!Finite(turn) || !(ex + ey + ez > 0)) return false;
    const Matrix all = Product(turn, bind);
    if (!Finite(all)) return false;
    to = std::numeric_limits<float>::max();
    for (int i = 0; i < 8; ++i) {
        const float x = std::fabs(Through({i & 1 ? ex : -ex, i & 2 ? ey : -ey, i & 4 ? ez : -ez}, all).x);
        if (x < to) to = x;
    }
    return Finite(to);
}

struct Measured { float arm, all; Sort sort; bool keep; };
Measured gMeasured[kPartsMost];

// One part of the model: how much of it is arm. The weight of a box is its surface.
const char* Measure(int i, const u8*& box, const Shoulders& s) {
    Measured& to = gMeasured[i];
    to = {0, 0, Sort::NoBoxes, false};
    const int boxes = gParts[i * model::kPartSize + model::kPartBoxCount];
    float core = 0;
    bool front = false;
    for (int q = 0; q < boxes; ++q, box += model::kBoxSize) {
        const auto j = At<u32>(box, model::kBoxJoint);
        const auto radius = At<float>(box, model::kBoxRadius);
        const Vec e = At<Vec>(box, model::kBoxExtent);
        const float ex = std::fabs(e.x), ey = std::fabs(e.y), ez = std::fabs(e.z);
        float weight = !Finite(e) || (ex == 0 && ey == 0 && ez == 0) ? radius * radius : ex * ey + ey * ez + ez * ex;
        if (!Finite(weight) || weight < 0) weight = 0;
        if (!gBones.bindGood[j]) return "the bind pose of a joint cannot be used";
        const Vec center = Through(At<Vec>(box, model::kBoxCenter), gBones.bind[j]);
        float inner;
        if (!InnerEdge(box, gBones.bind[j], ex, ey, ez, inner)) inner = std::fabs(center.x) - radius;
        const bool beside = std::fabs(center.x) >= s.side - kSideSlack && inner >= kInnerEdge * s.side && center.y >= s.height - kSideDrop;
        const Belongs b = gBones.belongs[j];
        to.all += weight;
        if (b == Belongs::Arm || ((b == Belongs::Shoulder || b == Belongs::Beside || b == Belongs::Chest) && beside)) {
            to.arm += weight;
            continue;
        }
        if (b == Belongs::Spine || b == Belongs::Chest || b == Belongs::Head) core += weight;
        if (std::fabs(center.x) < kFrontWidth * s.side && center.z > s.chestFront) front = true;
    }
    if (!boxes) return nullptr;
    const float share = to.all > 0 ? to.arm / to.all : 0;
    const bool never = front || (to.all > 0 && core > kCoreShare * to.all);
    to.sort = share >= kArmShare && !never ? Sort::Arm : share <= kTorsoShare ? Sort::Torso : Sort::Mixed;
    to.keep = to.sort == Sort::Arm;
    return nullptr;
}

// Parts of one material and detail level belong together: hidden whole when the kept ones would leave holes.
void HideTornMaterials(int count) {
    const auto material = [](int i) {
        const u8* part = gParts + i * model::kPartSize;
        return static_cast<u64>(At<u16>(part, model::kPartMaterial)) << 32 | At<u32>(part, model::kPartDetail);
    };
    static u64 of[kPartsMost];
    for (int i = 0; i < count; ++i) of[i] = material(i);
    for (int i = 0; i < count; ++i) {
        float all = 0, hidden = 0;
        bool first = true, any = false;
        for (int k = 0; k < i && first; ++k) first = of[k] != of[i];
        if (!first) continue;
        for (int k = i; k < count; ++k) {
            if (of[k] != of[i]) continue;
            all += gMeasured[k].arm;
            if (gMeasured[k].sort == Sort::Arm) any = true;
            else hidden += gMeasured[k].arm;
        }
        if (any && all > 0 && hidden > kHoleShare * all)
            for (int k = i; k < count; ++k) if (of[k] == of[i]) gMeasured[k].keep = false;
    }
}

// Decides which way each display group goes. spareUsed: the model uses group 511 itself.
void SortGroups(Plan& p, int count, bool spareUsed) {
    struct { int kept, hidden; } in[kGroupsMost] = {};
    for (int i = 0; i < count; ++i) ++(gMeasured[i].keep ? in[GroupOfPart(i)].kept : in[GroupOfPart(i)].hidden);
    const auto mixed = [&](int g) { return in[g].kept && in[g].hidden && !GameSwitches(g) && !spareUsed; };
    int toMove = 0;
    for (int g = 0; g < kGroupsMost; ++g) if (mixed(g)) toMove += in[g].hidden;
    for (int g = 0; g < kGroupsMost; ++g) {
        if (!in[g].hidden) continue;
        const bool move = mixed(g) && toMove <= kMovedMost;
        (move ? p.mixed : p.hidden).Set(g);
        for (int i = 0; i < count; ++i) {
            if (GroupOfPart(i) != g) continue;
            if (!move) gMeasured[i].keep = false;
            else if (!gMeasured[i].keep) {
                p.part[p.moved] = static_cast<u16>(i);
                p.from[p.moved++] = static_cast<u16>(g);
            }
        }
    }
}

// Sorts the parts of the model in gParts. Reads only. The answer is why the shoulders cannot be kept; null = they can.
const char* SortModel(u64 player, Plan& p) {
    const ModelKey& k = p.key;
    bool inSpare = false, spareInTable = false;
    int boxes = 0;
    for (int i = 0; i < k.partCount; ++i) {
        if (GroupOfPart(i) >= kGroupsMost) return "a part has an unknown display group";
        inSpare |= GroupOfPart(i) == kSpareGroup;
        boxes += gParts[i * model::kPartSize + model::kPartBoxCount];
    }
    u32 groups;
    if (!Read(k.model + model::kGroupCount, groups) || groups > kGroupTableMost) return "odd number of display groups";
    if (groups) {
        static u8 table[kGroupTableMost * model::kGroupSize];
        const u64 at = Ptr(k.model + model::kGroups);
        if (!at || !Read(at, table, groups * model::kGroupSize)) return "the display groups cannot be read";
        for (u32 i = 0; i < groups; ++i) {
            const auto g = At<u32>(table, static_cast<int>(i) * model::kGroupSize);
            if (g >= kGroupsMost) return "unknown display group";
            spareInTable |= g == kSpareGroup;
        }
    }
    if (boxes > kBoxesMost) return "too many bone boxes";
    if (boxes) {
        const u64 first = Ptr(k.model + model::kBoxes);
        u64 at = first;
        for (int i = 0; i < k.partCount; ++i) {
            if (!first || At<u64>(gParts, i * model::kPartSize + model::kPartBoxes) != at) return "the bone boxes are not where they should be";
            at += static_cast<u64>(gParts[i * model::kPartSize + model::kPartBoxCount]) * model::kBoxSize;
        }
        if (!Read(first, gBoxes, static_cast<std::size_t>(boxes) * model::kBoxSize)) return "the bone boxes cannot be read";
    }
    if (const char* why = ReadSkeleton(player, k)) return why;
    for (int i = 0; i < boxes; ++i)
        if (At<u32>(gBoxes, i * model::kBoxSize) >= static_cast<u32>(k.joints)) return "a bone box hangs on an unknown joint";
    Shoulders s;
    if (const char* why = SortJoints(s)) return why;

    const u8* box = gBoxes;
    for (int i = 0; i < k.partCount; ++i) if (const char* why = Measure(i, box, s)) return why;
    HideTornMaterials(k.partCount);
    SortGroups(p, k.partCount, inSpare || spareInTable);
    if (inSpare && !spareInTable) p.noMove = "parts are in the spare group from before";

    float arm = 0, kept = 0;
    int keptParts = 0;
    for (int i = 0; i < k.partCount; ++i) {
        arm += gMeasured[i].arm;
        if (!gMeasured[i].keep) continue;
        kept += gMeasured[i].arm;
        ++keptParts;
    }
    if (!keptParts) return "it has no parts of their own for the shoulders";
    if (kept < kKeptLeast * arm) return "its shoulders are mixed with the torso";
    Say("shoulders: keeping %d of %d parts (%.0f%% of the arms), %d of the others would have to be moved", keptParts, k.partCount,
        static_cast<double>(arm > 0 ? 100.0f * kept / arm : 0), p.moved);
    return nullptr;
}

// ----- which model, and what is known about it -----
// Reads the parts of the hunter's body model into gParts. gone: parts of it were moved to the spare group, but none is there now (loaded anew).
const char* ReadModel(u64 player, ModelKey& k, bool& gone) {
    k = {};
    k.player = player;
    gone = false;
    k.model = Ptr(player + hunter::kModel);
    if (!k.model) return "no body model";
    if (!IsOf(k.model, kRModel)) return "the body model is of another class";
    const u32 count = Get<u32>(k.model + model::kPartCount), joints = Get<u32>(player + hunter::kJointCount);
    if (count == 0 || count > kPartsMost) return "odd number of parts";
    k.parts = Ptr(k.model + model::kParts);
    if (!k.parts) return "no parts";
    if (joints == 0 || joints > kJointsMost) return "odd number of joints";
    k.partCount = static_cast<int>(count);
    k.joints = static_cast<int>(joints);
    if (!Read(k.model + model::kPath, k.path) || !Read(k.parts, gParts, count * model::kPartSize)) return "the parts cannot be read";
    const bool own = gMoved.on && gMoved.key.model == k.model && gMoved.key.parts == k.parts && gMoved.key.partCount == k.partCount;
    k.sum = 14695981039346656037u;
    const auto add = [&](u32 v) {
        for (int b = 0; b < 32; b += 8) k.sum = (k.sum ^ ((v >> b) & 0xFF)) * 1099511628211u;
    };
    bool any = false;
    for (int i = 0; i < k.partCount; ++i) {
        const u8* part = gParts + i * model::kPartSize;
        u32 group = GroupOfPart(i);
        if (own && group == kSpareGroup && gMoved.original[i] != 0xFFFF) {
            group = gMoved.original[i];
            any = true;
        }
        add(group);
        add(At<u16>(part, model::kPartMaterial));
        add(At<u32>(part, model::kPartDetail));
        add(At<u16>(part, model::kPartVertices));
    }
    gone = own && !any;
    return nullptr;
}

void ShowPartial(const char* why, bool last);

// The plan for the model that the hunter wears now. A new model is sorted at most once per second, and the whole upper body is hidden meanwhile. What
// was done for another model is undone first.
Plan& PlanFor(u64 player) {
    static ModelKey key;
    bool gone;
    const char* why = ReadModel(player, key, gone);
    if (PartialPending() && (why || gone || !gPartial.plan || !(gPartial.plan->key == key))) {
        ShowPartial(!why && gone ? "the model was loaded anew" : "body model changed", false);
        why = ReadModel(player, key, gone);      // the parts may be in their old groups now
    }
    if (why) {
        if (gUnreadable.whole != why || gUnreadable.key.player != player || gUnreadable.key.model != key.model)
            Say("shoulders not kept: %s", why);
        gUnreadable.key = key;
        gUnreadable.whole = why;
        return gUnreadable;
    }
    if (gPartial.plan && gPartial.plan->key == key) return *gPartial.plan;
    for (int i = 0; i < gPlanCount; ++i) if (gPlanOrder[i]->key == key) return *gPlanOrder[i];
    const double now = Seconds();
    if (now < gNextSorting) {
        gWaiting.whole = "a new body model waits for its turn";
        return gWaiting;
    }
    gNextSorting = now + 1;
    if (gPlanCount == static_cast<int>(std::size(gPlanOrder))) {
        --gPlanCount;
        std::memmove(gPlanOrder, gPlanOrder + 1, sizeof *gPlanOrder * static_cast<std::size_t>(gPlanCount));
    }
    Plan* free = gPlans;
    Plan** const end = gPlanOrder + gPlanCount;
    const auto used = [&](const Plan* p) { return p == gPartial.plan || std::find(gPlanOrder, end, p) != end; };
    while (used(free)) ++free;
    *free = {};
    free->key = key;
    free->whole = SortModel(player, *free);
    if (free->whole) Say("shoulders not kept: %s", free->whole);
    gPlanOrder[gPlanCount++] = free;
    return *free;
}

// ----- the display bits -----
Bits MaskOf(const Plan& p, bool spare, bool mixed) {
    Bits m = p.hidden;
    if (mixed) for (int i = 0; i < 16; ++i) m.w[i] |= p.mixed.w[i];
    if (spare) m.Set(kSpareGroup);
    return m;
}

// One more frame, or a change of the mask. What the game wrote into bits that stay hidden is taken into the saved value, bits that join the mask are
// saved as they are now, and bits that leave it get their saved value back.
bool KeepPartial(u64 player, const Bits& mask) {
    Bits now, to, saved, again{};
    if (!ReadGroups(player, now)) return false;
    bool any = false;
    for (int i = 0; i < 16; ++i) {
        const u32 before = gPartial.mask.w[i], after = mask.w[i], set = now.w[i] & before & after;
        u32 keep = gPartial.saved.w[i];
        if (i == 0 && (set & kBodyTypeBits)) keep = (keep & ~kBodyTypeBits) | (now.w[0] & kBodyTypeBits);
        keep |= set;
        const u32 joining = after & ~before, leaving = before & ~after;
        keep = (keep & ~joining) | (now.w[i] & joining);
        to.w[i] = (now.w[i] | (keep & leaving)) & ~after;
        saved.w[i] = keep & after;
        again.w[i] = set;
        any |= set != 0;
    }
    if (!(to == now) && !WriteGroups(player, to)) return false;
    gPartial.saved = saved;
    gPartial.mask = mask;
    if (any) {
        Add(gCount.setAgain);
        if (!(again == gPartial.setAgain)) Say("upper body without shoulders: the game showed %d hidden groups again", again.Count());
        gPartial.setAgain = again;
    }
    return true;
}

bool StartPartial(u64 player, Plan& plan, const Bits& mask, bool shared) {
    Bits now, to, saved;
    if (!ReadGroups(player, now)) return false;
    // Every bit of the mask is 0 and every other one is 1 (without the ones that the game switches): left hidden by somebody, the game's value is 1.
    bool any = false, left = true;
    for (int i = 0; i < 16; ++i) {
        const u32 free = ~kGameGroups.w[i], own = mask.w[i] & free, others = free & ~mask.w[i];
        any |= own != 0;
        if ((now.w[i] & own) || (now.w[i] & others) != others) left = false;
    }
    left &= any;
    for (int i = 0; i < 16; ++i) {
        saved.w[i] = (now.w[i] & mask.w[i]) | (left ? mask.w[i] & ~kGameGroups.w[i] : 0);
        to.w[i] = now.w[i] & ~mask.w[i];
    }
    if (!(to == now) && !WriteGroups(player, to)) return false;
    gPartial = {.on = true, .lost = false, .player = player, .plan = &plan, .mask = mask, .saved = saved,
                .setAgain = {}, .stable = 0, .sinceCheck = 0};
    Add(gCount.hidden);
    Say("upper body hidden without the shoulders: %d groups%s%s", mask.Count(), plan.moved ? ", parts to move: " : "",
        !plan.moved ? "" : plan.noMove ? plan.noMove : shared ? "after 30 frames" : "not without KeepShouldersSharedWrite");
    return true;
}

// ----- the shared model -----
u64 PartGroupAt(u64 parts, int i) { return parts + static_cast<u64>(i) * model::kPartSize + model::kPartGroup; }

// Another hunter who wears the same model now: 1 yes, 0 no, -1 the list cannot be read.
int OtherHunterWears(u64 worn, u64 player) {
    const u64 list = Ptr(Exe() + kPlayerPtr);
    if (!list) return -1;
    for (int i = 0; i < 24; ++i) {
        const u64 place = list + 0x50 + static_cast<u64>(i) * 0x740;
        i32 used[2];
        if (!Read(place, used) || (used[0] < 0 && used[1] < 0)) continue;
        const u64 unit = Ptr(place + 8);
        if (!unit || unit == player || !Alive(unit) || !IsOf(unit, kUPlayer)) continue;
        if (Get<u64>(unit + hunter::kModel) == worn) return 1;
    }
    return 0;
}
const char* OtherText(int other) { return other < 0 ? "the list of hunters cannot be read" : "another hunter wears the same armor"; }

// Moves the torso parts of the mixed groups to the spare group. Only inside the camera call, with the hunter wearing the model, which keeps it
// loaded.
void MoveParts(u64 player, Plan& p) {
    if (const int other = OtherHunterWears(p.key.model, player)) {
        p.noMove = OtherText(other);
        return Say("shoulders: no parts are moved (%s)", p.noMove);
    }
    for (int g = 0; g < kGroupsMost; ++g)        // the game itself must show each of these groups
        if (p.mixed.Has(g) && !gPartial.saved.Has(g)) {
            if (!p.waitTold) Say("shoulders: no parts are moved while the game has group %d switched off", g);
            p.waitTold = true;
            return;
        }
    if (Ptr(player + hunter::kModel) != p.key.model || !IsOf(p.key.model, kRModel)) return;
    for (int i = 0; i < p.moved; ++i)
        if (u16 g; !Read(PartGroupAt(p.key.parts, p.part[i]), g) || g != p.from[i]) {
            p.noMove = "a part is not in its group any more";
            return Say("shoulders: no parts are moved (%s)", p.noMove);
        }
    // this hunter's bit 511 first: no part uses it yet, so nothing changes in the picture
    if (!KeepPartial(player, MaskOf(p, true, true))) return;
    int done = 0;
    while (done < p.moved && Write(PartGroupAt(p.key.parts, p.part[done]), static_cast<u16>(kSpareGroup))) ++done;
    if (done < p.moved) {
        for (int i = 0; i < done; ++i)
            if (const u64 at = PartGroupAt(p.key.parts, p.part[i]); Get<u16>(at) == kSpareGroup) Write(at, p.from[i]);
        p.whole = "the parts could not be moved";
        return SayAlways("error: %s; the whole upper body is hidden", p.whole);
    }
    gMoved.on = true;
    gMoved.key = p.key;
    gMoved.count = p.moved;
    std::memcpy(gMoved.part, p.part, sizeof p.part);
    std::memcpy(gMoved.from, p.from, sizeof p.from);
    std::fill(std::begin(gMoved.original), std::end(gMoved.original), u16{0xFFFF});
    for (int i = 0; i < p.moved; ++i) gMoved.original[p.part[i]] = p.from[i];
    gMovedWaits = false;
    gPartial.sinceCheck = 0;
    KeepPartial(player, MaskOf(p, true, false));         // the groups again: their shoulders show now
    Say("shoulders: %d torso parts moved to group %d of the loaded model", done, kSpareGroup);
}

// Moves them back, only while the hunter who moved them still wears the same model. Otherwise the model is not touched: every unit has bit 511 set,
// so the parts look as before. stillHiding: the upper body stays hidden. wait: when the hunter is not found now, try again in the next frames.
void MoveBack(const char* why, u64 player, bool stillHiding, bool wait) {
    if (!gMoved.on) return;
    if (!player && wait) {
        if (!gMovedWaits) Say("shoulders: hunter not found right now (%s), the parts are moved back later", why);
        gMovedWaits = true;
        return;
    }
    gMoved.on = gMovedWaits = false;
    gPartial.sinceCheck = 0;
    const ModelKey& k = gMoved.key;
    u8 path[model::kPathSize];
    const char* fail = !player ? "the hunter is not found" : player != k.player ? "another hunter"
                     : Ptr(player + hunter::kModel) != k.model ? "another body model is worn now" : !IsOf(k.model, kRModel) ? "the model is gone"
                     : Ptr(k.model + model::kParts) != k.parts || Get<u32>(k.model + model::kPartCount) != static_cast<u32>(k.partCount) ||
                       !Read(k.model + model::kPath, path) || std::memcmp(path, k.path, sizeof path) != 0 ? "the model is another one" : nullptr;
    Plan* const plan = stillHiding && gPartial.on && gPartial.player == player ? gPartial.plan : nullptr;
    if (fail) {
        Say("shoulders: the parts stay in group %d of the old model (%s; %s), which looks the same", kSpareGroup, why, fail);
        if (plan) plan->whole = "the parts could not be moved back";     // bit 511 must stay hidden for them: the whole upper body from now on
        return;
    }
    if (plan) KeepPartial(player, MaskOf(*plan, true, true));            // the groups first, or their torso would show for a frame
    int back = 0;
    for (int i = 0; i < gMoved.count; ++i)
        if (const u64 at = PartGroupAt(k.parts, gMoved.part[i]); Get<u16>(at) == kSpareGroup && Write(at, gMoved.from[i])) ++back;
    if (plan) KeepPartial(player, MaskOf(*plan, false, true));
    Say("shoulders: %d of %d parts moved back (%s)", back, gMoved.count, why);
}

void ShowPartial(const char* why, bool last) {
    if (!PartialPending()) return;
    const u64 player = FindHunter();
    MoveBack(why, player, false, !last);
    if (!gPartial.on) return;
    Bits now;
    const bool other = player && player != gPartial.player;
    if (other || !player || !ReadGroups(player, now)) {
        if (!other && !gPartial.lost) Say("upper body without shoulders: hunter not found right now (%s), trying again", why);
        gPartial.lost = true;
        if (!other && !last) return;
        gPartial = {};
        Add(gCount.given);
        return Say("upper body without shoulders not put back (%s): %s", why, other ? "another hunter now" : "hunter not found");
    }
    for (int i = 0; i < 16; ++i) now.w[i] |= gPartial.saved.w[i] & gPartial.mask.w[i];
    if (CostumeGroup(player) == 4) now.w[0] &= ~(1u << 21);
    gPartial = {};
    Add(gCount.shown);
    if (WriteGroups(player, now)) Say("upper body shown again (%s)", why);
    else SayAlways("error: the display bits of the upper body could not be put back (%s)", why);
}

void HidePartial(u64 player, Plan& plan, bool shared) {
    if (gPartial.on && (gPartial.player != player || gPartial.plan != &plan)) {
        ShowPartial(gPartial.player != player ? "another hunter" : "body model changed", false);
        if (gPartial.on) return;                 // not put back yet: again in the next frame
    }
    const bool move = plan.moved && !plan.noMove && shared;
    if (gMoved.on && !move) MoveBack(shared ? plan.noMove ? plan.noMove : "nothing to move" : "KeepShouldersSharedWrite off", player, true, false);
    const Bits mask = MaskOf(plan, gMoved.on, !gMoved.on);
    if (gPartial.on ? !KeepPartial(player, mask) : !StartPartial(player, plan, mask, shared)) return;
    if (gPartial.stable < kStableFrames) ++gPartial.stable;
    gMovedWaits = gPartial.lost = false;
    if (!gMoved.on) {
        if (move && gPartial.stable >= kStableFrames) MoveParts(player, plan);
    } else if (++gPartial.sinceCheck >= kOtherHunterFrames) {
        gPartial.sinceCheck = 0;
        if (const int other = OtherHunterWears(plan.key.model, player)) {
            plan.noMove = OtherText(other);
            MoveBack(plan.noMove, player, true, false);
        }
    }
    if (!plan.whole) return;
    ShowPartial("the parts could not be moved", false);          // from now on the whole upper body for this model
    if (!PartialPending()) HideTorso(player, false);
}

void HideChest(u64 player, bool shared) {
    const char* const why = BodyRefused(player, false);
    Plan* const plan = why ? nullptr : &PlanFor(player);
    if (why || plan->whole) {                    // nothing hidden (HideTorso says why), or all of it
        ShowPartial(why ? why : "this model is hidden whole", false);
        if (!PartialPending()) HideTorso(player, false);
        return;
    }
    gTorso.refused = nullptr;
    ShowTorso("only the torso from now on", false);
    if (gTorso.hidden) return;
    if (Bits now; !gPartial.on && ReadGroups(player, now) && OnlyGameBits(now))
        return HideTorso(player, false);         // left hidden by somebody: that one takes all ones for it, and the next frame goes on here
    HidePartial(player, *plan, shared);
}

// ---------- see-through and draw distance ----------
// The camera writes the two alphas of the see-through effect into the scene in every frame, made for a camera behind the hunter. With 1 and 1 the
// game leaves the effect out for this frame, so there is nothing to put back.
void NoSeeThrough() {
    constexpr float kSolid[2] = {1, 1};
    const u64 at = Ptr(Exe() + addr::kSMhScenePtr);
    if (at && IsOf(at, kSMhScene)) Write(at + scene::kSeeThrough, kSolid);
}

// Two numbers of the scene, 1 as the game starts: the draw multiplies every model's distances (for its coarser versions and for vanishing) by the
// first one, and the limits that go by the size on the screen by the second one. Not more than x1.5: more models fill the game's buffers, which
// have a fixed size and no check.
struct Far {
    u64 scene;                                   // the scene that was written to, 0 = none
    float ownDistance, ownSize, lastDistance, lastSize;
    double offSince;
} gFar{0, 1, 1, 0, 0, -1};
float gFovSeen;                                  // up and down, of the last first-person frame; 0 = unknown

bool GoodFactor(float f) { return Finite(f) && f > 0 && f < 1000; }

void NearAgain(const char* why) {                // puts the two numbers back, but not one that something else has changed
    const u64 at = gFar.scene;
    gFar.scene = 0;
    gFar.offSince = -1;
    if (!at) return;
    if (Ptr(Exe() + addr::kSMhScenePtr) != at || !IsOf(at, kSMhScene)) return Say("draw distance not put back (%s): another scene now", why);
    float distance, size;
    const bool one = Read(at + scene::kLodDistance, distance) && distance == gFar.lastDistance && Write(at + scene::kLodDistance, gFar.ownDistance);
    const bool two = Read(at + scene::kLodSize, size) && size == gFar.lastSize && Write(at + scene::kLodSize, gFar.ownSize);
    Say("draw distance put back (%s): %s, %s", why, one ? "distance" : "distance left alone", two ? "size" : "size left alone");
}

void FarView(const Options& o, bool firstPerson) {
    if (!firstPerson) {
        if (!gFar.scene) { gFar.offSince = -1; return; }
        const double now = Seconds();
        if (gFar.offSince < 0) gFar.offSince = now;              // a short pause (aiming, one frame of a special camera) keeps the numbers
        if (now - gFar.offSince >= 0.5) NearAgain("first person off");
        return;
    }
    constexpr float kMost = static_cast<float>(kMostDrawDistance);
    const float distance = std::clamp(o.drawDistance, 1.0f, kMost);
    float wide = 1;
    if (o.lodFov && gFovSeen > 53 && gFovSeen <= 170)
        wide = std::clamp(std::tan(gFovSeen * kPi / 360.0f) / std::tan(53.0f * kPi / 360.0f), 1.0f, 4.0f);
    const float size = std::min(distance * wide, kMost);
    const bool raise = distance > 1.0001f || size > 1.0001f;
    gFar.offSince = -1;
    if (!raise && !gFar.scene) return;
    const u64 at = Ptr(Exe() + addr::kSMhScenePtr);
    if (!at || !IsOf(at, kSMhScene)) {
        if (gFar.scene) Say("draw distance: the scene is gone, nothing to put back");
        gFar.scene = 0;
        return;
    }
    float nowDistance, nowSize;
    if (!Read(at + scene::kLodDistance, nowDistance) || !Read(at + scene::kLodSize, nowSize)) return;
    if (at != gFar.scene) {
        gFar.scene = 0;
        if (!GoodFactor(nowDistance) || !GoodFactor(nowSize)) return;
        gFar = {at, nowDistance, nowSize, kNotANumber, kNotANumber, -1};
        Say("draw distance x%.2f, detail by size x%.2f (were %.2f and %.2f)", static_cast<double>(distance), static_cast<double>(size),
            static_cast<double>(nowDistance), static_cast<double>(nowSize));
    } else {                                     // changed by something else meanwhile: that is the value to put back
        if (nowDistance != gFar.lastDistance && GoodFactor(nowDistance)) gFar.ownDistance = nowDistance;
        if (nowSize != gFar.lastSize && GoodFactor(nowSize)) gFar.ownSize = nowSize;
    }
    const float newDistance = gFar.ownDistance * (raise ? distance : 1.0f), newSize = gFar.ownSize * (raise ? size : 1.0f);
    if (nowDistance == newDistance || Write(at + scene::kLodDistance, newDistance)) gFar.lastDistance = newDistance;
    if (nowSize == newSize || Write(at + scene::kLodSize, newSize)) gFar.lastSize = newSize;
}

// ---------- when first person may run ----------
int gSpecialFrames;                              // frames in a row with the special-camera bit, while not aiming
i64 gSpecialFrame = -1;                          // the frame they were last counted in, and the hunter they belong to
u64 gSpecialHunter;

const char* Refuse(const char* why, int number = 0) {
    gStateNumber.store(number, std::memory_order_relaxed);
    return why;
}

// While areas load or change, the hunter and his models may be half made.
const char* AreaRefused() {
    const u64 at = Ptr(Exe() + addr::kSMhAreaPtr);
    struct { u8 rebuilding, gap1[0x2B], title, gap2[0x13]; i32 stage; u8 gap3[4], change, gap4[3]; i32 before; } hall;       // from +0xD2E8
    static_assert(sizeof hall == 0x50);
    if (!at || !Read(at + 0xD2E8, hall)) return "area cannot be read";
    if (hall.change) return "stage change";
    if (hall.rebuilding) return "areas are being made";
    if (hall.title) return "title screen";
    u8 areas[0x4C];                              // from +0x803C: how many, a jump that waits, and 8 pointers
    if (!Read(at + 0x803C, areas)) return "area cannot be read";
    const int count = At<i32>(areas, 0);
    if (At<u64>(areas, 4)) return "area jump";
    if (hall.before != hall.stage) return "stage just changed";
    if (count < 1) return "no area";
    const u64 last = At<u64>(areas, 12 + (std::min(count, 8) - 1) * 8);
    return Plausible(last) && Get<u8>(last + 0x38) ? nullptr : "area is loading";
}

// The game says in every frame whether a special camera is in control (riding, the clutch claw, being grabbed, a ballista, fishing, the photo
// camera). Aiming sets the same bit, so it counts only outside of the aim mode. While first person is on it must be there for 4 frames in a row,
// because the burst shot of the sword & shield sets it for one.
bool SpecialCamera(const Options& o, u64 player) {
    u8 special;
    u32 flags;
    const bool now = o.offInSpecial && Read(player + hunter::kSpecialCamera, special) && (special & 1) && Read(player + hunter::kFlags2, flags) &&
                     !(flags & hunter::kAimMode);
    if (player != gSpecialHunter || gSpecialFrame != gFrame - 1) gSpecialFrames = 0;
    gSpecialHunter = player;
    gSpecialFrame = gFrame;
    if (!now && gSpecialFrames > 0 && gSpecialFrames < 4 && gShown) Say("special-camera bit for %d frame(s): ignored", gSpecialFrames);
    gSpecialFrames = now ? std::min(gSpecialFrames + 1, 1000) : 0;
    return now && (!gShown || gSpecialFrames >= 4);
}

const char* Refused(const Options& o, u64 self, u64 camera, u64 player, Camera& in) {
    if (!player) return "no hunter";
    if (!camera) return "no camera";
    if (!Get<u8>(self + view::kActive)) return "the picture is not active";
    if (!IsOf(camera, kUMhCamera)) return "another camera of the game";
    if (!Alive(camera)) return "camera not alive";
    if (Get<u64>(player + hunter::kCamera) != camera || Get<u64>(camera + cam::kOwner) != player) return "not the hunter's own camera";
    if (Get<u8>(player + hunter::kDemo, 1)) return "scene of the game";
    if (SpecialCamera(o, player)) return "special camera (riding, clutch claw, grabbed ...)";
    if (const char* why = AreaRefused()) return why;
    if (!Read(camera + cam::kTable, in.table) || !Read(camera + cam::kNumber, in.number)) return "camera setting cannot be read";
    if (in.table < kBasicTable || in.table > kTalkTable) return Refuse("unknown camera table", in.table);
    if (in.table == kBasicTable && std::find(o.blocked, o.blocked + o.blockedCount, in.number) != o.blocked + o.blockedCount)
        return Refuse("a camera that stays in third person", in.number);
    if (o.onlyBasic && in.table != kBasicTable && in.table != kWeaponTable) return in.table == kRideTable ? "riding camera" : "talking camera";
    return nullptr;
}

// ---------- where the eye goes ----------
constexpr float kFarthest = 3000;                // cm that the game's camera may be farther away than its own target distance: it lags behind on long
                                                 // jumps and slides. Past that it is somewhere else altogether
struct Sight {
    Matrix head;
    Vec root, camera, eye, look, up;             // eye: not smoothed yet
    float distance, turned;
    bool aiming, onLine, upChanged, drawn;
    int weapon, table;
};
struct Smooth { Vec offset; bool valid, onLine; } gSmooth;

// ----- turning with the head (HeadTumbleFollow) -----
// The head's tilt from upright is followed only beyond 40 degrees, fully from 75 degrees on, so that the head's own turns toward the camera are
// not added to the view; rolls and falls are. Look direction and "up" are turned by the same rotation, the shortest one from straight up to the
// head's up.
//
// A share below 1 turns the view by that share up to 100 degrees of tilt and then less and less, down to 0 upside down (a nod). A share that stayed
// the same would jump there, because +180 and -180 degrees must give the same view.
//
// Near upside down the axis of the shortest rotation is not defined, and the view would swing round. So past 135 degrees the axis is kept, and the
// turn is the angle of the head's up in the plane across it. Coming back from 135 to 120 degrees the rotation moves over to the plain shortest one.
// For the whole share the two can be 180 degrees apart; then the way round is kept from frame to frame.
//
// The rotation changes by at most 1800 degrees per second, which softens quick starts and lets the view come back to upright after a tumble. A
// frame with an unusable head eases toward upright. Only the first frame of first person shows the wanted rotation at once.
constexpr float kTiltFrom = 40.0f * kPi / 180.0f, kTiltFull = 75.0f * kPi / 180.0f, kNodFrom = 100.0f * kPi / 180.0f, kNodTo = 180.0f * kPi / 180.0f;
constexpr float kAxisKept = 135.0f * kPi / 180.0f, kAxisFree = 120.0f * kPi / 180.0f, kTurnSpeed = 1800.0f * kPi / 180.0f;

struct Tumble {
    bool valid;                                  // "applied" was shown in the frame just before
    bool upright;                                // the frame just before was first person without a tumble
    bool kept, inBand;
    Vec axis, keptAxis;
    Quat applied, bandKept, bandPlain;           // band: the two rotations between 135 and 120 degrees, of the frame before
} gTumble{false, false, false, false, {}, {}, kUpright, {}, {}};

void EndTumble(bool shownUpright) {              // false: the next tumble starts afresh; true: it starts from upright at the limited speed
    gTumble.valid = gTumble.kept = gTumble.inBand = false;
    gTumble.upright = shownUpright;
    gTumble.axis = {};
    gTumble.applied = kUpright;
}

float Soft(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
float Ramp(float angle) { return Soft((std::fabs(angle) - kTiltFrom) / (kTiltFull - kTiltFrom)); }
float TurnFor(float angle, float share) {
    const float part = share >= 0.999f ? 1.0f : share * (1.0f - Soft((angle - kNodFrom) / (kNodTo - kNodFrom)));
    return angle * Ramp(angle) * part;
}
Quat Between(Quat a, Quat b, float t) {          // along the arc between exactly these two, also when it is the longer one
    const float d = std::clamp(Dot(a, b), -1.0f, 1.0f);
    if (d > 0.9995f) return Normal(a * (1.0f - t) + b * t);
    const float angle = std::acos(d), s = std::sin(angle);
    if (s < 1e-6f) return a;
    return Normal(a * (std::sin((1.0f - t) * angle) / s) + b * (std::sin(t * angle) / s));
}

// The wanted rotation for this tilt. false = there is no axis at all.
bool WantedTurn(u64 player, Vec headUp, float tilt, float share, const Sight& p, Quat& to, bool& band) {
    const Vec own = Cross({0, 1, 0}, headUp);    // its length is the sine of the tilt
    const float length = Length(own);
    Vec axis;
    float angle = tilt;
    if (gTumble.kept) {
        const float turn = std::atan2(Dot(gTumble.keptAxis, own), headUp.y);
        angle = std::fabs(turn);
        axis = turn < 0 ? -gTumble.keptAxis : gTumble.keptAxis;
    } else {
        if (length > 1e-3f) axis = own / length;
        else if (Dot(gTumble.axis, gTumble.axis) > 0.5f) axis = gTumble.axis;        // straight down: the last axis
        else {                                   // or the side of the body
            Vec forward = p.look;
            u64 parent;
            Quat q;
            if (Read(player + hunter::kParent, parent) && !parent && Read(player + hunter::kTurn, q) && Finite(q) && Dot(q, q) > 0.5f)
                forward = Turned({0, 0, 1}, Normal(q));
            forward.y = 0;
            if (Length(forward) < 0.1f) return false;
            axis = Normal(Cross({0, 1, 0}, forward));
        }
        if (tilt > kAxisKept) {
            gTumble.kept = true;
            gTumble.keptAxis = axis;
        }
    }
    gTumble.axis = axis;
    to = Around(axis, TurnFor(angle, share));
    if (!gTumble.kept || !(tilt < kAxisKept) || !(length > 1e-3f)) return true;
    band = true;
    Quat plain = Around(own / length, TurnFor(tilt, share));
    if (share < 0.999f) {                        // both are less than about 105 degrees from upright: the way through upright
        if (to.w < 0) to = -to;
        if (plain.w < 0) plain = -plain;
    } else if (gTumble.inBand) {
        if (Dot(to, gTumble.bandKept) < 0) to = -to;
        if (Dot(plain, gTumble.bandPlain) < 0) plain = -plain;
        if (Dot(to, plain) < -0.5f) plain = -plain;                  // a way longer than 240 degrees is changed
    } else if (Dot(to, plain) < 0) plain = -plain;
    gTumble.bandKept = to;
    gTumble.bandPlain = plain;
    to = Between(to, plain, Soft((kAxisKept - tilt) / (kAxisKept - kAxisFree)));
    return true;
}

void TurnWithHead(u64 player, float share, float seconds, Sight& p) {
    const bool wasTurned = gTumble.valid, wasUpright = gTumble.upright, nod = share < 0.999f;
    const Quat before = gTumble.applied;
    gTumble.valid = gTumble.upright = false;     // set again when this frame shows a rotation
    Vec headUp = p.head.Row(1);
    const float length = Length(headUp);
    const bool bad = !(length > 0.5f && length < 2) || !Finite(headUp);
    float tilt = 0;
    if (!bad) {
        headUp = headUp / length;
        tilt = std::acos(std::clamp(headUp.y, -1.0f, 1.0f));
        if (!wasTurned || tilt < kAxisFree) gTumble.kept = false;
    }
    const bool upright = bad || Ramp(tilt) <= 0;
    bool band = false;
    Quat wanted = kUpright;
    if (upright && !wasTurned) return EndTumble(true);
    if (upright && !bad) {
        gTumble.axis = {};
        gTumble.kept = false;
    }
    if (!upright && !WantedTurn(player, headUp, tilt, share, p, wanted, band)) return EndTumble(true);
    if (!bad) gTumble.inBand = band;             // a bad frame keeps the way round for the next one

    Quat turn = wanted;
    if (wasTurned || wasUpright) {
        Quat from = wasTurned ? before : kUpright;
        if (nod) {                               // the way that stays near upright
            if (from.w < 0) from = -from;
            if (wanted.w < 0) wanted = -wanted;
        } else if (Dot(from, wanted) < -1e-6f) wanted = -wanted;
        const float angle = 2.0f * std::acos(std::clamp(Dot(from, wanted), -1.0f, 1.0f));
        const float most = kTurnSpeed * std::min(std::max(seconds, 0.0f), 1.0f / 20.0f);
        turn = angle > most ? Between(from, wanted, most / angle) : wanted;
    }
    turn = Normal(turn);
    if (!Finite(turn)) return EndTumble(true);
    const float applied = 2.0f * std::acos(std::clamp(std::fabs(turn.w), 0.0f, 1.0f));
    if (upright && applied < 1e-4f) return EndTumble(true);
    Vec look = Turned(p.look, turn);
    const Vec up = Turned(p.up, turn);
    const float lookLength = Length(look), upLength = Length(up);
    if (!(lookLength > 0.5f) || !(upLength > 0.01f) || !Finite(look) || !Finite(up)) return EndTumble(true);
    look = look / lookLength;
    if (Length(Cross(up / upLength, look)) < 1e-3f) return EndTumble(true);
    p.look = look;
    p.up = up;
    p.upChanged = true;
    p.turned = applied * 180.0f / kPi;
    gTumble.applied = turn;
    gTumble.valid = true;
}

// ----- the plan for this frame -----
struct CameraPlace { Vec at; float atW; Vec up; float upW; Vec target; float targetW; };       // cam::kPlace
CameraPlace gFound;                              // what the game had there

// Reads the head and the camera, works out the eye and checks everything. Writes nothing.
const char* PlanEye(const Options& o, u64 camera, u64 player, Camera in, float seconds, Sight& p) {
    p = {};
    p.table = in.table;
    p.aiming = std::any_of(o.aim, o.aim + o.aimCount, [&](Camera c) { return c.table == in.table && c.number == in.number; }) ||
               (Get<u32>(player + hunter::kFlags2) & hunter::kAimMode);
    p.drawn = Get<u8>(player + hunter::kDrawn) == 1;
    p.weapon = KindOfWeapon(player);
    if (!ReadJoint(player, joint::kHead, p.head)) return "no head joint";
    const Vec head = p.head.Row(3);
    if (!Finite(head)) return "head joint is not a number";
    Matrix rootJoint;
    const bool rooted = ReadJoint(player, joint::kRoot, rootJoint);
    p.root = rooted ? rootJoint.Row(3) : head;
    if (rooted && (!Finite(p.root) || Length(head - p.root) > 250)) return "head far from the hunter's root";
    // while the hunter hangs on nothing, his position is in the world, and the head must be near it
    u64 parent;
    Vec place;
    if (Read(player + hunter::kParent, parent) && !parent && Read(player + hunter::kPosition, place) && Finite(place) && Length(head - place) > 300)
        return "head far from the hunter";

    if (!Read(camera + cam::kPlace, gFound)) return "camera cannot be read";
    if (!Finite(gFound.at) || !Finite(gFound.up) || !Finite(gFound.target)) return "camera is not a number";
    const Vec way = gFound.target - gFound.at;
    p.distance = Length(way);
    if (!(p.distance >= 1) || p.distance > 100000) return "odd distance of the camera's target";
    p.look = way / p.distance;
    p.up = gFound.up;
    p.camera = gFound.at;
    const float upLength = Length(p.up);
    if (!(upLength > 0.01f) || Length(Cross(p.up / upLength, p.look)) < 1e-3f) return "the camera looks straight up or down";

    const float forward = std::clamp(o.eyeForward, -60.0f, 40.0f);
    if (o.align && p.aiming) {
        // The point of the game's view line that is nearest to the head: on it the middle of the screen is where shots go. Taken up to 100 cm from
        // the head and kept up to 120 (the slinger's camera is 90 cm to the side), so that the eye does not jump to and fro
        const float along = Dot(head - p.camera, p.look);
        const Vec onLine = p.camera + p.look * std::max(along, 0.0f);
        if (along >= 0 && Length(onLine - head) <= (gSmooth.onLine ? 120.0f : 100.0f)) {
            p.eye = onLine + p.look * std::max(forward, 0.0f);
            p.onLine = true;
        }
    }
    if (!p.onLine) {
        Vec flat{p.look.x, 0, p.look.z};
        const float length = Length(flat);
        flat = length > 0.05f ? flat / length : Vec{};
        p.eye = head + Vec{0, 1, 0} * std::clamp(o.eyeUp, -20.0f, 40.0f) + flat * forward;
    }
    const float share = std::clamp(o.tumble, 0.0f, 1.0f);
    if (share > 0 && !p.onLine && !p.aiming) TurnWithHead(player, share, seconds, p);
    else EndTumble(true);
    if (!Finite(p.eye)) return "eye is not a number";
    return Length(p.eye - p.camera) > p.distance + kFarthest ? "eye far from the game's camera" : nullptr;
}

// ----- writing it, and putting it back -----
struct Written {
    u64 camera;                                  // 0 = nothing to put back
    bool fov, clip;
    float ownFov, ownClip;                       // the game's values
} gWritten;
u64 gLastCamera;
char gStartText[96];                             // for the log

const char* WriteEye(const Options& o, u64 camera, float seconds, const Sight& p) {
    // smoothed against the hunter's root, so that walking is followed exactly; not on the aim line
    const Vec offset = p.eye - p.root;
    const float smooth = std::clamp(o.smoothing, 0.0f, 0.95f);
    if (!gSmooth.valid || !gShown || p.onLine || gSmooth.onLine || Length(offset - gSmooth.offset) > 60 || smooth <= 0) {
        gSmooth.offset = offset;
    } else {
        const auto keep = static_cast<float>(std::pow(static_cast<double>(smooth), static_cast<double>(std::max(seconds, 0.0f)) * 60.0));
        gSmooth.offset = offset + (gSmooth.offset - offset) * keep;
    }
    gSmooth.valid = true;
    gSmooth.onLine = p.onLine;
    CameraPlace to = gFound;
    to.at = p.root + gSmooth.offset;
    to.target = to.at + p.look * p.distance;
    if (p.upChanged) to.up = p.up;
    const float beyond = Length(to.at - p.camera) - p.distance;
    if (!Finite(to.at) || !Finite(to.target) || beyond > kFarthest) {
        gSmooth.valid = false;
        return "eye far from the game's camera";
    }
    if (beyond > 500) {
        Add(gCount.farEye);
        if (beyond > gCount.farEyeMost.load(std::memory_order_relaxed)) gCount.farEyeMost.store(beyond, std::memory_order_relaxed);
    }
    if (!Write(camera + cam::kPlace, to)) return "camera cannot be written";
    gWritten = {.camera = camera, .fov = false, .clip = false, .ownFov = 0, .ownClip = 0};
    gLastCamera = camera;

    // An aim camera keeps its own zoom unless the settings say otherwise. The aim of the ranged weapons (their own table) always does; other
    // cameras of the weapon's table met while the aim button is held (guard and attacks of the sword & shield) go with the slinger's aim
    const bool rangedAim = p.table == kWeaponTable && (p.weapon == 7 || (p.weapon >= 10 && p.weapon <= 13));
    const bool zoom = p.aiming && (rangedAim || !(p.drawn ? o.noZoomDrawn : o.noZoomSheathed));
    const float fov = std::min(o.fov, 110.0f), nearest = std::min(o.nearClip, 60.0f);
    bool good = true;
    if (o.fov >= 30 && !zoom && Read(camera + cam::kFov, gWritten.ownFov)) {
        gWritten.fov = true;
        good = Write(camera + cam::kFov, fov);
        gFovSeen = fov;
    } else {
        const float own = Get<float>(camera + cam::kFov);
        gFovSeen = Finite(own) ? own : 0;
    }
    if (good && o.nearClip >= 1 && Read(camera + cam::kNear, gWritten.ownClip)) {
        gWritten.clip = true;
        good = Write(camera + cam::kNear, nearest);
    }
    if (!good) return "camera cannot be written";
    if (!gShown && Logging())
        std::snprintf(gStartText, sizeof gStartText, gWritten.fov ? "field of view %.1f -> %.1f" : "field of view as in the game (%.1f)",
                      static_cast<double>(gWritten.fov ? gWritten.ownFov : gFovSeen), static_cast<double>(fov));
    return nullptr;
}

void PutCameraBack() {
    const Written w = gWritten;
    gWritten = {};
    if (!w.camera) return;
    bool good = Write(w.camera + cam::kPlace, gFound);
    if (w.fov) good &= Write(w.camera + cam::kFov, w.ownFov);
    if (w.clip) good &= Write(w.camera + cam::kNear, w.ownClip);
    if (!good) SayAlways("error: the camera could not be put back");
    if (!Logging()) return;
    CameraPlace now;
    const auto same = [&](int place, float own) {
        float f;
        return Read(w.camera + static_cast<u64>(place), f) && !std::memcmp(&f, &own, sizeof f);
    };
    good = good && Read(w.camera + cam::kPlace, now) && !std::memcmp(&now, &gFound, sizeof now) && (!w.fov || same(cam::kFov, w.ownFov)) &&
           (!w.clip || same(cam::kNear, w.ownClip));
    Add(good ? gCount.backAsSaved : gCount.backDifferent);
}

// ---------- the camera call ----------
Camera gCameraSeen{-1, -1};
double gNextLook;

void SetState(const char* now, u64 camera, u64 player) {
    const char* const before = gState.load(std::memory_order_relaxed);
    const int number = gStateNumber.load(std::memory_order_relaxed);
    static int last;
    if (now == before && number == last) return;
    last = number;
    gState.store(now, std::memory_order_relaxed);
    if (!Logging()) return;
    char name[48] = "none";
    Action a;
    if (const u64 info = camera && !IsOf(camera, kUMhCamera) ? ClassInfo(camera) : 0) ReadText(Get<u64>(info + 8), name, sizeof name);
    else if (camera) std::snprintf(name, sizeof name, "table %d number %d", Get<i32>(camera + cam::kTable, -1), Get<i32>(camera + cam::kNumber, -1));
    if (player) CurrentAction(player, a);
    Say("state: %s (%d), before that \"%s\" for %.1f s; camera %s, action %d:%d, special camera %d, aiming %d, weapon drawn %d", now, number, before,
        Seconds() - gStateSince, name, a.set, a.id, player ? Get<u8>(player + hunter::kSpecialCamera) & 1 : -1,
        player ? (Get<u32>(player + hunter::kFlags2) & hunter::kAimMode) != 0 : -1, player ? Get<u8>(player + hunter::kDrawn) : -1);
    gStateSince = Seconds();
}

// The numbers that BlockedCameraSettings and AimCameraSettings use, also while first person is off.
void TellCamera(u64 camera, u64 player) {
    Camera now;
    if (!camera || !IsOf(camera, kUMhCamera) || !Read(camera + cam::kTable, now.table) || !Read(camera + cam::kNumber, now.number)) return;
    if (now.table == gCameraSeen.table && now.number == gCameraSeen.number) return;
    Action a;
    if (player) CurrentAction(player, a);
    Say("camera setting %d:%d (was %d:%d), stage %d, action %d:%d", now.table, now.number, gCameraSeen.table, gCameraSeen.number, Stage(),
        a.set, a.id);
    gCameraSeen = now;
}

// Decides, works out and writes the first-person values. true = the camera was changed.
bool Before(const Options& o, u64 self) {
    gWritten.camera = 0;
    gPlayer = 0;
    gHideNow = false;
    const double now = Seconds();
    const auto seconds = static_cast<float>(std::clamp(now - gFrameAt, 0.0, 0.25));
    gFrameAt = now;
    const bool armed = std::exchange(gArmed, false);

    u64 camera = 0;
    gStateNumber.store(0, std::memory_order_relaxed);
    const char* why = !gOn.load(std::memory_order_relaxed) ? "off"
                    : now - gTickAt.load(std::memory_order_relaxed) > 2 ? "the game stood still" : nullptr;
    if (!why || Logging()) {                     // nothing of the game is read here while it is off
        if (Ptr(Exe() + addr::kSMhCameraPtr) != self || !IsOf(self, kSMhCamera)) {
            if (!why) why = "camera system not recognised";
        } else {
            camera = Ptr(self + view::kCamera);
            gPlayer = FindHunter();
            if (Logging()) TellCamera(camera, gPlayer);
        }
    }
    Camera in;
    Sight sight;
    if (!why) why = Refused(o, self, camera, gPlayer, in);
    if (!why) why = PlanEye(o, camera, gPlayer, in, seconds, sight);
    if (why) {
        SetState(why, camera, gPlayer);
        return false;
    }
    // The head is hidden one frame before first person starts, because the game uses its transparency in the next frame. Not again right after a
    // try that did not work
    const bool hides = o.hideHead || o.hideBody || o.hideAllButWeapon;
    if (hides && !gShown && !armed) {
        const bool wait = now < gNoArmingUntil;
        gArmed = gHideNow = !wait;
        SetState(wait ? "waiting after a try that did not work" : "hiding the head first", camera, gPlayer);
        return false;
    }
    why = WriteEye(o, camera, seconds, sight);
    if (why) {
        PutCameraBack();
        gNoArmingUntil = now + 0.5;
        SetState(why, camera, gPlayer);
        return false;
    }
    gHideNow = hides;
    SetState("on", camera, gPlayer);
    Add(gCount.firstPerson);
    if (Logging() && (!gShown || now >= gNextLook)) {            // half a second after the start and then every 30 seconds
        gNextLook = now + (gShown ? 30 : 0.5);
        if (gShown) {
            u64 head[3], limbs[3];
            Bits bits{};
            float hidden[6];
            FindModels(gHead, gPlayer, head);
            FindModels(gLimbs, gPlayer, limbs);
            for (int i = 0; i < 6; ++i) {
                const u64 at = i < 3 ? head[i] : limbs[i - 3];
                hidden[i] = at ? Get(at + static_cast<u64>(i ? armor::kPartAlpha : armor::kFaceAlpha), kNotANumber) : -1;
            }
            ReadGroups(gPlayer, bits);
            const Vec eye = sight.root + gSmooth.offset, toHead = eye - sight.head.Row(3);
            Say("view: eye %.0f %.0f %.0f cm from the head%s, the game's camera %.0f cm from it, turned %.0f deg, field of view %.1f; "
                "found hidden: face %.1f helm %.1f hair %.1f arms %.1f waist %.1f legs %.1f (-1 = none), %d of 512 display bits set, body %d",
                static_cast<double>(toHead.x), static_cast<double>(toHead.y), static_cast<double>(toHead.z), sight.onLine ? " (aim line)" : "",
                static_cast<double>(Length(sight.camera - sight.head.Row(3))), static_cast<double>(sight.turned), static_cast<double>(gFovSeen),
                static_cast<double>(hidden[0]), static_cast<double>(hidden[1]), static_cast<double>(hidden[2]), static_cast<double>(hidden[3]),
                static_cast<double>(hidden[4]), static_cast<double>(hidden[5]), bits.Count(), BodyNumber(gPlayer));
        }
    }
    return true;
}

bool AnythingHidden() { return gHead.Pending() || gLimbs.Pending() || gTorso.hidden || gFar.scene || PartialPending(); }

void After(const Options& o, u64 self, bool shown) {
    if (shown) PutCameraBack();
    const bool switched = shown != gShown;
    gShown = shown;
    u8 matrices[view::kSize];
    if (!shown) {
        gSmooth.valid = false;
        EndTumble(false);
    } else if (float f[16]; Read(self + view::kNow, f) && !std::all_of(f, f + 16, [](float v) { return Finite(v); })) {      // must not stay
        Add(gCount.broken);
        gOn.store(false, std::memory_order_relaxed);
        SayAlways("error: the first-person view was not valid; first person was turned off");
    }
    // no motion blur from the jump between the two views
    if (switched && IsOf(self, kSMhCamera) && Ptr(Exe() + addr::kSMhCameraPtr) == self && Read(self + view::kNow, matrices))
        Write(self + view::kBefore, matrices);
    if (switched && shown) {
        Add(gCount.runs);
        gRunStart = gFrame;
        Say("first person starts: %s", gStartText);
    } else if (switched) {
        Say("first person ends after %lld frames; the camera now has field of view %.1f, near clip %.1f", gFrame - gRunStart,
            static_cast<double>(IsOf(gLastCamera, kUMhCamera) ? Get(gLastCamera + cam::kFov, kNotANumber) : kNotANumber),
            static_cast<double>(IsOf(gLastCamera, kUMhCamera) ? Get(gLastCamera + cam::kNear, kNotANumber) : kNotANumber));
    }

    const char* const off = gOn.load(std::memory_order_relaxed) ? "not first person now" : "first person off";
    const bool hide = gHideNow && gPlayer, visible = shown && gPlayer;
    const auto why = [&](const char* setting) { return hide || visible ? setting : off; };
    // the sheathed weapon: only where nothing but the weapons is shown, so the same request hides just them
    const bool sheathed = hide && o.hideSheathed && o.hideAllButWeapon && o.hideArms && Get<u8>(gPlayer + hunter::kDrawn, 1) == 0;
    if (hide && (o.hideBody || sheathed)) {      // the game's own request to draw nothing of the hunter; it clears both words in every frame
        u32 flags, keep;
        if (Read(gPlayer + hunter::kFlags, flags) && Read(gPlayer + hunter::kFlagsKeep, keep)) {
            if (!(flags & hunter::kHideAll)) Write(gPlayer + hunter::kFlags, flags | hunter::kHideAll);
            if (!(keep & hunter::kHideAll)) Write(gPlayer + hunter::kFlagsKeep, keep | hunter::kHideAll);
        }
    }
    // the transparencies count from the next frame on, so they are written already in the frame before first person starts
    if (hide && (o.hideHead || o.hideAllButWeapon)) HideHead(gPlayer);
    else ShowGroup(gHead, why("HideHead off"), false);
    if (hide && o.hideAllButWeapon) HideLimbs(gPlayer, o.hideArms);
    else ShowGroup(gLimbs, why("HideAllButWeapon off"), false);
    // the display bits count for this frame. whole: also with a mantle or a costume, because the arms in it go too
    const bool whole = o.hideAllButWeapon && o.hideArms, torso = visible && (o.hideUpperBody || o.hideAllButWeapon);
    if (torso && o.keepShoulders && !whole && !o.hideBody) HideChest(gPlayer, o.sharedWrite);
    else {
        ShowPartial(!torso ? visible ? "HideUpperBody off" : off : o.hideBody ? "HideBody on" : whole ? "HideArms on" : "KeepShoulders off", false);
        if (!torso) ShowTorso(visible ? "HideUpperBody off" : off, false);
        else if (!PartialPending()) HideTorso(gPlayer, whole);
    }
    if (visible && o.noSeeThrough) NoSeeThrough();
    FarView(o, visible);
}

void ShowEverything() {                          // the last chance: what cannot be put back now is given up
    ShowGroup(gHead, "stopped", true);
    ShowGroup(gLimbs, "stopped", true);
    NearAgain("stopped");
    ShowPartial("stopped", true);
    ShowTorso("stopped", true);
}

using MoveFn = void (*)(u64);
MoveFn gMove;

void OnMove(u64 self) {
    // one call at a time; a second one meanwhile passes straight through
    if (gBusy.exchange(1, std::memory_order_acquire)) return gMove(self);
    if (gStopping.load(std::memory_order_acquire) || !gReady.load(std::memory_order_acquire)) {
        if (AnythingHidden()) ShowEverything();
        gMove(self);
    } else {
        static Options o;
        AcquireSRWLockShared(&gOptionsLock);
        o = gOptions;
        ReleaseSRWLockShared(&gOptionsLock);
        ++gFrame;
        const bool shown = Before(o, self);
        gMove(self);
        After(o, self, shown);
    }
    gBusy.store(0, std::memory_order_release);
}

// ---------- the settings, on the game's thread ----------
// Some rows of the menu stand for other settings. gSeen is what such a row showed last: another value now means that the player changed the row.
double gSeen[kSettingCount];
bool gSettled;                                   // the settings were read once

bool RowMoved(int row) { return gSettled && gSettings[row].value != gSeen[row]; }
void Show(int row, double value) { gSettings[row].value = gSeen[row] = value; }
bool On(int setting) { return gSettings[setting].On(); }

// The rows that are grey in the menu while they do nothing.
const char* ZoomStays(bool) { return gSettings[kFov].value < 30 ? "" : nullptr; }
const char* NoSheathed(bool) { return On(kHideBody) || !On(kHideAllButWeapon) || !On(kHideArms) ? "" : nullptr; }
const char* NoShoulders(bool) {
    return On(kHideBody) || (On(kHideAllButWeapon) ? On(kHideArms) : !On(kHideUpperBody)) ? "" : nullptr;
}

enum { kWeaponOnly, kArmsAndWeapon, kEverything, kNothing, kOwnMix = -1 };
int BodyChoice() {                               // kOwnMix = only the ini file can make it, e.g. the upper body alone hidden
    if (On(kHideBody)) return kNothing;
    if (On(kHideAllButWeapon)) return On(kHideArms) ? kWeaponOnly : kArmsAndWeapon;
    return On(kHideHead) && !On(kHideUpperBody) ? kEverything : kOwnMix;
}
void ChooseBody(int choice) {                    // writes only the settings that count for the choice
    gSettings[kHideBody].value = choice == kNothing;
    if (choice == kNothing) return;
    gSettings[kHideAllButWeapon].value = choice != kEverything;
    if (choice != kEverything) gSettings[kHideArms].value = choice == kWeaponOnly;
    else {
        gSettings[kHideHead].value = 1;
        gSettings[kHideUpperBody].value = 0;
    }
}

// Whole numbers with commas or blanks between them; a pair is "table:number".
bool NextNumber(const char*& p, int& to) {
    p += std::strspn(p, " \t");
    char* end;
    const long n = std::strtol(p, &end, 10);
    if (end == p) return false;
    to = static_cast<int>(n);
    p = end + std::strspn(end, " \t");
    return true;
}
template <class F> void EachEntry(const char* text, F take) {
    for (const char* p = text; *p;) {
        const char* const end = p + std::strcspn(p, ",");
        if (!take(p)) Log("settings: \"%.*s\" is not understood and left out", static_cast<int>(end - p), p);
        p = *end ? end + 1 : end;
    }
}
void ReadLists(Options& o) {
    const auto ends = [](const char* p) { return !*p || *p == ','; };
    if (gAimText[std::strspn(gAimText, " ")])
        EachEntry(gAimText, [&](const char* p) {
            Camera c;
            if (!NextNumber(p, c.table) || *p++ != ':' || !NextNumber(p, c.number) || !ends(p)) return false;
            if (o.aimCount < static_cast<int>(std::size(o.aim))) o.aim[o.aimCount++] = c;
            return true;
        });
    if (gBlockedText[std::strspn(gBlockedText, " ")])
        EachEntry(gBlockedText, [&](const char* p) {
            int n = 0;
            do {
                if (!NextNumber(p, n)) return false;
                if (o.blockedCount < static_cast<int>(std::size(o.blocked))) o.blocked[o.blockedCount++] = n;
            } while (!ends(p));
            return true;
        });
}

void Changed() {
    if (!gSettled) gOn = On(kAtStart);           // later only the key and the box at the top of the page change it
    else if (RowMoved(kNow)) gOn = On(kNow);
    const bool moved = RowMoved(kStartRow) || RowMoved(kNoZoom) || RowMoved(kBody) || RowMoved(kSmoothingPercent) || RowMoved(kTumblePercent);
    if (RowMoved(kStartRow)) gSettings[kAtStart].value = gSettings[kStartRow].value;
    if (RowMoved(kNoZoom)) gSettings[kNoZoomDrawn].value = gSettings[kNoZoomSheathed].value = gSettings[kNoZoom].value;
    if (RowMoved(kBody)) ChooseBody(gSettings[kBody].I());
    if (RowMoved(kSmoothingPercent)) gSettings[kSmoothing].value = gSettings[kSmoothingPercent].value / 100;
    if (RowMoved(kTumblePercent)) gSettings[kTumble].value = gSettings[kTumblePercent].value / 100;
    if (moved) SettingChanged();
    Show(kNow, gOn);
    Show(kStartRow, On(kAtStart));
    Show(kNoZoom, On(kNoZoomDrawn) == On(kNoZoomSheathed) ? On(kNoZoomDrawn) : kSome);
    Show(kBody, BodyChoice());
    Show(kSmoothingPercent, std::round(gSettings[kSmoothing].value * 1e8) / 1e6);
    Show(kTumblePercent, std::round(gSettings[kTumble].value * 1e8) / 1e6);
    gSettled = true;

    static Options o;
    o = {.fov = gSettings[kFov].F(), .eyeUp = gSettings[kEyeUp].F(), .eyeForward = gSettings[kEyeForward].F(), .smoothing = gSettings[kSmoothing].F(),
         .tumble = gSettings[kTumble].F(), .nearClip = gSettings[kNearClip].F(), .drawDistance = gSettings[kDrawDistance].F(),
         .noZoomDrawn = On(kNoZoomDrawn), .noZoomSheathed = On(kNoZoomSheathed), .noSeeThrough = On(kNoSeeThrough), .lodFov = On(kLodFov),
         .offInSpecial = On(kOffInSpecial), .onlyBasic = On(kOnlyBasic), .align = On(kAlign), .hideHead = On(kHideHead),
         .hideUpperBody = On(kHideUpperBody), .hideAllButWeapon = On(kHideAllButWeapon), .hideArms = On(kHideArms), .hideBody = On(kHideBody),
         .hideSheathed = On(kHideSheathed),
         .keepShoulders = On(kKeepShoulders), .sharedWrite = On(kSharedWrite), .aim = {}, .blocked = {}, .aimCount = 0, .blockedCount = 0};
    ReadLists(o);
    AcquireSRWLockExclusive(&gOptionsLock);
    gOptions = o;
    ReleaseSRWLockExclusive(&gOptionsLock);
}

// ---------- the keys ----------
bool Held(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
bool GameInFrontNow() {
    DWORD process = 0;
    const HWND window = GetForegroundWindow();
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId();
}
struct Watched {
    int row, key;
    bool down;
    // true in the frame in which the key goes down. Ctrl and Alt must be as the setting says; Shift may be down, because it is the key to run
    bool Pressed(bool front) {
        const int now = gSettings[row].I();
        const bool held = front && (now & 0xFF) && Held(now & 0xFF);
        const bool went = held && !down && now == key;           // a key that was just chosen in the menu is still held
        down = held;
        key = now;
        return went && Held(VK_CONTROL) == !!(now & kCtrl) && Held(VK_MENU) == !!(now & kAlt) && (!(now & kShift) || Held(VK_SHIFT));
    }
} gToggle{kToggleKey, 0, false}, gMark{kMarkKey, 0, false};

void TellMark() {
    static int marks;
    const u64 system = Ptr(Exe() + addr::kSMhCameraPtr), camera = system ? Ptr(system + view::kCamera) : 0, player = MainPlayer();
    Action a;
    if (player) CurrentAction(player, a);
    Detail("MARK %d: stage %d, camera setting %d:%d, action %d:%d, state \"%s\"", ++marks, Stage(), camera ? Get<i32>(camera + cam::kTable, -1) : -1,
           camera ? Get<i32>(camera + cam::kNumber, -1) : -1, a.set, a.id, gState.load(std::memory_order_relaxed));
}

void StepKeys() {
    static int presses;
    const bool front = GameInFrontNow(), mark = gMark.Pressed(front), toggle = gToggle.Pressed(front);
    if (mark) TellMark();
    else if (toggle) {
        gOn = !gOn;
        Detail("key: first person %s (press %d)", gOn ? "on" : "off", ++presses);
    }
}

// ---------- the game's thread ----------
void Summary(const char* why) {
    static int last;
    const auto n = [](const std::atomic<int>& c) { return c.load(std::memory_order_relaxed); };
    if (n(gCount.firstPerson) == std::exchange(last, n(gCount.firstPerson))) return;
    Detail("summary (%s): first person %d frames in %d runs; the camera put back and read again: %d as saved, %d different; hidden %d, "
           "shown again %d, given up %d; hidden values that the game had set again %d; frames with the game's camera more than 5 m behind %d "
           "(at most %.0f cm); broken views %d",
           why, n(gCount.firstPerson), n(gCount.runs), n(gCount.backAsSaved), n(gCount.backDifferent), n(gCount.hidden), n(gCount.shown),
           n(gCount.given), n(gCount.setAgain), n(gCount.farEye), static_cast<double>(gCount.farEyeMost.load(std::memory_order_relaxed)),
           n(gCount.broken));
}

// The mod cannot work: said on the screen at the start and when the key is pressed.
void TellOff(float seconds) {
    char text[192];
    std::snprintf(text, sizeof text, "Hunt in First Person is off: %s", kOffText[gOff.load(std::memory_order_relaxed)].en);
    Notice(text, nullptr, seconds);              // the texts over the game are always in English
}

void OffTick() {
    const bool front = GameInFrontNow(), mark = gMark.Pressed(front), toggle = gToggle.Pressed(front);
    if (toggle && !mark) TellOff(8);
}

void Tick() {
    static double next;
    const double now = Seconds();
    gTickAt.store(now, std::memory_order_relaxed);
    StepKeys();
    if (gSettings[kNow].On() != gOn) Show(kNow, gOn);
    WriteLines();
    if (now < next) return;
    next = now + 60;
    Summary("60 s");
}

Off CheckGame() {
    u8 code[sizeof kMoveCode];
    if (!Read(Exe() + kMove, code)) return OtherCode;
    std::memcpy(code + kMoveCall, kMoveCode + kMoveCall, 4);
    if (std::memcmp(code, kMoveCode, sizeof code) != 0) return code[0] == 0xE9 || code[0] == 0xEB || code[0] == 0xFF ? OtherHook : OtherCode;
    return Get<u64>(Exe() + kSMhCamera + kMoveEntry * 8) == Exe() + kMove ? Works : OtherCode;
}

bool Start() {
    Off off = CheckGame();
    if (off == Works) {
        HookRequest hook{{Exe() + kMove, {}, kMoveCut}, reinterpret_cast<void*>(&OnMove), reinterpret_cast<void**>(&gMove), "camera",
                         HookState::Busy};
        std::memcpy(hook.spot.start, kMoveCode, sizeof hook.spot.start);
        if (!InstallHooks(&hook, 1)) off = NoHook;
        else if (hook.state != HookState::Ok) off = OtherHook;
    }
    gOff = off;
    gReady.store(off == Works, std::memory_order_release);
    if (off == Works) return true;
    Log("nothing is changed in the game: %s", kOffText[off].en);
    TellOff(15);
    return false;
}

void Stop() {
    gStopping.store(true, std::memory_order_release);
    if (!gBusy.exchange(1, std::memory_order_acquire)) {         // otherwise the camera call that runs now, or the next one, does it
        ShowEverything();
        gBusy.store(0, std::memory_order_release);
    }
    WriteLines();
    Summary("stopped");
}

void ShowState(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    const auto& off = kOffText[gOff.load(std::memory_order_relaxed)];
    if (*off.en) {
        std::snprintf(to, n, LWY_WARN "%s%s", ja ? "動いていません：" : "Off: ", ja ? off.ja : off.en);
        return;
    }
    char key[48], line[160];
    KeyName(gSettings[kToggleKey].I(), key, sizeof key);
    if (!gSettings[kToggleKey].I()) std::snprintf(line, sizeof line, "%s", ja ? "視点を切り替えるキーが決まっていません。" : "No key is set to switch the view.");
    else std::snprintf(line, sizeof line, ja ? "遊んでいる間は %s で切り替えられます。" : "%s switches the view while you play.", key);
    const char* const own = BodyChoice() != kOwnMix ? "" : ja ? "自分の見え方は、設定ファイルで決めた組み合わせです。"
                                                              : " What you see of yourself is your own mix from the ini file.";
    std::snprintf(to, n, "%s%s", line, own);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "HuntInFirstPerson", .version = MOD_VERSION, .splDll = "HuntInFirstPerson.dll",
    .titleEn = "Hunt in First Person", .titleJa = "一人称視点で狩る",
    .aboutEn = "See the hunt through your hunter's own eyes.", .aboutJa = "自分のハンターの目から見た視点で遊べます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .offTick = OffTick,
    .changedWhileOff = true};
