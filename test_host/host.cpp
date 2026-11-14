// host.cpp - offline smoke test for watchmen_menu (runs under Wine; NOT the game).
//
// Mode "selftest <dll> <enemies.fragment> <sound.fragment>":
//   builds fake game objects at the real addresses the add-on uses (characterlib, lists, classes, groups,
//   SceneNode, the Fragment and VertexBuffer vtable slots) and FAKE CODE at the real code addresses: each
//   hooked function starts with its real 16-byte signature, so the add-on's signature checks run for real,
//   and continues into a small stand-in that records what it was called with. Then it loads the self-test
//   build of the add-on through reshade_stub.dll, ticks boxes through the stub overlay, runs 'present' frames,
//   calls the hooked code the way the game does, and checks every write, every code patch and every restore.
//   v0.1.2 adds: rage/charge writes for both character types; the passive-enemies code hooks (SetAggressive,
//   SetAIState, Evaluate read) with a fake CharacterGroup; the eyelash vtable hook on fake vertex buffers; the
//   Dominatrix_3 FileBuffer detour (redirect, latch, flags rule, install / always left in place on unload / adopt)
//   with fixture files made by make_d3_fixtures.py, including the optional real block pair and SHA-256.
//   v0.1.3 adds: the rage / charge code hooks (add_rage, add_electrify_power post-hooks with trampolines; the four
//   Nite Owl cost stores through thunks), the 'Also keep full' fallback, signature mismatch, unload and
//   stale-patch restore; the read-only skin check (fake dominatrices with visuals, per-mesh sheet tables, textures
//   with sheet lists, render instances, collection members; table walk, filter, summary, refusals, no writes).
//   v0.2 preview adds: fake DecreaseHealth (real 16-byte prologue, a body that keeps the real frame slots, the real exit
//   bytes at 0x696203), SendByHash (real bytes; its inner call goes to a recorder), PivotNode::GetWorldOrient and its
//   matrix helper, SceneNode::Update and its vtable slot 0x9FD310, PhysicsSystem, SceneCtrlLib / MasterSceneCtrl /
//   LevelSceneCtrl / SceneScopes, special data and the meter base; tests for game speed, session stats, combat hook,
//   enemy mood, unlock all, AI partner, checkpoint select (each refusal), teleport, hotkeys (wm_test_set_key),
//   stale v0.2 patches restored before the build check, the settings file and v0.2 feature signature mismatches.
// Mode "unsupported <dll>": loads the RELEASE add-on into this (non-game) exe and checks that it reports
//   "unsupported build", registers no per-frame event and writes nothing to game memory (0.2.0-preview3: its
//   "Send logs" button still makes a report folder).
// 0.2.0-preview3 adds: "Send logs (make a report folder)" (fresh STATUS line first, worker thread held / released through
//   wm_test_report_hold, 'working...' disabled buttons, REPORT.txt contents, copies, Copy path / Open folder, the
//   clipboard entry missing) and its hotkey slot; report_test.exe tests the file side (report_fs.h) on its own.
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <functional>
#define ImTextureID ImU64
#define IMGUI_DISABLE_INCLUDE_IMCONFIG_H
#include <imgui.h>
#include <reshade_events.hpp>
#include "../src/game.h"
#include "../src/lash_patch_v2.h"
#include "../src/kpw.h"
#include "../src/sha256.h"
#include "../src/cam.h" // 0.2.0-preview6 camera group: the engine's quaternion -> matrix (port of FUN_00422A16) for the fake camera
#include "../src/ov.h"      // 0.2.0-preview6 overlays group: the projection matrices of the fake renderer
#include "../src/ov_sigs.h" // 0.2.0-preview6 overlays group: the world-overlay / statistics / engine-log signatures
#include "../src/phys.h"      // 0.2.0-preview6 physics group: distances for the checks
#include "../src/phys_sigs.h" // 0.2.0-preview6 physics group: StateDead / deactivate signatures, the PhysXCore 2.8.1.6 table
#include "../src/ai_sigs.h"   // 0.2.0-preview6 ai_heroes group: the four patch sites, StructType_New / _Destroy, hashes, member offsets
#include "../src/misc_sigs.h" // 0.2.0-preview6 misc group: the sound / keyboard signatures, SoundCtrl offsets and hashes

static int g_fail = 0;
#define CHECK(cond, ...) do { if (cond) { printf("  ok   : "); } else { printf("  FAIL : "); ++g_fail; } printf(__VA_ARGS__); printf("\n"); } while (0)

typedef bool (*AddonInit_t)(HMODULE, HMODULE);
typedef void (*AddonUninit_t)(HMODULE, HMODULE);
typedef void *(*GetEvent_t)(uint32_t);
typedef void (*Draw_t)(const char *, const char *, bool);
typedef bool (*Drew_t)(const char *);
typedef void (*Present_t)(void *, void *, const void *, const void *, uint32_t, const void *);
typedef bool (*OpenOverlay_t)(void *, bool, uint32_t);
typedef void(__attribute__((thiscall)) *ReadHeader_t)(void *self, void *stream);
typedef void(__attribute__((thiscall)) *VbRead_t)(void *self, void *stream, uint32_t *staging);
typedef void *(__attribute__((thiscall)) *Ctor_t)(void *self, const char *path, uint32_t flags, int unused);
typedef uint32_t(__cdecl *Handler_t)(void *ctx, void *args);

template <typename T> static T &at(uintptr_t a) { return *reinterpret_cast<T *>(a); }
typedef void (*SetSlider_t)(const char *, float);
static SetSlider_t set_slider = nullptr;
static uint8_t g_meter_patched[6][6];
static uint8_t g_v02_dh_patched[5], g_v02_st_patched[6]; // the add-on's live v0.2 patches (stale-patch test after unload)
static uint8_t g_p5_na_patched[4][6], g_p5_gd_patched[5]; // preview5: the add-on's live patches (stale-patch test after unload)
static uint8_t g_ai_patched[4][6]; // 0.2.0-preview6 ai_heroes group: react gate, finisher / combo / throw sinks (stale-patch test after unload)
static uint32_t g_v02_slot_hook = 0; // the add-on's patched bytes at the six rage / charge sites (stale-patch test)

// The host exe is linked at 0x200000 (run_tests.sh) and this .bss block makes its image reach past
// 0xE18000, so the game's fixed addresses (0x43F000 ... 0xE18000) are inside our own image, just as they are
// inside KapowMultiDEDRM.exe. (Plain VirtualAlloc at those addresses fails under Wine.)
alignas(4096) static uint8_t g_space[0xD00000];

static bool in_space(uintptr_t addr, size_t size)
{
	const uintptr_t lo = reinterpret_cast<uintptr_t>(g_space), hi = lo + sizeof(g_space);
	if (addr < lo || addr + size > hi)
	{
		printf("  0x%08X is outside the host's reserved block 0x%08X-0x%08X\n", (unsigned)addr, (unsigned)lo, (unsigned)hi);
		return false;
	}
	return true;
}
static bool protect(uintptr_t lo, uintptr_t hi, DWORD prot)
{
	const uintptr_t a = lo & ~0xFFFu, b = (hi + 0xFFF) & ~0xFFFu;
	DWORD old;
	if (!in_space(a, b - a) || !VirtualProtect(reinterpret_cast<void *>(a), b - a, prot, &old))
	{
		printf("  VirtualProtect 0x%08X-0x%08X failed (%lu)\n", (unsigned)a, (unsigned)b, GetLastError());
		return false;
	}
	return true;
}
static DWORD prot_of(uintptr_t a)
{
	MEMORY_BASIC_INFORMATION mbi;
	VirtualQuery(reinterpret_cast<void *>(a), &mbi, sizeof(mbi));
	return mbi.Protect;
}

static uintptr_t heap(size_t n) { void *p = calloc(1, n); return reinterpret_cast<uintptr_t>(p); }

// script list(entity) with 1 slot per element: L+0 -> storage, storage+4 -> array, L+4 = count
static uintptr_t make_list(const std::vector<uintptr_t> &items)
{
	uintptr_t arr = heap(4 * (items.size() + 1));
	for (size_t i = 0; i < items.size(); ++i) at<uint32_t>(arr + 4 * i) = (uint32_t)items[i];
	uintptr_t storage = heap(16);
	at<uint32_t>(storage + 4) = (uint32_t)arr;
	uintptr_t L = heap(16);
	at<uint32_t>(L + 0) = (uint32_t)storage;
	at<uint32_t>(L + 4) = (uint32_t)items.size() | 0x2000000; // high flag bits must be masked off
	return L;
}
static std::vector<uintptr_t> list_items(uintptr_t L)
{
	std::vector<uintptr_t> v;
	const uint32_t n = at<uint32_t>(L + 4) & 0xFFFFFF;
	const uintptr_t arr = at<uint32_t>(at<uint32_t>(L) + 4);
	for (uint32_t i = 0; i < n; ++i) v.push_back(at<uint32_t>(arr + 4 * i));
	return v;
}

static uintptr_t make_class(uintptr_t parent) { uintptr_t c = heap(0x100); at<uint32_t>(c + 0x58) = (uint32_t)parent; return c; }
static uintptr_t make_entity(uintptr_t script_class, size_t members)
{
	uintptr_t ct = heap(0x80);
	at<uint32_t>(ct + 0x34) = (uint32_t)script_class;
	uintptr_t e = heap(0x200);
	at<uint32_t>(e + 4) = (uint32_t)ct;
	at<uint32_t>(e + 0x10) = (uint32_t)heap(members);
	return e;
}
static uintptr_t mem(uintptr_t e) { return at<uint32_t>(e + 0x10); }
static int32_t &mind(uintptr_t e) { return at<int32_t>(mem(e) + 0x78); }

static std::vector<uint8_t> read_file(const char *path)
{
	std::vector<uint8_t> d;
	FILE *f = fopen(path, "rb");
	if (!f) return d;
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	d.resize(n); if (fread(d.data(), 1, n, f) != (size_t)n) d.clear();
	fclose(f);
	return d;
}

// the add-on's log (opened with FILE_SHARE_READ, so it can be read while the add-on writes)
static size_t g_log_mark = 0;
static std::string log_text() { std::vector<uint8_t> d = read_file("watchmen_menu.log"); return std::string(d.begin(), d.end()); }
static void log_mark() { g_log_mark = log_text().size(); }
static bool log_has(const char *s) { std::string t = log_text(); return t.size() > g_log_mark && t.find(s, g_log_mark) != std::string::npos; }

// build 11 mouse vertical thunk: ebp+8 = sens and ST0 = y as at 0x763482, then the thunk; returns its ST0
extern "C" float host_call_y(uintptr_t thunk, float sens, float y);
asm(".text\n.globl _host_call_y\n_host_call_y:\n"
	"  pushl %ebp\n"
	"  movl 8(%esp), %eax\n"
	"  flds 16(%esp)\n"
	"  leal 4(%esp), %ebp\n"
	"  call *%eax\n"
	"  popl %ebp\n"
	"  ret\n");
// build 11 crash logger test: an execute fault at 0x10, reached by a call, is resumed at the caller (registered after the add-on's
// handler, so the add-on sees it first and only logs)
static LONG CALLBACK host_resume_veh(EXCEPTION_POINTERS *ep)
{
	if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress) == 0x10)
	{
		ep->ContextRecord->Eip = *reinterpret_cast<DWORD *>(ep->ContextRecord->Esp);
		ep->ContextRecord->Esp += 4;
		return EXCEPTION_CONTINUE_EXECUTION;
	}
	return EXCEPTION_CONTINUE_SEARCH;
}

// Rebuild what Fragment::ReadHeader leaves at Fragment+0x90: a MultipartBuffer whose parts are the
// fragment's chunk payloads (file layout: header, u32 count, then count x [u32 size][payload]).
struct FakeFragment { uintptr_t frag; std::vector<std::pair<uint8_t *, uint32_t>> parts; std::vector<uint8_t> stream; };
static bool make_fragment(const std::vector<uint8_t> &file, FakeFragment &ff)
{
	for (size_t h = 8; h < 64; ++h)
	{
		uint32_t n; memcpy(&n, &file[h], 4);
		if (n < 1 || n > 1000) continue;
		size_t p = h + 4; std::vector<std::pair<size_t, uint32_t>> ranges; bool ok = true;
		for (uint32_t i = 0; i < n && ok; ++i)
		{
			if (p + 4 > file.size()) { ok = false; break; }
			uint32_t s; memcpy(&s, &file[p], 4); p += 4;
			if (p + s > file.size()) { ok = false; break; }
			ranges.push_back({ p, s }); p += s;
		}
		if (!ok || p != file.size()) continue;
		uintptr_t mpb = heap(0x24), prev = 0;
		for (auto &r : ranges)
		{
			uintptr_t part = heap(0x10);
			uint8_t *data = (uint8_t *)malloc(r.second);
			memcpy(data, &file[r.first], r.second);
			at<uint32_t>(part + 4) = r.second; at<uint32_t>(part + 8) = r.second; at<uint32_t>(part + 0xC) = (uint32_t)(uintptr_t)data;
			if (prev) at<uint32_t>(prev) = (uint32_t)part; else at<uint32_t>(mpb + 4) = (uint32_t)part;
			prev = part;
			ff.parts.push_back({ data, r.second });
			ff.stream.insert(ff.stream.end(), &file[r.first], &file[r.first] + r.second);
		}
		ff.frag = heap(0x100);
		at<uint32_t>(ff.frag + 0x90) = (uint32_t)mpb;
		return true;
	}
	return false;
}
static std::vector<uint8_t> current_stream(const FakeFragment &ff)
{
	std::vector<uint8_t> s;
	for (auto &p : ff.parts) s.insert(s.end(), p.first, p.first + p.second);
	return s;
}
static int count_diff(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b)
{
	int n = 0;
	for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] != b[i];
	return n;
}

// =====================================================================================================
// Fake game code (stand-ins reached from the real 16-byte prologues placed at the real addresses)
// =====================================================================================================
extern "C" {
volatile uint32_t fk_ctor_ret, fk_ctor_this, fk_ctor_eax, fk_ctor_path, fk_ctor_flags, fk_ctor_calls;
volatile uint32_t fk_lk_ret, fk_lk_calls, fk_lk_hit;
volatile int fk_sa_calls, fk_ai_calls, fk_vb_calls;
volatile int fk_rage_calls, fk_elec_calls, fk_uber_ended;
volatile uint32_t fk_rage_self; // ecx the fake add_rage body saw (the real prologue loads it from g_self)
// registers / flags / x87 status word around a call into a cost store site (call_cost)
volatile uint32_t fk_cc_esp0, fk_cc_esp1, fk_cc_eax, fk_cc_ecx, fk_cc_edx, fk_cc_esi, fk_cc_edi, fk_cc_ebx, fk_cc_ebp;
volatile uint16_t fk_cc_sw0, fk_cc_sw1;
volatile uint8_t fk_cc_cf;
// 0.2.0-preview7 (review follow-up to MIN-11): EFLAGS loaded before the call (CF PF AF ZF SF OF = 0x8D5 by default) and read after it
volatile uint32_t fk_cc_fl_in = 0x8D5, fk_cc_fl_out;
char fk_lk_last[300];
std::vector<uintptr_t> *fk_group; // what the fake SetAggressive sets aggressive besides g_self
std::vector<uint8_t> *fk_vb_src;  // what the fake ReadStream "reads from the stream"

uint32_t fk_lookup_c(const char *path)
{
	++fk_lk_calls;
	snprintf(fk_lk_last, sizeof(fk_lk_last), "%s", path ? path : "(null)");
	return fk_lk_hit;
}
// CharacterRoot.SetAggressive stand-in: self and its group -> 1 (like 0x677F7E / 0x677FEF)
void fake_sa_c()
{
	++fk_sa_calls;
	const uintptr_t self = at<uint32_t>(game::kGSelf);
	mind(self) = 1;
	for (uintptr_t e : *fk_group) mind(e) = 1;
}
// TriggerActionCharacter.SetAIState stand-in: every target -> members+0x28 (like 0x852A76)
void fake_ai_c()
{
	++fk_ai_calls;
	const uintptr_t tm = mem(at<uint32_t>(game::kGSelf));
	for (uintptr_t e : list_items(at<uint32_t>(tm + 0x50))) mind(e) = at<int32_t>(tm + 0x28);
}
// VertexBuffer_Dx9::ReadStream stand-in: new system copy filled from the "stream", copied to the locked VB
void fake_vb_c(uint8_t *self, void *, uint32_t *staging)
{
	++fk_vb_calls;
	const size_t n = (size_t)*reinterpret_cast<uint16_t *>(self + 8) * *reinterpret_cast<uint32_t *>(self + 0x24);
	uint8_t *sys = (uint8_t *)malloc(n + 4);
	memcpy(sys, fk_vb_src->data(), n);
	memcpy(sys + n, "\xBE\xEB\xBE\xEB", 4); // guard word, like the game
	staging[1] = (uint32_t)(uintptr_t)sys;
	if (staging[0]) memcpy(reinterpret_cast<void *>(staging[0]), sys, n);
}
// CharacterRoot.command_add_rage stand-in (after the real prologue): clamp(rage + amount, 0, max); ends uber rage
// (+0x13C back to 1) when the result is 0 and +0x13C > 1, like 0x6911DD..0x691271
void fake_rage_c(uintptr_t self, const float *amount)
{
	++fk_rage_calls;
	fk_rage_self = (uint32_t)self;
	const uintptr_t m = mem(self);
	float v = at<float>(m + 0x134) + *amount;
	const float mx = at<float>(m + 0x140);
	if (v < 0) v = 0;
	if (v > mx) v = mx;
	at<float>(m + 0x134) = v;
	if (v == 0.0f && at<float>(m + 0x13C) > 1.0f) { ++fk_uber_ended; at<float>(m + 0x13C) = 1.0f; }
}
// CharacterRoot.command_add_electrify_power stand-in: clamp(+0x12C + amount, 0, +0x130)
void fake_elec_c(const float *amount)
{
	++fk_elec_calls;
	const uintptr_t m = mem(at<uint32_t>(game::kGSelf));
	float v = at<float>(m + 0x12C) + *amount;
	const float mx = at<float>(m + 0x130);
	if (v < 0) v = 0;
	if (v > mx) v = mx;
	at<float>(m + 0x12C) = v;
}
void fake_rage_tail();
void fake_elec_tail();
void call_cost(uintptr_t site, uintptr_t members, float value);
void fake_ehp();
void fake_sa_tail();
void fake_ai_tail();
void fake_vb_tail();
uint32_t call_eval(uintptr_t *cell);
// ---- v0.2 fakes
volatile int fk_dh_calls, fk_upd_calls;
volatile float fk_dh_seen;          // the damage the fake DecreaseHealth body received (after the add-on's hook)
volatile uint32_t fk_q_ecx;
float fk_q[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
struct SbhCall { uint32_t self, hash; bool has_args; float a[7]; };
std::vector<SbhCall> *fk_sbh;
volatile uint32_t fk_grapple_phys; // SendByHash(grappling query) on this entity answers 1
volatile uint32_t fk_notdead_e; // 0.2.0-preview21: SendByHash(command_is_in_state_dead) on this entity answers 0, on any other 1
volatile uint8_t fk_sbh_ret = 1;
volatile float fk_ability_max = 1.6f; // CharacterRoot.command_ability_unlocked stand-in: the maximum the game would compute
// CharacterRoot.DecreaseHealth body stand-in (after the real 16-byte prologue): the order of the real function
// (factor x damage, invulnerable / damage state, Underboss clamp, heroes-invulnerable flag, already dead, subtract,
// AI-partner floor, min health, death). Returns the 'died' truth written to args+0.
uint32_t fake_dh_c(uintptr_t m, uint32_t dmg_bits)
{
	++fk_dh_calls;
	float d; memcpy(&d, &dmg_bits, 4);
	fk_dh_seen = d;
	float &h = at<float>(m + 0x64);
	if (at<int32_t>(m + 0x6C) || at<int32_t>(m + 0x16C) == 1) return 0;
	const uintptr_t dm = at<uint32_t>(at<uint32_t>(m + 0x14) + 0x10);
	if (dm && at<int32_t>(dm + 0) == 0x19) { float v = h - d; if (v < 1.0f) v = 1.0f; h = v; return 0; }
	const uintptr_t clm = at<uint32_t>(at<uint32_t>(0x00E17200) + 0x10);
	if (at<int32_t>(clm + 0x28) && at<uint32_t>(m + 0x88)) return 0;
	if (h <= 0.0f) return 1;
	h -= d;
	const uintptr_t brain = at<uint32_t>(m + 0x0C);
	if (dm && at<int32_t>(dm + 0x4C) != -1 && !at<uint32_t>(m + 0x88) && brain && at<int32_t>(brain + 0x8C) != 1 && h < 1.0f) h = 1.0f;
	if (h < at<float>(m + 0x68)) h = at<float>(m + 0x68);
	if (h <= 0.0f) { h = 0.0f; return 1; }
	return 0;
}
// 0.2.0-preview2: the fake game's answer to the profile commands (command_save / command_load / reapply), set by the
// profile test; returns 2 for "not a profile command"
int (*fk_sbh_profile)(uint32_t self, uint32_t hash, void *args) = nullptr;
// ListType op dispatcher stand-in (after the real 16-byte prologue of 0x504E0D): records every call, implements
// op 3 (clear: count = 0, flag bits kept) and op 9 (push_back {value, list}: grows the element array)
struct ListOpCall { uint32_t ti; int op; uint32_t a0, a1; };
std::vector<ListOpCall> *fk_listops;
void fake_listop_c(uint32_t ti, int op, uint32_t *args)
{
	fk_listops->push_back({ ti, op, args[0], op == 9 ? args[1] : 0 });
	if (op == 3)
	{
		const uintptr_t L = args[0];
		at<uint32_t>(L + 4) &= 0xFF000000u;
	}
	else if (op == 9)
	{
		const uintptr_t L = args[at<int32_t>(ti + 0x30)];
		const uint32_t raw = at<uint32_t>(L + 4), n = raw & 0xFFFFFF;
		uintptr_t st = at<uint32_t>(L);
		if (!st) { st = (uintptr_t)calloc(1, 16); at<uint32_t>(L) = (uint32_t)st; }
		uint32_t *na = (uint32_t *)calloc(n + 1, 4);
		if (n) memcpy(na, reinterpret_cast<void *>((uintptr_t)at<uint32_t>(st + 4)), 4 * n);
		na[n] = args[0];
		at<uint32_t>(st + 4) = (uint32_t)(uintptr_t)na;
		at<uint32_t>(L + 4) = (raw & 0xFF000000u) | (n + 1);
	}
}
void fake_listop_tail();
// 0.2.0-preview21: Entity_SetPropertyByHash 0x510737 stand-in (installed by the physics test): recorded in the SendByHash list
// (hash, value in a[0]) so the order against the sends can be checked
extern "C" void fake_setprop_c(uint32_t self, uint32_t hash, uint32_t value)
{
	SbhCall c = { self, hash, true, {} };
	memcpy(&c.a[0], &value, 4);
	fk_sbh->push_back(c);
}
void fake_setprop();
// 0.2.0-preview25: AIBrainNode release-entity 0x483DE4 stand-in (__thiscall, no arguments): recorded in the SendByHash list under the
// pseudo hash 0x00483DE4; gives the entity back like the game (+0x58 / +0x5C = 0, one more in the AIWorldNode's stock +0xE0)
void __fastcall fake_release(uint32_t br, uint32_t)
{
	SbhCall c = { br, 0x00483DE4u, false, {} };
	fk_sbh->push_back(c);
	const uintptr_t aw = at<uint32_t>(0x00E13878);
	if (aw && at<uint32_t>(br + 0x58)) at<uint32_t>(aw + 0xE0) += 1;
	at<uint32_t>(br + 0x58) = 0; at<uint32_t>(br + 0x5C) = 0;
}
uint8_t fake_sbh_c(uint32_t self, uint32_t hash, void *args)
{
	SbhCall c = { self, hash, args != nullptr, {} };
	if (args && hash != 0xF2A3B77E && hash != 0x83FE2A87) memcpy(c.a, args, 28);
	fk_sbh->push_back(c);
	if (fk_sbh_profile)
	{
		const int r = fk_sbh_profile(self, hash, args);
		if (r != 2) return (uint8_t)r;
	}
	if (hash == 0xF2A3B77E) { if (args) at<uint32_t>((uintptr_t)args) = self == fk_grapple_phys ? 1u : 0u; return 1; }
	if (hash == 0x83FE2A87) { if (args) at<uint32_t>((uintptr_t)args) = self == fk_notdead_e ? 0u : 1u; return 1; }
	if (hash == 0x2055AC2C) // command_ability_unlocked: recompute the hero's own maximum (type 0 rage +0x140, type 1 charge +0x130)
	{
		const uintptr_t m = at<uint32_t>(self + 0x10);
		at<float>(m + (at<int32_t>(m) == 0 ? 0x140 : 0x130)) = fk_ability_max;
		return 1;
	}
	return fk_sbh_ret;
}
void fake_dh_tail();
// ---- preview5 fakes: the four never-attack sites (each body counts and returns like the real 'no' path) and give_damage
volatile int fk_na_d, fk_na_a, fk_na_c, fk_sweep_body;
volatile int fk_gd_calls, fk_gd_clobber, fk_gd_no_death_speed;
volatile int32_t fk_gd_pose_seen;
volatile float fk_gd_push_seen[3], fk_gd_time_seen, fk_gd_dmg_seen;
// CharacterRoot.command_give_damage body stand-in (after the real 16-byte prologue): records what it was given, subtracts the
// damage, and on a death writes CharacterVisual +0x58 = 3.5 as the death branch 0x69279F does; ret truth at args+0
void fake_gd_c(uintptr_t self, uintptr_t args)
{
	++fk_gd_calls;
	const uintptr_t d = at<uint32_t>(at<uint32_t>(args + 4) + 4);
	fk_gd_pose_seen = at<int32_t>(d + 4);
	for (int i = 0; i < 3; ++i) fk_gd_push_seen[i] = at<float>(d + 0x10 + 4 * i);
	fk_gd_time_seen = at<float>(d + 0x1C);
	fk_gd_dmg_seen = at<float>(d + 8);
	const uintptr_t m = mem(self);
	float &h = at<float>(m + 0x64);
	at<uint32_t>(args) = 0;
	if (h > 0.0f)
	{
		h -= at<float>(d + 8);
		if (h <= 0.0f)
		{
			h = 0.0f;
			at<uint32_t>(args) = 1;
			const uintptr_t vis = at<uint32_t>(m + 0x24);
			if (vis && !fk_gd_no_death_speed) at<float>(mem(vis) + 0x58) = 3.5f;
		}
	}
	if (fk_gd_clobber) { at<int32_t>(d + 4) = 0; at<float>(d + 8) *= 2.0f; }
}
// 0.2.0-preview18: CharacterModelCollection.command_get_model stand-in (after the real prologue up to 'sub esp,0x10'): the game's
// logic over two 1-slot lists: a request (args[1] != 0) returns the first member unchanged; otherwise the FIRST member with the
// lowest count below 1000 (strict '<'), whose count goes up by 1; args[0] = member
volatile int fk_gm_body;
volatile int fk_of_copy; // 0.2.0-preview19: calls that reached the stand-in of 0x4B5FF7
void fake_of_copy();
uint32_t fake_gm_c(void *, uint32_t *args)
{
	++fk_gm_body;
	const uintptr_t m = mem(at<uint32_t>(game::kGSelf));
	const std::vector<uintptr_t> items = list_items(at<uint32_t>(m + game::kCMC_Members));
	const uintptr_t carr = at<uint32_t>(at<uint32_t>(at<uint32_t>(m + game::kCMC_UseCounts)) + 4);
	if (args[1] != 0)
		return (args[0] = items.empty() ? 0 : (uint32_t)items[0]), 0;
	int lo = 1000, idx = -1;
	for (size_t i = 0; i < items.size(); ++i)
		if (at<int32_t>(carr + 4 * i) < lo)
			lo = at<int32_t>(carr + 4 * i), idx = (int)i;
	if (idx >= 0)
		at<int32_t>(carr + 4 * idx) += 1, args[0] = (uint32_t)items[idx];
	return 0;
}
void fake_gm_tail();
void fake_na_d_tail();
void fake_na_a_tail();
void fake_sweep_tail();
void fake_na_c_tail();
void fake_gd_tail();
void fake_sbh();
void fake_q();
void fake_update();
uint32_t call_dh(uintptr_t args, uint32_t *regs_ok);
// 0.2.0-preview6: the SceneNode::Update stand-in also runs the fake game's per-frame camera work (CameraCtrl.StateActive)
void fake_update_c();
}
static std::function<void()> g_upd_fn;
volatile uintptr_t fk_upd_probe = 0; // build 15: when set, the float there as the update saw it
volatile float fk_upd_seen = 0;
extern "C" void fake_update_c()
{
	++fk_upd_calls;
	if (fk_upd_probe)
		fk_upd_seen = *reinterpret_cast<volatile float *>(fk_upd_probe);
	if (g_upd_fn) g_upd_fn();
}
// 0.2.0-preview6 camera group: recorders for the five engine setters (redirected with wm_test_cam_redirect). Each behaves like
// the engine: SetWorldPos / SetWorldOrient (this = entity + 0x58) update the world matrix at once, SetFOVVertical clamps 1..179,
// SetNearClip raises to 0.05, SetVisible writes the byte +0x55.
struct CamCall { int fn; uint32_t self; float a[4]; };
static std::vector<CamCall> g_cam_calls;
static void cam_set_rows(uintptr_t e, const float q[4])
{
	const cam::M3 m = cam::quat_to_mat(q);
	for (int i = 0; i < 3; ++i) { for (int j = 0; j < 3; ++j) at<float>(e + 0x58 + 16 * i + 4 * j) = m.r[i][j]; at<float>(e + 0x58 + 16 * i + 12) = 0.0f; }
	at<float>(e + 0x94) = 1.0f;
}
static void __fastcall rec_pos(void *x, void *, const float *v)
{
	const uintptr_t e = (uintptr_t)x - 0x58;
	g_cam_calls.push_back({ 0, (uint32_t)e, { v[0], v[1], v[2], v[3] } });
	at<float>(e + 0x88) = v[0]; at<float>(e + 0x8C) = v[1]; at<float>(e + 0x90) = v[2]; at<float>(e + 0xB0) = v[3];
}
static void __fastcall rec_ori(void *x, void *, const float *q)
{
	const uintptr_t e = (uintptr_t)x - 0x58;
	g_cam_calls.push_back({ 1, (uint32_t)e, { q[0], q[1], q[2], q[3] } });
	cam_set_rows(e, q);
}
static void __fastcall rec_fov(void *c, void *, float v)
{
	g_cam_calls.push_back({ 2, (uint32_t)(uintptr_t)c, { v, 0, 0, 0 } });
	at<float>((uintptr_t)c + 0x134) = v < 1.0f ? 1.0f : v > 179.0f ? 179.0f : v;
}
static void __fastcall rec_near(void *c, void *, float v)
{
	g_cam_calls.push_back({ 3, (uint32_t)(uintptr_t)c, { v, 0, 0, 0 } });
	at<float>((uintptr_t)c + 0x138) = v < 0.05f ? 0.05f : v;
}
static void __fastcall rec_vis(void *n, void *, uint32_t b)
{
	g_cam_calls.push_back({ 4, (uint32_t)(uintptr_t)n, { (float)(b & 0xFF), 0, 0, 0 } });
	at<uint8_t>((uintptr_t)n + 0x55) = (uint8_t)b;
}
// the fake game's answers to the camera group's commands: lock / unlock and HUD / subtitle requesters as key lists, the head bone
static uintptr_t g_ct_pcm = 0, g_ct_pmm = 0;
static bool g_ct_bone_on = true;
static float g_ct_bone[3] = { 1.0f, 1.5f, 2.0f };
static void ct_list_push(uintptr_t at_addr, uint32_t key)
{
	std::vector<uintptr_t> v = list_items(at<uint32_t>(at_addr));
	for (uintptr_t k : v) if (k == key) return;
	v.push_back(key);
	at<uint32_t>(at_addr) = (uint32_t)make_list(v);
}
static void ct_list_remove(uintptr_t at_addr, uint32_t key)
{
	std::vector<uintptr_t> v = list_items(at<uint32_t>(at_addr)), w;
	for (uintptr_t k : v) if (k != key) w.push_back(k);
	at<uint32_t>(at_addr) = (uint32_t)make_list(w);
}
static int cam_sbh(uint32_t, uint32_t hash, void *args)
{
	const uint32_t key = args ? *reinterpret_cast<uint32_t *>(args) : 0;
	switch (hash)
	{
	case 0xDA5B4F17: if (!g_ct_bone_on) return 0; memcpy(args, g_ct_bone, 12); return 1;
	case 0xA53FE057: if (g_ct_pcm) ct_list_push(g_ct_pcm + 0x9C, key); return 1;
	case 0x5C142FD8: if (g_ct_pcm) ct_list_remove(g_ct_pcm + 0x9C, key); return 1;
	case 0xA9F831B5: if (g_ct_pmm) ct_list_push(g_ct_pmm + 0x1C, key); return 1;
	case 0x002EB2AF: if (g_ct_pmm) ct_list_remove(g_ct_pmm + 0x1C, key); return 1;
	case 0xAF8B205A: if (g_ct_pmm) ct_list_push(g_ct_pmm + 0x20, key); return 1;
	case 0x065DA340: if (g_ct_pmm) ct_list_remove(g_ct_pmm + 0x20, key); return 1;
	default: return 2;
	}
}

asm(".text\n"
	// __EH_prolog 0x991850 stand-in, reached from the FileBuffer ctor (eax 0x9BD401) or ArchiveLookup (eax 0x9BC187)
	".globl _fake_ehp\n_fake_ehp:\n"
	"  cmpl $0x009BD401, %eax\n  je 1f\n"
	"  cmpl $0x009BC187, %eax\n  je 2f\n"
	"  int3\n"
	"1:\n" // ctor: [esp]=0x440E4F [esp+4]=caller [esp+8]=path [esp+0xC]=flags [esp+0x10]=1, ecx=this
	"  incl _fk_ctor_calls\n"
	"  movl %eax, _fk_ctor_eax\n"
	"  movl %ecx, _fk_ctor_this\n"
	"  movl (%esp), %eax\n  movl %eax, _fk_ctor_ret\n"
	"  movl 8(%esp), %eax\n  movl %eax, _fk_ctor_path\n"
	"  movl 12(%esp), %eax\n  movl %eax, _fk_ctor_flags\n"
	"  movl 8(%esp), %eax\n  movl %eax, 0x20(%ecx)\n" // 0.2.0-preview7: also into the object (thread-safe reader: call_ctor_ts)
	"  movl 12(%esp), %eax\n  movl %eax, 0x24(%ecx)\n"
	"  addl $4, %esp\n"
	"  movl %ecx, %eax\n"
	"  ret $12\n"
	"2:\n" // lookup (cdecl): [esp]=0x43F9AB [esp+4]=caller [esp+8]=path
	"  movl (%esp), %eax\n  movl %eax, _fk_lk_ret\n"
	"  pushl 8(%esp)\n"
	"  call _fk_lookup_c\n"
	"  addl $8, %esp\n"
	"  ret\n"
	// SetAggressive body after its prologue (push ebp; mov ebp,esp; sub esp,0x14; ...; push ebx/esi/edi)
	".globl _fake_sa_tail\n_fake_sa_tail:\n"
	"  call _fake_sa_c\n  popl %edi\n  popl %esi\n  popl %ebx\n  leave\n  ret\n"
	// SetAIState body after its prologue (push ebp; mov ebp,esp; push ecx x2; ...; push esi)
	".globl _fake_ai_tail\n_fake_ai_tail:\n"
	"  call _fake_ai_c\n  popl %esi\n  leave\n  ret\n"
	// ReadStream body after its prologue (push ebx/esi/edi; mov esi,ecx; push [esi+0xC]; ...)
	".globl _fake_vb_tail\n_fake_vb_tail:\n"
	"  addl $4, %esp\n"
	"  pushl 0x14(%esp)\n" // staging
	"  pushl 0x14(%esp)\n" // stream
	"  pushl %esi\n"       // this
	"  call _fake_vb_c\n  addl $12, %esp\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  ret $8\n"
	// add_rage body after its 16 signature bytes (push ebp; mov ebp,esp; sub esp,0x18; mov ecx,[g_self];
	// mov edx,[ebp+0xC]; push ebx): ecx = g_self and edx = args as the real prologue loaded them
	".globl _fake_rage_tail\n_fake_rage_tail:\n"
	"  pushl %edx\n  pushl %ecx\n  call _fake_rage_c\n  addl $8, %esp\n  popl %ebx\n  leave\n  ret\n"
	// add_electrify_power body after 'push ebp; mov ebp,esp; sub esp,0x10; mov eax,[g_self]; mov ecx,[eax+0x10];
	// mov eax,[ebp+0xC]' (eax = args)
	".globl _fake_elec_tail\n_fake_elec_tail:\n"
	"  pushl %eax\n  call _fake_elec_c\n  addl $4, %esp\n  leave\n  ret\n"
	// enters a cost store site (the 6-byte fstp, followed by the host's 'ret') with ST0 = value, ecx = edi = members,
	// CF set and marker values in the other registers; records registers, CF and the x87 status word afterwards
	".globl _call_cost\n_call_cost:\n"
	"  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw0\n"
	"  movl 24(%esp), %ecx\n  movl %ecx, %edi\n"
	"  movl $0x22222222, %edx\n  movl $0x33333333, %esi\n  movl $0x44444444, %ebx\n  movl $0x55555555, %ebp\n"
	"  flds 28(%esp)\n"
	"  movl 20(%esp), %eax\n"
	"  movl %esp, _fk_cc_esp0\n"
	"  pushl _fk_cc_fl_in\n  popfl\n" // CF (as 'stc' before) plus the EFLAGS pattern fk_cc_fl_in
	"  call *%eax\n"
	"  pushfl\n  popl _fk_cc_fl_out\n" // neither changes a flag
	"  setc _fk_cc_cf\n"
	"  movl %esp, _fk_cc_esp1\n  movl %eax, _fk_cc_eax\n  movl %ecx, _fk_cc_ecx\n  movl %edx, _fk_cc_edx\n"
	"  movl %esi, _fk_cc_esi\n  movl %edi, _fk_cc_edi\n  movl %ebx, _fk_cc_ebx\n  movl %ebp, _fk_cc_ebp\n"
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw1\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n  ret\n"
	// runs the Evaluate read at 0x726214 with edi -> cell (cell = CharacterRoot entity); returns what
	// Evaluate saw, or 0xBAD0BAD0 if ecx/edx were not preserved
	".globl _call_eval\n_call_eval:\n"
	"  pushl %edi\n  pushl %ebx\n"
	"  movl 12(%esp), %edi\n"
	"  movl $0x11111111, %ecx\n  movl $0x22222222, %edx\n"
	"  movl $0x00726214, %eax\n  call *%eax\n"
	"  cmpl $0x11111111, %ecx\n  jne 3f\n"
	"  cmpl $0x22222222, %edx\n  jne 3f\n"
	"  popl %ebx\n  popl %edi\n  ret\n"
	"3:\n  movl $0xBAD0BAD0, %eax\n  popl %ebx\n  popl %edi\n  ret\n"
	// v0.2: DecreaseHealth body after the real prologue (push ebp; lea ebp,[esp-0x70]; sub esp,0x90; push ebx;
	// mov ebx,[ebp+0x7C]; push esi): frame values as the real function keeps them ([ebp+0x50] victim, [ebp-0x1C]
	// health at entry, [ebp-0x20] final damage, esi members, ebx args), then the real exit at 0x696203
	".globl _fake_dh_tail\n_fake_dh_tail:\n"
	"  pushl %edi\n"
	"  movl 0x00E12D9C, %edi\n"
	"  movl 0x10(%edi), %esi\n"
	"  movl %edi, 0x50(%ebp)\n"
	"  flds 0x64(%esi)\n  fstps -0x1c(%ebp)\n"
	"  flds 0x1C8(%esi)\n  fmuls 4(%ebx)\n  fstps -0x20(%ebp)\n"
	"  pushl -0x20(%ebp)\n  pushl %esi\n"
	"  call _fake_dh_c\n  addl $8, %esp\n"
	"  movl %eax, (%ebx)\n"
	"  movl $0x00696203, %ecx\n  jmp *%ecx\n"
	// SendByHash's inner call (0x4F99BB): [esp+4] this, [esp+8] hash, [esp+0xC] args, [esp+0x10] 0; callee pops 16
	".globl _fake_sbh\n_fake_sbh:\n"
	"  pushl 12(%esp)\n  pushl 12(%esp)\n  pushl 12(%esp)\n"
	"  call _fake_sbh_c\n  addl $12, %esp\n  ret $16\n"
	// 0x510737 Entity_SetPropertyByHash (__thiscall(node, hash, &value, 0), ret 0xC)
	".globl _fake_setprop\n_fake_setprop:\n"
	"  movl 8(%esp), %eax\n  pushl (%eax)\n  pushl 8(%esp)\n  pushl %ecx\n"
	"  call _fake_setprop_c\n  addl $12, %esp\n  ret $12\n"
	// 0x422A05 (matrix -> quaternion, __thiscall(matrix, out), ret 4): writes fk_q, records ecx
	".globl _fake_q\n_fake_q:\n"
	"  movl %ecx, _fk_q_ecx\n"
	"  movl 4(%esp), %eax\n"
	"  movl _fk_q, %edx\n  movl %edx, (%eax)\n  movl _fk_q+4, %edx\n  movl %edx, 4(%eax)\n"
	"  movl _fk_q+8, %edx\n  movl %edx, 8(%eax)\n  movl _fk_q+12, %edx\n  movl %edx, 12(%eax)\n"
	"  ret $4\n"
	// 0.2.0-preview2: ListType op dispatcher body after 'push ebp; mov ebp,esp; push ecx; mov eax,[ebp+8]; cmp eax,0xD;
	// push esi; mov esi,ecx; ja ...': esi = ListType, [ebp+8] op, [ebp+0xC] args; __thiscall, ret 8
	".globl _fake_listop_tail\n_fake_listop_tail:\n"
	"  pushl 0xC(%ebp)\n  pushl 0x8(%ebp)\n  pushl %esi\n"
	"  call _fake_listop_c\n  addl $12, %esp\n"
	"  popl %esi\n  leave\n  ret $8\n"
	// preview5: never-attack sites after their 16 signature bytes (+ the 2 bytes that complete the cut instruction)
	// D request_attack: push ebp; mov ebp,esp; sub esp,0x24; and [ebp-4],0; mov eax,[g_self]; mov eax,[eax+0x10]
	".globl _fake_na_d_tail\n_fake_na_d_tail:\n  incl _fk_na_d\n  leave\n  ret\n"
	// A may_attack: push ebp; mov ebp,esp; sub esp,0x24; mov eax,[g_self]; mov ecx,[eax+4]; push ebx; mov ebx,[ecx+0x34]
	".globl _fake_na_a_tail\n_fake_na_a_tail:\n  incl _fk_na_a\n  popl %ebx\n  leave\n  ret\n"
	// C ExecuteAttack: push ebp; mov ebp,esp; sub esp,0x30; push ebx/esi/edi; mov edi,[g_self]; mov esi,[edi+0x10]
	".globl _fake_na_c_tail\n_fake_na_c_tail:\n  incl _fk_na_c\n  popl %edi\n  popl %esi\n  popl %ebx\n  leave\n  ret\n"
	// 0.2.0-preview17 sweep target handler after 'push ebp; mov ebp,esp; sub esp,0x10; mov ecx,[ebp+8]; mov ecx,[ecx+0x10];
	// mov ecx,[ecx+4]; mov edx,[0xE12D9C]'
	".globl _fake_sweep_tail\n_fake_sweep_tail:\n  incl _fk_sweep_body\n  leave\n  ret\n"
	// 0.2.0-preview18 command_get_model after 'push ebp; mov ebp,esp; mov eax,[g_self]; mov ecx,[0xE12DA0]; sub esp,0x10': undo the
	// frame and hand the same (ctx, args) to the C stand-in
	".globl _fake_gm_tail\n_fake_gm_tail:\n  leave\n  jmp _fake_gm_c\n"
	// 0.2.0-preview19: 0x4B5FF7 stand-in (thiscall, one argument): counts and returns with 'ret 4'
	".globl _fake_of_copy\n_fake_of_copy:\n  incl _fk_of_copy\n  ret $4\n"
	// give_damage after 'push ebp; lea ebp,[esp-0x70]; sub esp,0xC0; mov eax,[g_self]': eax = victim, [ebp+0x7C] = args; the
	// real single exit is '... add ebp,0x70; leave; ret'
	".globl _fake_gd_tail\n_fake_gd_tail:\n"
	"  pushl 0x7C(%ebp)\n  pushl %eax\n  call _fake_gd_c\n  addl $8, %esp\n"
	"  addl $0x70, %ebp\n  leave\n  ret\n"
	// SceneNode::Update stand-in at 0x496294 (__thiscall, no arguments)
	".globl _fake_update\n_fake_update:\n  pushl %ecx\n  call _fake_update_c\n  popl %ecx\n  ret\n"
	// calls DecreaseHealth like InvokeHandler (cdecl ctx, args) with marker values in the callee-saved registers;
	// *regs_ok = 1 when ebx / esi / edi / ebp and esp come back unchanged
	".globl _call_dh\n_call_dh:\n"
	"  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  movl 20(%esp), %eax\n"
	"  movl $0x13131313, %ebx\n  movl $0x14141414, %esi\n  movl $0x15151515, %edi\n  movl $0x16161616, %ebp\n"
	"  movl %esp, _fk_cc_esp0\n"
	"  pushl %eax\n  pushl $0x7A5C\n"
	"  movl $0x00695632, %eax\n  call *%eax\n"
	"  addl $8, %esp\n"
	"  movl %esp, _fk_cc_esp1\n"
	"  xorl %ecx, %ecx\n"
	"  cmpl $0x13131313, %ebx\n  jne 4f\n  cmpl $0x14141414, %esi\n  jne 4f\n"
	"  cmpl $0x15151515, %edi\n  jne 4f\n  cmpl $0x16161616, %ebp\n  jne 4f\n"
	"  movl $1, %ecx\n"
	"4:\n  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n"
	"  movl 8(%esp), %edx\n  movl %ecx, (%edx)\n"
	"  movl 4(%esp), %edx\n  movl (%edx), %eax\n"
	"  ret\n");

static void put(uintptr_t a, const void *b, size_t n) { memcpy(reinterpret_cast<void *>(a), b, n); }

// 0.2.0-preview6 overlays group: runs a compiled-out print site like the game does: the caller pushes a2, a1, fmt and
// executes the site's own 'call' (here: jumps to the site); the fake site continues with 'jmp [fk_ls_cont]' back here. Marker
// values in every register, CF set and pi on the x87 stack; records what comes back
extern "C" {
volatile uint32_t fk_ls_target, fk_ls_cont, fk_ls_esp0, fk_ls_esp1, fk_ls_r[7];
volatile uint8_t fk_ls_cf;
volatile double fk_ls_pi;
uint32_t call_site(uint32_t site, uint32_t fmt, uint32_t a1, uint32_t a2);
}
asm(".text\n"
	".globl _call_site\n_call_site:\n"
	"  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  movl 20(%esp), %eax\n  movl %eax, _fk_ls_target\n"
	"  movl $9f, _fk_ls_cont\n"
	"  pushl 32(%esp)\n  pushl 32(%esp)\n  pushl 32(%esp)\n" // a2, a1, fmt
	"  fldpi\n"
	"  movl %esp, _fk_ls_esp0\n"
	"  movl $0x11111111, %eax\n  movl $0x22222222, %ecx\n  movl $0x33333333, %edx\n  movl $0x44444444, %ebx\n"
	"  movl $0x55555555, %esi\n  movl $0x66666666, %edi\n  movl $0x77777777, %ebp\n"
	"  stc\n"
	"  jmp *_fk_ls_target\n"
	"9:\n"
	"  setc _fk_ls_cf\n"
	"  movl %esp, _fk_ls_esp1\n"
	"  movl %eax, _fk_ls_r\n  movl %ecx, _fk_ls_r+4\n  movl %edx, _fk_ls_r+8\n  movl %ebx, _fk_ls_r+12\n"
	"  movl %esi, _fk_ls_r+16\n  movl %edi, _fk_ls_r+20\n  movl %ebp, _fk_ls_r+24\n"
	"  fstpl _fk_ls_pi\n"
	"  addl $12, %esp\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n"
	"  movl $1, %eax\n  ret\n");
// 0.2.0-preview7 (review finding MIN-11): the thunks' contract with a FULL x87 stack. call_cost_deep enters a cost store site
// with 7 marker values under the stored value (8 live registers, the most the game could have there), call_eval_deep the
// Evaluate read with 8 live markers, call_site_deep a print site with 8 x87 markers and xmm0-7 markers. Afterwards the
// markers are stored as 80-bit values (fk_deep_out) and compared with the same markers stored without any call (deep_ref);
// fk_cc_sw1 is the status word right after the call (stack fault / invalid bits must be clear).
extern "C" {
volatile float fk_deep_m7 = 1234.5f;
uint8_t fk_deep_out[8][10], fk_deep_ref[8][10];
volatile uint16_t fk_deep_sw_end, fk_deep_cw;
uint32_t fk_xmm_in[32], fk_xmm_out[32];
void call_cost_deep(uintptr_t site, uintptr_t members, float value);
void call_dh_exit_deep(uintptr_t victim, uintptr_t members, uintptr_t args, uint32_t before_bits, uint32_t dmg_bits); // build 8 (B6)
uint32_t fk_dx_victim, fk_dx_before, fk_dx_dmg;
uint32_t call_eval_deep(uintptr_t *cell);
uint32_t call_site_deep(uint32_t site, uint32_t fmt, uint32_t a1, uint32_t a2);
void deep_ref();
}
asm(".text\n"
	// the markers (ST7 .. ST0 after loading): 1, pi, log2(e), log2(10), log10(2), ln(2), 0, 1234.5
	// build 8 (review B6): the DecreaseHealth exit site 0x696203 alone, entered as the game does (its prologue rebuilt here:
	// push ebp; lea ebp,[esp-0x70]; sub esp,0x90; push ebx; push esi; push edi) with 7 live x87 markers; the exit's own
	// 'pop edi; pop esi; pop ebx; add ebp,0x70; leave; ret' returns right after the 'call 1f'
	".globl _call_dh_exit_deep\n_call_dh_exit_deep:\n"
	"  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  movl 20(%esp), %eax\n  movl %eax, _fk_dx_victim\n"
	"  movl 24(%esp), %esi\n  movl 28(%esp), %ebx\n"
	"  movl 32(%esp), %eax\n  movl %eax, _fk_dx_before\n  movl 36(%esp), %eax\n  movl %eax, _fk_dx_dmg\n"
	"  fnstcw _fk_deep_cw\n  fnclex\n"
	"  fld1\n  fldpi\n  fldl2e\n  fldl2t\n  fldlg2\n  fldln2\n  flds _fk_deep_m7\n" // 7 markers
	"  movl %esp, _fk_cc_esp0\n"
	"  call 1f\n"
	"  movl %esp, _fk_cc_esp1\n"
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw1\n"
	"  fstpt _fk_deep_out+70\n  fstpt _fk_deep_out+50\n  fstpt _fk_deep_out+40\n  fstpt _fk_deep_out+30\n"
	"  fstpt _fk_deep_out+20\n  fstpt _fk_deep_out+10\n  fstpt _fk_deep_out\n"
	"  fnstsw %ax\n  movw %ax, _fk_deep_sw_end\n"
	"  fninit\n  fldcw _fk_deep_cw\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n  ret\n"
	"1:\n"
	"  pushl %ebp\n  leal -0x70(%esp), %ebp\n  subl $0x90, %esp\n"
	"  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  movl _fk_dx_victim, %eax\n  movl %eax, 0x50(%ebp)\n"
	"  movl _fk_dx_before, %eax\n  movl %eax, -0x1c(%ebp)\n"
	"  movl _fk_dx_dmg, %eax\n  movl %eax, -0x20(%ebp)\n"
	"  movl $0x00696203, %eax\n  jmp *%eax\n"
	".globl _deep_ref\n_deep_ref:\n"
	"  fld1\n  fldpi\n  fldl2e\n  fldl2t\n  fldlg2\n  fldln2\n  fldz\n  flds _fk_deep_m7\n"
	"  fstpt _fk_deep_ref+70\n  fstpt _fk_deep_ref+60\n  fstpt _fk_deep_ref+50\n  fstpt _fk_deep_ref+40\n"
	"  fstpt _fk_deep_ref+30\n  fstpt _fk_deep_ref+20\n  fstpt _fk_deep_ref+10\n  fstpt _fk_deep_ref\n"
	"  ret\n"
	".globl _call_cost_deep\n_call_cost_deep:\n"
	"  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  fnstcw _fk_deep_cw\n  fnclex\n"
	"  fld1\n  fldpi\n  fldl2e\n  fldl2t\n  fldlg2\n  fldln2\n  flds _fk_deep_m7\n" // 7 markers (no fldz here)
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw0\n" // TOP with the 7 markers: the same again after the store popped the value
	"  movl 24(%esp), %ecx\n  movl %ecx, %edi\n"
	"  movl $0x22222222, %edx\n  movl $0x33333333, %esi\n  movl $0x44444444, %ebx\n  movl $0x55555555, %ebp\n"
	"  flds 28(%esp)\n" // the value: 8 live registers
	"  movl 20(%esp), %eax\n"
	"  movl %esp, _fk_cc_esp0\n"
	"  pushl _fk_cc_fl_in\n  popfl\n" // CF (as 'stc' before) plus the EFLAGS pattern fk_cc_fl_in
	"  call *%eax\n"
	"  pushfl\n  popl _fk_cc_fl_out\n" // neither changes a flag
	"  setc _fk_cc_cf\n"
	"  movl %esp, _fk_cc_esp1\n  movl %eax, _fk_cc_eax\n  movl %ecx, _fk_cc_ecx\n  movl %edx, _fk_cc_edx\n"
	"  movl %esi, _fk_cc_esi\n  movl %edi, _fk_cc_edi\n  movl %ebx, _fk_cc_ebx\n  movl %ebp, _fk_cc_ebp\n"
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw1\n"
	"  fstpt _fk_deep_out+70\n  fstpt _fk_deep_out+50\n  fstpt _fk_deep_out+40\n  fstpt _fk_deep_out+30\n" // same slots as deep_ref (6 = its 0)
	"  fstpt _fk_deep_out+20\n  fstpt _fk_deep_out+10\n  fstpt _fk_deep_out\n"
	"  fnstsw %ax\n  movw %ax, _fk_deep_sw_end\n"
	"  fninit\n  fldcw _fk_deep_cw\n" // whatever happened: an empty x87 stack and the host's control word again
	"  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n  ret\n"
	".globl _call_eval_deep\n_call_eval_deep:\n"
	"  pushl %edi\n  pushl %ebx\n"
	"  fnstcw _fk_deep_cw\n  fnclex\n"
	"  fld1\n  fldpi\n  fldl2e\n  fldl2t\n  fldlg2\n  fldln2\n  fldz\n  flds _fk_deep_m7\n" // 8 live registers
	"  movl 12(%esp), %edi\n"
	"  movl $0x11111111, %ecx\n  movl $0x22222222, %edx\n"
	"  movl $0x00726214, %eax\n  call *%eax\n"
	"  movl %eax, %ebx\n"
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw1\n"
	"  fstpt _fk_deep_out+70\n  fstpt _fk_deep_out+60\n  fstpt _fk_deep_out+50\n  fstpt _fk_deep_out+40\n"
	"  fstpt _fk_deep_out+30\n  fstpt _fk_deep_out+20\n  fstpt _fk_deep_out+10\n  fstpt _fk_deep_out\n"
	"  fnstsw %ax\n  movw %ax, _fk_deep_sw_end\n"
	"  fninit\n  fldcw _fk_deep_cw\n"
	"  movl %ebx, %eax\n"
	"  cmpl $0x11111111, %ecx\n  jne 5f\n  cmpl $0x22222222, %edx\n  jne 5f\n"
	"  popl %ebx\n  popl %edi\n  ret\n"
	"5:\n  movl $0xBAD0BAD0, %eax\n  popl %ebx\n  popl %edi\n  ret\n"
	".globl _call_site_deep\n_call_site_deep:\n"
	"  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
	"  movl 20(%esp), %eax\n  movl %eax, _fk_ls_target\n"
	"  movl $8f, _fk_ls_cont\n"
	"  pushl 32(%esp)\n  pushl 32(%esp)\n  pushl 32(%esp)\n" // a2, a1, fmt
	"  fnstcw _fk_deep_cw\n  fnclex\n"
	"  fld1\n  fldpi\n  fldl2e\n  fldl2t\n  fldlg2\n  fldln2\n  fldz\n  flds _fk_deep_m7\n"
	"  movups _fk_xmm_in, %xmm0\n  movups _fk_xmm_in+16, %xmm1\n  movups _fk_xmm_in+32, %xmm2\n  movups _fk_xmm_in+48, %xmm3\n"
	"  movups _fk_xmm_in+64, %xmm4\n  movups _fk_xmm_in+80, %xmm5\n  movups _fk_xmm_in+96, %xmm6\n  movups _fk_xmm_in+112, %xmm7\n"
	"  movl %esp, _fk_ls_esp0\n"
	"  movl $0x11111111, %eax\n  movl $0x22222222, %ecx\n  movl $0x33333333, %edx\n  movl $0x44444444, %ebx\n"
	"  movl $0x55555555, %esi\n  movl $0x66666666, %edi\n  movl $0x77777777, %ebp\n"
	"  stc\n"
	"  jmp *_fk_ls_target\n"
	"8:\n"
	"  setc _fk_ls_cf\n"
	"  movl %esp, _fk_ls_esp1\n"
	"  movl %eax, _fk_ls_r\n  movl %ecx, _fk_ls_r+4\n  movl %edx, _fk_ls_r+8\n  movl %ebx, _fk_ls_r+12\n"
	"  movl %esi, _fk_ls_r+16\n  movl %edi, _fk_ls_r+20\n  movl %ebp, _fk_ls_r+24\n"
	"  movups %xmm0, _fk_xmm_out\n  movups %xmm1, _fk_xmm_out+16\n  movups %xmm2, _fk_xmm_out+32\n  movups %xmm3, _fk_xmm_out+48\n"
	"  movups %xmm4, _fk_xmm_out+64\n  movups %xmm5, _fk_xmm_out+80\n  movups %xmm6, _fk_xmm_out+96\n  movups %xmm7, _fk_xmm_out+112\n"
	"  fnstsw %ax\n  movw %ax, _fk_cc_sw1\n"
	"  fstpt _fk_deep_out+70\n  fstpt _fk_deep_out+60\n  fstpt _fk_deep_out+50\n  fstpt _fk_deep_out+40\n"
	"  fstpt _fk_deep_out+30\n  fstpt _fk_deep_out+20\n  fstpt _fk_deep_out+10\n  fstpt _fk_deep_out\n"
	"  fnstsw %ax\n  movw %ax, _fk_deep_sw_end\n"
	"  fninit\n  fldcw _fk_deep_cw\n"
	"  addl $12, %esp\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n"
	"  movl $1, %eax\n  ret\n");
// the markers came back bit-exactly (n = 7 for the cost stores: no 0 among them; 8 otherwise) and the call raised no stack
// fault / invalid operation (status word bits 6 SF and 0 IE; the helpers clear them before loading)
static bool deep_ok(int n)
{
	deep_ref();
	bool same;
	if (n == 8)
		same = memcmp(fk_deep_out, fk_deep_ref, 80) == 0;
	else // cost stores: 1, pi, l2e, l2t, lg2, ln2, 1234.5 (the reference has the 0 in slot 6)
		same = memcmp(fk_deep_out, fk_deep_ref, 60) == 0 && memcmp(fk_deep_out[7], fk_deep_ref[7], 10) == 0;
	return same && (fk_cc_sw1 & 0x41) == 0;
}
static void xmm_markers() { for (int i = 0; i < 32; ++i) fk_xmm_in[i] = 0xA5000000u + (uint32_t)i * 0x01010101u; memset(fk_xmm_out, 0, sizeof(fk_xmm_out)); }
static bool xmm_ok() { return memcmp(fk_xmm_in, fk_xmm_out, sizeof(fk_xmm_in)) == 0; }

static bool ls_regs_ok()
{
	return fk_ls_esp0 == fk_ls_esp1 && fk_ls_cf == 1 && fk_ls_r[0] == 0x11111111 && fk_ls_r[1] == 0x22222222 && fk_ls_r[2] == 0x33333333 &&
		fk_ls_r[3] == 0x44444444 && fk_ls_r[4] == 0x55555555 && fk_ls_r[5] == 0x66666666 && fk_ls_r[6] == 0x77777777 && fk_ls_pi == 3.14159265358979323846;
}
// a print site as the game has it: '68 <fmt>' right before the site, 'E8 rel32 -> 0x48D561' at the site, then 'jmp [fk_ls_cont]'
// back into call_site (which pushes the arguments itself)
static void put_print_site(uintptr_t site, uint32_t fmt)
{
	at<uint8_t>(site - 5) = 0x68; at<uint32_t>(site - 4) = fmt;
	at<uint8_t>(site) = 0xE8; at<int32_t>(site + 1) = (int32_t)(0x0048D561 - (site + 5));
	at<uint8_t>(site + 5) = 0xFF; at<uint8_t>(site + 6) = 0x25; at<uint32_t>(site + 7) = (uint32_t)(uintptr_t)&fk_ls_cont;
}
static std::string newest_probe(const char *name)
{
	WIN32_FIND_DATAA fd;
	std::string best;
	HANDLE h = FindFirstFileA((std::string("watchmen_menu_reports\\probes\\") + name + "_*.log").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return std::string();
	do { if (best.empty() || strcmp(fd.cFileName, best.c_str()) > 0) best = fd.cFileName; } while (FindNextFileA(h, &fd));
	FindClose(h);
	const std::vector<uint8_t> d = read_file(("watchmen_menu_reports\\probes\\" + best).c_str());
	return std::string(d.begin(), d.end());
}
static DWORD WINAPI ls_thread(LPVOID)
{
	call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"thr", (uint32_t)(uintptr_t)"x");
	return 0;
}
static void put_sig(const game::Signature &s) { put(s.va, s.bytes, 16); }
static void put_jmp(uintptr_t a, void (*target)())
{
	at<uint8_t>(a) = 0xE9;
	at<int32_t>(a + 1) = (int32_t)(reinterpret_cast<uintptr_t>(target) - (a + 5));
}
static bool code_is(uintptr_t a, const uint8_t *b, size_t n) { return memcmp(reinterpret_cast<void *>(a), b, n) == 0; }
static uintptr_t rel_target(uintptr_t a) { return a + 5 + at<int32_t>(a + 1); }
static void poke_ro(uintptr_t a, uint32_t v) // write a dword on a read-only page (fake 'another mod' slot owner)
{
	DWORD old = 0, dummy = 0;
	VirtualProtect(reinterpret_cast<void *>(a), 4, PAGE_READWRITE, &old);
	at<uint32_t>(a) = v;
	VirtualProtect(reinterpret_cast<void *>(a), 4, old, &dummy);
}

static bool setup_fake_code()
{
	// write first (the .bss pages are read/write), then protect like .text / .rdata
	put_sig(game::kSigArchiveLookup);
	put_sig(game::kSigFileBufferCtor);
	put_jmp(0x00991850, &fake_ehp);
	put_sig(game::kSigVbReadStream);
	put_jmp(0x00454226, &fake_vb_tail);
	put_sig(game::kSigSetAggressive);
	at<uint8_t>(0x00677F4F) = 0xC0; // completes 'xor eax,eax'
	put_jmp(0x00677F50, &fake_sa_tail);
	put_sig(game::kSigSetAIState);
	at<uint8_t>(0x00852A38) = 0x1C; at<uint8_t>(0x00852A39) = 0x00; // completes 'cmp dword [esi+0x1C],0'
	put_jmp(0x00852A3A, &fake_ai_tail);
	put_sig(game::kSigEvalRead);
	at<uint8_t>(0x00726224) = 0xC3; // 'cmp eax,1' path -> return
	at<uint8_t>(0x007264A2) = 0xC3; // 'je' target -> return
	at<uint8_t>(0x0054306D) = 0xC2; at<uint8_t>(0x0054306E) = 0x04; at<uint8_t>(0x0054306F) = 0x00; // ret 4
	at<uint32_t>(0x00A35F44) = 0x0054306D;
	at<uint32_t>(0x009ED248) = 0x00454216;
	// v0.1.3 rage / charge sites
	put_sig(game::kSigAddRage);
	put_jmp(0x00691149, &fake_rage_tail);
	put_sig(game::kSigAddElec);
	at<uint8_t>(0x0069128C) = 0x0C; // completes 'mov eax,[ebp+0xC]'
	put_jmp(0x0069128D, &fake_elec_tail);
	put_sig(game::kSigCostGrenade1); at<uint8_t>(game::kCostGrenade1 + 6) = 0xC3; // 'ret' right after each store
	put_sig(game::kSigCostGrenade2); at<uint8_t>(game::kCostGrenade2 + 6) = 0xC3;
	put_sig(game::kSigCostArmour1); at<uint8_t>(game::kCostArmour1 + 6) = 0xC3;
	put_sig(game::kSigCostArmour2); at<uint8_t>(game::kCostArmour2 + 6) = 0xC3;
	// v0.2 sites: DecreaseHealth (real prologue + fake body, real exit bytes), physics accumulate, checkpoint load
	// stores, restore_checkpoint, GetWorldOrient (+ its matrix helper), the two teleport commands, SendByHash (real
	// bytes, its inner call goes to the recorder), SceneNode::Update and its vtable slot, the meter base 1.4
	put_sig(game::kSigDecreaseHealth); put_jmp(0x00695642, &fake_dh_tail);
	put_sig(game::kSigDhExit); at<uint8_t>(0x0069620A) = 0xC3;
	put_sig(game::kSigPhysAccumulate);
	put_sig(game::kSigLoadScene); put(0x0078DD4F, game::kLoadSceneTail, sizeof(game::kLoadSceneTail));
	put_sig(game::kSigRestoreCp);
	{
		static const uint8_t go[19] = { 0xFF, 0x74, 0x24, 0x04, 0x83, 0xC1, 0x58, 0xE8, 0xC6, 0x0B, 0xFA, 0xFF, 0x8B, 0x44, 0x24, 0x04, 0xC2, 0x04, 0x00 };
		put(0x00481E33, go, sizeof(go));
		put_jmp(0x00422A05, &fake_q);
		static const uint8_t sb[31] = { 0x8B, 0x44, 0x24, 0x04, 0x3B, 0x05, 0x34, 0x2E, 0xA2, 0x00, 0x74, 0x10, 0x6A, 0x00, 0xFF, 0x74, 0x24, 0x0C,
			0x50, 0x51, 0x8B, 0x49, 0x04, 0xE8, 0x00, 0x00, 0x00, 0x00, 0xC2, 0x08, 0x00 };
		put(0x004F99A4, sb, sizeof(sb));
		at<uint8_t>(0x004F99BB) = 0xE8; at<int32_t>(0x004F99BC) = (int32_t)(reinterpret_cast<uintptr_t>(&fake_sbh) - 0x004F99C0);
		at<uint32_t>(0x00A22E34) = 0xFFFFFFFF; // the "no hash" value SendByHash compares with
	}
	put_sig(game::kSigCrTeleport);
	put_sig(game::kSigAbilityUnlocked);
	put_sig(game::kSigPcTeleport);
	put_jmp(0x00496294, &fake_update);
	// preview5: the four never-attack sites and give_damage
	put_sig(game::kSigReqAttack); at<uint8_t>(0x006E5CB7) = 0x40; at<uint8_t>(0x006E5CB8) = 0x10; put_jmp(0x006E5CB9, &fake_na_d_tail);
	put_sig(game::kSigMayAttack); at<uint8_t>(0x00600256) = 0x59; at<uint8_t>(0x00600257) = 0x34; put_jmp(0x00600258, &fake_na_a_tail);
	put_sig(game::kSigExecuteAttack); at<uint8_t>(0x0068B361) = 0x77; at<uint8_t>(0x0068B362) = 0x10; put_jmp(0x0068B363, &fake_na_c_tail);
	{
		static const uint8_t dc[39] = { 0xa1, 0x9c, 0x2d, 0xe1, 0x00, 0x8b, 0x40, 0x10, 0x83, 0xb8, 0x98, 0x01, 0x00, 0x00, 0x00, 0x75, 0x15, 0x8b, 0x4c, 0x24,
			0x08, 0xd9, 0x01, 0xd9, 0x98, 0x54, 0x02, 0x00, 0x00, 0x8b, 0x49, 0x04, 0x89, 0x88, 0x58, 0x02, 0x00, 0x00, 0xc3 };
		put(0x0068FE34, dc, sizeof(dc)); // the real body of CharacterRoot.command_delayed_counter_attack
	}
	put_sig(game::kSigGiveDamage); put_jmp(0x00691B20, &fake_gd_tail);
	for (const game::Signature &sg : game::kSigCam) put_sig(sg); // 0.2.0-preview6 camera setters (only their signatures: the calls go to recorders)
	// 0.2.0-preview6 overlays group: world overlays / statistics / engine-log signatures, the empty stub (ret at 0x48D561) and
	// three compiled-out print sites with their formats: a message site, a math check, a message site whose rel32 crosses a line
	for (const game::Signature &sg : game::kSigOvWorld) put_sig(sg);
	for (const game::Signature &sg : game::kSigOvStats) put_sig(sg);
	put_sig(game::kSigLogStub);
	// 0.2.0-preview6 physics group: StateDead countdown (PR1-3) and command_character_deactivate (DA), the real 16-byte signatures
	put_sig(game::kSigDeadRest); put_sig(game::kSigDeadLod); put_sig(game::kSigDeadUber); put_sig(game::kSigCharDeactivate);
	// 0.2.0-preview17: CharacterRootLogic.command_sweep_target_detected, the 16 signature bytes + the 5 that complete 'mov edx,[0xE12D9C]'
	put_sig(game::kSigSweepTarget);
	{
		static const uint8_t rest[5] = { 0x15, 0x9C, 0x2D, 0xE1, 0x00 };
		put(0x006879FD, rest, 5);
	}
	put_jmp(0x00687A02, &fake_sweep_tail);
	// 0.2.0-preview18: command_get_model, the 16 signature bytes + 0x10 (completes 'sub esp,0x10'), then the stand-in
	put_sig(game::kSigGetModel);
	at<uint8_t>(0x0066CA25) = 0x10;
	put_jmp(0x0066CA26, &fake_gm_tail);
	// 0.2.0-preview19: the outfit-copy call site in command_set_override_model (16 signature bytes, the call to 0x4B5FF7 among them)
	put_sig(game::kSigOutfitCall);
	put_jmp(game::kOutfitCopy, &fake_of_copy);
	put_print_site(0x0045081B, 0x009EBD84);
	put_print_site(0x0044C064, 0x009E5B3C);
	put_print_site(0x00444CFD, 0x009EAE90);
	strcpy(reinterpret_cast<char *>(0x009EBD84), "[MediaStream] Allocating stream %s type %s\n");
	strcpy(reinterpret_cast<char *>(0x009E5B3C), "Invalid Sqrt argument");
	strcpy(reinterpret_cast<char *>(0x009EAE90), "[WorkQueueScheduler]All threads has exited");
	at<uint32_t>(0x009FD310) = 0x00496294;
	at<float>(0x00A5ED34) = 1.4f;
	// 0.2.0-preview2 profile: the 15 feature signatures, the ListType vtable slot 24, a working op dispatcher at 0x504E0D
	for (const game::Signature &sg : game::kSigProfile) put_sig(sg);
	at<uint8_t>(0x00504E1D) = 0x04; at<uint8_t>(0x00504E1E) = 0x00; at<uint8_t>(0x00504E1F) = 0x00; // rest of 'ja rel32' (never taken)
	put_jmp(0x00504E20, &fake_listop_tail);
	at<uint8_t>(0x0050528A) = 0xCC;
	at<uint32_t>(0x00A24C94 + 0x60) = 0x00504E0D;
	return protect(0x00695000, 0x00697000, PAGE_EXECUTE_READ) && protect(0x004F4000, 0x004FA000, PAGE_EXECUTE_READ) &&
		protect(0x0078D000, 0x0078E000, PAGE_EXECUTE_READ) && protect(0x0074F000, 0x00750000, PAGE_EXECUTE_READ) &&
		protect(0x00481000, 0x00482000, PAGE_EXECUTE_READ) && protect(0x00422000, 0x00423000, PAGE_EXECUTE_READ) &&
		protect(0x0068F000, 0x00690000, PAGE_EXECUTE_READ) && protect(0x007F4000, 0x007F5000, PAGE_EXECUTE_READ) &&
		protect(0x00496000, 0x00497000, PAGE_EXECUTE_READ) && protect(0x009FD000, 0x009FE000, PAGE_READONLY) &&
		protect(0x00504000, 0x00506000, PAGE_EXECUTE_READ) && protect(0x00A24000, 0x00A25000, PAGE_READONLY) &&
		protect(0x00691000, 0x00692000, PAGE_EXECUTE_READ) && protect(0x006A6000, 0x006A8000, PAGE_EXECUTE_READ) && protect(0x0043F000, 0x00442000, PAGE_EXECUTE_READ) && protect(0x00454000, 0x00455000, PAGE_EXECUTE_READ) &&
		protect(0x00543000, 0x00544000, PAGE_EXECUTE_READ) && protect(0x00677000, 0x00679000, PAGE_EXECUTE_READ) &&
		protect(0x00726000, 0x00727000, PAGE_EXECUTE_READ) && protect(0x00852000, 0x00853000, PAGE_EXECUTE_READ) &&
		protect(0x00991000, 0x00992000, PAGE_EXECUTE_READ) && protect(0x009ED000, 0x009EE000, PAGE_READONLY) &&
		protect(0x006E5000, 0x006E6000, PAGE_EXECUTE_READ) && protect(0x00600000, 0x00601000, PAGE_EXECUTE_READ) &&
		protect(0x0068B000, 0x0068C000, PAGE_EXECUTE_READ) && protect(0x00687000, 0x00688000, PAGE_EXECUTE_READ) && // build 17: sweep guard site
		protect(0x0066C000, 0x0066D000, PAGE_EXECUTE_READ) && // 0.2.0-preview18: command_get_model
		protect(0x0069C000, 0x0069D000, PAGE_EXECUTE_READ) && protect(0x004B5000, 0x004B6000, PAGE_EXECUTE_READ) && // 0.2.0-preview19: outfit call
		protect(0x00510000, 0x00511000, PAGE_EXECUTE_READ) && // 0.2.0-preview21: Entity_SetPropertyByHash stand-in (physics test)
		protect(0x0047E000, 0x0047F000, PAGE_EXECUTE_READ) && protect(0x00483000, 0x00484000, PAGE_EXECUTE_READ) &&
		protect(0x004A1000, 0x004A2000, PAGE_EXECUTE_READ) && protect(0x0049E000, 0x0049F000, PAGE_EXECUTE_READ) &&
		protect(0x0048F000, 0x00490000, PAGE_EXECUTE_READ) &&
		protect(0x00A35000, 0x00A36000, PAGE_READONLY) &&
		// 0.2.0-preview6 overlays group
		protect(0x0042B000, 0x0042C000, PAGE_EXECUTE_READ) && protect(0x0047B000, 0x0047C000, PAGE_EXECUTE_READ) &&
		protect(0x0048D000, 0x0048E000, PAGE_EXECUTE_READ) && protect(0x00490000, 0x00491000, PAGE_EXECUTE_READ) &&
		protect(0x004B2000, 0x004B3000, PAGE_EXECUTE_READ) && protect(0x00560000, 0x00561000, PAGE_EXECUTE_READ) &&
		protect(0x00563000, 0x00564000, PAGE_EXECUTE_READ) && protect(0x00565000, 0x00566000, PAGE_EXECUTE_READ) &&
		protect(0x00444000, 0x00445000, PAGE_EXECUTE_READ) && protect(0x0044C000, 0x0044D000, PAGE_EXECUTE_READ) &&
		protect(0x00450000, 0x00451000, PAGE_EXECUTE_READ) &&
		protect(0x006BB000, 0x006BC000, PAGE_EXECUTE_READ); // 0.2.0-preview6 physics group (0x68F000 is protected above)
}
#include "host_phys_fakes.inc" // 0.2.0-preview6 physics group: the fake PhysXCore module and objects
#include "host_ai_fakes.inc"   // 0.2.0-preview6 ai_heroes group: fake code at the react gate, the three stats sinks, StructType_New / _Destroy
#include "host_misc_fakes.inc" // 0.2.0-preview6 misc group: the sound and keyboard signatures

// fake vertex buffer contents: 'verts' x 'stride' bytes of filler, the UV word at +24 from 'uv'
static std::vector<uint8_t> vb_bytes(const uint8_t (*uv)[4], uint32_t verts, uint32_t stride)
{
	std::vector<uint8_t> v(verts * stride);
	for (uint32_t i = 0; i < v.size(); ++i) v[i] = (uint8_t)(i * 7 + 3);
	for (uint32_t k = 0; k < verts && stride >= 28; ++k) memcpy(&v[k * stride + 24], uv[k % 72], 4);
	return v;
}
static uintptr_t make_vb(uint16_t stride, uint32_t count, uint32_t format)
{
	uintptr_t vb = heap(0x60);
	at<uint16_t>(vb + 8) = stride; at<uint32_t>(vb + 0xC) = 0x1234; at<uint32_t>(vb + 0x24) = count; at<uint32_t>(vb + 0x28) = format;
	at<uint32_t>(vb + 0x30) = 0x12345678;
	return vb;
}
struct VbCall { std::vector<uint8_t> sys, locked; bool esp_ok; };
static VbCall call_vb(VbRead_t fn, uintptr_t vb, const std::vector<uint8_t> &src, bool with_locked)
{
	VbCall r;
	*fk_vb_src = src;
	std::vector<uint8_t> locked(src.size(), 0xCD);
	uint32_t staging[2] = { with_locked ? (uint32_t)(uintptr_t)locked.data() : 0u, 0u };
	volatile uint32_t e0, e1;
	asm volatile("mov %%esp, %0" : "=r"(e0));
	fn((void *)vb, (void *)0x5157, staging);
	asm volatile("mov %%esp, %0" : "=r"(e1));
	r.esp_ok = e0 == e1;
	r.sys.assign((uint8_t *)(uintptr_t)staging[1], (uint8_t *)(uintptr_t)staging[1] + src.size());
	if (with_locked) r.locked = locked;
	return r;
}
struct VbThreadArg { VbRead_t fn; uintptr_t vb; std::vector<uint8_t> src; VbCall out; };
static DWORD WINAPI vb_thread(LPVOID p) { VbThreadArg *a = (VbThreadArg *)p; a->out = call_vb(a->fn, a->vb, a->src, true); return 0; }

static void *call_ctor(const char *path, uint32_t flags, bool &esp_ok)
{
	static uint8_t obj[0x60];
	fk_ctor_path = 0;
	volatile uint32_t e0, e1;
	asm volatile("mov %%esp, %0" : "=r"(e0));
	void *r = ((Ctor_t)game::kFileBufferCtor)(obj, path, flags, 1);
	asm volatile("mov %%esp, %0" : "=r"(e1));
	esp_ok = e0 == e1 && r == obj && fk_ctor_this == (uint32_t)(uintptr_t)obj && fk_ctor_eax == 0x009BD401 && fk_ctor_ret == 0x00440E4F &&
		fk_ctor_flags == flags;
	return reinterpret_cast<void *>(fk_ctor_path);
}

// 0.2.0-preview7: thread-safe variant (no static object, no shared fk_ctor_* reads): the fake __EH_prolog also stores the path it
// was given at obj+0x20 and the flags at obj+0x24
static const char *call_ctor_ts(uint8_t *obj, const char *path, uint32_t flags)
{
	*reinterpret_cast<volatile uint32_t *>(obj + 0x20) = 0;
	void *r = ((Ctor_t)game::kFileBufferCtor)(obj, path, flags, 1);
	if (r != obj || *reinterpret_cast<volatile uint32_t *>(obj + 0x24) != flags)
		return nullptr;
	return reinterpret_cast<const char *>((uintptr_t)*reinterpret_cast<volatile uint32_t *>(obj + 0x20));
}

static std::string g_fixture_now;
static bool use_fixture(const char *name)
{
	if (!g_fixture_now.empty() && !MoveFileA("watchmen_menu_data", g_fixture_now.c_str()))
	{
		printf("  cannot rename watchmen_menu_data back to %s (%lu)\n", g_fixture_now.c_str(), GetLastError());
		return false;
	}
	g_fixture_now.clear();
	if (!name) return true;
	if (!MoveFileA(name, "watchmen_menu_data"))
	{
		printf("  cannot rename %s to watchmen_menu_data (%lu)\n", name, GetLastError());
		return false;
	}
	g_fixture_now = name;
	return true;
}


// =====================================================================================================
// v0.1.3 skin check fixtures: native objects ([obj+4] = type, type +0x30 = parent native type, +0x34 = script
// class), textures with sheets, ModelRes mesh records, Character visuals with a per-mesh sheet table
// =====================================================================================================
static uintptr_t cstr_dup(const char *s) { const size_t n = strlen(s) + 1; uintptr_t p = heap(n); memcpy(reinterpret_cast<void *>(p), s, n); return p; }
static uintptr_t make_ntype(uintptr_t parent) { uintptr_t t = heap(0x80); at<uint32_t>(t + 0x30) = (uint32_t)parent; return t; }
static uintptr_t make_native(uintptr_t ntype, uintptr_t script_class, size_t size, size_t members)
{
	uintptr_t ct = heap(0x80);
	at<uint32_t>(ct + 0x30) = (uint32_t)ntype;
	at<uint32_t>(ct + 0x34) = (uint32_t)script_class;
	uintptr_t e = heap(size);
	at<uint32_t>(e + 4) = (uint32_t)ct;
	if (members) at<uint32_t>(e + 0x10) = (uint32_t)heap(members);
	return e;
}
static uintptr_t make_res(const char *path) { uintptr_t r = heap(0x80); at<uint32_t>(r + 0x40) = (uint32_t)cstr_dup(path); return r; }
struct FakeSheetDef { const char *name; uint64_t id; const char *diffuse; };
struct FakeTex { uintptr_t tex; std::vector<uintptr_t> sheets; };
// v0.1.4: the real Texture layout (read from code): [tex] = vtable 0xA34DEC, +0x40 path, sheet container at +0xB0 with
// storage +0xC0 (-> +4 sheet array) and count +0xC4. old_layout = what the v0.1.3 fixture (and the v0.1.3 reader)
// assumed: list at +0x10 / +0x14 and no vtable.
static FakeTex make_texture(uintptr_t nt_sheet, const char *path, const std::vector<FakeSheetDef> &defs, bool old_layout = false)
{
	FakeTex t;
	t.tex = heap(0x100);
	at<uint32_t>(t.tex + 0x40) = (uint32_t)cstr_dup(path);
	uintptr_t arr = heap(4 * defs.size() + 4), storage = heap(16);
	at<uint32_t>(storage + 4) = (uint32_t)arr;
	if (old_layout)
	{
		at<uint32_t>(t.tex + 0x10) = (uint32_t)storage;
		at<uint32_t>(t.tex + 0x14) = (uint32_t)defs.size() | 0x1000000;
	}
	else
	{
		at<uint32_t>(t.tex) = 0x00A34DEC;
		at<uint32_t>(t.tex + 0xC0) = (uint32_t)storage;
		at<uint32_t>(t.tex + 0xC4) = (uint32_t)defs.size() | 0x1000000; // flag bits above the count must be masked
	}
	for (size_t i = 0; i < defs.size(); ++i)
	{
		uintptr_t s = make_native(nt_sheet, 0, 0x200, 0);
		at<uint32_t>(s + 0x20) = (uint32_t)cstr_dup(defs[i].name);
		at<uint32_t>(s + 0x48) = (uint32_t)defs[i].id; at<uint32_t>(s + 0x4C) = (uint32_t)(defs[i].id >> 32);
		at<uint32_t>(s + 0x64) = (uint32_t)t.tex;
		if (defs[i].diffuse) at<uint32_t>(s + 0x190) = (uint32_t)make_res(defs[i].diffuse);
		at<uint32_t>(arr + 4 * i) = (uint32_t)s;
		t.sheets.push_back(s);
	}
	return t;
}
// ModelRes with one part, one LOD; mesh i wears texture mesh_tex[i]. Mesh render id (what 0x4A2F81 compares with a
// render instance's +0x0C): mesh record +0x14, or with alt_id +0x14 = 0 and +0x10 = id | 1 (the engine masks & ~3)
static uintptr_t make_modelres(const std::vector<const char *> &mesh_tex, bool alt_id = false)
{
	const size_t n = mesh_tex.size();
	uintptr_t mr = heap(0x100), handles = heap(8 * n + 8), data = heap(0x100), lods = heap(0x20), meshes = heap(0x2C * n + 4);
	for (size_t i = 0; i < n; ++i)
	{
		at<uint32_t>(handles + 8 * i) = (uint32_t)make_res(mesh_tex[i]);
		uintptr_t il = heap(8); at<uint32_t>(il) = (uint32_t)i;
		at<uint32_t>(meshes + 0x2C * i + 0x18) = (uint32_t)il; at<uint32_t>(meshes + 0x2C * i + 0x1C) = 1;
		const uintptr_t id = heap(0x10);
		if (alt_id) at<uint32_t>(meshes + 0x2C * i + 0x10) = (uint32_t)id | 1; else at<uint32_t>(meshes + 0x2C * i + 0x14) = (uint32_t)id;
	}
	at<uint32_t>(lods + 0) = (uint32_t)meshes; at<uint32_t>(lods + 4) = (uint32_t)n;
	at<uint32_t>(data + 0x34) = (uint32_t)lods;
	at<uint32_t>(mr + 0x90) = (uint32_t)handles; at<uint32_t>(mr + 0xA8) = (uint32_t)data;
	at<uint32_t>(mr + 0xAC) = 1; at<int32_t>(mr + 0xB4) = 0;
	return mr;
}
static void set_names(uintptr_t c, const std::vector<const char *> &names)
{
	uintptr_t arr = heap(4 * names.size() + 4), storage = heap(16);
	for (size_t i = 0; i < names.size(); ++i) at<uint32_t>(arr + 4 * i) = (uint32_t)cstr_dup(names[i]);
	at<uint32_t>(storage + 4) = (uint32_t)arr;
	at<uint32_t>(c + 0x19C) = (uint32_t)storage; at<uint32_t>(c + 0x1A0) = (uint32_t)names.size() | 0x4000000;
}
static uintptr_t make_character(uintptr_t nt_char, uintptr_t cls, const std::vector<uintptr_t> &slot_models, const std::vector<const char *> &names)
{
	uintptr_t c = make_native(nt_char, cls, 0x400, 0x100);
	uintptr_t slots = heap(8 * slot_models.size() + 8);
	for (size_t i = 0; i < slot_models.size(); ++i) at<uint32_t>(slots + 8 * i) = (uint32_t)slot_models[i];
	at<uint32_t>(c + 0x190) = (uint32_t)slots; at<uint32_t>(c + 0x194) = (uint32_t)slot_models.size() | 0x1000000;
	set_names(c, names);
	return c;
}
static void set_table(uintptr_t c, const std::vector<std::pair<uint32_t, uintptr_t>> &e)
{
	uintptr_t keys = heap(4 * e.size() + 4), vals = heap(4 * e.size() + 4);
	for (size_t i = 0; i < e.size(); ++i) { at<uint32_t>(keys + 4 * i) = e[i].first; at<uint32_t>(vals + 4 * i) = (uint32_t)e[i].second; }
	at<uint32_t>(c + 0x1A8) = (uint32_t)e.size() | 0x800000; // bit 23 is not part of the count (0x503458 masks 0x7FFFFF)
	at<uint32_t>(c + 0x1B0) = (uint32_t)keys; at<uint32_t>(c + 0x1B4) = (uint32_t)vals;
}
// the render id of mesh i of a make_modelres model (as 0x4A2F81 reads it)
static uintptr_t fake_mesh_id(uintptr_t mr, size_t i)
{
	const uintptr_t mrec = at<uint32_t>(at<uint32_t>(at<uint32_t>(mr + 0xA8) + 0x34)) + 0x2C * i;
	return at<uint32_t>(mrec + 0x14) ? at<uint32_t>(mrec + 0x14) : (at<uint32_t>(mrec + 0x10) & ~3u);
}
// render instances: (+0x0C mesh render id, +0x10 sheet)
static void set_render(uintptr_t c, const std::vector<std::pair<uintptr_t, uintptr_t>> &inst)
{
	uintptr_t ro = heap(0x40), items = heap(4 * inst.size() + 4);
	for (size_t i = 0; i < inst.size(); ++i)
	{
		uintptr_t it = heap(0x58); at<uint32_t>(it + 4) = 2;
		at<uint32_t>(it + 0x0C) = (uint32_t)inst[i].first; at<uint32_t>(it + 0x10) = (uint32_t)inst[i].second;
		at<uint32_t>(items + 4 * i) = (uint32_t)it;
	}
	at<uint32_t>(ro + 0x0C) = (uint32_t)items; at<uint32_t>(ro + 0x10) = (uint32_t)inst.size();
	at<uint32_t>(c + 0xC8) = (uint32_t)ro;
}
// every byte the skin check may read in the fixtures (to prove it writes none of it)
struct Snap { std::vector<std::pair<uintptr_t, std::vector<uint8_t>>> r; };
static void snap_add(Snap &s, uintptr_t a, size_t n) { if (a) s.r.push_back({ a, std::vector<uint8_t>(reinterpret_cast<uint8_t *>(a), reinterpret_cast<uint8_t *>(a) + n) }); }
static int snap_diff(const Snap &s)
{
	int d = 0;
	for (auto &x : s.r) if (memcmp(reinterpret_cast<void *>(x.first), x.second.data(), x.second.size())) ++d;
	return d;
}
static void snap_character(Snap &s, uintptr_t c)
{
	snap_add(s, c, 0x400);
	const uint32_t n = at<uint32_t>(c + 0x1A8) & 0x7FFFFF;
	snap_add(s, at<uint32_t>(c + 0x1B0), 4 * n); snap_add(s, at<uint32_t>(c + 0x1B4), 4 * n);
	if (uintptr_t ro = at<uint32_t>(c + 0xC8))
	{
		snap_add(s, ro, 0x40);
		for (uint32_t i = 0; i < (at<uint32_t>(ro + 0x10) & 0xFFFFFF); ++i) snap_add(s, at<uint32_t>(at<uint32_t>(ro + 0x0C) + 4 * i), 0x58);
	}
}
// 0.2.0-preview3 report helpers: the newest folder in watchmen_menu_reports (names sort by time), a file in it
static std::string newest_report()
{
	std::string best;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA("watchmen_menu_reports\\*", &fd);
	if (h == INVALID_HANDLE_VALUE) return best;
	// 0.2.0-preview6: report folders are named by their time; the probes folder (probe files) is not one
	do if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] >= '0' && fd.cFileName[0] <= '9' && std::string(fd.cFileName) > best) best = fd.cFileName;
	while (FindNextFileA(h, &fd));
	FindClose(h);
	return best;
}
static int count_reports()
{
	int n = 0;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA("watchmen_menu_reports\\*", &fd);
	if (h == INVALID_HANDLE_VALUE) return 0;
	do n += (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] >= '0' && fd.cFileName[0] <= '9'; while (FindNextFileA(h, &fd));
	FindClose(h);
	return n;
}
static std::string report_file(const std::string &folder, const char *name)
{
	const std::vector<uint8_t> d = read_file(("watchmen_menu_reports\\" + folder + "\\" + name).c_str());
	return std::string(d.begin(), d.end());
}
static std::string sha_hex_of(const std::vector<uint8_t> &d)
{
	sha256::Ctx c; sha256::init(c); sha256::update(c, d.data(), d.size()); char h[65]; sha256::final_hex(c, h); return h;
}
static bool wtext(const char *path, const std::string &t)
{
	FILE *f = fopen(path, "wb"); if (!f) return false;
	const bool ok = fwrite(t.data(), 1, t.size(), f) == t.size(); fclose(f); return ok;
}

// 0.2.0-preview7 (review finding NIT-8): the add-on writes watchmen_menu.ini on its own thread. Before the host reads, writes or deletes
// the file it waits for that writer and lets the add-on collect the result on this (the game) thread, as the next 'present' would,
// without running a game frame (wm_test_ini_settle; up to 3 s). Every read of the file below goes through read_ini().
static int (*g_ini_settle_fn)(int) = nullptr;
static bool g_ini_settle_ok = true;
static void ini_settle() { if (g_ini_settle_fn && !g_ini_settle_fn(3000)) g_ini_settle_ok = false; }
static std::vector<uint8_t> read_ini() { ini_settle(); return read_file("watchmen_menu.ini"); }
static void del_ini() { ini_settle(); DeleteFileA("watchmen_menu.ini"); }
static bool ini_file_has(const char *s) { const std::vector<uint8_t> f = read_ini(); return std::string(f.begin(), f.end()).find(s) != std::string::npos; }
static int count_in_log(const char *needle)
{
	const std::string t = log_text();
	int n = 0;
	for (size_t p = t.find(needle, g_log_mark); p != std::string::npos; p = t.find(needle, p + 1)) ++n;
	return n;
}

// 0.2.0-preview7 (review finding MAJ-1): the STATUS record is one line per group. status_block_ok: the newest record after the
// log mark has the 8 group lines in this order, one after the other, and the last one ends with the misc group's selftest=;
// status_max_len: the longest STATUS message in the whole log (wlog cut every message at 1023 characters before)
static const char *const kStatusGroups[8] = { "| STATUS mode=", "| STATUS dmg=", "| STATUS noatk=", "| STATUS cam ", "| STATUS ov ", "| STATUS phys ",
	"| STATUS ai ", "| STATUS sound " };
static bool status_block_ok(std::string &why)
{
	const std::string t = log_text();
	const size_t p = t.rfind(kStatusGroups[0]);
	if (p == std::string::npos || p < g_log_mark)
		return why = "no STATUS record after the mark", false;
	size_t ls = t.rfind('\n', p);
	ls = ls == std::string::npos ? 0 : ls + 1;
	std::string last;
	for (int i = 0; i < 8; ++i)
	{
		const size_t le = t.find('\n', ls);
		if (le == std::string::npos)
			return why = std::string("record ends before ") + kStatusGroups[i], false;
		const std::string line = t.substr(ls, le - ls);
		if (line.find(kStatusGroups[i]) == std::string::npos)
			return why = std::string("line ") + std::to_string(i + 1) + " is not '" + kStatusGroups[i] + "': " + line.substr(0, 120), false;
		last = line;
		ls = le + 1;
	}
	if (last.find(" selftest=") == std::string::npos)
		return why = "the sound line has no selftest=", false;
	why = "8 lines, the last: " + last.substr(last.find("| STATUS ") + 2, 90);
	return true;
}
static size_t status_max_len(int *count = nullptr)
{
	const std::string t = log_text();
	size_t mx = 0;
	int n = 0;
	for (size_t p = t.find("| STATUS "); p != std::string::npos; p = t.find("| STATUS ", p + 1))
	{
		size_t e = t.find('\n', p);
		if (e == std::string::npos)
			e = t.size();
		size_t len = e - (p + 2);
		if (len && t[e - 1] == '\r')
			--len;
		mx = len > mx ? len : mx;
		++n;
	}
	if (count)
		*count = n;
	return mx;
}

static const char *kSkinBtn = "Skin check";
static const char *kD3DefectLine = "these Dominatrix_3 files cut Dominatrix_5's skin settings (white hands); install the 0.1.4 watchmen_menu_data";

static const char *kBordello = "Bordello: restore content (dominatrices instead of gimps, Dominatrix_3, eyelashes) - applies on next level load";
static const char *kHeaderName = "/derived_pc/Levels/Game_Levels_Part2/Bordello/Bordello.block_h_z";
static const char *kStreamName = "\\DERIVED_PC\\LEVELS\\GAME_LEVELS_PART2\\BORDELLO\\BORDELLO.BLOCK_S_Z";
// 0.2.0-preview7 (review finding MIN-11): the Bordello / eyelash hooks on a loader thread while 'present' ticks and unticks the box.
// Each iteration: the CURRENT function in slot 0xA35F44 on a fresh copy of the real Enemies fragment, then the CURRENT function in
// slot 0x9ED248 on a lash vertex buffer; every result is classified (untouched / fully patched / anything else).
struct HookThr
{
	volatile LONG stop = 0;
	FakeFragment ff;
	std::vector<std::vector<uint8_t>> orig_parts;
	std::vector<uint8_t> orig_stream, want_stream, srcA, wantA;
	uintptr_t vb = 0;
	long calls = 0, untouched = 0, patched = 0, partial = 0, vb_calls = 0, vb_untouched = 0, vb_fixed = 0, vb_bad = 0;
};
static DWORD WINAPI hook_thread(LPVOID p)
{
	HookThr &h = *static_cast<HookThr *>(p);
	std::vector<uint8_t> locked(h.srcA.size());
	while (!InterlockedCompareExchange(&h.stop, 0, 0))
	{
		for (size_t i = 0; i < h.ff.parts.size(); ++i)
			memcpy(h.ff.parts[i].first, h.orig_parts[i].data(), h.ff.parts[i].second);
		const ReadHeader_t fn = (ReadHeader_t)(uintptr_t)*reinterpret_cast<volatile uint32_t *>(0x00A35F44);
		fn((void *)h.ff.frag, (void *)0x1234);
		const std::vector<uint8_t> cur = current_stream(h.ff);
		++h.calls;
		if (cur == h.orig_stream) ++h.untouched; else if (cur == h.want_stream) ++h.patched; else ++h.partial;
		memset(locked.data(), 0xCD, locked.size());
		uint32_t staging[2] = { (uint32_t)(uintptr_t)locked.data(), 0u };
		const VbRead_t vf = (VbRead_t)(uintptr_t)*reinterpret_cast<volatile uint32_t *>(0x009ED248);
		vf((void *)h.vb, (void *)0x5157, staging);
		const uint8_t *sys = reinterpret_cast<const uint8_t *>((uintptr_t)staging[1]);
		++h.vb_calls;
		if (sys && !memcmp(sys, h.srcA.data(), h.srcA.size()) && locked == h.srcA) ++h.vb_untouched;
		else if (sys && !memcmp(sys, h.wantA.data(), h.wantA.size()) && locked == h.wantA) ++h.vb_fixed;
		else ++h.vb_bad;
		free((void *)sys);
	}
	return 0;
}
// 0.2.0-preview7 (review findings MIN-11, MIN-14): header + 3 stream opens through 0x440E45, in a loop, on a loader thread; every
// stream of a group must come from the same build as its header (D3 file or game.naz)
struct D3Thr
{
	volatile LONG stop = 0;
	std::string want_h, want_s;
	long groups = 0, bad = 0, h_d3 = 0, h_orig = 0, s_d3 = 0, s_orig = 0, other = 0;
};
static DWORD WINAPI d3_thread(LPVOID p)
{
	D3Thr &d = *static_cast<D3Thr *>(p);
	uint8_t obj[0x60];
	while (!InterlockedCompareExchange(&d.stop, 0, 0))
	{
		const char *ph = call_ctor_ts(obj, kHeaderName, 0x21);
		const int hk = ph == kHeaderName ? 0 : (ph && d.want_h == ph) ? 1 : -1;
		if (hk < 0) { ++d.other; continue; }
		(hk ? d.h_d3 : d.h_orig)++;
		for (int i = 0; i < 3; ++i)
		{
			const char *ps = call_ctor_ts(obj, kStreamName, 0x21);
			const int sk = ps == kStreamName ? 0 : (ps && d.want_s == ps) ? 1 : -1;
			if (sk != hk) ++d.bad;
			(sk == 1 ? d.s_d3 : d.s_orig)++;
		}
		++d.groups;
		Sleep(0);
	}
	return 0;
}


// the exe identity this run stands for (run_tests.sh runs the whole self-test twice: KapowMultiDEDRM.exe, then WM_SELFTEST_EXE=retail)
static bool g_id_retail = false;
static uint32_t host_crc32(const uint8_t *p, size_t n);
static int selftest(const char *dll, const char *enemies_path, const char *sound_path)
{
	printf("== selftest: fake game memory and code at the real addresses\n");
	if (!setup_fake_code()) return 2;
	if (!setup_fake_code_ai()) return 2; // 0.2.0-preview6 ai_heroes group
	if (!setup_fake_code_misc()) return 2; // 0.2.0-preview6 misc group
	std::vector<uintptr_t> group_for_sa;
	std::vector<uint8_t> vb_src;
	fk_group = &group_for_sa;
	fk_vb_src = &vb_src;
	const bool have_real = GetFileAttributesA("d3_real") != INVALID_FILE_ATTRIBUTES;
	printf("  real Dominatrix_3 block pair for the loader test: %s\n", have_real ? "yes (d3_real)" : "no (synthetic d3_valid)");
	DeleteFileA("watchmen_menu.log");

	// list(entity) type info: 1 slot per element; list(list(entity)) the same
	uintptr_t ti = heap(0x40); at<uint32_t>(ti + 0x30) = 1; at<uint32_t>(0x00E1696C) = (uint32_t)ti;
	uintptr_t ti2 = heap(0x40); at<uint32_t>(ti2 + 0x30) = 1; at<uint32_t>(game::kGroupListTI) = (uint32_t)ti2;
	// script classes
	uintptr_t cls_root = make_class(0), cls_enemy = make_class(cls_root), cls_chardef = make_class(0), cls_aidef = make_class(0), cls_other = make_class(0);
	at<uint32_t>(0x00E170C4) = (uint32_t)cls_root; at<uint32_t>(0x00E16900) = (uint32_t)cls_chardef; at<uint32_t>(0x00E16B9C) = (uint32_t)cls_aidef;
	// defs
	uintptr_t def_r = make_entity(cls_chardef, 0x100); at<float>(mem(def_r) + 0x30) = 65.0f;
	uintptr_t def_n = make_entity(cls_chardef, 0x100); at<float>(mem(def_n) + 0x30) = 90.0f;
	uintptr_t def_e = make_entity(cls_aidef, 0x100); at<float>(mem(def_e) + 0x2C) = 200.0f;
	// heroes: Rorschach = player (ctrl set, type 0), Nite Owl = AI partner (type 1)
	uintptr_t ror = make_entity(cls_root, 0x200), nite = make_entity(cls_root, 0x200);
	// v0.2: PlayerCtrl as an entity (members +0x24 input id 0, +0x9C lock-requester list); defs carry m_iPlayableCharacter
	// (+0x4C: 0 Rorschach, 1 Nite Owl); the AI partner has an AI brain with faction 0 (not ENEMY) = the game's IsAIPartner rule
	uintptr_t pctrl = make_entity(cls_other, 0x100); at<int32_t>(mem(pctrl) + 0x24) = 0; at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
	at<int32_t>(mem(def_r) + 0x4C) = 0; at<int32_t>(mem(def_n) + 0x4C) = 1; at<int32_t>(mem(def_e) + 0x4C) = -1;
	uintptr_t brain_n = heap(0x100); at<int32_t>(brain_n + 0x8C) = 0;
	at<uint32_t>(mem(ror) + 0x14) = (uint32_t)def_r; at<float>(mem(ror) + 0x64) = 40.0f; at<uint32_t>(mem(ror) + 0x88) = (uint32_t)pctrl;
	at<uint32_t>(mem(nite) + 0x0C) = (uint32_t)brain_n;
	at<uint32_t>(mem(nite) + 0x14) = (uint32_t)def_n; at<float>(mem(nite) + 0x64) = 90.0f; at<int32_t>(mem(nite) + 0x6C) = 0;
	at<int32_t>(mem(ror) + 0) = 0; at<int32_t>(mem(nite) + 0) = 1;
	at<float>(ror + 0x88) = 1.5f; at<float>(ror + 0x8C) = 2.5f; at<float>(ror + 0x90) = -3.0f;
	// meters: Rorschach rage 0.2 / 1.4, his (unused) charge fields; Nite Owl charge 0.1 / 1.6, armour 0.5, his (unused) rage fields
	at<float>(mem(ror) + 0x134) = 0.2f; at<float>(mem(ror) + 0x140) = 1.4f; at<float>(mem(ror) + 0x12C) = 0.25f; at<float>(mem(ror) + 0x130) = 0.0f;
	at<float>(mem(nite) + 0x12C) = 0.1f; at<float>(mem(nite) + 0x130) = 1.6f; at<float>(mem(nite) + 0x128) = 0.5f;
	at<float>(mem(nite) + 0x134) = 0.33f; at<float>(mem(nite) + 0x140) = 0.0f;
	at<int32_t>(mem(ror) + 0x114) = -1; at<int32_t>(mem(nite) + 0x114) = 0;
	// enemies: 3 aggressive, 1 already passive, plus one non-character in the list
	std::vector<uintptr_t> enemies;
	for (int i = 0; i < 4; ++i)
	{
		uintptr_t e = make_entity(cls_enemy, 0x200);
		at<uint32_t>(mem(e) + 0x14) = (uint32_t)def_e; mind(e) = i == 3 ? 0 : 1; at<float>(mem(e) + 0x64) = 200.0f;
		at<int32_t>(mem(e) + 0x00) = 33; at<int32_t>(mem(e) + 0x114) = i < 2 ? 0 : i == 2 ? 1 : -1;
		enemies.push_back(e);
	}
	uintptr_t not_char = make_entity(cls_other, 0x200); at<int32_t>(mem(not_char) + 0x78) = 7;
	// a boss: Twilight Lady (CHARACTER_TYPES 35 at members+0), aggressive; must never be forced passive
	uintptr_t boss = make_entity(cls_enemy, 0x200);
	at<int32_t>(mem(boss) + 0x00) = 35; at<uint32_t>(mem(boss) + 0x14) = (uint32_t)def_e; mind(boss) = 1; at<float>(mem(boss) + 0x64) = 1000.0f;
	at<int32_t>(mem(boss) + 0x114) = 0;
	std::vector<uintptr_t> active = { ror, nite, enemies[0], enemies[1], not_char, enemies[2], boss, enemies[3] };
	// characterlib
	uintptr_t charlib = make_entity(cls_other, 0x100);
	at<uint32_t>(mem(charlib) + 0x14) = (uint32_t)make_list({ ror, nite });
	at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(active);
	at<int32_t>(mem(charlib) + 0x28) = 0;
	at<uint32_t>(0x00E17200) = (uint32_t)charlib;
	// CharacterGroups: [[GroupLib+0x10]+0] = GroupManager; [[GM+0x10]+0] = list of groups
	// group 0 = enemies 0, 1, the AI partner (playable: must stay untouched) and the boss; group 1 = enemy 2
	uintptr_t gm = make_entity(cls_other, 0x40), grouplib = make_entity(cls_other, 0x40);
	at<uint32_t>(mem(gm) + 0) = (uint32_t)make_list({ make_list({ enemies[0], enemies[1], nite, boss }), make_list({ enemies[2] }) });
	at<uint32_t>(mem(grouplib) + 0) = (uint32_t)gm;
	at<uint32_t>(game::kGroupLib) = (uint32_t)grouplib;
	// ProjectLib game mode 1; GameStateLib -> GameStateCtrl last checkpoint 920
	uintptr_t projlib = make_entity(cls_other, 0x100); at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(0x00E171F4) = (uint32_t)projlib;
	uintptr_t gsc = make_entity(cls_other, 0x100); at<int32_t>(mem(gsc) + 0x24) = 920;
	uintptr_t gsl = make_entity(cls_other, 0x100); at<uint32_t>(mem(gsl) + 0x04) = (uint32_t)gsc; at<uint32_t>(0x00E171D4) = (uint32_t)gsl;
	// SceneNode
	uintptr_t scene = heap(0x400); at<float>(scene + 0x2DC) = 1.0f; at<float>(scene + 0x2E0) = 1.0f; at<uint32_t>(0x00E14324) = (uint32_t)scene;
	// file system: archives mounted, the engine's file lock, a directory-mapping table like the game's
	at<int32_t>(game::kArchiveCount) = 1;
	InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION *>(game::kFileCs));
	uintptr_t dirmap = heap(0x20 * 4);
	at<uint32_t>(dirmap + 0x00) = 12; at<uint32_t>(dirmap + 0x04) = (uint32_t)(uintptr_t)"/data/engine";
	at<uint32_t>(dirmap + 0x20) = 10; at<uint32_t>(dirmap + 0x24) = (uint32_t)(uintptr_t)"/build_dir";
	at<uint32_t>(dirmap + 0x40) = 3; at<uint32_t>(dirmap + 0x44) = (uint32_t)(uintptr_t)"z:\\"; // only used when count is 3
	at<uint32_t>(game::kDirMapArray) = (uint32_t)dirmap; at<uint32_t>(game::kDirMapCount) = 2 | 0x5000000;

	// ---- v0.2 fixtures (spec C scene control, spec A physics, spec B special data, teleport physics nodes)
	std::vector<SbhCall> sbh_calls;
	fk_sbh = &sbh_calls;
	uintptr_t tii0 = heap(0x40); at<uint32_t>(tii0 + 0x30) = 1; at<uint32_t>(game::kIntListTI) = (uint32_t)tii0;
	uintptr_t sc7 = make_entity(cls_other, 0x40), sc8 = make_entity(cls_other, 0x40), sc9 = make_entity(cls_other, 0x40);
	at<int32_t>(mem(sc7) + 8) = 7; at<int32_t>(mem(sc8) + 8) = 8; at<int32_t>(mem(sc9) + 8) = 9;
	uintptr_t msc = make_entity(cls_other, 0x10);
	at<uint32_t>(msc + 0x10) = (uint32_t)(uintptr_t)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); // own page
	const uintptr_t mscm = mem(msc);
	at<uint32_t>(mscm + 0x1C) = (uint32_t)make_list({ 0, sc7, sc8, sc9 }); // a null slot first (skipped)
	at<uint32_t>(mscm + 0x3C) = (uint32_t)make_list({});
	uintptr_t lsc = make_entity(cls_other, 0x40);
	uintptr_t scl = make_entity(cls_other, 0x40);
	at<uint32_t>(mem(scl) + 4) = (uint32_t)msc; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc;
	at<uint32_t>(game::kSceneCtrlLib) = (uint32_t)scl;
	at<uint32_t>(mem(gsc) + 0x1C) = (uint32_t)make_list({ 901, 910, 920, 930, 940, 960, 970, 980, 990, 995, 996, 997, 998, 999 });
	uintptr_t ps = heap(0x100); at<int32_t>(ps + 0x18) = 60; at<int32_t>(ps + 0x20) = 8; at<int32_t>(ps + 0xE4) = 1;
	at<uint32_t>(game::kPhysicsSystem) = (uint32_t)ps;
	uintptr_t sdata = make_entity(cls_other, 0x100); at<float>(mem(sdata) + 0x74) = 0.1f; at<float>(mem(sdata) + 0x50) = 0.1f;
	at<uint32_t>(mem(charlib) + 0x24) = (uint32_t)sdata;
	// 0.2.0-preview7: CharacterPhysics members big enough for every field the add-on reads (+0x174 grappling, +0x198 DCC partner):
	// with 0x40 bytes those reads went past the block into whatever the heap held next, so 'a hero is in a paired move' (and with it
	// the speed tests above 1x) depended on the heap layout [measured: a changed allocation order made 8 speed checks fail]
	uintptr_t phys_r = make_entity(cls_other, 0x400), phys_n = make_entity(cls_other, 0x400);
	at<uint32_t>(mem(ror) + 0x28) = (uint32_t)phys_r; at<uint32_t>(mem(nite) + 0x28) = (uint32_t)phys_n;
	at<float>(nite + 0x88) = 3.0f; at<float>(nite + 0x8C) = 2.5f; at<float>(nite + 0x90) = -4.0f;
	DeleteFileA("watchmen_menu.ini"); DeleteFileA("watchmen_menu.ini.bad"); DeleteFileA("watchmen_menu.ini.tmp");

	printf("== load stub + add-on\n");
	HMODULE stub = LoadLibraryA("reshade_stub.dll");
	HMODULE addon = LoadLibraryA(dll);
	CHECK(stub && addon, "LoadLibrary stub=%p addon=%p", (void *)stub, (void *)addon);
	if (!stub || !addon) return 2;
	{
		// 0.2.0-preview3 review fix: the report's free-space check sees 500 GB free of 1000 GB (the real drive may be fuller)
		auto rfree = (void (*)(long long, long long))GetProcAddress(addon, "wm_test_report_free");
		CHECK(rfree != nullptr, "self-test control wm_test_report_free found");
		if (rfree) rfree(500ll << 30, 1000ll << 30);
	}
	// 0.2.0-preview7 self-test controls (review findings MAJ-1, MAJ-2, MIN-1, MIN-2, MIN-11)
	auto vq_calls = (long (*)())GetProcAddress(addon, "wm_test_vq_calls");
	auto log_trunc = (long (*)())GetProcAddress(addon, "wm_test_log_truncations");
	auto fail_cw = (void (*)(int))GetProcAddress(addon, "wm_test_fail_code_write_at");
	auto counter = (long (*)(const char *))GetProcAddress(addon, "wm_test_counter");
	auto step_us = (long (*)())GetProcAddress(addon, "wm_test_step_us");
	auto sadd_len = (long (*)(int))GetProcAddress(addon, "wm_test_sadd");
	auto hot_limit = (void (*)(long))GetProcAddress(addon, "wm_test_elog_hot_limit");
	g_ini_settle_fn = (int (*)(int))GetProcAddress(addon, "wm_test_ini_settle"); // 0.2.0-preview7 (NIT-8)
	CHECK(g_ini_settle_fn != nullptr, "NIT-8: self-test control wm_test_ini_settle found");
	CHECK(vq_calls && log_trunc && fail_cw && counter && step_us && sadd_len && hot_limit,
		"0.2.0-preview7 self-test controls found (VirtualQuery count, log truncations, code-write fault, counters, step time, report line, hot-site limit)");
	if (!(vq_calls && log_trunc && fail_cw && counter && step_us && sadd_len && hot_limit)) return 2;
	const uintptr_t addon_lo = (uintptr_t)addon, addon_hi = addon_lo + 0x100000;
	char addon_dir[MAX_PATH];
	GetModuleFileNameA(addon, addon_dir, MAX_PATH);
	*(strrchr(addon_dir, '\\') + 1) = 0;
	const std::string want_h = std::string(addon_dir) + "watchmen_menu_data\\bordello_d3.block_h_z";
	const std::string want_s = std::string(addon_dir) + "watchmen_menu_data\\bordello_d3.block_s_z";
	auto init = (AddonInit_t)GetProcAddress(addon, "AddonInit");
	auto uninit = (AddonUninit_t)GetProcAddress(addon, "AddonUninit");
	auto get_event = (GetEvent_t)GetProcAddress(stub, "Stub_GetEvent");
	auto draw = (Draw_t)GetProcAddress(stub, "Stub_DrawOverlay");
	auto drew = (Drew_t)GetProcAddress(stub, "Stub_Drew");
	typedef void (*DrewLine_t)(const char *, char *, int);
	auto drew_line_fn = (DrewLine_t)GetProcAddress(stub, "Stub_DrewLine");
	auto drew_line = [&](const char *sub) { char b[1300]; drew_line_fn(sub, b, sizeof(b)); return std::string(b); };
	set_slider = (SetSlider_t)GetProcAddress(stub, "Stub_SetSlider");
	CHECK(init && uninit && drew, "exports AddonInit/AddonUninit found");
	CHECK(init(addon, stub), "AddonInit returned true");
	CHECK(log_has("features: eyelashes ok, passive hooks ok, Dominatrix_3 loader ok"), "start-up check: all three v0.1.2 code sites match their signatures");
	CHECK(log_has("never attack ok, knockback ok"), "start-up check: the preview5 sites (four attack gates, give_damage) match their signatures");
	CHECK(log_has("; camera group ok"), "start-up check: 0.2.0-preview6 camera setters (SetWorldPos, SetWorldOrient, SetFOVVertical, SetNearClip, SetVisible) match");
	auto present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
	auto open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
	CHECK(present && open_overlay, "present and reshade_open_overlay callbacks registered");
	CHECK(!log_has("Exe probe: armed"), "supported exe: the exe probe is not armed (the present callback is the menu's own)");
	CHECK(log_has(g_id_retail ? "identity KapowMulti.exe (Steam retail, SteamStub), code CRC32 verified" : "identity KapowMultiDEDRM.exe (Steamless output, no DRM)") &&
		log_has("Build check passed"), "exe identity of this run (%s): recognised and named in the start-up line", g_id_retail ? "retail" : "DEDRM");
	CHECK(!log_has("not large-address-aware"), "a large-address-aware exe: no 2 GB warning");
	auto frame = [&](int n) { for (int i = 0; i < n; ++i) present(nullptr, nullptr, nullptr, nullptr, 0, nullptr); };
	auto tick = [&](const char *t) { draw(t, "", true); frame(1); };
	auto untick = [&](const char *t) { draw("", t, true); frame(1); };
	// 0.2.0-preview7 (MIN-14): one level load as 'present' sees it (MasterSceneCtrl +0x40 activating for one frame): a new load generation
	auto load_edge = [&]() { at<int32_t>(mscm + 0x40) = 1; frame(1); at<int32_t>(mscm + 0x40) = 0; frame(1); };

	printf("== frame with everything OFF: nothing may change\n");
	frame(3);
	draw("", "", false);
	CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && at<int32_t>(mem(nite) + 0x6C) == 0 && mind(enemies[0]) == 1 &&
		at<float>(scene + 0x2E0) == 1.0f && at<uint32_t>(0x00A35F44) == 0x0054306D && at<uint32_t>(0x009ED248) == 0x00454216 &&
		at<float>(mem(ror) + 0x134) == 0.2f, "untouched while all boxes are off");
	CHECK(code_is(game::kSetAggressive, game::kSigSetAggressive.bytes, 16) && code_is(game::kSetAIState, game::kSigSetAIState.bytes, 16) &&
		code_is(game::kEvalSigVa, game::kSigEvalRead.bytes, 16) && code_is(game::kFileBufferCtor, game::kSigFileBufferCtor.bytes, 16),
		"no code byte patched while all boxes are off");
	CHECK(code_is(game::kReqAttack, game::kSigReqAttack.bytes, 16) && code_is(game::kMayAttack, game::kSigMayAttack.bytes, 16) &&
		code_is(game::kDelayedCounter, game::kSigDelayedCounter.bytes, 16) && code_is(game::kExecuteAttack, game::kSigExecuteAttack.bytes, 16) &&
		code_is(game::kGiveDamage, game::kSigGiveDamage.bytes, 16), "preview5: the four never-attack sites and give_damage untouched while all boxes are off");
	CHECK(drew("Last Bordello load: not tracked yet (from the first time the Bordello box is ticked)"), "overlay: Bordello loads not tracked before the first tick");

	printf("== tick: invulnerable, keep health full, slow motion, enemies passive, Bordello, log\n");
	log_mark();
	set_slider("Game speed", 0.5f); // the v0.2 default is 1.0; the 0.1.x tests below use 0.5
	draw((std::string("Invulnerable heroes|Change game speed|Enemies ignore you (idle)|") + kBordello + "|Write a status line every second").c_str(), "", true);
	set_slider("Game speed", 0.5f);
	draw("", "", true);
	draw("Also keep health full (fallback)", "", true); // appears only once the first box is ticked
	frame(2);
	draw("Write one status line now", "", false);
	frame(1);
	CHECK(at<int32_t>(mem(charlib) + 0x28) == 1, "characterlib+0x28 heroes-invulnerable = 1");
	CHECK(at<int32_t>(mem(nite) + 0x6C) == 1, "AI partner Nite Owl m_tInvulnerable = 1");
	CHECK(at<int32_t>(mem(ror) + 0x6C) == 0, "player Rorschach's own flag left alone (global flag covers him)");
	CHECK(at<float>(mem(ror) + 0x64) == 65.0f, "Rorschach health refilled 40 -> 65 (CharacterDef +0x30)");
	CHECK(at<float>(scene + 0x2E0) == 0.5f, "SceneNode+0x2E0 = 0.5 (game speed slider 0.5)");
	CHECK(at<float>(scene + 0x2DC) == 1.0f, "game's own multiplier +0x2DC untouched");
	CHECK(mind(enemies[0]) == 0 && mind(enemies[1]) == 0 && mind(enemies[2]) == 0, "3 aggressive enemies set passive");
	CHECK(at<int32_t>(mem(not_char) + 0x78) == 7, "non-CharacterRoot entity in the list untouched");
	CHECK(mind(boss) == 1, "boss (Twilight Lady, type 35) left aggressive");
	draw("", "", true);
	CHECK(drew("Bosses are left alone (1 skipped)"), "overlay reports 1 boss skipped");
	CHECK(!drew("Warning: the game's code differs"), "no code-CRC warning when the CRC matches");
	CHECK(at<uint32_t>(0x00A35F44) != 0x0054306D, "Fragment::ReadHeader slot now points into the add-on (0x%08X)", at<uint32_t>(0x00A35F44));
	CHECK(at<uint32_t>(0x009ED248) >= addon_lo && at<uint32_t>(0x009ED248) < addon_hi, "VertexBuffer ReadStream slot 0x9ED248 now points into the add-on (0x%08X)", at<uint32_t>(0x009ED248));
	CHECK(prot_of(0x009ED248) == PAGE_READONLY, "slot page 0x9ED000 protection restored (0x%lX)", prot_of(0x009ED248));
	CHECK(log_has("Dominatrix_3: watchmen_menu_data\\bordello_d3.block_h_z not found. Using the game's original Bordello blocks."),
		"no Dominatrix_3 files: 'not found' warning, original blocks");
	CHECK(code_is(game::kFileBufferCtor, game::kSigFileBufferCtor.bytes, 16), "no Dominatrix_3 files: 0x440E45 not patched");
	CHECK(drew("Dominatrix_3 files: watchmen_menu_data\\bordello_d3.block_h_z not found"), "overlay shows why Dominatrix_3 is not used");
	CHECK(drew("Last Bordello load: no Bordello load seen yet this session"), "overlay: ticked, no Bordello load yet");

	printf("== game turns an enemy aggressive again (hit): next frame it is passive again\n");
	mind(enemies[1]) = 1;
	frame(1);
	CHECK(mind(enemies[1]) == 0, "re-applied every frame");

	printf("== passive code hooks: bytes\n");
	{
		CHECK(at<uint8_t>(0x00677F3F) == 0xE9 && at<uint8_t>(0x00677F44) == 0x90 && rel_target(0x00677F3F) >= addon_lo &&
			rel_target(0x00677F3F) < addon_hi && code_is(0x00677F45, game::kSigSetAggressive.bytes + 6, 10),
			"SetAggressive 0x677F3F: E9 -> add-on (0x%08X) + 90, bytes 6..15 untouched", (unsigned)rel_target(0x00677F3F));
		CHECK(at<uint8_t>(0x00852A28) == 0xE9 && rel_target(0x00852A28) >= addon_lo && rel_target(0x00852A28) < addon_hi &&
			code_is(0x00852A2D, game::kSigSetAIState.bytes + 5, 11), "SetAIState 0x852A28: E9 -> add-on (0x%08X), bytes 5..15 untouched",
			(unsigned)rel_target(0x00852A28));
		CHECK(at<uint8_t>(0x00726216) == 0xE8 && at<uint8_t>(0x0072621B) == 0x90 && code_is(0x00726214, game::kSigEvalRead.bytes, 2) &&
			code_is(0x0072621C, game::kSigEvalRead.bytes + 8, 8), "Evaluate read 0x726216: E8 -> add-on (0x%08X) + 90, rest untouched",
			(unsigned)rel_target(0x00726216));
		CHECK(prot_of(0x00677F3F) == PAGE_EXECUTE_READ && prot_of(0x00852A28) == PAGE_EXECUTE_READ && prot_of(0x00726216) == PAGE_EXECUTE_READ,
			"code page protections restored to PAGE_EXECUTE_READ");
	}

	printf("== passive code hooks: called inside the 'update' like the game does\n");
	{
		// SetAggressive on enemy 0 (group 0 = enemies 0, 1, the AI partner, the boss)
		group_for_sa = { enemies[0], enemies[1], nite, boss };
		mind(enemies[0]) = mind(enemies[1]) = 0; mind(nite) = 0; mind(boss) = 1;
		at<uint32_t>(game::kGSelf) = (uint32_t)enemies[0];
		uintptr_t task = heap(0x50);
		volatile uint32_t e0, e1;
		asm volatile("mov %%esp, %0" : "=r"(e0));
		((Handler_t)game::kSetAggressive)((void *)task, (void *)0x77);
		asm volatile("mov %%esp, %0" : "=r"(e1));
		CHECK(fk_sa_calls == 1, "fake SetAggressive body ran once (trampoline re-ran the prologue and returned into 0x677F45)");
		CHECK(e0 == e1, "stack balanced after the hooked SetAggressive");
		CHECK(mind(enemies[0]) == 0 && mind(enemies[1]) == 0, "victim and its group mate set aggressive by the game, back to passive right after");
		CHECK(mind(boss) == 1, "boss in the same group stays aggressive");
		CHECK(mind(nite) == 1, "AI partner (playable list) in the same group left as the game set it");
		mind(nite) = 0;
		// SetAIState level trigger with targets enemy 2 and the boss
		uintptr_t trig = make_entity(cls_other, 0x100);
		at<int32_t>(mem(trig) + 0x1C) = 1; at<int32_t>(mem(trig) + 0x28) = 1; at<uint32_t>(mem(trig) + 0x50) = (uint32_t)make_list({ enemies[2], boss });
		at<uint32_t>(game::kGSelf) = (uint32_t)trig;
		asm volatile("mov %%esp, %0" : "=r"(e0));
		((Handler_t)game::kSetAIState)((void *)task, nullptr);
		asm volatile("mov %%esp, %0" : "=r"(e1));
		CHECK(fk_ai_calls == 1 && e0 == e1, "fake SetAIState body ran once (returned into 0x852A2D), stack balanced");
		CHECK(mind(enemies[2]) == 0 && mind(boss) == 1, "trigger SET_AI_STATE aggressive: enemy back to passive, boss stays aggressive");
		// Evaluate read
		uintptr_t cell = enemies[3];
		mind(enemies[3]) = 1;
		uint32_t seen = call_eval(&cell);
		CHECK(seen == 0, "Evaluate reads 0 for an aggressive regular enemy (got 0x%X); ecx/edx preserved", seen);
		CHECK(mind(enemies[3]) == 1, "the stored value is not changed by the Evaluate filter");
		cell = boss;
		seen = call_eval(&cell);
		CHECK(seen == 1, "Evaluate reads the real value 1 for the boss (got 0x%X)", seen);
		cell = enemies[0];
		seen = call_eval(&cell);
		CHECK(seen == 0, "Evaluate reads the real value 0 for a passive enemy (got 0x%X)", seen);
		mind(enemies[3]) = 0; // as before the test (the untick check below expects it passive)
		frame(1);
		draw("", "", true);
		CHECK(drew("Code hooks: code hooks installed (SetAggressive, SetAIState, Evaluate read). Set back to passive inside the game's update: 2 after SetAggressive, 1 after level triggers; 1 Evaluate reads filtered."),
			"overlay shows the hook counters");
		{
			// 0.2.0-preview7 (review finding MIN-11): the Evaluate thunk with 8 live x87 registers (filter path and pass-through)
			uintptr_t cell = 0;
			mind(enemies[3]) = 1;
			cell = enemies[3];
			memset(fk_deep_out, 0, sizeof(fk_deep_out));
			const uint32_t a = call_eval_deep(&cell);
			const bool ok_a = deep_ok(8);
			cell = boss;
			memset(fk_deep_out, 0, sizeof(fk_deep_out));
			const uint32_t b = call_eval_deep(&cell);
			const bool ok_b = deep_ok(8);
			mind(enemies[3]) = 0;
			CHECK(a == 0 && b == 1 && ok_a && ok_b, "0.2.0-preview7 (MIN-11): Evaluate thunk with 8 live x87 registers: filtered 0 / passed 1, all 8 bit-exact, no stack fault, ecx / edx kept");
		}
	}

	printf("== 0.2.0-preview7 (MIN-1): many regions: 40 more enemies, each in its own VirtualAlloc block, mood 'ignore you'\n");
	{
		const uintptr_t act_list = at<uint32_t>(mem(charlib) + 0x18);
		std::vector<uintptr_t> many = list_items(act_list), extra;
		frame(2);
		const long b0 = vq_calls();
		frame(1);
		const long base_vq = vq_calls() - b0, base_us = step_us();
		for (int i = 0; i < 40; ++i)
		{
			const uintptr_t b = (uintptr_t)VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
			const uintptr_t ct = b, e = b + 0x100, m = b + 0x400; // class type, entity, members: one region per enemy
			at<uint32_t>(ct + 0x34) = (uint32_t)cls_enemy;
			at<uint32_t>(e + 4) = (uint32_t)ct; at<uint32_t>(e + 0x10) = (uint32_t)m;
			at<uint32_t>(m + 0x14) = (uint32_t)def_e; at<int32_t>(m + 0x78) = 1; at<float>(m + 0x64) = 200.0f;
			at<int32_t>(m + 0x00) = 33; at<int32_t>(m + 0x114) = -1;
			extra.push_back(e);
			many.push_back(e);
		}
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(many);
		frame(1); // the 40 are set passive (40 writes)
		bool all0 = true;
		for (uintptr_t e : extra) all0 &= mind(e) == 0;
		const long q0 = vq_calls();
		frame(1);
		const long quiet_vq = vq_calls() - q0, quiet_us = step_us();
		for (uintptr_t e : extra) mind(e) = 1; // the game turned all 40 aggressive again: 40 writes in the next frame
		const long w0 = vq_calls();
		frame(1);
		const long write_vq = vq_calls() - w0, write_us = step_us();
		for (uintptr_t e : extra) all0 &= mind(e) == 0;
		printf("  info : VirtualQuery calls per game_step: %ld (%ld us) with the %d usual characters; %ld (%ld us) with 40 more in 40 regions; "
			"%ld (%ld us) when those 40 are written as well [measured under Wine]\n", base_vq, base_us, (int)many.size() - 40, quiet_vq, quiet_us, write_vq, write_us);
		CHECK(all0, "the 40 enemies in their own regions are kept passive");
		CHECK(quiet_vq <= base_vq + 42 && quiet_vq <= 64,
			"0.2.0-preview7 (MIN-1): a frame touching 40 more regions makes %ld VirtualQuery calls (%ld before them): one per region and frame, no thrashing "
			"(64-entry least-recently-used cache)", quiet_vq, base_vq);
		CHECK(write_vq - quiet_vq <= 200, "0.2.0-preview7 (MIN-1): writes ask VirtualQuery themselves (no cached region for a write): +%ld calls for 40 writes "
			"(<= 200, so writes stay uncached)", write_vq - quiet_vq);
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)act_list;
		frame(1);
	}

	printf("== infinite rage / charge: code hooks (main box)\n");
	{
		const char *kMain = "Infinite rage / charge (meters never go down)";
		uintptr_t task = heap(0x50);
		bool esp_ok = true;
		// calls a hooked handler the way InvokeHandler does: g_self = character, then handler(ctx, args -> float)
		auto add = [&](uintptr_t fn, uintptr_t self, float amount) {
			at<uint32_t>(game::kGSelf) = (uint32_t)self;
			float a = amount;
			volatile uint32_t e0, e1;
			asm volatile("mov %%esp, %0" : "=r"(e0));
			((Handler_t)fn)((void *)task, &a);
			asm volatile("mov %%esp, %0" : "=r"(e1));
			esp_ok = e0 == e1;
		};
		auto approx = [](float a, float b) { return fabsf(a - b) < 1e-5f; };
		float &rage = at<float>(mem(ror) + 0x134), &rmax = at<float>(mem(ror) + 0x140);
		float &charge = at<float>(mem(nite) + 0x12C);
		// registers, flags, x87 and stack around a cost store; same for the thunk and for the original fstp
		auto cost_regs_ok = [&](uintptr_t site, uintptr_t members) {
			if (getenv("WM_DEBUG_CC"))
				printf("  [cc] esp %08X/%08X eax %08X ecx %08X edi %08X edx %08X esi %08X ebx %08X ebp %08X cf %u fl %03X/%03X sw %04X/%04X site %08X m %08X\n",
					fk_cc_esp0, fk_cc_esp1, fk_cc_eax, fk_cc_ecx, fk_cc_edi, fk_cc_edx, fk_cc_esi, fk_cc_ebx, fk_cc_ebp, fk_cc_cf,
					(unsigned)(fk_cc_fl_in & 0x8D5), (unsigned)(fk_cc_fl_out & 0x8D5), fk_cc_sw0, fk_cc_sw1,
					(unsigned)site, (unsigned)members);
			return fk_cc_esp0 == fk_cc_esp1 && fk_cc_eax == site && fk_cc_ecx == members && fk_cc_edi == members &&
				fk_cc_edx == 0x22222222 && fk_cc_esi == 0x33333333 && fk_cc_ebx == 0x44444444 && fk_cc_ebp == 0x55555555 &&
				fk_cc_cf == (fk_cc_fl_in & 1) && (fk_cc_fl_out & 0x8D5) == (fk_cc_fl_in & 0x8D5) && (fk_cc_sw0 & 0x3800) == (fk_cc_sw1 & 0x3800);
		};
		const uintptr_t sites[6] = { game::kAddRage, game::kAddElec, game::kCostGrenade1, game::kCostGrenade2, game::kCostArmour1, game::kCostArmour2 };
		const game::Signature *sigs[6] = { &game::kSigAddRage, &game::kSigAddElec, &game::kSigCostGrenade1, &game::kSigCostGrenade2,
			&game::kSigCostArmour1, &game::kSigCostArmour2 };
		auto all_original = [&]() { bool ok = true; for (auto *g : sigs) ok &= code_is(g->va, g->bytes, 16); return ok; };

		CHECK(log_text().find("Dominatrix_3 loader ok, rage/charge hooks ok") != std::string::npos,
			"start-up check: the six rage / charge sites match their signatures");
		CHECK(all_original(), "before the first tick: the six rage / charge sites hold the game's bytes");
		rage = 0.9f;
		add(game::kAddRage, ror, -0.33f);
		CHECK(esp_ok && fk_rage_calls == 1 && fk_rage_self == (uint32_t)ror && approx(rage, 0.57f),
			"box never ticked: the game's add_rage (fake body behind the real prologue) lowers rage 0.9 -> %.2f", rage);
		at<float>(mem(nite) + 0x12C) = 0.8f;
		call_cost(game::kCostGrenade1, mem(nite), 0.47f);
		CHECK(approx(charge, 0.47f) && cost_regs_ok(game::kCostGrenade1, mem(nite)), "box never ticked: the original grenade cost store writes 0.47");

		log_mark();
		rage = 0.9f; charge = 0.8f;
		tick(kMain);
		CHECK(log_has("Infinite rage / charge: code hooks installed"), "first tick: the six code hooks are installed (logged)");
		CHECK(approx(rage, 0.9f) && approx(charge, 0.8f), "main box alone: no per-frame write (rage stays 0.9, partner charge 0.8)");
		// patched bytes
		bool bytes_ok = true;
		for (int i = 0; i < 6; ++i)
		{
			const uintptr_t va = sites[i];
			const uint8_t op = i < 2 ? 0xE9 : 0xE8;
			const size_t pre = va - sigs[i]->va; // 0 for the handlers, 10 for the stores
			bytes_ok &= at<uint8_t>(va) == op && at<uint8_t>(va + 5) == 0x90 && rel_target(va) >= addon_lo && rel_target(va) < addon_hi &&
				code_is(sigs[i]->va, sigs[i]->bytes, pre) && code_is(va + 6, sigs[i]->bytes + pre + 6, 16 - pre - 6);
			bytes_ok &= prot_of(va) == PAGE_EXECUTE_READ;
		}
		CHECK(bytes_ok, "add_rage / add_electrify_power: E9 -> add-on + 90; the four stores: E8 -> add-on thunk + 90; "
			"all other signature bytes untouched; pages back to PAGE_EXECUTE_READ");
		{
			const std::string t = log_text();
			unsigned tr = 0, te = 0, dummy = 0;
			size_t a = t.find("add_rage 0x691139 -> 0x", g_log_mark), b = t.find("add_electrify_power 0x69127C -> 0x", g_log_mark);
			bool parsed = a != std::string::npos && b != std::string::npos &&
				sscanf(t.c_str() + a, "add_rage 0x691139 -> 0x%x (trampoline 0x%x)", &dummy, &tr) == 2 &&
				sscanf(t.c_str() + b, "add_electrify_power 0x69127C -> 0x%x (trampoline 0x%x)", &dummy, &te) == 2;
			const uint8_t orig_r[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18 }, orig_e[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 };
			CHECK(parsed && code_is(tr, orig_r, 6) && at<uint8_t>(tr + 6) == 0xE9 && rel_target(tr + 6) == 0x0069113F &&
				code_is(te, orig_e, 6) && at<uint8_t>(te + 6) == 0xE9 && rel_target(te + 6) == 0x00691282,
				"trampolines (0x%08X, 0x%08X): the stolen 6 bytes, then jmp back to 0x69113F / 0x691282", tr, te);
		}
		// add_rage for the player Rorschach
		const int calls0 = fk_rage_calls;
		add(game::kAddRage, ror, -0.33f);
		CHECK(esp_ok && fk_rage_calls == calls0 + 1 && fk_rage_self == (uint32_t)ror && approx(rage, 0.9f),
			"bull rush cost -0.33: the game's add_rage ran (returned through the trampoline), stack balanced, rage back to 0.9");
		add(game::kAddRage, ror, -0.03f * 0.016f);
		CHECK(approx(rage, 0.9f), "drain per frame: blocked");
		add(game::kAddRage, ror, 0.2f);
		CHECK(approx(rage, 1.1f), "gain +0.2 from a hit: rage 1.1 (gains are not touched)");
		add(game::kAddRage, ror, 1.0f);
		CHECK(rage == 1.4f, "gain +1.0: clamped by the game at max 1.4");
		at<float>(mem(ror) + 0x13C) = 2.25f; // in uber rage
		const int ended0 = fk_uber_ended;
		add(game::kAddRage, ror, -0.08f * 0.016f);
		CHECK(rage == 1.4f && fk_uber_ended == ended0 && at<float>(mem(ror) + 0x13C) == 2.25f, "uber-rage drain: blocked, uber rage goes on");
		add(game::kAddRage, ror, -5.0f);
		CHECK(rage == 1.4f, "a decrease larger than the meter: value restored to 1.4");
		at<float>(mem(ror) + 0x13C) = 1.0f;
		// add_electrify_power: Rorschach's own +0x12C is not his meter (type 0): never touched by the hook
		at<float>(mem(ror) + 0x12C) = 0.5f; at<float>(mem(ror) + 0x130) = 1.0f;
		add(game::kAddElec, ror, -0.04f);
		CHECK(esp_ok && fk_elec_calls == 1 && approx(at<float>(mem(ror) + 0x12C), 0.46f),
			"add_electrify_power on Rorschach (type 0): his +0x12C is lowered as the game does (not his meter)");
		at<float>(mem(ror) + 0x12C) = 0.25f; at<float>(mem(ror) + 0x130) = 0.0f;
		// Nite Owl, AI partner: not covered until "Infinite rage / charge (AI partner)"
		charge = 0.8f;
		add(game::kAddElec, nite, -0.04f);
		CHECK(esp_ok && approx(charge, 0.76f), "AI partner Nite Owl, partner box off: block cost -0.04 lowers charge 0.8 -> 0.76");
		call_cost(game::kCostGrenade1, mem(nite), 0.43f);
		CHECK(approx(charge, 0.43f) && cost_regs_ok(game::kCostGrenade1, mem(nite)),
			"partner box off: grenade cost store goes through the thunk and stores 0.43; registers, CF, x87 depth, stack kept");
		charge = 0.8f;
		tick("Infinite rage / charge (AI partner)");
		add(game::kAddElec, nite, -0.04f);
		CHECK(esp_ok && approx(charge, 0.8f), "partner box on: block cost blocked, charge stays 0.8");
		add(game::kAddElec, nite, 0.5f);
		CHECK(approx(charge, 1.3f), "charge refill +0.5: 1.3 (gains are not touched)");
		// the four direct cost stores (cur - cost, then the clamped value)
		charge = 1.3f;
		call_cost(game::kCostGrenade1, mem(nite), 1.3f - 0.33f);
		bool regs = cost_regs_ok(game::kCostGrenade1, mem(nite));
		call_cost(game::kCostGrenade2, mem(nite), 1.3f - 0.33f);
		regs &= cost_regs_ok(game::kCostGrenade2, mem(nite));
		CHECK(approx(charge, 1.3f) && regs, "grenade cost 0.33 (both stores 0x6A6352 / 0x6A637B): skipped, charge stays 1.3; registers, CF, x87 depth, stack kept");
		call_cost(game::kCostArmour1, mem(nite), 0.3f);
		regs = cost_regs_ok(game::kCostArmour1, mem(nite));
		call_cost(game::kCostArmour2, mem(nite), 0.3f);
		regs &= cost_regs_ok(game::kCostArmour2, mem(nite));
		CHECK(approx(charge, 1.3f) && regs, "armour cost 1.0 (both stores 0x6A717C / 0x6A71AA, edi = members): skipped, charge stays 1.3");
		call_cost(game::kCostArmour1, mem(nite), 1.5f);
		CHECK(approx(charge, 1.5f), "a store that raises the charge is written");
		// not eligible: an enemy (not in the playable list), even with a player controller and a rage meter
		{
			const uintptr_t e = enemies[3];
			const int32_t t0 = at<int32_t>(mem(e) + 0); const uint32_t c0 = at<uint32_t>(mem(e) + 0x88);
			at<int32_t>(mem(e) + 0) = 0; at<uint32_t>(mem(e) + 0x88) = (uint32_t)heap(16);
			at<float>(mem(e) + 0x134) = 0.9f; at<float>(mem(e) + 0x140) = 1.4f;
			add(game::kAddRage, e, -0.33f);
			CHECK(esp_ok && approx(at<float>(mem(e) + 0x134), 0.57f), "an enemy's add_rage (not a playable hero): not blocked");
			at<int32_t>(mem(e) + 0) = 1; at<float>(mem(e) + 0x12C) = 0.9f; at<float>(mem(e) + 0x130) = 1.4f;
			call_cost(game::kCostGrenade1, mem(e), 0.57f);
			CHECK(approx(at<float>(mem(e) + 0x12C), 0.57f), "an enemy's cost store: written");
			at<int32_t>(mem(e) + 0) = t0; at<uint32_t>(mem(e) + 0x88) = c0;
		}
		call_cost(game::kCostGrenade1, mem(ror), 0.1f); // Rorschach's +0x12C through a cost store (type 0): written
		CHECK(approx(at<float>(mem(ror) + 0x12C), 0.1f), "Rorschach's +0x12C through a cost store (type 0, not his meter): written");
		at<float>(mem(ror) + 0x12C) = 0.25f;
		// meter not unlocked (max 0): nothing is held
		rmax = 0.0f; rage = 0.0f;
		add(game::kAddRage, ror, 0.3f);
		CHECK(rage == 0.0f, "max 0 (not unlocked): the game's clamp keeps 0, the hook adds nothing");
		rmax = 1.4f; rage = 0.9f;
		frame(1);
		draw("", "", true);
		CHECK(drew("Code hooks: code hooks installed (add_rage, add_electrify_power, grenade and armour costs). Decreases blocked: rage 4, charge 1, grenade costs 1, armour costs 1."),
			"overlay shows the hook counters (rage 4, charge 1, grenade 1, armour 1)");
		draw("Write one status line now", "", false);
		frame(1);
		CHECK(log_has("meter=1(full=0, hooks on, blocked rage 4 charge 1 grenade 1 armour 1)"), "status line shows the hook counters");
		{
			std::string why;
			const bool ok = status_block_ok(why);
			int n = 0;
			const size_t mx = status_max_len(&n);
			CHECK(ok && mx < 1023, "0.2.0-preview7 (MAJ-1): 'Write one status line now' writes one STATUS line per group, the last with selftest=; "
				"longest STATUS line %u characters (< 1023) [%s]", (unsigned)mx, why.c_str());
		}
		// 0.2.0-preview7 (review findings MIN-5, MIN-11): the same four stores with the x87 stack FULL (7 game values under the stored
		// one): the filter must not touch the x87 stack at all (integer compare), so all 7 survive bit-exactly, no stack fault
		auto deep_cost = [&](uintptr_t site, float value) {
			memset(fk_deep_out, 0, sizeof(fk_deep_out));
			call_cost_deep(site, mem(nite), value);
			return deep_ok(7) && cost_regs_ok(site, mem(nite));
		};
		const uintptr_t cost_sites[4] = { game::kCostGrenade1, game::kCostGrenade2, game::kCostArmour1, game::kCostArmour2 };
		{
			bool blocked_ok = true, taken_ok = true;
			for (uintptr_t cs : cost_sites)
			{
				charge = 1.3f;
				blocked_ok &= deep_cost(cs, 0.9f) && approx(charge, 1.3f);
				charge = 1.3f;
				taken_ok &= deep_cost(cs, 1.45f) && approx(charge, 1.45f);
			}
			CHECK(blocked_ok, "0.2.0-preview7 (MIN-5): box on, store blocked (0.9 < 1.3), 8 live x87 registers: charge stays 1.3; the 7 markers bit-exact, no stack fault, "
				"registers / CF / esp kept (all four sites)");
			CHECK(taken_ok, "0.2.0-preview7 (MIN-5): box on, store taken (1.45 > 1.3), 8 live x87 registers: 1.45 stored; markers, status word and registers kept (all four sites)");
			// 0.2.0-preview7 (review follow-up to MIN-11): the cost thunk keeps EFLAGS: every status flag set (0x8D5) and every one clear
			bool fl_ok = true;
			for (uint32_t fl : { 0x8D5u, 0x000u })
			{
				fk_cc_fl_in = fl;
				for (uintptr_t cs : cost_sites)
				{
					charge = 1.3f;
					fl_ok &= deep_cost(cs, 0.9f) && approx(charge, 1.3f);
					charge = 1.3f;
					fl_ok &= deep_cost(cs, 1.45f) && approx(charge, 1.45f);
				}
			}
			fk_cc_fl_in = 0x8D5;
			CHECK(fl_ok, "0.2.0-preview7 (MIN-11): box on, the four cost thunks (blocked and taken) keep CF PF AF ZF SF OF, all set and all clear");
			charge = 1.3f;
		}

		printf("== infinite rage / charge: 'Also keep full' fallback (v0.1.2 behaviour) and the armour box\n");
		untick("Infinite rage / charge (AI partner)");
		at<float>(mem(ror) + 0x134) = 0.2f; at<float>(mem(nite) + 0x12C) = 0.1f;
		frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 0.2f, "main box alone: rage not filled");
		tick("Also keep full (fallback)");
		CHECK(at<float>(mem(ror) + 0x134) == 1.4f, "player Rorschach (type 0): rage +0x134 0.2 -> max 1.4 (+0x140)");
		CHECK(at<float>(mem(ror) + 0x12C) == 0.25f && at<float>(mem(ror) + 0x130) == 0.0f, "Rorschach's charge fields untouched");
		CHECK(at<float>(mem(nite) + 0x12C) == 0.1f, "AI partner Nite Owl left alone by default");
		tick("Infinite rage / charge (AI partner)");
		CHECK(at<float>(mem(nite) + 0x12C) == 1.6f, "with 'also the AI partner': Nite Owl (type 1) charge +0x12C 0.1 -> max 1.6 (+0x130)");
		CHECK(at<float>(mem(nite) + 0x134) == 0.33f && at<float>(mem(nite) + 0x140) == 0.0f, "Nite Owl's rage fields untouched");
		CHECK(at<float>(mem(nite) + 0x128) == 0.5f, "electric armour left alone while its option is off");
		tick("Keep Nite Owl's electric armour up (once he switches it on)");
		CHECK(at<float>(mem(nite) + 0x128) == 1.6f, "electric armour (active, 0.5) kept at 1.6");
		at<float>(mem(nite) + 0x128) = 0.0f; frame(1);
		CHECK(at<float>(mem(nite) + 0x128) == 0.0f, "armour not switched on (0): not started by the add-on");
		at<float>(mem(ror) + 0x134) = 0.5f; frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 1.4f, "rage spent (0.5): full again next frame");
		at<float>(mem(ror) + 0x140) = 0.0f; at<float>(mem(ror) + 0x134) = 0.0f; frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 0.0f, "max 0 (not unlocked yet): nothing written");
		at<float>(mem(ror) + 0x140) = 12.0f; frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 0.0f, "max 12 (outside 0..10, garbage): nothing written");
		at<float>(mem(ror) + 0x140) = 2.4f; frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 2.4f, "max 2.4 (all upgrades): rage 2.4");
		draw("", "", true);
		CHECK(drew("Rage meter 2.40 / 2.40") && drew("Charge meter 1.60 / 1.60"), "status panel shows each hero's meter value / max");
		untick("Also keep full (fallback)");
		at<float>(mem(ror) + 0x134) = 0.7f; frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 0.7f, "fallback unticked: no per-frame write any more");
		untick("Keep Nite Owl's electric armour up (once he switches it on)");
		untick("Infinite rage / charge (AI partner)");

		printf("== infinite rage / charge: untick the main box\n");
		log_mark();
		untick(kMain);
		rage = 0.9f;
		add(game::kAddRage, ror, -0.33f);
		CHECK(esp_ok && approx(rage, 0.57f), "unticked: add_rage lowers rage again (0.9 -> 0.57)");
		charge = 0.8f;
		call_cost(game::kCostGrenade1, mem(nite), 0.47f);
		CHECK(approx(charge, 0.47f), "unticked: grenade cost store writes again");
		{
			bool off_ok = true;
			for (uintptr_t cs : cost_sites)
			{
				charge = 0.8f;
				off_ok &= deep_cost(cs, 0.45f) && approx(charge, 0.45f);
			}
			CHECK(off_ok, "0.2.0-preview7 (MIN-5): box off, 8 live x87 registers: the four stores write 0.45; markers, status word and registers kept");
		}
		CHECK(at<uint8_t>(game::kAddRage) == 0xE9 && at<uint8_t>(game::kCostArmour2) == 0xE8, "unticked: hooks stay installed (until unload), inactive");
		CHECK(log_has("Infinite rage / charge hooks since last summary: add_rage x") && log_has("Infinite rage / charge OFF"),
			"summary of the hook counters and 'OFF' logged");
		at<float>(mem(ror) + 0x134) = 0.3f; frame(1);
		CHECK(at<float>(mem(ror) + 0x134) == 0.3f, "unticked: the meter is no longer written");
		// keep the patched bytes for the stale-patch test after unload
		for (int i = 0; i < 6; ++i) memcpy(g_meter_patched[i], reinterpret_cast<void *>(sites[i]), 6);
	}

	printf("== freeze while menu open\n");
	draw("Freeze the game while this menu is open", "", true);
	open_overlay(nullptr, true, 0); frame(1);
	CHECK(at<float>(scene + 0x2E0) == 0.0f, "menu open -> +0x2E0 = 0");
	open_overlay(nullptr, false, 0); frame(1);
	CHECK(at<float>(scene + 0x2E0) == 0.5f, "menu closed -> back to slow-motion 0.5");

	printf("== co-op (game mode 3): slow motion and freeze are ignored, speed goes back to 1.0\n");
	at<int32_t>(mem(projlib) + 0xAC) = 3; frame(1);
	CHECK(at<float>(scene + 0x2E0) == 1.0f, "co-op -> +0x2E0 back to 1.0 although slow motion is ticked");
	open_overlay(nullptr, true, 0); frame(1);
	CHECK(at<float>(scene + 0x2E0) == 1.0f, "co-op + menu open -> no freeze");
	draw("", "", true);
	CHECK(drew("Co-op game: game speed and freeze are switched off"), "overlay explains the co-op block");
	open_overlay(nullptr, false, 0);
	at<int32_t>(mem(projlib) + 0xAC) = 0; at<int32_t>(mem(projlib) + 0xB0) = 3; frame(1);
	CHECK(at<float>(scene + 0x2E0) == 1.0f, "co-op through g_iOverrideGameMode (+0xB0) also blocks");
	at<int32_t>(mem(projlib) + 0xAC) = 1; at<int32_t>(mem(projlib) + 0xB0) = 0; frame(1);
	CHECK(at<float>(scene + 0x2E0) == 0.5f, "back to single player -> slow motion 0.5 again");
	draw("", "", true);
	CHECK(!drew("Co-op game:"), "co-op note gone in single player");

	printf("== Bordello in-memory hook, called like the game calls it (__thiscall, 1 stack arg)\n");
	auto slot_fn = (ReadHeader_t)(uintptr_t)at<uint32_t>(0x00A35F44);
	FakeFragment fe, fs, fother;
	std::vector<uint8_t> ef = read_file(enemies_path), sf = read_file(sound_path);
	CHECK(make_fragment(ef, fe) && make_fragment(sf, fs), "fragments rebuilt from the extracted files (%zu, %zu bytes)", ef.size(), sf.size());
	{
		std::vector<uint8_t> tweaked = ef;
		tweaked[43677] = 0x23; // first patched byte (file offset 43677 = stream 43624)
		FakeFragment ft; make_fragment(tweaked, ft); fother = ft;
	}
	volatile uint32_t esp_before, esp_after;
	asm volatile("mov %%esp, %0" : "=r"(esp_before));
	slot_fn((void *)fe.frag, (void *)0x1234);
	asm volatile("mov %%esp, %0" : "=r"(esp_after));
	CHECK(esp_before == esp_after, "stack balanced after the hook (ret 4 honoured)");
	int d = count_diff(fe.stream, current_stream(fe));
	CHECK(d == 103, "Enemies: %d bytes changed (expected 103 = 59 x 1 + 11 x 4)", d);
	frame(1);
	draw("", "", true);
	CHECK(drew("Last Bordello load: original blocks + in-memory patch applied"), "overlay: Enemies patched -> 'original blocks + in-memory patch applied'");
	slot_fn((void *)fs.frag, nullptr);
	d = count_diff(fs.stream, current_stream(fs));
	CHECK(d == 10, "Sound: %d bytes changed (expected 10)", d);
	std::vector<uint8_t> before = current_stream(fother);
	slot_fn((void *)fother.frag, nullptr);
	CHECK(count_diff(before, current_stream(fother)) == 0, "Enemies with one unexpected value: refused, nothing written");
	frame(1);
	draw("", "", true);
	CHECK(drew("Last Bordello load: original blocks (in-memory patch: refused, data not as expected)"), "overlay: refused Enemies -> 'in-memory patch: refused'");
	before = current_stream(fe);
	log_mark();
	slot_fn((void *)fe.frag, nullptr);
	CHECK(count_diff(before, current_stream(fe)) == 0, "already-patched Enemies (= the Dominatrix_3 block's content): nothing written");
	CHECK(log_has("Bordello Enemies: block already contains the Bordello change") && !log_has("WARN"), "logged as 'block already contains the Bordello change', not as an error");
	frame(1);
	draw("", "", true);
	CHECK(drew("Enemies file: block already contains the Bordello change") && drew("Sound file: patched (3 values)"),
		"overlay shows one result line per file (Enemies and Sound)");
	CHECK(drew("Last Bordello load: original blocks (in-memory patch: already present)"),
		"overlay: Enemies that already hold the change (no D3 header) -> 'in-memory patch: already present', not 'applied'");
	{
		FakeFragment fx; // an unrelated 1-part fragment
		uintptr_t mpb = heap(0x24), part = heap(0x10); uint8_t *data = (uint8_t *)malloc(100); memset(data, 0x22, 100);
		at<uint32_t>(part + 8) = 100; at<uint32_t>(part + 0xC) = (uint32_t)(uintptr_t)data; at<uint32_t>(mpb + 4) = (uint32_t)part;
		fx.frag = heap(0x100); at<uint32_t>(fx.frag + 0x90) = (uint32_t)mpb;
		slot_fn((void *)fx.frag, nullptr);
		int changed = 0; for (int i = 0; i < 100; ++i) changed += data[i] != 0x22;
		CHECK(changed == 0, "unrelated fragment untouched");
	}

	printf("== eyelash hook (VertexBuffer_Dx9::ReadStream, __thiscall, 2 stack args)\n");
	VbRead_t lash_hook = (VbRead_t)(uintptr_t)at<uint32_t>(0x009ED248);
	{
		auto expect = [](const uint8_t (*uv_new)[4], const std::vector<uint8_t> &src) {
			std::vector<uint8_t> e = src;
			for (int k = 0; k < 72; ++k) memcpy(&e[k * 56 + 24], uv_new[k], 4);
			return e;
		};
		const std::vector<uint8_t> srcA = vb_bytes(lash::kLashOrigA, 72, 56), srcB = vb_bytes(lash::kLashOrigB, 72, 56);
		const uintptr_t vb = make_vb(56, 72, 6);
		VbCall r = call_vb(lash_hook, vb, srcA, true);
		CHECK(r.esp_ok && fk_vb_calls == 1, "original ReadStream ran first (fake body reached through the real prologue), stack balanced (ret 8)");
		CHECK(r.sys == expect(lash::kLashNewA, srcA), "table A: system copy staging[1] has the restored UVs, every other byte unchanged");
		CHECK(r.locked == r.sys, "table A: the locked VB copy staging[0] received the same bytes");
		r = call_vb(lash_hook, vb, srcB, false);
		CHECK(r.sys == expect(lash::kLashNewB, srcB), "table B with staging[0] == null: system copy restored, no write through null");
		r = call_vb(lash_hook, make_vb(56, 72, 4), srcA, true);
		CHECK(r.sys == srcA && r.locked == srcA, "format 4 (also stride 56): untouched");
		r = call_vb(lash_hook, make_vb(56, 71, 6), vb_bytes(lash::kLashOrigA, 71, 56), true);
		CHECK(r.sys == vb_bytes(lash::kLashOrigA, 71, 56), "71 vertices: untouched");
		r = call_vb(lash_hook, make_vb(44, 72, 6), vb_bytes(lash::kLashOrigA, 72, 44), true);
		CHECK(r.sys == vb_bytes(lash::kLashOrigA, 72, 44), "stride 44: untouched");
		const std::vector<uint8_t> restored = expect(lash::kLashNewA, srcA);
		log_mark();
		r = call_vb(lash_hook, vb, restored, true);
		CHECK(r.sys == restored && log_has("matches neither table"), "already restored data: left unchanged, counted and logged as 'no match'");
		VbThreadArg ta; ta.fn = lash_hook; ta.vb = vb; ta.src = srcA;
		HANDLE th = CreateThread(nullptr, 0, &vb_thread, &ta, 0, nullptr);
		WaitForSingleObject(th, 10000); CloseHandle(th);
		CHECK(ta.out.sys == expect(lash::kLashNewA, srcA) && ta.out.locked == ta.out.sys, "on another thread: table A restored as well");
		draw("", "", true);
		CHECK(drew("Restored this session: table A 2, table B 1 (no match 1)"), "overlay shows the eyelash counters");
		CHECK(log_has("Lashes: eyelash UVs restored, table A (VB 0x"), "one info line per restored buffer");
		// 0.2.0-preview7 (review findings MIN-6, NIT-3): only the first buffer that matches neither table is a WARN; the rest are
		// counted and summed up from 'present' (INFO, at most every 10 s); a buffer without the VB magic 0x12345678 at +0x30 is not one
		log_mark();
		const long nm0 = counter("lash_nomatch");
		r = call_vb(lash_hook, vb, restored, true);
		CHECK(r.sys == restored && counter("lash_nomatch") == nm0 + 1 && nm0 == 1 && !log_has("matches neither table"),
			"0.2.0-preview7 (MIN-6): a second no-match buffer: left unchanged, counted (%ld), no second WARN", counter("lash_nomatch"));
		frame(1);
		CHECK(log_has("| INFO  | Lashes: 1 more 72-vertex format-6 buffers matched neither table since the last note (only the first is logged as a warning)."),
			"0.2.0-preview7 (MIN-6): 'present' notes the count once (INFO)");
		log_mark();
		frame(1);
		CHECK(!log_has("matched neither table since the last note"), "no new no-match buffer: no further note");
		{
			const uintptr_t vbm = make_vb(56, 72, 6);
			at<uint32_t>(vbm + 0x30) = 0x12345679;
			const long a0 = counter("lash_a"), n0 = counter("lash_nomatch");
			r = call_vb(lash_hook, vbm, srcA, true);
			CHECK(r.sys == srcA && r.locked == srcA && counter("lash_a") == a0 && counter("lash_nomatch") == n0,
				"0.2.0-preview7 (NIT-3): stride 56 / 72 vertices / format 6 but +0x30 is not the VB magic 0x12345678: untouched, not counted");
		}
	}

	printf("== 0.2.0-preview7 (MIN-11): ReadHeader / ReadStream hooks on a loader thread while 'present' ticks and unticks the Bordello box\n");
	{
		HookThr *ht = new HookThr();
		CHECK(make_fragment(ef, ht->ff), "a fresh copy of the real Enemies fragment for the loader thread");
		for (auto &pp : ht->ff.parts) ht->orig_parts.push_back(std::vector<uint8_t>(pp.first, pp.first + pp.second));
		ht->orig_stream = current_stream(ht->ff);
		slot_fn((void *)ht->ff.frag, nullptr); // box ticked: the reference result
		ht->want_stream = current_stream(ht->ff);
		ht->srcA = vb_bytes(lash::kLashOrigA, 72, 56);
		ht->wantA = ht->srcA;
		for (int k = 0; k < 72; ++k) memcpy(&ht->wantA[k * 56 + 24], lash::kLashNewA[k], 4);
		ht->vb = make_vb(56, 72, 6);
		*fk_vb_src = ht->srcA; // the fake ReadStream's 'stream' (only the loader thread reads it meanwhile)
		CHECK(count_diff(ht->orig_stream, ht->want_stream) == 103, "reference: the box-on result changes 103 bytes");
		const long p0 = counter("bordello_patched"), r0 = counter("bordello_refused"), o0 = counter("bordello_offnotes");
		HANDLE th = CreateThread(nullptr, 0, &hook_thread, ht, 0, nullptr);
		const ULONGLONG t_end = GetTickCount64() + 2000;
		int toggles = 0;
		bool on = true;
		while (GetTickCount64() < t_end)
		{
			on = !on;
			if (on) tick(kBordello); else untick(kBordello);
			++toggles;
		}
		InterlockedExchange(&ht->stop, 1);
		const bool joined = WaitForSingleObject(th, 20000) == WAIT_OBJECT_0;
		CloseHandle(th);
		if (!on) tick(kBordello);
		frame(1);
		const long dp = counter("bordello_patched") - p0, dr = counter("bordello_refused") - r0, dof = counter("bordello_offnotes") - o0;
		printf("  info : loader thread: %ld fragment calls (%ld patched, %ld untouched, %ld partial), %ld VB calls (%ld fixed, %ld untouched, %ld bad); %d box toggles\n",
			ht->calls, ht->patched, ht->untouched, ht->partial, ht->vb_calls, ht->vb_fixed, ht->vb_untouched, ht->vb_bad, toggles);
		CHECK(joined && ht->calls > 10 && toggles > 10 && ht->partial == 0 && ht->patched > 0 && ht->untouched > 0,
			"every fragment is either untouched or has all 70 values patched (never partial): %ld patched, %ld untouched", ht->patched, ht->untouched);
		CHECK(ht->vb_bad == 0 && ht->vb_calls == ht->calls && ht->vb_fixed + ht->vb_untouched == ht->vb_calls,
			"every lash buffer is either untouched or fully restored (system and locked copies): %ld fixed, %ld untouched", ht->vb_fixed, ht->vb_untouched);
		CHECK(dp == ht->patched && dr == 0 && dof == ht->untouched && dp + dr + dof == ht->calls,
			"the hook's own counters add up: patched %ld + refused %ld + off-notes %ld = %ld calls", dp, dr, dof, ht->calls);
		CHECK(at<uint32_t>(0x00A35F44) == (uint32_t)(uintptr_t)slot_fn && at<uint32_t>(0x009ED248) >= addon_lo && at<uint32_t>(0x009ED248) < addon_hi,
			"after the run: box ticked again, both slots point into the add-on");
	}

	// build 11: the Bordello box changes the D3 source only at the main menu (ProjectLib g_iGameMode 4); the loader tests below run there.
	at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1);
	printf("== Dominatrix_3 loader: files that must be refused (the game's blocks stay in use)\n");
	{
		struct Bad { const char *fixture, *log; } bad[] = {
			{ "d3_badsize", "bordello_d3.block_h_z is " },
			{ "d3_nomarker", "header has no Dominatrix_3 marker (TwilightLadyHair_D3.model)" },
			{ "d3_pair", "header and stream do not belong together (TOC stream end" },
		};
		for (const Bad &b : bad)
		{
			untick(kBordello);
			CHECK(use_fixture(b.fixture), "fixture %s in place", b.fixture);
			log_mark();
			tick(kBordello);
			CHECK(log_has(b.log) && code_is(game::kFileBufferCtor, game::kSigFileBufferCtor.bytes, 16) && at<uint32_t>(0x00A35F44) != 0x0054306D,
				"%s: refused ('%s'), 0x440E45 not patched, in-memory patch hook still on", b.fixture, b.log);
		}
		untick(kBordello);
		const char *good = have_real ? "d3_real" : "d3_valid";
		CHECK(use_fixture(good), "fixture %s in place", good);
		at<uint32_t>(game::kDirMapCount) = 3 | 0x5000000; // a dir_map entry 'z:\' would rewrite the install path
		log_mark();
		tick(kBordello);
		CHECK(log_has("directory mapping 'z:\\' would rewrite the install path") && code_is(game::kFileBufferCtor, game::kSigFileBufferCtor.bytes, 16),
			"directory mapping that matches the install path: refused");
		untick(kBordello);
		at<uint32_t>(game::kDirMapCount) = 2 | 0x5000000;
		{
			// 0.2.0-preview7 (review finding NIT-7): the cost of one dir-map entry with a 40-character prefix that does not match, as range
			// checks and VirtualQuery calls of a whole validation (both runs end at the archive-miss self-test, after the dir-map step)
			fk_lk_hit = 1;
			auto rq_calls = (long (*)())GetProcAddress(addon, "wm_test_range_checks");
			long rq_d = 0;
			auto run = [&]() { log_mark(); const long v0 = vq_calls(), r0 = rq_calls ? rq_calls() : 0; tick(kBordello);
				const long d = vq_calls() - v0; rq_d = rq_calls ? rq_calls() - r0 : -1; untick(kBordello);
				return log_has("archive lookup unexpectedly matched") ? d : -1000000L; };
			const long base1 = run(); const long rq_b1 = rq_d;
			const long base2 = run(); const long rq_b2 = rq_d;
			const uint32_t keep_len = at<uint32_t>(dirmap + 0x40), keep_pre = at<uint32_t>(dirmap + 0x44);
			char *long_pre = reinterpret_cast<char *>(heap(64));
			strcpy(long_pre, "q:\\some\\other\\folder\\not\\the\\install\\xyz"); // 40 characters
			at<uint32_t>(dirmap + 0x40) = (uint32_t)strlen(long_pre); at<uint32_t>(dirmap + 0x44) = (uint32_t)(uintptr_t)long_pre;
			at<uint32_t>(game::kDirMapCount) = 3 | 0x5000000;
			const long with = run(); const long rq_w = rq_d;
			at<uint32_t>(dirmap + 0x40) = keep_len; at<uint32_t>(dirmap + 0x44) = keep_pre;
			at<uint32_t>(game::kDirMapCount) = 2 | 0x5000000;
			fk_lk_hit = 0;
			const long extra = with - (base1 > base2 ? base1 : base2), rq_extra = rq_w - (rq_b1 > rq_b2 ? rq_b1 : rq_b2);
			CHECK(rq_calls && strlen(long_pre) == 40 && base1 >= 0 && base2 >= 0 && with >= 0 && rq_b1 == rq_b2 && rq_extra <= 3 && extra <= 1,
				"NIT-7: a dir-map entry with a 40-character prefix costs %ld range check(s) in the validation (at most 3; build 6: 43) "
				"and %ld VirtualQuery call(s) (the per-frame region cache answers the rest, before and after) "
				"(validation without it: %ld / %ld checks, %ld / %ld VirtualQuery; with it: %ld, %ld)", rq_extra, extra, rq_b1, rq_b2, base1, base2, rq_w, with);
		}
		fk_lk_hit = 1;
		log_mark();
		tick(kBordello);
		CHECK(log_has("archive lookup unexpectedly matched") && code_is(game::kFileBufferCtor, game::kSigFileBufferCtor.bytes, 16),
			"ArchiveLookup finding the install path (hash collision): refused");
		untick(kBordello);
		fk_lk_hit = 0;
		at<int32_t>(game::kArchiveCount) = 0; // archives not mounted yet: refused now, checked again by itself
		log_mark();
		tick(kBordello);
		CHECK(log_has("the game has not mounted its archives yet; checking again in 5 s.") && code_is(game::kFileBufferCtor, game::kSigFileBufferCtor.bytes, 16),
			"archives not mounted yet: refused for now");
		at<int32_t>(game::kArchiveCount) = 1;
		log_mark();
		for (int i = 0; i < 70 && !log_has("FileBuffer hook at 0x440E45 installed"); ++i) { Sleep(100); frame(1); }
		CHECK(log_has("FileBuffer hook at 0x440E45 installed") && at<uint8_t>(game::kFileBufferCtor) == 0xE9,
			"5 s later, with the box still ticked: validated and installed without a new tick");
		untick(kBordello);
	}

	printf("== Dominatrix_3 loader: valid files, hook installed, redirect\n");
	{
		// eyelash hook off while unticked
		const std::vector<uint8_t> srcA = vb_bytes(lash::kLashOrigA, 72, 56);
		CHECK(at<uint32_t>(0x009ED248) == 0x00454216, "unticked: slot 0x9ED248 back to 0x00454216");
		VbCall r = call_vb(lash_hook, make_vb(56, 72, 6), srcA, true);
		CHECK(r.sys == srcA, "unticked: a call that was already inside the hook leaves the data alone (g_lash_on = 0)");

		log_mark();
		tick(kBordello);
		CHECK(!log_has("files OK") && log_has("Dominatrix_3: armed (Bordello toggle ON)"), "re-tick: the cached validation is used, armed");
		CHECK(fk_lk_calls >= 2 && fk_lk_ret == 0x0043F9AB && (std::string(fk_lk_last) == want_s), "ArchiveLookup was asked for both install paths through its real entry (returned into 0x43F9AB)");
		CHECK(at<uint8_t>(game::kFileBufferCtor) == 0xE9 && rel_target(game::kFileBufferCtor) >= addon_lo && rel_target(game::kFileBufferCtor) < addon_hi &&
			code_is(game::kFileBufferCtor + 5, game::kSigFileBufferCtor.bytes + 5, 11), "0x440E45: E9 -> add-on stub (0x%08X), bytes 5..15 untouched",
			(unsigned)rel_target(game::kFileBufferCtor));
		CHECK(prot_of(game::kFileBufferCtor) == PAGE_EXECUTE_READ, "0x440E45 page protection restored");
		if (have_real)
			CHECK((log_text().find("files OK: bordello_d3.block_h_z 55117965 B, bordello_d3.block_s_z 86090563 B, 2293 assets / 583 streams, D3 marker found") != std::string::npos ||   /* v0.1.2 data (+Dominatrix1 sheet) */
			       log_text().find("files OK: bordello_d3.block_h_z 55117929 B, bordello_d3.block_s_z 86090563 B, 2293 assets / 583 streams, D3 marker found") != std::string::npos ||    /* v0.1.3 data = July build */
			       log_text().find("files OK: bordello_d3.block_h_z 55117932 B, bordello_d3.block_s_z 86090563 B, 2293 assets / 583 streams, D3 marker found") != std::string::npos),    /* v0.1.4 data: chunked at element boundaries */
				"real D3 pair (v0.1.2, v0.1.3 or v0.1.4 data): sizes, 2293 assets / 583 streams and the marker read from the real header");
		{
			WIN32_FILE_ATTRIBUTE_DATA fa = {};
			const bool got = GetFileAttributesExA("watchmen_menu_data\\bordello_d3.block_h_z", GetFileExInfoStandard, &fa);
			const unsigned long long hs = got ? ((unsigned long long)fa.nFileSizeHigh << 32 | fa.nFileSizeLow) : 0;
			const bool defective = hs == 55117965ULL || hs == 55117929ULL;
			draw("", "", true);
			CHECK(drew(kD3DefectLine) == defective && (log_text().find("cut Dominatrix_5's skin settings") != std::string::npos) == defective, /* logged at validation */
				"%s D3 data (block_h_z %llu B): known-defective warning %s", defective ? "v0.1.2 / v0.1.3" : have_real ? "v0.1.4" : "synthetic", hs,
				defective ? "shown (yellow line + WARN)" : "not shown");
		}

		bool ok;
		const char *p = (const char *)call_ctor(kHeaderName, 0x21, ok);
		CHECK(ok, "ctor through the stub: this, flags, eax 0x9BD401 and the return into 0x440E4F all correct; stack balanced (ret 0xC)");
		CHECK(p && want_h == p, "Bordello header (flags 0x21) -> %s", p ? p : "(null)");
		for (int i = 0; i < 3; ++i) p = (const char *)call_ctor(kStreamName, 0x21, ok);
		CHECK(ok && p && want_s == p, "Bordello stream (backslashes, upper case) -> the add-on's block_s_z (3 opens)");
		const char *other = "/derived_pc/levels/game_levels_part2/nightclub/nightclub.block_h_z";
		CHECK(call_ctor(other, 0x21, ok) == other && ok, "another level's block: path untouched");
		const char *longer = "/derived_pc/levels/game_levels_part2/bordello/bordello.block_h_zz";
		CHECK(call_ctor(longer, 0x21, ok) == longer, "bordello.block_h_zz (longer name): untouched");
		CHECK(call_ctor(kHeaderName, 0x22, ok) == kHeaderName && ok, "Bordello header with flags 0x22 (write): left to the game");
		log_mark();
		frame(1);
		CHECK(log_has("Dominatrix_3: Bordello header #1 opened from ") && log_has("(D3 build); its stream follows it."), "log: header #1 from the D3 build");
		CHECK(log_has("Dominatrix_3: 3 Bordello stream opens served from bordello_d3.block_s_z (total 3)."), "log: 3 stream opens from block_s_z");
		CHECK(log_has("1 Bordello block open(s) with unexpected flags were left to the game."), "log: the flags-0x22 open");
		draw("", "", true);
		CHECK(drew("Last Bordello load: Dominatrix_3 block pair (header open #1)"), "overlay: last Bordello load = Dominatrix_3 block pair");
		slot_fn((void *)fe.frag, nullptr); // the D3 block's Enemies fragment: already holds the change
		frame(1);
		draw("", "", true);
		CHECK(drew("Last Bordello load: Dominatrix_3 block pair (header open #1)"), "its Enemies fragment ('already present') keeps the line at Dominatrix_3 block pair");

		printf("== Dominatrix_3 loader: latch rules\n");
		log_mark();
		untick(kBordello);
		CHECK(log_has("Dominatrix_3: disarmed (Bordello toggle OFF)"), "untick: disarmed");
		CHECK(at<uint8_t>(game::kFileBufferCtor) == 0xE9, "untick: the detour stays (a loaded D3 block may re-open its stream)");
		p = (const char *)call_ctor(kStreamName, 0x21, ok);
		CHECK(p && want_s == p, "stream re-open of the loaded D3 Bordello still served from block_s_z (latch, not toggle)");
		load_edge(); // 0.2.0-preview7: the retry is a new load (MIN-14: within one load the header that matches the served streams is kept)
		p = (const char *)call_ctor(kHeaderName, 0x21, ok);
		CHECK(p == kHeaderName, "next Bordello header open (retry): game.naz");
		p = (const char *)call_ctor(kStreamName, 0x21, ok);
		CHECK(p == kStreamName, "its stream: game.naz (latch now 0)");
		log_mark();
		frame(1);
		CHECK(log_has("Dominatrix_3: Bordello header #2 opened from game.naz (toggle off)."), "log: header #2 from game.naz (toggle off)");
		draw("", "", true);
		CHECK(drew("Last Bordello load: off: original blocks, unchanged (header open #2)"), "overlay: last Bordello load = off");
		CHECK(at<uint32_t>(0x00A35F44) == (uint32_t)(uintptr_t)slot_fn, "unticked: the ReadHeader hook stays in slot 0xA35F44 (watch only)");
		{
			FakeFragment fo; make_fragment(ef, fo); // original Enemies, loaded with the box off
			slot_fn((void *)fo.frag, nullptr);
			CHECK(count_diff(fo.stream, current_stream(fo)) == 0, "box off: the hook leaves an original Enemies fragment unchanged");
			frame(1);
			draw("", "", true);
			CHECK(drew("Last Bordello load: off: original blocks, unchanged (header open #2)"), "box off: its Enemies fragment -> 'off'");
		}
		{
			// 0.2.0-preview7 (review finding MIN-2): with the box off, an unrelated fragment costs at most a few VirtualQuery calls
			// (part sizes and links first, through a hook-local region cache; data pointers / writability only for the two sizes)
			auto make_parts = [&](int nparts, uint32_t size) {
				uintptr_t mpb = heap(0x24), prev = 0;
				for (int i = 0; i < nparts; ++i)
				{
					uintptr_t part = heap(0x10);
					uint8_t *data = (uint8_t *)malloc(size); memset(data, 0x22, size);
					at<uint32_t>(part + 4) = size; at<uint32_t>(part + 8) = size; at<uint32_t>(part + 0xC) = (uint32_t)(uintptr_t)data;
					if (prev) at<uint32_t>(prev) = (uint32_t)part; else at<uint32_t>(mpb + 4) = (uint32_t)part;
					prev = part;
				}
				uintptr_t frag = heap(0x100); at<uint32_t>(frag + 0x90) = (uint32_t)mpb;
				return frag;
			};
			const uintptr_t f1 = make_parts(1, 100), f30 = make_parts(30, 4000);
			const long v0 = vq_calls();
			slot_fn((void *)f1, nullptr);
			const long v1 = vq_calls();
			slot_fn((void *)f30, nullptr);
			const long v2 = vq_calls();
			printf("  info : box off, ReadHeader hook: 1-part fragment %ld VirtualQuery calls, 30-part fragment %ld\n", v1 - v0, v2 - v1);
			CHECK(v1 - v0 <= 6 && v2 - v1 <= 6, "0.2.0-preview7 (MIN-2): box off: an unrelated 1-part fragment costs %ld VirtualQuery calls, a 30-part one %ld (at most 6 each)",
				v1 - v0, v2 - v1);
		}
		log_mark();
		tick(kBordello);
		CHECK(log_has("Dominatrix_3: armed") && !log_has("files OK"), "re-tick: armed again from the cached validation");
		load_edge(); // 0.2.0-preview7: a new load (the stream above was served from game.naz in the previous one)
		p = (const char *)call_ctor(kHeaderName, 0x21, ok);
		CHECK(p && want_h == p, "header #3: the D3 file again");

		printf("== 0.2.0-preview7 (MIN-14): one load generation keeps its header / stream pair\n");
		{
			for (int i = 0; i < 2; ++i) p = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p && want_s == p, "D3 header, then 2 stream opens from block_s_z");
			const long k0 = counter("h_kept"), hd0 = counter("h_d3");
			untick(kBordello); // disarmed; no load edge
			log_mark();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			const char *ps = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p && want_h == p && ps && want_s == ps && counter("h_kept") == k0 + 1 && counter("h_d3") == hd0 + 1,
				"box unticked, no load since: a header re-open in the same load keeps the D3 header (its streams were served already); counted (%ld)", counter("h_kept"));
			frame(1);
			CHECK(log_has("| WARN  | Dominatrix_3: the engine re-opened the Bordello header within one load; the D3 header was kept so it matches the streams already served."),
				"logged once as a WARN");
			const long bs0 = counter("badflags_s_d3"), bf0 = counter("badflags");
			log_mark();
			p = (const char *)call_ctor(kStreamName, 0x22, ok);
			frame(1);
			CHECK(p == kStreamName && counter("badflags_s_d3") == bs0 + 1 &&
				log_has("| ERROR | Dominatrix_3: a Bordello stream open with unexpected flags 0x22 while the D3 header is in use was left to the game (header and stream may not match)."),
				"a stream open with flags 0x22 while the D3 header is in use: left to the game, counted on its own, logged as an ERROR");
			{ // build 8 / 0.1.6 (review B12): a HEADER open with unexpected flags drops the latch: the streams after it are the original ones
				const char *ph = (const char *)call_ctor(kHeaderName, 0x01, ok); // a read open without the binary flag
				const char *ps2 = (const char *)call_ctor(kStreamName, 0x21, ok);
				CHECK(ph == kHeaderName && ps2 == kStreamName && counter("badflags") == bf0 + 1,
					"a header READ open with flags 0x01 is left to the game AND the next stream open follows it (game.naz), not the stale D3 latch");
			}
			load_edge();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			ps = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p == kHeaderName && ps == kStreamName && counter("h_kept") == k0 + 1, "after a load edge: the header follows the box again (game.naz), its stream too");
			ps = (const char *)call_ctor(kStreamName, 0x21, ok);
			Sleep(1100); // the WARN below is written at most once a second
			tick(kBordello); // armed; no load edge
			log_mark();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			ps = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p == kHeaderName && ps == kStreamName && counter("h_kept") == k0 + 2, "the reverse: box ticked within the load: the game.naz header is kept, its streams too");
			frame(1);
			CHECK(log_has("| WARN  | Dominatrix_3: the engine re-opened the Bordello header within one load; the original header was kept so it matches the streams already served."),
				"logged (original header kept)");
			draw("Write one status line now", "", false); frame(1);
			CHECK(log_has(" d3_kept=2"), "the STATUS core line shows d3_kept=2");
			load_edge();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p && want_h == p, "next load: the D3 header (armed)");
			// 0.2.0-preview7 (review follow-up to MIN-14): the stream count covers the whole load, not only the time since the newest header
			// open: H (D3), S, H with the box still ticked (latch unchanged), untick, H -> still the D3 header, counted as kept
			const long k1 = counter("h_kept");
			ps = (const char *)call_ctor(kStreamName, 0x21, ok);
			const char *p2 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(ps && want_s == ps && p2 && want_h == p2 && counter("h_kept") == k1,
				"0.2.0-preview7: same load, D3 header, a stream, a header re-open with the box still ticked: D3 again, nothing kept (latch unchanged)");
			Sleep(1100); // the WARN below is written at most once a second
			untick(kBordello); // disarmed; no load edge
			log_mark();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			ps = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p && want_h == p && ps && want_s == ps && counter("h_kept") == k1 + 1,
				"0.2.0-preview7: then unticked, a third header open in the same load: still the D3 header (the stream before the second header open "
				"counts), its stream too; h_kept +1 (%ld)", counter("h_kept") - k1);
			frame(1);
			CHECK(log_has("| WARN  | Dominatrix_3: the engine re-opened the Bordello header within one load; the D3 header was kept so it matches the streams already served."),
				"0.2.0-preview7: logged as a WARN (D3 header kept)");
			load_edge();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p == kHeaderName, "0.2.0-preview7: next load: the box (off) applies again: game.naz header");
			tick(kBordello); // armed again, as the tests below expect
			load_edge();
			p = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p && want_h == p, "0.2.0-preview7: re-ticked, next load: the D3 header");
		}

		printf("== Dominatrix_3 loader: optional SHA-256 check (add-on thread)\n");
		draw("Verify Dominatrix_3 files (SHA-256)", "", true);
		frame(1);
		bool done = false;
		for (int i = 0; i < 1200 && !done; ++i) { Sleep(100); frame(1); draw("", "", true); done = drew("SHA-256 OK for both files") || drew("SHA-256 mismatch"); }
		CHECK(drew("SHA-256 OK for both files"), "SHA-256 of both files equals the manifest");

		printf("== build 11: inside a level the Bordello box changes the Dominatrix_3 source only after the main menu (both directions)\n");
		{
			// measured in the game: Bordello from game.naz, the box ticked, then a replay: the D3 header is read, no stream follows,
			// the load never ends; the same switch through the main menu works
			at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1); // in a level; the box is ticked and armed from the tests above
			load_edge();
			const char *p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p0 && want_h == p0, "build 11: in a level, box ticked and armed: the D3 header");
			log_mark();
			untick(kBordello);
			CHECK(log_has("Dominatrix_3: Bordello box unticked outside the main menu") && !log_has("Dominatrix_3: disarmed"),
				"build 11: unticked in a level: logged as waiting for the main menu, not disarmed");
			draw("", "", true);
			CHECK(drew("Dominatrix_3: off after you return to the main menu (Bordello loads keep the add-on's files until then)."),
				"build 11: the panel says the change waits for the main menu");
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			const char *s0 = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p0 && want_h == p0 && s0 && want_s == s0, "build 11: a replay / restart in the same level still loads the D3 header and stream");
			log_mark();
			at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1); // main menu
			CHECK(log_has("Dominatrix_3: main menu: the Bordello box change applies now; the next Bordello load uses game.naz."),
				"build 11: at the main menu the untick applies (logged)");
			draw("", "", true);
			CHECK(!drew("Dominatrix_3: off after you return to the main menu"), "build 11: the waiting line is gone");
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			s0 = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p0 == kHeaderName && s0 == kStreamName, "build 11: the next Bordello load after the main menu: game.naz header and stream");

			// the case that hung in the game: game.naz Bordello loaded, the box ticked in the level, then a replay
			at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
			log_mark();
			tick(kBordello);
			CHECK(log_has("Dominatrix_3: Bordello box ticked outside the main menu") && !log_has("Dominatrix_3: armed"),
				"build 11: ticked in a level: logged as waiting for the main menu, not armed");
			draw("", "", true);
			CHECK(drew("Dominatrix_3: applies after you return to the main menu (Bordello loads use game.naz until then; switching inside a "
				"level can hang the load)."), "build 11: the panel says so");
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			s0 = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p0 == kHeaderName && s0 == kStreamName, "build 11: the replay in the level keeps the game.naz header and stream");
			log_mark();
			at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1);
			CHECK(log_has("Dominatrix_3: main menu: the Bordello box change applies now; the next Bordello load uses the add-on's block pair."),
				"build 11: at the main menu the tick applies (logged)");
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			s0 = (const char *)call_ctor(kStreamName, 0x21, ok);
			CHECK(p0 && want_h == p0 && s0 && want_s == s0, "build 11: the next Bordello load after the main menu: the D3 header and stream");

			// untick and tick again inside one level: nothing changes, nothing is logged as waiting
			at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
			untick(kBordello);
			log_mark();
			tick(kBordello);
			CHECK(log_has("Dominatrix_3: armed (Bordello toggle ON)") && !log_has("outside the main menu"),
				"build 11: unticked and ticked again in the same level: still armed, no waiting note");
			draw("", "", true);
			CHECK(!drew("after you return to the main menu"), "build 11: no waiting line");
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p0 && want_h == p0, "build 11: the D3 header, as before");
			// the game mode not read yet (no ProjectLib, -1) is not the main menu
			at<uint32_t>(0x00E171F4) = 0; frame(1);
			untick(kBordello);
			frame(1);
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p0 && want_h == p0, "build 11: game mode unknown (no ProjectLib): the untick waits too");
			at<uint32_t>(0x00E171F4) = (uint32_t)projlib;
			at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1);
			load_edge();
			p0 = (const char *)call_ctor(kHeaderName, 0x21, ok);
			CHECK(p0 == kHeaderName, "build 11: then the main menu: game.naz");
			tick(kBordello); // armed again at the main menu, as the tests below expect
		}
	}
	at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1); // build 11: back in a level

	printf("== 0.2.0-preview3: Send logs (make a report folder)\n");
	{
		auto hold = (void (*)(int))GetProcAddress(addon, "wm_test_report_hold");
		auto clip = (void (*)(char *, int))GetProcAddress(stub, "Stub_Clipboard");
		auto clip_on = (void (*)(bool))GetProcAddress(stub, "Stub_SetClipboardSupported");
		CHECK(hold && clip && clip_on, "report test controls found (wm_test_report_hold, Stub_Clipboard, Stub_SetClipboardSupported)");
		// fake ReShade files next to the (stub) ReShade dll: ReShade.log held open for writing without write sharing, as ReShade does
		DeleteFileA("ReShade.log"); DeleteFileA("ReShade.ini"); DeleteFileA("ReShadePreset.ini");
		wtext("ReShade.log", "2026-10-09 19:59:00:000 [4242] | INFO  | Initializing crosire's ReShade version '6.8.0.2135' (32-bit) loaded from \"Z:\\d3d9.dll\" ...\r\n");
		wtext("ReShade.ini", "[GENERAL]\r\nPresetPath=.\\ReShadePreset.ini\r\n");
		wtext("KapowMultiDEDRM.exe.4242.dmp", std::string(3000, 'm'));
		HANDLE rs_held = CreateFileA("ReShade.log", GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		CHECK(rs_held != INVALID_HANDLE_VALUE, "fake ReShade.log held open for writing (share READ only), a fake crash dump, ReShade.ini; no ReShadePreset.ini");
		draw("", "", true);
		CHECK(drew("(Send logs (make a report folder))") && drew("(Send logs (make a report folder)##log)") && !drew("Report saved"),
			"the button at the top of the window and in the Log section (next to 'Write one status line now'); no result yet");
		const int n0 = count_reports();
		hold(1);
		log_mark();
		draw("Send logs (make a report folder)", "", true); frame(1); draw("", "", true);
		{
			const std::string lt = log_text().substr(g_log_mark);
			const size_t st = lt.find("| STATUS mode="), rs = lt.find("Report: started (button) on an add-on thread; folder in ");
			CHECK(st != std::string::npos && rs != std::string::npos && st < rs, "pressed: first one fresh STATUS line, then the worker starts");
			std::string why;
			const size_t snd = lt.find("| STATUS sound ");
			CHECK(status_block_ok(why) && snd != std::string::npos && snd < rs && status_max_len() < 1023,
				"0.2.0-preview7 (MAJ-1): the report's fresh STATUS record has all 8 group lines (the sound line before the worker starts) [%s]", why.c_str());
			CHECK(sadd_len(3000) == 3002 && sadd_len(10) == 12,
				"0.2.0-preview7 (MAJ-1, same bug class): a report snapshot line of 3000 characters is kept whole (%ld; was cut at 1599)", sadd_len(3000));
		}
		CHECK(drew("(working...) (disabled)") && drew("(working...##log) (disabled)") && drew("working... "), "while it runs: both buttons say 'working...' and are disabled");
		const int started = count_in_log("Report: started");
		draw("working...|working...##log", "", true); frame(2);
		CHECK(count_in_log("Report: started") == started && !log_has("already running"), "the disabled button cannot be pressed (no second start)");
		hold(0);
		bool done = false;
		for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); frame(1); draw("", "", true); done = drew("Report saved"); }
		CloseHandle(rs_held);
		const std::string rf = newest_report();
		CHECK(done && count_reports() == n0 + 1 && !rf.empty(), "done: one new report folder (%s)", rf.c_str());
		CHECK(drew("Report saved: ") && drew(("watchmen_menu_reports\\" + rf).c_str()) && drew("(Open folder##report)") && drew("(Copy path##report)") &&
			!drew("(working...)"), "panel: 'Report saved: <folder>' with 'Open folder' and 'Copy path'; the button is back");
		CHECK(log_has("| INFO  | Report saved: ") && log_has(("watchmen_menu_reports\\" + rf + " (").c_str()), "logged: Report saved: <folder>");
		const std::string t = report_file(rf, "REPORT.txt");
		CHECK(t.find("Add-on:         Watchmen Menu 0.2.0") != std::string::npos &&
			t.find("  sha256:       " + sha_hex_of(read_file(dll))) != std::string::npos, "REPORT.txt: add-on version and the sha256 of the add-on file");
		CHECK(t.find("  build check:  passed: ") != std::string::npos && t.find("code section CRC32") != std::string::npos &&
			t.find("  sha256:       " + sha_hex_of(read_file("host.exe"))) != std::string::npos, "REPORT.txt: exe (this host) sha256 and the build check result");
		CHECK(t.find("ReShade:        version 6.8.0.2135") != std::string::npos, "REPORT.txt: ReShade version from ReShade.log (held open by 'ReShade')");
		CHECK(t.find("Game mode: 1 (Rorschach (single player))") != std::string::npos && t.find("last checkpoint: ") != std::string::npos &&
			t.find("Rorschach: player, health") != std::string::npos, "REPORT.txt: game mode, level, checkpoint, heroes (game thread snapshot)");
		CHECK(t.find("Options on (boxes ticked, sliders not at default): ") != std::string::npos && t.find("cheats.invuln=1") != std::string::npos &&
			t.find("cheats.bordello=1") != std::string::npos && t.find("combat.mood=3") != std::string::npos && t.find("speed.speed=") == std::string::npos,
			"REPORT.txt: the options that are on (boxes, a choice not at its default; the speed slider at its default is not listed)");
		CHECK(t.find("Hotkeys: enabled; changed from the defaults: none") != std::string::npos, "REPORT.txt: hotkeys (none changed)");
		CHECK(t.find("Code patches installed now:") != std::string::npos && t.find("Fragment::ReadHeader slot 0xA35F44 (Bordello watch / patch): yes") != std::string::npos &&
			t.find("Dominatrix_3 detour 0x440E45: yes") != std::string::npos && t.find("passive / aggressive enemies hooks 0x677F3F, 0x852A28, 0x726216: yes") != std::string::npos,
			"REPORT.txt: which code patches are installed");
		CHECK(t.find("Counters:") != std::string::npos && t.find("  enemy mood: passive now ") != std::string::npos && t.find("  rage / charge: rage calls ") != std::string::npos &&
			t.find("  session stats: hits dealt ") != std::string::npos && t.find("  eyelashes restored: table A ") != std::string::npos &&
			t.find("  Dominatrix_3: header opens ") != std::string::npos, "REPORT.txt: counters (mood / rage / stats / lashes / D3)");
		{
			WIN32_FILE_ATTRIBUTE_DATA fa = {};
			const bool got = GetFileAttributesExA("watchmen_menu_data\\bordello_d3.block_h_z", GetFileExInfoStandard, &fa);
			const unsigned long long hs = got ? ((unsigned long long)fa.nFileSizeHigh << 32 | fa.nFileSizeLow) : 0;
			const bool defective = hs == 55117965ULL || hs == 55117929ULL;
			CHECK(t.find("  soft eyelash edges (0.1.4): on; sheets made soft ") != std::string::npos &&
				(t.find("  Dominatrix_3 data: KNOWN DEFECTIVE: the v0.1") != std::string::npos) == defective,
				"preview4: REPORT.txt has the soft eyelash edges counters (on with the Bordello box) and the known-defective D3 line %s (block_h_z %llu B)",
				defective ? "(v0.1.2 / v0.1.3 data)" : "absent (not a defective build)", hs);
		}
		CHECK(t.find("bordello_d3.block_h_z") != std::string::npos && t.find("(from this session's Verify Dominatrix_3 files)") != std::string::npos,
			"REPORT.txt: the D3 block sha256 taken from this session's verify (not hashed again)");
		CHECK(t.find("watchmen_menu_data\\manifest.txt") != std::string::npos && t.find("reshade_stub.dll") != std::string::npos &&
			t.find(sha_hex_of(read_file("reshade_stub.dll"))) != std::string::npos && t.find("enemies.fragment") != std::string::npos,
			"REPORT.txt: every file of the exe folder listed; *.dll hashed");
		CHECK(t.find("WARN / ERROR lines of watchmen_menu.log") != std::string::npos, "REPORT.txt: the last WARN / ERROR lines section");
		CHECK(t.find("copied   watchmen_menu.log") != std::string::npos && t.find("copied   ReShade.log") != std::string::npos &&
			t.find("copied   ReShade.ini") != std::string::npos && t.find("missing  ReShadePreset.ini") != std::string::npos &&
			t.find("copied   KapowMultiDEDRM.exe.4242.dmp (crash dump, 3000 bytes)") != std::string::npos &&
			t.find("copied   watchmen_menu_data_manifest.txt") != std::string::npos, "REPORT.txt: the copy list (copied / missing with reasons)");
		CHECK((t.find("Report thread:  background priority (low CPU and disk priority, so the game is not slowed)") != std::string::npos ||
			t.find("Report thread:  normal priority (background mode was refused: Win32 error ") != std::string::npos) &&
			t.find("Free space:     500.0 GB free of 1000.0 GB on the report folder's drive (at the start)") != std::string::npos &&
			t.find("Privacy: this file and the copies hold full paths") != std::string::npos,
			"review fix: REPORT.txt names the report thread's priority, the free space it saw, and the privacy note (%s)",
			t.find("Report thread:  background") != std::string::npos ? "background mode on" : "background mode refused here");
		const std::vector<uint8_t> ini_now = read_ini();
		CHECK(t.find("copied   watchmen_menu.ini (the add-on's settings, ") != std::string::npos &&
			t.find("; read on the game thread (the add-on writes this file only there)") != std::string::npos &&
			report_file(rf, "watchmen_menu.ini") == std::string(ini_now.begin(), ini_now.end()),
			"review fix: watchmen_menu.ini read on the game thread and written by the worker (byte-identical)");
		CHECK(t.find("missing  Profile1_PROGRESS.kpw") != std::string::npos, "no profile folder in this load: Profile1_PROGRESS.kpw missing");
		const std::string lc = report_file(rf, "watchmen_menu.log");
		CHECK(lc.find("| STATUS mode=") != std::string::npos && lc.find("Report: started (button)") != std::string::npos,
			"the copied watchmen_menu.log has the fresh STATUS line");
		CHECK(report_file(rf, "ReShade.log").find("version '6.8.0.2135'") != std::string::npos && report_file(rf, "KapowMultiDEDRM.exe.4242.dmp") == std::string(3000, 'm'),
			"ReShade.log (held by 'ReShade') and the dump copied");
		// Copy path / Open folder
		log_mark();
		draw("Copy path##report", "", true);
		char cb[4096]; clip(cb, sizeof(cb));
		const std::string cbs = cb;
		CHECK(cbs.size() > rf.size() && cbs.compare(cbs.size() - rf.size(), rf.size(), rf) == 0 && cbs.find("\\watchmen_menu_reports\\") != std::string::npos &&
			log_has("Report: folder path copied to the clipboard."), "Copy path: the folder path is on the clipboard (%s)", cb);
		draw("Open folder##report", "", true);
		CHECK(log_has("Report: Open folder pressed for ") && log_has("(offline test: Explorer not started)"), "Open folder: only on the button press (self-test: not started)");
		clip_on(false); draw("", "", true);
		CHECK(!drew("Copy path##report") && drew("(Open folder##report)"), "no SetClipboardText in the function table: no 'Copy path' button");
		clip_on(true);
		DeleteFileA("ReShade.log"); DeleteFileA("ReShade.ini"); DeleteFileA("KapowMultiDEDRM.exe.4242.dmp");
	}

	printf("== untick everything: the game's values come back\n");
	// build 8 (review A2): enemies[2]'s address now holds ANOTHER object (a new session id and members block) that spawned passive:
	// the saved {address, 1} must not be written into it
	const uint32_t e2_members = at<uint32_t>(enemies[2] + 0x10), e2_sid = at<uint32_t>(enemies[2] + 0x24);
	{
		const uintptr_t m2 = heap(0x200);
		memcpy((void *)m2, (void *)(uintptr_t)e2_members, 0x200);
		at<uint32_t>(enemies[2] + 0x10) = (uint32_t)m2;
		at<uint32_t>(enemies[2] + 0x24) = e2_sid + 7;
		at<int32_t>(m2 + 0x78) = 0;
	}
	draw("", (std::string("Invulnerable heroes|Change game speed|Enemies ignore you (idle)|") + kBordello + "|Freeze the game while this menu is open|Write a status line every second").c_str(), true);
	frame(1);
	CHECK(mind(enemies[2]) == 0, "build 8 (A2): a new object at a saved address (other session id / members) is left alone by the untick");
	at<uint32_t>(enemies[2] + 0x10) = e2_members; at<uint32_t>(enemies[2] + 0x24) = e2_sid; mind(enemies[2]) = 1; // as the checks below expect
	CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "heroes-invulnerable back to 0");
	CHECK(at<int32_t>(mem(nite) + 0x6C) == 0, "partner flag back to 0");
	CHECK(at<float>(scene + 0x2E0) == 1.0f, "+0x2E0 back to 1.0");
	CHECK(mind(enemies[0]) == 1 && mind(enemies[1]) == 1 && mind(enemies[2]) == 1, "enemies back to aggressive (incl. those the hooks set back)");
	CHECK(mind(enemies[3]) == 0, "enemy that was passive before stays passive");
	CHECK(mind(boss) == 1, "boss still aggressive (never touched)");
	CHECK(at<uint32_t>(0x00A35F44) == (uint32_t)(uintptr_t)slot_fn, "slot 0xA35F44 keeps the ReadHeader hook (watch only until unload)");
	CHECK(at<uint32_t>(0x009ED248) == 0x00454216, "slot 0x9ED248 restored to 0x00454216");
	MEMORY_BASIC_INFORMATION mbi; VirtualQuery(reinterpret_cast<void *>(0x00A35F44), &mbi, sizeof(mbi));
	CHECK(mbi.Protect == PAGE_READONLY, "slot page protection restored (0x%lX)", mbi.Protect);
	{
		mind(enemies[0]) = mind(enemies[1]) = 0;
		at<uint32_t>(game::kGSelf) = (uint32_t)enemies[0];
		((Handler_t)game::kSetAggressive)(nullptr, nullptr);
		CHECK(at<uint8_t>(0x00677F3F) == 0xE9 && mind(enemies[0]) == 1 && mind(enemies[1]) == 1,
			"passive unticked: hooks stay installed but do nothing (game's aggression stands)");
	}

	printf("== 'Switch everything off' button, then hero list emptied (level unload), then frames\n");
	draw((std::string("Invulnerable heroes|Enemies ignore you (idle)|Infinite rage / charge (meters never go down)|") + kBordello).c_str(), "", true); frame(1);
	draw("Also keep full (fallback)", "", true); frame(1);
	CHECK(at<float>(mem(ror) + 0x134) == at<float>(mem(ror) + 0x140), "main box + 'Also keep full' ticked again: rage at max");
	draw("Switch everything off", "", true); frame(1);
	CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && mind(enemies[0]) == 1, "button undid invulnerability and passive enemies");
	at<float>(mem(ror) + 0x134) = 0.1f; frame(1);
	draw("", "", true);
	CHECK(at<float>(mem(ror) + 0x134) == 0.1f && drew("[ ] Infinite rage / charge (meters never go down)") && !drew("Also keep full (fallback)") &&
		drew((std::string("[ ] ") + kBordello).c_str()) &&
		at<uint32_t>(0x00A35F44) == (uint32_t)(uintptr_t)slot_fn && at<uint32_t>(0x009ED248) == 0x00454216,
		"button also switched off infinite rage / charge (incl. 'Also keep full') and the Bordello restoration (ReadHeader hook kept, watch only)");
	{
		draw("Infinite rage / charge (meters never go down)", "", true); frame(1);
		draw("", "", true);
		CHECK(drew("[ ] Also keep full (fallback)"), "ticked again after the button: 'Also keep full' is off");
		at<float>(mem(ror) + 0x134) = 0.9f; at<uint32_t>(game::kGSelf) = (uint32_t)ror;
		float a = -0.33f;
		((Handler_t)game::kAddRage)(nullptr, &a);
		CHECK(at<float>(mem(ror) + 0x134) == 0.9f, "main box ticked again: decreases blocked again (hooks were kept)");
		draw("", "Infinite rage / charge (meters never go down)", true); frame(1);
	}
	draw("Invulnerable heroes|Enemies ignore you (idle)", "", true); frame(1);
	at<uint32_t>(0x00E17200) = 0; at<uint32_t>(0x00E14324) = 0; // libraries and scene gone
	frame(3);
	mind(enemies[0]) = 0; at<uint32_t>(game::kGSelf) = (uint32_t)enemies[0];
	((Handler_t)game::kSetAggressive)(nullptr, nullptr); // hook with no characterlib: must not crash, cannot judge -> leaves it
	CHECK(mind(enemies[0]) == 1, "frames and a hooked SetAggressive with no characterlib / no scene: no crash");
	at<uint32_t>(0x00E17200) = (uint32_t)charlib; at<uint32_t>(0x00E14324) = (uint32_t)scene;
	draw("", "Invulnerable heroes|Enemies ignore you (idle)", true); frame(1);

	printf("== 0.2.0-preview7 (review finding NIT-4): invulnerability across a characterlib change (level load)\n");
	{
		log_mark();
		at<int32_t>(mem(charlib) + 0x28) = 0;
		tick("Invulnerable heroes");
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && log_has("Invulnerability ON: characterlib+0x28 g_tPlayableCharactersInvulnerable was 0"),
			"NIT-4: ON on characterlib A (its flag was 0)");
		uintptr_t lib_b = make_entity(cls_other, 0x100);
		memcpy(reinterpret_cast<void *>(mem(lib_b)), reinterpret_cast<void *>(mem(charlib)), 0x100);
		at<int32_t>(mem(lib_b) + 0x28) = 1; // the new level's characterlib holds 1 of its own
		at<uint32_t>(0x00E17200) = (uint32_t)lib_b; frame(1);
		at<int32_t>(mem(charlib) + 0x28) = 7; // marker: A must not be written after the switch
		frame(1);
		CHECK(at<int32_t>(mem(lib_b) + 0x28) == 1 && log_has("Invulnerability: characterlib changed (level load): its own flag was 1, now kept at 1."),
			"NIT-4: characterlib B: its own flag read before the first write (logged)");
		untick("Invulnerable heroes");
		CHECK(at<int32_t>(mem(lib_b) + 0x28) == 1 && at<int32_t>(mem(charlib) + 0x28) == 7 && log_has("Invulnerability OFF: global flag back to 1."),
			"NIT-4: OFF writes B's own 1 back into B (build 6 wrote A's 0 into B); A untouched after the switch");
		// the characterlib the value came from is gone at 'off': nothing written anywhere
		tick("Invulnerable heroes");
		at<uint32_t>(0x00E17200) = 0;
		untick("Invulnerable heroes");
		CHECK(at<int32_t>(mem(lib_b) + 0x28) == 1 && at<int32_t>(mem(charlib) + 0x28) == 7 &&
			log_has("Invulnerability OFF: the characterlib the saved flag (1) came from is gone; nothing written."),
			"NIT-4: OFF with the characterlib gone: nothing written, logged");
		at<uint32_t>(0x00E17200) = (uint32_t)charlib; at<int32_t>(mem(charlib) + 0x28) = 0;
		frame(1);
	}


	printf("== v0.1.3 skin check (read only): fake dominatrices with visuals, sheet tables and render instances\n");
	{
		// native types: BaseModel <- Character; TextureSheet; something else
		uintptr_t nt_base = make_ntype(0), nt_char = make_ntype(nt_base), nt_sheet = make_ntype(0), nt_other = make_ntype(0);
		at<uint32_t>(game::kNativeCharacter) = (uint32_t)nt_char; at<uint32_t>(game::kNativeTextureSheet) = (uint32_t)nt_sheet;
		uintptr_t cls_visual = make_class(0), cls_headctrl = make_class(0), cls_headmodel = make_class(0);
		at<uint32_t>(game::kClassCharacterHeadModel) = (uint32_t)cls_headmodel;
		uintptr_t tis = heap(0x40); at<uint32_t>(tis + 0x30) = 1; at<uint32_t>(game::kStringListTI) = (uint32_t)tis;
		uintptr_t tii = heap(0x40); at<uint32_t>(tii + 0x30) = 1; at<uint32_t>(game::kIntListTI) = (uint32_t)tii;
		const char *kWhite = "/art/characters/dominatrix/textures/FemaleSkinBody_White.bmp";
		FakeTex white = make_texture(nt_sheet, kWhite, { { "Sheet0", game::kSheetIdWhiteDefault, nullptr },
			{ "Dominatrix1", game::kSheetIdDominatrix1, "/art/characters/dominatrix/textures/FemaleSkinBody_Dominatrix1.bmp" },
			{ "Black", game::kSheetIdBlack, "/art/characters/dominatrix/textures/FemaleSkinBody_Black.bmp" } });
		const uintptr_t sh_default = white.sheets[0], sh_black = white.sheets[2];
		FakeTex suits = make_texture(nt_sheet, "/art/characters/dominatrix/textures/DominatrixSuits1.bmp", { { "Sheet0", 111, nullptr } });
		FakeTex glove = make_texture(nt_sheet, "/art/characters/dominatrix/textures/Dominatrix_Glove1.bmp", { { "Sheet0", 222, nullptr } });
		FakeTex afro = make_texture(nt_sheet, "/art/characters/gogodancers/textures/GogoHeadAfro.bmp", { { "Sheet0", 333, nullptr } });
		FakeTex tanh = make_texture(nt_sheet, "/art/characters/gogodancers/textures/GogoHeadTan.bmp", { { "Sheet0", 444, nullptr } });
		// the v0.1.3 reader's wrong layout: a White texture whose list sits at +0x10 / +0x14 and that has no Texture vtable
		FakeTex white_old = make_texture(nt_sheet, kWhite, { { "Black", game::kSheetIdBlack, "/art/characters/dominatrix/textures/FemaleSkinBody_Black.bmp" } }, true);
		// Dominatrix_5's textureSheetsDescription as shipped (909 characters, 11 records; s16/d5_old.txt) and the
		// v0.1.3 build's in-game copy: the 324 characters left in the chunk + heap bytes up to a NUL (0x14C = 332 in the log)
		static const char kD5Desc[] = "2,2,0,0,/art/characters/gogodancers/textures/GogoHeadAfro.bmp,5293685592460710882,3,0,0,/art/characters/dominatrix/textures/DominatrixSuits1.bmp,5281486230303881010,3,0,0,/art/characters/dominatrix/textures/FemaleSkinBody_White.bmp,5298536323518903972,4,0,0,/art/characters/gimps/textures/FimaleGimpBoots1.bmp,5291187899869667511,4,0,0,/art/characters/dominatrix/textures/ACCGenericBelt.bmp,5287814102980842055,5,0,0,/art/characters/dominatrix/textures/Dominatrix_Glove1.bmp,5288150633464116654,5,0,0,/art/characters/dominatrix/textures/FemaleSkinBody_White.bmp,5298536323518903972,7,0,0,/art/characters/dominatrix/textures/ACCGenericBelt.bmp,5287814102980842055,8,0,0,/art/characters/gimps/textures/FimaleGimpWristBand.bmp,5291846164266866810,8,0,0,/art/characters/gimps/textures/FimaleGimpNeckBand.bmp,5291535460740005860,9,0,0,/art/characters/gogodancers/textures/GogoHairAfroBlack.bmp,5294476811639287040,";
		static_assert(sizeof(kD5Desc) - 1 == 909, "D5 description length");
		std::string d5_cut(kD5Desc, 324);
		d5_cut += "\x88\x13\x01\x0A\xC8\x2F\x7A\x05";
		auto set_desc = [&](uintptr_t c, const std::string &t) { at<uint32_t>(c + 0x1DC) = (uint32_t)t.size(); at<uint32_t>(c + 0x1E0) = (uint32_t)cstr_dup(t.c_str()); };
		// a stray sheet that claims the White texture but is not in its list (layout must be refused)
		uintptr_t stray = make_native(nt_sheet, 0, 0x200, 0);
		at<uint32_t>(stray + 0x20) = (uint32_t)cstr_dup("Stray"); at<uint32_t>(stray + 0x64) = (uint32_t)white.tex;
		// models: slot 3 Suits2 (mesh 0 suit, mesh 1 FemaleBodyEco02 = White), slot 5 Glove1 (mesh 0 glove, mesh 1 FemaleHands = White)
		uintptr_t mr_suits2 = make_modelres({ "/art/characters/dominatrix/textures/DominatrixSuits1.bmp", kWhite });
		uintptr_t mr_glove1 = make_modelres({ "/art/characters/dominatrix/textures/Dominatrix_Glove1.bmp", kWhite }, true); // render ids via +0x10
		uintptr_t mr_head = make_modelres({ "/art/characters/gogodancers/textures/GogoHeadAfro.bmp" });
		const std::vector<uintptr_t> slots = { 0, 0, 0, mr_suits2, 0, mr_glove1, 0, 0, 0, 0 };
		// model lists as the visual has them after command_set_override_model (head entries blanked by the engine)
		const std::vector<const char *> names_d4 = { "Female_Skeleton.model", "", "", "Dominatrix_Suits2.model", "Fimale_BootsMid_Belted.model",
			"Dominatrix_Glove1.model", "", "", "", "GogoHair70sCurlsRed.model" };
		const std::vector<const char *> names_d5 = { "Female_Skeleton.model", "", "", "Dominatrix_Suits2.model", "Fimale_BootsMid_Belted.model",
			"Dominatrix_Glove1.model", "", "ACC_ArmBand.model", "ACC_WristBand.model", "GoGoBlack_HairAfro.model" };
		// collection: Dominatrix_4 never used yet (head name not blanked), Dominatrix_5 used (blanked, own table = Black)
		std::vector<const char *> member_d4 = names_d4; member_d4[2] = "GoGoWhite1_Head.model";
		uintptr_t m4 = make_character(nt_char, cls_headmodel, slots, member_d4), m5 = make_character(nt_char, cls_headmodel, slots, names_d5);
		at<uint32_t>(m4 + 0x20) = (uint32_t)cstr_dup("Dominatrix_4"); at<int32_t>(mem(m4) + 0) = 24;
		at<uint32_t>(m5 + 0x20) = (uint32_t)cstr_dup("Dominatrix_5"); at<int32_t>(mem(m5) + 0) = 23;
		set_table(m5, { { 0x03000000, suits.sheets[0] }, { 0x03000001, sh_black }, { 0x05000000, glove.sheets[0] }, { 0x05000001, sh_black } });
		set_desc(m5, kD5Desc);
		uintptr_t coll = make_entity(cls_other, 0x40);
		at<uint32_t>(mem(coll) + 0) = (uint32_t)make_list({ m4, m5 });
		at<uint32_t>(mem(coll) + 4) = (uint32_t)make_list({ 2, 5 });
		uintptr_t def_dom = make_entity(cls_chardef, 0x100); at<uint32_t>(mem(def_dom) + 0x10) = (uint32_t)coll;
		uintptr_t aidef_dom = make_entity(cls_aidef, 0x100); at<uint32_t>(mem(aidef_dom) + 0x18) = (uint32_t)def_dom;

		Snap snap;
		std::vector<uintptr_t> roots;
		struct Built { uintptr_t vis, head, hc; };
		std::vector<Built> built;
		// one dominatrix: root (type 0x21) -> visual (+0x24) -> head ctrl (+0xC) -> head character / model index
		auto make_dom = [&](const std::vector<const char *> &names, int head_index, const FakeTex &head_tex,
			const std::vector<std::pair<uint32_t, uintptr_t>> &table, const std::vector<std::pair<uintptr_t, uintptr_t>> &render, uintptr_t def, float x) {
			uintptr_t root = make_entity(cls_root, 0x200);
			at<int32_t>(mem(root) + 0) = 0x21; at<uint32_t>(mem(root) + 0x14) = (uint32_t)def;
			at<float>(root + 0x88) = x; at<float>(root + 0x8C) = 0.5f; at<float>(root + 0x90) = -2.0f;
			uintptr_t vis = make_character(nt_char, cls_visual, slots, names);
			set_table(vis, table);
			if (!render.empty()) set_render(vis, render);
			at<uint32_t>(mem(vis) + 0x00) = (uint32_t)root;
			uintptr_t head = make_character(nt_char, cls_headmodel, { mr_head }, { head_index == 23 ? "Female_Black1.model" : "Female_White2.model" });
			set_table(head, { { 0x00000000, head_tex.sheets[0] } });
			uintptr_t hc = make_entity(cls_headctrl, 0x100);
			at<uint32_t>(mem(hc) + 0x64) = (uint32_t)head; at<int32_t>(mem(hc) + 0xE8) = head_index;
			at<uint32_t>(mem(vis) + 0x0C) = (uint32_t)hc;
			at<uint32_t>(mem(root) + 0x24) = (uint32_t)vis;
			built.push_back({ vis, head, hc });
			roots.push_back(root);
			return vis;
		};
		auto tab = [&](uintptr_t body, uintptr_t hands) {
			return std::vector<std::pair<uint32_t, uintptr_t>>{ { 0x03000000, suits.sheets[0] }, { 0x03000001, body }, { 0x05000000, glove.sheets[0] }, { 0x05000001, hands } };
		};
		auto ren = [&](uintptr_t body, uintptr_t hands) {
			return std::vector<std::pair<uintptr_t, uintptr_t>>{ { fake_mesh_id(mr_suits2, 0), suits.sheets[0] }, { fake_mesh_id(mr_suits2, 1), body },
				{ fake_mesh_id(mr_glove1, 0), glove.sheets[0] }, { fake_mesh_id(mr_glove1, 1), hands } };
		};
		// #5 D5 as it should be; #6 dark head on D4's kit with default sheets (through an AiDef); #7 D4 tan head, default sheets;
		// #8 table Black but render instances still default; #9..#12 must be refused
		const uintptr_t v5 = make_dom(names_d5, 23, afro, tab(sh_black, sh_black), ren(sh_black, sh_black), def_dom, 1.0f);
		set_desc(v5, kD5Desc); // as the engine copies it from the member
		make_dom(names_d4, 23, afro, tab(sh_default, sh_default), ren(sh_default, sh_default), aidef_dom, 2.0f);
		make_dom(names_d4, 24, tanh, tab(sh_default, sh_default), ren(sh_default, sh_default), def_dom, 3.0f);
		make_dom(names_d5, 23, afro, tab(sh_black, sh_black), ren(sh_default, sh_default), def_dom, 4.0f);
		make_dom(names_d5, 23, afro, { { 0x05000001, sh_black }, { 0x03000001, sh_black } }, {}, def_dom, 5.0f); // keys not ascending
		uintptr_t v10 = make_dom(names_d5, 23, afro, tab(sh_black, sh_black), {}, def_dom, 6.0f);
		at<uint32_t>(at<uint32_t>(v10 + 4) + 0x30) = (uint32_t)nt_other; // visual is not a Character node
		uintptr_t v11 = make_dom(names_d5, 23, afro, tab(sh_black, sh_black), {}, def_dom, 7.0f);
		at<uint32_t>(mem(v11) + 0) = (uint32_t)roots[0]; // its m_echaracterroot points at another character
		make_dom(names_d5, 23, afro, tab(stray, sh_black), {}, def_dom, 8.0f); // body entry -> sheet missing from its texture
		uintptr_t v13 = make_dom(names_d5, 23, afro, tab(sh_black, sh_black), {}, def_dom, 9.0f);
		at<uint32_t>(mem(v13) + 0x0C) = 0; // no head controller: the afro hair stands in for the dark head
		// #14: the table has no key for the two body-skin meshes (only the suit and glove keys), and their render
		// instances hold no sheet (0, as 0x4BEA65 leaves it when 0x49CEED finds no key) and a non-TextureSheet object
		make_dom(names_d5, 23, afro, { { 0x03000000, suits.sheets[0] }, { 0x05000000, glove.sheets[0] } }, ren(0, afro.tex), def_dom, 10.0f);
		// #15: render instances whose +0x0C matches no mesh, one of them with no sheet: falls back to "any instance with
		// no/unknown sheet"
		make_dom(names_d5, 23, afro, tab(sh_black, sh_black), { { 0, suits.sheets[0] }, { 0, 0 } }, def_dom, 11.0f);
		// v0.1.4 fixtures
		// #16: the body entry's sheet belongs to a texture with the v0.1.3-assumed layout (no Texture vtable): refused
		make_dom(names_d5, 23, afro, tab(white_old.sheets[0], sh_black), {}, def_dom, 12.0f);
		// #17: tan head (model index 24) whose face rig's table also lists GogoHeadAfro.bmp (as Female_White2 does in the
		// user's log): tan, NOT dark
		make_dom(names_d4, 24, tanh, tab(sh_default, sh_default), ren(sh_default, sh_default), def_dom, 13.0f);
		set_table(built.back().head, { { 0x00000000, tanh.sheets[0] }, { 0x00000001, afro.sheets[0] } });
		// #18: head model index 25 (Female_White3) with GogoHeadAfro.bmp in its table: neither dark nor tan; the member
		// (Dominatrix_4) says 24, which is noted
		make_dom(names_d4, 25, afro, tab(sh_default, sh_default), {}, def_dom, 14.0f);
		// #19: Dominatrix_5 with the v0.1.3 build's cut description (+0x1DC = 332): truncated skin description
		const uintptr_t v19 = make_dom(names_d5, 23, afro, { { 0x03000001, sh_black }, { 0x05000001, sh_default } }, {}, def_dom, 15.0f);
		set_desc(v19, d5_cut);
		// #20: no head controller and no collection: only the afro hair says dark
		const uintptr_t v20 = make_dom(names_d5, 23, afro, tab(sh_black, sh_black), {}, 0, 16.0f);
		at<uint32_t>(mem(v20) + 0x0C) = 0;
		// #13 (above) has no head controller either, but its kit matches Dominatrix_5: the member's head type decides
		// a generic eyelash sheet (EyeBlow.bmp, uniqueID 5281514688863797546, renderType 0 / alphaThreshold 95 / one-sided),
		// Twilight Lady's sheet, and a generic lash sheet with unexpected values, drawn by #5's head character
		FakeTex lash = make_texture(nt_sheet, "/art/characters/common/textures/head/female/EyeBlow.bmp",
			{ { "default", game::kLashSheetId, nullptr }, { "odd", game::kLashSheetId, nullptr } });
		FakeTex tl_lash = make_texture(nt_sheet, "/art/characters/twilightlady/textures/EyeBlow.bmp", { { "default", 5275930883225747095ULL, nullptr } });
		const uintptr_t sh_lash = lash.sheets[0], sh_odd = lash.sheets[1], sh_tl = tl_lash.sheets[0];
		at<uint8_t>(sh_lash + 0xA0) = 95;
		at<uint8_t>(sh_odd + 0xA0) = 128;
		at<int32_t>(sh_tl + 0x60) = 1; at<uint8_t>(sh_tl + 0xA0) = 13; at<uint8_t>(sh_tl + 0xA4) = 1;
		{
			// 300 other sheets drawn first (a level draws hundreds): the lash sheets must still be found
			std::vector<std::pair<uintptr_t, uintptr_t>> inst;
			for (int i = 0; i < 300; ++i) inst.push_back({ heap(0x10), make_texture(nt_sheet, "/art/test/other.bmp", { { "Sheet0", 1000u + i, nullptr } }).sheets[0] });
			for (uintptr_t sh : { sh_lash, sh_tl, sh_odd, sh_lash }) inst.push_back({ heap(0x10), sh });
			set_render(built[0].head, inst);
		}
		const std::vector<uint8_t> tl_before(reinterpret_cast<uint8_t *>(sh_tl), reinterpret_cast<uint8_t *>(sh_tl) + 0x200);
		const std::vector<uint8_t> odd_before(reinterpret_cast<uint8_t *>(sh_odd), reinterpret_cast<uint8_t *>(sh_odd) + 0x200);
		const std::vector<uint8_t> lash_before(reinterpret_cast<uint8_t *>(sh_lash), reinterpret_cast<uint8_t *>(sh_lash) + 0x200);
		for (const Built &b : built) // after the test's own edits above
		{
			snap_character(snap, b.vis); snap_character(snap, b.head); snap_add(snap, mem(b.vis), 0x100); snap_add(snap, mem(b.hc), 0x100);
		}
		for (const FakeTex *t : { &white, &suits, &glove, &afro, &tanh, &white_old })
		{
			snap_add(snap, t->tex, 0x100);
			for (uintptr_t sh : t->sheets) snap_add(snap, sh, 0x200);
		}
		snap_add(snap, m5, 0x400); snap_add(snap, at<uint32_t>(m5 + 0x1B4), 16);
		snap_add(snap, at<uint32_t>(m5 + 0x1E0), 910); snap_add(snap, at<uint32_t>(v19 + 0x1E0), d5_cut.size() + 1);
		for (uintptr_t sh : { sh_lash, sh_odd, sh_tl }) snap_add(snap, sh, 0x200);

		std::vector<uintptr_t> act = active;
		act.insert(act.end(), roots.begin(), roots.end());
		const uint32_t old_active = at<uint32_t>(mem(charlib) + 0x18);
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(act);

		log_mark();
		frame(3);
		draw("", "", true);
		CHECK(count_in_log("SKIN") == 0 && drew("(Skin check)") && drew("Last skin check: not run yet"), "button shown; no skin check runs without a press");
		CHECK(!drew("] Repair dark bodies") && drew("Repair dark bodies: not offered."), "no repair box: the overlay says why (render instances keep their own sheet copy)");
		draw(kSkinBtn, "", true);
		frame(1);
		frame(2);
		CHECK(count_in_log("SKIN CHECK summary") == 1, "one press = one run (logged once, nothing on the next frames)");
		CHECK(log_has("SKIN CHECK summary: 20 dominatrices (11 read, 4 without a visual, 5 refused: unexpected layout); 8 with a dark head, "
			"of them 2 with a non-Black body sheet in the table, 2 drawn with one and 2 drawn with no/unknown body sheet; tan head (type 24) with the white body: 2 of 2; "
			"1 with a truncated skin description"),
			"summary: 20 dominatrices, 8 dark heads, 2 non-Black in the table, 2 drawn non-Black, 2 drawn with no/unknown sheet, 2 tan heads with white body, 1 truncated description");
		CHECK(log_has("SKIN #13 entity") && log_has("head model index -1 (DARK head: head type 23 from the member's head type)") &&
			log_has("SKIN #13   2 FemaleSkinBody_White table entries (0 not Black); render instances: none built yet, 0, 0 drawn"),
			"#13 without a head controller: the matched member Dominatrix_5's head type (23) says dark; body Black, no render objects yet");
		CHECK(log_has("SKIN #20 entity") && log_has("variant: collection not reachable | head model index -1 (DARK head inferred from the afro hair: no head reachable)"),
			"#20 no head and no collection: dark inferred from the afro hair");
		CHECK(log_has("SKIN #1 entity") && log_has("no visual (CharacterRoot +0x24 m_echaractervisual is 0)"), "the old fake enemies (type 0x21, no visual): reported, not read");
		CHECK(log_has("SKIN #5 entity") && log_has("pos (1.00, 0.50, -2.00)") && log_has("variant: Dominatrix_5 (member 1, head type 23, used 5)") &&
			log_has("head model index 23, head Female_Black1.model (sheets in its table: GogoHeadAfro.bmp) (DARK head: head type 23 from the head controller)") &&
			log_has("flags +0x1CC=0x0 +0x1DC=0x38D | table 4 entries"),
			"#5: position, variant matched to Dominatrix_5 by its model list, head index 23 (table textures listed for information), description length 909, 4 entries");
		CHECK(log_has("SKIN #5   skin description (+0x1DC/+0x1E0): 909 chars, version 2, 11 records, well formed; member Dominatrix_5: 909 chars; shipped data: 909\r\n"),
			"#5: the full D5 description (909 chars, 11 records) is well formed and as long as the member's and the shipped one");
		CHECK(log_has("kit: Female_Skeleton.model + Dominatrix_Suits2.model + Fimale_BootsMid_Belted.model + Dominatrix_Glove1.model + ACC_ArmBand.model + ACC_WristBand.model + GoGoBlack_HairAfro.model"),
			"#5: kit summary from the visual's modelNames");
		CHECK(log_has("SKIN #5   key 0x03000001 (slot 3 pivot 0 lod 0 mesh 1) mesh texture 'FemaleSkinBody_White.bmp' -> sheet") &&
			log_has("'Black' id 5298536323518903972, diffuse override 'FemaleSkinBody_Black.bmp' [Black] | matched member's own table: Black") &&
			log_has("(this one)"), "#5: body entry found through the mesh texture; sheet Black (64-bit id, diffuse override), the member's own table agrees");
		CHECK(!log_has("key 0x03000000") && !log_has("key 0x05000000"), "entries of other textures (suit, glove) are not listed");
		CHECK(log_has("SKIN #5   2 FemaleSkinBody_White table entries (0 not Black); render instances: 4, 2 drawn with a FemaleSkinBody_White sheet (Black 2, other 0), "
			"0 with no/unknown sheet; body-skin meshes: 2, 2 with a render instance (Black 2, other 0, no/unknown sheet 0, key not in the table 0)\r\n"),
			"#5: 2 body-skin entries, both Black; render instances agree, by sheet texture and by mesh");
		CHECK(log_has("SKIN #5   drawn: key 0x03000001 (slot 3 pivot 0 lod 0 mesh 1) body-skin mesh -> render instance 0x") &&
			log_has("SKIN #5   drawn: key 0x05000001 (slot 5 pivot 0 lod 0 mesh 1) body-skin mesh -> render instance 0x") && log_has("'Black' [Black]\r\n") &&
			!log_has("drawn: key 0x03000000") && !log_has("drawn: key 0x05000000"),
			"#5: each body-skin mesh found by its render id (mesh record +0x14; +0x10 & ~3 for the gloves), only skin meshes listed");
		CHECK(log_has("variant: Dominatrix_4 (member 0, head type 24, used 2)") && log_has("SKIN #6   key 0x05000001 (slot 5 pivot 0 lod 0 mesh 1) mesh texture 'FemaleSkinBody_White.bmp'") &&
			log_has("'Sheet0' id 5278516056072880934, diffuse override 'none' [NOT Black]") &&
			log_has("SKIN #6   2 FemaleSkinBody_White table entries (2 not Black); render instances: 4, 2 drawn with a FemaleSkinBody_White sheet (Black 0, other 2: 'Sheet0'), "
				"0 with no/unknown sheet; body-skin meshes: 2, 2 with a render instance (Black 0, other 2, no/unknown sheet 0, key not in the table 0) => DARK HEAD WITH A NON-BLACK BODY") &&
			log_has("SKIN #6   drawn: key 0x03000001 (slot 3 pivot 0 lod 0 mesh 1) body-skin mesh -> render instance 0x") && log_has("'Sheet0' [NOT Black]\r\n"),
			"#6 (dark head, reached through an AiDef): kit matches Dominatrix_4 (unused member, head name blanked like the engine does), default sheets, flagged");
		CHECK(log_has("SKIN #7 entity") && log_has("(tan head: head type 24 from the head controller)") &&
			log_has("SKIN #7   2 FemaleSkinBody_White table entries (2 not Black); render instances: 4, 2 drawn with a FemaleSkinBody_White sheet (Black 0, other 2: 'Sheet0'), "
				"0 with no/unknown sheet; body-skin meshes: 2, 2 with a render instance (Black 0, other 2, no/unknown sheet 0, key not in the table 0)\r\n"),
			"#7 tan head (type 24) with the white body: counted as tan, not flagged as broken");
		CHECK(log_has("SKIN #8   2 FemaleSkinBody_White table entries (0 not Black); render instances: 4, 2 drawn with a FemaleSkinBody_White sheet (Black 0, other 2: 'Sheet0'), "
				"0 with no/unknown sheet; body-skin meshes: 2, 2 with a render instance (Black 0, other 2, no/unknown sheet 0, key not in the table 0) => DARK HEAD WITH A NON-BLACK BODY"),
			"#8: table says Black but the render instances draw the default sheet: reported as drawn non-Black");
		CHECK(log_has("SKIN #9 entity") && log_has("REFUSED, unexpected layout: table keys not strictly ascending at entry 1 (0x03000001 after 0x05000001)"), "#9 unsorted keys: refused");
		CHECK(log_has("REFUSED, unexpected layout: visual 0x") && log_has("is not a native Character node"), "#10 visual of another native class: refused");
		CHECK(log_has("its m_echaracterroot is 0x"), "#11 visual that belongs to another character: refused");
		CHECK(log_has("'Stray'") && log_has("UNEXPECTED: sheet is not in its texture's sheet list") &&
			log_has("SKIN #12 entity") && log_has("REFUSED, unexpected layout: 1 table entries do not point at a TextureSheet"), "#12 sheet missing from its texture's list: refused");
		CHECK(log_has("SKIN #14   0 FemaleSkinBody_White table entries (0 not Black); render instances: 4, 0 drawn with a FemaleSkinBody_White sheet (Black 0, other 0), "
				"2 with no/unknown sheet; body-skin meshes: 2, 2 with a render instance (Black 0, other 0, no/unknown sheet 2, key not in the table 2) => DARK HEAD, BODY SHEET UNKNOWN") &&
			log_has("SKIN #14   drawn: key 0x03000001 (slot 3 pivot 0 lod 0 mesh 1) body-skin mesh -> render instance 0x") &&
			log_has(", sheet 0x00000000 '' [NO SHEET] (key NOT in the table)") && log_has("[UNKNOWN: not a TextureSheet] (key NOT in the table)"),
			"#14: body-skin meshes with no table key and a null / non-sheet render sheet: found by mesh, counted, flagged as unknown");
		CHECK(log_has("SKIN #15   2 FemaleSkinBody_White table entries (0 not Black); render instances: 2, 0 drawn with a FemaleSkinBody_White sheet (Black 0, other 0), "
				"1 with no/unknown sheet; body-skin meshes: 2, 0 with a render instance (Black 0, other 0, no/unknown sheet 0, key not in the table 0) => DARK HEAD, BODY SHEET UNKNOWN") &&
			!log_has("SKIN #15   drawn:"),
			"#15: no instance matches a body-skin mesh; an instance with no sheet still flags the dark head as unknown");
		CHECK(count_in_log("=> DARK HEAD WITH A NON-BLACK BODY") == 3, "exactly three characters flagged non-Black (#6, #8, #19)");
		CHECK(log_has("head model index 23, head Female_Black1.model (sheets in its table: GogoHeadAfro.bmp) (DARK head: head type 23 from the head controller) (the member says head type 24)"),
			"#6: the drawn head (controller index 23) decides; the member's different head type is noted");
		CHECK(log_has("'Black' id 5298536323518903972, diffuse override 'FemaleSkinBody_Black.bmp' | UNEXPECTED: texture's vtable is not 0x00A34DEC (not a Texture)") &&
			log_has("SKIN #16 entity") && log_has("SKIN #16 entity 0x") && count_in_log("texture's sheet list unreadable") == 0,
			"#16 sheet of a texture with the v0.1.3-assumed layout (+0x10 / +0x14, no vtable): refused by the vtable check; no sheet of the real layout is 'unreadable'");
		CHECK(log_has("head model index 24, head Female_White2.model (sheets in its table: GogoHeadTan.bmp, GogoHeadAfro.bmp) (tan head: head type 24 from the head controller) | flags"),
			"#17 Female_White2 whose table also lists GogoHeadAfro.bmp (v0.1.3 called this DARK): tan, by the head it wears");
		CHECK(log_has("head model index 25, head Female_White2.model (sheets in its table: GogoHeadAfro.bmp) (the member says head type 24) | flags"),
			"#18 head type 25 with the afro texture in its table: neither dark nor tan (v0.1.3 called this DARK)");
		CHECK(log_has("flags +0x1CC=0x0 +0x1DC=0x14C | table 2 entries") &&
			log_has("SKIN #19   skin description (+0x1DC/+0x1E0): 332 chars, version -1, 0 records, NOT well formed; member Dominatrix_5: 909 chars; shipped data: 909 => TRUNCATED SKIN DESCRIPTION: "
				"shorter than the member's (332 < 909); shorter than the shipped Dominatrix_5 (332 < 909); not well formed: non-printable bytes in the text"),
			"#19 the v0.1.3 build's cut D5 description (332 = 324 + 8 heap bytes): its own finding, with all three reasons");
		CHECK(count_in_log("=> TRUNCATED SKIN DESCRIPTION") == 1 && count_in_log("WARN  | SKIN #19   skin description") == 1, "only #19 flagged as truncated (a WARN line)");
		CHECK(count_in_log("=> DARK HEAD, BODY SHEET UNKNOWN") == 2, "exactly two characters flagged unknown (#14, #15)");
		CHECK(snap_diff(snap) == 0 && at<uint32_t>(mem(roots[1]) + 0x24) != 0, "read only: no byte of any table, render instance, sheet, texture or visual changed (%d regions)", (int)snap.r.size());
		draw("", "", true);
		CHECK(drew("Last skin check: 20 dominatrices (11 read"), "overlay shows the last summary");

		printf("== v0.1.4 soft eyelash edges: the generic lash sheet in use gets Twilight Lady's renderType / alphaThreshold / twoSided\n");
		auto lash_vals = [&](uintptr_t sh) { return std::to_string(at<int32_t>(sh + 0x60)) + "/" + std::to_string(at<uint8_t>(sh + 0xA0)) + "/" + std::to_string(at<uint8_t>(sh + 0xA4)); };
		auto same_except = [&](uintptr_t sh, const std::vector<uint8_t> &before) {
			for (size_t i = 0; i < before.size(); ++i)
				if (i != 0x60 && i != 0x61 && i != 0x62 && i != 0x63 && i != 0xA0 && i != 0xA4 && at<uint8_t>(sh + i) != before[i]) return false;
			return true;
		};
		const char *kSoft = "Soft eyelash edges (draw the lash sheet blended, like Twilight Lady's)";
		draw("", "", true);
		CHECK(drew((std::string("[x] ") + kSoft).c_str()), "sub-box ticked by default");
		CHECK(drew("Soft eyelash edges: off"), "status: off while the Bordello box is off");
		CHECK(lash_vals(sh_lash) == "0/95/0", "nothing changed while the Bordello box is off (%s)", lash_vals(sh_lash).c_str());
		log_mark();
		tick(kBordello);
		frame(1);
		CHECK(lash_vals(sh_lash) == "1/13/1" && same_except(sh_lash, lash_before),
			"Bordello ON: generic EyeBlow sheet -> renderType 1, alphaThreshold 13, twoSided 1; no other byte of the sheet changed");
		CHECK(count_in_log("Lashes: soft edges ON for eyelash sheet") == 1, "found behind 300 other sheets; the sheet drawn by two render instances is changed (and logged) once");
		CHECK(memcmp(reinterpret_cast<void *>(sh_tl), tl_before.data(), tl_before.size()) == 0, "Twilight Lady's own sheet (another uniqueID): untouched");
		CHECK(memcmp(reinterpret_cast<void *>(sh_odd), odd_before.data(), odd_before.size()) == 0 &&
			log_has("Lashes: soft edges: eyelash sheet 0x") && log_has("left alone: renderType / alphaThreshold / twoSided are not the original 0 / 95 / 0."),
			"a lash sheet with unexpected values (alphaThreshold 128): left alone, logged");
		frame(1);
		Sleep(1100);
		frame(2);
		CHECK(count_in_log("left alone") == 1 && count_in_log("soft edges ON for eyelash sheet") == 1, "later scans: no repeated writes or log lines");
		draw("", "", true);
		CHECK(drew("Soft eyelash edges: on: 1 lash sheet(s) in use drawn soft now; 1 changed this session, some left alone (see log)"), "panel: status line");
		log_mark();
		untick(kSoft);
		CHECK(lash_vals(sh_lash) == "0/95/0" && memcmp(reinterpret_cast<void *>(sh_lash), lash_before.data(), lash_before.size()) == 0 &&
			log_has("Soft eyelash edges: OFF.") && log_has("Lashes: soft edges OFF for eyelash sheet 0x"),
			"sub-box OFF: the sheet holds exactly its original bytes again");
		tick(kSoft);
		CHECK(lash_vals(sh_lash) == "1/13/1", "sub-box ON again: soft again at once");
		at<int32_t>(sh_lash + 0x60) = 2; // something else changed the sheet meanwhile
		untick(kSoft);
		CHECK(at<int32_t>(sh_lash + 0x60) == 2 && at<uint8_t>(sh_lash + 0xA0) == 13, "switched off while the sheet holds values that are not ours: not touched");
		at<int32_t>(sh_lash + 0x60) = 1;
		tick(kSoft);
		untick(kBordello);
		CHECK(lash_vals(sh_lash) == "0/95/0", "Bordello OFF: the sheet is restored as well");
		CHECK(memcmp(reinterpret_cast<void *>(sh_tl), tl_before.data(), tl_before.size()) == 0 &&
			memcmp(reinterpret_cast<void *>(sh_odd), odd_before.data(), odd_before.size()) == 0, "the other two sheets were never written");
		{
			// v0.1.4 review 1: switched off while no character draws with the (shared) lash sheet: between enemy waves,
			// with characterlib gone during a load, and by 'Switch everything off'. The sheet set soft is remembered.
			const uint32_t act_saved = at<uint32_t>(mem(charlib) + 0x18);
			const uint32_t no_active = (uint32_t)make_list({});
			log_mark();
			tick(kBordello);
			CHECK(lash_vals(sh_lash) == "1/13/1", "review 1: Bordello ON: soft (%s)", lash_vals(sh_lash).c_str());
			at<uint32_t>(mem(charlib) + 0x18) = no_active; // between waves: no active character draws with it
			untick(kBordello);
			CHECK(lash_vals(sh_lash) == "0/95/0" && memcmp(reinterpret_cast<void *>(sh_lash), lash_before.data(), lash_before.size()) == 0,
				"review 1: Bordello OFF with no character drawing the lash sheet: the remembered sheet is set back anyway (exact original bytes)");
			draw("", "", true);
			CHECK(drew("Soft eyelash edges: off: 1 lash sheet(s) set back to the original values"), "review 1: panel says 1 sheet set back");
			at<uint32_t>(mem(charlib) + 0x18) = act_saved;
			tick(kBordello);
			at<uint32_t>(0x00E17200) = 0; // level loading: characterlib gone
			untick(kSoft);
			CHECK(lash_vals(sh_lash) == "0/95/0", "review 1: sub-box OFF with characterlib gone: set back (%s)", lash_vals(sh_lash).c_str());
			at<uint32_t>(0x00E17200) = (uint32_t)charlib;
			tick(kSoft);
			frame(1);
			CHECK(lash_vals(sh_lash) == "1/13/1", "review 1: sub-box ON again: soft");
			at<uint32_t>(mem(charlib) + 0x18) = no_active;
			log_mark();
			draw("Switch everything off", "", true); frame(1);
			{
				const std::string t = log_text().substr(g_log_mark);
				const size_t a = t.find("Lashes: soft edges OFF for eyelash sheet"), b = t.find("Undo all: every cheat switched off");
				CHECK(lash_vals(sh_lash) == "0/95/0" && a != std::string::npos && b != std::string::npos && a < b,
					"review 1: 'Switch everything off' with no character drawing it: set back, logged before the 'Undo all' line");
			}
			// a remembered sheet that no longer qualifies (its level unloaded: here its uniqueID changed) is forgotten, never written
			at<uint32_t>(mem(charlib) + 0x18) = act_saved;
			tick(kBordello);
			at<uint32_t>(mem(charlib) + 0x18) = no_active;
			at<uint32_t>(sh_lash + 0x48) ^= 1;
			log_mark();
			untick(kBordello);
			frame(1);
			Sleep(1100);
			frame(2);
			CHECK(lash_vals(sh_lash) == "1/13/1" && count_in_log("soft edges OFF for eyelash sheet") == 0, "review 1: a remembered sheet that no longer qualifies: not written");
			draw("", "", true);
			CHECK(drew("Soft eyelash edges: off: 0 lash sheet(s) set back to the original values"), "review 1: ... and forgotten (no retry pending)");
			at<uint32_t>(sh_lash + 0x48) ^= 1;
			at<int32_t>(sh_lash + 0x60) = 0; at<uint8_t>(sh_lash + 0xA0) = 95; at<uint8_t>(sh_lash + 0xA4) = 0;
			at<uint32_t>(mem(charlib) + 0x18) = act_saved;

			// v0.1.4 review 2: more distinct refused ('odd') lash sheets than the de-duplication list holds (64):
			// one WARN per sheet, then one note; no line per scan; sheets that stop being odd leave the list
			std::vector<FakeSheetDef> defs40;
			for (int i = 0; i < 40; ++i) defs40.push_back({ "default", game::kLashSheetId, nullptr });
			FakeTex oa = make_texture(nt_sheet, "/art/characters/common/textures/head/female/EyeBlow.bmp", defs40); // alphaThreshold 0: odd
			FakeTex ob = make_texture(nt_sheet, "/art/characters/common/textures/head/female/EyeBlow.bmp", defs40);
			auto draw_with = [&](const FakeTex &t) {
				std::vector<std::pair<uintptr_t, uintptr_t>> inst;
				for (uintptr_t sh : t.sheets) inst.push_back({ heap(0x10), sh });
				set_render(built[0].head, inst);
			};
			log_mark();
			draw_with(oa);
			tick(kBordello);
			frame(1);
			const int w1 = count_in_log("left alone: renderType");
			Sleep(1100);
			draw_with(ob); frame(1);
			const int w2 = count_in_log("left alone: renderType"), note = count_in_log("more than 64 eyelash sheets left alone");
			for (int r = 0; r < 3; ++r) { Sleep(1100); frame(1); }
			CHECK(w1 == 40 && w2 == 63 && note == 1 && count_in_log("left alone: renderType") == 63 && count_in_log("more than 64 eyelash sheets") == 1,
				"review 2: 80 odd sheets over two scans (the list already holds the earlier odd sheet): 63 WARNs + one note, nothing more in "
				"3 later scans (%d, %d, %d)", w1, w2, note);
			for (uintptr_t sh : oa.sheets) at<uint32_t>(sh + 0x48) ^= 1; // first set gone (unloaded level): leaves the list
			Sleep(1100); frame(1);
			CHECK(count_in_log("left alone: renderType") == 80, "review 2: once sheets leave the list, the 17 not logged yet are logged once (%d)",
				count_in_log("left alone: renderType"));
			Sleep(1100); frame(1);
			CHECK(count_in_log("left alone: renderType") == 80, "review 2: and not again");
			untick(kBordello);
			set_render(built[0].head, { { heap(0x10), sh_lash }, { heap(0x10), sh_tl }, { heap(0x10), sh_odd } });
		}
		at<uint32_t>(at<uint32_t>(lash.tex + 0xC0) + 4) = 0; // texture's sheet list gone: no longer a valid lash sheet
		log_mark();
		tick(kBordello);
		frame(1);
		CHECK(lash_vals(sh_lash) == "0/95/0", "sheet whose texture list cannot be read: not changed");
		untick(kBordello);

		log_mark();
		at<uint32_t>(0x00E17200) = 0;
		draw(kSkinBtn, "", true); frame(1);
		CHECK(log_has("SKIN CHECK: no level running (characterlib not found)"), "press with no level: says so, no crash");
		at<uint32_t>(0x00E17200) = (uint32_t)charlib;
		at<uint32_t>(mem(charlib) + 0x18) = old_active;
	}

	// =================================================================================================
	// v0.2 preview: game speed, session stats, combat hook, enemy mood, unlock all, AI partner, checkpoint select,
	// teleport, hotkeys (fake objects and fake code at the real addresses; nothing here is the game)
	// =================================================================================================
	auto press_imkey = (void (*)(int, bool, bool, bool))GetProcAddress(stub, "Stub_PressImKey");
	auto set_nav = (void (*)(bool))GetProcAddress(stub, "Stub_SetNavGamepad");
	auto set_key = (void (*)(int, int))GetProcAddress(addon, "wm_test_set_key");
	auto set_fg = (void (*)(int))GetProcAddress(addon, "wm_test_set_foreground");
	CHECK(press_imkey && set_nav && set_key && set_fg, "v0.2 test controls found (stub key / nav controls, add-on wm_test_set_key / wm_test_set_foreground)");
	auto approx = [](float a, float b) { return fabsf(a - b) < 1e-3f; };
	auto hp = [&](uintptr_t e) -> float & { return at<float>(mem(e) + 0x64); };
	at<float>(mem(ror) + 0x1C8) = 1.0f; at<float>(mem(nite) + 0x1C8) = 1.0f; // incoming damage factor default 1.0
	at<int32_t>(mem(nite) + 0x6C) = 0; // left at 1 by the 'hero list emptied' test above (the add-on forgets entities that left the list)
	auto mk_enemy = [&](int32_t type, float health) {
		uintptr_t e = make_entity(cls_enemy, 0x200);
		at<uint32_t>(mem(e) + 0x14) = (uint32_t)def_e; at<int32_t>(mem(e) + 0) = type; at<float>(mem(e) + 0x64) = health;
		at<float>(mem(e) + 0x1C8) = 1.0f; at<int32_t>(mem(e) + 0x114) = -1;
		return e;
	};
	float last_args_dmg = 0; bool last_regs = false;
	auto dh = [&](uintptr_t victim, float dmg, uintptr_t inflictor, int32_t aid) -> uint32_t {
		uintptr_t args = heap(0x20);
		at<float>(args + 4) = dmg; at<uint32_t>(args + 8) = (uint32_t)inflictor; at<int32_t>(args + 0xC) = aid; at<int32_t>(args + 0x10) = 1;
		at<uint32_t>(game::kGSelf) = (uint32_t)victim;
		uint32_t ok = 0;
		const uint32_t r = call_dh(args, &ok);
		last_args_dmg = at<float>(args + 4);
		last_regs = ok && fk_cc_esp0 == fk_cc_esp1;
		return r;
	};
	set_nav(false);

	printf("== v0.2 game speed (spec A): 0.10 .. 3.00, clamps, presets, physics indicator, load hold, co-op\n");
	{
		CHECK(code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16) && code_is(game::kSigDhExit.va, game::kSigDhExit.bytes, 16) &&
			at<uint32_t>(0x009FD310) == 0x00496294, "before any v0.2 box: 0x695632, 0x696203 and slot 0x9FD310 hold the game's values");
		log_mark();
		set_slider("Game speed", 2.5f);
		tick("Change game speed");
		draw("", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 2.5f && at<float>(scene + 0x2DC) == 1.0f, "speed 2.5: SceneNode+0x2E0 = 2.5, the game's +0x2DC untouched");
		CHECK(log_has("Game speed ON (SceneNode+0x2E0 = 2.50).") || log_has("Game speed set to 2.50x."), "logged 'Game speed ON / set to 2.50x'");
		set_slider("Game speed", 99.0f); draw("", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 3.0f, "slider value 99 (bad input): clamped to kSpeedMax 3.0");
		set_slider("Game speed", NAN); draw("", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "NaN: written as 1.0");
		set_slider("Game speed", 0.01f); draw("", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.05f, "0.01: clamped to the floor 0.05 (never 0 or negative from the slider)");
		draw("x0.25##speed0", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.25f, "preset button x0.25 -> 0.25");
		draw("x3##speed4", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 3.0f, "preset button x3 -> 3.0");
		draw("", "", true);
		CHECK(drew("Game speed = 3.00") && drew("Below 1 = slow motion, above 1 = faster. Single player only.") &&
			drew("Effective speed: 3.00x (game 1.00 x add-on 3.00)"), "overlay: slider, help text and the effective speed line");
		// physics indicator: steps this frame 10 > max 8, sample valid only when the stamp equals the frame counter
		log_mark();
		for (int i = 0; i < 31; ++i)
		{
			at<int32_t>(game::kFrameCounter) = 1000 + i; at<int32_t>(ps + 0xBC) = 1000 + i; at<int32_t>(ps + 0xE4) = 10;
			frame(1);
		}
		at<int32_t>(ps + 0xBC) = 5; frame(5); // stale stamp: not a sample
		draw("", "", true);
		CHECK(drew("Physics is falling behind at this speed (31 of the last 120 frames over 8 steps). Lower the game speed."),
			"physics indicator: 31 of 120 frames over the 8-step cap (stale stamps ignored)");
		CHECK(log_has("Game speed 3.00x: physics fell behind on 31 of the last 120 frames (limit 8 steps per frame at 60 Hz).") &&
			count_in_log("physics fell behind") == 1, "logged once per episode");
		at<int32_t>(ps + 0xE4) = 2;
		// level loading: MasterSceneCtrl+0x00 pending -> 1.0 held
		log_mark();
		at<uint32_t>(mscm + 0x00) = (uint32_t)sc9; frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f && log_has("Level loading: game speed held at 1.0 until the level is running."),
			"pending scene: +0x2E0 held at 1.0 (logged)");
		at<uint32_t>(mscm + 0x00) = 0; at<int32_t>(mscm + 0x40) = 1; frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "activating scene (+0x40): still 1.0");
		at<int32_t>(mscm + 0x40) = 0; frame(1);
		CHECK(at<float>(scene + 0x2E0) == 3.0f, "level running again: back to 3.0");
		at<int32_t>(mem(projlib) + 0xAC) = 3; frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "co-op: speed above 1 refused too (1.0)");
		at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
		set_slider("Game speed", 0.5f); draw("", "", true); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.5f, "slow motion 0.5 still works");
		log_mark();
		untick("Change game speed");
		CHECK(at<float>(scene + 0x2E0) == 1.0f && log_has("Game speed OFF (SceneNode+0x2E0 = 1.00)."), "unticked: 1.0, logged");
	}

	printf("== v0.2 session stats (spec A part 2): exit patch on DecreaseHealth 0x696203\n");
	uintptr_t fire = make_entity(cls_other, 0x40); // a fire volume / damage box: not a CharacterRoot
	uintptr_t e1 = mk_enemy(33, 200.0f), e2 = mk_enemy(33, 200.0f), e3 = 0;
	{
		hp(ror) = 60.0f;
		uint32_t r = dh(e1, 10.0f, ror, 5);
		CHECK(r == 0 && approx(hp(e1), 190.0f) && fk_dh_calls == 1 && last_regs, "unhooked: the fake DecreaseHealth (real prologue and exit bytes) "
			"takes 10 health; callee-saved registers and the stack come back unchanged");
		log_mark();
		tick("Count session stats");
		const uint8_t want[6] = { 0xE9, 0, 0, 0, 0, 0x90 };
		CHECK(at<uint8_t>(game::kDhExit) == want[0] && at<uint8_t>(game::kDhExit + 5) == 0x90 && rel_target(game::kDhExit) >= addon_lo &&
			rel_target(game::kDhExit) < addon_hi && code_is(game::kSigDhExit.va, game::kSigDhExit.bytes, 9) && at<uint8_t>(0x00696209) == 0xC9 &&
			prot_of(game::kDhExit) == PAGE_EXECUTE_READ, "0x696203: E9 -> add-on thunk + 90; the bytes before it and 'leave' at 0x696209 untouched; page PAGE_EXECUTE_READ");
		CHECK(log_has("Session stats: hook installed at 0x696203 (DecreaseHealth exit) -> 0x"), "logged 'hook installed'");
		CHECK(code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16), "stats alone: the DecreaseHealth entry is not patched");
		r = dh(e1, 10.0f, ror, 5);
		CHECK(r == 0 && approx(hp(e1), 180.0f) && last_regs, "hooked exit: the game's result and registers unchanged");
		{ // build 8 (review B6): the exit thunk runs the stats callback's float code on a reset FPU and restores the game's x87 state
			uintptr_t args = heap(0x20);
			at<float>(args + 4) = 0.0f; at<uint32_t>(args + 8) = (uint32_t)ror; at<int32_t>(args + 0xC) = 5;
			float h = hp(e1);
			uint32_t hb; memcpy(&hb, &h, 4);
			memset(fk_deep_out, 0, sizeof(fk_deep_out));
			call_dh_exit_deep(e1, mem(e1), args, hb, 0);
			CHECK(deep_ok(7) && fk_cc_esp0 == fk_cc_esp1 && approx(hp(e1), 180.0f),
				"build 8 (B6): DecreaseHealth exit with 7 live x87 registers: all 7 bit-exact afterwards, no stack fault, esp kept (fxsave / fninit / fxrstor)");
		}
		dh(e1, 5.0f, ror, -1);   // ragdoll increment: damage, not a hit
		dh(ror, 3.0f, e1, 7);    // an enemy hits you
		dh(ror, 2.0f, fire, 9);  // fire volume: damage taken, not a hit
		dh(e1, 4.0f, nite, 3);   // the AI partner hits an enemy
		hp(e2) = 3.0f;
		r = dh(e2, 10.0f, ror, 11); // knockout: only the 3 left count
		CHECK(r == 1 && hp(e2) == 0.0f, "knockout: health 3 -> 0, ret 1");
		e3 = mk_enemy(33, 2.0f);
		dh(e3, 5.0f, 0, 12);     // no inflictor: other knockout
		dh(nite, 4.0f, e1, 13);  // the partner is hit: not counted
		dh(e1, 0.0f, ror, 14);   // 0 damage: not a hit
		at<int32_t>(mem(charlib) + 0x28) = 1;
		dh(ror, 3.0f, e1, 15);   // heroes invulnerable: nothing taken
		at<int32_t>(mem(charlib) + 0x28) = 0;
		frame(1);
		draw("", "", true);
		CHECK(drew("You:     hits 2   damage 18.0   knockouts 1"), "You: hits 2 (the ragdoll increment is not a hit), damage 10+5+3 = 18.0 (overkill not counted), 1 knockout");
		CHECK(drew("Taken:   hits 1   damage 5.0   downed 0"), "Taken: 1 hit (the fire is not a hit), damage 3+2 = 5.0, invulnerable hit not counted");
		CHECK(drew("Partner: hits 1   damage 4.0   knockouts 0"), "Partner: 1 hit, damage 4.0");
		CHECK(drew("Other knockouts (environment, enemies): 1"), "other knockouts 1 (no inflictor)");
		CHECK(drew("Session stats (since ") && drew("Time in level: "), "panel header with 'since' time and the time in level");
		log_mark();
		draw("Copy to log##stats", "", true); frame(1);
		CHECK(log_has("STATS hits_dealt=2 dmg_dealt=18.00 kos=1 hits_taken=1 dmg_taken=5.00 downed=0 partner_hits=1 partner_dmg=4.00 partner_kos=0 other_kos=1 calls="),
			"Copy to log: the STATS line");
		draw("Reset##stats", "", true); frame(1);
		draw("", "", true);
		CHECK(log_has("Session stats reset.") && drew("You:     hits 0   damage 0.0   knockouts 0") && drew("Other knockouts (environment, enemies): 0"),
			"Reset: counters 0 (logged)");
		// the single-player versus opponent hero (playable, AI faction ENEMY) counts as an opponent, not as the partner
		at<int32_t>(brain_n + 0x8C) = 1; hp(nite) = 50.0f; hp(ror) = 60.0f;
		dh(nite, 4.0f, ror, 23);  // you hit the opponent
		dh(ror, 2.0f, nite, 24);  // the opponent hits you
		at<int32_t>(brain_n + 0x8C) = 0; hp(nite) = 50.0f; hp(ror) = 60.0f;
		frame(1);
		draw("", "", true);
		CHECK(drew("You:     hits 1   damage 4.0   knockouts 0") && drew("Taken:   hits 1   damage 2.0   downed 0") &&
			drew("Partner: hits 0   damage 0.0   knockouts 0"), "versus opponent (faction 1): your hit on it counted as yours, its hit on you as taken, nothing as partner");
		draw("Reset##stats", "", true); frame(1);
		untick("Count session stats");
		dh(e1, 10.0f, ror, 20);
		draw("", "", true);
		CHECK(drew("You:     hits 0   damage 0.0   knockouts 0") && at<uint8_t>(game::kDhExit) == 0xE9, "box off: nothing counted, the patch stays until unload");
		tick("Count session stats");
	}

	printf("== v0.2 combat (spec B): DecreaseHealth entry hook 0x695632\n");
	uintptr_t boss_u = make_entity(cls_enemy, 0x200); // Underboss by definition type 0x19
	{
		uintptr_t def_u = make_entity(cls_aidef, 0x100); at<int32_t>(mem(def_u) + 0) = 0x19; at<float>(mem(def_u) + 0x2C) = 500.0f;
		at<uint32_t>(mem(boss_u) + 0x14) = (uint32_t)def_u; at<int32_t>(mem(boss_u) + 0) = 77; at<float>(mem(boss_u) + 0x64) = 50.0f;
		at<float>(mem(boss_u) + 0x1C8) = 1.0f;
		at<float>(mem(boss) + 0x1C8) = 1.0f;
		CHECK(code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16), "no combat option changed yet: 0x695632 not patched");
		log_mark();
		set_slider("Damage taken by you (heroes)", 0.5f);
		draw("", "", true); frame(1);
		CHECK(at<uint8_t>(game::kDecreaseHealth) == 0xE9 && rel_target(game::kDecreaseHealth) >= addon_lo && rel_target(game::kDecreaseHealth) < addon_hi &&
			code_is(game::kDecreaseHealth + 5, game::kSigDecreaseHealth.bytes + 5, 11) && prot_of(game::kDecreaseHealth) == PAGE_EXECUTE_READ,
			"first option off its default: 0x695632 = E9 -> add-on, bytes 5..15 untouched, page PAGE_EXECUTE_READ");
		{
			const std::string t = log_text();
			unsigned tr = 0, dummy = 0;
			const size_t a = t.find("Combat: damage hook installed: DecreaseHealth 0x695632 -> 0x", g_log_mark);
			const bool parsed = a != std::string::npos && sscanf(t.c_str() + a, "Combat: damage hook installed: DecreaseHealth 0x695632 -> 0x%x (trampoline 0x%x)", &dummy, &tr) == 2;
			const uint8_t stolen[5] = { 0x55, 0x8D, 0x6C, 0x24, 0x90 };
			CHECK(parsed && code_is(tr, stolen, 5) && at<uint8_t>(tr + 5) == 0xE9 && rel_target(tr + 5) == 0x00695637,
				"trampoline 0x%08X: the stolen 'push ebp; lea ebp,[esp-0x70]', then jmp 0x695637", tr);
		}
		hp(ror) = 60.0f;
		uint32_t r = dh(ror, 10.0f, e1, 30);
		CHECK(r == 0 && approx(hp(ror), 55.0f) && fk_dh_seen == 5.0f && last_args_dmg == 10.0f && last_regs,
			"you x0.5: an enemy's 10 becomes 5; the caller's args+4 is 10 again after the call; registers and stack kept");
		hp(e1) = 200.0f;
		set_slider("Damage taken by enemies", 2.0f); draw("", "", true); frame(1);
		dh(e1, 10.0f, ror, 31);
		CHECK(approx(hp(e1), 180.0f), "enemies x2: 10 -> 20");
		set_slider("Enemy health", 4.0f); draw("", "", true); frame(1);
		dh(e1, 10.0f, ror, 32);
		CHECK(approx(hp(e1), 175.0f), "enemy health x4 with enemies x2: 10 x 2 / 4 = 5");
		hp(nite) = 50.0f;
		set_slider("Damage taken (AI partner)", 0.0f); draw("", "", true); frame(1);
		dh(nite, 10.0f, e1, 33);
		CHECK(approx(hp(nite), 50.0f) && fk_dh_seen == 0.0f, "AI partner x0: no health lost");
		// one-hit kills
		log_mark();
		tick("One-hit kills (enemies die from the first hit by Rorschach or Nite Owl)");
		const float hb1 = hp(e1);
		r = dh(e1, 1.0f, ror, 34);
		CHECK(r == 1 && hp(e1) == 0.0f && fk_dh_seen == hb1 + 1.0f, "one-hit (preview5): Rorschach's 1 damage becomes the remaining health + 1 "
			"(%.1f, not 100000); enemy dead, ret 1", (float)fk_dh_seen);
		hp(e2) = 200.0f;
		dh(e2, 1.0f, nite, 35);
		CHECK(hp(e2) == 0.0f, "one-hit: the AI partner's hit kills too");
		hp(e2) = 200.0f;
		dh(e2, 4.0f, e3, 36);
		CHECK(approx(hp(e2), 198.0f), "an enemy's hit on an enemy: no kill, the multipliers only (4 x 2 / 4 = 2)");
		dh(e2, 4.0f, 0, 37);
		CHECK(approx(hp(e2), 196.0f), "no inflictor (environment): no kill");
		at<float>(mem(e2) + 0x1C8) = 0.0f;
		dh(e2, 1.0f, ror, 38);
		CHECK(approx(hp(e2), 196.0f), "a scripted incoming factor 0 (+0x1C8) still gives 0 damage with one-hit on");
		at<float>(mem(e2) + 0x1C8) = 1.0f;
		const float bh = hp(boss);
		dh(boss, 1.0f, ror, 39);
		CHECK(approx(hp(boss), bh - 1.0f), "boss (Twilight Lady, type 35), 'Also bosses' off: untouched (1 damage)");
		dh(boss_u, 2.0f, ror, 40);
		CHECK(approx(hp(boss_u), 48.0f), "Underboss by definition type 0x19: untouched without 'Also bosses'");
		tick("Also bosses (Underboss, Twilight Lady, versus opponent)");
		at<float>(mem(boss) + 0x68) = 300.0f; hp(boss) = 1000.0f;
		dh(boss, 1.0f, ror, 41);
		CHECK(hp(boss) == 300.0f, "'Also bosses': the Twilight Lady gets her remaining health + 1 but her min health (300) holds");
		dh(boss_u, 1.0f, ror, 42);
		CHECK(hp(boss_u) == 1.0f, "'Also bosses': the Underboss drops to 1 and never dies (his own clamp)");
		at<float>(mem(boss) + 0x68) = 0.0f;
		// versus opponent: a playable AI hero with faction ENEMY is a boss, not the partner
		at<int32_t>(brain_n + 0x8C) = 1;
		untick("Also bosses (Underboss, Twilight Lady, versus opponent)");
		hp(nite) = 50.0f;
		dh(nite, 10.0f, e1, 43);
		CHECK(approx(hp(nite), 40.0f), "versus opponent (playable, faction 1): treated as a boss, partner x0 does not apply, bosses off -> 10 (hp %.2f, seen %.2f, inv %d)", hp(nite), (float)fk_dh_seen, at<int32_t>(mem(nite) + 0x6C));
		at<int32_t>(brain_n + 0x8C) = 0;
		// untouched values
		hp(e2) = 100.0f;
		dh(e2, -5.0f, ror, 44);
		CHECK(fk_dh_seen == -5.0f, "negative damage (healing): passed through unchanged");
		dh(e2, NAN, ror, 45);
		CHECK(isnan(fk_dh_seen) && isnan(last_args_dmg), "NaN damage: passed through unchanged");
		frame(1);
		draw("", "", true);
		CHECK(drew("Damage hook: installed (DecreaseHealth 0x695632) | hits") && drew("one-hit kills 4, boss hits left alone 3"),
			"overlay: hook line with counters (4 one-hit kills incl. the two boss hits; build 8 (B5): the factor-0 hit left unchanged is no longer counted; 3 boss hits left alone)");
		// combat + stats together: the one-hit kill counts as a knockout with the health that was left
		draw("Reset##stats", "", true); frame(1);
		hp(e2) = 37.0f;
		dh(e2, 1.0f, ror, 46);
		draw("", "", true);
		CHECK(drew("You:     hits 1   damage 37.0   knockouts 1"), "stats see the one-hit kill: 1 hit, damage 37.0 (what was left), 1 knockout");
		// gate: back to the defaults -> the original path only (calls still counted)
		log_mark();
		draw("x1##hero2|x1##enemy1|x1##ehealth1|x1##partner2", "One-hit kills (enemies die from the first hit by Rorschach or Nite Owl)", true);
		frame(1);
		hp(ror) = 60.0f;
		dh(ror, 10.0f, e1, 47);
		CHECK(approx(hp(ror), 50.0f) && fk_dh_seen == 10.0f && at<uint8_t>(game::kDecreaseHealth) == 0xE9,
			"all options back to their defaults: hook stays, damage untouched (10)");
		CHECK(log_has("Combat: damage taken x1.00 you, x1.00 AI partner, x1.00 enemies; enemy health x1.00; one-hit kills off; bosses off."),
			"settled change logged once");
		draw("Write one status line now", "", false); frame(1);
		CHECK(log_has("dmg=you x1.00 partner x1.00 enemies x1.00 health x1.00 onehit=0 bosses=0 hook=on"), "status line has the combat fields");
	}

	printf("== v0.2 enemy mood: aggressive (spec B 2.4), switches, undo\n");
	{
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(active);
		mind(enemies[0]) = 1; mind(enemies[1]) = 0; mind(enemies[2]) = 0; mind(enemies[3]) = 1; mind(boss) = 0;
		log_mark();
		tick("Enemies aggressive (experimental)");
		CHECK(mind(enemies[1]) == 1 && mind(enemies[2]) == 1 && mind(enemies[0]) == 1 && mind(enemies[3]) == 1, "aggressive: waiting (0) enemies set to 1");
		CHECK(mind(boss) == 0 && at<int32_t>(mem(not_char) + 0x78) == 7, "boss and the non-character left alone");
		CHECK(log_has("Enemy mood: aggressive (m_iStateOfMind +0x78 kept at 1 on eligible enemies; bosses excluded)."), "logged");
		// Evaluate read: an eligible waiting enemy reads 1, the stored value is not changed by the filter
		mind(enemies[2]) = 0;
		uintptr_t cell = enemies[2];
		uint32_t seen = call_eval(&cell);
		CHECK(seen == 1 && mind(enemies[2]) == 0, "Evaluate reads 1 for a waiting enemy (stored 0 unchanged by the filter)");
		cell = boss;
		CHECK(call_eval(&cell) == 0, "Evaluate reads the boss's real 0");
		// SetAIState(0) on enemy 2 and the boss: the post-hook wakes the enemy, not the boss
		uintptr_t trig = make_entity(cls_other, 0x100);
		at<int32_t>(mem(trig) + 0x1C) = 1; at<int32_t>(mem(trig) + 0x28) = 0; at<uint32_t>(mem(trig) + 0x50) = (uint32_t)make_list({ enemies[2], boss });
		at<uint32_t>(game::kGSelf) = (uint32_t)trig;
		((Handler_t)game::kSetAIState)(nullptr, nullptr);
		CHECK(mind(enemies[2]) == 1 && mind(boss) == 0, "level trigger SET_AI_STATE 0: enemy woken again right after, boss stays 0");
		// SetAggressive in aggressive mode: no change by the hook
		at<uint32_t>(game::kGSelf) = (uint32_t)enemies[0];
		group_for_sa = { enemies[0], enemies[1] };
		((Handler_t)game::kSetAggressive)(nullptr, nullptr);
		CHECK(mind(enemies[0]) == 1 && mind(enemies[1]) == 1, "SetAggressive in aggressive mode: left as the game set it (1)");
		frame(1);
		// the game sets one woken enemy to something else: undo leaves it alone
		mind(enemies[1]) = 5;
		log_mark();
		tick("Enemies ignore you (idle)"); // direct switch: aggressive undo first, then passive
		CHECK(log_has("Enemy mood: game default; ") && log_has("Passive enemies ON"), "direct aggressive -> passive switch: aggressive undo logged, then passive ON");
		CHECK(mind(enemies[0]) == 0 && mind(enemies[2]) == 0 && mind(enemies[3]) == 0, "passive now holds them at 0");
		untick("Enemies ignore you (idle)");
		CHECK(mind(enemies[0]) == 1 && mind(enemies[3]) == 1 && mind(enemies[2]) == 0 && mind(boss) == 0,
			"back to game default: originally aggressive enemies 1, the originally waiting enemy 2 back to 0, boss 0");
		CHECK(mind(enemies[1]) == 5, "enemy 1 (the game set it to 5 while aggressive): aggressive undo left it alone; passive saved 5 and put it back");
		mind(enemies[1]) = 0;
	}

	printf("== v0.2 unlock all abilities (spec B 3): flag only in game modes 1..3, maxima, undo, no save-state write\n");
	{
		at<float>(mem(ror) + 0x140) = 1.4f; at<float>(mem(ror) + 0x134) = 1.0f;
		at<float>(mem(nite) + 0x130) = 1.6f; at<float>(mem(nite) + 0x12C) = 1.0f; at<float>(mem(nite) + 0x128) = 0.0f;
		at<int32_t>(mem(charlib) + 0x2C) = 0;
		std::vector<uint8_t> gsc_before(reinterpret_cast<uint8_t *>(mem(gsc)), reinterpret_cast<uint8_t *>(mem(gsc)) + 0x100);
		const size_t sbh_n0 = sbh_calls.size();
		at<int32_t>(mem(projlib) + 0xAC) = 4; // main menu
		log_mark();
		tick("Unlock all abilities (this session only - nothing is saved)");
		frame(2);
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 0 && at<float>(mem(ror) + 0x140) == 1.4f, "main menu (mode 4): flag and maxima not written");
		at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 1, "mode 1: characterlib+0x2C = 1");
		CHECK(approx(at<float>(mem(ror) + 0x140), 2.4f) && approx(at<float>(mem(nite) + 0x130), 2.4f),
			"maxima 1.4 + 10 x 0.1 = 2.4 (Rorschach rage, Nite Owl charge)");
		CHECK(log_has("Unlock all abilities ON: characterlib+0x2C g_tAllAbilitiesUnlocked was 0, now 1") &&
			log_has("Unlock all abilities: Rorschach max rage 1.40 -> 2.40.") && log_has("Unlock all abilities: Nite Owl max charge 1.60 -> 2.40."), "logged");
		at<float>(mem(ror) + 0x134) = 2.3f; at<float>(mem(nite) + 0x12C) = 2.2f; at<float>(mem(nite) + 0x128) = 2.0f;
		at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 0, "back in the main menu while ticked: original flag put back");
		at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 1, "level again: flag 1 again");
		at<float>(mem(ror) + 0x140) = 2.4f; at<float>(mem(nite) + 0x130) = 2.4f;
		at<float>(mem(ror) + 0x134) = 2.3f; at<float>(mem(nite) + 0x12C) = 2.2f; at<float>(mem(nite) + 0x128) = 2.0f;
		log_mark();
		untick("Unlock all abilities (this session only - nothing is saved)");
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 0 && at<float>(mem(ror) + 0x140) == 1.4f && at<float>(mem(nite) + 0x130) == 1.6f,
			"unticked: flag 0, maxima back to 1.4 / 1.6");
		CHECK(at<float>(mem(ror) + 0x134) == 1.4f && at<float>(mem(nite) + 0x12C) == 1.6f && at<float>(mem(nite) + 0x128) == 1.6f,
			"meters above the old maxima clamped (rage 1.4, charge 1.6, armour 1.6)");
		CHECK(log_has("Unlock all abilities OFF: flag back to 0, 2 meter maximum(s) restored."), "logged");
		CHECK(sbh_calls.size() == sbh_n0 && memcmp(gsc_before.data(), reinterpret_cast<void *>(mem(gsc)), 0x100) == 0,
			"no engine command sent and GameStateCtrl (the save-state owner) not written");
	}

	printf("== v0.2 AI partner (spec B 4): IsAIPartner rule, own invulnerable box\n");
	{
		at<int32_t>(mem(nite) + 0x6C) = 0;
		at<int32_t>(brain_n + 0x8C) = 1; // versus opponent
		tick("Invulnerable heroes");
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && at<int32_t>(mem(nite) + 0x6C) == 0, "versus opponent (faction 1): never made invulnerable");
		draw("", "", true);
		CHECK(drew("[x] Invulnerable (AI partner) (disabled)") && drew("no AI partner (co-op or no level)"), "AI partner section greyed out (no partner)");
		at<int32_t>(brain_n + 0x8C) = 0; frame(1);
		CHECK(at<int32_t>(mem(nite) + 0x6C) == 1, "the real AI partner (faction 0): m_tInvulnerable = 1 (the partner box followed 'Invulnerable heroes')");
		untick("Invulnerable (AI partner)");
		CHECK(at<int32_t>(mem(nite) + 0x6C) == 0 && at<int32_t>(mem(charlib) + 0x28) == 1, "partner box off alone: partner flag restored, heroes flag stays");
		draw("", "", true);
		CHECK(drew("Partner: Nite Owl (AI), hp ") && drew("invulnerable no, damage x1.00"), "partner status line");
		untick("Invulnerable heroes");
	}

	printf("== v0.2 checkpoint / level select (spec C 1): plain writes, refusals R2..R9, follow-up\n");
	{
		at<int32_t>(mem(gsc) + 0x24) = 920;
		frame(1);
		draw("", "", true);
		CHECK(drew("Current: Bordello, checkpoint 920 (CheckPoint03)") && drew("<*> 901 CheckPoint01   (start of the level)##cp901") &&
			drew("930 CheckPoint04##cp930") && drew("920 CheckPoint03   <- current##cp920"), "panel: current level / checkpoint, list of the 14 Bordello checkpoints");
		auto msc_snap = [&]() { return std::vector<uint8_t>(reinterpret_cast<uint8_t *>(mscm), reinterpret_cast<uint8_t *>(mscm) + 0x48); };
		// saved progress: none readable yet -> the modal says it could not be read; then a LevelProgressState whose
		// m_iLastCheckpoint[0] (single player Rorschach) is 950
		draw("999 CheckPoint12_beforePvsP##cp999", "", true); draw("Load selected checkpoint", "", true);
		CHECK(drew("Your saved progress could not be read: if this checkpoint is beyond it, reaching the next checkpoint saves it as played."),
			"no LevelProgressState: the modal says the progress could not be read");
		draw("Cancel", "", true);
		uintptr_t lps = make_entity(cls_other, 0x40);
		at<uint32_t>(mem(lps) + 0x08) = (uint32_t)make_list({ 950, 0, 0, 0 });
		at<uint32_t>(mem(gsc) + 0x08) = (uint32_t)lps;
		frame(1);
		draw("999 CheckPoint12_beforePvsP##cp999", "", true); draw("Load selected checkpoint", "", true);
		CHECK(drew("This checkpoint is beyond your saved progress (furthest saved checkpoint 950); reaching the next checkpoint saves it as played.") &&
			drew("Your furthest saved checkpoint in this game mode: 950"), "999 with saved progress 950: the modal warns that it would be saved as played");
		draw("Cancel", "", true);
		draw("930 CheckPoint04##cp930", "", true); draw("Load selected checkpoint", "", true);
		CHECK(!drew("This checkpoint is beyond your saved progress") && !drew("could not be read"), "930 (not beyond 950): no warning");
		draw("Cancel", "", true);
		const std::vector<uint8_t> m0 = msc_snap();
		draw("930 CheckPoint04##cp930", "", true);
		draw("Load selected checkpoint", "", true);
		CHECK(drew("modal 'Load checkpoint?'") && drew("default focus: Cancel"), "Load opens a confirmation modal; Cancel has the default focus");
		draw("Cancel", "", true); frame(1);
		CHECK(msc_snap() == m0 && at<int32_t>(mem(gsc) + 0x24) == 920, "Cancel: nothing written");
		log_mark();
		draw("Load selected checkpoint", "", true);
		draw("Load", "", true); frame(1);
		CHECK(at<int32_t>(mem(gsc) + 0x24) == 930 && at<int32_t>(mscm + 4) == 1 && at<int32_t>(mscm + 8) == 1 && at<uint32_t>(mscm + 0) == (uint32_t)sc9,
			"Load: GameStateCtrl+0x24 = 930, restore 1, fade 1, pending scene = the Bordello SceneScope (scene id 9)");
		{
			char want[300];
			snprintf(want, sizeof(want), "Checkpoint select: loading scene 9 (Bordello) at checkpoint 930 CheckPoint04 (GameStateCtrl+0x24 930 -> was 920; MasterSceneCtrl pending 0x%08X, restore 1).", (unsigned)sc9);
			CHECK(log_has(want), "logged: %s", want);
		}
		// the game takes the request: pending cleared, activating, then running
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 1; frame(1);
		at<int32_t>(mscm + 0x40) = 0; frame(1);
		CHECK(log_has("Checkpoint select: level running again after ") && log_has("GameStateCtrl+0x24 = 930, registered checkpoints 14."), "follow-up: level running again (logged)");
		log_mark();
		draw("Restart at last checkpoint", "", true); draw("Reload", "", true); frame(1);
		CHECK(log_has("Checkpoint select: refused (pressed twice within 2 s)."), "R9: a second load within 2 s is refused");
		Sleep(2100);
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 4) = 0; at<int32_t>(mscm + 8) = 0;
		const std::vector<uint8_t> m1 = msc_snap();
		// the panel greys the buttons out when it already sees a refusal, so each condition is set after the press
		// and before the 'present' that runs the request (the same race the add-on must handle in the game)
		auto push_load = [&](int id) {
			draw((std::string(id == 930 ? "930 CheckPoint04##cp930" : id == 999 ? "999 CheckPoint12_beforePvsP##cp999" : "940 CheckPoint05##cp940")).c_str(), "", true);
			draw("Load selected checkpoint", "", true); draw("Load", "", true);
		};
		auto refused = [&](const char *what, const char *log, std::function<void()> set, std::function<void()> clear) {
			frame(1);
			log_mark();
			push_load(930);
			set(); frame(1); clear();
			CHECK(log_has(log) && msc_snap() == m1 && at<int32_t>(mem(gsc) + 0x24) == 930, "%s: refused ('%s'), nothing written", what, log);
		};
		const uint32_t scenes = at<uint32_t>(mscm + 0x1C), ids = at<uint32_t>(mem(gsc) + 0x1C);
		refused("R3 main menu", "Checkpoint select: refused (main menu: use the game's own level select).",
			[&] { at<int32_t>(mem(projlib) + 0xAC) = 4; }, [&] { at<int32_t>(mem(projlib) + 0xAC) = 1; });
		refused("R4 activating", "refused (a level load is already pending or running)", [&] { at<int32_t>(mscm + 0x40) = 1; }, [&] { at<int32_t>(mscm + 0x40) = 0; });
		refused("R4 pending", "refused (a level load is already pending or running)", [&] { at<uint32_t>(mscm + 0) = (uint32_t)sc8; }, [&] { at<uint32_t>(mscm + 0) = 0; });
		refused("R5 game menu open", "refused (the game's pause or game-over menu is open, or its menu input is locked)",
			[&] { at<int32_t>(mem(lsc) + 0) = 1; }, [&] { at<int32_t>(mem(lsc) + 0) = 0; });
		refused("R5 game-over menu", "refused (the game's pause or game-over menu is open, or its menu input is locked)",
			[&] { at<int32_t>(mem(lsc) + 4) = 1; }, [&] { at<int32_t>(mem(lsc) + 4) = 0; });
		refused("R5 menu input locked", "refused (the game's pause or game-over menu is open, or its menu input is locked)",
			[&] { at<int32_t>(mem(scl) + 0x14) = 1; }, [&] { at<int32_t>(mem(scl) + 0x14) = 0; });
		const uint32_t preq = at<uint32_t>(mscm + 0x3C);
		refused("R6 pause requester", "refused (something holds the game paused (pause menu, tutorial pop-up))",
			[&] { at<uint32_t>(mscm + 0x3C) = (uint32_t)make_list({ ror }); }, [&] { at<uint32_t>(mscm + 0x3C) = preq; });
		refused("R2 level list", "refused (the game's level list is not loaded)",
			[&] { at<uint32_t>(mscm + 0x1C) = (uint32_t)make_list({ sc9 }); }, [&] { at<uint32_t>(mscm + 0x1C) = scenes; });
		refused("R2 no LevelSceneCtrl", "refused (no level running", [&] { at<uint32_t>(mem(scl) + 8) = 0; }, [&] { at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc; });
		refused("R7 not registered", "refused (checkpoint 930 is not registered in the running level (3 registered))",
			[&] { at<uint32_t>(mem(gsc) + 0x1C) = (uint32_t)make_list({ 901, 910, 920 }); }, [&] { at<uint32_t>(mem(gsc) + 0x1C) = ids; });
		refused("R1 feature off is covered at a reload; R8 player locked (first press)",
			"refused (a cutscene or scripted sequence holds the player; press again within 3 s to load anyway)",
			[&] { at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ e1 }); }, [&] {});
		log_mark(); push_load(930); frame(1);
		CHECK(log_has("Checkpoint select: loading scene 9 (Bordello) at checkpoint 930") && at<uint32_t>(mscm + 0) == (uint32_t)sc9,
			"R8 second press within 3 s: goes ahead");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 1; frame(1); at<int32_t>(mscm + 0x40) = 0; frame(1);
		Sleep(2100);
		// a write that fails: MasterSceneCtrl members read-only -> GameStateCtrl+0x24 put back
		{
			DWORD old = 0, dummy = 0;
			at<int32_t>(mem(gsc) + 0x24) = 920;
			VirtualProtect(reinterpret_cast<void *>(mscm), 4096, PAGE_READONLY, &old);
			log_mark(); push_load(940); frame(1);
			VirtualProtect(reinterpret_cast<void *>(mscm), 4096, old, &dummy);
			CHECK(log_has("refused (a write to GameStateCtrl / MasterSceneCtrl failed; earlier writes put back)") && at<int32_t>(mem(gsc) + 0x24) == 920,
				"a failed write: refused, GameStateCtrl+0x24 put back to 920");
		}
		// level start: restore 0, +0x24 left to the game
		log_mark();
		draw("Restart level from the start", "", true); draw("Restart", "", true); frame(1);
		CHECK(at<int32_t>(mscm + 4) == 0 && at<int32_t>(mscm + 8) == 1 && at<uint32_t>(mscm + 0) == (uint32_t)sc9 && at<int32_t>(mem(gsc) + 0x24) == 920,
			"Restart level from the start: restore 0, fade 1, pending Bordello, +0x24 untouched");
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 1; frame(1); at<int32_t>(mscm + 0x40) = 0; frame(1);
		Sleep(2100);
		// another level (no registration check: its checkpoints are not loaded yet)
		log_mark();
		draw("Nightclub", "", true);
		draw("710 CheckPoint02##cp710", "", true);
		draw("Load selected checkpoint", "", true); draw("Load", "", true); frame(1);
		CHECK(at<int32_t>(mem(gsc) + 0x24) == 710 && at<uint32_t>(mscm + 0) == (uint32_t)sc7 && at<int32_t>(mscm + 4) == 1,
			"Nightclub CheckPoint02 (710) from Bordello: +0x24 = 710, pending = the Nightclub SceneScope, restore 1");
		// the load never starts: after 10 s the request is withdrawn and the old values put back
		const int32_t was8 = at<int32_t>(mscm + 8);
		Sleep(10200); frame(1);
		CHECK(log_has("Checkpoint select: the load did not start within 10 s; request withdrawn (MasterSceneCtrl+0x00 back to 0, +0x04 0, +0x08 1, GameStateCtrl+0x24 put back).") &&
			at<uint32_t>(mscm + 0) == 0 && at<int32_t>(mscm + 4) == 0 && at<int32_t>(mscm + 8) == was8 && at<int32_t>(mem(gsc) + 0x24) == 920,
			"no start within 10 s: request withdrawn (+0x00 = 0, +0x04 / +0x08 / GameStateCtrl+0x24 back to 0 / 1 / 920), logged");
		draw("", "", true);
		CHECK(drew("the request was withdrawn (nothing changed)"), "panel says the request was withdrawn");
		// a request the game has taken over (activating) is not withdrawn, and the panel says it is still pending
		Sleep(2100);
		log_mark();
		draw("710 CheckPoint02##cp710", "", true);
		draw("Load selected checkpoint", "", true); draw("Load", "", true); frame(1);
		at<int32_t>(mscm + 0x40) = 0; at<uint32_t>(mscm + 0) = (uint32_t)sc8; // someone else's scene now pending
		Sleep(10200); frame(1);
		CHECK(log_has("the request could NOT be withdrawn") && at<uint32_t>(mscm + 0) == (uint32_t)sc8, "pending scene no longer ours: left alone, logged 'still pending'");
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 4) = 0; at<int32_t>(mem(gsc) + 0x24) = 920;
		draw("Bordello", "", true); frame(1);
	}

	typedef void(__attribute__((thiscall)) * Upd_t)(void *);
	auto update = [&]() { ((Upd_t)(uintptr_t)at<uint32_t>(0x009FD310))((void *)scene); }; // the game's frame calls SceneNode::Update
	printf("== v0.2 teleport (spec C 2): slots, post-update queue on slot 0x9FD310, partner modes, refusals\n");
	{
		at<int32_t>(mem(gsc) + 0x24) = 930;
		at<float>(ror + 0x88) = 1.5f; at<float>(ror + 0x8C) = 2.5f; at<float>(ror + 0x90) = -3.0f; hp(ror) = 60.0f; hp(nite) = 50.0f;
		at<int32_t>(mem(phys_r) + 4) = 0; at<int32_t>(mem(phys_n) + 4) = 1;
		frame(1);
		log_mark();
		fk_q_ecx = 0;
		draw("Save##tp1", "", true); frame(1);
		CHECK(log_has("Teleport slot 1 saved: scene 9 pos (1.50, 2.50, -3.00) yaw 90 deg (partner too).") && fk_q_ecx == (uint32_t)(nite + 0x58),
			"slot 1 saved: position from +0x88, facing from PivotNode::GetWorldOrient 0x481E33 (matrix at +0x58), partner too");
		draw("", "", true);
		CHECK(drew("Slot 1: Bordello, height 3 m") && drew("Slot 2: empty") && drew("(Go##tp2) (disabled)"), "panel: slot 1 label, empty slot 2 greyed out");
		CHECK(at<uint32_t>(0x009FD310) == 0x00496294, "no Go yet: slot 0x9FD310 untouched");
		at<float>(ror + 0x88) = 10.0f;
		sbh_calls.clear();
		log_mark();
		draw("Go##tp1", "", true); frame(1);
		CHECK(at<uint32_t>(0x009FD310) >= addon_lo && at<uint32_t>(0x009FD310) < addon_hi && prot_of(0x009FD310) == PAGE_READONLY &&
			log_has("Engine queue: SceneNode::Update slot 0x9FD310 now points to the add-on"), "first Go: slot 0x9FD310 -> add-on (page protection restored), logged");
		CHECK(sbh_calls.empty(), "queued in 'present', nothing sent yet");
		const int upd0 = fk_upd_calls;
		volatile uint32_t e0, e1v;
		asm volatile("mov %%esp, %0" : "=r"(e0));
		update();
		asm volatile("mov %%esp, %0" : "=r"(e1v));
		CHECK(fk_upd_calls == upd0 + 1 && e0 == e1v, "the hooked SceneNode::Update ran the original once, stack balanced");
		bool seq = sbh_calls.size() == 4 && sbh_calls[0].hash == 0xF2A3B77E && sbh_calls[0].self == (uint32_t)phys_r &&
			sbh_calls[1].hash == 0xD5D552E9 && sbh_calls[1].self == (uint32_t)ror && sbh_calls[2].hash == 0xF2A3B77E && sbh_calls[2].self == (uint32_t)phys_n &&
			sbh_calls[3].hash == 0xD5D552E9 && sbh_calls[3].self == (uint32_t)nite;
		CHECK(seq, "after the update: grappling query on Rorschach's physics, teleport Rorschach, grappling query on the partner, teleport the partner (%d calls)", (int)sbh_calls.size());
		if (seq)
		{
			const float *a = sbh_calls[1].a, *b = sbh_calls[3].a;
			CHECK(a[0] == 1.5f && a[1] == 2.5f && a[2] == -3.0f && approx(a[4], 0.7071f) && approx(a[6], 0.7071f),
				"hero args {x, y, z, qx, qy, qz, qw} = the saved position and facing");
			CHECK(approx(b[0], 2.5f) && approx(b[1], 2.7f) && approx(b[2], -3.0f) && approx(b[4], 0.7071f),
				"partner 'next to me' (default): hero position + (1.0, 0.2, 0.0), the hero's facing");
		}
		frame(1);
		CHECK(log_has("Teleport: Rorschach to slot 1") && log_has("partner next to him. SendByHash -> 1/1."), "result logged from 'present'");
		// partner modes
		sbh_calls.clear();
		draw("leave##tp", "", true); draw("Go##tp1", "", true); frame(1); update(); frame(1);
		CHECK(sbh_calls.size() == 2 && sbh_calls[1].self == (uint32_t)ror, "partner 'leave': only the hero is moved");
		sbh_calls.clear();
		draw("own saved spot##tp", "", true); draw("Go##tp1", "", true); frame(1); update(); frame(1);
		CHECK(sbh_calls.size() == 4 && sbh_calls[3].a[0] == 3.0f && sbh_calls[3].a[1] == 2.5f && sbh_calls[3].a[2] == -4.0f,
			"partner 'own saved spot': the partner to its own saved position (3.0, 2.5, -4.0)");
		draw("next to me##tp", "", true);
		// camera notify (experimental)
		sbh_calls.clear();
		tick("Also tell the camera (experimental)"); draw("Go##tp1", "", true); frame(1); update(); frame(1);
		CHECK(sbh_calls.size() == 5 && sbh_calls[4].self == (uint32_t)pctrl && sbh_calls[4].hash == 0xD5D552E9, "camera box: PlayerCtrl.command_teleport sent to the hero's PlayerCtrl too");
		untick("Also tell the camera (experimental)");
		// refusals in the hook
		auto go_refused = [&](const char *what, const char *log) {
			sbh_calls.clear(); log_mark();
			draw("Go##tp1", "", true); frame(1); update(); frame(1);
			bool no_tp = true;
			for (auto &c : sbh_calls) no_tp &= c.hash != 0xD5D552E9;
			CHECK(no_tp && log_has(log), "%s: no teleport ('%s')", what, log);
		};
		at<int32_t>(mem(phys_r) + 4) = 2; go_refused("ragdoll (physics state 2)", "Teleport refused: the character is busy (physics state 2"); at<int32_t>(mem(phys_r) + 4) = 0;
		at<int32_t>(mem(ror) + 0x198) = 1; go_refused("placeholder", "Teleport refused: the character is a placeholder."); at<int32_t>(mem(ror) + 0x198) = 0;
		hp(ror) = 0.0f; go_refused("dead", "Teleport refused: the character is dead or not found."); hp(ror) = 60.0f;
		fk_grapple_phys = (uint32_t)phys_r; go_refused("grappling", "Teleport refused: the character is on the grappling hook."); fk_grapple_phys = 0;
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ e1 }); go_refused("player locked", "Teleport refused: a cutscene or scripted sequence holds the player."); at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
		// other level: refused when queued (the panel greys Go out, so the level changes between the press and 'present')
		frame(1);
		log_mark(); draw("Go##tp1", "", true); at<int32_t>(mem(gsc) + 0x24) = 750; frame(1);
		CHECK(log_has("Teleport refused: the slot was saved in another level."), "slot saved in Bordello, now in the Nightclub: refused");
		at<int32_t>(mem(gsc) + 0x24) = 930; frame(1);
		// expired: queued, the update does not run for 2 s
		sbh_calls.clear(); log_mark();
		draw("Go##tp1", "", true); frame(1); Sleep(2100); update(); frame(1);
		CHECK(sbh_calls.empty() && log_has("Teleport refused: expired: the game did not update for 2 s (minimised?)."), "queued entry older than 2 s: dropped, logged");
		// co-op: the other hero is a player and is never moved
		sbh_calls.clear();
		at<int32_t>(mem(projlib) + 0xAC) = 3; draw("Go##tp1", "", true); frame(1); update(); frame(1);
		CHECK(sbh_calls.size() == 2, "co-op: only the hero (the other hero is a player)");
		at<int32_t>(mem(projlib) + 0xAC) = 1;
		// checkpoint position from the table: own column, identity orientation
		sbh_calls.clear();
		draw("CheckPoint04 (930)##tpcp", "", true); draw("Go##tpcp", "", true); frame(1); update(); frame(1);
		CHECK(sbh_calls.size() >= 2 && approx(sbh_calls[1].a[0], 0.644f) && approx(sbh_calls[1].a[1], 16.0f) && approx(sbh_calls[1].a[2], -0.085f) &&
			sbh_calls[1].a[6] == 1.0f && sbh_calls[1].a[4] == 0.0f, "Go to a checkpoint position: CheckPoint04 (Rorschach column 0.644, 16, -0.085), identity quaternion");
		// quick jump (experimental): +0x24 = id and restore_checkpoint sent to GameStateCtrl from the hook
		sbh_calls.clear(); log_mark();
		tick("Allow quick jump without reload (experimental)");
		draw("940 CheckPoint05##cp940", "", true); draw("Quick jump to the selected checkpoint", "", true);
		CHECK(drew("modal 'Quick jump?'") && drew("default focus: Cancel"), "quick jump asks first (Cancel focused)");
		draw("Jump", "", true); frame(1);
		// a second press right away (double click): refused, only one restore_checkpoint is sent
		draw("Quick jump to the selected checkpoint", "", true); draw("Jump", "", true); frame(1);
		CHECK(log_has("Checkpoint select: refused (quick jump: pressed twice within 2 s)."), "quick jump twice within 2 s: the second is refused");
		CHECK(at<int32_t>(mem(gsc) + 0x24) == 930 && sbh_calls.empty(), "quick jump queued: nothing written before the update");
		update(); frame(1);
		CHECK(at<int32_t>(mem(gsc) + 0x24) == 940 && sbh_calls.size() == 1 && sbh_calls[0].self == (uint32_t)gsc && sbh_calls[0].hash == 0x8EA8828E && !sbh_calls[0].has_args,
			"after the update: GameStateCtrl+0x24 = 940, SendByHash(GameStateCtrl, restore_checkpoint, NULL)");
		CHECK(log_has("Checkpoint select: quick jump to CheckPoint05 (940)"), "logged");
		untick("Allow quick jump without reload (experimental)");
		draw("", "", true);
		CHECK(drew("Hook: installed (SceneNode::Update 0x496294) | teleports"), "panel: hook line");
	}

	printf("== v0.2 unlock all abilities: heroes created with the flag set get the game's recompute on untick\n");
	{
		// the heroes were created while the flag was set (level load / restart): their maxima are already 2.4
		at<int32_t>(mem(charlib) + 0x2C) = 0;
		at<float>(mem(ror) + 0x140) = 2.4f; at<float>(mem(nite) + 0x130) = 2.4f;
		at<float>(mem(ror) + 0x134) = 2.3f; at<float>(mem(nite) + 0x12C) = 2.2f; at<float>(mem(nite) + 0x128) = 2.0f;
		log_mark();
		tick("Unlock all abilities (this session only - nothing is saved)");
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 1 && !log_has("max rage") && !log_has("max charge"), "flag on; nothing saved (maxima already at the flagged value)");
		sbh_calls.clear(); fk_ability_max = 1.6f;
		untick("Unlock all abilities (this session only - nothing is saved)");
		CHECK(at<int32_t>(mem(charlib) + 0x2C) == 0 && sbh_calls.empty() && at<float>(mem(ror) + 0x140) == 2.4f, "untick: flag 0 at once; the recompute waits for the update");
		update(); frame(1);
		bool calls = sbh_calls.size() == 2;
		for (auto &c : sbh_calls) calls &= c.hash == 0x2055AC2C && !c.has_args && (c.self == (uint32_t)ror || c.self == (uint32_t)nite);
		CHECK(calls, "after the update: SendByHash(hero, command_ability_unlocked 0x2055AC2C, NULL) for both heroes (%d calls)", (int)sbh_calls.size());
		CHECK(at<float>(mem(ror) + 0x140) == 1.6f && at<float>(mem(nite) + 0x130) == 1.6f && at<float>(mem(ror) + 0x134) == 1.6f &&
			at<float>(mem(nite) + 0x12C) == 1.6f && at<float>(mem(nite) + 0x128) == 1.6f, "the game's maxima (1.6) stand; meters above them clamped");
		CHECK(log_has("Unlock all abilities: the game recomputed the meter maxima (CharacterRoot.command_ability_unlocked 0x2055AC2C sent to 2 hero(es)): "
			"Rorschach max rage 1.60, Nite Owl max charge 1.60."), "logged");
		at<float>(mem(ror) + 0x140) = 1.4f; at<float>(mem(nite) + 0x130) = 1.6f; at<float>(mem(ror) + 0x134) = 1.0f; at<float>(mem(nite) + 0x12C) = 1.0f;
	}

	printf("== v0.2 hotkeys (spec C 4): rising edge, exact modifiers, overlay / foreground rules, double press, rebinding\n");
	{
		auto keys = [&](std::initializer_list<int> down) { for (int vk = 0; vk < 256; ++vk) set_key(vk, 0); for (int vk : down) set_key(vk, 1); };
		at<int32_t>(mem(charlib) + 0x28) = 0;
		{
			// 0.2.0-preview7 (review finding NIT-6): the modifiers first; a binding's own key only when they match. With the default
			// bindings (9 bound, all Ctrl+...) and no key held: 3 polls per frame (build 6: 3 + 9 = 12 [measured]); with Ctrl held, 3 + 9
			auto key_polls = (long (*)())GetProcAddress(addon, "wm_test_key_polls");
			CHECK(key_polls != nullptr, "NIT-6: self-test control wm_test_key_polls found");
			if (key_polls)
			{
				keys({}); frame(1);
				long k0 = key_polls(); frame(1); const long idle = key_polls() - k0;
				keys({ VK_CONTROL }); frame(1);
				k0 = key_polls(); frame(1); const long ctrl_held = key_polls() - k0;
				keys({}); frame(1);
				CHECK(idle == 3 && ctrl_held == 12, "NIT-6: default bindings: %ld key poll(s) in a frame with no key held (at most 3; build 6: 12), %ld with Ctrl held (3 + 9 bound)",
					idle, ctrl_held);
			}
		}
		log_mark();
		keys({ VK_CONTROL, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && log_has("Hotkey Ctrl+F2: Invulnerable heroes ON."), "Ctrl+F2: invulnerable ON (logged)");
		frame(3);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1, "key held: fires once (rising edge)");
		keys({}); frame(1); keys({ VK_CONTROL, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "released and pressed again: OFF");
		keys({}); frame(1);
		keys({ VK_CONTROL, VK_SHIFT, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "Ctrl+Shift+F2: no match (modifiers must be exact)");
		keys({}); frame(1);
		keys({ VK_CONTROL, VK_MENU, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "Ctrl+Alt+F2: never fires");
		keys({}); frame(1);
		keys({ VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "F2 without Ctrl: no match");
		keys({}); frame(1);
		open_overlay(nullptr, true, 0);
		keys({ VK_CONTROL, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "overlay open: hotkeys off");
		keys({}); frame(1); // ReShade may blank the keys while the overlay is open
		keys({ VK_CONTROL, VK_F2 });
		open_overlay(nullptr, false, 0); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "overlay closed while Ctrl+F2 is still held: not acted on");
		keys({}); frame(1); keys({ VK_CONTROL, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "pressed again within 300 ms of closing the overlay: still ignored");
		keys({}); frame(1); Sleep(350); frame(1);
		set_fg(0); keys({ VK_CONTROL, VK_F2 }); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "game window not in the foreground: not acted on");
		set_fg(1); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0, "back in the foreground with the key still held: no late fire");
		keys({}); frame(1);
		keys({ VK_CONTROL, VK_F5 }); frame(1); keys({}); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.5f, "Ctrl+F5: game speed on (slider 0.5)");
		keys({ VK_CONTROL, VK_F5 }); frame(1); keys({}); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "Ctrl+F5 again: off");
		keys({ VK_CONTROL, VK_F6 }); frame(1); keys({}); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.0f, "Ctrl+F6: freeze now (overlay closed)");
		keys({ VK_CONTROL, VK_F6 }); frame(1); keys({}); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "Ctrl+F6 again: unfrozen");
		mind(enemies[1]) = 0;
		keys({ VK_CONTROL, VK_F7 }); frame(1); keys({}); frame(1);
		keys({ VK_CONTROL, VK_F7 }); frame(1); keys({}); frame(1);
		CHECK(mind(enemies[1]) == 1, "Ctrl+F7 twice: mood default -> never attack -> aggressive");
		keys({ VK_CONTROL, VK_F7 }); frame(1); keys({}); frame(1);
		mind(enemies[1]) = 0;
		// double press for the restart
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mem(gsc) + 0x24) = 930;
		Sleep(2100);
		log_mark();
		keys({ VK_CONTROL, VK_F11 }); frame(1); keys({}); frame(1);
		CHECK(log_has("Hotkey Ctrl+F11: press again within 3 s to reload at the last checkpoint.") && at<uint32_t>(mscm + 0) == 0, "Ctrl+F11 once: only a hint");
		keys({ VK_CONTROL, VK_F11 }); frame(1); keys({}); frame(1);
		CHECK(at<uint32_t>(mscm + 0) == (uint32_t)sc9 && at<int32_t>(mscm + 4) == 1 && log_has("loading scene 9 (Bordello) at checkpoint 930"),
			"Ctrl+F11 twice within 3 s: restart at the last checkpoint (930)");
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 1; frame(1); at<int32_t>(mscm + 0x40) = 0; frame(1);
		// a cutscene holds the player: the confirmed double press is refused by R8; ONE more press within 3 s loads
		Sleep(2100);
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ e1 });
		log_mark();
		keys({ VK_CONTROL, VK_F11 }); frame(1); keys({}); frame(1);
		keys({ VK_CONTROL, VK_F11 }); frame(1); keys({}); frame(1);
		CHECK(at<uint32_t>(mscm + 0) == 0 && log_has("refused (a cutscene or scripted sequence holds the player") &&
			log_has("press Ctrl+F11 once more within 3 s to load anyway"), "R8 on a hotkey restart: refused, the log says one more press loads");
		keys({ VK_CONTROL, VK_F11 }); frame(1); keys({}); frame(1);
		CHECK(at<uint32_t>(mscm + 0) == (uint32_t)sc9 && log_has("Hotkey Ctrl+F11: Restart at last checkpoint (load anyway)."),
			"one more press within 3 s: loads (3 presses in all, not 4)");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 1; frame(1); at<int32_t>(mscm + 0x40) = 0; frame(1);
		// Ctrl+F8 / Ctrl+F9: slot 1
		at<float>(ror + 0x88) = 7.0f;
		log_mark();
		keys({ VK_CONTROL, VK_F8 }); frame(1); keys({}); frame(1);
		CHECK(log_has("Teleport slot 1 saved: scene 9 pos (7.00, "), "Ctrl+F8: slot 1 saved");
		sbh_calls.clear();
		keys({ VK_CONTROL, VK_F9 }); frame(1); keys({}); update(); frame(1);
		CHECK(sbh_calls.size() >= 2 && sbh_calls[1].a[0] == 7.0f, "Ctrl+F9: teleport to slot 1");
		// rebinding in the overlay
		log_mark();
		draw("Change##hk2", "", true);
		press_imkey(ImGuiKey_W, true, false, false); draw("", "", true);
		CHECK(drew("Refused Ctrl+W: the game uses this key"), "Ctrl+W refused (game key, modifiers do not help)");
		press_imkey(ImGuiKey_F12, true, false, false); draw("", "", true);
		CHECK(drew("Refused Ctrl+F12: F4, F10 and F12 are kept for Windows and Steam"), "Ctrl+F12 refused");
		press_imkey(ImGuiKey_G, false, false, false); draw("", "", true);
		CHECK(drew("Refused G: use Ctrl and / or Shift with the key"), "plain G refused");
		press_imkey(ImGuiKey_G, true, false, true); draw("", "", true);
		CHECK(drew("Refused: Alt combinations are not offered"), "Ctrl+Alt+G refused");
		press_imkey(ImGuiKey_Home, true, false, false); draw("", "", true);
		CHECK(drew("Refused: the game, ReShade or Windows uses this key"), "Ctrl+Home refused (not in the table)");
		press_imkey(ImGuiKey_G, true, false, false); draw("", "", true);
		CHECK(drew("Game speed on/off: Ctrl+G") && log_has("Hotkeys: \"Game speed on/off\" bound to Ctrl+G."), "Ctrl+G bound to 'Game speed on/off'");
		draw("Change##hk3", "", true);
		press_imkey(ImGuiKey_G, true, false, false); draw("", "", true);
		CHECK(drew("modal 'Swap hotkeys?'") && drew("default focus: Cancel"), "Ctrl+G again for 'Freeze': swap modal, Cancel focused");
		draw("Swap", "", true);
		draw("", "", true);
		CHECK(drew("Freeze the game on/off: Ctrl+G") && drew("Game speed on/off: Ctrl+F6"), "swapped: Freeze = Ctrl+G, Game speed = Ctrl+F6");
		draw("Change##hk4", "", true);
		press_imkey(ImGuiKey_Escape, false, false, false); draw("", "", true);
		CHECK(drew("Cancelled.") && drew("Enemy mood: default > never attack > aggressive: Ctrl+F7"), "Esc cancels, binding unchanged");
		keys({ VK_CONTROL, 'G' }); frame(1); keys({}); frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.0f, "the new binding works: Ctrl+G freezes");
		keys({ VK_CONTROL, 'G' }); frame(1); keys({}); frame(1);
		// the overlay closes: the settings file is written with the new bindings
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		{
			const std::vector<uint8_t> f = read_ini();
			const std::string t(f.begin(), f.end());
			CHECK(t.find("speed=Ctrl+F6\r\n") != std::string::npos && t.find("freeze=Ctrl+G\r\n") != std::string::npos,
				"overlay closed: watchmen_menu.ini holds the new bindings");
		}
		// 0.2.0-preview3: the "Send logs" hotkey slot (unbound by default); one report at a time
		{
			auto hold = (void (*)(int))GetProcAddress(addon, "wm_test_report_hold");
			draw("", "", true);
			CHECK(drew("Send logs (make a report folder): (not bound)"), "hotkey slot 'Send logs (make a report folder)', unbound by default");
			draw("Change##hk21", "", true);
			press_imkey(ImGuiKey_R, true, true, false); draw("", "", true);
			CHECK(drew("Send logs (make a report folder): Ctrl+Shift+R"), "bound to Ctrl+Shift+R");
			const int n0 = count_reports();
			hold(1);
			Sleep(350); frame(1); // the overlay closed just above: keys are ignored for 300 ms
			log_mark();
			keys({ VK_CONTROL, VK_SHIFT, 'R' }); frame(1); keys({}); frame(1);
			CHECK(log_has("Hotkey Ctrl+Shift+R: send logs (make a report folder).") && log_has("Report: started (hotkey)"), "Ctrl+Shift+R: report started");
			keys({ VK_CONTROL, VK_SHIFT, 'R' }); frame(1); keys({}); frame(1);
			CHECK(log_has("Report: already running (hotkey ignored); one at a time."), "pressed again while it runs: ignored, one at a time");
			hold(0);
			bool done = false;
			for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); frame(1); done = log_has("Report saved"); }
			const std::string t = report_file(newest_report(), "REPORT.txt");
			CHECK(done && count_reports() == n0 + 1 && t.find("Send logs (make a report folder): Ctrl+Shift+R (default unbound)") != std::string::npos,
				"one report made; REPORT.txt lists the changed hotkey");
		}
		draw("Reset hotkeys to defaults", "", true);
		draw("", "", true);
		CHECK(drew("Game speed on/off: Ctrl+F5") && drew("Freeze the game on/off: Ctrl+F6") && drew("Send logs (make a report folder): (not bound)"),
			"Reset hotkeys to defaults");
	}

	// =====================================================================================================
	// preview5 (s19/spec_never_attack.md, s19/spec_physics.md)
	// =====================================================================================================
	{
		// heroes get member blocks large enough for the delayed-counter body (+0x254 / +0x258)
		for (uintptr_t hero : { ror, nite })
		{
			uintptr_t nm = heap(0x400);
			memcpy(reinterpret_cast<void *>(nm), reinterpret_cast<void *>(mem(hero)), 0x200);
			at<uint32_t>(hero + 0x10) = (uint32_t)nm;
		}
		// build 5 review: the heroes' CharacterPhysics member blocks were 0x40 bytes, but the physics code reads +0x174
		// (grappling hook), +0x178 (charge) and +0x198 (DCC partner): give them full-size, zeroed blocks
		for (uintptr_t ph : { phys_r, phys_n })
		{
			uintptr_t nm = heap(0x200);
			memcpy(reinterpret_cast<void *>(nm), reinterpret_cast<void *>(mem(ph)), 0x40);
			at<uint32_t>(ph + 0x10) = (uint32_t)nm;
		}
	}
	auto mk_char = [&](int32_t type, float health) {
		uintptr_t e = make_entity(cls_enemy, 0x10);
		at<uint32_t>(e + 0x10) = (uint32_t)heap(0x400);
		at<uint32_t>(mem(e) + 0x14) = (uint32_t)def_e; at<int32_t>(mem(e) + 0) = type; at<float>(mem(e) + 0x64) = health;
		at<float>(mem(e) + 0x1C8) = 1.0f; at<int32_t>(mem(e) + 0x114) = -1; mind(e) = 1;
		return e;
	};
	uintptr_t task5 = heap(0x50);
	// calls a hooked handler the way InvokeHandler does: g_self, then handler(ctx, args); *bal = stack balanced
	auto call_h = [&](uintptr_t fn, uintptr_t self, void *args, bool *bal) -> uint32_t {
		at<uint32_t>(game::kGSelf) = (uint32_t)self;
		volatile uint32_t e0, e1;
		asm volatile("mov %%esp, %0" : "=r"(e0));
		const uint32_t r = ((Handler_t)fn)((void *)task5, args);
		asm volatile("mov %%esp, %0" : "=r"(e1));
		if (bal) *bal = e0 == e1;
		return r;
	};
	const char *kNever = "Enemies never attack (they still approach)";
	const char *kIdle = "Enemies ignore you (idle)";

	printf("== preview5: enemies never attack - four attack gates (D request, A grant, B counter, C ExecuteAttack)\n");
	{
		uintptr_t na_e = mk_char(33, 100.0f), tl5 = mk_char(35, 500.0f), ub5 = mk_char(25, 500.0f);
		uintptr_t orch = make_entity(cls_other, 0x40);
		auto beh = [&](uintptr_t root) { uintptr_t b = make_entity(cls_other, 0x40); at<uint32_t>(mem(b) + 0x00) = (uint32_t)root; return b; };
		auto logic = [&](uintptr_t root) { uintptr_t l = make_entity(cls_other, 0x80); at<uint32_t>(mem(l) + 0x3C) = (uint32_t)root; return l; };
		struct Who { const char *name; uintptr_t root, b, l; };
		std::vector<Who> who = { { "eligible enemy (type 33)", na_e, beh(na_e), logic(na_e) }, { "Rorschach (human hero)", ror, beh(ror), logic(ror) },
			{ "Nite Owl (AI partner, playable list)", nite, beh(nite), logic(nite) }, { "Twilight Lady (35)", tl5, beh(tl5), logic(tl5) },
			{ "Underboss (25)", ub5, beh(ub5), logic(ub5) } };
		static const uint8_t kD[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24 }, kB[5] = { 0xA1, 0x9C, 0x2D, 0xE1, 0x00 }, kC[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x30 };
		// the Ctrl+F7 hotkey test above already went through 'never attack' once: the four gates were installed then
		auto count_all = [&](const char *n) { const size_t m = g_log_mark; g_log_mark = 0; const int c = count_in_log(n); g_log_mark = m; return c; };
		CHECK(count_all("Never attack: hooks installed: request_attack 0x6E5CA7, may_attack 0x600246, delayed_counter 0x68FE34, ExecuteAttack 0x68B351") == 1 &&
			at<uint8_t>(game::kReqAttack) == 0xE9 && code_is(game::kGiveDamage, game::kSigGiveDamage.bytes, 16),
			"the hotkey cycle (default > never attack > aggressive) installed the four gates once; give_damage still unpatched");
		// runs all four gates for one character; counts how many fake bodies ran; B stores into +0x254 / +0x258 when it runs
		auto run4 = [&](const Who &w, int &ran, bool &bal) {
			const int d0 = fk_na_d, a0 = fk_na_a, c0 = fk_na_c;
			bool b1 = false, b2 = false, b3 = false, b4 = false;
			uint32_t dargs[2] = { (uint32_t)w.root, (uint32_t)w.b };
			call_h(game::kReqAttack, orch, dargs, &b1);
			call_h(game::kMayAttack, w.b, nullptr, &b2);
			at<float>(mem(w.root) + 0x254) = -1.0f; at<uint32_t>(mem(w.root) + 0x258) = 0;
			float cargs[2]; cargs[0] = 0.4f; memcpy(&cargs[1], &ror, 4);
			call_h(game::kDelayedCounter, w.root, cargs, &b3);
			const bool b_ran = at<float>(mem(w.root) + 0x254) == 0.4f && at<uint32_t>(mem(w.root) + 0x258) == (uint32_t)ror;
			uint32_t xargs[2] = { 1, 0 };
			call_h(game::kExecuteAttack, w.l, xargs, &b4);
			ran = (fk_na_d - d0) + (fk_na_a - a0) + (b_ran ? 1 : 0) + (fk_na_c - c0);
			bal = b1 && b2 && b3 && b4;
		};
		int ran = 0;
		bool bal = false;
		run4(who[0], ran, bal);
		CHECK(ran == 4 && bal, "mode 'game default', unhooked: all four fake bodies run for the eligible enemy (B stores +0x254 / +0x258); stack balanced");
		log_mark();
		tick(kNever);
		CHECK(log_has("Enemies never attack ON") && count_all("Never attack: hooks installed:") == 1, "'Never attack' chosen again: ON (logged), hooks not installed twice");
		CHECK(at<uint8_t>(game::kReqAttack) == 0xE9 && at<uint8_t>(game::kReqAttack + 5) == 0x90 && rel_target(game::kReqAttack) >= addon_lo &&
			rel_target(game::kReqAttack) < addon_hi && code_is(game::kReqAttack + 6, game::kSigReqAttack.bytes + 6, 10),
			"D 0x6E5CA7: E9 -> add-on + 90, bytes 6..15 untouched");
		CHECK(at<uint8_t>(game::kMayAttack) == 0xE9 && at<uint8_t>(game::kMayAttack + 5) == 0x90 && rel_target(game::kMayAttack) >= addon_lo &&
			rel_target(game::kMayAttack) < addon_hi && code_is(game::kMayAttack + 6, game::kSigMayAttack.bytes + 6, 10),
			"A 0x600246: E9 -> add-on + 90, bytes 6..15 untouched");
		CHECK(at<uint8_t>(game::kDelayedCounter) == 0xE9 && rel_target(game::kDelayedCounter) >= addon_lo && rel_target(game::kDelayedCounter) < addon_hi &&
			code_is(game::kDelayedCounter + 5, game::kSigDelayedCounter.bytes + 5, 11), "B 0x68FE34: E9 -> add-on (5 bytes), bytes 5..15 untouched");
		CHECK(at<uint8_t>(game::kExecuteAttack) == 0xE9 && at<uint8_t>(game::kExecuteAttack + 5) == 0x90 && rel_target(game::kExecuteAttack) >= addon_lo &&
			rel_target(game::kExecuteAttack) < addon_hi && code_is(game::kExecuteAttack + 6, game::kSigExecuteAttack.bytes + 6, 10),
			"C 0x68B351: E9 -> add-on + 90, bytes 6..15 untouched");
		CHECK(prot_of(game::kReqAttack) == PAGE_EXECUTE_READ && prot_of(game::kMayAttack) == PAGE_EXECUTE_READ &&
			prot_of(game::kDelayedCounter) == PAGE_EXECUTE_READ && prot_of(game::kExecuteAttack) == PAGE_EXECUTE_READ, "page protections restored");
		{
			const std::string t = log_text();
			unsigned td = 0, tend = 0;
			const size_t a = t.find("ExecuteAttack 0x68B351 (trampolines 0x");
			const bool parsed = a != std::string::npos && sscanf(t.c_str() + a, "ExecuteAttack 0x68B351 (trampolines 0x%x..0x%x)", &td, &tend) == 2;
			CHECK(parsed && code_is(td, kD, 6) && at<uint8_t>(td + 6) == 0xE9 && rel_target(td + 6) == 0x006E5CAD &&
				code_is(td + 16, kD, 6) && rel_target(td + 22) == 0x0060024C && code_is(td + 32, kB, 5) && at<uint8_t>(td + 37) == 0xE9 &&
				rel_target(td + 37) == 0x0068FE39 && code_is(td + 48, kC, 6) && rel_target(td + 54) == 0x0068B357 && tend == td + 63,
				"trampolines at page +96 .. +159: the stolen bytes, then jumps back to 0x6E5CAD, 0x60024C, 0x68FE39, 0x68B357");
		}
		run4(who[0], ran, bal);
		CHECK(ran == 0 && bal, "eligible enemy: request, grant, counter and attack start all refused (0 bodies ran, +0x254 / +0x258 unchanged); stack balanced");
		for (size_t i = 1; i < who.size(); ++i)
		{
			run4(who[i], ran, bal);
			CHECK(ran == 4 && bal, "%s: all four bodies ran through the trampolines (B stored its counter); stack balanced", who[i].name);
		}
		frame(1);
		draw("", "", true);
		CHECK(drew("Refused so far: queue 1, attacks 1, counters 1, other attack starts 1."), "overlay: the four refusal counters");
		CHECK(mind(na_e) == 1, "'never attack' leaves m_iStateOfMind alone (1 = aggressive stays 1)");
		// fail open: a CharacterRootLogic whose root cannot be read
		{
			uintptr_t badl = make_entity(cls_other, 0x80); at<uint32_t>(mem(badl) + 0x3C) = 0x7FFE0123;
			const int c0 = fk_na_c;
			uint32_t xargs[2] = { 1, 0 };
			call_h(game::kExecuteAttack, badl, xargs, &bal);
			CHECK(fk_na_c == c0 + 1 && bal, "unreadable attacker: the gate lets the attack through (fails open)");
		}
		// Tutorial level: the mode is inactive there
		log_mark();
		at<int32_t>(mem(gsc) + 0x24) = 3001; frame(1);
		run4(who[0], ran, bal);
		CHECK(ran == 4 && log_has("Enemies never attack: inactive in the Tutorial level"), "Tutorial level (scene 30): the gates let the eligible enemy attack (logged once)");
		at<int32_t>(mem(gsc) + 0x24) = 930; frame(1);
		run4(who[0], ran, bal);
		CHECK(ran == 0, "back in the Bordello: refused again");
		// the other moods: the gates stay installed but let everything through; the old passive machinery runs for idle only
		log_mark();
		tick(kIdle);
		run4(who[0], ran, bal);
		CHECK(ran == 4 && log_has("Enemies never attack OFF") && log_has("Passive enemies ON (ignore you, idle)"),
			"mood 'ignore you (idle)': gates open (4 bodies ran); the old passive mode is on (logged)");
		frame(1);
		CHECK(mind(enemies[0]) == 0, "idle = the 0.1.x passive: m_iStateOfMind held at 0");
		draw("", "", true);
		CHECK(drew("can stall scripted fights (e.g. the Bordello library) - switch to Never attack or Game default if a fight does not continue"),
			"overlay: the yellow note under 'ignore you (idle)'");
		tick("Enemies aggressive (experimental)");
		run4(who[0], ran, bal);
		CHECK(ran == 4, "mood aggressive: gates open");
		tick("Enemies: game default");
		run4(who[0], ran, bal);
		CHECK(ran == 4, "mood game default: gates open");
		tick(kNever);
		run4(who[0], ran, bal);
		CHECK(ran == 0 && at<uint8_t>(game::kReqAttack) == 0xE9, "never attack again: refused (the hooks were not installed twice)");
		// settings: mood 1 is written as mood=1; the hotkey slot is unbound by default
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_file_has("mood=1\r\n"), "settings file: [combat] mood=1 (never attack)");
		tick(kIdle);
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_file_has("mood=3\r\n"), "settings file: mood=3 for 'ignore you (idle)'");
		tick(kNever);
		draw("", "", true);
		CHECK(drew("Enemies never attack on/off: (not bound)") && drew("Enemy knockback on/off (x1 <-> last value): (not bound)") &&
			drew("Ragdoll on every hit on/off: (not bound)") && drew("Void rescue: automatic / off: (not bound)"), "the four new hotkey slots are unbound by default");
		// switch everything off
		log_mark();
		draw("Switch everything off", "", true); frame(1);
		run4(who[0], ran, bal);
		CHECK(ran == 4 && log_has("Enemies never attack OFF") && at<uint8_t>(game::kReqAttack) == 0xE9,
			"'Switch everything off': mood back to default, gates open (the hooks stay until unload)");
	}

	printf("== 0.2.0-preview18: variant shuffle - command_get_model 0x66CA15 (random pick among the least-used outfit members)\n");
	{
		const char *kShuffle = "Shuffle enemy outfits (random pick among the least-used variants)";
		uintptr_t cls_hm = at<uint32_t>(game::kClassCharacterHeadModel);
		if (!cls_hm)
			cls_hm = make_class(0), at<uint32_t>(game::kClassCharacterHeadModel) = (uint32_t)cls_hm;
		uintptr_t cls_hm_sub = make_class(cls_hm); // a script class deriving CharacterHeadModel (as Dominatrix_N do)
		std::vector<uintptr_t> heads, guns;
		for (int i = 0; i < 4; ++i)
			heads.push_back(make_entity(i == 2 ? cls_hm_sub : cls_hm, 0x40)), guns.push_back(make_entity(cls_other, 0x40));
		auto make_coll = [&](const std::vector<uintptr_t> &v) {
			uintptr_t c = make_entity(cls_other, 0x40);
			at<uint32_t>(mem(c) + game::kCMC_Members) = (uint32_t)make_list(v);
			at<uint32_t>(mem(c) + game::kCMC_UseCounts) = (uint32_t)make_list(std::vector<uintptr_t>(v.size(), 0));
			return c;
		};
		auto cnt = [&](uintptr_t c, int i) -> int32_t & {
			const uintptr_t arr = at<uint32_t>(at<uint32_t>(at<uint32_t>(mem(c) + game::kCMC_UseCounts)) + 4);
			return at<int32_t>(arr + 4 * i);
		};
		bool all_bal = true;
		auto pick = [&](uintptr_t c, uint32_t req, const std::vector<uintptr_t> &v) {
			uint32_t args[2] = { 0, req };
			bool b = false;
			call_h(game::kGetModel, c, args, &b);
			all_bal &= b;
			for (size_t i = 0; i < v.size(); ++i)
				if (v[i] == args[0]) return (int)i;
			return -1;
		};
		auto in_order = [&](uintptr_t c, const std::vector<uintptr_t> &v, int rounds) {
			for (int r = 0; r < rounds; ++r)
				for (int i = 0; i < (int)v.size(); ++i)
					if (pick(c, 0, v) != i) return false;
			return true;
		};
		uintptr_t ch = make_coll(heads), cg = make_coll(guns);
		const int body0 = fk_gm_body;
		CHECK(code_is(game::kGetModel, game::kSigGetModel.bytes, 16) && in_order(ch, heads, 2) && fk_gm_body - body0 == 8 && all_bal &&
			!log_has("Variant shuffle: hook installed"),
			"box off: 0x66CA15 untouched, the game hands out the outfits in list order (1, 2, 3, 4, 1, 2, 3, 4)");
		auto seed = (void (*)(uint32_t))GetProcAddress(addon, "wm_test_gm_seed");
		CHECK(seed != nullptr, "wm_test_gm_seed exported");
		if (seed) seed(12345);
		tick(kShuffle);
		CHECK(at<uint8_t>(game::kGetModel) == 0xE9 && code_is(game::kGetModel + 5, (const uint8_t *)"\x90\x90\x90", 3) &&
			code_is(game::kGetModel + 8, game::kSigGetModel.bytes + 8, 8) && prot_of(game::kGetModel) == PAGE_EXECUTE_READ &&
			log_has("Variant shuffle: hook installed: CharacterModelCollection.command_get_model 0x66CA15 -> 0x") && log_has("Variant shuffle ON"),
			"box on: hook installed at 0x66CA15 (E9 + 3 x 90, the other 8 signature bytes untouched; logged)");
		for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
		const long sh0 = counter("gm_shuffled"), calls0 = counter("gm_calls");
		int firsts[4] = {}, not_in_order = 0;
		bool balanced = true;
		for (int r = 0; r < 200; ++r)
		{
			bool seen[4] = {};
			int order[4];
			for (int k = 0; k < 4; ++k)
			{
				const int i = pick(ch, 0, heads);
				order[k] = i;
				if (i < 0 || seen[i]) balanced = false;
				else seen[i] = true;
			}
			if (order[0] >= 0) ++firsts[order[0]];
			not_in_order += !(order[0] == 0 && order[1] == 1 && order[2] == 2 && order[3] == 3);
			for (int i = 0; i < 4; ++i)
				if (cnt(ch, i) != r + 1) balanced = false; // every raised count went back
		}
		CHECK(balanced && all_bal, "box on: 200 rounds of 4 spawns: each round hands out every outfit exactly once (counts 1, 2, ... in step; no raise left)");
		CHECK(firsts[0] > 20 && firsts[1] > 20 && firsts[2] > 20 && firsts[3] > 20 && not_in_order > 150,
			"box on: the first pick of a round is spread over all four outfits and most rounds are not in list order");
		CHECK(counter("gm_calls") - calls0 == 800 && counter("gm_shuffled") - sh0 > 300, "box on: 800 picks counted, most drawn away from the first tie");
		CHECK(counter("gm_max_n") == 4 && counter("gm_at0") == 200,
			"box on: largest outfit list seen = 4 members; position 1 handed out 200 times (once per round)");
		// a request for a specific member goes to the game's code untouched
		const long rq0 = counter("gm_requested");
		CHECK(pick(ch, 1, heads) == 0 && cnt(ch, 0) == 200 && counter("gm_requested") - rq0 == 1, "box on: a request (iprioritymodel 1) is the game's own pick; counted");
		// one least-used member: the game's pick
		cnt(ch, 0) = 5, cnt(ch, 1) = 3, cnt(ch, 2) = 9, cnt(ch, 3) = 4;
		CHECK(pick(ch, 0, heads) == 1 && cnt(ch, 1) == 4 && cnt(ch, 0) == 5 && cnt(ch, 3) == 4, "box on: a single least-used outfit is the game's pick");
		// ties among some: only the tied ones are drawn
		bool only_ties = true;
		for (int r = 0; r < 40; ++r)
		{
			cnt(ch, 0) = 7, cnt(ch, 1) = 2, cnt(ch, 2) = 9, cnt(ch, 3) = 2;
			const int i = pick(ch, 0, heads);
			only_ties &= (i == 1 || i == 3) && cnt(ch, i) == 3 && cnt(ch, 0) == 7 && cnt(ch, 2) == 9 && cnt(ch, i == 1 ? 3 : 1) == 2;
		}
		CHECK(only_ties, "box on: with counts 7 2 9 2 only outfits 2 and 4 are drawn; the others keep their counts");
		// a collection whose members are not CharacterHeadModels (weapons): the game's order
		CHECK(in_order(cg, guns, 2) && all_bal, "box on: a weapon collection (members not CharacterHeadModel) keeps the game's list order");
		untick(kShuffle);
		for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
		CHECK(in_order(ch, heads, 2) && at<uint8_t>(game::kGetModel) == 0xE9 && log_has("Variant shuffle OFF"),
			"box off again: list order again; the hook stays installed until unload (gate closed)");
		// 0.2.0-preview24: dancer outfits. Member 4 is named Dancer_1 and the data's manifest lists dancer members
		{
			const char *kDancers = "Allow enemies to wear dancer outfits";
			char *dn = reinterpret_cast<char *>(heap(16));
			strcpy(dn, "Dancer_1");
			at<uint32_t>(heads[3] + game::kEntName) = (uint32_t)(uintptr_t)dn;
			auto set_mf = (int (*)(const char *))GetProcAddress(addon, "wm_test_d3_manifest");
			CHECK(set_mf && set_mf("format=wm-d3-manifest-1\nh.size=1\ns.size=1\ndancer_members=21,22,23\n") == 1, "preview24: a manifest with dancer_members");
			log_mark();
			frame(1);
			draw("", "", true);
			for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
			bool never = true;
			for (int r = 0; r < 3; ++r)
				for (int i = 0; i < 3; ++i)
					never &= pick(ch, 0, heads) == i;
			CHECK(never && cnt(ch, 3) == 0 && cnt(ch, 0) == 3 && counter("gm_hidden") >= 9 && all_bal && drew("Held back: no enemy gets one."),
				"preview24: box off, dancers in the data: the game hands out outfits 1, 2, 3 only; Dancer_1's count stays 0 (raised and put back)");
			tick(kDancers);
			for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
			CHECK(in_order(ch, heads, 1) && log_has("Dancer outfits allowed (the Bordello data in use has them)."),
				"preview24: 'Allow enemies to wear dancer outfits': the dancer is handed out in its turn again (logged)");
			untick(kDancers);
			tick(kShuffle);
			bool no_dancer = true, spread = false;
			for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
			int first_seen[3] = {};
			for (int r = 0; r < 60; ++r)
			{
				bool seen[4] = {};
				for (int k = 0; k < 3; ++k)
				{
					const int i = pick(ch, 0, heads);
					no_dancer &= i >= 0 && i < 3 && !seen[i];
					if (i >= 0) seen[i] = true;
					if (k == 0 && i >= 0 && i < 3) ++first_seen[i];
				}
			}
			spread = first_seen[0] > 5 && first_seen[1] > 5 && first_seen[2] > 5;
			CHECK(no_dancer && spread && cnt(ch, 3) == 0 && all_bal, "preview24: shuffle on, dancers held back: only outfits 1 .. 3 are drawn, each round once");
			untick(kShuffle);
			set_mf("format=wm-d3-manifest-1\nh.size=1\ns.size=1\n");
			frame(1);
			at<uint32_t>(heads[3] + game::kEntName) = 0;
			// the outfit variants Dominatrix_11 .. _20: member 3 named Dominatrix_11, validated data in use, "Allow variants" off (default)
			{
				const char *kVariants = "Allow variants Dominatrix_11 .. _20";
				char *vn = reinterpret_cast<char *>(heap(16));
				strcpy(vn, "Dominatrix_11");
				char *v3 = reinterpret_cast<char *>(heap(16));
				strcpy(v3, "Dominatrix_3");
				at<uint32_t>(heads[2] + game::kEntName) = (uint32_t)(uintptr_t)vn;
				at<uint32_t>(heads[1] + game::kEntName) = (uint32_t)(uintptr_t)v3;
				frame(1);
				draw("", "", true);
				for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
				CHECK(in_order(ch, heads, 1) && drew("They are handed out like the other outfits."),
					"variants allowed (the default): Dominatrix_11 is handed out in its turn");
				const long vh0 = counter("gm_var_hidden");
				log_mark();
				untick(kVariants);
				draw("", "", true);
				for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
				bool held = true;
				for (int r = 0; r < 3; ++r)
				{
					held &= pick(ch, 0, heads) == 0;
					held &= pick(ch, 0, heads) == 1;
					held &= pick(ch, 0, heads) == 3;
				}
				CHECK(held && cnt(ch, 2) == 0 && cnt(ch, 1) == 3 && counter("gm_var_hidden") - vh0 >= 9 && counter("gm_var_seen") == 1 && all_bal &&
					log_has("Variants Dominatrix_11 .. _20 held back.") && drew("Held back: enemies get Dominatrix_1 .. _10 only."),
					"variants box unticked: Dominatrix_11 is never handed out (count stays 0), Dominatrix_3 is; 1 variant seen in the list (logged)");
				log_mark();
				tick(kVariants);
				for (int i = 0; i < 4; ++i) cnt(ch, i) = 0;
				CHECK(in_order(ch, heads, 1) && log_has("Variants Dominatrix_11 .. _20 allowed."), "ticked again: the variant is handed out in its turn (logged)");
				at<uint32_t>(heads[2] + game::kEntName) = 0;
				at<uint32_t>(heads[1] + game::kEntName) = 0;
			}
		}
	}

	printf("== 0.2.0-preview19: outfit log - the outfit-copy call at 0x69CF11 (read only)\n");
	{
		const char *kOf = "Log each character's outfit at spawn (read only, this session)";
		CHECK(code_is(game::kOutfitCall, game::kOrigOutfitCall, 5), "box off: the call at 0x69CF11 still goes to 0x4B5FF7");
		log_mark();
		tick(kOf);
		const int32_t rel = at<int32_t>(game::kOutfitCall + 1);
		const uintptr_t tgt = game::kOutfitCall + 5 + (uintptr_t)rel;
		CHECK(at<uint8_t>(game::kOutfitCall) == 0xE8 && tgt != game::kOutfitCopy && prot_of(game::kOutfitCall) == PAGE_EXECUTE_READ &&
			log_has("Outfit log: call at 0x69CF11 (command_set_override_model -> 0x4B5FF7) now goes through 0x") && log_has("Outfit log ON"),
			"box on: the call's target moved to the add-on (still a call, nothing else changed; logged)");
		// a spawn: the visual (a Character native: modelNames list at +0x19C, description at +0x1DC / +0x1E0) and the member entity
		const uintptr_t vis = heap(0x400), vmem = heap(0x40), hc = heap(0x40), hcm = heap(0x100), mbr = heap(0x40);
		at<uint32_t>(vis + 0x10) = (uint32_t)vmem; at<uint32_t>(vmem + game::kCV_HeadCtrlMember) = (uint32_t)hc;
		at<uint32_t>(hc + 0x10) = (uint32_t)hcm; at<int32_t>(hcm + game::kHC_HeadIndex) = 18;
		at<uint32_t>(mbr + game::kEntName) = (uint32_t)cstr_dup("Dominatrix_4");
		static const char *const kN[7] = { "/art/characters/common/skeletons/Female_Skeleton.model", "", "",
			"/art/characters/gogodancers/model/GoGoWhite_HairLayered2.model", "/art/characters/dominatrix/model/Dominatrix_Boots2.model",
			"/art/characters/dominatrix/model/Dominatrix_Glove1.model", "/art/characters/dominatrix/model/Dominatrix_Suits2.model" };
		const uintptr_t arr = heap(4 * 7), sto = heap(16);
		for (int i = 0; i < 7; ++i) at<uint32_t>(arr + 4 * i) = (uint32_t)cstr_dup(kN[i]);
		at<uint32_t>(sto + 4) = (uint32_t)arr;
		at<uint32_t>(vis + game::kBM_ModelNames) = (uint32_t)sto; at<uint32_t>(vis + game::kBM_ModelNames + 4) = 7;
		const char *kDesc = "2,3,0,0,/art/characters/dominatrix/textures/DominatrixSuits1.bmp,5281486230303881010,";
		at<uint32_t>(vis + game::kBM_DescLen) = (uint32_t)strlen(kDesc); at<uint32_t>(vis + game::kBM_DescPtr) = (uint32_t)cstr_dup(kDesc);
		uint32_t pm = (uint32_t)mbr;
		const int c0 = fk_of_copy;
		volatile uint32_t e0, e1;
		asm volatile("mov %%esp, %0" : "=r"(e0));
		reinterpret_cast<void(__fastcall *)(void *, void *, void *)>(tgt)(reinterpret_cast<void *>(vis), nullptr, &pm);
		asm volatile("mov %%esp, %0" : "=r"(e1));
		frame(1);
		CHECK(fk_of_copy == c0 + 1 && e0 == e1, "the game's copy ran once, the stack is balanced (ret 4 kept)");
		CHECK(log_has("Outfit at spawn: Dominatrix_4 (member 0x") && log_has("head index 18; 7 slots: [0] Female_Skeleton.model, [3] GoGoWhite_HairLayered2.model, "
			"[4] Dominatrix_Boots2.model, [5] Dominatrix_Glove1.model, [6] Dominatrix_Suits2.model; sheets: 2,3,0,0,/art/characters/dominatrix/textures/DominatrixSuits1.bmp,"),
			"one line per spawn: the member's name, head index, the names the visual took, its sheet description");
		log_mark();
		untick(kOf);
		reinterpret_cast<void(__fastcall *)(void *, void *, void *)>(tgt)(reinterpret_cast<void *>(vis), nullptr, &pm);
		frame(1);
		CHECK(fk_of_copy == c0 + 2 && !log_has("Outfit at spawn:") && log_has("Outfit log OFF") && at<uint8_t>(game::kOutfitCall) == 0xE8,
			"box off: the copy still runs, no line; the call stays retargeted until unload");
	}

	printf("== preview5: one-hit kills deal exactly the remaining health; the game's own kills pass unscaled; pair guard\n");
	{
		const char *kOne = "One-hit kills (enemies die from the first hit by Rorschach or Nite Owl)";
		tick(kOne);
		uintptr_t ok1 = mk_enemy(33, 37.0f);
		uint32_t r = dh(ok1, 1.0f, ror, 60);
		CHECK(r == 1 && hp(ok1) == 0.0f && fk_dh_seen == 38.0f, "health 37, factor 1: 1 damage -> 38 (health + 1); dead, ret 1 (seen %.2f)", (float)fk_dh_seen);
		hp(ok1) = 37.0f; at<float>(mem(ok1) + 0x1C8) = 0.5f;
		r = dh(ok1, 1.0f, ror, 61);
		CHECK(r == 1 && hp(ok1) == 0.0f && fk_dh_seen == 37.5f, "factor 0.5: 37 / 0.5 + 1 = 75 sent (x0.5 inside = 37.5); dead");
		hp(ok1) = 37.0f; at<float>(mem(ok1) + 0x1C8) = 0.0f;
		dh(ok1, 1.0f, ror, 62);
		CHECK(hp(ok1) == 37.0f && fk_dh_seen == 0.0f && last_args_dmg == 1.0f, "factor 0 (scripted no-damage): the hit unchanged, nothing can kill");
		at<float>(mem(ok1) + 0x1C8) = 1.0f; hp(ok1) = 5.0f;
		dh(ok1, 50.0f, ror, 63);
		CHECK(fk_dh_seen == 50.0f && hp(ok1) == 0.0f, "a real hit larger than the exact amount (50 > 6): the real hit");
		hp(ok1) = 37.0f; at<float>(mem(ok1) + 0x68) = 10.0f;
		dh(ok1, 1.0f, ror, 64);
		CHECK(hp(ok1) == 10.0f, "min health 10: the victim stays at 10 (the game's clamp still holds)");
		at<float>(mem(ok1) + 0x68) = 0.0f; hp(ok1) = 0.0f;
		dh(ok1, 1.0f, ror, 65);
		CHECK(fk_dh_seen == 1.0f, "victim already at 0: the hit unchanged");
		// pass-through: the game's own kill damage is never scaled (hero x0, enemy health x8, partner x0)
		log_mark();
		set_slider("Damage taken by you (heroes)", 0.0f); set_slider("Enemy health", 8.0f); set_slider("Damage taken (AI partner)", 0.0f);
		draw("", "", true); frame(1);
		hp(ror) = 60.0f;
		dh(ror, 100000.0f, 0, -1);
		const float s1 = fk_dh_seen;
		hp(ok1) = 200.0f;
		dh(ok1, 100000.0f, 0, -1);
		const float s2 = fk_dh_seen;
		hp(nite) = 50.0f;
		dh(nite, 100000.0f, 0, -1);
		const float s3 = fk_dh_seen;
		CHECK(s1 == 100000.0f && s2 == 100000.0f && s3 == 100000.0f && hp(ok1) == 0.0f,
			"100000 (KillNode / kill volume / finisher) reaches the original unscaled: hero x0 (%.0f), enemy health x8 (%.0f), partner x0 (%.0f)", s1, s2, s3);
		hp(ror) = 60.0f; hp(nite) = 50.0f;
		draw("x1##hero2|x1##ehealth1|x1##partner2", "", true); frame(1);
		// pair guard: physics state 3 (absolute animation) or a DCC joint partner on the inflictor or the victim
		hp(ok1) = 50.0f;
		at<int32_t>(mem(phys_r) + 4) = 3;
		dh(ok1, 4.0f, ror, 66);
		CHECK(approx(hp(ok1), 46.0f), "Rorschach in a paired move (physics state 3): normal damage 4, no one-hit kill");
		at<int32_t>(mem(phys_r) + 4) = 0; at<uint32_t>(mem(phys_r) + 0x198) = (uint32_t)ok1;
		dh(ok1, 4.0f, ror, 67);
		CHECK(approx(hp(ok1), 42.0f), "a DCC joint partner (_edccother +0x198): normal damage too");
		uintptr_t phys_e = make_entity(cls_other, 0x200); at<uint32_t>(mem(ok1) + 0x28) = (uint32_t)phys_e; at<int32_t>(mem(phys_e) + 4) = 3;
		at<uint32_t>(mem(phys_r) + 0x198) = 0;
		dh(ok1, 4.0f, ror, 68);
		CHECK(approx(hp(ok1), 38.0f), "the victim in a paired move: normal damage");
		tick("Also during counters, throws and grabs");
		dh(ok1, 4.0f, ror, 69);
		CHECK(hp(ok1) == 0.0f && fk_dh_seen == 39.0f, "'Also during counters, throws and grabs': the paired hit kills (38 + 1)");
		at<int32_t>(mem(phys_e) + 4) = 0;
		// build 5 review: the versus opponent (playable list) takes damage x max(1 / uber, 0.7) inside DecreaseHealth when the
		// hero's m_nInRageUberDamageFactor (+0x13C) is above 1; the exact amount takes that into account
		{
			const char *kBoss = "Also bosses (Underboss, Twilight Lady, versus opponent)";
			tick(kBoss);
			at<int32_t>(brain_n + 0x8C) = 1; // Nite Owl as the versus opponent
			hp(nite) = 50.0f; at<float>(mem(nite) + 0x1C8) = 1.0f;
			at<float>(mem(ror) + 0x13C) = 1.0f;
			dh(nite, 1.0f, ror, 70);
			const float s1 = fk_dh_seen;
			hp(nite) = 50.0f; at<float>(mem(ror) + 0x13C) = 1.25f;
			dh(nite, 1.0f, ror, 71);
			const float s2 = fk_dh_seen;
			hp(nite) = 50.0f; at<float>(mem(ror) + 0x13C) = 4.0f;
			dh(nite, 1.0f, ror, 72);
			const float s3 = fk_dh_seen;
			hp(ok1) = 50.0f; at<float>(mem(ror) + 0x13C) = 2.0f;
			dh(ok1, 1.0f, ror, 73);
			const float s4 = fk_dh_seen;
			CHECK(s1 == 51.0f && approx(s2, 63.5f) && approx(s3, 50.0f / 0.7f + 1.0f) && s4 == 51.0f,
				"one-hit on the versus opponent: uber 1 -> 51; uber 1.25 (x0.8 inside) -> 63.5; uber 4 (x0.7 floor) -> %.2f; an enemy (not playable) "
				"with uber 2 -> 51 (%.1f / %.2f / %.2f / %.1f)", 50.0f / 0.7f + 1.0f, s1, s2, s3, s4);
			at<float>(mem(ror) + 0x13C) = 0.0f; at<int32_t>(brain_n + 0x8C) = 0; hp(nite) = 50.0f;
			untick(kBoss);
		}
		frame(1);
		draw("", "", true);
		CHECK(drew("game kills passed 3, paired hits left normal 3"), "overlay: game kills passed 3, paired hits left normal 3");
		untick("Also during counters, throws and grabs");
		untick(kOne);
	}

	// fake WorldLib for the physics tests: +0x00 physics world, +0x1C KillNode (world y at +0x8C), +0x20 game time
	uintptr_t physworld = make_entity(cls_other, 0x40);
	uintptr_t killnode = heap(0x100); at<float>(killnode + 0x8C) = -5.0f;
	uintptr_t worldlib = make_entity(cls_other, 0x40);
	at<uint32_t>(mem(worldlib) + 0x00) = (uint32_t)physworld; at<uint32_t>(mem(worldlib) + 0x1C) = (uint32_t)killnode;
	float &gtime = at<float>(mem(worldlib) + 0x20);
	gtime = 100.0f;
	at<uint32_t>(game::kWorldLib) = (uint32_t)worldlib;
	auto gframe = [&](int n, float dt) { for (int i = 0; i < n; ++i) { gtime += dt; frame(1); } };
	auto set_pos = [&](uintptr_t e, float x, float y, float z) { at<float>(e + 0x88) = x; at<float>(e + 0x8C) = y; at<float>(e + 0x90) = z; };
	auto tp_to = [&](uintptr_t e) -> const SbhCall * {
		for (const SbhCall &c : sbh_calls) if (c.self == (uint32_t)e && c.hash == game::kHashTeleport) return &c;
		return nullptr;
	};
	std::vector<uintptr_t> active5 = active;

	printf("== preview5: enemy knockback - give_damage hook 0x691B10\n");
	{
		uintptr_t rvis = make_entity(cls_other, 0x100), nvis = make_entity(cls_other, 0x100);
		at<uint32_t>(mem(ror) + 0x24) = (uint32_t)rvis; at<uint32_t>(mem(nite) + 0x24) = (uint32_t)nvis;
		auto mk_kb = [&](int32_t type, float health, float x, float z) {
			uintptr_t e = mk_char(type, health);
			uintptr_t vis = make_entity(cls_other, 0x100);
			at<uint32_t>(mem(e) + 0x24) = (uint32_t)vis;
			uintptr_t ph = make_entity(cls_other, 0x200);
			at<uint32_t>(mem(e) + 0x28) = (uint32_t)ph;
			set_pos(e, x, 2.5f, z);
			active5.push_back(e);
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(active5);
			return e;
		};
		auto vm_of = [&](uintptr_t e) { return mem(at<uint32_t>(mem(e) + 0x24)); };
		uintptr_t last_d = 0;
		bool gbal = false;
		auto gd = [&](uintptr_t victim, uintptr_t inflictor, float dmg, int32_t pose, float px, float pt, float dx, float dz) -> uint32_t {
			uintptr_t d = heap(0x44);
			at<uint32_t>(d) = (uint32_t)inflictor; at<int32_t>(d + 4) = pose; at<float>(d + 8) = dmg; at<float>(d + 0x10) = px; at<float>(d + 0x1C) = pt;
			at<float>(d + 0x20) = dx; at<float>(d + 0x28) = dz;
			uintptr_t hnd = heap(8); at<uint32_t>(hnd + 4) = (uint32_t)d;
			uintptr_t args = heap(0x10); at<uint32_t>(args + 4) = (uint32_t)hnd;
			last_d = d;
			const int c0 = fk_gd_calls;
			call_h(game::kGiveDamage, victim, (void *)args, &gbal);
			gbal = gbal && fk_gd_calls == c0 + 1;
			return at<uint32_t>(args);
		};
		uintptr_t ke = mk_kb(33, 50.0f, 0.0f, 0.0f);
		gd(ke, ror, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		CHECK(gbal && fk_gd_push_seen[0] == 4.0f && code_is(game::kGiveDamage, game::kSigGiveDamage.bytes, 16),
			"knockback x1 (default): 0x691B10 not patched, the fake give_damage gets the game's push-back 4");
		log_mark();
		set_slider("Enemy knockback", 3.0f); draw("", "", true); frame(1);
		CHECK(at<uint8_t>(game::kGiveDamage) == 0xE9 && rel_target(game::kGiveDamage) >= addon_lo && rel_target(game::kGiveDamage) < addon_hi &&
			code_is(game::kGiveDamage + 5, game::kSigGiveDamage.bytes + 5, 11) && prot_of(game::kGiveDamage) == PAGE_EXECUTE_READ,
			"knockback x3: 0x691B10 = E9 -> add-on, bytes 5..15 untouched, page PAGE_EXECUTE_READ");
		{
			const std::string t = log_text();
			unsigned tr = 0, dummy = 0;
			const size_t a = t.find("Knockback hook installed: give_damage 0x691B10 -> 0x", g_log_mark);
			const bool parsed = a != std::string::npos && sscanf(t.c_str() + a, "Knockback hook installed: give_damage 0x691B10 -> 0x%x (trampoline 0x%x)", &dummy, &tr) == 2;
			const uint8_t stolen[5] = { 0x55, 0x8D, 0x6C, 0x24, 0x90 };
			CHECK(parsed && code_is(tr, stolen, 5) && at<uint8_t>(tr + 5) == 0xE9 && rel_target(tr + 5) == 0x00691B15,
				"trampoline 0x%08X (page +80): 'push ebp; lea ebp,[esp-0x70]', then jmp 0x691B15", tr);
			CHECK(parsed && prot_of(tr) == PAGE_EXECUTE_READ, "build 15 (NIT-3): the trampoline page is execute + read again after the install (0x%lX)",
				parsed ? (unsigned long)prot_of(tr) : 0ul);
		}
		gd(ke, ror, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		CHECK(gbal && fk_gd_push_seen[0] == 7.0f && fk_gd_time_seen == 0.3f && at<float>(last_d + 0x10) == 4.0f,
			"x3 with push-back (4, 0, 0) for 0.3 s: the game gets (7, 0, 0) (DCC clamp), the struct holds 4 again after the call; stack balanced");
		set_slider("Enemy knockback", 2.0f); draw("", "", true); frame(1);
		gd(ke, ror, 1.0f, 1, 0.0f, 0.0f, 0.0f, -1.0f);
		CHECK(fk_gd_push_seen[0] == 0.0f && fk_gd_push_seen[2] == -2.0f && fk_gd_time_seen == 0.3f && at<float>(last_d + 0x1C) == 0.0f,
			"x2, no push-back in the attack data: synthesised 2 m/s along the impact direction for 0.3 s; put back afterwards");
		set_slider("Enemy knockback", 3.0f); draw("", "", true); frame(1);
		uintptr_t tlk = mk_kb(35, 500.0f, 5.0f, 5.0f);
		gd(ror, nite, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		const float sh = fk_gd_push_seen[0];
		gd(nite, ror, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		const float sp = fk_gd_push_seen[0];
		gd(ke, e2, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		const float se = fk_gd_push_seen[0];
		gd(tlk, ror, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		const float sb = fk_gd_push_seen[0];
		CHECK(sh == 4.0f && sp == 4.0f && se == 4.0f && sb == 4.0f, "untouched: hero victim, AI partner victim, an enemy's hit on an enemy, a boss (bosses off)");
		tick("Also bosses##kb");
		gd(tlk, ror, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		CHECK(fk_gd_push_seen[0] == 7.0f, "'Also bosses' ticked: the Twilight Lady is pushed too");
		untick("Also bosses##kb");
		// ragdoll on every hit: the DAMAGE_POSE remap, all 29 values, each put back afterwards
		set_slider("Enemy knockback", 1.0f); tick("Ragdoll on every hit");
		{
			int bad = 0;
			for (int32_t p = 0; p <= 28; ++p)
			{
				const int32_t want = (p >= 1 && p <= 6) ? p + 12 : (p >= 7 && p <= 12) ? p + 6 : (p == 23 || p == 25) ? 27 : (p == 24 || p == 26) ? 28 : p;
				hp(ke) = 50.0f;
				gd(ke, ror, 0.0f, p, 0.0f, 0.0f, 1.0f, 0.0f);
				if (fk_gd_pose_seen != want || at<int32_t>(last_d + 4) != p || !gbal)
					++bad, printf("    pose %d: seen %d (want %d), after %d\n", p, (int)fk_gd_pose_seen, want, at<int32_t>(last_d + 4));
			}
			CHECK(bad == 0, "ragdoll on every hit: poses 1-6 -> 13-18, 7-12 -> 13-18, 23 / 25 -> 27, 24 / 26 -> 28, the other 15 unchanged; each put back");
		}
		fk_gd_clobber = 1;
		gd(ke, ror, 3.0f, 2, 0.0f, 0.0f, 1.0f, 0.0f);
		fk_gd_clobber = 0;
		CHECK(fk_gd_pose_seen == 14 && at<int32_t>(last_d + 4) == 0 && at<float>(last_d + 8) == 6.0f,
			"the game itself rewrote the pose (0) and the damage (x2) inside: neither is overwritten (only fields holding our values are put back)");
		untick("Ragdoll on every hit");
		// post: death fling speed and the launch vector
		set_slider("Enemy knockback", 3.0f); draw("", "", true); frame(1);
		hp(ke) = 5.0f;
		uint32_t died = gd(ke, ror, 10.0f, 1, 0.0f, 0.0f, 1.0f, 0.0f);
		const uintptr_t vm = vm_of(ke);
		CHECK(died == 1 && at<float>(vm + 0x58) == 10.5f, "x3, lethal hit: the death ragdoll speed 3.5 (+0x58) becomes 10.5");
		CHECK(approx(at<float>(vm + 0x4C), 3.0f) && approx(at<float>(vm + 0x50), 1.2f) && at<float>(vm + 0x54) == 0.0f,
			"x3: launch vector +0x4C = impact direction x 1.5 x (k-1) + up 0.6 x (k-1) = (3, 1.2, 0)");
		uintptr_t ke20 = mk_kb(33, 5.0f, 1.0f, 1.0f);
		set_slider("Enemy knockback", 20.0f); draw("", "", true); frame(1);
		gd(ke20, ror, 10.0f, 1, 0.0f, 0.0f, 0.0f, 1.0f);
		const uintptr_t vm20 = vm_of(ke20);
		const float l20 = sqrtf(at<float>(vm20 + 0x4C) * at<float>(vm20 + 0x4C) + at<float>(vm20 + 0x50) * at<float>(vm20 + 0x50) + at<float>(vm20 + 0x54) * at<float>(vm20 + 0x54));
		CHECK(at<float>(vm20 + 0x58) == 25.0f && approx(l20, 20.0f) && at<float>(vm20 + 0x4C) == 0.0f && at<float>(vm20 + 0x54) > 18.0f,
			"x20: ragdoll speed capped at 25 (not 70); launch vector (side 20 + up 8) scaled to length 20 (%.2f)", l20);
		uintptr_t ke7 = mk_kb(33, 5.0f, 2.0f, 2.0f);
		at<float>(vm_of(ke7) + 0x58) = 7.0f; fk_gd_no_death_speed = 1;
		gd(ke7, ror, 10.0f, 1, 0.0f, 0.0f, 1.0f, 0.0f);
		fk_gd_no_death_speed = 0;
		CHECK(at<float>(vm_of(ke7) + 0x58) == 7.0f, "+0x58 not the death branch's 3.5: left alone");
		// 0.2.0-preview15 (review MINOR-11, IMPROVEMENTS-4): the pose the game replaced (the clobber hit above) and kills with / without
		// the game's death branch (ke, ke20 with 3.5; ke7 without)
		draw("", "", true);
		CHECK(drew("(the game replaced the pose on 1)") && drew("; kills 3, of them without the game's death fling 1"),
			"build 15: panel counts 1 pose replaced by the game, 3 kills, 1 of them without the death branch's 3.5");
		set_slider("Enemy knockback", 1.0f); draw("", "", true); frame(1);
		{
			uintptr_t kx = mk_kb(33, 5.0f, 2.5f, 2.5f);
			fk_gd_no_death_speed = 1;
			gd(kx, ror, 10.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
			fk_gd_no_death_speed = 0;
			draw("", "", true);
			CHECK(gbal && fk_gd_push_seen[0] == 4.0f && drew("; kills 4, of them without the game's death fling 2"),
				"build 15: knockback back at x1 (hook installed, not live): the hit is untouched, the kill counters still count");
		}
		set_slider("Enemy knockback", 20.0f); draw("", "", true); frame(1);
		// paired: no push, no launch vector
		uintptr_t kep = mk_kb(33, 50.0f, 3.0f, 3.0f);
		at<int32_t>(mem(phys_r) + 4) = 3;
		gd(kep, ror, 1.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		at<int32_t>(mem(phys_r) + 4) = 0;
		CHECK(fk_gd_push_seen[0] == 4.0f && at<float>(vm_of(kep) + 0x4C) == 0.0f, "a hit inside a paired move: no push-back change, no launch vector");
		// the post-update queue: the game's own safe ragdoll collision between the hero's and the enemy's visual
		const int upd0 = fk_upd_calls;
		sbh_calls.clear();
		update();
		bool safe_sent = false;
		for (const SbhCall &c : sbh_calls)
			safe_sent |= c.hash == 0x384BD849;
		(void)rvis; (void)physworld;
		CHECK(fk_upd_calls == upd0 + 1 && !safe_sent, "build 11: after the update, no PhysicsSimulation.command_set_safe_ragdoll_collision_groups (0x384BD849) for the "
			"killed enemy (the game keeps the visual pointer 1.5 s unchecked; a flung body removed meanwhile crashed the game at 0x7E340E)");
		CHECK(!tp_to(ror) && !tp_to(nite), "heroes are never moved by the knockback");
		// build 5 review: a living enemy knocked down (launch vector, alive) gets no safe-collision request: the game restores
		// the collision group only if the ragdoll has left the world when the 1.5 s run out
		{
			uintptr_t kal = mk_kb(33, 100.0f, 4.0f, -4.0f);
			gd(kal, ror, 1.0f, 13, 0.0f, 0.0f, 1.0f, 0.0f);
			sbh_calls.clear();
			update();
			bool sent = false;
			for (const SbhCall &c : sbh_calls)
				if (c.hash == 0x384BD849)
				{
					uint32_t a1; memcpy(&a1, &c.a[1], 4);
					sent |= a1 == (uint32_t)at<uint32_t>(mem(kal) + 0x24);
				}
			CHECK(!sent && at<float>(vm_of(kal) + 0x4C) != 0.0f, "a living enemy knocked down at x20 (launch vector written): no safe-collision request for it");
		}
		// stale launch vector: no ragdoll start within 1 s of game time -> +0x4C set back to zeros; a consumed one is left
		gframe(1, 0.1f);
		at<int32_t>(mem(ke20) + 0x20C) = 1; // ke20's ragdoll started (consumed)
		log_mark();
		gframe(3, 0.5f);
		CHECK(at<float>(vm + 0x4C) == 0.0f && at<float>(vm + 0x50) == 0.0f && at<float>(vm20 + 0x54) > 18.0f,
			"not consumed after 1 s: ke's launch vector set back to zeros; ke20's (ragdoll started) left as it is");
		// enemies flung out of the level (build 5 review): followed only with a launch vector; handed to the game's
		// out-of-world kill only after the ragdoll started, it moved 5 m or more, and, once back on its feet, it stayed more
		// than 4 m from its breadcrumb (CharacterRoot +0x1A0, the last position on the AI mesh) for 3 s
		auto bc = [&](uintptr_t e, float x, float y, float z) { at<float>(mem(e) + 0x1A0) = x; at<float>(mem(e) + 0x1A4) = y; at<float>(mem(e) + 0x1A8) = z; };
		auto pst = [&](uintptr_t e) -> int32_t & { return at<int32_t>(mem(at<uint32_t>(mem(e) + 0x28)) + 4); };
		auto ragdoll = [&](uintptr_t e, bool on) { at<int32_t>(mem(e) + 0x20C) = on ? 1 : 0; pst(e) = on ? 2 : 0; };
		set_slider("Enemy knockback", 5.0f); tick("Ragdoll on every hit");
		uintptr_t kf = mk_kb(33, 100.0f, 10.0f, 10.0f), kf2 = mk_kb(33, 100.0f, 20.0f, 20.0f), kfb = mk_kb(35, 500.0f, 30.0f, 30.0f);
		uintptr_t kn1 = mk_kb(33, 100.0f, -40.0f, -3.0f), kn3 = mk_kb(33, 100.0f, -50.0f, 30.0f);
		bc(kf, 10.0f, 2.5f, 10.0f); bc(kf2, 20.0f, 2.5f, 20.0f); bc(kfb, 30.0f, 2.5f, 30.0f); bc(kn1, -40.0f, 2.5f, -3.0f); bc(kn3, -50.0f, 2.5f, 30.0f);
		tick("Also bosses##kb");
		for (uintptr_t e : { kf, kf2, kfb, kn1, kn3 })
			gd(e, ror, 1.0f, 1, 0.0f, 0.0f, 1.0f, 0.0f);
		untick("Also bosses##kb");
		frame(1);
		// the ragdolls start and the bodies fly 50 m (kn3: no ragdoll ever starts, it is only moved)
		for (uintptr_t e : { kf, kf2, kfb, kn1 })
			ragdoll(e, true);
		set_pos(kf, 60.0f, 2.5f, 10.0f); set_pos(kf2, 70.0f, 2.5f, 20.0f); set_pos(kfb, 80.0f, 2.5f, 30.0f); set_pos(kn1, 10.0f, 2.5f, -3.0f);
		gframe(1, 0.5f);
		// kf, kfb and kn1 get up; kf2 stays ragdolled (a jittering ragdoll)
		for (uintptr_t e : { kf, kfb, kn1 })
			ragdoll(e, false);
		bc(kn1, 10.0f, 2.5f, -3.0f); // kn1 landed on the AI mesh (the game keeps its breadcrumb at its position)
		log_mark();
		sbh_calls.clear();
		gframe(1, 0.1f);
		gframe(1, 2.0f); update(); frame(1);
		CHECK(!tp_to(kf), "kf up for 2 s, off the AI mesh: not yet (3 s)");
		gframe(1, 1.2f); update(); frame(1);
		const SbhCall *c1 = tp_to(kf);
		CHECK(c1 && c1->a[0] == 60.0f && c1->a[1] == -25.0f && c1->a[2] == 10.0f &&
			log_has("landed outside the level (50 m away, off the AI mesh for 3 s after it got up); handed to the game's out-of-world kill") &&
			log_has("handed to the game's out-of-world kill (teleported to (60.0, -25.0, 10.0))"),
			"kf: flung 50 m, up, 50 m from its breadcrumb for 3 s: teleported to (x, KillNode - 20, z) = (60, -25, 10) for the game's own kill (logged)");
		CHECK(!tp_to(kf2) && !tp_to(kfb) && !tp_to(kn1), "kf2 still ragdolled: waits; the boss: never moved; kn1 (flung but on the AI mesh): stays in the fight");
		// kf2 gets up 12 s after the hit (the old 4..10 s window had closed): the 3 s count starts now
		gframe(1, 8.0f); update(); frame(1);
		ragdoll(kf2, false);
		sbh_calls.clear();
		gframe(1, 0.1f); update(); frame(1);
		CHECK(!tp_to(kf2), "kf2 up 12 s after the hit: the 3 s off-mesh count starts only now");
		gframe(1, 3.1f); update(); frame(1);
		CHECK(tp_to(kf2) != nullptr, "kf2 3 s off the AI mesh after getting up: handed over now");
		// never handed: no ragdoll start (kn3 moved 80 m away off the mesh); a rag-only knockdown at x1 (no launch vector);
		// an enemy that walked home far away on the mesh (kn1, 60 m from its hit and far from both heroes)
		set_pos(kn3, 30.0f, 2.5f, 30.0f); at<int32_t>(mem(kn3) + 0x20C) = 0;
		set_slider("Enemy knockback", 1.0f); draw("", "", true); frame(1);
		uintptr_t kn2 = mk_kb(33, 100.0f, 50.0f, 50.0f);
		bc(kn2, 50.0f, 2.5f, 50.0f);
		gd(kn2, ror, 1.0f, 1, 0.0f, 0.0f, 1.0f, 0.0f);
		CHECK(fk_gd_pose_seen == 13 && at<float>(vm_of(kn2) + 0x4C) == 0.0f, "x1 with ragdoll on every hit: knockdown pose, no launch vector");
		frame(1);
		ragdoll(kn2, true); set_pos(kn2, 100.0f, 2.5f, 100.0f); gframe(1, 0.5f); ragdoll(kn2, false);
		set_pos(kn1, 70.0f, 2.5f, -3.0f); bc(kn1, 70.0f, 2.5f, -3.0f);
		sbh_calls.clear();
		gframe(1, 0.1f); gframe(1, 5.0f); update(); frame(1);
		CHECK(!tp_to(kn3) && !tp_to(kn2) && !tp_to(kn1),
			"never handed: kn3 (launch vector, but no ragdoll ever started), kn2 (rag-only knockdown at x1), kn1 (walked 70 m away on the AI mesh)");
		set_slider("Enemy knockback", 5.0f); draw("", "", true); frame(1);
		// alive 1 s below the KillNode (scripted min health): put back where it was hit
		uintptr_t kl = mk_kb(33, 100.0f, 40.0f, 40.0f);
		gd(kl, ror, 1.0f, 1, 0.0f, 0.0f, 1.0f, 0.0f);
		frame(1);
		set_pos(kl, 40.0f, -10.0f, 40.0f);
		gframe(1, 0.1f);
		sbh_calls.clear();
		log_mark();
		gframe(1, 1.2f); update(); frame(1);
		const SbhCall *c2 = tp_to(kl);
		CHECK(c2 && c2->a[0] == 40.0f && c2->a[1] == 2.5f && c2->a[2] == 40.0f && log_has("is still alive 1 s below the KillNode; putting it back where it was hit"),
			"alive 1 s below the KillNode: put back where it was hit (WARN)");
		untick("Ragdoll on every hit");
		draw("", "", true);
		CHECK(drew("Hook: installed (give_damage 0x691B10) | hits") && drew("Death ragdolls: mean speed capped at 25 m/s, plus a launch of up to 20 m/s.") &&
			drew("still off it 3 s after it gets up is handed to the game's own out-of-world kill"), "overlay: hook line and the cap / hand-off text");
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_file_has("[physics]\r\nknockback=5.00\r\nknock_ragdoll=0\r\nknock_bosses=0\r\nvoid_rescue=1\r\nvoid_mode=0\r\nlaunch_recorder=1\r\n"),
			"settings file: [physics] knockback=5.00 and the other physics keys");
		// switch everything off: x1, the gate closes
		log_mark();
		draw("Switch everything off", "", true); frame(1);
		gd(ke, ror, 0.0f, 1, 4.0f, 0.3f, 1.0f, 0.0f);
		CHECK(fk_gd_push_seen[0] == 4.0f && log_has("Knockback: x1.0, ragdoll on every hit off, bosses off.") && at<uint8_t>(game::kGiveDamage) == 0xE9,
			"'Switch everything off': knockback x1 (logged), the hook lets the hit through untouched (it stays until unload)");
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(active);
		active5 = active;
	}

	printf("== preview5: void rescue (KillNode, safe positions, T1 / T0 / T2, retries, limits, modes, partner) and the launch recorder\n");
	{
		at<int32_t>(mem(phys_r) + 4) = 0; at<int32_t>(mem(phys_n) + 4) = 1;
		set_pos(ror, 1.5f, 2.5f, -3.0f); set_pos(nite, 3.0f, 2.5f, -4.0f);
		hp(ror) = 60.0f; hp(nite) = 50.0f;
		untick("Launch recorder (writes the frames around a sudden launch to the log)"); // the heroes were moved by the test itself
		tick("Invulnerable heroes");
		gframe(5, 0.1f);
		Sleep(1600); // a newly seen hero slot starts with a 1.5 s quiet time (no safe samples, no triggers, no dumps)
		gframe(30, 0.1f); // safe positions: on the ground, steady
		set_pos(ror, 20.0f, 2.5f, -3.0f);
		gframe(5, 0.1f);
		tick("Launch recorder (writes the frames around a sudden launch to the log)");
		// a teleport the user asked for (slot 1 at (1.5, 2.5, -3)): the recorder and the rescue look away for 3 s
		log_mark();
		draw("Go##tp1", "", true); frame(1); update();
		set_pos(ror, 1.5f, 2.5f, -3.0f); // where the game put him
		gframe(3, 0.1f);
		CHECK(log_has("Teleport: Rorschach to slot 1") && !log_has("Launch recorder:"), "a slot teleport (18.5 m in one frame) is not taken for a launch");
		Sleep(3100);
		gframe(25, 0.1f);
		draw("", "", true);
		CHECK(drew("KillNode height here: -5.0 m") && drew("[x] Void rescue: bring a hero back when he falls out of the level"),
			"panel: KillNode -5.0 read from WorldLib; void rescue ticked (automatic, invulnerability on)");
		// T1: below the KillNode while invulnerable
		sbh_calls.clear();
		log_mark();
		set_pos(ror, 1.5f, -10.0f, -3.0f);
		gframe(1, 0.1f);
		CHECK(sbh_calls.empty(), "queued in 'present', nothing sent yet");
		update(); frame(1);
		const SbhCall *c = tp_to(ror);
		CHECK(c && c->a[0] == 1.5f && c->a[1] == 2.5f && c->a[2] == -3.0f &&
			log_has("Void rescue: Rorschach fell out of the level (y -10.0, KillNode -5.0); put back at (1.50, 2.50, -3.00) (where he last stood)."),
			"T1 (below the KillNode, invulnerable): teleported to the last safe position, logged with positions");
		CHECK(log_has("Launch recorder: Rorschach moved 12.5 m in 0.10 s (game; more than 3 m in one frame); dump follows") && log_has("  rec 00 gt ") &&
			log_has("  settings: speed "), "launch recorder: a 12.5 m step in one frame dumps the frames and the settings");
		// post-check: still away from the spot 0.3 s later -> once more
		log_mark();
		sbh_calls.clear();
		gframe(1, 0.4f);
		update(); frame(1);
		CHECK(log_has("Void rescue: Rorschach is 12.5 m from the spot 0.3 s after the rescue (still falling); teleported once more.") && tp_to(ror),
			"0.3 s later he is still 12.5 m below the spot (residual fall): teleported once more");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		gframe(10, 0.1f);
		// refused 3 times within 20 s: give up, yellow line
		Sleep(1600);
		log_mark();
		at<int32_t>(mem(phys_r) + 4) = 2; // ragdoll: the teleport is refused
		set_pos(ror, 1.5f, -10.0f, -3.0f);
		// build 5 review: after a refusal the next try waits (0.5 s, then 1 s), so three refusals are not spent in 3 frames
		for (int i = 0; i < 4; ++i) { gframe(1, 0.02f); update(); frame(1); }
		CHECK(count_in_log("Void rescue: teleport of Rorschach refused") == 1 && log_has("trying again in 0.5 s") && !log_has("could not be put back"),
			"refused: one refusal in 4 quick frames; the next try waits 0.5 s");
		Sleep(600); gframe(1, 0.02f); update(); frame(1);
		CHECK(count_in_log("Void rescue: teleport of Rorschach refused") == 2 && log_has("trying again in 1.0 s"), "0.5 s later: tried again, refused again; waits 1 s");
		Sleep(1100); gframe(1, 0.02f); update(); frame(1);
		draw("", "", true);
		CHECK(log_has("could not be put back 3 times within 20 s") && log_has("still trying every 2 s") &&
			drew("Void rescue failed. Use a checkpoint (Checkpoints > Reload)."), "refused 3 times within 20 s: says so (WARN) and the panel shows it in yellow");
		// the reason clears (back in physics state 0) while he is still in the void: the rescue still gets him back
		at<int32_t>(mem(phys_r) + 4) = 0;
		sbh_calls.clear();
		gframe(1, 0.02f); update(); frame(1);
		CHECK(!tp_to(ror), "after giving up: the next try waits 2 s");
		Sleep(2100); gframe(1, 0.02f); update(); frame(1);
		draw("", "", true);
		CHECK(tp_to(ror) && !drew("Void rescue failed. Use a checkpoint") && drew("Rorschach was put back at (1.5, 2.5, -3.0)."),
			"2 s later, the reason gone: put back without any new safe position; the yellow line is replaced");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		Sleep(1100);
		gframe(10, 0.1f);
		// no protection: the game's own kill and restart run
		untick("Invulnerable heroes");
		log_mark();
		sbh_calls.clear();
		set_pos(ror, 1.5f, -10.0f, -3.0f);
		gframe(2, 0.1f); update(); frame(1);
		CHECK(!tp_to(ror) && log_has("is below the KillNode with no protection on; left to the game's own restart"),
			"no protection (automatic mode): nothing done, left to the game (logged once)");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		gframe(10, 0.1f);
		// ticked on its own: also without protection, just before the game's kill (falling, within 3 m of the KillNode)
		draw("", "", true);
		CHECK(drew("[ ] Void rescue: bring a hero back when he falls out of the level"), "no protection, automatic: the box shows unticked");
		tick("Void rescue: bring a hero back when he falls out of the level");
		Sleep(1600);
		sbh_calls.clear();
		set_pos(ror, 1.5f, -3.0f, -3.0f);
		gframe(1, 0.1f); update(); frame(1);
		CHECK(tp_to(ror) != nullptr, "ticked on its own (mode 2), no protection: falling 2 m above the KillNode -> put back before the game's kill");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		gframe(10, 0.1f);
		draw("Automatic##void", "", true); frame(1);
		// 3 rescues within 20 s: waits
		tick("Invulnerable heroes");
		Sleep(1600);
		log_mark();
		sbh_calls.clear();
		set_pos(ror, 1.5f, -10.0f, -3.0f);
		gframe(2, 0.1f); update(); frame(1);
		CHECK(!tp_to(ror) && log_has("Void rescue: 3 rescues of Rorschach within 20 s; waiting."), "the 4th rescue within 20 s waits (3 per 20 s)");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		gframe(10, 0.1f);
		// a level reload (game time going back) starts the rescue bookkeeping over
		gtime -= 60.0f;
		gframe(2, 0.1f);
		Sleep(1600);
		gframe(10, 0.1f);
		// let the game restart: protections paused for 2 s (global flag back to the game's value, keep-full skips him)
		draw("Let the game restart the checkpoint (while invulnerable)|Also keep health full (fallback)", "", true); frame(1);
		log_mark();
		set_pos(ror, 1.5f, -10.0f, -3.0f);
		gframe(1, 0.1f);
		hp(ror) = 30.0f;
		gframe(1, 0.1f);
		const int32_t flag_paused = at<int32_t>(mem(charlib) + 0x28);
		CHECK(flag_paused == 0 && hp(ror) == 30.0f && log_has("Void: protections paused for 2 s so the game can restart the checkpoint"),
			"mode 'let the game restart': characterlib+0x28 back to the game's 0, keep-full skips Rorschach (health 30 stays), logged");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		Sleep(2100);
		gframe(1, 0.1f);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && hp(ror) == 65.0f, "after 2 s: invulnerable again and kept full");
		draw("Put him back where he last stood", "Also keep health full (fallback)", true); frame(1);
		// T2: a long fall with no KillNode (the AI partner, own protection)
		at<uint32_t>(mem(worldlib) + 0x1C) = 0;
		at<int32_t>(mem(phys_n) + 4) = 0;
		gframe(10, 0.1f);
		draw("", "", true);
		CHECK(drew("KillNode: none found"), "panel: no KillNode in this level");
		log_mark();
		sbh_calls.clear();
		at<int32_t>(mem(phys_n) + 4) = 1;
		for (int i = 0; i < 20 && !tp_to(nite); ++i)
		{
			set_pos(nite, 3.0f, 2.5f - 1.0f * (i + 1), -4.0f);
			gframe(1, 0.1f); update();
		}
		frame(1);
		const SbhCall *cn = tp_to(nite);
		CHECK(cn && cn->a[1] == 2.5f && at<float>(nite + 0x8C) < -9.5f && log_has("Void rescue: Nite Owl fell out of the level") && log_has("no KillNode"),
			"T2 (no KillNode): the AI partner (its own invulnerable box) falling for 1.5 s and 12 m below his last spot -> put back");
		at<int32_t>(mem(phys_n) + 4) = 0;
		set_pos(nite, 3.0f, 2.5f, -4.0f);
		gframe(10, 0.1f);
		// T3: a horizontal launch (more than 8 m in 0.25 s) -> recorder dump for Nite Owl (after the 1.5 s quiet time of a rescue)
		Sleep(1600);
		log_mark();
		set_pos(nite, 13.0f, 2.5f, -4.0f);
		gframe(1, 0.1f);
		CHECK(log_has("Launch recorder: Nite Owl moved 10.0 m in 0.") && log_has("launch: more than 8 m in 0.25 s"), "T3: a 10 m launch in 0.1 s dumps the recorder");
		set_pos(nite, 13.0f, 2.5f, 6.0f);
		log_mark();
		gframe(1, 0.1f);
		CHECK(!log_has("Launch recorder:"), "re-armed only after 10 s: no second dump");
		set_pos(nite, 3.0f, 2.5f, -4.0f);
		at<uint32_t>(mem(worldlib) + 0x1C) = (uint32_t)killnode;
		gframe(5, 0.1f);
		// T2 where a KillNode exists: a 2 s drop inside the level is left alone; 4 s of falling is not
		at<float>(killnode + 0x8C) = -100.0f;
		gframe(10, 0.1f);
		sbh_calls.clear();
		at<int32_t>(mem(phys_n) + 4) = 1;
		int fi = 0;
		for (; fi < 20; ++fi) { set_pos(nite, 3.0f, 2.5f - 0.8f * (fi + 1), -4.0f); gframe(1, 0.1f); update(); }
		CHECK(!tp_to(nite), "KillNode present (-100): a 2 s fall of 16 m inside the level is left alone (T2 waits 4 s there)");
		for (; fi < 50 && !tp_to(nite); ++fi) { set_pos(nite, 3.0f, 2.5f - 0.8f * (fi + 1), -4.0f); gframe(1, 0.1f); update(); }
		frame(1);
		CHECK(tp_to(nite) && fi >= 40, "... still falling after 4 s: put back (after %d frames of 0.1 s)", fi);
		at<int32_t>(mem(phys_n) + 4) = 0;
		set_pos(nite, 3.0f, 2.5f, -4.0f);
		at<float>(killnode + 0x8C) = -5.0f;
		Sleep(1600);
		gframe(5, 0.1f);
		// ---- build 5 review regressions
		// (a) a launch marks the hero: where he lands is no safe spot; a later fall puts him back where he stood before it
		gtime -= 60.0f; gframe(2, 0.1f); // level reload: bookkeeping starts over
		Sleep(1600);
		set_pos(ror, 1.5f, 2.5f, -3.0f); set_pos(nite, 3.0f, 2.5f, -4.0f);
		gframe(20, 0.1f);
		log_mark();
		for (int k = 1; k <= 5; ++k) { set_pos(ror, 1.5f + 4.0f * k, 2.5f + 1.0f * k, -3.0f); gframe(1, 0.05f); }
		CHECK(log_has("Void rescue: Rorschach was launched"), "a multi-frame launch (20 m in 0.25 s): marked (WARN)");
		set_pos(ror, 30.0f, 8.0f, -3.0f);
		gframe(40, 0.1f); // 4 s steady on collision outside the level
		sbh_calls.clear();
		set_pos(ror, 30.0f, -10.0f, -3.0f);
		gframe(1, 0.1f); update(); frame(1);
		const SbhCall *cl = tp_to(ror);
		CHECK(cl && cl->a[0] == 1.5f && cl->a[1] == 2.5f && log_has("put back at (1.50, 2.50, -3.00)"),
			"after 4 s steady where he landed, a fall below the KillNode puts him back where he stood BEFORE the launch, not on the landing spot");
		// (b) the post-check after a rescue does not pull back a player who keeps running (2 m in 0.4 s)
		log_mark();
		sbh_calls.clear();
		set_pos(ror, 3.5f, 2.5f, -3.0f);
		gframe(1, 0.4f); update(); frame(1);
		CHECK(!tp_to(ror) && !log_has("teleported once more"), "0.4 s after a rescue he ran 2 m (5 m/s): no second teleport");
		// (c) high frame rate: 200 fps, 40 m/s for 0.3 s -> T3 (the 128-frame history covers 0.3 s; 16 frames covered 0.08 s)
		Sleep(1600);
		log_mark();
		for (int k = 1; k <= 60; ++k) { set_pos(nite, 3.0f + 0.2f * k, 2.5f, -4.0f); gframe(1, 0.005f); }
		CHECK(log_has("Void rescue: Nite Owl was launched ("), "200 fps (0.005 s of game time per frame), 40 m/s: seen as a launch");
		set_pos(nite, 3.0f, 2.5f, -4.0f);
		gframe(5, 0.1f);
		CHECK(log_has("Void rescue: Nite Owl is back in the level after the launch (he stands where he stood before it)"), "back on a spot from before it: cleared");
		// (d) a floor near the KillNode height (the Nightclub start: checkpoint 701 at y -5.01, KillNode -5.0 [measured]):
		// safe spots are recorded down to 0.25 m above it, and a jump there is no fall out of the level
		untick("Invulnerable heroes");
		tick("Void rescue: bring a hero back when he falls out of the level"); // on by itself
		set_pos(ror, 1.5f, -4.5f, -3.0f);
		gtime -= 60.0f; gframe(2, 0.1f); // placed there by a level (re)load
		Sleep(1600);
		gframe(20, 0.1f);
		sbh_calls.clear();
		log_mark();
		set_pos(ror, 1.5f, -1.0f, -3.0f); gframe(3, 0.1f);   // a 3.5 m jump
		set_pos(ror, 1.5f, -2.5f, -3.0f); gframe(1, 0.1f);   // coming down at 5 m/s, 2.5 m above the KillNode
		update(); frame(1);
		CHECK(!tp_to(ror), "on by itself, floor 0.5 m above the KillNode: a jump coming down within 3 m of the KillNode is not taken for a fall");
		set_pos(ror, 1.5f, -4.5f, -3.0f); gframe(10, 0.1f);
		tick("Invulnerable heroes");
		Sleep(1100);
		sbh_calls.clear();
		set_pos(ror, 1.5f, -10.0f, -3.0f);
		gframe(1, 0.1f); update(); frame(1);
		const SbhCall *cn2 = tp_to(ror);
		CHECK(cn2 && cn2->a[1] == -4.5f, "... and a real fall from that floor puts him back on it (y -4.5 was recorded as a safe spot)");
		set_pos(ror, 1.5f, 2.5f, -3.0f);
		Sleep(1600);
		gframe(10, 0.1f);
		draw("Automatic##void", "", true); frame(1);
		// switch everything off: back to automatic
		untick("Void rescue: bring a hero back when he falls out of the level");
		tick("Void rescue: bring a hero back when he falls out of the level");
		log_mark();
		draw("Switch everything off", "", true); frame(1);
		draw("", "", true);
		CHECK(log_has("Void rescue: back to automatic") && drew("Automatic (default): on whenever Invulnerable is on (with or without Keep health full)"),
			"'Switch everything off': void rescue back to automatic (acts only while a protection is on, and all are off)");
		draw("", "", true);
		CHECK(drew("rescues 8,"), "panel: the rescue counter (8)");
	}

	printf("== preview5: normal speed during counters, throws and finishers (game speed above 1)\n");
	{
		set_slider("Game speed", 2.0f); tick("Change game speed");
		gframe(1, 0.1f);
		CHECK(at<float>(scene + 0x2E0) == 2.0f, "speed 2.0");
		log_mark();
		at<int32_t>(mem(phys_r) + 4) = 3;
		gframe(1, 0.1f);
		CHECK(at<float>(scene + 0x2E0) == 1.0f && log_has("Game speed: normal speed during a counter, throw or finisher"), "Rorschach in physics state 3: 1.0 (logged once)");
		at<int32_t>(mem(phys_r) + 4) = 0;
		gframe(1, 0.1f);
		CHECK(at<float>(scene + 0x2E0) == 2.0f, "the move ends: 2.0 again");
		at<uint32_t>(mem(phys_r) + 0x198) = (uint32_t)nite;
		gframe(1, 0.1f);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "a DCC joint partner: 1.0");
		draw("", "", true);
		CHECK(drew("Above 1x, moves the game places directly take bigger steps per frame. Void rescue is off."), "panel: the speed line");
		untick("Normal speed during counters, throws and finishers");
		gframe(1, 0.1f);
		CHECK(at<float>(scene + 0x2E0) == 2.0f, "option off: 2.0 during the paired move");
		tick("Normal speed during counters, throws and finishers");
		at<uint32_t>(mem(phys_r) + 0x198) = 0;
		untick("Change game speed");
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "speed off: 1.0");
	}
	at<uint32_t>(game::kWorldLib) = 0;
	frame(2);
	memcpy(g_p5_na_patched[0], reinterpret_cast<void *>(game::kReqAttack), 6);
	memcpy(g_p5_na_patched[1], reinterpret_cast<void *>(game::kMayAttack), 6);
	memcpy(g_p5_na_patched[2], reinterpret_cast<void *>(game::kDelayedCounter), 5);
	memcpy(g_p5_na_patched[3], reinterpret_cast<void *>(game::kExecuteAttack), 6);
	memcpy(g_p5_gd_patched, reinterpret_cast<void *>(game::kGiveDamage), 5);

	memcpy(g_v02_dh_patched, reinterpret_cast<void *>(game::kDecreaseHealth), 5);
	memcpy(g_v02_st_patched, reinterpret_cast<void *>(game::kDhExit), 6);
	g_v02_slot_hook = at<uint32_t>(0x009FD310);
	CHECK(g_v02_dh_patched[0] == 0xE9 && g_v02_st_patched[0] == 0xE9 && g_v02_slot_hook >= addon_lo && g_v02_slot_hook < addon_hi,
		"end of the v0.2 block: the three v0.2 patches are live (kept until unload)");
	// =================================================================================================
	// 0.2.0-preview6 camera group (s20/research_camera.md): fake CameraCtrl / camera list / modifiers / character camera database,
	// PlayerLib -> PlayerManager, the SceneNode view-camera handle, the mouse device; the five engine setters redirected to recorders
	// (their real 16-byte signatures are at the real addresses); the fake SceneNode::Update writes the game camera like
	// CameraCtrl.StateActive. Nothing here is the game.
	// =================================================================================================
	printf("== 0.2.0-preview6 camera group: FOV, shake / recoil / roll, finisher shots, distance, photo mode, first person, probes\n");
	{
		auto cam_redirect = (void (*)(const uint32_t *))GetProcAddress(addon, "wm_test_cam_redirect");
		auto set_pad = (void (*)(int, int, float, float, float, float, float, float))GetProcAddress(addon, "wm_test_set_pad");
		CHECK(cam_redirect && set_pad, "camera test controls found (wm_test_cam_redirect, wm_test_set_pad)");
		const uint32_t recs[5] = { (uint32_t)(uintptr_t)&rec_pos, (uint32_t)(uintptr_t)&rec_ori, (uint32_t)(uintptr_t)&rec_fov,
			(uint32_t)(uintptr_t)&rec_near, (uint32_t)(uintptr_t)&rec_vis };
		cam_redirect(recs);
		open_overlay(nullptr, false, 0);
		set_fg(1);
		for (int vk = 0; vk < 256; ++vk) set_key(vk, 0);
		frame(1); Sleep(350); // hotkeys are held back for 300 ms from the first frame after the overlay closes
		frame(1);
		at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc;
		at<int32_t>(mem(gsc) + 0x24) = 930;
		const uint32_t keep_play = at<uint32_t>(mem(charlib) + 0x14), keep_act = at<uint32_t>(mem(charlib) + 0x18), keep_vis = at<uint32_t>(mem(ror) + 0x24);
		at<uint32_t>(mem(charlib) + 0x14) = (uint32_t)make_list({ ror, nite });
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list({ ror, nite });
		hp(ror) = 60.0f; at<int32_t>(mem(phys_r) + 4) = 0; at<int32_t>(mem(ror) + 0x198) = 0; fk_grapple_phys = 0; at<float>(mem(ror) + 0x58) = 0.0f;
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
		// script classes of the camera group
		const uintptr_t cls_cc = make_class(0), cls_cambase = make_class(0), cls_chcam = make_class(cls_cambase), cls_modbase = make_class(0),
			cls_mod = make_class(cls_modbase), cls_vis = make_class(0);
		at<uint32_t>(game::kClassCameraCtrl) = (uint32_t)cls_cc; at<uint32_t>(game::kClassCameraBase) = (uint32_t)cls_cambase;
		at<uint32_t>(game::kClassCharacterCamera) = (uint32_t)cls_chcam; at<uint32_t>(game::kClassCameraModifierBase) = (uint32_t)cls_modbase;
		at<uint32_t>(game::kClassCharacterVisual) = (uint32_t)cls_vis;
		// CameraCtrl = the native camera: camera list (0 character camera, 5 finisher cuts), modifiers, _scurrentcameradata
		const uintptr_t cc = make_entity(cls_cc, 0x100);
		std::vector<uintptr_t> cams = { make_entity(cls_chcam, 0x200) };
		for (int k = 1; k < 7; ++k) cams.push_back(make_entity(cls_cambase, 0x100));
		const uintptr_t chcam = cams[0], cut = cams[5];
		at<int32_t>(mem(chcam) + 4) = 1; at<float>(mem(cut) + 0x44) = 75.0f;
		at<uint32_t>(mem(cc) + 0x04) = (uint32_t)make_list(cams);
		const std::vector<uintptr_t> mods = { make_entity(cls_mod, 0x40), make_entity(cls_mod, 0x40), make_entity(cls_mod, 0x40) };
		at<uint32_t>(mem(mods[0]) + 0x28) = (uint32_t)make_list({});
		at<uint32_t>(mem(cc) + 0x08) = (uint32_t)make_list(mods);
		const uintptr_t cdi = heap(0x10), cdd = heap(0x40);
		at<uint32_t>(cdi + 4) = (uint32_t)cdd; at<uint32_t>(mem(cc) + 0x2C) = (uint32_t)cdi;
		float gq[4];
		cam::mat_to_quat(cam::basis(0.3f, -0.1f, 0.0f), gq);
		at<float>(cdd + 0) = 2.0f; at<float>(cdd + 4) = 3.0f; at<float>(cdd + 8) = -8.0f; memcpy(reinterpret_cast<void *>(cdd + 0xC), gq, 16); at<float>(cdd + 0x1C) = 60.0f;
		at<float>(cc + 0x138) = 0.05f; at<float>(cc + 0x13C) = 1000.0f; at<float>(cc + 0xB0) = 1.0f;
		auto game_cam = [=]() { // CameraCtrl.StateActive: the camera data into the node, every update
			cam_set_rows(cc, reinterpret_cast<const float *>(cdd + 0xC));
			at<float>(cc + 0x88) = at<float>(cdd); at<float>(cc + 0x8C) = at<float>(cdd + 4); at<float>(cc + 0x90) = at<float>(cdd + 8);
			at<float>(cc + 0x134) = at<float>(cdd + 0x1C); at<float>(cc + 0x138) = 0.05f;
		};
		game_cam();
		g_upd_fn = game_cam;
		at<uint32_t>(mem(pctrl) + 0x38) = (uint32_t)cc;
		const uintptr_t hv = heap(8);
		at<uint32_t>(hv) = (uint32_t)cc; at<uint32_t>(scene + 0x294) = (uint32_t)hv; at<uint32_t>(scene + 0x2A4) = 0;
		// PlayerLib [0xE171CC] -> PlayerManager (player ctrl list, HUD / subtitle requester lists), SubtitleHUD, BossHUD
		const uintptr_t plib = make_entity(cls_other, 0x40), pm = make_entity(cls_other, 0x40), subs = make_entity(cls_other, 0x40), boss = make_entity(cls_other, 0x40);
		at<uint32_t>(mem(plib) + 0) = (uint32_t)pm; at<uint32_t>(mem(plib) + 8) = (uint32_t)subs; at<uint32_t>(mem(plib) + 0xC) = (uint32_t)boss;
		at<uint32_t>(0x00E171CC) = (uint32_t)plib;
		at<uint32_t>(mem(pm) + 0) = (uint32_t)make_list({ pctrl }); at<uint32_t>(mem(pm) + 0x1C) = (uint32_t)make_list({}); at<uint32_t>(mem(pm) + 0x20) = (uint32_t)make_list({});
		g_ct_pcm = mem(pctrl); g_ct_pmm = mem(pm);
		fk_sbh_profile = cam_sbh;
		const uintptr_t mouse = heap(0x40);
		at<uint32_t>(0x00D91D04) = (uint32_t)mouse; at<uint8_t>(mouse + 0x28) = 1;
		at<float>(0x00E14300) = 0.05f;
		// Rorschach's visual and head character (render-only flag +0x55)
		const uintptr_t visual = make_entity(cls_vis, 0x100), headctrl = make_entity(cls_other, 0x100), headch = make_entity(cls_other, 0x40);
		at<uint32_t>(mem(visual) + 0x0C) = (uint32_t)headctrl; at<uint32_t>(mem(headctrl) + 0x64) = (uint32_t)headch; at<uint32_t>(mem(ror) + 0x24) = (uint32_t)visual;
		at<uint8_t>(ror + 0x55) = 1; at<uint8_t>(visual + 0x55) = 1; at<uint8_t>(headch + 0x55) = 1;
		// character camera state manager: database table list(list(entity)), state data, current item
		const uintptr_t sm = make_entity(cls_other, 0x40), sti = heap(0x10), std_ = heap(0x40);
		const uintptr_t it1 = make_entity(cls_other, 0x40), it2 = make_entity(cls_other, 0x40), it3 = make_entity(cls_other, 0x40);
		at<int32_t>(mem(it1) + 0x0C) = 1; at<float>(mem(it1) + 0x24) = 4.0f;
		at<int32_t>(mem(it2) + 0x0C) = 0; at<float>(mem(it2) + 0x24) = 9.0f;
		at<int32_t>(mem(it3) + 0x0C) = 1; at<float>(mem(it3) + 0x24) = 2.5f;
		at<uint32_t>(mem(sm) + 0) = (uint32_t)make_list({ make_list({ it1, it2 }), make_list({ it3 }) });
		at<uint32_t>(sti + 4) = (uint32_t)std_; at<uint32_t>(mem(sm) + 4) = (uint32_t)sti; at<uint32_t>(mem(sm) + 0x1C) = (uint32_t)it1;
		at<float>(std_ + 0x10) = 4.0f; at<float>(std_ + 0x18) = 0.5f;
		at<uint32_t>(mem(chcam) + 0x24) = (uint32_t)sm; at<int32_t>(mem(chcam) + 0xF0) = 0;
		auto ncalls = [&](int fn) { int n = 0; for (auto &c : g_cam_calls) n += c.fn == fn; return n; };
		auto last_call = [&](int fn, uint32_t self) -> const CamCall * { const CamCall *r = nullptr; for (auto &c : g_cam_calls) if (c.fn == fn && c.self == self) r = &c; return r; };
		auto q_near = [&](const float *a, const float *b) { const float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; return fabsf(fabsf(d) - 1.0f) < 1e-4f; };
		auto sbh_key = [&](const SbhCall &c) { uint32_t k; memcpy(&k, &c.a[0], 4); return k; };
		auto keys_of = [&](uintptr_t list_at) { return list_items(at<uint32_t>(list_at)); };

		printf("  -- gameplay camera field of view (build_now)\n");
		log_mark();
		g_cam_calls.clear();
		set_slider("Field of view##camfov", 1.25f);
		tick("Gameplay camera field of view");
		CHECK(log_has("Gameplay camera FOV: x1.25 (on)."), "FOV box: logged 'Gameplay camera FOV: x1.25 (on).'");
		update();
		CHECK(g_cam_calls.size() == 1 && g_cam_calls[0].fn == 2 && g_cam_calls[0].self == (uint32_t)cc && approx(g_cam_calls[0].a[0], 75.0f) &&
			approx(at<float>(cc + 0x134), 75.0f), "after the update: SetFOVVertical(CameraCtrl, 60 x 1.25 = 75) once, nothing else (%d call(s))", (int)g_cam_calls.size());
		frame(1);
		g_cam_calls.clear();
		update();
		CHECK(g_cam_calls.size() == 2 && g_cam_calls[0].fn == 2 && approx(g_cam_calls[0].a[0], 60.0f) && g_cam_calls[1].fn == 2 && approx(g_cam_calls[1].a[0], 75.0f),
			"next update: the game's 60 put back BEFORE the update (no compounding), 75 again after it");
		at<int32_t>(mem(cut) + 4) = 1; frame(1);
		g_cam_calls.clear();
		update();
		CHECK(g_cam_calls.size() == 1 && approx(g_cam_calls[0].a[0], 60.0f) && approx(at<float>(cc + 0x134), 60.0f), "finisher camera active (type 5): only the put-back, no FOV write");
		tick("also during finisher shots");
		g_cam_calls.clear();
		update();
		CHECK(g_cam_calls.size() == 1 && approx(g_cam_calls[0].a[0], 75.0f), "'also during finisher shots': 75 during the finisher camera too");
		untick("also during finisher shots");
		at<int32_t>(mem(cut) + 4) = 0;
		untick("Gameplay camera field of view");
		g_cam_calls.clear();
		update();
		frame(1);
		CHECK(g_cam_calls.size() == 1 && approx(g_cam_calls[0].a[0], 60.0f) && approx(at<float>(cc + 0x134), 60.0f), "box off: the last value put back once, then nothing");
		g_cam_calls.clear(); update(); frame(1);
		CHECK(g_cam_calls.empty(), "box off: the hook writes nothing any more");

		printf("  -- camera shake / recoil / low-health roll off (build_now)\n");
		at<int32_t>(mem(mods[0]) + 4) = 1; at<int32_t>(mem(mods[1]) + 4) = 1; at<int32_t>(mem(mods[2]) + 4) = 1;
		log_mark();
		tick("No camera shake");
		CHECK(at<int32_t>(mem(mods[0]) + 4) == 0 && at<int32_t>(mem(mods[1]) + 4) == 1 && at<int32_t>(mem(mods[2]) + 4) == 1,
			"no camera shake: SinusShake m_tisactive (modifier 0, members +0x04) 1 -> 0; low-health roll and recoil untouched");
		at<int32_t>(mem(mods[0]) + 4) = 1; frame(1);
		CHECK(at<int32_t>(mem(mods[0]) + 4) == 0, "a new shake: cleared again in the next frame");
		tick("No hit recoil (tilt and zoom kick)");
		CHECK(at<int32_t>(mem(mods[2]) + 4) == 0 && at<int32_t>(mem(mods[1]) + 4) == 1, "no hit recoil: modifier 2 cleared");
		tick("No low-health camera roll");
		CHECK(at<int32_t>(mem(mods[1]) + 4) == 0, "no low-health roll: modifier 1 (HealthEffect) cleared");
		untick("No low-health camera roll");
		CHECK(at<int32_t>(mem(mods[1]) + 4) == 1 && log_has("Camera effects: shake off, recoil off, low-health roll on (roll switched back on for the game)."),
			"roll box off: the saved 1 written back (logged)");
		untick("No camera shake"); untick("No hit recoil (tilt and zoom kick)");
		at<int32_t>(mem(mods[0]) + 4) = 1; frame(1);
		CHECK(at<int32_t>(mem(mods[0]) + 4) == 1 && log_has("Camera effects: shake on, recoil on, low-health roll on."), "boxes off: the game's shake runs again");
		at<int32_t>(mem(mods[0]) + 4) = 0; at<int32_t>(mem(mods[2]) + 4) = 0;

		printf("  -- no finisher / counter camera shots (experimental)\n");
		log_mark();
		tick("No finisher / counter camera shots (experimental)");
		CHECK(at<int32_t>(mem(cut) + 0x50) == 1 && log_has("Finisher camera: off (flag held on 1 camera(s))."), "cut camera _tdebugforceinvalid (members +0x50) = 1 (logged)");
		at<int32_t>(mem(cut) + 0x50) = 0; frame(1);
		CHECK(at<int32_t>(mem(cut) + 0x50) == 1, "the game's Reset cleared it: held again in the next frame");
		at<int32_t>(mem(cut) + 4) = 1; frame(1); at<int32_t>(mem(cut) + 4) = 0; frame(1);
		CHECK(log_has("Finisher camera: a shot started anyway (1); please send logs."), "a cut that became active anyway is counted and logged");
		at<int32_t>(mem(projlib) + 0xAC) = 3; at<int32_t>(mem(cut) + 0x50) = 0; frame(1); draw("", "", true);
		CHECK(at<int32_t>(mem(cut) + 0x50) == 0 && drew("(co-op: the punish-cam locks players; not touched)"), "co-op: nothing written, the panel says why");
		at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
		CHECK(at<int32_t>(mem(cut) + 0x50) == 1, "single player again: held");
		untick("No finisher / counter camera shots (experimental)");
		CHECK(at<int32_t>(mem(cut) + 0x50) == 0 && log_has("Finisher camera: back (flag cleared on 1 camera(s))."), "box off: 0 written once (logged)");
		at<int32_t>(mem(cut) + 0x50) = 1; frame(1);
		CHECK(at<int32_t>(mem(cut) + 0x50) == 1, "box off: a value the game sets is left alone");
		at<int32_t>(mem(cut) + 0x50) = 0;

		printf("  -- gameplay camera distance (experimental)\n");
		log_mark();
		set_slider("Camera distance##camdist", 1.5f);
		tick("Gameplay camera distance (experimental)");
		CHECK(at<float>(mem(it1) + 0x24) == 6.0f && at<float>(mem(it2) + 0x24) == 9.0f && at<float>(mem(it3) + 0x24) == 3.75f && at<float>(std_ + 0x10) == 6.0f,
			"x1.5: database items with m_tdistance scaled (4 -> 6, 2.5 -> 3.75), the item without it left at 9; the running state's nDistance = 6");
		CHECK(log_has("Gameplay camera distance: x1.50 (2 database entries on 1 camera(s))."), "logged");
		set_slider("Camera distance##camdist", 2.0f); draw("", "", true); frame(1);
		CHECK(at<float>(mem(it1) + 0x24) == 6.0f, "slider moved: applied only after 0.3 s (debounce)");
		Sleep(350); frame(1);
		CHECK(at<float>(mem(it1) + 0x24) == 8.0f && at<float>(mem(it3) + 0x24) == 5.0f, "x2.0: computed from the game's own value (4 -> 8, 2.5 -> 5), no compounding");
		at<float>(mem(it3) + 0x24) = 7.0f; // the game changes one item meanwhile
		untick("Gameplay camera distance (experimental)");
		CHECK(at<float>(mem(it1) + 0x24) == 4.0f && at<float>(mem(it3) + 0x24) == 7.0f && at<float>(std_ + 0x10) == 4.0f &&
			log_has("Gameplay camera distance: off (1 entries restored)."), "off: our values put back (8 -> 4), the item the game changed left at 7; state 4 (logged)");
		at<float>(mem(it3) + 0x24) = 2.5f;

		printf("  -- photo mode (experimental)\n");
		log_mark();
		draw("", "", true);
		CHECK(drew("(Photo mode: start) (disabled)") && drew("(hotkey Ctrl+P)"), "photo mode button greyed out until 'Allow photo mode' is ticked; hotkey Ctrl+P");
		set_key(VK_CONTROL, 1); set_key('P', 1); frame(1); set_key('P', 0); set_key(VK_CONTROL, 0); frame(1);
		CHECK(log_has("Hotkey Ctrl+P: Photo mode start.") && log_has("Photo mode: refused (tick 'Allow photo mode' first)."), "Ctrl+P without the allow box: refused (logged)");
		tick("Allow photo mode (experimental)");
		at<int32_t>(mem(projlib) + 0xAC) = 3; draw("Photo mode: start", "", true); frame(1); at<int32_t>(mem(projlib) + 0xAC) = 1;
		CHECK(log_has("Photo mode: refused (co-op (two viewports, the game keeps normal speed))."), "co-op: refused");
		at<int32_t>(mscm + 0x40) = 1; draw("Photo mode: start", "", true); frame(1); at<int32_t>(mscm + 0x40) = 0; frame(1);
		CHECK(log_has("Photo mode: refused (a level is loading)."), "loading: refused");
		tick("Hide the player character##photo");
		log_mark();
		tick("P3 cam_photo_check: HUD, subtitle and lock state while photo mode is on (1 line/s, 60 lines)##probe2");
		sbh_calls.clear(); g_cam_calls.clear();
		draw("Photo mode: start", "", true); frame(1);
		CHECK(sbh_calls.empty() && g_cam_calls.empty(), "start pressed: queued in 'present', nothing sent or written before the update");
		update();
		{
			std::vector<SbhCall> mine;
			for (auto &c : sbh_calls) if (c.self == (uint32_t)pm) mine.push_back(c);
			CHECK(mine.size() == 3 && mine[0].hash == 0xA53FE057 && mine[1].hash == 0xA9F831B5 && mine[2].hash == 0xAF8B205A && sbh_key(mine[0]) == (uint32_t)plib &&
				sbh_key(mine[1]) == (uint32_t)plib && sbh_key(mine[2]) == (uint32_t)plib,
				"after the update: PlayerManager lock_all_players, disable_HUDs, disable_subs, each with the key = the PlayerLib entity (%d calls)", (int)mine.size());
		}
		CHECK(keys_of(mem(pctrl) + 0x9C) == std::vector<uintptr_t>{ plib } && keys_of(mem(pm) + 0x1C) == std::vector<uintptr_t>{ plib } &&
			keys_of(mem(pm) + 0x20) == std::vector<uintptr_t>{ plib }, "the game's lists hold the add-on's key (player lock, HUD, subtitles)");
		{
			const CamCall *p = last_call(0, (uint32_t)cc), *o = last_call(1, (uint32_t)cc), *f = last_call(2, (uint32_t)cc);
			CHECK(p && o && f && approx(p->a[0], 2.0f) && approx(p->a[1], 3.0f) && approx(p->a[2], -8.0f) && p->a[3] == 1.0f && q_near(o->a, gq) && approx(f->a[0], 60.0f),
				"photo camera starts at the game's pose: SetWorldPos (2, 3, -8, w kept), SetWorldOrient = the game's quaternion (rows -> 0x41F602 inverse), FOV 60");
			CHECK(ncalls(4) == 3 && at<uint8_t>(ror + 0x55) == 0 && at<uint8_t>(visual + 0x55) == 0 && at<uint8_t>(headch + 0x55) == 0,
				"hide the player: Node::SetVisible(0) on CharacterRoot, its visual and its head character");
		}
		frame(1);
		CHECK(log_has("Probe cam_photo_check: started (") && log_has("Photo mode: ON (camera 0x") && log_has(" at 2.00 3.00 -8.00, yaw 17.2, pitch -5.7, FOV 60.0; player locked, HUD hidden, subtitles hidden).") &&
			log_has("Photo mode: 1 character(s) hidden."), "logged: Photo mode: ON (... player locked, HUD hidden, subtitles hidden), 1 character hidden");
		frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.0f, "'Freeze the game while in photo mode' (default on): the game is frozen");
		{ // build 8 (review B1): the per-frame hide path touches a node only while its entity is still in the active list
			const uintptr_t act_list = at<uint32_t>(mem(charlib) + 0x18);
			std::vector<uintptr_t> rest;
			for (uintptr_t e : list_items(act_list)) if (e != ror) rest.push_back(e);
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(rest);
			at<uint8_t>(ror + 0x55) = 1; at<uint8_t>(visual + 0x55) = 1; at<uint8_t>(headch + 0x55) = 1; // the game made them visible again
			g_cam_calls.clear();
			update();
			const int hid = ncalls(4);
			const uint8_t vis_while_out = at<uint8_t>(ror + 0x55);
			at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)act_list;
			frame(1);
			g_cam_calls.clear();
			update();
			CHECK(hid == 0 && vis_while_out == 1 && ncalls(4) == 3 && at<uint8_t>(ror + 0x55) == 0,
				"build 8 (B1): hero out of the active list for one update: no SetVisible call (%d) on its saved nodes; back in the list: hidden again (%d calls, want 3)", hid, ncalls(4));
			frame(1);
		}
		// teleport while photo mode is on; R8 does not count the add-on's key
		log_mark();
		set_key(VK_CONTROL, 1); set_key(VK_F9, 1); frame(1); set_key(VK_F9, 0); set_key(VK_CONTROL, 0); frame(1);
		CHECK(log_has("Teleport refused: Photo mode is on (turn it off first)."), "teleport hotkey while photo mode is on: refused 'Photo mode is on (turn it off first)'");
		// input: the game's own mouse delta (locked to the centre: +0x14 = 100 px, previous 0) -> yaw + 0.25 rad at 2.5 mrad/px
		at<int32_t>(mouse + 0x14) = 100; at<int32_t>(mouse + 0x18) = 0; at<int32_t>(mouse + 0x1C) = 0; at<int32_t>(mouse + 0x20) = 0;
		frame(1);
		at<int32_t>(mouse + 0x14) = 0;
		g_cam_calls.clear(); update();
		{
			float want[4];
			cam::mat_to_quat(cam::basis(0.55f, -0.1f, 0.0f), want);
			const CamCall *o = last_call(1, (uint32_t)cc);
			CHECK(o && q_near(o->a, want) && g_cam_calls[0].fn == 0 && approx(g_cam_calls[0].a[0], 2.0f), "mouse 100 px: yaw 0.30 -> 0.55 rad (game pose put back first)");
		}
		set_key('W', 1); frame(1); set_key('W', 0); frame(1);
		g_cam_calls.clear(); update();
		{
			const cam::V3 fw = cam::fwd(0.55f, -0.1f);
			const CamCall *p = last_call(0, (uint32_t)cc);
			CHECK(p && approx(p->a[0], 2.0f + 0.15f * fw.x) && approx(p->a[1], 3.0f + 0.15f * fw.y) && approx(p->a[2], -8.0f + 0.15f * fw.z),
				"W for one frame (dt 0.05 s, 3 m/s): 0.15 m along the view");
		}
		set_key(VK_OEM_PLUS, 1); frame(1); set_key(VK_OEM_PLUS, 0); frame(1);
		set_pad(1, 0, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f); frame(1); set_pad(0, 0, 0, 0, 0, 0, 0, 0);
		g_cam_calls.clear(); update();
		{
			float want[4];
			cam::mat_to_quat(cam::basis(0.6f, -0.1f, 0.0f), want);
			const CamCall *o = last_call(1, (uint32_t)cc), *f = last_call(2, (uint32_t)cc);
			CHECK(f && approx(f->a[0], 59.0f) && o && q_near(o->a, want), "'+' once: field of view 60 -> 59; right stick 0.5 for one frame: yaw + 0.05 rad (2 rad/s)");
		}
		set_key(VK_BACK, 1); frame(1); set_key(VK_BACK, 0); frame(1);
		g_cam_calls.clear(); update();
		{
			const CamCall *p = last_call(0, (uint32_t)cc), *o = last_call(1, (uint32_t)cc), *f = last_call(2, (uint32_t)cc);
			CHECK(p && o && f && approx(p->a[0], 2.0f) && approx(p->a[2], -8.0f) && q_near(o->a, gq) && approx(f->a[0], 60.0f), "Backspace: back to the start pose");
		}
		open_overlay(nullptr, true, 0);
		at<int32_t>(mouse + 0x14) = 300; frame(1); at<int32_t>(mouse + 0x14) = 0;
		open_overlay(nullptr, false, 0);
		frame(1); Sleep(350); // hotkeys are held back for 300 ms from the first frame after the overlay closes
		g_cam_calls.clear(); update();
		{
			const CamCall *o = last_call(1, (uint32_t)cc);
			CHECK(o && q_near(o->a, gq), "overlay open: the mouse does not move the photo camera");
		}
		frame(1);
		// P3 wrote its first line
		{
			WIN32_FIND_DATAA fd;
			HANDLE h = FindFirstFileA("watchmen_menu_reports\\probes\\cam_photo_check_*.log", &fd);
			std::string t;
			if (h != INVALID_HANDLE_VALUE) { const std::vector<uint8_t> d = read_file((std::string("watchmen_menu_reports\\probes\\") + fd.cFileName).c_str()); t.assign(d.begin(), d.end()); FindClose(h); }
			char want[96];
			snprintf(want, sizeof(want), "key=%08X hud_requesters=1(ours 1) sub_requesters=1(ours 1)", (unsigned)plib);
			CHECK(t.find("# Watchmen Menu 0.2.0 probe cam_photo_check - read only") == 0 && t.find(want) != std::string::npos &&
				t.find("(ours)") != std::string::npos && t.find("tutorial=") != std::string::npos, "probe P3 file: header, HUD / subtitle requesters with our key, the lock list, the tutorial node");
		}
		untick("P3 cam_photo_check: HUD, subtitle and lock state while photo mode is on (1 line/s, 60 lines)##probe2");
		CHECK(log_has("Probe cam_photo_check: finished, "), "probe P3: started / finished logged");
		// stop with the hotkey
		sbh_calls.clear(); g_cam_calls.clear(); log_mark();
		set_key(VK_CONTROL, 1); set_key('P', 1); frame(1); set_key('P', 0); set_key(VK_CONTROL, 0);
		update();
		{
			std::vector<SbhCall> mine;
			for (auto &c : sbh_calls) if (c.self == (uint32_t)pm) mine.push_back(c);
			CHECK(mine.size() == 3 && mine[0].hash == 0x065DA340 && mine[1].hash == 0x002EB2AF && mine[2].hash == 0x5C142FD8 && sbh_key(mine[0]) == (uint32_t)plib &&
				sbh_key(mine[2]) == (uint32_t)plib, "stop: enable_subs, enable_HUDs, unlock_all_players with the same key, in reverse order (%d calls)", (int)mine.size());
		}
		CHECK(keys_of(mem(pctrl) + 0x9C).empty() && keys_of(mem(pm) + 0x1C).empty() && keys_of(mem(pm) + 0x20).empty(), "the add-on's key is out of all three lists");
		CHECK(at<uint8_t>(ror + 0x55) == 1 && at<uint8_t>(visual + 0x55) == 1 && at<uint8_t>(headch + 0x55) == 1 && ncalls(4) == 3, "the three nodes visible again");
		CHECK(ncalls(0) == 1 && ncalls(1) == 1 && ncalls(2) == 1 && g_cam_calls[0].fn == 0 && approx(g_cam_calls[0].a[0], 2.0f) && approx(at<float>(cc + 0x134), 60.0f),
			"stop frame: the game's pose put back before the update, no photo write after it");
		frame(1);
		CHECK(log_has("Photo mode: OFF (player unlocked, HUD back, subtitles back, view back to the game camera)."), "logged: Photo mode: OFF (...)");
		frame(1);
		CHECK(at<float>(scene + 0x2E0) == 1.0f, "the freeze photo mode set is gone");
		g_cam_calls.clear(); update(); frame(1);
		CHECK(g_cam_calls.empty(), "after photo mode: the hook writes nothing");
		// R8: only the add-on's key in the lock list -> not 'held by a cutscene'; a second key -> held
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ plib });
		sbh_calls.clear(); log_mark();
		set_key(VK_CONTROL, 1); set_key(VK_F9, 1); frame(1); set_key(VK_F9, 0); set_key(VK_CONTROL, 0); update(); frame(1);
		CHECK(!log_has("Teleport refused") && log_has("Teleport: Rorschach to slot 1"), "R8: the add-on's own key alone does not count as a cutscene lock (teleport goes ahead)");
		const uintptr_t other_key = make_entity(cls_other, 0x10);
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({ plib, other_key });
		log_mark();
		set_key(VK_CONTROL, 1); set_key(VK_F9, 1); frame(1); set_key(VK_F9, 0); set_key(VK_CONTROL, 0); update(); frame(1);
		CHECK(log_has("Teleport refused: a cutscene or scripted sequence holds the player."), "R8: another key besides ours: held");
		at<uint32_t>(mem(pctrl) + 0x9C) = (uint32_t)make_list({});
		at<float>(ror + 0x88) = 1.0f; at<float>(ror + 0x8C) = 0.0f; at<float>(ror + 0x90) = 2.0f;

		printf("  -- first person (experimental)\n");
		at<float>(ror + 0x88) = 1.0f; at<float>(ror + 0x8C) = 0.0f; at<float>(ror + 0x90) = 2.0f; at<float>(mem(ror) + 0x58) = 0.0f;
		g_ct_bone_on = true;
		at<float>(std_ + 0x18) = 0.0f; // 0.2.0-preview19: follow the game camera is the only mode: the view heading is the exploration camera's nYaw
		tick("Allow first person (experimental)");
		sbh_calls.clear(); g_cam_calls.clear(); log_mark();
		draw("First person: on", "", true); frame(1); update(); frame(1);
		{
			const SbhCall *b = nullptr;
			for (auto &c : sbh_calls) if (c.hash == 0xDA5B4F17) { b = &c; break; }
			uint32_t bone = 1;
			if (b) memcpy(&bone, &b->a[3], 4);
			CHECK(b && b->self == (uint32_t)visual && b->a[0] == 0.0f && b->a[1] == 0.0f && b->a[2] == 0.0f && bone == 0,
				"head point: SendByHash(CharacterVisual, command_get_bone_worldpos_controlled 0xDA5B4F17, {ret[3], bone 0 = HEAD})");
			const CamCall *p = last_call(0, (uint32_t)cc), *o = last_call(1, (uint32_t)cc), *f = last_call(2, (uint32_t)cc), *n = last_call(3, (uint32_t)cc);
			const float id[4] = { 0, 0, 0, 1 };
			CHECK(p && approx(p->a[0], 1.0f) && approx(p->a[1], 1.56f) && approx(p->a[2], 2.10f) && o && q_near(o->a, id) && f && approx(f->a[0], 60.0f) && n &&
				approx(n->a[0], 0.2f), "eye = head (1, 1.5, 2) + 0.06 up + 0.10 along the facing (heading 0 = +Z); level view, FOV 60, near clip 0.20");
			CHECK(at<uint8_t>(headch + 0x55) == 0 && at<uint8_t>(ror + 0x55) == 1, "own head character hidden (render-only flag), the body stays");
		}
		CHECK(log_has("First person: ON (Rorschach, head bone answered, eye +0.06 up +0.10 forward, FOV 60, near 0.20)."), "logged: First person: ON (...)");
		at<int32_t>(mem(phys_r) + 4) = 3;
		g_cam_calls.clear(); update(); frame(1);
		CHECK(ncalls(0) == 1 && approx(g_cam_calls[0].a[1], 3.0f) && at<uint8_t>(headch + 0x55) == 1, "physics state 3 (paired move): only the put-back, head visible again");
		update(); frame(1); update(); frame(1);
		CHECK(log_has("First person: the game has the camera (paired move / climb).") && count_in_log("First person: the game has the camera") == 1, "hand-back logged once");
		at<int32_t>(mem(phys_r) + 4) = 0;
		g_cam_calls.clear(); update(); frame(1);
		CHECK(ncalls(0) == 0, "clear again: no write for 0.3 s (hysteresis)");
		Sleep(350);
		g_cam_calls.clear(); update(); frame(1);
		CHECK(ncalls(0) == 1 && log_has("First person: back."), "after 0.3 s clear: first person writes again (logged 'back')");
		const uintptr_t other_cam = make_entity(cls_other, 0x200), hv2 = heap(8);
		at<uint32_t>(hv2) = (uint32_t)other_cam; at<uint32_t>(scene + 0x294) = (uint32_t)hv2;
		update(); frame(1); g_cam_calls.clear(); update(); frame(1);
		CHECK(log_has("First person: the game has the camera (cutscene camera).") && ncalls(0) == 0, "the view camera is not the hero's CameraCtrl (cutscene): no write");
		at<uint32_t>(scene + 0x294) = (uint32_t)hv;
		update(); frame(1); Sleep(350); update(); frame(1);
		// 0.2.0-preview19: follow the game camera is the only mode (the look-freely steering checks went with mode 1)
		tick("P4 cam_move_basis: movement basis while first person is on (600 lines)##probe3");
		at<float>(std_ + 0x18) = 0.3f;
		update(); frame(1); update(); frame(1);
		untick("P4 cam_move_basis: movement basis while first person is on (600 lines)##probe3");
		{
			WIN32_FIND_DATAA fd;
			HANDLE h = FindFirstFileA("watchmen_menu_reports\\probes\\cam_move_basis_*.log", &fd);
			std::string t;
			if (h != INVALID_HANDLE_VALUE) { const std::vector<uint8_t> d = read_file((std::string("watchmen_menu_reports\\probes\\") + fd.cFileName).c_str()); t.assign(d.begin(), d.end()); FindClose(h); }
			CHECK(t.find("mode=2 steer=0 steered=0") != std::string::npos && t.find("nyaw=") != std::string::npos &&
				log_has("Probe cam_move_basis: finished, "), "probe P4 file: mode 2 (the only mode), no steering without the raw mouse, nYaw; finished when unticked");
		}
		// build 11: follow the game camera: view heading = the exploration camera's nYaw (build 16: no pi); the add-on never writes nYaw in this mode
		at<float>(std_ + 0x18) = 1.0f;
		g_cam_calls.clear(); update(); frame(1); update(); frame(1);
		{
			float q[4];
			cam::mat_to_quat(cam::basis(1.0f, 0.0f, 0.0f), q);
			const CamCall *o = last_call(1, (uint32_t)cc);
			CHECK(o && q_near(o->a, q) && approx(at<float>(std_ + 0x18), 1.0f), "mode 2: view heading 1.0 from nYaw = 1.0 (build 16: no pi); nYaw left as the game wrote it");
			at<float>(std_ + 0x18) = -0.5f;
			g_cam_calls.clear(); update(); frame(1);
			cam::mat_to_quat(cam::basis(-0.5f, 0.0f, 0.0f), q);
			o = last_call(1, (uint32_t)cc);
			CHECK(o && q_near(o->a, q), "the game turns its camera (nYaw = -0.5): the view follows in the same frame");
		}
		g_cam_calls.clear(); log_mark();
		draw("First person: off", "", true); frame(1); update(); frame(1);
		CHECK(log_has("First person: OFF.") && at<uint8_t>(headch + 0x55) == 1, "first person off: logged, head visible");
		g_ct_bone_on = false;
		g_cam_calls.clear(); log_mark();
		draw("First person: on", "", true); frame(1); update(); frame(1);
		{
			const CamCall *p = last_call(0, (uint32_t)cc);
			CHECK(p && approx(p->a[1], 1.66f) && log_has("First person: head bone not answered (SendByHash 0xDA5B4F17 = 0); using the root + 1.60 m."),
				"head bone not answered: eye at the root + 1.60 m (+0.06), logged");
		}
		draw("First person: off", "", true); frame(1); update(); frame(1);
		g_ct_bone_on = true;
		untick("Allow first person (experimental)");
		untick("Allow photo mode (experimental)");
		untick("Hide the player character##photo");
		update(); frame(2);

		printf("  -- probes P1 / P2 / P5: read only (no byte of the fake game objects changes), files, Send logs\n");
		Snap sn;
		snap_add(sn, cc, 0x200); snap_add(sn, mem(cc), 0x100);
		for (uintptr_t c : cams) snap_add(sn, mem(c), 0x100);
		snap_add(sn, mem(chcam), 0x200);
		for (uintptr_t m : mods) snap_add(sn, mem(m), 0x40);
		snap_add(sn, mem(pctrl), 0x100); snap_add(sn, mem(pm), 0x40); snap_add(sn, mem(plib), 0x40); snap_add(sn, mouse, 0x40);
		snap_add(sn, visual, 0x100); snap_add(sn, headch, 0x60); snap_add(sn, ror, 0x100); snap_add(sn, mem(sm), 0x40); snap_add(sn, std_, 0x40);
		snap_add(sn, mem(it1), 0x40); snap_add(sn, mem(it3), 0x40); snap_add(sn, scene, 0x400);
		log_mark();
		tick("P1 cam_frame: camera objects and writers (300 frames, pre and post)##probe0");
		tick("P2 cam_fp_head: eye point / head bone of both heroes (120 frames)##probe1");
		tick("P5 cam_cut_events: finisher cuts, slow motion, shake flags (on every change, until switched off)##probe4");
		for (int i = 0; i < 305; ++i)
		{
			if (i == 10) at<int32_t>(mem(cut) + 4) = 1;
			if (i == 12) at<int32_t>(mem(cut) + 4) = 0;
			update(); frame(1);
		}
		untick("P5 cam_cut_events: finisher cuts, slow motion, shake flags (on every change, until switched off)##probe4");
		CHECK(log_has("Probe cam_frame: started (") && log_has("Probe cam_frame: finished, 600 lines, file ") && log_has("Probe cam_fp_head: finished, 120 lines, file ") &&
			log_has("Probe cam_cut_events: finished, 3 lines, file "), "P1 stops after 300 frames (600 lines: pre + post), P2 after 120, P5 when unticked (3 changes)");
		at<int32_t>(mem(cut) + 4) = 0;
		for (size_t k = 0; k < sn.r.size(); ++k)
			if (memcmp(reinterpret_cast<void *>(sn.r[k].first), sn.r[k].second.data(), sn.r[k].second.size()))
				printf("  (snapshot region %u at 0x%08X changed)\n", (unsigned)k, (unsigned)sn.r[k].first);
		CHECK(snap_diff(sn) == 0, "probes: no byte of the fake camera / player / database objects changed (read only)");
		{
			auto probe_text = [&](const char *pat) {
				WIN32_FIND_DATAA fd;
				std::string t;
				HANDLE h = FindFirstFileA((std::string("watchmen_menu_reports\\probes\\") + pat).c_str(), &fd);
				if (h != INVALID_HANDLE_VALUE) { const std::vector<uint8_t> d = read_file((std::string("watchmen_menu_reports\\probes\\") + fd.cFileName).c_str()); t.assign(d.begin(), d.end()); FindClose(h); }
				return t;
			};
			const std::string p1 = probe_text("cam_frame_*.log"), p2 = probe_text("cam_fp_head_*.log"), p5 = probe_text("cam_cut_events_*.log");
			char ccx[16];
			snprintf(ccx, sizeof(ccx), "cc=%08X", (unsigned)cc);
			CHECK(p1.find("# Watchmen Menu 0.2.0 probe cam_frame - read only") == 0 && p1.find("\nphase=pre f=") != std::string::npos &&
				p1.find("\nphase=post f=") != std::string::npos && p1.find(ccx) != std::string::npos && p1.find("isview=1") != std::string::npos &&
				p1.find("cd_fov=60.0000") != std::string::npos && p1.find("run_mode=0") != std::string::npos && p1.find("mouse=") != std::string::npos,
				"P1 file: header, pre / post lines, the CameraCtrl (is the view), camera data, character camera, mouse");
			CHECK(p2.find("head=1:1.0000,1.5000,2.0000(dy 1.5000)") != std::string::npos && p2.find("headchar=") != std::string::npos,
				"P2 file: head bone answer and its height above the root, head character pointer");
			CHECK(p5.find("active=1") != std::string::npos && p5.find("force_invalid=0") != std::string::npos, "P5 file: the cut camera becoming active and inactive");
		}
		// Send logs copies this session's probe files into <report>\probes
		{
			const int n0 = count_reports();
			draw("Send logs (make a report folder)", "", true); frame(1);
			bool done = false;
			for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); frame(1); draw("", "", true); done = drew("Report saved") && !drew("(working...)"); }
			const std::string rf = newest_report();
			WIN32_FIND_DATAA fd;
			HANDLE h = FindFirstFileA(("watchmen_menu_reports\\" + rf + "\\probes\\cam_frame_*.log").c_str(), &fd);
			const bool have = h != INVALID_HANDLE_VALUE;
			if (have) FindClose(h);
			const std::string t = report_file(rf, "REPORT.txt");
			CHECK(done && count_reports() == n0 + 1 && have && t.find("Probe files of this session (copied into probes\\): 5") != std::string::npos &&
				t.find("copied   probes\\cam_frame_") != std::string::npos && t.find("Camera: features ok;") != std::string::npos,
				"Send logs: the 5 probe files of this session copied into <report>\\probes and listed in REPORT.txt, camera state line");
		}

		printf("  -- 'Switch everything off' with every camera option on\n");
		at<int32_t>(mem(mods[1]) + 4) = 1;
		set_slider("Field of view##camfov", 1.3f); set_slider("Camera distance##camdist", 1.5f);
		tick("Gameplay camera field of view|No camera shake|No hit recoil (tilt and zoom kick)|No low-health camera roll|Gameplay camera distance (experimental)|"
			"No finisher / counter camera shots (experimental)|Allow photo mode (experimental)|Allow first person (experimental)");
		draw("Photo mode: start", "", true); frame(1); update(); frame(1);
		CHECK(keys_of(mem(pctrl) + 0x9C) == std::vector<uintptr_t>{ plib } && at<int32_t>(mem(cut) + 0x50) == 1 && at<int32_t>(mem(mods[1]) + 4) == 0 &&
			at<float>(mem(it1) + 0x24) == 6.0f, "everything on: photo mode running (key in the lock list), cut flag 1, roll 0, distance x1.5");
		log_mark();
		draw("Switch everything off", "", true); frame(1); update(); frame(1); frame(1);
		draw("", "", true);
		CHECK(keys_of(mem(pctrl) + 0x9C).empty() && keys_of(mem(pm) + 0x1C).empty() && keys_of(mem(pm) + 0x20).empty() && at<int32_t>(mem(cut) + 0x50) == 0 &&
			at<int32_t>(mem(mods[1]) + 4) == 1 && at<float>(mem(it1) + 0x24) == 4.0f && at<float>(scene + 0x2E0) == 1.0f,
			"Switch everything off: photo mode stopped (key out of all lists), cut flag 0, roll 1, distance back, freeze gone");
		CHECK(drew("[ ] Gameplay camera field of view") && drew("[ ] No camera shake") && drew("[ ] Allow photo mode (experimental)") &&
			drew("[ ] Allow first person (experimental)") && drew("[ ] Gameplay camera distance (experimental)") &&
			log_has("Camera: every camera option off") && log_has("Photo mode: OFF (player unlocked"), "every camera box unticked (logged)");
		g_cam_calls.clear(); update(); frame(1); update(); frame(1);
		CHECK(g_cam_calls.empty(), "after the switch-off: no camera write");

		// back to the state the later tests expect
		fk_sbh_profile = nullptr;
		g_upd_fn = nullptr;
		at<uint32_t>(scene + 0x294) = 0;
		at<uint32_t>(mem(pctrl) + 0x38) = 0;
		at<uint32_t>(mem(ror) + 0x24) = keep_vis;
		at<uint32_t>(mem(charlib) + 0x14) = keep_play; at<uint32_t>(mem(charlib) + 0x18) = keep_act;
		at<uint32_t>(0x00D91D04) = 0;
		at<float>(ror + 0x88) = 1.5f; at<float>(ror + 0x8C) = 2.5f; at<float>(ror + 0x90) = -3.0f;
		frame(2);
	}

	uintptr_t ov_thunk_addr = 0; // 0.2.0-preview6 overlays group: the engine-log thunk (unload / stale-patch tests below)
	printf("== 0.2.0-preview6 overlays group: world-to-screen, health bars, NPC info, damage numbers, statistics, engine log, probes\n");
	{
		auto ov_items_fn = (int (*)(char *, int))GetProcAddress(addon, "wm_test_ov_items");
		auto log_thunk_fn = (uintptr_t (*)())GetProcAddress(addon, "wm_test_log_thunk");
		auto set_disp = (void (*)(float, float))GetProcAddress(stub, "Stub_SetDisplay");
		auto draw_closed = (int (*)(uint32_t))GetProcAddress(stub, "Stub_DrawClosed");
		auto has_osd = (bool (*)())GetProcAddress(stub, "Stub_HasOsd");
		auto dl_has = (bool (*)(const char *))GetProcAddress(stub, "Stub_DrawListHas");
		auto dl_text_fn = (void (*)(char *, int))GetProcAddress(stub, "Stub_DrawListText");
		CHECK(ov_items_fn && log_thunk_fn && set_disp && draw_closed && has_osd && dl_has && dl_text_fn, "overlay test controls found");
		static char itb[65536];
		auto items = [&]() { ov_items_fn(itb, sizeof(itb)); return std::string(itb); };
		auto count_of = [](const std::string &t, const char *s) { int n = 0; for (size_t p = t.find(s); p != std::string::npos; p = t.find(s, p + 1)) ++n; return n; };
		static char dlb[262144];
		auto dl_text = [&]() { dl_text_fn(dlb, sizeof(dlb)); return std::string(dlb); };
		const uint32_t ev_overlay = (uint32_t)reshade::addon_event::reshade_overlay;
		CHECK(log_text().find(", world overlays ok, statistics ok, engine log ok") != std::string::npos,
			"start-up check: the world-overlay, statistics and engine-log signatures match");
		ov_thunk_addr = log_thunk_fn();
		set_disp(1920.0f, 1080.0f);
		// members with room for +0x210 (stun) / +0x220 (LOD) that the NPC label reads
		for (uintptr_t e : { ror, nite, enemies[0], enemies[1], enemies[2], enemies[3], boss })
		{
			const uintptr_t nm = heap(0x400);
			memcpy(reinterpret_cast<void *>(nm), reinterpret_cast<void *>(mem(e)), 0x200);
			at<uint32_t>(e + 0x10) = (uint32_t)nm;
		}
		// ---- fake renderer: MasterRA at [0xE165AC], camera at (0, 1.5, -10) looking along +Z, fov 60, 16:9, 0.1 / 1000
		const uintptr_t M = heap(0x220), camnode = make_entity(cls_other, 0x40);
		float P[16], V[16], VP[16];
		ov::perspective_lh(60.0f, 16.0f / 9.0f, 0.1f, 1000.0f, P);
		ov::mat_identity(V); V[13] = -1.5f; V[14] = 10.0f;
		ov::mat_mul(V, P, VP);
		memcpy(reinterpret_cast<void *>(M + 0x140), P, 64); memcpy(reinterpret_cast<void *>(M + 0x180), V, 64); memcpy(reinterpret_cast<void *>(M + 0x1C0), VP, 64);
		at<float>(M + 0x60) = 0.0f; at<float>(M + 0x64) = 1.5f; at<float>(M + 0x68) = -10.0f;
		at<uint32_t>(M + 0x58) = (uint32_t)camnode; at<int32_t>(M + 0x200) = 0;
		at<uint32_t>(0x00E165AC) = (uint32_t)M; at<uint32_t>(0x00E165C8) = 1 | 0x1000000; at<int32_t>(0x00E144B8) = 0;
		at<uint32_t>(0x00E165C4) = (uint32_t)make_list({ camnode });
		// characters: positions, enabled bits, an AI eye on enemy 0 and on the partner
		const uintptr_t keep_brain_n = at<uint32_t>(mem(nite) + 0x0C), brain_n2 = heap(0x200), brain_e0 = heap(0x200);
		at<int32_t>(brain_n2 + 0x8C) = 0; at<float>(brain_n2 + 0x10C) = 3.0f; at<float>(brain_n2 + 0x110) = 4.1f; at<float>(brain_n2 + 0x114) = -4.0f;
		at<uint32_t>(mem(nite) + 0x0C) = (uint32_t)brain_n2;
		at<float>(brain_e0 + 0x10C) = 0.0f; at<float>(brain_e0 + 0x110) = 1.6f; at<float>(brain_e0 + 0x114) = 0.0f;
		at<uint32_t>(mem(enemies[0]) + 0x0C) = (uint32_t)brain_e0;
		auto place = [&](uintptr_t e, float x, float y, float z) { at<float>(e + 0x88) = x; at<float>(e + 0x8C) = y; at<float>(e + 0x90) = z; at<uint8_t>(e + 0x40) |= 1; };
		place(ror, 1.5f, 2.5f, -3.0f); place(nite, 3.0f, 2.5f, -4.0f); place(enemies[0], 0, 0, 0); place(enemies[1], 40.0f, 0, 0); place(enemies[2], -2.0f, 0, 5.0f);
		place(enemies[3], 2.0f, 0, 2.0f); place(boss, 0, 0, 20.0f);
		for (uintptr_t e : enemies) hp(e) = 200.0f, at<int32_t>(mem(e) + 0x198) = 0, at<int32_t>(mem(e) + 0x6C) = 0, at<float>(mem(e) + 0x1C8) = 1.0f,
			at<int32_t>(mem(e) + 0x16C) = 0;
		hp(boss) = 1000.0f; hp(ror) = 60.0f; hp(nite) = 90.0f;
		mind(enemies[0]) = 1; mind(enemies[3]) = 0;
		at<int32_t>(mem(charlib) + 0x28) = 0;
		at<uint32_t>(mem(charlib) + 0x18) = (uint32_t)make_list(active);
		frame(1);

		printf("  -- health bars\n");
		log_mark();
		tick("Health bars over characters");
		std::string it = items();
		CHECK(count_of(it, "bar ") == 5 && it.find("bar 0.0000 0.0779 10.000 frac 1.000") != std::string::npos && log_has("World overlays: camera ok (fov 60.0 deg, aspect 1.778, near 0.10, far 1000).") &&
			log_has("World overlays: health bars ON."), "5 bars (partner, three enemies on screen, the boss; you and the off-screen enemy not); enemy 0 at the AI eye + 0.35 m: "
			"ndc (0, 0.0779) depth 10; camera ok logged");
		CHECK(it.find("bar 0.4871 0.8516 6.000") != std::string::npos && it.find("bar 0.0000 0.0375 30.000") == 0,
			"the partner's bar at his AI eye (ndc 0.487, 0.852, depth 6); far first (the boss at 30 m is the first item)");
		hp(enemies[2]) = 40.0f;
		frame(1); draw("", "", true);
		CHECK(dl_has("FF3C3CF0") && dl_has("FF46DC46") && dl_has("fill 935.0 492.1 985.0 498.9 A0000000"),
			"drawn into the background list while the menu is open: a red bar (20 %%), green bars, enemy 0's background box at (935, 492)-(985, 498) px");
		hp(enemies[3]) = 0.0f;
		frame(1);
		CHECK(items().find("bar 0.1624 0.0938 12.000 frac 0.000") != std::string::npos, "a dead enemy keeps an empty bar at first");
		Sleep(1600); frame(1);
		CHECK(count_of(items(), "bar ") == 4, "1.5 s after death the bar is gone");
		hp(enemies[3]) = 200.0f; hp(enemies[2]) = 200.0f;
		tick("numbers under the bar##ovh|also your own hero##ovh");
		it = items();
		CHECK(count_of(it, "bar ") == 6 && it.find("|200/200|") != std::string::npos && it.find("|60/65|") != std::string::npos, "numbers under the bars; your own bar too (60/65)");
		untick("numbers under the bar##ovh|also your own hero##ovh");
		at<int32_t>(0x00E144B8) = 1; frame(1);
		CHECK(count_of(items(), "bar ") == 0 && log_has("World overlays: hidden: movie or pause."), "movie / pause flag [0xE144B8]: hidden (logged)");
		at<int32_t>(0x00E144B8) = 0;
		at<float>(M + 0x1C0 + 4 * 5) += 0.05f; frame(1); Sleep(1050); frame(1);
		CHECK(count_of(items(), "bar ") == 0 && log_has("World overlays: the camera matrices disagree") && log_has("World overlays: hidden: camera matrices disagree."),
			"a stored V*P that is not V*P: refused, overlays hidden (logged)");
		memcpy(reinterpret_cast<void *>(M + 0x1C0), VP, 64);
		at<uint32_t>(0x00E165C8) = 2 | 0x1000000; frame(1);
		CHECK(count_of(items(), "bar ") == 0 && log_has("World overlays: hidden: several cameras this frame."), "two viewports (split screen): hidden");
		at<uint32_t>(0x00E165C8) = 1 | 0x1000000; Sleep(1050); frame(1);
		CHECK(count_of(items(), "bar ") == 5 && log_has("World overlays: shown."), "back to one camera: shown again");

		printf("  -- NPC info (type, health, mood, AI state, behaviour, target, animation)\n");
		auto typed = [&](const char *name) { uintptr_t e = make_entity(cls_other, 0x80); at<uint32_t>(at<uint32_t>(e + 4) + 0x10) = (uint32_t)cstr_dup(name); return e; };
		const uintptr_t root = typed("Enemy"), curb = typed("AttackEnemy"), bh = make_entity(cls_other, 0x40), physe = make_entity(cls_other, 0x40);
		at<uint32_t>(mem(bh) + 0x0C) = (uint32_t)root; at<int32_t>(mem(root) + 0x2C) = 4; at<uint32_t>(mem(root) + 0x40) = (uint32_t)curb;
		at<uint32_t>(mem(enemies[0]) + 0x08) = (uint32_t)bh; at<uint32_t>(mem(enemies[0]) + 0x70) = (uint32_t)ror; at<uint32_t>(mem(enemies[0]) + 0x28) = (uint32_t)physe;
		// animation chain: AnimationCtrl -> bank list -> bank 0 -> page list -> newest page -> AnimationState
		const uintptr_t ti_page = heap(0x40); at<int32_t>(ti_page + 0x30) = 1; at<uint32_t>(0x00E16930) = (uint32_t)ti_page;
		const uintptr_t ac = make_entity(cls_other, 0x40), est = make_entity(cls_other, 0x40), pg = heap(0x60), pe = heap(8), bb = heap(8), b0 = heap(8);
		at<uint32_t>(est + 0x20) = (uint32_t)cstr_dup("Idle Enemy NonCombat"); at<int32_t>(mem(est) + 0x0C) = 0;
		at<float>(pg + 0x08) = 1.0f; at<float>(pg + 0x10) = 0.42f; at<int32_t>(pg + 0x30) = 1; at<uint32_t>(pg + 0x1C) = (uint32_t)est;
		at<uint32_t>(pe + 4) = (uint32_t)pg; at<uint32_t>(bb) = (uint32_t)make_list({ heap(8), pe }); at<uint32_t>(b0 + 4) = (uint32_t)bb;
		at<uint32_t>(mem(ac) + 0x0C) = (uint32_t)make_list({ b0 }); at<uint32_t>(mem(enemies[0]) + 0x04) = (uint32_t)ac;
		tick("NPC info (type, variant, health, mood, AI state)");
		it = items();
		CHECK(count_of(it, "label ") == 2 && it.find("|DOMINATRICE  |HP 200/200  AGGRESSIVE  ATTACKING||") != std::string::npos &&
			it.find("|DOMINATRICE  |HP 200/200  PASSIVE  no AI||") != std::string::npos, "two labels within 15 m (nearest first): enemy 0 'DOMINATRICE / HP 200/200 "
			"AGGRESSIVE ATTACKING' (Enemy root, _istate 4), enemy 3 PASSIVE without AI; the others are farther or heroes");
		tick("Full (behaviour, target, stun, LOD, physics, animation)##ovn");
		it = items();
		CHECK(it.find("|AttackEnemy  -> Rorschach  stun 0.0  lod 0  ON_GROUND|anim #0 Idle Enemy NonCombat pos 0.42 w1.00 loop") != std::string::npos &&
			it.find("|-  stun 0.0  lod 0  ?|anim ?") != std::string::npos, "full label: behaviour type, target, stun, LOD, physics state and the animation (newest page of "
			"bank 0: state 'Idle Enemy NonCombat', id 0, play position 0.42, weight 1, looping)");
		at<int32_t>(mem(root) + 0x2C) = 2; frame(1);
		CHECK(items().find("AGGRESSIVE  CHASING") != std::string::npos, "AI state follows _istate (CHASING)");
		set_slider("Radius (m)##ovn", 100.0f); draw("", "", true); frame(1); draw("", "", true);
		CHECK(drew("Radius (m)##ovn = 60.00") && count_of(items(), "label ") == 4, "radius 100 clamped to 60: four labels (heroes still excluded)");
		set_slider("Radius (m)##ovn", 15.0f); draw("also the heroes##ovn", "", true); frame(1);
		CHECK(count_of(items(), "label ") == 4 && items().find("|NITE_OWL  |") != std::string::npos, "with the heroes: the partner gets a label too");
		draw("NPC list##ovn", "", true);
		CHECK(drew("DOMINATRICE      HP 200/200") && drew("  hero"), "NPC list table in the menu");
		untick("also the heroes##ovn|NPC info (type, variant, health, mood, AI state)");

		printf("  -- floating damage numbers (session-stats hook at 0x696203)\n");
		draw("", "", true);
		const std::string you0 = drew_line("You:");
		log_mark();
		tick("Floating damage numbers");
		CHECK(log_has("World overlays: damage numbers on (uses the session-stats hook at 0x696203).") && at<uint8_t>(game::kDhExit) == 0xE9,
			"damage numbers on: the stats hook is in place (logged)");
		dh(enemies[0], 10.0f, ror, 5);
		dh(ror, 4.0f, enemies[0], 7);
		dh(enemies[3], 2.0f, enemies[0], 9);  // enemy on enemy: not shown (option off)
		hp(enemies[2]) = 3.0f;
		dh(enemies[2], 10.0f, ror, 11);       // knockout
		frame(1);
		it = items();
		CHECK(count_of(it, "float ") == 3 && it.find("|10|") != std::string::npos && it.find("|4|") != std::string::npos && it.find("|3 KO|") != std::string::npos,
			"three numbers: 10 on enemy 0, 4 on you, '3 KO' (the enemy-on-enemy hit is not shown)");
		draw("", "", true);
		CHECK(dl_has("FFFFFFFF size 16.9 10") && dl_has("FF5050FF size 16.9 4") && dl_has("FF3CDCFF size 16.9 3 KO"), "colours: your hit white, a hit on you red, a knockout yellow");
		CHECK(drew_line("You:") == you0, "the session-stats counters did not move (their box is off)");
		Sleep(1300); frame(1);
		CHECK(count_of(items(), "float ") == 0, "1.2 s later the numbers are gone");
		hp(enemies[2]) = 200.0f;
		tick("enemies hurting enemies, falls, fire (grey)##ovd");
		dh(enemies[3], 2.0f, enemies[0], 9); frame(1);
		CHECK(count_of(items(), "float ") == 1, "with the option: an enemy-on-enemy hit gets a number");
		untick("enemies hurting enemies, falls, fire (grey)##ovd");

		printf("  -- engine statistics (read only) and the game's own statistics overlay (experimental)\n");
		const float keep_dt = at<float>(0x00E14300);
		const uintptr_t gfx = heap(0x500), lights = heap(16);
		at<float>(0x00E14300) = 0.016f;
		at<int32_t>(gfx + 0x43C) = 12345; at<int32_t>(gfx + 0x440) = 23456; at<int32_t>(gfx + 0x438) = 345; at<int32_t>(gfx + 0x460) = 4; at<int32_t>(gfx + 0x464) = 1;
		at<uint32_t>(0x00D91C70) = (uint32_t)gfx; at<uint32_t>(lights + 4) = 7 | 0x1000000; at<uint32_t>(0x00E14614) = (uint32_t)lights;
		at<float>(0x00E14328) = 0.5f; at<float>(0x00E1432C) = 1.25f; at<float>(0x00E14330) = 0.25f;
		for (int k = 0; k < 10; ++k) at<int32_t>(0x00E143A8 + 8 * k) = 100 + k;
		tick("Engine statistics (frame time, triangles, lights, PhysX) top-left");
		it = items();
		CHECK(it.find("stats |62.5 fps (16.00 ms)   tris 12345   verts 23456   batches 345") != std::string::npos &&
			it.find("stats |lights 7   visible 4   shadow 1") != std::string::npos && it.find("stats |WaitForPhys 0.50 ms   Main sim 1.25 ms   Cloth sim 0.25 ms") != std::string::npos &&
			it.find("stats |PhysX: actors 105 (dynamic 106, awake 102)   joints 109   pairs 101   contacts 100") != std::string::npos,
			"readout: fps / ms from realDt, Gfx +0x43C / +0x440 / +0x438, lights, the three timings and the PhysX counters 0xE143A8..0xE143F0");
		draw("", "", true);
		CHECK(dl_has("text 10.0 8.0 FFE6E6E6 size 13.0 62.5 fps"), "the readout is drawn top-left");
		const uintptr_t gcon = heap(0x40);
		at<int32_t>(gcon + 4) = 0; at<float>(gcon + 8) = 1.0f; at<uint8_t>(gcon + 0xC) = 1; at<uint32_t>(0x00E14ACC) = (uint32_t)gcon;
		log_mark();
		tick("Show the game's hidden statistics overlay (experimental)");
		CHECK(at<int32_t>(gcon + 4) == 1 && log_has("Statistics overlay: page 1 written (GfxConsole 0x"), "experimental box: page 1 written (logged)");
		log_mark();
		draw("3 sound and PhysX##gc", "", true); frame(1);
		draw("", "", true);
		CHECK(at<int32_t>(gcon + 4) == 1 && drew("page 3 refused: the game's sound system (0xD929AC) does not exist") &&
			log_has("Statistics overlay: page 3 refused"), "page 3 without a sound system object: refused with the reason, page 1 kept (the game's draw would call through it)");
		draw("4 log box##gc", "", true); frame(1);
		CHECK(at<int32_t>(gcon + 4) == 1, "page 4 without a sound system object: refused");
		draw("2 memory##gc", "", true); frame(1);
		CHECK(at<int32_t>(gcon + 4) == 1, "page 2 without the game's heaps: refused");
		const uintptr_t gc_vt = heap(0x100), gc_snd = heap(0x260), gc_dh = heap(0x40), gc_dhs = heap(0x40), gc_h0 = heap(0x40);
		for (int k = 0; k < 64; ++k) at<uint32_t>(gc_vt + 4 * k) = 0x00401000;
		at<uint32_t>(gc_snd) = (uint32_t)gc_vt; at<uint32_t>(gc_dh) = (uint32_t)gc_vt; at<uint32_t>(gc_h0) = (uint32_t)gc_vt; at<uint32_t>(gc_dh + 0x1C) = (uint32_t)gc_dhs;
		at<uint32_t>(0x00D929AC) = (uint32_t)gc_snd; at<uint32_t>(0x00D8FCE8) = (uint32_t)gc_dh; at<uint32_t>(0x00D8FCDC) = (uint32_t)gc_h0;
		Sleep(1100); frame(1);
		CHECK(at<int32_t>(gcon + 4) == 2, "page 2 with both heaps present: written");
		draw("4 log box##gc", "", true); frame(1);
		draw("", "", true);
		CHECK(at<int32_t>(gcon + 4) == 2 && drew("page 4 refused: the console's text box (+0x10) was not created"), "page 4 without the console's text box: refused");
		draw("3 sound and PhysX##gc", "", true); frame(1);
		CHECK(at<int32_t>(gcon + 4) == 3, "page 3 chosen with a sound system object: written");
		untick("Show the game's hidden statistics overlay (experimental)");
		CHECK(at<int32_t>(gcon + 4) == 0 && log_has("Statistics overlay: page set back to 0."), "unticked: page back to 0 (logged)");
		at<uint8_t>(gcon + 0xC) = 0;
		tick("Show the game's hidden statistics overlay (experimental)"); draw("", "", true);
		CHECK(at<int32_t>(gcon + 4) == 0 && drew("gfxconsole = false in local_config.txt"), "the game's config switches the console off: nothing written, the reason shown");
		untick("Show the game's hidden statistics overlay (experimental)");
		at<uint8_t>(gcon + 0xC) = 1;
		// the fake sound system / heaps stay for the later overlay tests (page 3 is chosen again there)

		printf("  -- drawing while the ReShade menu is closed (experimental: 'OSD' overlay + reshade_overlay event)\n");
		CHECK(!has_osd() && !get_event(ev_overlay) && draw_closed(ev_overlay) == 0, "box off: nothing registered");
		log_mark();
		tick("Draw while the ReShade menu is closed (experimental)");
		CHECK(has_osd() && get_event(ev_overlay) && log_has("are registered (experimental)"), "box on: the 'OSD' overlay and the reshade_overlay event registered on the game thread");
		CHECK(draw_closed(ev_overlay) == 2 && count_of(dl_text(), "62.5 fps") == 2, "a closed-menu frame: both callbacks run, the overlays are drawn once (text + shadow)");
		draw("", "", true);
		CHECK(drew("Drawing while the menu is closed: OSD yes, event yes"), "panel: both paths seen while the menu is closed");
		untick("Draw while the ReShade menu is closed (experimental)");
		CHECK(!has_osd() && !get_event(ev_overlay), "box off: both unregistered");

		printf("  -- settings file [overlays]\n");
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_file_has("[overlays]\r\nhealth=1\r\nhealth_heroes=1\r\nhealth_self=0\r\nhealth_numbers=0\r\ndamage=1\r\n") && ini_file_has("npc_radius=15.00\r\nnpc_max=12\r\nnpc_detail=1\r\n") &&
			ini_file_has("engine_stats=1\r\ndraw_closed=0\r\n"), "watchmen_menu.ini [overlays]: the boxes and values written");
		set_fg(1); frame(1); Sleep(350); frame(1);

		printf("  -- engine log (experimental): compiled-out prints re-pointed to the add-on's thunk\n");
		call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"abc", (uint32_t)(uintptr_t)"def");
		CHECK(ls_regs_ok(), "before: the site calls the game's empty stub (registers, CF, x87 and the stack as before)");
		tick("ov_log_sites: check the engine-log patch sites without patching (one pass)##ovprobe5");
		std::string pf = newest_probe("ov_log_sites");
		CHECK(pf.find("stub 0x48D561 signature: ok") != std::string::npos && pf.find("messages: 212 sites: original 1, patched by the add-on 0,") != std::string::npos &&
			pf.find("rel32 crosses a line 1") != std::string::npos && pf.find("math checks: 899 sites: original 1, patched by the add-on 0,") != std::string::npos &&
			rel_target(0x0045081B) == 0x0048D561, "probe ov_log_sites: one usable message site, one crossing a cache line, one math site; nothing patched");
		log_mark();
		tick("Capture engine messages (re-enables 212 compiled-out prints; experimental)");
		CHECK(rel_target(0x0045081B) == ov_thunk_addr && rel_target(0x00444CFD) == 0x0048D561 && rel_target(0x0044C064) == 0x0048D561 &&
			prot_of(0x0045081B) == PAGE_EXECUTE_READ && log_has("Engine log: 1 message sites patched (211 skipped: 210 bytes differ, 1 cross a cache line)."),
			"ticked: the message site points at the thunk (page protection back), the crossing site and the math site untouched (logged)");
		while (GetTickCount64() % 1000 > 600) Sleep(20); // the rate limit counts per wall-clock second: start early in one
		call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"abc", (uint32_t)(uintptr_t)"def");
		CHECK(ls_regs_ok(), "thunk ABI: every register, CF, the x87 stack (pi) and esp come back unchanged");
		draw("", "", true);
		CHECK(drew("[MediaStream] Allocating stream abc type def") && drew("Channel##elog: All (1)"), "the message is in the viewer, formatted (%%s twice)");
		for (int k = 0; k < 29; ++k) call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"abc", (uint32_t)(uintptr_t)"def");
		draw("", "", true);
		CHECK(drew("Allocating stream abc type def (x20)") && drew("dropped by the rate limit 10"), "30 identical calls in a second: 20 pass the rate limit and collapse into one line (x20)");
		call_site(0x0045081B, 0x009E5B3C, (uint32_t)(uintptr_t)"x", (uint32_t)(uintptr_t)"y");
		draw("", "", true);
		CHECK(drew("format mismatches 1"), "a call whose first argument is not the site's format: not printed, counted");
		auto fresh_second = []() { const ULONGLONG s0 = GetTickCount64() / 1000; while (GetTickCount64() / 1000 == s0) Sleep(2); return GetTickCount64() / 1000; };
		{
			// 0.2.0-preview7 (review finding MAJ-2): once a site's 20 lines of this second are used up, a further call costs no
			// VirtualQuery and no lock (lock-free per-site pre-check right after the format compare)
			bool same_sec = false;
			long dv = -1;
			for (int attempt = 0; attempt < 3 && !same_sec; ++attempt)
			{
				const ULONGLONG sec = fresh_second();
				for (int k = 0; k < 20; ++k) call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"vq", (uint32_t)(uintptr_t)"x");
				const long v0 = vq_calls();
				for (int k = 0; k < 1000; ++k) call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"vq", (uint32_t)(uintptr_t)"x");
				dv = vq_calls() - v0;
				same_sec = GetTickCount64() / 1000 == sec;
			}
			printf("  info : engine log: 1000 calls after the rate limit was used up made %ld VirtualQuery calls [measured under Wine]\n", dv);
			CHECK(same_sec && dv == 0, "0.2.0-preview7 (MAJ-2): 1000 calls after the second's rate is used up: %ld VirtualQuery calls (0 expected)", dv);
			hot_limit(1 << 30); // the per-call cost below without the hot-site disarm
			LARGE_INTEGER qf, qa, qb;
			QueryPerformanceFrequency(&qf);
			QueryPerformanceCounter(&qa);
			for (int k = 0; k < 100000; ++k) call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"cost", (uint32_t)(uintptr_t)"x");
			QueryPerformanceCounter(&qb);
			hot_limit(2000);
			printf("  info : engine log: thunk + capture %.3f us per call (100000 calls of one site, mostly over the rate limit) [measured under Wine]\n",
				(double)(qb.QuadPart - qa.QuadPart) * 1e6 / (double)qf.QuadPart / 100000.0);
		}
		{
			// 0.2.0-preview7 (review finding MIN-11): the engine-log thunk with 8 live x87 registers and xmm0-7 in use
			fresh_second();
			xmm_markers();
			memset(fk_deep_out, 0, sizeof(fk_deep_out));
			call_site_deep(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"deep", (uint32_t)(uintptr_t)"x");
			const bool regs = fk_ls_esp0 == fk_ls_esp1 && fk_ls_cf == 1 && fk_ls_r[0] == 0x11111111 && fk_ls_r[1] == 0x22222222 && fk_ls_r[2] == 0x33333333 &&
				fk_ls_r[3] == 0x44444444 && fk_ls_r[4] == 0x55555555 && fk_ls_r[5] == 0x66666666 && fk_ls_r[6] == 0x77777777;
			draw("", "", true);
			CHECK(deep_ok(8) && xmm_ok() && regs && drew("[MediaStream] Allocating stream deep type x"),
				"0.2.0-preview7 (MIN-11): engine-log thunk with 8 live x87 values and xmm0-7 markers: all bit-exact afterwards, no stack fault, registers / CF / esp kept, line captured");
		}
		Sleep(1100);
		HANDLE th = CreateThread(nullptr, 0, &ls_thread, nullptr, 0, nullptr);
		WaitForSingleObject(th, 5000); CloseHandle(th);
		draw("", "", true);
		CHECK(drew_line("Allocating stream thr type x").find(" T") != std::string::npos, "a message from another thread: shown with its thread id");
		log_mark();
		tick("Also write engine messages to watchmen_menu.log (200 lines a minute at most)");
		call_site(0x0045081B, 0x009EBD84, (uint32_t)(uintptr_t)"mir", (uint32_t)(uintptr_t)"x"); frame(1);
		CHECK(log_has("ENGINE ") && log_has("[MediaStream] Allocating stream mir type x"), "mirror: new engine lines go to watchmen_menu.log with the ENGINE prefix");
		untick("Also write engine messages to watchmen_menu.log (200 lines a minute at most)");
		tick("Also math warnings (\"Invalid Sqrt argument\", \"Division by zero\"; 899 sites)");
		call_site(0x0044C064, 0x009E5B3C, 0, 0);
		draw("", "", true);
		CHECK(rel_target(0x0044C064) == ov_thunk_addr && ls_regs_ok() && drew("Invalid Sqrt argument") && drew("(math) (1)"), "math group: the sqrt check site patched, its line in channel (math)");
		{
			// 0.2.0-preview7 (review finding MAJ-2): a site called more than 2000 times within one second is restored by 'present'
			// (that site only; the rest of its group stays patched); unticking the group clears the mark, ticking it patches the site again
			const ULONGLONG sec = fresh_second();
			for (int k = 0; k < 2500; ++k) call_site(0x0044C064, 0x009E5B3C, 0, 0);
			const bool in_one = GetTickCount64() / 1000 == sec;
			log_mark();
			frame(1);
			draw("", "", true);
			CHECK(in_one && rel_target(0x0044C064) == 0x0048D561 && rel_target(0x0045081B) == ov_thunk_addr && prot_of(0x0044C064) == PAGE_EXECUTE_READ &&
				log_has("| WARN  | Engine log: site 0x0044C064 (math: Invalid Sqrt argument) was called ") &&
				log_has(" times in one second; restored (too frequent to capture)."),
				"0.2.0-preview7 (MAJ-2): 2500 calls of the sqrt check site within one second: that site is restored to the game's stub (WARN), the message site stays patched");
			CHECK(drew("too frequent (restored) 1"), "the panel counts the restored site");
			draw("Write one status line now", "", false); frame(1);
			CHECK(log_has(" elog_hot=1"), "the STATUS ov line counts it (elog_hot=1)");
			call_site(0x0044C064, 0x009E5B3C, 0, 0);
			CHECK(ls_regs_ok(), "the restored site calls the game's empty stub again");
			untick("Also math warnings (\"Invalid Sqrt argument\", \"Division by zero\"; 899 sites)");
			tick("Also math warnings (\"Invalid Sqrt argument\", \"Division by zero\"; 899 sites)");
			CHECK(rel_target(0x0044C064) == ov_thunk_addr, "untick + tick the math group: the site is patched again");
		}
		log_mark();
		draw("Save to probes folder##elog", "", true); draw("", "", true);
		CHECK(log_has("Engine log: ") && log_has("lines saved to") && newest_probe("engine_log").find("[MediaStream] Allocating stream abc type def") != std::string::npos,
			"Save to probes folder: the lines in watchmen_menu_reports\\probes\\engine_log_*.log");
		untick("Also math warnings (\"Invalid Sqrt argument\", \"Division by zero\"; 899 sites)");
		CHECK(rel_target(0x0044C064) == 0x0048D561 && rel_target(0x0045081B) == ov_thunk_addr, "math group off: its site restored, the message site still patched");

		printf("  -- probes (read only)\n");
		tick("ov_camera: camera and projection (10 samples, one every 6 frames; in a level)##ovprobe0");
		for (int k = 0; k < 70; ++k) { at<uint32_t>(0x00E14320) += 1; frame(1); }
		pf = newest_probe("ov_camera");
		float resid = 1.0f;
		{ const size_t q = pf.find("max|V*P - VP| "); if (q != std::string::npos) resid = (float)atof(pf.c_str() + q + 14); }
		CHECK(count_of(pf, "sample ") == 10 && pf.find("derived fovV 60.0000 deg, aspect 1.77778, near 0.1") != std::string::npos &&
			resid < 1e-5f && pf.find("ImGui DisplaySize 1920 x 1080") != std::string::npos && pf.find("Nite Owl pivot 3.0000 2.5000 -4.0000 eye 3.0000 4.1000") != std::string::npos,
			"probe ov_camera: 10 samples, derived fov / aspect / near / far, the V*P residual, display size, the heroes projected");
		tick("ov_npc: AI and animation of every active character (one snapshot, up to 48)##ovprobe2");
		pf = newest_probe("ov_npc");
		CHECK(pf.find("type 'Enemy' (kind 1)") != std::string::npos && pf.find("_istate +0x2C 2 (CHASING)") != std::string::npos &&
			pf.find("name [+0x20] 'Idle Enemy NonCombat' id 0") != std::string::npos && pf.find("page[0x50] ") != std::string::npos, "probe ov_npc: root type name, _istate, the animation chain and page block");
		tick("ov_engine_stats: engine counters and the statistics console (3 frames)##ovprobe3");
		frame(3);
		pf = newest_probe("ov_engine_stats");
		CHECK(count_of(pf, "tris 12345") == 3 && pf.find("page 0 scale 1 enabled 1") != std::string::npos, "probe ov_engine_stats: 3 frames of counters and the console state");
		tick("ov_damage: every damage event (60 s; uses the session-stats hook)##ovprobe4");
		dh(enemies[0], 7.0f, nite, 3); frame(1);
		untick("ov_damage: every damage event (60 s; uses the session-stats hook)##ovprobe4");
		pf = newest_probe("ov_damage");
		CHECK(pf.find("lost 7.0000 attack id 3 ko 0") != std::string::npos && pf.find("(who 3, char type 33)") != std::string::npos && pf.find("(who 2)") != std::string::npos,
			"probe ov_damage: the event with victim / inflictor roles, health values and attack id");
		tick("ov_callbacks: which drawing path runs while the ReShade menu is closed (until unticked, 120 s at most)##ovprobe1");
		draw("", "", true); Sleep(1100); frame(1);
		untick("ov_callbacks: which drawing path runs while the ReShade menu is closed (until unticked, 120 s at most)##ovprobe1");
		pf = newest_probe("ov_callbacks");
		CHECK(pf.find("OSD open") != std::string::npos && pf.find("Watchmen window") != std::string::npos, "probe ov_callbacks: the callback counters, once a second");

		printf("  -- 'Switch everything off' with every overlay on\n");
		tick("NPC info (type, variant, health, mood, AI state)|Draw while the ReShade menu is closed (experimental)|Show the game's hidden statistics overlay (experimental)");
		frame(1);
		CHECK(at<int32_t>(gcon + 4) == 3 && has_osd() && rel_target(0x0045081B) == ov_thunk_addr, "everything on (page 3, OSD registered, engine log patched)");
		log_mark();
		draw("Switch everything off", "", true); frame(1); frame(1);
		draw("", "", true);
		CHECK(drew("[ ] Health bars over characters") && drew("[ ] Floating damage numbers") && drew("[ ] NPC info (type, variant, health, mood, AI state)") &&
			drew("[ ] Engine statistics (frame time, triangles, lights, PhysX) top-left") && drew("[ ] Draw while the ReShade menu is closed (experimental)") &&
			drew("[ ] Show the game's hidden statistics overlay (experimental)") && drew("[ ] Capture engine messages (re-enables 212 compiled-out prints; experimental)") &&
			log_has("World overlays: every overlay off"), "every overlay box unticked (logged)");
		CHECK(at<int32_t>(gcon + 4) == 0 && !has_osd() && rel_target(0x0045081B) == 0x0048D561 && count_of(items(), "bar ") == 0 && log_has("Engine log: all message sites restored (1)."),
			"the console page back to 0, the OSD overlay unregistered, the engine-log site restored, nothing drawn");
		// left on for the unload test below (AddonUninit restores the site)
		tick("Capture engine messages (re-enables 212 compiled-out prints; experimental)");
		CHECK(rel_target(0x0045081B) == ov_thunk_addr, "engine log on again (for the unload test)");
		// back to the state the later tests expect
		at<uint32_t>(mem(nite) + 0x0C) = (uint32_t)keep_brain_n;
		at<uint32_t>(mem(enemies[0]) + 0x0C) = 0; at<uint32_t>(mem(enemies[0]) + 0x08) = 0; at<uint32_t>(mem(enemies[0]) + 0x04) = 0;
		at<uint32_t>(mem(enemies[0]) + 0x28) = 0; at<uint32_t>(mem(enemies[0]) + 0x70) = 0;
		at<float>(0x00E14300) = keep_dt;
		at<float>(ror + 0x88) = 1.5f; at<float>(ror + 0x8C) = 2.5f; at<float>(ror + 0x90) = -3.0f;
		at<float>(nite + 0x88) = 3.0f; at<float>(nite + 0x8C) = 2.5f; at<float>(nite + 0x90) = -4.0f;
		hp(ror) = 60.0f; hp(nite) = 90.0f;
		for (uintptr_t e : enemies) hp(e) = 200.0f;
		mind(enemies[0]) = 1; mind(enemies[3]) = 0;
		set_disp(0.0f, 0.0f);
		frame(2);
	}

#include "host_phys.inc" // 0.2.0-preview6 physics group
#include "host_ai.inc"   // 0.2.0-preview6 ai_heroes group
#include "host_misc.inc" // 0.2.0-preview6 misc group

	printf("== v0.2 controller hint\n");
	draw("", "", true);
	CHECK(drew("To use a controller here: ReShade > Settings > Gamepad navigation."), "GamepadNavigation off: hint shown");
	set_nav(true); draw("", "", true);
	CHECK(!drew("To use a controller here") && drew("the game also sees the pad"), "GamepadNavigation on: the freeze hint instead");
	set_nav(false);

	printf("== garbage pointers: characterlib points to unmapped memory\n");
	at<uint32_t>(0x00E17200) = 0x7FFE0000 - 0x10000 + 0x123; // almost certainly not committed
	log_mark();
	draw("Invulnerable heroes|Enemies ignore you (idle)", "", true); frame(2);
	{
		// 0.2.0-preview7 (review finding MIN-11): real assertions instead of CHECK(true)
		const int sa0 = fk_sa_calls;
		((Handler_t)game::kSetAggressive)(nullptr, nullptr);
		MEMORY_BASIC_INFORMATION mbi = {};
		const uintptr_t dangling = at<uint32_t>(0x00E17200);
		const bool uncommitted = VirtualQuery(reinterpret_cast<void *>(dangling), &mbi, sizeof(mbi)) == sizeof(mbi) && mbi.State != MEM_COMMIT;
		draw("", "", true);
		CHECK(fk_sa_calls == sa0 + 1, "dangling characterlib: the hooked SetAggressive still runs the game's function once (trampoline)");
		CHECK(drew("Watchmen Menu ") && drew("Invulnerable heroes"), "dangling characterlib: frames ran and the panel still draws");
		CHECK(uncommitted && (log_has("characterlib not available") || !log_has("ERROR")),
			"dangling characterlib (0x%08X, not committed, so nothing can have been written there): nothing read or written through it%s",
			(unsigned)dangling, log_has("characterlib not available") ? " ('characterlib not available yet' logged)" : "");
	}
	at<uint32_t>(0x00E17200) = (uint32_t)charlib;

	at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1); // build 11: the remaining Dominatrix_3 sections run at the main menu
	printf("== unload with a Dominatrix_3 Bordello still latched\n");
	tick(kBordello);
	bool ok;
	call_ctor(kHeaderName, 0x21, ok); // latch = 1
	CHECK(at<uint32_t>(0x00A35F44) != 0x0054306D, "ReadHeader hook in place before unload");
	log_mark();
	uninit(addon, stub);
	CHECK(at<uint32_t>(0x00A35F44) == 0x0054306D && at<uint32_t>(0x009ED248) == 0x00454216, "AddonUninit restored slots 0xA35F44 and 0x9ED248");
	CHECK(rel_target(0x0045081B) == 0x0048D561 && prot_of(0x0045081B) == PAGE_EXECUTE_READ && log_has("Engine log: 1 sites restored at unload."),
		"0.2.0-preview6: AddonUninit put the engine-log site back to the game's stub (logged)");
	CHECK(code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16) && code_is(game::kSigDhExit.va, game::kSigDhExit.bytes, 16) &&
		at<uint32_t>(0x009FD310) == 0x00496294 && prot_of(game::kDecreaseHealth) == PAGE_EXECUTE_READ && prot_of(0x009FD310) == PAGE_READONLY &&
		log_has("Combat: damage hook removed, original bytes restored.") && log_has("Session stats: hook removed (0x696203 restored).") &&
		log_has("Engine queue: slot 0x9FD310 restored to 0x00496294."), "v0.2: AddonUninit restored 0x695632, 0x696203 and slot 0x9FD310 (logged), protections kept");
	CHECK(ini_file_has("clean_exit=1\r\n"), "v0.2: AddonUninit wrote the settings file with clean_exit=1");
	CHECK(code_is(game::kReqAttack, game::kSigReqAttack.bytes, 16) && code_is(game::kMayAttack, game::kSigMayAttack.bytes, 16) &&
		code_is(game::kDelayedCounter, game::kSigDelayedCounter.bytes, 16) && code_is(game::kExecuteAttack, game::kSigExecuteAttack.bytes, 16) &&
		code_is(game::kGiveDamage, game::kSigGiveDamage.bytes, 16) && prot_of(game::kReqAttack) == PAGE_EXECUTE_READ && prot_of(game::kGiveDamage) == PAGE_EXECUTE_READ &&
		log_has("Never attack: 4 code hook(s) removed, original bytes restored.") && log_has("Knockback: hook removed (0x691B10 restored)."),
		"preview5: AddonUninit restored 0x6E5CA7, 0x600246, 0x68FE34, 0x68B351 and 0x691B10 (logged), protections kept");
	CHECK(code_is(game::kEnemyReact, game::kSigEnemyReact.bytes, 16) && code_is(game::kLogFinisher, game::kSigLogFinisher.bytes, 16) &&
		code_is(game::kLogCombo, game::kSigLogCombo.bytes, 16) && code_is(game::kAchThrown, game::kSigAchThrown.bytes, 16) && prot_of(game::kEnemyReact) == PAGE_EXECUTE_READ &&
		prot_of(game::kLogFinisher) == PAGE_EXECUTE_READ && log_has("Practice: react gate removed (0x721958 restored).") &&
		log_has("Finisher / combo counts: 3 hook(s) removed, original bytes restored."),
		"0.2.0-preview6 ai_heroes group: AddonUninit restored 0x721958, 0x818042, 0x817AB6, 0x59A883 (logged), protections kept");
	CHECK(code_is(game::kSetAggressive, game::kSigSetAggressive.bytes, 16) && code_is(game::kSetAIState, game::kSigSetAIState.bytes, 16) &&
		code_is(game::kEvalSigVa, game::kSigEvalRead.bytes, 16), "AddonUninit restored the original bytes at 0x677F3F, 0x852A28, 0x726216");
	CHECK(prot_of(0x00677F3F) == PAGE_EXECUTE_READ && prot_of(0x00726216) == PAGE_EXECUTE_READ, "code page protections back to PAGE_EXECUTE_READ");
	CHECK(code_is(game::kSigAddRage.va, game::kSigAddRage.bytes, 16) && code_is(game::kSigAddElec.va, game::kSigAddElec.bytes, 16) &&
		code_is(game::kSigCostGrenade1.va, game::kSigCostGrenade1.bytes, 16) && code_is(game::kSigCostGrenade2.va, game::kSigCostGrenade2.bytes, 16) &&
		code_is(game::kSigCostArmour1.va, game::kSigCostArmour1.bytes, 16) && code_is(game::kSigCostArmour2.va, game::kSigCostArmour2.bytes, 16) &&
		prot_of(game::kAddRage) == PAGE_EXECUTE_READ && prot_of(game::kCostArmour2) == PAGE_EXECUTE_READ &&
		log_has("Infinite rage / charge: 6 code hook(s) removed, original bytes restored."),
		"AddonUninit restored the six rage / charge sites (0x691139, 0x69127C, 0x6A6352, 0x6A637B, 0x6A717C, 0x6A71AA), pages PAGE_EXECUTE_READ");
	{
		at<float>(mem(ror) + 0x134) = 0.9f; at<uint32_t>(game::kGSelf) = (uint32_t)ror;
		float a = -0.33f;
		((Handler_t)game::kAddRage)(nullptr, &a);
		CHECK(fabsf(at<float>(mem(ror) + 0x134) - 0.57f) < 1e-5f, "after unload the game's add_rage runs unhooked (0.9 -> 0.57)");
	}
	CHECK(at<uint8_t>(game::kFileBufferCtor) == 0xE9 && log_has("a D3 Bordello block may still be loaded; hook at 0x440E45 left in place (add-on is pinned)"),
		"latch 1: the 0x440E45 detour is left in place (logged)");
	{
		const char *p2 = (const char *)call_ctor(kStreamName, 0x21, ok);
		CHECK(p2 && want_s == p2, "after unload a stream re-open still reaches the D3 file (pinned stub, held paths)");
	}

	printf("== reload with a different code CRC (self-test switch): warning shown, menu still active, detour adopted\n");
	if (!g_id_retail) // on retail a CRC32 mismatch refuses the exe (tested on its own at the end); this reload keeps the menu active
		SetEnvironmentVariableA("WM_SELFTEST_BADCRC", "1");
	SetEnvironmentVariableA("WM_SELFTEST_NOLAA", "1"); // and an exe without LARGE_ADDRESS_AWARE (retail KapowMulti.exe)
	{
		// a pinned add-on reloaded while its rage / charge patches are still in the game's code (stale patches)
		const uintptr_t sites[6] = { game::kAddRage, game::kAddElec, game::kCostGrenade1, game::kCostGrenade2, game::kCostArmour1, game::kCostArmour2 };
		for (int i = 0; i < 6; ++i)
		{
			DWORD old = 0, dummy = 0;
			VirtualProtect(reinterpret_cast<void *>(sites[i]), 6, PAGE_EXECUTE_READWRITE, &old);
			memcpy(reinterpret_cast<void *>(sites[i]), g_meter_patched[i], 6);
			VirtualProtect(reinterpret_cast<void *>(sites[i]), 6, old, &dummy);
		}
	}
	{
		// 0.2.0-preview6: an engine-log site still pointing at the (pinned) add-on's thunk from an earlier load
		DWORD old = 0, dummy = 0;
		VirtualProtect(reinterpret_cast<void *>(0x0045081C), 4, PAGE_EXECUTE_READWRITE, &old);
		at<int32_t>(0x0045081C) = (int32_t)(ov_thunk_addr - (0x0045081B + 5));
		VirtualProtect(reinterpret_cast<void *>(0x0045081C), 4, old, &dummy);
	}
	del_ini(); // the 0.1.x reload tests run without a settings file (no box restored)
	log_mark();
	CHECK(init(addon, stub), "AddonInit returned true again");
	CHECK(log_has("Found 1 engine-log call site(s) of this add-on from an earlier load; original calls restored.") && rel_target(0x0045081B) == 0x0048D561,
		"0.2.0-preview6: a stale engine-log site from an earlier load restored at AddonInit (before the build check)");
	CHECK(log_has("Found 6 rage / charge code hook(s) of this add-on from an earlier load; original bytes restored.") &&
		code_is(game::kSigAddRage.va, game::kSigAddRage.bytes, 16) && code_is(game::kSigCostArmour2.va, game::kSigCostArmour2.bytes, 16) &&
		log_has("rage/charge hooks ok"), "stale rage / charge patches from an earlier load restored at AddonInit, then the signatures match again");
	CHECK(log_has("hook at 0x440E45 from an earlier load is still in place (latch 1); adopted, not patched again") &&
		log_has("Dominatrix_3 loader ok"), "detour adopted, feature check accepts our own jump");
	present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
	draw("", "", true);
	CHECK(g_id_retail != drew("Warning: the game's code differs from the reference exe"),
		g_id_retail ? "retail identity: no code-CRC warning (the CRC matched, or the exe would have been refused)" : "yellow code-CRC warning drawn");
	CHECK(drew("Note: this exe is limited to 2 GB of memory") && log_has("WARN  | This exe is not large-address-aware: the game has 2 GB of address space"),
		"an exe without LARGE_ADDRESS_AWARE: a WARN line at start-up and the yellow 2 GB note");
	CHECK(drew("Invulnerable heroes") && drew("Enemies file: not loaded yet"), "menu still active, Bordello lines reset");
	log_mark();
	tick(kBordello);
	CHECK(log_has("hook at 0x440E45 kept from the earlier load") && log_has("Dominatrix_3: armed"), "re-validated, existing detour kept, armed");
	untick(kBordello);
	load_edge(); // 0.2.0-preview7: a new load (the stream re-open above belonged to the D3 load before the reload; MIN-14)
	const char *p3 = (const char *)call_ctor(kHeaderName, 0x21, ok); // retry with the box off -> latch 0
	CHECK(p3 == kHeaderName, "header open with the box off: game.naz, latch 0");
	log_mark();
	tick(kBordello);
	CHECK(log_has("Dominatrix_3: armed"), "ticked again: armed, latch still 0 (no header open since)");
	log_mark();
	uninit(addon, stub); // armed, latch 0: disarm, keep the detour, release the files
	CHECK(log_has("Dominatrix_3: disarmed; hook at 0x440E45 left in place (add-on is pinned; it passes every open through), files released.") &&
		at<uint8_t>(game::kFileBufferCtor) == 0xE9 && rel_target(game::kFileBufferCtor) >= addon_lo && rel_target(game::kFileBufferCtor) < addon_hi,
		"armed + latch 0 at unload: disarmed, the 0x440E45 detour is left in place (logged), files released");
	CHECK(prot_of(game::kFileBufferCtor) == PAGE_EXECUTE_READ, "0x440E45 page protection unchanged");
	{
		const char *ph = (const char *)call_ctor(kHeaderName, 0x21, ok);
		const char *ps = (const char *)call_ctor(kStreamName, 0x21, ok);
		CHECK(ok && ph == kHeaderName && ps == kStreamName, "after unload the left-in-place stub passes the Bordello header and stream through (game.naz)");
	}
	SetEnvironmentVariableA("WM_SELFTEST_BADCRC", nullptr);
	SetEnvironmentVariableA("WM_SELFTEST_NOLAA", nullptr);

	printf("== third load: manifest with a wrong SHA-256 (files otherwise valid)\n");
	CHECK(use_fixture("d3_badsha"), "fixture d3_badsha in place (the previous files were released)");
	poke_ro(0x00A35F44, 0x0054306E); // another mod owns the ReadHeader slot: the in-memory patch hook cannot go in
	poke_ro(0x006A71A0, 0x345DD903); // armour store context byte 0x02 -> 0x03 (another mod?)
	del_ini();
	log_mark();
	CHECK(init(addon, stub), "AddonInit returned true");
	CHECK(log_has("Infinite rage / charge: code at 0x006A71A0 (Nite Owl armour cost store 2) holds 03 d9 5d 34") &&
		log_has("Dominatrix_3 loader ok, rage/charge hooks OFF") && log_has("passive hooks ok"),
		"one rage / charge site differs: only the rage / charge hooks are disabled (logged), the other features stay on");
	CHECK(log_has("hook at 0x440E45 from an earlier load is still in place (latch 0); adopted, not patched again") && log_has("Dominatrix_3 loader ok"),
		"detour from the earlier load adopted, feature check accepts our own jump");
	present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
	{
		tick("Infinite rage / charge (meters never go down)");
		draw("", "", true);
		CHECK(drew("Code hooks: unavailable: code at 0x006A71A0 (Nite Owl armour cost store 2)") && at<uint8_t>(game::kAddRage) == 0x55 &&
			at<uint8_t>(game::kCostGrenade1) == 0xD9, "box ticked with the signature mismatch: no code patched, the panel says why");
		at<float>(mem(ror) + 0x134) = 0.9f; at<uint32_t>(game::kGSelf) = (uint32_t)ror;
		float a = -0.33f;
		((Handler_t)game::kAddRage)(nullptr, &a);
		CHECK(fabsf(at<float>(mem(ror) + 0x134) - 0.57f) < 1e-5f, "no hooks: add_rage lowers rage (0.9 -> 0.57)");
		tick("Also keep full (fallback)");
		CHECK(at<float>(mem(ror) + 0x134) == at<float>(mem(ror) + 0x140), "the fallback 'Also keep full' still works: rage at max");
		draw("", "Infinite rage / charge (meters never go down)|Also keep full (fallback)", true); frame(1);
	}
	log_mark();
	tick(kBordello);
	CHECK(log_has("FileBuffer hook at 0x440E45 kept from the earlier load") && at<uint8_t>(game::kFileBufferCtor) == 0xE9,
		"size and header checks pass, existing detour kept");
	CHECK(log_has("Slot 0x00A35F44 holds 0x0054306E") && at<uint32_t>(0x00A35F44) == 0x0054306E, "ReadHeader slot not as expected: hook not installed, slot left alone");
	draw("Verify Dominatrix_3 files (SHA-256)", "", true);
	frame(1);
	bool done = false;
	for (int i = 0; i < 300 && !done; ++i) { Sleep(50); frame(1); done = log_has("SHA-256 mismatch for bordello_d3.block_h_z"); }
	CHECK(done && log_has("disarmed from the next Bordello load"), "SHA-256 mismatch: logged, disarmed");
	const char *p4 = (const char *)call_ctor(kHeaderName, 0x21, ok);
	CHECK(p4 == kHeaderName, "next Bordello header: game.naz");
	log_mark();
	frame(1);
	CHECK(log_has("opened from game.naz (files not valid)"), "log says why: files not valid");
	draw("", "", true);
	CHECK(drew("Last Bordello load: original blocks (in-memory patch: not installed) (header open #"),
		"box ticked, header from game.naz, ReadHeader hook not installed -> 'in-memory patch: not installed'");
	log_mark();
	uninit(addon, stub);
	CHECK(at<uint8_t>(game::kFileBufferCtor) == 0xE9 && log_has("hook at 0x440E45 left in place") && at<uint32_t>(0x00A35F44) == 0x0054306E,
		"AddonUninit left the detour in place again; the foreign slot value untouched");
	{
		const std::string t = log_text();
		const size_t a = t.find("hook at 0x440E45 left in place", g_log_mark), nl = a == std::string::npos ? a : t.find('\n', a);
		CHECK(nl != std::string::npos && t.find("watchmen_menu unloading.", nl) != std::string::npos &&
			t.find('\n', nl + 1) > t.find("watchmen_menu unloading.", nl), "the 'left in place' line comes just before 'watchmen_menu unloading.'");
	}
	poke_ro(0x00A35F44, 0x0054306D);
	poke_ro(0x006A71A0, 0x345DD902);
	CHECK(code_is(game::kSigCostArmour2.va, game::kSigCostArmour2.bytes, 16), "armour store context byte put back; the add-on never wrote there");
	// =================================================================================================
	// v0.2 reloads: stale v0.2 patches restored BEFORE the build check, settings file round trip, crash guard,
	// bad format, bordello_early and the merge rule, feature mismatches that disable only their own feature
	// =================================================================================================
	auto write_ini = [](const char *text) { ini_settle(); FILE *f = fopen("watchmen_menu.ini", "wb"); fputs(text, f); fclose(f); };
	auto ini_text = []() { const std::vector<uint8_t> f = read_ini(); return std::string(f.begin(), f.end()); };
	auto ini_has = [&](const char *line) { return ini_text().find(line) != std::string::npos; };
	auto poke_code = [](uintptr_t a, const uint8_t *b, size_t n) {
		DWORD old = 0, dummy = 0;
		VirtualProtect(reinterpret_cast<void *>(a), n, PAGE_EXECUTE_READWRITE, &old);
		memcpy(reinterpret_cast<void *>(a), b, n);
		VirtualProtect(reinterpret_cast<void *>(a), n, old, &dummy);
	};
	at<int32_t>(mem(charlib) + 0x28) = 0; at<float>(scene + 0x2E0) = 1.0f; at<int32_t>(mem(projlib) + 0xAC) = 1;
	at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc; at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0;
	hp(ror) = 60.0f; hp(nite) = 50.0f;

	printf("== v0.2 fourth load: stale v0.2 patches from the earlier load, settings file applied on the first in-level frame\n");
	{
		poke_code(game::kDecreaseHealth, g_v02_dh_patched, 5);
		poke_code(game::kDhExit, g_v02_st_patched, 6);
		poke_ro(game::kSceneUpdateSlot, g_v02_slot_hook);
		poke_code(game::kReqAttack, g_p5_na_patched[0], 6); poke_code(game::kMayAttack, g_p5_na_patched[1], 6);
		poke_code(game::kDelayedCounter, g_p5_na_patched[2], 5); poke_code(game::kExecuteAttack, g_p5_na_patched[3], 6);
		poke_code(game::kGiveDamage, g_p5_gd_patched, 5);
		poke_code(game::kEnemyReact, g_ai_patched[0], 6); poke_code(game::kLogFinisher, g_ai_patched[1], 6); // 0.2.0-preview6 ai_heroes group
		poke_code(game::kLogCombo, g_ai_patched[2], 6); poke_code(game::kAchThrown, g_ai_patched[3], 5);
		write_ini("# test file\r\nformat=1\r\n[general]\r\nrestore_on_start=1\r\nclean_exit=1\r\nbordello_early=0\r\n[cheats]\r\ninvuln=1\r\n"
			"[speed]\r\nspeed_on=1\r\nspeed=99\r\n[combat]\r\nhero_taken=nan\r\nenemy_taken=2.5   # a comment\r\nmood=2\r\npartner_invuln=1\r\nfoo=1\r\n"
			"[teleport]\r\npartner_mode=7\r\nslot1=9,1.5,2.5,-3,0,0.70711,0,0.70711,0,0,0,0,0,0,0,1,Bordello, height 3 m\r\nslot2=garbage\r\n"
			"[hotkeys]\r\ninvuln=Ctrl+Shift+F2\r\nspeed=Ctrl+W\r\nmood=\r\nstatus=Ctrl+P\r\n[unknown_section]\r\nx=1\r\n");
		log_mark();
		CHECK(init(addon, stub), "AddonInit returned true");
		CHECK(log_has("Found this add-on's damage hook at 0x695632 from an earlier load; original bytes restored.") &&
			log_has("Found this add-on's session stats hook at 0x696203 from an earlier load; original bytes restored.") &&
			log_has("Found this add-on's old hook in slot 0x9FD310 (SceneNode::Update) from an earlier load; restored the game's pointer."),
			"stale DecreaseHealth entry / exit patches and the SceneNode::Update slot restored (logged)");
		CHECK(log_has("Found 4 never-attack code hook(s) of this add-on from an earlier load; original bytes restored.") &&
			log_has("Found this add-on's knockback hook at 0x691B10 from an earlier load; original bytes restored.") &&
			code_is(game::kReqAttack, game::kSigReqAttack.bytes, 16) && code_is(game::kDelayedCounter, game::kSigDelayedCounter.bytes, 16) &&
			code_is(game::kGiveDamage, game::kSigGiveDamage.bytes, 16) && log_has("never attack ok, knockback ok"),
			"preview5: stale never-attack and knockback patches restored before the build check (logged); their signatures match again");
		CHECK(log_has("Found this add-on's react gate at 0x721958 from an earlier load; original bytes restored.") &&
			log_has("Found 3 finisher / combo / throw hook(s) of this add-on from an earlier load; original bytes restored.") &&
			code_is(game::kEnemyReact, game::kSigEnemyReact.bytes, 16) && code_is(game::kAchThrown, game::kSigAchThrown.bytes, 16) &&
			log_has(", ai react gate ok, stats sinks ok, kill sequence ok"),
			"0.2.0-preview6 ai_heroes group: the stale react gate and stats sinks restored at AddonInit (logged); their signatures match again");
		CHECK(log_has("Build check passed") && code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16) && at<uint32_t>(0x009FD310) == 0x00496294 &&
			log_has("combat hook ok, stats hook ok"), "restored BEFORE the build check: the check passes (0x695632 and 0x9FD310 are core items), features ok");
		CHECK(log_has("Settings: ") && log_has("watchmen_menu.ini read: format 1, 7 option(s) not at their default, restore_on_start=1, clean_exit=1, bordello_early=0."),
			"settings file read: 7 options off their defaults");
		CHECK(log_has("[combat] hero_taken=nan ignored (bad value, default or clamped value used)") && log_has("[combat] foo=1 ignored (unknown key)") &&
			log_has("[teleport] slot2=garbage ignored") && log_has("[hotkeys] speed=Ctrl+W ignored") && log_has("[unknown_section] x=1 ignored (unknown key)"),
			"bad values, unknown keys, a bad slot and a refused hotkey (game key) are logged and ignored");
		CHECK(log_has("Hotkeys: photo=Ctrl+P dropped: already used by status (the dropped one is this version's default; the settings file did not set it)."),
			"a file without photo= whose status=Ctrl+P: the photo default is dropped, the user's binding kept (logged)");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		// not in a level yet (main menu, no LevelSceneCtrl): nothing applied
		at<int32_t>(mem(projlib) + 0xAC) = 4; at<uint32_t>(mem(scl) + 8) = 0;
		frame(3);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && at<float>(scene + 0x2E0) == 1.0f && code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16),
			"main menu: saved settings not applied yet, no code patched");
		draw("", "", true);
		CHECK(drew("Slot 1: Bordello, height 3 m") && drew("Invulnerable heroes on/off: Ctrl+Shift+F2") && drew("Game speed on/off: Ctrl+F5") &&
			drew("Enemy mood: default > never attack > aggressive: (not bound)"), "hotkeys and slots apply at once (pure add-on data); the refused binding keeps its default");
		CHECK(drew("Write one status line: Ctrl+P") && drew("Photo mode on/off (experimental): (not bound)") &&
			drew("\"Photo mode on/off (experimental)\" (Ctrl+P) is unbound: \"Write one status line\" already uses that key."),
			"the dropped duplicate is shown in the Hotkeys section");
		log_mark();
		at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc;
		frame(1);
		CHECK(log_has("Settings: restored from watchmen_menu.ini: invuln, speed_on, speed 3.00, enemy_taken 2.50, mood 2, partner_invuln, partner_mode 2 (7 items)."),
			"first in-level frame: restored (speed 99 clamped to 3.00, partner_mode 7 clamped to 2; hero_taken NaN -> default, not listed)");
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && at<float>(scene + 0x2E0) == 3.0f && at<int32_t>(mem(nite) + 0x6C) == 1,
			"applied on the same frame: invulnerable, game speed 3.0, AI partner invulnerable");
		CHECK(log_has("Combat: damage hook installed: DecreaseHealth 0x695632") && at<uint8_t>(game::kDecreaseHealth) == 0xE9,
			"the combat hook installs through its normal first-tick path (after its signature check)");
		CHECK(log_has("Enemy mood: aggressive") && ini_has("clean_exit=0\r\n"), "aggressive mood on; the file now says clean_exit=0 (crash guard)");
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		const std::string t = ini_text();
		CHECK(t.find("format=1\r\n") != std::string::npos && t.find("speed=3.00\r\n") != std::string::npos && t.find("enemy_taken=2.50\r\n") != std::string::npos &&
			t.find("hero_taken=1.00\r\n") != std::string::npos && t.find("mood=2\r\n") != std::string::npos && t.find("partner_mode=2\r\n") != std::string::npos &&
			t.find("slot1=9,1.500,2.500,-3.000,0.00000,0.70711,0.00000,0.70711,0,0.000,0.000,0.000,0.00000,0.00000,0.00000,1.00000,Bordello, height 3 m\r\n") != std::string::npos &&
			t.find("slot2=\r\n") != std::string::npos && t.find("invuln=Ctrl+Shift+F2\r\n") != std::string::npos && t.find("speed=Ctrl+F5\r\n") != std::string::npos &&
			t.find("\r\nmood=\r\n") != std::string::npos && t.find("foo") == std::string::npos && t.find("clean_exit=0\r\n") != std::string::npos,
			"round trip: every key written back (clamped values, slot, bindings, unknown keys dropped)");
		CHECK(GetFileAttributesA("watchmen_menu.ini.tmp") == INVALID_FILE_ATTRIBUTES, "atomic write: no .tmp file left behind");
		{
			const size_t c = t.find("[cheats]\r\n"), b = t.find("\r\nbordello=0\r\nlash_soft=1\r\nlogger="), sp = t.find("[speed]\r\n");
			CHECK(c != std::string::npos && b != std::string::npos && c < b && b < sp,
				"preview4: the 0.1.4 sub-box 'Soft eyelash edges' is saved as lash_soft=1 (its default) in [cheats], after bordello");
		}
		// changes made in the menu are saved when it closes; one-shot buttons are never saved
		set_slider("Damage taken by you (heroes)", 0.25f); draw("Write one status line now", "", true); frame(1);
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_has("hero_taken=0.25\r\n") && ini_text().find("status line") == std::string::npos, "a slider change is saved when the menu closes");
		{
			// 0.2.0-preview7 (review finding NIT-8): the file is written on an add-on thread; the frame does not wait for it
			auto ini_hold = (void (*)(int))GetProcAddress(addon, "wm_test_ini_hold");
			auto ini_idle = (int (*)())GetProcAddress(addon, "wm_test_ini_idle");
			CHECK(ini_hold && ini_idle, "NIT-8: self-test controls wm_test_ini_hold / wm_test_ini_idle found");
			if (ini_hold && ini_idle)
			{
				const std::vector<uint8_t> before = read_ini();
				ini_hold(1); // the writer thread now waits like a very slow disk
				log_mark();
				set_slider("Damage taken by you (heroes)", 0.5f); draw("", "", true);
				open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0);
				LARGE_INTEGER f0, q0, q1;
				QueryPerformanceFrequency(&f0); QueryPerformanceCounter(&q0);
				frame(1);
				QueryPerformanceCounter(&q1);
				const double ms = 1000.0 * (double)(q1.QuadPart - q0.QuadPart) / (double)f0.QuadPart;
				CHECK(!ini_idle() && read_file("watchmen_menu.ini") == before && !log_has("Settings: ") && ms < 200.0,
					"NIT-8: menu closed with the writer held: the frame returned (%.2f ms), the file is unchanged, nothing logged yet", ms);
				// a second save while the first is in flight: made again once it finished, with the newest text
				set_slider("Damage taken by you (heroes)", 0.75f); draw("", "", true);
				open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
				frame(2);
				CHECK(!ini_idle() && read_file("watchmen_menu.ini") == before, "NIT-8: a second save while the first is in flight waits (file still unchanged)");
				ini_hold(0);
				CHECK(ini_has("hero_taken=0.75\r\n") && count_in_log("watchmen_menu.ini written (menu closed).") == 2 &&
					GetFileAttributesA("watchmen_menu.ini.tmp") == INVALID_FILE_ATTRIBUTES,
					"NIT-8: released: the first write is collected ('Settings: ... written (menu closed).'), the waiting save follows with the newest text (0.75); no .tmp left");
				draw("", "", true);
				CHECK(drew("(saved at ") && drew("(menu closed))"), "NIT-8: the panel's settings line shows the collected result");
				set_slider("Damage taken by you (heroes)", 0.25f); draw("", "", true);
				open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
				CHECK(ini_has("hero_taken=0.25\r\n"), "NIT-8: back to 0.25 for the tests below");
			}
		}
		log_mark();
		uninit(addon, stub);
		CHECK(ini_has("clean_exit=1\r\n") && log_has("Combat: damage hook removed, original bytes restored.") &&
			code_is(game::kDecreaseHealth, game::kSigDecreaseHealth.bytes, 16), "unload: clean_exit=1 written, combat hook removed");
	}

	printf("== v0.2 fifth load: the last session did not end normally (clean_exit=0)\n");
	{
		std::string t = ini_text();
		const size_t p = t.find("clean_exit=1");
		t[p + 11] = '0';
		write_ini(t.c_str());
		at<int32_t>(mem(charlib) + 0x28) = 0; at<float>(scene + 0x2E0) = 1.0f;
		log_mark();
		CHECK(init(addon, stub), "AddonInit returned true");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		frame(3);
		draw("", "", true);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && at<float>(scene + 0x2E0) == 1.0f && drew("The last session did not end normally; saved settings were not applied.") &&
			log_has("Settings: the last session did not end normally; saved settings were not applied"), "crash guard: not applied, yellow banner, logged");
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1);
		CHECK(ini_has("speed=3.00\r\n") && ini_has("hero_taken=0.25\r\n"), "while not applied, a save keeps the saved settings in the file");
		log_mark();
		draw("Apply saved settings##banner", "", true); frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && at<float>(scene + 0x2E0) == 3.0f && log_has("Settings: restored from watchmen_menu.ini (button)"),
			"button 'Apply saved settings': applied");
		uninit(addon, stub);
		CHECK(ini_has("clean_exit=1\r\n"), "unload: clean_exit=1");
	}

	printf("== v0.2 sixth load: a file with another format is renamed .bad; v0.2 feature signature mismatches\n");
	{
		write_ini("format=2\r\n[cheats]\r\ninvuln=1\r\n");
		DeleteFileA("watchmen_menu.ini.bad");
		const uint8_t bad1 = 0x90;
		const uint8_t keep_tail = at<uint8_t>(0x0078DD50), keep_phys = at<uint8_t>(0x004F4D21), keep_pc = at<uint8_t>(0x007F45E7);
		poke_code(0x0078DD50, &bad1, 1);   // a byte of the command_load_scene stores after the signature
		poke_code(0x004F4D21, &bad1, 1);   // physics accumulate
		poke_code(0x007F45E7, &bad1, 1);   // PlayerCtrl.command_teleport
		const uint8_t keep_snd = at<uint8_t>(0x0082FFE2);
		poke_code(0x0082FFE2, &bad1, 1);   // 0.2.0-preview6 misc group: SoundCtrl.command_set_music_volume
		at<int32_t>(mem(charlib) + 0x28) = 0; at<float>(scene + 0x2E0) = 1.0f;
		log_mark();
		CHECK(init(addon, stub), "AddonInit returned true");
		CHECK(GetFileAttributesA("watchmen_menu.ini.bad") != INVALID_FILE_ATTRIBUTES && GetFileAttributesA("watchmen_menu.ini") == INVALID_FILE_ATTRIBUTES &&
			log_has("has format=2, expected 1: ignored and renamed to watchmen_menu.ini.bad. Defaults."), "format=2: renamed to watchmen_menu.ini.bad, defaults");
		CHECK(log_has("physics indicator OFF, combat hook ok, stats hook ok, checkpoint select OFF, quick jump OFF, teleport ok, camera OFF") &&
			log_has("Checkpoint select: code after 0x0078DD4F (MasterSceneCtrl.command_load_scene stores) is not as expected. Checkpoint / level select is disabled."),
			"each mismatch disables only its own feature (checkpoint select + quick jump, physics indicator, camera notify); the rest stays on");
		CHECK(log_has(", sound toggles OFF, game keyboard ok") && log_has("Sound toggles are disabled: code at 0x0082FFDD (SoundCtrl.command_set_music_volume) holds"),
			"0.2.0-preview6 misc group: a changed byte in the music handler disables only the sound toggles (logged); the keyboard check stays on");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		frame(2);
		draw("", "", true);
		CHECK(drew("Checkpoint / level select unavailable: code after 0x0078DD4F") && at<int32_t>(mem(charlib) + 0x28) == 0, "panel says why; nothing applied from the bad file");
		const std::vector<uint8_t> m2(reinterpret_cast<uint8_t *>(mscm), reinterpret_cast<uint8_t *>(mscm) + 0x48);
		for (int i = 0; i < 2; ++i) // the panel has no buttons now: the hotkey (double press) still reaches the request
		{
			set_key(VK_CONTROL, 1); set_key(VK_F11, 1); frame(1);
			set_key(VK_CONTROL, 0); set_key(VK_F11, 0); frame(1);
		}
		CHECK(memcmp(m2.data(), reinterpret_cast<void *>(mscm), 0x48) == 0 && log_has("Checkpoint select: refused (code after 0x0078DD4F"),
			"R1: a load request (hotkey Ctrl+F11 twice) with the feature off is refused, nothing written");
		uninit(addon, stub);
		poke_code(0x0078DD50, &keep_tail, 1); poke_code(0x004F4D21, &keep_phys, 1); poke_code(0x007F45E7, &keep_pc, 1);
		poke_code(0x0082FFE2, &keep_snd, 1);
	}

	printf("== v0.2 seventh load: bordello_early, and the merge rule (a box set before the level starts wins)\n");
	{
		write_ini("format=1\r\n[general]\r\nrestore_on_start=1\r\nclean_exit=1\r\nbordello_early=1\r\n[cheats]\r\nbordello=1\r\nlash_soft=0\r\n[speed]\r\nspeed_on=1\r\nspeed=3.0\r\n"
			"[combat]\r\nmood=4\r\n[physics]\r\nknockback=50\r\nvoid_rescue=9\r\n[sound]\r\nmusic_level=3\r\n"); // preview5: out-of-range values are clamped (preview6 misc: music_level)
		at<float>(scene + 0x2E0) = 1.0f;
		at<int32_t>(mem(projlib) + 0xAC) = 4; at<uint32_t>(mem(scl) + 8) = 0; // main menu, scripts running
		log_mark();
		CHECK(init(addon, stub), "AddonInit returned true");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		frame(2);
		CHECK(log_has("Settings: Bordello restore switched on early (bordello_early=1), so the first level loads restored.") &&
			at<uint32_t>(0x00A35F44) != 0x0054306D && at<float>(scene + 0x2E0) == 1.0f,
			"main menu: only the Bordello box is applied (hook in slot 0xA35F44); game speed waits for the level");
		set_slider("Game speed", 0.75f); draw("Change game speed", "", true); // the user sets speed in the main menu
		frame(1);
		log_mark();
		at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc;
		frame(1);
		CHECK(at<float>(scene + 0x2E0) == 0.75f && log_has("some kept as you set them"), "in the level: the user's own choice (0.75) wins over the saved 3.0 (merge rule)");
		CHECK(log_has(", mood 3, ") && log_has("knockback 20.00") && log_has("void_rescue 2"),
			"preview5: mood=4 clamped to 3 (idle), knockback=50 to 20.00, void_rescue=9 to 2 (restored as clamped)");

		draw("", "", true);
		CHECK(drew("[ ] Soft eyelash edges (draw the lash sheet blended, like Twilight Lady's)") && drew("[x] Bordello: restore content"),
			"preview4: lash_soft=0 from the file is restored with the other options (sub-box unticked, Bordello box ticked)");
		CHECK(drew("Music level##snd = 1.00") && !drew("Music level##snd = 3.00"), "0.2.0-preview6 misc group: [sound] music_level=3 is clamped to 1.00 when read");
		uninit(addon, stub);
		CHECK(at<uint32_t>(0x00A35F44) == 0x0054306D, "unload: slot 0xA35F44 restored");
	}
	// =================================================================================================
	// v0.2 settings file and crash guard without AddonUninit (in the game AddonUninit never runs at exit, measured):
	// a session "ends without AddonUninit" here by keeping the file as it was before uninit() and writing it back.
	// =================================================================================================
	auto end_without_uninit = [&]() { const std::string keep = ini_text(); uninit(addon, stub); write_ini(keep.c_str()); };
	auto in_level = [&]() { at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc; at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0;
		hp(ror) = 60.0f; hp(nite) = 50.0f; };
	auto in_menu = [&]() { at<int32_t>(mem(projlib) + 0xAC) = 4; at<uint32_t>(mem(scl) + 8) = 0; };
	auto fresh = [&]() { at<int32_t>(mem(charlib) + 0x28) = 0; at<float>(scene + 0x2E0) = 1.0f; at<int32_t>(mem(charlib) + 0x2C) = 0; };
	auto start = [&]() {
		CHECK(init(addon, stub), "AddonInit returned true");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
	};
	auto close_menu = [&]() { open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1); };
	const char *kSaved = "format=1\r\n[general]\r\nrestore_on_start=1\r\nclean_exit=1\r\nbordello_early=0\r\n[cheats]\r\ninvuln=1\r\n"
		"[speed]\r\nspeed_on=1\r\nspeed=2.0\r\n[combat]\r\none_hit=1\r\nunlock_all=1\r\n";

	printf("== v0.2 eighth load: 'Switch everything off' / 'Reset settings file' before the first in-level frame are final\n");
	for (int variant = 0; variant < 2; ++variant)
	{
		write_ini(kSaved);
		fresh(); in_menu();
		log_mark();
		start();
		frame(2);
		if (variant == 0)
		{
			CHECK(log_has("Settings: [combat] unlock_all=1 not restored ('Unlock all abilities' is for this session only)."),
				"an old file's unlock_all=1 is read but never restored (session only)");
			draw("Switch everything off", "", true); frame(1);
			CHECK(log_has("the saved settings that were waiting are dropped too"), "switch-off in the main menu drops the waiting saved settings (logged)");
		}
		else
		{
			draw("Reset settings file to defaults", "", true); draw("Reset", "", true); frame(1);
			CHECK(log_has("Settings: reset to defaults"), "reset in the main menu (logged)");
		}
		in_level(); frame(3);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && at<float>(scene + 0x2E0) == 1.0f && at<int32_t>(mem(charlib) + 0x2C) == 0 &&
			!log_has("Settings: restored from watchmen_menu.ini"), "%s, then a level: nothing comes back on", variant ? "reset" : "switch-off");
		close_menu();
		const std::string t = ini_text();
		CHECK(t.find("\ninvuln=0\r\n") != std::string::npos && t.find("speed_on=0\r\n") != std::string::npos && t.find("one_hit=0\r\n") != std::string::npos &&
			t.find("unlock_all") == std::string::npos && t.find("clean_exit=1\r\n") != std::string::npos,
			"%s: the file says everything off (no unlock_all key; clean_exit=1, nothing to guard)", variant ? "reset" : "switch-off");
		uninit(addon, stub);
	}

	printf("== v0.2 ninth load: crash guard without AddonUninit (clean_exit=1 only after the level ran normally)\n");
	{
		SetEnvironmentVariableA("WM_SELFTEST_CLEAN_MS", "400");
		write_ini(kSaved);
		fresh(); in_level();
		log_mark();
		start();
		frame(1);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && at<float>(scene + 0x2E0) == 2.0f && ini_has("clean_exit=0\r\n") && !ini_has("unlock_all"),
			"session 1: applied on the first in-level frame, clean_exit=0 written before the hooks; unlock_all not written");
		for (int i = 0; i < 12; ++i) { Sleep(60); frame(1); }
		CHECK(ini_has("clean_exit=1\r\n") && log_has("Settings: the level ran normally for 0 s with these options; clean_exit=1 written."),
			"after the level ran normally long enough (0.4 s in this test, 60 s in the game): clean_exit=1, logged");
		end_without_uninit();
		// session 2 after a normal quit WITHOUT AddonUninit: applied again, no banner (0.2 preview1 failed this every other start)
		fresh(); in_level();
		log_mark();
		start();
		frame(1);
		draw("", "", true);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && log_has("Settings: restored from watchmen_menu.ini") && !drew("did not end normally"),
			"session 2 (the game never called AddonUninit): applied, no false crash warning");
		for (int i = 0; i < 12; ++i) { Sleep(60); frame(1); }
		// an option ticked by hand is guarded too: the save says clean_exit=0 at once
		draw("Session stats##qt", "", true); frame(1);
		close_menu();
		CHECK(ini_has("count=1\r\n") && ini_has("clean_exit=0\r\n"), "an option ticked by hand: saved with clean_exit=0 (untested until the level ran normally)");
		end_without_uninit(); // the game crashes right after
		// session 3: the crash guard holds, the user's own changes are saved, the saved ones are kept
		fresh(); in_level();
		log_mark();
		start();
		frame(2);
		draw("", "", true);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && at<float>(scene + 0x2E0) == 1.0f && drew("The last session did not end normally; saved settings were not applied.") &&
			drew("Discard saved settings##banner"), "session 3 after the crash: not applied, banner with Apply / Discard");
		CHECK(drew("Saved settings were not applied (the last session did not end normally). Options you change are saved"), "settings section explains what is saved");
		tick("Freeze the game while this menu is open");
		close_menu();
		CHECK(ini_has("freeze_in_menu=1\r\n") && ini_has("\ninvuln=1\r\n") && ini_has("one_hit=1\r\n") && ini_has("clean_exit=0\r\n"),
			"while not applied: the user's change is saved, the saved options are kept, clean_exit stays 0");
		for (int i = 0; i < 12; ++i) { Sleep(60); frame(1); }
		CHECK(ini_has("clean_exit=0\r\n"), "the suspect saved options were never in effect: clean_exit stays 0 however long the level runs");
		log_mark();
		draw("Discard saved settings##banner", "", true); frame(1);
		CHECK(log_has("Settings: saved settings discarded") && ini_has("\ninvuln=0\r\n") && ini_has("one_hit=0\r\n") && ini_has("freeze_in_menu=1\r\n"),
			"Discard: the file holds what the menu shows");
		for (int i = 0; i < 12; ++i) { Sleep(60); frame(1); }
		CHECK(ini_has("clean_exit=1\r\n"), "then the level runs normally: clean_exit=1");
		uninit(addon, stub);
		SetEnvironmentVariableA("WM_SELFTEST_CLEAN_MS", nullptr);
	}

	printf("== build 16: [mouse] vertical of builds 11 .. 15 (a factor on top of the multiplier) is read as the same vertical speed\n");
	{
		write_ini("format=1\r\n[general]\r\nrestore_on_start=1\r\nclean_exit=1\r\n[mouse]\r\non=1\r\nmultiplier=5.00\r\nvertical=2.24\r\n");
		fresh(); in_level();
		log_mark();
		start();
		frame(2);
		close_menu();
		CHECK(log_has("Settings: [mouse] vertical=2.24 (a factor on top of multiplier=5.00, builds 11 to 15) read as vertical_total=11.20: the same vertical speed.") &&
			!log_has("[mouse] vertical=2.24 ignored") && ini_has("multiplier=5.00\r\nvertical_total=11.20\r\n") && !ini_has("\r\nvertical=2.24"),
			"old vertical=2.24 with multiplier 5: vertical_total=11.20 (logged), the file now holds vertical_total");
		uninit(addon, stub);
	}

	printf("== build 13: back at the main menu after the options ran in a level counts as a normal end\n");
	{
		write_ini(kSaved); // 60 s needed (the game's value): the menu rule, not the timer, must write clean_exit=1
		SetEnvironmentVariableA("WM_SELFTEST_MENU_MS", "500"); // build 15 (NIT-4): the 10 s minimum, shortened for the test
		fresh(); in_level();
		log_mark();
		start();
		frame(1);
		CHECK(ini_has("clean_exit=0\r\n"), "applied on the first in-level frame: clean_exit=0");
		for (int i = 0; i < 3; ++i) { Sleep(60); frame(1); }
		CHECK(ini_has("clean_exit=0\r\n"), "0.2 s in the level: still 0 (60 s needed)");
		in_menu(); frame(1); frame(1);
		CHECK(ini_has("clean_exit=0\r\n") && log_has("Settings: back at the main menu after 0.") && log_has("in a level with these options; not counted yet (0.5 s needed)."),
			"build 15: back at the main menu after 0.2 s (less than the minimum): still clean_exit=0 (logged)");
		in_level(); frame(1);
		for (int i = 0; i < 8; ++i) { Sleep(60); frame(1); }
		in_menu(); frame(1); frame(1);
		CHECK(ini_has("clean_exit=1\r\n") && log_has("Settings: back at the main menu after 1 s in a level with these options; they count as fine."),
			"back at the main menu after the minimum: clean_exit=1 (logged)");
		SetEnvironmentVariableA("WM_SELFTEST_MENU_MS", nullptr);
		end_without_uninit(); // quit from the main menu: the game never calls AddonUninit
		fresh(); in_level();
		log_mark();
		start();
		frame(1);
		draw("", "", true);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 1 && !drew("did not end normally"), "next start: applied, no crash-guard banner");
		uninit(addon, stub);
	}

	printf("== v0.2 tenth load: restore_on_start=0 (changes by hand are saved), speed default 0.5, 'Switch everything off' covers every box\n");
	{
		write_ini("format=1\r\n[general]\r\nrestore_on_start=0\r\nclean_exit=1\r\n[cheats]\r\ninvuln=1\r\n");
		fresh(); in_level();
		start();
		frame(2);
		draw("", "", true);
		CHECK(at<int32_t>(mem(charlib) + 0x28) == 0 && drew("Saved settings are not applied this session ('Restore these settings when the game starts' is off)") &&
			!drew("did not end normally"), "restore_on_start=0: not applied, the panel says so (no 'waiting' line, no banner)");
		tick("Game speed##qt");
		CHECK(at<float>(scene + 0x2E0) == 0.5f, "'Game speed' quick toggle on a fresh start: 0.5x at once (as 0.1.3's slow motion)");
		tick("Freeze the game while this menu is open");
		close_menu();
		CHECK(ini_has("freeze_in_menu=1\r\n") && ini_has("speed_on=1\r\n") && ini_has("speed=0.50\r\n") && ini_has("\ninvuln=1\r\n"),
			"changes by hand are saved; the saved invuln=1 is kept");
		tick("Allow quick jump without reload (experimental)"); tick("Also tell the camera (experimental)");
		tick("Invulnerable heroes"); tick("Also keep health full (fallback)");
		draw("Switch everything off", "", true); frame(1);
		close_menu();
		const std::string t = ini_text();
		CHECK(t.find("quick_jump=0\r\n") != std::string::npos && t.find("camera_notify=0\r\n") != std::string::npos &&
			t.find("invuln_refill=0\r\n") != std::string::npos && t.find("\ninvuln=0\r\n") != std::string::npos && t.find("speed_on=0\r\n") != std::string::npos &&
			t.find("freeze_in_menu=0\r\n") != std::string::npos, "Switch everything off: quick jump, camera notify, keep-health-full and every other box off in the file");
		uninit(addon, stub);
	}
	// =================================================================================================
	// 0.2.0-preview2: profile backup / restore and save editor (s14/spec_saves.md 6.4 memory model, state classifier,
	// apply / restore state machines) on a fake PlatformCtrl / LevelProgressState / SettingsState and a fake game that
	// answers command_save / command_load like the real one (writer: CREATE_ALWAYS with share READ, as 0x45EE99).
	// The profile folder is a temp copy of the synthetic fixtures (test_host/gen_fixtures.py), never a real profile.
	// =================================================================================================
	printf("== 0.2.0-preview2 eleventh load: profile backup / restore and save editor\n");
	{
		const std::vector<uint8_t> fx_prog = read_file("fixtures\\PROGRESS.kpw"), fx_set = read_file("fixtures\\SETTINGS.kpw");
		CHECK(fx_prog.size() == 1055 && fx_set.size() == 4025, "fixtures: synthetic PROGRESS.kpw (1055 B) and SETTINGS.kpw (4025 B)");
		kpw::File base_pf, base_sf;
		kpw::Progress g_orig;
		char why[300];
		kpw::parse(fx_prog.data(), fx_prog.size(), kpw::kLpsId, base_pf, why, sizeof(why));
		kpw::parse(fx_set.data(), fx_set.size(), kpw::kSettingsId, base_sf, why, sizeof(why));
		kpw::decode_progress(base_pf, g_orig, why, sizeof(why));
		CreateDirectoryA("pf", nullptr);
		CreateDirectoryA("pf\\SaveData", nullptr);
		CreateDirectoryA("pf\\SaveData\\Profile1", nullptr);
		auto wfile = [](const char *p, const std::vector<uint8_t> &d) { FILE *f = fopen(p, "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f); };
		const char *PP = "pf\\SaveData\\Profile1\\PROGRESS.kpw", *SP = "pf\\SaveData\\Profile1\\SETTINGS.kpw";
		wfile(PP, fx_prog);
		wfile(SP, fx_set);
		char absdir[MAX_PATH];
		GetFullPathNameA("pf\\SaveData\\Profile1", MAX_PATH, absdir, nullptr);
		auto count_backups = []() {
			int n = 0; WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA("pf\\SaveData\\watchmen_menu_backups\\*", &fd);
			if (h == INVALID_HANDLE_VALUE) return 0;
			do n += (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.'; while (FindNextFileA(h, &fd));
			FindClose(h); return n; };
		auto newest_backup = []() { // Profile1_YYYYMMDD_HHMMSS[_N]: newest stamp, then highest N
			std::string best; unsigned long long bk = 0; WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA("pf\\SaveData\\watchmen_menu_backups\\Profile1_*", &fd);
			if (h == INVALID_HANDLE_VALUE) return best;
			do {
				const std::string n = fd.cFileName;
				if (n.find(".partial") != std::string::npos || n.size() < 24) continue;
				const unsigned long long k = strtoull(n.substr(9, 8).c_str(), nullptr, 10) * 1000000ULL * 1000ULL + strtoull(n.substr(18, 6).c_str(), nullptr, 10) * 1000ULL +
					(n.size() > 25 ? strtoull(n.substr(25).c_str(), nullptr, 10) : 1);
				if (k > bk) bk = k, best = n;
			} while (FindNextFileA(h, &fd));
			FindClose(h); return best; };
		auto backup_file = [&](const std::string &name, const char *f) { return read_file(("pf\\SaveData\\watchmen_menu_backups\\" + name + "\\" + f).c_str()); };
		auto manifest_has = [&](const std::string &name, const char *t) { const std::vector<uint8_t> m = backup_file(name, "manifest.txt"); return std::string(m.begin(), m.end()).find(t) != std::string::npos; };
		const bool pending_exists_init = GetFileAttributesA("pf\\SaveData\\watchmen_menu_backups\\RESTORE_PENDING.txt") != INVALID_FILE_ATTRIBUTES;
		CHECK(!pending_exists_init && count_backups() == 0, "temp profile folder prepared, no backups yet");
		auto pending_exists = []() { return GetFileAttributesA("pf\\SaveData\\watchmen_menu_backups\\RESTORE_PENDING.txt") != INVALID_FILE_ATTRIBUTES; };

		// ---- fake objects
		std::vector<ListOpCall> listops;
		fk_listops = &listops;
		const uintptr_t ti_ll_int = heap(0x40), ti_ll_truth = heap(0x40), ti_truth = heap(0x40), ti_int = at<uint32_t>(game::kTI_ListInt);
		for (uintptr_t t : { ti_ll_int, ti_ll_truth, ti_truth, ti_int }) { at<uint32_t>(t) = 0x00A24C94; at<int32_t>(t + 0x30) = 1; }
		at<uint32_t>(game::kTI_ListListInt) = (uint32_t)ti_ll_int; at<uint32_t>(game::kTI_ListListTruth) = (uint32_t)ti_ll_truth;
		at<uint32_t>(game::kTI_ListTruth) = (uint32_t)ti_truth;
		auto ilist = [](const std::vector<int32_t> &v) { std::vector<uintptr_t> u; for (int32_t x : v) u.push_back((uint32_t)x); return make_list(u); };
		auto rlist = [](uintptr_t L) { std::vector<int32_t> v; for (uintptr_t x : list_items(L)) v.push_back((int32_t)x); return v; };
		uintptr_t pc = make_entity(cls_other, 0x40), lps = make_entity(cls_other, 0x40), sst = make_entity(cls_other, 0x80);
		at<uint32_t>(lps + 0x28) = 0x9B677B3B; at<uint32_t>(sst + 0x28) = 0x163975AE;
		const uintptr_t pcm = mem(pc), lpm = mem(lps), ssm = mem(sst);
		auto mem_write = [&](const kpw::Progress &g) { // the game's deserializer: lists are replaced (new list objects)
			at<int32_t>(lpm + 0) = g.debugprint;
			std::vector<uintptr_t> outer;
			for (auto &v : g.complete) outer.push_back(ilist(v));
			at<uint32_t>(lpm + 0x04) = (uint32_t)make_list(outer);
			at<uint32_t>(lpm + 0x08) = (uint32_t)ilist(g.lastcp);
			for (int k = 0; k < 4; ++k) at<int32_t>(lpm + 0x0C + 4 * k) = g.counters[k];
			outer.clear();
			for (auto &v : g.tutorials) outer.push_back(ilist(v));
			at<uint32_t>(lpm + 0x1C) = (uint32_t)make_list(outer);
			for (int l = 0; l < 2; ++l)
			{
				outer.clear();
				for (auto &h : g.abil[l]) { std::vector<int32_t> v(h.begin(), h.end()); outer.push_back(ilist(v)); }
				at<uint32_t>(lpm + (l ? 0x24 : 0x20)) = (uint32_t)make_list(outer);
			}
		};
		auto mem_read = [&]() {
			kpw::Progress g;
			g.debugprint = at<int32_t>(lpm);
			for (uintptr_t L : list_items(at<uint32_t>(lpm + 4))) g.complete.push_back(rlist(L));
			g.lastcp = rlist(at<uint32_t>(lpm + 8));
			for (int k = 0; k < 4; ++k) g.counters[k] = at<int32_t>(lpm + 0x0C + 4 * k);
			for (uintptr_t L : list_items(at<uint32_t>(lpm + 0x1C))) g.tutorials.push_back(rlist(L));
			for (int l = 0; l < 2; ++l)
				for (uintptr_t L : list_items(at<uint32_t>(lpm + (l ? 0x24 : 0x20)))) { std::vector<uint8_t> h; for (int32_t x : rlist(L)) h.push_back((uint8_t)x); g.abil[l].push_back(h); }
			return g;
		};
		auto set_write = [&](const kpw::File &f) { // SettingsState scalars +0x04..+0x3C and the three lists' counts
			for (int k = 1; k <= 15; ++k) at<uint32_t>(ssm + 4 * k) = f.recs[k].w[0];
			// GameStateCtrl.StateLoad (0x74FA94, PC): a sensitivity of 0 becomes 5, the converted value is recomputed
			if (at<uint32_t>(ssm + 0x30) == 0) at<uint32_t>(ssm + 0x30) = 5, at<uint32_t>(ssm + 0x34) = 0x40A00000u;
			if (at<uint32_t>(ssm + 0x38) == 0) at<uint32_t>(ssm + 0x38) = 5, at<uint32_t>(ssm + 0x3C) = 0x42F00000u;
			const int lists[3] = { 18, 20, 21 }; const uint32_t offs[3] = { 0x48, 0x50, 0x54 };
			for (int k = 0; k < 3; ++k) at<uint32_t>(ssm + offs[k]) = (uint32_t)make_list(std::vector<uintptr_t>(f.recs[lists[k]].w[0], 0));
		};
		mem_write(g_orig);
		set_write(base_sf);
		at<int32_t>(pcm + 0x00) = -1; at<int32_t>(pcm + 0x04) = 0; at<int32_t>(pcm + 0x08) = 0; at<int32_t>(pcm + 0x28) = 0;
		at<uint32_t>(mem(gsc) + 0x00) = (uint32_t)pc; at<uint32_t>(mem(gsc) + 0x08) = (uint32_t)lps; at<uint32_t>(mem(gsc) + 0x0C) = (uint32_t)sst;
		at<int32_t>(mem(projlib) + 0xB4) = 4;
		// ProjectLib g_eabilitylistlist: per hero 42 slots -> S, [S+4] -> F, [F] = ability id (pickup slots hold 16..21)
		auto make_abil_ids = [&](int bad) {
			std::vector<uintptr_t> heroes;
			for (int h = 0; h < 2; ++h)
			{
				std::vector<uintptr_t> slots;
				for (int sl = 0; sl < 42; ++sl)
				{
					uintptr_t S = heap(16), F = heap(16);
					const int first = h == 0 ? 15 : 16;
					at<int32_t>(F) = (sl >= first && sl < first + 6) ? 16 + (sl - first) + (bad && h == 1 && sl == first ? 7 : 0) : 100 + sl;
					at<uint32_t>(S + 4) = (uint32_t)F;
					slots.push_back(S);
				}
				heroes.push_back(make_list(slots));
			}
			at<uint32_t>(mem(projlib) + 0x7C) = (uint32_t)make_list(heroes);
		};
		make_abil_ids(0);
		// title screen: profile not read yet
		in_menu();
		at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0;

		// ---- the fake game's profile commands
		// save_mode: 0 refuses, 1 normal (flag 1 for 2 ticks, then the write), 2 never finishes, 3 flag never set and the write
		// lands before the next present (StateSave run later than the send, review fix), 4 flag 1 then 0 without a write
		// (StateSave leaving before Save()), 5 flag never set, memory serialised at once, the write lands 13 ticks later
		struct FakeGame { int save_mode = 1; int load_mode = 1; int save_left = -1, load_left = -1, load_type = -1; int reapply = 0; bool no_write = false;
			bool snap_req = false, has_snap = false; kpw::Progress snap; } fg;
		static FakeGame *s_fg; s_fg = &fg;
		static int32_t *s_curop; s_curop = &at<int32_t>(pcm + 0x28);
		fk_sbh_profile = [](uint32_t, uint32_t hash, void *args) -> int {
			if (hash == 0xA46B58AC)
			{
				if (s_fg->save_mode && *(int32_t *)args == 1)
				{
					s_fg->no_write = s_fg->save_mode == 4;
					s_fg->has_snap = false;
					if (s_fg->save_mode == 3)
						s_fg->save_left = 1;
					else if (s_fg->save_mode == 5)
						s_fg->snap_req = true, s_fg->save_left = 13;
					else
						*s_curop = 1, s_fg->save_left = s_fg->save_mode == 2 ? 1000000 : 2;
				}
				return 1;
			}
			if (hash == 0x4A1C335C) { if (s_fg->load_mode) { *s_curop = 2; s_fg->load_left = 2; s_fg->load_type = *(int32_t *)args; } return 1; }
			if (hash == 0x8CB6347C) { ++s_fg->reapply; return 1; }
			return 2;
		};
		auto game_tick = [&]() {
			if (fg.snap_req)
				fg.snap = mem_read(), fg.has_snap = true, fg.snap_req = false;
			if (fg.save_left > 0 && --fg.save_left == 0 && fg.no_write)
				at<int32_t>(pcm + 0x28) = 0, fg.no_write = false, fg.save_left = -1; // StateSave left before Save(): flag back to 0, nothing written
			else if (fg.save_left == 0)
			{
				fg.save_left = -1;
				// the game's save thread: serialize memory, CREATE_ALWAYS with FILE_SHARE_READ, write, close
				kpw::File f = base_pf;
				kpw::Progress g = fg.has_snap ? fg.snap : mem_read();
				kpw::encode_progress(f, g, why, sizeof(why));
				const std::vector<uint8_t> out = kpw::write(f);
				HANDLE h = CreateFileA(PP, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
				DWORD w = 0;
				if (h != INVALID_HANDLE_VALUE) { WriteFile(h, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(h); }
				at<int32_t>(pcm + 0x00) = 1;
				at<int32_t>(pcm + 0x28) = 0;
			}
			if (fg.load_left > 0 && --fg.load_left == 0)
			{
				const std::vector<uint8_t> d = read_file(fg.load_type == 1 ? PP : SP);
				kpw::File f;
				kpw::Progress g;
				if (fg.load_type == 1 && kpw::parse(d.data(), d.size(), kpw::kLpsId, f, why, sizeof(why)) && kpw::decode_progress(f, g, why, sizeof(why)))
					mem_write(g);
				if (fg.load_type == 0 && kpw::parse(d.data(), d.size(), kpw::kSettingsId, f, why, sizeof(why)))
					set_write(f);
				at<int32_t>(pcm + 0x00) = fg.load_type;
				at<int32_t>(pcm + 0x28) = 0;
			}
		};
		auto step = [&](int n) { for (int i = 0; i < n; ++i) { update(); game_tick(); frame(1); } };
		auto panel = [&]() { draw("", "", true); };
		auto refresh = [&]() { panel(); step(1); panel(); }; // the panel's views are refreshed in 'present' while it is drawn
		auto argi = [](const SbhCall &c) { int32_t v; memcpy(&v, &c.a[0], 4); return v; };
		at<int32_t>(mem(gsc) + 0x24) = 920;
		auto sbh_count = [&](uint32_t hash) { int n = 0; for (auto &c : sbh_calls) n += c.hash == hash; return n; };

		CreateDirectoryA("pf\\copies", nullptr);
		char abscopy[MAX_PATH];
		GetFullPathNameA("pf\\copies\\WatchmenMenu\\backups", MAX_PATH, abscopy, nullptr); // the second backup location (review fix); created by the add-on
		write_ini((std::string("format=1\r\n[profile]\r\nprofile_dir=") + absdir + "\r\nbackup_on_start=1\r\neditor_file_mode=0\r\nbackup_copy=1\r\nbackup_copy_dir=" +
			abscopy + "\r\n").c_str());
		fresh();
		log_mark();
		start();
		CHECK(log_has("; profile ok"), "start-up check: the profile signatures, the ListType slot and the SceneNode slot match ('profile ok')");
		step(1);
		const std::string first = newest_backup();
		CHECK(log_has("(profile_dir= from watchmen_menu.ini). Backups go to") && count_backups() == 1 && log_has("Backup: Profile1_") && log_has("(auto-session)") &&
			backup_file(first, "PROGRESS.kpw") == fx_prog && backup_file(first, "SETTINGS.kpw") == fx_set && manifest_has(first, "reason=auto-session") &&
			manifest_has(first, "game_state=title (profile not read yet)"), "first frame: folder from profile_dir=, automatic session backup %s (exact copies, title state)", first.c_str());
		CHECK(read_file(PP) == fx_prog && read_file(SP) == fx_set, "the profile files themselves are untouched");
		CHECK(read_file(("pf\\copies\\WatchmenMenu\\backups\\" + first + "\\PROGRESS.kpw").c_str()) == fx_prog &&
			read_file(("pf\\copies\\WatchmenMenu\\backups\\" + first + "\\manifest.txt").c_str()) == backup_file(first, "manifest.txt") &&
			log_has("copies to ") && log_has("Copy: "), "review fix: an identical copy goes to the second location (backup_copy_dir=; folders created)");
		refresh();
		CHECK(drew("[state: title, profile not read yet, idle]") && drew("PROGRESS.kpw 1055 B") && drew("SETTINGS.kpw 4025 B") && drew("1 backup(s)") &&
			drew("auto-session") && drew("done R[7,8,9] N[7,8,9] C1[7,8,9] C2[] | cp 999/999/999/0 | pickups R 6/6 N 6/6 | p2 R 0/6 N 0/6 | tutorials 8  OK") &&
			drew("Press Start first: the game has not read the profile yet"), "panel at the title: state, files, the backup row (OK), editor waits for Press Start");
		// 0.2.0-preview6 overlays group: the controls viewer decodes the SETTINGS.kpw the panel read (no game memory)
		draw("Show controls (from SETTINGS.kpw)", "", true);
		CHECK(drew("Device##ctl: KEYBOARD_MOUSE") && drew("Attack 0 (fast)") && drew("Delete, Mouse Left") && drew("End, Mouse Right") && drew("Player 1") &&
			drew("Controllers: player 1 '"), "controls viewer: KEYBOARD_MOUSE by default, Attack 0 (fast) = Delete, Mouse Left; Attack 1 = End, Mouse Right");
		draw("X360_PS3##ctldev0", "", true); draw("", "", true);
		CHECK(drew("Device##ctl: X360_PS3") && drew("Player 2") && drew("Button left (X / Square)"), "controls viewer: the pad map of X360_PS3 (two players)");
		draw("", "Show controls (from SETTINGS.kpw)", true);
		draw("Back up profile now", "", true); step(1);
		CHECK(count_backups() == 2 && log_has("(manual)"), "'Back up profile now': a second backup (manual backups are never deduped)");
		printf("== build 10: a backup's duplicate check, folder and copy run on a worker thread\n");
		{
			auto bsync = (void (*)(int))GetProcAddress(addon, "wm_test_backup_sync");
			auto bhold = (void (*)(int))GetProcAddress(addon, "wm_test_backup_hold");
			auto bstate = (int (*)())GetProcAddress(addon, "wm_test_backup_state");
			auto pbusy = (int (*)())GetProcAddress(addon, "wm_test_prof_busy");
			CHECK(bsync && bhold && bstate && pbusy, "backup worker test controls found (wm_test_backup_sync / _hold / _state, wm_test_prof_busy)");
			if (bsync && bhold && bstate && pbusy)
			{
				bsync(0); // as released: the game thread does not wait for the worker
				bhold(1);
				const int before = count_backups();
				log_mark();
				draw("Back up profile now", "", true); step(1);
				CHECK(bstate() == 1 && pbusy() == 1 && count_backups() == before && !log_has("(manual)"),
					"held worker: the frame returns at once, the job stays busy, no backup folder yet, nothing reported");
				step(3);
				CHECK(bstate() == 1 && pbusy() == 1 && count_backups() == before, "later frames keep waiting for the worker (one job at a time)");
				bhold(0);
				for (int k = 0; k < 2500 && bstate() != 2; ++k)
					Sleep(2);
				CHECK(bstate() == 2 && pbusy() == 1, "the worker finished; its result waits for the game thread");
				step(1);
				CHECK(bstate() == 0 && pbusy() == 0 && count_backups() == before + 1 && log_has("(manual)") && log_has("Copy: "),
					"the next frame reports it: one more backup, and the copy in the second location, both written by the worker");
				bsync(1);
			}
		}

		printf("== preview2: state classifier (S0 / S1 / S2)\n");
		{
			struct Row { const char *what; int lastsave, curop, mode, level, pend; const char *want; };
			const Row rows[] = {
				{ "m_ilastsavetype -1, idle", -1, 0, 4, 0, 0, "[state: title, profile not read yet, idle]" },
				{ "read, main menu, idle", 1, 0, 4, 0, 0, "[state: main menu, idle]" },
				{ "main menu, saving", 1, 1, 4, 0, 0, "[state: main menu, saving / loading]" },
				{ "in a level", 1, 0, 1, 1, 0, "[state: in level 9 Bordello, idle]" },
				{ "main menu, a scene pending", 1, 0, 4, 0, 1, "[state: main menu, idle]" },
			};
			for (const Row &r : rows)
			{
				at<int32_t>(pcm + 0) = r.lastsave; at<int32_t>(pcm + 0x28) = r.curop; at<int32_t>(mem(projlib) + 0xAC) = r.mode;
				at<uint32_t>(mem(scl) + 8) = r.level ? (uint32_t)lsc : 0; at<uint32_t>(mscm + 0) = r.pend;
				refresh();
				const bool s2_text = r.pend ? drew("Wait until the menu has finished loading.") && drew("not now: the menu is still loading") : true;
				CHECK(drew(r.want) && s2_text, "%s -> %s", r.what, r.want);
			}
			at<uint32_t>(mscm + 0) = 0;
			const uint32_t keep = at<uint32_t>(mem(gsl) + 4);
			at<uint32_t>(mem(gsl) + 4) = 0; refresh();
			CHECK(drew("[state: title, profile not read yet, idle]"), "GameStateLib without GameStateCtrl (scripts not started) -> title (S0)");
			at<uint32_t>(mem(gsl) + 4) = keep;
		}

		printf("== preview3 review fix: Send logs while the game saves the profile (waits; the .kpw files are read on the game thread)\n");
		{
			const std::vector<uint8_t> pv = read_file(PP), sv = read_file(SP);
			at<int32_t>(pcm + 0) = 1; at<int32_t>(pcm + 0x28) = 1; in_menu(); // main menu, the game saving
			refresh();
			const int n0 = count_reports();
			log_mark();
			draw("Send logs (make a report folder)", "", true); step(1); panel();
			CHECK(log_has("Report: the game is saving or loading the profile; the report starts when it has finished (at most 5 s).") && !log_has("Report: started") &&
				drew("(working...) (disabled)") && drew("working... waiting until the game has finished saving the profile"),
				"pressed while the game saves: the report waits; the button says working... and is disabled");
			step(3);
			CHECK(!log_has("Report: started") && count_reports() == n0, "still saving: not started yet, no folder");
			at<int32_t>(pcm + 0x28) = 0; step(1);
			CHECK(log_has("Report: started (button)"), "the game is idle again: the report starts");
			bool done = false;
			for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); step(1); panel(); done = drew("Report saved"); }
			std::string rf = newest_report(), t = report_file(rf, "REPORT.txt");
			CHECK(done && count_reports() == n0 + 1 && report_file(rf, "Profile1_PROGRESS.kpw") == std::string(pv.begin(), pv.end()) &&
				report_file(rf, "Profile1_SETTINGS.kpw") == std::string(sv.begin(), sv.end()) &&
				t.find("copied   Profile1_PROGRESS.kpw (the profile (progress), 1055 bytes) from ") != std::string::npos &&
				t.find("copied   Profile1_SETTINGS.kpw (the profile (settings), 4025 bytes) from ") != std::string::npos &&
				t.find("; read on the game thread while the game was not saving or loading the profile") != std::string::npos,
				"the two profile files read on the game thread once it was idle, written by the worker byte for byte");
			// still saving after 5 s: the worker copies them, with the change check
			at<int32_t>(pcm + 0x28) = 1;
			log_mark();
			draw("Send logs (make a report folder)", "", true); step(1);
			bool started = false;
			for (int i = 0; i < 200 && !started; ++i) { Sleep(50); step(1); started = log_has("Report: started (button)"); }
			CHECK(started && log_has("Report: the game is still saving or loading the profile after 5 s; the report thread copies the two profile files"),
				"still saving after 5 s: the report starts anyway (warning logged)");
			at<int32_t>(pcm + 0x28) = 0;
			done = false;
			for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); step(1); panel(); done = drew("Report saved"); }
			rf = newest_report(); t = report_file(rf, "REPORT.txt");
			CHECK(done && count_reports() == n0 + 2 && report_file(rf, "Profile1_PROGRESS.kpw") == std::string(pv.begin(), pv.end()) &&
				t.find("the game was still saving or loading the profile 5 s after the press: copied by the report thread") != std::string::npos,
				"the report thread copied them and REPORT.txt says why");
			CHECK(read_file(PP) == pv && read_file(SP) == sv, "the profile files are untouched");
		}

		printf("== preview2: save editor at the main menu (Route A: memory edit + the game's own command_save)\n");
		at<int32_t>(pcm + 0) = 1; at<int32_t>(pcm + 0x28) = 0; at<int32_t>(pcm + 0x08) = 1; in_menu();
		refresh();
		CHECK(drew("memory = disk: yes") && drew("[x] Nightclub##c07") && drew("[ ] Nightclub##c37") && drew("Last checkpoint##lc0: 999 Bordello CheckPoint12_beforePvsP") &&
			drew("[x] Nite Owl PICKUP_6 (Bordello)##pk015") && drew("Tutorials seen: Rorschach 8 (text 2 51 52 53 55 56 58 60)") && drew("Pending changes: 0") &&
			drew("(Review and apply...) (disabled)"), "editor shows the profile from memory: levels, checkpoints, pickups, tutorials; nothing staged");
		draw("Nightclub##c37|801 Streets of Riot CheckPoint01##lc3_801|+10##ct1|Reset tutorials seen", "Nite Owl PICKUP_6 (Bordello)##pk015", true);
		panel();
		CHECK(drew("Pending changes: 5") && drew("Co-op (P1 Nite Owl): mark Nightclub complete") && drew("Co-op (P1 Nite Owl): last checkpoint 0 -> 801") &&
			drew("Nite Owl PICKUP_6 (Bordello): lock") && drew("Tutorials seen: 8 -> 0 (reset)") && drew("Counter counters: 0 -> 10"),
			"5 changes staged and listed; nothing written yet");
		CHECK(kpw::equal(mem_read(), g_orig) && read_file(PP) == fx_prog && listops.empty(), "staging changes touches neither memory nor the file");
		draw("Review and apply...", "", true);
		draw("", "", true);
		CHECK(drew("modal 'Apply the save edits?'") && drew("Back up and save these 5 change(s)? The game writes PROGRESS.kpw itself."), "the confirmation lists the changes");
		const size_t sb0 = sbh_calls.size();
		const int nb0 = count_backups();
		log_mark();
		draw("Apply", "", true);
		frame(1); // job: idle, S1, layout, memory == base, disk round trip, auto-before-edit backup, queue
		const std::string before_edit = newest_backup();
		CHECK(count_backups() == nb0 + 1 && manifest_has(before_edit, "reason=auto-before-edit") && backup_file(before_edit, "PROGRESS.kpw") == fx_prog && listops.empty(),
			"before anything is written: the mandatory auto-before-edit backup %s (holds the file as it was)", before_edit.c_str());
		update(); // post-update queue: apply + command_save(1)
		kpw::Progress want = g_orig;
		want.complete[3] = { 7 }; want.lastcp[3] = 801; want.abil[0][1][21] = 0; want.counters[1] = 10; for (auto &v : want.tutorials) v.clear();
		const uintptr_t inner3 = list_items(at<uint32_t>(lpm + 4))[3], tut0 = list_items(at<uint32_t>(lpm + 0x1C))[0];
		CHECK(listops.size() == 2 && listops[0].ti == ti_int && listops[0].op == 9 && listops[0].a0 == 7 && listops[0].a1 == inner3 &&
			listops[1].ti == ti_int && listops[1].op == 3 && listops[1].a0 == tut0, "list ops: push_back {7, completed list 3} and clear {tutorial list 0}, both through list(integer)'s ListType");
		CHECK(kpw::equal(mem_read(), want), "memory now holds exactly the edit (in-place writes for checkpoint, pickup flag, counter)");
		CHECK(sbh_calls.size() == sb0 + 1 && sbh_calls.back().hash == 0xA46B58AC && sbh_calls.back().self == (uint32_t)gsc && argi(sbh_calls.back()) == 1 &&
			at<int32_t>(pcm + 0x28) == 1, "SendByHash(GameStateCtrl, command_save(integer) 0xA46B58AC, 1) from the post-update queue; the fake game starts saving");
		step(6);
		kpw::File ef = base_pf;
		kpw::encode_progress(ef, want, why, sizeof(why));
		const std::vector<uint8_t> want_bytes = kpw::write(ef);
		CHECK(read_file(PP) == want_bytes && log_has("Save editor: 5 change(s) applied in memory (2 list op(s)); command_save(1) -> saving") &&
			log_has("PROGRESS.kpw re-read equals the edit"), "the game's save lands; the add-on re-reads PROGRESS.kpw and finds exactly the edit (logged)");
		CHECK(log_has("Save editor: change 1/5: Co-op (P1 Nite Owl): mark Nightclub complete") && log_has("Save editor: change 3/5: Nite Owl PICKUP_6 (Bordello): lock") &&
			log_has("Save editor: change 5/5: Counter counters: 0 -> 10"), "one log line per change");
		CHECK(fg.reapply == 1 && log_has("command_reapply_settings sent"), "a pickup changed: command_reapply_settings sent afterwards");
		refresh();
		CHECK(drew("Pending changes: 0") && drew("[ ] Nite Owl PICKUP_6 (Bordello)##pk015") && drew("memory = disk: yes"), "the editor starts again from the saved result");
		{
			// review fixes: 'memory = disk' decided by the whole model; level select line with a gap; checkpoint warnings
			kpw::Progress g = mem_read();
			g.abil[0][0][3] = 1; // an ability flag that is not a pickup slot
			mem_write(g);
			refresh();
			CHECK(!drew("memory = disk: yes") && drew("Memory differs from disk") && drew("Other ability flags (not pickups, not editable here): 1 differ"),
				"memory differs from disk only in a non-pickup ability flag: not 'memory = disk: yes'; the difference is named");
			g.abil[0][0][3] = 0;
			mem_write(g);
			refresh();
			CHECK(drew("memory = disk: yes"), "put back: memory = disk again");
			draw("", "Nightclub##c07", true); panel(); // Rorschach: Nightclub unticked, Streets of Riot and Bordello stay
			CHECK(drew("-> level select offers: Nightclub, Bordello") && drew("Last checkpoint: not used by the game while Bordello is complete"),
				"a gap (Streets of Riot complete, Nightclub not): level select offers Nightclub and Bordello; the checkpoint of a save type with Bordello complete is marked unused");
			draw("930 Bordello CheckPoint04##lc3_930", "", true); panel();
			CHECK(drew("This checkpoint belongs to a later level than Streets of Riot (the last playable level)"),
				"co-op P1 Nite Owl (Nightclub complete): checkpoint 930 -> 'no checkpoint of Streets of Riot is saved' warning");
			draw("Nightclub##c37|701 Nightclub CheckPoint01##lc3_701", "", true); panel();
			CHECK(drew("This checkpoint is in Nightclub, an earlier level: picking Nightclub in level select resumes it at this checkpoint"),
				"with Nightclub complete, checkpoint 701 is in an earlier level: level select resumes it there");
			draw("Discard the changes", "", true); panel();
			CHECK(drew("Pending changes: 0"), "changes discarded");
		}

		printf("== preview2: test save without changes (PC test step 4)\n");
		{
			const std::vector<uint8_t> d0 = read_file(PP);
			const size_t lo = listops.size();
			const int nb = count_backups();
			log_mark();
			draw("Test: let the game save now without changes", "", true); draw("Save", "", true);
			step(8);
			CHECK(sbh_count(0xA46B58AC) == 2 && listops.size() == lo && read_file(PP) == d0 && count_backups() == nb + 1 &&
				log_has("test save without changes: command_save(1)") && log_has("byte-identical to before the save"),
				"backup, then the game's own save with no change: no list op, the file comes out byte-identical (logged)");
		}
		printf("== preview2: the game does not start a save -> memory reverted; save that never ends -> red, restore offered\n");
		{
			fg.save_mode = 0;
			const kpw::Progress m0 = mem_read();
			const std::vector<uint8_t> d0 = read_file(PP);
			draw("+1000##ct0", "", true); draw("Review and apply...", "", true); log_mark(); draw("Apply", "", true);
			step(25);
			CHECK(kpw::equal(mem_read(), m0) && read_file(PP) == d0 && log_has("command_save(1) did not start a save within 10 frames and PROGRESS.kpw is unchanged") &&
				log_has("Save editor: the game did not start a save (state checks); memory reverted, PROGRESS.kpw unchanged (nothing written)."),
				"no save started: the file checked too; memory put back, file unchanged (logged)");
			// review fix: a save that starts and finishes between two frames (the flag is never seen) is found by the file
			fg.save_mode = 3;
			draw("+1##ct3", "", true); draw("Review and apply...", "", true); log_mark(); draw("Apply", "", true);
			step(12);
			kpw::Progress w3 = m0;
			w3.counters[3] += 1;
			CHECK(kpw::equal(mem_read(), w3) && log_has("the game's saving flag (_icurrentoperation 1) was not seen, but PROGRESS.kpw changed") &&
				log_has("saving not seen in _icurrentoperation, found by the file") && log_has("PROGRESS.kpw re-read equals the edit") && !log_has("memory reverted"),
				"save not seen in the flag but the file changed: checked against the edit, success, memory not reverted");
			// review fix: StateSave sets the flag and leaves before Save(): nothing written -> memory reverted
			fg.save_mode = 4;
			const std::vector<uint8_t> d4 = read_file(PP);
			refresh();
			draw("+10##ct3", "", true); draw("Review and apply...", "", true); log_mark(); draw("Apply", "", true);
			step(30);
			CHECK(kpw::equal(mem_read(), w3) && read_file(PP) == d4 && log_has("the game started a save but PROGRESS.kpw was not written (sha256 unchanged); reverting memory") &&
				log_has("Save editor: the game started a save but did not write PROGRESS.kpw; memory reverted"),
				"save flag 1 then 0 without a write: 'started but did not write', memory reverted, file unchanged");
			// review fix: the write lands after the revert (serialised before it): the file holds the edit, memory does not -> red
			fg.save_mode = 5;
			refresh();
			draw("+100##ct3", "", true); draw("Review and apply...", "", true); log_mark(); draw("Apply", "", true);
			step(30);
			kpw::Progress w5 = w3;
			w5.counters[3] += 100;
			{
				kpw::File f5;
				kpw::Progress g5;
				const std::vector<uint8_t> d5 = read_file(PP);
				const bool dec = kpw::parse(d5.data(), d5.size(), kpw::kLpsId, f5, why, sizeof(why)) && kpw::decode_progress(f5, g5, why, sizeof(why));
				refresh();
				CHECK(kpw::equal(mem_read(), w3) && dec && kpw::equal(g5, w5) && log_has("PROGRESS.kpw holds the edit after all (the game saved late)") &&
					drew("Restore the backup made before the last edit (Profile1_"), "a late write after the revert: reported in red (file = edit, memory = before), backup offered");
				// review fix: while a restore is pending, the offer is greyed (it would replace the pending marker)
				draw("Restore...##b0", "", true); panel(); draw("Restore at next start", "", true); step(1); refresh();
				CHECK(pending_exists() && drew("(Finish or cancel the pending restore first.)") && drew("Restore the backup made before the last edit (Profile1_") &&
					strstr(drew_line("Restore the backup made before the last edit (Profile1_").c_str(), "(disabled)"),
					"a restore pending: 'Restore the backup made before the last edit' is greyed, with the reason");
				draw("Cancel the pending restore", "", true); draw("Remove", "", true); step(1); refresh();
				CHECK(!pending_exists() && !drew("(Finish or cancel the pending restore first.)"), "pending restore cancelled: the offer is available again");
			}
			// back to a consistent state for the next tests: the file as memory
			{
				kpw::File f = base_pf;
				kpw::encode_progress(f, mem_read(), why, sizeof(why));
				wfile(PP, kpw::write(f));
				step(1); Sleep(1100); step(1); refresh();
			}
			fg.save_mode = 2;
			draw("+1##ct2", "", true); draw("Review and apply...", "", true); log_mark(); draw("Apply", "", true);
			step(4);
			CHECK(at<int32_t>(pcm + 0x28) == 1 && !log_has("re-read equals"), "a save that does not finish: still waiting");
			Sleep(10100);
			step(1); refresh();
			CHECK(log_has("the game did not finish saving within 10 s") && drew("Restore the backup made before the last edit (Profile1_"), "after 10 s: red message, the panel offers the backup made before the edit");
			fg.save_left = -1; fg.save_mode = 1; at<int32_t>(pcm + 0x28) = 0;
			// the fake game never saved: memory holds +1 finisher; put it back by hand for the next tests
			at<int32_t>(lpm + 0x0C + 8) = 0;
			step(2);
		}

		printf("== preview2: refusals (layout, memory changed, pickup ids, file that does not round-trip)\n");
		{
			at<uint32_t>(lps + 0x28) = 0x12345678; refresh();
			CHECK(drew("layout check failed: LevelProgressState fragment id 0x12345678") && !drew("Review and apply...") && listops.size() == 2,
				"wrong LevelProgressState id: editor disabled with the reason, nothing written");
			at<uint32_t>(lps + 0x28) = 0x9B677B3B;
			at<int32_t>(mem(projlib) + 0xB4) = 3; refresh();
			CHECK(drew("g_inumsavegametypes is 3, not 4"), "save game types != 4: refused");
			at<int32_t>(mem(projlib) + 0xB4) = 4; step(1);
			make_abil_ids(1); refresh();
			CHECK(drew("expected 16..21 for both heroes: pickup editing is off") && drew("(disabled)") && drew("Nite Owl PICKUP_1 (Nightclub)##pk010 (disabled)"),
				"the game's pickup slots hold other ability ids: pickup boxes disabled");
			make_abil_ids(0); refresh();
			draw("Streets of Riot##c38", "Nightclub##c07", true); // stage two changes (one add, one removal)
			panel();
			CHECK(drew("Pending changes: 2") && drew("Co-op (P1 Nite Owl): mark Streets of Riot complete") && drew("Rorschach: mark Nightclub not complete"),
				"two changes staged (one add, one removal)");
			at<int32_t>(lpm + 0x0C) = 5; // the game changes memory meanwhile (a throw counted)
			refresh();
			CHECK(drew("The profile changed since you started editing.") && drew("(Review and apply...) (disabled)"), "memory changed under staged edits: apply disabled");
			draw("Discard the changes", "", true); at<int32_t>(lpm + 0x0C) = 0; step(1);
			const std::vector<uint8_t> keep = read_file(PP);
			std::vector<uint8_t> junk(keep.begin(), keep.begin() + 300);
			wfile(PP, junk);
			step(1); Sleep(1100); refresh();
			CHECK(drew("The editor needs a PROGRESS.kpw that parses and gives the same bytes after parse -> write") && !drew("Pending changes:"),
				"a PROGRESS.kpw that does not parse: editor refused with a clear message");
			log_mark();
			draw("Back up profile now", "", true); step(1);
			CHECK(log_has("(a file does not parse: kept raw)") && backup_file(newest_backup(), "PROGRESS.kpw") == junk, "it is still backed up (raw)");
			wfile(PP, keep);
			step(1); Sleep(1100); step(1);
		}

		printf("== preview2: a file held open with share 0 is retried (250 ms) until free\n");
		{
			HANDLE lock = CreateFileA(PP, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
			const int nb = count_backups();
			log_mark();
			draw("Back up profile now", "", true);
			for (int i = 0; i < 4; ++i) { step(1); Sleep(300); }
			CHECK(count_backups() == nb && !log_has("FAILED"), "while locked: no backup, no failure yet (retrying)");
			CloseHandle(lock);
			for (int i = 0; i < 3; ++i) { step(1); Sleep(300); }
			CHECK(count_backups() == nb + 1 && log_has("(manual)"), "after the lock is released the backup is made");
		}

		printf("== preview2: restore at the main menu (files replaced, then the game's own command_load 0 and 1, memory verified)\n");
		{
			// the profile now holds the edited progress; restore the first (automatic) backup
			const std::vector<uint8_t> cur = read_file(PP);
			at<uint32_t>(ssm + 4) ^= 0x00100000; // a different brightness in memory, so the SETTINGS reload is visible
			refresh();
			draw(("Restore...##b" + std::to_string(count_backups() - 1)).c_str(), "", true);
			panel();
			CHECK(drew("modal 'Restore backup?'") && drew("(o) PROGRESS.kpw and SETTINGS.kpw##rm") && drew("Backup: done R[7,8,9] N[7,8,9] C1[7,8,9] C2[] | cp 999/999/999/0") &&
				drew("  Co-op (P1 Nite Owl): mark Nightclub not complete") && drew("Main menu: the files are replaced, then the game re-reads them"),
				"restore dialog: file choice, both summaries, the change list, what will happen");
			const int nb = count_backups();
			const size_t sb = sbh_calls.size();
			log_mark();
			draw("Restore", "", true);
			frame(1);
			CHECK(pending_exists() && read_file(PP) == fx_prog && read_file(SP) == fx_set && count_backups() == nb + 1 &&
				manifest_has(newest_backup(), "reason=auto-before-restore") && backup_file(newest_backup(), "PROGRESS.kpw") == cur,
				"step 1-3: restore armed, auto-before-restore backup of the current files, both files replaced atomically");
			step(40);
			CHECK(sbh_count(0x4A1C335C) == 2 && sbh_calls.size() >= sb + 2 && argi(sbh_calls[sb]) == 0 && argi(sbh_calls[sb + 1]) == 1,
				"the game's own command_load(0) then command_load(1) (SendByHash 0x4A1C335C)");
			CHECK(kpw::equal(mem_read(), g_orig) && !pending_exists() && log_has("Restore (main menu): files replaced; game reload SETTINGS ok") &&
				log_has("PROGRESS ok") && log_has("memory equals backup. Done."), "memory equals the backup; the pending marker is removed; logged");
		}

		printf("== preview2: restore at the main menu that cannot be verified -> stays armed, then runs at the next start\n");
		{
			fg.load_mode = 0;
			const std::string target = newest_backup(); // auto-before-restore: the edited progress
			refresh();
			draw("Restore...##b0", "", true); draw("PROGRESS.kpw only##rm", "", true); log_mark(); draw("Restore", "", true);
			step(12);
			refresh();
			CHECK(log_has("Restore NOT verified: command_load(1) did not start a load") && pending_exists() && read_file(PP) == backup_file(target, "PROGRESS.kpw") &&
				read_file(SP) == fx_set, "load did not start: red message, the file is restored on disk, the restore stays armed (PROGRESS only)");
			CHECK(drew("Restore pending: ") && drew("(PROGRESS.kpw only)") && drew("A restore is pending: the editor is off"), "panel: pending restore shown, editor off");
			// the game then saves its memory over the restored file (what the warning is about), the user quits, a new start
			fg.load_mode = 1;
			wfile(PP, fx_prog);
			uninit(addon, stub);
			at<int32_t>(pcm + 0) = -1; at<int32_t>(pcm + 0x28) = 0;
			log_mark();
			start();
			step(1);
			CHECK(log_has("Profile: a restore of ") && log_has("is pending") && log_has("the profile files are as they were then") && log_has("Restore (title screen, profile not read yet)") &&
				read_file(PP) == backup_file(target, "PROGRESS.kpw") && !pending_exists(), "next start, title screen: the pending restore runs before the game reads the profile, marker removed");
			CHECK(log_has("Backup skipped: profile unchanged since") || log_has("(auto-session)"), "the session backup follows (deduped against the restore's own backup when equal)");
		}

		printf("== preview2 review fix: SETTINGS with a sensitivity of 0 (the game's load makes it 5) still verifies\n");
		{
			at<int32_t>(pcm + 0) = 1; at<int32_t>(pcm + 0x28) = 0; in_menu(); step(1); refresh();
			kpw::File f0 = base_sf;
			f0.recs[kpw::find(f0, 12)].w[0] = 0; // m_imousesensitivity 0 (slider range 0..10)
			wfile(SP, kpw::write(f0));
			draw("Back up profile now", "", true); step(1);
			const std::string zero = newest_backup();
			wfile(SP, fx_set);
			step(1); Sleep(1100); refresh();
			CHECK(backup_file(zero, "SETTINGS.kpw") == kpw::write(f0), "a backup whose SETTINGS.kpw has mouse sensitivity 0 (%s)", zero.c_str());
			draw("Restore...##b0", "", true); draw("SETTINGS.kpw only##rm", "", true); log_mark(); draw("Restore", "", true);
			step(30);
			CHECK(at<uint32_t>(ssm + 0x30) == 5 && log_has("memory equals backup. Done.") && !pending_exists() && read_file(SP) == kpw::write(f0),
				"restored at the main menu: the game's load turns 0 into 5 (and recomputes +0x34); the check expects that, verified, marker removed");
			wfile(SP, fx_set);
			step(1); Sleep(1100); step(1);
		}

		printf("== preview2: in a level: restore refused, 'Restore at next start' armed and cancelled\n");
		{
			at<int32_t>(pcm + 0) = 1; in_level(); refresh();
			draw("Restore...##b0", "", true); panel();
			CHECK(drew("Not now: not in the main menu (in level 9 Bordello)") && drew("(Restore) (disabled)"), "restore dialog in a level: Restore greyed with the reason");
			const std::vector<uint8_t> p0 = read_file(PP);
			draw("Restore at next start", "", true); step(1); refresh();
			CHECK(pending_exists() && read_file(PP) == p0 && drew("Restore pending: "), "'Restore at next start' only arms the marker; files untouched");
			CHECK(drew("Profile: a restore of ") && drew("is pending; it runs at the next start, before the game reads the profile. See 'Profile: backups and save editor'."),
				"review fix: the pending restore is shown at the top of the overlay");
			CHECK(drew("(Run the pending restore now (main menu)) (disabled)") && !drew("(Cancel the pending restore) (disabled)"),
				"in a level: Run is greyed, Cancel is not");
			draw("Cancel the pending restore", "", true); draw("Remove", "", true); step(1);
			CHECK(!pending_exists() && read_file(PP) == p0 && log_has("Pending restore cancelled"), "cancelled: marker removed, files untouched");
		}

		printf("== preview2 review fix: a pending restore runs by itself only if the profile is unchanged since it was armed\n");
		{
			auto shahex = [](const std::vector<uint8_t> &d) { sha256::Ctx c; sha256::init(c); sha256::update(c, d.data(), d.size()); char h[65]; sha256::final_hex(c, h); return std::string(h); };
			auto marker = [&](const std::string &backup, int mask, int raw, const std::string &pre1, const std::string &pre2, int attempts) {
				const std::string t = "watchmen_menu_restore_pending=1\r\nbackup=" + backup + "\r\nmask=" + std::to_string(mask) + "\r\nallow_raw=" + std::to_string(raw) +
					"\r\nfile1_sha256=" + shahex(backup_file(backup, "PROGRESS.kpw")) + "\r\nfile2_sha256=" + shahex(backup_file(backup, "SETTINGS.kpw")) + "\r\npre1=" + pre1 +
					"\r\npre2=" + pre2 + "\r\nattempts=" + std::to_string(attempts) + "\r\narmed_local=2026-10-09 12:00:00\r\n";
				wfile("pf\\SaveData\\watchmen_menu_backups\\RESTORE_PENDING.txt", std::vector<uint8_t>(t.begin(), t.end())); };
			auto restart_title = [&]() { uninit(addon, stub); at<int32_t>(pcm + 0) = -1; at<int32_t>(pcm + 0x28) = 0; in_menu(); log_mark(); start(); step(1); };
			auto restart_menu = [&]() { uninit(addon, stub); at<int32_t>(pcm + 0) = 1; at<int32_t>(pcm + 0x28) = 0; in_menu(); log_mark(); start(); step(1); };
			// (a) armed in a level, then a checkpoint save, then quit: next start asks, the files are not touched
			kpw::Progress ga = g_orig;
			ga.counters[1] = 11; // a distinct progress A, backed up: the restore target
			kpw::File fa = base_pf;
			kpw::encode_progress(fa, ga, why, sizeof(why));
			wfile(PP, kpw::write(fa));
			step(1); Sleep(1100); refresh();
			draw("Back up profile now", "", true); step(1);
			const std::string target = newest_backup();
			at<int32_t>(pcm + 0) = 1; in_level(); refresh();
			draw("Restore...##b0", "", true); panel(); draw("Restore at next start", "", true); step(1);
			CHECK(pending_exists(), "armed in a level (%s)", target.c_str());
			kpw::Progress gs = g_orig;
			gs.counters[0] = 77; // the game's checkpoint save writes newer progress
			kpw::File fs = base_pf;
			kpw::encode_progress(fs, gs, why, sizeof(why));
			const std::vector<uint8_t> newer = kpw::write(fs);
			wfile(PP, newer);
			restart_title();
			refresh();
			CHECK(log_has("NOT run automatically: PROGRESS.kpw changed since the restore was armed") && read_file(PP) == newer && pending_exists() &&
				drew("waits for your decision") && drew("Not run by itself at this start: PROGRESS.kpw changed since the restore was armed"),
				"next start after a checkpoint save: NOT restored by itself (red at the top and in the section), files untouched, marker kept");
			draw("Run the pending restore now (title screen)", "", true); step(1);
			CHECK(read_file(PP) == backup_file(target, "PROGRESS.kpw") && !pending_exists() && log_has("confirmed in the panel") && log_has("Restore (title screen, profile not read yet)") &&
				backup_file(newest_backup(), "PROGRESS.kpw") == newer, "'Run the pending restore now' at the title: restored, marker removed, the newer progress kept in the auto-before-restore backup");
			// (b) the files already hold the backup: only the marker is removed
			marker(target, 1, 0, "0000", "0000", 0);
			restart_title();
			CHECK(log_has("the profile files already hold that backup (restored earlier); nothing to do, marker removed") && !pending_exists() &&
				read_file(PP) == backup_file(target, "PROGRESS.kpw"), "a marker whose backup is already in place: nothing replaced, marker removed");
			// (c) raw and (d) already attempted: never by themselves
			const std::string pcur = shahex(read_file(PP)), scur = shahex(read_file(SP));
			const std::string other = first; // the first automatic backup (original progress)
			marker(other, 1, 1, pcur, scur, 0);
			restart_title();
			CHECK(log_has("raw restores never run by themselves") && read_file(PP) == backup_file(target, "PROGRESS.kpw") && pending_exists(), "raw marker: asks, files untouched");
			marker(other, 1, 0, pcur, scur, 1);
			restart_title();
			CHECK(log_has("it was already started at an earlier start (1 time(s))") && read_file(PP) == backup_file(target, "PROGRESS.kpw") && pending_exists(),
				"attempts=1 (it ran at an earlier start): asks, files untouched");
			// (e) unchanged since armed: runs, and counts the attempt in the marker before replacing
			marker(other, 1, 0, pcur, scur, 0);
			HANDLE hm = CreateFileA("pf\\SaveData\\watchmen_menu_backups\\RESTORE_PENDING.txt", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
			restart_title();
			CloseHandle(hm);
			CHECK(log_has("could not be updated") && read_file(PP) == backup_file(target, "PROGRESS.kpw") && pending_exists(),
				"a marker held open by another program (cannot be updated or deleted): the restore is NOT run, files untouched");
			restart_title();
			CHECK(log_has("the profile files are as they were then; restoring now") && read_file(PP) == backup_file(other, "PROGRESS.kpw") && !pending_exists(),
				"unchanged since armed: restored at the title screen, marker removed");
			// (f) main menu: the marker cannot be removed after a verified restore -> red, and the next start only clears it
			restart_menu();
			refresh();
			draw("Restore...##b1", "", true); draw("PROGRESS.kpw only##rm", "", true); log_mark(); draw("Restore", "", true);
			frame(1);
			HANDLE hm2 = CreateFileA("pf\\SaveData\\watchmen_menu_backups\\RESTORE_PENDING.txt", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
			step(30);
			CloseHandle(hm2);
			CHECK(hm2 != INVALID_HANDLE_VALUE && log_has("memory equals backup. Done.") && log_has("RESTORE_PENDING.txt could NOT be removed") && pending_exists(),
				"verified main-menu restore, marker held by another program: red 'could NOT be removed' instead of the plain success text");
			const std::vector<uint8_t> now_p = read_file(PP);
			restart_title();
			CHECK(log_has("already hold that backup") && !pending_exists() && read_file(PP) == now_p, "next start: the files already hold the backup -> only the marker is removed");
			// (g) main menu, SETTINGS.kpw held by another program: PROGRESS replaced, SETTINGS not -> 'FAILED half-way', quit now, marker kept
			std::vector<uint8_t> s2 = fx_set;
			s2[200] ^= 0x10; // settings no backup holds
			wfile(SP, s2);
			restart_menu();
			refresh();
			HANDLE hs = CreateFileA(SP, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
			draw("Restore...##b2", "", true); log_mark(); draw("Restore", "", true);
			frame(1);
			CloseHandle(hs);
			CHECK(log_has("FAILED half-way") && log_has("PROGRESS.kpw on disk WAS replaced") && log_has("Quit now with the game's own Quit") && pending_exists(),
				"half-way failure at the main menu: the message says PROGRESS was replaced and to quit now; marker kept");
			restart_title();
			CHECK(log_has("the profile files are as they were then; restoring now") && !pending_exists() && log_has("Restore (title screen"),
				"next start: PROGRESS already holds the backup, SETTINGS is as it was -> finished by itself, marker removed");
			CHECK(read_file(SP) != s2, "SETTINGS.kpw restored too");
			wfile(SP, fx_set);
			at<int32_t>(pcm + 0) = 1; in_menu(); step(1);
		}

		printf("== preview2: file mode at the title screen (Route B, the C++ writer)\n");
		{
			at<int32_t>(pcm + 0) = -1; in_menu(); step(1);
			wfile(PP, fx_prog); step(1); Sleep(1100); refresh();
			draw("File mode at the title screen (editor_file_mode; writes PROGRESS.kpw before the game reads it)", "", true); refresh();
			CHECK(drew("File mode: the game has not read the profile yet") && drew("Pending changes: 0"), "file mode: the editor uses the file");
			draw("Nightclub##c37", "Rorschach PICKUP_1 (Nightclub)##pk000", true); draw("Review and apply...", "", true);
			panel();
			CHECK(drew("Back up and write these 2 change(s) to PROGRESS.kpw? The game reads it when you press Start."), "confirmation for the file write");
			const int nb = count_backups();
			log_mark();
			draw("Apply", "", true); step(1);
			kpw::Progress w2 = g_orig;
			w2.abil[0][0][15] = 0; w2.complete[3] = { 7 };
			kpw::File f2 = base_pf;
			kpw::encode_progress(f2, w2, why, sizeof(why));
			CHECK(read_file(PP) == kpw::write(f2) && count_backups() == nb + 1 && backup_file(newest_backup(), "PROGRESS.kpw") == fx_prog &&
				log_has("Save editor (file mode, title screen): 2 change(s) written to PROGRESS.kpw") && GetFileAttributesA("pf\\SaveData\\Profile1\\PROGRESS.kpw.wmnew") == INVALID_FILE_ATTRIBUTES,
				"auto-before-edit backup, then PROGRESS.kpw replaced atomically with exactly the edit; no temp left");
			CHECK(sbh_count(0xA46B58AC) == 7 && read_file(SP) == fx_set, "no game command in file mode; SETTINGS.kpw never written by an edit");
			close_menu();
			CHECK(ini_has("[profile]\r\nprofile_dir=") && ini_has("editor_file_mode=1\r\n") && ini_has("backup_on_start=1\r\n") && ini_has("backup_copy=1\r\n") &&
				ini_has("backup_copy_dir="), "the [profile] keys are saved in watchmen_menu.ini");
		}

		printf("== preview2 review fixes: second backup location, both profile files deleted\n");
		{
			auto count_copies = []() {
				int n = 0; WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA("pf\\copies\\WatchmenMenu\\backups\\*", &fd);
				if (h == INVALID_HANDLE_VALUE) return 0;
				do n += (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != '.'; while (FindNextFileA(h, &fd));
				FindClose(h); return n; };
			CHECK(count_copies() == count_backups() && count_copies() > 10, "every backup also went to the second location (%d copies, %d next to the profile)",
				count_copies(), count_backups());
			// the copy next to the profile of the newest backup is deleted (as by an uninstall): still listed and restorable
			const std::string nb = newest_backup();
			const std::string d = "pf\\SaveData\\watchmen_menu_backups\\" + nb;
			for (const char *f : { "PROGRESS.kpw", "SETTINGS.kpw", "manifest.txt" }) DeleteFileA((d + "\\" + f).c_str());
			RemoveDirectoryA(d.c_str());
			at<int32_t>(pcm + 0) = -1; in_menu(); step(1); draw("Read the backups list again", "", true); step(1); refresh();
			CHECK(drew("(only in the second location)") && drew("Copies outside the game folder: ") && drew("they survive an uninstall"),
				"a backup whose folder next to the profile is gone is listed from the second location");
			// both profile files deleted, the add-on started again at the title screen
			DeleteFileA(PP); DeleteFileA(SP);
			uninit(addon, stub);
			at<int32_t>(pcm + 0) = -1; at<int32_t>(pcm + 0x28) = 0; in_menu();
			log_mark(); start(); step(1); refresh();
			CHECK(log_has("the folder holds no profile file, backups exist") && log_has("Backup (auto-session): nothing to back up") &&
				drew("The profile folder holds no PROGRESS.kpw or SETTINGS.kpw"), "both files deleted: the folder is still accepted (backups exist), the panel says how to recover");
			draw("Restore...##b0", "", true); log_mark(); draw("Restore", "", true); step(1);
			CHECK(read_file(PP) == read_file(("pf\\copies\\WatchmenMenu\\backups\\" + nb + "\\PROGRESS.kpw").c_str()) && !read_file(SP).empty() &&
				log_has("(none: the profile folder held no profile file)") && log_has("(the copy in the second location)"),
				"restore into the empty folder from the second location: both files back, no backup needed first");
		}
		uninit(addon, stub);
		fk_sbh_profile = nullptr;
		at<uint32_t>(mem(gsc) + 0x00) = 0; at<uint32_t>(mem(gsc) + 0x0C) = 0;
	}
	del_ini();

	printf("== last load: Dominatrix_3 files whose manifest names a known-defective build (v0.1.4 warning)\n");
	CHECK(use_fixture("d3_defect"), "fixture d3_defect in place");
	log_mark();
	CHECK(init(addon, stub), "AddonInit returned true");
	present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
	draw("", "", true);
	CHECK(drew("Watchmen Menu 0.2.0 - everything is OFF unless you tick it or it was restored from watchmen_menu.ini.") && log_has("watchmen_menu 0.2.0 loaded into "), "version 0.2.0-preview16 in the menu title and the log");
	CHECK(!drew(kD3DefectLine), "no warning before the files are checked");
	log_mark();
	tick(kBordello);
	draw("", "", true);
	CHECK(log_has("FileBuffer hook at 0x440E45 kept from the earlier load") && log_has("Dominatrix_3: armed"), "files accepted and armed (still used)");
	CHECK(drew(kD3DefectLine) &&
		log_has("WARN  | Dominatrix_3: manifest sha256: bordello_d3.block_h_z is the v0.1.3 / July build (Dominatrix_5 cut at character 324: white hands); "
			"these Dominatrix_3 files cut Dominatrix_5's skin settings (white hands); install the 0.1.4 watchmen_menu_data. They are still used."),
		"manifest sha256 818a24d3... (v0.1.3 / July build): yellow line in the Bordello section and one WARN line");
	draw("Verify Dominatrix_3 files (SHA-256)", "", true);
	frame(1);
	done = false;
	for (int i = 0; i < 300 && !done; ++i) { Sleep(50); frame(1); done = log_has("SHA-256 mismatch for bordello_d3.block_h_z"); }
	draw("", "", true);
	CHECK(done && !drew(kD3DefectLine), "the SHA-256 check computes the files' real sha256 (not a defective build): warning cleared, mismatch handled as before");
	untick(kBordello);
	uninit(addon, stub);

	printf("== 0.2.0-preview7 (MIN-11): every multi-site installer is all-or-none at every site position (wm_test_fail_code_write_at)\n");
	{
		del_ini();
		log_mark();
		CHECK(init(addon, stub), "AddonInit returned true");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		at<int32_t>(mem(projlib) + 0xAC) = 1; at<uint32_t>(mem(scl) + 8) = (uint32_t)lsc; at<uint32_t>(mscm + 0) = 0; at<int32_t>(mscm + 0x40) = 0;
		hp(ror) = 60.0f; hp(nite) = 90.0f;
		frame(2);
		struct Grp { const char *name, *box, *pre; std::vector<const game::Signature *> sigs; const char *fail_log, *ok_log; };
		const std::vector<Grp> grps = {
			{ "passive enemies (3 sites)", kIdle, nullptr, { &game::kSigSetAggressive, &game::kSigSetAIState, &game::kSigEvalRead },
				"Passive enemies: writing the code hooks failed; none left in place.", "Passive enemies: code hooks installed" },
			{ "rage / charge (6 sites)", "Infinite rage / charge (meters never go down)", nullptr, { &game::kSigAddRage, &game::kSigAddElec, &game::kSigCostGrenade1,
				&game::kSigCostGrenade2, &game::kSigCostArmour1, &game::kSigCostArmour2 },
				"Infinite rage / charge: writing the code hooks failed at 0x", "Infinite rage / charge: code hooks installed" },
			{ "never attack (4 sites)", kNever, nullptr, { &game::kSigReqAttack, &game::kSigMayAttack, &game::kSigDelayedCounter, &game::kSigExecuteAttack },
				"Never attack: writing the hooks failed after ", "Never attack: hooks installed" },
			{ "ragdolls (3 sites)", "Keep dead bodies as ragdolls (experimental)", nullptr, { &game::kSigDeadRest, &game::kSigDeadLod, &game::kSigDeadUber },
				"Ragdolls: NOT patched: the write at 0x", "Ragdolls: kept as physics" },
			{ "finisher / combo / throw sinks (3 sites)", "Also count finishers, stomps, throws and named combos (experimental; 3 code hooks)", "Count session stats",
				{ &game::kSigLogFinisher, &game::kSigLogCombo, &game::kSigAchThrown },
				"Finisher / combo counts unavailable: writing the hooks failed after ", "Finisher / combo counts: hooks installed" },
			{ "practice react gate (1 site)", "Practice mode: enemies stand still and take hits (experimental)", nullptr, { &game::kSigEnemyReact },
				"Practice: react gate NOT installed: the code write at 0x721958 failed.", "Practice: react gate installed" },
		};
		auto all_orig = [&](const Grp &g) { bool o = true; for (auto *sg : g.sigs) o &= code_is(sg->va, sg->bytes, 16); return o; };
		auto none_orig = [&](const Grp &g) { bool o = true; for (auto *sg : g.sigs) o &= !code_is(sg->va, sg->bytes, 16); return o; };
		{ // build 8 (review A7): an install write AND the rollback write after it fail (passive group: write 2 installs SetAIState,
		  // write 3 puts SetAggressive back): the log says what is left; the next start's stale-hook cleanup puts it back
			auto fail_mask = (void (*)(uint32_t))GetProcAddress(addon, "wm_test_fail_code_write_mask");
			const Grp &g = grps[0];
			if (fail_mask) fail_mask(0x6);
			log_mark();
			tick(g.box);
			if (fail_mask) fail_mask(0);
			const bool left1 = !code_is(g.sigs[0]->va, g.sigs[0]->bytes, 16) && code_is(g.sigs[1]->va, g.sigs[1]->bytes, 16) &&
				code_is(g.sigs[2]->va, g.sigs[2]->bytes, 16);
			const bool said = log_has("Passive enemies: writing the code hooks failed and 1 site(s) could not be put back either");
			untick(g.box);
			uninit(addon, stub);
			log_mark();
			const bool re = init(addon, stub);
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
			frame(2);
			const bool back = all_orig(g) && log_has("Found 1 passive-enemies code hook(s) of this add-on from an earlier load; original bytes restored.");
			CHECK(fail_mask && left1 && said && re && back,
				"build 8 (A7): install write 2 and rollback write 3 failing: SetAggressive keeps the add-on's jump (the others the game's bytes), the log "
				"says 1 site could not be put back; the next AddonInit's stale-hook cleanup restores it");
		}
		{ // build 10 (build-8 review leftover): the other multi-site groups say what a failed rollback left, as the passive group does
			auto fail_mask = (void (*)(uint32_t))GetProcAddress(addon, "wm_test_fail_code_write_mask");
			const char *said_txt[] = { nullptr,
				"Infinite rage / charge: writing the code hooks failed at 0x",
				"Never attack: writing the hooks failed after 1 of 4; 1 site(s) could not be put back either: they pass through to the game",
				"Ragdolls: NOT patched: the write at 0x6BB81B failed; 1 site(s) could not be put back either: they keep the add-on's patch",
				"Finisher / combo counts unavailable: writing the hooks failed after 1 of 3; 1 site(s) could not be put back either: they pass through" };
			for (int gi = 1; gi <= 4; ++gi)
			{
				const Grp &g = grps[gi];
				if (g.pre) tick(g.pre);
				if (fail_mask) fail_mask(0x6);
				log_mark();
				tick(g.box);
				if (fail_mask) fail_mask(0);
				// the site the failed rollback left still differs (the ragdoll signature windows overlap, so the others are
				// not checked one by one here; the log line says how many sites are left)
				const bool left1 = !all_orig(g);
				const bool said = log_has(said_txt[gi]) && log_has("1 site(s) could not be put back either") && !log_has("none left in place");
				untick(g.box);
				if (g.pre) untick(g.pre);
				uninit(addon, stub);
				log_mark();
				const bool re = init(addon, stub);
				present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
				open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
				frame(2);
				const bool back = all_orig(g);
				CHECK(fail_mask && left1 && said && re && back,
					"build 10: %s: install write 2 and rollback write 3 failing: a site keeps the add-on's patch, the log says 1 site could not be put "
					"back (not 'none left in place'); the next AddonInit's stale-patch cleanup restores it", g.name);
			}
		}
		for (const Grp &g : grps)
		{
			if (g.pre) tick(g.pre);
			const int n = (int)g.sigs.size();
			bool rolled_back = all_orig(g), logged = true;
			for (int k = 1; k <= n; ++k)
			{
				fail_cw(k);
				log_mark();
				tick(g.box);
				fail_cw(0);
				const bool back = all_orig(g), said = log_has(g.fail_log) && !log_has(g.ok_log);
				if (!back || !said)
					printf("  [fault] %s, write %d of %d failing: sites back %d, logged %d\n", g.name, k, n, (int)back, (int)said);
				rolled_back &= back;
				logged &= said;
				untick(g.box);
			}
			log_mark();
			tick(g.box);
			const bool installed = none_orig(g) && log_has(g.ok_log);
			untick(g.box);
			if (g.pre) untick(g.pre);
			CHECK(rolled_back && logged && installed,
				"0.2.0-preview7 (MIN-11): %s: with write k = 1..%d failing, every site holds the game's bytes again and the log says why; ticked again without "
				"the fault, all %d are installed", g.name, n, n);
		}
		uninit(addon, stub);
		bool restored = true;
		for (const Grp &g : grps) restored &= all_orig(g);
		CHECK(restored, "AddonUninit (or the box off, for the ragdoll patch) put every site back");
	}

	printf("== 0.2.0-preview7 (MIN-13): a long install path: the settings file and watchmen_menu.log are off, with the reason\n");
	{
		// the self-test build takes the add-on's file name from WM_SELFTEST_MODULE_PATH (Wine's own MAX_PATH handling is not under test):
		// a 250-character name whose folder has 243 characters -> watchmen_menu.log would need 261, watchmen_menu.ini(.tmp) 265 (> 259)
		auto rs_log_has = (int (*)(const char *))GetProcAddress(stub, "Stub_RsLogHas");
		CHECK(rs_log_has != nullptr, "MIN-13: stub control Stub_RsLogHas found");
		std::string lp = "C:\\Games\\";
		while (lp.size() < 243) lp += 'L';
		lp += "\\wm.dll";
		SetEnvironmentVariableA("WM_SELFTEST_MODULE_PATH", lp.c_str());
		del_ini();
		const size_t log0 = log_text().size();
		CHECK(lp.size() == 250 && init(addon, stub), "MIN-13: AddonInit with a 250-character add-on path returned true");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		frame(2);
		draw("Invulnerable heroes", "", true); frame(1);
		open_overlay(nullptr, true, 0); open_overlay(nullptr, false, 0); frame(1); // a save request
		draw("", "Invulnerable heroes", true); frame(1);
		draw("", "", true);
		CHECK(drew("Settings file: (no path) (settings file disabled: the install path is too long (265 characters; Windows allows 259))"),
			"MIN-13: the panel says why the settings file is off (build 6: 'Settings file: (no path) (not read)')");
		CHECK(drew("Log file: (could not open)"),
			"MIN-13: the panel's log line says '(could not open)', not the path of the earlier load (the add-on is pinned, its statics survive)");
		CHECK(rs_log_has && rs_log_has("[watchmen_menu] watchmen_menu.log disabled: the install path is too long (261 characters; Windows allows 259)") == 1 &&
			rs_log_has("[watchmen_menu] Settings: settings file disabled: the install path is too long (265 characters; Windows allows 259); "
				"the menu works, but nothing is saved or restored.") == 1,
			"MIN-13: ReShade.log has one warning for the log file and one WARN for the settings file (through wlog's mirror, with watchmen_menu.log off)");
		CHECK(GetFileAttributesA("watchmen_menu.ini") == INVALID_FILE_ATTRIBUTES && GetFileAttributesA("watchmen_menu.ini.tmp") == INVALID_FILE_ATTRIBUTES &&
			log_text().size() == log0, "MIN-13: nothing written: no watchmen_menu.ini after a save request, watchmen_menu.log not written during this load");
		uninit(addon, stub);
		SetEnvironmentVariableA("WM_SELFTEST_MODULE_PATH", nullptr);
		log_mark();
		CHECK(init(addon, stub) && log_has("watchmen_menu 0.2.0 loaded into ") && rs_log_has &&
			rs_log_has("watchmen_menu.log disabled") == 1, "MIN-13: the next load with the normal path logs again (the ReShade.log warning stays once per session)");
		uninit(addon, stub);
	}

	printf("== 0.2.0-preview7 (MIN-11, MIN-14): header / stream pairs on a loader thread while the box is toggled across loads, then AddonUninit\n");
	{
		const char *good = have_real ? "d3_real" : "d3_valid";
		CHECK(use_fixture(good), "fixture %s in place", good);
		del_ini();
		log_mark();
		CHECK(init(addon, stub), "AddonInit returned true");
		present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		open_overlay = (OpenOverlay_t)get_event((uint32_t)reshade::addon_event::reshade_open_overlay);
		at<int32_t>(mem(projlib) + 0xAC) = 4; // build 11: at the main menu, so each box change applies at once
		frame(1);
		tick(kBordello);
		CHECK(log_has("Dominatrix_3: armed"), "the D3 files validated, armed");
		D3Thr *dt = new D3Thr();
		dt->want_h = want_h;
		dt->want_s = want_s;
		const long c_hd = counter("h_d3"), c_ho = counter("h_orig"), c_sd = counter("s_d3"), c_so = counter("s_orig");
		HANDLE th = CreateThread(nullptr, 0, &d3_thread, dt, 0, nullptr);
		const ULONGLONG t_end = GetTickCount64() + 2000;
		int toggles = 0;
		bool on = true;
		while (GetTickCount64() < t_end)
		{
			on = !on;
			if (on) tick(kBordello); else untick(kBordello);
			if (++toggles % 3 == 0) load_edge();
		}
		log_mark();
		uninit(addon, stub); // the thread keeps opening meanwhile
		Sleep(200);
		InterlockedExchange(&dt->stop, 1);
		const bool joined = WaitForSingleObject(th, 20000) == WAIT_OBJECT_0;
		CloseHandle(th);
		const long hd = counter("h_d3") - c_hd, ho = counter("h_orig") - c_ho, sd = counter("s_d3") - c_sd, so = counter("s_orig") - c_so;
		printf("  info : loader thread: %ld header + 3 stream groups (%ld D3, %ld game.naz), %ld mismatched streams, %ld other; %d toggles\n",
			dt->groups, dt->h_d3, dt->h_orig, dt->bad, dt->other, toggles);
		CHECK(joined && dt->groups > 10 && dt->h_d3 > 0 && dt->h_orig > 0 && dt->bad == 0 && dt->other == 0,
			"inside every header + 3 streams group the streams come from the same build as the header (%ld groups, D3 and game.naz both seen)", dt->groups);
		CHECK(hd == dt->h_d3 && ho == dt->h_orig && sd == dt->s_d3 && so == dt->s_orig && sd == 3 * dt->h_d3 && so == 3 * dt->h_orig,
			"the hook's counters add up: headers %ld + %ld, streams %ld + %ld (3 per header)", hd, ho, sd, so);
		uint8_t obj[0x60];
		const char *ph = call_ctor_ts(obj, kHeaderName, 0x21), *ps = call_ctor_ts(obj, kStreamName, 0x21);
		CHECK(ph == kHeaderName && ps == kStreamName && at<uint8_t>(game::kFileBufferCtor) == 0xE9,
			"after AddonUninit (disarmed, no load generation any more): header and stream from game.naz as before 0.2.0-preview7; the detour stays");
		CHECK(init(addon, stub), "AddonInit (to release the D3 files with latch 0)");
		uninit(addon, stub);
	}
	printf("== build 11: crash logger (a CRASH line and one minidump; the exception goes on to the next handler unchanged)\n");
	{
		DeleteFileA("watchmen_menu_crash.dmp");
		log_mark();
		CHECK(init(addon, stub) && log_has("Crash logger: on; a crash writes a CRASH line here and watchmen_menu_crash.dmp next to this log; hang watchdog on ("),
			"AddonInit: 'Crash logger: on' with the minidump path and the hang watchdog");
		PVOID h = AddVectoredExceptionHandler(0, &host_resume_veh);
		volatile uintptr_t bad = 0x10;
		reinterpret_cast<void (*)()>(bad)();
		reinterpret_cast<void (*)()>(bad)();
		RemoveVectoredExceptionHandler(h);
		const std::string t = log_text().substr(g_log_mark);
		size_t n = 0;
		for (size_t p = t.find("CRASH?"); p != std::string::npos; p = t.find("CRASH?", p + 1)) ++n;
		CHECK(log_has("| ERROR | CRASH? (first chance; the game may still handle it): access violation (0xC0000005) executing 0x00000010 at 0x00000010 (no module), thread ") &&
			log_has("; no add-on step was running (the game's own code). eax=") && log_has(" Stack: host") && n == 2,
			"each fault: one CRASH? line (code, the faulting address, no add-on step, registers, the host's return address on the stack): %u lines", (unsigned)n);
		// 0.2.0-preview15 (review MINOR-1): first-chance lines write no minidump; the last-chance filter writes it, after its line
		CHECK(t.find("Minidump: ") == std::string::npos && GetFileAttributesA("watchmen_menu_crash.dmp") == INVALID_FILE_ATTRIBUTES,
			"build 15: the two first-chance lines wrote no minidump (a fault the game handles costs nothing)");
		auto filt = (LONG(*)(EXCEPTION_POINTERS *))GetProcAddress(addon, "wm_test_crash_filter");
		CHECK(filt != nullptr, "test control wm_test_crash_filter found");
		if (filt)
		{
			EXCEPTION_RECORD er = {};
			er.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
			er.ExceptionAddress = reinterpret_cast<PVOID>(0x20);
			er.NumberParameters = 2;
			er.ExceptionInformation[0] = 8;
			er.ExceptionInformation[1] = 0x20;
			CONTEXT cx = {};
			RtlCaptureContext(&cx);
			EXCEPTION_POINTERS ep = { &er, &cx };
			log_mark();
			const LONG r1 = filt(&ep);
			const LONG r2 = filt(&ep);
			const std::string u = log_text().substr(g_log_mark);
			const bool dump = GetFileAttributesA("watchmen_menu_crash.dmp") != INVALID_FILE_ATTRIBUTES;
			const size_t c1 = u.find("| ERROR | CRASH (unhandled): the game closes now: access violation (0xC0000005) executing 0x00000020 at 0x00000020 (no module)");
			const size_t m1 = u.find("| ERROR | CRASH: Minidump: ");
			const size_t c2 = u.find("| ERROR | CRASH (unhandled, the same exception as the line above): the game closes now");
			const size_t m2 = m1 == std::string::npos ? m1 : u.find("Minidump: ", m1 + 20);
			CHECK(r1 == EXCEPTION_CONTINUE_SEARCH && r2 == EXCEPTION_CONTINUE_SEARCH && c1 != std::string::npos && m1 != std::string::npos && c1 < m1 &&
				c2 != std::string::npos && c2 > m1 && m2 == std::string::npos &&
				(dump ? u.find("Minidump: watchmen_menu_crash.dmp next to this log", m1) == m1 + 17 : u.find("Minidump: not written", m1) == m1 + 17 || u.find("Minidump: failed", m1) == m1 + 17),
				"build 15: last chance: the CRASH line, then a second line with the minidump result (%s); a repeat gets the short line and no second dump; "
				"the filter returns 'continue search'", dump ? "written" : "not written here");
		}
		// stack overflow: a short fixed line (review MINOR-4)
		{
			EXCEPTION_RECORD er = {};
			er.ExceptionCode = EXCEPTION_STACK_OVERFLOW;
			er.ExceptionAddress = reinterpret_cast<PVOID>(0x00401234);
			CONTEXT cx = {};
			EXCEPTION_POINTERS ep = { &er, &cx };
			log_mark();
			if (filt)
				filt(&ep);
			CHECK(log_has("0000-00-00 00:00:00.000 | ERROR | CRASH (unhandled): the game closes now: stack overflow (0xC00000FD) at 0x00401234, thread 0x") &&
				log_has("; a short line (little stack left), no time, no minidump."), "build 15: a stack overflow gets a short fixed line (no module lookup, no printf, no dump)");
		}
		// hang watchdog: no 'present' for 1.5 s -> one HANG? line (the main thread's stack: the host), then watchmen_menu_hang.dmp on a second line;
		// back -> cleared
		auto hang_ms = (void (*)(long))GetProcAddress(addon, "wm_test_hang_ms");
		DeleteFileA("watchmen_menu_hang.dmp");
		CHECK(hang_ms != nullptr, "test control wm_test_hang_ms found");
		if (hang_ms)
		{
			present = (Present_t)get_event((uint32_t)reshade::addon_event::present);
			const int32_t mode0 = at<int32_t>(mem(projlib) + 0xAC);
			at<int32_t>(mem(projlib) + 0xAC) = 1; // in a level (the main menu is never a hang)
			hang_ms(1500);
			update(); frame(1); // the second heartbeat (the scene update) and 'present'
			log_mark();
			Sleep(3200);
			const std::string h = log_text().substr(g_log_mark);
			size_t nh = 0;
			for (size_t p = h.find("HANG?"); p != std::string::npos; p = h.find("HANG?", p + 1)) ++nh;
			char want[160];
			snprintf(want, sizeof(want), "| ERROR | HANG? the game thread (%lu) has not reached 'present' for ", GetCurrentThreadId());
			const size_t hl = h.find(want), hm = h.find("| ERROR | HANG?: Minidump: watchmen_menu_hang.dmp next to this log");
			CHECK(nh == 2 && hl != std::string::npos && hm != std::string::npos && hl < hm && h.find(" At 0x") != std::string::npos &&
				h.find(" host.exe+0x") != std::string::npos && (h.find("; the game's scene update stopped too (last ") != std::string::npos || h.find("; the game's scene update has not run in this session") != std::string::npos) &&
				GetFileAttributesA("watchmen_menu_hang.dmp") != INVALID_FILE_ATTRIBUTES,
				"3.2 s without 'present' (limit 1.5 s): one HANG? line (this thread, where it is, the host on its stack, the update stopped too), then the "
				"minidump line; watchmen_menu_hang.dmp written");
			log_mark();
			frame(1);
			Sleep(1300);
			CHECK(log_has("HANG? cleared: the game thread reached 'present' again after "), "'present' again: 'HANG? cleared' logged");
			// review MINOR-3: a wait inside user32.dll is not a hang (a message box, a modal window). Wine's message waits go straight
			// to win32u, so the classifier is checked on made-up stacks
			auto idle = (int (*)(const uint32_t *, int, char *, int))GetProcAddress(addon, "wm_test_hang_idle");
			CHECK(idle != nullptr, "test control wm_test_hang_idle found");
			if (idle)
			{
				HMODULE u32 = LoadLibraryA("user32.dll"), kb = GetModuleHandleA("kernelbase.dll");
				// an address in each module's code: a function of it
				const uint32_t a_u32 = (uint32_t)(uintptr_t)GetProcAddress(u32, "GetMessageW") + 1, a_host = (uint32_t)(uintptr_t)&host_resume_veh + 1,
					a_kb = (uint32_t)(uintptr_t)GetProcAddress(kb ? kb : GetModuleHandleA("kernel32.dll"), "Sleep");
				const uint32_t s1[4] = { 0x12345, a_kb, a_u32, a_host }, s2[3] = { a_kb, a_host, a_u32 }, s3[3] = { 0x1234, 0x0045D47D, a_host };
				char c1[64] = "", c2[64] = "", c3[64] = "";
				const int k1 = idle(s1, 4, c1, sizeof(c1)), k2 = idle(s2, 3, c2, sizeof(c2)), k3 = idle(s3, 3, c3, sizeof(c3));
				CHECK(a_u32 && a_host && k1 == 2 && !lstrcmpiA(c1, "user32.dll") && k2 == 0 && !lstrcmpiA(c2, "host.exe") && k3 == 1,
					"build 15: idle test: kernelbase, then user32 first = a user32 wait (%d, %s); host first = not idle (%d, %s); the game's WaitMessage "
					"return 0x45D47D = its idle wait (%d)", k1, c1, k2, c2, k3);
			}
			// review MAJOR-3: at the main menu no frames = the game is closing: no suspend, no dump
			log_mark();
			at<int32_t>(mem(projlib) + 0xAC) = 4; frame(1);
			Sleep(3200);
			at<int32_t>(mem(projlib) + 0xAC) = 1; frame(1);
			CHECK(log_has("No frames for ") && log_has(" s at the main menu (the game is closing or loading): not a hang, no dump.") && !log_has("| ERROR | HANG?"),
				"build 15: no frames at the main menu: one INFO line, no HANG? line, no dump");
			Sleep(1300);
			// review MAJOR-3: ReShade's destroy_swapchain (not a resize) / destroy_device: the watchdog rests until the next frame
			auto dsc = (void (*)(void *, bool))get_event((uint32_t)reshade::addon_event::destroy_swapchain);
			auto ddv = (void (*)(void *))get_event((uint32_t)reshade::addon_event::destroy_device);
			CHECK(dsc && ddv, "destroy_swapchain and destroy_device are registered");
			if (dsc && ddv)
			{
				log_mark();
				frame(1);
				dsc(nullptr, true); // a resize keeps it on
				const bool resize_kept = !log_has("Hang watchdog resting");
				dsc(nullptr, false);
				Sleep(3200);
				CHECK(resize_kept && log_has("Hang watchdog resting: ReShade reports the game's swap chain going away (quitting or re-creating the device). It checks again from the next frame.") &&
					!log_has("HANG?") && !log_has("No frames for "), "build 15: destroy_swapchain (not a resize): the watchdog rests (logged once), 3.2 s without frames: nothing");
				log_mark();
				frame(1);
				ddv(nullptr);
				Sleep(3200);
				CHECK(log_has("Hang watchdog resting: ReShade reports the game's device going away") && !log_has("HANG?"), "build 15: destroy_device: the same");
				frame(1);
			}
			hang_ms(0);
			at<int32_t>(mem(projlib) + 0xAC) = mode0;
		}
		log_mark();
		uninit(addon, stub);
		CHECK(!log_has("CRASH") && !log_has("HANG?"), "AddonUninit: no CRASH or HANG? line from the unload (the watchdog stopped)");
		DeleteFileA("watchmen_menu_crash.dmp");
		DeleteFileA("watchmen_menu_hang.dmp");
	}
	const size_t enc_from = log_text().size();
	printf("== exe identity: code still \"encrypted\" (the wrapper has not run), then the flag flips\n");
	{
		// every core signature range scrambled, as the SteamStub-encrypted .text is before its wrapper runs: the add-on must refuse,
		// arm only the read-only probe and write nothing; with the original bytes back (the flag flips) the same load is accepted
		uint8_t saved[14][16];
		const int ns = (int)(sizeof(game::kSignatures) / sizeof(game::kSignatures[0]));
		for (int i = 0; i < ns && i < 14; ++i)
		{
			DWORD old = 0, dummy = 0;
			uint8_t *a = reinterpret_cast<uint8_t *>(game::kSignatures[i].va);
			memcpy(saved[i], a, 16);
			VirtualProtect(a, 16, PAGE_EXECUTE_READWRITE, &old);
			for (int k = 0; k < 16; ++k)
				a[k] ^= 0xA5;
			VirtualProtect(a, 16, old, &dummy);
		}
		const uint32_t space0 = host_crc32(g_space, sizeof(g_space));
		del_ini();
		log_mark();
		CHECK(init(addon, stub), "encrypted code: AddonInit returned true (stays listed)");
		auto pp = (Present_t)get_event((uint32_t)reshade::addon_event::present);
		CHECK(log_has("Unsupported build, the menu stays inactive: code bytes differ at 0x00695632") && log_has("Exe probe: armed") &&
			log_has("| PROBE load: begin") && pp != nullptr, "encrypted code: refused at the build check, only the read-only probe armed (PROBE load: written)");
		for (int i = 0; i < 400 && pp; ++i)
			pp(nullptr, nullptr, nullptr, nullptr, 0, nullptr);
		CHECK(log_has("| PROBE frame 301: end") && !log_has("installed") && !log_has("| STATUS ") && !log_has("Settings: ") &&
			host_crc32(g_space, sizeof(g_space)) == space0,
			"encrypted code: 400 frames: the probe blocks only; no hook installed, no settings read, no STATUS line; the game address block unchanged");
		uninit(addon, stub);
		for (int i = 0; i < ns && i < 14; ++i)
		{
			DWORD old = 0, dummy = 0;
			uint8_t *a = reinterpret_cast<uint8_t *>(game::kSignatures[i].va);
			VirtualProtect(a, 16, PAGE_EXECUTE_READWRITE, &old);
			memcpy(a, saved[i], 16);
			VirtualProtect(a, 16, old, &dummy);
		}
		del_ini();
		log_mark();
		CHECK(init(addon, stub) && log_has("Build check passed") && !log_has("Exe probe: armed"),
			"the flag flips (original code in place): the next load passes the build check, no probe");
		draw("", "", true);
		CHECK(drew(g_id_retail ? "Exe: KapowMulti.exe (Steam retail, SteamStub)." : "Exe: KapowMultiDEDRM.exe (Steamless output, no DRM)."),
			"the panel names the recognised exe (%s)", g_id_retail ? "retail" : "DEDRM");
		uninit(addon, stub);
		if (g_id_retail)
		{
			// retail: a code CRC32 other than the reference refuses the exe (the wrapper has not put the original code in place)
			SetEnvironmentVariableA("WM_SELFTEST_BADCRC", "1");
			del_ini();
			log_mark();
			CHECK(init(addon, stub) && log_has("Unsupported build, the menu stays inactive: KapowMulti.exe (Steam retail, SteamStub): the code section CRC32 is") &&
				log_has("Exe probe: armed"), "retail identity, CRC32 not the reference: refused, only the probe armed");
			uninit(addon, stub);
			SetEnvironmentVariableA("WM_SELFTEST_BADCRC", nullptr);
		}
	}
	const size_t enc_to = log_text().size();
	{
		int n = 0;
		const size_t mx = status_max_len(&n);
		CHECK(n >= 16 && mx < 1023, "0.2.0-preview7 (MAJ-1): every STATUS line of the whole run (%d) is shorter than 1023 characters (longest %u)", n, (unsigned)mx);
		CHECK(log_trunc() == 0, "0.2.0-preview7 (MAJ-1): no log message of the whole run was cut (%ld truncated)", log_trunc());
	}
	printf("== 0.2.0-preview7 (NIT-11): every slider of the whole run was drawn with the range of its settings-file key (src/settings_ranges.h)\n");
	{
		auto srange = (int (*)(const char *, float *, float *))GetProcAddress(stub, "Stub_SliderRange");
		auto slabel = (const char *(*)(int))GetProcAddress(stub, "Stub_SliderLabel");
		auto frange = (bool (*)(const char *, float *, float *))GetProcAddress(addon, "wm_test_field_range");
		CHECK(srange && slabel && frange, "test controls found (Stub_SliderRange, Stub_SliderLabel, wm_test_field_range)");
		// slider label -> watchmen_menu.ini key (the three sound sliders share one call in misc_ui.cpp)
		static const struct { const char *label, *key; } kMap[] = {
			{ "Game speed", "speed" }, { "Damage taken by you (heroes)", "hero_taken" }, { "Damage taken by enemies", "enemy_taken" },
			{ "Enemy health", "enemy_health" }, { "Enemy knockback", "knockback" }, { "Damage taken (AI partner)", "partner_taken" },
			{ "Radius (m)##aidance", "dance_radius" }, { "Radius (m)##aiclear", "clear_radius" }, { "Hero speed##ai", "hero_speed" },
			{ "Field of view##camfov", "fov_mul" }, { "Camera distance##camdist", "dist_mul" }, { "Move speed (m/s)##photo", "photo_speed" },
			{ "Mouse look (mrad per pixel)##photo", "photo_mouse" }, { "Stick look (rad/s)##photo", "photo_stick" },
			{ "Field of view (degrees)##fp", "fp_fov" }, { "Eye height above the head bone (m)##fp", "fp_up" }, { "Eye forward (m)##fp", "fp_fwd" },
			{ "Near clip (m)##fp", "fp_near" }, { "Smoothing##fp", "fp_smooth" }, { "Mouse look (mrad per pixel)##fp", "fp_mouse" },
			{ "Stick look (rad/s)##fp", "fp_stick" }, { "Radius (m)##ovn", "npc_radius" },
			{ "At most##ovn", "npc_max" }, { "Max enemies##bring", "bring_max" }, { "Kick strength##pg", "kick_strength" },
			{ "Throw speed (m/s)##pg", "gun_throw" }, { "Fly speed (m/s)##pg", "fly_speed" },
			{ "Music level##snd", "music_level" }, { "Effects level##snd", "effects_level" }, { "Voice level##snd", "voice_level" }, { "Horizontal##mouse", "multiplier" }, { "Vertical##mouse", "vertical_total" },
		};
		if (srange && slabel && frange)
		{
			for (const auto &m : kMap)
			{
				float a = 0, b = 0, c = -1, d = -1;
				const int n = srange(m.label, &a, &b);
				const bool k = frange(m.key, &c, &d);
				CHECK(n > 0 && k && a == c && b == d, "slider '%s': drawn %d time(s), always %g .. %g = ini key %s %g .. %g", m.label, n, a, b, m.key, c, d);
			}
			int seen = 0, unmapped = 0;
			for (const char *l; (l = slabel(seen)) != nullptr; ++seen)
			{
				bool found = false;
				for (const auto &m : kMap)
					found |= !strcmp(m.label, l);
				if (!found)
					printf("  info : slider not in the label table: '%s'\n", l), ++unmapped;
			}
			CHECK(seen == (int)(sizeof(kMap) / sizeof(kMap[0])) && unmapped == 0, "the run drew %d different sliders, every one in the table (%d)", seen,
				(int)(sizeof(kMap) / sizeof(kMap[0])));
		}
	}
	CHECK(g_ini_settle_ok, "0.2.0-preview7 (NIT-8): every wait for the settings writer of the whole run ended within 3 s");
	{
		// the refused loads of the "encrypted code" block are the only place a PROBE line may come from
		const std::string t = log_text();
		const size_t p1 = t.find("| PROBE "), p2 = t.find("| PROBE ", enc_to);
		CHECK(p1 >= enc_from && p2 == std::string::npos, "supported exe: no PROBE line in the whole run's log outside the refused \"encrypted\" loads");
	}
	use_fixture(nullptr);
	return g_fail ? 1 : 0;
}

// plain zlib CRC32 (the exe probe's value is recomputed here)
static uint32_t host_crc32(const uint8_t *p, size_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; ++i)
	{
		c ^= p[i];
		for (int k = 0; k < 8; ++k)
			c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
	}
	return c ^ 0xFFFFFFFFu;
}
static size_t count_of(const std::string &t, const std::string &s)
{
	size_t n = 0;
	for (size_t at = t.find(s); at != std::string::npos; at = t.find(s, at + 1))
		++n;
	return n;
}

static int unsupported(const char *dll)
{
	printf("== release add-on in a non-game exe\n");
	HMODULE stub = LoadLibraryA("reshade_stub.dll");
	HMODULE addon = LoadLibraryA(dll);
	CHECK(stub && addon, "LoadLibrary stub=%p addon=%p", (void *)stub, (void *)addon);
	if (!stub || !addon) return 2;
	auto init = (AddonInit_t)GetProcAddress(addon, "AddonInit");
	auto uninit = (AddonUninit_t)GetProcAddress(addon, "AddonUninit");
	auto get_event = (GetEvent_t)GetProcAddress(stub, "Stub_GetEvent");
	auto draw = (Draw_t)GetProcAddress(stub, "Stub_DrawOverlay");
	// the exe probe on a fake exe (this host: loaded at 0x200000, its own PE header). The game addresses are this host's zeroed block,
	// except two core signatures and one feature signature placed here and one feature site holding other bytes.
	g_log_mark = log_text().size();
	memcpy(reinterpret_cast<void *>(game::kSignatures[0].va), game::kSignatures[0].bytes, 16);
	memcpy(reinterpret_cast<void *>(game::kSignatures[1].va), game::kSignatures[1].bytes, 16);
	memcpy(reinterpret_cast<void *>(game::kSigGetModel.va), game::kSigGetModel.bytes, 16);
	for (int i = 0; i < 16; ++i)
		at<uint8_t>(game::kSigOutfitCall.va + i) = (uint8_t)(0xA0 + i);
	at<uint32_t>(game::kSceneUpdateSlot) = game::kSceneUpdate;  // one gate slot as in the game, one not (both are logged as read)
	at<uint32_t>(game::kFragmentReadHeaderSlot) = 0x12345678u;
	const uintptr_t hbase = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
	const uint32_t h_lfanew = at<uint32_t>(hbase + 0x3C);
	const uintptr_t hfh = hbase + h_lfanew + 4, hoh = hbase + h_lfanew + 0x18;
	const uint32_t h_stamp = at<uint32_t>(hfh + 4), h_size = at<uint32_t>(hoh + 0x38), h_entry = at<uint32_t>(hoh + 0x10);
	const uint16_t h_nsec = at<uint16_t>(hfh + 2), h_opt = at<uint16_t>(hfh + 0x10);
	const uint32_t space_crc0 = host_crc32(g_space, sizeof(g_space)), hdr_crc0 = host_crc32(reinterpret_cast<const uint8_t *>(hbase), 0x1000);
	const std::vector<uint8_t> ini0 = read_file("watchmen_menu.ini");
	CHECK(init(addon, stub), "AddonInit returned true (stays listed so the overlay can explain)");
	auto probe = (Present_t)get_event((uint32_t)reshade::addon_event::present);
	CHECK(probe != nullptr && log_has("Unsupported build, the menu stays inactive: exe is loaded at 0x00200000") && log_has("Exe probe: armed."),
		"unsupported exe: the build check fails and only the exe probe's per-frame callback is registered");
	CHECK(get_event((uint32_t)reshade::addon_event::reshade_open_overlay) == nullptr && get_event((uint32_t)reshade::addon_event::destroy_device) == nullptr,
		"unsupported exe: no other event registered (overlay open, device destroy)");
	CHECK(log_has("| PROBE load: begin") && log_has("| PROBE load: end") && !log_has("| PROBE first frame:"),
		"unsupported exe: the PROBE load block is written inside AddonInit, no frame block before the first presented frame");
	if (probe)
		probe(nullptr, nullptr, nullptr, nullptr, 0, nullptr);
	{
		char b[400];
		std::string t = log_text().substr(g_log_mark);
		CHECK(t.find("PROBE first frame: begin (watchmen_menu 0.2.0, read only; the build check said: exe is loaded at 0x00200000") != std::string::npos &&
			t.find("PROBE first frame: end") != std::string::npos && t.find("PROBE frame 301") == std::string::npos,
			"first presented frame: one PROBE block (begin .. end), no second block yet");
		snprintf(b, sizeof(b), "gate load address: expected 0x00400000, found 0x%08X (DIFFERS)", (unsigned)hbase);
		bool ok = t.find(b) != std::string::npos;
		snprintf(b, sizeof(b), "gate TimeDateStamp: expected 0x49C240C6, found 0x%08X (%s)", h_stamp, h_stamp == 0x49C240C6 ? "same" : "DIFFERS");
		ok = ok && t.find(b) != std::string::npos;
		snprintf(b, sizeof(b), "gate SizeOfImage: expected 0x00A5A000, found 0x%08X (DIFFERS)", h_size);
		ok = ok && t.find(b) != std::string::npos;
		snprintf(b, sizeof(b), "gate AddressOfEntryPoint: expected 0x00594B84, found 0x%08X (DIFFERS)", h_entry);
		ok = ok && t.find(b) != std::string::npos;
		ok = ok && t.find("PROBE first frame: gate vtable slot 0x009FD310 (SceneNode::Update): expected 0x00496294, found 0x00496294 (same)") != std::string::npos &&
			t.find("PROBE first frame: gate vtable slot 0x00A35F44 (Fragment::ReadHeader): expected 0x0054306D, found 0x12345678 (DIFFERS)") != std::string::npos &&
			t.find("PROBE load: gate vtable slot 0x009FD310 (SceneNode::Update): expected 0x00496294, found 0x00496294 (same)") != std::string::npos;
		CHECK(ok, "PROBE: each field the build check compares, expected and found (the fake exe's own header: stamp 0x%08X, SizeOfImage 0x%08X, entry 0x%08X)",
			h_stamp, h_size, h_entry);
		snprintf(b, sizeof(b), "PE header: machine 0x014C, %u sections, entry point RVA 0x%08X (VA 0x%08X), SizeOfImage 0x%08X", h_nsec, h_entry,
			(unsigned)(hbase + h_entry), h_size);
		ok = t.find(b) != std::string::npos;
		int secs = 0;
		for (unsigned i = 0; i < h_nsec; ++i)
		{
			const uintptr_t s = hoh + h_opt + 40 * i;
			char name[9] = "";
			memcpy(name, reinterpret_cast<const void *>(s), 8);
			snprintf(b, sizeof(b), "section %u/%u '%s' VA 0x%08X virtual size 0x%08X raw size 0x%08X characteristics 0x%08X; first page now: commit, protect 0x",
				i + 1, h_nsec, name, at<uint32_t>(s + 12), at<uint32_t>(s + 8), at<uint32_t>(s + 16), at<uint32_t>(s + 36));
			secs += t.find(b) != std::string::npos;
		}
		CHECK(ok && secs == h_nsec, "PROBE: PE header line and the section table (%d of %u sections: name, VA, virtual size, raw size, characteristics, memory now)",
			secs, h_nsec);
		const uint32_t crc = host_crc32(reinterpret_cast<const uint8_t *>(hbase + 0x1000), 0x005E340B);
		snprintf(b, sizeof(b), ".text CRC32 over 0x%08X + 0x005E340B: 0x%08X (reference 0xDC316EC5: DIFFERS)", (unsigned)(hbase + 0x1000), crc);
		CHECK(t.find(b) != std::string::npos, "PROBE: the CRC32 of the reference .text range equals the host's own computation (0x%08X)", crc);
		ok = t.find("core signature 1/14 0x008BDEB8 frame function (build check): pass") != std::string::npos &&
			t.find("core signature 2/14 0x00496294 SceneNode::Update (build check): pass") != std::string::npos &&
			t.find("core signature 3/14 0x00596D91 Entity_SendCommand (build check): FAIL, found 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00") != std::string::npos;
		CHECK(ok, "PROBE: core signatures pass / FAIL with the 16 bytes found");
		snprintf(b, sizeof(b), "0x%08X %s (variant shuffle): pass", (unsigned)game::kSigGetModel.va, game::kSigGetModel.what);
		ok = t.find(b) != std::string::npos;
		snprintf(b, sizeof(b), "0x%08X %s (outfit log): FAIL, found a0 a1 a2 a3 a4 a5 a6 a7 a8 a9 aa ab ac ad ae af", (unsigned)game::kSigOutfitCall.va,
			game::kSigOutfitCall.what);
		ok = ok && t.find(b) != std::string::npos && t.find("signatures: core 2 of 14 pass, feature 1 of ") != std::string::npos;
		CHECK(ok, "PROBE: feature signatures pass / FAIL with the 16 bytes found, and the summary line");
		snprintf(b, sizeof(b), "module 0x%08X size 0x%08X host.exe (", (unsigned)hbase, h_size);
		ok = t.find(b) != std::string::npos;
		snprintf(b, sizeof(b), "module 0x%08X size ", (unsigned)reinterpret_cast<uintptr_t>(addon));
		ok = ok && t.find(b) != std::string::npos && t.find("watchmen_menu_release.dll (") != std::string::npos && t.find("PROBE first frame: modules: ") != std::string::npos;
		CHECK(ok, "PROBE: the loaded modules with base and size (host.exe at 0x%08X, the add-on at 0x%08X)", (unsigned)hbase,
			(unsigned)reinterpret_cast<uintptr_t>(addon));
	}
	for (int i = 0; i < 299 && probe; ++i)
		probe(nullptr, nullptr, nullptr, nullptr, 0, nullptr);
	CHECK(log_text().find("PROBE frame 301", g_log_mark) == std::string::npos, "frames 2 .. 300: no PROBE line");
	if (probe)
		probe(nullptr, nullptr, nullptr, nullptr, 0, nullptr);
	for (int i = 0; i < 200 && probe; ++i)
		probe(nullptr, nullptr, nullptr, nullptr, 0, nullptr);
	{
		const std::string all = log_text().substr(g_log_mark), t = all.substr(all.find("| PROBE first frame: begin"));
		const size_t blocks1 = count_of(t, "PROBE first frame: begin"), blocks2 = count_of(t, "PROBE frame 301: begin");
		const size_t lines1 = count_of(t, "| PROBE first frame: "), lines2 = count_of(t, "| PROBE frame 301: ");
		const size_t blocks0 = count_of(all, "| PROBE load: begin"), lines0 = count_of(all, "| PROBE load: ");
		CHECK(blocks0 == 1 && blocks1 == 1 && blocks2 == 1 && t.find("PROBE frame 301: end") != std::string::npos && lines1 == lines2 && lines1 > 100 &&
			lines0 == lines1, "frame 301: the third PROBE block, the same %zu lines as the load and first-frame blocks; frames 302 .. 501 write none", lines2);
		CHECK(t.find("| STATUS") == std::string::npos && t.find("Hang watchdog") == std::string::npos && t.find("installed") == std::string::npos,
			"unsupported exe: no STATUS line, no watchdog activity, nothing installed during the probe frames");
	}
	CHECK(host_crc32(g_space, sizeof(g_space)) == space_crc0 && host_crc32(reinterpret_cast<const uint8_t *>(hbase), 0x1000) == hdr_crc0 &&
		read_file("watchmen_menu.ini") == ini0, "no writes: the game address block (%u KB) and the exe header are unchanged, watchmen_menu.ini untouched",
		(unsigned)(sizeof(g_space) / 1024));
	draw("Invulnerable heroes", "", false);
	// 0.2.0-preview3: "Send logs" also works with an unsupported build (no game memory read; the overlay starts it)
	{
		const int n0 = count_reports();
		auto drew = (Drew_t)GetProcAddress(stub, "Stub_Drew");
		draw("", "", true);
		CHECK(drew("(Send logs (make a report folder))"), "unsupported build: the Send logs button is offered");
		draw("Send logs (make a report folder)", "", true);
		bool done = false;
		for (int i = 0; i < 1200 && !done; ++i) { Sleep(50); draw("", "", true); done = drew("Report saved"); }
		const std::string t = report_file(newest_report(), "REPORT.txt");
		CHECK(done && count_reports() == n0 + 1 && t.find("build check:  FAILED (unsupported build, the menu is inactive): exe is loaded at 0x00200000") != std::string::npos &&
			t.find("Unsupported build: the menu is inactive; it read only the exe image for the PROBE lines in watchmen_menu.log") != std::string::npos,
			"unsupported build: report made by the overlay, REPORT.txt says why the menu is inactive");
		CHECK(get_event((uint32_t)reshade::addon_event::present) == (void *)probe, "the per-frame callback is still only the exe probe's");
	}
	CHECK(((Drew_t)GetProcAddress(stub, "Stub_Drew"))("It wrote a read-only probe of this exe to watchmen_menu.log"),
		"unsupported build: the overlay says where the probe went");
	uninit(addon, stub);
	CHECK(get_event((uint32_t)reshade::addon_event::present) == nullptr, "AddonUninit: the exe probe's callback is unregistered");
	// the add-on pins itself in AddonInit, before the crash logger's thread starts: FreeLibrary (what ReShade does after a failed
	// CreateDevice) must not unmap it, whatever the build check said
	for (int i = 0; i < 4; ++i)
		FreeLibrary(addon);
	CHECK(GetModuleHandleA("watchmen_menu_release.dll") == addon, "unsupported exe: the add-on stays mapped after FreeLibrary (pinned in AddonInit)");
	return g_fail ? 1 : 0;
}

int main(int argc, char **argv)
{
	{
		const char *id = getenv("WM_SELFTEST_EXE");
		g_id_retail = id && !strcmp(id, "retail");
		if (argc >= 2 && !strcmp(argv[1], "selftest"))
			printf("==== host self-test, exe identity %s ====\n", g_id_retail ? "KapowMulti.exe (Steam retail)" : "KapowMultiDEDRM.exe");
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc >= 5 && !strcmp(argv[1], "selftest"))
		return selftest(argv[2], argv[3], argv[4]);
	if (argc >= 3 && !strcmp(argv[1], "unsupported"))
		return unsupported(argv[2]);
	printf("usage: host selftest <dll> <enemies.fragment> <sound.fragment> | host unsupported <dll>\n");
	return 2;
}
