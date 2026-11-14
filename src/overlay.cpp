// overlay.cpp - Watchmen Menu: the overlay (ImGui): every section except the five group sections. 0.2.0-preview7 (review finding
// MIN-7): one translation unit of the split of the former single watchmen_menu.cpp; include order and the shared declarations:
// wm_common.h.
#include "wm_common.h"
#include "overlay.h"
#include "ai_ui.h"
#include "bordello.h"
#include "cam_ui.h"
#include "cheats.h"
#include "hooks_enemy.h"
#include "level.h"
#include "misc_game.h"
#include "misc_ui.h"
#include "ov_ui.h"
#include "phys_ui.h"
#include "profile_game.h"
#include "report.h"
#include "settings.h"

// =====================================================================================================
// Overlay (ImGui). Only table entries that return bool/void/pointers/references/floats are used.
// v0.2 layout for gamepad navigation (spec C 5.2): quick toggles first (default focus), then one collapsing header
// per section, no text input, combos / selectables for lists, modal confirmations with Cancel focused, disabled
// actions greyed out with the reason in yellow.
// =====================================================================================================
// build 13: both wrap at the window's right edge (long help lines such as photo mode's controls used to run off the panel)
void text(const char *s)
{
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextUnformatted(s, nullptr);
	ImGui::PopTextWrapPos();
}

void text_color(ImU32 col, const char *s)
{
	ImGui::PushStyleColor(ImGuiCol_Text, col);
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextUnformatted(s, nullptr);
	ImGui::PopTextWrapPos();
	ImGui::PopStyleColor(1);
}

void wrap_color(ImU32 col, const char *s)
{
	ImGui::PushStyleColor(ImGuiCol_Text, col);
	ImGui::TextWrapped("%s", s);
	ImGui::PopStyleColor(1);
}

static void hero_line(const char *name, const Hero &h)
{
	char buf[256];
	if (!h.found)
	{
		snprintf(buf, sizeof(buf), "%s: not found", name);
		text(buf);
		return;
	}
	const char *role = h.human ? "player" : h.partner ? "AI partner" : "AI opponent";
	if (h.max_health > 0)
		snprintf(buf, sizeof(buf), "%s (%s): health %.1f / %.0f", name, role, h.health, h.max_health);
	else
		snprintf(buf, sizeof(buf), "%s (%s): health %.1f / ?", name, role, h.health);
	text(buf);
	if (h.meter_ok)
	{
		const char *what = h.type == game::kCharType_Rorschach ? "Rage" : "Charge";
		if (h.meter_max > 0)
			snprintf(buf, sizeof(buf), "    %s meter %.2f / %.2f", what, h.meter, h.meter_max);
		else
			snprintf(buf, sizeof(buf), "    %s meter: not unlocked yet", what);
		if (h.type == game::kCharType_NiteOwl && h.armour > 0)
			snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), "  (electric armour %.2f)", h.armour);
		text(buf);
	}
	if (h.pos_ok)
	{
		snprintf(buf, sizeof(buf), "    position x %.2f  y %.2f  z %.2f", h.pos[0], h.pos[1], h.pos[2]);
		text(buf);
	}
}

static const char *kBordelloLabel =
	"Bordello: restore content (dominatrices instead of gimps, Dominatrix_3, eyelashes) - applies on next level load";

// "Invulnerable heroes" also ticks / unticks the AI partner's own box (0.1.x behaviour: the partner was covered too)
static void invuln_checkbox(const char *label)
{
	const bool was = g_want.invuln;
	ImGui::Checkbox(label, &g_want.invuln);
	if (g_want.invuln != was)
		g_want.partner_invuln = g_want.invuln;
	if (g_ai_prot_on && !g_want.invuln)
		text_color(kYellow, "On anyway while the heroes are swapped (swap protection); your box is kept as it is.");
}

void presets(const char *id, float *v, const float *vals, int n, bool *on)
{
	char b[48];
	for (int i = 0; i < n; ++i)
	{
		if (i)
			ImGui::SameLine(0.0f, -1.0f);
		snprintf(b, sizeof(b), "x%g##%s%d", vals[i], id, i);
		if (ImGui::Button(b, ImVec2(0, 0)))
		{
			*v = vals[i];
			if (on)
				*on = true;
		}
	}
}

static bool full_button(const char *label) { return ImGui::Button(label, ImVec2(-1.0f, 0.0f)); }

// modal confirmation: Cancel first and focused (a stray A press cancels); returns true when confirmed
bool confirm_modal(const char *name, const char *msg, const char *ok_label)
{
	bool confirmed = false;
	if (ImGui::BeginPopupModal(name, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped("%s", msg);
		if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemDefaultFocus();
		ImGui::SameLine(0.0f, -1.0f);
		if (ImGui::Button(ok_label, ImVec2(120.0f, 0.0f)))
		{
			confirmed = true;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	return confirmed;
}

static int g_cp_sel = 0;          // selected checkpoint id in the list
static int g_tp_cp_sel = 0;       // checkpoint position for "Go to a checkpoint position"
int g_hk_capture = -1;     // hotkey row waiting for a key
char g_hk_msg[200] = "";
static Binding g_hk_swap_b = { 0, 0 };
int g_hk_swap_i = -1, g_hk_swap_j = -1;

static void draw_status(const Status &s)
{
	char buf[400];
	if (!s.libs)
		text("Game scripts not running yet (start or load a level).");
	hero_line("Rorschach", s.hero[0]);
	hero_line("Nite Owl", s.hero[1]);
	snprintf(buf, sizeof(buf), "Game mode: %s", game_mode_name(s.game_mode));
	text(buf);
	if (s.last_checkpoint > 0)
	{
		const char *lvlname = scene_name(s.last_checkpoint / 100);
		snprintf(buf, sizeof(buf), "Level: %s (from last checkpoint %d)", lvlname ? lvlname : "?", s.last_checkpoint);
	}
	else
		snprintf(buf, sizeof(buf), "Level: unknown (no checkpoint reached yet)");
	text(buf);
	if (s.scene)
	{
		snprintf(buf, sizeof(buf), "Game speed: game x%.2f, menu x%.2f    Active characters: %d", s.time_mul_game, s.time_mul_editor, s.active_characters);
		text(buf);
		snprintf(buf, sizeof(buf), "Effective speed: %.2fx (game %.2f x add-on %.2f)", s.time_mul_game * s.time_mul_editor, s.time_mul_game, s.time_mul_editor);
		text(buf);
	}
}

static void draw_cheats(char *buf, size_t bn)
{
	invuln_checkbox("Invulnerable heroes");
	if (g_want.invuln)
	{
		ImGui::TextWrapped("%s", "Uses the game's own switch (the developers' auto-play test uses it). Falls, kill zones and scripted deaths may still kill. "
			"Also ticks the AI partner's own box (AI partner section).");
		ImGui::Checkbox("Also keep health full (fallback)", &g_want.invuln_refill);
	}
	ImGui::Checkbox("Infinite rage / charge (meters never go down)", &g_want.meter);
	if (g_want.meter)
	{
		ImGui::TextWrapped("%s", "Rorschach's rage and Nite Owl's charge still fill by fighting, but never go down: drain, uber-rage drain, "
			"bull rush, grenade, armour and block costs are blocked in the game's code (once the game has unlocked the meter). "
			"Uber rage started at a full bar then lasts until you untick; it drains away by itself about 20-30 s later.");
		snprintf(buf, bn, "Code hooks: %s. Decreases blocked: rage %ld, charge %ld, grenade costs %ld, armour costs %ld.",
			g_meter_hook_msg, g_hk_rage_blocked, g_hk_elec_blocked, g_hk_grenade_blocked, g_hk_armour_blocked);
		if (g_meter_hooks)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
		ImGui::Checkbox("Also keep full (fallback)", &g_want.meter_full);
		ImGui::Checkbox("Keep Nite Owl's electric armour up (once he switches it on)", &g_want.meter_armour);
		text("(The AI partner's meter: AI partner section.)");
	}
	ImGui::Checkbox("Change game speed", &g_want.speed_on);
	if (g_want.speed_on)
	{
		ImGui::SliderFloat("Game speed", &g_want.speed, rng::speed.lo, rng::speed.hi, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
		static const float kSpeedPresets[] = { 0.25f, 0.5f, 1.0f, 2.0f, 3.0f };
		presets("speed", &g_want.speed, kSpeedPresets, 5);
		ImGui::TextWrapped("%s", "Below 1 = slow motion, above 1 = faster. Single player only. The game's own slow motion "
			"(finishers, knock-downs) still applies on top.");
		if (g_want.speed > 1.0f)
		{
			// preview5 (spec P 2.4): physics steps stay 1/60 s at any speed; moves the game places directly scale per frame
			snprintf(buf, bn, "Above 1x, moves the game places directly take bigger steps per frame. Void rescue is %s.",
				g_want.void_rescue == 2 || (g_want.void_rescue == 1 && g_want.invuln) ? "on" : "off");
			if (g_fps < 40.0)
				wrap_color(kYellow, buf);
			else
				ImGui::TextWrapped("%s", buf);
			ImGui::Checkbox("Normal speed during counters, throws and finishers", &g_want.pair_normal);
			if (g_pair_hold)
				text_color(kGrey, "(normal speed now: a paired move is running)");
		}
		if (g_phys_over > 0)
		{
			snprintf(buf, bn, "Physics is falling behind at this speed (%d of the last 120 frames over %d steps). Lower the game speed.",
				g_phys_over, g_phys_limit);
			wrap_color(kYellow, buf);
		}
	}
	ImGui::Checkbox("Freeze the game while this menu is open", &g_want.freeze_in_menu);
	ImGui::Checkbox("Freeze the game now (also by hotkey; stays frozen when this menu closes)", &g_want.freeze_now);
	if (g_time_blocked_coop)
		text_color(kYellow, "Co-op game: game speed and freeze are switched off (the game keeps normal speed in co-op).");
	if (g_time_held_loading)
		text_color(kYellow, "Level loading: game speed held at 1.0 until the level is running.");
	text("Enemy mood:");
	ImGui::RadioButton("Enemies: game default", &g_want.mood, 0);
	ImGui::BeginDisabled(!g_feat_noatk_ok && g_want.mood != 1);
	ImGui::RadioButton("Enemies never attack (they still approach)", &g_want.mood, 1);
	ImGui::EndDisabled();
	ImGui::SameLine(0.0f, -1.0f);
	text_color(kGrey, "(recommended passive choice)");
	ImGui::RadioButton("Enemies ignore you (idle)", &g_want.mood, 3);
	ImGui::RadioButton("Enemies aggressive (experimental)", &g_want.mood, 2);
	if (g_want.mood == 1)
	{
		snprintf(buf, bn, "Enemies come at you as usual (chase, circle, jump down, follow the level's scripts) but never start an attack, "
			"a counter or a grab. The Twilight Lady and the Underboss are left alone. Off in the Tutorial level%s. Hooks: %s. Refused so far: "
			"queue %ld, attacks %ld, counters %ld, other attack starts %ld.", g_status.scene_id == game::kSceneTutorial ? " (inactive now)" : "",
			g_feat_noatk_ok || g_noatk_hooks ? g_noatk_msg : "unavailable (see log)", g_hk_na_req, g_hk_na_grant, g_hk_na_counter, g_hk_na_exec);
		if (g_noatk_hooks)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
	}
	if (g_idle_woken_last > 0 && g_want.mood != 3)
	{
		snprintf(buf, bn, "While 'ignore you (idle)' was on, the level tried to wake enemies %ld time(s). Its scripts may now be stuck (enemies "
			"standing idle, the next group not coming): restart the checkpoint.", (long)g_idle_woken_last);
		wrap_color(kYellow, buf);
	}
	if (g_want.mood == 3)
		wrap_color(kYellow, "Ignore you (idle) can stall scripted fights (e.g. the Bordello library) - switch to Never attack or Game default if a "
			"fight does not continue. Enemies stand still and ignore you, even when hit; in the Bordello library the Dominatrices on the gallery "
			"never jump down and the door stays locked.");
	if (mind_mode(g_want.mood))
	{
		if (g_want.mood == 3)
			snprintf(buf, bn, "Holding %d character(s) passive, even when hit. Bosses are left alone (%d skipped). "
				"Untick before boss or scripted fights.", g_passive_count, g_passive_skipped_bosses);
		else
			snprintf(buf, bn, "Aggressive: enemies already woken by the level attack even if the level placed them waiting (%d eligible); "
				"bosses are left alone (%d skipped). Switch back before scripted scenes.", g_passive_count, g_passive_skipped_bosses);
		ImGui::TextWrapped("%s", buf);
		snprintf(buf, bn, "Code hooks: %s. Set back to passive inside the game's update: %ld after SetAggressive, %ld after level "
			"triggers; %ld Evaluate reads filtered. Aggressive: %ld woken after level triggers, %ld Evaluate reads forced.",
			g_passive_hook_msg, g_hk_aggr_zeroed, g_hk_ai_zeroed, g_hk_eval_filtered, g_hk_ai_woken, g_hk_eval_forced);
		if (g_passive_hooks)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
	}
	// 0.2.0-preview18
	ImGui::BeginDisabled(!g_feat_gm && !g_want.variant_shuffle);
	ImGui::Checkbox("Shuffle enemy outfits (random pick among the least-used variants)", &g_want.variant_shuffle);
	ImGui::EndDisabled();
	if (g_want.variant_shuffle || g_gm_hook)
	{
		snprintf(buf, bn, "Each spawning enemy whose type has several outfits gets one drawn at random from those used least so far, instead of "
			"the first in list order. Takes effect for enemies spawned from now on (reload a checkpoint to redraw a fight). Outfit picks: %ld, "
			"drawn at random: %ld, fixed by the level: %ld.%s", (long)g_hk_gm_calls, (long)g_hk_gm_shuffled, (long)g_hk_gm_requested,
			!g_feat_gm ? " Not available (see log)." : "");
		ImGui::TextWrapped("%s", buf);
		char pos[200];
		gm_positions(pos, sizeof(pos));
		if (pos[0])
			ImGui::TextWrapped("Largest outfit list this session: %s", pos);
	}
	// 0.2.0-preview19
	ImGui::BeginDisabled(!g_feat_of && !g_of_want);
	ImGui::Checkbox("Log each character's outfit at spawn (read only, this session)", &g_of_want);
	ImGui::EndDisabled();
	if (g_of_want || g_of_hook)
	{
		snprintf(buf, bn, "One log line per spawning character: the outfit's name, head index, the model names it took and its texture "
			"sheets. Outfit copies seen: %ld.%s", (long)g_hk_of_calls, !g_feat_of ? " Not available (see log)." : "");
		ImGui::TextWrapped("%s", buf);
	}
}

static void draw_combat(char *buf, size_t bn)
{
	static const float kTaken[] = { 0.0f, 0.5f, 1.0f, 2.0f }, kEnemy[] = { 0.5f, 1.0f, 2.0f, 4.0f }, kHealth[] = { 0.5f, 1.0f, 2.0f, 4.0f };
	if (!g_feat_dmg_ok)
	{
		snprintf(buf, bn, "Damage hook NOT available: %s. The combat options are off.", g_dmg_msg);
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(!g_feat_dmg_ok);
	ImGui::SliderFloat("Damage taken by you (heroes)", &g_want.hero_taken, rng::hero_taken.lo, rng::hero_taken.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
	presets("hero", &g_want.hero_taken, kTaken, 4);
	text("0 = no damage, 2 = twice as much");
	ImGui::SliderFloat("Damage taken by enemies", &g_want.enemy_taken, rng::enemy_taken.lo, rng::enemy_taken.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
	presets("enemy", &g_want.enemy_taken, kEnemy, 4);
	ImGui::SliderFloat("Enemy health", &g_want.enemy_health, rng::enemy_health.lo, rng::enemy_health.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
	presets("ehealth", &g_want.enemy_health, kHealth, 4);
	text("(enemies need this many times more hits)");
	ImGui::Checkbox("One-hit kills (enemies die from the first hit by Rorschach or Nite Owl)", &g_want.one_hit);
	if (g_want.one_hit)
	{
		ImGui::TextWrapped("%s", "A kill deals exactly the enemy's remaining health (not 100000). Counters, throws and grabs deal normal damage "
			"and finish their animation (safer); the next hit kills.");
		ImGui::Checkbox("Also during counters, throws and grabs", &g_want.onehit_in_pairs);
	}
	ImGui::Checkbox("Also bosses (Underboss, Twilight Lady, versus opponent)", &g_want.bosses);
	if (g_want.bosses)
		ImGui::TextWrapped("%s", "Bosses cannot die before their script allows it; one hit takes them to their next phase.");
	ImGui::EndDisabled();
	if (g_dmg_hooks || g_dmg_install_tried)
	{
		snprintf(buf, bn, "Damage hook: %s | hits %ld, changed %ld, one-hit kills %ld, boss hits left alone %ld, game kills passed %ld, "
			"paired hits left normal %ld", g_dmg_msg, g_hk_dh_calls, g_hk_dh_scaled, g_hk_dh_kills, g_hk_dh_boss_skip, g_hk_dh_gamekill,
			g_hk_dh_pair_skip);
		if (g_dmg_hooks)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
	}
	ImGui::Checkbox("Unlock all abilities (this session only - nothing is saved)", &g_want.unlock_all);
	if (g_want.unlock_all)
	{
		ImGui::TextWrapped("%s", "Rage / charge maximum 2.40. Upgrade pickups in levels loaded while this is on are hidden; "
			"untick and reload the level to collect them.");
		if (g_unlock_msg[0])
		{
			snprintf(buf, bn, "State: %s.", g_unlock_msg);
			ImGui::TextWrapped("%s", buf);
		}
	}
}

// preview5 (s19/spec_physics.md 2.2 / 3.6): enemy knockback and void rescue
static void draw_physics(char *buf, size_t bn)
{
	if (!g_feat_kb_ok)
	{
		snprintf(buf, bn, "Knockback hook NOT available: %s. Knockback is off.", g_kb_msg);
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(!g_feat_kb_ok);
	ImGui::SliderFloat("Enemy knockback", &g_want.knockback, rng::knockback.lo, rng::knockback.hi, "x%.1f", ImGuiSliderFlags_AlwaysClamp);
	static const float kKb[] = { 1.0f, 3.0f, 5.0f, 10.0f, 20.0f };
	presets("kb", &g_want.knockback, kKb, 5);
	text("(1 = game default, up to x20; enemies only - you and your partner are never pushed)");
	ImGui::Checkbox("Ragdoll on every hit", &g_want.knock_ragdoll);
	if (g_want.knock_ragdoll)
		ImGui::TextWrapped("%s", "Every hit by you or your partner knocks the enemy down; the game's knockdown slow motion plays each time.");
	ImGui::Checkbox("Also bosses##kb", &g_want.knock_bosses);
	if (g_want.knock_bosses)
		ImGui::TextWrapped("%s", "Underboss, Twilight Lady, versus opponent: can break their scripted phases.");
	ImGui::EndDisabled();
	text_color(kGrey, "Death ragdolls: mean speed capped at 25 m/s, plus a launch of up to 20 m/s. A living enemy thrown off the AI mesh "
		"that is still off it 3 s after it gets up is handed to the game's own out-of-world kill.");
	if (g_kb_hooks || g_kb_install_tried)
	{
		snprintf(buf, bn, "Hook: %s | hits %ld, pushed %ld, knocked down %ld (the game replaced the pose on %ld), flung %ld, safe collision %ld, "
			"handed to the game %ld, put back %ld, stale launch vectors cleared %ld; kills %ld, of them without the game's death fling %ld", g_kb_msg,
			g_hk_gd_hits, g_hk_gd_pushed, g_hk_gd_knocked, g_hk_gd_pose_dropped, g_hk_gd_flung, g_hk_gd_safe, g_kb_handed, g_kb_back, g_kb_stale,
			g_hk_gd_kills, g_hk_gd_kill_nofling);
		if (g_kb_hooks)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
	}
	// void rescue: a box that shows whether it acts now; ticking it while inactive switches it on on its own
	bool prot = false;
	for (int i = 0; i < 2; ++i)
		prot |= g_status.hero[i].found && void_hero_protected(g_status.hero[i]);
	prot |= g_want.invuln || g_ai_prot_on; // ticked this frame: shown at once
	bool on = g_want.void_rescue == 2 || (g_want.void_rescue == 1 && prot);
	const bool was = on;
	// build 5 review: the rescue teleports through the post-update queue; when that can never be installed, say so
	const bool unavailable = void_unavailable();
	if (unavailable)
	{
		snprintf(buf, bn, "Void rescue unavailable: %s.", g_tp_feat_msg[0] ? g_tp_feat_msg : "the teleport engine queue cannot be installed");
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(unavailable);
	ImGui::Checkbox("Void rescue: bring a hero back when he falls out of the level", &on);
	ImGui::EndDisabled();
	if (on != was && !unavailable)
		g_want.void_rescue = on ? 2 : 0;
	if (g_want.void_rescue != 1)
	{
		ImGui::SameLine(0.0f, -1.0f);
		if (ImGui::Button("Automatic##void", ImVec2(0, 0)))
			g_want.void_rescue = 1;
	}
	snprintf(buf, bn, "%s", g_want.void_rescue == 1 ? "Automatic (default): on whenever Invulnerable is on (with or without Keep health full); the game "
		"handles falls itself otherwise." : g_want.void_rescue == 2 ? "On by itself: also without protection it brings you back just before the game's "
		"out-of-world kill." : "Off.");
	ImGui::TextWrapped("%s", buf);
	ImGui::RadioButton("Put him back where he last stood", &g_want.void_mode, 0);
	ImGui::RadioButton("Let the game restart the checkpoint (while invulnerable)", &g_want.void_mode, 1);
	snprintf(buf, bn, "KillNode height here: %s%.1f m   |   rescues %d, refused %d, game restarts allowed %d", g_kill_ok ? "" : "none (", g_kill_ok ? g_kill_y : 0.0f,
		g_void_rescues, g_void_refused, g_void_restarts);
	if (!g_kill_ok)
		snprintf(buf, bn, "KillNode: none found (falls of more than 12 m for 1.5 s still count)   |   rescues %d, refused %d, game restarts allowed %d",
			g_void_rescues, g_void_refused, g_void_restarts);
	ImGui::TextWrapped("%s", buf);
	if (g_void_msg[0])
	{
		if (g_void_level)
			wrap_color(kYellow, g_void_msg);
		else
			ImGui::TextWrapped("%s", g_void_msg);
	}
	ImGui::Checkbox("Launch recorder (writes the frames around a sudden launch to the log)", &g_want.launch_recorder);
	if (g_rec_dumps)
	{
		snprintf(buf, bn, "Launch recorder: %d dump(s) written to the log.", g_rec_dumps);
		text_color(kYellow, buf);
	}
}

static void draw_partner(const Status &s, char *buf, size_t bn)
{
	int pi = -1;
	for (int i = 0; i < 2; ++i)
		if (s.hero[i].found && s.hero[i].partner)
			pi = i;
	const bool coop = s.game_mode == game::kGameModeCoop;
	text("(single player only)");
	if (pi < 0 || coop)
		text_color(kGrey, "no AI partner (co-op or no level)");
	ImGui::BeginDisabled(pi < 0 || coop);
	ImGui::Checkbox("Invulnerable (AI partner)", &g_want.partner_invuln);
	if (g_ai_prot_on && !g_want.partner_invuln)
		text_color(kYellow, "On anyway while the heroes are swapped (swap protection); your box is kept as it is.");
	ImGui::BeginDisabled(!g_feat_dmg_ok);
	ImGui::SliderFloat("Damage taken (AI partner)", &g_want.partner_taken, rng::partner_taken.lo, rng::partner_taken.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
	static const float kTaken[] = { 0.0f, 0.5f, 1.0f, 2.0f };
	presets("partner", &g_want.partner_taken, kTaken, 4);
	text("(the partner never dies from damage anyway)");
	ImGui::EndDisabled();
	ImGui::Checkbox("Infinite rage / charge (AI partner)", &g_want.meter_partner);
	if (g_want.meter_partner && !g_want.meter)
		text("(works together with 'Infinite rage / charge' in Cheats)");
	// build 11: a passive partner (session only)
	ImGui::Checkbox("Partner never attacks (experimental)", &g_ai_partner_noatk_box);
	if (g_ai_partner_noatk_box)
	{
		snprintf(buf, bn, "    his attack starts refused: %ld, let through (forced by the game or a paired move): %ld (never-attack gates %s)%s",
			(long)g_hk_na_partner, (long)g_hk_na_partner_pass, g_noatk_hooks ? "installed" : "NOT installed",
			g_noatk_hooks ? "" : ": the code differs, nothing is refused");
		text_color(g_noatk_hooks ? kGrey : kYellow, buf);
	}
	ImGui::Checkbox("Park the partner: he stands still (experimental)", &g_ai_park_box);
	if (g_ai_park_box)
	{
		snprintf(buf, bn, "    %s; the game switched his AI back on %ld time(s) (paused again each time)",
			g_ai_parked_view ? "parked (the game's AI pause)" : "waiting for the next update / a level", g_ai_park_repaused_view);
		text_color(kGrey, buf);
	}
	text_color(kGrey, "To park him somewhere else: Teleport, Partner \"own saved spot\", then tick Park. Not below the level's kill floor.");
	ImGui::EndDisabled();
	if (pi >= 0)
	{
		const Hero &h = s.hero[pi];
		snprintf(buf, bn, "Partner: %s (AI), hp %.0f/%.0f, %s %.2f/%.2f, invulnerable %s, damage x%.2f", pi == 0 ? "Rorschach" : "Nite Owl",
			h.health, h.max_health, h.type == game::kCharType_Rorschach ? "rage" : "charge", h.meter, h.meter_max,
			h.invulnerable ? "yes" : "no", g_have.partner_taken);
		text(buf);
	}
}

static void draw_stats(const Status &, char *buf, size_t bn)
{
	ImGui::Checkbox("Count session stats", &g_want.stats);
	if (!g_feat_stats_ok || (g_stats_install_tried && !g_stats_hook))
	{
		snprintf(buf, bn, "Session stats: %s", g_stats_msg);
		wrap_color(kYellow, buf);
	}
	if (g_level_since)
	{
		const ULONGLONG t = (GetTickCount64() - g_level_since) / 1000;
		snprintf(buf, bn, "Time in level: %llu:%02llu (real time since the level was loaded)", t / 60, t % 60);
		text(buf);
	}
	if (!g_stats_hook)
		return;
	const ULONGLONG mins = (GetTickCount64() - g_st_since) / 60000;
	snprintf(buf, bn, "Session stats (since %02u:%02u, %llu min)", g_st_since_local.wHour, g_st_since_local.wMinute, mins);
	text(buf);
	if (ImGui::Button("Reset##stats", ImVec2(0, 0)))
		push_action(Action::stats_reset);
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Copy to log##stats", ImVec2(0, 0)))
		push_action(Action::stats_log);
	snprintf(buf, bn, "You:     hits %ld   damage %.1f   knockouts %ld", g_st_hits_dealt, g_st_dmg_dealt / 100.0, g_st_kos);
	text(buf);
	snprintf(buf, bn, "Taken:   hits %ld   damage %.1f   downed %ld", g_st_hits_taken, g_st_dmg_taken / 100.0, g_st_downed);
	text(buf);
	snprintf(buf, bn, "Partner: hits %ld   damage %.1f   knockouts %ld", g_st_partner_hits, g_st_partner_dmg / 100.0, g_st_partner_kos);
	text(buf);
	snprintf(buf, bn, "Other knockouts (environment, enemies): %ld", g_st_other_kos);
	text(buf);
	draw_stats_ai(buf, bn); // 0.2.0-preview6 ai_heroes group
	if (!g_have.stats)
		text_color(kGrey, "(paused: tick the box to count again)");
}

static void draw_checkpoints(const Status &s, char *buf, size_t bn)
{
	if (!g_feat_cp_ok)
	{
		snprintf(buf, bn, "Checkpoint / level select unavailable: %s", g_cp_feat_msg);
		wrap_color(kYellow, buf);
		return;
	}
	const cp::Level *cur = cp_level(s.scene_id);
	if (!s.level_loaded)
		snprintf(buf, bn, "Current: not in a level");
	else if (!cur)
		snprintf(buf, bn, "Current: level unknown yet");
	else
		snprintf(buf, bn, "Current: %s, checkpoint %d (%s)", cur->label, s.last_checkpoint, cp_name(s.last_checkpoint));
	text(buf);
	const cp::Level *lv = cp_level(g_want.last_level);
	if (!lv)
		lv = &cp::kLevels[2], g_want.last_level = lv->scene_id;
	if (ImGui::BeginCombo("Level##cp", lv->label, 0))
	{
		for (const cp::Level &l : cp::kLevels)
			if (ImGui::Selectable(l.label, l.scene_id == lv->scene_id, 0, ImVec2(0, 0)))
				g_want.last_level = l.scene_id;
		ImGui::EndCombo();
	}
	lv = cp_level(g_want.last_level);
	if (!cp_find(g_cp_sel) || cp_find(g_cp_sel)->id / 100 != lv->scene_id)
		g_cp_sel = lv->cps[0].id;
	for (int i = 0; i < lv->count; ++i)
	{
		const cp::Checkpoint &c = lv->cps[i];
		snprintf(buf, bn, "%d %s%s%s##cp%d", (int)c.id, c.name, i == 0 ? "   (start of the level)" : "",
			(cur == lv && c.id == s.last_checkpoint) ? "   <- current" : "", (int)c.id);
		if (ImGui::Selectable(buf, g_cp_sel == c.id, 0, ImVec2(0, 0)))
			g_cp_sel = c.id;
	}
	if (!g_nav_ready)
	{
		snprintf(buf, bn, "Not now: %s.", g_nav_why);
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(!g_nav_ready);
	if (full_button("Load selected checkpoint"))
		ImGui::OpenPopup("Load checkpoint?", 0);
	if (full_button("Restart at last checkpoint"))
		ImGui::OpenPopup("Restart at the last checkpoint?", 0);
	if (full_button("Restart level from the start"))
		ImGui::OpenPopup("Restart the level?", 0);
	ImGui::EndDisabled();
	snprintf(buf, bn, "Load %s, %s (%d)? Unsaved progress since the last checkpoint is lost.%s", lv->label, cp_name(g_cp_sel), g_cp_sel,
		beyond_progress_note(g_cp_sel));
	if (confirm_modal("Load checkpoint?", buf, "Load"))
		push_action(Action::load_cp, lv->scene_id, g_cp_sel);
	snprintf(buf, bn, "Reload %s at checkpoint %d? Unsaved progress since then is lost.", cur ? cur->label : "the level", s.last_checkpoint);
	if (confirm_modal("Restart at the last checkpoint?", buf, "Reload"))
		push_action(Action::restart_cp);
	snprintf(buf, bn, "Restart %s from the start (the intro plays)?", cur ? cur->label : "the level");
	if (confirm_modal("Restart the level?", buf, "Restart"))
		push_action(Action::restart_level);
	ImGui::TextWrapped("%s", "The level reloads (about the same as the game's own \"Restart from checkpoint\"). Enemies and items reset. "
		"The game autosaves at the next checkpoint you reach, as usual; a checkpoint beyond your saved progress is then saved as played.");
	if (g_progress_cp >= 0)
	{
		snprintf(buf, bn, "Your furthest saved checkpoint in this game mode: %d (%s).", (int)g_progress_cp, cp_name(g_progress_cp));
		text(buf);
	}
	ImGui::Checkbox("Allow quick jump without reload (experimental)", &g_want.quick_jump);
	if (g_want.quick_jump)
	{
		text("Experimental: enemies and doors keep their current state. Only inside the current level.");
		ImGui::BeginDisabled(!g_nav_ready || cur != lv || !g_feat_qj_ok);
		if (full_button("Quick jump to the selected checkpoint"))
			ImGui::OpenPopup("Quick jump?", 0);
		ImGui::EndDisabled();
		snprintf(buf, bn, "Jump to %s (%d) without a reload? Enemies, doors and scripts keep their current state; the checkpoint's "
			"restore actions (positions, music, triggers) run once.%s", cp_name(g_cp_sel), g_cp_sel, beyond_progress_note(g_cp_sel));
		if (confirm_modal("Quick jump?", buf, "Jump"))
			push_action(Action::quick_jump, g_cp_sel);
	}
	if (g_cp_msg[0])
	{
		if (!strncmp(g_cp_msg, "Not now", 7))
			wrap_color(kYellow, g_cp_msg);
		else
			ImGui::TextWrapped("%s", g_cp_msg);
	}
	if (g_bordello_restored_late && g_want.bordello)
		ImGui::TextWrapped("%s", "Bordello restore was switched on from the settings file: the in-memory patch and the eyelashes apply from the next "
			"level load (Restart at last checkpoint applies them now); the Dominatrix_3 files only after you return to the main menu "
			"(\"Apply the Bordello box already at the main menu\" makes the first level load them).");
}

static void draw_teleport(const Status &s, char *buf, size_t bn)
{
	if (!g_feat_tp_ok)
	{
		snprintf(buf, bn, "Teleport unavailable: %s", g_tp_feat_msg);
		wrap_color(kYellow, buf);
		return;
	}
	text("Teleport (current level only)");
	for (int i = 0; i < 4; ++i)
	{
		const TpSlot &t = g_tp[i];
		snprintf(buf, bn, "Slot %d: %s", i + 1, t.used ? t.label : "empty");
		text(buf);
		ImGui::SameLine(0.0f, -1.0f);
		snprintf(buf, bn, "Save##tp%d", i + 1);
		if (ImGui::Button(buf, ImVec2(0, 0)))
			push_action(Action::tp_save, i);
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::BeginDisabled(!t.used || t.scene_id != s.scene_id || !g_nav_ready);
		snprintf(buf, bn, "Go##tp%d", i + 1);
		if (ImGui::Button(buf, ImVec2(0, 0)))
			push_action(Action::tp_go, i);
		ImGui::EndDisabled();
	}
	text("Partner:");
	ImGui::RadioButton("next to me##tp", &g_want.partner_mode, 1);
	ImGui::SameLine(0.0f, -1.0f);
	ImGui::RadioButton("own saved spot##tp", &g_want.partner_mode, 2);
	ImGui::SameLine(0.0f, -1.0f);
	ImGui::RadioButton("leave##tp", &g_want.partner_mode, 0);
	ImGui::Checkbox("Also tell the camera (experimental)", &g_want.camera_notify);
	const cp::Level *cur = cp_level(s.scene_id);
	if (cur)
	{
		if (!cp_find(g_tp_cp_sel) || g_tp_cp_sel / 100 != cur->scene_id)
			g_tp_cp_sel = cur->cps[0].id;
		snprintf(buf, bn, "%s (%d)", cp_name(g_tp_cp_sel), g_tp_cp_sel);
		if (ImGui::BeginCombo("Go to a checkpoint position##tpcp", buf, 0))
		{
			for (int i = 0; i < cur->count; ++i)
			{
				snprintf(buf, bn, "%s (%d)##tpcp", cur->cps[i].name, (int)cur->cps[i].id);
				if (ImGui::Selectable(buf, g_tp_cp_sel == cur->cps[i].id, 0, ImVec2(0, 0)))
					g_tp_cp_sel = cur->cps[i].id;
			}
			ImGui::EndCombo();
		}
		ImGui::BeginDisabled(!g_nav_ready);
		if (ImGui::Button("Go##tpcp", ImVec2(0, 0)))
			push_action(Action::tp_go_cp, g_tp_cp_sel);
		ImGui::EndDisabled();
		// standing in the checkpoint's trigger can fire it (inferred): same save effect as a checkpoint load
		if (g_progress_cp < 0 || g_tp_cp_sel > g_progress_cp)
			wrap_color(kYellow, beyond_progress_note(g_tp_cp_sel) + 1);
	}
	snprintf(buf, bn, "Hook: %s | teleports %ld, refused %ld", g_eng_hook ? "installed (SceneNode::Update 0x496294)" : "not installed yet (installs on the first Go)",
		g_hk_tp_ok, g_hk_tp_refused);
	text(buf);
	if (g_tp_msg[0])
	{
		if (strstr(g_tp_msg, "refused") || strstr(g_tp_msg, "not saved") || strstr(g_tp_msg, "unavailable"))
			wrap_color(kYellow, g_tp_msg);
		else
			ImGui::TextWrapped("%s", g_tp_msg);
	}
}

static void hotkey_capture()
{
	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
	{
		g_hk_capture = -1;
		snprintf(g_hk_msg, sizeof(g_hk_msg), "Cancelled.");
		return;
	}
	static const ImGuiKey kNever[] = { ImGuiKey_Enter, ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_Delete, ImGuiKey_PageDown,
		ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_PrintScreen, ImGuiKey_Tab, ImGuiKey_Backspace };
	for (ImGuiKey k : kNever)
		if (ImGui::IsKeyPressed(k, false))
		{
			snprintf(g_hk_msg, sizeof(g_hk_msg), "Refused: the game, ReShade or Windows uses this key. Try another key (Esc = cancel).");
			return;
		}
	const bool ctrl = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl);
	const bool shift = ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift);
	const bool alt = ImGui::IsKeyDown(ImGuiKey_LeftAlt) || ImGui::IsKeyDown(ImGuiKey_RightAlt);
	for (const KeyDef &k : kKeys)
	{
		if (!ImGui::IsKeyPressed(k.im, false))
			continue;
		if (alt)
		{
			snprintf(g_hk_msg, sizeof(g_hk_msg), "Refused: Alt combinations are not offered (Windows uses them).");
			return;
		}
		const Binding b = { k.vk, (uint8_t)((ctrl ? HKM_CTRL : 0) | (shift ? HKM_SHIFT : 0)) };
		char name[48];
		binding_name(b, name, sizeof(name));
		if (const char *why = binding_refusal(b))
		{
			snprintf(g_hk_msg, sizeof(g_hk_msg), "Refused %s: %s.", name, why);
			return;
		}
		for (int j = 0; j < HK_COUNT; ++j)
			if (j != g_hk_capture && g_hk[j].vk == b.vk && g_hk[j].mods == b.mods)
			{
				g_hk_swap_b = b;
				g_hk_swap_i = g_hk_capture;
				g_hk_swap_j = j;
				g_hk_capture = -1;
				snprintf(g_hk_msg, sizeof(g_hk_msg), "%s is used by \"%s\".", name, kHk[j].label);
				ImGui::OpenPopup("Swap hotkeys?", 0);
				return;
			}
		g_hk[g_hk_capture] = b;
		snprintf(g_hk_msg, sizeof(g_hk_msg), "\"%s\" is now %s.", kHk[g_hk_capture].label, name);
		g_hk_load_msg[0] = 0; // the user rebinds: the note about dropped duplicates from the file is done
		wlog(lvl::info, "Hotkeys: \"%s\" bound to %s.", kHk[g_hk_capture].label, name);
		g_hk_capture = -1;
		return;
	}
}

static void draw_hotkeys(char *buf, size_t bn)
{
	ImGui::Checkbox("Hotkeys enabled (only while the game window is active and this menu is closed)", &g_hk_enabled);
	ImGui::TextWrapped("%s", "Keys need Ctrl and / or Shift. The game's own keys are refused (it reads keys without modifiers). "
		"If you changed the game's keys, avoid them here.");
	if (g_hk_load_msg[0])
		wrap_color(kYellow, g_hk_load_msg);
	if (g_hk_capture >= 0)
		hotkey_capture();
	for (int i = 0; i < HK_COUNT; ++i)
	{
		char name[48];
		binding_name(g_hk[i], name, sizeof(name));
		snprintf(buf, bn, "%s: %s", kHk[i].label, g_hk_capture == i ? "press a key (Esc = cancel)" : name[0] ? name : "(not bound)");
		text(buf);
		ImGui::SameLine(0.0f, -1.0f);
		snprintf(buf, bn, "Change##hk%d", i);
		if (ImGui::Button(buf, ImVec2(0, 0)))
		{
			g_hk_capture = i;
			snprintf(g_hk_msg, sizeof(g_hk_msg), "Press the new key for \"%s\" (with Ctrl and / or Shift; Esc = cancel).", kHk[i].label);
		}
		ImGui::SameLine(0.0f, -1.0f);
		snprintf(buf, bn, "Clear##hk%d", i);
		if (ImGui::Button(buf, ImVec2(0, 0)))
		{
			g_hk[i] = { 0, 0 };
			if (g_hk_capture == i)
				g_hk_capture = -1;
		}
	}
	if (ImGui::Button("Reset hotkeys to defaults", ImVec2(0, 0)))
	{
		hk_reset_defaults();
		g_hk_capture = -1;
		snprintf(g_hk_msg, sizeof(g_hk_msg), "Hotkeys back to their defaults.");
	}
	if (g_hk_msg[0])
		ImGui::TextWrapped("%s", g_hk_msg);
	if (g_hk_last[0])
	{
		snprintf(buf, bn, "Last hotkey: %s", g_hk_last);
		text(buf);
	}
	if (g_hk_swap_i >= 0)
	{
		char name[48];
		binding_name(g_hk_swap_b, name, sizeof(name));
		snprintf(buf, bn, "%s is used by \"%s\". Give it to \"%s\" and move the old key of \"%s\" there?", name, kHk[g_hk_swap_j].label,
			kHk[g_hk_swap_i].label, kHk[g_hk_swap_i].label);
		if (confirm_modal("Swap hotkeys?", buf, "Swap"))
		{
			g_hk[g_hk_swap_j] = g_hk[g_hk_swap_i];
			g_hk[g_hk_swap_i] = g_hk_swap_b;
			snprintf(g_hk_msg, sizeof(g_hk_msg), "Swapped.");
			g_hk_swap_i = g_hk_swap_j = -1;
		}
	}
}

static void draw_settings_file(char *buf, size_t bn)
{
	snprintf(buf, bn, "Settings file: %s (%s)", g_ini_path_utf8[0] ? g_ini_path_utf8 : "(no path)", g_ini_msg[0] ? g_ini_msg : "not read");
	ImGui::TextWrapped("%s", buf);
	ImGui::Checkbox("Restore these settings when the game starts", &g_restore_on_start);
	ImGui::Checkbox("Apply the Bordello box already at the main menu (bordello_early)", &g_bordello_early);
	if (g_saved_pending)
	{
		if (!g_settings_apply_done && g_restore_on_start && !g_unclean_banner)
			text("Saved settings are waiting (they apply on the first frame in a level).");
		else
			ImGui::TextWrapped("%s", g_unclean_banner ? "Saved settings were not applied (the last session did not end normally). Options you change "
				"are saved; the others keep their saved values until you apply or discard them." :
				"Saved settings are not applied this session ('Restore these settings when the game starts' is off). Options you change "
				"are saved; the others keep their saved values.");
		if (full_button("Apply saved settings"))
			push_action(Action::apply_saved);
		if (full_button("Discard saved settings"))
			push_action(Action::discard_saved);
	}
	if (full_button("Reset settings file to defaults"))
		ImGui::OpenPopup("Reset the settings?", 0);
	if (confirm_modal("Reset the settings?", "Switch every option off, put the hotkeys back to their defaults and clear the four teleport slots?", "Reset"))
		push_action(Action::reset_settings);
	ImGui::TextWrapped("%s", "Saved when this menu closes, 2 s after a hotkey toggle and after a teleport slot is saved. "
		"Buttons (load, teleport, skin check ...) and 'Unlock all abilities' are never saved.");
	ImGui::TextWrapped("%s", "Crash guard: after a change the file says the options are untested; once a level has run normally "
		"for 60 s with them it says they are fine. If the game ends before that, they are not applied at the next start.");
}

// ---------------------------------------------------------------- 0.2.0-preview2 Profile section (spec_saves.md section 5)
static void prof_text_level(int level, const char *s)
{
	if (level == 2)
		wrap_color(kRed, s);
	else if (level == 1)
		wrap_color(kYellow, s);
	else
		ImGui::TextWrapped("%s", s);
}

// the completed-levels list of save type t with scene 'id' set or cleared (spec 4.3 a): ids the user did not touch keep
// their order, new ids are appended in ascending order, unknown ids are always kept
static void prof_set_complete(int t, int32_t id, bool on)
{
	bool want[3];
	for (int k = 0; k < 3; ++k)
		want[k] = kpw::has_id(g_ed.edit.complete[t], 7 + k);
	want[id - 7] = on;
	std::vector<int32_t> out;
	for (int32_t x : g_ed.base.complete[t])
		if (x < 7 || x > 9 || want[x - 7])
			out.push_back(x);
	for (int k = 0; k < 3; ++k)
		if (want[k] && !kpw::has_id(out, 7 + k))
			out.push_back(7 + k);
	g_ed.edit.complete[t] = out;
}

static const char *prof_cp_label(int32_t id, char *buf, size_t n)
{
	if (id == 0)
		return snprintf(buf, n, "none (0)"), buf;
	const cp::Checkpoint *c = cp_find(id);
	if (c)
		snprintf(buf, n, "%d %s %s", (int)id, kpw::scene_label(id / 100), c->name);
	else
		snprintf(buf, n, "unknown %d", (int)id);
	return buf;
}

static void draw_restore_modals(char *buf, size_t bn)
{
	for (int raw = 0; raw < 2; ++raw)
	{
		if (!ImGui::BeginPopupModal(raw ? "Restore raw backup?" : "Restore backup?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
			continue;
		const pfs::BackupInfo *b = nullptr;
		for (const pfs::BackupInfo &x : g_blist)
			if (!strcmp(x.name, g_ed.sel))
				b = &x;
		if (!b)
		{
			text("The backup is no longer listed.");
			if (ImGui::Button("Close", ImVec2(120.0f, 0.0f)))
				ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
			continue;
		}
		snprintf(buf, bn, "Restore %s (%s, %s)?", b->name, b->created_local, b->reason);
		ImGui::TextWrapped("%s", buf);
		if (raw)
			wrap_color(kRed, "This backup holds a file that does not parse. The game's loader does not check records and could crash at Press Start, "
				"or start with a fresh profile. Restore it only if nothing else works.");
		ImGui::RadioButton("PROGRESS.kpw and SETTINGS.kpw##rm", &g_ed.restore_choice, 0);
		ImGui::RadioButton("PROGRESS.kpw only##rm", &g_ed.restore_choice, 1);
		ImGui::RadioButton("SETTINGS.kpw only##rm", &g_ed.restore_choice, 2);
		snprintf(buf, bn, "Now:    %s", g_disk.prog_ok ? g_disk.summary : g_disk.parse[0]);
		text(buf);
		snprintf(buf, bn, "Backup: %s%s", b->summary, b->root ? "   (the copy in the second backup location)" : "");
		text(buf);
		if (g_disk.prog_ok && g_ed.sel_prog_ok && g_ed.restore_choice != 2)
		{
			char lines[24][160];
			const int n = kpw::describe_changes(g_disk.g, g_ed.sel_prog, lines, 24);
			if (kpw::equal(g_disk.g, g_ed.sel_prog))
				text("PROGRESS: the backup holds the same progress as the file now.");
			for (int i = 0; i < n && i < 24; ++i)
			{
				snprintf(buf, bn, "  %s", lines[i]);
				text(buf);
			}
		}
		const int st = g_pg.state;
		if (st == PS_S0)
			ImGui::TextWrapped("%s", "The game has not read the profile yet: the files are replaced now and the game reads them when you press Start.");
		else if (st == PS_S1)
			ImGui::TextWrapped("%s", "Main menu: the files are replaced, then the game re-reads them (its own load). If that cannot be verified, "
				"the restore stays armed and is finished at the next start (it asks first if the profile changed meanwhile).");
		else
		{
			snprintf(buf, bn, "Not now: %s. Restore works at the title screen or the main menu; 'Restore at next start' works from anywhere.", g_pg.why[0] ? g_pg.why : g_pg.label);
			wrap_color(kYellow, buf);
		}
		text("A backup of the current files is made first, so this restore can be undone.");
		if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemDefaultFocus();
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::BeginDisabled(st == PS_S2 || prof_busy() || (st == PS_S1 && !g_feat_prof_eng_ok));
		if (ImGui::Button(raw ? "Restore raw" : "Restore", ImVec2(120.0f, 0.0f)))
		{
			push_action(Action::prof_restore, prof_mask_of(g_ed.restore_choice), raw);
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndDisabled();
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::BeginDisabled(prof_busy());
		if (ImGui::Button(raw ? "Raw at next start" : "Restore at next start", ImVec2(0.0f, 0.0f)))
		{
			push_action(Action::prof_restore_next, prof_mask_of(g_ed.restore_choice), raw);
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndDisabled();
		ImGui::EndPopup();
	}
}

static void prof_select_backup(const pfs::BackupInfo &b)
{
	snprintf(g_ed.sel, sizeof(g_ed.sel), "%s", b.name);
	g_ed.sel_status = b.status;
	g_ed.restore_choice = 0;
	g_ed.sel_prog_ok = false;
	wchar_t dir[MAX_PATH], fp[MAX_PATH];
	pfs::BackupInfo bi;
	prof_find_backup(b.name, true, bi, dir, MAX_PATH);
	pfs::Blob bl;
	kpw::File f;
	char why[160];
	if (dir[0] && pfs::join(fp, MAX_PATH, dir, pfs::kFileW[0]) && pfs::read_shared(fp, bl) && bl.present &&
		kpw::parse(bl.d.data(), bl.d.size(), kpw::kLpsId, f, why, sizeof(why)))
		g_ed.sel_prog_ok = kpw::decode_progress(f, g_ed.sel_prog, why, sizeof(why));
}

static void draw_editor(char *buf, size_t bn)
{
	ImGui::SeparatorText("Save editor (PROGRESS.kpw)");
	// availability (spec 4.6) and route (4.1)
	const char *reason = nullptr;
	int level = 1, route = 0;
	char rbuf[400];
	const bool fresh_mem = g_mem_ok && [] {
		for (const auto &v : g_mem.complete) if (!v.empty()) return false;
		for (int32_t c : g_mem.lastcp) if (c) return false;
		for (int l = 0; l < 2; ++l) for (const auto &h : g_mem.abil[l]) for (uint8_t x : h) if (x) return false;
		return true; }();
	const bool disk_progress = g_disk.prog_ok && [] {
		for (const auto &v : g_disk.g.complete) if (!v.empty()) return true;
		for (int32_t c : g_disk.g.lastcp) if (c) return true;
		return false; }();
	if (g_pend.armed)
		reason = "A restore is pending: the editor is off until it is finished or cancelled.";
	else if (g_prof_layout_fail)
		snprintf(rbuf, sizeof(rbuf), "Save editor disabled: %s", g_prof_layout_msg), reason = rbuf, level = 2;
	else if (!g_disk.prog_ok)
		snprintf(rbuf, sizeof(rbuf), "The editor needs a PROGRESS.kpw that parses and gives the same bytes after parse -> write: %s. The editor stays off; "
			"backups and restore still work.", g_disk.parse[0][0] ? g_disk.parse[0] : "not read yet"), reason = rbuf;
	else if (prof_busy())
		reason = "An operation is running.";
	else if (g_pg.state == PS_S1)
	{
		if (!g_mem_ok)
			snprintf(rbuf, sizeof(rbuf), "Save editor disabled: %s", g_mem_why[0] ? g_mem_why : "the profile in memory cannot be read"), reason = rbuf, level = 2;
		else if (fresh_mem && disk_progress)
			reason = "The game could not read your profile at start (memory holds a fresh profile, the file has progress). Saving now would overwrite the "
				"file with an empty profile, so the editor is off. Use Restore.", level = 2;
		else if (!g_feat_prof_eng_ok)
			snprintf(rbuf, sizeof(rbuf), "The editor needs the post-update queue, which is unavailable: %s", g_tp_feat_msg), reason = rbuf;
		else
			route = 1;
	}
	else if (g_pg.state == PS_S0)
	{
		if (g_editor_file_mode)
			route = 2;
		else
			reason = "Press Start first: the game has not read the profile yet. (Or tick 'File mode' below to edit the file before the game reads it.)";
	}
	else
		reason = !g_pg.idle ? "The game is saving; trying again..." : strstr(g_pg.why, "still loading") ? "Wait until the menu has finished loading." :
			"The save editor works in the main menu. Quit to the main menu first.";
	ImGui::Checkbox("File mode at the title screen (editor_file_mode; writes PROGRESS.kpw before the game reads it)", &g_editor_file_mode);
	if (!route)
	{
		g_ed.on = false;
		prof_text_level(level, reason);
		if (g_disk.prog_ok)
		{
			snprintf(buf, bn, "PROGRESS.kpw: %s", g_disk.summary);
			ImGui::TextWrapped("%s", buf);
		}
		return;
	}
	const kpw::Progress &src = route == 1 ? g_mem : g_disk.g;
	if (!g_ed.on || g_ed.route != route)
	{
		g_ed.base = g_ed.edit = src;
		g_ed.on = true;
		g_ed.route = route;
	}
	else if (kpw::equal(g_ed.edit, g_ed.base) && !kpw::equal(g_ed.base, src))
		g_ed.base = g_ed.edit = src;
	const bool changed_under = !kpw::equal(g_ed.base, src);
	if (route == 1)
	{
		char lines[12][160];
		const int nd = kpw::describe_changes(g_disk.g, g_mem, lines, 12); // names every difference (an 'Other differences' line at least)
		if (kpw::equal(g_disk.g, g_mem))
			text("Main menu: edits go to the game's memory, then the game saves PROGRESS.kpw itself.   memory = disk: yes");
		else
		{
			wrap_color(kYellow, "Memory differs from disk (progress since the last save, e.g. a pickup or tutorial). Saving the edit writes these too, "
				"as the game's next checkpoint would:");
			for (int i = 0; i < nd && i < 12; ++i)
			{
				snprintf(buf, bn, "  %s", lines[i]);
				text(buf);
			}
		}
	}
	else
		wrap_color(kYellow, "File mode: the game has not read the profile yet; the edit is written to PROGRESS.kpw and read at Press Start.");
	if (changed_under)
		wrap_color(kYellow, "The profile changed since you started editing. Discard the changes and review again.");
	kpw::Progress &e = g_ed.edit;
	ImGui::BeginDisabled(changed_under);
	for (int t = 0; t < kpw::kSaveTypes; ++t)
	{
		snprintf(buf, bn, "%s:", kpw::kSaveTypeName[t]);
		text(buf);
		for (int32_t id = 7; id <= 9; ++id)
		{
			bool v = kpw::has_id(e.complete[t], id);
			snprintf(buf, bn, "%s##c%d%d", kpw::scene_label(id), t, (int)id);
			ImGui::SameLine(0.0f, -1.0f);
			if (ImGui::Checkbox(buf, &v))
				prof_set_complete(t, id, v);
		}
		for (int32_t x : e.complete[t])
			if (x < 7 || x > 9)
			{
				snprintf(buf, bn, "    unknown id %d (kept)", (int)x);
				text(buf);
			}
		if (kpw::has_id(e.complete[t], 9) && !kpw::has_id(e.complete[t], 8))
			wrap_color(kYellow, "    Bordello is marked complete but Streets of Riot is not (a gap; allowed).");
		else if (kpw::has_id(e.complete[t], 8) && !kpw::has_id(e.complete[t], 7))
			wrap_color(kYellow, "    Streets of Riot is marked complete but Nightclub is not (a gap; allowed).");
		char ls[120];
		kpw::level_select_line(e.complete[t], ls, sizeof(ls));
		snprintf(buf, bn, "    -> %s", ls);
		text(buf);
		char cur[96], lab[140];
		snprintf(buf, bn, "Last checkpoint##lc%d", t);
		if (ImGui::BeginCombo(buf, prof_cp_label(e.lastcp[t], cur, sizeof(cur)), 0))
		{
			snprintf(lab, sizeof(lab), "none (0)##lc%d_0", t);
			if (ImGui::Selectable(lab, e.lastcp[t] == 0, 0, ImVec2(0, 0)))
				e.lastcp[t] = 0;
			const int32_t orig = g_ed.base.lastcp[t];
			if (orig != 0 && !cp_find(orig))
			{
				snprintf(lab, sizeof(lab), "unknown %d (keep)##lc%d_k", (int)orig, t);
				if (ImGui::Selectable(lab, e.lastcp[t] == orig, 0, ImVec2(0, 0)))
					e.lastcp[t] = orig;
			}
			for (const cp::Level &lv : cp::kLevels)
				for (int i = 0; i < lv.count; ++i)
				{
					snprintf(lab, sizeof(lab), "%s##lc%d_%d", prof_cp_label(lv.cps[i].id, cur, sizeof(cur)), t, (int)lv.cps[i].id);
					if (ImGui::Selectable(lab, e.lastcp[t] == lv.cps[i].id, 0, ImVec2(0, 0)))
						e.lastcp[t] = lv.cps[i].id;
				}
			ImGui::EndCombo();
		}
		// what the game does with it [code: command_game_checkpoint_reached 0x74F382 raises it only in the last playable
		// scene and only to a higher id; command_menu_button_triggered 0x78ABD4 resumes the chosen level at it when its
		// level matches and never once Bordello is complete for the save type] (preview2 review fix)
		const int32_t lastplay = kpw::last_playable(e.complete[t]);
		const int32_t cpl = e.lastcp[t] / 100;
		if (kpw::has_id(e.complete[t], 9))
			text_color(kGrey, "    Last checkpoint: not used by the game while Bordello is complete for this save type (level select starts levels from "
				"their beginning).");
		else if (e.lastcp[t] != 0 && e.lastcp[t] != g_ed.base.lastcp[t] && cpl > lastplay)
		{
			snprintf(buf, bn, "    This checkpoint belongs to a later level than %s (the last playable level). The game only raises this value, so no "
				"checkpoint of %s is saved for this save type until a higher one is reached: quitting and resuming restarts that level from its beginning.",
				kpw::scene_label(lastplay), kpw::scene_label(lastplay));
			wrap_color(kYellow, buf);
		}
		else if (e.lastcp[t] != 0 && e.lastcp[t] != g_ed.base.lastcp[t] && cpl < lastplay && cpl >= 7)
		{
			snprintf(buf, bn, "    This checkpoint is in %s, an earlier level: picking %s in level select resumes it at this checkpoint (other levels start "
				"from their beginning) until the first checkpoint you reach in %s replaces it.", kpw::scene_label(cpl), kpw::scene_label(cpl),
				kpw::scene_label(lastplay));
			wrap_color(kYellow, buf);
		}
	}
	// pickups (spec 4.3 c)
	if (route == 1 && !g_abil_ids_ok)
		wrap_color(kYellow, g_abil_note);
	else if (g_abil_note[0])
		text_color(kGrey, g_abil_note);
	ImGui::BeginDisabled(route == 1 && !g_abil_ids_ok);
	for (int l = 0; l < 2; ++l)
	{
		text(l ? "Pickups (co-op player 2):" : "Pickups (single player / co-op player 1):");
		for (int h = 0; h < kpw::kHeroes; ++h)
			for (int k = 0; k < 6; ++k)
			{
				const int sl = kpw::pickup_slot(h, k);
				bool v = e.abil[l][h][sl] != 0;
				snprintf(buf, bn, "%s PICKUP_%d (%s)##pk%d%d%d", kpw::kHeroName[h], k + 1, kpw::kPickupLevel[k], l, h, k);
				if (ImGui::Checkbox(buf, &v))
					e.abil[l][h][sl] = v ? 1 : 0;
			}
	}
	ImGui::EndDisabled();
	// tutorials (spec 4.3 d): reset only
	{
		static const char *const who[3] = { "Rorschach", "Nite Owl", "both" };
		int len = snprintf(buf, bn, "Tutorials seen:");
		for (size_t i = 0; i < e.tutorials.size() && i < 3 && len > 0 && (size_t)len < bn; ++i)
		{
			len += snprintf(buf + len, bn - len, " %s %u (text", who[i], (unsigned)e.tutorials[i].size());
			for (size_t k = 0; k < e.tutorials[i].size() && k < 12 && (size_t)len < bn; ++k)
				len += snprintf(buf + len, bn - len, " %d", (int)e.tutorials[i][k]);
			if ((size_t)len < bn)
				len += snprintf(buf + len, bn - len, ")");
		}
		ImGui::TextWrapped("%s", buf);
		if (ImGui::Button("Reset tutorials seen", ImVec2(0, 0)))
			for (auto &v : e.tutorials)
				v.clear();
	}
	// counters (spec 4.3 e)
	text("Counters (not used by Part 2):");
	for (int k = 0; k < 4; ++k)
	{
		snprintf(buf, bn, "  %s: %d", kpw::kCounterName[k], (int)e.counters[k]);
		text(buf);
		static const int32_t steps[5] = { 0, 1, 10, 100, 1000 };
		for (int i = 0; i < 5; ++i)
		{
			ImGui::SameLine(0.0f, -1.0f);
			snprintf(buf, bn, i ? "+%d##ct%d" : "0##ct%d_%d", i ? (int)steps[i] : k, i ? k : 0);
			if (ImGui::Button(buf, ImVec2(0, 0)))
			{
				const int64_t nv = i ? (int64_t)e.counters[k] + steps[i] : 0;
				e.counters[k] = (int32_t)(nv > 9999999 ? 9999999 : nv < 0 ? 0 : nv);
			}
		}
	}
	ImGui::EndDisabled();
	static char lines[40][160];
	const int n = kpw::describe_changes(g_ed.base, e, lines, 40);
	snprintf(buf, bn, "Pending changes: %d", n);
	text(buf);
	for (int i = 0; i < n && i < 40; ++i)
	{
		snprintf(buf, bn, "  %s", lines[i]);
		text(buf);
	}
	ImGui::BeginDisabled(n == 0 || changed_under || prof_busy());
	if (full_button("Review and apply..."))
		ImGui::OpenPopup("Apply the save edits?", 0);
	ImGui::EndDisabled();
	ImGui::BeginDisabled(n == 0);
	if (full_button("Discard the changes"))
		g_ed.edit = g_ed.base;
	ImGui::EndDisabled();
	if (route == 1)
	{
		// PC test plan step 4: the game saves its unchanged memory; the log says whether the file came out byte-identical
		ImGui::BeginDisabled(n != 0 || changed_under || prof_busy());
		if (full_button("Test: let the game save now without changes"))
			ImGui::OpenPopup("Test save without changes?", 0);
		ImGui::EndDisabled();
		if (confirm_modal("Test save without changes?", "Back up, then ask the game to save PROGRESS.kpw from its memory without any change "
			"(the game's own save, as at a checkpoint)? The log says whether the file came out byte-identical.", "Save"))
			push_action(Action::prof_apply, 1, 1);
	}
	if (ImGui::BeginPopupModal("Apply the save edits?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		snprintf(buf, bn, route == 1 ? "Back up and save these %d change(s)? The game writes PROGRESS.kpw itself." :
			"Back up and write these %d change(s) to PROGRESS.kpw? The game reads it when you press Start.", n);
		ImGui::TextWrapped("%s", buf);
		for (int i = 0; i < n && i < 40; ++i)
		{
			snprintf(buf, bn, "  %s", lines[i]);
			text(buf);
		}
		if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
			ImGui::CloseCurrentPopup();
		ImGui::SetItemDefaultFocus();
		ImGui::SameLine(0.0f, -1.0f);
		if (ImGui::Button("Apply", ImVec2(120.0f, 0.0f)))
		{
			push_action(Action::prof_apply, route);
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

static void draw_profile(char *buf, size_t bn)
{
	if (!g_feat_prof_ok)
	{
		snprintf(buf, bn, "Profile backup / restore and the save editor are unavailable: %s", g_prof_feat_msg);
		wrap_color(kYellow, buf);
		return;
	}
	g_prof_view_wanted = true;
	if (!g_ploc.ok)
	{
		wrap_color(kYellow, g_ploc.tried ? g_ploc.msg : "Looking for the profile folder...");
		if (full_button("Find the profile folder again"))
			push_action(Action::prof_locate);
		return;
	}
	snprintf(buf, bn, "Profile %s   [state: %s, %s]%s%s", g_ploc.dir8, prof_state_name(g_pg), g_pg.idle ? "idle" : "saving / loading",
		g_pg.state == PS_S2 && g_pg.why[0] ? "  not now: " : "", g_pg.state == PS_S2 ? g_pg.why : "");
	ImGui::TextWrapped("%s", buf);
	for (int i = 0; i < pfs::kFiles; ++i)
	{
		if (g_disk.b[i].present)
			snprintf(buf, bn, "  %s %u B  %s  %s", pfs::kFile8[i], (unsigned)g_disk.b[i].d.size(), g_disk.mtime[i], g_disk.parse[i]);
		else
			snprintf(buf, bn, "  %s %s", pfs::kFile8[i], g_disk.read ? g_disk.parse[i] : "(not read yet)");
		text(buf);
	}
	if (g_prof_msg[0])
		prof_text_level(g_prof_msg_level, g_prof_msg);
	if (prof_busy())
		text("Working...");
	ImGui::BeginDisabled(prof_busy());
	if (full_button("Back up profile now"))
		push_action(Action::prof_backup);
	ImGui::EndDisabled();
	if (full_button("Write the backups folder path to the log"))
		push_action(Action::prof_log_path);
	if (full_button("Read the backups list again"))
		g_blist_dirty = true; // e.g. after deleting old folders in Explorer
	ImGui::Checkbox("Back up automatically when the game starts (backup_on_start)", &g_backup_on_start);
	{
		int here = 0, there = 0;
		for (const pfs::BackupInfo &x : g_blist)
			here += (x.copies & 1) != 0, there += (x.copies & 2) != 0;
		snprintf(buf, bn, "%d backup(s), %u KB. Next to the profile: %d in %s%s", (int)g_blist.size(), (unsigned)((g_blist_bytes + 1023) / 1024), here, g_ploc.root8,
			g_ploc.root_in_game ? " (inside the game folder: uninstalling the game, 'delete local content' or deleting the game folder deletes them with "
			"the profile)." : ".");
		ImGui::TextWrapped("%s", buf);
		if (g_ploc.root2[0])
			snprintf(buf, bn, "Copies outside the game folder: %d in %s (backup_copy_dir=; they survive an uninstall). Nothing is deleted automatically; "
				"delete old folders in Explorer.", there, g_ploc.root2_8);
		else
			snprintf(buf, bn, "Second backup location: %s. Nothing is deleted automatically; delete old folders in Explorer.", g_ploc.root2_msg);
		if (g_ploc.root2[0])
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(g_ploc.root_in_game ? kYellow : kGrey, buf);
		if (g_blist_more > 0)
		{
			snprintf(buf, bn, "%d older backup folder(s) are not read (more than %u in one location); only the newest are listed.", g_blist_more,
				(unsigned)pfs::kMaxListed);
			text(buf);
		}
	}
	if (g_disk.read && g_disk.read_ok[0] && g_disk.read_ok[1] && !g_disk.b[0].present && !g_disk.b[1].present)
		wrap_color(kYellow, "The profile folder holds no PROGRESS.kpw or SETTINGS.kpw. To get your progress back, restore a backup at the title screen "
			"(before you press Start). If you press Start first, the game creates a new, empty profile.");
	if (g_pend.armed)
	{
		snprintf(buf, bn, "Restore pending: %s (%s), armed %s. It runs at the next start, at the title screen, before the game reads the profile, if the "
			"profile files are still as they were when it was armed. Quit with the game's own Quit (it does not save).", g_pend.backup,
			prof_mask_text(g_pend.mask), g_pend.armed_local);
		wrap_color(kYellow, buf);
		if (g_pend_hold[0])
		{
			snprintf(buf, bn, "Not run by itself at this start: %s. Run it now only if you want that backup back.", g_pend_hold);
			prof_text_level(g_pend_hold_level == 2 ? 2 : 1, buf);
		}
		ImGui::BeginDisabled(prof_busy() || g_pg.state == PS_S2 || (g_pg.state == PS_S1 && !g_feat_prof_eng_ok));
		if (full_button(g_pg.state == PS_S0 ? "Run the pending restore now (title screen)" : "Run the pending restore now (main menu)"))
			push_action(Action::prof_run_pending);
		ImGui::EndDisabled();
		ImGui::BeginDisabled(prof_busy());
		if (full_button("Cancel the pending restore"))
			ImGui::OpenPopup("Cancel the pending restore?", 0);
		ImGui::EndDisabled();
		if (prof_busy())
			text_color(kGrey, "(Run / Cancel: an operation is running.)");
		if (confirm_modal("Cancel the pending restore?", "Remove the pending restore? The profile files are not touched.", "Remove"))
			push_action(Action::prof_cancel_pending);
	}
	else
		text("Restore pending: none");
	if (g_prof_offer[0])
	{
		snprintf(buf, bn, "Restore the backup made before the last edit (%s)...", g_prof_offer);
		ImGui::BeginDisabled(prof_busy() || g_pend.armed);
		for (const pfs::BackupInfo &b : g_blist)
			if (!strcmp(b.name, g_prof_offer) && b.status == pfs::B_OK && full_button(buf))
			{
				prof_select_backup(b);
				ImGui::OpenPopup("Restore backup?", 0);
			}
		ImGui::EndDisabled();
		if (g_pend.armed)
			text_color(kGrey, "(Finish or cancel the pending restore first.)");
	}
	ImGui::SeparatorText("Backups (newest first)");
	int shown = 0;
	for (size_t i = 0; i < g_blist.size() && shown < 40; ++i, ++shown)
	{
		const pfs::BackupInfo &b = g_blist[i];
		snprintf(buf, bn, "%s  %-19s  %s  %s%s", b.created_local[0] ? b.created_local : b.name, b.reason, b.summary, pfs::status_text(b.status),
			b.copies == 3 ? "" : b.copies == 2 ? "  (only in the second location)" : g_ploc.root2[0] ? "  (no copy in the second location)" : "");
		if (b.status == pfs::B_OK)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
		if (b.status != pfs::B_DAMAGED)
		{
			ImGui::BeginDisabled(prof_busy() || g_pend.armed);
			snprintf(buf, bn, "%s##b%d", b.status == pfs::B_OK ? "Restore..." : "Restore raw...", (int)i);
			if (ImGui::Button(buf, ImVec2(0, 0)))
			{
				prof_select_backup(b);
				ImGui::OpenPopup(b.status == pfs::B_OK ? "Restore backup?" : "Restore raw backup?", 0);
			}
			ImGui::EndDisabled();
			ImGui::SameLine(0.0f, -1.0f);
		}
		snprintf(buf, bn, "Details##bd%d", (int)i);
		if (i < sizeof(g_ed.details))
			ImGui::Checkbox(buf, &g_ed.details[i]);
		if (i < sizeof(g_ed.details) && g_ed.details[i])
		{
			snprintf(buf, bn, "  folder %s%s%s", b.name, b.why[0] ? "; " : "", b.why);
			ImGui::TextWrapped("%s", buf);
			ImGui::TextWrapped("%s", b.manifest);
		}
	}
	if (g_blist.size() > 40)
		text("(older backups are not shown here)");
	draw_restore_modals(buf, bn);
	draw_editor(buf, bn);
	ImGui::Checkbox("Show SETTINGS.kpw (read only)", &g_ed.show_settings);
	if (g_ed.show_settings)
	{
		if (!g_disk.parse_ok[1])
		{
			snprintf(buf, bn, "SETTINGS.kpw: %s", g_disk.parse[1]);
			text(buf);
		}
		else
		{
			static char lines[32][200];
			const int n = kpw::settings_lines(g_disk.f[1], lines, 32);
			for (int i = 0; i < n && i < 32; ++i)
				text(lines[i]);
			text("Settings are changed in the game's own menu, which saves them. The add-on never writes SETTINGS.kpw except to restore a backup.");
		}
	}
	draw_controls(buf, bn); // 0.2.0-preview6 overlays group: the controls viewer
}

// 0.2.0-preview3 "Send logs (make a report folder)": the button (top of the window: with the result line and the two
// folder buttons; in the Log section: the button only, next to "Write one status line now")
static const char *const kReportBtn = "Send logs (make a report folder)";
static void report_button_pressed()
{
	if (InterlockedCompareExchange(&g_rep_state, 0, 0) == 1)
		return;
	if (g_build_ok)
	{
		push_action(Action::report, 0);
		return;
	}
	// unsupported build: only the exe probe's per-frame event (exe_probe.cpp, read only); the overlay starts it with what it knows
	wlog(lvl::info, "STATUS unsupported build (the menu is inactive): %s", g_build_msg);
	report_start("Unsupported build: the menu is inactive; it read only the exe image for the PROBE lines in watchmen_menu.log "
		"(no state, options, patches or counters).\r\n", "button", -1);
}

static void draw_report(bool top, char *buf, size_t bn)
{
	if (top)
		report_poll(); // also with an unsupported build (no per-frame step then)
	const bool running = InterlockedCompareExchange(&g_rep_state, 0, 0) == 1;
	ImGui::BeginDisabled(running);
	snprintf(buf, bn, "%s%s", running ? "working..." : kReportBtn, top ? "" : "##log");
	if (ImGui::Button(buf, ImVec2(0, 0)))
		report_button_pressed();
	ImGui::EndDisabled();
	if (!top)
		return;
	if (running)
	{
		char p[240];
		rep::prog_get(g_rep_prog, p, sizeof(p));
		snprintf(buf, bn, "working... %s", p);
		text_color(kGrey, buf);
		return;
	}
	if (!g_rep_msg[0])
		return;
	if (g_rep_level == 0)
		ImGui::TextWrapped("%s", g_rep_msg);
	else
		wrap_color(g_rep_level == 2 ? kRed : kYellow, g_rep_msg);
	if (!g_rep_folder[0])
		return;
	if (ImGui::Button("Open folder##report", ImVec2(0, 0)))
		report_open_folder();
	// "Copy path" only when ReShade's ImGui function table has the clipboard entry
	if (imgui_function_table_instance() && imgui_function_table_instance()->SetClipboardText)
	{
		ImGui::SameLine(0.0f, -1.0f);
		if (ImGui::Button("Copy path##report", ImVec2(0, 0)))
		{
			ImGui::SetClipboardText(g_rep_folder8);
			wlog(lvl::info, "Report: folder path copied to the clipboard.");
		}
	}
}

// 0.2.0-preview6 camera group, overlay side
// 0.2.0-preview6 overlays group, overlay side
// 0.2.0-preview6 physics group, overlay side
// 0.2.0-preview6 ai_heroes group, overlay side
// 0.2.0-preview6 misc group, overlay side (Sound, ReShade compatibility, two probe rows)

void draw_overlay(reshade::api::effect_runtime *rt) // 0.2.0-preview6 misc group: the runtime is used by the self-test
{
	char buf[700];
	text("Watchmen Menu " WM_VERSION " - everything is OFF unless you tick it or it was restored from watchmen_menu.ini.");
	if (!g_build_ok)
	{
		text_color(kRed, "Unsupported build: the menu does nothing.");
		ImGui::TextWrapped("%s", g_build_msg);
		ImGui::TextWrapped("%s", "It works with Data\\Engine\\KapowMultiDEDRM.exe and the Steam Data\\Engine\\KapowMulti.exe of Watchmen Part 2.");
		ImGui::TextWrapped("%s", "It wrote a read-only probe of this exe to watchmen_menu.log (PROBE lines, at start-up, at the first frame and 300 frames later).");
		draw_report(true, buf, sizeof(buf)); // 0.2.0-preview3: a report helps most exactly here
		return;
	}
	text_color(kYellow, "0.2 PREVIEW: the new features have not been tested in the game yet.");
	ms_overlay_frame(rt); // 0.2.0-preview6 misc group: input test frames, the self-test report once its frames are counted
	draw_report(true, buf, sizeof(buf)); // 0.2.0-preview3
	// a pending profile restore is shown here too, not only in the Profile section (preview2 review fix)
	if (g_feat_prof_ok && g_ploc.ok && g_pend.armed)
	{
		snprintf(buf, sizeof(buf), "Profile: a restore of %s (%s) is pending%s%s. See 'Profile: backups and save editor'.", g_pend.backup, prof_mask_text(g_pend.mask),
			g_pend_hold[0] ? " and waits for your decision: " : "; it runs at the next start, before the game reads the profile", g_pend_hold);
		wrap_color(g_pend_hold[0] && g_pend_hold_level == 2 ? kRed : kYellow, buf);
	}

	if (g_ai_swap_back_pending) // 0.2.0-preview6 review fix: Switch everything off is still swapping back
	{
		snprintf(buf, sizeof(buf), "Switch everything off: the swap back to %s is pending%s%s. Both heroes stay invulnerable until it is done.",
			ai::hero_name(g_ai_swap_mode_type), g_ai_swap_back_why[0] ? "; waiting: " : "", g_ai_swap_back_why);
		wrap_color(kYellow, buf);
	}
	if (g_exe_name)
	{
		snprintf(buf, sizeof(buf), "Exe: %s.", g_exe_name);
		text_color(kGrey, buf);
	}
	if (!g_exe_laa)
		wrap_color(kYellow, "Note: this exe is limited to 2 GB of memory (not large-address-aware; KapowMultiDEDRM.exe here has 4 GB). Busy levels "
			"at high resolution with ReShade can run out, for example on a ReShade screenshot.");
	if (!g_text_crc_ok)
	{
		snprintf(buf, sizeof(buf), "Warning: the game's code differs from the reference exe (CRC32 0x%08X, expected 0x%08X). "
			"Something changed the exe or patches it in memory. The menu still works, but tell us if anything misbehaves.",
			g_text_crc, game::kTextCrc32);
		wrap_color(kYellow, buf);
	}
	if (!(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad))
		text_color(kGrey, "To use a controller here: ReShade > Settings > Gamepad navigation.");
	else
		text_color(kGrey, "Controller: the game also sees the pad while you use this menu; tick 'Freeze the game while this menu is open'.");
	if (g_unclean_banner && g_saved.have && g_saved_pending)
	{
		wrap_color(kYellow, "The last session did not end normally; saved settings were not applied.");
		if (full_button("Apply saved settings##banner"))
			push_action(Action::apply_saved);
		if (full_button("Discard saved settings##banner"))
			push_action(Action::discard_saved);
	}

	const Status &s = g_status;
	// quick toggles (focus starts on the first one)
	if (ImGui::BeginTable("##quick", 2, 0, ImVec2(0, 0), 0.0f))
	{
		ImGui::TableNextColumn();
		invuln_checkbox("Invulnerable##qt");
		if (ImGui::IsWindowAppearing())
			ImGui::SetItemDefaultFocus();
		ImGui::TableNextColumn();
		ImGui::Checkbox("Infinite rage / charge##qt", &g_want.meter);
		ImGui::TableNextColumn();
		ImGui::Checkbox("Game speed##qt", &g_want.speed_on);
		ImGui::TableNextColumn();
		ImGui::Checkbox("Freeze while menu open##qt", &g_want.freeze_in_menu);
		ImGui::TableNextColumn();
		ImGui::Checkbox("One-hit kills##qt", &g_want.one_hit);
		ImGui::TableNextColumn();
		ImGui::Checkbox("Session stats##qt", &g_want.stats);
		ImGui::TableNextColumn();
		ImGui::Checkbox("Music off##qt", &g_want.snd_music_off); // 0.2.0-preview6 misc group
		ImGui::EndTable();
	}

	if (ImGui::CollapsingHeader("Status", ImGuiTreeNodeFlags_DefaultOpen))
		draw_status(s);
	if (ImGui::CollapsingHeader("Cheats", ImGuiTreeNodeFlags_DefaultOpen))
		draw_cheats(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Combat", 0))
		draw_combat(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Physics: knockback and void rescue", 0))
		draw_physics(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("AI partner", 0))
		draw_partner(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Session stats", 0))
		draw_stats(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Sound", 0)) // 0.2.0-preview6 misc group
		draw_sound(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Mouse sensitivity", 0)) // 0.2.0-preview11
		draw_mouse(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Checkpoints and levels", 0))
		draw_checkpoints(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Teleport", 0))
		draw_teleport(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Camera", 0)) // 0.2.0-preview6
		draw_camera(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("World overlays", 0)) // 0.2.0-preview6 overlays group
		draw_world_overlays(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Physics: bring enemies, bodies, gun, fly", 0)) // 0.2.0-preview6 physics group
		draw_physics_pg(s, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("AI and heroes: practice, dance, clear room, hero speed, swap, weapons, scenes", 0)) // 0.2.0-preview6 ai_heroes group
		draw_ai(s, buf, sizeof(buf));

	if (ImGui::CollapsingHeader("Bordello", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Checkbox(kBordelloLabel, &g_want.bordello);
		// 0.2.0-preview24: the NightClub dancer outfits of the variant test 5 data
		ImGui::Checkbox("Allow enemies to wear dancer outfits", &g_want.bordello_dancers);
		if (d3_dancers_in_data())
			snprintf(buf, sizeof(buf), "The Bordello data in use has the NightClub dancer outfits (Dancer_1 .. _3). %s Applies to enemies spawned from now "
				"on. Outfit picks with the dancers held back: %ld.", g_have.bordello_dancers ? "They are handed out like the other outfits." :
				"Held back: no enemy gets one.", (long)g_hk_gm_hidden);
		else
			snprintf(buf, sizeof(buf), "%s", "Needs Bordello data with dancer outfits (variant test 5; its manifest lists dancer_members); the data in use has none.");
		text_color(kGrey, buf);
		ImGui::Checkbox("Allow variants Dominatrix_11 .. _20", &g_want.bordello_variants);
		snprintf(buf, sizeof(buf), "For Bordello data with the outfit variants 11 .. 20 (variant tests 4 and 6). %s Applies to enemies spawned from now on. "
			"Variants seen in one outfit list: %ld; picks with them held back: %ld.", g_have.bordello_variants ? "They are handed out like the other outfits." :
			"Held back: enemies get Dominatrix_1 .. _10 only.", (long)g_hk_gm_var_seen, (long)g_hk_gm_var_hidden);
		text_color(kGrey, buf);
		if (ImGui::Button("Skin check", ImVec2(0, 0)))
			push_action(Action::skin_check);
		ImGui::SameLine(0.0f, -1.0f);
		text("(read only: writes every dominatrix's head, outfit and body skin sheets to the log)");
		snprintf(buf, sizeof(buf), "Last skin check: %s", g_skin_msg);
		ImGui::TextWrapped("%s", buf);
		ImGui::TextWrapped("%s", "Repair dark bodies: not offered. The game draws each body part with its own copy of the skin sheet, made when "
			"the character's render objects are built, so changing the sheet table alone would not change what is drawn (see README).");
		snprintf(buf, sizeof(buf), "Last Bordello load: %s", g_bordello_last_path);
		ImGui::TextWrapped("%s", buf);
		snprintf(buf, sizeof(buf), "Dominatrix_3 files: %s", g_feat_d3_ok ? g_d3_msg : "unavailable: the game code at 0x440E45 / 0x43F9A1 is not as expected (see log)");
		if (g_feat_d3_ok && !g_d3_site_bad && !g_d3_sha_bad)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
		if (g_d3_valid && g_d3_defect)
			wrap_color(kYellow, kD3DefectLine);
		if (g_feat_d3_ok && (g_d3_want ? 1 : 0) != InterlockedCompareExchange(&g_d3_armed, 0, 0))
			wrap_color(kYellow, g_d3_want ? "Dominatrix_3: applies after you return to the main menu (Bordello loads use game.naz until then; switching "
				"inside a level can hang the load)." : "Dominatrix_3: off after you return to the main menu (Bordello loads keep the add-on's files until then).");
		if (g_d3_installed)
		{
			snprintf(buf, sizeof(buf), "Bordello header opens: %ld from the Dominatrix_3 file, %ld from game.naz; stream opens: %ld / %ld",
				g_cnt_h_d3, g_cnt_h_orig, g_cnt_s_d3, g_cnt_s_orig);
			ImGui::TextWrapped("%s", buf);
		}
		if (g_d3_valid)
		{
			if (ImGui::Button("Verify Dominatrix_3 files (SHA-256)", ImVec2(0, 0)))
				push_action(Action::d3_verify);
			const LONG v = g_d3_verify_state;
			if (v == 1)
				text("Checking...");
			else if (v >= 2)
				ImGui::TextWrapped("%s", g_d3_verify_msg);
		}
		char line2[256];
		EnterCriticalSection(&g_bordello_lock);
		snprintf(buf, sizeof(buf), "Enemies file: %s", g_bordello_last_enemies);
		snprintf(line2, sizeof(line2), "Sound file: %s", g_bordello_last_sound);
		LeaveCriticalSection(&g_bordello_lock);
		ImGui::TextWrapped("%s", buf);
		ImGui::TextWrapped("%s", line2);
		snprintf(buf, sizeof(buf), "Eyelashes: %s. Restored this session: table A %ld, table B %ld (no match %ld). Expected per load: Bordello 4, Nightclub 1.",
			g_feat_lash_ok ? g_lash_msg : "unavailable (see log)", g_lash_hits_a, g_lash_hits_b, g_lash_nomatch);
		if (g_feat_lash_ok)
			ImGui::TextWrapped("%s", buf);
		else
			wrap_color(kYellow, buf);
		ImGui::Checkbox("Soft eyelash edges (draw the lash sheet blended, like Twilight Lady's)", &g_want.lash_soft);
		snprintf(buf, sizeof(buf), "Soft eyelash edges: %s", g_ls_msg);
		if (g_ls_refused)
			wrap_color(kYellow, buf);
		else
			ImGui::TextWrapped("%s", buf);
	}
	if (ImGui::CollapsingHeader("Hotkeys", 0))
		draw_hotkeys(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Settings file", 0))
		draw_settings_file(buf, sizeof(buf));
	if (ImGui::CollapsingHeader("ReShade compatibility", 0)) // 0.2.0-preview6 misc group
		draw_reshade_compat(rt, buf, sizeof(buf));
	if (ImGui::CollapsingHeader("Profile: backups and save editor", 0))
		draw_profile(buf, sizeof(buf));
	// 0.2.0-preview6: read-only data probes for the next test session (one box per probe, all off, not saved). Each feature group
	// adds its rows here; the files go to watchmen_menu_reports\probes and "Send logs" copies them (probes.h).
	if (ImGui::CollapsingHeader("Probes (read-only, for the next test session)", 0))
	{
		ImGui::TextWrapped("%s", "Each probe only reads game memory and writes one file to watchmen_menu_reports\\probes next to the add-on; it stops by itself. "
			"'Send logs' copies this session's probe files into the report.");
		draw_probes_cam(buf, sizeof(buf));
		draw_probes_ov(buf, sizeof(buf)); // 0.2.0-preview6 overlays group
		draw_probes_pg(buf, sizeof(buf)); // 0.2.0-preview6 physics group
		draw_probes_ai(buf, sizeof(buf)); // 0.2.0-preview6 ai_heroes group
		draw_probes_misc(buf, sizeof(buf)); // 0.2.0-preview6 misc group
	}
	if (ImGui::CollapsingHeader("Engine log (experimental)", 0)) // 0.2.0-preview6 overlays group
		draw_engine_log(buf, sizeof(buf));

	if (ImGui::CollapsingHeader("Log", ImGuiTreeNodeFlags_DefaultOpen))
	{
		ImGui::Checkbox("Write a status line every second", &g_want.logger);
		if (ImGui::Button("Write one status line now", ImVec2(0, 0)))
			push_action(Action::log_status_now);
		ImGui::SameLine(0.0f, -1.0f);
		draw_report(false, buf, sizeof(buf)); // 0.2.0-preview3 (the result shows at the top of the window)
		ImGui::SameLine(0.0f, -1.0f);
		if (ImGui::Button("Switch everything off", ImVec2(0, 0)))
			push_action(Action::undo_all);
		snprintf(buf, sizeof(buf), "Log file: %s", g_log_path_utf8[0] ? g_log_path_utf8 : "(could not open)");
		ImGui::TextWrapped("%s", buf);
	}
	draw_world(2); // 0.2.0-preview6 overlays group: the world overlays while this window is open (background draw list)
}

void draw_settings(reshade::api::effect_runtime *)
{
	ImGui::TextWrapped("%s", g_build_ok ? "Open the 'Watchmen' tab or window of this overlay (where it appears depends on ReShade's window layout)." : g_build_msg);
}
