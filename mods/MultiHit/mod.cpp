// Multi Hit (MultiHit), the version for Stracker's Loader.
//
// For the weapon of the own hunter: a swing that would hit a monster once hits it up to five times while the blade is in the monster: first the
// body part that the game chooses, then the other parts the blade touches, then the same ones again. The number is set per weapon.
//
// How it works. In every frame the game puts each touch between a hit shape and a target into the target's list of contacts, with the number of
// the attack. One function (exe+0x12DEF10) makes a hit of one contact per number and writes the number into the target's history; a number in there
// makes no contacts any more. It is hooked. Before it runs, for contacts of the own blade with a monster:
//   - the place in the history gets a timer that is over with this frame, as the game's repeating attacks have it, until the last hit;
//   - contacts that must not become a hit now (too soon, or a part that was hit more often than others) get the number 0, which the game skips.
// So the game still chooses and makes every hit itself, at most one per attack and frame. The first hit is always the game's own choice. With the
// log on, the timer stays after the last hit too and every later contact is taken out: the same hits, and the log can say how long the blade was in.
//
// A mod that holds the speed of the motion (Dual Blades Speed) lets it run on in a hit stop, but the game keeps the number in the history until the
// stop is over. Then the number is taken out right after the hit, by the game's own function for that (exe+0x12D7900).
//
// Some moves end with their first hit: the next motion starts at once and the blade touches nothing any more (the Hammer's bounces). For these the
// contacts are kept, put back into the list right after the hit, and the game's function runs again in the same frame, once for each later hit.
//
// These run inside of it, on the same thread, and are hooked too:
//   exe+0x1F66DD0 works out the power of a hit, in a copy of the attack made for that hit: the copy is multiplied afterwards
//   exe+0x1F62A20 gets the answer to a hit: a later hit on a hard part must not make the weapon bounce
//   exe+0x2035720 starts the hit stop: later hits get a short one, all of a swing together only a set time
//   exe+0x21316D0 (Switch Axe: amped gauge, bursts) and the hit message in exe+0x2134C00 (Charge Blade: phial charge, bursts): first hit only
//
// Left as in the game: Bow and Bowguns; shells, phials, the kinsect, shields and kicks (other objects than the blade); attacks that already hit again
// and again; spin loops and strong air attacks; attacks while mounted or clinging; and the ones named in the menu.
//
// Nothing stays behind: only contacts and the copy made for one hit are changed. Other hunters, Palicoes and targets that are no monsters are never
// touched. When something is not as expected, that weapon stays as in the game until the next quest, and the log says why.
//
// Lance Pierce and Flurry works at the same four places. When it is there, this mod does not start.
//
// The name of the DLL (and of the C# version) and the titles in the menu stand only here.
#define MOD_NAME "MultiHit"
#define TITLE_EN "Multi Hit"
#define TITLE_JA "全武器の多段ヒット"

#include "../../base/lwy_game.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <utility>

namespace {

using namespace lwy;
using u8 = std::uint8_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

// ---------- the weapons, by the game's number of their kind ----------
constexpr int kWeapons = 11;
enum Weapon { kSword = 1, kDualBlades = 2, kLongSword = 3, kHammer = 4, kLance = 6, kSwitchAxe = 8, kChargeBlade = 9, kInsectGlaive = 10 };

// ---------- settings ----------
void State(char* to, int size, bool ja);
void DrawWeapons(const Ui& ui);

#define WEAPON(key_, english, japanese, ...) \
    {.section = "Hits", .key = key_, .kind = Kind::Int, .flags = kInPanel, .value = 2, .low = 1, .high = 5, .en = english, .ja = japanese, \
     .formatEn = "up to %.0f", .formatJa = "最大 %.0f", .lowEn = "1 (off)", .lowJa = "1（切）", .defaultEn = "2", .defaultJa = "2" \
     __VA_OPT__(,) __VA_ARGS__}

// The ini file has the power as a factor, the menu shows it in percent.
Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    {.section = "Hits", .key = "Weapons", .kind = Kind::Panel, .panel = DrawWeapons},
    WEAPON("GreatSword", "Great Sword", "大剣",
           .iniHelp = "How often one swing may hit one monster, for each weapon. 1 is as in the game."),
    WEAPON("LongSword", "Long Sword", "太刀"),
    WEAPON("SwordAndShield", "Sword & Shield", "片手剣"),
    WEAPON("DualBlades", "Dual Blades", "双剣"),
    WEAPON("Hammer", "Hammer", "ハンマー"),
    WEAPON("HuntingHorn", "Hunting Horn", "狩猟笛"),
    WEAPON("Lance", "Lance", "ランス"),
    WEAPON("Gunlance", "Gunlance", "ガンランス"),
    WEAPON("SwitchAxe", "Switch Axe", "スラッシュアックス"),
    WEAPON("ChargeBlade", "Charge Blade", "チャージアックス"),
    WEAPON("InsectGlaive", "Insect Glaive", "操虫棍"),
    {.section = "Hits", .kind = Kind::Heading},
    {.section = "Hits", .key = "ExtraHitPower", .kind = Kind::Float, .value = 0.5, .low = 0.1, .high = 1, .step = 0.05, .en = "Power of extra hits",
     .ja = "2 回目からの威力", .helpEn = "The first hit always has full power.", .helpJa = "1 回目はいつも元の威力です。", .formatEn = "%.0f%%",
     .formatJa = "%.0f%%", .menuTimes = 100, .iniHelp = "The first hit always has full power, 1."},
    {.section = "Hits", .key = "ExtraHitStop", .kind = Kind::Float, .flags = kAdvanced, .value = 0.12, .low = 0, .high = 0.3, .step = 0.01,
     .en = "Extra hit stop", .ja = "ヒットストップの追加",
     .helpEn = "The longest pause that all extra hits of one swing add together. 0 is none.",
     .helpJa = "1 回の振りで、2 回目からの当たりが全部で足す、いちばん長い止まりです。0 でなしです。", .formatEn = "%.2f s", .formatJa = "%.2f 秒",
     .iniHelp = "In seconds: the longest pause that all extra hits of one swing add together. 0 is none."},
    {.section = "Hits", .key = "HitGap", .kind = Kind::Float, .flags = kAdvanced, .value = 2, .low = 1, .high = 6, .en = "Time between hits",
     .ja = "当たる間隔", .helpEn = "60 frames are one second. It gets shorter by itself when the hits would not fit into the swing.",
     .helpJa = "60 コマで 1 秒です。振りの中に収まらないときは、自動で短くなります。", .formatEn = "%.0f frames", .formatJa = "%.0f コマ",
     .iniHelp = "In frames, 60 are one second. It gets shorter by itself when the hits would not fit into the swing."},
};
enum {
    kEnabled, kState, kWeaponRows, kFirstWeapon, kPowerGap = kFirstWeapon + kWeapons, kPowerRow, kStopRow, kGapRow, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);
constexpr int kInGameOrder[kWeapons] = {0, 3, 1, 2, 4, 5, 6, 7, 8, 9, 10};         // the weapons as the rows above and the game's own lists have them

const Setting& RowOf(int kind) {
    int row = 0;
    while (row < kWeapons - 1 && kInGameOrder[row] != kind) ++row;
    return gSettings[kFirstWeapon + row];
}
const char* Name(int kind, bool ja = false) { return ja ? RowOf(kind).ja : RowOf(kind).en; }

struct Options {
    int hits[kWeapons] = {2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
    float power = 0.5f, stop = 0.12f, gap = 2;
};

// ---------- which attacks may hit several times ----------
// The entry in the weapon's attack file (hm\wp\wpNN\collision\wpNN.col of the unchanged game). "a-b" = allowed, "=n" = never more than n hits. What
// is not in the list is left alone completely: attacks while mounted or clinging, attacks that the game itself repeats, wide or unknown entries.
//   =1  as in the game: spin loops, strong air attacks and loops that are a new attack in every round
//   =2  the demon dance of the Dual Blades: sixteen attacks in one move
constexpr const char* kLists[kWeapons] = {
    "0-6 8-25 45-47 49-51 56 58-60 71-73",                                                               // Great Sword
    "0-1 3-5 8-16 18-21 29-30 32-34 38-42 50-51",                                                        // Sword & Shield
    "1-14 19-20 22-25 28-37=1 38-44 46-51 53-55 57-59 63-65 67-69 71-86=1 87-95 97-98 109-113 120-127=2 129-136=2",          // Dual Blades
    "0-21 23-25 26-28=1 29-30 32 43-44 46-49",                                                           // Long Sword, see also AsInGame
    "0-8 9=1 10-18 20-21 23=1 24 40-42 45-49 55=1",                                                      // Hammer
    "0-9 12-18 20-25 28-29",                                                                             // Hunting Horn
    "0-6 9-10 13-15 17-18",                                                                              // Lance: without its jump attacks
    "0-3 5-6 8-11 14-15=1 17-18",                                                                        // Gunlance; 14, 15: wyrmstake thrust
    "0-1 3-13 18-20 21=1 22-24 29 33-34 36-37 40 42 44 46 48 50 52 55 63-64",                            // Switch Axe
    "0-10 12-16 18-21 23-29 41",                                                                         // Charge Blade
    "0-15 20-25 27 30-33 35 36=1 55-60=1 63-64=1",                                                       // Insect Glaive
};
constexpr int kMostHits = 5;
using MostTable = std::array<std::array<u8, 256>, kWeapons>;

consteval MostTable ReadLists() {
    MostTable most = {};
    for (int kind = 0; kind < kWeapons; ++kind)
        for (const char* p = kLists[kind]; *p;) {
            const auto number = [&p] {
                int n = 0;
                for (; *p >= '0' && *p <= '9'; ++p) n = n * 10 + (*p - '0');
                return n;
            };
            const auto next = [&p](char c) { return *p == c && ++p; };
            const int from = number(), to = next('-') ? number() : from, hits = next('=') ? number() : kMostHits;
            for (int i = from; i <= to; ++i) most[static_cast<unsigned>(kind)][static_cast<unsigned>(i)] = static_cast<u8>(hits);
            next(' ');
        }
    return most;
}
constexpr MostTable kMost = ReadLists();

// The most hits this attack may make: 5, 2, 1 = as in the game, 0 = not an attack this mod knows.
constexpr int MostHits(int kind, int attack) {
    return static_cast<unsigned>(kind) < kWeapons && static_cast<unsigned>(attack) < 256
               ? kMost[static_cast<unsigned>(kind)][static_cast<unsigned>(attack)] : 0;
}
consteval int CountListed() {
    int n = 0;
    for (const auto& weapon : kMost) for (u8 most : weapon) n += most > 0;
    return n;
}

// Actions in which every hit stays as in the game, whatever the attack is.
constexpr int kWeaponSet = 3;                            // the list with the weapon's own actions
bool AsInGame(int kind, int set, int action) {
    if (set != kWeaponSet) return false;
    if (action == 42) return true;                       // the clinging attack: the same number for every weapon
    // Long Sword: every hit of 0x5B and 0x5C (helm breaker) puts one more delayed strike in line; 0x66 (special sheathe) notes its hit
    if (kind == kLongSword) return action == 0x5B || action == 0x5C || action == 0x66;
    // Dual Blades: the game counts the hits of this action and makes the next ones stronger, in three steps
    return kind == kDualBlades && action == 0x7E;
}

// Moves that end with their first hit: the game goes on with another motion at once, so all their hits must come in that very frame.
// Hammer 77 to 80: the blows that bounce off the monster. Each one that hits is followed by its bounce, 82 to 85.
bool EndsWithHit(int kind, int set, int action) { return kind == kHammer && set == kWeaponSet && action >= 77 && action <= 80; }

// When the hit of an attack ends, as it stands in the weapon's motion file. Per weapon, sorted: number of the motion << 16 | attack << 8 | frame.
constexpr u32 kEnds[kWeapons][124] = {
    {0x6A0142, 0x6B026C, 0x80002E, 0x84032B, 0x870B37, 0x8D0F48, 0x92112B, 0x921471, 0x941741, 0x962D28, 0x98042E, 0x99052E, 0x9A062E, 0x9B0837,
     0x9C0937, 0x9D0A37, 0x9E0C48, 0x9F0D48, 0xA00E48, 0xA33124, 0xA52D2E, 0xA73842, 0xAC2D3C, 0xAD2E3C, 0xAE2F3C, 0xB22E28, 0xB32F28, 0xBD122B,
     0xBD1571, 0xBE132B, 0xBE1671, 0xC11841, 0xC21941, 0xCB3224, 0xCC3324, 0xCD3232, 0x10D3A2B, 0x10E3B42, 0x10F3C6C, 0x1104738, 0x113473A,
     0x114483A, 0x115493A},
    {0x650018, 0x66010E, 0x670F3E, 0x680C2B, 0x690321, 0x6A0819, 0x701036, 0x740E15, 0x780420, 0x790510, 0x7D227E, 0x87121B, 0x881322, 0x89141D,
     0x8A151E, 0x8D0D1A, 0x8E1D28, 0x922018, 0x93210E, 0x960B7E, 0x970912, 0x980A14, 0xA00B36, 0x13F2928, 0x1553228, 0x1582646, 0x159271F,
     0x1592838, 0x15B321F, 0x15B3338},
    {0x650711, 0x65081D, 0x660928, 0x660A17, 0x670B36, 0x670C13, 0x670D36, 0x680119, 0x680219, 0x680321, 0x680421, 0x6A351A, 0x6A3628, 0x6A3722,
     0x6B3922, 0x6B3A1A, 0x6B3B28, 0x6C3F1E, 0x6C4033, 0x6C4128, 0x6D4328, 0x6D441E, 0x6D4533, 0x6E0514, 0x6F7821, 0x6F794D, 0x6F7A5F, 0x6F7B7F,
     0x6F7C8C, 0x6F7D94, 0x6F7EBE, 0x6F7FCC, 0x6F8121, 0x6F824D, 0x6F835F, 0x6F8474, 0x6F858A, 0x6F86A0, 0x6F87C3, 0x6F88D4, 0x700E0D, 0x70211E,
     0x710D0E, 0x71201E, 0x725817, 0x72590E, 0x762E14, 0x762F23, 0x763036, 0x76311D, 0x763228, 0x763336, 0x77261B, 0x77291B, 0x792E14, 0x792F23,
     0x793036, 0x79311D, 0x793228, 0x793336, 0x7A6D13, 0x7B5714, 0x7C6219, 0x7D060D, 0x7E6E20, 0x7E6F15, 0x7F6E15, 0x7F6F20, 0x807024, 0x80712B,
     0x815A12, 0x815B15, 0x815C2E, 0x815D26, 0x815E50, 0x815F50, 0x826117, 0x831614, 0x831714, 0x83182F, 0x83192F, 0x871614, 0x871714, 0x87182F,
     0x87192F, 0x8B275E, 0x8B287F, 0x8B2A5A, 0x8B2B6D, 0x8B2C7F, 0x91351A, 0x913628, 0x913722, 0x923F1E, 0x924033, 0x924128, 0x934328, 0x93441E,
     0x934533, 0x95130B, 0x961323, 0x961413, 0x97471F, 0x97482A, 0x974914, 0x974A25, 0x994B1D, 0x994C1D, 0x9A1C09, 0x9A1D15, 0x9A1E0E, 0x9A1F1B,
     0x9B4D21, 0x9B4F1F, 0x9C4D0A, 0x9C4E11, 0x9C4F06, 0x9C500F, 0x9D511D, 0x9D521D, 0x9E2109, 0x9E2215, 0x9E230E, 0x9E241B},
    {0x650842, 0x66093C, 0x670D29, 0x680F39, 0x690A21, 0x6A1129, 0x6B0C1D, 0x6C1219, 0x6C1728, 0x6C185F, 0x6D1327, 0x6E062C, 0x700A21, 0x7F0E2B,
     0x800E2A, 0x8C1950, 0x950042, 0x960072, 0x99026C, 0x9A020B, 0x9B0410, 0x9B1527, 0x9C150D, 0x9D0410, 0x9D1527, 0x9D209A, 0x9E2046, 0xA01D18,
     0xA11E8B, 0xA21E0B, 0xAA1B61, 0x1332B13, 0x1332C25, 0x1342E25, 0x1352F25, 0x1363025, 0x1373125},
    {0x65031E, 0x66013B, 0x67023B, 0x681125, 0x69051E, 0x6A0855, 0x6A0F1E, 0x6C123B, 0x6F0435, 0x700238, 0x71042F, 0x721429, 0x73151F, 0x740928,
     0x74094B, 0x74096A, 0x740980, 0x741010, 0x750309, 0x78170E, 0x781722, 0x781736, 0x78174A, 0x78175E, 0x7A0A2D, 0x860619, 0x87071E, 0x880A29,
     0x96121C, 0x990C14, 0x9D0C54, 0xA50D54, 0xA60E54, 0xA70D14, 0xA80E14, 0xB21718, 0xB2172B, 0xB2173C, 0xB2174E, 0xB2175E, 0xB3180A, 0xB62826,
     0xBA292D, 0xBA294A, 0xBA2A65, 0xBF2D49, 0xC12E21, 0xC62F24, 0xC83024, 0xCA2D2F, 0xCA2D46, 0xCA316C, 0x14D3710, 0x14D371B, 0x14D3726, 0x14D3731,
     0x14D373B},
    {0x65012F, 0x660242, 0x670627, 0x67075D, 0x680516, 0x69033E, 0x6A043C, 0x6C0C3D, 0x700042, 0x731124, 0x78143F, 0x7B1935, 0x7C1733, 0x7D182F,
     0x910821, 0x920919, 0x951C42, 0x960025, 0x981C66, 0x991D0E, 0xA00E3E, 0xAA0F42, 0xB4103F, 0xBE0D26, 0xCB032A, 0xCB0D50, 0xD01230, 0xD41546,
     0xFB0C3D, 0xFC153D, 0x132051F, 0x1330537},
    {0x680E31, 0x690020, 0x6A0319, 0x6B0630, 0x700D16, 0x740A0D, 0x790F20, 0x82002F, 0x830120, 0x840220, 0x850419, 0x860519, 0x870630, 0x880630,
     0x8E0120, 0x8F0419, 0xA70D2E, 0xAE110E, 0xAE1224, 0xAF1121, 0xAF1238},
    {0x69051C, 0x6A082D, 0x6D033F, 0x6F051C, 0x70051C, 0x74060D, 0x75060D, 0x7B060D, 0x800941, 0x8F0A48, 0x900E28, 0x910F1B, 0x950015, 0x960033,
     0x970141, 0x9A018C, 0x9F01B6, 0x9F0230, 0xA01121, 0xA31122, 0xAD1226, 0xAE0B21, 0xAF0B0E, 0xB10B0E, 0xB20E20, 0xB30F18, 0xB50E2D, 0xB60F18},
    {0x650349, 0x660535, 0x67062E, 0x68042A, 0x760714, 0x76083A, 0x780A33, 0x7B1510, 0x7B1525, 0x7B1538, 0x7B154D, 0x7B1563, 0x7B1572, 0x7B1580,
     0x880706, 0x90091E, 0x90134C, 0x901460, 0x920D37, 0x921253, 0x950008, 0x96000F, 0x99010C, 0x9A010E, 0x9C184C, 0x9D1541, 0xA42520, 0xA52451,
     0xA72408, 0xB22150, 0xB22275, 0xB5173C, 0xBD0536, 0xE82A35, 0xE92C20, 0xEA3720, 0xEB3250, 0xEB3475, 0xEC2833, 0xED2C3D, 0xEF2E37, 0xEF3053,
     0x1040B35, 0x10E0C20, 0x1101D20, 0x13A0808, 0x13B0708, 0x13B3F32, 0x13B4057},
    {0x65021F, 0x660315, 0x67012E, 0x690415, 0x69052B, 0x6A0626, 0x6B072D, 0x7B095A, 0x7C093E, 0x7D0957, 0x7E0957, 0x850845, 0x860C50, 0x87104A,
     0x880F2A, 0x8F1232, 0x90133A, 0x901465, 0x910E4E, 0x931546, 0x961A30, 0x961B70, 0xA30074, 0xA60014, 0xA70D12, 0xA80D12, 0xB21C24, 0xB21D3C,
     0xBD0A16, 0xFA072D, 0xFB1730, 0xFB1870, 0x1542941},
    {0x650022, 0x660439, 0x670719, 0x671432, 0x6E0315, 0x6F0E22, 0x710E22, 0x720636, 0x73052D, 0x740C11, 0x75022E, 0x76011C, 0x761E3C, 0x770A21,
     0x771B44, 0x780B12, 0x781F22, 0x790820, 0x791538, 0x7A0D15, 0x7A162C, 0x7A1740, 0x7B091C, 0x7B1838, 0x7B1950, 0x7D0F68, 0x952114, 0x980E39,
     0x9A0F39, 0x9E241C, 0x9E2426, 0x9E242F, 0x9E2439, 0x9F233C, 0xB82346, 0xBC242E, 0xBD2439, 0xBE3C46, 0xC23712, 0xC2381E, 0xC2392C, 0xC23A41,
     0xC23B55, 0xC23C64, 0xC40F2E, 0x17C3F45, 0x17D4005},
};
constexpr int kEndCounts[kWeapons] = {43, 30, 124, 37, 57, 32, 21, 28, 49, 33, 47};

consteval bool EndsAreInOrder() {                        // sorted, and only attacks that are listed
    for (int kind = 0; kind < kWeapons; ++kind)
        for (int i = 0; i < 124; ++i) {
            const u32 end = kEnds[kind][i];
            const bool wrong = (i && end <= kEnds[kind][i - 1]) || !MostHits(kind, static_cast<int>(end >> 8 & 0xFF));
            if (i < kEndCounts[kind] ? wrong : end != 0) return false;
        }
    return true;
}
static_assert(EndsAreInOrder());

// The first end behind the given frame. 0 = not known: another motion, or the frame is behind every end.
float HitEnd(int kind, u32 motion, int attack, float frame) {
    if (static_cast<unsigned>(kind) >= kWeapons || motion >> 12 != 0xC || static_cast<unsigned>(attack) >= 256) return 0;
    const u32 key = (motion & 0xFFF) << 16 | static_cast<u32>(attack) << 8;
    const u32* const end = kEnds[kind] + kEndCounts[kind];
    for (const u32* e = std::lower_bound(kEnds[kind], end, key); e < end && (*e & ~0xFFu) == key; ++e) {
        const float at = static_cast<float>(*e & 0xFF);
        if (at > frame) return at;
    }
    return 0;
}

// ---------- the game's code: the same places as the SharpPluginLoader version looks for ----------
struct Place {
    const char* name;
    u64 function;                                        // from the start of the exe
    const char* bytes;                                   // at its start. ?? = any
    int cut = 0;                                         // of a hook, see lwy_hook.h
};
constexpr Place kChoose = {"the choice of the hits", 0x12DEF10,
    "4C 8B DC 55 53 49 8D AB C8 F9 FF FF 48 81 EC 28 07 00 00 48 8B 81 A8 01 00 00 48 8B D9", 5};
constexpr Place kPower = {"the power of a hit", 0x1F66DD0,
    "48 8B C4 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 68 98 48 81 EC 28 01 00 00 48 8B BA B8 00 00 00", 7};
constexpr Place kAnswer = {"the answer to a hit", 0x1F62A20,
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 49 8B F8 48 8B F2 48 8B D9 45 84 C9 74 05 E8 ?? ?? ?? ?? 48 8B 46 08", 5};
constexpr Place kStop = {"the hit stop", 0x2035720,
    "48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 4C 8B F2 48 8B F9 48 8B D1 41 8B F0 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 84 C0", 5};
// the Switch Axe's own work for one hit: the amped gauge and the bursts. Runs just before the power is worked out
constexpr Place kAxeHit = {"the Switch Axe's part of a hit", 0x21316D0,
    "4C 8B DC 49 89 53 10 55 53 49 8D 6B 88 48 81 EC 68 01 00 00 48 8B 81 B0 09 00 00", 7};
// the Charge Blade's own messages; for a hit: the phial charge and the phial bursts. First it calls the part that all weapons share
constexpr Place kBladeMessage = {"the Charge Blade's part of a hit", 0x2134C00,
    "48 89 5C 24 18 57 48 83 EC 20 48 8B FA 48 8B D9 E8 ?? ?? ?? ?? 48 8B 07", 5};
constexpr Place kSharedMessage = {"the part of a hit that all weapons share", 0x210FD60,
    "48 89 5C 24 08 57 48 83 EC 40 48 8B 02 48 8B D9 48 8B CA 48 8B FA FF 50 08 83 C0 FA"};
// takes one attack number out of a target's history. Called by this mod, not hooked
constexpr Place kForget = {"the removal of a number from the history", 0x12D7900,
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 41 56 48 83 EC 20 8B EA 48 89 7C 24 30 48 8D 99 40 0A 00 00"};
// puts a unit into a place that follows it: the place gets empty by itself when the unit goes. Called by this mod, not hooked
constexpr Place kFollow = {"the note of a unit in a contact", 0x2229160,
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 80 79 2C 00 49 8B F8 48 8B F2 48 8B D9"};
constexpr u64 kFollowers = 0x51C3BE8;                    // what that function works with (exe+0x2229230 gives this address)
constexpr u64 kSharedCall = 0x10;                        // where the Charge Blade's function calls the shared part
constexpr u64 kHitMessage = 0x3249CF8;                   // the method table of the message "your hit was taken" (number 7)
constexpr u64 kMessageHit = 0x10;                        // the hit in that message

bool SameCode(const Place& place) {
    u64 at = Exe() + place.function;
    bool same = true;
    for (const char* p = place.bytes; *p && same; ++at, p += p[2] ? 3 : 2) {
        u8 now;
        same = Read(at, now) && (*p == '?' || now == std::strtoul(p, nullptr, 16));
    }
    if (!same)
        Log("%s: the game's code at exe+0x%llX is not as expected, probably changed by another mod", place.name,
            static_cast<unsigned long long>(place.function));
    return same;
}

// The Charge Blade's function must call the shared part where it is expected, and the message table must be the one of message 7: its second
// method is "mov eax, 7; ret".
bool KnowsHitMessage() {
    const u64 call = Exe() + kBladeMessage.function + kSharedCall;
    u8 op, code[6];
    i32 distance;
    u64 number;
    constexpr u8 kSeven[] = {0xB8, 7, 0, 0, 0, 0xC3};
    if (Read(call, op) && op == 0xE8 && Read(call + 1, distance) &&
        call + 5 + static_cast<u64>(std::int64_t{distance}) == Exe() + kSharedMessage.function &&
        Read(Exe() + kHitMessage + 8, number) && Read(number, code) && !std::memcmp(code, kSeven, sizeof code))
        return true;
    Log("the messages of the Charge Blade are not as expected");
    return false;
}

// ---------- the game's data ----------
constexpr u64 kUnitFlags = 0x60, kUnitCollision = 0x6A8;
constexpr u32 kMonster = 1u << 1;
// the hunter
constexpr u64 kActionNow = addr::Hunter::kActions + addr::Actions::kCurrent;
constexpr u64 kStopPhase = 0xB2E0, kStopSpeed = 0xB2F8, kStopTime = 0xB310;          // phase: -1 = no hit stop, 0 = it holds, 1 and 2 = it ends
// How fast the motion runs stands in the slots of the layer. The game writes one speed into all four of them (exe+0x1C016E0), just before the motion
// goes on and before the hits are chosen. A mod that holds the speed of the motion puts its own over the first one only.
constexpr u64 kNextSlotSpeed = addr::AnimLayer::kSpeed + addr::AnimLayer::kSlotSize;
// the weapon
constexpr u64 kSecondBlade = 0x2350;                     // Dual Blades only: the other blade, a unit of its own
constexpr u64 kGlaiveMakesObject = 0x2418;               // Insect Glaive: while this byte is set, every hit makes an object at the monster
// the target's collision component, its contacts, and its history, which has the same layout
constexpr u64 kOwnerUnit = 0x1A8, kContacts = 0x17F0, kContactSize = 0x70, kContactCount = 0x4FF0, kHistory = 0x9F0;
constexpr int kMaxContacts = 0x80, kHistorySlots = 32;
constexpr u64 kAttackNode = 0x08, kTargetNode = 0x10, kAttackUnit = 0x28, kNumber = 0x50, kTimer = 0x54, kTimerRuns = 0x6C;
constexpr u64 kNodeGroup = 0x98, kGroupNumber = 0x38, kGroupKept = 0x3A, kNodeInfo = 0xA0, kNodeAttack = 0xA8, kInfoFlags = 0x34, kInfoPart = 0x60;
constexpr u32 kOddNode = 0x2020;                         // nodes with one of these bits are chosen by other rules
// an attack, and its copy for one hit
constexpr u64 kAttackIndex = 0x08, kRaw = 0x20, kElementKind = 0x38, kElement = 0x44, kStatus = 0x50, kStatusEnd = 0x70, kOwnRepeat = 0xE0;
constexpr u64 kDragonSeal = 0x168, kMount = 0x1D8, kNoSharpness = 0x250;
constexpr u64 kGauge = 0x260;                            // what the hit gives to the gauge of the Long Sword and of the Dual Blades
constexpr u64 kStopSeconds = 0x1E0 + 0x10, kGoodStopSeconds = 0x200 + 0x10;          // the hit stop, and the one of very good hits
// one hit
constexpr u64 kHitNode = 0x38, kHitCount = 0xAC, kHitAttack = 0xB8;
// the attack files of a weapon, from its collision component
constexpr u64 kFiles = 0xD0, kFilePath = 0x0C, kFileAttacks = 0xB8, kAttackCount = 0xB8, kAttackList = 0xC8;

template <class T> T Get(u64 address) {                  // 0 when it cannot be read
    T v;
    return Read(address, v) ? v : T{};
}
template <class T> T Peek(const std::atomic<T>& value) { return value.load(std::memory_order_relaxed); }
// Set while the log ends: it was switched off just now, but what was noted until then and the summary are still written.
std::atomic<bool> gLogEnds{false};
bool LogOn() { return Peek(gDetail) || Peek(gLogEnds); }

bool FrameOf(u64 hunter, float& frame) {                 // of the running motion. false = it cannot be read
    u64 layer;
    frame = 0;
    return Read(hunter + addr::Hunter::kAnimLayer, layer) && Read(layer + addr::AnimLayer::kFrame, frame) && std::isfinite(frame);
}

// How fast the motion runs, 0 when that is not known. The same as the hunter's own number unless another mod changes it.
float MotionSpeed(u64 hunter) {
    u64 layer;
    float speed;
    return Read(hunter + addr::Hunter::kAnimLayer, layer) && Read(layer + addr::AnimLayer::kSpeed, speed) && speed >= 0 && speed <= 20 ? speed : 0;
}

// True while another mod holds the speed of the motion. In a hit stop the game lets the timers of the blade's numbers in the history stand still
// (exe+0x1F5F47F, 0x12DD5E7), because the blade stands still with them. A motion that is held runs on, so there the number would only leave the
// history when the blade is long past the monster.
bool SpeedIsHeld(u64 hunter) {
    const float speed = MotionSpeed(hunter);
    return speed >= 0.5f && !(std::fabs(speed - Get<float>(Get<u64>(hunter + addr::Hunter::kAnimLayer) + kNextSlotSpeed)) <= 0.001f);
}

// ---------- what the hooks read: written in the game's thread ----------
struct Held {                                            // the weapon in the hand of the own hunter
    u64 weapon = 0, second = 0;                          // second: the other one of the Dual Blades
    int kind = -1;
    bool operator==(const Held&) const = default;
    bool Blade(u64 unit) const { return unit && (unit == weapon || unit == second); }
};
struct Live {
    u64 hunter = 0;                                      // 0 = none
    Held held;                                           // weapon 0 = none, or Bow or Bowgun
    Options o;
};
SRWLOCK gLiveLock = SRWLOCK_INIT;
Live gLive;                                              // the game's thread reads it without the lock
std::atomic<bool> gReady{false}, gEnabled{false};        // gReady: false before start() and after stop()
std::atomic<bool> gHolds{false};                         // there is a hunter with a weapon this mod works with
std::atomic<bool> gAxeHooked{false}, gBladeHooked{false};
std::atomic<ULONGLONG> gBeat{0};                         // the last tick
std::atomic<ULONGLONG> gStoppedAt{0};                    // when stop() came
std::atomic<int> gTicks{0};                              // the number of the frame
constexpr ULONGLONG kStoppedMs = 1500;                   // without a tick for this long the hooks do nothing

// The age of a swing is measured with this clock and not with the clock on the wall: it stands still while the game or the hunter's motion does (a
// long freeze, the pause). Otherwise a swing would be forgotten in the middle and start again with a full hit.
std::atomic<long long> gPlayMs{0};

Live LiveNow() {
    AcquireSRWLockShared(&gLiveLock);
    const Live live = gLive;
    ReleaseSRWLockShared(&gLiveLock);
    return live;
}

template <class F> void ChangeLive(F change) {           // the game's thread
    AcquireSRWLockExclusive(&gLiveLock);
    change(gLive);
    ReleaseSRWLockExclusive(&gLiveLock);
    gHolds.store(gLive.hunter && gLive.held.weapon, std::memory_order_release);
}

bool Fresh() {
    if (!gReady.load(std::memory_order_acquire) || !Peek(gEnabled)) return false;
    const ULONGLONG beat = gBeat.load(std::memory_order_acquire);         // before the clock: a tick may come in between
    return GetTickCount64() - beat < kStoppedMs;
}

// ---------- weapons that stay as in the game ----------
std::atomic<bool> gLanceTaken{false};                    // Lance Pierce and Flurry came later
std::atomic<bool> gSwordFile{false};                     // a changed attack file for the Sword & Shield is installed
std::atomic<int> gSwordRepeats{0};                       // the loaded attacks: 0 = not looked yet, 1 = they repeat by themselves, 2 = they do not

enum class Block { None, Lance, Sword, SwordUnknown, Axe, Blade };
Block Blocked(int kind) {
    switch (kind) {
    case kLance: return Peek(gLanceTaken) ? Block::Lance : Block::None;
    case kSword: return Peek(gSwordRepeats) == 1 ? Block::Sword : Peek(gSwordRepeats) == 0 && Peek(gSwordFile) ? Block::SwordUnknown : Block::None;
    case kSwitchAxe: return Peek(gAxeHooked) ? Block::None : Block::Axe;
    case kChargeBlade: return Peek(gBladeHooked) ? Block::None : Block::Blade;
    default: return Block::None;
    }
}
const char* BlockedText(int kind) {                      // for the log
    switch (Blocked(kind)) {
    case Block::Lance: return "LancePierceFlurry is loaded";
    case Block::Sword: return "another mod's attack file already makes it hit several times";
    case Block::SwordUnknown: return "another mod's attack file is installed";
    case Block::Axe: case Block::Blade: return "the code for its gauge and bursts was not found";
    default: return nullptr;
    }
}
// How often a swing of this weapon may hit now.
int LimitNow(int kind, const Options& o) { return Blocked(kind) != Block::None ? 1 : o.hits[kind]; }

// The gauges of a weapon that a hit can fill: "main" is the gauge, a and b are other counters of the same weapon.
struct Gauges { float main = 0; int a = 0, b = 0; };

Gauges GaugesOf(const Held& held) {
    const u64 w = held.weapon;
    switch (held.kind) {
    case 0: return {0, Get<i32>(w + 0x23D0), 0};                                                          // hits of the clinging attack
    case kDualBlades: return {Get<float>(w + 0x236C), Get<i32>(w + 0x23F4), 0};                           // demon gauge; hits of action 0x7E
    case kLongSword: return {Get<float>(w + 0x2368), Get<i32>(w + 0x2370), Get<i32>(w + 0x2D64)};         // spirit gauge, color, delayed strikes
    case kSwitchAxe: {                                   // amped gauge, its two states, waiting bursts
        int bursts = 0;
        for (unsigned i = 0; i < 4; ++i) {
            u64 burst;
            if (Read(w + 0x23B0 + i * 0x60, burst) && (Get<u8>(burst + addr::Unit::kState) & 0xE)) ++bursts;
        }
        return {Get<float>(w + 0x2360), Get<u8>(w + 0x235C) | Get<u8>(w + 0x235E) << 1, bursts};
    }
    case kChargeBlade: return {Get<float>(w + 0x2370), Get<i32>(w + 0x236C), Get<i32>(w + 0x238C)};       // phial charge, which burst, countdown
    default: return {};
    }
}

// For Switch Axe and Charge Blade: the weapon's own part of a hit ran between the two looks.
bool Rose(int kind, const Gauges& before, const Gauges& after) {
    return after.main > before.main + 0.001f || (kind == kSwitchAxe ? after.b > before.b : after.b < before.b);
}

// ---------- one swing on one target ----------
// why a hit of the blade stays as in the game
enum class Why : u8 { None, NotListed, OwnRepeat, OddNode, Action, MoveLimit, Setting, SharedNumber };
constexpr const char* kWhyNames[] = {"None", "NotListed", "OwnRepeat", "OddNode", "Action", "MoveLimit", "Setting", "SharedNumber"};

struct Swing {
    static constexpr int kMostParts = 8, kMostNoted = 6;
    u64 target;
    long long tick;
    u64 used;                                            // a running number: the smallest one makes room; 0 = free
    int id;                                              // the attack number
    u64 unit, node;
    int hits, limit, ignored, partCount;
    float frame, next;                                   // motion frame of the last hit, and the earliest one for the next
    int part[kMostParts], times[kMostParts];
    int mate;                                            // Dual Blades: the number of the other blade in the same blow, 0 = none
    int plannedAt;                                       // the frame in which a later hit is being made
    int stopKey;                                         // swings with the same key share the time for hit stops
    float stopSpent;
    int kind, set, action, attack;                       // which move it is
    u32 motion;
    float first, windowEnd;                              // motion frame of the first contact, and where the hit of the attack ends (0 = not known)
    bool leave;
    Why why;
    // only for the log
    bool written;
    float last;                                          // motion frame of the last contact
    int pictures, mostParts, gameCount, made, threads;
    int mateLater;                                       // Dual Blades: the later hits of the other blade in the same blow
    float speed, pictureSeconds;                         // the largest ones seen: how fast the hunter's motion runs, and how long a picture lasts
    u32 nodeFlags;
    int group, groupKept;
    DWORD thread[3];
    float hitFrame[kMostNoted], stopTime[kMostNoted], stopSpeed[kMostNoted], raw[kMostNoted], rawNow[kMostNoted];
    int answer[kMostNoted];
    Gauges before, after;
    float gaugeFirst, gaugeLater;                        // what the first hit and the later hits gave
};
constexpr int kNoFrame = static_cast<int>(0x80000000u);

// ---------- a weapon that stops itself ----------
enum class Reason { None, SharedNumber, TwoAtOnce, Elsewhere, TooMany, Threads, PartRan, GaugeFilled };
struct Stopped {
    int kind = 0;
    Reason why = Reason::None;
    unsigned a = 0, b = 0;                               // numbers for the text
    Gauges before = {}, after = {};
};
std::atomic<Reason> gOff[kWeapons];                      // this weapon stays as in the game until the next quest
std::atomic<int> gNotInside[kWeapons];
std::atomic<DWORD> gThreadOf[kWeapons];

// ---------- notes of the hooks for the log: the next tick writes them ----------
struct HitNote {
    int kind = 0, attack = 0, number = 0, gameCount = 0;
    bool second = false;
    u32 motion = 0;
    float frame = 0, raw = 0, rawNow = 0, element = 0, mount = 0, gauge = 0;
    DWORD thread = 0;
    bool leave = false;
    Why why = Why::None;
};
struct SharedNote { int kind, set, action, id, attack[2], group[2], kept[2]; u32 motion; };
struct Note {
    enum Kind { Hit, NotTaken, SameNumber, SwingOver, WeaponStopped } kind = Hit;
    HitNote hit = {};                                    // NotTaken: kind and attack; "number" is the attack number
    SharedNote same = {};
    Swing swing = {};
    Stopped stopped = {};
};
enum Count { NoBounce, PartLeftOut, NotWritten, StopsShortened, kCounts };       // in the order of their names
constexpr const char* kCountNames[] = {"bounces of later hits left out", "later hits without the weapon's own part",
                                       "numbers of a hit that could not be written", "shorter hit stops"};
static_assert(std::size(kCountNames) == kCounts);
std::atomic<int> gCounts[kCounts];
SRWLOCK gNotesLock = SRWLOCK_INIT;                       // for the next three. Nothing else is locked or called while it is held
Note gNotes[160];
int gNoteCount, gNotesLost;
constexpr int kKeptForStops = 24;                        // the last places are only for WeaponStopped, which is always told

void Add(Count what) {
    if (LogOn()) gCounts[what].fetch_add(1, std::memory_order_relaxed);
}

void Keep(const Note& n) {
    const bool stopped = n.kind == Note::WeaponStopped;
    if (!stopped && !LogOn()) return;
    AcquireSRWLockExclusive(&gNotesLock);
    if (gNoteCount < static_cast<int>(std::size(gNotes)) - (stopped ? 0 : kKeptForStops)) gNotes[gNoteCount++] = n;
    else ++gNotesLost;
    ReleaseSRWLockExclusive(&gNotesLock);
}

void StopWeapon(const Stopped& s) {
    Reason was = Reason::None;
    std::atomic<Reason>& off = gOff[s.kind];
    // after a shared number the weapon is still measured; any other reason ends that as well
    if (!off.compare_exchange_strong(was, s.why) &&
        (was != Reason::SharedNumber || s.why == Reason::SharedNumber || !off.compare_exchange_strong(was, s.why))) return;
    Note n;
    n.kind = Note::WeaponStopped;
    n.stopped = s;
    Keep(n);
}

// ---------- which hits one swing makes ----------
// Dual Blades: each blade has a number of its own. Where both blades strike together, both hit once as in the game, and the later hits are shared:
// with 2 hits set, only one of the two blades hits a second time.
struct Pick {                                            // one attack in the list of contacts
    u64 node = 0;                                        // the live attack node
    u64 unit = 0;                                        // the blade
    int id = 0;                                          // the attack number
    int attack = -1;                                     // the entry in the weapon's attack file
    int hits = 0;                                        // of this swing on this target before now
    int ignored = 0;                                     // hits of this swing that this target did not take
    int limit = 1;
    float until = 0;                                     // the motion frame by which the last hit is planned; 0 = only the set gap counts
    bool leave = true;                                   // nothing is changed
    Why why = Why::None;
    bool opened = false;                                 // the number is to leave the history again with this frame
    int made = 0;                                        // set by the hook of the power: so many hits were made of it inside this call
    bool partLeftOut = false;                            // Switch Axe, Charge Blade: the weapon's own part of this hit was left out
    bool partSeen = false;                               // Charge Blade: the message for its own part came. Not every hit in the history has one
    bool hit = false;                                    // set after the call: the game has taken the hit
    bool refused = false;                                // set after the call: a hit was made, but the target did not take it
};
struct Picks {                                           // the hits that one call of the game's function may make: at most one per attack number
    static constexpr int kMost = 6;
    int count = 0;
    bool foreign = false;                                // other attacks are in the same list
    bool shared = false;                                 // two shapes have the same attack number
    u64 sharedNode[2] = {};
    int sharedId = 0;
    Pick at[kMost];

    int Find(u64 node) const {
        for (int i = 0; i < count; ++i) if (at[i].node == node) return i;
        return -1;
    }
    bool Has(u64 node, int id) const {
        for (int i = 0; i < count; ++i) if (at[i].node == node && at[i].id == id) return true;
        return false;
    }
    void Share(u64 a, u64 b, int id) {
        shared = true;
        sharedNode[0] = a;
        sharedNode[1] = b;
        sharedId = id;
    }
};
struct Rules { int limit; float gap; bool measure, atOnce = false; };              // measure: the log is on. atOnce: a later hit does not wait

constexpr int kPlaces = 48;
constexpr long long kForgetMs = 3000, kWrittenAfterMs = 1500, kLongAgo = -1000000;             // of gPlayMs
SRWLOCK gSwingLock = SRWLOCK_INIT;                       // for the next two. No function of the game is called while it is held
Swing gSwings[kPlaces];
u64 gUses;
std::atomic<int> gNoStop{-1};                            // the last frame in which no hit stop held the hunter when the blade touched something
std::atomic<long long> gOpen{kLongAgo};                  // when the last hit was made whose number can come again

struct SwingTurn {
    SwingTurn() { AcquireSRWLockExclusive(&gSwingLock); }
    ~SwingTurn() { ReleaseSRWLockExclusive(&gSwingLock); }
    SwingTurn(const SwingTurn&) = delete;
    SwingTurn& operator=(const SwingTurn&) = delete;
};

// While a number can still come again because of this mod, this mod must also end the swing. Without it the game would make one more hit, with
// full power.
bool Open(long long tick) { return tick - Peek(gOpen) < kForgetMs; }

// The list and the history belong to the target whose turn it is: the game's function reads and writes them right after this, on this thread.
template <class T> T& Direct(u64 address) { return *reinterpret_cast<T*>(address); }

u64 ContactsEnd(u64 target) {
    return target + kContacts + static_cast<unsigned>(std::clamp(Direct<int>(target + kContactCount), 0, kMaxContacts)) * kContactSize;
}

bool Mine(u64 contact, const Held& held, int& id, u64& node) {
    id = Direct<int>(contact + kNumber);
    node = Direct<u64>(contact + kAttackNode);
    return id != 0 && node != 0 && Direct<u64>(contact + kTargetNode) != 0 && held.Blade(Direct<u64>(contact + kAttackUnit));
}

bool Is(u64 contact, const Held& held, const Pick& p) {
    int id;
    u64 node;
    return Mine(contact, held, id, node) && id == p.id && node == p.node;
}

// The body part of the touched node. When it cannot be read the node itself stands for it.
int PartOf(u64 contact) {
    const u64 node = Direct<u64>(contact + kTargetNode);
    u64 info;
    int part;
    return Read(node + kNodeInfo, info) && Read(info + kInfoPart, part) ? part : static_cast<int>(static_cast<u32>(node >> 4) | 0x80000000u);
}

u64 InHistory(u64 target, int id) {                      // the place, 0 = it is not there
    u64 slot = target + kHistory;
    for (int i = 0; i < kHistorySlots; ++i, slot += kContactSize) if (Direct<int>(slot + kNumber) == id) return slot;
    return 0;
}

// from here to AfterHits, unless it says otherwise, inside of a SwingTurn
Swing* Find(u64 target, int id) {
    for (Swing& s : gSwings) if (s.used && s.target == target && s.id == id) return &s;
    return nullptr;
}

void Finish(Swing& s) {                                  // for the log: the swing is over
    if (s.written || !s.pictures) return;
    s.written = true;
    if (const Swing* mate = s.mate ? Find(s.target, s.mate) : nullptr) s.mateLater = std::max(0, mate->hits - 1);
    Note n;
    n.kind = Note::SwingOver;
    n.swing = s;
    Keep(n);
}

Swing& SwingOf(u64 target, int id, long long tick, bool& fresh) {
    Swing* s = Find(target, id);
    fresh = !s || tick - s->tick >= kForgetMs;
    if (fresh) {
        // the one that was used the longest time ago; never used = 0
        if (!s) s = std::min_element(gSwings, gSwings + kPlaces, [](const Swing& a, const Swing& b) { return a.used < b.used; });
        if (s->used) Finish(*s);
        *s = {};
        s->target = target;
        s->id = s->stopKey = id;
        s->plannedAt = kNoFrame;
        for (int& answer : s->answer) answer = -1;
    }
    s->tick = tick;
    s->used = ++gUses;
    return *s;
}

void Begin(Swing& s, const Held& held, const Pick& p, const Action& action, u32 motion, float frame) {
    s.unit = p.unit;
    s.node = p.node;
    s.kind = held.kind;
    s.set = action.set;
    s.action = action.id;
    s.motion = motion;
    s.attack = p.attack;
    s.limit = p.limit;
    s.leave = p.leave;
    s.why = p.why;
    s.first = frame;
    s.windowEnd = p.attack < 0 ? 0 : HitEnd(held.kind, motion, p.attack, frame);
    u64 info, group;
    if (Read(p.node + kNodeInfo, info)) s.nodeFlags = Get<u32>(info + kInfoFlags);
    if (Read(p.node + kNodeGroup, group)) {
        s.group = Get<std::int16_t>(group + kGroupNumber);
        s.groupKept = Get<u8>(group + kGroupKept);
    }
    for (const Swing& o : gSwings)
        if (&o != &s && o.used && o.id == s.id && s.tick - o.tick < kForgetMs) {
            s.stopKey = o.stopKey;
            break;
        }
    if (held.kind != kDualBlades || p.leave) return;
    // the other blade in the same blow: its hit is still open in the same motion
    for (Swing& o : gSwings) {
        if (&o == &s || !o.used || o.leave || o.target != s.target || o.unit == s.unit || o.mate || o.motion != motion || o.action != action.id ||
            o.set != action.set)
            continue;
        if (s.tick - o.tick >= kForgetMs || frame < o.first || (o.windowEnd > 0 ? frame >= o.windowEnd : frame > o.first + 4)) continue;
        o.mate = s.id;
        s.mate = o.id;
        s.stopKey = o.stopKey;
        break;
    }
}

int LaterHits(const Swing& s, int update) {              // of this blow until now, with those of the other blade
    int n = std::max(0, s.hits - 1);
    if (const Swing* mate = s.mate ? Find(s.target, s.mate) : nullptr) n += std::max(0, mate->hits - 1) + (mate->plannedAt == update ? 1 : 0);
    return n;
}

// Where the last hit is planned: two pictures before the hit of the attack ends, because a hit can only come with a picture and the pictures are
// not all of the same length. 0 when the end is not known.
float PlanUntil(u64 hunter, const Swing& s, float frame, float speed) {
    const float end = HitEnd(s.kind, Get<u32>(hunter + addr::Hunter::kMotion), s.attack, frame);
    if (end <= 0) return 0;
    float seconds = Get<float>(hunter + addr::Unit::kDeltaSec);
    if (!(seconds > 0 && seconds < 0.1f)) seconds = 1.0f / 60;
    return std::max(0.01f, end - 120.0f * speed * seconds);
}

// The same swing in another monster that still gets hits.
bool InStep(const Swing& other, const Swing& s, float frame, int limit, long long tick) {
    return other.used && other.id == s.id && other.target != s.target && other.hits > 0 && other.hits < limit && other.frame <= frame &&
           tick - other.tick < kForgetMs;
}

// On slow pictures a hit can only come a little too late. Counting from the planned frame keeps the average gap.
float NextAtGap(const Swing& s, float frame, float gap, long long tick) {
    if (s.hits > 0) return frame >= s.frame ? std::max(s.next + gap, frame + gap * 0.5f) : frame + gap;
    // The blade reaches several monsters one after the other: the new one joins the rhythm of the others, so that the later hits come in the same
    // frames and share their hit stops. The first gap is then between half and one and a half of the setting.
    for (const Swing& other : gSwings) {
        if (!other.used || other.id != s.id || other.target == s.target || !other.hits || other.frame > frame) continue;
        if (tick - other.tick >= kForgetMs) continue;
        return other.next + std::max(0.0f, std::ceil((frame + gap * 0.5f - other.next) / gap)) * gap;
    }
    return frame + gap;
}

// The earliest frame for the hit after the one that is made now. The set gap, or less when the hits would not fit.
float NextAfter(const Swing& s, const Pick& p, float frame, float gap, long long tick) {
    float next = NextAtGap(s, frame, gap, tick);
    const int left = p.limit - s.hits - 1;
    if (p.until <= 0 || left <= 0) return next;
    const float share = frame + std::max(0.01f, (p.until - frame) / static_cast<float>(left));       // never twice in one frame
    if (share < next) next = share;
    else if (!s.hits) return next;
    // several monsters: all of them are hit when the first one is due, so that they share their hit stops
    for (const Swing& other : gSwings)
        if (InStep(other, s, frame, p.limit, tick) && other.next > frame && other.next < next) next = other.next;
    return next;
}

int TimesHit(const Swing& s, int part) {
    for (int i = 0; i < s.partCount; ++i) if (s.part[i] == part) return s.times[i];
    return 0;
}

void Mark(Swing& s, int part) {
    int i = 0;
    while (i < s.partCount && s.part[i] != part) ++i;
    if (i == Swing::kMostParts) return;
    if (i == s.partCount) {
        s.part[s.partCount++] = part;
        s.times[i] = 0;
    }
    ++s.times[i];
}

void NoteContact(Swing& s, const Held& held, const Pick& p, u64 hunter, float frame, u64 first, u64 end) {
    // the largest ones, because a hit stop makes the speed small for a while
    const float speed = Get<float>(hunter + addr::Hunter::kSpeedProduct), seconds = Get<float>(hunter + addr::Unit::kDeltaSec);
    if (std::isfinite(speed)) s.speed = std::max(s.speed, speed);
    s.speed = std::max(s.speed, MotionSpeed(hunter));
    if (std::isfinite(seconds)) s.pictureSeconds = std::max(s.pictureSeconds, seconds);
    if (!s.pictures || frame != s.last) ++s.pictures;    // the pictures of a hit stop count as one
    s.last = frame;
    constexpr int kMost = 32;
    int parts[kMost], n = 0;
    for (u64 at = first; at < end && n < kMost; at += kContactSize) {
        if (!Is(at, held, p)) continue;
        const int part = PartOf(at);
        if (std::find(parts, parts + n, part) == parts + n) parts[n++] = part;
    }
    s.mostParts = std::max(s.mostParts, n);
}

// The next ones take the lock themselves.
bool HasHit(u64 target, int id, long long tick) {        // this swing already hit the target
    SwingTurn turn;
    const Swing* s = Find(target, id);
    return s && !s->leave && s->hits > 0 && tick - s->tick < kForgetMs;
}

// For a weapon that is not to hit several times any more: the swings that already hit do not hit again.
void Close(u64 target, const Held& held, long long tick) {
    const u64 end = ContactsEnd(target);
    for (u64 at = target + kContacts; at < end; at += kContactSize) {
        int id;
        u64 node;
        if (Mine(at, held, id, node) && HasHit(target, id, tick)) Direct<int>(at + kNumber) = 0;
    }
}

void ForgetSwings() {                                    // another hunter: nothing of the old swings counts any more
    SwingTurn turn;
    for (Swing& s : gSwings) {
        s.used = 0;
        s.written = true;
    }
}

void FinishSwings(long long tick, bool all) {            // for the log: the swings that are over (all = every one)
    SwingTurn turn;
    for (Swing& s : gSwings) if (s.used && !s.written && (all || tick - s.tick >= kWrittenAfterMs)) Finish(s);
}

// Which rules hold for the attack p. false = the game's own.
void Judge(Pick& p, u64 target, const Held& held, const Rules& rules, bool asInGame, bool open, long long tick) {
    u64 info, attack;
    u32 odd;
    u8 repeat;
    if (!Read(p.node + kNodeInfo, info) || !Read(info + kInfoFlags, odd) || !Read(p.node + kNodeAttack, attack)) return;
    if (!Read(attack + kAttackIndex, p.attack)) {
        p.attack = 0;                                    // as in the C# version, only for the log
        return;
    }
    if (!Read(attack + kOwnRepeat, repeat) || InHistory(target, p.id)) return;
    const int most = MostHits(held.kind, p.attack);
    if (odd & kOddNode) p.why = Why::OddNode;
    else if (repeat) p.why = Why::OwnRepeat;
    else if (!most) p.why = Why::NotListed;
    else {
        p.limit = asInGame ? 1 : std::min(most, rules.limit);
        p.why = asInGame ? Why::Action : p.limit < rules.limit ? Why::MoveLimit : p.limit == 1 ? Why::Setting : Why::None;
        // the limit became smaller in the middle of the swing: the swing is still steered to its end
        p.leave = p.limit <= 1 && !rules.measure && !(open && HasHit(target, p.id, tick));
    }
}

// Before the game's function. false when nothing here is to be changed or noted. target = the target's collision component.
bool BeforeHits(u64 target, u64 hunter, const Held& held, const Rules& rules, long long tick, int update, Picks& picks) {
    const bool open = Open(tick);
    if (rules.limit <= 1 && !rules.measure) {
        if (open) Close(target, held, tick);
        return false;
    }
    const u64 first = target + kContacts, end = ContactsEnd(target);
    bool any = false;
    for (u64 at = first; at < end && !any; at += kContactSize) any = held.Blade(Direct<u64>(at + kAttackUnit));
    int phase;
    if (!any || !Read(hunter + kStopPhase, phase)) return false;
    // A stop that began in this very frame came from another target of the same swing. As in the game, all hits of a frame share one stop; otherwise
    // every monster would wait for the stops of the others, one after another. Many stops of the heavy weapons only slow the swing down: the blade
    // goes on, so nothing has to wait for their end.
    // Another mod can hold the speed of the motion itself. Then the motion runs on through a hit stop, and the hunter's number for the speed does not
    // show it: waiting would miss the rest of the swing.
    const float runs = MotionSpeed(hunter);
    const bool holds = phase >= 0 && Get<float>(hunter + kStopSpeed) < 0.02f && runs < 0.5f;
    if (!holds) gNoStop.store(update, std::memory_order_relaxed);
    const bool stopped = holds && Peek(gNoStop) != update;
    u64 unit;
    u32 flags;
    i32 running[2];
    float frame;
    if (!Read(target + kOwnerUnit, unit) || !Read(unit + kUnitFlags, flags) || !(flags & kMonster)) return false;
    if (!Read(hunter + kActionNow, running) || !FrameOf(hunter, frame)) return false;
    const Action action{running[0], running[1]};
    const u32 motion = Get<u32>(hunter + addr::Hunter::kMotion);
    float speed = Get<float>(hunter + addr::Hunter::kSpeedProduct);
    if (!(speed >= 0.5f && speed <= 20)) speed = 1;      // a mod can make attacks 10 times as fast, on top of the game's own speeds
    speed = std::max(speed, runs);
    const bool asInGame = AsInGame(held.kind, action.set, action.id) || (held.kind == kInsectGlaive && Get<u8>(held.weapon + kGlaiveMakesObject));

    // the attacks in the list
    for (u64 at = first; at < end; at += kContactSize) {
        int id;
        u64 node;
        if (!Mine(at, held, id, node)) {
            picks.foreign |= Direct<int>(at + kNumber) != 0;
            continue;
        }
        if (picks.Has(node, id)) continue;
        for (int i = 0; i < picks.count; ++i) if (picks.at[i].id == id) picks.Share(picks.at[i].node, node, id);
        if (picks.count == Picks::kMost) continue;
        Pick p;
        p.node = node;
        p.id = id;
        p.unit = Direct<u64>(at + kAttackUnit);
        Judge(p, target, held, rules, asInGame, open, tick);
        picks.at[picks.count++] = p;
    }
    if (picks.shared) {                                  // how such numbers count is not known: everything stays as in the game
        if (open) Close(target, held, tick);
        return false;
    }

    bool changed = false;
    for (int i = 0; i < picks.count; ++i) {
        Pick& p = picks.at[i];
        if (p.leave && !rules.measure && !(open && HasHit(target, p.id, tick))) continue;
        changed = true;
        SwingTurn turn;
        bool fresh;
        Swing& s = SwingOf(target, p.id, tick, fresh);
        if (fresh) Begin(s, held, p, action, motion, frame);
        if (rules.measure) NoteContact(s, held, p, hunter, frame, first, end);
        if (s.node != p.node) {                          // the same number again, from another shape
            picks.Share(s.node, p.node, p.id);
            p.leave = true;
            p.why = s.why = Why::SharedNumber;
        }
        if (p.leave) {
            // in the game the first hit has closed this number; here it is open only because of this mod
            if (!s.leave && s.hits > 0) for (u64 at = first; at < end; at += kContactSize) if (Is(at, held, p)) Direct<int>(at + kNumber) = 0;
            continue;
        }
        p.hits = s.hits;
        p.ignored = s.ignored;
        s.limit = p.limit;
        p.until = PlanUntil(hunter, s, frame, speed);
        bool wait = false;
        if (s.hits > 0) {
            // Too soon, or the hit stop still holds the hunter. A frame number that went back means another motion: no reason to wait.
            wait = (!rules.atOnce && (stopped || (frame >= s.frame && frame < s.next))) || s.hits >= p.limit || LaterHits(s, update) >= p.limit - 1;
            if (!wait) s.plannedAt = update;
        }
        int fewest = 0x7FFFFFFF;                         // the parts hit least often are allowed: first the new ones
        if (!wait) for (u64 at = first; at < end; at += kContactSize) if (Is(at, held, p)) fewest = std::min(fewest, TimesHit(s, PartOf(at)));
        const bool last = s.hits + 1 >= p.limit && !rules.measure;
        for (u64 at = first; at < end; at += kContactSize) {
            if (!Is(at, held, p)) continue;
            if (wait || TimesHit(s, PartOf(at)) != fewest) {
                Direct<int>(at + kNumber) = 0;           // the game skips it
            } else if (!last) {
                gOpen.store(tick, std::memory_order_relaxed);
                Direct<float>(at + kTimer) = 0.05f;      // in 1/60 s: over with this frame
                Direct<u8>(at + kTimerRuns) = 1;
                p.opened = true;
            }
        }
    }
    return changed;
}

// After the game's function: which contacts became hits? true when there was one of the ones that this mod steers.
bool AfterHits(u64 target, u64 hunter, float gap, long long tick, Picks& picks) {
    bool any = false;
    float frame;
    FrameOf(hunter, frame);
    for (int i = 0; i < picks.count; ++i) {
        Pick& p = picks.at[i];
        const u64 slot = InHistory(target, p.id);
        if (!slot) {                                     // not taken by the target: it may come again, as in the game
            p.refused = p.made > 0;
            if (!p.refused) continue;
            SwingTurn turn;
            if (Swing* s = Find(target, p.id)) {
                ++s->ignored;
                s->plannedAt = kNoFrame;
            }
            continue;
        }
        if (p.leave) continue;
        any = p.hit = true;
        SwingTurn turn;
        bool fresh;
        Swing& s = SwingOf(target, p.id, tick, fresh);
        Mark(s, PartOf(slot));
        s.next = NextAfter(s, p, frame, gap, tick);
        ++s.hits;
        s.frame = frame;
        s.plannedAt = kNoFrame;
        if (p.until > 0 && s.hits < p.limit)             // the monsters that would be hit later than this one are hit together with it
            for (Swing& other : gSwings) if (InStep(other, s, s.frame, p.limit, tick) && other.next > s.next) other.next = s.next;
    }
    return any;
}

// How long the hit stop of a later hit may be. want = its own length, running = what is left of a stop that already holds, total = the time for all
// later hits of one swing. 0 = none, the running one goes on.
float AllowStop(u64 target, int id, float want, float running, float total) {
    SwingTurn turn;
    Swing* const s = Find(target, id);
    if (!s) return 0;
    float spent = 0;
    for (const Swing& o : gSwings) if (o.used && o.stopKey == s->stopKey && std::llabs(s->tick - o.tick) < kForgetMs) spent += o.stopSpent;
    const float length = std::min(want, running + std::max(0.0f, total - spent));
    if (!(length > running + 0.004f)) return 0;
    s->stopSpent += length - running;
    return length;
}

// for the log: changes the swing, when it is still there. number = 1 for its first hit
template <class F> void NoteInSwing(u64 target, int id, F note) {
    if (!LogOn()) return;
    SwingTurn turn;
    if (Swing* s = Find(target, id)) note(*s);
}
bool Noted(int number) { return number >= 1 && number <= Swing::kMostNoted; }

void NoteGauges(u64 target, const Picks& picks, const Gauges& before, const Gauges& after) {
    for (int i = 0; i < picks.count; ++i) {
        const Pick& p = picks.at[i];
        if (!p.made) continue;
        SwingTurn turn;
        Swing* const s = Find(target, p.id);
        if (!s) continue;
        if (s->leave ? s->made <= 1 : !p.hits) {
            s->before = before;
            s->gaugeFirst += after.main - before.main;
        } else {
            s->gaugeLater += after.main - before.main;
        }
        s->after = after;
        return;                                          // one call, one change of the gauge: it is written down once
    }
}

// ---------- the hooks (any thread of the game) ----------
// The others run inside the first one, on the same thread. This note tells them which hit of the swing it is; without it they change nothing. They
// decide with the note and not with the settings of the moment, so that switching off cannot leave a later hit with full power.
struct Inside {
    bool on = false;
    u64 target = 0, hunter = 0;
    Held held;
    Picks picks;
};
thread_local Inside tIn;

using ChooseFn = u64 (*)(u64 target);
using PowerFn = u64 (*)(u64 hunter, u64 hit, u64 kind);
using AnswerFn = u64 (*)(u64 hunter, u64 hit, u64 answer, u64 sharpness);
using StopFn = u64 (*)(u64 hunter, u64 hit, int answer);
using WeaponFn = u64 (*)(u64 weapon, u64 hitOrMessage);
ChooseFn gChoose;
PowerFn gPower;
AnswerFn gAnswer;
StopFn gStop;
WeaponFn gAxeHit, gBladeMessage;
void (*gForget)(u64 target, int number);                 // null when it was not found: then everything is as without it
void (*gFollow)(u64 followers, u64 unit, u64 place);     // null like that one: then such moves hit once, as in the game

// 1 for the first hit of a swing, 2 for the second ...; 0 = not one that this mod steers. at = its place in the note, -1 = not the blade
int NumberOf(u64 hit, int& at) {
    at = -1;
    u64 node;
    if (!tIn.on || !Read(hit + kHitNode, node)) return 0;
    at = tIn.picks.Find(node);
    return at < 0 || tIn.picks.at[at].leave ? 0 : tIn.picks.at[at].hits + 1;
}

SharedNote NoteOfShared(u64 hunter, const Held& held, const Picks& picks) {
    SharedNote n = {};
    n.kind = held.kind;
    n.set = Get<i32>(hunter + kActionNow);
    n.action = Get<i32>(hunter + kActionNow + 4);
    n.motion = Get<u32>(hunter + addr::Hunter::kMotion);
    n.id = picks.sharedId;
    for (int i = 0; i < 2; ++i) {
        const u64 node = picks.sharedNode[i];
        u64 attack, group;
        if (!Read(node + kNodeAttack, attack) || !Read(attack + kAttackIndex, n.attack[i])) n.attack[i] = -1;
        if (!Read(node + kNodeGroup, group)) continue;
        n.group[i] = Get<std::int16_t>(group + kGroupNumber);
        n.kept[i] = Get<u8>(group + kGroupKept);
    }
    return n;
}

// Counts what the game made of the list, and looks whether everything went as it should.
void LookAfterHits(u64 target, const Held& held, const Picks& picks, bool hit, const Gauges& before) {
    const int kind = held.kind;
    const bool ownPart = kind == kSwitchAxe || kind == kChargeBlade;
    bool made = false, later = false, first = picks.foreign, leftOut = true;
    for (int i = 0; i < picks.count; ++i) {
        const Pick& p = picks.at[i];
        made |= p.made > 0;
        if (p.made > 0 && (p.leave || !p.hits)) first = true;
        if (p.refused && !p.ignored) {                   // once per swing
            Note n;
            n.kind = Note::NotTaken;
            n.hit = {.kind = kind, .attack = p.attack, .number = p.id};
            Keep(n);
        }
        if (p.leave) continue;
        if (p.made > 1) StopWeapon({.kind = kind, .why = Reason::TwoAtOnce});
        // Without the hook of the power inside this call the later hits would have full power and could bounce.
        if (p.hit && !p.made && gNotInside[kind].fetch_add(1) + 1 >= 3) StopWeapon({.kind = kind, .why = Reason::Elsewhere});
        if (!p.made || !p.hits) continue;
        later = true;
        // The Switch Axe's part comes before the target answers. The Charge Blade's comes only after the answer 0: a target can also answer 2 (a
        // small monster under a charm), and then the number stays in the history without that message.
        if (p.hit && (kind != kChargeBlade || p.partSeen)) leftOut &= p.partLeftOut;
    }
    if (!made) return;
    if (hit) {
        const DWORD thread = GetCurrentThreadId();
        DWORD was = 0;
        if (!gThreadOf[kind].compare_exchange_strong(was, thread) && was != thread)
            StopWeapon({.kind = kind, .why = Reason::Threads, .a = was, .b = thread});
    }
    if (!LogOn() && !(later && ownPart)) return;
    const Gauges after = GaugesOf(held);
    if (later && ownPart) {
        if (!leftOut) StopWeapon({.kind = kind, .why = Reason::PartRan});
        else if (!first && Rose(kind, before, after)) StopWeapon({.kind = kind, .why = Reason::GaugeFilled, .before = before, .after = after});
    }
    if (LogOn()) NoteGauges(target, picks, before, after);
}

// The contacts of the own blade in a move that ends with its first hit, for the same frame only. The game's function empties the list.
struct Touches {
    static constexpr int kMost = 32;
    int count = 0;
    u8 at[kMost][kContactSize];

    void Take(u64 target, const Held& held) {
        const u64 end = ContactsEnd(target);
        for (u64 from = target + kContacts; from < end && count < kMost; from += kContactSize) {
            int id;
            u64 node;
            if (Mine(from, held, id, node)) std::memcpy(at[count++], reinterpret_cast<const void*>(from), kContactSize);
        }
    }
    // Copies the same fields as the game does from one history to another (exe+0x12DD9F0). The unit is not copied but noted: its place also holds
    // the links to the other places of that unit.
    void PutBack(u64 target) {
        for (int i = 0; i < count; ++i) {
            const u64 to = target + kContacts + static_cast<unsigned>(i) * kContactSize;
            for (const auto [from, size] : {std::pair{0x08, 0x20}, {0x40, 0x1C}, {0x60, 0x0D}})
                std::memcpy(reinterpret_cast<void*>(to + static_cast<unsigned>(from)), at[i] + from, static_cast<std::size_t>(size));
            u64 unit;
            std::memcpy(&unit, at[i] + kAttackUnit, sizeof unit);
            gFollow(Exe() + kFollowers, unit, to + kAttackUnit);
        }
        Direct<int>(target + kContactCount) = count;
    }
};

// One run of the game's function with the hits of this mod. more: the swing has hit and is to hit again.
u64 Choose(u64 target, const Live& live, const Rules& rules, long long now, bool& more) {
    const u64 hunter = live.hunter;
    const Held& held = live.held;
    Picks picks;
    more = false;
    const bool ours = BeforeHits(target, hunter, held, rules, now, Peek(gTicks), picks);
    if (picks.shared) {
        Note n;
        n.kind = Note::SameNumber;
        if (rules.measure) n.same = NoteOfShared(hunter, held, picks);
        Keep(n);
        StopWeapon({.kind = held.kind, .why = Reason::SharedNumber});
    }
    if (!ours) return gChoose(target);
    const Gauges before = GaugesOf(held);

    tIn = {.on = true, .target = target, .hunter = hunter, .held = held, .picks = picks};
    const u64 result = gChoose(target);
    picks = tIn.picks;
    tIn.on = false;

    const bool hit = AfterHits(target, hunter, rules.gap, Peek(gPlayMs), picks);
    if (hit && gForget && (rules.atOnce || SpeedIsHeld(hunter)))
        for (int i = 0; i < picks.count; ++i) {
            const Pick& p = picks.at[i];
            if (!p.hit || !p.opened) continue;
            gForget(target, p.id);
            more |= p.hits + 1 < p.limit;
        }
    LookAfterHits(target, held, picks, hit, before);
    return result;
}

u64 OnChoose(u64 target) {
    if (!target || tIn.on || !gHolds.load(std::memory_order_acquire)) return gChoose(target);
    const Live live = LiveNow();
    const u64 hunter = live.hunter;
    const Held& held = live.held;
    if (!hunter || !held.weapon) return gChoose(target);

    const Reason off = gOff[held.kind].load();
    const bool log = LogOn();
    long long now = Peek(gPlayMs);
    if (!gReady.load(std::memory_order_acquire)) {       // stopped: only the swings that this mod began are still ended, for the last 3 seconds
        now += static_cast<long long>(GetTickCount64() - Peek(gStoppedAt));             // no tick moves the clock any more
        if (!Open(now)) gHolds.store(false, std::memory_order_release);
    }
    // after a shared number the other attacks of the weapon are still measured for the log, with one hit as in the game
    if (!Fresh() || (off != Reason::None && !(log && off == Reason::SharedNumber))) {
        if (Open(now)) Close(target, held, now);
        return gChoose(target);
    }
    Rules rules = {off == Reason::None ? LimitNow(held.kind, live.o) : 1, live.o.gap, log};
    i32 running[2];
    rules.atOnce = rules.limit > 1 && gForget && gFollow && Read(hunter + kActionNow, running) && EndsWithHit(held.kind, running[0], running[1]);
    bool more;
    if (!rules.atOnce) return Choose(target, live, rules, now, more);
    Touches touches;
    touches.Take(target, held);
    const u64 result = Choose(target, live, rules, now, more);
    for (int i = 1; i < rules.limit && more && gOff[held.kind].load() == Reason::None; ++i) {
        touches.PutBack(target);
        Choose(target, live, rules, now, more);
    }
    return result;
}

bool Multiply(u64 at, float factor) {
    float v;
    if (factor == 1 || !Read(at, v) || v == 0 || !std::isfinite(v)) return true;
    return Write(at, v * factor);
}

void ChangePower(u64 hunter, u64 hit) {
    int at;
    const int nth = NumberOf(hit, at);
    if (at < 0) return;                                  // not the blade: a shell, the kinsect, a shield
    Pick& p = tIn.picks.at[at];
    const Held& held = tIn.held;
    ++p.made;
    const int count = Get<i32>(hit + kHitCount);
    // the game's number also counts the hits that the target did not take
    if (const int is = std::max(count - p.ignored, nth); nth > 0 && is > p.limit)
        StopWeapon({.kind = held.kind, .why = Reason::TooMany, .a = static_cast<unsigned>(is), .b = static_cast<unsigned>(p.limit)});
    u64 copy;
    float raw;
    if (!Read(hit + kHitAttack, copy) || !Read(copy + kRaw, raw)) return;
    if (nth > 1) {
        const float power = LiveNow().o.power;
        bool ok = Multiply(copy + kRaw, power);
        ok &= Multiply(copy + kElement, power);
        ok &= Multiply(copy + kMount, power);
        for (u64 o = kStatus; o < kStatusEnd; o += 4) ok &= Multiply(copy + o, power);
        if (Get<i32>(copy + kElementKind) == 5) ok &= Multiply(copy + kDragonSeal, power);
        if (held.kind == kLongSword || held.kind == kDualBlades) ok &= Multiply(copy + kGauge, power);
        ok &= Write(copy + kNoSharpness, u8{1});
        if (!ok) Add(NotWritten);
    }
    if (!LogOn()) return;
    float frame;
    FrameOf(hunter, frame);
    const int number = nth > 0 ? nth : std::max(1, count);             // a hit of an attack that is left alone has the game's own number
    const DWORD thread = GetCurrentThreadId();
    Note n;
    n.hit = {.kind = held.kind, .attack = p.attack, .number = number, .gameCount = count, .second = held.second && p.unit == held.second,
             .motion = Get<u32>(hunter + addr::Hunter::kMotion), .frame = frame, .raw = raw, .rawNow = Get<float>(copy + kRaw),
             .element = Get<float>(copy + kElement), .mount = Get<float>(copy + kMount), .gauge = Get<float>(copy + kGauge), .thread = thread,
             .leave = p.leave, .why = p.why};
    NoteInSwing(tIn.target, p.id, [&](Swing& s) {
        ++s.made;
        s.gameCount = std::max(s.gameCount, count);
        const int most = static_cast<int>(std::size(s.thread));
        if (s.threads < most && std::find(s.thread, s.thread + s.threads, thread) == s.thread + s.threads) s.thread[s.threads++] = thread;
        if (!Noted(number)) return;
        s.raw[number - 1] = raw;
        s.rawNow[number - 1] = n.hit.rawNow;
        s.hitFrame[number - 1] = frame;
    });
    Keep(n);
}

u64 OnPower(u64 hunter, u64 hit, u64 kind) {
    const u64 result = gPower(hunter, hit, kind);
    if (tIn.on && hunter && hunter == tIn.hunter) ChangePower(hunter, hit);
    return result;
}

u64 OnAnswer(u64 hunter, u64 hit, u64 answer, u64 sharpness) {
    i32 a;                                               // 0 weak, 1 good, 2 very good, 3 bounced
    if (tIn.on && hunter && hunter == tIn.hunter && Read(answer, a)) {
        int at;
        const int nth = NumberOf(hit, at);
        if (at >= 0) NoteInSwing(tIn.target, tIn.picks.at[at].id, [&](Swing& s) { if (Noted(std::max(1, nth))) s.answer[std::max(1, nth) - 1] = a; });
        if (nth > 1 && a == 3) {
            Write(answer, i32{0});
            Add(NoBounce);
        }
    }
    return gAnswer(hunter, hit, answer, sharpness);
}

// everything that the start of a hit stop writes into the hunter, from kStopPhase to behind kStopTime
struct StopState {
    i32 phase = 0, between[11] = {};
    float time = 0, hold = 0;
};
static_assert(sizeof(StopState) == kStopTime + 8 - kStopPhase);

// Only when the game has just started this very stop.
void AfterStop(u64 hunter, u64 hit, int nth, int at, bool later, const StopState& was, float total) {
    u64 node, attack;
    float seconds, good, left;
    int phase;
    if (!Read(hit + kHitNode, node) || !Read(node + kNodeAttack, attack) || !Read(attack + kStopSeconds, seconds) ||
        !Read(attack + kGoodStopSeconds, good) || !Read(hunter + kStopPhase, phase) || phase != 0 || !Read(hunter + kStopTime, left) ||
        (left != seconds && left != good))
        return;
    const Pick& p = tIn.picks.at[at];
    if (later) {
        const float running = was.phase == 0 && was.time > 0 ? was.time : 0;
        // its own length, but never more than its share, so that every later hit of the swing can have one
        const float want = std::min(left * 0.7f, total / static_cast<float>(std::max(1, p.limit - 1)));
        const float length = AllowStop(tIn.target, p.id, want, running, total);
        if (length <= 0) {
            Write(hunter + kStopPhase, was);             // none for this hit: as if it had not been started. A stop that already held goes on
            left = 0;
        } else if (Write(hunter + kStopTime, length)) {
            left = length;
        }
        Add(StopsShortened);
    }
    NoteInSwing(tIn.target, p.id, [&](Swing& s) {
        const int i = std::max(1, nth) - 1;
        if (!Noted(i + 1)) return;
        s.stopTime[i] = left;
        s.stopSpeed[i] = left > 0 ? Get<float>(hunter + kStopSpeed) : 1;
    });
}

u64 OnStop(u64 hunter, u64 hit, int answer) {
    int at = -1;
    const int nth = tIn.on && hunter && hunter == tIn.hunter ? NumberOf(hit, at) : 0;
    if (at < 0) return gStop(hunter, hit, answer);
    StopState was;
    const bool later = nth > 1 && Read(hunter + kStopPhase, was);
    const float total = later ? LiveNow().o.stop : 0;
    // The game gives most attacks a hit stop only for good hits (1 and 2), not for weak ones (0).
    const u64 result = gStop(hunter, hit, !later ? answer : total <= 0 ? 0 : answer == 2 ? 2 : 1);
    if (later || LogOn()) AfterStop(hunter, hit, nth, at, later, was, total);
    return result;
}

bool LaterHitOf(int kind, u64 weapon, u64 hit) {
    int at;
    if (!tIn.on || tIn.held.kind != kind || tIn.held.weapon != weapon || NumberOf(hit, at) <= 1) return false;
    tIn.picks.at[at].partLeftOut = true;
    Add(PartLeftOut);
    return true;
}

u64 OnAxeHit(u64 weapon, u64 hit) { return LaterHitOf(kSwitchAxe, weapon, hit) ? 0 : gAxeHit(weapon, hit); }

u64 OnBladeMessage(u64 weapon, u64 message) {
    u64 table, hit;
    if (tIn.on && Read(message, table) && table == Exe() + kHitMessage && Read(message + kMessageHit, hit)) {
        int at;
        if (NumberOf(hit, at) > 0) tIn.picks.at[at].partSeen = true;
        // the game's function begins with the shared part as well
        if (LaterHitOf(kChargeBlade, weapon, hit)) return reinterpret_cast<WeaponFn>(Exe() + kSharedMessage.function)(weapon, message);
    }
    return gBladeMessage(weapon, message);
}

// ---------- the log (the game's thread) ----------
struct Line {                                            // a line that is put together; what does not fit is left out
    char text[980] = "";
    int n = 0;
    void Add(const char* format, ...) __attribute__((format(printf, 2, 3))) {
        va_list args;
        va_start(args, format);
        const int more = std::vsnprintf(text + n, sizeof text - static_cast<unsigned>(n), format, args);
        va_end(args);
        n = std::clamp(n + more, 0, static_cast<int>(sizeof text) - 1);
    }
    void Short(double v) {                               // at most three decimals: 0.05, 12
        Add("%.3f", v);
        while (n > 0 && text[n - 1] == '0') --n;
        if (n > 0 && text[n - 1] == '.') --n;
        text[n] = 0;
    }
    void Signed(double v) { Add(std::fabs(v) < 0.0005 ? "0" : "%+.3f", v); }
    void Of(const Gauges& g) {
        Short(g.main);
        Add("/%d/%d", g.a, g.b);
    }
};

// The log has room for 2 MB in one start of the game. The lines of the single hits and swings end before that and leave room for the
// summaries, which count every swing, and for the reason why a weapon stopped itself.
void SwingLog(const Line& t) {
    constexpr int kMost = 3 << 19;
    static int written;
    if (written >= kMost) return;
    Log("%s", t.text);
    written += t.n + 15;                                 // the time and the end of the line
    if (written >= kMost)
        Log("1.5 MB of single hits and swings: no more HIT, NOT TAKEN and SWING lines until the game is started again. The rest goes on");
}

// what one attack did, since the last summary
struct Tally {
    int kind, attack;                                    // attack -1 = all of the weapon
    int swings, full, refused, noAnswer;
    int hits[Swing::kMostNoted + 1];
    float gaugeFirst, gaugeLater, stop;
};
constexpr int kListed = CountListed();
Tally gTallies[kListed];
int gTallyCount;
struct Contact { int kind, attack; float frames; };
Contact gContacts[8192];                                 // of every swing, for the median. More are not counted there
int gContactCount;
char gOffTexts[kWeapons][160];                           // why a weapon stopped itself, for the summary
int gQuestId = -1;

void Count(const Swing& s, int landed, int noAnswer) {
    Tally* t = gTallies;
    while (t < gTallies + gTallyCount && (t->kind != s.kind || t->attack != s.attack)) ++t;
    if (t == gTallies + gTallyCount) {
        if (gTallyCount == kListed) return;
        ++gTallyCount;
        *t = {};
        t->kind = s.kind;
        t->attack = s.attack;
    }
    const int made = std::clamp(landed, 0, Swing::kMostNoted);
    ++t->swings;
    ++t->hits[made];
    t->refused += s.ignored;
    t->noAnswer += noAnswer;
    if (landed > 0 && landed + s.mateLater >= s.limit) ++t->full;       // two blades in one blow share their later hits
    if (gContactCount < static_cast<int>(std::size(gContacts))) gContacts[gContactCount++] = {s.kind, s.attack, std::max(0.0f, s.last - s.first)};
    t->gaugeFirst += s.gaugeFirst;
    t->gaugeLater += s.gaugeLater;
    for (int i = 1; i < made; ++i) t->stop += s.stopTime[i];
}

void SwingLine(const Swing& s) {
    // "made" also counts the hits that the target did not take. In an attack that is left alone the others are not counted one by one.
    const int landed = s.leave ? s.made - s.ignored : s.hits, made = std::clamp(landed, 0, Swing::kMostNoted);
    int noAnswer = 0;
    for (int i = 0; i < made && !s.leave; ++i) noAnswer += s.answer[i] < 0;
    Line t;
    t.Add("SWING %s %d:%d motion %X attack %d, number %08X", Name(s.kind), s.set, s.action, s.motion, s.attack, static_cast<u32>(s.id));
    if (s.mate) t.Add(" together with %08X (its later hits: %d)", static_cast<u32>(s.mate), s.mateLater);
    t.Add(", target %llX: hits %d of %d (game's count %d", static_cast<unsigned long long>(s.target), landed, s.limit, s.gameCount);
    if (s.ignored > 0) t.Add(", not taken by the target %d", s.ignored);
    if (noAnswer > 0) t.Add(", without an answer %d", noAnswer);
    t.Add(")");
    for (int i = 0; i < made; ++i) t.Add("%s%.1f", i ? ", " : ", at frames ", s.hitFrame[i]);
    t.Add("; contact frames %.1f to %.1f in %d pictures, end of the attack %.0f, parts touched %d, motion speed x%.2f, a picture lasts %.1f ms",
          s.first, s.last, s.pictures, s.windowEnd, s.mostParts, s.speed, s.pictureSeconds * 1000);
    for (int i = 0; i < made; ++i) t.Add("%s%.1f->%.1f", i ? ", " : "; raw ", s.raw[i], s.rawNow[i]);
    for (int i = 0; i < made; ++i) t.Add("%s%d", i ? ", " : "; answers ", s.answer[i]);
    for (int i = 0; i < made; ++i) t.Add("%s%.3f s at speed %.2f", i ? ", " : "; stops ", s.stopTime[i], s.stopSpeed[i]);
    t.Add("; gauges ");
    t.Of(s.before);
    t.Add(" -> ");
    t.Of(s.after);
    t.Add(", first hit ");
    t.Signed(s.gaugeFirst);
    t.Add(", later hits ");
    t.Signed(s.gaugeLater);
    t.Add("; node flags %X group %d/%d; threads", s.nodeFlags, s.group, s.groupKept);
    for (int i = 0; i < s.threads; ++i) t.Add(" %lu", s.thread[i]);
    if (s.leave) t.Add("; left alone: %s (contact not measured)", kWhyNames[static_cast<int>(s.why)]);
    else if (s.why != Why::None) t.Add("; limit: %s", kWhyNames[static_cast<int>(s.why)]);
    SwingLog(t);
    if (!s.leave) Count(s, landed, noAnswer);
}

void StoppedLine(const Stopped& s) {
    Line why;
    switch (s.why) {
    case Reason::SharedNumber: why.Add("two hit shapes of one attack have the same number"); break;
    case Reason::TwoAtOnce: why.Add("one attack made two hits at the same time"); break;
    case Reason::Elsewhere: why.Add("the game made the hits in another place than expected"); break;
    case Reason::TooMany: why.Add("hit %u of a swing that may have %u", s.a, s.b); break;
    case Reason::Threads: why.Add("the game makes the hits on more than one thread (%u and %u)", s.a, s.b); break;
    case Reason::PartRan: why.Add("the weapon's own part of a later hit was not left out"); break;
    default:
        why.Add("a later hit filled the gauge (");
        why.Of(s.before);
        why.Add(" -> ");
        why.Of(s.after);
        why.Add(")");
    }
    std::snprintf(gOffTexts[s.kind], sizeof gOffTexts[s.kind], "%.*s", static_cast<int>(sizeof gOffTexts[s.kind]) - 1, why.text);
    Log("%s: as in the game until the next quest, because %s", Name(s.kind), why.text);
}

// Two hit shapes with one number are seen in every frame of the swing: one line for every pair of attacks until the next summary.
struct SeenPair { int kind, attack[2]; };
SeenPair gSeenPairs[64];
int gSeenPairCount;
bool FirstTime(const SharedNote& s) {
    for (int i = 0; i < gSeenPairCount; ++i)
        if (const SeenPair& p = gSeenPairs[i]; p.kind == s.kind && p.attack[0] == s.attack[0] && p.attack[1] == s.attack[1]) return false;
    if (gSeenPairCount == static_cast<int>(std::size(gSeenPairs))) return false;
    gSeenPairs[gSeenPairCount++] = {s.kind, {s.attack[0], s.attack[1]}};
    return true;
}

void WriteNotes() {                                      // while the log is off, only a weapon that stopped itself is noted
    static Note now[std::size(gNotes)];
    AcquireSRWLockExclusive(&gNotesLock);
    const int n = gNoteCount, lost = gNotesLost;
    std::copy(gNotes, gNotes + n, now);
    gNoteCount = gNotesLost = 0;
    ReleaseSRWLockExclusive(&gNotesLock);
    for (int i = 0; i < n; ++i) {
        const HitNote& h = now[i].hit;
        const SharedNote& s = now[i].same;
        Line t;
        switch (now[i].kind) {
        case Note::Hit:
            t.Add("HIT %s%s attack %d, motion %X frame %.1f, number %d (game's count %d), raw %.2f -> %.2f, element %.2f, "
                "mount %.2f, gauge %.3f, thread %lu%s%s", Name(h.kind), h.second ? " (second blade)" : "", h.attack, h.motion, h.frame,
                h.number, h.gameCount, h.raw, h.rawNow, h.element, h.mount, h.gauge, h.thread, h.leave ? ", left alone: " : "",
                h.leave ? kWhyNames[static_cast<int>(h.why)] : "");
            SwingLog(t);
            break;
        case Note::NotTaken:
            t.Add("NOT TAKEN by the target: %s attack %d, number %08X", Name(h.kind), h.attack, static_cast<u32>(h.number));
            SwingLog(t);
            break;
        case Note::SameNumber:
            if (FirstTime(s))
                Log("SAME NUMBER %s %d:%d motion %X, number %08X: attack %d (group %d/%d) and attack %d (group %d/%d)", Name(s.kind), s.set,
                    s.action, s.motion, static_cast<u32>(s.id), s.attack[0], s.group[0], s.kept[0], s.attack[1], s.group[1], s.kept[1]);
            break;
        case Note::SwingOver: SwingLine(now[i].swing); break;
        case Note::WeaponStopped: StoppedLine(now[i].stopped); break;
        }
    }
    if (lost) Log("%d more lines of this moment are left out", lost);
}

void AddTally(Line& t, const Tally& n) {
    t.Add("swings %d, hits per swing", n.swings);
    for (int i = 0; i <= Swing::kMostNoted; ++i) if (n.hits[i]) t.Add(" %d:%d", i, n.hits[i]);
    if (n.refused > 0) t.Add(", not taken by the target %d", n.refused);
    if (n.noAnswer > 0) t.Add(", without an answer %d", n.noAnswer);
    static float frames[std::size(gContacts)];
    int count = 0;
    for (int i = 0; i < gContactCount; ++i)
        if (gContacts[i].kind == n.kind && (n.attack < 0 || gContacts[i].attack == n.attack)) frames[count++] = gContacts[i].frames;
    std::sort(frames, frames + count);
    t.Add(", all set hits landed in %d, contact median %.1f longest %.1f, gauge from first hits %.3f from later hits %.3f, stop of later hits %.3f s",
          n.full, count ? frames[count / 2] : 0, count ? frames[count - 1] : 0, n.gaugeFirst, n.gaugeLater, n.stop);
}

void Summary(const char* why) {                          // only while the log is on
    FinishSwings(0, true);
    WriteNotes();
    Log("SUMMARY (%s), quest %d; one swing on two targets counts as two, and so do two blades that strike together (they share the later hits); "
        "\"contact\" = motion frames from the first to the last touch of a swing", why, gQuestId);
    for (int kind : kInGameOrder) {
        Tally all = {};
        all.kind = kind;
        all.attack = -1;
        for (const Tally& n : gTallies) {
            if (&n >= gTallies + gTallyCount) break;
            if (n.kind != kind) continue;
            all.swings += n.swings;
            all.full += n.full;
            all.refused += n.refused;
            all.noAnswer += n.noAnswer;
            for (int i = 0; i <= Swing::kMostNoted; ++i) all.hits[i] += n.hits[i];
            all.gaugeFirst += n.gaugeFirst;
            all.gaugeLater += n.gaugeLater;
            all.stop += n.stop;
        }
        const bool stopped = gOff[kind].load() != Reason::None;
        if (!all.swings) {
            if (stopped) Log("SUMMARY %s: stopped: %s", Name(kind), gOffTexts[kind]);
            continue;
        }
        Line t;
        AddTally(t, all);
        Log("SUMMARY %s, set to %d: %s%s%s", Name(kind), gLive.o.hits[kind], t.text, stopped ? "; stopped: " : "", stopped ? gOffTexts[kind] : "");
        for (const Tally* n = gTallies; n < gTallies + gTallyCount; ++n) {
            if (n->kind != kind) continue;
            Line row;
            AddTally(row, *n);
            Log("    attack %d: %s", n->attack, row.text);
        }
    }
    gTallyCount = gContactCount = gSeenPairCount = 0;
    Line t;
    for (int i = 0; i < kCounts; ++i) if (const int n = gCounts[i].exchange(0)) t.Add(" [%s]=%d", kCountNames[i], n);
    Log("SUMMARY:%s", *t.text ? t.text : " nothing else");
}

// ---------- every frame (the game's thread) ----------
void ForgetStops() {                                     // every weapon that stopped itself may work again
    for (int kind = 0; kind < kWeapons; ++kind) {
        gOff[kind].store(Reason::None);
        gNotInside[kind].store(0);
        gThreadOf[kind].store(0);
    }
}

// Lance Pierce and Flurry in either form, also under another file name: its DLL makes the mutex as the first thing it does.
bool OtherLanceMod() {
    if (GetModuleHandleW(L"LancePierceFlurry.dll")) return true;
    char name[96];
    std::snprintf(name, sizeof name, "Local\\LoneWolfYamamoto.MHW.LancePierceFlurry.%lu", GetCurrentProcessId());
    if (HANDLE mutex = OpenMutexA(SYNCHRONIZE, FALSE, name)) {
        CloseHandle(mutex);
        return true;
    }
    return ModActive("LancePierceFlurry");
}

QuestWatch gQuestWatch;
void WatchQuests() {
    for (;;) {
        const QuestEvent e = gQuestWatch.Poll();
        if (e == QuestEvent::None) return;
        const char* ended = e == QuestEvent::Left ? "quest left" : e == QuestEvent::Returned ? "returned from the quest" :
                            e == QuestEvent::Abandoned ? "quest abandoned" : e == QuestEvent::Cancelled ? "quest cancelled" : nullptr;
        if (!ended && e != QuestEvent::Entered) continue;
        if (ended && LogOn()) Summary(ended);
        ForgetStops();
        if (ended) continue;
        gQuestId = gQuestWatch.id;
        Detail("QUEST %d entered", gQuestId);
    }
}

void AdvanceClock(u64 hunter) {
    static ULONGLONG wall;
    static float motionFrame;
    const ULONGLONG now = GetTickCount64();
    const long long step = std::clamp(static_cast<long long>(now - wall), 0LL, 100LL);
    wall = now;
    float frame;
    if (FrameOf(hunter, frame) && frame == motionFrame) return;
    motionFrame = frame;
    gPlayMs.fetch_add(step, std::memory_order_relaxed);
}

Held HeldBy(u64 hunter) {
    Held held;
    const u64 weapon = hunter ? WeaponOf(hunter) : 0;
    const int kind = WeaponType(weapon);
    if (kind < 0 || kind >= kWeapons) return held;
    held.weapon = weapon;
    held.kind = kind;
    // the same place holds the kinsect of the Insect Glaive, so it is only read for the Dual Blades
    if (kind != kDualBlades) return held;
    const u64 second = Ptr(weapon + kSecondBlade);
    if (second != weapon && (Get<u8>(second + addr::Unit::kState) & 0xE)) held.second = second;
    return held;
}

// Another mod can replace the attack file of the Sword & Shield: in a known one nearly every attack has the game's own repeat timer. The loaded
// attacks are looked at, so it is noticed whatever the file is called. Nothing is written.
double gLookAt;                                          // when to look at them again; below 0 = seen
void LookAtSwordFile(u64 weapon, double now) {
    gLookAt = now + 1;
    const u64 comp = Ptr(weapon + kUnitCollision);
    if (!comp) return;
    for (unsigned f = 0; f < 8; ++f) {
        const u64 file = Ptr(comp + kFiles + f * 8);
        char path[64];
        u64 attacks, list;
        int count;
        if (!file || !ReadText(file + kFilePath, path, sizeof path) || _stricmp(path, "hm\\wp\\wp01\\collision\\wp01")) continue;
        if (!Read(file + kFileAttacks, attacks) || !Read(attacks + kAttackCount, count) || !Read(attacks + kAttackList, list)) return;
        int repeats = 0, seen = 0;
        for (int i = 0; i < std::min(count, 256); ++i) {
            u64 attack;
            int index;
            u8 own;
            if (!Read(list + static_cast<unsigned>(i) * 8ull, attack) || !Read(attack + kAttackIndex, index) || !MostHits(kSword, index) ||
                !Read(attack + kOwnRepeat, own))
                continue;
            ++seen;
            repeats += own != 0;
        }
        if (seen < 20) return;                           // not loaded yet
        gSwordRepeats.store(repeats >= 5 ? 1 : 2, std::memory_order_relaxed);
        gLookAt = -1;
        Detail("Sword & Shield: %d of %d attacks repeat by themselves in the loaded file%s", repeats, seen,
               repeats >= 5 ? " (another mod's file), so the weapon is left alone" : "");
        return;
    }
}

void Follow(u64 hunter, double now) {
    gTicks.fetch_add(1, std::memory_order_relaxed);
    AdvanceClock(hunter);
    if (hunter != gLive.hunter) {
        ChangeLive([](Live& l) { l.held = {}; });
        if (LogOn()) FinishSwings(0, true);
        WriteNotes();
        ForgetSwings();
        ChangeLive([&](Live& l) { l.hunter = hunter; });
    }
    if (const Held held = HeldBy(hunter); held != gLive.held) {
        const bool other = held.weapon != gLive.held.weapon;
        ChangeLive([&](Live& l) { l.held = held; });
        if (other && !held.weapon) Detail("no weapon that this mod works with");
        else if (other) {
            const char* const why = BlockedText(held.kind);
            Detail("%s in hand, hits per swing %d%s%s", Name(held.kind), LimitNow(held.kind, gLive.o), why ? ": " : "", why ? why : "");
        }
        gLookAt = 0;
    }
    if (gLive.held.kind == kSword && gLookAt >= 0 && now >= gLookAt) LookAtSwordFile(gLive.held.weapon, now);
    if (LogOn()) FinishSwings(Peek(gPlayMs), false);
}

void Tick() {
    static bool logged;
    static double nextSecond;
    const double now = Seconds();
    const bool ends = logged && !LogOn();
    gLogEnds.store(ends, std::memory_order_relaxed);
    WriteNotes();
    if (ends) Summary("log off");
    gLogEnds.store(false, std::memory_order_relaxed);
    logged = LogOn();
    WatchQuests();
    gBeat.store(GetTickCount64(), std::memory_order_release);
    Follow(MainPlayer(), now);
    WriteNotes();
    if (now < nextSecond) return;
    nextSecond = now + 1;
    if (Peek(gLanceTaken) || !OtherLanceMod()) return;
    gLanceTaken.store(true, std::memory_order_relaxed);  // it was loaded later. It finds this mod's hooks and leaves its own out
    Log("LancePierceFlurry is loaded as well. The two do not work together: the Lance is left as in the game. Keep only one of them");
}

void Changed() {
    Options o;
    for (int kind = 0; kind < kWeapons; ++kind) o.hits[kind] = std::clamp(RowOf(kind).I(), 1, kMostHits);
    o.power = gSettings[kPowerRow].F();
    o.stop = gSettings[kStopRow].F();
    o.gap = gSettings[kGapRow].F();
    ChangeLive([&](Live& l) { l.o = o; });
    const bool on = gSettings[kEnabled].On();
    if (on && !gEnabled.exchange(on, std::memory_order_relaxed)) ForgetStops();      // switched off and on again: every weapon gets a new chance
    gEnabled.store(on, std::memory_order_relaxed);
}

HookRequest HookOf(const Place& place, void* detour, void** original) {
    HookRequest r{{Exe() + place.function, {}, place.cut}, detour, original, place.name, HookState::Busy};
    for (unsigned i = 0; i < std::size(r.spot.start); ++i) r.spot.start[i] = static_cast<u8>(std::strtoul(place.bytes + 3 * i, nullptr, 16));
    return r;
}

bool SwordFileThere() {
    constexpr wchar_t kFile[] = L"nativePC\\hm\\wp\\wp01\\collision\\wp01.col";
    wchar_t path[MAX_PATH + std::size(kFile)];
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    wchar_t* const slash = n && n < MAX_PATH ? std::wcsrchr(path, L'\\') : nullptr;
    if (!slash) return false;
    std::wmemcpy(slash + 1, kFile, std::size(kFile));
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

bool gOffForLance;
bool Start() {
    // Both mods work at the same four places of the game, and the one that comes second finds them changed. Lance Pierce and Flurry keeps its hooks
    // in when it is switched off in its menu, so only taking it out helps.
    if (OtherLanceMod()) {
        gOffForLance = true;
        Log("OFF, nothing is changed: LancePierceFlurry is loaded. Both mods change the same code of the game and can not run together. Take "
            "LancePierceFlurry out and start the game again");
        return false;
    }
    gSwordFile.store(SwordFileThere(), std::memory_order_relaxed);
    if (Peek(gSwordFile)) Log("a changed attack file for the Sword & Shield is installed (nativePC\\hm\\wp\\wp01\\collision\\wp01.col)");

    const bool power = SameCode(kPower), answer = SameCode(kAnswer), stop = SameCode(kStop), choose = SameCode(kChoose);
    const bool axe = SameCode(kAxeHit), message = SameCode(kBladeMessage), shared = SameCode(kSharedMessage);
    const bool blade = message && shared && KnowsHitMessage();
    if (!power || !answer || !stop || !choose) return false;
    if (SameCode(kForget)) gForget = reinterpret_cast<decltype(gForget)>(Exe() + kForget.function);
    if (SameCode(kFollow)) gFollow = reinterpret_cast<decltype(gFollow)>(Exe() + kFollow.function);
    HookRequest hooks[] = {HookOf(kPower, reinterpret_cast<void*>(&OnPower), reinterpret_cast<void**>(&gPower)),
                           HookOf(kAnswer, reinterpret_cast<void*>(&OnAnswer), reinterpret_cast<void**>(&gAnswer)),
                           HookOf(kStop, reinterpret_cast<void*>(&OnStop), reinterpret_cast<void**>(&gStop)),
                           HookOf(kChoose, reinterpret_cast<void*>(&OnChoose), reinterpret_cast<void**>(&gChoose))};
    if (!InstallHooks(hooks, static_cast<int>(std::size(hooks)))) return false;
    // A hook that ended up on top of another mod's one (put there in this very moment) only passes the calls on.
    for (const HookRequest& hook : hooks) if (hook.state != HookState::Ok) return false;
    // these two each for itself: without one of them only that weapon stays as in the game
    const auto alone = [](HookRequest hook) { return InstallHooks(&hook, 1) && hook.state == HookState::Ok; };
    gAxeHooked.store(axe && alone(HookOf(kAxeHit, reinterpret_cast<void*>(&OnAxeHit), reinterpret_cast<void**>(&gAxeHit))),
                     std::memory_order_relaxed);
    gBladeHooked.store(blade && alone(HookOf(kBladeMessage, reinterpret_cast<void*>(&OnBladeMessage), reinterpret_cast<void**>(&gBladeMessage))),
                       std::memory_order_relaxed);
    if (!Peek(gAxeHooked) || !Peek(gBladeHooked))
        Log("on, but not for %s", Peek(gAxeHooked) ? "Charge Blade" : Peek(gBladeHooked) ? "Switch Axe" : "Switch Axe and Charge Blade");
    gReady.store(true, std::memory_order_release);
    return true;
}

// The hooks stay in. They end the swings of this moment, so the weapon is still known to them, and then only pass the calls on (see OnChoose).
void Stop() {
    gStoppedAt.store(GetTickCount64(), std::memory_order_relaxed);
    gReady.store(false, std::memory_order_release);
    if (LogOn()) Summary("stopped");
}

// ---------- the page in the menu ----------
const char* WhyNot(int kind, bool ja) {                  // why a weapon is left as in the game, null = it is not
    switch (Peek(gReady) ? Blocked(kind) : Block::None) {
    case Block::Lance:
        return ja ? "ゲームのままです。Lance Pierce and Flurry も入っているためです。" : "Stays as in the game: Lance Pierce and Flurry is loaded too.";
    case Block::Sword:
        return ja ? "ゲームのままです。入っている別の MOD が、もう何度も当たるようにしているためです。"
                  : "Stays as in the game: another installed mod already makes it hit several times.";
    case Block::SwordUnknown:
        return ja ? "いまはゲームのままです。別の MOD の攻撃のファイルが入っているためです。この武器を持つと、中身を確かめます。"
                  : "Stays as in the game for now: another mod's attack file is installed. It is checked when you hold the weapon.";
    case Block::Axe: case Block::Blade:
        return ja ? "ゲームのままです。ゲージを扱うゲームのプログラムが見つからないか、ほかの MOD が変えています。"
                  : "Stays as in the game: the game's code for its gauge was not found, or another mod changed it.";
    default: return nullptr;
    }
}

void DrawWeapons(const Ui& ui) {
    const bool ja = ui.ja;
    ui.note(ja ? "1 回の振りで当たる数" : "Hits per swing");
    ui.help(ja ? "1 はゲームのままです。実際に当たる数は、武器がモンスターに触れている長さで変わります。攻撃を速くする MOD を使うと、当たる数は減ります。"
                 "8 倍の双剣は、ほとんど 1 回しか当たりません。\n\n"
                 "双剣の左右が同時に当たるときは、増えた分を左右で分けるので、2 にすると合わせて 3 回です。乱舞は、最大 2 としています。"
               : "1 is as in the game. How many land depends on how long the blade is in the monster. A mod that speeds up attacks leaves room for "
                 "fewer hits: Dual Blades at x8 nearly always hit once.\n\n"
                 "When both Dual Blades strike together they share the extra hits, so 2 gives 3 hits in all. Their Blade Dance counts as 2 at most.");
    ui.note(ja ? "ゲームのままの攻撃" : "Attacks that stay as in the game");
    ui.help(ja ? "どの武器も：もともと何度も当たる攻撃、回り続ける技、乗っている間と張り付いている間の攻撃。\n"
                 "太刀：気刃兜割と、特殊納刀からの気刃斬り。\nランス：ジャンプ攻撃。\nガンランス：竜杭砲の突き。\n操虫棍：強い空中技。\n"
                 "スラッシュアックス：属性解放突きの連続の突き。"
               : "All weapons: attacks that already hit again and again, spin loops, and attacks while mounted or clinging.\n"
                 "Long Sword: Helm Breaker, and the spirit slash out of the special sheathe.\nLance: jump attacks.\nGunlance: wyrmstake thrust.\n"
                 "Insect Glaive: strong air attacks.\nSwitch Axe: the repeated stabs of the element discharge.");
    for (int i = 0; i < kWeapons; ++i) {
        Setting& s = gSettings[kFirstWeapon + i];
        const char* const why = WhyNot(kInGameOrder[i], ja);
        if (!why) {
            ui.row(&s);
            continue;
        }
        double value = s.value;                          // it is grey: nothing changes it
        ui.slider(s.key, ja ? s.ja : s.en, &value, s.low, s.high, 1, ja ? "ゲームのまま" : "as in the game", ja ? s.defaultJa : s.defaultEn, nullptr,
                  false);
        ui.note(why);
    }
}

// The page itself says it when the mod is switched off.
void State(char* to, int size, bool ja) {
    const auto room = static_cast<std::size_t>(size);
    const auto say = [&](const char* english, const char* japanese) { std::snprintf(to, room, "%s", ja ? japanese : english); };
    to[0] = 0;
    if (gOffForLance)
        return say(LWY_WARN "Stopped: Lance Pierce and Flurry is installed. The two mods can not run together. Take that one out and start the game "
                   "again. Its extra thrusts and counters go with it. Then set the Lance here to the number of hits you had there.",
                   LWY_WARN "止まっています。Lance Pierce and Flurry が入っているためです。この 2 つは一緒に使えません。あちらを外して、ゲームを立ち上げ"
                   "直してください。あちらの追加の突きとカウンターは、なくなります。ランスの当たる数は、あちらで使っていた数を、ここで選び直してください。");
    if (!gReady.load(std::memory_order_acquire))
        return say("Stopped, nothing is changed. " MOD_NAME ".log says why.", "止まっていて、何も変えていません。わけは " MOD_NAME ".log に出ています。");
    if (!Peek(gEnabled)) return;
    const Held& held = gLive.held;
    if (!gLive.hunter) say("Waiting for your hunter.", "ハンターが出るのを待っています。");
    else if (!held.weapon) say("Works with every weapon but Bow and Bowguns.", "弓とボウガンのほかの、どの武器でも働きます。");
    else {
        const int most = gOff[held.kind].load() != Reason::None ? 1 : LimitNow(held.kind, gLive.o);
        const char* const name = Name(held.kind, ja);
        if (most == 1) std::snprintf(to, room, ja ? "%s：ゲームのままです。" : "%s: as in the game.", name);
        else std::snprintf(to, room, ja ? "%s：1 回の振りで、最大 %d 回当たります。" : "%s: up to %d hits per swing.", name, most);
    }
    Line names;                                          // the weapons that stopped themselves
    for (int kind : kInGameOrder)
        if (gOff[kind].load() != Reason::None) names.Add("%s%s", !names.n ? "" : ja ? "、" : ", ", Name(kind, ja));
    const std::size_t used = std::strlen(to);
    if (names.n)
        std::snprintf(to + used, room - used, "\n" LWY_WARN "%s%s", names.text,
                      ja ? "：問題があったので、次のクエストまでゲームのままにしています。" : ": as in the game until the next quest because of a problem.");
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = MOD_NAME, .version = MOD_VERSION, .splDll = MOD_NAME ".dll",
    .titleEn = TITLE_EN, .titleJa = TITLE_JA,
    .aboutEn = "One swing hits a monster several times, with every melee weapon.",
    .aboutJa = "弓とボウガンのほかの、どの武器でも、1 回の振りでモンスターに何度も当たります。",
    .settings = gSettings, .settingCount = kSettingCount,
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop};
