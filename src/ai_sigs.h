// ai_sigs.h - Watchmen Menu 0.2.0-preview6, ai_heroes group: addresses, member offsets, command hashes and the four feature
// signatures (s20/research_ai_heroes.md). Kept apart from game.h so the group stays in its own files; the self-test host includes
// it to place the signatures in its fake code. Evidence: member offsets [code: script member tables, findings/wp0_script_layout.json],
// hashes [code: handler registrations], signature bytes and float constants [measured: exe bytes, s20/work_ai].
#pragma once
#include "game.h"

namespace game {

// ---- script classes by id: ScriptClass_GetByIndex 0x47C4E7 = [[0xC89EBC] + id * 4] [measured: disassembly]
constexpr uintptr_t kScriptClassTable = 0x00C89EBC;
constexpr int32_t   kClsEnemy = 364, kClsTriggerActionCamera = 408, kClsAnimationState = 324, kClsAnimationClass = 295, kClsWeaponBase = 256,
                    kClsCharacterRoot = 189, kClsBehaviorHandler = 133, kClsPlayerCtrl = 287;
constexpr int32_t   kClsMaxId = 700;                   // probes look a class pointer up among ids 0..700

// ---- CharacterRoot members (ov_sigs.h: +0x04 m_eanimationctrl, +0x08 m_ebehaviorhandler; game.h: +0x58 / +0x5C headings, +0x68 min health)
constexpr uint32_t  kCR_MoveSpeed = 0x54, kCR_Logic = 0x144, kCR_Weapon = 0xD4, kCR_WeaponBone = 0xD8, kCR_NextWeapon = 0x15C,
                    kCR_WeaponType = 0x190;
// ---- BehaviorHandler members (+0x0C _eactiverootbehavior is kBH_ActiveRoot in ov_sigs.h)
constexpr uint32_t  kBH_RootList = 0x10, kBH_EntityList = 0x20;
// ---- Enemy root behaviour members (+0x2C _istate is kEnemy_IState in ov_sigs.h); _forcedstate is a struct handle: data = [h+4],
//      data +0x00 iForcedState, +0x04 nForcedStateStopTime, +0x08 iForcedStateStopCriteriaBitMask, +0x0C tHasBeenStarted
constexpr uint32_t  kEnemy_Root = 0x00, kEnemy_Forced = 0x10;
// ---- AnimationCtrlWM members
constexpr uint32_t  kACW_Class = 0x00, kACW_SpeedFactor = 0x08, kACW_SlaveOf = 0x60, kACW_SpeedNow = 0x70, kACW_ClassId = 0x108,
                    kACW_CharSpeed = 0x10C;
// ---- AnimationClass members; AnimationState +0x0C m_istateid is kAS_StateId (ov_sigs.h)
constexpr uint32_t  kACl_SystemType = 0x00, kACl_ClassId = 0x04, kACl_Speed = 0x08, kACl_Default = 0x0C, kACl_Named = 0x20;
// ---- logical children of a Node [code: decompile field names; research 2.3]
constexpr uint32_t  kNode_FirstChild = 0x4C, kNode_NextSibling = 0x50;
// ---- WeaponBase members
constexpr uint32_t  kWB_Type = 0x00, kWB_Effect = 0x04, kWB_OneHanded = 0x0C, kWB_Durability = 0x14, kWB_Owned = 0x1C;
// ---- TriggerActionCamera members (class id 408)
constexpr uint32_t  kTAC_Camera = 0x18, kTAC_DisablePlayer = 0x24, kTAC_PauseEnemyAttack = 0x28, kTAC_Skipable = 0x2C, kTAC_UnskipTime = 0x30,
                    kTAC_OnSkipped = 0x40, kTAC_OnEnd = 0x44, kTAC_Tour = 0x58, kTAC_PlayerId = 0x60;
// ---- PlayerManager / PlayerCtrl members (game.h: kPM_PlayerCtrls 0x00, kPC_CameraCtrl 0x38, kPC_SingleHud 0x4C, kPC_PlayerHud 0x54)
constexpr uint32_t  kPM_PvpInSingle = 0x10, kPM_PvpBegun = 0x14;
constexpr uint32_t  kPC_Character = 0x00, kPC_Playable = 0x34, kPC_PlayerId = 0x3C, kPC_SingleCam = 0x40;
// ---- CharacterRootLogic members (+0x3C _echaracterroot is kCRL_CharacterRoot in game.h)
constexpr uint32_t  kCRL_UniqueAttack = 0x20, kCRL_AnimCtrl = 0x44, kCRL_Combo = 0x94, kCRL_LastSpecial = 0xA0;
constexpr int32_t   kSpecialFinisher = 3, kSpecialThrow = 4, kSpecialCounter = 12, kSpecialStomp = 0x1D; // CONTROL_ACTION_TYPES
// ---- AchievementPart2Ctrl members, SessionLogLib
constexpr uint32_t  kAch_Bagged = 0x20, kAch_Defeated = 0x28, kAch_Hits = 0x54;
constexpr uintptr_t kSessionLogLib = 0x00E171BC;       // [[lib+0x10]+0] = SessionLogCtrl (initialize_local 0x8188BA)
// ---- the game's own kill (CharacterSpawner.Kill 0x698584 / TriggerKill.Kill 0x871861) [code + measured disassembly]:
//      slot = 0; StructType_New(ecx = [0xE16AEC], &slot) 0x4ED764 (ret 4); [[slot]+4]+0x08 = 100000.0f;
//      SendByHash(root, give_damage, {0, slot}); StructType_Destroy(ecx = [0xE16AEC], &slot) 0x4ED70E (ret 4)
constexpr uintptr_t kDamageStructType = 0x00E16AEC;
constexpr uintptr_t kStructNew = 0x004ED764, kStructDestroy = 0x004ED70E;
static const Signature kSigStructNew = { 0x004ED764, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x53, 0x56, 0x57, 0x8B, 0xF1, 0x6A, 0x03, 0xB9, 0xA8, 0xFC, 0xD8 }, "StructType_New" };
static const Signature kSigStructDestroy = { 0x004ED70E, { 0x8B, 0x44, 0x24, 0x04, 0x53, 0x33, 0xDB, 0x39, 0x18, 0x56, 0x8B, 0xF1, 0x74, 0x43, 0x57, 0x33 }, "StructType_Destroy" };

// ---- command hashes [code: handler registrations]
constexpr uint32_t  kHashSetPause = 0x0682706B;        // BehaviorHandler.command_set_pause(truth) 0x618F33
constexpr uint32_t  kHashSetMovement = 0xFF19AA2F;     // CharacterRoot.command_set_movement(number move heading, number face heading, number speed)
constexpr uint32_t  kHashForceAnim = 0x1FB9A3BD;       // AnimationCtrl.command_force_anim_always(integer, number, number) 0x5B31EF
constexpr uint32_t  kHashForceAnimState = 0x64C3F1C7;  // AnimationCtrl.command_force_animstate_always(entity, number, number) 0x5B3259 (not sent yet: PA2)
constexpr uint32_t  kHashGiveDamage = 0x6EF816A1;      // CharacterRoot.command_give_damage(characterdamagestruct)
constexpr uint32_t  kHashPmReset = 0x905A5BC1;         // PlayerManager.command_reset(truth)
constexpr uint32_t  kHashActivateCtrl = 0x22213C24;    // PlayerCtrl.command_activate_player_ctrl(integer, truth, entity) (StateDeactivated only)
constexpr uint32_t  kHashForceDropWeapon = 0xAAAEA81C; // CharacterRoot.command_force_drop_weapon -> slot 0 = the weapon
constexpr uint32_t  kHashDoActualPickup = 0x0E4AC202;  // WeaponBase.command_do_actual_pickup(entity, number)
// 0.2.0-preview26 (TODO 1r) [code]: CharacterRoot.command_set_weapon(integer iWeaponType) 0x694378 arms a character with a NEW weapon:
// _iweapontype (members +0x190, kCR_WeaponType) = the type; type 0 / 1 takes the character def's weapon collection (CharacterDef members +0x1C one hand,
// +0x20 two hands; a CharacterModelCollection), asks it command_get_model(m_ipriorityweaponmodel = members +0x1C) (0x66CA15: a member
// whose WeaponBase members +0x18 equals the priority is taken first, else the least used), clones it (Entity CloneSelf 0x511445),
// parents it to the character, enables it, ProjectLib.InitializeHierarchy, command_set_ref_model(template), command_do_actual_pickup
// (character, 0). The game itself gives enemies their weapons this way. WeaponSpawner 0x8B3B59 clones a placed weapon the same way.
constexpr uint32_t  kHashSetWeapon = 0xDB10269E;
constexpr uint32_t  kCR_PriorityWeaponModel = 0x1C, kDef_WeaponOneHand = 0x1C, kDef_WeaponTwoHands = 0x20;
constexpr uint32_t  kWB_ModelId = 0x18;
constexpr float     kNoOverride = -1.0f;               // f32 0x9E6A8C "no override" [measured]
constexpr float     kPickupTime = 0.1f;                // f32 0x9E664C, the disarm event's pickup time [measured]
constexpr int32_t   kStateCombatIdle = 9, kStatePickup = 12, kStateBeckon = 70;
constexpr int32_t   kAnimRorschach = 0, kAnimNiteOwl = 1, kAnimEnemy01 = 3, kAnimEnemyBig = 5, kAnimEnemy04 = 10;

// ---- new code patches (pre-hooks: the hook runs, then the trampoline = stolen bytes + jmp back). Each entry is referenced once
//      (its registration dword) and no branch lands in a stolen range [measured: bscan.py]. cdecl command handlers (Task*, args).
// react gate: Enemy.command_react_to_attack(entity eAttacker), g_self = the Enemy behaviour; single ret 0x721F9C
constexpr uintptr_t kEnemyReact = 0x00721958;     constexpr uint32_t kEnemyReactStolen = 6;   // 55 8B EC 83 EC 3C
static const Signature kSigEnemyReact = { 0x00721958, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x3C, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x48, 0x04, 0x53, 0x56 }, "Enemy.command_react_to_attack" };
// SessionLogCtrl.command_log_finishing_move_perform(entity attacker, entity enemy, string); single ret 0x818180
constexpr uintptr_t kLogFinisher = 0x00818042;    constexpr uint32_t kLogFinisherStolen = 6;  // 55 8B EC 83 EC 20
static const Signature kSigLogFinisher = { 0x00818042, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x48, 0x04, 0x8B, 0x15 }, "SessionLogCtrl.command_log_finishing_move_perform" };
// SessionLogCtrl.command_log_combo_performed(entity attacker, integer attackId, entity combo); single ret 0x817BFD
constexpr uintptr_t kLogCombo = 0x00817AB6;       constexpr uint32_t kLogComboStolen = 6;     // 55 8B EC 83 EC 20
static const Signature kSigLogCombo = { 0x00817AB6, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0x8B, 0x4D, 0x08, 0x8B, 0x15, 0xA0, 0x2D, 0xE1, 0x00, 0x53 }, "SessionLogCtrl.command_log_combo_performed" };
// AchievementPart2Ctrl.command_enemy_thrown(entity throwee, integer thrower type 0 Rorschach / 1 Nite Owl); single ret 0x59A941
constexpr uintptr_t kAchThrown = 0x0059A883;      constexpr uint32_t kAchThrownStolen = 5;    // 55 8B EC 51 51
static const Signature kSigAchThrown = { 0x0059A883, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x8B, 0x0D, 0x6C, 0x69, 0xE1, 0x00, 0x53, 0x8B, 0x1D, 0x9C, 0x2D }, "AchievementPart2Ctrl.command_enemy_thrown" };

} // namespace game
