// level.cpp - Watchmen Menu: unlock all abilities, checkpoint / level select, the post-update engine queue, teleport slots, void
// rescue and the launch recorder. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single
// watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "crash.h"
#include "level.h"
#include "ai_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "cheats.h"
#include "hooks_enemy.h"
#include "misc_game.h"
#include "phys_game.h"
#include "profile_game.h"

// =====================================================================================================
// v0.2 unlock all abilities (spec B section 3): characterlib+0x2C g_tAllAbilitiesUnlocked = 1, written only in
// game modes 1..3 (session only: the save holds only SettingsState / LevelProgressState, which are not touched).
// NEVER calls GameStateCtrl.command_unlock_all_abilities 0x74E691, button_ability_unlock 0x74FA3A,
// SetAllAbilitiesState 0x7501DB, UnlockAbilityFromAbilityIndex 0x74B35F or command_unlock_ability (they write the
// PROGRESS save node). Meter maxima: same arithmetic as CharacterRoot.command_ability_unlocked 0x694120 with the
// flag set (1.4 + 10 x bonus), plain writes, saved and undone.
// =====================================================================================================
bool g_unlock_applied = false;
static int32_t g_unlock_orig = 0;
static uintptr_t g_unlock_clm = 0;
struct SavedMax { uintptr_t entity; uint32_t off; float old, wrote; };
static SavedMax g_unlock_saved[4];
int g_unlock_saved_n = 0;
char g_unlock_msg[200] = "";

static bool unlock_queue_refresh(const uintptr_t ents[2]);
bool g_feat_ability_ok = false;

void unlock_undo(const Status &s, uintptr_t clm, const char *why)
{
	if (!g_unlock_applied)
		return;
	if (clm && clm == g_unlock_clm)
		wr<int32_t>(clm + game::kCL_AllAbilities, g_unlock_orig);
	int restored = 0;
	for (int k = 0; k < g_unlock_saved_n; ++k)
	{
		const SavedMax &sv = g_unlock_saved[k];
		const Hero *h = nullptr;
		for (int i = 0; i < 2; ++i)
			if (s.hero[i].found && s.hero[i].entity == sv.entity)
				h = &s.hero[i];
		if (!h)
			continue; // gone (level change): never write to it
		const uintptr_t m = members_of(sv.entity);
		float mx = 0;
		if (!m || !rd(m + sv.off, mx) || mx != sv.wrote || !wr<float>(m + sv.off, sv.old))
			continue;
		++restored;
		const uint32_t cur = sv.off == game::kCR_MaxRage ? game::kCR_Rage : game::kCR_ElecPower;
		float v = 0;
		if (rd(m + cur, v) && v > sv.old)
			wr<float>(m + cur, sv.old);
		if (sv.off == game::kCR_MaxElecPower && rd(m + game::kCR_ChargesPower, v) && v > sv.old)
			wr<float>(m + game::kCR_ChargesPower, sv.old);
	}
	wlog(lvl::info, "Unlock all abilities OFF: flag back to %d, %d meter maximum(s) restored%s.", g_unlock_orig, restored, why);
	// a hero whose maximum was already at the flagged value when first seen (created while the flag was set: level load or
	// checkpoint restart) has no saved value: let the game recompute it (spec B 3.4), right after its next update
	uintptr_t ents[2] = { 0, 0 };
	int need = 0;
	for (int i = 0; i < 2 && s.game_mode >= 1 && s.game_mode <= 3; ++i)
	{
		uint32_t oc = 0, om = 0;
		const Hero &h = s.hero[i];
		if (!h.found || !meter_offsets(h.type, oc, om))
			continue;
		bool saved = false;
		for (int k = 0; k < g_unlock_saved_n; ++k)
			saved |= g_unlock_saved[k].entity == h.entity && g_unlock_saved[k].off == om;
		if (!saved)
			ents[need++] = h.entity;
	}
	if (need)
	{
		if (!g_feat_ability_ok)
			wlog(lvl::warn, "Unlock all abilities: %d hero(es) got the flagged maximum from the game itself; it cannot be recomputed here "
				"(engine queue or 0x694120 not available) and stays until the next level load.", need);
		else if (!unlock_queue_refresh(ents))
			wlog(lvl::warn, "Unlock all abilities: could not queue the recompute of the meter maxima; they stay until the next level load.");
		else
			snprintf(g_unlock_msg, sizeof(g_unlock_msg), "off; the game recomputes the meter maxima after its next update");
	}
	g_unlock_saved_n = 0;
	g_unlock_applied = false;
}

void unlock_apply(const Status &s, uintptr_t clm)
{
	if (s.game_mode < 1 || s.game_mode > 3 || !clm)
	{
		if (g_unlock_applied)
			unlock_undo(s, clm, " (main menu / no level: the flag is only kept while a level is played)");
		snprintf(g_unlock_msg, sizeof(g_unlock_msg), "waiting for a level (the flag is only written in a level, never in the main menu)");
		return;
	}
	if (g_unlock_applied && clm != g_unlock_clm)
	{
		g_unlock_applied = false; // scripts restarted: the old characterlib and heroes are gone
		g_unlock_saved_n = 0;
	}
	if (!g_unlock_applied)
	{
		g_unlock_orig = 0;
		rd(clm + game::kCL_AllAbilities, g_unlock_orig);
		g_unlock_applied = true;
		g_unlock_clm = clm;
		wlog(lvl::info, "Unlock all abilities ON: characterlib+0x2C g_tAllAbilitiesUnlocked was %d, now 1 (session only: the save holds "
			"only SettingsState / LevelProgressState, which are not touched).", g_unlock_orig);
	}
	int32_t cur = 0;
	if (rd(clm + game::kCL_AllAbilities, cur) && cur != 1)
		wr<int32_t>(clm + game::kCL_AllAbilities, 1);
	float base = 0;
	const uintptr_t sdm = members_of(rdp(clm + game::kCL_SpecialData));
	if (!rd(game::kMeterBase, base) || !(base >= 1.0f && base <= 2.0f) || !sdm)
	{
		snprintf(g_unlock_msg, sizeof(g_unlock_msg), "flag on; meter maxima left alone (base value or special data not as expected)");
		return;
	}
	snprintf(g_unlock_msg, sizeof(g_unlock_msg), "flag on");
	for (int i = 0; i < 2; ++i)
	{
		const Hero &h = s.hero[i];
		uint32_t oc = 0, om = 0;
		if (!h.found || !meter_offsets(h.type, oc, om))
			continue;
		float bonus = -1;
		if (!rd(sdm + (h.type == game::kCharType_Rorschach ? game::kSD_RageBonus : game::kSD_PowerBonus), bonus) ||
			!(bonus >= 0.0f && bonus <= 1.0f))
			continue;
		const float target = base + 10.0f * bonus;
		const uintptr_t m = members_of(h.entity);
		float mx = 0;
		// already at the flagged value (within float rounding: the game sums 1.4 + 0.1 per upgrade itself when the hero
		// is created with the flag set): nothing to save or write; the untick lets the game recompute it
		if (!m || !rd(m + om, mx) || !isfinite(mx) || !(mx < target - 0.01f))
			continue;
		bool saved = false;
		for (int k = 0; k < g_unlock_saved_n; ++k)
			saved |= g_unlock_saved[k].entity == h.entity && g_unlock_saved[k].off == om;
		if (!saved && g_unlock_saved_n < 4)
		{
			g_unlock_saved[g_unlock_saved_n++] = { h.entity, om, mx, target };
			wlog(lvl::info, "Unlock all abilities: %s max %s %.2f -> %.2f.", h.type == game::kCharType_Rorschach ? "Rorschach" : "Nite Owl",
				h.type == game::kCharType_Rorschach ? "rage" : "charge", mx, target);
		}
		wr<float>(m + om, target);
	}
}

// =====================================================================================================
// v0.2 checkpoint / level select (spec C section 1). Plain writes from 'present': GameStateCtrl+0x24 (only for a
// checkpoint), then the three stores of MasterSceneCtrl.command_load_scene 0x78DD3F (restore flag, fade flag,
// pending scene LAST, because MasterSceneCtrl.StateActive 0x78E3C1 polls +0x00). Refusals R1..R9 (spec C 1.4).
// =====================================================================================================
bool g_feat_cp_ok = false, g_feat_qj_ok = false;
char g_cp_feat_msg[300] = "not checked";
char g_cp_msg[300] = "";           // last refusal / result for the panel
ULONGLONG g_cp_last_req = 0;       // R9 debounce
ULONGLONG g_cp_soft_at = 0;        // R8 soft refusal: a second press within 3 s goes ahead
static int32_t g_cp_soft_id = -1;
bool g_cp_r8_refused = false;      // the last load_request was refused by R8 only
LoadWatch g_load_watch = {};

static bool scene_objs(SceneObjs &o)
{
	o = SceneObjs();
	const uintptr_t gsl = members_of(rdp(game::kGameStateLib));
	o.gsc_e = gsl ? rdp(gsl + game::kGSL_GameStateCtrl) : 0;
	o.gsc = members_of(o.gsc_e);
	o.sclm = members_of(rdp(game::kSceneCtrlLib));
	o.msc = o.sclm ? rdp(o.sclm + game::kSCL_Master) : 0;
	o.mscm = members_of(o.msc);
	o.lsc = o.sclm ? rdp(o.sclm + game::kSCL_Level) : 0;
	o.lscm = members_of(o.lsc);
	return o.gsc && o.mscm && o.lscm;
}

const cp::Level *cp_level(int scene_id)
{
	for (const cp::Level &l : cp::kLevels)
		if (l.scene_id == scene_id)
			return &l;
	return nullptr;
}
const cp::Checkpoint *cp_find(int32_t id, const cp::Level **lv)
{
	for (const cp::Level &l : cp::kLevels)
		for (int i = 0; i < l.count; ++i)
			if (l.cps[i].id == id)
			{
				if (lv)
					*lv = &l;
				return &l.cps[i];
			}
	return nullptr;
}

// list(integer) contains v (layout as list(entity), slots per element from the list(integer) type info); *count_out = the count, cut
// to 1024. 0.2.0-preview7 (MIN-8): a wrapper around script_list.h.
static bool int_list_has(uintptr_t list, int32_t v, int *count_out = nullptr)
{
	GlobalMem g;
	return slist::has_int(g, list, game::kIntListTI, v, count_out, slist::Bound::cap1024());
}

// R2..R6: objects present, a level running, nothing loading, no game menu, nothing holding the game paused.
// Plain reads only; used from 'present' and from the post-update hook.
bool scene_ready(int game_mode, SceneObjs &o, char *why, size_t n)
{
	if (!scene_objs(o))
	{
		snprintf(why, n, "no level running (GameStateCtrl / MasterSceneCtrl / LevelSceneCtrl not found)");
		return false;
	}
	if (list_count(rdp(o.mscm + game::kMSC_LevelScenes)) < 3)
	{
		snprintf(why, n, "the game's level list is not loaded");
		return false;
	}
	if (game_mode < 1 || game_mode > 3)
	{
		snprintf(why, n, "main menu: use the game's own level select");
		return false;
	}
	uint32_t pend = 1, act = 1, inmenu = 1, gameover = 1, lock = 1;
	if (!rd(o.mscm + game::kMSC_PendingScene, pend) || !rd(o.mscm + game::kMSC_Activating, act) || pend || act)
	{
		snprintf(why, n, "a level load is already pending or running");
		return false;
	}
	if (!rd(o.lscm + game::kLSC_InsideMenu, inmenu) || !rd(o.lscm + game::kLSC_InGameOver, gameover) ||
		!rd(o.sclm + game::kSCL_LockMenuInput, lock) || inmenu || gameover || lock)
	{
		snprintf(why, n, "the game's pause or game-over menu is open, or its menu input is locked");
		return false;
	}
	if (list_count(rdp(o.mscm + game::kMSC_PauseRequesters)) != 0)
	{
		snprintf(why, n, "something holds the game paused (pause menu, tutorial pop-up)");
		return false;
	}
	return true;
}

// element i of a list(integer) (slots per element from the list(integer) type info); false when unreadable or i is not below the
// count as read (no 1024 cut). 0.2.0-preview7 (MIN-8): a wrapper around script_list.h.
static bool int_list_at(uintptr_t list, int i, int32_t &v)
{
	GlobalMem g;
	return slist::at_int(g, list, game::kIntListTI, i, v, slist::Bound::none());
}

// The profile's furthest saved checkpoint for this game mode (spec C 1.6; read from code): GameStateCtrl members +0x08
// _eLevelProgressState -> members +0x08 m_iLastCheckpoint list(integer), index = ProjectLib.GetSaveGameType 0x7FE24C
// (mode 1 -> 0, mode 2 -> 1, co-op -> 2 or 3 by who plays Rorschach: the lower of the two is used). -1 = not readable.
// GameStateCtrl.command_game_checkpoint_reached 0x74F382 raises it only upwards, then autosaves.
int32_t g_progress_cp = -1;
int32_t saved_progress_cp(int game_mode)
{
	if (game_mode < 1 || game_mode > 3)
		return -1;
	const uintptr_t gsl = members_of(rdp(game::kGameStateLib));
	const uintptr_t gsc = gsl ? members_of(rdp(gsl + game::kGSL_GameStateCtrl)) : 0;
	const uintptr_t lps = gsc ? members_of(rdp(gsc + game::kGSC_LevelProgress)) : 0;
	const uintptr_t list = lps ? rdp(lps + game::kLPS_LastCheckpoint) : 0;
	int32_t a = -1, b = -1;
	if (!list || !int_list_at(list, game_mode == 1 ? 0 : game_mode == 2 ? 1 : 2, a))
		return -1;
	if (game_mode == 3)
	{
		if (!int_list_at(list, 3, b))
			return -1;
		a = a < b ? a : b;
	}
	return a >= 0 ? a : -1;
}

// one sentence for the confirmation texts (empty when the checkpoint is not beyond the saved progress)
const char *beyond_progress_note(int32_t id)
{
	static char note[260];
	note[0] = 0;
	if (g_progress_cp < 0)
		snprintf(note, sizeof(note), " Your saved progress could not be read: if this checkpoint is beyond it, reaching the next checkpoint "
			"saves it as played.");
	else if (id > g_progress_cp)
		snprintf(note, sizeof(note), " This checkpoint is beyond your saved progress (furthest saved checkpoint %d); reaching the next "
			"checkpoint saves it as played.", (int)g_progress_cp);
	return note;
}

// active hero: the human-controlled one whose PlayerCtrl input id is 0, else the first human; partner = the other
int active_hero_index(const Status &s)
{
	int first = -1;
	for (int i = 0; i < 2; ++i)
	{
		if (!s.hero[i].found || !s.hero[i].human)
			continue;
		if (first < 0)
			first = i;
		const uintptr_t pcm = members_of(rdp(members_of(s.hero[i].entity) + game::kCR_PlayerCtrl));
		int32_t id = -1;
		if (pcm && rd(pcm + game::kPC_InputId, id) && id == 0)
			return i;
	}
	return first;
}

// R8: the PlayerCtrl lock-requester list (+0x9C) of the active hero is empty (inferred: cutscenes / scripted sequences).
// 0.2.0-preview6: the add-on's own key (the PlayerLib entity [0xE171CC], used by photo mode) does not count.
bool player_locked(uintptr_t hero_entity)
{
	const uintptr_t pcm = members_of(rdp(members_of(hero_entity) + game::kCR_PlayerCtrl));
	if (!pcm)
		return false;
	uintptr_t k[32];
	const uintptr_t key = rdp(game::kPlayerLib);
	const int n = list_read(rdp(pcm + game::kPC_LockRequesters), k, 32);
	for (int i = 0; i < n; ++i)
		if (k[i] != key || !key)
			return true;
	return n == 0 && list_count(rdp(pcm + game::kPC_LockRequesters)) != 0; // more than 32 or unreadable entries: locked
}
// 0.2.0-preview6 camera group (cam_game.h): photo mode refuses loads and teleports; the hook's gate and phases
volatile LONG g_cam_live = 0;  // the SceneNode::Update hook runs the camera phases while 1
bool g_cam_feat_ok = false;    // the five camera setters match their signatures
// 0.2.0-preview6 physics group (phys_game.h): the hook's gate and phase
volatile LONG g_pg_live = 0;   // the SceneNode::Update hook runs pg_hook_post while 1
bool g_pg_hook_ok = false;     // the slot 0x9FD310 held the game's function at start-up
// 0.2.0-preview6 ai_heroes group (ai_game.h): the hook's gate and phase
volatile LONG g_ai_live = 0;   // the SceneNode::Update hook runs ai_hook_post while 1
bool g_ai_hook_ok = false;     // the slot 0x9FD310 held the game's function at start-up
// 0.2.0-preview6 misc group (misc_game.h): the sound toggles' post-update phase
volatile LONG g_snd_live = 0;  // the SceneNode::Update hook runs snd_hook_post while 1
bool g_snd_hook_ok = false;    // the slot 0x9FD310 held the game's function at start-up

const char *cp_name(int32_t id)
{
	const cp::Checkpoint *c = cp_find(id);
	return c ? c->name : "?";
}

// kind 0 = checkpoint (restore 1), 1 = level start (restore 0). Logs and returns false with a reason on refusal.
bool load_request(const Status &s, int kind, int32_t scene_id, int32_t cp_id)
{
	char why[200] = "";
	auto refuse = [&](const char *reason) {
		char msg[240];
		snprintf(msg, sizeof(msg), "%s", reason);
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: %s.", msg);
		wlog(lvl::warn, "Checkpoint select: refused (%s).", msg);
		return false;
	};
	char tmp[240];
	const ULONGLONG now = GetTickCount64();
	g_cp_r8_refused = false;
	if (!g_feat_cp_ok)                                                            // R1
		return refuse(g_cp_feat_msg);
	if (cam_photo_active())                                                       // 0.2.0-preview6
		return refuse("Photo mode is on (turn it off first)");
	if (g_load_watch.active)                                                      // R9
		return refuse("the last load is still being watched");
	if (g_cp_last_req && now - g_cp_last_req < 2000)
		return refuse("pressed twice within 2 s");
	SceneObjs o;
	if (!scene_ready(s.game_mode, o, why, sizeof(why)))                          // R2..R6
		return refuse(why);
	const cp::Level *lv = cp_level(scene_id);
	if (!lv)                                                                      // R7
		return (snprintf(tmp, sizeof(tmp), "scene %d is not a Part 2 story level", (int)scene_id), refuse(tmp));
	if (kind == 0)
	{
		const cp::Level *cl = nullptr;
		if (!cp_find(cp_id, &cl) || cl != lv)
			return (snprintf(tmp, sizeof(tmp), "checkpoint %d is not in the table of %s", (int)cp_id, lv->label), refuse(tmp));
		int reg = 0;
		if (scene_id == s.scene_id && !int_list_has(rdp(o.gsc + game::kGSC_CpIds), cp_id, &reg))
			return (snprintf(tmp, sizeof(tmp), "checkpoint %d is not registered in the running level (%d registered)", (int)cp_id, reg), refuse(tmp));
	}
	const int hi = active_hero_index(s);
	if (hi >= 0 && player_locked(s.hero[hi].entity))                              // R8 (soft)
	{
		if (!(g_cp_soft_at && now - g_cp_soft_at < 3000 && g_cp_soft_id == cp_id))
		{
			g_cp_soft_at = now;
			g_cp_soft_id = cp_id;
			g_cp_r8_refused = true;
			return refuse("a cutscene or scripted sequence holds the player; press again within 3 s to load anyway");
		}
	}
	g_cp_soft_at = 0;
	// the scene entity: an element of _eLevelScenes whose SceneScope members +0x08 == scene id
	const uintptr_t list = rdp(o.mscm + game::kMSC_LevelScenes);
	uintptr_t scene = 0;
	for (int i = 0, c = list_count(list); i < c && !scene; ++i)
	{
		const uintptr_t e = list_get(list, i);
		int32_t sid = -1;
		if (e && rd(members_of(e) + game::kSS_SceneId, sid) && sid == scene_id)
			scene = e;
	}
	if (!scene)
		return (snprintf(tmp, sizeof(tmp), "scene %d is not in MasterSceneCtrl._eLevelScenes", (int)scene_id), refuse(tmp));
	// writes, in this order; any failure undoes the earlier ones and stops before the pending scene
	const int32_t restore = kind == 0 ? 1 : 0;
	int32_t old24 = -1, old4 = 0, old8 = 0;
	rd(o.gsc + game::kGSC_LastCheckpoint, old24);
	rd(o.mscm + game::kMSC_RestoreCp, old4);
	rd(o.mscm + game::kMSC_FadeOnPending, old8);
	bool ok = true;
	if (restore)
		ok = wr<int32_t>(o.gsc + game::kGSC_LastCheckpoint, cp_id);
	ok = ok && wr<int32_t>(o.mscm + game::kMSC_RestoreCp, restore);
	ok = ok && wr<int32_t>(o.mscm + game::kMSC_FadeOnPending, 1);
	ok = ok && wr<uint32_t>(o.mscm + game::kMSC_PendingScene, (uint32_t)scene);
	if (!ok)
	{
		if (restore)
			wr<int32_t>(o.gsc + game::kGSC_LastCheckpoint, old24);
		wr<int32_t>(o.mscm + game::kMSC_RestoreCp, old4);
		wr<int32_t>(o.mscm + game::kMSC_FadeOnPending, old8);
		return refuse("a write to GameStateCtrl / MasterSceneCtrl failed; earlier writes put back");
	}
	g_cp_last_req = now;
	g_load_watch = { true, now, scene_id, restore ? cp_id : 0, false, o.mscm, o.gsc, (uint32_t)scene, old4, old8, old24, restore != 0 };
	if (restore)
	{
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Loading %s, %s (%d)...", lv->label, cp_name(cp_id), (int)cp_id);
		wlog(lvl::info, "Checkpoint select: loading scene %d (%s) at checkpoint %d %s (GameStateCtrl+0x24 %d -> was %d; MasterSceneCtrl pending 0x%08X, restore %d).",
			(int)scene_id, lv->label, (int)cp_id, cp_name(cp_id), (int)cp_id, (int)old24, (unsigned)scene, (int)restore);
	}
	else
	{
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Loading %s from the start...", lv->label);
		wlog(lvl::info, "Checkpoint select: loading scene %d (%s) at checkpoint %d %s (GameStateCtrl+0x24 %d -> was %d; MasterSceneCtrl pending 0x%08X, restore %d).",
			(int)scene_id, lv->label, 0, "(level start)", (int)old24, (int)old24, (unsigned)scene, (int)restore);
	}
	return true;
}

// follow-up of a load (spec C 1.8), from 'present'
void load_watch_tick()
{
	if (!g_load_watch.active)
		return;
	SceneObjs o;
	scene_objs(o);
	uint32_t pend = 0, act = 0;
	const bool rd_ok = o.mscm && rd(o.mscm + game::kMSC_PendingScene, pend) && rd(o.mscm + game::kMSC_Activating, act);
	const ULONGLONG el = GetTickCount64() - g_load_watch.t0;
	if (rd_ok && !g_load_watch.started && pend == 0 && act != 0)
		g_load_watch.started = true;
	if (rd_ok && g_load_watch.started && act == 0 && pend == 0 && o.lscm)
	{
		int32_t cp = -1;
		int reg = 0;
		rd(o.gsc + game::kGSC_LastCheckpoint, cp);
		int_list_has(rdp(o.gsc + game::kGSC_CpIds), -12345, &reg);
		wlog(lvl::info, "Checkpoint select: level running again after %.1f s; GameStateCtrl+0x24 = %d, registered checkpoints %d.",
			el / 1000.0, (int)cp, reg);
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Level running again after %.1f s (checkpoint %d).", el / 1000.0, (int)cp);
		g_load_watch.active = false;
		return;
	}
	if (!g_load_watch.started && el > 10000 && (!rd_ok || pend != 0))
	{
		// withdraw the request if the game has not touched it: the pending scene is still ours and nothing is activating
		// (the same MasterSceneCtrl object as at the request); then put back what was there before
		const LoadWatch &w = g_load_watch;
		if (rd_ok && o.mscm == w.mscm && pend == w.scene_ptr && act == 0 && wr<uint32_t>(o.mscm + game::kMSC_PendingScene, 0))
		{
			wr<int32_t>(o.mscm + game::kMSC_RestoreCp, w.old4);
			wr<int32_t>(o.mscm + game::kMSC_FadeOnPending, w.old8);
			int32_t cur24 = 0;
			if (w.wrote24 && o.gsc == w.gsc && rd(o.gsc + game::kGSC_LastCheckpoint, cur24) && cur24 == w.cp)
				wr<int32_t>(o.gsc + game::kGSC_LastCheckpoint, w.old24);
			wlog(lvl::warn, "Checkpoint select: the load did not start within 10 s; request withdrawn (MasterSceneCtrl+0x00 back to 0, "
				"+0x04 %d, +0x08 %d%s).", (int)w.old4, (int)w.old8, w.wrote24 ? ", GameStateCtrl+0x24 put back" : "");
			snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: the load did not start within 10 s; the request was withdrawn (nothing changed). Try again later.");
		}
		else
		{
			wlog(lvl::warn, "Checkpoint select: the load did not start within 10 s and the request could NOT be withdrawn (MasterSceneCtrl+0x00 "
				"0x%08X, activating %u): it is still pending and the level may reload when the game picks it up.", pend, act);
			snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: the load did not start within 10 s and is STILL PENDING: the level may reload later (see log).");
		}
		g_load_watch.active = false;
		return;
	}
	if (el > 120000)
	{
		wlog(lvl::warn, "Checkpoint select: no end of the load seen after 120 s; stopped watching.");
		g_load_watch.active = false;
	}
}

// =====================================================================================================
// v0.2 post-update engine queue (spec C 2.4): SceneNode::Update vtable slot 0x9FD310 -> scene_update_hook, which
// calls the original, then runs queued engine commands (teleport, quick jump) with SendByHash 0x4F99A4. Right after
// the update the PhysX scene is fetched and not yet restarted, and the script runtime is at depth 0.
// Installed on the first engine action; restored on unload if the slot still holds ours; stale slot restored in
// AddonInit before the build check. Hook rules: no ImGui / ReShade / log calls; results are logged from 'present'.
// =====================================================================================================
typedef void(__fastcall *SceneUpdate_fn)(void *scene, void *edx);
typedef float *(__fastcall *GetWorldOrient_fn)(void *self, void *edx, float *out);
static SceneUpdate_fn g_orig_scene_update = reinterpret_cast<SceneUpdate_fn>(game::kSceneUpdate);

struct EngResult { EngKind kind; bool ok; uint8_t al_hero, al_partner, al_cam; bool partner_moved; int partner_mode; float pos[3]; char why[160]; char label[64]; int32_t cp_id; uintptr_t ent; int prof_op; };
CRITICAL_SECTION g_eng_lock;
static EngReq g_eng_q[8];
volatile LONG g_eng_n = 0;
static EngResult g_eng_res[8];
volatile LONG g_eng_res_n = 0;
volatile LONG g_eng_live = 0;
// g_feat_tp_cam_ok (0.2.0-preview7, review finding MIN-10: was g_feat_cam_ok): the teleport's "Also tell the camera" step
// (PlayerCtrl.command_teleport signature); not g_cam_feat_ok, the camera group's five setters
bool g_eng_hook = false, g_feat_tp_ok = false, g_feat_tp_cam_ok = false;
bool g_feat_prof_eng_ok = false; // 0.2.0-preview2: the profile features may use the post-update queue (slot as expected)
char g_tp_feat_msg[300] = "not checked";
volatile LONG g_hk_upd_calls = 0, g_hk_tp_ok = 0, g_hk_tp_refused = 0;

static void eng_result(const EngReq &r, bool ok, uint8_t alh, uint8_t alp, uint8_t alc, bool pmoved, const char *why)
{
	const LONG i = InterlockedIncrement(&g_eng_res_n) - 1;
	if (i < 0 || i >= 8)
		return;
	EngResult &e = g_eng_res[i];
	e.kind = r.kind;
	e.ok = ok;
	e.al_hero = alh;
	e.al_partner = alp;
	e.al_cam = alc;
	e.partner_moved = pmoved;
	e.partner_mode = r.partner_mode == 2 && !r.has_pspot ? 1 : r.partner_mode;
	memcpy(e.pos, r.pos, sizeof(e.pos));
	e.cp_id = r.cp_id;
	e.ent = r.ents[0];
	e.prof_op = r.prof_op;
	snprintf(e.why, sizeof(e.why), "%s", why ? why : "");
	snprintf(e.label, sizeof(e.label), "%s", r.label);
	if (r.kind != EngKind::ability_refresh && r.kind != EngKind::rescue && r.kind != EngKind::enemy_void)
		InterlockedIncrement(ok ? &g_hk_tp_ok : &g_hk_tp_refused);
}

SendByHash_fn sbh() { return reinterpret_cast<SendByHash_fn>(game::kSendByHash); }

// a character can be teleported now: alive, not a placeholder, physics on ground / free fall, not grappling
bool tp_char_ok(const Hero &h, char *why, size_t n)
{
	if (!h.found || !(h.health > 0.0f))
		return snprintf(why, n, "%s", "the character is dead or not found"), false;
	if (h.placeholder)
		return snprintf(why, n, "%s", "the character is a placeholder"), false;
	if (h.phys_state != 0 && h.phys_state != 1)
		return snprintf(why, n, "the character is busy (physics state %d: ragdoll, finisher / climb animation or charge)", (int)h.phys_state), false;
	const uintptr_t phys = rdp(members_of(h.entity) + game::kCR_Physics);
	uint32_t ret = 0;
	if (phys && sbh()(reinterpret_cast<void *>(phys), nullptr, game::kHashIsGrappling, &ret) && ret)
		return snprintf(why, n, "%s", "the character is on the grappling hook"), false;
	return true;
}

static void eng_run(const EngReq &r)
{
	if (r.kind == EngKind::profile)
		return prof_eng_run(r, false);
	Status s;
	read_status(s);
	char why[160] = "";
	if (r.kind == EngKind::ability_refresh)
	{
		// the game's own recompute of the meter maxima, on heroes still in the playable list, with the flag off
		int32_t flag = 0;
		if (s.game_mode < 1 || s.game_mode > 3 || !s.clm)
			return eng_result(r, false, 0, 0, 0, false, "no level running");
		if (rd(s.clm + game::kCL_AllAbilities, flag) && flag == 1)
			return eng_result(r, false, 0, 0, 0, false, "the unlock flag is on again");
		EngReq out = r;
		out.pos[0] = out.pos[1] = -1.0f;
		int sent = 0;
		for (int i = 0; i < 2; ++i)
		{
			const Hero &h = s.hero[i];
			uint32_t oc = 0, om = 0;
			if (!h.found || (h.entity != r.ents[0] && h.entity != r.ents[1]) || !meter_offsets(h.type, oc, om))
				continue;
			sbh()(reinterpret_cast<void *>(h.entity), nullptr, game::kHashAbilityUnlocked, nullptr);
			++sent;
			const uintptr_t m = members_of(h.entity);
			float mx = -1, v = 0;
			if (!m || !rd(m + om, mx) || !isfinite(mx) || mx < 0.0f)
				continue;
			out.pos[i] = mx;
			if (rd(m + oc, v) && v > mx)
				wr<float>(m + oc, mx);
			if (om == game::kCR_MaxElecPower && rd(m + game::kCR_ChargesPower, v) && v > mx)
				wr<float>(m + game::kCR_ChargesPower, mx);
		}
		return eng_result(out, sent > 0, (uint8_t)sent, 0, 0, false, sent ? "" : "no hero of the request is in the level any more");
	}
	SceneObjs o;
	if (!scene_ready(s.game_mode, o, why, sizeof(why)))
		return eng_result(r, false, 0, 0, 0, false, why);
	if (r.kind == EngKind::rescue || r.kind == EngKind::enemy_void)
	{
		// the character must still be in the game's active list (never touch a freed object)
		static uintptr_t act[512];
		const int na = list_read(rdp(s.clm + game::kCL_ActiveList), act, 512);
		const uintptr_t e = r.ents[0];
		if (!e || !in_array(act, na, e))
			return eng_result(r, false, 0, 0, 0, false, "the character is no longer in the level");
		const Hero h = read_hero(e);
		if (!tp_char_ok(h, why, sizeof(why)))
			return eng_result(r, false, 0, 0, 0, false, why);
		if (r.kind == EngKind::rescue && h.human && player_locked(e))
			return eng_result(r, false, 0, 0, 0, false, "a cutscene or scripted sequence holds the player");
		float q[4];
		if (!read_orient(e, q))
			q[0] = q[1] = q[2] = 0.0f, q[3] = 1.0f; // keep the facing when it can be read
		float a[7] = { r.pos[0], r.pos[1], r.pos[2], q[0], q[1], q[2], q[3] };
		const uint8_t al = sbh()(reinterpret_cast<void *>(e), nullptr, game::kHashTeleport, a);
		uint8_t alc = 0;
		if (al && r.kind == EngKind::rescue && r.camera && g_feat_tp_cam_ok && h.human)
		{
			const uintptr_t pc = rdp(members_of(e) + game::kCR_PlayerCtrl);
			if (pc)
				alc = sbh()(reinterpret_cast<void *>(pc), nullptr, game::kHashTeleport, a);
		}
		return eng_result(r, al != 0, al, 0, alc, false, al ? "" : "command_teleport was not handled");
	}
	if (r.kind == EngKind::quick_jump)
	{
		int reg = 0;
		if (!int_list_has(rdp(o.gsc + game::kGSC_CpIds), r.cp_id, &reg))
			return eng_result(r, false, 0, 0, 0, false, "the checkpoint is not registered in the running level");
		if (!wr<int32_t>(o.gsc + game::kGSC_LastCheckpoint, r.cp_id))
			return eng_result(r, false, 0, 0, 0, false, "cannot write GameStateCtrl+0x24");
		const uint8_t al = sbh()(reinterpret_cast<void *>(o.gsc_e), nullptr, game::kHashRestoreCp, nullptr);
		return eng_result(r, al != 0, al, 0, 0, false, al ? "" : "restore_checkpoint was not handled");
	}
	if (s.scene_id != r.scene_id)
		return eng_result(r, false, 0, 0, 0, false, "the saved position belongs to another level");
	const int hi = active_hero_index(s);
	if (hi < 0)
		return eng_result(r, false, 0, 0, 0, false, "no human-controlled hero found");
	const Hero &h = s.hero[hi], &p = s.hero[1 - hi];
	if (!tp_char_ok(h, why, sizeof(why)))
		return eng_result(r, false, 0, 0, 0, false, why);
	if (player_locked(h.entity))
		return eng_result(r, false, 0, 0, 0, false, "a cutscene or scripted sequence holds the player");
	float a[7] = { r.pos[0], r.pos[1], r.pos[2], r.q[0], r.q[1], r.q[2], r.q[3] };
	const uint8_t alh = sbh()(reinterpret_cast<void *>(h.entity), nullptr, game::kHashTeleport, a);
	uint8_t alp = 0, alc = 0;
	bool moved = false;
	// the partner: only the AI partner (in co-op the other hero is a player and is left alone)
	if (r.partner_mode != 0 && p.found && p.partner)
	{
		char pwhy[160];
		if (tp_char_ok(p, pwhy, sizeof(pwhy)))
		{
			float b[7];
			if (r.partner_mode == 2 && r.has_pspot)
				b[0] = r.ppos[0], b[1] = r.ppos[1], b[2] = r.ppos[2], b[3] = r.pq[0], b[4] = r.pq[1], b[5] = r.pq[2], b[6] = r.pq[3];
			else
			{
				for (int k = 0; k < 3; ++k)
					b[k] = r.pos[k] + game::kPartnerOffset[k];
				b[3] = r.q[0], b[4] = r.q[1], b[5] = r.q[2], b[6] = r.q[3];
			}
			alp = sbh()(reinterpret_cast<void *>(p.entity), nullptr, game::kHashTeleport, b);
			moved = true;
		}
	}
	if (r.camera && g_feat_tp_cam_ok)
	{
		const uintptr_t pc = rdp(members_of(h.entity) + game::kCR_PlayerCtrl);
		if (pc)
			alc = sbh()(reinterpret_cast<void *>(pc), nullptr, game::kHashTeleport, a);
	}
	eng_result(r, alh != 0, alh, alp, alc, moved, alh ? "" : "command_teleport was not handled");
}

static void eng_drain()
{
	EngReq todo[8];
	int n = 0;
	EnterCriticalSection(&g_eng_lock);
	n = (int)g_eng_n;
	if (n > 8)
		n = 8;
	memcpy(todo, g_eng_q, sizeof(EngReq) * (size_t)n);
	InterlockedExchange(&g_eng_n, 0);
	LeaveCriticalSection(&g_eng_lock);
	const ULONGLONG now = GetTickCount64();
	for (int i = 0; i < n; ++i)
	{
		if (now > todo[i].deadline && todo[i].kind == EngKind::profile)
			prof_eng_run(todo[i], true);
		else if (now > todo[i].deadline)
			eng_result(todo[i], false, 0, 0, 0, false, "expired: the game did not update for 2 s (minimised?)");
		else
			eng_run(todo[i]);
	}
}

void __fastcall scene_update_hook(void *scene, void *edx)
{
	// 0.2.0-preview6 camera group: the game's own camera values back before the update (cam_game.h)
	if (InterlockedCompareExchange(&g_cam_live, 0, 0))
	{
		crash_phase("camera group, before the scene update");
		cam_hook_pre();
	}
	crash_phase(nullptr); // 0.2.0-preview11 crash logger: the game's own update (add-on hooks inside it mark themselves)
	g_orig_scene_update(scene, edx);
	InterlockedIncrement(&g_hk_upd_calls);
	crash_update_tick(); // 0.2.0-preview15: the hang watchdog's second heartbeat (update vs. drawing)
	if (InterlockedCompareExchange(&g_eng_live, 0, 0) && InterlockedCompareExchange(&g_eng_n, 0, 0))
	{
		crash_phase("engine command queue (teleport, profile, camera)");
		eng_drain();
	}
	// preview5 knockback: safe ragdoll collision for the hits of this update (fixed ring written by gd_hook)
	if (InterlockedCompareExchange(&g_eng_live, 0, 0) && InterlockedCompareExchange(&g_kb_ring_w, 0, 0) != g_kb_safe_r)
	{
		crash_phase("knockback: safe ragdoll collision events");
		kb_safe_drain();
	}
	// 0.2.0-preview6 physics group: engine commands and PhysX calls right after the update (scene 0 idle; phys_game.h)
	if (InterlockedCompareExchange(&g_pg_live, 0, 0))
	{
		crash_phase("physics group, after the scene update");
		pg_hook_post();
	}
	// 0.2.0-preview6 ai_heroes group: AI pause / dance / kill / swap / weapon commands right after the update (ai_game.h)
	if (InterlockedCompareExchange(&g_ai_live, 0, 0))
	{
		crash_phase("ai_heroes group, after the scene update");
		ai_hook_post();
	}
	// 0.2.0-preview6 misc group: SoundCtrl volume commands right after the update (misc_game.h)
	if (InterlockedCompareExchange(&g_snd_live, 0, 0))
	{
		crash_phase("misc group (sound), after the scene update");
		snd_hook_post();
	}
	// 0.2.0-preview6 camera group: the last writer before the render (photo mode, first person, field of view; probes P1 / P2)
	if (InterlockedCompareExchange(&g_cam_live, 0, 0))
	{
		crash_phase("camera group, after the scene update");
		cam_hook_post();
	}
	crash_phase(nullptr);
}

bool g_eng_hook_failed = false; // build 8 (review B2): one failed slot swap ends every attempt for the session
bool eng_hook_install()
{
	if (g_eng_hook)
		return true;
	if (g_eng_hook_failed)
		return false;
	if (!g_feat_tp_ok && !g_feat_prof_eng_ok && !g_cam_feat_ok && !g_pg_hook_ok && !g_ai_hook_ok && !g_snd_hook_ok) // 0.2.0-preview6: the camera, physics, ai_heroes and misc groups use the hook too
		return false;
	pin_self();
	if (!swap_slot(game::kSceneUpdateSlot, game::kSceneUpdate, reinterpret_cast<uintptr_t>(&scene_update_hook)))
	{
		// build 8 (review B2): the failure used to latch only the teleport / profile flags; the camera, physics, AI and sound groups
		// then re-ran the slot swap (VirtualProtect x2 + an ERROR line) on every present / every push. Now every group is off and
		// the attempt is made once.
		g_eng_hook_failed = true;
		g_feat_tp_ok = false;
		g_feat_prof_eng_ok = false;
		g_cam_feat_ok = g_pg_hook_ok = g_ai_hook_ok = g_snd_hook_ok = false;
		snprintf(g_tp_feat_msg, sizeof(g_tp_feat_msg), "unavailable: another mod hooks SceneNode::Update (slot 0x9FD310)");
		wlog(lvl::error, "Teleport / quick jump: the SceneNode::Update slot 0x9FD310 is not as expected; teleport, profile engine steps, "
			"camera, physics, AI / heroes and sound features are off for this session.");
		return false;
	}
	g_eng_hook = true;
	InterlockedExchange(&g_eng_live, 1);
	wlog(lvl::info, "Engine queue: SceneNode::Update slot 0x9FD310 now points to the add-on (0x%08X); teleports run right after the update.",
		(unsigned)reinterpret_cast<uintptr_t>(&scene_update_hook));
	return true;
}

void eng_hook_remove()
{
	InterlockedExchange(&g_eng_live, 0);
	if (g_eng_hook && swap_slot(game::kSceneUpdateSlot, reinterpret_cast<uintptr_t>(&scene_update_hook), game::kSceneUpdate))
	{
		g_eng_hook = false;
		wlog(lvl::info, "Engine queue: slot 0x9FD310 restored to 0x00496294.");
	}
}

static bool eng_queued(EngKind k)
{
	bool found = false;
	EnterCriticalSection(&g_eng_lock);
	for (LONG i = 0; i < g_eng_n && i < 8; ++i)
		found |= g_eng_q[i].kind == k;
	LeaveCriticalSection(&g_eng_lock);
	return found;
}

ULONGLONG g_rec_quiet_until = 0; // preview5: no launch dump / rescue trigger right after a move the add-on made

bool eng_push(const EngReq &r)
{
	if (!eng_hook_install())
		return false;
	// preview5: a teleport or quick jump the user asked for moves the hero after the next update, before its result is
	// read: the launch recorder and the void rescue look away for 3 s
	if (r.kind == EngKind::teleport || r.kind == EngKind::quick_jump)
		g_rec_quiet_until = GetTickCount64() + 3000;
	bool ok = false;
	EnterCriticalSection(&g_eng_lock);
	const LONG n = g_eng_n;
	if (n < 8)
	{
		g_eng_q[n] = r;
		InterlockedExchange(&g_eng_n, n + 1);
		ok = true;
	}
	LeaveCriticalSection(&g_eng_lock);
	return ok;
}

// =====================================================================================================
// v0.2 teleport slots (spec C 2.5)
// =====================================================================================================
TpSlot g_tp[4];
char g_tp_msg[300] = "";
bool g_ini_dirty_slots = false;

bool quat_ok(const float q[4])
{
	for (int i = 0; i < 4; ++i)
		if (!isfinite(q[i]))
			return false;
	const float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	return n > 0.99f && n < 1.01f;
}

bool read_orient(uintptr_t entity, float q[4])
{
	float out[4] = { 0, 0, 0, 0 };
	if (!entity || !range_ok(entity + 0x58, 64, false))
		return false;
	reinterpret_cast<GetWorldOrient_fn>(game::kPivotGetWorldOrient)(reinterpret_cast<void *>(entity), nullptr, out);
	memcpy(q, out, sizeof(out));
	return quat_ok(q);
}

static int yaw_deg(const float q[4]) // yaw of (0, sin a/2, 0, cos a/2)
{
	int d = (int)lroundf(2.0f * atan2f(q[1], q[3]) * 57.29578f);
	return ((d % 360) + 360) % 360;
}

void tp_save(const Status &s, int slot)
{
	if (slot < 0 || slot >= 4)
		return;
	const int hi = active_hero_index(s);
	if (!g_feat_tp_ok)
	{
		snprintf(g_tp_msg, sizeof(g_tp_msg), "Teleport unavailable: %s", g_tp_feat_msg);
		wlog(lvl::warn, "Teleport slot %d: not saved (%s).", slot + 1, g_tp_feat_msg);
		return;
	}
	if (hi < 0 || !s.hero[hi].pos_ok || !(s.hero[hi].health > 0.0f) || !cp_level(s.scene_id))
	{
		snprintf(g_tp_msg, sizeof(g_tp_msg), "Slot %d not saved: no living hero or the level is not known yet.", slot + 1);
		wlog(lvl::warn, "Teleport slot %d: not saved (no living hero, or the level is not known yet).", slot + 1);
		return;
	}
	TpSlot t = {};
	memcpy(t.pos, s.hero[hi].pos, sizeof(t.pos));
	if (!read_orient(s.hero[hi].entity, t.q))
	{
		snprintf(g_tp_msg, sizeof(g_tp_msg), "Slot %d not saved: the hero's facing could not be read.", slot + 1);
		wlog(lvl::warn, "Teleport slot %d: not saved (facing not readable or not a unit quaternion).", slot + 1);
		return;
	}
	const Hero &p = s.hero[1 - hi];
	if (p.found && p.partner && p.pos_ok && read_orient(p.entity, t.pq))
	{
		memcpy(t.ppos, p.pos, sizeof(t.ppos));
		t.partner = true;
	}
	t.used = true;
	t.scene_id = s.scene_id;
	snprintf(t.label, sizeof(t.label), "%s, height %d m", cp_level(s.scene_id)->label, (int)lroundf(t.pos[1]));
	g_tp[slot] = t;
	g_ini_dirty_slots = true;
	snprintf(g_tp_msg, sizeof(g_tp_msg), "Slot %d saved: %s.", slot + 1, t.label);
	wlog(lvl::info, "Teleport slot %d saved: scene %d pos (%.2f, %.2f, %.2f) yaw %d deg%s.", slot + 1, (int)t.scene_id, t.pos[0], t.pos[1],
		t.pos[2], yaw_deg(t.q), t.partner ? " (partner too)" : "");
}

static bool tp_refuse(const char *why)
{
	snprintf(g_tp_msg, sizeof(g_tp_msg), "Teleport refused: %s.", why);
	wlog(lvl::warn, "Teleport refused: %s.", why);
	return false;
}

// queue a teleport (checks that can be made now are made now, all of them again in the hook)
bool tp_go(const Status &s, int slot, int32_t cp_id)
{
	if (!g_feat_tp_ok)
		return tp_refuse(g_tp_feat_msg);
	if (cam_photo_active()) // 0.2.0-preview6
		return tp_refuse("Photo mode is on (turn it off first)");
	EngReq r = {};
	r.kind = EngKind::teleport;
	r.deadline = GetTickCount64() + 2000;
	r.partner_mode = s.game_mode == game::kGameModeCoop ? 0 : g_want.partner_mode;
	r.camera = g_want.camera_notify;
	const int hi = active_hero_index(s);
	if (cp_id > 0)
	{
		const cp::Level *lv = nullptr;
		const cp::Checkpoint *c = cp_find(cp_id, &lv);
		if (!c)
			return tp_refuse("unknown checkpoint");
		if (lv->scene_id != s.scene_id)
			return tp_refuse("that checkpoint is in another level");
		if (hi < 0)
			return tp_refuse("no human-controlled hero found");
		const float *src = s.hero[hi].type == game::kCharType_NiteOwl ? c->nto : c->ror;
		memcpy(r.pos, src, sizeof(r.pos));
		r.q[3] = 1.0f; // identity: the table keeps positions only
		r.scene_id = lv->scene_id;
		r.cp_id = cp_id;
		snprintf(r.label, sizeof(r.label), "%s (%d)", c->name, (int)cp_id);
	}
	else
	{
		if (slot < 0 || slot >= 4 || !g_tp[slot].used)
			return tp_refuse("the slot is empty");
		const TpSlot &t = g_tp[slot];
		if (t.scene_id != s.scene_id)
			return tp_refuse("the slot was saved in another level");
		memcpy(r.pos, t.pos, sizeof(r.pos));
		memcpy(r.q, t.q, sizeof(r.q));
		r.has_pspot = t.partner;
		memcpy(r.ppos, t.ppos, sizeof(r.ppos));
		memcpy(r.pq, t.pq, sizeof(r.pq));
		r.scene_id = t.scene_id;
		snprintf(r.label, sizeof(r.label), "slot %d", slot + 1);
	}
	char why[200];
	SceneObjs o;
	if (!scene_ready(s.game_mode, o, why, sizeof(why)))
		return tp_refuse(why);
	if (hi < 0)
		return tp_refuse("no human-controlled hero found");
	if (!eng_push(r))
		return tp_refuse("the engine queue is not available (see log)");
	snprintf(g_tp_msg, sizeof(g_tp_msg), "Teleport to %s queued.", r.label);
	return true;
}

static bool unlock_queue_refresh(const uintptr_t ents[2])
{
	EngReq r = {};
	r.kind = EngKind::ability_refresh;
	r.deadline = GetTickCount64() + 2000;
	r.ents[0] = ents[0];
	r.ents[1] = ents[1];
	snprintf(r.label, sizeof(r.label), "meter maxima");
	return eng_push(r);
}

bool quick_jump(const Status &s, int32_t cp_id)
{
	const cp::Level *lv = nullptr;
	if (!g_feat_qj_ok || !g_feat_tp_ok)
	{
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: quick jump unavailable (%s).", !g_feat_qj_ok ? g_cp_feat_msg : g_tp_feat_msg);
		wlog(lvl::warn, "Checkpoint select: refused (quick jump unavailable).");
		return false;
	}
	if (cam_photo_active()) // 0.2.0-preview6
	{
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: Photo mode is on (turn it off first).");
		wlog(lvl::warn, "Checkpoint select: refused (quick jump: Photo mode is on (turn it off first)).");
		return false;
	}
	if (!cp_find(cp_id, &lv) || lv->scene_id != s.scene_id)
	{
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: quick jump only works inside the current level.");
		wlog(lvl::warn, "Checkpoint select: refused (quick jump only inside the current level).");
		return false;
	}
	// the same protections as a reload: R9 debounce, one request at a time (restore_checkpoint twice would fire the
	// checkpoint's restore children twice)
	const ULONGLONG now = GetTickCount64();
	const char *busy = g_load_watch.active ? "the last load is still being watched" :
		(g_cp_last_req && now - g_cp_last_req < 2000) ? "pressed twice within 2 s" : eng_queued(EngKind::quick_jump) ? "a quick jump is already queued" : nullptr;
	if (busy)
	{
		snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: %s.", busy);
		wlog(lvl::warn, "Checkpoint select: refused (quick jump: %s).", busy);
		return false;
	}
	EngReq r = {};
	r.kind = EngKind::quick_jump;
	r.deadline = GetTickCount64() + 2000;
	r.cp_id = cp_id;
	r.scene_id = lv->scene_id;
	snprintf(r.label, sizeof(r.label), "%s (%d)", cp_name(cp_id), (int)cp_id);
	if (!eng_push(r))
		return false;
	g_cp_last_req = now;
	snprintf(g_cp_msg, sizeof(g_cp_msg), "Quick jump to %s queued.", r.label);
	return true;
}

static void void_on_result(const EngResult &e); // preview5 (void rescue section)
static void kbv_on_result(const EngResult &e);  // preview5 (knockback 'present' section)

// 'present': log what the hook did
void eng_report(const Status &s)
{
	LONG n = InterlockedExchange(&g_eng_res_n, 0);
	if (n > 8)
		n = 8;
	for (LONG i = 0; i < n; ++i)
	{
		const EngResult &e = g_eng_res[i];
		if (e.kind == EngKind::rescue)
		{
			void_on_result(e);
			continue;
		}
		if (e.kind == EngKind::enemy_void)
		{
			kbv_on_result(e);
			continue;
		}
		if (e.kind == EngKind::ability_refresh)
		{
			if (e.ok)
			{
				char a[40] = "", b[40] = "";
				if (e.pos[0] >= 0.0f)
					snprintf(a, sizeof(a), " Rorschach max rage %.2f", e.pos[0]);
				if (e.pos[1] >= 0.0f)
					snprintf(b, sizeof(b), "%s Nite Owl max charge %.2f", a[0] ? "," : "", e.pos[1]);
				snprintf(g_unlock_msg, sizeof(g_unlock_msg), "off; the game recomputed the meter maxima:%s%s", a, b);
				wlog(lvl::info, "Unlock all abilities: the game recomputed the meter maxima (CharacterRoot.command_ability_unlocked "
					"0x2055AC2C sent to %u hero(es)):%s%s.", e.al_hero, a, b);
			}
			else
				wlog(lvl::warn, "Unlock all abilities: meter maxima not recomputed (%s); they stay as they are until the next level load.", e.why);
			continue;
		}
		if (e.ok && (e.kind == EngKind::quick_jump || e.kind == EngKind::teleport))
			g_rec_quiet_until = GetTickCount64() + 1500;
		if (e.kind == EngKind::quick_jump)
		{
			if (e.ok)
			{
				snprintf(g_cp_msg, sizeof(g_cp_msg), "Quick jump to %s done.", e.label);
				wlog(lvl::info, "Checkpoint select: quick jump to %s (GameStateCtrl+0x24 = %d, restore_checkpoint sent in place; SendByHash -> %u).",
					e.label, (int)e.cp_id, e.al_hero);
			}
			else
			{
				snprintf(g_cp_msg, sizeof(g_cp_msg), "Not now: %s.", e.why);
				wlog(lvl::warn, "Checkpoint select: refused (quick jump: %s).", e.why);
			}
			continue;
		}
		if (!e.ok)
		{
			tp_refuse(e.why);
			continue;
		}
		const int hi = active_hero_index(s);
		const bool owl = hi >= 0 && s.hero[hi].type == game::kCharType_NiteOwl;
		const char *pt = !e.partner_moved ? "left where it was" : e.partner_mode == 2 ? "to its own saved spot" : owl ? "next to him" : "next to him";
		snprintf(g_tp_msg, sizeof(g_tp_msg), "Teleported to %s%s.", e.label, e.partner_moved ? " (partner too)" : "");
		wlog(lvl::info, "Teleport: %s to %s (%.2f, %.2f, %.2f); partner %s. SendByHash -> %u/%u%s.", owl ? "Nite Owl" : "Rorschach", e.label,
			e.pos[0], e.pos[1], e.pos[2], pt, e.al_hero, e.al_partner, e.al_cam ? ", camera told" : "");
	}
}

// =====================================================================================================
// preview5 (s19/spec_physics.md 2.2 - 2.4): void rescue, launch recorder, normal speed during paired moves. 'present' only
// (game thread, outside the update); reads, plus queued teleports through the post-update queue. Game time is WorldLib
// g_ngametimesincestart (+0x20) [code]; the KillNode height is [[WorldLib+0x10]+0x1C] world y [code: StateActive 0x6B3C10;
// that the node is a PivotNode is inferred]. Below it the game sends give_damage(100000) + uberkill to the character every
// frame [code], which invulnerability blocks: the endless fall of the user's report.
// =====================================================================================================
float g_gt_now = 0.0f;           // game time this frame (seconds; real time when WorldLib is not readable)
bool g_kill_ok = false;          // a KillNode height was read this frame
float g_kill_y = 0.0f;
double g_fps = 60.0;

bool read_game_time(float &gt)
{
	const uintptr_t wl = members_of(rdp(game::kWorldLib));
	return wl && rd(wl + game::kWL_GameTime, gt) && isfinite(gt);
}
static bool read_kill_y(float &y)
{
	const uintptr_t wl = members_of(rdp(game::kWorldLib));
	const uintptr_t kn = wl ? rdp(wl + game::kWL_KillNode) : 0;
	return kn && rd(kn + game::kPivot_WorldY, y) && isfinite(y) && y > -1000.0f && y < 1000.0f;
}
// CharacterPhysics members of a character (0 when unreadable)
uintptr_t phys_members(uintptr_t e) { return members_of(rdp(members_of(e) + game::kCR_Physics)); }

// ---- launch recorder (2.3): per hero 64 frames, plus the last 16 DecreaseHealth calls from the combat hook
Rec g_rec[2];
int g_rec_dumps = 0;

static void rec_push(int hi, const Hero &h, float gt)
{
	Rec &r = g_rec[hi];
	RecFrame f = {};
	f.gt = gt;
	f.ms = (uint32_t)GetTickCount64();
	memcpy(f.pos, h.pos, sizeof(f.pos));
	f.phys = (int8_t)h.phys_state;
	const uintptr_t pm = phys_members(h.entity);
	uint32_t v = 0;
	f.dcc = pm && rd(pm + game::kCP_DccOther, v) && v ? 1 : 0;
	f.charge = pm && rd(pm + game::kCP_Charge, v) && v ? 1 : 0;
	f.grapple = pm && rd(pm + game::kCP_Grappling, v) && v ? 1 : 0;
	f.ragdoll = rd(members_of(h.entity) + game::kCR_RagdollDriven, v) && v ? 1 : 0;
	r.f[r.i] = f;
	r.i = (r.i + 1) % 64;
	if (r.n < 64)
		++r.n;
}

static void rec_dump(int hi, float dist, float dt, const char *why)
{
	Rec &r = g_rec[hi];
	const ULONGLONG now = GetTickCount64();
	if (now < r.rearm || r.n == 0)
		return;
	r.rearm = now + 10000;
	++g_rec_dumps;
	const LONG nh = InterlockedCompareExchange(&g_dh_ring_n, 0, 0);
	const int hits = nh < 16 ? (int)nh : 16;
	wlog(lvl::warn, "Launch recorder: %s moved %.1f m in %.2f s (game; %s); dump follows (%d frames, %d hits).", hi == 0 ? "Rorschach" : "Nite Owl",
		dist, dt, why, r.n, hits);
	const uint32_t ms0 = r.f[(r.i - r.n + 64) % 64].ms;
	for (int k = 0; k < r.n; ++k)
	{
		const RecFrame &f = r.f[(r.i - r.n + k + 64) % 64];
		wlog(lvl::info, "  rec %02d gt %.3f t+%ums pos (%.2f, %.2f, %.2f) phys %d dcc_partner %d charge %d grapple %d ragdoll %d", k, f.gt,
			f.ms - ms0, f.pos[0], f.pos[1], f.pos[2], (int)f.phys, f.dcc, f.charge, f.grapple, f.ragdoll);
	}
	for (int k = 0; k < hits; ++k)
	{
		const DhRec &d = g_dh_ring[(nh - hits + k) & 15];
		wlog(lvl::info, "  hit %02d gt %.3f victim 0x%08X inflictor 0x%08X damage %.1f -> %.1f died %u paired %u", k, d.gt, d.self, d.inflictor,
			d.d0, d.d1, d.died, d.paired);
	}
	wlog(lvl::info, "  settings: speed %s x%.2f (pair_normal %d), invuln %d keep_full %d, one-hit %d (in pairs %d), enemies x%.2f, mood %s, "
		"knockback x%.1f ragdoll %d, void rescue %d mode %d, KillNode %s %.2f",
		g_have.speed_on ? "on" : "off", g_have.speed, (int)g_have.pair_normal, (int)g_have.invuln, (int)g_have.invuln_refill, (int)g_have.one_hit,
		(int)g_have.onehit_in_pairs, g_have.enemy_taken, mood_name(g_have.mood), g_have.knockback, (int)g_have.knock_ragdoll, g_have.void_rescue,
		g_have.void_mode, g_kill_ok ? "y" : "none", g_kill_ok ? g_kill_y : 0.0f);
}

// ---- void rescue (2.2)
VoidHero g_vh[2];
int g_void_rescues = 0, g_void_refused = 0, g_void_restarts = 0;
char g_void_msg[300] = "";
int g_void_level = 0;

void void_reset(VoidHero &v, uintptr_t ent)
{
	v = VoidHero();
	v.ent = ent;
	v.t3_gt = -1.0f;
	v.safe_last_gt = -1000.0f;
}

// 3 entries within 20 s (ring of the last three times)
static bool three_in_20s(const ULONGLONG t[3], ULONGLONG now)
{
	for (int i = 0; i < 3; ++i)
		if (!t[i] || now - t[i] > 20000)
			return false;
	return true;
}
static void stamp3(ULONGLONG t[3], ULONGLONG now) { t[0] = t[1], t[1] = t[2], t[2] = now; }

// the newest safe position at least 1 s (game) older than 'start'; else the oldest one; else the last checkpoint's position
static bool void_target(const Status &s, int hi, float start, float out[3], const char *&from)
{
	const VoidHero &v = g_vh[hi];
	int best = -1;
	for (int k = 0; k < v.safe_n; ++k)
		if (v.safe_gt[k] <= start - 1.0f && (best < 0 || v.safe_gt[k] > v.safe_gt[best]))
			best = k;
	if (best < 0)
		for (int k = 0; k < v.safe_n; ++k)
			if (best < 0 || v.safe_gt[k] < v.safe_gt[best])
				best = k;
	if (best >= 0)
	{
		memcpy(out, v.safe_pos[best], 12);
		from = "where he last stood";
		return true;
	}
	const cp::Level *lv = nullptr;
	const cp::Checkpoint *c = s.last_checkpoint > 0 ? cp_find(s.last_checkpoint, &lv) : nullptr;
	if (c && lv && lv->scene_id == s.scene_id)
	{
		memcpy(out, s.hero[hi].type == game::kCharType_NiteOwl ? c->nto : c->ror, 12);
		from = "the last checkpoint's position";
		return true;
	}
	return false;
}

bool void_hero_protected(const Hero &h)
{
	if (void_paused(h.entity))
		return false;
	if (h.human)
		return g_have.invuln && g_invuln_applied;
	return h.partner && g_have.partner_invuln;
}

static const char *void_who(int i) { return i == 0 ? "Rorschach" : "Nite Owl"; }

// build 5 review: the post-update queue can never run (another mod holds the SceneNode::Update slot 0x9FD310, or the
// teleport and profile engine features are off), so the void rescue cannot act at all [code: eng_hook_install]
// build 8 (review B2): one predicate for "the queue can never run": the same flags eng_hook_install consults
bool void_unavailable()
{
	return !g_eng_hook && (g_eng_hook_failed || (!g_feat_tp_ok && !g_feat_prof_eng_ok && !g_cam_feat_ok && !g_pg_hook_ok && !g_ai_hook_ok && !g_snd_hook_ok));
}

// the lowest checkpoint restore height of the level (the ground the level starts from) [measured table]
static bool level_low_cp_y(int scene_id, float &y)
{
	const cp::Level *l = cp_level(scene_id);
	if (!l || l->count <= 0)
		return false;
	y = l->cps[0].ror[1];
	for (int i = 0; i < l->count; ++i)
		y = fminf(y, fminf(l->cps[i].ror[1], l->cps[i].nto[1]));
	return true;
}

// build 5 review: one refused (or not queued) rescue. The next try waits 0.5 s, then 1 s: the refusal reasons are often
// brief (physics state 3, a charge, a short player lock, the grappling hook [code: eng_run / tp_char_ok]). The 3rd within
// 20 s says so once (WARN + the yellow line) and the rescue keeps trying every 2 s, so a reason that clears still gets him
// back (before, three refusals came within 3 to 6 frames and the rescue then stopped for the whole fall).
static void void_refused(VoidHero &v, int i, const char *why, ULONGLONG now)
{
	++g_void_refused;
	stamp3(v.fail_ms, now);
	int recent = 0;
	for (int k = 0; k < 3; ++k)
		recent += v.fail_ms[k] && now - v.fail_ms[k] <= 20000;
	if (recent >= 3 || v.gave_up)
	{
		if (!v.gave_up)
		{
			v.gave_up = true;
			v.gave_up_ms = now;
			g_void_level = 1;
			snprintf(g_void_msg, sizeof(g_void_msg), "Void rescue failed. Use a checkpoint (Checkpoints > Reload).");
			wlog(lvl::warn, "Void rescue: %s could not be put back 3 times within 20 s (last: %s); still trying every 2 s. Use a checkpoint.",
				void_who(i), why);
		}
		v.next_try_ms = now + 2000;
	}
	else
	{
		v.next_try_ms = now + 500 * (ULONGLONG)recent;
		wlog(lvl::info, "Void rescue: teleport of %s refused (%s); trying again in %.1f s.", void_who(i), why, 0.5f * (float)recent);
	}
}

static const char *void_push_why()
{
	return void_unavailable() ? "the post-update queue is unavailable: another mod hooks SceneNode::Update, or teleport is off" : "the engine queue is full";
}

void void_step(const Status &s)
{
	const ULONGLONG now = GetTickCount64();
	const bool running = s.clm && s.level_loaded && !s.loading && s.game_mode >= 1 && s.game_mode <= 3;
	float gt = 0;
	if (!read_game_time(gt))
		gt = (float)((double)now / 1000.0);
	if (gt < g_gt_now - 0.5f || !running) // level (re)load or no level: start over
		for (int i = 0; i < 2; ++i)
			void_reset(g_vh[i], 0), g_rec[i].n = g_rec[i].i = 0;
	g_gt_now = gt;
	g_kill_ok = read_kill_y(g_kill_y);
	g_pair_now = false;
	if (!running)
		return;
	for (int i = 0; i < 2; ++i)
	{
		const Hero &h = s.hero[i];
		VoidHero &v = g_vh[i];
		if (!h.found || !h.pos_ok || h.placeholder || !(h.health > 0.0f) || (!h.human && !h.partner))
		{
			if (v.ent)
				void_reset(v, 0), g_rec[i].n = g_rec[i].i = 0;
			continue;
		}
		if (h.entity != v.ent)
		{
			void_reset(v, h.entity);
			g_rec[i].n = g_rec[i].i = 0;
			g_rec_quiet_until = now + 1500;
		}
		const uintptr_t pm = phys_members(h.entity);
		uint32_t grap = 0, dcc = 0;
		if (pm)
			rd(pm + game::kCP_Grappling, grap), rd(pm + game::kCP_DccOther, dcc);
		if (h.human && (h.phys_state == 3 || dcc))
			g_pair_now = true;
		// history (one entry per frame) and the recorder
		const int prev = (v.hist_i + kVH - 1) % kVH;
		const bool have_prev = v.hist_n > 0;
		const float sx = have_prev ? h.pos[0] - v.hist_pos[prev][0] : 0.0f, sy = have_prev ? h.pos[1] - v.hist_pos[prev][1] : 0.0f,
			sz = have_prev ? h.pos[2] - v.hist_pos[prev][2] : 0.0f;
		const float step = sqrtf(sx * sx + sy * sy + sz * sz);
		const float prev_gt = have_prev ? v.hist_gt[prev] : gt;
		v.hist_gt[v.hist_i] = gt;
		memcpy(v.hist_pos[v.hist_i], h.pos, 12);
		v.hist_i = (v.hist_i + 1) % kVH;
		if (v.hist_n < kVH)
			++v.hist_n;
		if (g_have.launch_recorder)
			rec_push(i, h, gt);
		// values over the last 0.25 / 0.3 s of game time (the oldest history entry inside the window)
		auto back = [&](float win, float &dt, const float *&p) {
			p = nullptr;
			for (int k = 1; k < v.hist_n; ++k)
			{
				const int j = (v.hist_i - 1 - k + 2 * kVH) % kVH;
				if (gt - v.hist_gt[j] > win + 0.2f)
					break;
				p = v.hist_pos[j], dt = gt - v.hist_gt[j];
				if (dt >= win)
					break;
			}
			return p != nullptr && dt > 0.0f;
		};
		float dt3 = 0, dtl = 0;
		const float *p3 = nullptr, *pl = nullptr;
		const bool have3 = back(0.3f, dt3, p3), havel = back(0.25f, dtl, pl);
		// the largest single-frame horizontal step between that 0.25 s entry and now
		float maxstep = 0.0f;
		for (int k = 0; havel && k + 1 < v.hist_n; ++k)
		{
			const int j = (v.hist_i - 1 - k + 2 * kVH) % kVH, jo = (j + kVH - 1) % kVH;
			const float ax = v.hist_pos[j][0] - v.hist_pos[jo][0], az = v.hist_pos[j][2] - v.hist_pos[jo][2];
			maxstep = fmaxf(maxstep, sqrtf(ax * ax + az * az));
			if (v.hist_pos[jo] == pl)
				break;
		}
		const float vy = have3 ? (h.pos[1] - p3[1]) / dt3 : 0.0f;
		const float dy3 = have3 ? fabsf(h.pos[1] - p3[1]) : 0.0f;
		const float hsp = have3 ? sqrtf((h.pos[0] - p3[0]) * (h.pos[0] - p3[0]) + (h.pos[2] - p3[2]) * (h.pos[2] - p3[2])) / dt3 : 0.0f;
		const float hdl = havel ? sqrtf((h.pos[0] - pl[0]) * (h.pos[0] - pl[0]) + (h.pos[2] - pl[2]) * (h.pos[2] - pl[2])) : 0.0f;
		// falling: y went down within the last 0.25 s of game time
		if (have_prev && h.pos[1] < v.prev_y - 0.01f)
		{
			if (!v.falling)
				v.fall_start_gt = gt;
			v.falling = true;
			v.last_descend_gt = gt;
		}
		else if (v.falling && gt - v.last_descend_gt > 0.25f)
			v.falling = false;
		v.prev_y = h.pos[1];
		const bool quiet = now < g_rec_quiet_until;
		// steady: physics state 0, y within 0.3 m and under 12 m/s over the last 0.3 s. State 0 is StateOnGround, which the
		// game keeps even while airborne (spec P 1.3), so this alone does not prove ground [code]
		const bool steady = h.phys_state == 0 && have3 && dy3 < 0.3f && hsp < 12.0f;
		// build 5 review: after a launch, positions are no safe spots (he may have landed on collision outside the level) until
		// a checkpoint is reached, a rescue puts him back, or he stands steady again within 4 m of a spot from before the launch
		if (v.post_launch)
		{
			const char *why = nullptr;
			if (s.last_checkpoint != v.launch_cp)
				why = "a checkpoint was reached";
			for (int k = 0; k < v.safe_n && !why && steady; ++k)
			{
				const float dx = h.pos[0] - v.safe_pos[k][0], dy = h.pos[1] - v.safe_pos[k][1], dz = h.pos[2] - v.safe_pos[k][2];
				if (dx * dx + dy * dy + dz * dz <= 16.0f)
					why = "he stands where he stood before it";
			}
			if (why)
			{
				v.post_launch = false;
				wlog(lvl::info, "Void rescue: %s is back in the level after the launch (%s); safe positions are recorded again.", void_who(i), why);
			}
		}
		// safe sample: steady, above the KillNode (by 0.25 m: some floors are close to it), not after a launch, not right
		// after a rescue. A safe sample no longer clears the launch marker (build 5 review).
		const bool rescued_lately = v.rescue_ms[2] && now - v.rescue_ms[2] < 1000;
		if (steady && (!g_kill_ok || h.pos[1] > g_kill_y + 0.25f) && !rescued_lately && !quiet && !v.post_launch && gt - v.safe_last_gt >= 0.5f)
		{
			v.safe_gt[v.safe_i] = gt;
			memcpy(v.safe_pos[v.safe_i], h.pos, 12);
			v.safe_i = (v.safe_i + 1) % 8;
			if (v.safe_n < 8)
				++v.safe_n;
			v.safe_last_gt = gt;
			v.limit_logged = v.left_logged = false;
		}
		// T3 launch / recorder dump
		if (!quiet && !grap && (h.phys_state == 0 || h.phys_state == 1 || h.phys_state == 3) && havel && hdl > 8.0f && dtl <= 0.45f)
		{
			if (v.t3_gt < 0.0f || gt - v.t3_gt > 5.0f)
				v.t3_gt = gt;
			// spread over several frames: a launch. Most of the distance in one frame is what a scripted teleport looks like
			// (more than 8 m in one frame is far beyond any physics speed) [inferred], so that one only marks T3.
			if (maxstep < 0.9f * hdl && !v.post_launch)
			{
				v.post_launch = true;
				v.launch_gt = v.t3_gt;
				v.launch_cp = s.last_checkpoint;
				wlog(lvl::warn, "Void rescue: %s was launched (%.1f m in %.2f s of game time); where he lands is not taken as a safe spot until "
					"he is back, reaches a checkpoint or is rescued.", void_who(i), hdl, dtl);
			}
			if (g_have.launch_recorder)
				rec_dump(i, hdl, dtl, "launch: more than 8 m in 0.25 s");
		}
		else if (!quiet && !grap && g_have.launch_recorder && (h.phys_state == 0 || h.phys_state == 1) && step > 3.0f)
			rec_dump(i, step, have_prev ? gt - prev_gt : 0.0f, "more than 3 m in one frame");
		// post-check of the last rescue, 0.3 s later: once more only for what it exists for, a residual fall (more than 1 m
		// below the spot) or slide (faster than 8 m/s away from it, above the 7 m/s movement clamp). A player who keeps
		// running is not pulled back. It does not count against the 3 rescues per 20 s.
		if (v.check && gt - v.check_gt >= 0.3f)
		{
			v.check = false;
			const float el = gt - v.check_gt;
			const float dx = h.pos[0] - v.target[0], dy = h.pos[1] - v.target[1], dz = h.pos[2] - v.target[2];
			const float d = sqrtf(dx * dx + dy * dy + dz * dz), hd = sqrtf(dx * dx + dz * dz);
			const bool sinking = dy < -1.0f, sliding = el > 0.0f && hd / el > 8.0f;
			if ((sinking || sliding) && !v.rechecked && !v.pending)
			{
				v.rechecked = true;
				EngReq r = {};
				r.kind = EngKind::rescue;
				r.deadline = now + 2000;
				r.ents[0] = h.entity;
				memcpy(r.pos, v.target, 12);
				r.camera = g_have.camera_notify;
				snprintf(r.label, sizeof(r.label), "%s", "again (he moved off the spot)");
				wlog(lvl::warn, "Void rescue: %s is %.1f m from the spot 0.3 s after the rescue (%s); teleported once more.", void_who(i), d,
					sinking ? "still falling" : "still sliding");
				if (eng_push(r))
					v.pending = true, v.pending_recheck = true;
				else
					void_refused(v, i, void_push_why(), now);
			}
		}
		// triggers
		const int mode = g_have.void_rescue;
		const bool prot = void_hero_protected(h);
		const bool active = mode == 2 || (mode == 1 && prot);
		if (mode != 0 && g_kill_ok && h.pos[1] < g_kill_y && !prot && h.human && !v.left_logged && !void_paused(h.entity))
		{
			v.left_logged = true; // no protection: the game's own kill / restart has already run (spec P 1.6)
			wlog(lvl::info, "Void rescue: %s is below the KillNode with no protection on; left to the game's own restart.", void_who(i));
		}
		if (v.gave_up && v.fail_ms[2] && now - v.fail_ms[2] > 20000)
			v.gave_up = false; // the 20 s window has passed
		if (!active || v.pending || quiet || now < v.next_try_ms)
			continue;
		const bool t1 = g_kill_ok && h.pos[1] < g_kill_y && (prot || h.partner);
		// T0 (on by itself, no protection): falling within 3 m above the KillNode AND 3 m below the ground he walked on (the
		// newest safe spot, else the level's lowest checkpoint). Build 5 review: where a floor is near the KillNode height a
		// plain jump there no longer counts as a fall out of the level.
		float ground = 0.0f;
		const bool have_ground = v.safe_n > 0 ? (ground = v.safe_pos[(v.safe_i + 7) % 8][1], true) : level_low_cp_y(s.scene_id, ground);
		const bool t0 = mode == 2 && !prot && h.human && g_kill_ok && h.pos[1] < g_kill_y + 3.0f && have_ground && h.pos[1] < ground - 3.0f &&
			v.falling && vy < -3.0f;
		// T2: 12 m below the last safe spot and still falling: 1.5 s without a KillNode (spec P 2.2); where a KillNode exists
		// (all three Part 2 levels [measured]) T1 covers the void, so T2 waits 4 s (about 30 m at the -8 m/s clamp) to stay clear
		// of real drops inside the level [inferred margin]
		const bool t2 = v.safe_n > 0 && h.pos[1] < v.safe_pos[(v.safe_i + 7) % 8][1] - 12.0f && v.falling &&
			gt - v.fall_start_gt >= (g_kill_ok ? 4.0f : 1.5f);
		if (!(t0 || t1 || t2))
			continue;
		if (v.rescue_ms[2] && now - v.rescue_ms[2] < 1500)
			continue;
		if (three_in_20s(v.rescue_ms, now))
		{
			if (!v.limit_logged)
				wlog(lvl::warn, "Void rescue: 3 rescues of %s within 20 s; waiting.", void_who(i));
			v.limit_logged = true;
			continue;
		}
		v.trig_y = h.pos[1];
		if (g_have.void_mode == 1 && h.human && prot)
		{
			// let the game restart: this hero's protections paused for 2 s (the global flag goes back to the game's value,
			// so it affects both heroes; keep-full skips this hero; the 100000 kill passes the damage hook unscaled)
			g_void_pause_ent = h.entity;
			g_void_pause_until = now + 2000;
			stamp3(v.rescue_ms, now);
			++g_void_restarts;
			snprintf(g_void_msg, sizeof(g_void_msg), "%s fell out of the level; protections paused for 2 s so the game can restart the checkpoint.",
				void_who(i));
			g_void_level = 0;
			wlog(lvl::info, "Void: protections paused for 2 s so the game can restart the checkpoint (%s at y %.1f, KillNode %s%.1f).",
				void_who(i), h.pos[1], g_kill_ok ? "" : "none ", g_kill_ok ? g_kill_y : 0.0f);
			continue;
		}
		// the target is older than the launch while one is marked (every safe spot is then from before it), else older than
		// a T3 of the last 5 s, else older than the start of the fall
		const float start = v.post_launch ? v.launch_gt : (v.t3_gt >= 0.0f && gt - v.t3_gt <= 5.0f) ? v.t3_gt : v.falling ? v.fall_start_gt : gt;
		const char *from = "";
		EngReq r = {};
		if (!void_target(s, i, start, r.pos, from))
		{
			if (!v.gave_up)
			{
				v.gave_up = true;
				v.gave_up_ms = now;
				g_void_level = 1;
				snprintf(g_void_msg, sizeof(g_void_msg), "Void rescue failed: no safe position known. Use a checkpoint (Checkpoints > Reload).");
				wlog(lvl::warn, "Void rescue: %s fell out of the level but no safe position is known; use a checkpoint.", void_who(i));
			}
			v.next_try_ms = now + 2000;
			continue;
		}
		r.kind = EngKind::rescue;
		r.deadline = now + 2000;
		r.ents[0] = h.entity;
		r.camera = g_have.camera_notify;
		snprintf(r.label, sizeof(r.label), "%s", from);
		memcpy(v.target, r.pos, 12);
		v.rechecked = false;
		if (eng_push(r))
			v.pending = true, v.pending_recheck = false;
		else
			void_refused(v, i, void_push_why(), now);
	}
}

static void void_on_result(const EngResult &e)
{
	const ULONGLONG now = GetTickCount64();
	for (int i = 0; i < 2; ++i)
	{
		VoidHero &v = g_vh[i];
		if (!v.ent || v.ent != e.ent)
			continue;
		v.pending = false;
		const bool recheck = v.pending_recheck;
		v.pending_recheck = false;
		const char *who = void_who(i);
		if (e.ok)
		{
			++g_void_rescues;
			if (!recheck)
				stamp3(v.rescue_ms, now); // the post-check's second teleport belongs to the same rescue
			v.check = true;
			v.check_gt = g_gt_now;
			v.t3_gt = -1.0f;
			v.post_launch = false;
			v.falling = false;
			v.gave_up = false;
			v.next_try_ms = 0;
			memset(v.fail_ms, 0, sizeof(v.fail_ms)); // refusals before a success do not count towards the next give-up
			g_rec_quiet_until = now + 1500;
			g_void_level = 0;
			snprintf(g_void_msg, sizeof(g_void_msg), "%s was put back at (%.1f, %.1f, %.1f).", who, e.pos[0], e.pos[1], e.pos[2]);
			if (g_kill_ok)
				wlog(lvl::info, "Void rescue: %s fell out of the level (y %.1f, KillNode %.1f); put back at (%.2f, %.2f, %.2f) (%s).", who, v.trig_y,
					g_kill_y, e.pos[0], e.pos[1], e.pos[2], e.label);
			else
				wlog(lvl::info, "Void rescue: %s fell out of the level (y %.1f, no KillNode); put back at (%.2f, %.2f, %.2f) (%s).", who, v.trig_y,
					e.pos[0], e.pos[1], e.pos[2], e.label);
		}
		else
			void_refused(v, i, e.why, now);
		return;
	}
}

// ---- knockback, 'present' part (3.4 / 3.5): stale launch vectors, enemies that land outside the level
Flung g_flung[64];
int g_flung_n = 0;
LONG g_kb_stale = 0, g_kb_handed = 0, g_kb_below = 0, g_kb_back = 0;
LONG g_kb_stale_logged = 0;
static ULONGLONG g_kb_stale_tick = 0;

void flung_name(uintptr_t e, char *out, size_t n)
{
	if (!rd_cstr(rdp(e + game::kEntName), out, n) || !out[0])
		snprintf(out, n, "enemy 0x%08X", (unsigned)e);
}

// true when the move is in the engine queue (a try is counted); false when the 8-entry queue is full: the caller keeps its
// flag clear, so the same test asks again on a later frame
static bool kb_queue_move(Flung &f, const float pos[3], const char *label)
{
	EngReq r = {};
	r.kind = EngKind::enemy_void;
	r.deadline = GetTickCount64() + 2000;
	r.ents[0] = f.ent;
	memcpy(r.pos, pos, 12);
	snprintf(r.label, sizeof(r.label), "%s", label);
	if (!eng_push(r))
		return false;
	++f.tries;
	return true;
}

static void kbv_on_result(const EngResult &e)
{
	char name[96];
	flung_name(e.ent, name, sizeof(name));
	for (int k = 0; k < g_flung_n; ++k)
	{
		Flung &f = g_flung[k];
		if (f.ent != e.ent)
			continue;
		if (!e.ok)
		{
			if (f.tries < 3)
				f.handed = f.sent_back = false; // try again on a later frame
			wlog(lvl::warn, "Knockback: moving %s was refused (%s)%s.", name, e.why, f.tries < 3 ? "; trying again" : "; given up");
			return;
		}
		break;
	}
	if (!e.ok)
		return;
	if (!strcmp(e.label, "void"))
	{
		++g_kb_handed;
		wlog(lvl::info, "Knockback: %s handed to the game's out-of-world kill (teleported to (%.1f, %.1f, %.1f)).", name, e.pos[0], e.pos[1], e.pos[2]);
	}
	else
	{
		++g_kb_back;
		wlog(lvl::warn, "Knockback: %s put back where it was hit (%.1f, %.1f, %.1f).", name, e.pos[0], e.pos[1], e.pos[2]);
	}
}

void kb_present(const Status &s)
{
	const float gt = g_gt_now;
	// new hits from the hook's ring
	const LONG w = InterlockedCompareExchange(&g_kb_ring_w, 0, 0);
	if (w - g_kb_ring_r > 32)
		g_kb_ring_r = w - 32;
	for (; g_kb_ring_r < w; ++g_kb_ring_r)
	{
		const KbHit &h = g_kb_ring[g_kb_ring_r & 31];
		if (!h.has_wrote)
			continue; // no launch vector written (a push, or a knockdown pose only): nothing to follow (build 5 review)
		int slot = -1;
		for (int k = 0; k < g_flung_n && slot < 0; ++k)
			if (g_flung[k].ent == h.ent)
				slot = k;
		if (slot < 0)
		{
			if (g_flung_n >= 64)
				continue;
			slot = g_flung_n++;
		}
		Flung f = {};
		f.ent = h.ent, f.vm = h.vm, f.gt = h.gt >= 0.0f ? h.gt : gt, f.has_wrote = h.has_wrote != 0, f.alive = h.alive != 0;
		f.up_gt = f.off_gt = -1.0f;
		memcpy(f.start, h.start, 12), memcpy(f.wrote, h.wrote, 12);
		g_flung[slot] = f;
	}
	if (!g_flung_n)
		return;
	static uintptr_t act[512];
	const int na = s.clm ? list_read(rdp(s.clm + game::kCL_ActiveList), act, 512) : 0;
	for (int k = 0; k < g_flung_n;)
	{
		Flung &f = g_flung[k];
		// kept 60 s after the hit, or 20 s after it got up (enough for the 3 s off-mesh test)
		bool drop = !s.clm || !in_array(act, na, f.ent) || gt < f.gt - 0.5f || gt - f.gt > 60.0f || (f.up_gt >= 0.0f && gt - f.up_gt > 20.0f);
		const uintptr_t m = drop ? 0 : members_of(f.ent);
		if (!drop && !m)
			drop = true;
		if (!drop)
		{
			uint32_t rag = 0;
			if (rd(m + game::kCR_RagdollDriven, rag) && rag)
				f.consumed = true;
			// stale launch vector: not consumed by a ragdoll start within 1 s, and +0x4C still holds our value -> zeros
			if (f.has_wrote && !f.consumed && !f.cleared && gt - f.gt > 1.0f)
			{
				float cur[3];
				if (members_of(rdp(m + game::kCR_Visual)) == f.vm && rd(f.vm + game::kCV_RagdollVelIncrease, cur) && !memcmp(cur, f.wrote, 12))
				{
					const float z[3] = { 0, 0, 0 };
					for (int j = 0; j < 3; ++j)
						wr<float>(f.vm + game::kCV_RagdollVelIncrease + 4 * j, z[j]);
					++g_kb_stale;
				}
				f.cleared = true;
			}
			float hp = 0;
			const bool alive = rd(m + game::kCR_Health, hp) && hp > 0.0f;
			if (!f.alive || !alive)
				drop = !f.has_wrote || f.consumed || f.cleared; // dead: the game counted it already; keep only for the stale check
			else
			{
				const Hero e = read_hero(f.ent);
				if (e.pos_ok && g_kill_ok && e.pos[1] < g_kill_y)
				{
					if (!f.below)
					{
						f.below = true, f.below_gt = gt;
						++g_kb_below;
					}
					else if (gt - f.below_gt > 1.0f && !f.sent_back && f.tries < 3 && isfinite(f.start[0]))
					{
						// still alive 1 s below the KillNode (scripted min health, damage state): put it back where it was hit
						if (kb_queue_move(f, f.start, "back"))
						{
							f.sent_back = true;
							char name[96];
							flung_name(f.ent, name, sizeof(name));
							wlog(lvl::warn, "Knockback: %s is still alive 1 s below the KillNode; putting it back where it was hit.", name);
						}
					}
				}
				else if (e.pos_ok && isfinite(f.start[0]))
				{
					// evidence of the fling: the ragdoll started (state 2 or _tragdolldriven) and the body moved at least 5 m
					if (rag || e.phys_state == 2)
						f.rag_seen = true;
					const float dx = e.pos[0] - f.start[0], dz = e.pos[2] - f.start[2], hd = sqrtf(dx * dx + dz * dz);
					const float disp = fmaxf(hd, f.start[1] - e.pos[1]);
					if (f.rag_seen && disp > f.peak)
						f.peak = disp;
					const bool up = e.phys_state == 0 || e.phys_state == 1;
					if (f.rag_seen && up && f.up_gt < 0.0f)
						f.up_gt = gt;
					// off the AI mesh: more than 4 m (horizontal) from the breadcrumb, which the game keeps at the last position
					// inside the mesh [code]; the 4 m / 3 s margins are ours [inferred]
					float bc[3];
					const bool off = up && f.up_gt >= 0.0f && rd(m + game::kCR_Breadcrumb, bc) && isfinite(bc[0]) && isfinite(bc[2]) &&
						sqrtf((e.pos[0] - bc[0]) * (e.pos[0] - bc[0]) + (e.pos[2] - bc[2]) * (e.pos[2] - bc[2])) > 4.0f;
					if (!off)
						f.off_gt = -1.0f;
					else if (f.off_gt < 0.0f)
						f.off_gt = gt;
					int32_t dtype = -1;
					const bool flung = f.consumed && f.rag_seen && f.peak >= 5.0f;
					if (!f.handed && f.tries < 3 && flung && off && gt - f.off_gt >= 3.0f && !e.placeholder &&
						!(is_boss(m) || (rd(members_of(rdp(m + game::kCR_Def)) + game::kDef_Type, dtype) && dtype == game::kCharType_Underboss))) /* build 8 (A9): was 0x19 */
					{
						char name[96];
						flung_name(f.ent, name, sizeof(name));
						if (g_kill_ok)
						{
							const float to[3] = { e.pos[0], g_kill_y - 20.0f, e.pos[2] };
							if (kb_queue_move(f, to, "void"))
							{
								f.handed = true, f.handed_gt = gt;
								wlog(lvl::info, "Knockback: %s landed outside the level (%.0f m away, off the AI mesh for 3 s after it got up); "
									"handed to the game's out-of-world kill.", name, hd);
							}
						}
						else if (kb_queue_move(f, f.start, "back"))
						{
							f.handed = true, f.handed_gt = gt;
							wlog(lvl::info, "Knockback: %s landed outside the level (%.0f m away, off the AI mesh for 3 s after it got up) and "
								"there is no KillNode; putting it back.", name, hd);
						}
					}
				}
			}
		}
		if (drop)
			g_flung[k] = g_flung[--g_flung_n];
		else
			++k;
	}
	const ULONGLONG now = GetTickCount64();
	if (g_kb_stale != g_kb_stale_logged && now - g_kb_stale_tick >= 10000)
	{
		wlog(lvl::info, "Knockback: %ld launch vector(s) cleared that no ragdoll used (so far).", g_kb_stale);
		g_kb_stale_logged = g_kb_stale;
		g_kb_stale_tick = now;
	}
}

static SumState g_kb_sum;
void kb_log_summary(bool force)
{
	const LONG cur[7] = { g_hk_gd_hits, g_hk_gd_pushed, g_hk_gd_knocked, g_hk_gd_flung, g_hk_gd_safe, g_kb_handed, g_kb_stale };
	LONG d[7];
	if (!sum_due(g_kb_sum, cur, force, d))
		return;
	wlog(lvl::info, "Knockback since last summary: hits %ld, pushed %ld, knockdowns %ld, flung %ld, safe-collision %ld, handed to the game %ld, "
		"stale cleared %ld.", d[0], d[1], d[2], d[3], d[4], d[5], d[6]);
}
