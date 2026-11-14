// phys_game.cpp - Watchmen Menu: physics group, game side (with the PhysX 2.8.1 call layer). 0.2.0-preview7 (review finding
// MIN-7): one translation unit of the split of the former single watchmen_menu.cpp; include order and the shared declarations:
// wm_common.h.
#include "wm_common.h"
#include "phys_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "cheats.h"
#include "hooks_enemy.h"
#include "level.h"
#include "settings.h"

// [until 0.2.0-preview7 the header src/phys_game.h, now part of phys_game.cpp; review finding MIN-7]
// phys_game.h - Watchmen Menu 0.2.0-preview6, physics group, game side (s20/research_physics.md). Was included once by watchmen_menu.cpp
// right after ov_game.h (it uses Status / Hero / read_hero / derives_from / native_is / list helpers / SendByHash / tp_char_ok /
// read_orient / the void rescue's KillNode and game time / the knockback flung table / hook_heroes, rd32, rdf from cam_game.h /
// the MasterRA constants from ov_sigs.h / probes.h, all defined above it). Nothing here has run in the game yet.
//
// What it does:
//   * build_now: "Bring enemies to me": the game's own command_teleport (0xD5D552E9, which 109 level triggers send to enemies) to
//     spots where the hero himself recently stood (the stand trail, phys.h); each brought enemy goes into the knockback group's
//     "flung" table, so one that ends up below the KillNode and still alive is put back where it was.
//   * experimental (each behind its own box, all off): keep dead bodies as ragdolls (three patches in CharacterRoot.StateDead plus
//     the add-on's corpse manager: LOD release + the game's event 207), keep dead bodies when areas are tidied (one patch in
//     command_character_deactivate), bring / stack bodies, kick dead bodies, physics gun, noclip / fly; and a box that allows the
//     PhysX writes on a PhysX build other than 2.8.1.6.
//   * four read-only probes (files in watchmen_menu_reports\probes, copied by "Send logs"): phys_layer (P1), phys_corpses (P2),
//     phys_capsule (P3), phys_collision (P4, the data for real capsule-vs-corpse contact).
//
// Threads and moments: everything runs on the game thread. Code patches are written from 'present' (outside the update). Every
// engine command (SendByHash) and every PhysX call runs in the add-on's post-update hook (pg_hook_post, called from
// scene_update_hook after the engine queue): scenes waited, scripts at depth 0, scene 0 idle; PhysX writes additionally need the
// window check (px_window: [ps+0xB0] == 0 and NxScene::isWritable). Hook rules as for every hook of the add-on: no log / ImGui /
// ReShade calls there; counters, result structs and fixed rings; 'present' logs. Shared state is under g_pg_lock.
// [until 0.2.0-preview7 the header src/phys_px.h, now part of phys_game.cpp; review finding MIN-7]
// phys_px.h - Watchmen Menu 0.2.0-preview6, physics group: the PhysX 2.8.1 access layer (s20/research_physics.md section 1). Included
// by phys_game.h. Game thread only; every call that reaches PhysX runs in the add-on's post-update hook (scene 0 idle) except the two
// read-only queries probe P1 also makes from 'present' (isWritable, getNbActors).
//
// How the game reaches PhysX [code]: CharacterRoot members +0x28 (CharacterPhysics, the capsule node) / +0x24 (CharacterVisual, the
// ragdoll node) -> ab = [[node + 0x154]] -> bodies = script list inline at ab + 0x3C -> RigidBody (native class [0xE15218]) ->
// +0xC8 NxActor*; the actor's and its shapes' userData (+4) point back to the RigidBody.
//
// Calls are MSVC __thiscall through the object's vtable (declared __attribute__((thiscall)) here). Struct returns (NxVec3,
// NxGroupsMask) are hidden-pointer returns, declared as T *fn(self, T *out) (callee pops 4, as the game's own call at 0x4F423B).
// bool returns are read from al, floats from st(0); bool / NxU16 arguments are pushed as 32-bit values.
//
// Safety rules:
//   * every call first checks that the vtable entry lies inside PhysXCore.dll's code (px_fn);
//   * on the known build (PhysXCore 2.8.1.6: every vtable slot used here at its measured RVA) actors must have NpActor's vtable and
//     the scene NpScene's; any other build is "unknown": reads still work, writes only with the experimental unknown-build box;
//   * body methods (velocities, forces, body flags, wake, sleep) only after isDynamic() returned true: on an actor without a body the
//     2.8.1.6 error path executes int3 [measured, PhysXCore 0x101286EF];
//   * the five-way check (px_body) before an actor is used, every frame.

#define WM_PXCALL __attribute__((thiscall))
typedef void(WM_PXCALL *PxSetV3_fn)(void *, const float *);
typedef float *(WM_PXCALL *PxGetV3_fn)(void *, float *);
typedef uint32_t(WM_PXCALL *PxU32_fn)(void *);
typedef uint32_t(WM_PXCALL *PxPtr_fn)(void *);
typedef void(WM_PXCALL *PxFlag_fn)(void *, uint32_t);
typedef uint8_t(WM_PXCALL *PxRead_fn)(void *, uint32_t);
typedef uint8_t(WM_PXCALL *PxBool_fn)(void *);
typedef float(WM_PXCALL *PxF_fn)(void *);
typedef void(WM_PXCALL *PxForce_fn)(void *, const float *, uint32_t, uint32_t);
typedef void(WM_PXCALL *PxWake_fn)(void *, float);
typedef void(WM_PXCALL *PxPairSet_fn)(void *, uint32_t, uint32_t, uint32_t);
typedef uint8_t(WM_PXCALL *PxPairGet_fn)(void *, uint32_t, uint32_t);
typedef uint32_t(WM_PXCALL *PxRay_fn)(void *, const float *, uint32_t, void *, uint32_t, float, uint32_t, const void *, void *);
typedef uint8_t(WM_PXCALL *PxOverlap_fn)(void *, const float *, uint32_t, uint32_t, const void *);
typedef uint32_t *(WM_PXCALL *PxMask_fn)(void *, uint32_t *);

// ---------------------------------------------------------------- the module
PxMod g_px;
volatile LONG g_px_calls = 0, g_px_refused = 0, g_px_not_writable = 0;

#ifdef WM_SELFTEST
// offline test build only: the host registers a block as "PhysXCore.dll" (its fake vtables point into it)
static uintptr_t g_test_px[4] = { 0, 0, 0, 0 };
extern "C" __declspec(dllexport) void wm_test_px_module(uint32_t base, uint32_t size, uint32_t text_lo, uint32_t text_hi)
{
	g_test_px[0] = base, g_test_px[1] = size, g_test_px[2] = text_lo, g_test_px[3] = text_hi;
	g_px.checked = false;
}
#endif

// file version from the module's RT_VERSION resource (VS_FIXEDFILEINFO), no version.dll needed
static void px_version_of(HMODULE m, char *out, size_t n)
{
	snprintf(out, n, "%s", "unknown");
	HRSRC r = m ? FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16)) : nullptr;
	HGLOBAL g = r ? LoadResource(m, r) : nullptr;
	const uint8_t *p = g ? static_cast<const uint8_t *>(LockResource(g)) : nullptr;
	const DWORD sz = r ? SizeofResource(m, r) : 0;
	for (DWORD i = 0; p && i + 52 <= sz; i += 4)
	{
		uint32_t sig;
		memcpy(&sig, p + i, 4);
		if (sig != 0xFEEF04BDu)
			continue;
		uint32_t ms, ls;
		memcpy(&ms, p + i + 8, 4);
		memcpy(&ls, p + i + 12, 4);
		snprintf(out, n, "%u.%u.%u.%u", (unsigned)(ms >> 16), (unsigned)(ms & 0xFFFF), (unsigned)(ls >> 16), (unsigned)(ls & 0xFFFF));
		return;
	}
}

// the executable sections of a loaded PE image -> [lo, hi); size = SizeOfImage
static bool px_pe_ranges(uintptr_t base, uintptr_t &size, uintptr_t &lo, uintptr_t &hi)
{
	uint32_t lfanew = 0, sig = 0, soi = 0;
	uint16_t nsec = 0, opt = 0;
	if (!rd(base + 0x3C, lfanew) || lfanew > 0x1000 || !rd(base + lfanew, sig) || sig != 0x00004550 || !rd(base + lfanew + 6, nsec) ||
		!rd(base + lfanew + 0x14, opt) || !rd(base + lfanew + 0x18 + 0x38, soi))
		return false;
	size = soi;
	lo = hi = 0;
	const uintptr_t sec = base + lfanew + 0x18 + opt;
	for (int i = 0; i < nsec && i < 32; ++i)
	{
		uint32_t vs = 0, va = 0, ch = 0;
		if (!rd(sec + 40 * i + 8, vs) || !rd(sec + 40 * i + 0xC, va) || !rd(sec + 40 * i + 0x24, ch))
			return false;
		if (!(ch & 0x20000000u) || !vs)
			continue;
		const uintptr_t a = base + va, b = base + va + vs;
		if (!lo || a < lo)
			lo = a;
		if (b > hi)
			hi = b;
	}
	return lo && hi > lo && hi <= base + size;
}

static bool px_in_text(uintptr_t f) { return g_px.ok && f >= g_px.text_lo && f < g_px.text_hi; }
static bool px_in_image(uintptr_t a) { return g_px.ok && a >= g_px.base && a < g_px.base + g_px.size; }

// fills g_px once (again after a test re-registration); logs the result once
static void px_check()
{
	if (g_px.checked)
		return;
	g_px = PxMod();
	g_px.checked = true;
	HMODULE m = nullptr;
#ifdef WM_SELFTEST
	if (g_test_px[0])
	{
		g_px.base = g_test_px[0], g_px.size = g_test_px[1], g_px.text_lo = g_test_px[2], g_px.text_hi = g_test_px[3];
		snprintf(g_px.path, sizeof(g_px.path), "%s", "(self-test PhysXCore block)");
		snprintf(g_px.ver, sizeof(g_px.ver), "%s", "self-test");
		g_px.ok = true;
	}
#endif
	if (!g_px.ok)
	{
		m = GetModuleHandleW(L"PhysXCore.dll");
		if (!m)
		{
			snprintf(g_px.why, sizeof(g_px.why), "%s", "PhysXCore.dll is not loaded in this process (checked again later)");
			g_px.checked = false; // build 8 (review B8): a module that is merely not mapped yet is probed again on the next use
			return;
		}
		g_px.base = reinterpret_cast<uintptr_t>(m);
		if (!px_pe_ranges(g_px.base, g_px.size, g_px.text_lo, g_px.text_hi))
		{
			snprintf(g_px.why, sizeof(g_px.why), "PhysXCore.dll at 0x%08X: its PE header could not be read", (unsigned)g_px.base);
			return;
		}
		wchar_t w[MAX_PATH] = L"";
		GetModuleFileNameW(m, w, MAX_PATH);
		WideCharToMultiByte(CP_UTF8, 0, w, -1, g_px.path, sizeof(g_px.path), nullptr, nullptr);
		px_version_of(m, g_px.ver, sizeof(g_px.ver));
		g_px.ok = true;
	}
	if (HMODULE l = GetModuleHandleW(L"PhysXLoader.dll"))
	{
		g_px.loader = reinterpret_cast<uintptr_t>(l);
		wchar_t w[MAX_PATH] = L"";
		GetModuleFileNameW(l, w, MAX_PATH);
		WideCharToMultiByte(CP_UTF8, 0, w, -1, g_px.loader_path, sizeof(g_px.loader_path), nullptr, nullptr);
		px_version_of(l, g_px.loader_ver, sizeof(g_px.loader_ver));
	}
	// the known build: every slot of the table at its 2.8.1.6 RVA (read from the module's own vtables, no object needed)
	g_px.diff = 0;
	for (const game::PxRva &r : game::kPxActorRva)
		g_px.diff += rdp(g_px.base + game::kPx2816_NpActorVt + r.off) != g_px.base + r.rva;
	for (const game::PxRva &r : game::kPxSceneRva)
		g_px.diff += rdp(g_px.base + game::kPx2816_NpSceneVt + r.off) != g_px.base + r.rva;
	g_px.known = g_px.diff == 0;
	snprintf(g_px.why, sizeof(g_px.why), "PhysXCore %s at 0x%08X (%s)", g_px.ver, (unsigned)g_px.base,
		g_px.known ? "the known 2.8.1.6 layout" : "UNKNOWN layout: reads only, writes need the experimental box");
	wlog(g_px.known ? lvl::info : lvl::warn, "PhysX: %s, code 0x%08X-0x%08X, %d of %d vtable slots differ from 2.8.1.6; file %s.", g_px.why,
		(unsigned)g_px.text_lo, (unsigned)g_px.text_hi, g_px.diff, game::kPxActorRvaN + 6, g_px.path);
}

// the vtable entry 'off' of obj when it lies in PhysXCore's code
static bool px_fn(uintptr_t obj, uint32_t off, uintptr_t &fn)
{
	fn = 0;
	if (!g_px.ok || !obj)
		return false;
	const uintptr_t vt = rdp(obj);
	if (!vt || !px_in_image(vt))
		return false;
	fn = rdp(vt + off);
	if (px_in_text(fn))
	{
		InterlockedIncrement(&g_px_calls);
		return true;
	}
	InterlockedIncrement(&g_px_refused);
	return false;
}
// the actor / scene vtable is the one of the known build (or, on an unknown build, at least inside the module)
static bool px_actor_vt_ok(uintptr_t a)
{
	const uintptr_t vt = rdp(a);
	return g_px.known ? vt == g_px.base + game::kPx2816_NpActorVt : px_in_image(vt);
}
static bool px_scene_vt_ok(uintptr_t s)
{
	const uintptr_t vt = rdp(s);
	return g_px.known ? vt == g_px.base + game::kPx2816_NpSceneVt : px_in_image(vt);
}

// ---------------------------------------------------------------- actor calls (read)
static bool pxa_get_pos(uintptr_t a, float out[3])
{
	uintptr_t f;
	float t[4] = { NAN, NAN, NAN, 0 };
	if (!px_fn(a, game::kNxA_GetGlobalPosition, f))
		return false;
	reinterpret_cast<PxGetV3_fn>(f)(reinterpret_cast<void *>(a), t);
	memcpy(out, t, 12);
	return phys::finite3(out);
}
// 0.2.0-preview22: the orientation (x, y, z, w), normalised; false when unreadable or not a rotation
static bool pxa_get_quat(uintptr_t a, float q[4])
{
	uintptr_t f;
	float t[4] = { NAN, NAN, NAN, NAN };
	if (!px_fn(a, game::kNxA_GetGlobalOrientationQuat, f))
		return false;
	reinterpret_cast<PxGetV3_fn>(f)(reinterpret_cast<void *>(a), t);
	memcpy(q, t, 16);
	return isfinite(q[0]) && isfinite(q[1]) && isfinite(q[2]) && isfinite(q[3]) && phys::q_norm(q);
}
static bool pxa_dynamic(uintptr_t a)
{
	uintptr_t f;
	return px_fn(a, game::kNxA_IsDynamic, f) && reinterpret_cast<PxBool_fn>(f)(reinterpret_cast<void *>(a)) != 0;
}
// body methods: the caller has checked pxa_dynamic
static bool pxa_get_vel(uintptr_t a, float out[3])
{
	uintptr_t f;
	float t[4] = { NAN, NAN, NAN, 0 };
	if (!px_fn(a, game::kNxA_GetLinVel, f))
		return false;
	reinterpret_cast<PxGetV3_fn>(f)(reinterpret_cast<void *>(a), t);
	memcpy(out, t, 12);
	return phys::finite3(out);
}
static float pxa_mass(uintptr_t a)
{
	uintptr_t f;
	return px_fn(a, game::kNxA_GetMass, f) ? reinterpret_cast<PxF_fn>(f)(reinterpret_cast<void *>(a)) : NAN;
}
static int pxa_sleeping(uintptr_t a)
{
	uintptr_t f;
	return px_fn(a, game::kNxA_IsSleeping, f) ? (reinterpret_cast<PxBool_fn>(f)(reinterpret_cast<void *>(a)) ? 1 : 0) : -1;
}
static int pxa_read_body_flag(uintptr_t a, uint32_t flag)
{
	uintptr_t f;
	return px_fn(a, game::kNxA_ReadBodyFlag, f) ? (reinterpret_cast<PxRead_fn>(f)(reinterpret_cast<void *>(a), flag) ? 1 : 0) : -1;
}
static int pxa_read_actor_flag(uintptr_t a, uint32_t flag)
{
	uintptr_t f;
	return px_fn(a, game::kNxA_ReadActorFlag, f) ? (reinterpret_cast<PxRead_fn>(f)(reinterpret_cast<void *>(a), flag) ? 1 : 0) : -1;
}
static int pxa_shapes(uintptr_t a, uintptr_t *out, int max)
{
	uintptr_t f1, f2;
	if (!px_fn(a, game::kNxA_GetNbShapes, f1) || !px_fn(a, game::kNxA_GetShapes, f2))
		return 0;
	const uint32_t n = reinterpret_cast<PxU32_fn>(f1)(reinterpret_cast<void *>(a));
	const uintptr_t arr = reinterpret_cast<PxPtr_fn>(f2)(reinterpret_cast<void *>(a));
	int k = 0;
	for (uint32_t i = 0; arr && i < n && k < max && i < 64; ++i)
		out[k++] = rdp(arr + 4 * i);
	return k;
}
// ---------------------------------------------------------------- actor calls (write; the caller checked the window and px_writes)
static bool pxa_set_pos(uintptr_t a, const float p[3])
{
	uintptr_t f;
	if (!phys::finite3(p) || !px_fn(a, game::kNxA_SetGlobalPosition, f))
		return false;
	reinterpret_cast<PxSetV3_fn>(f)(reinterpret_cast<void *>(a), p);
	return true;
}
// 0.2.0-preview22: a unit quaternion only
static bool pxa_set_quat(uintptr_t a, const float q[4])
{
	uintptr_t f;
	float t[4] = { q[0], q[1], q[2], q[3] };
	if (!isfinite(t[0]) || !isfinite(t[1]) || !isfinite(t[2]) || !isfinite(t[3]) || !phys::q_norm(t) || !px_fn(a, game::kNxA_SetGlobalOrientationQuat, f))
		return false;
	reinterpret_cast<PxSetV3_fn>(f)(reinterpret_cast<void *>(a), t);
	return true;
}
static bool pxa_set_vel(uintptr_t a, const float v[3])
{
	uintptr_t f;
	if (!phys::finite3(v, 1000.0f) || !px_fn(a, game::kNxA_SetLinVel, f))
		return false;
	reinterpret_cast<PxSetV3_fn>(f)(reinterpret_cast<void *>(a), v);
	return true;
}
static bool pxa_set_angvel(uintptr_t a, const float v[3])
{
	uintptr_t f;
	if (!phys::finite3(v, 1000.0f) || !px_fn(a, game::kNxA_SetAngVel, f))
		return false;
	reinterpret_cast<PxSetV3_fn>(f)(reinterpret_cast<void *>(a), v);
	return true;
}
static bool pxa_add_force(uintptr_t a, const float v[3], uint32_t mode)
{
	uintptr_t f;
	if (!phys::finite3(v, 1000.0f) || !px_fn(a, game::kNxA_AddForce, f))
		return false;
	reinterpret_cast<PxForce_fn>(f)(reinterpret_cast<void *>(a), v, mode, 1);
	return true;
}
static bool pxa_wake(uintptr_t a, float counter)
{
	uintptr_t f;
	if (!px_fn(a, game::kNxA_WakeUp, f))
		return false;
	reinterpret_cast<PxWake_fn>(f)(reinterpret_cast<void *>(a), counter);
	return true;
}
static bool pxa_flag(uintptr_t a, uint32_t off, uint32_t flag)
{
	uintptr_t f;
	if (!flag || !px_fn(a, off, f))
		return false;
	reinterpret_cast<PxFlag_fn>(f)(reinterpret_cast<void *>(a), flag);
	return true;
}

// ---------------------------------------------------------------- scene calls
static int pxs_writable(uintptr_t s)
{
	uintptr_t f;
	return px_fn(s, game::kNxS_IsWritable, f) ? (reinterpret_cast<PxBool_fn>(f)(reinterpret_cast<void *>(s)) ? 1 : 0) : -1;
}
static int pxs_nb_actors(uintptr_t s)
{
	uintptr_t f;
	return px_fn(s, game::kNxS_GetNbActors, f) ? (int)reinterpret_cast<PxU32_fn>(f)(reinterpret_cast<void *>(s)) : -1;
}
static int pxs_pair(uintptr_t s, uint32_t g1, uint32_t g2)
{
	uintptr_t f;
	return px_fn(s, game::kNxS_GetGroupCollFlag, f) ? (reinterpret_cast<PxPairGet_fn>(f)(reinterpret_cast<void *>(s), g1, g2) ? 1 : 0) : -1;
}
// NxRaycastHit: +0 shape, +4 worldImpact, +0x10 worldNormal (the fields the game itself reads at 0x50A0EE) [code]
struct PxHit
{
	uintptr_t shape;
	float impact[3], normal[3];
	uint8_t rest[64];
};
static uintptr_t pxs_raycast(uintptr_t s, const float orig[3], const float dir[3], uint32_t types, uint32_t groups, float max_dist, PxHit &hit)
{
	uintptr_t f;
	memset(&hit, 0, sizeof(hit));
	if (!phys::finite3(orig) || !phys::finite3(dir, 2.0f) || !px_fn(s, game::kNxS_RaycastClosestShape, f))
		return 0;
	const float ray[6] = { orig[0], orig[1], orig[2], dir[0], dir[1], dir[2] };
	const uintptr_t sh = reinterpret_cast<PxRay_fn>(f)(reinterpret_cast<void *>(s), ray, types, &hit, groups, max_dist, 0xFFFFFFFFu, nullptr, nullptr);
	return sh && phys::finite3(hit.impact) ? sh : 0;
}
// 1 overlapping, 0 free, -1 not asked
static int pxs_overlap_capsule(uintptr_t s, const float p0[3], const float p1[3], float radius, uint32_t types, uint32_t groups)
{
	uintptr_t f;
	if (!px_fn(s, game::kNxS_CheckOverlapCapsule, f))
		return -1;
	const float cap[7] = { p0[0], p0[1], p0[2], p1[0], p1[1], p1[2], radius };
	return reinterpret_cast<PxOverlap_fn>(f)(reinterpret_cast<void *>(s), cap, types, groups, nullptr) ? 1 : 0;
}
// ---------------------------------------------------------------- shape calls (read only)
static uintptr_t pxsh_actor(uintptr_t sh)
{
	uintptr_t f;
	return px_fn(sh, game::kNxSh_GetActor, f) ? reinterpret_cast<PxPtr_fn>(f)(reinterpret_cast<void *>(sh)) : 0;
}
static int pxsh_group(uintptr_t sh)
{
	uintptr_t f;
	return px_fn(sh, game::kNxSh_GetGroup, f) ? (int)(reinterpret_cast<PxU32_fn>(f)(reinterpret_cast<void *>(sh)) & 0xFFFF) : -1;
}
static bool pxsh_mask(uintptr_t sh, uint32_t m[4])
{
	uintptr_t f;
	m[0] = m[1] = m[2] = m[3] = 0;
	if (!px_fn(sh, game::kNxSh_GetGroupsMask, f))
		return false;
	uint32_t t[4] = { 0, 0, 0, 0 };
	reinterpret_cast<PxMask_fn>(f)(reinterpret_cast<void *>(sh), t);
	memcpy(m, t, 16);
	return true;
}

// ---------------------------------------------------------------- the game's side
static int32_t px_rd32(uintptr_t a, int32_t dflt = -1)
{
	int32_t v = dflt;
	return rd(a, v) ? v : dflt;
}
// the five-way check: RigidBody class, movement type 1 / 2, [rb+0xC8] == actor, actor userData == rb, actor vtable as expected
static bool px_body(uintptr_t rb, uintptr_t &actor)
{
	actor = 0;
	if (!rb || !range_ok(rb, 0xCC, false) || !native_is(rb, game::kTypeRigidBody))
		return false;
	const int32_t mt = px_rd32(rb + game::kRB_MoveType);
	if (mt != 1 && mt != 2)
		return false;
	const uintptr_t a = rdp(rb + game::kRB_NxActor);
	if (!a || rdp(a + game::kNxObj_UserData) != rb || !px_actor_vt_ok(a))
		return false;
	actor = a;
	return true;
}
// articulated body of a collision node (0 when the node has none)
static uintptr_t px_ab_of(uintptr_t node)
{
	const uintptr_t h = node ? rdp(node + game::kNode_PhysHandle) : 0;
	return h ? rdp(h) : 0;
}
// the bodies of an AB (raw list entries)
static int px_ab_list(uintptr_t ab, uintptr_t *out, int max) { return ab ? list_read(ab + game::kAB_Bodies, out, max) : 0; }
// scene 0 and its write window: no simulate job posted, isWritable
static uintptr_t px_scene0() { const uintptr_t ps = rdp(game::kPhysicsSystem); return ps ? rdp(ps + game::kPS_Scene0) : 0; }
static bool px_window(uintptr_t &scene)
{
	scene = 0;
	const uintptr_t ps = rdp(game::kPhysicsSystem);
	const uintptr_t sc = ps ? rdp(ps + game::kPS_Scene0) : 0;
	uint8_t pend = 1;
	if (!ps || !sc || !rd(ps + game::kPS_SimPending0, pend) || pend != 0 || !px_scene_vt_ok(sc) || pxs_writable(sc) != 1)
	{
		InterlockedIncrement(&g_px_not_writable);
		return false;
	}
	scene = sc;
	return true;
}

// =====================================================================================================================
// code patches: keep dead bodies as ragdolls (PR1-3) and keep dead bodies when areas are tidied (DA)
// =====================================================================================================================
bool g_pg_feat_pr = false, g_pg_feat_da = false;
char g_pg_pr_msg[220] = "not checked", g_pg_da_msg[220] = "not checked";
bool g_pr_on = false, g_da_on = false; // patched now

// the 16 signature bytes with the add-on's patches applied where they fall inside them
static void pg_sig_patched(const game::Signature &s, uint8_t out[16])
{
	memcpy(out, s.bytes, 16);
	struct P { uintptr_t va; const uint8_t *b; int n; };
	const P ps[4] = { { game::kPatchDeadRest, game::kNop6, 2 }, { game::kPatchDeadLod, game::kNop6, 2 }, { game::kPatchDeadUber, game::kNop6, 6 },
		{ game::kPatchCharDeactivate, game::kPatchedCharDeactivate, 6 } };
	for (const P &p : ps)
		for (int i = 0; i < p.n; ++i)
			if (p.va + i >= s.va && p.va + i < s.va + 16)
				out[p.va + i - s.va] = p.b[i];
}
// 0 original, 1 patched by the add-on, -1 anything else
static int pg_sig_state(const game::Signature &s)
{
	if (!range_ok(s.va, 16, false))
		return -1;
	if (!memcmp(reinterpret_cast<const void *>(s.va), s.bytes, 16))
		return 0;
	uint8_t p[16];
	pg_sig_patched(s, p);
	return memcmp(reinterpret_cast<const void *>(s.va), p, 16) ? -1 : 1;
}
static int pg_pr_state()
{
	const int a = pg_sig_state(game::kSigDeadRest), b = pg_sig_state(game::kSigDeadLod), c = pg_sig_state(game::kSigDeadUber);
	if (a == 0 && b == 0 && c == 0)
		return 0;
	if (a == 1 && b == 1 && c == 1)
		return 1;
	// build 10: a mix of original and patched SITES is ours too (a failed install whose rollback write failed as well), so the
	// stale-patch cleanup puts it back instead of disabling the feature. The signature windows overlap the sites, so each site
	// is classified on its own and every other byte of the three windows must be the game's.
	struct Site { uintptr_t va; const uint8_t *orig; int n; };
	const Site sites[3] = { { game::kPatchDeadRest, game::kOrigDeadRest, 2 }, { game::kPatchDeadLod, game::kOrigDeadLod, 2 },
		{ game::kPatchDeadUber, game::kOrigDeadUber, 6 } };
	int ours = 0;
	for (const Site &st : sites)
	{
		if (code_holds(st.va, st.orig, (size_t)st.n))
			continue;
		if (!code_holds(st.va, game::kNop6, (size_t)st.n))
			return -1;
		++ours;
	}
	for (const game::Signature *sg : { &game::kSigDeadRest, &game::kSigDeadLod, &game::kSigDeadUber })
	{
		if (!range_ok(sg->va, 16, false))
			return -1;
		for (uintptr_t i = 0; i < 16; ++i)
		{
			const uintptr_t va = sg->va + i;
			bool in_site = false;
			for (const Site &st : sites)
				in_site |= va >= st.va && va < st.va + (uintptr_t)st.n;
			if (!in_site && *reinterpret_cast<const uint8_t *>(va) != sg->bytes[i])
				return -1;
		}
	}
	return ours ? 1 : -1;
}
static int pg_da_state() { return pg_sig_state(game::kSigCharDeactivate); }

static int pg_pr_uninstall()
{
	int n = 0;
	if (code_restore(game::kPatchDeadRest, game::kNop6, game::kOrigDeadRest, 2))
		++n;
	if (code_restore(game::kPatchDeadLod, game::kNop6, game::kOrigDeadLod, 2))
		++n;
	if (code_restore(game::kPatchDeadUber, game::kNop6, game::kOrigDeadUber, 6))
		++n;
	return n;
}
// all three or none
static bool pg_pr_install(char *why, size_t wn)
{
	if (pg_pr_state() != 0)
		return snprintf(why, wn, "%s", "the StateDead code is not as expected any more"), false;
	if (!code_write(game::kPatchDeadRest, game::kOrigDeadRest, game::kNop6, 2))
		return snprintf(why, wn, "%s", "the write at 0x6BB814 failed"), false;
	// build 10 (build-8 review leftover): the text says what the rollback left (a NOP that could not be put back stays in force
	// until the next start's stale-patch cleanup)
	const CodeSite cs[] = { { game::kPatchDeadRest, game::kOrigDeadRest, 2 }, { game::kPatchDeadLod, game::kOrigDeadLod, 2 },
		{ game::kPatchDeadUber, game::kOrigDeadUber, 6 } };
	char lb[200];
	if (!code_write(game::kPatchDeadLod, game::kOrigDeadLod, game::kNop6, 2))
	{
		pg_pr_uninstall();
		const int left = code_sites_left(cs, 3);
		return snprintf(why, wn, "the write at 0x6BB81B failed; %s", left ? code_left_text(left, false, lb, sizeof(lb)) : "0x6BB814 put back"), false;
	}
	if (!code_write(game::kPatchDeadUber, game::kOrigDeadUber, game::kNop6, 6))
	{
		pg_pr_uninstall();
		const int left = code_sites_left(cs, 3);
		return snprintf(why, wn, "the write at 0x6BB843 failed; %s", left ? code_left_text(left, false, lb, sizeof(lb)) : "0x6BB814 / 0x6BB81B put back"), false;
	}
	return true;
}
static bool pg_da_uninstall()
{
	return code_restore(game::kPatchCharDeactivate, game::kPatchedCharDeactivate, game::kOrigCharDeactivate, 6);
}
static bool pg_da_install()
{
	return pg_da_state() == 0 && code_write(game::kPatchCharDeactivate, game::kOrigCharDeactivate, game::kPatchedCharDeactivate, 6);
}

// start-up: signatures (a mismatch disables only that feature); our own patches from an earlier load are put back first
void pg_feature_check()
{
	// 0.2.0-preview17: the sweep guard (TODO 1j): a stale patch from an earlier load is put back first, then the site is checked
	if (sweep_guard_uninstall())
		wlog(lvl::warn, "Ragdolls: found this add-on's sweep guard at 0x6879ED from an earlier load; original bytes restored.");
	{
		char sw[200];
		g_feat_sweep = sig_check(game::kSigSweepTarget, sw, sizeof(sw));
		if (!g_feat_sweep)
			wlog(lvl::warn, "Ragdolls: sweep guard not available: %s. 'Keep dead bodies as ragdolls' still works, without the guard.", sw);
	}
	int s = pg_pr_state();
	if (s == 1)
	{
		const int n = pg_pr_uninstall();
		wlog(lvl::warn, "Ragdolls: found this add-on's StateDead patches from an earlier load (%d sites); original bytes restored.", n);
		s = pg_pr_state();
	}
	g_pg_feat_pr = s == 0;
	if (g_pg_feat_pr)
		snprintf(g_pg_pr_msg, sizeof(g_pg_pr_msg), "%s", "ok");
	else
	{
		snprintf(g_pg_pr_msg, sizeof(g_pg_pr_msg), "%s", "off (the StateDead code at 0x6BB806..0x6BB84C differs from the known exe)");
		wlog(lvl::error, "Ragdolls: %s. Only 'Keep dead bodies as ragdolls' is disabled.", g_pg_pr_msg);
	}
	s = pg_da_state();
	if (s == 1)
	{
		pg_da_uninstall();
		wlog(lvl::warn, "Bodies: found this add-on's patch at 0x68F295 from an earlier load; original bytes restored.");
		s = pg_da_state();
	}
	g_pg_feat_da = s == 0;
	if (g_pg_feat_da)
		snprintf(g_pg_da_msg, sizeof(g_pg_da_msg), "%s", "ok");
	else
	{
		snprintf(g_pg_da_msg, sizeof(g_pg_da_msg), "%s", "off (the code at 0x68F291 differs from the known exe)");
		wlog(lvl::error, "Bodies: %s. Only 'Keep dead bodies when the game tidies up an area' is disabled.", g_pg_da_msg);
	}
	uint32_t slot = 0;
	g_pg_hook_ok = rd(game::kSceneUpdateSlot, slot) && slot == game::kSceneUpdate;
}

// =====================================================================================================================
// state shared by 'present' and the post-update hook (under g_pg_lock)
// =====================================================================================================================
CRITICAL_SECTION g_pg_lock;
bool g_pg_lock_ready = false;

struct PgBring
{
	int brought, busy, bosses, not_fighting, near_, no_spot, refused, cands;
	char why[200];
	int n;
	uintptr_t ent[phys::kBringMax];
	float from[phys::kBringMax][3], to[phys::kBringMax][3];
};
struct PgBodies
{
	int mode, moved, bodies, frozen, invalid, no_spot, corpses;
	int nodes, recentred, visuals; // build 14: corpse nodes moved with their bodies
	int followed;                  // 0.2.0-preview15: visuals that hang under their root (moved with it, not separately)
	int cols, col0_cap;            // 0.2.0-preview27: stack columns used, bodies the first column takes under its ceiling
	float room0;                   //   room between the spot and the ceiling above it (0 = none found within 30 m)
	int restored;                  // 0.2.0-preview16: roots put back to their place against the bodies when they went limp
	char why[200];
};
// which status line of the panel an event also goes to (every event is logged)
enum PgLine { PG_LOG_ONLY, PG_LINE_GUN, PG_LINE_FLY };
struct PgEvent { int level; PgLine line; char text[240]; };
constexpr int kPgEvMax = 32;
// 0.2.0-preview16: rel_root / rel_vis = the root node's and the visual's world position minus the centroid of the physics bodies, taken
// the first time the corpse manager sees the body (about when it went limp); "Bring" / "Stack" put the nodes back to that place
// against the moved bodies. name: for the "no longer in the game's lists" line (the entity may be gone by then)
struct PgCorpse
{
	uintptr_t e;
	float gt0;
	bool lod, ev;
	bool brain;              // 0.2.0-preview20: command_deactivate sent (or no brain)
	bool brain_bad;          // still in the AI world 2 s after the send (counted once)
	uintptr_t brain_e;       // the brain it was sent to
	float brain_t;           // game time of the send
	int8_t sd;               // 0.2.0-preview21 (audit C-1, read only): command_is_in_state_dead at first sight: 1, 0, -1 no answer
	bool has_rel, has_vis;
	float rel_root[3], rel_vis[3];
	char name[40];
};

// probe snapshots (hook -> 'present')
struct PgP1
{
	int32_t frame;
	float gt;
	uint8_t pend0, pend1;
	int writable, nb_actors;
	float step;
	uint32_t hero, node, ab, rb, actor;
	int nbodies;
	char cls[20];
	int32_t ptype, mtype;
	uint32_t group, sheet;
	float rbmass;
	int ud_ok, vt_ok, dyn;
	float mass;
	int bflags[12], aflags[7];
	float apos[3], rootpos[3], nodepos[3], vel[3];
	int nshapes;
	uint32_t sh0, sh0_vt, sh0_ud;
	int sh0_actor_ok, sh0_group;
	uint32_t sh0_mask[4];
	uint32_t M;
	float C[3], m70[3], F[3], dot;
	int f_ok;
	int ray_done;
	float sdist;
	int sgroup;
	char scls[20];
	uint32_t ssheet;
	float ddist;
	int dgroup;
	char dcls[20];
	int32_t dmove;
	float dmass;
	uint32_t dmask[4];
	char downer[48];
	bool has_matrix;
	uint32_t matrix[32];
};
struct PgP2Corpse
{
	uint32_t e;
	char name[40];
	float since;
	int32_t placeholder, pstate;
	uint8_t in_act, in_lod;
	int cap;           // 1 capsule actor present
	float cap_y, cap_vy;
	int nbodies, awake;
	float c[3];
};
struct PgP2
{
	float gt;
	int nact, nlod, nb_actors, ncorpses;
	float step;
	PgP2Corpse c[32];
};
struct PgP3
{
	int32_t frame;
	float gt;
	int32_t pstate, dcc;
	int ok;
	float apos[3], vel[3], node[3], root[3], gn[3];
	uint32_t bflags;
	uint8_t pend0;
};
struct PgP4Body { uint32_t rb; int group; uint32_t mask[4]; };
struct PgP4
{
	int done;
	char why[160];
	uint32_t cap_mask[4];
	int cap_group, ncorpses;
	uint32_t corpse[8];
	PgP4Body body[8][3];
	int pair[8];
};

struct PgShared
{
	// options ('present' -> hook, every frame)
	bool persist, kick, gun_on, gun_living, writes;
	bool gun_frozen; // 0.2.0-preview16: the game's time multiplier is 0 (the held body is moved, not pushed)
	float kick_strength, gun_throw;
	int fly_mode;
	float fly_vel[3];
	// requests
	int bring_req, bodies_req, gun_req, fly_req; // gun: 1 grab / drop, 2 throw, 3 drop (forced); fly: 1 start, 2 stop, 3 stop (forced)
	int bring_max;
	bool bring_fighting;
	phys::Trail trail;
	float hero_pos[3];
	uintptr_t hero;
	int32_t scene;
	bool kill_ok;
	float kill_y;
	ULONGLONG deadline;
	// probes
	int p1_left, p1_tick, p3_left;
	bool p1_matrix_done;
	bool p2_req, p4_req;
	// results (hook -> 'present')
	bool bring_done, bodies_done, p4_done;
	PgBring bring;
	PgBodies bodies;
	PgP4 p4;
	PgEvent ev[kPgEvMax]; // 0.2.0-preview19: 32 (was 8, the rest dropped without a note: a reload with 13 kept bodies)
	int ev_n, ev_dropped;
	// fly (hook owned)
	bool fly_on;
	int fly_cur;               // mode in use
	uintptr_t fly_hero, fly_rb, fly_actor;
	phys::FlySave fly_save;
	uint32_t fly_raised;
	bool fly_raised_coll;
	float fly_p[3], fly_free[16][3], fly_free_gt;
	int fly_free_n, fly_free_i;
	bool fly_wall_warned;      // forced off inside a wall with no free spot: said once (0.2.0-preview6 review fix)
	// gun (hook owned)
	bool gun_held;
	uintptr_t gun_owner;
	int gun_n, gun_group;
	uintptr_t gun_rb[24], gun_actor[24];
	float gun_hold, gun_t0, gun_far_since, gun_mass;
	int gun_frame;
	// 0.2.0-preview22: turning and distance. gun_turn: queued by 'present' (yaw, pitch, roll in radians, distance in metres), taken by
	// the hook; gun_orient: the live hold also keeps an orientation (from the first turn on), that of body gun_ref (the heaviest),
	// target gun_q (x, y, z, w)
	float gun_turn[4];
	int vis_next;              // 0.2.0-preview22: kept-body count at which the next AI visibility probe runs (0 = 24)
	int vis_n;                 // its lines (own buffer: the 32-line event ring can be full in that very frame)
	char vis[28][240];
	bool gun_orient, gun_quat_warned;
	int gun_ref;
	float gun_q[4];
	char gun_name[64];
	// corpse manager / kick (hook owned)
	PgCorpse corpse[128];
	int corpse_n;
	int kick_tick;
	struct KB { uintptr_t rb, actor; int ci; } kb[256];
	int kb_n;
	uintptr_t kb_corpse[64];
	float kb_last[64];
	int kb_corpses;
	int scan_tick;
	int movable, frozen;      // corpses with physics / without (last scan)
};
static PgShared g_ps;
// g_pg_live and g_pg_hook_ok are defined in level.cpp before the hook (extern: wm_common.h)
volatile LONG g_pg_lod_released = 0, g_pg_ev_sent = 0, g_pg_kicks = 0;
// 0.2.0-preview20 (TODO 1m): kept bodies' AI brains (hook writes, 'present' reads)
volatile LONG g_pg_brain_sent = 0, g_pg_brain_none = 0, g_pg_brain_failed = 0, g_pg_brain_hold = 0, g_pg_brain_hold_max = 0,
              g_pg_pr_suspend = 0, g_pg_noslot = 0, g_pg_notdead = 0, g_pg_brain_freed = 0, g_pg_ai_free = -1;
static volatile LONG g_pg_gun_moved = 0; // 0.2.0-preview16: frames the frozen gun moved the held body
static volatile LONG g_pg_gun_turns = 0; // 0.2.0-preview22: frames a queued turn was applied
static volatile LONG g_pg_gun_node_moves = 0; // 0.2.0-preview19: of those, frames that also moved the character's node
static volatile LONG g_pg_calls = 0, g_pg_ev_early = 0, g_pg_gun_frames = 0, g_pg_fly_frames = 0, g_pg_moved_bodies = 0,
	g_pg_brought = 0;

// P1 / P3 / P2 rings (hook writes, 'present' drains)
static PgP1 g_pgp1_ring[12];
static PgP3 g_pgp3_ring[64];
static PgP2 g_pgp2_ring[4];
static volatile LONG g_pgp1_w = 0, g_pgp3_w = 0, g_pgp2_w = 0;
static LONG g_pgp1_r = 0, g_pgp3_r = 0, g_pgp2_r = 0;

static void pg_ev(PgShared &c, PgLine line, int level, const char *fmt, ...) __attribute__((format(gnu_printf, 4, 5)));
static void pg_ev(PgShared &c, PgLine line, int level, const char *fmt, ...)
{
	if (c.ev_n >= kPgEvMax)
		return (void)++c.ev_dropped;
	PgEvent &e = c.ev[c.ev_n++];
	e.level = level;
	e.line = line;
	va_list a;
	va_start(a, fmt);
	vsnprintf(e.text, sizeof(e.text), fmt, a);
	va_end(a);
}

// =====================================================================================================================
// hook-side helpers (fresh pointers every call)
// =====================================================================================================================
static bool pg_rc_own = false;
static void pg_rc_begin()
{
	pg_rc_own = g_rcache_thread == 0;
	if (pg_rc_own)
		rcache_begin_frame();
}
static void pg_rc_end()
{
	if (pg_rc_own)
		rcache_end_frame();
	pg_rc_own = false;
}

struct PgLists
{
	uintptr_t act[512], lodl[64], lod, clm;
	int na, nl;
};
static PgLists g_pgl;
static void pg_lists(PgLists &l)
{
	l.clm = members_of(rdp(game::kCharacterLib));
	l.na = l.clm ? list_read(rdp(l.clm + game::kCL_ActiveList), l.act, 512) : 0;
	l.lod = l.clm ? rdp(l.clm + game::kCL_LodCtrl) : 0;
	const uintptr_t lm = members_of(l.lod);
	l.nl = lm ? list_read(rdp(lm + game::kLOD_EnemyList), l.lodl, 64) : 0;
}
static bool pg_playable_def(uintptr_t m)
{
	int32_t pl = -1;
	const uintptr_t dm = members_of(rdp(m + game::kCR_Def));
	return dm && rd(dm + game::kDef_Playable, pl) && pl != -1;
}
// a dead, non-playable CharacterRoot that the game has not shut down yet (members+0x198 m_tisplaceholder still 0)
static bool pg_dead_enemy(uintptr_t e)
{
	if (!e || !derives_from(e, game::kClassCharacterRoot))
		return false;
	const uintptr_t m = members_of(e);
	float hp = 1.0f;
	int32_t ph = 1;
	return m && !pg_playable_def(m) && rd(m + game::kCR_Health, hp) && !(hp > 0.0f) && rd(m + game::kCR_IsPlaceholder, ph) && ph == 0;
}
static int32_t pg_placeholder(uintptr_t e) { return px_rd32(members_of(e) + game::kCR_IsPlaceholder, -1); }
static uintptr_t pg_visual(uintptr_t e) { return rdp(members_of(e) + game::kCR_Visual); }
static uintptr_t pg_capnode(uintptr_t e) { return rdp(members_of(e) + game::kCR_Physics); }
// the capsule body of a character: list[0] of its CharacterPhysics node's articulated body
static bool pg_capsule(uintptr_t e, uintptr_t &rb, uintptr_t &actor)
{
	uintptr_t b[4];
	rb = actor = 0;
	if (px_ab_list(px_ab_of(pg_capnode(e)), b, 4) < 1)
		return false;
	rb = b[0];
	return px_body(rb, actor);
}
// the ragdoll bodies of a character's visual: st 0 ok (all valid, movable), 1 frozen (no AB / no bodies), 2 some body invalid / not dynamic
static int pg_rag_bodies(uintptr_t e, uintptr_t *rb, uintptr_t *ac, int max, int &st)
{
	uintptr_t b[32];
	const int n = px_ab_list(px_ab_of(pg_visual(e)), b, 32);
	st = 1;
	if (n <= 0)
		return 0;
	int k = 0;
	for (int i = 0; i < n; ++i)
	{
		uintptr_t a = 0;
		if (!px_body(b[i], a) || px_rd32(b[i] + game::kRB_MoveType) != 2 || !pxa_dynamic(a))
		{
			st = 2;
			return 0;
		}
		if (k < max)
			rb[k] = b[i], ac[k] = a, ++k;
	}
	st = 0;
	return k;
}
static uintptr_t pg_hook_hero()
{
	const HookHeroes hh = hook_heroes();
	return hh.active >= 0 ? hh.e[hh.active] : 0;
}
static void pg_name(uintptr_t e, char *out, size_t n)
{
	if (!rd_cstr(rdp(e + game::kEntName), out, n) || !out[0])
		snprintf(out, n, "0x%08X", (unsigned)e);
}
// the camera of the last frame: position C (M+0x60) and forward F (third column of the view matrix M+0x180)
static bool pg_camera(float C[3], float F[3], uintptr_t *Mout = nullptr)
{
	const uintptr_t M = rdp(game::kMasterRA);
	float V[16];
	if (Mout)
		*Mout = M;
	return M && rd(M + game::kMR_CamPos, *reinterpret_cast<float(*)[3]>(C)) && rd(M + game::kMR_View, V) && phys::finite3(C) && phys::view_forward(V, F);
}
// 0.2.0-preview22: also the camera's right and up (first and second columns of the same view matrix), made orthogonal to F
static bool pg_camera_basis(float C[3], float F[3], float Rt[3], float Up[3])
{
	const uintptr_t M = rdp(game::kMasterRA);
	float V[16];
	if (!M || !rd(M + game::kMR_CamPos, *reinterpret_cast<float(*)[3]>(C)) || !rd(M + game::kMR_View, V) || !phys::finite3(C) || !phys::view_forward(V, F))
		return false;
	const float u0[3] = { V[1], V[5], V[9] };
	phys::cross3(u0, F, Rt);
	const float r0[3] = { V[0], V[4], V[8] };
	if (phys::dot3(Rt, r0) < 0.0f)
		Rt[0] = -Rt[0], Rt[1] = -Rt[1], Rt[2] = -Rt[2];
	if (!phys::unit3(Rt))
		return false;
	phys::cross3(F, Rt, Up);
	if (phys::dot3(Up, u0) < 0.0f)
		Up[0] = -Up[0], Up[1] = -Up[1], Up[2] = -Up[2];
	return phys::unit3(Up);
}

// =====================================================================================================================
// corpse manager (hook; while "Keep dead bodies as ragdolls" is on), every 6th call
// =====================================================================================================================
// 0.2.0-preview22 (TODO 1m): which link from "alive" to "the heroes can target it" breaks. Per hero: its brain's visible enemies
// (command_get_all_targets_no_exception, the list the target choice starts from; the returned list is not freed: a few hundred bytes per
// probe). Per living non-playable character: its brain (enabled, flags bit 0, faction), its Kaim entity (in the world, world, profile,
// slot) and whether each hero's list has it. Header: the AI world's entity count / MaxEntity and the profile pool use / capacity
// 0.2.0-preview22: order entities by the distance of their node from p (nearest first, or farthest first); unreadable positions last
static void pg_sort_by_dist(uintptr_t *e, int n, const float p[3], bool farthest)
{
	float d[128];
	for (int i = 0; i < n && i < 128; ++i)
	{
		float q[3];
		d[i] = rd(e[i] + game::kNode_WorldPos, q) && phys::finite3(q) ? phys::dist3(q, p) : (farthest ? -1.0f : 1e9f);
	}
	phys::sort_by_key(d, e, n < 128 ? n : 128, farthest);
}
static void pg_vis(PgShared &c, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static void pg_vis(PgShared &c, const char *fmt, ...)
{
	if (c.vis_n >= 28)
		return;
	va_list a;
	va_start(a, fmt);
	vsnprintf(c.vis[c.vis_n++], sizeof(c.vis[0]), fmt, a);
	va_end(a);
}
static void pg_vis_probe(PgShared &c, const PgLists &l)
{
	c.vis_n = 0;
	uintptr_t kworld = 0, kprof = 0;
	uintptr_t hv[2][64];
	int nhv[2] = { -1, -1 };
	const uintptr_t pl = l.clm ? rdp(l.clm + game::kCL_PlayableList) : 0;
	char hl[2][200] = { "", "" };
	for (int i = 0, n = list_count(pl); i < n && i < 2; ++i)
	{
		const uintptr_t h = list_get(pl, i), m = members_of(h);
		const uintptr_t br = m ? rdp(m + game::kCR_AIBrain) : 0, ke = br ? rdp(br + game::kAIB_KaimEntity) : 0;
		if (br && derives_from(br, game::kClassCharacterAIBrain))
		{
			uint32_t r[8] = { 0 };
			if (sbh()(reinterpret_cast<void *>(br), nullptr, game::kHashGetAllTargetsNoExc, r) && r[0])
				nhv[i] = list_read((uintptr_t)r[0], hv[i], 64);
		}
		if (ke && !kworld)
			kworld = rdp(ke + game::kKaim_World), kprof = rdp(ke + game::kKaim_Profile);
		snprintf(hl[i], sizeof(hl[i]), "hero %d 0x%08X brain 0x%08X en %d faction %d kent 0x%08X world %d slot 0x%08X: %d visible enemies", i, (unsigned)h,
			(unsigned)br, br ? (int)(rd32(br + game::kNode_Enabled, -1) & 0xFF) : -1, br ? rd32(br + game::kAIB_Faction, -1) : -1, (unsigned)ke,
			ke ? (int)(rd32(ke + game::kKaim_Flags, 0) & 1) : -1, ke ? (unsigned)rdp(ke + game::kKaim_Slot) : 0u, nhv[i]);
	}
	const uintptr_t wl = kworld ? rdp(kworld + 0x14) : 0, pool = kprof ? rdp(kprof + 0x08) : 0;
	const uintptr_t aw = rdp(game::kAIWorldNode);
	pg_vis(c, "AI visibility probe at %d kept bodies: AI world %d of %d entities, profile pool %d of %d, entity stock %d left; active list %d, LOD list %d.",
		c.corpse_n, wl ? rd32(wl + 0x14, -1) : -1, kworld ? rd32(kworld + 0x10, -1) : -1, pool ? rd32(pool + 0x14, -1) : -1, pool ? rd32(pool + 0x18, -1) : -1,
		aw ? (int)(rd32(aw + game::kAIW_FreeCount, -1) & 0xFFFFFF) : -1, l.na, l.nl);
	for (int i = 0; i < 2; ++i)
		if (hl[i][0])
			pg_vis(c, "  %s.", hl[i]);
	int shown = 0, hidden = 0;
	for (int i = 0; i < l.na; ++i)
	{
		const uintptr_t e = l.act[i], m = members_of(e);
		float hp = 0.0f;
		if (!m || !derives_from(e, game::kClassCharacterRoot) || pg_playable_def(m) || !rd(m + game::kCR_Health, hp) || !(hp > 0.0f))
			continue;
		const uintptr_t br = rdp(m + game::kCR_AIBrain), ke = br ? rdp(br + game::kAIB_KaimEntity) : 0;
		const int v0 = nhv[0] < 0 ? -1 : in_array(hv[0], nhv[0], e) ? 1 : 0, v1 = nhv[1] < 0 ? -1 : in_array(hv[1], nhv[1], e) ? 1 : 0;
		if (c.vis_n >= 24)
		{
			++hidden;
			continue;
		}
		char nm[40];
		pg_name(e, nm, sizeof(nm));
		pg_vis(c, "  #%d 0x%08X %s hp %.0f | brain 0x%08X en %d fl %d faction %d | kent 0x%08X world %d profile 0x%08X slot 0x%08X | seen by "
			"hero 0 %d, hero 1 %d | placeholder %d", i, (unsigned)e, nm, hp, (unsigned)br, br ? (int)(rd32(br + game::kNode_Enabled, -1) & 0xFF) : -1,
			br ? (int)(rd32(br + game::kNode_Flags, 0) & 1) : -1, br ? rd32(br + game::kAIB_Faction, -1) : -1, (unsigned)ke,
			ke ? (int)(rd32(ke + game::kKaim_Flags, 0) & 1) : -1, ke ? (unsigned)rdp(ke + game::kKaim_Profile) : 0u,
			ke ? (unsigned)rdp(ke + game::kKaim_Slot) : 0u, v0, v1, (int)pg_placeholder(e));
		++shown;
	}
	if (hidden)
		pg_vis(c, "  (%d more living characters not listed)", hidden);
	if (!shown)
		pg_vis(c, "%s", "  no living non-playable character in the active list.");
}

// rd_px: PhysX may be read (layer known, scene 0 idle): only then the bodies' centroid is taken for rel_root / rel_vis
static void pg_corpse_step(PgShared &c, float gt, bool rd_px)
{
	PgLists &l = g_pgl;
	pg_lists(l);
	for (int k = 0; k < c.corpse_n;)
	{
		const uintptr_t e = c.corpse[k].e;
		const bool listed = in_array(l.act, l.na, e) || in_array(l.lodl, l.nl, e);
		if (!listed || !pg_dead_enemy(e))
		{
			// 0.2.0-preview16 (TODO 1e, enemies that vanish): when and how a kept body left
			pg_ev(c, PG_LOG_ONLY, 0, "Ragdolls: body 0x%08X %s %s, %.1f s after it was first seen.", (unsigned)e, c.corpse[k].name,
				!listed ? "is no longer in the game's character lists" : "is no longer a dead enemy", gt - c.corpse[k].gt0);
			c.corpse[k] = c.corpse[--c.corpse_n];
		}
		else
			++k;
	}
	// the root / visual place against the bodies (pg_corpse_rel): taken once, retried for 3 s while the bodies are not all dynamic yet
	auto rel = [&](PgCorpse &p) {
		if (!rd_px)
			return 5;
		uintptr_t rbs[32], acs[32];
		int st = 0;
		const int n = pg_rag_bodies(p.e, rbs, acs, 24, st);
		float pos[24][3], cen[3], root[3];
		if (st != 0 || n <= 0)
			return st;
		for (int i = 0; i < n; ++i)
			if (!pxa_get_pos(acs[i], pos[i]))
				return 3;
		phys::centroid(pos, n, cen);
		if (!rd(p.e + game::kNode_WorldPos, root) || !phys::finite3(root))
			return 4;
		for (int j = 0; j < 3; ++j)
			p.rel_root[j] = root[j] - cen[j];
		const uintptr_t vis = pg_visual(p.e);
		float vp[3];
		p.has_vis = vis && vis != p.e && rd(vis + game::kNode_WorldPos, vp) && phys::finite3(vp);
		if (p.has_vis)
			for (int j = 0; j < 3; ++j)
				p.rel_vis[j] = vp[j] - cen[j];
		p.has_rel = true;
		return 0;
	};
	auto add = [&](uintptr_t e) {
		for (int k = 0; k < c.corpse_n; ++k)
			if (c.corpse[k].e == e)
				return;
		if (c.corpse_n < 128 && pg_dead_enemy(e))
		{
			PgCorpse &p = c.corpse[c.corpse_n++];
			memset(&p, 0, sizeof(p));
			p.e = e, p.gt0 = gt;
			pg_name(e, p.name, sizeof(p.name));
			// 0.2.0-preview21 (audit C-1): ask the game whether the body is in StateDead; read only, nothing is gated on it yet
			uint32_t sdr = 0;
			p.sd = sbh()(reinterpret_cast<void *>(e), nullptr, game::kHashIsInStateDead, &sdr) ? (sdr ? 1 : 0) : -1;
			if (p.sd != 1)
				InterlockedIncrement(&g_pg_notdead);
			const int st = rel(p);
			uintptr_t tmp[32];
			pg_ev(c, PG_LOG_ONLY, 0, "Ragdolls: new body 0x%08X %s (%s list%s, placeholder %d, %d physics bodies%s%s).", (unsigned)e, p.name,
				in_array(l.act, l.na, e) ? "active" : "LOD", in_array(l.act, l.na, e) && in_array(l.lodl, l.nl, e) ? " and LOD list" : "",
				(int)pg_placeholder(e), px_ab_list(px_ab_of(pg_visual(e)), tmp, 32),
				st == 0 ? "" : st == 1 ? "; no physics bodies" : st == 2 ? "; not all dynamic yet" : st == 5 ? "; physics not readable this frame" :
				"; position not readable", p.sd == 1 ? "" : p.sd == 0 ? "; not in StateDead" : "; StateDead query not answered");
		}
	};
	for (int i = 0; i < l.na; ++i)
		add(l.act[i]);
	for (int i = 0; i < l.nl; ++i)
		add(l.lodl[i]);
	const uintptr_t gec = rdp(members_of(rdp(game::kGameEventLib)));
	for (int k = 0; k < c.corpse_n; ++k)
		if (!c.corpse[k].has_rel && gt - c.corpse[k].gt0 < 3.0f)
			rel(c.corpse[k]);
	for (int k = 0; k < c.corpse_n; ++k)
	{
		PgCorpse &p = c.corpse[k];
		const bool in_act = in_array(l.act, l.na, p.e), in_lod = in_array(l.lodl, l.nl, p.e);
		bool released_now = false;
		// 0.2.0-preview17 (TODO 1j / 1e): not at first sight any more but as the game does it, when StateDead would end: 3 s after the
		// body was first seen and only once every physics body is limp (dynamic). [measured, build 16: bodies released at first sight,
		// still partly kinematic, left the game's character lists 0.1 s later and one of them crashed the attack sweep]
		bool release_due = gt - p.gt0 >= 3.0f;
		if (!p.lod && release_due)
		{
			uintptr_t rbs[32], acs[32];
			int st = 0;
			if (!rd_px)
				release_due = gt - p.gt0 >= 10.0f;
			else
				pg_rag_bodies(p.e, rbs, acs, 24, st);
			if (st == 2 && gt - p.gt0 < 10.0f)
				release_due = false; // a body still kinematic: the death transition is not over (10 s at most)
		}
		if (!p.lod && release_due)
		{
			if (in_lod && l.lod)
			{
				// the game's own call at shut-down / deactivate (0x68F24E): without it corpses keep the 16 "nearest enemy" slots and living
				// enemies further away become placeholders [inferred from 0x694E04]
				uint32_t a[8] = { (uint32_t)p.e, 0, 0, 0, 0, 0, 0, 0 }; // the engine reads 4 bytes
				sbh()(reinterpret_cast<void *>(l.lod), nullptr, game::kHashUnregisterEnemy, a);
				InterlockedIncrement(&g_pg_lod_released);
				released_now = true;
			}
			p.lod = true;
		}
		// 0.2.0-preview20 (TODO 1m): free the body's AI entity the way the game does at the end of StateDead
		// (DeleteCharacterRootFragment 0x67625B sends command_deactivate to m_eaibrain, args NULL); the brain node itself stays
		if (!p.brain && p.lod && pg_placeholder(p.e) == 0)
		{
			const uintptr_t br = rdp(members_of(p.e) + game::kCR_AIBrain);
			p.brain = true, p.brain_t = gt;
			if (br && derives_from(br, game::kClassCharacterAIBrain))
			{
				// 0.2.0-preview21 (review W-3): enabled 0 first, as CharacterRoot.DisableSubSystems does, so no enable change can
				// put the entity back (AIBrainNode vfunc 26 0x484BFC re-adds it on an enabled node)
				int32_t off = 0;
				reinterpret_cast<SetPropertyByHash_fn>(game::kSetPropertyByHash)(reinterpret_cast<void *>(br), nullptr, game::kHashEnabled, &off, 0);
				sbh()(reinterpret_cast<void *>(br), nullptr, game::kHashAIBrainDeactivate, nullptr);
				// 0.2.0-preview25: and give the entity back to the AIWorldNode's stock, as the brain's destructor does (build 21 in the
				// game: 37 deactivates, every entity out of the world, and still no entity for enemies past 2 + 32)
				if (rdp(game::kAIWorldNode) && rdp(br + game::kAIB_KaimEntity))
				{
					reinterpret_cast<void(__fastcall *)(void *, void *)>(game::kReleaseAIEntity)(reinterpret_cast<void *>(br), nullptr);
					InterlockedIncrement(&g_pg_brain_freed);
				}
				p.brain_e = br;
				InterlockedIncrement(&g_pg_brain_sent);
			}
			else
				InterlockedIncrement(&g_pg_brain_none);
		}
		// event 207 as StateDead sends it at its own shut-down, 3 s after the corpse was first seen; at once when it is only reachable
		// through the LOD list it has just left (the add-on could not see it any more)
		if (!p.ev && p.lod && pg_placeholder(p.e) == 0 && (gt - p.gt0 >= 3.0f || (released_now && !in_act)) && gec)
		{
			struct { int32_t id; uint32_t e; int32_t z; float f; uint32_t e2; uint32_t pad[3]; } a = { game::kEvSubsystemsDeleting, (uint32_t)p.e, 0, 0.0f, 0, { 0, 0, 0 } };
			sbh()(reinterpret_cast<void *>(gec), nullptr, game::kHashBroadcastEvent, &a);
			p.ev = true;
			InterlockedIncrement(&g_pg_ev_sent);
			if (gt - p.gt0 < 3.0f)
				InterlockedIncrement(&g_pg_ev_early);
		}
	}
	// 0.2.0-preview20: how many kept bodies still hold an AI entity in the Kynapse world (read only); a brain the add-on sent the
	// deactivate to 2 s ago that is still in the world counts as failed. 0.2.0-preview21 (review W-1): only those failed ones count
	// toward kKeptBrainCap (bodies in their first 3 .. 10 s hold an entry by design; a dense fight reached 16 of them)
	int hold = 0, stuck = 0;
	for (int k = 0; k < c.corpse_n; ++k)
	{
		PgCorpse &p = c.corpse[k];
		const uintptr_t br = p.brain ? p.brain_e : rdp(members_of(p.e) + game::kCR_AIBrain);
		// 0.2.0-preview25: a body holds an entity while its brain has one (in the AI world or not: the stock counts objects)
		const uintptr_t ke = br ? rdp(br + game::kAIB_KaimEntity) : 0;
		if (!ke)
			continue;
		++hold;
		if (p.brain && p.brain_e && !p.brain_bad && gt - p.brain_t >= 2.0f)
			p.brain_bad = true, InterlockedIncrement(&g_pg_brain_failed);
		if (p.brain_bad)
			++stuck;
	}
	InterlockedExchange(&g_pg_brain_hold, hold);
	// living enemies whose AI entity is in the world without a profile slot (the stuck-idle state; read only)
	int noslot = 0;
	for (int i = 0; i < l.na; ++i)
	{
		const uintptr_t e = l.act[i], m = members_of(e);
		float hp = 0.0f;
		if (!m || !derives_from(e, game::kClassCharacterRoot) || pg_playable_def(m) || !rd(m + game::kCR_Health, hp) || !(hp > 0.0f))
			continue;
		const uintptr_t br = rdp(m + game::kCR_AIBrain), ke = br ? rdp(br + game::kAIB_KaimEntity) : 0;
		uint8_t fl = 0;
		if (ke && rd(ke + game::kKaim_Flags, fl) && (fl & 1) && rdp(ke + game::kKaim_Profile) == 0)
			++noslot;
	}
	InterlockedExchange(&g_pg_noslot, noslot);
	{
		const uintptr_t aw = rdp(game::kAIWorldNode);
		InterlockedExchange(&g_pg_ai_free, aw ? (LONG)(rd32(aw + game::kAIW_FreeCount, -1) & 0xFFFFFF) : -1);
	}
	if (hold > g_pg_brain_hold_max)
		InterlockedExchange(&g_pg_brain_hold_max, hold);
	if (stuck >= game::kKeptBrainCap)
		InterlockedExchange(&g_pg_pr_suspend, 1);
	// 0.2.0-preview22 (TODO 1m: past about 32 kept bodies new enemies cannot be hit, with every AI slot free): one AI visibility snapshot
	// at 24, 26, ... 48 kept bodies
	if (!c.vis_next)
		c.vis_next = 24;
	if (c.corpse_n >= c.vis_next && c.vis_next <= 48)
	{
		pg_vis_probe(c, l);
		c.vis_next = (c.corpse_n / 2 + 1) * 2;
	}
}

// =====================================================================================================================
// bring enemies (build_now; hook)
// =====================================================================================================================
static void pg_bring_hook(PgShared &c)
{
	PgBring &r = c.bring;
	memset(&r, 0, sizeof(r));
	char why[160];
	if (GetTickCount64() > c.deadline)
		return (void)snprintf(r.why, sizeof(r.why), "%s", "expired: the game did not update for 2 s (minimised?)");
	const Hero hero = read_hero(c.hero);
	if (!hero.found || !hero.human || !(hero.health > 0.0f) || !hero.pos_ok)
		return (void)snprintf(r.why, sizeof(r.why), "%s", "the hero is not there any more");
	PgLists &l = g_pgl;
	pg_lists(l);
	struct C { uintptr_t e; float d; };
	static C cand[512];
	int nc = 0;
	for (int i = 0; i < l.na; ++i)
	{
		const uintptr_t e = l.act[i];
		if (e == c.hero)
			continue;
		const Hero h = read_hero(e);
		if (!h.found || !h.pos_ok)
			continue;
		const uintptr_t m = members_of(e);
		int32_t dtype = -1, mind = 0;
		rd(members_of(rdp(m + game::kCR_Def)) + game::kDef_Type, dtype);
		rd(m + game::kCR_StateOfMind, mind);
		phys::Cand cd = {};
		cd.character = true;
		cd.playable = h.human || h.partner || pg_playable_def(m);
		cd.placeholder = h.placeholder;
		cd.alive = h.health > 0.0f;
		cd.boss = is_boss(m) || dtype == game::kCharType_Underboss;
		cd.fighting = mind == 1;
		cd.dist = phys::dist3(h.pos, hero.pos);
		cd.busy = false;
		int w = phys::cand_why(cd, c.bring_fighting);
		if (w == phys::CW_OK && !tp_char_ok(h, why, sizeof(why))) // the grappling query is a SendByHash: only for real candidates
			w = phys::CW_BUSY;
		switch (w)
		{
		case phys::CW_OK: cand[nc++] = { e, cd.dist }; break;
		case phys::CW_BOSS: ++r.bosses; break;
		case phys::CW_BUSY: ++r.busy; break;
		case phys::CW_NOT_FIGHTING: ++r.not_fighting; break;
		case phys::CW_NEAR: ++r.near_; break;
		default: break;
		}
	}
	r.cands = nc;
	for (int a = 1; a < nc; ++a) // nearest first
	{
		const C v = cand[a];
		int b = a - 1;
		while (b >= 0 && cand[b].d > v.d)
			cand[b + 1] = cand[b], --b;
		cand[b + 1] = v;
	}
	const int want = phys::bring_count(nc, c.bring_max);
	float spots[phys::kBringMax][3];
	const int ns = phys::pick_spots(c.trail, hero.pos, c.scene, c.kill_ok, c.kill_y, want, spots, 1.5f, 1.5f);
	for (int i = 0; i < want; ++i)
	{
		if (i >= ns)
		{
			++r.no_spot;
			continue;
		}
		float q[4];
		if (!read_orient(cand[i].e, q))
			q[0] = q[1] = q[2] = 0.0f, q[3] = 1.0f;
		float a7[7] = { spots[i][0], spots[i][1] + 0.05f, spots[i][2], q[0], q[1], q[2], q[3] };
		const Hero h = read_hero(cand[i].e);
		const uint8_t al = sbh()(reinterpret_cast<void *>(cand[i].e), nullptr, game::kHashTeleport, a7);
		if (!al)
		{
			++r.refused;
			continue;
		}
		++r.brought;
		InterlockedIncrement(&g_pg_brought);
		if (r.n < phys::kBringMax)
		{
			r.ent[r.n] = cand[i].e;
			memcpy(r.from[r.n], h.pos, 12);
			memcpy(r.to[r.n], a7, 12);
			++r.n;
		}
	}
}

// =====================================================================================================================
// bring / stack bodies (experimental; hook, write window)
// =====================================================================================================================
// build 14: a dead character's own node stays where its ragdoll went limp (the game stops updating the node matrix then [measured:
// RAGDOLL_RIG.md "While the game runs"]); only the bone bodies follow "Bring" / "Stack". After many moves the node can be far
// from the body (user report: outfit layers clipping after many Brings, kicking does not undo it); what the game decides from the
// node (level of detail, bounds, lights) is not established. So the node moves by the same offset (Transform::SetWorldPos, the
// camera group's setter); a node that is already more than 2 m (horizontally) from its body is put under the body instead. If the
// character's visual is a separate node that did not follow, it gets the same move.
static void pg_move_corpse_node(uintptr_t e, const float cen[3], const float off[3], PgBodies &r, const PgCorpse *rec)
{
	if (!g_cam_feat_ok)
		return;
	float root[3];
	if (!rd(e + game::kNode_WorldPos, root) || !phys::finite3(root))
		return;
	const float dx = root[0] - cen[0], dz = root[2] - cen[2];
	float np[4];
	// 0.2.0-preview16 (TODO 1d): the place the corpse manager took when the body went limp, against the moved bodies; the 2 m guess
	// below only without it (bodies kept as ragdolls before the corpse manager saw them)
	const bool restore = rec && rec->has_rel;
	if (restore)
	{
		for (int j = 0; j < 3; ++j)
			np[j] = cen[j] + off[j] + rec->rel_root[j];
		++r.restored;
	}
	else if (dx * dx + dz * dz > 4.0f)
	{
		np[0] = cen[0] + off[0], np[1] = cen[1] + off[1] - 0.2f, np[2] = cen[2] + off[2];
		++r.recentred;
	}
	else
		np[0] = root[0] + off[0], np[1] = root[1] + off[1], np[2] = root[2] + off[2];
	np[3] = 1.0f;
	const uintptr_t m = members_of(e), vis = m ? rdp(m + game::kCR_Visual) : 0;
	float vb[3] = {};
	const bool vok = vis && vis != e && rd(vis + game::kNode_WorldPos, vb) && phys::finite3(vb);
	// 0.2.0-preview15 (review MINOR-9): whether the visual follows the root is read from its parent chain (transform +0x40), not
	// from its world position right after the move (that is only right if the engine updates child matrices at once, which is not
	// established; if it did not, the visual would be moved twice)
	bool child = false;
	if (vok)
	{
		uintptr_t t = rdp(vis + game::kNode_ParentTr);
		for (int i = 0; i < 16 && t && !child; ++i)
		{
			child = t == e + game::kNode_World;
			t = rdp(t + game::kNode_TrOffParent);
		}
	}
	cam_set_world_pos(e, np);
	++r.nodes;
	const float d[3] = { np[0] - root[0], np[1] - root[1], np[2] - root[2] };
	if (child)
		++r.followed;
	else if (vok && restore && rec->has_vis)
	{
		const float vp[4] = { cen[0] + off[0] + rec->rel_vis[0], cen[1] + off[1] + rec->rel_vis[1], cen[2] + off[2] + rec->rel_vis[2], 1.0f };
		cam_set_world_pos(vis, vp);
		++r.visuals;
	}
	else if (vok && d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 1e-4f)
	{
		const float vp[4] = { vb[0] + d[0], vb[1] + d[1], vb[2] + d[2], 1.0f };
		cam_set_world_pos(vis, vp);
		++r.visuals;
	}
}

static void pg_bodies_hook(PgShared &c, uintptr_t scene)
{
	PgBodies &r = c.bodies;
	memset(&r, 0, sizeof(r));
	r.mode = c.bodies_req;
	if (GetTickCount64() > c.deadline)
		return (void)snprintf(r.why, sizeof(r.why), "%s", "expired: the game did not update for 2 s");
	if (!scene)
		return (void)snprintf(r.why, sizeof(r.why), "%s", "the physics scene is not writable right now (try again)");
	if (!c.writes)
		return (void)snprintf(r.why, sizeof(r.why), "%s", "the PhysX build is unknown (tick the unknown-build box to allow writes)");
	const Hero hero = read_hero(c.hero);
	if (!hero.found || !hero.pos_ok)
		return (void)snprintf(r.why, sizeof(r.why), "%s", "the hero is not there any more");
	PgLists &l = g_pgl;
	pg_lists(l);
	static uintptr_t cs[128];
	int ncs = 0;
	auto add = [&](uintptr_t e) {
		if (ncs < 128 && !in_array(cs, ncs, e) && pg_dead_enemy(e))
			cs[ncs++] = e;
	};
	for (int i = 0; i < l.na; ++i)
		add(l.act[i]);
	for (int i = 0; i < l.nl; ++i)
		add(l.lodl[i]);
	r.corpses = ncs;
	// 0.2.0-preview22: the farthest bodies first (before, always the first 24 of the game's lists, so with more kept bodies the newest never
	// moved). 0.2.0-preview27: up to kBodiesPerPress (64) per press, was 24 (in-game: a stack of 40 bodies took two presses)
	pg_sort_by_dist(cs, ncs, hero.pos, true);
	float spots[phys::kBodiesPerPress][3], stack[3];
	int nspots = 0;
	bool have_stack = false;
	if (c.bodies_req == 1)
		nspots = phys::pick_spots(c.trail, hero.pos, c.scene, c.kill_ok, c.kill_y, phys::kBodiesPerPress, spots, 1.5f, 1.5f);
	else
		have_stack = phys::stack_spot(c.trail, hero.pos, c.scene, c.kill_ok, c.kill_y, stack);
	uint32_t seed = 0x5EED1234u ^ (uint32_t)GetTickCount64();
	int k = 0;
	// 0.2.0-preview27: stack columns, each filled up to what fits under the ceiling straight above its place (a static-shape ray up)
	int col = 0, row = 0, cap = 0;
	auto col_cap = [&](int cc) {
		float dx, dz;
		phys::stack_column_xz(cc, dx, dz);
		const float o[3] = { stack[0] + dx, stack[1] + 0.3f, stack[2] + dz }, up[3] = { 0.0f, 1.0f, 0.0f };
		PxHit h;
		const float room = pxs_raycast(scene, o, up, game::kNxStaticShapes, 0xFFFFFFFFu, 30.0f, h) ? h.impact[1] - stack[1] : 0.0f;
		const int n = phys::stack_capacity(room);
		if (cc == 0)
			r.room0 = room, r.col0_cap = n;
		r.cols = cc + 1;
		return n;
	};
	for (int i = 0; i < ncs && k < phys::kBodiesPerPress; ++i)
	{
		uintptr_t rb[32], ac[32];
		int st = 0;
		const int n = pg_rag_bodies(cs[i], rb, ac, 32, st);
		if (st == 1)
		{
			++r.frozen;
			continue;
		}
		if (st == 2 || n <= 0)
		{
			++r.invalid;
			continue;
		}
		float p[32][3], cen[3];
		bool ok = true;
		for (int b = 0; b < n && ok; ++b)
			ok = pxa_get_pos(ac[b], p[b]);
		if (!ok)
		{
			++r.invalid;
			continue;
		}
		phys::centroid(p, n, cen);
		float T[3];
		if (c.bodies_req == 1)
		{
			if (k >= nspots)
			{
				++r.no_spot;
				continue;
			}
			T[0] = spots[k][0], T[1] = spots[k][1] + 0.4f, T[2] = spots[k][2];
		}
		else
		{
			if (!have_stack)
			{
				++r.no_spot;
				continue;
			}
			if (!cap)
				cap = col_cap(0);
			else if (row >= cap)
				cap = col_cap(++col), row = 0;
			phys::stack_target(stack, col, row++, seed, T);
		}
		float off[3];
		phys::move_offset(cen, T, c.kill_ok, c.kill_y, off);
		static const float z[3] = { 0, 0, 0 };
		for (int b = 0; b < n; ++b)
		{
			const float q[3] = { p[b][0] + off[0], p[b][1] + off[1], p[b][2] + off[2] };
			pxa_set_pos(ac[b], q);
			pxa_set_vel(ac[b], z);
			pxa_set_angvel(ac[b], z);
			pxa_wake(ac[b], 0.4f);
		}
		const PgCorpse *rec = nullptr;
		for (int k = 0; k < c.corpse_n && !rec; ++k)
			if (c.corpse[k].e == cs[i])
				rec = &c.corpse[k];
		pg_move_corpse_node(cs[i], cen, off, r, rec);
		++k;
		r.bodies += n;
		InterlockedExchangeAdd(&g_pg_moved_bodies, n);
	}
	r.moved = k;
}

// =====================================================================================================================
// corpse kick (experimental; hook, write window)
// =====================================================================================================================
static void pg_kick_scan(PgShared &c, uintptr_t hero)
{
	PgLists &l = g_pgl;
	pg_lists(l);
	// 0.2.0-preview22: the corpses nearest the hero first (the body list holds 256 bodies, about 15 corpses; before, the first ones of the
	// game's lists, so with more kept bodies the newest could not be kicked)
	static uintptr_t cand[128];
	int nc = 0;
	for (int i = 0; i < l.na + l.nl && nc < 128; ++i)
	{
		const uintptr_t e = i < l.na ? l.act[i] : l.lodl[i - l.na];
		if (e && !in_array(cand, nc, e))
			cand[nc++] = e;
	}
	const Hero hh = read_hero(hero);
	if (hh.found && hh.pos_ok)
		pg_sort_by_dist(cand, nc, hh.pos, false);
	uintptr_t old_e[64];
	float old_t[64];
	const int old_n = c.kb_corpses;
	memcpy(old_e, c.kb_corpse, sizeof(old_e));
	memcpy(old_t, c.kb_last, sizeof(old_t));
	c.kb_n = c.kb_corpses = 0;
	c.movable = c.frozen = 0;
	static uintptr_t seen[64];
	int ns = 0;
	auto take = [&](uintptr_t e) {
		if (ns >= 64 || in_array(seen, ns, e) || !pg_dead_enemy(e))
			return;
		seen[ns++] = e;
		uintptr_t rb[32], ac[32];
		int st = 0;
		const int n = pg_rag_bodies(e, rb, ac, 32, st);
		if (st == 1)
			++c.frozen;
		if (st != 0 || n <= 0 || c.kb_corpses >= 64)
			return;
		++c.movable;
		const int ci = c.kb_corpses++;
		float last = -1000.0f;
		for (int j = 0; j < old_n; ++j) // keep the rate limit of a corpse already known
			if (old_e[j] == e)
				last = old_t[j];
		c.kb_corpse[ci] = e;
		c.kb_last[ci] = last;
		for (int b = 0; b < n && c.kb_n < 256; ++b)
			c.kb[c.kb_n++] = { rb[b], ac[b], ci };
	};
	for (int i = 0; i < nc; ++i)
		take(cand[i]);
}
static void pg_kick_hook(PgShared &c, uintptr_t hero, float gt)
{
	uintptr_t rb, cap;
	float cp[3], cv[3];
	if (!pg_capsule(hero, rb, cap) || !pxa_dynamic(cap) || !pxa_get_pos(cap, cp) || !pxa_get_vel(cap, cv))
		return;
	// build 8 (review B7): a standing hero kicks nothing (kick_vec's own rule), so the per-body PhysX calls below are skipped
	// altogether while he stands; while he moves, body i is kicked once (the inner loop starts after it)
	if (!(cv[0] * cv[0] + cv[2] * cv[2] >= phys::kKickMinSpeed * phys::kKickMinSpeed))
		return;
	for (int i = 0; i < c.kb_n; ++i)
	{
		PgShared::KB &k = c.kb[i];
		uintptr_t a = 0;
		if (!px_body(k.rb, a) || a != k.actor)
			continue; // gone since the scan: never touched
		if (gt - c.kb_last[k.ci] < phys::kKickRate && gt >= c.kb_last[k.ci])
			continue;
		float bp[3], dv[3];
		if (!pxa_get_pos(a, bp) || !phys::kick_vec(cp, cv, bp, c.kick_strength, dv) || !pxa_dynamic(a))
			continue;
		pxa_add_force(a, dv, game::kNxVelocityChange);
		// every other body of this corpse inside the band gets the kick in this frame; the corpse then waits 0.15 s
		for (int j = i + 1; j < c.kb_n; ++j)
		{
			if (c.kb[j].ci != k.ci)
				continue;
			uintptr_t aj = 0;
			float pj[3], vj[3];
			if (px_body(c.kb[j].rb, aj) && aj == c.kb[j].actor && pxa_get_pos(aj, pj) && phys::kick_vec(cp, cv, pj, c.kick_strength, vj) && pxa_dynamic(aj))
				pxa_add_force(aj, vj, game::kNxVelocityChange);
		}
		c.kb_last[k.ci] = gt;
		InterlockedIncrement(&g_pg_kicks);
	}
}

// =====================================================================================================================
// physics gun (experimental; hook, write window)
// =====================================================================================================================
static bool pg_ab_has(uintptr_t node, uintptr_t rb)
{
	uintptr_t b[32];
	const int n = px_ab_list(px_ab_of(node), b, 32);
	return n > 0 && in_array(b, n, rb);
}
static void pg_gun_drop(PgShared &c, const char *why, bool quiet = false)
{
	if (!c.gun_held)
		return;
	c.gun_held = false;
	c.gun_n = 0;
	if (!quiet)
		pg_ev(c, PG_LINE_GUN, 0, "Gun: dropped (%s).", why);
}
static void pg_gun_grab(PgShared &c, uintptr_t scene, uintptr_t hero, float gt)
{
	float C[3], F[3];
	if (!pg_camera(C, F))
		return pg_ev(c, PG_LINE_GUN, 1, "Gun: no camera this frame; nothing grabbed.");
	PxHit hs, hd;
	float maxd = phys::kGunRange;
	if (pxs_raycast(scene, C, F, game::kNxStaticShapes, 0xFFFFFFFFu, phys::kGunRange, hs))
		maxd = phys::dist3(hs.impact, C);
	const uintptr_t sh = pxs_raycast(scene, C, F, game::kNxDynamicShapes, game::kGunGroups, maxd, hd);
	if (!sh)
		return pg_ev(c, PG_LINE_GUN, 0, "Gun: nothing under the crosshair (static hit at %.1f m).", maxd);
	const uintptr_t rb = rdp(sh + game::kNxObj_UserData);
	uintptr_t a = 0;
	if (!px_body(rb, a) || px_rd32(rb + game::kRB_MoveType) != 2 || !pxa_dynamic(a))
		return pg_ev(c, PG_LINE_GUN, 1, "Gun: the body under the crosshair failed the checks (class, movement type, actor); not grabbed.");
	// never a hero's own bodies
	PgLists &l = g_pgl;
	pg_lists(l);
	const uintptr_t pl = l.clm ? rdp(l.clm + game::kCL_PlayableList) : 0;
	for (int i = 0, n = list_count(pl); i < n && i < 4; ++i)
	{
		const uintptr_t h = list_get(pl, i);
		if (h && (pg_ab_has(pg_visual(h), rb) || pg_ab_has(pg_capnode(h), rb)))
			return pg_ev(c, PG_LINE_GUN, 1, "Gun: that is a hero's body; not grabbed.");
	}
	// the owner: a character whose visual's articulated body holds this body
	uintptr_t owner = 0;
	for (int i = 0; i < l.na + l.nl && !owner; ++i)
	{
		const uintptr_t e = i < l.na ? l.act[i] : l.lodl[i - l.na];
		if (e && derives_from(e, game::kClassCharacterRoot) && pg_ab_has(pg_visual(e), rb))
			owner = e;
	}
	c.gun_n = 0;
	float mass = 0.0f;
	if (owner)
	{
		const Hero oh = read_hero(owner);
		if (oh.health > 0.0f && !c.gun_living)
			return pg_ev(c, PG_LINE_GUN, 0, "Gun: that one is alive (tick 'Also living enemies on the floor' to allow it); not grabbed.");
		uintptr_t rbs[32], acs[32];
		int st = 0;
		const int n = pg_rag_bodies(owner, rbs, acs, 24, st);
		if (st != 0 || n <= 0)
			return pg_ev(c, PG_LINE_GUN, 1, "Gun: not every body of that character can be moved (%s); not grabbed.", st == 1 ? "no physics" : "a body failed the checks");
		for (int i = 0; i < n; ++i)
			c.gun_rb[i] = rbs[i], c.gun_actor[i] = acs[i], mass += pxa_mass(acs[i]);
		c.gun_n = n;
		pg_name(owner, c.gun_name, sizeof(c.gun_name));
	}
	else
	{
		c.gun_rb[0] = rb, c.gun_actor[0] = a, c.gun_n = 1;
		mass = pxa_mass(a);
		snprintf(c.gun_name, sizeof(c.gun_name), "a prop (body 0x%08X)", (unsigned)rb);
	}
	if (!(mass >= 0.0f) || mass > phys::kGunMaxMass)
	{
		c.gun_n = 0;
		return pg_ev(c, PG_LINE_GUN, 0, "Gun: too heavy (%.0f kg, at most 400); not grabbed.", mass);
	}
	const float d = phys::dist3(hd.impact, C);
	c.gun_held = true;
	c.gun_owner = owner;
	c.gun_hold = phys::hold_clamp(d);
	c.gun_t0 = gt;
	c.gun_far_since = -1.0f;
	c.gun_frame = 0;
	c.gun_mass = mass;
	c.gun_turn[0] = c.gun_turn[1] = c.gun_turn[2] = c.gun_turn[3] = 0.0f;
	c.gun_orient = c.gun_quat_warned = false;
	c.gun_ref = 0;
	{
		float best = -1.0f;
		for (int i = 0; i < c.gun_n; ++i)
		{
			const float mi = pxa_mass(c.gun_actor[i]);
			if (mi > best)
				best = mi, c.gun_ref = i;
		}
	}
	c.gun_group = pxsh_group(sh);
	pg_ev(c, PG_LINE_GUN, 0, "Gun: grabbed %s (%d bodies, group %d, %.0f kg) at %.1f m.", c.gun_name, c.gun_n, c.gun_group, mass, d);
	(void)hero;
}
static void pg_gun_hook(PgShared &c, uintptr_t scene, uintptr_t hero, float gt)
{
	const int req = c.gun_req;
	c.gun_req = 0;
	if (req == 3 || (!c.gun_on && c.gun_held))
		return pg_gun_drop(c, req == 3 ? "switched off" : "the gun box was unticked");
	if (!c.gun_on)
		return;
	if (!hero)
		return pg_gun_drop(c, "the hero is not found");
	if (req == 1 && !c.gun_held)
		return pg_gun_grab(c, scene, hero, gt);
	if (req == 1 && c.gun_held)
		return pg_gun_drop(c, "you let go");
	if (!c.gun_held)
		return;
	// every held body again (any failure drops everything: never write to an object that is not what it was)
	for (int i = 0; i < c.gun_n; ++i)
	{
		uintptr_t a = 0;
		if (!px_body(c.gun_rb[i], a) || a != c.gun_actor[i] || !pxa_dynamic(a))
			return pg_gun_drop(c, "a held body is gone or changed");
	}
	float C[3], F[3], Rt[3], Up[3];
	if (!pg_camera_basis(C, F, Rt, Up))
		return;
	// 0.2.0-preview22: the queued turn and distance change
	float rq[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	bool turn = false;
	{
		const float ty = c.gun_turn[0], tp = c.gun_turn[1], tr = c.gun_turn[2], td = c.gun_turn[3];
		c.gun_turn[0] = c.gun_turn[1] = c.gun_turn[2] = c.gun_turn[3] = 0.0f;
		if (td != 0.0f && isfinite(td))
			c.gun_hold = phys::hold_clamp(c.gun_hold + td);
		if ((ty != 0.0f || tp != 0.0f || tr != 0.0f) && isfinite(ty) && isfinite(tp) && isfinite(tr))
			turn = phys::gun_turn_quat(F, Rt, Up, ty, tp, tr, rq);
	}
	if (req == 2)
	{
		const float v[3] = { F[0] * c.gun_throw, F[1] * c.gun_throw, F[2] * c.gun_throw };
		for (int i = 0; i < c.gun_n; ++i)
			pxa_set_vel(c.gun_actor[i], v), pxa_wake(c.gun_actor[i], 0.4f);
		pg_ev(c, PG_LINE_GUN, 0, "Gun: thrown at %.0f m/s.", c.gun_throw);
		c.gun_held = false;
		c.gun_n = 0;
		return;
	}
	if (turn && !c.gun_orient)
	{
		float q0[4];
		if (pxa_get_quat(c.gun_actor[c.gun_ref], q0))
		{
			memcpy(c.gun_q, q0, sizeof(q0));
			c.gun_orient = true;
			pg_ev(c, PG_LINE_GUN, 0, "Gun: turning %s; it keeps the orientation you give it until you let go.", c.gun_name);
		}
		else
		{
			turn = false;
			if (!c.gun_quat_warned)
				pg_ev(c, PG_LINE_GUN, 1, "Gun: the orientation of %s cannot be read; it cannot be turned.", c.gun_name);
			c.gun_quat_warned = true;
		}
	}
	if (turn)
	{
		float nq[4];
		phys::q_mul(rq, c.gun_q, nq);
		if (phys::q_norm(nq))
			memcpy(c.gun_q, nq, sizeof(nq));
		InterlockedIncrement(&g_pg_gun_turns);
	}
	float p[24][3], cen[3];
	for (int i = 0; i < c.gun_n; ++i)
		if (!pxa_get_pos(c.gun_actor[i], p[i]))
			return pg_gun_drop(c, "a held body has no readable position");
	phys::centroid(p, c.gun_n, cen);
	float u[3];
	const float dist = phys::gun_hold_vel(C, F, c.gun_hold, cen, u);
	if (dist > phys::kGunFar)
	{
		if (c.gun_far_since < 0.0f)
			c.gun_far_since = gt;
	}
	else
		c.gun_far_since = -1.0f;
	if (const char *w = phys::gun_drop_why(c.gun_far_since >= 0.0f ? gt - c.gun_far_since : 0.0f, gt - c.gun_t0))
		return pg_gun_drop(c, w);
	static const float z[3] = { 0, 0, 0 };
	if (c.gun_frozen)
	{
		// 0.2.0-preview16: frozen (photo mode's freeze): every held body moved by the same offset to the hold point, as "Bring bodies"
		// moves them; the pose stays as it is (no simulation runs)
		const float T[3] = { C[0] + F[0] * c.gun_hold, C[1] + F[1] * c.gun_hold, C[2] + F[2] * c.gun_hold };
		const float off[3] = { T[0] - cen[0], T[1] - cen[1], T[2] - cen[2] };
		if (turn)
		{
			// 0.2.0-preview22: every body turned by rq about the centroid (position and orientation), then moved to the hold point
			for (int i = 0; i < c.gun_n; ++i)
			{
				const float d[3] = { p[i][0] - cen[0], p[i][1] - cen[1], p[i][2] - cen[2] };
				float dr[3], qi[4], qn[4];
				phys::q_rot(rq, d, dr);
				const float q[3] = { T[0] + dr[0], T[1] + dr[1], T[2] + dr[2] };
				pxa_set_pos(c.gun_actor[i], q);
				if (pxa_get_quat(c.gun_actor[i], qi))
				{
					phys::q_mul(rq, qi, qn);
					pxa_set_quat(c.gun_actor[i], qn);
				}
				pxa_set_vel(c.gun_actor[i], z);
				pxa_set_angvel(c.gun_actor[i], z);
			}
		}
		else if (off[0] * off[0] + off[1] * off[1] + off[2] * off[2] > 1e-8f)
			for (int i = 0; i < c.gun_n; ++i)
			{
				const float q[3] = { p[i][0] + off[0], p[i][1] + off[1], p[i][2] + off[2] };
				pxa_set_pos(c.gun_actor[i], q);
				pxa_set_vel(c.gun_actor[i], z);
				pxa_set_angvel(c.gun_actor[i], z);
			}
		// 0.2.0-preview19 (B18: with the freeze on the body stayed where it was on screen and jumped when photo mode ended): the game
		// draws the ragdoll's bones against its character node and copies the physics poses into them only when it steps. The node is
		// moved with the bodies, as Bring does (its place against the bodies when it went limp, if recorded), so the drawn body
		// follows while nothing steps [inferred; the bone space is not established]
		if (c.gun_owner && off[0] * off[0] + off[1] * off[1] + off[2] * off[2] > 1e-8f)
		{
			const PgCorpse *rec = nullptr;
			for (int k = 0; k < c.corpse_n && !rec; ++k)
				if (c.corpse[k].e == c.gun_owner)
					rec = &c.corpse[k];
			PgBodies scratch;
			memset(&scratch, 0, sizeof(scratch));
			pg_move_corpse_node(c.gun_owner, cen, off, scratch, rec);
			if (scratch.nodes)
				InterlockedIncrement(&g_pg_gun_node_moves);
		}
		InterlockedIncrement(&g_pg_gun_frames);
		InterlockedIncrement(&g_pg_gun_moved);
		return;
	}
	// 0.2.0-preview22: after the first turn the group also turns towards gun_q: every body gets the angular velocity w and the
	// linear velocity of a rigid turn about the centroid (u + w x r), so a ragdoll turns as one piece
	float qc[4], w[3];
	if (c.gun_orient && !pxa_get_quat(c.gun_actor[c.gun_ref], qc))
	{
		c.gun_orient = false;
		pg_ev(c, PG_LINE_GUN, 1, "Gun: the orientation of %s cannot be read any more; it is only held in place now.", c.gun_name);
	}
	if (c.gun_orient)
	{
		phys::gun_turn_rate(c.gun_q, qc, w);
		for (int i = 0; i < c.gun_n; ++i)
		{
			const float r[3] = { p[i][0] - cen[0], p[i][1] - cen[1], p[i][2] - cen[2] };
			float wr[3];
			phys::cross3(w, r, wr);
			const float v[3] = { u[0] + wr[0], u[1] + wr[1], u[2] + wr[2] };
			pxa_set_vel(c.gun_actor[i], v);
			pxa_set_angvel(c.gun_actor[i], w);
			pxa_wake(c.gun_actor[i], 0.4f);
		}
		InterlockedIncrement(&g_pg_gun_frames);
		return;
	}
	const bool spin = (c.gun_frame++ & 3) == 0;
	for (int i = 0; i < c.gun_n; ++i)
	{
		pxa_set_vel(c.gun_actor[i], u);
		pxa_wake(c.gun_actor[i], 0.4f);
		if (spin)
			pxa_set_angvel(c.gun_actor[i], z);
	}
	InterlockedIncrement(&g_pg_gun_frames);
}

// =====================================================================================================================
// noclip / fly (experimental; hook, write window)
// =====================================================================================================================
static const uint32_t kFrozenBits[6] = { 0x2, 0x4, 0x8, 0x10, 0x20, 0x40 };
static void pg_fly_restore(PgShared &c)
{
	uintptr_t a = 0;
	if (c.fly_actor && px_body(c.fly_rb, a) && a == c.fly_actor && pxa_dynamic(a))
	{
		for (uint32_t bit = 1; bit < 0x80; bit <<= 1)
			if (c.fly_raised & bit)
				pxa_flag(a, game::kNxA_ClearBodyFlag, bit);
		if (c.fly_raised_coll)
			pxa_flag(a, game::kNxA_ClearActorFlag, phys::kAF_DisableCollision);
		static const float z[3] = { 0, 0, 0 };
		pxa_set_vel(a, z);
		pxa_wake(a, 0.4f);
	}
	c.fly_on = false;
	c.fly_raised = 0;
	c.fly_raised_coll = false;
	c.fly_actor = c.fly_rb = c.fly_hero = 0;
}
static bool pg_fly_overlap(uintptr_t scene, const float p[3], int &res)
{
	const float p0[3] = { p[0], p[1] - 0.6f, p[2] }, p1[3] = { p[0], p[1] + 0.6f, p[2] };
	res = pxs_overlap_capsule(scene, p0, p1, 0.40f, game::kNxStaticShapes, game::kWorldGroups);
	return res == 1;
}
static void pg_fly_start(PgShared &c, uintptr_t scene, uintptr_t hero)
{
	char why[160];
	const Hero h = read_hero(hero);
	if (!h.found || !h.human || !(h.health > 0.0f) || h.placeholder)
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip refused: the hero is not found, not alive or a placeholder.");
	if (!tp_char_ok(h, why, sizeof(why)))
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip refused: %s.", why);
	uint32_t dcc = 0;
	if (rd(phys_members(hero) + game::kCP_DccOther, dcc) && dcc)
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip refused: the hero is in a paired move.");
	if (!c.writes)
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip refused: the PhysX build is unknown (tick the unknown-build box to allow writes).");
	uintptr_t rb, a;
	if (!pg_capsule(hero, rb, a) || px_rd32(rb + game::kRB_MoveType) != 2 || !pxa_dynamic(a))
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip refused: the hero's capsule is not a dynamic PhysX body here.");
	phys::FlySave s = {};
	const int g = pxa_read_body_flag(a, phys::kBF_DisableGravity), col = pxa_read_actor_flag(a, phys::kAF_DisableCollision);
	bool ok = g >= 0 && col >= 0;
	for (int i = 0; i < 6 && ok; ++i)
	{
		const int f = pxa_read_body_flag(a, kFrozenBits[i]);
		ok = f >= 0;
		if (f == 1)
			s.frozen |= kFrozenBits[i];
	}
	if (!ok || !pxa_get_pos(a, c.fly_p))
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip refused: the capsule's flags could not be read.");
	s.grav = g == 1, s.coll = col == 1;
	c.fly_save = s;
	c.fly_cur = c.fly_mode;
	c.fly_raised = phys::fly_body_raise(c.fly_cur, s);
	c.fly_raised_coll = phys::fly_actor_raise(c.fly_cur, s);
	for (uint32_t bit = 1; bit < 0x80; bit <<= 1)
		if (c.fly_raised & bit)
			pxa_flag(a, game::kNxA_RaiseBodyFlag, bit);
	if (c.fly_raised_coll)
		pxa_flag(a, game::kNxA_RaiseActorFlag, phys::kAF_DisableCollision);
	c.fly_on = true;
	c.fly_hero = hero, c.fly_rb = rb, c.fly_actor = a;
	c.fly_free_n = c.fly_free_i = 0;
	c.fly_free_gt = -1000.0f;
	c.fly_wall_warned = false;
	pg_ev(c, PG_LINE_FLY, 0, "%s on (flags raised: gravity %d, frozen 0x%02X, collision %d; at %.2f, %.2f, %.2f).", c.fly_cur == 0 ? "Noclip" : "Fly",
		(int)!s.grav, (unsigned)(c.fly_raised & phys::kBF_Frozen), (int)c.fly_raised_coll, c.fly_p[0], c.fly_p[1], c.fly_p[2]);
}
static void pg_fly_hook(PgShared &c, uintptr_t scene, uintptr_t hero, float gt)
{
	const int req = c.fly_req;
	c.fly_req = 0;
	if (!c.fly_on)
	{
		if (req == 1)
			pg_fly_start(c, scene, hero);
		return;
	}
	uintptr_t a = 0;
	if (!px_body(c.fly_rb, a) || a != c.fly_actor || !pxa_dynamic(a))
	{
		c.fly_actor = 0; // never touched again
		pg_fly_restore(c);
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip stopped: the hero's capsule is gone (a new level?); nothing restored.");
	}
	// req 3 (Switch everything off, 'Allow noclip' unticked, the level not usable): 0.2.0-preview6 review fix: the same wall check
	// as the normal off below (present asks again every frame while the box is off, so it ends as soon as the hero is free)
	const Hero h = read_hero(c.fly_hero);
	uint32_t dcc = 0;
	rd(phys_members(c.fly_hero) + game::kCP_DccOther, dcc);
	if (hero != c.fly_hero || !h.found || !(h.health > 0.0f) || h.placeholder || (h.phys_state != 0 && h.phys_state != 1) || dcc)
	{
		pg_fly_restore(c);
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip stopped: the hero is no longer free to move (state %d%s); flags restored.", (int)h.phys_state, dcc ? ", paired move" : "");
	}
	float now[3];
	if (!pxa_get_pos(a, now))
	{
		pg_fly_restore(c);
		return pg_ev(c, PG_LINE_FLY, 1, "Noclip stopped: the capsule position could not be read; flags restored.");
	}
	bool stay_in_wall = false;
	if (req == 2 || req == 3)
	{
		int res = -1;
		bool moved = false;
		if (c.fly_cur == 0 && pg_fly_overlap(scene, now, res))
		{
			for (int k = 0; k < c.fly_free_n && !moved; ++k)
			{
				const int j = (c.fly_free_i - 1 - k + 32) % 16;
				int r2 = -1;
				if (!pg_fly_overlap(scene, c.fly_free[j], r2) && r2 == 0)
				{
					pxa_set_pos(a, c.fly_free[j]);
					memcpy(now, c.fly_free[j], 12);
					moved = true;
				}
			}
			if (!moved && req == 2)
				return pg_ev(c, PG_LINE_FLY, 1, "You are inside a wall: fly to open space, then turn noclip off.");
			if (!moved)
			{
				// forced off with nowhere free to go: noclip stays on (flying works) and ends by itself once the hero is out
				if (!c.fly_wall_warned)
				{
					c.fly_wall_warned = true;
					pg_ev(c, PG_LINE_FLY, 1, "Noclip stays on: it was switched off while you are inside a wall and no free spot is known. Fly to open space; it then turns "
						"off by itself.");
				}
				stay_in_wall = true;
			}
		}
		if (!stay_in_wall)
		{
			pg_fly_restore(c);
			const bool nocheck = res == -1 && c.fly_cur == 0;
			if (req == 3)
				return pg_ev(c, PG_LINE_FLY, nocheck ? 1 : 0, "%s off (switched off) at (%.2f, %.2f, %.2f)%s; flags restored%s.", c.fly_cur == 0 ? "Noclip" : "Fly", now[0], now[1],
					now[2], moved ? ", moved out of a wall to the last free spot first" : "",
					nocheck ? " (the wall check could not be asked: checkOverlapCapsule unavailable)" : "");
			return pg_ev(c, PG_LINE_FLY, nocheck ? 1 : 0, "%s off at (%.2f, %.2f, %.2f); flags restored%s.", c.fly_cur == 0 ? "Noclip" : "Fly", now[0], now[1], now[2],
				nocheck ? " (the wall check could not be asked: checkOverlapCapsule unavailable)" : "");
		}
	}
	const float dt = rdf(game::kGameDt, 0.0f);
	if (c.fly_cur == 0)
	{
		const float drift = phys::dist3(now, c.fly_p);
		if (drift > 0.5f)
		{
			pg_fly_restore(c);
			return pg_ev(c, PG_LINE_FLY, 1, "Noclip stopped: the game moved the hero (%.2f m); flags restored.", drift);
		}
		phys::fly_step(c.fly_p, c.fly_vel, dt, g_kill_ok, g_kill_y);
		static const float z[3] = { 0, 0, 0 };
		pxa_set_pos(a, c.fly_p);
		pxa_set_vel(a, z);
		// free positions for the way back out of a wall: 4 per second
		if (gt - c.fly_free_gt >= 0.25f || gt < c.fly_free_gt)
		{
			c.fly_free_gt = gt;
			int r = -1;
			if (!pg_fly_overlap(scene, c.fly_p, r) && r == 0)
			{
				memcpy(c.fly_free[c.fly_free_i], c.fly_p, 12);
				c.fly_free_i = (c.fly_free_i + 1) % 16;
				if (c.fly_free_n < 16)
					++c.fly_free_n;
			}
		}
	}
	else
	{
		pxa_set_vel(a, c.fly_vel);
		memcpy(c.fly_p, now, 12);
	}
	InterlockedIncrement(&g_pg_fly_frames);
}

// =====================================================================================================================
// probes, hook side
// =====================================================================================================================
static void pg_cls(uintptr_t rb, char *out, size_t n)
{
	snprintf(out, n, "%s", !rb ? "-" : native_is(rb, game::kTypeRigidBody) ? "RigidBody" : native_is(rb, game::kTypeCharController) ? "CharController" : "other");
}
static void pg_p1_capture(PgShared &c, uintptr_t hero, bool matrix, bool win)
{
	PgP1 s;
	memset(&s, 0, sizeof(s));
	s.frame = rd32(game::kFrameCounter, -1);
	read_game_time(s.gt);
	const uintptr_t ps = rdp(game::kPhysicsSystem), sc = px_scene0();
	rd(ps + game::kPS_SimPending0, s.pend0);
	rd(ps + game::kPS_SimPending0 + 1, s.pend1);
	s.writable = pxs_writable(sc);
	s.nb_actors = pxs_nb_actors(sc);
	s.step = rdf(game::kPxStepTimeScene0);
	s.hero = (uint32_t)hero;
	const uintptr_t node = pg_capnode(hero), ab = px_ab_of(node);
	uintptr_t b[8];
	s.node = (uint32_t)node, s.ab = (uint32_t)ab;
	s.nbodies = px_ab_list(ab, b, 8);
	s.rb = s.nbodies > 0 ? (uint32_t)b[0] : 0;
	pg_cls(s.rb, s.cls, sizeof(s.cls));
	if (s.rb)
	{
		s.ptype = px_rd32(s.rb + game::kRB_PhysType), s.mtype = px_rd32(s.rb + game::kRB_MoveType);
		uint16_t g = 0;
		rd(s.rb + game::kRB_Group, g);
		s.group = g;
		s.rbmass = rdf(s.rb + game::kRB_Mass);
		s.sheet = (uint32_t)px_rd32(s.rb + game::kRB_SheetMask);
		s.actor = (uint32_t)rdp(s.rb + game::kRB_NxActor);
		s.ud_ok = s.actor && rdp(s.actor + 4) == s.rb;
		s.vt_ok = s.actor && px_actor_vt_ok(s.actor);
	}
	for (int k = 0; k < 12; ++k)
		s.bflags[k] = -2;
	for (int k = 0; k < 7; ++k)
		s.aflags[k] = -2;
	s.mass = NAN;
	for (int k = 0; k < 3; ++k)
		s.apos[k] = s.vel[k] = NAN;
	rd(hero + game::kNode_WorldPos, s.rootpos);
	rd(node + game::kNode_WorldPos, s.nodepos);
	if (s.actor && s.ud_ok && s.vt_ok && win)
	{
		pxa_get_pos(s.actor, s.apos);
		s.dyn = pxa_dynamic(s.actor) ? 1 : 0;
		for (int k = 0; k < 7; ++k)
			s.aflags[k] = pxa_read_actor_flag(s.actor, 1u << k);
		if (s.dyn)
		{
			s.mass = pxa_mass(s.actor);
			pxa_get_vel(s.actor, s.vel);
			for (int k = 0; k < 12; ++k)
				s.bflags[k] = pxa_read_body_flag(s.actor, 1u << k);
		}
		uintptr_t sh[4];
		s.nshapes = pxa_shapes(s.actor, sh, 4);
		if (s.nshapes > 0)
		{
			s.sh0 = (uint32_t)sh[0];
			const uintptr_t vt = rdp(sh[0]);
			s.sh0_vt = px_in_image(vt) ? (uint32_t)(vt - g_px.base) : (uint32_t)vt;
			s.sh0_ud = (uint32_t)rdp(sh[0] + 4);
			s.sh0_actor_ok = pxsh_actor(sh[0]) == s.actor;
			s.sh0_group = pxsh_group(sh[0]);
			pxsh_mask(sh[0], s.sh0_mask);
		}
	}
	uintptr_t M = 0;
	s.f_ok = pg_camera(s.C, s.F, &M);
	s.M = (uint32_t)M;
	if (M)
	{
		rd(M + 0x70, s.m70);
		const float l = sqrtf(s.m70[0] * s.m70[0] + s.m70[1] * s.m70[1] + s.m70[2] * s.m70[2]);
		s.dot = l > 1e-4f && s.f_ok ? (s.F[0] * s.m70[0] + s.F[1] * s.m70[1] + s.F[2] * s.m70[2]) / l : NAN;
	}
	s.sdist = s.ddist = s.dmass = NAN;
	s.sgroup = s.dgroup = -1;
	snprintf(s.scls, sizeof(s.scls), "-");
	snprintf(s.dcls, sizeof(s.dcls), "-");
	if (s.f_ok && sc && px_scene_vt_ok(sc) && win)
	{
		s.ray_done = 1;
		PxHit h;
		const uintptr_t ss = pxs_raycast(sc, s.C, s.F, game::kNxStaticShapes, 0xFFFFFFFFu, 100.0f, h);
		if (ss)
		{
			s.sdist = phys::dist3(h.impact, s.C);
			s.sgroup = pxsh_group(ss);
			const uintptr_t srb = rdp(ss + 4);
			pg_cls(srb, s.scls, sizeof(s.scls));
			if (native_is(srb, game::kTypeRigidBody))
				s.ssheet = (uint32_t)px_rd32(srb + game::kRB_SheetMask);
		}
		const uintptr_t ds = pxs_raycast(sc, s.C, s.F, game::kNxDynamicShapes, 0xFFFFFFFFu, 100.0f, h);
		if (ds)
		{
			s.ddist = phys::dist3(h.impact, s.C);
			s.dgroup = pxsh_group(ds);
			pxsh_mask(ds, s.dmask);
			const uintptr_t drb = rdp(ds + 4);
			pg_cls(drb, s.dcls, sizeof(s.dcls));
			uintptr_t da = 0;
			if (px_body(drb, da))
			{
				s.dmove = px_rd32(drb + game::kRB_MoveType);
				if (pxa_dynamic(da))
					s.dmass = pxa_mass(da);
				PgLists &l = g_pgl;
				pg_lists(l);
				for (int i = 0; i < l.na && !s.downer[0]; ++i)
					if (pg_ab_has(pg_visual(l.act[i]), drb) || pg_ab_has(pg_capnode(l.act[i]), drb))
						pg_name(l.act[i], s.downer, sizeof(s.downer));
			}
		}
	}
	if (matrix && sc && px_scene_vt_ok(sc) && win)
	{
		s.has_matrix = true;
		c.p1_matrix_done = true;
		for (uint32_t a = 0; a < 32; ++a)
			for (uint32_t b2 = 0; b2 < 32; ++b2)
				if (pxs_pair(sc, a, b2) == 1)
					s.matrix[a] |= 1u << b2;
	}
	const LONG w = g_pgp1_w;
	if (w - g_pgp1_r >= 12)
		return;
	g_pgp1_ring[w % 12] = s;
	InterlockedIncrement(&g_pgp1_w);
}
static void pg_p3_capture(uintptr_t hero, bool win)
{
	PgP3 s;
	memset(&s, 0, sizeof(s));
	s.frame = rd32(game::kFrameCounter, -1);
	read_game_time(s.gt);
	const uintptr_t pm = phys_members(hero);
	s.pstate = rd32(pm + game::kCP_State, -1);
	s.dcc = rd32(pm + game::kCP_DccOther, -1);
	for (int k = 0; k < 3; ++k)
		s.apos[k] = s.vel[k] = s.node[k] = s.root[k] = s.gn[k] = NAN;
	rd(pg_capnode(hero) + game::kNode_WorldPos, s.node);
	rd(hero + game::kNode_WorldPos, s.root);
	rd(pm + game::kCP_GroundNormal, s.gn);
	rd(rdp(game::kPhysicsSystem) + game::kPS_SimPending0, s.pend0);
	uintptr_t rb, a;
	if (!win)
		s.ok = -1; // scene 0 not idle: no PhysX call this frame
	else if (pg_capsule(hero, rb, a))
	{
		s.ok = 1;
		pxa_get_pos(a, s.apos);
		if (pxa_dynamic(a))
		{
			s.ok = 2;
			pxa_get_vel(a, s.vel);
			for (int k = 0; k < 12; ++k)
				if (pxa_read_body_flag(a, 1u << k) == 1)
					s.bflags |= 1u << k;
		}
	}
	const LONG w = g_pgp3_w;
	if (w - g_pgp3_r >= 64)
		return;
	g_pgp3_ring[w % 64] = s;
	InterlockedIncrement(&g_pgp3_w);
}
struct PgSeen { uintptr_t e; float gt; };
static PgSeen g_pgp2_seen[128];
static int g_pgp2_seen_n = 0;
static void pg_p2_capture()
{
	PgP2 s;
	memset(&s, 0, sizeof(s));
	read_game_time(s.gt);
	PgLists &l = g_pgl;
	pg_lists(l);
	s.nact = l.na, s.nlod = l.nl;
	s.nb_actors = pxs_nb_actors(px_scene0());
	s.step = rdf(game::kPxStepTimeScene0);
	static uintptr_t seen[160];
	int ns = 0;
	for (int i = 0; i < l.na + l.nl && ns < 160; ++i)
	{
		const uintptr_t e = i < l.na ? l.act[i] : l.lodl[i - l.na];
		if (!e || in_array(seen, ns, e) || !derives_from(e, game::kClassCharacterRoot))
			continue;
		const uintptr_t m = members_of(e);
		float hp = 1.0f;
		if (!m || pg_playable_def(m) || !rd(m + game::kCR_Health, hp) || hp > 0.0f)
			continue;
		seen[ns++] = e;
		float gt0 = s.gt;
		bool known = false;
		for (int k = 0; k < g_pgp2_seen_n; ++k)
			if (g_pgp2_seen[k].e == e)
				gt0 = g_pgp2_seen[k].gt, known = true;
		if (!known && g_pgp2_seen_n < 128)
			g_pgp2_seen[g_pgp2_seen_n++] = { e, s.gt };
		if (s.ncorpses >= 32)
		{
			++s.ncorpses;
			continue;
		}
		PgP2Corpse &c = s.c[s.ncorpses++];
		c.e = (uint32_t)e;
		pg_name(e, c.name, sizeof(c.name));
		c.since = s.gt - gt0;
		c.placeholder = px_rd32(m + game::kCR_IsPlaceholder);
		c.pstate = rd32(phys_members(e) + game::kCP_State, -1);
		c.in_act = in_array(l.act, l.na, e), c.in_lod = in_array(l.lodl, l.nl, e);
		c.cap_y = c.cap_vy = NAN;
		uintptr_t crb, ca;
		if (pg_capsule(e, crb, ca))
		{
			c.cap = 1;
			float p[3], v[3];
			if (pxa_get_pos(ca, p))
				c.cap_y = p[1];
			if (pxa_dynamic(ca) && pxa_get_vel(ca, v))
				c.cap_vy = v[1];
		}
		uintptr_t b[32];
		const int n = px_ab_list(px_ab_of(pg_visual(e)), b, 32);
		c.nbodies = n;
		float sum[3] = { 0, 0, 0 };
		int np = 0;
		for (int i2 = 0; i2 < n; ++i2)
		{
			uintptr_t a = 0;
			float p[3];
			if (!px_body(b[i2], a) || !pxa_dynamic(a))
				continue;
			if (pxa_sleeping(a) == 0)
				++c.awake;
			if (pxa_get_pos(a, p))
				sum[0] += p[0], sum[1] += p[1], sum[2] += p[2], ++np;
		}
		for (int k = 0; k < 3; ++k)
			c.c[k] = np ? sum[k] / (float)np : NAN;
	}
	// forget corpses that are gone
	for (int k = 0; k < g_pgp2_seen_n;)
		if (!in_array(seen, ns, g_pgp2_seen[k].e))
			g_pgp2_seen[k] = g_pgp2_seen[--g_pgp2_seen_n];
		else
			++k;
	const LONG w = g_pgp2_w;
	if (w - g_pgp2_r >= 4)
		return;
	g_pgp2_ring[w % 4] = s;
	InterlockedIncrement(&g_pgp2_w);
}
static const uint32_t kP4Pairs[8][2] = { { 1, 10 }, { 1, 3 }, { 1, 5 }, { 10, 0 }, { 10, 5 }, { 10, 10 }, { 1, 2 }, { 2, 10 } };
static void pg_p4_capture(PgShared &c, uintptr_t hero)
{
	PgP4 &r = c.p4;
	memset(&r, 0, sizeof(r));
	r.done = 1;
	r.cap_group = -1;
	const uintptr_t sc = px_scene0();
	uintptr_t rb, a;
	if (!pg_capsule(hero, rb, a))
		snprintf(r.why, sizeof(r.why), "%s", "the hero's capsule body was not found");
	else
	{
		uintptr_t sh[2];
		if (pxa_shapes(a, sh, 2) > 0)
		{
			r.cap_group = pxsh_group(sh[0]);
			pxsh_mask(sh[0], r.cap_mask);
		}
	}
	for (int k = 0; k < 8; ++k)
		r.pair[k] = sc && px_scene_vt_ok(sc) ? pxs_pair(sc, kP4Pairs[k][0], kP4Pairs[k][1]) : -1;
	PgLists &l = g_pgl;
	pg_lists(l);
	for (int i = 0; i < l.na + l.nl && r.ncorpses < 8; ++i)
	{
		const uintptr_t e = i < l.na ? l.act[i] : l.lodl[i - l.na];
		if (!pg_dead_enemy(e) || in_array(reinterpret_cast<uintptr_t *>(r.corpse), r.ncorpses, e))
			continue;
		uintptr_t b[32];
		const int n = px_ab_list(px_ab_of(pg_visual(e)), b, 32);
		if (n <= 0)
			continue;
		const int ci = r.ncorpses++;
		r.corpse[ci] = (uint32_t)e;
		for (int j = 0; j < 3 && j < n; ++j)
		{
			PgP4Body &pb = r.body[ci][j];
			pb.rb = (uint32_t)b[j];
			pb.group = -1;
			uintptr_t ba = 0, sh[2];
			if (px_body(b[j], ba) && pxa_shapes(ba, sh, 2) > 0)
			{
				pb.group = pxsh_group(sh[0]);
				pxsh_mask(sh[0], pb.mask);
			}
		}
	}
}

// =====================================================================================================================
// the hook phase (after the engine queue and the knockback drain, before the camera group's last write)
// =====================================================================================================================
void pg_hook_post()
{
	if (!g_pg_lock_ready)
		return;
	EnterCriticalSection(&g_pg_lock);
	pg_rc_begin();
	InterlockedIncrement(&g_pg_calls);
	PgShared &c = g_ps;
	// px_check() logs, so it runs in 'present' only (pg_present, pgp_start, the requests); an unchecked module counts as absent here
	// build 8 (review B9): a frame whose game time cannot be read keeps the last good one (the gun's 30 s rule, the far timer and
	// the kick stamps compare against it; a jump to the tick-count base dropped held objects and skewed the stamps)
	static float last_gt = 0.0f;
	float gt = last_gt;
	if (read_game_time(gt))
		last_gt = gt;
	const uintptr_t hero = pg_hook_hero();
	uintptr_t scene = 0;
	const bool px_ok = g_px.checked && g_px.ok;
	const bool win = px_ok && px_window(scene);
	// the probes read PhysX only inside the window too (consistent data; P1 still records the window state when it is closed)
	if (c.p3_left > 0)
	{
		if (hero && px_ok)
			pg_p3_capture(hero, win);
		--c.p3_left;
	}
	if (c.p1_left > 0 && ++c.p1_tick >= 6) // P1: one sample every 6 calls
	{
		c.p1_tick = 0;
		if (hero && px_ok)
			pg_p1_capture(c, hero, !c.p1_matrix_done, win); // the group matrix once, from the first sample in the window
		--c.p1_left;
	}
	if (c.p2_req)
	{
		c.p2_req = false;
		if (px_ok && win)
			pg_p2_capture();
	}
	if (c.p4_req)
	{
		c.p4_req = false;
		if (px_ok && win && hero)
			pg_p4_capture(c, hero);
		else
		{
			memset(&c.p4, 0, sizeof(c.p4));
			c.p4.done = 1;
			snprintf(c.p4.why, sizeof(c.p4.why), "%s", !px_ok ? g_px.why : !hero ? "no hero" : "the physics scene was not idle (try again)");
		}
		c.p4_done = true;
	}
	// corpse manager (engine commands, no PhysX write)
	if (c.persist && ++c.scan_tick % 6 == 0)
		pg_corpse_step(c, gt, px_ok && win);
	if (!c.persist)
		c.corpse_n = 0;
	// bring enemies (engine commands only)
	if (c.bring_req)
	{
		c.bring_req = 0;
		pg_bring_hook(c);
		c.bring_done = true;
	}
	// PhysX writes: only in the window
	if (c.bodies_req)
	{
		pg_bodies_hook(c, win ? scene : 0);
		c.bodies_req = 0;
		c.bodies_done = true;
	}
	if (win)
	{
		if (c.fly_on || c.fly_req)
			pg_fly_hook(c, scene, hero, gt);
		if (c.gun_on || c.gun_held || c.gun_req)
			pg_gun_hook(c, scene, hero, gt);
		if (c.kick && hero && c.writes)
		{
			if (c.kick_tick++ % 15 == 0)
				pg_kick_scan(c, hero);
			pg_kick_hook(c, hero, gt);
		}
	}
	pg_rc_end();
	LeaveCriticalSection(&g_pg_lock);
}

// =====================================================================================================================
// 'present' side
// =====================================================================================================================
static phys::Hist g_pg_hist;
phys::Trail g_pg_trail;
static uintptr_t g_pg_lsc = 0, g_pg_clm = 0;
static int32_t g_pg_scene = -1;
static float g_pg_gt_last = 0.0f;
static LONG g_pg_tp_seen = 0;
char g_pg_bring_msg[320] = "", g_pg_bodies_msg[640] = "", g_pg_gun_msg[240] = "", g_pg_fly_msg[240] = "";
static char g_pg_patch_msg[240] = "";
int g_pg_bring_level = 0, g_pg_bodies_level = 0, g_pg_fly_level = 0, g_pg_gun_level = 0;
volatile LONG g_pg_btn_bring = 0, g_pg_btn_bring_bodies = 0, g_pg_btn_stack = 0, g_pg_btn_grab = 0, g_pg_btn_throw = 0, g_pg_btn_fly = 0;
static bool g_pg_hook_warned = false;
static ULONGLONG g_pg_sum_tick = 0, g_pg_fly_quiet = 0;
static bool g_pg_pr_suspended = false; // 0.2.0-preview20: PH-3 taken off by the AI-slot fallback
static ULONGLONG g_pg_pr_susp_at = 0;
bool g_pg_fly_on_view = false, g_pg_gun_held_view = false;
int g_pg_kick_movable = 0, g_pg_kick_frozen = 0, g_pg_corpses_view = 0;
float g_pg_gun_view_hold = 0.0f;
char g_pg_gun_view[160] = "";
float g_pg_fly_view[3] = { 0, 0, 0 };

static bool pg_hook_ready(char *why, size_t n)
{
	if (g_eng_hook)
		return true;
	if (!eng_hook_install())
	{
		snprintf(why, n, "the post-update hook is unavailable (%s)", g_tp_feat_msg);
		return false;
	}
	return true;
}
static bool pg_writes_allowed() { return g_px.ok && (g_px.known || g_have.pg_px_unknown); }

// stand trail (research 4.2), every frame
static void pg_trail_step(const Status &s)
{
	const ULONGLONG now = GetTickCount64();
	const float gt = g_gt_now;
	bool clear = false;
	if ((g_pg_lsc && s.lsc != g_pg_lsc) || (g_pg_clm && s.clm != g_pg_clm) || s.scene_id != g_pg_scene || gt < g_pg_gt_last - 0.5f)
		clear = true;
	const LONG tp = InterlockedCompareExchange(&g_hk_tp_ok, 0, 0);
	if (tp != g_pg_tp_seen)
		clear = true, g_pg_tp_seen = tp;
	if (clear)
	{
		phys::trail_clear(g_pg_trail);
		phys::hist_clear(g_pg_hist);
	}
	g_pg_lsc = s.lsc, g_pg_clm = s.clm, g_pg_scene = s.scene_id, g_pg_gt_last = gt;
	phys::trail_age(g_pg_trail, gt);
	const int hi = active_hero_index(s);
	if (hi < 0 || s.loading || !s.level_loaded || s.game_mode < 1 || s.game_mode > 3)
	{
		phys::hist_clear(g_pg_hist);
		return;
	}
	const Hero &h = s.hero[hi];
	if (!h.found || !h.pos_ok || h.placeholder || !(h.health > 0.0f))
	{
		phys::hist_clear(g_pg_hist);
		return;
	}
	phys::hist_push(g_pg_hist, gt, h.pos);
	const bool fly = g_pg_fly_on_view || now < g_pg_fly_quiet;
	if (h.phys_state == 0 && !fly && now >= g_rec_quiet_until && (!g_kill_ok || h.pos[1] > g_kill_y + 2.0f) && phys::hist_steady(g_pg_hist))
		phys::trail_push(g_pg_trail, h.pos, gt, s.scene_id);
}

// settings that change code: the two patches
static void pg_patches_present()
{
	Settings &w = g_want, &h = g_have;
	char why[200];
	if (w.pg_persist != h.pg_persist)
	{
		h.pg_persist = w.pg_persist;
		if (h.pg_persist && !g_pr_on)
		{
			if (!g_pg_feat_pr)
			{
				wlog(lvl::warn, "Ragdolls: NOT patched: %s.", g_pg_pr_msg);
				w.pg_persist = h.pg_persist = false;
			}
			else if (!pg_pr_install(why, sizeof(why)))
			{
				wlog(lvl::error, "Ragdolls: NOT patched: %s.", why);
				// 0.2.0-preview7 (MIN-11): only code that is no longer as expected switches the feature off for the session; a write
				// that failed and was put back (all three sites original again) is tried again at the next tick
				if (pg_pr_state() != 0)
				{
					g_pg_feat_pr = false;
					snprintf(g_pg_pr_msg, sizeof(g_pg_pr_msg), "off (%s)", why);
				}
				w.pg_persist = h.pg_persist = false;
			}
			else
			{
				g_pr_on = true;
				wlog(lvl::info, "Ragdolls: kept as physics (StateDead patched at 0x6BB814, 0x6BB81B, 0x6BB843).");
				if (g_feat_sweep && !g_sweep_hook)
					sweep_guard_install(); // 0.2.0-preview17 (TODO 1j): stays until unload
				char hw[300];
				if (!pg_hook_ready(hw, sizeof(hw)))
					wlog(lvl::warn, "Ragdolls: %s: corpses keep their LOD slots and trigger volumes do not hear them leave.", hw);
			}
		}
		else if (!h.pg_persist && g_pr_on)
		{
			const int n = pg_pr_uninstall();
			g_pr_on = false;
			wlog(lvl::info, "Ragdolls: StateDead restored (%d of 3 sites); bodies freeze again by the game's own rules (within 3 s).", n);
		}
	}
	// 0.2.0-preview20 (TODO 1m): fallback when kept bodies still hold AI slots (the deactivate did not take): StateDead back to the
	// game's rules for 35 s (its 30 s cap + 5), so the bodies shut down and free their slots, then kept again
	if (h.pg_persist && g_pr_on && InterlockedCompareExchange(&g_pg_pr_suspend, 0, 0))
	{
		const int n = pg_pr_uninstall();
		g_pr_on = false;
		g_pg_pr_suspended = true;
		g_pg_pr_susp_at = GetTickCount64();
		wlog(lvl::warn, "Ragdolls: %d or more kept bodies still hold an AI slot after the add-on switched their brains off (the level has %d; "
			"enemies past that never wake up); StateDead restored (%d of 3 sites) for 35 s so the bodies shut down by the game's rules.",
			game::kKeptBrainCap, game::kAiCharacterPool, n);
	}
	else if (g_pg_pr_suspended && (!h.pg_persist || GetTickCount64() - g_pg_pr_susp_at >= 35000))
	{
		g_pg_pr_suspended = false;
		InterlockedExchange(&g_pg_pr_suspend, 0);
		if (h.pg_persist && !g_pr_on)
		{
			if (pg_pr_install(why, sizeof(why)))
			{
				g_pr_on = true;
				wlog(lvl::info, "Ragdolls: kept as physics again (StateDead patched).");
			}
			else
			{
				wlog(lvl::error, "Ragdolls: NOT patched again: %s.", why);
				w.pg_persist = h.pg_persist = false;
			}
		}
	}
	if (w.pg_keep != h.pg_keep)
	{
		h.pg_keep = w.pg_keep;
		if (h.pg_keep && !g_da_on)
		{
			if (!g_pg_feat_da)
			{
				wlog(lvl::warn, "Bodies: NOT patched (areas): %s.", g_pg_da_msg);
				w.pg_keep = h.pg_keep = false;
			}
			else if (!pg_da_install())
			{
				wlog(lvl::error, "Bodies: NOT patched (areas): the write at 0x68F295 failed or the bytes changed.");
				g_pg_feat_da = false;
				snprintf(g_pg_da_msg, sizeof(g_pg_da_msg), "%s", "off (the write at 0x68F295 failed)");
				w.pg_keep = h.pg_keep = false;
			}
			else
			{
				g_da_on = true;
				wlog(lvl::info, "Bodies: kept when areas are switched off (0x68F295 patched).");
			}
		}
		else if (!h.pg_keep && g_da_on)
		{
			const bool ok = pg_da_uninstall();
			g_da_on = false;
			wlog(lvl::info, "Bodies: %s (0x68F295).", ok ? "the game tidies up areas again" : "restore found other bytes; left alone");
		}
	}
}

bool pg_fly_active() { return g_pg_fly_on_view; }
// fly input from the keyboard (game window in front, menu closed; never while photo mode is on: it reads the same keys and its
// camera would steer the flight, 0.2.0-preview6 review fix)
static unsigned pg_fly_keys()
{
	if (g_overlay_open || !game_is_foreground() || cam_photo_active())
		return 0;
	unsigned k = 0;
	if (key_down('W')) k |= phys::FK_W;
	if (key_down('S')) k |= phys::FK_S;
	if (key_down('A')) k |= phys::FK_A;
	if (key_down('D')) k |= phys::FK_D;
	if (g_have.pg_fly_up > 0 && key_down(g_have.pg_fly_up)) k |= phys::FK_UP;
	if (g_have.pg_fly_down > 0 && key_down(g_have.pg_fly_down)) k |= phys::FK_DOWN;
	if (key_down(VK_SHIFT)) k |= phys::FK_FAST;
	return k;
}

// ---------------------------------------------------------------- probes ('present' side)
static const char *const kPgpName[PGP_COUNT] = { "phys_layer", "phys_corpses", "phys_capsule", "phys_collision" };
const char *const kPgpLabel[PGP_COUNT] = {
	"phys_layer: PhysX build, write window, hero capsule, group matrix, crosshair rays (10 samples; aim at a prop or a body)",
	"phys_corpses: every dead body once a second (10 min at most; play a big fight)",
	"phys_capsule: the hero's capsule body for 120 frames (walk and fall)",
	"phys_collision: collision masks of the hero's capsule and of dead bodies (one snapshot, next to a body)" };
bool g_pgp_want[PGP_COUNT], g_pgp_run[PGP_COUNT];
probe::File g_pgp_file[PGP_COUNT];
static ULONGLONG g_pgp2_next = 0, g_pgp2_end = 0;
static double g_pgp2_dt_sum = 0.0;
static int g_pgp2_dt_n = 0;

static void pgp_finish(int i, const char *why)
{
	if (!g_pgp_run[i])
		return;
	g_pgp_run[i] = false;
	g_pgp_want[i] = false;
	EnterCriticalSection(&g_pg_lock);
	if (i == PGP_LAYER)
		g_ps.p1_left = 0;
	if (i == PGP_CAPSULE)
		g_ps.p3_left = 0;
	LeaveCriticalSection(&g_pg_lock);
	const int n = g_pgp_file[i].lines;
	probe::close(g_pgp_file[i]);
	wlog(lvl::info, "Probe %s: finished, %d lines, file %s%s%s%s.", kPgpName[i], n, g_pgp_file[i].last8, why ? " (" : "", why ? why : "", why ? ")" : "");
}

static void pgp_header_layer(probe::File &f)
{
	probe::line(f, "PhysXCore: %s | base 0x%08X size 0x%X code 0x%08X-0x%08X version %s | %s", g_px.path, (unsigned)g_px.base, (unsigned)g_px.size,
		(unsigned)g_px.text_lo, (unsigned)g_px.text_hi, g_px.ver, g_px.why);
	probe::line(f, "PhysXLoader: %s | base 0x%08X version %s", g_px.loader_path[0] ? g_px.loader_path : "(not loaded)", (unsigned)g_px.loader, g_px.loader_ver);
	// SHA-256 of the PhysXCore file (shared read)
	{
		wchar_t w[MAX_PATH] = L"";
		MultiByteToWideChar(CP_UTF8, 0, g_px.path, -1, w, MAX_PATH);
		HANDLE fh = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (fh == INVALID_HANDLE_VALUE)
			probe::line(f, "PhysXCore SHA-256: file not readable (error %lu)", GetLastError());
		else
		{
			sha256::Ctx cx;
			sha256::init(cx);
			static uint8_t buf[65536];
			DWORD got = 0;
			uint64_t total = 0;
			while (ReadFile(fh, buf, sizeof(buf), &got, nullptr) && got)
				sha256::update(cx, buf, got), total += got;
			CloseHandle(fh);
			char hx[65];
			sha256::final_hex(cx, hx);
			probe::line(f, "PhysXCore SHA-256: %s (%llu bytes)", hx, (unsigned long long)total);
		}
	}
	probe::line(f, "known 2.8.1.6 layout: %s (%d of %d slots differ)", g_px.known ? "yes" : "NO", g_px.diff, game::kPxActorRvaN + 6);
	for (const game::PxRva &r : game::kPxActorRva)
	{
		const uintptr_t v = g_px.ok ? rdp(g_px.base + game::kPx2816_NpActorVt + r.off) : 0;
		probe::line(f, "  NpActor +0x%03X %-20s RVA 0x%06X: %s (0x%08X)", r.off, r.name, r.rva, v == g_px.base + r.rva ? "ok" : "DIFF", (unsigned)(v - g_px.base));
	}
	for (const game::PxRva &r : game::kPxSceneRva)
	{
		const uintptr_t v = g_px.ok ? rdp(g_px.base + game::kPx2816_NpSceneVt + r.off) : 0;
		probe::line(f, "  NpScene +0x%03X %-22s RVA 0x%06X: %s (0x%08X)", r.off, r.name, r.rva, v == g_px.base + r.rva ? "ok" : "DIFF", (unsigned)(v - g_px.base));
	}
	const uintptr_t ps = rdp(game::kPhysicsSystem);
	const uintptr_t s0 = rdp(ps + game::kPS_Scene0), s1 = rdp(ps + game::kPS_Scene0 + 4);
	probe::line(f, "PhysicsSystem 0x%08X: +0x04 %d, +0x18 rate %d Hz, +0x20 max steps %d; scene 0 0x%08X (vtable RVA 0x%08X), scene 1 0x%08X (vtable RVA 0x%08X)",
		(unsigned)ps, rd32(ps + game::kPS_Enabled, -1), rd32(ps + game::kPS_RateHz, -1), rd32(ps + game::kPS_MaxSteps, -1), (unsigned)s0,
		(unsigned)(rdp(s0) - g_px.base), (unsigned)s1, (unsigned)(rdp(s1) - g_px.base));
}

static void pgp_start(int i)
{
	char err[400] = "", hdr[700], why[300];
	if (i != PGP_CORPSES && !pg_hook_ready(why, sizeof(why)))
	{
		g_pgp_want[i] = false;
		wlog(lvl::warn, "Probe %s: not started (%s).", kPgpName[i], why);
		return;
	}
	px_check();
	snprintf(hdr, sizeof(hdr), "# Watchmen Menu " WM_VERSION " probe %s - read only (game memory and PhysX are only read; the PhysX getters run right "
		"after the game's update). %s\r\n# floats %%.4f; pointers hex; -1 / -2 / nan = not readable / not asked.", kPgpName[i], kPgpLabel[i]);
	if (!probe::open(g_pgp_file[i], g_addon_module, kPgpName[i], i == PGP_CORPSES ? 40000 : 2000, hdr, err, sizeof(err)))
	{
		g_pgp_want[i] = false;
		wlog(lvl::warn, "Probe %s: not started (%s).", kPgpName[i], err);
		return;
	}
	g_pgp_run[i] = true;
	EnterCriticalSection(&g_pg_lock);
	if (i == PGP_LAYER)
		g_ps.p1_left = 10, g_ps.p1_tick = 5, g_ps.p1_matrix_done = false, g_pgp1_r = g_pgp1_w;
	else if (i == PGP_CAPSULE)
		g_ps.p3_left = 120, g_pgp3_r = g_pgp3_w;
	else if (i == PGP_COLL)
		g_ps.p4_req = true, g_ps.p4_done = false;
	else
		g_pgp2_r = g_pgp2_w;
	LeaveCriticalSection(&g_pg_lock);
	if (i == PGP_LAYER)
		pgp_header_layer(g_pgp_file[i]);
	if (i == PGP_CORPSES)
	{
		g_pgp2_next = 0;
		g_pgp2_end = GetTickCount64() + 600000;
		g_pgp2_dt_sum = 0.0;
		g_pgp2_dt_n = 0;
		g_pgp2_seen_n = 0;
	}
	static const char *const what[PGP_COUNT] = { "10 samples; aim at a trash can, then at a body", "until unticked, 10 min at most",
		"120 frames; walk, jump and fall", "one snapshot; stand next to a dead body" };
	wlog(lvl::info, "Probe %s: started (%s).", kPgpName[i], what[i]);
}

static void pgp_write_p1(const PgP1 &s)
{
	probe::File &f = g_pgp_file[PGP_LAYER];
	const uintptr_t ps = rdp(game::kPhysicsSystem);
	uint8_t p0 = 9, p1 = 9;
	rd(ps + game::kPS_SimPending0, p0);
	rd(ps + game::kPS_SimPending0 + 1, p1);
	const uintptr_t sc = px_scene0();
	probe::line(f, "sample f=%d gt=%.4f | post-update: pend0=%u pend1=%u isWritable=%d nbActors=%d step=%.4f | present: pend0=%u pend1=%u isWritable=%d nbActors=%d step=%.4f",
		s.frame, s.gt, s.pend0, s.pend1, s.writable, s.nb_actors, s.step, p0, p1, pxs_writable(sc), pxs_nb_actors(sc), rdf(game::kPxStepTimeScene0));
	probe::line(f, "  capsule: hero 0x%08X node 0x%08X ab 0x%08X bodies %d body0 0x%08X class %s phys_type %d move_type %d group %u rb_mass %.4f sheet 0x%X "
		"actor 0x%08X userData_ok %d vtable_ok %d isDynamic %d getMass %.4f", s.hero, s.node, s.ab, s.nbodies, s.rb, s.cls, s.ptype, s.mtype, s.group, s.rbmass, s.sheet,
		s.actor, s.ud_ok, s.vt_ok, s.dyn, s.mass);
	char bf[80] = "", af[40] = "";
	for (int k = 0; k < 12; ++k)
		snprintf(bf + strlen(bf), sizeof(bf) - strlen(bf), "%s%d", k ? "," : "", s.bflags[k]);
	for (int k = 0; k < 7; ++k)
		snprintf(af + strlen(af), sizeof(af) - strlen(af), "%s%d", k ? "," : "", s.aflags[k]);
	probe::line(f, "  body flags bits 0..11 = %s | actor flags bits 0..6 = %s | actor pos %.4f %.4f %.4f root %.4f %.4f %.4f node %.4f %.4f %.4f "
		"(actor-node dy %.4f, actor-root dy %.4f) vel %.4f %.4f %.4f", bf, af, s.apos[0], s.apos[1], s.apos[2], s.rootpos[0], s.rootpos[1], s.rootpos[2],
		s.nodepos[0], s.nodepos[1], s.nodepos[2], s.apos[1] - s.nodepos[1], s.apos[1] - s.rootpos[1], s.vel[0], s.vel[1], s.vel[2]);
	probe::line(f, "  shapes %d: shape0 0x%08X vtable RVA 0x%08X userData 0x%08X getActor_ok %d group %d groupsMask %08X %08X %08X %08X", s.nshapes, s.sh0,
		s.sh0_vt, s.sh0_ud, s.sh0_actor_ok, s.sh0_group, s.sh0_mask[0], s.sh0_mask[1], s.sh0_mask[2], s.sh0_mask[3]);
	probe::line(f, "  camera: MasterRA 0x%08X C %.4f %.4f %.4f M+0x70 %.4f %.4f %.4f F(from V) %.4f %.4f %.4f (ok %d) dot(F, M+0x70 normalised) %.4f", s.M, s.C[0],
		s.C[1], s.C[2], s.m70[0], s.m70[1], s.m70[2], s.F[0], s.F[1], s.F[2], s.f_ok, s.dot);
	probe::line(f, "  crosshair (asked %d): static dist %.4f group %d owner-class %s sheet 0x%X | dynamic (all groups) dist %.4f group %d class %s move_type %d "
		"mass %.4f groupsMask %08X %08X %08X %08X owner '%s'", s.ray_done, s.sdist, s.sgroup, s.scls, s.ssheet, s.ddist, s.dgroup, s.dcls, s.dmove, s.dmass,
		s.dmask[0], s.dmask[1], s.dmask[2], s.dmask[3], s.downer);
	if (s.has_matrix)
	{
		probe::line(f, "  group collision matrix (row a: bit b = getGroupCollisionFlag(a, b)):");
		for (int a = 0; a < 32; ++a)
			probe::line(f, "    %2d: %08X", a, s.matrix[a]);
	}
}
static void pgp_write_p3(const PgP3 &s)
{
	probe::File &f = g_pgp_file[PGP_CAPSULE];
	if (!probe::line(f, "f=%d gt=%.4f phys_state=%d edccother=%d capsule=%d pend0=%u actor %.4f %.4f %.4f vel %.4f %.4f %.4f body_flags 0x%03X node %.4f %.4f %.4f "
		"root %.4f %.4f %.4f ground_normal %.4f %.4f %.4f actor-node dy %.4f", s.frame, s.gt, s.pstate, s.dcc, s.ok, s.pend0, s.apos[0], s.apos[1], s.apos[2],
		s.vel[0], s.vel[1], s.vel[2], s.bflags, s.node[0], s.node[1], s.node[2], s.root[0], s.root[1], s.root[2], s.gn[0], s.gn[1], s.gn[2], s.apos[1] - s.node[1]))
		pgp_finish(PGP_CAPSULE, "line budget used");
}
typedef BOOL(WINAPI *GetPmi_fn)(HANDLE, void *, DWORD);
static void pg_mem(unsigned long long &pagefile, unsigned long long &ws)
{
	pagefile = ws = 0;
	static GetPmi_fn fn = nullptr;
	static bool tried = false;
	if (!tried)
	{
		tried = true;
		if (HMODULE k = GetModuleHandleW(L"kernel32.dll"))
			fn = reinterpret_cast<GetPmi_fn>(GetProcAddress(k, "K32GetProcessMemoryInfo"));
		if (!fn)
			if (HMODULE p = LoadLibraryW(L"psapi.dll"))
				fn = reinterpret_cast<GetPmi_fn>(GetProcAddress(p, "GetProcessMemoryInfo"));
	}
	struct { DWORD cb, faults; SIZE_T peak_ws, ws, qpp, qp, qnpp, qnp, pf, peak_pf; } m = {};
	m.cb = sizeof(m);
	if (fn && fn(GetCurrentProcess(), &m, sizeof(m)))
		pagefile = m.pf, ws = m.ws;
}
static void pgp_write_p2(const PgP2 &s)
{
	probe::File &f = g_pgp_file[PGP_CORPSES];
	unsigned long long pf = 0, ws = 0;
	pg_mem(pf, ws);
	const double mdt = g_pgp2_dt_n ? g_pgp2_dt_sum / g_pgp2_dt_n : 0.0;
	g_pgp2_dt_sum = 0.0, g_pgp2_dt_n = 0;
	probe::line(f, "t gt=%.3f corpses=%d active=%d lod=%d nbActors=%d step=%.4f mean_dt=%.4f pagefile=%llu ws=%llu patches: ragdolls %s, areas %s; kept %d, lod released %ld, "
		"events %ld", s.gt, s.ncorpses, s.nact, s.nlod, s.nb_actors, s.step, mdt, pf, ws, g_pr_on ? "on" : "off", g_da_on ? "on" : "off", g_pg_corpses_view,
		(long)g_pg_lod_released, (long)g_pg_ev_sent);
	for (int i = 0; i < s.ncorpses && i < 32; ++i)
	{
		const PgP2Corpse &c = s.c[i];
		probe::line(f, "  0x%08X '%s' since=%.2f placeholder=%d active=%u lod=%u phys_state=%d capsule=%d cap_y=%.4f cap_vy=%.4f bodies=%d awake=%d centroid %.4f %.4f %.4f",
			c.e, c.name, c.since, c.placeholder, c.in_act, c.in_lod, c.pstate, c.cap, c.cap_y, c.cap_vy, c.nbodies, c.awake, c.c[0], c.c[1], c.c[2]);
	}
}
static void pgp_write_p4(const PgP4 &r)
{
	probe::File &f = g_pgp_file[PGP_COLL];
	probe::line(f, "hero capsule shape: group %d groupsMask %08X %08X %08X %08X%s%s", r.cap_group, r.cap_mask[0], r.cap_mask[1], r.cap_mask[2], r.cap_mask[3],
		r.why[0] ? " | " : "", r.why);
	for (int k = 0; k < 8; ++k)
		probe::line(f, "pair (%u, %u): %d", kP4Pairs[k][0], kP4Pairs[k][1], r.pair[k]);
	int share3 = 0, share0 = 0, bodies = 0;
	for (int i = 0; i < r.ncorpses; ++i)
		for (int j = 0; j < 3; ++j)
		{
			const PgP4Body &b = r.body[i][j];
			if (!b.rb)
				continue;
			++bodies;
			share3 += (b.mask[3] & r.cap_mask[3]) != 0;
			share0 += (b.mask[0] & r.cap_mask[0]) != 0;
			probe::line(f, "corpse 0x%08X body 0x%08X group %d groupsMask %08X %08X %08X %08X", r.corpse[i], b.rb, b.group, b.mask[0], b.mask[1], b.mask[2], b.mask[3]);
		}
	const char *rule = !bodies ? "no dead body with physics was found (stand next to a body, with 'Keep dead bodies as ragdolls' on)" :
		share3 == bodies ? "word 3 shared: real contact needs only setGroupCollisionFlag(1, 10, true)" :
		share0 == bodies ? "word 0 shared: real contact needs only setGroupCollisionFlag(1, 10, true)" :
		"no shared mask word: real contact also needs 0x2 ORed into word 0 of every corpse shape (setGroupsMask; camera and AI rays would see corpses)";
	probe::line(f, "decision (research 6.3): %s (%d bodies, word 3 shared %d, word 0 shared %d)", rule, bodies, share3, share0);
	wlog(lvl::info, "Probe phys_collision: %s.", rule);
}

static void pgp_present()
{
	for (int i = 0; i < PGP_COUNT; ++i)
	{
		if (g_pgp_want[i] && !g_pgp_run[i])
			pgp_start(i);
		else if (!g_pgp_want[i] && g_pgp_run[i])
			pgp_finish(i, "switched off");
	}
	while (g_pgp1_r < g_pgp1_w)
	{
		const PgP1 s = g_pgp1_ring[g_pgp1_r % 12];
		++g_pgp1_r;
		if (g_pgp_run[PGP_LAYER])
			pgp_write_p1(s);
	}
	while (g_pgp3_r < g_pgp3_w)
	{
		const PgP3 s = g_pgp3_ring[g_pgp3_r % 64];
		++g_pgp3_r;
		if (g_pgp_run[PGP_CAPSULE])
			pgp_write_p3(s);
	}
	while (g_pgp2_r < g_pgp2_w)
	{
		const PgP2 s = g_pgp2_ring[g_pgp2_r % 4];
		++g_pgp2_r;
		if (g_pgp_run[PGP_CORPSES])
			pgp_write_p2(s);
	}
	EnterCriticalSection(&g_pg_lock);
	const bool l_done = g_pgp_run[PGP_LAYER] && g_ps.p1_left == 0, c_done = g_pgp_run[PGP_CAPSULE] && g_ps.p3_left == 0;
	const bool p4 = g_ps.p4_done;
	PgP4 p4s;
	if (p4)
		p4s = g_ps.p4, g_ps.p4_done = false;
	LeaveCriticalSection(&g_pg_lock);
	if (l_done && g_pgp1_r == g_pgp1_w)
		pgp_finish(PGP_LAYER, nullptr);
	if (c_done && g_pgp3_r == g_pgp3_w)
		pgp_finish(PGP_CAPSULE, nullptr);
	if (p4 && g_pgp_run[PGP_COLL])
	{
		pgp_write_p4(p4s);
		pgp_finish(PGP_COLL, nullptr);
	}
	if (g_pgp_run[PGP_CORPSES])
	{
		const ULONGLONG now = GetTickCount64();
		g_pgp2_dt_sum += rdf(game::kRealDt, 0.0f);
		++g_pgp2_dt_n;
		if (now >= g_pgp2_end)
			pgp_finish(PGP_CORPSES, "10 minutes");
		else if (now >= g_pgp2_next)
		{
			g_pgp2_next = now + 1000;
			char why[300];
			if (pg_hook_ready(why, sizeof(why)))
			{
				EnterCriticalSection(&g_pg_lock);
				g_ps.p2_req = true;
				LeaveCriticalSection(&g_pg_lock);
			}
		}
	}
}
static void pgp_all_off(const char *why)
{
	for (int i = 0; i < PGP_COUNT; ++i)
	{
		g_pgp_want[i] = false;
		pgp_finish(i, why);
	}
}

// ---------------------------------------------------------------- the buttons / hotkeys
static void pg_refuse(char *msg, size_t n, int &level, const char *log_prefix, const char *why)
{
	snprintf(msg, n, "Not now: %s.", why);
	level = 1;
	wlog(lvl::warn, "%s: refused (%s).", log_prefix, why);
}
// common checks of a request that needs the human hero in a running level
// photo_ok (0.2.0-preview16, the physics gun): photo mode is allowed, and its own player lock is not a cutscene
static const char *pg_level_why(const Status &s, int &hi, bool photo_ok = false)
{
	hi = active_hero_index(s);
	if (s.game_mode < 1 || s.game_mode > 3 || !s.clm || !s.level_loaded)
		return "no level is running";
	if (s.loading)
		return "a level is loading";
	const bool photo = cam_photo_active();
	if (photo && !photo_ok)
		return "photo mode is on";
	if (hi < 0 || !s.hero[hi].found || !(s.hero[hi].health > 0.0f) || !s.hero[hi].pos_ok)
		return "no human-controlled hero found";
	if (!photo && player_locked(s.hero[hi].entity))
		return "a cutscene or scripted sequence holds the player";
	return nullptr;
}

static void pg_request_bring(const Status &s)
{
	int hi = -1;
	char why[300];
	if (const char *w = pg_level_why(s, hi))
		return pg_refuse(g_pg_bring_msg, sizeof(g_pg_bring_msg), g_pg_bring_level, "Bring enemies", w);
	if (g_pg_trail.n == 0)
		return pg_refuse(g_pg_bring_msg, sizeof(g_pg_bring_msg), g_pg_bring_level, "Bring enemies",
			"no standing spots known yet - walk around a bit so the add-on learns where you can stand");
	if (!pg_hook_ready(why, sizeof(why)))
		return pg_refuse(g_pg_bring_msg, sizeof(g_pg_bring_msg), g_pg_bring_level, "Bring enemies", why);
	EnterCriticalSection(&g_pg_lock);
	PgShared &c = g_ps;
	c.bring_req = 1;
	c.bring_max = g_have.pg_bring_max;
	c.bring_fighting = g_have.pg_bring_fighting;
	c.trail = g_pg_trail;
	memcpy(c.hero_pos, s.hero[hi].pos, 12);
	c.hero = s.hero[hi].entity;
	c.scene = s.scene_id;
	c.kill_ok = g_kill_ok, c.kill_y = g_kill_y;
	c.deadline = GetTickCount64() + 2000;
	c.bring_done = false;
	LeaveCriticalSection(&g_pg_lock);
	snprintf(g_pg_bring_msg, sizeof(g_pg_bring_msg), "Bringing enemies (after the next update)...");
	g_pg_bring_level = 0;
}
static void pg_request_bodies(const Status &s, int mode)
{
	int hi = -1;
	char why[300];
	const char *what = mode == 1 ? "Bodies (bring)" : "Bodies (stack)";
	if (!g_want.pg_bodies_allow)
		return pg_refuse(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), g_pg_bodies_level, what, "tick 'Allow moving dead bodies (experimental)' first");
	if (const char *w = pg_level_why(s, hi))
		return pg_refuse(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), g_pg_bodies_level, what, w);
	px_check();
	if (!g_px.ok)
		return pg_refuse(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), g_pg_bodies_level, what, g_px.why);
	if (!pg_writes_allowed())
		return pg_refuse(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), g_pg_bodies_level, what, "the PhysX build is unknown (see the unknown-build box)");
	if (g_pg_trail.n == 0)
		return pg_refuse(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), g_pg_bodies_level, what, "no standing spots known yet - walk around a bit");
	if (!pg_hook_ready(why, sizeof(why)))
		return pg_refuse(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), g_pg_bodies_level, what, why);
	EnterCriticalSection(&g_pg_lock);
	PgShared &c = g_ps;
	c.bodies_req = mode;
	c.trail = g_pg_trail;
	memcpy(c.hero_pos, s.hero[hi].pos, 12);
	c.hero = s.hero[hi].entity;
	c.scene = s.scene_id;
	c.kill_ok = g_kill_ok, c.kill_y = g_kill_y;
	c.deadline = GetTickCount64() + 2000;
	c.bodies_done = false;
	LeaveCriticalSection(&g_pg_lock);
	snprintf(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), "%s (after the next update)...", mode == 1 ? "Bringing bodies" : "Stacking bodies");
	g_pg_bodies_level = 0;
}

// flung table entry for a brought enemy (level.cpp kb_present: alive 1 s below the KillNode -> put back where it was)
static void pg_flung_add(uintptr_t e, const float from[3])
{
	int slot = -1;
	for (int k = 0; k < g_flung_n && slot < 0; ++k)
		if (g_flung[k].ent == e)
			slot = k;
	if (slot < 0)
	{
		if (g_flung_n >= 64)
			return;
		slot = g_flung_n++;
	}
	Flung f = {};
	f.ent = e;
	f.vm = members_of(rdp(members_of(e) + game::kCR_Visual));
	f.gt = g_gt_now;
	f.alive = true;
	f.up_gt = f.off_gt = -1.0f;
	memcpy(f.start, from, 12);
	g_flung[slot] = f;
}

// ---------------------------------------------------------------- 'present': everything of the group, once per frame
void pg_present(const Status &s)
{
	Settings &w = g_want, &h = g_have;
	const ULONGLONG now = GetTickCount64();
	// clamp and copy the options
	w.pg_bring_max = w.pg_bring_max < 1 ? 1 : w.pg_bring_max > phys::kBringMax ? phys::kBringMax : w.pg_bring_max;
	w.pg_kick_strength = clampf(w.pg_kick_strength, 0.5f, 3.0f, 1.0f);
	w.pg_gun_throw = clampf(w.pg_gun_throw, 5.0f, 40.0f, 20.0f);
	w.pg_fly_speed = clampf(w.pg_fly_speed, 2.0f, 30.0f, 8.0f);
	if (w.pg_fly_mode < 0 || w.pg_fly_mode > 1)
		w.pg_fly_mode = 0;
	if (w.pg_fly_up < 1 || w.pg_fly_up > 254)
		w.pg_fly_up = 'R';
	if (w.pg_fly_down < 1 || w.pg_fly_down > 254)
		w.pg_fly_down = 'C';
	h.pg_bring_max = w.pg_bring_max, h.pg_bring_fighting = w.pg_bring_fighting, h.pg_kick_strength = w.pg_kick_strength, h.pg_gun_throw = w.pg_gun_throw;
	h.pg_gun_living = w.pg_gun_living, h.pg_fly_speed = w.pg_fly_speed, h.pg_fly_mode = w.pg_fly_mode, h.pg_fly_up = w.pg_fly_up, h.pg_fly_down = w.pg_fly_down;
	h.pg_bodies_allow = w.pg_bodies_allow, h.pg_fly_allow = w.pg_fly_allow;
	if (w.pg_px_unknown != h.pg_px_unknown)
	{
		h.pg_px_unknown = w.pg_px_unknown;
		wlog(h.pg_px_unknown ? lvl::warn : lvl::info, "PhysX: writes on an unknown PhysX build %s.", h.pg_px_unknown ? "ALLOWED (experimental box)" : "not allowed");
	}
	if (w.pg_kick != h.pg_kick)
	{
		h.pg_kick = w.pg_kick;
		wlog(lvl::info, "Kick dead bodies: %s (strength x%.1f).", h.pg_kick ? "ON" : "OFF", h.pg_kick_strength);
	}
	if (w.pg_gun != h.pg_gun)
	{
		h.pg_gun = w.pg_gun;
		wlog(lvl::info, "Physics gun: %s.", h.pg_gun ? "ON (grab / drop and throw with the hotkeys or the buttons)" : "OFF");
	}
	const bool any_px = h.pg_kick || h.pg_gun || h.pg_bodies_allow || h.pg_fly_allow;
	if (any_px)
		px_check();
	pg_patches_present();
	pg_trail_step(s);

	// lifecycle: another level / no level -> gun dropped, fly stopped (the hook forgets invalid objects by itself)
	const bool level_ok = s.game_mode >= 1 && s.game_mode <= 3 && s.clm && s.level_loaded && !s.loading;

	// buttons / hotkeys
	if (InterlockedExchange(&g_pg_btn_bring, 0))
		pg_request_bring(s);
	if (InterlockedExchange(&g_pg_btn_bring_bodies, 0))
		pg_request_bodies(s, 1);
	if (InterlockedExchange(&g_pg_btn_stack, 0))
		pg_request_bodies(s, 2);
	const LONG grab = InterlockedExchange(&g_pg_btn_grab, 0), thr = InterlockedExchange(&g_pg_btn_throw, 0), fly = InterlockedExchange(&g_pg_btn_fly, 0);
	char why[300];
	int hi = -1;

	EnterCriticalSection(&g_pg_lock);
	PgShared &c = g_ps;
	c.writes = pg_writes_allowed();
	c.persist = g_pr_on && level_ok;
	c.kick = h.pg_kick && level_ok;
	c.kick_strength = h.pg_kick_strength;
	c.gun_on = h.pg_gun && level_ok;
	// 0.2.0-preview16: the game's clock stands still (Freeze, photo mode's freeze): PhysX does not move the held body, so the hook moves it
	c.gun_frozen = g_have.freeze_now || (g_have.freeze_in_menu && g_overlay_open);
	c.gun_living = h.pg_gun_living;
	c.gun_throw = h.pg_gun_throw;
	c.fly_mode = h.pg_fly_mode;
	if (grab || thr)
	{
		const char *w2 = !h.pg_gun ? "tick 'Physics gun (experimental)' first" : !g_px.ok ? g_px.why : !c.writes ? "the PhysX build is unknown" : pg_level_why(s, hi, true);
		if (w2)
		{
			LeaveCriticalSection(&g_pg_lock);
			pg_refuse(g_pg_gun_msg, sizeof(g_pg_gun_msg), g_pg_gun_level, "Gun", w2);
			EnterCriticalSection(&g_pg_lock);
		}
		else if (!pg_hook_ready(why, sizeof(why)))
		{
			LeaveCriticalSection(&g_pg_lock);
			pg_refuse(g_pg_gun_msg, sizeof(g_pg_gun_msg), g_pg_gun_level, "Gun", why);
			EnterCriticalSection(&g_pg_lock);
		}
		else
			c.gun_req = thr ? (c.gun_held ? 2 : 0) : 1;
	}
	if (fly)
	{
		if (c.fly_on)
			c.fly_req = 2;
		else
		{
			const char *w2 = !h.pg_fly_allow ? "tick 'Allow noclip / fly (experimental)' first" : !g_px.ok ? g_px.why : !c.writes ? "the PhysX build is unknown" :
				pg_level_why(s, hi);
			if (!w2 && hi >= 0 && s.hero[hi].phys_state != 0 && s.hero[hi].phys_state != 1)
				w2 = "the hero is busy (ragdoll, animation or charge)";
			if (!w2 && !pg_hook_ready(why, sizeof(why)))
				w2 = why;
			if (w2)
			{
				LeaveCriticalSection(&g_pg_lock);
				pg_refuse(g_pg_fly_msg, sizeof(g_pg_fly_msg), g_pg_fly_level, "Noclip", w2);
				EnterCriticalSection(&g_pg_lock);
			}
			else
				c.fly_req = 1;
		}
	}
	// build 8 (review B3): an unticked 'Allow writes to an unknown PhysX build' box ends noclip and drops the gun like the feature
	// boxes do (the per-frame hooks never read c.writes themselves; the start paths and the kick gate always did)
	if (c.fly_on && (!level_ok || !h.pg_fly_allow || !c.writes))
		c.fly_req = 3;
	if (c.gun_held && (!level_ok || !h.pg_gun || !c.writes))
		c.gun_req = 3;
	// fly velocity from the keys and the camera (present reads plain memory only)
	{
		const unsigned keys = c.fly_on ? pg_fly_keys() : 0;
		float C[3], F[3] = { 0, 0, 1 }, dir[3];
		pg_camera(C, F);
		phys::fly_dir(F, keys, dir);
		const float sp = h.pg_fly_speed * ((keys & phys::FK_FAST) ? 3.0f : 1.0f);
		for (int k = 0; k < 3; ++k)
			c.fly_vel[k] = dir[k] * sp;
	}
	// results
	const bool bring_done = c.bring_done, bodies_done = c.bodies_done;
	PgBring br;
	PgBodies bd;
	if (bring_done)
		br = c.bring, c.bring_done = false;
	if (bodies_done)
		bd = c.bodies, c.bodies_done = false;
	static PgEvent ev[kPgEvMax]; // present only
	const int nev = c.ev_n, ndrop = c.ev_dropped;
	memcpy(ev, c.ev, sizeof(ev));
	c.ev_n = 0, c.ev_dropped = 0;
	static char vis[28][240];
	const int nvis = c.vis_n;
	memcpy(vis, c.vis, sizeof(vis));
	c.vis_n = 0;
	g_pg_fly_on_view = c.fly_on;
	memcpy(g_pg_fly_view, c.fly_p, 12);
	g_pg_gun_held_view = c.gun_held;
	g_pg_gun_view_hold = c.gun_hold;
	snprintf(g_pg_gun_view, sizeof(g_pg_gun_view), "%s", c.gun_held ? c.gun_name : "");
	g_pg_kick_movable = c.movable, g_pg_kick_frozen = c.frozen, g_pg_corpses_view = c.corpse_n;
	const bool need = c.persist || c.kick || c.gun_held || c.gun_req || c.fly_on || c.fly_req || c.bring_req || c.bodies_req || c.p1_left > 0 || c.p3_left > 0 ||
		c.p2_req || c.p4_req;
	LeaveCriticalSection(&g_pg_lock);
	if (need)
		px_check(); // here, not in the hook (it logs)
	InterlockedExchange(&g_pg_live, (need && g_eng_hook) ? 1 : 0);
	if (need && !g_eng_hook && !g_pg_hook_warned)
	{
		g_pg_hook_warned = true;
		char hw[300];
		if (!pg_hook_ready(hw, sizeof(hw)))
			wlog(lvl::warn, "Physics: %s; bring enemies, the corpse manager, bodies, kick, gun and noclip do nothing.", hw);
		else
			InterlockedExchange(&g_pg_live, 1);
	}
	if (g_pg_fly_on_view)
		g_pg_fly_quiet = now + 3000, g_rec_quiet_until = now + 3000; // the launch recorder and the void rescue look away while flying and 3 s after

	if (ndrop > 0)
		wlog(lvl::info, "Physics: %d more event line(s) not shown (more than %d between two frames).", ndrop, kPgEvMax);
	for (int i = 0; i < nvis; ++i)
		wlog(lvl::info, "%s", vis[i]);
	for (int i = 0; i < nev; ++i)
	{
		const PgEvent &e = ev[i];
		wlog(e.level ? lvl::warn : lvl::info, "%s", e.text);
		if (e.line == PG_LINE_GUN)
			snprintf(g_pg_gun_msg, sizeof(g_pg_gun_msg), "%s", e.text), g_pg_gun_level = e.level;
		else if (e.line == PG_LINE_FLY)
			snprintf(g_pg_fly_msg, sizeof(g_pg_fly_msg), "%s", e.text), g_pg_fly_level = e.level;
	}
	if (bring_done)
	{
		if (br.why[0])
		{
			snprintf(g_pg_bring_msg, sizeof(g_pg_bring_msg), "Not done: %s.", br.why);
			g_pg_bring_level = 1;
			wlog(lvl::warn, "Bring enemies: refused (%s).", br.why);
		}
		else
		{
			const int skipped = br.busy + br.bosses + br.not_fighting + br.no_spot + br.refused;
			snprintf(g_pg_bring_msg, sizeof(g_pg_bring_msg), "Bring enemies: %d brought, %d skipped (%d busy, %d bosses, %d not fighting yet, %d no free spot%s%s).",
				br.brought, skipped, br.busy, br.bosses, br.not_fighting, br.no_spot, br.no_spot ? " - walk around a bit so the add-on learns more standing spots" : "",
				br.refused ? ", some teleports were not handled" : "");
			g_pg_bring_level = br.brought ? 0 : 1;
			wlog(br.brought ? lvl::info : lvl::warn, "%s (%d nearer than 4 m left where they are; %d teleport(s) not handled.)", g_pg_bring_msg, br.near_, br.refused);
			for (int i = 0; i < br.n; ++i)
			{
				char nm[64];
				flung_name(br.ent[i], nm, sizeof(nm));
				wlog(lvl::info, "  brought %s from (%.1f, %.1f, %.1f) to (%.1f, %.1f, %.1f).", nm, br.from[i][0], br.from[i][1], br.from[i][2], br.to[i][0], br.to[i][1],
					br.to[i][2]);
				pg_flung_add(br.ent[i], br.from[i]);
			}
		}
	}
	if (bodies_done)
	{
		if (bd.why[0])
		{
			snprintf(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), "Not done: %s.", bd.why);
			g_pg_bodies_level = 1;
			wlog(lvl::warn, "Bodies: refused (%s).", bd.why);
		}
		else
		{
			snprintf(g_pg_bodies_msg, sizeof(g_pg_bodies_msg), "Bodies: %d moved (%s, %d bodies), %d frozen skipped (no physics left), %d invalid, %d without a free spot. "
				"Their own nodes moved too: %d (%d back to their place against the body when it went limp, %d put under the body, %d visual(s) "
				"separately, %d hanging under their root).", bd.moved, bd.mode == 1 ? "brought" : "stacked", bd.bodies, bd.frozen, bd.invalid, bd.no_spot,
				bd.nodes, bd.restored, bd.recentred, bd.visuals, bd.followed);
			if (bd.mode == 2 && bd.moved) // 0.2.0-preview27
			{
				char room[48];
				snprintf(room, sizeof(room), bd.room0 > 0.0f ? "ceiling %.1f m above the spot" : "no ceiling within 30 m", bd.room0);
				const size_t l = strlen(g_pg_bodies_msg);
				snprintf(g_pg_bodies_msg + l, sizeof(g_pg_bodies_msg) - l, " Stack: %d column(s), up to %d bodies high (%s).", bd.cols, bd.col0_cap, room);
			}
			g_pg_bodies_level = bd.moved ? 0 : 1;
			wlog(bd.moved ? lvl::info : lvl::warn, "%s", g_pg_bodies_msg);
		}
	}
	// the flung table is followed by the knockback section only while its hook is installed: do it here for brought enemies
	if (!g_kb_hooks && g_flung_n > 0)
		kb_present(s);
	// probes
	pgp_present();
	// a summary every 30 s while the corpse manager runs
	if (g_pr_on && now - g_pg_sum_tick >= 30000)
	{
		g_pg_sum_tick = now;
		wlog(lvl::info, "Ragdolls: %d kept, %ld released from the LOD list, %ld trigger events (%ld early), AI brains freed %ld (%ld without one, "
			"%ld still in the AI world after 2 s; holding now %ld, most %ld of %d; living enemies without an AI slot %ld; bodies not in StateDead %ld; entities given back %ld, %ld left in the stock), sweep guard %s (%ld skipped of %ld), PhysX step %.2f ms.",
			g_pg_corpses_view, (long)g_pg_lod_released, (long)g_pg_ev_sent, (long)g_pg_ev_early, (long)g_pg_brain_sent, (long)g_pg_brain_none,
			(long)g_pg_brain_failed, (long)g_pg_brain_hold, (long)g_pg_brain_hold_max, game::kAiCharacterPool, (long)g_pg_noslot, (long)g_pg_notdead, (long)g_pg_brain_freed, (long)g_pg_ai_free, g_sweep_hook ? "on" : "off",
			(long)g_hk_sweep_skipped, (long)g_hk_sweep_calls, rdf(game::kPxStepTimeScene0, 0.0f)); // the game stores milliseconds (ov_sigs.h kMainSim)
	}
}

// ---------------------------------------------------------------- hotkeys, "Switch everything off", reset, unload, report
// 0.2.0-preview22: queue a turn (radians) and a distance change (metres) for the held body; nothing held: dropped. 'present' side
// (photo-mode input, hotkeys); the hook takes it at its next run
bool pg_gun_turn(float yaw, float pitch, float roll, float dist)
{
	if (!g_pg_lock_ready || !isfinite(yaw) || !isfinite(pitch) || !isfinite(roll) || !isfinite(dist))
		return false;
	EnterCriticalSection(&g_pg_lock);
	PgShared &c = g_ps;
	const bool held = c.gun_held;
	if (held)
	{
		const float add[4] = { yaw, pitch, roll, dist };
		for (int k = 0; k < 4; ++k)
			c.gun_turn[k] = phys::clampf(c.gun_turn[k] + add[k], k == 3 ? -8.0f : -3.14159265f, k == 3 ? 8.0f : 3.14159265f);
	}
	LeaveCriticalSection(&g_pg_lock);
	return held;
}

bool pg_hk_fire(int i, char *what, size_t n, bool &toggled)
{
	switch (i)
	{
	case HK_BRING_ENEMIES:
		InterlockedExchange(&g_pg_btn_bring, 1);
		toggled = false;
		snprintf(what, n, "%s", "Bring enemies to me");
		return true;
	case HK_BRING_BODIES:
		InterlockedExchange(&g_pg_btn_bring_bodies, 1);
		toggled = false;
		snprintf(what, n, "%s", "Bring bodies to me (experimental)");
		return true;
	case HK_STACK_BODIES:
		InterlockedExchange(&g_pg_btn_stack, 1);
		toggled = false;
		snprintf(what, n, "%s", "Stack bodies here (experimental)");
		return true;
	case HK_GUN_GRAB:
		InterlockedExchange(&g_pg_btn_grab, 1);
		toggled = false;
		snprintf(what, n, "Physics gun: %s", g_pg_gun_held_view ? "drop" : "grab");
		return true;
	case HK_GUN_THROW:
		InterlockedExchange(&g_pg_btn_throw, 1);
		toggled = false;
		snprintf(what, n, "%s", "Physics gun: throw");
		return true;
	case HK_GUN_TURN_L:
	case HK_GUN_TURN_R:
	case HK_GUN_TILT_U:
	case HK_GUN_TILT_D:
	case HK_GUN_NEAR:
	case HK_GUN_FAR:
	{
		// 0.2.0-preview22: 15 degrees or 0.5 m per press
		static const char *const kWhat[6] = { "turn left", "turn right", "tilt up", "tilt down", "pull closer", "push away" };
		const int k = i - HK_GUN_TURN_L;
		const float s = phys::kGunStepTurn, d = phys::kGunStepDist;
		const float yaw = k == 0 ? -s : k == 1 ? s : 0.0f, pitch = k == 2 ? s : k == 3 ? -s : 0.0f, dist = k == 4 ? -d : k == 5 ? d : 0.0f;
		const bool held = pg_gun_turn(yaw, pitch, 0.0f, dist);
		toggled = false;
		snprintf(what, n, "Physics gun: %s%s", kWhat[k], held ? "" : " (nothing held)");
		return true;
	}
	case HK_FLY:
		InterlockedExchange(&g_pg_btn_fly, 1);
		toggled = false;
		snprintf(what, n, "Noclip / fly %s", g_pg_fly_on_view ? "off" : "on");
		return true;
	default:
		return false;
	}
}

void pg_undo_all()
{
	Settings &w = g_want, &h = g_have;
	const bool any = h.pg_persist || h.pg_keep || h.pg_kick || h.pg_gun || h.pg_bodies_allow || h.pg_fly_allow || h.pg_px_unknown || g_pg_fly_on_view;
	if (g_pr_on)
	{
		const int n = pg_pr_uninstall();
		g_pr_on = false;
		wlog(lvl::info, "Ragdolls: StateDead restored (%d of 3 sites).", n);
	}
	if (g_da_on)
	{
		pg_da_uninstall();
		g_da_on = false;
		wlog(lvl::info, "Bodies: the game tidies up areas again (0x68F295 restored).");
	}
	w.pg_persist = h.pg_persist = w.pg_keep = h.pg_keep = false;
	w.pg_kick = h.pg_kick = w.pg_gun = h.pg_gun = false;
	w.pg_bodies_allow = h.pg_bodies_allow = w.pg_fly_allow = h.pg_fly_allow = false;
	w.pg_px_unknown = h.pg_px_unknown = false;
	EnterCriticalSection(&g_pg_lock);
	if (g_ps.fly_on)
		g_ps.fly_req = 3; // the flags go back after the next update (the hook owns the capsule)
	if (g_ps.gun_held)
		g_ps.gun_req = 3;
	g_ps.kick = g_ps.persist = g_ps.gun_on = false;
	g_ps.bodies_req = g_ps.bring_req = 0;
	LeaveCriticalSection(&g_pg_lock);
	if (g_ps.fly_on || g_ps.gun_held)
		InterlockedExchange(&g_pg_live, g_eng_hook ? 1 : 0);
	pgp_all_off("Switch everything off");
	if (any)
		wlog(lvl::info, "Physics: every physics box off (ragdolls, areas, kick, gun, bodies, noclip / fly, unknown-build box); patches restored, noclip and gun "
			"end after the next update.");
}

void pg_reset()
{
	memset(&g_ps, 0, sizeof(g_ps));
	InterlockedExchange(&g_pg_live, 0);
	g_pr_on = g_da_on = false;
	phys::trail_clear(g_pg_trail);
	phys::hist_clear(g_pg_hist);
	g_pg_lsc = g_pg_clm = 0;
	g_pg_scene = -1;
	g_pg_gt_last = 0.0f;
	g_pg_tp_seen = InterlockedCompareExchange(&g_hk_tp_ok, 0, 0);
	g_pg_bring_msg[0] = g_pg_bodies_msg[0] = g_pg_gun_msg[0] = g_pg_fly_msg[0] = g_pg_patch_msg[0] = 0;
	g_pg_btn_bring = g_pg_btn_bring_bodies = g_pg_btn_stack = g_pg_btn_grab = g_pg_btn_throw = g_pg_btn_fly = 0;
	g_pg_hook_warned = false;
	g_pg_sum_tick = g_pg_fly_quiet = 0;
	g_pg_pr_suspended = false, g_pg_pr_susp_at = 0;
	InterlockedExchange(&g_pg_pr_suspend, 0);
	InterlockedExchange(&g_pg_brain_hold, 0);
	g_pg_fly_on_view = g_pg_gun_held_view = false;
	g_pgp1_r = g_pgp1_w, g_pgp3_r = g_pgp3_w, g_pgp2_r = g_pgp2_w;
	for (int i = 0; i < PGP_COUNT; ++i)
		g_pgp_want[i] = g_pgp_run[i] = false;
	g_pgp2_seen_n = 0;
	g_px.checked = false;
}

// AddonUninit: code bytes back (always valid memory); no game object or PhysX call (the game may be shutting down)
void pg_uninit()
{
	InterlockedExchange(&g_pg_live, 0);
	if (g_pr_on)
		wlog(lvl::info, "Ragdolls: StateDead restored on unload (%d of 3 sites).", pg_pr_uninstall());
	if (g_da_on && pg_da_uninstall())
		wlog(lvl::info, "Bodies: 0x68F295 restored on unload.");
	g_pr_on = g_da_on = false;
	if (g_sweep_hook && sweep_guard_uninstall())
		wlog(lvl::info, "Ragdolls: sweep guard removed on unload (0x6879ED restored).");
	if (g_ps.fly_on)
		wlog(lvl::warn, "Noclip was on while the add-on unloads: the hero's capsule flags are not touched now (the game may be shutting down).");
	for (int i = 0; i < PGP_COUNT; ++i)
		if (g_pgp_run[i])
		{
			g_pgp_run[i] = false;
			probe::close(g_pgp_file[i]);
		}
}

static void pg_sadd(std::string &t, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static void pg_sadd(std::string &t, const char *fmt, ...)
{
	char b[1400];
	va_list a;
	va_start(a, fmt);
	vsnprintf(b, sizeof(b), fmt, a);
	va_end(a);
	t += b;
	t += "\r\n";
}
std::string pg_report_text()
{
	std::string t;
	pg_sadd(t, "Physics: PhysX %s; patches: ragdolls %s (%s), areas %s (%s); kick %s, gun %s (%s), bodies %s, noclip / fly %s (mode %d, speed %.0f), "
		"unknown-build writes %s", g_px.why, g_pr_on ? "ON" : "off", g_pg_pr_msg, g_da_on ? "ON" : "off", g_pg_da_msg, g_have.pg_kick ? "ON" : "off",
		g_have.pg_gun ? "ON" : "off", g_pg_gun_held_view ? g_pg_gun_view : "nothing held", g_have.pg_bodies_allow ? "allowed" : "off",
		g_pg_fly_on_view ? "ON" : g_have.pg_fly_allow ? "allowed" : "off", g_have.pg_fly_mode, g_have.pg_fly_speed, g_have.pg_px_unknown ? "ALLOWED" : "no");
	pg_sadd(t, "  physics counters: hook %ld, PhysX calls %ld (refused %ld, window closed %ld), enemies brought %ld, LOD released %ld, trigger events %ld "
		"(early %ld), kicks %ld, gun frames %ld, fly frames %ld, bodies moved %ld; standing spots %d, corpses kept %d (movable %d, frozen %d)",
		(long)g_pg_calls, (long)g_px_calls, (long)g_px_refused, (long)g_px_not_writable, (long)g_pg_brought, (long)g_pg_lod_released, (long)g_pg_ev_sent,
		(long)g_pg_ev_early, (long)g_pg_kicks, (long)g_pg_gun_frames, (long)g_pg_fly_frames, (long)g_pg_moved_bodies, g_pg_trail.n, g_pg_corpses_view,
		g_pg_kick_movable, g_pg_kick_frozen);
	pg_sadd(t, "  last messages: bring '%s'; bodies '%s'; gun '%s'; noclip '%s'", g_pg_bring_msg, g_pg_bodies_msg, g_pg_gun_msg, g_pg_fly_msg);
	return t;
}

// 0.2.0-preview7 (review finding MIN-9): this group's STATUS line (the per-frame step logs it after the core lines); returns the
// length as snprintf does (the caller checks it against kStatusLineMax)
int phys_status_line(char *b, size_t n)
{
	return snprintf(b, n, "STATUS phys px=%s ragdolls=%d areas=%d kick=%d gun=%d(held %d frozen_moves %ld node_moves %ld turns %ld) fly=%d spots=%d corpses=%d live=%ld"
		" brains=%ld(none %ld failed %ld hold %ld max %ld noslot %ld suspended %d notdead %ld freed %ld stock %ld)",
		!g_px.checked ? "unchecked" : !g_px.ok ? "none" : g_px.known ? "2.8.1.6" : "unknown", (int)g_pr_on, (int)g_da_on, (int)g_have.pg_kick,
		(int)g_have.pg_gun, (int)g_pg_gun_held_view, (long)g_pg_gun_moved, (long)g_pg_gun_node_moves, (long)g_pg_gun_turns, (int)g_pg_fly_on_view, g_pg_trail.n, g_pg_corpses_view, (long)g_pg_live,
		(long)g_pg_brain_sent, (long)g_pg_brain_none, (long)g_pg_brain_failed, (long)g_pg_brain_hold, (long)g_pg_brain_hold_max, (long)g_pg_noslot,
		(int)g_pg_pr_suspended, (long)g_pg_notdead, (long)g_pg_brain_freed, (long)g_pg_ai_free);
}
