// frame.cpp - Watchmen Menu: the per-frame step (game_step, STATUS line, Undo all, actions) and the physics budget indicator.
// 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single watchmen_menu.cpp; include order
// and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "crash.h"
#include "frame.h"
#include "ai_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "cheats.h"
#include "hooks_enemy.h"
#include "level.h"
#include "meter.h"
#include "misc_game.h"
#include "ov_game.h"
#include "phys_game.h"
#include "profile_game.h"
#include "report.h"
#include "settings.h"

// v0.2 (spec A 1.6): physics budget indicator, read only, from 'present', only while the add-on runs the game
// faster than 1. PhysicsSystem [0xE1528C]: +0xE4 steps this frame (before the cap), +0x20 max steps, +0x18 rate,
// +0xBC frame stamp (valid only when it equals the frame counter [0xE14320]).
bool g_feat_phys_ok = false;
static uint8_t g_phys_ring[120];
int g_phys_over = 0, g_phys_limit = 0;
static int g_phys_pos = 0, g_phys_rate = 0;
static bool g_phys_logged = false;
void phys_reset()
{
	memset(g_phys_ring, 0, sizeof(g_phys_ring));
	g_phys_pos = g_phys_over = 0;
	g_phys_logged = false;
}
static void phys_watch()
{
	if (!g_feat_phys_ok || g_time_last_target <= 1.0f)
	{
		if (g_phys_over)
			phys_reset();
		return;
	}
	const uintptr_t ps = rdp(game::kPhysicsSystem);
	int32_t n = 0, mx = 0, rate = 0, stamp = 0, frame = 0;
	if (!ps || !rd(ps + game::kPS_Steps, n) || !rd(ps + game::kPS_MaxSteps, mx) || !rd(ps + game::kPS_RateHz, rate) ||
		!rd(ps + game::kPS_FrameStamp, stamp) || !rd(game::kFrameCounter, frame))
		return;
	if (stamp != frame || mx < 1 || mx > 64 || rate < 1 || rate > 4000 || n < 0 || n > 100000)
		return; // no fresh sample this frame
	const uint8_t over = n > mx ? 1 : 0;
	g_phys_over += over - g_phys_ring[g_phys_pos];
	g_phys_ring[g_phys_pos] = over;
	g_phys_pos = (g_phys_pos + 1) % 120;
	g_phys_limit = mx;
	g_phys_rate = rate;
	if (g_phys_over > 30 && !g_phys_logged)
	{
		g_phys_logged = true;
		wlog(lvl::warn, "Game speed %.2fx: physics fell behind on %d of the last 120 frames (limit %d steps per frame at %d Hz).",
			g_time_last_target, g_phys_over, mx, rate);
	}
	else if (g_phys_over == 0)
		g_phys_logged = false;
}

// =====================================================================================================
// Per-frame step (game thread, ReShade 'present' event)
// =====================================================================================================
static ULONGLONG g_last_status_log = 0;
bool g_speed_dirty = false;
bool g_dmg_dirty = false;
bool g_kb_dirty = false; // preview5
bool g_ini_save_req = false;
// snapshot of the checkpoint / teleport preconditions for the panel (computed in 'present')
bool g_nav_ready = false;
char g_nav_why[200] = "not checked yet";

// 0.2.0-preview7 (review finding MAJ-1): one STATUS line per group (was one line of about 1300 characters, cut at 1023 by wlog, so
// '| ai' and '| sound' never reached the log [measured]). The first line still starts with "STATUS mode=" (the report and its test
// look for it); every group fragment keeps its text, new fields are appended at the end of their fragment. Each line has its own
// buffer and must stay below kStatusLineMax characters (the self-test build logs an ERROR if one does not).
static constexpr int kStatusLineMax = 1000;
struct StatusLine
{
	char b[1200];
	int len = 0;
	void add(const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)))
	{
		if (len < 0 || len >= (int)sizeof(b))
			return;
		va_list a;
		va_start(a, fmt);
		const int n = vsnprintf(b + len, sizeof(b) - len, fmt, a);
		va_end(a);
		len = n < 0 ? -1 : len + n;
	}
	void emit()
	{
		b[sizeof(b) - 1] = 0;
#ifdef WM_SELFTEST
		if (len < 0 || len >= kStatusLineMax)
			wlog(lvl::error, "SELFTEST: a STATUS line has %d characters (limit %d): %.80s", len, kStatusLineMax, b);
#endif
		wlog(lvl::info, "%s", b);
	}
};

void log_status_line(const Status &s)
{
	{
		StatusLine l; // core: mode, heroes, time / cheats / Bordello
		l.add("STATUS mode=%d checkpoint=%d speed=%.2f", s.game_mode, s.last_checkpoint, g_time_owned ? g_time_last_target : 1.0f);
		for (int i = 0; i < 2; ++i)
		{
			const Hero &h = s.hero[i];
			if (h.found)
			{
				l.add(" | %s %s hp=%.1f/%.0f pos=(%.2f, %.2f, %.2f)",
					i == 0 ? "Rorschach" : "NiteOwl", h.human ? "player" : h.partner ? "AI" : "AI-opponent", h.health, h.max_health, h.pos[0], h.pos[1], h.pos[2]);
				if (h.meter_ok)
					l.add(" %s=%.2f/%.2f", h.type == game::kCharType_Rorschach ? "rage" : "charge", h.meter, h.meter_max);
			}
			else
				l.add(" | %s not found", i == 0 ? "Rorschach" : "NiteOwl");
		}
		l.add(" | time x%.2f*x%.2f%s invuln=%d passive=%d(%d, bosses skipped %d, hooks %s) "
			"meter=%d(full=%d, hooks %s, blocked rage %ld charge %ld grenade %ld armour %ld) "
			"bordello=%d lashes=A%ld/B%ld/nomatch%ld soft_lashes=%d(now %d, changed %ld) last_bordello='%s' crc=%s",
			s.time_mul_game, s.time_mul_editor, g_time_blocked_coop ? " (co-op: speed cheats ignored)" : "",
			(int)g_have.invuln, (int)(g_have.mood == 3), g_passive_count, g_passive_skipped_bosses, g_passive_hooks ? "on" : "off",
			(int)g_have.meter, (int)g_have.meter_full, g_meter_hooks ? "on" : "off", g_hk_rage_blocked, g_hk_elec_blocked,
			g_hk_grenade_blocked, g_hk_armour_blocked, (int)g_have.bordello, g_lash_hits_a, g_lash_hits_b, g_lash_nomatch,
			(int)(g_have.bordello && g_have.lash_soft), g_ls_soft_now, g_ls_patched, g_bordello_last_path,
			g_text_crc_ok ? "ok" : "DIFFERS");
		l.add(" d3_kept=%ld d3_bad_stream_flags=%ld", (long)g_cnt_h_kept, (long)g_cnt_badflags_s_d3); // 0.2.0-preview7 (MIN-14)
		l.emit();
	}
	{
		StatusLine l;
		l.add("STATUS dmg=you x%.2f partner x%.2f enemies x%.2f health x%.2f onehit=%d bosses=%d hook=%s "
			"(hits %ld changed %ld kills %ld) mood=%s unlock_all=%d partner_invuln=%d stats=%d scene=%d cp=%d tpq=%ld hk=%d",
			g_have.hero_taken, g_have.partner_taken, g_have.enemy_taken, g_have.enemy_health, (int)g_have.one_hit, (int)g_have.bosses,
			g_dmg_hooks ? "on" : "off", g_hk_dh_calls, g_hk_dh_scaled, g_hk_dh_kills,
			mood_name(g_have.mood), (int)g_have.unlock_all, (int)g_have.partner_invuln,
			(int)g_have.stats, s.scene_id, s.last_checkpoint, (long)g_eng_n, (int)g_hk_enabled);
		l.emit();
	}
	{
		char gm_pos[200];
		gm_positions(gm_pos, sizeof(gm_pos)); // 0.2.0-preview18
		StatusLine l;
		l.add("STATUS noatk=%d(live %ld, req %ld grant %ld counter %ld exec %ld) gamekill=%ld pair_skip=%ld "
			"kb=x%.1f(rag %d bosses %d live %ld hits %ld pushed %ld knocked %ld dropped %ld flung %ld kills %ld nofling %ld) void=%d(mode %d, rescues %d) pair_normal=%d "
			"vshuffle=%d(hook %d live %ld picks %ld random %ld fixed %ld; %s) olog=%d(hook %d copies %ld) dancers=%d(in data %d hidden %ld picks %ld) variants=%d(hidden %ld picks %ld seen %ld)",
			(int)(g_have.mood == 1), (long)g_noatk_live, (long)g_hk_na_req, (long)g_hk_na_grant, (long)g_hk_na_counter, (long)g_hk_na_exec,
			(long)g_hk_dh_gamekill, (long)g_hk_dh_pair_skip, g_have.knockback, (int)g_have.knock_ragdoll, (int)g_have.knock_bosses,
			(long)g_kb_live, (long)g_hk_gd_hits, (long)g_hk_gd_pushed, (long)g_hk_gd_knocked, (long)g_hk_gd_pose_dropped, (long)g_hk_gd_flung,
			(long)g_hk_gd_kills, (long)g_hk_gd_kill_nofling, g_have.void_rescue, g_have.void_mode, g_void_rescues,
			(int)g_have.pair_normal, (int)g_have.variant_shuffle, (int)g_gm_hook, (long)g_gm_live, (long)g_hk_gm_calls, (long)g_hk_gm_shuffled,
			(long)g_hk_gm_requested, gm_pos[0] ? gm_pos : "no outfit list seen", (int)g_of_want, (int)g_of_hook, (long)g_hk_of_calls,
			(int)g_have.bordello_dancers, (int)d3_dancers_in_data(), (long)g_gm_hide, (long)g_hk_gm_hidden, (int)g_have.bordello_variants,
			(long)g_gm_hide_var, (long)g_hk_gm_var_hidden, (long)g_hk_gm_var_seen);
		l.emit();
	}
	// 0.2.0-preview7 (review finding MIN-9): the five group lines come from their groups, in this order (camera, overlays, physics,
	// ai_heroes, misc: the last line of a STATUS record ends with selftest=)
	int (*const group_line[5])(char *, size_t) = { cam_status_line, ov_status_line, phys_status_line, ai_status_line, snd_status_line };
	for (int (*f)(char *, size_t) : group_line)
	{
		StatusLine l;
		l.len = f(l.b, sizeof(l.b));
		l.emit();
	}
}

static void undo_all(const Status &s, uintptr_t clm)
{
	invuln_undo(s, clm);
	if (g_have.partner_invuln)
		partner_invuln_undo(s);
	InterlockedExchange(&g_passive_live, 0);
	if (mind_mode(g_have.mood))
	{
		passive_undo(clm, mind_mode(g_have.mood));
		passive_log_summary(true);
	}
	InterlockedExchange(&g_noatk_live, 0); // preview5: the attack gates let everything through (the hooks stay until unload)
	if (g_have.mood == 1)
	{
		noatk_log_summary(true);
		wlog(lvl::info, "Enemies never attack OFF (the next attack request goes through as usual).");
	}
	g_want.invuln = g_have.invuln = false;
	g_want.partner_invuln = g_have.partner_invuln = false;
	g_want.mood = g_have.mood = 0;
	g_want.speed_on = g_have.speed_on = false;
	g_want.freeze_in_menu = g_have.freeze_in_menu = false;
	g_want.freeze_now = g_have.freeze_now = false;
	InterlockedExchange(&g_meter_live, 0);
	InterlockedExchange(&g_meter_partner_live, 0);
	if (g_have.meter)
	{
		meter_log_summary(true);
		wlog(lvl::info, "Infinite rage / charge OFF (the meters drain normally again).");
	}
	g_want.meter = g_have.meter = false;
	g_want.meter_full = g_have.meter_full = false;
	g_want.meter_partner = g_have.meter_partner = false;
	g_want.meter_armour = g_have.meter_armour = false;
	// v0.2 combat: sliders back to 1, boxes off, hook gate closed (the hook itself stays until unload)
	const bool combat_was = combat_active(g_have);
	g_want.hero_taken = g_have.hero_taken = g_want.partner_taken = g_have.partner_taken = 1.0f;
	g_want.enemy_taken = g_have.enemy_taken = g_want.enemy_health = g_have.enemy_health = 1.0f;
	g_want.one_hit = g_have.one_hit = g_want.bosses = g_have.bosses = false;
	dmg_sync();
	if (g_have.variant_shuffle)
		wlog(lvl::info, "Variant shuffle OFF (the game picks outfits in list order again).");
	g_want.variant_shuffle = g_have.variant_shuffle = false; // 0.2.0-preview18
	g_want.bordello_dancers = g_have.bordello_dancers = false; // 0.2.0-preview24 (held back again)
	g_want.bordello_variants = g_have.bordello_variants = true; // the default: allowed
	g_of_want = false; // 0.2.0-preview19
	InterlockedExchange(&g_gm_live, 0);
	if (combat_was)
	{
		dmg_log_summary(true);
		wlog(lvl::info, "Combat: damage taken x1.00 you, x1.00 AI partner, x1.00 enemies; enemy health x1.00; one-hit kills off; bosses off.");
	}
	g_dmg_dirty = false;
	// preview5: one-hit kills in paired moves off, knockback x1 / boxes off (the hook stays until unload, gate closed); void
	// rescue back to automatic (it then acts only while a protection is on, and every protection is off now); the launch
	// recorder (log only) and normal speed in paired moves (acts only above 1x) stay as they are
	g_want.onehit_in_pairs = g_have.onehit_in_pairs = false;
	dmg_sync();
	const bool kb_was = kb_active(g_have);
	g_want.knockback = g_have.knockback = 1.0f;
	g_want.knock_ragdoll = g_have.knock_ragdoll = g_want.knock_bosses = g_have.knock_bosses = false;
	kb_sync();
	if (kb_was)
	{
		kb_log_summary(true);
		wlog(lvl::info, "Knockback: x1.0, ragdoll on every hit off, bosses off.");
	}
	g_kb_dirty = false;
	if (g_have.void_rescue != 1)
		wlog(lvl::info, "Void rescue: back to automatic (acts only while invulnerability is on).");
	g_want.void_rescue = g_have.void_rescue = 1;
	g_void_pause_until = 0;
	g_void_pause_ent = 0;
	if (g_have.unlock_all)
		unlock_undo(s, clm, "");
	g_want.unlock_all = g_have.unlock_all = false;
	g_want.stats = g_have.stats = false;
	InterlockedExchange(&g_stats_live, 0);
	time_apply(s.game_mode, s.loading);
	if (g_have.bordello)
		bordello_set(false);
	g_want.bordello = g_have.bordello = false;
	// v0.2 boxes that only enable buttons or options, and the 0.1.x refill sub-box: off too ("every box"; the status-line
	// logger box in the Log section is left as it is)
	g_want.invuln_refill = g_have.invuln_refill = false;
	g_want.quick_jump = g_have.quick_jump = false;
	g_want.camera_notify = g_have.camera_notify = false;
	// profile (preview2 review fix): the save editor's file mode goes off too; "Back up automatically when the game starts"
	// and the second backup location stay as they are (safety features), as does the read-only SETTINGS.kpw view
	g_editor_file_mode = false;
	// saved settings not applied yet: the switch-off is final, they are not merged in later and the file gets 'all off'
	if (g_saved_pending)
	{
		g_saved.st = Settings();
		settings_drop_pending();
		wlog(lvl::info, "Undo all: the saved settings that were waiting are dropped too (the settings file is written with everything off).");
	}
	cam_undo_all(s); // 0.2.0-preview6 camera group: photo mode / first person stop, camera options off, probes off
	ov_undo_all();   // 0.2.0-preview6 overlays group: overlays off, statistics page / engine-log sites back this frame, probes off
	pg_undo_all();   // 0.2.0-preview6 physics group: patches restored, kick / gun / bodies / fly boxes off, noclip and gun end after the next update
	ai_undo_all(s);  // 0.2.0-preview6 ai_heroes group: practice / dance released after the next update, hero speed / scenes back, swap back, probes off
	ms_undo_all();   // 0.2.0-preview6 misc group: sound boxes off (1.0 sent where the factor is not 1), self-test / input test / probes stopped
	settings_sync_seen();
	lash_soft_step(clm, false); // soft eyelash edges: every remembered lash sheet set back before the line below
	wlog(lvl::info, "Undo all: every cheat switched off and the game's values put back.");
}

static void game_step_inner();

#ifdef WM_SELFTEST
// 0.2.0-preview7 OFFLINE TEST BUILD ONLY: duration of the last game_step in microseconds (QueryPerformanceCounter)
static volatile LONG g_test_step_us = 0;
extern "C" __declspec(dllexport) long wm_test_step_us() { return InterlockedCompareExchange(&g_test_step_us, 0, 0); }
#endif

static void game_step()
{
	if (!g_build_ok)
		return;
#ifdef WM_SELFTEST
	LARGE_INTEGER q0, q1, qf;
	QueryPerformanceCounter(&q0);
#endif
	rcache_begin_frame();
	game_step_inner();
	rcache_end_frame();
#ifdef WM_SELFTEST
	QueryPerformanceCounter(&q1);
	QueryPerformanceFrequency(&qf);
	if (qf.QuadPart)
		InterlockedExchange(&g_test_step_us, (LONG)((q1.QuadPart - q0.QuadPart) * 1000000 / qf.QuadPart));
#endif
}

// a hotkey restart was refused only by R8: the next single press of that hotkey within 3 s loads anyway
static void hk_r8_refused(int i)
{
	g_hk_r8_at[i] = GetTickCount64();
	g_hk_double_at[i] = 0;
	char name[48];
	binding_name(g_hk[i], name, sizeof(name));
	wlog(lvl::info, "Hotkey %s: a cutscene or scripted sequence holds the player; press %s once more within 3 s to load anyway.", name, name);
}

static void run_actions(const Status &s, uintptr_t clm)
{
	Act todo[16];
	int ntodo = 0;
	EnterCriticalSection(&g_queue_lock);
	ntodo = g_queue_len;
	memcpy(todo, g_queue, sizeof(Act) * (size_t)ntodo);
	g_queue_len = 0;
	LeaveCriticalSection(&g_queue_lock);
	for (int i = 0; i < ntodo; ++i)
	{
		const Act &a = todo[i];
		switch (a.kind)
		{
		case Action::log_status_now: log_status_line(s); break;
		case Action::undo_all: undo_all(s, clm); break;
		case Action::d3_verify: d3_verify_start(); break;
		case Action::skin_check: skin_check(); break;
		case Action::load_cp: load_request(s, 0, a.a, a.b); break;
		case Action::restart_cp:
			if (s.last_checkpoint > 0 && cp_find(s.last_checkpoint))
			{
				if (!load_request(s, 0, s.scene_id, s.last_checkpoint) && a.a == 1 && g_cp_r8_refused)
					hk_r8_refused(HK_RESTART_CP);
			}
			else
			{
				snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: no checkpoint of a Part 2 level reached yet.");
				wlog(lvl::warn, "Checkpoint select: refused (no checkpoint of a Part 2 level reached yet).");
			}
			break;
		case Action::restart_level:
			if (cp_level(s.scene_id))
			{
				if (!load_request(s, 1, s.scene_id, 0) && a.a == 1 && g_cp_r8_refused)
					hk_r8_refused(HK_RESTART_LEVEL);
			}
			else
			{
				snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: the current level is not known yet.");
				wlog(lvl::warn, "Checkpoint select: refused (the current level is not known yet).");
			}
			break;
		case Action::quick_jump: quick_jump(s, a.a); break;
		case Action::tp_save: tp_save(s, a.a); break;
		case Action::tp_go: tp_go(s, a.a, 0); break;
		case Action::tp_go_cp: tp_go(s, -1, a.a); break;
		case Action::stats_reset:
			stats_reset();
			wlog(lvl::info, "Session stats reset.");
			break;
		case Action::stats_log: stats_log_line(); break;
		case Action::apply_saved:
			if (g_saved.have && g_saved_pending)
				settings_apply_saved(" (button)");
			break;
		case Action::discard_saved:
			if (g_saved_pending)
			{
				g_saved = SavedFile();
				settings_drop_pending();
				wlog(lvl::info, "Settings: saved settings discarded; the file now holds what the menu shows.");
				ini_save("saved settings discarded");
			}
			break;
		case Action::reset_settings:
			undo_all(s, clm);
			settings_reset_all();
			ini_save("reset to defaults");
			break;
		case Action::prof_backup:
		case Action::prof_locate:
		case Action::prof_log_path:
		case Action::prof_restore:
		case Action::prof_restore_next:
		case Action::prof_run_pending:
		case Action::prof_cancel_pending:
		case Action::prof_apply:
			prof_action(a.kind, a.a, a.b);
			break;
		case Action::report: // 0.2.0-preview3: one fresh STATUS line first, then the snapshot and the worker
			report_pressed(s, a.a ? "hotkey" : "button");
			break;
		default: break;
		}
	}
}

static void game_step_inner()
{
	Status s;
	read_status(s);
	g_at_menu = s.game_mode == 4; // build 11 (ProjectLib g_iGameMode 4 = main menu, game.h)
	const uintptr_t clm = s.clm;
	const ULONGLONG now = GetTickCount64();
	{
		// 0.2.0-preview7 (MIN-14): a new load generation on every rising edge of 'loading' (the D3 hook keeps a header / stream pair
		// within one generation)
		static bool was_loading = false;
		if (s.loading && !was_loading)
			InterlockedIncrement(&g_load_gen);
		was_loading = s.loading;
	}
	if (g_reload_undo)
	{
		// build 8 (A1): first game step after a pinned reload: every value the previous load still owned goes back through the
		// normal undo paths (each one validates its target: same characterlib object, hero still in the list, enemy still active,
		// lash sheet still the remembered one). The speed follows in this step's time_apply (g_time_owned kept).
		g_reload_undo = false;
		invuln_undo(s, clm);
		if (g_partner_saved_n > 0)
			partner_invuln_undo(s);
		if (g_mind_saved_n > 0)
			passive_undo(clm, g_mind_saved_mode);
		if (g_ls_owned_n > 0)
			lash_soft_step(clm, false);
		wlog(lvl::info, "Reload: owned values put back.");
	}

	{
		// preview5: frame rate for the speed panel line (moving average of the 'present' interval)
		static LARGE_INTEGER last = {}, freq = {};
		LARGE_INTEGER q;
		if (!freq.QuadPart)
			QueryPerformanceFrequency(&freq);
		QueryPerformanceCounter(&q);
		if (last.QuadPart && freq.QuadPart)
		{
			const double dt = (double)(q.QuadPart - last.QuadPart) / (double)freq.QuadPart;
			if (dt > 0.0 && dt < 1.0)
				g_fps = g_fps * 0.9 + (1.0 / dt) * 0.1;
		}
		last = q;
	}
	if (s.lsc != g_level_lsc)
	{
		g_level_lsc = s.lsc;
		g_level_since = s.lsc ? now : 0;
		g_idle_woken_last = 0; // 0.2.0-preview19: a new load restarts the level's triggers
	}
	settings_scan_dirty();
	g_progress_cp = saved_progress_cp(s.game_mode);
	settings_first_frame(s);
	hotkeys_poll(s);
	run_actions(s, clm);
	report_wait_step(s); // 0.2.0-preview3 review fix: a report waiting for the profile to be idle
	report_poll(); // 0.2.0-preview3: the report result, once
	prof_frame(s); // 0.2.0-preview2 profile jobs, pending restore, automatic backup, panel views

	// switches: log every change once, then apply every frame
	// 0.2.0-preview6 review fix: the swap protection is an override OR-ed in here; g_want (the boxes, the settings file) is not changed
	const bool eff_invuln = g_want.invuln || g_ai_prot_on, eff_partner_invuln = g_want.partner_invuln || g_ai_prot_on;
	if (eff_invuln != g_have.invuln)
	{
		g_have.invuln = eff_invuln;
		if (!g_have.invuln)
			invuln_undo(s, clm);
		else
			wlog(lvl::info, "Invulnerability ticked (takes effect as soon as a level is running).");
	}
	if (g_want.invuln_refill != g_have.invuln_refill)
	{
		g_have.invuln_refill = g_want.invuln_refill;
		wlog(lvl::info, "Keep health full: %s.", g_have.invuln_refill ? "ON" : "OFF");
	}
	if (g_have.invuln)
		invuln_apply(s, clm);
	if (eff_partner_invuln != g_have.partner_invuln)
	{
		g_have.partner_invuln = eff_partner_invuln;
		if (!g_have.partner_invuln)
			partner_invuln_undo(s);
		else
			wlog(lvl::info, "AI partner invulnerable ON (m_tInvulnerable +0x6C kept at 1 on the AI partner only).");
	}
	if (g_have.partner_invuln)
		partner_invuln_apply(s);

	if (g_want.mood < 0 || g_want.mood > 3)
		g_want.mood = 0;
	if (g_want.mood != g_have.mood)
	{
		const int old = g_have.mood;
		if (mind_mode(old))
		{
			InterlockedExchange(&g_passive_live, 0);
			passive_undo(clm, mind_mode(old)); // a direct switch between modes runs the old mode's undo first
			passive_log_summary(true);
		}
		// 0.2.0-preview19 (TODO 1m): wake-ups the level sent while "ignore you (idle)" held the mood at 0. The mood value is put back,
		// but what the level's one-shot triggers set besides it is not, and switching to aggressive did not wake the next group
		// [measured: build 18, Bordello]: say so, the cure is a checkpoint restart
		if (mind_mode(old) == 1)
		{
			const LONG woke = (InterlockedCompareExchange(&g_hk_aggr_zeroed, 0, 0) + InterlockedCompareExchange(&g_hk_ai_zeroed, 0, 0)) - g_idle_wake0;
			g_idle_woken_last = woke > 0 ? woke : 0;
			if (woke > 0)
				wlog(lvl::warn, "Enemies ignore you OFF: the level woke enemies %ld time(s) while they were held idle; its scripts may now be stuck "
					"(enemies standing idle, the next group not coming): restart the checkpoint.", (long)woke);
		}
		if (mind_mode(g_want.mood) == 1)
			g_idle_wake0 = InterlockedCompareExchange(&g_hk_aggr_zeroed, 0, 0) + InterlockedCompareExchange(&g_hk_ai_zeroed, 0, 0), g_idle_woken_last = 0;
		if (old == 1)
		{
			InterlockedExchange(&g_noatk_live, 0);
			noatk_log_summary(true);
			wlog(lvl::info, "Enemies never attack OFF (the next attack request goes through as usual).");
		}
		g_have.mood = g_want.mood;
		if (g_have.mood == 3)
			wlog(lvl::info, "Passive enemies ON (ignore you, idle): m_iStateOfMind (+0x78) kept at 0 on every non-playable character.");
		else if (g_have.mood == 2)
			wlog(lvl::info, "Enemy mood: aggressive (m_iStateOfMind +0x78 kept at 1 on eligible enemies; bosses excluded).");
		else if (g_have.mood == 1)
			wlog(lvl::info, "Enemies never attack ON: attack requests, grants, counters and attack starts of eligible enemies are refused; "
				"they still chase, circle and follow the level's scripts (bosses excluded; off in the Tutorial level).");
		// 0.2.0-preview7 (review finding MIN-11): an install that failed (and was rolled back) is tried again the next time the mode
		// is chosen, not only once per load
		if (!mind_mode(g_have.mood) && !g_passive_hooks)
			g_passive_install_tried = false;
		if (g_have.mood != 1 && !g_noatk_hooks)
			g_noatk_install_tried = false;
		// first tick: install the three passive code hooks (all or none); they then stay until unload
		if (mind_mode(g_have.mood) && !g_passive_hooks && !g_passive_install_tried && g_feat_passive_ok)
		{
			g_passive_install_tried = true;
			passive_hooks_install();
		}
		// preview5: the four attack gates (all or none), the first time "never attack" is chosen
		if (g_have.mood == 1 && !g_noatk_hooks && !g_noatk_install_tried)
		{
			g_noatk_install_tried = true;
			if (g_feat_noatk_ok)
				noatk_hooks_install();
		}
	}
	InterlockedExchange(&g_passive_live, (mind_mode(g_have.mood) && g_passive_hooks) ? mind_mode(g_have.mood) : 0);
	if (mind_mode(g_have.mood))
	{
		passive_apply(s, clm, mind_mode(g_have.mood));
		passive_log_summary(false);
	}
	{
		const bool tutorial = s.scene_id == game::kSceneTutorial;
		InterlockedExchange(&g_noatk_live, (g_have.mood == 1 && g_noatk_hooks && !tutorial) ? 1 : 0);
		if (g_have.mood == 1 && tutorial && !g_noatk_tutorial_logged)
			wlog(lvl::info, "Enemies never attack: inactive in the Tutorial level (its lessons need incoming attacks).");
		g_noatk_tutorial_logged = g_have.mood == 1 && tutorial;
		if (g_noatk_hooks)
			noatk_log_summary(false);
	}
	// 0.2.0-preview18: variant shuffle; the hook is installed the first time the box is on and then stays until unload
	if (g_want.variant_shuffle != g_have.variant_shuffle)
	{
		g_have.variant_shuffle = g_want.variant_shuffle;
		if (g_have.variant_shuffle && !g_gm_hook && g_feat_gm)
			gm_hook_install();
		wlog(lvl::info, "Variant shuffle %s%s (outfit picks so far: %ld, %ld drawn at random, %ld asked for by the level).",
			g_have.variant_shuffle ? "ON" : "OFF", g_have.variant_shuffle && !g_gm_hook ? " but the hook is not installed (see above)" : "",
			(long)g_hk_gm_calls, (long)g_hk_gm_shuffled, (long)g_hk_gm_requested);
	}
	InterlockedExchange(&g_gm_live, (g_have.variant_shuffle && g_gm_hook) ? 1 : 0);
	// 0.2.0-preview24: dancer outfits. With dancer members in the data and the box off, the outfit hook holds them back (installed for that
	// even without the shuffle)
	if (g_want.bordello_dancers != g_have.bordello_dancers)
	{
		g_have.bordello_dancers = g_want.bordello_dancers;
		wlog(lvl::info, "Dancer outfits %s (%s). Applies to enemies spawned from now on.", g_have.bordello_dancers ? "allowed" : "held back",
			d3_dancers_in_data() ? "the Bordello data in use has them" : "the Bordello data in use has none: nothing to do");
	}
	{
		const bool hide = d3_dancers_in_data() && !g_have.bordello_dancers;
		if (hide && !g_gm_hook && g_feat_gm)
			gm_hook_install();
		InterlockedExchange(&g_gm_hide, (hide && g_gm_hook) ? 1 : 0);
	}
	// the outfit variants Dominatrix_11 .. _20 (variant tests 4 and 6): allowed by default; with validated Bordello data in use and the box
	// unticked, the outfit hook holds them back as it does the dancers (the hook goes in only then)
	if (g_want.bordello_variants != g_have.bordello_variants)
	{
		g_have.bordello_variants = g_want.bordello_variants;
		wlog(lvl::info, "Variants Dominatrix_11 .. _20 %s. Applies to enemies spawned from now on (members of that name seen in one outfit list so far: %ld).",
			g_have.bordello_variants ? "allowed" : "held back", (long)g_hk_gm_var_seen);
	}
	{
		const bool hide_v = g_d3_valid && !g_have.bordello_variants;
		if (hide_v && !g_gm_hook && g_feat_gm)
			gm_hook_install();
		InterlockedExchange(&g_gm_hide_var, (hide_v && g_gm_hook) ? 1 : 0);
	}
	// 0.2.0-preview19: outfit log (read only, session only); the call site stays retargeted until unload
	{
		static bool of_was = false;
		static bool of_tried = false;
		if ((g_of_want || g_have.ov_npc) && !g_of_hook && g_feat_of && !of_tried)
			of_tried = of_hook_install() || true; // the NPC overlay names outfits from it too; one try per session
		if (g_of_want != of_was)
			wlog(lvl::info, "Outfit log %s.", g_of_want ? (g_of_hook ? "ON: one line per spawning character" : "ON but not installed (see above)") : "OFF");
		of_was = g_of_want;
		InterlockedExchange(&g_of_live, (g_of_want && g_of_hook) ? 1 : 0);
		if (g_of_hook)
			of_drain();
	}

	if (g_want.meter != g_have.meter)
	{
		g_have.meter = g_want.meter;
		if (g_have.meter)
		{
			wlog(lvl::info, "Infinite rage / charge ON: decreases of Rorschach's rage (+0x134) and Nite Owl's charge (+0x12C) are "
				"blocked in the game's code (human heroes%s).", g_want.meter_partner ? " and the AI partner" : " only");
			// first tick: install the six code hooks (all or none); they then stay until unload
			if (!g_meter_hooks && !g_meter_install_tried && g_feat_meter_ok)
			{
				g_meter_install_tried = true;
				meter_hooks_install();
			}
		}
		else
		{
			InterlockedExchange(&g_meter_live, 0);
			meter_log_summary(true);
			wlog(lvl::info, "Infinite rage / charge OFF (the meters drain normally again).");
			if (!g_meter_hooks)
				g_meter_install_tried = false; // 0.2.0-preview7 (MIN-11): a failed install is tried again at the next tick
		}
	}
	if (g_want.meter_full != g_have.meter_full)
	{
		g_have.meter_full = g_want.meter_full;
		wlog(lvl::info, "Infinite rage / charge, also keep full (fallback, meter = max every frame): %s.", g_have.meter_full ? "ON" : "OFF");
	}
	if (g_want.meter_partner != g_have.meter_partner)
	{
		g_have.meter_partner = g_want.meter_partner;
		wlog(lvl::info, "Infinite rage / charge, also the AI partner: %s.", g_have.meter_partner ? "ON" : "OFF");
	}
	if (g_want.meter_armour != g_have.meter_armour)
	{
		g_have.meter_armour = g_want.meter_armour;
		wlog(lvl::info, "Keep Nite Owl's electric armour up: %s.", g_have.meter_armour ? "ON" : "OFF");
	}
	InterlockedExchange(&g_meter_partner_live, g_have.meter_partner ? 1 : 0);
	InterlockedExchange(&g_meter_live, (g_have.meter && g_meter_hooks) ? 1 : 0);
	if (g_have.meter)
	{
		meter_apply(s);
		meter_log_summary(false);
	}

	// preview5 (spec P 2.2 - 2.4): void rescue / launch recorder / pair-speed settings, then the per-frame step (before
	// time_apply, which reads g_pair_now)
	{
		Settings &w = g_want, &h = g_have;
		if (w.void_rescue < 0 || w.void_rescue > 2)
			w.void_rescue = 1;
		if (w.void_mode < 0 || w.void_mode > 1)
			w.void_mode = 0;
		if (w.void_rescue != h.void_rescue || w.void_mode != h.void_mode)
		{
			h.void_rescue = w.void_rescue, h.void_mode = w.void_mode;
			wlog(lvl::info, "Void rescue: %s; when it acts: %s.", h.void_rescue == 0 ? "OFF" : h.void_rescue == 1 ? "automatic (while invulnerability is on)" :
				"on (also without protection)", h.void_mode ? "let the game restart the checkpoint" : "put him back where he last stood");
		}
		if (w.launch_recorder != h.launch_recorder)
		{
			h.launch_recorder = w.launch_recorder;
			wlog(lvl::info, "Launch recorder: %s.", h.launch_recorder ? "ON" : "OFF");
		}
		if (w.pair_normal != h.pair_normal)
		{
			h.pair_normal = w.pair_normal;
			wlog(lvl::info, "Game speed: normal speed during counters, throws and finishers %s.", h.pair_normal ? "ON" : "OFF");
		}
		void_step(s);
	}

	// v0.2 game speed (spec A)
	if (g_want.speed_on != g_have.speed_on || (g_want.speed_on && g_want.speed != g_have.speed))
	{
		const bool was = g_have.speed_on;
		g_have.speed_on = g_want.speed_on;
		g_have.speed = g_want.speed;
		if (g_have.speed_on != was)
		{
			if (g_have.speed_on)
				wlog(lvl::info, "Game speed ON (SceneNode+0x2E0 = %.2f).", speed_clamp(g_have.speed));
			else
				wlog(lvl::info, "Game speed OFF (SceneNode+0x2E0 = 1.00).");
		}
		else
			g_speed_dirty = true; // slider moved: logged once when it settles (see below)
	}
	if (g_speed_dirty && !g_overlay_open)
	{
		g_speed_dirty = false;
		wlog(lvl::info, "Game speed set to %.2fx.", speed_clamp(g_have.speed));
	}
	if (g_want.freeze_in_menu != g_have.freeze_in_menu)
	{
		g_have.freeze_in_menu = g_want.freeze_in_menu;
		wlog(lvl::info, "Freeze while the ReShade menu is open: %s.", g_have.freeze_in_menu ? "ON" : "OFF");
	}
	if (g_want.freeze_now != g_have.freeze_now)
	{
		g_have.freeze_now = g_want.freeze_now;
		wlog(lvl::info, "Freeze the game now: %s.", g_have.freeze_now ? "ON" : "OFF");
	}
	time_apply(s.game_mode, s.loading);
	phys_watch();

	// v0.2 combat (spec B)
	{
		Settings &w = g_want, &h = g_have;
		w.hero_taken = clampf(w.hero_taken, 0.0f, 4.0f, 1.0f);
		w.partner_taken = clampf(w.partner_taken, 0.0f, 4.0f, 1.0f);
		w.enemy_taken = clampf(w.enemy_taken, 0.1f, 10.0f, 1.0f);
		w.enemy_health = clampf(w.enemy_health, 0.25f, 8.0f, 1.0f);
		if (w.hero_taken != h.hero_taken || w.partner_taken != h.partner_taken || w.enemy_taken != h.enemy_taken ||
			w.enemy_health != h.enemy_health || w.one_hit != h.one_hit || w.bosses != h.bosses || w.onehit_in_pairs != h.onehit_in_pairs)
		{
			h.hero_taken = w.hero_taken, h.partner_taken = w.partner_taken, h.enemy_taken = w.enemy_taken;
			h.enemy_health = w.enemy_health, h.one_hit = w.one_hit, h.bosses = w.bosses, h.onehit_in_pairs = w.onehit_in_pairs;
			g_dmg_dirty = true;
			// first time an option leaves its default: install the hook (it then stays until unload)
			if (combat_active(h) && !g_dmg_hooks && !g_dmg_install_tried)
			{
				g_dmg_install_tried = true;
				if (g_feat_dmg_ok)
					dh_hook_install();
				if (!g_dmg_hooks)
					g_dmg_install_tried = false; // build 8 (review B4): a failed (rolled-back) install is tried again at the next change, as the meter hooks do
			}
		}
		if (g_dmg_dirty && !g_overlay_open)
		{
			g_dmg_dirty = false;
			wlog(lvl::info, "Combat: damage taken x%.2f you, x%.2f AI partner, x%.2f enemies; enemy health x%.2f; one-hit kills %s%s; bosses %s.",
				h.hero_taken, h.partner_taken, h.enemy_taken, h.enemy_health, h.one_hit ? "on" : "off",
				h.one_hit ? (h.onehit_in_pairs ? " (also in paired moves)" : " (not in paired moves)") : "", h.bosses ? "on" : "off");
		}
		dmg_sync();
		if (g_dmg_hooks)
			dmg_log_summary(false);
	}
	// preview5 enemy knockback (spec P 3)
	{
		Settings &w = g_want, &h = g_have;
		w.knockback = clampf(w.knockback, 1.0f, 20.0f, 1.0f);
		if (w.knockback != h.knockback || w.knock_ragdoll != h.knock_ragdoll || w.knock_bosses != h.knock_bosses)
		{
			h.knockback = w.knockback, h.knock_ragdoll = w.knock_ragdoll, h.knock_bosses = w.knock_bosses;
			g_kb_dirty = true;
			// first time it leaves its default: install the hook (it then stays until unload) and the post-update queue
			if (kb_active(h) && !g_kb_hooks && !g_kb_install_tried)
			{
				g_kb_install_tried = true;
				if (g_feat_kb_ok && gd_hook_install() && !eng_hook_install())
					wlog(lvl::warn, "Knockback: the post-update queue is not available (%s); no safe ragdoll collision, and enemies thrown out of the "
						"level are not handed to the game.", g_tp_feat_msg);
				if (!g_kb_hooks)
					g_kb_install_tried = false; // build 8 (review B4): tried again at the next change
			}
		}
		if (g_kb_dirty && !g_overlay_open)
		{
			g_kb_dirty = false;
			wlog(lvl::info, "Knockback: x%.1f, ragdoll on every hit %s, bosses %s.", h.knockback, h.knock_ragdoll ? "on" : "off", h.knock_bosses ? "on" : "off");
		}
		kb_sync();
		if (g_kb_hooks)
		{
			kb_present(s);
			kb_log_summary(false);
		}
	}
	if (g_want.unlock_all != g_have.unlock_all)
	{
		g_have.unlock_all = g_want.unlock_all;
		if (!g_have.unlock_all)
			unlock_undo(s, clm, "");
	}
	if (g_have.unlock_all)
		unlock_apply(s, clm);

	// v0.2 session stats (spec A part 2)
	if (g_want.stats != g_have.stats)
	{
		g_have.stats = g_want.stats;
		if (g_have.stats && !g_stats_hook && !g_stats_install_tried)
		{
			g_stats_install_tried = true;
			if (g_feat_stats_ok && stats_hook_install())
				stats_reset();
			if (!g_stats_hook)
				g_stats_install_tried = false; // build 8 (review B4): tried again at the next change
		}
		wlog(lvl::info, "Session stats: counting %s.", g_have.stats && g_stats_hook ? "ON" : "OFF");
	}
	InterlockedExchange(&g_stats_live, (g_have.stats && g_stats_hook) ? 1 : 0);
	g_have.quick_jump = g_want.quick_jump;
	g_have.partner_mode = g_want.partner_mode;
	g_have.camera_notify = g_want.camera_notify;
	g_have.last_level = g_want.last_level;

	if (g_want.bordello != g_have.bordello)
	{
		g_have.bordello = g_want.bordello;
		bordello_set(g_have.bordello);
		if (g_have.bordello && !g_hook_installed && !g_lash_installed && !g_d3_want)
		{
			g_want.bordello = g_have.bordello = false; // nothing could be installed (logged)
			InterlockedExchange(&g_bordello_on, 0);
		}
	}
	if (g_have.bordello && g_d3_retry_at && GetTickCount64() >= g_d3_retry_at)
		d3_on_tick(); // validation found the game not ready yet (logged); try again
	if (!g_have.bordello)
		g_d3_retry_at = 0;
	d3_menu_tick(); // build 11
	d3_report(g_have.bordello);
	lash_nomatch_note(); // 0.2.0-preview7 (MIN-6)
	if (g_want.lash_soft != g_have.lash_soft)
	{
		g_have.lash_soft = g_want.lash_soft;
		wlog(lvl::info, "Soft eyelash edges: %s.", g_have.lash_soft ? "ON (with the Bordello box)" : "OFF");
	}
	lash_soft_step(clm, g_have.bordello && g_have.lash_soft && g_feat_lash_ok);

	// v0.2 navigation: follow-up of loads, results of the post-update queue, panel snapshot
	load_watch_tick();
	eng_report(s);
	cam_present(s); // 0.2.0-preview6 camera group (cam_game.h)
	ov_present(s);  // 0.2.0-preview6 overlays group (ov_game.h)
	pg_present(s);  // 0.2.0-preview6 physics group (phys_game.h)
	ai_present(s);  // 0.2.0-preview6 ai_heroes group (ai_game.h)
	ms_present(s);  // 0.2.0-preview6 misc group (misc_game.h): sound toggles, probes M1 / M2, the self-test report's log line
	{
		SceneObjs o;
		char why[200];
		g_nav_ready = scene_ready(s.game_mode, o, why, sizeof(why)) && !g_load_watch.active;
		snprintf(g_nav_why, sizeof(g_nav_why), "%s", g_nav_ready ? "" : g_load_watch.active ? "a load is being watched" : why);
	}

	if (g_want.logger != g_have.logger)
	{
		g_have.logger = g_want.logger;
		wlog(lvl::info, "Status logging (one line per second): %s.", g_have.logger ? "ON" : "OFF");
		g_last_status_log = 0;
	}
	if (g_have.logger)
	{
		if (now - g_last_status_log >= 1000)
		{
			g_last_status_log = now;
			log_status_line(s);
		}
	}

	// v0.2 settings file: when the overlay closes, 2 s after a hotkey toggle, after a teleport slot save
	ini_poll(); // 0.2.0-preview7 (NIT-8): the writer thread's result (log line, panel text), then a save that waited for it
	if (g_ini_save_req)
	{
		g_ini_save_req = false;
		ini_save("menu closed");
	}
	if (g_ini_save_at && now >= g_ini_save_at)
	{
		g_ini_save_at = 0;
		ini_save("hotkey");
	}
	if (g_ini_dirty_slots)
	{
		g_ini_dirty_slots = false;
		ini_save("teleport slot saved");
	}
	// crash guard: once a level has run normally long enough with the options in effect, clean_exit=1
	{
		bool alive = false;
		for (const Hero &h : s.hero)
			alive |= h.found && h.health > 0.0f;
		const bool running = s.clm && s.level_loaded && !s.loading && alive && s.game_mode >= 1 && s.game_mode <= 3;
		ULONGLONG dt = g_clean_last_tick ? now - g_clean_last_tick : 0;
		if (dt > 250)
			dt = 250; // a long gap (load, minimised) does not count
		g_clean_last_tick = now;
		if (!g_clean_flag && running && (!g_saved_pending || g_saved.clean_exit))
			g_clean_run_ms += dt;
		if (!g_clean_flag && g_clean_run_ms >= g_clean_need_ms)
		{
			g_clean_run_ms = 0;
			ini_save("ran normally", CleanMode::proven); // 0.2.0-preview7 (NIT-8): logs "... clean_exit=1 written." once it is written
		}
		// build 13: back at the main menu after the options ran in a level (any time) also proves them: this game never calls
		// AddonUninit at exit [measured], so a quit from the main menu would otherwise count as "did not end normally"
		// 0.2.0-preview15 (review NIT-4): only after at least 10 s in the level (or the full time, if that is shorter), so a short
		// visit that crashes on the way back is not taken as proof
		static int s_prev_mode = -1;
		const ULONGLONG menu_need = g_clean_menu_ms < g_clean_need_ms ? g_clean_menu_ms : g_clean_need_ms;
		if (s.game_mode == 4 && s_prev_mode >= 1 && s_prev_mode <= 3 && !g_clean_flag && g_clean_run_ms > 0 && g_clean_run_ms < menu_need &&
			(!g_saved_pending || g_saved.clean_exit))
			wlog(lvl::info, "Settings: back at the main menu after %.1f s in a level with these options; not counted yet (%.1f s needed).",
				g_clean_run_ms / 1000.0, menu_need / 1000.0);
		if (s.game_mode == 4 && s_prev_mode >= 1 && s_prev_mode <= 3 && !g_clean_flag && g_clean_run_ms >= menu_need && g_clean_run_ms > 0 &&
			(!g_saved_pending || g_saved.clean_exit))
		{
			wlog(lvl::info, "Settings: back at the main menu after %.0f s in a level with these options; they count as fine.", g_clean_run_ms / 1000.0);
			g_clean_run_ms = 0;
			ini_save("back at the main menu", CleanMode::proven);
		}
		if (s.game_mode >= 1)
			s_prev_mode = s.game_mode;
	}

	read_status(g_status); // after our writes, so the panel shows the values the next update will see
}

void on_present(reshade::api::command_queue *queue, reshade::api::swapchain *, const reshade::api::rect *,
	const reshade::api::rect *, uint32_t, const reshade::api::rect *)
{
	crash_present_tick();                                     // 0.2.0-preview11 hang watchdog heartbeat
	CrashPhase phase("present: misc group self-test frames"); // 0.2.0-preview11 crash logger
	ms_on_present(queue); // 0.2.0-preview6 misc group: self-test frames (depth counters, the experimental depth sample), probe M2
	crash_phase("present: the add-on's game step (settings applied, status read)");
	game_step();
}

// 0.2.0-preview15 (review MAJOR-3): the game is quitting or re-creating its device: the hang watchdog rests until the next frame,
// so a slow shutdown is never suspended and dumped. A resize (device reset) keeps it on.
void on_destroy_swapchain(reshade::api::swapchain *, bool resize)
{
	if (!resize)
		crash_watchdog_rest("ReShade reports the game's swap chain going away (quitting or re-creating the device)");
}

void on_destroy_device(reshade::api::device *)
{
	crash_watchdog_rest("ReShade reports the game's device going away (quitting or re-creating the device)");
}

bool on_open_overlay(reshade::api::effect_runtime *, bool open, reshade::api::input_source)
{
	if (g_overlay_open && !open)
	{
		g_ini_save_req = true;  // write the settings file if anything persisted changed
		g_hk_suppress = true;   // the key that closed the overlay is not a hotkey press
	}
	g_overlay_open = open;
	return false; // never block the overlay
}
