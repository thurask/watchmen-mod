// rs_selftest.h - Watchmen Menu 0.2.0-preview6, misc group: the PURE parts of the ReShade compatibility self-test
// (s20/research_misc.md sections 2-7). No Windows, ReShade or game calls here, so test_host/rs_test.cpp can check every rule on
// its own: the ReShade.log parser, the ReShade.ini reader, EffectSearchPaths, the depth classification and linearisation,
// Generic Depth's aspect test, the format names, the input-test verdict, the screenshot statistics, the per-technique timing
// sums and the depth-setting advice.
//
// Evidence: the log record format and the compile messages [rs: dll_log.cpp:31-40, runtime.cpp:2182-2194]; the aspect test
// [rs: generic_depth_addon.cpp:357-373, default heuristic "similar aspect ratio"]; standard (not reversed) depth with
// P22 = f/(f-n) [code 0x42BB74]; ReShade linearises with near = 1, so FAR_PLANE = far/near [inferred].
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <string>
#include <vector>

namespace rs {

// ---------------------------------------------------------------------------------------------------------------- strings
static inline std::string trim(const std::string &s)
{
	size_t a = 0, b = s.size();
	while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
		++a;
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
		--b;
	return s.substr(a, b - a);
}
static inline bool ieq(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
		return false;
	for (size_t i = 0; i < a.size(); ++i)
	{
		char x = a[i], y = b[i];
		if (x >= 'A' && x <= 'Z')
			x = (char)(x - 'A' + 'a');
		if (y >= 'A' && y <= 'Z')
			y = (char)(y - 'A' + 'a');
		if (x != y)
			return false;
	}
	return true;
}
static inline std::string file_name(const std::string &p)
{
	const size_t k = p.find_last_of("\\/");
	return k == std::string::npos ? p : p.substr(k + 1);
}
// lines without CR / LF; a last line without a line end is kept
static inline std::vector<std::string> lines_of(const std::string &t)
{
	std::vector<std::string> v;
	size_t a = 0;
	while (a < t.size())
	{
		size_t b = t.find('\n', a);
		if (b == std::string::npos)
			b = t.size();
		std::string l = t.substr(a, b - a);
		while (!l.empty() && (l.back() == '\r' || l.back() == '\n'))
			l.pop_back();
		v.push_back(l);
		a = b + 1;
	}
	return v;
}

// ---------------------------------------------------------------------------------------------------------------- ReShade.log
// A record starts with "HH:MM:SS:mmm [tid] | LEVEL | " (LEVEL is ERROR, "WARN ", "INFO " or DEBUG), optionally preceded by
// "YYYY-MM-DDT" (or "YYYY-MM-DD ") in verbose builds; lines that do not start a record continue the one before. Returns the level (1 error,
// 2 warn, 3 info, 4 debug) and the offset of the message; 0 if the line does not start a record.
static inline int record_start(const std::string &l, size_t &msg)
{
	size_t p = 0;
	auto dig = [&](size_t i) { return i < l.size() && l[i] >= '0' && l[i] <= '9'; };
	if (l.size() > 11 && dig(0) && dig(1) && dig(2) && dig(3) && l[4] == '-' && dig(5) && dig(6) && l[7] == '-' && dig(8) && dig(9) && (l[10] == 'T' || l[10] == ' '))
		p = 11;
	// HH:MM:SS:mmm
	if (!(dig(p) && dig(p + 1) && l.size() > p + 12 && l[p + 2] == ':' && dig(p + 3) && dig(p + 4) && l[p + 5] == ':' && dig(p + 6) && dig(p + 7) &&
		l[p + 8] == ':' && dig(p + 9) && dig(p + 10) && dig(p + 11)))
		return 0;
	p += 12;
	if (p + 2 > l.size() || l[p] != ' ' || l[p + 1] != '[')
		return 0;
	p += 2;
	size_t q = p;
	while (q < l.size() && (l[q] == ' ' || (l[q] >= '0' && l[q] <= '9')))
		++q;
	if (q == p || q >= l.size() || l[q] != ']')
		return 0;
	p = q + 1;
	if (l.compare(p, 3, " | ") != 0)
		return 0;
	p += 3;
	static const char *const kLv[4] = { "ERROR", "WARN ", "INFO ", "DEBUG" };
	int lv = 0;
	for (int i = 0; i < 4 && !lv; ++i)
		if (l.compare(p, 5, kLv[i]) == 0)
			lv = i + 1;
	if (!lv)
		return 0;
	p += 5;
	if (l.compare(p, 3, " | ") != 0)
		return 0;
	msg = p + 3;
	return lv;
}

struct Effect { std::string name, path; std::vector<std::string> lines; };
struct LogResult
{
	bool any_record = false;
	bool session_found = false;     // an "Initializing crosire's ReShade version" record was in the text
	unsigned sessions = 0;
	std::string version;            // from the last Initializing record ('6.8.0.2156')
	unsigned records = 0;           // records of the counted session
	unsigned ok = 0, with_warnings = 0, failed = 0;
	std::vector<Effect> failed_fx, warn_fx;
	unsigned other_errors = 0, warns = 0;
	std::vector<std::string> error_lines, warn_lines;   // first 30 / first 10 (message line only)
};

// the quoted path after a prefix like "Failed to compile '" ; empty when the message does not start with it
static inline bool quoted_after(const std::string &m, const char *prefix, std::string &path, std::string &rest)
{
	const size_t n = strlen(prefix);
	if (m.compare(0, n, prefix) != 0)
		return false;
	const size_t e = m.find('\'', n);
	if (e == std::string::npos)
		return false;
	path = m.substr(n, e - n);
	rest = m.substr(e + 1);
	return true;
}

static inline LogResult parse_log(const std::string &text)
{
	struct Rec { int lv; std::string msg; std::vector<std::string> cont; };
	std::vector<Rec> recs;
	for (const std::string &l : lines_of(text))
	{
		size_t m = 0;
		const int lv = record_start(l, m);
		if (lv)
			recs.push_back({ lv, l.substr(m), {} });
		else if (!recs.empty())
			recs.back().cont.push_back(l);
		// a partial first line of a tail read belongs to nothing: dropped
	}
	LogResult r;
	r.any_record = !recs.empty();
	size_t first = 0;
	for (size_t i = 0; i < recs.size(); ++i)
		if (recs[i].msg.find("Initializing crosire's ReShade version") != std::string::npos)
		{
			first = i;
			r.session_found = true;
			++r.sessions;
			const size_t a = recs[i].msg.find("version '");
			const size_t b = a == std::string::npos ? std::string::npos : recs[i].msg.find('\'', a + 9);
			r.version = b == std::string::npos ? std::string() : recs[i].msg.substr(a + 9, b - a - 9);
		}
	for (size_t i = first; i < recs.size(); ++i)
	{
		const Rec &c = recs[i];
		++r.records;
		std::string path, rest;
		if (quoted_after(c.msg, "Failed to compile '", path, rest))
		{
			Effect e;
			e.path = path;
			e.name = file_name(path);
			for (size_t k = 0; k < c.cont.size() && e.lines.size() < 6; ++k)
				if (!trim(c.cont[k]).empty())
					e.lines.push_back(c.cont[k]);
			r.failed_fx.push_back(e);
			++r.failed;
			continue;
		}
		if (quoted_after(c.msg, "Successfully compiled '", path, rest))
		{
			if (rest.find("with warnings") != std::string::npos)
			{
				Effect e;
				e.path = path;
				e.name = file_name(path);
				for (size_t k = 0; k < c.cont.size() && e.lines.size() < 3; ++k)
					if (!trim(c.cont[k]).empty())
						e.lines.push_back(c.cont[k]);
				r.warn_fx.push_back(e);
				++r.with_warnings;
			}
			else
				++r.ok;
			continue;
		}
		if (c.lv == 1)
		{
			++r.other_errors;
			if (r.error_lines.size() < 30)
				r.error_lines.push_back(c.msg);
		}
		else if (c.lv == 2)
		{
			++r.warns;
			if (r.warn_lines.size() < 10)
				r.warn_lines.push_back(c.msg);
		}
	}
	return r;
}

// ---------------------------------------------------------------------------------------------------------------- ReShade.ini
// value of [section] key= (section and key case-insensitive; a UTF-8 BOM and spaces are ignored); false when missing
static inline bool ini_get(const std::string &text, const char *section, const char *key, std::string &out)
{
	std::string t = text;
	if (t.size() >= 3 && (uint8_t)t[0] == 0xEF && (uint8_t)t[1] == 0xBB && (uint8_t)t[2] == 0xBF)
		t = t.substr(3);
	std::string cur;
	for (const std::string &raw : lines_of(t))
	{
		const std::string l = trim(raw);
		if (l.empty() || l[0] == ';' || l[0] == '#')
			continue;
		if (l[0] == '[')
		{
			const size_t e = l.find(']');
			cur = e == std::string::npos ? std::string() : trim(l.substr(1, e - 1));
			continue;
		}
		const size_t eq = l.find('=');
		if (eq == std::string::npos)
			continue;
		if (ieq(cur, section) && ieq(trim(l.substr(0, eq)), key))
		{
			out = trim(l.substr(eq + 1));
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------------------- EffectSearchPaths
// comma-separated; quotes and spaces trimmed; a trailing "\**" or "\*" means recursive; a relative entry is resolved against
// base (ReShade's base path, with or without a trailing backslash); ".\" at the start is dropped
struct SearchPath { std::string path; bool recursive; };
static inline bool is_absolute(const std::string &p)
{
	return (p.size() >= 2 && p[1] == ':') || (p.size() >= 2 && (p[0] == '\\' || p[0] == '/') && (p[1] == '\\' || p[1] == '/'));
}
static inline std::vector<SearchPath> parse_search_paths(const std::string &value, const std::string &base)
{
	std::vector<SearchPath> v;
	size_t a = 0;
	while (a <= value.size())
	{
		size_t b = value.find(',', a);
		if (b == std::string::npos)
			b = value.size();
		std::string e = trim(value.substr(a, b - a));
		a = b + 1;
		if (e.size() >= 2 && e.front() == '"' && e.back() == '"')
			e = trim(e.substr(1, e.size() - 2));
		if (e.empty())
			continue;
		for (char &c : e)
			if (c == '/')
				c = '\\';
		bool rec = false;
		if (e.size() >= 3 && e.compare(e.size() - 3, 3, "\\**") == 0)
			rec = true, e.resize(e.size() - 3);
		else if (e.size() >= 2 && e.compare(e.size() - 2, 2, "\\*") == 0)
			rec = true, e.resize(e.size() - 2);
		else if (e == "**" || e == "*")
			rec = true, e = ".";
		while (e.size() > 3 && e.back() == '\\')
			e.pop_back();
		if (!is_absolute(e))
		{
			while (e.compare(0, 2, ".\\") == 0)
				e = e.substr(2);
			if (e == ".")
				e.clear();
			std::string b2 = base;
			for (char &c : b2)
				if (c == '/')
					c = '\\';
			if (!b2.empty() && b2.back() != '\\')
				b2 += '\\';
			e = b2 + e;
			while (e.size() > 3 && e.back() == '\\')
				e.pop_back();
		}
		v.push_back({ e, rec });
	}
	return v;
}

// ---------------------------------------------------------------------------------------------------------------- formats
static inline const char *format_name(uint32_t f)
{
	switch (f)
	{
	case 45: return "D24S8";
	case 0x5A544E49: return "INTZ";
	case 41: return "R32F";
	case 40: return "D32F";
	case 55: return "D16";
	case 44: return "R24G8_TYPELESS";
	case 0x38343244: return "D24X8";
	case 0x38363144: return "D16S8";
	case 20: return "D32F_S8";
	case 39: return "R32_TYPELESS";
	case 87: return "B8G8R8A8";
	case 88: return "B8G8R8X8";
	case 28: return "R8G8B8A8";
	default: return nullptr;
	}
}
static inline void format_text(uint32_t f, char *out, size_t n)
{
	const char *s = format_name(f);
	if (s)
		snprintf(out, n, "%s", s);
	else
		snprintf(out, n, "format %u (0x%X)", f, f);
}

// Generic Depth's own test (default heuristic): |W/H - w/h| <= 0.1 and 0.5 <= W/w, H/h <= 1.85 [rs 357-373]
static inline bool aspect_ok(float w, float h, float W, float H)
{
	if (w == 0.0f || h == 0.0f)
		return true;
	const float wr = W / w, hr = H / h;
	return fabsf(W / H - w / h) <= 0.1f && wr <= 1.85f && wr >= 0.5f && hr <= 1.85f && hr >= 0.5f;
}

// ---------------------------------------------------------------------------------------------------------------- depth
// non-linear depth d (0 near .. 1 far, standard projection) -> metres
static inline float linear_m(float d, float n, float f) { return n * f / (f - d * (f - n)); }

enum DepthKind { kMissing = 0, kFlat = 1, kUnclear = 2, kReal = 3 };
struct DepthClass
{
	int kind = kMissing;
	float mn = 0, mx = 0, mode_val = 0, mode_share = 0;
	int distinct = 0, n = 0;
	bool lin_ok = false;
	float lin_min = 0, lin_med = 0, lin_max = 0;
	char text[220] = "";
};
// v: n samples; near / far: the camera clip planes (lin_ok only when both are sane)
static inline DepthClass classify_depth(const float *v, int n, float near_, float far_)
{
	DepthClass c;
	c.n = n;
	if (n <= 0)
	{
		snprintf(c.text, sizeof(c.text), "missing (no samples)");
		return c;
	}
	for (int i = 0; i < n; ++i)
		if (!isfinite(v[i]))
		{
			snprintf(c.text, sizeof(c.text), "missing (invalid values)");
			return c;
		}
	std::vector<float> s(v, v + n);
	for (size_t i = 1; i < s.size(); ++i) // insertion sort: 256 values at most
	{
		const float x = s[i];
		size_t j = i;
		while (j > 0 && s[j - 1] > x)
			s[j] = s[j - 1], --j;
		s[j] = x;
	}
	c.mn = s.front();
	c.mx = s.back();
	int run = 1, best = 1;
	float best_v = s[0];
	c.distinct = 1;
	for (size_t i = 1; i < s.size(); ++i)
	{
		if (s[i] - s[i - 1] > 1e-7f)
		{
			++c.distinct;
			run = 1;
		}
		else if (++run > best)
			best = run, best_v = s[i];
	}
	c.mode_val = best_v;
	c.mode_share = (float)best / (float)n;
	if (near_ > 0.0005f && near_ < 100.0f && far_ > near_ && far_ < 1e7f)
	{
		c.lin_ok = true;
		c.lin_min = linear_m(c.mn, near_, far_);
		c.lin_med = linear_m(s[s.size() / 2], near_, far_);
		c.lin_max = linear_m(c.mx, near_, far_);
	}
	if (c.mx - c.mn < 1e-6f)
	{
		c.kind = kFlat;
		snprintf(c.text, sizeof(c.text), "flat at %.6f%s", c.mn, c.mn >= 0.999999f ? " (cleared to far)" : c.mn <= 1e-6f ? " (cleared to zero)" : "");
	}
	else if (c.mode_share >= 0.95f)
	{
		c.kind = kUnclear;
		snprintf(c.text, sizeof(c.text), "unclear: %.0f%% of the samples are %.6f; look at nearby walls or characters and run again", c.mode_share * 100.0f,
			c.mode_val);
	}
	else if (c.distinct >= 8 && c.mx - c.mn >= 1e-5f)
	{
		c.kind = kReal;
		if (c.lin_ok)
			snprintf(c.text, sizeof(c.text), "real (min %.5f max %.5f, %d distinct, %.1f m .. %.1f m)", c.mn, c.mx, c.distinct, c.lin_min, c.lin_max);
		else
			snprintf(c.text, sizeof(c.text), "real (min %.5f max %.5f, %d distinct)", c.mn, c.mx, c.distinct);
	}
	else
	{
		c.kind = kUnclear;
		snprintf(c.text, sizeof(c.text), "unclear: only %d distinct values between %.6f and %.6f", c.distinct, c.mn, c.mx);
	}
	return c;
}

// ---------------------------------------------------------------------------------------------------------------- advice
// RESHADE_DEPTH_* definitions: what this game needs [code 0x42BB74 standard depth; inferred FAR_PLANE = far / near].
// have_*: the effective value text ("" = not defined); far_plane_want 0 = camera not readable (default 1000 / 0.05 used)
struct Advice { std::vector<std::string> lines; };
static inline Advice depth_advice(const std::string &rev, const std::string &up, const std::string &logd, const std::string &far_plane, float far_plane_want,
	bool camera_read)
{
	Advice a;
	char b[300];
	auto zero = [](const std::string &v) { return v.empty() || v == "0"; };
	if (!zero(rev))
		a.lines.push_back("Advice: RESHADE_DEPTH_INPUT_IS_REVERSED is " + rev + "; this game uses standard depth (near 0, far 1), set it to 0.");
	if (!zero(up))
		a.lines.push_back("Advice: RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN is " + up + "; set it to 0 for this game.");
	if (!zero(logd))
		a.lines.push_back("Advice: RESHADE_DEPTH_INPUT_IS_LOGARITHMIC is " + logd + "; set it to 0 for this game.");
	const float want = far_plane_want > 0.0f ? far_plane_want : 20000.0f;
	const float have = far_plane.empty() ? 1000.0f : (float)atof(far_plane.c_str());
	if (!(fabsf(have - want) <= want * 0.05f))
	{
		snprintf(b, sizeof(b), "Advice: RESHADE_DEPTH_LINEARIZATION_FAR_PLANE = far/near = %.0f for this camera%s (now %s).", want,
			camera_read ? "" : " (default camera 1000 / 0.05; the live camera was not readable)", far_plane.empty() ? "not set: ReShade's default 1000" : far_plane.c_str());
		a.lines.push_back(b);
	}
	return a;
}

// ---------------------------------------------------------------------------------------------------------------- input test
// rs: frames ReShade saw W down; game: frames the game's keyboard byte had W down; frames: frames of the test
static inline const char *input_verdict(unsigned rs_frames, unsigned game_frames, unsigned frames, bool game_checked, char *out, size_t n)
{
	if (!game_checked)
		snprintf(out, n, "game keyboard not checked (W seen by ReShade in %u of %u frames)", rs_frames, frames);
	else if (rs_frames == 0 && game_frames == 0)
		snprintf(out, n, "no key seen (hold W while this window is open)");
	else if (rs_frames >= 20 && game_frames == 0)
		snprintf(out, n, "blocked");
	else if (rs_frames && game_frames * 2 >= rs_frames)
		snprintf(out, n, "NOT blocked: the game saw W in %u of %u frames", game_frames, rs_frames);
	else if (!rs_frames && game_frames)
		snprintf(out, n, "NOT blocked: the game saw W in %u frames while ReShade did not", game_frames);
	else
		snprintf(out, n, "partly (the game saw W in %u of %u frames)", game_frames, rs_frames);
	return out;
}

// ---------------------------------------------------------------------------------------------------------------- screenshot
struct Shot { double mean[3] = { 0, 0, 0 }, mean_luma = 0; unsigned hist[8] = {}; double black = 0, white = 0; uint64_t n = 0; };
static inline Shot shot_stats(const uint8_t *rgba, uint32_t w, uint32_t h)
{
	Shot s;
	const uint64_t n = (uint64_t)w * h;
	if (!rgba || !n)
		return s;
	double sum[3] = { 0, 0, 0 }, sl = 0;
	uint64_t nb = 0, nw = 0;
	for (uint64_t i = 0; i < n; ++i)
	{
		const uint8_t *p = rgba + i * 4;
		const double l = 0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2];
		sum[0] += p[0], sum[1] += p[1], sum[2] += p[2], sl += l;
		int b = (int)(l / 32.0);
		if (b > 7)
			b = 7;
		++s.hist[b];
		nb += l < 4.0;
		nw += l > 251.0;
	}
	for (int k = 0; k < 3; ++k)
		s.mean[k] = sum[k] / (double)n;
	s.mean_luma = sl / (double)n;
	s.black = (double)nb / (double)n;
	s.white = (double)nw / (double)n;
	s.n = n;
	return s;
}
static inline const char *shot_verdict(bool captured, const Shot &s, char *out, size_t n)
{
	if (!captured)
		snprintf(out, n, "capture failed");
	else if (s.black >= 0.99)
		snprintf(out, n, "capture returned a black image");
	else
		snprintf(out, n, "capture works (mean luma %.0f)", s.mean_luma);
	return out;
}

// ---------------------------------------------------------------------------------------------------------------- technique timing
// per technique handle: summed CPU microseconds and frame count; the table is dropped when the effects reload (handles die)
struct TechRow { uint64_t handle; double cpu_us; double gpu_ms; unsigned cpu_n, gpu_n; };
struct Timing
{
	TechRow rows[128];
	int n = 0;
	unsigned gen = 0, frames = 0, gpu_frames = 0, gpu_not_ready = 0, dropped = 0;
	double total_us = 0;
	void reset() { n = 0; frames = 0; gpu_frames = 0; gpu_not_ready = 0; dropped = 0; total_us = 0; }
	TechRow *row(uint64_t h)
	{
		for (int i = 0; i < n; ++i)
			if (rows[i].handle == h)
				return &rows[i];
		if (n >= 128)
		{
			++dropped;
			return nullptr;
		}
		rows[n] = TechRow{ h, 0.0, 0.0, 0, 0 };
		return &rows[n++];
	}
	void add_cpu(uint64_t h, double us)
	{
		if (TechRow *r = row(h))
			r->cpu_us += us, ++r->cpu_n;
	}
	void reloaded() { ++gen; reset(); }
};

} // namespace rs
