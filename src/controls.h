// controls.h - Watchmen Menu 0.2.0-preview6, overlays group: the controls viewer. Decodes SettingsState.m_emetadevicebuttonmap
// of SETTINGS.kpw (no game memory; pure code, tested by test_host/ov_test.cpp on the real fixture).
//
// Format [measured on the user's two SETTINGS.kpw copies; toolkit level_meta.button_map]: key 0x37A4037B, type
// list(list(list(list(integer)))) 0x2BF20FB4; nested lists, each a count followed by its elements:
//   devices (SAVE_DEVICES) -> players -> logical buttons (LOGICAL_INPUT_BUTTON, 41 slots) -> up to 3 codes; -1 = none.
// Code names [code]: GamepadButton (0x4D3514) on the pad devices; KeyboardKeys (DirectInput scan codes, 0x4CC842) on
// KEYBOARD_MOUSE below 256, 256 + MouseButtons (0x4DB801) for the mouse (the 256 offset is [inferred] from the fit: every
// code in both files then has a name).
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include "kpw.h"

namespace ctl {

constexpr uint32_t kButtonMapKey = 0x37A4037Bu;
constexpr uint32_t kMaxCount = 64; // every count must be <= 64 (shipped shape 6 x 2 x 41 x 3)

struct BindRow { uint8_t device, player, button, ncodes; int32_t codes[3]; };

static inline const char *device_name(int d)
{
	static const char *const k[] = { "X360_PS3", "KEYBOARD_MOUSE", "GENERIC_PC_GAMEPAD", "LOGITECH_RUMBLEPAD_2", "SMARTJOY_PLUS_ADAPTOR",
		"TIGERGAME_PS_PS2_GAME_CONTROLLER_ADAPTER" };
	return d >= 0 && d <= 5 ? k[d] : nullptr;
}

// LOGICAL_INPUT_BUTTON (ProjectLib 0x80D17A..0x80D3B8 [code]); values not registered are nullptr (shown as #n)
static inline const char *button_name(int b)
{
	switch (b)
	{
	case 0: return "MENU_UP"; case 1: return "MENU_DOWN"; case 2: return "MENU_SELECT"; case 3: return "MENU_BACK"; case 4: return "MENU_START";
	case 5: return "MENU_LEFT"; case 6: return "MENU_RIGHT"; case 7: return "MENU_ABILITIES"; case 8: return "MENU_JOIN_COOP__PC_EDITOR_ONLY";
	case 11: return "DEBUG_MOVE_UP"; case 12: return "DEBUG_MOVE_DOWN"; case 13: return "DEBUG_MOVE_SPRINT"; case 18: return "CAMERA_LOOK_AT_WAYPOINT";
	case 20: return "PLAYER_TARGET"; case 21: return "PLAYER_ATTACK_0"; case 22: return "PLAYER_ATTACK_1"; case 23: return "PLAYER_ATTACK_2";
	case 24: return "PLAYER_USE"; case 25: return "PLAYER_SPECIAL_ATTACK_1"; case 26: return "PLAYER_COUNTER_ATTACK";
	case 27: return "PLAYER_SPECIAL_ATTACK_2"; case 28: return "PLAYER_DEFEND"; case 30: return "MOVEMENT_STICK_UP"; case 31: return "MOVEMENT_STICK_DOWN";
	case 32: return "MOVEMENT_STICK_LEFT"; case 33: return "MOVEMENT_STICK_RIGHT"; case 34: return "CAMERA_CENTER"; case 35: return "CAMERA_LOOK_AT_PARTNER";
	case 36: return "CAMERA_STICK_UP"; case 37: return "CAMERA_STICK_DOWN"; case 38: return "CAMERA_STICK_LEFT"; case 39: return "CAMERA_STICK_RIGHT";
	default: return nullptr;
	}
}

// readable action name ([inferred] from the names; DEBUG_* are marked as not used in retail)
static inline void action_label(int b, char *out, size_t n)
{
	switch (b)
	{
	case 0: snprintf(out, n, "Menu up"); return;
	case 1: snprintf(out, n, "Menu down"); return;
	case 2: snprintf(out, n, "Menu select"); return;
	case 3: snprintf(out, n, "Menu back"); return;
	case 4: snprintf(out, n, "Menu start / pause"); return;
	case 5: snprintf(out, n, "Menu left"); return;
	case 6: snprintf(out, n, "Menu right"); return;
	case 7: snprintf(out, n, "Menu abilities"); return;
	case 8: snprintf(out, n, "Menu join co-op"); return;
	case 18: snprintf(out, n, "Camera: look at waypoint"); return;
	case 20: snprintf(out, n, "Target"); return;
	case 21: snprintf(out, n, "Attack 0 (fast)"); return;
	case 22: snprintf(out, n, "Attack 1 (strong)"); return;
	case 23: snprintf(out, n, "Attack 2"); return;
	case 24: snprintf(out, n, "Use"); return;
	case 25: snprintf(out, n, "Special 1"); return;
	case 26: snprintf(out, n, "Counter attack"); return;
	case 27: snprintf(out, n, "Special 2"); return;
	case 28: snprintf(out, n, "Block"); return;
	case 30: snprintf(out, n, "Move up"); return;
	case 31: snprintf(out, n, "Move down"); return;
	case 32: snprintf(out, n, "Move left"); return;
	case 33: snprintf(out, n, "Move right"); return;
	case 34: snprintf(out, n, "Camera: centre"); return;
	case 35: snprintf(out, n, "Camera: look at partner"); return;
	case 36: snprintf(out, n, "Camera up"); return;
	case 37: snprintf(out, n, "Camera down"); return;
	case 38: snprintf(out, n, "Camera left"); return;
	case 39: snprintf(out, n, "Camera right"); return;
	default: break;
	}
	const char *nm = button_name(b);
	if (nm && !strncmp(nm, "DEBUG_", 6))
		snprintf(out, n, "%s (debug, not used in retail)", nm);
	else if (nm)
		snprintf(out, n, "%s", nm);
	else
		snprintf(out, n, "#%d", b);
}
static inline bool is_debug(int b) { const char *nm = button_name(b); return nm && !strncmp(nm, "DEBUG_", 6); }

// KeyboardKeys (DirectInput scan codes) without the KEY_ prefix, readable spelling [code: 0x4CC842]
static inline const char *key_name(int c)
{
	switch (c)
	{
	case 1: return "Escape"; case 2: return "1"; case 3: return "2"; case 4: return "3"; case 5: return "4"; case 6: return "5"; case 7: return "6";
	case 8: return "7"; case 9: return "8"; case 10: return "9"; case 11: return "0"; case 12: return "Minus"; case 13: return "Equals";
	case 14: return "Backspace"; case 15: return "Tab"; case 16: return "Q"; case 17: return "W"; case 18: return "E"; case 19: return "R";
	case 20: return "T"; case 21: return "Y"; case 22: return "U"; case 23: return "I"; case 24: return "O"; case 25: return "P";
	case 26: return "LBracket"; case 27: return "RBracket"; case 28: return "Return"; case 29: return "LControl"; case 30: return "A";
	case 31: return "S"; case 32: return "D"; case 33: return "F"; case 34: return "G"; case 35: return "H"; case 36: return "J"; case 37: return "K";
	case 38: return "L"; case 39: return "Semicolon"; case 40: return "Apostrophe"; case 41: return "Grave"; case 42: return "LShift";
	case 43: return "Backslash"; case 44: return "Z"; case 45: return "X"; case 46: return "C"; case 47: return "V"; case 48: return "B";
	case 49: return "N"; case 50: return "M"; case 51: return "Comma"; case 52: return "Period"; case 53: return "Slash"; case 54: return "RShift";
	case 55: return "NumpadMultiply"; case 56: return "LAlt"; case 57: return "Space"; case 58: return "CapsLock"; case 59: return "F1";
	case 60: return "F2"; case 61: return "F3"; case 62: return "F4"; case 63: return "F5"; case 64: return "F6"; case 65: return "F7";
	case 66: return "F8"; case 67: return "F9"; case 68: return "F10"; case 69: return "NumLock"; case 70: return "ScrollLock";
	case 71: return "Numpad7"; case 72: return "Numpad8"; case 73: return "Numpad9"; case 74: return "Subtract"; case 75: return "Numpad4";
	case 76: return "Numpad5"; case 77: return "Numpad6"; case 78: return "NumpadAdd"; case 79: return "Numpad1"; case 80: return "Numpad2";
	case 81: return "Numpad3"; case 82: return "Numpad0"; case 83: return "Decimal"; case 87: return "F11"; case 88: return "F12";
	case 100: return "F13"; case 101: return "F14"; case 102: return "F15"; case 112: return "Kana"; case 121: return "Convert";
	case 123: return "NoConvert"; case 125: return "Yen"; case 141: return "NumpadEquals"; case 145: return "At"; case 146: return "Colon";
	case 148: return "Kanji"; case 150: return "AX"; case 151: return "Unlabeled"; case 156: return "NumpadEnter"; case 157: return "RControl";
	case 179: return "NumpadComma"; case 181: return "Divide"; case 183: return "SysRq"; case 184: return "RAlt"; case 197: return "Pause";
	case 199: return "Home"; case 200: return "Up"; case 201: return "PageUp"; case 203: return "Left"; case 205: return "Right"; case 207: return "End";
	case 208: return "Down"; case 209: return "PageDown"; case 210: return "Insert"; case 211: return "Delete"; case 219: return "LWin";
	case 220: return "RWin"; case 221: return "Apps";
	default: return nullptr;
	}
}
// GamepadButton [code: 0x4D3514] with the usual face-button names as a hint
static inline const char *pad_name(int c)
{
	static const char *const k[16] = { "D-pad up", "D-pad down", "D-pad left", "D-pad right", "Start", "Back / Select", "L stick click",
		"R stick click", "LB", "RB", "Button down (A / Cross)", "Button right (B / Circle)", "Button left (X / Square)", "Button up (Y / Triangle)",
		"LT", "RT" };
	return c >= 0 && c < 16 ? k[c] : nullptr;
}
static inline const char *mouse_name(int c) { return c == 1 ? "Left" : c == 2 ? "Middle" : c == 4 ? "Right" : nullptr; }

// name of one code of a device: device 1 (KEYBOARD_MOUSE) keys / "Mouse X"; the others pad names; unknown "code n"
static inline void code_name(int device, int32_t code, char *out, size_t n)
{
	const char *nm = nullptr;
	if (device == 1)
	{
		if (code >= 256)
		{
			nm = mouse_name(code - 256);
			if (nm)
			{
				snprintf(out, n, "Mouse %s", nm);
				return;
			}
		}
		else
			nm = key_name(code);
	}
	else
		nm = pad_name(code);
	if (nm)
		snprintf(out, n, "%s", nm);
	else
		snprintf(out, n, "code %d", (int)code);
}

static inline bool fail(char *why, size_t wn, const char *msg)
{
	if (why && wn)
		snprintf(why, wn, "%s", msg);
	return false;
}

// decodes the button map record; rows with at least one code != -1. False (and 'why') when any count is above 64, a
// list runs past the end, or words are left over.
static inline bool button_map(const kpw::Record &r, std::vector<BindRow> &out, char *why, size_t wn, size_t *words_used = nullptr)
{
	out.clear();
	const std::vector<uint32_t> &w = r.w;
	size_t p = 0;
	auto next = [&](uint32_t &v) -> bool { if (p >= w.size()) return false; v = w[p++]; return true; };
	uint32_t nd;
	if (!next(nd) || nd > kMaxCount)
		return fail(why, wn, "the button map does not decode (device count)");
	for (uint32_t d = 0; d < nd; ++d)
	{
		uint32_t np;
		if (!next(np) || np > kMaxCount)
			return fail(why, wn, "the button map does not decode (player count)");
		for (uint32_t pl = 0; pl < np; ++pl)
		{
			uint32_t nb;
			if (!next(nb) || nb > kMaxCount)
				return fail(why, wn, "the button map does not decode (button count)");
			for (uint32_t b = 0; b < nb; ++b)
			{
				uint32_t nc;
				if (!next(nc) || nc > kMaxCount)
					return fail(why, wn, "the button map does not decode (code count)");
				BindRow row = {};
				row.device = (uint8_t)d, row.player = (uint8_t)pl, row.button = (uint8_t)b;
				for (uint32_t c = 0; c < nc; ++c)
				{
					uint32_t v;
					if (!next(v))
						return fail(why, wn, "the button map does not decode (codes run past the end)");
					if ((int32_t)v != -1 && row.ncodes < 3)
						row.codes[row.ncodes++] = (int32_t)v;
				}
				if (row.ncodes)
					out.push_back(row);
			}
		}
	}
	if (words_used)
		*words_used = p;
	if (p != w.size())
		return fail(why, wn, "the button map does not decode (words left over)");
	return true;
}

// the button map record of a parsed SETTINGS.kpw (nullptr when absent or present twice)
static inline const kpw::Record *find_map(const kpw::File &f)
{
	const kpw::Record *hit = nullptr;
	for (const kpw::Record &r : f.recs)
		if (r.key == kButtonMapKey && r.type == kpw::kList4Int)
		{
			if (hit)
				return nullptr;
			hit = &r;
		}
	return hit;
}

// a string record (controller product names) as text
static inline bool string_record(const kpw::File &f, uint32_t key, char *out, size_t n)
{
	out[0] = 0;
	for (const kpw::Record &r : f.recs)
		if (r.key == key && r.type == kpw::kString && !r.w.empty())
		{
			const size_t bytes = (r.w.size() - 1) * 4;
			size_t i = 0;
			for (; i < bytes && i + 1 < n; ++i)
			{
				const char c = (char)(r.w[1 + i / 4] >> (8 * (i % 4)));
				if (!c)
					break;
				out[i] = (c >= 0x20 && c < 0x7F) ? c : '?';
			}
			out[i] = 0;
			return true;
		}
	return false;
}
static inline int int_record(const kpw::File &f, uint32_t key, int dflt)
{
	for (const kpw::Record &r : f.recs)
		if (r.key == key && !r.w.empty() && (r.type == kpw::kTruth || r.type == kpw::kInteger))
			return (int)(int32_t)r.w[0];
	return dflt;
}
constexpr uint32_t kKeyProduct1 = 0x812686F6u, kKeyProduct2 = 0x81268636u, kKeyKeyboardOnly = 0x15282AC0u;

} // namespace ctl
