// misc_ui.cpp - Watchmen Menu: misc group, overlay side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split
// of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "misc_ui.h"
#include "misc_game.h"
#include "overlay.h"

// [until 0.2.0-preview7 the header src/misc_ui.h, now part of misc_ui.cpp; review finding MIN-7]
// misc_ui.h - Watchmen Menu 0.2.0-preview6, misc group, overlay side (s20/research_misc.md): the "Sound" section, the "ReShade
// compatibility" section and the two rows of the Probes section. Was included by watchmen_menu.cpp after ai_ui.h (uses text / text_color /
// wrap_color / kYellow / kRed / kGrey and misc_game.h). Only ImGui table entries that return bool / void are used.

static const ImU32 kMsGreen = IM_COL32(120, 220, 120, 255);
static ImU32 ms_col(int level) { return level == 0 ? kMsGreen : level == 1 ? kYellow : kRed; }

void draw_sound(char *buf, size_t bn)
{
	struct Row { const char *box, *slider; bool *off; float *lvl; };
	Row rows[3] = {
		{ "Music off##snd", "Music level##snd", &g_want.snd_music_off, &g_want.snd_music_lvl },
		{ "Effects off##snd", "Effects level##snd", &g_want.snd_effects_off, &g_want.snd_effects_lvl },
		{ "Voice off##snd", "Voice level##snd", &g_want.snd_voice_off, &g_want.snd_voice_lvl },
	};
	if (!g_snd_feat_ok)
	{
		snprintf(buf, bn, "Sound toggles are disabled: code bytes differ (%s).", g_snd_feat_msg);
		wrap_color(kRed, buf);
	}
	ImGui::BeginDisabled(!g_snd_feat_ok);
	for (Row &r : rows)
	{
		ImGui::Checkbox(r.box, r.off);
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::BeginDisabled(*r.off);
		ImGui::SliderFloat(r.slider, r.lvl, rng::snd_level.lo, rng::snd_level.hi, "%.2f", 0);
		ImGui::EndDisabled();
		if (!(*r.lvl >= 0.0f))
			*r.lvl = 0.0f;
		if (*r.lvl > 1.0f)
			*r.lvl = 1.0f;
	}
	if (ImGui::Button("All game sound off##snd", ImVec2(0, 0)))
		g_want.snd_music_off = g_want.snd_effects_off = g_want.snd_voice_off = true;
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Sound back to normal##snd", ImVec2(0, 0)))
	{
		g_want.snd_music_off = g_want.snd_effects_off = g_want.snd_voice_off = false;
		g_want.snd_music_lvl = g_want.snd_effects_lvl = g_want.snd_voice_lvl = 1.0f;
	}
	ImGui::EndDisabled();
	text_color(kGrey, "Uses the game's own volume commands on top of your Options volumes; your Options and SETTINGS.kpw are not changed.");
	text_color(kGrey, "Videos keep their sound. The master volume is the game's fade channel and is left alone.");
	ImGui::TextWrapped("%s", g_snd_status);
	if (g_snd_last[0])
		wrap_color(g_snd_level ? kYellow : kGrey, g_snd_last);
	snprintf(buf, bn, "Hotkeys: Music off / on %s; game sound off / on %s (Hotkeys section).", g_hk[HK_MUSIC].vk ? "bound" : "(hotkey not bound)",
		g_hk[HK_ALL_SOUND].vk ? "bound" : "(hotkey not bound)");
	text_color(kGrey, buf);
}

// 0.2.0-preview11: mouse camera sensitivity (misc_game.cpp mouse_present)
void draw_mouse(char *buf, size_t bn)
{
	if (!g_mouse_feat_ok)
	{
		snprintf(buf, bn, "Mouse sensitivity is disabled: %s.", g_mouse_feat_msg);
		wrap_color(kRed, buf);
	}
	ImGui::BeginDisabled(!g_mouse_feat_ok);
	ImGui::Checkbox("Change mouse camera sensitivity##mouse", &g_want.mouse_on);
	// 0.2.0-preview16: one row per axis, each with its own presets (x1 = the game's speed on that axis)
	static const float kPre[6] = { 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 5.0f };
	ImGui::SliderFloat("Horizontal##mouse", &g_want.mouse_mul, rng::mouse_mul.lo, rng::mouse_mul.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp);
	for (int k = 0; k < 6; ++k)
	{
		if (k)
			ImGui::SameLine(0.0f, -1.0f);
		snprintf(buf, bn, "x%g##mouseh%d", kPre[k], k);
		if (ImGui::Button(buf, ImVec2(0, 0)))
			g_want.mouse_mul = kPre[k], g_want.mouse_on = true;
	}
	ImGui::SliderFloat("Vertical##mouse", &g_want.mouse_vmul, rng::mouse_vmul.lo, rng::mouse_vmul.hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
	for (int k = 0; k < 6; ++k)
	{
		if (k)
			ImGui::SameLine(0.0f, -1.0f);
		snprintf(buf, bn, "x%g##mousev%d", kPre[k], k);
		if (ImGui::Button(buf, ImVec2(0, 0)))
			g_want.mouse_vmul = kPre[k], g_want.mouse_on = true;
	}
	ImGui::SameLine(0.0f, -1.0f);
	ImGui::Checkbox("Invert vertical##mouse", &g_want.mouse_invert);
	ImGui::EndDisabled();
	text_color(kGrey, "Multiplies the game's own mouse camera speed for your Options setting, left / right and up / down separately; x2 on Options 10 is "
		"twice the game's fastest.");
	text_color(kGrey, "The vertical row (and Invert) uses a 5-byte code patch, put in the first time up / down differs from left / right.");
	text_color(kGrey, "Your Options setting and SETTINGS.kpw are not changed. Pads and the keyboard camera are not affected.");
	ImGui::TextWrapped("%s", g_mouse_status);
}

void draw_reshade_compat(reshade::api::effect_runtime *rt, char *buf, size_t bn)
{
	ImGui::TextWrapped("%s", "Checks ReShade with this game and writes watchmen_menu_reports\\reshade_selftest_<time>.txt next to the add-on. It only reads; "
		"the experimental boxes are off by default and are not saved.");
	const bool busy = g_st.phase == 1 || g_st.phase == 2 || g_st.phase == 3;
	const char *no = !rt ? "the ReShade runtime is not available in this window" : busy ? "a self-test is running" : nullptr;
	ImGui::BeginDisabled(no != nullptr);
	if (ImGui::Button("Run ReShade self-test", ImVec2(0, 0)) && !no)
		ms_selftest_start(rt);
	ImGui::EndDisabled();
	if (no && !(busy && rt))
	{
		snprintf(buf, bn, "    (%s)", no);
		text_color(kYellow, buf);
	}
	ImGui::BeginDisabled(busy);
	ImGui::Checkbox("Also sample the depth buffer (experimental: draws one tiny 16x16 pass for one frame)", &g_st_box_depth);
	ImGui::Checkbox("Also time techniques on the GPU (experimental)", &g_st_box_gpu);
	ImGui::Checkbox("Also save one test screenshot (writes one image into ReShade's screenshot folder)", &g_st_box_shot);
	ImGui::EndDisabled();
	ImGui::BeginDisabled(!rt || g_it.frames_left > 0);
	if (ImGui::Button("Input test: hold W for 3 seconds", ImVec2(0, 0)) && rt && g_it.frames_left <= 0)
		ms_input_test_start(rt);
	ImGui::EndDisabled();
	if (g_st_msg[0])
		wrap_color(ms_col(g_st_level), g_st_msg);
	else
		text_color(kGrey, "Self-test: not run yet.");
	if (g_st_depth_line[0])
		wrap_color(ms_col(g_st_depth_level), g_st_depth_line);
	if (g_st_sample_line[0])
		wrap_color(ms_col(g_st_sample_level), g_st_sample_line);
	if (g_st_effects_line[0])
		wrap_color(ms_col(g_st_effects_level), g_st_effects_line);
	if (g_st_shot_line[0])
		wrap_color(ms_col(g_st_shot_level), g_st_shot_line);
	snprintf(buf, bn, "Input: %s%s", g_it.verdict, g_it.frames_left > 0 ? "" : g_it.done ? "" : " (press the button and hold W while this window is open)");
	wrap_color(g_it.done ? ms_col(g_it_level) : kGrey, buf);
	if (!g_kb_sig_ok)
	{
		snprintf(buf, bn, "Game keyboard: not checked (code differs: %s)", g_kb_sig_msg);
		wrap_color(kYellow, buf);
	}
	if (g_st_summary[0] && imgui_function_table_instance() && imgui_function_table_instance()->SetClipboardText) // the entry may be missing
	{
		if (ImGui::Button("Copy summary##rstest", ImVec2(0, 0)))
		{
			ImGui::SetClipboardText(g_st_summary);
			wlog(lvl::info, "ReShade self-test: summary copied to the clipboard.");
		}
	}
}

void draw_probes_misc(char *buf, size_t bn)
{
	if (ImGui::Button("Write audio probe##m1", ImVec2(0, 0)))
		g_m1_req = true;
	if (g_m1_run)
		snprintf(buf, bn, "    running: %d line(s) in %s", g_m1_file.lines, g_m1_file.path8);
	else if (g_m1_file.last8[0])
		snprintf(buf, bn, "    Probe audio: wrote %s", g_m1_file.last8);
	else
		snprintf(buf, bn, "%s", "    (SoundCtrl factors, the sound-group tree, SettingsState and the save flag; 3 samples over 60 frames)");
	text_color(kGrey, buf);
	ImGui::Checkbox("Record depth events for 2 frames##m2", &g_m2_want);
	if (g_m2_run)
		snprintf(buf, bn, "    recording: %d event(s)", g_m2_n);
	else if (g_m2_file.last8[0])
		snprintf(buf, bn, "    Probe depth_timeline: wrote %s", g_m2_file.last8);
	else
		snprintf(buf, bn, "%s", "    (binds, clears and draws per depth buffer, in order, for 2 frames; ends by itself)");
	text_color(kGrey, buf);
}
