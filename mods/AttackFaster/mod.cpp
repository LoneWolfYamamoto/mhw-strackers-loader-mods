// Attack Faster with Any Weapon (AttackFaster), the version for Stracker's Loader.
//
// Plays the attack motions of the own hunter faster, for all 14 weapons, each with its own speed (1 to 5; at first 1.5, and 1.3 for the bow
// and the bowguns). Charging, reloading and morphing have settings of their own and keep the game's speed unless they are changed. Moving,
// evading, guarding, items, slinger and clutch claw are never changed.
//
// Once per frame, just before the hunter's animation, the game multiplies its factors (the action's own speed, a skill, the slow factor of a
// hit-stop ...), stores the product in the hunter (+0xE17C) and hands it to one small function (exe+0x1C016E0), which writes it to the
// animation. That function is hooked: it gets the product times the multiplier of the action that plays now. So
//   - nothing adds up over the frames: the game makes the product anew from its own factors every frame;
//   - the hit-stop and the game's own changes of speed stay in, because they are factors of the product;
//   - there is nothing to undo when an action ends: the next frame gets the game's own value.
// Monsters, Palicoes and other characters use the same function. Only a call for the own hunter that carries exactly the product that was just
// stored is changed.
//
// Which actions: the game's own names of the weapon's actions (list 3 of the hunter) are compared with the names below. What is not listed
// plays at the game's own speed. While the mod Dual Blades Speed is installed and on, the dual blades are left to it. The uppercut of the
// clutch claw (SnsClawInstant) and the actions of TravelQuick are not in the lists: those mods look after their speed themselves.
#include "../../base/lwy_game.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <locale.h>

namespace {

using namespace lwy;
using std::uint32_t;
using std::uint64_t;

// ---------- which actions are sped up ----------
// The names stand here without the "WP_nn::" in front of them. The place in the list is the game's number of the weapon, the nn.
//   attack  the weapon's speed
//   draw    attacks that draw the weapon, and the plain jump attack with its landing: the weapon's speed, only while DrawAttacks is on
//   charge  charging poses (ChargeSpeed). The great sword charges on a timer, so a faster pose does not make it charge faster
//   reload  reloading (ReloadSpeed)
//   morph   changing the weapon's form without an attack (MorphSpeed)
struct WeaponActions { const char *key, *attack, *draw, *charge = "", *reload = "", *morph = ""; };
constexpr WeaponActions kWeapons[] = {
    {.key = "GreatSword",  // 0 Great Sword
     .attack = "VSLASH SSLASH SSLASH_2 DODGE_SSLASH USLASH USLASH_2 STRIKE STRIKE_2 KICK STRONG_VSLASH STRONG_SSLASH ROTATION_SLASH "
               "ROTATION_SLASH_TO_WP_OFF SPIRIT_VSLASH SPIRIT_TACKLE SPIRIT_TACKLE_2 SPIRIT_SSLASH DODGE_TO_VSLASH AIR_SLASH SLIDING_SLASH "
               "SLIDING_SLASH2 LAND_AIR_CHARGE LAND_SLIDING_ATTACK LAND_SLIDING_ATTACK2 ASKILL_UTSUSEMI_ATTACK SLINGER_COMBO_VSLASH "
               "SLINGER_COMBO_SSLASH SLINGER_COMBO_SPIRIT_SSLASH SLINGER_COMBO_USLASH SLINGER_COMBO_VSLASH2 SLINGER_COMBO_SSLASH2 "
               "SLINGER_COMBO_USLASH2 SLINGER_COMBO_VSLASH_FRONT SLINGER_COMBO_SSLASH_FRONT SLINGER_COMBO_SPIRIT_SSLASH_FRONT "
               "SLINGER_COMBO_USLASH_FRONT SLINGER_COMBO_VSLASH2_FRONT SLINGER_COMBO_SSLASH2_FRONT SLINGER_COMBO_USLASH2_FRONT "
               "SLINGER_COMBO_VSLASH_LEFT SLINGER_COMBO_SSLASH_LEFT SLINGER_COMBO_SPIRIT_SSLASH_LEFT SLINGER_COMBO_USLASH_LEFT "
               "SLINGER_COMBO_VSLASH2_LEFT SLINGER_COMBO_SSLASH2_LEFT SLINGER_COMBO_USLASH2_LEFT SLINGER_COMBO_VSLASH_RIGHT "
               "SLINGER_COMBO_SSLASH_RIGHT SLINGER_COMBO_SPIRIT_SSLASH_RIGHT SLINGER_COMBO_USLASH_RIGHT SLINGER_COMBO_VSLASH2_RIGHT "
               "SLINGER_COMBO_SSLASH2_RIGHT SLINGER_COMBO_USLASH2_RIGHT SPIRIT_VSLASH_FINISH_1_EX SPIRIT_VSLASH_FINISH_2_EX "
               "SPIRIT_VSLASH_FINISH_3_EX",
     .draw = "WALK_ON CLIMB_ON LANDING_JUMP_ATTACK",
     .charge = "JUMP_ON JUMP_SP_ON IDLE_TO_CHARGE CHARGE STRONG_CHARGE SLIDING_TO_JUMP_CHARGE CHARGE_TURN STRONG_CHARGE_TURN SIDE_CHARGE "
               "SIDE_CHARGE_FROM_SPIRIT"},
    {.key = "SwordAndShield",  // 1 Sword & Shield
     .attack = "COMBO_ATTACK1 COMBO_ATTACK2 COMBO_ATTACK3 GUARD_SLASH UPPER_SLASH SLIDE_SLASH HIGH_UPPER_SLASH SPIN_SLASH TURN_SLASH TURN_SLASH2 "
               "SHIELD_ATTACK SHIELD_ATTACK2 SHIELD_ATTACK3 TACKLE CHARGE_SLASH GLIDE_SLASH EM_STEP_SLASH_START EM_STEP_SHIELD_ATTACK "
               "EM_STEP_SHIELD_ATTACK_LAND SHORYUKEN_SLASH SHORYUKEN_SLASH_AIM_CANCEL STRIKE DASH_JUMP_ATTACK DASH_JUMP_ATTACK_NEUTRAL "
               "RUSH0_SHIELD_BASH RUSH0_SHIELD_BASH_JUST RUSH3_SHIELD_UPPER RUSH3_SHIELD_UPPER_JUST RUSH4_CONST_STAB RUSH4_CONST_STAB_JUST "
               "RUSH5_CONST_STAB_EM_STICK RUSH5_CONST_STAB_EM_STICK_JUST RUSH5_CONST_STAB_LAND RUSH5_CONST_STAB_LAND_JUST",
     .draw = "WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK"},
    {.key = "DualBlades",  // 2 Dual Blades
     .attack = "SWEEP_LEVER AIR_SPIN AIR_SPIN_V SPIN_FINISH TWICE_SLASH TWICE_SLASH_REVERSE WHEEL UPPER KIJIN_UPPER KIJIN_ATTACK1 "
               "KIJIN_ATTACK_LEVER_L KIJIN_ATTACK_LEVER_R KIJIN_ATTACK2 KIJIN_ATTACK3 L_TWICE R_TWICE L_SPIN R_SPIN KIJIN_L_SPIN KIJIN_R_SPIN "
               "L_TWICE_SPIN R_TWICE_SPIN KIJIN_CHAIN SIX_SLASH RANBU KIJIN_FINISH KIJIN_RUSH RUSH JTWICE_SLASH_LAND SPIN_FINISH_LAND "
               "KIJIN_SPIN_FINISH_LAND EM_CONST_SPIN EM_CONST_SPIN_FINISH EM_CONST_SPIN_FINISH_LAND EM_CONST_KIJIN_SPIN_FINISH_LAND "
               "COMBO_CLAW_EM_STICK_ATTACK",
     .draw = "WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK"},
    {.key = "LongSword",  // 3 Long Sword. SP_ON and WALK_SP_ON are its first spirit slash
     .attack = "SP_ON WALK_SP_ON KIJIN_SLASH2 KIJIN_SLASH3 KIJIN_SPIN_SLASH KIJIN_STEP_SLASH KIJIN_STRIKE KIJIN_UPPER KIJIN_JUMP_SLASH "
               "KIJIN_JUMP_TWIN_SLASH KIJIN_JUMP_TRIPLE_SLASH KIJIN_JUMP_SLASH_LANDING KIJIN_JUMP_TWIN_SLASH_LANDING "
               "KIJIN_JUMP_TRIPLE_SLASH_LANDING STRIKE UPPER VSLASH MOVE_LEFT_SLASH MOVE_RIGHT_SLASH SLASH_BACK STEP_SLASH BACK_STEP_ATTACK "
               "FINISH_ATTACK FINISH_ATTACK_EX FINISH_STEP_JUMP FINISH_AIR_ATTACK FINISH_LAND SLIDING_ON SLIDING_SP_ON SLIDING_SP_ON_LAND "
               "SLIDING_SP_ON_ADD SLIDING_SP_ON_ADD_LAND IAIGIRI_V IAIGIRI_H KIJIN1_COMBO_SHOT_F KIJIN1_COMBO_SHOT_L KIJIN1_COMBO_SHOT_R "
               "KIJIN2_COMBO_SHOT_F KIJIN2_COMBO_SHOT_L KIJIN2_COMBO_SHOT_R KIJIN3_COMBO_SHOT_F KIJIN3_COMBO_SHOT_L KIJIN3_COMBO_SHOT_R",
     .draw = "WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK"},
    {.key = "Hammer",  // 4 Hammer
     .attack = "RAISE VSWING1 WALK_WP_ON2 VSWING2 SSWING BOUNCE_START BOUNCE_ATK1 BOUNCE_ATK2 BOUNCE_ATK3 BOUNCE_FINISH UPPER CATTACK1 CATTACK2 "
               "CATTACK3 SPIN CATTACK1_ADD SPIN_ATTACK1 SPIN_ATTACK2 SPIN_ATTACK3 JCATTACK1 JCATTACK2 JCATTACK3 CJUMP_NON_CHARGE CJUMP_SLIDING "
               "LAND_CJUMP_ATTACK1 LAND_CJUMP_ATTACK2 LAND_CJUMP_ATTACK3 SLIDING_JUMP_ATTACK SLIDING_JUMP_ATTACK_LANDING_C1 "
               "SLIDING_JUMP_ATTACK_LANDING_C2 SLIDING_JUMP_ATTACK_LANDING_C3 CATTACK1_BUFF_ADD CATTACK2_BUFF FESTA7",
     .draw = "WALK_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK",
     .charge = "CIDLE CRUN CRUN_END CRUN_TURN"},
    {.key = "HuntingHorn",  // 5 Hunting Horn
     .attack = "LEFT_ATTACK RIGHT_ATTACK W_TONE_ATTACK BACK_ATTACK HILT_ATTACK STRIKE FRONT_ATTACK EX_TONE_ATTACK PLAY_FRONT_BEGIN "
               "PLAY_FRONT_BEGIN_MEGA_CRASH PLAY_SIDE_BEGIN PLAY_SIDE_BEGIN_BACK_ATTACK PLAY_BACK_BEGIN PLAY_BACK_BEGIN_HILT "
               "PLAY_BEGIN_LEVER_FRONT PLAY_BEGIN_LEVER_BACK PLAY_BEGIN_LEVER_LEFT PLAY_BEGIN_LEVER_RIGHT PLAY_BEGIN_AIR "
               "LINK_PLAY_BEGIN_LEVER_BACK PLAY_W_NEUTRAL_FROM_SIDE PLAY_W_NEUTRAL_FROM_FB PLAY_W_BACK PLAY_W_LEFT PLAY_W_RIGHT PLAY_W_FRONT "
               "PLAY3_W_NEUTRAL PLAY3_W_BACK PLAY3_W_LEFT PLAY3_W_RIGHT PLAY3_W_FRONT PLAY3_LINK_W_BACK PLAY3_LINK_W_LEFT PLAY3_LINK_W_RIGHT "
               "PLAY3_LINK_W_FRONT JUMP_ATK",
     .draw = "WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON SLIDING_ON LANDING_JUMP_ATTACK"},
    {.key = "Lance",  // 6 Lance
     .attack = "STAB1 STAB2 STAB3 STAB_COUNTER STAB_UP1 STAB_UP2 STAB_UP3 STAB_UP_COUNTER FULL_SWING1 FULL_SWING2 FULL_SWING3 CHARGE_START_STAB "
               "CHARGE_COUNTER_S_STAB CHARGE_COUNTER_S_STAB_UP CHARGE_COUNTER_M_STAB CHARGE_COUNTER_M_STAB_UP CHARGE_END_STAB RUSH_STEP_L "
               "RUSH_STEP_R SHIELD_BASH GUARD_STAB RUSH_TO_TURN_STAB RUSH_TO_TURN_STAB_END STINGER SSTINGER STEP_STINGER JUMP_STAB_LANDING_STAB "
               "JUMP_STAB_LANDING",
     .draw = "WALK_ON JUMP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK",
     .charge = "CHARGE_START"},
    {.key = "Gunlance",  // 7 Gunlance
     .attack = "STAB1 STAB2 STAB3 UPPER1 UPPER2 STRIKE FULL_SWING PILE_STAB PILE_STAB_SKEW PILE_STAB_UP DASH_STAB_UP SHOT SHOT_SKEW SHOT_UP "
               "CHARGE_SHOT CHARGE_SHOT_SKEW CHARGE_SHOT_UP FULL_BURST RYUUGEKI STEP_SHOT PILE_BUNKER PILE_BUNKER_SKEW PILE_BUNKER_UP GUARD_STAB1 "
               "GUARD_STAB2 GUARD_STAB3 JUMP_RELOAD_STRIKE JUMP_SHOT SLIDING_SLASH AIR_FULL_BURST AIR_FULL_BURST_LANDING_PRE_SHOT "
               "SLINGER_PILE_BUNKER SLINGER_PILE_BUNKER_SKEW SLINGER_PILE_BUNKER_UP",
     .draw = "WALK_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK",
     .reload = "IDLE_QR LANDING_JUMP_ATTACK_QR STAB1_QR STAB2_QR STAB3_QR UPPER1_QR UPPER2_QR STRIKE_QR FULL_SWING_QR DASH_STAB_UP_QR SHOT_QR "
               "SHOT_SKEW_QR SHOT_UP_QR CHARGE_SHOT_QR CHARGE_SHOT_SKEW_QR CHARGE_SHOT_UP_QR FULL_BURST_QR RYUUGEKI_QR STEP_SHOT_QR "
               "PILE_BUNKER_QR PILE_BUNKER_SKEW_QR PILE_BUNKER_UP_QR RELOAD GUARD_STAB1_QR GUARD_STAB2_QR GUARD_STAB3_QR RELOAD_SLINGER_PILE"},
    {.key = "SwitchAxe",  // 8 Switch Axe
     .attack = "AXE_STAB AXE_DOWN_SLASH AXE_UP_SLASH AXE_SIDE_SLASH AXE_DASH_SLASH AXE_BACK_STEP_SLASH AXE_LOOP_SLASH AXE_LOOP_SLASH_END "
               "AXE_LOOP_SLASH_FINISH AXE_TO_SWORD_DOWN_SLASH AXE_SLIDING_SLASH_LAND SWORD_DOWN_SLASH SWORD_DASH_DOWN_SLASH "
               "SWORD_FORWARD_DOWN_SLASH SWORD_UP_SLASH SWORD_UP_R_SLASH SWORD_SIDE_SLASH SWORD_2_SLASH SWORD_UP_R_SLASH_TO_2_SLASH "
               "SWORD_RISING_2_SLASH SWORD_BACK_STEP_SLASH SWORD_TO_AXE_SIDE_SLASH SWORD_DODGE_TO_AXE_SIDE_SLASH SWORD_BOTTLE_STAB "
               "SWORD_BOTTLE_STAB_LOOP SWORD_BOTTLE_STAB_END SWORD_BOTTLE_STAB_FINISH SWORD_BOTTLE_STAB_FINISH_WEAK SWORD_JUMP_BOTTLE_STAB "
               "SWORD_BOTTLE_STAB_EM_STICK SWORD_BOTTLE_STAB_EM_STICK_FINISH SWORD_BOTTLE_STAB_EM_STICK_FINISH_WEAK "
               "SWORD_BOTTLE_STAB_EM_STICK_LAND SWORD_BOTTLE_STAB_EM_STICK_WEAK_LAND SLINGER_COMBO_AXE_SLASH_LEFT SLINGER_COMBO_AXE_SLASH_RIGHT "
               "SWORD_BOTTLE_STAB_EM_STICK_FROM_CLAW AXE_SLASH_LOOP_FISNISH_LEFT AXE_SLASH_LOOP_FISNISH_RIGHT AXE_SLINGER_COMBO_SLASH_FRONT "
               "AXE_SLINGER_COMBO_SLASH_LEFT AXE_SLINGER_COMBO_SLASH_RIGHT AXE_SLINGER_COMBO_CHANGE_FRONT AXE_SLINGER_COMBO_CHANGE_LEFT "
               "AXE_SLINGER_COMBO_CHANGE_RIGHT",
     .draw = "WALK_ON JUMP_ON JUMP_SP_ON SLIDING_ON SLIDING_SP_ON LANDING_JUMP_ATTACK SWORD_LANDING_JUMP_ATTACK",
     .reload = "AXE_RELOAD AXE_JUMP_RELOAD AXE_JUMP_RELOAD_LAND AXE_IDLE_TO_RELOAD",
     .morph = "AXE_TO_SWORD SWORD_TO_AXE"},
    {.key = "ChargeBlade",  // 9 Charge Blade
     .attack = "SWORD_DOWN_SLASH SWORD_UP_SLASH SWORD_UP_SLASH_FROM_SHIELD SWORD_SWEEP_SLASH SWORD_SWEEP_SLASH_FROM_AXE SWORD_CHARGE_FAIL_SLASH "
               "SWORD_CHARGE_SLASH SWORD_DASH_SLASH SWORD_MOVE_SLASH_FRONT SWORD_MOVE_SLASH_BACK SWORD_MOVE_SLASH_LEFT SWORD_MOVE_SLASH_RIGHT "
               "SWORD_BOTTLE_CHARGE_SLASH SWORD_SLIDING_SLASH SWORD_JUMP_FROM_DASH_SLASH SWORD_JUMP_SLASH_FAST AXE_JUMP_SLASH_FAST "
               "SWORD_JUMP_SLASH_WALL AXE_JUMP_SLASH_WALL SHIELD_STAB GUARD_TO_AXE_SLASH AXE_UP_SLASH AXE_DOWN_SLASH AXE_DASH_SLASH AXE_STAB "
               "AXE_JAB AXE_MOVE_JAB AXE_BOTTLE_WIELD AXE_BOTTLE_FINISH AXE_BOTTLE_FINISH_MAIN AXE_BOTTLE_SUPER_FINISH "
               "AXE_BOTTLE_SUPER_FINISH_MAIN AXE_JUMP_BOTTLE_FINISH AXE_JUMP_BOTTLE_SUPER_FINISH AXE_CHARGE_BACKSLASH SLINGER_COMBO_USLASH "
               "SLINGER_COMBO_USLASH_FRONT SLINGER_COMBO_USLASH_LEFT SLINGER_COMBO_USLASH_RIGHT SLINGER_COMBO_DSLASH SLINGER_COMBO_DSLASH_FRONT "
               "SLINGER_COMBO_DSLASH_LEFT SLINGER_COMBO_DSLASH_RIGHT SLINGER_COMBO_WIELD SLINGER_COMBO_WIELD_FRONT SLINGER_COMBO_WIELD_LEFT "
               "SLINGER_COMBO_WIELD_RIGHT SLINGER_COMBO_BACKSLASH SLINGER_COMBO_BACKSLASH_FRONT SLINGER_COMBO_BACKSLASH_LEFT "
               "SLINGER_COMBO_BACKSLASH_RIGHT",
     .draw = "WALK_ON SLOPE_DOWN_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON LANDING_JUMP_ATTACK AXE_LANDING_JUMP_ATTACK",
     .charge = "SWORD_CHARGE SWORD_BOTTLE_CHARGE",
     .reload = "BOTTLE_RELOAD"},
    {.key = "InsectGlaive",  // 10 Insect Glaive
     .attack = "ATTACK BSLASH STAB VSLASH WSLASH SSLASH USLASH FINISH STAB_S VSLASH_S WSLASH_S SSLASH_S USLASH_S FINISH_S JUMP_SLASH_S JUMP_SLASH "
               "JUMP_SLASH_LAND_SLASH JUMP_SLASH_LAND_SLASH_S JUMP_SLASH_LAND_SLASH_S2 JUMP_SLASH_LAND_SWING JUMP_DIVE_LAND_SLASH "
               "JUMP_DIVE_LAND_SLASH2 AIR_MOVE_ATTACK_LAND AIR_MOVE_ATTACK_LAND_S AIR_DIVE_ATTACK AIR_MOVE_ATTACK AIR_MOVE_ATTACK_S "
               "SLIDING_AIR_MOVE_ATTACK SLIDING_AIR_MOVE_ATTACK_S AIR_DIVE_CLAW AIR_DIVE_CLAW_LAND AIR_DIVE_INSECT_ATTACK_LAND "
               "SELF_JUMP_LANDING_ATTACK",
     .draw = "WALK_ON JUMP_ON JUMP_SP_ON CLIMB_ON CLIMB_SP_ON SLIDING_WP_ON SLIDING_WP_ON_S LANDING_JUMP_ATTACK"},
    {.key = "Bow",  // 11 Bow
     .attack = "SHOOT_NORMAL SHOOT_GOSYA SHOOT_KYOKUSYA SHOOT_KONSHIN SHOOT_QUICK STRIKE_1 STRIKE_2 JUMP_STAB LAND_JUMP_STAB AIR_SHOOT "
               "AIR_SHOOT_FROM_STICK_ATTACK EX_SLINGER_TWIN_SHOT_PRE EX_SLINGER_TWIN_SHOT",
     .draw = "JUMP_ON LANDING_JUMP_ATTACK",
     .charge = "IDLE_TO_CHARGE MOVE_TO_CHARGE CHARGE_IDLE CHARGE_WALK CHARGE_WALK_END SHOOT_KONSHIN_READY AIR_CHARGE_WP_ON AIR_CHARGE "
               "AIR_CHARGE_FROM_STICK_ATTACK"},
    {.key = "HeavyBowgun",  // 12 Heavy Bowgun
     .attack = "SHOOT_MIDDLE SHOOT_HIGH SHOOT_RAPID_MIDDLE SHOOT_RAPID_HIGH SHOOT_DRAGON SHOOT_MORTAR SHOOT_MORTAR_MIDDLE SHOOT_MORTAR_HIGH "
               "SHOOT_MORTAR_QUICK SHOOT_MORTAR_QUICK_MIDDLE SHOOT_MORTAR_QUICK_HIGH SHOOT_SIT_AIM SHOOT_SIT_AIM_QUICK JUMP_SHOOT STRIKE",
     .draw = "JUMP_ON JUMP_SP_ON LANDING_JUMP_ATTACK",
     .reload = "RELOAD_MIDDLE RELOAD_HIGH MORTAR_TO_IDLE_RELOAD"},
    {.key = "LightBowgun",  // 13 Light Bowgun
     .attack = "SHOOT_MIDDLE SHOOT_HIGH SHOOT_RAPID_MIDDLE SHOOT_RAPID_HIGH SHOOT_DRAGON SHOOT_MORTAR SHOOT_MORTAR_MIDDLE SHOOT_MORTAR_HIGH "
               "SHOOT_MORTAR_QUICK SHOOT_MORTAR_QUICK_MIDDLE SHOOT_MORTAR_QUICK_HIGH JUMP_SHOOT STRIKE SET_BOMB SET_BOMB_SHOOT SHOOT_GATLING_LAST",
     .draw = "JUMP_ON JUMP_SP_ON LANDING_JUMP_ATTACK",
     .reload = "RELOAD_MIDDLE RELOAD_HIGH"},
};
constexpr int kWeaponCount = 14, kDualBlades = 2;
static_assert(std::size(kWeapons) == kWeaponCount);

enum Group : std::uint8_t { kOther, kAttack, kDraw, kCharge, kReload, kMorph, kGroupCount };

Group GroupOf(int weapon, const char* name) {
    const WeaponActions& w = kWeapons[weapon];
    const char* const lists[] = {w.attack, w.draw, w.charge, w.reload, w.morph};
    const std::size_t length = std::strlen(name);
    for (int i = 0; i < static_cast<int>(std::size(lists)); ++i)
        for (const char* p = lists[i]; *p;) {
            const std::size_t word = std::strcspn(p, " ");
            if (word == length && !std::memcmp(p, name, length)) return static_cast<Group>(kAttack + i);
            p += word + (p[word] == ' ');
        }
    return kOther;
}

// ---------- settings ----------
constexpr float kSlowest = 1, kFastest = 5;
char gSinglesText[1024] = "";
void State(char* to, int size, bool ja);

#define SPEED(section_, key_, flags_, normal, english, japanese, helpEnglish, helpJapanese) \
    {.section = section_, .key = key_, .kind = Kind::Float, .flags = flags_, .value = normal, .low = kSlowest, .high = kFastest, .step = 0.05, \
     .en = english, .ja = japanese, .helpEn = helpEnglish, .helpJa = helpJapanese, .formatEn = "x%.3g", .formatJa = "%.3g 倍"}
#define WEAPON(name, normal, english, japanese) SPEED("Weapons", "Speed" name, 0, normal, english, japanese, "", "")

Setting gSettings[] = {
    {.section = "Settings", .key = "Enabled", .value = 1, .en = "Enabled", .ja = "入れる"},
    {.section = "Settings", .key = "State", .kind = Kind::Status, .status = State},
    SPEED("Settings", "MeleeWeapons", kMenuOnly, 1.5, "Melee weapons", "近接武器",
          "Sets all of them at once. x1 is the game's own speed.", "まとめて変えます。1 倍はゲームのままの速さです。"),
    SPEED("Settings", "BowAndBowguns", kMenuOnly, 1.3, "Bow and Bowguns", "弓とボウガン",
          "Sets all of them at once. x1 is the game's own speed.", "まとめて変えます。1 倍はゲームのままの速さです。"),
    {.section = "Settings", .key = "DrawAttacks", .value = 1, .en = "Draw and jump attacks", .ja = "抜刀とジャンプの攻撃も",
     .helpEn = "Attacks that draw the weapon and plain jump attacks get faster too.", .helpJa = "武器を抜く攻撃と、ふつうのジャンプ攻撃も速くします。"},
    SPEED("Settings", "ChargeSpeed", kAdvanced, 1, "Charging", "溜め",
          "Holding a charge, with every weapon that has one.", "溜めの構えの速さです。溜めのある武器すべてに効きます。"),
    SPEED("Settings", "ReloadSpeed", kAdvanced, 1, "Reloading", "リロード", "", ""),
    SPEED("Settings", "MorphSpeed", kAdvanced, 1, "Morphing", "変形",
          "The Switch Axe changing form without an attack.", "スラッシュアックスの、攻撃をともなわない変形です。"),
    {.section = "Weapons", .key = "Each", .kind = Kind::Heading, .flags = kFold, .en = "Each weapon", .ja = "武器ごとの速さ"},
    WEAPON("GreatSword", 1.5, "Great Sword", "大剣"),
    WEAPON("LongSword", 1.5, "Long Sword", "太刀"),
    WEAPON("SwordAndShield", 1.5, "Sword & Shield", "片手剣"),
    WEAPON("DualBlades", 1.5, "Dual Blades", "双剣"),
    WEAPON("Hammer", 1.5, "Hammer", "ハンマー"),
    WEAPON("HuntingHorn", 1.5, "Hunting Horn", "狩猟笛"),
    WEAPON("Lance", 1.5, "Lance", "ランス"),
    WEAPON("Gunlance", 1.5, "Gunlance", "ガンランス"),
    WEAPON("SwitchAxe", 1.5, "Switch Axe", "スラッシュアックス"),
    WEAPON("ChargeBlade", 1.5, "Charge Blade", "チャージアックス"),
    WEAPON("InsectGlaive", 1.5, "Insect Glaive", "操虫棍"),
    WEAPON("LightBowgun", 1.3, "Light Bowgun", "ライトボウガン"),
    WEAPON("HeavyBowgun", 1.3, "Heavy Bowgun", "ヘビィボウガン"),
    WEAPON("Bow", 1.3, "Bow", "弓"),
    {.section = "Actions", .key = "ActionSpeeds", .kind = Kind::Text, .flags = kIniOnly, .en = "Single actions", .ja = "技ごとの速さ",
     .helpEn = "The speed of single actions (1 to 5), for example LongSword:FINISH_ATTACK=1, SwordAndShield:70=2. It comes before everything "
               "above. With WriteLog=1 the log shows the name and number of every action.",
     .text = gSinglesText, .textSize = sizeof gSinglesText},
};
enum {
    kEnabled, kState, kMelee, kRanged, kDrawAttacks, kChargeSpeed, kReloadSpeed, kMorphSpeed, kEach, kFirstWeapon,
    kActionSpeeds = kFirstWeapon + kWeaponCount, kSettingCount
};
static_assert(std::size(gSettings) == kSettingCount);

constexpr int kWeaponOfRow[kWeaponCount] = {0, 3, 1, 2, 4, 5, 6, 7, 8, 9, 10, 13, 12, 11};       // the game's own order in its menus

const Setting& RowOf(int weapon) {
    for (int i = 0; i < kWeaponCount; ++i) if (kWeaponOfRow[i] == weapon) return gSettings[kFirstWeapon + i];
    return gSettings[kFirstWeapon];
}

// The two sliders that set several weapons at once. They are only in the menu; the ini file has the numbers of the weapons, and the sliders
// follow those. When their weapons have different speeds the name says so, and nothing is changed until the player moves the slider. Its number
// is then a little beside the first weapon's, so that choosing exactly that one counts as a move too.
void SetAtOnce() {
    struct Slider { int setting, first, last; const char *en, *ja, *differentEn, *differentJa; };
    static constexpr Slider sliders[] = {
        {kMelee, 0, 10, "Melee weapons", "近接武器", "Melee weapons (different)", "近接武器（ばらばら）"},
        {kRanged, 11, 13, "Bow and Bowguns", "弓とボウガン", "Bow and Bowguns (different)", "弓とボウガン（ばらばら）"}};
    static double known[kSettingCount];                  // 0 at first: then every weapon counts as changed by itself and keeps its number
    double now[kSettingCount];                           // read once: the menu may move a slider in the middle of this, on another thread
    for (int i = 0; i < kSettingCount; ++i) now[i] = gSettings[i].value;
    bool changed = false;
    const auto put = [&](int i, double v) {              // not over a number that the menu has set since then: that one counts in the next frame
        std::atomic_ref(gSettings[i].value).compare_exchange_strong(now[i], v);
        now[i] = v;
        changed = changed || i >= kFirstWeapon;          // the ini file has only the weapons
    };
    // the ini file keeps 6 digits: a smaller difference of a weapon comes from there
    const auto moved = [](double a, double b) { return std::fabs(a - b) > 2e-5; };
    for (const Slider& k : sliders) {
        const int first = kFirstWeapon + k.first, last = kFirstWeapon + k.last;
        const double all = now[k.setting];
        if (moved(all, known[k.setting]))
            for (int i = first; i <= last; ++i)
                if (now[i] != all && !moved(now[i], known[i])) put(i, all);          // a weapon that was changed too keeps its own
        const double lead = now[first];
        bool same = true;
        for (int i = first; i <= last; ++i) same = same && static_cast<float>(now[i]) == static_cast<float>(lead);
        const double show = same ? lead : lead < kFastest - 0.001 ? lead + 0.0001 : lead - 0.0001;
        if (moved(all, show)) put(k.setting, show);
        gSettings[k.setting].en = same ? k.en : k.differentEn;
        gSettings[k.setting].ja = same ? k.ja : k.differentJa;
    }
    std::copy(now, now + kSettingCount, known);
    if (changed) SettingChanged();
}

// ---------- the speeds of single actions ----------
constexpr int kLongestName = 96;         // with the 0 at the end; the game's own names are half as long
struct Single { int weapon = -1, id = -1; char name[kLongestName] = ""; float speed = 1; };      // by number, or (id = -1) by name
Single gSingles[128];                    // no text of 1023 letters has more: the shortest entry is "Bow:1=1,"
int gSingleCount;

void Trim(const char*& from, const char*& to) {
    while (from < to && (*from == ' ' || *from == '\t')) ++from;
    while (to > from && (to[-1] == ' ' || to[-1] == '\t')) --to;
}

// "Weapon:NAME=speed" or "Weapon:number=speed"
bool ReadSingle(const char* p, const char* end, Single& e) {
    static _locale_t plain;              // a decimal point, whatever another plugin has set
    if (!plain) plain = _create_locale(LC_ALL, "C");
    const char* const colon = std::find(p, end, ':');
    const char* const equals = std::find(colon, end, '=');
    if (equals == end) return false;

    const char *a = p, *b = colon;
    Trim(a, b);
    for (int i = 0; i < kWeaponCount; ++i) {
        const std::size_t length = std::strlen(kWeapons[i].key);
        if (static_cast<std::size_t>(b - a) == length && !_strnicmp(kWeapons[i].key, a, length)) e.weapon = i;
    }
    a = colon + 1;
    b = equals;
    Trim(a, b);
    if (e.weapon < 0 || a == b) return false;
    const auto length = static_cast<int>(b - a);
    std::snprintf(e.name, sizeof e.name, "%.*s", length, a);
    for (char& c : e.name) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (length < 10 && std::all_of(a, b, [](char c) { return c >= '0' && c <= '9'; })) e.id = std::atoi(e.name);

    char* behind;
    const double v = _strtod_l(equals + 1, &behind, plain);
    if (behind == equals + 1 || behind > end) return false;
    e.speed = v >= kFastest ? kFastest : v >= kSlowest ? static_cast<float>(v) : kSlowest;
    a = behind;
    b = end;
    Trim(a, b);
    return a == b;
}

void ReadSingles() {
    gSingleCount = 0;
    const bool full = std::strlen(gSinglesText) + 1 >= sizeof gSinglesText;      // then the last entry may be only a part of one
    for (const char* p = gSinglesText; *p;) {
        const char* const end = p + std::strcspn(p, ",");
        if (full && !*end) {
            Log("ActionSpeeds is too long: from letter %d on it is ignored", static_cast<int>(p - gSinglesText) + 1);
            break;
        }
        Single e;
        if (ReadSingle(p, end, e)) {
            if (gSingleCount < static_cast<int>(std::size(gSingles))) gSingles[gSingleCount++] = e;
        } else if (std::strspn(p, " \t") < static_cast<std::size_t>(end - p)) {
            Log("ActionSpeeds: ignored %.*s (write Weapon:ACTION=speed or Weapon:number=speed, for example LongSword:FINISH_ATTACK=1)",
                static_cast<int>(end - p), p);
        }
        p = *end ? end + 1 : end;
    }
}

// ---------- the game's code: the same places as the SharpPluginLoader version checks ----------
// "set the motion speed" (object, speed), the whole function
constexpr const char* kSetterCode =
    "48 8B 81 70 04 00 00 48 05 38 01 00 00 74 2C F3 0F 11 48 6C 48 8B 81 68 04 00 00 F3 0F 11 88 1C 01 00 00 "
    "F3 0F 11 88 CC 02 00 00 F3 0F 11 88 7C 04 00 00 F3 0F 11 88 2C 06 00 00 C3";
// its call in the hunter's update: the product of the factors, the store, the call, the layers for parts of the body, and the factor going
// back to 1. It shows that the places in the hunter used below are right.
constexpr uint64_t kCaller = 0x1F65EC1, kCallerCall = 0x38;                 // kCallerCall: the E8 of the call
constexpr const char* kCallerCode =
    "F3 41 0F 10 8E 88 E1 00 00 49 8B CE F3 41 0F 59 8E 80 E1 00 00 F3 41 0F 59 8E 8C E1 00 00 F3 0F 59 8F 84 00 00 00 "
    "F3 41 0F 59 8E F8 B2 00 00 F3 41 0F 11 8E 7C E1 00 00 E8 ?? ?? ?? ?? F3 41 0F 10 B6 90 E1 00 00 33 D2 "
    "F3 41 0F 59 B6 80 E1 00 00 49 8B CE F3 0F 59 B7 EC 01 00 00 F3 41 0F 59 B6 F8 B2 00 00 0F 28 D6 E8 ?? ?? ?? ?? "
    "0F 28 D6 41 8B D5 49 8B CE E8 ?? ?? ?? ?? 0F 28 D6 BA 02 00 00 00 49 8B CE E8 ?? ?? ?? ?? 0F 28 D6 BA 03 00 00 00 49 8B CE "
    "E8 ?? ?? ?? ?? 41 C7 86 80 E1 00 00 00 00 80 3F";

bool SameCode(uint64_t place, const char* code) {
    for (uint64_t at = Exe() + place; *code; ++at, code += code[2] ? 3 : 2) {
        unsigned char now;
        if (!Read(at, now) || (*code != '?' && now != std::strtoul(code, nullptr, 16))) return false;
    }
    return true;
}

// ---------- the game's data ----------
constexpr uint64_t kActionList = addr::Hunter::kActions + addr::Actions::kLists + 3 * addr::Actions::kListSize;       // the weapon's own actions
constexpr uint64_t kParam = 0xE470, kParamUpper = 0x1EC, kUpperFactor = 0xE190;                 // factors of the layers for parts of the body
constexpr uint64_t kSlots[] = {0x11C, 0x2CC, 0x47C, 0x62C}, kBlendSize = 0x90, kBlendSpeed = 0x1A4;
constexpr int kWeaponSet = 3, kFewest = 66, kMost = 400;                    // the game's own lists have 110 to 180 actions

struct Names {                           // the actions of the weapon in hand, as read once
    int weapon = -1, count = 0;          // weapon -1 = not known
    uint64_t list = 0, actions[kMost] = {};
    char name[kMost][kLongestName] = {};                 // "" = no usable name
    Group group[kMost] = {};
};
struct Table { bool on = false; uint64_t list = 0; int count = 0; float speed[kMost] = {}; };   // the multiplier of every action

// what one action did (only while the log is on)
struct Played {
    int set = -1, id = -1, weapon = -1, frames = 0, slow = 0, anew = 0, held = 0, moving = 0;        // anew: see Follow
    char name[kLongestName] = "";
    float multiplier = 1, gameLeast = 0, gameMost = 0, writtenLeast = 0, writtenMost = 0;
    double seconds = 0, motion = 0, speedSeconds = 0;    // how far the motion went, and written speed x seconds
};

// ---------- the hook. The game runs the hunter's update on threads of its own ----------
std::atomic<bool> gReady{false};         // false before start() and after stop(): the hook only passes the calls on
std::atomic<uint64_t> gPlayer{0};
std::atomic<ULONGLONG> gBeat{0};         // the last tick
constexpr ULONGLONG kStopped = 1500;     // ms without a tick: nothing is sped up

SRWLOCK gTurn = SRWLOCK_INIT;            // for everything from here to gLost
struct Turn {
    Turn() { AcquireSRWLockExclusive(&gTurn); }
    ~Turn() { ReleaseSRWLockExclusive(&gTurn); }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;
};
Table gTable;
Names gNames;                            // written by the game thread only
struct Last { uint64_t unit = 0; float multiplier = 1, game = 0, written = 0, upperGame = 0, upperWritten = 0; } gLast;
long long gCalls, gMultiplied, gOthers;  // speeds the game set for the hunter, those that were changed, calls with another value
Played gNow, gDone[64];
int gDoneCount, gLost;

using SetSpeed = void (*)(uint64_t unit, float speed);
SetSpeed gSetSpeed;
std::atomic<bool> gHeldKnown{false};     // MotionSpeedLocked can answer

uint32_t Bits(float v) { return std::bit_cast<uint32_t>(v); }

float MultiplierOf(uint64_t unit, const Action& a) {
    if (!gTable.on || a.set != kWeaponSet || a.id < 0 || a.id >= gTable.count) return 1;
    const float m = gTable.speed[a.id];
    uint64_t list;
    if (m == 1) return 1;
    const ULONGLONG beat = gBeat.load(std::memory_order_acquire);           // before the clock: a tick may come in between
    if (GetTickCount64() - beat > kStopped) return 1;
    return Read(unit + kActionList, list) && list == gTable.list ? m : 1;   // the table is only right for the list it was made from
}

void PushNow() {
    if (!gNow.frames) return;
    if (gDoneCount == static_cast<int>(std::size(gDone))) ++gLost;
    else gDone[gDoneCount++] = gNow;
}

// For the log: one entry per action, and what the animation did with the speed of the frame before.
//   anew = something wrote another speed since the frame before, mostly the game itself (when the motion changes, for example)
//   held = another mod of this author holds the speed. It does so later in the frame and the game writes its own again, so "anew" does not see it
void Follow(uint64_t unit, const Action& a, float m, float game, float written) {
    static double lastTime;
    static float lastFrame, lastWritten;
    static bool lastKnown;
    const double now = Seconds(), step = lastTime > 0 ? now - lastTime : 0;
    lastTime = now;
    const bool gap = step <= 0 || step > 0.25;           // loading, a cutscene, or the log was just switched on
    if (gap || !gNow.frames || gNow.set != a.set || gNow.id != a.id || gNow.multiplier != m || gNow.weapon != gNames.weapon) {
        PushNow();
        gNow = {.set = a.set, .id = a.id, .weapon = gNames.weapon, .multiplier = m, .gameLeast = game, .gameMost = game, .writtenLeast = written,
                .writtenMost = written};
        if (a.set == kWeaponSet && a.id >= 0 && a.id < gNames.count) std::memcpy(gNow.name, gNames.name[a.id], sizeof gNow.name);
    } else {
        gNow.seconds += step;
    }
    ++gNow.frames;
    gNow.gameLeast = std::min(gNow.gameLeast, game);
    gNow.gameMost = std::max(gNow.gameMost, game);
    gNow.writtenLeast = std::min(gNow.writtenLeast, written);
    gNow.writtenMost = std::max(gNow.writtenMost, written);
    if (game < 0.5f) ++gNow.slow;
    if (float speed; gHeldKnown.load(std::memory_order_acquire) && MotionSpeedLocked(unit, speed)) ++gNow.held;

    const uint64_t layer = Ptr(unit + addr::Hunter::kAnimLayer);
    float frame = 0, used = 0;
    const bool known = layer && Read(layer + addr::AnimLayer::kFrame, frame) && Read(layer + addr::AnimLayer::kSpeed, used) && std::isfinite(frame);
    if (!gap && lastKnown && known) {
        if (used != lastWritten) ++gNow.anew;
        else if (gNow.frames > 1 && frame > lastFrame) { // within one action and one motion
            gNow.motion += frame - lastFrame;
            gNow.speedSeconds += lastWritten * step;
            ++gNow.moving;
        }
    }
    lastFrame = frame;
    lastKnown = known;
    lastWritten = written;
}

void Finish(uint64_t unit, float game, float written, float m) {
    float upperGame = 0, upperWritten = 0, factor, upper, slow, own;
    if (m != 1 && Read(unit + addr::Hunter::kSpeedFactor, factor)) {
        // The game's own copy of the product: the moving parts of the weapon take their speed from it. And the game now sets the layers for
        // parts of the body from the factor and then puts it back to 1, in every frame: multiplying it keeps them in step with the body.
        const float faster = factor * m;
        Write(unit + addr::Hunter::kSpeedProduct, written);
        Write(unit + addr::Hunter::kSpeedFactor, faster);
        const uint64_t param = Ptr(unit + kParam);
        if (Read(unit + kUpperFactor, upper) && Read(unit + addr::Hunter::kHitStop, slow) && param && Read(param + kParamUpper, own)) {
            upperGame = upper * factor * own * slow;
            upperWritten = upper * faster * own * slow;
        }
    }
    Turn turn;
    ++gCalls;
    if (m != 1) ++gMultiplied;
    gLast = {unit, m, game, written, upperGame, upperWritten};
}

void OnSetSpeed(uint64_t unit, float speed) {
    float written = speed, m = 1, stored;
    bool hunter = false;
    if (unit && gReady.load(std::memory_order_acquire) && unit == gPlayer.load(std::memory_order_relaxed)) {
        hunter = Read(unit + addr::Hunter::kSpeedProduct, stored) && Bits(stored) == Bits(speed);
        Action a;
        if (hunter) CurrentAction(unit, a);
        Turn turn;
        if (hunter) {
            m = MultiplierOf(unit, a);
            if (m != 1) written = speed * m;
            if (!std::isfinite(written)) {
                written = speed;
                m = 1;
            }
            if (gDetail.load(std::memory_order_relaxed)) Follow(unit, a, m, speed, written);
        } else {
            ++gOthers;
        }
    }
    gSetSpeed(unit, written);
    if (hunter) Finish(unit, speed, written, m);
}

// ---------- a speed that was left behind (once per tick) ----------
// In a cutscene the game does not set the hunter's speed, so the last value of an attack would stay. When the hunter's update has not come by
// for a few frames after a sped-up one, the game's own value is put back, but only where the value of this mod still is.
constexpr int kStaleTicks = 3;

int PutBack(uint64_t address, float ours, float game) {
    uint32_t now;
    return Read(address, now) && now == Bits(ours) && Write(address, game);
}

int PutBackLayer(uint64_t layer, uint64_t blend, uint64_t index, float ours, float game) {
    int n = 0;
    for (uint64_t slot : kSlots) if (layer) n += PutBack(layer + index * addr::AnimLayer::kLayerSize + slot, ours, game);
    if (blend) n += PutBack(blend + index * kBlendSize + kBlendSpeed, ours, game);
    return n;
}

int gRestores;

bool RestoreLeftOver() {
    static long long seenCalls;
    static int quietTicks;
    Last l;
    {
        Turn turn;
        if (gCalls != seenCalls) {
            seenCalls = gCalls;
            quietTicks = 0;
            return false;
        }
        if (gLast.multiplier == 1 || ++quietTicks < kStaleTicks) return false;
        gLast.multiplier = 1;
        l = gLast;
    }
    if (!l.unit || l.unit != gPlayer.load(std::memory_order_relaxed) || l.written == l.game) return false;
    const uint64_t layer = Ptr(l.unit + addr::Hunter::kAnimLayer), blend = Ptr(l.unit + addr::Hunter::kBlend);
    int n = PutBack(l.unit + addr::Hunter::kSpeedProduct, l.written, l.game) + PutBackLayer(layer, blend, 0, l.written, l.game);
    if (l.upperWritten != l.upperGame)
        for (uint64_t i = 1; i <= 4; ++i) n += PutBackLayer(layer, blend, i, l.upperWritten, l.upperGame);
    if (!n) return false;
    ++gRestores;
    return true;
}

// ---------- the log ----------
struct Sum { long long actions, frames, slow, anew, held; double motion, speedSeconds; } gSums[2];    // at the game's own speed; sped up

void WriteActions() {
    static Played done[std::size(gDone)];
    int count;
    {
        Turn turn;
        count = gDoneCount;
        std::copy(gDone, gDone + count, done);
        gDoneCount = 0;
    }
    for (int i = 0; i < count; ++i) {
        const Played& p = done[i];
        const bool faster = p.multiplier != 1;
        Sum& s = gSums[faster];
        ++s.actions;
        s.frames += p.frames;
        s.slow += p.slow;
        s.anew += p.anew;
        s.held += p.held;
        s.motion += p.motion;
        s.speedSeconds += p.speedSeconds;
        char name[kLongestName + 24] = "", slow[48] = "", held[64] = "", anew[80] = "", motion[80] = "";
        if (p.set == kWeaponSet && p.weapon >= 0) std::snprintf(name, sizeof name, " %s:%s", kWeapons[p.weapon].key, *p.name ? p.name : "?");
        if (p.slow) std::snprintf(slow, sizeof slow, ", slow frames (hit-stop) %d", p.slow);
        if (p.held) std::snprintf(held, sizeof held, ", another mod held the speed on %d frames", p.held);
        if (p.anew) std::snprintf(anew, sizeof anew, ", the game or another mod set the speed anew on %d frames", p.anew);
        if (p.moving && p.speedSeconds > 0)
            std::snprintf(motion, sizeof motion, ", motion %.4g frames, %.3g per second at speed 1", p.motion, p.motion / p.speedSeconds);
        Detail("%s %d:%d%s x%.3g, %d frames in %.2f s, the game's speed %.3g..%.3g, written %.3g..%.3g%s%s%s%s", faster ? "FASTER" : "normal",
               p.set, p.id, name, p.multiplier, p.frames, p.seconds, p.gameLeast, p.gameMost, p.writtenLeast, p.writtenMost, slow, held, anew,
               motion);
    }
}

void Summary(const char* why) {
    if (!gDetail.load(std::memory_order_relaxed)) return;
    WriteActions();
    long long calls, multiplied, others;
    int lost;
    {
        Turn turn;
        calls = gCalls;
        multiplied = gMultiplied;
        others = gOthers;
        lost = gLost;
    }
    Detail("SUMMARY (%s), since the start: the game set the hunter's speed %lld times, %lld of them multiplied; calls with another value %lld; "
           "left-over speeds put back %d; actions missing in this log %d", why, calls, multiplied, others, gRestores, lost);
    for (int k = 1; k >= 0; --k) {
        const Sum& s = gSums[k];
        Detail("  %s actions %lld, frames %lld, slow frames (hit-stop) %lld, speed held by another mod %lld, set anew by the game or another mod "
               "%lld, motion frames per second at speed 1: %.1f", k ? "sped-up" : "normal ", s.actions, s.frames, s.slow, s.held, s.anew,
               s.speedSeconds > 0 ? s.motion / s.speedSeconds : 0.0);
    }
    Detail("  (when the two last numbers are about the same, the sped-up motions really ran at the written speed)");
}

// ---------- the actions of the weapon in hand ----------
enum class Now { Waiting, Disabled, DualBladesLeft, On };
constexpr const char* kNowNames[] = {"waiting", "switched off", "dual blades left to the other mod", "on"};
Now gNowState = Now::Waiting;
bool gTableStale = true;                 // build the table anew
double gReadAgainAt;

void DropTable() {
    Turn turn;
    gTable.on = false;
}

void Forget() {
    {
        Turn turn;
        gNames.weapon = -1;
        gNames.count = 0;
    }
    gTableStale = true;
    gReadAgainAt = 0;
}

// Splits "WP_nn::NAME".
bool Split(const char* full, int& weapon, const char*& name) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (std::strncmp(full, "WP_", 3) != 0 || !digit(full[3]) || !digit(full[4]) || full[5] != ':' || full[6] != ':' || !full[7]) return false;
    weapon = (full[3] - '0') * 10 + full[4] - '0';
    name = full + 7;
    return true;
}

// The names of all actions in the list. Every name must belong to the same weapon; otherwise nothing is used: the list is being changed, or it
// is not what this mod knows.
bool ReadNames(uint64_t list, const uint64_t* actions, int count, char (&why)[200]) {
    static Names n;
    n.list = list;
    n.count = count;
    n.weapon = -1;
    int known = 0;
    for (int i = 0; i < count; ++i) {
        n.actions[i] = actions[i];
        n.name[i][0] = 0;
        n.group[i] = kOther;
        uint64_t text;
        char full[kLongestName + 1];
        if (!Plausible(actions[i]) || !Read(actions[i] + addr::Actions::kActionName, text) || !ReadText(text, full, sizeof full) ||
            std::strlen(full) >= kLongestName) continue;
        int weapon;
        const char* name;
        if (!Split(full, weapon, name)) {
            std::snprintf(why, sizeof why, "action %d has the unknown name '%s'", i, full);
            return false;
        }
        if (n.weapon < 0) n.weapon = weapon;
        if (weapon != n.weapon) {
            std::snprintf(why, sizeof why, "action %d belongs to weapon %d, the others to weapon %d", i, weapon, n.weapon);
            return false;
        }
        std::snprintf(n.name[i], kLongestName, "%s", name);
        ++known;
    }
    if (n.weapon < 0 || n.weapon >= kWeaponCount) {
        if (n.weapon < 0) std::snprintf(why, sizeof why, "no action has a name");
        else std::snprintf(why, sizeof why, "weapon %d is not known", n.weapon);
        return false;
    }
    if (known < kFewest) {
        std::snprintf(why, sizeof why, "only %d of %d actions have a name", known, count);
        return false;
    }
    for (int i = 0; i < count; ++i) if (n.name[i][0]) n.group[i] = GroupOf(n.weapon, n.name[i]);
    Turn turn;
    gNames = n;
    return true;
}

// For the log: names in the lists above that the game does not have.
void TellMissing() {
    const WeaponActions& w = kWeapons[gNames.weapon];
    for (const char* p : {w.attack, w.draw, w.charge, w.reload, w.morph})
        while (*p) {
            const std::size_t word = std::strcspn(p, " ");
            bool there = false;
            for (int i = 0; i < gNames.count && !there; ++i) there = std::strlen(gNames.name[i]) == word && !std::memcmp(gNames.name[i], p, word);
            if (!there) Detail("%s: %.*s is not in the game's list, so it is not sped up", w.key, static_cast<int>(word), p);
            p += word + (p[word] == ' ');
        }
}

// Reads the names again when the list of the hunter is another one. The list is compared as a whole in every tick, so a table is never used
// with the actions of another weapon.
void CheckActionList(uint64_t player, bool weaponChanged, double now) {
    static uint64_t actions[kMost];
    static char lastWhy[200];
    static int told;
    uint64_t list;
    int count;
    const bool ok = Read(player + kActionList, list) && Plausible(list) && Read(player + kActionList + addr::Actions::kListCount, count) &&
                    count >= kFewest && count <= kMost && Read(list, actions, static_cast<std::size_t>(count) * 8);
    const bool same = ok && !weaponChanged && gNames.weapon >= 0 && gNames.list == list && gNames.count == count &&
                      std::equal(actions, actions + count, gNames.actions);
    if (same) return;
    if (gNames.weapon >= 0 || weaponChanged) {
        DropTable();
        Forget();
    }
    if (!ok || now < gReadAgainAt) return;
    gReadAgainAt = now + 0.5;
    char why[200] = "";
    if (ReadNames(list, actions, count, why)) {
        lastWhy[0] = 0;
        if (gDetail.load(std::memory_order_relaxed)) TellMissing();
        return;
    }
    if (!std::strcmp(why, lastWhy)) return;
    std::memcpy(lastWhy, why, sizeof why);
    if (++told <= 10) Log("the weapon's action list is not as expected, so nothing is sped up: %s", why);
}

void BuildTable() {
    static Table t;
    const int weapon = gNames.weapon;
    const bool draw = gSettings[kDrawAttacks].On();
    const float speed = RowOf(weapon).F();
    const float speeds[kGroupCount] = {1, speed, draw ? speed : 1, gSettings[kChargeSpeed].F(), gSettings[kReloadSpeed].F(),
                                       gSettings[kMorphSpeed].F()};
    int found[kGroupCount] = {}, singles = 0;
    t.on = true;
    t.list = gNames.list;
    t.count = gNames.count;
    for (int i = 0; i < t.count; ++i) {
        t.speed[i] = speeds[gNames.group[i]];
        ++found[gNames.group[i]];
    }
    for (int k = 0; k < gSingleCount; ++k) {
        const Single& e = gSingles[k];
        if (e.weapon != weapon) continue;
        int at = e.id;
        for (int i = 0; i < t.count && at < 0; ++i) if (!std::strcmp(gNames.name[i], e.name)) at = i;
        if (at < 0 || at >= t.count) {
            Detail("ActionSpeeds: %s has no action %s", kWeapons[weapon].key, e.name);
            continue;
        }
        t.speed[at] = e.speed;
        ++singles;
    }
    Detail("%s: %d actions; attack %d at x%.3g, draw %d %s, charge %d at x%.3g, reload %d at x%.3g, morph %d at x%.3g, single %d",
           kWeapons[weapon].key, t.count, found[kAttack], speed, found[kDraw], draw ? "too" : "off", found[kCharge], speeds[kCharge],
           found[kReload], speeds[kReload], found[kMorph], speeds[kMorph], singles);
    Turn turn;
    gTable = t;
}

// ---------- the game's thread ----------
// For the log: whether another mod of this author holds the speed. PrepareMotionSpeed would put in the hook when nobody has it yet, and this mod
// does not need it; so it is only called when the table is there (its name is the one in lwy_game.cpp).
void LookForHeldSpeeds() {
    if (gDetail.load(std::memory_order_relaxed) && !gHeldKnown.load(std::memory_order_relaxed) && Find("MotionSpeed.1"))
        gHeldKnown.store(PrepareMotionSpeed(), std::memory_order_release);
}

void Step(uint64_t player, bool weaponChanged) {
    static double otherModAt;
    static bool otherModOn;
    const double now = Seconds();
    if (RestoreLeftOver()) Detail("the game stopped setting the hunter's speed (cutscene): its own value was put back");
    if (player != gPlayer.load(std::memory_order_relaxed)) {
        DropTable();
        gPlayer.store(player, std::memory_order_relaxed);
        Forget();
    }
    if (!player) {
        gNowState = Now::Waiting;
        return;
    }
    CheckActionList(player, weaponChanged, now);
    if (now >= otherModAt) {
        otherModAt = now + 1;
        LookForHeldSpeeds();
        if (const bool on = ModSwitchedOn("DualBladesSpeed"); on != otherModOn) {
            otherModOn = on;
            gTableStale = true;
            Log("Dual Blades Speed is %s", on ? "on: the dual blades are left to it" : "off: the dual blades are sped up by this mod");
        }
    }
    const Now state = !gSettings[kEnabled].On() ? Now::Disabled : gNames.weapon < 0 ? Now::Waiting :
                      gNames.weapon == kDualBlades && otherModOn ? Now::DualBladesLeft : Now::On;
    if (state != Now::On) DropTable();
    else if (gTableStale || !gTable.on) {
        BuildTable();
        gTableStale = false;
    }
    if (state != gNowState)
        Detail("state: %s -> %s%s%s", kNowNames[static_cast<int>(gNowState)], kNowNames[static_cast<int>(state)], gNames.weapon < 0 ? "" : ", ",
               gNames.weapon < 0 ? "" : kWeapons[gNames.weapon].key);
    gNowState = state;
}

WeaponWatch gWeaponWatch;
QuestWatch gQuestWatch;

void Tick() {
    gBeat.store(GetTickCount64(), std::memory_order_relaxed);
    const uint64_t player = MainPlayer();
    Step(player, gWeaponWatch.Poll(player));
    WriteActions();
    for (QuestEvent e; (e = gQuestWatch.Poll()) != QuestEvent::None;) if (e == QuestEvent::Left) Summary("quest left");
}

void Changed() {
    static char known[sizeof gSinglesText];
    SetAtOnce();
    if (std::strcmp(known, gSinglesText) != 0) {         // only when it is new: a slider that moves calls this several times a second
        ReadSingles();
        std::memcpy(known, gSinglesText, sizeof known);
    }
    gTableStale = true;
}

bool Start() {
    const uint64_t setter = addr::kSetMotionSpeed.rva, call = kCaller + kCallerCall;
    std::int32_t distance;
    if (!SameCode(kCaller, kCallerCode) || !Read(Exe() + call + 1, distance) || call + 5 + static_cast<uint64_t>(std::int64_t{distance}) != setter) {
        Log("the game's code is not as expected (the hunter's motion speed)");
        return false;
    }
    if (!SameCode(setter, kSetterCode)) {
        Log("the function that sets the motion speed is not as expected; perhaps another mod hooks it");
        return false;
    }
    HookRequest hook{SpotOf(addr::kSetMotionSpeed, 7), reinterpret_cast<void*>(&OnSetSpeed), reinterpret_cast<void**>(&gSetSpeed),
                     "hunter's motion speed", HookState::Busy};
    if (!InstallHooks(&hook, 1) || hook.state != HookState::Ok) return false;
    gReady.store(true, std::memory_order_release);
    return true;
}

// The game writes its own speed again in the next frame, so there is nothing to put back.
void Stop() {
    Summary("stopped");
    gReady.store(false, std::memory_order_release);
    DropTable();
}

// The line in the menu. The page itself says it when the mod is switched off or could not start.
void State(char* to, int size, bool ja) {
    const auto n = static_cast<std::size_t>(size);
    if (gNowState == Now::On && gNames.weapon >= 0) {
        const Setting& row = RowOf(gNames.weapon);
        if (ja) std::snprintf(to, n, "いまの武器は%s：%.3g 倍。", row.ja, row.value);
        else std::snprintf(to, n, "You hold the %s: x%.3g.", row.en, row.value);
    } else if (gNowState == Now::DualBladesLeft) {
        std::snprintf(to, n, "%s", ja ? "双剣は、入っている MOD「双剣の攻撃を速く」に任せています。" : "Your Dual Blades are left to the mod Dual Blades Speed, which is on.");
    } else if (gNowState == Now::Waiting && gReady.load(std::memory_order_relaxed)) {        // not when it cannot work: the menu says that by itself
        std::snprintf(to, n, "%s", ja ? "ハンターが出るのを待っています。" : "Waiting for your hunter.");
    } else {
        to[0] = 0;
    }
}

}  // namespace

const lwy::Mod lwy::kMod = {
    .name = "AttackFaster", .version = MOD_VERSION, .splDll = "AttackFaster.dll",
    .titleEn = "Attack Faster with Any Weapon", .titleJa = "全武器の攻撃を速く",
    .aboutEn = "Faster attacks with all 14 weapons.", .aboutJa = "全 14 武器の攻撃が速くなります。",
    .settings = gSettings, .settingCount = static_cast<int>(std::size(gSettings)),
    .changed = Changed, .start = Start, .tick = Tick, .stop = Stop, .changedWhileOff = true};
