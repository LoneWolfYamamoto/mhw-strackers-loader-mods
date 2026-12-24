// Guard Everything (GuardEverything), the version for Stracker's Loader.
//
// With the skill Guard Up, monster attacks that cannot be guarded at all become guardable, of every monster.
//
// Every attack of a monster has a guard type: 2 = cannot be guarded, 3 = with Guard Up, any facing, 4 = with Guard Up, facing the attack.
// In a quest, on an expedition and in the Guiding Lands the 2 of the attacks of the monsters that are there becomes 3, in memory only.
// Not 4: blasts and beams measure the facing from their own axis.
//   - Unblockable attacks that do nothing to a hunter (gestures, breaking of terrain) stay as they are: a guard would only cost stamina.
//   - Some attacks bring the health to 0 whatever the guard did ("forced end", e.g. Fatalis's nova). Their shell (a breath, a blast) gets the
//     game's own kind "always hits", which has no forced end. A hunter who does not guard still meets the shell's own kind.
//   - An "always hits" attack ends a worn mantle. When it was guarded, that one event is taken back.
//   - Hits that come very fast cost stamina and sharpness once per half second, not every time.
// Everything is put back when the quest ends or the field is left, without Guard Up, and when the mod is switched off. Right before a value
// is written, the memory must still hold the same file with the same attack.
//
// How the files are found: the game keeps all loaded files in one table inside sMhResource. A piece of it is read in every frame and
// compared with the last time; the whole table takes about half a second. Nothing of the game's loading is hooked. A file can go and come
// again at the same place in between, so the files that are done are also read once more, all of them in half a second: when a changed
// attack has the game's own value again, the file was loaded anew.
//
// With other hunters: every PC works out the hits on its own hunter, so only the own guard changes. Nothing about it is sent.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- the game's code: the same places as the SharpPluginLoader version checks. "??" = any byte ----------
struct CodePlace { u64 rva; const char* name; const char* bytes; };
constexpr CodePlace kPlayerHit{0x1217E50, "player hit",
    "48 89 54 24 10 55 56 57 48 8D AC 24 70 FE FF FF 48 81 EC 90 02 00 00 48 8B F9 48 8B F2 48 8B 49 60 E8 ?? ?? ?? ?? 84 C0 0F 85"};
constexpr CodePlace kGuardCheck{0x121B5E0, "guard check",
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 48 8B D9 49 8B F9 48 8B 49 60 49 8B E8 48 8B F2 "
    "48 8B 81 B0 76 00 00 48 85 C0 0F 84"};
constexpr CodePlace kOther[] = {
    // these three prove the mantle event: where it is posted (the call goes to the next one), how it is stored and where the mantle reads it
    {0x1218A99, "mantle event", "40 84 F6 74 13 48 8B 4F 60 BA E6 00 00 00 E8 04 7A D4 00"},
    {0x1F604B0, "event store", "8B C2 44 8B D2 48 C1 E8 05 41 83 E2 1F 4C 8D 04 85 00 00 00 00 45 8B 8C 08 38 89 00 00 41 8B C1 44 0F AB D0 "
                               "41 89 84 08 38 89 00 00 41 8B 84 08 68 89 00 00"},
    {0x1191581, "mantle reader", "8B 88 54 89 00 00 C1 E9 06 F6 C1 01 74 0B"},
    // the game looks for a loaded file: table + (id & 0x1FFF) * 0x100, up to 32 pointers there
    {0x2222969, "table of files", "49 8B CE 81 E1 FF 1F 00 00 48 C1 E1 08 48 03 CE 0F 1F 80 00 00 00 00 48 8B BC D9 70 80 00 00"},
};

// ---------- the game's data ----------
constexpr u64 kFileTable = 0x8070;                   // in sMhResource
constexpr int kFileSlots = 0x2000 * 0x20;
struct FileHead {                                    // the start of every file object
    u64 table;
    u32 other;
    char path[0x50];
    u32 uses, attributes, state;                     // uses: 0 = let go. state: bit 0 = it was read completely
};
static_assert(offsetof(FileHead, path) == addr::Resource::kPath && offsetof(FileHead, uses) == addr::Resource::kRefCount &&
              offsetof(FileHead, state) == 0x64);

constexpr u64 kFileMoves = 168, kFileAttacks = 184;                          // a collision file
struct CollisionHead { FileHead head; u8 more[kFileAttacks - sizeof(FileHead)]; u64 attacks; };
static_assert(offsetof(CollisionHead, attacks) == kFileAttacks);
constexpr u64 kListKind = 168, kListCount = 184, kListData = 200;            // its attack list
constexpr u64 kMovesData = 168, kMovesCount = 176, kMoveSize = 72, kMoveAttack = 32, kMoveName = 64;
constexpr u64 kMonsterFiles = 1704, kMonsterSlots = 208;                     // the collision files of a monster
constexpr int kMonsterSlotCount = 8;

constexpr u64 kAttackIndex = 0x08, kAttackKnockback = 0xA0, kAttackGuard = 0xD8, kAttackBytes = 0xE8;
constexpr u32 kUnblockable = 2, kGuardUpAnyFacing = 3;
// what an attack does to a hunter. An element of 1..5 gives the blight also without element damage
constexpr u64 kDamage = 0x20, kFixedDamage = 0x24, kElementKind = 0x38, kElement = 0x44, kWeakens = 0x78;
constexpr u64 kBuildUps[] = {0x50, 0x54, 0x58, 0x5C, 0x60, 0x64, 0x70, 0x74};        // all but stun and exhaust: these alone are no reason

constexpr u64 kShellFile = 0x198, kShellMove = 0x1A0, kShellKind = 0x3A8;
constexpr i32 kAlwaysHits = 0x72;
bool IsForcedEnd(i32 kind) { return kind == 0x71 || kind == 0x6B || kind == 0x6D; }

constexpr u64 kDamageOwner = 0x60, kHitAttacker = 0x08, kHitNode = 0x38, kNodeAttack = 0xA8;
constexpr u64 kUnitState = 0x0C, kUnitFlags = 0x60, kShellSettings = 0x288, kShellOwner = 0xB40;
constexpr u32 kIsShell = 0x400;
constexpr u64 kEvents[2] = {0x8954, 0x8984};         // the player's events, one bit each, in two lists
constexpr u32 kMantleEvent = 1u << 6;                // the one that ends a mantle
constexpr u64 kHealth = 0x7630, kHealthNow = 0x64, kStamina = 0x7638, kStaminaNow = 0x6C, kSharpness = 0x20F8;       // the last one: in the weapon
constexpr u64 kGuardState = 0x894C;
constexpr u32 kGuarding = 0x18, kNoGuard = 0x04;     // the game only asks its guard check with these bits
constexpr u64 kTools = 0x14F8, kToolTimers = 0xEFC;
constexpr u64 kSkills = 0x126D8, kSkillRows = 0x84, kSkillRowSize = 0x18;
constexpr int kGuardUp[] = {157, 138, 193};          // the game's guard check takes each of them as Guard Up; 157 is the one of armour and jewels
constexpr u64 kHeldBy = 0xDDA0, kHeldState = 0xDDB8, kCaughtHunter = 0x1C340;        // only for the log: hunter, hunter, monster

void State(char* to, int size, bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "KeepMantle", .value = 1, .en = "Keep the mantle", .ja = "装衣を残す",
     .helpEn = "Some attacks, such as novas, always end your mantle. It stays on when you guard them.",
     .helpJa = "大技などには、着ている装衣を必ず終わらせる攻撃があります。ガードすれば、装衣が残ります。"},
    {.section = "Settings", .key = "GuardPins", .value = 1, .en = "Guard pins and grabs", .ja = "押さえ込みとつかみもガード",
     .helpEn = "Pulls too, but a pull may still move you.", .helpJa = "引き寄せもガードできますが、体が動くことがあります。"},
};
enum { kEnabled, kState, kKeepMantle, kGuardPins };

// ---------- what the hooks read: written in the game's thread ----------
std::atomic<bool> gReady{false}, gEnabled{false}, gKeepMantle{true}, gPins{true}, gHasGuardUp{false};
std::atomic<bool> gInQuest{false};                   // also on an expedition and in the Guiding Lands
std::atomic<double> gLastTick{-100.0};
std::atomic<u64> gPlayer{0};
std::atomic<int> gAttackCount{0};
std::atomic<const char*> gOffReason{nullptr};        // why nothing is done until the game is restarted

bool Allowed() {
    return gReady.load(std::memory_order_acquire) && gEnabled.load(std::memory_order_relaxed) && gInQuest.load(std::memory_order_relaxed);
}
bool Active() { return Allowed() && Seconds() - gLastTick.load(std::memory_order_relaxed) < 1.0; }           // the state above is fresh
bool Wanted() { return Allowed() && gHasGuardUp.load(std::memory_order_relaxed); }
bool LogOn() { return gDetail.load(std::memory_order_relaxed); }

// ---------- small helpers ----------
template <class T> T Get(u64 address) {              // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}

template <class T> bool WriteChecked(u64 address, T value) {     // and it stayed
    T now;
    return Write(address, value) && Read(address, now) && now == value;
}

struct Lock {
    SRWLOCK& lock;
    explicit Lock(SRWLOCK& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~Lock() { ReleaseSRWLockExclusive(&lock); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
};

// things that are counted for the summary
enum Count { FailedAttack, FullAttacks, SharedShell, FullShells, UnreadShell, GoneShell, OtherShell, FailedShell, MantleBack, MantleNotBack,
             FailedGift, LoadedAnew, kCounts };
constexpr const char* kCountNames[] = {
    "attacks not written", "attacks over the limit", "forced ends of a shared file", "forced ends over the limit",
    "forced ends whose attack was not found", "forced ends no longer in memory", "forced ends with another kind now", "forced ends not written",
    "mantle events taken back",
    "mantle events not taken back", "stamina or sharpness not given back", "files loaded anew at the same place"};
static_assert(std::size(kCountNames) == kCounts);
std::atomic<int> gCounts[kCounts];
void Add(Count what) { gCounts[what].fetch_add(1, std::memory_order_relaxed); }

// "em\em013\00\..." : small letters, one kind of slash, without "assets\"
using PathText = char[0x50];
bool PathOf(const FileHead& head, PathText& to) {
    if (!std::memchr(head.path, 0, sizeof head.path)) return false;          // no end: not a path
    std::memset(to, 0, sizeof to);
    int n = 0;
    for (const char* p = head.path; *p; ++p) {
        to[n++] = *p == '/' ? '\\' : *p >= 'A' && *p <= 'Z' ? static_cast<char>(*p + 32) : *p;
        if (n == 7 && !std::memcmp(to, "assets\\", 7)) n = 0;
    }
    std::memset(to + n, 0, sizeof to - static_cast<std::size_t>(n));
    return true;
}

u64 HashOf(const PathText& path) {
    u64 h = 0xCBF29CE484222325ull;
    for (const char* p = path; *p; ++p) h = (h ^ static_cast<u8>(*p)) * 0x100000001B3ull;
    return h;
}

// "em013" for em\em013\..., "ems055" for em\ems055\..., as the 8 bytes of the text; 0 for everything else (shared files, for example)
u64 SpeciesOf(const PathText& path) {
    if (std::strncmp(path, "em\\em", 5) != 0) return 0;
    const int first = path[5] == 's' ? 6 : 5;
    int at = first;
    while (path[at] >= '0' && path[at] <= '9') ++at;
    u64 species = 0;
    if (at == first || path[at] != '\\' || at - 3 > 7) return 0;
    std::memcpy(&species, path + 3, static_cast<std::size_t>(at - 3));
    return species;
}

struct SpeciesName {
    char text[9] = {};
    explicit SpeciesName(u64 species) {
        if (species) std::memcpy(text, &species, 8);
        else std::memcpy(text, "?", 2);
    }
};

bool IsAt(u64 address, u64 classTable) { return address && Get<u64>(address) == Exe() + classTable; }

// The address still holds this very file and the game still uses it.
bool IsFile(u64 address, u64 classTable, u64 hash, bool alsoLetGo = false) {
    FileHead head;
    PathText path;
    return Read(address, head) && head.table == Exe() + classTable && (head.uses || alsoLetGo) && PathOf(head, path) && HashOf(path) == hash;
}

bool IsReadCompletely(u64 file) { return Get<u32>(file + offsetof(FileHead, state)) & 1; }

// ---------- attacks: which ones are changed ----------
// Knockback kinds that hold or pull the hunter. After a guard none of this begins; a monster only starts to hold a hunter when the hunter's
// own "caught" action begins. (Whether a guard stops the pull of 48 and 51 is not known.) 20 and 21 are heavy slams, not pins.
bool IsPin(u32 kind) { return kind == 1 || kind == 2 || kind == 48 || kind == 49 || kind == 51 || kind == 59 || kind == 61; }

// Kinds that make a hunter flinch, stagger, or throw, freeze or stop him, also without any damage.
bool IsReaction(u32 kind) {
    constexpr u8 kKinds[] = {0, 3, 5, 6, 10, 11, 16, 17, 18, 19, 20, 21, 37, 46, 62, 63, 73};
    return std::find(std::begin(kKinds), std::end(kKinds), kind) != std::end(kKinds);
}

struct AttackData {
    u8 bytes[kAttackBytes];
    template <class T> T At(u64 place) const {
        T v;
        std::memcpy(&v, bytes + place, sizeof v);
        return v;
    }
    u32 Knockback() const { return At<u32>(kAttackKnockback); }
    bool HurtsHunters() const {
        auto has = [this](u64 place) { return At<float>(place) > 0; };
        const i32 element = At<i32>(kElementKind);
        return has(kDamage) || has(kFixedDamage) || has(kElement) || (element >= 1 && element <= 5) || At<u32>(kWeakens) != 0 ||
               std::any_of(std::begin(kBuildUps), std::end(kBuildUps), has);
    }
};

// Why an unblockable attack stays as it is, or null = it is changed. The game takes stamina for every guarded hit, also for one without
// damage. Attacks that do nothing to a hunter can hit in every frame, so a guard against them would only empty the stamina.
const char* WhyLeft(const AttackData& a, bool pins, bool forcedEnd) {
    const u32 kind = a.Knockback();
    if (kind == 14) return "a check between monsters";
    if (kind == 15 || kind == 25 || kind == 26) return "the game does not ask the guard for this kind";
    if (IsPin(kind)) return pins ? nullptr : "a pin, grab or pull, and the setting for them is off";
    return forcedEnd || IsReaction(kind) || a.HurtsHunters() ? nullptr : "does nothing to a hunter";
}

struct AttackList { u64 data = 0; int count = 0; bool monsters = false; };
bool ReadList(u64 resource, AttackList& list) {      // false when it is not loaded; monsters = it belongs to monsters
    struct { u8 kind, a[kListCount - kListKind - 1]; u32 count; u8 b[kListData - kListCount - 4]; u64 data; } now;
    static_assert(offsetof(decltype(now), count) == kListCount - kListKind && offsetof(decltype(now), data) == kListData - kListKind);
    if (!resource || !Read(resource + kListKind, now) || !now.count) return false;
    list.data = Plausible(now.data) ? now.data : 0;
    list.monsters = (now.kind == 2 || now.kind == 4) && now.count < 4096;
    list.count = static_cast<int>(std::min(now.count, 4095u));
    return list.data != 0;
}

// One move of a collision file: the attack it uses, and its name for the log.
bool ReadMove(u64 file, int move, int& attack, char* name, int size) {
    const u64 moves = Ptr(file + kFileMoves), data = moves ? Ptr(moves + kMovesData) : 0;
    if (!data || move < 0 || move >= Get<i32>(moves + kMovesCount)) return false;
    const u64 at = data + static_cast<u64>(move) * kMoveSize;
    if (!Read(at + kMoveAttack, attack)) return false;
    if (name) {
        const u64 text = Ptr(at + kMoveName);
        const int length = text ? Get<i32>(text + 4) : 0;
        name[0] = 0;
        if (length > 0) ReadText(text + 8, name, std::min(length + 1, size));
    }
    return true;
}

// ---------- monsters that are here (game thread) ----------
struct Monster { u64 address; int type; u64 species; };
constexpr int kMaxMonsters = addr::Enemies::kListSize;
Monster gMonsters[kMaxMonsters];
int gMonsterCount;

bool SpeciesIsHere(u64 species) {
    return std::any_of(gMonsters, gMonsters + gMonsterCount, [species](const Monster& m) { return m.species == species; });
}

u64 SpeciesAt(u64 monster) {
    for (int i = 0; i < gMonsterCount; ++i) if (gMonsters[i].address == monster) return gMonsters[i].species;
    return 0;
}

// ---------- the collision files that are loaded (game thread) ----------
// What the last look at a file found: its attack list, the array of the list, one attack that is changed (0 = none), the number of attacks, and
// whether the game was still reading the file: then some attacks of the list may have been missing.
struct LastLook { u64 resource, list, sample; int count; bool reading; };
struct CollisionFile {
    u64 address, hash, species;
    double nextTry, giveUp;
    bool done, repeat;                               // repeat: it was done before
    bool again;                                      // only looked at once more because a monster came: every other file goes first
    bool retry;                                      // it was not there yet at the last look: only some of these per call
    bool empty;                                      // it had no attacks at the last look. Believed the second time
    bool gone;                                       // the game had let go of it at the last look. It stays here: it may come back at the same place
    LastLook last;
    PathText path;
};
constexpr int kMaxFiles = 2048;
CollisionFile gFiles[kMaxFiles];
int gFileCount;

CollisionFile* FileAt(u64 address) {
    for (int i = 0; i < gFileCount; ++i) if (gFiles[i].address == address) return &gFiles[i];
    return nullptr;
}
CollisionFile* FileOf(u64 hash) {
    for (int i = 0; i < gFileCount; ++i) if (gFiles[i].hash == hash) return &gFiles[i];
    return nullptr;
}
void DropFile(CollisionFile* f) { *f = gFiles[--gFileCount]; }
bool IsAsLeft(const CollisionFile& f, u64 resource);         // resource: its attack list now. False = it was loaded anew since the last look

void AddFile(u64 address, const PathText& path, u64 species, double at) {
    const u64 hash = HashOf(path);
    CollisionFile* const old = FileOf(hash);         // the game keeps one object per path
    if (old && old->address != address) DropFile(old);
    CollisionFile* f = FileAt(address);
    const bool known = f && f->hash == hash && (f->done || f->again), same = f && f->hash == hash && !f->gone;
    const bool repeat = same && known, retry = same && f->retry;
    const bool again = repeat && IsAsLeft(*f, Ptr(address + kFileAttacks));      // a file that was loaded anew waits like a new one
    const LastLook last = again ? f->last : LastLook{};
    if (known && !again) Add(LoadedAnew);
    if (same && !f->done && IsReadCompletely(address)) {       // it waits already and is completely read: seen
        f->giveUp = at + 30;                         // once more because a monster came, and that must not put it off again and again
        f->again = again;
        return;
    }
    if (!f) {
        auto older = [](const CollisionFile& a, const CollisionFile& b) { return a.gone != b.gone ? a.gone : a.giveUp < b.giveUp; };
        if (gFileCount == kMaxFiles) DropFile(std::min_element(gFiles, gFiles + kMaxFiles, older));
        f = &gFiles[gFileCount++];
    }
    *f = {address, hash, species, at + 1, at + 30, false, repeat, again, retry, false, false, last, {}};   // the game may still be reading the file
    std::memcpy(f->path, path, sizeof path);
}

void ScanAgain() {
    for (int i = 0; i < gFileCount; ++i) gFiles[i].done = gFiles[i].again = false;
}

// Which one is looked at first: the files of the big monsters (em), then those of the small ones (ems), then the repeats.
int RankOf(const CollisionFile& f) {
    const bool small = f.path[5] == 's';
    return (f.again || f.gone ? 2 : 0) + small;
}
bool GoesBefore(const CollisionFile& a, const CollisionFile& b) {
    const int x = RankOf(a), y = RankOf(b);
    return x != y ? x < y : a.nextTry < b.nextTry;
}

// For the log: from the moment when files wait until all of them are done. Files that are only looked at once more do not count.
struct FileRound { double from = -1, lastList = 0; int most = 0, waiting = 0, done = 0, empty = 0, late = 0, never = 0, gone = 0; } gRound;

void EndRound(double now) {
    const FileRound r = gRound;
    gRound = {};
    if (r.from < 0) return;
    Detail("FILES %s after %.1f s (the last one with attacks after %.1f s): done %d, without attacks %d, not there at the first look %d, "
           "given up %d, let go by the game %d, most waiting at once %d, still waiting %d", r.waiting ? "stopped" : "all done", now - r.from, r.lastList, r.done,
           r.empty, r.late, r.never, r.gone, r.most, r.waiting);
}

// ---------- the attacks that are changed now ----------
struct ChangedAttack {
    u64 attack, resource, list, file, fileAt;        // the attack, its list, the array of the list, the hash of the file's path, the file
    i32 index;                                       // place in the list
    u32 own, kind;                                   // the attack's own index number, its knockback
};
constexpr int kMaxAttacks = 8192, kPlaces = 0x8000;
SRWLOCK gAttackLock = SRWLOCK_INIT;                  // the game thread writes the next two, the hooks look something up
ChangedAttack gAttacks[kMaxAttacks];
std::uint16_t gPlaceOf[kPlaces];                     // by the address of the attack: number in gAttacks + 1, 0 = free
int gAttacksChanged;                                 // game thread, for the summary

int PlaceOf(u64 attack) {                            // where it is, or the free place for it
    int at = static_cast<int>((attack >> 4) * 0x9E3779B97F4A7C15ull >> 49);
    while (gPlaceOf[at] && gAttacks[gPlaceOf[at] - 1].attack != attack) at = (at + 1) % kPlaces;
    return at;
}

ChangedAttack* AttackAt(u64 attack) {                // under the lock, or in the game thread
    const int n = attack ? gPlaceOf[PlaceOf(attack)] : 0;
    return n ? &gAttacks[n - 1] : nullptr;
}

bool Remember(const ChangedAttack& a) {
    Lock lock(gAttackLock);
    std::uint16_t& place = gPlaceOf[PlaceOf(a.attack)];
    const int n = gAttackCount.load(std::memory_order_relaxed);
    if (!place) {
        if (n == kMaxAttacks) return false;
        place = static_cast<std::uint16_t>(n + 1);
        gAttackCount.store(n + 1, std::memory_order_relaxed);
    }
    gAttacks[place - 1] = a;
    return true;
}

// The memory still holds the attack that was changed, with the value that was written.
bool StillOurs(const ChangedAttack& a) {
    AttackList list;
    AttackData now;
    return ReadList(a.resource, list) && list.monsters && list.data == a.list && a.index < list.count &&
           Get<u64>(list.data + static_cast<u64>(a.index) * 8) == a.attack && Read(a.attack, now) && now.At<u32>(kAttackIndex) == a.own &&
           now.At<u32>(kAttackGuard) == kGuardUpAnyFacing;
}

// Every load of a file makes a new list, with the values from the disk. Often all of it is at the same addresses as before, and nothing in the
// file counts the loads. Then a changed attack tells it: it has the game's own value again.
bool IsAsLeft(const CollisionFile& f, u64 resource) {
    if (resource != f.last.resource || (f.last.reading && IsReadCompletely(f.address))) return false;
    if (f.last.sample) {
        const ChangedAttack* const a = AttackAt(f.last.sample);
        return a && a->resource == resource && StillOurs(*a);
    }
    AttackList list;
    return !f.last.count || (ReadList(resource, list) && list.data == f.last.list && list.count == f.last.count);
}

void PutAttacksBack(int& back, int& gone) {
    static bool keep[kMaxAttacks];
    const int count = gAttackCount.load(std::memory_order_relaxed);
    bool same = false;                               // no other file is at the place of its file. The attacks of one file mostly follow each other
    for (int i = 0; i < count; ++i) {
        const ChangedAttack& a = gAttacks[i];
        keep[i] = false;
        if (!i || a.fileAt != gAttacks[i - 1].fileAt || a.file != gAttacks[i - 1].file)
            same = IsFile(a.fileAt, addr::krObjCollisionTable, a.file, true);
        if (!same || !StillOurs(a)) ++gone;
        else if (WriteChecked(a.attack + kAttackGuard, kUnblockable)) ++back;
        else keep[i] = true;                         // still changed: tried again a second later
    }
    Lock lock(gAttackLock);
    int n = 0;
    for (int i = 0; i < count; ++i) if (keep[i]) gAttacks[n++] = gAttacks[i];
    std::memset(gPlaceOf, 0, sizeof gPlaceOf);
    for (int i = 0; i < n; ++i) gPlaceOf[PlaceOf(gAttacks[i].attack)] = static_cast<std::uint16_t>(i + 1);
    gAttackCount.store(n, std::memory_order_relaxed);
}

// the attacks of shells with a forced end: they are changed in any case
struct FileAttack { u64 hash; i32 index; };
constexpr int kMaxForcedEnds = 1024;
FileAttack gForcedEnds[kMaxForcedEnds];
int gForcedEndCount;

bool HasForcedEnd(u64 hash, int index) {
    return std::any_of(gForcedEnds, gForcedEnds + gForcedEndCount, [=](const FileAttack& a) { return a.hash == hash && a.index == index; });
}

// a list of attacks for one line of the log
struct AttackLine {
    char text[700] = {};
    int length = 0, more = 0;
    void Put(int index, const AttackData& a, const char* why) {
        if (length > static_cast<int>(sizeof text) - 120) {
            ++more;
            return;
        }
        length += std::snprintf(text + length, sizeof text - static_cast<std::size_t>(length), "%s%d (knockback %u, damage %.3g%s%s)",
                                length ? ", " : "", index, a.Knockback(), a.At<float>(kDamage), why ? ": " : "", why ? why : "");
    }
};

enum class Look { NotThere, Empty, Listed };         // the attack list is not there yet; it is there and has no attacks; it was gone through

// The file is read completely and its list says 0 attacks. The state is read first: a list that is filled later does not count as empty.
bool HasNoAttacks(bool reading, u64 resource) {
    u32 count;
    return !reading && resource && Read(resource + kListCount, count) && !count;
}

Look ChangeAttacks(CollisionFile& f) {
    static u64 attacks[4096];
    const u64 resource = Ptr(f.address + kFileAttacks);
    AttackList list;
    const bool reading = !IsReadCompletely(f.address);           // looked at before the list
    f.last = {resource, 0, 0, 0, false};
    if (HasNoAttacks(reading, resource)) return Look::Empty;
    if (!ReadList(resource, list)) return Look::NotThere;
    f.last = {resource, list.data, 0, list.count, reading};
    if (!list.monsters) return Look::Listed;
    if (!Read(list.data, attacks, static_cast<std::size_t>(list.count) * 8)) return Look::NotThere;
    AttackLine changedLine, leftLine;
    int changed = 0, left = 0;
    for (int i = 0; i < list.count; ++i) {
        AttackData a;
        if (!attacks[i] || !Read(attacks[i], a)) continue;
        const u32 guard = a.At<u32>(kAttackGuard);
        if (guard == kGuardUpAnyFacing) {            // maybe it is changed already
            ChangedAttack* const known = AttackAt(attacks[i]);
            if (known && known->file != f.hash) known->resource = 0;         // another file is here now, with this value from the disk: not ours
            else if (known && known->resource == resource && known->list == list.data && known->index == i) f.last.sample = attacks[i];
        }
        if (guard != kUnblockable) continue;
        if (const char* why = WhyLeft(a, gPins.load(std::memory_order_relaxed), HasForcedEnd(f.hash, i))) {
            ++left;
            leftLine.Put(i, a, why);
            continue;
        }
        if (gAttackCount.load(std::memory_order_relaxed) == kMaxAttacks && !AttackAt(attacks[i])) {
            Add(FullAttacks);
            continue;
        }
        // still used, and still the same attack at the same place
        if (!Get<u32>(f.address + addr::Resource::kRefCount) || Get<u64>(list.data + static_cast<u64>(i) * 8) != attacks[i]) break;
        if (!WriteChecked(attacks[i] + kAttackGuard, kGuardUpAnyFacing)) {
            Add(FailedAttack);
            continue;
        }
        Remember({attacks[i], resource, list.data, f.hash, f.address, i, a.At<u32>(kAttackIndex), a.Knockback()});
        f.last.sample = attacks[i];
        ++changed;
        changedLine.Put(i, a, nullptr);
    }
    gAttacksChanged += changed;
    if (changed || (left && !f.repeat)) {
        Detail("FILE %s: %d attacks, guard type 2 -> 3: %d, unblockable ones left as they are: %d", f.path, list.count, changed, left);
        if (changed) Detail("  changed: %s%s", changedLine.text, changedLine.more ? " ..." : "");
        if (left && !f.repeat) Detail("  left: %s%s", leftLine.text, leftLine.more ? " ..." : "");
    }
    return Look::Listed;
}

// ---------- shells with a forced end ----------
struct Shell {
    u64 address, hash, species;
    u64 file, fileHash;                              // its collision file
    u64 resource, list, attack;
    i32 move, index, own;                            // own = its own kind
    PathText path;
};
struct ShellLoad { u64 address, hash, species; double nextTry, giveUp; };
struct OwnKind { u64 address; i32 kind; int lent; };           // lent: hits without a guard that run now and need the shell's own kind
constexpr int kMaxShells = 256, kMaxShellsOfSpecies = 32, kMaxLoads = 8192;
Shell gShells[kMaxShells];                           // game thread
int gShellCount, gShellsChanged;
ShellLoad gLoads[kMaxLoads];                         // game thread: a ring
u32 gLoadFirst, gLoadEnd;
SRWLOCK gKindLock = SRWLOCK_INIT;                    // for the next ones; held while a kind is looked at and written, never during a hit
OwnKind gOwnKinds[kMaxShells];                       // the shells that hold the changed kind now, with their own kind
int gOwnKindCount;

OwnKind* FindOwnKind(u64 shell) {                    // under gKindLock
    for (int i = 0; i < gOwnKindCount; ++i) if (gOwnKinds[i].address == shell) return &gOwnKinds[i];
    return nullptr;
}
void ForgetOwnKind(u64 shell) {                      // under gKindLock
    for (int i = 0; i < gOwnKindCount; ++i) if (gOwnKinds[i].address == shell) gOwnKinds[i--] = gOwnKinds[--gOwnKindCount];
}
i32 ChangedFrom(u64 shell) {                         // its own kind, 0 = it is not changed
    Lock lock(gKindLock);
    const OwnKind* const k = FindOwnKind(shell);
    return k ? k->kind : 0;
}
int ShellsChangedNow() {
    Lock lock(gKindLock);
    return gOwnKindCount;
}

Shell* ShellAt(u64 address) {
    for (int i = 0; i < gShellCount; ++i) if (gShells[i].address == address) return &gShells[i];
    return nullptr;
}

void ForgetShell(u64 address) {
    for (int i = 0; i < gShellCount; ++i) if (gShells[i].address == address) gShells[i--] = gShells[--gShellCount];
    Lock lock(gKindLock);
    ForgetOwnKind(address);
}

// Changed here, and nobody else wrote another kind. (Its own kind is there while a hit without a guard is handled.) Under gKindLock.
bool HoldsOurKind(const Shell& s) {
    i32 kind;
    return FindOwnKind(s.address) && IsFile(s.address, addr::krShellParamTable, s.hash) && Read(s.address + kShellKind, kind) &&
           (kind == kAlwaysHits || kind == s.own);
}

bool PutShellBack(const Shell& s) {
    Lock lock(gKindLock);
    if (!HoldsOurKind(s) || !WriteChecked(s.address + kShellKind, s.own)) return false;
    ForgetOwnKind(s.address);
    return true;
}

void PutShellsBack(int& back, int& gone) {
    OwnKind all[kMaxShells];
    int count;
    {
        Lock lock(gKindLock);
        count = gOwnKindCount;
        std::copy(gOwnKinds, gOwnKinds + count, all);
    }
    for (int i = 0; i < count; ++i) {
        const Shell* const s = ShellAt(all[i].address);
        bool ours = false;
        if (s) {
            if (PutShellBack(*s)) {
                ++back;
                continue;
            }
            Lock lock(gKindLock);
            ours = HoldsOurKind(*s);                 // it could not be written: tried again a second later
        }
        if (ours) continue;
        ++gone;
        ForgetShell(all[i].address);
    }
}

// The attack a shell uses, through its collision file.
bool ReadShellAttack(Shell& s, char* name, int size) {
    AttackList list;
    u32 own;
    if (!IsFile(s.file, addr::krObjCollisionTable, s.fileHash) || !ReadMove(s.file, s.move, s.index, name, size)) return false;
    s.resource = Ptr(s.file + kFileAttacks);
    if (!ReadList(s.resource, list) || !list.monsters || s.index < 0 || s.index >= list.count) return false;
    s.list = list.data;
    s.attack = Ptr(list.data + static_cast<u64>(s.index) * 8);
    return s.attack && Read(s.attack + kAttackIndex, own) && own == static_cast<u32>(s.index);
}

// The address still holds this very shell with the same files behind it. kind = its kind now.
bool ShellIsSame(const Shell& s, i32& kind) {
    Shell now = s;
    return IsFile(s.address, addr::krShellParamTable, s.hash) && Ptr(s.address + kShellFile) == s.file &&
           Get<i32>(s.address + kShellMove) == s.move && ReadShellAttack(now, nullptr, 0) && now.index == s.index && now.resource == s.resource &&
           now.list == s.list && now.attack == s.attack && Read(s.address + kShellKind, kind);
}

// False when the shell's files are not there yet. Nothing is written into the shell here, except when it takes the place of an older one.
bool LookAtShell(const ShellLoad& load, double now) {
    i32 kind;
    FileHead head;
    if (!IsFile(load.address, addr::krShellParamTable, load.hash) || !Read(load.address, head) || !Read(load.address + kShellKind, kind)) return true;
    if (!(head.state & 1) && now <= load.giveUp) return false;
    if (const Shell* known = ShellAt(load.address)) {
        if (known->hash == load.hash && kind == kAlwaysHits && ChangedFrom(load.address)) return true;       // changed here, still in place
        ForgetShell(load.address);                   // loaded again, or another shell at this address
    }
    if (!IsForcedEnd(kind)) return true;

    Shell s{load.address, load.hash, load.species, Ptr(load.address + kShellFile), 0, 0, 0, 0, 0, -1, kind, {}};
    PathText path;
    char name[64];
    FileHead file;
    if (!s.file || !Read(s.file, file) || !PathOf(file, path)) return false;
    if (SpeciesOf(path) != load.species) {
        Add(SharedShell);
        return true;
    }
    s.fileHash = HashOf(path);
    if (!PathOf(head, s.path) || !Read(s.address + kShellMove, s.move) || !ReadShellAttack(s, name, sizeof name)) return false;

    for (int i = 0; i < gShellCount; ++i)            // the game keeps one object per path
        if (gShells[i].hash == s.hash) {
            PutShellBack(gShells[i]);
            ForgetShell(gShells[i--].address);
        }
    const auto same = std::count_if(gShells, gShells + gShellCount, [&](const Shell& x) { return x.species == s.species; });
    if (gShellCount == kMaxShells || same >= kMaxShellsOfSpecies) {
        Add(FullShells);
        return true;
    }
    gShells[gShellCount++] = s;
    if (gForcedEndCount < kMaxForcedEnds && !HasForcedEnd(s.fileHash, s.index)) {
        gForcedEnds[gForcedEndCount++] = {s.fileHash, s.index};
        if (CollisionFile* f = FileOf(s.fileHash)) f->done = f->again = false;          // this attack is then changed in any case
        Detail("FORCED END found: %s kind 0x%X, attack %d %s of %s, damage %.3g, fixed %.3g", s.path, static_cast<u32>(kind), s.index, name, path,
               Get<float>(s.attack + kDamage), Get<float>(s.attack + kFixedDamage));
    }
    return true;
}

void LookAtShells(double now) {                      // the shells that were found a second ago, some per frame
    for (int i = 0; i < 32 && gLoadFirst != gLoadEnd && gLoads[gLoadFirst % kMaxLoads].nextTry <= now; ++i) {
        ShellLoad load = gLoads[gLoadFirst++ % kMaxLoads];
        if (LookAtShell(load, now)) continue;
        if (now > load.giveUp) {
            Add(UnreadShell);
            continue;
        }
        load.nextTry = now + 1;
        gLoads[gLoadEnd++ % kMaxLoads] = load;
    }
}

void AddLoad(u64 address, u64 hash, u64 species, double now) {
    if (gLoadEnd - gLoadFirst < kMaxLoads - 1) gLoads[gLoadEnd++ % kMaxLoads] = {address, hash, species, now + 1, now + 30};
}

void ChangeShells(double now) {                      // once per second while the changes apply
    for (int i = 0; i < gShellCount; ++i) {
        const Shell s = gShells[i];
        const bool ours = ChangedFrom(s.address) != 0;
        i32 kind = 0;
        if (!ShellIsSame(s, kind)) {
            PutShellBack(s);
            ForgetShell(s.address);
            --i;
            Add(GoneShell);
            AddLoad(s.address, s.hash, s.species, now);          // maybe it or its collision file was only loaded anew: looked at once more
            continue;
        }
        if (ours && kind == kAlwaysHits) continue;
        Lock lock(gKindLock);
        const OwnKind* const k = FindOwnKind(s.address);
        if (k && (k->lent || Get<i32>(s.address + kShellKind) == kAlwaysHits)) continue;     // a hit without a guard runs, or it just ended
        ForgetOwnKind(s.address);
        if (kind != s.own) {
            gShells[i--] = gShells[--gShellCount];
            Add(OtherShell);
            continue;
        }
        if (!SpeciesIsHere(s.species)) continue;
        if (!WriteChecked(s.address + kShellKind, kAlwaysHits)) {
            Add(FailedShell);
            continue;
        }
        gOwnKinds[gOwnKindCount++] = {s.address, s.own, 0};
        ++gShellsChanged;
        Detail("CHANGED %s: kind 0x%X (forced end) -> 0x72 (always hits), attack %d", s.path, static_cast<u32>(kind), s.index);
    }
}

// ---------- finding the files: the game's table, a piece per frame (game thread) ----------
constexpr int kPiece = 0x2000, kMostNew = 400;       // slots per frame, files looked into per frame
u64 gSeen[kFileSlots];                               // the table as it was the last time
u64 gManager;
int gSlot, gFilesSeen, gRounds;
bool gLookAgain;                                     // go through all files once more after this round
double gLongestStep;

int LookAtNewFile(u64 address, double now) {         // returns how much of kMostNew it counts
    FileHead head;
    PathText path;
    if (!Read(address, head)) return 1;
    const bool shell = head.table == Exe() + addr::krShellParamTable;
    if ((!shell && head.table != Exe() + addr::krObjCollisionTable) || !PathOf(head, path)) return 1;
    const u64 species = SpeciesOf(path);
    if (!species) return 1;
    if (!shell) AddFile(address, path, species, now);
    else AddLoad(address, HashOf(path), species, now);
    return 8;
}

void StepFiles(double now) {
    static u64 piece[kPiece];
    const u64 manager = Singleton(addr::kSMhResourcePtr);
    const int count = std::min(kPiece, kFileSlots - gSlot);
    if (!manager) return;
    if (manager != gManager) {
        gManager = manager;
        std::memset(gSeen, 0, sizeof gSeen);
        gSlot = gFilesSeen = 0;
        return;
    }
    if (!Read(manager + kFileTable + static_cast<u64>(gSlot) * 8, piece, static_cast<std::size_t>(count) * 8)) return;
    int looked = 0;
    for (int i = 0; i < count; ++i) {
        u64& seen = gSeen[gSlot];
        if (piece[i] != seen && Plausible(piece[i])) {
            if (looked >= kMostNew) return;          // the rest in the next frame
            looked += LookAtNewFile(piece[i], now);
        }
        seen = piece[i];
        gFilesSeen += seen != 0;
        ++gSlot;
    }
    if (gSlot < kFileSlots) return;
    if (gRounds++ == 0) Detail("first look at the game's files: %d are loaded, %d collision files of monsters", gFilesSeen, gFileCount);
    gSlot = gFilesSeen = 0;
    if (gLookAgain) std::memset(gSeen, 0, sizeof gSeen);
    gLookAgain = false;
}

// The files that are known, some per frame: were they let go or loaded anew since? Here they are only read. A file that was loaded anew waits
// like a new one, and everything is checked again right before it is changed.
constexpr int kCheckFrames = 30, kMostAnew = 16;      // all of them in this many frames; this many that were loaded anew per frame
void CheckFiles(double now) {
    static int next;
    for (int n = gFileCount / kCheckFrames + 1, anew = 0; n > 0 && anew < kMostAnew && gFileCount; --n) {
        if (next >= gFileCount) next = 0;
        CollisionFile& f = gFiles[next++];
        const bool waits = !f.done && !f.again && !f.gone;       // for its first look: only another file at its place matters
        CollisionHead file;
        PathText path;
        const FileHead& head = file.head;
        const bool here = Read(f.address, file) && head.table == Exe() + addr::krObjCollisionTable && head.uses && PathOf(head, path);
        const u64 species = here ? SpeciesOf(path) : 0;
        if (!species) f.gone |= !waits;
        else if (f.gone || HashOf(path) != f.hash || (!waits && !IsAsLeft(f, Plausible(file.attacks) ? file.attacks : 0))) {
            AddFile(f.address, path, species, now);
            ++anew;
        }
    }
}

void LookForMonsters() {
    u64 now[kMaxMonsters];
    Monster next[kMaxMonsters];
    const int count = Monsters(now, kMaxMonsters);
    for (int i = 0; i < count; ++i) {
        next[i] = {now[i], MonsterType(now[i]), 0};
        for (int k = 0; k < gMonsterCount; ++k)
            if (gMonsters[k].address == next[i].address && gMonsters[k].type == next[i].type) next[i].species = gMonsters[k].species;
    }
    std::copy(next, next + count, gMonsters);
    gMonsterCount = count;
}

// Which species are here, from the collision files that a monster uses.
void LookAtMonsters(double now) {
    for (int i = 0; i < gMonsterCount; ++i) {
        Monster& m = gMonsters[i];
        const u64 set = m.species ? 0 : Ptr(m.address + kMonsterFiles);
        for (int k = 0; set && k < kMonsterSlotCount; ++k) {
            const u64 address = Ptr(set + kMonsterSlots + static_cast<u64>(k) * 8);
            FileHead head;
            PathText path;
            if (!address || !Read(address, head) || head.table != Exe() + addr::krObjCollisionTable || !head.uses || !PathOf(head, path)) continue;
            const u64 species = SpeciesOf(path);
            if (!species) continue;
            if (!m.species) {
                m.species = species;
                gLookAgain = true;                   // a file may have been loaded again at the same address
                Detail("MONSTER %s (type %d) is here", SpeciesName(species).text, m.type);
            }
            if (!FileAt(address)) AddFile(address, path, species, now - 1);
        }
    }
}

// ---------- when the changes apply (game thread) ----------
bool gScanAgain;
int gPutBack;                                        // for the summary

bool AnythingChanged() { return gAttackCount.load(std::memory_order_relaxed) || ShellsChangedNow(); }

void PutBack(const char* why) {
    const int attacks = gAttackCount.load(std::memory_order_relaxed), shells = ShellsChangedNow();
    if (attacks || shells) {
        int attacksBack = 0, attacksGone = 0, shellsBack = 0, shellsGone = 0;
        PutShellsBack(shellsBack, shellsGone);
        PutAttacksBack(attacksBack, attacksGone);
        gPutBack += shellsBack + attacksBack;
        Detail("PUT BACK (%s): attacks %d of %d (%d let go or changed by the game), forced ends %d of %d (%d let go or changed by the game), "
               "still to do: %d", why, attacksBack, attacks, attacksGone, shellsBack, shells, shellsGone,
               gAttackCount.load(std::memory_order_relaxed) + ShellsChangedNow());
    }
    EndRound(Seconds());
    ScanAgain();
}

constexpr int kMostLooks = 8;                        // files without a list per call: they cost next to nothing
constexpr int kMostRetries = 4;                      // of them files that were not there yet, so that many of these never keep the others waiting

void ChangeNextFile(double now) {                    // one file with a list per call, so the work is spread over the frames
    if (gScanAgain) {
        gScanAgain = false;
        PutBack("the settings changed");
    }
    u64 here[kMaxMonsters];                          // every species once
    int species = 0;
    for (int i = 0; i < gMonsterCount; ++i)
        if (gMonsters[i].species && std::find(here, here + species, gMonsters[i].species) == here + species) here[species++] = gMonsters[i].species;

    for (int looks = 0, retries = 0; looks < kMostLooks; ++looks) {
        CollisionFile* next = nullptr;
        int waiting = 0;
        for (int i = 0; i < gFileCount; ++i) {
            CollisionFile& f = gFiles[i];
            if (f.done || std::find(here, here + species, f.species) == here + species) continue;
            waiting += !f.again && !f.gone;
            if (now >= f.nextTry && (!f.retry || retries < kMostRetries) && (!next || GoesBefore(f, *next))) next = &f;
        }
        gRound.waiting = waiting;
        gRound.most = std::max(gRound.most, waiting);
        if (waiting && gRound.from < 0) gRound.from = now;
        if (!waiting) EndRound(now);
        if (!next) return;
        retries += next->retry;
        const bool counts = !next->again && !next->gone;
        next->gone = !IsFile(next->address, addr::krObjCollisionTable, next->hash);
        if (next->gone) {
            next->done = true;
            next->retry = next->empty = false;
            gRound.waiting -= counts;
            gRound.gone += counts;
            continue;
        }
        const Look look = ChangeAttacks(*next);
        const bool sure = look == Look::Listed || (look == Look::Empty && next->empty);
        next->empty = look == Look::Empty;
        if (!sure && now <= next->giveUp) {
            gRound.late += counts && !next->retry && look == Look::NotThere;
            next->retry = true;
            next->nextTry = now + 1;
            continue;
        }
        next->done = true;
        next->retry = next->empty = false;
        if (counts) {
            --gRound.waiting;
            ++gRound.done;
            gRound.empty += look == Look::Empty;
            gRound.never += look == Look::NotThere;
            if (look == Look::Listed) gRound.lastList = now - gRound.from;
        }
        if (look == Look::Listed) return;
    }
}

// ---------- a hit on the hunter (any thread of the game) ----------
// Two of the game's functions are watched: the one that handles a hit on the hunter, and the guard check that it calls. Both always run as in
// the game. Only the mantle event, the stamina and the sharpness are changed afterwards, and only what this very hit did to them.
using PlayerHitFn = u64 (*)(u64 damage, u64 hit);
using GuardCheckFn = u64 (*)(u64 damage, u64 hit, u64 context, u64 table);
PlayerHitFn gPlayerHit;
GuardCheckFn gGuardCheck;
constexpr i32 kNotAsked = INT32_MIN;

struct HitFacts {
    u64 player, attack, monster;                     // attack: in the monster's list
    u64 shell;                                       // the "always hits" shell of this hit, or 0
    i32 ownKind;                                     // the hunter is not guarding: the shell's own kind, for the time of this hit. 0 = nothing to do
    bool changed;                                    // the attack is one that was changed
    const char* left;                                // only for the log: an unblockable attack that was not changed, and why
    i32 index;
    u32 kind;
    u32 events[2];
    u64 staminaAt, weapon;
    i32 sharpness;
    float health, stamina, mantle;
};

// for the log, written there by the next tick
struct HitNote { HitFacts hit; double at; i32 guard; float healthAfter, staminaAfter, given; i32 sharpnessAfter, givenSharpness; };
struct MantleCheck { double at; u64 player; float before; };                // at: 0 = none. One at a time is enough
constexpr int kMaxNotes = 256;
SRWLOCK gNotesLock = SRWLOCK_INIT;                   // for the next ones
HitNote gNotes[kMaxNotes];
MantleCheck gMantleCheck;
int gNoteCount;
std::atomic<int> gGuarded{0}, gNotGuarded{0};

thread_local int tDepth;                             // the hit this thread is handling: only its own guard check counts
thread_local bool tAsk;
thread_local u64 tDamage, tHit;
thread_local i32 tGuard;

bool WasGuarded(i32 guard) { return guard >= 0 && guard <= 2; }
bool InUse(u64 unit) { return unit && (Get<u8>(unit + kUnitState) & 0x0E); }
float Health(u64 player) { return Get<float>(Get<u64>(player + kHealth) + kHealthNow); }

bool IsGuarding(u64 player) {
    const u32 state = Get<u32>(player + kGuardState);
    return (state & kGuarding) && !(state & kNoGuard);
}

i32 SharpnessOf(u64 weapon) {                        // -1 when there is no weapon in use
    i32 v;
    return InUse(weapon) && Read(weapon + kSharpness, v) && v >= 0 && v < 10000 ? v : -1;
}

float MantleTime(u64 player) {                       // the longest time left of a worn tool; the timers of tools that are not worn are 0
    float timers[20], most = 0;
    if (Read(Get<u64>(player + kTools) + kToolTimers, timers)) for (float t : timers) if (std::isfinite(t) && t > most) most = t;
    return most;
}

bool IsAlwaysHits(u64 shell) { return shell && Get<i32>(shell + kShellKind) == kAlwaysHits && IsAt(shell, addr::krShellParamTable); }

// True when the hit is by a changed attack or an "always hits" shell; with the log on also by any other unblockable attack.
bool ReadHit(u64 hit, u64 player, HitFacts& h) {
    // The attack in the monster's list, through the volume that hit. The hit's own attack is only a copy made for this one hit.
    const u64 node = Get<u64>(hit + kHitNode), attacker = Get<u64>(hit + kHitAttacker);
    h.attack = node ? Get<u64>(node + kNodeAttack) : 0;
    h.monster = attacker;
    AcquireSRWLockShared(&gAttackLock);
    if (const ChangedAttack* a = AttackAt(h.attack)) {
        h.changed = true;
        h.index = a->index;
        h.kind = a->kind;
    }
    ReleaseSRWLockShared(&gAttackLock);
    if (InUse(attacker) && (Get<u32>(attacker + kUnitFlags) & kIsShell)) {
        const u64 shell = Get<u64>(attacker + kShellSettings);
        h.monster = Get<u64>(attacker + kShellOwner);
        if (IsAlwaysHits(shell) && Read(player + kEvents[0], h.events[0]) && Read(player + kEvents[1], h.events[1])) h.shell = shell;
        if (h.shell && !IsGuarding(player)) h.ownKind = ChangedFrom(shell);
    }
    const bool log = LogOn();
    AttackData a;
    if (log && !h.changed && h.attack && Read(h.attack, a) && a.At<u32>(kAttackGuard) == kUnblockable) {
        h.left = WhyLeft(a, gPins.load(std::memory_order_relaxed), false);
        if (!h.left) h.left = "not in a file of a monster that is here, or not changed yet";
        h.index = a.At<i32>(kAttackIndex);
        h.kind = a.Knockback();
    }
    if (!h.changed && !h.shell && !h.left) return false;
    h.player = player;
    h.staminaAt = Get<u64>(player + kStamina);
    h.stamina = Get<float>(h.staminaAt + kStaminaNow);
    h.weapon = Get<u64>(player + addr::Hunter::kWeapon);
    h.sharpness = SharpnessOf(h.weapon);
    if (log) {
        h.health = Health(player);
        h.mantle = MantleTime(player);
    }
    return true;
}

// The game takes stamina and sharpness for every guarded hit. Attacks that nobody was meant to guard were never tuned for that: some hit in
// every frame and would empty the stamina in a second, which breaks the guard. So the hits of changed attacks within half a second cost
// together only as much as the most expensive one of them.
constexpr double kCostTime = 0.5;
struct Paid { double from = -100; float cost = 0; };
SRWLOCK gPaidLock = SRWLOCK_INIT;
Paid gPaidStamina, gPaidSharpness;

float TooMuch(Paid& paid, double now, float cost) {  // what this hit costs less
    Lock lock(gPaidLock);
    if (now - paid.from >= kCostTime || now < paid.from) {
        paid = {now, cost};
        return 0;
    }
    const float back = std::min(cost, paid.cost);
    paid.cost = std::max(paid.cost, cost);
    return back;
}

float GiveStaminaBack(const HitFacts& h) {
    float after;
    if (!Read(h.staminaAt + kStaminaNow, after) || Get<u64>(h.player + kStamina) != h.staminaAt) return 0;
    const float cost = h.stamina - after;
    if (!(cost > 0) || !std::isfinite(cost)) return 0;
    const float back = TooMuch(gPaidStamina, Seconds(), cost);
    if (!(back > 0)) return 0;
    if (WriteChecked(h.staminaAt + kStaminaNow, after + back)) return back;
    Add(FailedGift);
    return 0;
}

i32 GiveSharpnessBack(const HitFacts& h) {
    if (h.sharpness <= 0 || Get<u64>(h.player + addr::Hunter::kWeapon) != h.weapon) return 0;
    const i32 after = SharpnessOf(h.weapon), cost = h.sharpness - after;
    if (after < 0 || cost <= 0) return 0;
    const i32 back = static_cast<i32>(TooMuch(gPaidSharpness, Seconds(), static_cast<float>(cost)));
    if (back <= 0) return 0;
    if (WriteChecked(h.weapon + kSharpness, after + back)) return back;
    Add(FailedGift);
    return 0;
}

void TakeMantleEventBack(const HitFacts& h) {
    FileHead head;
    PathText path;
    if (!ChangedFrom(h.shell) && (!Read(h.shell, head) || !head.uses || !PathOf(head, path) || !SpeciesOf(path))) return;
    bool posted = false, done = true;
    for (int i = 0; i < 2; ++i) {
        const u64 at = h.player + kEvents[i];
        u32 now;
        if ((h.events[i] & kMantleEvent) || !Read(at, now) || !(now & kMantleEvent)) continue;       // not posted by this hit
        posted = true;
        __atomic_fetch_and(reinterpret_cast<u32*>(at), ~kMantleEvent, __ATOMIC_SEQ_CST);             // the game handles this hunter right now
        done &= !(Get<u32>(at) & kMantleEvent);
    }
    if (!posted) return;
    Add(done ? MantleBack : MantleNotBack);
    if (!done || !LogOn() || !(h.mantle > 0)) return;
    Lock lock(gNotesLock);
    if (!(gMantleCheck.at > 0)) gMantleCheck = {Seconds() + 0.5, h.player, h.mantle};
}

void AfterHit(const HitFacts& h, i32 guard) {
    const bool guarded = WasGuarded(guard);
    float given = 0;
    i32 givenSharpness = 0;
    if (h.changed) {
        (guarded ? gGuarded : gNotGuarded).fetch_add(1, std::memory_order_relaxed);
        if (guarded && Active()) {
            given = GiveStaminaBack(h);
            givenSharpness = GiveSharpnessBack(h);
        }
    }
    if (LogOn() && (h.changed || h.left)) {
        const float stamina = Get<float>(h.staminaAt + kStaminaNow);
        const HitNote note{h, Seconds(), guard, Health(h.player), stamina, given, SharpnessOf(h.weapon), givenSharpness};
        Lock lock(gNotesLock);
        if (gNoteCount < kMaxNotes) gNotes[gNoteCount++] = note;
    }
    if (h.shell && guarded && gKeepMantle.load(std::memory_order_relaxed) && Active() && IsAlwaysHits(h.shell)) TakeMantleEventBack(h);
}

bool LendOwnKind(u64 shell, i32 kind) {
    Lock lock(gKindLock);
    OwnKind* const k = FindOwnKind(shell);
    if (!k || !Write(shell + kShellKind, kind)) return false;
    ++k->lent;
    return true;
}

void EndOwnKind(u64 shell, i32 kind) {               // when it was put back meanwhile (the quest ended) it stays as it is
    Lock lock(gKindLock);
    OwnKind* const k = FindOwnKind(shell);
    if (!k || !k->lent || --k->lent) return;
    if (Get<i32>(shell + kShellKind) == kind) Write(shell + kShellKind, kAlwaysHits);
}

u64 OnPlayerHit(u64 damage, u64 hit) {
    HitFacts h{};
    bool ask = false, lent = false;
    if (++tDepth == 1) {
        const u64 player = gPlayer.load(std::memory_order_relaxed);
        // the game's function reads the owner (damage + 0x60) itself, so it can be read directly
        ask = player && *reinterpret_cast<const u64*>(damage + kDamageOwner) == player && Wanted() && Active() && ReadHit(hit, player, h);
        tAsk = ask;
        if (ask) {
            tDamage = damage;
            tHit = hit;
            tGuard = kNotAsked;
            lent = h.ownKind && LendOwnKind(h.shell, h.ownKind);
        }
    }
    const u64 result = gPlayerHit(damage, hit);
    if (lent) EndOwnKind(h.shell, h.ownKind);
    const i32 guard = tGuard;
    if (--tDepth == 0) tAsk = false;
    if (ask) AfterHit(h, guard);
    return result;
}

u64 OnGuardCheck(u64 damage, u64 hit, u64 context, u64 table) {
    const u64 result = gGuardCheck(damage, hit, context, table);
    if (tAsk && tDamage == damage && tHit == hit) tGuard = static_cast<i32>(result);
    return result;
}

// ---------- the log: what happened to the hits (game thread) ----------
// HIT = the first hit of a series, and every one with another outcome than the one before. AFTER = three seconds later.
struct Follow {
    HitFacts first;
    u64 species;
    double from;
    int hits, guarded, outcome;
    float lowest, given;
    i32 givenSharpness;
    Action monsterAction;
};
constexpr double kFollowTime = 3;
constexpr int kMaxFollows = 24, kMostHitLines = 400;         // lines per quest
Follow gFollows[kMaxFollows];
int gFollowCount, gHitLines, gLeftLines, gMantleKept, gMantleLost;

const char* Outcome(i32 guard) {
    return guard == 0 ? "GUARDED (small push)" : guard == 1 ? "GUARDED (middle push)" : guard == 2 ? "GUARDED (large push)" :
           guard == kNotAsked ? "you were not guarding" : "THE GUARD DID NOT HOLD";
}

struct ActionText {                                  // "GUARD 3:76"
    char text[96];
    ActionText(u64 unit, const Action& a) {
        char name[80];
        const bool known = ActionName(unit, a.set, a.id, name, sizeof name);
        const char* const last = std::strrchr(name, ':');
        std::snprintf(text, sizeof text, "%s%s%d:%d", known ? (last ? last + 1 : name) : "", known ? " " : "", a.set, a.id);
    }
};

struct AttackText {                                  // "em057 attack 2 BITE of em\em057\..."
    char text[220];
    AttackText(const HitFacts& h, u64 species) {
        const ChangedAttack* const a = AttackAt(h.attack);
        const CollisionFile* const f = a ? FileOf(a->file) : nullptr;
        char name[64] = "";
        for (int i = 0, attack; f && i < 4096 && ReadMove(f->address, i, attack, name, sizeof name); ++i) {
            if (attack == h.index && name[0]) break;
            name[0] = 0;
        }
        std::snprintf(text, sizeof text, "%s attack %d%s%s%s%s", SpeciesName(species).text, h.index, name[0] ? " " : "", name, f ? " of " : "",
                      f ? f->path : "");
    }
};

void NoteHit(const HitNote& n) {
    const HitFacts& h = n.hit;
    const bool guarded = WasGuarded(n.guard);
    const int outcome = guarded ? 1 : n.guard == kNotAsked ? 2 : 3;
    const u64 species = SpeciesAt(h.monster);
    char text[500], sharpness[80] = "";
    auto line = [&] {
        if (h.sharpness >= 0)
            std::snprintf(sharpness, sizeof sharpness, ", sharpness %d -> %d (%d given back)", h.sharpness, n.sharpnessAfter, n.givenSharpness);
        std::snprintf(text, sizeof text, "%s, knockback %u%s: %s, health %.4g -> %.4g, stamina %.4g -> %.4g (%.3g given back)%s",
                      AttackText(h, species).text, h.kind, IsPin(h.kind) ? " (pin, grab or pull)" : "", Outcome(n.guard), h.health, n.healthAfter,
                      h.stamina, n.staminaAfter, n.given, sharpness);
    };
    if (!h.changed) {
        if (++gLeftLines > 60) return;
        line();
        Detail("HIT by an attack that stays unblockable (%s): %s", h.left, text);
        return;
    }
    auto same = [&](const Follow& x) { return x.first.attack == h.attack && x.first.monster == h.monster; };
    Follow* f = std::find_if(gFollows, gFollows + gFollowCount, same);
    const bool found = f != gFollows + gFollowCount;
    if ((!found || f->outcome != outcome) && ++gHitLines <= kMostHitLines) {
        line();
        Detail("HIT by a changed attack: %s", text);
    }
    if (!found) {
        if (gFollowCount == kMaxFollows) return;
        ++gFollowCount;
        *f = {h, species, n.at, 0, 0, 0, n.staminaAfter, 0, 0, {}};
        if (species) CurrentAction(h.monster, f->monsterAction);
    }
    ++f->hits;
    f->guarded += guarded;
    f->outcome = outcome;
    f->lowest = std::min(f->lowest, n.staminaAfter);
    f->given += n.given;
    f->givenSharpness += n.givenSharpness;
}

// Actions of a hunter in the hands of a monster, or a monster that holds him.
bool IsHeld(u64 player, const Action& a) {
    return (a.set == 1 && (a.id == 403 || a.id == 405 || a.id == 707)) || (Get<u64>(player + kHeldBy) && Get<i32>(player + kHeldState) == 1);
}

void WriteAfter(const Follow& f, double now, const char* cut) {
    const u64 player = gPlayer.load(std::memory_order_relaxed);
    const u64 monster = f.species && SpeciesAt(f.first.monster) == f.species ? f.first.monster : 0;
    if (gHitLines > kMostHitLines || player != f.first.player) return;
    Action hunter, now2;
    CurrentAction(player, hunter);
    if (monster) CurrentAction(monster, now2);
    const bool allGuarded = f.guarded == f.hits, held = IsHeld(player, hunter), holds = monster && Get<u64>(monster + kCaughtHunter) == player;
    const bool wentOn = now2.set != f.monsterAction.set || now2.id != f.monsterAction.id;
    const char* const stuck = !allGuarded ? "" : held ? " - STUCK? the hunter is held" : holds ? " - STUCK? the monster holds the hunter" : "";
    Detail("AFTER %.1f s%s: %s: hits %d, guarded %d, health %.4g -> %.4g, stamina %.4g -> %.4g (lowest %.4g, given back %.4g), sharpness %d -> %d "
           "(given back %d), hunter: %s, monster: %s%s%s", now - f.from, cut, AttackText(f.first, f.species).text, f.hits, f.guarded, f.first.health,
           Health(player), f.first.stamina, Get<float>(Get<u64>(player + kStamina) + kStaminaNow), f.lowest, f.given, f.first.sharpness,
           SharpnessOf(WeaponOf(player)), f.givenSharpness, ActionText(player, hunter).text, monster ? ActionText(monster, now2).text : "?",
           monster && !wentOn ? " (the same action as at the hit)" : "", stuck);
}

void StepLog(double now) {
    static HitNote notes[kMaxNotes];
    MantleCheck check{};
    int count;
    {
        Lock lock(gNotesLock);
        count = gNoteCount;
        std::copy(gNotes, gNotes + count, notes);
        gNoteCount = 0;
        if (gMantleCheck.at <= now) std::swap(check, gMantleCheck);
    }
    for (int i = 0; i < count; ++i) NoteHit(notes[i]);
    for (int i = 0; i < gFollowCount; ++i)
        if (now - gFollows[i].from >= kFollowTime) {
            WriteAfter(gFollows[i], now, "");
            gFollows[i--] = gFollows[--gFollowCount];
        }
    if (!(check.at > 0) || check.player != gPlayer.load(std::memory_order_relaxed)) return;
    const float time = MantleTime(check.player);
    ++(time > 0 ? gMantleKept : gMantleLost);
    Detail("MANTLE half a second after a guarded hit that always ends it: %s, time left %.4g -> %.4g", time > 0 ? "KEPT" : "gone",
           check.before, time);
}

void ForgetHits() {
    {
        Lock lock(gNotesLock);
        gNoteCount = 0;
        gMantleCheck = {};
    }
    for (std::atomic<int>& c : gCounts) c.store(0, std::memory_order_relaxed);
    gGuarded.store(0, std::memory_order_relaxed);
    gNotGuarded.store(0, std::memory_order_relaxed);
    gFollowCount = gHitLines = gLeftLines = gMantleKept = gMantleLost = gAttacksChanged = gShellsChanged = gPutBack = 0;
    gLongestStep = 0;
}

void FinishLog(double now) {                         // before the values go back: the names of the attacks are still known
    StepLog(now);
    for (int i = 0; i < gFollowCount; ++i) WriteAfter(gFollows[i], now, " (cut short)");
    gFollowCount = 0;
}

void Summary(int quest, const char* why) {
    if (!LogOn()) return;
    char others[600] = "";
    int n = 0;
    for (int i = 0; i < kCounts; ++i)
        if (const int c = gCounts[i].load(std::memory_order_relaxed))
            n += std::snprintf(others + n, sizeof others - static_cast<std::size_t>(n), " [%s: %d]", kCountNames[i], c);
    Detail("SUMMARY quest %d, %s | attacks changed %d, forced ends changed %d, put back %d, still changed %d | hits by changed attacks: "
           "guarded %d, not guarded %d | mantle kept %d, lost anyway %d | longest look at the game's files %.2f ms%s", quest, why, gAttacksChanged,
           gShellsChanged, gPutBack, gAttackCount.load(std::memory_order_relaxed) + ShellsChangedNow(), gGuarded.load(std::memory_order_relaxed),
           gNotGuarded.load(std::memory_order_relaxed), gMantleKept, gMantleLost, gLongestStep * 1000, others);
}

// ---------- quest and place ----------
// The Guiding Lands and expeditions are not quests: they are noticed by the number of the stage and treated as a quest without a number. The
// field starts when the loading is over. When a quest ends and the hunter is still in the same stage 10 seconds later, he has stayed there on
// an expedition.
constexpr double kAfterQuest = 10.0;
QuestWatch gQuestWatch;
bool gFirstLook = true, gInField;
int gQuestId = -1, gStage = -1;
double gFieldFrom;

bool IsField(int stage) { return stage >= 101 && stage <= 109; }             // the open regions, 109 = the Guiding Lands

void Begin(int quest, bool field) {
    gQuestId = quest;
    gInField = field;
    PutBack("a new quest starts");
    ForgetHits();
    gInQuest.store(true, std::memory_order_relaxed);
    if (field) Detail("FIELD start: stage %d without a quest", gStage);
    else Detail("QUEST %d start", quest);
}

void End(const char* why) {
    if (!gInQuest.load(std::memory_order_relaxed)) return;
    gInQuest.store(false, std::memory_order_relaxed);
    gInField = false;
    const double now = Seconds();
    gFieldFrom = now + kAfterQuest;
    FinishLog(now);
    PutBack(why);
    Summary(gQuestId, why);
}

void StepQuest() {
    if (gFirstLook) {
        QuestState q;
        if (!GetQuest(q)) return;
        gFirstLook = false;
        if (q.state == addr::Quest::Running) Begin(q.id, false);
    }
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) {
        if (e == QuestEvent::Entered) {
            End("a new quest started");
            Begin(gQuestWatch.id, false);
        } else if (!gInField) {         // in the field these can only be about a quest that was posted there, and the field goes on
            if (e == QuestEvent::Left) End("left");
            if (e == QuestEvent::Returned) End("returned");
            if (e == QuestEvent::Abandoned) End("abandoned");
            if (e == QuestEvent::Cancelled) End("cancelled");
        }
    }
}

void StepField(double now, bool hunter) {
    const int stage = Stage();
    if (stage != gStage) {
        if (gInField) End("the field was left");
        gStage = stage;
        gFieldFrom = now;
    }
    if (!gInQuest.load(std::memory_order_relaxed) && hunter && IsField(stage) && now >= gFieldFrom && StageLoaded()) Begin(-1, true);
}

// ---------- the game's thread ----------
double gNextLook, gNextSecond, gLastWanted = -100, gNextChange, gNextPutBack;

void LookAtHunter() {
    const u64 player = MainPlayer();
    gPlayer.store(player, std::memory_order_relaxed);
    if (!player) return;                             // loading: the last answer about the skill stays
    const u64 skills = Ptr(player + kSkills);
    int found = 0;
    for (int id : kGuardUp) if (!found && skills && Get<i32>(skills + kSkillRows + static_cast<u64>(id) * kSkillRowSize)) found = id;
    if (gHasGuardUp.exchange(found != 0, std::memory_order_relaxed) != (found != 0))
        Detail("SKILL Guard Up: %s (skill %d)", found ? "equipped" : "not equipped", found);
}

void Tick() {
    if (!gReady.load(std::memory_order_relaxed)) return;
    const double now = Seconds();
    gLastTick.store(now, std::memory_order_relaxed);
    StepQuest();
    if (now >= gNextLook) {
        gNextLook = now + 0.25;
        LookAtHunter();
        LookForMonsters();
        StepField(now, gPlayer.load(std::memory_order_relaxed) != 0);
    }
    StepFiles(now);
    if (Wanted()) CheckFiles(now);
    gLongestStep = std::max(gLongestStep, Seconds() - now);
    if (now >= gNextSecond) {
        gNextSecond = now + 1;
        LookAtMonsters(now);
        if (Wanted()) ChangeShells(now);
    }
    LookAtShells(now);
    StepLog(now);
    if (Wanted()) {
        gLastWanted = now;
        if (now >= gNextChange) {
            gNextChange = now + 0.05;
            ChangeNextFile(now);
        }
    } else if (now - gLastWanted > 2 && now >= gNextPutBack && AnythingChanged()) {     // one odd reading of the skill is not a reason yet
        gNextPutBack = now + 1;
        PutBack(!Allowed() ? "once more, a write had failed" : "Guard Up is not equipped");
    }
}

bool Parse(const char* text, u8 (&bytes)[64], bool (&any)[64], int& count) {
    auto digit = [](char c) { return c >= 'A' ? c - 'A' + 10 : c - '0'; };
    for (count = 0; *text && count < 64; ++count, text += text[2] ? 3 : 2) {
        any[count] = *text == '?';
        bytes[count] = any[count] ? u8{0} : static_cast<u8>(digit(text[0]) * 16 + digit(text[1]));
    }
    return !*text;
}

bool IsExpected(const CodePlace& place) {
    u8 want[64], now[64];
    bool any[64];
    int count;
    if (!Parse(place.bytes, want, any, count) || !Read(Exe() + place.rva, now, static_cast<std::size_t>(count))) return false;
    for (int i = 0; i < count; ++i) if (!any[i] && now[i] != want[i]) return false;
    return true;
}

HookSpot SpotAt(const CodePlace& place) {
    HookSpot spot{Exe() + place.rva, {}, 5};
    u8 bytes[64];
    bool any[64];
    int count;
    Parse(place.bytes, bytes, any, count);
    std::memcpy(spot.start, bytes, sizeof spot.start);
    return spot;
}

bool Start() {
    const char* bad = nullptr;
    for (const CodePlace& place : kOther)
        if (!bad && !IsExpected(place)) {
            Log("the game's code is not the expected one: %s, exe+0x%llX", place.name, static_cast<unsigned long long>(place.rva));
            bad = "the game's code is not as expected";
        }
    if (!bad && (!IsExpected(kPlayerHit) || !IsExpected(kGuardCheck))) bad = "the start of a function was changed, probably by another mod";
    if (!bad && (!FindClass("rObjCollision") || !FindClass("rShellParam"))) bad = "the game's classes for attacks were not found";
    if (!bad) {
        HookRequest hooks[] = {
            {SpotAt(kGuardCheck), reinterpret_cast<void*>(&OnGuardCheck), reinterpret_cast<void**>(&gGuardCheck), kGuardCheck.name, HookState::Busy},
            {SpotAt(kPlayerHit), reinterpret_cast<void*>(&OnPlayerHit), reinterpret_cast<void**>(&gPlayerHit), kPlayerHit.name, HookState::Busy},
        };
        if (!InstallHooks(hooks, 2)) bad = "the functions for a hit on the hunter could not be hooked";
        else if (hooks[0].state != HookState::Ok || hooks[1].state != HookState::Ok) bad = "another mod changes the hits on the hunter too";
    }
    if (bad) {
        gOffReason.store(bad, std::memory_order_release);
        StopWorking(bad);
        return false;
    }
    gReady.store(true, std::memory_order_release);
    return true;
}

void Stop() {
    gReady.store(false, std::memory_order_release);  // the hooks then only pass the calls on
    PutBack("the SharpPluginLoader version is here");
}

void Changed() {
    const bool enabled = gSettings[kEnabled].On(), pins = gSettings[kGuardPins].On(), keep = gSettings[kKeepMantle].On();
    Detail("SETTINGS enabled %d, keep mantle %d, guard pins %d", enabled, keep, pins);
    gKeepMantle.store(keep, std::memory_order_relaxed);
    if (gPins.exchange(pins, std::memory_order_relaxed) != pins) gScanAgain = true;
    if (gEnabled.exchange(enabled, std::memory_order_relaxed) && !enabled) PutBack("switched off");
}

// The line in the menu. The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    if (const char* why = gOffReason.load(std::memory_order_acquire))
        std::snprintf(to, n, "%s%s", ja ? "ゲームを起動し直すまで止まっています：" : "Off until the game is restarted: ", why);
    else if (!gEnabled.load(std::memory_order_relaxed)) std::snprintf(to, n, "%s", "");
    else if (!gInQuest.load(std::memory_order_relaxed))
        std::snprintf(to, n, "%s", ja ? "クエスト、探索、導きの地で働きます。" : "Works in quests, on expeditions and in the Guiding Lands.");
    else if (!gHasGuardUp.load(std::memory_order_relaxed))
        std::snprintf(to, n, "%s", ja ? "スキルのガード強化が付いていないので、何も変わりません。" : "The skill Guard Up is not equipped, so nothing changes.");
    else
        std::snprintf(to, n, ja ? "ここで、ガードできるようにした攻撃：%d 個" : "Attacks here you can now guard: %d", gAttackCount.load(std::memory_order_relaxed));
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "GuardEverything", .version = MOD_VERSION, .splDll = "GuardEverything.dll",
    .titleEn = "Guard Everything", .titleJa = "何でもガード",
    .aboutEn = "With the Guard Up skill you can guard attacks that cannot be guarded, novas too.",
    .aboutJa = "スキルのガード強化を付けると、大技のような、ガードできない攻撃もガードできます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
