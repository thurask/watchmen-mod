// meter.cpp - Watchmen Menu: infinite rage / charge (handler hooks, cost-store thunks). 0.2.0-preview7 (review finding MIN-7):
// one translation unit of the split of the former single watchmen_menu.cpp; include order and the shared declarations:
// wm_common.h.
#include "wm_common.h"
#include "meter.h"
#include "hooks_enemy.h"

// =====================================================================================================
// Infinite rage / charge
// v0.1.3 main box: code hooks block every DECREASE at the source, inside the game's update (research s11
// rage_REPORT.md; s12 calling convention and byte checks in game.h). Gains still come from fighting.
//   * add_rage 0x691139 / add_electrify_power 0x69127C: post-hooks with a trampoline. The meter is read before
//     the original runs; if the original lowered it for an eligible hero, the old value is written back.
//     Independent of the argument layout; the original always runs with its own arguments.
//   * Nite Owl's grenade / armour costs (four direct stores in the animation event handler): each store goes
//     through a thunk that skips it when it would lower an eligible hero's charge.
// Eligible hero: in characterlib's playable list, of the character type whose meter it is (0 Rorschach rage,
// 1 Nite Owl charge), human controlled (members+0x88 != 0) or, with "Also the AI partner", the partner; the
// meter must be unlocked (0 < max < 10).
// Sub-box "Also keep full" (fallback, v0.1.2 behaviour): meter = max after every update, from 'present'.
// Hook rules as for the passive hooks: no ImGui/ReShade/log/engine calls, no allocation, counters only.
// =====================================================================================================
static Handler_fn g_tramp_rage = nullptr, g_tramp_elec = nullptr;
volatile LONG g_meter_live = 0;          // hooks act only while 1 (= main box ticked and hooks installed)
volatile LONG g_meter_partner_live = 0;  // "Also the AI partner" (read by the hooks)
bool g_meter_hooks = false;              // all six patches in place
bool g_feat_meter_ok = false;            // signatures matched at start-up
bool g_meter_install_tried = false;
char g_meter_hook_msg[400] = "not installed yet (installs the first time the box is ticked)";
volatile LONG g_hk_rage_calls = 0, g_hk_rage_blocked = 0, g_hk_elec_calls = 0, g_hk_elec_blocked = 0;
volatile LONG g_hk_grenade_blocked = 0, g_hk_armour_blocked = 0;

static const uint8_t kOrigAddRage[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x18 };
static const uint8_t kOrigAddElec[6] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10 };
static const uint8_t kOrigCostEcx[6] = { 0xD9, 0x99, 0x2C, 0x01, 0x00, 0x00 }; // fstp dword [ecx+0x12C]
static const uint8_t kOrigCostEdi[6] = { 0xD9, 0x9F, 0x2C, 0x01, 0x00, 0x00 }; // fstp dword [edi+0x12C]

// The game's CharacterRoot.IsAIPartner 0x678254 on a member block (build 10: hk_ai_partner in core.cpp, the one copy).
// A failed read is "no".
bool hk_is_ai_partner(RCache &c, uintptr_t m)
{
	return hk_ai_partner(c, m) == 1;
}

// Members of a playable hero the cheat covers, found by entity (key_is_members false) or by its member block
// (true); 0 when 'key' is not such a hero. 'want_type' picks the meter: never write the other hero's fields.
static uintptr_t hk_meter_hero(RCache &c, uintptr_t key, bool key_is_members, int32_t want_type, uint32_t &oc, uint32_t &om)
{
	if (!key)
		return 0;
	const uintptr_t clm = hrdp(c, hrdp(c, game::kCharacterLib) + game::kEntMembers);
	if (!clm)
		return 0;
	uintptr_t pl[8];
	const int n = hlist_read(c, hrdp(c, clm + game::kCL_PlayableList), game::kEntityListTI, pl, 8);
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t m = pl[i] ? hrdp(c, pl[i] + game::kEntMembers) : 0;
		if (!m || (key_is_members ? m != key : pl[i] != key))
			continue;
		int32_t type = -1;
		if (!hrd(c, m + game::kCR_CharacterType, type) || type != want_type || !meter_offsets(type, oc, om))
			return 0;
		// not human: only the AI partner (the game's IsAIPartner rule 0x678254, v0.2), and only with its box
		if (hrdp(c, m + game::kCR_PlayerCtrl) == 0 &&
			(!InterlockedCompareExchange(&g_meter_partner_live, 0, 0) || !hk_is_ai_partner(c, m)))
			return 0;
		// 0 = not unlocked yet; also NaN / garbage. 0.2.0-preview7 (MIN-5): compared as bit patterns (fbits.h, IEEE-exact), because the
		// cost-store filter calls this function in the middle of a game function, where the x87 stack belongs to the game
		uint32_t mx = 0;
		if (!hrd(c, m + om, mx) || !(f32_less_bits(kF32Zero, mx) && f32_less_bits(mx, kF32Ten)))
			return 0;
		return m;
	}
	return 0;
}

// shared body of the two post-hooks
static uint32_t meter_post_hook(Handler_fn tramp, void *ctx, void *args, int32_t type, volatile LONG *calls, volatile LONG *blocked)
{
	const uintptr_t self = *reinterpret_cast<volatile uint32_t *>(game::kGSelf); // before: nested sends change g_self
	uintptr_t m = 0;
	uint32_t oc = 0, om = 0;
	float before = 0;
	if (InterlockedCompareExchange(&g_meter_live, 0, 0))
	{
		RCache c;
		c.n = 0;
		m = hk_meter_hero(c, self, false, type, oc, om);
		if (m && !(hrd(c, m + oc, before) && isfinite(before)))
			m = 0;
	}
	const uint32_t r = tramp(ctx, args);
	InterlockedIncrement(calls);
	if (m && InterlockedCompareExchange(&g_meter_live, 0, 0))
	{
		RCache c;
		c.n = 0;
		float after = 0, mx = 0;
		if (hrd(c, m + oc, after) && hrd(c, m + om, mx) && after < before && before <= mx &&
			range_query(m + oc, 4, true, &c))
		{
			*reinterpret_cast<volatile float *>(m + oc) = before;
			InterlockedIncrement(blocked);
		}
	}
	return r;
}

static uint32_t __cdecl rage_hook(void *ctx, void *args)
{
	return meter_post_hook(g_tramp_rage, ctx, args, game::kCharType_Rorschach, &g_hk_rage_calls, &g_hk_rage_blocked);
}

static uint32_t __cdecl elec_hook(void *ctx, void *args)
{
	return meter_post_hook(g_tramp_elec, ctx, args, game::kCharType_NiteOwl, &g_hk_elec_calls, &g_hk_elec_blocked);
}

// Stands in for 'fstp dword [reg+0x12C]' at the four cost stores: m = reg (members), bits = the value the game
// was storing. Same store as the game's (an invalid pointer there would have crashed the original too), except
// that a lower value for an eligible Nite Owl is not stored. site: 0/1 grenade, 2/3 armour (1 and 3 are the
// clamped second stores of the same cost, so only 0 and 2 are counted).
// 0.2.0-preview7 (review finding MIN-5): no x87 instruction at all (the thunk is entered in the middle of a game function: the game
// owns the x87 stack; before, the compare loaded two values, so with 7 live game registers the 8th / 9th load overflowed [measured
// offline with a full stack: the oldest value became the indefinite NaN]). The compare is IEEE 'v < *p' on the bit patterns
// (fbits.h) and the store is a 32-bit integer store of the same bits; tools/check_addon.py 'meter_cost_store:nox87' checks the binary
// (this function and every add-on function it calls).
extern "C" void __cdecl meter_cost_store(uintptr_t m, uint32_t bits, uint32_t site)
{
	volatile uint32_t *p = reinterpret_cast<volatile uint32_t *>(m + game::kCR_ElecPower);
	if (InterlockedCompareExchange(&g_meter_live, 0, 0) && f32_less_bits(bits, *p))
	{
		RCache c;
		c.n = 0;
		uint32_t oc = 0, om = 0;
		if (hk_meter_hero(c, m, true, game::kCharType_NiteOwl, oc, om))
		{
			if (site == 0)
				InterlockedIncrement(&g_hk_grenade_blocked);
			else if (site == 2)
				InterlockedIncrement(&g_hk_armour_blocked);
			return;
		}
	}
	*p = bits;
}

extern "C" void cost_thunk_g1();
extern "C" void cost_thunk_g2();
extern "C" void cost_thunk_a1();
extern "C" void cost_thunk_a2();
// entry: ST0 = value (the only x87 register in use), REG = members; [esp] = return to site+5 (a nop).
// Pops ST0 like the fstp it replaces and keeps every general register and EFLAGS.
#define WM_COST_THUNK(name, site, reg)                                         \
	".globl _" name "\n_" name ":\n"                                           \
	"  leal -4(%esp), %esp\n"    /* lea, not sub: EFLAGS must stay as they are */ \
	"  fstps (%esp)\n"           /* [esp] = value, x87 stack now as before */  \
	"  pushfl\n  pushl %eax\n  pushl %ecx\n  pushl %edx\n"                     \
	"  pushl $" site "\n"                                                      \
	"  pushl 20(%esp)\n"         /* value */                                   \
	"  pushl %" reg "\n"         /* members */                                 \
	"  cld\n"                                                                  \
	"  call _meter_cost_store\n"                                               \
	"  addl $12, %esp\n"                                                       \
	"  popl %edx\n  popl %ecx\n  popl %eax\n  popfl\n"                         \
	"  leal 4(%esp), %esp\n"                                                   \
	"  ret\n"
asm(".text\n"
	WM_COST_THUNK("cost_thunk_g1", "0", "ecx")
	WM_COST_THUNK("cost_thunk_g2", "1", "ecx")
	WM_COST_THUNK("cost_thunk_a1", "2", "edi")
	WM_COST_THUNK("cost_thunk_a2", "3", "edi"));

// target: the thunk for the four stores; the two handler hooks (other function type) are taken in meter_patch_bytes
struct MeterSite { uintptr_t va; const uint8_t *orig; void (*target)(); bool call; };
static const MeterSite kMeterSites[6] = {
	{ game::kAddRage, kOrigAddRage, nullptr, false },
	{ game::kAddElec, kOrigAddElec, nullptr, false },
	{ game::kCostGrenade1, kOrigCostEcx, &cost_thunk_g1, true },
	{ game::kCostGrenade2, kOrigCostEcx, &cost_thunk_g2, true },
	{ game::kCostArmour1, kOrigCostEdi, &cost_thunk_a1, true },
	{ game::kCostArmour2, kOrigCostEdi, &cost_thunk_a2, true },
};

// patched bytes of site i: 'jmp hook; nop' for the two handlers, 'call thunk; nop' for the four stores
static void meter_patch_bytes(int i, uint8_t out[6])
{
	uintptr_t target = reinterpret_cast<uintptr_t>(kMeterSites[i].target);
	if (i == 0)
		target = reinterpret_cast<uintptr_t>(&rage_hook);
	else if (i == 1)
		target = reinterpret_cast<uintptr_t>(&elec_hook);
	make_rel(out, kMeterSites[i].call ? 0xE8 : 0xE9, kMeterSites[i].va, target);
	out[5] = 0x90;
}

bool meter_feature_check(char *why, size_t why_size)
{
	return sig_check(game::kSigAddRage, why, why_size) && sig_check(game::kSigAddElec, why, why_size) &&
		sig_check(game::kSigCostGrenade1, why, why_size) && sig_check(game::kSigCostGrenade2, why, why_size) &&
		sig_check(game::kSigCostArmour1, why, why_size) && sig_check(game::kSigCostArmour2, why, why_size);
}

// All six or none, from 'present' (game thread, outside the update), after the build check.
bool meter_hooks_install()
{
	char why[300];
	if (!meter_feature_check(why, sizeof(why)))
	{
		snprintf(g_meter_hook_msg, sizeof(g_meter_hook_msg), "NOT installed: %s. Tick 'Also keep full (fallback)' instead", why);
		wlog(lvl::error, "Infinite rage / charge: code hooks not installed: %s. Only the fallback 'Also keep full' can work.", why);
		return false;
	}
	uint8_t *t = tramp_page();
	if (!t)
	{
		snprintf(g_meter_hook_msg, sizeof(g_meter_hook_msg), "NOT installed: no memory for the trampolines");
		wlog(lvl::error, "Infinite rage / charge: VirtualAlloc for the trampolines failed (error %lu).", GetLastError());
		return false;
	}
	pin_self();
	// trampolines at +32 / +48 of the shared page (the passive hooks use +0 / +16)
	uint8_t *tr = t + 32, *te = t + 48;
	memcpy(tr, kOrigAddRage, 6);
	make_rel(tr + 6, 0xE9, reinterpret_cast<uintptr_t>(tr + 6), game::kAddRage + game::kAddRageStolen);
	memcpy(te, kOrigAddElec, 6);
	make_rel(te + 6, 0xE9, reinterpret_cast<uintptr_t>(te + 6), game::kAddElec + game::kAddElecStolen);
	tramp_seal(tr, 32);
	g_tramp_rage = reinterpret_cast<Handler_fn>(tr);
	g_tramp_elec = reinterpret_cast<Handler_fn>(te);

	int done = 0;
	uint8_t pb[6][6];
	for (int i = 0; i < 6; ++i)
	{
		meter_patch_bytes(i, pb[i]);
		if (!code_write(kMeterSites[i].va, kMeterSites[i].orig, pb[i], 6))
			break;
		++done;
	}
	if (done != 6)
	{
		for (int i = done - 1; i >= 0; --i)
			code_write(kMeterSites[i].va, pb[i], kMeterSites[i].orig, 6);
		snprintf(g_meter_hook_msg, sizeof(g_meter_hook_msg), "NOT installed: a code write failed (see log). Tick 'Also keep full (fallback)' instead");
		CodeSite cs[6];
		for (int i = 0; i < 6; ++i)
			cs[i] = { kMeterSites[i].va, kMeterSites[i].orig, 6 };
		char lb[200];
		wlog(lvl::error, "Infinite rage / charge: writing the code hooks failed at 0x%08X; %s.", (unsigned)kMeterSites[done].va,
			code_left_text(code_sites_left(cs, 6), true, lb, sizeof(lb)));
		return false;
	}
	g_meter_hooks = true;
	snprintf(g_meter_hook_msg, sizeof(g_meter_hook_msg), "code hooks installed (add_rage, add_electrify_power, grenade and armour costs)");
	wlog(lvl::info, "Infinite rage / charge: code hooks installed: add_rage 0x691139 -> 0x%08X (trampoline 0x%08X), "
		"add_electrify_power 0x69127C -> 0x%08X (trampoline 0x%08X), cost stores 0x6A6352, 0x6A637B, 0x6A717C, 0x6A71AA -> call 0x%08X, "
		"0x%08X, 0x%08X, 0x%08X.",
		(unsigned)reinterpret_cast<uintptr_t>(&rage_hook), (unsigned)reinterpret_cast<uintptr_t>(tr),
		(unsigned)reinterpret_cast<uintptr_t>(&elec_hook), (unsigned)reinterpret_cast<uintptr_t>(te),
		(unsigned)reinterpret_cast<uintptr_t>(&cost_thunk_g1), (unsigned)reinterpret_cast<uintptr_t>(&cost_thunk_g2),
		(unsigned)reinterpret_cast<uintptr_t>(&cost_thunk_a1), (unsigned)reinterpret_cast<uintptr_t>(&cost_thunk_a2));
	return true;
}

// Original bytes back wherever a site still holds our patch (unload, or a stale patch found by AddonInit after
// a pinned reload). Returns the number of sites restored.
int meter_hooks_uninstall()
{
	InterlockedExchange(&g_meter_live, 0);
	int restored = 0;
	for (int i = 5; i >= 0; --i)
	{
		uint8_t pb[6];
		meter_patch_bytes(i, pb);
		if (code_restore(kMeterSites[i].va, pb, kMeterSites[i].orig, 6))
			++restored;
	}
	g_meter_hooks = false;
	return restored;
}

static SumState g_meter_sum;
void meter_log_summary(bool force)
{
	const LONG cur[6] = { g_hk_rage_calls, g_hk_rage_blocked, g_hk_elec_calls, g_hk_elec_blocked, g_hk_grenade_blocked, g_hk_armour_blocked };
	LONG d[6];
	if (!sum_due(g_meter_sum, cur, force, d))
		return;
	wlog(lvl::info, "Infinite rage / charge hooks since last summary: add_rage x%ld (%ld decreases blocked), add_electrify_power x%ld "
		"(%ld blocked), grenade costs blocked %ld, armour costs blocked %ld.", d[0], d[1], d[2], d[3], d[4], d[5]);
}

// Per-frame part from 'present': the fallback (meter = max) and the electric armour sub-box.
void meter_apply(const Status &s)
{
	for (int i = 0; i < 2; ++i)
	{
		const Hero &h = s.hero[i];
		if (!h.found || (!h.human && !(h.partner && g_have.meter_partner)))
			continue;
		const uintptr_t m = members_of(h.entity);
		int32_t type = -1;
		uint32_t oc = 0, om = 0;
		if (!m || !rd(m + game::kCR_CharacterType, type) || !meter_offsets(type, oc, om))
			continue;
		float mx = 0, c = 0;
		if (!rd(m + om, mx) || !rd(m + oc, c))
			continue;
		if (!(mx > 0.0f && mx < 10.0f) || !isfinite(c)) // 0 = special not unlocked yet; also NaN / garbage
			continue;
		if (g_have.meter_full && c < mx)
			wr<float>(m + oc, mx);
		if (type == game::kCharType_NiteOwl && g_have.meter_armour)
		{
			float a = 0;
			if (rd(m + game::kCR_ChargesPower, a) && isfinite(a) && a > 0.0f && a < mx)
				wr<float>(m + game::kCR_ChargesPower, mx); // only after the player activated the armour
		}
	}
}
