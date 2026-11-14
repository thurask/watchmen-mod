// ov_sigs.h - Watchmen Menu 0.2.0-preview6, overlays group: addresses, offsets and feature signatures (s20/research_overlays.md).
// Kept apart from game.h so the overlays group stays in its own files; the self-test host includes it to place the
// signatures in its fake code. Every value [read from code] unless marked; signature bytes [measured: exe bytes].
#pragma once
#include "game.h"

namespace game {

// ---- world-to-screen: MasterRA render singleton (0x5656D3 stores this; 0x21C bytes)
constexpr uintptr_t kMasterRA = 0x00E165AC;
constexpr uint32_t  kMR_Camera = 0x58, kMR_CamPos = 0x60, kMR_Proj = 0x140, kMR_View = 0x180, kMR_ViewProj = 0x1C0, kMR_ViewportIndex = 0x200;
constexpr uintptr_t kViewportArray = 0x00E165C4, kViewportCount = 0x00E165C8;   // count & 0xFFFFFF
constexpr uintptr_t kGfx = 0x00D91C70;                                           // GfxDx9*
constexpr uint32_t  kGfx_ScreenW = 0x40C, kGfx_ScreenH = 0x410, kGfx_RenderTarget = 0x58; // RT +8 width, +0xC height
constexpr uint32_t  kCam_UseViewport = 0x130, kCam_FovV = 0x134, kCam_Near138 = 0x138, kCam_FarClip = 0x13C, kCam_Viewport = 0x140;
constexpr uintptr_t kPausedMovie = 0x00E144B8;                                   // non-zero: the frame function's paused / movie branch
// ---- characters (CharacterRoot members unless noted)
constexpr uint32_t  kCR_AnimCtrl = 0x004, kCR_BehaviorHandler = 0x008, kCR_AttackTarget = 0x070, kCR_DamageState = 0x16C, kCR_StunLeft = 0x210,
                    kCR_LodLevel = 0x220;
constexpr uint32_t  kBrain_EyePos = 0x10C;        // AIBrainNode.eyePos (native field; getter 0x4818C0)
constexpr uint32_t  kBH_ActiveRoot = 0x0C;        // BehaviorHandler members: _eactiverootbehavior
constexpr uint32_t  kEnemy_IState = 0x2C, kEnemy_CurBehavior = 0x40;               // Enemy root behaviour members
constexpr uint32_t  kPartner_IState = 0x18, kPartner_ModState = 0x1C, kPartner_CurBehavior = 0x2C; // Partner root behaviour members
constexpr uint32_t  kType_NameCstr = 0x10;        // ClassType: String at +0x0C, its char* at +0x10 (Entity::GetTypeName 0x48DFF2)
// ---- animation (AnimationCtrl.command_get_animation_state_id 0x5B2E6E; wp0_script_layout PageStruct)
constexpr uintptr_t kPageListTI = 0x00E16930;     // type info of list(pagestruct): +0x30 slots per element
constexpr uint32_t  kAM_BankList = 0x0C;
constexpr uint32_t  kPage_Layers = 0x00, kPage_Weight = 0x08, kPage_PlayPos = 0x10, kPage_State = 0x1C, kPage_Looping = 0x30, kPage_Played = 0x34;
constexpr uint32_t  kAS_StateId = 0x0C;           // AnimationState members: m_istateid (ANIMATION_STATE)
// ---- statistics (what GfxConsole pages 1 and 3 print, 0x490A45)
constexpr uintptr_t kGfxConsole = 0x00E14ACC;     // GfxConsole*: +4 page, +8 scale, +0xC enabled, +0x10 text box
constexpr uint32_t  kGc_Page = 0x04, kGc_Scale = 0x08, kGc_Enabled = 0x0C, kGc_TextBox = 0x10;
// what the draw 0x490A45 follows without a check on pages 2..4 (read from code; 0.2.0-preview6 review fix):
//   page 2: [0xD8FCE8] defrag heap: vtable +0x54 / +0x50 calls, [[..]+0x1C]+0x3C; [0xD8FCDC] heap 0: vtable +0x54 call
//   page 3: [0xD929AC] sound system: vtable +0xC call, reads +0x50 / +0x54 / +0x19C..+0x1B0 / +0x240
//   page 4: 0x4AF25C mov ecx,[GfxConsole+0x10]; jmp 0x44F209, which calls [0xD929AC] vtable +0x20
//           (the constructor stores 0 at +0x10 when its allocation fails, 0x4B2A04)
constexpr uintptr_t kGcDefragHeap = 0x00D8FCE8, kGcHeap0 = 0x00D8FCDC, kGcSoundSys = 0x00D929AC;
constexpr uint32_t  kGfx_Batches = 0x438, kGfx_Tris = 0x43C, kGfx_Verts = 0x440, kGfx_VisLights = 0x460, kGfx_ShadowLights = 0x464;
constexpr uintptr_t kLightList = 0x00E14614;      // [[..]+4] & 0xFFFFFF = lights
constexpr uintptr_t kWaitForPhys = 0x00E14328, kMainSim = 0x00E1432C, kClothSim = 0x00E14330; // f32 ms
constexpr uintptr_t kPxContacts = 0x00E143A8, kPxPairs = 0x00E143B0, kPxAwake = 0x00E143B8, kPxAxis = 0x00E143C0, kPxSolver = 0x00E143C8,
                    kPxActors = 0x00E143D0, kPxDynActors = 0x00E143D8, kPxStaticShapes = 0x00E143E0, kPxDynShapes = 0x00E143E8, kPxJoints = 0x00E143F0;

// world overlays: a mismatch disables only the world overlays (health bars, NPC info, damage numbers drawing, camera probe)
static const Signature kSigOvWorld[4] = {
	{ 0x00560CBA, { 0x55, 0x8D, 0x6C, 0x24, 0x8C, 0x81, 0xEC, 0x94, 0x00, 0x00, 0x00, 0x53, 0x8B, 0x5D, 0x7C, 0x56 }, "per-camera setup (MasterRA+0x60)" },
	{ 0x00563DD5, { 0x8B, 0x7D, 0xF0, 0x57, 0x8D, 0x4E, 0x60, 0xE8, 0xD9, 0xCE, 0xFF, 0xFF, 0x89, 0x9E, 0x00, 0x02 }, "frame camera loop" },
	{ 0x00565E7E, { 0x6A, 0x00, 0x68, 0x6C, 0x02, 0x00, 0x00, 0x68, 0xB8, 0xE6, 0xA3, 0x00, 0x6A, 0x58, 0x68, 0x1C }, "MasterRA create" },
	{ 0x0042BB74, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14, 0xD9, 0x05, 0x48, 0x9A, 0xC7, 0x00, 0x53, 0xD8, 0x4D, 0x08 }, "PerspectiveFovLH" },
};
// statistics: [0] the draw function that reads the counters (readout and page write), [1] [2] the page write (experimental)
static const Signature kSigOvStats[3] = {
	{ 0x00490A45, { 0xB8, 0x9F, 0xF2, 0x9B, 0x00, 0xE8, 0x01, 0x0E, 0x50, 0x00, 0x83, 0xEC, 0x64, 0x53, 0x8B, 0x1D }, "GfxConsole draw" },
	{ 0x004B2984, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0xD9, 0xE8, 0x56, 0x8B, 0xF1, 0x89, 0x35, 0xCC, 0x4A, 0xE1 }, "GfxConsole ctor" },
	{ 0x0047B067, { 0x8B, 0x0D, 0xCC, 0x4A, 0xE1, 0x00, 0x33, 0xC0, 0x83, 0x79, 0x04, 0x01, 0x8B, 0x4C, 0x24, 0x04 }, "dc_isactive" },
};
// engine log (experimental): the empty stub every compiled-out print calls (lone RET at 0x48D561)
static const Signature kSigLogStub = { 0x0048D55C, { 0x04, 0x00, 0xC2, 0x04, 0x00, 0xC3, 0xF6, 0x44, 0x24, 0x04, 0x01, 0x56, 0x8B, 0xF1, 0xC7, 0x06 }, "empty stub 0x48D561" };
constexpr uintptr_t kLogStub = 0x0048D561;

} // namespace game
