// Travel Quick (TravelQuick), the version for Stracker's Loader.
//
// Shortens the travel scenes of the own hunter: the departure from the hub, fast travel, the landing from the wingdrake, the walk after
// arriving, the way back to camp after a faint, and the way into and out of the tent. It changes three things:
//
//   1. The playback speed of the hunter's body, only while one of the travel actions below runs and only during those of its motions whose
//      end moves the scene on. The speed is held until another motion or action begins or is asked for (the game's function that starts an
//      action is hooked for this, exe+0x269CE0). Then the speed from before is put back (1 when that was not between 0.9 and 1.1). A speed
//      that another mod holds is left alone.
//   2. Nine waits in the game's player parameters (class rPlayerParam): fades to black, black screens and delays. Only a number that looks
//      like a time is replaced, and only by a shorter one. The game's numbers are kept and put back when the mod is switched off.
//   3. The four fades of the tent, at the moment each one begins (class sFade). The game sets them anew every time.
//
// Not touched: the cart ride, the flight, waits for loading, for the wingdrake or for the network, and everything about faints, rewards and
// the quest. Other hunters are never sped up; the waits are shared by everybody that this PC shows.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

constexpr float kNone = std::numeric_limits<float>::quiet_NaN();
constexpr float kSlowest = 1, kFastest = 10, kShortest = 0.02f;

#define SPEED(name, normal, show, english, japanese, helpEnglish, helpJapanese) \
    {.section = "Settings", .key = name, .kind = Kind::Float, .flags = show, .value = normal, .low = kSlowest, .high = kFastest, .step = 0.5, \
     .en = english, .ja = japanese, .helpEn = helpEnglish " x1 is the game's own speed.", .helpJa = helpJapanese "1 倍はゲームのままの速さです。", \
     .formatEn = "x%.3g", .formatJa = "%.3g 倍"}
#define WAIT(name, normal, english, japanese, helpEnglish) \
    {.section = "Waits", .key = name, .kind = Kind::Float, .flags = kIniOnly, .value = normal, .low = 0.02, .high = 10, .step = 0.05, \
     .en = english, .ja = japanese, .helpEn = helpEnglish}

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    SPEED("DepartSpeed", 10, kIniOnly, "Departure", "出発", "The first motion of a departure: from the hub to a quest, and fast travel.", ""),
    SPEED("LandSpeed", 10, kIniOnly, "Landing", "着地", "The drop from the wingdrake and the motion after landing.", ""),
    SPEED("WalkSpeed", 10, kIniOnly, "Walk after arriving", "到着後の歩き", "The walk after arriving.", ""),
    SPEED("FaintSpeed", 5, 0, "Back after a faint", "力尽きたあとの復帰",
          "Shortens the fade to black and getting up at the camp. The cart ride stays as it is.",
          "暗くなるまでの時間と、キャンプで起き上がるまでを短くします。荷車で運ばれる間はそのままです。"),
    SPEED("TentSpeed", 5, 0, "Tent in and out", "テントの出入り", "Shortens walking in and out and the fades to black.",
          "歩いて出入りする間と、暗くなる時間・明るくなる時間を短くします。"),
    {.section = "Settings", .key = "DepartCameraGuard", .flags = kIniOnly, .value = 1, .en = "Camera guard", .ja = "カメラの切り替わりを守る",
     .helpEn = "Normal speed just around the camera switch at the lift-off. 0 makes the departure a little shorter, but the switch may be skipped."},
    {.section = "Settings", .key = "MaxSeconds", .kind = Kind::Float, .flags = kIniOnly, .value = 3, .low = 0.5, .high = 20, .step = 0.5,
     .en = "Safety limit", .ja = "速くする秒数の上限",
     .helpEn = "At most this many seconds of raised speed in one travel scene, 2.5 times that for getting up after a faint."},
    {.section = "Waits", .key = "ShortTimers", .flags = kIniOnly, .value = 1, .en = "Short waits", .ja = "待ち時間を短く",
     .helpEn = "Shortens the seven waits below. They are in seconds; one that is not shorter than the game's own is left as it is."},
    WAIT("GoDelay", 0.05, "Departure delay", "出発の待ち", "After the first motion of a departure, before the fade to black."),
    WAIT("GoFadeOut", 0.15, "Departure fade", "出発の暗転",
         "Fade to black of fast travel and of the Farcaster. The departure from the hub has another one."),
    WAIT("LandBlackHold", 0.05, "Black before landing", "着地の前の黒い画面", "Black screen before a fast travel landing, also when NPCs land."),
    WAIT("FadeIn", 0.3, "Landing fade", "着地の明るくなる時間",
         "Fade from black of a fast travel landing and of the walk after some arrivals. The start of a quest has another one."),
    WAIT("FarGoFadeOut", 0.15, "Far departure fade", "遠くへの出発の暗転", "Fade to black of a departure to a far place."),
    WAIT("FarGoHold", 0.05, "Far departure black", "遠くへの出発の黒い画面", "Black screen of a departure to a far place."),
    WAIT("FarGoFadeIn", 0.3, "Far departure light", "遠くへの出発の明るくなる時間", "Fade from black of a departure to a far place."),
};
enum { kEnabled, kDepart, kLand, kWalk, kFaint, kTent, kGuard, kMaxSeconds, kShortTimers, kFirstWait, kSettingCount = kFirstWait + 7 };
static_assert(std::size(gSettings) == kSettingCount);

// ---------- reading ----------
template <class T> T Get(u64 address, T otherwise) {
    T v{};
    return Read(address, v) ? v : otherwise;
}
float Float(u64 address) { return Get(address, kNone); }
bool Known(float v) { return v == v; }

bool TextIs(u64 place, const char* wanted) {                 // the text that the pointer at this place leads to; it need not be a multiple of 8
    char text[64];
    return ReadText(Get(place, u64{0}), text, sizeof text) && !std::strcmp(text, wanted);
}

bool ClassIs(u64 object, const char* name) {                 // exactly this class
    const u64 info = ClassInfo(object);
    return info && TextIs(info + addr::Dti::kName, name);
}

// Ordinary memory that can be written, not a part of a program file.
bool PlainData(u64 from, u64 size) {
    for (u64 page = from & ~0xFFFull; page < from + size; page += 0x1000) {
        MEMORY_BASIC_INFORMATION m;
        if (VirtualQuery(reinterpret_cast<const void*>(page), &m, sizeof m) < sizeof m || m.State != MEM_COMMIT || m.Protect != PAGE_READWRITE ||
            m.Type == MEM_IMAGE)
            return false;
    }
    return true;
}

// ---------- the travel actions ----------
struct Group { const char* name; int setting; u32 motions[3]; };
// Only these motions are played faster. The end of each one is what the scene waits for; at the lift-off, in the flight, while hanging from
// the wingdrake and on the cart it waits for something else, so a faster motion would gain nothing.
constexpr Group kGroups[] = {
    {"departure", kDepart, {0x60B0}},                        // its end starts the departure delay
    {"landing", kLand, {0x60B4, 0x60B5, 0x1A}},              // drop, settle, and the settle next to a monster
    {"walk", kWalk, {0x301C}},
    {"faint", kFaint, {0x10A1}},                             // off the cart and up
    {"tent", kTent, {0x301C}},                               // walking out
};
constexpr const Group *kDeparture = kGroups, *kLanding = kGroups + 1, *kArrival = kGroups + 2, *kGetUp = kGroups + 3, *kTentWalk = kGroups + 4;

// All of them are in action list 1, but that list is another one in the hub (Village) than in the field (Common): the name must fit too.
struct Travel {
    int id;
    const char *name, *className;
    const Group* group;
    u64 slide = 0;                       // landing: place of the slide time in the action object
};
constexpr int kTravelSet = 1;
constexpr Travel kTravels[] = {
    {75, "Village::FIELD_GO_YOKURYU", "nHmAction::cActFastTravelGo", kDeparture},
    {307, "Common::FAST_TRAVEL_GO", "nHmAction::cActFastTravelGo", kDeparture},
    {310, "Common::FIELD_GO_YOKURYU", "nHmAction::cActFastTravelGo", kDeparture},
    {316, "Common::FAST_TRAVEL_GO_TO_EM", "nHmAction::cActFastTravelGo", kDeparture},
    {309, "Common::FAST_TRAVEL_LAND", "nHmAction::cActFastTravelLand", kLanding, 0x78},
    {314, "Common::AREA_START_LAND", "nHmAction::cActAreaStartLand", kLanding, 0x78},
    {317, "Common::FAST_TRAVEL_LAND_TO_EM", "nHmAction::cActFastTravelLandToXLargeEm", kLanding, 0x70},
    {319, "Common::AREA_START_LAND_NEAR_EM", "nHmAction::cActAreaStartLandNearEm", kLanding, 0x78},
    {313, "Common::FIELD_ARRIVE_WALK", "nHmAction::cActFieldArriveWalk", kArrival},
    {78, "Village::FIELD_ARRIVE_WALK", "nHmAction::cActFieldArriveWalk", kArrival},
    {334, "Common::RESPAWN_CAT_KART", "nHmAction::cActRespawnCatKart", kGetUp},
    {617, "Common::TENT_OUT", "nHmAction::cActTentOut", kTentWalk},
};
// places in these action objects
constexpr u64 kFaintState = 0x30, kCameraStep = 0x38, kWalkVariant = 0x40, kWalkTimer = 0x44;
constexpr int kOffTheCart = 2;           // kFaintState: from here on it waits for nothing but the end of the motion

constexpr u32 kSettle = 0x60B5, kSettleNear = 0x1A, kNoMotion = 0xFFFFFFFF;
constexpr float kCameraFrame = 105;      // frame of the departure motion in which the game switches the camera (seen at 105.4 to 105.9)
constexpr float kSlide = 0.5f, kSlideNear = 1.2f;       // the game's own slide times: usually, and next to a monster
constexpr float kSlideOff = 0.05f, kSlideMargin = 0.02f;
constexpr int kMostFrames = 1000, kMostHolds = 8;        // of raised speed in one action, next to MaxSeconds
constexpr float kFaintLonger = 2.5f;     // getting up is 6.9 s long at the game's speed

float SpeedOf(const Group& g) { return gSettings[g.setting].F(); }

// the object that the game keeps for an action, 0 = none
u64 ActionObject(u64 unit, Action a) {
    if (a.set < 0 || a.set > 3 || a.id < 0) return 0;
    const u64 list = unit + addr::Hunter::kActions + addr::Actions::kLists + static_cast<unsigned>(a.set) * addr::Actions::kListSize;
    const u64 entries = Ptr(list);
    if (!entries || static_cast<u32>(a.id) >= Get(list + addr::Actions::kListCount, 0u)) return 0;
    return Ptr(entries + static_cast<unsigned>(a.id) * 8ull);
}

// ---------- the speed ----------
// The hook ends a hold when another action is asked for, perhaps in another thread than tick(). So gHold, gScene, gAction and gEnded are only
// used under gTurn. The hook writes no log: it leaves gEnded for tick().
struct Hold {
    u64 unit = 0, layer = 0;             // unit 0 = no speed is held
    float speed = 1;
    u32 motion = 0;                      // only for the motion it was taken for
    double since = 0;
    int frames = 0, there = 0;           // there: frames in which the layer had the speed
};
struct Scene {                           // the travel action that runs now
    const Travel* travel = nullptr;
    double since = 0;
    float time = 0;                      // of the action's own clock
    int frames = 0, state = -1, camera = -1;
    u32 motion = kNoMotion;
    float settleStart = kNone;           // the action's clock when the settle motion began
    double raised = 0;                   // what the holds before this one took
    int raisedFrames = 0, holds = 0;
    bool limit = false, othersSpeed = false;                 // no more in this action
    const char* told = nullptr;
};
struct Ended { bool is = false; const char* why = ""; Action asked; Hold hold; double seconds = 0; float now = 0; };

SRWLOCK gTurn = SRWLOCK_INIT;
struct Turn {
    Turn() { AcquireSRWLockExclusive(&gTurn); }
    ~Turn() { ReleaseSRWLockExclusive(&gTurn); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};
Hold gHold;
Scene gScene;
Ended gEnded;
Action gAction;
std::atomic<u64> gHeldActions{0};        // the action controller of the hunter whose speed is held

u64 gPlayer, gObject;                    // game thread: the hunter and the action object of the last frame
char gActionName[64];
u64 gLookUnit, gLookLayer;               // game thread, log: the speed half a second after the end
double gLookAt;

bool (*gStartAction)(u64 controller, const std::int32_t* setAndId);

void EndHold(const char* why, Action asked = {}) {
    if (!gHold.unit) return;
    gHeldActions.store(0, std::memory_order_relaxed);
    UnlockMotionSpeed(gHold.unit);       // leaves it alone when another mod has set its own speed in the meantime
    const double seconds = Seconds() - gHold.since;
    gScene.raised += seconds;
    gScene.raisedFrames += gHold.frames;
    const bool same = Ptr(gHold.unit + addr::Hunter::kAnimLayer) == gHold.layer;
    gEnded = {true, why, asked, gHold, seconds, same ? Float(gHold.layer + addr::AnimLayer::kSpeed) : kNone};
    gHold = {};
}

void TellEnded() {
    if (!gEnded.is) return;
    gEnded.is = false;
    const Hold& h = gEnded.hold;
    char asked[32] = "", now[40] = "not known (hunter or model is gone)";
    if (gEnded.asked.set >= 0) std::snprintf(asked, sizeof asked, " %d:%d", gEnded.asked.set, gEnded.asked.id);
    if (Known(gEnded.now)) std::snprintf(now, sizeof now, "x%.3g", static_cast<double>(gEnded.now));
    Detail("  speed x%.3g ended after %.3f s, there in %d of %d frames; now %s (%s%s)", static_cast<double>(h.speed), gEnded.seconds, h.there,
           h.frames, now, gEnded.why, asked);
    gLookUnit = h.unit;
    gLookLayer = h.layer;
    gLookAt = Seconds() + 0.5;
}

void Release(const char* why) {          // for tick()
    EndHold(why);
    TellEnded();
}

bool OnStartAction(u64 controller, const std::int32_t* setAndId) {
    if (controller && controller == gHeldActions.load(std::memory_order_relaxed)) {
        Turn turn;
        const Action asked{setAndId[0], setAndId[1]};
        if (asked.set != gAction.set || asked.id != gAction.id) EndHold("asked for", asked);
    }
    return gStartAction(controller, setAndId);
}

void BeginHold(u64 unit, u64 layer, float speed) {
    float now = 0;
    const float before = Float(layer + addr::AnimLayer::kSpeed);
    LockMotionSpeed(unit, speed);
    if (!MotionSpeedLocked(unit, now) || now != speed) {
        gScene.othersSpeed = true;
        Log("the speed could not be set in %s", gActionName);
        return;
    }
    gHold = {.unit = unit, .layer = layer, .speed = speed, .motion = gScene.motion, .since = Seconds()};
    gHeldActions.store(unit + addr::Hunter::kActions, std::memory_order_relaxed);
    ++gScene.holds;
    gLookUnit = 0;
    Detail("  speed x%.3g -> x%.3g in motion 0x%X from frame %.1f, %.3f s after the start", static_cast<double>(before), static_cast<double>(speed),
           gScene.motion, static_cast<double>(Float(layer + addr::AnimLayer::kFrame)), gHold.since - gScene.since);
}

// ---------- which speed ----------
struct Wish { float speed; const char* why = ""; bool tell = false; };       // speed 1 = the game's own, and why; tell = worth a line in the log

Wish Departing(u64 object, float frame, float speed) {
    // An event of the motion in this frame moves the camera step on and switches the camera. At a high speed one update goes over several
    // frames, so the update that reaches it runs at the game's speed: from 1.5 updates before it until the step has moved.
    if (!gSettings[kGuard].On() || Get(object + kCameraStep, -1) != 0) return {speed};
    const float delta = Float(Singleton(addr::kSMhMainPtr) + addr::Main::kDeltaSec);
    const float step = (delta > 0 && delta < 0.25f ? delta : 1.0f / 60) * 60 * speed;
    if (frame + 1.5f * step + 0.5f < kCameraFrame) return {speed};
    return {1, "the camera switch of the lift-off is near", true};
}

Wish Settling(const Travel& t, u64 object, float speed) {
    // At its start the hunter slides onto the landing point, for 0.5 s of game time that the action object holds. A held stick may end the
    // motion from frame 50 on, whatever the speed. So it is played faster only when the slide is over (about frame 31). Next to a monster
    // the slide takes 1.2 s (about frame 73 of 238).
    const float usual = gScene.motion == kSettleNear ? kSlideNear : kSlide;
    const float time = Float(object + addr::Actions::kActionTime), slide = Float(object + t.slide);
    if (!Known(gScene.settleStart) || !Known(time)) return {1, "the clock of the landing cannot be read"};
    if (!(slide >= usual - kSlideOff && slide <= usual + kSlideOff)) return {1, "the slide of the landing does not take the game's time", true};
    if (!(time - gScene.settleStart >= slide + kSlideMargin)) return {1, "the slide of the landing is not over"};
    return {speed};
}

Wish WantedSpeed(const Travel& t, u64 unit, u64 object, float frame) {
    const float speed = SpeedOf(*t.group);
    const u32 motion = gScene.motion;
    if (!gSettings[kEnabled].On()) return {1, "switched off", true};
    if (speed <= 1) return {1, "x1 is set", true};
    if (Get(unit + addr::Hunter::kActions + addr::Actions::kStep, 0) != 2) return {1, "the action does not run yet"};
    const auto& those = t.group->motions;
    if (!motion || std::find(std::begin(those), std::end(those), motion) == std::end(those)) return {1, "another motion"};
    if (t.group == kDeparture) return Departing(object, frame, speed);
    if (t.group == kGetUp && Get(object + kFaintState, 0) != kOffTheCart) return {1, "still on the cart"};
    // One kind of the walk starts its fade from black with a timer of its own, which the game counts down to below 0. If the motion ended
    // before that, the picture would stay black.
    if (t.group == kArrival && Get(object + kWalkVariant, u8{1}) != 0 && !(Get(object + kWalkTimer, 1.0f) < 0))
        return {1, "this walk waits for its fade", true};
    if (t.group == kLanding && (motion == kSettle || motion == kSettleNear)) return Settling(t, object, speed);
    return {speed};
}

// ---------- once per frame ----------
void DescribeWaits(char* to, int size);

void EndScene(const char* next) {
    const Travel* t = gScene.travel;
    if (t)
        Detail("END %d:%d %s after %.3f s (%d frames, game time %.3f s), then %s: speed raised for %.3f s (%d frames) in %d hold(s)%s%s", kTravelSet,
               t->id, t->name, Seconds() - gScene.since, gScene.frames, static_cast<double>(gScene.time), next, gScene.raised, gScene.raisedFrames,
               gScene.holds, gScene.limit ? ", stopped by the safety limit" : "", gScene.othersSpeed ? ", left alone" : "");
    gScene = {};
}

void NewAction(Action now, u64 object) {
    char name[sizeof gActionName], next[96];
    if (!object || !ReadText(Get(object + addr::Actions::kActionName, u64{0}), name, sizeof name)) name[0] = 0;
    std::snprintf(next, sizeof next, "%d:%d %s", now.set, now.id, name[0] ? name : "?");
    Release("the next action has begun");
    EndScene(next);
    gAction = now;
    gObject = object;
    std::memcpy(gActionName, name, sizeof name);
    if (now.set != kTravelSet) return;
    for (const Travel& t : kTravels) {
        if (t.id != now.id || std::strcmp(t.name, name) != 0) continue;
        if (!ClassIs(object, t.className)) {
            Log("%s is not of the class %s; it is left as it is", next, t.className);
            return;
        }
        gScene.travel = &t;
        gScene.since = Seconds();
        if (!gDetail.load(std::memory_order_relaxed)) return;
        char waits[200];
        DescribeWaits(waits, sizeof waits);
        Detail("START %s (%s, x%.3g%s); waits now:%s", next, t.group->name, static_cast<double>(SpeedOf(*t.group)),
               gSettings[kEnabled].On() ? "" : ", switched off", waits);
    }
}

// Follows the clock, the motion and the steps of the action. The steps are only for the log.
void Look(const Travel& t, u64 unit, u64 layer, u64 object) {
    ++gScene.frames;
    const float time = Float(object + addr::Actions::kActionTime), frame = Float(layer + addr::AnimLayer::kFrame);
    if (Known(time)) gScene.time = time;
    const double after = Seconds() - gScene.since;
    const u32 motion = Get(unit + addr::Hunter::kMotion, kNoMotion);
    if (motion != gScene.motion) {
        gScene.motion = motion;
        gScene.settleStart = motion == kSettle || motion == kSettleNear ? gScene.time : kNone;
        Detail("  motion 0x%X from frame %.1f of %.0f, %.3f s after the start", motion, static_cast<double>(frame),
               static_cast<double>(Float(layer + addr::AnimLayer::kLastFrame)), after);
    }
    const bool faint = t.group == kGetUp, departure = t.group == kDeparture;
    if (!faint && !departure) return;
    int& known = faint ? gScene.state : gScene.camera;
    const int step = Get(object + (faint ? kFaintState : kCameraStep), -1);
    if (step == known) return;
    known = step;
    Detail("  %s %d at frame %.1f, %.3f s after the start", faint ? "state" : "camera step", step, static_cast<double>(frame), after);
}

void Follow(u64 unit, u64 layer, u64 object) {
    const Travel& t = *gScene.travel;
    Look(t, unit, layer, object);
    const Wish wish = WantedSpeed(t, unit, object, Float(layer + addr::AnimLayer::kFrame));
    if (wish.tell && wish.why != gScene.told) {
        gScene.told = wish.why;
        Detail("  game's own speed: %s", wish.why);
    }

    float held = 0;
    const bool locked = MotionSpeedLocked(unit, held);
    if (gHold.unit) {
        ++gHold.frames;
        if (Float(layer + addr::AnimLayer::kSpeed) == gHold.speed) ++gHold.there;
        const double raised = gScene.raised + Seconds() - gHold.since;
        const double most = gSettings[kMaxSeconds].value * (t.group == kGetUp ? static_cast<double>(kFaintLonger) : 1);
        if (!locked || held != gHold.speed) {
            gScene.othersSpeed = true;
            Release(locked ? "another mod has set its own speed" : "another mod has ended it");
        } else if (wish.speed <= 1) {
            Release(wish.why);
        } else if (gScene.motion != gHold.motion) {
            Release("another motion");                       // a new hold is taken for it in the next frame
        } else if (raised > most || gScene.raisedFrames + gHold.frames > kMostFrames) {
            gScene.limit = true;
            Release("safety limit");
        }
    } else if (wish.speed > 1 && !gScene.limit && !gScene.othersSpeed && layer) {
        if (gScene.holds >= kMostHolds) {
            gScene.limit = true;
            Detail("  safety limit: %d holds in this action already", gScene.holds);
        } else if (locked) {
            gScene.othersSpeed = true;
            Detail("  another mod holds the speed at x%.3g; this action is not sped up", static_cast<double>(held));
        } else {
            BeginHold(unit, layer, wish.speed);
        }
    }
}

// ---------- the fades of the tent ----------
constexpr int kTentIn = 615, kTentInside = 616, kTentOut = 617;
constexpr u64 kFadeClass = 0x500DED8;
constexpr u64 kFadeMode = 0x38 + 0x1C, kFadeTimes = 0x38 + 0x2C;             // of the first fade in sFade; times: left, in, out, hold
constexpr float kShortestFade = 0.1f;
enum { kToBlack = 1, kFromBlack = 3 };   // kFadeMode, a byte
int gFadeMode;                           // of the last frame
float gFadeWrote = kNone;                // the length written into the fade that runs now
bool gFadeWrong;

const char* TentName(int id) {
    return id == kTentIn ? "Common::TENT_IN" : id == kTentInside ? "Common::TENT" : id == kTentOut ? "Common::TENT_OUT" : nullptr;
}

// the lengths that the game gives its own fades of the tent
bool TentLength(int id, bool black, float seconds) {
    if (id == kTentIn) return seconds == (black ? 0.5f : 1.0f);
    if (id == kTentInside) return seconds == 2 || (!black && seconds == 1);
    return !black && seconds == 2;
}

// The darkness is worked out from the time left and the length. Both are divided, so the fade goes on from the same darkness, only faster.
void TentFade() {
    const char* name = gAction.set == kTravelSet ? TentName(gAction.id) : nullptr;
    if (!name || std::strcmp(name, gActionName) != 0) {
        gFadeMode = 0;
        gFadeWrote = kNone;
        return;
    }
    const u64 fade = Singleton(addr::kSFadePtr);
    const int mode = fade ? Get(fade + kFadeMode, u8{0}) : 0;
    if (mode != gFadeMode) gFadeWrote = kNone;
    gFadeMode = mode;
    if (mode != kToBlack && mode != kFromBlack) return;
    const bool black = mode == kToBlack;
    struct { float left, in, out, hold; } now;
    if (!Read(fade + kFadeTimes, now)) return;
    const float length = black ? now.out : now.in, other = black ? now.in : now.out, speed = SpeedOf(*kTentWalk);
    if (length == gFadeWrote || !TentLength(gAction.id, black, length) || other != 0 || now.hold != 0) return;
    if (!(now.left > 0 && now.left <= length)) return;
    const float want = std::max(kShortestFade, length / speed);
    if (!gSettings[kEnabled].On() || speed <= 1 || want >= length) return;
    if (ClassInfo(fade) != Exe() + kFadeClass || !ClassIs(fade, "sFade") || !PlainData(fade + kFadeTimes, sizeof now)) {
        if (!gFadeWrong) Log("the object for the fades is not the expected one; the fades of the tent stay as they are");
        gFadeWrong = true;
        return;
    }
    const float next[3] = {now.left * (want / length), black ? 0 : want, black ? want : 0};
    gFadeWrote = want;
    const bool done = Write(fade + kFadeTimes, next);
    Detail("tent, fade %s in %s: %.3g s -> %.3g s, time left %.3f -> %.3f%s", black ? "to black" : "from black", name, static_cast<double>(length),
           static_cast<double>(want), static_cast<double>(now.left), static_cast<double>(next[0]), done ? "" : " FAILED");
}

// ---------- the waits ----------
// What the game does with a wait that is 0 or less: the departure would never end (0x1B30), and a fade would become a cut. So nothing below
// kShortest is written.
constexpr u64 kParamClass = 0x500B3F8, kFirstByte = 0x1434, kEndByte = 0x3F28;
constexpr int kMostChanges = 10, kSettleFrames = 60;         // a new object is left alone for this long: it may still be filled
struct Timer {
    u64 at;
    const char* name;
    int setting;                         // a wait of its own (seconds), or a speed that the game's number is divided by
    float shortest = kShortest;
    bool bySpeed = false;
    // While written: the game's number, the one written, the setting it was made with. kNone = not written.
    float before = kNone, wrote = kNone, madeWith = 0;
    int changes = 0;                     // times somebody else changed it under the written number
    bool leaveAlone = false;
    float told = -1;                     // the number that the log said "left as it is" about, -2 = it cannot be read
};
Timer gTimers[] = {
    {.at = 0x1B30, .name = "departure delay", .setting = kFirstWait},
    {.at = 0x1B34, .name = "departure fade", .setting = kFirstWait + 1},
    {.at = 0x1B38, .name = "black before landing", .setting = kFirstWait + 2},
    {.at = 0x1B3C, .name = "landing fade", .setting = kFirstWait + 3},
    {.at = 0x2044, .name = "far departure fade", .setting = kFirstWait + 4},
    {.at = 0x2048, .name = "far departure black", .setting = kFirstWait + 5},
    {.at = 0x204C, .name = "far departure light", .setting = kFirstWait + 6},
    // The game waits 1 s before the fade of a faint (+0x1430) and counts the faint in that time: that wait is not shortened.
    {.at = 0x1434, .name = "faint fade", .setting = kFaint, .shortest = 0.2f, .bySpeed = true},
    {.at = 0x3F24, .name = "tent wait", .setting = kTent, .shortest = 0.1f, .bySpeed = true},
};
constexpr int kTimers = static_cast<int>(std::size(gTimers));

u64 gParam;                              // the object that gTimers is about
long long gFrame, gParamSince;
bool gParamWrong;
// Objects that were written and then replaced. They are never written again (they may be freed), only remembered in case they come back.
struct Old { u64 object; struct { float before, wrote, madeWith; } timer[kTimers]; };
Old gOld[8];
int gOldCount;

bool IsOn(const Timer& t) { return gSettings[kEnabled].On() && (t.bySpeed ? gSettings[t.setting].F() > 1 : gSettings[kShortTimers].On()); }
bool IsStale(const Timer& t) { return Known(t.wrote) && (!IsOn(t) || t.madeWith != gSettings[t.setting].F()); }

bool AnyWritten() {
    return std::any_of(std::begin(gTimers), std::end(gTimers), [](const Timer& t) { return Known(t.wrote); });
}

void DescribeWaits(char* to, int size) {
    int n = 0;
    to[0] = 0;
    for (const Timer& t : gTimers)
        if (n < size - 24) n += std::snprintf(to + n, static_cast<unsigned>(size - n), " %llX=%.3g", t.at, static_cast<double>(Float(gParam + t.at)));
}

bool CanWrite() {
    if (gParam && gParam == Singleton(addr::kPlayerParam) && ClassInfo(gParam) == Exe() + kParamClass && ClassIs(gParam, "rPlayerParam") &&
        PlainData(gParam + kFirstByte, kEndByte - kFirstByte)) {
        gParamWrong = false;
        return true;
    }
    if (!gParamWrong) Log("the object for the waits is not the expected one; the waits stay as they are");
    gParamWrong = true;
    return false;
}

bool WriteWait(const Timer& t, float value) { return Write(gParam + t.at, value) && Float(gParam + t.at) == value; }

// The game's numbers go back where the written one still stands. onlyStale: only what was switched off or set anew.
void PutBack(const char* why, bool onlyStale) {
    const bool can = CanWrite();
    for (Timer& t : gTimers) {
        if (!Known(t.wrote) || (onlyStale && !IsStale(t))) continue;
        const float now = Float(gParam + t.at);
        const char* how = now != t.wrote ? "left as it is, somebody else changed it" : can && WriteWait(t, t.before) ? "put back" : "NOT put back";
        Detail("wait %llX (%s): %.3g, written %.3g, the game's %.3g: %s (%s)", t.at, t.name, static_cast<double>(now), static_cast<double>(t.wrote),
               static_cast<double>(t.before), how, why);
        t.before = t.wrote = kNone;
        t.told = -1;
    }
}

void NewParam(u64 object) {
    if (AnyWritten()) {
        if (gOldCount == static_cast<int>(std::size(gOld))) gOldCount = 0;
        Old& old = gOld[gOldCount++];
        old.object = gParam;
        for (int i = 0; i < kTimers; ++i) old.timer[i] = {gTimers[i].before, gTimers[i].wrote, gTimers[i].madeWith};
    }
    for (Timer& t : gTimers) {
        t.before = t.wrote = kNone;
        t.changes = 0;
        t.leaveAlone = false;
        t.told = -1;
    }
    bool again = false;
    for (int i = 0; i < gOldCount && object && !again; ++i) {
        if (gOld[i].object != object) continue;
        for (int j = 0; j < kTimers; ++j) {
            gTimers[j].before = gOld[i].timer[j].before;
            gTimers[j].wrote = gOld[i].timer[j].wrote;
            gTimers[j].madeWith = gOld[i].timer[j].madeWith;
        }
        gOld[i] = gOld[--gOldCount];
        again = true;
    }
    Detail("waits: %s object%s", object ? "a new" : "no", again ? " that was written before" : "");
    gParam = object;
    gParamSince = gFrame;
    gParamWrong = false;
}

void Shorten(Timer& t) {
    const float now = Float(gParam + t.at), setting = gSettings[t.setting].F();
    if (Known(t.wrote)) {
        if (now == t.wrote) return;
        // the file was loaded again in the same place, or another mod wrote it: that is the game's number now
        Detail("wait %llX (%s) was changed from the written %.3g to %.3g", t.at, t.name, static_cast<double>(t.wrote), static_cast<double>(now));
        t.before = t.wrote = kNone;
        if (++t.changes > kMostChanges) {
            t.leaveAlone = true;
            Log("wait %llX (%s) was changed %d times by somebody else; it is left alone now", t.at, t.name, t.changes);
            return;
        }
    }
    const bool time = now >= 0 && now < 10;
    const float want = !t.bySpeed ? setting : time ? std::max(t.shortest, now / setting) : 0;
    if (!time || want >= now) {
        const float seen = Known(now) ? now : -2;
        if (seen != t.told) Detail("wait %llX (%s): %.3g is left as it is", t.at, t.name, static_cast<double>(now));
        t.told = seen;
        return;
    }
    if (!CanWrite()) return;
    if (!WriteWait(t, want)) {
        t.leaveAlone = true;
        Log("wait %llX (%s) could not be written; it is left alone", t.at, t.name);
        return;
    }
    Detail("wait %llX (%s): %.3g -> %.3g", t.at, t.name, static_cast<double>(now), static_cast<double>(want));
    t.before = now;
    t.wrote = want;
    t.madeWith = setting;
    t.told = -1;
}

void Waits() {
    const u64 object = Singleton(addr::kPlayerParam);
    if (object != gParam) NewParam(object);
    if (!object) return;
    if (std::any_of(std::begin(gTimers), std::end(gTimers), IsStale))
        PutBack(gSettings[kEnabled].On() ? "a setting was changed" : "switched off", true);
    if (gFrame - gParamSince < kSettleFrames) return;
    for (Timer& t : gTimers) if (!t.leaveAlone && IsOn(t)) Shorten(t);
}

// ---------- the mod ----------
void Tick() {
    ++gFrame;
    Waits();

    const u64 player = MainPlayer(), layer = player ? Ptr(player + addr::Hunter::kAnimLayer) : 0;
    Turn turn;
    TellEnded();
    if (player != gPlayer) {
        Release("another hunter or none");
        EndScene("another hunter or none");
        gAction = {};
        gObject = 0;
        gActionName[0] = 0;
        gPlayer = player;
    }
    if (!player) return;
    if (gHold.unit && layer != gHold.layer) Release("another model");

    Action now;
    CurrentAction(player, now);
    const u64 object = ActionObject(player, now);
    if (now.set != gAction.set || now.id != gAction.id || object != gObject) NewAction(now, object);
    TentFade();
    if (gScene.travel) Follow(player, layer, object);

    if (gLookUnit && Seconds() >= gLookAt) {
        const u64 same = Ptr(gLookUnit + addr::Hunter::kAnimLayer) == gLookLayer ? gLookLayer : 0;
        if (same) Detail("  half a second later the speed is x%.3g", static_cast<double>(Float(same + addr::AnimLayer::kSpeed)));
        gLookUnit = 0;
    }
}

bool Start() {
    HookRequest hook{SpotOf(addr::kStartAction, 7), reinterpret_cast<void*>(&OnStartAction), reinterpret_cast<void**>(&gStartAction),
                     "start of an action", HookState::Busy};
    return PrepareMotionSpeed() && InstallHooks(&hook, 1);
}

void Stop() {
    {
        Turn turn;
        Release("stopped");
        EndScene("stopped");
    }
    if (AnyWritten() && Singleton(addr::kPlayerParam) == gParam) PutBack("stopped", false);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "TravelQuick", .version = MOD_VERSION, .splDll = "TravelQuick.dll",
    .titleEn = "Travel Quick", .titleJa = "移動の場面を短くする",
    .aboutEn = "Shortens departures, landings, the return after a faint and the tent.",
    .aboutJa = "出発、着地、力尽きたあとの復帰、テントの出入りを短くします。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = nullptr, .start = Start, .tick = Tick, .stop = Stop};
