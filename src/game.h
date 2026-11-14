// game.h - everything watchmen_menu (v0.1 .. v0.2 preview) knows about KapowMultiDEDRM.exe (Watchmen: The End Is Nigh Part 2, PC).
//
// The exe has no ASLR and no relocations (DllCharacteristics 0, relocations stripped): it is always
// mapped at 0x400000, so every address below is absolute. The add-on refuses to touch anything unless
// the build check in core.cpp (watchmen_menu.cpp until 0.2.0-preview7; PE fields + byte signatures below) matches first.
//
// Evidence words: "read from code" = traced in the decompiled dump and checked against the exe bytes;
// "measured" = seen in game files / logs on the user's PC; "inferred" = likely, reason given.
#pragma once
#include <stdint.h>

namespace game {

// ---------------------------------------------------------------- build identity (measured, exe bytes)
constexpr uintptr_t kImageBase      = 0x00400000;
constexpr uint32_t  kTimeDateStamp  = 0x49C240C6;
constexpr uint32_t  kSizeOfImage    = 0x00A5A000;
constexpr uint32_t  kEntryPointRva  = 0x00594B84;
constexpr uint32_t  kTextRva        = 0x00001000;  // .text VirtualAddress
constexpr uint32_t  kTextSize       = 0x005E340B;  // .text VirtualSize
constexpr uint32_t  kTextCrc32      = 0xDC316EC5;  // zlib CRC32 of those bytes (a warning on KapowMultiDEDRM.exe, required on retail)
// Steam retail KapowMulti.exe: the same TimeDateStamp and sections plus the SteamStub section .bind, which holds the entry point.
// Once its wrapper has run, .text equals KapowMultiDEDRM.exe's byte for byte (measured in the game: CRC32 kTextCrc32, every core and
// feature signature and both vtable slots, already when the add-on loads), so the add-on accepts it when that CRC32 matches.
constexpr uint32_t  kRetailSizeOfImage   = 0x00AB0000;
constexpr uint32_t  kRetailEntryPointRva = 0x00A5A2ED;

// IMAGE_FILE_LARGE_ADDRESS_AWARE in the FileHeader Characteristics: without it the 32-bit game has 2 GB of address space, with it
// 4 GB on 64-bit Windows. KapowMultiDEDRM.exe as used here has it (0x0123); Steam retail KapowMulti.exe does not (0x0103) [measured].
constexpr bool exe_large_address_aware(uint16_t characteristics) { return (characteristics & 0x0020) != 0; }

// The exes the add-on knows: the PE header fields the build check compares (load address kImageBase for both) and whether the
// .text CRC32 (kTextCrc32 over kTextRva + kTextSize) must match. Every other check (14 core signatures, the two vtable slots, the
// per-feature signatures) is the same for both, because both run the same code.
enum class ExeKind { none, dedrm, retail };
struct KnownExe
{
	ExeKind kind;
	const char *name;          // as the log, the panel and REPORT.txt name it
	uint32_t stamp, size_of_image, entry_rva;
	bool crc_required;         // false: a mismatch is a yellow warning; true: the exe is refused
};
constexpr KnownExe kKnownExes[] = {
	{ ExeKind::dedrm, "KapowMultiDEDRM.exe (Steamless output, no DRM)", kTimeDateStamp, kSizeOfImage, kEntryPointRva, false },
	{ ExeKind::retail, "KapowMulti.exe (Steam retail, SteamStub)", kTimeDateStamp, kRetailSizeOfImage, kRetailEntryPointRva, true },
};
constexpr int kKnownExeCount = (int)(sizeof(kKnownExes) / sizeof(kKnownExes[0]));

// The table entry a PE header names, or nullptr.
constexpr const KnownExe *known_exe(uint32_t stamp, uint32_t size_of_image, uint32_t entry_rva)
{
	for (int i = 0; i < kKnownExeCount; ++i)
		if (kKnownExes[i].stamp == stamp && kKnownExes[i].size_of_image == size_of_image && kKnownExes[i].entry_rva == entry_rva)
			return &kKnownExes[i];
	return nullptr;
}
constexpr const KnownExe *known_exe(ExeKind kind)
{
	for (int i = 0; i < kKnownExeCount; ++i)
		if (kKnownExes[i].kind == kind)
			return &kKnownExes[i];
	return nullptr;
}
constexpr ExeKind exe_kind(uint32_t stamp, uint32_t size_of_image, uint32_t entry_rva)
{
	return known_exe(stamp, size_of_image, entry_rva) ? known_exe(stamp, size_of_image, entry_rva)->kind : ExeKind::none;
}
// Where the table requires it, the code CRC32 is the proof that the wrapper has put the original code in place.
constexpr bool exe_code_ok(ExeKind kind, uint32_t text_crc)
{
	return known_exe(kind) && (!known_exe(kind)->crc_required || text_crc == kTextCrc32);
}

struct Signature { uintptr_t va; uint8_t bytes[16]; const char *what; };
// 16 bytes at the start of each function the add-on relies on (directly or through the data it reads).
static const Signature kSignatures[] = {
	{ 0x008BDEB8, { 0x55, 0x8B, 0xEC, 0x8B, 0x0D, 0x98, 0xFC, 0xD8, 0x00, 0x83, 0xEC, 0x20, 0x53, 0xE8, 0x65, 0xDA }, "frame function" },
	{ 0x00496294, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x56, 0x57, 0x8B, 0xF1, 0xE8, 0xC6, 0x82, 0xF8, 0xFF, 0x33, 0xC9 }, "SceneNode::Update" },
	{ 0x00596D91, { 0x8B, 0xC1, 0x8B, 0x48, 0x04, 0x8B, 0x49, 0x34, 0x85, 0xC9, 0x74, 0x14, 0xFF, 0x74, 0x24, 0x0C }, "Entity_SendCommand" },
	{ 0x004F99A4, { 0x8B, 0x44, 0x24, 0x04, 0x3B, 0x05, 0x34, 0x2E, 0xA2, 0x00, 0x74, 0x10, 0x6A, 0x00, 0xFF, 0x74 }, "Entity_SendByHash" },
	{ 0x00510737, { 0x55, 0x8B, 0xEC, 0x56, 0xFF, 0x75, 0x10, 0x8B, 0xF1, 0xFF, 0x75, 0x0C, 0x8B, 0x4E, 0x04, 0xFF }, "Entity_SetPropertyByHash" },
	{ 0x00483DE4, { 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0x34, 0x01, 0x00, 0x00, 0x00, 0x74, 0x05, 0xE8, 0x35, 0xFE, 0xFF }, "AIBrainNode release AI entity" }, // 0.2.0-preview25
	{ 0x005037EA, { 0xFF, 0x74, 0x24, 0x0C, 0xFF, 0x74, 0x24, 0x0C, 0xFF, 0x74, 0x24, 0x0C, 0x51, 0x8B, 0x49, 0x04 }, "Entity_GetPropertyByHash" },
	{ 0x00479874, { 0xFF, 0x74, 0x24, 0x0C, 0x8B, 0x44, 0x24, 0x0C, 0x51, 0xA3, 0x9C, 0x2D, 0xE1, 0x00, 0xFF, 0x54 }, "ScriptBaked_InvokeHandler" },
	{ 0x0054306D, { 0xB8, 0x87, 0xC1, 0x9B, 0x00, 0xE8, 0xD9, 0xE7, 0x44, 0x00, 0x83, 0xEC, 0x10, 0x53, 0x8B, 0x5D }, "Fragment::ReadHeader" },
	{ 0x005473EE, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8B, 0xF1, 0x83, 0xBE, 0x90, 0x00, 0x00, 0x00, 0x00 }, "Fragment::Apply" },
	{ 0x004ADDF6, { 0xB8, 0x5B, 0x00, 0x9C, 0x00, 0xE8, 0x50, 0x3A, 0x4E, 0x00, 0x83, 0xEC, 0x2C, 0x53, 0x56, 0x57 }, "LoadBlock::ApplyLoaded" },
	{ 0x00695632, { 0x55, 0x8D, 0x6C, 0x24, 0x90, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00, 0x53, 0x8B, 0x5D, 0x7C, 0x56 }, "CharacterRoot.DecreaseHealth" },
	{ 0x0045D439, { 0x56, 0x8B, 0xF1, 0x6A, 0x05, 0xFF, 0x76, 0x3C, 0xFF, 0x15, 0x98, 0x52, 0x9E, 0x00, 0xEB, 0x4F }, "window loop" },
	{ 0x00664DD8, { 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x40, 0x10, 0x53, 0x56, 0x8B, 0x70, 0x14, 0xA1, 0x6C, 0x69 }, "characterlib.GetPlayableCharacter (list layout)" },
};

// ---------------------------------------------------------------- globals (read from code)
// Library singletons: Entity* filled by name lookup after the scripts start (0x81434F). NULL before.
constexpr uintptr_t kCharacterLib  = 0x00E17200;  // characterlib
constexpr uintptr_t kGameStateLib  = 0x00E171D4;  // GameStateLib
constexpr uintptr_t kProjectLib    = 0x00E171F4;  // ProjectLib
constexpr uintptr_t kSceneNode     = 0x00E14324;  // SceneNode* (native singleton, set by its constructor 0x4934C1)
constexpr uintptr_t kEntityListTI  = 0x00E1696C;  // type info of list(entity); +0x30 = slots per element (0x664DD8)
// Script class objects (set at 0x822248..0x822266 from class ids 0x8C / 0xBD / 0xB3)
constexpr uintptr_t kClassAiDef         = 0x00E16B9C;  // AiDef (id 140)
constexpr uintptr_t kClassCharacterRoot = 0x00E170C4;  // CharacterRoot (id 189)
constexpr uintptr_t kClassCharacterDef  = 0x00E16900;  // CharacterDef (id 179)

// ---------------------------------------------------------------- object layouts (read from code)
// Any engine Entity: +0x04 ClassType*, +0x10 script member block.
constexpr uint32_t kEntClassType   = 0x04;
constexpr uint32_t kEntMembers     = 0x10;
constexpr uint32_t kEntSessionId   = 0x24;  // build 8 (review A2): per-instance session id (docs/re/wp5_runtime: Entity +0x24); with the members
                                              // pointer it tells a new object at a reused address from the one a value was saved for
constexpr uint32_t kClassTypeScriptClass = 0x34;  // [[entity+4]+0x34] = script class (0x695754)
constexpr uint32_t kScriptClassParent    = 0x58;  // parent link walked by ClassType_IsDerivedFrom 0x596D7B

// Script list object: +0x00 -> storage (storage+4 = element array), +0x04 = slot count (low 24 bits).
constexpr uint32_t kListStorage = 0x00;
constexpr uint32_t kListCount   = 0x04;

// characterlib members
constexpr uint32_t kCL_PlayableList  = 0x14;  // list(entity) g_ePlayableCharacterList: [0] Rorschach, [1] Nite Owl
constexpr uint32_t kCL_ActiveList    = 0x18;  // list(entity) g_eAllActiveCharacterList
constexpr uint32_t kCL_HeroesInvuln  = 0x28;  // truth g_tPlayableCharactersInvulnerable (checked in DecreaseHealth 0x695632)

// CharacterRoot members
constexpr uint32_t kCR_CharacterType = 0x000; // integer _iCharacterType (CHARACTER_TYPES); getter
                                              // CharacterRoot.command_get_character_type 0x8120F6 reads members+0
// CHARACTER_TYPES values (enum registration pushes: 0x80C5DB push 0x19 "..._UNDERBOSS", 0x80C5CE push 0x23
// "..._TWILIGHT_LADY"). The passive-enemies cheat leaves these two alone (bosses; v0.1.1).
constexpr int32_t kCharType_Underboss    = 25;
constexpr int32_t kCharType_TwilightLady = 35;
constexpr uint32_t kCR_Def          = 0x014;  // entity m_eCharacterDef
constexpr uint32_t kCR_Health       = 0x064;  // number m_nHealth
constexpr uint32_t kCR_Invulnerable = 0x06C;  // truth m_tInvulnerable (checked first in DecreaseHealth)
constexpr uint32_t kCR_StateOfMind  = 0x078;  // integer m_iStateOfMind: 0 PASSIVE, 1 AGGRESSIVE (read by Enemy.Evaluate 0x72587D)
constexpr uint32_t kCR_PlayerCtrl   = 0x088;  // entity m_ePlayerCtrl: non-zero = human controlled
// max health: AiDef members +0x2C, CharacterDef members +0x30 (DecreaseHealth 0x69574E..0x695786)
constexpr uint32_t kAiDef_MaxHealth   = 0x2C;
constexpr uint32_t kCharDef_MaxHealth = 0x30;

// PivotNode native field (the entity itself, not the member block): world position, 3 floats (getter 0x513D92)
constexpr uint32_t kPivotWorldPos = 0x88;

// SceneNode: game time step = real dt * [+0x2DC] * [+0x2E0]   (0x496308 / 0x49630E)
// +0x2DC is the game's own slow motion; +0x2E0 is an editor multiplier that nothing in the game writes
// (only its setter 0x48F4B7 and the constructor 0x4934AF; byte scan of the exe).
constexpr uint32_t kScene_GameTimeMul = 0x2DC;
constexpr uint32_t kScene_EditorTimeMul = 0x2E0;

// GameStateLib members +0x04 g_eGameStateCtrl -> GameStateCtrl members +0x24 _iLastSessionCheckpointId
constexpr uint32_t kGSL_GameStateCtrl = 0x04;
constexpr uint32_t kGSC_LastCheckpoint = 0x24;
// ProjectLib members +0xAC g_iGameMode (1 Rorschach, 2 Nite Owl, 3 co-op, 4 main menu), +0xB0 g_iOverrideGameMode.
// ProjectLib.GetGameMode 0x7F09DB returns +0xAC if not 0, else +0xB0 if not 0, else 1; the add-on does the same.
constexpr uint32_t kPL_GameMode = 0xAC;
constexpr uint32_t kPL_OverrideGameMode = 0xB0;
// WorldLib.SetTimeMultiplier 0x8A9D27 ignores any multiplier other than 1.0 when GetGameMode == 3 (co-op),
// so the add-on does not change game speed in co-op either (v0.1.1).
constexpr int32_t kGameModeCoop = 3;

// ---------------------------------------------------------------- Bordello fragment hook (read from code)
// Fragment vtable 0xA35EE4, slot 24 (+0x60) at 0xA35F44 holds Fragment::ReadHeader 0x54306D,
// void __thiscall(Fragment*, Stream*), ret 4. It is the only reference to 0x54306D in the exe.
// After it returns, Fragment+0x90 is a MultipartBuffer* holding the fragment's chunk payloads,
// not yet parsed (parsing happens later in Fragment::Apply 0x5473EE).
constexpr uintptr_t kFragmentReadHeaderSlot = 0x00A35F44;
constexpr uintptr_t kFragmentReadHeader     = 0x0054306D;
constexpr uint32_t  kFrag_Buffer = 0x90;  // MultipartBuffer*
// MultipartBuffer (ctor 0x4098BA, filler 0x409A94): +0x04 first part.
// Part: +0x00 next, +0x04 size, +0x08 size, +0x0C data*.
constexpr uint32_t kMPB_FirstPart = 0x04;
constexpr uint32_t kPart_Next = 0x00;
constexpr uint32_t kPart_Size = 0x08;
constexpr uint32_t kPart_Data = 0x0C;

// SceneNode vtable slot (v0.2: hooked for the post-update engine queue, teleport / quick jump; the build check covers it)
constexpr uintptr_t kSceneUpdateSlot = 0x009FD310;
constexpr uintptr_t kSceneUpdate     = 0x00496294;

// ================================================================ v0.1.2
// ---------------------------------------------------------------- rage / charge meter (read from code,
// PlayerHUD.HandleProgressBar 0x7F2C74; CharacterRoot.command_add_rage 0x691139 clamps 0..max)
constexpr int32_t  kCharType_Rorschach = 0;
constexpr int32_t  kCharType_NiteOwl   = 1;
constexpr uint32_t kCR_ChargesPower = 0x128;  // float m_nEletrifiedChargesPower (electric armour charge)
constexpr uint32_t kCR_ElecPower    = 0x12C;  // float m_nElectrifyPower     (Nite Owl "Charge meter")
constexpr uint32_t kCR_MaxElecPower = 0x130;  // float m_nMaxElectrifyPower
constexpr uint32_t kCR_Rage         = 0x134;  // float m_nRage               (Rorschach "Rage meter")
constexpr uint32_t kCR_MaxRage      = 0x140;  // float m_nMaxRage (1.4 + 0.1 per upgrade; 0 until unlocked)

// ---------------------------------------------------------------- passive enemies, code hooks (read from code)
constexpr uintptr_t kGSelf = 0x00E12D9C;            // g_self: set by ScriptBaked_InvokeHandler 0x479874 before a handler
constexpr uint32_t  kCR_GroupId = 0x114;            // CharacterRoot members: CharacterGroup id (SetAggressive 0x677F67)
constexpr uintptr_t kGroupLib = 0x00E17204;         // [[lib+0x10]+0] = GroupManager entity (0x677F85..0x677F8D)
constexpr uintptr_t kGroupListTI = 0x00E16C84;      // type info of list(list(entity)); +0x30 slots (read at 0x75DD9D in
                                                    // GroupManager.command_get_group 0x75DD84)
constexpr uint32_t  kTAC_List = 0x50;               // TriggerActionCharacter members: list(entity) of targets (0x852A41)
// A: CharacterRoot.SetAggressive 0x677F3F, void __cdecl(Task*, args) via InvokeHandler; 6 stolen bytes
constexpr uintptr_t kSetAggressive = 0x00677F3F;
constexpr uint32_t  kSetAggressiveStolen = 6;       // 55 8B EC 83 EC 14
// B: TriggerActionCharacter.SetAIState 0x852A28, same convention; 5 stolen bytes
constexpr uintptr_t kSetAIState = 0x00852A28;
constexpr uint32_t  kSetAIStateStolen = 5;          // 55 8B EC 51 51
// C: Enemy.Evaluate read of m_iStateOfMind: 0x726216 'mov eax,[eax+0x10]; mov eax,[eax+0x78]' (6 bytes),
//    replaced by 'call thunk; nop'. 0x726216..0x72621B is no branch target (measured, rel8/rel32 scan).
constexpr uintptr_t kEvalSigVa = 0x00726214;
constexpr uintptr_t kEvalRead  = 0x00726216;

// ================================================================ v0.1.3
// ---------------------------------------------------------------- rage / charge, code hooks (read from code)
// Both handlers are only referenced by CharacterRoot.register (push 0x691139 at 0x6CB059, push 0x69127C at
// 0x6CB075, same registration call 0x47ECCC as SetAggressive), so they are only reached through
// ScriptBaked_InvokeHandler 0x479874: g_self [0xE12D9C] = the character, then handler(ctx, args), cdecl, plain
// 'ret'. args -> float amount ([edx] at 0x691154, [eax] at 0x691293). Neither reads an incoming register.
// add_rage: m_nRage = clamp(m_nRage + amount, 0, m_nMaxRage) (stores 0x69115F, 0x6911B3); ends uber rage only
// when the result is exactly 0 and +0x13C > 1 (0x6911DD..0x691271). add_electrify_power: same clamp on +0x12C
// against +0x130 (stores 0x69129B, 0x6912E7), no other side effect.
constexpr uintptr_t kAddRage = 0x00691139;
constexpr uintptr_t kAddElec = 0x0069127C;
constexpr uint32_t  kAddRageStolen = 6;             // 55 8B EC 83 EC 18 (push ebp; mov ebp,esp; sub esp,0x18)
constexpr uint32_t  kAddElecStolen = 6;             // 55 8B EC 83 EC 10 (push ebp; mov ebp,esp; sub esp,0x10)
// Nite Owl's grenade / armour costs, written directly in the animation event handler 0x6A525E (not through
// add_electrify_power). Each cost is a pair of stores 'fstp dword [reg+0x12C]': first cur - cost, then the
// same value clamped at 0. reg = members of the event's character ([[ebx+0x3C]+0x10], loaded at 0x6A6349 into
// ecx and at 0x6A7173 into edi; neither register changes before the second store). Each store (6 bytes,
// D9 99/9F 2C 01 00 00) is replaced by 'call thunk; nop'. The x87 stack holds only the value (fld right before);
// EFLAGS are dead after each site (the next flag reader is preceded by fcomp/test/xor). No rel8/rel32 branch
// and no absolute pointer lands inside any of the six patched ranges (measured: brute-force scan of every
// .text offset and every image dword, s12/research/brscan.txt; 0 hits).
constexpr uintptr_t kCostGrenade1 = 0x006A6352;     // fstp [ecx+0x12C]  (cur - [g_eCharacterSpecialData+0x48])
constexpr uintptr_t kCostGrenade2 = 0x006A637B;     // fstp [ecx+0x12C]  (clamped)
constexpr uintptr_t kCostArmour1  = 0x006A717C;     // fstp [edi+0x12C]  (cur - [g_eCharacterSpecialData+0x4C])
constexpr uintptr_t kCostArmour2  = 0x006A71AA;     // fstp [edi+0x12C]  (clamped)

// ---------------------------------------------------------------- Dominatrix_3 block loader (read from code)
constexpr uintptr_t kFileBufferCtor = 0x00440E45;   // FileBuffer* __thiscall(this, const char*, uint32 flags, int); ret 0xC
constexpr uintptr_t kFileBufferCtorCont = 0x00440E4A;
constexpr uint32_t  kFileBufferCtorEax = 0x009BD401;  // stolen 'mov eax, 0x9BD401'
constexpr uintptr_t kArchiveLookup = 0x0043F9A1;    // bool __cdecl(const char*, uint32 out[2], int* slot)
constexpr uintptr_t kFileCs = 0x00D92958;           // CRITICAL_SECTION the ctor holds around the lookup
constexpr uintptr_t kArchiveCount = 0x00D91D38;     // int: mounted archives
constexpr uintptr_t kDirMapArray = 0x00C7E030;      // entry* ; entry: +0 len, +4 char* prefix, stride 0x20 (0x4405EB)
constexpr uintptr_t kDirMapCount = 0x00C7E034;      // & 0xFFFFFF

// ---------------------------------------------------------------- skin check (v0.1.3, READ ONLY; read from code)
// Path from a character to the object that holds its per-mesh texture-sheet table:
//   CharacterRoot entity (characterlib active list) -> members +0x24 m_echaractervisual (script layout of
//   CharacterRoot, registration 0x6C99EC, slot 9) = the CharacterVisual entity, whose native class is
//   "Character" (EntityType global 0xE14A74, created with parent "BaseModel" 0xE1455C). CharacterVisual
//   members +0x00 m_echaracterroot points back to the root (used as a layout check).
//   CharacterVisual.command_set_override_model 0x69C8E3 runs with g_self = that entity, reads its modelNames
//   at +0x19C and calls Character.CopyModelResSettingsFromCharacter (0x4B28D1) on it.
constexpr int32_t  kCharType_Dominatrice = 0x21;  // CHARACTER_TYPE___DOMINATRICE (enum registration: push 0x21)
constexpr uint32_t kCR_Visual = 0x24;             // CharacterRoot members: entity m_echaractervisual
constexpr uint32_t kCV_Root = 0x00;               // CharacterVisual members: entity m_echaracterroot
constexpr uint32_t kCV_HeadCtrl = 0x0C;           // CharacterVisual members: entity m_eheadctrl (stored at 0x69C92F)
constexpr uint32_t kHC_HeadCharacter = 0x64;      // CharacterHeadCtrl members: _eheadcharacter (getter 0x5FAA28)
constexpr uint32_t kHC_ModelIndex = 0xE8;         // CharacterHeadCtrl members: _imodelindex (command_set_character_model_id 0x662728)
constexpr uint32_t kAiDef_CharDef = 0x18;         // AiDef / EnemyDef members: entity m_echaracterdef
constexpr uint32_t kCD_OverrideCollection = 0x10; // CharacterDef members: m_eoverridemodelcollection (0x666D03 tests it)
constexpr uint32_t kCMC_Members = 0x00;           // CharacterModelCollection members: list(entity) _echaractermodellist (0x66CA15)
constexpr uint32_t kCMC_UseCounts = 0x04;         //   list(integer) _imodelinstancecount (least-used choice, 0x66CA15)
// 0.2.0-preview18: CharacterModelCollection.command_get_model(return, iprioritymodel) 0x66CA15 [read from code]: a non-zero request
// takes the last member whose priority matches; otherwise the member with the lowest use count, the first of them in list order
// (strict <), then count + 1 through the list's set op. args[0] receives the member, args[1] is the request. The first 8 bytes
// 'push ebp; mov ebp,esp; mov eax,[0xE12D9C]' are stolen (the absolute load moves as it is).
constexpr uintptr_t kGetModel = 0x0066CA15;
constexpr uint32_t kGetModelStolen = 8;
static const Signature kSigGetModel = { 0x0066CA15, { 0x55, 0x8B, 0xEC, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x0D, 0xA0, 0x2D, 0xE1, 0x00, 0x83, 0xEC }, "CharacterModelCollection.command_get_model" };
static const uint8_t kOrigGetModel[8] = { 0x55, 0x8B, 0xEC, 0xA1, 0x9C, 0x2D, 0xE1, 0x00 };
// 0.2.0-preview19: the outfit copy at a spawn [read from code, toolkit docs/re/outfit_mix.md]: CharacterVisual.command_set_override_model
// 0x69C8E3 calls 0x4B5FF7 (thiscall: ecx = the visual (a Character native), [esp+4] = &member; ret 4) at 0x69CF11, which runs
// CopyModelResSettingsFromCharacter 0x4B28D1: the visual takes the member's modelNames (head / eye names already blanked on the member)
// and texture-sheet description. The read-only outfit log retargets that call's rel32 (nothing stolen). The visual's members +0x0C
// = its HeadCtrl, whose members +0xE8 = the head model index (command_set_character_model_id 0x662728).
constexpr uintptr_t kOutfitCall = 0x0069CF11, kOutfitCopy = 0x004B5FF7;
static const Signature kSigOutfitCall = { 0x0069CF07, { 0x59, 0x74, 0x0C, 0x8B, 0x4D, 0xFC, 0x8D, 0x45, 0x0C, 0x50, 0xE8, 0xE1, 0x90, 0xE1, 0xFF, 0x5F }, "CharacterVisual.command_set_override_model (outfit copy call)" };
static const uint8_t kOrigOutfitCall[5] = { 0xE8, 0xE1, 0x90, 0xE1, 0xFF };
constexpr uint32_t kCV_HeadCtrlMember = 0x0C, kHC_HeadIndex = 0xE8;
constexpr uint32_t kCHM_HeadType = 0x00;          // CharacterHeadModel members: integer m_iheadmodeltype
constexpr uintptr_t kClassCharacterHeadModel = 0x00E168B4; // script class id 194 (0x822B05 push 0xC2 .. 0x822B19 store)
constexpr uintptr_t kStringListTI = 0x00E1693C;   // type info of list(string); +0x30 slots (0x69C8E3 on modelNames)
constexpr uintptr_t kIntListTI = 0x00E16CC0;      // type info of list(integer); +0x30 slots (0x66CA15 on the use counts)
// Native classes: [object+4] = EntityType, parent link +0x30 (casts 0x4AF5C6 Character, 0x48DA8F TextureSheet)
constexpr uintptr_t kNativeCharacter = 0x00E14A74;
constexpr uintptr_t kNativeTextureSheet = 0x00E15488;
constexpr uint32_t  kEntityTypeParent = 0x30;
constexpr uint32_t  kEntName = 0x20;              // Entity name, char* (Entity::SetName 0x4F97C1 writes this[8])
// BaseModel / Character native fields
constexpr uint32_t kBM_RenderObjs = 0xC8;         // render-object container (built by Character vfunc_37 0x4CA09F)
constexpr uint32_t kBM_Slots = 0x190;             // ModelRes* per modelNames slot, 8 bytes per slot
constexpr uint32_t kBM_SlotCount = 0x194;         // & 0xFFFFFF
constexpr uint32_t kBM_ModelNames = 0x19C;        // list(string) modelNames (storage +0, raw count +4)
constexpr uint32_t kBM_SheetCount = 0x1A8;        // static map: count (& 0x7FFFFF, 0x503458)
constexpr uint32_t kBM_SheetKeys = 0x1B0;         //   sorted keys slot<<24|pivot<<16|lod<<8|mesh (0x497F0E, binary search 0x43D6BF)
constexpr uint32_t kBM_SheetVals = 0x1B4;         //   TextureSheet* per key
constexpr uint32_t kBM_Flag1CC = 0x1CC;           // 0x4A913E: +0x1CC set and +0x1DC clear -> 0x4A508D + re-serialise
constexpr uint32_t kBM_Flag1DC = 0x1DC;           //           +0x1DC set -> apply the stored description (0x4A6ED7)
// ModelRes (0x53BC74, 0x49BBCD): +0x90 texture handles (8 bytes; [0] -> object, its +0x40 = texture path char*),
// +0xA8 data: [data + 0x34 + pivot*0x74] -> LOD array (0xC per LOD: +0 mesh records, +4 count & 0xFFFFFF),
// mesh record 0x2C: +0x18 -> index list ([0] = handle index); +0xAC part count & 0xFFFFFF; +0xB4 max LOD index.
constexpr uint32_t kMR_TexHandles = 0x90, kMR_Data = 0xA8, kMR_Parts = 0xAC, kMR_MaxLod = 0xB4;
constexpr uint32_t kMRD_Pivots = 0x34, kMRD_PivotStride = 0x74, kLodStride = 0x0C, kMeshStride = 0x2C, kMesh_IndexList = 0x18;
constexpr uint32_t kRes_Path = 0x40;              // texture / handle object: path char* (TextureSheet::GetTexturePath 0x52308D)
// TextureSheet: +0x20 name, +0x48/+0x4C uniqueID (search 0x524CAF), +0x64 own texture (TextureSheet::GetTexturePath
// 0x52308D reads [sheet+0x64]+0x40), +0x190 diffuse override (layer select 0x4991F0).
// Texture (v0.1.4 fix, read from code): vtable 0xA34DEC (set by the constructor; the only vtable whose slot 16
// (+0x40) is 0x537CB3 'lea eax,[ecx+0xB0]' = the sheet container). Sheet count [tex+0xC4] & 0xFFFFFF
// (Texture::GetNumSheets 0x52B830), sheet array [[tex+0xC0]+4] of TextureSheet* (Texture::GetSheetMSG 0x533346).
// v0.1.3 read +0x10 / +0x14 of the Texture itself, which are the container's offsets (0x524CAF runs on tex+0xB0):
// every sheet came out as "texture's sheet list unreadable".
constexpr uint32_t kSheet_Name = 0x20, kSheet_IdLo = 0x48, kSheet_IdHi = 0x4C, kSheet_Texture = 0x64, kSheet_DiffuseOverride = 0x190;
constexpr uint32_t kTex_SheetStorage = 0xC0, kTex_SheetCount = 0xC4;
constexpr uintptr_t kTextureVtbl = 0x00A34DEC;
// TextureSheet render fields (read from code): renderType int +0x60 (setter 0x52579D -> 0x5256C0 stores it, then
// 0x525650 only builds/frees the helper at +0xE0 for render types 3 / 10; read per frame by the list builder
// 0x5739D0: list = renderType * 0xC + 0x7C, and it already moves a fading type-0 item into list 1 itself);
// alphaThreshold byte +0xA0 (TextureSheet::SetAlphaThreshold 0x523FC1; ALPHAREF per draw 0x5696A7);
// twoSided byte +0xA4 (registered setter 0x556FD9 / getter 0x555E7D, COMDAT-folded; cull mode per draw in RESimple
// vfunc_06 0x57CAB6, through the render instance's sheet +0x10).
constexpr uint32_t kSheet_RenderType = 0x60, kSheet_AlphaThreshold = 0xA0, kSheet_TwoSided = 0xA4, kSheet_RtHelper = 0xE0;
// The generic female eyelash sheet (measured, game data): art/characters/common/textures/head/female/EyeBlow.bmp,
// one sheet 'default', uniqueID 5281514688863797546, renderType 0, alphaThreshold 95, twoSided false (128x128 DXT5).
// Twilight Lady's EyeBlow.bmp (the same painting at 512x512): renderType 1, alphaThreshold 13, twoSided true.
constexpr uint64_t kLashSheetId = 5281514688863797546ULL;   // 0x494BB5A079BC012A
constexpr int32_t kLashOrigRenderType = 0, kLashSoftRenderType = 1;
constexpr uint8_t kLashOrigAlphaRef = 95, kLashSoftAlphaRef = 13, kLashOrigTwoSided = 0, kLashSoftTwoSided = 1;
// Render objects (0x588CD4): +0x0C instance array, +0x10 count & 0xFFFFFF; RenderInstance +0x10 = the sheet it is
// drawn with (set by 0x58F16F; PivotNode.GetTextureSheetFromRenderInstance 0x48F3E7 reads it).
// RenderInstance +0x0C = the mesh it draws. BaseModel.SetTextureSheetPivotLodMesh 0x4A2F81 finds the instance of a
// key this way: ModelRes = [+0x190 + slot*8]; id = mesh record +0x14 (0x49BC1F), or, when that is 0, mesh record
// +0x10 & ~3 (0x49F32D); the first instance with +0x0C == id gets the sheet (0x58F16F) [code, disassembly].
constexpr uint32_t kRO_Items = 0x0C, kRO_Count = 0x10, kRI_Mesh = 0x0C, kRI_Sheet = 0x10;
constexpr uint32_t kMesh_RenderId = 0x14, kMesh_RenderIdAlt = 0x10;
// FemaleSkinBody_White.bmp sheets (measured, texture header)
constexpr uint64_t kSheetIdWhiteDefault = 5278516056072880934ULL;
constexpr uint64_t kSheetIdDominatrix1 = 5288192651943720214ULL;
constexpr uint64_t kSheetIdBlack = 5298536323518903972ULL;   // diffuse override FemaleSkinBody_Black.bmp
// Head model types (measured, Dominatrices / BordelloFace data): 23 = Female_Black1 (GogoHeadAfro, the dark
// afro face of D5 / D7 / D10), 24 = Female_White2 (GogoHeadTan, D4 / D8)
constexpr int32_t kHeadTypeDark = 23;
constexpr int32_t kHeadTypeTan = 24;
// BaseModel textureSheetsDescription (read from code): a string object at +0x1DC: +0x1DC length, +0x1E0 char*.
// 0x4A913E applies it when +0x1DC != 0 (0x4A6ED7 tokenises [+0x1E0] at ','; version token 1 -> 0x4A544A,
// 2 -> 0x4A56C2); BaseModel::GetTextureSheetsDescription returns [+0x1E0]. Measured in the user's log: D5 0x14C
// (the 324 characters left in the chunk + 8 heap bytes) where the data holds 909.
constexpr uint32_t kBM_DescLen = 0x1DC, kBM_DescPtr = 0x1E0;
// Shipped description lengths (measured, Dominatrices.fragment of game.naz and of the add-on's D3 builds):
// Dominatrix_5 / _7 / _10: 909 characters; every other member: 561 (D3: 561, or 735 with --dominatrix1-skin).
constexpr uint32_t kDescLenAfro = 909, kDescLenPlain = 561;

// ---------------------------------------------------------------- feature signatures (measured from the exe)
// Checked at start-up and again right before each install. A mismatch disables only that feature
// (the panel and the log say which); the core build check above is unchanged.
static const Signature kSigVbReadStream = { 0x00454216, { 0x53, 0x56, 0x57, 0x8B, 0xF1, 0xFF, 0x76, 0x0C, 0x8B, 0x7E, 0x08, 0xBB, 0xFF, 0xFF, 0x00, 0x00 }, "VertexBuffer_Dx9::ReadStream" };
static const Signature kSigSetAggressive = { 0x00677F3F, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14, 0x8B, 0x0D, 0x6C, 0x69, 0xE1, 0x00, 0x53, 0x56, 0x57, 0x33 }, "CharacterRoot.SetAggressive" };
static const Signature kSigSetAIState = { 0x00852A28, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x56, 0x8B, 0x70, 0x10, 0x83, 0x7E }, "TriggerActionCharacter.SetAIState" };
static const Signature kSigEvalRead = { 0x00726214, { 0x8B, 0x07, 0x8B, 0x40, 0x10, 0x8B, 0x40, 0x78, 0x85, 0xC0, 0x0F, 0x84, 0x7E, 0x02, 0x00, 0x00 }, "Enemy.Evaluate m_iStateOfMind read" };
static const Signature kSigFileBufferCtor = { 0x00440E45, { 0xB8, 0x01, 0xD4, 0x9B, 0x00, 0xE8, 0x01, 0x0A, 0x55, 0x00, 0x83, 0xEC, 0x18, 0x53, 0x56, 0x8B }, "FileBuffer::FileBuffer" };
// v0.1.3 rage / charge hooks. The four cost signatures end with the patched store (10 bytes of context first).
static const Signature kSigAddRage = { 0x00691139, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18, 0x8B, 0x0D, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x55, 0x0C, 0x53 }, "CharacterRoot.command_add_rage" };
static const Signature kSigAddElec = { 0x0069127C, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x48, 0x10, 0x8B, 0x45 }, "CharacterRoot.command_add_electrify_power" };
static const Signature kSigCostGrenade1 = { 0x006A6348, { 0x3C, 0x8B, 0x48, 0x10, 0xD9, 0x5D, 0x7C, 0xD9, 0x45, 0x7C, 0xD9, 0x99, 0x2C, 0x01, 0x00, 0x00 }, "Nite Owl grenade cost store 1" };
static const Signature kSigCostGrenade2 = { 0x006A6371, { 0x03, 0xD9, 0x45, 0x3C, 0xD9, 0x5D, 0x34, 0xD9, 0x45, 0x34, 0xD9, 0x99, 0x2C, 0x01, 0x00, 0x00 }, "Nite Owl grenade cost store 2" };
static const Signature kSigCostArmour1 = { 0x006A7172, { 0x3C, 0x8B, 0x78, 0x10, 0xD9, 0x5D, 0x78, 0xD9, 0x45, 0x78, 0xD9, 0x9F, 0x2C, 0x01, 0x00, 0x00 }, "Nite Owl armour cost store 1" };
static const Signature kSigCostArmour2 = { 0x006A71A0, { 0x02, 0xD9, 0x5D, 0x34, 0x8B, 0x40, 0x24, 0xD9, 0x45, 0x34, 0xD9, 0x9F, 0x2C, 0x01, 0x00, 0x00 }, "Nite Owl armour cost store 2" };
static const Signature kSigArchiveLookup ={ 0x0043F9A1, { 0xB8, 0x87, 0xC1, 0x9B, 0x00, 0xE8, 0xA5, 0x1E, 0x55, 0x00, 0x83, 0xEC, 0x10, 0x8B, 0x45, 0x08 }, "ArchiveLookup" };


// ================================================================ v0.2 preview
// Specs: s13/specA_speed_stats.md (A), s13/specB_combat.md (B), s13/specC_nav_settings.md (C). Evidence words as above;
// none of the v0.2 items has run in the game yet.
// ---------------------------------------------------------------- game speed (A; read from code, SceneNode::Update 0x496294)
// game dt = min(real dt, 0.1) x [+0x2DC] x [+0x2E0]; no clamp in the engine, so the add-on clamps before writing.
constexpr uintptr_t kPhysicsSystem  = 0x00E1528C; // PhysicsSystem*: +0x18 rate Hz (int), +0x20 max steps (int),
constexpr uint32_t  kPS_RateHz = 0x18, kPS_MaxSteps = 0x20, kPS_FrameStamp = 0xBC, kPS_Steps = 0xE4; // +0xE4 n this frame
constexpr uintptr_t kFrameCounter   = 0x00E14320; // ++ after Present (frame function 0x8BDEB8)
constexpr uintptr_t kRealDt = 0x00E14300, kGameDt = 0x00E14308; // last frame, seconds
constexpr float     kSpeedMin = 0.05f, kSpeedMax = 3.0f, kSpeedUiMin = 0.10f;
static const Signature kSigPhysAccumulate = { 0x004F4D20, { 0x55, 0x8B, 0xEC, 0x51, 0xA1, 0x20, 0x43, 0xE1, 0x00, 0x56, 0x8B, 0xF1, 0x8D, 0x8E, 0xBC, 0x00 }, "PhysicsSystem accumulate" };

// ---------------------------------------------------------------- session stats (A part 2; read from code, measured)
// The only exit of CharacterRoot.DecreaseHealth: 0x696203 'pop edi; pop esi; pop ebx; add ebp,0x70' then 'leave; ret'.
// Every path (14 jumps) lands on its first byte; no branch or pointer lands in 0x696204..0x696208 (measured scan).
// At the exit: [ebp+0x50] victim entity, [ebp-0x1C] health at entry, [ebp-0x20] final damage, esi members, ebx args.
constexpr uintptr_t kDhExit = 0x00696203;
constexpr uintptr_t kDhExitResume = 0x00696209;   // leave; ret
static const Signature kSigDhExit = { 0x006961FA, { 0x33, 0xC0, 0x40, 0xEB, 0x02, 0x33, 0xC0, 0x89, 0x03, 0x5F, 0x5E, 0x5B, 0x83, 0xC5, 0x70, 0xC9 }, "DecreaseHealth exit" };

// ---------------------------------------------------------------- combat (B; read from code)
constexpr uintptr_t kDecreaseHealth = 0x00695632;     // CharacterRoot.DecreaseHealth, cdecl(Task*, args) via InvokeHandler
constexpr uint32_t  kDecreaseHealthStolen = 5;        // 55 8D 6C 24 90 (push ebp; lea ebp,[esp-0x70])
// args: +0 ret truth, +4 nMyDamage float (read once, 0x695658), +8 eInflictor, +0xC iUniqueAttackId, +0x10 tUseHud
constexpr uint32_t  kDH_Damage = 0x04, kDH_Inflictor = 0x08, kDH_AttackId = 0x0C, kDH_ArgsSize = 0x14;
constexpr float     kKillDamage = 100000.0f;          // f32 at 0x9EBA80 (measured), the game's own kill damage
constexpr uint32_t  kCR_AiBrain = 0x00C;              // CharacterRoot members: entity m_eAIBrain
constexpr uint32_t  kBrain_Faction = 0x8C;            // AIBrainNode native field agentFaction (1 = ENEMY), IsAIPartner 0x678277
constexpr uint32_t  kDef_Type = 0x00;                 // def members+0 m_iCharacterType (0x19 = Underboss)
constexpr uint32_t  kDef_Playable = 0x4C;             // def members+0x4C m_iPlayableCharacter (-1 = not playable; IsAIPartner 0x678262)
constexpr uint32_t  kCR_IncomingFactor = 0x1C8;       // float m_nIncomingDamageFactor - never written by the add-on
constexpr uint32_t  kCR_MinHealth = 0x068;            // number m_nminhealth
static const Signature kSigDecreaseHealth = { 0x00695632, { 0x55, 0x8D, 0x6C, 0x24, 0x90, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00, 0x53, 0x8B, 0x5D, 0x7C, 0x56 }, "CharacterRoot.DecreaseHealth" };

// ---------------------------------------------------------------- unlock all abilities (B section 3; read from code)
constexpr uint32_t  kCL_AllAbilities = 0x2C;          // characterlib truth g_tAllAbilitiesUnlocked (not saved: lives in characterlib)
constexpr uint32_t  kCL_SpecialData = 0x24;           // characterlib entity g_eCharacterSpecialData
constexpr uint32_t  kSD_RageBonus = 0x74, kSD_PowerBonus = 0x50; // CharacterSpecialDef members (default 0.1)
constexpr uintptr_t kMeterBase = 0x00A5ED34;          // f32 1.4 (measured), base of both meter maxima (0x694120)

// ---------------------------------------------------------------- checkpoint / level select (C; read from code)
constexpr uintptr_t kSceneCtrlLib = 0x00E171C4;       // members +0x04 MasterSceneCtrl, +0x08 LevelSceneCtrl, +0x14 g_tLockMenuInput
constexpr uint32_t kSCL_Master = 0x04, kSCL_Level = 0x08, kSCL_LockMenuInput = 0x14;
constexpr uint32_t kMSC_PendingScene = 0x00, kMSC_RestoreCp = 0x04, kMSC_FadeOnPending = 0x08,
                   kMSC_MainMenuScene = 0x18, kMSC_LevelScenes = 0x1C, kMSC_PauseRequesters = 0x3C, kMSC_Activating = 0x40;
constexpr uint32_t kLSC_InsideMenu = 0x00, kLSC_InGameOver = 0x04;
constexpr uint32_t kSS_SceneId = 0x08;                // SceneScope members
constexpr uint32_t kGSC_CpEntities = 0x18, kGSC_CpIds = 0x1C, kGSC_StreamBlock = 0x20;
// saved progress (spec C 1.6; read from code: lifted GameStateCtrl / LevelProgressState member tables, 0x74F382, 0x74F533)
constexpr uint32_t kGSC_LevelProgress = 0x08;         // GameStateCtrl entity _eLevelProgressState
constexpr uint32_t kLPS_LastCheckpoint = 0x08;        // LevelProgressState list(integer) m_iLastCheckpoint[save game type]
static const Signature kSigLoadScene = { 0x0078DD3F, { 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x4C, 0x24, 0x08, 0x8B, 0x11, 0x8B, 0x40, 0x10, 0x89, 0x10 }, "MasterSceneCtrl.command_load_scene" };
static const uint8_t kLoadSceneTail[14] = { 0x8B, 0x49, 0x04, 0x89, 0x48, 0x04, 0xC7, 0x40, 0x08, 0x01, 0x00, 0x00, 0x00, 0xC3 }; // at 0x78DD4F
static const Signature kSigRestoreCp = { 0x0074F5F1, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x0D, 0xA0, 0x2D, 0xE1 }, "GameStateCtrl.restore_checkpoint" };
constexpr uint32_t kHashRestoreCp = 0x8EA8828E;       // restore_checkpoint (the developers' cheat 0x74F680 sends it)

// ---------------------------------------------------------------- teleport (C section 2; read from code)
constexpr uintptr_t kSendByHash = 0x004F99A4;         // uint8_t __thiscall(Entity*, uint32_t hash, void *args), ret 8 (core signature)
constexpr uintptr_t kPivotGetWorldOrient = 0x00481E33; // Quat* __thiscall(PivotNode*, Quat* out), ret 4, pure math
static const Signature kSigGetWorldOrient = { 0x00481E33, { 0xFF, 0x74, 0x24, 0x04, 0x83, 0xC1, 0x58, 0xE8, 0xC6, 0x0B, 0xFA, 0xFF, 0x8B, 0x44, 0x24, 0x04 }, "PivotNode::GetWorldOrient" };
static const Signature kSigCrTeleport = { 0x0068F6B8, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x64, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x53, 0x8B, 0x58, 0x10, 0x56 }, "CharacterRoot.command_teleport" };
static const Signature kSigPcTeleport = { 0x007F45E6, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8B, 0x75, 0x0C, 0x57, 0x83, 0xC6, 0x0C, 0x8D, 0x7D }, "PlayerCtrl.command_teleport" };
constexpr uint32_t kHashTeleport = 0xD5D552E9;        // command_teleport(vector,quaternion)
constexpr uint32_t kHashIsGrappling = 0xF2A3B77E;     // command_is_in_state_grappling_hook
constexpr uint32_t kHashIsInStateDead = 0x83FE2A87;   // CharacterRoot.command_is_in_state_dead: args[0] = 1 in StateDead (0x7F09AC), 0 elsewhere (0x87B96E)
// unlock all, untick (spec B 3.3 / 3.4; read from code): CharacterRoot.command_ability_unlocked 0x694120 recomputes the hero's
// max rage / charge from GameStateCtrl.command_is_ability_unlocked (LevelProgressState when the flag is off); the game sends it
// to each hero at creation (SendByHash(hero, 0x2055AC2C, NULL), initialize_external 0x6B35C8). Bytes measured in the exe.
constexpr uint32_t kHashAbilityUnlocked = 0x2055AC2C;
static const Signature kSigAbilityUnlocked = { 0x00694120, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x38, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x40, 0x10, 0x53, 0x8B }, "CharacterRoot.command_ability_unlocked" };
constexpr uint32_t kCR_Physics = 0x028, kCR_IsPlaceholder = 0x198;   // CharacterRoot members
constexpr uint32_t kCP_State = 0x04;                  // CharacterPhysics members: 0 ON_GROUND 1 FREE_FALL 2 RAGDOLL 3 ABS_ANIMATION 4 CHARGE
constexpr uint32_t kPC_InputId = 0x24, kPC_LockRequesters = 0x9C;    // PlayerCtrl members
// the developers' TeleportPartnerCloseToMe 0x7F949F: partner at my position + (1.0, 0.2, 0.0) (doubles, measured)
constexpr float kPartnerOffset[3] = { 1.0f, 0.2f, 0.0f };

// ================================================================ v0.2 preview2: profile backup / restore, save editor
// Spec s14/spec_saves.md (sections 1.5, 4.2, 6.1). Read from code unless marked; none of it has run in the game yet.
// GameStateCtrl members (lift header): +0x00 _eplatformctrl, +0x08 _elevelprogressstate (kGSC_LevelProgress above),
// +0x0C _esettingsstate. PlatformCtrl members: +0x00 m_ilastsavetype (-1 until the first load / save request,
// set only by initialize_local 0x7E46A5), +0x04 m_tisoutofmemory, +0x08 m_tisloadedlevelprogressownedbysignedinuser,
// +0x28 _icurrentoperation (0 idle, 1 saving, 2 loading, 3 deleting; set before the request, cleared in
// SavingFinished 0x7D7400 / LoadingFinished 0x7D85E7).
constexpr uint32_t kGSC_PlatformCtrl = 0x00, kGSC_Settings = 0x0C;
constexpr uint32_t kPC_LastSaveType = 0x00, kPC_OutOfMemory = 0x04, kPC_Owned = 0x08, kPC_CurrentOp = 0x28;
constexpr uint32_t kEnt_FragmentId = 0x28;            // Entity+0x28 (DeserializeHierarchy 0x4D63AC keys records by it)
constexpr uint32_t kLpsId = 0x9B677B3B;               // LevelProgressState fragment id (measured: PROGRESS.kpw)
constexpr uint32_t kSettingsId = 0x163975AE;          // SettingsState fragment id (measured: SETTINGS.kpw)
// LevelProgressState members (section 1.5 table)
constexpr uint32_t kLPS_Debug = 0x00, kLPS_Complete = 0x04, /* kLPS_LastCheckpoint 0x08 above */ kLPS_Counters = 0x0C,
                   kLPS_Tutorials = 0x1C, kLPS_Abil = 0x20, kLPS_Abil2 = 0x24;
// SettingsState scalar members +0x04..+0x3C (15 words), lists +0x48 / +0x50 / +0x54 (restore verification)
constexpr uint32_t kSS_FirstScalar = 0x04, kSS_ScalarCount = 15, kSS_ButtonMap = 0x48, kSS_CamH = 0x50, kSS_CamV = 0x54;
// list type infos used by LevelProgressState.command_reset_levelprogress 0x773964 (each -> a ListType, vtable 0xA24C94)
constexpr uintptr_t kTI_ListListInt = 0x00E16954, kTI_ListInt = 0x00E16CC0 /* = kIntListTI */, kTI_ListListTruth = 0x00E16D44,
                    kTI_ListTruth = 0x00E16F30;
constexpr uintptr_t kListTypeVtbl = 0x00A24C94;       // RTTI ListType
constexpr uint32_t  kListOpSlot = 0x60;               // vtable slot 24 -> 0x504E0D (measured, exe bytes)
constexpr uintptr_t kListOp = 0x00504E0D;             // void __thiscall(ListType*, int op, void *args), ret 8
constexpr int kListOpClear = 3, kListOpPushBack = 9, kListOpResize = 0xD; // args {list} / {value, list} / {count, list}
// ProjectLib members: +0x7C g_eabilitylistlist (ability id cross-check, 0x7F3741), +0xB4 g_inumsavegametypes (4)
constexpr uint32_t kPL_AbilityListList = 0x7C, kPL_NumSaveGameTypes = 0xB4;
// command hashes (name_hash of the signature string; measured in findings/names_commands.json)
constexpr uint32_t kHashCommandSave = 0xA46B58AC;     // GameStateCtrl.command_save(integer)
constexpr uint32_t kHashCommandLoad = 0x4A1C335C;     // GameStateCtrl.command_load(integer)
constexpr uint32_t kHashReapplySettings = 0x8CB6347C; // GameStateCtrl.command_reapply_settings
// engine base directory string (Str {len, char*}) that 0x4272F1 puts in front of a path without ':' (read from code)
constexpr uintptr_t kBaseDirStr = 0x00C796C8;
// Feature signatures (16 bytes each, measured in the exe). The two marked (x2) are identical CALL_STATE stubs: their
// next 16 bytes (the call rel32 differs) are checked too.
static const Signature kSigProfile[] = {
	{ 0x0074CB11, { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C, 0x8B, 0x00, 0x89, 0x45, 0x0C, 0x8D, 0x45, 0x0C, 0x50, 0xA1 }, "GameStateCtrl.command_save" },
	{ 0x0074CB38, { 0x53, 0x8B, 0x1D, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x43, 0x04, 0x56, 0x8B, 0x74, 0x24, 0x0C, 0x57 }, "GameStateCtrl.command_load (x2)" },
	{ 0x0074CB48, { 0x8B, 0x78, 0x34, 0x6A, 0x01, 0x8B, 0xCE, 0x83, 0xC7, 0x1C, 0xE8, 0xA3, 0xD8, 0xD2, 0xFF, 0x8B }, "GameStateCtrl.command_load (x2, bytes 16..31)" },
	{ 0x007E3EFC, { 0x53, 0x8B, 0x1D, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x43, 0x04, 0x56, 0x8B, 0x74, 0x24, 0x0C, 0x57 }, "PlatformCtrl.command_request_save (x2)" },
	{ 0x007E3F0C, { 0x8B, 0x78, 0x34, 0x6A, 0x01, 0x8B, 0xCE, 0x83, 0xC7, 0x1C, 0xE8, 0xDF, 0x64, 0xC9, 0xFF, 0x8B }, "PlatformCtrl.command_request_save (x2, bytes 16..31)" },
	{ 0x007E4CF3, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18, 0x53, 0x56, 0x8B, 0x75, 0x08, 0x8B, 0x46, 0x40, 0x8B, 0x08 }, "PlatformCtrl.StateSave" },
	{ 0x007D7400, { 0x55, 0x8B, 0xEC, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x56, 0x8B, 0x70, 0x10, 0x8B, 0x45, 0x0C, 0x8B }, "PlatformCtrl.SavingFinished" },
	{ 0x007D85E7, { 0x55, 0x8B, 0xEC, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x56, 0x8B, 0x70, 0x10, 0x8B, 0x45, 0x0C, 0x8B }, "PlatformCtrl.LoadingFinished" },
	{ 0x0045EE99, { 0xB8, 0xFD, 0xE5, 0x9B, 0x00, 0xE8, 0xAD, 0x29, 0x53, 0x00, 0x83, 0xEC, 0x60, 0x53, 0x56, 0x57 }, "ArchiveWin32 save thread" },
	{ 0x0045F006, { 0x55, 0x83, 0xEC, 0x64, 0xB8, 0x47, 0xE6, 0x9B, 0x00, 0xE8, 0x3C, 0x28, 0x53, 0x00, 0x83, 0xEC }, "ArchiveWin32 load thread" },
	{ 0x004D63AC, { 0xB8, 0xCD, 0x08, 0x9C, 0x00, 0xE8, 0x9A, 0xB4, 0x4B, 0x00, 0x83, 0xEC, 0x40, 0x53, 0x56, 0x57 }, "DeserializeHierarchy core" },
	{ 0x00504E0D, { 0x55, 0x8B, 0xEC, 0x51, 0x8B, 0x45, 0x08, 0x83, 0xF8, 0x0D, 0x56, 0x8B, 0xF1, 0x0F, 0x87, 0x6A }, "ListType op dispatcher" },
	{ 0x00773964, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x0D, 0xA0, 0x2D, 0xE1, 0x00 }, "LevelProgressState.command_reset_levelprogress (TI globals)" },
	{ 0x004DA0F4, { 0x55, 0x8B, 0xEC, 0x51, 0x51, 0x53, 0x56, 0x57, 0x8B, 0xF1, 0xE8, 0x35, 0xA2, 0xFF, 0xFF, 0x8B }, "PlatformNode update (archive poll)" },
	{ 0x007E46A5, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24, 0xA1, 0x9C, 0x2D, 0xE1, 0x00, 0x8B, 0x0D, 0xD4, 0x71, 0xE1 }, "PlatformCtrl.initialize_local (Profile1, m_ilastsavetype=-1)" },
};

// ================================================================ v0.2 preview5: enemies never attack (s19/spec_never_attack.md)
// Four entry gates, all script handlers reached through 0x479C56 (commands) or ScriptBaked_InvokeHandler 0x479874
// (methods): void __cdecl h(Task*, args), g_self = the receiving entity, plain 'ret' (0x6E5F34, 0x60066B, 0x68FE5A,
// 0x68B8A7: c3) [code]. Signatures and stolen bytes [measured: exe bytes]. Each entry address is referenced exactly once,
// by its registration push, and no branch or absolute pointer lands in any overwritten range [measured: branch scan].
constexpr uintptr_t kReqAttack = 0x006E5CA7;      constexpr uint32_t kReqAttackStolen = 6;      // 55 8B EC 83 EC 24
constexpr uintptr_t kMayAttack = 0x00600246;      constexpr uint32_t kMayAttackStolen = 6;      // 55 8B EC 83 EC 24
constexpr uintptr_t kDelayedCounter = 0x0068FE34; constexpr uint32_t kDelayedCounterStolen = 5; // A1 9C 2D E1 00 (absolute operand)
constexpr uintptr_t kExecuteAttack = 0x0068B351;  constexpr uint32_t kExecuteAttackStolen = 6;  // 55 8B EC 83 EC 30
constexpr uint32_t  kAE_CharacterRoot  = 0x00;    // AttackEnemy members: m_echaracterroot
constexpr uint32_t  kCRL_CharacterRoot = 0x3C;    // CharacterRootLogic members: _echaracterroot (read at 0x68B369)
constexpr int32_t   kSceneBordello = 9;           // 0.2.0-preview23 (ai_anim_table.h kLevels)
constexpr int32_t   kSceneTutorial = 30;          // the mode is off in the Tutorial level (block / counter lessons)
static const Signature kSigReqAttack = { 0x006E5CA7, { 0x55,0x8B,0xEC,0x83,0xEC,0x24,0x83,0x65,0xFC,0x00,0xA1,0x9C,0x2D,0xE1,0x00,0x8B }, "CombatOrchestrator.command_request_attack" };
static const Signature kSigMayAttack = { 0x00600246, { 0x55,0x8B,0xEC,0x83,0xEC,0x24,0xA1,0x9C,0x2D,0xE1,0x00,0x8B,0x48,0x04,0x53,0x8B }, "AttackEnemy.command_may_attack" };
static const Signature kSigDelayedCounter = { 0x0068FE34, { 0xA1,0x9C,0x2D,0xE1,0x00,0x8B,0x40,0x10,0x83,0xB8,0x98,0x01,0x00,0x00,0x00,0x75 }, "CharacterRoot.command_delayed_counter_attack" };
static const Signature kSigExecuteAttack = { 0x0068B351, { 0x55,0x8B,0xEC,0x83,0xEC,0x30,0x53,0x56,0x57,0x8B,0x3D,0x9C,0x2D,0xE1,0x00,0x8B }, "CharacterRootLogic.ExecuteAttack" };

// ================================================================ v0.2 preview5: physics (s19/spec_physics.md)
// WorldLib entity pointer; members +0x00 g_ephysicsworld, +0x1C g_ekillnode, +0x20 number g_ngametimesincestart [code: lifted
// WorldLib member table; CharacterRoot.StateActive 0x6B3C10 reads +0x1C; event 57 at 0x6A8045 reads +0x00].
constexpr uintptr_t kWorldLib = 0x00E171F8;
constexpr uint32_t  kWL_PhysicsWorld = 0x00, kWL_KillNode = 0x1C, kWL_GameTime = 0x20;
constexpr uint32_t  kPivot_WorldY = 0x8C;              // PivotNode worldPos.y (kPivotWorldPos + 4) [inferred: KillNode is a PivotNode]
// CharacterRoot.command_give_damage 0x691B10: cdecl(Task*, args) via InvokeHandler, g_self = victim; [ebp+0x7C] = args,
// [args+4] = struct handle, [handle+4] = CharacterDamageStruct data (0x692905) [code]. Single exit 'leave; ret' 0x692C3D.
constexpr uintptr_t kGiveDamage = 0x00691B10;
constexpr uint32_t  kGiveDamageStolen = 5;             // 55 8D 6C 24 90 (push ebp; lea ebp,[esp-0x70])
static const Signature kSigGiveDamage = { 0x00691B10, { 0x55,0x8D,0x6C,0x24,0x90,0x81,0xEC,0xC0,0x00,0x00,0x00,0xA1,0x9C,0x2D,0xE1,0x00 }, "CharacterRoot.command_give_damage" };
constexpr uint32_t  kGD_Struct = 0x04;
// damage struct: +0x04 iDamagePos and +0x0C stun, +0x10 push-back speed, +0x1C push-back time [measured: disassembly];
// +0x00 inflictor, +0x08 damage (0x6B3CD3) [code]; +0x20 impact direction (death branch 0x6927A2) [code]; +0x2C.. by
// registration order [inferred].
constexpr uint32_t  kDS_Inflictor = 0x00, kDS_Pose = 0x04, kDS_Damage = 0x08, kDS_Stun = 0x0C, kDS_PushVel = 0x10,
                    kDS_PushTime = 0x1C, kDS_ImpactDir = 0x20, kDS_ImpactPos = 0x2C, kDS_Size = 0x44;
constexpr uint32_t  kCV_NormRagdollSpeed = 0x58;       // CharacterVisual members: 3.5 written on death (0x69279F, f32 0xA554F0)
constexpr uint32_t  kCV_RagdollVelIncrease = 0x4C;     // vector added to every bone at ragdoll start, then cleared [code]
constexpr uint32_t  kCR_RagdollDriven = 0x20C;         // CharacterRoot members: truth _tragdolldriven [code: member table]
constexpr uint32_t  kCP_DccOther = 0x198, kCP_Grappling = 0x174, kCP_Charge = 0x178;   // CharacterPhysics members [code]
constexpr uint32_t  kHashSafeRagdoll = 0x384BD849;     // PhysicsSimulation.command_set_safe_ragdoll_collision_groups(entity, entity, number)
                                                       // args {visual, partner visual, number}, as animation event 57 (0x6A8031) [code]
constexpr float     kDeathRagdollSpeed = 3.5f;
constexpr float     kKbMaxSpeed = 25.0f, kKbMaxSide = 20.0f, kKbMaxUp = 8.0f, kDccClamp = 7.0f;
// build 5 review: CharacterRoot members vector m_vbreadcrumbposition. StateActive 0x6B367A sets it to the CharacterPhysics
// position every frame while that position is inside the AI mesh (AIWorldNode.IsInsideMesh); outside the mesh it keeps the
// last inside position (relocated by AILib.LocateNewBreadCrumbPosition when the height differs by more than 0.95) [code:
// member table + lifted CharacterRoot.StateActive]. Far from it for seconds after getting up = off the AI mesh.
constexpr uint32_t  kCR_Breadcrumb = 0x1A0;
// build 5 review: CharacterRoot members number m_nInRageUberDamageFactor. DecreaseHealth 0x695632 multiplies the damage by
// max(1 / factor, 0.7) (f64 0xA3AFF8 = 0.7, f32 0x9E60D4 = 0.7) when the victim is in the playable list and the inflictor's
// factor is above 1 [code + measured constants].
constexpr uint32_t  kCR_RageUberFactor = 0x13C;
constexpr float     kUberMinScale = 0.7f;

// ================================================================ 0.2.0-preview6: camera group (s20/research_camera.md)
// Evidence: [code] = read from the decompile / disassembly / lifted scripts, [measured] = exe bytes or game data,
// [inferred] = reasoned, not seen. Nothing here has run in the game yet.
// Libraries: PlayerLib members +0x00 g_eplayermanager, +0x04 g_emastercameractrl, +0x08 g_esubtitlectrl (SubtitleHUD),
// +0x0C g_ebosshud [code]. CameraLib members +0x00 cutscene camera ctrl, +0x04 list(entity) game cameras [code].
constexpr uintptr_t kPlayerLib = 0x00E171CC;
constexpr uintptr_t kCameraLib = 0x00E171FC;
constexpr uint32_t  kPLib_PlayerManager = 0x00, kPLib_Subtitles = 0x08, kPLib_BossHud = 0x0C;
// SceneNode camera handles (obj = [[scene + off]]) [code]: +0x294 view camera (viewport 0, what the renderer draws),
// +0x298 editor, +0x29C fallback, +0x2A0 game camera, +0x2A4..+0x2AC viewports 1..3 (co-op player 2 = +0x2A4);
// +0x2D4 editor active (FUN_00493AC1 copies the game camera into +0x294 unless it is 1)
constexpr uint32_t  kScene_ViewCam = 0x294, kScene_GameCam = 0x2A0, kScene_AddCam1 = 0x2A4, kScene_AddCam2 = 0x2A8,
                    kScene_AddCam3 = 0x2AC, kScene_EditorOn = 0x2D4;
// Node / PivotNode / Camera native fields (on the entity itself) [code]
constexpr uint32_t  kNode_Flags = 0x40, kNode_Enabled = 0x54, kNode_Visible = 0x55, kNode_World = 0x58, kNode_WorldPos = 0x88,
                    kNode_LocalPosW = 0xB0, kCam_Fov = 0x134, kCam_Near = 0x138, kCam_Far = 0x13C, kCam_DebugFly = 0x180;
// 0.2.0-preview15: a node's transform (this = entity + 0x58) keeps its parent's transform at +0x40 (entity + 0x98; null = no parent)
// and the local position row at +0x4C (entity + 0xA4, w at 0xB0): Transform::SetWorldPos 0x47E785 converts through the parent
// (0x47D839) when +0x40 is set, then writes the local row in 0x47DA30 [measured]
constexpr uint32_t  kNode_ParentTr = 0x98, kNode_TrOffParent = 0x40;
// engine setters, all __thiscall with one stack argument, callee pops 4 [code]; first 16 bytes [measured]
constexpr uintptr_t kSetWorldPos = 0x0047E785;    // this = entity + 0x58, const float p[4] (x, y, z, w)
constexpr uintptr_t kSetWorldOrient = 0x00483468; // this = entity + 0x58, const float q[4]
constexpr uintptr_t kSetFovV = 0x004A1EEB;        // this = camera entity, float degrees (clamped 1..179)
constexpr uintptr_t kSetNearClip = 0x0049E49C;    // this = camera entity, float (raised to 0.05)
constexpr uintptr_t kSetVisible = 0x0048F69A;     // this = node, byte (render-only flag +0x55)
static const Signature kSigCam[5] = {
	{ kSetWorldPos, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x40, 0x85, 0xC9, 0x74, 0x11 }, "Transform::SetWorldPos" },
	{ kSetWorldOrient, { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x44, 0x53, 0x8B, 0xD9, 0x8B, 0x4B, 0x40, 0x85, 0xC9, 0x0F, 0x84 }, "Transform::SetWorldOrient" },
	{ kSetFovV, { 0x55, 0x8B, 0xEC, 0xD9, 0x45, 0x08, 0xDC, 0x1D, 0x48, 0xCC, 0xC3, 0x00, 0xDF, 0xE0, 0xF6, 0xC4 }, "Camera::SetFOVVertical" },
	{ kSetNearClip, { 0x55, 0x8B, 0xEC, 0xD9, 0x45, 0x08, 0x56, 0xDC, 0x1D, 0x68, 0x01, 0xA0, 0x00, 0x8B, 0xF1, 0xDF }, "Camera::SetNearClip" },
	{ kSetVisible, { 0x8A, 0x44, 0x24, 0x04, 0x3A, 0x41, 0x55, 0x74, 0x08, 0x88, 0x41, 0x55, 0x8B, 0x01, 0xFF, 0x50 }, "Node::SetVisible" },
};
// script classes (class table FUN_0081C5F5: push id; call 0x47C4E7; mov [G], eax) [code]
constexpr uintptr_t kClassCameraCtrl = 0x00E16BEC, kClassCharacterCamera = 0x00E170A4, kClassCameraBase = 0x00E16E60,
                    kClassCameraModifierBase = 0x00E1690C, kClassPlayerCtrl = 0x00E16EB4, kClassCharacterVisual = 0x00E16D30;
// PlayerCtrl members [code]
constexpr uint32_t  kPC_InputActive = 0x28, kPC_CameraCtrl = 0x38, kPC_SingleHud = 0x4C, kPC_CoopHud = 0x50, kPC_PlayerHud = 0x54,
                    kPC_OldCamDir = 0x90;
// PlayerManager members: +0x00 player ctrl list, +0x1C HUD-disable requesters, +0x20 subtitle-disable requesters [code]
constexpr uint32_t  kPM_PlayerCtrls = 0x00, kPM_HudDisable = 0x1C, kPM_SubDisable = 0x20;
constexpr uint32_t  kHUD_Tutorial = 0x3C;             // PlayerHUD members: _etutorialhud [code + data]
// CameraCtrl members [code]: +0x00 character root, +0x04 list(entity) cameras (index = CAMERATYPE), +0x08 list(entity)
// modifiers (index = CAMERA_MODIFIER_TYPE: 0 shake, 1 health roll, 2 recoil), +0x28 m_tinputenabled, +0x2C
// _scurrentcameradata (instance; data at [inst+4]: +0 pos, +0x0C quat, +0x1C fov), +0x30 player id, +0x34 co-op
constexpr uint32_t  kCC_Root = 0x00, kCC_Cameras = 0x04, kCC_Modifiers = 0x08, kCC_InputEnabled = 0x28, kCC_CurData = 0x2C;
constexpr uint32_t  kCB_IsActive = 0x04;              // CameraBase / CameraModifierBase members m_tisactive
constexpr uint32_t  kCD_Pos = 0x00, kCD_Quat = 0x0C, kCD_Fov = 0x1C;
// CameraCombatSpecialCuts members [code]: +0x18 _currentcutdata (instance; data +0x1C fov, +0x20 time multiplier),
// +0x1C _treturntocharactercamera, +0x24 _tignorefollowingcuts, +0x44 ncoopfov (shipped 75), +0x50 _tdebugforceinvalid
constexpr uint32_t  kCut_CurData = 0x18, kCut_ReturnToChar = 0x1C, kCut_IgnoreFollowing = 0x24, kCut_CoopFov = 0x44, kCut_ForceInvalid = 0x50;
constexpr uint32_t  kCutD_Fov = 0x1C, kCutD_TimeMul = 0x20;
constexpr int       kCamTypeCharacter = 0, kCamTypeCuts = 5, kCamTypeCount = 7;
constexpr int       kModShake = 0, kModHealth = 1, kModRecoil = 2;
constexpr uint32_t  kShake_ListCount = 0x28;          // SinusShake members: list of running shakes (count word read as a list)
// CharacterCamera (CameraCtrl list[0]) members [code]: +0x24 state manager, +0x3C _nactualdistance, +0x44 requested mode,
// +0x58 default fov, +0x5C max dist, +0x60 min dist, +0xF0 _icurrentrunningcameramode (0 exploration, 1 combat),
// +0xFC _cameraproperties list(cameramodeproperties)
constexpr uint32_t  kChCam_StateMgr = 0x24, kChCam_ActualDist = 0x3C, kChCam_ReqMode = 0x44, kChCam_DefFov = 0x58, kChCam_RunMode = 0xF0,
                    kChCam_Props = 0xFC;
// state manager members: +0x00 list(list(entity)) DB table, +0x04 state (instance; data [inst+4]), +0x1C current DB item
constexpr uint32_t  kSM_DbTable = 0x00, kSM_State = 0x04, kSM_CurItem = 0x1C;
// cameracharacterstate data: +0x0C vfov, +0x10 nDistance, +0x14 nPitch, +0x18 nYaw (view heading = nYaw + pi, GetLookDir 0x645C80)
constexpr uint32_t  kCS_Fov = 0x0C, kCS_Dist = 0x10, kCS_Pitch = 0x14, kCS_Yaw = 0x18;
// CharacterCameraDBItem members: +0x08 m_tverticalfov, +0x0C m_tdistance, +0x20 m_nverticalfov, +0x24 m_ndistance, +0x30 id
constexpr uint32_t  kDBI_HasFov = 0x08, kDBI_HasDist = 0x0C, kDBI_Fov = 0x20, kDBI_Dist = 0x24, kDBI_CamId = 0x30;
constexpr uint32_t  kCR_FaceHeading = 0x58, kCR_MoveHeading = 0x5C;   // CharacterRoot members (radians, heading convention)
// MouseWin32 device [0xD91D04] [code]: +0x14 x, +0x18 y, +0x1C previous x, +0x20 previous y, +0x24 wheel accumulator,
// +0x28 locked-to-centre byte. The game's delta (MouseNode::GetDeltaMSG 0x4CE0A9) = (+0x14 - +0x1C, +0x18 - +0x20).
constexpr uintptr_t kMouseDev = 0x00D91D04;
constexpr uint32_t  kMouse_X = 0x14, kMouse_Y = 0x18, kMouse_PX = 0x1C, kMouse_PY = 0x20, kMouse_Wheel = 0x24, kMouse_Locked = 0x28;
constexpr uintptr_t kRenderSingleton = 0x00E165AC;    // MasterRA; +0x58 = the camera being rendered (valid only while drawing)
// SendByHash commands (hash of the signature string, in code [measured])
constexpr uint32_t  kHashLockAll = 0xA53FE057, kHashUnlockAll = 0x5C142FD8, kHashDisableHUDs = 0xA9F831B5, kHashEnableHUDs = 0x002EB2AF,
                    kHashDisableSubs = 0xAF8B205A, kHashEnableSubs = 0x065DA340, kHashBoneWorldPos = 0xDA5B4F17;
constexpr int32_t   kBoneHead = 0, kBoneNeck = 1, kBoneGamePivot = 18;
constexpr float     kAiEyeHeight = 1.60f;             // CharacterRoot.StateActive eye height (f64 1.6 at 0xA5F018) [code + measured]

} // namespace game
