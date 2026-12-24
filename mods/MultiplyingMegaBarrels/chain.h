// chain.h - one chain: when the next barrel is made, where it starts, and when the chain ends. mod.cpp reads the game, fills in what is asked for
// here, and makes and moves the barrels.
//
//   Idle -> Due (the next barrel may be made) -> Creating -> Due ... -> Watching (no more barrels; the ones still flying land) -> Idle
//
// The first barrel (the root) is one that the hunter placed or shot. The others come in slots of two. Everything is measured from the root's blast.
#pragma once
#include "rules.h"

namespace {

enum class State { Idle, Due, Creating, Watching };
enum class OffFor { None, Quest, Start };        // the chain is switched off for the rest of the quest, or until the game is restarted
enum class Phase { Planned, Flying, Arrived, Stopped };

struct Member {
    Key key;
    int own = 0, link = 0, slot = 0;
    bool relay = false;
    double arrives = kNone, arrived = kNone, firstArrived = kNone;           // planned; the last time; the first time (it may be thrown again)
    double blast = kNone;
    double bearing = kNone, end = kNone;
    Phase phase = Phase::Planned;
    bool standing = false;                       // counts as one that still has to blow
    bool settled = false;                        // blown, removed by the game or gone
    bool lost = false;                           // gone or stopped before it could blow: the ones after it close up
    bool blown = false;                          // its blast was read (only once allowed)
    Vec landing{std::numeric_limits<float>::quiet_NaN(), 0, 0};
    int tries = 0;                               // 1, 2 = it replaces one that the game removed at its start
    int rethrows = 0;
    bool rethrowing = false;                     // asked for or in the air again
    double again = kNone;                        // not asked again before this

    bool OnItsWay() const { return (phase == Phase::Planned || phase == Phase::Flying) && !settled && !lost && !rethrowing; }
    // a barrel thrown again still counts as standing since its first arrival, so the throwing cannot hide that the fire is out
    bool Stood() const { return !settled && Finite(firstArrived) && (phase == Phase::Arrived || rethrowing || rethrows > 0); }
};

struct Replacement {
    int link, slot;
    bool relay;
    double arrives, end;
    int tries;
};

struct Rethrow {
    Key key;
    int run;
    Vec spot, aim;
    double arrives, asked;
    i64 arrivesTs;
};

// what mod.cpp knows when the next barrel is due
struct Situation {
    i64 frame = 0, now = 0;
    const char* questProblem = nullptr;          // null = fine
    int epoch = 0, quest = 0;
    bool missStop = false;
    const char* rootProblem = nullptr;           // the root is still the same blown barrel
    int ownBlown = 0, ownStanding = 0, others = 0, old = 0;                  // barrels that are known
    bool full = false;                           // no room in the list of barrels
    bool inFront = true;
    int sharing = 0, unreadable = 0;             // standing barrels with a number of the root's place in the room; ones that cannot be read
    int placedNear = 0, leftOver = 0;
    bool race = false;                           // the game is making a barrel itself just now
    double fps = 0;
};

struct Plan {
    int run = 0, link = 0;
    Vec pos;
    Quat quat;
    u32 number = 0, floor = 0, place = 0;
    Key root;
    i64 rootTs = 0;
    bool rootNeeded = false;                     // only the first two barrels: later the game has freed the root
    Leg leg;
    int live = 0;
    // for the member that it becomes
    double end = kNone;
    bool last = false, byMisses = false, replaces = false;
    Replacement replacement{};
};

struct RootContext {
    const char* questProblem = nullptr;
    int epoch = 0, quest = 0;
    i64 frame = 0, now = 0;
    const Vec* hunter = nullptr;
    bool windDown = false;                       // the quest is over, the last barrels land
    const Vec* monsters = nullptr;
    int monsterCount = 0;
};

void RunOver(bool dropped);                      // in mod.cpp: a chain has ended

class Chain {
public:
    // ---------- for everybody to read ----------
    bool on = false;
    OffFor off = OffFor::None;
    State state = State::Idle;
    int run = 0, link = 0;                       // number of the chain in this game start; the barrel that is due
    Vec rootSpot, spot;                          // the spot follows the monster
    int made = 0, blown = 0, gone = 0, removed = 0, left = 0, standing = 0;
    int blasts = 0, lastBlastNumber = 0;
    int replaced = 0, rethrown = 0, rethrownBlown = 0, leftOverBlasts = 0, placedBlasts = 0, strays = 0, inFlight = 0, onArrival = 0;
    int mostLive = 0;
    float moved = 0, farthest = 0;               // the spot, in all; from the root
    bool shot = false;
    i64 rootTs = 0, lastMemberTs = 0, lastCreateTs = 0, lastCreateFrame = 0;
    bool createdBefore = false;
    Text<200> stopWhy;                           // why no more barrels were made
    Text<160> endSaid;                           // why the chain ended, for the player

    bool Active() const { return state != State::Idle; }
    bool CanAct() const { return on && off == OffFor::None; }
    bool Follows(int which) const { return Active() && which == run; }       // flights of this chain still follow the spot
    bool Knows(const Key& k) { return Active() && (k == root_.key || Find(k)); }
    bool Stands(const Key& k) {
        const Member* m = Active() ? Find(k) : nullptr;
        return m && m->standing;
    }
    bool HasRoom() const { return members_ < kMembers; }
    const Blast& Root() const { return root_; }

    // ---------- on and off ----------
    void Switch(bool want) {
        if (want == on) return;
        on = want;
        Detail("CHAIN switched %s%s", on ? "on" : "off", off != OffFor::None ? ", but it is off after a problem" : "");
        if (!on && Active()) End(false, "switched off", "switched off (Enabled = 0)");
    }

    void Off(OffFor how, const char* why) {
        if (off == OffFor::None || (off == OffFor::Quest && how == OffFor::Start)) {
            off = how;
            Log("no more barrels %s: %s", how == OffFor::Start ? "until the game is restarted" : "in this quest", why);
        }
        Text<200> text;
        text.Set("chain off (%s)", why);
        if (Active()) End(false, text.s);
    }

    void NewQuest() {
        if (off == OffFor::Quest) off = OffFor::None;
        refusals_ = 0;
    }

    // everything that was known about barrels is void now
    void DropAll(const char* why) {
        interrupted_ = true;
        if (Active()) End(true, why);
    }

    void End(bool dropped, const char* why, const char* said = nullptr) {
        if (!Active()) return;
        endSaid.Set("%.*s", said ? 159 : 60, said ? said : why);
        if (stopWhy.Empty()) stopWhy.Set("%s", why);
        tailRun_ = dropped ? 0 : run;
        tailFrom_ = std::max(lastSeen_, lastMemberTs);
        state = State::Idle;
        ResetWait();
        RunOver(dropped);
        for (int i = 0; i < members_; ++i) member_[i].standing = false;
        standing = 0;
        members_ = replacements_ = 0;
    }

    // ---------- the root ----------
    // The barrels that blew in this frame and belong to no chain. The one that starts a chain is returned, or null.
    const Blast* ChooseRoot(Blast* list, int count, const RootContext& c) {
        lastSeen_ = std::max(lastSeen_, c.now);
        for (int i = 0; i < count; ++i) if (list[i].tracked && !list[i].own && list[i].readable && Finite(list[i].pos)) {
            if (placedCount_ == kPlaced) std::memmove(placed_, placed_ + 1, sizeof placed_[0] * --placedCount_);
            placed_[placedCount_++] = {list[i].ts, list[i].pos};
        }
        int good = 0;
        for (int i = 0; i < count; ++i) if (MayBeRoot(list[i], c)) std::swap(list[good++], list[i]);
        const int best = Choose(list, good);
        if (best < 0) return nullptr;
        root_ = list[best];
        Begin();
        for (int i = 0; i < good; ++i) if (i != best && isFire_[i]) {        // the others of this frame are its first fire
            if (!list[i].readable || !Finite(list[i].pos)) continue;
            AddBlast(std::max(0.0, Ms(list[i].ts - rootTs)), list[i].pos);
            ++(list[i].own ? leftOverBlasts : placedBlasts);
        }
        return &root_;
    }

    void Refused(const Blast* b, const char* why) {
        if (++refusals_ > kRefusals) return;
        if (b) Detail("ROOT refused: %s%d: %s", b->own ? "own " : "barrel ", b->own ? b->own : b->number, why);
        else Detail("ROOT refused: %s", why);
    }

    // ---------- the next barrel ----------
    // true = make it now; the plan is good for this frame only.
    bool Next(const Situation& x, Plan& p) {
        if (state != State::Due) return false;
        Fails fails;
        Waits waits;
        const int k = link;
        const double ms = Ms(x.now - rootTs);

        if (!on || off != OffFor::None) fails.Add(kGateSwitch, "the chain is switched off");
        if (x.questProblem) fails.Add(kGateQuest, "quest not ok: %s", x.questProblem);
        else if (interrupted_) fails.Add(kGateQuest, "the quest or the area changed since the root");
        else if (root_.epoch != x.epoch || root_.quest != x.quest) fails.Add(kGateQuest, "the root is from another quest or area");

        const bool first = !waiting_;            // the blast is read in the frame after it; later than that something is wrong
        if (!root_.mainThread && !root_.shot) fails.Off(kGateTime, OffFor::Quest, "the root's blast was read off the game's thread");
        else if (first && x.frame != root_.frame + 1) fails.Off(kGateTime, OffFor::Quest, "the root's blast was read late");
        else if (!first && x.frame <= waitFrom_) fails.Add(kGateTime, "asked twice in one frame");
        else if (!(ms >= 0) || (first && ms > 100))
            fails.Add(kGateTime, "%.1f ms after the parent's blast read (need 0..100 at the first evaluation)", ms);
        else if (!root_.readable) fails.Add(kGateTime, "the root's values were not all readable");

        const char* odd = ValueProblem(root_);   // it was accepted, so these are the numbers of a placed barrel
        if (!odd && (root_.floor > kMostFloor || root_.health != 0 || root_.state != 8)) odd = "it is not a placed barrel that blew";
        if (root_.readable && odd) fails.Off(kGateRoot, OffFor::Start, "unexpected values of the root: %s", odd);
        const bool rootNeeded = k < 2;
        if (rootNeeded && x.rootProblem) fails.Add(kGateRoot, "parent vtable %s", x.rootProblem);

        const i64 frames = createdBefore ? x.frame - lastCreateFrame : kFloorFrames;
        if (!(ms >= kFirstWait)) waits.Add(kWaitFirst);
        if (frames < kFloorFrames || (createdBefore && !(Ms(x.now - lastCreateTs) >= kFloor))) waits.Add(kWaitFloor);

        // a barrel that replaces a removed one goes first, at the time and place of that one
        const double frameMs = FrameMs(x.fps);
        const Replacement* rp = k >= 2 ? NextReplacement(ms, frameMs) : nullptr;
        const bool misses = !rp && k >= 2 && x.missStop, relay = rp ? rp->relay : IsRelay(k);
        const Member* own = relay ? nullptr : rp ? RelayOf(rp->slot) : LastRegular();        // the relay of this slot
        if (!relay && !rp && own && own->slot != SlotOf(k)) own = nullptr;
        const bool last = !rp && (misses || (!relay && lastSlot_));
        const Member* kept = LastKept();
        const double after = k > 1 && kept ? kept->arrives + (last ? kLastStep : kSlotStep) : kFirstArrival;
        const double arrives = rp ? rp->arrives : own ? own->arrives : after;
        const double raw = (arrives - ms - frameMs) / 1000.0, seconds = !(raw >= kShortest) ? kShortest : std::min(raw, kLongest);
        if (raw > kLongest) waits.Add(kWaitTime);

        const int counted = Counted(), live = x.ownBlown + x.ownStanding + x.others + x.old;
        if (counted + x.placedNear + 1 > kMostStanding) waits.Add(kWaitStanding);
        if (x.sharing + 1 > kMostSharing) waits.Add(kWaitSharing);
        const Text<110> waiting = Waiting(waits, x, counted);
        FireIsOut(x.now, ms, fails);
        if (k >= 2 && NothingComes(ms, arrives, raw, frameMs))
            fails.Add(kGateTime, "stream: nothing arrives within 700 ms of the last blast near the spot");

        if (x.ownBlown + x.ownStanding > kMostLive) fails.Off(kGateLive, OffFor::Start, "own live %d over %d", x.ownBlown + x.ownStanding, kMostLive);
        else if (live + 1 > kMostLive) waits.Add(kWaitLive);
        if (!rootNeeded) {
            const double silent = Ms(x.now - lastBlastTs_);
            if (silent > kQuiet && ms >= kQuietFrom) fails.Add(kGateTime, "stream: no blast for %.0f ms%s", silent, waiting.s);
        } else if (!(ms <= kRootTooOld)) {
            if (waits.Has(kWaitLive)) {
                fails.Add(kGateLive, "live %d still at the cap of %d", live, kMostLive);
                fails.Say(kGateLive, "too many barrels at the spot (%d blasts)", blasts);
            } else {
                fails.Add(kGateTime, "the parent's blast was read %.1f ms ago, over the bound of %.0f ms%s", ms, kRootTooOld, waiting.s);
                fails.Say(kGateTime, "waited too long for the next barrel (%d blasts)", blasts);
                if (waits.Has(kWaitStanding) || waits.Has(kWaitSharing))
                    fails.Say(kGateTime, "stream not started: too many barrels standing (%d own leftovers from earlier runs)", x.leftOver);
            }
        }
        if (x.full) fails.Add(kGateRoom, "track table full");
        if (!x.inFront) fails.Add(kGateFront, "game window not in front");

        p = Plan{};
        if (x.unreadable) fails.Add(kGatePlan, "the number of %d standing barrels is not readable", x.unreadable);
        const int which = rp ? rp->link : k;
        const double from = !rp ? relay ? Anchor(k) : relayEnd_ : !relay && own ? own->end : kNone;
        if (const char* why = PlanLeg(which, spot, x.frame, from, relay && rp ? rp->end : kNone, seconds, arrives, bans_, p.leg, p.end))
            fails.Add(kGatePlan, "stream: %s", why);
        p.run = run;
        p.link = which;
        p.pos = p.leg.start;
        p.quat = YawOnly(root_.quat);
        p.number = which % 2 ? root_.number4 ^ 1u : root_.number4;           // the two numbers of the hunter's place take turns
        p.floor = root_.floor;
        p.place = root_.place;
        p.root = root_.key;
        p.rootTs = rootTs;
        p.rootNeeded = rootNeeded;
        p.live = live;
        p.last = last;
        p.byMisses = !rp && (misses || (!relay && lastByMisses_));
        if (!Usable(p.pos) || !IsRotation(p.quat) || PlaceProblem(p.number, p.place)) fails.Add(kGatePlan, "the plan has unusable numbers");
        if (x.race) waits.Add(kWaitRace);

        if (fails.first < 0 && waits.any) {
            if (first) waitFrom_ = x.frame;
            waiting_ = true;
            return false;
        }
        if (fails.first < 0) {
            if (rp) {
                p.replaces = true;
                p.replacement = *rp;
                Drop(0);
            }
            state = State::Creating;
            ResetWait();
            mostLive = std::max(mostLive, live + 1);
            return true;
        }
        Text<200> why = fails.text;
        if (fails.off == OffFor::None && made > 0) {
            Text<200> text;
            text.Set("the creates stopped at link %d.%d (%s)", run, k, why.s);
            Watch(text.s);
        } else {
            End(false, why.s, fails.said.Empty() ? nullptr : fails.said.s);
        }
        if (fails.off != OffFor::None) Off(fails.off, fails.offText.s);
        return false;
    }

    // The barrel was made and written. raced = the game made one itself during the call.
    void Made(const Plan& p, int own, const Key& key, i64 frame, i64 ts, bool raced) {
        lastCreateFrame = frame;
        lastCreateTs = ts;
        createdBefore = true;
        if (state != State::Creating) return;
        ++made;
        Member& m = member_[members_++];
        m = Member{};
        m.key = key;
        m.own = own;
        m.link = p.link;
        m.arrives = p.leg.arrives;
        m.bearing = p.leg.bearing;
        m.end = p.end;
        m.slot = p.replaces ? p.replacement.slot : SlotOf(p.link);
        m.relay = p.replaces ? p.replacement.relay : IsRelay(p.link);
        m.tries = p.replaces ? p.replacement.tries : 0;
        m.standing = true;
        ++standing;
        if (p.replaces) ++replaced;
        else if (m.relay) relayEnd_ = p.end;
        Trim();
        if (raced) return Watch("a game barrel create ran during our call");
        if (!p.replaces) {
            if (IsRelay(link) && (p.last || p.byMisses)) {                   // the last slot: its second barrel still follows
                lastSlot_ = true;
                lastByMisses_ = p.byMisses;
            } else if (p.byMisses) {
                return Watch("the miss stop: 20 member blasts in a row missed the monster");
            } else if (p.last) {
                return Watch("the last slot was launched");
            }
            ++link;
        }
        state = State::Due;
        ResetWait();
        waiting_ = true;
        waitFrom_ = frame;
    }

    void NotMade(int own, const char* why) {
        if (state != State::Creating) return;
        Text<200> text;
        text.Set("CREATE own#%d NOT made: %s", own, why);
        if (made > 0) return Watch(text.s);
        Text<100> said;
        said.Set("waited too long for the next barrel (%d blasts)", blasts);
        End(false, text.s, std::strstr(why, "over the bound") ? said.s : nullptr);
    }

    // ---------- what happens to the barrels ----------
    // true: a blast that is judged (hit or miss) as number lastBlastNumber + 1. EndIfOver() has to follow
    bool Blew(const Blast& b) {
        if (b.key == root_.key) return Twice(b);
        Member* m = Find(b.key);
        if (!m || m->blown) return m ? Twice(b) : false;
        m->blown = true;
        lastBlastTs_ = std::max(lastBlastTs_, b.ts);
        const bool judged = m->standing;
        if (judged) {
            m->standing = false;
            --standing;
            ++blown;
            ++blasts;
            lastBlastNumber = blown;
            const double ms = Ms(b.ts - rootTs);
            if (b.readable && Finite(b.pos)) AddBlast(ms, b.pos);
            inFlight += m->phase == Phase::Flying;
            onArrival += m->phase == Phase::Arrived;
            const Phase phase = m->phase;
            m->settled = true;
            m->blast = ms;
            m->rethrowing = false;
            rethrownBlown += m->rethrows > 0;
            if (b.readable && Finite(b.pos)) {
                const float far = Distance(b.pos, spot);
                if (b.frame - b.key.made <= kEarlyFrames && !(far <= kNearBlast)) ++strays;
                else if (phase != Phase::Planned && far <= kNearBlast && !(ms <= lastNear_)) lastNear_ = ms;
            }
            lastMemberTs = b.ts;
        }
        return judged;
    }

    void Flew(const Key& key, Phase phase, i64 now) {
        Member* m = Active() ? Find(key) : nullptr;
        if (!m || m->settled) return;
        if (phase == Phase::Stopped && m->rethrowing) {                      // it stays where it is, as one that has arrived
            m->rethrowing = false;
            m->rethrows = kMostRethrows;
            m->phase = Phase::Arrived;
            if (Finite(m->firstArrived)) m->arrived = m->firstArrived;
            return;
        }
        if (phase == Phase::Stopped && (m->phase == Phase::Planned || m->phase == Phase::Flying)) m->lost = true;
        m->phase = phase;
        if (phase != Phase::Arrived) return;
        m->arrived = Ms(now - rootTs);
        if (!Finite(m->firstArrived)) m->firstArrived = m->arrived;
        if (!Finite(firstArrival_)) firstArrival_ = m->arrived;
        if (m->rethrowing) m->rethrowing = false;
        else if (Finite(m->end) && Finite(spot)) m->landing = PointAt(spot, m->end, kLanding);
    }

    // The game removes it because there is no ground at its start. It is replaced, from another side.
    void RemovedAtStart(const Key& key) {
        Member* m = Active() ? Find(key) : nullptr;
        if (!m || !m->standing) return;
        m->standing = false;
        --standing;
        ++removed;
        if (Finite(m->bearing)) bans_.Add(m->bearing);
        m->lost = m->settled = true;
        m->rethrowing = false;
        if (removed <= 20) Detail("CHAIN %d: own %d was removed by the game at its start, bearing %.0f", run, m->own, m->bearing);
        if (shot && state != State::Watching && NobodyFlew() && --triesLeft_ <= 0) {
            if (!root_.others) return Watch("the first barrels were all removed by the game at their start: no ground near the height of the spot");
            const Vec to = root_.other[0];
            root_.other[0] = root_.other[1];
            --root_.others;
            MoveSpot(to, kTriesFirst, "the first barrels were removed at their start");
        }
        if (state != State::Watching && m->link >= 1 && Finite(m->arrives) && m->tries < kReplaceTries) {
            if (replacements_ == kMostReplacements) Drop(0);
            replacement_[replacements_++] = {m->link, m->slot, m->relay, m->arrives, m->end, m->tries + 1};
        }
        EndIfOver();
    }

    void Gone(const Key& key) {                  // freed by the game without a blast
        Member* m = Active() ? Find(key) : nullptr;
        if (!m || !m->standing) return;
        m->standing = false;
        --standing;
        ++gone;
        m->lost = m->settled = true;
        m->rethrowing = false;
        EndIfOver();
    }

    // Over when nothing stands any more, or (with the time) when nothing flies and the ones that stand have stood too long.
    void EndIfOver(i64 now = 0) {
        if (state != State::Watching) return;
        if (standing) {
            if (!now) return;
            const double ms = Ms(now - rootTs);
            for (int i = 0; i < members_; ++i) {
                const Member& m = member_[i];
                const bool fresh = m.phase == Phase::Arrived && !(ms - m.arrived > kSlotStands);
                if (m.standing && (fresh || m.phase == Phase::Planned || m.phase == Phase::Flying)) return;
            }
            left = standing;
        }
        Text<160> said;
        said.Set("stream over (%d made with no count cap, %d blown, %d gone, %d removed", made, blown, gone, removed);
        if (left) said.Add(", %d left standing", left);
        said.Add(")");
        End(false, "over", said.s);
    }

    // ---------- every frame ----------
    void FollowMonster(i64 now, const Vec* monsters, int count) {
        const double seconds = homeTs_ ? static_cast<double>(now - homeTs_) / static_cast<double>(gPerSecond) : 0;
        homeTs_ = now;
        const Vec next = Follow(spot, rootSpot, monsters, count, seconds);
        moved += Flat(spot, next);
        spot = next;
        farthest = std::max(farthest, Flat(spot, rootSpot));
    }

    void Tick(i64 now) {
        lastSeen_ = std::max(lastSeen_, now);
        const double ms = Ms(now - rootTs);
        if (state == State::Watching) {
            if (!watchFrom_) watchFrom_ = now;
            if (Ms(now - watchFrom_) > kWatchAtMost * 1000)
                return End(false, "stream: watching ended after 60 s", "stream: stopped watching after 60 s (no OFF)");
            EndIfOver(now);
        } else if (state == State::Due && link >= 2) {                       // both only happen when Next() was not asked
            if (Ms(now - lastBlastTs_) > kQuiet + 50 && ms > kQuietFrom + 50) Watch("L3: stream link was not evaluated");
        } else if (state == State::Due && waiting_ && ms > kRootTooOld + 50) {
            Text<100> said;
            said.Set("waited too long for the next barrel (%d blasts)", blasts);
            End(false, "L3: the waiting link was not evaluated", said.s);
        }
    }

    // One barrel that stands although blasts still come near it is thrown again, into the last blast near the spot.
    bool AskRethrow(i64 now, Rethrow& r) {
        if (!Active() || off != OffFor::None || !on || !Finite(spot)) return false;
        const double ms = Ms(now - rootTs);
        const Member* with = nullptr;            // the next one that arrives: both land together
        for (int i = 0; i < members_; ++i) {
            const Member& m = member_[i];
            if (m.OnItsWay() && Finite(m.arrives) && m.arrives >= ms + kRethrowShortest * 1000 && (!with || m.arrives < with->arrives)) with = &m;
        }
        if (state == State::Watching && !with) return false;
        double near = -std::numeric_limits<double>::infinity();
        Vec nearAt;
        for (int i = 0; i < blastCount_; ++i) {
            const Fire& f = blast_[i];
            if (!(f.ms > near) || ms - f.ms > kSpotSilence || !(Distance(f.at, spot) <= kSpotReach)) continue;
            near = f.ms;
            nearAt = f.at;
        }
        for (int i = 0; i < members_; ++i) {
            Member& m = member_[i];
            if (m.settled || m.lost || m.rethrowing || m.phase != Phase::Arrived || m.rethrows >= kMostRethrows || !m.standing ||
                !(ms - m.arrived > kRethrowAfter) || !Finite(m.landing) || ms < m.again)
                continue;
            double reach = -std::numeric_limits<double>::infinity();
            Vec at;
            for (int f = 0; f < blastCount_; ++f) if (blast_[f].ms > reach && Distance(blast_[f].at, m.landing) <= kMemberReach) {
                reach = blast_[f].ms;
                at = blast_[f].at;
            }
            if (!(ms - reach <= kSpotSilence)) continue;
            const double wanted = with && with->arrives - ms <= kRethrowLongest * 1000 ? with->arrives - ms : kRethrowUsual * 1000;
            const double seconds = std::clamp(wanted / 1000.0, kRethrowShortest, kRethrowLongest);
            Vec aim = Finite(near) ? nearAt : at;
            if (const float far = Flat(aim, spot); far > kSpotReach) {
                const float f = kSpotReach / far;
                aim = {spot.x + (aim.x - spot.x) * f, aim.y, spot.z + (aim.z - spot.z) * f};
            }
            m.rethrowing = true;
            r = {m.key, run, spot, aim, ms + seconds * 1000, ms, now + static_cast<i64>(seconds * static_cast<double>(gPerSecond))};
            return true;
        }
        return false;
    }
    void Rethrown(const Rethrow& r, const Vec& landing) {
        Member* m = Active() && r.run == run ? Find(r.key) : nullptr;
        if (!m || m->settled) return;
        m->rethrows = std::min(kMostRethrows, m->rethrows + 1);
        m->rethrowing = true;
        m->phase = Phase::Flying;
        m->landing = landing;
        ++rethrown;
    }
    void NotRethrown(const Rethrow& r, bool forNow) {
        Member* m = Active() && r.run == run ? Find(r.key) : nullptr;
        if (!m) return;
        m->rethrowing = false;
        if (forNow) m->again = r.asked + kRethrowAgain;
        else m->rethrows = kMostRethrows;
    }

private:
    // the first of these that says no is told
    enum Gate { kGateSwitch, kGateQuest, kGateTime, kGateRoot, kGateLive, kGateRoom, kGateFront, kGatePlan };
    enum Wait { kWaitFirst = 1, kWaitFloor = 2, kWaitTime = 4, kWaitStanding = 8, kWaitSharing = 16, kWaitLive = 32, kWaitRace = 64 };
    struct Waits {
        int any = 0;
        void Add(Wait w) { any |= w; }
        bool Has(Wait w) const { return any & w; }
    };
    // for the log: too many barrels stand, so the next one still waits
    static Text<110> Waiting(const Waits& waits, const Situation& x, int counted) {
        Text<110> t;
        if (waits.Has(kWaitSharing))
            t.Set("; waiting: %d barrels stand, at most %d may (%d left over from earlier chains, %d from before a loading)", x.sharing, kMostSharing,
                  x.leftOver, x.old);
        else if (waits.Has(kWaitStanding))
            t.Set("; waiting: %d barrels stand at the spot, at most %d may (%d of them placed)", counted + x.placedNear, kMostStanding, x.placedNear);
        return t;
    }
    // Everything that forbids the next barrel. The text of the first gate is told, the strongest "off" counts whatever gate it came from.
    struct Fails {
        int first = -1;
        Text<200> text, offText;
        Text<160> said;
        OffFor off = OffFor::None;
        __attribute__((format(printf, 3, 4))) void Add(Gate gate, const char* format, ...) {
            va_list args;
            va_start(args, format);
            Put(gate, OffFor::None, format, args);
            va_end(args);
        }
        __attribute__((format(printf, 4, 5))) void Off(Gate gate, OffFor how, const char* format, ...) {
            va_list args;
            va_start(args, format);
            Put(gate, how, format, args);
            va_end(args);
        }
        // other words for the player, when the last Add() is the reason
        __attribute__((format(printf, 3, 4))) void Say(Gate gate, const char* format, ...) {
            if (first != gate || !fresh) return;
            va_list args;
            va_start(args, format);
            std::vsnprintf(said.s, sizeof said.s, format, args);
            va_end(args);
        }
    private:
        bool fresh = false;                      // the last Put() made the text
        void Put(Gate gate, OffFor how, const char* format, va_list args) {
            static constexpr const char* kNames[] = {"L1", "L2", "L3", "L4", "L8", "L9", "L10", "L11"};
            char s[180];
            std::vsnprintf(s, sizeof s, format, args);
            fresh = first < 0 || gate < first;
            if (fresh) {
                first = gate;
                text.Set("%s: %s", kNames[gate], s);
                said.Clear();
            }
            if (how <= off) return;
            off = how;
            offText.Set("%s", s);
        }
    };
    struct Fire { double ms; Vec at; };
    struct Placed { i64 ts; Vec at; };

    static constexpr int kMembers = 256, kTrimOver = 160, kKeep = 96, kFires = 256, kPlaced = 16, kRefusals = 200;
    static constexpr double kFireKept = 1500;

    Blast root_;
    Member member_[kMembers];
    int members_ = 0;
    Replacement replacement_[kMostReplacements] = {};
    int replacements_ = 0;
    Bans bans_;
    Fire blast_[kFires + 1] = {};                // the blasts of the last 1.5 seconds
    int blastCount_ = 0;
    Placed placed_[kPlaced] = {};                     // blasts of barrels that hunters placed
    unsigned placedCount_ = 0;
    bool isFire_[64] = {};
    bool waiting_ = false, interrupted_ = false, lastSlot_ = false, lastByMisses_ = false;
    i64 waitFrom_ = 0, watchFrom_ = 0, homeTs_ = 0, lastBlastTs_ = 0, lastSeen_ = 0, tailFrom_ = 0;
    int tailRun_ = 0, triesLeft_ = 0, refusals_ = 0;
    double relayEnd_ = kNone, lastNear_ = kNone, firstArrival_ = kNone;

    void ResetWait() {
        waiting_ = false;
        waitFrom_ = 0;
    }
    Member* Find(const Key& k) {
        for (int i = members_ - 1; i >= 0; --i) if (member_[i].key == k) return &member_[i];
        return nullptr;
    }
    bool Twice(const Blast& b) {
        Text<80> text;
        text.Set("a blast claimed twice (own %d)", b.own);
        Off(OffFor::Start, text.s);
        return false;
    }

    // ---------- choosing the root ----------
    // A barrel left over from the chain that has just ended, set off by that chain's own last blasts, does not start a new one: with no monster
    // near, the chains would start each other for ever. When a placed barrel blew near it, it does.
    bool IsTail(const Blast& b) {
        if (!tailRun_ || b.cause != Cause::Barrel || !(Ms(b.ts - tailFrom_) <= kTail)) return false;
        for (unsigned i = 0; i < placedCount_; ++i) {
            const double ago = Ms(b.ts - placed_[i].ts);
            if (ago >= 0 && ago <= kTail && (!b.readable || !Finite(b.pos) || Distance(placed_[i].at, b.pos) <= kTailPlaced)) return false;
        }
        tailFrom_ = std::max(tailFrom_, b.ts);   // it may set off the next one of them
        return true;
    }
    bool MayBeRoot(Blast& b, const RootContext& c) {
        auto no = [&](const char* why) {
            Refused(&b, why);
            return false;
        };
        if (!CanAct()) return no("the chain is switched off");
        if (c.questProblem) return no(c.questProblem);
        if (Active()) return DuringRun(b);
        if (b.epoch != c.epoch || b.quest != c.quest) return no("it blew in another quest or area");
        if (!b.tracked) return no("it is not known");
        if (b.own && c.windDown) return no("own barrel while the quest ends");
        if (b.own && b.inTheAir) return no(b.inTheAir);
        if (b.own && IsTail(b)) return no("own barrel, set off by the chain that has just ended");
        if (b.owner != Owner::Own) return no("it belongs to somebody else");
        if (!b.own && b.forMe != 1) return no("it was not made for you");
        const bool late = c.frame != b.frame + 1;
        if ((!b.mainThread && !b.shot) || late) {
            no(late ? "its blast was read late" : "it blew in another thread");
            const bool odd = b.cause == Cause::Slinger || b.cause == Cause::Weapon;
            if (odd && !b.own && !b.shot) Off(OffFor::Quest, "late or off-thread blast of a root");
            return false;
        }
        if (b.shot) if (const char* why = AsPlaced(b, c.monsters, c.monsterCount, c.hunter)) return no(why);
        if (!b.readable) return no("values not all readable");
        if (const char* why = ValueProblem(b)) return no(why);
        if (b.health != 0 || b.state != 8) return no("it blew before the game had set it up");
        return b.floor > kMostFloor ? no("an unexpected floor") : true;
    }
    // While a chain runs, an old own barrel or a placed one near the spot is a part of its fire.
    bool DuringRun(const Blast& b) {
        const bool at = b.readable && Finite(b.pos), near = at && Finite(spot) && Distance(b.pos, spot) <= kSpotReach;
        if (b.own ? at : b.tracked && near) AddBlast(Ms(b.ts - rootTs), b.pos);
        if (near && (b.own || b.tracked)) lastBlastTs_ = std::max(lastBlastTs_, b.ts);
        if (b.own) ++leftOverBlasts;
        else if (b.tracked && near) ++placedBlasts;
        // a chain from the slinger that has found no ground yet: the placed barrel stood on the ground
        if (!b.own && b.tracked && near && !b.shot && shot && state != State::Watching && removed > 0 && NobodyFlew()) {
            root_.others = 0;
            MoveSpot(b.pos, kTriesOnly, "a placed barrel blew there");
        }
        Refused(&b, "a chain is running");
        return false;
    }
    // Several in one frame: a placed one before a shot one before one left over. Of two placed ones the one that no other barrel set off.
    int Choose(const Blast* list, int count) {
        for (int i = 0; i < count && i < 64; ++i) isFire_[i] = false;
        if (off != OffFor::None || !count) return -1;
        int placed = 0, best = -1, shotOne = -1;
        for (int i = 0; i < count; ++i) {
            if (!list[i].own && !list[i].shot) best = placed++ ? best : i;
            else if (list[i].shot && shotOne < 0) shotOne = i;
        }
        if (!placed) best = std::max(shotOne, 0);
        for (int i = 0; i < count && i < 64; ++i) isFire_[i] = i != best && (list[i].own || list[i].shot);
        if (placed < 2) return best;
        int others = 0;
        for (int i = 0; i < count; ++i) if (!list[i].own && !list[i].shot && list[i].cause != Cause::Barrel) {
            best = i;
            ++others;
        }
        if (others == 1) return best;
        Refused(nullptr, "two placed barrels blew in the same frame");
        return -1;
    }
    void Begin() {
        ++run;
        state = State::Due;
        link = 1;
        rootSpot = spot = root_.pos;
        rootTs = lastBlastTs_ = lastMemberTs = root_.ts;
        blasts = 1;
        made = blown = gone = removed = left = standing = lastBlastNumber = 0;
        replaced = rethrown = rethrownBlown = leftOverBlasts = placedBlasts = strays = inFlight = onArrival = mostLive = 0;
        moved = farthest = 0;
        shot = root_.shot;
        stopWhy.Clear();
        members_ = replacements_ = 0;
        bans_.count = 0;
        blastCount_ = 0;
        if (Finite(spot)) blast_[blastCount_++] = {0, spot};
        interrupted_ = lastSlot_ = lastByMisses_ = false;
        watchFrom_ = homeTs_ = 0;
        relayEnd_ = lastNear_ = firstArrival_ = kNone;
        triesLeft_ = !root_.others ? kTriesOnly : root_.shotEnd == HitNoMonster ? kTriesHitGround : kTriesFirst;
        ResetWait();
    }
    void MoveSpot(const Vec& to, int tries, const char* why) {
        Detail("CHAIN %d: %s, the spot moves from height %.0f to %.0f", run, why, spot.y, to.y);
        rootSpot = spot = root_.pos = to;
        bans_.count = 0;
        triesLeft_ = tries;
    }
    bool NobodyFlew() const {
        for (int i = 0; i < members_; ++i) if (!member_[i].lost && (member_[i].phase != Phase::Planned || member_[i].settled)) return false;
        return true;
    }

    // ---------- the plan of the next one ----------
    void Drop(int i) {
        for (--replacements_; i < replacements_; ++i) replacement_[i] = replacement_[i + 1];
    }
    const Replacement* NextReplacement(double ms, double frameMs) {
        while (replacements_) {
            const double raw = (replacement_[0].arrives - ms - frameMs) / 1000.0;
            if (raw >= kShortest) return raw > kLongest ? nullptr : &replacement_[0];
            Drop(0);                             // too late for its slot
        }
        return nullptr;
    }
    const Member* LastRegular() const {
        for (int i = members_ - 1; i >= 0; --i) if (!member_[i].tries) return &member_[i];
        return nullptr;
    }
    const Member* InSlot(int slot, bool relay, bool notLost) const {
        for (int i = members_ - 1; i >= 0; --i)
            if (member_[i].slot == slot && member_[i].relay == relay && !(notLost && member_[i].lost)) return &member_[i];
        return nullptr;
    }
    const Member* RelayOf(int slot) const {
        const Member* m = InSlot(slot, true, true);
        return m ? m : InSlot(slot, true, false);
    }
    // the next slot is planned after the last barrel that was not lost, so a lost one leaves no hole in the time table
    const Member* LastKept() const {
        const Member* best = nullptr;
        for (int i = members_ - 1; i >= 0; --i) {
            const Member& m = member_[i];
            if (m.lost) continue;
            if (!best || m.arrives > best->arrives) best = &m;
            if (!m.tries) break;
        }
        return best;
    }
    // A relay lands next to the relay of the slot before, or next to the other barrel of it when that relay was lost.
    double Anchor(int k) const {
        if (SlotOf(k) < 2) return kNone;
        const Member *relay = InSlot(SlotOf(k) - 1, true, false), *other = InSlot(SlotOf(k) - 1, false, false);
        if ((!relay || relay->lost) && other && !other->lost && Finite(other->end)) return other->end;
        return relay && Finite(relay->end) ? relay->end : other && Finite(other->end) ? other->end : relayEnd_;
    }

    // ---------- is the fire out? ----------
    void AddBlast(double ms, const Vec& at) {
        if (!Finite(ms) || !Finite(at)) return;
        blast_[blastCount_++] = {ms, at};
        double latest = ms;
        for (int i = 0; i < blastCount_; ++i) latest = std::max(latest, blast_[i].ms);
        int old = 0;
        while (old < blastCount_ && (blastCount_ - old > kFires || blast_[old].ms < latest - kFireKept)) ++old;
        blastCount_ -= old;
        if (old) std::memmove(blast_, blast_ + old, sizeof blast_[0] * static_cast<unsigned>(blastCount_));
    }
    double LastFire(const Vec& at, float reach) const {
        double latest = -std::numeric_limits<double>::infinity();
        if (Finite(at)) for (int i = 0; i < blastCount_; ++i) if (blast_[i].ms > latest && Distance(blast_[i].at, at) <= reach) latest = blast_[i].ms;
        return latest;
    }
    int Counted() const {
        int n = 0;
        for (int i = 0; i < members_; ++i) n += member_[i].standing && member_[i].phase != Phase::Stopped;
        return n;
    }
    void FireIsOut(i64 now, double ms, Fails& fails) const {
        struct { int slot; bool stood, broken; double arrives; } slots[kMembers];
        int n = 0;
        for (int i = 0; i < members_; ++i) {
            const Member& m = member_[i];
            if (m.lost) continue;
            int s = n - 1;
            while (s >= 0 && slots[s].slot != m.slot) --s;
            if (s < 0) {
                s = n++;
                slots[s] = {m.slot, true, true, m.arrives};
            }
            slots[s].stood &= m.Stood();
            slots[s].broken &= m.Stood() && ms - m.firstArrived > kSlotStands;
            slots[s].arrives = std::min(slots[s].arrives, m.arrives);
        }
        for (int s = 0; s < n; ++s) if (slots[s].broken) return fails.Add(kGateTime, "stream: slot %d arrived and stands unblown", slots[s].slot);
        const double silent = Ms(now - lastBlastTs_);
        for (int s = 0; s < n; ++s) if (slots[s].stood && ms >= slots[s].arrives + kSlotLate && silent > kSlotSilence)
            return fails.Add(kGateTime, "stream: slot %d stands unblown and nothing has blown for %.0f ms", slots[s].slot, silent);
        bool waits = false;
        for (int i = 0; i < members_; ++i) {
            const Member& m = member_[i];
            if (m.settled || m.lost) continue;
            waits = true;
            if (!m.Stood() || !Finite(m.landing) || !(ms - m.firstArrived > kMemberStands)) continue;
            if (!(ms - LastFire(m.landing, kMemberReach) <= kMemberSilence))
                return fails.Add(kGateTime, "stream: own %d stands unblown and no blast came near it", m.own);
        }
        if (waits && ms >= kSpotFrom && !(ms - LastFire(spot, kSpotReach) <= kSpotSilence))
            fails.Add(kGateTime, "stream: no blast near the spot any more");
    }
    bool NothingComes(double ms, double arrives, double raw, double frameMs) const {
        if (!(lastNear_ >= firstArrival_)) return false;                     // not before the first one has arrived
        const double until = lastNear_ + kNothingComes;
        for (int i = 0; i < members_; ++i) {
            const Member& m = member_[i];
            if (m.OnItsWay() && m.arrives <= until) return false;
            const bool fresh = m.phase == Phase::Arrived && !m.settled && !m.lost && !(ms - m.arrived > kSlotStands);
            if (fresh && m.arrived <= until) return false;               // it has just landed and may still be set off
        }
        return !((raw < kShortest ? ms + frameMs + kShortest * 1000 : arrives) <= until);
    }

    void Watch(const char* why) {                // no more barrels; the last ones land
        if (!Active()) return;
        state = State::Watching;
        ResetWait();
        watchFrom_ = 0;
        replacements_ = 0;
        stopWhy.Set("%s", why);
        EndIfOver();
    }
    // The list of members stays short however long the chain goes on: the oldest slots of which nothing stands any more go.
    void Trim() {
        if (members_ <= kTrimOver) return;
        const int from = members_ - kKeep;
        bool keep[kMembers] = {};
        for (int i = 0; i < members_; ++i) keep[i] = i >= from || !member_[i].settled || member_[i].standing;
        for (int i = 0; i < from; ++i) for (int j = 0; j < members_ && !keep[i]; ++j)
            keep[i] = member_[j].slot == member_[i].slot && (j >= from || !member_[j].settled || member_[j].standing);
        int n = 0;
        for (int i = 0; i < members_; ++i) if (keep[i]) {
            if (n != i) member_[n] = member_[i];
            ++n;
        }
        members_ = n;
    }
};

}  // namespace
