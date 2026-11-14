// wm_common.h - Watchmen Menu: the shared base of every translation unit (0.2.0-preview7, review finding MIN-7).
//
// The add-on used to be ONE translation unit (watchmen_menu.cpp, 11.7k lines, plus about 13k lines of *_game.h / *_ui.h / *_hook.h
// headers that only compiled at one place inside it). It is now about twenty translation units (the list: tools/sources.sh). This
// header holds what more than one of them needs: the logging declaration, the safe memory accessors (inline: the hooks call them
// on hot paths), the region cache, the game model types (Status / Hero / Settings), the code-patch helpers, and EVERY global that
// more than one translation unit reads or writes, as an 'extern' declaration (the definition stays where it was, in the .cpp that
// owns it). The functions a translation unit offers to the others are declared in its own interface header (<name>.h next to
// <name>.cpp); core.cpp's interface is this header.
//
// Include order (every .cpp does exactly this):
//   1. wm_common.h, which includes, in this order: <windows.h> (first: mingw needs __mingw_uuidof before the ReShade headers),
//      <imgui.h> (with ImTextureID = ImU64 and no imconfig.h, as ReShade builds it), <reshade.hpp>, the C / C++ library headers,
//      then the pure headers (no add-on state, each compiles on its own): game.h, ai_sigs.h, misc_sigs.h, ov_sigs.h,
//      phys_sigs.h, cam.h, ov.h, phys.h, ai.h, snd.h, rs_selftest.h, kpw.h, sha256.h, bordello_patch.h, lash_patch_v2.h,
//      levels_checkpoints.h, log_sites.h, controls.h, probes.h, profile_fs.h, report_fs.h (REP_FAULTS set first in the
//      self-test build), rcache.h, fbits.h, script_list.h, settings_ranges.h;
//   2. the translation unit's own interface header;
//   3. the interface headers of the translation units whose functions it calls.
// Every src/*.h compiles on its own (build.sh checks it with -fsyntax-only).
#pragma once
#include <windows.h> // first: mingw needs __mingw_uuidof declared before the ReShade headers
#define ImTextureID ImU64
#define IMGUI_DISABLE_INCLUDE_IMCONFIG_H
#include <imgui.h>
#include <reshade.hpp>

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <wchar.h>
#include <string>
#include <vector>
#include <algorithm>

#include "game.h"
#include "ai_sigs.h"
#include "misc_sigs.h"
#include "ov_sigs.h"
#include "phys_sigs.h"
#include "cam.h"
#include "ov.h"
#include "phys.h"
#include "ai.h"
#include "snd.h"
#include "rs_selftest.h"
#include "kpw.h"
#include "sha256.h"
#include "bordello_patch.h"
#include "lash_patch_v2.h" // v0.1.4: Twilight Lady's exact lash UVs (the v0.1.2 fitted tables: docs/reference/lash_patch_v1.h, not compiled)
#include "levels_checkpoints.h"
#include "log_sites.h"
#include "controls.h"
#include "probes.h"
#include "profile_fs.h"
#ifdef WM_SELFTEST
#define REP_FAULTS 1 // 0.2.0-preview3 review fix: the self-test build lets the host set the free space the report sees
#endif
#include "report_fs.h"
#include "rcache.h"
#include "fbits.h" // 0.2.0-preview7: IEEE float compare on bit patterns (the cost-store filter: no x87 code)
#include "script_list.h" // 0.2.0-preview7 (MIN-8): the one script-list reader (memory access through GlobalMem / CacheMem below)
#include "settings_ranges.h" // 0.2.0-preview7 (NIT-11): the value ranges of the settings (kFields and the sliders)

#define WM_VERSION "0.2.0"

// ---------------------------------------------------------------- core.cpp
extern CRITICAL_SECTION g_log_lock;
extern bool g_log_lock_ready;
extern HANDLE g_log_file;
extern char g_log_path_utf8[MAX_PATH * 3];
void log_open(HMODULE self);
DWORD wm_module_path(HMODULE self, wchar_t *buf, DWORD n); // 0.2.0-preview7 (MIN-13): GetModuleFileNameW (self-test: may be overridden)
bool wm_module_file(HMODULE self, const wchar_t *name, size_t extra, wchar_t *out, char *why, size_t why_n);
enum class lvl { info, warn, error };
// 0.2.0-preview7 (review finding MIN-9): the rule the hook summaries share (it was written out five times). At most once per 10 s
// unless 'force': the time stamp is taken first (so an unchanged check also waits 10 s again); false when no counter changed since
// the last summary; otherwise delta[i] = cur[i] - last[i], 'last' becomes 'cur' and the caller logs. Up to 8 counters.
struct SumState
{
	ULONGLONG tick = 0;
	LONG last[8] = {};
};
template <int N>
static inline bool sum_due(SumState &st, const LONG (&cur)[N], bool force, LONG (&delta)[N])
{
	static_assert(N <= 8, "SumState holds 8 counters");
	const ULONGLONG now = GetTickCount64();
	if (!force && now - st.tick < 10000)
		return false;
	st.tick = now;
	if (memcmp(cur, st.last, sizeof(cur)) == 0)
		return false;
	for (int i = 0; i < N; ++i)
		delta[i] = cur[i] - st.last[i];
	memcpy(st.last, cur, sizeof(cur));
	return true;
}
#ifdef WM_SELFTEST
extern volatile LONG g_test_vq;
extern volatile LONG g_test_log_trunc;
#endif
void wlog(lvl level, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
typedef rc::Cache RCache; // the name (and 'RCache c; c.n = 0;' in the hooks) stays; 64 x 12 bytes = 768 bytes on a hook's stack
extern RCache g_rcache;
extern DWORD g_rcache_thread;
void rcache_begin_frame();
void rcache_end_frame();
bool range_query(uintptr_t addr, size_t size, bool write, RCache *c);
// game thread inside game_step: reads use the per-frame cache; a write (write == true) always asks VirtualQuery (MIN-1)
static inline bool range_ok(uintptr_t addr, size_t size, bool write)
{
	const bool use_cache = !write && g_rcache_thread != 0 && g_rcache_thread == GetCurrentThreadId();
	return range_query(addr, size, write, use_cache ? &g_rcache : nullptr);
}
template <typename T>
static bool rd(uintptr_t addr, T &out)
{
	if (!range_ok(addr, sizeof(T), false))
		return false;
	memcpy(&out, reinterpret_cast<const void *>(addr), sizeof(T));
	return true;
}
template <typename T>
static bool wr(uintptr_t addr, const T &value)
{
	if (!range_ok(addr, sizeof(T), true))
		return false;
	memcpy(reinterpret_cast<void *>(addr), &value, sizeof(T));
	return true;
}
static inline uintptr_t rdp(uintptr_t addr) // read a pointer, 0 on failure
{
	uint32_t v = 0;
	return rd(addr, v) ? v : 0;
}
// 0.2.0-preview7 (MIN-8): script_list.h's memory policy on the game thread: rd / rdp / range_ok (the per-frame region cache inside
// game_step and the post-update phases, a VirtualQuery per access elsewhere)
struct GlobalMem
{
	template <typename T> bool rd(uintptr_t a, T &v) { return ::rd(a, v); }
	uintptr_t ptr(uintptr_t a) { return ::rdp(a); }
	bool range(uintptr_t a, size_t n, bool write) { return range_ok(a, n, write); }
};
static inline bool sane_float(float f, float lim = 1.0e7f)
{
	return isfinite(f) && f > -lim && f < lim;
}
extern bool g_build_ok;
extern bool g_exe_retail; // check_build accepted the Steam retail KapowMulti.exe (game.h ExeKind::retail)
extern const char *g_exe_name; // which game.h kKnownExes entry check_build recognised (nullptr: none)
extern bool g_exe_laa;    // the running exe is large-address-aware (4 GB on 64-bit Windows); a warning when not
bool exe_laa_now();
extern char g_build_msg[256];
extern bool g_text_crc_ok;
extern uint32_t g_text_crc;
bool check_build();
uintptr_t members_of(uintptr_t entity);
int list_count(uintptr_t list);
uintptr_t list_get(uintptr_t list, int i);
int list_read(uintptr_t list, uintptr_t *out, int max_out);
bool in_array(const uintptr_t *a, int n, uintptr_t v);
inline bool sorted_has(const uintptr_t *a, int n, uintptr_t v) { return std::binary_search(a, a + n, v); } // build 8 (review A3): on a sorted snapshot
extern int g_class_cache_n;
bool derives_from(uintptr_t entity, uintptr_t class_global);
struct Hero
{
	bool found = false;
	uintptr_t entity = 0;
	bool human = false;
	float health = 0, max_health = 0;
	float pos[3] = {};
	bool pos_ok = false;
	int32_t invulnerable = 0;
	// v0.1.2 meter: Rorschach (type 0) rage +0x134 / +0x140, Nite Owl (type 1) charge +0x12C / +0x130
	int32_t type = -1;
	bool meter_ok = false;      // type known and both floats readable
	float meter = 0, meter_max = 0, armour = 0;
	// v0.2: the game's IsAIPartner rule 0x678254 (playable definition, no player controller, AI faction not ENEMY)
	bool partner = false;
	bool placeholder = false;
	int32_t phys_state = -1;    // CharacterPhysics members +0x04 (0 on ground, 1 free fall, 2 ragdoll, 3 animation, 4 charge)
};
bool meter_offsets(int32_t type, uint32_t &cur, uint32_t &max);
float max_health_of(uintptr_t mem);
Hero read_hero(uintptr_t entity);
const char *scene_name(int id);
const char *game_mode_name(int m);
// Snapshot shown by the overlay and written by the logger (filled on the game thread every frame).
struct Status
{
	bool libs = false;       // characterlib present
	Hero hero[2];            // 0 Rorschach, 1 Nite Owl
	int game_mode = -1;
	int last_checkpoint = -1;
	bool scene = false;
	float time_mul_game = 1, time_mul_editor = 1;
	int active_characters = 0;
	bool global_invuln = false;
	// v0.2 (spec C): scene control
	int scene_id = -1;          // current level from the last checkpoint id / 100 (-1 unknown)
	bool level_loaded = false;  // SceneCtrlLib -> LevelSceneCtrl present
	bool loading = false;       // MasterSceneCtrl +0x00 pending scene or +0x40 activating
	uintptr_t clm = 0;          // characterlib members (identity: changes when the scripts restart)
	uintptr_t lsc = 0;          // LevelSceneCtrl entity (identity: changes on every level load)
};
extern Status g_status;
void read_status(Status &s);

// ---------------------------------------------------------------- cheats.cpp
struct Settings
{
	bool invuln = false;
	bool invuln_refill = false;
	bool speed_on = false;       // v0.2 "Change game speed" (was slowmo)
	float speed = 0.5f;          //   0.10 .. 3.00 (was slow_factor 0.1 .. 1.0); default 0.5 as 0.1.3's slow motion
	bool freeze_in_menu = false;
	bool freeze_now = false;     // v0.2 hotkey freeze (not saved)
	int mood = 0;                // enemy mood: 0 game default, 1 never attack (preview5; a saved 1 = the old passive becomes this),
	                             //   2 aggressive, 3 ignore you (idle) = the old passive (v0.1.x .. preview4 mode 1)
	bool meter = false;          // infinite rage / charge: v0.1.3 code hooks, decreases blocked at the source
	bool meter_full = false;     //   fallback (v0.1.2 behaviour): meter = max every frame
	bool meter_partner = false;  //   also the AI partner (v0.2: shown in the AI partner section)
	bool meter_armour = false;   //   keep Nite Owl's electric armour up once activated
	bool bordello = false;
	bool lash_soft = true;       //   v0.1.4: with the Bordello box, draw the generic lash sheet blended (Twilight Lady's values)
	bool logger = false;
	// v0.2 combat (spec B)
	float hero_taken = 1.0f, partner_taken = 1.0f, enemy_taken = 1.0f, enemy_health = 1.0f;
	bool one_hit = false, bosses = false;
	bool variant_shuffle = false; // 0.2.0-preview18: random pick among the least-used outfit members (hooks_enemy.cpp gm_hook)
	bool bordello_dancers = false; // 0.2.0-preview24: the dancer outfits (Dancer_* members of the variant test 5 data) may be handed out
	bool bordello_variants = true; // the outfit variants Dominatrix_11 .. _20 (variant tests 4 and 6) may be handed out (off: held back)
	bool unlock_all = false;
	bool partner_invuln = false;
	// v0.2 stats (spec A)
	bool stats = false;
	// v0.2 navigation (spec C); UI choices, not applied by game_step
	bool quick_jump = false;
	int partner_mode = 1;        // teleport: 0 leave, 1 next to me, 2 own saved spot
	bool camera_notify = false;
	int last_level = 9;
	// preview5 (s19/spec_physics.md)
	bool onehit_in_pairs = false; // one-hit kills also inside counters / throws / grabs (default off = the pair guard acts)
	float knockback = 1.0f;       // enemy knockback x1 (off) .. x20
	bool knock_ragdoll = false;   // ragdoll on every hit
	bool knock_bosses = false;    // knockback also on bosses
	int void_rescue = 1;          // 0 off, 1 automatic (while a protection is on), 2 on its own (also without protection)
	int void_mode = 0;            // 0 put him back where he last stood, 1 let the game restart (protected human heroes only)
	bool launch_recorder = true;  // diagnostic: log the frames around a launch
	bool pair_normal = true;      // game speed above 1: normal speed while a human hero is in a paired / placed move
	// 0.2.0-preview6 camera group (s20/research_camera.md; cam_game.h). Mouse sensitivities are in milliradians per pixel
	// (the settings file keeps two decimals).
	bool fov_on = false;          // gameplay camera field of view x fov_mul
	float fov_mul = 1.0f;         //   x0.60 .. x1.60
	bool fov_cuts = false;        //   also during finisher shots
	bool shake_off = false, recoil_off = false, roll_off = false;
	bool dist_on = false;         // gameplay camera distance (experimental)
	float dist_mul = 1.0f;        //   x0.50 .. x2.00
	bool cuts_off = false;        // no finisher / counter camera shots (experimental)
	bool photo_allow = false;     // photo mode (experimental): the button / hotkey work only with this box
	bool photo_hide_hud = true, photo_hide_subs = true, photo_hide_player = false, photo_hide_partner = false, photo_freeze = true;
	float photo_speed = 3.0f, photo_mouse = 2.5f, photo_stick = 2.0f;
	bool photo_invert_y = false;
	bool fp_allow = false;        // first person (experimental)
	int fp_mode = 2;              //   2 follow the game camera (build 11; the only mode since 0.2.0-preview19; 0 / 1 kept in code)
	bool fp_steer = false;        //   mode 1: movement follows the view (experimental, probe P4)
	float fp_fov = 60.0f, fp_up = 0.06f, fp_fwd = 0.10f, fp_near = 0.20f;
	bool fp_hide_head = true;
	float fp_smooth = 0.0f, fp_mouse = 2.5f, fp_stick = 2.0f, fp_yaw_limit = 75.0f;
	// 0.2.0-preview6 overlays group (s20/research_overlays.md; ov_game.h): world overlays, statistics readout
	bool ov_health = false, ov_health_heroes = true, ov_health_self = false, ov_health_numbers = false;
	bool ov_damage = false, ov_damage_heroes = true, ov_damage_others = false;
	bool ov_npc = false;
	float ov_npc_radius = 15.0f;  //   3 .. 60 m from the camera
	int ov_npc_max = 12;          //   1 .. 32, nearest first
	int ov_npc_detail = 0;        //   0 compact, 1 full
	bool ov_npc_heroes = false, ov_show_disabled = false;
	bool ov_engine_stats = false;
	bool ov_draw_closed = false;  // (experimental) the 'OSD' overlay + reshade_overlay event
	// 0.2.0-preview6 physics group (s20/research_physics.md; phys_game.h). The "allow" boxes, the gun and the unknown-build box are
	// session only (not in the settings file); the others are saved in [physics].
	int pg_bring_max = 12;        // bring enemies: at most 1 .. 24
	bool pg_bring_fighting = true; //   only enemies already fighting (m_iStateOfMind 1)
	bool pg_persist = false;      // keep dead bodies as ragdolls (experimental; StateDead patches)
	bool pg_keep = false;         // keep dead bodies when areas are tidied (experimental; 0x68F295)
	bool pg_bodies_allow = false; // bring / stack bodies (experimental; session only)
	bool pg_kick = false;         // kick dead bodies (experimental)
	float pg_kick_strength = 1.0f; //   x0.5 .. x3
	bool pg_gun = false;          // physics gun (experimental; session only)
	float pg_gun_throw = 20.0f;   //   5 .. 40 m/s
	bool pg_gun_living = false;   //   also living enemies on the floor
	bool pg_fly_allow = false;    // noclip / fly (experimental; session only)
	int pg_fly_mode = 0;          //   0 through walls, 1 fly (walls stop)
	float pg_fly_speed = 8.0f;    //   2 .. 30 m/s
	int pg_fly_up = 'R', pg_fly_down = 'C'; // Windows key codes
	bool pg_px_unknown = false;   // PhysX writes on an unknown PhysX build (experimental; session only)
	// 0.2.0-preview6 ai_heroes group (s20/research_ai_heroes.md; ai_game.h). Saved in [ai]: hero speed (3 keys), skip_tours, stats_extra
	// and the two radii; everything else is session only.
	bool ai_practice = false;     // practice mode (experimental)
	bool ai_pr_full = true;       //   keep dummies at full health
	bool ai_pr_noko = true;       //   dummies can't be knocked out (m_nminhealth 1; below the KillNode the game still kills)
	bool ai_dance_allow = false;  // dance / taunt commands (experimental)
	int ai_dance_move = 70;       //   ANIMATION_STATE id, -2 mixed
	float ai_dance_radius = 15.0f; //  3 .. 40 m
	bool ai_clear_allow = false;  // clear the room (experimental)
	float ai_clear_radius = 30.0f; //  5 .. 100 m
	bool ai_clear_whole = false;  //   every active enemy of the level
	bool ai_speed_on = false;     // hero speed separate from game speed
	float ai_speed = 1.0f;        //   0.50 .. 1.50
	bool ai_speed_partner = false; //  also the AI partner
	bool ai_swap_allow = false;   // swap heroes (experimental)
	bool ai_weapon_allow = false; // hero weapons (experimental)
	bool ai_weapon_keep = false;  //   my weapon never breaks
	bool ai_skip_tours = false;   // let me skip every camera scene (experimental)
	bool ai_stats_extra = false;  // finisher / stomp / throw / combo counts (experimental; three code hooks)
	// 0.2.0-preview6 misc group (s20/research_misc.md; misc_game.h): sound quick toggles, saved in [sound]. Factor sent to SoundCtrl =
	// off ? 0 : level (0..1), on top of the Options volumes; nothing is written to SETTINGS.kpw.
	bool snd_music_off = false, snd_effects_off = false, snd_voice_off = false;
	float snd_music_lvl = 1.0f, snd_effects_lvl = 1.0f, snd_voice_lvl = 1.0f;
	// 0.2.0-preview11: mouse camera sensitivity, a multiplier on the game's own Options value (misc_game.cpp)
	bool mouse_on = false;
	float mouse_mul = 1.0f;
	float mouse_vmul = 1.0f;      // 0.2.0-preview16: the vertical multiplier on its own (mouse_mul is the horizontal one); code patch at 0x763482
	                              // applies mouse_vmul / mouse_mul to the vertical axis (installed when first needed)
	bool mouse_invert = false;    // vertical inverted
};
extern Settings g_want;
extern Settings g_have;
extern bool g_overlay_open;
// Small action queue for buttons and hotkeys (filled by the overlay / the hotkey poll, drained by the game-thread
// step). v0.2: entries carry two integers (checkpoint id, slot ...).
enum class Action { none, log_status_now, undo_all, d3_verify, skin_check,
	load_cp, restart_cp, restart_level, quick_jump, tp_save, tp_go, tp_go_cp, stats_reset, stats_log,
	apply_saved, reset_settings, discard_saved,
	prof_backup, prof_locate, prof_log_path, prof_restore, prof_restore_next, prof_run_pending, prof_cancel_pending, prof_apply,
	report };
struct Act { Action kind; int32_t a, b; };
extern CRITICAL_SECTION g_queue_lock;
extern Act g_queue[16];
extern int g_queue_len;
extern bool g_invuln_applied;
extern ULONGLONG g_void_pause_until;
extern uintptr_t g_void_pause_ent;
// build 8 (review A2): a saved game value is keyed by the entity address AND its identity (members pointer + session id): an
// object freed and another allocated at the same address between two frames no longer inherits the old entry
struct SavedInt { uintptr_t entity; int32_t value; uintptr_t members; uint32_t sid; };
inline SavedInt saved_make(uintptr_t e, int32_t value)
{
	uint32_t sid = 0;
	rd(e + game::kEntSessionId, sid);
	return { e, value, rdp(e + game::kEntMembers), sid };
}
inline bool saved_same(const SavedInt &sv, uintptr_t e)
{
	uint32_t sid = 0;
	return sv.entity == e && rdp(e + game::kEntMembers) == sv.members && rd(e + game::kEntSessionId, sid) && sid == sv.sid;
}
extern int g_partner_saved_n;
extern SavedInt g_mind_saved[512];
extern int g_mind_saved_n;
extern int g_passive_count;
extern int g_passive_skipped_bosses;
extern bool g_time_owned;
extern bool g_reload_undo;
extern int g_mind_saved_mode;

// ---------------------------------------------------------------- core.cpp
extern HMODULE g_addon_module;
extern HMODULE g_reshade_module;
void pin_self();
void hex_bytes(const uint8_t *p, size_t n, char *out, size_t out_size);
bool sig_check(const game::Signature &sig, char *why, size_t why_size);
void make_rel(uint8_t *out, uint8_t op, uintptr_t at, uintptr_t target);
#ifdef WM_SELFTEST
bool test_cw_fails();
#endif
bool code_write(uintptr_t va, const uint8_t *expect, const uint8_t *repl, size_t n);
bool code_holds(uintptr_t va, const uint8_t *bytes, size_t n);
bool code_restore(uintptr_t va, const uint8_t *ours, const uint8_t *orig, size_t n);
// build 10 (build-8 review leftover): what a failed, rolled-back multi-site install left behind
struct CodeSite { uintptr_t va; const uint8_t *orig; size_t n; };
int code_sites_left(const CodeSite *s, int n);
const char *code_left_text(int left, bool gated, char *buf, size_t bn);
uint8_t *tramp_page();                    // opened for writing (execute + read + write)
void tramp_seal(const void *p, size_t n); // 0.2.0-preview15: flush + back to execute + read (review NIT-3)

// ---------------------------------------------------------------- hooks_enemy.cpp
typedef uint32_t(__cdecl *Handler_fn)(void *ctx, void *args);
extern volatile LONG g_passive_live;
extern bool g_passive_hooks;
extern bool g_feat_passive_ok;
extern bool g_passive_install_tried;
extern char g_passive_hook_msg[400];
extern volatile LONG g_hk_aggr_calls;
extern volatile LONG g_hk_aggr_zeroed;
extern volatile LONG g_hk_ai_calls;
extern volatile LONG g_hk_ai_zeroed;
extern volatile LONG g_hk_eval_filtered;
extern volatile LONG g_hk_ai_woken;
extern volatile LONG g_hk_eval_forced;
extern volatile LONG g_hz_n;
template <typename T>
static bool hrd(RCache &c, uintptr_t a, T &out)
{
	if (!range_query(a, sizeof(T), false, &c))
		return false;
	memcpy(&out, reinterpret_cast<const void *>(a), sizeof(T));
	return true;
}
static inline uintptr_t hrdp(RCache &c, uintptr_t a)
{
	uint32_t v = 0;
	return hrd(c, a, v) ? v : 0;
}
// build 10 (build-8 review leftover): one copy of the class-parent walk and of the IsAIPartner rule (core.cpp), used by the
// game thread (derives_from, read_hero, the AI group) and by the hooks (with the hook's own RCache)
bool hk_class_derives(RCache &c, uintptr_t cls, uintptr_t base);
bool hk_derives(RCache &c, uintptr_t entity, uintptr_t base);
int hk_ai_partner(RCache &c, uintptr_t m);
bool derives_from_base(uintptr_t entity, uintptr_t base);
extern volatile LONG g_ai_gate_live;
extern volatile LONG g_ai_gate_n;
extern volatile uint32_t g_ai_gate_ents[64];
extern volatile LONG g_hk_ai_react;
extern volatile LONG g_hk_ai_atk;
extern volatile LONG g_hk_na_partner;          // build 11 (hooks_enemy.cpp)
extern volatile LONG g_hk_na_partner_pass;     // 0.2.0-preview15: forced / paired partner attacks let through
extern volatile LONG g_ai_partner_noatk_e;     // build 11 (ai_game.cpp): the AI partner whose attack starts are refused, 0 = none
extern bool g_ai_park_box, g_ai_partner_noatk_box, g_ai_parked_view;
extern long g_ai_park_repaused_view;
extern bool g_ai_react_hook;
extern bool g_ai_feat_react;
extern bool g_sweep_hook, g_feat_sweep;            // 0.2.0-preview17 sweep guard (hooks_enemy.cpp)
extern bool g_gm_hook, g_feat_gm;                  // 0.2.0-preview18 variant shuffle (hooks_enemy.cpp)
extern volatile LONG g_gm_live, g_hk_gm_calls, g_hk_gm_shuffled, g_hk_gm_requested;
extern volatile LONG g_gm_hide, g_hk_gm_hidden; // 0.2.0-preview24: dancer members held back / picks where they were
extern volatile LONG g_gm_hide_var, g_hk_gm_var_hidden, g_hk_gm_var_seen; // Dominatrix_11 .. _20 held back / picks where they were / most seen in one list
constexpr int kGmSlots = 32; // 0.2.0-preview24: 32 (was 16; the test data has 23 members)
extern bool g_of_hook, g_feat_of;                  // 0.2.0-preview19 outfit log (hooks_enemy.cpp)
extern volatile LONG g_of_live, g_hk_of_calls;
extern bool g_of_want;                             //   the box (session only)
extern LONG g_idle_wake0, g_idle_woken_last;        // 0.2.0-preview19 (TODO 1m): level wake-ups re-zeroed while "ignore you" was on
extern volatile LONG g_hk_gm_max_n, g_hk_gm_at[kGmSlots];
extern volatile LONG g_hk_sweep_calls, g_hk_sweep_skipped;
extern bool g_ai_react_tried;
extern char g_ai_react_msg[320];
extern volatile LONG g_noatk_live;
extern bool g_noatk_hooks;
extern bool g_feat_noatk_ok;
extern bool g_noatk_install_tried;
extern bool g_noatk_tutorial_logged;
extern char g_noatk_msg[400];
extern volatile LONG g_hk_na_req;
extern volatile LONG g_hk_na_grant;
extern volatile LONG g_hk_na_counter;
extern volatile LONG g_hk_na_exec;

// ---------------------------------------------------------------- meter.cpp
extern volatile LONG g_meter_live;
extern volatile LONG g_meter_partner_live;
extern bool g_meter_hooks;
extern bool g_feat_meter_ok;
extern bool g_meter_install_tried;
extern char g_meter_hook_msg[400];
extern volatile LONG g_hk_rage_calls;
extern volatile LONG g_hk_rage_blocked;
extern volatile LONG g_hk_elec_calls;
extern volatile LONG g_hk_elec_blocked;
extern volatile LONG g_hk_grenade_blocked;
extern volatile LONG g_hk_armour_blocked;

// ---------------------------------------------------------------- cheats.cpp
extern bool g_time_blocked_coop;
extern bool g_warned_coop;
extern bool g_time_held_loading;
extern bool g_warned_loading;
extern float g_time_last_target;
extern bool g_pair_now;
extern bool g_pair_hold;
extern bool g_pair_hold_logged;

// ---------------------------------------------------------------- frame.cpp
extern bool g_feat_phys_ok;
extern int g_phys_over;
extern int g_phys_limit;

// ---------------------------------------------------------------- bordello.cpp
extern volatile LONG g_bordello_on;
extern bool g_hook_installed;
extern CRITICAL_SECTION g_bordello_lock;
extern char g_bordello_last_enemies[200];
extern char g_bordello_last_sound[200];
extern volatile LONG g_bordello_patched;
extern volatile LONG g_bordello_refused;
extern volatile LONG g_bordello_already;
extern volatile LONG g_bordello_offnotes;
extern volatile LONG g_lash_on;
extern volatile LONG g_lash_hits_a;
extern volatile LONG g_lash_hits_b;
extern volatile LONG g_lash_nomatch;
extern bool g_lash_installed;
extern bool g_feat_lash_ok;
extern char g_lash_msg[300];
extern volatile LONG g_d3_armed;
extern int g_d3_want;      // build 11: what the Bordello box asks for (g_d3_armed follows it at the main menu)
extern bool g_at_menu;     // build 11: the game is at the main menu (ProjectLib game mode 4)
extern volatile LONG g_d3_latch;
extern volatile LONG g_cnt_h_d3;
extern volatile LONG g_cnt_h_orig;
extern volatile LONG g_cnt_s_d3;
extern volatile LONG g_cnt_s_orig;
extern volatile LONG g_cnt_badflags;
extern volatile LONG g_load_gen;
extern volatile LONG g_d3_sticky_on;
extern volatile LONG g_cnt_h_kept;
extern volatile LONG g_cnt_badflags_s_d3;
extern bool g_feat_d3_ok;
extern bool g_d3_valid;
extern bool g_d3_installed;
extern bool g_d3_site_bad;
extern bool g_d3_sha_bad;
extern char g_d3_msg[400];
extern wchar_t g_d3_wpath_h[MAX_PATH];
extern wchar_t g_d3_wpath_s[MAX_PATH];
extern unsigned long long g_d3_size_h;
extern unsigned long long g_d3_size_s;
extern char g_d3_sha_h[65];
extern char g_d3_sha_s[65];
extern ULONGLONG g_d3_retry_at;
// v0.1.4: Dominatrix_3 builds known to cut Dominatrix_5's textureSheetsDescription (their Dominatrices.fragment is
// cut every 0x2800 bytes; a cut falls inside D5's string and the engine reads a string only within one chunk part):
// still accepted, but the Bordello section shows a yellow line. Matched by block_h_z sha256 (from the manifest, and
// again from the SHA-256 check when it runs) or, for a manifest without sha256, by size [measured: the two builds].
struct D3Known { const char *sha; unsigned long long size; const char *name; };
static const char *const kD3DefectLine = "these Dominatrix_3 files cut Dominatrix_5's skin settings (white hands); install the 0.1.4 watchmen_menu_data";
extern const D3Known * g_d3_defect;
extern volatile LONG g_d3_verify_state;
extern LONG g_d3_verify_seen;
extern char g_d3_verify_msg[400];
extern bool g_bl_seen_any;
extern char g_bordello_last_path[200];
extern char g_skin_msg[480];
// modelNames of a BaseModel (list(string) embedded at +0x19C). Unreadable elements become "".
static const int kMaxNames = 16;
struct Names { int n = 0; char s[kMaxNames][96]; };

// ---------------------------------------------------------------- hooks_enemy.cpp
extern volatile LONG g_dmg_live;
extern volatile LONG g_hk_dh_calls;
extern volatile LONG g_hk_dh_scaled;
extern volatile LONG g_hk_dh_kills;
extern volatile LONG g_hk_dh_boss_skip;
extern volatile LONG g_hk_dh_gamekill;
extern volatile LONG g_hk_dh_pair_skip;
// launch recorder (2.3): the last 16 DecreaseHealth calls, filled in the hook (fixed ring, counters only)
struct DhRec { uint32_t self, inflictor; float d0, d1, gt; uint32_t died, paired; };
extern DhRec g_dh_ring[16];
extern volatile LONG g_dh_ring_n;
extern bool g_dmg_hooks;
extern bool g_feat_dmg_ok;
extern bool g_dmg_install_tried;
extern char g_dmg_msg[400];
extern volatile LONG g_kb_live;
extern bool g_kb_hooks;
extern bool g_feat_kb_ok;
extern bool g_kb_install_tried;
extern char g_kb_msg[400];
extern volatile LONG g_hk_gd_calls;
extern volatile LONG g_hk_gd_hits;
extern volatile LONG g_hk_gd_pushed;
extern volatile LONG g_hk_gd_knocked;
extern volatile LONG g_hk_gd_flung;
extern volatile LONG g_hk_gd_paired;
extern volatile LONG g_hk_gd_safe;
extern volatile LONG g_hk_gd_safe_skipped;
extern volatile LONG g_hk_gd_pose_dropped;   // 0.2.0-preview15: remapped poses the game replaced before using them
extern volatile LONG g_hk_gd_kills;          // 0.2.0-preview15: hero hits that killed (seen by the knockback hook)
extern volatile LONG g_hk_gd_kill_nofling;   // 0.2.0-preview15: of those, kills where the game did not reach its death branch (no 3.5)
// hits handed to 'present' (stale launch vectors, enemies landing outside the level) and to the post-update queue (safe
// ragdoll collision). Written by the hook only; game thread throughout.
struct KbHit { uint32_t ent, vm, hero_vis, enemy_vis; float gt, start[3], wrote[3]; uint8_t alive, has_wrote; };
extern KbHit g_kb_ring[32];
extern volatile LONG g_kb_ring_w;
extern LONG g_kb_ring_r;
extern LONG g_kb_safe_r;
extern volatile LONG g_dmgnum_live;
extern ov::DmgRing g_dn_ring;
extern volatile LONG g_dn_pushed;
extern volatile LONG g_ai_sinks_live;
extern bool g_ai_sinks;
extern bool g_ai_feat_sinks;
extern bool g_ai_sinks_tried;
extern char g_ai_sinks_msg[320];
extern volatile LONG g_st_partner_fin;
extern volatile LONG g_st_finishers;
extern volatile LONG g_st_partner_throws;
extern volatile LONG g_st_stomps;
extern volatile LONG g_st_partner_combos;
extern volatile LONG g_hk_ai_sink_calls;
extern volatile LONG g_st_throws;
extern volatile LONG g_st_combos;
extern volatile uint32_t g_ai_ach_self;
extern volatile LONG g_ai_chain_cur;
extern volatile LONG g_ai_chain_best;
extern volatile LONG g_ai_chain_gap;
extern volatile LONG g_ai_chain_any;
extern volatile LONG g_ai_pa4_live;
struct AiHit
{
	uint32_t frame, victim, inflictor;
	float before, after;
	int32_t aid, victim_state, att_special, att_uattack;
	uint8_t who_v, who_i, ko, real;
};
extern AiHit g_ai_hits[64];
extern volatile LONG g_ai_hits_w;
extern volatile LONG g_stats_live;
extern volatile LONG g_st_partner_hits;
extern volatile LONG g_st_hits_dealt;
extern volatile LONG g_st_partner_dmg;
extern volatile LONG g_st_dmg_dealt;
extern volatile LONG g_st_partner_kos;
extern volatile LONG g_st_kos;
extern volatile LONG g_st_other_kos;
extern volatile LONG g_st_hits_taken;
extern volatile LONG g_st_calls;
extern volatile LONG g_st_dmg_taken;
extern volatile LONG g_st_downed;
extern ULONGLONG g_st_since;
extern SYSTEMTIME g_st_since_local;
extern bool g_stats_hook;
extern bool g_feat_stats_ok;
extern bool g_stats_install_tried;
extern char g_stats_msg[400];
enum : int { W_NONE = 0, W_HUMAN = 1, W_PARTNER = 2, W_OTHER = 3 };
extern uintptr_t g_level_lsc;
extern ULONGLONG g_level_since;

// ---------------------------------------------------------------- level.cpp
extern bool g_unlock_applied;
extern int g_unlock_saved_n;
extern char g_unlock_msg[200];
extern bool g_feat_ability_ok;
extern bool g_feat_cp_ok;
extern bool g_feat_qj_ok;
extern char g_cp_feat_msg[300];
extern char g_cp_msg[300];
extern ULONGLONG g_cp_last_req;
extern ULONGLONG g_cp_soft_at;
extern bool g_cp_r8_refused;
// what the request wrote and what was there before, so a request the game never picked up can be withdrawn
struct LoadWatch { bool active; ULONGLONG t0; int32_t scene, cp; bool started; uintptr_t mscm, gsc; uint32_t scene_ptr; int32_t old4, old8, old24; bool wrote24; };
extern LoadWatch g_load_watch;
struct SceneObjs { uintptr_t gsc_e, gsc, sclm, msc, mscm, lsc, lscm; };
extern int32_t g_progress_cp;
extern volatile LONG g_cam_live;
extern bool g_cam_feat_ok;
extern volatile LONG g_pg_live;
extern bool g_pg_hook_ok;
extern volatile LONG g_ai_live;
extern bool g_ai_hook_ok;
extern volatile LONG g_snd_live;
extern bool g_snd_hook_ok;
typedef uint8_t(__fastcall *SendByHash_fn)(void *self, void *edx, uint32_t hash, void *args);
typedef void(__fastcall *SetPropertyByHash_fn)(void *self, void *edx, uint32_t hash, void *value, uint32_t zero); // 0x510737, ret 0xC
// preview5: rescue = a void rescue of one hero (ents[0]); enemy_void = a flung enemy handed to the game's out-of-world kill
// (or put back at its start); both use CharacterRoot.command_teleport like the teleport slots
enum class EngKind : int { teleport = 0, quick_jump = 1, ability_refresh = 2, profile = 3, rescue = 4, enemy_void = 5 };
struct EngReq
{
	EngKind kind;
	ULONGLONG deadline;
	int32_t scene_id, cp_id;
	float pos[3], q[4];
	int partner_mode;            // 0 leave, 1 next to me, 2 own spot (ppos / pq)
	bool has_pspot;
	float ppos[3], pq[4];
	bool camera;
	char label[64];
	uintptr_t ents[2];           // ability_refresh: the heroes (entities) to recompute
	int prof_op;                 // profile (0.2.0-preview2): ProfEngOp
	int32_t prof_arg;            //   its argument (command_load type)
};
extern CRITICAL_SECTION g_eng_lock;
extern volatile LONG g_eng_n;
extern volatile LONG g_eng_res_n;
extern volatile LONG g_eng_live;
extern bool g_eng_hook;
extern bool g_eng_hook_failed;
extern bool g_feat_tp_ok;
extern bool g_feat_tp_cam_ok;
extern bool g_feat_prof_eng_ok;
extern char g_tp_feat_msg[300];
extern volatile LONG g_hk_upd_calls;
extern volatile LONG g_hk_tp_ok;
extern volatile LONG g_hk_tp_refused;
SendByHash_fn sbh();
extern ULONGLONG g_rec_quiet_until;

// ---------------------------------------------------------------- profile_game.cpp
extern char g_prof_ini_dir8[MAX_PATH * 3];
extern bool g_backup_on_start;
extern bool g_editor_file_mode;
extern bool g_backup_copy;
extern char g_backup_copy_dir8[MAX_PATH * 3];
extern bool g_feat_prof_ok;
extern char g_prof_feat_msg[300];
extern bool g_prof_layout_fail;
extern char g_prof_layout_msg[220];
enum PState { PS_S0 = 0, PS_S1 = 1, PS_S2 = 2 };
struct ProfGame
{
	int state = PS_S2;
	bool idle = false;
	bool scripts = false;
	uintptr_t gsc_e = 0, gsc_m = 0, pc_m = 0, lps_e = 0, set_e = 0;
	int32_t lastsave = -2, curop = -1, oom = 0, owned = 0;
	char label[96] = "";   // game_state for manifests and the panel
	char why[200] = "";    // why it is not S0 / S1
};
struct ProfLoc
{
	bool tried = false, ok = false;
	bool empty = false;              // the folder holds neither profile file (disaster recovery: restore only)
	wchar_t dir[MAX_PATH] = L"", root[MAX_PATH] = L"";
	char dir8[MAX_PATH * 3] = "", root8[MAX_PATH * 3] = "";
	wchar_t root2[MAX_PATH] = L"";   // the second backup location ("" = off)
	char root2_8[MAX_PATH * 3] = "";
	char root2_msg[300] = "";        // why there is no second location
	bool root_in_game = false;       // the backups folder next to the profile is inside the game folder
	char msg[900] = "";
};
extern ProfLoc g_ploc;
struct DiskView
{
	bool read = false;
	pfs::Blob b[pfs::kFiles];
	bool read_ok[pfs::kFiles] = {};
	bool parse_ok[pfs::kFiles] = {}, roundtrip[pfs::kFiles] = {};
	char parse[pfs::kFiles][160] = {};
	kpw::File f[pfs::kFiles];
	bool prog_ok = false;            // PROGRESS parses, round-trips byte for byte and decodes
	kpw::Progress g;
	char mtime[pfs::kFiles][32] = {};
	char summary[300] = "";
};
extern DiskView g_disk;
extern std::vector<pfs::BackupInfo> g_blist;
extern uint32_t g_blist_bytes;
extern bool g_blist_dirty;
extern int g_blist_more;
extern pfs::Pending g_pend;
extern char g_pend_hold[400];
extern int g_pend_hold_level;
extern bool g_abil_ids_ok;
extern char g_abil_note[300];
extern char g_prof_msg[900];
extern int g_prof_msg_level;
extern char g_prof_offer[128];
extern ProfGame g_pg;
extern bool g_prof_view_wanted;
extern kpw::Progress g_mem;
extern bool g_mem_ok;
extern char g_mem_why[220];
struct EdUi
{
	bool on = false;
	int route = 0;                 // 1 = Route A (memory, main menu), 2 = Route B (file, title screen)
	kpw::Progress base, edit;      // edit = base + the staged changes
	bool show_settings = false;
	int restore_choice = 0;        // 0 both, 1 PROGRESS only, 2 SETTINGS only
	char sel[128] = "";            // backup chosen in the list
	int sel_status = 0;
	bool sel_prog_ok = false;
	kpw::Progress sel_prog;        // the chosen backup's PROGRESS (restore dialog diff)
	bool details[48] = {};
};
extern EdUi g_ed;

// ---------------------------------------------------------------- level.cpp
struct TpSlot { bool used; int32_t scene_id; float pos[3], q[4]; bool partner; float ppos[3], pq[4]; char label[48]; };
extern TpSlot g_tp[4];
extern char g_tp_msg[300];
extern bool g_ini_dirty_slots;
extern float g_gt_now;
extern bool g_kill_ok;
extern float g_kill_y;
extern double g_fps;
struct RecFrame { float gt; uint32_t ms; float pos[3]; int8_t phys; uint8_t dcc, charge, grapple, ragdoll; };
struct Rec { RecFrame f[64]; int n, i; ULONGLONG rearm; };
extern Rec g_rec[2];
extern int g_rec_dumps;
// build 5 review: the history covers 128 frames (0.3 s of game time up to about 400 fps; 16 frames were only 0.19 s at the
// user's ~82 fps, which made the steady test and the T3 threshold depend on the frame rate) [code; fps from the user's log]
constexpr int kVH = 128;
struct VoidHero
{
	uintptr_t ent;
	float hist_gt[kVH], hist_pos[kVH][3];
	int hist_n, hist_i;
	float safe_gt[8], safe_pos[8][3];
	int safe_n, safe_i;
	float safe_last_gt;
	bool falling;
	float fall_start_gt, last_descend_gt, prev_y;
	float t3_gt;              // < 0: no launch seen (kept 5 s after the launch, spec P 2.2; never reset by a safe sample)
	bool post_launch;         // a multi-frame launch was seen: no safe samples until a rescue, a checkpoint or his return
	float launch_gt;          // start of that launch (game time)
	int32_t launch_cp;        // last checkpoint id when it started
	bool pending, pending_recheck, check, rechecked, gave_up, limit_logged, left_logged;
	float check_gt, target[3], trig_y;
	ULONGLONG rescue_ms[3], fail_ms[3], next_try_ms, gave_up_ms;
};
extern VoidHero g_vh[2];
extern int g_void_rescues;
extern int g_void_refused;
extern int g_void_restarts;
extern char g_void_msg[300];
extern int g_void_level;
// build 5 review: only hits that wrote a launch vector are followed (a rag-only knockdown at x1 or a push is never acted on).
// A living one is handed to the game only with evidence of the fling (its ragdoll started and it moved at least 5 m) and the
// game's own off-mesh signal: after it is back on its feet (physics state 0 / 1) it stays more than 4 m from its breadcrumb
// (the last position on the AI mesh, kCR_Breadcrumb) for 3 s of game time. The time window starts when it gets up.
struct Flung
{
	uintptr_t ent, vm;
	float gt, start[3], wrote[3];
	bool has_wrote, alive, consumed, cleared, handed, below, sent_back, rag_seen;
	float below_gt, handed_gt, up_gt, off_gt, peak;
	int tries;
};
extern Flung g_flung[64];
extern int g_flung_n;
extern LONG g_kb_stale;
extern LONG g_kb_handed;
extern LONG g_kb_below;
extern LONG g_kb_back;
extern LONG g_kb_stale_logged;

// ---------------------------------------------------------------- settings.cpp
struct KeyDef { uint8_t vk; ImGuiKey im; const char *name; uint8_t refuse; }; // refuse: 0 ok, 1 game key, 2 system key
extern const KeyDef kKeys[73];
enum : uint8_t { HKM_CTRL = 1, HKM_SHIFT = 2 };
struct Binding { uint8_t vk, mods; };
enum HkId { HK_INVULN, HK_METER, HK_SPEED, HK_FREEZE, HK_MOOD, HK_TP_SAVE1, HK_TP_GO1, HK_RESTART_CP,
	HK_TP_SAVE2, HK_TP_GO2, HK_TP_SAVE3, HK_TP_GO3, HK_TP_SAVE4, HK_TP_GO4, HK_SPEED_025, HK_SPEED_05, HK_SPEED_1, HK_SPEED_2,
	HK_ONE_HIT, HK_RESTART_LEVEL, HK_STATUS, HK_REPORT,
	HK_NEVER_ATTACK, HK_KNOCKBACK, HK_KNOCK_RAGDOLL, HK_VOID_RESCUE, // preview5, unbound by default
	HK_PHOTO, HK_FP, HK_FOV, HK_CUTS, HK_SHAKE, // 0.2.0-preview6 camera group (photo Ctrl+P, the others unbound)
	HK_OVERLAYS, // 0.2.0-preview6 overlays group (unbound)
	HK_BRING_ENEMIES, HK_BRING_BODIES, HK_STACK_BODIES, HK_GUN_GRAB, HK_GUN_THROW, HK_FLY, // 0.2.0-preview6 physics group (unbound)
	HK_GUN_TURN_L, HK_GUN_TURN_R, HK_GUN_TILT_U, HK_GUN_TILT_D, HK_GUN_NEAR, HK_GUN_FAR, // 0.2.0-preview22 physics gun turning (unbound)
	HK_PRACTICE, HK_CLEAR_ROOM, HK_SWAP, HK_HERO_SPEED, // 0.2.0-preview6 ai_heroes group (unbound)
	HK_MUSIC, HK_ALL_SOUND, // 0.2.0-preview6 misc group (unbound)
	HK_COUNT };
struct HkDef { const char *key, *label; Binding def; };
extern char g_hk_load_msg[600];
extern const HkDef kHk[HK_COUNT];
extern float g_kb_last;
extern Binding g_hk[HK_COUNT];
extern bool g_hk_enabled;
extern bool g_hk_prev[HK_COUNT];
extern bool g_hk_suppress;
extern ULONGLONG g_hk_suppress_until;
extern ULONGLONG g_hk_double_at[HK_COUNT];
extern ULONGLONG g_hk_r8_at[HK_COUNT];
extern ULONGLONG g_ini_save_at;
extern char g_hk_last[160];

// ---------------------------------------------------------------- cam_game.cpp
extern char g_cam_feat_msg[240];
extern CRITICAL_SECTION g_cam_lock;
extern bool g_cam_lock_ready;
extern volatile LONG g_cam_vis_calls;
extern volatile LONG g_cam_vis_stale;
extern volatile LONG g_cam_writes;
extern volatile LONG g_cam_steer_writes;
extern volatile LONG g_cam_steer_pre;
extern LONG g_cam_fp_game_miss; // build 11 (cam_game.cpp)
extern volatile LONG g_cam_restores;
extern volatile LONG g_cam_pre_calls;
extern volatile LONG g_cam_foreign;
extern volatile LONG g_cam_post_calls;
extern volatile LONG g_cam_fov_writes;
extern volatile LONG g_cam_insane;
extern volatile LONG g_cam_bone_fail;
extern volatile DWORD g_cam_tid_pre;
extern volatile DWORD g_cam_tid_post;
extern volatile DWORD g_cam_tid_present;
struct HookHeroes { int n; uintptr_t e[2]; bool human[2]; int active; };
enum class CamSt { off, starting, on, stopping };
extern CamSt g_photo_st;
extern CamSt g_fp_st;
extern volatile LONG g_cam_btn_photo;
extern volatile LONG g_cam_btn_fp;
extern char g_photo_msg[300];
extern char g_fp_msg[300];
extern int g_photo_msg_level;
extern int g_fp_msg_level;
extern const char * g_fp_handed_logged;
extern LONG g_shake_cleared;
extern LONG g_recoil_cleared;
extern LONG g_roll_cleared;
extern int g_cut_held;
extern LONG g_cut_seen_active;
extern int g_dist_n;
extern int g_dist_cams;
enum { P_FRAME = 0, P_HEAD, P_PHOTO, P_MOVE, P_CUTS, P_COUNT };
extern const char *const kProbeLabel[P_COUNT];
extern bool g_probe_want[P_COUNT];
extern bool g_probe_run[P_COUNT];
extern probe::File g_probe_file[P_COUNT];

// ---------------------------------------------------------------- ov_game.cpp
extern bool g_ov_feat_world;
extern bool g_ov_feat_stats;
extern bool g_ov_feat_gc;
extern bool g_ov_feat_log;
extern char g_ov_world_msg[200];
extern char g_ov_stats_msg[200];
extern char g_ov_log_msg[200];
struct OvCam
{
	bool ok = false, full_ok = false;
	ov::CamIn in = {};
	char why[96] = "not read yet";
	float fov = NAN, aspect = NAN, nearc = NAN, farc = NAN, residual = NAN;
	ULONGLONG full_at = 0;
	uintptr_t M = 0;
};
extern OvCam g_ovc;
enum OvKind : uint8_t { OVK_BAR = 0, OVK_LABEL, OVK_FLOAT };
struct OvItem
{
	uint8_t kind, nlines;
	float ndc[2], depth, scale, frac, alpha;
	ImU32 bar_col;
	ImU32 col[4];
	char line[4][120];
};
constexpr int kOvItems = 200;
extern OvItem g_ov_items[kOvItems];
extern int g_ov_items_n;
extern char g_ov_stats_lines[6][240];
extern int g_ov_stats_n;
extern CRITICAL_SECTION g_ov_lock;
extern bool g_ov_lock_ready;
extern float g_ov_disp[2];
extern volatile LONG g_ov_calls[3][2];
extern int g_ov_last_imgui_frame;
extern volatile LONG g_ov_drawn_frames;
extern volatile LONG g_ov_crosshair, g_ov_items_closed, g_ov_crosshair_frames; // 0.2.0-preview16: the physics gun crosshair in photo mode
extern bool g_ov_registered;
extern bool g_ov_hidden;
extern char g_ov_hide_why[120];
struct OvChar
{
	uintptr_t e, m;
	int32_t type;
	float health, maxh;
	bool hero, human, partner, enabled;
	float pivot[3], anchor[3];   // anchor = AI brain eye (else pivot + 1.8 m)
	bool eye_ok;
	float dist;                  // from the camera position
	int hero_index;
};
extern OvChar g_ov_chars[128];
extern int g_ov_nchars;
struct OvAnim
{
	uintptr_t ac, am, bl, b0, bb, pl, pe, pg, est;
	uint32_t blraw, plraw;
	int32_t slots, n, id;
	float weight, pos, played;
	int32_t looping;
	char name[64];
	bool ok;
};
extern int g_dn_dropped;
extern char g_dn_msg[300];
extern bool g_gc_want;
extern int g_gc_page_want;
extern int g_gc_written;
extern char g_gc_msg[300];
extern int g_gc_msg_level;
extern ov::LogRing * g_elog;
extern CRITICAL_SECTION g_elog_lock;
extern bool g_elog_want[2];
extern bool g_elog_mirror;
extern int g_elog_patched[2];
extern int g_elog_skip_bytes[2];
extern int g_elog_skip_cross[2];
extern volatile LONG g_elog_fmt_mismatch;
extern volatile LONG g_elog_dropped;
extern volatile LONG g_elog_calls;
extern volatile LONG g_elog_hot_n;
extern DWORD g_elog_game_tid;
extern uint32_t g_elog_mirror_pos;
extern char g_elog_msg[300];
enum { OP_CAMERA = 0, OP_CALLBACKS, OP_NPC, OP_STATS, OP_DAMAGE, OP_LOGSITES, OP_COUNT };
extern const char *const kOvProbeLabel[OP_COUNT];
extern bool g_ovp_want[OP_COUNT];
extern bool g_ovp_run[OP_COUNT];
extern probe::File g_ovp_file[OP_COUNT];

// ---------------------------------------------------------------- phys_game.cpp
struct PxMod
{
	bool checked = false, ok = false, known = false;
	uintptr_t base = 0, size = 0, text_lo = 0, text_hi = 0;
	int diff = 0;              // vtable slots of the table that differ from 2.8.1.6
	char path[MAX_PATH * 3] = "";
	char ver[40] = "";
	char why[200] = "not checked";
	uintptr_t loader = 0;
	char loader_path[MAX_PATH * 3] = "";
	char loader_ver[40] = "";
};
extern PxMod g_px;
extern volatile LONG g_px_calls;
extern volatile LONG g_px_refused;
extern volatile LONG g_px_not_writable;
extern bool g_pg_feat_pr;
extern bool g_pg_feat_da;
extern char g_pg_pr_msg[220];
extern char g_pg_da_msg[220];
extern bool g_pr_on;
extern bool g_da_on;
extern CRITICAL_SECTION g_pg_lock;
extern bool g_pg_lock_ready;
extern volatile LONG g_pg_lod_released;
extern volatile LONG g_pg_ev_sent;
extern volatile LONG g_pg_kicks;
extern phys::Trail g_pg_trail;
extern char g_pg_bring_msg[320];
extern char g_pg_bodies_msg[640];
extern char g_pg_gun_msg[240];
extern char g_pg_fly_msg[240];
extern int g_pg_bring_level;
extern int g_pg_bodies_level;
extern int g_pg_fly_level;
extern int g_pg_gun_level;
extern volatile LONG g_pg_btn_bring;
extern volatile LONG g_pg_btn_bring_bodies;
extern volatile LONG g_pg_btn_stack;
extern volatile LONG g_pg_btn_grab;
extern volatile LONG g_pg_btn_throw;
extern volatile LONG g_pg_btn_fly;
extern bool g_pg_fly_on_view;
extern bool g_pg_gun_held_view;
extern int g_pg_kick_movable;
extern int g_pg_kick_frozen;
extern int g_pg_corpses_view;
extern float g_pg_gun_view_hold;
extern char g_pg_gun_view[160];
extern float g_pg_fly_view[3];
enum { PGP_LAYER = 0, PGP_CORPSES, PGP_CAPSULE, PGP_COLL, PGP_COUNT };
extern const char *const kPgpLabel[PGP_COUNT];
extern bool g_pgp_want[PGP_COUNT];
extern bool g_pgp_run[PGP_COUNT];
extern probe::File g_pgp_file[PGP_COUNT];

// ---------------------------------------------------------------- ai_game.cpp
extern bool g_ai_feat_kill;
extern char g_ai_kill_msg[300];
extern char g_ai_speed_msg[240];
extern char g_ai_pr_msg[320];
extern char g_ai_dance_msg[320];
extern char g_ai_clear_msg[400];
extern char g_ai_swap_msg[400];
extern char g_ai_weapon_msg[320];
extern int g_ai_pr_level;
extern int g_ai_dance_level;
extern int g_ai_clear_level;
extern int g_ai_swap_level;
extern int g_ai_weapon_level;
extern volatile LONG g_ai_btn_drop;
extern volatile LONG g_ai_btn_reset_fight;
extern volatile LONG g_ai_btn_dance;
extern volatile LONG g_ai_btn_dance_stop;
extern volatile LONG g_ai_btn_taunt;
extern volatile LONG g_ai_btn_clear;
extern volatile LONG g_ai_btn_swap;
extern volatile LONG g_ai_btn_take;
// 0.2.0-preview26 (TODO 1r): weapons this level can make (present thread), the selection, the button
constexpr int kAiWcatMax = 24;
extern int g_ai_wcat_n, g_ai_wsel;
extern char g_ai_wcat_label[kAiWcatMax][72];
extern volatile LONG g_ai_btn_spawn;
extern bool g_ai_dance_on;
extern int g_ai_trn_view;
extern int g_ai_dancers_view;
extern bool g_ai_dances_view; // 0.2.0-preview23: cage dances available in the running level
extern bool g_ai_fidgets_view; // 0.2.0-preview25: idle / fidget states available in the running level
extern volatile LONG g_ai_repicks; // 0.2.0-preview25: random dance picks made
extern int g_ai_skip_script_view;
extern int32_t g_ai_swap_mode_type;
extern bool g_ai_prot_on;
extern bool g_ai_swap_back_pending;
extern char g_ai_swap_back_why[300];
extern bool g_ai_swap_busy;
extern char g_ai_tour_now[96];
enum { AIP_NPC = 0, AIP_TREE, AIP_SWAP, AIP_HITS, AIP_SCENE, AIP_SPEED, AIP_WEAPONS, AIP_COUNT };
extern const char *const kAipLabel[AIP_COUNT];
extern const bool kAipButton[AIP_COUNT];
extern bool g_aip_want[AIP_COUNT];
extern bool g_aip_run[AIP_COUNT];
extern probe::File g_aip_file[AIP_COUNT];

// ---------------------------------------------------------------- misc_game.cpp
extern bool g_snd_feat_ok;
extern char g_snd_feat_msg[300];
extern bool g_kb_sig_ok;
extern char g_kb_sig_msg[300];
extern char g_snd_status[400];
extern char g_snd_last[400];
extern bool g_mouse_feat_ok;     // 0.2.0-preview11 (misc_game.cpp)
extern char g_mouse_feat_msg[300];
extern char g_mouse_status[300];
extern int g_snd_level;
extern int g_m2_n;
struct StState
{
	int phase = 0;                // 0 idle, 1 counting frames, 2 frames done (the next overlay frame writes), 3 writing, 4 done, 5 stopped
	int frames_left = 0, frames_done = 0;
	bool opt_depth = false, opt_gpu = false, opt_shot = false;  // the session boxes as they were at the press
	ULONGLONG started = 0;
	uint64_t depth_tex = 0;       // the DEPTH binding at the press (srv & ~1), 0 = none
	bool sampled = false;
	int sample_step = -1;         // 0 ok, >0 failed at that step, -1 not run
	HRESULT sample_hr = 0;
	char sample_why[200] = "";
	float sample[256];
	bool shot_req = false;
	ULONGLONG shot_req_at = 0;
};
extern StState g_st;
extern bool g_st_box_depth;
extern bool g_st_box_gpu;
extern bool g_st_box_shot;
extern char g_st_msg[400];
extern int g_st_level;
extern char g_st_summary[1600];
extern char g_st_depth_line[300];
extern char g_st_effects_line[300];
extern char g_st_sample_line[300];
extern char g_st_shot_line[300];
extern int g_st_depth_level;
extern int g_st_effects_level;
extern int g_st_sample_level;
extern int g_st_shot_level;
extern probe::File g_m2_file;
extern bool g_m2_want;
extern bool g_m2_run;
// the input test (feature F): 180 overlay frames
struct InTest { int frames_left = 0, frames = 0; unsigned rs = 0, game = 0, game_only = 0, any_byte = 0; bool checked = true; bool done = false; char verdict[200] = "not run"; };
extern InTest g_it;
extern int g_it_level;
extern probe::File g_m1_file;
extern bool g_m1_req;
extern bool g_m1_run;

// ---------------------------------------------------------------- settings.cpp
enum class FT { b, f, i };
struct FieldDef { const char *sec, *key; FT t; size_t off; float lo, hi; uint8_t flags; };
extern const FieldDef kFields[111];
struct SavedFile
{
	bool have = false;           // a valid file was read
	Settings st;
	bool restore_on_start = true, clean_exit = true, bordello_early = false;
};
extern SavedFile g_saved;
extern bool g_saved_pending;
extern bool g_settings_applied;
extern bool g_settings_apply_done;
static constexpr int kFieldCount = (int)(sizeof(kFields) / sizeof(kFields[0]));
extern bool g_field_dirty[kFieldCount];
extern Settings g_want_seen;
extern bool g_clean_flag;
extern ULONGLONG g_clean_run_ms;
extern ULONGLONG g_clean_last_tick;
extern ULONGLONG g_clean_need_ms;
extern ULONGLONG g_clean_menu_ms; // 0.2.0-preview15: the least time in a level for the main-menu rule (10 s, or the full time if shorter)
extern bool g_bordello_early_done, g_vshuffle_early_done;
extern bool g_unclean_banner;
extern bool g_bordello_restored_late;
extern bool g_restore_on_start;
extern bool g_bordello_early;
extern char g_ini_path_utf8[MAX_PATH * 3];
extern char g_ini_msg[300];
// mode for ini_save: how clean_exit is decided
enum class CleanMode { normal, proven, closing };

// ---------------------------------------------------------------- bordello.cpp
extern long g_ls_patched;
extern long g_ls_restored;
extern long g_ls_refused;
extern int g_ls_soft_now;
extern int g_ls_refused_n;
extern bool g_ls_refused_full_logged;
extern int g_ls_owned_n;
extern bool g_ls_owned_full_logged;
extern ULONGLONG g_ls_next_scan;
extern ULONGLONG g_ls_next_off;
extern bool g_ls_maybe_active;
extern int g_ls_off_restored;
extern char g_ls_msg[240];

// ---------------------------------------------------------------- frame.cpp
extern bool g_speed_dirty;
extern bool g_dmg_dirty;
extern bool g_kb_dirty;
extern bool g_ini_save_req;
extern bool g_nav_ready;
extern char g_nav_why[200];

// ---------------------------------------------------------------- report.cpp
extern CRITICAL_SECTION g_rep_lock;
extern rep::Progress g_rep_prog;
extern HANDLE g_rep_thread;
extern volatile LONG g_rep_state;
extern char g_rep_msg[1400];
extern int g_rep_level;
extern char g_rep_folder8[MAX_PATH * 4];
extern wchar_t g_rep_folder[1100];
extern ULONGLONG g_rep_wait_until;
extern std::string g_rep_wait_state;

// ---------------------------------------------------------------- overlay.cpp
static const ImU32 kYellow = IM_COL32(255, 210, 60, 255), kRed = IM_COL32(255, 90, 90, 255), kGrey = IM_COL32(170, 170, 170, 255);
extern int g_hk_capture;
extern char g_hk_msg[200];
extern int g_hk_swap_i;
extern int g_hk_swap_j;

// ---------------------------------------------------------------- core.cpp
uint32_t text_crc_now();
uint32_t crc32_bytes(uint32_t crc, const uint8_t *p, size_t n); // plain zlib CRC32 (start with 0)
