// settings.cpp - Watchmen Menu: hotkeys and the settings file watchmen_menu.ini. 0.2.0-preview7 (review finding MIN-7): one
// translation unit of the split of the former single watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "settings.h"
#include "ai_game.h"
#include "bordello.h"
#include "cam_game.h"
#include "cheats.h"
#include "level.h"
#include "misc_game.h"
#include "ov_game.h"
#include "phys_game.h"
#include "report.h"

// =====================================================================================================
// v0.2 hotkeys (spec C section 4): GetAsyncKeyState polled in 'present', only while the overlay is closed and the
// game window is in the foreground; modifiers must match exactly; an action fires on the rising edge.
// Never bindable: the game's keys (measured: Esc, Enter, F1, Home, Space, Q, E, F, W, A, S, D, arrows, Delete,
// End, PageDown), Home / PrintScreen (ReShade), F4 / F10 / F12, Alt combinations, keys without Ctrl or Shift.
// =====================================================================================================
const KeyDef kKeys[] = {
	{ VK_F1, ImGuiKey_F1, "F1", 1 }, { VK_F2, ImGuiKey_F2, "F2", 0 }, { VK_F3, ImGuiKey_F3, "F3", 0 }, { VK_F4, ImGuiKey_F4, "F4", 2 },
	{ VK_F5, ImGuiKey_F5, "F5", 0 }, { VK_F6, ImGuiKey_F6, "F6", 0 }, { VK_F7, ImGuiKey_F7, "F7", 0 }, { VK_F8, ImGuiKey_F8, "F8", 0 },
	{ VK_F9, ImGuiKey_F9, "F9", 0 }, { VK_F10, ImGuiKey_F10, "F10", 2 }, { VK_F11, ImGuiKey_F11, "F11", 0 }, { VK_F12, ImGuiKey_F12, "F12", 2 },
	{ 'A', ImGuiKey_A, "A", 1 }, { 'B', ImGuiKey_B, "B", 0 }, { 'C', ImGuiKey_C, "C", 0 }, { 'D', ImGuiKey_D, "D", 1 }, { 'E', ImGuiKey_E, "E", 1 },
	{ 'F', ImGuiKey_F, "F", 1 }, { 'G', ImGuiKey_G, "G", 0 }, { 'H', ImGuiKey_H, "H", 0 }, { 'I', ImGuiKey_I, "I", 0 }, { 'J', ImGuiKey_J, "J", 0 },
	{ 'K', ImGuiKey_K, "K", 0 }, { 'L', ImGuiKey_L, "L", 0 }, { 'M', ImGuiKey_M, "M", 0 }, { 'N', ImGuiKey_N, "N", 0 }, { 'O', ImGuiKey_O, "O", 0 },
	{ 'P', ImGuiKey_P, "P", 0 }, { 'Q', ImGuiKey_Q, "Q", 1 }, { 'R', ImGuiKey_R, "R", 0 }, { 'S', ImGuiKey_S, "S", 1 }, { 'T', ImGuiKey_T, "T", 0 },
	{ 'U', ImGuiKey_U, "U", 0 }, { 'V', ImGuiKey_V, "V", 0 }, { 'W', ImGuiKey_W, "W", 1 }, { 'X', ImGuiKey_X, "X", 0 }, { 'Y', ImGuiKey_Y, "Y", 0 },
	{ 'Z', ImGuiKey_Z, "Z", 0 },
	{ '0', ImGuiKey_0, "0", 0 }, { '1', ImGuiKey_1, "1", 0 }, { '2', ImGuiKey_2, "2", 0 }, { '3', ImGuiKey_3, "3", 0 }, { '4', ImGuiKey_4, "4", 0 },
	{ '5', ImGuiKey_5, "5", 0 }, { '6', ImGuiKey_6, "6", 0 }, { '7', ImGuiKey_7, "7", 0 }, { '8', ImGuiKey_8, "8", 0 }, { '9', ImGuiKey_9, "9", 0 },
	{ VK_NUMPAD0, ImGuiKey_Keypad0, "Keypad0", 0 }, { VK_NUMPAD1, ImGuiKey_Keypad1, "Keypad1", 0 }, { VK_NUMPAD2, ImGuiKey_Keypad2, "Keypad2", 0 },
	{ VK_NUMPAD3, ImGuiKey_Keypad3, "Keypad3", 0 }, { VK_NUMPAD4, ImGuiKey_Keypad4, "Keypad4", 0 }, { VK_NUMPAD5, ImGuiKey_Keypad5, "Keypad5", 0 },
	{ VK_NUMPAD6, ImGuiKey_Keypad6, "Keypad6", 0 }, { VK_NUMPAD7, ImGuiKey_Keypad7, "Keypad7", 0 }, { VK_NUMPAD8, ImGuiKey_Keypad8, "Keypad8", 0 },
	{ VK_NUMPAD9, ImGuiKey_Keypad9, "Keypad9", 0 },
	{ VK_INSERT, ImGuiKey_Insert, "Insert", 0 }, { VK_PRIOR, ImGuiKey_PageUp, "PageUp", 0 }, { VK_PAUSE, ImGuiKey_Pause, "Pause", 0 },
	{ VK_SCROLL, ImGuiKey_ScrollLock, "ScrollLock", 0 }, { VK_OEM_5, ImGuiKey_Backslash, "Backslash", 0 },
	{ VK_OEM_4, ImGuiKey_LeftBracket, "LeftBracket", 0 }, { VK_OEM_6, ImGuiKey_RightBracket, "RightBracket", 0 },
	{ VK_OEM_COMMA, ImGuiKey_Comma, "Comma", 0 }, { VK_OEM_PERIOD, ImGuiKey_Period, "Period", 0 }, { VK_OEM_2, ImGuiKey_Slash, "Slash", 0 },
	{ VK_OEM_1, ImGuiKey_Semicolon, "Semicolon", 0 }, { VK_OEM_7, ImGuiKey_Apostrophe, "Apostrophe", 0 }, { VK_OEM_MINUS, ImGuiKey_Minus, "Minus", 0 },
	{ VK_OEM_PLUS, ImGuiKey_Equal, "Equal", 0 }, { VK_OEM_3, ImGuiKey_GraveAccent, "Grave", 0 },
};
// keys that are never in the table (so never bindable): Esc, Enter, Home, Space, arrows, Delete, End, PageDown, PrintScreen

char g_hk_load_msg[600] = ""; // bindings dropped as duplicates when the settings file was read (0.2.0-preview6 review fix)
const HkDef kHk[HK_COUNT] = {
	{ "invuln", "Invulnerable heroes on/off", { VK_F2, HKM_CTRL } },
	{ "meter", "Infinite rage / charge on/off", { VK_F3, HKM_CTRL } },
	{ "speed", "Game speed on/off", { VK_F5, HKM_CTRL } },
	{ "freeze", "Freeze the game on/off", { VK_F6, HKM_CTRL } },
	{ "mood", "Enemy mood: default > never attack > aggressive", { VK_F7, HKM_CTRL } },
	{ "tp_save1", "Teleport: save slot 1", { VK_F8, HKM_CTRL } },
	{ "tp_go1", "Teleport: go to slot 1", { VK_F9, HKM_CTRL } },
	{ "restart_cp", "Restart at last checkpoint (press twice)", { VK_F11, HKM_CTRL } },
	{ "tp_save2", "Teleport: save slot 2", { 0, 0 } }, { "tp_go2", "Teleport: go to slot 2", { 0, 0 } },
	{ "tp_save3", "Teleport: save slot 3", { 0, 0 } }, { "tp_go3", "Teleport: go to slot 3", { 0, 0 } },
	{ "tp_save4", "Teleport: save slot 4", { 0, 0 } }, { "tp_go4", "Teleport: go to slot 4", { 0, 0 } },
	{ "speed_025", "Game speed 0.25", { 0, 0 } }, { "speed_05", "Game speed 0.5", { 0, 0 } },
	{ "speed_1", "Game speed 1", { 0, 0 } }, { "speed_2", "Game speed 2", { 0, 0 } },
	{ "one_hit", "One-hit kills on/off", { 0, 0 } },
	{ "restart_level", "Restart level from the start (press twice)", { 0, 0 } },
	{ "status", "Write one status line", { 0, 0 } },
	{ "report", "Send logs (make a report folder)", { 0, 0 } }, // 0.2.0-preview3, unbound by default
	{ "never_attack", "Enemies never attack on/off", { 0, 0 } },  // preview5, unbound by default
	{ "knockback", "Enemy knockback on/off (x1 <-> last value)", { 0, 0 } },
	{ "knock_ragdoll", "Ragdoll on every hit on/off", { 0, 0 } },
	{ "void_rescue", "Void rescue: automatic / off", { 0, 0 } },
	{ "photo", "Photo mode on/off (experimental)", { 'P', HKM_CTRL } }, // 0.2.0-preview6 (F10 is never bindable here)
	{ "fp", "First person on/off (experimental)", { 0, 0 } },
	{ "fov", "Gameplay camera field of view on/off", { 0, 0 } },
	{ "cuts", "No finisher camera shots on/off", { 0, 0 } },
	{ "shake", "No camera shake on/off", { 0, 0 } },
	{ "overlays", "Hide / show the world overlays", { 0, 0 } }, // 0.2.0-preview6 overlays group
	{ "bring_enemies", "Bring enemies to me", { 0, 0 } }, // 0.2.0-preview6 physics group
	{ "bring_bodies", "Bring dead bodies to me (experimental)", { 0, 0 } },
	{ "stack_bodies", "Stack dead bodies here (experimental)", { 0, 0 } },
	{ "gun_grab", "Physics gun: grab / drop (experimental)", { 0, 0 } },
	{ "gun_throw", "Physics gun: throw (experimental)", { 0, 0 } },
	{ "fly", "Noclip / fly on/off (experimental)", { 0, 0 } },
	{ "gun_turn_left", "Physics gun: turn the held body left 15 degrees", { 0, 0 } }, // 0.2.0-preview22
	{ "gun_turn_right", "Physics gun: turn the held body right 15 degrees", { 0, 0 } },
	{ "gun_tilt_up", "Physics gun: tilt the held body up 15 degrees", { 0, 0 } },
	{ "gun_tilt_down", "Physics gun: tilt the held body down 15 degrees", { 0, 0 } },
	{ "gun_closer", "Physics gun: pull the held body 0.5 m closer", { 0, 0 } },
	{ "gun_farther", "Physics gun: push the held body 0.5 m away", { 0, 0 } },
	{ "practice", "Practice mode on/off (experimental)", { 0, 0 } }, // 0.2.0-preview6 ai_heroes group
	{ "clear_room", "Clear the room (press twice; experimental)", { 0, 0 } },
	{ "swap_heroes", "Swap heroes (experimental)", { 0, 0 } },
	{ "hero_speed", "Hero speed on/off", { 0, 0 } },
	{ "music", "Music off / on", { 0, 0 } }, // 0.2.0-preview6 misc group
	{ "all_sound", "Game sound off / on (music, effects, voice)", { 0, 0 } },
};
float g_kb_last = 5.0f; // preview5: the knockback the hotkey switches back to (session only)
Binding g_hk[HK_COUNT];
bool g_hk_enabled = true;
bool g_hk_prev[HK_COUNT];
bool g_hk_suppress = false;      // overlay just closed: keys still held must be released first
ULONGLONG g_hk_suppress_until = 0; // ... for 300 ms (ReShade may still blank the keys on the closing frame)
ULONGLONG g_hk_double_at[HK_COUNT];
ULONGLONG g_hk_r8_at[HK_COUNT];   // a hotkey restart was refused by R8 (cutscene): one more press within 3 s loads
ULONGLONG g_ini_save_at = 0;     // debounced save after a hotkey toggle
char g_hk_last[160] = "";

const KeyDef *key_by_vk(uint8_t vk)
{
	for (const KeyDef &k : kKeys)
		if (k.vk == vk)
			return &k;
	return nullptr;
}

void binding_name(const Binding &b, char *out, size_t n)
{
	const KeyDef *k = key_by_vk(b.vk);
	if (!b.vk || !k)
	{
		snprintf(out, n, "%s", "");
		return;
	}
	snprintf(out, n, "%s%s%s", (b.mods & HKM_CTRL) ? "Ctrl+" : "", (b.mods & HKM_SHIFT) ? "Shift+" : "", k->name);
}

// why = reason a binding is refused (nullptr = fine)
const char *binding_refusal(const Binding &b)
{
	const KeyDef *k = key_by_vk(b.vk);
	if (!k)
		return "this key cannot be used (the game, ReShade or Windows uses it)";
	if (k->refuse == 1)
		return "the game uses this key (it reads keys without modifiers, so Ctrl / Shift do not help)";
	if (k->refuse == 2)
		return "F4, F10 and F12 are kept for Windows and Steam";
	if (!(b.mods & (HKM_CTRL | HKM_SHIFT)))
		return "use Ctrl and / or Shift with the key (plain keys reach the game too)";
	return nullptr;
}

static bool parse_binding(const char *text, Binding &b)
{
	b = { 0, 0 };
	char t[64];
	snprintf(t, sizeof(t), "%s", text);
	if (!t[0])
		return true; // empty = not bound
	char *p = t;
	for (;;)
	{
		char *plus = strchr(p, '+');
		if (!plus)
			break;
		*plus = 0;
		if (ieq(p, "Ctrl"))
			b.mods |= HKM_CTRL;
		else if (ieq(p, "Shift"))
			b.mods |= HKM_SHIFT;
		else
			return false; // Alt or anything else
		p = plus + 1;
	}
	for (const KeyDef &k : kKeys)
		if (ieq(p, k.name))
		{
			b.vk = k.vk;
			return binding_refusal(b) == nullptr;
		}
	return false;
}

#ifdef WM_SELFTEST
// offline test build only: the host drives keys and the foreground state
static volatile uint8_t g_test_keys[256];
static volatile LONG g_test_fg = 1;
extern "C" __declspec(dllexport) void wm_test_set_key(int vk, int down) { if (vk >= 0 && vk < 256) g_test_keys[vk] = down ? 1 : 0; }
extern "C" __declspec(dllexport) void wm_test_set_foreground(int fg) { InterlockedExchange(&g_test_fg, fg ? 1 : 0); }
// 0.2.0-preview7 (NIT-6): every key_down call counts, so the host can measure the polls per frame
static volatile LONG g_test_key_polls = 0;
extern "C" __declspec(dllexport) long wm_test_key_polls() { return InterlockedCompareExchange(&g_test_key_polls, 0, 0); }
bool key_down(int vk) { InterlockedIncrement(&g_test_key_polls); return g_test_keys[vk & 0xFF] != 0; }
bool game_is_foreground() { return InterlockedCompareExchange(&g_test_fg, 0, 0) != 0; }
#else
bool key_down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
bool game_is_foreground()
{
	const HWND f = GetForegroundWindow();
	DWORD pid = 0;
	if (f)
		GetWindowThreadProcessId(f, &pid);
	return f && pid == GetCurrentProcessId();
}
#endif

void hk_reset_defaults()
{
	for (int i = 0; i < HK_COUNT; ++i)
		g_hk[i] = kHk[i].def;
}

static void hk_fire(int i, const Status &s);

void hotkeys_poll(const Status &s)
{
	const bool ctrl = key_down(VK_CONTROL), shift = key_down(VK_SHIFT), alt = key_down(VK_MENU);
	const bool allowed = g_hk_enabled && !g_overlay_open && game_is_foreground();
	const ULONGLONG now = GetTickCount64();
	if (g_hk_suppress)
		g_hk_suppress_until = now + 300;
	const bool suppress = now < g_hk_suppress_until;
	for (int i = 0; i < HK_COUNT; ++i)
	{
		const Binding &b = g_hk[i];
		// 0.2.0-preview7 (review finding NIT-6): the modifiers (read once above) are compared first, so the binding's own key is only
		// polled when they match: with the default bindings (all Ctrl+...) and no modifier held, a frame makes 3 GetAsyncKeyState
		// calls instead of 3 + one per bound hotkey. Same truth value as before (only the order of the && terms changed), so the
		// rising edge and the suppression below see the same 'down'. Not GetKeyboardState (the review's idea): it returns the key
		// state of the CALLING thread's message queue, and the thread that runs 'present' need not be the one that pumps the game
		// window's messages [inferred from the Win32 documentation of GetKeyboardState], while GetAsyncKeyState is the physical state.
		const bool down = b.vk && ctrl == ((b.mods & HKM_CTRL) != 0) && shift == ((b.mods & HKM_SHIFT) != 0) && !alt && key_down(b.vk);
		if (suppress && down)
			g_hk_prev[i] = true; // the key that closed the overlay (or any key held then) is not acted on
		if (allowed && down && !g_hk_prev[i])
			hk_fire(i, s);
		g_hk_prev[i] = down; // a key pressed while not allowed never fires later: it must be released first
	}
	g_hk_suppress = false;
}

// =====================================================================================================
// v0.2 settings file watchmen_menu.ini (spec C section 3). Parsed in AddonInit into g_saved (no game memory touched);
// applied once on the first in-level frame by merging into g_want, so every patch installs through its normal
// first-tick path after its signature check. Written atomically (tmp file, write-through, flush, MoveFileExW) and
// only when the text changed.
// =====================================================================================================
// 0.2.0-preview7 (review finding NIT-12): F_START_INERT = the field does nothing when the game starts (a UI choice, a diagnostic,
// or a setting that only shapes what a button does): it is not part of the clean-exit basis (field_is_option). Explicit per field
// (it was a rule on the key names, 'photo_' / 'fp_' and six names, so a new fp_ key that DOES act at start would have been missed).
enum : uint8_t { F_START_INERT = 1 };
#define WM_FB(sec, key, m) { sec, key, FT::b, offsetof(Settings, m), 0, 1, 0 }
#define WM_FBX(sec, key, m, fl) { sec, key, FT::b, offsetof(Settings, m), 0, 1, fl }
// 0.2.0-preview7 (review finding NIT-11): the range of a number is an rng:: constant of settings_ranges.h (the sliders use the same)
#define WM_FF(sec, key, m, r) { sec, key, FT::f, offsetof(Settings, m), r.lo, r.hi, 0 }
#define WM_FFX(sec, key, m, r, fl) { sec, key, FT::f, offsetof(Settings, m), r.lo, r.hi, fl }
#define WM_FI(sec, key, m, r) { sec, key, FT::i, offsetof(Settings, m), r.lo, r.hi, 0 }
#define WM_FIX(sec, key, m, r, fl) { sec, key, FT::i, offsetof(Settings, m), r.lo, r.hi, fl }
const FieldDef kFields[] = {
	WM_FB("cheats", "invuln", invuln), WM_FB("cheats", "invuln_refill", invuln_refill), WM_FB("cheats", "meter", meter),
	WM_FB("cheats", "meter_full", meter_full), WM_FB("cheats", "meter_partner", meter_partner), WM_FB("cheats", "meter_armour", meter_armour),
	WM_FB("cheats", "bordello", bordello), WM_FB("cheats", "lash_soft", lash_soft), // 0.2.0-preview4 (0.1.4 sub-box, default on)
	WM_FBX("cheats", "logger", logger, F_START_INERT),
	WM_FB("speed", "speed_on", speed_on), WM_FF("speed", "speed", speed, rng::speed), WM_FB("speed", "freeze_in_menu", freeze_in_menu),
	WM_FB("speed", "pair_normal", pair_normal), // preview5 (default 1)
	WM_FF("combat", "hero_taken", hero_taken, rng::hero_taken), WM_FF("combat", "partner_taken", partner_taken, rng::partner_taken),
	WM_FF("combat", "enemy_taken", enemy_taken, rng::enemy_taken), WM_FF("combat", "enemy_health", enemy_health, rng::enemy_health),
	WM_FB("combat", "one_hit", one_hit), WM_FB("combat", "bosses", bosses), WM_FB("combat", "variant_shuffle", variant_shuffle), // preview18
	WM_FB("cheats", "bordello_dancers", bordello_dancers), // 0.2.0-preview24
	WM_FB("cheats", "bordello_variants", bordello_variants),
	WM_FI("combat", "mood", mood, rng::mood), // preview5: 0 default, 1 never attack (a saved 1 = the old passive becomes this), 2 aggressive, 3 idle
	WM_FB("combat", "partner_invuln", partner_invuln), // unlock_all is session only: never written, never restored
	WM_FB("combat", "onehit_in_pairs", onehit_in_pairs), // preview5
	// preview5 physics (s19/spec_physics.md 3.6)
	WM_FF("physics", "knockback", knockback, rng::knockback), WM_FB("physics", "knock_ragdoll", knock_ragdoll),
	WM_FB("physics", "knock_bosses", knock_bosses), WM_FI("physics", "void_rescue", void_rescue, rng::void_rescue),
	WM_FI("physics", "void_mode", void_mode, rng::void_mode), WM_FBX("physics", "launch_recorder", launch_recorder, F_START_INERT),
	// 0.2.0-preview6 physics group (s20/research_physics.md), the same [physics] section
	WM_FI("physics", "bring_max", pg_bring_max, rng::pg_bring_max), WM_FB("physics", "bring_fighting_only", pg_bring_fighting),
	WM_FB("physics", "persist_ragdolls", pg_persist), WM_FB("physics", "keep_corpses", pg_keep), WM_FB("physics", "corpse_kick", pg_kick),
	WM_FF("physics", "kick_strength", pg_kick_strength, rng::pg_kick_strength), WM_FF("physics", "gun_throw", pg_gun_throw, rng::pg_gun_throw),
	WM_FB("physics", "gun_living", pg_gun_living), WM_FF("physics", "fly_speed", pg_fly_speed, rng::pg_fly_speed),
	WM_FI("physics", "fly_mode", pg_fly_mode, rng::pg_fly_mode),
	WM_FI("physics", "fly_up", pg_fly_up, rng::pg_fly_key), WM_FI("physics", "fly_down", pg_fly_down, rng::pg_fly_key),
	WM_FB("stats", "count", stats),
	WM_FBX("checkpoints", "quick_jump", quick_jump, F_START_INERT), WM_FIX("checkpoints", "last_level", last_level, rng::last_level, F_START_INERT),
	WM_FIX("teleport", "partner_mode", partner_mode, rng::partner_mode, F_START_INERT),
	WM_FBX("teleport", "camera_notify", camera_notify, F_START_INERT),
	// 0.2.0-preview6 camera group (photo_mouse / fp_mouse in milliradians per pixel)
	WM_FB("camera", "fov_on", fov_on), WM_FF("camera", "fov_mul", fov_mul, rng::fov_mul), WM_FB("camera", "fov_cuts", fov_cuts),
	WM_FB("camera", "shake_off", shake_off), WM_FB("camera", "recoil_off", recoil_off), WM_FB("camera", "roll_off", roll_off),
	WM_FB("camera", "dist_on", dist_on), WM_FF("camera", "dist_mul", dist_mul, rng::dist_mul), WM_FB("camera", "cuts_off", cuts_off),
	WM_FBX("camera", "photo_allow", photo_allow, F_START_INERT), WM_FBX("camera", "photo_hide_hud", photo_hide_hud, F_START_INERT),
	WM_FBX("camera", "photo_hide_subs", photo_hide_subs, F_START_INERT),
	WM_FBX("camera", "photo_hide_player", photo_hide_player, F_START_INERT), WM_FBX("camera", "photo_hide_partner", photo_hide_partner, F_START_INERT),
	WM_FBX("camera", "photo_freeze", photo_freeze, F_START_INERT), WM_FFX("camera", "photo_speed", photo_speed, rng::photo_speed, F_START_INERT),
	WM_FFX("camera", "photo_mouse", photo_mouse, rng::photo_mouse, F_START_INERT),
	WM_FFX("camera", "photo_stick", photo_stick, rng::photo_stick, F_START_INERT),
	WM_FBX("camera", "photo_invert_y", photo_invert_y, F_START_INERT),
	WM_FBX("camera", "fp_allow", fp_allow, F_START_INERT), WM_FIX("camera", "fp_mode", fp_mode, rng::fp_mode, F_START_INERT),
	WM_FBX("camera", "fp_steer", fp_steer, F_START_INERT),
	WM_FFX("camera", "fp_fov", fp_fov, rng::fp_fov, F_START_INERT), WM_FFX("camera", "fp_up", fp_up, rng::fp_up, F_START_INERT),
	WM_FFX("camera", "fp_fwd", fp_fwd, rng::fp_fwd, F_START_INERT),
	WM_FFX("camera", "fp_near", fp_near, rng::fp_near, F_START_INERT), WM_FBX("camera", "fp_hide_head", fp_hide_head, F_START_INERT),
	WM_FFX("camera", "fp_smooth", fp_smooth, rng::fp_smooth, F_START_INERT),
	WM_FFX("camera", "fp_mouse", fp_mouse, rng::fp_mouse, F_START_INERT), WM_FFX("camera", "fp_stick", fp_stick, rng::fp_stick, F_START_INERT),
	WM_FFX("camera", "fp_yaw_limit", fp_yaw_limit, rng::fp_yaw_limit, F_START_INERT),
	// 0.2.0-preview6 overlays group
	WM_FB("overlays", "health", ov_health), WM_FB("overlays", "health_heroes", ov_health_heroes), WM_FB("overlays", "health_self", ov_health_self),
	WM_FB("overlays", "health_numbers", ov_health_numbers), WM_FB("overlays", "damage", ov_damage), WM_FB("overlays", "damage_heroes", ov_damage_heroes),
	WM_FB("overlays", "damage_others", ov_damage_others), WM_FB("overlays", "npc", ov_npc),
	WM_FF("overlays", "npc_radius", ov_npc_radius, rng::ov_npc_radius),
	WM_FI("overlays", "npc_max", ov_npc_max, rng::ov_npc_max), WM_FI("overlays", "npc_detail", ov_npc_detail, rng::ov_npc_detail),
	WM_FB("overlays", "npc_heroes", ov_npc_heroes),
	WM_FB("overlays", "show_disabled", ov_show_disabled), WM_FB("overlays", "engine_stats", ov_engine_stats),
	WM_FB("overlays", "draw_closed", ov_draw_closed),
	// 0.2.0-preview6 ai_heroes group (practice, dance, clear room, swap and weapons are session only)
	WM_FB("ai", "hero_speed_on", ai_speed_on), WM_FF("ai", "hero_speed", ai_speed, rng::ai_speed), WM_FB("ai", "hero_speed_partner", ai_speed_partner),
	WM_FB("ai", "skip_tours", ai_skip_tours), WM_FB("ai", "stats_extra", ai_stats_extra),
	WM_FF("ai", "dance_radius", ai_dance_radius, rng::ai_dance_radius),
	WM_FF("ai", "clear_radius", ai_clear_radius, rng::ai_clear_radius),
	// 0.2.0-preview6 misc group: sound quick toggles (levels 0..1)
	WM_FB("sound", "music_off", snd_music_off), WM_FB("sound", "effects_off", snd_effects_off), WM_FB("sound", "voice_off", snd_voice_off),
	WM_FF("sound", "music_level", snd_music_lvl, rng::snd_level), WM_FF("sound", "effects_level", snd_effects_lvl, rng::snd_level),
	WM_FF("sound", "voice_level", snd_voice_lvl, rng::snd_level),
	WM_FB("mouse", "on", mouse_on), WM_FF("mouse", "multiplier", mouse_mul, rng::mouse_mul), // 0.2.0-preview11
	WM_FF("mouse", "vertical_total", mouse_vmul, rng::mouse_vmul), WM_FB("mouse", "invert_vertical", mouse_invert), // preview16: vertical_total
};

SavedFile g_saved;
bool g_saved_pending = false;     // saved settings exist and are not in effect: the file keeps them, except for
                                         // the fields the user changed this session (g_field_dirty)
bool g_settings_applied = false;  // applied this session
bool g_settings_apply_done = false; // the first-in-level-frame decision was taken (or made moot by reset / switch-off)
#ifdef WM_SELFTEST
// 0.2.0-preview7 OFFLINE TEST BUILD ONLY (NIT-11): the range kFields gives an ini key (false: no such key or a box)
extern "C" __declspec(dllexport) bool wm_test_field_range(const char *key, float *lo, float *hi)
{
	for (const FieldDef &f : kFields)
		if (!strcmp(f.key, key) && f.t != FT::b)
			return *lo = f.lo, *hi = f.hi, true;
	return false;
}
#endif
bool g_field_dirty[kFieldCount];  // changed in this session (menu or hotkey): the user's value wins over the saved one
Settings g_want_seen;             // g_want at the last dirty scan
// Crash guard without AddonUninit (in this game AddonUninit never runs at exit, measured: ReShade logs "Add-ons are still
// loaded!" and the add-on log has no 'unloading' line). clean_exit in the file means "the options this file holds have
// run normally": every save that changes the options writes 0; 1 is written once a level has run normally for
// g_clean_need_ms with them (and by AddonUninit, when it runs). A file whose options are all off writes 1 at once.
bool g_clean_flag = true;
ULONGLONG g_clean_run_ms = 0, g_clean_last_tick = 0, g_clean_need_ms = 60000, g_clean_menu_ms = 10000;
static char g_opt_basis[4096] = "";      // the options text g_clean_flag refers to (0.2.0-preview6 misc group: 2048 -> 4096, the [sound] keys)
bool g_bordello_early_done = false;
bool g_vshuffle_early_done = false; // 0.2.0-preview18
bool g_unclean_banner = false;
bool g_bordello_restored_late = false;
bool g_restore_on_start = true, g_bordello_early = false;
static wchar_t g_ini_path[MAX_PATH] = L"";
char g_ini_path_utf8[MAX_PATH * 3] = "";
static char g_ini_last[16384] = "";      // last text written or read
static bool g_ini_write_failed_logged = false;
char g_ini_msg[300] = "";

bool field_eq(const Settings &a, const Settings &b, const FieldDef &f)
{
	const char *pa = reinterpret_cast<const char *>(&a) + f.off, *pb = reinterpret_cast<const char *>(&b) + f.off;
	return f.t == FT::b ? *reinterpret_cast<const bool *>(pa) == *reinterpret_cast<const bool *>(pb) :
		memcmp(pa, pb, 4) == 0;
}
static void field_copy(Settings &dst, const Settings &src, const FieldDef &f)
{
	memcpy(reinterpret_cast<char *>(&dst) + f.off, reinterpret_cast<const char *>(&src) + f.off, f.t == FT::b ? sizeof(bool) : 4);
}
int field_text(const Settings &st, const FieldDef &f, char *out, size_t n)
{
	const char *p = reinterpret_cast<const char *>(&st) + f.off;
	if (f.t == FT::b)
		return snprintf(out, n, "%d", *reinterpret_cast<const bool *>(p) ? 1 : 0);
	if (f.t == FT::f)
		return snprintf(out, n, "%.2f", *reinterpret_cast<const float *>(p));
	return snprintf(out, n, "%d", *reinterpret_cast<const int *>(p));
}
// parse + clamp; a bad / NaN value gives the default
static bool field_set(Settings &st, const FieldDef &f, const char *v)
{
	char *end = nullptr;
	char *p = reinterpret_cast<char *>(&st) + f.off;
	const Settings d;
	const char *pd = reinterpret_cast<const char *>(&d) + f.off;
	if (f.t == FT::b)
	{
		bool val;
		if (!strcmp(v, "1") || ieq(v, "true") || ieq(v, "yes") || ieq(v, "on"))
			val = true;
		else if (!strcmp(v, "0") || ieq(v, "false") || ieq(v, "no") || ieq(v, "off"))
			val = false;
		else
		{
			*reinterpret_cast<bool *>(p) = *reinterpret_cast<const bool *>(pd);
			return false;
		}
		*reinterpret_cast<bool *>(p) = val;
		return true;
	}
	if (f.t == FT::f)
	{
		const double x = strtod(v, &end);
		const bool ok = end != v && *end == 0 && isfinite(x);
		float fv = ok ? (float)x : *reinterpret_cast<const float *>(pd);
		if (fv < f.lo)
			fv = f.lo;
		if (fv > f.hi)
			fv = f.hi;
		*reinterpret_cast<float *>(p) = fv;
		return ok;
	}
	const long x = strtol(v, &end, 10);
	const bool ok = end != v && *end == 0;
	long iv = ok ? x : *reinterpret_cast<const int *>(pd);
	if (iv < (long)f.lo)
		iv = (long)f.lo;
	if (iv > (long)f.hi)
		iv = (long)f.hi;
	*reinterpret_cast<int *>(p) = (int)iv;
	return ok;
}

// 0.2.0-preview7 (review finding MIN-13): a path that does not fit used to leave the settings file off without a word (the panel
// said "Settings file: (no path) (not read)"). Now one WARN (it also reaches ReShade.log, even when watchmen_menu.log could not be
// opened) and the reason on the panel's settings line; nothing is read or written.
static char g_ini_path_err[200] = "";
static void ini_writer_reset(); // 0.2.0-preview7 (NIT-8), defined with the writer below
void ini_set_path(HMODULE self)
{
	ini_writer_reset(); // a reload never changes the path under a write in flight (AddonUninit waited already)
	g_ini_path[0] = 0;
	g_ini_path_utf8[0] = 0;
	char why[160];
	if (!wm_module_file(self, L"watchmen_menu.ini", 4 /* ".tmp" / ".bad" */, g_ini_path, why, sizeof(why)))
	{
		snprintf(g_ini_path_err, sizeof(g_ini_path_err), "settings file disabled: %s", why);
		wlog(lvl::warn, "Settings: %s; the menu works, but nothing is saved or restored.", g_ini_path_err);
		return;
	}
	g_ini_path_err[0] = 0;
	WideCharToMultiByte(CP_UTF8, 0, g_ini_path, -1, g_ini_path_utf8, sizeof(g_ini_path_utf8), nullptr, nullptr);
}

static bool parse_slot(const char *v, TpSlot &t)
{
	t = TpSlot();
	if (!*v)
		return true;
	// scene, x, y, z, qx, qy, qz, qw, partner (0/1), px, py, pz, pqx, pqy, pqz, pqw, label (the rest of the line)
	float f[15];
	const char *p = v;
	char *end = nullptr;
	const long scene = strtol(p, &end, 10);
	if (end == p || *end != ',')
		return false;
	p = end + 1;
	for (int i = 0; i < 15; ++i)
	{
		const double x = strtod(p, &end);
		if (end == p || !isfinite(x) || (*end != ',' && *end != 0))
			return false;
		f[i] = (float)x;
		p = *end ? end + 1 : end;
	}
	t.scene_id = (int32_t)scene;
	memcpy(t.pos, f, 12);
	memcpy(t.q, f + 3, 16);
	t.partner = f[7] != 0.0f;
	memcpy(t.ppos, f + 8, 12);
	memcpy(t.pq, f + 11, 16);
	snprintf(t.label, sizeof(t.label), "%s", p);
	if (!cp_level(t.scene_id) || !quat_ok(t.q) || (t.partner && !quat_ok(t.pq)))
		return false;
	for (int i = 0; i < 3; ++i)
		if (!sane_float(t.pos[i], 1.0e5f) || !sane_float(t.ppos[i], 1.0e5f))
			return false;
	t.used = true;
	return true;
}

static int slot_text(const TpSlot &t, char *out, size_t n)
{
	if (!t.used)
		return snprintf(out, n, "%s", "");
	return snprintf(out, n, "%d,%.3f,%.3f,%.3f,%.5f,%.5f,%.5f,%.5f,%d,%.3f,%.3f,%.3f,%.5f,%.5f,%.5f,%.5f,%s", (int)t.scene_id,
		t.pos[0], t.pos[1], t.pos[2], t.q[0], t.q[1], t.q[2], t.q[3], t.partner ? 1 : 0, t.ppos[0], t.ppos[1], t.ppos[2],
		t.pq[0], t.pq[1], t.pq[2], t.pq[3], t.label);
}

// AddonInit: read the file into g_saved, hotkeys and slots (pure add-on data) at once
void ini_load()
{
	g_saved = SavedFile();
	g_saved_pending = false;
	g_ini_last[0] = 0;
	g_ini_msg[0] = 0;
	if (!g_ini_path[0])
	{
		snprintf(g_ini_msg, sizeof(g_ini_msg), "%s", g_ini_path_err); // 0.2.0-preview7 (MIN-13): the reason, on the panel
		return;
	}
	HANDLE h = CreateFileW(g_ini_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
	{
		snprintf(g_ini_msg, sizeof(g_ini_msg), "no settings file yet (it is written when this menu closes)");
		wlog(lvl::info, "Settings: no %s yet; defaults.", g_ini_path_utf8);
		return;
	}
	static char text[65537];
	DWORD got = 0;
	const BOOL rok = ReadFile(h, text, 65536, &got, nullptr);
	const DWORD rerr = rok ? 0 : GetLastError();
	CloseHandle(h);
	if (!rok)
	{
		// build 8 (review B16): a file that exists but cannot be read is NOT renamed to .bad and NOT overwritten: the settings
		// file is off for this session (defaults), the user's file stays as it is
		snprintf(g_ini_path_err, sizeof(g_ini_path_err), "settings file disabled: %s could not be read (Win32 error %lu); it is left as it is",
			g_ini_path_utf8, (unsigned long)rerr);
		snprintf(g_ini_msg, sizeof(g_ini_msg), "%s", g_ini_path_err);
		wlog(lvl::warn, "Settings: %s could not be read (Win32 error %lu): defaults for this session; the file is left as it is and not written.",
			g_ini_path_utf8, (unsigned long)rerr);
		g_ini_path[0] = 0;
		return;
	}
	text[got] = 0;
	{
		// build 8 (review B16): an empty (or blank) file is "no settings yet", not a wrong format: no .bad rename
		const char *q = text;
		while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')
			++q;
		if (!*q)
		{
			snprintf(g_ini_msg, sizeof(g_ini_msg), "the settings file is empty (it is written when this menu closes)");
			wlog(lvl::info, "Settings: %s is empty; defaults.", g_ini_path_utf8);
			return;
		}
	}
	// build 8 (review B19): the text read is what the next save compares against (an unchanged session writes nothing)
	if (got < sizeof(g_ini_last))
		memcpy(g_ini_last, text, (size_t)got + 1);
	SavedFile sf;
	Binding hk[HK_COUNT];
	bool hk_file[HK_COUNT] = {}; // the file set this slot (a slot missing from an older file keeps its default)
	for (int i = 0; i < HK_COUNT; ++i)
		hk[i] = kHk[i].def;
	bool hk_en = true;
	TpSlot slots[4] = {};
	char pdir[MAX_PATH * 3] = "";      // 0.2.0-preview2 [profile]
	bool p_bos = true, p_efm = false, p_copy = true;
	char pcopy[MAX_PATH * 3] = "";
	int format = 0, bad = 0;
	float old_vertical = NAN; // 0.2.0-preview16: [mouse] vertical of builds 11 .. 15 (a factor on top of the multiplier)
	bool have_vertical_total = false;
	char sec[32] = "";
	char *line = text;
	while (line && *line)
	{
		char *nl = strchr(line, '\n');
		if (nl)
			*nl = 0;
		char *l = line;
		line = nl ? nl + 1 : nullptr;
		while (*l == ' ' || *l == '\t' || *l == '\r' || (unsigned char)*l == 0xEF || (unsigned char)*l == 0xBB || (unsigned char)*l == 0xBF)
			++l;
		size_t len = strlen(l);
		while (len && (l[len - 1] == '\r' || l[len - 1] == ' ' || l[len - 1] == '\t'))
			l[--len] = 0;
		if (!len || l[0] == '#' || l[0] == ';')
			continue;
		if (l[0] == '[')
		{
			char *e = strchr(l, ']');
			if (e)
				*e = 0;
			snprintf(sec, sizeof(sec), "%s", l + 1);
			for (char *c = sec; *c; ++c)
				*c = lower_c(*c);
			continue;
		}
		char *eq = strchr(l, '=');
		if (!eq)
			continue;
		*eq = 0;
		char *k = l, *v = eq + 1;
		size_t kl = strlen(k);
		while (kl && (k[kl - 1] == ' ' || k[kl - 1] == '\t'))
			k[--kl] = 0;
		while (*v == ' ' || *v == '\t')
			++v;
		// build 8 (review B18): folder paths may contain " #" (D:\Saves #2\...): no trailing-comment strip for them, as for the slots
		const bool path_key = !_stricmp(k, "profile_dir") || !_stricmp(k, "backup_copy_dir");
		if ((strcmp(sec, "teleport") != 0 || strncmp(k, "slot", 4) != 0))
		{
			char *hash = path_key ? nullptr : strstr(v, " #"); // trailing comment
			if (hash)
				*hash = 0;
			size_t vl = strlen(v);
			while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t'))
				v[--vl] = 0;
		}
		for (char *c = k; *c; ++c)
			*c = lower_c(*c);
		bool known = false, ok = true;
		if (!sec[0] && !strcmp(k, "format"))
			known = true, format = atoi(v);
		else if (!strcmp(sec, "general"))
		{
			if (!strcmp(k, "restore_on_start"))
				known = true, sf.restore_on_start = atoi(v) != 0;
			else if (!strcmp(k, "clean_exit"))
				known = true, sf.clean_exit = atoi(v) != 0;
			else if (!strcmp(k, "bordello_early"))
				known = true, sf.bordello_early = atoi(v) != 0;
		}
		else if (!strcmp(sec, "hotkeys"))
		{
			if (!strcmp(k, "enabled"))
				known = true, hk_en = atoi(v) != 0;
			else
				for (int i = 0; i < HK_COUNT; ++i)
					if (!strcmp(k, kHk[i].key))
					{
						known = true;
						Binding b;
						if (parse_binding(v, b))
							hk[i] = b, hk_file[i] = true;
						else
							ok = false;
					}
		}
		else if (!strcmp(sec, "profile"))
		{
			if (!strcmp(k, "profile_dir"))
				known = true, snprintf(pdir, sizeof(pdir), "%s", v);
			else if (!strcmp(k, "backup_on_start"))
				known = true, p_bos = atoi(v) != 0;
			else if (!strcmp(k, "editor_file_mode"))
				known = true, p_efm = atoi(v) != 0;
			else if (!strcmp(k, "backup_copy"))
				known = true, p_copy = atoi(v) != 0;
			else if (!strcmp(k, "backup_copy_dir"))
				known = true, snprintf(pcopy, sizeof(pcopy), "%s", v);
		}
		else if (!strcmp(sec, "teleport") && !strncmp(k, "slot", 4) && k[4] >= '1' && k[4] <= '4' && !k[5])
		{
			known = true;
			ok = parse_slot(v, slots[k[4] - '1']);
			if (!ok)
				slots[k[4] - '1'] = TpSlot();
		}
		// 0.2.0-preview16: builds 11 .. 15 wrote [mouse] vertical = a factor on top of the multiplier; converted after the loop
		if (!known && !strcmp(sec, "mouse") && !strcmp(k, "vertical"))
		{
			known = true;
			char *end = nullptr;
			const float f = strtof(v, &end);
			ok = end != v && isfinite(f);
			if (ok)
				old_vertical = f;
		}
		if (!known && !strcmp(sec, "mouse") && !strcmp(k, "vertical_total"))
			have_vertical_total = true; // (parsed by the field table below)
		if (!known && !strcmp(sec, "combat") && !strcmp(k, "unlock_all"))
		{
			// written by the first 0.2 preview build: session only, never restored (the flag hides upgrade pickups)
			known = true;
			if (atoi(v))
				wlog(lvl::info, "Settings: [combat] unlock_all=1 not restored ('Unlock all abilities' is for this session only).");
		}
		if (!known)
			for (const FieldDef &f : kFields)
				if (!strcmp(sec, f.sec) && !strcmp(k, f.key))
				{
					known = true;
					ok = field_set(sf.st, f, v);
				}
		if (!known || !ok)
		{
			if (++bad <= 20)
				wlog(lvl::warn, "Settings: %s [%s] %s=%s ignored (%s).", g_ini_path_utf8, sec, k, v, known ? "bad value, default or clamped value used" : "unknown key");
		}
	}
	if (format != 1)
	{
		wchar_t badp[MAX_PATH + 8];
		wcscpy(badp, g_ini_path);
		wcscat(badp, L".bad");
		const bool moved = MoveFileExW(g_ini_path, badp, MOVEFILE_REPLACE_EXISTING) != FALSE;
		snprintf(g_ini_msg, sizeof(g_ini_msg), "the settings file has format=%d (not 1): %s, defaults used", format, moved ? "renamed to watchmen_menu.ini.bad" : "could not be renamed");
		wlog(lvl::warn, "Settings: %s has format=%d, expected 1: ignored and %s. Defaults.", g_ini_path_utf8, format,
			moved ? "renamed to watchmen_menu.ini.bad" : "could NOT be renamed");
		return;
	}
	if (!isnan(old_vertical) && !have_vertical_total)
	{
		// the same vertical speed as before: the old factor was applied on top of the (horizontal) multiplier
		float tot = sf.st.mouse_mul * old_vertical;
		tot = !isfinite(tot) ? 1.0f : tot < rng::mouse_vmul.lo ? rng::mouse_vmul.lo : tot > rng::mouse_vmul.hi ? rng::mouse_vmul.hi : tot;
		sf.st.mouse_vmul = tot;
		wlog(lvl::info, "Settings: [mouse] vertical=%.2f (a factor on top of multiplier=%.2f, builds 11 to 15) read as vertical_total=%.2f: the same vertical speed.",
			old_vertical, sf.st.mouse_mul, tot);
	}
	sf.have = true;
	g_saved = sf;
	for (int i = 0; i < HK_COUNT; ++i)
		g_hk[i] = hk[i];
	// a binding used twice: one is dropped. 0.2.0-preview6 review fix: a binding the file sets wins over a default the file did not
	// set (a slot new in this version, e.g. photo=Ctrl+P), otherwise the later one is dropped; each drop is logged and shown in the
	// Hotkeys section
	g_hk_load_msg[0] = 0;
	for (int i = 0; i < HK_COUNT; ++i)
		for (int j = 0; j < i; ++j)
			if (g_hk[i].vk && g_hk[i].vk == g_hk[j].vk && g_hk[i].mods == g_hk[j].mods)
			{
				const int drop = (!hk_file[j] && hk_file[i]) ? j : i, keep = drop == i ? j : i;
				char name[48];
				binding_name(g_hk[drop], name, sizeof(name));
				wlog(lvl::warn, "Hotkeys: %s=%s dropped: already used by %s%s.", kHk[drop].key, name, kHk[keep].key,
					hk_file[drop] ? "" : " (the dropped one is this version's default; the settings file did not set it)");
				const size_t len = strlen(g_hk_load_msg);
				snprintf(g_hk_load_msg + len, sizeof(g_hk_load_msg) - len, "%s\"%s\" (%s) is unbound: \"%s\" already uses that key.", len ? " " : "",
					kHk[drop].label, name, kHk[keep].label);
				g_hk[drop] = { 0, 0 };
			}
	g_hk_enabled = hk_en;
	memcpy(g_tp, slots, sizeof(g_tp));
	snprintf(g_prof_ini_dir8, sizeof(g_prof_ini_dir8), "%s", pdir);
	g_backup_on_start = p_bos;
	g_editor_file_mode = p_efm;
	g_backup_copy = p_copy;
	snprintf(g_backup_copy_dir8, sizeof(g_backup_copy_dir8), "%s", pcopy);
	g_restore_on_start = sf.restore_on_start;
	g_bordello_early = sf.bordello_early;
	g_unclean_banner = !sf.clean_exit;
	g_saved_pending = true;
	int nondef = 0;
	const Settings d;
	for (const FieldDef &f : kFields)
		nondef += !field_eq(sf.st, d, f);
	snprintf(g_ini_msg, sizeof(g_ini_msg), "loaded (%d saved option(s) differ from the defaults)", nondef);
	wlog(lvl::info, "Settings: %s read: format 1, %d option(s) not at their default, restore_on_start=%d, clean_exit=%d, bordello_early=%d.",
		g_ini_path_utf8, nondef, (int)sf.restore_on_start, (int)sf.clean_exit, (int)sf.bordello_early);
}

// what the file should hold: g_want, or while saved settings are not in effect the saved values with the user's own
// changes of this session on top (so nothing the user set by hand is lost, and nothing saved is lost either)
static void settings_effective(Settings &out)
{
	if (!g_saved_pending)
	{
		out = g_want;
		return;
	}
	out = g_saved.st;
	for (int i = 0; i < kFieldCount; ++i)
		if (g_field_dirty[i])
			field_copy(out, g_want, kFields[i]);
}

// mark the fields the user changed since the last scan (called each frame before anything else touches g_want)
void settings_scan_dirty()
{
	for (int i = 0; i < kFieldCount; ++i)
		if (!field_eq(g_want, g_want_seen, kFields[i]))
			g_field_dirty[i] = true;
	g_want_seen = g_want;
}

// the add-on itself changed g_want (apply, reset, switch-off): not a user change
void settings_sync_seen() { g_want_seen = g_want; }

// options that make the game do something at the next start (UI choices and the log box are not)
static bool field_is_option(const FieldDef &f)
{
	// 0.2.0-preview7 (NIT-12): the explicit flag (the photo mode / first person settings only shape what the button does; the level /
	// partner / quick-jump / camera-notify choices, the logger and the launch recorder do nothing at start)
	return !(f.flags & F_START_INERT);
}

static bool settings_has_options(const Settings &st)
{
	const Settings d;
	for (const FieldDef &f : kFields)
		if (field_is_option(f) && !field_eq(st, d, f))
			return true;
	return false;
}

static void options_text(const Settings &st, char *out, size_t n)
{
	int len = snprintf(out, n, "early=%d;", g_bordello_early ? 1 : 0);
	char v[32];
	for (const FieldDef &f : kFields)
	{
		if (!field_is_option(f) || len < 0 || (size_t)len >= n)
			continue;
		field_text(st, f, v, sizeof(v));
		len += snprintf(out + len, n - len, "%s=%s;", f.key, v);
	}
}

// AddonInit, after ini_load: the clean flag starts as the file says (no file: 1)
void settings_clean_init()
{
	Settings eff;
	settings_effective(eff);
	options_text(eff, g_opt_basis, sizeof(g_opt_basis));
	g_clean_flag = g_saved_pending ? g_saved.clean_exit : true;
	g_clean_run_ms = 0;
	g_clean_last_tick = 0;
}

static int ini_build(char *out, size_t n, bool clean_exit)
{
	Settings st;
	settings_effective(st);
	int len = snprintf(out, n, "# Written by Watchmen Menu " WM_VERSION ". Edit only while the game is closed.\r\n"
		"# Comments are not kept: the add-on rewrites this file.\r\nformat=1\r\n[general]\r\nrestore_on_start=%d\r\nclean_exit=%d\r\nbordello_early=%d\r\n",
		g_restore_on_start ? 1 : 0, clean_exit ? 1 : 0, g_bordello_early ? 1 : 0);
	const char *sec = "";
	char v[64];
	for (const FieldDef &f : kFields)
	{
		if (len < 0 || (size_t)len >= n)
			return -1;
		if (strcmp(sec, f.sec))
		{
			sec = f.sec;
			len += snprintf(out + len, n - len, "[%s]\r\n", sec);
			if (!strcmp(sec, "teleport") && (size_t)len < n)
			{
				for (int i = 0; i < 4 && (size_t)len < n; ++i)
				{
					char sl[300];
					slot_text(g_tp[i], sl, sizeof(sl));
					len += snprintf(out + len, n - len, "slot%d=%s\r\n", i + 1, sl);
				}
			}
		}
		field_text(st, f, v, sizeof(v));
		if ((size_t)len < n)
			len += snprintf(out + len, n - len, "%s=%s\r\n", f.key, v);
	}
	if ((size_t)len < n)
		len += snprintf(out + len, n - len, "[hotkeys]\r\nenabled=%d\r\n", g_hk_enabled ? 1 : 0);
	for (int i = 0; i < HK_COUNT && len >= 0 && (size_t)len < n; ++i)
	{
		binding_name(g_hk[i], v, sizeof(v));
		len += snprintf(out + len, n - len, "%s=%s\r\n", kHk[i].key, v);
	}
	// 0.2.0-preview2 profile section (spec_saves.md section 5)
	if (len >= 0 && (size_t)len < n)
		len += snprintf(out + len, n - len, "[profile]\r\nprofile_dir=%s\r\nbackup_on_start=%d\r\neditor_file_mode=%d\r\nbackup_copy=%d\r\nbackup_copy_dir=%s\r\n",
			g_prof_ini_dir8, g_backup_on_start ? 1 : 0, g_editor_file_mode ? 1 : 0, g_backup_copy ? 1 : 0, g_backup_copy_dir8);
	return (len < 0 || (size_t)len >= n) ? -1 : len;
}

// 0.2.0-preview7 (review finding NIT-8): the file is written on a short-lived add-on thread, so FlushFileBuffers + write-through
// (a 5-30 ms hitch on the game thread [the review's estimate, not measured here]) no longer stalls a frame. The game thread still
// decides everything (clean flag, text, whether it changed) and collects the result in 'present' (ini_poll): the log line, the panel
// text and g_ini_last are set there, as before. One write at a time; a save asked for while one is in flight is done again from
// ini_poll once it finished (the newest text wins). Synchronous (old code path, on the calling thread) for: AddonUninit (closing,
// after waiting up to 2 s for a write in flight), "settings applied" (clean_exit=0 must be on disk before the restored options' hooks
// install on that same tick: the crash guard), and when CreateThread fails.
static volatile LONG g_iw_state = 0;      // 0 idle, 1 writing, 2 written, 3 failed (set by the writer with a full barrier)
static char g_iw_text[sizeof(g_ini_last)]; // the text being written (owned by the writer while g_iw_state == 1)
static int g_iw_len = 0;
static DWORD g_iw_err = 0;
static char g_iw_why[64] = "";
static bool g_iw_proven = false;          // a 'ran normally' save with clean_exit=1 in the text: log that line when written
static bool g_ini_retry = false;          // a save was asked for while a write was in flight
static char g_ini_retry_why[64] = "";
static CleanMode g_ini_retry_mode = CleanMode::normal;
#ifdef WM_SELFTEST
static volatile LONG g_iw_hold = 0;       // offline test: the writer waits while this is 1 (a slow disk)
extern "C" __declspec(dllexport) void wm_test_ini_hold(int on) { InterlockedExchange(&g_iw_hold, on ? 1 : 0); }
#endif

// the write itself (any thread): tmp + write-through + flush + MoveFileExW; the .tmp is deleted on failure
static bool ini_write_file(const char *text, int len, DWORD &err)
{
	wchar_t tmp[MAX_PATH + 8];
	wcscpy(tmp, g_ini_path);
	wcscat(tmp, L".tmp");
	HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
	bool ok = h != INVALID_HANDLE_VALUE;
	DWORD wrote = 0;
	if (ok)
	{
		ok = WriteFile(h, text, (DWORD)len, &wrote, nullptr) && wrote == (DWORD)len && FlushFileBuffers(h);
		CloseHandle(h);
	}
	ok = ok && MoveFileExW(tmp, g_ini_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	err = 0;
	if (!ok)
	{
		err = GetLastError();
		DeleteFileW(tmp);
	}
	return ok;
}

static DWORD WINAPI ini_write_proc(LPVOID)
{
#ifdef WM_SELFTEST
	while (InterlockedCompareExchange(&g_iw_hold, 0, 0))
		Sleep(1);
#endif
	DWORD err = 0;
	const bool ok = ini_write_file(g_iw_text, g_iw_len, err);
	g_iw_err = err;
	InterlockedExchange(&g_iw_state, ok ? 2 : 3); // full barrier: g_iw_err is visible before the state
	return 0;
}

static void ini_proven_note()
{
	wlog(lvl::info, "Settings: the level ran normally for %.0f s with these options; clean_exit=1 written.", g_clean_need_ms / 1000.0);
}

// the result of a write (game thread): the same log lines and panel texts as build 6's synchronous ini_save
static bool ini_finish(bool ok, DWORD err, const char *text, int len, const char *why, bool proven)
{
	if (!ok)
	{
		if (!g_ini_write_failed_logged)
			wlog(lvl::error, "Settings: could not write %s (error %lu); the menu keeps working without saving.", g_ini_path_utf8, err);
		g_ini_write_failed_logged = true;
		snprintf(g_ini_msg, sizeof(g_ini_msg), "could not be written (error %lu, see log)", err);
		return false;
	}
	memcpy(g_ini_last, text, (size_t)len + 1);
	g_ini_write_failed_logged = false;
	SYSTEMTIME t;
	GetLocalTime(&t);
	snprintf(g_ini_msg, sizeof(g_ini_msg), "saved at %02u:%02u:%02u (%s)", t.wHour, t.wMinute, t.wSecond, why);
	wlog(lvl::info, "Settings: %s written (%s).", g_ini_path_utf8, why);
	if (proven)
		ini_proven_note();
	return true;
}

// collect a finished write (game thread); true if one was collected
static bool ini_collect()
{
	const LONG st = InterlockedCompareExchange(&g_iw_state, 0, 0);
	if (st != 2 && st != 3)
		return false;
	ini_finish(st == 2, g_iw_err, g_iw_text, g_iw_len, g_iw_why, g_iw_proven);
	InterlockedExchange(&g_iw_state, 0);
	return true;
}

// wait (up to ms) for a write in flight and collect it; false if it is still running
static bool ini_wait_idle(DWORD ms)
{
	const ULONGLONG until = GetTickCount64() + ms;
	while (InterlockedCompareExchange(&g_iw_state, 0, 0) == 1 && GetTickCount64() < until)
		Sleep(1);
	ini_collect();
	return InterlockedCompareExchange(&g_iw_state, 0, 0) == 0;
}

// (re)load: no save waits from an earlier load; a write in flight (only possible if AddonUninit did not run) is waited for
static void ini_writer_reset()
{
	g_ini_retry = false;
	if (!ini_wait_idle(2000))
		wlog(lvl::warn, "Settings: a write of %s from the previous load is still running after 2 s.", g_ini_path_utf8);
}

// 'present' (every frame, before the save requests): a finished write's result, then a save that waited for it
void ini_poll()
{
	if (ini_collect() && g_ini_retry && InterlockedCompareExchange(&g_iw_state, 0, 0) == 0)
	{
		g_ini_retry = false;
		ini_save(g_ini_retry_why, g_ini_retry_mode);
	}
}

#ifdef WM_SELFTEST
// offline test: no write in flight, no result waiting, no save waiting
extern "C" __declspec(dllexport) int wm_test_ini_idle() { return InterlockedCompareExchange(&g_iw_state, 0, 0) == 0 && !g_ini_retry; }
// offline test: wait (up to ms) until the writer is idle, collecting results on the calling thread (the host's game thread) exactly as
// the next 'present' would (ini_poll), but without running a frame: the host reads the file after a save without extra game frames
extern "C" __declspec(dllexport) int wm_test_ini_settle(int ms)
{
	const ULONGLONG until = GetTickCount64() + (ULONGLONG)ms;
	while (!wm_test_ini_idle() && GetTickCount64() < until)
	{
		if (InterlockedCompareExchange(&g_iw_state, 0, 0) == 1)
			Sleep(1);
		else
			ini_poll();
	}
	return wm_test_ini_idle();
}
#endif

// writes only when the text differs from the last one written; tmp + write-through + flush + MoveFileExW.
// clean_exit: options changed since the last save -> 0 (unless the file holds no option at all); 'proven' (the level ran
// normally long enough with these options) -> 1 if the options did not change meanwhile; 'closing' (AddonUninit) -> 1.
// 0.2.0-preview7 (NIT-8): true = the file is current, or a write was started / queued (its result is logged by ini_poll).
bool ini_save(const char *why, CleanMode mode, bool sync)
{
	if (!g_ini_path[0])
		return false;
	if (mode == CleanMode::closing)
		sync = true;
	if (InterlockedCompareExchange(&g_iw_state, 0, 0) != 0)
	{
		if (!sync)
		{
			// a write is in flight (or its result not collected yet): this save is made again from ini_poll, with the newest text
			if (!g_ini_retry || mode == CleanMode::proven)
				g_ini_retry_mode = mode;
			snprintf(g_ini_retry_why, sizeof(g_ini_retry_why), "%s", why);
			g_ini_retry = true;
			return true;
		}
		if (!ini_wait_idle(2000))
		{
			// never two writers of the same .tmp / target: this save is skipped (at AddonUninit that leaves clean_exit as it was, so
			// the next start may show the crash-guard banner: the safe side)
			wlog(lvl::warn, "Settings: the previous write of %s did not finish within 2 s; this save (%s) is skipped.", g_ini_path_utf8, why);
			return false;
		}
	}
	if (sync)
		g_ini_retry = false; // this write carries the newest text
	{
		Settings eff;
		settings_effective(eff);
		char opt[sizeof(g_opt_basis)];
		options_text(eff, opt, sizeof(opt));
		if (strcmp(opt, g_opt_basis))
		{
			snprintf(g_opt_basis, sizeof(g_opt_basis), "%s", opt);
			g_clean_flag = !settings_has_options(eff);
			g_clean_run_ms = 0;
		}
		else if (mode == CleanMode::proven)
			g_clean_flag = true;
		if (mode == CleanMode::closing)
			g_clean_flag = true;
	}
	static char text[sizeof(g_ini_last)];
	const int len = ini_build(text, sizeof(text), g_clean_flag);
	if (len < 0)
		return false;
	const bool proven = mode == CleanMode::proven && g_clean_flag;
	if (!strcmp(text, g_ini_last))
	{
		if (proven)
			ini_proven_note();
		return true;
	}
	if (!sync && InterlockedCompareExchange(&g_iw_state, 0, 0) == 0)
	{
		memcpy(g_iw_text, text, (size_t)len + 1);
		g_iw_len = len;
		snprintf(g_iw_why, sizeof(g_iw_why), "%s", why);
		g_iw_proven = proven;
		InterlockedExchange(&g_iw_state, 1);
		pin_self(); // the thread runs add-on code (the add-on is pinned anyway once anything is installed)
		HANDLE h = CreateThread(nullptr, 0, &ini_write_proc, nullptr, 0, nullptr);
		if (h)
		{
			CloseHandle(h);
			return true;
		}
		InterlockedExchange(&g_iw_state, 0); // no thread: the old synchronous write below
	}
	DWORD err = 0;
	const bool ok = ini_write_file(text, len, err);
	return ini_finish(ok, err, text, len, why, proven);
}

// merge the saved settings into g_want: a field the user already changed in this session (menu or hotkey) wins
static int settings_merge_saved(char *list, size_t n, int *kept_out)
{
	const Settings d;
	int applied = 0, kept = 0;
	int len = 0;
	list[0] = 0;
	for (int i = 0; i < kFieldCount; ++i)
	{
		const FieldDef &f = kFields[i];
		if (field_eq(g_saved.st, d, f))
			continue;
		if (g_field_dirty[i])
		{
			++kept;
			continue;
		}
		field_copy(g_want, g_saved.st, f);
		++applied;
		char v[32];
		field_text(g_want, f, v, sizeof(v));
		if (len >= 0 && (size_t)len < n)
			len += f.t == FT::b ? snprintf(list + len, n - len, "%s%s", applied > 1 ? ", " : "", f.key) :
				snprintf(list + len, n - len, "%s%s %s", applied > 1 ? ", " : "", f.key, v);
	}
	if (kept_out)
		*kept_out = kept;
	return applied;
}

void settings_apply_saved(const char *how)
{
	char list[600];
	int kept = 0;
	const bool bordello_was = g_want.bordello;
	const int n = settings_merge_saved(list, sizeof(list), &kept);
	g_saved_pending = false;
	g_settings_applied = true;
	g_settings_apply_done = true;
	g_unclean_banner = false;
	g_bordello_restored_late = !bordello_was && g_want.bordello && !g_bordello_early_done;
	settings_sync_seen();
	wlog(lvl::info, "Settings: restored from watchmen_menu.ini%s: %s (%d items%s).", how, n ? list : "nothing to change", n,
		kept ? ", some kept as you set them" : "");
	g_opt_basis[0] = 0;              // the options are now in effect: clean_exit=0 until they have run normally
	ini_save("settings applied", CleanMode::normal, true); // written before the hooks install on this same tick (synchronous: NIT-8)
}

// 'present': the first-in-level-frame decision (spec C 3.3), once per add-on load
void settings_first_frame(const Status &s)
{
	if (g_settings_apply_done || !g_saved.have)
		return;
	// bordello_early: only the Bordello box, at the first frame with the scripts running (main menu included)
	if (g_bordello_early && !g_bordello_early_done && s.clm && g_restore_on_start && !g_unclean_banner)
	{
		g_bordello_early_done = true;
		if (g_saved.st.bordello && !g_want.bordello)
		{
			g_want.bordello = true;
			settings_sync_seen();
			wlog(lvl::info, "Settings: Bordello restore switched on early (bordello_early=1), so the first level loads restored.");
		}
	}
	// 0.2.0-preview18: the variant shuffle box, also at the first frame with the scripts running, because outfits are picked while
	// the first level loads (before the rest of the saved settings are applied)
	if (!g_vshuffle_early_done && s.clm && g_restore_on_start && !g_unclean_banner)
	{
		g_vshuffle_early_done = true;
		if (g_saved.st.variant_shuffle && !g_want.variant_shuffle)
		{
			g_want.variant_shuffle = true;
			settings_sync_seen();
			wlog(lvl::info, "Settings: variant shuffle switched on early, so the first level's outfits are already drawn at random.");
		}
		// 0.2.0-preview24: the dancer outfits box likewise (outfits are picked while the first level loads)
		if (g_saved.st.bordello_dancers && !g_want.bordello_dancers)
		{
			g_want.bordello_dancers = true;
			settings_sync_seen();
			wlog(lvl::info, "Settings: dancer outfits allowed early, so the first level can already hand them out.");
		}
		if (!g_saved.st.bordello_variants && g_want.bordello_variants)
		{
			g_want.bordello_variants = false;
			settings_sync_seen();
			wlog(lvl::info, "Settings: variants Dominatrix_11 .. _20 held back early, so the first level already leaves them out.");
		}
	}
	bool hero_alive = false;
	for (const Hero &h : s.hero)
		hero_alive |= h.found && h.health > 0.0f;
	if (!s.clm || !s.level_loaded || s.loading || !hero_alive || s.game_mode < 1 || s.game_mode > 3)
		return;
	g_settings_apply_done = true;
	if (!g_restore_on_start)
	{
		g_unclean_banner = false; // nothing was going to be applied anyway
		wlog(lvl::info, "Settings: restore_on_start=0, saved settings not applied (button 'Apply saved settings'). Options you "
			"change are saved; the others keep their saved values.");
		return;
	}
	if (g_unclean_banner)
	{
		wlog(lvl::warn, "Settings: the last session did not end normally; saved settings were not applied (buttons 'Apply saved settings' / "
			"'Discard saved settings'). Options you change are saved; the others keep their saved values.");
		return;
	}
	settings_apply_saved("");
}

// saved settings are no longer pending: what the menu shows now is what the file holds
void settings_drop_pending()
{
	g_saved_pending = false;
	g_settings_apply_done = true; // never merged in later (a reset / switch-off is final)
	g_unclean_banner = false;
	memset(g_field_dirty, 0, sizeof(g_field_dirty));
}

void settings_reset_all()
{
	settings_drop_pending();
	g_saved = SavedFile();
	hk_reset_defaults();
	g_hk_enabled = true;
	memset(g_tp, 0, sizeof(g_tp));
	g_restore_on_start = true;
	g_bordello_early = false;
	g_editor_file_mode = false; // the [profile] defaults; profile_dir= and the backup boxes are kept
	const Settings keep = g_want;
	g_want = Settings();
	g_want.freeze_now = keep.freeze_now;
	settings_sync_seen();
	wlog(lvl::info, "Settings: reset to defaults (every option off, hotkeys back to their defaults, teleport slots cleared).");
}

static const char *hk_state(bool on) { return on ? "ON" : "OFF"; }

static void hk_fire(int i, const Status &s)
{
	char name[48];
	binding_name(g_hk[i], name, sizeof(name));
	const ULONGLONG now = GetTickCount64();
	bool toggled = true;
	char what[120] = "";
	switch (i)
	{
	case HK_INVULN:
		g_want.invuln = !g_want.invuln;
		g_want.partner_invuln = g_want.invuln; // as the box in the menu: the partner follows (0.1.x behaviour)
		snprintf(what, sizeof(what), "Invulnerable heroes %s%s", hk_state(g_want.invuln), g_ai_prot_on && !g_want.invuln ? " (on anyway while the heroes are swapped)" : "");
		break;
	case HK_METER:
		g_want.meter = !g_want.meter;
		snprintf(what, sizeof(what), "Infinite rage / charge %s", hk_state(g_want.meter));
		break;
	case HK_SPEED:
		g_want.speed_on = !g_want.speed_on;
		snprintf(what, sizeof(what), "Game speed %s (%.2fx)", hk_state(g_want.speed_on), g_want.speed);
		break;
	case HK_FREEZE:
		g_want.freeze_now = !g_want.freeze_now;
		toggled = false;
		snprintf(what, sizeof(what), "Freeze %s", hk_state(g_want.freeze_now));
		break;
	case HK_MOOD: // preview5: default -> never attack -> aggressive -> default ("ignore you (idle)" from the menu only)
		g_want.mood = g_want.mood == 0 ? 1 : g_want.mood == 1 ? 2 : 0;
		snprintf(what, sizeof(what), "Enemy mood %s", g_want.mood == 0 ? "game default" : mood_name(g_want.mood));
		break;
	case HK_ONE_HIT:
		g_want.one_hit = !g_want.one_hit;
		snprintf(what, sizeof(what), "One-hit kills %s", hk_state(g_want.one_hit));
		break;
	case HK_NEVER_ATTACK:
		g_want.mood = g_want.mood == 1 ? 0 : 1;
		snprintf(what, sizeof(what), "Enemies never attack %s", hk_state(g_want.mood == 1));
		break;
	case HK_KNOCKBACK:
		if (g_want.knockback > 1.0f)
		{
			g_kb_last = g_want.knockback;
			g_want.knockback = 1.0f;
		}
		else
			g_want.knockback = g_kb_last > 1.0f && g_kb_last <= 20.0f ? g_kb_last : 5.0f;
		snprintf(what, sizeof(what), "Enemy knockback x%.1f", g_want.knockback);
		break;
	case HK_KNOCK_RAGDOLL:
		g_want.knock_ragdoll = !g_want.knock_ragdoll;
		snprintf(what, sizeof(what), "Ragdoll on every hit %s", hk_state(g_want.knock_ragdoll));
		break;
	case HK_VOID_RESCUE:
		g_want.void_rescue = g_want.void_rescue == 0 ? 1 : 0;
		snprintf(what, sizeof(what), "Void rescue %s", g_want.void_rescue ? "automatic" : "OFF");
		break;
	case HK_SPEED_025: case HK_SPEED_05: case HK_SPEED_1: case HK_SPEED_2:
		g_want.speed_on = true;
		g_want.speed = i == HK_SPEED_025 ? 0.25f : i == HK_SPEED_05 ? 0.5f : i == HK_SPEED_1 ? 1.0f : 2.0f;
		snprintf(what, sizeof(what), "Game speed %.2fx", g_want.speed);
		break;
	case HK_TP_SAVE1: case HK_TP_SAVE2: case HK_TP_SAVE3: case HK_TP_SAVE4:
	{
		const int slot = i == HK_TP_SAVE1 ? 0 : i == HK_TP_SAVE2 ? 1 : i == HK_TP_SAVE3 ? 2 : 3;
		push_action(Action::tp_save, slot);
		toggled = false;
		snprintf(what, sizeof(what), "Teleport: save slot %d", slot + 1);
		break;
	}
	case HK_TP_GO1: case HK_TP_GO2: case HK_TP_GO3: case HK_TP_GO4:
	{
		const int slot = i == HK_TP_GO1 ? 0 : i == HK_TP_GO2 ? 1 : i == HK_TP_GO3 ? 2 : 3;
		push_action(Action::tp_go, slot);
		toggled = false;
		snprintf(what, sizeof(what), "Teleport: go to slot %d", slot + 1);
		break;
	}
	case HK_RESTART_CP: case HK_RESTART_LEVEL:
		toggled = false;
		if (g_hk_r8_at[i] && now - g_hk_r8_at[i] < 3000)
		{
			// the confirmed double press was refused only because a cutscene holds the player: this press loads anyway
			g_hk_r8_at[i] = g_hk_double_at[i] = 0;
			push_action(i == HK_RESTART_CP ? Action::restart_cp : Action::restart_level, 1);
			snprintf(what, sizeof(what), "%s (load anyway)", i == HK_RESTART_CP ? "Restart at last checkpoint" : "Restart level from the start");
		}
		else if (g_hk_double_at[i] && now - g_hk_double_at[i] < 3000)
		{
			g_hk_double_at[i] = 0;
			push_action(i == HK_RESTART_CP ? Action::restart_cp : Action::restart_level, 1);
			snprintf(what, sizeof(what), "%s (confirmed)", i == HK_RESTART_CP ? "Restart at last checkpoint" : "Restart level from the start");
		}
		else
		{
			g_hk_double_at[i] = now;
			snprintf(what, sizeof(what), "press again within 3 s to %s", i == HK_RESTART_CP ? "reload at the last checkpoint" : "restart the level from the start");
		}
		break;
	case HK_STATUS:
		push_action(Action::log_status_now);
		toggled = false;
		snprintf(what, sizeof(what), "status line");
		break;
	case HK_REPORT:
		push_action(Action::report, 1);
		toggled = false;
		snprintf(what, sizeof(what), "send logs (make a report folder)");
		break;
	default:
		if (!cam_hk_fire(i, what, sizeof(what), toggled) && // 0.2.0-preview6 camera group
			!ov_hk_fire(i, what, sizeof(what), toggled) &&  // 0.2.0-preview6 overlays group
			!pg_hk_fire(i, what, sizeof(what), toggled) &&  // 0.2.0-preview6 physics group
			!ai_hk_fire(i, what, sizeof(what), toggled) &&  // 0.2.0-preview6 ai_heroes group
			!ms_hk_fire(i, what, sizeof(what), toggled))    // 0.2.0-preview6 misc group
			return;
		break;
	}
	(void)s;
	snprintf(g_hk_last, sizeof(g_hk_last), "%s: %s", name, what);
	wlog(lvl::info, "Hotkey %s: %s.", name, what);
	if (toggled)
		g_ini_save_at = now + 2000;
}
