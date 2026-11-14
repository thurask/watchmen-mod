// ai_ui.cpp - Watchmen Menu: ai_heroes group, overlay side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the
// split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "ai_ui.h"
#include "level.h"
#include "overlay.h"
#include "settings.h"

// [until 0.2.0-preview7 the header src/ai_ui.h, now part of ai_ui.cpp; review finding MIN-7]
// ai_ui.h - Watchmen Menu 0.2.0-preview6, ai_heroes group, overlay side: the "AI and heroes" section, the extra lines of the
// "Session stats" section and the ai_ rows of the "Probes" section. Was included by watchmen_menu.cpp right before draw_overlay (it uses
// text / text_color / wrap_color / full_button / confirm_modal / binding_name). Only bool / float / void ImGui entries. Buttons and
// hotkeys only set request flags; 'present' acts.

static void ai_msg(const char *m, int level)
{
	if (!m[0])
		return;
	if (level)
		wrap_color(kYellow, m);
	else
		ImGui::TextWrapped("%s", m);
}
static void ai_hk_line(int hk, char *buf, size_t bn)
{
	char k[48];
	binding_name(g_hk[hk], k, sizeof(k));
	ImGui::SameLine(0.0f, -1.0f);
	snprintf(buf, bn, "(hotkey %s)", k[0] ? k : "not bound");
	text_color(kGrey, buf);
}

void draw_ai(const Status &s, char *buf, size_t bn)
{
	if (!g_eng_hook && strstr(g_tp_feat_msg, "another mod"))
	{
		snprintf(buf, bn, "Unavailable: %s.", g_tp_feat_msg);
		wrap_color(kYellow, buf);
	}

	// ---- practice (experimental)
	ImGui::SeparatorText("Practice mode (experimental)");
	ImGui::Checkbox("Practice mode: enemies stand still and take hits (experimental)", &g_want.ai_practice);
	ai_hk_line(HK_PRACTICE, buf, bn);
	text_color(kGrey, "Enemies near you stop thinking: they don't walk, attack, block, dodge or counter, but they still react to hits, fall down and get up. "
		"Uses the game's own AI pause. Bosses are left alone. Enemies that a level script is moving are skipped until the script ends. Not in the Tutorial.");
	ImGui::Checkbox("Keep dummies at full health##ai", &g_want.ai_pr_full);
	ImGui::Checkbox("Dummies can't be knocked out (falls out of the level still kill)##ai", &g_want.ai_pr_noko);
	if (g_have.ai_practice || g_ai_trn_view)
	{
		snprintf(buf, bn, "Practice: %d enemies paused, %d skipped (script), react refused %ld, attack starts refused %ld.", g_ai_trn_view, g_ai_skip_script_view,
			(long)g_hk_ai_react, (long)g_hk_ai_atk);
		text(buf);
	}
	if (g_ai_react_tried && !g_ai_react_hook)
	{
		snprintf(buf, bn, "React gate: %s (dummies may block, dodge and counter).", g_ai_react_msg);
		wrap_color(kYellow, buf);
	}
	ai_msg(g_ai_pr_msg, g_ai_pr_level);

	// ---- dance (experimental)
	ImGui::SeparatorText("Make enemies dance (experimental)");
	ImGui::Checkbox("Allow dance / taunt commands (experimental)", &g_want.ai_dance_allow);
	ImGui::BeginDisabled(!g_want.ai_dance_allow);
	if (ImGui::BeginCombo("Move##aidance", ai::move_label(g_want.ai_dance_move), 0))
	{
		for (int i = 0; i < ai::kMoveCount; ++i)
		{
			snprintf(buf, bn, "%s##aimv%d", ai::kMoves[i].label, i);
			if (ImGui::Selectable(buf, g_want.ai_dance_move == ai::kMoves[i].id, 0, ImVec2(0, 0)))
				g_want.ai_dance_move = ai::kMoves[i].id;
		}
		ImGui::EndCombo();
	}
	ImGui::SliderFloat("Radius (m)##aidance", &g_want.ai_dance_radius, rng::ai_dance_radius.lo, rng::ai_dance_radius.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp);
	if (ImGui::Button("Dance!##ai", ImVec2(0, 0)))
		InterlockedExchange(&g_ai_btn_dance, 1);
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Stop dancing##ai", ImVec2(0, 0)))
		InterlockedExchange(&g_ai_btn_dance_stop, 1);
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Taunt (your hero)##ai", ImVec2(0, 0)))
		InterlockedExchange(&g_ai_btn_taunt, 1);
	ImGui::EndDisabled();
	text_color(kGrey, "Dancers are paused like practice dummies and play the move again whenever it ends; with a Random choice each enemy "
		"takes a new move instead. The Twilight taunts exist only for the Bordello's dominatrices and Twilight Lady; other enemies beckon instead.");
	text_color(kGrey, g_ai_dances_view ? "Cage dances: available (the Bordello data in use has them; Mixed includes them for dominatrices)." :
		"Cage dances: not in this level's data (they need the variant test 5 data in Bordello); chosen, they beckon instead.");
	text_color(kGrey, g_ai_fidgets_view ? "Idle / fidget moves: available (26 dominatrix idles, fidgets and gestures in the Bordello data in use)." :
		"Idle / fidget moves: not in this level's data (variant test 5 Bordello data); the random idle choice uses the fighting stance instead.");
	if (g_ai_dance_on)
	{
		snprintf(buf, bn, "Dancing: %d enemies, move %s.", g_ai_dancers_view, ai::move_label(g_have.ai_dance_move));
		text(buf);
	}
	ai_msg(g_ai_dance_msg, g_ai_dance_level);

	// ---- clear room (experimental) and reset fight (build_now)
	ImGui::SeparatorText("Clear the room (experimental)");
	ImGui::Checkbox("Allow clearing the room (experimental)", &g_want.ai_clear_allow);
	ImGui::BeginDisabled(!g_want.ai_clear_allow || !g_ai_feat_kill);
	ImGui::SliderFloat("Radius (m)##aiclear", &g_want.ai_clear_radius, rng::ai_clear_radius.lo, rng::ai_clear_radius.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp);
	ImGui::Checkbox("Whole level (every active enemy)##ai", &g_want.ai_clear_whole);
	if (ImGui::Button("Knock out enemies near me##ai", ImVec2(0, 0)))
		ImGui::OpenPopup("Knock out enemies?", 0);
	ai_hk_line(HK_CLEAR_ROOM, buf, bn);
	ImGui::EndDisabled();
	snprintf(buf, bn, "Knock out every non-boss enemy %s with the game's own kill? Level scripts and the encounter's 'all dead' actions run as for any "
		"kill. Enemies the level keeps alive and protected enemies are left alone.", g_want.ai_clear_whole ? "of the level" : "near you");
	if (confirm_modal("Knock out enemies?", buf, "Knock out"))
		InterlockedExchange(&g_ai_btn_clear, 1);
	if (!g_ai_feat_kill)
	{
		snprintf(buf, bn, "Unavailable: %s.", g_ai_kill_msg);
		wrap_color(kYellow, buf);
	}
	ai_msg(g_ai_clear_msg, g_ai_clear_level);
	if (ImGui::Button("Reset fight (reload the last checkpoint)##ai", ImVec2(0, 0)))
		ImGui::OpenPopup("Reset the fight?", 0);
	snprintf(buf, bn, "Reload the level at checkpoint %d? The game has no way to bring an encounter back, so the fight restarts from the last checkpoint. "
		"Unsaved progress since then is lost.", s.last_checkpoint);
	if (confirm_modal("Reset the fight?", buf, "Reload"))
		InterlockedExchange(&g_ai_btn_reset_fight, 1);

	// ---- hero speed (build_now)
	ImGui::SeparatorText("Hero speed");
	ImGui::Checkbox("Change hero speed (not game speed)##ai", &g_want.ai_speed_on);
	ai_hk_line(HK_HERO_SPEED, buf, bn);
	ImGui::SliderFloat("Hero speed##ai", &g_want.ai_speed, rng::ai_speed.lo, rng::ai_speed.hi, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
	static const float presets[4] = { 0.75f, 1.0f, 1.25f, 1.5f };
	static const char *const plabels[4] = { "0.75x##aisp", "1x##aisp", "1.25x##aisp", "1.5x##aisp" };
	for (int i = 0; i < 4; ++i)
	{
		if (i)
			ImGui::SameLine(0.0f, -1.0f);
		if (ImGui::Button(plabels[i], ImVec2(0, 0)))
			g_want.ai_speed = presets[i];
	}
	ImGui::Checkbox("Also the AI partner##aisp", &g_want.ai_speed_partner);
	text_color(kGrey, "Your hero's animations and running speed only (the game's own per-character speed; the fast thugs use 1.2). Enemies and the "
		"game clock are unchanged. Combos and counters get faster too. Running speed is limited by the game to about 7 m/s per direction.");
	if (g_have.ai_speed_on && g_ai_speed_msg[0])
		text(g_ai_speed_msg);

	// ---- swap heroes (experimental)
	ImGui::SeparatorText("Swap heroes (experimental)");
	ImGui::Checkbox("Allow swapping heroes (experimental)", &g_want.ai_swap_allow);
	{
		const int hi = active_hero_index(s);
		const int32_t other = hi >= 0 ? s.hero[1 - hi].type : -1;
		snprintf(buf, bn, "Play as %s##ai", other == 1 ? "Nite Owl" : other == 0 ? "Rorschach" : "the other hero");
	}
	ImGui::BeginDisabled(!g_want.ai_swap_allow || g_ai_swap_busy);
	if (ImGui::Button(buf, ImVec2(0, 0)))
		InterlockedExchange(&g_ai_btn_swap, 1);
	ai_hk_line(HK_SWAP, buf, bn);
	ImGui::EndDisabled();
	text_color(kGrey, "Single player only. You take over your partner with the game's own player binding; the hero you leave becomes the AI partner. "
		"The game mode stays, so saves and the 'player died' restart stay your original hero's: both heroes are invulnerable while swapped. "
		"A level reload or checkpoint restart binds the original hero again.");
	ai_msg(g_ai_swap_msg, g_ai_swap_level);

	// ---- weapons (experimental)
	ImGui::SeparatorText("Weapons (experimental)");
	ImGui::Checkbox("Allow hero weapons (experimental)", &g_want.ai_weapon_allow);
	ImGui::BeginDisabled(!g_want.ai_weapon_allow);
	if (ImGui::Button("Take the nearest enemy's weapon##ai", ImVec2(0, 0)))
		InterlockedExchange(&g_ai_btn_take, 1);
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Drop my weapon##ai", ImVec2(0, 0)))
		InterlockedExchange(&g_ai_btn_drop, 1);
	ImGui::Checkbox("My weapon never breaks##ai", &g_want.ai_weapon_keep);
	// 0.2.0-preview26 (TODO 1r): a new weapon of a kind this level has
	if (g_ai_wcat_n > 0)
	{
		const int sel = g_ai_wsel >= 0 && g_ai_wsel < g_ai_wcat_n ? g_ai_wsel : 0;
		if (ImGui::BeginCombo("Weapon##aiwcat", g_ai_wcat_label[sel], 0))
		{
			for (int i = 0; i < g_ai_wcat_n; ++i)
			{
				char id[96];
				snprintf(id, sizeof(id), "%s##aiwc%d", g_ai_wcat_label[i], i);
				if (ImGui::Selectable(id, i == sel, 0, ImVec2(0, 0)))
					g_ai_wsel = i;
			}
			ImGui::EndCombo();
		}
		if (ImGui::Button("Spawn it in my hands##ai", ImVec2(0, 0)))
			InterlockedExchange(&g_ai_btn_spawn, 1);
	}
	else
		text_color(kGrey, "Spawn a weapon: no living enemy here carries one (the list shows the weapons this level's enemies can be given).");
	text_color(kGrey, "Spawn: the game gives the nearest enemy that carries that kind a new copy, as it arms enemies, and Rorschach takes it at once.");
	ImGui::EndDisabled();
	text_color(kGrey, "Rorschach only, with the game's own disarm steps: the nearest armed enemy within 4 m drops the weapon and Rorschach picks it up. "
		"Nite Owl has no weapon moves in this game.");
	for (int i = 0; i < ai::kWeaponLineCount; ++i)
		if (ai::kWeapons[i].scene_id == s.scene_id)
		{
			snprintf(buf, bn, "This level: %s - %s", ai::kWeapons[i].carriers, ai::kWeapons[i].weapons);
			text_color(kGrey, buf);
		}
	ai_msg(g_ai_weapon_msg, g_ai_weapon_level);

	// ---- camera scenes (experimental)
	ImGui::SeparatorText("Camera scenes (experimental)");
	ImGui::Checkbox("Let me skip every camera scene (experimental)", &g_want.ai_skip_tours);
	{
		const ai::TourCount *tc = ai::tours_of(s.scene_id);
		if (tc)
			snprintf(buf, bn, "Scenes the game marks unskippable can be skipped with the game's own skip button. A skipped scene still unlocks you and runs its "
				"end action. This level: %d of %d camera scenes that hold you are unskippable.", tc->unskippable, tc->tours);
		else
			snprintf(buf, bn, "%s", "Scenes the game marks unskippable can be skipped with the game's own skip button. A skipped scene still unlocks you and runs "
				"its end action. Movies are not changed (they only wait for the next level to load).");
		text_color(kGrey, buf);
	}
	if (g_have.ai_skip_tours && g_ai_tour_now[0])
	{
		snprintf(buf, bn, "Scene: %s (unskippable, now skippable)", g_ai_tour_now);
		text(buf);
	}

	// ---- the animation classes of this level (data)
	ImGui::SeparatorText("Animation classes (level data)");
	{
		const ai::LevelInfo *lv = ai::level_info(s.scene_id);
		if (!lv)
			text_color(kGrey, "Shown in the Part 2 levels (Nightclub, Streets of Riot, Bordello, Tutorial, versus).");
		else
			for (int i = 0; i < lv->n; ++i)
			{
				const ai::LevelChar &c = lv->chars[i];
				if (!c.placed)
					continue;
				const ai::ClassInfo *ci = ai::class_info(c.class_id);
				snprintf(buf, bn, "%s x%d: %s, class %d %s (%d states: %s)%s", c.type, c.placed, c.visual, (int)c.class_id, ci ? ci->name : "?", ci ? ci->states : 0,
					ci ? ci->skeletons : "", c.speed != 1.0f ? ", own speed 1.2" : "");
				text_color(kGrey, buf);
			}
	}
}

// the extra lines of the "Session stats" section
void draw_stats_ai(char *buf, size_t bn)
{
	ImGui::Checkbox("Also count finishers, stomps, throws and named combos (experimental; 3 code hooks)", &g_want.ai_stats_extra);
	if (g_ai_sinks_tried && !g_ai_sinks)
	{
		snprintf(buf, bn, "Finisher / combo counts %s.", g_ai_sinks_msg);
		wrap_color(kYellow, buf);
	}
	if (g_ai_sinks && g_have.ai_stats_extra)
	{
		snprintf(buf, bn, "Finishers: %ld  Stomps: %ld  Throws: %ld  Combos: %ld  Best chain: %ld hits", (long)g_st_finishers, (long)g_st_stomps, (long)g_st_throws,
			(long)g_st_combos, (long)g_ai_chain_best);
		text(buf);
		snprintf(buf, bn, "Partner: finishers %ld  throws %ld  combos %ld", (long)g_st_partner_fin, (long)g_st_partner_throws, (long)g_st_partner_combos);
		text(buf);
	}
	else
	{
		snprintf(buf, bn, "Best chain: %ld hits (hits on enemies within 3 s of game time of each other)", (long)g_ai_chain_best);
		text(buf);
	}
	text_color(kGrey, "Counter attacks are not counted yet: the game never sends its own counter message (probe ai_hits collects the data).");
}

void draw_probes_ai(char *buf, size_t bn)
{
	for (int i = 0; i < AIP_COUNT; ++i)
	{
		if (kAipButton[i])
		{
			snprintf(buf, bn, "%s##aiprobe%d", kAipLabel[i], i);
			if (ImGui::Button(buf, ImVec2(0, 0)))
				g_aip_want[i] = true;
		}
		else
		{
			snprintf(buf, bn, "%s##aiprobe%d", kAipLabel[i], i);
			ImGui::Checkbox(buf, &g_aip_want[i]);
		}
		if (g_aip_run[i])
		{
			snprintf(buf, bn, "    running: %d line(s) in %s", g_aip_file[i].lines, g_aip_file[i].path8);
			text_color(kGrey, buf);
		}
		else if (g_aip_file[i].last8[0])
		{
			snprintf(buf, bn, "    last file: %s", g_aip_file[i].last8);
			text_color(kGrey, buf);
		}
	}
}
