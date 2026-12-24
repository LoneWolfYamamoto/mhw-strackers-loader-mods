// SnS Slinger Burst First (SnsBurstFirst), the version for Stracker's Loader.
//
// While the own hunter has Sword & Shield drawn, the slinger starts in Slinger Burst mode instead of normal fire.
//
// The game keeps the slinger mode of Sword & Shield in one byte of the weapon object (+0x20F0: 0 = normal fire, 1 = Slinger Burst) and
// whether the weapon is drawn in one byte of the hunter (+0x76A8: 1 = drawn). Sheathing puts the mode back to normal fire. Each time the
// drawn byte changes to 1, the mode byte is read once; if it is 0, 1 is written, once. So a switch back to normal fire by hand is kept
// until the weapon is sheathed. A switch by hand (actions 3:136 and 3:135) is remembered until a real sheathe (action 3:6, 3:9 or 3:10, or
// not drawn for half a second), so a short flicker of the drawn byte does not cause a second write.
#include "../../base/lwy_game.h"

#include <iterator>

namespace {

using namespace lwy;

constexpr std::uint64_t kDrawn = 0x76A8, kMode = 0x20F0;
constexpr std::uint8_t kNormal = 0, kBurst = 1, kIsDrawn = 1;
constexpr int kSwordAndShield = 1, kMaxFailures = 5;
constexpr double kSheathedSeconds = 0.5;

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる",
     .helpEn = "A change works from the next time you draw.", .helpJa = "入り切りは、次に抜いたときから効きます。"},
    {.section = "Settings", .key = "ToggleKey", .kind = Kind::Key, .flags = kIniOnly, .en = "Key that switches the mod on and off",
     .ja = "入り切りのキー", .helpEn = "For example F7 or Ctrl+End; none = no key."},
    {.section = "Settings", .key = "ShowToggleMessage", .flags = kIniOnly, .value = 1, .en = "Show a message on the screen when the key is pressed",
     .ja = "キーを押したときに知らせる"},
};
Setting &gEnabled = gSettings[0], &gToggleKey = gSettings[1], &gToggleMessage = gSettings[2];

// what is known about the hunter; only used in the game's thread
std::uint64_t gPlayer;
bool gKnown, gWasDrawn, gByHand;
double gNotDrawnSince;
int gFailures;
std::uint64_t gCheckAddress;       // detail log: the mode byte half a second after a write
double gCheckAt;

void Forget() {
    gPlayer = 0;
    gKnown = gWasDrawn = gByHand = false;
    gNotDrawnSince = 0;
    gCheckAddress = 0;
}

void OnDrawn(std::uint64_t weapon) {
    std::uint8_t mode;
    if (!Read(weapon + kMode, mode)) {
        Detail("drawn, but the mode byte could not be read");
        return;
    }
    if (mode == kBurst) {
        Detail("drawn: the slinger is already in Slinger Burst mode");
        return;
    }
    if (mode != kNormal) {
        Detail("drawn: the mode byte holds %u; not touching it", mode);
        return;
    }
    if (Write(weapon + kMode, kBurst)) {
        gFailures = 0;
        gCheckAddress = weapon + kMode;
        gCheckAt = Seconds() + 0.5;
        Detail("drawn: switched the slinger to Slinger Burst");
    } else if (++gFailures == kMaxFailures) {
        Log("the mode byte could not be written %d times; nothing more is written until the game is restarted", kMaxFailures);
    }
}

void LookAtKey() {
    if (!gToggleKey.I() || !KeyPressed(gToggleKey.I())) return;
    gEnabled.value = !gEnabled.On();
    SettingChanged();
    Log(gEnabled.On() ? "turned on with the key" : "turned off with the key");
    if (gToggleMessage.On()) Notice(gEnabled.On() ? "SnS Burst First: ON" : "SnS Burst First: OFF", gEnabled.On() ? "片手剣の強化撃ち優先：入" : "片手剣の強化撃ち優先：切");
}

void Tick() {
    LookAtKey();
    const std::uint64_t player = MainPlayer();
    const std::uint64_t weapon = player ? WeaponOf(player) : 0;
    if (WeaponType(weapon) != kSwordAndShield) {
        Forget();
        return;
    }
    if (player != gPlayer) {
        Forget();
        gPlayer = player;
        Detail("own hunter with Sword & Shield found");
    }
    const double now = Seconds();
    if (gCheckAddress && now >= gCheckAt) {
        std::uint8_t mode;
        if (gCheckAddress == weapon + kMode && Read(gCheckAddress, mode))
            Detail("half a second later the mode byte is %u (%s)", mode, mode == kBurst ? "still Slinger Burst" : "not Slinger Burst");
        gCheckAddress = 0;
    }

    Action action;
    if (CurrentAction(player, action) && action.set == 3) {
        if (action.id == 136 || action.id == 135) {
            if (!gByHand) Detail("switched by hand (action 3:%d); not touching the mode until the weapon is sheathed", action.id);
            gByHand = true;
        } else if (action.id == 6 || action.id == 9 || action.id == 10) {
            if (gByHand) Detail("sheathed (action 3:%d)", action.id);
            gByHand = false;
        }
    }

    std::uint8_t byte;
    if (!Read(player + kDrawn, byte)) {
        gKnown = false;
        return;
    }
    const bool drawn = byte == kIsDrawn;
    if (!gKnown) {              // the first reading is taken as it is
        gKnown = true;
        gWasDrawn = drawn;
        gNotDrawnSince = now;
        return;
    }
    if (!drawn) {
        if (gWasDrawn) gNotDrawnSince = now;
        if (gByHand && now - gNotDrawnSince >= kSheathedSeconds) {
            gByHand = false;
            Detail("not drawn for a while: counts as sheathed");
        }
    }
    const bool justDrawn = drawn && !gWasDrawn;
    gWasDrawn = drawn;
    if (!justDrawn) return;
    if (gByHand) Detail("drawn again right after a switch by hand; not writing");
    else if (gEnabled.On() && gFailures < kMaxFailures) OnDrawn(weapon);
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "SnsBurstFirst", .version = MOD_VERSION, .splDll = "SnsBurstFirst.dll",
    .titleEn = "SnS Slinger Burst First", .titleJa = "片手剣の強化撃ち優先",
    .aboutEn = "Drawing your Sword & Shield switches the Slinger to Slinger Burst.", .aboutJa = "片手剣を抜くと、スリンガーを強化撃ちに切り替えます。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = nullptr, .start = nullptr, .tick = Tick, .stop = nullptr};
