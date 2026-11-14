// addon_main.cpp - Watchmen Menu: the ReShade add-on entry points (NAME / DESCRIPTION, AddonInit, AddonUninit, DllMain) and the
// start-up feature check. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single
// watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "crash.h"
#include "ai_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "exe_probe.h"
#include "frame.h"
#include "hooks_enemy.h"
#include "level.h"
#include "meter.h"
#include "misc_game.h"
#include "ov_game.h"
#include "overlay.h"
#include "phys_game.h"
#include "profile_game.h"
#include "report.h"
#include "settings.h"

// addon_main.cpp - "Watchmen Menu" v0.2.0-preview11 (build 9), a ReShade 6.x add-on (32-bit) for
// Watchmen: The End Is Nigh Part 2 (Data\Engine\KapowMultiDEDRM.exe).
//
// v0.2 PREVIEW: built from the s13 specs (A speed / stats, B combat, C navigation / settings); NOT run in the game yet.
//
// What it does (every feature is OFF when the game starts, unless restored from watchmen_menu.ini):
//   * build check: refuses to touch the game unless the exe is the exact known build (game.h);
//   * status panel: heroes found, health / max health, rage or charge meter, position, game mode, level;
//   * logger: watchmen_menu.log next to the add-on (actions + errors always; one status line per second
//     when ticked);
//   * cheats: invulnerability, game speed 0.10..3.00 (v0.2, replaces slow motion), enemy mood (passive /
//     aggressive, v0.2), infinite rage / charge, freeze while the ReShade menu is open (mood skips the two boss
//     types; speed / freeze do nothing in co-op);
//   * v0.2 combat: damage multipliers (heroes, AI partner, enemies), enemy health, one-hit kills (bosses only on
//     request), unlock all abilities (session only, never the save), AI partner section;
//   * v0.2 session stats (DecreaseHealth exit patch, counts only), checkpoint / level select, teleport slots,
//     settings file watchmen_menu.ini, hotkeys, controller-friendly layout;
//   * Bordello toggle (v0.1.2): restore content. Loads the add-on's Dominatrix_3 block pair when its files
//     are present and valid, otherwise patches the gimps into dominatrices in memory (as v0.1.1); and
//     restores the eyelash UVs of four female heads in every level.
//   * Skin check (v0.1.3, Bordello section, READ ONLY).
//   * v0.2.0-preview2: profile backup / restore and a PROGRESS.kpw save editor (s14/spec_saves.md; profile_game.h,
//     profile_fs.h, kpw.h). Backups go to SaveData\watchmen_menu_backups; every write is temp + flush + rename; the
//     editor changes the game's in-memory LevelProgressState at the main menu and lets the game save it itself.
//   * 0.2.0-preview3: "Send logs (make a report folder)" (report_fs.h): one fresh STATUS line, then on an add-on worker
//     thread copies of the logs / inis / manifest / crash dumps / profile files (shared reads, read only) and REPORT.txt
//     into <add-on dir>\watchmen_menu_reports\YYYYMMDD_HHMMSS\. The game-side part (options, state, patches,
//     counters) is a text snapshot made on the game thread; the worker touches files only. Build 3 review fixes:
//     watchmen_menu.ini and the two .kpw files are read on the game thread (the .kpw right after a profile idle check;
//     a press while the game saves waits up to 5 s), free-space reserve before each copy, newest 2 crash dumps only,
//     worker in background mode.
//   * 0.2.0-preview4: the 0.1.4 changes. Skin check (v0.1.3, READ ONLY): the texture -> sheet list layout is fixed
//     (vtable 0xA34DEC, +0xC0 / +0xC4), the head is classified by the head the variant wears (not by face-rig
//     textures), and a truncated skin description is its own finding. Twilight Lady's exact lash UVs
//     (lash_patch_v2.h) and "Soft eyelash edges": the generic EyeBlow sheet object in use gets her renderType /
//     alphaThreshold / twoSided (blended instead of alpha-tested); the Dominatrix_3 loader names the v0.1.2 / v0.1.3
//     data builds that cut Dominatrix_5's skin settings.
//   * 0.2.0-preview6 camera group (s20/research_camera.md; cam.h, cam_game.cpp, cam_ui.cpp): gameplay field of view, camera shake /
//     recoil / low-health roll off, camera distance and finisher shots off (experimental), photo mode and first person
//     (experimental; the engine's own camera setters after SceneNode::Update, put back before the next update; no code patch),
//     and five read-only probes (probes.h) whose files "Send logs" copies.
//   * 0.2.0-preview6 overlays group (s20/research_overlays.md; ov.h, ov_sigs.h, ov_game.cpp, ov_ui.cpp, controls.h,
//     log_sites.h; its hook part is in hooks_enemy.cpp): world overlays (health bars, damage numbers, NPC info) placed with the renderer's own camera matrices,
//     engine statistics readout, controls viewer; experimental: drawing while the ReShade menu is closed, the game's hidden
//     statistics overlay page, the engine log (compiled-out prints re-pointed to a register-preserving thunk); six probes.
//   * 0.2.0-preview6 physics group (s20/research_physics.md; phys.h, phys_sigs.h, phys_game.cpp, phys_ui.cpp): bring enemies to me
//     (the game's own teleport to spots the hero stood on); experimental: keep dead bodies as ragdolls (StateDead patches + LOD
//     release + event 207), keep bodies when areas are tidied (one patch), bring / stack bodies, kick dead bodies, physics gun,
//     noclip / fly (PhysX 2.8.1 calls through the actor / scene vtables, only right after the update, in the write window);
//     four read-only probes.
//   * 0.2.0-preview6 ai_heroes group (s20/research_ai_heroes.md; ai.h, ai_anim_table.h, ai_sigs.h, ai_game.cpp,
//     ai_ui.cpp; hook parts in hooks_enemy.cpp): hero speed separate from game speed (AnimationCtrlWM +0x10C), "Reset fight" (checkpoint restart), the animation
//     classes per level, best hit chain; experimental: practice mode (the game's own AI pause + a react gate at 0x721958 + the
//     never-attack gates for the dummies), dance / taunt (force_anim_always), clear the room (the game's own kill sequence), swap
//     heroes (the game's own player binding), hero weapons for Rorschach (the disarm event's sends), skip every camera scene
//     (_tskipable), finisher / stomp / throw / combo counts (three log-sink pre-hooks); seven read-only probes.
//   * 0.2.0-preview6 misc group (s20/research_misc.md; rs_selftest.h, snd.h, misc_sigs.h, misc_game.cpp, misc_ui.cpp): music / effects / voice
//     off and level (SoundCtrl's own volume commands from the post-update phase; nothing saved to SETTINGS.kpw); the ReShade compatibility
//     self-test (read only; experimental: one 16x16 depth sample, GPU time per technique); probes M1 (audio groups) and M2 (depth timeline).
//
// Where game memory is touched:
//   * Cheats and the status panel run in ReShade's 'present' event, on the game thread, after this frame's
//     update and before the next one (read from code: frame function 0x8BDEB8; measured: ReShade.log).
//     Only plain numbers and flags are written there (v0.2: checkpoint select also writes the three load-request
//     fields of MasterSceneCtrl and GameStateCtrl+0x24, the same stores as the game's own command_load_scene).
//     Engine functions called from 'present': ArchiveLookup (Dominatrix_3 validation) and, v0.2, the pure-math
//     PivotNode::GetWorldOrient 0x481E33 (teleport slot save).
//   * v0.2: engine commands (teleport, quick jump) are sent with SendByHash 0x4F99A4 right AFTER SceneNode::Update,
//     through the vtable slot 0x9FD310 (installed on the first teleport / quick jump, restored on unload).
//   * Vtable pointers swapped: VertexBuffer_Dx9::ReadStream 0x9ED248 while the Bordello box is ticked;
//     Fragment::ReadHeader 0xA35F44 from the first tick until the add-on unloads; v0.2 SceneNode::Update 0x9FD310.
//   * Code bytes: three passive-enemies hooks (0x677F3F, 0x852A28, 0x726216), the Dominatrix_3 path swap at 0x440E45
//     (left in place on unload, disarmed), six rage / charge hooks (0x691139, 0x69127C, 0x6A6352, 0x6A637B,
//     0x6A717C, 0x6A71AA); v0.2: DecreaseHealth entry 0x695632 (combat) and exit 0x696203 (stats). Each site is
//     checked against a 16-byte signature first and patched from 'present' (game thread, outside the update);
//     all but 0x440E45 are restored on unload, and stale ones from an earlier pinned load are restored in
//     AddonInit BEFORE the build check. The add-on pins itself before it hands the game any pointer into its code.
//
// Memory safety: there is no __try in mingw, so every read/write of game memory first asks VirtualQuery
// whether the range is committed and accessible (readable / writable). A missing library, hero or level
// simply makes the feature do nothing.
//
// ABI notes (mingw g++ against MSVC-built ReShade): the add-on calls ReShade through plain C exports and
// the Dear ImGui function table (cdecl function pointers). It never calls an ImGui table entry that RETURNS an ImVec2/ImVec4
// by value (MSVC and GCC return those differently), and no exception or RTTI crosses the boundary (-fno-exceptions -fno-rtti).
// 0.2.0-preview6 misc group: the ReShade self-test (misc_game.cpp) is the only code that calls ReShade API virtual methods, and
// only methods returning void / bool / integers / enums / pointers (thiscall on both compilers), never one returning a handle
// or a struct (MSVC uses a hidden return pointer). tools/check_abi_usage.py checks both rules at build time;
// tools/check_addon.py checks the thiscall of rs_api_get_api; the self-test stops unless get_api() answers 0x9000.

extern "C" {
// ReShade reads these two with GetProcAddress (pointer to a string) for its Add-ons list.
__declspec(dllexport) const char *NAME = "Watchmen Menu";
__declspec(dllexport) const char *DESCRIPTION =
	"Cheat and status menu for Watchmen: The End Is Nigh Part 2 (KapowMulti.exe or KapowMultiDEDRM.exe). "
	"Opens as the 'Watchmen' tab or window of the ReShade overlay. Everything is off until you tick it.";
}

// =====================================================================================================
// Add-on entry points
// =====================================================================================================
// Feature signatures (v0.1.2, v0.1.3, v0.2): a mismatch disables only that feature. Returns a short summary for the log.
static void check_features(char *summary, size_t summary_size)
{
	char why[300];
	// eyelashes: function bytes, the vtable slot, the tables
	uint32_t slot = 0;
	if (!sig_check(game::kSigVbReadStream, why, sizeof(why)))
		g_feat_lash_ok = false, snprintf(g_lash_msg, sizeof(g_lash_msg), "unavailable: %s", why);
	else if (!rd(lash::kVbReadStreamSlot, slot) || slot != lash::kVbReadStream)
		g_feat_lash_ok = false, snprintf(g_lash_msg, sizeof(g_lash_msg), "unavailable: slot 0x9ED248 holds 0x%08X, expected 0x00454216 (another mod?)", slot);
	else if (!lash::tables_ok())
		g_feat_lash_ok = false, snprintf(g_lash_msg, sizeof(g_lash_msg), "unavailable: the built-in UV tables fail their checksum");
	else
		g_feat_lash_ok = true, snprintf(g_lash_msg, sizeof(g_lash_msg), "ready (installs when the Bordello box is ticked)");
	if (!g_feat_lash_ok)
		wlog(lvl::error, "Lashes: %s. The eyelash fix is disabled; the rest works.", g_lash_msg);
	// passive enemies code hooks
	g_feat_passive_ok = passive_feature_check(why, sizeof(why));
	if (!g_feat_passive_ok)
	{
		snprintf(g_passive_hook_msg, sizeof(g_passive_hook_msg), "unavailable: %s. Only the per-frame write runs", why);
		wlog(lvl::error, "Passive enemies: %s. The code hooks are disabled; the per-frame write (as v0.1.1) still runs.", why);
	}
	// Dominatrix_3: hook site (original bytes, or our own detour after a pinned reload) and ArchiveLookup
	g_feat_d3_ok = (d3_site_is_ours() || sig_check(game::kSigFileBufferCtor, why, sizeof(why))) &&
		sig_check(game::kSigArchiveLookup, why, sizeof(why));
	if (!g_feat_d3_ok)
	{
		snprintf(g_d3_msg, sizeof(g_d3_msg), "unavailable: %s. Dominatrix_3 disabled; the in-memory patch still applies", why);
		wlog(lvl::error, "Dominatrix_3: %s. Dominatrix_3 disabled; the in-memory gimp->dominatrix patch still applies.", why);
	}
	// rage / charge code hooks (v0.1.3)
	g_feat_meter_ok = meter_feature_check(why, sizeof(why));
	if (!g_feat_meter_ok)
	{
		snprintf(g_meter_hook_msg, sizeof(g_meter_hook_msg), "unavailable: %s. Tick 'Also keep full (fallback)' instead", why);
		wlog(lvl::error, "Infinite rage / charge: %s. The code hooks are disabled; the fallback 'Also keep full' still works.", why);
	}
	// v0.2: physics indicator, combat hook, stats hook, checkpoint select, quick jump, teleport, camera notify
	g_feat_phys_ok = sig_check(game::kSigPhysAccumulate, why, sizeof(why));
	if (!g_feat_phys_ok)
		wlog(lvl::warn, "Game speed: %s. The physics indicator is hidden; game speed itself works.", why);
	g_feat_dmg_ok = sig_check(game::kSigDecreaseHealth, why, sizeof(why));
	if (!g_feat_dmg_ok)
	{
		snprintf(g_dmg_msg, sizeof(g_dmg_msg), "unavailable: %s", why);
		wlog(lvl::error, "Combat: damage hook NOT installed: %s. The combat options stay off.", why);
	}
	// preview5: never attack (4 gates) and knockback (give_damage)
	g_feat_noatk_ok = noatk_feature_check(why, sizeof(why));
	if (!g_feat_noatk_ok)
	{
		snprintf(g_noatk_msg, sizeof(g_noatk_msg), "unavailable: %s", why);
		wlog(lvl::error, "Never attack: %s. The mode is disabled; the rest works.", why);
	}
	// 0.2.0-preview18: variant shuffle (command_get_model)
	g_feat_gm = sig_check(game::kSigGetModel, why, sizeof(why));
	if (!g_feat_gm)
		wlog(lvl::warn, "Variant shuffle: %s. The option is disabled; the rest works.", why);
	g_feat_of = sig_check(game::kSigOutfitCall, why, sizeof(why)); // 0.2.0-preview19
	if (!g_feat_of)
		wlog(lvl::warn, "Outfit log: %s. The option is disabled; the rest works.", why);
	g_feat_kb_ok = sig_check(game::kSigGiveDamage, why, sizeof(why));
	if (!g_feat_kb_ok)
	{
		snprintf(g_kb_msg, sizeof(g_kb_msg), "unavailable: %s", why);
		wlog(lvl::error, "Knockback: %s. Knockback is disabled; the rest works.", why);
	}
	g_feat_stats_ok = sig_check(game::kSigDhExit, why, sizeof(why));
	if (!g_feat_stats_ok)
	{
		snprintf(g_stats_msg, sizeof(g_stats_msg), "NOT available (%s)", why);
		wlog(lvl::error, "Session stats: hook NOT installed: %s. Stats are off.", why);
	}
	g_feat_cp_ok = sig_check(game::kSigLoadScene, why, sizeof(why));
	if (g_feat_cp_ok && !code_holds(game::kSigLoadScene.va + 16, game::kLoadSceneTail, sizeof(game::kLoadSceneTail)))
	{
		g_feat_cp_ok = false;
		snprintf(why, sizeof(why), "code after 0x0078DD4F (MasterSceneCtrl.command_load_scene stores) is not as expected");
	}
	snprintf(g_cp_feat_msg, sizeof(g_cp_feat_msg), "%s", g_feat_cp_ok ? "ok" : why);
	if (!g_feat_cp_ok)
		wlog(lvl::error, "Checkpoint select: %s. Checkpoint / level select is disabled.", why);
	g_feat_qj_ok = g_feat_cp_ok && sig_check(game::kSigRestoreCp, why, sizeof(why));
	if (g_feat_cp_ok && !g_feat_qj_ok)
		wlog(lvl::warn, "Checkpoint select: %s. Quick jump is disabled.", why);
	uint32_t uslot = 0;
	g_feat_tp_ok = sig_check(game::kSigGetWorldOrient, why, sizeof(why)) && sig_check(game::kSigCrTeleport, why, sizeof(why));
	if (g_feat_tp_ok && (!rd(game::kSceneUpdateSlot, uslot) || uslot != game::kSceneUpdate))
	{
		g_feat_tp_ok = false;
		snprintf(why, sizeof(why), "another mod hooks SceneNode::Update (slot 0x9FD310 holds 0x%08X)", uslot);
	}
	snprintf(g_tp_feat_msg, sizeof(g_tp_feat_msg), "%s", g_feat_tp_ok ? "ok" : why);
	if (!g_feat_tp_ok)
		wlog(lvl::error, "Teleport: %s. Teleport and quick jump are disabled.", why);
	g_feat_ability_ok = g_feat_tp_ok && sig_check(game::kSigAbilityUnlocked, why, sizeof(why));
	if (g_feat_tp_ok && !g_feat_ability_ok)
		wlog(lvl::warn, "Unlock all abilities: %s. Unticking puts back the saved maxima only.", why);
	g_feat_tp_cam_ok = sig_check(game::kSigPcTeleport, why, sizeof(why));
	if (!g_feat_tp_cam_ok)
		wlog(lvl::warn, "Teleport: %s. 'Also tell the camera' does nothing.", why);
	// 0.2.0-preview2 profile backup / restore and save editor (s14/spec_saves.md 4.2)
	g_feat_prof_ok = true;
	for (const game::Signature &sg : game::kSigProfile)
		if (g_feat_prof_ok && !sig_check(sg, why, sizeof(why)))
			g_feat_prof_ok = false;
	if (g_feat_prof_ok && rdp(game::kListTypeVtbl + game::kListOpSlot) != game::kListOp)
	{
		g_feat_prof_ok = false;
		snprintf(why, sizeof(why), "ListType vtable slot 24 (0x%08X) does not hold 0x00504E0D", (unsigned)(game::kListTypeVtbl + game::kListOpSlot));
	}
	snprintf(g_prof_feat_msg, sizeof(g_prof_feat_msg), "%s", g_feat_prof_ok ? "ok" : why);
	if (!g_feat_prof_ok)
		wlog(lvl::error, "Profile: %s. Profile backup / restore and the save editor are disabled.", why);
	g_feat_prof_eng_ok = g_feat_prof_ok && rd(game::kSceneUpdateSlot, uslot) && uslot == game::kSceneUpdate;
	cam_feature_check(); // 0.2.0-preview6 camera group: the five engine setters
	ov_feature_check();  // 0.2.0-preview6 overlays group: world overlays, statistics, engine log
	pg_feature_check();  // 0.2.0-preview6 physics group: StateDead / command_character_deactivate signatures (stale patches put back)
	ai_feature_check();  // 0.2.0-preview6 ai_heroes group: react gate, the three stats sinks, StructType_New / _Destroy
	g_ai_hook_ok = rd(game::kSceneUpdateSlot, uslot) && uslot == game::kSceneUpdate;
	ms_feature_check(); // 0.2.0-preview6 misc group: the nine sound signatures, the two keyboard signatures
	g_snd_hook_ok = g_ai_hook_ok;
	snprintf(summary, summary_size, "features: eyelashes %s, passive hooks %s, Dominatrix_3 loader %s, rage/charge hooks %s; v0.2: physics "
		"indicator %s, combat hook %s, stats hook %s, checkpoint select %s, quick jump %s, teleport %s, camera %s; profile %s%s; "
		"never attack %s, knockback %s",
		g_feat_lash_ok ? "ok" : "OFF", g_feat_passive_ok ? "ok" : "OFF", g_feat_d3_ok ? "ok" : "OFF", g_feat_meter_ok ? "ok" : "OFF",
		g_feat_phys_ok ? "ok" : "OFF", g_feat_dmg_ok ? "ok" : "OFF", g_feat_stats_ok ? "ok" : "OFF", g_feat_cp_ok ? "ok" : "OFF",
		g_feat_qj_ok ? "ok" : "OFF", g_feat_tp_ok ? "ok" : "OFF", g_feat_tp_cam_ok ? "ok" : "OFF", g_feat_prof_ok ? "ok" : "OFF",
		g_feat_prof_ok && !g_feat_prof_eng_ok ? " (main-menu reload / editor off: slot 0x9FD310)" : "",
		g_feat_noatk_ok ? "ok" : "OFF", g_feat_kb_ok ? "ok" : "OFF");
	snprintf(summary + strlen(summary), summary_size - strlen(summary), "; camera group %s", g_cam_feat_ok ? "ok" : "OFF");
	snprintf(summary + strlen(summary), summary_size - strlen(summary), ", world overlays %s, statistics %s, engine log %s", g_ov_feat_world ? "ok" : "OFF",
		g_ov_feat_stats ? (g_ov_feat_gc ? "ok" : "readout only") : "OFF", g_ov_feat_log ? "ok" : "OFF");
	snprintf(summary + strlen(summary), summary_size - strlen(summary), ", ragdoll patches %s, area patch %s, sweep guard %s", g_pg_feat_pr ? "ok" : "OFF",
		g_pg_feat_da ? "ok" : "OFF", g_feat_sweep ? "ok" : "OFF");
	snprintf(summary + strlen(summary), summary_size - strlen(summary), ", ai react gate %s, stats sinks %s, kill sequence %s", g_ai_feat_react ? "ok" : "OFF",
		g_ai_feat_sinks ? "ok" : "OFF", g_ai_feat_kill ? "ok" : "OFF");
	snprintf(summary + strlen(summary), summary_size - strlen(summary), ", sound toggles %s, game keyboard %s", g_snd_feat_ok ? "ok" : "OFF", // misc group
		g_kb_sig_ok ? "ok" : "OFF");
	snprintf(summary + strlen(summary), summary_size - strlen(summary), ", variant shuffle %s, outfit log %s", g_feat_gm ? "ok" : "OFF",
		g_feat_of ? "ok" : "OFF"); // preview18, preview19
}

#ifdef WM_SELFTEST
// 0.2.0-preview7 OFFLINE TEST BUILD ONLY: the hooks' counters by name, for the host's concurrency and accounting checks
// (-1: no such counter in this build)
extern "C" __declspec(dllexport) long wm_test_counter(const char *name)
{
	struct C { const char *n; volatile LONG *v; };
	static const C k[] = {
		{ "vq", &g_test_vq }, { "log_trunc", &g_test_log_trunc },
		{ "bordello_patched", &g_bordello_patched }, { "bordello_refused", &g_bordello_refused }, { "bordello_already", &g_bordello_already }, { "bordello_offnotes", &g_bordello_offnotes },
		{ "lash_a", &g_lash_hits_a }, { "lash_b", &g_lash_hits_b }, { "lash_nomatch", &g_lash_nomatch },
		{ "h_d3", &g_cnt_h_d3 }, { "h_orig", &g_cnt_h_orig }, { "s_d3", &g_cnt_s_d3 }, { "s_orig", &g_cnt_s_orig }, { "badflags", &g_cnt_badflags },
		{ "elog_calls", &g_elog_calls }, { "elog_dropped", &g_elog_dropped }, { "elog_fmt_mismatch", &g_elog_fmt_mismatch },
		{ "h_kept", &g_cnt_h_kept }, { "badflags_s_d3", &g_cnt_badflags_s_d3 }, { "load_gen", &g_load_gen }, { "elog_hot", &g_elog_hot_n },
		{ "gm_calls", &g_hk_gm_calls }, { "gm_shuffled", &g_hk_gm_shuffled }, { "gm_requested", &g_hk_gm_requested }, { "gm_max_n", &g_hk_gm_max_n }, { "gm_at0", &g_hk_gm_at[0] }, { "gm_hidden", &g_hk_gm_hidden }, { "gm_var_hidden", &g_hk_gm_var_hidden }, { "gm_var_seen", &g_hk_gm_var_seen }, // preview18, preview24
		{ "ai_repicks", &g_ai_repicks }, // preview25
		{ "of_calls", &g_hk_of_calls }, // preview19
	};
	for (const C &c : k)
		if (!strcmp(c.n, name))
			return InterlockedCompareExchange(c.v, 0, 0);
	return -1;
}
#endif

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon_module, HMODULE reshade_module)
{
	if (!reshade::register_addon(addon_module, reshade_module))
		return false;
	g_addon_module = addon_module;
	g_reshade_module = reshade_module;
	// pinned before crash_install starts the watchdog thread and sets the exception filters: their code must stay mapped when ReShade
	// unloads the add-on (it does so when the game's CreateDevice fails, before any hook would have pinned it)
	pin_self();

	if (!g_log_lock_ready)
	{
		InitializeCriticalSection(&g_log_lock);
		InitializeCriticalSection(&g_queue_lock);
		InitializeCriticalSection(&g_bordello_lock);
		InitializeCriticalSection(&g_eng_lock);
		InitializeCriticalSection(&g_rep_lock);
		InitializeCriticalSection(&g_cam_lock); // 0.2.0-preview6
		g_cam_lock_ready = true;
		InitializeCriticalSection(&g_pg_lock); // 0.2.0-preview6 physics group
		g_pg_lock_ready = true;
		g_log_lock_ready = true;
	}
	if (g_log_file == INVALID_HANDLE_VALUE)
		log_open(addon_module);

	wchar_t exe[MAX_PATH] = L"";
	char exe8[MAX_PATH * 3] = "";
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	WideCharToMultiByte(CP_UTF8, 0, exe, -1, exe8, sizeof(exe8), nullptr, nullptr);
	wlog(lvl::info, "watchmen_menu " WM_VERSION " loaded into %s (thread %lu).", exe8, GetCurrentThreadId());
	crash_install(addon_module); // 0.2.0-preview11: CRASH line + minidump on a fatal exception (crash.cpp)

	// fresh state on every (re)load. Build 8 (review A1): the statics survive a pinned reload (the DLL stays mapped; AddonUninit
	// writes nothing to game objects). Ownership of game-state writes is therefore KEPT: the first game step puts every owned
	// value back (frame.cpp, g_reload_undo) before the fresh, all-off boxes apply. Resetting the flags here left the game at
	// the add-on's speed and with characterlib+0x28 = 1, which the next tick then read as the "original".
	g_want = Settings();
	g_have = Settings();
	g_reload_undo = g_invuln_applied || g_partner_saved_n > 0 || g_mind_saved_n > 0 || g_time_owned || g_ls_owned_n > 0;
	if (g_reload_undo)
		wlog(lvl::info, "Reload: the add-on still owns game values from before (invulnerable %d, partner flags %d, enemy states %d, speed %d, lash sheets %d); "
			"they are put back at the first game step.", (int)g_invuln_applied, g_partner_saved_n, g_mind_saved_n, (int)g_time_owned, g_ls_owned_n);
	else
		g_time_last_target = 1.0f;
	g_hook_installed = false;
	g_lash_installed = false;
	g_class_cache_n = 0;
	g_text_crc_ok = true;
	g_exe_laa = true;
	g_time_blocked_coop = g_warned_coop = false;
	g_time_held_loading = g_warned_loading = false;
	EnterCriticalSection(&g_bordello_lock);
	strcpy(g_bordello_last_enemies, "not loaded yet");
	strcpy(g_bordello_last_sound, "not loaded yet");
	LeaveCriticalSection(&g_bordello_lock);
	InterlockedExchange(&g_bordello_on, 0);
	InterlockedExchange(&g_lash_on, 0);
	InterlockedExchange(&g_passive_live, 0);
	InterlockedExchange(&g_d3_armed, 0);
	g_d3_want = 0;
	g_at_menu = false;
	InterlockedExchange(&g_hz_n, 0);
	InterlockedExchange(&g_meter_live, 0);
	InterlockedExchange(&g_meter_partner_live, 0);
	InterlockedExchange(&g_dmg_live, 0);
	InterlockedExchange(&g_stats_live, 0);
	InterlockedExchange(&g_eng_live, 0);
	InterlockedExchange(&g_eng_n, 0);
	InterlockedExchange(&g_eng_res_n, 0);
	g_passive_hooks = false;
	g_passive_install_tried = false;
	g_meter_hooks = false;
	g_meter_install_tried = false;
	g_dmg_hooks = g_dmg_install_tried = false;
	g_stats_hook = g_stats_install_tried = false;
	// preview5
	InterlockedExchange(&g_noatk_live, 0);
	InterlockedExchange(&g_kb_live, 0);
	g_noatk_hooks = g_noatk_install_tried = g_noatk_tutorial_logged = false;
	g_kb_hooks = g_kb_install_tried = g_kb_dirty = false;
	g_kb_ring_r = g_kb_safe_r = InterlockedCompareExchange(&g_kb_ring_w, 0, 0);
	g_flung_n = 0;
	g_kb_stale = g_kb_handed = g_kb_below = g_kb_back = g_kb_stale_logged = 0;
	g_kb_last = 5.0f;
	for (int i = 0; i < 2; ++i)
		void_reset(g_vh[i], 0), g_rec[i] = Rec();
	g_void_rescues = g_void_refused = g_void_restarts = g_rec_dumps = 0;
	g_void_msg[0] = 0;
	g_void_level = 0;
	g_void_pause_until = 0;
	g_void_pause_ent = 0;
	g_rec_quiet_until = 0;
	g_gt_now = 0.0f;
	g_pair_now = g_pair_hold = g_pair_hold_logged = false;
	snprintf(g_noatk_msg, sizeof(g_noatk_msg), "not installed yet (installs the first time 'Never attack' is chosen)");
	snprintf(g_kb_msg, sizeof(g_kb_msg), "not installed yet (installs the first time knockback leaves x1 or the ragdoll box is ticked)");
	g_eng_hook = false;
	g_eng_hook_failed = false;
	g_unlock_applied = false;
	g_unlock_saved_n = 0;
	g_unlock_msg[0] = 0;
	g_load_watch = LoadWatch();
	g_cp_last_req = g_cp_soft_at = 0;
	g_cp_msg[0] = g_tp_msg[0] = g_hk_msg[0] = g_hk_last[0] = 0;
	g_level_lsc = 0;
	g_level_since = 0;
	g_speed_dirty = g_dmg_dirty = g_ini_save_req = false;
	g_ini_save_at = 0;
	g_ini_dirty_slots = false;
	g_settings_applied = g_settings_apply_done = g_bordello_early_done = g_vshuffle_early_done = g_unclean_banner = g_bordello_restored_late = false;
	memset(g_field_dirty, 0, sizeof(g_field_dirty));
	g_want_seen = Settings();
	g_clean_need_ms = 60000;
	g_clean_menu_ms = 10000;
	prof_reset(); // 0.2.0-preview2 profile state
	cam_reset();  // 0.2.0-preview6 camera group
	ov_reset();   // 0.2.0-preview6 overlays group
	pg_reset();   // 0.2.0-preview6 physics group
	ai_reset();   // 0.2.0-preview6 ai_heroes group
	ms_reset();   // 0.2.0-preview6 misc group
	g_rep_wait_until = 0;
	g_rep_wait_state.clear();
	if (!g_rep_thread) // 0.2.0-preview3 report (a worker of an earlier load that did not stop in time keeps its state)
	{
		g_rep_state = 0;
		g_rep_msg[0] = 0;
		g_rep_folder[0] = 0;
		g_rep_folder8[0] = 0;
		g_rep_level = 0;
	}
#ifdef WM_SELFTEST
	{
		char env[16];
		if (GetEnvironmentVariableA("WM_SELFTEST_CLEAN_MS", env, sizeof(env)))
			g_clean_need_ms = (ULONGLONG)atoi(env);
		if (GetEnvironmentVariableA("WM_SELFTEST_MENU_MS", env, sizeof(env)))
			g_clean_menu_ms = (ULONGLONG)atoi(env);
	}
#endif
	g_restore_on_start = true;
	g_bordello_early = false;
	g_hk_enabled = true;
	g_hk_capture = -1;
	g_hk_swap_i = g_hk_swap_j = -1;
	memset(g_hk_prev, 0, sizeof(g_hk_prev));
	g_hk_suppress = false;
	g_hk_suppress_until = 0;
	memset(g_hk_double_at, 0, sizeof(g_hk_double_at));
	memset(g_hk_r8_at, 0, sizeof(g_hk_r8_at));
	memset(g_tp, 0, sizeof(g_tp));
	hk_reset_defaults();
	phys_reset();
	stats_reset();
	snprintf(g_meter_hook_msg, sizeof(g_meter_hook_msg), "not installed yet (installs the first time the box is ticked)");
	snprintf(g_dmg_msg, sizeof(g_dmg_msg), "not installed yet (installs the first time a combat option leaves its default)");
	snprintf(g_stats_msg, sizeof(g_stats_msg), "not installed yet (installs the first time the box is ticked)");
	g_d3_valid = g_d3_site_bad = g_d3_sha_bad = false;
	g_d3_defect = nullptr;
	g_d3_retry_at = 0;
	g_ls_patched = g_ls_restored = g_ls_refused = 0;
	g_ls_soft_now = g_ls_refused_n = g_ls_off_restored = 0;
	g_ls_refused_full_logged = g_ls_owned_full_logged = false;
	g_ls_next_scan = g_ls_next_off = 0;
	if (!g_reload_undo)
		g_ls_owned_n = 0, g_ls_maybe_active = false;
	snprintf(g_ls_msg, sizeof(g_ls_msg), "off (with the Bordello box)");
	snprintf(g_d3_msg, sizeof(g_d3_msg), "not checked yet (checked when the Bordello box is ticked)");
	snprintf(g_passive_hook_msg, sizeof(g_passive_hook_msg), "not installed yet (installs the first time the box is ticked)");
	snprintf(g_bordello_last_path, sizeof(g_bordello_last_path), "not tracked yet (from the first time the Bordello box is ticked)");
	g_bl_seen_any = false;
	g_d3_verify_state = 0;
	g_d3_verify_seen = 0;
	g_d3_verify_msg[0] = 0;
	d3_counters_reset_seen(); // the hook's counters and the latch survive a pinned reload

	// If an earlier load of this (pinned) add-on left hooks behind, put the game's code and pointers back first.
	// v0.2: this MUST come before check_build(): 0x695632 and the slot 0x9FD310 are part of the core build check.
	uint32_t slot_now = 0;
	if (rd(game::kFragmentReadHeaderSlot, slot_now) && slot_now == (uint32_t)reinterpret_cast<uintptr_t>(&read_header_hook) &&
		swap_slot(game::kFragmentReadHeaderSlot, slot_now, game::kFragmentReadHeader))
		wlog(lvl::warn, "Found this add-on's old hook in slot 0xA35F44 from an earlier load; restored the game's pointer.");
	if (rd(lash::kVbReadStreamSlot, slot_now) && slot_now == (uint32_t)reinterpret_cast<uintptr_t>(&vb_read_hook) &&
		swap_slot(lash::kVbReadStreamSlot, slot_now, lash::kVbReadStream))
		wlog(lvl::warn, "Found this add-on's old hook in slot 0x9ED248 from an earlier load; restored the game's pointer.");
	if (rd(game::kSceneUpdateSlot, slot_now) && slot_now == (uint32_t)reinterpret_cast<uintptr_t>(&scene_update_hook) &&
		swap_slot(game::kSceneUpdateSlot, slot_now, game::kSceneUpdate))
		wlog(lvl::warn, "Found this add-on's old hook in slot 0x9FD310 (SceneNode::Update) from an earlier load; restored the game's pointer.");
	if (const int n = passive_hooks_uninstall())
		wlog(lvl::warn, "Found %d passive-enemies code hook(s) of this add-on from an earlier load; original bytes restored.", n);
	if (const int n = meter_hooks_uninstall())
		wlog(lvl::warn, "Found %d rage / charge code hook(s) of this add-on from an earlier load; original bytes restored.", n);
	if (dh_hook_uninstall())
		wlog(lvl::warn, "Found this add-on's damage hook at 0x695632 from an earlier load; original bytes restored.");
	if (stats_hook_uninstall())
		wlog(lvl::warn, "Found this add-on's session stats hook at 0x696203 from an earlier load; original bytes restored.");
	if (const int n = noatk_hooks_uninstall()) // preview5
		wlog(lvl::warn, "Found %d never-attack code hook(s) of this add-on from an earlier load; original bytes restored.", n);
	if (gd_hook_uninstall())
		wlog(lvl::warn, "Found this add-on's knockback hook at 0x691B10 from an earlier load; original bytes restored.");
	if (gm_hook_uninstall()) // preview18
		wlog(lvl::warn, "Found this add-on's variant shuffle hook at 0x66CA15 from an earlier load; original bytes restored.");
	if (of_hook_uninstall()) // preview19
		wlog(lvl::warn, "Found this add-on's outfit log call at 0x69CF11 from an earlier load; original call restored.");
	if (const int n = elog_restore_stale()) // 0.2.0-preview6 overlays group
		wlog(lvl::warn, "Found %d engine-log call site(s) of this add-on from an earlier load; original calls restored.", n);
	if (ai_react_uninstall()) // 0.2.0-preview6 ai_heroes group
		wlog(lvl::warn, "Found this add-on's react gate at 0x721958 from an earlier load; original bytes restored.");
	if (mouse_y_uninstall()) // build 11
		wlog(lvl::warn, "Found this add-on's mouse vertical patch at 0x763482 from an earlier load; original bytes restored.");
	if (const int n = ai_sinks_uninstall())
		wlog(lvl::warn, "Found %d finisher / combo / throw hook(s) of this add-on from an earlier load; original bytes restored.", n);
	g_d3_installed = d3_site_is_ours();
	if (g_d3_installed)
		wlog(lvl::info, "Dominatrix_3: hook at 0x440E45 from an earlier load is still in place (latch %ld); adopted, not patched again.",
			g_d3_latch);

	g_build_ok = check_build();
	if (g_build_ok)
	{
#ifdef WM_SELFTEST
		// offline test only: the host sets WM_SELFTEST_BADCRC to exercise the warning
		char env[8];
		const uint32_t crc = GetEnvironmentVariableA("WM_SELFTEST_BADCRC", env, sizeof(env)) ? game::kTextCrc32 ^ 1u : game::kTextCrc32;
#else
		const uint32_t crc = text_crc_now();
#endif
		g_text_crc = crc;
		g_text_crc_ok = crc == game::kTextCrc32;
		if (g_text_crc_ok)
			wlog(lvl::info, "Build check passed: %s. Code section CRC32 0x%08X matches the reference exe.", g_build_msg, crc);
		else
			wlog(lvl::warn, "Build check passed: %s, BUT the code section CRC32 is 0x%08X, not 0x%08X: something changed the "
				"game code. The menu stays active and shows a warning.", g_build_msg, crc, game::kTextCrc32);
		g_exe_laa = exe_laa_now();
		if (!g_exe_laa)
			wlog(lvl::warn, "This exe is not large-address-aware: the game has 2 GB of address space (4 GB with the flag on 64-bit Windows). "
				"Busy levels at high resolution with ReShade can run out (a ReShade screenshot in a level is one way it shows). The add-on does not "
				"change the exe.");
		char summary[900];
		check_features(summary, sizeof(summary));
		wlog(lvl::info, "Start-up check of the hooked code sites: %s.", summary);
		// v0.2 settings file: read now (no game memory touched); applied on the first in-level frame
		ini_set_path(addon_module);
		ini_load();
		settings_clean_init();
		InterlockedExchange(&g_d3_sticky_on, 1); // 0.2.0-preview7 (MIN-14): 'present' runs from now on and moves the load generation
		reshade::register_event<reshade::addon_event::present>(&on_present);
		reshade::register_event<reshade::addon_event::reshade_open_overlay>(&on_open_overlay);
		reshade::register_event<reshade::addon_event::destroy_swapchain>(&on_destroy_swapchain); // 0.2.0-preview15 (review MAJOR-3)
		reshade::register_event<reshade::addon_event::destroy_device>(&on_destroy_device);
		ms_register_res_events(); // 0.2.0-preview6 misc group: the depth-stencil table (init / destroy resource, init view); the add-on
		                          // loads before the game's device exists, so every depth buffer is seen [rs d3d9.cpp:293]
	}
	else
	{
		wlog(lvl::error, "Unsupported build, the menu stays inactive: %s", g_build_msg);
		exe_probe_arm(); // read only: PROBE lines at the first presented frame and 300 frames later (exe_probe.cpp)
	}
	reshade::register_overlay("Watchmen", &draw_overlay);
	reshade::register_overlay(nullptr, &draw_settings);
	return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon_module, HMODULE reshade_module)
{
	// Called while the game shuts down its device. Only the add-on's own changes to the exe image are put back
	// (vtable slots, code bytes; always valid memory); game objects may already be freed, so they are not touched.
	if (g_build_ok)
	{
		settings_scan_dirty();
		ini_save("game closing", CleanMode::closing); // clean_exit=1: this session ended normally (when AddonUninit runs at all)
	}
	if (InterlockedCompareExchange(&g_bordello_on, 0, 0) || g_lash_installed || InterlockedCompareExchange(&g_d3_armed, 0, 0))
		bordello_set(false);
	read_header_hook_remove();
	cam_uninit(); // 0.2.0-preview6: gate closed before the slot goes back; no game object touched
	ov_uninit();  // 0.2.0-preview6 overlays group: callbacks unregistered, engine-log sites restored, probe files closed
	pg_uninit();  // 0.2.0-preview6 physics group: gate closed, code bytes restored, probe files closed (no PhysX call)
	ai_uninit();  // 0.2.0-preview6 ai_heroes group: gates closed, react gate / stats sinks restored, probe files closed (no engine call)
	ms_uninit();  // 0.2.0-preview6 misc group: gates closed, events unregistered, report writer waited for, probe files closed (no game / device call)
	eng_hook_remove();
	if (g_passive_hooks)
	{
		const int n = passive_hooks_uninstall();
		wlog(lvl::info, "Passive enemies: %d code hook(s) removed, original bytes restored.", n);
	}
	if (g_meter_hooks)
	{
		const int n = meter_hooks_uninstall();
		wlog(lvl::info, "Infinite rage / charge: %d code hook(s) removed, original bytes restored.", n);
	}
	if (g_dmg_hooks && dh_hook_uninstall())
		wlog(lvl::info, "Combat: damage hook removed, original bytes restored.");
	if (g_stats_hook && stats_hook_uninstall())
		wlog(lvl::info, "Session stats: hook removed (0x696203 restored).");
	if (g_noatk_hooks) // preview5
	{
		const int n = noatk_hooks_uninstall();
		wlog(lvl::info, "Never attack: %d code hook(s) removed, original bytes restored.", n);
	}
	if (g_kb_hooks && gd_hook_uninstall())
		wlog(lvl::info, "Knockback: hook removed (0x691B10 restored).");
	if (g_of_hook && of_hook_uninstall()) // preview19
		wlog(lvl::info, "Outfit log: call at 0x69CF11 restored; %ld outfit copies seen.", (long)g_hk_of_calls);
	if (g_gm_hook && gm_hook_uninstall()) // preview18
		wlog(lvl::info, "Variant shuffle: hook removed (0x66CA15 restored); %ld outfit picks, %ld drawn at random.", (long)g_hk_gm_calls,
			(long)g_hk_gm_shuffled);
	d3_verify_stop();
	report_stop(); // 0.2.0-preview3
	prof_backup_stop(); // build 10
	InterlockedExchange(&g_d3_sticky_on, 0); // 0.2.0-preview7 (MIN-14): no 'present' any more: header opens follow 'armed' (0) again
	d3_uninstall();
	exe_probe_disarm();
	crash_uninstall();
	wlog(lvl::info, "watchmen_menu unloading.");
	reshade::unregister_addon(addon_module, reshade_module);
	EnterCriticalSection(&g_log_lock); // a loader thread may be logging from the (pinned) hook
	if (g_log_file != INVALID_HANDLE_VALUE)
	{
		CloseHandle(g_log_file);
		g_log_file = INVALID_HANDLE_VALUE;
	}
	LeaveCriticalSection(&g_log_lock);
}

// DllMain does nothing on purpose: at process exit (DETACH with lpReserved != NULL) nothing must be touched.
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID)
{
	return TRUE;
}
