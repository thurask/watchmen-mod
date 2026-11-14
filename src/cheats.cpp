// cheats.cpp - Watchmen Menu: the settings model and action queue, invulnerability, enemy mood (plain writes), game speed /
// freeze. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single watchmen_menu.cpp;
// include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "cheats.h"
#include "hooks_enemy.h"

// =====================================================================================================
// Settings: the overlay writes 'g_want'; the game-thread step compares it with 'g_have' and applies changes.
// =====================================================================================================
Settings g_want, g_have;
bool g_overlay_open = false;

// preview5: the old passive machinery (m_iStateOfMind writes, hooks in mode 1 / 2) runs only for mood 3 (idle -> 1) and
// mood 2 (aggressive -> 2); mood 1 "never attack" uses only the four attack gates
int mind_mode(int mood) { return mood == 3 ? 1 : mood == 2 ? 2 : 0; }
const char *mood_name(int mood)
{
	return mood == 1 ? "never attack" : mood == 2 ? "aggressive" : mood == 3 ? "ignore you (idle)" : "default";
}

bool combat_active(const Settings &st)
{
	return st.hero_taken != 1.0f || st.partner_taken != 1.0f || st.enemy_taken != 1.0f || st.enemy_health != 1.0f || st.one_hit;
}
bool kb_active(const Settings &st) { return st.knockback > 1.0f || st.knock_ragdoll; }

CRITICAL_SECTION g_queue_lock;
Act g_queue[16];
int g_queue_len = 0;

void push_action(Action a, int32_t x, int32_t y)
{
	EnterCriticalSection(&g_queue_lock);
	if (g_queue_len < 16)
		g_queue[g_queue_len++] = { a, x, y };
	LeaveCriticalSection(&g_queue_lock);
}

// ---- invulnerability state
bool g_invuln_applied = false;
static int32_t g_invuln_global_orig = 0;
// 0.2.0-preview7 (review finding NIT-4): the characterlib g_invuln_global_orig was read from. A level load makes a new characterlib:
// its own flag is read before the first write to it, and 'off' writes the remembered value only into the characterlib it came from
// (before, the value of the first characterlib seen was written into whatever characterlib existed at 'off')
static uintptr_t g_invuln_clm = 0;
static uint32_t g_invuln_sid = 0; // build 8 (review A2): the characterlib entity's session id the flag was read from
// preview5 void rescue, mode "let the game restart": the protections of this hero are paused until this time (real ms)
ULONGLONG g_void_pause_until = 0;
uintptr_t g_void_pause_ent = 0;
bool void_paused(uintptr_t e) { return e && e == g_void_pause_ent && GetTickCount64() < g_void_pause_until; }
static SavedInt g_partner_saved[4];
int g_partner_saved_n = 0;

// ---- passive enemies state
SavedInt g_mind_saved[512];
int g_mind_saved_n = 0;
int g_mind_saved_mode = 1; // build 8 (A1): the mood mode the saved states were taken under (survives a pinned reload)
int g_passive_count = 0;
int g_passive_skipped_bosses = 0; // Underboss / Twilight Lady characters left alone this frame

// ---- time multiplier state
bool g_time_owned = false; // we have written +0x2E0 and must put 1.0 back
bool g_reload_undo = false; // build 8 (A1): owned values from a previous load of this pinned DLL wait to be put back

// ---- once-only warnings (avoid one log line per frame)
static bool g_warned_no_lib = false, g_warned_no_scene = false;

void invuln_apply(const Status &s, uintptr_t clm)
{
	if (!clm)
	{
		if (!g_warned_no_lib)
			wlog(lvl::warn, "Invulnerability: characterlib not available yet (no level loaded?). Waiting.");
		g_warned_no_lib = true;
		return;
	}
	g_warned_no_lib = false;
	uint32_t sid = 0;
	rd(rdp(game::kCharacterLib) + game::kEntSessionId, sid);
	if (!g_invuln_applied || clm != g_invuln_clm || sid != g_invuln_sid)
	{
		const bool changed = g_invuln_applied;
		rd(clm + game::kCL_HeroesInvuln, g_invuln_global_orig);
		g_invuln_clm = clm;
		g_invuln_sid = sid;
		g_invuln_applied = true;
		if (changed)
			wlog(lvl::info, "Invulnerability: characterlib changed (level load): its own flag was %d, now kept at 1.", g_invuln_global_orig);
		else
			wlog(lvl::info, "Invulnerability ON: characterlib+0x28 g_tPlayableCharactersInvulnerable was %d, now kept at 1.",
				g_invuln_global_orig);
	}
	int32_t cur = 0;
	// preview5: while the void rescue lets the game restart (2 s), the flag holds the game's own value
	const bool paused = g_void_pause_ent && GetTickCount64() < g_void_pause_until;
	const int32_t want = paused ? g_invuln_global_orig : 1;
	if (rd(clm + game::kCL_HeroesInvuln, cur) && cur != want && !wr<int32_t>(clm + game::kCL_HeroesInvuln, want))
	{
		static uintptr_t warned_at = 0; // build 8 (review A4): once per address, not once per frame
		if (warned_at != clm)
			wlog(lvl::error, "Invulnerability: cannot write characterlib flag at 0x%08X (logged once).", (unsigned)(clm + game::kCL_HeroesInvuln));
		warned_at = clm;
	}

	// Optional fallback: keep health topped up (never revives a hero at 0).
	if (g_have.invuln_refill)
	{
		for (int i = 0; i < 2; ++i)
		{
			const Hero &h = s.hero[i];
			if (void_paused(h.entity))
				continue;
			// the AI partner only while its own invulnerable box is on (it can be unticked separately)
			if (h.found && (h.human || (h.partner && g_have.partner_invuln)) && h.max_health > 0 && h.health > 0 && h.health < h.max_health)
				wr<float>(members_of(h.entity) + game::kCR_Health, h.max_health);
		}
	}
}

void invuln_undo(const Status &, uintptr_t clm)
{
	if (!g_invuln_applied)
		return;
	uint32_t sid = 0;
	rd(rdp(game::kCharacterLib) + game::kEntSessionId, sid);
	if (clm && clm == g_invuln_clm && sid == g_invuln_sid)
	{
		wr<int32_t>(clm + game::kCL_HeroesInvuln, g_invuln_global_orig);
		wlog(lvl::info, "Invulnerability OFF: global flag back to %d.", g_invuln_global_orig);
	}
	else // 0.2.0-preview7 (NIT-4): never write one characterlib's value into another
		wlog(lvl::info, "Invulnerability OFF: the characterlib the saved flag (%d) came from is gone; nothing written.", g_invuln_global_orig);
	g_invuln_applied = false;
	g_invuln_clm = 0;
}

// v0.2 (spec B section 4): the AI partner's own m_tInvulnerable (+0x6C), its own box and save list. The partner is
// the game's IsAIPartner rule (Hero::partner), so the versus / end-battle opponent hero is never made invulnerable.
void partner_invuln_apply(const Status &s)
{
	// forget partners that are no longer in the hero list (level change): their objects are gone
	for (int k = 0; k < g_partner_saved_n;)
	{
		const bool present = (s.hero[0].found && saved_same(g_partner_saved[k], s.hero[0].entity)) ||
			(s.hero[1].found && saved_same(g_partner_saved[k], s.hero[1].entity));
		if (!present)
			g_partner_saved[k] = g_partner_saved[--g_partner_saved_n];
		else
			++k;
	}
	for (int i = 0; i < 2; ++i)
	{
		const Hero &h = s.hero[i];
		if (!h.found || !h.partner)
			continue;
		const uintptr_t mem = members_of(h.entity);
		bool saved = false;
		for (int k = 0; k < g_partner_saved_n; ++k)
			saved |= saved_same(g_partner_saved[k], h.entity);
		if (!saved && g_partner_saved_n < 4)
		{
			g_partner_saved[g_partner_saved_n++] = saved_make(h.entity, h.invulnerable);
			wlog(lvl::info, "Invulnerability: AI partner %s m_tInvulnerable was %d, now kept at 1.",
				i == 0 ? "Rorschach" : "Nite Owl", h.invulnerable);
		}
		if (h.invulnerable != 1)
			wr<int32_t>(mem + game::kCR_Invulnerable, 1);
	}
}

void partner_invuln_undo(const Status &s)
{
	for (int k = 0; k < g_partner_saved_n; ++k)
		for (int i = 0; i < 2; ++i)
			if (s.hero[i].found && saved_same(g_partner_saved[k], s.hero[i].entity))
				wr<int32_t>(members_of(s.hero[i].entity) + game::kCR_Invulnerable, g_partner_saved[k].value);
	wlog(lvl::info, "AI partner invulnerable OFF: %d partner flag(s) restored.", g_partner_saved_n);
	g_partner_saved_n = 0;
}

static bool is_playable(const Status &s, uintptr_t e)
{
	return e && ((s.hero[0].found && s.hero[0].entity == e) || (s.hero[1].found && s.hero[1].entity == e));
}

bool is_boss(uintptr_t mem)
{
	int32_t type = -1;
	return rd(mem + game::kCR_CharacterType, type) &&
		(type == game::kCharType_TwilightLady || type == game::kCharType_Underboss);
}

// v0.2: one "enemy mood" (spec B 2.4). mode 1 passive keeps m_iStateOfMind at 0 (v0.1.x), mode 2 aggressive keeps
// it at 1 on enemies the level placed waiting (only 0 -> 1). Eligibility unchanged: a CharacterRoot, not playable, no
// player controller, not a boss (types 25 / 35). The save list holds each changed character's original value; undo
// writes it back only where the value is still the one the add-on keeps.
static int32_t mood_target(int mode) { return mode == 2 ? 1 : 0; }

void passive_apply(const Status &s, uintptr_t clm, int mode)
{
	g_passive_count = 0;
	g_passive_skipped_bosses = 0;
	g_mind_saved_mode = mode;
	if (!clm)
		return;
	const int32_t target = mood_target(mode);
	static uintptr_t active[512];
	const int n = list_read(rdp(clm + game::kCL_ActiveList), active, 512);
	std::sort(active, active + n); // review A3: membership below by binary search, not a 512 x 512 scan
	// forget saved entries whose character is no longer active (freed / other level)
	for (int k = 0; k < g_mind_saved_n;)
	{
		if (!sorted_has(active, n, g_mind_saved[k].entity) || !saved_same(g_mind_saved[k], g_mind_saved[k].entity))
			g_mind_saved[k] = g_mind_saved[--g_mind_saved_n]; // gone, or another object at that address (A2)
		else
			++k;
	}
	passive_merge_hook_saves(active, n);
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t e = active[i];
		const uintptr_t mem = members_of(e);
		if (!mem || is_playable(s, e) || rdp(mem + game::kCR_PlayerCtrl) != 0 || !derives_from(e, game::kClassCharacterRoot))
			continue;
		// Bosses are never forced passive or aggressive: their scripts switch them themselves, and a boss
		// fight held passive could stall (review s10rev problem 1). A boss saved earlier is still restored.
		if (is_boss(mem))
		{
			++g_passive_skipped_bosses;
			continue;
		}
		int32_t mind = 0;
		if (!rd(mem + game::kCR_StateOfMind, mind))
			continue;
		++g_passive_count;
		if (mind == target || (mode == 2 && mind != 0))
			continue; // aggressive only wakes characters placed waiting (0); any other value is the game's
		bool saved = false;
		for (int k = 0; k < g_mind_saved_n && !saved; ++k)
			saved = g_mind_saved[k].entity == e;
		if (!saved && g_mind_saved_n < 512)
			g_mind_saved[g_mind_saved_n++] = saved_make(e, mind);
		wr<int32_t>(mem + game::kCR_StateOfMind, target);
	}
}

void passive_undo(uintptr_t clm, int mode)
{
	int restored = 0;
	const int32_t target = mood_target(mode);
	if (clm)
	{
		static uintptr_t active[512];
		const int n = list_read(rdp(clm + game::kCL_ActiveList), active, 512);
	std::sort(active, active + n); // review A3: membership below by binary search, not a 512 x 512 scan
		std::sort(active, active + n); // review A3: membership below by binary search, not a 512 x 512 scan
		passive_merge_hook_saves(active, n);
		for (int k = 0; k < g_mind_saved_n; ++k)
		{
			if (!sorted_has(active, n, g_mind_saved[k].entity) || !saved_same(g_mind_saved[k], g_mind_saved[k].entity))
				continue; // gone, or another object at that address (A2): never write to a character the value was not saved for
			const uintptr_t mem = members_of(g_mind_saved[k].entity);
			int32_t mind = -1;
			if (rd(mem + game::kCR_StateOfMind, mind) && mind == target &&
				wr<int32_t>(mem + game::kCR_StateOfMind, g_mind_saved[k].value))
				++restored;
		}
	}
	if (mode == 2)
		wlog(lvl::info, "Enemy mood: game default; %d enemy state(s) put back to waiting.", restored);
	else
		wlog(lvl::info, "Passive enemies OFF: %d enemy state(s) put back (others were hit and turned aggressive already, or left).", restored);
	g_mind_saved_n = 0;
	g_passive_count = 0;
	g_passive_skipped_bosses = 0;
}

bool g_time_blocked_coop = false; // game speed / freeze ticked but ignored because the game is in co-op
bool g_warned_coop = false;
bool g_time_held_loading = false; // v0.2 (spec C 1.4): a level load is pending / running, +0x2E0 held at 1.0
bool g_warned_loading = false;
float g_time_last_target = 1.0f;

// v0.2 (spec A 1.6): the engine has no clamp on +0x2E0, so every value is clamped before it is written.
float speed_clamp(float v)
{
	if (!isfinite(v))
		v = 1.0f;
	if (v < game::kSpeedMin)
		v = game::kSpeedMin;
	if (v > game::kSpeedMax)
		v = game::kSpeedMax;
	return v;
}

// preview5 (spec P 2.4): set by void_step each frame; declared here for time_apply
bool g_pair_now = false;      // a human hero is in a paired / placed move this frame
bool g_pair_hold = false, g_pair_hold_logged = false;

void time_apply(int game_mode, bool loading)
{
	float target = 1.0f;
	bool want = false;
	g_pair_hold = false;
	if ((g_have.freeze_in_menu && g_overlay_open) || g_have.freeze_now)
		target = 0.0f, want = true;
	else if (g_have.speed_on)
	{
		target = speed_clamp(g_have.speed), want = true;
		// preview5: above 1x, normal speed while a human hero is in a counter / throw / finisher (physics state 3 or a DCC
		// joint partner): the moves the game places directly then take normal-size steps per frame [inferred benefit]
		if (target > 1.0f && g_have.pair_normal && g_pair_now)
		{
			target = 1.0f;
			g_pair_hold = true;
			if (!g_pair_hold_logged)
				wlog(lvl::info, "Game speed: normal speed during a counter, throw or finisher (the slider value comes back when the move ends; "
					"logged once per session).");
			g_pair_hold_logged = true;
		}
	}

	// Co-op: the game's own WorldLib.SetTimeMultiplier 0x8A9D27 refuses any value but 1.0 when the game mode
	// is 3, so the add-on does the same (online co-op would likely desync otherwise). The menu says so.
	g_time_blocked_coop = want && game_mode == game::kGameModeCoop;
	if (g_time_blocked_coop)
	{
		if (!g_warned_coop)
			wlog(lvl::warn, "Game speed / freeze ignored: the game is in co-op (game mode 3), where the game itself keeps normal speed.");
		g_warned_coop = true;
		target = 1.0f, want = false; // put 1.0 back below if we had changed it
	}
	else if (game_mode != game::kGameModeCoop)
		g_warned_coop = false; // warn again only after leaving co-op
	// Level loading (spec C 1.4): StateActivateScene waits in game time, so a frozen or slowed game would stall
	// or slow the load. Hold 1.0 while MasterSceneCtrl has a pending scene or is activating one.
	g_time_held_loading = want && loading;
	if (g_time_held_loading)
	{
		if (!g_warned_loading)
			wlog(lvl::info, "Level loading: game speed held at 1.0 until the level is running.");
		g_warned_loading = true;
		target = 1.0f;
	}
	else if (!loading)
		g_warned_loading = false;

	const uintptr_t scene = rdp(game::kSceneNode);
	if (!scene)
	{
		if (want && !g_warned_no_scene)
			wlog(lvl::warn, "Time multiplier: no scene yet (game still starting). Waiting.");
		g_warned_no_scene = want;
		return;
	}
	g_warned_no_scene = false;
	if (!want && !g_time_owned)
		return;
	float cur = 1.0f;
	if (!rd(scene + game::kScene_EditorTimeMul, cur))
		return;
	if (cur != target)
	{
		if (!wr<float>(scene + game::kScene_EditorTimeMul, target))
		{
			static uintptr_t warned_at = 0; // build 8 (review A4): once per scene, not once per frame
			if (warned_at != scene)
				wlog(lvl::error, "Time multiplier: cannot write SceneNode+0x2E0 at 0x%08X (logged once).", (unsigned)(scene + game::kScene_EditorTimeMul));
			warned_at = scene;
		}
	}
	g_time_owned = want;
	g_time_last_target = want ? target : 1.0f;
}
