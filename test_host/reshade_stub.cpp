// reshade_stub.cpp - a tiny stand-in for ReShade's add-on exports, for the offline (Wine) smoke test only.
// It records what the add-on registers and provides an ImGui function table whose entries print what
// the overlay would draw. Checkbox() ticks any box whose label is in the "tick list" set by the host.
#include <windows.h>
#define ImTextureID ImU64
#define IMGUI_DISABLE_INCLUDE_IMCONFIG_H
#include <imgui.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <reshade_events.hpp> // 0.2.0-preview6 misc group: the full API (the fake runtime / device / queue / command list below)
#include <reshade_overlay.hpp>
#include <string>
#include <vector>

static imgui_function_table_19250 g_table;
static void *g_events[256];
static void (*g_overlay)(reshade::api::effect_runtime *) = nullptr;
static void (*g_settings)(reshade::api::effect_runtime *) = nullptr;
static char g_tick[1024] = "";   // labels separated by '|'
static char g_untick[1024] = "";
static int g_draw_lines = 0;
static bool g_quiet = false;
static char g_drawn[524288] = ""; // 0.2.0-preview2: the Profile section adds many lines // every line drawn by the last Stub_DrawOverlay, '\n'-separated

static bool listed(const char *list, const char *label)
{
	char buf[1100];
	snprintf(buf, sizeof(buf), "|%s|", list);
	char needle[300];
	snprintf(needle, sizeof(needle), "|%s|", label);
	return strstr(buf, needle) != nullptr;
}

static void out(const char *kind, const char *s)
{
	++g_draw_lines;
	const size_t used = strlen(g_drawn);
	snprintf(g_drawn + used, sizeof(g_drawn) - used, "%s\n", s);
	if (!g_quiet)
		printf("    [overlay %s] %s\n", kind, s);
}

static int g_disabled = 0;        // BeginDisabled depth with 'true'
static bool g_dis_stack[32];
static int g_dis_n = 0;
static char g_open_popups[8][96];
static int g_open_n = 0;
static char g_cur_modal[96] = "";
static char g_last_item[300] = "";
static char g_sliders[2048] = ""; // "label=value|label=value": applied at the next draw
static ImGuiKey g_press_key = ImGuiKey_None;
static bool g_press_ctrl = false, g_press_shift = false, g_press_alt = false;
alignas(16) static unsigned char g_io[sizeof(ImGuiIO)];

static char g_clip[4096] = "";       // 0.2.0-preview3: last SetClipboardText
static bool g_clip_supported = true; // the table has SetClipboardText (false: the entry is null, as in a table without it)
static void s_SetClipboardText(const char *t) { snprintf(g_clip, sizeof(g_clip), "%s", t ? t : ""); }
static const char *dis() { return g_disabled ? " (disabled)" : ""; }
static void s_TextUnformatted(const char *t, const char *) { out("text", t); }
static void s_TextWrappedV(const char *fmt, va_list a) { char b[1200]; vsnprintf(b, sizeof(b), fmt, a); out("wrap", b); }
static void s_SeparatorText(const char *t) { out("section", t); }
static void s_PushStyleColor(ImGuiCol, ImU32) {}
static void s_PopStyleColor(int) {}
static void s_SameLine(float, float) {}
static void s_PushTextWrapPos(float) {} // build 13: text() / text_color() wrap at the window edge
static void s_PopTextWrapPos() {}
static bool s_Checkbox(const char *label, bool *v)
{
	bool changed = false;
	if (!g_disabled)
	{
		if (listed(g_tick, label) && !*v) *v = true, changed = true;
		if (listed(g_untick, label) && *v) *v = false, changed = true;
	}
	char b[400];
	snprintf(b, sizeof(b), "[%c] %s%s", *v ? 'x' : ' ', label, dis());
	out("checkbox", b);
	snprintf(g_last_item, sizeof(g_last_item), "%s", label);
	return changed;
}
static bool s_RadioButton2(const char *label, int *v, int v_button)
{
	bool changed = false;
	if (!g_disabled)
	{
		if (listed(g_tick, label) && *v != v_button) *v = v_button, changed = true;
		if (listed(g_untick, label) && *v == v_button) *v = 0, changed = true; // test convenience: "untick" = back to choice 0
	}
	char b[400];
	snprintf(b, sizeof(b), "(%c) %s%s", *v == v_button ? 'o' : ' ', label, dis());
	out("radio", b);
	snprintf(g_last_item, sizeof(g_last_item), "%s", label);
	return changed;
}
// slider values set by the host: "label=value" entries; NaN is written as "nan"
static bool slider_value(const char *label, float *v)
{
	char needle[300];
	snprintf(needle, sizeof(needle), "|%s=", label);
	char buf[2100];
	snprintf(buf, sizeof(buf), "|%s", g_sliders);
	const char *p = strstr(buf, needle);
	if (!p) return false;
	*v = (float)strtod(p + strlen(needle), nullptr);
	return true;
}
// 0.2.0-preview7 (review finding NIT-11): the range every slider label was drawn with (the last one seen), for Stub_SliderRange
struct SliderSeen { char label[120]; float lo, hi; int n, differed; };
static SliderSeen g_slider_seen[96];
static int g_slider_seen_n = 0;
static void slider_record(const char *label, float lo, float hi)
{
	for (int i = 0; i < g_slider_seen_n; ++i)
		if (!strcmp(g_slider_seen[i].label, label))
		{
			if (g_slider_seen[i].lo != lo || g_slider_seen[i].hi != hi)
				++g_slider_seen[i].differed;
			g_slider_seen[i].lo = lo, g_slider_seen[i].hi = hi, ++g_slider_seen[i].n;
			return;
		}
	if (g_slider_seen_n < 96)
	{
		SliderSeen &s = g_slider_seen[g_slider_seen_n++];
		snprintf(s.label, sizeof(s.label), "%s", label);
		s.lo = lo, s.hi = hi, s.n = 1, s.differed = 0;
	}
}
static bool s_SliderFloat(const char *label, float *v, float v_min, float v_max, const char *, ImGuiSliderFlags)
{
	slider_record(label, v_min, v_max);
	bool changed = false;
	if (!g_disabled) changed = slider_value(label, v);
	char b[300];
	snprintf(b, sizeof(b), "%s = %.2f%s", label, *v, dis());
	out("slider", b);
	snprintf(g_last_item, sizeof(g_last_item), "%s", label);
	return changed;
}
// 0.2.0-preview7 (NIT-11): the add-on draws no SliderInt today; if one appears, its range is recorded the same way
static bool s_SliderInt(const char *label, int *v, int v_min, int v_max, const char *, ImGuiSliderFlags)
{
	slider_record(label, (float)v_min, (float)v_max);
	float f = (float)*v;
	const bool changed = !g_disabled && slider_value(label, &f);
	if (changed) *v = (int)f;
	char b[300];
	snprintf(b, sizeof(b), "%s = %d%s", label, *v, dis());
	out("slider", b);
	snprintf(g_last_item, sizeof(g_last_item), "%s", label);
	return changed;
}
static bool s_Button(const char *label, const ImVec2 &)
{
	bool press = listed(g_tick, label) && !g_disabled;
	char b[300];
	snprintf(b, sizeof(b), "(%s)%s%s", label, press ? " <- pressed" : "", dis());
	out("button", b);
	snprintf(g_last_item, sizeof(g_last_item), "%s", label);
	return press;
}
static bool s_CollapsingHeader(const char *label, ImGuiTreeNodeFlags) { out("header", label); return true; }
static bool s_BeginTable(const char *, int, ImGuiTableFlags, const ImVec2 &, float) { return true; }
static void s_EndTable() {}
static bool s_TableNextColumn() { return true; }
static bool s_BeginCombo(const char *label, const char *preview, ImGuiComboFlags)
{
	char b[400];
	snprintf(b, sizeof(b), "%s: %s%s", label, preview, dis());
	out("combo", b);
	return true;
}
static void s_EndCombo() {}
static bool s_Selectable(const char *label, bool selected, ImGuiSelectableFlags, const ImVec2 &)
{
	bool press = listed(g_tick, label) && !g_disabled;
	char b[400];
	snprintf(b, sizeof(b), "<%c> %s%s", selected ? '*' : ' ', label, dis());
	out("select", b);
	return press;
}
static void s_OpenPopup(const char *id, ImGuiPopupFlags)
{
	for (int i = 0; i < g_open_n; ++i) if (!strcmp(g_open_popups[i], id)) return;
	if (g_open_n < 8) snprintf(g_open_popups[g_open_n++], 96, "%s", id);
	char b[200]; snprintf(b, sizeof(b), "open popup '%s'", id); out("popup", b);
}
static bool s_BeginPopupModal(const char *name, bool *, ImGuiWindowFlags)
{
	for (int i = 0; i < g_open_n; ++i)
		if (!strcmp(g_open_popups[i], name))
		{
			snprintf(g_cur_modal, sizeof(g_cur_modal), "%s", name);
			char b[200]; snprintf(b, sizeof(b), "modal '%s'", name); out("modal", b);
			return true;
		}
	return false;
}
static void s_EndPopup() { g_cur_modal[0] = 0; }
static void s_CloseCurrentPopup()
{
	for (int i = 0; i < g_open_n; ++i)
		if (!strcmp(g_open_popups[i], g_cur_modal))
		{
			memmove(g_open_popups[i], g_open_popups[i + 1], (size_t)(g_open_n - i - 1) * 96);
			--g_open_n;
			break;
		}
	char b[200]; snprintf(b, sizeof(b), "close popup '%s'", g_cur_modal); out("popup", b);
}
static void s_SetItemDefaultFocus() { char b[400]; snprintf(b, sizeof(b), "default focus: %s", g_last_item); out("focus", b); }
static bool s_IsWindowAppearing() { return false; }
static void s_BeginDisabled(bool d) { if (g_dis_n < 32) g_dis_stack[g_dis_n++] = d; if (d) ++g_disabled; }
static void s_EndDisabled() { if (g_dis_n > 0 && g_dis_stack[--g_dis_n]) --g_disabled; }
static ImGuiIO &s_GetIO() { return *reinterpret_cast<ImGuiIO *>(g_io); }
// 0.2.0-preview6 overlays group: the background draw list (records every primitive as a text line), the frame counter, the
// 'OSD' overlay and the reshade_overlay event (Stub_DrawClosed), the engine-log viewer's InputText / child window
static void (*g_osd)(reshade::api::effect_runtime *) = nullptr;
static int g_frame = 0;
static char g_dl[262144] = "";
static int g_dl_n = 0;
alignas(16) static unsigned char g_dl_obj[256];
static void dl_out(const char *s)
{
	++g_dl_n;
	const size_t used = strlen(g_dl);
	snprintf(g_dl + used, sizeof(g_dl) - used, "%s\n", s);
}
static ImDrawList *s_GetBackgroundDrawList(ImGuiViewport *) { return reinterpret_cast<ImDrawList *>(g_dl_obj); }
static int s_GetFrameCount() { return g_frame; }
static ImFont *s_GetFont() { return nullptr; }
static float s_GetFontSize() { return 13.0f; }
static void s_AddText(ImDrawList *, const ImVec2 &p, ImU32 col, const char *b, const char *e)
{
	char x[400]; snprintf(x, sizeof(x), "text %.1f %.1f %08X %.*s", p.x, p.y, col, e ? (int)(e - b) : (int)strlen(b), b); dl_out(x);
}
static void s_AddText2(ImDrawList *, ImFont *, float size, const ImVec2 &p, ImU32 col, const char *b, const char *e, float, const ImVec4 *)
{
	char x[400]; snprintf(x, sizeof(x), "text %.1f %.1f %08X size %.1f %.*s", p.x, p.y, col, size, e ? (int)(e - b) : (int)strlen(b), b); dl_out(x);
}
static void s_AddRectFilled(ImDrawList *, const ImVec2 &a, const ImVec2 &b, ImU32 col, float, ImDrawFlags)
{
	char x[200]; snprintf(x, sizeof(x), "fill %.1f %.1f %.1f %.1f %08X", a.x, a.y, b.x, b.y, col); dl_out(x);
}
static void s_AddRect(ImDrawList *, const ImVec2 &a, const ImVec2 &b, ImU32 col, float, ImDrawFlags, float)
{
	char x[200]; snprintf(x, sizeof(x), "rect %.1f %.1f %.1f %.1f %08X", a.x, a.y, b.x, b.y, col); dl_out(x);
}
static bool s_InputText(const char *label, char *, size_t, ImGuiInputTextFlags, ImGuiInputTextCallback, void *)
{
	char b[300]; snprintf(b, sizeof(b), "[input] %s", label); out("input", b); return false;
}
static bool s_BeginChild(const char *, const ImVec2 &, ImGuiChildFlags, ImGuiWindowFlags) { return true; }
static void s_EndChild() {}
static void s_SetScrollHereY(float) {}
static bool s_IsKeyPressed(ImGuiKey key, bool) { return key != ImGuiKey_None && key == g_press_key; }
static bool s_IsKeyDown(ImGuiKey key)
{
	if (key == ImGuiKey_LeftCtrl) return g_press_ctrl;
	if (key == ImGuiKey_LeftShift) return g_press_shift;
	if (key == ImGuiKey_LeftAlt) return g_press_alt;
	return key != ImGuiKey_None && key == g_press_key;
}

// =====================================================================================================================================
// 0.2.0-preview6 misc group: a fake ReShade effect runtime, device, command queue and command list, so the add-on's ReShade self-test
// runs offline. Every pure virtual method has a default (gen_fake_api.py -> gen/fake_reshade_api.inc); the methods the self-test uses
// are implemented here with values the host sets. A call of one of the 8 methods that return a handle / struct counts a forbidden
// call (the host checks it stays 0). mingw on both sides: this checks the add-on's logic, not the MSVC ABI (tools/ does that).
// =====================================================================================================================================
static int g_fk_forbidden = 0, g_fk_default = 0;
static char g_fk_forbidden_names[512] = "";
static void fk_forbidden(const char *n)
{
	++g_fk_forbidden;
	const size_t u = strlen(g_fk_forbidden_names);
	snprintf(g_fk_forbidden_names + u, sizeof(g_fk_forbidden_names) - u, "%s ", n);
	printf("  stub: FORBIDDEN ReShade API call %s\n", n);
}
static void fk_default(const char *) { ++g_fk_default; }
static void *g_events_fwd[256]; // set by ReShadeRegisterEvent (the screenshot event is raised by save_screenshot)
static uint32_t g_fk_api = 0x9000, g_fk_keyW = 0, g_fk_shot_w = 1920, g_fk_shot_h = 1080, g_fk_capture_ok = 1, g_fk_heap_ok = 0;
static uint64_t g_fk_native = 0, g_fk_depth_srv = 0, g_fk_freq = 1000000;
static int g_fk_queries = 0, g_fk_shots = 0;
static char g_fk_base[MAX_PATH] = "", g_fk_cfg[MAX_PATH] = "", g_fk_shot_path[MAX_PATH] = "";
static std::string read_all(const char *p)
{
	std::string r;
	FILE *f = fopen(p, "rb");
	if (!f) return r;
	char b[4096]; size_t n;
	while ((n = fread(b, 1, sizeof(b), f)) > 0) r.append(b, n);
	fclose(f);
	return r;
}
#include "gen/fake_reshade_api.inc"
namespace reshade { namespace api { namespace fake {
struct Device;
struct CmdList final : command_list
{
	Device *dev;
	uint64_t get_native() const override { return 0; }
	void get_private_data(const uint8_t[16], uint64_t *d) const override { if (d) *d = 0; }
	void set_private_data(const uint8_t[16], const uint64_t) override {}
	device *get_device() override;
	void end_query(query_heap, query_type, uint32_t) override { ++g_fk_queries; }
	FAKE_COMMAND_LIST
};
struct Device final : device
{
	uint64_t get_native() const override { return g_fk_native; }
	void get_private_data(const uint8_t[16], uint64_t *d) const override { if (d) *d = 0; }
	void set_private_data(const uint8_t[16], const uint64_t) override {}
	device_api get_api() const override { return static_cast<device_api>(g_fk_api); }
	bool get_property(device_properties p, void *data) const override
	{
		switch (p)
		{
		case device_properties::api_version: *static_cast<uint32_t *>(data) = 0x900; return true;
		case device_properties::driver_version: *static_cast<uint32_t *>(data) = 61742; return true;
		case device_properties::vendor_id: *static_cast<uint32_t *>(data) = 0x10DE; return true;
		case device_properties::device_id: *static_cast<uint32_t *>(data) = 0x2860; return true;
		case device_properties::description: snprintf(static_cast<char *>(data), 256, "%s", "Fake GPU (test stub)"); return true;
		default: return false;
		}
	}
	bool create_query_heap(query_type, uint32_t, query_heap *out) override { if (out) out->handle = g_fk_heap_ok ? 0x7777 : 0; return g_fk_heap_ok != 0; }
	void destroy_query_heap(query_heap) override {}
	bool get_query_heap_results(query_heap, query_type, uint32_t, uint32_t, void *, uint32_t) override { return false; }
	FAKE_API_OBJECT
	FAKE_DEVICE
};
struct Queue final : command_queue
{
	uint64_t get_native() const override { return 0; }
	void get_private_data(const uint8_t[16], uint64_t *d) const override { if (d) *d = 0; }
	void set_private_data(const uint8_t[16], const uint64_t) override {}
	device *get_device() override;
	command_queue_type get_type() const override { return command_queue_type::graphics; }
	uint64_t get_timestamp_frequency() const override { return g_fk_freq; }
	FAKE_COMMAND_QUEUE
};
static Device g_dev;
static Queue g_queue;
static CmdList g_cmd;
device *CmdList::get_device() { return &g_dev; }
device *Queue::get_device() { return &g_dev; }
struct Tech { uint64_t h; const char *name, *effect; bool on; };
static const Tech kTech[2] = { { 0x111, "SMAA", "SMAA.fx", true }, { 0x222, "DisplayDepth", "DisplayDepth.fx", false } };
static void copy_out(const char *src, char *dst, size_t *n)
{
	const size_t need = strlen(src) + 1;
	if (dst && n && *n) { snprintf(dst, *n, "%s", src); }
	if (n) *n = need;
}
struct Runtime final : effect_runtime
{
	uint64_t get_native() const override { return 0; }
	void get_private_data(const uint8_t[16], uint64_t *d) const override { if (d) *d = 0; }
	void set_private_data(const uint8_t[16], const uint64_t) override {}
	device *get_device() override { return &g_dev; }
	void *get_hwnd() const override { return nullptr; }
	uint32_t get_back_buffer_count() const override { return 1; }
	uint32_t get_current_back_buffer_index() const override { return 0; }
	command_queue *get_command_queue() override { return &g_queue; }
	bool capture_screenshot(void *pixels) override
	{
		if (!g_fk_capture_ok) return false;
		memset(pixels, 128, (size_t)g_fk_shot_w * g_fk_shot_h * 4);
		return true;
	}
	void get_screenshot_width_and_height(uint32_t *w, uint32_t *h) const override { *w = g_fk_shot_w; *h = g_fk_shot_h; }
	bool is_key_down(uint32_t k) const override { return k == 0x57 && g_fk_keyW; }
	void enumerate_techniques(const char *, void (*cb)(effect_runtime *, effect_technique, void *), void *u) override
	{
		for (const Tech &t : kTech) cb(this, effect_technique{ t.h }, u);
	}
	void get_technique_name(effect_technique t, char *name, size_t *n) const override
	{
		for (const Tech &x : kTech) if (x.h == t.handle) return copy_out(x.name, name, n);
		copy_out("?", name, n);
	}
	void get_technique_effect_name(effect_technique t, char *name, size_t *n) const override
	{
		for (const Tech &x : kTech) if (x.h == t.handle) return copy_out(x.effect, name, n);
		copy_out("?", name, n);
	}
	bool get_technique_state(effect_technique t) const override { for (const Tech &x : kTech) if (x.h == t.handle) return x.on; return false; }
	void enumerate_texture_variables(const char *, void (*cb)(effect_runtime *, effect_texture_variable, void *), void *u) override
	{
		cb(this, effect_texture_variable{ 0x331 }, u);
		cb(this, effect_texture_variable{ 0x333 }, u);
	}
	void get_texture_variable_name(effect_texture_variable v, char *name, size_t *n) const override
	{
		copy_out(v.handle == 0x333 ? "DepthBufferTex" : "BackBufferTex", name, n);
	}
	void get_texture_binding(effect_texture_variable v, resource_view *srv, resource_view *srgb) const override
	{
		const uint64_t h = v.handle == 0x333 ? g_fk_depth_srv : 0x4444;
		if (srv) srv->handle = h ? h | 1 : 0; // bit 0: the sRGB flag of a d3d9 view handle [rs d3d9_impl_device.cpp:615-635]
		if (srgb) srgb->handle = h;
	}
	bool get_preprocessor_definition(const char *name, char *value, size_t *n) const override
	{
		const char *v = !strcmp(name, "RESHADE_DEPTH_LINEARIZATION_FAR_PLANE") ? "1000.0" : !strcmp(name, "RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN") ? "0" :
			!strcmp(name, "RESHADE_DEPTH_INPUT_IS_REVERSED") ? "0" : !strcmp(name, "RESHADE_DEPTH_INPUT_IS_LOGARITHMIC") ? "0" : nullptr;
		if (!v) return false;
		copy_out(v, value, n);
		return true;
	}
	bool get_effects_state() const override { return true; }
	void get_current_preset_path(char *p, size_t *n) const override { copy_out("C:\\fake\\ReShadePreset.ini", p, n); }
	void save_screenshot(const char *postfix) override
	{
		++g_fk_shots;
		snprintf(g_fk_shot_path, sizeof(g_fk_shot_path), "%sKapowMulti %s.png", g_fk_base, postfix ? postfix : "");
		FILE *f = fopen(g_fk_shot_path, "wb");
		if (f) { static char px[200000]; fwrite(px, 1, sizeof(px), f); fclose(f); }
		auto ev = reinterpret_cast<void (*)(effect_runtime *, const char *)>(g_events_fwd[(uint32_t)addon_event::reshade_screenshot]);
		if (ev) ev(this, g_fk_shot_path);
	}
	FAKE_API_OBJECT
	FAKE_DEVICE_OBJECT
	FAKE_EFFECT_RUNTIME
};
static Runtime g_rt;
} } }
static bool g_rt_on = false; // Stub_DrawOverlay passes the fake runtime (else nullptr, as before)
extern "C" {
__declspec(dllexport) bool ReShadeRegisterAddon(void *, uint32_t v) { printf("  stub: ReShadeRegisterAddon(api %u)\n", v); return true; }
__declspec(dllexport) void ReShadeUnregisterAddon(void *) { printf("  stub: ReShadeUnregisterAddon\n"); }
__declspec(dllexport) void ReShadeRegisterEvent(uint32_t ev, void *cb) { printf("  stub: ReShadeRegisterEvent(%u)\n", ev); if (ev < 256) g_events[ev] = g_events_fwd[ev] = cb; }
__declspec(dllexport) void ReShadeUnregisterEvent(uint32_t ev, void *) { if (ev < 256) g_events[ev] = g_events_fwd[ev] = nullptr; }
// 0.2.0-preview6 misc group: ReShade's config and base-path exports (ReShade.ini = the file the host names; base path = its folder)
__declspec(dllexport) bool ReShadeGetConfigValue(void *, reshade::api::effect_runtime *, const char *section, const char *key, char *value, size_t *size)
{
	const std::string t = read_all(g_fk_cfg);
	std::string cur;
	size_t a = 0;
	if (t.size() >= 3 && (unsigned char)t[0] == 0xEF) a = 3;
	while (a < t.size())
	{
		size_t b = t.find('\n', a);
		if (b == std::string::npos) b = t.size();
		std::string l = t.substr(a, b - a);
		a = b + 1;
		while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
		if (l.empty()) continue;
		if (l[0] == '[') { cur = l.substr(1, l.find(']') - 1); continue; }
		const size_t eq = l.find('=');
		if (eq == std::string::npos || _stricmp(cur.c_str(), section) || _stricmp(l.substr(0, eq).c_str(), key)) continue;
		const std::string v = l.substr(eq + 1);
		if (value && size && *size) snprintf(value, *size, "%s", v.c_str());
		if (size) *size = v.size() + 1;
		return true;
	}
	return false;
}
__declspec(dllexport) void ReShadeGetBasePath(char *path, size_t *size)
{
	if (path && size && *size) snprintf(path, *size, "%s", g_fk_base);
	if (size) *size = strlen(g_fk_base) + 1;
}
__declspec(dllexport) void ReShadeRegisterOverlay(const char *title, void (*cb)(reshade::api::effect_runtime *))
{
	printf("  stub: ReShadeRegisterOverlay(%s)\n", title ? title : "(settings)");
	if (title && !strcmp(title, "OSD")) // 0.2.0-preview6: the add-on's closed-menu drawing
		g_osd = cb;
	else
		(title ? g_overlay : g_settings) = cb;
}
__declspec(dllexport) void ReShadeUnregisterOverlay(const char *title, void *cb)
{
	if (title && !strcmp(title, "OSD") && (void *)g_osd == cb)
		g_osd = nullptr;
}
// 0.2.0-preview7 (review finding MIN-13): what reached "ReShade.log" is also kept, so the host can check it (Stub_RsLogHas: how many
// messages contain the text); a lock because the add-on's loader-thread hooks log too
static CRITICAL_SECTION g_rslog_lock;
static bool g_rslog_ready = false;
static std::string g_rslog;
__declspec(dllexport) void ReShadeLogMessage(void *, int level, const char *msg)
{
	printf("  stub ReShade.log level %d: %s\n", level, msg);
	if (!g_rslog_ready) { InitializeCriticalSection(&g_rslog_lock); g_rslog_ready = true; }
	EnterCriticalSection(&g_rslog_lock);
	g_rslog += msg; g_rslog += '\n';
	LeaveCriticalSection(&g_rslog_lock);
}
__declspec(dllexport) int Stub_RsLogHas(const char *text)
{
	if (!g_rslog_ready) return 0;
	EnterCriticalSection(&g_rslog_lock);
	int n = 0;
	for (size_t p = g_rslog.find(text); p != std::string::npos; p = g_rslog.find(text, p + 1)) ++n;
	LeaveCriticalSection(&g_rslog_lock);
	return n;
}
__declspec(dllexport) const imgui_function_table_19250 *ReShadeGetImGuiFunctionTable(uint32_t version)
{
	if (version != 19250) return nullptr;
	g_table.TextUnformatted = s_TextUnformatted;
	g_table.TextWrappedV = s_TextWrappedV;
	g_table.SeparatorText = s_SeparatorText;
	g_table.PushStyleColor = s_PushStyleColor;
	g_table.PopStyleColor = s_PopStyleColor;
	g_table.SameLine = s_SameLine;
	g_table.PushTextWrapPos = s_PushTextWrapPos;
	g_table.PopTextWrapPos = s_PopTextWrapPos;
	g_table.Checkbox = s_Checkbox;
	g_table.SliderFloat = s_SliderFloat;
	g_table.SliderInt = s_SliderInt; // 0.2.0-preview7 (NIT-11)
	g_table.Button = s_Button;
	g_table.RadioButton2 = s_RadioButton2;
	g_table.CollapsingHeader = s_CollapsingHeader;
	g_table.BeginTable = s_BeginTable;
	g_table.EndTable = s_EndTable;
	g_table.TableNextColumn = s_TableNextColumn;
	g_table.BeginCombo = s_BeginCombo;
	g_table.EndCombo = s_EndCombo;
	g_table.Selectable = s_Selectable;
	g_table.OpenPopup = s_OpenPopup;
	g_table.BeginPopupModal = s_BeginPopupModal;
	g_table.EndPopup = s_EndPopup;
	g_table.CloseCurrentPopup = s_CloseCurrentPopup;
	g_table.SetItemDefaultFocus = s_SetItemDefaultFocus;
	g_table.IsWindowAppearing = s_IsWindowAppearing;
	g_table.BeginDisabled = s_BeginDisabled;
	g_table.EndDisabled = s_EndDisabled;
	g_table.GetIO = s_GetIO;
	g_table.IsKeyPressed = s_IsKeyPressed;
	g_table.IsKeyDown = s_IsKeyDown;
	g_table.SetClipboardText = g_clip_supported ? s_SetClipboardText : nullptr;
	g_table.GetBackgroundDrawList = s_GetBackgroundDrawList;
	g_table.GetFrameCount = s_GetFrameCount;
	g_table.GetFont = s_GetFont;
	g_table.GetFontSize = s_GetFontSize;
	g_table.ImDrawList_AddText = s_AddText;
	g_table.ImDrawList_AddText2 = s_AddText2;
	g_table.ImDrawList_AddRectFilled = s_AddRectFilled;
	g_table.ImDrawList_AddRect = s_AddRect;
	g_table.InputText = s_InputText;
	g_table.BeginChild = s_BeginChild;
	g_table.EndChild = s_EndChild;
	g_table.SetScrollHereY = s_SetScrollHereY;
	return &g_table;
}
// test-host controls
__declspec(dllexport) void *Stub_GetEvent(uint32_t ev) { return ev < 256 ? g_events[ev] : nullptr; }
__declspec(dllexport) void Stub_DrawOverlay(const char *tick, const char *untick, bool quiet)
{
	snprintf(g_tick, sizeof(g_tick), "%s", tick ? tick : "");
	snprintf(g_untick, sizeof(g_untick), "%s", untick ? untick : "");
	g_quiet = quiet;
	g_draw_lines = 0;
	g_drawn[0] = '\0';
	g_disabled = g_dis_n = 0;
	++g_frame;
	g_dl[0] = 0;
	g_dl_n = 0;
	if (g_overlay) g_overlay(g_rt_on ? &reshade::api::fake::g_rt : nullptr); // 0.2.0-preview6 misc group: the fake runtime when switched on
	if (g_settings) g_settings(nullptr);
	g_tick[0] = g_untick[0] = '\0';
	g_sliders[0] = '\0';
	g_press_key = ImGuiKey_None;
	g_press_ctrl = g_press_shift = g_press_alt = false;
}
// 0.2.0-preview7 (NIT-11): the range the slider "label" was drawn with; returns how often it was drawn (0: never, -1: not always
// with the same range)
__declspec(dllexport) int Stub_SliderRange(const char *label, float *lo, float *hi)
{
	for (int i = 0; i < g_slider_seen_n; ++i)
		if (!strcmp(g_slider_seen[i].label, label))
			return *lo = g_slider_seen[i].lo, *hi = g_slider_seen[i].hi, g_slider_seen[i].differed ? -1 : g_slider_seen[i].n;
	return 0;
}
// 0.2.0-preview7 (NIT-11): label of the i-th slider seen in the whole run (nullptr past the end)
__declspec(dllexport) const char *Stub_SliderLabel(int i) { return i >= 0 && i < g_slider_seen_n ? g_slider_seen[i].label : nullptr; }
// next draw only: slider "label" takes value v
__declspec(dllexport) void Stub_SetSlider(const char *label, float v)
{
	const size_t used = strlen(g_sliders);
	if (v != v) snprintf(g_sliders + used, sizeof(g_sliders) - used, "%s=nan|", label);
	else snprintf(g_sliders + used, sizeof(g_sliders) - used, "%s=%.6f|", label, v);
}
// next draw only: ImGui sees this key pressed (and the modifiers held)
__declspec(dllexport) void Stub_PressImKey(int key, bool ctrl, bool shift, bool alt)
{
	g_press_key = (ImGuiKey)key; g_press_ctrl = ctrl; g_press_shift = shift; g_press_alt = alt;
}
__declspec(dllexport) void Stub_SetNavGamepad(bool on) { reinterpret_cast<ImGuiIO *>(g_io)->ConfigFlags = on ? ImGuiConfigFlags_NavEnableGamepad : 0; }
__declspec(dllexport) int Stub_OpenPopups() { return g_open_n; }
// 0.2.0-preview3: clipboard entry on / off (takes effect at once; the add-on reads the table on every draw) and its last text
__declspec(dllexport) void Stub_SetClipboardSupported(bool on) { g_clip_supported = on; g_table.SetClipboardText = on ? s_SetClipboardText : nullptr; }
__declspec(dllexport) void Stub_Clipboard(char *out, int n) { snprintf(out, (size_t)n, "%s", g_clip); }
__declspec(dllexport) bool Stub_HasOverlay() { return g_overlay != nullptr; }
__declspec(dllexport) bool Stub_Drew(const char *substr) { return strstr(g_drawn, substr) != nullptr; }
// 0.2.0-preview6: one ImGui frame with the ReShade menu closed: the 'OSD' overlay and the reshade_overlay event (id ev) run;
// returns how many of the two exist
__declspec(dllexport) int Stub_DrawClosed(uint32_t ev)
{
	++g_frame;
	g_dl[0] = 0;
	g_dl_n = 0;
	int n = 0;
	if (g_osd) { g_osd(nullptr); ++n; }
	if (ev < 256 && g_events[ev]) { reinterpret_cast<void (*)(reshade::api::effect_runtime *)>(g_events[ev])(nullptr); ++n; }
	return n;
}
__declspec(dllexport) bool Stub_HasOsd() { return g_osd != nullptr; }
// the background draw list of the last frame: number of primitives, whether one line contains substr, the whole text
__declspec(dllexport) int Stub_DrawListCount() { return g_dl_n; }
__declspec(dllexport) bool Stub_DrawListHas(const char *substr) { return strstr(g_dl, substr) != nullptr; }
__declspec(dllexport) void Stub_DrawListText(char *out, int n) { snprintf(out, (size_t)n, "%s", g_dl); }
// ImGui::GetIO().DisplaySize
__declspec(dllexport) void Stub_SetDisplay(float w, float h) { ImGuiIO *io = reinterpret_cast<ImGuiIO *>(g_io); io->DisplaySize.x = w; io->DisplaySize.y = h; }
// the whole drawn line that contains substr ("" if none)
// 0.2.0-preview6 misc group: the fake runtime switch and values, its objects, the forbidden-call counter
__declspec(dllexport) void Stub_SetRuntime(bool on) { g_rt_on = on; }
__declspec(dllexport) void Stub_SetFake(const char *k, unsigned long long v)
{
	if (!strcmp(k, "api")) g_fk_api = (uint32_t)v;
	else if (!strcmp(k, "keyW")) g_fk_keyW = (uint32_t)v;
	else if (!strcmp(k, "native")) g_fk_native = v;
	else if (!strcmp(k, "depth_srv")) g_fk_depth_srv = v;
	else if (!strcmp(k, "capture")) g_fk_capture_ok = (uint32_t)v;
	else if (!strcmp(k, "heap")) g_fk_heap_ok = (uint32_t)v;
	else printf("  stub: unknown fake key %s\n", k);
}
__declspec(dllexport) void Stub_SetPaths(const char *base, const char *cfg) { snprintf(g_fk_base, sizeof(g_fk_base), "%s", base); snprintf(g_fk_cfg, sizeof(g_fk_cfg), "%s", cfg); }
__declspec(dllexport) void *Stub_GetFake(const char *k)
{
	using namespace reshade::api::fake;
	return !strcmp(k, "runtime") ? (void *)&g_rt : !strcmp(k, "device") ? (void *)&g_dev : !strcmp(k, "queue") ? (void *)&g_queue : !strcmp(k, "cmd") ? (void *)&g_cmd : nullptr;
}
__declspec(dllexport) int Stub_ForbiddenCalls(char *names, int n) { if (names) snprintf(names, (size_t)n, "%s", g_fk_forbidden_names); return g_fk_forbidden; }
__declspec(dllexport) int Stub_FakeCounts(int which) { return which == 0 ? g_fk_queries : which == 1 ? g_fk_shots : g_fk_default; }
__declspec(dllexport) void Stub_DrewLine(const char *substr, char *out, int n)
{
	out[0] = 0;
	const char *p = strstr(g_drawn, substr);
	if (!p || n <= 0) return;
	const char *a = p, *b = p;
	while (a > g_drawn && a[-1] != '\n') --a;
	while (*b && *b != '\n') ++b;
	snprintf(out, (size_t)n, "%.*s", (int)(b - a), a);
}
}
