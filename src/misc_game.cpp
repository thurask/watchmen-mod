// misc_game.cpp - Watchmen Menu: misc group, game / render side (sound toggles, ReShade self-test, probes M1 / M2).
// 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single watchmen_menu.cpp; include order
// and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "misc_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "level.h"
#include "ov_game.h"
#include "report.h"

// [until 0.2.0-preview7 the header src/misc_game.h, now part of misc_game.cpp; review finding MIN-7]
// misc_game.h - Watchmen Menu 0.2.0-preview6, misc group, game / render side (s20/research_misc.md). Was included once by
// watchmen_menu.cpp right after ai_game.h (it uses Status / members_of / rd / rdp / rdf / rd_cstr / list_read / sbh / eng_hook_install /
// g_eng_hook / ov_type_name (ov_game.h) / probes.h / report_fs.h / wlog / module_path). Nothing here has run in the game yet.
//
// What it does:
//   * Sound quick toggles (build_now): music / effects / voice off and a level per category. The add-on sends SoundCtrl's own
//     command_set_{music,effects,voice}_volume with a factor (0 = off) from the post-update phase (scene_update_hook, scripts at depth
//     0 right after the update), the same way the game's Options path does after it has stored the Options volume. It never calls a
//     GameStateCtrl setter and never writes SettingsState or _tisdirtylist, so SETTINGS.kpw is never re-saved because of it [code]. It
//     re-applies (with back-off) when the game puts the factor back to 1.0 (Options menu, settings reload). The master factor is the
//     game's fade channel and is left alone (not_feasible as a toggle).
//   * ReShade compatibility self-test (build_now; read only): environment, ReShade.ini through ReShade's API, the effective depth
//     preprocessor definitions with advice, effects / techniques, compile failures from ReShade.log, depth-stencil buffers per frame
//     and the one bound to effects, CPU time per technique, screenshot capture statistics, the input-blocking test. Experimental
//     (session boxes, off by default): one 16x16 depth sample on the native D3D9 device, GPU time per technique (timestamp queries).
//   * Probes M1 (audio groups, read only) and M2 (depth event timeline, read only).
//
// ABI (mingw g++ add-on, MSVC ReShade): this group is the first code of the add-on that calls ReShade API virtual methods. It calls
// only methods that return void / bool / integers / enums / pointers (thiscall on both compilers); never one that returns a handle or
// a struct (MSVC returns those through a hidden pointer): tools/check_abi_usage.py fails the build on any of the 8 names; the
// layouts the callbacks read are pinned by static_asserts below; tools/check_addon.py checks that rs_api_get_api is a thiscall
// through the vtable; at run time the self-test first asks get_api() and stops unless it answers 0x9000 (d3d9).
#include <d3d9.h>

// ---- layouts read by reference in the callbacks [measured with this compiler; the MSVC layout is the same: research 1.1]
static_assert(sizeof(reshade::api::resource_desc) == 48, "resource_desc layout");
static_assert(offsetof(reshade::api::resource_desc, texture.width) == 8 && offsetof(reshade::api::resource_desc, texture.height) == 12 &&
	offsetof(reshade::api::resource_desc, texture.format) == 20 && offsetof(reshade::api::resource_desc, texture.samples) == 24 &&
	offsetof(reshade::api::resource_desc, usage) == 36, "resource_desc members");
static_assert(sizeof(reshade::api::resource_view_desc) == 24 && offsetof(reshade::api::resource_view_desc, format) == 4, "resource_view_desc layout");
static_assert((uint32_t)reshade::api::resource_usage::depth_stencil == 0x30 && (uint32_t)reshade::api::resource_usage::shader_resource == 0xC0,
	"resource_usage values");
static_assert((uint32_t)reshade::api::resource_type::surface == 5 && (uint32_t)reshade::api::resource_type::texture_2d == 3, "resource_type values");
static_assert((uint32_t)reshade::api::format::intz == 0x5A544E49 && (uint32_t)reshade::api::format::d24_unorm_s8_uint == 45, "format values");
static_assert(sizeof(reshade::api::resource) == 8 && sizeof(reshade::api::resource_view) == 8 && sizeof(reshade::api::effect_technique) == 8,
	"handles are 8-byte structs");

// The thiscall wrapper tools/check_addon.py disassembles: 'mov ecx, <reg>' then 'call [reg + N]' through the vtable, nothing pushed.
extern "C" __attribute__((noinline, used)) uint32_t rs_api_get_api(reshade::api::device *d)
{
	const uint32_t r = (uint32_t)d->get_api();
	asm volatile("" ::: "memory"); // no tail call: the checker wants the call and our own 'ret'
	return r;
}

// ---------------------------------------------------------------------------------------------------------------------------------
// clock (the self-test host moves it forward instead of sleeping)
// ---------------------------------------------------------------------------------------------------------------------------------
static ULONGLONG g_ms_clock_add = 0;
static ULONGLONG ms_now() { return GetTickCount64() + g_ms_clock_add; }
#ifdef WM_SELFTEST
extern "C" __declspec(dllexport) void wm_test_ms_clock_add(unsigned ms) { g_ms_clock_add += ms; }
#endif

static void ms_stamp(char *out, size_t n, bool file)
{
	SYSTEMTIME t;
	GetLocalTime(&t);
	if (file)
		snprintf(out, n, "%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	else
		snprintf(out, n, "%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}
static std::wstring ms_w(const char *u8)
{
	wchar_t b[MAX_PATH * 2];
	b[0] = 0;
	MultiByteToWideChar(CP_UTF8, 0, u8, -1, b, MAX_PATH * 2);
	return b;
}
static std::string ms_u8(const std::wstring &w)
{
	char b[MAX_PATH * 6];
	b[0] = 0;
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr);
	return b;
}

// =================================================================================================================================
// 1. Sound quick toggles (feature H)
// =================================================================================================================================
bool g_snd_feat_ok = false;
char g_snd_feat_msg[300] = "not checked";
bool g_kb_sig_ok = false;
char g_kb_sig_msg[300] = "not checked";
// g_snd_live (scene_update_hook runs snd_hook_post while 1) and g_snd_hook_ok are defined in level.cpp before the hook (extern: wm_common.h)
static CRITICAL_SECTION g_snd_lock;
static bool g_snd_lock_ready = false;
struct SndDef { const char *name; uint32_t hash; uint32_t factor, ss; uint32_t grp[3]; int ng; };
static const SndDef kSnd[3] = {
	{ "music", game::kHashSetMusicVol, game::kSC_FactorMusic, game::kSS_Music, { game::kSC_GrpMusic, game::kSC_GrpMenuMusic, 0 }, 2 },
	{ "effects", game::kHashSetEffectsVol, game::kSC_FactorEffects, game::kSS_Effects,
		{ game::kSC_GrpEffects, game::kSC_GrpMenuEffects, game::kSC_GrpProcEffects }, 3 },
	{ "voice", game::kHashSetVoiceVol, game::kSC_FactorVoice, game::kSS_Voice, { game::kSC_GrpVoice, game::kSC_GrpMenuVoice, game::kSC_GrpProcVoice }, 3 },
};
struct SndReq { bool pending, done, resend; float f; uintptr_t sc; uint8_t al; char why[96]; };
static SndReq g_snd_req[3];            // under g_snd_lock (present queues, the post-update phase sends)
static snd::Cat g_snd_cat[3];          // present side
static ULONGLONG g_snd_fail_until[3];
char g_snd_status[400] = "Sound: not checked yet";
char g_snd_last[400] = "";
int g_snd_level = 0;            // 0 fine, 1 yellow, 2 red
static volatile LONG g_snd_sends = 0, g_snd_post_calls = 0;
static bool g_snd_hook_warned = false;

static float ms_want_factor(int c)
{
	const Settings &w = g_want;
	return c == 0 ? snd::factor_of(w.snd_music_off, w.snd_music_lvl) : c == 1 ? snd::factor_of(w.snd_effects_off, w.snd_effects_lvl) :
		snd::factor_of(w.snd_voice_off, w.snd_voice_lvl);
}
// the live SoundCtrl entity when every precondition holds; why gets the reason otherwise
static uintptr_t snd_ctrl(char *why, size_t n, bool need_gsc = true)
{
	if (!g_snd_feat_ok)
		return snprintf(why, n, "%s", g_snd_feat_msg), 0;
	const uintptr_t sc = rdp(members_of(rdp(game::kSoundLib)) + game::kSL_SoundCtrl);
	if (!sc || !members_of(sc))
		return snprintf(why, n, "%s", "SoundCtrl not found (no SoundLib yet)"), 0;
	char tn[64];
	if (!ov_type_name(sc, tn, sizeof(tn)) || strncmp(tn, "SoundCtrl", 9) != 0 || (tn[9] != 0 && tn[9] != '('))
		return snprintf(why, n, "the SoundLib's first member is not a SoundCtrl (type '%s')", tn), 0;
	if (need_gsc)
	{
		const uintptr_t gsc = rdp(members_of(rdp(game::kGameStateLib)) + game::kGSL_GameStateCtrl);
		const uintptr_t ss = gsc ? rdp(members_of(gsc) + game::kGSC_Settings) : 0;
		if (!gsc || !members_of(gsc) || !ss || !members_of(ss))
			return snprintf(why, n, "%s", "GameStateCtrl / SettingsState not found (the handler reads the Options volume there)"), 0;
	}
	return sc;
}
static float snd_live(uintptr_t sc, int c, bool &ok)
{
	float f = 0.0f;
	ok = sc && rd(members_of(sc) + kSnd[c].factor, f) && isfinite(f);
	return f;
}
static float snd_option(int c)
{
	const uintptr_t gsc = rdp(members_of(rdp(game::kGameStateLib)) + game::kGSL_GameStateCtrl);
	const uintptr_t ss = gsc ? members_of(rdp(members_of(gsc) + game::kGSC_Settings)) : 0;
	return ss ? rdf(ss + kSnd[c].ss, NAN) : NAN;
}
static void snd_groups_text(uintptr_t sc, int c, char *out, size_t n)
{
	out[0] = 0;
	size_t len = 0;
	const uintptr_t m = members_of(sc);
	for (int g = 0; g < kSnd[c].ng && len + 16 < n; ++g)
	{
		const uintptr_t e = m ? rdp(m + kSnd[c].grp[g]) : 0;
		float v = NAN;
		if (e)
			rd(e + game::kSG_Volume, v);
		len += (size_t)snprintf(out + len, n - len, "%s%.2f", g ? " / " : "", v);
	}
}

// post-update phase (scene_update_hook): the queued sends, scripts at depth 0 right after the update
void snd_hook_post()
{
	if (!g_snd_lock_ready)
		return;
	EnterCriticalSection(&g_snd_lock);
	InterlockedIncrement(&g_snd_post_calls);
	for (int c = 0; c < 3; ++c)
	{
		SndReq &r = g_snd_req[c];
		if (!r.pending)
			continue;
		r.pending = false;
		r.done = true;
		r.al = 0;
		char why[96];
		const uintptr_t sc = snd_ctrl(why, sizeof(why));
		if (!sc || sc != r.sc)
		{
			snprintf(r.why, sizeof(r.why), "%s", sc ? "SoundCtrl changed since the request" : why);
			continue;
		}
		uint32_t a[8] = {};
		memcpy(&a[0], &r.f, 4);
		InterlockedIncrement(&g_snd_sends);
		r.al = sbh()(reinterpret_cast<void *>(sc), nullptr, kSnd[c].hash, a);
		r.why[0] = 0;
	}
	InterlockedExchange(&g_snd_live, 0);
	LeaveCriticalSection(&g_snd_lock);
}

static bool snd_hook_ready(char *why, size_t n)
{
	if (g_eng_hook)
		return true;
	if (!g_snd_hook_ok || !eng_hook_install())
	{
		snprintf(why, n, "the post-update hook is unavailable (%s)", g_tp_feat_msg);
		return false;
	}
	return true;
}

// =================================================================================================================================
// 1b. Mouse camera sensitivity (0.2.0-preview11; misc_sigs.h). The game multiplies the mouse delta by SettingsState +0x34 every
//     frame; the Options slider (0..10) only sets that number. While the box is on, +0x34 = the game's own value for the Options
//     setting x the multiplier; off: the game's own value back. Nothing is sent and nothing else is written; SETTINGS.kpw keeps the
//     Options setting (+0x30), and the game recomputes +0x34 from it after it reads SETTINGS.kpw.
// =================================================================================================================================
bool g_mouse_feat_ok = false;
char g_mouse_feat_msg[300] = "not checked";
char g_mouse_status[300] = "Mouse: not checked yet";
static double g_mouse_k_mul = 0.0, g_mouse_k_add = 0.0; // the exe's f64 constants (0.049, 0.001)
static bool g_mouse_owned = false;   // +0x34 holds the add-on's value (kept over a pinned reload: put back at the next frame when off)
static float g_mouse_wrote = 0.0f;
static long g_mouse_writes = 0;
static int g_mouse_log_i = -1000;
static float g_mouse_log_mul = 0.0f;

// vertical factor: 'call mouse_y_thunk' at 0x763482 in place of 'fchs; fmul dword [ebp+8]'. Entered with ST0 = the mouse y the game
// loaded and ebp = the game's frame; does the game's two instructions and one more multiply, no other x87 register, no general
// register, returns to 0x763487 (the game's fstp). With g_mouse_y_mul 1.0 the result is the game's own, bit for bit.
extern "C" { volatile float g_mouse_y_mul = 1.0f; }
extern "C" void mouse_y_thunk();
asm(".text\n"
	".globl _mouse_y_thunk\n_mouse_y_thunk:\n"
	"  fchs\n"
	"  fmuls 8(%ebp)\n"
	"  fmuls _g_mouse_y_mul\n"
	"  ret\n");
static const uint8_t kOrigMouseY[5] = { 0xD9, 0xE0, 0xD8, 0x4D, 0x08 };
bool g_mouse_y_hook = false;
static bool g_mouse_y_tried = false;
char g_mouse_y_msg[200] = "not installed (only needed for a vertical factor or inversion)";
static void mouse_y_patch(uint8_t out[5]) { make_rel(out, 0xE8, game::kMouseYSite, reinterpret_cast<uintptr_t>(&mouse_y_thunk)); }
#ifdef WM_SELFTEST
extern "C" __declspec(dllexport) uintptr_t wm_test_mouse_y_thunk() { return reinterpret_cast<uintptr_t>(&mouse_y_thunk); }
#endif
static bool mouse_y_install()
{
	if (g_mouse_y_hook)
		return true;
	if (g_mouse_y_tried)
		return false;
	g_mouse_y_tried = true;
	pin_self();
	uint8_t pb[5];
	mouse_y_patch(pb);
	if (!code_write(game::kMouseYSite, kOrigMouseY, pb, 5))
	{
		snprintf(g_mouse_y_msg, sizeof(g_mouse_y_msg), "%s", "NOT installed: the code at 0x763482 is not the game's 'fchs; fmul [ebp+8]' (see log)");
		wlog(lvl::error, "Mouse sensitivity: the vertical patch at 0x763482 was not written (the bytes differ or the write failed); the vertical factor and "
			"inversion do nothing.");
		return false;
	}
	g_mouse_y_hook = true;
	snprintf(g_mouse_y_msg, sizeof(g_mouse_y_msg), "installed (0x763482 -> call 0x%08X)", (unsigned)reinterpret_cast<uintptr_t>(&mouse_y_thunk));
	wlog(lvl::info, "Mouse sensitivity: vertical patch installed: 0x763482 'fchs; fmul [ebp+8]' -> call 0x%08X.", (unsigned)reinterpret_cast<uintptr_t>(&mouse_y_thunk));
	return true;
}
// original bytes back wherever the site still holds the patch (unload, or a stale one from an earlier pinned load)
int mouse_y_uninstall()
{
	g_mouse_y_mul = 1.0f;
	uint8_t pb[5];
	mouse_y_patch(pb);
	const int r = code_restore(game::kMouseYSite, pb, kOrigMouseY, 5) ? 1 : 0;
	g_mouse_y_hook = false;
	return r;
}

static uintptr_t mouse_ss()
{
	const uintptr_t gsc = rdp(members_of(rdp(game::kGameStateLib)) + game::kGSL_GameStateCtrl);
	return gsc ? members_of(rdp(members_of(gsc) + game::kGSC_Settings)) : 0;
}
// the game's own +0x34 for Options setting i (InputCtrl.command_convert_mouse_sensitivity with iMax 10)
static float mouse_game_value(int i) { return (float)((double)i / 10.0 * g_mouse_k_mul + g_mouse_k_add); }
static float mouse_like_options(float v) { return g_mouse_k_mul > 0.0 ? (float)((v - g_mouse_k_add) / g_mouse_k_mul * 10.0) : NAN; }

static void mouse_present(const Status &s)
{
	g_have.mouse_on = g_want.mouse_on;
	float m = g_want.mouse_mul;
	if (!isfinite(m))
		m = 1.0f;
	g_have.mouse_mul = m < rng::mouse_mul.lo ? rng::mouse_mul.lo : m > rng::mouse_mul.hi ? rng::mouse_mul.hi : m;
	float vm = g_want.mouse_vmul;
	if (!isfinite(vm))
		vm = 1.0f;
	g_have.mouse_vmul = vm < rng::mouse_vmul.lo ? rng::mouse_vmul.lo : vm > rng::mouse_vmul.hi ? rng::mouse_vmul.hi : vm;
	g_want.mouse_mul = g_have.mouse_mul, g_want.mouse_vmul = g_have.mouse_vmul; // the panel shows the clamped values
	g_have.mouse_invert = g_want.mouse_invert;
	// the vertical factor: the patch goes in the first time it is needed and stays until unload (1.0 = the game's result). 0.2.0-preview16:
	// +0x34 already carries the horizontal multiplier for both axes, so the vertical axis gets vertical / horizontal on top of it
	const float ymul = (g_have.mouse_on && g_mouse_feat_ok) ? g_have.mouse_vmul / g_have.mouse_mul * (g_have.mouse_invert ? -1.0f : 1.0f) : 1.0f;
	if (ymul != 1.0f && !g_mouse_y_hook)
		mouse_y_install();
	if (g_mouse_y_mul != ymul)
	{
		g_mouse_y_mul = ymul;
		if (g_mouse_y_hook)
			wlog(lvl::info, "Mouse sensitivity: vertical x%.2f (horizontal x%.2f)%s.", g_have.mouse_vmul, g_have.mouse_mul, g_have.mouse_invert ? ", inverted" : "");
	}
	if (!g_mouse_feat_ok)
	{
		snprintf(g_mouse_status, sizeof(g_mouse_status), "Mouse sensitivity is disabled: %s.", g_mouse_feat_msg);
		return;
	}
	const uintptr_t ss = mouse_ss();
	int32_t i = 0;
	float cur = 0.0f;
	if (!ss || !rd(ss + game::kSS_MouseSens, i) || !rd(ss + game::kSS_MouseMod, cur) || !isfinite(cur) || i < 0 || i > 100)
	{
		snprintf(g_mouse_status, sizeof(g_mouse_status), "%s", "Mouse: not available yet (GameStateCtrl / SettingsState not found).");
		return;
	}
	const float base = mouse_game_value(i);
	if (!g_have.mouse_on)
	{
		if (g_mouse_owned)
		{
			g_mouse_owned = false;
			if (cur == g_mouse_wrote && wr(ss + game::kSS_MouseMod, base))
				wlog(lvl::info, "Mouse sensitivity OFF: the game's own value for Options %d back (%.4f).", i, base);
			else
				wlog(lvl::info, "Mouse sensitivity OFF: the game had already written its own value (%.4f, Options %d); left as it is.", cur, i);
		}
		snprintf(g_mouse_status, sizeof(g_mouse_status), "Mouse: the game's own sensitivity (Options %d = %.4f).", i, cur);
		return;
	}
	const float want = base * g_have.mouse_mul;
	if (s.loading)
	{
		snprintf(g_mouse_status, sizeof(g_mouse_status), "%s", "Mouse: waiting (a level is loading).");
		return;
	}
	if (cur != want)
	{
		// 0.2.0-preview15 (review NIT-6): at most one line a second (dragging the game's Options slider writes every frame)
		static ULONGLONG s_last_log = 0;
		const ULONGLONG now = GetTickCount64();
		if (g_mouse_owned && cur != g_mouse_wrote && now - s_last_log >= 1000)
		{
			s_last_log = now;
			wlog(lvl::info, "Mouse sensitivity: the game wrote its own value (%.4f, Options %d: the Options slider or a settings reload); x%.2f applied again.",
				cur, i, g_have.mouse_mul);
		}
		if (wr(ss + game::kSS_MouseMod, want))
		{
			g_mouse_owned = true;
			g_mouse_wrote = want;
			++g_mouse_writes;
		}
	}
	if (i != g_mouse_log_i || g_have.mouse_mul != g_mouse_log_mul)
	{
		g_mouse_log_i = i, g_mouse_log_mul = g_have.mouse_mul;
		wlog(lvl::info, "Mouse sensitivity: x%.2f on Options %d: %.4f (the game's %.4f; like Options %.1f, the game's slider ends at 10).", g_have.mouse_mul, i, want,
			base, mouse_like_options(want));
	}
	char vtxt[96] = "";
	if (g_mouse_y_mul != 1.0f)
		snprintf(vtxt, sizeof(vtxt), "; vertical x%.2f%s", g_have.mouse_vmul, !g_mouse_y_hook ? " NOT applied (patch not installed)" : g_have.mouse_invert ? ", inverted" : "");
	snprintf(g_mouse_status, sizeof(g_mouse_status), "Mouse: horizontal x%.2f on Options %d = %.4f (the game's own %.4f; like Options %.1f of 10)%s.", g_have.mouse_mul, i,
		want, base, mouse_like_options(want), vtxt);
}

// 'present' (game thread): results of the last sends, then the decision per category
static void snd_present(const Status &s)
{
	if (!g_snd_lock_ready)
		return;
	const ULONGLONG now = ms_now();
	g_have.snd_music_off = g_want.snd_music_off, g_have.snd_effects_off = g_want.snd_effects_off, g_have.snd_voice_off = g_want.snd_voice_off;
	g_have.snd_music_lvl = g_want.snd_music_lvl, g_have.snd_effects_lvl = g_want.snd_effects_lvl, g_have.snd_voice_lvl = g_want.snd_voice_lvl;
	// 1. results
	SndReq res[3];
	EnterCriticalSection(&g_snd_lock);
	for (int c = 0; c < 3; ++c)
	{
		res[c] = g_snd_req[c];
		g_snd_req[c].done = false;
	}
	LeaveCriticalSection(&g_snd_lock);
	char why[200] = "";
	const uintptr_t sc0 = snd_ctrl(why, sizeof(why));
	for (int c = 0; c < 3; ++c)
	{
		if (!res[c].done)
			continue;
		const SndDef &d = kSnd[c];
		if (!res[c].al)
		{
			bool ok = false;
			const float live = snd_live(sc0, c, ok);
			g_snd_cat[c].sent = ok ? live : 1.0f;
			g_snd_fail_until[c] = now + 3000;
			snprintf(g_snd_last, sizeof(g_snd_last), "Sound: %s: the game did not handle command_set_%s_volume (%s); nothing changed.", d.name, d.name,
				res[c].why[0] ? res[c].why : "handler returned 0");
			g_snd_level = 1;
			wlog(lvl::warn, "%s", g_snd_last);
			continue;
		}
		bool ok = false;
		const float live = snd_live(sc0, c, ok);
		char grp[64];
		snd_groups_text(sc0, c, grp, sizeof(grp));
		const float opt = snd_option(c);
		if (res[c].resend)
			continue; // the episode line was logged when the resend was queued
		if (res[c].f <= 0.0f)
			snprintf(g_snd_last, sizeof(g_snd_last), "Sound: %s off (SoundCtrl factor %.2f; %s groups %s; your Options volume %.2f is unchanged and nothing is saved).",
				d.name, ok ? live : NAN, d.name, grp, opt);
		else if (res[c].f >= 1.0f)
			snprintf(g_snd_last, sizeof(g_snd_last), "Sound: %s back to 100 %% (SoundCtrl factor %.2f; groups %s).", d.name, ok ? live : NAN, grp);
		else
			snprintf(g_snd_last, sizeof(g_snd_last), "Sound: %s at %.0f %% (SoundCtrl factor %.2f; %s groups %s; your Options volume %.2f is unchanged and nothing is saved).",
				d.name, res[c].f * 100.0f, ok ? live : NAN, d.name, grp, opt);
		g_snd_level = ok && !snd::differs(live, res[c].f) ? 0 : 1;
		wlog(g_snd_level ? lvl::warn : lvl::info, "%s", g_snd_last);
	}
	// 2. decisions
	char hw[300] = "";
	const bool want_any = ms_want_factor(0) != 1.0f || ms_want_factor(1) != 1.0f || ms_want_factor(2) != 1.0f;
	bool can = sc0 && !s.loading;
	if (!sc0)
		snprintf(g_snd_status, sizeof(g_snd_status), "Sound: not available yet (%s).", why);
	else if (s.loading)
		snprintf(g_snd_status, sizeof(g_snd_status), "%s", "Sound: waiting (a level is loading).");
	bool need_hook = false;
	for (int c = 0; c < 3; ++c)
		need_hook |= snd::differs(ms_want_factor(c), g_snd_cat[c].sent) || g_snd_cat[c].force;
	if (can && (need_hook || want_any) && !snd_hook_ready(hw, sizeof(hw)))
	{
		can = false;
		snprintf(g_snd_status, sizeof(g_snd_status), "Sound: not available (%s).", hw);
		if (!g_snd_hook_warned)
		{
			g_snd_hook_warned = true;
			wlog(lvl::warn, "Sound: %s; the sound toggles do nothing.", hw);
		}
	}
	bool queued = false;
	bool paused_any = false;
	for (int c = 0; c < 3; ++c)
	{
		const float want = ms_want_factor(c);
		bool ok = false;
		const float live = snd_live(sc0, c, ok);
		snd::Cat &k = g_snd_cat[c];
		if (now < g_snd_fail_until[c])
			continue;
		bool busy = false;
		EnterCriticalSection(&g_snd_lock);
		busy = g_snd_req[c].pending;
		LeaveCriticalSection(&g_snd_lock);
		if (busy)
			continue;
		const snd::Act a = snd::decide(k, want, live, ok, now, can);
		if (a == snd::kPause)
		{
			snprintf(g_snd_last, sizeof(g_snd_last), "Sound: paused 15 s while the game's audio options are open (the %s level was reset 3 times in 10 s).", kSnd[c].name);
			g_snd_level = 1;
			wlog(lvl::info, "%s", g_snd_last);
		}
		if (k.paused_until && now < k.paused_until)
			paused_any = true;
		if (a != snd::kSend && a != snd::kResend)
			continue;
		if (a == snd::kResend && !k.episode_logged)
		{
			k.episode_logged = true;
			snprintf(g_snd_last, sizeof(g_snd_last), "Sound: the game reset the %s level (Options menu or settings reload); applying %.0f %% again.", kSnd[c].name, want * 100.0f);
			wlog(lvl::info, "%s", g_snd_last);
		}
		EnterCriticalSection(&g_snd_lock);
		SndReq &r = g_snd_req[c];
		r.pending = true;
		r.done = false;
		r.resend = a == snd::kResend;
		r.f = want;
		r.sc = sc0;
		r.why[0] = 0;
		LeaveCriticalSection(&g_snd_lock);
		snd::sent(k, want, now, a == snd::kResend);
		queued = true;
	}
	if (queued)
		InterlockedExchange(&g_snd_live, 1);
	if (can)
	{
		float f[3], o[3];
		for (int c = 0; c < 3; ++c)
		{
			bool ok = false;
			f[c] = snd_live(sc0, c, ok);
			if (!ok)
				f[c] = NAN;
			o[c] = snd_option(c);
		}
		snprintf(g_snd_status, sizeof(g_snd_status), "Sound: music %.0f %% (Options %.0f %%), effects %.0f %% (Options %.0f %%), voice %.0f %% (Options %.0f %%)%s",
			f[0] * 100.0f, o[0] * 100.0f, f[1] * 100.0f, o[1] * 100.0f, f[2] * 100.0f, o[2] * 100.0f,
			paused_any ? "; paused while the game's audio options are open" : "");
	}
}

// =================================================================================================================================
// 2. Depth-stencil tracking (feature B) and the event timeline (probe M2): ReShade add-on events
// =================================================================================================================================
static volatile LONG g_st_live = 0;      // self-test frames are being counted
static volatile LONG g_m2_live = 0;      // probe M2 records events
static volatile LONG g_ds_spin = 0;
struct DsRes { uint64_t res; uint32_t type, w, h, fmt, samples, usage, frame; };
struct DsView { uint64_t view, res; };
struct DsStat { uint64_t view; uint32_t binds, clears, depth_clears, draws; uint64_t verts; float last_depth; };
static DsRes g_ds_res[64];
static int g_ds_res_n = 0;
static DsView g_ds_view[64];
static int g_ds_view_n = 0;
static long g_ds_dropped = 0, g_ds_created = 0, g_ds_destroyed = 0;
static uint32_t g_ms_frame = 0;            // present frames since the add-on loaded (render side)
static DsStat g_ds_frame[32], g_ds_sum[32];
static int g_ds_frame_n = 0, g_ds_sum_n = 0;
static uint64_t g_cur_dsv = 0;
static uint32_t g_draws_nodsv_frame = 0, g_draws_nodsv_sum = 0;
static unsigned g_ds_frames = 0;           // frames folded into the sums
static bool g_ms_events = false;           // the per-frame events are registered (first self-test / input test / M2)
static bool g_ms_res_events = false;       // the resource-table events are registered (AddonInit)

static void ds_lock()
{
	while (InterlockedExchange(&g_ds_spin, 1))
		YieldProcessor();
}
static void ds_unlock() { InterlockedExchange(&g_ds_spin, 0); }

// M2: ordered events of 2 frames (fixed array; formatted in 'present' after the second frame)
struct M2Ev { uint8_t kind; uint64_t a, b; uint32_t n; float f; uint32_t u; };
enum { M2_BIND = 1, M2_CLEAR = 2, M2_DRAW = 3, M2_PRESENT = 4 };
static M2Ev g_m2_ev[4000];
int g_m2_n = 0;
static long g_m2_lost = 0;
static void m2_push(uint8_t k, uint64_t a, uint64_t b, uint32_t n, float f, uint32_t u)
{
	if (g_m2_n >= 4000)
	{
		++g_m2_lost;
		return;
	}
	g_m2_ev[g_m2_n++] = { k, a, b, n, f, u };
}

static DsStat *ds_stat(uint64_t view)
{
	for (int i = 0; i < g_ds_frame_n; ++i)
		if (g_ds_frame[i].view == view)
			return &g_ds_frame[i];
	if (g_ds_frame_n >= 32)
		return nullptr;
	g_ds_frame[g_ds_frame_n] = DsStat{ view, 0, 0, 0, 0, 0, NAN };
	return &g_ds_frame[g_ds_frame_n++];
}

static void ms_on_init_resource(reshade::api::device *, const reshade::api::resource_desc &d, const reshade::api::subresource_data *,
	reshade::api::resource_usage, reshade::api::resource r)
{
	const uint32_t usage = (uint32_t)d.usage, type = (uint32_t)d.type;
	if (!(usage & 0x30) || (type != 3 && type != 5))
		return;
	ds_lock();
	int i = 0;
	while (i < g_ds_res_n && g_ds_res[i].res != r.handle)
		++i;
	if (i == g_ds_res_n)
	{
		if (g_ds_res_n < 64)
			++g_ds_res_n;
		else
		{
			++g_ds_dropped;
			ds_unlock();
			return;
		}
	}
	g_ds_res[i] = DsRes{ r.handle, type, d.texture.width, d.texture.height, (uint32_t)d.texture.format, d.texture.samples, usage, g_ms_frame };
	++g_ds_created;
	ds_unlock();
}
static void ms_on_destroy_resource(reshade::api::device *, reshade::api::resource r)
{
	ds_lock();
	for (int i = 0; i < g_ds_res_n; ++i)
		if (g_ds_res[i].res == r.handle)
		{
			g_ds_res[i] = g_ds_res[--g_ds_res_n];
			++g_ds_destroyed;
			break;
		}
	for (int i = 0; i < g_ds_view_n; ++i)
		if (g_ds_view[i].res == r.handle)
			g_ds_view[i--] = g_ds_view[--g_ds_view_n];
	ds_unlock();
}
static void ms_on_init_view(reshade::api::device *, reshade::api::resource r, reshade::api::resource_usage usage, const reshade::api::resource_view_desc &,
	reshade::api::resource_view v)
{
	if ((uint32_t)usage != 0x30)
		return;
	ds_lock();
	int i = 0;
	while (i < g_ds_view_n && g_ds_view[i].view != v.handle)
		++i;
	if (i == g_ds_view_n && g_ds_view_n < 64)
		++g_ds_view_n;
	if (i < g_ds_view_n)
		g_ds_view[i] = DsView{ v.handle, r.handle };
	ds_unlock();
}
static void ms_on_bind_rt_ds(reshade::api::command_list *, uint32_t count, const reshade::api::resource_view *rtvs, reshade::api::resource_view dsv)
{
	const bool st = InterlockedCompareExchange(&g_st_live, 0, 0) != 0, m2 = InterlockedCompareExchange(&g_m2_live, 0, 0) != 0;
	if (!st && !m2)
		return;
	g_cur_dsv = dsv.handle;
	if (DsStat *k = dsv.handle ? ds_stat(dsv.handle) : nullptr)
		++k->binds;
	if (m2)
		m2_push(M2_BIND, dsv.handle, (count && rtvs) ? rtvs[0].handle : 0, count, 0.0f, 0);
}
static bool ms_on_clear_ds(reshade::api::command_list *, reshade::api::resource_view dsv, const float *depth, const uint8_t *stencil, uint32_t rect_count,
	const reshade::api::rect *)
{
	const bool st = InterlockedCompareExchange(&g_st_live, 0, 0) != 0, m2 = InterlockedCompareExchange(&g_m2_live, 0, 0) != 0;
	if (!st && !m2)
		return false;
	if (DsStat *k = ds_stat(dsv.handle))
	{
		++k->clears;
		if (depth)
			++k->depth_clears, k->last_depth = *depth;
	}
	if (m2)
		m2_push(M2_CLEAR, dsv.handle, depth ? 1 : 0, rect_count, depth ? *depth : NAN, stencil ? *stencil | 0x100u : 0);
	return false;
}
static void ms_count_draw(uint64_t verts)
{
	const bool st = InterlockedCompareExchange(&g_st_live, 0, 0) != 0, m2 = InterlockedCompareExchange(&g_m2_live, 0, 0) != 0;
	if (!st && !m2)
		return;
	if (!g_cur_dsv)
		++g_draws_nodsv_frame;
	else if (DsStat *k = ds_stat(g_cur_dsv))
		++k->draws, k->verts += verts;
	if (m2)
	{
		if (g_m2_n && g_m2_ev[g_m2_n - 1].kind == M2_DRAW && g_m2_ev[g_m2_n - 1].a == g_cur_dsv)
			++g_m2_ev[g_m2_n - 1].n, g_m2_ev[g_m2_n - 1].b += verts;
		else
			m2_push(M2_DRAW, g_cur_dsv, verts, 1, 0.0f, 0);
	}
}
static bool ms_on_draw(reshade::api::command_list *, uint32_t vertex_count, uint32_t instance_count, uint32_t, uint32_t)
{
	ms_count_draw((uint64_t)vertex_count * (instance_count ? instance_count : 1));
	return false; // never skip the game's draw
}
static bool ms_on_draw_indexed(reshade::api::command_list *, uint32_t index_count, uint32_t instance_count, uint32_t, int32_t, uint32_t)
{
	ms_count_draw((uint64_t)index_count * (instance_count ? instance_count : 1));
	return false;
}

// the resource row of a depth-stencil view (0 = unknown)
static uint64_t ds_res_of_view(uint64_t view)
{
	for (int i = 0; i < g_ds_view_n; ++i)
		if (g_ds_view[i].view == view)
			return g_ds_view[i].res;
	return 0;
}
static const DsRes *ds_row(uint64_t res)
{
	for (int i = 0; i < g_ds_res_n; ++i)
		if (g_ds_res[i].res == res)
			return &g_ds_res[i];
	return nullptr;
}
static void ds_fold_frame()
{
	for (int i = 0; i < g_ds_frame_n; ++i)
	{
		const DsStat &f = g_ds_frame[i];
		int j = 0;
		while (j < g_ds_sum_n && g_ds_sum[j].view != f.view)
			++j;
		if (j == g_ds_sum_n)
		{
			if (g_ds_sum_n >= 32)
				continue;
			g_ds_sum[g_ds_sum_n++] = DsStat{ f.view, 0, 0, 0, 0, 0, NAN };
		}
		DsStat &s = g_ds_sum[j];
		s.binds += f.binds, s.clears += f.clears, s.depth_clears += f.depth_clears, s.draws += f.draws, s.verts += f.verts;
		if (f.depth_clears)
			s.last_depth = f.last_depth;
	}
	g_draws_nodsv_sum += g_draws_nodsv_frame;
	g_draws_nodsv_frame = 0;
	g_ds_frame_n = 0;
	++g_ds_frames;
}

// =================================================================================================================================
// 3. Self-test state, CPU / GPU timing, depth sample, report, writer thread
// =================================================================================================================================
StState g_st;
bool g_st_box_depth = false, g_st_box_gpu = false, g_st_box_shot = false; // session only, off by default
char g_st_msg[400] = "";
int g_st_level = 0;
char g_st_summary[1600] = "";
char g_st_depth_line[300] = "", g_st_effects_line[300] = "", g_st_sample_line[300] = "", g_st_shot_line[300] = "";
static char g_st_file8[MAX_PATH * 3] = "";
int g_st_depth_level = 0, g_st_effects_level = 0, g_st_sample_level = 0, g_st_shot_level = 0;
static CRITICAL_SECTION g_st_lock;
static bool g_st_lock_ready = false;
static char g_st_shot_path[MAX_PATH * 3] = "";   // reshade_screenshot event (may come from a worker thread): under g_st_lock
static ULONGLONG g_st_shot_at = 0;
static unsigned g_st_runs = 0;
// writer thread
static HANDLE g_st_thread = nullptr;
static std::string g_st_text;
static std::wstring g_st_wpath;
static volatile LONG g_st_wstate = 0;    // 0 idle, 1 writing, 2 written, 3 failed
static DWORD g_st_werr = 0;
static unsigned g_st_lines = 0;
static char g_st_logline[700] = "";
// CPU / GPU timing (render thread events)
static rs::Timing g_tm;
static LARGE_INTEGER g_tm_freq = {}, g_tm_mark = {}, g_tm_begin = {};
static bool g_tm_in = false;
static unsigned g_tm_gen_at_press = 0;
static reshade::api::query_heap g_gpu_heap = { 0 };
static reshade::api::device *g_gpu_dev = nullptr;
static bool g_gpu_tried = false, g_gpu_ok = false, g_gpu_destroy = false;
static uint64_t g_gpu_freq = 0;
static char g_gpu_msg[200] = "";
static unsigned g_gpu_frame = 0;         // begin_effects count of this run
static uint64_t g_gpu_tech[4][66];       // technique handle per slot (slot 0 = begin)
static uint32_t g_gpu_count[4];          // slots written in that frame
static int g_gpu_cur = -1;

static void ms_on_begin_effects(reshade::api::effect_runtime *rt, reshade::api::command_list *cmd, reshade::api::resource_view, reshade::api::resource_view)
{
	if (!InterlockedCompareExchange(&g_st_live, 0, 0) || g_st.phase != 1)
		return;
	QueryPerformanceCounter(&g_tm_begin);
	g_tm_mark = g_tm_begin;
	g_tm_in = true;
	if (!g_st.opt_gpu || !rt)
		return;
	if (!g_gpu_tried)
	{
		g_gpu_tried = true;
		reshade::api::command_queue *q = rt->get_command_queue();
		reshade::api::device *dev = rt->get_device();
		g_gpu_freq = q ? q->get_timestamp_frequency() : 0;
		g_gpu_ok = dev && g_gpu_freq && dev->create_query_heap(reshade::api::query_type::timestamp, 4 * 66, &g_gpu_heap);
		g_gpu_dev = g_gpu_ok ? dev : nullptr;
		snprintf(g_gpu_msg, sizeof(g_gpu_msg), "%s", g_gpu_ok ? "timestamp query heap created" : !g_gpu_freq ? "no timestamp frequency" : "create_query_heap failed");
		g_gpu_frame = 0;
	}
	if (!g_gpu_ok || !cmd)
		return;
	// read back the frame written 3 frames ago (no flush: not ready = skipped)
	if (g_gpu_frame >= 3)
	{
		const int j = (int)((g_gpu_frame - 3) % 4);
		const uint32_t cnt = g_gpu_count[j];
		uint64_t t[66];
		if (cnt >= 2 && g_gpu_dev->get_query_heap_results(g_gpu_heap, reshade::api::query_type::timestamp, (uint32_t)(66 * j), cnt, t, 8))
		{
			for (uint32_t i = 1; i + 1 < cnt; ++i)
				if (rs::TechRow *r = g_tm.row(g_gpu_tech[j][i]))
					r->gpu_ms += (double)(t[i] - t[i - 1]) * 1000.0 / (double)g_gpu_freq, ++r->gpu_n;
			++g_tm.gpu_frames;
		}
		else if (cnt >= 2)
			++g_tm.gpu_not_ready;
	}
	g_gpu_cur = (int)(g_gpu_frame % 4);
	g_gpu_count[g_gpu_cur] = 1;
	g_gpu_tech[g_gpu_cur][0] = 0;
	cmd->end_query(g_gpu_heap, reshade::api::query_type::timestamp, (uint32_t)(66 * g_gpu_cur));
	++g_gpu_frame;
}
static void ms_on_render_technique(reshade::api::effect_runtime *, reshade::api::effect_technique t, reshade::api::command_list *cmd, reshade::api::resource_view,
	reshade::api::resource_view)
{
	if (!InterlockedCompareExchange(&g_st_live, 0, 0) || g_st.phase != 1 || !g_tm_in)
		return;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (g_tm_freq.QuadPart)
		g_tm.add_cpu(t.handle, (double)(now.QuadPart - g_tm_mark.QuadPart) * 1e6 / (double)g_tm_freq.QuadPart);
	g_tm_mark = now;
	if (g_gpu_ok && cmd && g_gpu_cur >= 0 && g_gpu_count[g_gpu_cur] < 65)
	{
		const uint32_t i = g_gpu_count[g_gpu_cur]++;
		g_gpu_tech[g_gpu_cur][i] = t.handle;
		cmd->end_query(g_gpu_heap, reshade::api::query_type::timestamp, (uint32_t)(66 * g_gpu_cur) + i);
	}
}
static void ms_on_finish_effects(reshade::api::effect_runtime *, reshade::api::command_list *cmd, reshade::api::resource_view, reshade::api::resource_view)
{
	if (!InterlockedCompareExchange(&g_st_live, 0, 0) || g_st.phase != 1 || !g_tm_in)
		return;
	g_tm_in = false;
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (g_tm_freq.QuadPart)
		g_tm.total_us += (double)(now.QuadPart - g_tm_begin.QuadPart) * 1e6 / (double)g_tm_freq.QuadPart;
	++g_tm.frames;
	if (g_gpu_ok && cmd && g_gpu_cur >= 0 && g_gpu_count[g_gpu_cur] < 66)
	{
		const uint32_t i = g_gpu_count[g_gpu_cur]++;
		g_gpu_tech[g_gpu_cur][i] = 0;
		cmd->end_query(g_gpu_heap, reshade::api::query_type::timestamp, (uint32_t)(66 * g_gpu_cur) + i);
	}
	g_gpu_cur = -1;
}
static void ms_on_reloaded_effects(reshade::api::effect_runtime *)
{
	g_tm.reloaded(); // technique handles are invalid now
	g_tm_in = false;
}
static void ms_on_screenshot(reshade::api::effect_runtime *, const char *path)
{
	if (!g_st_lock_ready)
		return;
	EnterCriticalSection(&g_st_lock);
	snprintf(g_st_shot_path, sizeof(g_st_shot_path), "%s", path ? path : "");
	g_st_shot_at = ms_now();
	LeaveCriticalSection(&g_st_lock);
}

static void ms_register_frame_events()
{
	if (g_ms_events)
		return;
	g_ms_events = true;
	QueryPerformanceFrequency(&g_tm_freq);
	reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(&ms_on_bind_rt_ds);
	reshade::register_event<reshade::addon_event::clear_depth_stencil_view>(&ms_on_clear_ds);
	reshade::register_event<reshade::addon_event::draw>(&ms_on_draw);
	reshade::register_event<reshade::addon_event::draw_indexed>(&ms_on_draw_indexed);
	reshade::register_event<reshade::addon_event::reshade_begin_effects>(&ms_on_begin_effects);
	reshade::register_event<reshade::addon_event::reshade_render_technique>(&ms_on_render_technique);
	reshade::register_event<reshade::addon_event::reshade_finish_effects>(&ms_on_finish_effects);
	reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(&ms_on_reloaded_effects);
	reshade::register_event<reshade::addon_event::reshade_screenshot>(&ms_on_screenshot);
	wlog(lvl::info, "ReShade self-test: per-frame events registered (depth binds / clears / draws, effects timing, screenshots); they return at once unless a test runs.");
}

// ---------------------------------------------------------------- the native D3D9 objects (rule V: pointer, vtable, module)
static bool ms_d3d9_obj_ok(uintptr_t p, char *why, size_t n)
{
	if (!p || !range_ok(p, 4, false))
		return snprintf(why, n, "pointer 0x%08X not readable", (unsigned)p), false;
	const uintptr_t vt = rdp(p);
	if (!vt || !range_ok(vt, 4 * 40, false))
		return snprintf(why, n, "vtable 0x%08X not readable", (unsigned)vt), false;
	HMODULE m = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(vt), &m) || !m)
		return snprintf(why, n, "vtable 0x%08X is not inside a module", (unsigned)vt), false;
	if (m == g_reshade_module)
		return snprintf(why, n, "%s", "the vtable belongs to ReShade (a wrapper), not to the system d3d9.dll"), false;
	const std::wstring path = module_path(m);
	const size_t k = path.find_last_of(L"\\/");
	const std::wstring name = k == std::wstring::npos ? path : path.substr(k + 1);
	if (_wcsicmp(name.c_str(), L"d3d9.dll") != 0)
		return snprintf(why, n, "the vtable is in %s, not d3d9.dll", ms_u8(name).c_str()), false;
	return true;
}

// ID3DXBuffer, declared here (only the four methods used); the shader compiler is the game's own d3dx9_37.dll [measured imports]
struct WmXBuf
{
	virtual HRESULT __stdcall QueryInterface(REFIID, void **) = 0;
	virtual ULONG __stdcall AddRef() = 0;
	virtual ULONG __stdcall Release() = 0;
	virtual void *__stdcall GetBufferPointer() = 0;
	virtual DWORD __stdcall GetBufferSize() = 0;
};
typedef HRESULT(WINAPI *D3DXCompileShader_t)(LPCSTR, UINT, const void *, void *, LPCSTR, LPCSTR, DWORD, WmXBuf **, WmXBuf **, void **);
static const GUID kIID_Tex9 = { 0x85C31227, 0x3DE5, 0x4F00, { 0x9B, 0x3A, 0xF1, 0x1A, 0xC3, 0x8C, 0x18, 0xB5 } };

// One 16x16 point-sampled pass of the depth texture into an R32F target, read back. Runs inside ReShade's own BeginScene on the
// original device ('present' event [rs d3d9_swapchain.cpp:256]); saves and restores like ReShade's d3d9 state block. 0 = ok.
static int ms_depth_sample(uintptr_t dev_p, uintptr_t tex_p, float out[256], HRESULT &hr, char *why, size_t n)
{
	hr = 0;
	char w2[200];
	if (!ms_d3d9_obj_ok(dev_p, w2, sizeof(w2)))
		return snprintf(why, n, "device: %s", w2), 1;
	if (!ms_d3d9_obj_ok(tex_p, w2, sizeof(w2)))
		return snprintf(why, n, "texture: %s", w2), 1;
	IDirect3DDevice9 *dev = reinterpret_cast<IDirect3DDevice9 *>(dev_p);
	IDirect3DBaseTexture9 *base = reinterpret_cast<IDirect3DBaseTexture9 *>(tex_p);
	if (base->GetType() != D3DRTYPE_TEXTURE)
		return snprintf(why, n, "%s", "the depth resource is not a 2D texture"), 1;
	IDirect3DTexture9 *tex = nullptr;
	if (FAILED(hr = base->QueryInterface(kIID_Tex9, reinterpret_cast<void **>(&tex))) || !tex)
		return snprintf(why, n, "%s", "QueryInterface(IDirect3DTexture9) failed"), 1;
	D3DSURFACE_DESC ld = {};
	hr = tex->GetLevelDesc(0, &ld);
	const DWORD fmt = (DWORD)ld.Format;
	if (FAILED(hr) || !(fmt == 0x5A544E49u || fmt == (DWORD)D3DFMT_R32F || fmt == 0x34324644u /*DF24*/ || fmt == 0x36314644u /*DF16*/ || fmt == 0x5A574152u /*RAWZ*/))
	{
		tex->Release();
		return snprintf(why, n, "format 0x%08lX cannot be read (INTZ, R32F, DF24, DF16 or RAWZ only)", (unsigned long)fmt), 1;
	}
	D3DDEVICE_CREATION_PARAMETERS cp = {};
	if (FAILED(dev->GetCreationParameters(&cp)) || !(cp.BehaviorFlags & (D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MIXED_VERTEXPROCESSING)))
	{
		tex->Release();
		return snprintf(why, n, "%s", "skipped: the device has no hardware vertex processing"), 1;
	}
	// 0.2.0-preview6 review fix: the game asks for flags 0x50 (HARDWARE_VERTEXPROCESSING | PUREDEVICE, ReShade.log). On a pure
	// device the Get* calls for state kept in state blocks (GetViewport in step 3) are not available [inferred from the D3D9 rules],
	// so the sample is skipped with that reason instead of ending at step 3.
	if (cp.BehaviorFlags & D3DCREATE_PUREDEVICE)
	{
		tex->Release();
		return snprintf(why, n, "skipped: pure device, BehaviorFlags 0x%lX (Get* state calls are not available)", (unsigned long)cp.BehaviorFlags), 1;
	}
	// 1. pixel shader
	HMODULE dx = GetModuleHandleW(L"d3dx9_37.dll");
	D3DXCompileShader_t compile = dx ? reinterpret_cast<D3DXCompileShader_t>(reinterpret_cast<void *>(GetProcAddress(dx, "D3DXCompileShader"))) : nullptr;
	if (!compile)
	{
		tex->Release();
		return snprintf(why, n, "%s", "d3dx9_37.dll (D3DXCompileShader) is not loaded"), 1;
	}
	static const char kSrc[] = "sampler2D s0 : register(s0); float4 main(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(s0, uv).rrrr; }";
	WmXBuf *code = nullptr, *err = nullptr;
	hr = compile(kSrc, (UINT)strlen(kSrc), nullptr, nullptr, "main", "ps_2_0", 0, &code, &err, nullptr);
	if (err)
		err->Release();
	IDirect3DPixelShader9 *ps = nullptr;
	if (FAILED(hr) || !code || FAILED(hr = dev->CreatePixelShader(reinterpret_cast<const DWORD *>(code->GetBufferPointer()), &ps)) || !ps)
	{
		if (code)
			code->Release();
		tex->Release();
		return snprintf(why, n, "%s", "the pixel shader could not be made"), 1;
	}
	code->Release();
	// 2. target and read-back surface (made and released in this call)
	IDirect3DTexture9 *rt = nullptr;
	IDirect3DSurface9 *rts = nullptr, *sys = nullptr;
	int step = 0;
	if (FAILED(hr = dev->CreateTexture(16, 16, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &rt, nullptr)) || FAILED(hr = rt->GetSurfaceLevel(0, &rts)) ||
		FAILED(hr = dev->CreateOffscreenPlainSurface(16, 16, D3DFMT_R32F, D3DPOOL_SYSTEMMEM, &sys, nullptr)))
		step = 2;
	// 3. save state (ReShade's own sequence)
	IDirect3DStateBlock9 *sb = nullptr;
	IDirect3DSurface9 *saved_rt[4] = {}, *saved_ds = nullptr;
	D3DVIEWPORT9 saved_vp = {};
	D3DCAPS9 caps = {};
	DWORD nrt = 1;
	bool saved = false;
	if (!step)
	{
		dev->GetDeviceCaps(&caps);
		nrt = caps.NumSimultaneousRTs ? caps.NumSimultaneousRTs : 1;
		if (nrt > 4)
			nrt = 4;
		if (FAILED(hr = dev->CreateStateBlock(D3DSBT_ALL, &sb)) || FAILED(hr = sb->Capture()) || FAILED(hr = dev->GetViewport(&saved_vp)))
			step = 3;
		else
		{
			saved = true;
			for (DWORD i = 0; i < nrt; ++i)
				dev->GetRenderTarget(i, &saved_rt[i]);
			dev->GetDepthStencilSurface(&saved_ds);
		}
	}
	// 4. draw
	if (!step)
	{
		D3DVIEWPORT9 vp = { 0, 0, 16, 16, 0.0f, 1.0f };
		if (FAILED(hr = dev->SetRenderTarget(0, rts)))
			step = 4;
		for (DWORD i = 1; i < nrt && !step; ++i)
			dev->SetRenderTarget(i, nullptr);
		if (!step)
		{
			dev->SetDepthStencilSurface(nullptr);
			dev->SetViewport(&vp);
			dev->SetRenderState(D3DRS_ZENABLE, FALSE);
			dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
			dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
			dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
			dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
			dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
			dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
			dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
			dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
			dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
			dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
			dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
			dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
			dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
			dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
			dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
			dev->SetTexture(0, tex);
			dev->SetVertexShader(nullptr);
			dev->SetPixelShader(ps);
			dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
			const float v[4][6] = { { -0.5f, -0.5f, 0, 1, 0, 0 }, { 15.5f, -0.5f, 0, 1, 1, 0 }, { -0.5f, 15.5f, 0, 1, 0, 1 }, { 15.5f, 15.5f, 0, 1, 1, 1 } };
			if (FAILED(hr = dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(v[0]))))
				step = 4;
		}
	}
	// 5. restore (always, when saved), viewport last
	if (saved)
	{
		dev->SetTexture(0, nullptr);
		sb->Apply();
		for (DWORD i = 0; i < nrt; ++i)
			if (i > 0 || saved_rt[0]) // render target 0 can never be set to NULL
				dev->SetRenderTarget(i, saved_rt[i]);
		dev->SetDepthStencilSurface(saved_ds);
		dev->SetViewport(&saved_vp);
		for (DWORD i = 0; i < nrt; ++i)
			if (saved_rt[i])
				saved_rt[i]->Release();
		if (saved_ds)
			saved_ds->Release();
	}
	if (sb)
		sb->Release();
	// 6. read back
	if (!step)
	{
		D3DLOCKED_RECT lr = {};
		if (FAILED(hr = dev->GetRenderTargetData(rts, sys)) || FAILED(hr = sys->LockRect(&lr, nullptr, D3DLOCK_READONLY)))
			step = 6;
		else
		{
			for (int y = 0; y < 16; ++y)
				memcpy(out + y * 16, reinterpret_cast<const uint8_t *>(lr.pBits) + y * lr.Pitch, 16 * sizeof(float));
			sys->UnlockRect();
		}
	}
	if (sys)
		sys->Release();
	if (rts)
		rts->Release();
	if (rt)
		rt->Release();
	ps->Release();
	tex->Release();
	if (step)
		snprintf(why, n, "sampling failed at step %d, hr 0x%08lX", step, (unsigned long)hr);
	return step;
}

// ---------------------------------------------------------------- render side of 'present' (on_present): frames of the run, M2
probe::File g_m2_file;
bool g_m2_want = false, g_m2_run = false;
static int g_m2_presents = 0;
static void m2_finish();

static uint64_t ms_depth_target()
{
	if (g_st.depth_tex)
		return g_st.depth_tex;
	// the INTZ row that can be sampled with the most draws in the last frame
	uint64_t best = 0;
	uint32_t best_draws = 0;
	for (int i = 0; i < g_ds_res_n; ++i)
	{
		const DsRes &r = g_ds_res[i];
		if (r.fmt != 0x5A544E49u || !(r.usage & 0xC0))
			continue;
		uint32_t draws = 0;
		for (int k = 0; k < g_ds_sum_n; ++k)
			if (ds_res_of_view(g_ds_sum[k].view) == r.res)
				draws += g_ds_sum[k].draws;
		if (!best || draws > best_draws)
			best = r.res, best_draws = draws;
	}
	return best;
}

void ms_on_present(reshade::api::command_queue *q)
{
	++g_ms_frame;
	if (g_gpu_destroy && g_gpu_dev && g_gpu_ok)
	{
		g_gpu_dev->destroy_query_heap(g_gpu_heap);
		g_gpu_ok = false;
		g_gpu_dev = nullptr;
		g_gpu_heap.handle = 0;
	}
	g_gpu_destroy = false;
	const bool st = InterlockedCompareExchange(&g_st_live, 0, 0) != 0 && g_st.phase == 1;
	if (st || InterlockedCompareExchange(&g_m2_live, 0, 0))
	{
		ds_fold_frame();
		g_cur_dsv = 0;
	}
	if (st)
	{
		++g_st.frames_done;
		if (g_st.opt_depth && !g_st.sampled && g_st.frames_done == 60)
		{
			g_st.sampled = true;
			const uint64_t t = ms_depth_target();
			reshade::api::device *dev = q ? q->get_device() : nullptr;
			if (!t)
				g_st.sample_step = 1, snprintf(g_st.sample_why, sizeof(g_st.sample_why), "%s", "no shader-readable depth buffer");
			else if (!dev)
				g_st.sample_step = 1, snprintf(g_st.sample_why, sizeof(g_st.sample_why), "%s", "no device in the present event");
			else
				g_st.sample_step = ms_depth_sample((uintptr_t)dev->get_native(), (uintptr_t)(t & ~1ull), g_st.sample, g_st.sample_hr, g_st.sample_why, sizeof(g_st.sample_why));
			wlog(g_st.sample_step ? lvl::warn : lvl::info, "ReShade self-test: depth sample %s%s.", g_st.sample_step ? "not taken: " : "taken (16x16)",
				g_st.sample_step ? g_st.sample_why : "");
		}
		if (--g_st.frames_left <= 0)
		{
			g_st.phase = 2;
			if (!g_m2_run)
				InterlockedExchange(&g_st_live, 0);
			if (g_gpu_ok)
				g_gpu_destroy = true; // next present (render thread)
			snprintf(g_st_msg, sizeof(g_st_msg), "%s", "Self-test: frames counted; writing the report (keep this window open)...");
		}
	}
	if (g_m2_run)
	{
		m2_push(M2_PRESENT, 0, 0, 0, 0.0f, 0);
		if (++g_m2_presents >= 2) // started in the game step of a present: 2 more presents = 2 whole frames
			m2_finish();
	}
}

// ---------------------------------------------------------------- the report (overlay callback: needs the effect runtime)
typedef bool (*RsGetConfig_t)(void *, reshade::api::effect_runtime *, const char *, const char *, char *, size_t *);
typedef void (*RsGetBase_t)(char *, size_t *);
static bool ms_cfg(const char *sec, const char *key, std::string &out)
{
	out.clear();
	RsGetConfig_t f = g_reshade_module ? reinterpret_cast<RsGetConfig_t>(reinterpret_cast<void *>(GetProcAddress(g_reshade_module, "ReShadeGetConfigValue"))) : nullptr;
	if (!f)
		return false;
	char b[2048];
	size_t n = sizeof(b);
	b[0] = 0;
	if (!f(g_addon_module, nullptr, sec, key, b, &n))
		return false;
	b[sizeof(b) - 1] = 0;
	out = b;
	return true;
}
static std::string ms_base_path()
{
	RsGetBase_t f = g_reshade_module ? reinterpret_cast<RsGetBase_t>(reinterpret_cast<void *>(GetProcAddress(g_reshade_module, "ReShadeGetBasePath"))) : nullptr;
	char b[MAX_PATH * 3];
	size_t n = sizeof(b);
	b[0] = 0;
	if (f)
		f(b, &n);
	b[sizeof(b) - 1] = 0;
	return b;
}

struct Txt
{
	std::string s;
	unsigned lines = 0;
	void add(const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)))
	{
		char b[2048];
		va_list a;
		va_start(a, fmt);
		vsnprintf(b, sizeof(b), fmt, a);
		va_end(a);
		s += b;
		s += "\r\n";
		++lines;
	}
	void raw(const std::string &l)
	{
		s += l;
		s += "\r\n";
		++lines;
	}
};

struct TechInfo { uint64_t h; char name[128], effect[160]; bool on; };
struct TechCtx { std::vector<TechInfo> v; };
static void ms_tech_cb(reshade::api::effect_runtime *rt, reshade::api::effect_technique t, void *u)
{
	TechCtx *c = static_cast<TechCtx *>(u);
	if (!c || c->v.size() >= 512)
		return;
	TechInfo i = {};
	i.h = t.handle;
	size_t n = sizeof(i.name);
	rt->get_technique_name(t, i.name, &n);
	i.name[sizeof(i.name) - 1] = 0;
	n = sizeof(i.effect);
	rt->get_technique_effect_name(t, i.effect, &n);
	i.effect[sizeof(i.effect) - 1] = 0;
	i.on = rt->get_technique_state(t);
	c->v.push_back(i);
}
struct TexCtx { uint64_t depth_srv; int vars, depth_vars; char first[160]; };
static void ms_tex_cb(reshade::api::effect_runtime *rt, reshade::api::effect_texture_variable v, void *u)
{
	TexCtx *c = static_cast<TexCtx *>(u);
	if (!c)
		return;
	++c->vars;
	char name[160];
	size_t n = sizeof(name);
	name[0] = 0;
	rt->get_texture_variable_name(v, name, &n);
	name[sizeof(name) - 1] = 0;
	const size_t L = strlen(name);
	if (L < 14 || strcmp(name + L - 14, "DepthBufferTex") != 0)
		return;
	++c->depth_vars;
	reshade::api::resource_view srv = { 0 }, srgb = { 0 };
	rt->get_texture_binding(v, &srv, &srgb);
	if (!c->depth_srv && srv.handle)
	{
		c->depth_srv = srv.handle & ~1ull;
		snprintf(c->first, sizeof(c->first), "%s", name);
	}
}

// the DEPTH binding effects see now (0 = none)
static uint64_t ms_depth_binding(reshade::api::effect_runtime *rt, TexCtx &c)
{
	memset(&c, 0, sizeof(c));
	if (rt)
		rt->enumerate_texture_variables(nullptr, &ms_tex_cb, &c);
	return c.depth_srv;
}

static int ms_count_fx(const std::wstring &dir, bool rec, int depth, std::vector<std::string> &names, int &n)
{
	if (n >= 2000)
		return n;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
	if (h == INVALID_HANDLE_VALUE)
		return n;
	do
	{
		const std::wstring nm = fd.cFileName;
		if (nm == L"." || nm == L"..")
			continue;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
		{
			if (rec && depth < 4)
				ms_count_fx(dir + L"\\" + nm, rec, depth + 1, names, n);
		}
		else if (nm.size() > 3 && !_wcsicmp(nm.c_str() + nm.size() - 3, L".fx") && n < 2000)
		{
			names.push_back(ms_u8(nm));
			++n;
		}
	} while (FindNextFileW(h, &fd) && n < 2000);
	FindClose(h);
	return n;
}

static bool ms_read_tail(const std::wstring &p, size_t max, std::string &out, DWORD &err)
{
	out.clear();
	err = 0;
	HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return err = GetLastError(), false;
	LARGE_INTEGER sz;
	uint64_t n = GetFileSizeEx(h, &sz) ? (uint64_t)sz.QuadPart : 0;
	if (n > max)
	{
		LARGE_INTEGER to;
		to.QuadPart = (LONGLONG)(n - max);
		SetFilePointerEx(h, to, nullptr, FILE_BEGIN);
		n = max;
	}
	out.resize((size_t)n);
	size_t got = 0;
	while (got < out.size())
	{
		DWORD r = 0;
		if (!ReadFile(h, &out[got], (DWORD)(out.size() - got), &r, nullptr) || !r)
			break;
		got += r;
	}
	out.resize(got);
	CloseHandle(h);
	return true;
}

// the camera's clip planes (MasterRA camera +0x138 near, +0x13C far) [code]; false when not readable / not sane
static bool ms_camera_clip(float &nr, float &fr)
{
	const uintptr_t cam = rdp(rdp(game::kMasterRA) + game::kMR_Camera);
	nr = cam ? rdf(cam + game::kCam_Near138, NAN) : NAN;
	fr = cam ? rdf(cam + game::kCam_FarClip, NAN) : NAN;
	return nr >= 0.001f && nr <= 10.0f && fr >= 1.0f && fr <= 1e6f && fr > nr;
}

static DWORD WINAPI ms_writer_proc(LPVOID)
{
	HANDLE h = CreateFileW(g_st_wpath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	bool ok = h != INVALID_HANDLE_VALUE;
	DWORD e = ok ? 0 : GetLastError();
	if (ok)
	{
		DWORD w = 0;
		ok = WriteFile(h, g_st_text.data(), (DWORD)g_st_text.size(), &w, nullptr) && w == g_st_text.size();
		if (!ok)
			e = GetLastError();
		FlushFileBuffers(h);
		CloseHandle(h);
	}
	g_st_werr = e;
	InterlockedExchange(&g_st_wstate, ok ? 2 : 3); // full barrier: path / error complete before the state
	return 0;
}

static std::wstring ms_reports_dir()
{
	std::wstring d = probe::addon_dir_w(g_addon_module);
	if (d.empty())
		return d;
	d += L"watchmen_menu_reports";
	CreateDirectoryW(d.c_str(), nullptr);
	return d;
}

InTest g_it;
int g_it_level = 0;
static bool ms_kb_ok(uintptr_t &kb)
{
	kb = rdp(game::kKeyboardObj);
	return g_kb_sig_ok && kb && rdp(kb) == game::kKeyboardVtbl && range_ok(kb + game::kKb_State, 256, false);
}

static void ms_build_report(reshade::api::effect_runtime *rt);
static void ms_report_finish_log();

// =================================================================================================================================
// 4. Probe M1 (audio groups) and probe M2 (depth timeline): game / render side
// =================================================================================================================================
probe::File g_m1_file;
bool g_m1_req = false, g_m1_run = false;
static int g_m1_frames = 0, g_m1_samples = 0;

static void m1_group(probe::File &f, const char *label, uintptr_t e, const uintptr_t *named, const char *const *names)
{
	char tn[64] = "", nm[64] = "";
	ov_type_name(e, tn, sizeof(tn));
	const uintptr_t np = rdp(e + game::kEntName);
	if (np)
		rd_cstr(np, nm, sizeof(nm));
	const float vol = rdf(e + game::kSG_Volume, NAN);
	const uintptr_t ll = e + game::kSG_LowLevel;
	const uintptr_t par_ll = rdp(ll + game::kSGLL_Parent);
	const uintptr_t par = par_ll ? par_ll - game::kSG_LowLevel : 0;
	const char *pname = "?";
	if (!par)
		pname = "none";
	for (int k = 0; k < 12 && par; ++k)
		if (named[k] == par)
			pname = names[k];
	probe::line(f, "  %-22s entity 0x%08X type '%s' name '%s' (raw 0x%08X) volume +0x9C %.4f | low-level target %.4f current %.4f rate %.4f | parent 0x%08X (%s)",
		label, (unsigned)e, tn, nm, (unsigned)np, vol, rdf(ll + game::kSGLL_Target, NAN), rdf(ll + game::kSGLL_Current, NAN), rdf(ll + game::kSGLL_Rate, NAN),
		(unsigned)par, pname);
}
static void m1_sample(probe::File &f, const char *when)
{
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	probe::line(f, "== sample %s (game frame %u)", when, fr);
	const uintptr_t lib = rdp(game::kSoundLib), libm = members_of(lib);
	const uintptr_t sc = rdp(libm + game::kSL_SoundCtrl), m = members_of(sc);
	char tn[64] = "";
	ov_type_name(sc, tn, sizeof(tn));
	probe::line(f, "SoundLib [0x%08X] = 0x%08X, members 0x%08X; SoundCtrl entity 0x%08X type '%s', members 0x%08X", (unsigned)game::kSoundLib, (unsigned)lib,
		(unsigned)libm, (unsigned)sc, tn, (unsigned)m);
	if (!m)
		return;
	probe::line(f, "factors: master +0x90 %.4f, effects +0x94 %.4f, music +0x98 %.4f, voice +0x9C %.4f; damp +0x08 %.4f +0x0C %.4f +0x10 %.4f",
		rdf(m + game::kSC_FactorMaster, NAN), rdf(m + game::kSC_FactorEffects, NAN), rdf(m + game::kSC_FactorMusic, NAN), rdf(m + game::kSC_FactorVoice, NAN),
		rdf(m + game::kSC_DampA, NAN), rdf(m + game::kSC_DampB, NAN), rdf(m + game::kSC_DampC, NAN));
	for (uint32_t o = 0; o <= 0xA0; o += 4)
	{
		uint32_t u = 0;
		float fl = NAN;
		const bool ok = rd(m + o, u);
		memcpy(&fl, &u, 4);
		probe::line(f, "  members +0x%02X: %s0x%08X  %g", o, ok ? "" : "(unreadable) ", u, ok ? fl : NAN);
	}
	static const char *const kNames[12] = { "+0x28 master", "+0x2C menu master", "+0x30 effects", "+0x34 menu effects", "+0x38 processed effects",
		"+0x3C voice", "+0x40 menu voice", "+0x44 processed voice", "+0x48 music", "+0x4C menu music", "+0x50 enemy voices", "+0x54 processor effects" };
	uintptr_t named[12];
	for (int k = 0; k < 12; ++k)
		named[k] = rdp(m + 0x28 + 4 * (uint32_t)k);
	probe::line(f, "named groups (parent = [e+0x58] - 0x58, matched to these names):");
	for (int k = 0; k < 12; ++k)
		if (named[k])
			m1_group(f, kNames[k], named[k], named, kNames);
		else
			probe::line(f, "  %-22s (null)", kNames[k]);
	uintptr_t gl[64];
	const uintptr_t L = rdp(m + game::kSC_GroupList);
	const int n = list_read(L, gl, 64);
	probe::line(f, "_esoundgrouplist +0x24 = 0x%08X: %d entr%s (count word %d)", (unsigned)L, n, n == 1 ? "y" : "ies", list_count(L));
	for (int i = 0; i < n; ++i)
	{
		char lab[24];
		snprintf(lab, sizeof(lab), "list[%d]", i);
		m1_group(f, lab, gl[i], named, kNames);
	}
	const uintptr_t gsc = rdp(members_of(rdp(game::kGameStateLib)) + game::kGSL_GameStateCtrl), gm = members_of(gsc);
	const uintptr_t ss = gm ? members_of(rdp(gm + game::kGSC_Settings)) : 0;
	probe::line(f, "SettingsState members 0x%08X: master +0x18 %.4f, effects +0x1C %.4f, voice +0x20 %.4f, music +0x24 %.4f", (unsigned)ss,
		ss ? rdf(ss + game::kSS_Master, NAN) : NAN, ss ? rdf(ss + game::kSS_Effects, NAN) : NAN, ss ? rdf(ss + game::kSS_Voice, NAN) : NAN,
		ss ? rdf(ss + game::kSS_Music, NAN) : NAN);
	const uintptr_t dl = gm ? rdp(gm + game::kGSC_DirtyList) : 0;
	const uintptr_t st = dl ? rdp(dl + game::kListStorage) : 0, arr = st ? rdp(st + 4) : 0;
	uint32_t cw = 0, e0 = 0;
	if (dl)
		rd(dl + game::kListCount, cw);
	if (arr)
		rd(arr, e0);
	probe::line(f, "GameStateCtrl _tisdirtylist +0x10 = 0x%08X: count word 0x%08X, storage 0x%08X, array 0x%08X, element 0 = 0x%08X (non-zero: the game will save SETTINGS.kpw)",
		(unsigned)dl, cw, (unsigned)st, (unsigned)arr, e0);
	probe::line(f, "add-on: wanted music %.2f effects %.2f voice %.2f; last sent %.2f / %.2f / %.2f; sends %ld", ms_want_factor(0), ms_want_factor(1), ms_want_factor(2),
		g_snd_cat[0].sent, g_snd_cat[1].sent, g_snd_cat[2].sent, (long)g_snd_sends);
}
static void m1_present()
{
	if (g_m1_req && !g_m1_run)
	{
		g_m1_req = false;
		char err[400] = "", hdr[600], tb[40];
		ms_stamp(tb, sizeof(tb), false);
		uint32_t fr = 0;
		rd(game::kFrameCounter, fr);
		snprintf(hdr, sizeof(hdr), "watchmen_menu " WM_VERSION " probe audio v1 %s frame %u\r\n# read only: SoundLib / SoundCtrl / sound groups / SettingsState / "
			"_tisdirtylist, sampled now, 2 frames later and 60 frames later. Toggle 'Music off' during the probe to see the factor reach the groups.", tb, fr);
		if (!probe::open(g_m1_file, g_addon_module, "audio", 3000, hdr, err, sizeof(err)))
		{
			wlog(lvl::warn, "Probe audio: not started (%s).", err);
			return;
		}
		g_m1_run = true;
		g_m1_frames = 0;
		g_m1_samples = 0;
		wlog(lvl::info, "Probe audio: started (3 samples: now, +2 frames, +60 frames).");
	}
	if (!g_m1_run)
		return;
	const int at[3] = { 0, 2, 60 };
	static const char *const kWhen[3] = { "now", "2 frames later", "60 frames later" };
	if (g_m1_samples < 3 && g_m1_frames == at[g_m1_samples])
	{
		m1_sample(g_m1_file, kWhen[g_m1_samples]);
		++g_m1_samples;
	}
	++g_m1_frames;
	if (g_m1_samples >= 3)
	{
		g_m1_run = false;
		const int n = g_m1_file.lines;
		probe::close(g_m1_file);
		wlog(lvl::info, "Probe audio: finished, %d lines, file %s.", n, g_m1_file.last8);
	}
}

static void m2_start()
{
	char err[400] = "", hdr[600], tb[40];
	ms_stamp(tb, sizeof(tb), false);
	uint32_t fr = 0;
	rd(game::kFrameCounter, fr);
	snprintf(hdr, sizeof(hdr), "watchmen_menu " WM_VERSION " probe depth_timeline v1 %s frame %u\r\n# read only: ReShade's add-on events of 2 whole frames, in order: "
		"bind (depth-stencil view, render target 0), clear (depth value, stencil), draw bursts per depth-stencil view, present; then the depth-stencil table.", tb, fr);
	if (!probe::open(g_m2_file, g_addon_module, "depth_timeline", 4200, hdr, err, sizeof(err)))
	{
		g_m2_want = false;
		wlog(lvl::warn, "Probe depth_timeline: not started (%s).", err);
		return;
	}
	ms_register_frame_events();
	g_m2_n = 0;
	g_m2_lost = 0;
	g_m2_presents = 0;
	g_m2_run = true;
	InterlockedExchange(&g_m2_live, 1);
	wlog(lvl::info, "Probe depth_timeline: started (2 frames).");
}
static void m2_finish()
{
	InterlockedExchange(&g_m2_live, 0);
	g_m2_run = false;
	g_m2_want = false;
	if (g_st.phase != 1)
		InterlockedExchange(&g_st_live, 0);
	probe::File &f = g_m2_file;
	int frame = 0;
	for (int i = 0; i < g_m2_n; ++i)
	{
		const M2Ev &e = g_m2_ev[i];
		char rb[64];
		const DsRes *r = ds_row(ds_res_of_view(e.a));
		if (r)
			snprintf(rb, sizeof(rb), " (%ux%u %s)", r->w, r->h, rs::format_name(r->fmt) ? rs::format_name(r->fmt) : "?");
		else
			rb[0] = 0;
		bool more = true;
		switch (e.kind)
		{
		case M2_BIND: more = probe::line(f, "bind dsv=0x%08X%s rt0=0x%08X count %u", (unsigned)e.a, rb, (unsigned)e.b, e.n); break;
		case M2_CLEAR:
			more = probe::line(f, "clear dsv=0x%08X%s depth=%s%.6f stencil=%s%u rects=%u", (unsigned)e.a, rb, e.b ? "" : "(none) ", e.b ? e.f : 0.0f,
				(e.u & 0x100) ? "" : "(none) ", e.u & 0xFF, e.n);
			break;
		case M2_DRAW: more = probe::line(f, "draws %u verts %llu dsv=0x%08X%s", e.n, (unsigned long long)e.b, (unsigned)e.a, rb); break;
		case M2_PRESENT: more = probe::line(f, "present (end of frame %d)", frame++); break;
		}
		if (!more)
			break;
	}
	probe::line(f, "events %d, lost %ld (array full)", g_m2_n, g_m2_lost);
	probe::line(f, "depth-stencil resources (%d, created %ld, destroyed %ld, dropped %ld):", g_ds_res_n, g_ds_created, g_ds_destroyed, g_ds_dropped);
	ds_lock();
	for (int i = 0; i < g_ds_res_n; ++i)
	{
		const DsRes &r = g_ds_res[i];
		char ft[40];
		rs::format_text(r.fmt, ft, sizeof(ft));
		probe::line(f, "  res 0x%08X %s %ux%u %s samples %u usage 0x%X created at frame %u", (unsigned)r.res, r.type == 5 ? "surface" : "texture_2d", r.w, r.h, ft,
			r.samples, r.usage, r.frame);
	}
	for (int i = 0; i < g_ds_view_n; ++i)
		probe::line(f, "  view 0x%08X -> res 0x%08X", (unsigned)g_ds_view[i].view, (unsigned)g_ds_view[i].res);
	ds_unlock();
	const int n = f.lines;
	probe::close(f);
	wlog(lvl::info, "Probe depth_timeline: finished, %d lines, file %s.", n, f.last8);
}

// =================================================================================================================================
// 5. Self-test start / report
// =================================================================================================================================
static bool ms_api_ok(reshade::api::effect_runtime *rt, char *why, size_t n)
{
	if (!rt)
		return snprintf(why, n, "%s", "the ReShade runtime is not available in this window"), false;
	reshade::api::device *dev = rt->get_device();
	if (!dev)
		return snprintf(why, n, "%s", "the ReShade runtime has no device"), false;
	const uint32_t api = rs_api_get_api(dev);
	if (api != 0x9000)
		return snprintf(why, n, "the ReShade API answered get_api() = 0x%X (expected 0x9000 = d3d9)", api), false;
	return true;
}

void ms_selftest_start(reshade::api::effect_runtime *rt)
{
	char why[300];
	if (g_st.phase == 1 || g_st.phase == 2 || g_st.phase == 3)
		return;
	if (!ms_api_ok(rt, why, sizeof(why)))
	{
		g_st.phase = 5;
		snprintf(g_st_msg, sizeof(g_st_msg), "ReShade self-test: stopped, %s.", why);
		g_st_level = 2;
		wlog(lvl::error, "%s", g_st_msg);
		return;
	}
	ms_register_frame_events();
	g_st = StState();
	g_st.phase = 1;
	g_st.frames_left = 120;
	g_st.opt_depth = g_st_box_depth;
	g_st.opt_gpu = g_st_box_gpu;
	g_st.opt_shot = g_st_box_shot;
	g_st.started = ms_now();
	TexCtx tc;
	g_st.depth_tex = ms_depth_binding(rt, tc);
	g_ds_sum_n = 0;
	g_ds_frame_n = 0;
	g_ds_frames = 0;
	g_draws_nodsv_sum = g_draws_nodsv_frame = 0;
	g_tm.reset();
	g_tm_gen_at_press = g_tm.gen;
	g_tm_in = false;
	g_gpu_tried = g_gpu_ok = false;
	g_gpu_frame = 0;
	g_gpu_cur = -1;
	g_st_depth_line[0] = g_st_effects_line[0] = g_st_sample_line[0] = g_st_shot_line[0] = 0;
	if (g_st.opt_shot)
	{
		EnterCriticalSection(&g_st_lock);
		g_st_shot_path[0] = 0;
		g_st_shot_at = 0;
		LeaveCriticalSection(&g_st_lock);
		g_st.shot_req = true;
		g_st.shot_req_at = ms_now();
		rt->save_screenshot("WatchmenMenuTest");
	}
	++g_st_runs;
	InterlockedExchange(&g_st_live, 1);
	snprintf(g_st_msg, sizeof(g_st_msg), "Self-test: running (120 frames%s%s%s)...", g_st.opt_depth ? ", depth sample" : "", g_st.opt_gpu ? ", GPU timing" : "",
		g_st.opt_shot ? ", test screenshot" : "");
	g_st_level = 0;
	wlog(lvl::info, "ReShade self-test: started (%s; depth sample %s, GPU timing %s, test screenshot %s).", "120 frames", g_st.opt_depth ? "on" : "off",
		g_st.opt_gpu ? "on" : "off", g_st.opt_shot ? "on" : "off");
}

static void ms_build_report(reshade::api::effect_runtime *rt)
{
	Txt t;
	char tb[40], b[1200];
	ms_stamp(tb, sizeof(tb), false);
	t.add("Watchmen Menu %s - ReShade compatibility self-test, %s", WM_VERSION, tb);
	t.add("Read only: nothing in ReShade's settings or the game was changed%s.", g_st.opt_depth ? " (the experimental depth sample drew one 16x16 pass into its own target)" : "");
	t.add("Frames counted: %u (%.1f s).", g_ds_frames, (ms_now() - g_st.started) / 1000.0);
	t.add("%s", "");
	// ---- environment
	// ReShade.log: <base path>\ReShade.log, else next to the ReShade dll; the last 2 MiB, shared read (ReShade keeps it open)
	const std::string base = ms_base_path();
	std::wstring logp;
	std::string ltext;
	DWORD lerr = 0;
	{
		const std::wstring c1 = base.empty() ? std::wstring() : rep::join(ms_w(base.c_str()), L"ReShade.log");
		const std::wstring c2 = rep::join(rep::dir_of(module_path(g_reshade_module)), L"ReShade.log");
		if (!c1.empty() && ms_read_tail(c1, 2u << 20, ltext, lerr))
			logp = c1;
		else if (ms_read_tail(c2, 2u << 20, ltext, lerr))
			logp = c2;
	}
	rs::LogResult lr;
	if (!logp.empty())
		lr = rs::parse_log(ltext);
	t.add("== Environment");
	std::string rsver, first;
	{
		std::string head;
		DWORD e = 0;
		const std::wstring rsdir = rep::dir_of(module_path(g_reshade_module));
		if (rep::read_part(rep::join(rsdir, L"ReShade.log"), 8192, false, head, e))
			rsver = rep::reshade_version(head, first);
	}
	if (rsver.empty())
		rsver = lr.version;
	t.add("ReShade: %s, module %s", rsver.empty() ? "(version not found in ReShade.log)" : rsver.c_str(), ms_u8(module_path(g_reshade_module)).c_str());
	t.add("Base path: %s", base.empty() ? "(not reported)" : base.c_str());
	reshade::api::device *dev = rt->get_device();
	const uint32_t api = dev ? rs_api_get_api(dev) : 0;
	uint32_t apiv = 0, drv = 0, ven = 0, did = 0;
	char desc[256] = "";
	if (dev)
	{
		dev->get_property(reshade::api::device_properties::api_version, &apiv);
		dev->get_property(reshade::api::device_properties::driver_version, &drv);
		dev->get_property(reshade::api::device_properties::vendor_id, &ven);
		dev->get_property(reshade::api::device_properties::device_id, &did);
		dev->get_property(reshade::api::device_properties::description, desc);
		desc[sizeof(desc) - 1] = 0;
	}
	t.add("API: 0x%X%s, api_version 0x%X, driver 0x%X, vendor 0x%04X device 0x%04X \"%s\"", api, api == 0x9000 ? " (d3d9)" : "", apiv, drv, ven, did, desc);
	uint32_t bw = 0, bh = 0;
	rt->get_screenshot_width_and_height(&bw, &bh);
	const HWND hwnd = static_cast<HWND>(rt->get_hwnd());
	RECT cr = {};
	if (hwnd)
		GetClientRect(hwnd, &cr);
	t.add("Back buffer: %ux%u, %u buffer(s), current %u, window %p client %ldx%ld", bw, bh, rt->get_back_buffer_count(), rt->get_current_back_buffer_index(),
		(void *)hwnd, (long)(cr.right - cr.left), (long)(cr.bottom - cr.top));
	{
		char w2[200];
		const uintptr_t nd = dev ? (uintptr_t)dev->get_native() : 0;
		if (nd && ms_d3d9_obj_ok(nd, w2, sizeof(w2)))
		{
			IDirect3DDevice9 *d9 = reinterpret_cast<IDirect3DDevice9 *>(nd);
			D3DDEVICE_CREATION_PARAMETERS cp = {};
			d9->GetCreationParameters(&cp);
			IDirect3DSwapChain9 *sc = nullptr;
			D3DPRESENT_PARAMETERS pp = {};
			const bool have_pp = SUCCEEDED(d9->GetSwapChain(0, &sc)) && sc && SUCCEEDED(sc->GetPresentParameters(&pp));
			if (sc)
				sc->Release();
			t.add("Native device: BehaviorFlags 0x%lX (PUREDEVICE %s)", (unsigned long)cp.BehaviorFlags, (cp.BehaviorFlags & D3DCREATE_PUREDEVICE) ? "yes: the depth sample is skipped" : "no");
			if (have_pp)
			{
				t.add("Present parameters: %ux%u format %u, %u back buffer(s), MSAA %u, swap effect %u, windowed %d, auto depth %d (format %u), interval 0x%X",
					pp.BackBufferWidth, pp.BackBufferHeight, (unsigned)pp.BackBufferFormat, pp.BackBufferCount, (unsigned)pp.MultiSampleType, (unsigned)pp.SwapEffect,
					(int)pp.Windowed, (int)pp.EnableAutoDepthStencil, (unsigned)pp.AutoDepthStencilFormat, pp.PresentationInterval);
				t.add("Expected (game code): X8R8G8B8 (22), 1 back buffer, DISCARD (1), no auto depth, no MSAA, flags 0x50");
				if (pp.BackBufferFormat != D3DFMT_X8R8G8B8)
					t.add("  differs: back buffer format %u", (unsigned)pp.BackBufferFormat);
				if (pp.BackBufferCount != 1)
					t.add("  differs: %u back buffers", pp.BackBufferCount);
				if (pp.SwapEffect != D3DSWAPEFFECT_DISCARD)
					t.add("  differs: swap effect %u", (unsigned)pp.SwapEffect);
				if (pp.EnableAutoDepthStencil)
					t.add("%s", "  differs: an automatic depth buffer is on");
				if (pp.MultiSampleType)
					t.add("  differs: MSAA %u", (unsigned)pp.MultiSampleType);
				if (cp.BehaviorFlags != 0x50)
					t.add("  differs: BehaviorFlags 0x%lX", (unsigned long)cp.BehaviorFlags);
			}
		}
		else
			t.add("Native device: not read (%s)", nd ? w2 : "no native pointer");
	}
	char preset[MAX_PATH * 3] = "";
	size_t pn = sizeof(preset);
	rt->get_current_preset_path(preset, &pn);
	preset[sizeof(preset) - 1] = 0;
	const bool fx_on = rt->get_effects_state();
	t.add("Effects: %s; preset %s", fx_on ? "on" : "OFF (toggled off with the effects key)", preset[0] ? preset : "(none)");
	t.add("%s", "");
	// ---- configuration
	t.add("== Configuration (ReShade.ini through ReShade's API)");
	static const char *const kCfg[][2] = {
		{ "GENERAL", "EffectSearchPaths" }, { "GENERAL", "TextureSearchPaths" }, { "GENERAL", "PresetPath" }, { "GENERAL", "PerformanceMode" },
		{ "GENERAL", "SkipLoadingDisabledEffects" }, { "GENERAL", "NoReloadOnInit" }, { "GENERAL", "IntermediateCachePath" }, { "GENERAL", "PreprocessorDefinitions" },
		{ "INPUT", "KeyOverlay" }, { "INPUT", "KeyEffects" }, { "INPUT", "KeyScreenshot" }, { "INPUT", "KeyReload" }, { "INPUT", "InputProcessing" },
		{ "INPUT", "GamepadNavigation" }, { "INPUT", "ForceShortcutModifiers" },
		{ "SCREENSHOT", "SavePath" }, { "SCREENSHOT", "FileFormat" }, { "SCREENSHOT", "FileNaming" }, { "SCREENSHOT", "SaveBeforeShot" }, { "SCREENSHOT", "SaveOverlayShot" },
		{ "DEPTH", "DisableINTZ" }, { "DEPTH", "DepthCopyBeforeClears" }, { "DEPTH", "DepthCopyAtClearIndex" }, { "DEPTH", "DrawStatsHeuristic" },
		{ "DEPTH", "UseAspectRatioHeuristics" }, { "DEPTH", "FilterFormat" }, { "DEPTH", "FilterResolutionWidth" }, { "DEPTH", "FilterResolutionHeight" },
		{ "ADDON", "DisabledAddons" }, { "ADDON", "AddonPath" },
	};
	std::string v, effect_paths, input_proc, disabled, copy_before;
	for (const auto &k : kCfg)
	{
		const bool have = ms_cfg(k[0], k[1], v);
		if (!strcmp(k[1], "InputProcessing"))
			input_proc = have ? v : std::string();
		if (!strcmp(k[1], "EffectSearchPaths"))
			effect_paths = have ? v : std::string();
		if (!strcmp(k[1], "DisabledAddons"))
			disabled = have ? v : std::string();
		if (!strcmp(k[1], "DepthCopyBeforeClears"))
			copy_before = have ? v : std::string();
		if (!have && !strcmp(k[1], "InputProcessing"))
			t.add("[%s] %s = (not set: default 2)", k[0], k[1]);
		else
			t.add("[%s] %s = %s", k[0], k[1], have ? v.c_str() : "(not set)");
	}
	const bool gd_off = disabled.find("Generic Depth") != std::string::npos;
	t.add("Generic Depth: %s", gd_off ? "DISABLED ([ADDON] DisabledAddons contains \"Generic Depth\")" : "enabled");
	t.add("%s", "");
	// ---- preprocessor
	t.add("== Preprocessor definitions (effective global values)");
	static const char *const kPre[5] = { "RESHADE_DEPTH_INPUT_IS_REVERSED", "RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN", "RESHADE_DEPTH_INPUT_IS_LOGARITHMIC",
		"RESHADE_DEPTH_LINEARIZATION_FAR_PLANE", "RESHADE_DEPTH_MULTIPLIER" };
	std::string pv[5];
	for (int i = 0; i < 5; ++i)
	{
		char val[128] = "";
		size_t vn = sizeof(val);
		const bool have = rt->get_preprocessor_definition(kPre[i], val, &vn);
		val[sizeof(val) - 1] = 0;
		pv[i] = have ? std::string(val) : std::string();
		t.add("%s = %s", kPre[i], have ? val : "(not defined: ReShade.fxh default)");
	}
	float nr = NAN, fr = NAN;
	const bool cam = ms_camera_clip(nr, fr);
	if (cam)
		t.add("Camera now: near %.4f, far %.1f -> far/near %.0f", nr, fr, fr / nr);
	else
		t.add("%s", "Camera now: not readable (no level?): the default 1000 / 0.05 = 20000 is used for the advice");
	const rs::Advice adv = rs::depth_advice(pv[0], pv[1], pv[2], pv[3], cam ? fr / nr : 0.0f, cam);
	for (const std::string &l : adv.lines)
		t.raw(l);
	if (adv.lines.empty())
		t.add("%s", "Depth definitions match this game.");
	t.add("%s", "");
	// ---- techniques
	t.add("== Effects and techniques");
	TechCtx tcx;
	rt->enumerate_techniques(nullptr, &ms_tech_cb, &tcx);
	unsigned on = 0;
	std::vector<std::string> effects;
	for (const TechInfo &i : tcx.v)
	{
		on += i.on;
		bool seen = false;
		for (const std::string &e : effects)
			seen |= e == i.effect;
		if (!seen)
			effects.push_back(i.effect);
	}
	for (const std::string &e : effects)
	{
		std::string l = e + ":";
		for (const TechInfo &i : tcx.v)
			if (e == i.effect)
				l += std::string(" ") + i.name + (i.on ? " (on)" : "");
		t.raw("  " + l);
	}
	t.add("Techniques: %u in %u effect files, %u enabled.", (unsigned)tcx.v.size(), (unsigned)effects.size(), on);
	if (tcx.v.empty() && fx_on)
		t.add("%s", "No techniques listed: effects may still be loading; run the test again in a few seconds.");
	{
		std::vector<std::string> fx;
		int nfx = 0;
		std::string b2 = base;
		if (b2.empty())
			b2 = ms_u8(rep::dir_of(module_path(g_reshade_module)));
		for (const rs::SearchPath &sp : rs::parse_search_paths(effect_paths, b2))
			ms_count_fx(ms_w(sp.path.c_str()), sp.recursive, 0, fx, nfx);
		std::vector<std::string> missing;
		for (const std::string &f : fx)
		{
			bool has = false;
			for (const std::string &e : effects)
				has |= rs::ieq(e, f);
			if (!has)
				missing.push_back(f);
		}
		std::string l;
		for (size_t i = 0; i < missing.size() && i < 60; ++i)
			l += (i ? ", " : "") + missing[i];
		t.add("Effect files found: %d%s; without techniques: %u%s%s", nfx, nfx >= 2000 ? " (limit)" : "", (unsigned)missing.size(), missing.empty() ? "" : ": ",
			l.c_str());
		t.add("%s", "  (an effect file without techniques: it failed to compile, was skipped, is include-only or defines none)");
	}
	t.add("%s", "");
	// ---- compile errors (ReShade.log was read at the start)
	t.add("== Compile and load errors (%s)", logp.empty() ? "ReShade.log not readable" : ms_u8(logp).c_str());
	if (!logp.empty())
	{
		if (!lr.session_found)
			t.add("%s", "(the start of this session is not in the last 2 MiB: every record read is counted)");
		t.add("Compiled: %u ok, %u with warnings, %u FAILED", lr.ok, lr.with_warnings, lr.failed);
		for (const rs::Effect &e : lr.failed_fx)
		{
			t.add("  FAILED %s", e.name.c_str());
			for (const std::string &l : e.lines)
				t.raw("    " + l);
		}
		for (const rs::Effect &e : lr.warn_fx)
		{
			t.add("  warnings %s", e.name.c_str());
			for (const std::string &l : e.lines)
				t.raw("    " + l);
		}
		t.add("Other errors: %u%s", lr.other_errors, lr.other_errors ? ":" : "");
		for (const std::string &l : lr.error_lines)
			t.raw("  " + l);
		t.add("Warnings: %u%s", lr.warns, lr.warns ? " (first 10):" : "");
		for (const std::string &l : lr.warn_lines)
			t.raw("  " + l);
	}
	else
		t.add("ReShade.log could not be read (error %lu).", (unsigned long)lerr);
	{
		std::string fl;
		for (size_t i = 0; i < lr.failed_fx.size() && i < 6; ++i)
			fl += (i ? ", " : ": ") + lr.failed_fx[i].name;
		snprintf(g_st_effects_line, sizeof(g_st_effects_line), "Effects: %u compiled, %u %s%s; %u techniques, %u enabled", lr.ok + lr.with_warnings, lr.failed,
			lr.failed ? "FAILED" : "failed", fl.c_str(), (unsigned)tcx.v.size(), on);
		g_st_effects_level = logp.empty() ? 1 : lr.failed ? 2 : 0;
	}
	t.add("%s", "");
	// ---- depth buffers
	t.add("== Depth buffers (ReShade add-on events; per frame = averaged over %u frames)", g_ds_frames);
	TexCtx tex;
	const uint64_t bind = ms_depth_binding(rt, tex);
	ds_lock();
	const DsRes *bound_row = nullptr;
	const unsigned F = g_ds_frames ? g_ds_frames : 1;
	for (int i = 0; i < g_ds_res_n; ++i)
	{
		const DsRes &r = g_ds_res[i];
		char ft[40];
		rs::format_text(r.fmt, ft, sizeof(ft));
		DsStat s = { 0, 0, 0, 0, 0, 0, NAN };
		uint64_t view = 0;
		for (int k = 0; k < g_ds_sum_n; ++k)
			if (ds_res_of_view(g_ds_sum[k].view) == r.res)
			{
				const DsStat &x = g_ds_sum[k];
				view = x.view;
				s.binds += x.binds, s.clears += x.clears, s.depth_clears += x.depth_clears, s.draws += x.draws, s.verts += x.verts;
				if (x.depth_clears)
					s.last_depth = x.last_depth;
			}
		if (!view)
			for (int k = 0; k < g_ds_view_n; ++k)
				if (g_ds_view[k].res == r.res)
					view = g_ds_view[k].view;
		const bool asp = rs::aspect_ok((float)r.w, (float)r.h, (float)bw, (float)bh);
		if (bind && bind == r.res)
			bound_row = &r;
		t.add("  res 0x%08X %s %ux%u %s%s  view 0x%08X  binds %.1f/f  clears %.1f/f (depth %.1f/f, last %.4f)  draws %.0f/f  verts %.0f/f  aspect %s%s",
			(unsigned)r.res, r.type == 5 ? "surface" : "texture_2d", r.w, r.h, ft, (r.fmt == 0x5A544E49u && r.type == 3) ? " (Generic Depth's INTZ replacement)" : "",
			(unsigned)view, (double)s.binds / F, (double)s.clears / F, (double)s.depth_clears / F, s.last_depth, (double)s.draws / F, (double)s.verts / F,
			asp ? "ok" : "no", r.w <= 512 ? " (512 wide or less: Generic Depth ignores it)" : "");
	}
	if (!g_ds_res_n)
		t.add("%s", "  (none seen: the add-on registers for resource events when it loads, before the game makes its device; none means ReShade did not report them)");
	t.add("  draws without a depth buffer: %.0f/f; table rows dropped: %ld", (double)g_draws_nodsv_sum / F, g_ds_dropped);
	char vline[300];
	if (bind && bound_row)
	{
		char ft[40];
		rs::format_text(bound_row->fmt, ft, sizeof(ft));
		t.add("DEPTH binding (effects): 0x%08X = the %ux%u %s buffer above (variable %s)", (unsigned)bind, bound_row->w, bound_row->h, ft, tex.first);
	}
	else if (bind)
		t.add("DEPTH binding (effects): 0x%08X = a backup copy made by Generic Depth (not in the table: 'copy before clears' or a resolve)", (unsigned)bind);
	else if (gd_off)
		t.add("%s", "DEPTH binding (effects): none (Generic Depth disabled)");
	else if (!tex.depth_vars)
		t.add("%s", "DEPTH binding (effects): none (no loaded effect uses DepthBufferTex; turn on DisplayDepth.fx and run again)");
	else
		t.add("%s", "DEPTH binding (effects): none (Generic Depth bound nothing)");
	if (bind)
	{
		uint32_t draws = 0;
		if (bound_row)
			for (int k = 0; k < g_ds_sum_n; ++k)
				if (ds_res_of_view(g_ds_sum[k].view) == bound_row->res)
					draws += g_ds_sum[k].draws;
		char ft[40] = "copy";
		if (bound_row)
			rs::format_text(bound_row->fmt, ft, sizeof(ft));
		snprintf(vline, sizeof(vline), "Depth: bound (%ux%u %s, %.0f draws/frame)", bound_row ? bound_row->w : 0, bound_row ? bound_row->h : 0, ft, (double)draws / F);
		g_st_depth_level = 0;
	}
	else
	{
		snprintf(vline, sizeof(vline), "Depth: missing (%s)", gd_off ? "Generic Depth disabled" : !tex.depth_vars ? "no loaded effect uses DepthBufferTex" : "no binding");
		g_st_depth_level = tex.depth_vars ? 2 : 1;
	}
	ds_unlock();
	t.add("Verdict: %s", bind ? "depth bound" : vline + 7);
	snprintf(g_st_depth_line, sizeof(g_st_depth_line), "%s", vline);
	t.add("%s", "");
	// ---- depth sample
	t.add("== Depth sample (experimental)");
	if (!g_st.opt_depth)
	{
		t.add("%s", "Not run (the experimental box was off).");
		g_st_sample_line[0] = 0;
	}
	else if (g_st.sample_step)
	{
		t.add("Depth sample: missing (%s)", g_st.sample_why);
		snprintf(g_st_sample_line, sizeof(g_st_sample_line), "Depth sample: missing (%s)", g_st.sample_why);
		g_st_sample_level = 2;
	}
	else
	{
		const rs::DepthClass dc = rs::classify_depth(g_st.sample, 256, cam ? nr : 0.0f, cam ? fr : 0.0f);
		t.add("Depth sample: %s", dc.text);
		if (dc.lin_ok)
			t.add("Linear depth: min %.2f m, median %.2f m, max %.2f m (near %.4f, far %.1f)", dc.lin_min, dc.lin_med, dc.lin_max, nr, fr);
		if (dc.kind == rs::kFlat && (copy_before.empty() || copy_before == "0"))
			t.add("%s", "Advice: try Add-ons > Generic Depth > \"Copy depth buffer before clear operations\".");
		for (int y = 0; y < 16; ++y)
		{
			std::string l = " ";
			for (int x = 0; x < 16; ++x)
			{
				snprintf(b, sizeof(b), " %.6f", g_st.sample[y * 16 + x]);
				l += b;
			}
			t.raw(l);
		}
		snprintf(g_st_sample_line, sizeof(g_st_sample_line), "Depth sample: %s", dc.text);
		g_st_sample_level = dc.kind == rs::kReal ? 0 : dc.kind == rs::kFlat ? 2 : 1;
	}
	t.add("%s", "");
	// ---- timing
	t.add("== CPU time per technique (add-on events; avg over %u frames)", g_tm.frames);
	if (!on)
		t.add("%s", "No technique is enabled: nothing to time.");
	if (g_tm.gen != g_tm_gen_at_press)
		t.add("%s", "The effects were reloaded during the test: the technique handles changed, the sums were dropped.");
	else
		for (int i = 0; i < g_tm.n; ++i)
		{
			const rs::TechRow &r = g_tm.rows[i];
			const TechInfo *ti = nullptr;
			for (const TechInfo &x : tcx.v)
				if (x.h == r.handle)
					ti = &x;
			t.add("  %s/%s %.3f ms CPU%s", ti ? ti->effect : "?", ti ? ti->name : "?", r.cpu_n ? r.cpu_us / r.cpu_n / 1000.0 : 0.0, "");
		}
	t.add("Effects total %.3f ms CPU per frame; enabled techniques %u", g_tm.frames ? g_tm.total_us / g_tm.frames / 1000.0 : 0.0, on);
	t.add("%s", "");
	t.add("== GPU time per technique (experimental)");
	if (!g_st.opt_gpu)
		t.add("%s", "Not run (the experimental box was off).");
	else
	{
		t.add("Timestamps: %s; frequency %llu Hz; frames read %u, not ready %u", g_gpu_msg[0] ? g_gpu_msg : "no effects frame seen", (unsigned long long)g_gpu_freq,
			g_tm.gpu_frames, g_tm.gpu_not_ready);
		for (int i = 0; i < g_tm.n; ++i)
		{
			const rs::TechRow &r = g_tm.rows[i];
			if (!r.gpu_n)
				continue;
			const TechInfo *ti = nullptr;
			for (const TechInfo &x : tcx.v)
				if (x.h == r.handle)
					ti = &x;
			t.add("  %s/%s %.3f ms GPU", ti ? ti->effect : "?", ti ? ti->name : "?", r.gpu_ms / r.gpu_n);
		}
	}
	t.add("%s", "");
	// ---- screenshot
	t.add("== Screenshot");
	{
		uint32_t w = 0, h = 0;
		rt->get_screenshot_width_and_height(&w, &h);
		const uint64_t bytes = (uint64_t)w * h * 4;
		char sv[200];
		if (!w || !h || bytes > (64ull << 20))
		{
			snprintf(sv, sizeof(sv), "capture not tried (size %ux%u)", w, h);
			t.add("%s", sv);
			g_st_shot_level = 1;
		}
		else
		{
			uint8_t *px = static_cast<uint8_t *>(HeapAlloc(GetProcessHeap(), 0, (SIZE_T)bytes));
			const bool cap = px && rt->capture_screenshot(px);
			const rs::Shot s = cap ? rs::shot_stats(px, w, h) : rs::Shot();
			if (px)
				HeapFree(GetProcessHeap(), 0, px);
			rs::shot_verdict(cap, s, sv, sizeof(sv));
			t.add("Capture %ux%u: %s; mean RGB %.0f %.0f %.0f; black %.1f %%, white %.1f %%; luma histogram %u %u %u %u %u %u %u %u", w, h, sv, s.mean[0], s.mean[1],
				s.mean[2], s.black * 100.0, s.white * 100.0, s.hist[0], s.hist[1], s.hist[2], s.hist[3], s.hist[4], s.hist[5], s.hist[6], s.hist[7]);
			g_st_shot_level = !cap ? 2 : s.black >= 0.99 ? 2 : 0;
		}
		snprintf(g_st_shot_line, sizeof(g_st_shot_line), "Screenshot: %s", sv);
		if (g_st.opt_shot)
		{
			char path[MAX_PATH * 3];
			EnterCriticalSection(&g_st_lock);
			snprintf(path, sizeof(path), "%s", g_st_shot_path);
			LeaveCriticalSection(&g_st_lock);
			WIN32_FILE_ATTRIBUTE_DATA fa;
			if (path[0] && GetFileAttributesExW(ms_w(path).c_str(), GetFileExInfoStandard, &fa))
				t.add("ReShade saved %s (%.1f MB)", path, (((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) / 1048576.0);
			else if (path[0])
				t.add("ReShade reported %s, but the file is not there", path);
			else
				t.add("%s", "Test screenshot: no screenshot file reported within the test (ReShade's reshade_screenshot event did not come)");
		}
	}
	t.add("%s", "");
	// ---- input
	t.add("== Input blocking test");
	t.add("Last result: %s%s", g_it.verdict, g_it.done ? "" : " (press 'Input test: hold W for 3 seconds' and hold W)");
	if (g_it.done)
		t.add("W seen by ReShade in %u frames, by the game in %u (game only %u, any game key byte down %u) of %d frames", g_it.rs, g_it.game, g_it.game_only, g_it.any_byte,
			g_it.frames);
	t.add("InputProcessing = %s (2 = block all input while the overlay is visible)", input_proc.empty() ? "(not set: default 2)" : input_proc.c_str());
	t.add("%s", "Mouse: not measured (the game reads the cursor with GetCursorPos, which ReShade freezes while blocking).");
	t.add("%s", "Gamepad: XInput is not blocked by ReShade; use 'Freeze while menu open'.");
	t.add("%s", "");
	// ---- summary
	t.add("== Summary");
	t.add("%s", g_st_depth_line);
	if (g_st_sample_line[0])
		t.add("%s", g_st_sample_line);
	t.add("%s", g_st_effects_line);
	t.add("Input: %s", g_it.verdict);
	t.add("%s", g_st_shot_line);
	snprintf(g_st_summary, sizeof(g_st_summary), "%s\r\n%s%s%s\r\nInput: %s\r\n%s", g_st_depth_line, g_st_sample_line, g_st_sample_line[0] ? "\r\n" : "",
		g_st_effects_line, g_it.verdict, g_st_shot_line);
	// writer thread
	char stamp[32];
	ms_stamp(stamp, sizeof(stamp), true);
	const std::wstring dir = ms_reports_dir();
	g_st_wpath = dir.empty() ? std::wstring() : dir + L"\\reshade_selftest_" + ms_w(stamp) + L".txt";
	for (int k = 2; k < 100 && !g_st_wpath.empty() && GetFileAttributesW(g_st_wpath.c_str()) != INVALID_FILE_ATTRIBUTES; ++k)
	{
		wchar_t suf[16];
		swprintf(suf, 16, L"_%d.txt", k);
		g_st_wpath = dir + L"\\reshade_selftest_" + ms_w(stamp) + suf;
	}
	g_st_text = t.s;
	g_st_lines = t.lines;
	snprintf(g_st_file8, sizeof(g_st_file8), "%s", ms_u8(g_st_wpath).c_str());
	snprintf(g_st_logline, sizeof(g_st_logline), "Depth: %s. Effects: %u techniques (%u on), %u failed to compile. Input: %s.", g_st_depth_line + 7,
		(unsigned)tcx.v.size(), on, lr.failed, g_it.verdict);
	if (g_st_thread)
	{
		WaitForSingleObject(g_st_thread, 5000);
		CloseHandle(g_st_thread);
		g_st_thread = nullptr;
	}
	if (g_st_wpath.empty())
	{
		g_st.phase = 4;
		snprintf(g_st_msg, sizeof(g_st_msg), "%s", "ReShade self-test: the folder watchmen_menu_reports next to the add-on could not be made; the summary is below.");
		g_st_level = 2;
		wlog(lvl::error, "%s", g_st_msg);
		return;
	}
	InterlockedExchange(&g_st_wstate, 1);
	g_st.phase = 3;
	g_st_thread = CreateThread(nullptr, 0, &ms_writer_proc, nullptr, 0, nullptr);
	if (!g_st_thread)
		ms_writer_proc(nullptr);
}

// the writer finished: log and status (present or overlay, whichever comes first)
static void ms_report_finish_log()
{
	const LONG w = InterlockedCompareExchange(&g_st_wstate, 0, 0);
	if (g_st.phase != 3 || (w != 2 && w != 3))
		return;
	g_st.phase = 4;
	InterlockedExchange(&g_st_wstate, 0);
	if (w == 2)
	{
		snprintf(g_st_msg, sizeof(g_st_msg), "Self-test: report written: %s", g_st_file8);
		g_st_level = 0;
		wlog(lvl::info, "ReShade self-test: wrote %s (%u lines). %s", g_st_file8, g_st_lines, g_st_logline);
	}
	else
	{
		snprintf(g_st_msg, sizeof(g_st_msg), "Self-test: the report file could not be written (error %lu): %s", (unsigned long)g_st_werr, g_st_file8);
		g_st_level = 2;
		wlog(lvl::error, "ReShade self-test: the report %s could not be written (error %lu). %s", g_st_file8, (unsigned long)g_st_werr, g_st_logline);
	}
}

// every overlay frame (draw_overlay, render thread): the input test, the report once the frames are counted
void ms_overlay_frame(reshade::api::effect_runtime *rt)
{
	ms_report_finish_log();
	if (g_st.phase == 2)
	{
		if (rt)
			ms_build_report(rt);
	}
	if (g_it.frames_left > 0)
	{
		if (!rt)
		{
			g_it.frames_left = 0;
			snprintf(g_it.verdict, sizeof(g_it.verdict), "%s", "stopped (no ReShade runtime)");
			return;
		}
		const bool rsd = rt->is_key_down(0x57);
		uintptr_t kb = 0;
		const bool kok = ms_kb_ok(kb);
		bool gd = false;
		if (kok)
		{
			const uint8_t *k = reinterpret_cast<const uint8_t *>(kb + game::kKb_State);
			gd = (k[game::kDikW] & 1) != 0;
			bool any = false;
			for (int i = 0; i < 256 && !any; ++i)
				any = (k[i] & 1) != 0;
			g_it.any_byte += any;
		}
		g_it.checked &= kok;
		g_it.rs += rsd;
		g_it.game += gd;
		g_it.game_only += gd && !rsd;
		++g_it.frames;
		if (--g_it.frames_left == 0)
		{
			rs::input_verdict(g_it.rs, g_it.game, (unsigned)g_it.frames, g_it.checked, g_it.verdict, sizeof(g_it.verdict));
			g_it.done = true;
			g_it_level = !strcmp(g_it.verdict, "blocked") ? 0 : !strncmp(g_it.verdict, "NOT", 3) ? 2 : 1;
			wlog(g_it_level == 2 ? lvl::warn : lvl::info, "Input test: %s (W seen by ReShade %u frames, by the game %u).", g_it.verdict, g_it.rs, g_it.game);
		}
	}
}
void ms_input_test_start(reshade::api::effect_runtime *rt)
{
	if (!rt || g_it.frames_left > 0)
		return;
	g_it = InTest();
	g_it.frames_left = 180;
	if (!g_kb_sig_ok)
		wlog(lvl::warn, "Input test: game keyboard not checked (%s).", g_kb_sig_msg);
	snprintf(g_it.verdict, sizeof(g_it.verdict), "%s", "running: hold W now");
	wlog(lvl::info, "Input test: started (180 frames; hold W).");
}

// =================================================================================================================================
// 6. present (game thread), feature check, hotkeys, Switch everything off, reset, unload, report
// =================================================================================================================================
void ms_present(const Status &s)
{
	snd_present(s);
	mouse_present(s); // 0.2.0-preview11
	m1_present();
	if (g_m2_want && !g_m2_run)
		m2_start();
	if (!g_m2_want && g_m2_run)
		m2_finish();
	ms_report_finish_log();
}

void ms_feature_check()
{
	char why[300];
	g_snd_feat_ok = true;
	for (const game::Signature &sg : game::kSigSound)
		if (g_snd_feat_ok && !sig_check(sg, why, sizeof(why)))
			g_snd_feat_ok = false;
	snprintf(g_snd_feat_msg, sizeof(g_snd_feat_msg), "%s", g_snd_feat_ok ? "ok" : why);
	if (!g_snd_feat_ok)
		wlog(lvl::warn, "Sound toggles are disabled: %s.", why);
	// 0.2.0-preview11 mouse sensitivity: the four code sites and the two f64 constants of the game's conversion
	g_mouse_feat_ok = true;
	for (const game::Signature &sg : game::kSigMouseSens)
		if (g_mouse_feat_ok && !sig_check(sg, why, sizeof(why)))
			g_mouse_feat_ok = false;
	uint64_t kb_mul = 0, kb_add = 0;
	if (g_mouse_feat_ok && (!rd(game::kMouseSensMul, kb_mul) || !rd(game::kMouseSensAdd, kb_add) || kb_mul != game::kMouseSensMulBits ||
		kb_add != game::kMouseSensAddBits))
	{
		g_mouse_feat_ok = false;
		snprintf(why, sizeof(why), "the conversion constants at 0x%08X / 0x%08X are not the game's 0.049 / 0.001 (f64 bits %016llX / %016llX)",
			(unsigned)game::kMouseSensMul, (unsigned)game::kMouseSensAdd, (unsigned long long)kb_mul, (unsigned long long)kb_add);
	}
	memcpy(&g_mouse_k_mul, &kb_mul, 8);
	memcpy(&g_mouse_k_add, &kb_add, 8);
	snprintf(g_mouse_feat_msg, sizeof(g_mouse_feat_msg), "%s", g_mouse_feat_ok ? "ok" : why);
	if (!g_mouse_feat_ok)
		wlog(lvl::warn, "Mouse sensitivity is disabled: %s.", why);
	g_kb_sig_ok = true;
	for (const game::Signature &sg : game::kSigKeyboard)
		if (g_kb_sig_ok && !sig_check(sg, why, sizeof(why)))
			g_kb_sig_ok = false;
	snprintf(g_kb_sig_msg, sizeof(g_kb_sig_msg), "%s", g_kb_sig_ok ? "ok" : why);
	if (!g_kb_sig_ok)
		wlog(lvl::warn, "Input test: the game keyboard is not checked (code differs: %s).", why);
}

bool ms_hk_fire(int i, char *what, size_t n, bool &toggled)
{
	switch (i)
	{
	case HK_MUSIC:
		g_want.snd_music_off = !g_want.snd_music_off;
		toggled = true;
		snprintf(what, n, "Music %s", g_want.snd_music_off ? "off" : "on");
		return true;
	case HK_ALL_SOUND:
	{
		const bool any_off = g_want.snd_music_off || g_want.snd_effects_off || g_want.snd_voice_off;
		g_want.snd_music_off = g_want.snd_effects_off = g_want.snd_voice_off = !any_off;
		toggled = true;
		snprintf(what, n, "Game sound %s (music, effects, voice)", any_off ? "on" : "off");
		return true;
	}
	default:
		return false;
	}
}

void ms_undo_all()
{
	Settings &w = g_want, &h = g_have;
	const bool any = ms_want_factor(0) != 1.0f || ms_want_factor(1) != 1.0f || ms_want_factor(2) != 1.0f;
	w.snd_music_off = h.snd_music_off = w.snd_effects_off = h.snd_effects_off = w.snd_voice_off = h.snd_voice_off = false;
	w.snd_music_lvl = h.snd_music_lvl = w.snd_effects_lvl = h.snd_effects_lvl = w.snd_voice_lvl = h.snd_voice_lvl = 1.0f;
	w.mouse_on = h.mouse_on = false; // 0.2.0-preview11: the game's own value back at the next frame (mouse_present); the multiplier is kept
	char why[200];
	const uintptr_t sc = snd_ctrl(why, sizeof(why), false);
	for (int c = 0; c < 3; ++c)
	{
		bool ok = false;
		const float live = snd_live(sc, c, ok);
		if (ok && snd::differs(live, 1.0f))
			g_snd_cat[c].force = true; // 1.0 is sent at the next frame where the factor is not 1
		g_snd_cat[c].paused_until = 0;
		g_snd_fail_until[c] = 0;
	}
	// self-test / probes / experimental boxes
	const bool st = g_st.phase == 1 || g_m2_run || g_m1_run || g_it.frames_left > 0;
	if (g_st.phase == 1)
	{
		g_st.phase = 5;
		snprintf(g_st_msg, sizeof(g_st_msg), "%s", "Self-test: stopped by 'Switch everything off'.");
		g_st_level = 1;
	}
	InterlockedExchange(&g_st_live, 0);
	if (g_gpu_ok)
		g_gpu_destroy = true;
	g_st_box_depth = g_st_box_gpu = g_st_box_shot = false;
	if (g_it.frames_left > 0)
	{
		g_it.frames_left = 0;
		snprintf(g_it.verdict, sizeof(g_it.verdict), "%s", "stopped by 'Switch everything off'");
	}
	g_m2_want = false;
	if (g_m2_run)
		m2_finish();
	g_m1_req = false;
	if (g_m1_run)
	{
		g_m1_run = false;
		probe::close(g_m1_file);
	}
	if (any || st)
		wlog(lvl::info, "Sound and ReShade test: every box off (sound back to 100 %% at the next frame where the game's factor is not 1; self-test, input test and "
			"probes stopped).");
}

void ms_reset()
{
	if (!g_snd_lock_ready)
	{
		InitializeCriticalSection(&g_snd_lock);
		g_snd_lock_ready = true;
	}
	if (!g_st_lock_ready)
	{
		InitializeCriticalSection(&g_st_lock);
		g_st_lock_ready = true;
	}
	EnterCriticalSection(&g_snd_lock);
	memset(g_snd_req, 0, sizeof(g_snd_req));
	LeaveCriticalSection(&g_snd_lock);
	for (int c = 0; c < 3; ++c)
		g_snd_cat[c] = snd::Cat(), g_snd_fail_until[c] = 0;
	InterlockedExchange(&g_snd_live, 0);
	InterlockedExchange(&g_st_live, 0);
	InterlockedExchange(&g_m2_live, 0);
	snprintf(g_snd_status, sizeof(g_snd_status), "%s", "Sound: not checked yet");
	snprintf(g_mouse_status, sizeof(g_mouse_status), "%s", "Mouse: not checked yet"); // g_mouse_owned is kept: the next frame puts the game's value back
	g_mouse_log_i = -1000;
	g_snd_last[0] = 0;
	g_snd_level = 0;
	g_snd_hook_warned = false;
	g_st = StState();
	g_st_box_depth = g_st_box_gpu = g_st_box_shot = false;
	g_st_msg[0] = g_st_summary[0] = g_st_depth_line[0] = g_st_effects_line[0] = g_st_sample_line[0] = g_st_shot_line[0] = 0;
	g_st_level = 0;
	g_it = InTest();
	g_m1_req = g_m1_run = g_m2_want = g_m2_run = false;
	g_m2_n = 0;
	g_ms_clock_add = 0;
}

void ms_register_res_events()
{
	if (g_ms_res_events)
		return;
	g_ms_res_events = true;
	reshade::register_event<reshade::addon_event::init_resource>(&ms_on_init_resource);
	reshade::register_event<reshade::addon_event::destroy_resource>(&ms_on_destroy_resource);
	reshade::register_event<reshade::addon_event::init_resource_view>(&ms_on_init_view);
}

// AddonUninit: gates closed, events unregistered, the writer waited for, probe files closed; no game or device call
void ms_uninit()
{
	if (g_mouse_y_hook && mouse_y_uninstall())
		wlog(lvl::info, "Mouse sensitivity: vertical patch removed (0x763482 restored).");
	InterlockedExchange(&g_snd_live, 0);
	InterlockedExchange(&g_st_live, 0);
	InterlockedExchange(&g_m2_live, 0);
	if (g_ms_res_events)
	{
		reshade::unregister_event<reshade::addon_event::init_resource>(&ms_on_init_resource);
		reshade::unregister_event<reshade::addon_event::destroy_resource>(&ms_on_destroy_resource);
		reshade::unregister_event<reshade::addon_event::init_resource_view>(&ms_on_init_view);
		g_ms_res_events = false;
	}
	if (g_ms_events)
	{
		reshade::unregister_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(&ms_on_bind_rt_ds);
		reshade::unregister_event<reshade::addon_event::clear_depth_stencil_view>(&ms_on_clear_ds);
		reshade::unregister_event<reshade::addon_event::draw>(&ms_on_draw);
		reshade::unregister_event<reshade::addon_event::draw_indexed>(&ms_on_draw_indexed);
		reshade::unregister_event<reshade::addon_event::reshade_begin_effects>(&ms_on_begin_effects);
		reshade::unregister_event<reshade::addon_event::reshade_render_technique>(&ms_on_render_technique);
		reshade::unregister_event<reshade::addon_event::reshade_finish_effects>(&ms_on_finish_effects);
		reshade::unregister_event<reshade::addon_event::reshade_reloaded_effects>(&ms_on_reloaded_effects);
		reshade::unregister_event<reshade::addon_event::reshade_screenshot>(&ms_on_screenshot);
		g_ms_events = false;
	}
	if (g_st_thread)
	{
		WaitForSingleObject(g_st_thread, 3000);
		CloseHandle(g_st_thread);
		g_st_thread = nullptr;
	}
	if (g_m1_run)
		probe::close(g_m1_file), g_m1_run = false;
	if (g_m2_run)
		probe::close(g_m2_file), g_m2_run = false;
}

// "Send logs": the newest 3 self-test reports -> <report>\reshade_selftest
void ms_report_extra(std::vector<rep::Input::Extra> &extra)
{
	const std::wstring dir = ms_reports_dir();
	if (dir.empty())
		return;
	struct F { std::wstring p; FILETIME t; };
	std::vector<F> v;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\reshade_selftest_*.txt").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				v.push_back({ dir + L"\\" + fd.cFileName, fd.ftLastWriteTime });
		while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	for (int k = 0; k < 3 && !v.empty(); ++k)
	{
		size_t best = 0;
		for (size_t i = 1; i < v.size(); ++i)
			if (CompareFileTime(&v[i].t, &v[best].t) > 0 || (CompareFileTime(&v[i].t, &v[best].t) == 0 && v[i].p > v[best].p))
				best = i;
		extra.push_back({ v[best].p, L"reshade_selftest", "the ReShade self-test report" });
		v.erase(v.begin() + (long)best);
	}
}

std::string ms_report_text()
{
	std::string t;
	char b[1400];
	snprintf(b, sizeof(b), "Sound: feature %s; wanted music %.2f effects %.2f voice %.2f; sent %.2f / %.2f / %.2f (sends %ld, resends %u, pauses %u, phase calls %ld); "
		"status '%s'; last '%s'\r\n", g_snd_feat_msg, ms_want_factor(0), ms_want_factor(1), ms_want_factor(2), g_snd_cat[0].sent, g_snd_cat[1].sent, g_snd_cat[2].sent,
		(long)g_snd_sends, g_snd_cat[0].resends + g_snd_cat[1].resends + g_snd_cat[2].resends, g_snd_cat[0].pauses + g_snd_cat[1].pauses + g_snd_cat[2].pauses,
		(long)g_snd_post_calls, g_snd_status, g_snd_last);
	t += b;
	snprintf(b, sizeof(b), "ReShade self-test: runs %u, phase %d, '%s'; %s; %s; input '%s'; keyboard signature %s; depth table %d rows (created %ld, destroyed %ld); "
		"events %s\r\n", g_st_runs, g_st.phase, g_st_msg, g_st_depth_line[0] ? g_st_depth_line : "depth not tested", g_st_effects_line[0] ? g_st_effects_line : "effects not tested",
		g_it.verdict, g_kb_sig_msg, g_ds_res_n, g_ds_created, g_ds_destroyed, g_ms_events ? "registered" : "resource events only");
	t += b;
	return t;
}

// 0.2.0-preview7 (review finding MIN-9): this group's STATUS line (the per-frame step logs it after the core lines); returns the
// length as snprintf does (the caller checks it against kStatusLineMax)
int snd_status_line(char *b, size_t n)
{
	return snprintf(b, n, "STATUS sound music=x%.2f effects=x%.2f voice=x%.2f sends=%ld selftest=%d mouse=%d(x%.2f y x%.2f patch %d owned %d writes %ld)",
		ms_want_factor(0), ms_want_factor(1), ms_want_factor(2), (long)g_snd_sends, g_st.phase, (int)g_have.mouse_on, g_have.mouse_mul, (double)g_mouse_y_mul,
		(int)g_mouse_y_hook, (int)g_mouse_owned, g_mouse_writes);
}
