// Slinger Mega Barrel Bomb (SlingerMegaBarrel), the version for Stracker's Loader.
//
// Shoots a Mega Barrel Bomb with the slinger. A key (Delete) loads the slinger; then every aimed slinger shot of the own hunter carries a
// barrel. The game's own shot does the flying, the homing and the hit. The mod lets the game make one real Mega Barrel Bomb for it, carries
// that barrel behind the shot, puts it where the shot ended and lets the game blow it up. The bomb is taken from the pouch by the game's own
// function, and the pouch is counted before and after: exactly one less, or the mod stops until the next quest.
//
// One shot (struct Shot) goes through these steps:
//   Wait     the shot flies. The barrel is made only when the shot is far enough away: it would set the barrel off at the muzzle, and a shot
//            that ends within the shortest distance needs none
//   Setup    the barrel stands at the hunter's feet for a frame or two, because the game looks once for ground under it. Then no attack can
//            set it off any more
//   Fly      in each frame the barrel is put on the shot's path, 2.5 m behind it. It is paid once, as soon as a blast there would be farther
//            away than the shortest distance; when the shot ends before that it was a normal one, and its barrel is taken away
//   Land     the shot ended: the barrel goes there, and one frame passes so that the game has taken over the place
//   Blast    its fuse is lit, and the barrel is watched until it has blown up. The blast and its damage are the game's own
//
// Safety: every code place is compared with its known bytes at the start. A barrel is looked at again in every frame before anything is
// written to it: its class, its kind, its state, and the numbers that only a barrel of this mod has. One that is gone, or whose memory holds
// another barrel now, is forgotten and not written to. One that looks odd is taken away, and the mod stops until the next quest. Nothing is
// written while an area is being loaded.
//
// Sword & Shield: in Slinger Burst mode its aimed shots are bursts, which cannot carry a barrel. One byte of the action says so; it is 0 while
// a barrel can be shot and the game's 1 otherwise. The mode itself is left as it is, so SnsBurstFirst works together with this.
//
// MultiplyingMegaBarrels starts its chain at a barrel of this mod, because every fuse is noted for it (lwy_links.h). Neither needs the other.
#include "../../base/lwy_game.h"
#include "../../base/lwy_links.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
constexpr const char* kCostsEn[] = {"One from the pouch", "Pouch, then item box", "Nothing", nullptr};
constexpr const char* kCostsJa[] = {"ポーチの 1 個", "ポーチ、なければボックス", "何も使わない", nullptr};
enum Cost { kFromPouch, kPouchThenBox, kFree };

void State(char* to, int size, bool ja);
const char* CannotLoad(bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "Loaded", .flags = kMenuOnly | kKeep, .value = 0, .en = "Barrel loaded", .ja = "タル爆弾を装填",
     .helpEn = "While loaded, each aimed slinger shot carries a Mega Barrel Bomb. Each shot also uses one slinger ammo. The Sword & Shield's aimed "
               "slinger bursts become normal shots meanwhile. It is unloaded when you go back to town.",
     .helpJa = "装填している間は、狙って撃つスリンガーの弾が、大タル爆弾G になります。1 発ごとに、スリンガーの弾も 1 つ使います。"
               "片手剣で狙って撃つ強化撃ちは、その間、普通の弾になります。拠点に戻ると外れます。", .grey = CannotLoad},
    {.section = "Settings", .key = "Key", .kind = Kind::Key, .value = VK_DELETE, .en = "Key", .ja = "キー",
     .helpEn = "Loads and unloads the barrel.", .helpJa = "装填する・外すを切り替えます。"},
    {.section = "Settings", .key = "Cost", .kind = Kind::Choice, .value = kFromPouch, .en = "Each shot uses", .ja = "1 発ごとに使う物",
     .helpEn = "With \"Pouch, then item box\", one is taken from your item box when the pouch has none left, also in a quest.",
     .helpJa = "「ポーチ、なければボックス」は、ポーチになくなると、クエスト中でも、アイテムボックスから 1 個使います。",
     .choicesEn = kCostsEn, .choicesJa = kCostsJa},
    {.section = "Settings", .key = "MinDistance", .kind = Kind::Float, .value = 5, .low = 0, .high = 15, .step = 0.5,
     .en = "Shortest distance", .ja = "一番近い距離",
     .helpEn = "A shot that would blow up nearer to you than this stays a normal shot. The blast hurts you within about 4.5 m. "
               "Above 7 m, a barrel may show for a moment before such a shot ends.",
     .helpJa = "爆発がこれより近くになる弾は、普通の弾のままです。爆発は、4.5 m くらいまで自分にも当たります。"
               "7 m より長くすると、そういう弾でも、タル爆弾が一瞬見えることがあります。",
     .formatEn = "%.1f m", .formatJa = "%.1f m", .defaultEn = "5 m", .defaultJa = "5 m"},
    {.section = "Settings", .key = "ShowText", .value = 1, .en = "Text on the screen", .ja = "画面に文字を出す",
     .helpEn = "Shows the loaded bomb while you aim, and short messages.", .helpJa = "狙っている間、装填した爆弾と残りの数を出します。短い知らせも出ます。"},
};
enum { kEnabled, kState, kLoaded, kKey, kCost, kMinDistance, kShowText, kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);

float MinDistance() { return gSettings[kMinDistance].F() * 100.0f; }           // the game's units: 100 are one metre

// ---------- the game's code: the same places as the SharpPluginLoader version looks for ----------
constexpr u64 kShoot = 0x1F77CF0;                // shoot the slinger at the aimed point: (hunter), gives the flying shot
constexpr int kShootCut = 10;                    // the hook moves these whole instructions
constexpr u8 kShootStart[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x40, 0xC6, 0x81, 0x6E, 0xE1, 0x00,
                              0x00, 0x00, 0x48, 0x8B, 0xF9, 0xC7, 0x81, 0x98, 0x82, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00};
// make a placeable thing: (kind, floor, hunter). Compared behind its start, so that another mod may hook it (MultiplyingMegaBarrels does)
constexpr u64 kCreate = 0x16EB8D0, kCreateInside = kCreate + 0x22;
constexpr u8 kCreateCode[] = {0x44, 0x8B, 0xE2, 0x8B, 0xE9, 0x48, 0x85, 0xFF, 0x74, 0x30, 0x33, 0xF6, 0x8B, 0xDE};
constexpr u64 kUseItem = 0x1F5A9C0;              // use up an item of the pouch: (hunter, item, how many), as when a barrel is placed
constexpr u8 kUseItemStart[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83,
                                0xEC, 0x50, 0x8B, 0xF2, 0x48, 0x8B, 0xF9, 0x48, 0x8B, 0xD1, 0x41, 0x8B, 0xD8};
constexpr u64 kGiveItem = 0x18951E0;             // give or take an item: (item, how many, 0 = pouch or 1 = box, status), gives what was left over
constexpr u8 kGiveItemStart[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83,
                                 0xEC, 0x20, 0x49, 0x8B, 0xF9, 0x41, 0x8B, 0xE8, 0x8B, 0xF2, 0x8B, 0xD9, 0x81, 0xF9, 0x36, 0x07, 0x00, 0x00};
constexpr u64 kPlace = 0x2038C30;                // the hunter's place in the room: (hunter, which room)
constexpr u8 kPlaceStart[] = {0x44, 0x8B, 0xC2, 0x48, 0x8B, 0x91, 0x00, 0x26, 0x01, 0x00, 0x48, 0x8B, 0x0D, 0x5F, 0x60, 0xFD, 0x02, 0xE9};
constexpr u64 kBarrelUpdate = 0x1D1CEC0, kFuseTest = kBarrelUpdate + 0x1B;    // the barrel's own update blows it up when its fuse byte is 0
constexpr u8 kFuseTestCode[] = {0x48, 0x8B, 0x89, 0x58, 0x0C, 0x00, 0x00, 0x48, 0x85, 0xC9, 0x74, 0x06, 0xF6, 0x41,
                                0x0C, 0x0E, 0x75, 0x0D, 0x80, 0xBF, 0x70, 0x0C, 0x00, 0x00, 0x00, 0x75, 0x04, 0xB3, 0x01};
constexpr u64 kBlowUp = 0x1D1D500;               // blow up, unless it already did: (barrel). The second way to set it off
constexpr u8 kBlowUpStart[] = {0x40, 0x57, 0x48, 0x81, 0xEC, 0x30, 0x01, 0x00, 0x00, 0x83, 0xB9, 0xFC, 0x0B,
                               0x00, 0x00, 0x00, 0x48, 0x8B, 0xF9, 0x0F, 0x85, 0x93, 0x00, 0x00, 0x00};
// these two prove where the lock on the game's list of units is: addr::kLockEverything and addr::kSMhUnitPtr
constexpr u64 kLockFlagUse = 0x221909E, kLockOwnerUse = 0x16EBA24;
constexpr u8 kLockFlagCode[] = {0x80, 0x79, 0x30, 0x00, 0x48, 0x89, 0x74, 0x24, 0x50, 0x4C, 0x89, 0x74, 0x24, 0x58, 0x75, 0x09,
                                0x80, 0x3D, 0x53, 0xB0, 0xFA, 0x02, 0x00, 0x74, 0x0A, 0x48, 0x83, 0xC1, 0x08, 0xFF, 0x15,
                                0x3F, 0x9F, 0xBF, 0x00, 0x48, 0x69, 0xF5, 0xF8, 0x00, 0x00, 0x00, 0x4C, 0x8B, 0xF5};
constexpr u8 kLockOwnerCode[] = {0x8B, 0x4F, 0x20, 0xE8, 0x44, 0xAB, 0xC2, 0xFF, 0x4C, 0x8B, 0x4F, 0x28, 0x4D, 0x8B, 0xC6, 0x48,
                                 0x8B, 0x0D, 0x8E, 0x7E, 0xA3, 0x03, 0x8B, 0xD0, 0x40, 0x88, 0x74, 0x24, 0x20, 0xE8};

// method tables: the barrel (uGm017), the flying slinger shot (uShellSlinger)
constexpr u64 kBarrelTable = 0x345BB00, kStoneTable = 0x34CEEA0;
constexpr int kUpdateEntry = 50, kBlowUpEntry = 87;

const char *gOff = nullptr, *gNoPouch = nullptr, *gNoBox = nullptr, *gNoSecondWay = nullptr;       // why something cannot be used; null = it can

// ---------- the game's data ----------
// hunter
constexpr u64 kFloor = 0x6F2C, kHunterFlags = 0x8938, kAim = 0x893C, kCutscene = 0x561, kAmmoType = 0x8208, kAmmo = 0x7E20, kAmmoSize = 0x18,
              kNetReady = 0x8280, kLastShot = 0xDED8, kWeaponActions = addr::Hunter::kActions + addr::Actions::kLists + 3 * addr::Actions::kListSize;
constexpr i32 kNoAmmo = 0x1E;
// an action that fires the slinger; +0x56: 1 = a burst, 0 = a normal shot
constexpr u64 kActionOwner = 0x28, kIsBurst = 0x56;
// the flying shot
constexpr u64 kStoneOwner = 0xB40, kStoneDirection = 0xC30, kStoneFlown = 0xE24, kStoneEnd = 0x1B90, kStoneHitMonster = 0x3281, kStoneAmmo = 0x3414,
              kStoneMode = 0x3478;
// barrel
constexpr u64 kPosition = addr::Unit::kPosition, kTurn = addr::Unit::kRotation, kUnitState = addr::Unit::kState;
constexpr u64 kCollision = 0x878, kHealth = 0x888, kHealthNow = 0x64, kKind = 0x8D8, kFlags = 0x928, kFlags2 = 0x92C, kModel = 0xB98,
              kGrounded = 0xBD4, kNetNumber = 0xBE4, kBlast = 0xBFC, kNetMode = 0xC08, kOfHunter = 0xC20, kHolder = 0xC58, kFuse = 0xC70;
constexpr u32 kPlacedBit = 0x400000, kHittableBit = 2, kRemoveBit = 0x800;
constexpr i32 kMegaBarrel = 0x41, kMegaBarrelItem = 76;
constexpr int kTrainingArea = 504;

template <class T> T Get(u64 address, T otherwise = T{}) {
    T v;
    return Read(address, v) ? v : otherwise;
}

__attribute__((format(printf, 1, 2))) const char* Say(const char* format, ...) {        // good until 16 more texts were made
    static char text[16][512];
    static unsigned next;
    char* const to = text[next++ % 16];
    va_list args;
    va_start(args, format);
    std::vsnprintf(to, sizeof text[0], format, args);
    va_end(args);
    return to;
}

// ---------- places and directions ----------
struct V3 { float x = 0, y = 0, z = 0; };
struct Turn { float x, y, z, w; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float f) { return {a.x * f, a.y * f, a.z * f}; }
float Squared(V3 v) { return v.x * v.x + v.y * v.y + v.z * v.z; }
float Distance(V3 a, V3 b) { return std::sqrt(Squared(a - b)); }
bool Finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && Squared(v) < 1e12f; }
bool IsDirection(V3 v) { return Finite(v) && Squared(v) > 0.5f && Squared(v) < 2.0f; }
V3 Normal(V3 v) {
    const float length = std::sqrt(Squared(v));
    return {v.x / length, v.y / length, v.z / length};
}
const char* Text(V3 v) { return Say("(%.0f,%.0f,%.0f)", v.x, v.y, v.z); }

float Yaw(V3 d) { return d.x * d.x + d.z * d.z > 1e-8f ? std::atan2(d.x, d.z) : 0.0f; }
Turn Around(V3 axis, float angle) {
    const float s = std::sin(angle * 0.5f);
    return {axis.x * s, axis.y * s, axis.z * s, std::cos(angle * 0.5f)};
}
Turn Upright(V3 direction) { return Around({0, 1, 0}, Yaw(direction)); }

// spins about its long axis and tumbles over its front, like a thrown barrel
Turn Tumble(V3 direction, double seconds) {
    constexpr double kTumblesPerSecond = 2.5, kSpinsPerSecond = 1.5, kFull = 2 * 3.14159265358979323846;
    const float yaw = Yaw(direction);
    const Turn b = Around({0, 1, 0}, yaw + static_cast<float>(std::fmod(seconds * kSpinsPerSecond, 1.0) * kFull));
    const Turn a = Around({std::cos(yaw), 0, -std::sin(yaw)}, static_cast<float>(std::fmod(seconds * kTumblesPerSecond, 1.0) * kFull));
    const Turn t{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,       // first b, then a
                 a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    const float length = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z + t.w * t.w);
    return {t.x / length, t.y / length, t.z / length, t.w / length};
}

// the game places a barrel by its foot, which is this far under its middle
V3 FootOf(V3 middle, Turn t) {
    constexpr float kMiddle = 99;
    return middle - V3{2 * (t.x * t.y - t.w * t.z), 1 - 2 * (t.x * t.x + t.z * t.z), 2 * (t.y * t.z + t.w * t.x)} * kMiddle;
}

// Where the barrel's foot goes for the blast, 0.6 m before the place that was hit. The blast spreads from the foot, not from the middle.
V3 BlastPoint(V3 hit, V3 heading) { return hit - heading * 60.0f; }

// how far a place is from a hunter who stands at "feet": from the nearest point of the body, not only from the feet
float ToBody(V3 p, V3 feet) { return Distance(p, {feet.x, std::clamp(p.y, feet.y, feet.y + 170.0f), feet.z}); }

// The way of a shot. The shot has a hit sphere of about 0.55 m and would set off the barrel (a round body of 0.99 m) at the first touch, so
// the barrel's middle always stays kGap behind the shot.
constexpr float kGap = 250, kLeastGap = 200;     // never nearer than kLeastGap in a straight line, also in a curve
constexpr float kSafeStart = 350;                // the shot must be this far away before the barrel is made
class Flight {
public:
    void Begin(V3 start) {
        at_[0] = start;
        way_[0] = 0;
        count_ = 1;
    }
    float Length() const { return way_[count_ - 1]; }
    V3 Last() const { return at_[count_ - 1]; }
    void Add(V3 p) {
        const float step = Distance(p, Last());
        if (!(step > 0.01f)) return;
        if (count_ == kMost) {                   // the older half goes; the barrel is never that far behind
            count_ = kMost / 2;
            std::copy(at_ + kMost / 2, at_ + kMost, at_);
            std::copy(way_ + kMost / 2, way_ + kMost, way_);
        }
        at_[count_] = p;
        way_[count_] = way_[count_ - 1] + step;
        ++count_;
    }
    V3 Heading(V3 otherwise) const {             // the direction of the last piece
        if (count_ < 2) return otherwise;
        const V3 d = at_[count_ - 1] - at_[count_ - 2];
        return Squared(d) > 1e-6f ? Normal(d) : otherwise;
    }
    V3 BarrelMiddle(V3 heading) const {          // while the shot flies
        const V3 p = PointAt(Length() - kGap);
        return Distance(p, Last()) >= kLeastGap ? p : Last() - heading * kGap;
    }

private:
    static constexpr int kMost = 512;
    V3 PointAt(float way) const {
        int i = count_ - 1;
        while (i > 0 && way_[i - 1] > way) --i;
        if (i == 0 || way <= way_[0]) return at_[0];
        const float piece = way_[i] - way_[i - 1];
        if (!(piece > 0)) return at_[i];
        const float part = std::clamp((way - way_[i - 1]) / piece, 0.0f, 1.0f);
        return at_[i - 1] * (1 - part) + at_[i] * part;
    }
    V3 at_[kMost];
    float way_[kMost] = {};                      // the length of the path up to that point
    int count_ = 1;
};

// ---------- the state of the game ----------
bool Alive(u64 unit) { return unit && (Get<u8>(unit + kUnitState) & 0xE) != 0; }
bool PlaceOf(u64 unit, V3& p) { return unit && Read(unit + kPosition, p) && Finite(p); }

// The number of the map. false with the reason while something is being loaded.
bool StageNow(int& stage, const char*& why) {
    const u64 area = Singleton(addr::kSMhAreaPtr);
    if (!area) return why = "the area system was not found", false;
    u8 building, toTitle, pending, ready;
    i32 before;
    struct { i32 count; u8 jump[8], areas[8][8]; } list;
    static_assert(addr::Area::kJump == addr::Area::kAreaCount + 4 && addr::Area::kAreas == addr::Area::kAreaCount + 12 && sizeof list == 0x4C);
    if (!Read(area + addr::Area::kRebuild, building) || !Read(area + addr::Area::kToTitle, toTitle) ||
        !Read(area + addr::Area::kChangePending, pending) || !Read(area + addr::Area::kStage, stage) ||
        !Read(area + addr::Area::kStageBefore, before) || !Read(area + addr::Area::kAreaCount, list))
        return why = "the area cannot be read", false;
    u64 jump, last;
    std::memcpy(&jump, list.jump, 8);
    if (pending) why = "stage change";
    else if (building) why = "the areas are being built";
    else if (toTitle) why = "back to the title";
    else if (before != stage) why = "the stage has just changed";
    else if (jump) why = "area change";
    else if (list.count < 1) why = "no area";
    else {
        std::memcpy(&last, list.areas[std::min(list.count, 8) - 1], 8);
        if (Plausible(last) && Read(last + addr::Area::kAreaLoaded, ready) && ready) return true;
        why = "the area is loading";
    }
    return false;
}

// maps to hunt in: the regions and the Guiding Lands, the arenas and the special maps, and the training area. Not towns and rooms.
bool IsHuntingStage(int stage) { return (stage > 100 && stage < 300) || (stage >= 401 && stage < 500) || stage == kTrainingArea; }

bool IsAiming(u64 hunter) { return (Get<u32>(hunter + kAim) & 8) != 0; }
bool InCutscene(u64 hunter) { return Get<u8>(hunter + kCutscene, 1) != 0; }

// the game's own question before a shot: nothing left of the loaded type (kNoAmmo has a count too, always 0), and no capture net
bool SlingerEmpty(u64 hunter) {
    i32 type, count;
    u8 net;
    return Read(hunter + kAmmoType, type) && type >= 0 && type <= kNoAmmo &&
           Read(hunter + kAmmo + static_cast<u32>(type) * kAmmoSize, count) && count < 1 && Read(hunter + kNetReady, net) && net == 0;
}

struct Doing { Action number; char name[96] = ""; };     // what the hunter is doing, for example "Common::RUN"; "" when it cannot be read
Doing DoingNow(u64 hunter) {
    Doing d;
    if (CurrentAction(hunter, d.number)) ActionName(hunter, d.number.set, d.number.id, d.name, sizeof d.name);
    return d;
}

// Riding, climbing, jumping and the like: a shot from there stays a normal one. The words are parts of the game's action names.
bool OnFoot(const char* action) {
    if (!*action) return false;
    const char* p = std::strstr(action, "::");
    for (p = p ? p + 2 : action;; ++p) {
        const std::size_t n = std::strcspn(p, "_");
        for (const char* word : {"RIDE", "WALL", "FALL", "AIR", "JUMP", "TARZAN", "GLIDER", "STICK", "ROPE", "CLIMB", "POLE"})
            if (std::strlen(word) == n && !std::strncmp(p, word, n)) return false;
        p += n;
        if (!*p) return true;
    }
}

// Does an aimed shot fire a slinger burst from this action? The Sword & Shield in Slinger Burst mode, and the Lance that aims from behind its
// shield. Other weapons aim and shoot normally; their bursts are attacks.
bool BeginsWith(const char* text, const char* with) { return !std::strncmp(text, with, std::strlen(with)); }
bool SnsBurstAim(const char* action) { return BeginsWith(action, "WP_01::SLINGER_WP_ON_"); }
bool GuardBurstAim(const char* action) { return BeginsWith(action, "WP_06::GUARD_SLINGER_"); }

// ---------- the Sword & Shield's aimed bursts ----------
// With a drawn weapon, aiming and shooting is the same action for every weapon, and one byte of it says whether it fires a normal shot or a
// burst. Only the Sword & Shield's two shooting actions have it set, and they are used in its Slinger Burst mode. The game makes new actions,
// with the byte set, whenever the weapon changes. An action is written only while it is in the hunter's own list and looks as expected.
struct BurstAction { u32 number; u64 table; };
constexpr BurstAction kBurstActions[] = {{46, 0x337DE88}, {47, 0x337DEF0}};
u64 gMadeNormal[std::size(kBurstActions)];       // actions whose byte is 0 because of this mod
bool gBurstsNormal;                              // the Sword & Shield is in use, and its aimed shots are normal ones now

u64 FindBurstAction(u64 hunter, const BurstAction& which) {        // 0 with another weapon, or when it does not look as expected
    const u64 list = Ptr(hunter + kWeaponActions);
    if (!list || static_cast<i32>(which.number) >= Get<i32>(hunter + kWeaponActions + addr::Actions::kListCount)) return 0;
    const u64 action = Ptr(list + which.number * 8ull);
    u64 owner;
    return action && Get<u64>(action) == Exe() + which.table && Read(action + kActionOwner, owner) && (owner == hunter || owner == 0) ? action : 0;
}

// Every frame: normal = a barrel can be shot now
void SetBursts(u64 hunter, bool normal) {
    if (!hunter) return;
    bool all = true, wrote = false;
    for (std::size_t i = 0; i < std::size(kBurstActions); ++i) {
        const u64 action = FindBurstAction(hunter, kBurstActions[i]);
        u8 burst;
        if (!action || !Read(action + kIsBurst, burst)) {
            all = false;
            continue;
        }
        u64& mine = gMadeNormal[i];
        if (action != mine) mine = 0;            // new actions: the game has deleted the old ones
        if (normal) {
            if (burst == 1 && Write(action + kIsBurst, u8{0})) {
                mine = action;
                wrote = true;
            } else if (burst != 0) all = false;
        } else if (mine) {
            if (burst == 0) {
                if (!Write(action + kIsBurst, u8{1})) continue;
                wrote = true;
            }
            mine = 0;
        }
    }
    gBurstsNormal = normal && all;
    if (wrote) Detail("Sword & Shield: an aimed burst is %s", normal ? "a normal shot now" : "a burst again");
}

// ---------- the hook on "shoot the slinger" (any thread of the game) ----------
// It only notes which shot the function made. The function also runs for the other hunters in the room. Only the own hunter's shots are
// noted, one after the other, so there is one writer and one reader.
struct NewShot { u64 stone; double at; V3 start; u32 thread; };                // start: as far as it is known in the hook
constexpr u32 kNotes = 8;
u64 (*gShoot)(u64 hunter);
NewShot gNew[kNotes];
std::atomic<u32> gWritten{0}, gTaken{0};
std::atomic<u64> gOwnHunter{0};                  // 0 = note nothing
std::atomic<bool> gArmed{false};                 // a barrel is loaded
std::atomic<int> gCalls{0}, gNoted{0}, gLost{0}; // for the log

u64 OnShoot(u64 hunter) {
    const u64 stone = gShoot(hunter);
    if (!hunter || hunter != gOwnHunter.load(std::memory_order_acquire)) return stone;
    gCalls.fetch_add(1, std::memory_order_relaxed);
    if (!stone || !gArmed.load(std::memory_order_acquire)) return stone;
    const u32 n = gWritten.load(std::memory_order_relaxed);
    if (n - gTaken.load(std::memory_order_acquire) >= kNotes) {
        gLost.fetch_add(1, std::memory_order_relaxed);
        return stone;
    }
    gNew[n % kNotes] = {stone, Seconds(), Get<V3>(stone + kPosition), GetCurrentThreadId()};
    gWritten.store(n + 1, std::memory_order_release);
    gNoted.fetch_add(1, std::memory_order_relaxed);
    return stone;
}

bool TakeShot(NewShot& shot) {                   // game thread
    const u32 n = gTaken.load(std::memory_order_relaxed);
    if (n == gWritten.load(std::memory_order_acquire)) return false;
    shot = gNew[n % kNotes];
    gTaken.store(n + 1, std::memory_order_release);
    return true;
}

void ForgetNotes() { for (NewShot s; TakeShot(s);) {} }

// ---------- the flying shot ----------
struct Stone { V3 at, direction; float flown = 0; bool ended = false, hitMonster = false; };

bool ReadStone(u64 stone, u64 hunter, Stone& s) {        // false when there is no such shot of this hunter (any more)
    u64 owner;
    u8 end, monster;
    if (Get<u64>(stone) != Exe() + kStoneTable || !Alive(stone) || !Read(stone + kStoneOwner, owner) || owner != hunter) return false;
    if (!PlaceOf(stone, s.at) || !Read(stone + kStoneDirection, s.direction) || !Read(stone + kStoneFlown, s.flown) ||
        !Read(stone + kStoneEnd, end) || !Read(stone + kStoneHitMonster, monster))
        return false;
    s.ended = (end & 1) != 0;
    s.hitMonster = monster != 0;                 // set by the game when the shot hits any monster, never cleared
    return std::isfinite(s.flown);
}

const char* WhyNotNormal(u64 stone, u64 hunter) {        // why this shot cannot carry a barrel, or null
    u64 table, owner;
    i32 mode;
    if (!Read(stone, table)) return "the shot cannot be read";
    if (table != Exe() + kStoneTable) return "another kind of shot";
    if (!Read(stone + kStoneOwner, owner) || owner != hunter) return "not the hunter's own shot";
    if (!Read(stone + kStoneMode, mode) || mode != 0) return "a slinger burst or claw shot";
    return nullptr;
}

// ---------- the barrel ----------
enum class Look { Ready, NotReady, Blown, Removed, Gone, Odd };

// Only a barrel of this mod has a hunter but no number in the room. Barrels that hunters place and those of MultiplyingMegaBarrels have one.
bool HasOwnNumbers(u64 b) {
    i32 mode, place;
    return Read(b + kNetMode, mode) && mode == 0 && Read(b + kOfHunter, place) && place >= 0 && place <= 3;
}
bool IsOurs(u64 b) { return Get<u64>(b) == Exe() + kBarrelTable && Get<i32>(b + kKind) == kMegaBarrel && HasOwnNumbers(b); }

// What a barrel looks like right now. To be asked in every frame before something is written to it.
// fresh: a barrel that was just made; the last thing its setup does is to let it be hit.
Look LookAt(u64 b, bool fresh = false) {
    i32 kind, blast, state, grounded;
    u32 flags, flags2;
    u8 fuse[2];                                  // the fuse, and "the blast is done"
    u64 holder;
    float health;
    if (Get<u64>(b) != Exe() + kBarrelTable || !Alive(b)) return Look::Gone;
    if (!Read(b + kKind, kind) || !Read(b + kBlast, blast) || !Read(b + kFlags2, flags2) || !Read(b + kFlags, flags) || !Read(b + kFuse, fuse) ||
        !Read(b + kUnitState, state) || !Read(b + kGrounded, grounded) || !Read(b + kHolder, holder))
        return Look::Gone;
    if (blast != 0 || fuse[1]) return Look::Blown;
    if (flags2 & kRemoveBit) return Look::Removed;
    if (!HasOwnNumbers(b)) return Look::Gone;    // the game has put another barrel into this memory
    if (kind != kMegaBarrel || holder) return Look::Odd;
    if (state != 8 || !Ptr(b + kCollision) || !Ptr(b + kModel) || grounded != 1 || (fresh && !(flags & kHittableBit))) return Look::NotReady;
    const u64 body = Ptr(b + kHealth);
    if (!body || !Read(body + kHealthNow, health)) return Look::Odd;
    if (!(health > 0)) return Look::Blown;       // hit in this very frame
    return fuse[0] == 1 ? Look::Ready : Look::Odd;
}

const char* BarrelText(u64 b) {
    V3 p;
    if (!Read(b + kPosition, p)) return "unreadable";
    return Say("%s, state %d, 928 %X, 92C %X, BD4 %d, BFC %d, C08 %d, C20 %d, C70 %d, C71 %d, health %.3g, at (%.0f,%.0f,%.0f)",
               Get<u64>(b) == Exe() + kBarrelTable ? "barrel" : "not a barrel", Get<i32>(b + kUnitState), Get<u32>(b + kFlags), Get<u32>(b + kFlags2),
               Get<i32>(b + kGrounded), Get<i32>(b + kBlast), Get<i32>(b + kNetMode), Get<i32>(b + kOfHunter), Get<u8>(b + kFuse),
               Get<u8>(b + kFuse + 1), Get<float>(Ptr(b + kHealth) + kHealthNow), p.x, p.y, p.z);
}

// the game takes it away without a blast
bool Remove(u64 b) {
    u32 flags;
    return Get<u64>(b) == Exe() + kBarrelTable && Read(b + kFlags2, flags) && Write(b + kFlags2, flags | kRemoveBit);
}

// From now on no attack can set it off, neither a monster's nor the hunter's next shot: the first thing the game's hit code asks is this bit.
// The fuse does not need it.
bool Protect(u64 b) {
    u32 flags;
    return Read(b + kFlags, flags) && Write(b + kFlags, flags & ~kHittableBit);
}

bool Move(u64 b, V3 foot, Turn turn) { return Finite(foot) && Write(b + kPosition, foot) && Write(b + kTurn, turn); }

// The barrel's own update blows it up in the next frame. Only while LookAt says Ready.
bool LightFuse(u64 b) { return Write(b + kFuse, u8{0}); }

// the second way, when the fuse did nothing
bool BlowUp(u64 b) {
    if (gNoSecondWay || (Get<u8>(b + kFuse, 1) == 0 && !Write(b + kFuse, u8{1})) || LookAt(b) != Look::Ready) return false;
    reinterpret_cast<void (*)(u64)>(Exe() + kBlowUp)(b);
    return true;
}

const char* WhyNotNow() {                        // null when a unit may be made right now
    const u64 owner = Singleton(addr::kSMhUnitPtr);
    u8 own, all;
    if (!owner || !Read(owner + 0x30, own) || !Read(Exe() + addr::kLockEverything, all)) return "the unit list cannot be read";
    return own == 1 && all == 0 ? nullptr : Say("the unit list is in an unusual state (%d, %d)", own, all);
}

// Makes one Mega Barrel Bomb of the hunter's at a place on the ground and fills in what the game's own placing fills in. Uses up no item.
// 0 with the reason when it did not work. The barrel is ready one or two frames later.
// Its number in the room stays 0: it is not one of the two barrels that the other players' games know by number.
u64 Create(u64 hunter, V3 feet, V3 direction, const char*& why) {
    i32 floor, hadPlace, number, mode;
    u32 flags;
    if (!Read(hunter + kFloor, floor) || floor < 0 || floor > 15) return why = "the hunter's floor number is not usable", 0;
    const i32 place = reinterpret_cast<i32 (*)(u64, i32)>(Exe() + kPlace)(hunter, 0x80);
    if (place < 0 || place > 3) return why = Say("the hunter's place is %d", place), 0;
    const bool placed = (Get<u32>(hunter + kHunterFlags) & 1) != 0;
    const u64 b = reinterpret_cast<u64 (*)(i32, i32, u64)>(Exe() + kCreate)(kMegaBarrel, floor, hunter);
    if (!b || Get<u64>(b) != Exe() + kBarrelTable) return why = "the game made no barrel", 0;
    const struct { V3 at; float one; Turn turn; } start{feet, 0, Upright(direction)};
    static_assert(sizeof start == 0x20 && kTurn == kPosition + 0x10);
    if (!Read(b + kOfHunter, hadPlace) || hadPlace != -1 || !Read(b + kNetNumber, number) || number != 0 || !Read(b + kNetMode, mode) || mode != 0 ||
        !Read(b + kFlags, flags))
        why = "the new barrel is not as expected";
    else if (!Write(b + kPosition, start) || !Write(b + kOfHunter, place) || (placed && !Write(b + kFlags, flags | kPlacedBit)))
        why = "the new barrel could not be written";
    else return b;
    Remove(b);
    return 0;
}

// ---------- the note for MultiplyingMegaBarrels ----------
links::Fuses gFuses{SRWLOCK_INIT, 0, {}};

void NoteFuse(u64 barrel, links::ShotEnd end) {  // right before the fuse is lit: the blast may come at once on another thread
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    AcquireSRWLockExclusive(&gFuses.lock);
    gFuses.note[gFuses.written % links::Fuses::kMost] = {barrel, now.QuadPart, end, 0};
    ++gFuses.written;
    ReleaseSRWLockExclusive(&gFuses.lock);
}

void ForgetFuses() {
    AcquireSRWLockExclusive(&gFuses.lock);
    std::memset(gFuses.note, 0, sizeof gFuses.note);
    ReleaseSRWLockExclusive(&gFuses.lock);
}

// ---------- items ----------
struct Slot { u64 table; i32 id, count; };
constexpr u64 kPouchAt = 0x38080, kBoxAt = 0x38A08;      // in cUserData
constexpr int kPouchSlots = 24, kBoxSlots = 200;

u64 UserData() {                                 // the save data in use; 0 when there are none or a check fails
    static u64 size;                             // of the class, from the game's own description of it
    u32 v;
    if (!size)
        if (const u64 info = FindClass("cUserData"); info && Read(info + addr::Dti::kSize, v)) size = (v & 0x7FFFFFu) * 4ull;
    const u64 all = Singleton(addr::kSUserDataPtr);
    i32 slot;
    if (!all || size < kBoxAt + kBoxSlots * sizeof(Slot) || !Read(all + addr::Save::kSlot, slot) || slot < 0 || slot > 2) return 0;
    const u64 first = Ptr(all + addr::Save::kData);
    return first ? first + static_cast<u32>(slot) * size : 0;
}

int CountBarrels(u64 at, int slots) {            // Mega Barrel Bombs in the item pouch or in the box, -1 when that cannot be read
    Slot slot[kBoxSlots];
    const u64 data = UserData();
    if (!data || !Read(data + at, slot, static_cast<std::size_t>(slots) * sizeof(Slot)) || !slot[0].table) return -1;
    int sum = 0;
    for (int i = 0; i < slots; ++i) {
        const Slot& s = slot[i];
        if (s.table != slot[0].table || s.id < 0 || s.id > 10000 || s.count < 0 || s.count > 9999) return -1;
        if (s.id == kMegaBarrelItem) sum += s.count;
    }
    return sum;
}
int InPouch() { return CountBarrels(kPouchAt, kPouchSlots); }
int InBox() { return CountBarrels(kBoxAt, kBoxSlots); }

// ---------- what a shot costs ----------
constexpr int kEndless = 0x7FFFFFFF;
u64 gHunter;
int gStage = -1, gBombs = -1;                    // gBombs: that the next shots can use; kEndless, or -1 when the pouch cannot be read
double gCountAt;                                 // when they are counted again
int gBombsUsed;

// also in the training area: the game itself uses up nothing there
bool CostsNothing() { return gSettings[kCost].I() == kFree || gStage == kTrainingArea; }
bool MayUseBox() { return gSettings[kCost].I() == kPouchThenBox && !gNoBox; }
bool CannotPay() { return !CostsNothing() && gNoPouch && !MayUseBox(); }

int CountBombs() {
    if (CostsNothing()) return kEndless;
    const int pouch = gNoPouch ? 0 : InPouch();
    if (!MayUseBox()) return pouch;
    const int box = InBox();
    return pouch < 0 || box < 0 ? -1 : pouch + box;
}

// Takes one bomb. The game's functions tell nothing when the item is not there, so the count before and after decides.
// false: not taken; empty = there was none left.
bool Pay(const char*& text, bool& empty) {
    empty = false;
    gCountAt = 0;                                // the count on the screen follows at once
    if (CostsNothing()) return text = "costs nothing", true;
    const int before = gNoPouch ? 0 : InPouch();
    if (before < 0) return text = "the pouch cannot be read", false;
    if (before > 0) {
        reinterpret_cast<void (*)(u64, i32, i32)>(Exe() + kUseItem)(gHunter, kMegaBarrelItem, 1);
        const int after = InPouch();
        const bool taken = after == before - 1;
        gBombsUsed += taken;
        text = Say("%spouch %d -> %d", taken ? "" : "the bomb could not be taken from the pouch: ", before, after);
        return taken;
    }
    if (MayUseBox()) {
        const int box = InBox();
        if (box < 0) return text = "the item box cannot be read", false;
        if (box > 0) {
            const int left = reinterpret_cast<i32 (*)(i32, i32, i32, i32*)>(Exe() + kGiveItem)(kMegaBarrelItem, -1, 1, nullptr);
            const int after = InBox();
            const bool taken = after == box - 1;
            gBombsUsed += taken;
            text = Say("%sbox %d -> %d (answer %d)", taken ? "" : "the bomb could not be taken from the box: ", box, after, left);
            return taken;
        }
    }
    text = "no Mega Barrel Bomb left";
    empty = true;
    return false;
}

bool HasBomb(const char*& why);                  // is there still a bomb for this shot

// ---------- one shot that carries a barrel ----------
enum class Step { Wait, Setup, Fly, Land, Blast, Done };
constexpr const char* kStepNames[] = {"Wait", "Setup", "Fly", "Land", "Blast", "Done"};
enum Outcome { kNone, kBlew, kBlownEarly, kTooClose, kNoGround, kNoBomb, kRemoved, kGone, kProblem, kOutcomes };
constexpr const char* kOutcomeNames[] = {"none", "blew up", "blown early", "too close", "no ground", "no bomb", "removed", "lost", "problem"};
static_assert(std::size(kOutcomeNames) == kOutcomes);

struct Shot {
    static constexpr double kLongestFlight = 2.5;        // seconds; the game's shots fly 40 m in 0.8 to 1.4 s
    static constexpr double kLongestFrame = 0.1;         // a frame counts for no more than this: the shot hardly moves while the game hangs
    static constexpr double kLongestTurn = 1 / 30.0;     // the barrel turns on by no more than this in a frame: a sudden turn could bring it to the shot
    static constexpr double kLongestWait = 10;           // seconds by the clock, whatever the frames were like
    static constexpr double kLatestStart = 0.25;         // seconds after the shot; the next barrel shot comes after 0.4 s or later
    static constexpr double kLongestSetup = 1.0;
    static constexpr int kSetupFrames = 12, kWatchFrames = 5;
    static constexpr float kFastest = 6000;              // units per second
    static constexpr float kRange = 4000;                // the game's shots end after this way when they hit nothing

    int number = 0;
    u64 stone = 0, hunter = 0, barrel = 0;
    Step step = Step::Wait;
    Outcome outcome = kNone;
    const char* problem = "";                            // kProblem: why; the mod stops for the quest
    bool paid = false;
    V3 blastAt;

    double firedAt = 0, seenAt = 0, stepAt = 0, turning = 0;             // seenAt: when the shot was read last
    double frameAt = 0, inFlight = 0;                    // seconds since the shot, without the time the game hung
    V3 direction, end;
    float flown = -1;
    bool seen = false, ended = false, secondWay = false;
    links::ShotEnd how = links::RanOut;
    int frames = 0;                                      // ticks in this step
    float nearest = 1e9f;                                // the smallest distance between the shot and the barrel, for the log
    Flight path;

    void Begin(int n, u64 ofHunter, u64 ofStone, V3 start, V3 towards, double at) {
        number = n;
        hunter = ofHunter;
        stone = ofStone;
        direction = towards;
        firedAt = seenAt = stepAt = frameAt = at;
        path.Begin(start);
    }

    void Frame(double now, V3 hunterAt) {
        if (step == Step::Done) return;
        inFlight += std::clamp(now - frameAt, 0.0, kLongestFrame);
        turning += std::clamp(now - frameAt, 0.0, kLongestTurn);
        frameAt = now;
        Follow(now);
        ++frames;
        switch (step) {
        case Step::Wait: Wait(now, hunterAt); break;
        case Step::Setup: Setup(now); break;
        case Step::Fly: Fly(now, hunterAt); break;
        case Step::Land: Land(now); break;
        case Step::Blast: Watch(now); break;
        case Step::Done: break;
        }
    }

    void TakeAway(const char* why) {                     // the mod stops: the game takes the barrel away without a blast
        if (step == Step::Done) return;
        const Look look = barrel ? LookAt(barrel) : Look::Gone;
        if (look == Look::Ready || look == Look::NotReady || look == Look::Odd) Remove(barrel);
        Finish(kRemoved, why);
    }

    void Finish(Outcome o, const char* why) {
        if (step == Step::Done) return;
        Detail("#%d DONE, %s, in step %s%s: %s%s", number, kOutcomeNames[o], kStepNames[static_cast<int>(step)], paid ? ", paid" : "", why,
               ended ? "" : "; the shot was still flying");
        step = Step::Done;
        outcome = o;
    }

private:
    bool TooLong(double now) const { return inFlight > kLongestFlight || now - firedAt > kLongestWait; }

    // Reads where the shot is, until it ended. The game may free it and use its memory again, for example for the next shot; then its distance
    // counter falls or its place jumps, and it counts as ended at its last place.
    void Follow(double now) {
        if (ended) return;
        if (TooLong(now)) return End(barrel ? path.BarrelMiddle(direction) : path.Last(), links::RanOut, "it flew too long");
        const double passed = std::max(0.0, now - seenAt);
        Stone s;
        bool there = ReadStone(stone, hunter, s);
        if (there && (s.flown < flown - 1 || static_cast<double>(Distance(s.at, path.Last())) > passed * static_cast<double>(kFastest) + 500)) {
            if (!seen && !s.ended && s.flown <= 0 && now - firedAt < 0.3) return;      // the game has not put it at the muzzle yet
            there = false;
        }
        if (!there) {
            const float further = seen ? static_cast<float>(std::min(50.0, passed * 1500)) : 0;         // half a frame further than it was seen last
            return End(path.Last() + path.Heading(direction) * further, flown < kRange - 300 ? links::HitSomething : links::RanOut,
                       seen ? "it is gone" : "it was gone at the first look");
        }
        path.Add(s.at);
        if (IsDirection(s.direction)) direction = Normal(s.direction);
        if (!seen) Detail("#%d first look %.0f ms after the shot: at %s, flown %.0f", number, (now - firedAt) * 1000, Text(s.at), s.flown);
        seen = true;
        seenAt = now;
        flown = s.flown;
        if (!s.ended) return;
        if (std::max(s.flown, path.Length()) >= kRange - 30) End(s.at, links::RanOut, "it reached the end of its range");
        else if (s.hitMonster) End(s.at, links::HitSomething, "it hit a monster");
        else End(s.at, links::HitNoMonster, "it hit something, no monster");
    }

    void End(V3 at, links::ShotEnd as, const char* text) {
        ended = true;
        how = as;
        end = at;
        Detail("#%d shot ended %.3f s after the start (last seen), path %.0f, at %s: %s; barrel step %s", number, seenAt - firedAt, path.Length(),
               Text(at), text, kStepNames[static_cast<int>(step)]);
    }

    // where the barrel blows up when the shot ends where it is now
    V3 BlastHere() const { return BlastPoint(ended ? end : path.Last(), path.Heading(direction)); }

    void Wait(double now, V3 hunterAt) {
        const float away = ToBody(BlastHere(), hunterAt);
        if (ended) {
            if (away < MinDistance()) return Finish(kTooClose, Say("the blast would be %.0f from the hunter", away));
        } else if (path.Length() < kSafeStart || (away < MinDistance() && now - firedAt < kLatestStart)) return;
        const char* why = nullptr;
        if (!HasBomb(why)) return Finish(kNoBomb, why);
        if (const char* busy = WhyNotNow()) {
            if (TooLong(now)) Fail(busy);
            return;
        }
        barrel = Create(hunter, hunterAt, direction, why);
        if (!barrel) return Fail(why);
        Next(Step::Setup, now);
        Detail("#%d barrel made at the hunter's feet %s, shot %s, %.0f away: %s", number, Text(hunterAt), ended ? "already ended" : "flies",
               path.Length(), BarrelText(barrel));
    }

    void Setup(double now) {
        switch (LookAt(barrel, true)) {
        case Look::Ready: break;
        case Look::NotReady:
            if (frames >= kSetupFrames && now - stepAt > kLongestSetup) RemoveAndFail("the barrel did not get ready");
            return;
        case Look::Removed: return Finish(kNoGround, "the game found no ground under it");
        case Look::Blown: return Finish(kBlownEarly, "at the hunter's feet");
        case Look::Gone: return Finish(kGone, "the barrel is gone before it was ready");
        case Look::Odd: return RemoveAndFail("the barrel looks odd");
        }
        if (!Protect(barrel)) return RemoveAndFail("the barrel could not be protected");
        Detail("#%d barrel ready after %d frames, %.0f ms", number, frames, (now - stepAt) * 1000);
        turning = 0;
        Next(Step::Fly, now);                            // the first move is in the next frame
    }

    bool PayWhenFar(V3 hunterAt) {                       // false: this shot has no barrel any more
        if (paid) return true;
        const float away = ToBody(BlastHere(), hunterAt);
        if (away < MinDistance()) {
            if (!ended) return true;                     // not decided yet
            Remove(barrel);
            Finish(kTooClose, Say("the blast would be %.0f from the hunter", away));
            return false;
        }
        const char* text = nullptr;
        bool empty;
        paid = Pay(text, empty);
        Detail("#%d a blast would be %.0f from the hunter: %s", number, away, text);
        if (paid) return true;
        Remove(barrel);
        if (empty) Finish(kNoBomb, text);
        else Fail(text);
        return false;
    }

    void Fly(double now, V3 hunterAt) {
        if (!StillThere("in the air") || !PayWhenFar(hunterAt)) return;
        if (ended) {
            blastAt = BlastHere();
            if (!Move(barrel, blastAt, Upright(direction))) return Fail("the barrel could not be moved");
            return Next(Step::Land, now);
        }
        const V3 middle = path.BarrelMiddle(path.Heading(direction));
        const Turn turn = Tumble(direction, turning);
        if (!Move(barrel, FootOf(middle, turn), turn)) return Fail("the barrel could not be moved");
        const float gap = Distance(middle, path.Last());
        nearest = std::min(nearest, gap);
        if (frames <= 3 || frames % 16 == 0)
            Detail("#%d fly %d: shot at %s, path %.0f, counter %.0f, barrel %.0f behind", number, frames, Text(path.Last()), path.Length(), flown,
                   gap);
    }

    void Land(double now) {
        if (!StillThere("where the shot ended")) return;
        NoteFuse(barrel, how);
        if (!LightFuse(barrel)) return Fail("the fuse could not be lit");
        Next(Step::Blast, now);
        Detail("#%d fuse lit %.3f s after the shot: %s", number, now - firedAt, BarrelText(barrel));
    }

    void Watch(double now) {
        const Look look = LookAt(barrel);
        if (look == Look::Blown || look == Look::Gone || look == Look::Removed)
            return Finish(look == Look::Blown ? kBlew : kGone,
                          Say("%s %s%d frames (%.0f ms) after the fuse, nearest to the shot %.0f: %s",
                              look == Look::Blown ? "blew up" : "the barrel is gone without a blast that was seen,",
                              secondWay ? "the second way " : "", frames, (now - stepAt) * 1000, nearest < 1e9f ? nearest : 0, BarrelText(barrel)));
        if (frames < kWatchFrames) return;
        if (!secondWay) {
            secondWay = true;
            Detail("#%d the fuse did nothing in %d frames: %s", number, frames, BarrelText(barrel));
            if (BlowUp(barrel) || LookAt(barrel) == Look::Blown) {
                frames = 0;
                return;
            }
        }
        RemoveAndFail("the barrel did not blow up");
    }

    bool StillThere(const char* where) {
        switch (LookAt(barrel)) {
        case Look::Ready: return true;
        case Look::Blown:
            PlaceOf(barrel, blastAt);
            Finish(kBlownEarly, Say("%s, by something else", where));
            return false;
        case Look::Gone: Finish(kGone, Say("the barrel is gone %s", where)); return false;
        case Look::Removed: Finish(kGone, Say("the game took the barrel away %s", where)); return false;
        default: RemoveAndFail(Say("the barrel looks odd %s", where)); return false;
        }
    }

    void Next(Step s, double now) {
        step = s;
        stepAt = now;
        frames = 0;
    }

    void Fail(const char* why) {
        problem = why;
        Finish(kProblem, why);
    }

    void RemoveAndFail(const char* why) {
        const char* const text = Say("%s: %s", why, BarrelText(barrel));
        Remove(barrel);
        Fail(text);
    }
};

// ---------- which shots carry a barrel ----------
constexpr int kMostInAir = 3;
constexpr double kLeastBetween = 0.4, kCountEvery = 0.25;        // seconds
Shot gShots[kMostInAir];
int gInAir;
u64 gLeft[8];                                    // barrels whose shot was forgotten while something was being loaded
int gLeftCount;
bool gLoaded, gHere, gAiming, gSlingerEmpty, gBurstNext;         // gHere: on a map to hunt in, and nothing is being loaded
char gStopped[512];                              // why there are no barrels for the rest of the quest; "" = there are
double gNow, gLastShot = -100, gMessageAt = -100;
const char* gMessage;                            // on the screen, always in English
int gNumber, gRefused, gOutcomes[kOutcomes], gBlasts;
V3 gLastBlast;

void Tell(const char* text) {
    gMessage = text;
    gMessageAt = gNow;
}

// Barrels that are already on their way but not paid yet count as used.
bool BombLeft() {
    if (gBombs == kEndless) return true;
    int waiting = 0;
    for (int i = 0; i < gInAir; ++i) waiting += !gShots[i].paid && gShots[i].barrel;
    return gBombs - waiting > 0;
}

bool HasBomb(const char*& why) {
    gBombs = CountBombs();
    if (gBombs < 0) return why = "the pouch cannot be read", false;
    if (BombLeft()) return true;
    why = gBombs == 0 ? "no Mega Barrel Bomb left" : "the last Mega Barrel Bomb is already on its way";
    return false;
}

void Load(bool on) {
    if (on && !gHere) return Tell("Not here: only while hunting");
    if (on && gStopped[0]) return Tell("Stopped for this quest");
    if (gLoaded == on) return;
    gLoaded = on;
    gCountAt = 0;
    ForgetNotes();
    Tell(on ? "Mega Barrel Bomb loaded" : "Mega Barrel Bomb unloaded");
    Detail(on ? "barrel loaded" : "barrel unloaded");
}

void TakeAll(const char* why) {                  // barrels that are still on their way are taken away without a blast
    for (int i = 0; i < gInAir; ++i) {
        gShots[i].TakeAway(why);
        ++gOutcomes[gShots[i].outcome];
    }
    gInAir = 0;
}

// Something was not as expected: no more barrels until the next quest or map.
void StopForQuest(const char* why) {
    if (gStopped[0]) return;
    std::snprintf(gStopped, sizeof gStopped, "%s", *why ? why : "?");
    gLoaded = false;
    gArmed.store(false, std::memory_order_release);
    ForgetNotes();
    TakeAll("the mod stopped");
    Tell("Stopped for this quest");
    Log("no more barrels until the next quest or map: %s", gStopped);
}

// An area is being loaded or the hunter is gone: forget everything, write nothing now. When it was the same map after all, the barrels are
// taken away as soon as everything is ready again, so that none stays behind in the air.
void Drop(const char* why) {
    for (int i = 0; i < gInAir; ++i) {
        if (gShots[i].barrel && gLeftCount < static_cast<int>(std::size(gLeft))) gLeft[gLeftCount++] = gShots[i].barrel;
        gShots[i].Finish(kGone, why);
        ++gOutcomes[gShots[i].outcome];
    }
    gInAir = 0;
}

void TakeLeft() {
    for (int i = 0; i < gLeftCount; ++i) {
        const u64 b = gLeft[i];
        if (!IsOurs(b)) continue;
        const Look look = LookAt(b);
        if (look != Look::Blown && look != Look::Removed && look != Look::Gone && Remove(b)) Detail("a barrel that was left behind is taken away");
    }
    gLeftCount = 0;
}

void NewQuest(const char* why) {
    if (gStopped[0]) Log("works again (%s)", why);
    gStopped[0] = 0;
    Drop(why);
    gLeftCount = 0;                              // the map goes, and the barrels with it
    ForgetNotes();
}

// A shot was fired with a barrel loaded: does it carry one?
void Consider(const NewShot& shot, V3 at) {
    const double firedAt = std::min(gNow, gNow - (Seconds() - shot.at));
    const Doing doing = DoingNow(gHunter);
    const char *why = WhyNotNormal(shot.stone, gHunter), *say = nullptr;
    if (why) {
    } else if (!OnFoot(doing.name)) {
        why = "not on foot";
        say = "Not on foot: normal shot";
    } else if (InCutscene(gHunter)) why = "a cutscene";
    else if (gNow - gLastShot < kLeastBetween) why = Say("too soon, %.2f s after the last one", gNow - gLastShot);
    else if (gInAir >= kMostInAir) why = "enough barrels in the air";
    else if (!HasBomb(why)) say = "No Mega Barrel Bomb: normal shot";
    Detail("SHOT %.1f ms ago on thread %lu (this one is %lu), start %s, hunter %s, action %d:%d %s, ammo type %d, %s", (gNow - firedAt) * 1000,
           static_cast<unsigned long>(shot.thread), static_cast<unsigned long>(GetCurrentThreadId()), Text(shot.start), Text(at), doing.number.set,
           doing.number.id, doing.name[0] ? doing.name : "?", Get<i32>(shot.stone + kStoneAmmo, -1),
           Get<u64>(gHunter + kLastShot) == shot.stone ? "the hunter's last shot" : "not the hunter's last shot");
    if (why) {
        ++gRefused;
        Detail("normal shot: %s", why);
        if (say) Tell(say);
        return;
    }
    // the muzzle is within a few metres of the hunter; anything else means that the place was not set yet
    const V3 start = Finite(shot.start) && Distance(shot.start, at) < 500 ? shot.start : at + V3{0, 130, 0};
    Stone stone;
    ReadStone(shot.stone, gHunter, stone);
    gLastShot = gNow;
    Shot& s = gShots[gInAir++];
    s = {};
    s.Begin(++gNumber, gHunter, shot.stone, start, IsDirection(stone.direction) ? Normal(stone.direction) : V3{0, 0, 1}, firedAt);
    Detail("#%d carries a barrel; bombs %s, cost %d, in the air %d", s.number,
           gBombs == kEndless ? "endless" : Say("%d", gBombs), gSettings[kCost].I(), gInAir);
}

void Ended(const Shot& s) {
    ++gOutcomes[s.outcome];
    gCountAt = 0;
    switch (s.outcome) {
    case kBlew: case kBlownEarly:
        gLastBlast = s.blastAt;
        ++gBlasts;
        break;
    case kTooClose: Tell("Too close: normal shot"); break;
    case kNoBomb: Tell("No Mega Barrel Bomb: normal shot"); break;
    case kNoGround: Tell("No ground under you: normal shot"); break;
    case kProblem: StopForQuest(s.problem); break;
    default: break;
    }
}

void MoveShots(V3 hunterAt) {
    for (int i = 0; i < gInAir;) {
        gShots[i].Frame(gNow, hunterAt);
        if (gShots[i].step != Step::Done) {
            ++i;
            continue;
        }
        static Shot done;                        // large, so not on the stack
        done = gShots[i];
        std::copy(gShots + i + 1, gShots + gInAir, gShots + i);
        --gInAir;
        Ended(done);
        if (gStopped[0]) return;                 // the others were taken away
    }
}

void NotePlace(const char* place) {
    static char known[96];
    if (!std::strncmp(known, place, sizeof known - 1)) return;
    std::snprintf(known, sizeof known, "%s", place);
    Detail("place: %s", place);
}

// Every frame: where the hunter is, and what the shots do.
void Frame(u64 hunter) {
    if (hunter != gHunter) {
        if (gHunter) Drop("the hunter is gone");
        gHunter = hunter;
        ForgetNotes();
    }
    int stage = -1;
    const char* place = "no hunter";
    const bool known = hunter && StageNow(stage, place);
    if (known) place = Say("stage %d", stage);
    NotePlace(place);
    if (known && stage != gStage) {
        if (gStage != -1) NewQuest(Say("stage %d -> %d", gStage, stage));
        gStage = stage;
    }
    V3 at;
    gHere = known && IsHuntingStage(stage) && PlaceOf(hunter, at);
    if (!gHere) {
        Drop(place);
        ForgetNotes();
        gArmed.store(false, std::memory_order_release);
        gOwnHunter.store(hunter, std::memory_order_release);
        gAiming = gSlingerEmpty = gBurstNext = false;
        if (!known) return;                      // nothing is written while something is being loaded
        SetBursts(hunter, false);
        if (gLoaded) Detail("barrel unloaded: not on a map to hunt in");
        gLoaded = false;
        return;
    }
    TakeLeft();
    const bool ready = gLoaded && gSettings[kEnabled].On() && !gStopped[0];
    gArmed.store(ready, std::memory_order_release);
    gOwnHunter.store(hunter, std::memory_order_release);
    gAiming = ready && IsAiming(hunter);
    gSlingerEmpty = SlingerEmpty(hunter);
    if (ready && gNow >= gCountAt) {
        gCountAt = gNow + kCountEvery;
        gBombs = CountBombs();
    }
    SetBursts(hunter, ready && BombLeft());      // with no bomb left, a burst is a burst again
    const Doing doing = gAiming ? DoingNow(hunter) : Doing{};
    gBurstNext = BombLeft() && ((SnsBurstAim(doing.name) && !gBurstsNormal) || GuardBurstAim(doing.name));
    for (NewShot shot; TakeShot(shot);) if (ready) Consider(shot, at);
    MoveShots(at);
}

// ---------- the key ----------
// Asked from Windows as in the other version: on the frame it goes down, while the game is in front. Ctrl and Alt must be as in the setting;
// Shift that is not in the setting does not matter, because it is the key for running. It works while the F5 menu is open, too, but not while a
// key is chosen there.
bool KeyWentDown() {
    static int known = -1;
    static bool wasDown;
    const auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    const int key = gSettings[kKey].I();
    if (key != known) wasDown = true;            // a key that is held right now counts only after it was let go
    known = key;
    if (!(key & 0xFF)) return false;
    const bool down = held(key & 0xFF), went = down && !wasDown;
    wasDown = down;
    if (!went || MenuTakesKey() || !GameInFront()) return false;
    return held(VK_CONTROL) == ((key & kCtrl) != 0) && held(VK_MENU) == ((key & kAlt) != 0) && (!(key & kShift) || held(VK_SHIFT));
}

// ---------- the text on the screen ----------
char gText[96];                                  // "" = nothing
double gTextAt;

void Draw(const Canvas& c) {                     // under the reticle, in the middle
    if (gText[0] && Seconds() - gTextAt < 0.5) DrawLabel(c, c.width * 0.5f, c.height * 0.64f, gText, 0.45f, true);
}

void ChooseText(u64 hunter) {
    gText[0] = 0;
    gTextAt = Seconds();
    if (hunter && gSettings[kShowText].On() && gSettings[kEnabled].On() && !InCutscene(hunter)) {
        if (gMessage && gNow - gMessageAt < 2.5) std::snprintf(gText, sizeof gText, "%s", gMessage);
        else if (gLoaded && gAiming && gBurstNext && !gSlingerEmpty) std::snprintf(gText, sizeof gText, "Slinger burst: normal shot");
        else if (gLoaded && gAiming)
            std::snprintf(gText, sizeof gText, "Mega Barrel Bomb%s%s", gBombs == kEndless || gBombs < 0 ? "" : Say(" x%d", gBombs),
                          gSlingerEmpty ? " - slinger is empty" : "");
    }
    SetOverlay(gText[0] ? Draw : nullptr);
}

// ---------- the line in the menu ----------
const char* StateText(bool ja) {
    if (gOff) return ja ? "止まっていて、何も変えていません。" : "Stopped, nothing is changed.";
    if (!gSettings[kEnabled].On()) return ja ? "スリンガーはゲームのままです。" : "The slinger is as in the game.";
    if (gStopped[0]) return ja ? "思ったとおりに動かなかったので、次のクエストまで止まっています。" :
                                 "Something was not as expected, so there are no more barrels until the next quest.";
    if (!gHere) return ja ? "クエスト、探索、導きの地、トレーニングエリアで使えます。" :
                            "Works in quests, expeditions, the Guiding Lands and the training area.";
    if (!gLoaded) {
        char key[48];
        KeyName(gSettings[kKey].I(), key, sizeof key);
        if (!(gSettings[kKey].I() & 0xFF)) return ja ? "まだ装填していません。下の欄で装填できます。" : "Not loaded. Tick the box below.";
        return Say(ja ? "まだ装填していません。%s を押すと装填します。" : "Not loaded. Press %s to load.", key);
    }
    if (gSlingerEmpty) return ja ? "装填しましたが、スリンガーの弾がありません。先に弾を拾ってください。" :
                                   "Loaded, but the slinger is empty. Pick up slinger ammo first.";
    if (gBombs == kEndless || gBombs < 0) return ja ? "装填しました。狙って撃ってください。" : "Loaded. Aim and shoot.";
    return Say(ja ? "装填しました。残り %d 個です。狙って撃ってください。" : "Loaded: %d left. Aim and shoot.", gBombs);
}

const char* WarnText(bool ja) {
    if (gOff) return gOff;
    if (CannotPay()) return ja ? "ポーチから爆弾を使えないので、いまは「何も使わない」だけが働きます。" :
                                 "Bombs cannot be taken from the pouch with this game version. Only shots that use nothing work.";
    if (gSettings[kCost].I() == kPouchThenBox && gNoBox)
        return ja ? "ボックスからは使えません。ポーチの爆弾だけを使います。" : "The item box cannot be used. Bombs come from the pouch only.";
    if (gLoaded && gBombs == -1) return ja ? "いまはポーチが読めません。" : "The pouch cannot be read right now.";
    return nullptr;
}

void State(char* to, int size, bool ja) {
    const char* const warn = WarnText(ja);
    std::snprintf(to, static_cast<std::size_t>(size), "%s%s%s", StateText(ja), warn ? "\n" LWY_WARN : "", warn ? warn : "");
}

// Where the box "Barrel loaded" can be used: as the key, on a map to hunt in. A loaded barrel can always be taken out.
const char* CannotLoad(bool) { return !gOff && gSettings[kEnabled].On() && (gHere || gLoaded) ? nullptr : ""; }

// ---------- the log ----------
void Summary(const char* why) {
    char ends[256];
    int n = 0;
    for (int i = 1; i < kOutcomes; ++i)
        n += std::snprintf(ends + n, sizeof ends - static_cast<std::size_t>(n), "%s%s %d", i > 1 ? ", " : "", kOutcomeNames[i], gOutcomes[i]);
    Detail("SUMMARY (%s), since the start: shots of the hunter %d, with a barrel loaded %d, not noted %d, carried a barrel %d, normal %d; %s; "
           "bombs used %d%s%s",
           why, gCalls.load(), gNoted.load(), gLost.load(), gNumber, gRefused, ends, gBombsUsed, gStopped[0] ? "; STOPPED: " : "", gStopped);
}

// What the blasts did to the monsters: their health before a blast and every half second for 2 seconds after it. Only losses near the blast count.
// 30 m, because the barrels of MultiplyingMegaBarrels blow up around it: in the logs a monster lost the health of one barrel up to 28 m away, and
// the nearest loss that had nothing to do with a blast was 38 m away.
constexpr float kBlastNear = 3000;

void WatchDamage() {
    static struct { u64 monster; float health; } known[128];
    static int count, blastsSeen;
    static double until, next;
    if (gBlasts != blastsSeen) {
        blastsSeen = gBlasts;
        until = gNow + 2;
        next = gNow + 0.5;
    }
    const bool after = gNow < until;
    if (gNow < next || (!after && !gInAir)) return;
    next = gNow + (after ? 0.5 : 0.1);
    u64 monsters[128];
    const int n = Monsters(monsters, 128);
    for (int i = 0; i < n; ++i) {
        float health, most;
        if (!HealthOf(monsters[i], true, health, most)) continue;
        int k = 0;
        while (k < count && known[k].monster != monsters[i]) ++k;
        if (k == count && count == static_cast<int>(std::size(known))) count = k = 0;
        if (k == count) known[count++] = {monsters[i], health};
        V3 p;
        if (after && health < known[k].health && PlaceOf(monsters[i], p) && Distance(p, gLastBlast) <= kBlastNear)
            Detail("DAMAGE monster @%llX: health %.0f -> %.0f (%.0f), %.0f from the blast", static_cast<unsigned long long>(monsters[i] & 0xFFFFFF),
                   known[k].health, health, known[k].health - health, Distance(p, gLastBlast));
        known[k].health = health;
    }
}

// ---------- the mod ----------
QuestWatch gQuest;
int gLoadAsked;                                  // the box in the menu: 1 = load, -1 = unload

void Tick() {
    gNow = Seconds();
    const u64 hunter = MainPlayer();
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        if (e != QuestEvent::Entered && e != QuestEvent::Left) continue;
        const char* const what = Say("quest %d %s", gQuest.id, e == QuestEvent::Entered ? "entered" : "left");
        Summary(what);
        NewQuest(what);
    }
    Frame(hunter);
    const bool pressed = KeyWentDown();
    if (gSettings[kEnabled].On() && hunter) {
        if (pressed) Load(!gLoaded);
        else if (gLoadAsked) Load(gLoadAsked > 0);
    }
    gLoadAsked = 0;
    gSettings[kLoaded].value = gLoaded;
    ChooseText(hunter);
    if (gDetail) WatchDamage();
}

void Changed() {
    if (gSettings[kLoaded].On() != gLoaded) gLoadAsked = gSettings[kLoaded].On() ? 1 : -1;
}

template <std::size_t N> bool Same(u64 place, const u8 (&bytes)[N]) {
    u8 now[N];
    return Read(Exe() + place, now) && !std::memcmp(now, bytes, N);
}

const char* WhyOff() {                           // without these parts there is no barrel at all
    if (!Same(kShoot, kShootStart)) return "the slinger shot is not the expected function, or another mod changes it";
    if (!Same(kCreateInside, kCreateCode)) return "making a barrel is not the expected function";
    if (!Same(kPlace, kPlaceStart)) return "the hunter's place is not the expected function";
    if (!Same(kFuseTest, kFuseTestCode)) return "the barrel's fuse is not the expected function";
    if (!Same(kLockFlagUse, kLockFlagCode) || !Same(kLockOwnerUse, kLockOwnerCode)) return "the lock of the unit list is not where it should be";
    if (Get<u64>(Exe() + kBarrelTable + kUpdateEntry * 8) != Exe() + kBarrelUpdate) return "the barrel's fuse is not where it should be";
    HookRequest hook{{Exe() + kShoot, {}, kShootCut}, reinterpret_cast<void*>(&OnShoot), reinterpret_cast<void**>(&gShoot), "slinger shot",
                     HookState::Busy};
    std::memcpy(hook.spot.start, kShootStart, sizeof hook.spot.start);
    return InstallHooks(&hook, 1) ? nullptr : "the slinger shot could not be hooked";
}

// The mod cannot work in this start of the game: said on the screen at the start and when the key is pressed.
void TellOff() {
    if (!gSettings[kEnabled].On()) return;
    Notice("Slinger Mega Barrel Bomb cannot be used. SlingerMegaBarrel.log says why.",
           "スリンガーで大タル爆弾G：使えません。わけは SlingerMegaBarrel.log に出ています。", 10);
}
void OffTick() { if (KeyWentDown()) TellOff(); }

bool Start() {
    gOff = WhyOff();
    if (gOff) {
        Log("nothing is changed: %s", gOff);
        TellOff();
        return false;
    }
    if (!Same(kUseItem, kUseItemStart)) gNoPouch = "using up an item is not the expected function: only shots that use nothing work";
    if (!Same(kGiveItem, kGiveItemStart)) gNoBox = "taking an item from the box is not the expected function: the box is not used";
    if (!Same(kBlowUp, kBlowUpStart) || Get<u64>(Exe() + kBarrelTable + kBlowUpEntry * 8) != Exe() + kBlowUp)
        gNoSecondWay = "the second way to set a barrel off is not the expected function: only the fuse is used";
    for (const char* why : {gNoPouch, gNoBox, gNoSecondWay}) if (why) Log("%s", why);
    Offer(links::kFuses, &gFuses);
    return true;
}

void Stop() {                                    // the hook then only passes the calls on
    gOwnHunter.store(0, std::memory_order_release);
    gArmed.store(false, std::memory_order_release);
    SetOverlay(nullptr);
    TakeAll("the SharpPluginLoader version is used");
    ForgetFuses();
    SetBursts(MainPlayer(), false);
    gLoaded = false;
    gSettings[kLoaded].value = 0;
    Summary("stopped");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SlingerMegaBarrel", .version = MOD_VERSION, .splDll = "SlingerMegaBarrel.dll",
    .titleEn = "Slinger Mega Barrel Bomb", .titleJa = "スリンガーで大タル爆弾G",
    .aboutEn = "Shoots a Mega Barrel Bomb with your slinger.", .aboutJa = "スリンガーで大タル爆弾G を撃ち出します。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .offTick = OffTick};
