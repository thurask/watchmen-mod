// report_test.cpp - offline test (Wine) of src/report_fs.h, the file side of "Send logs (make a report folder)"
// (0.2.0-preview3). Builds a fake game folder in a temp folder and runs exactly the add-on's code on it:
//   * a non-ASCII game folder; ReShade.log held open for writing WITHOUT write sharing (as ReShade holds it: must still
//     copy); ReShade.ini held with share 0 (cannot be read: listed as failed, the rest goes on); ReShadePreset.ini
//     missing; a preset named by ReShade.ini; a small and a 201 MB (sparse) crash dump; PROGRESS / SETTINGS.kpw;
//     the Dominatrix_3 files with one cached and one computed sha256; 25 WARN / ERROR lines (only the last 20 go in);
//   * nothing outside the report folder changes (every source byte-identical with the same time, no new file);
//   * the same second twice (unique suffix), every source missing, a path over 300 characters, the reports folder name
//     taken by a file, the folder not creatable (access denied), disk full (fault injection), cancel, a log bigger than
//     the copy limit (only its end is copied).
//   * review fixes: the free-space reserve (fault injection: dumps need 10% of the drive, 1 to 5 GB; other files 256 MB;
//     free space unknown), only the newest 2 crash dumps by write time (older ones listed), disk full during the second
//     dump (the first dump copy removed too) and during REPORT.txt (dump copies removed, REPORT.txt written again),
//     a source that changes while it is copied (copied again; still changing after 3 tries: kept with a note; same-size
//     rewrite seen by the write time), files read on the game thread (Input::pre: the worker writes those bytes and never
//     opens the source, held here with share 0), a PresetPath= outside the game folder (named, not copied), the privacy
//     note and the free-space line in REPORT.txt.
// Usage: report_test.exe <work dir>
#define REP_FAULTS 1
#include "../src/report_fs.h"
#include <stdio.h>
#include <string>
#include <vector>
#include <map>

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { printf("  ok   : "); ++g_ok; } else { printf("  FAIL : "); ++g_fail; } printf(__VA_ARGS__); printf("\n"); } while (0)

using rep::lp;
static std::wstring W(const std::string &s) { return rep::wide(s); }

static bool wfile(const std::wstring &p, const std::string &d)
{
	HANDLE h = CreateFileW(lp(p).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	DWORD w = 0;
	const bool ok = WriteFile(h, d.data(), (DWORD)d.size(), &w, nullptr) && w == d.size();
	CloseHandle(h);
	return ok;
}
static std::string rfile(const std::wstring &p)
{
	std::string out;
	DWORD e = 0;
	rep::read_part(p, 64u << 20, false, out, e);
	return out;
}
static bool exists(const std::wstring &p) { return GetFileAttributesW(lp(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
static void mkdirs(const std::wstring &p)
{
	const std::wstring f = rep::full(p);
	for (size_t i = 3; i <= f.size(); ++i)
		if (i == f.size() || f[i] == L'\\')
			CreateDirectoryW(lp(f.substr(0, i)).c_str(), nullptr);
}
static std::string sha_of(const std::string &d)
{
	char h[65];
	sha256::Ctx c;
	sha256::init(c);
	sha256::update(c, reinterpret_cast<const uint8_t *>(d.data()), d.size());
	sha256::final_hex(c, h);
	return h;
}
static bool has(const std::string &t, const std::string &s) { return t.find(s) != std::string::npos; }

// every file under a folder (relative name -> size + mtime + sha256), skipping one sub-folder
struct Snap { uint64_t size; FILETIME mt; std::string sha; };
static void snap(const std::wstring &dir, const std::wstring &rel, const std::wstring &skip, std::map<std::wstring, Snap> &out)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(lp(rep::join(dir, L"*")).c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE)
		return;
	do
	{
		const std::wstring n = fd.cFileName;
		if (n == L"." || n == L".." || n == skip)
			continue;
		const std::wstring p = rep::join(dir, n), r = rel.empty() ? n : rel + L"\\" + n;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
		{
			out[r + L"\\"] = Snap{ 0, {}, "" };
			snap(p, r, skip, out);
			continue;
		}
		Snap s;
		s.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
		s.mt = fd.ftLastWriteTime;
		s.sha = s.size < (8u << 20) ? sha_of(rfile(p)) : std::string("big");
		out[r] = s;
	} while (FindNextFileW(h, &fd));
	FindClose(h);
}
static bool same_snap(const std::map<std::wstring, Snap> &a, const std::map<std::wstring, Snap> &b, std::string &why)
{
	if (a.size() != b.size())
	{
		why = rep::fmt("%u entries before, %u after", (unsigned)a.size(), (unsigned)b.size());
		return false;
	}
	for (const auto &e : a)
	{
		auto it = b.find(e.first);
		if (it == b.end() || it->second.size != e.second.size || it->second.sha != e.second.sha ||
			CompareFileTime(&it->second.mt, &e.second.mt) != 0)
		{
			why = "changed: " + rep::u8(e.first);
			return false;
		}
	}
	return true;
}
static std::vector<std::wstring> subdirs(const std::wstring &dir)
{
	std::vector<std::wstring> v;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(lp(rep::join(dir, L"*")).c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE)
		return v;
	do
		if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
			v.push_back(fd.cFileName);
	while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(v.begin(), v.end());
	return v;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc < 2)
	{
		printf("usage: report_test <work dir>\n");
		return 2;
	}
	CRITICAL_SECTION lock;
	InitializeCriticalSection(&lock);
	const std::wstring work = rep::full(W(argv[1]));
	// the free-space check sees 500 GB free of 1000 GB unless a test says otherwise (the real drive may be fuller)
	rep::g_fault_free = 500ll << 30;
	rep::g_fault_total = 1000ll << 30;
	printf("== report_fs: fake game folder with a non-ASCII name\n");
	const std::wstring game = rep::join(work, L"Watchmen P\u00e4rt 2 \u65e5\u672c \u00dcml\u00e4ut");
	const std::wstring engine = rep::join(game, L"Data\\Engine"), data = rep::join(engine, L"watchmen_menu_data");
	const std::wstring prof = rep::join(game, L"SaveData\\Profile1");
	mkdirs(data);
	mkdirs(prof);
	mkdirs(rep::join(engine, L"ShaderCache"));
	const std::string exe_bytes = std::string(300000, 'x') + "exe";
	std::string log;
	for (int i = 1; i <= 25; ++i)
		log += rep::fmt("2026-10-09 20:00:%02d.000 | %s | problem number %02d\r\n2026-10-09 20:00:%02d.500 | INFO  | fine %02d\r\n", i,
			i % 2 ? "WARN " : "ERROR", i, i, i);
	log += "2026-10-09 20:01:00.000 | INFO  | STATUS mode=1 checkpoint=920 speed=1.00\r\n";
	const std::string rs_log = "2026-10-09 19:59:00:000 [12345] | INFO  | Initializing crosire's ReShade version '6.8.0.2135' (32-bit) loaded from \"C:\\Games\\d3d9.dll\" ...\r\n"
		"2026-10-09 19:59:00:001 [12345] | INFO  | Running on Windows 10.\r\n";
	struct F { std::wstring p; std::string d; };
	const std::vector<F> files = {
		{ rep::join(engine, L"KapowMultiDEDRM.exe"), exe_bytes },
		{ rep::join(engine, L"d3d9.dll"), "fake reshade dll" },
		{ rep::join(engine, L"binkw32.dll"), "fake bink" },
		{ rep::join(engine, L"watchmen_menu.addon32"), "fake add-on bytes" },
		{ rep::join(engine, L"other_mod.addon32"), "another add-on" },
		{ rep::join(engine, L"watchmen_menu.log"), log },
		{ rep::join(engine, L"watchmen_menu.ini"), "format=1\r\n[cheats]\r\ninvuln=1\r\n" },
		{ rep::join(engine, L"ReShade.log"), rs_log },
		{ rep::join(engine, L"ReShade.ini"), "[GENERAL]\r\nPresetPath=.\\My Preset \u00e9.ini\r\n" },
		{ rep::join(engine, L"My Preset \u00e9.ini"), "Techniques=\r\n" },
		{ rep::join(engine, L"KapowMultiDEDRM.exe.1111.dmp"), std::string(5000, 'd') },
		{ rep::join(engine, L"notes.txt"), "not copied, listed only" },
		{ rep::join(data, L"manifest.txt"), "block_h_sha256=...\r\n" },
		{ rep::join(data, L"bordello_d3.block_h_z"), std::string(40000, 'h') },
		{ rep::join(data, L"bordello_d3.block_s_z"), std::string(70000, 's') },
		{ rep::join(prof, L"PROGRESS.kpw"), std::string("\x05\0\0\0KPWF", 9) + "progress" },
		{ rep::join(prof, L"SETTINGS.kpw"), std::string("\x05\0\0\0KPWF", 9) + "settings" },
		{ rep::join(game, L"Data\\game.naz"), "the big archive (fake)" },
	};
	// ReShadePreset.ini of the old name exists too? no: the default preset is missing (only the named one exists)
	bool made = true;
	for (const F &f : files)
		made &= wfile(f.p, f.d);
	// a 201 MB crash dump (sparse: only its size matters)
	{
		HANDLE h = CreateFileW(lp(rep::join(engine, L"KapowMultiDEDRM.exe.2222.dmp")).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
		LARGE_INTEGER to;
		to.QuadPart = 201ll * 1024 * 1024;
		made &= h != INVALID_HANDLE_VALUE && SetFilePointerEx(h, to, nullptr, FILE_BEGIN) && SetEndOfFile(h);
		if (h != INVALID_HANDLE_VALUE)
			CloseHandle(h);
	}
	CHECK(made, "fake layout written under %s", rep::u8(game).c_str());

	// ReShade.log held as ReShade holds it (GENERIC_WRITE, share READ only = no write sharing); ReShade.ini held with share 0
	HANDLE held_log = CreateFileW(lp(rep::join(engine, L"ReShade.log")).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	HANDLE held_ini = CreateFileW(lp(rep::join(engine, L"ReShade.ini")).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	CHECK(held_log != INVALID_HANDLE_VALUE && held_ini != INVALID_HANDLE_VALUE, "ReShade.log held open for writing without write sharing; ReShade.ini held with share 0");
	{
		HANDLE probe = CreateFileW(lp(rep::join(engine, L"ReShade.ini")).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, 0, nullptr);
		CHECK(probe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION, "(sanity) the share-0 holder really blocks a shared read here");
		if (probe != INVALID_HANDLE_VALUE)
			CloseHandle(probe);
	}

	std::map<std::wstring, Snap> before;
	snap(game, L"", rep::kReportsDirName, before);

	rep::Input in;
	in.addon_path = rep::join(engine, L"watchmen_menu.addon32");
	in.exe_path = rep::join(engine, L"KapowMultiDEDRM.exe");
	in.version = "0.2.0-preview3";
	in.build_check = "passed: test build";
	in.state = "Game mode: 1 (Rorschach (single player)); level: 9 (Bordello); last checkpoint: 920\r\nOptions on (boxes ticked, sliders not at default): cheats.invuln=1\r\n";
	in.fixed_time = true;
	in.when.wYear = 2026, in.when.wMonth = 10, in.when.wDay = 9, in.when.wHour = 21, in.when.wMinute = 5, in.when.wSecond = 7;
	const std::string sha_h = sha_of(std::string(40000, 'h'));
	in.cached.push_back({ rep::join(data, L"bordello_d3.block_h_z"), 40000, "c0ffee" + sha_h.substr(6), "from this session's Verify Dominatrix_3 files" });
	in.cached.push_back({ rep::join(data, L"bordello_d3.block_s_z"), 12345, "dead" + sha_h.substr(4), "stale" }); // wrong size: not used
	rep::Progress pr;
	pr.lock = &lock;
	rep::Result r;
	const bool ok = rep::make(in, pr, r);
	const std::wstring reports = rep::join(engine, rep::kReportsDirName);
	const std::wstring folder = rep::join(reports, L"20261009_210507");
	CHECK(ok && r.folder_ok && r.report_ok && r.folder == folder, "report folder %s made, REPORT.txt written", r.folder8.c_str());
	CHECK(r.summary.compare(0, 28, "Report saved with problems: ") == 0, "summary: %s", r.summary.c_str());
	CHECK(r.failed == 1 && r.missing == 1 && r.skipped == 1 && r.copied == 7,
		"counts: 7 copied, 1 missing (ReShadePreset.ini), 1 skipped (201 MB dump), 1 failed (ReShade.ini held with share 0) [%d %d %d %d]",
		r.copied, r.missing, r.skipped, r.failed);
	auto copy_is = [&](const wchar_t *name, const std::wstring &src) { return exists(rep::join(folder, name)) && rfile(rep::join(folder, name)) == rfile(src); };
	CHECK(copy_is(L"watchmen_menu.log", rep::join(engine, L"watchmen_menu.log")) && copy_is(L"watchmen_menu.ini", rep::join(engine, L"watchmen_menu.ini")),
		"watchmen_menu.log and watchmen_menu.ini copied byte for byte");
	CHECK(copy_is(L"ReShade.log", rep::join(engine, L"ReShade.log")), "ReShade.log copied although ReShade holds it open for writing without write sharing");
	CHECK(!exists(rep::join(folder, L"ReShade.ini")) && has(rfile(rep::join(folder, L"REPORT.txt")), "FAILED   ReShade.ini (ReShade's settings): could not be read: in use by another program"),
		"ReShade.ini held with share 0: not copied, listed as FAILED with the reason, the rest went on");
	CHECK(copy_is(L"watchmen_menu_data_manifest.txt", rep::join(data, L"manifest.txt")) && copy_is(L"Profile1_PROGRESS.kpw", rep::join(prof, L"PROGRESS.kpw")) &&
		copy_is(L"Profile1_SETTINGS.kpw", rep::join(prof, L"SETTINGS.kpw")), "manifest, PROGRESS.kpw and SETTINGS.kpw copied");
	CHECK(copy_is(L"KapowMultiDEDRM.exe.1111.dmp", rep::join(engine, L"KapowMultiDEDRM.exe.1111.dmp")) && !exists(rep::join(folder, L"KapowMultiDEDRM.exe.2222.dmp")),
		"the small crash dump copied, the 201 MB one not");
	CHECK(!exists(rep::join(folder, L"KapowMultiDEDRM.exe")) && !exists(rep::join(folder, L"game.naz")) && !exists(rep::join(folder, L"bordello_d3.block_h_z")) &&
		!exists(rep::join(folder, L"notes.txt")), "the exe, game.naz, the block files and other files are not copied");
	const std::string t = rfile(rep::join(folder, L"REPORT.txt"));
	CHECK(has(t, "Add-on:         Watchmen Menu 0.2.0-preview3") && has(t, "  sha256:       " + sha_of("fake add-on bytes")),
		"REPORT.txt: add-on version and sha256");
	CHECK(has(t, "Game exe:       " + rep::u8(rep::join(engine, L"KapowMultiDEDRM.exe"))) && has(t, "  sha256:       " + sha_of(exe_bytes)) &&
		has(t, "  build check:  passed: test build"), "REPORT.txt: exe path (non-ASCII, UTF-8), sha256, build check");
	CHECK(has(t, "ReShade:        version 6.8.0.2135") && has(t, "ReShade.log line 1: 2026-10-09 19:59:00:000 [12345] | INFO  | Initializing crosire's ReShade"),
		"REPORT.txt: ReShade version from the first line of ReShade.log");
	CHECK(has(t, "Game mode: 1 (Rorschach (single player)); level: 9 (Bordello); last checkpoint: 920") && has(t, "cheats.invuln=1"),
		"REPORT.txt: the game-side snapshot as handed in");
	CHECK(has(t, "d3d9.dll") && has(t, sha_of("fake reshade dll")) && has(t, sha_of("fake bink")) && has(t, sha_of("another add-on")),
		"REPORT.txt: every *.dll / *.addon32 hashed");
	CHECK(has(t, "watchmen_menu_data\\manifest.txt") && has(t, sha_of("block_h_sha256=...\r\n")) &&
		has(t, "c0ffee" + sha_h.substr(6) + " (from this session's Verify Dominatrix_3 files)") && has(t, sha_of(std::string(70000, 's'))) && !has(t, "(stale)"),
		"REPORT.txt: watchmen_menu_data hashed; block_h_z from the cache (same size), block_s_z computed (cached size differs)");
	CHECK(has(t, "notes.txt") && !has(t, sha_of("not copied, listed only")) && has(t, "KapowMultiDEDRM.exe.2222.dmp") && has(t, "   210763776  ") &&
		has(t, "ShaderCache") && has(t, "<folder>"), "REPORT.txt: other files listed with size / time, no sha256; folders by name");
	{
		bool last20 = !has(t, "problem number 05") && has(t, "problem number 06") && has(t, "problem number 25") && has(t, "== The last 20 WARN / ERROR lines");
		CHECK(last20 && !has(t, "| INFO  | fine 25"), "REPORT.txt: exactly the last 20 WARN / ERROR lines of watchmen_menu.log");
	}
	CHECK(has(t, "missing  ReShadePreset.ini (ReShade's default preset): not present") &&
		has(t, "skipped  KapowMultiDEDRM.exe.2222.dmp (crash dump): not copied: 210763776 bytes (201 MB) is over the limit of 209715200 bytes (200 MB)") &&
		has(t, "copied   ReShade.log (ReShade's log, ") && has(t, "copied   KapowMultiDEDRM.exe.1111.dmp (crash dump, 5000 bytes)"),
		"REPORT.txt: what was copied, missing, skipped, with reasons");
	{
		std::map<std::wstring, Snap> after;
		snap(game, L"", rep::kReportsDirName, after);
		std::string why;
		CHECK(same_snap(before, after, why), "nothing outside the report folder changed: every source byte-identical with the same time, no new file (%s)", why.c_str());
		std::map<std::wstring, Snap> inrep;
		snap(reports, L"", L"", inrep);
		CHECK(inrep.size() == 9, "the reports folder holds only the new folder with 7 copies + REPORT.txt (%u entries)", (unsigned)inrep.size());
	}
	{
		char p[240];
		rep::prog_get(pr, p, sizeof(p));
		CHECK(!strcmp(p, "done"), "progress text ends with 'done' (%s)", p);
	}

	printf("== same second again (ReShade.ini released): unique suffix, the preset ReShade.ini names\n");
	CloseHandle(held_ini);
	CloseHandle(held_log);
	before.clear(); // closing our own write handles may touch the files' times (Wine): new baseline, not the report's doing
	snap(game, L"", rep::kReportsDirName, before);
	rep::Result r2;
	rep::make(in, pr, r2);
	CHECK(r2.report_ok && r2.folder == folder + L"_2" && exists(rep::join(folder, L"REPORT.txt")) && !exists(rep::join(folder, L"ReShade.ini")),
		"second report in %s; the first one untouched", r2.folder8.c_str());
	CHECK(r2.failed == 0 && rfile(rep::join(r2.folder, L"ReShade.ini")) == rfile(rep::join(engine, L"ReShade.ini")) &&
		rfile(rep::join(r2.folder, L"preset_My Preset \u00e9.ini")) == "Techniques=\r\n" &&
		has(rfile(rep::join(r2.folder, L"REPORT.txt")), "copied   preset_My Preset \xc3\xa9.ini (the preset named in ReShade.ini"),
		"ReShade.ini copied now, and the preset it names (PresetPath=, non-ASCII name)");

	printf("== every source missing\n");
	{
		const std::wstring bare = rep::join(work, L"bare\\Data\\Engine");
		mkdirs(bare);
		wfile(rep::join(bare, L"watchmen_menu.addon32"), "a");
		rep::Input b = in;
		b.addon_path = rep::join(bare, L"watchmen_menu.addon32");
		b.exe_path = rep::join(bare, L"KapowMultiDEDRM.exe");
		b.cached.clear();
		rep::Result rb;
		const bool okb = rep::make(b, pr, rb);
		const std::string tb = rfile(rep::join(rb.folder, L"REPORT.txt"));
		CHECK(okb && rb.report_ok && rb.copied == 0 && rb.failed == 0 && rb.missing == 8 && has(tb, "no crash dumps") && has(tb, "ReShade:        ReShade.log not found") &&
			has(tb, "Game exe:       " + rep::u8(b.exe_path) + ", not found") && has(tb, "(watchmen_menu.log could not be read: not found"),
			"nothing to copy: REPORT.txt still written, 8 missing, no crash (%s)", rb.summary.c_str());
	}

	printf("== a path over 300 characters\n");
	{
		std::wstring deep = rep::join(work, L"long");
		for (int i = 0; i < 9; ++i)
			deep = rep::join(deep, L"a_rather_long_folder_name_" + std::to_wstring(i) + L"_\u00e9\u00e8");
		const std::wstring eng = rep::join(deep, L"Data\\Engine");
		mkdirs(eng);
		bool okw = wfile(rep::join(eng, L"watchmen_menu.addon32"), "deep add-on") && wfile(rep::join(eng, L"watchmen_menu.log"), log) &&
			wfile(rep::join(eng, L"KapowMultiDEDRM.exe"), "deep exe") && wfile(rep::join(eng, L"KapowMultiDEDRM.exe.7.dmp"), "dump");
		rep::Input d = in;
		d.addon_path = rep::join(eng, L"watchmen_menu.addon32");
		d.exe_path = rep::join(eng, L"KapowMultiDEDRM.exe");
		d.cached.clear();
		rep::Result rd;
		const bool okd = rep::make(d, pr, rd);
		const std::string td = rfile(rep::join(rd.folder, L"REPORT.txt"));
		CHECK(okw && eng.size() > 300 && okd && rd.report_ok && rd.copied == 2 && rfile(rep::join(rd.folder, L"watchmen_menu.log")) == log &&
			has(td, sha_of("deep exe")) && has(td, sha_of("deep add-on")), "%u-character folder: report made, log and dump copied, sha256 computed",
			(unsigned)rd.folder.size());
	}

	printf("== the reports folder name is taken by a file; the folder cannot be created; cancel\n");
	{
		const std::wstring e2 = rep::join(work, L"blocked\\Data\\Engine");
		mkdirs(e2);
		wfile(rep::join(e2, L"watchmen_menu.addon32"), "a");
		wfile(rep::join(e2, rep::kReportsDirName), "I am a file");
		rep::Input b = in;
		b.addon_path = rep::join(e2, L"watchmen_menu.addon32");
		b.exe_path = rep::join(e2, L"KapowMultiDEDRM.exe");
		rep::Result rb;
		const bool okb = rep::make(b, pr, rb);
		CHECK(!okb && !rb.folder_ok && has(rb.summary, "Report failed: ") && has(rb.summary, "a file with that name is in the way") &&
			rfile(rep::join(e2, rep::kReportsDirName)) == "I am a file", "a file named watchmen_menu_reports: refused, the file untouched (%s)", rb.summary.c_str());
		rep::g_fault_mkdir = true;
		rep::Result rc;
		const bool okc = rep::make(in, pr, rc);
		rep::g_fault_mkdir = false;
		CHECK(!okc && has(rc.summary, "access denied") && subdirs(reports).size() == 2, "access denied on the folder: 'Report failed', nothing written (%s)", rc.summary.c_str());
		pr.cancel = 1;
		rep::Result rx;
		rep::make(in, pr, rx);
		pr.cancel = 0;
		const std::string tx = rfile(rep::join(rx.folder, L"REPORT.txt"));
		CHECK(rx.was_cancelled && rx.copied == 0 && has(tx, "CANCELLED: the add-on was unloading") && has(rx.summary, "; cancelled"),
			"cancelled (add-on unloading): stops, says so in REPORT.txt");
	}

	printf("== disk full (fault injection)\n");
	{
		rep::Input b = in;
		rep::g_fault_disk_budget = (long long)log.size() + 10; // the log fits, the ini starts, the rest does not
		rep::Result rf;
		const bool okf = rep::make(b, pr, rf);
		rep::g_fault_disk_budget = -1;
		const std::wstring f = rf.folder;
		CHECK(okf && rf.folder_ok && rf.disk_full && !rf.report_ok && rf.copied == 1 && rf.failed == 1 && rf.skipped == 9 &&
			exists(rep::join(f, L"watchmen_menu.log")) && !exists(rep::join(f, L"watchmen_menu.ini")),
			"disk full: the log copied, the next copy failed and its incomplete file removed, the rest not tried; REPORT.txt incomplete (%s)", rf.summary.c_str());
		CHECK(has(rf.summary, "Report saved with problems") && has(rf.summary, "REPORT.txt could not be written: the disk is full") && has(rf.summary, "the disk is full"),
			"the summary says so");
		std::map<std::wstring, Snap> after;
		snap(game, L"", rep::kReportsDirName, after);
		std::string why;
		CHECK(same_snap(before, after, why), "after all runs: still nothing changed outside the reports folder (%s)", why.c_str());
	}

	printf("== a log bigger than the copy limit: only its end\n");
	{
		rep::Input b = in;
		b.max_copy = 1000;
		rep::Result rt;
		rep::make(b, pr, rt);
		const std::string c = rfile(rep::join(rt.folder, L"watchmen_menu.log"));
		const std::string tt = rfile(rep::join(rt.folder, L"REPORT.txt"));
		CHECK(c.size() == 1000 && c == log.substr(log.size() - 1000) && has(tt, "copied only the last 1000 bytes of ") && rt.partial == 1 &&
			exists(rep::join(rt.folder, L"Profile1_PROGRESS.kpw")), "watchmen_menu.log: the last 1000 bytes copied and noted; small files as usual");
		CHECK(exists(rep::join(rt.folder, L"KapowMultiDEDRM.exe.1111.dmp")), "crash dumps keep their own 200 MB limit (5000 bytes copied)");
	}

	printf("== review fix: free-space reserve (fault injection)\n");
	{
		rep::Input b = in;
		rep::g_fault_free = 1536ll << 20; // 1.5 GB free
		rep::g_fault_total = 100ll << 30; // of 100 GB: dumps need 10% = 10 GB, capped at 5 GB
		rep::Result ra;
		rep::make(b, pr, ra);
		const std::string ta = rfile(rep::join(ra.folder, L"REPORT.txt"));
		CHECK(ra.report_ok && !exists(rep::join(ra.folder, L"KapowMultiDEDRM.exe.1111.dmp")) && exists(rep::join(ra.folder, L"watchmen_menu.log")) &&
			exists(rep::join(ra.folder, L"Profile1_PROGRESS.kpw")) &&
			has(ta, "skipped  KapowMultiDEDRM.exe.1111.dmp (crash dump, 5000 bytes): not copied, only 1.5 GB free on the report folder's drive; the report keeps 5.0 GB free for crash dumps (10% of the drive, 1 to 5 GB) so the game can still save") &&
			has(ta, "Free space:     1.5 GB free of 100.0 GB on the report folder's drive (at the start)"),
			"1.5 GB free of 100 GB: the 5000-byte dump skipped (reserve 5 GB, the cap), the small files copied, REPORT.txt says why and how much was free");
		rep::g_fault_total = 8ll << 30; // of 8 GB: 10% = 0.8 GB -> the 1 GB floor
		rep::Result rb2;
		rep::make(b, pr, rb2);
		CHECK(exists(rep::join(rb2.folder, L"KapowMultiDEDRM.exe.1111.dmp")), "1.5 GB free of 8 GB: reserve 1 GB (the floor): the dump copied");
		rep::g_fault_free = 200ll << 20; // 200 MB: under the 256 MB kept for everything
		rep::Result rc2;
		rep::make(b, pr, rc2);
		const std::string tc = rfile(rep::join(rc2.folder, L"REPORT.txt"));
		CHECK(rc2.report_ok && rc2.copied == 0 && !exists(rep::join(rc2.folder, L"watchmen_menu.log")) &&
			has(tc, "skipped  watchmen_menu.log (the add-on's log, ") && has(tc, "only 200 MB free on the report folder's drive; the report keeps 256 MB free so the game can still save"),
			"200 MB free: nothing copied (256 MB kept free), REPORT.txt still written and says why");
		rep::g_fault_free = -2; // the call fails
		rep::Result rd2;
		rep::make(b, pr, rd2);
		const std::string td2 = rfile(rep::join(rd2.folder, L"REPORT.txt"));
		CHECK(!exists(rep::join(rd2.folder, L"KapowMultiDEDRM.exe.1111.dmp")) && exists(rep::join(rd2.folder, L"watchmen_menu.log")) &&
			has(td2, "not copied, the free space of the report folder's drive could not be read") && has(td2, "Free space:     could not be read"),
			"free space unknown: dumps not copied, the small files copied");
		rep::g_fault_free = 500ll << 30;
		rep::g_fault_total = 1000ll << 30;
	}

	printf("== review fix: only the newest 2 crash dumps (by write time); disk full during a dump / REPORT.txt\n");
	{
		const std::wstring e3 = rep::join(work, L"dumps\\Data\\Engine");
		mkdirs(e3);
		bool okw = wfile(rep::join(e3, L"watchmen_menu.addon32"), "a") && wfile(rep::join(e3, L"watchmen_menu.log"), "short log\r\n") &&
			wfile(rep::join(e3, L"KapowMultiDEDRM.exe"), "exe");
		struct D { const wchar_t *n; size_t sz; char c; int age_days; };
		const D ds[] = { { L"KapowMultiDEDRM.exe.10.dmp", 5000, 'x', 30 }, { L"KapowMultiDEDRM.exe.20.dmp", 30000, 'n', 0 },
			{ L"KapowMultiDEDRM.exe.30.dmp", 10000, 'o', 20 }, { L"KapowMultiDEDRM.exe.40.dmp", 20000, 'm', 1 } };
		FILETIME now;
		GetSystemTimeAsFileTime(&now);
		for (const D &d : ds)
		{
			okw &= wfile(rep::join(e3, d.n), std::string(d.sz, d.c));
			ULARGE_INTEGER u;
			u.LowPart = now.dwLowDateTime, u.HighPart = now.dwHighDateTime;
			u.QuadPart -= (ULONGLONG)d.age_days * 864000000000ull;
			FILETIME ft = { u.LowPart, u.HighPart };
			HANDLE h = CreateFileW(lp(rep::join(e3, d.n)).c_str(), FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, 0, nullptr);
			okw &= h != INVALID_HANDLE_VALUE && SetFileTime(h, nullptr, nullptr, &ft);
			if (h != INVALID_HANDLE_VALUE)
				CloseHandle(h);
		}
		rep::Input b = in;
		b.addon_path = rep::join(e3, L"watchmen_menu.addon32");
		b.exe_path = rep::join(e3, L"KapowMultiDEDRM.exe");
		b.cached.clear();
		rep::Result ra;
		rep::make(b, pr, ra);
		const std::string ta = rfile(rep::join(ra.folder, L"REPORT.txt"));
		const size_t p20 = ta.find("copied   KapowMultiDEDRM.exe.20.dmp"), p40 = ta.find("copied   KapowMultiDEDRM.exe.40.dmp");
		CHECK(okw && rfile(rep::join(ra.folder, L"KapowMultiDEDRM.exe.20.dmp")) == std::string(30000, 'n') &&
			rfile(rep::join(ra.folder, L"KapowMultiDEDRM.exe.40.dmp")) == std::string(20000, 'm') && p20 != std::string::npos && p40 != std::string::npos && p20 < p40 &&
			!exists(rep::join(ra.folder, L"KapowMultiDEDRM.exe.30.dmp")) && !exists(rep::join(ra.folder, L"KapowMultiDEDRM.exe.10.dmp")),
			"4 dumps: the newest 2 by write time copied (newest first; not the smallest), the 2 older ones not");
		CHECK(has(ta, "listed   KapowMultiDEDRM.exe.30.dmp (older crash dump, 10000 bytes, written ") && has(ta, "listed   KapowMultiDEDRM.exe.10.dmp (older crash dump, 5000 bytes") &&
			has(ta, "not copied, only the newest 2 are; send it only if asked") && ra.skipped == 2 && ra.copied == 3,
			"the older dumps listed with size and time (counted as skipped) [copied %d skipped %d]", ra.copied, ra.skipped);
		// disk full in the second dump: the first dump copy goes too
		const long long small = (long long)rfile(rep::join(e3, L"watchmen_menu.log")).size();
		rep::g_fault_disk_budget = small + 30000 + 100;
		rep::Result rf;
		rep::make(b, pr, rf);
		const std::string tf = rfile(rep::join(rf.folder, L"REPORT.txt"));
		CHECK(rf.disk_full && rf.report_ok && !exists(rep::join(rf.folder, L"KapowMultiDEDRM.exe.20.dmp")) && !exists(rep::join(rf.folder, L"KapowMultiDEDRM.exe.40.dmp")) &&
			exists(rep::join(rf.folder, L"watchmen_menu.log")) && has(tf, "removed  KapowMultiDEDRM.exe.20.dmp (crash dump): copied, then removed again because the disk became full") &&
			has(tf, "FAILED   KapowMultiDEDRM.exe.40.dmp (crash dump): writing the copy failed: the disk is full") && rf.copied == 1,
			"disk full in the 2nd dump: its incomplete copy and the 1st dump copy removed, the log kept, REPORT.txt fits again (%s)", rf.summary.c_str());
		// disk full only in REPORT.txt: the dump copies are removed and REPORT.txt is written again
		rep::g_fault_disk_budget = small + 30000 + 20000 + 50;
		rep::Result rr;
		rep::make(b, pr, rr);
		rep::g_fault_disk_budget = -1;
		const std::string tr = rfile(rep::join(rr.folder, L"REPORT.txt"));
		CHECK(rr.report_ok && rr.disk_full && !exists(rep::join(rr.folder, L"KapowMultiDEDRM.exe.20.dmp")) && !exists(rep::join(rr.folder, L"KapowMultiDEDRM.exe.40.dmp")) &&
			has(tr, "removed  KapowMultiDEDRM.exe.40.dmp (crash dump): copied, then removed again") && has(tr, "Privacy: this file and the copies hold full paths") &&
			has(rr.summary, "Report saved with problems") && has(rr.summary, "the disk is full"),
			"disk full while writing REPORT.txt: the dump copies removed, REPORT.txt written again in full (%s)", rr.summary.c_str());
	}

	printf("== review fix: a source that changes while it is copied\n");
	{
		static std::wstring s_grow, s_rewrite;
		static int s_grow_calls = 0, s_rewrite_calls = 0;
		s_grow = rep::join(prof, L"PROGRESS.kpw");
		s_rewrite = rep::join(prof, L"SETTINGS.kpw");
		const std::string prog0 = rfile(s_grow), set0 = rfile(s_rewrite);
		rep::g_fault_on_read = [](const std::wstring &src) {
			if (rep::ieq(src, s_grow) && s_grow_calls++ == 0)
			{
				// the first try: the file grows (another writer appends)
				HANDLE h = CreateFileW(lp(src).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
				DWORD w = 0;
				if (h != INVALID_HANDLE_VALUE) { WriteFile(h, "+more", 5, &w, nullptr); CloseHandle(h); }
			}
			if (rep::ieq(src, s_rewrite))
			{
				// every try: rewritten in place with CREATE_ALWAYS and the same size (as the game saves), a little later
				++s_rewrite_calls;
				Sleep(20);
				HANDLE h = CreateFileW(lp(src).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
				DWORD w = 0;
				const std::string d = std::string("\x05\0\0\0KPWF", 9) + (s_rewrite_calls % 2 ? "SETTINGS" : "settings");
				if (h != INVALID_HANDLE_VALUE) { WriteFile(h, d.data(), (DWORD)d.size(), &w, nullptr); CloseHandle(h); }
			}
		};
		rep::Result rc;
		rep::make(in, pr, rc);
		rep::g_fault_on_read = nullptr;
		const std::string tc = rfile(rep::join(rc.folder, L"REPORT.txt"));
		CHECK(rfile(rep::join(rc.folder, L"Profile1_PROGRESS.kpw")) == rfile(s_grow) && has(tc, "copied   Profile1_PROGRESS.kpw") &&
			has(tc, "it changed while it was copied and was copied again (2 tries)") && s_grow_calls == 2,
			"PROGRESS.kpw grew during the first try: copied again, the copy is the new file, noted (%d reads)", s_grow_calls);
		CHECK(exists(rep::join(rc.folder, L"Profile1_SETTINGS.kpw")) && s_rewrite_calls == 3 &&
			has(tc, "copied   Profile1_SETTINGS.kpw (the profile (settings), 17 bytes) from ") &&
			has(tc, "NOTE: the file changed while it was copied (3 tries; another program, probably the game, was writing it): this copy may be incomplete"),
			"SETTINGS.kpw rewritten (same size) during every try: seen by the write time, kept after 3 tries with a NOTE (%d reads)", s_rewrite_calls);
		wfile(s_grow, prog0);
		wfile(s_rewrite, set0);
	}

	printf("== review fix: files read on the game thread (Input::pre); PresetPath outside the game folder\n");
	{
		rep::Input b = in;
		const std::wstring pp = rep::join(prof, L"PROGRESS.kpw");
		b.pre.push_back(rep::pre_read(pp, L"Profile1_PROGRESS.kpw", "read on the game thread while the game was not saving or loading the profile"));
		b.pre.push_back(rep::pre_read(rep::join(prof, L"NOPE.kpw"), L"Profile1_SETTINGS.kpw", "read on the game thread"));
		b.pre.push_back(rep::pre_read(rep::join(engine, L"watchmen_menu.ini"), L"watchmen_menu.ini", "read on the game thread (the add-on writes it only there)"));
		CHECK(b.pre[0].done && b.pre[0].present && b.pre[0].data == rfile(pp) && b.pre[1].done && !b.pre[1].present && !b.pre[1].err,
			"pre_read: a file read whole; a missing one is 'done, not present'");
		// hold PROGRESS.kpw and watchmen_menu.ini with share 0: a worker that opened them would fail
		HANDLE h1 = CreateFileW(lp(pp).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		HANDLE h2 = CreateFileW(lp(rep::join(engine, L"watchmen_menu.ini")).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		// ReShade.ini names a preset outside the game folder
		const std::wstring outside = rep::join(work, L"elsewhere");
		mkdirs(outside);
		wfile(rep::join(outside, L"Other.ini"), "Techniques=Outside\r\n");
		const std::string rs0 = rfile(rep::join(engine, L"ReShade.ini"));
		wfile(rep::join(engine, L"ReShade.ini"), "[GENERAL]\r\nPresetPath=" + rep::u8(rep::join(outside, L"Other.ini")) + "\r\n");
		rep::Result rp;
		rep::make(b, pr, rp);
		CloseHandle(h1);
		CloseHandle(h2);
		const std::string tp = rfile(rep::join(rp.folder, L"REPORT.txt"));
		CHECK(h1 != INVALID_HANDLE_VALUE && rfile(rep::join(rp.folder, L"Profile1_PROGRESS.kpw")) == b.pre[0].data &&
			rfile(rep::join(rp.folder, L"watchmen_menu.ini")) == rfile(rep::join(engine, L"watchmen_menu.ini")) &&
			has(tp, "copied   Profile1_PROGRESS.kpw (the profile (progress), 17 bytes) from ") &&
			has(tp, "; read on the game thread while the game was not saving or loading the profile") && has(tp, "missing  Profile1_SETTINGS.kpw") &&
			rp.failed == 0, "the bytes read on the game thread are written; the worker never opened the sources (held with share 0 here, no FAILED)");
		{
			FILETIME a = {}, c = {};
			const rep::Stat sa = rep::stat(rep::join(rp.folder, L"Profile1_PROGRESS.kpw"));
			a = sa.mtime, c = b.pre[0].mtime;
			CHECK(CompareFileTime(&a, &c) == 0, "the copy keeps the write time read on the game thread");
		}
		CHECK(!exists(rep::join(rp.folder, L"preset_Other.ini")) && has(tp, "skipped  preset_Other.ini (the preset named in ReShade.ini): not copied, it is outside the game folder (") &&
			has(tp, "Privacy: this file and the copies hold full paths (they may include your Windows user name); a crash dump holds a copy of the"),
			"PresetPath= outside the game folder: named, not copied; REPORT.txt ends with the privacy note");
		wfile(rep::join(engine, L"ReShade.ini"), rs0);
	}

	printf("RESULT report_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
