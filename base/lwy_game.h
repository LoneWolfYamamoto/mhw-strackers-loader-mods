// lwy_game.h - parts of the game that several mods use (build 421810). Built on lwy_base.h, lwy_hook.h and lwy_addresses.h.
//
// Everything here is for the game's main thread (tick, start, changed, stop, press), unless it says otherwise. The mods poll the game's own
// state once per frame instead of hooking its functions, wherever that gives the same result as the SharpPluginLoader version.
// What cannot be read gives false, 0 or -1 (true where it says so), and nothing is written then.
#pragma once
#include "lwy_addresses.h"
#include "lwy_base.h"
#include "lwy_hook.h"

namespace lwy {

// ---------- calling and hooking game functions ----------
// The function at a place of lwy_addresses.h, or null when its bytes are not the expected ones. A place where another mod or
// SharpPluginLoader has put a jump over the first bytes is fine for calling: then the bytes behind it are compared.
void* GameCode(const addr::Code& code, const char* whatFor);
template <class F> F GameFunction(const addr::Code& code, const char* whatFor) { return reinterpret_cast<F>(GameCode(code, whatFor)); }

// Hooks the start of a function. cut = whole instructions, 5..12 bytes, nothing rip-relative and no branch in them, nor in the first 7
// bytes of the function, which are always moved (see lwy_hook.h). Logs what happened. *original is set before the detour can be entered. The detour may be
// entered from any thread. Give all hooks of one start() in one call, so the other threads are stopped only once.
struct HookRequest { HookSpot spot; void* detour; void** original; const char* name; HookState state; };
bool InstallHooks(HookRequest* requests, int count);     // true when all of them are in; when one cannot be put in, none is
HookSpot SpotOf(const addr::Code& code, int cut);        // the HookSpot for a function of lwy_addresses.h

// ---------- hunter ----------
// The game's own rule: hunter action controller at +0x61C8. set must be 0..3 and id inside the list, or nothing happens (false).
bool StartAction(std::uint64_t unit, int set, int id);
// Reports every change of the running action, once per frame at most. Take a new one (Reset) when the hunter changes; it does so by itself.
class ActionWatch {
public:
    bool Poll(std::uint64_t unit, Action& before, Action& now);      // true in the frame in which the action changed
    void Reset() { unit_ = 0; }
private:
    std::uint64_t unit_ = 0;
    Action last_;
    int step_ = 0;
    float time_ = -1;            // the same action started again: its clock went back. -1 = it did not run yet
};
bool QueuedAction(std::uint64_t unit, Action& a);        // asked for, starts with the hunter's next step; false = none. (SharpPluginLoader's
                                                         // OnPlayerAction comes when an action is asked for, not when it starts.)
bool ActionName(std::uint64_t unit, int set, int id, char* to, int size);      // the game's own name, e.g. "STAB1"
bool ActionTime(std::uint64_t unit, float& seconds);     // how long the current action has been running (action object +0x08)
bool MotionFrame(std::uint64_t unit, float& now, float& last);       // frame of the motion on layer 0 and its last frame
bool PositionOf(std::uint64_t unit, float (&xyz)[3]);
bool HealthOf(std::uint64_t unit, bool monster, float& now, float& most);
bool WeaponDrawn(std::uint64_t player);
std::uint32_t MotionId(std::uint64_t unit);              // the motion that plays now, 0 = unknown
class WeaponWatch {                                      // like SharpPluginLoader's OnWeaponChange, one frame later
public:
    bool Poll(std::uint64_t player);                     // true when the hunter, the weapon object or its type is another one than before
private:
    std::uint64_t player_ = 0, weapon_ = 0;
    int type_ = -1;
};

// ---------- motion speed ----------
// The same way as SharpPluginLoader's LockSpeed: in every step of the animation layer the speed of slot 0 of layer 0 is set before the game
// uses it (0 = stands still). SharpPluginLoader keeps one lock per layer for all its plugins, and the last one who sets it wins; here all
// DLLs share one table (and one hook) in the same way. Lock, Unlock and Locked may be called from any thread, also in a hook.
// SharpPluginLoader's UnlockSpeed only stops writing; its mods then put back the speed from before the lock (1.0 when that was not between
// 0.9 and 1.1). UnlockMotionSpeed does both, when the unit still has the same layer. It only ends a lock of this DLL.
bool PrepareMotionSpeed();                               // in start(): the hook. false = not possible (logged)
void LockMotionSpeed(std::uint64_t unit, float speed);   // the own hunter or a monster; up to 32 units at a time
void UnlockMotionSpeed(std::uint64_t unit);              // also when the unit is gone
bool MotionSpeedLocked(std::uint64_t unit, float& speed);       // by any DLL of this author
// The other way: the factor hunter+0xE180 that the game itself multiplies into the speed of the hunter in the next step and sets back to 1.
// Several DLLs may use it in the same frame: each value is multiplied in once (Shared::speedWritten, speedTurn). Call it once per tick.
// 1.0 writes nothing. The product is kept at 10 or less. It has no effect while the game does not move the hunter (pause, cutscene).
// Together with a SharpPluginLoader mod that multiplies the same factor (LancePierceFlurry): right in normal play, and nothing is written
// while the game is paused. Where the game stands still without being paused (perhaps cutscenes), the two multiply each other's numbers up to
// 10, which counts for one frame. So call it only while the hunter does the thing that is to be faster.
void SpeedFactor(std::uint64_t player, float factor);
// Takes the factor of this DLL out again, when the game has not used it yet: for a motion that ends or is exchanged in the same tick. What other DLLs
// multiplied stays in. true = it was still there. Nothing happens when a SharpPluginLoader mod has changed the number since.
bool UndoSpeedFactor(std::uint64_t player);

// ---------- quest and place ----------
struct QuestState { int phase = 0, id = -1, state = 0, framesLeft = 0; bool active = false; };       // state: addr::Quest::State
bool GetQuest(QuestState& q);
bool InQuest();                                          // state Running (2): from the arrival in the quest until it is over
enum class QuestEvent { None, Accepted, Entered, GoalReached, Failed, Abandoned, Returned, Left, Cancelled };
class QuestWatch {                                       // the events of SharpPluginLoader, from the state
public:
    QuestEvent Poll();                                   // call it every tick until it gives None
    int id = -1;                                         // the quest that the last event was about
private:
    QuestState last_;
    bool known_ = false, over_ = false;
    QuestEvent wait_[4];
    int waitId_[4];
    int waiting_ = 0;
};
bool QuestDeparting();                                   // accepted, and the stage change to it has begun (UNCONFIRMED in the game)
int Stage();                                             // 0 = none (title), -1 = unknown
bool InTown();
bool StageChanging();                                    // a change of the stage is pending or the areas are being rebuilt; also when unknown
bool StageLoaded();                                      // the stage is the same as in the last frame and all its areas are loaded
bool Paused();                                           // the game's time stands still; also when unknown
int SaveSlot();                                          // -1 = unknown
class SaveWatch {                                        // instead of SharpPluginLoader's OnSelectSaveSlot
public:
    bool Poll();                                         // true once when a hunter is there after the title screen, or after another save was chosen
private:
    int slot_ = -1;
    bool title_ = true;
};

// ---------- monsters ----------
int Monsters(std::uint64_t* to, int most);               // all monsters that exist now (large and small), in the order of the game's list
int MonsterType(std::uint64_t monster);                  // -1 = unknown
bool IsLargeMonster(int type);                           // the same rule as the SharpPluginLoader versions of the mods use (0..101 without
                                                         // barrels and training dummies). Small monsters pass it too: look at the health
template <int N> class MonsterWatch {                    // which monsters came and went since the last call
public:
    std::uint64_t now[N];
    int count = 0;
    std::uint64_t came[N], went[N];
    int cameCount = 0, wentCount = 0;
    void Poll() {
        std::uint64_t next[N];
        const int n = Monsters(next, N);
        cameCount = wentCount = 0;
        for (int i = 0; i < n; ++i) if (!Has(now, count, next[i])) came[cameCount++] = next[i];
        for (int i = 0; i < count; ++i) if (!Has(next, n, now[i])) went[wentCount++] = now[i];
        for (int i = 0; i < n; ++i) now[i] = next[i];
        count = n;
    }
private:
    static bool Has(const std::uint64_t* list, int n, std::uint64_t v) {
        for (int i = 0; i < n; ++i) if (list[i] == v) return true;
        return false;
    }
};

// ---------- keys and buttons ----------
// The game's own tables, the same ones SharpPluginLoader's Input reads. Nothing is down while the menu is open or the game is not in front.
// The game knows letters, digits and signs by their place on a Japanese keyboard. Where that is not the key that Windows (and so the ini file
// and the menu) calls by this name, e.g. ";" on a US keyboard, Windows is asked instead: for such a key ask in every frame, or a press is missed.
// key: a virtual key code with kCtrl / kShift / kAlt (they must be held; other ones do not matter), also the mouse buttons.
// They are read before the game's update, so they are those of the frame before, as in SharpPluginLoader's OnUpdate.
// To notice the end of a press use !KeyDown: no "released" comes when the menu opens or the player leaves the game with the key held.
bool KeyDown(int key);
bool KeyPressed(int key);                                // went down in this frame
bool KeyReleased(int key);                               // the key or one of its modifiers was let go in this frame
// The virtual key code of a key by SharpPluginLoader's name (LeftControl, D1, NumPad5 ...), so that the settings of the C# versions can be copied;
// the names of KeyFromName (LeftCtrl, 1 ...) are known, too. 0 = unknown, or not on this keyboard. Its names stand for places on the keyboard;
// which key Windows sees there depends on the layout. Circumflex, At and Colon are the places of these signs on a Japanese keyboard.
int KeyFromSplName(const char* name);
// The same name as SharpPluginLoader writes it ("f5" -> "F5"); null when it does not know it. Upper and lower case do not matter to it.
const char* SplKeyName(const char* name);
enum Pad : std::uint32_t;                                // the bits as in SharpPluginLoader's Button; defined in lwy_pad.h
// Several bits: one of them is enough, as in SharpPluginLoader. The pad is the one that the game uses (the first one for nearly everybody).
bool PadDown(std::uint32_t button);
bool PadPressed(std::uint32_t button);
bool PadReleased(std::uint32_t button);
std::uint32_t PadFromNames(const char* names);           // "R2, Triangle" -> bits; SharpPluginLoader's names. What it does not know is logged
bool GameInFront();                                      // the game's own answer, of the last frame
bool InputLocked();                                      // a menu of the game takes the keys and buttons; also when unknown

// ---------- classes ----------
std::uint64_t ClassInfo(std::uint64_t object);           // the DTI: read through the object's method table (entry 4), without calling the game
bool IsClass(std::uint64_t object, const char* name);    // the object's class or one of its parents has this name
std::uint64_t Singleton(std::uint64_t place);            // the object at one of the k...Ptr places, 0 = not there
std::uint64_t FindClass(const char* name);               // the DTI of a class, 0 = there is none. Looks through a list: not every frame

// ---------- messages ----------
bool ChatMessage(const char* utf8, bool important = false);          // a line in the game's chat window, only the own player sees it.
                                                                     // At most 383 bytes. true = handed over to the game

}  // namespace lwy
