// lwy_imconfig.h - how Dear ImGui is built into the menu (IMGUI_USER_CONFIG). Dear ImGui's own files are used unchanged.
#pragma once

// A failed check inside ImGui must not end the game, and it must not go on either: it leaves the frame (see Guarded in lwy_menu.cpp).
// Of the check only its place gets into the DLL, without a folder.
namespace lwy::menu { [[noreturn]] void ImGuiFailed(const char* file, int line); }
#define IM_ASSERT(e) ((e) ? static_cast<void>(0) : lwy::menu::ImGuiFailed(__FILE_NAME__, __LINE__))

#define IMGUI_DISABLE_OBSOLETE_FUNCTIONS
#define IMGUI_DISABLE_DEMO_WINDOWS
#define IMGUI_DISABLE_DEBUG_TOOLS
#define IMGUI_DISABLE_FILE_FUNCTIONS                      // no ini, no log
#define IMGUI_DISABLE_TIME_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS
#define IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS   // the clipboard can make the game wait for another program
#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
#define IMGUI_DISABLE_DEFAULT_FONT_BITMAP                 // the vector font is only used when no font of Windows is found
#define IMGUI_IMPL_WIN32_DISABLE_GAMEPAD
