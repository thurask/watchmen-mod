// ov_game.cpp - Watchmen Menu: overlays group, game side (world overlays, statistics, engine log). 0.2.0-preview7 (review finding
// MIN-7): one translation unit of the split of the former single watchmen_menu.cpp; include order and the shared declarations:
// wm_common.h.
#include "wm_common.h"
#include "ov_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "hooks_enemy.h"
#include "ov_ui.h"

// [until 0.2.0-preview7 the header src/ov_game.h, now part of ov_game.cpp; review finding MIN-7]
// ov_game.h - Watchmen Menu 0.2.0-preview6, overlays group, game side (s20/research_overlays.md). Was included once by
// watchmen_menu.cpp right after cam_game.h (it uses Status / Hero / derives_from / list helpers / rd_cstr / read_names /
// base_name / native_is / the stats hook / probes.h / rd32 / rdf, all defined above it). Nothing here has run in the game yet.
//
// What it does, all on the game thread in 'present' (ov_present) unless noted:
//   * reads the frame's camera from the MasterRA render singleton [0xE165AC] (+0x140 P, +0x180 V, +0x1C0 V*P) with the
//     self-checks of ov.h, and builds the list of things to draw (health bars, NPC labels, damage numbers, the statistics
//     block) in normalised screen coordinates; the ImGui callbacks (ov_ui.h) only draw that list (no game memory there);
//   * damage numbers come from the session-stats hook on the DecreaseHealth exit (records in g_dn_ring, hooks_enemy.cpp);
//   * statistics: read-only copies of the counters GfxConsole pages 1 and 3 print; (experimental) the GfxConsole page int;
//   * engine log (experimental): re-points the compiled-out debug prints (E8 rel32 -> the empty stub 0x48D561) to a
//     register- and FPU-preserving thunk; wm_log_capture (any thread) formats into a ring under its own lock;
//   * six read-only probes (files in watchmen_menu_reports\probes, copied by "Send logs").

static_assert((int)W_HUMAN == (int)ov::WHO_HUMAN && (int)W_PARTNER == (int)ov::WHO_PARTNER && (int)W_OTHER == (int)ov::WHO_OTHER, "who codes");

// =====================================================================================================================
// feature availability (signatures; a mismatch disables only that feature)
// =====================================================================================================================
volatile LONG g_ov_crosshair = 0, g_ov_items_closed = 0; // 0.2.0-preview16 (ov_ui.cpp draw_world)
bool g_ov_feat_world = false, g_ov_feat_stats = false, g_ov_feat_gc = false, g_ov_feat_log = false;
char g_ov_world_msg[200] = "not checked", g_ov_stats_msg[200] = "not checked", g_ov_log_msg[200] = "not checked";

static bool ov_sig_group(const game::Signature *sg, int n, char *msg, size_t mn, const char *what)
{
	char why[300];
	for (int i = 0; i < n; ++i)
		if (!sig_check(sg[i], why, sizeof(why)))
		{
			snprintf(msg, mn, "off (signature of %s at 0x%08X differs)", sg[i].what, (unsigned)sg[i].va);
			wlog(lvl::error, "%s: off (signature of %s at 0x%08X differs). Only this feature is disabled.", what, sg[i].what, (unsigned)sg[i].va);
			return false;
		}
	snprintf(msg, mn, "ok");
	return true;
}

void ov_feature_check()
{
	g_ov_feat_world = ov_sig_group(game::kSigOvWorld, 4, g_ov_world_msg, sizeof(g_ov_world_msg), "World overlays");
	g_ov_feat_stats = ov_sig_group(game::kSigOvStats, 1, g_ov_stats_msg, sizeof(g_ov_stats_msg), "Engine statistics");
	char m[200];
	g_ov_feat_gc = g_ov_feat_stats && ov_sig_group(game::kSigOvStats + 1, 2, m, sizeof(m), "Statistics overlay (GfxConsole page)");
	if (g_ov_feat_stats && !g_ov_feat_gc)
		snprintf(g_ov_stats_msg, sizeof(g_ov_stats_msg), "readout ok; the game's own overlay page: %s", m);
	g_ov_feat_log = ov_sig_group(&game::kSigLogStub, 1, g_ov_log_msg, sizeof(g_ov_log_msg), "Engine log");
}

// =====================================================================================================================
// camera (once per frame)
// =====================================================================================================================
OvCam g_ovc;
static bool g_ovc_logged_ok = false;
static ULONGLONG g_ovc_disagree_logged = 0;

static void ov_cam_read()
{
	OvCam &c = g_ovc;
	c.ok = false;
	c.M = rdp(game::kMasterRA);
	if (!c.M)
	{
		snprintf(c.why, sizeof(c.why), "no renderer yet");
		return;
	}
	ov::CamIn &in = c.in;
	uint32_t vpc = 0;
	if (!rd(c.M + game::kMR_ViewProj, in.VP) || !rd(c.M + game::kMR_View, in.V) || !rd(c.M + game::kMR_Proj, in.P) ||
		!rd(c.M + game::kMR_CamPos, in.pos) || !rd(c.M + game::kMR_ViewportIndex, in.vp_index) || !rd(game::kViewportCount, vpc))
	{
		snprintf(c.why, sizeof(c.why), "camera block not readable");
		return;
	}
	in.cam = (uint32_t)rdp(c.M + game::kMR_Camera);
	in.vp_count = (int32_t)(vpc & 0xFFFFFF);
	if (const char *w = ov::cam_check_fast(in))
	{
		snprintf(c.why, sizeof(c.why), "%s", w);
		return;
	}
	const ULONGLONG now = GetTickCount64();
	if (!c.full_at || now - c.full_at >= 1000)
	{
		c.full_at = now;
		const char *w = ov::cam_check_full(in, &c.residual);
		c.full_ok = w == nullptr;
		ov::cam_derive(in.P, c.fov, c.aspect, c.nearc, c.farc);
		if (!c.full_ok && (!g_ovc_disagree_logged || now - g_ovc_disagree_logged >= 30000))
		{
			g_ovc_disagree_logged = now;
			wlog(lvl::warn, "World overlays: the camera matrices disagree (V*P vs the stored V*P: residual %.3g, P23 %.4f, P33 %.4f); overlays hidden.",
				c.residual, in.P[11], in.P[15]);
		}
	}
	if (!c.full_ok)
	{
		snprintf(c.why, sizeof(c.why), "camera matrices disagree");
		return;
	}
	c.ok = true;
	c.why[0] = 0;
	if (!g_ovc_logged_ok)
	{
		g_ovc_logged_ok = true;
		wlog(lvl::info, "World overlays: camera ok (fov %.1f deg, aspect %.3f, near %.2f, far %.0f).", c.fov, c.aspect, c.nearc, c.farc);
	}
}

// =====================================================================================================================
// the draw list handed to the ImGui callbacks (normalised device coordinates; pixels are made at draw time)
// =====================================================================================================================
static OvItem g_ov_build[kOvItems];
static int g_ov_build_n = 0;
OvItem g_ov_items[kOvItems];      // under g_ov_lock
int g_ov_items_n = 0;
char g_ov_stats_lines[6][240];    // the statistics block (top-left), under g_ov_lock
int g_ov_stats_n = 0;
CRITICAL_SECTION g_ov_lock;
bool g_ov_lock_ready = false;
float g_ov_disp[2] = { 0, 0 };    // ImGui DisplaySize seen by the last draw (for the camera probe)
volatile LONG g_ov_calls[3][2];   // [OSD, event, Watchmen window][menu open, closed]
int g_ov_last_imgui_frame = -1;
volatile LONG g_ov_drawn_frames = 0;
bool g_ov_registered = false;     // "OSD" overlay + reshade_overlay event registered (experimental box)
bool g_ov_hidden = false;         // hotkey: hide every world overlay (session only)
char g_ov_hide_why[120] = "";
static char g_ov_hide_logged[120] = "";

static OvItem *ov_add(uint8_t kind)
{
	if (g_ov_build_n >= kOvItems)
		return nullptr;
	OvItem *it = &g_ov_build[g_ov_build_n++];
	memset(it, 0, sizeof(*it));
	it->kind = kind;
	it->alpha = 1.0f;
	return it;
}

// =====================================================================================================================
// characters
// =====================================================================================================================
OvChar g_ov_chars[128];
int g_ov_nchars = 0;
struct DeadAt { uintptr_t e; ULONGLONG t; };
static DeadAt g_ov_dead[64];
static int g_ov_dead_n = 0;
struct VariantCache { uintptr_t e, vis; char name[64]; };
static VariantCache g_ov_var[64];
static int g_ov_var_n = 0;
static uintptr_t g_ov_lsc = 0;

bool ov_type_name(uintptr_t e, char *out, size_t n)
{
	out[0] = 0;
	const uintptr_t ct = e ? rdp(e + game::kEntClassType) : 0;
	return ct && rd_cstr(rdp(ct + game::kType_NameCstr), out, n);
}

// 1 = AI brain eye, 0 = fallback pivot + 1.8 m, -1 = the pivot itself is not readable (nothing written then)
static int ov_anchor(uintptr_t e, uintptr_t m, float pivot[3], float anchor[3])
{
	float pv[3];
	if (!rd(e + game::kPivotWorldPos, pv) || !ov::finite_all(pv, 3, 1e6f))
		return -1;
	memcpy(pivot, pv, 12);
	const uintptr_t brain = rdp(m + game::kCR_AiBrain);
	float ey[3];
	if (brain && rd(brain + game::kBrain_EyePos, ey) && ov::finite_all(ey, 3, 1e6f) && fabsf(ey[0] - pv[0]) < 5.0f && fabsf(ey[2] - pv[2]) < 5.0f &&
		ey[1] - pv[1] > -1.0f && ey[1] - pv[1] < 4.0f)
	{
		memcpy(anchor, ey, 12);
		return 1;
	}
	memcpy(anchor, pv, 12);
	anchor[1] += 1.8f;
	return 0;
}

static void ov_read_chars(const Status &s)
{
	g_ov_nchars = 0;
	if (!s.clm)
		return;
	// build 8 (review B13): the whole active list (cap 1024, not its first 128 entries: the list is not distance-ordered); the
	// nearest 128 characters are kept below
	static uintptr_t ents[1024];
	const int n = list_read(rdp(s.clm + game::kCL_ActiveList), ents, 1024);
	int far_i = -1; // index of the farthest kept character while the table is full
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t e = ents[i];
		if (!e || !derives_from(e, game::kClassCharacterRoot))
			continue;
		const uintptr_t m = members_of(e);
		int32_t ph = 0;
		if (!m || (rd(m + game::kCR_IsPlaceholder, ph) && ph != 0))
			continue;
		OvChar c = {};
		c.e = e, c.m = m;
		c.hero_index = -1;
		if (!rd(m + game::kCR_Health, c.health) || !sane_float(c.health))
			continue;
		c.maxh = max_health_of(m);
		c.type = rd32(m + game::kCR_CharacterType, -1);
		uint8_t fl = 0;
		c.enabled = rd(e + game::kNode_Flags, fl) && (fl & 1);
		for (int h = 0; h < 2; ++h)
			if (s.hero[h].found && s.hero[h].entity == e)
			{
				c.hero = true, c.hero_index = h, c.human = s.hero[h].human, c.partner = s.hero[h].partner;
			}
		const int an = ov_anchor(e, m, c.pivot, c.anchor);
		if (an < 0)
			continue;
		c.eye_ok = an > 0;
		const float *cp = g_ovc.in.pos;
		const float dx = c.pivot[0] - cp[0], dy = c.pivot[1] - cp[1], dz = c.pivot[2] - cp[2];
		c.dist = sqrtf(dx * dx + dy * dy + dz * dz);
		if (g_ov_nchars < 128)
		{
			g_ov_chars[g_ov_nchars++] = c;
			continue;
		}
		if (far_i < 0)
			for (int k = 0; k < 128; ++k)
				if (far_i < 0 || g_ov_chars[k].dist > g_ov_chars[far_i].dist)
					far_i = k;
		if (c.dist < g_ov_chars[far_i].dist)
		{
			g_ov_chars[far_i] = c; // replace the farthest kept one, then find the new farthest
			far_i = -1;
		}
	}
}

// 1.5 s after death the bar goes (the map is pruned when the entity leaves the list)
static bool ov_dead_expired(uintptr_t e, float health, ULONGLONG now)
{
	int k = -1;
	for (int i = 0; i < g_ov_dead_n; ++i)
		if (g_ov_dead[i].e == e)
			k = i;
	if (health > 0.0f)
	{
		if (k >= 0)
			g_ov_dead[k] = g_ov_dead[--g_ov_dead_n];
		return false;
	}
	if (k < 0)
	{
		if (g_ov_dead_n < 64)
			g_ov_dead[g_ov_dead_n++] = { e, now };
		return false;
	}
	return now - g_ov_dead[k].t > 1500;
}
static void ov_dead_prune()
{
	for (int i = 0; i < g_ov_dead_n;)
	{
		bool in = false;
		for (int j = 0; j < g_ov_nchars && !in; ++j)
			in = g_ov_chars[j].e == g_ov_dead[i].e;
		if (in)
			++i;
		else
			g_ov_dead[i] = g_ov_dead[--g_ov_dead_n];
	}
}

static const char *ov_variant(uintptr_t e, uintptr_t m)
{
	const uintptr_t vis = rdp(m + game::kCR_Visual);
	for (int i = 0; i < g_ov_var_n; ++i)
		if (g_ov_var[i].e == e && g_ov_var[i].vis == vis)
			return g_ov_var[i].name;
	VariantCache v = {};
	v.e = e, v.vis = vis;
	// 0.2.0-preview19: the outfit (collection member) the character took at its spawn, from the outfit-copy call; without it the first
	// model name after the skeleton (slot 0 is the skeleton, which named every Dominatrix "Female_Skeleton")
	if (const uintptr_t mem = vis ? of_member_of(vis) : 0)
		rd_cstr(rdp(mem + game::kEntName), v.name, sizeof(v.name));
	if (!v.name[0] && vis && native_is(vis, game::kNativeCharacter))
	{
		static Names nm;
		read_names(vis, nm);
		for (int i = 1; i < nm.n; ++i)
			if (nm.s[i][0])
			{
				snprintf(v.name, sizeof(v.name), "%s", base_name(nm.s[i]));
				char *dot = strrchr(v.name, '.');
				if (dot)
					*dot = 0;
				break;
			}
	}
	if (g_ov_var_n >= 64)
		g_ov_var_n = 0;
	g_ov_var[g_ov_var_n] = v;
	return g_ov_var[g_ov_var_n++].name;
}

// ---- AI root behaviour and current behaviour [code: research 5.1]
struct OvAi { uintptr_t bh, root, cur; int kind; int32_t istate, mod; char root_t[64], cur_t[64]; };
static void ov_ai(uintptr_t m, OvAi &a)
{
	memset(&a, 0, sizeof(a));
	a.istate = a.mod = -1;
	a.bh = rdp(m + game::kCR_BehaviorHandler);
	const uintptr_t bhm = members_of(a.bh);
	a.root = bhm ? rdp(bhm + game::kBH_ActiveRoot) : 0;
	if (!a.root)
		return;
	ov_type_name(a.root, a.root_t, sizeof(a.root_t));
	a.kind = ov::root_kind(a.root_t);
	const uintptr_t rm = members_of(a.root);
	if (!rm)
		return;
	if (a.kind == 1)
	{
		a.istate = rd32(rm + game::kEnemy_IState, -1);
		a.cur = rdp(rm + game::kEnemy_CurBehavior);
	}
	else if (a.kind == 2)
	{
		a.istate = rd32(rm + game::kPartner_IState, -1);
		a.mod = rd32(rm + game::kPartner_ModState, -1);
		a.cur = rdp(rm + game::kPartner_CurBehavior);
	}
	if (a.cur)
		ov_type_name(a.cur, a.cur_t, sizeof(a.cur_t));
}

// ---- animation chain (AnimationCtrl.command_get_animation_state_id 0x5B2E6E) [code]; every step checked
static uintptr_t ov_list_elem0(uintptr_t list_obj)
{
	const uintptr_t st = list_obj ? rdp(list_obj + game::kListStorage) : 0;
	const uintptr_t arr = st ? rdp(st + 4) : 0;
	return arr ? rdp(arr) : 0;
}
void ov_anim(uintptr_t m, OvAnim &a)
{
	memset(&a, 0, sizeof(a));
	a.id = -1;
	a.weight = a.pos = a.played = NAN;
	a.ac = rdp(m + game::kCR_AnimCtrl);
	a.am = members_of(a.ac);
	a.bl = a.am ? rdp(a.am + game::kAM_BankList) : 0;
	if (!a.bl || !rd(a.bl + game::kListCount, a.blraw) || !(a.blraw & 0xFFFFFF))
		return;
	a.b0 = ov_list_elem0(a.bl);
	a.bb = a.b0 ? rdp(a.b0 + 4) : 0;
	a.pl = a.bb ? rdp(a.bb) : 0;
	const uintptr_t ti = rdp(game::kPageListTI);
	a.slots = ti ? rd32(ti + 0x30, 0) : 0;
	if (!a.pl || a.slots <= 0 || a.slots > 16 || !rd(a.pl + game::kListCount, a.plraw))
		return;
	a.n = (int32_t)(a.plraw & 0xFFFFFF) / a.slots;
	if (a.n <= 0 || a.n > 64)
		return;
	const uintptr_t st = rdp(a.pl + game::kListStorage);
	const uintptr_t arr = st ? rdp(st + 4) : 0;
	a.pe = arr ? rdp(arr + (uintptr_t)(a.n - 1) * (uintptr_t)a.slots * 4) : 0;
	a.pg = a.pe ? rdp(a.pe + 4) : 0;
	if (!a.pg)
		return;
	a.weight = rdf(a.pg + game::kPage_Weight);
	a.pos = rdf(a.pg + game::kPage_PlayPos);
	a.played = rdf(a.pg + game::kPage_Played);
	a.looping = rd32(a.pg + game::kPage_Looping, -1);
	a.est = rdp(a.pg + game::kPage_State);
	const uintptr_t esm = members_of(a.est);
	a.id = esm ? rd32(esm + game::kAS_StateId, -1) : -1;
	if (a.est)
		rd_cstr(rdp(a.est + game::kEntName), a.name, sizeof(a.name));
	a.ok = true;
}

static void ov_target_name(const Status &s, uintptr_t t, char *out, size_t n)
{
	out[0] = 0;
	if (!t)
		return;
	for (int h = 0; h < 2; ++h)
		if (s.hero[h].found && s.hero[h].entity == t)
		{
			snprintf(out, n, "%s", h == 0 ? "Rorschach" : "Nite Owl");
			return;
		}
	const int32_t ty = rd32(members_of(t) + game::kCR_CharacterType, -99);
	const char *tn = ov::char_type_name(ty);
	if (tn)
		snprintf(out, n, "%s", tn);
	else
		snprintf(out, n, "0x%08X", (unsigned)t);
}

// =====================================================================================================================
// damage numbers
// =====================================================================================================================
struct Floater { bool used; uintptr_t victim; float world[3]; ULONGLONG t0; char text[16]; int col; };
static Floater g_ov_float[48];
static LONG g_dn_rd = 0, g_dn_probe_rd = 0;
int g_dn_dropped = 0;
static uint32_t g_ov_lcg = 0x1234567u;
static bool g_dn_logged_on = false;
char g_dn_msg[300] = "";

static const ImU32 kDmgCols[5] = { IM_COL32(255, 80, 80, 255), IM_COL32(255, 255, 255, 255), IM_COL32(120, 190, 255, 255), IM_COL32(170, 170, 170, 255),
	IM_COL32(255, 220, 60, 255) };

static void ov_spawn(const ov::DmgEv &ev, ULONGLONG now)
{
	const uintptr_t e = ev.victim;
	if (!e || !derives_from(e, game::kClassCharacterRoot))
		return;
	const uintptr_t m = members_of(e);
	float pivot[3], anchor[3];
	if (!m)
		return;
	if (ov_anchor(e, m, pivot, anchor) < 0)
		return;
	int k = 0;
	for (int i = 0; i < 48; ++i)
	{
		if (!g_ov_float[i].used)
		{
			k = i;
			break;
		}
		if (g_ov_float[i].t0 < g_ov_float[k].t0)
			k = i; // oldest replaced
	}
	Floater &f = g_ov_float[k];
	f.used = true;
	f.victim = e;
	memcpy(f.world, anchor, 12);
	f.world[0] += ov::jitter(g_ov_lcg);
	f.world[2] += ov::jitter(g_ov_lcg) * 0.5f;
	f.world[1] += 0.45f;
	f.t0 = now;
	ov::dmg_text(ev.lost, ev.ko != 0, f.text, sizeof(f.text));
	f.col = ov::dmg_colour(ev.who_v, ev.who_i, ev.ko != 0);
}

// =====================================================================================================================
// statistics
// =====================================================================================================================
struct OvStats
{
	float realdt, wait_phys, main_sim, cloth_sim;
	int32_t batches, tris, verts, lights, vis_lights, shadow_lights;
	int32_t px[10]; // actors, joints, pairs, dynamic, awake, static shapes, dynamic shapes, contacts, axis, solver
	uintptr_t gfx;
	bool ok;
};
static const uintptr_t kPxAddr[10] = { game::kPxActors, game::kPxJoints, game::kPxPairs, game::kPxDynActors, game::kPxAwake, game::kPxStaticShapes,
	game::kPxDynShapes, game::kPxContacts, game::kPxAxis, game::kPxSolver };
static const char *const kPxName[10] = { "actors", "joints", "pairs", "dynamic", "awake", "static shapes", "dynamic shapes", "contacts", "axis", "solver bodies" };

static void ov_stats_read(OvStats &o)
{
	memset(&o, 0, sizeof(o));
	o.realdt = rdf(game::kRealDt);
	o.wait_phys = rdf(game::kWaitForPhys);
	o.main_sim = rdf(game::kMainSim);
	o.cloth_sim = rdf(game::kClothSim);
	o.gfx = rdp(game::kGfx);
	o.batches = o.tris = o.verts = o.vis_lights = o.shadow_lights = -1;
	if (o.gfx)
	{
		o.batches = rd32(o.gfx + game::kGfx_Batches, -1);
		o.tris = rd32(o.gfx + game::kGfx_Tris, -1);
		o.verts = rd32(o.gfx + game::kGfx_Verts, -1);
		o.vis_lights = rd32(o.gfx + game::kGfx_VisLights, -1);
		o.shadow_lights = rd32(o.gfx + game::kGfx_ShadowLights, -1);
	}
	const uintptr_t ll = rdp(game::kLightList);
	o.lights = ll ? (rd32(ll + 4, 0) & 0xFFFFFF) : -1;
	for (int i = 0; i < 10; ++i)
		o.px[i] = rd32(kPxAddr[i], -1);
	o.ok = isfinite(o.realdt);
}

// ---- (experimental) the game's own statistics overlay: GfxConsole page int
bool g_gc_want = false;           // session only (the experimental box)
int g_gc_page_want = 1;           // 1 performance, 2 memory, 3 sound and PhysX, 4 log box
int g_gc_written = 0;             // the page the add-on wrote (0: none)
char g_gc_msg[300] = "off";
int g_gc_msg_level = 0;
static ULONGLONG g_gc_check_at = 0;

// true when [obj] is a readable object whose vtable slot points into the exe's code section
static bool gc_vcall_ok(uintptr_t obj, uint32_t slot)
{
	if (!obj)
		return false;
	const uintptr_t vt = rdp(obj);
	const uintptr_t fn = vt ? rdp(vt + slot) : 0;
	const uintptr_t lo = game::kImageBase + game::kTextRva, hi = lo + game::kTextSize;
	return fn >= lo && fn < hi;
}

// 0.2.0-preview6 review fix: the game's draw for pages 2..4 follows pointers it never checks (see ov_sigs.h).
// Returns nullptr when the page can be shown, otherwise the reason it is refused (nothing is written then).
static const char *gc_page_why(int page, uintptr_t g)
{
	if (page == 2)
	{
		const uintptr_t dh = rdp(game::kGcDefragHeap), h0 = rdp(game::kGcHeap0);
		if (!gc_vcall_ok(dh, 0x54) || !gc_vcall_ok(dh, 0x50))
			return "page 2 refused: the game's defrag heap (0xD8FCE8) does not exist or does not look as expected";
		const uintptr_t sub = rdp(dh + 0x1C);
		if (!sub || !range_ok(sub + 0x3C, 4, false))
			return "page 2 refused: the defrag heap's statistics block (+0x1C) is missing";
		if (!gc_vcall_ok(h0, 0x54))
			return "page 2 refused: the game's first heap (0xD8FCDC) does not exist or does not look as expected";
	}
	if (page == 3 || page == 4)
	{
		const uintptr_t snd = rdp(game::kGcSoundSys);
		if (!gc_vcall_ok(snd, page == 3 ? 0x0C : 0x20) || (page == 3 && !range_ok(snd, 0x244, false)))
			return page == 3 ? "page 3 refused: the game's sound system (0xD929AC) does not exist (audio failed to start?)"
			                 : "page 4 refused: the game's sound system (0xD929AC) does not exist (audio failed to start?)";
	}
	if (page == 4 && !rdp(g + game::kGc_TextBox))
		return "page 4 refused: the console's text box (+0x10) was not created";
	return nullptr;
}

static void gc_step()
{
	const ULONGLONG now = GetTickCount64();
	const uintptr_t g = rdp(game::kGfxConsole);
	if (!g_gc_want || !g_ov_feat_gc)
	{
		if (g_gc_written)
		{
			int32_t page = -1;
			if (g && range_ok(g, 0x10, true) && rd(g + game::kGc_Page, page) && page == g_gc_written)
			{
				const int32_t z = 0;
				wr(g + game::kGc_Page, z);
				wlog(lvl::info, "Statistics overlay: page set back to 0.");
			}
			else
				wlog(lvl::info, "Statistics overlay: page not set back (it is no longer the add-on's value).");
			g_gc_written = 0;
		}
		snprintf(g_gc_msg, sizeof(g_gc_msg), "%s", g_ov_feat_gc ? "off" : "unavailable (signature check)");
		g_gc_msg_level = g_ov_feat_gc ? 0 : 1;
		return;
	}
	if (g_gc_written == g_gc_page_want && now < g_gc_check_at)
		return;
	g_gc_check_at = now + 1000;
	int32_t page = -1;
	float scale = NAN;
	uint8_t enabled = 0;
	if (!g || !range_ok(g, 0x10, true) || !rd(g + game::kGc_Page, page) || !rd(g + game::kGc_Scale, scale) || !rd(g + game::kGc_Enabled, enabled))
	{
		snprintf(g_gc_msg, sizeof(g_gc_msg), "not now: the game's statistics console object does not exist (yet)");
		g_gc_msg_level = 1;
		return;
	}
	if (page < 0 || page > 4 || !isfinite(scale) || scale < 0.1f || scale > 10.0f)
	{
		snprintf(g_gc_msg, sizeof(g_gc_msg), "refused: the console object does not look as expected (page %d, scale %.3g)", (int)page, scale);
		g_gc_msg_level = 1;
		return;
	}
	if (!enabled)
	{
		snprintf(g_gc_msg, sizeof(g_gc_msg), "the game's config switches it off (gfxconsole = false in local_config.txt); nothing written");
		g_gc_msg_level = 1;
		return;
	}
	if (page == g_gc_page_want)
	{
		if (g_gc_written != g_gc_page_want)
			g_gc_written = g_gc_page_want;
		snprintf(g_gc_msg, sizeof(g_gc_msg), "page %d is set (GfxConsole 0x%08X)", g_gc_page_want, (unsigned)g);
		g_gc_msg_level = 0;
		return;
	}
	if (const char *why = gc_page_why(g_gc_page_want, g))
	{
		if (strcmp(g_gc_msg, why) != 0)
			wlog(lvl::warn, "Statistics overlay: %s; nothing written.", why);
		snprintf(g_gc_msg, sizeof(g_gc_msg), "%s", why);
		g_gc_msg_level = 1;
		return;
	}
	const int32_t v = g_gc_page_want;
	if (!wr(g + game::kGc_Page, v))
	{
		snprintf(g_gc_msg, sizeof(g_gc_msg), "the write failed");
		g_gc_msg_level = 1;
		return;
	}
	g_gc_written = g_gc_page_want;
	snprintf(g_gc_msg, sizeof(g_gc_msg), "page %d written (GfxConsole 0x%08X)", g_gc_page_want, (unsigned)g);
	g_gc_msg_level = 0;
	wlog(lvl::info, "Statistics overlay: page %d written (GfxConsole 0x%08X, scale %.2f, enabled %d).", g_gc_page_want, (unsigned)g, scale, (int)enabled);
}

// =====================================================================================================================
// engine log (experimental): re-points the compiled-out prints to wm_log_thunk
// =====================================================================================================================
extern "C" {
void wm_log_thunk();
void __cdecl wm_log_capture(uint32_t ret, const uint32_t *args);
}
// all registers, EFLAGS and the x87 / SSE state are kept (fxsave); the FPU is reset for the C code (fninit); cdecl: the
// caller pops its arguments, exactly as with the original 'ret'
asm(".text\n"
	".globl _wm_log_thunk\n"
	"_wm_log_thunk:\n"
	"  pushfl\n"
	"  pushal\n"                 // 36 bytes pushed: [esp+36] = return address (site + 5), [esp+40] = fmt, then the varargs
	"  movl %esp, %ebp\n"
	"  subl $528, %esp\n"
	"  andl $-16, %esp\n"
	"  fxsave (%esp)\n"
	"  fninit\n"
	"  cld\n"
	"  leal 40(%ebp), %eax\n"
	"  pushl %eax\n"
	"  pushl 36(%ebp)\n"
	"  call _wm_log_capture\n"
	"  addl $8, %esp\n"
	"  fxrstor (%esp)\n"
	"  movl %ebp, %esp\n"
	"  popal\n"
	"  popfl\n"
	"  ret\n");

// 0.2.0-preview7 (review finding NIT-9, documentation only): allocated on the first use and never freed ON PURPOSE: the capture
// (wm_log_capture) runs on whatever thread calls a patched engine-log site, and another thread may be inside it (between the gate
// check and the ring push) when the sites are restored or the add-on uninitializes; freeing the ring could not be made safe without
// a lock on every captured call. One ring for the life of the process.
ov::LogRing *g_elog = nullptr;     // allocated on the first use
CRITICAL_SECTION g_elog_lock;
static bool g_elog_lock_ready = false;
static volatile LONG g_elog_on[2] = { 0, 0 }; // [messages, math checks]: the capture's gates
bool g_elog_want[2] = { false, false };
static bool g_elog_have[2] = { false, false };
bool g_elog_mirror = false;        // also write engine messages to watchmen_menu.log
int g_elog_patched[2], g_elog_skip_bytes[2], g_elog_skip_cross[2];
static ov::Rate g_elog_rate[logsites::kSiteCount];
volatile LONG g_elog_fmt_mismatch = 0, g_elog_dropped = 0, g_elog_calls = 0;
// 0.2.0-preview7 (review finding MAJ-2): a site called more than g_elog_hot_per_sec times within one second (lock-free per-site
// counter and second stamp) is marked hot; 'present' restores that site only (elog_restore_one), logs it and counts it; elog_apply
// skips hot sites until the group's box is unticked (which clears the marks). g_elog_hot: 0 no, 1 marked by a caller, 2 restored.
static constexpr LONG kElogHotPerSec = 2000;
static volatile LONG g_elog_hot_per_sec = kElogHotPerSec;
static volatile LONG g_elog_hits[logsites::kSiteCount], g_elog_hit_sec[logsites::kSiteCount], g_elog_hot[logsites::kSiteCount];
volatile LONG g_elog_hot_n = 0; // sites restored as too frequent (this session)
#ifdef WM_SELFTEST
extern "C" __declspec(dllexport) void wm_test_elog_hot_limit(long n) { InterlockedExchange(&g_elog_hot_per_sec, n > 0 ? n : kElogHotPerSec); }
#endif
DWORD g_elog_game_tid = 0;
uint32_t g_elog_mirror_pos = 0;
static ULONGLONG g_elog_mirror_min = 0;
static int g_elog_mirror_n = 0;
char g_elog_msg[300] = "";

static int elog_find(uint32_t site)
{
	int lo = 0, hi = (int)logsites::kSiteCount - 1;
	while (lo <= hi)
	{
		const int mid = (lo + hi) / 2;
		const uint32_t s = logsites::kSites[mid].site;
		if (s == site)
			return mid;
		if (s < site)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return -1;
}
static bool elog_readable(uintptr_t a, size_t n) { return range_query(a, n, false, nullptr); }

// Any thread (the game's loaders too). 0.2.0-preview7 (review finding MAJ-2), the order: site lookup, group gate, the per-site hit
// counter (hot-site disarm), the format compare (args points into the calling thread's own stack: the thunk passes 'leal 40(%ebp)'
// = the caller's pushed arguments [code], so it is read without a VirtualQuery), then a LOCK-FREE per-site rate pre-check, and only
// then the locked rate check, the VirtualQuery calls (varargs, format, frame counter) and the ring. Before: a VirtualQuery and the
// lock on every call, also when the second's 20 lines were used up [code; offline 1000 VirtualQuery calls for 1000 such calls, 0
// now, measured under Wine]. The format compare stays before the rate check (a mismatch is counted even when the rate is used up).
extern "C" void __cdecl wm_log_capture(uint32_t ret, const uint32_t *args)
{
	InterlockedIncrement(&g_elog_calls);
	const int idx = elog_find(ret - 5);
	if (idx < 0)
		return;
	const logsites::Site &s = logsites::kSites[idx];
	const int grp = s.kind == 0 ? 0 : 1;
	if (!InterlockedCompareExchange(&g_elog_on[grp], 0, 0) || !g_elog || !g_elog_lock_ready)
		return;
	const ULONGLONG now = GetTickCount64();
	const LONG sec = (LONG)(now / 1000);
	{
		// hits of this site in this second (lock-free; a race at a second boundary only shifts a few calls between seconds)
		if (g_elog_hit_sec[idx] != sec)
		{
			InterlockedExchange(&g_elog_hit_sec[idx], sec);
			InterlockedExchange(&g_elog_hits[idx], 0);
		}
		const LONG h = InterlockedIncrement(&g_elog_hits[idx]);
		if (h >= g_elog_hot_per_sec || g_elog_hot[idx])
		{
			if (h >= g_elog_hot_per_sec)
				InterlockedCompareExchange(&g_elog_hot[idx], 1, 0); // 'present' restores this site
			InterlockedIncrement(&g_elog_dropped);
			return;
		}
	}
	if (args[0] != s.fmt)
	{
		InterlockedIncrement(&g_elog_fmt_mismatch);
		return;
	}
	const uint32_t now_sec = (uint32_t)(now / 1000);
	{
		// lock-free pre-check of this site's rate (rate_ok below writes n before sec, so a reader that sees this second's stamp sees
		// its count too; a stale read can only drop one call more at a second boundary [inferred])
		const volatile ov::Rate &rt = g_elog_rate[idx];
		if (rt.sec == now_sec && rt.n >= ov::kRatePerSec)
		{
			InterlockedIncrement(&g_elog_dropped);
			return;
		}
	}
	EnterCriticalSection(&g_elog_lock);
	const bool pass = ov::rate_ok(g_elog_rate[idx], now_sec);
	LeaveCriticalSection(&g_elog_lock);
	if (!pass)
	{
		InterlockedIncrement(&g_elog_dropped);
		return;
	}
	const uintptr_t a = reinterpret_cast<uintptr_t>(args);
	const int words = range_query(a + 4, 96, false, nullptr) ? 24 : range_query(a + 4, 16, false, nullptr) ? 4 : 0;
	char text[ov::kLogText];
	if (!range_query(s.fmt, 1, false, nullptr))
		return;
	ov::safe_format(text, sizeof(text), reinterpret_cast<const char *>(s.fmt), args + 1, words, elog_readable);
	uint32_t frame = 0;
	if (range_query(game::kFrameCounter, 4, false, nullptr))
		frame = *reinterpret_cast<const volatile uint32_t *>(game::kFrameCounter);
	EnterCriticalSection(&g_elog_lock);
	ov::log_ring_push(*g_elog, idx, s.kind, text, now, frame, GetCurrentThreadId());
	LeaveCriticalSection(&g_elog_lock);
}

// reads the two 5-byte fields of a site (false if not readable)
static bool g_elog_text_ok = false; // the whole code section was readable at the start of this pass
static bool elog_site_bytes(const logsites::Site &s, uint8_t call5[5], uint8_t push5[5])
{
	if (!g_elog_text_ok && (!range_query(s.site, 5, false, nullptr) || !range_query(s.site - s.push_back, 5, false, nullptr)))
		return false;
	memcpy(call5, reinterpret_cast<const void *>(s.site), 5);
	memcpy(push5, reinterpret_cast<const void *>(s.site - s.push_back), 5);
	return true;
}
static int elog_state(const logsites::Site &s)
{
	uint8_t c[5], p[5];
	if (!elog_site_bytes(s, c, p))
		return ov::SITE_BAD_CALL;
	return ov::site_state(s.site, s.fmt, c, p, (uint32_t)reinterpret_cast<uintptr_t>(&wm_log_thunk));
}

// one site's rel32 compare-exchange (on: stub -> thunk, !on: thunk -> stub); 'page' / 'old' carry the page made writable by the
// caller's previous site (0: none yet). Returns 1 changed, 0 the bytes were not as expected, -1 VirtualProtect failed.
static int elog_site_write(const logsites::Site &s, bool on, uintptr_t &page, DWORD &old)
{
	const uint32_t thunk = (uint32_t)reinterpret_cast<uintptr_t>(&wm_log_thunk);
	const uintptr_t pg = (s.site + 1) & ~(uintptr_t)0xFFF; // the rel32 never crosses a page (it does not cross a 64-byte line)
	if (pg != page)
	{
		if (page)
		{
			DWORD dummy;
			VirtualProtect(reinterpret_cast<void *>(page), 0x1000, old, &dummy);
		}
		page = pg;
		if (!VirtualProtect(reinterpret_cast<void *>(page), 0x1000, PAGE_EXECUTE_READWRITE, &old))
		{
			page = 0;
			return -1;
		}
	}
	const LONG want_old = on ? (LONG)(game::kLogStub - (s.site + 5)) : (LONG)(thunk - (s.site + 5));
	const LONG repl = on ? (LONG)(thunk - (s.site + 5)) : (LONG)(game::kLogStub - (s.site + 5));
	return InterlockedCompareExchange(reinterpret_cast<volatile LONG *>(s.site + 1), repl, want_old) == want_old ? 1 : 0;
}
static void elog_page_done(uintptr_t page, DWORD old)
{
	if (page)
	{
		DWORD dummy;
		VirtualProtect(reinterpret_cast<void *>(page), 0x1000, old, &dummy);
	}
}

// patches (on) or restores (!on) every site of group g (0 messages, 1 math); returns the number changed. 0.2.0-preview7: a site
// marked hot (MAJ-2) is not patched again until its group's box is unticked
static int elog_apply(int g, bool on, int *skip_bytes = nullptr, int *skip_cross = nullptr, bool any_group = false, int *skip_hot = nullptr)
{
	uintptr_t page = 0;
	DWORD old = 0;
	int changed = 0, sb = 0, sc = 0, sh = 0;
	g_elog_text_ok = range_query(game::kImageBase + game::kTextRva, game::kTextSize, false, nullptr);
	for (unsigned i = 0; i < logsites::kSiteCount; ++i)
	{
		const logsites::Site &s = logsites::kSites[i];
		if (!any_group && (s.kind == 0 ? 0 : 1) != g)
			continue;
		const int st = elog_state(s);
		if (st == ov::SITE_CROSSES)
		{
			++sc;
			continue;
		}
		if (on ? st != ov::SITE_ORIGINAL : st != ov::SITE_OURS)
		{
			if (on && st != ov::SITE_OURS)
				++sb;
			continue;
		}
		if (on && InterlockedCompareExchange(&g_elog_hot[i], 0, 0))
		{
			++sh;
			continue;
		}
		const int r = elog_site_write(s, on, page, old);
		if (r > 0)
			++changed;
		else
			++sb;
	}
	elog_page_done(page, old);
	g_elog_text_ok = false;
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void *>(game::kImageBase + game::kTextRva), game::kTextSize);
	if (skip_bytes)
		*skip_bytes = sb;
	if (skip_cross)
		*skip_cross = sc;
	if (skip_hot)
		*skip_hot = sh;
	return changed;
}

// 0.2.0-preview7 (MAJ-2): 'present' restores one site marked hot (same compare-exchange and page protection as elog_apply)
static bool elog_restore_one(unsigned i)
{
	const logsites::Site &s = logsites::kSites[i];
	if (elog_state(s) != ov::SITE_OURS)
		return false;
	uintptr_t page = 0;
	DWORD old = 0;
	const bool ok = elog_site_write(s, false, page, old) > 0;
	elog_page_done(page, old);
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void *>(s.site), 5);
	return ok;
}
static const char *elog_kind_name(int kind) { return kind == 0 ? "message" : kind == 1 ? "math: Invalid Sqrt argument" : "math: Division by zero"; }

// AddonInit, before the build check: sites still pointing at this (pinned) add-on's thunk from an earlier load go back
int elog_restore_stale()
{
	if (!range_query(game::kLogStub, 1, false, nullptr))
		return 0;
	return elog_apply(0, false, nullptr, nullptr, true);
}

static void elog_step(const Status &)
{
	g_elog_game_tid = GetCurrentThreadId();
	for (int g = 0; g < 2; ++g)
	{
		if (g_elog_want[g] == g_elog_have[g])
			continue;
		g_elog_have[g] = g_elog_want[g];
		if (g_elog_have[g])
		{
			if (!g_ov_feat_log)
			{
				g_elog_want[g] = g_elog_have[g] = false;
				snprintf(g_elog_msg, sizeof(g_elog_msg), "unavailable: %s", g_ov_log_msg);
				continue;
			}
			if (!g_elog)
			{
				g_elog = static_cast<ov::LogRing *>(calloc(1, sizeof(ov::LogRing)));
				if (!g_elog)
				{
					g_elog_want[g] = g_elog_have[g] = false;
					snprintf(g_elog_msg, sizeof(g_elog_msg), "not enough memory for the log ring");
					continue;
				}
			}
			pin_self();
			int sb = 0, sc = 0;
			const int n = elog_apply(g, true, &sb, &sc);
			g_elog_patched[g] += n;
			g_elog_skip_bytes[g] = sb;
			g_elog_skip_cross[g] = sc;
			InterlockedExchange(&g_elog_on[g], 1);
			if (g == 0)
				wlog(lvl::info, "Engine log: %d message sites patched (%d skipped: %d bytes differ, %d cross a cache line).", n, sb + sc, sb, sc);
			else
				wlog(lvl::info, "Engine log: math warning sites patched: %d (%d skipped: %d bytes differ, %d cross a cache line).", n, sb + sc, sb, sc);
		}
		else
		{
			InterlockedExchange(&g_elog_on[g], 0);
			for (unsigned i = 0; i < logsites::kSiteCount; ++i) // 0.2.0-preview7 (MAJ-2): unticking the group clears its hot marks
				if ((logsites::kSites[i].kind == 0 ? 0 : 1) == g)
				{
					InterlockedExchange(&g_elog_hot[i], 0);
					InterlockedExchange(&g_elog_hits[i], 0);
				}
			const int n = elog_apply(g, false);
			int left = 0;
			for (unsigned i = 0; i < logsites::kSiteCount; ++i)
				if ((logsites::kSites[i].kind == 0 ? 0 : 1) == g && elog_state(logsites::kSites[i]) == ov::SITE_OURS)
					++left;
			g_elog_patched[g] = left;
			if (left)
				wlog(lvl::warn, "Engine log: %d sites could not be restored (bytes changed); the add-on stays loaded.", left);
			else
				wlog(lvl::info, "Engine log: all %s sites restored (%d).", g == 0 ? "message" : "math warning", n);
		}
	}
	// 0.2.0-preview7 (MAJ-2): sites marked hot by their callers go back to the game's stub, one by one, here on the game thread
	if (g_elog_have[0] || g_elog_have[1])
		for (unsigned i = 0; i < logsites::kSiteCount; ++i)
		{
			if (InterlockedCompareExchange(&g_elog_hot[i], 2, 1) != 1)
				continue;
			const logsites::Site &s = logsites::kSites[i];
			const bool ok = elog_restore_one(i);
			if (ok)
			{
				InterlockedIncrement(&g_elog_hot_n);
				const int g = s.kind == 0 ? 0 : 1;
				if (g_elog_patched[g] > 0)
					--g_elog_patched[g];
			}
			wlog(lvl::warn, "Engine log: site 0x%08X (%s) was called %ld times in one second; %s (too frequent to capture).", (unsigned)s.site,
				elog_kind_name(s.kind), (long)InterlockedCompareExchange(&g_elog_hits[i], 0, 0), ok ? "restored" : "could not be restored (bytes changed)");
		}
	// mirror to watchmen_menu.log (at most 200 lines a minute, prefix ENGINE)
	if (g_elog && g_elog_mirror)
	{
		const ULONGLONG now = GetTickCount64();
		if (now - g_elog_mirror_min >= 60000)
			g_elog_mirror_min = now, g_elog_mirror_n = 0;
		static char lines[32][ov::kLogText + 32];
		int nl = 0;
		EnterCriticalSection(&g_elog_lock);
		const uint32_t first = ov::log_ring_first(*g_elog);
		if (g_elog_mirror_pos < first)
			g_elog_mirror_pos = first;
		while (g_elog_mirror_pos < g_elog->total && nl < 32)
		{
			const ov::LogLine &l = g_elog->line[g_elog_mirror_pos % ov::kLogLines];
			if (g_elog_mirror_n < 200)
			{
				snprintf(lines[nl++], sizeof(lines[0]), "ENGINE %u %s%s", l.frame, l.tid != g_elog_game_tid ? "(loader thread) " : "", l.text);
				++g_elog_mirror_n;
			}
			++g_elog_mirror_pos;
		}
		LeaveCriticalSection(&g_elog_lock);
		for (int i = 0; i < nl; ++i)
			wlog(lvl::info, "%s", lines[i]);
	}
	else if (g_elog)
	{
		EnterCriticalSection(&g_elog_lock);
		g_elog_mirror_pos = g_elog->total;
		LeaveCriticalSection(&g_elog_lock);
	}
}

// =====================================================================================================================
// probes (read-only; one checkbox each; files in watchmen_menu_reports\probes)
// =====================================================================================================================
static const char *const kOvProbeName[OP_COUNT] = { "ov_camera", "ov_callbacks", "ov_npc", "ov_engine_stats", "ov_damage", "ov_log_sites" };
const char *const kOvProbeLabel[OP_COUNT] = {
	"ov_camera: camera and projection (10 samples, one every 6 frames; in a level)",
	"ov_callbacks: which drawing path runs while the ReShade menu is closed (until unticked, 120 s at most)",
	"ov_npc: AI and animation of every active character (one snapshot, up to 48)",
	"ov_engine_stats: engine counters and the statistics console (3 frames)",
	"ov_damage: every damage event (60 s; uses the session-stats hook)",
	"ov_log_sites: check the engine-log patch sites without patching (one pass)" };
bool g_ovp_want[OP_COUNT], g_ovp_run[OP_COUNT];
probe::File g_ovp_file[OP_COUNT];
static int g_ovp_left = 0;                 // camera samples / stats frames left
static uint32_t g_ovp_frame0 = 0;
static ULONGLONG g_ovp_until[OP_COUNT];
static ULONGLONG g_ovp_next = 0;
static LONG g_ovp_prev_calls[3][2];

static void ovp_finish(int i, const char *why)
{
	if (!g_ovp_run[i])
		return;
	g_ovp_run[i] = false;
	g_ovp_want[i] = false;
	const int n = g_ovp_file[i].lines;
	probe::close(g_ovp_file[i]);
	wlog(lvl::info, "Probe %s: finished, %d lines, file %s%s%s%s.", kOvProbeName[i], n, g_ovp_file[i].last8, why ? " (" : "", why ? why : "", why ? ")" : "");
}

static void ovp_start(int i)
{
	char err[400] = "", hdr[700];
	snprintf(hdr, sizeof(hdr), "# Watchmen Menu " WM_VERSION " probe %s v1 - read only (game memory is only read). %s\r\n# frame = [0xE14320] %u; "
		"floats %%.6g; pointers hex; -1 / nan = not readable. Evidence: s20/research_overlays.md section 10.", kOvProbeName[i], kOvProbeLabel[i],
		(unsigned)rd32(game::kFrameCounter, -1));
	if (!probe::open(g_ovp_file[i], g_addon_module, kOvProbeName[i], 20000, hdr, err, sizeof(err)))
	{
		g_ovp_want[i] = false;
		wlog(lvl::warn, "Probe %s: not started (%s).", kOvProbeName[i], err);
		return;
	}
	g_ovp_run[i] = true;
	const ULONGLONG now = GetTickCount64();
	g_ovp_until[i] = now + (i == OP_CALLBACKS ? 120000 : i == OP_DAMAGE ? 60000 : 0);
	if (i == OP_CAMERA)
		g_ovp_left = 10, g_ovp_frame0 = 0;
	if (i == OP_STATS)
		g_ovp_left = 3;
	if (i == OP_CALLBACKS)
	{
		g_ovp_next = now + 1000;
		memcpy((void *)g_ovp_prev_calls, (const void *)g_ov_calls, sizeof(g_ovp_prev_calls));
	}
	if (i == OP_DAMAGE)
		g_dn_probe_rd = InterlockedCompareExchange(&g_dn_ring.w, 0, 0);
	static const char *const what[OP_COUNT] = { "10 samples over 60 frames; stand in a level", "until unticked; close the ReShade menu for a while",
		"one snapshot; best in a fight", "3 frames", "60 s; fight", "one pass, no patching" };
	wlog(lvl::info, "Probe %s: started (%s).", kOvProbeName[i], what[i]);
}

static void hex_of(uintptr_t a, size_t n, char *out, size_t on)
{
	size_t o = 0;
	out[0] = 0;
	for (size_t k = 0; k < n && o + 3 < on; ++k)
	{
		uint8_t b;
		if (!rd(a + k, b))
		{
			snprintf(out + o, on - o, "??");
			return;
		}
		o += (size_t)snprintf(out + o, on - o, "%02X", b);
		if ((k & 3) == 3 && k + 1 < n && o + 1 < on)
			out[o++] = ' ', out[o] = 0;
	}
}
static void mat_text(const float m[16], char *out, size_t n)
{
	snprintf(out, n, "%.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g", m[0], m[1], m[2], m[3], m[4], m[5], m[6],
		m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
}

static void ovp_camera_sample(const Status &s)
{
	probe::File &f = g_ovp_file[OP_CAMERA];
	const uintptr_t M = rdp(game::kMasterRA);
	const uint32_t fr = (uint32_t)rd32(game::kFrameCounter, -1);
	char nm[96], tn[96], mt[400];
	probe::line(f, "sample %d frame %u MasterRA 0x%08X paused_movie [0xE144B8]=%d game_mode %d level %d loading %d", 10 - g_ovp_left, fr, (unsigned)M,
		rd32(game::kPausedMovie, -1), s.game_mode, s.scene_id, (int)s.loading);
	if (!M)
		return;
	const uintptr_t cam = rdp(M + game::kMR_Camera);
	rd_cstr(rdp(cam + game::kEntName), nm, sizeof(nm));
	ov_type_name(cam, tn, sizeof(tn));
	const uint32_t vpc = (uint32_t)rd32(game::kViewportCount, 0) & 0xFFFFFF;
	probe::line(f, "  camera [M+0x58] 0x%08X name '%s' type '%s'; viewport index [M+0x200] %d; viewport count %u", (unsigned)cam, nm, tn,
		rd32(M + game::kMR_ViewportIndex, -1), vpc);
	const uintptr_t va = rdp(game::kViewportArray);
	for (uint32_t i = 0; i < vpc && i < 8; ++i)
	{
		const uintptr_t vc = va ? rdp(va + 4 * i) : 0;
		rd_cstr(rdp(vc + game::kEntName), nm, sizeof(nm));
		probe::line(f, "  viewport[%u] 0x%08X '%s'", i, (unsigned)vc, nm);
	}
	float blk[12];
	for (int k = 0; k < 12; ++k)
		blk[k] = rdf(M + 0x60 + 4 * k);
	probe::line(f, "  M+0x60..0x8C: %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g", blk[0], blk[1], blk[2], blk[3], blk[4], blk[5],
		blk[6], blk[7], blk[8], blk[9], blk[10], blk[11]);
	ov::CamIn in = {};
	rd(M + game::kMR_Proj, in.P), rd(M + game::kMR_View, in.V), rd(M + game::kMR_ViewProj, in.VP);
	mat_text(in.P, mt, sizeof(mt));
	probe::line(f, "  P  [M+0x140] %s", mt);
	mat_text(in.V, mt, sizeof(mt));
	probe::line(f, "  V  [M+0x180] %s", mt);
	mat_text(in.VP, mt, sizeof(mt));
	probe::line(f, "  VP [M+0x1C0] %s", mt);
	float fov, asp, nn, ff, vpm[16];
	ov::cam_derive(in.P, fov, asp, nn, ff);
	ov::mat_mul(in.V, in.P, vpm);
	float ortho = 0.0f; // V rows orthonormal (3x3)
	for (int a = 0; a < 3; ++a)
		for (int b = 0; b < 3; ++b)
		{
			const float d = in.V[a * 4] * in.V[b * 4] + in.V[a * 4 + 1] * in.V[b * 4 + 1] + in.V[a * 4 + 2] * in.V[b * 4 + 2];
			ortho = fmaxf(ortho, fabsf(d - (a == b ? 1.0f : 0.0f)));
		}
	probe::line(f, "  derived fovV %.4f deg, aspect %.5f, near %.5g, far %.6g; max|V*P - VP| %.3g; V orthonormality error %.3g", fov, asp, nn, ff,
		ov::max_abs_diff(vpm, in.VP, 16), ortho);
	float W[16], Wi[16];
	if (cam && rd(cam + game::kNode_World, W))
	{
		mat_text(W, mt, sizeof(mt));
		probe::line(f, "  camera world [cam+0x58] %s", mt);
		if (ov::mat_inverse_affine(W, Wi))
			probe::line(f, "  max|V - inverse(camera world)| %.3g", ov::max_abs_diff(Wi, in.V, 16));
		uint8_t uv = 0;
		rd(cam + game::kCam_UseViewport, uv);
		probe::line(f, "  camera +0x130 useViewport %u, +0x134 fovV %.6g, +0x138 %.6g, +0x13C farClip %.6g, +0x140..0x14C viewport %.6g %.6g %.6g %.6g",
			uv, rdf(cam + game::kCam_FovV), rdf(cam + game::kCam_Near138), rdf(cam + game::kCam_FarClip), rdf(cam + game::kCam_Viewport),
			rdf(cam + game::kCam_Viewport + 4), rdf(cam + game::kCam_Viewport + 8), rdf(cam + game::kCam_Viewport + 12));
	}
	const uintptr_t gfx = rdp(game::kGfx);
	const uintptr_t rt = gfx ? rdp(gfx + game::kGfx_RenderTarget) : 0;
	probe::line(f, "  Gfx 0x%08X screen %d x %d; render target override 0x%08X (%d x %d); ImGui DisplaySize %.0f x %.0f", (unsigned)gfx,
		gfx ? rd32(gfx + game::kGfx_ScreenW, -1) : -1, gfx ? rd32(gfx + game::kGfx_ScreenH, -1) : -1, (unsigned)rt, rt ? rd32(rt + 8, -1) : -1,
		rt ? rd32(rt + 0xC, -1) : -1, g_ov_disp[0], g_ov_disp[1]);
	for (int h = 0; h < 2; ++h)
	{
		if (!s.hero[h].found)
			continue;
		float pv[3], an[3], px[2] = { NAN, NAN }, dp = NAN;
		float pv0[3] = { NAN, NAN, NAN };
		memcpy(pv, pv0, 12), memcpy(an, pv0, 12);
		const bool eye = ov_anchor(s.hero[h].entity, members_of(s.hero[h].entity), pv, an) > 0;
		const bool vis = ov::w2s(in.VP, an, g_ov_disp[0] > 0 ? g_ov_disp[0] : 1920.0f, g_ov_disp[1] > 0 ? g_ov_disp[1] : 1080.0f, px, &dp);
		probe::line(f, "  %s pivot %.4f %.4f %.4f eye%s %.4f %.4f %.4f -> %s %.1f %.1f depth %.3f", h == 0 ? "Rorschach" : "Nite Owl", pv[0], pv[1], pv[2],
			eye ? "" : "(fallback pivot+1.8)", an[0], an[1], an[2], vis ? "screen" : "not on screen", px[0], px[1], dp);
	}
}

static void ovp_npc(const Status &s)
{
	probe::File &f = g_ovp_file[OP_NPC];
	uintptr_t ents[64];
	const int n = s.clm ? list_read(rdp(s.clm + game::kCL_ActiveList), ents, 48) : 0;
	probe::line(f, "frame %u: %d active characters (first 48); page list slots [[0xE16930]+0x30] = %d", (unsigned)rd32(game::kFrameCounter, -1), n,
		rd32(rdp(game::kPageListTI) + 0x30, -1));
	char tn[96], nm[96], hx[400];
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t e = ents[i];
		const uintptr_t m = members_of(e);
		ov_type_name(e, tn, sizeof(tn));
		rd_cstr(rdp(e + game::kEntName), nm, sizeof(nm));
		uint8_t fl = 0;
		rd(e + game::kNode_Flags, fl);
		const int32_t ty = rd32(m + game::kCR_CharacterType, -99);
		probe::line(f, "#%d entity 0x%08X type '%s' name '%s' flags+0x40 0x%02X | char type %d %s | health %.6g max %.6g | mind %d damage state %d stun %.4g "
			"lod %d target 0x%08X", i, (unsigned)e, tn, nm, fl, ty, ov::char_type_name(ty) ? ov::char_type_name(ty) : "?", rdf(m + game::kCR_Health),
			m ? max_health_of(m) : NAN, rd32(m + game::kCR_StateOfMind, -1), rd32(m + game::kCR_DamageState, -1), rdf(m + game::kCR_StunLeft),
			rd32(m + game::kCR_LodLevel, -1), (unsigned)rdp(m + game::kCR_AttackTarget));
		if (!m)
			continue;
		OvAi a;
		ov_ai(m, a);
		const uintptr_t rm = members_of(a.root);
		hex_of(rm, 0x60, hx, sizeof(hx));
		probe::line(f, "   AI: handler 0x%08X root 0x%08X type '%s' (kind %d) members[0x60] %s", (unsigned)a.bh, (unsigned)a.root, a.root_t, a.kind, hx);
		const int32_t s2c = rm ? rd32(rm + game::kEnemy_IState, -1) : -1, s18 = rm ? rd32(rm + game::kPartner_IState, -1) : -1;
		char t40[64] = "", t2c[64] = "";
		const uintptr_t c40 = rm ? rdp(rm + game::kEnemy_CurBehavior) : 0, c2c = rm ? rdp(rm + game::kPartner_CurBehavior) : 0;
		ov_type_name(c40, t40, sizeof(t40));
		ov_type_name(c2c, t2c, sizeof(t2c));
		probe::line(f, "   _istate +0x2C %d (%s) / +0x18 %d (%s); current behaviour +0x40 0x%08X '%s' / +0x2C 0x%08X '%s'", s2c,
			ov::enemy_state_name(s2c) ? ov::enemy_state_name(s2c) : "?", s18, ov::partner_state_name(s18) ? ov::partner_state_name(s18) : "?",
			(unsigned)c40, t40, (unsigned)c2c, t2c);
		OvAnim an;
		ov_anim(m, an);
		probe::line(f, "   anim chain: ac 0x%08X am 0x%08X bl 0x%08X [bl+4] 0x%08X b0 0x%08X bb 0x%08X pl 0x%08X [pl+4] 0x%08X slots %d n %d pe 0x%08X "
			"pg 0x%08X", (unsigned)an.ac, (unsigned)an.am, (unsigned)an.bl, an.blraw, (unsigned)an.b0, (unsigned)an.bb, (unsigned)an.pl, an.plraw,
			an.slots, an.n, (unsigned)an.pe, (unsigned)an.pg);
		if (!an.pg)
			continue;
		hex_of(an.pg, 0x50, hx, sizeof(hx));
		probe::line(f, "   page[0x50] %s | weight %.4g pos %.4g played %.4g looping %d", hx, an.weight, an.pos, an.played, an.looping);
		ov_type_name(an.est, tn, sizeof(tn));
		hex_of(members_of(an.est), 0x80, hx, sizeof(hx));
		probe::line(f, "   eState 0x%08X type '%s' name [+0x20] '%s' id %d (%s) members[0x80] %s", (unsigned)an.est, tn, an.name, an.id,
			ov::anim_state_name(an.id) ? ov::anim_state_name(an.id) : "?", hx);
		// layer 0 of the page: its field block, the first 4 blend sources and the first 4 animation slots
		const uintptr_t lay0 = ov_list_elem0(rdp(an.pg + game::kPage_Layers));
		const uintptr_t lfb = lay0 ? rdp(lay0 + 4) : 0;
		hex_of(lfb, 0x10, hx, sizeof(hx));
		probe::line(f, "   layer0 0x%08X field block 0x%08X [0x10] %s", (unsigned)lay0, (unsigned)lfb, hx);
		if (!lfb)
			continue;
		uintptr_t el[4];
		const int nb = tlist_read(rdp(lfb + 0x04), game::kEntityListTI, el, 4);
		for (int k = 0; k < nb; ++k)
		{
			char a70[96] = "", b70[96] = "";
			ov_type_name(el[k], tn, sizeof(tn));
			rd_cstr(rdp(el[k] + game::kEntName), nm, sizeof(nm));
			hex_of(el[k] + 0x68, 0x28, hx, sizeof(hx));
			rd_cstr(rdp(el[k] + 0x70), a70, sizeof(a70));
			rd_cstr(rdp(el[k] + 0x74), b70, sizeof(b70));
			probe::line(f, "     blend source %d 0x%08X type '%s' name '%s' native+0x68[0x28] %s | +0x70 as char* '%s' | as String(+4) '%s'", k, (unsigned)el[k], tn,
				nm, hx, a70, b70);
		}
		const int ns = tlist_read(rdp(lfb + 0x0C), game::kEntityListTI, el, 4);
		for (int k = 0; k < ns; ++k)
		{
			ov_type_name(el[k], tn, sizeof(tn));
			rd_cstr(rdp(el[k] + game::kEntName), nm, sizeof(nm));
			hex_of(members_of(el[k]), 0x44, hx, sizeof(hx));
			probe::line(f, "     anim slot %d 0x%08X type '%s' name '%s' members[0x44] %s", k, (unsigned)el[k], tn, nm, hx);
		}
	}
}

static void ovp_stats_frame()
{
	probe::File &f = g_ovp_file[OP_STATS];
	OvStats o;
	ov_stats_read(o);
	const uintptr_t g = rdp(game::kGfxConsole);
	char hx[120];
	hex_of(g, 0x14, hx, sizeof(hx));
	probe::line(f, "frame %u GfxConsole 0x%08X [0x14] %s page %d scale %.4g enabled %d (written by the add-on: %d)", (unsigned)rd32(game::kFrameCounter, -1),
		(unsigned)g, hx, g ? rd32(g + game::kGc_Page, -1) : -1, g ? rdf(g + game::kGc_Scale) : NAN, g ? (int)(rd32(g + game::kGc_Enabled, -1) & 0xFF) : -1,
		g_gc_written);
	probe::line(f, "  realDt %.6g s; Gfx 0x%08X tris %d verts %d batches %d lights %d visible %d shadow %d; WaitForPhys %.4g Main sim %.4g Cloth sim %.4g",
		o.realdt, (unsigned)o.gfx, o.tris, o.verts, o.batches, o.lights, o.vis_lights, o.shadow_lights, o.wait_phys, o.main_sim, o.cloth_sim);
	char px[400];
	int len = 0;
	for (int i = 0; i < 10 && len >= 0 && len < (int)sizeof(px); ++i)
		len += snprintf(px + len, sizeof(px) - len, "%s%s %d", i ? ", " : "", kPxName[i], o.px[i]);
	probe::line(f, "  PhysX: %s", px);
}

static void ovp_damage_drain(const Status &)
{
	ov::DmgEv evs[64];
	const int n = ov::dmg_drain(g_dn_ring, &g_dn_probe_rd, evs, 64);
	for (int i = 0; i < n; ++i)
	{
		const ov::DmgEv &e = evs[i];
		char tv[64], ti[64];
		ov_type_name(e.victim, tv, sizeof(tv));
		ov_type_name(e.inflictor, ti, sizeof(ti));
		const uintptr_t m = (e.victim && derives_from(e.victim, game::kClassCharacterRoot)) ? members_of(e.victim) : 0;
		float pv[3] = { NAN, NAN, NAN }, an[3] = { NAN, NAN, NAN }, px[2] = { NAN, NAN }, dp = NAN;
		bool eye = false, vis = false;
		if (m)
		{
			eye = ov_anchor(e.victim, m, pv, an) > 0;
			vis = g_ovc.ok && ov::w2s(g_ovc.in.VP, an, g_ov_disp[0] > 0 ? g_ov_disp[0] : 1920.0f, g_ov_disp[1] > 0 ? g_ov_disp[1] : 1080.0f, px, &dp);
		}
		probe::line(g_ovp_file[OP_DAMAGE], "frame %u victim 0x%08X '%s' (who %d, char type %d) inflictor 0x%08X '%s' (who %d) before %.4f after %.4f lost %.4f "
			"attack id %d ko %d | pivot %.3f %.3f %.3f eye%s %.3f %.3f %.3f | %s %.1f %.1f depth %.2f", e.frame, e.victim, tv, e.who_v,
			m ? rd32(m + game::kCR_CharacterType, -99) : -99, e.inflictor, ti, e.who_i, e.before, e.after, e.lost, e.aid, e.ko, pv[0], pv[1], pv[2],
			eye ? "" : "(fallback)", an[0], an[1], an[2], vis ? "screen" : "not on screen", px[0], px[1], dp);
	}
}

static void ovp_log_sites()
{
	probe::File &f = g_ovp_file[OP_LOGSITES];
	int cnt[2][6] = {};
	int shown = 0;
	for (unsigned i = 0; i < logsites::kSiteCount; ++i)
	{
		const logsites::Site &s = logsites::kSites[i];
		const int g = s.kind == 0 ? 0 : 1;
		const int st = elog_state(s);
		++cnt[g][st];
		if (st != ov::SITE_ORIGINAL && st != ov::SITE_OURS && st != ov::SITE_CROSSES && shown < 20)
		{
			++shown;
			char hx[80];
			hex_of(s.site - s.push_back, 16, hx, sizeof(hx));
			probe::line(f, "mismatch site 0x%08X (kind %d, fmt 0x%08X): %s; bytes from site-%u: %s", s.site, s.kind, s.fmt, ov::site_state_name(st), s.push_back, hx);
		}
	}
	char why[300];
	const bool stub = sig_check(game::kSigLogStub, why, sizeof(why));
	probe::line(f, "stub 0x48D561 signature: %s", stub ? "ok" : why);
	for (int g = 0; g < 2; ++g)
		probe::line(f, "%s: %d sites: original %d, patched by the add-on %d, call bytes differ %d, push bytes differ %d, format outside .rdata %d, "
			"rel32 crosses a line %d", g == 0 ? "messages" : "math checks", cnt[g][0] + cnt[g][1] + cnt[g][2] + cnt[g][3] + cnt[g][4] + cnt[g][5], cnt[g][0],
			cnt[g][1], cnt[g][2], cnt[g][3], cnt[g][4], cnt[g][5]);
}

static void ovp_present(const Status &s)
{
	for (int i = 0; i < OP_COUNT; ++i)
	{
		if (g_ovp_want[i] && !g_ovp_run[i])
			ovp_start(i);
		else if (!g_ovp_want[i] && g_ovp_run[i])
			ovp_finish(i, "switched off");
	}
	const ULONGLONG now = GetTickCount64();
	if (g_ovp_run[OP_CAMERA])
	{
		const uint32_t fr = (uint32_t)rd32(game::kFrameCounter, 0);
		if (!g_ovp_frame0 || fr - g_ovp_frame0 >= 6 || fr < g_ovp_frame0)
		{
			g_ovp_frame0 = fr ? fr : 1;
			ovp_camera_sample(s);
			if (--g_ovp_left <= 0)
				ovp_finish(OP_CAMERA, nullptr);
		}
	}
	if (g_ovp_run[OP_CALLBACKS] && now >= g_ovp_next)
	{
		g_ovp_next = now + 1000;
		LONG c[3][2];
		memcpy((void *)c, (const void *)g_ov_calls, sizeof(c));
		probe::line(g_ovp_file[OP_CALLBACKS], "frame %u menu %s registered %d | OSD open %ld (+%ld) closed %ld (+%ld) | event open %ld (+%ld) closed %ld (+%ld) | "
			"Watchmen window %ld (+%ld) | frames drawn %ld", (unsigned)rd32(game::kFrameCounter, -1), g_overlay_open ? "open" : "closed", (int)g_ov_registered,
			c[0][0], c[0][0] - g_ovp_prev_calls[0][0], c[0][1], c[0][1] - g_ovp_prev_calls[0][1], c[1][0], c[1][0] - g_ovp_prev_calls[1][0], c[1][1],
			c[1][1] - g_ovp_prev_calls[1][1], c[2][0] + c[2][1], c[2][0] + c[2][1] - g_ovp_prev_calls[2][0] - g_ovp_prev_calls[2][1], (long)g_ov_drawn_frames);
		memcpy(g_ovp_prev_calls, c, sizeof(c));
		if (now >= g_ovp_until[OP_CALLBACKS])
			ovp_finish(OP_CALLBACKS, "120 s");
	}
	if (g_ovp_run[OP_NPC])
	{
		ovp_npc(s);
		ovp_finish(OP_NPC, nullptr);
	}
	if (g_ovp_run[OP_STATS])
	{
		ovp_stats_frame();
		if (--g_ovp_left <= 0)
			ovp_finish(OP_STATS, nullptr);
	}
	if (g_ovp_run[OP_DAMAGE])
	{
		ovp_damage_drain(s);
		if (now >= g_ovp_until[OP_DAMAGE])
			ovp_finish(OP_DAMAGE, "60 s");
	}
	if (g_ovp_run[OP_LOGSITES])
	{
		ovp_log_sites();
		ovp_finish(OP_LOGSITES, nullptr);
	}
}

static void ovp_all_off(const char *why)
{
	for (int i = 0; i < OP_COUNT; ++i)
	{
		g_ovp_want[i] = false;
		ovp_finish(i, why);
	}
}

// =====================================================================================================================
// 'present': everything of the group, once per frame
// =====================================================================================================================

static const char *ov_hidden_reason(const Status &s)
{
	if (g_ov_hidden)
		return "hidden with the hotkey";
	if (!s.clm || !s.level_loaded || s.game_mode < 1 || s.game_mode > 3)
		return "no level running";
	if (s.loading || g_load_watch.active || g_time_held_loading)
		return "a level is loading";
	if (rd32(game::kPausedMovie, 0) != 0)
		return "movie or pause";
	if (cam_photo_active())
		return "photo mode";
	if (!g_ovc.ok)
		return g_ovc.why;
	return nullptr;
}

static bool ov_any_world(const Settings &h) { return h.ov_health || h.ov_damage || h.ov_npc; }

static void ov_options(const Settings &h)
{
	static Settings seen;
	static bool first = true;
	if (first)
	{
		first = false;
		seen = Settings();
	}
	if (h.ov_health != seen.ov_health)
		wlog(lvl::info, "World overlays: health bars %s.", h.ov_health ? "ON" : "OFF");
	if (h.ov_npc != seen.ov_npc)
		wlog(lvl::info, "World overlays: NPC info %s.", h.ov_npc ? "ON" : "OFF");
	if (h.ov_engine_stats != seen.ov_engine_stats)
		wlog(lvl::info, "Engine statistics readout %s.", h.ov_engine_stats ? "ON" : "OFF");
	if (h.ov_draw_closed != seen.ov_draw_closed)
		wlog(lvl::info, "World overlays: draw while the ReShade menu is closed (experimental) %s.", h.ov_draw_closed ? "ON" : "OFF");
	seen = h;
}

void ov_present(const Status &s)
{
	Settings &w = g_want, &h = g_have;
	w.ov_npc_radius = clampf(w.ov_npc_radius, 3.0f, 60.0f, 15.0f);
	if (w.ov_npc_max < 1 || w.ov_npc_max > 32)
		w.ov_npc_max = 12;
	if (w.ov_npc_detail < 0 || w.ov_npc_detail > 1)
		w.ov_npc_detail = 0;
	if (g_gc_page_want < 1 || g_gc_page_want > 4)
		g_gc_page_want = 1;
	h.ov_health = w.ov_health, h.ov_health_heroes = w.ov_health_heroes, h.ov_health_self = w.ov_health_self, h.ov_health_numbers = w.ov_health_numbers;
	h.ov_damage = w.ov_damage, h.ov_damage_heroes = w.ov_damage_heroes, h.ov_damage_others = w.ov_damage_others;
	h.ov_npc = w.ov_npc, h.ov_npc_radius = w.ov_npc_radius, h.ov_npc_max = w.ov_npc_max, h.ov_npc_detail = w.ov_npc_detail;
	h.ov_npc_heroes = w.ov_npc_heroes, h.ov_show_disabled = w.ov_show_disabled, h.ov_engine_stats = w.ov_engine_stats, h.ov_draw_closed = w.ov_draw_closed;
	ov_options(h);
	const ULONGLONG now = GetTickCount64();
	if (s.lsc != g_ov_lsc)
	{
		g_ov_lsc = s.lsc;
		for (Floater &f : g_ov_float)
			f.used = false;
		g_ov_dead_n = 0;
		g_ov_var_n = 0;
		g_ovc_logged_ok = false;
	}

	// ---- drawing while the menu is closed (experimental): register / unregister on the game thread
	// 0.2.0-preview16: the physics gun's crosshair in photo mode (the HUD is hidden) uses the same drawing path
	const bool cross = cam_photo_active() && g_have.pg_gun;
	InterlockedExchange(&g_ov_crosshair, cross ? 1 : 0);
	InterlockedExchange(&g_ov_items_closed, h.ov_draw_closed ? 1 : 0);
	const bool reg_want = (h.ov_draw_closed && g_ov_feat_world) || cross;
	if (reg_want != g_ov_registered)
	{
		if (reg_want)
		{
			reshade::register_overlay("OSD", &draw_world_osd);
			reshade::register_event<reshade::addon_event::reshade_overlay>(&draw_world_event);
		}
		else
		{
			reshade::unregister_overlay("OSD", &draw_world_osd);
			reshade::unregister_event<reshade::addon_event::reshade_overlay>(&draw_world_event);
		}
		g_ov_registered = reg_want;
		wlog(lvl::info, "World overlays: the 'OSD' overlay and the reshade_overlay event are %s%s.", reg_want ? "registered (experimental)" : "unregistered",
			reg_want && !(h.ov_draw_closed && g_ov_feat_world) ? " for the physics gun's crosshair in photo mode" : "");
	}

	// ---- damage numbers: the stats hook (installed on the first use), its gate
	const bool dn_want = (h.ov_damage && g_ov_feat_world) || g_ovp_run[OP_DAMAGE];
	if (dn_want && !g_stats_hook && !g_stats_install_tried)
	{
		g_stats_install_tried = true;
		if (g_feat_stats_ok && stats_hook_install())
			stats_reset();
	}
	InterlockedExchange(&g_dmgnum_live, (dn_want && g_stats_hook) ? 1 : 0);
	if (h.ov_damage != g_dn_logged_on)
	{
		g_dn_logged_on = h.ov_damage;
		if (!h.ov_damage)
			wlog(lvl::info, "World overlays: damage numbers off.");
		else if (g_stats_hook)
			wlog(lvl::info, "World overlays: damage numbers on (uses the session-stats hook at 0x696203).");
		else
			wlog(lvl::warn, "World overlays: damage numbers unavailable: %s.", g_stats_msg);
	}
	snprintf(g_dn_msg, sizeof(g_dn_msg), "%s", !h.ov_damage ? "" : g_stats_hook ? "" : g_stats_msg);

	// ---- camera and visibility
	const bool world = ov_any_world(h) && g_ov_feat_world;
	if (world || g_ovp_run[OP_CAMERA] || g_ovp_run[OP_DAMAGE])
		ov_cam_read();
	const char *hide = world ? ov_hidden_reason(s) : nullptr;
	snprintf(g_ov_hide_why, sizeof(g_ov_hide_why), "%s", hide ? hide : "");
	if (world && strcmp(g_ov_hide_logged, g_ov_hide_why))
	{
		snprintf(g_ov_hide_logged, sizeof(g_ov_hide_logged), "%s", g_ov_hide_why);
		if (hide)
			wlog(lvl::info, "World overlays: hidden: %s.", hide);
		else
			wlog(lvl::info, "World overlays: shown.");
	}
	if (!world)
		g_ov_hide_logged[0] = 0;

	g_ov_build_n = 0;
	// ---- damage events -> floaters (drained always, so a later 'on' does not show old hits)
	{
		ov::DmgEv evs[64];
		const int n = ov::dmg_drain(g_dn_ring, &g_dn_rd, evs, 64, &g_dn_dropped);
		if (h.ov_damage && world && !hide)
			for (int i = 0; i < n; ++i)
				if (ov::dmg_show(evs[i].who_v, evs[i].who_i, h.ov_damage_heroes, h.ov_damage_others))
					ov_spawn(evs[i], now);
	}
	const bool need_chars = world && !hide && (h.ov_health || h.ov_npc);
	g_ov_nchars = 0;
	if (need_chars)
	{
		ov_read_chars(s);
		ov_dead_prune();
	}
	// ---- NPC labels (nearest first, within the radius), then health bars, then floaters; sorted far first afterwards
	if (need_chars && h.ov_npc)
	{
		int order[128];
		int no = 0;
		for (int i = 0; i < g_ov_nchars; ++i)
		{
			const OvChar &c = g_ov_chars[i];
			if ((c.hero && !h.ov_npc_heroes) || (!c.enabled && !h.ov_show_disabled) || c.dist > h.ov_npc_radius)
				continue;
			order[no++] = i;
		}
		for (int a = 1; a < no; ++a) // insertion sort by distance
			for (int b = a; b > 0 && g_ov_chars[order[b]].dist < g_ov_chars[order[b - 1]].dist; --b)
				std::swap(order[b], order[b - 1]);
		for (int k = 0; k < no && k < h.ov_npc_max; ++k)
		{
			const OvChar &c = g_ov_chars[order[k]];
			float p[3] = { c.anchor[0], c.anchor[1] + 0.35f, c.anchor[2] }, ndc[2], dp;
			if (!ov::w2ndc(g_ovc.in.VP, p, ndc, &dp) || dp > 60.0f)
				continue;
			OvItem *it = ov_add(OVK_LABEL);
			if (!it)
				break;
			it->ndc[0] = ndc[0], it->ndc[1] = ndc[1], it->depth = dp, it->scale = ov::bar_scale(dp);
			const char *tn = ov::char_type_name(c.type);
			char tbuf[24];
			if (!tn)
				snprintf(tbuf, sizeof(tbuf), "type %d", (int)c.type), tn = tbuf;
			snprintf(it->line[0], sizeof(it->line[0]), "%s  %s", tn, ov_variant(c.e, c.m));
			const int32_t mind = rd32(c.m + game::kCR_StateOfMind, -1);
			OvAi ai;
			ov_ai(c.m, ai);
			const char *sn = ai.kind == 1 ? ov::enemy_state_name(ai.istate) : ai.kind == 2 ? ov::partner_state_name(ai.istate) : nullptr;
			char st[64];
			if (sn)
				snprintf(st, sizeof(st), "%s", sn);
			else if (ai.kind)
				snprintf(st, sizeof(st), "state %d", (int)ai.istate);
			else
				snprintf(st, sizeof(st), "%s", ai.root_t[0] ? ai.root_t : "no AI");
			snprintf(it->line[1], sizeof(it->line[1]), "HP %.0f/%.0f  %s  %s%s%s", c.health, c.maxh, ov::mind_name(mind) ? ov::mind_name(mind) : "?", st,
				rd32(c.m + game::kCR_Invulnerable, 0) ? "  INV" : "", rd32(c.m + game::kCR_DamageState, 0) == 1 ? "  DMG-LOCK" : "");
			const int cc = ov::ai_state_colour(ai.kind, ai.istate);
			it->col[0] = IM_COL32(255, 255, 255, 255);
			it->col[1] = cc == 2 ? IM_COL32(255, 80, 80, 255) : cc == 1 ? IM_COL32(255, 165, 60, 255) : cc == 3 ? IM_COL32(170, 170, 170, 255) :
				IM_COL32(255, 255, 255, 255);
			it->nlines = 2;
			if (h.ov_npc_detail)
			{
				char tgt[48];
				ov_target_name(s, rdp(c.m + game::kCR_AttackTarget), tgt, sizeof(tgt));
				const int32_t ps = rd32(members_of(rdp(c.m + game::kCR_Physics)) + game::kCP_State, -1);
				const char *pn = ov::phys_name(ps);
				snprintf(it->line[2], sizeof(it->line[2]), "%s%s%s  stun %.1f  lod %d  %s%s", ai.cur_t[0] ? ai.cur_t : "-", tgt[0] ? "  -> " : "", tgt,
					rdf(c.m + game::kCR_StunLeft, 0.0f), rd32(c.m + game::kCR_LodLevel, -1), pn ? pn : "?",
					ai.kind == 2 && ai.mod > 0 && ov::partner_mod_name(ai.mod) ? ov::partner_mod_name(ai.mod) : "");
				OvAnim an;
				ov_anim(c.m, an);
				if (an.ok)
				{
					const char *anm = an.name[0] ? an.name : ov::anim_state_name(an.id) && an.id > 0 ? ov::anim_state_name(an.id) : "";
					snprintf(it->line[3], sizeof(it->line[3]), "anim #%d %s pos %.2f w%.2f%s", (int)an.id, anm, an.pos, an.weight, an.looping == 1 ? " loop" : "");
				}
				else
					snprintf(it->line[3], sizeof(it->line[3]), "anim ?");
				it->col[2] = it->col[3] = IM_COL32(200, 200, 200, 255);
				it->nlines = 4;
			}
		}
	}
	if (need_chars && h.ov_health)
		for (int i = 0; i < g_ov_nchars; ++i)
		{
			const OvChar &c = g_ov_chars[i];
			if (!c.enabled || c.maxh <= 0.0f)
				continue;
			if (c.hero && (!h.ov_health_heroes || (c.human && !h.ov_health_self)))
				continue;
			if (ov_dead_expired(c.e, c.health, now))
				continue;
			float p[3] = { c.anchor[0], c.anchor[1] + 0.35f, c.anchor[2] }, ndc[2], dp;
			if (!ov::w2ndc(g_ovc.in.VP, p, ndc, &dp) || dp > 60.0f)
				continue;
			OvItem *it = ov_add(OVK_BAR);
			if (!it)
				break;
			it->ndc[0] = ndc[0], it->ndc[1] = ndc[1], it->depth = dp, it->scale = ov::bar_scale(dp);
			it->frac = ov::clampf(c.health / c.maxh, 0.0f, 1.0f);
			const int hc = ov::health_colour(it->frac);
			it->bar_col = hc == ov::HP_GREEN ? IM_COL32(70, 220, 70, 255) : hc == ov::HP_YELLOW ? IM_COL32(240, 220, 60, 255) : IM_COL32(240, 60, 60, 255);
			if (h.ov_health_numbers)
			{
				snprintf(it->line[0], sizeof(it->line[0]), "%.0f/%.0f", c.health > 0 ? c.health : 0.0f, c.maxh);
				it->col[0] = IM_COL32(255, 255, 255, 255);
				it->nlines = 1;
			}
		}
	if (world && !hide)
		for (Floater &f : g_ov_float)
		{
			if (!f.used)
				continue;
			float rise, alpha;
			if (!ov::floater_state((float)(now - f.t0) / 1000.0f, rise, alpha))
			{
				f.used = false;
				continue;
			}
			float p[3] = { f.world[0], f.world[1] + rise, f.world[2] }, ndc[2], dp;
			if (!ov::w2ndc(g_ovc.in.VP, p, ndc, &dp) || dp > 60.0f)
				continue;
			OvItem *it = ov_add(OVK_FLOAT);
			if (!it)
				break;
			it->ndc[0] = ndc[0], it->ndc[1] = ndc[1], it->depth = dp, it->alpha = alpha;
			snprintf(it->line[0], sizeof(it->line[0]), "%s", f.text);
			it->col[0] = kDmgCols[f.col >= 0 && f.col < 5 ? f.col : 3];
			it->nlines = 1;
		}
	else if (!world)
		for (Floater &f : g_ov_float)
			f.used = false;
	// far first. Build 8 (review B13): an index sort (std::sort on 200 ints) applied in the copy below, instead of an insertion sort
	// that swapped the 528-byte items themselves (labels arrive nearest first, i.e. reversed: up to ~20k struct swaps per frame)
	int far_order[kOvItems];
	for (int i = 0; i < g_ov_build_n; ++i)
		far_order[i] = i;
	std::stable_sort(far_order, far_order + g_ov_build_n, [](int x, int y) { return g_ov_build[x].depth > g_ov_build[y].depth; });

	// ---- statistics readout
	char sl[6][240];
	int ns = 0;
	if (h.ov_engine_stats && g_ov_feat_stats && s.clm)
	{
		OvStats o;
		ov_stats_read(o);
		snprintf(sl[ns++], sizeof(sl[0]), "%.1f fps (%.2f ms)   tris %d   verts %d   batches %d", o.realdt > 0 ? 1.0f / o.realdt : 0.0f, o.realdt * 1000.0f,
			o.tris, o.verts, o.batches);
		snprintf(sl[ns++], sizeof(sl[0]), "lights %d   visible %d   shadow %d", o.lights, o.vis_lights, o.shadow_lights);
		snprintf(sl[ns++], sizeof(sl[0]), "WaitForPhys %.2f ms   Main sim %.2f ms   Cloth sim %.2f ms", o.wait_phys, o.main_sim, o.cloth_sim);
		snprintf(sl[ns++], sizeof(sl[0]), "PhysX: actors %d (dynamic %d, awake %d)   joints %d   pairs %d   contacts %d", o.px[0], o.px[3], o.px[4], o.px[1],
			o.px[2], o.px[7]);
		snprintf(sl[ns++], sizeof(sl[0]), "PhysX: static shapes %d   dynamic shapes %d   axis constraints %d   solver bodies %d", o.px[5], o.px[6], o.px[8],
			o.px[9]);
	}
	EnterCriticalSection(&g_ov_lock);
	for (int i = 0; i < g_ov_build_n; ++i)
		memcpy(&g_ov_items[i], &g_ov_build[far_order[i]], sizeof(OvItem));
	g_ov_items_n = g_ov_build_n;
	memcpy(g_ov_stats_lines, sl, sizeof(sl));
	g_ov_stats_n = ns;
	LeaveCriticalSection(&g_ov_lock);

	gc_step();
	elog_step(s);
	ovp_present(s);
}

// =====================================================================================================================
// hotkey, "Switch everything off", reset, unload, report
// =====================================================================================================================
bool ov_hk_fire(int i, char *what, size_t n, bool &toggled)
{
	if (i != HK_OVERLAYS)
		return false;
	g_ov_hidden = !g_ov_hidden;
	toggled = false;
	snprintf(what, n, "World overlays %s", g_ov_hidden ? "hidden" : "shown");
	return true;
}

void ov_undo_all()
{
	Settings &w = g_want, &h = g_have;
	const Settings d;
	const bool any = w.ov_health || w.ov_damage || w.ov_npc || w.ov_engine_stats || w.ov_draw_closed || g_gc_want || g_elog_want[0] || g_elog_want[1];
	w.ov_health = d.ov_health, w.ov_health_heroes = d.ov_health_heroes, w.ov_health_self = d.ov_health_self, w.ov_health_numbers = d.ov_health_numbers;
	w.ov_damage = d.ov_damage, w.ov_damage_heroes = d.ov_damage_heroes, w.ov_damage_others = d.ov_damage_others;
	w.ov_npc = d.ov_npc, w.ov_npc_radius = d.ov_npc_radius, w.ov_npc_max = d.ov_npc_max, w.ov_npc_detail = d.ov_npc_detail;
	w.ov_npc_heroes = d.ov_npc_heroes, w.ov_show_disabled = d.ov_show_disabled, w.ov_engine_stats = d.ov_engine_stats, w.ov_draw_closed = d.ov_draw_closed;
	(void)h; // ov_present copies them into g_have on the same frame
	g_gc_want = false;
	g_elog_want[0] = g_elog_want[1] = false;
	g_elog_mirror = false;
	g_ov_hidden = false;
	InterlockedExchange(&g_dmgnum_live, 0);
	InterlockedExchange(&g_elog_on[0], 0);
	InterlockedExchange(&g_elog_on[1], 0);
	ovp_all_off("Switch everything off");
	if (any)
		wlog(lvl::info, "World overlays: every overlay off (health bars, damage numbers, NPC info, statistics, drawing while the menu is closed); the "
			"statistics page and the engine-log sites go back on this frame.");
}

void ov_reset()
{
	if (!g_ov_lock_ready)
	{
		InitializeCriticalSection(&g_ov_lock);
		InitializeCriticalSection(&g_elog_lock);
		g_ov_lock_ready = g_elog_lock_ready = true;
	}
	g_ov_build_n = g_ov_items_n = g_ov_stats_n = 0;
	g_ov_nchars = g_ov_dead_n = g_ov_var_n = 0;
	g_ov_lsc = 0;
	g_ovc = OvCam();
	g_ovc_logged_ok = false;
	g_ovc_disagree_logged = 0;
	memset((void *)g_ov_calls, 0, sizeof(g_ov_calls));
	g_ov_last_imgui_frame = -1;
	g_ov_registered = false;
	g_ov_hidden = false;
	g_ov_hide_why[0] = g_ov_hide_logged[0] = 0;
	for (Floater &f : g_ov_float)
		f.used = false;
	g_dn_rd = g_dn_probe_rd = InterlockedCompareExchange(&g_dn_ring.w, 0, 0);
	g_dn_dropped = 0;
	g_dn_logged_on = false;
	g_dn_msg[0] = 0;
	InterlockedExchange(&g_dmgnum_live, 0);
	g_gc_want = false;
	g_gc_page_want = 1;
	g_gc_written = 0;
	g_gc_check_at = 0;
	snprintf(g_gc_msg, sizeof(g_gc_msg), "off");
	g_gc_msg_level = 0;
	for (int g = 0; g < 2; ++g)
	{
		InterlockedExchange(&g_elog_on[g], 0);
		g_elog_want[g] = g_elog_have[g] = false;
		g_elog_patched[g] = g_elog_skip_bytes[g] = g_elog_skip_cross[g] = 0;
	}
	for (unsigned i = 0; i < logsites::kSiteCount; ++i) // 0.2.0-preview7 (MAJ-2)
	{
		InterlockedExchange(&g_elog_hot[i], 0);
		InterlockedExchange(&g_elog_hits[i], 0);
	}
	InterlockedExchange(&g_elog_hot_n, 0);
	g_elog_mirror = false;
	g_elog_msg[0] = 0;
	for (int i = 0; i < OP_COUNT; ++i)
		g_ovp_want[i] = g_ovp_run[i] = false;
}

// AddonUninit: the engine-log sites go back (code bytes are part of the exe image: always valid); the GfxConsole object is a
// game object and is not touched now (the game may be shutting down); the overlay callbacks are unregistered
void ov_uninit()
{
	InterlockedExchange(&g_dmgnum_live, 0);
	if (g_ov_registered)
	{
		reshade::unregister_overlay("OSD", &draw_world_osd);
		reshade::unregister_event<reshade::addon_event::reshade_overlay>(&draw_world_event);
		g_ov_registered = false;
	}
	if (g_elog_have[0] || g_elog_have[1])
	{
		InterlockedExchange(&g_elog_on[0], 0);
		InterlockedExchange(&g_elog_on[1], 0);
		const int n = elog_apply(0, false, nullptr, nullptr, true);
		wlog(lvl::info, "Engine log: %d sites restored at unload.", n);
		g_elog_have[0] = g_elog_have[1] = false;
	}
	if (g_gc_written)
		wlog(lvl::info, "Statistics overlay: page %d left as it is at unload (the game object is not touched while the game shuts down).", g_gc_written);
	for (int i = 0; i < OP_COUNT; ++i)
		if (g_ovp_run[i])
		{
			g_ovp_run[i] = false;
			probe::close(g_ovp_file[i]);
		}
}

std::string ov_report_text()
{
	char b[1400];
	std::string t;
	const Settings &h = g_have;
	snprintf(b, sizeof(b), "Overlays: world %s, statistics %s, engine log %s; health bars %s, damage numbers %s (records %ld, dropped %d%s%s), NPC info %s "
		"(radius %.0f m, max %d, %s), statistics readout %s; drawing while the menu is closed %s (registered %d); hidden by hotkey %d; camera %s%s\r\n",
		g_ov_world_msg, g_ov_stats_msg, g_ov_log_msg, h.ov_health ? "on" : "off", h.ov_damage ? "on" : "off", (long)g_dn_pushed, g_dn_dropped,
		g_dn_msg[0] ? ": " : "", g_dn_msg, h.ov_npc ? "on" : "off", h.ov_npc_radius, h.ov_npc_max, h.ov_npc_detail ? "full" : "compact",
		h.ov_engine_stats ? "on" : "off", h.ov_draw_closed ? "on (experimental)" : "off", (int)g_ov_registered, (int)g_ov_hidden, g_ovc.ok ? "ok" : "not ok: ",
		g_ovc.ok ? "" : g_ovc.why);
	t += b;
	snprintf(b, sizeof(b), "  camera fov %.2f aspect %.4f near %.4g far %.6g residual %.3g; overlay callbacks OSD open %ld closed %ld, event open %ld closed %ld, "
		"window %ld; ImGui display %.0f x %.0f\r\n", g_ovc.fov, g_ovc.aspect, g_ovc.nearc, g_ovc.farc, g_ovc.residual, (long)g_ov_calls[0][0],
		(long)g_ov_calls[0][1], (long)g_ov_calls[1][0], (long)g_ov_calls[1][1], (long)(g_ov_calls[2][0] + g_ov_calls[2][1]), g_ov_disp[0], g_ov_disp[1]);
	t += b;
	snprintf(b, sizeof(b), "  statistics overlay page (experimental): %s; engine log (experimental): messages %s (%d patched, %d bytes differ, %d cross), math %s "
		"(%d patched), calls %ld, lines %u, repeats %u, dropped by rate %ld, format mismatches %ld, too frequent (restored) %ld\r\n", g_gc_msg,
		g_elog_have[0] ? "on" : "off", g_elog_patched[0], g_elog_skip_bytes[0], g_elog_skip_cross[0], g_elog_have[1] ? "on" : "off", g_elog_patched[1],
		(long)g_elog_calls, g_elog ? g_elog->total : 0u, g_elog ? g_elog->collapsed : 0u, (long)g_elog_dropped, (long)g_elog_fmt_mismatch, (long)g_elog_hot_n);
	t += b;
	return t;
}

#ifdef WM_SELFTEST
// offline test only: the prepared draw list as text ("kind x y depth | line | line")
extern "C" __declspec(dllexport) int wm_test_ov_items(char *out, int n)
{
	int len = 0;
	out[0] = 0;
	EnterCriticalSection(&g_ov_lock);
	for (int i = 0; i < g_ov_items_n && len >= 0 && len < n; ++i)
	{
		const OvItem &it = g_ov_items[i];
		len += snprintf(out + len, (size_t)(n - len), "%s %.4f %.4f %.3f frac %.3f a %.2f |%s|%s|%s|%s\n", it.kind == OVK_BAR ? "bar" : it.kind == OVK_LABEL ?
			"label" : "float", it.ndc[0], it.ndc[1], it.depth, it.frac, it.alpha, it.line[0], it.nlines > 1 ? it.line[1] : "",
			it.nlines > 2 ? it.line[2] : "", it.nlines > 3 ? it.line[3] : "");
	}
	for (int i = 0; i < g_ov_stats_n && len >= 0 && len < n; ++i)
		len += snprintf(out + len, (size_t)(n - len), "stats |%s\n", g_ov_stats_lines[i]);
	LeaveCriticalSection(&g_ov_lock);
	return g_ov_items_n;
}
// the engine-log thunk (for the ABI test)
extern "C" __declspec(dllexport) uintptr_t wm_test_log_thunk() { return reinterpret_cast<uintptr_t>(&wm_log_thunk); }
#endif

// 0.2.0-preview7 (review finding MIN-9): this group's STATUS line (the per-frame step logs it after the core lines); returns the
// length as snprintf does (the caller checks it against kStatusLineMax)
int ov_status_line(char *b, size_t n)
{
	const int k = snprintf(b, n, "STATUS ov health=%d damage=%d npc=%d stats=%d closed=%d cam=%d items=%d dn=%ld gc=%d elog=%d/%d",
		(int)g_have.ov_health, (int)g_have.ov_damage, (int)g_have.ov_npc, (int)g_have.ov_engine_stats, (int)g_have.ov_draw_closed, (int)g_ovc.ok,
		g_ov_items_n, (long)g_dn_pushed, g_gc_written, (int)g_elog_have[0], (int)g_elog_have[1]);
	if (k < 0 || k >= (int)n)
		return k;
	const int k2 = snprintf(b + k, n - k, " elog_hot=%ld", (long)g_elog_hot_n); // 0.2.0-preview7 (MAJ-2): sites restored as too frequent to capture
	return k2 < 0 ? -1 : k + k2;
}
