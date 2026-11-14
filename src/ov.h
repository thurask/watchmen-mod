// ov.h - Watchmen Menu 0.2.0-preview6, overlays group: pure math and pure logic (no game memory, no ImGui, no logging),
// so test_host/ov_test.cpp can check every rule on its own. Source: s20/research_overlays.md.
//
// Evidence words used below: [code] read from code (decompile / exe bytes), [measured] seen in files, [inferred] likely.
//
//   * world-to-screen: the engine keeps this frame's view V (MasterRA +0x180), projection P (+0x140) and VP = V*P
//     (+0x1C0); D3D row-vector convention, left-handed PerspectiveFovLH (0x42BB74) [code]. The lens-flare code 0x4BD679
//     projects a point the same way: behind the camera when w <= 0.001, sx = (x/w*0.5+0.5)*W, sy = (0.5-y/w*0.5)*H [code].
//   * damage ring: the DecreaseHealth exit hook (any thread the game runs it on) pushes fixed records; 'present' drains.
//   * engine log: safe printf subset for the compiled-out debug prints, channel rule of 0x4139EE, a line ring with repeat
//     collapse and a per-site rate limit.
#pragma once
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace ov {

// ======================================================================================== world-to-screen
// D3DXMatrixPerspectiveFovLH as built by 0x42BB74 [code]: c = 1/tan(fov/2); P00 = c/aspect, P11 = c, P22 = f/(f-n),
// P23 = 1, P32 = -n*f/(f-n), everything else 0. Row-major, 16 floats.
static inline void perspective_lh(float fov_deg, float aspect, float n, float f, float P[16])
{
	memset(P, 0, 16 * sizeof(float));
	const float c = 1.0f / tanf(fov_deg * 0.017453292f * 0.5f);
	P[0] = c / aspect;
	P[5] = c;
	P[10] = f / (f - n);
	P[11] = 1.0f;
	P[14] = -n * f / (f - n);
}

// out = a * b (row-major 4x4; out may not alias a or b)
static inline void mat_mul(const float a[16], const float b[16], float out[16])
{
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < 4; ++c)
		{
			float s = 0.0f;
			for (int k = 0; k < 4; ++k)
				s += a[r * 4 + k] * b[k * 4 + c];
			out[r * 4 + c] = s;
		}
}

static inline void mat_identity(float m[16])
{
	memset(m, 0, 16 * sizeof(float));
	m[0] = m[5] = m[10] = m[15] = 1.0f;
}

// inverse of an affine row-vector matrix (3x3 part any invertible matrix, translation in row 3, column 3 = 0 0 0 1);
// false when the 3x3 part is singular
static inline bool mat_inverse_affine(const float m[16], float out[16])
{
	const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
	const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
	const float det = a * A + b * B + c * C;
	if (!(fabsf(det) > 1e-12f))
		return false;
	const float id = 1.0f / det;
	float r[9] = { A * id, -(b * i - c * h) * id, (b * f - c * e) * id,
		B * id, (a * i - c * g) * id, -(a * f - c * d) * id,
		C * id, -(a * h - b * g) * id, (a * e - b * d) * id };
	mat_identity(out);
	for (int y = 0; y < 3; ++y)
		for (int x = 0; x < 3; ++x)
			out[y * 4 + x] = r[y * 3 + x];
	// t' = -t * R^-1
	for (int x = 0; x < 3; ++x)
		out[12 + x] = -(m[12] * r[0 * 3 + x] + m[13] * r[1 * 3 + x] + m[14] * r[2 * 3 + x]);
	return true;
}

static inline float max_abs_diff(const float *a, const float *b, int n)
{
	float m = 0.0f;
	for (int i = 0; i < n; ++i)
	{
		const float d = fabsf(a[i] - b[i]);
		if (!(d <= m)) // NaN counts as a difference
			m = isfinite(d) ? d : INFINITY;
	}
	return m;
}

static inline bool finite_all(const float *v, int n, float lim = 1.0e7f)
{
	for (int i = 0; i < n; ++i)
		if (!isfinite(v[i]) || v[i] <= -lim || v[i] >= lim)
			return false;
	return true;
}

// what cam_read collects once per frame (MasterRA block) [code: 0x560CBA, 0x563DD5]
struct CamIn
{
	float V[16], P[16], VP[16];
	float pos[3];
	uint32_t cam;          // M+0x58 camera node of the last viewport
	int32_t vp_index;      // M+0x200
	int32_t vp_count;      // [0xE165C8] & 0xFFFFFF
};

// per-frame checks (cheap); nullptr = usable, else the reason
static inline const char *cam_check_fast(const CamIn &c)
{
	if (!finite_all(c.VP, 16) || !finite_all(c.pos, 3))
		return "camera values are not finite";
	if (c.vp_count < 1)
		return "no camera this frame";
	if (c.vp_index != c.vp_count - 1 || c.vp_index != 0)
		return "several cameras this frame";
	if (!c.cam)
		return "no camera node";
	if (!(fabsf(c.VP[3]) + fabsf(c.VP[7]) + fabsf(c.VP[11]) + fabsf(c.VP[15]) > 1e-6f))
		return "camera matrix has no depth column";
	return nullptr;
}

// the once-per-second consistency check: VP == V*P, P is a left-handed perspective (P23 = 1, P33 = 0)
static inline const char *cam_check_full(const CamIn &c, float *residual = nullptr)
{
	if (!finite_all(c.V, 16) || !finite_all(c.P, 16))
		return "camera values are not finite";
	float vp[16];
	mat_mul(c.V, c.P, vp);
	float mx = 1.0f;
	for (int i = 0; i < 16; ++i)
		if (fabsf(c.VP[i]) > mx)
			mx = fabsf(c.VP[i]);
	const float r = max_abs_diff(vp, c.VP, 16);
	if (residual)
		*residual = r;
	if (!(r <= 1e-3f * mx))
		return "camera matrices disagree";
	if (!(fabsf(c.P[11] - 1.0f) <= 1e-4f) || !(fabsf(c.P[15]) <= 1e-4f))
		return "camera matrices disagree";
	return nullptr;
}

// fov (vertical, degrees), aspect, near, far from P (0x42BB74 inverted) [code]
static inline void cam_derive(const float P[16], float &fov, float &aspect, float &nearc, float &farc)
{
	fov = P[5] != 0.0f ? 2.0f * atanf(1.0f / P[5]) * 57.29578f : NAN;
	aspect = P[0] != 0.0f ? P[5] / P[0] : NAN;
	nearc = P[10] != 0.0f ? -P[14] / P[10] : NAN;
	farc = (1.0f - P[10]) != 0.0f ? P[14] / (1.0f - P[10]) : NAN;
}

// world point -> normalised device coordinates (x, y in -1..1, +y up) and depth (= clip w, metres in front of the camera).
// false: behind the camera / on its plane (w <= 0.001, as the engine 0x4BD679), outside 0..1 depth, or more than 20 %
// outside the screen (labels slide off instead of popping)
static inline bool w2ndc(const float vp[16], const float p[3], float ndc[2], float *depth)
{
	float clip[4];
	for (int j = 0; j < 4; ++j)
		clip[j] = p[0] * vp[0 * 4 + j] + p[1] * vp[1 * 4 + j] + p[2] * vp[2 * 4 + j] + vp[3 * 4 + j];
	if (!(clip[3] > 0.001f))
		return false;
	const float nx = clip[0] / clip[3], ny = clip[1] / clip[3], nz = clip[2] / clip[3];
	if (!(nz >= 0.0f && nz <= 1.0f) || !(fabsf(nx) <= 1.2f) || !(fabsf(ny) <= 1.2f))
		return false;
	ndc[0] = nx;
	ndc[1] = ny;
	if (depth)
		*depth = clip[3];
	return true;
}

static inline void ndc_to_px(const float ndc[2], float W, float H, float out[2])
{
	out[0] = (ndc[0] * 0.5f + 0.5f) * W;
	out[1] = (0.5f - ndc[1] * 0.5f) * H;
}

static inline bool w2s(const float vp[16], const float p[3], float W, float H, float out[2], float *depth)
{
	float n[2];
	if (!w2ndc(vp, p, n, depth))
		return false;
	ndc_to_px(n, W, H, out);
	return true;
}

// ======================================================================================== health bars, floaters
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float bar_scale(float depth) { return depth > 0.0f ? clampf(8.0f / depth, 0.6f, 1.4f) : 1.0f; }
enum HpCol { HP_GREEN = 0, HP_YELLOW = 1, HP_RED = 2 };
static inline int health_colour(float frac) { return frac > 0.5f ? HP_GREEN : frac > 0.25f ? HP_YELLOW : HP_RED; }

// floating number: life 1.2 s, rises 0.6 m, fades over the last 0.4 s; false when gone
static inline bool floater_state(float age_s, float &rise_m, float &alpha)
{
	if (!(age_s >= 0.0f) || age_s >= 1.2f)
		return false;
	rise_m = 0.6f * age_s / 1.2f;
	alpha = age_s > 0.8f ? 1.0f - (age_s - 0.8f) / 0.4f : 1.0f;
	alpha = clampf(alpha, 0.0f, 1.0f);
	return true;
}

// who codes of the stats hook (st_who): 0 none, 1 human hero, 2 AI partner, 3 other character
enum Who : uint8_t { WHO_NONE = 0, WHO_HUMAN = 1, WHO_PARTNER = 2, WHO_OTHER = 3 };
enum DmgCol { DC_RED = 0, DC_WHITE = 1, DC_BLUE = 2, DC_GREY = 3, DC_YELLOW = 4 };
// KO yellow; a hero (human or partner) hurt red; dealt by a human hero white; by the partner light blue; other grey
static inline int dmg_colour(int who_v, int who_i, bool ko)
{
	if (ko)
		return DC_YELLOW;
	if (who_v == WHO_HUMAN || who_v == WHO_PARTNER)
		return DC_RED;
	if (who_i == WHO_HUMAN)
		return DC_WHITE;
	if (who_i == WHO_PARTNER)
		return DC_BLUE;
	return DC_GREY;
}
// which hits get a number: damage the heroes take (option, default on), damage dealt by a hero (always while the master
// box is on), enemy-on-enemy / environment (option, default off)
static inline bool dmg_show(int who_v, int who_i, bool heroes, bool others)
{
	if (who_v == WHO_HUMAN || who_v == WHO_PARTNER)
		return heroes;
	if (who_i == WHO_HUMAN || who_i == WHO_PARTNER)
		return true;
	return others && who_v == WHO_OTHER;
}
static inline void dmg_text(float lost, bool ko, char *out, size_t n)
{
	if (lost < 1.0f)
		snprintf(out, n, "%.1f%s", lost, ko ? " KO" : "");
	else
		snprintf(out, n, "%.0f%s", lost, ko ? " KO" : "");
}

// ---- lock-free ring of damage events: one writer at a time per slot (InterlockedIncrement), any number of readers
struct DmgEv
{
	uint32_t victim, inflictor, frame;
	float lost, after, before;
	int32_t aid;
	uint8_t ko, who_v, who_i, pad;
};
constexpr int kDmgRing = 64;
struct DmgRing
{
	DmgEv e[kDmgRing];
	volatile LONG seq[kDmgRing];   // index + 1 once slot index is complete
	volatile LONG w;               // events pushed so far
};
static inline void dmg_push(DmgRing &r, const DmgEv &ev)
{
	const LONG i = InterlockedIncrement(&r.w) - 1;
	const int k = (int)(i & (kDmgRing - 1));
	InterlockedExchange(&r.seq[k], 0);
	r.e[k] = ev;
	InterlockedExchange(&r.seq[k], i + 1); // full barrier: the record is complete before a reader accepts it
}
// copies the events from *rd up to the writer into out (max n); a reader more than 64 behind resyncs to the newest 64
// (dropped counts them). Returns the number copied.
static inline int dmg_drain(DmgRing &r, LONG *rd, DmgEv *out, int n, int *dropped = nullptr)
{
	const LONG w = InterlockedCompareExchange(&r.w, 0, 0);
	if (w - *rd > kDmgRing)
	{
		if (dropped)
			*dropped += (int)(w - kDmgRing - *rd);
		*rd = w - kDmgRing;
	}
	if (*rd > w)
		*rd = w; // ring reset under the reader
	int got = 0;
	while (*rd < w && got < n)
	{
		const int k = (int)(*rd & (kDmgRing - 1));
		const LONG s = InterlockedCompareExchange(&r.seq[k], 0, 0);
		if (s != *rd + 1)
		{
			if (s > *rd + 1) // overwritten meanwhile: skip it
			{
				++*rd;
				if (dropped)
					++*dropped;
				continue;
			}
			break; // being written right now: next frame
		}
		out[got] = r.e[k];
		if (InterlockedCompareExchange(&r.seq[k], 0, 0) != *rd + 1)
			break; // overwritten while copying: take it next time (or skip it then)
		++got;
		++*rd;
	}
	return got;
}

// small LCG for the floaters' sideways jitter (+-0.25 m)
static inline float jitter(uint32_t &state)
{
	state = state * 1664525u + 1013904223u;
	return ((float)((state >> 8) & 0xFFFF) / 65535.0f - 0.5f) * 0.5f;
}

// ======================================================================================== enum names [code: enum registrations]
static inline const char *char_type_name(int32_t t)
{
	switch (t)
	{
	case -1: return "INVALID";
	case 0: return "RORSCHACH"; case 1: return "NITE_OWL"; case 2: return "BIKER"; case 3: return "BIKER_BIG"; case 4: return "PRISONER";
	case 6: return "PRISONER_FAST"; case 8: return "THUG"; case 9: return "THUG_BIG"; case 10: return "THUG_FAST"; case 11: return "THUG_LEADER";
	case 12: return "MERCENARY"; case 14: return "MERCENARY_FAST"; case 15: return "MERCENARY_LEADER"; case 16: return "MINION";
	case 18: return "MINION_FAST"; case 19: return "MINION_LEADER"; case 22: return "COP"; case 23: return "COP_LEADER"; case 24: return "COP_FAST";
	case 25: return "UNDERBOSS"; case 26: return "BIKER_HEAD"; case 27: return "PRISONER_ELITE"; case 28: return "GO_GO_DANCER"; case 29: return "HEAVIES";
	case 30: return "KNOT_TOP_NORMAL"; case 31: return "KNOT_TOP_FAST"; case 32: return "KNOT_TOP_BIG"; case 33: return "DOMINATRICE"; case 34: return "GIMP";
	case 35: return "TWILIGHT_LADY"; case 36: return "GIMP_WITH_GAGBALL";
	default: return nullptr;
	}
}
static inline const char *enemy_state_name(int32_t s)
{
	static const char *const k[] = { "NO_STATE", "INACTIVE", "CHASING", "IDLING", "ATTACKING", "FOLLOW_PIVOT", "BRAINLESS_AUTOTARGET", "HANG_BACK",
		"RETURN_TO_COMBAT_ZONE", "TWILIGHT_LADY_BACK_FLIP", "STEP_BACK" };
	return s >= 0 && s <= 10 ? k[s] : nullptr;
}
static inline const char *partner_state_name(int32_t s)
{
	static const char *const k[] = { "INVALID", "IDELING", "FOLLOW_PIVOT", "FOLLOW_PARTNER", "COMBAT", "USE", "UBER_RAGE", "FOLLOW_WAYPOINT", "STEP_BACK" };
	return s >= 0 && s <= 8 ? k[s] : nullptr;
}
static inline const char *partner_mod_name(int32_t s)
{
	static const char *const k[] = { "NONE", "LOW_HEALTH", "MEGA_KILL" };
	return s >= 0 && s <= 2 ? k[s] : nullptr;
}
static inline const char *mind_name(int32_t s) { return s == 0 ? "PASSIVE" : s == 1 ? "AGGRESSIVE" : nullptr; }
static inline const char *phys_name(int32_t s)
{
	static const char *const k[] = { "ON_GROUND", "FREE_FALL", "RAGDOLL", "ABS_ANIMATION", "CHARGE" };
	return s >= 0 && s <= 4 ? k[s] : nullptr;
}
static inline const char *anim_state_name(int32_t s)
{
	static const char *const k[85] = { "NONE", "THROWN_BY_RORSCHACH", "CLIMB_DRAIN", "JUMP_DOWN_AUTO_HEIGHT", "CLIMB_DRAIN_DOWN", "GRAPPLING_HOOK",
		"GRAPPLING_HOOK_DOWN", "JUMP_DOWN_1M", "FINISH_MOVE_VICTIM_01", "COMBAT_IDLE", "COUNTER_ATTACK_VICTIM_01", "BULLRUSH_VICTIM", "GRAB_1H_WEAPON",
		"RAGDOLL_IDLE", "", "PULL_LEVER", "TURN_VALVE", "PULL_SWITCH", "JUMP_DOWN_2M", "CLIMB_UP_1M", "JUMP_ACROSS_3M", "LOCKPICK_START", "LOCKPICK_END",
		"LIFT_START", "LIFT_END", "LIFT", "SQUEEZE_UNDER", "COUNTER_ATTACK_VICTIM_02", "COUNTER_ATTACK_VICTIM_03", "COUNTER_ATTACK_VICTIM_04",
		"COUNTER_ATTACK_VICTIM_05", "COUNTER_ATTACK_VICTIM_06", "COUNTER_ATTACK_VICTIM_07", "FINISH_MOVE_VICTIM_02", "FINISH_MOVE_VICTIM_03",
		"FINISH_MOVE_VICTIM_04", "FINISH_MOVE_VICTIM_05", "FINISH_MOVE_VICTIM_06", "FINISH_MOVE_VICTIM_07", "CLIMB_LADDER", "CLIMB_LADDER_DOWN", "RESIST",
		"JUMP_UP_6M", "UNDERBOSS_USE_FLAMER", "UNDERBOSS_JUMP_OFF_PLATFORM", "UNDERBOSS_JUMP_OFF_MIDAIR", "UNDERBOSS_JUMP_OFF_LAND",
		"UNDERBOSS_JUMP_ON_PLATFORM", "RORSCHACH_MENU_ANIMATION", "NITE_OWL_MENU_ANIMATION", "UNDERBOSS_WOBBLE", "UNDERBOSS_DEFEAT",
		"UNDERBOSS_EQUIP_FLAMER", "UNDERBOSS_UNEQUIP_FLAMER", "UNDERBOSS_PICKUP_WEAPON", "COUNTER_ATTACK_VICTIM_08", "FINISH_MOVE_VICTIM_08",
		"COUNTER_ATTACK_VICTIM_09", "UNDERBOSS_WOBBLE_LEFT", "UNDERBOSS_IDLE_TAUNT_A", "UNDERBOSS_IDLE_TAUNT_B", "UNDERBOSS_IDLE_TAUNT_C",
		"UNDERBOSS_IDLE_TAUNT_D", "UNDERBOSS_IDLE_TAUNT_E", "UNDERBOSS_IDLE_TAUNT_F", "UNDERBOSS_IDLE_TAUNT_G", "UNDERBOSS_IDLE_TAUNT_H",
		"UNDERBOSS_IDLE_TAUNT_I", "UNDERBOSS_IDLE_TAUNT_J", "UNDERBOSS_RECHARGE", "UNUSED", "COUNTER_ATTACK_VICTIM_10", "COUNTER_ATTACK_VICTIM_11",
		"UNDERBOSS_DEFEAT_PER_LEVEL", "KNOCKDOWN_ANIM", "JUMP_DOWN_4M_WITH_RAILING", "KICK_OPEN_DOOR", "SLIDE_DOOR_LEFT", "SLIDE_DOOR_RIGHT",
		"FINISH_MOVE_VICTIM_09", "FINISH_MOVE_VICTIM_10", "COUNTER_ATTACK_VICTIM_12", "FINISH_MOVE_VICTIM_11", "FINISH_MOVE_VICTIM_12",
		"GRAPPLE_STRAIGHT_DOWN" };
	return s >= 0 && s <= 84 && k[s][0] ? k[s] : nullptr;
}

// root behaviour kind from its script type name: "Enemy" / "Partner" followed by NUL or '(' (types may be spelled
// "Class" or "Class(Native)" [code: wp5 1.4]); 1 Enemy, 2 Partner, 0 anything else
static inline int root_kind(const char *t)
{
	if (!t)
		return 0;
	if (!strncmp(t, "Enemy", 5) && (t[5] == 0 || t[5] == '('))
		return 1;
	if (!strncmp(t, "Partner", 7) && (t[7] == 0 || t[7] == '('))
		return 2;
	return 0;
}
// colour class of an AI state for the label: 2 red (ATTACKING), 1 orange (CHASING), 3 grey (IDLING), 0 white
static inline int ai_state_colour(int kind, int32_t s)
{
	if (kind == 1)
		return s == 4 ? 2 : s == 2 ? 1 : s == 3 ? 3 : 0;
	if (kind == 2)
		return s == 4 ? 2 : s == 1 ? 3 : 0;
	return 0;
}

// ======================================================================================== engine log
// channel of a message (the rule of the engine's filter 0x4139EE [code]): "[Name] text" with Name shorter than 0x1F
// characters; anything else "(none)"
static inline void channel_of(const char *text, char *out, size_t n)
{
	if (text && text[0] == '[')
	{
		const char *e = strchr(text + 1, ']');
		if (e && e - (text + 1) > 0 && e - (text + 1) < 0x1F)
		{
			snprintf(out, n, "%.*s", (int)(e - (text + 1)), text + 1);
			return;
		}
	}
	snprintf(out, n, "%s", "(none)");
}

typedef bool (*ReadableFn)(uintptr_t addr, size_t n);

// own printf subset for the engine's format strings: flags -+ #0, width / precision (digits or *), lengths h hh l ll L
// I I32 I64, conversions d i u x X o c p f F e E g G a A s S %. Arguments are the caller's pushed words (doubles and 64-bit
// ints take two); at most max_words are read. %s pointers are checked with 'readable' (NULL -> "(null)", unreadable ->
// "(bad ptr 0x........)"). %n prints nothing. An unknown conversion copies the rest of the format verbatim. A trailing
// newline is stripped. Returns the length written (out always NUL-terminated, at most n-1 characters).
static inline int safe_format(char *out, size_t n, const char *fmt, const uint32_t *args, int max_words, ReadableFn readable)
{
	if (!out || n == 0)
		return 0;
	size_t o = 0;
	int wi = 0;
	auto put = [&](char c) { if (o + 1 < n) out[o++] = c; };
	auto puts_ = [&](const char *s) { for (; *s; ++s) put(*s); };
	auto word = [&](uint32_t &v) -> bool { if (wi >= max_words) return false; v = args[wi++]; return true; };
	const char *p = fmt;
	bool stop = false;
	while (*p && !stop)
	{
		if (*p != '%')
		{
			put(*p++);
			continue;
		}
		const char *spec_start = p++;
		if (*p == '%')
		{
			put('%');
			++p;
			continue;
		}
		char flags[8];
		int nf = 0;
		while (*p && strchr("-+ #0", *p) && nf < 7)
			flags[nf++] = *p++;
		flags[nf] = 0;
		int width = -1, prec = -1;
		bool ok = true;
		if (*p == '*')
		{
			uint32_t v;
			if (!word(v)) { stop = true; break; }
			width = (int32_t)v;
			++p;
		}
		else
			while (*p >= '0' && *p <= '9')
				width = (width < 0 ? 0 : width) * 10 + (*p++ - '0');
		if (*p == '.')
		{
			++p;
			prec = 0;
			if (*p == '*')
			{
				uint32_t v;
				if (!word(v)) { stop = true; break; }
				prec = (int32_t)v;
				++p;
			}
			else
				while (*p >= '0' && *p <= '9')
					prec = prec * 10 + (*p++ - '0');
		}
		if (width > 400) width = 400;
		if (prec > 400) prec = 400;
		int len64 = 0; // 1 = 64-bit integer
		bool wide = false;
		if (p[0] == 'h' && p[1] == 'h') p += 2;
		else if (p[0] == 'h') ++p;
		else if (p[0] == 'l' && p[1] == 'l') p += 2, len64 = 1;
		else if (p[0] == 'l') { ++p; if (*p == 's' || *p == 'c') wide = true; }
		else if (p[0] == 'L') ++p;
		else if (p[0] == 'I' && p[1] == '6' && p[2] == '4') p += 3, len64 = 1;
		else if (p[0] == 'I' && p[1] == '3' && p[2] == '2') p += 3;
		else if (p[0] == 'I') ++p;
		else if (p[0] == 'w') { ++p; wide = true; }
		const char cv = *p;
		if (!cv)
			break;
		++p;
		char spec[40];
		char num[96];
		switch (cv)
		{
		case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c':
		{
			uint32_t lo = 0, hi = 0;
			if (!word(lo) || (len64 && !word(hi))) { stop = true; break; }
			const char *L = len64 ? "ll" : "";
			const char conv = cv;
			if (width >= 0 && prec >= 0) snprintf(spec, sizeof(spec), "%%%s%d.%d%s%c", flags, width, prec, L, conv);
			else if (width >= 0) snprintf(spec, sizeof(spec), "%%%s%d%s%c", flags, width, L, conv);
			else if (prec >= 0) snprintf(spec, sizeof(spec), "%%%s.%d%s%c", flags, prec, L, conv);
			else snprintf(spec, sizeof(spec), "%%%s%s%c", flags, L, conv);
			if (cv == 'c')
			{
				const char ch = (char)lo;
				if (ch >= 0x20 && ch < 0x7F)
					put(ch);
				else
					put('?');
				break;
			}
			if (len64)
			{
				const uint64_t v = ((uint64_t)hi << 32) | lo;
				if (cv == 'd' || cv == 'i') snprintf(num, sizeof(num), spec, (long long)v);
				else snprintf(num, sizeof(num), spec, (unsigned long long)v);
			}
			else if (cv == 'd' || cv == 'i')
				snprintf(num, sizeof(num), spec, (int)(int32_t)lo);
			else
				snprintf(num, sizeof(num), spec, (unsigned)lo);
			puts_(num);
			break;
		}
		case 'p':
		{
			uint32_t v;
			if (!word(v)) { stop = true; break; }
			snprintf(num, sizeof(num), "%08X", (unsigned)v);
			puts_(num);
			break;
		}
		case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
		{
			uint32_t lo, hi;
			if (!word(lo) || !word(hi)) { stop = true; break; }
			const uint64_t bits = ((uint64_t)hi << 32) | lo;
			double d;
			memcpy(&d, &bits, 8);
			const char conv = (cv == 'F') ? 'f' : (cv == 'a' || cv == 'A') ? 'g' : cv;
			if (width >= 0 && prec >= 0) snprintf(spec, sizeof(spec), "%%%s%d.%d%c", flags, width, prec, conv);
			else if (width >= 0) snprintf(spec, sizeof(spec), "%%%s%d%c", flags, width, conv);
			else if (prec >= 0) snprintf(spec, sizeof(spec), "%%%s.%d%c", flags, prec, conv);
			else snprintf(spec, sizeof(spec), "%%%s%c", flags, conv);
			snprintf(num, sizeof(num), spec, d);
			puts_(num);
			break;
		}
		case 's': case 'S':
		{
			uint32_t v;
			if (!word(v)) { stop = true; break; }
			char s[208];
			size_t k = 0;
			const bool w16 = wide || cv == 'S';
			if (!v)
				snprintf(s, sizeof(s), "(null)"), k = strlen(s);
			else if (!readable || !readable(v, 1))
				snprintf(s, sizeof(s), "(bad ptr 0x%08X)", (unsigned)v), k = strlen(s);
			else
			{
				const size_t maxc = prec >= 0 && prec < 200 ? (size_t)prec : 200;
				uintptr_t a = v;
				while (k < maxc)
				{
					const size_t step = w16 ? 2 : 1;
					if ((a & 0xFFF) == 0 || ((a + step - 1) & ~(uintptr_t)0xFFF) != (a & ~(uintptr_t)0xFFF))
						if (!readable(a, step))
							break;
					const unsigned c = w16 ? *reinterpret_cast<const uint16_t *>(a) : *reinterpret_cast<const uint8_t *>(a);
					if (!c)
						break;
					s[k++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
					a += step;
				}
				s[k] = 0;
			}
			const bool left = strchr(flags, '-') != nullptr;
			if (!left)
				for (int pad = width - (int)k; pad > 0; --pad)
					put(' ');
			puts_(s);
			if (left)
				for (int pad = width - (int)k; pad > 0; --pad)
					put(' ');
			break;
		}
		case 'n':
		{
			uint32_t v;
			if (!word(v)) stop = true;
			break;
		}
		default:
			puts_(spec_start); // unknown conversion: the rest of the format verbatim
			p = spec_start + strlen(spec_start);
			ok = false;
			break;
		}
		if (!ok)
			break;
	}
	if (stop)
		puts_("...");
	out[o] = 0;
	while (o > 0 && (out[o - 1] == '\n' || out[o - 1] == '\r'))
		out[--o] = 0;
	return (int)o;
}

// ---- the engine log ring (the caller locks): 2048 lines x 400 bytes, consecutive identical text of the same site within
// 1 s collapses into one line with a repeat count; per-channel line counts
constexpr int kLogLines = 2048, kLogText = 400, kLogChannels = 64;
struct LogLine
{
	ULONGLONG t_ms, t_last;
	uint32_t frame, tid;
	int16_t site;      // index into logsites::kSites (-1: none)
	uint8_t kind;      // 0 message, 1 / 2 math
	uint8_t channel;   // index into LogRing::chan
	uint32_t repeat;   // 1 = shown once
	char text[kLogText];
};
struct LogRing
{
	LogLine line[kLogLines];
	uint32_t total;                 // lines pushed (a collapsed repeat does not count)
	uint32_t collapsed;             // repeats folded into an earlier line
	int nchan;
	char chan[kLogChannels][32];
	uint32_t chan_n[kLogChannels];
};
static inline void log_ring_clear(LogRing &r)
{
	r.total = r.collapsed = 0;
	r.nchan = 0;
}
static inline int log_channel_index(LogRing &r, const char *name)
{
	for (int i = 0; i < r.nchan; ++i)
		if (!strcmp(r.chan[i], name))
			return i;
	if (r.nchan >= kLogChannels)
		return kLogChannels - 1; // the last slot collects the rest
	snprintf(r.chan[r.nchan], sizeof(r.chan[0]), "%s", name);
	r.chan_n[r.nchan] = 0;
	return r.nchan++;
}
// returns true when a new line was added (false: folded into the previous one)
static inline bool log_ring_push(LogRing &r, int site, int kind, const char *text, ULONGLONG now_ms, uint32_t frame, uint32_t tid)
{
	if (r.total > 0)
	{
		LogLine &last = r.line[(r.total - 1) % kLogLines];
		if (last.site == site && now_ms - last.t_last <= 1000 && !strcmp(last.text, text))
		{
			++last.repeat;
			last.t_last = now_ms;
			++r.collapsed;
			return false;
		}
	}
	char ch[32];
	if (kind != 0)
		snprintf(ch, sizeof(ch), "(math)");
	else
		channel_of(text, ch, sizeof(ch));
	const int ci = log_channel_index(r, ch);
	LogLine &l = r.line[r.total % kLogLines];
	l.t_ms = l.t_last = now_ms;
	l.frame = frame;
	l.tid = tid;
	l.site = (int16_t)site;
	l.kind = (uint8_t)kind;
	l.channel = (uint8_t)ci;
	l.repeat = 1;
	snprintf(l.text, sizeof(l.text), "%s", text);
	++r.chan_n[ci];
	++r.total;
	return true;
}
static inline uint32_t log_ring_first(const LogRing &r) { return r.total > (uint32_t)kLogLines ? r.total - kLogLines : 0; }

// per-site rate limit: at most 'per_s' lines per second per site
struct Rate { uint32_t sec, n; };
constexpr uint32_t kRatePerSec = 20;
// 0.2.0-preview7: on a new second the count is reset BEFORE the stamp is written, so the capture's lock-free pre-check (which
// reads the stamp, then the count, without the lock) never pairs this second's stamp with the last second's full count
static inline bool rate_ok(Rate &rt, uint32_t now_sec, uint32_t per_s = kRatePerSec)
{
	if (rt.sec != now_sec)
	{
		*static_cast<volatile uint32_t *>(&rt.n) = 0;
		*static_cast<volatile uint32_t *>(&rt.sec) = now_sec;
	}
	if (rt.n >= per_s)
		return false;
	++rt.n;
	return true;
}

// state of one compiled-out print site [code: log_sites.h, research 9.2]
enum SiteState { SITE_ORIGINAL = 0, SITE_OURS, SITE_BAD_CALL, SITE_BAD_PUSH, SITE_BAD_FMT, SITE_CROSSES };
static inline const char *site_state_name(int s)
{
	static const char *const k[] = { "original", "patched by the add-on", "call bytes differ", "push bytes differ", "format outside .rdata",
		"rel32 crosses a 64-byte line" };
	return s >= 0 && s <= 5 ? k[s] : "?";
}
constexpr uint32_t kRdataLo = 0x009E5000, kRdataHi = 0x00C7703E, kLogStub = 0x0048D561;
// call5 = the 5 bytes at the site, push5 = the 5 bytes at site - push_back; thunk = the add-on's thunk address
static inline int site_state(uint32_t site, uint32_t fmt, const uint8_t call5[5], const uint8_t push5[5], uint32_t thunk)
{
	if (fmt < kRdataLo || fmt >= kRdataHi)
		return SITE_BAD_FMT;
	uint32_t f;
	memcpy(&f, push5 + 1, 4);
	if (push5[0] != 0x68 || f != fmt)
		return SITE_BAD_PUSH;
	if (call5[0] != 0xE8)
		return SITE_BAD_CALL;
	int32_t rel;
	memcpy(&rel, call5 + 1, 4);
	const uint32_t target = site + 5 + (uint32_t)rel;
	if (((site + 1) & 63) > 60)
		return (target == kLogStub || target == thunk) ? SITE_CROSSES : SITE_BAD_CALL;
	if (target == kLogStub)
		return SITE_ORIGINAL;
	if (target == thunk)
		return SITE_OURS;
	return SITE_BAD_CALL;
}

} // namespace ov
