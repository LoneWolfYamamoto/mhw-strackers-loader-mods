// judge.h - which blasts hit the monster. Works only on what mod.cpp has read from the list of monsters.
//
// The blast of the first barrel hits when a monster within 20 m loses health within 800 ms. The blasts after it come so close together that each
// drop of health belongs to one of them only: a drop of 50 or more, 100 to 350 ms after the blast. Two barrels that blew in the same frame share
// one drop, because the game adds their damage up.
//
// In a room that somebody else opened, the monster's health arrives late and many barrels at once. A blast near a living monster without a drop
// is "not seen" there: it counts for a quarter of a miss, and a later drop of whole barrels (675 each) makes the newest of them hits again.
#pragma once
#include "rules.h"

namespace {

struct Monster {
    u64 at = 0;
    bool read = false;                           // its fields were read in this frame
    bool placeRead = false, placeGood = false, healthGood = false;
    Vec pos;
    float health = 0, most = 0;
    int type = -1;
};

constexpr int kMostMonsters = 128;               // as many as the game's list has places

// The Guiding Lands keep unused monsters stacked on one point with full health. Three or more of them there are no monsters in play.
struct Stacked {
    bool is[kMostMonsters] = {};
};

inline bool Sane(const Monster& m) {
    return m.read && m.placeGood && m.healthGood && IsLargeMonster(m.type) && m.most > 0 && m.most <= 2000000 && m.health >= 0 &&
           m.health <= m.most + 0.5f;
}

inline Stacked FindStacked(const Monster* list, int count) {
    Stacked s;
    int full[kMostMonsters], n = 0;
    for (int i = 0; i < count; ++i) if (list[i].at && Sane(list[i]) && list[i].health >= list[i].most - 0.5f) full[n++] = i;
    for (int i = 0; i < n; ++i) {
        int same = 0;
        for (int j = 0; j < n; ++j) {
            const Vec &a = list[full[i]].pos, &b = list[full[j]].pos;
            const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
            same += x * x + y * y + z * z <= 25;
        }
        s.is[full[i]] = same >= 3;
    }
    return s;
}

inline bool CanFollow(const Monster& m) { return m.read && m.placeGood && m.healthGood && m.health > 0 && IsLargeMonster(m.type); }

// A small table with places of its own. It is gone through in the same order as the C# version goes through its tables: a place that was given
// back last is used first.
template <class T, int N> struct Table {
    T item[N] = {};
    bool used[N] = {};
    int free[N] = {}, freed = 0, end = 0, count = 0;
    T* Find(u64 key) {
        for (int i = 0; i < end; ++i) if (used[i] && item[i].at == key) return &item[i];
        return nullptr;
    }
    T* Put(const T& v) {                         // null = full
        T* to = Find(v.at);
        if (!to) {
            if (!freed && end == N) return nullptr;
            const int i = freed ? free[--freed] : end++;
            used[i] = true;
            ++count;
            to = &item[i];
        }
        *to = v;
        return to;
    }
    void Remove(int i) {
        used[i] = false;
        free[freed++] = i;
        --count;
    }
    void Remove(u64 key) {
        for (int i = 0; i < end; ++i) if (used[i] && item[i].at == key) return Remove(i);
    }
    void Clear() {
        for (bool& u : used) u = false;
        freed = end = count = 0;
    }
};

class Judge {
public:
    const char* overflow = nullptr;              // more than there is room for: the chain is switched off for the quest

    void Begin(int run, bool joined) {           // joined: in a room that somebody else opened
        active_ = run;
        Run& r = runs_[run % kRuns];
        r = Run{};
        r.no = run;
        r.joined = joined;
    }

    void Open(int run, int number, i64 ts, i64 frame, const Vec& spot) {     // number 1 = the first barrel
        if (overflow) return;
        if (count_ >= kMostOpen) {
            overflow = "more than 32 blasts without a verdict";
            return;
        }
        Of(run).Set(number, Pending);
        Window& w = open_[count_++];
        w = Window{};
        w.run = run;
        w.number = number;
        w.ts = ts;
        w.frame = frame;
        w.spot = spot;
    }

    // The chain ended normally: the monsters stay watched for 2 seconds more.
    void End(int run, i64 lastBlast) {
        if (active_ == run) active_ = 0;
        Tail* to = &tails_[0];
        for (Tail& t : tails_) if (t.run == run || (to->run != run && t.until < to->until)) to = &t;
        *to = {run, lastBlast + Ticks(2000)};
    }

    void Reset() {
        for (int i = 0; i < count_; ++i) Of(open_[i].run).Set(open_[i].number, Miss);
        count_ = 0;
        watched_.Clear();
        for (Tail& t : tails_) t = Tail{};
        active_ = 0;
        overflow = nullptr;
    }

    void NewQuest() { overflow = nullptr; }

    bool AllNeeded() const {                     // a new blast: every monster has to be read
        for (int i = 0; i < count_; ++i) if (!open_[i].counted) return true;
        return false;
    }
    bool Needed(i64 now) const {
        if (active_ || count_) return true;
        for (const Tail& t : tails_) if (t.run && now <= t.until) return true;
        return false;
    }
    bool Watches(u64 monster) { return watched_.Find(monster) != nullptr; }
    void Idle(i64 now) {
        if (Needed(now)) return;
        watched_.Clear();
        for (Tail& t : tails_) t = Tail{};
    }

    // so many blasts of the chain in a row missed (the first barrel does not count)
    bool TooManyMisses(int run) { return Of(run).Longest() >= kMissStop * kMissWeight; }

    struct Counts { int hits, misses, unseen, waiting; double longest; };
    Counts Count(int run) {
        const Run& r = Of(run);
        Counts c{r.hits, r.misses, r.unseen, 0, r.Longest() / static_cast<double>(kMissWeight)};
        for (int i = 0; i < r.count; ++i) if (r.base + i + 1 > 1) {
            c.hits += r.tail[i] == Hit;
            c.misses += r.tail[i] == Miss;
            c.unseen += r.tail[i] == Unseen;
            c.waiting += r.tail[i] == Pending;
        }
        return c;
    }

    // One frame. list = null: nothing could be read in this frame (the area changes).
    void Step(const Monster* list, int count, i64 now) {
        if (overflow) return;
        if (!list) {
            for (int i = 0; i < count_; ++i) {
                Window& w = open_[i];
                if (!w.counted || (now > w.ts && now <= w.ts + Ticks(kWindow))) w.unknown = true;
                w.counted = true;
            }
            Settle(now);
            Clean(now);
            return;
        }
        bool any = false;
        keepCount_ = 0;
        const Stacked stacked = FindStacked(list, count);
        for (int i = 0; i < count_; ++i) if (!open_[i].counted) {
            Look(open_[i], list, count, stacked, now);
            any = true;
        }
        if (any) Forget(now);
        if (overflow) return;
        for (int i = 0; i < watched_.end; ++i) if (watched_.used[i]) Follow(i, list, count, now);
        Settle(now);
        Clean(now);
        Idle(now);
    }

private:
    enum Verdict : u8 { Pending, Hit, Miss, Unseen };
    static constexpr int kRuns = 8, kMostOpen = 32, kMostNear = 48, kMostWatched = 24;
    static constexpr float kNear = 2000, kBand = 3000;                       // u from the spot: counts for the blast; only watched
    static constexpr int kBandWatched = 8;
    static constexpr double kWindow = 800, kFrom = 100, kTo = 350, kUsual = 165, kFresh = 100;     // ms after the blast
    static constexpr float kDrop = 50, kBarrel = 675;
    static constexpr int kMissWeight = 4, kUnseenWeight = 1, kMostLate = 16;

    // The verdicts of one chain. A chain has no limit, so the oldest ones are only kept as sums.
    struct Run {
        static constexpr int kRoom = 320, kFull = 256, kKeep = 128;
        int no = 0;
        bool joined = false;
        int base = 0, count = 0;                 // tail[i] is blast number base + i + 1
        u8 tail[kRoom] = {};
        int hits = 0, misses = 0, unseen = 0, streak = 0, longest = 0;       // of the ones before the tail, the first barrel left out

        static int Weight(u8 v) { return v == Miss ? kMissWeight : v == Unseen ? kUnseenWeight : 0; }
        bool Set(int number, Verdict v) {        // false = no room
            if (number <= base) return true;
            if (number > base + kRoom) return false;
            while (base + count < number) tail[count++] = Pending;
            tail[number - base - 1] = v;
            if (count > kFull) Fold();
            return true;
        }
        void Fold() {
            int n = 0;
            for (; n < count - kKeep && tail[n] != Pending; ++n) {
                if (base + n + 1 == 1) continue;
                hits += tail[n] == Hit;
                misses += tail[n] == Miss;
                unseen += tail[n] == Unseen;
                streak = tail[n] == Hit ? 0 : streak + Weight(tail[n]);
                longest = std::max(longest, streak);
            }
            std::memmove(tail, tail + n, static_cast<unsigned>(count - n));
            base += n;
            count -= n;
        }
        int Longest() const {                    // of the settled ones; one that is still open ends the row, too
            int now = streak, most = longest;
            for (int i = base ? 0 : 1; i < count; ++i) {
                now = Weight(tail[i]) ? now + Weight(tail[i]) : 0;
                most = std::max(most, now);
            }
            return most;
        }
        int LateHits(int most) {                 // the newest unseen ones become hits, back to the newest miss
            int n = 0;
            for (int i = count - 1; i >= 0 && n < most && base + i + 1 > 1 && tail[i] != Miss; --i) if (tail[i] == Unseen) {
                tail[i] = Hit;
                ++n;
            }
            return n;
        }
    };
    struct Near { u64 at; int type; float most, before; };
    struct Window {
        int run = 0, number = 0;
        i64 ts = 0, frame = 0;
        Vec spot;
        bool counted = false, settled = false, unknown = false;
        int nears = 0;
        Near near[kMostNear] = {};
        bool Has(u64 monster) const {
            for (int i = 0; i < nears; ++i) if (near[i].at == monster) return true;
            return false;
        }
        const Near* Same(const Monster& m) const {
            for (int i = 0; i < nears; ++i) if (near[i].at == m.at) return near[i].type == m.type && near[i].most == m.most ? &near[i] : nullptr;
            return nullptr;
        }
    };
    struct Watched {
        u64 at = 0;
        int type = 0;
        float most = 0, health = 0;
        i64 ts = 0;
        bool inReach = false;
        int run = 0;
        bool tailOnly = false;                   // only for the 2 seconds after a chain: never the value before a new blast
    };
    struct Tail { int run = 0; i64 until = 0; };

    Run runs_[kRuns];
    Window open_[kMostOpen];
    int count_ = 0, active_ = 0;
    Table<Watched, 2 * kMostMonsters> watched_;
    Tail tails_[8];
    u64 keep_[kMostOpen * kBandWatched] = {};
    int keepCount_ = 0;

    Run& Of(int run) {
        Run& r = runs_[run % kRuns];
        if (r.no != run) {
            r = Run{};
            r.no = run;
        }
        return r;
    }
    void Give(Window& w, Verdict v) {
        w.settled = true;
        if (!Of(w.run).Set(w.number, v)) overflow = "more than 320 blasts without a verdict";
    }

    // the monsters around a new blast, and their health before it
    void Look(Window& w, const Monster* list, int count, const Stacked& stacked, i64 now) {
        w.counted = true;
        struct { int i; float far; } band[kBandWatched];
        int bands = 0;
        bool alive = false;
        for (int i = 0; i < count; ++i) {
            const Monster& m = list[i];
            if (stacked.is[i] || !m.at) continue;
            Watched* old = watched_.Find(m.at);
            if (!m.read || !m.placeRead) {
                w.unknown = true;
                continue;
            }
            if (!m.placeGood || !Sane(m)) {
                w.unknown |= old && old->inReach && (!m.placeGood || Distance(m.pos, w.spot) <= kNear);
                continue;
            }
            const float far = Distance(m.pos, w.spot);
            if (far <= kNear) {
                const bool fresh = old && !old->tailOnly && old->type == m.type && old->most == m.most && now - old->ts <= Ticks(kFresh);
                const float before = fresh ? old->health : m.health;
                alive |= m.health > 0;
                if (w.nears < kMostNear) w.near[w.nears++] = {m.at, m.type, m.most, before};
                else if (before > 0) overflow = "too many monsters near a blast";
                if (m.health > 0 && fresh) {
                    old->inReach = true;
                    old->run = w.run;
                } else if (m.health > 0) {
                    Watch({m.at, m.type, m.most, m.health, now, true, w.run, false});
                }
            } else if (far <= kBand) {           // the nearest 8 out there, in case they come nearer
                int to = bands;
                while (to > 0 && far < band[to - 1].far) --to;
                if (to == kBandWatched) continue;
                bands = std::min(bands + 1, kBandWatched);
                for (int k = bands - 1; k > to; --k) band[k] = band[k - 1];
                band[to] = {i, far};
            }
        }
        for (int k = 0; k < bands; ++k) {
            const Monster& m = list[band[k].i];
            keep_[keepCount_++] = m.at;
            Watched* old = watched_.Find(m.at);
            if (m.health > 0 && (!old || old->tailOnly)) Watch({m.at, m.type, m.most, m.health, now, false, w.run, false});
            else if (m.health > 0) old->run = w.run;
        }
        if (!alive && !w.unknown) Give(w, Miss);
    }
    void Watch(const Watched& v) {
        if (!watched_.Put(v)) overflow = "too many monsters to watch";
    }

    bool InTail(int run, i64 now) const {
        if (run == active_) return false;
        for (const Tail& t : tails_) if (t.run && t.run == run) return now <= t.until;
        return false;
    }
    // Monsters that are near no open blast any more are not watched any longer.
    void Forget(i64 now) {
        int tails = 0, counted = 0;
        for (int i = 0; i < watched_.end; ++i) tails += watched_.used[i] && watched_.item[i].tailOnly;
        for (int i = 0; i < watched_.end; ++i) {
            if (!watched_.used[i]) continue;
            Watched& w = watched_.item[i];
            bool keep = false;
            for (int k = 0; k < keepCount_ && !keep; ++k) keep = keep_[k] == w.at;
            for (int k = 0; k < count_ && !keep; ++k) keep = !open_[k].settled && open_[k].Has(w.at);
            if (keep) {
                counted += !w.tailOnly;
            } else if (InTail(w.run, now) && (w.tailOnly || tails < kMostWatched)) {
                tails += !w.tailOnly;
                w.tailOnly = true;
            } else {
                watched_.Remove(i);
            }
        }
        if (counted > kMostWatched) overflow = "more than 24 monsters near the blasts";
    }

    bool Open(const Window& w, i64 now) const { return !w.settled && w.counted && now > w.ts && now <= w.ts + Ticks(kWindow); }

    void Follow(int place, const Monster* list, int count, i64 now) {
        Watched& w = watched_.item[place];
        const Monster* m = nullptr;
        for (int i = 0; i < count && !m; ++i) if (list[i].at == w.at) m = &list[i];
        if (!m) return watched_.Remove(place);
        if (!m->read) return;
        if (!Sane(*m)) {
            for (int i = 0; i < count_; ++i) if (Open(open_[i], now) && open_[i].Has(w.at)) open_[i].unknown = true;
            return;
        }
        if (m->type != w.type || m->most != w.most) {                        // another monster at the same address
            w.type = m->type;
            w.most = m->most;
            w.health = m->health;
            w.ts = now;
            return;
        }
        const float drop = w.health - m->health;
        if (drop >= kDrop) Late(*m, drop, OneOf(*m, now));
        for (int i = 0; i < count_; ++i) {       // the first barrel's blast
            Window& o = open_[i];
            if (o.number > 1 || !Open(o, now)) continue;
            const Near* n = o.Same(*m);
            if (n && n->before - m->health >= 0.5f) Give(o, Hit);
        }
        w.health = m->health;
        w.ts = now;
        if (m->health <= 0) watched_.Remove(place);
    }

    bool InBand(const Window& w, const Monster& m, i64 now) const {
        const double after = Ms(now - w.ts);
        return w.number > 1 && !w.settled && w.counted && w.Same(m) && after >= kFrom && after <= kTo;
    }
    // gives the drop to the blast whose time fits best, and to the one that blew together with it. How many hits that made
    int OneOf(const Monster& m, i64 now) {
        Window *best = nullptr, *other = nullptr;
        double off = 0;
        for (int i = 0; i < count_; ++i) {
            Window& w = open_[i];
            if (!InBand(w, m, now)) continue;
            const double o = std::fabs(Ms(now - w.ts) - kUsual);
            if (best && !(o < off || (o == off && w.ts < best->ts))) continue;
            best = &w;
            off = o;
        }
        if (!best) return 0;
        Give(*best, Hit);
        for (int i = 0; i < count_; ++i) {
            Window& w = open_[i];
            const bool together = w.run == best->run && w.frame - best->frame <= 1 && best->frame - w.frame <= 1;
            if (together && InBand(w, m, now) && (!other || w.ts < other->ts)) other = &w;
        }
        if (!other) return 1;
        Give(*other, Hit);
        return 2;
    }
    void Late(const Monster& m, float drop, int given) {
        const int barrels = static_cast<int>(std::nearbyint(drop / kBarrel));
        if (barrels < 1 || std::fabs(drop - static_cast<float>(barrels) * kBarrel) > 1) return;
        int run = -1;
        for (int i = 0; i < count_; ++i) {
            const Window& w = open_[i];
            if (w.number > 1 && !w.settled && w.run > run && Of(w.run).joined && w.Same(m)) run = w.run;
        }
        if (run >= 0) Of(run).LateHits(std::min(barrels, kMostLate) - given);
    }

    void Settle(i64 now) {
        for (int i = 0; i < count_; ++i) {
            Window& w = open_[i];
            if (w.settled || !w.counted || now <= w.ts + Ticks(w.number > 1 ? kTo : kWindow)) continue;
            bool unseen = false;                 // a small monster could not lose the damage of a barrel: that is a miss
            for (int k = 0; k < w.nears; ++k) unseen |= w.near[k].most >= kBarrel && w.near[k].before > 0;
            Give(w, unseen && !w.unknown && w.number > 1 && Of(w.run).joined ? Unseen : Miss);
        }
    }
    void Clean(i64 now) {
        int n = 0;
        for (int i = 0; i < count_; ++i) if (!open_[i].settled) {
            if (n != i) open_[n] = open_[i];
            ++n;
        }
        count_ = n;
        for (Tail& t : tails_) {
            bool busy = !t.run || t.run == active_ || t.until >= now;
            for (int i = 0; i < count_ && !busy; ++i) busy = open_[i].run == t.run;
            if (busy) continue;
            for (int i = 0; i < watched_.end; ++i) {
                const Watched& w = watched_.item[i];
                if (watched_.used[i] && w.tailOnly && w.run == t.run) watched_.Remove(i);
            }
            t = Tail{};
        }
    }
};

}  // namespace
