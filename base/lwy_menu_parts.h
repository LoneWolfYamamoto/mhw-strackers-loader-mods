// lwy_menu_parts.h - what the three parts of the menu know of each other. Only for lwy_menu*.cpp.
//
//   lwy_menu.cpp        who runs the menu, its key and ini file, the game's input, the game window's messages, notices
//   lwy_menu_draw.cpp   the game's swap chain, DirectX 11 and 12
//   lwy_menu_page.cpp   what is on the screen (Dear ImGui)
//
// Threads: everything runs in the game's main thread (tick and Present are the same thread), except the window procedure, which runs in
// the thread of the game's window. It only puts the messages into a locked list.
#pragma once
#include "lwy_menu.h"

namespace lwy::menu {

// ---------- lwy_menu.cpp ----------
struct Message { UINT message; WPARAM w; LPARAM l; bool ctrl, shift, alt; };
bool NextMessage(Message& m);
bool MessagesLost();                             // true once: messages did not get into the list. What is still in it is dropped, too
HWND Window();
bool WindowInFront();
void CloseMenu(const char* why);
bool MenuOpen();
bool AnythingToShow();                           // the menu, a notice or something that a mod draws
void FrameDrawn();                               // a whole frame of the menu came through
void Broken(const char* why);                    // the menu stays off until the next start of the game. Writes one line into the log
bool IsBroken();
bool Guarded(void (*work)());                    // runs it; false (and Broken) when it crashed or ImGui found an error
bool Survived(void (*work)(), std::uint32_t& error, std::uint64_t& at);        // the same without Broken: only says what happened and where
bool SameForm(const SharedMod* m);               // it was built with this version of the agreement, so its tables can be used
OverlayFn OverlayOf(const SharedMod& m);         // what is to be called now, or null

struct NoticeLine { char en[192], ja[192]; double seconds, until, since; };       // until 0 = it was not on the screen yet: its time begins there
int Notices(const NoticeLine*& lines);           // what is to be seen now, the oldest first

struct Options { int key; bool ja; float scale; };      // of LoneWolfMenu.ini. key: the one that is shown, F5 when F5 and F6 both work
const Options& MenuOptions();
bool IsMenuKey(int key);                         // it opens and closes this menu
void ChooseLanguage(bool ja);
const char* OtherMenuKey();                      // the key of the menu of the SharpPluginLoader versions, "" when it is not there

// ---------- lwy_menu_draw.cpp ----------
enum class Drawing { Ready, NotYet, Never };     // NotYet: the game has not made its picture yet
Drawing PrepareDrawing();                        // finds the swap chain and puts the private method table on it, once
bool PutTableBack();                             // no Present came: true when the table had been taken away and is there again
bool CodeAsExpected();

// ---------- lwy_menu_page.cpp ----------
void StartPages();                               // makes ImGui's context and the font
void BuildFrame(float width, float height);      // one ImGui frame, up to ImGui::Render()
void MenuWasClosed();                            // a text that was being typed and values on their way go to their mod
bool TypingText();                               // a letter goes into a field now
void KeyTick();                                  // once per frame: is the key that was chosen for a setting still held? (MenuTakesKey)

}  // namespace lwy::menu
