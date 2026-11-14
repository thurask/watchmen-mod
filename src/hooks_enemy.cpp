// hooks_enemy.cpp - Watchmen Menu: the enemy code hooks: passive / mood post-hooks, the ai_heroes react gate, never attack,
// combat (DecreaseHealth), knockback, session stats. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of
// the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "crash.h"
#include "hooks_enemy.h"
#include "cheats.h"
#include "meter.h"
#include "bordello.h"
#include <string>

// =====================================================================================================
// Passive enemies, code hooks (v0.1.2; research s11 passive_REPORT.md plans A, B, C, D, E, F, G)
// The game sets m_iStateOfMind = 1 INSIDE its update (SetAggressive on every hit / attack start, for the
// whole CharacterGroup; SetAIState level triggers), so enemies evaluating later in the same update attacked
// before the per-frame write in 'present' could undo it. These post-hooks put 0 back right after each writer.
// Hook rules: they run inside the game's script update, so no ImGui/ReShade/log calls, no engine calls,
// no allocation; counters only (summaries are logged from 'present'). Reads use a hook-local region cache.
// 0.2.0-preview7 (review finding NIT-5): the exception is the two LOADER-THREAD hooks in bordello.cpp, try_patch_fragment (through
// the Fragment::ReadHeader slot hook) and vb_read_hook: they run outside the script update and call wlog, whose WARN / ERROR lines
// also go to reshade::log::message (ReShade.log). Limits: since MIN-6 vb_read_hook WARNs at most once per session (the rest is
// counted and noted from 'present'); try_patch_fragment WARNs once per refused Bordello fragment (the
// Enemies or Sound fragment of a load whose values are not as expected: at most two per load). ReShade 6.8.0's log has no lock of its own [code: source/dll_log.cpp of the v6.8.0 tag,
// reshade::log::message: the line is formatted into a local std::string and written with ONE WriteFile on the shared handle (opened
// GENERIC_WRITE, FILE_FLAG_WRITE_THROUGH); source/addon.cpp ReShadeLogMessage first looks the add-on up in the loaded-add-on list
// (find_addon, no lock)]. What makes it safe from a loader thread: one WriteFile per line on a synchronous handle, which the Windows
// I/O manager serializes per file object, so lines do not interleave [inferred from the documented synchronous-I/O behaviour]; the
// unlocked list walk races only with add-ons being loaded or unloaded (ReShade's start-up and shutdown, not while the game streams a
// level) [code + inferred]. It allocates (std::string): fine on a loader thread (thread-safe heap), which is why only these hooks may
// log and the script / render hooks may not.
// =====================================================================================================
static Handler_fn g_tramp_setaggr = nullptr, g_tramp_setai = nullptr;
volatile LONG g_passive_live = 0;   // v0.2 enemy mood seen by the hooks: 0 off, 1 passive, 2 aggressive (hooks installed)
bool g_passive_hooks = false;       // all three patches in place
bool g_feat_passive_ok = false;     // signatures matched at start-up
bool g_passive_install_tried = false;
char g_passive_hook_msg[400] = "not installed yet (installs the first time the box is ticked)";
volatile LONG g_hk_aggr_calls = 0, g_hk_aggr_zeroed = 0, g_hk_ai_calls = 0, g_hk_ai_zeroed = 0, g_hk_eval_filtered = 0;
volatile LONG g_hk_ai_woken = 0, g_hk_eval_forced = 0; // v0.2 aggressive mode
// entities a hook changed, with the value they had, so unticking can restore them (drained in 'present')
volatile LONG g_hz_n = 0;
static uintptr_t g_hz[256];
static int32_t g_hz_val[256];

static const uint8_t kOrigSetAggressive[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14 };
static const uint8_t kOrigSetAIState[5] = { 0x55, 0x8B, 0xEC, 0x51, 0x51 };
static const uint8_t kOrigEvalRead[6] = { 0x8B, 0x40, 0x10, 0x8B, 0x40, 0x78 };

// 0.2.0-preview7 (MIN-8): script_list.h's memory policy inside a hook: hrd / hrdp / range_query with the hook's own region cache
struct CacheMem
{
	RCache &c;
	template <typename T> bool rd(uintptr_t a, T &v) { return hrd(c, a, v); }
	uintptr_t ptr(uintptr_t a) { return hrdp(c, a); }
	bool range(uintptr_t a, size_t n, bool write) { return range_query(a, n, write, &c); }
};

// element count / element i of a script list (layout of characterlib.GetPlayableCharacter 0x664DD8), through the hook's own region
// cache. 0.2.0-preview7 (MIN-8): wrappers around script_list.h; count cut to 1024, hlist_get checks the index.
int hlist_read(RCache &c, uintptr_t list, uintptr_t ti_global, uintptr_t *out, int max_out)
{
	CacheMem m{ c };
	return slist::read(m, list, ti_global, out, max_out, slist::Bound::cap1024());
}
static uintptr_t hlist_get(RCache &c, uintptr_t list, uintptr_t ti_global, int i)
{
	CacheMem m{ c };
	return slist::get(m, list, ti_global, i, slist::Bound::cap1024());
}

// Eligibility (plan D, same rule as passive_apply): a CharacterRoot, not in the playable list, no player
// controller, not a boss (types 35 / 25).
bool hk_eligible(RCache &c, uintptr_t e, uintptr_t &m)
{
	m = e ? hrdp(c, e + game::kEntMembers) : 0;
	if (!m)
		return false;
	const bool derived = hk_derives(c, e, hrdp(c, game::kClassCharacterRoot)); // build 10: the one class-parent walk (core.cpp)
	if (!derived || hrdp(c, m + game::kCR_PlayerCtrl) != 0)
		return false;
	int32_t type = -1;
	if (!hrd(c, m + game::kCR_CharacterType, type) || type == game::kCharType_TwilightLady || type == game::kCharType_Underboss)
		return false;
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	if (!clm)
		return false;
	uintptr_t pl[8];
	const int n = hlist_read(c, hrdp(c, clm + game::kCL_PlayableList), game::kEntityListTI, pl, 8);
	for (int i = 0; i < n; ++i)
		if (pl[i] == e)
			return false;
	return true;
}

// mode 1 (passive): any value but 0 -> 0. mode 2 (aggressive, v0.2): 0 -> 1 only.
static int hk_set_mood(RCache &c, uintptr_t e, int mode = 1)
{
	// build 8 (review A3): the mood word first (one read): with the cheat live nearly every entity already holds the target, so
	// the eligibility walk (class chain, player controller, type, playable list) runs only for the few that need the write
	uintptr_t m = e ? hrdp(c, e + game::kEntMembers) : 0;
	int32_t v = 0;
	if (!m || !hrd(c, m + game::kCR_StateOfMind, v) || (mode == 2 ? v != 0 : v == 0))
		return 0;
	if (!hk_eligible(c, e, m) || !range_query(m + game::kCR_StateOfMind, 4, true, &c))
		return 0;
	*reinterpret_cast<volatile int32_t *>(m + game::kCR_StateOfMind) = mode == 2 ? 1 : 0;
	const LONG i = InterlockedIncrement(&g_hz_n) - 1;
	if (i >= 0 && i < 256)
		g_hz[i] = e, g_hz_val[i] = v;
	return 1;
}
static int hk_zero(RCache &c, uintptr_t e) { return hk_set_mood(c, e, 1); }

static int hk_zero_list(RCache &c, uintptr_t list, int mode = 1)
{
	uintptr_t a[512];
	const int n = hlist_read(c, list, game::kEntityListTI, a, 512);
	int z = 0;
	for (int i = 0; i < n; ++i)
		z += hk_set_mood(c, a[i], mode);
	return z;
}

static int hk_zero_active(RCache &c, int mode = 1)
{
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	return clm ? hk_zero_list(c, hrdp(c, clm + game::kCL_ActiveList), mode) : 0;
}

// plan E: the character itself, its CharacterGroup (GroupManager.command_get_group 0x75DD84 layout), then
// the active list
static int passive_rezero(uintptr_t self)
{
	RCache c;
	c.n = 0;
	int z = hk_zero(c, self);
	const uintptr_t m = self ? hrdp(c, self + game::kEntMembers) : 0;
	int32_t gid = -1;
	if (m && hrd(c, m + game::kCR_GroupId, gid) && gid >= 0)
	{
		const uintptr_t gm = hrdp(c, hrdp(c, hrdp(c, game::kGroupLib) + game::kEntMembers));
		const uintptr_t groups = gm ? hrdp(c, hrdp(c, gm + game::kEntMembers)) : 0;
		const uintptr_t inner = groups ? hlist_get(c, groups, game::kGroupListTI, gid) : 0;
		if (inner)
			z += hk_zero_list(c, inner);
	}
	z += hk_zero_active(c);
	return z;
}

static uint32_t __cdecl setaggr_hook(void *ctx, void *args)
{
	const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf); // before: nested sends change g_self
	const uint32_t r = g_tramp_setaggr(ctx, args);
	InterlockedIncrement(&g_hk_aggr_calls);
	if (InterlockedCompareExchange(&g_passive_live, 0, 0) == 1) // aggressive mode: SetAggressive already writes 1
		InterlockedExchangeAdd(&g_hk_aggr_zeroed, passive_rezero(self));
	return r;
}

static uint32_t __cdecl setai_hook(void *ctx, void *args)
{
	const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf);
	const uint32_t r = g_tramp_setai(ctx, args);
	InterlockedIncrement(&g_hk_ai_calls);
	const LONG mode = InterlockedCompareExchange(&g_passive_live, 0, 0);
	if (mode == 1 || mode == 2)
	{
		RCache c;
		c.n = 0;
		const uintptr_t tm = self ? hrdp(c, self + game::kEntMembers) : 0;
		int z = tm ? hk_zero_list(c, hrdp(c, tm + game::kTAC_List), (int)mode) : 0;
		z += hk_zero_active(c, (int)mode);
		InterlockedExchangeAdd(mode == 2 ? &g_hk_ai_woken : &g_hk_ai_zeroed, z);
	}
	return r;
}

// plan C: stands in for 'mov eax,[eax+0x10]; mov eax,[eax+0x78]' in Enemy.Evaluate. Same two loads as the
// game's code (an invalid pointer there would have crashed the original too); it only changes what Evaluate
// sees, never the stored value.
extern "C" uint32_t __cdecl eval_mind_filter(uintptr_t cr)
{
	const uintptr_t m = *reinterpret_cast<const uint32_t *>(cr + game::kEntMembers);
	const uint32_t v = *reinterpret_cast<const uint32_t *>(m + game::kCR_StateOfMind);
	const LONG mode = InterlockedCompareExchange(&g_passive_live, 0, 0);
	if ((mode == 1 && v != 0) || (mode == 2 && v == 0))
	{
		RCache c;
		c.n = 0;
		uintptr_t mm = 0;
		if (hk_eligible(c, cr, mm))
		{
			InterlockedIncrement(mode == 1 ? &g_hk_eval_filtered : &g_hk_eval_forced);
			return mode == 1 ? 0 : 1;
		}
	}
	return v;
}
extern "C" void eval_thunk();
// entry: eax = CharacterRoot entity; must return the value in eax and keep ecx/edx (the next instruction
// 'test eax,eax' sets the flags again)
asm(".text\n"
	".globl _eval_thunk\n"
	"_eval_thunk:\n"
	"  pushl %ecx\n"
	"  pushl %edx\n"
	"  pushl %eax\n"
	"  call _eval_mind_filter\n"
	"  addl $4, %esp\n"
	"  popl %edx\n"
	"  popl %ecx\n"
	"  ret\n");

static void passive_patch_bytes(uint8_t pa[6], uint8_t pb[5], uint8_t pc[6])
{
	make_rel(pa, 0xE9, game::kSetAggressive, reinterpret_cast<uintptr_t>(&setaggr_hook));
	pa[5] = 0x90;
	make_rel(pb, 0xE9, game::kSetAIState, reinterpret_cast<uintptr_t>(&setai_hook));
	make_rel(pc, 0xE8, game::kEvalRead, reinterpret_cast<uintptr_t>(&eval_thunk));
	pc[5] = 0x90;
}

bool passive_feature_check(char *why, size_t why_size)
{
	return sig_check(game::kSigSetAggressive, why, why_size) && sig_check(game::kSigSetAIState, why, why_size) &&
		sig_check(game::kSigEvalRead, why, why_size);
}

// plan F: all three or none, from 'present' (game thread, outside the update), after the build check.
bool passive_hooks_install()
{
	char why[300];
	if (!passive_feature_check(why, sizeof(why)))
	{
		snprintf(g_passive_hook_msg, sizeof(g_passive_hook_msg), "NOT installed: %s. Only the per-frame write runs.", why);
		wlog(lvl::error, "Passive enemies: code hooks not installed: %s. The per-frame write (as v0.1.1) still runs.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_passive_hook_msg, sizeof(g_passive_hook_msg), "NOT installed: no memory for the trampolines.");
		wlog(lvl::error, "Passive enemies: VirtualAlloc for the trampolines failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	// trampolines: the stolen instructions, then a jump back behind them
	memcpy(t, kOrigSetAggressive, 6);
	make_rel(t + 6, 0xE9, reinterpret_cast<uintptr_t>(t + 6), game::kSetAggressive + game::kSetAggressiveStolen);
	memcpy(t + 16, kOrigSetAIState, 5);
	make_rel(t + 21, 0xE9, reinterpret_cast<uintptr_t>(t + 21), game::kSetAIState + game::kSetAIStateStolen);
	tramp_seal(t, 32);
	g_tramp_setaggr = reinterpret_cast<Handler_fn>(t);
	g_tramp_setai = reinterpret_cast<Handler_fn>(t + 16);

	uint8_t pa[6], pb[5], pc[6];
	passive_patch_bytes(pa, pb, pc);
	bool ok = code_write(game::kSetAggressive, kOrigSetAggressive, pa, 6);
	if (ok && !code_write(game::kSetAIState, kOrigSetAIState, pb, 5))
	{
		code_write(game::kSetAggressive, pa, kOrigSetAggressive, 6);
		ok = false;
	}
	if (ok && !code_write(game::kEvalRead, kOrigEvalRead, pc, 6))
	{
		code_write(game::kSetAIState, pb, kOrigSetAIState, 5);
		code_write(game::kSetAggressive, pa, kOrigSetAggressive, 6);
		ok = false;
	}
	if (!ok)
	{
		snprintf(g_passive_hook_msg, sizeof(g_passive_hook_msg), "NOT installed: a code write failed (see log). Only the per-frame write runs.");
		// build 8 (review A7): say "none left in place" only when it is true. A rollback write that fails too leaves that site holding
		// the add-on's complete jump: its hook is not live, so it passes straight through to the game; the next start's stale-hook
		// cleanup (AddonInit) puts it back. Until then a new install refuses (the site no longer holds the game's bytes).
		const int left = (code_holds(game::kSetAggressive, kOrigSetAggressive, 6) ? 0 : 1) + (code_holds(game::kSetAIState, kOrigSetAIState, 5) ? 0 : 1) +
			(code_holds(game::kEvalRead, kOrigEvalRead, 6) ? 0 : 1);
		if (left == 0)
			wlog(lvl::error, "Passive enemies: writing the code hooks failed; none left in place. The per-frame write still runs.");
		else
			wlog(lvl::error, "Passive enemies: writing the code hooks failed and %d site(s) could not be put back either: they pass through to the game "
				"(the hooks are off) and are put back at the next start. The per-frame write still runs.", left);
		return false;
	}
	g_passive_hooks = true;
	snprintf(g_passive_hook_msg, sizeof(g_passive_hook_msg), "code hooks installed (SetAggressive, SetAIState, Evaluate read)");
	wlog(lvl::info, "Passive enemies: code hooks installed: SetAggressive 0x677F3F -> 0x%08X (trampoline 0x%08X), "
		"SetAIState 0x852A28 -> 0x%08X (trampoline 0x%08X), Evaluate read 0x726216 -> call 0x%08X.",
		(unsigned)reinterpret_cast<uintptr_t>(&setaggr_hook), (unsigned)reinterpret_cast<uintptr_t>(t),
		(unsigned)reinterpret_cast<uintptr_t>(&setai_hook), (unsigned)reinterpret_cast<uintptr_t>(t + 16),
		(unsigned)reinterpret_cast<uintptr_t>(&eval_thunk));
	return true;
}

// plan G: put the original bytes back wherever a site still holds our patch (unload, or a stale patch found
// by AddonInit after a pinned reload). Returns the number of sites restored.
int passive_hooks_uninstall()
{
	InterlockedExchange(&g_passive_live, 0);
	uint8_t pa[6], pb[5], pc[6];
	passive_patch_bytes(pa, pb, pc);
	int restored = 0;
	if (code_restore(game::kEvalRead, pc, kOrigEvalRead, 6))
		++restored;
	if (code_restore(game::kSetAIState, pb, kOrigSetAIState, 5))
		++restored;
	if (code_restore(game::kSetAggressive, pa, kOrigSetAggressive, 6))
		++restored;
	g_passive_hooks = false;
	return restored;
}

// 'present': hand entities the hooks zeroed to passive_apply's save list (value 1 = aggressive), so
// unticking restores them like v0.1.1 did for the ones it zeroed itself.
void passive_merge_hook_saves(const uintptr_t *active, int n)
{
	LONG k = InterlockedExchange(&g_hz_n, 0);
	if (k > 256)
		k = 256;
	for (LONG i = 0; i < k; ++i)
	{
		const uintptr_t e = g_hz[i];
		if (!sorted_has(active, n, e))
			continue;
		bool saved = false;
		for (int j = 0; j < g_mind_saved_n && !saved; ++j)
			saved = g_mind_saved[j].entity == e;
		if (!saved && g_mind_saved_n < 512)
			g_mind_saved[g_mind_saved_n++] = saved_make(e, g_hz_val[i]);
	}
}

static SumState g_passive_sum;
void passive_log_summary(bool force)
{
	const LONG cur[7] = { g_hk_aggr_calls, g_hk_aggr_zeroed, g_hk_ai_calls, g_hk_ai_zeroed, g_hk_eval_filtered, g_hk_ai_woken, g_hk_eval_forced };
	LONG d[7];
	if (!sum_due(g_passive_sum, cur, force, d))
		return;
	// 'woken' (cur[5]) is printed before 'filtered' (cur[4]), as always
	wlog(lvl::info, "Enemy mood hooks since last summary: SetAggressive x%ld (%ld set back to passive), SetAIState x%ld (%ld set back, "
		"%ld woken), Evaluate reads filtered %ld (forced aggressive %ld).", d[0], d[1], d[2], d[3], d[5], d[4], d[6]);
}

// 0.2.0-preview6 ai_heroes group: the practice / dance gate and the react gate (the never-attack gates below ask it)
// [until 0.2.0-preview7 the header src/ai_gate.h, now part of hooks_enemy.cpp; review finding MIN-7]
// ai_gate.h - Watchmen Menu 0.2.0-preview6, ai_heroes group, hook side part 1 (s20/research_ai_heroes.md 1.2). Was included by
// watchmen_menu.cpp right before the never-attack section (it uses RCache / hrdp / hk_eligible / tramp_page / code_write /
// make_rel / sig_check from above it; the never-attack gates below it ask ai_gate_on() / ai_gate_tracked()).
//
//   * the practice / dance gate: while practice dummies or dancers exist, the four never-attack gates refuse THOSE enemies'
//     attack starts (the mood stays as chosen; other enemies are untouched), and the new react gate refuses their block / dodge /
//     counter reactions;
//   * the react gate: a pre-hook on Enemy.command_react_to_attack 0x721958 (6 stolen bytes, trampoline at tramp page +160).
//     Returning before the original equals the 'no reaction' paths the function already has [code].
// Hook rules as for every hook of the add-on: no log / ImGui / ReShade / engine calls, no allocation; counters only; a failed
// read lets the original run (fail open). The tracked list is written by the post-update phase (ai_game.h), on the game thread.

volatile LONG g_ai_gate_live = 0;             // 1 = tracked dummies / dancers exist (and not the Tutorial level)
volatile LONG g_ai_gate_n = 0;                // entries in g_ai_gate_ents
volatile uint32_t g_ai_gate_ents[64];         // CharacterRoot entities of the dummies / dancers
volatile LONG g_hk_ai_react = 0, g_hk_ai_atk = 0;
static volatile LONG g_hk_ai_react_calls = 0;

static bool ai_gate_on() { return InterlockedCompareExchange(&g_ai_gate_live, 0, 0) != 0; }
static bool ai_gate_tracked(uintptr_t cr)
{
	LONG n = InterlockedCompareExchange(&g_ai_gate_n, 0, 0);
	if (n > 64)
		n = 64;
	for (LONG i = 0; i < n; ++i)
		if (cr && g_ai_gate_ents[i] == (uint32_t)cr)
			return true;
	return false;
}

// ---------------------------------------------------------------- the react gate
static Handler_fn g_tramp_react = nullptr;
bool g_ai_react_hook = false, g_ai_feat_react = false, g_ai_react_tried = false;
char g_ai_react_msg[320] = "not installed yet (installs the first time practice mode or dancing is used)";
static const uint8_t kOrigEnemyReact[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x3C };

static uint32_t __cdecl ai_react_hook(void *ctx, void *args) // Enemy.command_react_to_attack(eAttacker), g_self = Enemy behaviour
{
	InterlockedIncrement(&g_hk_ai_react_calls);
	if (ai_gate_on())
	{
		RCache c;
		c.n = 0;
		uintptr_t m = 0;
		const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf);
		const uintptr_t bm = self ? hrdp(c, self + game::kEntMembers) : 0;
		const uintptr_t cr = bm ? hrdp(c, bm + game::kEnemy_Root) : 0;
		if (cr && ai_gate_tracked(cr) && hk_eligible(c, cr, m))
			return InterlockedIncrement(&g_hk_ai_react), 0;
	}
	return g_tramp_react(ctx, args);
}

static void ai_react_patch_bytes(uint8_t p[6])
{
	make_rel(p, 0xE9, game::kEnemyReact, reinterpret_cast<uintptr_t>(&ai_react_hook));
	p[5] = 0x90;
}

// from 'present' (game thread, outside the update), the first time practice / dance is used; trampoline at tramp page +160
bool ai_react_install()
{
	char why[300];
	if (!sig_check(game::kSigEnemyReact, why, sizeof(why)))
	{
		snprintf(g_ai_react_msg, sizeof(g_ai_react_msg), "NOT installed: %s", why);
		wlog(lvl::error, "Practice: react gate NOT installed: %s. Dummies may still block, dodge and counter.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_ai_react_msg, sizeof(g_ai_react_msg), "NOT installed: no memory for the trampoline");
		wlog(lvl::error, "Practice: react gate NOT installed: VirtualAlloc for the trampoline failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	uint8_t *tr = t + 160; // +0 .. +159 used by v0.1.2 .. preview5
	memcpy(tr, kOrigEnemyReact, 6);
	make_rel(tr + 6, 0xE9, reinterpret_cast<uintptr_t>(tr + 6), game::kEnemyReact + game::kEnemyReactStolen);
	tramp_seal(tr, 16);
	g_tramp_react = reinterpret_cast<Handler_fn>(tr);
	uint8_t p[6];
	ai_react_patch_bytes(p);
	if (!code_write(game::kEnemyReact, kOrigEnemyReact, p, 6))
	{
		snprintf(g_ai_react_msg, sizeof(g_ai_react_msg), "NOT installed: the code write failed (see log)");
		wlog(lvl::error, "Practice: react gate NOT installed: the code write at 0x721958 failed.");
		return false;
	}
	g_ai_react_hook = true;
	snprintf(g_ai_react_msg, sizeof(g_ai_react_msg), "installed (Enemy.command_react_to_attack 0x721958)");
	wlog(lvl::info, "Practice: react gate installed: Enemy.command_react_to_attack 0x721958 -> 0x%08X (trampoline 0x%08X).",
		(unsigned)reinterpret_cast<uintptr_t>(&ai_react_hook), (unsigned)reinterpret_cast<uintptr_t>(tr));
	return true;
}

// unload, or a stale patch found by AddonInit (before the build check)
int ai_react_uninstall()
{
	InterlockedExchange(&g_ai_gate_live, 0);
	uint8_t p[6];
	ai_react_patch_bytes(p);
	int restored = 0;
	if (code_restore(game::kEnemyReact, p, kOrigEnemyReact, 6))
		++restored;
	g_ai_react_hook = false;
	return restored;
}

// ---------------------------------------------------------------- 0.2.0-preview17: the sweep guard (TODO 1j)
// The hero's attack sweep calls CharacterRootLogic.command_sweep_target_detected(target, vector) 0x6879ED for what it touched, and
// the handler reads [[[[target +0x10] +0x144] +0x10] +0x1C] +0x10 unchecked. A dead body kept as a ragdoll ("Keep dead bodies as
// ragdolls") stays in the sweep after the game has torn the character down (+0x144 = 0) [measured: build 16 crash]. The guard
// returns before the handler when that chain is not readable, which is what the handler itself does for a target it skips (its
// own character): nothing is recorded. Installed the first time the ragdoll box is ticked; checks every call from then on.
static Handler_fn g_tramp_sweep = nullptr;
bool g_sweep_hook = false, g_feat_sweep = false;
volatile LONG g_hk_sweep_calls = 0, g_hk_sweep_skipped = 0;

static uint32_t __cdecl sweep_hook(void *ctx, void *args)
{
	InterlockedIncrement(&g_hk_sweep_calls);
	if (args)
	{
		RCache c;
		c.n = 0;
		const uintptr_t t = hrdp(c, reinterpret_cast<uintptr_t>(args));
		const uintptr_t m = t ? hrdp(c, t + game::kEntMembers) : 0;
		const uintptr_t a = m ? hrdp(c, m + game::kCR_SweepCtrl) : 0;
		const uintptr_t b = a ? hrdp(c, a + 0x10) : 0;
		const uintptr_t d = b ? hrdp(c, b + 0x1C) : 0;
		const uintptr_t e = d ? hrdp(c, d + 0x10) : 0;
		int32_t k = 0;
		if (!t || !e || !hrd(c, e + 0x9C, k))
			return InterlockedIncrement(&g_hk_sweep_skipped), 0;
	}
	return g_tramp_sweep(ctx, args);
}

static void sweep_patch_bytes(uint8_t p[6])
{
	make_rel(p, 0xE9, game::kSweepTarget, reinterpret_cast<uintptr_t>(&sweep_hook));
	p[5] = 0x90;
}

// from 'present' (game thread, outside the update); trampoline at tramp page +224
bool sweep_guard_install()
{
	if (g_sweep_hook)
		return true;
	char why[300];
	if (!sig_check(game::kSigSweepTarget, why, sizeof(why)))
	{
		wlog(lvl::error, "Ragdolls: sweep guard NOT installed: %s. A kept body the game has torn down can crash the game when an attack touches it.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		wlog(lvl::error, "Ragdolls: sweep guard NOT installed: VirtualAlloc for the trampoline failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	uint8_t *ts = t + 224; // +0 .. +223 used by v0.1.2 .. preview6
	memcpy(ts, game::kOrigSweepTarget, 6);
	make_rel(ts + 6, 0xE9, reinterpret_cast<uintptr_t>(ts + 6), game::kSweepTarget + game::kSweepTargetStolen);
	tramp_seal(ts, 16);
	g_tramp_sweep = reinterpret_cast<Handler_fn>(ts);
	uint8_t p[6];
	sweep_patch_bytes(p);
	if (!code_write(game::kSweepTarget, game::kOrigSweepTarget, p, 6))
	{
		wlog(lvl::error, "Ragdolls: sweep guard NOT installed: the code write at 0x6879ED failed.");
		return false;
	}
	g_sweep_hook = true;
	wlog(lvl::info, "Ragdolls: sweep guard installed: CharacterRootLogic.command_sweep_target_detected 0x6879ED -> 0x%08X (trampoline 0x%08X).",
		(unsigned)reinterpret_cast<uintptr_t>(&sweep_hook), (unsigned)reinterpret_cast<uintptr_t>(ts));
	return true;
}

// unload, or a stale patch found by AddonInit (before the build check)
int sweep_guard_uninstall()
{
	uint8_t p[6];
	sweep_patch_bytes(p);
	int restored = 0;
	if (code_restore(game::kSweepTarget, p, game::kOrigSweepTarget, 6))
		++restored;
	g_sweep_hook = false;
	return restored;
}

// ---------------------------------------------------------------- 0.2.0-preview18: variant shuffle
// CharacterModelCollection.command_get_model 0x66CA15 gives a spawning character the collection member with the lowest use count,
// the FIRST of them in list order, so a level's first Dominatrix is always Dominatrix_1, the second Dominatrix_2, ... and the same
// faces come back on every attempt [read from code, ENGINE_CONSTANTS.md section 8]. With the box on, when several outfit members
// (CharacterHeadModel) share the lowest count, this pre-hook draws one of them at random and raises the counts of the tied members
// listed before it by 1 for the duration of the game's own call, so the game's loop stops at the drawn one and does its own
// bookkeeping (count + 1 through the list's set op); the raised counts go back right after. A request for a specific member
// (iprioritymodel != 0), weapon collections, and a single least-used member go to the game's code untouched. No allocation, no
// engine call; counters only.
// 0.2.0-preview24: the same hook holds back the dancer outfits (members named Dancer_*, variant test 5 data) while "Allow enemies to wear
// dancer outfits" is off: their counts are raised by 1000 for the duration of the game's call, so its loop (which only takes counts
// below 1000) never stops at them, and they are left out of the shuffle's draw; the counts go back right after.
static Handler_fn g_tramp_gm = nullptr;
volatile LONG g_gm_hide = 0, g_hk_gm_hidden = 0;
// the outfit variants Dominatrix_11 .. _20 (variant tests 4 and 6) are held back the same way while "Allow variants" is off
volatile LONG g_gm_hide_var = 0, g_hk_gm_var_hidden = 0, g_hk_gm_var_seen = 0;

// "Dominatrix_<n>" with n >= 11 (the variant members; 1 .. 10 are the shipped outfits, Dominatrix_3 the restored one)
static bool gm_is_variant(const char *nb, size_t n)
{
	static const char kP[] = "Dominatrix_";
	if (n < sizeof(kP) + 1 || memcmp(nb, kP, sizeof(kP) - 1))
		return false;
	int v = 0, d = 0;
	for (size_t i = sizeof(kP) - 1; i < n && nb[i] >= '0' && nb[i] <= '9' && d < 3; ++i, ++d)
		v = v * 10 + (nb[i] - '0');
	return d > 0 && v >= 11;
}
bool g_gm_hook = false, g_feat_gm = false;
volatile LONG g_gm_live = 0, g_hk_gm_calls = 0, g_hk_gm_shuffled = 0, g_hk_gm_requested = 0;
// the largest outfit collection seen and, per list position, how many outfits were handed out from it (a collection of that size only):
// shows whether members 11 / 12 of a larger test collection are ever handed out
volatile LONG g_hk_gm_max_n = 0, g_hk_gm_at[kGmSlots] = {};
static uint32_t g_gm_rand = 0x9E3779B9u;

static uint32_t gm_next()
{
	uint32_t x = g_gm_rand; // xorshift32 (game thread only)
	x ^= x << 13, x ^= x >> 17, x ^= x << 5;
	return g_gm_rand = x ? x : 0x9E3779B9u;
}

static uint32_t __cdecl gm_hook(void *ctx, void *args)
{
	InterlockedIncrement(&g_hk_gm_calls);
	const bool shuf = InterlockedCompareExchange(&g_gm_live, 0, 0) != 0, hide = InterlockedCompareExchange(&g_gm_hide, 0, 0) != 0;
	const bool hide_v = InterlockedCompareExchange(&g_gm_hide_var, 0, 0) != 0;
	if ((!shuf && !hide && !hide_v) || !args)
		return g_tramp_gm(ctx, args);
	RCache c;
	c.n = 0;
	int32_t req = 0;
	if (!hrd(c, reinterpret_cast<uintptr_t>(args) + 4, req))
		return g_tramp_gm(ctx, args);
	if (req != 0)
		return InterlockedIncrement(&g_hk_gm_requested), g_tramp_gm(ctx, args);
	const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf);
	const uintptr_t cm = self ? hrdp(c, self + game::kEntMembers) : 0;
	if (!cm)
		return g_tramp_gm(ctx, args);
	uintptr_t mem[32], cnt[32];
	const uintptr_t clist = hrdp(c, cm + game::kCMC_UseCounts);
	const int nm = hlist_read(c, hrdp(c, cm + game::kCMC_Members), game::kEntityListTI, mem, 32);
	const int nc = hlist_read(c, clist, game::kIntListTI, cnt, 32);
	if (nm < 2 || nc != nm)
		return g_tramp_gm(ctx, args);
	const uintptr_t chm = hrdp(c, game::kClassCharacterHeadModel);
	bool dancer[32] = {}; // held back: a dancer while dancers are held back, or a variant 11 .. 20 while variants are
	int nd = 0, nvar = 0, nvar_held = 0;
	for (int i = 0; i < nm; ++i)
	{
		if (!mem[i] || !hk_derives(c, mem[i], chm))
			return g_tramp_gm(ctx, args); // not an outfit collection (weapons): the game's own pick
		const uintptr_t np = (hide || hide_v) ? hrdp(c, mem[i] + game::kEntName) : 0;
		if (!np)
			continue;
		char nb[16] = {};
		size_t got = 0;
		for (; got < sizeof(nb) - 1; ++got) // byte by byte: a short name near the end of a page must not fail the whole read
			if (!hrd(c, np + got, nb[got]) || !nb[got])
				break;
		const bool is_dancer = got >= 7 && !memcmp(nb, "Dancer_", 7), is_variant = gm_is_variant(nb, got);
		nvar += is_variant ? 1 : 0;
		if ((hide && is_dancer) || (hide_v && is_variant))
			dancer[i] = true, ++nd, nvar_held += is_variant ? 1 : 0;
	}
	if (nvar > (int)g_hk_gm_var_seen)
		InterlockedExchange(&g_hk_gm_var_seen, nvar);
	if (nd == nm)
		return g_tramp_gm(ctx, args); // nothing but dancers: the game's own pick
	int32_t lo = 0x7FFFFFFF;
	for (int i = 0; i < nm; ++i)
		if (!dancer[i])
			lo = (int32_t)cnt[i] < lo ? (int32_t)cnt[i] : lo;
	int tie[32], nt = 0;
	for (int i = 0; i < nm; ++i)
		if (!dancer[i] && (int32_t)cnt[i] == lo)
			tie[nt++] = i;
	if (lo >= 1000) // counts the game's loop would not take (it starts at 1000)
		return g_tramp_gm(ctx, args);
	const int pick = (!shuf || nt < 2) ? tie[0] : tie[gm_next() % (uint32_t)nt];
	if (nm > (int)g_hk_gm_max_n)
	{
		for (int i = 0; i < kGmSlots; ++i)
			InterlockedExchange(&g_hk_gm_at[i], 0);
		InterlockedExchange(&g_hk_gm_max_n, nm);
	}
	if (nm == (int)g_hk_gm_max_n && pick < kGmSlots)
		InterlockedIncrement(&g_hk_gm_at[pick]);
	if ((!shuf || nt < 2) && nd == 0) // one least-used member and no dancer to hold back: the game's own pick (the same one)
		return g_tramp_gm(ctx, args);
	// the element array of the use counts, writable (the game's own layout: slots per element from the list type)
	CacheMem m{ c };
	int32_t slots = 0;
	const uintptr_t arr = slist::slots_of(m, game::kIntListTI, slots) ? slist::array_of(m, clist) : 0;
	if (!arr || !range_query(arr, (size_t)nm * (size_t)slots * 4, true, &c))
		return g_tramp_gm(ctx, args);
	int raised[32], nr = 0;
	for (int k = 0; shuf && k < nt && tie[k] < pick; ++k)
	{
		volatile int32_t *p = reinterpret_cast<volatile int32_t *>(arr + (uintptr_t)tie[k] * (uintptr_t)slots * 4);
		*p = *p + 1;
		raised[nr++] = tie[k];
	}
	int held[32], nh = 0;
	for (int i = 0; i < nm; ++i)
		if (dancer[i])
		{
			volatile int32_t *p = reinterpret_cast<volatile int32_t *>(arr + (uintptr_t)i * (uintptr_t)slots * 4);
			*p = *p + 1000;
			held[nh++] = i;
		}
	const uint32_t r = g_tramp_gm(ctx, args);
	// the set op writes in place [read from code: op 0xB at 0x66CBBA]; the array is checked again before the counts go back
	const uintptr_t arr2 = slist::array_of(m, clist);
	if (arr2 == arr)
	{
		for (int k = 0; k < nr; ++k)
		{
			volatile int32_t *p = reinterpret_cast<volatile int32_t *>(arr + (uintptr_t)raised[k] * (uintptr_t)slots * 4);
			*p = *p - 1;
		}
		for (int k = 0; k < nh; ++k)
		{
			volatile int32_t *p = reinterpret_cast<volatile int32_t *>(arr + (uintptr_t)held[k] * (uintptr_t)slots * 4);
			*p = *p - 1000;
		}
	}
	if (pick != tie[0])
		InterlockedIncrement(&g_hk_gm_shuffled);
	if (nh > nvar_held)
		InterlockedIncrement(&g_hk_gm_hidden);
	if (nvar_held)
		InterlockedIncrement(&g_hk_gm_var_hidden);
	return r;
}

static void gm_patch_bytes(uint8_t p[8])
{
	make_rel(p, 0xE9, game::kGetModel, reinterpret_cast<uintptr_t>(&gm_hook));
	p[5] = p[6] = p[7] = 0x90;
}

// from 'present' (game thread, outside the update), the first time the box is ticked; trampoline at tramp page +240
bool gm_hook_install()
{
	if (g_gm_hook)
		return true;
	char why[300];
	if (!sig_check(game::kSigGetModel, why, sizeof(why)))
	{
		wlog(lvl::error, "Variant shuffle NOT installed: %s.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		wlog(lvl::error, "Variant shuffle NOT installed: VirtualAlloc for the trampoline failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	g_gm_rand ^= (uint32_t)GetTickCount64() ^ (uint32_t)GetCurrentProcessId() << 16;
	if (!g_gm_rand)
		g_gm_rand = 0x9E3779B9u;
	uint8_t *tg = t + 240; // +0 .. +239 used by v0.1.2 .. preview17
	memcpy(tg, game::kOrigGetModel, 8);
	make_rel(tg + 8, 0xE9, reinterpret_cast<uintptr_t>(tg + 8), game::kGetModel + game::kGetModelStolen);
	tramp_seal(tg, 16);
	g_tramp_gm = reinterpret_cast<Handler_fn>(tg);
	uint8_t p[8];
	gm_patch_bytes(p);
	if (!code_write(game::kGetModel, game::kOrigGetModel, p, 8))
	{
		wlog(lvl::error, "Variant shuffle NOT installed: the code write at 0x66CA15 failed.");
		return false;
	}
	g_gm_hook = true;
	wlog(lvl::info, "Variant shuffle: hook installed: CharacterModelCollection.command_get_model 0x66CA15 -> 0x%08X (trampoline 0x%08X).",
		(unsigned)reinterpret_cast<uintptr_t>(&gm_hook), (unsigned)reinterpret_cast<uintptr_t>(tg));
	return true;
}

int gm_hook_uninstall()
{
	InterlockedExchange(&g_gm_live, 0);
	uint8_t p[8];
	gm_patch_bytes(p);
	int restored = 0;
	if (code_restore(game::kGetModel, p, game::kOrigGetModel, 8))
		++restored;
	g_gm_hook = false;
	return restored;
}

// "N members, handed out 3 3 2 ..." for the largest outfit collection seen (empty text before the first pick)
void gm_positions(char *out, size_t n)
{
	out[0] = 0;
	const int nm = (int)InterlockedCompareExchange(&g_hk_gm_max_n, 0, 0);
	if (nm <= 0 || !n)
		return;
	int w = snprintf(out, n, "%d members, handed out by position:", nm);
	for (int i = 0; i < nm && i < kGmSlots && w > 0 && (size_t)w < n; ++i)
		w += snprintf(out + w, n - (size_t)w, " %ld", (long)InterlockedCompareExchange(&g_hk_gm_at[i], 0, 0));
}

// ---------------------------------------------------------------- 0.2.0-preview19: outfit log (read only, TODO 1k)
// Each outfit copy at a spawn (0x69CF11 -> 0x4B5FF7) goes through gm_outfit_call, which notes the visual and the member in a ring and
// calls the game's function unchanged. 'present' logs one line per spawn while the box is ticked: the member's name, the head index,
// the names the visual took (head names are blanked by the game) and its texture-sheet description. Nothing is written to the game.
struct OutfitRec { uintptr_t visual, member; };
static OutfitRec g_of_ring[64];
static volatile LONG g_of_w = 0;
static LONG g_of_r = 0;
bool g_of_hook = false, g_feat_of = false, g_of_want = false;
LONG g_idle_wake0 = 0, g_idle_woken_last = 0;
volatile LONG g_of_live = 0, g_hk_of_calls = 0;
using OutfitCopy_fn = void(__fastcall *)(void *visual, void *edx, void *pmember);

static void __fastcall gm_outfit_call(void *visual, void *edx, void *pmember)
{
	(void)edx;
	InterlockedIncrement(&g_hk_of_calls);
	if (pmember) // noted whenever installed (the NPC overlay names outfits from it); logged only with the box
	{
		RCache c;
		c.n = 0;
		uintptr_t m = 0;
		if (hrd(c, reinterpret_cast<uintptr_t>(pmember), m))
		{
			const LONG w = InterlockedIncrement(&g_of_w) - 1;
			g_of_ring[w & 63] = { reinterpret_cast<uintptr_t>(visual), m };
		}
	}
	reinterpret_cast<OutfitCopy_fn>(game::kOutfitCopy)(visual, nullptr, pmember);
}

static void of_patch_bytes(uint8_t p[5]) { make_rel(p, 0xE8, game::kOutfitCall, reinterpret_cast<uintptr_t>(&gm_outfit_call)); }

bool of_hook_install()
{
	if (g_of_hook)
		return true;
	char why[300];
	if (!sig_check(game::kSigOutfitCall, why, sizeof(why)))
	{
		wlog(lvl::error, "Outfit log NOT installed: %s.", why);
		return false;
	}
	pin_self();
	uint8_t p[5];
	of_patch_bytes(p);
	if (!code_write(game::kOutfitCall, game::kOrigOutfitCall, p, 5))
	{
		wlog(lvl::error, "Outfit log NOT installed: the code write at 0x69CF11 failed.");
		return false;
	}
	g_of_r = InterlockedCompareExchange(&g_of_w, 0, 0);
	g_of_hook = true;
	wlog(lvl::info, "Outfit log: call at 0x69CF11 (command_set_override_model -> 0x4B5FF7) now goes through 0x%08X (read only).",
		(unsigned)reinterpret_cast<uintptr_t>(&gm_outfit_call));
	return true;
}

int of_hook_uninstall()
{
	InterlockedExchange(&g_of_live, 0);
	uint8_t p[5];
	of_patch_bytes(p);
	const int r = code_restore(game::kOutfitCall, p, game::kOrigOutfitCall, 5) ? 1 : 0;
	g_of_hook = false;
	return r;
}

// visual -> member of the last 128 spawns seen (the NPC overlay's outfit name)
static OutfitRec g_of_map[128];
static int g_of_map_next = 0;
uintptr_t of_member_of(uintptr_t visual)
{
	for (const OutfitRec &r : g_of_map)
		if (r.visual == visual && visual)
			return r.member;
	return 0;
}

// 'present': notes each spawn's visual -> member; with the box, one log line per spawn (a ring overrun is said once per drain)
void of_drain()
{
	const LONG w = InterlockedCompareExchange(&g_of_w, 0, 0);
	const bool logging = InterlockedCompareExchange(&g_of_live, 0, 0) != 0;
	if (w - g_of_r > 64)
	{
		if (logging)
			wlog(lvl::info, "Outfit log: %ld spawn(s) not shown (more than 64 between two frames).", (long)(w - g_of_r - 64));
		g_of_r = w - 64;
	}
	for (; g_of_r != w; ++g_of_r)
	{
		const OutfitRec r = g_of_ring[g_of_r & 63];
		bool known = false;
		for (OutfitRec &q : g_of_map)
			if (q.visual == r.visual)
				q.member = r.member, known = true;
		if (!known)
			g_of_map[g_of_map_next] = r, g_of_map_next = (g_of_map_next + 1) & 127;
		if (!logging)
			continue;
		char name[96] = "?";
		rd_cstr(rdp(r.member + game::kEntName), name, sizeof(name));
		const uintptr_t vm = members_of(r.visual), hc = vm ? rdp(vm + game::kCV_HeadCtrlMember) : 0, hm = hc ? members_of(hc) : 0;
		int32_t head = -1;
		if (!hm || !rd(hm + game::kHC_HeadIndex, head))
			head = -1;
		static Names nm;
		read_names(r.visual, nm);
		std::string t;
		for (int i = 0; i < nm.n; ++i)
		{
			if (!nm.s[i][0])
				continue;
			char b[128];
			snprintf(b, sizeof(b), "%s[%d] %s", t.empty() ? "" : ", ", i, base_name(nm.s[i]));
			t += b;
		}
		uint32_t dl = 0;
		char desc[1100] = "";
		if (rd(r.visual + game::kBM_DescLen, dl) && dl)
			rd_cstr(rdp(r.visual + game::kBM_DescPtr), desc, sizeof(desc));
		wlog(lvl::info, "Outfit at spawn: %s (member 0x%08X, visual 0x%08X), head index %d; %d slots: %s; sheets: %s", name, (unsigned)r.member,
			(unsigned)r.visual, (int)head, nm.n, t.empty() ? "none" : t.c_str(), desc[0] ? desc : "none");
	}
}

#ifdef WM_SELFTEST
extern "C" __declspec(dllexport) void wm_test_gm_seed(uint32_t s) { g_gm_rand = s ? s : 0x9E3779B9u; }
#endif

// =====================================================================================================
// preview5: "Enemies never attack" (s19/spec_never_attack.md). Four pre-hooks at the points where an enemy STARTS an
// attack; for an eligible enemy (hk_eligible: CharacterRoot, not playable, no player controller, not Twilight Lady 35 /
// Underboss 25) each returns before the original runs, which equals a "no" path the original already has [code]:
//   D CombatOrchestrator.command_request_attack 0x6E5CA7  (already queued -> return)    attacker = [args+0]
//   A AttackEnemy.command_may_attack 0x600246             (AILib.MayAttack == 0 -> return) attacker = [[g_self+0x10]+0]
//   B CharacterRoot.command_delayed_counter_attack 0x68FE34 (placeholder -> ret)          attacker = g_self
//   C CharacterRootLogic.ExecuteAttack 0x68B351          (_tstatedisallowattack -> return) attacker = [[g_self+0x10]+0x3C]
// m_iStateOfMind, forced states, triggers and movement are never touched, so scripted fights (the Bordello library
// jumpers) play as normal. Off in the Tutorial level. All four or none, installed from 'present' the first time the mode
// is chosen, then gated by g_noatk_live; no game data is written. A failed read inside the check lets the attack through.
// Hook rules as for the passive hooks: no ImGui / ReShade / log / engine calls, no allocation; counters only.
// =====================================================================================================
static Handler_fn g_tramp_req = nullptr, g_tramp_may = nullptr, g_tramp_dc = nullptr, g_tramp_exec = nullptr;
volatile LONG g_noatk_live = 0;       // 1 = mode "never attack" + hooks installed + not the Tutorial level
bool g_noatk_hooks = false, g_feat_noatk_ok = false, g_noatk_install_tried = false;
bool g_noatk_tutorial_logged = false;
char g_noatk_msg[400] = "not installed yet (installs the first time 'Never attack' is chosen)";
volatile LONG g_hk_na_req = 0, g_hk_na_grant = 0, g_hk_na_counter = 0, g_hk_na_exec = 0;
static const uint8_t kOrigReqAttack[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24 };
static const uint8_t kOrigMayAttack[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x24 };
static const uint8_t kOrigDelayedCounter[5] = { 0xA1, 0x9C, 0x2D, 0xE1, 0x00 };
static const uint8_t kOrigExecuteAttack[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x30 };

volatile LONG g_hk_na_partner = 0; // build 11: attack starts of the AI partner refused ("Partner never attacks")
volatile LONG g_hk_na_partner_pass = 0; // 0.2.0-preview15 (review MINOR-10): his forced attacks and paired moves let through
static bool pair_state(RCache &c, uintptr_t e);
// forced: ExecuteAttack's tForceAllow (hook C) was set
static bool na_refuse(RCache &c, uintptr_t cr, bool forced = false)
{
	uintptr_t m = 0;
	const LONG pe = InterlockedCompareExchange(&g_ai_partner_noatk_e, 0, 0);
	if (cr && pe && (LONG)cr == pe)
	{
		// 0.2.0-preview15 (review MINOR-10): a forced attack (a script wants it to land) and his half of a paired move with the
		// player (a double-team finisher) go through, so a sequence that waits for them cannot stall
		if (forced || pair_state(c, cr))
			return InterlockedIncrement(&g_hk_na_partner_pass), false;
		return InterlockedIncrement(&g_hk_na_partner), true;
	}
	if (!cr || !hk_eligible(c, cr, m))
		return false;
	if (InterlockedCompareExchange(&g_noatk_live, 0, 0))
		return true;
	// 0.2.0-preview6 ai_heroes group: practice dummies / dancers only (other enemies follow the mood as chosen)
	return ai_gate_tracked(cr) && (InterlockedIncrement(&g_hk_ai_atk), true);
}
static bool na_gate_open() // 0.2.0-preview6; build 11: also while the AI partner's attacks are refused
{
	return InterlockedCompareExchange(&g_noatk_live, 0, 0) || ai_gate_on() || InterlockedCompareExchange(&g_ai_partner_noatk_e, 0, 0) != 0;
}
static uint32_t __cdecl na_req_hook(void *ctx, void *args) // D: command_request_attack(eCharacterRoot, eBehavior)
{
	if (na_gate_open() && args)
	{
		RCache c;
		c.n = 0;
		if (na_refuse(c, hrdp(c, reinterpret_cast<uintptr_t>(args))))
			return InterlockedIncrement(&g_hk_na_req), 0;
	}
	return g_tramp_req(ctx, args);
}
static uint32_t __cdecl na_may_hook(void *ctx, void *args) // A: AttackEnemy.command_may_attack
{
	if (na_gate_open())
	{
		RCache c;
		c.n = 0;
		const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf);
		const uintptr_t m = self ? hrdp(c, self + game::kEntMembers) : 0;
		if (m && na_refuse(c, hrdp(c, m + game::kAE_CharacterRoot)))
			return InterlockedIncrement(&g_hk_na_grant), 0;
	}
	return g_tramp_may(ctx, args);
}
static uint32_t __cdecl na_dc_hook(void *ctx, void *args) // B: CharacterRoot.command_delayed_counter_attack(nDelay, eTarget)
{
	if (na_gate_open())
	{
		RCache c;
		c.n = 0;
		if (na_refuse(c, *reinterpret_cast<volatile uint32_t *>(game::kGSelf)))
			return InterlockedIncrement(&g_hk_na_counter), 0;
	}
	return g_tramp_dc(ctx, args);
}
static uint32_t __cdecl na_exec_hook(void *ctx, void *args) // C: CharacterRootLogic.ExecuteAttack(iAttackType, tForceAllow)
{
	if (na_gate_open())
	{
		RCache c;
		c.n = 0;
		const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf);
		const uintptr_t m = self ? hrdp(c, self + game::kEntMembers) : 0;
		int32_t force = 0; // args: iAttackType, tForceAllow
		if (args)
			hrd(c, reinterpret_cast<uintptr_t>(args) + 4, force);
		if (m && na_refuse(c, hrdp(c, m + game::kCRL_CharacterRoot), force != 0))
			return InterlockedIncrement(&g_hk_na_exec), 0;
	}
	return g_tramp_exec(ctx, args);
}

static void noatk_patch_bytes(uint8_t pd[6], uint8_t pa[6], uint8_t pb[5], uint8_t pc[6])
{
	make_rel(pd, 0xE9, game::kReqAttack, reinterpret_cast<uintptr_t>(&na_req_hook));
	pd[5] = 0x90;
	make_rel(pa, 0xE9, game::kMayAttack, reinterpret_cast<uintptr_t>(&na_may_hook));
	pa[5] = 0x90;
	make_rel(pb, 0xE9, game::kDelayedCounter, reinterpret_cast<uintptr_t>(&na_dc_hook));
	make_rel(pc, 0xE9, game::kExecuteAttack, reinterpret_cast<uintptr_t>(&na_exec_hook));
	pc[5] = 0x90;
}

bool noatk_feature_check(char *why, size_t why_size)
{
	return sig_check(game::kSigReqAttack, why, why_size) && sig_check(game::kSigMayAttack, why, why_size) &&
		sig_check(game::kSigDelayedCounter, why, why_size) && sig_check(game::kSigExecuteAttack, why, why_size);
}

// all four or none, from 'present' (game thread, outside the update); trampolines at tramp page +96 .. +159 (never freed)
bool noatk_hooks_install()
{
	char why[300];
	if (!noatk_feature_check(why, sizeof(why)))
	{
		snprintf(g_noatk_msg, sizeof(g_noatk_msg), "NOT installed: %s. 'Never attack' does nothing", why);
		wlog(lvl::error, "Never attack: hooks NOT installed: %s. The mode does nothing; the rest works.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_noatk_msg, sizeof(g_noatk_msg), "NOT installed: no memory for the trampolines");
		wlog(lvl::error, "Never attack: hooks NOT installed: VirtualAlloc for the trampolines failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	uint8_t *td = t + 96, *ta = t + 112, *tb = t + 128, *tc = t + 144;
	memcpy(td, kOrigReqAttack, 6);
	make_rel(td + 6, 0xE9, reinterpret_cast<uintptr_t>(td + 6), game::kReqAttack + game::kReqAttackStolen);
	memcpy(ta, kOrigMayAttack, 6);
	make_rel(ta + 6, 0xE9, reinterpret_cast<uintptr_t>(ta + 6), game::kMayAttack + game::kMayAttackStolen);
	memcpy(tb, kOrigDelayedCounter, 5);
	make_rel(tb + 5, 0xE9, reinterpret_cast<uintptr_t>(tb + 5), game::kDelayedCounter + game::kDelayedCounterStolen);
	memcpy(tc, kOrigExecuteAttack, 6);
	make_rel(tc + 6, 0xE9, reinterpret_cast<uintptr_t>(tc + 6), game::kExecuteAttack + game::kExecuteAttackStolen);
	tramp_seal(td, 64);
	g_tramp_req = reinterpret_cast<Handler_fn>(td);
	g_tramp_may = reinterpret_cast<Handler_fn>(ta);
	g_tramp_dc = reinterpret_cast<Handler_fn>(tb);
	g_tramp_exec = reinterpret_cast<Handler_fn>(tc);
	uint8_t pd[6], pa[6], pb[5], pc[6];
	noatk_patch_bytes(pd, pa, pb, pc);
	int done = 0;
	bool ok = code_write(game::kReqAttack, kOrigReqAttack, pd, 6);
	if (ok) ++done, ok = code_write(game::kMayAttack, kOrigMayAttack, pa, 6);
	if (ok) ++done, ok = code_write(game::kDelayedCounter, kOrigDelayedCounter, pb, 5);
	if (ok) ++done, ok = code_write(game::kExecuteAttack, kOrigExecuteAttack, pc, 6);
	if (!ok)
	{
		// put back every site already written, in reverse order
		if (done >= 3) code_write(game::kDelayedCounter, pb, kOrigDelayedCounter, 5);
		if (done >= 2) code_write(game::kMayAttack, pa, kOrigMayAttack, 6);
		if (done >= 1) code_write(game::kReqAttack, pd, kOrigReqAttack, 6);
		snprintf(g_noatk_msg, sizeof(g_noatk_msg), "NOT installed: a code write failed (see log). 'Never attack' does nothing");
		const CodeSite cs[] = { { game::kReqAttack, kOrigReqAttack, 6 }, { game::kMayAttack, kOrigMayAttack, 6 },
			{ game::kDelayedCounter, kOrigDelayedCounter, 5 }, { game::kExecuteAttack, kOrigExecuteAttack, 6 } };
		char lb[200];
		wlog(lvl::error, "Never attack: writing the hooks failed after %d of 4; %s. The mode does nothing.", done,
			code_left_text(code_sites_left(cs, 4), true, lb, sizeof(lb)));
		return false;
	}
	g_noatk_hooks = true;
	snprintf(g_noatk_msg, sizeof(g_noatk_msg), "installed (request_attack, may_attack, delayed_counter, ExecuteAttack)");
	wlog(lvl::info, "Never attack: hooks installed: request_attack 0x6E5CA7, may_attack 0x600246, delayed_counter 0x68FE34, "
		"ExecuteAttack 0x68B351 (trampolines 0x%08X..0x%08X).", (unsigned)reinterpret_cast<uintptr_t>(td), (unsigned)reinterpret_cast<uintptr_t>(tc + 15));
	return true;
}

// unload, or a stale patch found by AddonInit (before the build check): original bytes back where a site holds our jump
int noatk_hooks_uninstall()
{
	InterlockedExchange(&g_noatk_live, 0);
	uint8_t pd[6], pa[6], pb[5], pc[6];
	noatk_patch_bytes(pd, pa, pb, pc);
	int restored = 0;
	if (code_restore(game::kExecuteAttack, pc, kOrigExecuteAttack, 6))
		++restored;
	if (code_restore(game::kDelayedCounter, pb, kOrigDelayedCounter, 5))
		++restored;
	if (code_restore(game::kMayAttack, pa, kOrigMayAttack, 6))
		++restored;
	if (code_restore(game::kReqAttack, pd, kOrigReqAttack, 6))
		++restored;
	g_noatk_hooks = false;
	return restored;
}

static SumState g_noatk_sum;
void noatk_log_summary(bool force)
{
	const LONG cur[4] = { g_hk_na_req, g_hk_na_grant, g_hk_na_counter, g_hk_na_exec };
	LONG d[4];
	if (!sum_due(g_noatk_sum, cur, force, d))
		return;
	wlog(lvl::info, "Never-attack hooks since last summary: requests refused %ld, grants refused %ld, counters refused %ld, attack starts refused %ld.",
		d[0], d[1], d[2], d[3]);
}

// =====================================================================================================
// v0.2 combat (spec B section 1): one pre-hook on CharacterRoot.DecreaseHealth 0x695632.
// It scales the damage argument (args+4) by a factor chosen from the victim's category, calls the original through
// a trampoline, then puts the argument back, so the caller's block is exactly as it was (rage gained from a hit
// stays based on the unscaled damage). No game value is written that would need an undo. Every protection inside
// the original (invulnerable, damage state, Underboss clamp, AI-partner floor, min health) still applies.
// 0x695632 is also a CORE build signature: a stale patch from an earlier pinned load is restored in AddonInit
// BEFORE check_build().
// Hook rules as for the other hooks: no ImGui / ReShade / log / engine calls, no allocation; counters only.
// =====================================================================================================
static Handler_fn g_tramp_dh = nullptr;
volatile LONG g_dmg_live = 0;                       // 1 = hook installed and at least one combat option active
static volatile LONG g_dmg_hero_bits = (LONG)kF32One, g_dmg_partner_bits = (LONG)kF32One, // floats as bits (1.0f; build 8 A9: named)
	g_dmg_enemy_bits = (LONG)kF32One, g_dmg_ehealth_bits = (LONG)kF32One;
static volatile LONG g_dmg_onehit = 0, g_dmg_bosses = 0;
volatile LONG g_hk_dh_calls = 0, g_hk_dh_scaled = 0, g_hk_dh_kills = 0, g_hk_dh_boss_skip = 0;
// preview5 (s19/spec_physics.md 2.1): the game's own kill damage passes unscaled; the pair guard
static volatile LONG g_dmg_inpairs = 0;      // "Also during them" (onehit_in_pairs)
volatile LONG g_hk_dh_gamekill = 0, g_hk_dh_pair_skip = 0;
DhRec g_dh_ring[16];
volatile LONG g_dh_ring_n = 0;
bool g_dmg_hooks = false, g_feat_dmg_ok = false, g_dmg_install_tried = false;
char g_dmg_msg[400] = "not installed yet (installs the first time a combat option leaves its default)";
static const uint8_t kOrigDhEntry[5] = { 0x55, 0x8D, 0x6C, 0x24, 0x90 };

enum class Cat { other, hero, partner, boss, enemy };

static float bits_to_f(LONG b) { float f; memcpy(&f, &b, 4); return f; }
static LONG f_to_bits(float f) { LONG b; memcpy(&b, &f, 4); return b; }

// victim category (spec B 1.4). self = the victim (g_self read at hook entry). Any failed read -> other (untouched).
static Cat dh_category(RCache &c, uintptr_t self, uintptr_t inflictor, bool &hero_inflictor, bool *victim_playable = nullptr)
{
	hero_inflictor = false;
	if (victim_playable)
		*victim_playable = false;
	const uintptr_t m = self ? hrdp(c, self + game::kEntMembers) : 0;
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	if (!m || !clm)
		return Cat::other;
	uintptr_t pl[8];
	const int n = hlist_read(c, hrdp(c, clm + game::kCL_PlayableList), game::kEntityListTI, pl, 8);
	bool in = false;
	for (int i = 0; i < n; ++i)
	{
		in |= pl[i] == self;
		hero_inflictor |= inflictor && pl[i] == inflictor;
	}
	if (victim_playable)
		*victim_playable = in;
	uint32_t ctrl = 0;
	if (!hrd(c, m + game::kCR_PlayerCtrl, ctrl))
		return Cat::other;
	const uintptr_t dm = hrdp(c, hrdp(c, m + game::kCR_Def) + game::kEntMembers);
	if (in)
	{
		if (ctrl)
			return Cat::hero; // human controlled (both heroes in co-op)
		const int ap = hk_ai_partner(c, m); // build 10: the one copy of the IsAIPartner rule (core.cpp); ctrl is 0 here
		if (ap < 0)
			return Cat::other;
		return ap ? Cat::partner : Cat::boss; // = IsAIPartner; else versus opponent
	}
	if (ctrl)
		return Cat::other;
	int32_t type = -1, dtype = -1;
	if (!hrd(c, m + game::kCR_CharacterType, type) || !dm || !hrd(c, dm + game::kDef_Type, dtype))
		return Cat::other;
	if (type == game::kCharType_Underboss || type == game::kCharType_TwilightLady || dtype == game::kCharType_Underboss) // build 8 (A9): was 0x19
		return Cat::boss;
	return Cat::enemy;
}

// preview5 (spec P 2.1): a paired or placed move = physics state 3 (ABS_ANIMATION) or a DCC joint partner (_edccother)
// on either character. Reads through the hook's region cache; a failed read counts as "not paired".
static bool pair_state(RCache &c, uintptr_t e)
{
	const uintptr_t m = e ? hrdp(c, e + game::kEntMembers) : 0;
	const uintptr_t pm = m ? hrdp(c, hrdp(c, m + game::kCR_Physics) + game::kEntMembers) : 0;
	if (!pm)
		return false;
	int32_t st = -1;
	return (hrd(c, pm + game::kCP_State, st) && st == 3) || hrdp(c, pm + game::kCP_DccOther) != 0;
}

// one-hit kill amount (spec P 2.1): the victim's remaining health / incoming factor + 1, never less than the real hit and
// never more than the game's own kill damage; health or factor not usable -> the hit unchanged
static float onehit_amount(float d0, float vh, float vf)
{
	if (!isfinite(vh) || vh <= 0.0f || !isfinite(vf) || vf <= 0.0f)
		return d0;
	float d1 = vh / vf + 1.0f;
	if (!isfinite(d1))
		return d0;
	if (d1 < d0)
		d1 = d0;
	if (d1 > game::kKillDamage)
		d1 = game::kKillDamage;
	return d1;
}

// vh / vf = the victim's health (+0x64) and incoming factor (+0x1C8) as read in the hook; paired = spec P 2.1 guard result
static float dh_new_damage(Cat cat, float d0, bool hero_inflictor, float vh = NAN, float vf = NAN, bool paired = false)
{
	float k = 1.0f;
	switch (cat)
	{
	case Cat::hero:
		k = bits_to_f(InterlockedCompareExchange(&g_dmg_hero_bits, 0, 0));
		break;
	case Cat::partner:
		k = bits_to_f(InterlockedCompareExchange(&g_dmg_partner_bits, 0, 0));
		break;
	case Cat::boss:
		if (!InterlockedCompareExchange(&g_dmg_bosses, 0, 0))
		{
			InterlockedIncrement(&g_hk_dh_boss_skip);
			return d0;
		}
		// fall through: with "Also bosses" a boss is treated like an enemy (its own clamps still hold)
	case Cat::enemy:
		if (InterlockedCompareExchange(&g_dmg_onehit, 0, 0) && hero_inflictor)
		{
			if (paired && !InterlockedCompareExchange(&g_dmg_inpairs, 0, 0))
				InterlockedIncrement(&g_hk_dh_pair_skip); // the pair finishes with normal damage; the next hit kills
			else
			{
				// build 8 (review B5): counted only when the hit was raised to the kill amount (health / factor unusable -> the hit is
				// unchanged and was still counted as a "kill" before)
				const float d1 = onehit_amount(d0, vh, vf);
				if (d1 != d0)
					InterlockedIncrement(&g_hk_dh_kills);
				return d1;
			}
		}
		{
			const float h = bits_to_f(InterlockedCompareExchange(&g_dmg_ehealth_bits, 0, 0));
			k = bits_to_f(InterlockedCompareExchange(&g_dmg_enemy_bits, 0, 0)) / (isfinite(h) && h > 0.0f ? h : 1.0f);
		}
		break;
	default:
		return d0;
	}
	if (!isfinite(k))
		return d0;
	if (k < 0.0f)
		k = 0.0f;
	if (k > 100.0f)
		k = 100.0f;
	const float d1 = d0 * k;
	return isfinite(d1) ? d1 : d0;
}

static uint32_t __cdecl dh_hook(void *ctx, void *args)
{
	const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf); // before: nested sends change g_self
	InterlockedIncrement(&g_hk_dh_calls);
	if (!InterlockedCompareExchange(&g_dmg_live, 0, 0) || !args)
		return g_tramp_dh(ctx, args);
	RCache c;
	c.n = 0;
	const uintptr_t a = reinterpret_cast<uintptr_t>(args);
	if (!range_query(a, game::kDH_ArgsSize, true, &c))
		return g_tramp_dh(ctx, args);
	volatile float *pd = reinterpret_cast<volatile float *>(a + game::kDH_Damage);
	const float d0 = *pd;
	float d1 = d0;
	const uint32_t inflictor = *reinterpret_cast<const uint32_t *>(a + game::kDH_Inflictor);
	bool paired = false;
	// preview5: the game's own kills (KillNode, kill volumes, finishers, scripted deaths: 100000 or more) are never scaled
	if (isfinite(d0) && d0 >= game::kKillDamage)
		InterlockedIncrement(&g_hk_dh_gamekill);
	else if (isfinite(d0) && d0 > 0.0f)
	{
		bool hero_inflictor = false, victim_playable = false;
		const Cat cat = dh_category(c, self, inflictor, hero_inflictor, &victim_playable);
		float vh = NAN, vf = NAN;
		if ((cat == Cat::enemy || cat == Cat::boss) && hero_inflictor && InterlockedCompareExchange(&g_dmg_onehit, 0, 0))
		{
			const uintptr_t m = hrdp(c, self + game::kEntMembers);
			if (!m || !hrd(c, m + game::kCR_Health, vh))
				vh = NAN;
			if (!m || !hrd(c, m + game::kCR_IncomingFactor, vf))
				vf = NAN;
			// build 5 review: a victim in the playable list (the versus opponent) takes damage x max(1 / uber, 0.7) when the
			// inflictor's m_nInRageUberDamageFactor is above 1 [code: DecreaseHealth 0x695632]; fold that into the factor so the
			// exact amount still kills (the 100000 clamp of onehit_amount stays)
			float uf = 1.0f;
			const uintptr_t im = victim_playable ? hrdp(c, inflictor + game::kEntMembers) : 0;
			if (im && hrd(c, im + game::kCR_RageUberFactor, uf) && isfinite(uf) && uf > 1.0f && isfinite(vf))
				vf *= fmaxf(1.0f / uf, game::kUberMinScale);
			paired = pair_state(c, inflictor) || pair_state(c, self);
		}
		d1 = dh_new_damage(cat, d0, hero_inflictor, vh, vf, paired);
	}
	uint32_t r;
	if (d1 == d0)
		r = g_tramp_dh(ctx, args);
	else
	{
		*pd = d1;
		InterlockedIncrement(&g_hk_dh_scaled);
		r = g_tramp_dh(ctx, args);
		*pd = d0; // the caller's block exactly as it was
	}
	// launch recorder ring (reads only; the ret truth at args+0 is what the original wrote)
	{
		uint32_t died = 0;
		hrd(c, a + 0, died);
		float gt = -1.0f;
		const uintptr_t wl = hrdp(c, hrdp(c, game::kWorldLib) + game::kEntMembers);
		if (!wl || !hrd(c, wl + game::kWL_GameTime, gt))
			gt = -1.0f;
		const LONG i = (InterlockedIncrement(&g_dh_ring_n) - 1) & 15;
		g_dh_ring[i] = { (uint32_t)self, inflictor, d0, d1, gt, died, paired ? 1u : 0u };
	}
	return r;
}

static void dh_patch_bytes(uint8_t out[5])
{
	make_rel(out, 0xE9, game::kDecreaseHealth, reinterpret_cast<uintptr_t>(&dh_hook));
}

bool dh_hook_install()
{
	char why[300];
	if (!sig_check(game::kSigDecreaseHealth, why, sizeof(why)))
	{
		snprintf(g_dmg_msg, sizeof(g_dmg_msg), "NOT installed: %s. The combat options are off.", why);
		wlog(lvl::error, "Combat: damage hook NOT installed: %s. The combat options stay off.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_dmg_msg, sizeof(g_dmg_msg), "NOT installed: no memory for the trampoline. The combat options are off.");
		wlog(lvl::error, "Combat: damage hook NOT installed: VirtualAlloc for the trampoline failed (error %lu). The combat options stay off.", GetLastError());
		return false;
	}
	pin_self();
	uint8_t *td = t + 64; // the page uses +0, +16, +32, +48 already
	memcpy(td, kOrigDhEntry, 5);
	make_rel(td + 5, 0xE9, reinterpret_cast<uintptr_t>(td + 5), game::kDecreaseHealth + game::kDecreaseHealthStolen);
	tramp_seal(td, 16);
	g_tramp_dh = reinterpret_cast<Handler_fn>(td);
	uint8_t pb[5];
	dh_patch_bytes(pb);
	if (!code_write(game::kDecreaseHealth, kOrigDhEntry, pb, 5))
	{
		snprintf(g_dmg_msg, sizeof(g_dmg_msg), "NOT installed: the code write failed (see log). The combat options are off.");
		wlog(lvl::error, "Combat: damage hook NOT installed: the code write at 0x695632 failed. The combat options stay off.");
		return false;
	}
	g_dmg_hooks = true;
	snprintf(g_dmg_msg, sizeof(g_dmg_msg), "installed (DecreaseHealth 0x695632)");
	wlog(lvl::info, "Combat: damage hook installed: DecreaseHealth 0x695632 -> 0x%08X (trampoline 0x%08X).",
		(unsigned)reinterpret_cast<uintptr_t>(&dh_hook), (unsigned)reinterpret_cast<uintptr_t>(td));
	return true;
}

// unload, or a stale patch found by AddonInit (BEFORE the build check): original bytes back if the site holds our jump
int dh_hook_uninstall()
{
	InterlockedExchange(&g_dmg_live, 0);
	uint8_t pb[5];
	dh_patch_bytes(pb);
	int restored = 0;
	if (code_restore(game::kDecreaseHealth, pb, kOrigDhEntry, 5))
		++restored;
	g_dmg_hooks = false;
	return restored;
}

static SumState g_dmg_sum;
void dmg_log_summary(bool force)
{
	const LONG cur[6] = { g_hk_dh_calls, g_hk_dh_scaled, g_hk_dh_kills, g_hk_dh_boss_skip, g_hk_dh_gamekill, g_hk_dh_pair_skip };
	LONG d[6];
	if (!sum_due(g_dmg_sum, cur, force, d))
		return;
	wlog(lvl::info, "Combat hook since last summary: DecreaseHealth x%ld (%ld changed, %ld one-hit kills, %ld boss hits left alone, "
		"%ld game kills passed unscaled, %ld hits in paired moves left normal).", d[0], d[1], d[2], d[3], d[4], d[5]);
}

// 'present': mirror the settings into the atomics the hook reads
void dmg_sync()
{
	InterlockedExchange(&g_dmg_hero_bits, f_to_bits(g_have.hero_taken));
	InterlockedExchange(&g_dmg_partner_bits, f_to_bits(g_have.partner_taken));
	InterlockedExchange(&g_dmg_enemy_bits, f_to_bits(g_have.enemy_taken));
	InterlockedExchange(&g_dmg_ehealth_bits, f_to_bits(g_have.enemy_health));
	InterlockedExchange(&g_dmg_onehit, g_have.one_hit ? 1 : 0);
	InterlockedExchange(&g_dmg_bosses, g_have.bosses ? 1 : 0);
	InterlockedExchange(&g_dmg_inpairs, g_have.onehit_in_pairs ? 1 : 0);
	InterlockedExchange(&g_dmg_live, (g_dmg_hooks && combat_active(g_have)) ? 1 : 0);
}

float clampf(float v, float lo, float hi, float dflt)
{
	if (!isfinite(v))
		return dflt;
	return v < lo ? lo : v > hi ? hi : v;
}

// =====================================================================================================
// preview5 enemy knockback x1..x20 and "ragdoll on every hit" (s19/spec_physics.md section 3): one pre + post hook on
// CharacterRoot.command_give_damage 0x691B10 (same prologue pattern as DecreaseHealth; no branch into 0x691B11..0x691B14
// [measured]). Only for ENEMY victims (bosses with "Also bosses") of hits by a hero (playable list); heroes are never written.
//   pre  (living victim, not in a paired move): push-back in the damage struct scaled (capped at the DCC clamp 7 m/s) or
//        synthesised; with "ragdoll on every hit" the damage pose is remapped to a knockdown pose. Every field the hook wrote
//        is put back after the call if it still holds the hook's value (the caller's struct as it was).
//   post: death fling speed CharacterVisual +0x58 (3.5 written by the death branch) x k, capped at 25; a launch vector added
//        to CharacterVisual +0x4C (dead or knocked down), capped; the hit goes into a fixed ring that 'present' reads (stale
//        +0x4C values, enemies landing outside the level) and the post-update queue reads (the game's own safe ragdoll
//        collision between the hero's and the enemy's visual, as animation event 57 sends it).
// Installed the first time knockback leaves x1 or the ragdoll box is ticked; then stays until unload, gated by g_kb_live.
// Hook rules as for the other hooks: no ImGui / ReShade / log / engine calls, no allocation; counters and fixed tables only.
// =====================================================================================================
static Handler_fn g_tramp_gd = nullptr;
volatile LONG g_kb_live = 0;
static volatile LONG g_kb_k_bits = (LONG)kF32One, g_kb_rag = 0, g_kb_bosses = 0;
bool g_kb_hooks = false, g_feat_kb_ok = false, g_kb_install_tried = false;
char g_kb_msg[400] = "not installed yet (installs the first time knockback leaves x1 or the ragdoll box is ticked)";
volatile LONG g_hk_gd_calls = 0, g_hk_gd_hits = 0, g_hk_gd_pushed = 0, g_hk_gd_knocked = 0, g_hk_gd_flung = 0, g_hk_gd_paired = 0;
volatile LONG g_hk_gd_safe = 0, g_hk_gd_safe_skipped = 0;
static const uint8_t kOrigGdEntry[5] = { 0x55, 0x8D, 0x6C, 0x24, 0x90 };
typedef uint8_t(__fastcall *SendByHashKb_fn)(void *self, void *edx, uint32_t hash, void *args);

// DAMAGE_POSE remap for "ragdoll on every hit" (findings/enums.md): 1-6 -> +12, 7-12 -> +6 (13-18 knockdowns, same side
// and height), 23 / 25 -> 27, 24 / 26 -> 28 (LIGHT / HEAVY back -> KNOCKDOWN back); 0, 13-22, 27, 28 and others unchanged
static int32_t kb_pose_remap(int32_t p)
{
	if (p >= 1 && p <= 6)
		return p + 12;
	if (p >= 7 && p <= 12)
		return p + 6;
	if (p == 23 || p == 25)
		return 27;
	if (p == 24 || p == 26)
		return 28;
	return p;
}
static bool kb_is_knockdown(int32_t p) { return (p >= 13 && p <= 18) || p == 27 || p == 28; }

// what the pre step wrote (so only those fields are put back, and only while they still hold the hook's values)
struct KbSave { bool push, pose; float pv0[3], pt0, pv1[3], pt1; int32_t pose0, pose1; };

KbHit g_kb_ring[32];
volatile LONG g_kb_ring_w = 0;
LONG g_kb_ring_r = 0;          // 'present'
LONG g_kb_safe_r = 0;          // post-update queue

static float kb_k() { const float k = bits_to_f(InterlockedCompareExchange(&g_kb_k_bits, 0, 0)); return isfinite(k) ? clampf(k, 1.0f, 20.0f, 1.0f) : 1.0f; }

static bool kb_dir(RCache &c, uintptr_t d, uintptr_t victim, uintptr_t inflictor, float out[2])
{
	float v[3] = {};
	if (hrd(c, d + game::kDS_ImpactDir, v) && isfinite(v[0]) && isfinite(v[2]))
	{
		const float l = sqrtf(v[0] * v[0] + v[2] * v[2]);
		if (l > 1e-4f && l < 1e6f)
			return out[0] = v[0] / l, out[1] = v[2] / l, true;
	}
	float a[3], b[3];
	if (inflictor && hrd(c, victim + game::kPivotWorldPos, a) && hrd(c, inflictor + game::kPivotWorldPos, b))
	{
		const float x = a[0] - b[0], z = a[2] - b[2], l = sqrtf(x * x + z * z);
		if (isfinite(l) && l > 1e-4f && l < 1e6f)
			return out[0] = x / l, out[1] = z / l, true;
	}
	return false;
}

static KbSave kb_pre(RCache &c, uintptr_t d, uintptr_t victim, uintptr_t inflictor, float k, bool rag)
{
	KbSave s = {};
	float pv[3], pt = 0;
	if (hrd(c, d + game::kDS_PushVel, pv) && hrd(c, d + game::kDS_PushTime, pt) && isfinite(pv[0]) && isfinite(pv[1]) && isfinite(pv[2]) && isfinite(pt))
	{
		const float len = sqrtf(pv[0] * pv[0] + pv[1] * pv[1] + pv[2] * pv[2]);
		float nv[3] = { pv[0], pv[1], pv[2] }, nt = pt;
		bool w = false;
		if (pt > 0.0f && len > 1e-4f)
		{
			float f = game::kDccClamp / len; // never more than the DCC clamp gives anyway; never less than the game's own
			if (f > k) f = k;
			if (f > 1.0f)
			{
				for (int i = 0; i < 3; ++i)
					nv[i] = pv[i] * f;
				w = true;
			}
		}
		else if (k > 1.0f)
		{
			float dir[2];
			if (kb_dir(c, d, victim, inflictor, dir))
			{
				const float sp = k < game::kDccClamp ? k : game::kDccClamp;
				nv[0] = dir[0] * sp, nv[1] = 0.0f, nv[2] = dir[1] * sp, nt = 0.3f;
				w = true;
			}
		}
		if (w)
		{
			s.push = true;
			memcpy(s.pv0, pv, 12), s.pt0 = pt, memcpy(s.pv1, nv, 12), s.pt1 = nt;
			memcpy(reinterpret_cast<void *>(d + game::kDS_PushVel), nv, 12);
			*reinterpret_cast<float *>(d + game::kDS_PushTime) = nt;
			InterlockedIncrement(&g_hk_gd_pushed);
		}
	}
	int32_t pose = 0;
	if (rag && hrd(c, d + game::kDS_Pose, pose))
	{
		const int32_t np = kb_pose_remap(pose);
		if (np != pose)
		{
			s.pose = true, s.pose0 = pose, s.pose1 = np;
			*reinterpret_cast<int32_t *>(d + game::kDS_Pose) = np;
			InterlockedIncrement(&g_hk_gd_knocked);
		}
	}
	return s;
}

volatile LONG g_hk_gd_pose_dropped = 0; // 0.2.0-preview15 (review MINOR-11): remapped poses the game changed before it used them
volatile LONG g_hk_gd_kills = 0, g_hk_gd_kill_nofling = 0; // 0.2.0-preview15 (review IMPROVEMENTS-4 / EXPLORE-1)

static void kb_restore(uintptr_t d, const KbSave &s)
{
	if (!s.push && !s.pose)
		return;
	// 0.2.0-preview15 (review MINOR-12): the struct is checked again after the game's handler before anything is written back
	if (!range_query(d, game::kDS_Size, true, nullptr))
		return;
	if (s.push)
	{
		float *pv = reinterpret_cast<float *>(d + game::kDS_PushVel), *pt = reinterpret_cast<float *>(d + game::kDS_PushTime);
		if (memcmp(pv, s.pv1, 12) == 0)
			memcpy(pv, s.pv0, 12);
		if (*pt == s.pt1)
			*pt = s.pt0;
	}
	if (s.pose)
	{
		int32_t *pp = reinterpret_cast<int32_t *>(d + game::kDS_Pose);
		if (*pp == s.pose1)
			*pp = s.pose0;
		else
			InterlockedIncrement(&g_hk_gd_pose_dropped); // the game wrote its own pose (0x691CB4 writes 0 on some hits [measured])
	}
}

static void kb_post(RCache &c, uintptr_t self, uintptr_t inflictor, uintptr_t d, const KbSave &s, int32_t pose_used, bool paired, float k)
{
	const uintptr_t m = hrdp(c, self + game::kEntMembers);
	float h = 1.0f;
	if (!m || !hrd(c, m + game::kCR_Health, h))
		return;
	const bool died = !(h > 0.0f);
	const uintptr_t vis = hrdp(c, m + game::kCR_Visual);
	const uintptr_t vm = vis ? hrdp(c, vis + game::kEntMembers) : 0;
	if (!vm || !range_query(vm + game::kCV_RagdollVelIncrease, 0x10, true, &c))
		return;
	bool acted = false;
	// death fling: the death branch has just written 3.5 (f32 0xA554F0) into +0x58
	float ns = 0;
	if (k > 1.0f && died && hrd(c, vm + game::kCV_NormRagdollSpeed, ns) && ns == game::kDeathRagdollSpeed)
	{
		float v = game::kDeathRagdollSpeed * k;
		if (v > game::kKbMaxSpeed)
			v = game::kKbMaxSpeed;
		*reinterpret_cast<volatile float *>(vm + game::kCV_NormRagdollSpeed) = v;
		acted = true;
	}
	KbHit hit = {};
	if (k > 1.0f && !paired && (died || kb_is_knockdown(pose_used)))
	{
		float dir[2];
		float cur[3];
		if (kb_dir(c, d, self, inflictor, dir) && hrd(c, vm + game::kCV_RagdollVelIncrease, cur) && isfinite(cur[0]) && isfinite(cur[1]) && isfinite(cur[2]))
		{
			float side = 1.5f * (k - 1.0f), up = 0.6f * (k - 1.0f);
			if (side > game::kKbMaxSide) side = game::kKbMaxSide;
			if (up > game::kKbMaxUp) up = game::kKbMaxUp;
			float v[3] = { cur[0] + dir[0] * side, cur[1] + up, cur[2] + dir[1] * side };
			const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
			if (l > game::kKbMaxSide)
				for (float &x : v)
					x *= game::kKbMaxSide / l;
			memcpy(reinterpret_cast<void *>(vm + game::kCV_RagdollVelIncrease), v, 12);
			memcpy(hit.wrote, v, 12);
			hit.has_wrote = 1;
			acted = true;
		}
	}
	if (!acted && !(s.pose && kb_is_knockdown(pose_used)))
		return;
	InterlockedIncrement(&g_hk_gd_flung);
	const uintptr_t im = inflictor ? hrdp(c, inflictor + game::kEntMembers) : 0;
	hit.ent = (uint32_t)self;
	hit.vm = (uint32_t)vm;
	hit.hero_vis = im ? (uint32_t)hrdp(c, im + game::kCR_Visual) : 0;
	hit.enemy_vis = (uint32_t)vis;
	hit.alive = died ? 0 : 1;
	const uintptr_t wl = hrdp(c, hrdp(c, game::kWorldLib) + game::kEntMembers);
	if (!wl || !hrd(c, wl + game::kWL_GameTime, hit.gt))
		hit.gt = -1.0f;
	if (!hrd(c, self + game::kPivotWorldPos, hit.start))
		hit.start[0] = hit.start[1] = hit.start[2] = NAN;
	const LONG i = (InterlockedIncrement(&g_kb_ring_w) - 1) & 31;
	g_kb_ring[i] = hit;
}

// 0.2.0-preview15 (review IMPROVEMENTS-4 / EXPLORE-1): a hit by a hero that killed the victim, and whether the game reached its
// death branch (0x69279F writes 3.5 into CharacterVisual +0x58 [measured]). Counted right after the game's handler, before kb_post
// changes the value. "Killed without the death fling" is the lead for enemies that vanish on a one-hit / x4 kill: give_damage can
// leave early after DecreaseHealth (0x691DC6) when the kill asks for a state change [inferred, review EXPLORE-1].
static void kb_count_kill(RCache &c, uintptr_t self)
{
	const uintptr_t m = hrdp(c, self + game::kEntMembers);
	float h = 1.0f;
	if (!m || !hrd(c, m + game::kCR_Health, h) || h > 0.0f)
		return;
	InterlockedIncrement(&g_hk_gd_kills);
	const uintptr_t vis = hrdp(c, m + game::kCR_Visual);
	const uintptr_t vm = vis ? hrdp(c, vis + game::kEntMembers) : 0;
	float ns = 0;
	if (vm && hrd(c, vm + game::kCV_NormRagdollSpeed, ns) && ns != game::kDeathRagdollSpeed)
		InterlockedIncrement(&g_hk_gd_kill_nofling);
}

static uint32_t __cdecl gd_hook(void *ctx, void *args)
{
	const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf); // before: nested sends change g_self
	InterlockedIncrement(&g_hk_gd_calls);
	if (!args || !self)
		return g_tramp_gd(ctx, args);
	const bool live = InterlockedCompareExchange(&g_kb_live, 0, 0) != 0;
	CrashPhase phase("knockback: give_damage hook (the game's damage code runs inside it)"); // 0.2.0-preview11 crash logger
	RCache c;
	c.n = 0;
	uintptr_t hnd = 0, d = 0;
	if (!hrd(c, reinterpret_cast<uintptr_t>(args) + game::kGD_Struct, hnd) || !hnd || !hrd(c, hnd + 4, d) || !d ||
		!range_query(d, game::kDS_Size, true, &c))
		return g_tramp_gd(ctx, args);
	const uintptr_t inflictor = *reinterpret_cast<const uint32_t *>(d + game::kDS_Inflictor);
	bool hero_inf = false;
	const Cat cat = dh_category(c, self, inflictor, hero_inf); // same rule as the damage hook: heroes / partner never qualify
	if (!hero_inf || !(cat == Cat::enemy || cat == Cat::boss))
		return g_tramp_gd(ctx, args);
	const uintptr_t m = hrdp(c, self + game::kEntMembers);
	float h = 0;
	int32_t ph = 0;
	if (!m || !hrd(c, m + game::kCR_Health, h) || !(h > 0.0f) || !hrd(c, m + game::kCR_IsPlaceholder, ph) || ph)
		return g_tramp_gd(ctx, args);
	// knockback off (x1, ragdoll box unticked; the hook stays installed once it was): only the kill counters (build 15)
	if (!live || (cat == Cat::boss && !InterlockedCompareExchange(&g_kb_bosses, 0, 0)))
	{
		const uint32_t r = g_tramp_gd(ctx, args);
		kb_count_kill(c, self);
		return r;
	}
	InterlockedIncrement(&g_hk_gd_hits);
	const float k = kb_k();
	const bool rag = InterlockedCompareExchange(&g_kb_rag, 0, 0) != 0;
	const bool paired = pair_state(c, self) || pair_state(c, inflictor);
	KbSave s = {};
	if (paired)
		InterlockedIncrement(&g_hk_gd_paired);
	else
		s = kb_pre(c, d, self, inflictor, k, rag);
	int32_t pose_used = 0;
	hrd(c, d + game::kDS_Pose, pose_used);
	const uint32_t r = g_tramp_gd(ctx, args);
	kb_restore(d, s);
	kb_count_kill(c, self);
	kb_post(c, self, inflictor, d, s, pose_used, paired, k);
	return r;
}

static void gd_patch_bytes(uint8_t out[5])
{
	make_rel(out, 0xE9, game::kGiveDamage, reinterpret_cast<uintptr_t>(&gd_hook));
}

bool gd_hook_install()
{
	char why[300];
	if (!sig_check(game::kSigGiveDamage, why, sizeof(why)))
	{
		snprintf(g_kb_msg, sizeof(g_kb_msg), "NOT installed: %s. Knockback is off", why);
		wlog(lvl::error, "Knockback hook NOT installed: %s. Knockback stays off; the rest works.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_kb_msg, sizeof(g_kb_msg), "NOT installed: no memory for the trampoline. Knockback is off");
		wlog(lvl::error, "Knockback hook NOT installed: VirtualAlloc for the trampoline failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	uint8_t *tg = t + 80; // +0 .. +79 passive / rage / DecreaseHealth, +96 .. +159 never attack
	memcpy(tg, kOrigGdEntry, 5);
	make_rel(tg + 5, 0xE9, reinterpret_cast<uintptr_t>(tg + 5), game::kGiveDamage + game::kGiveDamageStolen);
	tramp_seal(tg, 16);
	g_tramp_gd = reinterpret_cast<Handler_fn>(tg);
	uint8_t pb[5];
	gd_patch_bytes(pb);
	if (!code_write(game::kGiveDamage, kOrigGdEntry, pb, 5))
	{
		snprintf(g_kb_msg, sizeof(g_kb_msg), "NOT installed: the code write failed (see log). Knockback is off");
		wlog(lvl::error, "Knockback hook NOT installed: the code write at 0x691B10 failed. Knockback stays off.");
		return false;
	}
	g_kb_hooks = true;
	snprintf(g_kb_msg, sizeof(g_kb_msg), "installed (give_damage 0x691B10)");
	wlog(lvl::info, "Knockback hook installed: give_damage 0x691B10 -> 0x%08X (trampoline 0x%08X).",
		(unsigned)reinterpret_cast<uintptr_t>(&gd_hook), (unsigned)reinterpret_cast<uintptr_t>(tg));
	return true;
}

int gd_hook_uninstall()
{
	InterlockedExchange(&g_kb_live, 0);
	uint8_t pb[5];
	gd_patch_bytes(pb);
	int restored = 0;
	if (code_restore(game::kGiveDamage, pb, kOrigGdEntry, 5))
		++restored;
	g_kb_hooks = false;
	return restored;
}

// post-update queue (scene_update_hook, right after the game's update): the game's own safe ragdoll collision between the
// hero's and the flung enemy's visual, exactly as animation event 57 sends it (receiver WorldLib.g_ephysicsworld, args
// {visual, visual, number}) [code]. That it stops ragdoll-vs-capsule contacts is inferred from its name.
// Build 5 review: only for victims that died on the hit (what event 57 is used for: a dying partner). On time-out the game
// restores a listed visual's collision group only if its ragdoll is no longer in the world (CharacterVisual +0x14 == 0),
// otherwise it drops the entry without a restore [code: PhysicsSimulation.StateActive, lifted ~1311-1490], so a living enemy
// still ragdolled after 1.5 s would keep the safe group (0x12 / 0x13) for the rest of its life. Living knockdowns rely on
// the movement clamp and the void rescue instead.
// BUILD 11: NOTHING IS SENT ANY MORE [measured in the game: build 11 crash 2026-10-29 22:45, minidump + disassembly]. The game keeps
// the two visual pointers in PhysicsSimulation's own list (+0x54, timers +0x58) and, when the 1.5 s run out, reads
// [[visual + 0x10] + 0x14] in StateMain (0x7E3408 .. 0x7E340E) without checking that the visual still exists. A killed enemy
// flung by knockback can be removed by the game within 1.5 s (out of the world, below the KillNode); its visual's members are
// then 0 and the game crashes reading 0x14 (access violation at 0x7E340E, edx = 0). The game's own use (animation event 57, a
// dying partner in a paired move) never removes the body that fast. The ring is still drained so the counters stay in step.
void kb_safe_drain()
{
	const LONG w = InterlockedCompareExchange(&g_kb_ring_w, 0, 0);
	if (w - g_kb_safe_r > 32)
		g_kb_safe_r = w - 32;
	for (; g_kb_safe_r < w; ++g_kb_safe_r)
		if (!g_kb_ring[g_kb_safe_r & 31].alive)
			InterlockedIncrement(&g_hk_gd_safe_skipped);
}

void kb_sync()
{
	InterlockedExchange(&g_kb_k_bits, f_to_bits(clampf(g_have.knockback, 1.0f, 20.0f, 1.0f)));
	InterlockedExchange(&g_kb_rag, g_have.knock_ragdoll ? 1 : 0);
	InterlockedExchange(&g_kb_bosses, g_have.knock_bosses ? 1 : 0);
	InterlockedExchange(&g_kb_live, (g_kb_hooks && kb_active(g_have)) ? 1 : 0);
}

// [until 0.2.0-preview7 the header src/ov_hook.h, now part of hooks_enemy.cpp; review finding MIN-7]
// ov_hook.h - Watchmen Menu 0.2.0-preview6, overlays group: the part the session-stats hook needs (was included by
// watchmen_menu.cpp right before the session-stats section). The DecreaseHealth exit callback pushes one fixed record per
// hit into g_dn_ring when the damage numbers (or the damage probe) are live; 'present' drains it (ov_game.h). Nothing else
// runs in the hook: no projection, no allocation, no log.

volatile LONG g_dmgnum_live = 0;   // damage numbers or the damage probe want records (set in 'present')
ov::DmgRing g_dn_ring;
volatile LONG g_dn_pushed = 0;     // records pushed (counter, for the panel / report)

// [until 0.2.0-preview7 the header src/ai_hook.h, now part of hooks_enemy.cpp; review finding MIN-7]
// ai_hook.h - Watchmen Menu 0.2.0-preview6, ai_heroes group, hook side part 2 (s20/research_ai_heroes.md 8). Was included by
// watchmen_menu.cpp right before the session-stats section (it uses RCache / hrdp / hlist_read / hk_is_ai_partner / tramp_page /
// code_write from above it; stats_on_decrease_health calls ai_on_dh below).
//
//   * three pre-hooks on pure logging / achievement sinks the game always calls (count, then the trampoline; tramp page +176,
//     +192, +208): SessionLogCtrl.command_log_finishing_move_perform 0x818042 (finishers / stomps by _ilastspecialaction),
//     SessionLogCtrl.command_log_combo_performed 0x817AB6 (named combos), AchievementPart2Ctrl.command_enemy_thrown 0x59A883
//     (throws). Installed all-or-none from 'present' when "Count session stats" runs and the experimental extra box is ticked;
//     they count only while the stats gate is open.
//   * best hit chain and the PA4 hit ring, both fed by stats_on_decrease_health (the existing DecreaseHealth-exit hook; no patch).
// Hook rules: no log / ImGui / ReShade / engine calls, no allocation; counters and fixed rings; fail open.

static Handler_fn g_tramp_fin = nullptr, g_tramp_combo = nullptr, g_tramp_throw = nullptr;
volatile LONG g_ai_sinks_live = 0;            // stats gate open and the three sinks installed
bool g_ai_sinks = false, g_ai_feat_sinks = false, g_ai_sinks_tried = false;
char g_ai_sinks_msg[320] = "not installed yet (installs with 'Count session stats' and the extra box)";
volatile LONG g_st_finishers = 0, g_st_stomps = 0, g_st_throws = 0, g_st_combos = 0, g_st_partner_fin = 0,
	g_st_partner_throws = 0, g_st_partner_combos = 0, g_hk_ai_sink_calls = 0;
static volatile LONG g_st_fin_other = 0;
static volatile uint32_t g_ai_combo_ring[16];
static volatile LONG g_ai_combo_w = 0;
volatile uint32_t g_ai_ach_self = 0;          // the AchievementPart2Ctrl the throw sink ran on (probe PA4 reads its members)
static const uint8_t kOrigLogFinisher[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 };
static const uint8_t kOrigLogCombo[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20 };
static const uint8_t kOrigAchThrown[5] = { 0x55, 0x8B, 0xEC, 0x51, 0x51 };

// 1 = the human hero (playable, has a player controller), 2 = the AI partner (the game's IsAIPartner), 0 = anyone else
static int ai_hk_who(RCache &c, uintptr_t e, int32_t *type_out = nullptr)
{
	if (!e)
		return 0;
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	uintptr_t pl[8];
	const int n = clm ? hlist_read(c, hrdp(c, clm + game::kCL_PlayableList), game::kEntityListTI, pl, 8) : 0;
	for (int i = 0; i < n && i < 2; ++i)
		if (pl[i] == e)
		{
			const uintptr_t m = hrdp(c, e + game::kEntMembers);
			if (type_out && m)
				hrd(c, m + game::kCR_CharacterType, *type_out);
			if (m && hrdp(c, m + game::kCR_PlayerCtrl) != 0)
				return 1;
			return (m && hk_is_ai_partner(c, m)) ? 2 : 0;
		}
	return 0;
}
// the human hero's character type (0 Rorschach, 1 Nite Owl; the first with a player controller), -1 none
static int32_t ai_hk_human_type(RCache &c)
{
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	uintptr_t pl[8];
	const int n = clm ? hlist_read(c, hrdp(c, clm + game::kCL_PlayableList), game::kEntityListTI, pl, 8) : 0;
	for (int i = 0; i < n && i < 2; ++i)
	{
		const uintptr_t m = hrdp(c, pl[i] + game::kEntMembers);
		int32_t t = -1;
		if (m && hrdp(c, m + game::kCR_PlayerCtrl) != 0 && hrd(c, m + game::kCR_CharacterType, t))
			return t;
	}
	return -1;
}

static uint32_t __cdecl ai_fin_hook(void *ctx, void *args) // {entity attacker, entity enemy, string}
{
	InterlockedIncrement(&g_hk_ai_sink_calls);
	if (InterlockedCompareExchange(&g_ai_sinks_live, 0, 0) && args)
	{
		RCache c;
		c.n = 0;
		const uintptr_t a = hrdp(c, reinterpret_cast<uintptr_t>(args));
		const int who = ai_hk_who(c, a);
		if (who == 1)
		{
			const uintptr_t m = hrdp(c, a + game::kEntMembers);
			const uintptr_t lm = m ? hrdp(c, hrdp(c, m + game::kCR_Logic) + game::kEntMembers) : 0;
			int32_t sp = -1;
			if (lm && hrd(c, lm + game::kCRL_LastSpecial, sp))
			{
				const ai::FinKind k = ai::finisher_kind(sp);
				InterlockedIncrement(k == ai::FIN_FINISHER ? &g_st_finishers : k == ai::FIN_STOMP ? &g_st_stomps : &g_st_fin_other);
			}
		}
		else if (who == 2)
			InterlockedIncrement(&g_st_partner_fin);
	}
	return g_tramp_fin(ctx, args);
}
static uint32_t __cdecl ai_combo_hook(void *ctx, void *args) // {entity attacker, integer attackId, entity combo}
{
	InterlockedIncrement(&g_hk_ai_sink_calls);
	if (InterlockedCompareExchange(&g_ai_sinks_live, 0, 0) && args)
	{
		RCache c;
		c.n = 0;
		const uintptr_t a = hrdp(c, reinterpret_cast<uintptr_t>(args));
		const int who = ai_hk_who(c, a);
		if (who == 1)
		{
			InterlockedIncrement(&g_st_combos);
			const LONG i = InterlockedIncrement(&g_ai_combo_w) - 1;
			g_ai_combo_ring[i & 15] = (uint32_t)hrdp(c, reinterpret_cast<uintptr_t>(args) + 8);
		}
		else if (who == 2)
			InterlockedIncrement(&g_st_partner_combos);
	}
	return g_tramp_combo(ctx, args);
}
static uint32_t __cdecl ai_throw_hook(void *ctx, void *args) // {entity throwee, integer thrower type}
{
	InterlockedIncrement(&g_hk_ai_sink_calls);
	g_ai_ach_self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf);
	if (InterlockedCompareExchange(&g_ai_sinks_live, 0, 0) && args)
	{
		RCache c;
		c.n = 0;
		int32_t tt = -1;
		if (hrd(c, reinterpret_cast<uintptr_t>(args) + 4, tt) && (tt == 0 || tt == 1))
		{
			const int32_t ht = ai_hk_human_type(c);
			if (ht == tt)
				InterlockedIncrement(&g_st_throws);
			else if (ht >= 0)
				InterlockedIncrement(&g_st_partner_throws);
		}
	}
	return g_tramp_throw(ctx, args);
}

static void ai_sinks_patch_bytes(uint8_t pf[6], uint8_t pc[6], uint8_t pt[5])
{
	make_rel(pf, 0xE9, game::kLogFinisher, reinterpret_cast<uintptr_t>(&ai_fin_hook));
	pf[5] = 0x90;
	make_rel(pc, 0xE9, game::kLogCombo, reinterpret_cast<uintptr_t>(&ai_combo_hook));
	pc[5] = 0x90;
	make_rel(pt, 0xE9, game::kAchThrown, reinterpret_cast<uintptr_t>(&ai_throw_hook));
}
bool ai_sinks_feature_check(char *why, size_t n)
{
	return sig_check(game::kSigLogFinisher, why, n) && sig_check(game::kSigLogCombo, why, n) && sig_check(game::kSigAchThrown, why, n);
}
// all three or none, from 'present'; trampolines at tramp page +176 / +192 / +208
bool ai_sinks_install()
{
	char why[300];
	if (!ai_sinks_feature_check(why, sizeof(why)))
	{
		snprintf(g_ai_sinks_msg, sizeof(g_ai_sinks_msg), "unavailable: %s", why);
		wlog(lvl::error, "Finisher / combo counts unavailable: %s. The rest of the session stats keep working.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_ai_sinks_msg, sizeof(g_ai_sinks_msg), "unavailable: no memory for the trampolines");
		wlog(lvl::error, "Finisher / combo counts unavailable: VirtualAlloc for the trampolines failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	uint8_t *tf = t + 176, *tc = t + 192, *tt = t + 208;
	memcpy(tf, kOrigLogFinisher, 6);
	make_rel(tf + 6, 0xE9, reinterpret_cast<uintptr_t>(tf + 6), game::kLogFinisher + game::kLogFinisherStolen);
	memcpy(tc, kOrigLogCombo, 6);
	make_rel(tc + 6, 0xE9, reinterpret_cast<uintptr_t>(tc + 6), game::kLogCombo + game::kLogComboStolen);
	memcpy(tt, kOrigAchThrown, 5);
	make_rel(tt + 5, 0xE9, reinterpret_cast<uintptr_t>(tt + 5), game::kAchThrown + game::kAchThrownStolen);
	tramp_seal(tf, 48);
	g_tramp_fin = reinterpret_cast<Handler_fn>(tf);
	g_tramp_combo = reinterpret_cast<Handler_fn>(tc);
	g_tramp_throw = reinterpret_cast<Handler_fn>(tt);
	uint8_t pf[6], pc[6], pt[5];
	ai_sinks_patch_bytes(pf, pc, pt);
	int done = 0;
	bool ok = code_write(game::kLogFinisher, kOrigLogFinisher, pf, 6);
	if (ok) ++done, ok = code_write(game::kLogCombo, kOrigLogCombo, pc, 6);
	if (ok) ++done, ok = code_write(game::kAchThrown, kOrigAchThrown, pt, 5);
	if (!ok)
	{
		if (done >= 2) code_write(game::kLogCombo, pc, kOrigLogCombo, 6);
		if (done >= 1) code_write(game::kLogFinisher, pf, kOrigLogFinisher, 6);
		snprintf(g_ai_sinks_msg, sizeof(g_ai_sinks_msg), "unavailable: a code write failed (see log)");
		const CodeSite cs[] = { { game::kLogFinisher, kOrigLogFinisher, 6 }, { game::kLogCombo, kOrigLogCombo, 6 }, { game::kAchThrown, kOrigAchThrown, 5 } };
		char lb[200];
		wlog(lvl::error, "Finisher / combo counts unavailable: writing the hooks failed after %d of 3; %s.", done,
			code_left_text(code_sites_left(cs, 3), true, lb, sizeof(lb)));
		return false;
	}
	g_ai_sinks = true;
	snprintf(g_ai_sinks_msg, sizeof(g_ai_sinks_msg), "counting (finisher log 0x818042, combo log 0x817AB6, enemy thrown 0x59A883)");
	wlog(lvl::info, "Finisher / combo counts: hooks installed at 0x818042, 0x817AB6, 0x59A883 (trampolines 0x%08X..0x%08X).",
		(unsigned)reinterpret_cast<uintptr_t>(tf), (unsigned)reinterpret_cast<uintptr_t>(tt + 15));
	return true;
}
int ai_sinks_uninstall()
{
	InterlockedExchange(&g_ai_sinks_live, 0);
	uint8_t pf[6], pc[6], pt[5];
	ai_sinks_patch_bytes(pf, pc, pt);
	int restored = 0;
	if (code_restore(game::kAchThrown, pt, kOrigAchThrown, 5))
		++restored;
	if (code_restore(game::kLogCombo, pc, kOrigLogCombo, 6))
		++restored;
	if (code_restore(game::kLogFinisher, pf, kOrigLogFinisher, 6))
		++restored;
	g_ai_sinks = false;
	return restored;
}

// ---------------------------------------------------------------- best hit chain + the PA4 hit ring (fed by the DecreaseHealth exit)
volatile LONG g_ai_chain_cur = 0, g_ai_chain_best = 0, g_ai_chain_gap = 180;
static volatile uint32_t g_ai_chain_last = 0;
volatile LONG g_ai_chain_any = 0;
volatile LONG g_ai_pa4_live = 0;              // probe PA4 runs: every DecreaseHealth exit goes into the ring
AiHit g_ai_hits[64];
volatile LONG g_ai_hits_w = 0;

// the current animation state id of a character, hook-safe (the chain of AnimationCtrl.command_get_animation_state_id 0x5B2E6E,
// as ov_anim in ov_game.h); -1 when any step fails
static int32_t ai_hk_state_id(RCache &c, uintptr_t m)
{
	const uintptr_t am = hrdp(c, hrdp(c, m + game::kCR_AnimCtrl) + game::kEntMembers);
	const uintptr_t bl = am ? hrdp(c, am + game::kAM_BankList) : 0;
	uint32_t raw = 0;
	if (!bl || !hrd(c, bl + game::kListCount, raw) || !(raw & 0xFFFFFF))
		return -1;
	const uintptr_t b0 = hrdp(c, hrdp(c, hrdp(c, bl + game::kListStorage) + 4));
	const uintptr_t bb = b0 ? hrdp(c, b0 + 4) : 0;
	const uintptr_t pl = bb ? hrdp(c, bb) : 0;
	const uintptr_t ti = hrdp(c, game::kPageListTI);
	int32_t slots = 0;
	uint32_t praw = 0;
	if (!pl || !ti || !hrd(c, ti + 0x30, slots) || slots <= 0 || slots > 16 || !hrd(c, pl + game::kListCount, praw))
		return -1;
	const int32_t n = (int32_t)(praw & 0xFFFFFF) / slots;
	if (n <= 0 || n > 64)
		return -1;
	const uintptr_t arr = hrdp(c, hrdp(c, pl + game::kListStorage) + 4);
	const uintptr_t pe = arr ? hrdp(c, arr + (uintptr_t)(n - 1) * (uintptr_t)slots * 4) : 0;
	const uintptr_t pg = pe ? hrdp(c, pe + 4) : 0;
	const uintptr_t esm = pg ? hrdp(c, hrdp(c, pg + game::kPage_State) + game::kEntMembers) : 0;
	int32_t id = -1;
	return esm && hrd(c, esm + game::kAS_StateId, id) ? id : -1;
}

static bool ai_dh_wanted() { return InterlockedCompareExchange(&g_ai_pa4_live, 0, 0) != 0; }

// called by stats_on_decrease_health for every hit that cost health (v / i: W_HUMAN 1, W_PARTNER 2, W_OTHER 3); st = stats gate open
static void ai_on_dh(RCache &c, uintptr_t victim, uintptr_t m, uintptr_t inf, int v, int i, bool real_hit, bool ko, float before, float after,
	int32_t aid, bool st)
{
	uint32_t fr = 0;
	hrd(c, game::kFrameCounter, fr);
	if (st)
	{
		if (v == 3 && i == 1 && real_hit)
		{
			const uint32_t gap = (uint32_t)InterlockedCompareExchange(&g_ai_chain_gap, 0, 0);
			const bool cont = InterlockedCompareExchange(&g_ai_chain_any, 0, 0) && fr - g_ai_chain_last <= gap;
			const LONG cur = cont ? InterlockedIncrement(&g_ai_chain_cur) : (InterlockedExchange(&g_ai_chain_cur, 1), 1);
			g_ai_chain_last = fr;
			InterlockedExchange(&g_ai_chain_any, 1);
			if (cur > InterlockedCompareExchange(&g_ai_chain_best, 0, 0))
				InterlockedExchange(&g_ai_chain_best, cur);
		}
		else if (v == 1 && real_hit)
		{
			InterlockedExchange(&g_ai_chain_cur, 0);
			InterlockedExchange(&g_ai_chain_any, 0);
		}
	}
	if (!ai_dh_wanted())
		return;
	AiHit h = {};
	h.frame = fr, h.victim = (uint32_t)victim, h.inflictor = (uint32_t)inf;
	h.before = before, h.after = after, h.aid = aid;
	h.who_v = (uint8_t)v, h.who_i = (uint8_t)i, h.ko = ko ? 1 : 0, h.real = real_hit ? 1 : 0;
	h.victim_state = ai_hk_state_id(c, m);
	h.att_special = h.att_uattack = -1;
	const uintptr_t im = inf ? hrdp(c, inf + game::kEntMembers) : 0;
	const uintptr_t lm = im ? hrdp(c, hrdp(c, im + game::kCR_Logic) + game::kEntMembers) : 0;
	if (lm)
	{
		hrd(c, lm + game::kCRL_LastSpecial, h.att_special);
		hrd(c, lm + game::kCRL_UniqueAttack, h.att_uattack);
	}
	const LONG w = InterlockedIncrement(&g_ai_hits_w) - 1;
	g_ai_hits[w & 63] = h;
}

// stats: reset / copy-to-log / panel lines
static void ai_stats_reset()
{
	volatile LONG *all[] = { &g_st_finishers, &g_st_stomps, &g_st_fin_other, &g_st_throws, &g_st_combos, &g_st_partner_fin, &g_st_partner_throws,
		&g_st_partner_combos, &g_ai_chain_cur, &g_ai_chain_best, &g_ai_chain_any };
	for (volatile LONG *p : all)
		InterlockedExchange(p, 0);
}
void ai_stats_line(char *buf, size_t n)
{
	snprintf(buf, n, "finishers=%ld stomps=%ld throws=%ld combos=%ld best_chain=%ld partner_finishers=%ld partner_throws=%ld partner_combos=%ld other_specials=%ld",
		(long)g_st_finishers, (long)g_st_stomps, (long)g_st_throws, (long)g_st_combos, (long)g_ai_chain_best, (long)g_st_partner_fin, (long)g_st_partner_throws,
		(long)g_st_partner_combos, (long)g_st_fin_other);
}

// =====================================================================================================
// v0.2 session stats (spec A part 2): one patch on the single exit of DecreaseHealth (0x696203, 6 bytes).
// Reads only. The thunk passes the frame values that are valid on every path, then runs the replaced
// 'pop edi; pop esi; pop ebx; add ebp,0x70' and jumps to 'leave; ret' (0x696209).
// =====================================================================================================
extern "C" {
uintptr_t g_dh_resume = game::kDhExitResume; // a variable, so the thunk needs no relocation
void __cdecl stats_on_decrease_health(uintptr_t victim, uint32_t before_bits, uint32_t dmg_bits, uintptr_t m, uintptr_t args);
void stats_dh_exit_thunk();
}
volatile LONG g_stats_live = 0;
volatile LONG g_st_hits_dealt = 0, g_st_dmg_dealt = 0, g_st_kos = 0, g_st_hits_taken = 0, g_st_dmg_taken = 0, g_st_downed = 0,
	g_st_partner_hits = 0, g_st_partner_dmg = 0, g_st_partner_kos = 0, g_st_other_kos = 0, g_st_calls = 0;
ULONGLONG g_st_since = 0;
SYSTEMTIME g_st_since_local;
bool g_stats_hook = false, g_feat_stats_ok = false, g_stats_install_tried = false;
char g_stats_msg[400] = "not installed yet (installs the first time the box is ticked)";
static const uint8_t kOrigDhExit[6] = { 0x5F, 0x5E, 0x5B, 0x83, 0xC5, 0x70 };

// build 8 (review B6): the callback does float arithmetic (lost health, centi-points, the hit ring) inside a thunk entered in
// the middle of a game function, where the game owns the x87 stack. The thunk now saves the whole x87 / SSE state (fxsave),
// resets the FPU for the C code (fninit) and restores it afterwards (fxrstor), exactly as the engine-log thunk does, so the
// callback's float code is safe whatever the FPU holds at 0x696203 (it was only safe if that stack was empty, never measured).
// edi holds the argument block's address across the call (callee-saved; its game value is dead: the replaced 'pop edi' below
// overwrites it). Alignment: 528 bytes below the arguments, rounded down to 16 for fxsave.
asm(".text\n"
	".globl _stats_dh_exit_thunk\n"
	"_stats_dh_exit_thunk:\n"
	"  pushfl\n"
	"  pushl %eax\n  pushl %ecx\n  pushl %edx\n"
	"  pushl %ebx\n"            // args
	"  pushl %esi\n"            // victim members
	"  pushl -0x20(%ebp)\n"     // final damage (float bits)
	"  pushl -0x1c(%ebp)\n"     // health at entry (float bits)
	"  pushl 0x50(%ebp)\n"      // victim entity
	"  movl %esp, %edi\n"       // edi -> the five arguments
	"  subl $528, %esp\n"
	"  andl $-16, %esp\n"
	"  fxsave (%esp)\n"
	"  fninit\n"
	"  cld\n"
	"  pushl 16(%edi)\n  pushl 12(%edi)\n  pushl 8(%edi)\n  pushl 4(%edi)\n  pushl (%edi)\n"
	"  call _stats_on_decrease_health\n"
	"  addl $20, %esp\n"
	"  fxrstor (%esp)\n"
	"  leal 20(%edi), %esp\n"   // drop the argument block
	"  popl %edx\n  popl %ecx\n  popl %eax\n"
	"  popfl\n"
	"  popl %edi\n  popl %esi\n  popl %ebx\n" // the replaced instructions
	"  addl $0x70, %ebp\n"
	"  jmp *_g_dh_resume\n");   // leave; ret

static int st_who(RCache &c, uintptr_t e, const uintptr_t *pl, int npl)
{
	if (!e)
		return W_NONE;
	for (int i = 0; i < npl && i < 2; ++i)
		if (pl[i] == e)
		{
			const uintptr_t m = hrdp(c, e + game::kEntMembers);
			if (m && hrdp(c, m + game::kCR_PlayerCtrl) != 0)
				return W_HUMAN;
			// the game's IsAIPartner rule (as the combat hook): the single-player versus / end-battle opponent hero
			// (playable, AI faction ENEMY) is an opponent and counts like an enemy
			return (m && hk_is_ai_partner(c, m)) ? W_PARTNER : W_OTHER;
		}
	// build 10: the one class-parent walk (core.cpp; depth 32, this copy walked 16)
	return hk_derives(c, e, hrdp(c, game::kClassCharacterRoot)) ? W_OTHER : W_NONE; // else fire volumes, damage boxes, triggers
}

extern "C" void __cdecl stats_on_decrease_health(uintptr_t victim, uint32_t before_bits, uint32_t, uintptr_t m, uintptr_t args)
{
	InterlockedIncrement(&g_st_calls);
	const bool st = InterlockedCompareExchange(&g_stats_live, 0, 0) != 0;
	const bool dn = InterlockedCompareExchange(&g_dmgnum_live, 0, 0) != 0; // 0.2.0-preview6 overlays group: damage numbers / probe
	if (!st && !dn && !ai_dh_wanted()) // 0.2.0-preview6 ai_heroes group: probe PA4
		return;
	RCache c;
	c.n = 0;
	float before, after = 0;
	memcpy(&before, &before_bits, 4);
	if (!hrd(c, m + game::kCR_Health, after) || !isfinite(before) || !isfinite(after))
		return;
	const float lost = before - (after > 0.0f ? after : 0.0f); // health actually lost (overkill not counted)
	if (!(lost > 0.0f))
		return;
	float centf = lost * 100.0f + 0.5f;
	if (centf > 1.0e7f)
		centf = 1.0e7f;
	const LONG centi = (LONG)centf;
	const bool ko = before > 0.0f && after <= 0.0f;
	uint32_t inf = 0;
	int32_t aid = -1;
	if (!hrd(c, args + game::kDH_Inflictor, inf) || !hrd(c, args + game::kDH_AttackId, aid))
		return;
	const bool real_hit = aid != -1; // -1: ragdoll increment / debug damage
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	uintptr_t pl[8];
	const int npl = clm ? hlist_read(c, hrdp(c, clm + game::kCL_PlayableList), game::kEntityListTI, pl, 8) : 0;
	const int v = st_who(c, victim, pl, npl), i = st_who(c, inf, pl, npl);
	if (dn) // 0.2.0-preview6 overlays group: one fixed record into the ring, nothing else
	{
		ov::DmgEv ev = {};
		ev.victim = (uint32_t)victim, ev.inflictor = inf;
		uint32_t fr = 0;
		hrd(c, game::kFrameCounter, fr);
		ev.frame = fr;
		ev.lost = lost, ev.after = after, ev.before = before, ev.aid = aid;
		ev.ko = ko ? 1 : 0, ev.who_v = (uint8_t)v, ev.who_i = (uint8_t)i;
		ov::dmg_push(g_dn_ring, ev);
		InterlockedIncrement(&g_dn_pushed);
	}
	ai_on_dh(c, victim, m, inf, v, i, real_hit, ko, before, after, aid, st); // 0.2.0-preview6 ai_heroes group: best chain, probe PA4
	if (!st)
		return;
	if (v == W_HUMAN)
	{
		if (real_hit && (i == W_OTHER || i == W_PARTNER))
			InterlockedIncrement(&g_st_hits_taken);
		InterlockedExchangeAdd(&g_st_dmg_taken, centi);
		if (ko)
			InterlockedIncrement(&g_st_downed);
	}
	else if (v == W_OTHER)
	{
		if (i == W_HUMAN)
		{
			if (real_hit)
				InterlockedIncrement(&g_st_hits_dealt);
			InterlockedExchangeAdd(&g_st_dmg_dealt, centi);
			if (ko)
				InterlockedIncrement(&g_st_kos);
		}
		else if (i == W_PARTNER)
		{
			if (real_hit)
				InterlockedIncrement(&g_st_partner_hits);
			InterlockedExchangeAdd(&g_st_partner_dmg, centi);
			if (ko)
				InterlockedIncrement(&g_st_partner_kos);
		}
		else if (ko)
			InterlockedIncrement(&g_st_other_kos); // environment, other enemies, no inflictor
	}
	// victim PARTNER: not counted (floored at 1, never knocked out)
}

static void stats_patch_bytes(uint8_t out[6])
{
	make_rel(out, 0xE9, game::kDhExit, reinterpret_cast<uintptr_t>(&stats_dh_exit_thunk));
	out[5] = 0x90;
}

bool stats_hook_install()
{
	char why[300];
	if (!sig_check(game::kSigDhExit, why, sizeof(why)))
	{
		snprintf(g_stats_msg, sizeof(g_stats_msg), "NOT available (%s)", why);
		wlog(lvl::error, "Session stats: hook NOT installed: %s. Stats are off.", why);
		return false;
	}
	pin_self();
	uint8_t pb[6];
	stats_patch_bytes(pb);
	if (!code_write(game::kDhExit, kOrigDhExit, pb, 6))
	{
		snprintf(g_stats_msg, sizeof(g_stats_msg), "NOT available (the code write failed, see log)");
		wlog(lvl::error, "Session stats: hook NOT installed: the code write at 0x696203 failed. Stats are off.");
		return false;
	}
	g_stats_hook = true;
	snprintf(g_stats_msg, sizeof(g_stats_msg), "counting (hook at DecreaseHealth exit 0x696203)");
	wlog(lvl::info, "Session stats: hook installed at 0x696203 (DecreaseHealth exit) -> 0x%08X.",
		(unsigned)reinterpret_cast<uintptr_t>(&stats_dh_exit_thunk));
	return true;
}

int stats_hook_uninstall()
{
	InterlockedExchange(&g_stats_live, 0);
	uint8_t pb[6];
	stats_patch_bytes(pb);
	int restored = 0;
	if (code_holds(game::kDhExit, pb, 6))
	{
		if (code_write(game::kDhExit, pb, kOrigDhExit, 6))
			++restored;
		else
			wlog(lvl::error, "Session stats: restore at 0x696203 failed; the add-on stays loaded.");
	}
	g_stats_hook = false;
	return restored;
}

void stats_reset()
{
	volatile LONG *all[] = { &g_st_hits_dealt, &g_st_dmg_dealt, &g_st_kos, &g_st_hits_taken, &g_st_dmg_taken, &g_st_downed,
		&g_st_partner_hits, &g_st_partner_dmg, &g_st_partner_kos, &g_st_other_kos };
	for (volatile LONG *p : all)
		InterlockedExchange(p, 0);
	ai_stats_reset(); // 0.2.0-preview6 ai_heroes group
	g_st_since = GetTickCount64();
	GetLocalTime(&g_st_since_local);
}

void stats_log_line()
{
	wlog(lvl::info, "STATS hits_dealt=%ld dmg_dealt=%.2f kos=%ld hits_taken=%ld dmg_taken=%.2f downed=%ld partner_hits=%ld partner_dmg=%.2f "
		"partner_kos=%ld other_kos=%ld calls=%ld", g_st_hits_dealt, g_st_dmg_dealt / 100.0, g_st_kos, g_st_hits_taken, g_st_dmg_taken / 100.0,
		g_st_downed, g_st_partner_hits, g_st_partner_dmg / 100.0, g_st_partner_kos, g_st_other_kos, g_st_calls);
	char ai_line[400]; // 0.2.0-preview6 ai_heroes group
	ai_stats_line(ai_line, sizeof(ai_line));
	wlog(lvl::info, "STATS %s", ai_line);
}

// time in level (real time): from the frame a new LevelSceneCtrl appeared (level load or reload)
uintptr_t g_level_lsc = 0;
ULONGLONG g_level_since = 0;
