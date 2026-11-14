// ov_test.cpp - Watchmen Menu 0.2.0-preview6, overlays group: offline tests of the pure parts (src/ov.h, src/controls.h,
// src/log_sites.h). Runs under Wine (32-bit). Usage: ov_test.exe <fixtures dir>
// (s20/research_overlays.md section 12: w2s math, camera consistency, controls decode, safe_format, log site table,
// log ring / rate limit, damage ring, colour rules.)
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "../src/ov.h"
#include "../src/controls.h"
#include "../src/log_sites.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { printf("  ok   : "); ++g_ok; } else { printf("  FAIL : "); ++g_fail; } printf(__VA_ARGS__); printf("\n"); } while (0)

static bool near_(float a, float b, float tol) { return fabsf(a - b) <= tol; }

static bool readable_test(uintptr_t a, size_t n) { return a >= 0x10000 && !IsBadReadPtr(reinterpret_cast<const void *>(a), n); }

static std::vector<uint8_t> read_file(const std::string &p)
{
	std::vector<uint8_t> d;
	FILE *f = fopen(p.c_str(), "rb");
	if (!f)
		return d;
	uint8_t b[4096];
	size_t n;
	while ((n = fread(b, 1, sizeof(b), f)) > 0)
		d.insert(d.end(), b, b + n);
	fclose(f);
	return d;
}

// cdecl argument block builder for safe_format
struct Args
{
	std::vector<uint32_t> w;
	Args &i(int32_t v) { w.push_back((uint32_t)v); return *this; }
	Args &p(const void *v) { w.push_back((uint32_t)(uintptr_t)v); return *this; }
	Args &d(double v) { uint32_t x[2]; memcpy(x, &v, 8); w.push_back(x[0]); w.push_back(x[1]); return *this; }
	Args &ll(long long v) { uint32_t x[2]; memcpy(x, &v, 8); w.push_back(x[0]); w.push_back(x[1]); return *this; }
};
static std::string fmt(const char *f, const Args &a, size_t n = 400)
{
	char out[1000];
	ov::safe_format(out, n, f, a.w.data(), (int)a.w.size(), readable_test);
	return out;
}

int main(int argc, char **argv)
{
	const std::string fx = argc > 1 ? argv[1] : "fixtures";

	printf("== world-to-screen (PerspectiveFovLH 60 deg, 16:9, 0.1 / 1000, 1920 x 1080)\n");
	{
		float P[16], V[16], VP[16];
		ov::perspective_lh(60.0f, 16.0f / 9.0f, 0.1f, 1000.0f, P);
		CHECK(near_(P[0], 0.9742786f, 1e-5f) && near_(P[5], 1.7320508f, 1e-5f) && near_(P[10], 1.0001f, 1e-5f) && P[11] == 1.0f &&
			near_(P[14], -0.10001f, 1e-5f) && P[15] == 0.0f, "P00 0.9742786, P11 1.7320508, P22 1.0001, P23 1, P32 -0.10001, P33 0");
		ov::mat_identity(V);
		ov::mat_mul(V, P, VP);
		float s[2], dpt = 0;
		const float a[3] = { 0, 0, 10 }, b[3] = { 1, 0, 10 }, c[3] = { 0, 1, 10 }, d[3] = { 2, -1, 4 }, e[3] = { 0, 0, -5 }, f[3] = { 0, 0, 0.0005f };
		CHECK(ov::w2s(VP, a, 1920, 1080, s, &dpt) && near_(s[0], 960.0f, 1e-3f) && near_(s[1], 540.0f, 1e-3f) && near_(dpt, 10.0f, 1e-4f),
			"(0,0,10) -> (%.3f, %.3f) depth %.3f (want 960, 540, 10)", s[0], s[1], dpt);
		CHECK(ov::w2s(VP, b, 1920, 1080, s, &dpt) && near_(s[0], 1053.531f, 2e-3f) && near_(s[1], 540.0f, 1e-3f), "(1,0,10) -> (%.3f, %.3f) (want 1053.531, 540)", s[0], s[1]);
		CHECK(ov::w2s(VP, c, 1920, 1080, s, &dpt) && near_(s[0], 960.0f, 1e-3f) && near_(s[1], 446.469f, 2e-3f), "(0,1,10) -> (%.3f, %.3f) (want 960, 446.469)", s[0], s[1]);
		CHECK(ov::w2s(VP, d, 1920, 1080, s, &dpt) && near_(s[0], 1427.654f, 3e-3f) && near_(s[1], 773.827f, 3e-3f) && near_(dpt, 4.0f, 1e-4f),
			"(2,-1,4) -> (%.3f, %.3f) depth %.2f (want 1427.654, 773.827, 4)", s[0], s[1], dpt);
		CHECK(!ov::w2s(VP, e, 1920, 1080, s, &dpt), "(0,0,-5): behind the camera, refused");
		CHECK(!ov::w2s(VP, f, 1920, 1080, s, &dpt), "(0,0,0.0005): w <= 0.001, refused");
		const float g[3] = { 30, 0, 10 };
		CHECK(!ov::w2s(VP, g, 1920, 1080, s, &dpt), "(30,0,10): more than 20 %% outside the screen, refused");
		// camera at (5,2,-3): V = translation(-5,-2,3)
		ov::mat_identity(V);
		V[12] = -5, V[13] = -2, V[14] = 3;
		ov::mat_mul(V, P, VP);
		const float h[3] = { 5, 2, 7 };
		CHECK(ov::w2s(VP, h, 1920, 1080, s, &dpt) && near_(s[0], 960.0f, 1e-3f) && near_(s[1], 540.0f, 1e-3f) && near_(dpt, 10.0f, 1e-4f),
			"camera at (5,2,-3): (5,2,7) -> (%.3f, %.3f) depth %.2f", s[0], s[1], dpt);
		float fov, asp, nn, ff;
		ov::cam_derive(P, fov, asp, nn, ff);
		CHECK(near_(fov, 60.0f, 1e-3f) && near_(asp, 16.0f / 9.0f, 1e-4f) && near_(nn, 0.1f, 1e-4f) && near_(ff, 1000.0f, 0.5f),
			"derived fov %.3f aspect %.4f near %.4f far %.1f", fov, asp, nn, ff);
		// a camera world matrix and its inverse
		float W[16], Wi[16], I[16];
		ov::mat_identity(W);
		const float cy = cosf(0.7f), sy = sinf(0.7f);
		W[0] = cy, W[2] = -sy, W[8] = sy, W[10] = cy; W[12] = 5, W[13] = 2, W[14] = -3;
		CHECK(ov::mat_inverse_affine(W, Wi), "affine inverse exists");
		ov::mat_mul(W, Wi, I);
		float id[16];
		ov::mat_identity(id);
		CHECK(ov::max_abs_diff(I, id, 16) < 1e-5f, "W * inverse(W) = identity (residual %.2g)", ov::max_abs_diff(I, id, 16));
	}

	printf("== camera consistency (refusals)\n");
	{
		ov::CamIn c = {};
		ov::perspective_lh(55.0f, 16.0f / 9.0f, 0.2f, 500.0f, c.P);
		ov::mat_identity(c.V);
		c.V[12] = 1, c.V[13] = -1.5f, c.V[14] = 4;
		ov::mat_mul(c.V, c.P, c.VP);
		c.pos[0] = -1, c.pos[1] = 1.5f, c.pos[2] = -4;
		c.cam = 0x12345678;
		c.vp_index = 0, c.vp_count = 1;
		float r = -1;
		CHECK(!ov::cam_check_fast(c) && !ov::cam_check_full(c, &r) && r < 1e-5f, "VP = V*P accepted (residual %.2g)", r);
		ov::CamIn d = c;
		d.VP[5] += 0.01f;
		CHECK(ov::cam_check_full(d) && !strcmp(ov::cam_check_full(d), "camera matrices disagree"), "VP with one element +0.01 refused");
		d = c;
		d.P[11] = 0.5f;
		CHECK(ov::cam_check_full(d) != nullptr, "P23 = 0.5 refused");
		d = c;
		d.VP[3] = NAN;
		CHECK(ov::cam_check_fast(d) != nullptr, "NaN refused (%s)", ov::cam_check_fast(d));
		d = c;
		d.vp_index = 1, d.vp_count = 2;
		CHECK(ov::cam_check_fast(d) && !strcmp(ov::cam_check_fast(d), "several cameras this frame"), "vp_index 1 of 2 refused");
		d = c;
		d.vp_count = 0;
		CHECK(ov::cam_check_fast(d) != nullptr, "no viewport refused");
		d = c;
		d.cam = 0;
		CHECK(ov::cam_check_fast(d) != nullptr, "camera 0 refused");
		d = c;
		d.VP[0] = 2e7f;
		CHECK(ov::cam_check_fast(d) != nullptr, "value above 1e7 refused");
	}

	printf("== health bars, floaters, damage colours\n");
	{
		CHECK(near_(ov::bar_scale(4.0f), 1.4f, 1e-6f) && near_(ov::bar_scale(8.0f), 1.0f, 1e-6f) && near_(ov::bar_scale(40.0f), 0.6f, 1e-6f), "bar scale clamp(8/depth, 0.6, 1.4): %.3f %.3f %.3f", ov::bar_scale(4.0f), ov::bar_scale(8.0f), ov::bar_scale(40.0f));
		CHECK(ov::health_colour(0.8f) == ov::HP_GREEN && ov::health_colour(0.4f) == ov::HP_YELLOW && ov::health_colour(0.2f) == ov::HP_RED &&
			ov::health_colour(0.5f) == ov::HP_YELLOW && ov::health_colour(0.25f) == ov::HP_RED, "green above 50 %%, yellow above 25 %%, red below");
		float rise, alpha;
		CHECK(ov::floater_state(0.0f, rise, alpha) && rise == 0.0f && alpha == 1.0f, "floater at 0 s: no rise, opaque");
		CHECK(ov::floater_state(0.6f, rise, alpha) && near_(rise, 0.3f, 1e-5f) && alpha == 1.0f, "floater at 0.6 s: 0.3 m up, opaque");
		CHECK(ov::floater_state(1.0f, rise, alpha) && near_(alpha, 0.5f, 1e-4f), "floater at 1.0 s: half faded");
		CHECK(!ov::floater_state(1.2f, rise, alpha), "floater gone at 1.2 s");
		CHECK(ov::dmg_colour(ov::WHO_HUMAN, ov::WHO_OTHER, false) == ov::DC_RED && ov::dmg_colour(ov::WHO_PARTNER, ov::WHO_OTHER, false) == ov::DC_RED,
			"a hero hurt: red");
		CHECK(ov::dmg_colour(ov::WHO_OTHER, ov::WHO_HUMAN, false) == ov::DC_WHITE && ov::dmg_colour(ov::WHO_OTHER, ov::WHO_PARTNER, false) == ov::DC_BLUE &&
			ov::dmg_colour(ov::WHO_OTHER, ov::WHO_NONE, false) == ov::DC_GREY && ov::dmg_colour(ov::WHO_OTHER, ov::WHO_HUMAN, true) == ov::DC_YELLOW,
			"dealt by you white, by the partner blue, other grey, KO yellow");
		CHECK(ov::dmg_show(ov::WHO_HUMAN, ov::WHO_OTHER, true, false) && !ov::dmg_show(ov::WHO_HUMAN, ov::WHO_OTHER, false, false) &&
			ov::dmg_show(ov::WHO_OTHER, ov::WHO_HUMAN, false, false) && !ov::dmg_show(ov::WHO_OTHER, ov::WHO_OTHER, true, false) &&
			ov::dmg_show(ov::WHO_OTHER, ov::WHO_NONE, true, true),
			"show rules: heroes taken (option), dealt by heroes (always), others (option)");
		char t[32];
		ov::dmg_text(12.4f, false, t, sizeof(t));
		CHECK(!strcmp(t, "12"), "text '%%.0f': '%s'", t);
		ov::dmg_text(0.5f, true, t, sizeof(t));
		CHECK(!strcmp(t, "0.5 KO"), "text below 1 '%%.1f' and ' KO': '%s'", t);
	}

	printf("== damage ring (64 slots, lock-free)\n");
	{
		static ov::DmgRing r;
		memset(&r, 0, sizeof(r));
		LONG rd = 0;
		for (int i = 0; i < 70; ++i)
		{
			ov::DmgEv e = {};
			e.victim = 1000 + i;
			e.lost = (float)i;
			e.ko = i == 69;
			ov::dmg_push(r, e);
		}
		ov::DmgEv out[128];
		int dropped = 0;
		const int n = ov::dmg_drain(r, &rd, out, 128, &dropped);
		CHECK(n == 64 && dropped == 6 && out[0].victim == 1006 && out[63].victim == 1069 && out[63].ko == 1 && rd == 70,
			"70 pushes: the reader resyncs to the newest 64 (got %d, dropped %d, first %u, last %u, ko %d)", n, dropped, out[0].victim, out[63].victim, out[63].ko);
		CHECK(ov::dmg_drain(r, &rd, out, 128) == 0, "nothing new: 0");
		ov::DmgEv e = {};
		e.victim = 7;
		ov::dmg_push(r, e);
		CHECK(ov::dmg_drain(r, &rd, out, 128) == 1 && out[0].victim == 7, "one more: 1 event");
		LONG rd2 = 65; // a second reader (the damage probe) keeps its own position
		CHECK(ov::dmg_drain(r, &rd2, out, 128) == 6 && out[5].victim == 7, "a second reader sees its own range");
	}

	printf("== enum names, root behaviour kind\n");
	{
		CHECK(!strcmp(ov::char_type_name(33), "DOMINATRICE") && !strcmp(ov::char_type_name(35), "TWILIGHT_LADY") && ov::char_type_name(5) == nullptr,
			"CHARACTER_TYPES 33 DOMINATRICE, 35 TWILIGHT_LADY, 5 unnamed");
		CHECK(!strcmp(ov::enemy_state_name(4), "ATTACKING") && !strcmp(ov::enemy_state_name(2), "CHASING") && ov::enemy_state_name(11) == nullptr,
			"ENEMY 4 ATTACKING, 2 CHASING");
		CHECK(!strcmp(ov::partner_state_name(1), "IDELING") && !strcmp(ov::partner_mod_name(2), "MEGA_KILL"), "PARTNER_AI_STATE / MODIFIED");
		CHECK(!strcmp(ov::anim_state_name(74), "KNOCKDOWN_ANIM") && !strcmp(ov::anim_state_name(9), "COMBAT_IDLE") && ov::anim_state_name(14) == nullptr,
			"ANIMATION_STATE 74 KNOCKDOWN_ANIM, 9 COMBAT_IDLE, 14 not registered");
		CHECK(ov::root_kind("Enemy") == 1 && ov::root_kind("Enemy(Native)") == 1 && ov::root_kind("EnemyDef") == 0 && ov::root_kind("Partner") == 2 &&
			ov::root_kind("PartnerAI") == 0 && ov::root_kind(nullptr) == 0, "root kind: 'Enemy' / 'Enemy(..)' / 'Partner' only");
		CHECK(ov::ai_state_colour(1, 4) == 2 && ov::ai_state_colour(1, 2) == 1 && ov::ai_state_colour(1, 3) == 3 && ov::ai_state_colour(0, 4) == 0,
			"AI state colours: ATTACKING red, CHASING orange, IDLING grey");
	}

	printf("== controls viewer: SETTINGS.kpw button map\n");
	{
		const std::vector<uint8_t> d = read_file(fx + "\\SETTINGS.kpw");
		kpw::File f;
		char why[200] = "";
		const bool parsed = !d.empty() && kpw::parse(d.data(), d.size(), kpw::kSettingsId, f, why, sizeof(why));
		CHECK(parsed && d.size() == 4025, "fixture SETTINGS.kpw parses (%u bytes) %s", (unsigned)d.size(), why);
		const kpw::Record *r = parsed ? ctl::find_map(f) : nullptr;
		CHECK(r && r->w.size() == 839, "button map record found: %u words", r ? (unsigned)r->w.size() : 0u);
		std::vector<ctl::BindRow> rows;
		size_t used = 0;
		const bool ok = r && ctl::button_map(*r, rows, why, sizeof(why), &used);
		int per[6] = {};
		for (const ctl::BindRow &b : rows)
			if (b.device < 6) ++per[b.device];
		CHECK(ok && used == 839 && rows.size() == 109 && per[0] == 42 && per[1] == 25 && per[2] == 42,
			"decodes: %u words consumed, %u rows (X360_PS3 %d, KEYBOARD_MOUSE %d, GENERIC_PC_GAMEPAD %d) %s", (unsigned)used, (unsigned)rows.size(),
			per[0], per[1], per[2], ok ? "" : why);
		auto find = [&](int dev, int pl, int btn) -> const ctl::BindRow * {
			for (const ctl::BindRow &b : rows) if (b.device == dev && b.player == pl && b.button == btn) return &b;
			return nullptr;
		};
		auto codes = [&](const ctl::BindRow *b) {
			std::string s;
			if (!b) return std::string("(none)");
			for (int i = 0; i < b->ncodes; ++i) { char n[64]; ctl::code_name(b->device, b->codes[i], n, sizeof(n)); s += (i ? ", " : "") + std::to_string(b->codes[i]) + " " + n; }
			return s;
		};
		const std::string a0 = codes(find(1, 0, 21)), a1 = codes(find(1, 0, 22)), a2 = codes(find(1, 0, 23)), up = codes(find(1, 0, 30)),
			join = codes(find(1, 0, 8)), def = codes(find(0, 1, 28)), cc = codes(find(2, 0, 34));
		CHECK(a0 == "211 Delete, 257 Mouse Left", "KEYBOARD_MOUSE P1 PLAYER_ATTACK_0 = %s", a0.c_str());
		CHECK(a1 == "207 End, 260 Mouse Right", "KEYBOARD_MOUSE P1 PLAYER_ATTACK_1 = %s", a1.c_str());
		CHECK(a2 == "209 PageDown, 258 Mouse Middle", "KEYBOARD_MOUSE P1 PLAYER_ATTACK_2 = %s", a2.c_str());
		CHECK(up == "17 W", "KEYBOARD_MOUSE P1 MOVEMENT_STICK_UP = %s", up.c_str());
		CHECK(join == "57 Space", "KEYBOARD_MOUSE P1 MENU_JOIN_COOP__PC_EDITOR_ONLY = %s", join.c_str());
		CHECK(def == "9 RB", "X360_PS3 P2 PLAYER_DEFEND = %s", def.c_str());
		CHECK(cc == "7 R stick click", "GENERIC_PC_GAMEPAD P1 CAMERA_CENTER = %s", cc.c_str());
		char lab[80];
		ctl::action_label(21, lab, sizeof(lab));
		CHECK(!strcmp(lab, "Attack 0 (fast)"), "action label 21: '%s'", lab);
		ctl::action_label(12, lab, sizeof(lab));
		CHECK(!strcmp(lab, "DEBUG_MOVE_DOWN (debug, not used in retail)") && ctl::is_debug(12), "action label 12: '%s'", lab);
		ctl::action_label(9, lab, sizeof(lab));
		CHECK(!strcmp(lab, "#9"), "unregistered button 9: '%s'", lab);
		CHECK(!strcmp(ctl::device_name(0), "X360_PS3") && !strcmp(ctl::device_name(1), "KEYBOARD_MOUSE") && !strcmp(ctl::device_name(5),
			"TIGERGAME_PS_PS2_GAME_CONTROLLER_ADAPTER") && ctl::device_name(6) == nullptr, "device names 0..5");
		char nm[48];
		ctl::code_name(1, 999, nm, sizeof(nm));
		CHECK(!strcmp(nm, "code 999"), "unknown code: '%s'", nm);
		if (r)
		{
			kpw::Record t = *r;
			t.w.pop_back();
			CHECK(!ctl::button_map(t, rows, why, sizeof(why)), "record truncated by one word: refused (%s)", why);
			t = *r;
			t.w.push_back(0);
			CHECK(!ctl::button_map(t, rows, why, sizeof(why)), "one word too many: refused (%s)", why);
			t = *r;
			t.w[0] = 70;
			CHECK(!ctl::button_map(t, rows, why, sizeof(why)), "a count of 70: refused (%s)", why);
		}
		char p1[128];
		const bool hp = ctl::string_record(f, ctl::kKeyProduct1, p1, sizeof(p1));
		CHECK(hp, "controller product name record readable: '%s'; keyboard only %d", p1, ctl::int_record(f, ctl::kKeyKeyboardOnly, -1));
	}

	printf("== engine log: safe_format\n");
	{
		CHECK(fmt("%d|%5.2f|%s|%x|%%", Args().i(42).d(3.14159).p("ab").i(255)) == "42| 3.14|ab|ff|%", "'%%d|%%5.2f|%%s|%%x|%%%%' -> '%s'",
			fmt("%d|%5.2f|%s|%x|%%", Args().i(42).d(3.14159).p("ab").i(255)).c_str());
		CHECK(fmt("[a] %s", Args().p(nullptr)) == "[a] (null)", "%%s NULL -> (null)");
		CHECK(fmt("%s", Args().i(0x10)) == "(bad ptr 0x00000010)", "%%s 0x10 -> '%s'", fmt("%s", Args().i(0x10)).c_str());
		CHECK(fmt("%I64d", Args().ll(-1234567890123LL)) == "-1234567890123", "%%I64d -> '%s'", fmt("%I64d", Args().ll(-1234567890123LL)).c_str());
		CHECK(fmt("%lld|%llx", Args().ll(5000000000LL).ll(0x1234567890LL)) == "5000000000|1234567890", "%%lld / %%llx");
		CHECK(fmt("%*d", Args().i(4).i(7)) == "   7", "%%*d (4, 7) -> '%s'", fmt("%*d", Args().i(4).i(7)).c_str());
		CHECK(fmt("a %k b %d", Args().i(1)) == "a %k b %d", "unknown %%k: the rest copied verbatim -> '%s'", fmt("a %k b %d", Args().i(1)).c_str());
		std::string big(450, 'x');
		const std::string r450 = fmt(big.c_str(), Args());
		CHECK(r450.size() == 399, "450 characters -> %u (399 + NUL)", (unsigned)r450.size());
		CHECK(fmt("line\n", Args()) == "line", "trailing newline stripped");
		CHECK(fmt("%d %d %d", Args().i(1)) == "1 ...", "missing arguments -> '...' (%s)", fmt("%d %d %d", Args().i(1)).c_str());
		CHECK(fmt("%c%c|%.2s|%-4s|%4s|", Args().i('o').i('k').p("abcdef").p("ab").p("cd")) == "ok|ab|ab  |  cd|", "%%c, precision and width on %%s: '%s'",
			fmt("%c%c|%.2s|%-4s|%4s|", Args().i('o').i('k').p("abcdef").p("ab").p("cd")).c_str());
		CHECK(fmt("%u %i %o %X %p", Args().i(-1).i(-5).i(8).i(0xBEEF).i(0x400000)) == "4294967295 -5 10 BEEF 00400000", "%%u %%i %%o %%X %%p: '%s'",
			fmt("%u %i %o %X %p", Args().i(-1).i(-5).i(8).i(0xBEEF).i(0x400000)).c_str());
		CHECK(fmt("%.2fms %g", Args().d(12.345).d(0.5)) == "12.35ms 0.5", "%%.2f / %%g: '%s'", fmt("%.2fms %g", Args().d(12.345).d(0.5)).c_str());
		const wchar_t ws[] = L"wide";
		CHECK(fmt("%S|%ls", Args().p(ws).p(ws)) == "wide|wide", "%%S / %%ls wide strings");
		CHECK(fmt("%n%d", Args().i(0).i(3)) == "3", "%%n prints nothing");
	}

	printf("== engine log: site table (log_sites.h)\n");
	{
		using logsites::kSites;
		int k0 = 0, k1 = 0, k2 = 0, cross = 0, cross0 = 0;
		bool inc = true, rdata = true, pb = true;
		for (unsigned i = 0; i < logsites::kSiteCount; ++i)
		{
			const logsites::Site &s = kSites[i];
			(s.kind == 0 ? k0 : s.kind == 1 ? k1 : k2)++;
			if (i && kSites[i - 1].site >= s.site) inc = false;
			if (s.fmt < ov::kRdataLo || s.fmt >= ov::kRdataHi) rdata = false;
			if (!(s.push_back == 5 || s.push_back == 7 || s.push_back == 8 || s.push_back == 9 || s.push_back == 11 || s.push_back == 12)) pb = false;
			if (((s.site + 1) & 63) > 60) { ++cross; if (s.kind == 0) ++cross0; }
		}
		CHECK(logsites::kSiteCount == 1111 && k0 == 212 && k1 == 897 && k2 == 2, "1111 rows: %d messages, %d sqrt checks, %d division checks", k0, k1, k2);
		CHECK(inc && rdata && pb, "sites strictly increasing, every format in .rdata, push_back in {5,7,8,9,11,12}");
		CHECK(cross == 53 && cross0 == 9, "%d sites whose rel32 crosses a 64-byte line (%d messages)", cross, cross0);
		char ch[40];
		ov::channel_of("[LoadBlock] Applying loadblock fragment (x)", ch, sizeof(ch));
		CHECK(!strcmp(ch, "LoadBlock"), "channel of '[LoadBlock] Applying' = %s", ch);
		ov::channel_of("Opening scene %s", ch, sizeof(ch));
		CHECK(!strcmp(ch, "(none)"), "channel of 'Opening scene' = %s", ch);
		ov::channel_of("[0123456789012345678901234567890123456789] x", ch, sizeof(ch));
		CHECK(!strcmp(ch, "(none)"), "a 40-character bracket = %s", ch);
		// site states
		const uint32_t site = 0x0045081B, f = 0x009EBD84, thunk = 0x6F801000;
		uint8_t call[5] = { 0xE8 }, push[5] = { 0x68 };
		int32_t rel = (int32_t)(0x0048D561 - (site + 5));
		memcpy(call + 1, &rel, 4);
		memcpy(push + 1, &f, 4);
		CHECK(ov::site_state(site, f, call, push, thunk) == ov::SITE_ORIGINAL, "original call -> original");
		rel = (int32_t)(thunk - (site + 5));
		memcpy(call + 1, &rel, 4);
		CHECK(ov::site_state(site, f, call, push, thunk) == ov::SITE_OURS, "call to the thunk -> ours");
		call[0] = 0x90;
		CHECK(ov::site_state(site, f, call, push, thunk) == ov::SITE_BAD_CALL, "other bytes -> call differs");
		push[1] ^= 1;
		CHECK(ov::site_state(site, f, call, push, thunk) == ov::SITE_BAD_PUSH, "push of another format -> push differs");
		push[1] ^= 1;
		call[0] = 0xE8;
		rel = (int32_t)(0x0048D561 - (0x0040003D + 5));
		memcpy(call + 1, &rel, 4);
		CHECK(ov::site_state(0x0040003D, f, call, push, thunk) == ov::SITE_CROSSES, "a site whose rel32 crosses a line -> left alone");
		CHECK(ov::site_state(site, 0x00401000, call, push, thunk) == ov::SITE_BAD_FMT, "format outside .rdata -> refused");
	}

	printf("== engine log: ring, repeat collapse, rate limit\n");
	{
		ov::LogRing *r = (ov::LogRing *)calloc(1, sizeof(ov::LogRing));
		char t[64];
		for (int i = 0; i < 2100; ++i)
		{
			snprintf(t, sizeof(t), "[LoadBlock] line %d", i);
			ov::log_ring_push(*r, 1, 0, t, 1000 + i, (uint32_t)i, 1);
		}
		const uint32_t first = ov::log_ring_first(*r);
		bool order = true;
		for (uint32_t i = first; i < r->total; ++i)
		{
			snprintf(t, sizeof(t), "[LoadBlock] line %u", i);
			if (strcmp(r->line[i % ov::kLogLines].text, t)) order = false;
		}
		CHECK(r->total == 2100 && first == 52 && order, "2100 pushes keep the newest 2048 in order (first %u)", first);
		ov::log_ring_clear(*r);
		ov::log_ring_push(*r, 3, 0, "[PhysX] same", 5000, 1, 1);
		ov::log_ring_push(*r, 3, 0, "[PhysX] same", 5500, 2, 1);
		ov::log_ring_push(*r, 3, 0, "[PhysX] same", 6400, 3, 1);
		ov::log_ring_push(*r, 3, 0, "[PhysX] same", 7600, 4, 1); // more than 1 s after the last repeat: a new line
		ov::log_ring_push(*r, 4, 1, "Invalid Sqrt argument", 7600, 4, 1);
		CHECK(r->total == 3 && r->line[0].repeat == 3 && r->line[1].repeat == 1 && r->collapsed == 2, "repeats within 1 s collapse (x%u), later ones do not",
			r->line[0].repeat);
		CHECK(r->nchan == 2 && !strcmp(r->chan[r->line[0].channel], "PhysX") && !strcmp(r->chan[r->line[2].channel], "(math)") && r->chan_n[0] == 2,
			"channels: PhysX (2 lines), (math)");
		ov::Rate rt = {};
		int pass = 0;
		for (int i = 0; i < 30; ++i) pass += ov::rate_ok(rt, 100);
		int pass2 = 0;
		for (int i = 0; i < 5; ++i) pass2 += ov::rate_ok(rt, 101);
		CHECK(pass == 20 && pass2 == 5, "rate limit: 20 per second per site (%d, then %d in the next second)", pass, pass2);
		free(r);
	}

	printf("RESULT: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
