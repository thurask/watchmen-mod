// report.cpp - Watchmen Menu: 'Send logs (make a report folder)'. 0.2.0-preview7 (review finding MIN-7): one translation unit of
// the split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "report.h"
#include "ai_game.h"
#include "frame.h"
#include "misc_game.h"
#include "ov_game.h"
#include "phys_game.h"
#include "profile_game.h"
#include "settings.h"

// =====================================================================================================
// 0.2.0-preview3 "Send logs (make a report folder)" (report_fs.h). The button / hotkey queues Action::report; the game
// thread writes one fresh STATUS line and a text snapshot (options, state, patches, counters: plain reads of the add-on's
// own variables and of the Status just read) and starts ONE add-on worker thread that does all file work. One at a
// time; the panel shows "working..." until the worker is done. With an unsupported build (no per-frame event) the
// overlay starts it directly with a snapshot that says so; no game memory is read then.
// =====================================================================================================
// (g_reshade_module is defined next to g_addon_module: 0.2.0-preview6 misc group uses it earlier)
CRITICAL_SECTION g_rep_lock;
static rep::Input g_rep_in;
static rep::Result g_rep_res;
rep::Progress g_rep_prog;
HANDLE g_rep_thread = nullptr;
volatile LONG g_rep_state = 0;   // 0 idle, 1 running, 2 finished (not shown yet), 3 result shown
char g_rep_msg[1400] = "";        // the panel line ("Report saved: <folder> ...")
int g_rep_level = 0;              // 0 normal, 1 yellow, 2 red
char g_rep_folder8[MAX_PATH * 4] = "";
wchar_t g_rep_folder[1100] = L"";  // for "Open folder" (empty: no folder to open)
// review fix: a press while the game is saving or loading the profile waits (on the game thread, a few frames) until it
// is idle, so that the two .kpw files are read between saves; after kRepWaitMs the worker copies them (change check)
static constexpr ULONGLONG kRepWaitMs = 5000;
ULONGLONG g_rep_wait_until = 0;   // 0 = not waiting
std::string g_rep_wait_state;
static const char *g_rep_wait_how = "button";
#ifdef WM_SELFTEST
static volatile LONG g_test_rep_hold = 0; // offline test: the worker waits before it starts while this is 1
extern "C" __declspec(dllexport) void wm_test_report_hold(int on) { InterlockedExchange(&g_test_rep_hold, on ? 1 : 0); }
// offline test: the free / total bytes the report's free-space check sees (-1 = the real drive; -2 = the call fails)
extern "C" __declspec(dllexport) void wm_test_report_free(long long free_b, long long total_b) { rep::g_fault_free = free_b; rep::g_fault_total = total_b; }
#endif

static void sadd(std::string &t, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
// 0.2.0-preview7 (MAJ-1, the same bug class): a line longer than the stack buffer was cut at 1599 characters without a sign
// [code]; it is now formatted again into a string of the right size (game thread: allocation is fine here)
static void sadd(std::string &t, const char *fmt, ...)
{
	char b[1600];
	va_list a, a2;
	va_start(a, fmt);
	va_copy(a2, a);
	const int n = vsnprintf(b, sizeof(b), fmt, a);
	va_end(a);
	if (n >= (int)sizeof(b))
	{
		std::string big((size_t)n + 1, '\0');
		vsnprintf(&big[0], big.size(), fmt, a2);
		big.resize((size_t)n);
		t += big;
	}
	else if (n > 0)
		t += b;
	va_end(a2);
	t += "\r\n";
}

#ifdef WM_SELFTEST
// 0.2.0-preview7 OFFLINE TEST BUILD ONLY: one report line of n characters; returns the length sadd appended (n + 2 for CR LF)
extern "C" __declspec(dllexport) long wm_test_sadd(int n)
{
	std::string t, x((size_t)(n > 0 ? n : 0), 'x');
	sadd(t, "%s", x.c_str());
	return (long)t.size();
}
#endif

// full module path without the MAX_PATH limit
std::wstring module_path(HMODULE m)
{
	std::wstring p(512, L'\0');
	for (;;)
	{
		const DWORD n = GetModuleFileNameW(m, &p[0], (DWORD)p.size());
		if (n == 0)
			return std::wstring();
		if (n < p.size())
		{
			p.resize(n);
			return p;
		}
		if (p.size() >= 32768)
			return std::wstring();
		p.resize(p.size() * 2);
	}
}

static const char *yn(bool b) { return b ? "yes" : "no"; }

// game thread: everything the report needs from the add-on's state (no game memory beyond the Status just read)
static std::string report_state_text(const Status &s)
{
	std::string t;
	const char *lv = scene_name(s.scene_id);
	sadd(t, "Game mode: %d (%s); level: %d (%s); last checkpoint: %d; level loaded: %s; loading: %s; scene node: %s",
		s.game_mode, game_mode_name(s.game_mode), s.scene_id, lv ? lv : "unknown", s.last_checkpoint, yn(s.level_loaded), yn(s.loading), yn(s.scene));
	sadd(t, "Profile state: %s%s%s", prof_state_name(g_pg), g_pg.why[0] ? " - " : "", g_pg.why);
	for (int i = 0; i < 2; ++i)
	{
		const Hero &h = s.hero[i];
		if (!h.found)
		{
			sadd(t, "%s: not found", i == 0 ? "Rorschach" : "Nite Owl");
			continue;
		}
		sadd(t, "%s: %s, health %.1f / %.0f, position (%.2f, %.2f, %.2f)%s, %s %.2f / %.2f, physics state %d", i == 0 ? "Rorschach" : "Nite Owl",
			h.human ? "player" : h.partner ? "AI partner" : "AI opponent", h.health, h.max_health, h.pos[0], h.pos[1], h.pos[2], h.pos_ok ? "" : " (not read)",
			h.type == game::kCharType_Rorschach ? "rage" : "charge", h.meter_ok ? h.meter : -1.0f, h.meter_ok ? h.meter_max : -1.0f, (int)h.phys_state);
	}
	sadd(t, "Time multipliers: game x%.2f, editor x%.2f; add-on speed target x%.2f (%s)%s", s.time_mul_game, s.time_mul_editor, g_time_last_target,
		g_time_owned ? "applied" : "not applied", g_time_blocked_coop ? "; co-op: speed / freeze ignored" : "");
	sadd(t, "Code section CRC32: 0x%08X (%s)", g_text_crc, g_text_crc_ok ? "matches the reference exe" : "DIFFERS from the reference exe");
	sadd(t, "Address space: %s", g_exe_laa ? "large-address-aware exe (4 GB on 64-bit Windows)" : "2 GB (the exe is not large-address-aware)");

	// options: every field that differs from its default, the session-only ones, the file switches
	{
		const Settings d;
		std::string on;
		char v[64];
		for (const FieldDef &f : kFields)
			if (!field_eq(g_want, d, f))
			{
				field_text(g_want, f, v, sizeof(v));
				on += on.empty() ? "" : ", ";
				on += std::string(f.sec) + "." + f.key + "=" + v;
			}
		if (g_want.unlock_all)
			on += on.empty() ? "unlock_all=1 (session only)" : ", unlock_all=1 (session only)";
		if (g_want.freeze_now)
			on += on.empty() ? "freeze_now=1 (hotkey freeze)" : ", freeze_now=1 (hotkey freeze)";
		sadd(t, "Options on (boxes ticked, sliders not at default): %s", on.empty() ? "none" : on.c_str());
		bool differs = false;
		for (const FieldDef &f : kFields)
			differs |= !field_eq(g_want, g_have, f);
		if (differs)
			sadd(t, "  (some options are not applied yet: the game thread applies them in its next steps)");
	}
	sadd(t, "Settings file: restore_on_start=%d, bordello_early=%d, saved settings waiting=%s, unclean-start banner=%s, applied this session=%s, last write: %s",
		g_restore_on_start ? 1 : 0, g_bordello_early ? 1 : 0, yn(g_saved_pending), yn(g_unclean_banner), yn(g_settings_applied), g_ini_msg[0] ? g_ini_msg : "none");
	{
		std::string hk;
		char a[48], b[48];
		for (int i = 0; i < HK_COUNT; ++i)
			if (g_hk[i].vk != kHk[i].def.vk || g_hk[i].mods != kHk[i].def.mods)
			{
				binding_name(g_hk[i], a, sizeof(a));
				binding_name(kHk[i].def, b, sizeof(b));
				hk += hk.empty() ? "" : "; ";
				hk += std::string(kHk[i].label) + ": " + (a[0] ? a : "unbound") + " (default " + (b[0] ? b : "unbound") + ")";
			}
		sadd(t, "Hotkeys: %s; changed from the defaults: %s", g_hk_enabled ? "enabled" : "DISABLED", hk.empty() ? "none" : hk.c_str());
	}
	sadd(t, "Profile settings: profile_dir=%s, backup_on_start=%d, editor_file_mode=%d, backup_copy=%d, backup_copy_dir=%s", g_prof_ini_dir8,
		g_backup_on_start ? 1 : 0, g_editor_file_mode ? 1 : 0, g_backup_copy ? 1 : 0, g_backup_copy_dir8);
	sadd(t, "Profile: folder %s (%s); features %s; last message: %s", g_ploc.ok ? g_ploc.dir8 : "not found", g_ploc.msg, g_prof_feat_msg,
		g_prof_msg[0] ? g_prof_msg : "none");

	sadd(t, "Start-up feature check: eyelashes %s, passive hooks %s, Dominatrix_3 loader %s, rage/charge hooks %s, physics indicator %s, combat hook %s, "
		"stats hook %s, checkpoint select %s, quick jump %s, teleport %s (%s), camera %s, unlock all %s, profile %s (main-menu reload / editor %s)",
		g_feat_lash_ok ? "ok" : "OFF", g_feat_passive_ok ? "ok" : "OFF", g_feat_d3_ok ? "ok" : "OFF", g_feat_meter_ok ? "ok" : "OFF",
		g_feat_phys_ok ? "ok" : "OFF", g_feat_dmg_ok ? "ok" : "OFF", g_feat_stats_ok ? "ok" : "OFF", g_feat_cp_ok ? "ok" : "OFF",
		g_feat_qj_ok ? "ok" : "OFF", g_feat_tp_ok ? "ok" : "OFF", g_tp_feat_msg, g_feat_tp_cam_ok ? "ok" : "OFF", g_feat_ability_ok ? "ok" : "OFF",
		g_feat_prof_ok ? "ok" : "OFF", g_feat_prof_eng_ok ? "ok" : "OFF");
	sadd(t, "Code patches installed now:");
	sadd(t, "  Fragment::ReadHeader slot 0xA35F44 (Bordello watch / patch): %s", yn(g_hook_installed));
	sadd(t, "  VertexBuffer_Dx9::ReadStream slot 0x9ED248 (eyelashes): %s", yn(g_lash_installed));
	sadd(t, "  passive / aggressive enemies hooks 0x677F3F, 0x852A28, 0x726216: %s (%s)", yn(g_passive_hooks), g_passive_hook_msg);
	sadd(t, "  rage / charge hooks (6 sites 0x691139 ... 0x6A71AA): %s (%s)", yn(g_meter_hooks), g_meter_hook_msg);
	sadd(t, "  DecreaseHealth entry 0x695632 (combat): %s (%s)", yn(g_dmg_hooks), g_dmg_msg);
	sadd(t, "  DecreaseHealth exit 0x696203 (session stats): %s (%s)", yn(g_stats_hook), g_stats_msg);
	sadd(t, "  never-attack gates 0x6E5CA7, 0x600246, 0x68FE34, 0x68B351: %s, live %ld (%s)", yn(g_noatk_hooks), (long)g_noatk_live, g_noatk_msg);
	sadd(t, "  give_damage entry 0x691B10 (knockback): %s, live %ld (%s)", yn(g_kb_hooks), (long)g_kb_live, g_kb_msg);
	sadd(t, "  SceneNode::Update slot 0x9FD310 (teleport / quick jump / profile commands): %s", yn(g_eng_hook));
	sadd(t, "  Dominatrix_3 detour 0x440E45: %s, armed %ld, latch %ld (%s)", yn(g_d3_installed), (long)g_d3_armed, (long)g_d3_latch, g_d3_msg);
	sadd(t, "  unlock all abilities applied: %s%s%s", yn(g_unlock_applied), g_unlock_msg[0] ? " - " : "", g_unlock_msg);
	sadd(t, "Counters:");
	sadd(t, "  enemy mood: passive now %d (bosses skipped %d); SetAggressive calls %ld zeroed %ld; SetAIState calls %ld zeroed %ld; Evaluate filtered %ld; "
		"aggressive woken %ld forced %ld", g_passive_count, g_passive_skipped_bosses, (long)g_hk_aggr_calls, (long)g_hk_aggr_zeroed, (long)g_hk_ai_calls,
		(long)g_hk_ai_zeroed, (long)g_hk_eval_filtered, (long)g_hk_ai_woken, (long)g_hk_eval_forced);
	sadd(t, "  rage / charge: rage calls %ld blocked %ld; charge calls %ld blocked %ld; grenade blocked %ld; armour blocked %ld", (long)g_hk_rage_calls,
		(long)g_hk_rage_blocked, (long)g_hk_elec_calls, (long)g_hk_elec_blocked, (long)g_hk_grenade_blocked, (long)g_hk_armour_blocked);
	sadd(t, "  session stats: hits dealt %ld, damage dealt %.2f, knockouts %ld, hits taken %ld, damage taken %.2f, downed %ld, partner hits %ld, "
		"partner damage %.2f, partner knockouts %ld, other knockouts %ld, calls %ld", (long)g_st_hits_dealt, g_st_dmg_dealt / 100.0, (long)g_st_kos,
		(long)g_st_hits_taken, g_st_dmg_taken / 100.0, (long)g_st_downed, (long)g_st_partner_hits, g_st_partner_dmg / 100.0, (long)g_st_partner_kos,
		(long)g_st_other_kos, (long)g_st_calls);
	sadd(t, "  combat hook: calls %ld, scaled %ld, one-hit kills %ld, bosses skipped %ld, game kills passed %ld, paired hits left normal %ld",
		(long)g_hk_dh_calls, (long)g_hk_dh_scaled, (long)g_hk_dh_kills, (long)g_hk_dh_boss_skip, (long)g_hk_dh_gamekill, (long)g_hk_dh_pair_skip);
	sadd(t, "  never attack: requests refused %ld, grants refused %ld, counters refused %ld, attack starts refused %ld", (long)g_hk_na_req,
		(long)g_hk_na_grant, (long)g_hk_na_counter, (long)g_hk_na_exec);
	sadd(t, "  knockback: calls %ld, hits %ld, pushed %ld, knocked down %ld, flung %ld, paired %ld, safe collision %ld (skipped %ld), handed %ld, "
		"put back %ld, below KillNode %ld, stale cleared %ld; pose replaced by the game %ld; kills %ld (without the death fling %ld)", (long)g_hk_gd_calls,
		(long)g_hk_gd_hits, (long)g_hk_gd_pushed, (long)g_hk_gd_knocked, (long)g_hk_gd_flung, (long)g_hk_gd_paired, (long)g_hk_gd_safe,
		(long)g_hk_gd_safe_skipped, g_kb_handed, g_kb_back, g_kb_below, g_kb_stale, (long)g_hk_gd_pose_dropped, (long)g_hk_gd_kills,
		(long)g_hk_gd_kill_nofling);
	sadd(t, "  void rescue: rescues %d, refused %d, game restarts allowed %d; KillNode %s %.2f; launch recorder dumps %d; game time %.2f; "
		"paired move now %s; '%s'", g_void_rescues, g_void_refused, g_void_restarts, g_kill_ok ? "y" : "none", g_kill_ok ? g_kill_y : 0.0f,
		g_rec_dumps, g_gt_now, yn(g_pair_now), g_void_msg);
	sadd(t, "  eyelashes restored: table A %ld, table B %ld, no match %ld (%s)", (long)g_lash_hits_a, (long)g_lash_hits_b, (long)g_lash_nomatch, g_lash_msg);
	sadd(t, "  soft eyelash edges (0.1.4): %s; sheets made soft %ld, set back %ld, left alone %ld, remembered %d (%s)",
		g_have.bordello && g_have.lash_soft ? "on" : "off", g_ls_patched, g_ls_restored, g_ls_refused, g_ls_owned_n, g_ls_msg);
	sadd(t, "  Bordello in-memory patch: applied %ld, already present %ld, refused %ld; last Bordello load: %s", (long)g_bordello_patched, (long)g_bordello_already, (long)g_bordello_refused, g_bordello_last_path);
	sadd(t, "  Dominatrix_3: header opens %ld from the D3 file / %ld from game.naz, stream opens %ld / %ld, bad flags %ld; SHA-256 check: %s",
		(long)g_cnt_h_d3, (long)g_cnt_h_orig, (long)g_cnt_s_d3, (long)g_cnt_s_orig, (long)g_cnt_badflags,
		g_d3_verify_state == 0 ? "not run" : g_d3_verify_state == 1 ? "running" : g_d3_verify_msg);
	sadd(t, "  Dominatrix_3: header re-opens within one load that kept the latch %ld, stream opens with unexpected flags while "
		"the D3 header was in use %ld, load generation %ld", (long)g_cnt_h_kept, (long)g_cnt_badflags_s_d3, (long)g_load_gen);
	if (g_d3_valid && g_d3_defect)
		sadd(t, "  Dominatrix_3 data: KNOWN DEFECTIVE: %s; %s", g_d3_defect->name, kD3DefectLine);
	sadd(t, "  engine queue: update calls %ld, teleports ok %ld refused %ld, queued now %ld", (long)g_hk_upd_calls, (long)g_hk_tp_ok, (long)g_hk_tp_refused,
		(long)g_eng_n);
	// 0.2.0-preview6 camera group
	sadd(t, "Camera: features %s; hook %s; photo mode %s, first person %s%s%s; FOV x%.2f %s; shake %s, recoil %s, roll %s; finisher shots %s (held on %d, "
		"started anyway %ld); distance x%.2f %s (%d entries)", g_cam_feat_msg, g_eng_hook ? (InterlockedCompareExchange(&g_cam_live, 0, 0) ? "running" : "idle") :
		"not installed", g_photo_st == CamSt::off ? "off" : "ON", g_fp_st == CamSt::off ? "off" : "ON", g_fp_handed_logged ? " (game has the camera: " : "",
		g_fp_handed_logged ? g_fp_handed_logged : "", g_want.fov_mul, g_want.fov_on ? "on" : "off", g_want.shake_off ? "off" : "on",
		g_want.recoil_off ? "off" : "on", g_want.roll_off ? "off" : "on", g_want.cuts_off ? "OFF" : "on", g_cut_held, (long)g_cut_seen_active, g_want.dist_mul,
		g_want.dist_on ? "on" : "off", g_dist_n);
	sadd(t, "  camera counters: pre %ld, post %ld, writes %ld, put back %ld, other writer %ld, insane skipped %ld, FOV writes %ld, head bone fallbacks %ld, "
		"visibility calls %ld (skipped, entity gone %ld), steering writes %ld (again before the update %ld); threads pre %lu post %lu present %lu", (long)g_cam_pre_calls, (long)g_cam_post_calls, (long)g_cam_writes,
		(long)g_cam_restores, (long)g_cam_foreign, (long)g_cam_insane, (long)g_cam_fov_writes, (long)g_cam_bone_fail, (long)g_cam_vis_calls, (long)g_cam_vis_stale,
		(long)g_cam_steer_writes, (long)g_cam_steer_pre, (unsigned long)g_cam_tid_pre, (unsigned long)g_cam_tid_post, (unsigned long)g_cam_tid_present);
	t += ov_report_text(); // 0.2.0-preview6 overlays group
	t += pg_report_text(); // 0.2.0-preview6 physics group
	t += ai_report_text(); // 0.2.0-preview6 ai_heroes group
	t += ms_report_text(); // 0.2.0-preview6 misc group
	sadd(t, "Probe files of this session (copied into probes\\): %u", (unsigned)probe::g_session.size());
	for (const std::wstring &f : probe::g_session)
		sadd(t, "  %s", probe::u8(f).c_str());
	sadd(t, "Last messages: checkpoints '%s'; teleport '%s'; skin check '%s'", g_cp_msg, g_tp_msg, g_skin_msg);
	return t;
}

static DWORD WINAPI report_proc(LPVOID)
{
	// review fix: low CPU and disk priority (background mode, kernel32 only), so a report pressed during play does not
	// compete with the game's streaming from game.naz; ended again before the thread returns
	const BOOL bg = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
	const DWORD bg_err = bg ? 0 : GetLastError();
	char note[160];
	if (bg)
		snprintf(note, sizeof(note), "background priority (low CPU and disk priority, so the game is not slowed)");
	else
		snprintf(note, sizeof(note), "normal priority (background mode was refused: Win32 error %lu)", bg_err);
	g_rep_in.worker_note = note; // only this thread reads g_rep_in until it has finished
#ifdef WM_SELFTEST
	while (InterlockedCompareExchange(&g_test_rep_hold, 0, 0) && !InterlockedCompareExchange(&g_rep_prog.cancel, 0, 0))
		Sleep(10);
#endif
	rep::make(g_rep_in, g_rep_prog, g_rep_res);
	if (bg)
		SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
	InterlockedExchange(&g_rep_state, 2); // full barrier: the result is complete before the panel sees state 2
	return 0;
}

// game thread: may the two profile files be read now? 1 = yes (the game is not saving or loading the profile, and it
// cannot start to while our callback runs [spec 1.7]); 0 = it is busy; -1 = not known (profile features off)
static int report_profile_idle(const Status &s)
{
	if (!g_feat_prof_ok)
		return -1;
	ProfGame pg;
	prof_classify(s, pg);
	return pg.idle ? 1 : 0;
}

// game thread (or the overlay with an unsupported build). how: "button" / "hotkey". prof_idle: report_profile_idle()
// (-1 with an unsupported build); waited: the start comes from the wait for an idle profile (state is already 1)
void report_start(const std::string &state, const char *how, int prof_idle, bool waited)
{
	if (!waited)
	{
		report_poll(); // a finished report not shown yet is logged before the next one starts
		if (InterlockedCompareExchange(&g_rep_state, 0, 0) == 1)
		{
			wlog(lvl::info, "Report: already running (%s ignored); one at a time.", how);
			return;
		}
	}
	if (g_rep_thread)
	{
		WaitForSingleObject(g_rep_thread, INFINITE); // already finished (state != 1)
		CloseHandle(g_rep_thread);
		g_rep_thread = nullptr;
	}
	g_rep_in = rep::Input();
	g_rep_in.addon_path = module_path(g_addon_module);
	g_rep_in.exe_path = module_path(nullptr);
	if (g_reshade_module)
		g_rep_in.reshade_dir = rep::dir_of(module_path(g_reshade_module));
	if (g_ploc.ok && g_ploc.dir[0])
		g_rep_in.profile_dir = g_ploc.dir;
	g_rep_in.version = WM_VERSION;
	for (const std::wstring &f : probe::g_session) // 0.2.0-preview6: this session's probe files -> <report>\probes
		g_rep_in.extra.push_back({ f, L"probes", "read-only probe file of this session" });
	ms_report_extra(g_rep_in.extra); // 0.2.0-preview6 misc group: the newest 3 ReShade self-test reports -> <report>\reshade_selftest
	// review fix: the files the add-on itself replaces (watchmen_menu.ini by the settings save, PROGRESS.kpw by the save
	// editor; both MoveFileExW on this thread) and the two files the game saves in place are read HERE, on the game thread
	// (KB each), and handed to the worker, which then never holds a handle on them
	{
		const std::wstring adir = rep::dir_of(rep::full(g_rep_in.addon_path)), prof = rep::profile_dir_of(g_rep_in);
		g_rep_in.pre.push_back(rep::pre_read(rep::join(adir, L"watchmen_menu.ini"), L"watchmen_menu.ini",
			"read on the game thread (the add-on writes this file only there)"));
		if (prof_idle == 1)
		{
			const char *n = "read on the game thread while the game was not saving or loading the profile";
			g_rep_in.pre.push_back(rep::pre_read(rep::join(prof, L"PROGRESS.kpw"), L"Profile1_PROGRESS.kpw", n));
			g_rep_in.pre.push_back(rep::pre_read(rep::join(prof, L"SETTINGS.kpw"), L"Profile1_SETTINGS.kpw", n));
		}
		else
		{
			rep::Input::Pre p;
			p.note = prof_idle == 0 ? "the game was still saving or loading the profile 5 s after the press: copied by the report thread" :
				"the game's profile state is not known here: copied by the report thread";
			p.dst_name = L"Profile1_PROGRESS.kpw";
			g_rep_in.pre.push_back(p);
			p.dst_name = L"Profile1_SETTINGS.kpw";
			g_rep_in.pre.push_back(p);
		}
	}
	char b[600];
	if (g_build_ok)
		snprintf(b, sizeof(b), "passed: %s; code section CRC32 0x%08X %s", g_build_msg, g_text_crc, g_text_crc_ok ? "matches the reference exe" : "DIFFERS from the reference exe");
	else
		snprintf(b, sizeof(b), "FAILED (unsupported build, the menu is inactive): %s", g_build_msg);
	g_rep_in.build_check = b;
	g_rep_in.state = state;
	const LONG v = InterlockedCompareExchange(&g_d3_verify_state, 0, 0);
	if ((v == 2 || v == 3) && g_d3_sha_h[0] && g_d3_sha_s[0])
	{
		g_rep_in.cached.push_back({ g_d3_wpath_h, g_d3_size_h, g_d3_sha_h, "from this session's Verify Dominatrix_3 files" });
		g_rep_in.cached.push_back({ g_d3_wpath_s, g_d3_size_s, g_d3_sha_s, "from this session's Verify Dominatrix_3 files" });
	}
	g_rep_prog.cancel = 0;
	g_rep_prog.lock = &g_rep_lock;
	rep::prog_set(g_rep_prog, "starting");
	g_rep_msg[0] = 0;
	g_rep_folder[0] = 0;
	g_rep_folder8[0] = 0;
	pin_self(); // the worker runs our code: the DLL must stay mapped even if ReShade unloads it meanwhile
	InterlockedExchange(&g_rep_state, 1);
	g_rep_thread = CreateThread(nullptr, 0, &report_proc, nullptr, 0, nullptr);
	if (!g_rep_thread)
	{
		const DWORD e = GetLastError();
		InterlockedExchange(&g_rep_state, 3);
		snprintf(g_rep_msg, sizeof(g_rep_msg), "Report failed: could not start the worker thread (Win32 error %lu).", e);
		g_rep_level = 2;
		wlog(lvl::error, "Report: could not start the worker thread (Win32 error %lu).", e);
		return;
	}
	const std::string root = rep::u8(rep::join(rep::dir_of(g_rep_in.addon_path), rep::kReportsDirName));
	wlog(lvl::info, "Report: started (%s) on an add-on thread; folder in %s.", how, root.c_str());
}

// game thread, every frame: a report waiting for the profile to be idle starts once it is, or after kRepWaitMs
void report_wait_step(const Status &s)
{
	if (!g_rep_wait_until)
		return;
	const int idle = report_profile_idle(s);
	if (idle == 0 && GetTickCount64() < g_rep_wait_until)
		return;
	g_rep_wait_until = 0;
	if (idle == 0)
		wlog(lvl::warn, "Report: the game is still saving or loading the profile after %llu s; the report thread copies the two profile files "
			"(and notes it if they change while it copies them).", (unsigned long long)(kRepWaitMs / 1000));
	const std::string st = g_rep_wait_state;
	g_rep_wait_state.clear();
	report_start(st, g_rep_wait_how, idle, true);
}

// game thread: Action::report
void report_pressed(const Status &s, const char *how)
{
	if (InterlockedCompareExchange(&g_rep_state, 0, 0) == 1)
	{
		wlog(lvl::info, "Report: already running (%s ignored); one at a time.", how);
		return;
	}
	report_poll();
	log_status_line(s);
	const int idle = report_profile_idle(s);
	if (idle != 0)
	{
		report_start(report_state_text(s), how, idle);
		return;
	}
	// the game is saving or loading the profile: wait (the buttons say "working..." meanwhile)
	g_rep_wait_state = report_state_text(s);
	g_rep_wait_how = how;
	g_rep_wait_until = GetTickCount64() + kRepWaitMs;
	g_rep_msg[0] = 0;
	g_rep_folder[0] = 0;
	g_rep_folder8[0] = 0;
	g_rep_prog.lock = &g_rep_lock;
	rep::prog_set(g_rep_prog, "waiting until the game has finished saving the profile");
	InterlockedExchange(&g_rep_state, 1);
	wlog(lvl::info, "Report: the game is saving or loading the profile; the report starts when it has finished (at most %llu s).",
		(unsigned long long)(kRepWaitMs / 1000));
}

// game thread / overlay: show and log the result once
void report_poll()
{
	if (InterlockedCompareExchange(&g_rep_state, 0, 0) != 2)
		return;
	if (g_rep_thread)
	{
		WaitForSingleObject(g_rep_thread, INFINITE); // it has finished its work; this only waits for the thread's exit
		CloseHandle(g_rep_thread);
		g_rep_thread = nullptr;
	}
	const rep::Result &r = g_rep_res;
	snprintf(g_rep_msg, sizeof(g_rep_msg), "%s", r.summary.c_str());
	g_rep_level = !r.folder_ok ? 2 : (r.report_ok && !r.failed && !r.was_cancelled && !r.disk_full) ? 0 : 1;
	snprintf(g_rep_folder8, sizeof(g_rep_folder8), "%s", r.folder8.c_str());
	if (r.folder_ok && r.folder.size() < sizeof(g_rep_folder) / sizeof(g_rep_folder[0]))
		wcscpy(g_rep_folder, r.folder.c_str());
	wlog(g_rep_level == 0 ? lvl::info : g_rep_level == 1 ? lvl::warn : lvl::error, "%s", r.summary.c_str());
	for (const std::string &it : r.items)
		if (it.compare(0, 6, "FAILED") == 0)
			wlog(lvl::warn, "Report: %s", it.c_str());
	InterlockedExchange(&g_rep_state, 3);
}

// AddonUninit: ask the worker to stop and wait for it (5 s at most; the DLL is pinned, so a late finish is harmless)
void report_stop()
{
	if (!g_rep_thread)
		return;
	InterlockedExchange(&g_rep_prog.cancel, 1);
	if (WaitForSingleObject(g_rep_thread, 5000) == WAIT_OBJECT_0)
	{
		CloseHandle(g_rep_thread);
		g_rep_thread = nullptr;
	}
}

// "Open folder": Explorer is started on a short-lived thread (ShellExecuteW may take a while; the game thread never
// waits for it). shell32 / ole32 are loaded only now, by name: the add-on has no static import of them.
// 0.2.0-preview7 (review finding NIT-9, documentation only): ole32.dll and shell32.dll are loaded here and never FreeLibrary'd ON
// PURPOSE: ShellExecuteW may hand the work to shell threads that keep running code of those DLLs after it returns; unloading them
// under such a thread would crash the game. They are system DLLs the process keeps anyway (a reference count, not a leak that grows:
// each press adds one reference to the same loaded module).
static DWORD WINAPI report_open_proc(LPVOID p)
{
	wchar_t *path = static_cast<wchar_t *>(p);
	typedef HRESULT(WINAPI * CoInit_t)(LPVOID, DWORD);
	typedef void(WINAPI * CoUninit_t)();
	typedef HINSTANCE(WINAPI * ShellExec_t)(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
	HMODULE ole = LoadLibraryW(L"ole32.dll");
	CoInit_t co_init = ole ? reinterpret_cast<CoInit_t>(reinterpret_cast<void *>(GetProcAddress(ole, "CoInitializeEx"))) : nullptr;
	CoUninit_t co_uninit = ole ? reinterpret_cast<CoUninit_t>(reinterpret_cast<void *>(GetProcAddress(ole, "CoUninitialize"))) : nullptr;
	const bool com = co_init && SUCCEEDED(co_init(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
	HMODULE sh = LoadLibraryW(L"shell32.dll");
	ShellExec_t exec = sh ? reinterpret_cast<ShellExec_t>(reinterpret_cast<void *>(GetProcAddress(sh, "ShellExecuteW"))) : nullptr;
	const INT_PTR rc = exec ? reinterpret_cast<INT_PTR>(exec(nullptr, L"explore", path, nullptr, nullptr, SW_SHOWNORMAL)) : 0;
	if (rc <= 32)
		wlog(lvl::warn, "Report: Explorer could not be opened (ShellExecuteW result %d); the folder is %s.", (int)rc, rep::u8(path).c_str());
	if (com && co_uninit)
		co_uninit();
	free(path);
	return 0;
}

void report_open_folder()
{
	if (!g_rep_folder[0])
		return;
#ifdef WM_SELFTEST
	wlog(lvl::info, "Report: Open folder pressed for %s (offline test: Explorer not started).", g_rep_folder8);
#else
	wchar_t *copy = _wcsdup(g_rep_folder);
	if (!copy)
		return;
	pin_self();
	HANDLE h = CreateThread(nullptr, 0, &report_open_proc, copy, 0, nullptr);
	if (h)
		CloseHandle(h);
	else
		free(copy);
	wlog(lvl::info, "Report: Open folder pressed for %s.", g_rep_folder8);
#endif
}
