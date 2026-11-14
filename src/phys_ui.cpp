// phys_ui.cpp - Watchmen Menu: physics group, overlay side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the
// split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "phys_ui.h"
#include "overlay.h"
#include "settings.h"
#include "phys_game.h"

// [until 0.2.0-preview7 the header src/phys_ui.h, now part of phys_ui.cpp; review finding MIN-7]
// phys_ui.h - Watchmen Menu 0.2.0-preview6, physics group, overlay side: the "Physics: bring enemies, bodies, gun, fly" section and
// the physics rows of the "Probes" section. Was included by watchmen_menu.cpp right before draw_overlay (it uses text / text_color /
// wrap_color / binding_name). Only bool / float / void ImGui entries. Buttons and hotkeys only set request flags; 'present' acts.

static void pg_msg(const char *m, int level)
{
	if (!m[0])
		return;
	if (level)
		wrap_color(kYellow, m);
	else
		ImGui::TextWrapped("%s", m);
}
static void pg_hk_line(int hk, char *buf, size_t bn)
{
	char k[48];
	binding_name(g_hk[hk], k, sizeof(k));
	ImGui::SameLine(0.0f, -1.0f);
	snprintf(buf, bn, "(hotkey %s)", k[0] ? k : "not bound");
	text_color(kGrey, buf);
}

void draw_physics_pg(const Status &s, char *buf, size_t bn)
{
	(void)s;
	snprintf(buf, bn, "PhysX: %s.", g_px.checked ? g_px.why : "checked when a physics feature is first used");
	if (g_px.checked && (!g_px.ok || !g_px.known))
		wrap_color(kYellow, buf);
	else
		text_color(kGrey, buf);
	if (!g_eng_hook && strstr(g_tp_feat_msg, "another mod"))
	{
		snprintf(buf, bn, "Unavailable: %s.", g_tp_feat_msg);
		wrap_color(kYellow, buf);
	}

	// ---- bring enemies (build_now)
	ImGui::SeparatorText("Bring enemies");
	if (ImGui::Button("Bring enemies to me", ImVec2(0, 0)))
		InterlockedExchange(&g_pg_btn_bring, 1);
	pg_hk_line(HK_BRING_ENEMIES, buf, bn);
	ImGui::Checkbox("Only enemies already fighting", &g_want.pg_bring_fighting);
	float mx = (float)g_want.pg_bring_max;
	if (ImGui::SliderFloat("Max enemies##bring", &mx, rng::pg_bring_max.lo, rng::pg_bring_max.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp))
		g_want.pg_bring_max = (int)(mx + 0.5f);
	snprintf(buf, bn, "Standing spots known: %d (spots where you stood in the last 2 minutes; enemies are placed there with the game's own teleport). "
		"Bosses, the partner, enemies nearer than 4 m and enemies in a ragdoll / animation stay where they are.", g_pg_trail.n);
	text_color(kGrey, buf);
	pg_msg(g_pg_bring_msg, g_pg_bring_level);

	// ---- experimental
	ImGui::SeparatorText("Dead bodies (experimental)");
	ImGui::BeginDisabled(!g_pg_feat_pr && !g_want.pg_persist);
	ImGui::Checkbox("Keep dead bodies as ragdolls (experimental)", &g_want.pg_persist);
	ImGui::EndDisabled();
	text_color(kGrey, "They stay physical instead of freezing after 3 s. Costs CPU for every body near you; bodies that fall out of the level still go.");
	if (g_pr_on)
	{
		snprintf(buf, bn, "Patched: StateDead 0x6BB814 / 0x6BB81B / 0x6BB843 | ragdolls kept %d, released from LOD %ld, trigger events %ld | sweep guard %s: "
			"%ld torn-down bodies skipped", g_pg_corpses_view, (long)g_pg_lod_released, (long)g_pg_ev_sent,
			g_sweep_hook ? "on" : g_feat_sweep ? "not installed" : "not available", (long)g_hk_sweep_skipped);
		text_color(kGrey, buf);
	}
	else if (!g_pg_feat_pr)
	{
		snprintf(buf, bn, "Unavailable: %s.", g_pg_pr_msg);
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(!g_pg_feat_da && !g_want.pg_keep);
	ImGui::Checkbox("Keep dead bodies when the game tidies up an area (experimental)", &g_want.pg_keep);
	ImGui::EndDisabled();
	text_color(kGrey, g_da_on ? "Patched: 0x68F295 (bodies normally vanish when level triggers switch an area off)." :
		"Bodies normally vanish when level triggers switch an area off (Part 2 has no dead-body count limit).");
	if (!g_pg_feat_da)
	{
		snprintf(buf, bn, "Unavailable: %s.", g_pg_da_msg);
		wrap_color(kYellow, buf);
	}
	ImGui::Checkbox("Allow moving dead bodies (experimental)", &g_want.pg_bodies_allow);
	ImGui::BeginDisabled(!g_want.pg_bodies_allow);
	if (ImGui::Button("Bring bodies to me", ImVec2(0, 0)))
		InterlockedExchange(&g_pg_btn_bring_bodies, 1);
	pg_hk_line(HK_BRING_BODIES, buf, bn);
	if (ImGui::Button("Stack bodies here", ImVec2(0, 0)))
		InterlockedExchange(&g_pg_btn_stack, 1);
	pg_hk_line(HK_STACK_BODIES, buf, bn);
	ImGui::EndDisabled();
	if (g_want.pg_bodies_allow || g_want.pg_kick)
	{
		snprintf(buf, bn, "Movable bodies: %d (frozen: %d - tick 'Keep dead bodies as ragdolls' before the fight; frozen bodies cannot be moved).", g_pg_kick_movable,
			g_pg_kick_frozen);
		text_color(kGrey, buf);
	}
	pg_msg(g_pg_bodies_msg, g_pg_bodies_level);
	ImGui::Checkbox("Kick dead bodies when you walk into them (experimental)", &g_want.pg_kick);
	if (g_want.pg_kick)
	{
		ImGui::SliderFloat("Kick strength##pg", &g_want.pg_kick_strength, rng::pg_kick_strength.lo, rng::pg_kick_strength.hi, "x%.1f", ImGuiSliderFlags_AlwaysClamp);
		snprintf(buf, bn, "Kicks so far: %ld. Props are already pushed by the game itself.", (long)g_pg_kicks);
		text_color(kGrey, buf);
	}

	ImGui::SeparatorText("Physics gun (experimental)");
	ImGui::Checkbox("Physics gun (experimental)", &g_want.pg_gun);
	if (g_want.pg_gun)
	{
		if (ImGui::Button(g_pg_gun_held_view ? "Gun: drop" : "Gun: grab", ImVec2(0, 0)))
			InterlockedExchange(&g_pg_btn_grab, 1);
		pg_hk_line(HK_GUN_GRAB, buf, bn);
		if (ImGui::Button("Gun: throw", ImVec2(0, 0)))
			InterlockedExchange(&g_pg_btn_throw, 1);
		pg_hk_line(HK_GUN_THROW, buf, bn);
		ImGui::SliderFloat("Throw speed (m/s)##pg", &g_want.pg_gun_throw, rng::pg_gun_throw.lo, rng::pg_gun_throw.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp);
		// 0.2.0-preview22: turning and distance
		static const char *const kTurn[6] = { "Turn left##pg", "Turn right##pg", "Tilt up##pg", "Tilt down##pg", "Closer##pg", "Farther##pg" };
		for (int k = 0; k < 6; ++k)
		{
			if (k % 2)
				ImGui::SameLine();
			if (ImGui::Button(kTurn[k], ImVec2(0, 0)))
			{
				char wt[96];
				bool tg = false;
				pg_hk_fire(HK_GUN_TURN_L + k, wt, sizeof(wt), tg);
			}
			if (k % 2)
				pg_hk_line(HK_GUN_TURN_L + k - 1, buf, bn), pg_hk_line(HK_GUN_TURN_L + k, buf, bn);
		}
		text_color(kGrey, "Photo mode: hold the middle mouse button and move the mouse to turn the held body; Q / E roll it, W / S pull it "
			"closer / push it away. Buttons and hotkeys: 15 degrees or 0.5 m. After the first turn it keeps that orientation until you let go.");
		ImGui::Checkbox("Also living enemies on the floor##pg", &g_want.pg_gun_living);
		if (g_pg_gun_held_view)
			snprintf(buf, bn, "Holding: %s at %.1f m.", g_pg_gun_view, g_pg_gun_view_hold);
		else
			snprintf(buf, bn, "%s", "Aim with the camera at a dead body or a prop, then grab (bind the hotkeys in 'Hotkeys').");
		text_color(kGrey, buf);
		pg_msg(g_pg_gun_msg, g_pg_gun_level);
	}

	ImGui::SeparatorText("Noclip / fly (experimental)");
	ImGui::Checkbox("Allow noclip / fly (experimental)", &g_want.pg_fly_allow);
	ImGui::BeginDisabled(!g_want.pg_fly_allow);
	if (ImGui::Button(g_pg_fly_on_view ? "Noclip / fly: off" : "Noclip / fly: on", ImVec2(0, 0)))
		InterlockedExchange(&g_pg_btn_fly, 1);
	ImGui::EndDisabled();
	pg_hk_line(HK_FLY, buf, bn);
	if (g_want.pg_fly_allow)
	{
		ImGui::RadioButton("Through walls##fly", &g_want.pg_fly_mode, 0);
		ImGui::RadioButton("Fly, walls stop me##fly", &g_want.pg_fly_mode, 1);
		ImGui::SliderFloat("Fly speed (m/s)##pg", &g_want.pg_fly_speed, rng::pg_fly_speed.lo, rng::pg_fly_speed.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp);
		const KeyDef *up = key_by_vk((uint8_t)g_want.pg_fly_up), *dn = key_by_vk((uint8_t)g_want.pg_fly_down);
		snprintf(buf, bn, "Keys while flying: W A S D (camera direction), %s up, %s down, Shift x3 (change fly_up / fly_down in watchmen_menu.ini). Turning "
			"noclip off inside a wall moves you back to the last free spot. Trigger volumes do not see you while you fly through walls.",
			up ? up->name : "?", dn ? dn->name : "?");
		text_color(kGrey, buf);
		if (g_pg_fly_on_view)
		{
			snprintf(buf, bn, "Flying at (%.1f, %.1f, %.1f).", g_pg_fly_view[0], g_pg_fly_view[1], g_pg_fly_view[2]);
			text_color(kGrey, buf);
		}
	}
	pg_msg(g_pg_fly_msg, g_pg_fly_level);
	if (g_px.checked && g_px.ok && !g_px.known)
	{
		ImGui::Checkbox("Allow physics writes on an unknown PhysX build (experimental)", &g_want.pg_px_unknown);
		text_color(kGrey, "Your PhysXCore.dll is not the 2.8.1.6 build the add-on was checked against. Run the phys_layer probe and send the logs first.");
	}
	snprintf(buf, bn, "Physics hook: %s | PhysX calls %ld, refused %ld, write window closed %ld", g_eng_hook ? (InterlockedCompareExchange(&g_pg_live, 0, 0) ?
		"running" : "idle") : "not installed", (long)g_px_calls, (long)g_px_refused, (long)g_px_not_writable);
	text_color(kGrey, buf);
}

// the physics rows of the shared "Probes" section
void draw_probes_pg(char *buf, size_t bn)
{
	for (int i = 0; i < PGP_COUNT; ++i)
	{
		snprintf(buf, bn, "%s##pgprobe%d", kPgpLabel[i], i);
		ImGui::Checkbox(buf, &g_pgp_want[i]);
		if (g_pgp_run[i])
		{
			snprintf(buf, bn, "    running: %d line(s) in %s", g_pgp_file[i].lines, g_pgp_file[i].path8);
			text_color(kGrey, buf);
		}
		else if (g_pgp_file[i].last8[0])
		{
			snprintf(buf, bn, "    last file: %s", g_pgp_file[i].last8);
			text_color(kGrey, buf);
		}
	}
}
