// ov_ui.cpp - Watchmen Menu: overlays group, overlay side. 0.2.0-preview7 (review finding MIN-7): one translation unit of the
// split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "ov_ui.h"
#include "bordello.h"
#include "overlay.h"
#include "settings.h"

// [until 0.2.0-preview7 the header src/ov_ui.h, now part of ov_ui.cpp; review finding MIN-7]
// ov_ui.h - Watchmen Menu 0.2.0-preview6, overlays group, overlay side: the world drawing (background draw list), the
// "World overlays" section, the "Engine log (experimental)" section, the controls viewer (profile section) and the overlay
// rows of the "Probes" section. Was included by watchmen_menu.cpp right before draw_overlay (after cam_ui.h). Only bool / float /
// int / void / pointer / reference ImGui entries; no game memory is read here (ov_present prepares everything).

// ---------------------------------------------------------------- the world drawing (any of the three callbacks, once per ImGui frame)
static void ov_text(ImDrawList *dl, ImFont *font, float size, float x, float y, ImU32 col, const char *s)
{
	const ImU32 shadow = IM_COL32(0, 0, 0, (col >> IM_COL32_A_SHIFT) & 0xFF);
	dl->AddText(font, size, ImVec2(x + 1.0f, y + 1.0f), shadow, s, nullptr, 0.0f, nullptr);
	dl->AddText(font, size, ImVec2(x, y), col, s, nullptr, 0.0f, nullptr);
}
static ImU32 ov_alpha(ImU32 c, float a)
{
	const unsigned al = (unsigned)(((c >> IM_COL32_A_SHIFT) & 0xFF) * ov::clampf(a, 0.0f, 1.0f));
	return (c & ~IM_COL32_A_MASK) | ((ImU32)al << IM_COL32_A_SHIFT);
}

// src: 0 the "OSD" overlay, 1 the reshade_overlay event, 2 the Watchmen window
void draw_world(int src)
{
	InterlockedIncrement(&g_ov_calls[src][g_overlay_open ? 0 : 1]);
	if (!g_build_ok || !g_ov_lock_ready)
		return;
	const int fc = ImGui::GetFrameCount();
	if (fc == g_ov_last_imgui_frame)
		return;
	// 0.2.0-preview16: the world overlays draw from the Watchmen window, while the menu is open, or when their 'draw while closed' box
	// asks for it; the crosshair (photo mode + gun) draws from any path. Nothing to draw: this frame stays open for another path
	const bool items = src == 2 || g_overlay_open || InterlockedCompareExchange(&g_ov_items_closed, 0, 0) != 0;
	const bool cross = InterlockedCompareExchange(&g_ov_crosshair, 0, 0) != 0;
	if (!items && !cross)
		return;
	g_ov_last_imgui_frame = fc;
	const ImGuiIO &io = ImGui::GetIO();
	const float W = io.DisplaySize.x, H = io.DisplaySize.y;
	g_ov_disp[0] = W, g_ov_disp[1] = H;
	if (!(W > 0.0f) || !(H > 0.0f))
		return;
	// 0.2.0-preview16: the physics gun's crosshair in photo mode: a small white cross with a dark outline at the screen centre
	if (cross)
		if (ImDrawList *cl = ImGui::GetBackgroundDrawList(nullptr))
		{
			const float cx = W * 0.5f, cy = H * 0.5f, a = 9.0f, t = 1.0f;
			cl->AddRectFilled(ImVec2(cx - a - 1.0f, cy - t - 1.0f), ImVec2(cx + a + 1.0f, cy + t + 1.0f), IM_COL32(0, 0, 0, 200), 0.0f, 0);
			cl->AddRectFilled(ImVec2(cx - t - 1.0f, cy - a - 1.0f), ImVec2(cx + t + 1.0f, cy + a + 1.0f), IM_COL32(0, 0, 0, 200), 0.0f, 0);
			cl->AddRectFilled(ImVec2(cx - a, cy - t), ImVec2(cx + a, cy + t), IM_COL32(255, 255, 255, 230), 0.0f, 0);
			cl->AddRectFilled(ImVec2(cx - t, cy - a), ImVec2(cx + t, cy + a), IM_COL32(255, 255, 255, 230), 0.0f, 0);
			InterlockedIncrement(&g_ov_crosshair_frames);
		}
	// the world overlays themselves only while the menu is open or when their 'draw while closed' box is ticked
	if (!items)
		return;
	EnterCriticalSection(&g_ov_lock);
	const int n = g_ov_items_n, ns = g_ov_stats_n;
	if (n == 0 && ns == 0)
	{
		LeaveCriticalSection(&g_ov_lock);
		return;
	}
	ImDrawList *dl = ImGui::GetBackgroundDrawList(nullptr);
	if (!dl)
	{
		LeaveCriticalSection(&g_ov_lock);
		return;
	}
	InterlockedIncrement(&g_ov_drawn_frames);
	ImFont *font = ImGui::GetFont();
	const float fs = ImGui::GetFontSize() > 0.0f ? ImGui::GetFontSize() : 13.0f;
	const float cw = fs * 0.55f; // estimated character width (CalcTextSize returns ImVec2 by value: not used, see the ABI rule)
	for (int i = 0; i < n; ++i)
	{
		const OvItem &it = g_ov_items[i];
		float px[2];
		ov::ndc_to_px(it.ndc, W, H, px);
		if (it.kind == OVK_BAR)
		{
			const float bw = 60.0f * it.scale, bh = 6.0f * it.scale;
			const float x0 = px[0] - bw * 0.5f, y0 = px[1] - bh;
			dl->AddRectFilled(ImVec2(x0 - 1.0f, y0 - 1.0f), ImVec2(x0 + bw + 1.0f, y0 + bh + 1.0f), IM_COL32(0, 0, 0, 160), 0.0f, 0);
			if (it.frac > 0.0f)
				dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + bw * it.frac, y0 + bh), it.bar_col, 0.0f, 0);
			dl->AddRect(ImVec2(x0 - 1.0f, y0 - 1.0f), ImVec2(x0 + bw + 1.0f, y0 + bh + 1.0f), IM_COL32(0, 0, 0, 220), 0.0f, 0, 1.0f);
			if (it.nlines)
				ov_text(dl, font, fs, px[0] - cw * (float)strlen(it.line[0]) * 0.5f, y0 + bh + 2.0f, it.col[0], it.line[0]);
		}
		else if (it.kind == OVK_LABEL)
		{
			size_t wmax = 0;
			for (int k = 0; k < it.nlines; ++k)
				wmax = strlen(it.line[k]) > wmax ? strlen(it.line[k]) : wmax;
			const float bw = cw * (float)wmax + 8.0f, bh = fs * (float)it.nlines + 6.0f;
			const float x0 = px[0] - bw * 0.5f, y0 = px[1] - bh - 10.0f * it.scale; // above the health bar
			dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + bw, y0 + bh), IM_COL32(0, 0, 0, 140), 3.0f, 0);
			for (int k = 0; k < it.nlines; ++k)
				ov_text(dl, font, fs, x0 + 4.0f, y0 + 3.0f + fs * (float)k, it.col[k], it.line[k]);
		}
		else
		{
			const float sz = fs * 1.3f;
			ov_text(dl, font, sz, px[0] - sz * 0.55f * (float)strlen(it.line[0]) * 0.5f, px[1] - sz, ov_alpha(it.col[0], it.alpha), it.line[0]);
		}
	}
	if (ns)
	{
		size_t wmax = 0;
		for (int k = 0; k < ns; ++k)
			wmax = strlen(g_ov_stats_lines[k]) > wmax ? strlen(g_ov_stats_lines[k]) : wmax;
		dl->AddRectFilled(ImVec2(6.0f, 6.0f), ImVec2(14.0f + cw * (float)wmax, 10.0f + fs * (float)ns), IM_COL32(0, 0, 0, 150), 3.0f, 0);
		for (int k = 0; k < ns; ++k)
			ov_text(dl, font, fs, 10.0f, 8.0f + fs * (float)k, IM_COL32(230, 230, 230, 255), g_ov_stats_lines[k]);
	}
	LeaveCriticalSection(&g_ov_lock);
}
volatile LONG g_ov_crosshair_frames = 0; // 0.2.0-preview16: frames the crosshair was drawn
void draw_world_osd(reshade::api::effect_runtime *) { draw_world(0); }
void draw_world_event(reshade::api::effect_runtime *) { draw_world(1); }

static const char *ov_seen(LONG closed, LONG open)
{
	return closed > 0 ? "yes" : open > 0 ? "no (only while the menu is open so far)" : "not seen yet";
}

// ---------------------------------------------------------------- "World overlays" section
void draw_world_overlays(const Status &s, char *buf, size_t bn)
{
	(void)s;
	char hk[48];
	if (!g_ov_feat_world)
	{
		snprintf(buf, bn, "World overlays: %s. Health bars, NPC info and damage numbers are unavailable; the statistics readout and the controls viewer work.",
			g_ov_world_msg);
		wrap_color(kYellow, buf);
	}
	const bool any = g_want.ov_health || g_want.ov_damage || g_want.ov_npc;
	if (any)
	{
		if (g_ovc.ok && !g_ov_hide_why[0])
			snprintf(buf, bn, "Camera: ok (fov %.1f, aspect %.3f, %.0f x %.0f)", g_ovc.fov, g_ovc.aspect, g_ov_disp[0], g_ov_disp[1]);
		else
			snprintf(buf, bn, "Camera: hidden (%s)", g_ov_hide_why[0] ? g_ov_hide_why : g_ovc.why);
		text_color(kGrey, buf);
	}
	ImGui::Checkbox("Draw while the ReShade menu is closed (experimental)", &g_want.ov_draw_closed);
	{
		const LONG oo = g_ov_calls[0][0], oc = g_ov_calls[0][1], eo = g_ov_calls[1][0], ec = g_ov_calls[1][1];
		if (g_want.ov_draw_closed)
		{
			snprintf(buf, bn, "Drawing while the menu is closed: OSD %s, event %s", ov_seen(oc, oo), ov_seen(ec, eo));
			text_color(kGrey, buf);
			if (g_ov_registered && oc == 0 && ec == 0 && (oo > 120 || eo > 120))
				wrap_color(kYellow, "ReShade does not let add-ons draw while its menu is closed on this setup: world overlays show only while the menu is open.");
		}
		else
			text_color(kGrey, "Without it the world overlays show only while this menu is open.");
	}
	binding_name(g_hk[HK_OVERLAYS], hk, sizeof(hk));
	snprintf(buf, bn, "Hide / show every world overlay: hotkey %s%s", hk[0] ? hk : "not bound", g_ov_hidden ? " (hidden now)" : "");
	text_color(kGrey, buf);

	ImGui::SeparatorText("Health bars");
	ImGui::BeginDisabled(!g_ov_feat_world && !g_want.ov_health);
	ImGui::Checkbox("Health bars over characters", &g_want.ov_health);
	ImGui::EndDisabled();
	if (g_want.ov_health)
	{
		ImGui::Checkbox("also the heroes##ovh", &g_want.ov_health_heroes);
		ImGui::Checkbox("also your own hero##ovh", &g_want.ov_health_self);
		ImGui::Checkbox("numbers under the bar##ovh", &g_want.ov_health_numbers);
	}

	ImGui::SeparatorText("Damage numbers");
	ImGui::BeginDisabled(!g_ov_feat_world && !g_want.ov_damage);
	ImGui::Checkbox("Floating damage numbers", &g_want.ov_damage);
	ImGui::EndDisabled();
	if (g_want.ov_damage)
	{
		ImGui::Checkbox("damage the heroes take (red)##ovd", &g_want.ov_damage_heroes);
		ImGui::Checkbox("enemies hurting enemies, falls, fire (grey)##ovd", &g_want.ov_damage_others);
		if (g_dn_msg[0])
		{
			snprintf(buf, bn, "Damage numbers unavailable: %s", g_dn_msg);
			wrap_color(kYellow, buf);
		}
		else
		{
			snprintf(buf, bn, "White: your hits, light blue: the partner's, red: hits on the heroes, yellow: knockouts. Records %ld, dropped %d.",
				(long)g_dn_pushed, g_dn_dropped);
			text_color(kGrey, buf);
		}
	}

	ImGui::SeparatorText("NPC info");
	ImGui::BeginDisabled(!g_ov_feat_world && !g_want.ov_npc);
	ImGui::Checkbox("NPC info (type, variant, health, mood, AI state)", &g_want.ov_npc);
	ImGui::EndDisabled();
	if (g_want.ov_npc)
	{
		ImGui::SliderFloat("Radius (m)##ovn", &g_want.ov_npc_radius, rng::ov_npc_radius.lo, rng::ov_npc_radius.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp);
		float mx = (float)g_want.ov_npc_max;
		if (ImGui::SliderFloat("At most##ovn", &mx, rng::ov_npc_max.lo, rng::ov_npc_max.hi, "%.0f", ImGuiSliderFlags_AlwaysClamp))
			g_want.ov_npc_max = (int)(mx + 0.5f);
		ImGui::RadioButton("Compact##ovn", &g_want.ov_npc_detail, 0);
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::RadioButton("Full (behaviour, target, stun, LOD, physics, animation)##ovn", &g_want.ov_npc_detail, 1);
		ImGui::Checkbox("also the heroes##ovn", &g_want.ov_npc_heroes);
		ImGui::Checkbox("also characters the game has switched off (far away)##ovn", &g_want.ov_show_disabled);
		text_color(kGrey, "AI state = the enemy's last decision (Enemy.Evaluate runs every 0.06 - 0.16 s). The animation line shows the state id and play "
			"position; names come with the next update (probe ov_npc).");
	}
	if (g_want.ov_npc || g_want.ov_health)
	{
		snprintf(buf, bn, "Characters read this frame: %d; items drawn: %d", g_ov_nchars, g_ov_items_n);
		text_color(kGrey, buf);
	}
	if (g_want.ov_npc && ImGui::CollapsingHeader("NPC list##ovn", 0))
	{
		for (int i = 0; i < g_ov_nchars && i < 64; ++i)
		{
			const OvChar &c = g_ov_chars[i];
			const char *tn = ov::char_type_name(c.type);
			snprintf(buf, bn, "0x%08X %-16s HP %.0f/%.0f  %.1f m%s%s%s", (unsigned)c.e, tn ? tn : "?", c.health, c.maxh, c.dist, c.hero ? "  hero" : "",
				c.enabled ? "" : "  (switched off)", c.eye_ok ? "" : "  (no eye point)");
			text(buf);
		}
		if (!g_ov_nchars)
			text_color(kGrey, "(no characters read: the overlay is hidden or no level is running)");
	}

	ImGui::SeparatorText("Engine statistics");
	ImGui::BeginDisabled(!g_ov_feat_stats && !g_want.ov_engine_stats);
	ImGui::Checkbox("Engine statistics (frame time, triangles, lights, PhysX) top-left", &g_want.ov_engine_stats);
	ImGui::EndDisabled();
	if (!g_ov_feat_stats)
	{
		snprintf(buf, bn, "Engine statistics: %s", g_ov_stats_msg);
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(!g_ov_feat_gc && !g_gc_want);
	ImGui::Checkbox("Show the game's hidden statistics overlay (experimental)", &g_gc_want);
	ImGui::EndDisabled();
	if (g_gc_want)
	{
		ImGui::RadioButton("1 performance##gc", &g_gc_page_want, 1);
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::RadioButton("2 memory##gc", &g_gc_page_want, 2);
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::RadioButton("3 sound and PhysX##gc", &g_gc_page_want, 3);
		ImGui::SameLine(0.0f, -1.0f);
		ImGui::RadioButton("4 log box##gc", &g_gc_page_want, 4);
	}
	if (g_gc_want || g_gc_written)
	{
		snprintf(buf, bn, "Statistics overlay: %s (session only; unticking sets the page back to 0)", g_gc_msg);
		if (g_gc_msg_level)
			wrap_color(kYellow, buf);
		else
			text_color(kGrey, buf);
	}
}

// ---------------------------------------------------------------- "Engine log (experimental)" section
static int g_elog_chan_sel = -1;   // -1 all
static char g_elog_filter[64] = "";
static bool g_elog_pause = false;
static uint32_t g_elog_pause_total = 0;
static bool g_elog_clear_req = false, g_elog_save_req = false;

static bool ci_has(const char *hay, const char *needle)
{
	if (!needle[0])
		return true;
	for (; *hay; ++hay)
	{
		const char *a = hay, *b = needle;
		while (*a && *b && lower_c(*a) == lower_c(*b))
			++a, ++b;
		if (!*b)
			return true;
	}
	return false;
}

static void elog_save()
{
	if (!g_elog)
		return;
	probe::File f;
	char err[300] = "";
	if (!probe::open(f, g_addon_module, "engine_log", 0, "# Watchmen Menu " WM_VERSION " engine log (compiled-out debug prints re-enabled; experimental). "
		"frame / thread / repeat / channel / text", err, sizeof(err)))
	{
		wlog(lvl::warn, "Engine log: not saved (%s).", err);
		return;
	}
	EnterCriticalSection(&g_elog_lock);
	const uint32_t first = ov::log_ring_first(*g_elog), total = g_elog->total;
	static char lines[64][ov::kLogText + 80];
	for (uint32_t i = first; i < total;)
	{
		int nl = 0;
		for (; i < total && nl < 64; ++i)
		{
			const ov::LogLine &l = g_elog->line[i % ov::kLogLines];
			snprintf(lines[nl++], sizeof(lines[0]), "%7u %s%u x%u [%s] %s", l.frame, l.tid == g_elog_game_tid ? "main " : "T", l.tid == g_elog_game_tid ? 0u : l.tid,
				l.repeat, g_elog->chan[l.channel], l.text);
		}
		LeaveCriticalSection(&g_elog_lock);
		for (int k = 0; k < nl; ++k)
			probe::line(f, "%s", lines[k]);
		EnterCriticalSection(&g_elog_lock);
	}
	LeaveCriticalSection(&g_elog_lock);
	const int n = f.lines;
	probe::close(f);
	wlog(lvl::info, "Engine log: %d lines saved to %s.", n, f.last8);
}

void draw_engine_log(char *buf, size_t bn)
{
	int msgs = 0, math = 0;
	for (unsigned i = 0; i < logsites::kSiteCount; ++i)
		(logsites::kSites[i].kind == 0 ? msgs : math)++;
	ImGui::TextWrapped("%s", "Experimental: changes about a thousand call instructions in the game's code while it runs; messages come from loading threads "
		"too. Off by default; switch it off if anything misbehaves. Session only (never saved).");
	if (!g_ov_feat_log)
	{
		snprintf(buf, bn, "Engine log: %s", g_ov_log_msg);
		wrap_color(kYellow, buf);
	}
	ImGui::BeginDisabled(!g_ov_feat_log && !g_elog_want[0]);
	snprintf(buf, bn, "Capture engine messages (re-enables %d compiled-out prints; experimental)", msgs);
	ImGui::Checkbox(buf, &g_elog_want[0]);
	snprintf(buf, bn, "Also math warnings (\"Invalid Sqrt argument\", \"Division by zero\"; %d sites)", math);
	ImGui::Checkbox(buf, &g_elog_want[1]);
	ImGui::EndDisabled();
	ImGui::Checkbox("Also write engine messages to watchmen_menu.log (200 lines a minute at most)", &g_elog_mirror);
	snprintf(buf, bn, "Patched: messages %d (skipped: %d bytes differ, %d cross a cache line), math %d (skipped %d / %d). Calls %ld, dropped by the rate limit %ld, "
		"format mismatches %ld, too frequent (restored) %ld.", g_elog_patched[0], g_elog_skip_bytes[0], g_elog_skip_cross[0], g_elog_patched[1], g_elog_skip_bytes[1],
		g_elog_skip_cross[1], (long)g_elog_calls, (long)g_elog_dropped, (long)g_elog_fmt_mismatch, (long)g_elog_hot_n);
	text_color(kGrey, buf);
	if (g_elog_msg[0])
		wrap_color(kYellow, g_elog_msg);
	if (!g_elog)
	{
		text_color(kGrey, "(no engine messages yet)");
		return;
	}
	if (g_elog_clear_req)
	{
		g_elog_clear_req = false;
		EnterCriticalSection(&g_elog_lock);
		ov::log_ring_clear(*g_elog);
		g_elog_mirror_pos = 0;
		LeaveCriticalSection(&g_elog_lock);
		g_elog_chan_sel = -1;
	}
	if (g_elog_save_req)
	{
		g_elog_save_req = false;
		elog_save();
	}
	// channel combo (snapshot of the channel table)
	char names[ov::kLogChannels][32];
	uint32_t counts[ov::kLogChannels];
	EnterCriticalSection(&g_elog_lock);
	const int nch = g_elog->nchan;
	memcpy(names, g_elog->chan, sizeof(names));
	memcpy(counts, g_elog->chan_n, sizeof(counts));
	const uint32_t total = g_elog->total;
	LeaveCriticalSection(&g_elog_lock);
	if (g_elog_chan_sel >= nch)
		g_elog_chan_sel = -1;
	char prev[64];
	if (g_elog_chan_sel < 0)
		snprintf(prev, sizeof(prev), "All (%u)", total);
	else
		snprintf(prev, sizeof(prev), "%s (%u)", names[g_elog_chan_sel], counts[g_elog_chan_sel]);
	if (ImGui::BeginCombo("Channel##elog", prev, 0))
	{
		snprintf(buf, bn, "All (%u)##elogall", total);
		if (ImGui::Selectable(buf, g_elog_chan_sel < 0, 0, ImVec2(0, 0)))
			g_elog_chan_sel = -1;
		for (int i = 0; i < nch; ++i)
		{
			snprintf(buf, bn, "%s (%u)##elogch%d", names[i], counts[i], i);
			if (ImGui::Selectable(buf, g_elog_chan_sel == i, 0, ImVec2(0, 0)))
				g_elog_chan_sel = i;
		}
		ImGui::EndCombo();
	}
	ImGui::InputText("Filter##elog", g_elog_filter, sizeof(g_elog_filter), 0, nullptr, nullptr);
	if (ImGui::Button(g_elog_pause ? "Resume##elog" : "Pause##elog", ImVec2(0, 0)))
	{
		g_elog_pause = !g_elog_pause;
		g_elog_pause_total = total;
	}
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Clear##elog", ImVec2(0, 0)))
		g_elog_clear_req = true;
	ImGui::SameLine(0.0f, -1.0f);
	if (ImGui::Button("Save to probes folder##elog", ImVec2(0, 0)))
		g_elog_save_req = true;
	// the newest 300 matching lines, newest at the bottom
	if (ImGui::BeginChild("##elogview", ImVec2(0.0f, 260.0f), ImGuiChildFlags_Borders, 0))
	{
		// copy the matching lines out under the lock, draw them after it (no ImGui call while a game thread may wait for the lock)
		static uint32_t idx[300];
		static char lines[300][ov::kLogText + 48];
		int nidx = 0;
		EnterCriticalSection(&g_elog_lock);
		const uint32_t first = ov::log_ring_first(*g_elog);
		const uint32_t end = g_elog_pause && g_elog_pause_total <= g_elog->total ? g_elog_pause_total : g_elog->total;
		for (uint32_t i = end; i > first && nidx < 300;)
		{
			--i;
			const ov::LogLine &l = g_elog->line[i % ov::kLogLines];
			if ((g_elog_chan_sel < 0 || l.channel == g_elog_chan_sel) && ci_has(l.text, g_elog_filter))
				idx[nidx++] = i;
		}
		for (int k = 0; k < nidx; ++k)
		{
			const ov::LogLine &l = g_elog->line[idx[k] % ov::kLogLines];
			char *line = lines[k];
			const size_t ln = sizeof(lines[0]);
			if (l.tid != g_elog_game_tid)
				snprintf(line, ln, "%7u T%u %s", l.frame, (unsigned)(l.tid % 100000), l.text);
			else
				snprintf(line, ln, "%7u %s", l.frame, l.text);
			if (l.repeat > 1)
			{
				const size_t u = strlen(line);
				snprintf(line + u, ln - u, " (x%u)", l.repeat);
			}
		}
		LeaveCriticalSection(&g_elog_lock);
		for (int k = nidx - 1; k >= 0; --k) // newest at the bottom
			ImGui::TextUnformatted(lines[k], nullptr);
		if (!nidx)
			text_color(kGrey, "(no matching lines)");
		else if (!g_elog_pause)
			ImGui::SetScrollHereY(1.0f);
	}
	ImGui::EndChild();
	text_color(kGrey, "The game's own log settings (logchannels, ignorelogchannels, showdefaultlogs, ignorealllogs, logdumpfile in local_config.txt) only "
		"govern the two warnings the retail build still prints, so changing them gains nothing.");
}

// ---------------------------------------------------------------- controls viewer (in "Profile: backups and save editor")
static bool g_ctl_show = false;
static int g_ctl_dev = -1;

void draw_controls(char *buf, size_t bn)
{
	ImGui::Checkbox("Show controls (from SETTINGS.kpw)", &g_ctl_show);
	if (!g_ctl_show)
		return;
	if (!g_disk.parse_ok[1])
	{
		snprintf(buf, bn, "SETTINGS.kpw: %s", g_disk.parse[1][0] ? g_disk.parse[1] : "not read yet");
		text(buf);
		return;
	}
	const kpw::Record *r = ctl::find_map(g_disk.f[1]);
	static std::vector<ctl::BindRow> rows;
	char why[160] = "";
	if (!r || !ctl::button_map(*r, rows, why, sizeof(why)))
	{
		snprintf(buf, bn, "Controls: %s", r ? why : "the file holds no button map");
		wrap_color(kYellow, buf);
		return;
	}
	bool has[64] = {};
	for (const ctl::BindRow &b : rows)
		if (b.device < 64)
			has[b.device] = true;
	if (g_ctl_dev < 0 || g_ctl_dev >= 64 || !has[g_ctl_dev])
	{
		g_ctl_dev = has[1] ? 1 : -1;
		for (int d = 0; d < 64 && g_ctl_dev < 0; ++d)
			if (has[d])
				g_ctl_dev = d;
	}
	if (g_ctl_dev < 0)
	{
		text("Controls: no button is bound in the file.");
		return;
	}
	char prev[64];
	snprintf(prev, sizeof(prev), "%s", ctl::device_name(g_ctl_dev) ? ctl::device_name(g_ctl_dev) : "device ?");
	if (ImGui::BeginCombo("Device##ctl", prev, 0))
	{
		for (int d = 0; d < 64; ++d)
			if (has[d])
			{
				snprintf(buf, bn, "%s##ctldev%d", ctl::device_name(d) ? ctl::device_name(d) : "device ?", d);
				if (ImGui::Selectable(buf, g_ctl_dev == d, 0, ImVec2(0, 0)))
					g_ctl_dev = d;
			}
		ImGui::EndCombo();
	}
	for (int pl = 0; pl < 8; ++pl)
	{
		bool any = false;
		for (const ctl::BindRow &b : rows)
			any |= b.device == g_ctl_dev && b.player == pl;
		if (!any)
			continue;
		snprintf(buf, bn, "Player %d", pl + 1);
		ImGui::SeparatorText(buf);
		snprintf(buf, bn, "##ctltab%d", pl);
		if (ImGui::BeginTable(buf, 2, 0, ImVec2(0, 0), 0.0f))
		{
			for (const ctl::BindRow &b : rows)
			{
				if (b.device != g_ctl_dev || b.player != pl)
					continue;
				char act[80], keys[160] = "";
				ctl::action_label(b.button, act, sizeof(act));
				for (int k = 0; k < b.ncodes; ++k)
				{
					char nm[48];
					ctl::code_name(b.device, b.codes[k], nm, sizeof(nm));
					const size_t u = strlen(keys);
					snprintf(keys + u, sizeof(keys) - u, "%s%s", k ? ", " : "", nm);
				}
				ImGui::TableNextColumn();
				if (ctl::is_debug(b.button))
					text_color(kGrey, act);
				else
					text(act);
				ImGui::TableNextColumn();
				if (ctl::is_debug(b.button))
					text_color(kGrey, keys);
				else
					text(keys);
			}
			ImGui::EndTable();
		}
	}
	char p1[96], p2[96];
	ctl::string_record(g_disk.f[1], ctl::kKeyProduct1, p1, sizeof(p1));
	ctl::string_record(g_disk.f[1], ctl::kKeyProduct2, p2, sizeof(p2));
	snprintf(buf, bn, "Controllers: player 1 '%s', player 2 '%s'; keyboard only: %d", p1, p2, ctl::int_record(g_disk.f[1], ctl::kKeyKeyboardOnly, -1));
	text_color(kGrey, buf);
	text_color(kGrey, "Read from SETTINGS.kpw (saved when you leave the game's Options menu). Change controls in the game. Mouse codes are 256 + button "
		"[inferred].");
}

// ---------------------------------------------------------------- the overlay rows of the shared "Probes" section
void draw_probes_ov(char *buf, size_t bn)
{
	for (int i = 0; i < OP_COUNT; ++i)
	{
		snprintf(buf, bn, "%s##ovprobe%d", kOvProbeLabel[i], i);
		ImGui::Checkbox(buf, &g_ovp_want[i]);
		if (g_ovp_run[i])
		{
			snprintf(buf, bn, "    running: %d line(s) in %s", g_ovp_file[i].lines, g_ovp_file[i].path8);
			text_color(kGrey, buf);
		}
		else if (g_ovp_file[i].last8[0])
		{
			snprintf(buf, bn, "    last file: %s", g_ovp_file[i].last8);
			text_color(kGrey, buf);
		}
	}
}
