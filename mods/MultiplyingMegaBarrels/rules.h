// rules.h - the numbers of the chain and the arithmetic of the flights. Nothing here reads or writes the game.
//
// The numbers come from many hunts with the SharpPluginLoader version of this mod. 100 units (u) are one metre. A bearing is the direction from
// the spot in degrees. A barrel has two of them: where it starts, and where it lands (its end bearing).
#pragma once
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <limits>

#undef near                                      // left over from windows.h
#undef far

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

constexpr double kNone = std::numeric_limits<double>::quiet_NaN();           // "there is no such number": every comparison with it is false
constexpr double kPi = 3.14159265358979323846;

struct Vec { float x = 0, y = 0, z = 0; };
struct Quat { float x = 0, y = 0, z = 0, w = 0; };

inline bool Finite(double v) { return v - v == 0; }
inline bool Finite(const Vec& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }
inline bool Usable(const Vec& v) { return Finite(v) && std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) <= 1e6f; }
inline float Distance(const Vec& a, const Vec& b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}
inline float Flat(const Vec& a, const Vec& b) {                              // horizontally
    const float x = a.x - b.x, z = a.z - b.z;
    return std::sqrt(x * x + z * z);
}

// ---------- the clock ----------
i64 gPerSecond = 10000000;                       // set in Start()
inline i64 Now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
inline double Ms(i64 ticks) { return static_cast<double>(ticks) * 1000.0 / static_cast<double>(gPerSecond); }
inline i64 Ticks(double ms) { return static_cast<i64>(ms * static_cast<double>(gPerSecond) / 1000.0); }

// a short text of its own
template <int N> struct Text {
    char s[N] = {0};
    bool Empty() const { return !s[0]; }
    void Clear() { s[0] = 0; }
    __attribute__((format(printf, 2, 3))) void Set(const char* format, ...) {
        va_list args;
        va_start(args, format);
        std::vsnprintf(s, N, format, args);
        va_end(args);
    }
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        const std::size_t used = std::strlen(s);
        va_list args;
        va_start(args, format);
        std::vsnprintf(s + used, N - used, format, args);
        va_end(args);
    }
};

// ---------- the time table (ms after the first barrel's blast, unless it says otherwise) ----------
constexpr double kFirstArrival = 350;            // the first two barrels arrive
constexpr double kSlotStep = 200;                // the next two arrive this much later, and so on
constexpr double kLastStep = 30;                 // the very last two only this much later: they fly right into the blast before them
constexpr double kFirstWait = 70;                // no barrel is made before this
constexpr double kFloor = 35;                    // between two barrels made ...
constexpr int kFloorFrames = 2;                  // ... and in frames
constexpr double kRootTooOld = 400;              // the first one must be made by then: the game frees a blown barrel after about 530 ms
constexpr double kShortest = 0.30, kLongest = 0.90;      // flight time in seconds. Longer: the barrel is made later

// ---------- when no more barrels are made ----------
constexpr double kQuiet = 1200, kQuietFrom = 850;        // nothing of the chain has blown for this long, from this time on
constexpr double kSlotStands = 350;              // both barrels of a slot arrived and stand this long
constexpr double kSlotLate = 100, kSlotSilence = 550;    // or: this long after their planned arrival, and no blast at all for that long
constexpr double kMemberStands = 550, kMemberSilence = 550;      // one barrel stands this long with no blast near it for that long
constexpr float kMemberReach = 700;
constexpr float kSpotReach = 900;                // no blast this near to the spot for so long, although some barrel did not blow
constexpr double kSpotSilence = 550, kSpotFrom = 1300;
constexpr float kNearBlast = 700;                // nothing arrives within this time after the last blast near the spot
constexpr double kNothingComes = 700;
constexpr int kMissStop = 20;                    // so many blasts in a row missed the monster
constexpr double kWatchAtMost = 60;              // seconds that the barrels still standing are waited for

// ---------- how many ----------
constexpr int kMostLive = 24;                    // barrels known to the mod at one time, blown ones that the game has not freed yet included
constexpr int kMostStanding = 12;                // of this chain, and placed ones near the spot
constexpr int kMostSharing = 16;                 // standing barrels that share the two numbers of the hunter's place in the room
// Barrels left over from earlier chains count among the 16. A chain never has more than kMostStanding of its own, so with 16 - 12 = 4 of them the
// next chain still has all of its room. In the logs, chains that began with up to 7 never had to wait for room, with 14 or more all of them did.
constexpr int kMostLeftOver = 4;
// Right after a chain up to 8 may stay: in the logs 3 of the 8 chains that began with such a barrel began within 0.7 s of the chain before, and a
// barrel that the game is already taking away begins none.
constexpr int kMostJustLeft = 8;
constexpr double kJustLeft = 1000;
constexpr float kFarAway = 3000;                 // of the rest, the ones this far from the hunter are taken away first
constexpr float kNearSpot = 1000;
constexpr int kEarlyFrames = 3;                  // blown this soon after it was made and far from the spot: something at its start set it off

// ---------- a barrel that the game removes at its start, and one that stays standing ----------
constexpr double kBanHalf = 30;                  // no more starts this near to the bearing of a removed one
constexpr double kBanCloser = 0.6;               // every bearing is banned: start closer
constexpr int kMostBans = 12;
constexpr int kReplaceTries = 2, kMostReplacements = 8;
constexpr double kRethrowAfter = 300, kRethrowAgain = 50;        // it stands this long: thrown again; asked again after a short hindrance
constexpr int kMostRethrows = 2;
constexpr double kRethrowShortest = 0.4, kRethrowLongest = 0.6, kRethrowUsual = 0.5;
constexpr float kRethrowHeight = 300, kRethrowFar = 2500;
constexpr double kTail = 700;                    // a barrel left over that the chain's own last blasts set off starts no new chain
constexpr float kTailPlaced = 900;               // ... unless a placed barrel blew this near to it

// ---------- the flight ----------
constexpr float kSpeed = 2500, kNearestStart = 800, kFarthestStart = 2000;   // the start is flight time x speed away
constexpr float kLanding = 150;                  // it lands this far from the spot
constexpr double kScaleFrom = 0.3, kScaleTo = 0.8;       // between these flight times the turn and the height grow
constexpr double kTurnLow = 60, kTurnHigh = 150;         // how far it circles the spot, degrees
constexpr float kPeakLow = 250, kPeakHigh = 600;
constexpr double kTumbles = 2.5, kSpins = 1.5, kYawTurns = 0.25;             // turns: per second end over end, per second around itself; in all
constexpr double kRelayStep = -60;               // the first barrel of a slot lands this much further round than the one of the slot before
constexpr double kSpread = 90, kSpreadGap = 30;  // the second one lands this far from the first, never nearer than the gap
constexpr double kRelayTurnLow = 30, kRelayTurnHigh = 270;
constexpr double kRelayTries[] = {0, 20, -20, 40, -40, 60, -60, 80, -80, 100, 120};
constexpr double kSpreadTries[] = {0, 20, -20, 40, -40, 60, -60, 80, -80, 100, -100, 120, -120, 140, -140, 160, -160};

// ---------- the spot follows the monster ----------
constexpr float kHomingSpeed = 300, kHomingMost = 1500, kHomingStop = 200, kHomingHeight = 200, kHomingRange = 3000;
constexpr double kHomingFresh = 500, kHomingFrame = 0.1;         // ms, s

// ---------- the numbers of a placed barrel ----------
constexpr u32 kFirstNumber = 0xD8, kLastNumber = 0xDF, kMostPlace = 3;       // two numbers for each of the 4 places in the room
constexpr u32 kSummoned = 0x400000;              // the bit that every placed barrel has
constexpr u32 kMostFloor = 15;

// two barrels make one slot: the odd one is the relay (it keeps the fire going round), the even one comes from another side
inline int SlotOf(int link) { return (link + 1) / 2; }
inline bool IsRelay(int link) { return link % 2 == 1; }
inline double FrameMs(double fps) { return Finite(fps) && fps >= 10 && fps <= 1000 ? 1000.0 / fps : 1000.0 / 60; }

// ---------- bearings ----------
inline double Norm(double deg) {
    deg = std::fmod(deg, 360.0);
    if (deg < 0) deg += 360.0;
    return deg >= 360.0 ? 0 : deg;
}
inline double Between(double a, double b) {
    const double d = std::fabs(Norm(a) - Norm(b));
    return d > 180 ? 360 - d : d;
}

// The bearing of the first barrel comes from the number of the frame, so a chain can be repeated in a test (splitmix64).
inline double FirstBearing(i64 frame) {
    u64 x = (static_cast<u64>(frame) ^ 0x53545245414Dull) + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    return Norm(static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0) * 360.0);
}

struct Bans {
    double at[kMostBans] = {};
    int count = 0;
    void Add(double bearing) {
        for (int i = 0; i < count; ++i) if (at[i] == bearing) return;
        if (count == kMostBans) std::memmove(at, at + 1, sizeof at[0] * static_cast<unsigned>(--count));
        at[count++] = bearing;
    }
    bool Has(double bearing) const {
        for (int i = 0; i < count; ++i) if (Between(bearing, at[i]) <= kBanHalf) return true;
        return false;
    }
};

inline Vec PointAt(const Vec& spot, double bearing, float distance) {
    const double r = bearing * kPi / 180.0;
    return {spot.x + static_cast<float>(std::cos(r) * distance), spot.y, spot.z + static_cast<float>(std::sin(r) * distance)};
}

// ---------- a flight ----------
struct Leg {
    Vec start, target, spot;                     // spot: where it was when the barrel was made
    bool circles = false;                        // round the spot and in; a barrel thrown again flies a plain arc
    float distance = 0, peak = 0;
    double bearing = 0, turn = 0, seconds = 0;
    double arrives = kNone;
};

inline double Scale(double seconds) { return std::clamp((seconds - kScaleFrom) / (kScaleTo - kScaleFrom), 0.0, 1.0); }
inline double TurnFor(double seconds) { return kTurnLow + (kTurnHigh - kTurnLow) * Scale(seconds); }
inline float PeakFor(double seconds) { return static_cast<float>(kPeakLow + (kPeakHigh - kPeakLow) * Scale(seconds)); }
inline float StartFor(double seconds) { return std::clamp(static_cast<float>(seconds * kSpeed), kNearestStart, kFarthestStart); }

// The flight of one barrel of a pair. "from" is the end bearing that it turns from: for a relay the one of the slot before (not a number for the
// first slot), for the second barrel the one of its relay. "keep" is the end bearing of a removed relay that this one replaces.
// null = fine, else the reason. A start in a ban is moved: a relay circles more or less, the second barrel lands at another side.
inline const char* PlanLeg(int link, const Vec& spot, i64 frame, double from, double keep, double seconds, double arrives, const Bans& bans,
                           Leg& leg, double& end) {
    if (!Finite(spot)) return "the spot is not a finite place";
    const bool relay = IsRelay(link);
    if (!Finite(from) && !Finite(keep) && link > 1) return "the bearing of the barrel before it is not known";
    const double planned = TurnFor(seconds);
    double turn = planned;
    float distance = StartFor(seconds);
    if (relay) {
        end = Finite(keep) ? Norm(keep) : link > 1 ? Norm(from + kRelayStep) : FirstBearing(frame);
        for (const double more : kRelayTries) {
            const double t = planned + more;
            if (t < kRelayTurnLow - 1e-9 || t > kRelayTurnHigh + 1e-9 || bans.Has(Norm(end - t))) continue;
            turn = t;
            break;
        }
    } else {
        double first = kNone;
        end = kNone;
        for (const double more : kSpreadTries) {
            const double e = Norm(from + kSpread + more);
            if (Between(e, from) < kSpreadGap - 1e-9) continue;
            if (!Finite(first)) first = e;
            if (bans.Has(Norm(e - planned))) continue;
            end = e;
            break;
        }
        if (!Finite(end)) {
            end = first;
            distance = std::max(kNearestStart, static_cast<float>(distance * kBanCloser));
        }
    }
    leg = Leg{};
    leg.bearing = Norm(end - turn);
    leg.start = PointAt(spot, leg.bearing, distance);
    leg.target = PointAt(spot, end, kLanding);
    leg.spot = spot;
    leg.circles = true;
    leg.distance = distance;
    leg.peak = PeakFor(seconds);
    leg.turn = turn;
    leg.seconds = seconds;
    leg.arrives = arrives;
    return Finite(leg.start) && Finite(leg.target) ? nullptr : "the start or the target is not a finite place";
}

// A barrel that stands is thrown again: from there, at its own height, to where the last blast near the spot was (at most kSpotReach from it).
inline const char* PlanRethrow(const Vec& from, const Vec& spot, const Vec& aim, double seconds, double arrives, Leg& leg) {
    if (!Finite(from) || !Finite(spot) || !Finite(aim) || !Finite(seconds)) return "a number is not finite";
    if (std::fabs(from.y - spot.y) > kRethrowHeight) return "it stands too far above or below the spot";
    if (Flat(from, spot) > kRethrowFar) return "it stands too far from the spot";
    if (Flat(aim, spot) > kSpotReach + 1) return "the target is too far from the spot";
    leg = Leg{};
    leg.start = from;
    leg.target = {aim.x, from.y, aim.z};
    leg.distance = Flat(leg.start, leg.target);
    leg.peak = PeakFor(seconds);
    leg.seconds = seconds;
    leg.arrives = arrives;
    return nullptr;
}

// how much of the spot's move since the start a flying barrel has followed: nothing at the start, all of it on arrival
inline Vec Followed(const Vec& moved, double s) {
    if (!Finite(moved)) return {};
    const auto w = static_cast<float>(!(s > 0) ? 0 : s >= 1 ? 1 : s * s * (3 - 2 * s));
    return {moved.x * w, 0, moved.z * w};
}

// s = 0..1. In at first slowly, then fast; the height is a parabola above the start.
inline Vec FlightPoint(const Leg& leg, double s, const Vec& moved) {
    if (!(s > 0)) s = 0;
    if (!leg.circles) {
        if (s >= 1) return leg.target;
        const auto f = static_cast<float>(s);
        return {leg.start.x + (leg.target.x - leg.start.x) * f, leg.target.y + static_cast<float>(4.0 * leg.peak * s * (1.0 - s)),
                leg.start.z + (leg.target.z - leg.start.z) * f};
    }
    Vec p = leg.target;
    if (s < 1) {
        const double e = s * s, r = leg.distance + (Flat(leg.spot, leg.target) - leg.distance) * e, b = (leg.bearing + leg.turn * e) * kPi / 180.0;
        p = {leg.spot.x + static_cast<float>(std::cos(b) * r), leg.spot.y + static_cast<float>(4.0 * leg.peak * s * (1.0 - s)),
             leg.spot.z + static_cast<float>(std::sin(b) * r)};
    }
    const Vec more = Followed(moved, s);
    return {p.x + more.x, p.y, p.z + more.z};
}

// ---------- rotations ----------
inline bool IsRotation(const Quat& q) {
    return std::fabs(std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w) - 1.0f) <= 1e-3f;       // false for anything that is not finite
}
inline Quat Unit(Quat q) {
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / n, q.y / n, q.z / n, q.w / n};
}
inline float YawPart(const Quat& q) { return std::sqrt(q.y * q.y + q.w * q.w); }     // 0.9 is a tilt of about 52 degrees
inline Quat YawOnly(const Quat& q) {
    const float n = YawPart(q);
    return {0, q.y / n, 0, q.w / n};
}
inline double YawOf(const Quat& q) {
    double y = 2.0 * std::atan2(static_cast<double>(q.y), static_cast<double>(q.w)) * 180.0 / kPi;
    while (y > 180) y -= 360;
    while (y <= -180) y += 360;
    return y;
}
inline Quat Yaw(double deg) {
    const double half = deg * kPi / 360.0;
    return {0, static_cast<float>(std::sin(half)), 0, static_cast<float>(std::cos(half))};
}
inline Quat Upright(double yaw) { return Unit(Yaw(yaw + kYawTurns * 360.0)); }       // on arrival

// the horizontal direction of the flight at s, as x and z
inline void Heading(const Leg& leg, double s, const Vec& moved, float& hx, float& hz) {
    if (leg.circles) {
        s = std::clamp(s, 0.0, 1.0);
        const double e = s * s, r0 = leg.distance, r1 = Flat(leg.spot, leg.target), r = r0 + (r1 - r0) * e;
        const double b = (leg.bearing + leg.turn * e) * kPi / 180.0, w = leg.turn * kPi / 180.0;
        double x = std::cos(b) * (r1 - r0) - std::sin(b) * r * w, z = std::sin(b) * (r1 - r0) + std::cos(b) * r * w;
        if (Finite(moved) && (moved.x != 0 || moved.z != 0)) {
            x = 2 * x + 6 * (1 - s) * moved.x;
            z = 2 * z + 6 * (1 - s) * moved.z;
        }
        const double n = std::sqrt(x * x + z * z);
        if (n > 1e-9) {
            hx = static_cast<float>(x / n);
            hz = static_cast<float>(z / n);
            return;
        }
    }
    const float x = leg.target.x - leg.start.x, z = leg.target.z - leg.start.z, n = std::sqrt(x * x + z * z);
    hx = n > 1e-6f ? x / n : 1;
    hz = n > 1e-6f ? z / n : 0;
}

// First the turn around the barrel's own long axis, then the tumble around the horizontal axis at right angles to the flight.
inline Quat Tumble(const Leg& leg, double s, double yaw, const Vec& moved) {
    float hx, hz;
    Heading(leg, s, moved, hx, hz);
    const double at = std::clamp(s, 0.0, 1.0);
    const auto half = static_cast<float>(kTumbles * leg.seconds * 360.0 * at * kPi / 180.0) * 0.5f;
    const float sine = std::sin(half);
    const Quat t{-hz * sine, 0, hx * sine, std::cos(half)}, y = Yaw(yaw + kYawTurns * 360.0 * at + kSpins * leg.seconds * 360.0 * at);
    return Unit({t.x * y.w + y.x * t.w + (t.y * y.z - t.z * y.y), t.y * y.w + y.y * t.w + (t.z * y.x - t.x * y.z),
                 t.z * y.w + y.z * t.w + (t.x * y.y - t.y * y.x), t.w * y.w - (t.x * y.x + t.y * y.y + t.z * y.z)});
}

// ---------- the spot follows the monster ----------
// the nearest monster that the spot may follow, else the nearest one; -1 = none
inline int Nearest(const Vec* monsters, int count, const Vec& spot, const Vec& root) {
    int best = -1;
    bool may = false;
    for (int i = 0; i < count; ++i) {
        const Vec& m = monsters[i];
        if (!Finite(m)) continue;
        const bool can = std::fabs(m.y - root.y) <= kHomingHeight && Flat(m, spot) <= kHomingRange;
        if (best >= 0 && (may > can || (may == can && !(Flat(m, spot) < Flat(monsters[best], spot))))) continue;
        best = i;
        may = can;
    }
    return best;
}

// One step: only horizontally, not nearer to the monster than kHomingStop, not farther from the first barrel than kHomingMost.
inline Vec Follow(Vec spot, const Vec& root, const Vec* monsters, int count, double seconds) {
    if (!Finite(root)) return spot;
    if (!Finite(spot)) spot = root;
    spot.y = root.y;
    const int n = Nearest(monsters, count, spot, root);
    if (n < 0 || std::fabs(monsters[n].y - root.y) > kHomingHeight) return spot;
    const float hx = monsters[n].x - spot.x, hz = monsters[n].z - spot.z, far = std::sqrt(hx * hx + hz * hz);
    if (far > kHomingRange || far <= kHomingStop) return spot;
    const double dt = Finite(seconds) ? std::clamp(seconds, 0.0, kHomingFrame) : 0;
    const auto step = static_cast<float>(std::min(kHomingSpeed * dt, static_cast<double>(far - kHomingStop)));
    if (!(step > 0)) return spot;
    float x = spot.x + hx / far * step - root.x, z = spot.z + hz / far * step - root.z;
    const float off = std::sqrt(x * x + z * z);
    if (off > kHomingMost) {
        x *= kHomingMost / off;
        z *= kHomingMost / off;
    }
    const Vec next{root.x + x, root.y, root.z + z};
    return Finite(next) ? next : spot;
}

// ---------- a barrel as the game tells it ----------
struct Key {                                     // the game uses an address again, so the frame in which it was made belongs to it
    u64 at = 0;
    i64 made = -1;
    bool operator==(const Key&) const = default;
};

enum class Cause { Unknown, Barrel, Slinger, Weapon, Other };                // what set it off
enum class Owner { Unknown, Own, Other };
enum ShotEnd { RanOut = 0, HitSomething = 1, HitNoMonster = 2 };             // the same numbers as in lwy_links.h

struct Blast {
    Key key;
    int own = 0;                                 // number of a barrel that this mod made
    int number = 0;                              // of the others
    bool tracked = false;
    int forMe = -1;                              // made for the own hunter: 1 yes, 0 no, -1 not known
    i64 frame = 0, ts = 0;
    bool mainThread = true;
    int epoch = 0, quest = 0;
    Cause cause = Cause::Unknown;
    Owner owner = Owner::Unknown;
    bool readable = false, setUp = false;
    Vec pos;
    Quat quat;
    u32 number4 = 0, floor = 0, place = 0, kind = 0, flags = 0;              // +0xBE4, +0xBF0, +0xC20, +0xC08, +0x928
    u32 state = 0;
    float health = 0;
    const char* inTheAir = nullptr;              // an own barrel whose flight did not end by arriving: why
    bool shot = false;                           // with the slinger (the mod SlingerMegaBarrel)
    int shotEnd = RanOut;
    Vec other[2];                                // more spots to try when there is no ground at the first one
    int others = 0;
};

// null = these are the numbers of a barrel that a hunter placed
inline const char* PlaceProblem(u32 number, u32 place) {
    if (place > kMostPlace) return "its hunter has no place in the room";
    return (number | 1u) == kFirstNumber + 2 * place + 1 ? nullptr : "its number is not one of its hunter's";
}
inline const char* ValueProblem(const Blast& b) {
    if (!Usable(b.pos)) return "its place is not finite or too far away";
    const float n = b.quat.x * b.quat.x + b.quat.y * b.quat.y + b.quat.z * b.quat.z + b.quat.w * b.quat.w;
    if (!Finite(n) || std::fabs(n - 1) > 0.02f) return "its rotation is no rotation";
    if (const char* why = PlaceProblem(b.number4, b.place)) return why;
    if (b.kind != 2) return "it is not registered as a placed one";
    if (!(b.flags & kSummoned)) return "it does not have the mark of a placed one";
    return YawPart(b.quat) >= 0.9f ? nullptr : "it is tilted too far";
}

// ---------- a barrel shot with the slinger ----------
// It was never placed: it has no number, blows in its own update (often in another thread) with full health, and often in the air at a monster's
// body. The game removes a barrel that has no ground within about 100 u above and 300 u below its start, so the height of the ground counts. It
// can be at the blast, at the feet of the monster that was hit, or at the hunter's feet: up to three spots, the likeliest first.
constexpr float kShotMonster = 1200;             // the nearest large monster at most this far away
constexpr float kShotLow = 100, kShotDrop = 500, kShotHang = 200, kShotOther = 150, kShotWall = 400;
constexpr int kTriesFirst = 2, kTriesHitGround = 3, kTriesOnly = 4;          // barrels removed at a spot before the next one is tried
constexpr double kFuse = 1000;                   // ms: a lit barrel blows one frame later

inline const char* ShotProblem(const Blast& b) {
    if (!b.readable) return "values not all readable";
    if (b.number4 || b.kind) return "it has numbers that a shot barrel does not have";
    return b.place > kMostPlace ? "its hunter has no place in the room" : nullptr;
}

// the spot under a blast over ground at this height; false = the blast would not reach barrels on that ground
inline bool SpotOver(const Vec& blast, float ground, Vec& spot) {
    spot = blast;
    if (blast.y - ground <= kShotLow) return true;
    spot.y = std::max(ground, blast.y - kShotDrop);
    return spot.y - ground <= kShotHang;
}

// Makes a placed barrel of a shot one: at the first of its spots, with the numbers of its hunter. null = done, else why not.
inline const char* AsPlaced(Blast& b, const Vec* monsters, int count, const Vec* hunter) {
    if (const char* why = ShotProblem(b)) return why;
    if (!Finite(b.pos)) return "its place is not finite";
    const Vec blast = b.pos;
    Vec spots[3];
    int n = 0;
    auto add = [&](const Vec& at) {
        for (int i = 0; i < n; ++i) if (std::fabs(spots[i].y - at.y) < kShotOther) return;
        spots[n++] = at;
    };
    auto below = [&](const Vec& feet) { return Finite(feet) && feet.y <= blast.y + kShotLow; };         // feet above it say nothing about the ground
    const Vec* near = nullptr;
    for (int i = 0; i < count; ++i) {
        const Vec& m = monsters[i];
        if (below(m) && Flat(m, blast) <= kShotMonster && (!near || Flat(m, blast) < Flat(*near, blast))) near = &m;
    }
    int end = b.shotEnd;
    if (end == RanOut && !near) return "it blew in the air with no large monster near: the height of the ground is not known";
    // well above a monster on the hunter's own ground: it hit a wall, so the ground is where the monster stands
    const float above = near ? blast.y - near->y : 0;
    if (end == HitNoMonster && above > kShotHang && above <= kShotWall && hunter && std::fabs(hunter->y - near->y) <= kShotLow) end = HitSomething;
    if (end == HitNoMonster || !near) add(blast);
    Vec at;
    if (near && SpotOver(blast, near->y, at)) add(at);
    if (hunter && below(*hunter) && SpotOver(blast, hunter->y, at)) add(at);
    if (!n) return "it blew too high above the ground";
    if (end == HitSomething) add(blast);
    b.pos = spots[0];
    b.others = n - 1;
    for (int i = 1; i < n; ++i) b.other[i - 1] = spots[i];
    b.number4 = kFirstNumber + 2 * b.place;
    b.kind = 2;
    b.health = 0;
    return nullptr;
}

}  // namespace
