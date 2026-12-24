// lwy_menu.h - the F5 menu (Dear ImGui). It is built into every DLL; one of them runs it for all (Shared::host).
#pragma once
#include "lwy_shared.h"

namespace lwy {
// Called by the base in every DLL, once per frame in the game's main thread, before the game's own update (also when the mod itself is off).
void MenuTick();
// The settings of the menu itself (key, language, size) are in LoneWolfMenu.ini next to the DLLs; only the host writes it.
}  // namespace lwy
