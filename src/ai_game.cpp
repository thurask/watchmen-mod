// ai_game.cpp - Watchmen Menu: ai_heroes group, game side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the
// split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "ai_game.h"
#include "ai_ui.h"
#include "bordello.h"
#include "cam_game.h"
#include "cheats.h"
#include "hooks_enemy.h"
#include "level.h"
#include "ov_game.h"

// [until 0.2.0-preview7 the header src/ai_game.h, now part of ai_game.cpp; review finding MIN-7]
// ai_game.h - Watchmen Menu 0.2.0-preview6, ai_heroes group, game side (s20/research_ai_heroes.md). Was included once by
// watchmen_menu.cpp right after phys_game.h (it uses Status / Hero / read_hero / members_of / list helpers / SendByHash (sbh) /
// player_locked / tp_char_ok / eng_hook_install / the KillNode height / max_health_of / ov_anim (ov_game.h) / rd32 / rdf /
// list_at / player_manager (cam_game.h) / probes.h, and the hook-side parts ai_gate.h and ai_hook.h). Nothing here has run in the
// game yet.
//
// What it does:
//   * build_now: hero movement speed separate from game speed (AnimationCtrlWM +0x10C m_ncharacterspecificspeedfactor, the
//     game's own per-character speed); "Reset fight" (the existing checkpoint restart); the animation-class table per level;
//     best hit chain (hooks_enemy.cpp); seven read-only probes PA1..PA7.
//   * experimental (each behind its own box, all off): practice mode (the game's own AI pause BehaviorHandler.command_set_pause,
//     the react gate, the never-attack gates for the dummies), dance / taunt (command_force_anim_always with a state id), clear
//     the room (the game's own CharacterSpawner.Kill sequence), swap heroes (PlayerManager.command_reset + the other
//     PlayerCtrl's command_activate_player_ctrl), hero weapons for Rorschach (the disarm event's own sends), skip every camera
//     scene (TriggerActionCamera _tskipable), finisher / stomp / throw / combo counts (hooks_enemy.cpp).
//
// Threads and moments: everything runs on the game thread. Code patches are written from 'present'. Every engine command
// (SendByHash, StructType_New / _Destroy) runs in the add-on's post-update phase (ai_hook_post, called from scene_update_hook after
// the engine queue): scripts at depth 0, right after the game's update. Plain member writes (hero speed, health refill, the tour
// flag, weapon durability) are done in 'present'. Shared state is under g_ai_lock.

static CRITICAL_SECTION g_ai_lock;
static bool g_ai_lock_ready = false;

// =====================================================================================================================
// small helpers (fresh pointers every call; every read checked)
// =====================================================================================================================
static uint32_t ai_fbits(float f)
{
	uint32_t u;
	memcpy(&u, &f, 4);
	return u;
}
static uintptr_t ai_cls(int32_t id)
{
	const uintptr_t t = rdp(game::kScriptClassTable);
	return (t && id >= 0 && id <= game::kClsMaxId) ? rdp(t + (uintptr_t)id * 4) : 0;
}
// does the entity's script class derive from the class with this id (ClassType_IsDerivedFrom, read-only walk)
static bool ai_is(uintptr_t e, int32_t cls_id)
{
	return derives_from_base(e, ai_cls(cls_id)); // build 10: the one class-parent walk (core.cpp)
}
// script class id of an entity's own class (probes): looked up in the class table, ids 0..700; -1 unknown
struct AiClsCache { uintptr_t cls; int32_t id; };
static AiClsCache g_ai_clsc[64];
static int g_ai_clsc_n = 0;
static int32_t ai_class_id(uintptr_t e)
{
	const uintptr_t ct = e ? rdp(e + game::kEntClassType) : 0;
	const uintptr_t cls = ct ? rdp(ct + game::kClassTypeScriptClass) : 0;
	if (!cls)
		return -1;
	for (int i = 0; i < g_ai_clsc_n; ++i)
		if (g_ai_clsc[i].cls == cls)
			return g_ai_clsc[i].id;
	const uintptr_t t = rdp(game::kScriptClassTable);
	int32_t id = -1;
	if (t && range_ok(t, (game::kClsMaxId + 1) * 4, false))
		for (int32_t k = 0; k <= game::kClsMaxId && id < 0; ++k)
			if (*reinterpret_cast<const uint32_t *>(t + (uintptr_t)k * 4) == (uint32_t)cls)
				id = k;
	if (g_ai_clsc_n < 64)
		g_ai_clsc[g_ai_clsc_n++] = { cls, id };
	return id;
}
static uintptr_t ai_handler(uintptr_t m) { return m ? rdp(m + game::kCR_BehaviorHandler) : 0; }
static uintptr_t ai_active_root(uintptr_t m) { return rdp(members_of(ai_handler(m)) + game::kBH_ActiveRoot); }
static uintptr_t ai_acm(uintptr_t m) { return m ? members_of(rdp(m + game::kCR_AnimCtrl)) : 0; }
static int32_t ai_phys(uintptr_t m) { return m ? rd32(members_of(rdp(m + game::kCR_Physics)) + game::kCP_State, -1) : -1; }
static bool ai_slave(uintptr_t m)
{
	const uintptr_t acm = ai_acm(m);
	return acm && rdp(acm + game::kACW_SlaveOf) != 0;
}
static int32_t ai_anim_class(uintptr_t m)
{
	const uintptr_t acm = ai_acm(m);
	return acm ? rd32(acm + game::kACW_ClassId, -1) : -1;
}
// the Enemy root behaviour's forced state: data = [[ar.members+0x10]+4], +0 iForcedState; -1 unreadable
static int32_t ai_forced_state(uintptr_t ar)
{
	const uintptr_t h = rdp(members_of(ar) + game::kEnemy_Forced);
	const uintptr_t d = h ? rdp(h + 4) : 0;
	return d ? rd32(d, -1) : -1;
}
static int32_t ai_state_id(uintptr_t m)
{
	OvAnim a;
	ov_anim(m, a);
	return a.id;
}
static bool ai_pos(uintptr_t e, float p[3]) { return e && rd(e + game::kPivotWorldPos, *reinterpret_cast<float(*)[3]>(p)) && sane_float(p[0]) && sane_float(p[1]) && sane_float(p[2]); }
static float ai_dist(const float a[3], const float b[3])
{
	const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}
static void ai_name(uintptr_t e, char *out, size_t n)
{
	if (!rd_cstr(rdp(e + game::kEntName), out, n) || !out[0])
		snprintf(out, n, "0x%08X", (unsigned)e);
}
static volatile LONG g_ai_sends = 0;
// SendByHash with a padded argument block (the engine reads the slots the command declares; slot 0 can carry a return value)
static uint8_t ai_send(uintptr_t target, uint32_t hash, uint32_t a[8])
{
	if (!target)
		return 0;
	InterlockedIncrement(&g_ai_sends);
	return sbh()(reinterpret_cast<void *>(target), nullptr, hash, a);
}
// the practice decision inputs of one character
static ai::PrIn ai_pr_in(uintptr_t e, uintptr_t &m)
{
	ai::PrIn p = {};
	RCache c;
	c.n = 0;
	m = 0;
	p.eligible = hk_eligible(c, e, m);
	if (!p.eligible)
		return p;
	p.health = rdf(m + game::kCR_Health, 0.0f);
	p.placeholder = rd32(m + game::kCR_IsPlaceholder, 1);
	const uintptr_t ar = ai_active_root(m);
	p.enemy_root = ar && ai_is(ar, game::kClsEnemy);
	p.forced = p.enemy_root ? ai_forced_state(ar) : -1;
	p.slave = ai_slave(m);
	p.phys = ai_phys(m);
	return p;
}

// =====================================================================================================================
// state shared by 'present' and the post-update phase (under g_ai_lock)
// =====================================================================================================================
struct AiTr
{
	uintptr_t e;
	float minh_orig;
	bool minh_set, dancing;
	bool kept_paused;          // build 9: already paused by the game when practice took it: no set_pause(0) on release
	int32_t dance_id;
	ULONGLONG repause_at;
	// 0.2.0-preview25: a random choice: picks so far (the seed), the pick was seen playing, when it was picked
	uint32_t picks;
	bool dance_seen;
	ULONGLONG pick_at;
};
struct AiEv { int level; char text[320]; };
struct AiClear
{
	bool active, done, whole;
	float radius, pos[3];
	ULONGLONG until;
	int knocked, kept, prot, busy, far_, failed;
	uintptr_t seen[256];
	int seen_n;
};
struct AiSwap
{
	int step;                  // 0 idle, 1 reset, 2 activate, 3 verify
	bool rollback, back, done, ok;
	uintptr_t pm, new_hero, old_hero, orig_hero, orig_other;
	int idx, orig_idx, tries;
	int32_t new_type, orig_type;
	uint8_t al_reset, al_act;
	ULONGLONG t0;
	int fail_step;
	char why[200];
};
struct AiWeapon
{
	int req;                   // 1 take, 2 drop, 3 spawn (0.2.0-preview26)
	uintptr_t hero, victim, weapon;
	bool done, ok;
	uint8_t al_drop, al_pick;
	char why[200], wname[64], vname[64];
	// 0.2.0-preview26: spawn: the collection, weapon type (0 one hand, 1 two hands) and model id asked for; the carrier's own weapon
	// dropped first; command_set_weapon handled
	uintptr_t coll;
	int type;
	int32_t model;
	bool spawned, carrier_dropped;
	uint8_t al_set;
};
struct AiShared
{
	// options and context ('present' -> phase, every frame)
	bool level_ok, practice, no_ko, dance;
	int32_t dance_move;
	bool dances;               // 0.2.0-preview23: the running Bordello level's data has the cage dances (states 64 .. 66)
	bool fidgets;              // 0.2.0-preview25: and the idle / fidget states 90 .. 115
	float dance_radius;
	uintptr_t hero;
	float hero_pos[3];
	bool hero_pos_ok, kill_ok;
	// build 11: park the AI partner ('present' sets the target, the phase pauses / releases)
	uintptr_t park_target, parked;
	bool park_kept;            // the game had already paused him: no set_pause(0) on release
	ULONGLONG park_check;
	long park_repaused;
	float kill_y;
	// tracked dummies / dancers (phase owned)
	AiTr tr[64];
	int trn;
	int skipped_script, skipped_busy, paused_total, resumed_total;
	ULONGLONG next_scan, next_dance;
	// requests
	bool off_req, dance_stop_req, release_all_req;
	int taunt_req;             // 1 = the active hero plays Beckon (70)
	uint8_t taunt_al;
	bool taunt_done;
	AiClear clear;
	AiSwap swap;
	AiWeapon weapon;
	// events (phase -> 'present' log)
	AiEv ev[12];
	int ev_n;
};
static AiShared g_ai;
// g_ai_live (scene_update_hook runs ai_hook_post while 1) is defined in level.cpp before the hook (extern: wm_common.h)
static volatile LONG g_ai_calls = 0;

static void ai_ev(AiShared &c, int level, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
static void ai_ev(AiShared &c, int level, const char *fmt, ...)
{
	if (c.ev_n >= 12)
		return;
	AiEv &e = c.ev[c.ev_n++];
	e.level = level;
	va_list a;
	va_start(a, fmt);
	vsnprintf(e.text, sizeof(e.text), fmt, a);
	va_end(a);
}

struct AiActive { uintptr_t e[512]; int n; };
static AiActive g_aia;
static void ai_active_list(AiActive &a)
{
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	a.n = clm ? list_read(rdp(clm + game::kCL_ActiveList), a.e, 512) : 0;
}
static int ai_tr_find(const AiShared &c, uintptr_t e)
{
	for (int i = 0; i < c.trn; ++i)
		if (c.tr[i].e == e)
			return i;
	return -1;
}
static void ai_tr_remove(AiShared &c, int i)
{
	if (i >= 0 && i < c.trn)
		c.tr[i] = c.tr[--c.trn];
}
static bool g_ai_tutorial = false;
static void ai_publish_gate(const AiShared &c)
{
	const int n = c.trn < 64 ? c.trn : 64;
	InterlockedExchange(&g_ai_gate_n, 0);
	for (int i = 0; i < n; ++i)
		g_ai_gate_ents[i] = (uint32_t)c.tr[i].e;
	InterlockedExchange(&g_ai_gate_n, n);
	InterlockedExchange(&g_ai_gate_live, (n > 0 && !g_ai_tutorial) ? 1 : 0);
}

// =====================================================================================================================
// post-update phase: practice / dance
// =====================================================================================================================
// pause one enemy the game's own way (TriggerActionCharacterForceMove): set_movement(move heading, face heading, 0), then the
// behaviour handler's set_pause(1); m_nminhealth 1 keeps it alive (when it was below 1)
static bool ai_pause(AiShared &c, uintptr_t e, uintptr_t m, bool dancing, ULONGLONG now)
{
	if (c.trn >= 64)
		return false;
	uint32_t a[8] = { ai_fbits(rdf(m + game::kCR_MoveHeading, 0.0f)), ai_fbits(rdf(m + game::kCR_FaceHeading, 0.0f)), ai_fbits(0.0f), 0, 0, 0, 0, 0 };
	// build 9: read the game's own pause state (the active root behaviour's enabled byte) before the add-on pauses it
	const uintptr_t ar = ai_active_root(m);
	uint8_t ar_en = 1;
	if (ar)
		rd(ar + game::kNode_Enabled, ar_en);
	const bool was_paused = ai::already_paused(ar != 0, ar_en);
	ai_send(e, game::kHashSetMovement, a);
	uint32_t p[8] = { 1, 0, 0, 0, 0, 0, 0, 0 };
	ai_send(ai_handler(m), game::kHashSetPause, p);
	AiTr &t = c.tr[c.trn++];
	t = AiTr();
	t.e = e;
	t.minh_orig = rdf(m + game::kCR_MinHealth, 0.0f);
	if (!(t.minh_orig == t.minh_orig))
		t.minh_orig = 0.0f;
	t.dancing = dancing;
	t.dance_id = -1;
	t.kept_paused = was_paused;
	if (was_paused)
	{
		char nm[64];
		ai_name(e, nm, sizeof(nm));
		ai_ev(c, 0, "Practice: %s was already paused by the game; it stays paused when practice lets it go.", nm);
	}
	t.repause_at = now + 2000;
	if (c.no_ko && t.minh_orig < 1.0f && wr<float>(m + game::kCR_MinHealth, 1.0f))
		t.minh_set = true;
	++c.paused_total;
	return true;
}
// hand an enemy back: combat idle first for a dancer, set_pause(0) unless the game had paused it before (build 9), its own
// m_nminhealth back
static void ai_release(AiShared &c, const AiTr &t, bool in_level, bool idle_first)
{
	const uintptr_t m = in_level ? members_of(t.e) : 0;
	if (!m)
		return;
	if (idle_first)
	{
		uint32_t a[8] = { (uint32_t)game::kStateCombatIdle, ai_fbits(game::kNoOverride), ai_fbits(game::kNoOverride), 0, 0, 0, 0, 0 };
		ai_send(rdp(m + game::kCR_AnimCtrl), game::kHashForceAnim, a);
	}
	if (!t.kept_paused)
	{
		uint32_t p[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
		ai_send(ai_handler(m), game::kHashSetPause, p);
	}
	if (t.minh_set)
		wr<float>(m + game::kCR_MinHealth, t.minh_orig);
	++c.resumed_total;
}

static void ai_requests_off(AiShared &c, const AiActive &a)
{
	if (c.release_all_req)
	{
		for (int i = 0; i < c.trn; ++i)
			ai_release(c, c.tr[i], in_array(a.e, a.n, c.tr[i].e), c.tr[i].dancing);
		c.trn = 0;
		c.release_all_req = c.off_req = c.dance_stop_req = false;
	}
	if (c.dance_stop_req)
	{
		c.dance_stop_req = false;
		for (int i = 0; i < c.trn;)
		{
			AiTr &t = c.tr[i];
			if (!t.dancing)
			{
				++i;
				continue;
			}
			const bool in = in_array(a.e, a.n, t.e);
			if (c.practice)
			{
				// practice keeps it as a dummy: only back to the combat idle
				const uintptr_t m = in ? members_of(t.e) : 0;
				if (m)
				{
					uint32_t x[8] = { (uint32_t)game::kStateCombatIdle, ai_fbits(game::kNoOverride), ai_fbits(game::kNoOverride), 0, 0, 0, 0, 0 };
					ai_send(rdp(m + game::kCR_AnimCtrl), game::kHashForceAnim, x);
				}
				t.dancing = false;
				t.dance_id = -1;
				++i;
			}
			else
			{
				ai_release(c, t, in, true);
				ai_tr_remove(c, i);
			}
		}
	}
	if (c.off_req)
	{
		c.off_req = false;
		for (int i = 0; i < c.trn;)
		{
			if (c.tr[i].dancing && c.dance)
			{
				++i;
				continue;
			}
			ai_release(c, c.tr[i], in_array(a.e, a.n, c.tr[i].e), c.tr[i].dancing);
			ai_tr_remove(c, i);
		}
	}
}

static void ai_scan(AiShared &c, const AiActive &a, ULONGLONG now)
{
	// tracked entities: gone / dead -> forgotten; taken by a level script -> handed back; below the KillNode -> the game kills
	for (int i = 0; i < c.trn;)
	{
		AiTr &t = c.tr[i];
		const uintptr_t m = in_array(a.e, a.n, t.e) ? members_of(t.e) : 0;
		if (!m || !(rdf(m + game::kCR_Health, 0.0f) > 0.0f))
		{
			// build 8 (review B10): a dummy that died while still in the active list is handed back (set_pause(0), its own
			// m_nminhealth) before it is forgotten, so a recycled character object does not come back paused with min health 1.
			// One that already left the list is not touched (its memory may be gone).
			if (m)
				ai_release(c, t, true, false);
			ai_tr_remove(c, i);
			continue;
		}
		const uintptr_t ar = ai_active_root(m);
		const int32_t fs = (ar && ai_is(ar, game::kClsEnemy)) ? ai_forced_state(ar) : 0;
		if (fs > 0)
		{
			char nm[64];
			ai_name(t.e, nm, sizeof(nm));
			ai_release(c, t, true, t.dancing);
			ai_ev(c, 0, "Practice: %s was given a forced state (%d) by a level script; it is no longer paused.", nm, (int)fs);
			ai_tr_remove(c, i);
			continue;
		}
		float p[3];
		if (t.minh_set && c.kill_ok && ai_pos(t.e, p) && p[1] < c.kill_y)
		{
			wr<float>(m + game::kCR_MinHealth, t.minh_orig);
			t.minh_set = false;
		}
		if (now >= t.repause_at)
		{
			// 0.2.0-preview21 (audit W-2, as the partner fix of build 15): the game un-paused a dummy it had paused itself, so
			// this pause is the add-on's now and the release must switch its AI back on
			uint8_t en = 0;
			if (t.kept_paused && ar && rd(ar + game::kNode_Enabled, en) && en)
			{
				t.kept_paused = false;
				char nm[64];
				ai_name(t.e, nm, sizeof(nm));
				ai_ev(c, 0, "Practice: the game switched %s's AI back on; paused again, and practice will un-pause it when it lets go.", nm);
			}
			uint32_t x[8] = { 1, 0, 0, 0, 0, 0, 0, 0 };
			ai_send(ai_handler(m), game::kHashSetPause, x);
			t.repause_at = now + 2000;
		}
		++i;
	}
	if (!c.practice && !c.dance)
		return;
	int dancers = 0;
	for (int i = 0; i < c.trn; ++i)
		dancers += c.tr[i].dancing ? 1 : 0;
	c.skipped_script = c.skipped_busy = 0;
	for (int k = 0; k < a.n; ++k)
	{
		const uintptr_t e = a.e[k];
		const int ti = ai_tr_find(c, e);
		bool near_ = false;
		float p[3];
		if (c.dance && c.hero_pos_ok && ai_pos(e, p))
			near_ = ai_dist(p, c.hero_pos) <= c.dance_radius;
		if (ti >= 0)
		{
			if (c.dance && near_ && !c.tr[ti].dancing && dancers < 32)
				c.tr[ti].dancing = true, ++dancers;
			continue;
		}
		uintptr_t m = 0;
		const ai::PrOut o = ai::practice_classify(ai_pr_in(e, m));
		if (o == ai::PR_SCRIPT)
			++c.skipped_script;
		else if (o == ai::PR_BUSY)
			++c.skipped_busy;
		if (o != ai::PR_TRACK)
			continue;
		const bool dance_it = c.dance && near_ && dancers < 32;
		if (!c.practice && !dance_it)
			continue;
		if (ai_pause(c, e, m, dance_it, now) && dance_it)
			++dancers;
	}
}

volatile LONG g_ai_repicks = 0; // 0.2.0-preview25: random picks made (the first one of each dancer included)
static void ai_dance_tick(AiShared &c, ULONGLONG now)
{
	for (int i = 0; i < c.trn; ++i)
	{
		AiTr &t = c.tr[i];
		if (!t.dancing)
			continue;
		const uintptr_t m = members_of(t.e);
		if (!m)
			continue;
		int32_t want;
		if (ai::random_choice(c.dance_move))
		{
			// 0.2.0-preview25: a new pick when the last one was seen playing and has ended (or held past its time), or there is none yet
			const int32_t cur = ai_state_id(m);
			if (t.dance_id >= 0 && cur == t.dance_id)
				t.dance_seen = true;
			const bool over = t.dance_seen && (cur != t.dance_id || now - t.pick_at >= ai::random_hold_ms(t.dance_id));
			if (t.dance_id < 0 || over)
			{
				t.dance_id = ai::random_pick(c.dance_move, ai_anim_class(m), (uint32_t)(t.e >> 4) * 2654435761u + ++t.picks, t.dance_id,
					c.dances, c.fidgets);
				t.dance_seen = false;
				t.pick_at = now;
				InterlockedIncrement(&g_ai_repicks);
			}
			want = t.dance_id;
		}
		else
			want = t.dance_id = ai::dance_pick(c.dance_move, ai_anim_class(m), (uint32_t)(t.e >> 4), c.dances);
		if (ai::dance_needs_force(ai_state_id(m), want, ai_phys(m), rdf(m + game::kCR_Health, 0.0f)))
		{
			uint32_t a[8] = { (uint32_t)want, ai_fbits(game::kNoOverride), ai_fbits(game::kNoOverride), 0, 0, 0, 0, 0 };
			ai_send(rdp(m + game::kCR_AnimCtrl), game::kHashForceAnim, a);
		}
	}
}

// =====================================================================================================================
// post-update phase: clear the room (CharacterSpawner.Kill's own sequence)
// =====================================================================================================================
typedef void(__fastcall *AiStructFn)(void *type, void *edx, uint32_t *slot);
bool g_ai_feat_kill = false;
char g_ai_kill_msg[300] = "not checked";
static bool ai_kill(uintptr_t e)
{
	void *type = reinterpret_cast<void *>(rdp(game::kDamageStructType));
	if (!type || !g_ai_feat_kill)
		return false;
	uint32_t slot = 0;
	reinterpret_cast<AiStructFn>(game::kStructNew)(type, nullptr, &slot);
	const uintptr_t data = slot ? rdp(slot + 4) : 0;
	uint8_t al = 0;
	if (data && range_ok(data, game::kDS_Size, true))
	{
		wr<float>(data + game::kDS_Damage, ai::kKillDamage);
		wr<uint32_t>(data + game::kDS_Inflictor, 0);
		uint32_t a[8] = { 0, slot, 0, 0, 0, 0, 0, 0 };
		al = ai_send(e, game::kHashGiveDamage, a);
	}
	reinterpret_cast<AiStructFn>(game::kStructDestroy)(type, nullptr, &slot);
	return al != 0;
}
static bool ai_seen(AiClear &k, uintptr_t e)
{
	for (int i = 0; i < k.seen_n; ++i)
		if (k.seen[i] == e)
			return true;
	if (k.seen_n < 256)
		k.seen[k.seen_n++] = e;
	return false;
}
static void ai_clear_step(AiShared &c, const AiActive &a, ULONGLONG now)
{
	AiClear &k = c.clear;
	int this_frame = 0, busy = 0;
	for (int i = 0; i < a.n; ++i)
	{
		const uintptr_t e = a.e[i];
		bool dup = false;
		for (int j = 0; j < k.seen_n && !dup; ++j)
			dup = k.seen[j] == e;
		if (dup)
			continue;
		RCache rc;
		rc.n = 0;
		uintptr_t m = 0;
		ai::ClearIn in = {};
		in.eligible = hk_eligible(rc, e, m);
		if (!in.eligible)
			continue;
		const float h = rdf(m + game::kCR_Health, 0.0f);
		in.alive = h > 0.0f;
		in.placeholder = rd32(m + game::kCR_IsPlaceholder, 1) != 0;
		in.invulnerable = rd32(m + game::kCR_Invulnerable, 0);
		in.damage_state = rd32(m + game::kCR_DamageState, 0);
		const int ti = ai_tr_find(c, e);
		in.min_health = ti >= 0 ? c.tr[ti].minh_orig : rdf(m + game::kCR_MinHealth, 0.0f);
		float p[3];
		in.in_range = k.whole || (ai_pos(e, p) && ai_dist(p, k.pos) <= k.radius);
		in.slave = ai_slave(m);
		in.phys = ai_phys(m);
		const ai::ClearOut o = ai::clear_classify(in);
		switch (o)
		{
		case ai::CL_KNOCK:
			if (this_frame >= ai::kClearPerFrame)
			{
				++busy;
				break;
			}
			if (ti >= 0)
			{
				ai_release(c, c.tr[ti], true, false); // a practice dummy: its own m_nminhealth back, AI on, then the kill
				ai_tr_remove(c, ti);
			}
			ai_seen(k, e);
			++this_frame;
			if (ai_kill(e))
				++k.knocked;
			else
				++k.failed;
			break;
		case ai::CL_KEPT: ai_seen(k, e); ++k.kept; break;
		case ai::CL_PROT: ai_seen(k, e); ++k.prot; break;
		case ai::CL_FAR: ai_seen(k, e); ++k.far_; break;
		case ai::CL_BUSY: ++busy; break;
		default: break;
		}
	}
	if (busy == 0 || now >= k.until)
	{
		k.busy = busy;
		k.active = false;
		k.done = true;
	}
}

// =====================================================================================================================
// post-update phase: swap heroes (the game's own binding, PlayerManager.command_game_event 1 / command_character_take_control)
// =====================================================================================================================
static uintptr_t ai_pm_ctrl(uintptr_t pm, int idx) { return list_at(rdp(members_of(pm) + game::kPM_PlayerCtrls), idx); }
static void ai_swap_fail(AiShared &c, ULONGLONG now, const char *why)
{
	AiSwap &w = c.swap;
	if (!w.rollback)
	{
		w.fail_step = w.step;
		snprintf(w.why, sizeof(w.why), "%s", why);
		// rollback: the original binding exactly as the game's event 1 makes it
		w.rollback = true;
		w.new_hero = w.orig_hero;
		w.old_hero = w.orig_other;
		w.idx = w.orig_idx;
		w.new_type = w.orig_type;
		w.step = 1;
		w.t0 = now;
		w.tries = 0;
		return;
	}
	w.step = 0;
	w.done = true;
	w.ok = false;
	snprintf(w.why + strlen(w.why), sizeof(w.why) - strlen(w.why), "; the rollback failed too (%s)", why);
}
static void ai_swap_step(AiShared &c, ULONGLONG now)
{
	AiSwap &w = c.swap;
	if (w.step == 1)
	{
		uint32_t a[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
		w.al_reset = ai_send(w.pm, game::kHashPmReset, a);
		w.step = 2;
		w.t0 = now;
		return;
	}
	if (now - w.t0 > ai::kSwapTimeoutMs)
		return ai_swap_fail(c, now, w.step == 2 ? "the other player control did not become free / accept the hero within 1 s" :
			"the hero was not bound to the player control within 1 s");
	if (w.step == 2)
	{
		const uintptr_t ctrl = ai_pm_ctrl(w.pm, w.idx);
		if (!ctrl || rd32(members_of(ctrl) + game::kPC_PlayerId, 0) != -1)
			return;
		uint32_t a[8] = { 0, 0, (uint32_t)w.new_hero, 0, 0, 0, 0, 0 };
		w.al_act = ai_send(ctrl, game::kHashActivateCtrl, a);
		++w.tries;
		if (w.al_act == 1)
			w.step = 3;
		return;
	}
	if (w.step == 3)
	{
		const uintptr_t ctrl = ai_pm_ctrl(w.pm, w.idx);
		if (!ctrl || rdp(members_of(w.new_hero) + game::kCR_PlayerCtrl) != ctrl)
			return;
		// nothing in the game clears the old hero's m_eplayerctrl; IsAIPartner needs it 0
		wr<uint32_t>(members_of(w.old_hero) + game::kCR_PlayerCtrl, 0);
		w.step = 0;
		w.done = true;
		w.ok = !w.rollback;
	}
}

// =====================================================================================================================
// post-update phase: weapons (the disarm event 32's own sends), taunt
// =====================================================================================================================
static void ai_weapon_step(AiShared &c, const AiActive &a)
{
	AiWeapon &w = c.weapon;
	const int req = w.req;
	w.req = 0;
	w.done = true;
	w.ok = false;
	const uintptr_t hm = in_array(a.e, a.n, w.hero) ? members_of(w.hero) : 0;
	if (!hm)
		return (void)snprintf(w.why, sizeof(w.why), "%s", "the hero is not in the level any more");
	if (req == 2)
	{
		uint32_t r[8] = {};
		w.weapon = rdp(hm + game::kCR_Weapon);
		if (!w.weapon)
			return (void)snprintf(w.why, sizeof(w.why), "%s", "Rorschach holds no weapon");
		w.al_drop = ai_send(w.hero, game::kHashForceDropWeapon, r);
		w.ok = w.al_drop != 0;
		snprintf(w.why, sizeof(w.why), "%s", w.ok ? "" : "command_force_drop_weapon was not handled");
		return;
	}
	const uintptr_t vm = in_array(a.e, a.n, w.victim) ? members_of(w.victim) : 0;
	if (!vm || !(rdf(vm + game::kCR_Health, 0.0f) > 0.0f))
		return (void)snprintf(w.why, sizeof(w.why), "%s", "that enemy is gone");
	if (ai_slave(vm))
		return (void)snprintf(w.why, sizeof(w.why), "%s", "that enemy is in a paired move");
	ai_name(w.victim, w.vname, sizeof(w.vname));
	int32_t old_type = 0;
	// spawn: every exit after command_set_weapon that leaves the carrier unarmed puts its weapon type back (the game's set_weapon wrote it)
	auto type_back = [&]() {
		if (req == 3 && !rdp(vm + game::kCR_Weapon))
			wr<int32_t>(vm + game::kCR_WeaponType, old_type);
	};
	if (req == 3)
	{
		// 0.2.0-preview26 (TODO 1r): the game arms the carrier with a new copy (command_set_weapon), the hero takes it at once below
		const uintptr_t def = members_of(rdp(vm + game::kCR_Def));
		if (!def || rdp(def + (w.type ? game::kDef_WeaponTwoHands : game::kDef_WeaponOneHand)) != w.coll)
			return (void)snprintf(w.why, sizeof(w.why), "%s", "that enemy no longer carries this kind of weapon");
		if (rdp(vm + game::kCR_Weapon))
		{
			uint32_t r0[8] = {};
			ai_send(w.victim, game::kHashForceDropWeapon, r0);
			w.carrier_dropped = true;
		}
		old_type = rd32(vm + game::kCR_WeaponType, -1);
		const int32_t old_prio = rd32(vm + game::kCR_PriorityWeaponModel, 0);
		wr<int32_t>(vm + game::kCR_PriorityWeaponModel, w.model);
		uint32_t t[8] = { (uint32_t)w.type, 0, 0, 0, 0, 0, 0, 0 };
		w.al_set = ai_send(w.victim, game::kHashSetWeapon, t);
		wr<int32_t>(vm + game::kCR_PriorityWeaponModel, old_prio);
		if (!rdp(vm + game::kCR_Weapon))
		{
			type_back();
			return (void)snprintf(w.why, sizeof(w.why), "command_set_weapon gave %s no weapon (handled %u)", w.vname, (unsigned)w.al_set);
		}
		w.spawned = true;
	}
	uint32_t r[8] = {};
	w.al_drop = ai_send(w.victim, game::kHashForceDropWeapon, r);
	w.weapon = r[0];
	if (!w.weapon)
	{
		type_back();
		return (void)snprintf(w.why, sizeof(w.why), "%s", "that enemy has no weapon");
	}
	if (rdp(hm + game::kCR_Weapon))
	{
		uint32_t r2[8] = {};
		ai_send(w.hero, game::kHashForceDropWeapon, r2);
	}
	uint32_t p[8] = { (uint32_t)w.hero, ai_fbits(game::kPickupTime), 0, 0, 0, 0, 0, 0 };
	w.al_pick = ai_send(w.weapon, game::kHashDoActualPickup, p);
	ai_name(w.weapon, w.wname, sizeof(w.wname));
	if (!w.al_pick)
	{
		// build 8 (review B11): the game refused the pickup (do_actual_pickup returned 0): the weapon entity stays where it is and the
		// hero's weapon pointer is NOT written (it used to be, so the hero "held" a weapon still owned elsewhere)
		snprintf(w.why, sizeof(w.why), "the game refused the pickup of %s", w.wname);
		type_back();
		return;
	}
	wr<uint32_t>(hm + game::kCR_Weapon, (uint32_t)w.weapon); // as the game's event does after the pickup (CharacterRootLogic.c:7841)
	type_back(); // the carrier is unarmed again: its weapon type as before
	w.ok = true;
	w.why[0] = 0;
}

// =====================================================================================================================
// the phase (after the engine queue, the knockback drain and the physics group; before the camera group's last write)
// =====================================================================================================================
// build 11: park the AI partner with the same AI pause as a practice dummy (set_movement speed 0, then the behaviour handler's
// set_pause(1)). Checked once a second: if the game switched his AI back on (a script, his catch-up logic), paused again.
static void ai_park_pause(uintptr_t e, uintptr_t m)
{
	uint32_t a[8] = { ai_fbits(rdf(m + game::kCR_MoveHeading, 0.0f)), ai_fbits(rdf(m + game::kCR_FaceHeading, 0.0f)), ai_fbits(0.0f), 0, 0, 0, 0, 0 };
	ai_send(e, game::kHashSetMovement, a);
	uint32_t p[8] = { 1, 0, 0, 0, 0, 0, 0, 0 };
	ai_send(ai_handler(m), game::kHashSetPause, p);
}
static void ai_park_step(AiShared &c, const AiActive &a, ULONGLONG now)
{
	if (c.parked && (c.parked != c.park_target || !in_array(a.e, a.n, c.parked)))
	{
		const bool here = in_array(a.e, a.n, c.parked);
		const uintptr_t m = here ? members_of(c.parked) : 0;
		if (m && !c.park_kept)
		{
			uint32_t p[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
			ai_send(ai_handler(m), game::kHashSetPause, p);
		}
		ai_ev(c, 0, "Park the partner: %s (paused again %ld time(s) while parked).", !here ? "he is no longer in the level; forgotten"
			: c.park_kept ? "released (the game had paused him itself, so he stays as the game left him)" : "released, his AI is on again", c.park_repaused);
		c.parked = 0;
	}
	if (c.park_target && !c.parked && in_array(a.e, a.n, c.park_target))
	{
		const uintptr_t m = members_of(c.park_target);
		if (!m)
			return;
		const uintptr_t ar = ai_active_root(m);
		uint8_t en = 1;
		if (ar)
			rd(ar + game::kNode_Enabled, en);
		c.park_kept = ai::already_paused(ar != 0, en);
		ai_park_pause(c.park_target, m);
		c.parked = c.park_target;
		c.park_check = now + 1000;
		c.park_repaused = 0;
		char nm[64];
		ai_name(c.parked, nm, sizeof(nm));
		ai_ev(c, 0, "Park the partner: %s paused where he stands (the game's AI pause)%s.", nm, c.park_kept ? "; the game had already paused him" : "");
	}
	else if (c.parked && now >= c.park_check)
	{
		c.park_check = now + 1000;
		const uintptr_t m = members_of(c.parked);
		const uintptr_t ar = m ? ai_active_root(m) : 0;
		uint8_t en = 0;
		if (ar && rd(ar + game::kNode_Enabled, en) && en)
		{
			ai_park_pause(c.parked, m);
			// 0.2.0-preview15 (review MAJOR-1): this pause is the add-on's now, so the release must switch his AI back on even when
			// the game had paused him itself at park time (it already un-paused him and will not do so again)
			c.park_kept = false;
			if (++c.park_repaused == 1 || c.park_repaused % 10 == 0)
				ai_ev(c, 0, "Park the partner: the game switched his AI back on; paused again (%ld time(s)).", c.park_repaused);
		}
	}
}

void ai_hook_post()
{
	if (!g_ai_lock_ready)
		return;
	EnterCriticalSection(&g_ai_lock);
	const bool own = g_rcache_thread == 0;
	if (own)
		rcache_begin_frame();
	InterlockedIncrement(&g_ai_calls);
	AiShared &c = g_ai;
	const ULONGLONG now = GetTickCount64();
	AiActive &a = g_aia;
	ai_active_list(a);
	if (!c.level_ok)
	{
		// no level: nothing is sent; 'present' clears the tables on a level change
		if (own)
			rcache_end_frame();
		LeaveCriticalSection(&g_ai_lock);
		return;
	}
	ai_requests_off(c, a);
	ai_park_step(c, a, now); // build 11
	if ((c.practice || c.dance || c.trn > 0) && now >= c.next_scan)
	{
		c.next_scan = now + 500;
		ai_scan(c, a, now);
	}
	if (c.dance && now >= c.next_dance)
	{
		c.next_dance = now + 250;
		ai_dance_tick(c, now);
	}
	if (c.clear.active)
		ai_clear_step(c, a, now);
	if (c.swap.step)
		ai_swap_step(c, now);
	if (c.weapon.req)
		ai_weapon_step(c, a);
	if (c.taunt_req)
	{
		c.taunt_req = 0;
		const uintptr_t m = in_array(a.e, a.n, c.hero) ? members_of(c.hero) : 0;
		uint32_t x[8] = { (uint32_t)game::kStateBeckon, ai_fbits(game::kNoOverride), ai_fbits(game::kNoOverride), 0, 0, 0, 0, 0 };
		c.taunt_al = m ? ai_send(rdp(m + game::kCR_AnimCtrl), game::kHashForceAnim, x) : 0;
		c.taunt_done = true;
	}
	ai_publish_gate(c);
	if (own)
		rcache_end_frame();
	LeaveCriticalSection(&g_ai_lock);
}

// =====================================================================================================================
// 'present' side
// =====================================================================================================================
static uintptr_t g_ai_lsc = 0, g_ai_clm = 0;
static bool g_ai_level_ok = false;
char g_ai_pr_msg[320] = "", g_ai_dance_msg[320] = "", g_ai_clear_msg[400] = "", g_ai_swap_msg[400] = "",
	g_ai_weapon_msg[320] = "", g_ai_speed_msg[240] = "";
static char g_ai_tour_msg[240] = "";
int g_ai_pr_level = 0, g_ai_dance_level = 0, g_ai_clear_level = 0, g_ai_swap_level = 0, g_ai_weapon_level = 0;
volatile LONG g_ai_btn_dance = 0, g_ai_btn_dance_stop = 0, g_ai_btn_taunt = 0, g_ai_btn_clear = 0, g_ai_btn_swap = 0, g_ai_btn_take = 0,
	g_ai_btn_drop = 0, g_ai_btn_reset_fight = 0;
bool g_ai_dance_on = false;     // the dance runs (session; Dance! / Stop)
bool g_ai_park_box = false, g_ai_partner_noatk_box = false; // build 11 (session only)
bool g_ai_parked_view = false;
long g_ai_park_repaused_view = 0;
volatile LONG g_ai_partner_noatk_e = 0; // the AI partner whose attack starts the never-attack gates refuse (0 = none)
int g_ai_trn_view = 0, g_ai_dancers_view = 0, g_ai_skip_script_view = 0;
bool g_ai_dances_view = false; // 0.2.0-preview23
bool g_ai_fidgets_view = false; // 0.2.0-preview25
static int g_ai_skip_busy_view = 0;
static bool g_ai_hook_warned = false;
static SumState g_ai_sum; // 0.2.0-preview7 (MIN-9): sum_due (the practice summary logs the totals, not the deltas)
// swap bookkeeping
static bool g_ai_swapped = false;      // the human hero is not the game mode's hero
int32_t g_ai_swap_mode_type = -1; // the game mode's own hero (0 Rorschach, 1 Nite Owl)
// swap protection (0.2.0-preview6 review fix): a runtime override OR-ed into the two invulnerability switches
// (effective = box || g_ai_prot_on); the user's boxes in g_want and the settings file are never changed by it
bool g_ai_prot_on = false;
// Switch everything off while swapped: the swap back is retried each frame (the Allow box ignored) until it is done or the level
// changes (0.2.0-preview6 review fix)
bool g_ai_swap_back_pending = false;
static ULONGLONG g_ai_swap_back_next = 0;
static int g_ai_swap_back_fails = 0;
char g_ai_swap_back_why[300] = "";
bool g_ai_swap_busy = false;
// hero speed: per entity the value it had
struct AiSpeedSave { uintptr_t e, acm; float orig; };
static AiSpeedSave g_ai_speed_saved[4];
static int g_ai_speed_n = 0;
static float g_ai_speed_logged = -1.0f;
// skip tours: tours whose _tskipable the add-on set
struct AiTourSave { uintptr_t e; };
static AiTourSave g_ai_tours[16];
static int g_ai_tours_n = 0;
static long g_ai_tours_set = 0, g_ai_tours_restored = 0;
char g_ai_tour_now[96] = "";

static void ai_refuse(char *msg, size_t n, int &level, const char *log_prefix, const char *why)
{
	snprintf(msg, n, "Not now: %s.", why);
	level = 1;
	wlog(lvl::warn, "%s: refused (%s).", log_prefix, why);
}
static bool ai_hook_ready(char *why, size_t n)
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
// the pause / options menu or the game-over screen is up (LevelSceneCtrl members +0x00 / +0x04, as scene_ready reads them)
static bool ai_menu_open(const Status &s)
{
	const uintptr_t lm = members_of(s.lsc);
	return lm && (rd32(lm + game::kLSC_InsideMenu, 0) != 0 || rd32(lm + game::kLSC_InGameOver, 0) != 0);
}
// a level runs and the active human hero can act (the common refusals)
static const char *ai_level_why(const Status &s, int &hi)
{
	hi = active_hero_index(s);
	if (s.game_mode < 1 || s.game_mode > 3 || !s.clm || !s.level_loaded)
		return "no level is running";
	if (s.loading)
		return "a level is loading";
	if (ai_menu_open(s))
		return "a menu or the game-over screen is open";
	if (cam_photo_active())
		return "photo mode is on";
	if (hi < 0 || !s.hero[hi].found || !(s.hero[hi].health > 0.0f))
		return "no human-controlled hero found";
	return nullptr;
}

// ---------------------------------------------------------------- feature check (start-up) and the first-use installs
void ai_feature_check()
{
	char why[300];
	g_ai_feat_react = sig_check(game::kSigEnemyReact, why, sizeof(why));
	if (!g_ai_feat_react)
		snprintf(g_ai_react_msg, sizeof(g_ai_react_msg), "unavailable: %s", why);
	g_ai_feat_sinks = ai_sinks_feature_check(why, sizeof(why));
	if (!g_ai_feat_sinks)
		snprintf(g_ai_sinks_msg, sizeof(g_ai_sinks_msg), "unavailable: %s", why);
	g_ai_feat_kill = sig_check(game::kSigStructNew, why, sizeof(why)) && sig_check(game::kSigStructDestroy, why, sizeof(why));
	snprintf(g_ai_kill_msg, sizeof(g_ai_kill_msg), "%s", g_ai_feat_kill ? "ok" : why);
	if (!g_ai_feat_react)
		wlog(lvl::warn, "Practice: %s. Practice and dance still pause enemies, but dummies may block, dodge and counter.", g_ai_react_msg);
	if (!g_ai_feat_sinks)
		wlog(lvl::warn, "Finisher / combo counts: %s. The rest of the session stats work.", g_ai_sinks_msg);
	if (!g_ai_feat_kill)
		wlog(lvl::warn, "Clear the room: %s. The button stays off.", g_ai_kill_msg);
}
// practice / dance first use: the react gate and the never-attack gates (they then stay until unload, gated)
static void ai_gates_install()
{
	if (!g_ai_react_tried)
	{
		g_ai_react_tried = true;
		if (g_ai_feat_react)
			ai_react_install();
	}
	if (!g_noatk_hooks && !g_noatk_install_tried)
	{
		g_noatk_install_tried = true;
		if (g_feat_noatk_ok)
			noatk_hooks_install();
	}
}

// ---------------------------------------------------------------- swap protection (both heroes invulnerable while swapped)
// 0.2.0-preview6 review fix: an override only; g_want.invuln / partner_invuln (the user's boxes, the settings file) stay as they are
static void ai_protect(bool on)
{
	if (on == g_ai_prot_on)
		return;
	g_ai_prot_on = on;
	if (on)
		wlog(lvl::info, "Swap protection: both heroes invulnerable while swapped (your own invulnerability boxes are not changed).");
	else
		wlog(lvl::info, "Swap protection: handed back (invulnerability as your boxes say: heroes %s, AI partner %s).", g_want.invuln ? "on" : "off",
			g_want.partner_invuln ? "on" : "off");
}

// ---------------------------------------------------------------- level change: every table forgotten (new entities), no sends
static void ai_level_changed(const char *why)
{
	EnterCriticalSection(&g_ai_lock);
	const int had = g_ai.trn;
	g_ai.trn = 0;
	g_ai.off_req = g_ai.dance_stop_req = g_ai.release_all_req = false;
	g_ai.clear = AiClear();
	g_ai.swap = AiSwap();
	g_ai.weapon = AiWeapon();
	g_ai.taunt_req = 0;
	g_ai.parked = g_ai.park_target = 0; // build 11: the parked partner belongs to the old level (nothing sent)
	ai_publish_gate(g_ai);
	LeaveCriticalSection(&g_ai_lock);
	InterlockedExchange(&g_ai_partner_noatk_e, 0);
	if (g_want.ai_practice || g_have.ai_practice)
		wlog(lvl::info, "Practice mode off (%s): %d dummies forgotten (the level made new enemies).", why, had);
	if (g_ai_dance_on)
		wlog(lvl::info, "Dance: stopped (%s).", why);
	g_want.ai_practice = g_have.ai_practice = false;
	g_ai_dance_on = false;
	if (g_ai_swapped || g_ai_swap_busy)
		wlog(lvl::info, "Swap: the level reloaded, so the game bound its own hero again; swap state cleared.");
	g_ai_swapped = g_ai_swap_busy = false;
	ai_protect(false); // 0.2.0-preview6 review fix: the game bound its own hero again, nothing to protect
	if (g_ai_swap_back_pending)
		wlog(lvl::info, "Swap back (Switch everything off): no longer needed (%s; the game bound its own hero again).", why);
	g_ai_swap_back_pending = false;
	g_ai_swap_back_fails = 0;
	g_ai_speed_n = 0;
	g_ai_tours_n = 0;
	g_ai_tour_now[0] = 0;
}

// ---------------------------------------------------------------- hero speed (build_now, plain member writes)
static void ai_speed_restore_all(const char *why)
{
	int n = 0;
	for (int i = 0; i < g_ai_speed_n; ++i)
	{
		const AiSpeedSave &v = g_ai_speed_saved[i];
		if (v.acm == ai_acm(members_of(v.e)) && wr<float>(v.acm + game::kACW_CharSpeed, v.orig))
			++n;
	}
	if (g_ai_speed_n)
		wlog(lvl::info, "Hero speed off (%s): %d hero(es) back to their own speed.", why, n);
	g_ai_speed_n = 0;
	g_ai_speed_logged = -1.0f;
}
static void ai_speed_present(const Status &s)
{
	const Settings &h = g_have;
	if (!h.ai_speed_on || !g_ai_level_ok)
	{
		if (g_ai_speed_n)
			ai_speed_restore_all(!h.ai_speed_on ? "box unticked" : "no level");
		return;
	}
	const float f = ai::speed_clamp(h.ai_speed);
	uintptr_t want[2] = { 0, 0 };
	for (int i = 0; i < 2; ++i)
		if (s.hero[i].found && (s.hero[i].human || (s.hero[i].partner && h.ai_speed_partner)) && s.hero[i].health > 0.0f)
			want[i] = s.hero[i].entity;
	// heroes no longer wanted (partner box unticked, swapped): their own value back
	for (int k = 0; k < g_ai_speed_n;)
	{
		AiSpeedSave &v = g_ai_speed_saved[k];
		if (v.e != want[0] && v.e != want[1])
		{
			if (v.acm == ai_acm(members_of(v.e)))
				wr<float>(v.acm + game::kACW_CharSpeed, v.orig);
			g_ai_speed_saved[k] = g_ai_speed_saved[--g_ai_speed_n];
			continue;
		}
		++k;
	}
	for (int i = 0; i < 2; ++i)
	{
		if (!want[i])
			continue;
		const uintptr_t acm = ai_acm(members_of(want[i]));
		const int32_t cls = acm ? rd32(acm + game::kACW_ClassId, -1) : -1;
		if (!acm || !ai::hero_body_class(cls))
			continue;
		int k = 0;
		while (k < g_ai_speed_n && g_ai_speed_saved[k].e != want[i])
			++k;
		if (k == g_ai_speed_n)
		{
			float o = 1.0f;
			if (g_ai_speed_n >= 4 || !rd(acm + game::kACW_CharSpeed, o) || !ai::speed_orig_sane(o))
				continue;
			g_ai_speed_saved[g_ai_speed_n++] = { want[i], acm, o };
		}
		AiSpeedSave &v = g_ai_speed_saved[k];
		v.acm = acm;
		const float target = ai::speed_target(v.orig, f);
		float cur = 0.0f;
		if (rd(acm + game::kACW_CharSpeed, cur) && ai::speed_needs_write(cur, target))
			wr<float>(acm + game::kACW_CharSpeed, target);
		if (s.hero[i].human && g_ai_speed_logged != f)
		{
			g_ai_speed_logged = f;
			const uintptr_t ac = rdp(members_of(want[i]) + game::kCR_AnimCtrl);
			wlog(lvl::info, "Hero speed %.2fx (%s AnimationCtrl 0x%08X, was %.2f).", f, ai::hero_name(s.hero[i].type), (unsigned)ac, v.orig);
			snprintf(g_ai_speed_msg, sizeof(g_ai_speed_msg), "%s: %.2fx (own speed %.2f).", ai::hero_name(s.hero[i].type), f, v.orig);
		}
	}
}

// ---------------------------------------------------------------- skip camera scenes (experimental, plain member writes)
static void ai_tours_restore_all(const char *why)
{
	int n = 0;
	for (int i = 0; i < g_ai_tours_n; ++i)
	{
		const uintptr_t m = members_of(g_ai_tours[i].e);
		if (m && ai_is(g_ai_tours[i].e, game::kClsTriggerActionCamera) && rd32(m + game::kTAC_Skipable, 0) == 1 && wr<int32_t>(m + game::kTAC_Skipable, 0))
			++n, ++g_ai_tours_restored;
	}
	if (g_ai_tours_n)
		wlog(lvl::info, "Camera scenes: %d scene(s) unskippable again (%s).", n, why);
	g_ai_tours_n = 0;
	g_ai_tour_now[0] = 0;
}
static void ai_tours_present(const Status &s)
{
	if (!g_have.ai_skip_tours || !g_ai_level_ok)
	{
		if (g_ai_tours_n)
			ai_tours_restore_all(!g_have.ai_skip_tours ? "box unticked" : "no level");
		return;
	}
	uintptr_t keys[32];
	int nk = 0;
	for (int h = 0; h < 2; ++h)
	{
		if (!s.hero[h].found || !s.hero[h].human)
			continue;
		const uintptr_t pcm = members_of(rdp(members_of(s.hero[h].entity) + game::kCR_PlayerCtrl));
		uintptr_t k[16];
		const int n = pcm ? list_read(rdp(pcm + game::kPC_LockRequesters), k, 16) : 0;
		for (int i = 0; i < n && nk < 32; ++i)
			if (!in_array(keys, nk, k[i]))
				keys[nk++] = k[i];
	}
	// tours that left the lock lists: their flag back
	for (int i = 0; i < g_ai_tours_n;)
	{
		if (in_array(keys, nk, g_ai_tours[i].e))
		{
			++i;
			continue;
		}
		const uintptr_t m = members_of(g_ai_tours[i].e);
		if (m && ai_is(g_ai_tours[i].e, game::kClsTriggerActionCamera) && rd32(m + game::kTAC_Skipable, 0) == 1 && wr<int32_t>(m + game::kTAC_Skipable, 0))
			++g_ai_tours_restored;
		g_ai_tours[i] = g_ai_tours[--g_ai_tours_n];
		g_ai_tour_now[0] = 0;
	}
	for (int i = 0; i < nk; ++i)
	{
		const uintptr_t e = keys[i];
		if (!ai_is(e, game::kClsTriggerActionCamera))
			continue;
		const uintptr_t m = members_of(e);
		bool mine = false;
		for (int k = 0; k < g_ai_tours_n && !mine; ++k)
			mine = g_ai_tours[k].e == e;
		if (mine || !m || rd32(m + game::kTAC_Skipable, 1) != 0 || g_ai_tours_n >= 16)
			continue;
		if (!wr<int32_t>(m + game::kTAC_Skipable, 1))
			continue;
		g_ai_tours[g_ai_tours_n++] = { e };
		++g_ai_tours_set;
		char cam[64] = "";
		if (!rd_cstr(rdp(rdp(m + game::kTAC_Camera) + game::kEntName), cam, sizeof(cam)) || !cam[0])
			ai_name(e, cam, sizeof(cam));
		snprintf(g_ai_tour_now, sizeof(g_ai_tour_now), "%s", cam);
		snprintf(g_ai_tour_msg, sizeof(g_ai_tour_msg), "Scene: %s (unskippable, now skippable).", cam);
		wlog(lvl::info, "Camera scenes: %s was unskippable; skippable now (TriggerActionCamera 0x%08X +0x2C).", cam, (unsigned)e);
	}
}

// ---------------------------------------------------------------- weapon durability ("never breaks"), dummies' health
static void ai_weapon_keep_present(const Status &s)
{
	if (!g_have.ai_weapon_keep || !g_have.ai_weapon_allow || !g_ai_level_ok)
		return;
	for (int i = 0; i < 2; ++i)
	{
		if (!s.hero[i].found || !s.hero[i].human)
			continue;
		const uintptr_t w = rdp(members_of(s.hero[i].entity) + game::kCR_Weapon);
		const uintptr_t wm = w && ai_is(w, game::kClsWeaponBase) ? members_of(w) : 0;
		float d = 1.0f;
		if (wm && rd(wm + game::kWB_Durability, d) && d < 1.0f)
			wr<float>(wm + game::kWB_Durability, 1.0f);
	}
}
static void ai_refill_present(const uintptr_t *ents, int n)
{
	if (!g_have.ai_pr_full)
		return;
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t m = members_of(ents[i]);
		const float mx = m ? max_health_of(m) : 0.0f;
		float h = 0.0f;
		if (m && mx > 0.0f && rd(m + game::kCR_Health, h) && h > 0.0f && h < mx)
			wr<float>(m + game::kCR_Health, mx);
	}
}

// ---------------------------------------------------------------- probes PA1..PA7 (read-only; files in watchmen_menu_reports\probes)
static const char *const kAipName[AIP_COUNT] = { "npc", "anim_tree", "swap", "hits", "scene", "speed", "weapons" };
const char *const kAipLabel[AIP_COUNT] = {
	"ai_npc: every active character's AI / behaviour / animation fields, twice a second for 20 s (use with practice or dance)",
	"ai_anim_tree: the animation class tree of the nearest enemy and of your hero (state names and ids; one snapshot)",
	"ai_swap: player controls, heroes and camera, twice a second for 10 s (again after each swap step while ticked)",
	"ai_hits: every hit for 60 s with the victim's animation state, the attacker's special action and the log sinks",
	"ai_scene: the camera scenes that lock you (4 times a second while locked, 60 s; try the skip button)",
	"ai_speed: your hero's speed every frame for 5 s (run straight with hero speed on)",
	"ai_weapons: every character's weapon and its members (one snapshot; after taking or dropping a weapon)" };
const bool kAipButton[AIP_COUNT] = { false, true, false, false, false, false, true };
bool g_aip_want[AIP_COUNT], g_aip_run[AIP_COUNT];
probe::File g_aip_file[AIP_COUNT];
static ULONGLONG g_aip_end[AIP_COUNT], g_aip_next[AIP_COUNT];
static LONG g_aip_hits_r = 0;
static float g_aip_speed_last[3];
static bool g_aip_speed_have = false;
static uint32_t g_aip_logic_last[2][3];
static bool g_aip_scene_locked = false;
static int g_aip_swap_seen = 0;

static void aip_finish(int i, const char *why)
{
	if (!g_aip_run[i])
		return;
	g_aip_run[i] = false;
	g_aip_want[i] = false;
	if (i == AIP_HITS)
		InterlockedExchange(&g_ai_pa4_live, 0);
	const int n = g_aip_file[i].lines;
	probe::close(g_aip_file[i]);
	wlog(lvl::info, "Probe ai_%s: wrote %s (%d lines)%s%s%s.", kAipName[i], g_aip_file[i].last8, n, why ? " (" : "", why ? why : "", why ? ")" : "");
}
static void aip_start(int i, const Status &s)
{
	char err[400] = "", hdr[1000], first[200], tbuf[40], dhl[300] = "";
	if (i == AIP_HITS)
	{
		// 0.2.0-preview6 review fix: the hit records come from the DecreaseHealth exit hook (the session stats hook, it only reads),
		// which otherwise exists only with 'Count session stats' / damage numbers: installed here the same way the overlays do
		bool now_installed = false;
		if (!g_stats_hook && !g_stats_install_tried)
		{
			g_stats_install_tried = true;
			if (g_feat_stats_ok && stats_hook_install())
			{
				stats_reset();
				now_installed = true;
			}
			if (!g_stats_hook)
				g_stats_install_tried = false; // build 8 (review B4)
		}
		snprintf(dhl, sizeof(dhl), "\r\n# DecreaseHealth exit hook 0x696203 (the hit records): %s%s", g_stats_hook ? "installed" : "NOT installed, so no 'hit' lines: ",
			g_stats_hook ? (now_installed ? " (by this probe)" : "") : g_stats_msg);
		if (!g_stats_hook)
			wlog(lvl::warn, "Probe ai_hits: the DecreaseHealth exit hook is not installed (%s); the file gets no hit records.", g_stats_msg);
	}
	SYSTEMTIME t;
	GetLocalTime(&t);
	snprintf(tbuf, sizeof(tbuf), "%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	ai::probe_first_line(first, sizeof(first), WM_VERSION, kAipName[i], tbuf, fr, s.scene_id);
	snprintf(hdr, sizeof(hdr), "%s\r\n# read only: game memory is only read (no engine call, no write). %s\r\n# floats %%.3f; pointers hex; -1 / nan = not readable.%s",
		first, kAipLabel[i], dhl);
	char name[48];
	snprintf(name, sizeof(name), "ai_%s", kAipName[i]);
	static const int budget[AIP_COUNT] = { 8000, 3000, 4000, 8000, 6000, 1200, 2000 };
	if (!probe::open(g_aip_file[i], g_addon_module, name, budget[i], hdr, err, sizeof(err)))
	{
		g_aip_want[i] = false;
		wlog(lvl::warn, "Probe ai_%s: not started (%s).", kAipName[i], err);
		return;
	}
	g_aip_run[i] = true;
	const ULONGLONG now = GetTickCount64();
	static const unsigned dur[AIP_COUNT] = { 20000, 0, 10000, 60000, 60000, 5000, 0 };
	g_aip_end[i] = now + dur[i];
	g_aip_next[i] = 0;
	if (i == AIP_HITS)
	{
		g_aip_hits_r = InterlockedCompareExchange(&g_ai_hits_w, 0, 0);
		memset(g_aip_logic_last, 0xFF, sizeof(g_aip_logic_last));
		InterlockedExchange(&g_ai_pa4_live, 1);
	}
	if (i == AIP_SPEED)
		g_aip_speed_have = false;
	if (i == AIP_SCENE)
		g_aip_scene_locked = false;
	wlog(lvl::info, "Probe ai_%s: started.", kAipName[i]);
}

// PA1 ai_npc: one sample of every active character (at most 48)
static void aip_npc_sample(probe::File &f)
{
	uintptr_t act[512];
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	const int n = clm ? list_read(rdp(clm + game::kCL_ActiveList), act, 512) : 0;
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	probe::line(f, "sample frame %u, %d active characters", (unsigned)fr, n);
	EnterCriticalSection(&g_ai_lock);
	AiTr tr[64];
	const int trn = g_ai.trn;
	memcpy(tr, g_ai.tr, sizeof(AiTr) * (size_t)trn);
	LeaveCriticalSection(&g_ai_lock);
	for (int k = 0; k < n && k < 48; ++k)
	{
		const uintptr_t e = act[k];
		const uintptr_t m = members_of(e);
		if (!m || !derives_from(e, game::kClassCharacterRoot))
			continue;
		float p[3] = { NAN, NAN, NAN };
		ai_pos(e, p);
		int ti = -1;
		for (int j = 0; j < trn; ++j)
			if (tr[j].e == e)
				ti = j;
		probe::line(f, " char 0x%08X type %d health %.3f max %.3f minh %.3f inv %d dmgstate %d mind %d phys %d pos %.3f %.3f %.3f tracked %d dancing %d",
			(unsigned)e, rd32(m + game::kCR_CharacterType, -1), rdf(m + game::kCR_Health), max_health_of(m), rdf(m + game::kCR_MinHealth),
			rd32(m + game::kCR_Invulnerable, -1), rd32(m + game::kCR_DamageState, -1), rd32(m + game::kCR_StateOfMind, -1), ai_phys(m), p[0], p[1], p[2],
			ti >= 0 ? 1 : 0, ti >= 0 && tr[ti].dancing ? 1 : 0);
		const uintptr_t hd = ai_handler(m), hm = members_of(hd);
		const uintptr_t ar = hm ? rdp(hm + game::kBH_ActiveRoot) : 0, arm = members_of(ar);
		const uintptr_t fh = arm ? rdp(arm + game::kEnemy_Forced) : 0, fd = fh ? rdp(fh + 4) : 0;
		probe::line(f, "  handler 0x%08X class %d active root 0x%08X class %d _istate %d forced 0x%08X: %d %.3f %d %d", (unsigned)hd, ai_class_id(hd),
			(unsigned)ar, ai_class_id(ar), arm ? rd32(arm + game::kEnemy_IState, -1) : -1, (unsigned)fd, fd ? rd32(fd, -1) : -1, fd ? rdf(fd + 4) : NAN,
			fd ? rd32(fd + 8, -1) : -1, fd ? rd32(fd + 12, -1) : -1);
		const uintptr_t bl = hm ? rdp(hm + game::kBH_EntityList) : 0;
		const int nb = list_count(bl);
		for (int b = 0; b < nb && b < 4; ++b)
		{
			const uintptr_t be = list_at(bl, b);
			uint8_t raw[8] = {};
			const bool ok = be && rd(be + 0x40, raw);
			probe::line(f, "  behaviour[%d/%d] 0x%08X class %d +0x0C 0x%08X +0x40..47 %s %02X %02X %02X %02X %02X %02X %02X %02X", b, nb, (unsigned)be,
				ai_class_id(be), (unsigned)(be ? rd32(be + 0x0C, -1) : -1), ok ? "" : "(unreadable)", raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], raw[6], raw[7]);
		}
		const uintptr_t acm = ai_acm(m);
		OvAnim an;
		ov_anim(m, an);
		probe::line(f, "  anim ctrl +0x08 %.3f +0x10C %.3f +0x70 %.3f +0x60 0x%08X +0x108 %d state %d '%s' pos %.3f weight %.3f", acm ? rdf(acm + game::kACW_SpeedFactor) : NAN,
			acm ? rdf(acm + game::kACW_CharSpeed) : NAN, acm ? rdf(acm + game::kACW_SpeedNow) : NAN, (unsigned)(acm ? rdp(acm + game::kACW_SlaveOf) : 0),
			acm ? rd32(acm + game::kACW_ClassId, -1) : -1, an.id, an.name, an.pos, an.weight);
	}
}
// PA2 ai_anim_tree: the class entity, its named-state list and a depth-first walk of its logical children
static void aip_tree_of(probe::File &f, const char *who, uintptr_t e)
{
	const uintptr_t m = members_of(e);
	const uintptr_t acm = ai_acm(m);
	const uintptr_t cls = acm ? rdp(acm + game::kACW_Class) : 0, cm = members_of(cls);
	char nm[96] = "";
	ai_name(cls, nm, sizeof(nm));
	probe::line(f, "%s 0x%08X: animation ctrl class id %d, class entity 0x%08X '%s' script class %d fragment 0x%08X system %d id %d speed %.3f default 0x%08X",
		who, (unsigned)e, acm ? rd32(acm + game::kACW_ClassId, -1) : -1, (unsigned)cls, nm, ai_class_id(cls), (unsigned)(cls ? rd32(cls + game::kEnt_FragmentId, -1) : -1),
		cm ? rd32(cm + game::kACl_SystemType, -1) : -1, cm ? rd32(cm + game::kACl_ClassId, -1) : -1, cm ? rdf(cm + game::kACl_Speed) : NAN,
		(unsigned)(cm ? rdp(cm + game::kACl_Default) : 0));
	const uintptr_t L = cm ? rdp(cm + game::kACl_Named) : 0;
	const int n = list_count(L);
	probe::line(f, " named states: %d", n);
	for (int i = 0; i < n && i < 400; ++i)
	{
		const uintptr_t st = list_at(L, i);
		ai_name(st, nm, sizeof(nm));
		probe::line(f, "  named[%d] 0x%08X '%s' fragment 0x%08X class %d state id %d", i, (unsigned)st, nm, (unsigned)(st ? rd32(st + game::kEnt_FragmentId, -1) : -1),
			ai_class_id(st), st ? rd32(members_of(st) + game::kAS_StateId, -1) : -1);
	}
	// logical children (+0x4C first child, +0x50 next sibling), depth <= 8, <= 800 nodes
	uintptr_t stack[16];
	int depth[16];
	int sp = 0, nodes = 0;
	const uintptr_t first = cls ? rdp(cls + game::kNode_FirstChild) : 0;
	if (first)
		stack[sp] = first, depth[sp] = 1, ++sp;
	while (sp > 0 && nodes < 800)
	{
		--sp;
		const uintptr_t nd = stack[sp];
		const int d = depth[sp];
		if (!nd || !range_ok(nd, 0x58, false))
			continue;
		++nodes;
		const int32_t cid = ai_class_id(nd);
		ai_name(nd, nm, sizeof(nm));
		const int32_t sid = (cid == game::kClsAnimationState || cid == 415) ? rd32(members_of(nd) + game::kAS_StateId, -1) : -9999;
		if (sid != -9999)
			probe::line(f, "  %*s0x%08X class %d '%s' fragment 0x%08X state id %d", d, "", (unsigned)nd, cid, nm, (unsigned)rd32(nd + game::kEnt_FragmentId, -1), sid);
		else
			probe::line(f, "  %*s0x%08X class %d '%s' fragment 0x%08X", d, "", (unsigned)nd, cid, nm, (unsigned)rd32(nd + game::kEnt_FragmentId, -1));
		const uintptr_t sib = rdp(nd + game::kNode_NextSibling), ch = rdp(nd + game::kNode_FirstChild);
		if (sib && sp < 16)
			stack[sp] = sib, depth[sp] = d, ++sp;
		if (ch && d < 8 && sp < 16)
			stack[sp] = ch, depth[sp] = d + 1, ++sp;
	}
	probe::line(f, " tree walk: %d node(s)%s", nodes, nodes >= 800 ? " (stopped at 800)" : "");
}
static void aip_tree(probe::File &f, const Status &s)
{
	int hi = active_hero_index(s);
	const uintptr_t hero = hi >= 0 ? s.hero[hi].entity : 0;
	float hp[3] = { 0, 0, 0 };
	const bool hp_ok = hero && ai_pos(hero, hp);
	uintptr_t act[512];
	const int n = s.clm ? list_read(rdp(s.clm + game::kCL_ActiveList), act, 512) : 0;
	uintptr_t best = 0;
	float bd = 1e9f;
	for (int i = 0; i < n; ++i)
	{
		RCache c;
		c.n = 0;
		uintptr_t m = 0;
		float p[3];
		if (!hk_eligible(c, act[i], m) || !ai_pos(act[i], p))
			continue;
		const float d = hp_ok ? ai_dist(p, hp) : 0.0f;
		if (d < bd)
			bd = d, best = act[i];
	}
	if (best)
		aip_tree_of(f, "nearest enemy", best);
	else
		probe::line(f, "nearest enemy: none in the active list");
	if (hero)
		aip_tree_of(f, "your hero", hero);
	else
		probe::line(f, "your hero: not found");
}
// PA3 ai_swap
static void aip_swap_sample(probe::File &f, const Status &s)
{
	const uintptr_t pm = player_manager(), pmm = members_of(pm);
	const uintptr_t pml = pmm ? rdp(pmm + game::kPM_PlayerCtrls) : 0;
	const uintptr_t pjm = members_of(rdp(game::kProjectLib));
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	probe::line(f, "sample frame %u: PlayerManager 0x%08X +0x10 %d +0x14 %d ctrls %d; game mode +0xAC %d +0xB0 %d; MasterRA camera 0x%08X; swapped %d step %d",
		(unsigned)fr, (unsigned)pm, pmm ? rd32(pmm + game::kPM_PvpInSingle, -1) : -1, pmm ? rd32(pmm + game::kPM_PvpBegun, -1) : -1, list_count(pml),
		pjm ? rd32(pjm + game::kPL_GameMode, -1) : -1, pjm ? rd32(pjm + game::kPL_OverrideGameMode, -1) : -1, (unsigned)rdp(rdp(game::kMasterRA) + game::kMR_Camera),
		(int)g_ai_swapped, g_ai.swap.step);
	for (int i = 0; i < list_count(pml) && i < 4; ++i)
	{
		const uintptr_t pc = list_at(pml, i), pcm = members_of(pc);
		probe::line(f, " ctrl[%d] 0x%08X char 0x%08X input %d playable %d camctrl 0x%08X playerid %d singlecam 0x%08X singlehud 0x%08X hud 0x%08X locks %d", i,
			(unsigned)pc, (unsigned)(pcm ? rdp(pcm + game::kPC_Character) : 0), pcm ? rd32(pcm + game::kPC_InputId, -1) : -1, pcm ? rd32(pcm + game::kPC_Playable, -1) : -1,
			(unsigned)(pcm ? rdp(pcm + game::kPC_CameraCtrl) : 0), pcm ? rd32(pcm + game::kPC_PlayerId, -1) : -1, (unsigned)(pcm ? rdp(pcm + game::kPC_SingleCam) : 0),
			(unsigned)(pcm ? rdp(pcm + game::kPC_SingleHud) : 0), (unsigned)(pcm ? rdp(pcm + game::kPC_PlayerHud) : 0),
			pcm ? list_count(rdp(pcm + game::kPC_LockRequesters)) : -1);
	}
	for (int h = 0; h < 2; ++h)
	{
		const Hero &x = s.hero[h];
		const uintptr_t m = members_of(x.entity);
		const uintptr_t ar = m ? ai_active_root(m) : 0;
		probe::line(f, " %s 0x%08X +0x88 0x%08X active root 0x%08X class %d human %d partner(IsAIPartner) %d phys %d health %.3f pos %.3f %.3f %.3f", h == 0 ? "Rorschach" : "Nite Owl",
			(unsigned)x.entity, (unsigned)(m ? rdp(m + game::kCR_PlayerCtrl) : 0), (unsigned)ar, ai_class_id(ar), (int)x.human, (int)x.partner, x.phys_state, x.health,
			x.pos[0], x.pos[1], x.pos[2]);
	}
}
// PA4 ai_hits
static void aip_hits_present(probe::File &f, const Status &s)
{
	const LONG w = InterlockedCompareExchange(&g_ai_hits_w, 0, 0);
	if (w - g_aip_hits_r > 64)
	{
		probe::line(f, "(%ld hit records lost: more than 64 between two frames)", (long)(w - g_aip_hits_r - 64));
		g_aip_hits_r = w - 64;
	}
	static const char *const who[4] = { "none", "human", "partner", "other" };
	for (; g_aip_hits_r < w; ++g_aip_hits_r)
	{
		const AiHit h = g_ai_hits[g_aip_hits_r & 63];
		const uintptr_t vm = members_of(h.victim);
		probe::line(f, "hit frame %u victim 0x%08X (%s) inflictor 0x%08X (%s) %.3f -> %.3f ko %d real %d attack id %d victim state at hit %d now %d%s%s attacker special %d unique attack %d",
			(unsigned)h.frame, (unsigned)h.victim, who[h.who_v & 3], (unsigned)h.inflictor, who[h.who_i & 3], h.before, h.after, (int)h.ko, (int)h.real, h.aid, h.victim_state,
			vm ? ai_state_id(vm) : -1, ai::counter_victim_state(h.victim_state) ? " COUNTER_VICTIM" : "", ai::finish_victim_state(h.victim_state) ? " FINISH_VICTIM" : "",
			h.att_special, h.att_uattack);
	}
	// per frame: each hero's logic +0xA0 / +0x20 / +0x94 when they change
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	for (int i = 0; i < 2; ++i)
	{
		const uintptr_t lm = members_of(rdp(members_of(s.hero[i].entity) + game::kCR_Logic));
		const uint32_t v[3] = { (uint32_t)(lm ? rd32(lm + game::kCRL_LastSpecial, -1) : -1), (uint32_t)(lm ? rd32(lm + game::kCRL_UniqueAttack, -1) : -1),
			(uint32_t)(lm ? rdp(lm + game::kCRL_Combo) : 0) };
		if (memcmp(v, g_aip_logic_last[i], sizeof(v)))
		{
			memcpy(g_aip_logic_last[i], v, sizeof(v));
			probe::line(f, "frame %u %s logic: last special action %d unique attack %d combo string 0x%08X", (unsigned)fr, i == 0 ? "Rorschach" : "Nite Owl", (int)v[0], (int)v[1],
				(unsigned)v[2]);
		}
	}
}
static void aip_hits_header(probe::File &f)
{
	const uintptr_t sl = rdp(members_of(rdp(game::kSessionLogLib)) + 0);
	const uintptr_t ach = g_ai_ach_self, am = members_of(ach);
	probe::line(f, "SessionLogCtrl 0x%08X (+0x00 _ifile %d); AchievementPart2Ctrl 0x%08X (seen by the throw sink) +0x20 %d +0x28 %d +0x54 %d; sinks %s, sink calls %ld",
		(unsigned)sl, sl ? rd32(members_of(sl), -1) : -1, (unsigned)ach, am ? rd32(am + game::kAch_Bagged, -1) : -1, am ? rd32(am + game::kAch_Defeated, -1) : -1,
		am ? rd32(am + game::kAch_Hits, -1) : -1, g_ai_sinks ? "installed" : "not installed", (long)g_hk_ai_sink_calls);
}
// PA5 ai_scene
static void aip_scene_sample(probe::File &f, const Status &s)
{
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	const int hi = active_hero_index(s);
	const uintptr_t pcm = hi >= 0 ? members_of(rdp(members_of(s.hero[hi].entity) + game::kCR_PlayerCtrl)) : 0;
	uintptr_t k[16];
	const int n = pcm ? list_read(rdp(pcm + game::kPC_LockRequesters), k, 16) : 0;
	if (n == 0)
	{
		if (g_aip_scene_locked)
			probe::line(f, "frame %u: unlocked", (unsigned)fr);
		g_aip_scene_locked = false;
		return;
	}
	g_aip_scene_locked = true;
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t e = k[i], m = members_of(e);
		char nm[64] = "", cam[64] = "";
		ai_name(e, nm, sizeof(nm));
		if (m)
			rd_cstr(rdp(rdp(m + game::kTAC_Camera) + game::kEntName), cam, sizeof(cam));
		bool mine = false;
		for (int t = 0; t < g_ai_tours_n; ++t)
			mine |= g_ai_tours[t].e == e;
		const bool tour = ai_is(e, game::kClsTriggerActionCamera);
		probe::line(f, "frame %u lock key 0x%08X '%s' class %d tour %d skipable %d unskippable time %.3f camera '%s' set by the add-on %d", (unsigned)fr, (unsigned)e, nm,
			ai_class_id(e), (int)tour, tour && m ? rd32(m + game::kTAC_Skipable, -1) : -1, tour && m ? rdf(m + game::kTAC_UnskipTime) : NAN, cam, (int)mine);
		uint32_t raw[28];
		if (m && rd(m, raw))
		{
			char b[400];
			size_t len = 0;
			for (int j = 0; j < 28 && len + 10 < sizeof(b); ++j)
				len += (size_t)snprintf(b + len, sizeof(b) - len, "%08X ", raw[j]);
			probe::line(f, "  members +0x00..+0x6C: %s", b);
		}
	}
}
// PA6 ai_speed
static void aip_speed_sample(probe::File &f, const Status &s)
{
	const int hi = active_hero_index(s);
	if (hi < 0)
		return;
	const Hero &h = s.hero[hi];
	const uintptr_t m = members_of(h.entity), acm = ai_acm(m);
	const float rdt = rdf(game::kRealDt, 0.0f), gdt = rdf(game::kGameDt, 0.0f);
	float sp_r = NAN, sp_g = NAN;
	if (g_aip_speed_have && h.pos_ok)
	{
		const float dx = h.pos[0] - g_aip_speed_last[0], dz = h.pos[2] - g_aip_speed_last[2];
		const float d = sqrtf(dx * dx + dz * dz);
		sp_r = rdt > 0.0f ? d / rdt : NAN;
		sp_g = gdt > 0.0f ? d / gdt : NAN;
	}
	memcpy(g_aip_speed_last, h.pos, 12);
	g_aip_speed_have = h.pos_ok;
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	probe::line(f, "frame %u pos %.3f %.3f %.3f speed %.3f m/s (real dt %.4f) %.3f m/s (game dt %.4f) move speed %.3f anim +0x08 %.3f +0x10C %.3f +0x70 %.3f state %d phys %d rage %d",
		(unsigned)fr, h.pos[0], h.pos[1], h.pos[2], sp_r, rdt, sp_g, gdt, rdf(m + game::kCR_MoveSpeed), acm ? rdf(acm + game::kACW_SpeedFactor) : NAN,
		acm ? rdf(acm + game::kACW_CharSpeed) : NAN, acm ? rdf(acm + game::kACW_SpeedNow) : NAN, ai_state_id(m), h.phys_state, s.clm ? rd32(s.clm + 0x30, -1) : -1);
}
// PA7 ai_weapons
static void aip_weapons(probe::File &f, const Status &s)
{
	uintptr_t act[512];
	const int n = s.clm ? list_read(rdp(s.clm + game::kCL_ActiveList), act, 512) : 0;
	for (int i = 0; i < n && i < 96; ++i)
	{
		const uintptr_t e = act[i], m = members_of(e);
		if (!m || !derives_from(e, game::kClassCharacterRoot))
			continue;
		const uintptr_t w = rdp(m + game::kCR_Weapon);
		char wn[64] = "";
		if (w)
			ai_name(w, wn, sizeof(wn));
		probe::line(f, "char 0x%08X type %d weapon 0x%08X '%s' class %d next weapon 0x%08X weapon type %d attach bone 0x%08X", (unsigned)e, rd32(m + game::kCR_CharacterType, -1),
			(unsigned)w, wn, ai_class_id(w), (unsigned)rdp(m + game::kCR_NextWeapon), rd32(m + game::kCR_WeaponType, -1), (unsigned)rdp(m + game::kCR_WeaponBone));
		uint32_t raw[14];
		if (w && rd(members_of(w), raw))
			probe::line(f, "  weapon members +0x00..+0x34: %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X (durability %.3f owned %d)", raw[0], raw[1],
				raw[2], raw[3], raw[4], raw[5], raw[6], raw[7], raw[8], raw[9], raw[10], raw[11], raw[12], raw[13], rdf(members_of(w) + game::kWB_Durability),
				rd32(members_of(w) + game::kWB_Owned, -1));
	}
}

static void aip_present(const Status &s)
{
	const ULONGLONG now = GetTickCount64();
	for (int i = 0; i < AIP_COUNT; ++i)
	{
		if (g_aip_want[i] && !g_aip_run[i])
		{
			aip_start(i, s);
			if (!g_aip_run[i])
				continue;
			if (i == AIP_TREE)
			{
				aip_tree(g_aip_file[i], s);
				aip_finish(i, nullptr);
			}
			else if (i == AIP_WEAPONS)
			{
				aip_weapons(g_aip_file[i], s);
				aip_finish(i, nullptr);
			}
			else if (i == AIP_HITS)
				aip_hits_header(g_aip_file[i]);
		}
		else if (!g_aip_want[i] && g_aip_run[i])
			aip_finish(i, "switched off");
	}
	if (g_aip_run[AIP_NPC] && now >= g_aip_next[AIP_NPC])
	{
		g_aip_next[AIP_NPC] = now + 500;
		aip_npc_sample(g_aip_file[AIP_NPC]);
	}
	if (g_aip_run[AIP_SWAP])
	{
		const int seen = g_ai.swap.step * 16 + (g_ai_swapped ? 1 : 0);
		if (seen != g_aip_swap_seen)
			g_aip_swap_seen = seen, g_aip_end[AIP_SWAP] = now + 10000; // each swap step: 10 s more
		if (now >= g_aip_next[AIP_SWAP])
		{
			g_aip_next[AIP_SWAP] = now + 500;
			aip_swap_sample(g_aip_file[AIP_SWAP], s);
		}
	}
	if (g_aip_run[AIP_HITS])
		aip_hits_present(g_aip_file[AIP_HITS], s);
	if (g_aip_run[AIP_SCENE] && now >= g_aip_next[AIP_SCENE])
	{
		g_aip_next[AIP_SCENE] = now + 250;
		aip_scene_sample(g_aip_file[AIP_SCENE], s);
	}
	if (g_aip_run[AIP_SPEED])
		aip_speed_sample(g_aip_file[AIP_SPEED], s);
	for (int i = 0; i < AIP_COUNT; ++i)
		if (g_aip_run[i] && ((g_aip_end[i] && now >= g_aip_end[i]) || (g_aip_file[i].budget && g_aip_file[i].lines >= g_aip_file[i].budget)))
			aip_finish(i, now >= g_aip_end[i] ? nullptr : "line budget used up");
}
static void aip_all_off(const char *why)
{
	for (int i = 0; i < AIP_COUNT; ++i)
	{
		g_aip_want[i] = false;
		aip_finish(i, why);
	}
}

// ---------------------------------------------------------------- the requests ('present')
// nearest eligible enemy within range that carries a weapon
static uintptr_t ai_weapon_victim(const Status &s, uintptr_t hero, float &dist)
{
	float hp[3];
	dist = 1e9f;
	if (!ai_pos(hero, hp))
		return 0;
	uintptr_t act[512], best = 0;
	const int n = s.clm ? list_read(rdp(s.clm + game::kCL_ActiveList), act, 512) : 0;
	for (int i = 0; i < n; ++i)
	{
		RCache c;
		c.n = 0;
		uintptr_t m = 0;
		float p[3];
		if (!hk_eligible(c, act[i], m) || !(rdf(m + game::kCR_Health, 0.0f) > 0.0f) || !rdp(m + game::kCR_Weapon) || ai_slave(m) || !ai_pos(act[i], p))
			continue;
		const float d = ai_dist(p, hp);
		if (d <= ai::kTakeRange && d < dist)
			dist = d, best = act[i];
	}
	return best;
}

// internal: the swap back that Switch everything off asked for (the Allow box is ignored; a refusal is returned, not logged)
static const char *ai_request_swap(const Status &s, bool internal = false)
{
	if (!internal && !g_want.ai_swap_allow)
		return ai_refuse(g_ai_swap_msg, sizeof(g_ai_swap_msg), g_ai_swap_level, "Swap", "tick 'Allow swapping heroes (experimental)' first"), "";
	ai::SwapIn in = {};
	in.game_mode = s.game_mode;
	in.loading = s.loading;
	in.level_ok = g_ai_level_ok && !ai_menu_open(s);
	in.photo = cam_photo_active();
	const uintptr_t pm = player_manager(), pmm = members_of(pm);
	in.pvp = pmm ? rd32(pmm + game::kPM_PvpBegun, 1) : 1;
	in.both_found = s.hero[0].found && s.hero[1].found;
	in.busy = g_ai_swap_busy;
	for (int i = 0; i < 2; ++i)
	{
		in.health[i] = s.hero[i].health;
		in.phys[i] = s.hero[i].phys_state;
		in.locked[i] = s.hero[i].found && player_locked(s.hero[i].entity);
		in.slave[i] = ai_slave(members_of(s.hero[i].entity));
	}
	in.dist = (s.hero[0].pos_ok && s.hero[1].pos_ok) ? ai_dist(s.hero[0].pos, s.hero[1].pos) : -1.0f;
	// the locked test of the swap needs the human's controller; an AI hero has none: its 'locked' is false by construction
	const char *why = ai::swap_refusal(in);
	char hw[300];
	if (!why && !pm)
		why = "the player manager was not found";
	if (!why && !ai_hook_ready(hw, sizeof(hw)))
		why = hw;
	const int hi = active_hero_index(s);
	if (!why && hi < 0)
		why = "no human-controlled hero found";
	if (why && internal)
	{
		snprintf(g_ai_swap_back_why, sizeof(g_ai_swap_back_why), "%s", why);
		return g_ai_swap_back_why;
	}
	if (why)
		return ai_refuse(g_ai_swap_msg, sizeof(g_ai_swap_msg), g_ai_swap_level, "Swap", why), "refused (see the log)";
	if (!g_ai_swapped)
		g_ai_swap_mode_type = s.hero[hi].type; // the game mode's own hero, bound by the game
	EnterCriticalSection(&g_ai_lock);
	AiSwap &w = g_ai.swap;
	w = AiSwap();
	w.pm = pm;
	w.new_hero = s.hero[1 - hi].entity;
	w.old_hero = s.hero[hi].entity;
	w.new_type = s.hero[1 - hi].type;
	w.idx = ai::ctrl_index_for_type(w.new_type);
	w.orig_hero = s.hero[hi].entity;
	w.orig_other = s.hero[1 - hi].entity;
	w.orig_type = s.hero[hi].type;
	w.orig_idx = ai::ctrl_index_for_type(w.orig_type);
	w.back = g_ai_swapped;
	w.step = (w.idx >= 0 && w.orig_idx >= 0) ? 1 : 0;
	w.t0 = GetTickCount64();
	LeaveCriticalSection(&g_ai_lock);
	if (w.step == 0)
		return ai_refuse(g_ai_swap_msg, sizeof(g_ai_swap_msg), g_ai_swap_level, "Swap", "the heroes' character types are not 0 / 1"),
			"the heroes' character types are not 0 / 1";
	g_ai_swap_busy = true;
	ai_protect(true);
	snprintf(g_ai_swap_msg, sizeof(g_ai_swap_msg), "Swapping to %s (after the next update)...", ai::hero_name(s.hero[1 - hi].type));
	g_ai_swap_level = 0;
	return nullptr;
}

// 0.2.0-preview26 (TODO 1r): the weapons this level can make: every living enemy's character def names a one-hand and a two-hand weapon
// collection; their members (WeaponBase templates) are what command_set_weapon clones. Read only, once a second while the box is on.
struct AiWcat { uintptr_t coll, tmpl; int32_t model; int type; char name[48]; };
static AiWcat g_ai_wcat[kAiWcatMax];
int g_ai_wcat_n = 0, g_ai_wsel = 0;
char g_ai_wcat_label[kAiWcatMax][72];
volatile LONG g_ai_btn_spawn = 0;
static ULONGLONG g_ai_wcat_at = 0;
static void ai_wcat_refresh(const Status &s, ULONGLONG now)
{
	if (now < g_ai_wcat_at)
		return;
	g_ai_wcat_at = now + 1000;
	char keep[48];
	snprintf(keep, sizeof(keep), "%s", g_ai_wsel >= 0 && g_ai_wsel < g_ai_wcat_n ? g_ai_wcat[g_ai_wsel].name : "");
	int n = 0;
	uintptr_t act[512];
	const int na = s.clm && g_ai_level_ok ? list_read(rdp(s.clm + game::kCL_ActiveList), act, 512) : 0;
	for (int i = 0; i < na && n < kAiWcatMax; ++i)
	{
		RCache c;
		c.n = 0;
		uintptr_t m = 0;
		if (!hk_eligible(c, act[i], m) || !(rdf(m + game::kCR_Health, 0.0f) > 0.0f))
			continue;
		const uintptr_t def = members_of(rdp(m + game::kCR_Def));
		for (int t = 0; def && t < 2 && n < kAiWcatMax; ++t)
		{
			const uintptr_t coll = rdp(def + (t ? game::kDef_WeaponTwoHands : game::kDef_WeaponOneHand)), cm = members_of(coll);
			uintptr_t mem[32];
			const int k = cm ? list_read(rdp(cm), mem, 32) : 0;
			for (int j = 0; j < k && n < kAiWcatMax; ++j)
			{
				if (!ai_is(mem[j], game::kClsWeaponBase))
					continue;
				bool dup = false;
				for (int q = 0; q < n; ++q)
					dup |= g_ai_wcat[q].tmpl == mem[j];
				if (dup)
					continue;
				AiWcat &e = g_ai_wcat[n++];
				e.coll = coll, e.tmpl = mem[j], e.type = t, e.model = rd32(members_of(mem[j]) + game::kWB_ModelId, 0);
				ai_name(mem[j], e.name, sizeof(e.name));
				snprintf(g_ai_wcat_label[n - 1], sizeof(g_ai_wcat_label[0]), "%s (%s)", e.name, t ? "two hands" : "one hand");
			}
		}
	}
	g_ai_wcat_n = n;
	g_ai_wsel = 0;
	for (int q = 0; q < n; ++q)
		if (keep[0] && !strcmp(g_ai_wcat[q].name, keep))
			g_ai_wsel = q;
}
// the carrier: the nearest living enemy whose def has that collection, unarmed ones first
static uintptr_t ai_spawn_carrier(const Status &s, uintptr_t hero, const AiWcat &wc)
{
	float hp[3];
	if (!ai_pos(hero, hp))
		return 0;
	uintptr_t act[512], best = 0;
	float bd = 1e18f;
	const int n = s.clm ? list_read(rdp(s.clm + game::kCL_ActiveList), act, 512) : 0;
	for (int i = 0; i < n; ++i)
	{
		RCache c;
		c.n = 0;
		uintptr_t m = 0;
		float p[3];
		if (!hk_eligible(c, act[i], m) || !(rdf(m + game::kCR_Health, 0.0f) > 0.0f) || ai_slave(m) || !ai_pos(act[i], p))
			continue;
		const uintptr_t def = members_of(rdp(m + game::kCR_Def));
		if (!def || rdp(def + (wc.type ? game::kDef_WeaponTwoHands : game::kDef_WeaponOneHand)) != wc.coll)
			continue;
		const float d = ai_dist(p, hp) + (rdp(m + game::kCR_Weapon) ? 1e9f : 0.0f);
		if (d < bd)
			bd = d, best = act[i];
	}
	return best;
}

static void ai_request_weapon(const Status &s, int req)
{
	int hi = -1;
	if (!g_want.ai_weapon_allow)
		return ai_refuse(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), g_ai_weapon_level, "Weapon", "tick 'Allow hero weapons (experimental)' first");
	if (const char *w = ai_level_why(s, hi))
		return ai_refuse(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), g_ai_weapon_level, "Weapon", w);
	const Hero &h = s.hero[hi];
	const char *why = ai::weapon_refusal(h.type, h.phys_state, ai_slave(members_of(h.entity)), player_locked(h.entity), req == 2);
	char hw[300];
	if (!why && !ai_hook_ready(hw, sizeof(hw)))
		why = hw;
	uintptr_t victim = 0;
	float d = 0.0f;
	if (!why && req == 1)
	{
		victim = ai_weapon_victim(s, h.entity, d);
		if (!victim)
			why = "no armed enemy within 4 m";
	}
	if (!why && req == 2 && !rdp(members_of(h.entity) + game::kCR_Weapon))
		why = "Rorschach holds no weapon";
	const AiWcat *wc = req == 3 && g_ai_wsel >= 0 && g_ai_wsel < g_ai_wcat_n ? &g_ai_wcat[g_ai_wsel] : nullptr;
	if (!why && req == 3 && !wc)
		why = "no weapon to copy in this level (no living enemy carries one)";
	if (!why && req == 3 && !(victim = ai_spawn_carrier(s, h.entity, *wc)))
		why = "no living enemy that carries this kind of weapon";
	if (why)
		return ai_refuse(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), g_ai_weapon_level, "Weapon", why);
	EnterCriticalSection(&g_ai_lock);
	g_ai.weapon = AiWeapon();
	g_ai.weapon.req = req;
	g_ai.weapon.hero = h.entity;
	g_ai.weapon.victim = victim;
	if (wc)
		g_ai.weapon.coll = wc->coll, g_ai.weapon.type = wc->type, g_ai.weapon.model = wc->model;
	LeaveCriticalSection(&g_ai_lock);
	snprintf(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), "%s (after the next update)...", req == 1 ? "Taking the weapon" : req == 3 ? "Making the weapon" : "Dropping the weapon");
	g_ai_weapon_level = 0;
}

static void ai_request_clear(const Status &s)
{
	int hi = -1;
	char hw[300];
	if (!g_want.ai_clear_allow)
		return ai_refuse(g_ai_clear_msg, sizeof(g_ai_clear_msg), g_ai_clear_level, "Clear room", "tick 'Allow clearing the room (experimental)' first");
	if (!g_ai_feat_kill)
		return ai_refuse(g_ai_clear_msg, sizeof(g_ai_clear_msg), g_ai_clear_level, "Clear room", g_ai_kill_msg);
	if (const char *w = ai_level_why(s, hi))
		return ai_refuse(g_ai_clear_msg, sizeof(g_ai_clear_msg), g_ai_clear_level, "Clear room", w);
	if (!s.hero[hi].pos_ok && !g_have.ai_clear_whole)
		return ai_refuse(g_ai_clear_msg, sizeof(g_ai_clear_msg), g_ai_clear_level, "Clear room", "your position cannot be read");
	if (!ai_hook_ready(hw, sizeof(hw)))
		return ai_refuse(g_ai_clear_msg, sizeof(g_ai_clear_msg), g_ai_clear_level, "Clear room", hw);
	EnterCriticalSection(&g_ai_lock);
	const bool busy = g_ai.clear.active;
	if (!busy)
	{
		AiClear &k = g_ai.clear;
		k = AiClear();
		k.active = true;
		k.whole = g_have.ai_clear_whole;
		k.radius = g_have.ai_clear_radius;
		memcpy(k.pos, s.hero[hi].pos, 12);
		k.until = GetTickCount64() + ai::kClearRetryMs;
	}
	LeaveCriticalSection(&g_ai_lock);
	if (busy)
		return ai_refuse(g_ai_clear_msg, sizeof(g_ai_clear_msg), g_ai_clear_level, "Clear room", "a clear is already running");
	snprintf(g_ai_clear_msg, sizeof(g_ai_clear_msg), "Knocking out enemies (after the next update)...");
	g_ai_clear_level = 0;
}

// ---------------------------------------------------------------- 'present': everything of the group, once per frame
void ai_present(const Status &s)
{
	Settings &w = g_want, &h = g_have;
	const ULONGLONG now = GetTickCount64();
	// options: clamp and copy
	w.ai_speed = ai::speed_clamp(w.ai_speed);
	w.ai_dance_radius = clampf(w.ai_dance_radius, 3.0f, 40.0f, 15.0f);
	w.ai_clear_radius = clampf(w.ai_clear_radius, 5.0f, 100.0f, 30.0f);
	bool move_ok = false;
	for (const ai::Move &mv : ai::kMoves)
		move_ok |= mv.id == w.ai_dance_move;
	if (!move_ok)
		w.ai_dance_move = game::kStateBeckon;
	h.ai_pr_full = w.ai_pr_full, h.ai_pr_noko = w.ai_pr_noko, h.ai_dance_allow = w.ai_dance_allow, h.ai_dance_move = w.ai_dance_move;
	h.ai_dance_radius = w.ai_dance_radius, h.ai_clear_allow = w.ai_clear_allow, h.ai_clear_radius = w.ai_clear_radius, h.ai_clear_whole = w.ai_clear_whole;
	h.ai_swap_allow = w.ai_swap_allow, h.ai_weapon_allow = w.ai_weapon_allow, h.ai_weapon_keep = w.ai_weapon_keep;
	h.ai_speed = w.ai_speed, h.ai_speed_partner = w.ai_speed_partner;
	if (w.ai_speed_on != h.ai_speed_on)
	{
		h.ai_speed_on = w.ai_speed_on;
		if (!h.ai_speed_on)
			ai_speed_restore_all("box unticked");
		else
			wlog(lvl::info, "Hero speed: ON (%.2fx%s).", h.ai_speed, h.ai_speed_partner ? ", also the AI partner" : "");
	}
	if (w.ai_skip_tours != h.ai_skip_tours)
	{
		h.ai_skip_tours = w.ai_skip_tours;
		if (!h.ai_skip_tours)
			ai_tours_restore_all("box unticked");
		wlog(lvl::info, "Camera scenes: skip every scene %s.", h.ai_skip_tours ? "ON (experimental)" : "OFF");
	}
	if (w.ai_stats_extra != h.ai_stats_extra)
	{
		h.ai_stats_extra = w.ai_stats_extra;
		wlog(lvl::info, "Finisher / combo counts: %s.", h.ai_stats_extra ? "ON (experimental)" : "OFF");
	}

	// level identity
	g_ai_level_ok = s.game_mode >= 1 && s.game_mode <= 3 && s.clm && s.level_loaded && !s.loading;
	g_ai_tutorial = s.scene_id == game::kSceneTutorial;
	if ((g_ai_lsc || g_ai_clm) && (s.lsc != g_ai_lsc || s.clm != g_ai_clm))
		ai_level_changed("level change");
	g_ai_lsc = s.lsc, g_ai_clm = s.clm;
	if (!g_ai_level_ok && (g_ai_dance_on || h.ai_practice || w.ai_practice))
		ai_level_changed("no level");

	// practice mode (session only)
	if (w.ai_practice != h.ai_practice)
	{
		int hi = -1;
		char hw[300];
		const char *why = w.ai_practice ? ai_level_why(s, hi) : nullptr;
		if (!why && w.ai_practice && g_ai_tutorial)
			why = "not in the Tutorial level (its lessons need incoming attacks)";
		if (!why && w.ai_practice && !ai_hook_ready(hw, sizeof(hw)))
			why = hw;
		if (why)
		{
			w.ai_practice = false;
			ai_refuse(g_ai_pr_msg, sizeof(g_ai_pr_msg), g_ai_pr_level, "Practice mode", why);
		}
		else
		{
			h.ai_practice = w.ai_practice;
			if (h.ai_practice)
			{
				ai_gates_install();
				EnterCriticalSection(&g_ai_lock);
				g_ai.next_scan = 0; // the first scan right after the next update
				LeaveCriticalSection(&g_ai_lock);
				g_ai_pr_msg[0] = 0;
				g_ai_pr_level = 0;
				wlog(lvl::info, "Practice mode on: enemies are paused from the next update on (react gate 0x721958 %s; attack gates %s).",
					g_ai_react_hook ? "installed" : "NOT installed", g_noatk_hooks ? "installed" : "NOT installed");
			}
			else
			{
				EnterCriticalSection(&g_ai_lock);
				int n = 0;
				for (int i = 0; i < g_ai.trn; ++i)
					n += (!g_ai.tr[i].dancing || !g_ai_dance_on) ? 1 : 0;
				g_ai.off_req = true;
				LeaveCriticalSection(&g_ai_lock);
				wlog(lvl::info, "Practice mode off: %d enemies resumed (after the next update).", n);
				// 0.2.0-preview7 (MIN-11): gates whose install failed (rolled back) are tried again the next time practice starts
				if (!g_ai_react_hook)
					g_ai_react_tried = false;
				if (!g_noatk_hooks && g_have.mood != 1)
					g_noatk_install_tried = false;
			}
		}
	}
	// buttons / hotkeys
	if (InterlockedExchange(&g_ai_btn_dance, 0))
	{
		int hi = -1;
		char hw[300];
		const char *why = !w.ai_dance_allow ? "tick 'Allow dance / taunt commands (experimental)' first" : ai_level_why(s, hi);
		if (!why && g_ai_tutorial)
			why = "not in the Tutorial level";
		if (!why && !ai_hook_ready(hw, sizeof(hw)))
			why = hw;
		if (why)
			ai_refuse(g_ai_dance_msg, sizeof(g_ai_dance_msg), g_ai_dance_level, "Dance", why);
		else
		{
			ai_gates_install();
			g_ai_dance_on = true;
			EnterCriticalSection(&g_ai_lock);
			g_ai.next_scan = g_ai.next_dance = 0; // dancers paused and forced right after the next update
			LeaveCriticalSection(&g_ai_lock);
			snprintf(g_ai_dance_msg, sizeof(g_ai_dance_msg), "Dancing: %s within %.0f m.", ai::move_label(h.ai_dance_move), h.ai_dance_radius);
			g_ai_dance_level = 0;
			wlog(lvl::info, "Dance: on, move %s (state id %d), radius %.0f m.%s", ai::move_label(h.ai_dance_move), (int)h.ai_dance_move, h.ai_dance_radius,
				s.scene_id == game::kSceneBordello && d3_dances_loaded() ? " Cage dances (states 64 .. 66): in this level's data." :
				ai::data_dance(h.ai_dance_move) ? " Cage dances: not in this level's data (the variant test 5 Bordello data has them); dominatrices beckon instead." : "");
			if (ai::random_choice(h.ai_dance_move)) // 0.2.0-preview25
				wlog(lvl::info, "Dance: random picks per enemy, a new one each time a move ends; idle / fidget states 90 .. 115 %s.",
					s.scene_id == game::kSceneBordello && d3_fidgets_loaded() ? "in this level's data" : "not in this level's data (the fighting stance or Beckon instead)");
		}
	}
	if (InterlockedExchange(&g_ai_btn_dance_stop, 0) && g_ai_dance_on)
	{
		g_ai_dance_on = false;
		EnterCriticalSection(&g_ai_lock);
		g_ai.dance_stop_req = true;
		LeaveCriticalSection(&g_ai_lock);
		snprintf(g_ai_dance_msg, sizeof(g_ai_dance_msg), "Dance stopped.");
		wlog(lvl::info, "Dance: %d enemies stopped (back to the combat idle%s).", g_ai_dancers_view, h.ai_practice ? "; practice keeps them paused" : ", AI back on");
	}
	if (InterlockedExchange(&g_ai_btn_taunt, 0))
	{
		int hi = -1;
		char hw[300];
		const char *why = !w.ai_dance_allow ? "tick 'Allow dance / taunt commands (experimental)' first" : ai_level_why(s, hi);
		if (!why && (s.hero[hi].phys_state != 0 || ai_slave(members_of(s.hero[hi].entity))))
			why = "your hero is busy (in the air, ragdoll, animation, charge or paired move)";
		if (!why && player_locked(s.hero[hi].entity))
			why = "a cutscene or scripted sequence holds the player";
		if (!why && !ai_hook_ready(hw, sizeof(hw)))
			why = hw;
		if (why)
			ai_refuse(g_ai_dance_msg, sizeof(g_ai_dance_msg), g_ai_dance_level, "Taunt", why);
		else
		{
			EnterCriticalSection(&g_ai_lock);
			g_ai.taunt_req = 1;
			g_ai.hero = s.hero[hi].entity;
			LeaveCriticalSection(&g_ai_lock);
		}
	}
	if (InterlockedExchange(&g_ai_btn_clear, 0))
		ai_request_clear(s);
	if (InterlockedExchange(&g_ai_btn_swap, 0))
		ai_request_swap(s);
	// 0.2.0-preview6 review fix: Switch everything off while swapped: the swap back, retried twice a second (the Allow box ignored)
	if (g_ai_swap_back_pending && g_ai_swapped && !g_ai_swap_busy && now >= g_ai_swap_back_next)
	{
		g_ai_swap_back_next = now + 500;
		static char last[300] = "";
		const char *why = ai_request_swap(s, true);
		if (!why)
		{
			last[0] = 0;
			g_ai_swap_back_why[0] = 0;
			wlog(lvl::info, "Swap back (Switch everything off): requested.");
		}
		else if (strcmp(last, why) != 0)
		{
			snprintf(last, sizeof(last), "%s", why);
			snprintf(g_ai_swap_msg, sizeof(g_ai_swap_msg), "Swap back pending (Switch everything off): waiting: %s.", why);
			g_ai_swap_level = 1;
			wlog(lvl::warn, "Swap back (Switch everything off): waiting (%s); retried twice a second.", why);
		}
	}
	if (InterlockedExchange(&g_ai_btn_take, 0))
		ai_request_weapon(s, 1);
	if (InterlockedExchange(&g_ai_btn_drop, 0))
		ai_request_weapon(s, 2);
	if (w.ai_weapon_allow)
		ai_wcat_refresh(s, now);
	else
		g_ai_wcat_n = 0;
	if (InterlockedExchange(&g_ai_btn_spawn, 0))
		ai_request_weapon(s, 3);
	if (InterlockedExchange(&g_ai_btn_reset_fight, 0))
	{
		wlog(lvl::info, "Reset fight: respawning an encounter is not possible in this game; reloading the last checkpoint instead.");
		push_action(Action::restart_cp);
	}

	// hand the options to the phase, take its results
	int hi = active_hero_index(s);
	EnterCriticalSection(&g_ai_lock);
	AiShared &c = g_ai;
	c.level_ok = g_ai_level_ok;
	c.practice = h.ai_practice && g_ai_level_ok;
	c.no_ko = h.ai_pr_noko;
	c.dance = g_ai_dance_on && g_ai_level_ok;
	c.dance_move = h.ai_dance_move;
	c.dances = g_ai_level_ok && s.scene_id == game::kSceneBordello && d3_dances_loaded();
	c.fidgets = g_ai_level_ok && s.scene_id == game::kSceneBordello && d3_fidgets_loaded();
	g_ai_dances_view = c.dances;
	g_ai_fidgets_view = c.fidgets;
	c.dance_radius = h.ai_dance_radius;
	c.hero_pos_ok = hi >= 0 && s.hero[hi].pos_ok;
	if (c.hero_pos_ok)
		memcpy(c.hero_pos, s.hero[hi].pos, 12);
	if (hi >= 0 && !c.taunt_req)
		c.hero = s.hero[hi].entity;
	c.kill_ok = g_kill_ok, c.kill_y = g_kill_y;
	// build 11: the AI partner (IsAIPartner, not a player); co-op and swaps change who that is
	uintptr_t partner = 0;
	for (int i = 0; i < 2; ++i)
		if (s.hero[i].found && s.hero[i].partner && !s.hero[i].human && !s.hero[i].placeholder)
			partner = s.hero[i].entity;
	c.park_target = (g_ai_park_box && g_ai_level_ok && partner && !g_ai_swap_busy) ? partner : 0;
	g_ai_parked_view = c.parked != 0;
	g_ai_park_repaused_view = c.park_repaused;
	InterlockedExchange(&g_ai_partner_noatk_e, (g_ai_partner_noatk_box && g_ai_level_ok) ? (LONG)partner : 0);
	if (g_ai_partner_noatk_box && !g_noatk_hooks)
		ai_gates_install(); // the four never-attack gates (installed once, as for practice mode)
	uintptr_t dummies[64];
	int nd = 0, dancers = 0;
	for (int i = 0; i < c.trn; ++i)
	{
		dummies[nd++] = c.tr[i].e;
		dancers += c.tr[i].dancing ? 1 : 0;
	}
	g_ai_trn_view = c.trn, g_ai_dancers_view = dancers, g_ai_skip_script_view = c.skipped_script, g_ai_skip_busy_view = c.skipped_busy;
	AiEv ev[12];
	const int nev = c.ev_n;
	memcpy(ev, c.ev, sizeof(ev));
	c.ev_n = 0;
	const bool clear_done = c.clear.done;
	AiClear kres;
	if (clear_done)
		kres = c.clear, c.clear.done = false;
	const bool swap_done = c.swap.done;
	AiSwap sres;
	if (swap_done)
		sres = c.swap, c.swap.done = false;
	const bool weapon_done = c.weapon.done;
	AiWeapon wres;
	if (weapon_done)
		wres = c.weapon, c.weapon.done = false;
	const bool taunt_done = c.taunt_done;
	const uint8_t taunt_al = c.taunt_al;
	c.taunt_done = false;
	const bool need = c.trn > 0 || c.practice || c.dance || c.clear.active || c.swap.step || c.weapon.req || c.taunt_req || c.off_req || c.dance_stop_req ||
		c.release_all_req || c.park_target || c.parked;
	LeaveCriticalSection(&g_ai_lock);
	InterlockedExchange(&g_ai_live, (need && g_eng_hook) ? 1 : 0);
	if (need && !g_eng_hook && !g_ai_hook_warned)
	{
		g_ai_hook_warned = true;
		char hw[300];
		if (!ai_hook_ready(hw, sizeof(hw)))
			wlog(lvl::warn, "AI and heroes: %s; practice, dance, clear room, swap and weapons do nothing.", hw);
		else
			InterlockedExchange(&g_ai_live, 1);
	}
	ai_refill_present(dummies, nd);

	for (int i = 0; i < nev; ++i)
		wlog(ev[i].level ? lvl::warn : lvl::info, "%s", ev[i].text);
	if (clear_done)
	{
		char where[48];
		if (kres.whole)
			snprintf(where, sizeof(where), "%s", "whole level");
		else
			snprintf(where, sizeof(where), "radius %.0f m", kres.radius);
		snprintf(g_ai_clear_msg, sizeof(g_ai_clear_msg), "Clear room: %d knocked out, %d kept alive by the level (min health), %d protected, %d skipped (in a move), "
			"%d out of range%s, %s.", kres.knocked, kres.kept, kres.prot, kres.busy, kres.far_, kres.failed ? " (some kills were not handled)" : "", where);
		g_ai_clear_level = kres.knocked ? 0 : 1;
		wlog(kres.knocked ? lvl::info : lvl::warn, "%s", g_ai_clear_msg);
	}
	if (swap_done)
	{
		g_ai_swap_busy = false;
		if (sres.ok)
		{
			g_ai_swapped = sres.new_type != g_ai_swap_mode_type;
			snprintf(g_ai_swap_msg, sizeof(g_ai_swap_msg), g_ai_swapped ? "You are playing %s (swapped; your save stays %s's). Both heroes are protected while swapped." :
				"Back to %s%s.", ai::hero_name(sres.new_type), g_ai_swapped ? ai::hero_name(g_ai_swap_mode_type) : "");
			g_ai_swap_level = 0;
			if (g_ai_swapped)
				wlog(lvl::info, "Swap: now playing %s (ctrl %d, SendByHash reset %u activate %u); %s is the AI partner.", ai::hero_name(sres.new_type), sres.idx,
					(unsigned)sres.al_reset, (unsigned)sres.al_act, ai::hero_name(sres.orig_type));
			else
				wlog(lvl::info, "Swap: back to %s (ctrl %d, SendByHash reset %u activate %u).", ai::hero_name(sres.new_type), sres.idx, (unsigned)sres.al_reset,
					(unsigned)sres.al_act);
		}
		else
		{
			const bool restored = sres.rollback && sres.step == 0 && !strstr(sres.why, "rollback failed");
			snprintf(g_ai_swap_msg, sizeof(g_ai_swap_msg), "Swap failed at step %d: %s; %s.", sres.fail_step, sres.why,
				restored ? "original binding restored" : "check the controls (see log)");
			g_ai_swap_level = 1;
			wlog(lvl::warn, "Swap failed at step %d: %s; %s.", sres.fail_step, sres.why, restored ? "original binding restored" : "the binding may be wrong");
			if (g_ai_swap_back_pending && g_ai_swapped && ++g_ai_swap_back_fails >= 3)
			{
				g_ai_swap_back_pending = false;
				wlog(lvl::warn, "Swap back (Switch everything off): failed 3 times; given up. You still play the partner and both heroes stay invulnerable "
					"until you swap back (tick 'Allow swapping heroes') or the level reloads.");
			}
		}
		if (!g_ai_swapped)
			ai_protect(false);
	}
	if (g_ai_swapped || g_ai_swap_busy)
		ai_protect(true);
	// 0.2.0-preview6 review fix: the swap back of Switch everything off is retried until it is done (or the level changes);
	// the retry itself is made above, before the phase hand-off, so that the next update already runs it
	if (g_ai_swap_back_pending && !g_ai_swapped && !g_ai_swap_busy)
	{
		g_ai_swap_back_pending = false;
		g_ai_swap_back_fails = 0;
		g_ai_swap_back_why[0] = 0;
		wlog(lvl::info, "Swap back (Switch everything off): done.");
	}
	if (weapon_done)
	{
		if (wres.ok && wres.spawned)
		{
			snprintf(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), "Rorschach has a new %s (made on %s and taken at once).", wres.wname, wres.vname);
			wlog(lvl::info, "Weapon: new %s made on %s (command_set_weapon %u, model id %d, %s%s) and taken (drop %u pickup %u).", wres.wname, wres.vname,
				(unsigned)wres.al_set, (int)wres.model, wres.type ? "two hands" : "one hand", wres.carrier_dropped ? "; its own weapon dropped first" : "",
				(unsigned)wres.al_drop, (unsigned)wres.al_pick);
			g_ai_weapon_level = 0;
		}
		else if (wres.ok && wres.weapon && wres.victim)
		{
			snprintf(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), "Rorschach took %s from %s.", wres.wname, wres.vname);
			wlog(lvl::info, "Weapon: Rorschach took %s from %s (SendByHash drop %u pickup %u).", wres.wname, wres.vname, (unsigned)wres.al_drop, (unsigned)wres.al_pick);
			g_ai_weapon_level = 0;
		}
		else if (wres.ok)
		{
			snprintf(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), "Rorschach dropped his weapon.");
			wlog(lvl::info, "Weapon: Rorschach dropped his weapon (SendByHash drop %u).", (unsigned)wres.al_drop);
			g_ai_weapon_level = 0;
		}
		else
			ai_refuse(g_ai_weapon_msg, sizeof(g_ai_weapon_msg), g_ai_weapon_level, "Weapon", wres.why[0] ? wres.why : "the game did not answer");
	}
	if (taunt_done)
	{
		snprintf(g_ai_dance_msg, sizeof(g_ai_dance_msg), "Taunt: %s.", taunt_al ? "your hero beckons" : "the animation command was not handled");
		wlog(taunt_al ? lvl::info : lvl::warn, "Taunt: force_anim_always(70) on your hero %s.", taunt_al ? "sent" : "not handled");
	}
	// session stats: the three sinks with "Count session stats" + the extra box; the chain gap from the game frame time
	if (!g_ai_sinks && !(h.stats && h.ai_stats_extra))
		g_ai_sinks_tried = false; // 0.2.0-preview7 (MIN-11): a failed install is tried again the next time the boxes are ticked
	if (h.stats && g_stats_hook && h.ai_stats_extra && !g_ai_sinks && !g_ai_sinks_tried)
	{
		g_ai_sinks_tried = true;
		if (g_ai_feat_sinks)
			ai_sinks_install();
	}
	InterlockedExchange(&g_ai_sinks_live, (g_ai_sinks && h.ai_stats_extra && InterlockedCompareExchange(&g_stats_live, 0, 0)) ? 1 : 0);
	InterlockedExchange(&g_ai_chain_gap, (LONG)ai::chain_gap_frames(rdf(game::kGameDt, 0.0f)));
	ai_speed_present(s);
	ai_tours_present(s);
	ai_weapon_keep_present(s);
	aip_present(s);
	// a summary every 10 s while dummies exist and the gates changed
	{
		const LONG cur[3] = { g_hk_ai_react, g_hk_ai_atk, g_ai_sends };
		LONG d[3];
		if (sum_due(g_ai_sum, cur, false, d) && g_ai_trn_view)
			wlog(lvl::info, "Practice: %d enemies paused, %d skipped (script), react refused %ld, attack starts refused %ld (engine commands %ld).", g_ai_trn_view,
				g_ai_skip_script_view, (long)cur[0], (long)cur[1], (long)cur[2]);
	}
}

// ---------------------------------------------------------------- hotkeys, "Switch everything off", reset, unload, report
static ULONGLONG g_ai_clear_hk_at = 0;
bool ai_hk_fire(int i, char *what, size_t n, bool &toggled)
{
	switch (i)
	{
	case HK_PRACTICE:
		g_want.ai_practice = !g_want.ai_practice;
		toggled = false; // session only
		snprintf(what, n, "Practice mode %s", g_want.ai_practice ? "on" : "off");
		return true;
	case HK_CLEAR_ROOM:
	{
		const ULONGLONG now = GetTickCount64();
		toggled = false;
		if (g_ai_clear_hk_at && now - g_ai_clear_hk_at < 2000)
		{
			g_ai_clear_hk_at = 0;
			InterlockedExchange(&g_ai_btn_clear, 1);
			snprintf(what, n, "%s", "Clear the room (confirmed)");
		}
		else
		{
			g_ai_clear_hk_at = now;
			snprintf(what, n, "%s", "press again within 2 s to knock out the enemies near you");
		}
		return true;
	}
	case HK_SWAP:
		InterlockedExchange(&g_ai_btn_swap, 1);
		toggled = false;
		snprintf(what, n, "%s", "Swap heroes");
		return true;
	case HK_HERO_SPEED:
		g_want.ai_speed_on = !g_want.ai_speed_on;
		toggled = true;
		snprintf(what, n, "Hero speed %s (%.2fx)", g_want.ai_speed_on ? "on" : "off", g_want.ai_speed);
		return true;
	default:
		return false;
	}
}

void ai_undo_all(const Status &s)
{
	(void)s;
	Settings &w = g_want, &h = g_have;
	const bool any = h.ai_practice || g_ai_dance_on || h.ai_speed_on || h.ai_skip_tours || g_ai_swapped || h.ai_dance_allow || h.ai_clear_allow ||
		h.ai_swap_allow || h.ai_weapon_allow || h.ai_weapon_keep || h.ai_stats_extra;
	EnterCriticalSection(&g_ai_lock);
	const int n = g_ai.trn;
	if (n)
		g_ai.release_all_req = true; // the AI is switched back on right after the next update
	g_ai.clear = AiClear();
	g_ai.weapon = AiWeapon();
	g_ai.taunt_req = 0;
	g_ai.park_target = 0; // build 11: the next update releases a parked partner
	const bool parked = g_ai.parked != 0;
	// swap back to the game mode's hero (the same steps; protection stays until it is done). 0.2.0-preview6 review fix: a pending
	// request that ai_present retries each frame (the Allow box ignored) until it is done or the level changes, so a refusal
	// (photo mode still stopping, partner far away, a hero in a move, a menu) or a failed attempt does not leave the user swapped
	const bool swap_back = g_ai_swapped || g_ai_swap_busy;
	LeaveCriticalSection(&g_ai_lock);
	if (n || parked)
		InterlockedExchange(&g_ai_live, g_eng_hook ? 1 : 0);
	g_ai_park_box = g_ai_partner_noatk_box = false;
	InterlockedExchange(&g_ai_partner_noatk_e, 0);
	if (swap_back && !g_ai_swap_back_pending)
	{
		g_ai_swap_back_pending = true;
		g_ai_swap_back_next = 0;
		g_ai_swap_back_fails = 0;
		g_ai_swap_back_why[0] = 0;
	}
	w.ai_practice = h.ai_practice = false;
	g_ai_dance_on = false;
	if (h.ai_speed_on || g_ai_speed_n)
		ai_speed_restore_all("Switch everything off");
	w.ai_speed_on = h.ai_speed_on = false;
	if (g_ai_tours_n)
		ai_tours_restore_all("Switch everything off");
	w.ai_skip_tours = h.ai_skip_tours = false;
	w.ai_dance_allow = h.ai_dance_allow = w.ai_clear_allow = h.ai_clear_allow = false;
	w.ai_swap_allow = h.ai_swap_allow = w.ai_weapon_allow = h.ai_weapon_allow = w.ai_weapon_keep = h.ai_weapon_keep = false;
	w.ai_stats_extra = h.ai_stats_extra = false;
	InterlockedExchange(&g_ai_sinks_live, 0);
	// the swap protection (an override, the boxes are already off) stays on until the swap back is done
	if (!g_ai_swapped && !g_ai_swap_busy)
		ai_protect(false);
	aip_all_off("Switch everything off");
	if (any || n)
		wlog(lvl::info, "AI and heroes: every box off (practice: %d enemies resumed after the next update; dance stopped; hero speed and camera scenes back%s).", n,
			swap_back ? "; swapping back to the game mode's hero" : "");
}

void ai_reset()
{
	if (!g_ai_lock_ready)
	{
		InitializeCriticalSection(&g_ai_lock);
		g_ai_lock_ready = true;
	}
	EnterCriticalSection(&g_ai_lock);
	memset(&g_ai, 0, sizeof(g_ai));
	LeaveCriticalSection(&g_ai_lock);
	InterlockedExchange(&g_ai_live, 0);
	InterlockedExchange(&g_ai_gate_live, 0);
	InterlockedExchange(&g_ai_gate_n, 0);
	InterlockedExchange(&g_ai_sinks_live, 0);
	InterlockedExchange(&g_ai_pa4_live, 0);
	g_ai_react_hook = g_ai_react_tried = false;
	g_ai_sinks = g_ai_sinks_tried = false;
	snprintf(g_ai_react_msg, sizeof(g_ai_react_msg), "not installed yet (installs the first time practice mode or dancing is used)");
	snprintf(g_ai_sinks_msg, sizeof(g_ai_sinks_msg), "not installed yet (installs with 'Count session stats' and the extra box)");
	g_ai_lsc = g_ai_clm = 0;
	g_ai_level_ok = g_ai_tutorial = false;
	g_ai_pr_msg[0] = g_ai_dance_msg[0] = g_ai_clear_msg[0] = g_ai_swap_msg[0] = g_ai_weapon_msg[0] = g_ai_speed_msg[0] = g_ai_tour_msg[0] = 0;
	g_ai_btn_dance = g_ai_btn_dance_stop = g_ai_btn_taunt = g_ai_btn_clear = g_ai_btn_swap = g_ai_btn_take = g_ai_btn_drop = g_ai_btn_reset_fight = 0;
	g_ai_btn_spawn = 0;
	g_ai_dance_on = false;
	g_ai_hook_warned = false;
	g_ai_swapped = g_ai_swap_busy = g_ai_prot_on = false;
	g_ai_swap_back_pending = false;
	g_ai_swap_back_fails = 0;
	g_ai_swap_back_next = 0;
	g_ai_swap_mode_type = -1;
	g_ai_speed_n = 0;
	g_ai_speed_logged = -1.0f;
	g_ai_tours_n = 0;
	g_ai_tour_now[0] = 0;
	g_ai_clsc_n = 0;
	g_ai_clear_hk_at = 0;
	InterlockedExchange(&g_ai_chain_cur, 0);
	InterlockedExchange(&g_ai_chain_best, 0);
	InterlockedExchange(&g_ai_chain_any, 0);
	for (int i = 0; i < AIP_COUNT; ++i)
		g_aip_want[i] = g_aip_run[i] = false;
}

// AddonUninit: code bytes back (always valid memory); the +0x10C / +0x2C values back only through checked writes; no engine call
void ai_uninit()
{
	InterlockedExchange(&g_ai_live, 0);
	InterlockedExchange(&g_ai_gate_live, 0);
	if (g_ai_react_hook && ai_react_uninstall())
		wlog(lvl::info, "Practice: react gate removed (0x721958 restored).");
	if (g_ai_sinks)
		wlog(lvl::info, "Finisher / combo counts: %d hook(s) removed, original bytes restored.", ai_sinks_uninstall());
	for (int i = 0; i < AIP_COUNT; ++i)
		if (g_aip_run[i])
		{
			g_aip_run[i] = false;
			probe::close(g_aip_file[i]);
		}
}

static void ai_sadd(std::string &t, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static void ai_sadd(std::string &t, const char *fmt, ...)
{
	char b[1400];
	va_list a;
	va_start(a, fmt);
	vsnprintf(b, sizeof(b), fmt, a);
	va_end(a);
	t += b;
	t += "\r\n";
}
std::string ai_report_text()
{
	std::string t;
	ai_sadd(t, "AI and heroes: practice %s (%d paused, %d skipped script, react gate %s, react refused %ld, attack starts refused %ld), dance %s (%d), "
		"hero speed %s (%.2fx, partner %s), swap %s (%s), weapons %s (keep %s), skip camera scenes %s (set %ld, restored %ld), finisher counts %s (%s); "
		"kill sequence %s; engine commands %ld, phase calls %ld",
		g_have.ai_practice ? "ON" : "off", g_ai_trn_view, g_ai_skip_script_view, g_ai_react_hook ? "installed" : g_ai_react_msg, (long)g_hk_ai_react, (long)g_hk_ai_atk,
		g_ai_dance_on ? "ON" : "off", g_ai_dancers_view, g_have.ai_speed_on ? "ON" : "off", g_have.ai_speed, g_have.ai_speed_partner ? "yes" : "no",
		g_ai_swapped ? "SWAPPED" : g_have.ai_swap_allow ? "allowed" : "off", g_ai_swap_msg, g_have.ai_weapon_allow ? "allowed" : "off", g_have.ai_weapon_keep ? "on" : "off",
		g_have.ai_skip_tours ? "ON" : "off", g_ai_tours_set, g_ai_tours_restored, g_have.ai_stats_extra ? "on" : "off", g_ai_sinks_msg, g_ai_kill_msg, (long)g_ai_sends,
		(long)g_ai_calls);
	char sl[400];
	ai_stats_line(sl, sizeof(sl));
	ai_sadd(t, "  ai stats: %s", sl);
	ai_sadd(t, "  last messages: practice '%s'; dance '%s'; clear '%s'; swap '%s'; weapon '%s'; speed '%s'; scenes '%s'", g_ai_pr_msg, g_ai_dance_msg, g_ai_clear_msg,
		g_ai_swap_msg, g_ai_weapon_msg, g_ai_speed_msg, g_ai_tour_msg);
	return t;
}

// 0.2.0-preview7 (review finding MIN-9): this group's STATUS line (the per-frame step logs it after the core lines); returns the
// length as snprintf does (the caller checks it against kStatusLineMax)
int ai_status_line(char *b, size_t n)
{
	return snprintf(b, n, "STATUS ai practice=%d(paused %d react %ld atk %ld) dance=%d(%d) speed=%d(x%.2f) swap=%d tours=%d(set %ld) "
		"extra_stats=%d(sinks %d) chain=%ld live=%ld park=%d(parked %d repaused %ld) partner_noatk=%d(refused %ld passed %ld)", (int)g_have.ai_practice, g_ai_trn_view,
		(long)g_hk_ai_react, (long)g_hk_ai_atk, (int)g_ai_dance_on,
		g_ai_dancers_view, (int)g_have.ai_speed_on, g_have.ai_speed, (int)g_ai_swapped, (int)g_have.ai_skip_tours, g_ai_tours_set, (int)g_have.ai_stats_extra,
		(int)g_ai_sinks, (long)g_ai_chain_best, (long)g_ai_live, (int)g_ai_park_box, (int)g_ai_parked_view, g_ai_park_repaused_view, (int)g_ai_partner_noatk_box,
		(long)g_hk_na_partner, (long)g_hk_na_partner_pass);
}

// overlay side (ai_ui.h): the Session stats section draws these lines; declared here because that section comes before ai_ui.h
