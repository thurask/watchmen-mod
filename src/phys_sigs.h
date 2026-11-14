// phys_sigs.h - Watchmen Menu 0.2.0-preview6, physics group: addresses, offsets, code-patch signatures and the PhysXCore 2.8.1.6
// vtable table (s20/research_physics.md sections 1.3, 2.2, 3.2, 10). Included by phys_game.h and by test_host/host.cpp (which puts
// the real 16-byte signatures at the real addresses). Evidence: [code] decompile / disassembly, [measured] exe or PhysXCore.dll
// bytes, [inferred] reasoned. Nothing here has run in the game yet.
#pragma once
#include <stdint.h>
#include "game.h"

namespace game {

// ---------------------------------------------------------------- PhysicsSystem [0xE1528C] and scene 0 [code]
// NxScene* = [ps + 0x30 + 4 i] (0 world / capsules / ragdolls / triggers, 1 cloth; 0x4F4E31). byte [ps + 0xB0 + i] = 1 while the
// scene's simulate job is posted (set 0x4F4E18), cleared by the wait (0x50A0BB). SceneNode::Update waits both scenes (0x50305C)
// before any script runs and scene 0 is posted again only by the render step, so right after the update (the add-on's slot hook)
// scene 0 is idle and writable.
constexpr uint32_t  kPS_Enabled = 0x04, kPS_Scene0 = 0x30, kPS_SimPending0 = 0xB0;
constexpr uintptr_t kPxStepTimeScene0 = 0x00E1432C;   // f32 PhysX step time of scene 0 in ms (written by the wait 0x50A097; same address as ov_sigs.h kMainSim)
constexpr uintptr_t kScriptDt = 0x00E14304;           // f32 dt the scripts count down with (StateDead 0x6BB82C)
// native types (EntityType globals; casts 0x498723 / 0x5AAD76 walk [obj+4] -> +0x30 parents) [code]
constexpr uintptr_t kTypeRigidBody = 0x00E15218, kTypeCharController = 0x00E151D8;
// CollisionNode +0x154 handle: ab = [[node + 0x154]] (CollisionNode::GetArticulatedBody 0x498E7C); the bodies are the script list
// INLINE at ab + 0x3C (storage +0x3C, count +0x40; ArticulatedBody::GetActorsAsProperty 0x512C9A returns ab + 0x3C) [code]
constexpr uint32_t  kNode_PhysHandle = 0x154, kAB_Bodies = 0x3C;
// RigidBody native fields [code]: +0x3C physics type, +0x40 movement type (0 static, 1 kinematic, 2 dynamic; 0x4F4062),
// +0x48 u16 collision group (0x4FE233), +0xA0 mass, +0xB4 sheet collision mask, +0xC8 NxActor* (0x4F402E and 20 more sites)
constexpr uint32_t  kRB_PhysType = 0x3C, kRB_MoveType = 0x40, kRB_Group = 0x48, kRB_Mass = 0xA0, kRB_SheetMask = 0xB4, kRB_NxActor = 0xC8;
constexpr uint32_t  kNxObj_UserData = 0x04;           // NxActor / NxShape userData = the RigidBody (0x4FE230 / 0x4FE256) [code]
// NxActor vtable offsets (SDK 2.8.1; ret sizes measured in PhysXCore 2.8.1.6) [code + measured]
constexpr uint32_t  kNxA_SetGlobalPosition = 0x18, kNxA_GetGlobalPosition = 0x28, kNxA_GetNbShapes = 0x4C, kNxA_GetShapes = 0x50,
                    kNxA_RaiseActorFlag = 0x64, kNxA_ClearActorFlag = 0x68, kNxA_ReadActorFlag = 0x6C, kNxA_IsDynamic = 0x74,
                    kNxA_GetMass = 0xB8, kNxA_SetLinVel = 0xE0, kNxA_SetAngVel = 0xE4, kNxA_GetLinVel = 0xE8, kNxA_AddForce = 0x120,
                    kNxA_IsSleeping = 0x140, kNxA_WakeUp = 0x15C, kNxA_RaiseBodyFlag = 0x164, kNxA_ClearBodyFlag = 0x168, kNxA_ReadBodyFlag = 0x16C;
// 0.2.0-preview22 (physics gun turning): setGlobalOrientationQuat (its own "NpActor::setGlobalOrientationQuat" string, ret 4) and
// getGlobalOrientationQuat (SDK order after getGlobalOrientation; hidden return pointer, ret 4), the same slots in 2.8.1.6 and 2.8.1.58
// [measured: ghidra_kapow_out/physx_2.8.1.58/FINDINGS.md]; NxQuat (x, y, z, w) [code: getGlobalOrientation 0x1012C460]
constexpr uint32_t  kNxA_SetGlobalOrientationQuat = 0x20, kNxA_GetGlobalOrientationQuat = 0x30;
constexpr uint32_t  kNxS_SetGroupCollFlag = 0xBC, kNxS_GetGroupCollFlag = 0xC0, kNxS_GetNbActors = 0xFC,
                    kNxS_RaycastClosestShape = 0x1C0, kNxS_CheckOverlapCapsule = 0x1F4, kNxS_IsWritable = 0x22C;
constexpr uint32_t  kNxSh_GetActor = 0x04, kNxSh_SetGroup = 0x08, kNxSh_GetGroup = 0x0C, kNxSh_SetGroupsMask = 0x8C, kNxSh_GetGroupsMask = 0x90;
constexpr uint32_t  kPx2816_NpActorVt = 0x0028E9FC, kPx2816_NpSceneVt = 0x00297324;   // RVAs in PhysXCore.dll 2.8.1.6 [measured]
struct PxRva { uint32_t off, rva; const char *name; };
constexpr int kPxActorRvaN = 20;
static const PxRva kPxActorRva[kPxActorRvaN] = {
	{ kNxA_SetGlobalPosition, 0x128DA0, "setGlobalPosition" }, { kNxA_GetGlobalPosition, 0x129C60, "getGlobalPosition" },
	{ kNxA_GetNbShapes, 0x128730, "getNbShapes" }, { kNxA_GetShapes, 0x128740, "getShapes" },
	{ kNxA_RaiseActorFlag, 0x128530, "raiseActorFlag" }, { kNxA_ClearActorFlag, 0x1285D0, "clearActorFlag" },
	{ kNxA_ReadActorFlag, 0x128670, "readActorFlag" }, { kNxA_IsDynamic, 0x12A410, "isDynamic" }, { kNxA_GetMass, 0x126F10, "getMass" },
	{ kNxA_SetLinVel, 0x1272A0, "setLinearVelocity" }, { kNxA_SetAngVel, 0x127380, "setAngularVelocity" },
	{ kNxA_GetLinVel, 0x12A0F0, "getLinearVelocity" }, { kNxA_AddForce, 0x127D90, "addForce" }, { kNxA_IsSleeping, 0x1280F0, "isSleeping" },
	{ kNxA_WakeUp, 0x128800, "wakeUp" }, { kNxA_RaiseBodyFlag, 0x12B840, "raiseBodyFlag" }, { kNxA_ClearBodyFlag, 0x12B950, "clearBodyFlag" },
	{ kNxA_ReadBodyFlag, 0x1286E0, "readBodyFlag" },
	{ kNxA_SetGlobalOrientationQuat, 0x129320, "setGlobalOrientationQuat" }, { kNxA_GetGlobalOrientationQuat, 0x129CA0, "getGlobalOrientationQuat" } };
static const PxRva kPxSceneRva[6] = {
	{ kNxS_SetGroupCollFlag, 0x155740, "setGroupCollisionFlag" }, { kNxS_GetGroupCollFlag, 0x155800, "getGroupCollisionFlag" },
	{ kNxS_GetNbActors, 0x156E00, "getNbActors" }, { kNxS_RaycastClosestShape, 0x154E50, "raycastClosestShape" },
	{ kNxS_CheckOverlapCapsule, 0x155260, "checkOverlapCapsule" }, { kNxS_IsWritable, 0x155350, "isWritable" } };
// NxShapesType / NxForceMode [SDK 2.8.1 header]
constexpr uint32_t  kNxStaticShapes = 1, kNxDynamicShapes = 2, kNxAllShapes = 3, kNxVelocityChange = 2;
// collision groups (COLLISION_GROUP_TYPES) [code]: 1 living capsules, 2 ragdoll-state capsules, 3 ragdoll in world, 5 dynamic world,
// 10 corpses (StateDead command_reset_collision_group(1)), 20-31 per-ragdoll groups while a ragdoll moves
constexpr uint32_t  kGunGroups = 0xFFF00428;          // groups 3, 5, 10 and 20-31: never capsules or animated bodies
// the world groups the player's capsule moves against [code: ENGINE_CONSTANTS.md, CharacterPhysics.command_activate_collision fixes
// world group 2^0 and dynamic world 2^5; StateOnGround's capsule mask 39 = 2^0 + 2^1 + 2^2 + 2^5]: groups 0 and 5. Noclip's
// "inside a wall" test asks static shapes in these groups; which of the two the level's static shapes use is not established
constexpr uint32_t  kWorldGroups = (1u << 0) | (1u << 5);
// CharacterPhysics members [code]: +0xF0 m_vstoredgroundnormal (probe P3)
constexpr uint32_t  kCP_GroundNormal = 0xF0;

// ---------------------------------------------------------------- corpses [code]
constexpr uintptr_t kGameEventLib = 0x00E171A8;       // members +0 g_egameeventctrl (StateDead 0x6BBA02)
constexpr uint32_t  kCL_LodCtrl = 0x20, kLOD_EnemyList = 0x1C; // characterlib members +0x20 CharacterLodCtrl (0x68F252); its members +0x1C list
constexpr uint32_t  kHashUnregisterEnemy = 0x7AFFB503; // CharacterLodCtrl.command_unregister_enemy(entity), args {entity} (0x68F25D)
constexpr uint32_t  kHashBroadcastEvent = 0x05A20A45;  // GameEventCtrl event, args {int id, entity, int 0, float 0, entity 0} (0x6BBA0C)
constexpr int32_t   kEvSubsystemsDeleting = 207;      // CHARACTER_SUBSYSTEMS_DELETING (TriggerConditionCollision listens: RemoveIntruder)
// 0.2.0-preview20 (TODO 1m): the AI brain of a kept body. Every character with an active AIBrainNode holds one entry of the level's
// Kynapse AICharacterProfile pool (MaxCount 34 in every PC Part 2 .aipathdata [data]; FUN_00928000 hands out nothing when it is full
// [code]); the game frees it only in DeleteCharacterRootFragment 0x67625B (end of StateDead / DeleteSubSystems), which a kept body
// never reaches. Enemies activated with the pool full never see anyone and stay IDLING (Enemy.Evaluate 0x72587D) [code + measured].
constexpr uint32_t  kCR_AIBrain = 0x0C;               // CharacterRoot members: entity m_eaibrain [read: script member layout]
constexpr uintptr_t kClassCharacterAIBrain = 0x00E16C14; // script class global CharacterAIBrain
constexpr uint32_t  kHashAIBrainDeactivate = 0x0D645E53; // CharacterAIBrain.command_deactivate (0x64915C), no args: the game's own call
                                                      // (0x67625B, args NULL) -> AIBrainNode::Deactivate 0x4859B0 -> 0x484B8F world remove
constexpr uint32_t  kAIB_KaimEntity = 0x58, kKaim_Flags = 0x98; // AIBrainNode +0x58 Kaim entity, its +0x98 bit 0 = in the AI world (0x484B8F)
// 0.2.0-preview22 (TODO 1m, AI visibility probe; read only except the query) [code]: CharacterAIBrain.command_get_all_targets_no_exception
// 0x649389 returns the brain's AIBrainNode.GetVisibleAIEnemies 0x484C6D -> 0x484235 as list(entity), the candidates of the heroes' target
// choice (command_get_target 0x64956F). A candidate must have its Kaim entity in the world (+0x98 bit 0), be visible to the observer
// (0x4827DF) and have a faction (AIBrainNode +0x8C) that is neither 2 (neutral) nor the observer's. Kaim entity: +0x28 its world, +0x6C its
// profile slot; world +0x10 MaxEntity, [world+0x14]+0x14 entities in it; profile +0x08 pool, pool +0x14 used / +0x18 capacity (0x928000)
constexpr uint32_t  kHashGetAllTargetsNoExc = 0x054ABF87;
// 0.2.0-preview25 (TODO 1m, the cause) [code]: an AIBrainNode gets its Kaim entity from a stock of ready-made entities kept by the
// AIWorldNode (global 0xE13878; vector data +0xDC, count +0xE0 low 24 bits): 0x483976 -> 0x482136 pops one ("No more entities
// available" when empty; the brain's +0x58 stays 0: no AI, no target for the heroes). It goes back only in 0x483DE4 (world remove if
// in it, 0x483935 pushes it back, +0x58 / +0x5C = 0), called by the brain's destructor 0x485814 (vfunc 11) and by
// SetDynamicAvoidanceType. A kept body's brain is never destroyed, so the add-on calls 0x483DE4 itself (thiscall, no arguments).
constexpr uintptr_t kReleaseAIEntity = 0x00483DE4, kAIWorldNode = 0x00E13878;
constexpr uint32_t  kAIW_FreeCount = 0xE0;
constexpr uint32_t  kAIB_Faction = 0x8C, kKaim_World = 0x28, kKaim_Slot = 0x6C;
constexpr uint32_t  kKaim_Profile = 0x64;             // Kaim entity: its profile manager, 0 when the pool had no slot (FUN_00928000 0x928000)
constexpr int       kAiCharacterPool = 34;            // AICharacterProfile MaxCount (data), for the log
constexpr int       kKeptBrainCap = 16;               // 34 - 2 heroes - 16 LOD-enabled enemies (CharacterLodCtrl._imaxenemycount)
// 0.2.0-preview21 (review W-3): the game switches the brain node off before the deactivate (CharacterRoot.DisableSubSystems 0x6763E7:
// thunk 0x5107B2 -> Entity_SetPropertyByHash 0x510737 (__thiscall(node, hash, &value, 0), ret 0xC) with enabled 0x2708ACBA = 0);
// left enabled, any enable change on the node or an ancestor runs AIBrainNode vfunc 26 0x484BFC, which puts the entity back
constexpr uintptr_t kSetPropertyByHash = 0x00510737;
constexpr uint32_t  kHashEnabled = 0x2708ACBA;

// ---------------------------------------------------------------- code patches (16-byte signatures in the original state) [measured]
// CharacterRoot.StateDead 0x6BB12A per-frame countdown (0x6BB806..0x6BB849):
//   if (vel < 0.1 || binstadeath || !tabovekill) ncountdown -= dt else ncountdown = 3.0;  nubercountdown -= dt;
// PR1 0x6BB814 jnp (at rest -> count down) -> 2 nops; PR3 0x6BB81B jne (binstadeath -> count down) -> 2 nops;
// PR2 0x6BB843 fsub [0xE14304] (the 30 s cap) -> 6 nops (fld / fstp stay balanced). Only "below the KillNode" still counts down.
constexpr uintptr_t kPatchDeadRest = 0x006BB814, kPatchDeadLod = 0x006BB81B, kPatchDeadUber = 0x006BB843;
static const Signature kSigDeadRest = { 0x006BB806, { 0xD9, 0x46, 0x14, 0xDC, 0x1D, 0x28, 0x96, 0x9E, 0x00, 0xDF, 0xE0, 0xF6, 0xC4, 0x05, 0x7B, 0x0C }, "StateDead rest countdown" };
static const Signature kSigDeadLod = { 0x006BB812, { 0xC4, 0x05, 0x7B, 0x0C, 0x33, 0xC0, 0x39, 0x46, 0x04, 0x75, 0x05, 0x39, 0x46, 0x0C, 0x75, 0x12 }, "StateDead LOD countdown" };
static const Signature kSigDeadUber = { 0x006BB83D, { 0xD9, 0x5E, 0x08, 0xD9, 0x46, 0x10, 0xD8, 0x25, 0x04, 0x43, 0xE1, 0x00, 0xD9, 0x5E, 0x10, 0x8B }, "StateDead 30 s cap" };
static const uint8_t kOrigDeadRest[2] = { 0x7B, 0x0C }, kOrigDeadLod[2] = { 0x75, 0x05 };
static const uint8_t kOrigDeadUber[6] = { 0xD8, 0x25, 0x04, 0x43, 0xE1, 0x00 };
static const uint8_t kNop6[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
// 0.2.0-preview17: CharacterRootLogic.command_sweep_target_detected(entity, vector) 0x6879ED (hash 0xCD3AD344), called from the
// hero's attack sweep: reads [[[[target +0x10] +0x144] +0x10] +0x1C] +0x10 without a check [measured: build 16 crash at 0x687A36,
// a dead {thug} kept as a ragdoll with members +0x144 = 0]. First 6 bytes 'push ebp; mov ebp,esp; sub esp,0x10' stolen.
constexpr uintptr_t kSweepTarget = 0x006879ED;
constexpr uint32_t kSweepTargetStolen = 6;
static const Signature kSigSweepTarget = { 0x006879ED, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x8B, 0x4D, 0x08, 0x8B, 0x49, 0x10, 0x8B, 0x49, 0x04, 0x8B }, "CharacterRootLogic.command_sweep_target_detected" };
static const uint8_t kOrigSweepTarget[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 };
constexpr uint32_t kCR_SweepCtrl = 0x144; // CharacterRoot members: the object the sweep handler reads (+0x10 -> +0x1C -> +0x10)
// CharacterRoot.command_character_deactivate 0x68F21D: 'je 0x68F31D' (not dead) at 0x68F295 -> 'jmp 0x68F31D' + nop, so a dead
// character keeps its visual when a level trigger switches its area off (DeleteSubSystems 0x696E73 is skipped; the LOD
// unregister before it still runs). Nothing jumps into 0x68F296..0x68F29A [measured, brscan].
constexpr uintptr_t kPatchCharDeactivate = 0x0068F295;
static const Signature kSigCharDeactivate = { 0x0068F291, { 0x83, 0x7D, 0x08, 0x00, 0x0F, 0x84, 0x82, 0x00, 0x00, 0x00, 0x8B, 0x03, 0x8B, 0x80, 0x90, 0x02 }, "CharacterRoot.command_character_deactivate" };
static const uint8_t kOrigCharDeactivate[6] = { 0x0F, 0x84, 0x82, 0x00, 0x00, 0x00 };
static const uint8_t kPatchedCharDeactivate[6] = { 0xE9, 0x83, 0x00, 0x00, 0x00, 0x90 };

} // namespace game
