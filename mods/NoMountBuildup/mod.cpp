// No Mount Buildup (NoMountBuildup), the version for Stracker's Loader.
//
// Each attack of a hunter has an entry in the weapon's collision data (hm\wp\wpNN\collision\*, NN = weapon type 00-13) with a mount value
// at +0x1D8. This mod writes a value that is almost 0 (1e-20) there, so the hits keep their damage but add no mount buildup. It is not
// exactly 0 because the game takes "above 0" as the sign of a jumping attack, and only then uses the Airborne skill.
// Looked at: the files of the hunter, of the weapon, of its second part (shield, left-hand blade, arrow ...) and of the kinsect. Files
// that do not belong to one of the 14 weapons are not touched. The data is read from the game's files again at the next start.
//
// Only read and written with ReadProcessMemory / WriteProcessMemory; no game function is called. An entry counts only when its method
// table is the one of the game's class cAttackParamPl (exe+0x2F12DE0 on build 421810).
#include "../../base/lwy_base.h"

#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;

constexpr std::uint64_t kAttackTable = 0x2F12DE0;                 // cAttackParamPl
constexpr std::uint64_t kUnitCollision = 0x6A8, kFiles = 0xD0;    // unit -> collision component -> its 8 files
constexpr std::uint64_t kPath = 0x0C, kAttacks = 0xB8;            // file: its path, its attack list
constexpr std::uint64_t kCount = 0xB8, kEntries = 0xC8;           // attack list: number of entries, pointer to the entry pointers
constexpr std::uint64_t kIndex = 0x8, kMount = 0x1D8;             // attack entry
constexpr std::uint64_t kParts = 0x2208, kPartSize = 0x18, kPartCount = 0x2250, kPartOwner = 0x1D00;
constexpr std::uint64_t kKinsect = 0x2350, kKinsectOwner = 0x9F8;
constexpr std::uint32_t kMaxParts = 3, kMaxAttacks = 4096;
constexpr int kWeapons = 14, kInsectGlaive = 10, kPathSize = 96;
constexpr float kAlmostZero = 1e-20f, kSmallestMount = 0.001f, kLargestMount = 10000.0f;

void State(char* to, int size, bool ja);

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる",
     .helpEn = "When it is off, the values of the weapon in your hands are put back.", .helpJa = "切にすると、手に持っている武器の値を元に戻します。"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Settings", .key = "ScanSeconds", .kind = Kind::Float, .flags = kIniOnly, .value = 0.5, .low = 0.1, .high = 60, .step = 0.1,
     .en = "Seconds between checks", .ja = "見る間隔（秒）", .helpEn = "Time between two checks of the loaded attack data.",
     .helpJa = "読み込まれた攻撃のデータを、何秒おきに見るかです。"},
    {.section = "Weapons", .kind = Kind::Heading, .en = "Weapons", .ja = "武器",
     .helpEn = "On: your attacks with this weapon add no mount buildup. Off: the weapon is left as it is.",
     .helpJa = "入にした武器では、自分の攻撃で乗り蓄積が入りません。切にした武器は、ゲームのままです。"},
    {.section = "Weapons", .key = "GreatSword", .value = 1, .en = "Great Sword", .ja = "大剣"},
    {.section = "Weapons", .key = "SwordAndShield", .value = 1, .en = "Sword & Shield", .ja = "片手剣"},
    {.section = "Weapons", .key = "DualBlades", .value = 1, .en = "Dual Blades", .ja = "双剣"},
    {.section = "Weapons", .key = "LongSword", .value = 1, .en = "Long Sword", .ja = "太刀"},
    {.section = "Weapons", .key = "Hammer", .value = 1, .en = "Hammer", .ja = "ハンマー"},
    {.section = "Weapons", .key = "HuntingHorn", .value = 1, .en = "Hunting Horn", .ja = "狩猟笛"},
    {.section = "Weapons", .key = "Lance", .value = 1, .en = "Lance", .ja = "ランス"},
    {.section = "Weapons", .key = "Gunlance", .value = 1, .en = "Gunlance", .ja = "ガンランス"},
    {.section = "Weapons", .key = "SwitchAxe", .value = 1, .en = "Switch Axe", .ja = "スラッシュアックス"},
    {.section = "Weapons", .key = "ChargeBlade", .value = 1, .en = "Charge Blade", .ja = "チャージアックス"},
    {.section = "Weapons", .key = "InsectGlaive", .value = 1, .en = "Insect Glaive", .ja = "操虫棍"},
    {.section = "Weapons", .key = "Bow", .value = 1, .en = "Bow", .ja = "弓"},
    {.section = "Weapons", .key = "HeavyBowgun", .value = 1, .en = "Heavy Bowgun", .ja = "ヘビィボウガン"},
    {.section = "Weapons", .key = "LightBowgun", .value = 1, .en = "Light Bowgun", .ja = "ライトボウガン"},
};
constexpr int kScanSeconds = 2, kFirstWeapon = 4;
static_assert(std::size(gSettings) == kFirstWeapon + kWeapons);

std::uint32_t gWeapons;           // one bit per weapon; 0 while the mod is switched off
bool gScanNow;                    // the settings changed: do not wait for the next scan

// one value that was changed: which entry it was and what it held; only used in the game's thread
struct Changed {
    std::uint64_t entry, file;
    std::uint32_t slot, index;
    float before;
    char path[kPathSize];
};
constexpr int kMaxChanged = 2048;
Changed gChanged[kMaxChanged];
int gChangedCount;
bool gFullLogged;
double gNextScan;
std::uint64_t gPointers[kMaxAttacks];

Changed* Find(std::uint64_t entry) {
    for (int i = 0; i < gChangedCount; ++i)
        if (gChanged[i].entry == entry) return &gChanged[i];
    return nullptr;
}

void Remove(Changed* c) { *c = gChanged[--gChangedCount]; }

// "hm\wp\wp09\collision\..." -> 9; -1 for a file that does not belong to one of the 14 weapons
int WeaponOfPath(const char* path) {
    if (_strnicmp(path, "hm\\wp\\wp", 8) != 0) return -1;
    const char a = path[8], b = a ? path[9] : 0;
    if (a < '0' || a > '9' || b < '0' || b > '9' || path[10] != '\\') return -1;
    const int type = (a - '0') * 10 + (b - '0');
    return type < kWeapons ? type : -1;
}

// true when the changed entry is still the same entry of the same loaded file and still holds the written value
bool StillThere(const Changed& c) {
    char path[kPathSize];
    std::uint64_t table;
    std::uint32_t count, index;
    float mount;
    if (!ReadText(c.file + kPath, path, kPathSize) || std::strcmp(path, c.path) != 0) return false;
    const std::uint64_t list = Ptr(c.file + kAttacks);
    if (!list || !Read(list + kCount, count) || c.slot >= count) return false;
    const std::uint64_t entries = Ptr(list + kEntries);
    return entries && Ptr(entries + c.slot * 8ull) == c.entry && Read(c.entry, table) && table == Exe() + kAttackTable &&
           Read(c.entry + kIndex, index) && index == c.index && Read(c.entry + kMount, mount) && mount == kAlmostZero;
}

// Room for new entries: forget those whose data was unloaded.
void DropGone() {
    for (int i = gChangedCount - 1; i >= 0; --i)
        if (!StillThere(gChanged[i])) Remove(&gChanged[i]);
}

void ScanFile(std::uint64_t file) {
    char path[kPathSize];
    if (!ReadText(file + kPath, path, kPathSize)) return;
    const int type = WeaponOfPath(path);
    if (type < 0) return;
    const bool on = (gWeapons >> type) & 1;
    const std::uint64_t list = Ptr(file + kAttacks);
    std::uint32_t count;
    if (!list || !Read(list + kCount, count) || count == 0 || count > kMaxAttacks) return;
    const std::uint64_t entries = Ptr(list + kEntries);
    if (!entries || !Read(entries, gPointers, count * 8ull)) return;

    int changed = 0, restored = 0, failed = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint64_t entry = gPointers[i];
        std::uint64_t table;
        std::uint32_t index;
        float mount;
        if (!Plausible(entry) || !Read(entry, table) || table != Exe() + kAttackTable) continue;    // projectiles have another class
        if (!Read(entry + kMount, mount) || !Read(entry + kIndex, index)) continue;
        Changed* known = Find(entry);
        if (known && (known->index != index || known->slot != i || std::strcmp(known->path, path) != 0)) {
            Remove(known);      // other data was loaded at this address
            known = nullptr;
        }
        if (known) known->file = file;
        if (known && !on && mount == kAlmostZero) {
            if (Write(entry + kMount, known->before)) {
                Remove(known);
                ++restored;
            } else ++failed;
        } else if (on && mount > kSmallestMount && mount < kLargestMount) {
            if (!known && gChangedCount == kMaxChanged) DropGone();
            if (!known && gChangedCount == kMaxChanged) {
                if (!gFullLogged) Log("too many changed entries; the rest is left as it is");
                gFullLogged = true;
                break;
            }
            if (!Write(entry + kMount, kAlmostZero)) {
                ++failed;
                continue;
            }
            Changed& c = known ? *known : gChanged[gChangedCount++];
            c.entry = entry;
            c.file = file;
            c.slot = i;
            c.index = index;
            c.before = mount;
            std::memcpy(c.path, path, kPathSize);
            ++changed;
            Detail("  entry %u index %u: mount %.2f -> 0", i, index, mount);
        }
    }
    if (changed || restored || failed)
        Detail("%s (%s): %u attacks, %d set to 0, %d put back, %d could not be written", path, gSettings[kFirstWeapon + type].key, count, changed, restored, failed);
}

// the files of up to 6 collision components; a file that several of them use is handled once
struct Files {
    std::uint64_t file[48];
    int count = 0;
    void Add(std::uint64_t unit) {
        const std::uint64_t component = Ptr(unit + kUnitCollision);
        std::uint64_t eight[8];
        if (!component || !Read(component + kFiles, eight)) return;
        for (std::uint64_t f : eight) {
            bool have = !Plausible(f);
            for (int i = 0; i < count && !have; ++i) have = file[i] == f;
            if (!have && count < 48) file[count++] = f;
        }
    }
};

// for the menu: the weapon in the hands and how many of its attacks are changed
int gTypeNow = -1, gChangedNow;

void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    if (!gSettings[0].On()) return;                    // the page says it
    if (gTypeNow < 0) {
        std::snprintf(to, n, "%s", ja ? "武器を持ったハンターが出ると働きます。" : "Waiting for your weapon.");
        return;
    }
    const Setting& weapon = gSettings[kFirstWeapon + gTypeNow];
    if (!weapon.On()) std::snprintf(to, n, ja ? "いまの武器は%sです。乗り蓄積が入ります。" : "%s equipped: it still builds up mounting.", ja ? weapon.ja : weapon.en);
    else if (ja) std::snprintf(to, n, "いまの武器は%sです。%d 個の攻撃を変えています。", weapon.ja, gChangedNow);
    else std::snprintf(to, n, "%s equipped: %d attack%s changed.", weapon.en, gChangedNow, gChangedNow == 1 ? "" : "s");
}

void CountChanged(int type) {
    gTypeNow = type >= 0 && type < kWeapons ? type : -1;
    gChangedNow = 0;
    for (int i = 0; i < gChangedCount; ++i) gChangedNow += WeaponOfPath(gChanged[i].path) == type;
}

void Tick() {
    const double now = Seconds();
    if (now < gNextScan && !gScanNow) return;
    gScanNow = false;
    gNextScan = now + gSettings[kScanSeconds].value;
    const std::uint64_t player = MainPlayer(), weapon = player ? WeaponOf(player) : 0;
    const int type = weapon ? WeaponType(weapon) : -1;
    if (!player) return CountChanged(-1);
    Files files;
    files.Add(player);
    if (weapon) {
        files.Add(weapon);
        std::uint32_t parts;
        if (Read(weapon + kPartCount, parts) && parts <= kMaxParts)
            for (std::uint32_t i = 0; i < parts; ++i) {
                const std::uint64_t part = Ptr(weapon + kParts + i * kPartSize);
                if (part && Ptr(part + kPartOwner) == weapon) files.Add(part);
            }
        if (type == kInsectGlaive) {
            const std::uint64_t kinsect = Ptr(weapon + kKinsect);
            if (kinsect && Ptr(kinsect + kKinsectOwner) == player) files.Add(kinsect);
        }
    }
    for (int i = 0; i < files.count; ++i) ScanFile(files.file[i]);
    CountChanged(type);
}

// The mod stops while the game runs: every value that is still where it was gets its own number back.
void PutBack() {
    int done = 0;
    for (int i = 0; i < gChangedCount; ++i)
        if (StillThere(gChanged[i]) && Write(gChanged[i].entry + kMount, gChanged[i].before)) ++done;
    Log("%d of %d changed values were put back; the others are no longer loaded", done, gChangedCount);
    gChangedCount = 0;
}

void Changed() {
    gWeapons = 0;
    for (int i = 0; i < kWeapons; ++i)
        if (gSettings[0].On() && gSettings[kFirstWeapon + i].On()) gWeapons |= 1u << i;
    gScanNow = true;
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "NoMountBuildup", .version = MOD_VERSION, .splDll = "NoMountBuildup.dll",
    .titleEn = "No Mount Buildup", .titleJa = "乗り蓄積なし",
    .aboutEn = "Your attacks no longer build up mounting.",
    .aboutJa = "自分の攻撃で、乗り蓄積が入らなくなります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = nullptr, .tick = Tick, .stop = PutBack};
