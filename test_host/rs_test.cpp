// rs_test.cpp - unit tests of src/rs_selftest.h (ReShade.log parser, ReShade.ini reader, EffectSearchPaths, depth classification and
// linearisation, Generic Depth's aspect test, the depth advice, the input verdict, the screenshot statistics, the timing table) and of
// src/snd.h (the sound toggles' send / re-assert / back-off decision), plus the misc group's signatures in src/misc_sigs.h.
// Usage: rs_test.exe <fixtures dir> [<exe>]: the fixtures dir holds ReShade_sample.log / .ini (test_host/gen_fixtures.py); with the exe
// the signatures are compared with its bytes. No game, no ReShade. Run by run_tests.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
#include <string>
#include <vector>
#include "../src/rs_selftest.h"
#include "../src/snd.h"
#include "../src/misc_sigs.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_ok; printf("  ok   : "); } else { ++g_fail; printf("  FAIL : "); } printf(__VA_ARGS__); printf("\n"); } while (0)

static std::string read_text(const std::string &p)
{
	std::string s;
	FILE *f = fopen(p.c_str(), "rb");
	if (!f)
		return s;
	char b[65536];
	size_t n;
	while ((n = fread(b, 1, sizeof(b), f)) > 0)
		s.append(b, n);
	fclose(f);
	return s;
}
static std::vector<uint8_t> g_exe;
static bool exe_bytes(uint32_t va, uint8_t *out, size_t n)
{
	if (g_exe.size() < 0x400)
		return false;
	const uint32_t pe = *reinterpret_cast<const uint32_t *>(&g_exe[0x3C]);
	const uint16_t nsec = *reinterpret_cast<const uint16_t *>(&g_exe[pe + 6]), opt = *reinterpret_cast<const uint16_t *>(&g_exe[pe + 20]);
	const uint32_t base = *reinterpret_cast<const uint32_t *>(&g_exe[pe + 24 + 28]);
	const uint32_t rva = va - base;
	for (int i = 0; i < nsec; ++i)
	{
		const uint8_t *sh = &g_exe[pe + 24 + opt + 40 * i];
		const uint32_t vad = *reinterpret_cast<const uint32_t *>(sh + 12), rsz = *reinterpret_cast<const uint32_t *>(sh + 16),
			rpt = *reinterpret_cast<const uint32_t *>(sh + 20);
		if (rva >= vad && rva - vad + n <= rsz && rpt + (rva - vad) + n <= g_exe.size())
		{
			memcpy(out, &g_exe[rpt + (rva - vad)], n);
			return true;
		}
	}
	return false;
}

int main(int argc, char **argv)
{
	const std::string fx = argc > 1 ? argv[1] : "fixtures";
	if (argc > 2)
	{
		const std::string e = read_text(argv[2]);
		g_exe.assign(e.begin(), e.end());
	}
	printf("== rs_test: ReShade.log parser\n");
	{
		const char *syn =
			"10:00:00:000 [  100] | INFO  | Initializing crosire's ReShade version '6.7.0.1' (32-bit) loaded from 'x' ...\r\n"
			"10:00:01:000 [  100] | ERROR | Failed to compile 'C:\\old\\Z.fx'!\r\n"
			"10:00:02:000 [  100] | INFO  | Successfully compiled 'C:\\old\\Y.fx' in 0.1 s.\r\n"
			"11:00:00:000 [ 7720] | INFO  | Initializing crosire's ReShade version '6.8.0.2156' (32-bit) loaded from 'C:\\G\\d3d9.dll' ...\r\n"
			"11:00:00:010 [ 7720] | INFO  | Successfully compiled 'C:\\x\\A.fx' in 0.012000 s.\r\n"
			"11:00:00:020 [ 7721] | INFO  | Successfully compiled 'C:\\x\\SMAA.fx' in 0.6 s.\r\n"
			"11:00:00:030 [ 7722] | INFO  | Successfully compiled 'C:\\x\\Deband.fx' permutation in 0.2 s.\r\n"
			"11:00:00:040 [ 7722] | WARN  | Successfully compiled 'C:\\x\\W.fx' in 0.2 s with warnings:\r\n"
			"C:\\x\\W.fx(10, 5): warning X3206: implicit truncation\r\n"
			"C:\\x\\W.fx(11, 5): warning X3206: implicit truncation\r\n"
			"11:00:00:050 [ 7722] | ERROR | Failed to compile 'C:\\x\\B.fx':\r\n"
			"C:\\x\\B.fx(1, 1): error X3000: syntax error\r\n"
			"C:\\x\\B.fx(2, 1): error X3004: undeclared identifier\r\n"
			"\r\n"
			"C:\\x\\B.fx(3, 1): error X3000: one more\r\n"
			"C:\\x\\B.fx(4, 1): error X3000: and more\r\n"
			"11:00:00:060 [ 7722] | ERROR | Failed to compile 'C:\\x\\C.fx' permutation!\r\n"
			"11:00:00:070 [ 7720] | ERROR | Failed to create device!\r\n"
			"11:00:00:080 [ 7720] | WARN  | Reference count inconsistent\r\n"
			"11:00:00:090 [ 7720] | DEBUG | something\r\n"
			"11:00:00:100 [ 7720] | INFO  | Successfully compiled 'C:\\x\\Last.fx' in 0.1 s."; // no line end
		const rs::LogResult r = rs::parse_log(syn);
		CHECK(r.session_found && r.sessions == 2 && r.version == "6.8.0.2156", "two sessions found, the last one counted (version '%s')", r.version.c_str());
		CHECK(r.ok == 4 && r.with_warnings == 1 && r.failed == 2, "compiled: %u ok (incl. a permutation and a last line without CRLF), %u with warnings, %u failed",
			r.ok, r.with_warnings, r.failed);
		CHECK(r.failed_fx.size() == 2 && r.failed_fx[0].name == "B.fx" && r.failed_fx[1].name == "C.fx" && r.failed_fx[0].lines.size() == 4 &&
			r.failed_fx[0].lines[3].find("and more") != std::string::npos && r.failed_fx[1].lines.empty(),
			"failed names B.fx (4 continuation lines kept, the blank one skipped), C.fx (permutation, no lines)");
		CHECK(r.warn_fx.size() == 1 && r.warn_fx[0].name == "W.fx" && r.warn_fx[0].lines.size() == 2, "the warning effect W.fx with its 2 lines");
		CHECK(r.other_errors == 1 && r.error_lines.size() == 1 && r.error_lines[0] == "Failed to create device!" && r.warns == 1,
			"other ERROR records: 1 (the earlier session's Z.fx is ignored); WARN records: 1");
		// verbose time stamps and a partial first line (tail read)
		const char *verbose = "ial line without a record start\r\n"
			"2026-10-10T11:00:00:010 [ 7720] | INFO  | Successfully compiled 'C:\\x\\A.fx' in 0.012000 s.\r\n"
			"2026-10-10T11:00:00:050 [ 7722] | ERROR | Failed to compile 'C:\\x\\B.fx':\r\nC:\\x\\B.fx(1, 1): error X3000: syntax error\r\n";
		const rs::LogResult v = rs::parse_log(verbose);
		CHECK(!v.session_found && v.ok == 1 && v.failed == 1 && v.failed_fx[0].lines.size() == 1, "verbose 'YYYY-MM-DDT' stamps parse the same; a partial first line is dropped");
		CHECK(rs::parse_log("2026-10-09 19:59:00:000 [4242] | INFO  | Initializing crosire's ReShade version '6.8.0.2135' (32-bit) ...\r\n").version == "6.8.0.2135",
			"a 'YYYY-MM-DD ' prefix is accepted too");
		size_t m = 0;
		CHECK(rs::record_start("11:00:00:010 [ 7720] | INFO  | x", m) == 3 && m == 31 && rs::record_start("11:00:00:010 [7720] | WARN  | x", m) == 2 &&
			!rs::record_start("11:00:00:01 [ 7720] | INFO  | x", m) && !rs::record_start("11:00:00:010 [ 7720] | NOTE  | x", m) &&
			!rs::record_start("C:\\x\\B.fx(1, 1): error", m), "record start: levels, thread id with / without padding; bad stamps / levels are continuations");
		const std::string real = read_text(fx + "/ReShade_sample.log");
		const rs::LogResult u = rs::parse_log(real);
		CHECK(!real.empty() && u.session_found && u.version == "6.8.0.2156" && u.ok == 32 && u.with_warnings == 0 && u.failed == 0 && u.other_errors == 0 && u.warns == 2,
			"the sample ReShade.log (fixture): 6.8.0.2156, 32 compiled, 0 failed, 0 other errors, 2 warnings");
	}
	printf("== rs_test: ReShade.ini, EffectSearchPaths\n");
	{
		std::string v;
		const std::string ini = "\xEF\xBB\xBF[GENERAL]\r\nInputProcessing=7\r\n[INPUT]\r\nKeyOverlay=36,0,0,0\r\n  inputprocessing = 2 \r\n[DEPTH]\r\nDepthCopyBeforeClears=1\r\n";
		CHECK(rs::ini_get(ini, "INPUT", "InputProcessing", v) && v == "2", "[INPUT] InputProcessing = 2 (the same key in [GENERAL] ignored, case and spaces)");
		CHECK(rs::ini_get(ini, "GENERAL", "InputProcessing", v) && v == "7" && rs::ini_get(ini, "depth", "depthcopybeforeclears", v) && v == "1",
			"section-aware; the BOM before the first section is ignored");
		CHECK(!rs::ini_get(ini, "INPUT", "KeyEffects", v) && !rs::ini_get(ini, "ADDON", "DisabledAddons", v), "missing keys / sections: not found");
		const std::string user = read_text(fx + "/ReShade_sample.ini");
		CHECK(rs::ini_get(user, "INPUT", "InputProcessing", v) && v == "2" && rs::ini_get(user, "GENERAL", "EffectSearchPaths", v) && v == ".\\reshade-shaders\\Shaders\\**" &&
			rs::ini_get(user, "SCREENSHOT", "SavePath", v) && v == ".\\", "the sample ReShade.ini (fixture): InputProcessing 2, EffectSearchPaths, SavePath");
		auto sp = rs::parse_search_paths(".\\reshade-shaders\\Shaders\\**", "C:\\Games\\W\\Data\\Engine");
		CHECK(sp.size() == 1 && sp[0].path == "C:\\Games\\W\\Data\\Engine\\reshade-shaders\\Shaders" && sp[0].recursive, "'.\\reshade-shaders\\Shaders\\**' -> base + folder, recursive");
		sp = rs::parse_search_paths("C:\\a\\*, \"D:\\b c\\fx\" ,C:/d/e/,  .\\", "C:\\base\\");
		CHECK(sp.size() == 4 && sp[0].path == "C:\\a" && sp[0].recursive && sp[1].path == "D:\\b c\\fx" && !sp[1].recursive && sp[2].path == "C:\\d\\e" &&
			!sp[2].recursive && sp[3].path == "C:\\base" && !sp[3].recursive, "a comma list with quotes, spaces, slashes; 'C:\\a\\*' recursive, 'C:\\a' not, '.\\' = base");
		CHECK(rs::parse_search_paths("", "C:\\x").empty() && rs::parse_search_paths(" , ,", "C:\\x").empty(), "empty entries are skipped");
	}
	printf("== rs_test: depth classification, linearisation, aspect test, formats, advice\n");
	{
		float v[256];
		for (float &x : v) x = 1.0f;
		rs::DepthClass c = rs::classify_depth(v, 256, 0.05f, 1000.0f);
		CHECK(c.kind == rs::kFlat && strstr(c.text, "flat at 1.000000 (cleared to far)"), "all 1.0 -> '%s'", c.text);
		for (float &x : v) x = 0.0f;
		c = rs::classify_depth(v, 256, 0.05f, 1000.0f);
		CHECK(c.kind == rs::kFlat && strstr(c.text, "(cleared to zero)"), "all 0 -> '%s'", c.text);
		for (int i = 0; i < 256; ++i) v[i] = 0.98f + (0.9999f - 0.98f) * (float)i / 255.0f;
		c = rs::classify_depth(v, 256, 0.05f, 1000.0f);
		CHECK(c.kind == rs::kReal && c.distinct >= 200 && c.lin_ok && c.lin_min > 2.0f && c.lin_max > 300.0f, "a ramp 0.98..0.9999 -> real ('%s')", c.text);
		for (int i = 0; i < 256; ++i) v[i] = i < 250 ? 1.0f : 0.99f + 0.001f * (float)i / 256.0f;
		c = rs::classify_depth(v, 256, 0.05f, 1000.0f);
		CHECK(c.kind == rs::kUnclear && c.mode_share > 0.97f && strstr(c.text, "unclear"), "250 x 1.0 + 6 others -> unclear ('%s')", c.text);
		for (int i = 0; i < 256; ++i) v[i] = 0.5f;
		v[17] = NAN;
		c = rs::classify_depth(v, 256, 0.05f, 1000.0f);
		CHECK(c.kind == rs::kMissing && !strcmp(c.text, "missing (invalid values)"), "one NaN -> missing");
		for (int i = 0; i < 256; ++i) v[i] = 0.5f + (float)(i % 4) * 1e-6f;
		c = rs::classify_depth(v, 256, 0.05f, 1000.0f);
		CHECK(c.kind == rs::kUnclear, "4 distinct values only -> unclear ('%s')", c.text);
		c = rs::classify_depth(v, 256, NAN, 1000.0f);
		CHECK(!c.lin_ok, "no metres without a sane near plane");
		const float m = rs::linear_m(0.9999f, 0.05f, 1000.0f);
		CHECK(fabsf(m - 333.22f) / 333.22f < 0.001f, "linearisation n 0.05, f 1000, d 0.9999 -> %.2f m (50 / 0.150050 = 333.22)", m);
		CHECK(fabsf(rs::linear_m(0.0f, 0.05f, 1000.0f) - 0.05f) < 1e-6f && fabsf(rs::linear_m(1.0f, 0.05f, 1000.0f) - 1000.0f) < 0.01f, "d 0 -> near, d 1 -> far");
		CHECK(rs::aspect_ok(1920, 1080, 1920, 1080) && !rs::aspect_ok(960, 540, 1920, 1080) && !rs::aspect_ok(512, 256, 1920, 1080) &&
			!rs::aspect_ok(1080, 1920, 1920, 1080) && rs::aspect_ok(1280, 720, 1920, 1080) && rs::aspect_ok(0, 0, 1920, 1080),
			"Generic Depth's aspect test: 1920x1080 ok; 960x540 no (back buffer / buffer = 2.0 > 1.85); 512x256 no; 1080x1920 no; 1280x720 ok");
		char ft[40];
		rs::format_text(45, ft, sizeof(ft));
		CHECK(!strcmp(ft, "D24S8") && !strcmp(rs::format_name(0x5A544E49), "INTZ") && !strcmp(rs::format_name(41), "R32F") && !rs::format_name(12345),
			"format names: 45 D24S8, INTZ, 41 R32F; unknown -> number");
		rs::format_text(12345, ft, sizeof(ft));
		CHECK(!strcmp(ft, "format 12345 (0x3039)"), "unknown format text '%s'", ft);
		rs::Advice a = rs::depth_advice("0", "0", "0", "20000.0", 20000.0f, true);
		CHECK(a.lines.empty(), "0 / 0 / 0 / 20000: no advice");
		a = rs::depth_advice("1", "0", "", "1000.0", 0.0f, false);
		CHECK(a.lines.size() == 2 && a.lines[0].find("REVERSED is 1") != std::string::npos && a.lines[1].find("= 20000") != std::string::npos &&
			a.lines[1].find("default camera") != std::string::npos && a.lines[1].find("now 1000.0") != std::string::npos,
			"FAR_PLANE 1000 (ReShade's default) -> advice 20000 (default camera); REVERSED 1 -> advice 0");
		a = rs::depth_advice("0", "1", "1", "", 15000.0f, true);
		CHECK(a.lines.size() == 3 && a.lines[2].find("= 15000 for this camera (now not set") != std::string::npos, "UPSIDE_DOWN / LOGARITHMIC 1, FAR_PLANE not defined");
	}
	printf("== rs_test: input verdict, screenshot statistics, timing table\n");
	{
		char b[200];
		CHECK(!strcmp(rs::input_verdict(170, 0, 180, true, b, sizeof(b)), "blocked"), "ReShade saw W 170 frames, the game 0 -> blocked");
		CHECK(!strcmp(rs::input_verdict(170, 160, 180, true, b, sizeof(b)), "NOT blocked: the game saw W in 160 of 170 frames"), "-> '%s'", b);
		CHECK(!strcmp(rs::input_verdict(0, 0, 180, true, b, sizeof(b)), "no key seen (hold W while this window is open)"), "nothing held -> no key seen");
		CHECK(!strncmp(rs::input_verdict(170, 20, 180, true, b, sizeof(b)), "partly", 6) && !strncmp(rs::input_verdict(10, 0, 180, true, b, sizeof(b)), "partly", 6),
			"few game frames, or W held too briefly -> partly");
		CHECK(!strncmp(rs::input_verdict(170, 0, 180, false, b, sizeof(b)), "game keyboard not checked", 25), "wrong keyboard vtable / code -> not checked");
		uint8_t img[4 * 4 * 4];
		for (int i = 0; i < 16; ++i) img[i * 4] = img[i * 4 + 1] = img[i * 4 + 2] = (uint8_t)(i < 8 ? 0 : 255), img[i * 4 + 3] = 255;
		rs::Shot s = rs::shot_stats(img, 4, 4);
		CHECK(s.n == 16 && fabs(s.black - 0.5) < 1e-9 && fabs(s.white - 0.5) < 1e-9 && s.hist[0] == 8 && s.hist[7] == 8 && fabs(s.mean_luma - 127.5) < 0.01,
			"4x4 half black / half white: black 50 %%, white 50 %%, luma 127.5, histogram ends");
		CHECK(!strcmp(rs::shot_verdict(true, s, b, sizeof(b)), "capture works (mean luma 128)"), "-> '%s'", b);
		memset(img, 0, sizeof(img));
		s = rs::shot_stats(img, 4, 4);
		CHECK(!strcmp(rs::shot_verdict(true, s, b, sizeof(b)), "capture returned a black image") && !strcmp(rs::shot_verdict(false, s, b, sizeof(b)), "capture failed"),
			"all black -> black image; false -> failed");
		static rs::Timing t;
		t.reset();
		t.add_cpu(0x10, 100.0), t.add_cpu(0x20, 50.0), t.add_cpu(0x10, 300.0);
		CHECK(t.n == 2 && t.rows[0].cpu_us == 400.0 && t.rows[0].cpu_n == 2 && t.rows[1].cpu_n == 1, "per handle sums");
		const unsigned g0 = t.gen;
		t.reloaded();
		CHECK(t.n == 0 && t.gen == g0 + 1, "a reload drops the sums and moves the generation");
		for (int i = 0; i < 130; ++i) t.add_cpu(0x1000 + (uint64_t)i, 1.0);
		CHECK(t.n == 128 && t.dropped == 2, "at most 128 rows (2 dropped)");
	}
	printf("== rs_test: sound toggles decision (snd.h)\n");
	{
		const float f1 = snd::factor_of(true, 0.7f), f2 = snd::factor_of(false, 0.7f), f3 = snd::factor_of(false, 3.0f), f4 = snd::factor_of(false, NAN);
		CHECK(f1 == 0.0f && fabsf(f2 - 0.7f) < 1e-6f && f3 == 1.0f && f4 == 0.0f, "factor = off ? 0 : level (clamped 0..1): %g %g %g %g", f1, f2, f3, f4);
		snd::Cat c;
		uint64_t now = 100000;
		CHECK(snd::decide(c, 1.0f, 1.0f, true, now, true) == snd::kNone, "nothing wanted, game at 1: no send");
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now, false) == snd::kNone, "preconditions missing: no send");
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now, true) == snd::kSend, "music off: one send");
		snd::sent(c, 0.0f, now, false);
		CHECK(snd::decide(c, 0.0f, 0.0f, true, now + 16, true) == snd::kNone, "the factor took: nothing more");
		// the game resets it to 1.0 (Options menu)
		now += 5000;
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now, true) == snd::kNone && snd::decide(c, 0.0f, 1.0f, true, now + 900, true) == snd::kNone,
			"reset seen: not before 1 s");
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 1000, true) == snd::kResend && !c.episode_logged, "after 1 s (last send >= 3 s ago): resend");
		c.episode_logged = true; // the caller logged the episode
		CHECK(snd::decide(c, 0.0f, 0.0f, true, now + 1100, true) == snd::kNone && c.episode_logged, "the factor took again: the episode is not over yet (< 2 s)");
		snd::sent(c, 0.0f, now + 1000, true);
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 2500, true) == snd::kNone && snd::decide(c, 0.0f, 1.0f, true, now + 3900, true) == snd::kNone,
			"no resend within 3 s of the last send");
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 4000, true) == snd::kResend, "third second -> resend #2");
		snd::sent(c, 0.0f, now + 4000, true);
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 6000, true) == snd::kNone && snd::decide(c, 0.0f, 1.0f, true, now + 7000, true) == snd::kResend,
			"reset seen again at +6 s; resend #3 at +7 s");
		snd::sent(c, 0.0f, now + 7000, true);
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 9000, true) == snd::kNone && snd::decide(c, 0.0f, 1.0f, true, now + 10000, true) == snd::kPause &&
			c.paused_until == now + 25000 && c.pauses == 1, "a 4th reset within 10 s of 3 resends -> pause 15 s instead");
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 20000, true) == snd::kNone, "paused: nothing sent");
		CHECK(snd::decide(c, 0.0f, 1.0f, true, now + 25000, true) == snd::kNone && snd::decide(c, 0.0f, 1.0f, true, now + 26000, true) == snd::kResend,
			"pause over: the 1 s rule again, then a resend");
		snd::sent(c, 0.0f, now + 26000, true);
		CHECK(snd::decide(c, 1.0f, 0.0f, true, now + 26100, true) == snd::kSend, "box unticked: 1.0 sent at once (no back-off)");
		snd::sent(c, 1.0f, now + 26100, false);
		CHECK(snd::decide(c, 1.0f, 0.5f, true, now + 40000, true) == snd::kNone, "wanted 1.0: the add-on never fights the game's value");
		c.force = true;
		CHECK(snd::decide(c, 1.0f, 0.5f, true, now + 40001, true) == snd::kSend && !c.force, "Switch everything off with a factor != 1: 1.0 forced once");
		CHECK(c.sends == 6 && c.resends == 4 && c.pauses == 1, "counters: %u sends, %u resends, %u pause", c.sends, c.resends, c.pauses);
	}
	printf("== rs_test: misc_sigs.h (sound and keyboard signatures)\n");
	{
		CHECK(sizeof(game::kSigSound) / sizeof(game::kSigSound[0]) == 9 && sizeof(game::kSigKeyboard) / sizeof(game::kSigKeyboard[0]) == 2,
			"9 sound signatures, 2 keyboard signatures");
		CHECK(game::kHashSetMusicVol == 0x683EB0F3 && game::kHashSetEffectsVol == 0x77D57BB5 && game::kHashSetVoiceVol == 0xBA75DE8C,
			"hashes match the registration pushes (push imm32 bytes in the signatures)");
		uint32_t h1, h2, h3;
		memcpy(&h1, game::kSigSound[0].bytes + 6, 4); memcpy(&h2, game::kSigSound[1].bytes + 6, 4); memcpy(&h3, game::kSigSound[2].bytes + 6, 4);
		uint32_t f1, f2, f3;
		memcpy(&f1, game::kSigSound[0].bytes + 1, 4); memcpy(&f2, game::kSigSound[1].bytes + 1, 4); memcpy(&f3, game::kSigSound[2].bytes + 1, 4);
		CHECK(h1 == game::kHashSetEffectsVol && h2 == game::kHashSetMusicVol && h3 == game::kHashSetVoiceVol && f1 == game::kSigSound[3].va &&
			f2 == game::kSigSound[4].va && f3 == game::kSigSound[5].va, "each registration binds its hash to the handler whose prologue is checked");
		if (g_exe.empty() && argc > 2)
			CHECK(false, "[measured] exe byte comparison: %s could not be read", argv[2]);
		else if (g_exe.empty())
			printf("  exe byte comparison SKIPPED (no exe given; run_tests.sh passes $WM_EXE)\n");
		else
		{
			int same = 0, total = 0;
			for (const game::Signature &s : game::kSigSound)
			{
				uint8_t b[16];
				++total;
				same += exe_bytes((uint32_t)s.va, b, 16) && !memcmp(b, s.bytes, 16);
			}
			for (const game::Signature &s : game::kSigKeyboard)
			{
				uint8_t b[16];
				++total;
				same += exe_bytes((uint32_t)s.va, b, 16) && !memcmp(b, s.bytes, 16);
			}
			CHECK(same == total, "%d of %d signatures equal the exe bytes [measured]", same, total);
			uint8_t vt[4];
			CHECK(exe_bytes(0x009EDF08, vt, 4) && (vt[0] | vt[1] | vt[2] | vt[3]), "the KeyboardWin32 vtable 0x9EDF08 lies in the exe image");
		}
	}
	printf("rs_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
