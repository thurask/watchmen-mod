// profile_test.cpp - offline tests of the profile code (kpw parser / writer, backup, atomic replace). Runs under Wine. Uses the
// add-on's own src/kpw.h and src/profile_fs.h (fault injection on) on the synthetic PROGRESS.kpw / SETTINGS.kpw written by
// test_host/gen_fixtures.py, in a temp folder; never a real profile.
// usage: profile_test.exe <fixtures dir> <work dir>
#define PFS_FAULTS 1
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "../src/kpw.h"
#include "../src/profile_fs.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { printf("  ok   : "); ++g_ok; } else { printf("  FAIL : "); ++g_fail; } printf(__VA_ARGS__); printf("\n"); } while (0)

static std::vector<uint8_t> rf(const std::string &p)
{
	std::vector<uint8_t> d;
	FILE *f = fopen(p.c_str(), "rb");
	if (!f) return d;
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	d.resize((size_t)n);
	if (fread(d.data(), 1, (size_t)n, f) != (size_t)n) d.clear();
	fclose(f);
	return d;
}
static bool wf(const std::string &p, const std::vector<uint8_t> &d)
{
	FILE *f = fopen(p.c_str(), "wb");
	if (!f) return false;
	const bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
	fclose(f);
	return ok;
}
static std::string sha(const std::vector<uint8_t> &d) { char h[65]; pfs::sha_hex(d.data(), d.size(), h); return h; }
static std::wstring W(const std::string &s) { wchar_t b[MAX_PATH * 2]; pfs::u2w(s.c_str(), b, MAX_PATH * 2); return b; }
static bool exists(const std::string &p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static void put32(std::vector<uint8_t> &d, size_t off, uint32_t v) { memcpy(&d[off], &v, 4); }
static uint32_t get32(const std::vector<uint8_t> &d, size_t off) { uint32_t v; memcpy(&v, &d[off], 4); return v; }
static void rmtree(const std::string &dir)
{
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
			const std::string p = dir + "\\" + fd.cFileName;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rmtree(p); else DeleteFileA(p.c_str());
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryA(dir.c_str());
}
static int count_dirs(const std::string &dir, const char *contains = "")
{
	int n = 0;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return 0;
	do
		if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && strcmp(fd.cFileName, ".") && strcmp(fd.cFileName, "..") && strstr(fd.cFileName, contains)) ++n;
	while (FindNextFileA(h, &fd));
	FindClose(h);
	return n;
}

static const char *kOrigSha = "a13c612073945a3f4d4c8b61676be91fb4a353097e8bb2f266d89a48f458c496";
static const char *kSetSha = "8d0097cff08f2537b57fa558dfe041bd4463864cd8bf413f74e1b95d63c1f550";
static const char *kEditSha = "0c06a414039ac3e20b5b9e050f534a987f7d99826513504209835a33f7f906dc";

static bool parse_prog(const std::vector<uint8_t> &d, kpw::File &f, kpw::Progress &g, char *why)
{
	return kpw::parse(d.data(), d.size(), kpw::kLpsId, f, why, 200) && kpw::decode_progress(f, g, why, 200);
}
// encode a model on top of the original file, parse it back; returns the bytes
static std::vector<uint8_t> enc(const kpw::File &base, const kpw::Progress &g)
{
	kpw::File f = base;
	char why[200];
	if (!kpw::encode_progress(f, g, why, sizeof(why))) return {};
	return kpw::write(f);
}

int main(int argc, char **argv)
{
	if (argc < 3) { printf("usage: profile_test <fixtures dir> <work dir>\n"); return 2; }
	const std::string fx = argv[1], work = argv[2];
	char why[400];
	const std::vector<uint8_t> prog = rf(fx + "\\PROGRESS.kpw"), sets = rf(fx + "\\SETTINGS.kpw"), edited_py = rf(fx + "\\PROGRESS_edited_py.kpw");
	printf("== profile: fixtures (synthetic profile files from test_host/gen_fixtures.py) and their sha256\n");
	CHECK(prog.size() == 1055 && sha(prog) == kOrigSha, "PROGRESS.kpw fixture: 1055 B, sha256 a13c6120..");
	CHECK(sets.size() == 4025 && sha(sets) == kSetSha, "SETTINGS.kpw fixture: 4025 B, sha256 8d0097cf..");
	CHECK(edited_py.size() == 1027 && sha(edited_py) == kEditSha, "PROGRESS_edited_py.kpw (the reference edit encoded by gen_fixtures.py): 1027 B, sha256 0c06a414..");
	if (prog.empty() || sets.empty() || edited_py.empty()) return 2;

	printf("== kpw: hashes (name_hash, read from code FUN_00423CE8)\n");
	{
		bool ok = true;
		for (const kpw::Prop &p : kpw::kProgressProps) ok = ok && kpw::name_hash(p.name) == p.key;
		for (const kpw::Prop &p : kpw::kSettingsProps) ok = ok && kpw::name_hash(p.name) == p.key;
		CHECK(ok, "the 10 + 22 property key hashes equal name_hash(member name)");
		CHECK(kpw::name_hash("truth") == kpw::kTruth && kpw::name_hash("integer") == kpw::kInteger && kpw::name_hash("number") == kpw::kNumber &&
			kpw::name_hash("string") == kpw::kString && kpw::name_hash("list(integer)") == kpw::kListInt &&
			kpw::name_hash("list(list(integer))") == kpw::kListListInt && kpw::name_hash("list(list(truth))") == kpw::kListListTruth &&
			kpw::name_hash("list(list(list(list(integer))))") == kpw::kList4Int, "type hashes equal name_hash(type name)");
		CHECK(kpw::name_hash("command_save(integer)") == 0xA46B58AC && kpw::name_hash("command_load(integer)") == 0x4A1C335C &&
			kpw::name_hash("command_reapply_settings") == 0x8CB6347C && kpw::name_hash("command_reset_gamestate") == 0xB8839CCB &&
			kpw::name_hash("command_restart_game") == 0xFA814057 && kpw::name_hash("restore_checkpoint") == 0x8EA8828E,
			"command hashes: command_save(integer) A46B58AC, command_load(integer) 4A1C335C, reapply 8CB6347C, reset B8839CCB, restart FA814057; cross-check restore_checkpoint 8EA8828E");
	}

	printf("== kpw: byte-identical round trip of the fixture files\n");
	kpw::File pf, sf;
	kpw::Progress g0;
	CHECK(kpw::parse(prog.data(), prog.size(), kpw::kLpsId, pf, why, sizeof(why)) && pf.recs.size() == 10 && pf.unknown == 0, "PROGRESS.kpw parses: 10 records, all known (%s)", why);
	CHECK(kpw::write(pf) == prog, "PROGRESS.kpw parse -> write -> identical bytes");
	CHECK(kpw::parse(sets.data(), sets.size(), kpw::kSettingsId, sf, why, sizeof(why)) && sf.recs.size() == 22 && sf.unknown == 0, "SETTINGS.kpw parses: 22 records, all known");
	CHECK(kpw::write(sf) == sets, "SETTINGS.kpw parse -> write -> identical bytes");
	{
		kpw::File x;
		CHECK(!kpw::parse(prog.data(), prog.size(), kpw::kSettingsId, x, why, sizeof(why)) && strstr(why, "entity"), "PROGRESS.kpw read as SETTINGS is refused (entity check): %s", why);
	}
	CHECK(kpw::decode_progress(pf, g0, why, sizeof(why)), "PROGRESS decodes into the value model");
	{
		const std::vector<std::vector<int32_t>> done = { { 7, 8, 9 }, { 7, 8, 9 }, { 7, 8, 9 }, {} };
		CHECK(g0.complete == done && g0.lastcp == std::vector<int32_t>({ 999, 999, 999, 0 }), "values: completed [[7,8,9]x3,[]], last checkpoints [999,999,999,0]");
		CHECK(g0.tutorials == std::vector<std::vector<int32_t>>({ { 2, 51, 52, 53, 55, 56, 58, 60 } }) && g0.counters[0] == 0 && g0.counters[3] == 0 && g0.debugprint == 0,
			"values: tutorials [[2,51,52,53,55,56,58,60]], counters 0, _tdebugprint false");
		bool ab = true;
		for (int s = 0; s < 42; ++s)
			ab = ab && g0.abil[0][0][s] == (s >= 15 && s <= 20) && g0.abil[0][1][s] == (s >= 16 && s <= 21) && !g0.abil[1][0][s] && !g0.abil[1][1][s];
		CHECK(ab, "abilities: Rorschach slots 15..20 and Nite Owl 16..21 unlocked (PICKUP_1..6), co-op player 2 none");
		char sm[300];
		kpw::summary(g0, sm, sizeof(sm));
		CHECK(!strcmp(sm, "done R[7,8,9] N[7,8,9] C1[7,8,9] C2[] | cp 999/999/999/0 | pickups R 6/6 N 6/6 | p2 R 0/6 N 0/6 | tutorials 8"), "summary line: %s", sm);
		CHECK(enc(pf, g0) == prog, "model -> encode -> identical bytes (no edit)");
	}

	printf("== kpw: the reference edit gives the bytes gen_fixtures.py encodes for it\n");
	{
		kpw::Progress g = g0;
		g.complete[3] = { 7 };
		g.lastcp[3] = 801;
		g.abil[0][0][15] = 0;
		g.counters[1] = 12;
		for (auto &v : g.tutorials) v.clear();
		const std::vector<uint8_t> e = enc(pf, g);
		CHECK(e == edited_py && sha(e) == kEditSha, "C++ writer output == PROGRESS_edited_py.kpw (sha256 %s)", sha(e).c_str());
		wf(work + "\\cpp_edited.kpw", e);
		kpw::File f2;
		kpw::Progress g2;
		CHECK(parse_prog(e, f2, g2, why) && kpw::equal(g2, g) && kpw::write(f2) == e, "edited file parses back to exactly the edit model and round-trips");
		char lines[16][160];
		const int n = kpw::describe_changes(g0, g, lines, 16);
		CHECK(n == 5 && !strcmp(lines[0], "Co-op (P1 Nite Owl): mark Nightclub complete") && !strcmp(lines[1], "Co-op (P1 Nite Owl): last checkpoint 0 -> 801") &&
			!strcmp(lines[2], "Rorschach PICKUP_1 (Nightclub): lock") && !strcmp(lines[3], "Tutorials seen: 8 -> 0 (reset)") && !strcmp(lines[4], "Counter counters: 0 -> 12"),
			"change list: %d lines ('%s' / '%s' / '%s' / '%s' / '%s')", n, lines[0], lines[1], lines[2], lines[3], lines[4]);
		CHECK(kpw::first_difference(g0, g) && !strcmp(kpw::first_difference(g0, g), "m_blevelcompletelist") && !kpw::first_difference(g0, g0), "first_difference names the first differing property");
		CHECK(enc(f2, g0) == prog && sha(enc(f2, g0)) == kOrigSha, "undoing the edit gives the original bytes back (sha256 a13c6120..)");
	}

	printf("== kpw: each edit type alone (encode -> parse -> same model -> describe)\n");
	{
		struct Case { const char *what; void (*edit)(kpw::Progress &); const char *line; int delta_bytes; };
		static const Case cases[] = {
			{ "complete: add Streets of Riot for co-op P1 Nite Owl", [](kpw::Progress &g) { g.complete[3].push_back(8); }, "Co-op (P1 Nite Owl): mark Streets of Riot complete", 4 },
			{ "complete: remove Bordello for Rorschach", [](kpw::Progress &g) { g.complete[0] = { 7, 8 }; }, "Rorschach: mark Bordello not complete", -4 },
			{ "last checkpoint: Nite Owl 999 -> 930", [](kpw::Progress &g) { g.lastcp[1] = 930; }, "Nite Owl: last checkpoint 999 -> 930", 0 },
			{ "pickup: lock Nite Owl PICKUP_6", [](kpw::Progress &g) { g.abil[0][1][21] = 0; }, "Nite Owl PICKUP_6 (Bordello): lock", 0 },
			{ "pickup: unlock Rorschach PICKUP_3 for co-op player 2", [](kpw::Progress &g) { g.abil[1][0][17] = 1; }, "Rorschach PICKUP_3 (Streets of Riot), co-op player 2: unlock", 0 },
			{ "tutorials: reset", [](kpw::Progress &g) { for (auto &v : g.tutorials) v.clear(); }, "Tutorials seen: 8 -> 0 (reset)", -32 },
			{ "counter: finishing moves 0 -> 9999999", [](kpw::Progress &g) { g.counters[2] = 9999999; }, "Counter finishers: 0 -> 9999999", 0 },
		};
		for (const Case &c : cases)
		{
			kpw::Progress g = g0;
			c.edit(g);
			const std::vector<uint8_t> e = enc(pf, g);
			kpw::File f2;
			kpw::Progress g2;
			char lines[8][160];
			const int n = kpw::describe_changes(g0, g, lines, 8);
			const bool back = parse_prog(e, f2, g2, why) && kpw::equal(g2, g);
			CHECK(back && (long)e.size() - (long)prog.size() == c.delta_bytes && n == 1 && !strcmp(lines[0], c.line) && enc(f2, g0) == prog,
				"%s: parses back equal, %+d bytes, change line '%s', undo = original", c.what, c.delta_bytes, n ? lines[0] : "");
		}
	}

	printf("== kpw: malformed files are refused (header, record and value rules)\n");
	{
		struct Bad { const char *name; std::vector<uint8_t> d; };
		std::vector<Bad> bad;
		bad.push_back({ "empty", {} });
		bad.push_back({ "truncated by 1 byte", std::vector<uint8_t>(prog.begin(), prog.end() - 1) });
		{ auto d = prog; d.push_back(0); bad.push_back({ "1 extra byte", d }); }
		{ auto d = prog; d[7] = 'X'; bad.push_back({ "bad magic", d }); }
		{ auto d = prog; put32(d, 9, 3); bad.push_back({ "version 3", d }); }
		{ auto d = prog; put32(d, 59, get32(d, 59) + 4); bad.push_back({ "payload size +4", d }); }
		{ auto d = prog; put32(d, 63 + 12, 0x10000); bad.push_back({ "record count past the end", d }); }
		{ auto d = prog; put32(d, 9, 1); bad.push_back({ "version 1 (legal for the game, never written: refused)", d }); }
		{ auto d = prog; put32(d, 13, 65); bad.push_back({ "title length 65", d }); }
		{ auto d = prog; put32(d, 63 + 16, 2); bad.push_back({ "truth word 2 (_tdebugprint)", d }); }
		{ auto d = prog; put32(d, 63, 0x12345678); bad.push_back({ "a record of another entity", d }); }
		{ auto d = prog; put32(d, 63 + 20 + 16, 5000); bad.push_back({ "list count 5000 (> 4096)", d }); }
		{ auto d = prog; put32(d, 59, get32(d, 59) - 2); d.resize(d.size() - 2); bad.push_back({ "payload size not a multiple of 4", d }); }
		{ auto d = prog; put32(d, 63 + 20 + 12, 13); bad.push_back({ "m_blevelcompletelist word count 13 (value does not end there)", d }); }
		for (const Bad &b : bad)
		{
			kpw::File f;
			const bool ok = kpw::parse(b.d.data(), b.d.size(), kpw::kLpsId, f, why, sizeof(why));
			CHECK(!ok && why[0], "refuses: %s (%s)", b.name, why);
		}
		// string without a NUL in SETTINGS
		auto d = sets;
		bool patched = false;
		for (size_t off = 17 + 2 * get32(d, 13) + 4; off + 20 <= d.size() && !patched; off += 4)
			if (get32(d, off) == kpw::kSettingsId && get32(d, off + 4) == 0x812686F6 && get32(d, off + 8) == kpw::kString)
			{
				const uint32_t nw = get32(d, off + 16); // string value: [nw][nw words of bytes incl. NUL]
				put32(d, off + 16 + 4 * nw, 0x41414141);
				patched = true;
			}
		kpw::File f;
		CHECK(patched && !kpw::parse(d.data(), d.size(), kpw::kSettingsId, f, why, sizeof(why)), "refuses: SETTINGS string without a NUL (%s)", why);
	}

	printf("== kpw: unknown records are kept verbatim; duplicates refused by the model\n");
	{
		auto d = prog;
		const uint32_t extra[6] = { kpw::kLpsId, 0xDEADBEEF, kpw::kInteger, 2, 5, 6 };
		for (uint32_t v : extra) { d.push_back((uint8_t)v); d.push_back((uint8_t)(v >> 8)); d.push_back((uint8_t)(v >> 16)); d.push_back((uint8_t)(v >> 24)); }
		put32(d, 59, get32(d, 59) + 24);
		kpw::File f;
		kpw::Progress g;
		CHECK(kpw::parse(d.data(), d.size(), kpw::kLpsId, f, why, sizeof(why)) && f.unknown == 1 && kpw::write(f) == d && kpw::decode_progress(f, g, why, sizeof(why)),
			"an unknown key is flagged (1), kept and written back byte for byte; the model still decodes");
		kpw::Progress g2 = g;
		g2.counters[0] = 3;
		std::vector<uint8_t> e = enc(f, g2);
		CHECK(e.size() == d.size() && memcmp(e.data() + e.size() - 24, d.data() + d.size() - 24, 24) == 0, "an edit keeps the unknown record (same place, same words)");
		auto dup = prog;
		const std::vector<uint8_t> rec(prog.begin() + 63, prog.begin() + 63 + 20); // _tdebugprint record again
		dup.insert(dup.end(), rec.begin(), rec.end());
		put32(dup, 59, get32(dup, 59) + 20);
		kpw::File fd;
		CHECK(kpw::parse(dup.data(), dup.size(), kpw::kLpsId, fd, why, sizeof(why)) && !kpw::decode_progress(fd, g, why, sizeof(why)) && strstr(why, "more than once"),
			"a duplicated property parses but the editor model refuses it (%s)", why);
	}

	printf("== kpw: SETTINGS view (read only)\n");
	{
		char lines[32][200];
		const int n = kpw::settings_lines(sf, lines, 32);
		std::string all;
		for (int i = 0; i < n; ++i) all += std::string(lines[i]) + "\n";
		CHECK(n == 22 && all.find("m_nbrigtness = 0.5\n") != std::string::npos && all.find("m_spccontrollerproductnameplayer1 = \"KEYBOARD_MOUSE\"") != std::string::npos &&
			all.find("m_spccontrollerproductnameplayer2 = \"Generic USB Gamepad 1\"") != std::string::npos && all.find("m_nkeyboardcameramodifiedsensitivity = 155\n") != std::string::npos &&
			all.find("m_emetadevicebuttonmap = ") != std::string::npos && all.find("m_ihorizontalcameranormallist = 6 lists x 2 values") != std::string::npos,
			"22 lines: brightness 0.5, controller names, keyboard camera 155, button map, camera lists 6 x 2");
	}

	// ================================================================ file operations (temp folder only)
	const std::string base = work + "\\pt";
	rmtree(base);
	CreateDirectoryA(base.c_str(), nullptr);
	const std::string prof = base + "\\SaveData\\Profile1", root = base + "\\SaveData\\watchmen_menu_backups";
	CreateDirectoryA((base + "\\SaveData").c_str(), nullptr);
	CreateDirectoryA(prof.c_str(), nullptr);
	wf(prof + "\\PROGRESS.kpw", prog);
	wf(prof + "\\SETTINGS.kpw", sets);
	const std::wstring wprof = W(prof), wroot = W(root);
	const std::string P = prof + "\\PROGRESS.kpw", S = prof + "\\SETTINGS.kpw";

	printf("== files: shared read, folder helpers\n");
	{
		pfs::Blob b;
		CHECK(pfs::read_shared(W(P).c_str(), b) && b.present && b.d == prog && b.sha == std::string(kOrigSha), "read_shared reads the file and its sha256");
		CHECK(pfs::read_shared(W(prof + "\\NONE.kpw").c_str(), b) && !b.present, "a missing file is 'absent', not an error");
		wchar_t r[MAX_PATH];
		char r8[MAX_PATH * 3];
		CHECK(pfs::backup_root_of(wprof.c_str(), r, MAX_PATH) && (pfs::w2u(r, r8, sizeof(r8)), std::string(r8) == root), "backup root = <profile parent>\\watchmen_menu_backups (%s)", r8);
		CHECK(pfs::has_profile_file(wprof.c_str()) && !pfs::has_profile_file(W(base).c_str()), "has_profile_file: the profile folder yes, its grandparent no");
		CHECK(pfs::same_dir(wprof.c_str(), W(base + "\\SaveData\\.\\Profile1").c_str()) && !pfs::same_dir(wprof.c_str(), W(base + "\\SaveData").c_str()),
			"same_dir: two spellings of one folder are the same folder; the parent is not");
	}

	printf("== files: our reads never block the game's writer; a writer handle blocks our rename\n");
	{
		HANDLE ours = CreateFileW(W(P).c_str(), GENERIC_READ, pfs::kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
		HANDLE game = CreateFileA(P.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
		CHECK(ours != INVALID_HANDLE_VALUE && game != INVALID_HANDLE_VALUE, "the game's CREATE_ALWAYS open (share READ, as 0x45EE99) succeeds while our read handle (share READ|WRITE|DELETE) is open");
		if (game != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(game, prog.data(), (DWORD)prog.size(), &w, nullptr); CloseHandle(game); }
		if (ours != INVALID_HANDLE_VALUE) CloseHandle(ours);
		HANDLE narrow = CreateFileW(W(P).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		HANDLE game2 = CreateFileA(P.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
		CHECK(game2 == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION, "(contrast) a read handle with share READ only WOULD block the game's save (sharing violation): the add-on never opens one");
		if (game2 != INVALID_HANDLE_VALUE) CloseHandle(game2);
		CloseHandle(narrow);
		CHECK(rf(P) == prog, "PROGRESS.kpw still intact after the sharing checks");
		HANDLE gw = CreateFileA(P.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		auto other = edited_py;
		const bool r = pfs::atomic_write(W(P).c_str(), other.data(), other.size(), why, sizeof(why));
		CloseHandle(gw);
		CHECK(!r && strstr(why, "in use") && rf(P) == prog && !exists(P + ".wmnew"), "atomic replace while the game's writer holds the file: refused (%s); target intact, temp removed", why);
	}

	printf("== files: atomic replace, and failures in the middle leave the original intact\n");
	{
		const std::string T = base + "\\t.kpw";
		CHECK(pfs::atomic_write(W(T).c_str(), prog.data(), prog.size(), why, sizeof(why)) && rf(T) == prog && !exists(T + ".wmnew"), "atomic write of a new file: content exact, no temp left");
		pfs::g_fault = 1; pfs::g_fault_at = 0;
		bool r = pfs::atomic_write(W(T).c_str(), edited_py.data(), edited_py.size(), why, sizeof(why));
		pfs::g_fault = 0;
		CHECK(!r && rf(T) == prog && exists(T + ".wmnew") && rf(T + ".wmnew").size() == edited_py.size() / 2,
			"simulated crash after half of the temp file: the target is untouched (sha256 a13c6120..), only a half temp file is left (%s)", why);
		CHECK(pfs::atomic_write(W(T).c_str(), edited_py.data(), edited_py.size(), why, sizeof(why)) && rf(T) == edited_py && !exists(T + ".wmnew"),
			"the next write replaces the stale temp and succeeds");
		pfs::g_fault = 2;
		r = pfs::atomic_write(W(T).c_str(), prog.data(), prog.size(), why, sizeof(why));
		pfs::g_fault = 0;
		CHECK(!r && rf(T) == edited_py && !exists(T + ".wmnew"), "simulated rename failure: target unchanged, temp removed (%s)", why);
		pfs::g_fault = 3;
		r = pfs::atomic_write(W(T).c_str(), prog.data(), prog.size(), why, sizeof(why));
		pfs::g_fault = 0;
		CHECK(!r && rf(T) == edited_py && !exists(T + ".wmnew"), "temp file reads back different: refused before the rename, target unchanged (%s)", why);
	}

	printf("== backups: create, manifest, list, dedupe\n");
	pfs::CreateResult cr;
	std::vector<pfs::BackupInfo> list;
	{
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "0.2.0-preview2", "title (profile not read yet)", false, cr, why, sizeof(why)) && !cr.skipped,
			"manual backup made: %s", cr.folder);
		const std::string bdir = root + "\\" + cr.folder;
		CHECK(!strncmp(cr.folder, "Profile1_", 9) && strlen(cr.folder) == 24 && rf(bdir + "\\PROGRESS.kpw") == prog && rf(bdir + "\\SETTINGS.kpw") == sets &&
			count_dirs(root, ".partial") == 0, "folder Profile1_YYYYMMDD_HHMMSS holds exact copies; no .partial left");
		const std::vector<uint8_t> m = rf(bdir + "\\manifest.txt");
		const std::string ms(m.begin(), m.end());
		CHECK(ms.find("watchmen_menu_backup=1\r\n") == 0 && ms.find("reason=manual") != std::string::npos && ms.find("addon=0.2.0-preview2") != std::string::npos &&
			ms.find("file1=PROGRESS.kpw\r\nfile1_size=1055\r\nfile1_sha256=a13c612073945a3f4d4c8b61676be91fb4a353097e8bb2f266d89a48f458c496") != std::string::npos &&
			ms.find("file2=SETTINGS.kpw\r\nfile2_size=4025\r\nfile2_sha256=8d0097cf") != std::string::npos && ms.find("file1_parse=ok") != std::string::npos &&
			ms.find("summary=done R[7,8,9] N[7,8,9] C1[7,8,9] C2[] | cp 999/999/999/0 | pickups R 6/6 N 6/6 | p2 R 0/6 N 0/6 | tutorials 8") != std::string::npos &&
			ms.find("source=" + prof) != std::string::npos, "manifest: keys of spec 3.2 (sizes, sha256, parse, summary, source)");
		pfs::backup_list(wroot.c_str(), list);
		CHECK(list.size() == 1 && list[0].status == pfs::B_OK && !strcmp(list[0].reason, "manual") && list[0].f[0].parse_ok, "list: 1 backup, status OK");
		pfs::CreateResult c2;
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "auto-session", "0.2.0-preview2", "title", true, c2, why, sizeof(why)) && c2.skipped && !strcmp(c2.folder, cr.folder) &&
			count_dirs(root) == 1, "automatic backup of an unchanged profile is skipped (dedupe against %s)", c2.folder);
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "auto-before-edit", "0.2.0-preview2", "main menu", false, c2, why, sizeof(why)) && !c2.skipped && count_dirs(root) == 2 &&
			!strcmp(c2.folder + 24, "_2") == (strncmp(c2.folder, cr.folder, 24) == 0), "a mandatory backup is never deduped (%s)", c2.folder);
		wf(P, edited_py);
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "auto-session", "0.2.0-preview2", "title", true, c2, why, sizeof(why)) && !c2.skipped && count_dirs(root) == 3,
			"after PROGRESS.kpw changed, the automatic backup is made (%s)", c2.folder);
		pfs::backup_list(wroot.c_str(), list);
		CHECK(list.size() == 3 && !strcmp(list[0].name, c2.folder) && list[0].status == pfs::B_OK && strstr(list[0].summary, "C2[7]"), "list is newest first; its summary shows the change (%s)", list[0].summary);
		wf(P, prog);
	}

	printf("== backups: interrupted, locked, unparsable, damaged\n");
	{
		pfs::g_fault = 1; pfs::g_fault_at = 3; pfs::g_fault_calls = 0; // 3rd atomic write of the backup = manifest.txt
		pfs::CreateResult c3;
		const bool r = pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "0.2.0-preview2", "x", false, c3, why, sizeof(why));
		pfs::g_fault = 0; pfs::g_fault_at = 0;
		CHECK(!r && count_dirs(root, ".partial") == 1, "a backup interrupted while writing manifest.txt (written last, after both files) stays .partial (%s)", why);
		pfs::backup_list(wroot.c_str(), list);
		int partial = -1;
		for (size_t i = 0; i < list.size(); ++i) if (strstr(list[i].name, ".partial")) partial = (int)i;
		CHECK(partial >= 0 && list[partial].status == pfs::B_DAMAGED, "it is listed as damaged: %s", partial >= 0 ? list[partial].why : "");
		pfs::RestoreResult rr;
		CHECK(partial >= 0 && !pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), list[partial].name, pfs::M_BOTH, true, "t", "t", rr, why, sizeof(why)),
			"restore from it is refused (%s)", why);
		// a folder with the files but without a manifest
		const std::string nm = root + "\\Profile1_20000101_000000";
		CreateDirectoryA(nm.c_str(), nullptr);
		wf(nm + "\\PROGRESS.kpw", prog);
		pfs::BackupInfo bi;
		pfs::backup_analyse(wroot.c_str(), L"Profile1_20000101_000000", bi);
		CHECK(bi.status == pfs::B_DAMAGED && strstr(bi.why, "no manifest"), "a folder without manifest.txt is damaged (%s)", bi.why);

		const int before = count_dirs(root);
		HANDLE lock = CreateFileA(P.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		const bool lr = pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "t", "t", false, c3, why, sizeof(why));
		CloseHandle(lock);
		CHECK(!lr && strstr(why, "in use") && count_dirs(root) == before, "PROGRESS.kpw locked with share 0: backup reported as failed (%s), nothing created (the add-on retries for 10 s)", why);

		std::vector<uint8_t> junk = prog;
		junk.resize(500);
		wf(P, junk);
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "t", "t", false, c3, why, sizeof(why)) && !c3.parse_ok[0] && c3.parse_ok[1],
			"an unparsable PROGRESS.kpw is still backed up raw (%s)", c3.folder);
		const std::vector<uint8_t> m = rf(root + "\\" + c3.folder + "\\manifest.txt");
		CHECK(std::string(m.begin(), m.end()).find("file1_parse=failed (") != std::string::npos && rf(root + "\\" + c3.folder + "\\PROGRESS.kpw") == junk,
			"manifest says file1_parse=failed (...); the raw bytes are kept");
		pfs::backup_analyse(wroot.c_str(), W(c3.folder).c_str(), bi);
		CHECK(bi.status == pfs::B_RAW, "listed as 'raw only'");
		wf(P, prog);
		CHECK(!pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), c3.folder, pfs::M_BOTH, false, "t", "t", rr, why, sizeof(why)) && rf(P) == prog,
			"restoring a raw-only backup without the second confirmation is refused (%s)", why);
		CHECK(pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), c3.folder, pfs::M_PROGRESS, true, "t", "t", rr, why, sizeof(why)) && rf(P) == junk,
			"with the second confirmation it restores the raw bytes");
		wf(P, prog);

		// tamper with a backup copy
		const std::string tdir = root + "\\" + cr.folder;
		std::vector<uint8_t> t = rf(tdir + "\\PROGRESS.kpw");
		t[100] ^= 1;
		wf(tdir + "\\PROGRESS.kpw", t);
		pfs::backup_analyse(wroot.c_str(), W(cr.folder).c_str(), bi);
		const int dirs = count_dirs(root);
		wf(P, edited_py);
		CHECK(bi.status == pfs::B_DAMAGED && !pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), cr.folder, pfs::M_BOTH, true, "t", "t", rr, why, sizeof(why)) &&
			rf(P) == edited_py && count_dirs(root) == dirs, "a backup whose file no longer matches its sha256 is damaged; restore refused, profile and backups untouched (%s)", why);
		t[100] ^= 1;
		wf(tdir + "\\PROGRESS.kpw", t);
		wf(P, prog);
	}

	printf("== restore: validates first, backs up the current files, replaces atomically\n");
	{
		wf(P, edited_py);
		const int dirs = count_dirs(root);
		pfs::RestoreResult rr;
		CHECK(pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), cr.folder, pfs::M_BOTH, false, "0.2.0-preview2", "title", rr, why, sizeof(why)) &&
			rf(P) == prog && rf(S) == sets && rr.replaced[0] && rr.replaced[1] && count_dirs(root) == dirs + 1, "restore of both files: profile equals the backup; one auto-before-restore backup added (%s)", rr.before);
		const std::vector<uint8_t> m = rf(root + "\\" + rr.before + "\\manifest.txt");
		CHECK(std::string(m.begin(), m.end()).find("reason=auto-before-restore") != std::string::npos && rf(root + "\\" + rr.before + "\\PROGRESS.kpw") == edited_py,
			"the auto-before-restore backup holds the files as they were before the restore");
		pfs::RestoreResult r2;
		CHECK(pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), rr.before, pfs::M_BOTH, false, "t", "t", r2, why, sizeof(why)) && rf(P) == edited_py,
			"restoring that backup undoes the restore");
		auto s2 = sets;
		s2[200] ^= 0x10; // a different (still valid) settings value
		wf(S, s2);
		wf(P, edited_py);
		CHECK(pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), cr.folder, pfs::M_PROGRESS, false, "t", "t", r2, why, sizeof(why)) && rf(P) == prog && rf(S) == s2 &&
			!r2.replaced[1], "'PROGRESS.kpw only': SETTINGS.kpw untouched");
		wf(S, sets);
		HANDLE gw = CreateFileA(P.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		wf(S, s2);
		const bool rr3 = pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), rr.before, pfs::M_BOTH, false, "t", "t", r2, why, sizeof(why));
		CloseHandle(gw);
		CHECK(!rr3 && rf(P) == prog && strstr(why, "in use") && strstr(why, r2.before), "restore while the game writes PROGRESS.kpw: refused, PROGRESS intact, the message names the backup made first (%s)", why);
		wf(S, sets);
		// a backup without SETTINGS.kpw
		DeleteFileA(S.c_str());
		pfs::CreateResult c4;
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "t", "t", false, c4, why, sizeof(why)) && !c4.present[1], "backup with SETTINGS.kpw missing: file2_present=0");
		wf(S, sets);
		wf(P, edited_py);
		CHECK(pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), c4.folder, pfs::M_BOTH, false, "t", "t", r2, why, sizeof(why)) && rf(S) == sets && rf(P) == prog &&
			r2.absent[1] && strstr(r2.note, "SETTINGS.kpw is not in the backup"), "restoring it leaves SETTINGS.kpw alone and says so (%s)", r2.note);
		CHECK(!pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), "..\\Profile1", pfs::M_BOTH, false, "t", "t", r2, why, sizeof(why)), "a backup name with a path is refused");
	}

	printf("== restore pending (restore at next start)\n");
	{
		pfs::Pending p, q;
		CHECK(!pfs::pending_read(wroot.c_str(), q), "nothing armed at first");
		snprintf(p.backup, sizeof(p.backup), "%s", cr.folder);
		p.mask = pfs::M_BOTH;
		snprintf(p.sha[0], 65, "%s", kOrigSha);
		snprintf(p.sha[1], 65, "%s", kSetSha);
		CHECK(pfs::pending_write(wroot.c_str(), p, why, sizeof(why)) && pfs::pending_read(wroot.c_str(), q) && !strcmp(q.backup, cr.folder) && q.mask == 3 &&
			!strcmp(q.sha[0], kOrigSha) && !strcmp(q.sha[1], kSetSha) && !exists(root + "\\RESTORE_PENDING.txt.wmnew"), "RESTORE_PENDING.txt written atomically and read back");
		pfs::backup_list(wroot.c_str(), list);
		bool listed = false;
		for (auto &b : list) listed |= strstr(b.name, "RESTORE") != nullptr;
		CHECK(!listed, "the pending file is not listed as a backup");
		CHECK(pfs::pending_clear(wroot.c_str()) && !pfs::pending_read(wroot.c_str(), q) && pfs::pending_clear(wroot.c_str()), "cleared (twice is fine)");
	}
	printf("== review fixes: level select, change list completeness\n");
	{
		char ls[120];
		kpw::level_select_line({ 8 }, ls, sizeof(ls));
		CHECK(!strcmp(ls, "level select offers: Nightclub, Bordello"), "Streets of Riot complete without Nightclub (a gap): Nightclub and Bordello offered (%s)", ls);
		kpw::level_select_line({ 7 }, ls, sizeof(ls));
		CHECK(!strcmp(ls, "level select offers: Nightclub, Streets of Riot") && kpw::last_playable({ 7 }) == 8 && kpw::last_playable({}) == 7 &&
			kpw::last_playable({ 8 }) == 9, "Nightclub complete: Nightclub, Streets of Riot; last playable scene 8 ({}: 7, {8}: 9)");
		kpw::Progress g = g0;
		g.abil[0][0][3] = 1; // a non-pickup ability flag
		char lines[8][160];
		int n = kpw::describe_changes(g0, g, lines, 8);
		CHECK(n == 1 && strstr(lines[0], "Other ability flags (not pickups, not editable here): 1 differ"), "a non-pickup ability flag is named (%s)", n ? lines[0] : "");
		g = g0;
		g.complete[0] = { 9, 8, 7 };
		n = kpw::describe_changes(g0, g, lines, 8);
		CHECK(n == 1 && strstr(lines[0], "completed-levels list differs in order or in other ids"), "list order only: named (%s)", n ? lines[0] : "");
		g = g0;
		g.tutorials[0].pop_back();
		g.tutorials[0].push_back(99);
		n = kpw::describe_changes(g0, g, lines, 8);
		CHECK(n == 1 && !strcmp(lines[0], "Tutorials seen: 8 -> 8 (changed)"), "a tutorial id changed with the same count is 'changed', not 'reset' (%s)", n ? lines[0] : "");
		g = g0;
		g.abil[1].pop_back();
		n = kpw::describe_changes(g0, g, lines, 8);
		CHECK(n == 1 && strstr(lines[0], "Other differences: _eplayer2abilityunlockedlistlist"), "any other difference gets a line (%s)", n ? lines[0] : "");
	}

	printf("== review fixes: rename succeeded but the read-back failed -> reported as replaced\n");
	{
		const std::string T = base + "\\t2.kpw";
		wf(T, prog);
		bool renamed = false;
		pfs::g_fault = 4; pfs::g_fault_at = 0;
		const bool r = pfs::atomic_write(W(T).c_str(), edited_py.data(), edited_py.size(), why, sizeof(why), &renamed);
		pfs::g_fault = 0;
		CHECK(!r && renamed && rf(T) == edited_py && strstr(why, "WAS replaced") && !exists(T + ".wmnew"), "atomic_write: false with renamed = true, the target holds the new bytes (%s)", why);
		wf(P, edited_py);
		wf(S, sets);
		pfs::RestoreResult rr;
		pfs::g_fault = 4; pfs::g_fault_calls = 0; pfs::g_fault_at = 4; // 1-3: the auto-before-restore backup (2 files + manifest), 4: PROGRESS.kpw
		const bool rs = pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), cr.folder, pfs::M_BOTH, false, "t", "t", rr, why, sizeof(why));
		pfs::g_fault = 0; pfs::g_fault_at = 0;
		CHECK(!rs && rr.replaced[0] && rr.unverified[0] && !rr.replaced[1] && rf(P) == prog && strstr(why, "PROGRESS.kpw WAS replaced from the backup, but could not be verified"),
			"restore: PROGRESS.kpw renamed but not verified -> replaced[0] set (the caller keeps the marker), SETTINGS not touched (%s)", why);
		wf(P, prog);
	}

	printf("== review fixes: backups listed newest first even with more than 2000 folders\n");
	{
		CHECK(pfs::name_key(L"Profile1_20261009_101010_10") > pfs::name_key(L"Profile1_20261009_101010_2") &&
			pfs::name_key(L"Profile1_20261009_101010_2") > pfs::name_key(L"Profile1_20261009_101010") &&
			pfs::name_key(L"Profile1_20261009_101011") > pfs::name_key(L"Profile1_20261009_101010_10") && pfs::name_key(L"junk") == 0,
			"name sort key: stamp, then the _N suffix as a number (_10 after _2); no stamp = oldest");
		std::vector<pfs::BackupInfo> l0;
		pfs::backup_list(wroot.c_str(), l0);
		const int real = (int)l0.size();
		for (int i = 0; i < 2010; ++i)
		{
			char nm[64];
			snprintf(nm, sizeof(nm), "\\Profile1_2001%02d%02d_%06d", 1 + i / 28 % 12, 1 + i % 28, i);
			CreateDirectoryA((root + nm).c_str(), nullptr);
		}
		int more = 0;
		std::vector<pfs::BackupInfo> l1;
		pfs::backup_list(wroot.c_str(), l1, nullptr, nullptr, &more);
		CHECK((int)l1.size() == 2000 && more == real + 2010 - 2000 && !strcmp(l1[0].name, l0[0].name) && l1[0].status == pfs::B_OK,
			"%d folders: the newest 2000 by name are analysed (%d not), the newest real backup is still first (%s)", real + 2010, more, l1[0].name);
		pfs::CreateResult c5, c5b;
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "t", "t", false, c5, why, sizeof(why)) &&
			pfs::backup_create(wprof.c_str(), wroot.c_str(), "auto-session", "t", "t", true, c5b, why, sizeof(why)) && c5b.skipped && !strcmp(c5b.folder, c5.folder),
			"dedupe still compares with the newest backup (skipped against %s)", c5b.folder);
		for (int i = 0; i < 2010; ++i)
		{
			char nm[64];
			snprintf(nm, sizeof(nm), "\\Profile1_2001%02d%02d_%06d", 1 + i / 28 % 12, 1 + i % 28, i);
			RemoveDirectoryA((root + nm).c_str());
		}
	}

	printf("== review fixes: second backup location (outside the game folder)\n");
	const std::string root2 = base + "\\LocalAppData\\WatchmenMenu\\backups";
	const std::wstring wroot2 = W(root2);
	{
		pfs::CreateResult c6;
		CHECK(pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "t", "t", false, c6, why, sizeof(why), wroot2.c_str()) && c6.copy_tried && c6.copy_ok &&
			rf(root2 + "\\" + c6.folder + "\\PROGRESS.kpw") == prog && rf(root2 + "\\" + c6.folder + "\\manifest.txt") == rf(root + "\\" + c6.folder + "\\manifest.txt"),
			"backup with a second location: the missing folders are created, an identical copy is made (%s)", c6.folder);
		std::vector<pfs::BackupInfo> l;
		pfs::backup_list(wroot.c_str(), l, nullptr, wroot2.c_str());
		int both = 0, dup = 0;
		for (auto &b : l) { both += b.copies == 3; dup += !strcmp(b.name, c6.folder); }
		CHECK(both == 1 && dup == 1, "listed once, with both copies");
		rmtree(root + "\\" + c6.folder); // the game folder copy is gone (uninstall)
		pfs::backup_list(wroot.c_str(), l, nullptr, wroot2.c_str());
		bool found = false;
		for (auto &b : l) if (!strcmp(b.name, c6.folder)) found = b.copies == 2 && b.root == 1 && b.status == pfs::B_OK;
		wf(P, edited_py);
		pfs::RestoreResult rr;
		CHECK(found && pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), c6.folder, pfs::M_BOTH, false, "t", "t", rr, why, sizeof(why), wroot2.c_str()) &&
			rr.from_root == 1 && rf(P) == prog && exists(root2 + "\\" + rr.before + "\\PROGRESS.kpw") && exists(root + "\\" + rr.before + "\\PROGRESS.kpw"),
			"its copy next to the profile deleted: still listed (second location only) and restored from there; the auto-before-restore backup goes to both (%s)", rr.before);
	}

	printf("== review fixes: both profile files deleted, the backups intact -> restore still works\n");
	{
		DeleteFileA(P.c_str());
		DeleteFileA(S.c_str());
		pfs::CreateResult c7;
		CHECK(!pfs::backup_create(wprof.c_str(), wroot.c_str(), "manual", "t", "t", false, c7, why, sizeof(why)) && c7.empty, "backup of an empty folder: refused, flagged 'empty' (%s)", why);
		pfs::RestoreResult rr;
		CHECK(pfs::restore_with_backup(wprof.c_str(), wroot.c_str(), cr.folder, pfs::M_BOTH, false, "t", "t", rr, why, sizeof(why)) && rr.was_empty &&
			rf(P) == prog && rf(S) == sets && strstr(rr.before, "none"), "restore into the empty folder: both files back, no backup needed first (%s)", rr.before);
	}

	printf("== review fixes: the pending marker records the profile as it was, and the attempts\n");
	{
		pfs::Pending p, q;
		snprintf(p.backup, sizeof(p.backup), "%s", cr.folder);
		p.mask = pfs::M_PROGRESS;
		snprintf(p.sha[0], 65, "%s", kOrigSha);
		snprintf(p.pre[0], 65, "%s", kEditSha);
		snprintf(p.pre[1], 65, "absent");
		p.attempts = 1;
		snprintf(p.armed_local, sizeof(p.armed_local), "2026-10-09 10:00:00");
		CHECK(pfs::pending_write(wroot.c_str(), p, why, sizeof(why)) && pfs::pending_read(wroot.c_str(), q) && !strcmp(q.pre[0], kEditSha) && !strcmp(q.pre[1], "absent") &&
			q.attempts == 1 && !strcmp(q.armed_local, "2026-10-09 10:00:00"), "pre1 / pre2 / attempts written and read back; a rewrite keeps the time it was armed");
		char tag[65];
		CHECK(pfs::file_tag(wprof.c_str(), 0, tag) && !strcmp(tag, kOrigSha) && pfs::file_tag(W(base).c_str(), 0, tag) && !strcmp(tag, "absent"), "file_tag: sha256 or 'absent'");
		DWORD e = 0;
		pfs::g_fault = 5;
		const bool c = pfs::pending_clear(wroot.c_str(), &e);
		pfs::g_fault = 0;
		CHECK(!c && e == ERROR_SHARING_VIOLATION && pfs::pending_read(wroot.c_str(), q), "a marker that cannot be deleted: pending_clear says so (error %lu) after its retries", e);
		CHECK(pfs::pending_clear(wroot.c_str()) && !pfs::pending_read(wroot.c_str(), q), "and clears it when it can");
	}
	CHECK(rf(fx + "\\PROGRESS.kpw") == prog && rf(fx + "\\SETTINGS.kpw") == sets, "the fixtures were never written");
	printf("profile_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
