// Shiny Drops Galore (ShinyDropsGalore), the version for Stracker's Loader.
//
// When a large monster loses health, whoever hit it, it drops many shiny drops at once:
//   0: on the first hit, 10 times the number that the monster can normally drop (its limits);
//   1: on every hit, drops until the ground holds the normal limit; picking up never uses the limit up;
//   2: on the first hit, 60 drops in all, shared out like the normal limits.
// A monster keeps the choice from its first hit. It works the same alone and in multiplayer, also without a quest and in the Guiding Lands.
//
// The game has 11 kinds of drops. Every monster has a drop manager inside itself (+0x1D0D8) with two numbers for each kind: the limit (how
// many can still be picked up) and how many lie on the ground. The drops are made with the game's own function for them, called from the
// per-frame call, so the game decides what a drop gives and refuses the kinds that the rank or the place does not allow. The only thing
// written are the limits. At most 8 drops are made in a frame, and none while 150 or more lie on the ground: the rest waits.
//
// The function is only called for a monster that is in the game's own list of living monsters in this very frame and whose drop manager
// belongs to it. After a quest is left, the monsters that are still there are not touched any more.
#include "../../base/lwy_game.h"

#include <climits>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using i32 = std::int32_t;
using u64 = std::uint64_t;

constexpr int kKinds = 11;
constexpr u64 kManager = 0x1D0D8;                                                   // in the monster; its parts:
constexpr u64 kOwner = 0x08, kLimits = 0x18, kOnGround = 0x44, kOwnRows = 0x7C;     // pointer; 11 ints each
constexpr u64 kPosition = 0x240;                                                    // of the monster: 3 floats, where the game itself drops
constexpr u64 kData = 0x89E0, kDropFile = 0xF8, kRewardFile = 0xF0;                 // monster -> its data -> two of its files
constexpr u64 kFileLimits = 0xB8;                                                   // drop file: the 11 normal limits
constexpr u64 kRowTable = 0xB8, kRowTableSize = 0xC8, kRows = 0x0C;                 // reward file: per quest rank, a row for each kind
constexpr u64 kQuestRank = 0x80;                                                    // sQuest
constexpr u64 kHighKinds = 0x8E6;                                                   // AI, byte: the game takes kinds 8-10 for 5-7

constexpr int kPerFrame = 8, kGroundLimit = 150;
constexpr int kTimes = 10, kInAll = 60, kMaxRefusals = 3;
constexpr double kTryAgain = 5.0;        // seconds until a monster that could drop nothing is tried again
constexpr double kRefusedWait = 1.0;     // seconds after a refused drop
constexpr double kTopUpEvery = 0.25;     // "every hit": seconds between two refills

enum How { TenTimes, EveryHit, Sixty };
constexpr const char* kHowEn[] = {"First hit: 10 times the limit", "Every hit: up to the limit", "First hit: 60 drops", nullptr};
constexpr const char* kHowJa[] = {"最初の一撃で、上限の 10 倍", "一撃ごとに、上限まで", "最初の一撃で、60 個", nullptr};

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "Mode", .kind = Kind::Choice, .value = TenTimes, .low = 1, .en = "How many", .ja = "落とし方",
     .helpEn = "The limit is how many shiny drops the monster can normally drop; with the second choice it never runs out. "
               "A change counts for monsters not hit yet.",
     .helpJa = "「上限」は、そのモンスターがふつうに落とせる数です。2 番目は、いくら拾っても尽きません。変えると、まだ攻撃を受けていないモンスターから効きます。",
     .choicesEn = kHowEn, .choicesJa = kHowJa},
};
Setting &gEnabled = gSettings[0], &gHow = gSettings[1];

// ---------- the game's code ----------
// The function that makes a drop. what: 0 = a shiny drop, within the limits. The last two are the values that the game gives for these.
using MakeDrop = void (*)(u64 manager, int what, std::uint32_t kind, const float* where, long long, int);
MakeDrop gMakeDrop;
constexpr addr::Code kMakeDrop{0x2CB220, false, {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x55, 0x56, 0x41, 0x54, 0x41, 0x56, 0x48, 0x8D, 0xAC, 0x24, 0xD8,
                                                 0xFD, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x28, 0x03, 0x00, 0x00, 0x41, 0x8B, 0xF0, 0x44, 0x8B, 0xE2}};

// Places in the code that show that the numbers above are right for this game.
struct Place {
    const char* name;
    u64 rva;
    std::size_t size;                    // of the bytes, at least 6
    unsigned char bytes[36] = {};
    template <std::size_t N>
    constexpr Place(const char* what, u64 where, const unsigned char (&code)[N]) : name(what), rva(where), size(N) {
        for (std::size_t i = 0; i < N; ++i) bytes[i] = code[i];
    }
};
constexpr Place kPlaces[] = {
    {"limit and number on the ground", 0x2CB3C7, {0x48, 0x63, 0xC6, 0x41, 0x8B, 0x4C, 0x86, 0x18, 0x85, 0xC9, 0x0F, 0x84, 0x3C, 0x04,
                                                  0x00, 0x00, 0x41, 0x39, 0x4C, 0x86, 0x44, 0x0F, 0x83, 0x31, 0x04, 0x00, 0x00}},
    {"position of a drop", 0x2CCDFE, {0xF3, 0x0F, 0x10, 0xB0, 0x40, 0x02, 0x00, 0x00, 0xF3, 0x0F, 0x10, 0xB8, 0x44, 0x02, 0x00, 0x00,
                                      0xF3, 0x44, 0x0F, 0x10, 0x80, 0x48, 0x02, 0x00, 0x00}},
    {"drop manager", 0x1CC8B31, {0x44, 0x8B, 0x46, 0x14, 0x48, 0x8D, 0x8F, 0xD8, 0xD0, 0x01, 0x00, 0x0F, 0xB6, 0x56, 0x10}},
    {"drop file", 0x1CB7080, {0x48, 0x8B, 0x81, 0xE0, 0x89, 0x00, 0x00, 0x48, 0x8B, 0x80, 0xF8, 0x00, 0x00, 0x00, 0xC3}},
    {"reward rows", 0x1CB7257, {0x8B, 0x90, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x81, 0xE0, 0x89, 0x00, 0x00, 0x4C, 0x69, 0xC2, 0xC8, 0x00,
                                0x00, 0x00, 0x48, 0x8B, 0x80, 0xF0, 0x00, 0x00, 0x00, 0x48, 0x05, 0xB8, 0x00, 0x00, 0x00}},
};

bool AsExpected(const Place& p) {
    unsigned char now[sizeof p.bytes];
    // another mod's jump over the first 5 bytes is all right
    if (Read(Exe() + p.rva, now, p.size) &&
        (!std::memcmp(now, p.bytes, p.size) || (now[0] == 0xE9 && !std::memcmp(now + 5, p.bytes + 5, p.size - 5)))) return true;
    Log("the game's code at exe+0x%llX (%s) is not the expected one", static_cast<unsigned long long>(p.rva), p.name);
    return false;
}

// ---------- the monsters ----------
struct Numbers { i32 of[kKinds] = {}; };

long long Sum(const Numbers& n) {
    long long sum = 0;
    for (const i32 v : n.of) sum += v;
    return sum;
}

struct Pair { int asked, made; };        // the kind the function is asked for, and the kind that lies on the ground then

// Tells whether another monster was made at the same address: its method table, its AI and its type.
struct Identity {
    u64 table = 0, ai = 0;
    i32 type = -1;
    bool operator==(const Identity&) const = default;
};

struct Monster {
    u64 at = 0;                          // the monster; 0 = this place is free
    Identity is;
    bool listed = false;                 // in the game's list in this frame
    bool known = false;                  // its limits were read
    bool leftAlone = false;              // small, or from a quest that is over
    bool told = false;
    double firstSeen = 0;
    Numbers limits;                      // the normal ones
    bool healthKnown = false;
    float health = 0;

    bool dropped = false;                // it had its first drops
    int how = 0;
    Pair pairs[kKinds] = {};
    int pairCount = 0;
    double tryAt = 0, refillAt = 0, lookAt = 0;
    bool burstOver = false;
    int made = 0, refused = 0, refills = 0, putBack = 0;       // for the log
    Numbers madeOf;

    u64 Manager() const { return at + kManager; }
};
constexpr int kMaxMonsters = addr::Enemies::kListSize;
Monster gMonsters[kMaxMonsters];

struct Job {                             // drops that are still to be made
    Monster* monster;
    int asked, made, left, refusals;
    double waitUntil;
};
Job gJobs[kMaxMonsters * kKinds];        // one for each kind of a monster at most
int gJobCount;
bool gWaiting;                           // enough drops lie on the ground
int gWaits;
double gTellWaitAt;
QuestWatch gQuest;

// 11 numbers for the log
struct Text { char s[kKinds * 12 + 1]; };
Text Row(const Numbers& n) {
    Text t{};
    for (int k = 0, at = 0; k < kKinds; ++k)
        at += std::snprintf(t.s + at, sizeof t.s - static_cast<std::size_t>(at), k ? ",%d" : "%d", static_cast<int>(n.of[k]));
    return t;
}

unsigned Short(const Monster& m) { return static_cast<unsigned>(m.at & 0xFFFFFF); }

void RemoveJob(int which) {
    --gJobCount;
    for (int i = which; i < gJobCount; ++i) gJobs[i] = gJobs[i + 1];
}

void RemoveJobsOf(const Monster& m) {
    for (int i = gJobCount - 1; i >= 0; --i) if (gJobs[i].monster == &m) RemoveJob(i);
}

int DropsWaiting(const Monster* of = nullptr) {
    int n = 0;
    for (int i = 0; i < gJobCount; ++i) if (!of || gJobs[i].monster == of) n += gJobs[i].left;
    return n;
}

// Reads nothing of the monster: it may be gone.
void Summary(const Monster& m, const char* why) {
    if (!m.known || m.leftAlone) return;
    if (!m.dropped) Detail("%s: monster %d @%06X got no extra drops", why, m.is.type, Short(m));
    else
        Detail("%s: monster %d @%06X (%s): %d drops made, by kind [%s], %d refused, %d refills, %d put back on the limits", why, m.is.type, Short(m),
               kHowEn[m.how], m.made, Row(m.madeOf).s, m.refused, m.refills, m.putBack);
}

void Forget(Monster& m) {
    Summary(m, "gone");
    RemoveJobsOf(m);
    m = Monster{};
}

bool ReadIdentity(u64 monster, Identity& is) {
    return Read(monster, is.table) && Read(monster + addr::Monster::kAi, is.ai) && Read(monster + addr::Monster::kType, is.type);
}

// Compares the game's list with what is known. A monster can be missing in the list for a moment and keeps what is known about it then, as
// long as the same object is still there. The game often makes the next monster at the address of the last one.
void Look(double now) {
    for (Monster& m : gMonsters) {
        m.listed = false;
        Identity is;
        if (m.at && !(ReadIdentity(m.at, is) && is == m.is)) Forget(m);
    }
    u64 list[kMaxMonsters];
    const int n = Monsters(list, kMaxMonsters);
    for (int i = 0; i < n; ++i) {
        Monster *place = nullptr, *free = nullptr;
        for (Monster& m : gMonsters) {
            if (m.at == list[i]) place = &m;
            if (!m.at && !free) free = &m;
        }
        if (!place && free && ReadIdentity(list[i], free->is)) {
            place = free;
            place->at = list[i];
            place->firstSeen = now;
        }
        if (place) place->listed = true;
    }
}

// Is this really its drop manager? Asked in every frame before something is written or called.
bool HasManager(const Monster& m) {
    u64 owner;
    return Read(m.Manager() + kOwner, owner) && owner == m.at;
}

bool NormalLimits(const Monster& m, Numbers& limits) {
    const u64 data = Ptr(m.at + kData), file = data ? Ptr(data + kDropFile) : 0;
    return file && Read(file + kFileLimits, limits);
}

// The row of the reward table for a kind: the monster's own one, or the one for the rank of the quest. Below 0 = this kind gives nothing.
int RowOf(const Monster& m, int kind) {
    const unsigned at = 4u * static_cast<unsigned>(kind);
    i32 row;
    if (Read(m.Manager() + kOwnRows + at, row) && row >= 0) return row;
    const u64 data = Ptr(m.at + kData), file = data ? Ptr(data + kRewardFile) : 0, quest = Singleton(addr::kSQuestPtr);
    std::uint32_t rank;
    if (!file || !quest || !Read(quest + kQuestRank, rank) || rank >= 64) return -1;
    return Read(file + kRowTable + rank * kRowTableSize + kRows + at, row) ? row : -1;
}

int KindMadeFor(const Monster& m, int asked) {
    if (asked < 5 || asked > 7) return asked;
    const u64 ai = Ptr(m.at + addr::Monster::kAi);
    std::uint8_t high;
    return ai && Read(ai + kHighKinds, high) && high ? asked + 3 : asked;
}

bool ReadKind(const Monster& m, int kind, i32& limit, i32& ground) {
    const unsigned at = 4u * static_cast<unsigned>(kind);
    return Read(m.Manager() + kLimits + at, limit) && Read(m.Manager() + kOnGround + at, ground);
}

bool WriteLimit(const Monster& m, int kind, i32 limit) { return Write(m.Manager() + kLimits + 4u * static_cast<unsigned>(kind), limit); }

// ---------- making drops ----------
// Makes one drop and gives the kind that there is one more of on the ground now; -1 = the game made none.
int DropOne(Monster& m, int asked) {
    Numbers before, after;
    alignas(16) float where[4] = {};
    if (!Read(m.Manager() + kOnGround, before) || !Read(m.at + kPosition, where, 3 * sizeof(float))) return -1;
    gMakeDrop(m.Manager(), 0, static_cast<std::uint32_t>(asked), where, 10, -1);
    if (!Read(m.Manager() + kOnGround, after)) return -1;
    for (int k = 0; k < kKinds; ++k) {
        if (after.of[k] <= before.of[k]) continue;
        ++m.made;
        ++m.madeOf.of[k];
        return k;
    }
    return -1;
}

// Wants as many drops of a kind as its limit still allows.
bool Ask(Monster& m, const Pair& p) {
    i32 limit, ground;
    if (!ReadKind(m, p.made, limit, ground) || limit <= ground) return false;
    const int left = limit - ground;
    for (int i = 0; i < gJobCount; ++i) {
        Job& j = gJobs[i];
        if (j.monster != &m || j.made != p.made) continue;
        if (j.left < left) j.left = left;
        return true;
    }
    gJobs[gJobCount++] = {&m, p.asked, p.made, left, 0, 0};
    return true;
}

int DropsOnGround() {
    long long n = 0;
    Numbers ground;
    for (const Monster& m : gMonsters)
        if (m.at && m.known && !m.leftAlone && Read(m.Manager() + kOnGround, ground)) n += Sum(ground);
    return n > INT_MAX ? INT_MAX : static_cast<int>(n);
}

// 60 drops, shared by the normal limits of the kinds; what is left over goes to the largest remainders. The drops made for the test count.
void ShareSixty(const Monster& m, const Numbers& tested, Numbers& plan) {
    long long limits = 0;
    int rest = kInAll, over = kInAll;
    double remainder[kKinds] = {};
    for (int i = 0; i < m.pairCount; ++i) {
        limits += m.limits.of[m.pairs[i].made];
        rest -= tested.of[m.pairs[i].made];
    }
    if (rest < 0) rest = 0;
    for (int i = 0; i < m.pairCount; ++i) {
        const int kind = m.pairs[i].made;
        const double exact = static_cast<double>(rest) * m.limits.of[kind] / static_cast<double>(limits > 1 ? limits : 1);
        const int whole = static_cast<int>(exact);
        remainder[i] = exact - whole;
        plan.of[kind] = tested.of[kind] + whole;
        over -= plan.of[kind];
    }
    for (bool given[kKinds] = {}; over > 0; --over) {
        int best = -1;
        for (int i = 0; i < m.pairCount; ++i) {
            if (given[i]) continue;
            if (best < 0 || remainder[i] > remainder[best] ||
                (remainder[i] == remainder[best] && m.limits.of[m.pairs[i].made] > m.limits.of[m.pairs[best].made]))
                best = i;
        }
        if (best < 0) break;
        given[best] = true;
        ++plan.of[m.pairs[best].made];
    }
}

void FirstDrops(Monster& m, int how, double now) {
    m.tryAt = now + kTryAgain;
    Numbers limitsBefore, groundBefore, tested, ground, plan, limits;
    Read(m.Manager() + kLimits, limitsBefore);
    Read(m.Manager() + kOnGround, groundBefore);

    // Which kinds does the game drop here? One of each is tried. For a kind whose limit is used up, the limit is raised by one for the
    // test, and put back when the game refuses it.
    int refused = 0;
    for (int asked = 0; asked < kKinds; ++asked) {
        const int expected = KindMadeFor(m, asked);
        i32 limit, there;
        bool have = m.limits.of[asked] <= 0 || m.limits.of[expected] <= 0 || RowOf(m, asked) < 0 || RowOf(m, expected) < 0;
        for (int i = 0; i < m.pairCount; ++i) have |= m.pairs[i].made == expected;
        if (have || !ReadKind(m, expected, limit, there)) continue;
        const bool raised = limit <= there && WriteLimit(m, expected, there + 1);
        const int made = DropOne(m, asked);
        if (made < 0) {
            ++refused;
            if (raised) WriteLimit(m, expected, limit);
            continue;
        }
        ++tested.of[made];
        bool known = false;
        for (int i = 0; i < m.pairCount; ++i) known |= m.pairs[i].made == made;
        if (!known) m.pairs[m.pairCount++] = {asked, made};
    }
    if (!m.pairCount) {
        Detail("monster %d @%06X was hit, but the game makes no drop here (%d kinds refused); tried again on a hit after %.0f s", m.is.type, Short(m),
               refused, kTryAgain);
        return;
    }
    m.dropped = true;
    m.how = how;

    // How many of each kind, and the limits for them.
    Read(m.Manager() + kOnGround, ground);
    if (how == Sixty) ShareSixty(m, tested, plan);
    for (int i = 0; i < m.pairCount; ++i) {
        const int kind = m.pairs[i].made;
        long long limit;
        if (how == EveryHit) {
            plan.of[kind] = m.limits.of[kind];
            limit = plan.of[kind] > ground.of[kind] ? plan.of[kind] : ground.of[kind];
        } else {
            const long long all = how == TenTimes ? static_cast<long long>(m.limits.of[kind]) * kTimes : plan.of[kind];
            plan.of[kind] = static_cast<i32>(all < INT_MAX ? all : INT_MAX);
            const long long more = all - tested.of[kind];
            limit = ground.of[kind] + (more > 0 ? more : 0);
        }
        WriteLimit(m, kind, static_cast<i32>(limit < INT_MAX ? limit : INT_MAX));
    }
    Read(m.Manager() + kLimits, limits);
    for (int i = 0; i < m.pairCount; ++i) Ask(m, m.pairs[i]);
    const int waiting = DropsWaiting(&m);
    m.refillAt = now + kTopUpEvery;
    m.lookAt = now + 0.5;
    m.burstOver = waiting == 0;
    Detail("monster %d @%06X was hit (%s): plan by kind [%s], limits [%s] -> [%s], on the ground before [%s]; %d made at once, %d follow", m.is.type,
           Short(m), kHowEn[how], Row(plan).s, Row(limitsBefore).s, Row(limits).s, Row(groundBefore).s, m.made, waiting);
}

// ---------- every frame ----------
// The first look at a monster: its normal limits.
void GetToKnow(Monster& m, double now) {
    if (!m.listed) return;
    const bool waited = now - m.firstSeen >= 10;
    if (!HasManager(m)) {
        if (waited && !m.told) Detail("monster %d @%06X has no drop manager of its own; left alone", m.is.type, Short(m));
        m.told |= waited;
        return;
    }
    Numbers normal, limits;
    if (!NormalLimits(m, normal) || Sum(normal) <= 0 || !Read(m.Manager() + kLimits, limits)) return;
    if (Sum(limits) <= 0 && !waited) return;             // the game has not copied them yet; after 10 seconds: they are used up
    m.limits = normal;
    m.known = true;
    bool small = true;
    for (const i32 v : normal.of) small &= v <= 1;
    m.leftAlone = small;
    if (small) {
        Detail("monster %d @%06X: small, left alone", m.is.type, Short(m));
        return;
    }
    Numbers rows;
    for (int k = 0; k < kKinds; ++k) rows.of[k] = RowOf(m, k);
    float health = 0, most = 0;
    HealthOf(m.at, true, health, most);
    Detail("monster %d @%06X: normal limits [%s], now [%s], reward rows [%s], health %.0f of %.0f", m.is.type, Short(m), Row(normal).s, Row(limits).s,
           Row(rows).s, health, most);
}

void Step(Monster& m, double now) {
    if (m.leftAlone) return;
    if (!m.known) {
        GetToKnow(m, now);
        return;
    }
    if (!m.listed) return;
    if (!HasManager(m)) {
        Summary(m, "its drop manager belongs to another monster now");
        m.leftAlone = true;
        RemoveJobsOf(m);
        return;
    }
    if (m.lookAt > 0 && now >= m.lookAt) {
        m.lookAt = 0;
        Numbers limits, ground;
        if (Read(m.Manager() + kLimits, limits) && Read(m.Manager() + kOnGround, ground))
            Detail("half a second later, monster %d @%06X: limits [%s], on the ground [%s]", m.is.type, Short(m), Row(limits).s, Row(ground).s);
    }
    float health, most;
    if (!HealthOf(m.at, true, health, most)) return;
    const bool hit = m.healthKnown && health < m.health - 0.01f;
    m.healthKnown = true;
    m.health = health;
    if (!gEnabled.On()) return;

    if (m.dropped && m.how == EveryHit)                  // picking up takes one off the limit
        for (int i = 0; i < m.pairCount; ++i) {
            const int kind = m.pairs[i].made;
            i32 limit, ground;
            const i32 normal = m.limits.of[kind];
            if (ReadKind(m, kind, limit, ground) && limit < normal && WriteLimit(m, kind, normal)) m.putBack += normal - limit;
        }
    if (!hit) return;
    if (!m.dropped) {
        if (now >= m.tryAt && DropsOnGround() < kGroundLimit) FirstDrops(m, gHow.I(), now);
    } else if (m.how == EveryHit && now >= m.refillAt) {
        m.refillAt = now + kTopUpEvery;
        bool any = false;
        for (int i = 0; i < m.pairCount; ++i) any |= Ask(m, m.pairs[i]);
        m.refills += any;
    }
}

// true when this job is over
bool WorkOn(Job& j, int& budget, double now) {
    Monster& m = *j.monster;
    i32 limit, ground;
    if (j.left <= 0 || !HasManager(m) || !ReadKind(m, j.made, limit, ground) || ground >= limit) return true;
    --budget;
    if (DropOne(m, j.asked) >= 0) {
        j.refusals = 0;
        return --j.left <= 0;
    }
    ++m.refused;
    ++j.refusals;
    j.waitUntil = now + kRefusedWait;
    Detail("monster %d @%06X: the game refused a drop of kind %d, %d left (%d. time in a row%s)", m.is.type, Short(m), j.asked, j.left, j.refusals,
           j.refusals >= kMaxRefusals ? ", given up" : "");
    return j.refusals >= kMaxRefusals;
}

void MakeDrops(double now) {
    if (!gJobCount) return;
    const int ground = DropsOnGround();
    const bool full = ground >= kGroundLimit;
    if (full && !gWaiting) {
        ++gWaits;
        if (now >= gTellWaitAt) {
            Detail("%d drops lie on the ground: %d more wait until some are picked up (waited %d times so far)", ground, DropsWaiting(), gWaits);
            gTellWaitAt = now + 10;
        }
    }
    gWaiting = full;
    if (full) return;
    int budget = kGroundLimit - ground < kPerFrame ? kGroundLimit - ground : kPerFrame;
    for (int i = 0; budget > 0 && i < gJobCount;) {
        Monster& m = *gJobs[i].monster;
        if (gJobs[i].waitUntil > now || !m.listed) {     // out of the list for a moment: the drops are kept
            ++i;
            continue;
        }
        if (!WorkOn(gJobs[i], budget, now)) {
            // a refused one waits; otherwise the budget is used up or the next drop of this job is made
            if (gJobs[i].waitUntil > now) ++i;
            continue;
        }
        RemoveJob(i);
        bool more = m.burstOver;
        for (int k = 0; k < gJobCount; ++k) more |= gJobs[k].monster == &m;
        if (more) continue;
        m.burstOver = true;
        Detail("monster %d @%06X: the first drops are all there, %d made, by kind [%s]", m.is.type, Short(m), m.made, Row(m.madeOf).s);
    }
}

// The quest was left: no call for the monsters that are still there, the game clears them away now.
void QuestLeft() {
    if (gJobCount) Detail("%d drops that were still waiting are not made", DropsWaiting());
    gJobCount = 0;
    for (Monster& m : gMonsters) {
        if (!m.at) continue;
        Summary(m, "quest left");
        m.leftAlone = true;
    }
}

void Tick() {
    const double now = Seconds();
    for (QuestEvent e; (e = gQuest.Poll()) != QuestEvent::None;) {
        if (e == QuestEvent::Entered) Detail("quest %d entered", gQuest.id);
        if (e != QuestEvent::Left) continue;
        Detail("quest %d left", gQuest.id);
        QuestLeft();
    }
    Look(now);
    for (Monster& m : gMonsters) if (m.at) Step(m, now);
    if (gEnabled.On()) MakeDrops(now);
}

bool Start() {
    gMakeDrop = GameFunction<MakeDrop>(kMakeDrop, "making a shiny drop");
    bool good = gMakeDrop != nullptr;
    for (const Place& p : kPlaces) good &= AsExpected(p);
    return good;
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "ShinyDropsGalore", .version = MOD_VERSION, .splDll = "ShinyDropsGalore.dll",
    .titleEn = "Shiny Drops Galore", .titleJa = "光る落とし物を一度に落とす",
    .aboutEn = "Large monsters drop many shiny drops at once when they are hit.",
    .aboutJa = "大型モンスターが、攻撃を受けると、光る落とし物を一度にたくさん落とします。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = nullptr, .start = Start, .tick = Tick, .stop = nullptr};
