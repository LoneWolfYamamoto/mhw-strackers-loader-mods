// lwy_shared.h - what the DLLs of this author share inside one game. A FIXED AGREEMENT between all versions of the base:
// never change the names, the order or the types below. New fields go behind the old ones (into "reserved"); then raise kProtocol, unless 0 means "not
// known" in the new field, so that DLLs from before it go on side by side with the new ones.
//
// The section "Local\LoneWolfYamamoto.MHW.Shared.<process id>" holds one pointer to a Shared block. The DLL that finds 0 there makes the
// block (64 KB, so that new fields are zeros there too) with VirtualAlloc and puts it in with one exchange. The block is never freed.
// All DLLs are pinned, so pointers stay good.
#pragma once
#include "lwy_base.h"

namespace lwy {

constexpr std::uint32_t kSharedMagic = 0x3259574C, kProtocol = 2;       // "LWY2"
constexpr std::uint32_t kMenuVersion = 10;                              // raise with every change of the menu

struct SharedMod {                      // one per DLL, lives in that DLL
    std::uint32_t size, protocol, menuVersion, settingSize;             // sizeof(SharedMod), kProtocol, kMenuVersion, sizeof(Setting)
    const char *name, *version, *titleEn, *titleJa, *aboutEn, *aboutJa;
    Setting *settings, *extra;          // the mod's own table, and the base's (WriteLog)
    std::uint32_t settingCount, extraCount;
    std::atomic<std::uint32_t> changed; // raised by the menu after it changed a value: the owner calls changed() and saves its ini
    std::atomic<std::uint32_t> state;   // State
    std::atomic<std::uint32_t> ticks;   // raised every frame
    std::uint32_t offAtStart;           // 1 = "Enabled" was off when the mod started
    std::atomic<OverlayFn> overlay;     // SetOverlay(). Called by the DLL that has the menu while the state is Working
    std::atomic<std::uint32_t> overlayError;    // raised by that DLL: the error code of a crash inside of the overlay. Then it is not called any more
    std::uint32_t reserved0;
    std::uint64_t overlayErrorAt;       // where, written before overlayError
    std::uint64_t panelErrorAt;         // the same for a crash inside of a Panel, see also Setting::panelError
    std::atomic<std::uint32_t> panelError;
    std::uint32_t reserved[5];
};
enum State : std::uint32_t { Waiting = 0, Working = 1, Off = 2, StoppedForSpl = 3 };    // Off: start() said no

struct SharedNotice { std::uint32_t number; float seconds; char en[192], ja[192]; };
struct SharedOffer { std::atomic<const char*> name; std::atomic<void*> thing; };

struct Shared {
    std::uint32_t magic, protocol;
    SRWLOCK lock;                       // for notices and for adding mods and offers
    std::atomic<std::uint32_t> modCount;
    std::atomic<std::uint32_t> host;    // index + 1 of the mod whose DLL runs the menu; 0 = none yet. Set once
    std::atomic<std::uint32_t> menuOpen;
    std::uint32_t noticeCount;          // number of the last notice; notice n is in notices[n % 16]
    std::atomic<SharedMod*> mods[128];
    SharedNotice notices[16];
    SharedOffer offers[128];
    // [exe+0x...] places several DLLs write: the last value written to hunter+0xE180 (see lwy_game.h, SpeedFactor)
    float speedWritten;
    std::uint32_t speedTurn;
    float speedGame;                    // the game's own number, before the first of them multiplied
    std::uint32_t speedIn;              // so many of them are in speedWritten
    std::atomic<std::uint32_t> language;    // of the menu: 0 = nobody has looked yet, 1 = English, 2 = Japanese. See MenuJapanese()
    std::atomic<std::uint32_t> takesKey;    // 1 = MenuTakesKey()
    std::uint64_t reserved[62];
};

void PlaceName(std::uint64_t address, char* to, int size);     // "Some.dll+0x1234", for the log

Shared* SharedBlock();                  // null when it could not be made
// LoneWolfMenu.ini next to the DLLs. IniValue: the text of a key without the comment behind it. ReadLanguage: true = Japanese. "auto"
// in the file is the language of Windows; without a word there the menu is in English, as in the SharpPluginLoader versions
void IniValue(const wchar_t* file, const wchar_t* key, char (&to)[64]);
bool ReadLanguage(const wchar_t* file);
void TellLanguage(bool japanese);       // to all DLLs
const SharedMod* OwnRecord();
int OwnIndex();                         // place in Shared::mods, -1 = not in there

}  // namespace lwy
