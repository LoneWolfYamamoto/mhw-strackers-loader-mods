// Steamworks Auto Press (SteamAutoPress), the version for Stracker's Loader.
//
// Plays the Steamworks from inside the game. "cs" below is the game's object cSteamControl = [sFacility] + 0x348. All of it is done in the
// per-frame call, before the game's own update:
//   keys        cs+0x483 = the next key of the answer: the game's own buffer for one key. The key step of a round reads it like a real key.
//   movie       SkipResults: the two steps of the game's own skip key in the jackpot movie (a flag and the fade-out), under its conditions.
//   next run    AutoRestart: after a jackpot has ended the run of rounds, the steps of the game's start key, under its conditions.
// The rewards, the fuel, the gauge and every random draw stay with the game.
//
// Fast mode: how long the game waits becomes shorter, each part only when the game's code for it is as expected:
//   FastWaits   the six waits around the keys (cs+0x454 - 0x468). They are put back when the mod goes off or the rounds are left.
//   FastJackpot the 1 s before a jackpot (cs+0x474) and the 0.4 s between two of its draws (cs+0x494).
//   FastResult  the three animations of the result go to their end.   FastEvents  the event after a result ends at once.
//   FastPopups  a new reward pop-up is shown for a shorter time. Put back like the waits.
//   FastTalk    keys are given while only the hunter's short camera at the start of a bonus time shuts the input.
//
// Three lists of the game are not checked by the game itself, and it would write over its own data when one is full. So the mod waits or stops:
//   rewards that wait for a pop-up   19 places. The key that ends a round and the next draw of a jackpot wait while more than RewardPopupLimit
//                                    wait there; above 12, or when the data of the screen is damaged, the mod stops and starts no other run.
//   events of the screens (GUI)      128 places. Nothing that leads to a new event is written while more than 32 wait.
//   items received in one visit      44 places. The mod stops before a round or a run that could need a 45th.
//
// FuelMultiplier: with the game's "x10 fuel" the game reads the 10 from a small table at each use. While the mod is on, that entry holds
// FuelMultiplier. It is written and put back only between two rounds and with no jackpot waiting, so that one round is paid and rewarded with
// the same number. Above 18 only when no reward table has more items than the screen's own list of jackpot items has places (36).
// QuietRankSixDraws: with a multiplier above 10, the many King Armor Spheres of a jackpot get no pop-up and no sound (a hook on the function
// that adds a pop-up). The items were given before that.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace lwy;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---------- settings ----------
#define INI_SWITCH(name, start, english, japanese, helpEnglish) \
    {.section = "Settings", .key = name, .flags = kIniOnly, .value = start, .en = english, .ja = japanese, .helpEn = helpEnglish}
#define INI_NUMBER(name, type, start, from, to, english, japanese, helpEnglish) \
    {.section = "Settings", .key = name, .kind = type, .flags = kIniOnly, .value = start, .low = from, .high = to, .en = english, .ja = japanese, \
     .helpEn = helpEnglish}

void State(char* to, int size, bool ja);
const char* CannotBeUsed(bool ja);
char gLanguage[16] = "en";

// The first two switches and the slider are for this start of the game only: the ini file has its own "Enabled" and "FuelMultiplier", the values
// at the start, and the mod never writes them.
Setting gSettings[] = {
    {.section = "Now", .key = "Enabled", .flags = kMenuOnly, .value = 0, .en = "Enabled", .ja = "入れる",
     .helpEn = "Not remembered. The next time you start the game, it is off again unless its own settings file says otherwise.",
     .helpJa = "ここでの入り切りは覚えません。次にゲームを始めると、MOD 自身の設定ファイルで変えていなければ、切れています。",
     .grey = CannotBeUsed},
    {.section = "Now", .key = "Fast", .flags = kMenuOnly, .value = 1, .en = "Fast mode", .ja = "速く回す",
     .helpEn = "Skips the jackpot movie and shortens the waits.", .helpJa = "大当たりの動画を飛ばし、待ちを短くします。"},
    {.section = "Now", .key = "FuelMultiplier", .kind = Kind::Int, .flags = kMenuOnly, .value = 10, .low = 1, .high = 1000,
     .en = "Fuel multiplier", .ja = "燃料の倍率",
     .helpEn = "Used instead of the game's x10 fuel while the mod is on. Not remembered when you close the game.",
     .helpJa = "この MOD が入っている間、ゲームの燃料 10 倍の代わりに使います。ゲームを閉じると忘れます。",
     .formatEn = "x%.0f", .formatJa = "%.0f 倍"},
    {.section = "Now", .key = "State", .kind = Kind::Status, .status = State},

    INI_SWITCH("Enabled", 0, "Enabled", "入れる",
               "On from every start of the game. ToggleKey and the menu switch it for this start of the game only and do not save it."),
    {.section = "Settings", .key = "ToggleKey", .kind = Kind::Key, .flags = kIniOnly, .value = kCtrl | VK_END, .en = "On/off key", .ja = "入り切りのキー",
     .helpEn = "For example End, F8, NumPad5 or a letter, also with Ctrl+, Shift+ or Alt+ in front. Empty = no key."},
    INI_SWITCH("SkipResults", 1, "Skip the jackpot movie", "大当たりの動画を飛ばす", "After a round that the mod pressed."),
    INI_SWITCH("AutoRestart", 1, "Start the next run", "続けて始める", "Starts the next run of rounds after a jackpot, if there is enough fuel."),
    INI_SWITCH("ShowStatus", 1, "Show the status text", "状態を画面に出す",
               "A small text on the screen while the mod is on, and the reason for a few seconds after it stops."),
    {.section = "Settings", .key = "Language", .kind = Kind::Text, .flags = kIniOnly, .en = "Language of the status text", .ja = "状態の文の言葉",
     .helpEn = "en = English, ja = Japanese.", .text = gLanguage, .textSize = sizeof gLanguage},
    INI_SWITCH("FastWaits", 1, "Short waits", "待ちを短く",
               "Shortens the game's six waits around the keys. While they are short, rounds that you press by hand are faster too."),
    INI_NUMBER("FastWaitSeconds", Kind::Float, 0, 0, 0.25, "Length of the short waits", "短い待ちの長さ",
               "In seconds. No wait gets longer than the game's own."),
    INI_SWITCH("FastJackpot", 1, "Fast jackpot", "大当たりを速く",
               "No 1 s wait before a jackpot or a bonus time, a draw every FastDrawSeconds, the movie skipped at once, and a short wait "
               "before the next run."),
    INI_NUMBER("FastDrawSeconds", Kind::Float, 0, 0, 0.4, "Time between two draws", "抽選の間隔",
               "In a jackpot, in seconds. The game's own time is 0.4. 0 = one draw per frame."),
    INI_SWITCH("FastEvents", 1, "Fast events", "出来事を速く",
               "Does not wait for the hunter's action when a bonus time starts or ends, nor for the notices of 3 seconds."),
    INI_SWITCH("FastResult", 1, "Fast result", "結果を速く", "Ends the three short animations of the result at once."),
    INI_NUMBER("RewardPopupLimit", Kind::Int, 1, 0, 8, "Rewards that may wait", "待たせてよい報酬の数",
               "Protects against a crash of the game: the key that ends a round and the next draw of a jackpot wait while more rewards than this "
               "wait for their pop-up. A larger number does not make it faster."),
    INI_SWITCH("FastPopups", 1, "Short pop-ups", "報酬の知らせを短く",
               "Shows a new reward for PopupSeconds instead of 10 s (from a jackpot: half of it instead of 5 s), only together with FastWaits or "
               "FastJackpot. The names can hardly be read then. With 0 the rounds come in bursts, with pauses of about 3 s."),
    INI_NUMBER("PopupSeconds", Kind::Float, 0.5, 0.25, 10, "Length of the short pop-ups", "短い知らせの長さ", "In seconds."),
    INI_SWITCH("FastTalk", 1, "Keys during the camera", "カメラの間も押す",
               "Gives the keys also during the short camera at the start of a bonus time. The key that ends a round "
               "which could reach a jackpot waits."),
    INI_SWITCH("EvenRounds", 0, "Even rounds", "回の間隔をそろえる",
               "With FastWaits: the rounds end at an even pace instead of in bursts. It has no effect with the short pop-ups at 0.5 s."),
    INI_NUMBER("FuelMultiplier", Kind::Int, 10, 1, 1000, "Fuel multiplier", "燃料の倍率",
               "Used instead of 10 when the game's x10 fuel is chosen, while the mod is on. A round costs 10 x this. A jackpot has "
               "2 x this + 8 draws. Above 18 it depends on the rewards: when a reward table has more than 36 jackpot items, 18 is used."),
    {.section = "Settings", .key = "QuietRankSixDraws", .flags = kIniOnly | kNextStart, .value = 1, .en = "Quiet King Armor Spheres",
     .ja = "王鎧玉の知らせを出さない",
     .helpEn = "With a multiplier above 10, the King Armor Spheres of a jackpot show no pop-up and play no sound, so it ends sooner. You get them as "
               "usual."},
};
enum { kOn, kFast, kFuel, kStateLine, kStartOn, kToggleKey, kSkipResults, kAutoRestart, kShowStatus, kLanguage, kFastWaits, kFastWaitSeconds,
       kFastJackpot, kFastDrawSeconds, kFastEvents, kFastResult, kPopupLimit, kFastPopups, kPopupSeconds, kFastTalk, kEvenRounds, kStartFuel,
       kQuietDraws, kSettingCount };
static_assert(std::size(gSettings) == kSettingCount);
bool Is(int which) { return gSettings[which].On(); }
int PopupLimit() { return gSettings[kPopupLimit].I(); }

// ---------- the game's code ----------
struct Code { u32 rva, size; u64 sum; };         // FNV-1a, 64 bits. The numbers in the code are relative, so they are the same in every start
struct Pointer { u32 rva, target; };             // a place in the exe that must hold exe + target

// keys: the state machine, the start of a round, the key step, the reward and the item log, the input gate, sFacility, the save slot
constexpr Code kKeyCode[] = {
    {0x666CBA, 8, 0xBDA80C47A885BF73}, {0x666640, 38, 0xCF2AA1960AD0C095}, {0x6666DE, 52, 0x87D268D62CF804DE},
    {0x666737, 13, 0x29025140EF5A3513}, {0x666778, 13, 0x379FE39B162DFBAF}, {0x666785, 48, 0xC77E3A757FFAA73F},
    {0x6669D2, 4, 0xD417CFB8CD433F35}, {0x667416, 27, 0x872A75E5CDB9BADB}, {0x667435, 12, 0xEF3C3453F3C8DD09},
    {0x6676D9, 21, 0xDFC0451CB3224269}, {0x667707, 21, 0x982B8C49EE18DB00}, {0x667736, 21, 0xE4E2D02E7B21C2CC},
    {0x66774B, 7, 0x981B89EEE8F05C8A}, {0x667777, 16, 0xCF6ACEB53F00BF30}, {0x1FB62D0, 54, 0xDD0A23419243ED6D},
    {0x1FB6760, 46, 0xED86ADEA322D93E0}, {0x665FED, 29, 0x8DC7FBEF79217377}, {0x666152, 31, 0x5DBA9DDA4BA1E0C9},
    {0x66624F, 53, 0xB9F728F04D74EB9D}, {0x6662E1, 30, 0x03400E67FBE12281}, {0x66905C, 7, 0xDD685908ECDD7EA3},
    {0x1B8DBB0, 22, 0x94439D673D7206DF}, {0xF9826D, 7, 0x7114A29F28DB95F9}, {0xF981CA, 7, 0x96111B4F98058C49},
};
// the fuel of a round (10 x table[choice]) and its call; the other places that read the table
constexpr Code kCostCode[] = {{0x5C9900, 51, 0x9AD8FD3898FA96C9}, {0x666711, 5, 0x62CAB70D67DB5C99}};
constexpr Code kFuelCode[] = {
    {0x5C991F, 7, 0x2961CED9DB193CAA}, {0x5C9B7C, 7, 0x0C1FF5FDE1A03E8A}, {0x5C99CF, 7, 0x788E9F7B38B6B483},
    {0x5CA015, 7, 0xFE47A1AA6F11430B}, {0x5C944A, 7, 0x34A4E56D92A15000},
};
// AutoRestart: states 4 and 5, the start sound with its name, the start event, the fuel check
constexpr Code kRestartCode[] = {
    {0x666EFD, 39, 0x80CA2ECC24940A0E}, {0x666FA4, 50, 0x9A5D17BBC9101714}, {0x6671ED, 133, 0x30813ECD9E8E53A8},
    {0x665090, 56, 0x7892F8BA69854AA7}, {0x6688B0, 55, 0x6321B02F82139FC7}, {0x5C9FF0, 106, 0xA6BCD93DD72CD222},
    {0x2FCD508, 23, 0xE86EDFC6247FCECE},
};
// SkipResults: state 12, the steps of the jackpot, the movie of the stage object with its skip key, the fade-out, the number of frames
constexpr Code kSkipCode[] = {
    {0x667DEB, 27, 0x00CDDF2F66171BA6}, {0x668110, 73, 0x55660B047C0AB3A8}, {0x668511, 22, 0xB38ED415F359F1C1},
    {0x66827B, 30, 0x3D90A606234A16C1}, {0x1A83BA0, 11, 0x2FBFB2591815869D}, {0x1A86AB0, 57, 0x6D6AFF913A59CEE1},
    {0x1A89900, 355, 0x2AE73F16D586C128}, {0x1A8463B, 5, 0xE7466BD1E4089BED}, {0xFCC500, 44, 0x8C57D2BF337300FE},
    {0x221E3B0, 25, 0xDE6680A24B1A9069},
};
// the reward tables and the number of draws; whether a round can reach a jackpot; which reward table is used now
constexpr Code kTableCode[] = {
    {0x5C9A20, 88, 0xD8A1B68E37BDCD2B}, {0x462700, 29, 0x9C977F53CB24A31A}, {0x5C99B0, 46, 0x12C977239A2ACFB4},
    {0x668527, 33, 0x57C7B50EF175DD81},
};
constexpr Code kGaugeCode[] = {
    {0x66594E, 88, 0x3406BEE154BC2012}, {0x6659A6, 164, 0x912C283EF43F2331}, {0x5C96E0, 76, 0xAF35E68237D71D79},
    {0x5C9390, 71, 0xB3B7E75BBEAEEE7F}, {0x1349790, 105, 0x9F7FA9ECF3D6B015}, {0x462700, 29, 0x9C977F53CB24A31A},
};
constexpr Code kSeasonCode[] = {
    {0x6681EB, 119, 0x2EDB37BDDE791CC0}, {0x5C9A0A, 14, 0xB9E9690C6EFFE559}, {0x5C9C00, 104, 0xBABB7C7E8D921753},
    {0x18AC680, 5, 0x740B298978D1AC5C}, {0x18AC5E0, 104, 0xEF163D19B6A82976},
};
// the list of GUI events: how one is added, and where the payout and a draw do that
constexpr Code kEventListCode[] = {
    {0x509DC0, 44, 0x3DB1B3EC0C88278E}, {0x665B93, 7, 0xB8449FD0EC83B496}, {0x665C24, 16, 0x88423B8ABC3117B3},
    {0x6682AD, 7, 0x5ECD0DA6814F0893}, {0x668349, 17, 0xFFAA620F60141072},
};
// the Steamworks screen: how it is built, opened, found and updated, its list of waiting rewards and its status panel. Of the function that adds
// to the list the first 10 bytes are left out, because QuietRankSixDraws hooks it
constexpr Code kScreenCode[] = {
    {0xAD2A54, 10, 0x201F2AC9DCB37610}, {0xAD2B18, 26, 0x1636B93C80B259C5}, {0xAD2B50, 21, 0xA76F8F7AF45BEE52},
    {0xAD2BBF, 39, 0x35FAB62BB59FE527}, {0xAD2C61, 5, 0x0B4B1B00BC96EE32}, {0xAD33BA, 64, 0x0421926D6B4EF700},
    {0xAD43CA, 7, 0x4EC6BABF72AB7DF4}, {0xAD4522, 42, 0x5CA4E9A8C0BD1AE5}, {0xAD4387, 5, 0xB6EC34A4CF2A5A23},
    {0xAD3F70, 77, 0xCC45C39A8A18DF86}, {0xAD5045, 17, 0x6E0547D531AA555D}, {0x57C4D0, 48, 0x13FD74774FE5D4D4},
    {0x57C14E, 41, 0xA3461EBD78A212AC}, {0x57C5F5, 57, 0x490A6504EDB92582}, {0xAD38C7, 17, 0x5218510FE9F8E0B6},
    {0xAD3B7F, 15, 0xBD8C091E50DE5A94}, {0x663F70, 65, 0x2BFAF1BA8EC47C6D}, {0x66632D, 7, 0x6513C428AE6771D3},
    {0x666384, 42, 0xCDFC0BAE3E94B10C}, {0x6663CB, 7, 0x9873DC6E63C72D25}, {0x664D90, 20, 0x302C4918890297BC},
    {0x668922, 28, 0x3B5FF43A8BFB6AC4}, {0x664DF0, 13, 0x4580BB6BF6B471DB}, {0x6661A9, 5, 0x6AC7D8A19065C906},
    {0x66825D, 5, 0xDAC2E3B7486E7202},
};
constexpr Pointer kScreenPointers[] = {{0x30AD808 + 74 * 8, 0xAD38B0}, {0x30AD808 + 76 * 8, 0xAD40B0}, {0x2FCDA10 + 0x10, 0x664D90},
                                       {0x2FCD8C0 + 0x10, 0x664DF0}};
// FastJackpot: the end of the result, state 11, state 12, the steps of the jackpot, the wait between two draws
constexpr Code kJackpotCode[] = {
    {0x667C2E, 70, 0x79EBCA098218A6F3}, {0x667D8B, 25, 0xDADDC2AA18CDF6B3}, {0x667DA4, 62, 0x838B6602B54479BB},
    {0x667DEB, 27, 0x00CDDF2F66171BA6}, {0x668110, 64, 0x6CB2433E54DCBDCE}, {0x6681B0, 59, 0xC6E8091EC0430051},
};
// FastWaits: the constructor writes the six waits, the game copies one of them into the input lock and counts that down
constexpr Code kWaitCode[] = {
    {0x66405B, 61, 0xBE4B0F261016B4E9}, {0x66400D, 10, 0xDE6DF9CC58D0EF69}, {0x6677B6, 26, 0xE96117DE8D9CD300},
    {0x6673ED, 26, 0x78D378CC4BE72DA0}, {0x667C3E, 12, 0x28CFF009479C5583}, {0x666C64, 50, 0xFD80D6ED24A49803},
    {0x667C79, 23, 0x871BCA894A1BBFF7},
};
// FastResult: state 10 waits for the three animations; how they start, step and end
constexpr Code kResultCode[] = {
    {0x667B9C, 70, 0x9BB5B6C306C241EA}, {0x586E30, 37, 0xC0C749DCBC482E5A}, {0x586E60, 119, 0x702454674623EA7F},
    {0x587060, 34, 0x85C15D6FCE826E70}, {0x586B50, 52, 0xF3BAE29DBA071503}, {0x664121, 33, 0xB68EC1E657397457},
    {0x665DEA, 25, 0x63ABF1196E9AAE04}, {0x586D90, 13, 0x3B8294DD547E06BF}, {0x5873F0, 32, 0xB31F164096D07355},
    {0x587230, 28, 0xBEF4A3733346DB17}, {0x5872BA, 29, 0xB023758F9B61F84A},
};
constexpr Pointer kResultPointers[] = {{0x2FB2740 + 0x28, 0x5873F0}, {0x2FB2740 + 0x30, 0x587060}};
// FastEvents: state 4 waits for the event, the phases of an event, the function that ends it, the places that start one
constexpr Code kEventCode[] = {
    {0x666EFD, 57, 0x0C546269D6F62C40}, {0x667FC3, 225, 0xAF6DF0738027E7D7}, {0x668700, 8, 0x047E72B5CDC0FF51},
    {0x668D82, 7, 0x2A50A5C12AB76374}, {0x668DFE, 7, 0x2A50A5C12AB76374}, {0x6652C0, 7, 0x6C9D7E133051B5F1},
    {0x6652FC, 7, 0x6C9D7E133051B5F1},
};
// FastPopups: how the 19 pop-ups are built, shown and faded out
constexpr Code kFastPopupCode[] = {
    {0xAD2B2F, 62, 0xA53720D7B783F352}, {0xAD2B94, 16, 0x8AF91245DB4D99A0}, {0xAD43E5, 18, 0xC3275CA715776EBA},
    {0xAD4400, 32, 0x74159FFB25FCFF3A}, {0xAD4463, 39, 0x10DF44489FE9D790}, {0xAD4911, 47, 0x6CA6D2B845FC1327},
    {0xAD495C, 80, 0x537872BB26DFA006}, {0xAD4AC3, 62, 0x994D7883D33EAA5F}, {0xAD32C0, 18, 0x2312594C1AE51EDE},
};
constexpr Pointer kFastPopupPointers[] = {{0x30ADE30 + 0x10, 0xAD32C0}};
// FastTalk: a bonus time asks for the hunter's action, its camera, everything that can shut the input of a screen, and the key step
constexpr Code kTalkCode[] = {
    {0x668DCC, 17, 0xB3A8E8D3131E3D36}, {0x668DDC, 5, 0x6C7D2EC2EA1FCDDC}, {0x668E4F, 17, 0x05615D9DF66DD27B},
    {0x668E5F, 5, 0xD926960BE0CEE1C6}, {0x1289E56, 42, 0x4DA35E9F256B79FC}, {0x11A232D, 36, 0x596F082FBF42EA38},
    {0x11A8C1F, 8, 0xB211DB5F52AF3063}, {0x1AC4120, 49, 0x1BF9C32ED3042879}, {0x1198430, 54, 0x5B509255D8571711},
    {0x1B42010, 89, 0x35C5FB0A0A957C4F}, {0x1B26900, 32, 0x5D0136F41EF2B9EE}, {0x1A83B70, 11, 0x55C67B26B5B88ED6},
    {0x1A83AD0, 11, 0xF35B1E7494B27ED4}, {0x1A83B60, 11, 0xE56342D909829B89}, {0x1A83AC0, 11, 0x4E68D1E23D8960EE},
    {0x1A83B80, 11, 0x64A16278563E0156}, {0x1A83BA0, 11, 0x2FBFB2591815869D}, {0x1ADF9D0, 70, 0x5E970D7361FBDD0E},
    {0x1FB4D10, 579, 0x9BD44B53F7CF019E}, {0x1FB6B9E, 33, 0x31CD12BCD97DBF66}, {0x1FB712F, 58, 0xCD73EB5F57E435F1},
    {0x1AEAA30, 46, 0x1EA83EE52591E0D1}, {0x1AEAAF2, 10, 0xB5821BE90C0BC21B}, {0x1AEAB40, 37, 0xBA6F1E8574F90B3B},
    {0x1FB60B0, 58, 0x1600F56DB1DACD64}, {0xAD2CF0, 10, 0x169C185338AEF7CF}, {0xAD2D91, 10, 0xEBE577C8BF6A9EA3},
    {0x667441, 13, 0xD03AB256024744D8}, {0x667671, 104, 0xAF670BCFB66937A4},
};
constexpr Pointer kTalkPointers[] = {{0x30AD808 + 9 * 8, 0x1FB6A70}, {0x30AD808 + 76 * 8, 0xAD40B0}};

// objects, tables and functions
constexpr u64 kFacility = addr::kSFacilityPtr, kUserData = addr::kSUserDataPtr, kGui = 0x51C4640, kStage = 0x500DE70, kNpc = 0x500EBB0,
              kWorld = 0x51C42B8;
constexpr u64 kNet = 0x51C46B8, kFade = 0x500DED0, kFadeSeconds = 0x33F4F50, kStartSound = 0x2FCD508;
constexpr u64 kSteamTable = 0x2FCD4E0, kLaneTable = 0x2FB2740, kScreenTable = 0x30AD808, kPanelTable = 0x2FB1FB8, kStageTable = 0x33F4930;
constexpr u64 kMovieTable = 0x349AAC8, kFadeTable = 0x33F4F70, kPopupTable = 0x30AD7E0, kSlideTable = 0x2F10440, kSlideEase = 0x2174C70;
constexpr u64 kFuelTable = 0x3E96978;            // two numbers: 1 and 10
constexpr u64 kJumpTable = 0x6680D4;             // where the code of the states 1, 2, 3 ... begins
constexpr u64 kPlaySound = 0x665090, kStartEvent = 0x6688B0, kFadeOut = 0xFCC500, kFrameCount = 0x221E3B0, kAddPopup = 0xAD33B0;

u64 gImageSize;
bool gRestartWorks, gSkipWorks, gTablesWork, gGaugeWorks, gSeasonWorks, gWaitsWork, gJackpotWorks, gResultWorks, gEventsWork, gEventListWorks,
    gScreenWorks;
bool gFastPopupsWork, gTalkWorks, gCostWorks, gFuelWorks;
std::atomic<bool> gStarted;                      // the ones above are known

bool AsExpected(const Code& c, const char* part) {
    u8 now[579];
    u64 sum = 0xCBF29CE484222325;
    const bool read = c.size <= sizeof now && Read(Exe() + c.rva, now, c.size);
    for (u32 i = 0; read && i < c.size; ++i) sum = (sum ^ now[i]) * 0x100000001B3;
    if (read && sum == c.sum) return true;
    Log("%s: the game's code at exe+0x%X is not the expected one (another mod may have changed it)", part, c.rva);
    return false;
}
bool AsExpected(const Pointer& p, const char* part) {
    u64 now;
    if (Read(Exe() + p.rva, now) && now == Exe() + p.target) return true;
    Log("%s: the game's table at exe+0x%X is not the expected one (another mod may have changed it)", part, p.rva);
    return false;
}
template <class T, std::size_t N> bool AllAsExpected(const T (&list)[N], const char* part) {
    for (const T& t : list) if (!AsExpected(t, part)) return false;
    return true;
}
bool StateAt(int state, u32 rva, const char* part) {
    u32 now;
    if (Read(Exe() + kJumpTable + static_cast<u32>(state - 1) * 4, now) && now == rva) return true;
    Log("%s: the game's code for state %d is not where it is expected", part, state);
    return false;
}
template <class R, class... A> R Call(u64 rva, A... a) { return reinterpret_cast<R (*)(A...)>(Exe() + rva)(a...); }

// ---------- texts ----------
struct Words { const char *en, *ja; };
constexpr Words kTitle{"Steamworks Auto Press", "蒸気機関を自動で押す"};
constexpr Words kCannotRead{"could not read the game's data", "ゲームの中身を読めませんでした"}, kRunOver{"the run of rounds ended", "回が終わりました"};
constexpr Words kLeft{"left the Steamworks", "蒸気機関から出ました"}, kNotTaken{"the game did not take the key press", "押した操作がゲームに受け取られませんでした"};
constexpr Words kOddValue{"unexpected value in the game", "思わぬ値がありました"}, kNotWritten{"a memory write failed", "書き込みに失敗しました"};
constexpr Words kRestartNotTaken{"the game did not take the restart", "続けて始める操作がゲームに受け取られませんでした"};
constexpr Words kOverAfterJackpot{"the run of rounds ended after a jackpot", "大当たりのあとで回が終わりました"}, kDialogOpen{"a dialog is open", "確認の画面が出ています"};
constexpr Words kOddGame{"unexpected behaviour of the game", "思わぬ動きがありました"}, kNoSave{"could not read the save data", "セーブデータを読めませんでした"};
constexpr Words kGaugeLeft{"the gauge is not 0 after the jackpot", "大当たりのあとのゲージが 0 ではありません"};
constexpr Words kNoFuelNumber{"could not read the fuel multiplier", "燃料の倍率を読めませんでした"}, kOutOfFuel{"out of fuel", "燃料がなくなりました"};
constexpr Words kLogFull{"the item log is almost full; leave the Steamworks and enter it again",
                         "もらった品の一覧が残り少ないので止めました。蒸気機関を出て入り直してください"};
constexpr Words kLogFullInRound{
    "the item log is almost full; cancel this round at its first key to get its fuel back, then leave the Steamworks and enter it again",
    "もらった品の一覧が残り少ないので止めました。この回は最初のキーで取り消すと燃料が戻ります。蒸気機関を出て入り直してください"};
constexpr Words kNoScreen{"could not check the Steamworks screen, so the next run was not started",
                          "蒸気機関の画面を確かめられなかったので、続けて始めませんでした"};
constexpr Words kNoRestart{"could not start the next run", "続けて始められませんでした"};
constexpr Words kDamaged{"the Steamworks screen data may be damaged; starting another run may crash the game",
                         "蒸気機関の画面の中身が壊れているおそれがあります。次の回を始めると、ゲームが落ちることがあります"};
constexpr Words kPilingUp{"reward pop-ups are piling up on the screen", "品の知らせが画面に詰まってきたので止めました"};
constexpr Words kNotCleared{"the reward pop-ups did not clear in 30 s during the jackpot", "大当たりで品の知らせの空きを 30 秒待っても空きませんでした"};

struct Text {                                    // a text that is put together piece by piece; what does not fit is left out
    char of[700] = "";
    int length = 0;
    __attribute__((format(printf, 2, 3))) void Add(const char* format, ...) {
        va_list args;
        va_start(args, format);
        length += std::vsnprintf(of + length, sizeof of - static_cast<std::size_t>(length), format, args);
        va_end(args);
        length = std::clamp(length, 0, static_cast<int>(sizeof of) - 1);
    }
};

// true the first time for a text and a number; "run" = since the mod was switched on, else since the start of the game
bool FirstTime(const char* text, i64 number = 0, bool run = false);
#define TELL_ONCE(run, number, format, ...) (FirstTime(format, number, run) ? Detail(format __VA_OPT__(,) __VA_ARGS__) : void())

// ---------- memory ----------
template <class T> bool Same(const T& a, const T& b) { return !std::memcmp(&a, &b, sizeof(T)); }
template <class T> bool Put(u64 address, T value) {      // written and read back
    T now;
    return Write(address, value) && Read(address, now) && Same(now, value);
}
bool PutFuel(i32 value) {                        // the second number of the fuel table; Write() refuses everything inside the exe
    const u64 at = Exe() + kFuelTable + 4;
    SIZE_T done = 0;
    i32 now;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(at), &value, sizeof value, &done) && done == sizeof value &&
           Read(at, now) && now == value;
}

// ---------- cSteamControl ----------
namespace Cs {
constexpr u32 kAnswer = 0x8, kMask = 0x10, kLog = 0x18, kLogCount = 0x438, kGainRow = 0x440, kState = 0x444, kHits = 0x44D;
constexpr u32 kStep = 0x44F, kWaits = 0x454, kStartLock = 0x464, kResultLock = 0x468, kLock = 0x46C, kChatter = 0x470, kPhaseTimer = 0x474;
constexpr u32 kTakenNatural = 0x478, kTakenStored = 0x47C, kBuffer = 0x483, kBonusType = 0x488, kBoxFull = 0x48C, kDialog = 0x48D,
              kJackpotStep = 0x490;
constexpr u32 kDrawWait = 0x494, kDrawsLeft = 0x498, kJackpot = 0x4A0, kBonus = 0x4A9, kLanes = 0x4B8, kAnimations = 0x518, kEvent = 0x778;
constexpr u32 kEventPhase = 0x77C, kEventTimer = 0x788, kEventDone = 0x78C, kScreen = 0x7D0;
constexpr u32 kSize = 0x7A8;                     // as much of it is read in every frame
}  // namespace Cs
constexpr u32 kEntrySize = 0x18, kAnimationSize = 0x58;
constexpr i64 kLogPlaces = 44;

u8 gCs[Cs::kSize];                               // as it was at the start of this frame
template <class T> T C(u32 at) {
    T v;
    std::memcpy(&v, gCs + at, sizeof v);
    return v;
}
i64 LogCount() { return C<i64>(Cs::kLogCount); }

bool InRun(u32 state) { return state == 4 || (state >= 6 && state <= 12); }     // from these the game goes on by itself

// ---------- save data ----------
struct Save { i32 natural = 0, stored = 0; u32 mode = 0; u8 choice = 0; u16 gauge = 0; };       // mode: the bonus time, 0..3; choice 1: x10 fuel
u64 SaveSlot() {                                 // the game's way; 0 = cannot be read
    u64 data, slots;
    i32 slot;
    if (!Read(Exe() + kUserData, data) || !Plausible(data) || !Read(data + addr::Save::kSlot, slot) || slot < 0 || slot > 2 ||
        !Read(data + addr::Save::kData, slots) || !Plausible(slots)) return 0;
    return slots + static_cast<u32>(slot) * addr::Save::kSlotSize;
}
constexpr u64 kNaturalAt = 0x102FDC, kStoredAt = 0x102FE0, kGaugeAt = 0x102FE4, kModeAt = 0x102FEC, kChoiceAt = 0x26A548, kGaugeFlagsAt = 0x48;
bool ReadSave(Save& s) {
    const u64 slot = SaveSlot();
    return slot && Read(slot + kNaturalAt, s.natural) && Read(slot + kStoredAt, s.stored) && Read(slot + kModeAt, s.mode) &&
           Read(slot + kChoiceAt, s.choice) && Read(slot + kGaugeAt, s.gauge);
}
bool TakesFuel(const Save& s) { return s.mode - 1 > 2; }         // not in the modes 1..3

// ---------- the run: from switching on to the next stop ----------
struct Press { int round, step, key; double at; };
enum class Maybe { No, Yes, Unknown };
struct Run {
    bool seen = false;                           // a round was seen
    bool roundOpen = false, ours = false;        // inside of a round (states 7 and 8); the mod presses it
    u32 mask = 0;                                // the keys that the mod pressed in this round
    bool lastOurs = false;                       // every key of the last round was pressed by the mod
    bool jackpotAfterOurs = false;
    bool waiting = false;                        // "press" is in the game's buffer and was not taken yet
    Press press{};
    u32 state = ~0u, beforeFive = ~0u;           // of the last frame; the one before state 5
    double fourSince = 0, fiveSince = 0;
    double restartAt = 0, lastRestart = -100;    // restartAt > 0: written, and no new round yet
    bool skipDone = false;                       // of this jackpot's movie
    i32 movieStep = -1;
    double movieSince = 0;
    int logShown = -1;
    int rounds = 0, perfect = 0, skips = 0, restarts = 0;        // for the status text and the log
    int opened = 0;
    i64 openFrame = 0, paceFrame = 0;
    double openAt = 0, firstOpenAt = 0, paceAt = 0;
    int waits = 0, phases = 0, draws = 0, results = 0, events = 0, popups = 0, talkKeys = 0;     // how often a part shortened something
    int listWaits = 0, popupWaits = 0, holds = 0, evenWaits = 0;                                // frames in which something was held back
    int jackpotDraws = 0, jackpotHolds = 0;
    double holdSince = 0;                        // 0 = the next draw is not held
    i64 mostEvents = -1, mostPopups = -1;        // since the last "pace" line
    double evenTokens = 2, evenAt = 0;
    double bonusAt = -1;                         // when the start of a bonus time was seen last
    double shutSince = -1;                       // the screen takes no input since then
    int shutKeys = 0;
    Maybe jackpot = Maybe::Unknown;              // can this round reach a jackpot?
    u64 told[64] = {};
    int toldCount = 0;
} gRun;
int gRound;                                      // rounds seen since the start of the game
i64 gFrame;
bool gWasOn;
double gNow;

u64 gTold[1000];
int gToldCount;
bool FirstTime(const char* text, i64 number, bool run) {
    u64 sum = 0xCBF29CE484222325;
    for (; *text; ++text) sum = (sum ^ static_cast<u8>(*text)) * 0x100000001B3;
    sum = (sum ^ static_cast<u64>(number)) * 0x100000001B3;
    u64* told = run ? gRun.told : gTold;
    int& count = run ? gRun.toldCount : gToldCount;
    for (int i = 0; i < count; ++i) if (told[i] == sum) return false;
    if (count == static_cast<int>(run ? std::size(gRun.told) : std::size(gTold))) return false;
    told[count++] = sum;
    return true;
}

void Summary(Text& t) {
    const Run& r = gRun;
    const double s = r.openAt - r.firstOpenAt;
    t.Add("this run: %d rounds pressed, %d with 3 hits, %d movies skipped, %d restarts", r.rounds, r.perfect, r.skips, r.restarts);
    if (r.opened >= 2 && s > 0) t.Add("; %d rounds in %.1f s (%.0f a minute)", r.opened - 1, s, (r.opened - 1) / s * 60);
    t.Add("; shortened: waits %d, state 11 %d, draws %d, results %d, events %d, pop-ups %d; keys during the camera %d", r.waits, r.phases, r.draws,
          r.results, r.events, r.popups, r.talkKeys);
    t.Add("; frames held back: GUI events %d, last key %d, draws %d, even rounds %d", r.listWaits, r.popupWaits, r.holds, r.evenWaits);
}

// ---------- the text on the screen ----------
bool Japanese() {
    const char* p = gLanguage;
    while (*p == ' ' || *p == '\t') ++p;
    return !_strnicmp(p, "ja", 2) && std::strspn(p + 2, " \t") == std::strlen(p + 2);
}
const char* In(const Words& w) { return Japanese() ? w.ja : w.en; }

char gFlash[400], gShown[700];                   // why it stopped; what is drawn now
double gFlashUntil;
void Flash(const Words* why, double seconds) {
    if (!why) std::snprintf(gFlash, sizeof gFlash, Japanese() ? "%s：切" : "%s: OFF", In(kTitle));
    else std::snprintf(gFlash, sizeof gFlash, Japanese() ? "%s：切（%s）" : "%s: OFF (%s)", In(kTitle), In(*why));
    gFlashUntil = gNow + seconds;
}
void Draw(const Canvas& c) { DrawLabel(c, 24 * c.unit, 140 * c.unit, gShown, 0.6f); }

void RestoreWaits(const char* why);
void RestorePopups(const char* why, bool force = false);

// The mod switches itself off and shows why.
__attribute__((format(printf, 3, 4))) void Stop(const Words& shown, double seconds, const char* format, ...) {
    char why[500];
    va_list args;
    va_start(args, format);
    std::vsnprintf(why, sizeof why, format, args);
    va_end(args);
    Text t;
    Summary(t);
    Log("stopped, off until it is switched on again: %s", why);
    Detail("%s%s", t.of, gRun.waiting ? "; the last key is still in the game's buffer. It is the right one, and the game takes it next" : "");
    gSettings[kOn].value = 0;
    gWasOn = false;
    gRun.ours = gRun.waiting = false;
    gRun.restartAt = 0;
    RestoreWaits("stopped");
    RestorePopups("stopped");
    Flash(&shown, seconds);
}
#define STOP(words, ...) Stop(words, 10, __VA_ARGS__)
void StopAsLeft(u32 state, const char* what) { STOP(state == 5 ? kRunOver : kLeft, "state %u: %s", state, what); }

// Something could not be read: in a run that ends it, before the first round it only waits.
void CannotRead(const char* what) {
    if (gRun.seen) return STOP(kCannotRead, "could not read %s", what);
    TELL_ONCE(false, reinterpret_cast<i64>(what), "waiting, nothing is written: could not read %s", what);
    RestoreWaits(what);
    RestorePopups(what);
}

// ---------- the fuel multiplier ----------
constexpr int kGameFuel = 10, kMostFuel = 1000, kSafeFuel = 18;
constexpr u32 kPanelPlaces = 36;                 // of the screen's list of jackpot items, which gets up to "multiplier" items of rank 4 and of rank 6
struct Fuel {
    i32 written = 0;                             // by the mod; 0 = the table holds the game's 10
    i32 live = kGameFuel;                        // as it was read last
    int choice = -1;                             // the save slot's: 1 = x10 fuel
    int cap = 0;                                 // 0 = not known yet
    int want = kGameFuel;
    double wantSince = 0;                        // a slider that moves is not followed at once
    bool waitTold = false;
} gFuel;

int WantedFuel() {
    const int w = gSettings[kFuel].I();
    return w > kSafeFuel && gFuel.cap ? std::min(w, gFuel.cap) : w;
}
u32 LiveFuel(int choice) {                       // the game's number for this choice; 0 = cannot be trusted
    if (!gCostWorks) return kGameFuel;
    u32 v;
    return Read(Exe() + kFuelTable + (choice < 2 ? choice : 0) * 4, v) && v >= 1 && v <= kMostFuel ? v : 0;
}
// Between two rounds, and with no jackpot waiting. In the states 4, 5, 10 and 11 the game checks the fuel and goes on to 6 within one update, so
// that has not happened yet when the mod sees one of them. In 6 the fuel was checked, in 7..9 it was paid, in 12 the jackpot draws.
bool FuelMayChange(u32 state, u8 jackpot) { return state <= 5 || state == 13 || state == 14 || ((state == 10 || state == 11) && !jackpot); }

void RestoreFuel(const char* why) {
    if (!gFuel.written) return;
    i32 now;
    if (!Read(Exe() + kFuelTable + 4, now)) return;
    if (now != gFuel.written) {
        Log("fuel multiplier not put back (%s): the game's table holds %d, not %d as written", why, now, gFuel.written);
        gFuel.written = 0;
        gFuel.live = now;
        gFuel.waitTold = false;
        return;
    }
    u64 facility, table;
    u32 state = 0;
    u8 jackpot = 0;
    bool wait = !Read(Exe() + kFacility, facility);
    if (!wait && facility)
        wait = !Plausible(facility) || !Read(facility + 0x348, table) || table != Exe() + kSteamTable ||
               !Read(facility + 0x348 + Cs::kState, state) || !Read(facility + 0x348 + Cs::kJackpot, jackpot) || !FuelMayChange(state, jackpot);
    if (wait) {
        if (!gFuel.waitTold)
            Detail("fuel multiplier: put back to 10 later (%s): the round in play (state %u) keeps the one it was paid with", why, state);
        gFuel.waitTold = true;
        return;
    }
    if (!PutFuel(kGameFuel)) {
        Log("fuel multiplier: it could not be put back to 10; not used again in this start of the game");
        gFuelWorks = false;
    } else {
        Detail("fuel multiplier: %d -> 10 (%s)", now, why);
        gFuel.live = kGameFuel;
    }
    gFuel.written = 0;
    gFuel.waitTold = false;
}

// ---------- the reward tables ----------
struct Ids {                                     // different item ids. Never more than needed: beyond this many, every limit is reached anyway
    static constexpr u32 kMost = 2 * kMostFuel + 8 + static_cast<u32>(kLogPlaces) + 1;
    u32 count = 0;
    i32 of[kMost] = {};
    bool Has(i32 id) const { return std::find(of, of + count, id) != of + count; }
    void Add(i32 id) { if (count < kMost && !Has(id)) of[count++] = id; }
};
constexpr int kTables = 6;
constexpr u32 kMostRows = 4096;

// Adds the ids of the ranks whose bit is set. "needed": a table that is not there counts as unreadable.
bool AddIds(Ids& ids, int table, u32 ranks, bool needed) {
    static u64 rows[kMostRows];
    u64 at, list;
    u32 count;
    if (!Read(Exe() + addr::kSteamTables + static_cast<u32>(table) * 8, at)) return false;
    if (!at) return !needed;
    if (!Plausible(at) || !Read(at + 0xB8, count) || !Read(at + 0xC8, list)) return false;
    if (!count) return true;
    if (count > kMostRows || !Plausible(list) || !Read(list, rows, count * 8)) return false;
    for (u32 i = 0; i < count; ++i) {
        struct { i32 rank, id; } row;
        if (!rows[i]) continue;
        if (!Plausible(rows[i]) || !Read(rows[i] + 8, row)) return false;
        if (row.rank >= 0 && row.rank < 32 && (ranks >> row.rank & 1)) ids.Add(row.id);
    }
    return true;
}
constexpr u32 kJackpotRanks = 1u << 4 | 1u << 5 | 1u << 6, kPanelRanks = 1u << 4 | 1u << 6;

int ActiveTable() {                              // the one the game draws from now, by the season; -1 = unknown
    u64 net, p;
    u32 season = 0;
    if (!gSeasonWorks || !Read(Exe() + kNet, net) || !Plausible(net) || !Read(net + 0x55180 + 0x1020, p)) return -1;
    if (p && (!Plausible(p) || !Read(p + 0x416DD0, season))) return -1;
    return season >= 6 && season <= 10 ? static_cast<int>(season) - 5 : 0;
}

void FindFuelCap() {
    static Ids ids;
    u32 most = 0;
    bool read = gTablesWork;
    for (int t = 0; read && t < kTables; ++t) {
        ids.count = 0;
        read = AddIds(ids, t, kPanelRanks, false);
        most = std::max(most, ids.count);
    }
    gFuel.cap = read && most <= kPanelPlaces ? kMostFuel : kSafeFuel;
    if (!read) Log("fuel multiplier: at most 18 in this start of the game, because the reward tables could not be read");
    else
        Log("fuel multiplier: at most %d in this start of the game (a reward table has up to %u jackpot items; the screen has room for 36)",
            gFuel.cap, most);
}

void FuelTick(u32 state) {
    if (const u64 slot = SaveSlot()) if (u8 choice; Read(slot + kChoiceAt, choice)) gFuel.choice = choice;
    if (!gFuelWorks) return;
    if (gSettings[kFuel].I() > kSafeFuel && !gFuel.cap) FindFuelCap();
    const int want = WantedFuel();
    if (want != gFuel.want) {
        gFuel.want = want;
        gFuel.wantSince = gNow;
    }
    i32 now;
    if (!Read(Exe() + kFuelTable + 4, now)) return;
    gFuel.live = now;
    if (want == kGameFuel) return;               // put back in Tick()
    gFuel.waitTold = false;
    if (now == want || gNow - gFuel.wantSince < 0.3 || !FuelMayChange(state, C<u8>(Cs::kJackpot))) return;
    if (now != kGameFuel && now != gFuel.written) {
        TELL_ONCE(true, 0, "fuel multiplier not written: the game's table holds %d, neither 10 nor a number of this mod (another mod?)", now);
        return;
    }
    if (!PutFuel(want)) {
        gFuelWorks = false;
        Log("fuel multiplier: it could not be written; not used again in this start of the game");
        if (gFuel.written && now == gFuel.written && PutFuel(kGameFuel)) {
            gFuel.written = 0;
            gFuel.live = kGameFuel;
        }
        return;
    }
    gFuel.written = gFuel.live = want;
    Detail("fuel multiplier: %d -> %d in state %u (x10 fuel is %schosen): a round costs %d, a jackpot has %d draws", now, want, state,
           gFuel.choice == 1 ? "" : "not ", 10 * want, 2 * want + 8);
}

// ---------- the item log ----------
// Can the payout of this round start a jackpot? Worked out as the payout does it, for a round without a miss. bonus: cs+0x4A9 of the round, 0 or 1;
// -1 = not known yet, then the larger gain counts.
Maybe JackpotPossible(const Save& save, int bonus, Text& t) {
    const u64 slot = gGaugeWorks ? SaveSlot() : 0;
    u32 flags, count;
    u64 table, rows, row;
    u8 gain[2];
    const u32 which = save.mode == 3 ? 0 : C<u32>(Cs::kGainRow);
    if (!slot || !Read(slot + kGaugeFlagsAt, flags) || !Read(Exe() + addr::kSteamGainTable, table) || !Plausible(table) ||
        !Read(table + 0xB8, count) || !Read(table + 0xC8, rows) || which >= count || !Plausible(rows) || !Read(rows + 8ull * which, row) ||
        !Plausible(row) || !Read(row + 8 + 2, gain)) {
        t.Add("gauge not known");
        return Maybe::Unknown;
    }
    const int limit = !(flags & 0x10) ? 500 : flags & 0x20 ? 1000 : 750;
    const auto scaled = [&](u8 g) { return save.mode == 3 ? 2 * g : save.mode == 2 ? g / 2 : g; };
    const int more = bonus == 0 ? scaled(gain[0]) : bonus > 0 ? scaled(gain[1]) : std::max(scaled(gain[0]), scaled(gain[1]));
    t.Add("gauge %d + %d of %d", save.gauge, more, limit);
    return save.gauge + more >= limit ? Maybe::Yes : Maybe::No;
}

// Is there room in the item log for this round and its jackpot? Entries + a new reward + the new jackpot items must not pass 44: the game would write
// the 45th over the state of the minigame.
bool LogHasRoom(int newReward, int choice, Maybe jackpot, Text& t) {
    static Ids ids;
    const i64 n = LogCount();
    t.Add(", item log %lld", static_cast<long long>(n));
    if (n < 0 || n > kLogPlaces) return false;
    int more = 0;
    if (jackpot != Maybe::No) {
        const u32 fuel = LiveFuel(choice);
        const int draws = static_cast<int>(2 * (fuel ? fuel : kMostFuel) + 8), active = gTablesWork ? ActiveTable() : -1;
        ids.count = 0;
        bool read = active >= 0 && AddIds(ids, active, kJackpotRanks, true);
        if (!read && gTablesWork) {              // all six together
            ids.count = 0;
            read = true;
            for (int k = 0; read && k < kTables; ++k) read = AddIds(ids, k, kJackpotRanks, false);
        }
        if (!read) more = draws;
        else for (u32 i = 0; i < ids.count; ++i) {
            bool there = false;
            for (i64 k = 0; k < n && !there; ++k) there = C<i32>(Cs::kLog + static_cast<u32>(k) * kEntrySize + 8) == ids.of[i];
            more += !there;
        }
        more = std::min(more, draws);
    }
    t.Add(" + %d + %d of %lld", newReward, more, static_cast<long long>(kLogPlaces));
    return n + newReward + more <= kLogPlaces;
}
bool InItemLog(i32 id) {
    const i64 n = LogCount();
    for (i64 i = 0; i < n && i < kLogPlaces; ++i) if (C<i32>(Cs::kLog + static_cast<u32>(i) * kEntrySize + 8) == id) return true;
    return false;
}

// ---------- the list of GUI events ----------
constexpr i64 kEventLimit = 32;                  // of 128 places
i64 WaitingEvents() {                            // -1 = unknown
    u64 gui;
    i64 n;
    return gEventListWorks && Read(Exe() + kGui, gui) && Plausible(gui) && Read(gui + 0x8F60, n) ? n : -1;
}
// Room for what a key or a fast write leads to? Without the check of the game's code there is no such test, and the fast parts are not used.
bool EventsHaveRoom(const char* what) {
    if (!gEventListWorks) return true;
    const i64 n = WaitingEvents();
    if (n >= 0 && n <= kEventLimit) return true;
    ++gRun.listWaits;
    TELL_ONCE(true, reinterpret_cast<i64>(what), "%s waits: %lld events wait in the GUI's list", what, static_cast<long long>(n));
    return false;
}

// ---------- the Steamworks screen and its reward pop-ups ----------
constexpr u32 kPopups = 0x2B08, kPopupSize = 0xD8, kPopupPlaces = 19, kWaitingRewards = 0x3CD8, kPanel = 0x3EE0;
constexpr i64 kStopAbove = 12;                   // rewards that wait; the mod's own pace keeps them at RewardPopupLimit + 2
constexpr u32 kMostScreens = 4096;
struct ScreenNow {
    u64 at = 0;                                  // 0 = not found in this frame
    bool read = false;                           // the list was read and the data is as the game writes it
    bool panelReady = false;
    i64 waiting = -1;
    const char* why = "";                        // not read
} gScreen;
u64 gDamagedScreen, gScreenTold;                 // the damaged one is not used again

bool ReadScreenList(u64 (&list)[kMostScreens], u32& count) {
    u64 gui, at;
    return Read(Exe() + kGui, gui) && Plausible(gui) && Read(gui + 0x268, count) && Read(gui + 0x278, at) && count && count <= kMostScreens &&
           Plausible(at) && Read(at, list, count * 8);
}
u64 gScreens[kMostScreens];

u64 FindScreen() {                               // the first one in the GUI's list, as the game finds it. 0 = none
    static i32 place = -1;
    static u64 last;
    static u32 looks;
    u32 count;
    if (!ReadScreenList(gScreens, count)) return 0;
    const auto is = [](u64 p) { u64 table; return Plausible(p) && Read(p, table) && table == Exe() + kScreenTable; };
    // at the same place as before; every 64th time the whole list is looked through again
    if (place >= 0 && place < static_cast<i32>(count) && (++looks & 63) != 0 && gScreens[place] == last && is(last)) return last;
    for (u32 i = 0; i < count; ++i) if (is(gScreens[i])) {
        place = static_cast<i32>(i);
        return last = gScreens[i];
    }
    place = -1;
    return 0;
}

bool IsPart(u64 p) {                             // 0, or an object of the game's screens
    u64 table;
    u32 flags;
    return !p || (Plausible(p) && Read(p, table) && table >= Exe() && table < Exe() + gImageSize && Read(p + 0x58, flags));
}
enum class Checked { Good, Damaged, Unreadable };
Checked CheckScreen(u64 screen, i64& waiting, bool& ready, Text& t) {
    struct { u64 table, owner, a, b, c; } panel;
    waiting = -1;
    ready = false;
    if (!Read(screen + kWaitingRewards, waiting) || !Read(screen + kPanel, panel)) return waiting = -1, Checked::Unreadable;
    t.Add("%lld rewards wait; the panel holds %llX %llX %llX %llX %llX", static_cast<long long>(waiting),
          static_cast<unsigned long long>(panel.table), static_cast<unsigned long long>(panel.owner), static_cast<unsigned long long>(panel.a),
          static_cast<unsigned long long>(panel.b), static_cast<unsigned long long>(panel.c));
    if (waiting < 0 || waiting > kPopupPlaces || panel.table != Exe() + kPanelTable) return Checked::Damaged;
    if (!panel.owner) return panel.a || panel.b || panel.c ? Checked::Damaged : Checked::Good;
    u8 hidden;
    if (panel.owner != screen || !Plausible(panel.a) || !Read(panel.a + 0x173, hidden) || !IsPart(panel.b) || !IsPart(panel.c))
        return Checked::Damaged;
    ready = true;
    return Checked::Good;
}

// In every frame of a run. false = the mod stopped.
bool LookAtScreen(u64 cs, u32 state) {
    gScreen = {};
    if (!gScreenWorks) return gScreen.why = "not usable in this start of the game", true;
    if (state < 4 || state > 12) return gScreen.why = "outside of the rounds", true;
    const u64 screen = FindScreen();
    if (!screen) return gScreen.why = "the Steamworks screen was not found", true;
    gScreen.at = screen;
    Text t;
    i64 waiting;
    bool ready;
    const Checked is = CheckScreen(screen, waiting, ready, t);
    if (is == Checked::Unreadable) return gScreen.why = "its data could not be read", true;
    if (is == Checked::Damaged || screen == gDamagedScreen) {
        gDamagedScreen = screen;
        Stop(kDamaged, 30, "the data of the Steamworks screen is not as the game writes it (%s). Starting another run may crash the game", t.of);
        return false;
    }
    gScreen = {screen, true, ready, waiting, ""};
    gRun.mostPopups = std::max(gRun.mostPopups, waiting);
    if (gScreenTold != screen) {
        gScreenTold = screen;
        u64 own;
        Detail("Steamworks screen found in state %u (%s): %s", state,
               Read(cs + Cs::kScreen, own) && own == screen ? "the one of cs+0x7D0" : "NOT the one of cs+0x7D0", t.of);
    }
    if (waiting > kStopAbove) {
        STOP(kPilingUp, "%lld rewards wait for a pop-up; the game has room for 19 and does not check it", static_cast<long long>(waiting));
        return false;
    }
    return true;
}
bool PopupsHaveRoom() { return !gScreen.read || gScreen.waiting <= PopupLimit(); }      // when it is not read, the game's own waits pace the rounds

// ---------- FastWaits ----------
constexpr float kGameWaits[6] = {0.25f, 0.35f, 0.35f, 0.4f, 0.5f, 0.1f};
struct Waits {
    u64 cs = 0;                                  // the object they were written to; 0 = none
    float value[6] = {};
    bool away = false;                           // sFacility was 0 when they were to be put back
    u64 refused = 0;                             // an object with other waits than the game's, and what they were
    float refusedValue[6] = {};
} gWaits;
bool SameWaits(const float (&a)[6]) { return !std::memcmp(gCs + Cs::kWaits, a, sizeof a); }

// Only on the same object, and only the waits that still hold what was written. While sFacility is 0 the object is remembered.
void RestoreWaits(const char* why) {
    const u64 cs = gWaits.cs;
    if (!cs) return;
    u64 facility, table;
    if (!Read(Exe() + kFacility, facility) || !facility) {
        if (!gWaits.away) Detail("waits: not put back yet (%s): the Steamworks object cannot be seen now", why);
        gWaits.away = true;
        return;
    }
    gWaits.cs = 0;
    gWaits.away = false;
    if (facility + 0x348 != cs || !Read(cs, table) || table != Exe() + kSteamTable)
        return Detail("waits: not put back (%s): it is another Steamworks object now", why);
    int back = 0, others = 0, failed = 0;
    for (u32 i = 0; i < 6; ++i) {
        const u64 at = cs + Cs::kWaits + i * 4;
        float now;
        if (Same(gWaits.value[i], kGameWaits[i])) continue;
        if (!Read(at, now) || !Same(now, gWaits.value[i])) ++others;
        else ++(Put(at, kGameWaits[i]) ? back : failed);
    }
    Detail("waits: %d put back to the game's own (%s); %d held another value, %d could not be written", back, why, others, failed);
}

void WaitsTick(u64 cs, u32 state) {
    if (!Is(kFastWaits) || !gWaitsWork || state < 4 || state > 12) return;
    if (!gScreen.read) {                         // without that list the rounds must not be fast
        TELL_ONCE(true, 0, "waits: not shortened while the rewards that wait cannot be read (%s)", gScreen.why);
        return RestoreWaits("the rewards that wait cannot be read");
    }
    if (gWaits.cs != cs) {                       // another object: the old place is not touched again
        gWaits.cs = 0;
        gWaits.away = false;
    }
    float value[6];
    for (u32 i = 0; i < 6; ++i) value[i] = std::min(gSettings[kFastWaitSeconds].F(), kGameWaits[i]);
    if (gWaits.cs) {
        if (SameWaits(gWaits.value) && Same(gWaits.value, value)) return void(gWaits.away = false);
        // the game built the object anew, another mod, or a new FastWaitSeconds in the ini file: looked at from the start
        RestoreWaits("a value changed");
        if (!Read(cs, gCs)) return;
    }
    if (!SameWaits(kGameWaits)) {
        if (gWaits.refused == cs && SameWaits(gWaits.refusedValue)) return;
        gWaits.refused = cs;
        std::memcpy(gWaits.refusedValue, gCs + Cs::kWaits, sizeof gWaits.refusedValue);
        return Detail("waits: not shortened, because they are not the game's own (another mod?): %g %g %g %g %g %g", gWaits.refusedValue[0],
                      gWaits.refusedValue[1], gWaits.refusedValue[2], gWaits.refusedValue[3], gWaits.refusedValue[4], gWaits.refusedValue[5]);
    }
    for (u32 i = 0; i < 6; ++i) {
        if (Same(value[i], kGameWaits[i]) || Put(cs + Cs::kWaits + i * 4, value[i])) continue;
        for (u32 k = 0; k < i; ++k) if (!Same(value[k], kGameWaits[k])) Put(cs + Cs::kWaits + k * 4, kGameWaits[k]);
        gWaitsWork = false;
        return Log("waits: one could not be written; FastWaits is not used again in this start of the game");
    }
    gWaits.cs = cs;
    std::memcpy(gWaits.value, value, sizeof value);
    gWaits.away = false;
    ++gRun.waits;
    Detail("waits: 0.25 0.35 0.35 0.4 0.5 0.1 -> %g %g %g %g %g %g s in state %u, read back; looked at in every frame", value[0], value[1], value[2],
           value[3], value[4], value[5], state);
}

// ---------- FastPopups ----------
constexpr float kShown = 10, kShownHigh = 5;     // seconds, for the ranks 0..3 and 4..6
constexpr double kFadeStuck = 5;
struct Popup { u64 table; float shown, high; u64 slide, ease; u8 a[0x28]; u32 state; u8 b[kPopupSize - 0x4C]; };
static_assert(sizeof(Popup) == kPopupSize && offsetof(Popup, state) == 0x48);
struct Popups {
    u64 screen = 0;                              // the one they were written to; 0 = none
    float shown = 0, high = 0;
    bool away = false;                           // the screen was not in the GUI's list when they were to be put back
    double awayAt = -100, checkAt = -100;
    u64 refused = 0;
    double fadeSince[kPopupPlaces] = {};         // below 0 = it does not fade
} gPopups;

enum class Where { InList, Gone, Another };
Where WhereIs(u64 screen) {
    u32 count;
    u64 table;
    if (!ReadScreenList(gScreens, count) || std::find(gScreens, gScreens + count, screen) == gScreens + count) return Where::Gone;
    return Read(screen, table) && table == Exe() + kScreenTable ? Where::InList : Where::Another;
}

// Only on the same screen while it is in the GUI's list, and only what still holds what was written.
void RestorePopups(const char* why, bool force) {
    const u64 screen = gPopups.screen;
    if (!screen || (gPopups.away && !force && gNow - gPopups.awayAt < 0.5)) return;
    const Where where = WhereIs(screen);
    if (where == Where::Gone) {
        gPopups.awayAt = gNow;
        if (!gPopups.away) Detail("pop-ups: not put back yet (%s): the screen is not in the GUI's list; tried again twice a second", why);
        gPopups.away = true;
        return;
    }
    gPopups.screen = 0;
    gPopups.away = false;
    if (where == Where::Another) return Detail("pop-ups: not put back (%s): another screen is at this place now", why);
    int back = 0, others = 0, failed = 0;
    const auto one = [&](u64 at, float written, float game) {
        float now;
        if (!Read(at, now) || !Same(now, written)) ++others;
        else ++(Put(at, game) ? back : failed);
    };
    for (u32 i = 0; i < kPopupPlaces; ++i) {
        const u64 at = screen + kPopups + i * kPopupSize;
        u64 table;
        if (!Read(at, table) || table != Exe() + kPopupTable) { others += 2; continue; }
        one(at + offsetof(Popup, shown), gPopups.shown, kShown);
        one(at + offsetof(Popup, high), gPopups.high, kShownHigh);
    }
    Detail("pop-ups: %d of 38 times put back to 10 and 5 s (%s); %d held another value, %d could not be written", back, why, others, failed);
}

void PopupsTick(u32 state) {
    const bool use = Is(kFastPopups) && gFastPopupsWork && ((Is(kFastWaits) && gWaitsWork) || (Is(kFastJackpot) && gJackpotWorks));
    if (!use) return RestorePopups("FastPopups is not in use");
    if (state < 4 || state > 12 || !gScreen.read) return;
    const float shown = gSettings[kPopupSeconds].F(), high = shown * 0.5f;
    if (shown == kShown) return RestorePopups("PopupSeconds is the game's own time");
    const u64 screen = gScreen.at;
    static Popup now[kPopupPlaces];
    if (gPopups.screen && gPopups.screen != screen) {    // the old one is not touched again
        gPopups.screen = 0;
        gPopups.away = false;
    }
    if (gPopups.screen) {                        // looked at four times a second
        gPopups.away = false;
        if (gNow - gPopups.checkAt < 0.25) return;
        gPopups.checkAt = gNow;
        if (!Read(screen + kPopups, now)) return;
        bool same = Same(gPopups.shown, shown) && Same(gPopups.high, high);
        for (const Popup& p : now) same = same && Same(p.shown, gPopups.shown) && Same(p.high, gPopups.high);
        if (!same) return RestorePopups("a value changed", true);        // written again in a later frame
        for (u32 i = 0; i < kPopupPlaces; ++i) {
            double& since = gPopups.fadeSince[i];
            if (now[i].state != 3) since = -1;
            else if (since < 0) since = gNow;
            else if (gNow - since > kFadeStuck) {
                gFastPopupsWork = false;
                Log("pop-ups: one of them kept fading for more than 5 s; FastPopups is not used again in this start of the game");
                return RestorePopups("one kept fading", true);
            }
        }
        return;
    }
    if (gPopups.refused == screen || !Read(screen + kPopups, now)) return;
    for (const Popup& p : now) {
        if (p.table == Exe() + kPopupTable && p.slide == Exe() + kSlideTable && p.ease == Exe() + kSlideEase && p.state <= 4 &&
            Same(p.shown, kShown) && Same(p.high, kShownHigh))
            continue;
        gPopups.refused = screen;
        return Detail("pop-ups: left as they are, because they are not as the game builds them (%g and %g s, state %u; another mod?)", p.shown,
                      p.high, p.state);
    }
    for (u32 i = 0; i < kPopupPlaces; ++i) {
        const u64 at = screen + kPopups + i * kPopupSize;
        if (Put(at + offsetof(Popup, shown), shown) && Put(at + offsetof(Popup, high), high)) continue;
        for (u32 k = 0; k <= i; ++k) {
            const u64 back = screen + kPopups + k * kPopupSize;
            float v;
            if (Read(back + offsetof(Popup, shown), v) && Same(v, shown)) Put(back + offsetof(Popup, shown), kShown);
            if (Read(back + offsetof(Popup, high), v) && Same(v, high)) Put(back + offsetof(Popup, high), kShownHigh);
        }
        gFastPopupsWork = false;
        return Log("pop-ups: one could not be written; FastPopups is not used again in this start of the game");
    }
    gPopups.screen = screen;
    gPopups.shown = shown;
    gPopups.high = high;
    gPopups.away = false;
    gPopups.checkAt = gNow;
    std::fill(std::begin(gPopups.fadeSince), std::end(gPopups.fadeSince), -1.0);
    ++gRun.popups;
    Detail("pop-ups: a new one is shown for %g s (ranks 4 to 6: %g s) instead of 10 and 5 s, read back in state %u; looked at four times a second",
           shown, high, state);
}

// ---------- EvenRounds ----------
// The key that ends a round once every (the time a pop-up is shown + 0.15 s) / 19, two in a row after a pause.
bool EvenRoundsAllow() {
    float shown;
    if (!Is(kEvenRounds) || !Is(kFastWaits) || !gWaitsWork || !gScreen.read || !Read(gScreen.at + kPopups + offsetof(Popup, shown), shown) ||
        !(shown >= 0 && shown <= 10)) {
        gRun.evenAt = 0;
        return true;
    }
    const double gap = (shown + 0.15) / kPopupPlaces;
    if (gRun.evenAt > 0) gRun.evenTokens = std::min(2.0, gRun.evenTokens + (gNow - gRun.evenAt) / gap);
    gRun.evenAt = gNow;
    return gRun.evenTokens >= 1;
}

// ---------- the screen's input ----------
constexpr double kTalkSeconds = 6;               // the camera ends about 2.5 s after the start of a bonus time
bool InputOpen(u64 cs) {                         // a real key counts only then
    u64 screen;
    u32 flags;
    u8 a, b;
    return Read(cs + Cs::kScreen, screen) && Plausible(screen) && Read(screen + 0x229C, flags) && Read(screen + 0x22C1, a) &&
           Read(screen + 0x22C2, b) && !(flags & 1u << 10) && (a || b);
}

Maybe CameraPlays() {                            // the hunter's; the same test as the game's
    u64 players, own, hunter = 0, control, camera;
    if (!Read(Exe() + addr::kSPlayerPtr, players) || !Plausible(players) || !Read(players + 0xAE40, own)) return Maybe::Unknown;
    for (u32 i = 0; i < 24; ++i) {
        struct { u64 id; i32 used[2]; u64 hunter; } place;
        if (!Read(players + 0x48 + i * 0x740, place)) return Maybe::Unknown;
        if ((place.used[0] < 0 && place.used[1] < 0) || place.id != own) continue;
        hunter = place.hunter;
        break;
    }
    u8 alive, plays;
    float left, back;
    if (!hunter) return Maybe::No;
    if (!Plausible(hunter) || !Read(hunter + 0xC, alive)) return Maybe::Unknown;
    if (!(alive & 0xE)) return Maybe::No;
    if (!Read(hunter + 0x12608, control)) return Maybe::Unknown;
    if (!control) return Maybe::No;
    if (!Plausible(control) || !Read(control + 0x1390, camera)) return Maybe::Unknown;
    if (!camera) return Maybe::No;
    if (!Plausible(camera) || !Read(camera + 0xC, alive)) return Maybe::Unknown;
    if (!(alive & 0xE)) return Maybe::No;
    if (!Read(camera + 0x1E9, plays) || !Read(control + 0x13B8, left) || !Read(control + 0x13C0, back)) return Maybe::Unknown;
    return !plays && left < 0 && back <= 0 ? Maybe::No : Maybe::Yes;
}

// Is that camera the only thing that shuts the input of the Steamworks screen? Every reason that the game looks at is looked at here, too; what
// cannot be read counts as another reason. "t" gets the others, for the log.
bool OnlyCameraShuts(u64 screen, Text& t) {
    u32 flags, flags2, hide[2], hidden[2], places;
    i32 priority, phase, level;
    u64 gui, stage, npc, world;
    u8 b92, b9B, bC9;
    if (!Read(screen + 0x2298, flags) || !Read(screen + 0x229C, flags2) || !Read(screen + 0x1CC0, priority) || !Read(screen + 0x1D04, phase) ||
        !Read(screen + 0x1D60, hide) || !Read(Exe() + kGui, gui) || !Plausible(gui) || !Read(gui + 0x147AC, level) || !Read(gui + 0x15068, hidden) ||
        !Read(gui + 0x14792, b92) || !Read(gui + 0x1479B, b9B) || !Read(gui + 0x146C9, bC9) || !Read(Exe() + kStage, stage) || !Plausible(stage) ||
        !Read(stage + 0x58, places)) return t.Add(" not readable"), false;
    constexpr u32 kScenes[] = {0xF8, 0x228, 0x3B8, 0x49C, 0x444, 0x3E4};         // the last one is the jackpot movie
    i32 scene[std::size(kScenes)];
    for (u32 i = 0; i < std::size(kScenes); ++i) if (!Read(stage + kScenes[i], scene[i])) return t.Add(" not readable"), false;

    bool camera = false;
    int others = 0;
    const auto reason = [&](bool is, const char* what) {
        if (!is) return;
        ++others;
        t.Add(" %s", what);
    };
    if (!(flags & 0x400)) {
        const Maybe plays = CameraPlays();
        camera = plays == Maybe::Yes && flags & 0x2000000;       // only with this flag does the camera shut the input
        reason(plays == Maybe::Unknown || (plays == Maybe::Yes && !camera), "camera?");
        reason(places > 1, "stage+0x58");
        reason(b92, "gui+0x14792");
        i32 talk[3];
        reason(!Read(Exe() + kNpc, npc) || !Plausible(npc) || !Read(npc + 0xC6C, talk[0]) || !Read(npc + 0xCB8, talk[1]) ||
                   !Read(npc + 0xCD8, talk[2]) || talk[0] || talk[1] >= 0 || talk[2] >= 0,
               "talk");
        for (u32 i = 0; i < 5; ++i) reason(scene[i], "scene");
        reason(b9B, "gui+0x1479B");
    }
    u8 shut;
    reason(flags & 0x800 && (!Read(Exe() + kWorld, world) || !Plausible(world) || !Read(world + 0xD2EE, shut) || shut), "flag 0x800");
    reason(flags & 0x10000 && bC9, "gui+0x146C9");
    reason((hide[0] & hidden[0]) || (hide[1] & hidden[1]), "hidden");
    reason(flags2 & 0x20 && scene[1], "scene");
    reason(flags2 & 0x200, "flag 0x200");
    reason(flags2 & 0x4000 && scene[5], "movie");
    reason(flags2 & 0x400, "flag 0x400");
    reason(phase != 2 || (flags & 9) != 9, "not open");
    bool focus = priority == level;              // or the level is in the screen's own list
    i64 count;
    if (!focus && Read(screen + 0x20D8, count) && count >= 0 && count <= 8)
        for (u32 i = 0; i < count && !focus; ++i) {
            i32 v;
            focus = Read(screen + 0x20B8 + i * 4, v) && v == level;
        }
    reason(!level || !focus, "another screen has the input");
    return camera && !others;
}

// The screen takes no input. true = the key may be written all the same (FastTalk): the key step of the game reads the buffer without asking the
// screen.
bool KeyDuringCamera(u64 cs, int step) {
    if (gRun.shutSince < 0) gRun.shutSince = gNow;
    Text t;
    u64 screen;
    const bool only = gTalkWorks && Read(cs + Cs::kScreen, screen) && Plausible(screen) && OnlyCameraShuts(screen, t);
    if (!Is(kFastTalk) || !only || gRun.bonusAt < 0 || gNow - gRun.bonusAt > kTalkSeconds) {
        TELL_ONCE(false, gRound * 4 + step, "round %d: key %d waits, the screen takes no input:%s%s", gRound, step + 1,
                  only ? " the hunter's camera" : "", t.of);
        return false;
    }
    if (step < 2 || gRun.jackpot == Maybe::No) return true;
    TELL_ONCE(false, gRound, "round %d: the last key waits for the end of the camera, because this round could reach a jackpot", gRound);
    return false;
}

// ---------- a round ----------
void OpenRound() {
    ++gRound;
    gRun.roundOpen = true;
    const double since = gRun.opened ? gNow - gRun.openAt : 0;
    if (!gRun.opened) {
        gRun.firstOpenAt = gRun.paceAt = gNow;
        gRun.paceFrame = gFrame;
    }
    ++gRun.opened;
    if (gRun.opened % 100 == 1 && gRun.opened > 1) {
        const double s = gNow - gRun.paceAt;
        Detail("pace: the last 100 rounds took %.2f s (%.0f a minute, %.0f frames a second); most GUI events %lld of 128, most rewards that waited "
               "%lld of 19",
               s, s > 0 ? 6000 / s : 0, s > 0 ? static_cast<double>(gFrame - gRun.paceFrame) / s : 0, static_cast<long long>(gRun.mostEvents),
               static_cast<long long>(gRun.mostPopups));
        gRun.paceAt = gNow;
        gRun.paceFrame = gFrame;
        gRun.mostEvents = gRun.mostPopups = -1;
    }
    const i64 frames = gFrame - gRun.openFrame;
    gRun.openAt = gNow;
    gRun.openFrame = gFrame;
    gRun.ours = gRun.lastOurs = gRun.jackpotAfterOurs = false;
    gRun.mask = 0;

    const u8 a = C<u8>(Cs::kAnswer), b = C<u8>(Cs::kAnswer + 1), c = C<u8>(Cs::kAnswer + 2);
    Save save;
    const bool read = ReadSave(save);
    gFuel.choice = read ? save.choice : -1;
    if (a > 2 || b > 2 || c > 2 || a == b || b == c || a == c) return STOP(kOddValue, "the answer %d %d %d is not 0, 1, 2 in some order", a, b, c);
    if (!read) return STOP(kNoSave, "the save data could not be read at the start of a round");

    // A round without a miss gives the reward of lane 0 with a bonus, else of lane 1.
    const u8 bonus = C<u8>(Cs::kBonus);
    const u32 lane = Cs::kLanes + (bonus == 1 ? 0 : 1) * kEntrySize;
    const i32 reward = C<i32>(lane + 8);
    Text t;
    gRun.jackpot = JackpotPossible(save, bonus != 0, t);
    if (!LogHasRoom(!InItemLog(reward), save.choice, gRun.jackpot, t))
        return STOP(kLogFullInRound, "the item log could pass its 44 places (%s)", t.of);
    Detail("round %d: answer %d%d%d, item %d x%d, %s; mode %u, fuel %d + %d (took %d + %d, x%u), %.0f ms / %lld frames after the last one", gRound, a,
           b, c, reward, C<i32>(lane + 0xC), t.of, save.mode, save.natural, save.stored, TakesFuel(save) ? C<i32>(Cs::kTakenNatural) : 0,
           TakesFuel(save) ? C<i32>(Cs::kTakenStored) : 0, LiveFuel(save.choice), since * 1000, static_cast<long long>(gRun.opened > 1 ? frames : 0));
    gRun.ours = true;                            // counted when its first key is written
}

void CloseRound(u32 state) {
    const u8 hits = C<u8>(Cs::kHits);
    gRun.lastOurs = gRun.ours && gRun.mask == 7;
    if (gRun.lastOurs && hits == 3) ++gRun.perfect;
    if (!gRun.lastOurs || hits != 3)
        Detail("round %d is over in state %u: %d hits, keys of the mod 0x%X%s", gRound, state, hits, gRun.mask,
               gRun.lastOurs ? "" : " (not all of them)");
    gRun.roundOpen = gRun.ours = false;
    gRun.mask = 0;
}

void PressKey(u64 cs, u8 step, u32 mask) {
    if (mask & ~gRun.mask) {
        gRun.ours = false;
        return Detail("round %d: a key was pressed by hand; this round is yours", gRound);
    }
    if (step > 2 || !(C<float>(Cs::kLock) <= 0) || !(C<float>(Cs::kChatter) <= 0) || C<u8>(Cs::kDialog) == 1) return;
    if (C<u8>(Cs::kBuffer) != 0xFF) return;      // a key pressed by hand during the result: the game takes it first
    const u8 key = C<u8>(Cs::kAnswer + step);
    if (key > 2 || mask & 1u << key) {
        gRun.ours = false;
        return Detail("round %d: key %d of the answer cannot be pressed (0x%X); this round is yours", gRound, key, mask);
    }
    bool camera = false;
    if (!InputOpen(cs)) {
        if (!KeyDuringCamera(cs, step)) return;
        camera = true;
    } else if (gRun.shutSince >= 0) {
        Detail("round %d: the screen takes input again after %.0f ms; %d keys were given meanwhile", gRound, (gNow - gRun.shutSince) * 1000,
               gRun.shutKeys);
        gRun.shutSince = -1;
        gRun.shutKeys = 0;
    }
    if (!EventsHaveRoom("a key")) return;
    if (step == 2 && !PopupsHaveRoom()) {
        ++gRun.popupWaits;
        return TELL_ONCE(true, 0, "round %d: the last key waits, %lld rewards wait for a pop-up", gRound, static_cast<long long>(gScreen.waiting));
    }
    if (step == 2 && !EvenRoundsAllow()) return void(++gRun.evenWaits);
    if (!Put(cs + Cs::kBuffer, key)) return STOP(kNotWritten, "a key could not be written");
    gRun.waiting = true;
    gRun.press = {gRound, step, key, gNow};
    if (step == 2 && gRun.evenAt > 0) gRun.evenTokens = std::max(0.0, gRun.evenTokens - 1);
    if (camera) {
        ++gRun.talkKeys;
        ++gRun.shutKeys;
    }
    if (!gRun.mask) ++gRun.rounds;
    gRun.mask |= 1u << key;
}

// The key of an earlier frame. true = nothing more in this frame.
bool PressStillWaits(u32 state, u8 step, u32 mask) {
    if (!gRun.waiting) return false;
    const Press p = gRun.press;
    const u8 buffer = C<u8>(Cs::kBuffer);
    if (buffer == 0xFF) {
        gRun.waiting = false;
        if (mask & 1u << p.key && (step > p.step || state != 8)) return false;
        if (!InRun(state)) StopAsLeft(state, "before a key was taken");
        else STOP(kNotTaken, "round %d: the game did not take key %d (mask 0x%X, step %d, state %u)", p.round, p.key, mask, step, state);
        return true;
    }
    if (buffer != p.key) STOP(kOddValue, "the game's key buffer changed to %d while key %d was in it", buffer, p.key);
    else if (!InRun(state)) StopAsLeft(state, "while a key was waiting");
    else if (gNow - p.at > 10) STOP(kNotTaken, "key %d was not taken in 10 s (state %u)", p.key, state);
    return true;
}

// ---------- state 5: the next run ----------
void WaitInFive(const char* what) { if (gNow - gRun.fiveSince > 5) STOP(kNoRestart, "the next run could not be started within 5 s: %s", what); }

void StateFive(u64 cs) {
    if (!gRun.seen || gRun.restartAt > 0) return;                // before the first round the player starts it
    if (!gRun.jackpotAfterOurs || (gRun.beforeFive != 4 && gRun.beforeFive != 12)) return StopAsLeft(5, "not after a jackpot of the mod");
    if (!Is(kAutoRestart) || !gRestartWorks) return STOP(kOverAfterJackpot, "AutoRestart is %s", Is(kAutoRestart) ? "not usable" : "off");

    // the conditions of the game's own start key
    if (C<u8>(Cs::kDialog) == 1) return STOP(kDialogOpen, "a dialog is open in state 5");
    if (!(C<float>(Cs::kLock) <= 0) || !(C<float>(Cs::kChatter) <= 0)) return WaitInFive("the input is locked");
    if (!InputOpen(cs)) return WaitInFive("the screen takes no input");
    if (gNow - gRun.lastRestart < 2) return STOP(kOddGame, "two restarts within 2 s");
    Save save;
    if (!ReadSave(save)) return STOP(kNoSave, "the save data could not be read before the next run");
    if (save.gauge) return STOP(kGaugeLeft, "the gauge is %d after the jackpot", save.gauge);
    const int cost = 10 * static_cast<int>(LiveFuel(save.choice));
    if (!cost) return STOP(kNoFuelNumber, "the fuel multiplier could not be read, or is not 1 to 1000");
    if (TakesFuel(save) && save.natural + save.stored < cost)
        return STOP(kOutOfFuel, "fuel %d + %d, a round costs %d", save.natural, save.stored, cost);
    Text t;
    const Maybe jackpot = JackpotPossible(save, -1, t);          // the first round of the run; it is looked at again when it begins
    if (!LogHasRoom(1, save.choice, jackpot, t)) return STOP(kLogFull, "the item log could pass its 44 places (%s)", t.of);
    // the start event hides the screen's status panel, through pointers in it: only when they were seen to be good in this frame
    if (gScreenWorks && (!gScreen.read || !gScreen.panelReady))
        return STOP(kNoScreen, "the Steamworks screen could not be checked (%s)", gScreen.read ? "its panel is not set up" : gScreen.why);

    // as the start key; with FastJackpot the shorter wait that the game itself uses before a round it starts on its own
    float lock = C<float>(Cs::kStartLock);
    const float shorter = C<float>(Cs::kResultLock);
    if (!(lock >= 0 && lock <= 5)) return STOP(kOddValue, "cs+0x464 is %g", lock);
    if (Is(kFastJackpot)) {
        if (!(shorter >= 0 && shorter <= 5)) return STOP(kOddValue, "cs+0x468 is %g", shorter);
        lock = std::min(lock, shorter);
    }
    if (!Put(cs + Cs::kLock, lock) || !Put(cs + Cs::kState, 6u)) return STOP(kNotWritten, "the next run could not be written");
    Call<void>(kPlaySound, cs, Exe() + kStartSound);
    Call<void>(kStartEvent, cs);
    gRun.restartAt = gRun.lastRestart = gNow;
    gRun.jackpotAfterOurs = false;
    ++gRun.restarts;
    Detail("next run started like the start key does: fuel %d + %d, a round costs %d, %s, wait %g s, %lld rewards wait", save.natural, save.stored,
           TakesFuel(save) ? cost : 0, t.of, lock, static_cast<long long>(gScreen.waiting));
}

// ---------- state 12: the jackpot ----------
void SkipMovie() {
    const i32 step = C<i32>(Cs::kJackpotStep);
    if (!Is(kSkipResults) || !gSkipWorks || !gRun.lastOurs || gRun.skipDone || !step) return;
    const auto give_up = [](const char* why) {
        gRun.skipDone = true;
        Detail("jackpot movie: not skipped, %s", why);
    };
    const auto wait = [](const char* why) { TELL_ONCE(true, reinterpret_cast<i64>(why), "jackpot movie: the skip waits, %s", why); };
    if (step != 1) return give_up("it is over");
    u64 stage, table, movie, stream, gui, fade;
    i32 now;
    if (!Read(Exe() + kStage, stage) || !Plausible(stage) || !Read(stage, table) || table != Exe() + kStageTable || !Read(stage + 0x3E4, now))
        return wait("the stage cannot be read");
    if (now != gRun.movieStep) {
        gRun.movieStep = now;
        if (now == 2) gRun.movieSince = gNow;
    }
    if (now == 0 || now == 3) return give_up("there is none, or it is ending");
    if (now != 2) return;                        // it is being loaded
    const double playing = gNow - gRun.movieSince;
    if (!Is(kFastJackpot) && playing < 0.2) return;
    u8 skipped, alive, busy;
    float at, seconds;
    if (!Read(stage + 0x438, skipped)) return wait("the flag cannot be read");
    if (skipped) return give_up("the skip runs already");
    if (!Read(stage + 0x4B0, movie) || !Plausible(movie) || !Read(movie, table) || table != Exe() + kMovieTable || !Read(movie + 0xC, alive) ||
        !(alive & 0xE) || !Read(movie + 0x138, stream) || !stream || !Read(movie + 0x178, at))
        return wait("the movie cannot be read");
    if (!Read(Exe() + kGui, gui) || !Plausible(gui) || !Read(gui + 0x146CA, busy) || busy) return wait("the game does not take the skip key now");
    if (!Read(Exe() + kFade, fade) || !Plausible(fade) || !Read(fade, table) || table != Exe() + kFadeTable || !Read(Exe() + kFadeSeconds, seconds))
        return wait("the fade cannot be read");
    const i32 frame = std::isfinite(at) && at > -1e9f && at < 1e9f ? static_cast<i32>(at) : -1, frames = Call<i32>(kFrameCount, movie);
    if (frame < 0 || frames < 11 || frame > frames - 11) {       // in the last 10 frames the game ignores the key
        if (playing < 0.3 && (frame < 0 || frames < 11)) return wait("its frames are not ready yet");
        return give_up("it is about to end");
    }
    // the flag first: when it cannot be written there is no fade-out either. The game jumps to the last frame when the fade is done
    if (!Put(stage + 0x438, u8{1})) return STOP(kNotWritten, "the flag of the movie could not be written");
    Call<void>(kFadeOut, fade + 0x38, seconds, 0);
    gRun.skipDone = true;
    ++gRun.skips;
    Detail("jackpot movie: skipped like the skip key does, at frame %d of %d, %.0f ms after it began", frame, frames, playing * 1000);
}

// The draws. While too many rewards wait for a pop-up, the wait to the next draw is kept at the game's 0.4 s, so that there is none; else it is
// shortened.
void DrawsTick(u64 cs) {
    const bool hold = gScreenWorks && gJackpotWorks && ((Is(kFastWaits) && gWaitsWork) || Is(kFastJackpot));
    const bool shorten = Is(kFastJackpot) && gJackpotWorks && gScreenWorks && gRun.lastOurs;
    if (!hold && !shorten) return;
    const float wait = C<float>(Cs::kDrawWait), fast = gSettings[kFastDrawSeconds].F();
    const i32 left = C<i32>(Cs::kDrawsLeft);
    const bool draws = C<i32>(Cs::kJackpotStep) == 2 && left > 0, usual = wait <= 0.4f && left <= 2 * kMostFuel + 8;
    if (!draws || !usual || !gScreen.read) {
        if (draws) TELL_ONCE(true, 0, "jackpot: its draws are left to the game (wait %g s, %d left; %s)", wait, left, gScreen.why);
        gRun.holdSince = 0;
        return;
    }
    if (gScreen.waiting > PopupLimit()) {
        if (!hold) return;
        if (gRun.holdSince == 0) gRun.holdSince = gNow;
        if (gNow - gRun.holdSince > 30)
            return STOP(kNotCleared, "%lld rewards still wait for a pop-up after 30 s; the game goes on drawing by itself",
                        static_cast<long long>(gScreen.waiting));
        ++gRun.jackpotHolds;
        ++gRun.holds;
        if (wait < 0.4f && !Put(cs + Cs::kDrawWait, 0.4f)) STOP(kNotWritten, "the wait of a draw could not be written");
        return;
    }
    gRun.holdSince = 0;
    if (!shorten || !(wait > fast) || !EventsHaveRoom("a draw")) return;
    if (!Put(cs + Cs::kDrawWait, fast)) return STOP(kNotWritten, "the wait of a draw could not be written");
    ++gRun.jackpotDraws;
    ++gRun.draws;
}

// ---------- states 10, 11 and 4 after a round of the mod ----------
void EndResult(u64 cs) {
    float length[3];
    bool plays[3], any = false;
    for (u32 k = 0; k < 3; ++k) {
        const u32 at = Cs::kAnimations + k * kAnimationSize;
        const float time = C<float>(at + 0x2C);
        length[k] = C<float>(at + 0x30);
        if (C<u64>(at) != Exe() + kLaneTable || !(length[k] > 0 && length[k] <= 1) || !(time >= 0))
            return TELL_ONCE(true, 0, "result: its animations are not as expected (%g of %g s) and are left to the game", time, length[k]);
        plays[k] = time < length[k];
        any |= plays[k];
    }
    if (!any || !EventsHaveRoom("the result")) return;
    for (u32 k = 0; k < 3; ++k)
        if (plays[k] && !Put(cs + Cs::kAnimations + k * kAnimationSize + 0x2C, length[k]))
            return STOP(kNotWritten, "an animation of the result could not be written");
    ++gRun.results;
}

void EndPhase(u64 cs) {
    const float time = C<float>(Cs::kPhaseTimer);
    if (!(time > 0)) return;
    if (!(time <= 1)) return TELL_ONCE(true, 0, "state 11: its wait is %g s, not up to 1 s; it is left to the game", time);
    if (!EventsHaveRoom("state 11")) return;
    if (!Put(cs + Cs::kPhaseTimer, 0.0f)) return STOP(kNotWritten, "the wait of state 11 could not be written");
    ++gRun.phases;
}

void EndEvent(u64 cs) {
    const i32 event = C<i32>(Cs::kEvent);
    if (!Is(kFastEvents) || !gEventsWork || !gRun.lastOurs || !event || C<i32>(Cs::kEventPhase) != 1) return;
    if (event == 1 || event == 2 || event == 5 || event == 6) {  // a bonus time starts or ends: over when the hunter's action writes this byte
        if (C<u8>(Cs::kEventDone) == 1) return;
        if (!Put(cs + Cs::kEventDone, u8{1})) return STOP(kNotWritten, "the end of an event could not be written");
    } else if (event == 3 || event == 4) {                       // 3 seconds
        const float time = C<float>(Cs::kEventTimer);
        if (!(time > 0)) return;
        if (!(time <= 3)) return TELL_ONCE(true, 0, "event %d: its time is %g s, not up to 3 s; it is left to the game", event, time);
        if (!Put(cs + Cs::kEventTimer, 0.0f)) return STOP(kNotWritten, "the time of an event could not be written");
    } else return TELL_ONCE(true, event, "event %d is not known and is left to the game", event);
    ++gRun.events;
    Detail("event %d ended", event);
}

// ---------- one frame while the mod is on ----------
std::atomic<int> gQuietDraws;                    // pop-ups left out in this jackpot

void NewState(u32 before, u32 state) {
    if (state == 4) gRun.fourSince = gNow;
    if (state == 5) {
        gRun.fiveSince = gNow;
        gRun.beforeFive = before;
    }
    if (before == 12) {
        Detail("jackpot over (state %u): %d waits shortened, draws held in %d frames, %d pop-ups left out, item log %lld of 44", state,
               gRun.jackpotDraws, gRun.jackpotHolds, gQuietDraws.exchange(0), static_cast<long long>(LogCount()));
        gRun.jackpotDraws = gRun.jackpotHolds = 0;
        gRun.holdSince = 0;
    }
    if (state == 12) {
        gRun.skipDone = false;
        gRun.movieStep = -1;
        gRun.movieSince = gRun.holdSince = 0;
        gRun.jackpotDraws = gRun.jackpotHolds = 0;
        gQuietDraws = 0;
        if (gRun.lastOurs) gRun.jackpotAfterOurs = true;
        Detail("jackpot after round %d, item log %lld of 44", gRound, static_cast<long long>(LogCount()));
    }
    if (gRun.restartAt > 0 && (state == 7 || state == 8)) {
        Detail("the next run began %.0f ms later", (gNow - gRun.restartAt) * 1000);
        gRun.restartAt = 0;
    }
    if (before <= 14 && (state == 4 || state == 5))
        Detail("state %u -> %u: event %d in phase %d, bonus type %d, box was full %d", before, state, C<i32>(Cs::kEvent), C<i32>(Cs::kEventPhase),
               C<i32>(Cs::kBonusType), C<u8>(Cs::kBoxFull));
}

void Play() {
    u64 facility, table;
    if (!Read(Exe() + kFacility, facility)) return CannotRead("sFacility");
    if (!facility) {
        RestoreFuel("left the Steamworks");
        RestoreWaits("left the Steamworks");
        RestorePopups("left the Steamworks");
        if (gRun.seen) STOP(kLeft, "sFacility is 0: the Steamworks was left");
        return;
    }
    const u64 cs = facility + 0x348;
    if (!Plausible(facility) || !Read(cs, gCs)) return CannotRead("the Steamworks object");
    std::memcpy(&table, gCs, sizeof table);
    if (table != Exe() + kSteamTable) return CannotRead("the Steamworks object (it is another one)");
    const u32 state = C<u32>(Cs::kState);
    gRun.logShown = static_cast<int>(std::clamp<i64>(LogCount(), -1, 999));
    if (!LookAtScreen(cs, state)) return;
    const u8 step = C<u8>(Cs::kStep);
    const u32 mask = C<u32>(Cs::kMask);
    WaitsTick(cs, state);
    PopupsTick(state);
    FuelTick(state);
    if (PressStillWaits(state, step, mask)) return;

    if (state > 14) return CannotRead("the state");
    if (state != gRun.state) {
        NewState(gRun.state, state);
        gRun.state = state;
    }
    gRun.mostEvents = std::max(gRun.mostEvents, WaitingEvents());
    if (gRun.restartAt > 0 && gNow - gRun.restartAt > 1) return STOP(kRestartNotTaken, "no new round within 1 s of the restart (state %u)", state);
    if (state == 5) {
        gRun.roundOpen = false;
        return StateFive(cs);
    }
    if (!InRun(state)) {
        gRun.roundOpen = false;
        if (gRun.seen) return StopAsLeft(state, "the rounds were left");
        RestoreWaits("outside of the rounds");
        return RestorePopups("outside of the rounds");
    }
    if (state == 4) {                            // the game goes on by itself, to 6 or 5
        if (gRun.roundOpen) CloseRound(state);
        if (const i32 event = C<i32>(Cs::kEvent); event == 1 || event == 5) gRun.bonusAt = gNow;         // a bonus time starts
        return EndEvent(cs);
    }
    gRun.seen = true;
    if (state == 12) SkipMovie();
    if (state != 7 && state != 8) {
        if (gRun.roundOpen) CloseRound(state);
        if (!Is(kOn)) return;
        if (state == 12) DrawsTick(cs);
        else if (gRun.lastOurs && state == 10 && Is(kFastResult) && gResultWorks) EndResult(cs);
        else if (gRun.lastOurs && state == 11 && Is(kFastJackpot) && gJackpotWorks) EndPhase(cs);
        return;
    }
    if (!gRun.roundOpen) {
        if (step || mask & 7) return TELL_ONCE(false, gRound, "switched on in the middle of a round: it is yours");
        OpenRound();
    }
    if (state == 8 && gRun.ours) PressKey(cs, step, mask);
}

// ---------- QuietRankSixDraws ----------
constexpr u8 kAddPopupStart[] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57,
                                 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30};
bool gQuietReady;
std::atomic<bool> gQuiet;
std::atomic<double> gQuietSeen;                  // the last tick: when there are none any more, nothing is left out
void (*gAddPopup)(u64 screen, u64 item);

void OnAddPopup(u64 screen, u64 item) {
    if (gQuiet && item && *reinterpret_cast<const i32*>(item + 0x10) == 6 && Seconds() - gQuietSeen < 1.5) {
        ++gQuietDraws;
        return;
    }
    gAddPopup(screen, item);
}

void InstallQuiet() {
    u8 now[sizeof kAddPopupStart];
    if (!Is(kQuietDraws) || !gFuelWorks) return;
    if (!Read(Exe() + kAddPopup, now) || std::memcmp(now, kAddPopupStart, sizeof now) != 0)
        return Log("QuietRankSixDraws is not used: another mod has changed the function exe+0x%llX", static_cast<unsigned long long>(kAddPopup));
    HookSpot spot{Exe() + kAddPopup, {}, 10};
    std::memcpy(spot.start, kAddPopupStart, sizeof spot.start);
    HookRequest hook{spot, reinterpret_cast<void*>(&OnAddPopup), reinterpret_cast<void**>(&gAddPopup), "reward pop-ups", HookState::Busy};
    gQuietReady = InstallHooks(&hook, 1);
}

// ---------- the text of this frame ----------
bool FastNow() {
    return Is(kFastJackpot) || (Is(kFastWaits) && gWaitsWork) || (Is(kFastResult) && gResultWorks) || (Is(kFastEvents) && gEventsWork) ||
           (Is(kFastTalk) && gTalkWorks);
}

void AddFuel(Text& t, bool ja) {
    const int want = WantedFuel(), cost = 10 * want;
    if (want == kGameFuel && (!gFuelWorks || gFuel.live == kGameFuel)) return;
    if (!gFuelWorks) return t.Add("%s", ja ? "、燃料の倍率は使えません（わけは記録のファイルに）" : ", the fuel multiplier cannot be used (see the log file)");
    if (gFuel.choice == 0) return t.Add(ja ? "、燃料の倍率 ×%d は、ゲームで燃料 10 倍を選んだときに効きます" : ", fuel x%d works with the game's x10 fuel choice", want);
    if (gFuel.live != want)
        t.Add(ja ? "、燃料 ×%d は回の切れ目で切り替えます（いまは ×%d）" : ", fuel x%d from the next break between rounds (now x%d)", want,
              gFuel.live);
    else {
        t.Add(ja ? "、燃料 ×%d（1 回 " : ", fuel x%d (", want);
        if (cost >= 1000) t.Add("%d,%03d", cost / 1000, cost % 1000);
        else t.Add("%d", cost);
        t.Add("%s", ja ? "）" : " a round)");
    }
    if (want < gSettings[kFuel].I()) t.Add("%s", ja ? "（この起動では 18 まで。わけは記録に）" : " (at most 18 in this session; see the log)");
}

void AddCounts(Text& t, bool ja) {
    const Run& r = gRun;
    t.Add(ja ? "これまでに %d 回分を押しました" : "rounds pressed: %d", r.rounds);
    if (r.skips || r.restarts)
        t.Add(ja ? "。大当たりの動画を %d 回飛ばし、%d 回続けて始めました" : ", jackpot movies skipped: %d, restarts: %d", r.skips, r.restarts);
    if (r.logShown >= 0) t.Add(ja ? "。もらった品の一覧は %d/44" : ", item log %d/44", r.logShown);
}

void ShowText() {
    if (!Is(kShowStatus) || (!Is(kOn) && gNow >= gFlashUntil)) {
        gShown[0] = 0;
        return SetOverlay(nullptr);
    }
    if (!Is(kOn)) std::snprintf(gShown, sizeof gShown, "%s", gFlash);
    else {
        const bool ja = Japanese();
        Text t;
        t.Add(ja ? "%s：入%s" : "%s: ON%s", In(kTitle), !FastNow() ? "" : ja ? "、速く回す" : ", fast");
        AddFuel(t, ja);
        t.Add("%s", ja ? "（" : " (");
        if (!gRun.seen) {
            char key[48];
            KeyName(gSettings[kToggleKey].I(), key, sizeof key);
            t.Add("%s", ja ? "蒸気機関を始めると、最初のキーから押します" : "starts pressing at the first key of the next round");
            if (gSettings[kToggleKey].I()) t.Add(ja ? "。%s で切" : ". %s turns it off", key);
        } else {
            if (gRun.state == 4 && gNow - gRun.fourSince > 10)
                t.Add("%s", ja ? "結果のあとの場面で 10 秒以上止まっています。画面の会話などを進めてください。" :
                                 "waiting for more than 10 s after the result: please go on with the dialog on screen. ");
            else if (gRun.roundOpen && !gRun.ours)
                t.Add("%s", ja ? "この回は押しません。この回はご自分で押してください。" : "this round is left to you. ");
            AddCounts(t, ja);
        }
        t.Add("%s", ja ? "）" : ")");
        std::memcpy(gShown, t.of, sizeof gShown);
    }
    SetOverlay(Draw);
}

// ---------- the mod ----------
bool gUseless;                                   // it cannot be used in this start of the game
void Changed() {
    // the ini file: its two values for the start of the game count when they change
    static double startOn = 0, startFuel = kGameFuel;
    if (gSettings[kStartOn].value != startOn) gSettings[kOn].value = startOn = gSettings[kStartOn].value;
    if (gUseless) gSettings[kOn].value = 0;
    if (gSettings[kStartFuel].value != startFuel) gSettings[kFuel].value = startFuel = gSettings[kStartFuel].value;
    // the menu has one box for these seven
    static double shown = 1;
    constexpr int kParts[] = {kSkipResults, kFastWaits, kFastJackpot, kFastEvents, kFastResult, kFastPopups, kFastTalk};
    Setting& box = gSettings[kFast];
    if (box.value != shown) {                    // a click, or "Reset to default"
        for (const int k : kParts) gSettings[k].value = box.value;
        SettingChanged();
    }
    int on = 0;
    for (const int k : kParts) on += Is(k);
    box.value = shown = on == static_cast<int>(std::size(kParts)) ? 1 : on ? kSome : 0;
}

void Switched(bool on) {                         // by the key, the menu or the ini file
    Text t;
    if (on) gRun = {};
    else Summary(t);
    Detail("switched %s%s%s", on ? "on: it begins at the first key of the next round" : "off", on ? "" : "; ", t.of);
    if (!on) Flash(nullptr, 3);
}

bool TogglePressed() {                           // asked directly: it also counts while the chat or the menu is open, as in the other version
    static bool was;
    const auto down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    const int key = gSettings[kToggleKey].I();
    DWORD process = 0;
    if (const HWND front = GetForegroundWindow()) GetWindowThreadProcessId(front, &process);
    const bool now = process == GetCurrentProcessId() && key & 0xFF && down(key & 0xFF) && (!(key & kCtrl) || down(VK_CONTROL)) &&
                     (!(key & kShift) || down(VK_SHIFT)) && (!(key & kAlt) || down(VK_MENU));
    const bool pressed = now && !was;
    was = now;
    return pressed;
}

void Tick() {
    gNow = Seconds();
    ++gFrame;
    gQuiet = gQuietReady && Is(kOn) && Is(kQuietDraws) && gFuelWorks && gFuel.choice == 1 && gFuel.written > kGameFuel && gFuel.live == gFuel.written;
    gQuietSeen = gNow;
    if (TogglePressed()) gSettings[kOn].value = !Is(kOn);
    if (Is(kOn) != gWasOn) Switched(gWasOn = Is(kOn));
    if (Is(kOn)) Play();
    const bool on = Is(kOn);
    if (!on) gQuiet = false;
    // tried again in every frame until it is done
    if (!on || gSettings[kFuel].I() == kGameFuel || !gFuelWorks) RestoreFuel(on ? "FuelMultiplier is 10" : "off");
    if (!on || !Is(kFastWaits)) RestoreWaits(on ? "FastWaits is off" : "off");
    if (!on) RestorePopups("off");
    ShowText();
}

void CheckFuel() {
    i32 fuel[2];
    const auto good = [](i32 f) { return f >= 1 && f <= kMostFuel; };
    if (!AllAsExpected(kCostCode, "fuel")) return;
    if (!Read(Exe() + kFuelTable, fuel) || !good(fuel[0]) || !good(fuel[1])) return Log("fuel: the game's table of multipliers is not as expected");
    gCostWorks = true;
    gFuel.live = fuel[1];
    gFuelWorks = AllAsExpected(kFuelCode, "FuelMultiplier") && fuel[0] == 1;
    if (fuel[0] == 1 && fuel[1] == kGameFuel) return;
    Log("fuel: the game's table of multipliers holds %d and %d, not 1 and 10%s", fuel[0], fuel[1],
        gFuelWorks ? "; it is put back when nothing depends on it" : "");
    if (gFuelWorks) gFuel.written = fuel[1];     // left there by the SharpPluginLoader version, for example; the game never writes it
}

// ---------- when the mod cannot be used in this start of the game ----------
const char* CannotBeUsed(bool ja) {
    if (!gUseless) return nullptr;
    return ja ? "起動のときの確かめで、使えないと分かりました。わけは SteamAutoPress.log に出ています。" :
                "Its startup check failed, so it cannot be used. SteamAutoPress.log says why.";
}

void OffTick() {                                 // the key still says why nothing happens
    if (!TogglePressed() || !Is(kShowStatus)) return;
    const char* const text = Japanese() ? "蒸気機関を自動で押す：使えません（ゲームの版か中身が違います。わけは SteamAutoPress.log に書いてあります）" :
                                          "Steamworks Auto Press: cannot be used (this game version is not supported, or the game code differs; "
                                          "see SteamAutoPress.log)";
    Notice(text, text, 10);                      // in the language of the status text
}

bool Start() {
    u32 header, size;
    if (Read(Exe() + 0x3C, header) && Read(Exe() + header + 0x50, size) && size > 0x1000 && size < 0x10000000) gImageSize = size;
    if (!AllAsExpected(kKeyCode, "keys") || !StateAt(8, 0x667416, "keys")) {
        gUseless = true;
        gSettings[kOn].value = 0;
        return false;
    }

    CheckFuel();
    float seconds;
    gRestartWorks =
        gCostWorks && AllAsExpected(kRestartCode, "AutoRestart") && StateAt(4, 0x666EFD, "AutoRestart") && StateAt(5, 0x666FA4, "AutoRestart");
    gSkipWorks = AllAsExpected(kSkipCode, "SkipResults") && StateAt(12, 0x667DEB, "SkipResults") &&
                 AsExpected(Pointer{static_cast<u32>(kStageTable) + 6 * 8, 0x1A84140}, "SkipResults") && Read(Exe() + kFadeSeconds, seconds) &&
                 seconds > 0 && seconds < 2;
    gTablesWork = AllAsExpected(kTableCode, "reward tables");
    gGaugeWorks = AllAsExpected(kGaugeCode, "gauge");
    gSeasonWorks = gTablesWork && AllAsExpected(kSeasonCode, "season");

    gEventListWorks = AllAsExpected(kEventListCode, "GUI events");
    gScreenWorks = gImageSize && AllAsExpected(kScreenCode, "Steamworks screen") && AllAsExpected(kScreenPointers, "Steamworks screen");
    gJackpotWorks = gEventListWorks && AllAsExpected(kJackpotCode, "FastJackpot") && StateAt(10, 0x667B9C, "FastJackpot") &&
                    StateAt(11, 0x667DA4, "FastJackpot") && StateAt(12, 0x667DEB, "FastJackpot");
    gWaitsWork = gEventListWorks && gScreenWorks && gJackpotWorks && AllAsExpected(kWaitCode, "FastWaits"); // it needs the hold of the draws, too
    float one, half;
    gResultWorks = gEventListWorks && AllAsExpected(kResultCode, "FastResult") && AllAsExpected(kResultPointers, "FastResult") &&
                   StateAt(10, 0x667B9C, "FastResult") && Read(Exe() + 0x2E4FE58, one) && one == 1;
    gEventsWork = AllAsExpected(kEventCode, "FastEvents") && StateAt(4, 0x666EFD, "FastEvents");
    gFastPopupsWork = gScreenWorks && AllAsExpected(kFastPopupCode, "FastPopups") && AllAsExpected(kFastPopupPointers, "FastPopups") &&
                      Read(Exe() + 0x2E4FE54, half) && half == 0.5f;
    gTalkWorks = gScreenWorks && AllAsExpected(kTalkCode, "FastTalk") && AllAsExpected(kTalkPointers, "FastTalk");
    InstallQuiet();
    Detail("works: restart %d, movie %d, tables %d, gauge %d, season %d, fuel %d, waits %d, jackpot %d, result %d, events %d, pop-ups %d, camera %d, "
           "quiet %d",
           gRestartWorks, gSkipWorks, gTablesWork, gGaugeWorks, gSeasonWorks, gFuelWorks, gWaitsWork, gJackpotWorks, gResultWorks, gEventsWork,
           gFastPopupsWork, gTalkWorks, gQuietReady);
    gWasOn = Is(kOn);
    gStarted.store(true, std::memory_order_release);
    return true;
}

void State(char* to, int size, bool ja) {        // only when something cannot be used; the menu asks from its own thread
    if (!gStarted.load(std::memory_order_acquire)) return;
    const bool fast = gSkipWorks && gWaitsWork && gJackpotWorks && gEventsWork && gResultWorks && gFastPopupsWork && gTalkWorks;
    if (fast && gFuelWorks) return;
    const Words fuel{"The fuel multiplier cannot be used now. ", "燃料の倍率は、いまは使えません。"},
        part{"A part of the fast mode cannot be used now. The rest works. ", "「速く回す」の一部は、いまは使えません。残りは働きます。"};
    const auto text = [&](const Words& w) { return ja ? w.ja : w.en; };
    std::snprintf(to, static_cast<std::size_t>(size), "%s%s%s", fast ? "" : text(part), gFuelWorks ? "" : text(fuel),
                  ja ? "わけは SteamAutoPress.log に出ています。" : "SteamAutoPress.log says why.");
}

void Stopped() {                                 // the SharpPluginLoader version is there now
    gNow = Seconds();
    gQuiet = false;
    RestoreFuel("this version stops");           // in a round it stays; the other version puts it back
    RestoreWaits("this version stops");
    RestorePopups("this version stops", true);
    SetOverlay(nullptr);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SteamAutoPress", .version = MOD_VERSION, .splDll = "SteamAutoPress.dll",
    .titleEn = "Steamworks Auto Press", .titleJa = "蒸気機関を自動で押す",
    .aboutEn = "Presses the right Steamworks keys for you. Ctrl + End switches it too, unless you changed the key.",
    .aboutJa = "蒸気機関の正しいキーを、代わりに押します。変えていなければ、Ctrl + End でも切り替わります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stopped, .offTick = OffTick, .changedWhileOff = true};
