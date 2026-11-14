// cam_ui.cpp - Watchmen Menu: camera group, overlay side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the
// split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "cam_ui.h"
#include "cam_game.h"
#include "overlay.h"
#include "settings.h"

// [until 0.2.0-preview7 the header src/cam_ui.h, now part of cam_ui.cpp; review finding MIN-7]
// cam_ui.h - Watchmen Menu 0.2.0-preview6, camera group, overlay side: the "Camera" section and the camera rows of the
// "Probes (read-only, for the next test session)" section. Was included by watchmen_menu.cpp right before draw_overlay (it uses
// the ImGui helpers text / text_color / wrap_color / presets defined above it). Only bool / float / void ImGui entries.

void draw_camera(const Status &s, char *buf, size_t bn)
{
	char hk[48];
	if (!g_cam_feat_ok)
	{
		snprintf(buf, bn, "Camera features: %s. Photo mode, first person and the field-of-view slider are unavailable; the other camera options "
			"work (plain writes).", g_cam_feat_msg);
		wrap_color(kYellow, buf);
	}
	if (!g_eng_hook && strstr(g_tp_feat_msg, "another mod"))
	{
		snprintf(buf, bn, "Photo mode, first person and the field-of-view slider: unavailable: %s.", g_tp_feat_msg);
		wrap_color(kYellow, buf);
	}
	// ---- gameplay camera
	ImGui::SeparatorText("Gameplay camera");
	ImGui::BeginDisabled(!g_cam_feat_ok && !g_want.fov_on);
	ImGui::Checkbox("Gameplay camera field of view", &g_want.fov_on);
	ImGui::EndDisabled();
	if (g_want.fov_on)
	{
		ImGui::SliderFloat("Field of view##camfov", &g_want.fov_mul, rng::fov_mul.lo, rng::fov_mul.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
		static const float kFov[] = { 0.8f, 1.0f, 1.2f, 1.3f, 1.5f };
		presets("camfov", &g_want.fov_mul, kFov, 5);
		ImGui::Checkbox("also during finisher shots", &g_want.fov_cuts);
		snprintf(buf, bn, "The game's own field of view times x%.2f, written after the game's update (nothing saved, nothing patched). Writes so far %ld.",
			g_want.fov_mul, (long)g_cam_fov_writes);
		text_color(kGrey, buf);
	}
	ImGui::Checkbox("No camera shake", &g_want.shake_off);
	ImGui::Checkbox("No hit recoil (tilt and zoom kick)", &g_want.recoil_off);
	ImGui::Checkbox("No low-health camera roll", &g_want.roll_off);
	if (g_want.shake_off || g_want.recoil_off || g_want.roll_off)
	{
		snprintf(buf, bn, "Camera effects switched off so far: shake %ld, recoil %ld, low-health roll %ld.", g_shake_cleared, g_recoil_cleared, g_roll_cleared);
		text_color(kGrey, buf);
	}
	ImGui::Checkbox("Gameplay camera distance (experimental)", &g_want.dist_on);
	if (g_want.dist_on)
	{
		ImGui::SliderFloat("Camera distance##camdist", &g_want.dist_mul, rng::dist_mul.lo, rng::dist_mul.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::TextWrapped("%s", "Mouse play uses this always; with a pad, fights use the game's own distance until the next update of the add-on.");
		snprintf(buf, bn, "Database entries scaled: %d on %d camera(s).", g_dist_n, g_dist_cams);
		text_color(kGrey, buf);
	}
	const bool coop = s.game_mode == game::kGameModeCoop;
	ImGui::BeginDisabled(coop && !g_want.cuts_off);
	ImGui::Checkbox("No finisher / counter camera shots (experimental)", &g_want.cuts_off);
	ImGui::EndDisabled();
	if (coop)
		text_color(kGrey, "(co-op: the punish-cam locks players; not touched)");
	if (g_want.cuts_off)
	{
		ImGui::TextWrapped("%s", "The fight plays in the normal camera; the finisher slow motion goes with the shots.");
		snprintf(buf, bn, "Flag held on %d camera(s); shots that started anyway: %ld.", g_cut_held, (long)g_cut_seen_active);
		if (g_cut_seen_active)
			wrap_color(kYellow, buf);
		else
			text_color(kGrey, buf);
	}

	// ---- photo mode
	ImGui::SeparatorText("Photo mode (experimental)");
	ImGui::Checkbox("Allow photo mode (experimental)", &g_want.photo_allow);
	const bool pon = g_photo_st != CamSt::off;
	ImGui::BeginDisabled(!g_want.photo_allow || !g_cam_feat_ok);
	if (ImGui::Button(pon ? "Photo mode: stop" : "Photo mode: start", ImVec2(0, 0)))
		InterlockedExchange(&g_cam_btn_photo, 1);
	ImGui::EndDisabled();
	binding_name(g_hk[HK_PHOTO], hk, sizeof(hk));
	ImGui::SameLine(0.0f, -1.0f);
	snprintf(buf, bn, "(hotkey %s)", hk[0] ? hk : "not bound");
	text_color(kGrey, buf);
	if (g_photo_msg[0])
	{
		if (g_photo_msg_level)
			wrap_color(kYellow, g_photo_msg);
		else
			ImGui::TextWrapped("%s", g_photo_msg);
	}
	if (g_want.photo_allow)
	{
		ImGui::Checkbox("Hide the HUD (and tutorial pop-ups)##photo", &g_want.photo_hide_hud);
		ImGui::Checkbox("Hide subtitles##photo", &g_want.photo_hide_subs);
		ImGui::Checkbox("Hide the player character##photo", &g_want.photo_hide_player);
		ImGui::Checkbox("Hide the partner##photo", &g_want.photo_hide_partner);
		ImGui::Checkbox("Freeze the game while in photo mode##photo", &g_want.photo_freeze);
		ImGui::SliderFloat("Move speed (m/s)##photo", &g_want.photo_speed, rng::photo_speed.lo, rng::photo_speed.hi, "%.1f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Mouse look (mrad per pixel)##photo", &g_want.photo_mouse, rng::photo_mouse.lo, rng::photo_mouse.hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		snprintf(buf, bn, "Mouse: %s.", cam_mouse_source());
		text_color(kGrey, buf);
		ImGui::SliderFloat("Stick look (rad/s)##photo", &g_want.photo_stick, rng::photo_stick.lo, rng::photo_stick.hi, "%.1f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::Checkbox("Invert vertical look##photo", &g_want.photo_invert_y);
		text_color(kGrey, "Keys:");
		text_color(kGrey, "  WASD move, Space / C up / down, mouse look");
		text_color(kGrey, "  Shift fast, Alt slow, Q / E roll, + / - field of view");
		text_color(kGrey, "  R reset roll and field of view, Backspace back to the start");
		text_color(kGrey, "Pad:");
		text_color(kGrey, "  left stick move, right stick look, LT / RT down / up, LB / RB roll");
		text_color(kGrey, "  A fast, X slow, D-pad up / down field of view");
		text_color(kGrey, "  Y reset roll and field of view, Back back to the start");
		text_color(kGrey, "Single player. The HUD / subtitle / lock changes use the game's own switches and are undone when photo mode ends.");
	}

	// ---- first person
	ImGui::SeparatorText("First person (experimental)");
	ImGui::Checkbox("Allow first person (experimental)", &g_want.fp_allow);
	const bool fon = g_fp_st != CamSt::off;
	ImGui::BeginDisabled(!g_want.fp_allow || !g_cam_feat_ok);
	if (ImGui::Button(fon ? "First person: off" : "First person: on", ImVec2(0, 0)))
		InterlockedExchange(&g_cam_btn_fp, 1);
	ImGui::EndDisabled();
	binding_name(g_hk[HK_FP], hk, sizeof(hk));
	ImGui::SameLine(0.0f, -1.0f);
	snprintf(buf, bn, "(hotkey %s)", hk[0] ? hk : "not bound");
	text_color(kGrey, buf);
	if (g_fp_msg[0])
	{
		if (g_fp_msg_level)
			wrap_color(kYellow, g_fp_msg);
		else
			ImGui::TextWrapped("%s", g_fp_msg);
	}
	if (fon && g_fp_handed_logged)
	{
		snprintf(buf, bn, "The game has the camera now (%s); first person comes back by itself.", g_fp_handed_logged);
		text_color(kGrey, buf);
	}
	if (g_want.fp_allow)
	{
		// 0.2.0-preview19: one mode, follow the game camera (the mouse turns as in the game, you walk where you look)
		{
			text_color(kGrey, "Left / right and up / down: Mouse look below, read straight from the mouse; the game's hidden camera is turned to match, so WASD goes where you look. (If the mouse cannot be read directly, left / right is the game's own camera turn.)");
			snprintf(buf, bn, "In fights and scenes without the exploration camera the view follows the hero's facing (%ld frames so far).", (long)g_cam_fp_game_miss);
			text_color(kGrey, buf);
		}
		ImGui::SliderFloat("Field of view (degrees)##fp", &g_want.fp_fov, rng::fp_fov.lo, rng::fp_fov.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Eye height above the head bone (m)##fp", &g_want.fp_up, rng::fp_up.lo, rng::fp_up.hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Eye forward (m)##fp", &g_want.fp_fwd, rng::fp_fwd.lo, rng::fp_fwd.hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Near clip (m)##fp", &g_want.fp_near, rng::fp_near.lo, rng::fp_near.hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::Checkbox("Hide own head##fp", &g_want.fp_hide_head);
		ImGui::SliderFloat("Smoothing##fp", &g_want.fp_smooth, rng::fp_smooth.lo, rng::fp_smooth.hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Mouse look (mrad per pixel)##fp", &g_want.fp_mouse, rng::fp_mouse.lo, rng::fp_mouse.hi, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		snprintf(buf, bn, "Mouse: %s.", cam_mouse_source());
		text_color(kGrey, buf);
		ImGui::SliderFloat("Stick look (rad/s)##fp", &g_want.fp_stick, rng::fp_stick.lo, rng::fp_stick.hi, "%.1f", ImGuiSliderFlags_AlwaysClamp);
		text_color(kGrey, "Eye = the game's own head bone of the hero (Rorschach and Nite Owl). The game takes the camera back by itself during "
			"cutscenes, finisher / counter shots, paired moves, climbs, ragdoll, the grappling hook and scripted holds.");
	}
	snprintf(buf, bn, "Camera hook: %s | writes %ld, put back %ld, other writer seen %ld, insane camera skipped %ld, head bone fallback %ld",
		g_eng_hook ? (InterlockedCompareExchange(&g_cam_live, 0, 0) ? "running" : "idle") : "not installed", (long)g_cam_writes, (long)g_cam_restores,
		(long)g_cam_foreign, (long)g_cam_insane, (long)g_cam_bone_fail);
	text_color(kGrey, buf);
}

// the camera rows of the shared "Probes" section
void draw_probes_cam(char *buf, size_t bn)
{
	for (int i = 0; i < P_COUNT; ++i)
	{
		snprintf(buf, bn, "%s##probe%d", kProbeLabel[i], i);
		ImGui::Checkbox(buf, &g_probe_want[i]);
		if (g_probe_run[i])
		{
			snprintf(buf, bn, "    running: %d line(s) in %s", g_probe_file[i].lines, g_probe_file[i].path8);
			text_color(kGrey, buf);
		}
		else if (g_probe_file[i].last8[0])
		{
			snprintf(buf, bn, "    last file: %s", g_probe_file[i].last8);
			text_color(kGrey, buf);
		}
	}
}
