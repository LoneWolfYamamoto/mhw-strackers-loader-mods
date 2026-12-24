// lwy_pad.h - the bits for PadDown / PadPressed / PadReleased of lwy_game.h. The same numbers as SharpPluginLoader's Button.
#pragma once
#include <cstdint>

namespace lwy {

enum Pad : std::uint32_t {
    kPadShare = 0x1, kPadL3 = 0x2, kPadR3 = 0x4, kPadOptions = 0x8,                              // Xbox: Back, left stick, right stick, Start
    kPadUp = 0x10, kPadRight = 0x20, kPadDown = 0x40, kPadLeft = 0x80,
    kPadL1 = 0x100, kPadR1 = 0x200, kPadL2 = 0x400, kPadR2 = 0x800,                              // LB, RB, LT, RT
    kPadTriangle = 0x1000, kPadCircle = 0x2000, kPadCross = 0x4000, kPadSquare = 0x8000,         // Y, B, A, X
    kPadLeftStickUp = 0x10000, kPadLeftStickRight = 0x20000, kPadLeftStickDown = 0x40000, kPadLeftStickLeft = 0x80000,
    kPadRightStickUp = 0x100000, kPadRightStickRight = 0x200000, kPadRightStickDown = 0x400000, kPadRightStickLeft = 0x800000,
};

}  // namespace lwy
