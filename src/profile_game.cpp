// profile_game.cpp - Watchmen Menu: profile backup / restore and the save editor, game side. 0.2.0-preview7 (review finding
// MIN-7): one translation unit of the split of the former single watchmen_menu.cpp; include order and the shared declarations:
// wm_common.h.
#include "wm_common.h"
#include "profile_game.h"
#include "level.h"

// =====================================================================================================
// 0.2.0-preview2 profile backup / restore and save editor (game side): profile_game.h
// =====================================================================================================
// [until 0.2.0-preview7 the header src/profile_game.h, now part of profile_game.cpp; review finding MIN-7]
// profile_game.h - 0.2.0-preview2 profile backup / restore and PROGRESS.kpw save editor, game side.
// Was included by watchmen_menu.cpp only, after the engine queue (it uses that file's logger, safe memory access, status
// reader, action queue and post-update queue). Spec: s14/spec_saves.md. None of this has run in the game yet.
//
// Everything here runs on the game thread: the per-frame step ('present') and the post-update queue (SceneNode::Update
// slot hook). Each profile file operation is done synchronously inside one callback right after an idle check
// (spec 1.7: a game save can only start on the game thread, which is busy running our callback).

// ---------------------------------------------------------------- settings (watchmen_menu.ini [profile])
char g_prof_ini_dir8[MAX_PATH * 3] = "";   // profile_dir= (empty = automatic, spec 3.1)
bool g_backup_on_start = true;            // backup_on_start=1
bool g_editor_file_mode = false;          // editor_file_mode=0 (Route B at the title screen)
bool g_backup_copy = true;                // backup_copy=1: also copy every backup to a second location (review fix)
char g_backup_copy_dir8[MAX_PATH * 3] = ""; // backup_copy_dir= (empty = %LOCALAPPDATA%\WatchmenMenu\backups)

// ---------------------------------------------------------------- feature state
bool g_feat_prof_ok = false;               // the profile signatures matched (game.h kSigProfile)
char g_prof_feat_msg[300] = "not checked";
bool g_prof_layout_fail = false;           // section 4.2 check failed once: editor off for the session
char g_prof_layout_msg[220] = "";

// ---------------------------------------------------------------- game state (spec 3.5 table, 1.7)

void prof_classify(const Status &s, ProfGame &pg)
{
	pg = ProfGame();
	const uintptr_t gslm = members_of(rdp(game::kGameStateLib));
	pg.gsc_e = gslm ? rdp(gslm + game::kGSL_GameStateCtrl) : 0;
	pg.gsc_m = members_of(pg.gsc_e);
	if (!pg.gsc_e || !pg.gsc_m)
	{
		// scripts not started: nothing can read or save the profile yet
		pg.state = PS_S0;
		pg.idle = true;
		snprintf(pg.label, sizeof(pg.label), "game scripts not started (profile not read yet)");
		return;
	}
	pg.scripts = true;
	pg.pc_m = members_of(rdp(pg.gsc_m + game::kGSC_PlatformCtrl));
	pg.lps_e = rdp(pg.gsc_m + game::kGSC_LevelProgress);
	pg.set_e = rdp(pg.gsc_m + game::kGSC_Settings);
	if (!pg.pc_m || !rd(pg.pc_m + game::kPC_LastSaveType, pg.lastsave) || !rd(pg.pc_m + game::kPC_CurrentOp, pg.curop) ||
		!rd(pg.pc_m + game::kPC_OutOfMemory, pg.oom) || !rd(pg.pc_m + game::kPC_Owned, pg.owned))
	{
		pg.state = PS_S2;
		pg.idle = true; // no PlatformCtrl: nothing can save (spec 1.7)
		snprintf(pg.label, sizeof(pg.label), "game state unknown");
		snprintf(pg.why, sizeof(pg.why), "the game's PlatformCtrl cannot be read");
		return;
	}
	pg.idle = pg.curop == 0;
	if (pg.lastsave == -1 && pg.curop == 0)
	{
		pg.state = PS_S0;
		snprintf(pg.label, sizeof(pg.label), "title (profile not read yet)");
		return;
	}
	const uintptr_t sclm = members_of(rdp(game::kSceneCtrlLib));
	const uintptr_t mscm = sclm ? members_of(rdp(sclm + game::kSCL_Master)) : 0;
	const uintptr_t lsc = sclm ? rdp(sclm + game::kSCL_Level) : 0;
	uint32_t pend = 1, act = 1;
	const bool menu_read = mscm && rd(mscm + game::kMSC_PendingScene, pend) && rd(mscm + game::kMSC_Activating, act);
	if (s.game_mode == 4 && !lsc)
		snprintf(pg.label, sizeof(pg.label), "main menu");
	else if (lsc && s.scene_id >= 7 && s.scene_id <= 9)
		snprintf(pg.label, sizeof(pg.label), "in level %d %s", s.scene_id, kpw::scene_label(s.scene_id));
	else if (lsc)
		snprintf(pg.label, sizeof(pg.label), "in a level");
	else
		snprintf(pg.label, sizeof(pg.label), "game mode %d, no level", s.game_mode);
	if (!pg.idle)
		snprintf(pg.why, sizeof(pg.why), "the game is %s the profile (_icurrentoperation %d)", pg.curop == 1 ? "saving" : pg.curop == 2 ? "loading" : "busy with", (int)pg.curop);
	else if (s.game_mode != 4 || lsc)
		snprintf(pg.why, sizeof(pg.why), "not in the main menu (%s)", pg.label);
	else if (!menu_read)
		snprintf(pg.why, sizeof(pg.why), "the menu state cannot be read");
	else if (pend || act)
		snprintf(pg.why, sizeof(pg.why), "the menu is still loading");
	else
	{
		pg.state = PS_S1;
		return;
	}
	pg.state = PS_S2;
}

const char *prof_state_name(const ProfGame &pg)
{
	return pg.state == PS_S0 ? "title, profile not read yet" : pg.state == PS_S1 ? "main menu" : pg.label[0] ? pg.label : "busy";
}

// ---------------------------------------------------------------- profile folder (spec 3.1)
ProfLoc g_ploc;

// the engine's own path for "/SaveData/Profile1/" (archive code 0x45E917 -> FUN_00441445): the directory-mapping table
// (0x4405B7: prefix compare with & 0xDF, replacement Str at entry +0x10), then 0x4272F1, which puts the base-directory
// Str 0xC796C8 in front of a path without ':' (read from code). Str layout {len, char*} as the table's own prefix field
// (inferred). The result is logged; the PC test compares it with the exe-relative candidate.
static bool prof_engine_candidate(wchar_t *out, size_t on, char *note, size_t nn)
{
	char path[600] = "/SaveData/Profile1/";
	note[0] = 0;
	uint32_t raw = 0;
	const uintptr_t arr = rdp(game::kDirMapArray);
	const int count = rd(game::kDirMapCount, raw) ? (int)(raw & 0xFFFFFF) : -1;
	if (count < 0 || count > 256 || (count > 0 && (!arr || !range_ok(arr, (size_t)count * 0x20, false))))
		return snprintf(note, nn, "directory-mapping table unreadable"), false;
	for (int i = 0; i < count; ++i)
	{
		const uintptr_t e = arr + (uintptr_t)i * 0x20;
		const uint32_t len = *reinterpret_cast<const uint32_t *>(e);
		const uintptr_t pre = *reinterpret_cast<const uint32_t *>(e + 4);
		if (len == 0 || len > strlen(path) || !pre || !range_ok(pre, len, false))
			continue;
		bool match = true;
		for (uint32_t k = 0; k < len && match; ++k)
			match = ((path[k] ^ *reinterpret_cast<const char *>(pre + k)) & 0xDF) == 0;
		if (!match)
			continue;
		uint32_t rlen = 0;
		const uintptr_t rp = rdp(e + 0x14);
		if (!rd(e + 0x10, rlen) || rlen > 260 || (rlen && (!rp || !range_ok(rp, rlen, false))))
			return snprintf(note, nn, "directory mapping %d matches but its replacement is unreadable", i), false;
		char mapped[600];
		snprintf(mapped, sizeof(mapped), "%.*s%s", (int)rlen, rlen ? reinterpret_cast<const char *>(rp) : "", path + len);
		snprintf(path, sizeof(path), "%s", mapped);
		snprintf(note, nn, "directory mapping %d applied; ", i);
		break;
	}
	if (!strchr(path, ':'))
	{
		uint32_t blen = 0;
		const uintptr_t bp = rdp(game::kBaseDirStr + 4);
		if (rd(game::kBaseDirStr, blen) && blen > 0 && blen < 260 && bp && range_ok(bp, blen, false))
		{
			char joined[700];
			const char last = *reinterpret_cast<const char *>(bp + blen - 1);
			snprintf(joined, sizeof(joined), "%.*s%s", (int)blen, reinterpret_cast<const char *>(bp), (last == '/' || last == '\\') && path[0] == '/' ? path + 1 : path);
			snprintf(path, sizeof(path), "%s", joined);
			snprintf(note + strlen(note), nn - strlen(note), "base directory prefixed; ");
		}
		else
			snprintf(note + strlen(note), nn - strlen(note), "no base directory (path relative to the drive root); ");
	}
	for (char *c = path; *c; ++c)
		if (*c == '/')
			*c = '\\';
	char full[MAX_PATH];
	const DWORD n = GetFullPathNameA(path, MAX_PATH, full, nullptr);
	if (n == 0 || n >= MAX_PATH)
		return snprintf(note + strlen(note), nn - strlen(note), "path too long"), false;
	if (!MultiByteToWideChar(CP_ACP, 0, full, -1, out, (int)on))
		return false;
	pfs::strip_slash(out);
	return true;
}

static bool prof_exe_candidate(wchar_t *out, size_t on)
{
	wchar_t exe[MAX_PATH], tmp[MAX_PATH + 40];
	const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
	if (n == 0 || n >= MAX_PATH)
		return false;
	wchar_t *slash = wcsrchr(exe, L'\\');
	if (!slash)
		return false;
	*slash = 0;
	swprintf(tmp, MAX_PATH + 40, L"%ls\\..\\..\\SaveData\\Profile1", exe);
	const DWORD m = GetFullPathNameW(tmp, (DWORD)on, out, nullptr);
	if (m == 0 || m >= on)
		return false;
	pfs::strip_slash(out);
	return true;
}

// the game folder (<exe dir>\..\..), for "the backups are inside the game folder"
static bool prof_game_dir(wchar_t *out, size_t on)
{
	wchar_t exe[MAX_PATH], tmp[MAX_PATH + 16];
	const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
	if (n == 0 || n >= MAX_PATH)
		return false;
	wchar_t *slash = wcsrchr(exe, L'\\');
	if (!slash)
		return false;
	*slash = 0;
	swprintf(tmp, MAX_PATH + 16, L"%ls\\..\\..", exe);
	const DWORD m = GetFullPathNameW(tmp, (DWORD)on, out, nullptr);
	if (m == 0 || m >= on)
		return false;
	pfs::strip_slash(out);
	return true;
}

// the second backup location (backup_copy=1, backup_copy_dir=; default %LOCALAPPDATA%\WatchmenMenu\backups)
static void prof_locate_copy_root()
{
	g_ploc.root2[0] = 0;
	g_ploc.root2_8[0] = 0;
	g_ploc.root2_msg[0] = 0;
	if (!g_backup_copy)
	{
		snprintf(g_ploc.root2_msg, sizeof(g_ploc.root2_msg), "off (backup_copy=0)");
		return;
	}
	wchar_t raw[MAX_PATH * 2], exp[MAX_PATH * 2];
	if (g_backup_copy_dir8[0])
		pfs::u2w(g_backup_copy_dir8, raw, MAX_PATH * 2);
	else
		wcscpy(raw, L"%LOCALAPPDATA%\\WatchmenMenu\\backups");
	const DWORD n = ExpandEnvironmentStringsW(raw, exp, MAX_PATH * 2);
	if (n == 0 || n > MAX_PATH * 2 || wcschr(exp, L'%'))
	{
		snprintf(g_ploc.root2_msg, sizeof(g_ploc.root2_msg), "off (%s cannot be expanded)", g_backup_copy_dir8[0] ? g_backup_copy_dir8 : "%LOCALAPPDATA%");
		return;
	}
	const DWORD m = GetFullPathNameW(exp, MAX_PATH, g_ploc.root2, nullptr);
	if (m == 0 || m >= MAX_PATH || wcslen(g_ploc.root2) < 4 || g_ploc.root2[1] != L':')
	{
		g_ploc.root2[0] = 0;
		snprintf(g_ploc.root2_msg, sizeof(g_ploc.root2_msg), "off (the path is not an absolute folder path)");
		return;
	}
	pfs::strip_slash(g_ploc.root2);
	pfs::w2u(g_ploc.root2, g_ploc.root2_8, sizeof(g_ploc.root2_8));
}

// a candidate profile folder with no profile file counts only if it exists and backups were made from it: its own
// backups folder holds backups, or a backup in the second location names it as its source (disaster recovery: both
// files deleted, the backups intact; preview2 review fix). A wrong folder (a typo in profile_dir=) is still refused.
static bool prof_empty_ok(const wchar_t *dir)
{
	wchar_t r[MAX_PATH];
	if (!pfs::dir_exists(dir))
		return false;
	if (pfs::backup_root_of(dir, r, MAX_PATH) && pfs::has_backup_dir(r))
		return true;
	if (!g_ploc.root2[0])
		return false;
	wchar_t d[MAX_PATH];
	wcscpy(d, dir);
	pfs::strip_slash(d);
	char d8[MAX_PATH * 3];
	pfs::w2u(d, d8, sizeof(d8));
	std::vector<pfs::BackupInfo> l;
	pfs::backup_list(g_ploc.root2, l);
	for (const pfs::BackupInfo &b : l)
		if (b.status != pfs::B_DAMAGED && !_stricmp(b.source, d8))
			return true;
	return false;
}

static void prof_locate()
{
	g_ploc = ProfLoc();
	g_ploc.tried = true;
	prof_locate_copy_root();
	wchar_t pick[MAX_PATH] = L"";
	char how[400] = "";
	if (g_prof_ini_dir8[0])
	{
		wchar_t w[MAX_PATH];
		pfs::u2w(g_prof_ini_dir8, w, MAX_PATH);
		const DWORD m = GetFullPathNameW(w, MAX_PATH, pick, nullptr);
		if (m < MAX_PATH)
			pfs::strip_slash(pick);
		if (m == 0 || m >= MAX_PATH || !(pfs::has_profile_file(pick) || prof_empty_ok(pick)))
		{
			snprintf(g_ploc.msg, sizeof(g_ploc.msg), "profile_dir=%s (watchmen_menu.ini) does not contain PROGRESS.kpw or SETTINGS.kpw, and no backup was made "
				"from it; the profile features are off.", g_prof_ini_dir8);
			wlog(lvl::warn, "Profile: %s", g_ploc.msg);
			return;
		}
		snprintf(how, sizeof(how), "%s", pfs::has_profile_file(pick) ? "(profile_dir= from watchmen_menu.ini)" :
			"(profile_dir= from watchmen_menu.ini; the folder holds no profile file, backups exist)");
	}
	else
	{
		wchar_t a[MAX_PATH] = L"", b[MAX_PATH] = L"";
		char note[300], a8[MAX_PATH * 3] = "?", b8[MAX_PATH * 3] = "?";
		const bool ga = prof_engine_candidate(a, MAX_PATH, note, sizeof(note));
		const bool gb = prof_exe_candidate(b, MAX_PATH);
		pfs::w2u(a, a8, sizeof(a8));
		pfs::w2u(b, b8, sizeof(b8));
		const bool ha = ga && pfs::has_profile_file(a), hb = gb && pfs::has_profile_file(b);
		wlog(lvl::info, "Profile: engine path candidate %s (%s%s); exe-relative candidate %s (%s).", ga ? a8 : "-", note, ha ? "has profile files" : "no profile files",
			gb ? b8 : "-", hb ? "has profile files" : "no profile files");
		if (ha && hb && !pfs::same_dir(a, b))
		{
			snprintf(g_ploc.msg, sizeof(g_ploc.msg), "two different profile folders exist: %s (engine path) and %s (next to the game). The add-on never guesses: "
				"set profile_dir= in watchmen_menu.ini. Profile features are off.", a8, b8);
			wlog(lvl::warn, "Profile: %s", g_ploc.msg);
			return;
		}
		if (!ha && !hb)
		{
			// both profile files may have been deleted while the backups survived: accept an existing, empty folder
			const bool ea = ga && prof_empty_ok(a), eb = gb && prof_empty_ok(b);
			if (ea && eb && !pfs::same_dir(a, b))
			{
				snprintf(g_ploc.msg, sizeof(g_ploc.msg), "no profile file found, and two different empty profile folders exist: %s (engine path) and %s (next to the "
					"game). Set profile_dir= in watchmen_menu.ini. Profile features are off.", a8, b8);
				wlog(lvl::warn, "Profile: %s", g_ploc.msg);
				return;
			}
			if (!ea && !eb)
			{
				snprintf(g_ploc.msg, sizeof(g_ploc.msg), "no profile folder found yet (checked %s and %s). The game creates it at its first save; "
					"press 'Find the profile folder again' afterwards, or set profile_dir= in watchmen_menu.ini.", ga ? a8 : "(engine path unknown)", gb ? b8 : "?");
				wlog(lvl::info, "Profile: %s", g_ploc.msg);
				return;
			}
			wcscpy(pick, eb ? b : a);
			snprintf(how, sizeof(how), "(%s; the folder holds no profile file, backups exist)", eb ? "exe-relative path" : "engine path");
		}
		else
		{
			wcscpy(pick, ha ? a : b);
			snprintf(how, sizeof(how), "%s", ha && hb ? "(engine path and exe-relative path agree)" : ha ? "(engine path; the exe-relative path has no profile files)" :
				"(exe-relative path; the engine path has no profile files)");
		}
	}
	if (!pfs::backup_root_of(pick, g_ploc.root, MAX_PATH))
	{
		snprintf(g_ploc.msg, sizeof(g_ploc.msg), "the profile folder has no parent folder for the backups; profile features are off.");
		wlog(lvl::warn, "Profile: %s", g_ploc.msg);
		return;
	}
	wcscpy(g_ploc.dir, pick);
	pfs::w2u(g_ploc.dir, g_ploc.dir8, sizeof(g_ploc.dir8));
	pfs::w2u(g_ploc.root, g_ploc.root8, sizeof(g_ploc.root8));
	g_ploc.empty = !pfs::has_profile_file(g_ploc.dir);
	if (g_ploc.root2[0] && pfs::same_dir_name(g_ploc.root, g_ploc.root2))
	{
		g_ploc.root2[0] = 0;
		g_ploc.root2_8[0] = 0;
		snprintf(g_ploc.root2_msg, sizeof(g_ploc.root2_msg), "off (backup_copy_dir= is the backups folder next to the profile)");
	}
	wchar_t gd[MAX_PATH];
	if (prof_game_dir(gd, MAX_PATH))
	{
		const size_t gl = wcslen(gd);
		g_ploc.root_in_game = gl > 3 && !_wcsnicmp(g_ploc.root, gd, gl) && (g_ploc.root[gl] == L'\\' || g_ploc.root[gl] == 0);
	}
	g_ploc.ok = true;
	snprintf(g_ploc.msg, sizeof(g_ploc.msg), "%s %s", g_ploc.dir8, how);
	wlog(lvl::info, "Profile: %s %s. Backups go to %s%s; copies to %s.", g_ploc.dir8, how, g_ploc.root8, g_ploc.root_in_game ? " (inside the game folder)" : "",
		g_ploc.root2[0] ? g_ploc.root2_8 : g_ploc.root2_msg);
}

static const wchar_t *prof_root2() { return g_ploc.root2[0] ? g_ploc.root2 : nullptr; }

// ---------------------------------------------------------------- views for the panel (refreshed in 'present')
DiskView g_disk;
static ULONGLONG g_disk_at = 0;
std::vector<pfs::BackupInfo> g_blist;
uint32_t g_blist_bytes = 0;
bool g_blist_dirty = true;
int g_blist_more = 0;                      // backup folders not analysed (more than pfs::kMaxListed in a location)
pfs::Pending g_pend;
static ULONGLONG g_pend_at = 0;                  // last read of RESTORE_PENDING.txt (re-read every 2 s and after each change)
char g_pend_hold[400] = "";               // why the pending restore was not run by itself at this start ("" = not held)
int g_pend_hold_level = 1;

static void prof_read_disk()
{
	DiskView d;
	d.read = true;
	for (int i = 0; i < pfs::kFiles; ++i)
	{
		wchar_t p[MAX_PATH];
		if (!pfs::join(p, MAX_PATH, g_ploc.dir, pfs::kFileW[i]))
			continue;
		d.read_ok[i] = pfs::read_shared(p, d.b[i]);
		if (!d.b[i].present)
		{
			snprintf(d.parse[i], sizeof(d.parse[i]), "%s", d.read_ok[i] ? "missing" : "cannot be read");
			continue;
		}
		pfs::ft_text(d.b[i].mtime, d.mtime[i], sizeof(d.mtime[i]));
		d.parse_ok[i] = kpw::parse(d.b[i].d.data(), d.b[i].d.size(), pfs::kEntity[i], d.f[i], d.parse[i], sizeof(d.parse[i]));
		d.roundtrip[i] = d.parse_ok[i] && kpw::write(d.f[i]) == d.b[i].d;
		if (d.parse_ok[i] && !d.roundtrip[i])
			snprintf(d.parse[i], sizeof(d.parse[i]), "parses, but parse -> write does not give the same bytes");
		else if (d.parse_ok[i])
			snprintf(d.parse[i], sizeof(d.parse[i]), "ok");
	}
	if (d.roundtrip[0])
	{
		char why[160];
		d.prog_ok = kpw::decode_progress(d.f[0], d.g, why, sizeof(why));
		if (d.prog_ok)
			kpw::summary(d.g, d.summary, sizeof(d.summary));
		else
			snprintf(d.parse[0], sizeof(d.parse[0]), "%s", why);
	}
	g_disk = d;
	g_disk_at = GetTickCount64();
}

static void prof_refresh_lists()
{
	pfs::backup_list(g_ploc.root, g_blist, &g_blist_bytes, prof_root2(), &g_blist_more);
	g_blist_dirty = false;
}
static void prof_refresh_pending()
{
	pfs::pending_read(g_ploc.root, g_pend);
	if (!g_pend.armed)
		g_pend_hold[0] = 0;
	g_pend_at = GetTickCount64();
}

// ---------------------------------------------------------------- LevelProgressState in memory (spec 4.2)
typedef void(__fastcall *ListOp_fn)(void *ti, void *edx, int op, void *args);

// static layout items (independent of the values)
static bool prof_layout_static(const ProfGame &pg, char *why, size_t wn)
{
	static const uintptr_t tis[4] = { game::kTI_ListListInt, game::kTI_ListInt, game::kTI_ListListTruth, game::kTI_ListTruth };
	for (uintptr_t g : tis)
	{
		const uintptr_t ti = rdp(g);
		int32_t slots = 0;
		if (!ti || rdp(ti) != game::kListTypeVtbl || !rd(ti + 0x30, slots) || slots != 1)
			return snprintf(why, wn, "layout check failed: list type info 0x%08X", (unsigned)g), false;
	}
	if (rdp(game::kListTypeVtbl + game::kListOpSlot) != game::kListOp)
		return snprintf(why, wn, "layout check failed: ListType vtable slot 24 is not 0x504E0D"), false;
	int32_t ns = 0;
	const uintptr_t plm = members_of(rdp(game::kProjectLib));
	if (!plm || !rd(plm + game::kPL_NumSaveGameTypes, ns) || ns != 4)
		return snprintf(why, wn, "layout check failed: ProjectLib g_inumsavegametypes is %d, not 4", (int)ns), false;
	uint32_t id = 0;
	if (!pg.lps_e || !rd(pg.lps_e + game::kEnt_FragmentId, id) || id != game::kLpsId)
		return snprintf(why, wn, "layout check failed: LevelProgressState fragment id 0x%08X", (unsigned)id), false;
	if (!pg.set_e || !rd(pg.set_e + game::kEnt_FragmentId, id) || id != game::kSettingsId)
		return snprintf(why, wn, "layout check failed: SettingsState fragment id 0x%08X", (unsigned)id), false;
	return true;
}

// list object -> count (low 24 bits) and element array (1 slot per element, checked above: no type info read); a count above max
// fails; the array must be WRITABLE (the editor writes it later). 0.2.0-preview7 (MIN-8): a wrapper around script_list.h.
static bool pl_list(uintptr_t L, uint32_t max, uint32_t &count, uintptr_t &arr)
{
	GlobalMem g;
	return slist::span(g, L, 0, slist::Bound::fail_over(max), true, count, arr);
}

struct LpsPtrs
{
	uintptr_t m = 0;
	uintptr_t complete[4] = {}, lastcp_arr = 0;
	std::vector<uintptr_t> tut;
	uintptr_t abil[2][2] = {};
};

static bool lps_read(const ProfGame &pg, kpw::Progress &g, LpsPtrs &p, char *why, size_t wn)
{
	g = kpw::Progress();
	p = LpsPtrs();
	p.m = members_of(pg.lps_e);
	if (!p.m)
		return snprintf(why, wn, "LevelProgressState not found"), false;
	if (!rd(p.m + game::kLPS_Debug, g.debugprint))
		return snprintf(why, wn, "cannot read LevelProgressState"), false;
	uint32_t c = 0;
	uintptr_t a = 0;
	// m_blevelcompletelist: 4 inner lists
	if (!pl_list(rdp(p.m + game::kLPS_Complete), 16, c, a) || c != 4)
		return snprintf(why, wn, "layout check failed: m_blevelcompletelist has %u lists, not 4", (unsigned)c), false;
	for (int t = 0; t < 4; ++t)
	{
		uint32_t ci;
		uintptr_t ai;
		p.complete[t] = *reinterpret_cast<const uint32_t *>(a + 4 * t);
		if (!pl_list(p.complete[t], 256, ci, ai))
			return snprintf(why, wn, "layout check failed: completed-levels list %d", t), false;
		std::vector<int32_t> v;
		for (uint32_t i = 0; i < ci; ++i)
			v.push_back(*reinterpret_cast<const int32_t *>(ai + 4 * i));
		g.complete.push_back(v);
	}
	if (!pl_list(rdp(p.m + game::kLPS_LastCheckpoint), 16, c, a) || c != 4)
		return snprintf(why, wn, "layout check failed: m_ilastcheckpoint has %u entries, not 4", (unsigned)c), false;
	p.lastcp_arr = a;
	for (int t = 0; t < 4; ++t)
		g.lastcp.push_back(*reinterpret_cast<const int32_t *>(a + 4 * t));
	for (int k = 0; k < 4; ++k)
		if (!rd(p.m + game::kLPS_Counters + 4 * k, g.counters[k]))
			return snprintf(why, wn, "cannot read the counters"), false;
	if (!pl_list(rdp(p.m + game::kLPS_Tutorials), 3, c, a))
		return snprintf(why, wn, "layout check failed: m_itutorialsseenlistlist (more than 3 lists?)"), false;
	for (uint32_t t = 0; t < c; ++t)
	{
		uint32_t ci;
		uintptr_t ai;
		const uintptr_t L = *reinterpret_cast<const uint32_t *>(a + 4 * t);
		if (!pl_list(L, 256, ci, ai))
			return snprintf(why, wn, "layout check failed: tutorial list %u", (unsigned)t), false;
		p.tut.push_back(L);
		std::vector<int32_t> v;
		for (uint32_t i = 0; i < ci; ++i)
			v.push_back(*reinterpret_cast<const int32_t *>(ai + 4 * i));
		g.tutorials.push_back(v);
	}
	for (int l = 0; l < 2; ++l)
	{
		if (!pl_list(rdp(p.m + (l ? game::kLPS_Abil2 : game::kLPS_Abil)), 16, c, a) || c != 2)
			return snprintf(why, wn, "layout check failed: ability list %d has %u heroes, not 2", l, (unsigned)c), false;
		for (int h = 0; h < 2; ++h)
		{
			uint32_t ci;
			uintptr_t ai;
			const uintptr_t L = *reinterpret_cast<const uint32_t *>(a + 4 * h);
			if (!pl_list(L, 64, ci, ai) || ci != 42)
				return snprintf(why, wn, "layout check failed: ability list %d hero %d has %u slots, not 42", l, h, (unsigned)ci), false;
			p.abil[l][h] = ai;
			std::vector<uint8_t> v;
			for (uint32_t i = 0; i < ci; ++i)
			{
				const uint32_t x = *reinterpret_cast<const uint32_t *>(ai + 4 * i);
				if (x > 1)
					return snprintf(why, wn, "layout check failed: ability flag value %u", (unsigned)x), false;
				v.push_back((uint8_t)x);
			}
			g.abil[l].push_back(v);
		}
	}
	return true;
}

// SettingsState scalars +0x04..+0x3C and the three list counts (restore verification, spec 3.5 step 5)
struct SetScalars { uint32_t w[game::kSS_ScalarCount]; uint32_t counts[3]; };
static bool settings_mem(const ProfGame &pg, SetScalars &o)
{
	const uintptr_t m = members_of(pg.set_e);
	if (!m)
		return false;
	for (uint32_t i = 0; i < game::kSS_ScalarCount; ++i)
		if (!rd(m + game::kSS_FirstScalar + 4 * i, o.w[i]))
			return false;
	static const uint32_t lists[3] = { game::kSS_ButtonMap, game::kSS_CamH, game::kSS_CamV };
	for (int k = 0; k < 3; ++k)
	{
		uint32_t raw = 0;
		const uintptr_t L = rdp(m + lists[k]);
		if (!L || !rd(L + game::kListCount, raw))
			return false;
		o.counts[k] = raw & 0xFFFFFF;
	}
	return true;
}
static bool settings_file(const kpw::File &f, SetScalars &o)
{
	// records 1..15 are the 15 scalars in member order; 18 / 20 / 21 the lists (kpw::kSettingsProps order)
	for (int k = 1; k <= 15; ++k)
	{
		const int at = kpw::find(f, k);
		if (at < 0)
			return false;
		o.w[k - 1] = f.recs[at].w[0];
	}
	static const int lists[3] = { 18, 20, 21 };
	for (int k = 0; k < 3; ++k)
	{
		const int at = kpw::find(f, lists[k]);
		if (at < 0)
			return false;
		o.counts[k] = f.recs[at].w[0];
	}
	return true;
}

// ability id cross-check (spec 4.3 c): ProjectLib +0x7C g_eabilitylistlist, element slot -> S, [S+4] -> F, [F+0] = id
bool g_abil_ids_ok = true;
char g_abil_note[300] = "";
static void prof_check_ability_ids()
{
	g_abil_ids_ok = true;
	g_abil_note[0] = 0;
	const uintptr_t plm = members_of(rdp(game::kProjectLib));
	uint32_t c = 0;
	uintptr_t a = 0;
	if (!plm || !pl_list(rdp(plm + game::kPL_AbilityListList), 8, c, a))
	{
		g_abil_ids_ok = false;
		snprintf(g_abil_note, sizeof(g_abil_note), "the game's ability list cannot be read: pickup editing is off");
		return;
	}
	if (c == 0)
	{
		snprintf(g_abil_note, sizeof(g_abil_note), "the game's ability list is empty at the main menu: the built-in slot table is used");
		return;
	}
	char ids[160] = "";
	int len = 0;
	for (int h = 0; h < 2 && h < (int)c; ++h)
	{
		uint32_t ci;
		uintptr_t ai;
		if (!pl_list(*reinterpret_cast<const uint32_t *>(a + 4 * h), 64, ci, ai) || ci < 22)
		{
			g_abil_ids_ok = false;
			snprintf(g_abil_note, sizeof(g_abil_note), "the game's ability list for hero %d is not as expected: pickup editing is off", h);
			return;
		}
		for (int k = 0; k < 6; ++k)
		{
			const uintptr_t S = *reinterpret_cast<const uint32_t *>(ai + 4 * kpw::pickup_slot(h, k));
			const uintptr_t F = S ? rdp(S + 4) : 0;
			int32_t id = -1;
			if (!F || !rd(F, id))
				id = -1;
			if (id != 16 + k)
				g_abil_ids_ok = false;
			if (len >= 0 && (size_t)len < sizeof(ids))
				len += snprintf(ids + len, sizeof(ids) - len, "%s%d", (h || k) ? "," : "", (int)id);
		}
	}
	if (!g_abil_ids_ok)
		snprintf(g_abil_note, sizeof(g_abil_note), "the game's pickup slots hold ability ids %s, expected 16..21 for both heroes: pickup editing is off", ids);
}

static void list_op(uintptr_t ti_global, int op, uint32_t *args)
{
	reinterpret_cast<ListOp_fn>(game::kListOp)(reinterpret_cast<void *>(rdp(ti_global)), nullptr, op, args);
}

// moves memory from model 'from' (what it holds now) to model 'to' (spec 4.3 apply rules). Only in-place element
// writes and the game's own list ops 3 (clear) / 9 (push_back). Counts of the outer lists never change.
static bool lps_write(const LpsPtrs &p, const kpw::Progress &from, const kpw::Progress &to, int &ops, char *why, size_t wn)
{
	ops = 0;
	for (int t = 0; t < 4; ++t)
	{
		const std::vector<int32_t> &a = from.complete[t], &b = to.complete[t];
		if (a == b)
			continue;
		const bool prefix = b.size() >= a.size() && std::equal(a.begin(), a.end(), b.begin());
		uint32_t args[2];
		size_t start = a.size();
		if (!prefix)
		{
			args[0] = (uint32_t)p.complete[t];
			list_op(game::kTI_ListInt, game::kListOpClear, args);
			++ops;
			start = 0;
		}
		for (size_t i = start; i < b.size(); ++i)
		{
			args[0] = (uint32_t)b[i];
			args[1] = (uint32_t)p.complete[t];
			list_op(game::kTI_ListInt, game::kListOpPushBack, args);
			++ops;
		}
	}
	for (int t = 0; t < 4; ++t)
		if (from.lastcp[t] != to.lastcp[t] && !wr<int32_t>(p.lastcp_arr + 4 * t, to.lastcp[t]))
			return snprintf(why, wn, "cannot write m_ilastcheckpoint"), false;
	for (int k = 0; k < 4; ++k)
		if (from.counters[k] != to.counters[k] && !wr<int32_t>(p.m + game::kLPS_Counters + 4 * k, to.counters[k]))
			return snprintf(why, wn, "cannot write a counter"), false;
	for (size_t i = 0; i < from.tutorials.size() && i < to.tutorials.size() && i < p.tut.size(); ++i)
	{
		if (from.tutorials[i] == to.tutorials[i])
			continue;
		uint32_t args[2] = { (uint32_t)p.tut[i], 0 };
		list_op(game::kTI_ListInt, game::kListOpClear, args);
		++ops;
		for (int32_t v : to.tutorials[i])
		{
			args[0] = (uint32_t)v;
			args[1] = (uint32_t)p.tut[i];
			list_op(game::kTI_ListInt, game::kListOpPushBack, args);
			++ops;
		}
	}
	for (int l = 0; l < 2; ++l)
		for (int h = 0; h < 2; ++h)
			for (int s = 0; s < 42; ++s)
				if (from.abil[l][h][s] != to.abil[l][h][s] && !wr<uint32_t>(p.abil[l][h] + 4 * s, to.abil[l][h][s] ? 1u : 0u))
					return snprintf(why, wn, "cannot write an ability flag"), false;
	return true;
}

// ---------------------------------------------------------------- post-update queue part (EngKind::profile)
enum ProfEngOp { PE_APPLY = 1, PE_REVERT = 2, PE_LOAD = 3, PE_REAPPLY = 4 };
struct ProfEngRes
{
	volatile LONG done = 0;
	int op = 0;
	bool ok = false;
	bool reverted = false;
	uint8_t ret = 0;
	int32_t op_after = -1, lastsave_after = -2;
	int list_ops = 0;
	char why[240] = "";
};
static ProfEngRes g_peng;

// the job (present) owns these while an apply runs; the post-update callback reads them (same thread)
static kpw::Progress g_peng_base, g_peng_edit;

static void prof_eng_finish(int op, bool ok, const char *why)
{
	g_peng.op = op;
	g_peng.ok = ok;
	snprintf(g_peng.why, sizeof(g_peng.why), "%s", why ? why : "");
	InterlockedExchange(&g_peng.done, 1);
}

void prof_eng_run(const EngReq &r, bool expired)
{
	g_peng.reverted = false;
	g_peng.ret = 0;
	g_peng.op_after = -1;
	g_peng.lastsave_after = -2;
	g_peng.list_ops = 0;
	const int op = r.prof_op;
	if (expired)
		return prof_eng_finish(op, false, "expired: the game did not update for 2 s (minimised?)");
	Status s;
	read_status(s);
	ProfGame pg;
	prof_classify(s, pg);
	char why[240] = "";
	if (op == PE_LOAD || op == PE_REAPPLY)
	{
		if (pg.state != PS_S1)
			return prof_eng_finish(op, false, pg.why[0] ? pg.why : "not in the main menu");
		int32_t type = r.prof_arg;
		g_peng.ret = sbh()(reinterpret_cast<void *>(pg.gsc_e), nullptr, op == PE_LOAD ? game::kHashCommandLoad : game::kHashReapplySettings,
			op == PE_LOAD ? &type : nullptr);
		rd(pg.pc_m + game::kPC_CurrentOp, g_peng.op_after);
		rd(pg.pc_m + game::kPC_LastSaveType, g_peng.lastsave_after);
		return prof_eng_finish(op, true, "");
	}
	// PE_APPLY / PE_REVERT (spec 4.5 steps 3-5 / 7)
	if (pg.state != PS_S1)
		return prof_eng_finish(op, false, pg.why[0] ? pg.why : "not in the main menu");
	if (op == PE_APPLY && pg.oom != 0)
		return prof_eng_finish(op, false, "the game reports out of memory for saves (m_tisoutofmemory): it would not save");
	if (op == PE_APPLY && pg.owned == 0)
		return prof_eng_finish(op, false, "the loaded progress is not marked as the signed-in user's: the game would not save");
	if (!prof_layout_static(pg, why, sizeof(why)))
		return prof_eng_finish(op, false, why);
	kpw::Progress cur;
	LpsPtrs p;
	if (!lps_read(pg, cur, p, why, sizeof(why)))
		return prof_eng_finish(op, false, why);
	const kpw::Progress &from = op == PE_APPLY ? g_peng_base : g_peng_edit;
	const kpw::Progress &to = op == PE_APPLY ? g_peng_edit : g_peng_base;
	if (!kpw::equal(cur, from))
	{
		snprintf(why, sizeof(why), "the profile in memory changed (%s); review again", kpw::first_difference(cur, from));
		return prof_eng_finish(op, false, why);
	}
	int ops = 0;
	bool wrote = lps_write(p, from, to, ops, why, sizeof(why));
	g_peng.list_ops = ops;
	kpw::Progress after;
	LpsPtrs p2;
	const bool back = wrote && lps_read(pg, after, p2, why, sizeof(why)) && kpw::equal(after, to);
	if (!back)
	{
		// put memory back to 'from' (whatever was applied), then report
		char w2[200] = "";
		kpw::Progress now;
		LpsPtrs p3;
		int ops2 = 0;
		const bool reverted = lps_read(pg, now, p3, w2, sizeof(w2)) && lps_write(p3, now, from, ops2, w2, sizeof(w2)) &&
			lps_read(pg, now, p3, w2, sizeof(w2)) && kpw::equal(now, from);
		g_peng.reverted = reverted;
		char m[240];
		snprintf(m, sizeof(m), "memory did not read back as written (%s); %s", why[0] ? why : kpw::first_difference(after, to),
			reverted ? "memory put back" : "memory could NOT be put back");
		return prof_eng_finish(op, false, m);
	}
	if (op == PE_APPLY)
	{
		int32_t one = 1;
		g_peng.ret = sbh()(reinterpret_cast<void *>(pg.gsc_e), nullptr, game::kHashCommandSave, &one);
		rd(pg.pc_m + game::kPC_CurrentOp, g_peng.op_after);
		rd(pg.pc_m + game::kPC_LastSaveType, g_peng.lastsave_after);
	}
	prof_eng_finish(op, true, "");
}

static bool prof_eng_push(int op, int32_t arg)
{
	EngReq r = {};
	r.kind = EngKind::profile;
	r.deadline = GetTickCount64() + 2000;
	r.prof_op = op;
	r.prof_arg = arg;
	snprintf(r.label, sizeof(r.label), "profile");
	InterlockedExchange(&g_peng.done, 0);
	return eng_push(r);
}

// ---------------------------------------------------------------- jobs (present)
enum class PJ { none, backup, restore, apply_a, apply_b };
struct ProfJob
{
	PJ kind = PJ::none;
	int phase = 0;
	ULONGLONG t0 = 0, until = 0, next_try = 0;
	int frames = 0, frames2 = 0;
	char reason[32] = "";
	bool dedupe = false;
	char backup[128] = "";
	int mask = 0;
	bool allow_raw = false;
	bool from_pending = false;
	kpw::Progress want;            // restore: the backup's PROGRESS model (verification)
	bool want_ok = false;
	SetScalars want_set = {};
	bool want_set_ok = false;
	int load_type = -1;            // restore at the main menu: the file being re-read now
	int done_mask = 0;
	int lframes[2] = { -1, -1 };
	int nlines = 0;
	char lines[40][160] = {};
	bool abil_changed = false;
	char before[128] = "";
	int save_frames = 0;
	bool noop = false;             // "let the game save without changes" (PC test step 4)
	char pre_sha[65] = "";         // PROGRESS.kpw before the game's save
	FILETIME pre_mtime = {};       // and its last write time (a byte-identical save still changes it)
	bool unseen = false;           // the save was found by the file, not by _icurrentoperation 1 (review fix)
	int revert_kind = 0;           // why memory is put back: 0 no save started, 1 the save started but wrote nothing
};
static ProfJob g_job;
char g_prof_msg[900] = "";
int g_prof_msg_level = 0;                 // 0 normal, 1 yellow, 2 red
char g_prof_offer[128] = "";              // a backup the panel offers to restore after a failed apply
static bool g_prof_session_done = false;         // the auto-session backup was decided this process
static bool g_prof_pending_tried = false;        // the pending restore was attempted at the title this process

static void prof_msg(int level, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static void prof_msg(int level, const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	vsnprintf(g_prof_msg, sizeof(g_prof_msg), fmt, a);
	va_end(a);
	g_prof_msg_level = level;
	wlog(level == 2 ? lvl::error : level == 1 ? lvl::warn : lvl::info, "%s", g_prof_msg);
}

bool prof_busy() { return g_job.kind != PJ::none; }

static void prof_job_end()
{
	g_job.kind = PJ::none;
	g_blist_dirty = true;
	g_pend_at = 0;  // re-read RESTORE_PENDING.txt
	g_disk_at = 0;  // re-read the files at the next refresh
}

// removes RESTORE_PENDING.txt (retried); on failure appends why to 'out' and returns false
static bool prof_pending_clear(char *out, size_t on)
{
	DWORD e = 0;
	if (pfs::pending_clear(g_ploc.root, &e))
	{
		g_pend_hold[0] = 0;
		g_pend_at = 0;
		return true;
	}
	g_pend_at = 0;
	if (out && on)
		snprintf(out, on, " RESTORE_PENDING.txt could NOT be removed (Win32 error %lu%s): press 'Cancel the pending restore', or delete it in %s with the game "
			"closed. At the next start the add-on does not restore over newer progress by itself; it asks first.", e,
			e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED ? ", another program holds it" : "", g_ploc.root8);
	return false;
}

static void prof_start_backup(const char *reason, bool dedupe)
{
	g_job = ProfJob();
	g_job.kind = PJ::backup;
	g_job.t0 = GetTickCount64();
	snprintf(g_job.reason, sizeof(g_job.reason), "%s", reason);
	g_job.dedupe = dedupe;
}

// the copy of a backup to read (next to the profile, or the second location)
int prof_find_backup(const char *name, bool allow_raw, pfs::BackupInfo &b, wchar_t *dir, size_t dn)
{
	wchar_t wn[128];
	pfs::u2w(name, wn, 128);
	return pfs::backup_find(g_ploc.root, prof_root2(), wn, allow_raw, b, dir, dn);
}

// the backup's PROGRESS model and SETTINGS scalars, for the main-menu verification
static void prof_load_want(const char *name)
{
	g_job.want_ok = g_job.want_set_ok = false;
	wchar_t dir[MAX_PATH], fp[MAX_PATH];
	pfs::BackupInfo bi;
	prof_find_backup(name, true, bi, dir, MAX_PATH);
	if (!dir[0])
		return;
	for (int i = 0; i < pfs::kFiles; ++i)
	{
		pfs::Blob b;
		kpw::File f;
		char why[160];
		if (!pfs::join(fp, MAX_PATH, dir, pfs::kFileW[i]) || !pfs::read_shared(fp, b) || !b.present ||
			!kpw::parse(b.d.data(), b.d.size(), pfs::kEntity[i], f, why, sizeof(why)))
			continue;
		if (i == 0)
			g_job.want_ok = kpw::decode_progress(f, g_job.want, why, sizeof(why));
		else
			g_job.want_set_ok = settings_file(f, g_job.want_set);
	}
}

static void prof_start_restore(const char *name, int mask, bool allow_raw, bool from_pending)
{
	g_job = ProfJob();
	g_job.kind = PJ::restore;
	g_job.t0 = GetTickCount64();
	snprintf(g_job.backup, sizeof(g_job.backup), "%s", name);
	g_job.mask = mask & pfs::M_BOTH;
	g_job.allow_raw = allow_raw;
	g_job.from_pending = from_pending;
}

// wait for idle: true = go on now; false = keep waiting (or the job was ended with a message)
static bool prof_wait_idle(const ProfGame &pg, const char *what)
{
	const ULONGLONG now = GetTickCount64();
	if (pg.idle && now >= g_job.next_try)
		return true;
	if (now - g_job.t0 > 10000)
	{
		prof_msg(1, "%s: the game is saving or loading the profile; try again.", what);
		prof_job_end();
	}
	return false;
}

// build 10 (build-8 review leftover): the duplicate check, the backup folder and the copy to the second location run on
// one add-on worker thread. The game thread reads the two profile files (backup_read) while the game is idle, as before;
// the worker gets those bytes and never opens the profile files (backup_store). The job stays busy until the worker is
// done, so nothing else (restore, editor) starts meanwhile.
struct BackupWork
{
	pfs::BackupSource bs;
	pfs::CreateResult cr;
	wchar_t profile[MAX_PATH] = L"", root[MAX_PATH] = L"", root2[MAX_PATH] = L"";
	char reason[32] = "", game_state[96] = "";
	bool dedupe = false;
	bool ok = false;
	char why[400] = "";
};
static BackupWork *g_bw = nullptr;
static HANDLE g_bw_thread = nullptr;
static volatile LONG g_bw_state = 0;   // 0 idle, 1 running, 2 finished (result not taken yet)
static volatile LONG g_bw_cancel = 0;  // AddonUninit: no new retry
#ifdef WM_SELFTEST
static volatile LONG g_test_bw_hold = 0; // offline test: the worker waits before it starts while this is 1
extern "C" __declspec(dllexport) void wm_test_backup_hold(int on) { InterlockedExchange(&g_test_bw_hold, on ? 1 : 0); }
// offline test: 1 (the test build's default) = the game thread waits for the worker in the frame that started it, so the
// older checks see the result in that frame as before; the worker still does the work on its own thread. 0 = as released.
static volatile LONG g_test_bw_sync = 1;
extern "C" __declspec(dllexport) void wm_test_backup_sync(int on) { InterlockedExchange(&g_test_bw_sync, on ? 1 : 0); }
extern "C" __declspec(dllexport) int wm_test_backup_state() { return (int)InterlockedCompareExchange(&g_bw_state, 0, 0); }
extern "C" __declspec(dllexport) int wm_test_prof_busy() { return prof_busy() ? 1 : 0; }
#endif

static void backup_work_run(BackupWork &w)
{
	const ULONGLONG t0 = GetTickCount64();
	for (;;)
	{
		w.ok = pfs::backup_store(w.profile, w.root, w.reason, WM_VERSION, w.game_state, w.dedupe, w.bs, w.cr, w.why, sizeof(w.why),
			w.root2[0] ? w.root2 : nullptr);
		// something holds a file or folder (an indexer, an antivirus): retry every 250 ms for up to 10 s, as before
		if (w.ok || !strstr(w.why, "in use") || GetTickCount64() - t0 >= 10000 || InterlockedCompareExchange(&g_bw_cancel, 0, 0))
			return;
		Sleep(250);
	}
}

static DWORD WINAPI backup_proc(LPVOID)
{
	const BOOL bg = SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // low CPU and disk priority
#ifdef WM_SELFTEST
	while (InterlockedCompareExchange(&g_test_bw_hold, 0, 0) && !InterlockedCompareExchange(&g_bw_cancel, 0, 0))
		Sleep(10);
#endif
	backup_work_run(*g_bw);
	if (bg)
		SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
	InterlockedExchange(&g_bw_state, 2); // full barrier: the result is complete before the game thread sees state 2
	return 0;
}

// AddonUninit: let a running backup finish (5 s at most; the DLL is pinned, so a late finish is harmless)
void prof_backup_stop()
{
	InterlockedExchange(&g_bw_cancel, 1);
	if (!g_bw_thread)
		return;
	if (WaitForSingleObject(g_bw_thread, 5000) == WAIT_OBJECT_0)
	{
		CloseHandle(g_bw_thread);
		g_bw_thread = nullptr;
	}
}

static void prof_backup_report(const pfs::CreateResult &cr, bool ok, const char *why)
{
	if (!ok)
	{
		if (cr.empty)
			prof_msg(strcmp(g_job.reason, "auto-session") ? 1 : 0, "Backup (%s): nothing to back up, the profile folder holds no PROGRESS.kpw or SETTINGS.kpw.",
				g_job.reason);
		else
			prof_msg(2, "Backup (%s) FAILED: %s", g_job.reason, why);
		return prof_job_end();
	}
	char copy[400] = "";
	if (cr.copy_tried && !cr.copy_ok)
		snprintf(copy, sizeof(copy), " The copy in %s FAILED: %s.", g_ploc.root2_8, cr.copy_why);
	if (cr.skipped)
		prof_msg(0, "Backup skipped: profile unchanged since %s.", cr.folder);
	else
		prof_msg(copy[0] ? 1 : 0, "Backup: %s (%s) PROGRESS %.8s.. SETTINGS %.8s.. %s.%s%s", cr.folder, g_job.reason, cr.present[0] ? cr.sha[0] : "absent",
			cr.present[1] ? cr.sha[1] : "absent", cr.parse_ok[0] && (cr.parse_ok[1] || !cr.present[1]) ? "ok" : "(a file does not parse: kept raw)",
			cr.copy_ok ? " Copy: " : "", cr.copy_ok ? g_ploc.root2_8 : copy);
	prof_job_end();
}

static void prof_job_backup(const ProfGame &pg)
{
	if (g_job.phase == 1) // the worker has the job
	{
		if (InterlockedCompareExchange(&g_bw_state, 0, 0) != 2)
			return;
		if (g_bw_thread)
		{
			WaitForSingleObject(g_bw_thread, INFINITE); // it has finished its work; this only waits for the thread's exit
			CloseHandle(g_bw_thread);
			g_bw_thread = nullptr;
		}
		InterlockedExchange(&g_bw_state, 0);
		BackupWork *w = g_bw;
		g_bw = nullptr;
		prof_backup_report(w->cr, w->ok, w->why);
		delete w;
		return;
	}
	if (!prof_wait_idle(pg, "Backup"))
		return;
	BackupWork *w = new BackupWork();
	char why[400];
	if (!pfs::backup_read(g_ploc.dir, w->bs, w->cr, why, sizeof(why)))
	{
		const pfs::CreateResult cr = w->cr;
		delete w;
		if (strstr(why, "in use") && GetTickCount64() - g_job.t0 < 10000)
		{
			g_job.next_try = GetTickCount64() + 250; // something holds the file: retry every 250 ms for up to 10 s
			return;
		}
		return prof_backup_report(cr, false, why);
	}
	wcsncpy(w->profile, g_ploc.dir, MAX_PATH - 1);
	wcsncpy(w->root, g_ploc.root, MAX_PATH - 1);
	if (prof_root2())
		wcsncpy(w->root2, prof_root2(), MAX_PATH - 1);
	snprintf(w->reason, sizeof(w->reason), "%s", g_job.reason);
	snprintf(w->game_state, sizeof(w->game_state), "%s", pg.label);
	w->dedupe = g_job.dedupe;
	if (g_bw_thread) // an earlier worker that finished but was never collected (a reload): its result is gone with that job
	{
		WaitForSingleObject(g_bw_thread, INFINITE);
		CloseHandle(g_bw_thread);
		g_bw_thread = nullptr;
	}
	InterlockedExchange(&g_bw_cancel, 0);
	g_bw = w;
	InterlockedExchange(&g_bw_state, 1);
	g_bw_thread = CreateThread(nullptr, 0, &backup_proc, nullptr, 0, nullptr);
	if (!g_bw_thread)
	{
		// no thread: the work runs here, as before build 10
		wlog(lvl::warn, "Backup: the worker thread could not start (Win32 error %lu); the backup runs on the game thread.", GetLastError());
		backup_work_run(*w);
		InterlockedExchange(&g_bw_state, 2);
	}
	g_job.phase = 1;
#ifdef WM_SELFTEST
	if (g_bw_thread && InterlockedCompareExchange(&g_test_bw_sync, 0, 0))
		while (InterlockedCompareExchange(&g_bw_state, 0, 0) != 2)
			Sleep(1);
#endif
	if (InterlockedCompareExchange(&g_bw_state, 0, 0) == 2)
		prof_job_backup(pg); // collect at once (no thread, or the offline test's synchronous mode)
}

static void prof_restore_unverified(const char *what)
{
	prof_msg(2, "Restore NOT verified: %s. The files are restored on disk, but the game did not re-read them. Quit now with the game's own Quit "
		"(it does not save); do not start a level or change settings. At the next start the add-on finishes the restore before the game reads the profile "
		"(it asks first if the profile changed meanwhile).", what);
	prof_job_end();
}

// the current state of the chosen profile files ("absent" / sha256); false if one cannot be read
static bool prof_file_tags(char (*tags)[65], char *why, size_t wn)
{
	for (int i = 0; i < pfs::kFiles; ++i)
		if (!pfs::file_tag(g_ploc.dir, i, tags[i]))
			return snprintf(why, wn, "%s cannot be read", pfs::kFile8[i]), false;
	return true;
}

// SettingsState after the game's load vs the backup's SETTINGS.kpw. GameStateCtrl.StateLoad (0x74FA94, PC) sets
// +0x30 (mouse) and +0x38 (keyboard camera) sensitivity from 0 to 5 and recomputes +0x34 / +0x3C from them [code]:
// the expected values are normalised the same way and the two recomputed values are not compared (review fix).
static bool prof_settings_equal(const SetScalars &mem, const SetScalars &want)
{
	for (uint32_t i = 0; i < game::kSS_ScalarCount; ++i)
	{
		const uint32_t off = game::kSS_FirstScalar + 4 * i;
		if (off == 0x34 || off == 0x3C)
			continue;
		uint32_t w = want.w[i];
		if ((off == 0x30 || off == 0x38) && w == 0)
			w = 5;
		if (mem.w[i] != w)
			return false;
	}
	return memcmp(mem.counts, want.counts, sizeof(mem.counts)) == 0;
}

static void prof_job_restore(const Status &s, const ProfGame &pg)
{
	ProfJob &j = g_job;
	const ULONGLONG now = GetTickCount64();
	if (j.phase == 0)
	{
		if (!prof_wait_idle(pg, "Restore"))
			return;
		if (pg.state == PS_S2)
		{
			prof_msg(1, "Restore refused: %s. Restore works at the title screen or the main menu. Quit to the main menu first, or use 'Restore at next start'.",
				pg.why[0] ? pg.why : "not at the title screen or the main menu");
			return prof_job_end();
		}
		if (pg.state == PS_S1 && !g_feat_prof_eng_ok)
		{
			prof_msg(1, "Restore at the main menu is unavailable (the post-update queue cannot be installed: %s). Use 'Restore at next start'.", g_tp_feat_msg);
			return prof_job_end();
		}
		pfs::BackupInfo b;
		prof_find_backup(j.backup, j.allow_raw, b, nullptr, 0);
		char why[600];
		if (pg.state == PS_S1)
		{
			// step 1: arm the pending restore first (it stays armed until memory is verified), with the profile files as
			// they are now (before the replace): at the next start it then runs by itself only if they are unchanged
			pfs::Pending p;
			snprintf(p.backup, sizeof(p.backup), "%s", j.backup);
			p.mask = j.mask;
			p.allow_raw = j.allow_raw;
			for (int i = 0; i < pfs::kFiles; ++i)
				snprintf(p.sha[i], 65, "%s", b.f[i].sha);
			if (!prof_file_tags(p.pre, why, sizeof(why)))
			{
				prof_msg(2, "Restore refused: %s; nothing was changed.", why);
				return prof_job_end();
			}
			if (!pfs::pending_write(g_ploc.root, p, why, sizeof(why)))
			{
				prof_msg(2, "Restore refused: the restore marker could not be written (%s); nothing was changed.", why);
				return prof_job_end();
			}
		}
		else if (j.from_pending)
		{
			// title screen, from the marker: count this attempt in the marker BEFORE anything is replaced, so a crash at
			// Press Start (or a restore that keeps failing) is never repeated by itself at the next start
			pfs::Pending p;
			if (!pfs::pending_read(g_ploc.root, p))
			{
				prof_msg(1, "Pending restore: RESTORE_PENDING.txt is gone (cancelled meanwhile?); nothing was changed.");
				return prof_job_end();
			}
			++p.attempts;
			if (!pfs::pending_write(g_ploc.root, p, why, sizeof(why)))
			{
				prof_msg(2, "Pending restore of %s NOT run: RESTORE_PENDING.txt could not be updated (%s); nothing was changed.", j.backup, why);
				return prof_job_end();
			}
		}
		pfs::RestoreResult rr;
		const bool ok = pfs::restore_with_backup(g_ploc.dir, g_ploc.root, j.backup, j.mask, j.allow_raw, WM_VERSION, pg.label, rr, why, sizeof(why), prof_root2());
		if (!ok)
		{
			// nothing replaced: disarm the marker armed above; a file already replaced (also when its read-back could not be
			// verified): keep it armed (the game has not re-read the profile, so the next start finishes the restore first)
			const bool partial = rr.replaced[0] || rr.replaced[1];
			char clr[500] = "";
			if (pg.state == PS_S1 && !j.from_pending && !partial)
				prof_pending_clear(clr, sizeof(clr));
			if (pg.state == PS_S1 && partial)
				prof_msg(2, "Restore of %s FAILED half-way: %s %s on disk WAS replaced, the game has not re-read it. Quit now with the game's own Quit (it does "
					"not save); do not start a level or change settings. At the next start the add-on finishes the restore before the game reads the profile.",
					j.backup, why, rr.replaced[0] && rr.replaced[1] ? "PROGRESS.kpw and SETTINGS.kpw" : rr.replaced[0] ? "PROGRESS.kpw" : "SETTINGS.kpw");
			else if (partial)
				prof_msg(2, "Restore of %s FAILED half-way: %s %s WAS replaced. Check the files before you press Start, or restore %s.", j.backup, why,
					rr.replaced[0] ? "PROGRESS.kpw" : "SETTINGS.kpw", rr.before);
			else
				prof_msg(2, "Restore of %s FAILED: %s%s", j.backup, why, clr);
			if (j.from_pending || (pg.state == PS_S1 && partial))
				wlog(lvl::warn, "Profile: the pending restore stays armed; cancel it in the Profile section if the backup is no longer wanted.");
			return prof_job_end();
		}
		snprintf(j.before, sizeof(j.before), "%s", rr.before);
		j.done_mask = (rr.replaced[0] ? pfs::M_PROGRESS : 0) | (rr.replaced[1] ? pfs::M_SETTINGS : 0);
		if (pg.state == PS_S0)
		{
			char clr[500] = "";
			const bool cleared = !j.from_pending || prof_pending_clear(clr, sizeof(clr));
			prof_msg(cleared ? 0 : 2, "Restore (title screen, profile not read yet): %s%s%s replaced from %s%s; the game reads them when Start is pressed. Backup of the "
				"previous files: %s. %s%s", rr.replaced[0] ? "PROGRESS.kpw " : "", rr.replaced[0] && rr.replaced[1] ? "and " : "", rr.replaced[1] ? "SETTINGS.kpw " : "",
				j.backup, rr.from_root ? " (the copy in the second location)" : "", rr.before, rr.note, clr);
			return prof_job_end();
		}
		wlog(lvl::info, "Restore (main menu): files replaced from %s (backup of the previous files: %s); asking the game to re-read them.", j.backup, rr.before);
		prof_load_want(j.backup);
		j.phase = 1;
	}
	if (j.phase == 1)
	{
		// next file to re-read: SETTINGS (0) first, then PROGRESS (1)
		int next = -1;
		if ((j.done_mask & pfs::M_SETTINGS) && j.load_type < 0)
			next = 0;
		else if ((j.done_mask & pfs::M_PROGRESS) && j.load_type < 1)
			next = 1;
		if (next < 0)
			j.phase = 4;
		else
		{
			if (!pg.idle || pg.state != PS_S1)
				return prof_restore_unverified(pg.why[0] ? pg.why : "the game left the main menu");
			j.load_type = next;
			if (!prof_eng_push(PE_LOAD, next))
				return prof_restore_unverified("the post-update queue is not available");
			j.phase = 2;
			j.frames = 0;
			j.until = now + 10000;
			return;
		}
	}
	if (j.phase == 2) // wait for the send, then for _icurrentoperation 2
	{
		++j.frames;
		if (!InterlockedCompareExchange(&g_peng.done, 0, 0))
		{
			if (now > j.until)
				return prof_restore_unverified("the post-update queue did not run");
			return;
		}
		if (!g_peng.ok)
			return prof_restore_unverified(g_peng.why);
		const bool started = g_peng.op_after == 2 || pg.curop == 2;
		if (!started)
		{
			if (j.frames >= 3)
			{
				char m[160];
				snprintf(m, sizeof(m), "command_load(%d) did not start a load (sent: %s)", j.load_type, g_peng.ret ? "handled" : "not handled");
				return prof_restore_unverified(m);
			}
			return;
		}
		j.phase = 3;
		j.frames = 0;
		j.frames2 = -1;
	}
	if (j.phase == 3) // wait for 0, then 15 more frames (StateInternalLoad and the StateLoad listener loop)
	{
		++j.frames;
		if (j.frames2 < 0)
		{
			if (pg.curop != 0)
			{
				if (now > j.until)
					return prof_restore_unverified("the game did not finish loading within 10 s");
				return;
			}
			j.lframes[j.load_type] = j.frames;
			j.frames2 = 0;
		}
		if (++j.frames2 < 15)
			return;
		j.phase = 1;
		return prof_job_restore(s, pg);
	}
	if (j.phase == 4) // verify memory against the backup
	{
		char diff[200] = "";
		bool equal = true;
		if (j.done_mask & pfs::M_PROGRESS)
		{
			kpw::Progress mem;
			LpsPtrs p;
			char why[200];
			if (!j.want_ok || !lps_read(pg, mem, p, why, sizeof(why)))
				equal = false, snprintf(diff, sizeof(diff), "LevelProgressState cannot be compared");
			else if (!kpw::equal(mem, j.want))
				equal = false, snprintf(diff, sizeof(diff), "memory differs (%s)", kpw::first_difference(mem, j.want));
		}
		if (equal && (j.done_mask & pfs::M_SETTINGS))
		{
			SetScalars m;
			if (!j.want_set_ok || !settings_mem(pg, m))
				equal = false, snprintf(diff, sizeof(diff), "SettingsState cannot be compared");
			else if (!prof_settings_equal(m, j.want_set))
				equal = false, snprintf(diff, sizeof(diff), "SettingsState memory differs from the backup");
		}
		if (!equal)
			return prof_restore_unverified(diff);
		char clr[500] = "";
		const bool cleared = prof_pending_clear(clr, sizeof(clr));
		char frames[120] = "";
		if (j.lframes[0] >= 0)
			snprintf(frames, sizeof(frames), "SETTINGS ok (%d frames)", j.lframes[0]);
		if (j.lframes[1] >= 0)
			snprintf(frames + strlen(frames), sizeof(frames) - strlen(frames), "%sPROGRESS ok (%d frames)", frames[0] ? ", " : "", j.lframes[1]);
		prof_msg(cleared ? 0 : 2, "Restore (main menu): files replaced; game reload %s; memory equals backup. Done. (Backup of the previous files: %s.)%s", frames,
			j.before, clr);
		prof_job_end();
	}
}

// the editor's changes list (staged in the UI) -> job lines
static int prof_changes(const kpw::Progress &a, const kpw::Progress &b, char (*lines)[160], int max)
{
	return kpw::describe_changes(a, b, lines, max);
}

static void prof_start_apply(bool route_b, const kpw::Progress &base, const kpw::Progress &edit, bool noop = false)
{
	g_job = ProfJob();
	g_job.kind = route_b ? PJ::apply_b : PJ::apply_a;
	g_job.noop = noop && !route_b;
	g_job.t0 = GetTickCount64();
	g_peng_base = base;
	g_peng_edit = edit;
	g_job.nlines = prof_changes(base, edit, g_job.lines, 40);
	g_job.abil_changed = base.abil[0] != edit.abil[0] || base.abil[1] != edit.abil[1];
	g_prof_offer[0] = 0;
}

static void prof_log_changes(const char *prefix)
{
	for (int i = 0; i < g_job.nlines && i < 40; ++i)
		wlog(lvl::info, "%s change %d/%d: %s", prefix, i + 1, g_job.nlines, g_job.lines[i]);
}

// current PROGRESS.kpw must parse and survive parse -> write byte for byte before any edit (must-have)
static bool prof_disk_roundtrip(kpw::File &f, kpw::Progress &g, pfs::Blob &b, char *why, size_t wn)
{
	wchar_t p[MAX_PATH];
	if (!pfs::join(p, MAX_PATH, g_ploc.dir, pfs::kFileW[0]) || !pfs::read_shared(p, b))
		return snprintf(why, wn, "PROGRESS.kpw cannot be read (Win32 error %lu)", b.err), false;
	if (!b.present)
		return snprintf(why, wn, "there is no PROGRESS.kpw yet"), false;
	char pw[160];
	if (!kpw::parse(b.d.data(), b.d.size(), kpw::kLpsId, f, pw, sizeof(pw)))
		return snprintf(why, wn, "PROGRESS.kpw does not parse (%s)", pw), false;
	if (kpw::write(f) != b.d)
		return snprintf(why, wn, "PROGRESS.kpw does not give the same bytes after parse -> write"), false;
	if (!kpw::decode_progress(f, g, pw, sizeof(pw)))
		return snprintf(why, wn, "PROGRESS.kpw: %s", pw), false;
	return true;
}

// PROGRESS.kpw compared with the state before the game's save: 1 written (sha256 or, for the test save, the time
// changed), 0 unchanged, -1 cannot be read
static int prof_progress_written(const ProfJob &j, pfs::Blob &b)
{
	wchar_t p[MAX_PATH];
	if (!pfs::join(p, MAX_PATH, g_ploc.dir, pfs::kFileW[0]) || !pfs::read_shared(p, b))
		return -1;
	if (!b.present)
		return 1; // gone: certainly not the file from before (phase 2 reports it)
	if (strcmp(b.sha, j.pre_sha) != 0)
		return 1;
	return j.noop && CompareFileTime(&b.mtime, &j.pre_mtime) != 0 ? 1 : 0;
}

static void prof_apply_failed(int level, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static void prof_apply_failed(int level, const char *fmt, ...)
{
	char m[700];
	va_list a;
	va_start(a, fmt);
	vsnprintf(m, sizeof(m), fmt, a);
	va_end(a);
	prof_msg(level, "Save editor: %s", m);
	prof_job_end();
}

// memory goes back to the base model (no save, or a save that wrote nothing): phase 5, then phase 6 checks the file
static void prof_apply_revert(ProfJob &j, ULONGLONG now, int kind)
{
	j.revert_kind = kind;
	if (!prof_eng_push(PE_REVERT, 0))
		return prof_apply_failed(2, "the game did not save and the revert could not be queued: memory holds the edit, the file does not. Quit with the game's "
			"Quit (it does not save), or restore %s.", j.before);
	j.phase = 5;
	j.until = now + 3000;
}

static void prof_job_apply_a(const ProfGame &pg)
{
	ProfJob &j = g_job;
	const ULONGLONG now = GetTickCount64();
	if (j.phase == 0)
	{
		if (!prof_wait_idle(pg, "Save editor"))
			return;
		char why[300];
		if (pg.state != PS_S1)
			return prof_apply_failed(1, "not applied: %s. The save editor works in the main menu.", pg.why[0] ? pg.why : "not in the main menu");
		if (!g_feat_prof_eng_ok)
			return prof_apply_failed(1, "not applied: the post-update queue is unavailable (%s).", g_tp_feat_msg);
		if (!prof_layout_static(pg, why, sizeof(why)))
		{
			g_prof_layout_fail = true;
			snprintf(g_prof_layout_msg, sizeof(g_prof_layout_msg), "%s", why);
			return prof_apply_failed(2, "disabled: %s.", why);
		}
		kpw::Progress mem;
		LpsPtrs p;
		if (!lps_read(pg, mem, p, why, sizeof(why)))
			return prof_apply_failed(2, "not applied: %s.", why);
		if (!kpw::equal(mem, g_peng_base))
			return prof_apply_failed(1, "not applied: the profile changed (%s); review again.", kpw::first_difference(mem, g_peng_base));
		kpw::File f;
		kpw::Progress dg;
		pfs::Blob b;
		if (!prof_disk_roundtrip(f, dg, b, why, sizeof(why)))
			return prof_apply_failed(1, "not applied: %s.", why);
		if (j.nlines == 0 && !j.noop)
			return prof_apply_failed(0, "nothing to apply.");
		snprintf(j.pre_sha, sizeof(j.pre_sha), "%s", b.sha);
		j.pre_mtime = b.mtime;
		pfs::CreateResult cr;
		if (!pfs::backup_create(g_ploc.dir, g_ploc.root, "auto-before-edit", WM_VERSION, pg.label, false, cr, why, sizeof(why), prof_root2()))
			return prof_apply_failed(2, "not applied: the automatic backup before the edit failed (%s).", why);
		snprintf(j.before, sizeof(j.before), "%s", cr.folder);
		wlog(lvl::info, "Save editor: backup %s made; applying %d change(s) in memory, then the game's command_save(1)%s.", cr.folder, j.nlines,
			j.noop ? " (test save without changes)" : "");
		if (!prof_eng_push(PE_APPLY, 0))
			return prof_apply_failed(2, "not applied: the post-update queue is not available.");
		j.phase = 1;
		j.until = now + 3000;
		j.frames = 0;
		return;
	}
	if (j.phase == 1) // the post-update callback applied the edit and sent command_save(1)
	{
		if (!InterlockedCompareExchange(&g_peng.done, 0, 0))
		{
			if (now > j.until)
				return prof_apply_failed(2, "the post-update queue did not run; nothing was changed.");
			return;
		}
		if (g_peng.op != PE_APPLY)
			return;
		if (!g_peng.ok)
			return prof_apply_failed(g_peng.reverted ? 1 : 2, "not applied: %s.", g_peng.why);
		if (++j.frames == 1)
			j.until = now + 3000;
		const bool started = g_peng.op_after == 1 || pg.curop == 1;
		if (started)
		{
			j.save_frames = j.frames;
			j.phase = 2;
			j.frames = j.frames2 = 0;
			j.until = now + 10000;
			return;
		}
		if (j.frames < 3)
			return;
		// _icurrentoperation 1 not seen. StateSave may have run later than our send and the 1 KB write may have finished
		// between two frames [inferred]: the file decides (review fix), not the flag alone
		pfs::Blob b;
		const int w = prof_progress_written(j, b);
		if (w == 1)
		{
			wlog(lvl::info, "Save editor: the game's saving flag (_icurrentoperation 1) was not seen, but PROGRESS.kpw changed: checking the file.");
			j.unseen = true;
			j.save_frames = 0;
			j.phase = 2;
			j.frames = j.frames2 = 0;
			j.until = now + 10000;
			return prof_job_apply_a(pg);
		}
		if (w < 0)
		{
			if (now <= j.until)
				return;
			snprintf(g_prof_offer, sizeof(g_prof_offer), "%s", j.before);
			return prof_apply_failed(2, "cannot tell whether the game saved: PROGRESS.kpw cannot be read (Win32 error %lu). Memory holds the edit (the next "
				"checkpoint saves it). To undo it, restore the backup made before this edit (%s).", b.err, j.before);
		}
		if (!pg.idle || j.frames < 10)
		{
			if (now > j.until)
			{
				snprintf(g_prof_offer, sizeof(g_prof_offer), "%s", j.before);
				return prof_apply_failed(2, "the game stayed busy (_icurrentoperation %d) and PROGRESS.kpw is unchanged; memory holds the edit. Check the panel; you "
					"can restore the backup made before this edit (%s).", (int)pg.curop, j.before);
			}
			return; // a few more frames for a late save
		}
		wlog(lvl::warn, "Save editor: command_save(1) did not start a save within %d frames and PROGRESS.kpw is unchanged (sent: %s); reverting memory.", j.frames,
			g_peng.ret ? "handled" : "not handled");
		return prof_apply_revert(j, now, 0);
	}
	if (j.phase == 2) // wait for the game's save to finish, then compare the file
	{
		++j.frames;
		if (pg.curop != 0)
		{
			if (now > j.until)
			{
				snprintf(g_prof_offer, sizeof(g_prof_offer), "%s", j.before);
				return prof_apply_failed(2, "the game did not finish saving within 10 s. Check PROGRESS.kpw; you can restore the backup made before this edit (%s).", j.before);
			}
			return;
		}
		pfs::Blob wb;
		if (prof_progress_written(j, wb) == 0)
		{
			// the save state ran (_icurrentoperation 1, then 0) but the file was not written: StateSave can leave before
			// Save() (device / user checks, PlatformCtrl.c StateSave) [code]. A few frames for a late write first.
			if (++j.frames2 < 10)
				return;
			if (j.noop)
				return prof_apply_failed(1, "test save: the game started a save (_icurrentoperation 1) but did not write PROGRESS.kpw (time and bytes "
					"unchanged). The editor's main-menu mode may not work; tell us (file mode at the title screen is the fallback).");
			wlog(lvl::warn, "Save editor: the game started a save but PROGRESS.kpw was not written (sha256 unchanged); reverting memory.");
			return prof_apply_revert(j, now, 1);
		}
		kpw::File f;
		kpw::Progress dg;
		pfs::Blob b;
		char why[300] = "";
		const bool rt = prof_disk_roundtrip(f, dg, b, why, sizeof(why));
		if (!rt || !kpw::equal(dg, g_peng_edit))
		{
			snprintf(g_prof_offer, sizeof(g_prof_offer), "%s", j.before);
			return prof_apply_failed(2, "the game saved, but PROGRESS.kpw does not hold the edit (%s%s). You can restore the backup made before this edit (%s).",
				rt ? "differs in " : "", rt ? kpw::first_difference(dg, g_peng_edit) : why, j.before);
		}
		char seen[120] = "";
		if (j.unseen)
			snprintf(seen, sizeof(seen), "saving not seen in _icurrentoperation, found by the file");
		else
			snprintf(seen, sizeof(seen), "saving %d frame(s) -> idle after %d frame(s)", j.save_frames, j.frames);
		if (j.noop)
			prof_msg(0, "Save editor: test save without changes: command_save(1) -> %s; PROGRESS.kpw re-read equals memory; file bytes %s (sha256 %.16s.. before, "
				"%.16s.. after). Backup before the save: %s.", seen, strcmp(j.pre_sha, b.sha) == 0 ? "byte-identical to before the save" : "differ from before the "
				"save (memory held unsaved progress, or the game's serializer writes differently)", j.pre_sha, b.sha, j.before);
		else
			prof_msg(0, "Save editor: %d change(s) applied in memory (%d list op(s)); command_save(1) -> %s; PROGRESS.kpw re-read equals the edit (sha256 %.16s..). "
				"Backup before the edit: %s.", j.nlines, g_peng.list_ops, seen, b.sha, j.before);
		prof_log_changes("Save editor:");
		if (j.abil_changed && prof_eng_push(PE_REAPPLY, 0))
		{
			j.phase = 3;
			j.until = now + 3000;
			return;
		}
		return prof_job_end();
	}
	if (j.phase == 3) // command_reapply_settings after a pickup change (spec 4.5 last line)
	{
		if (!InterlockedCompareExchange(&g_peng.done, 0, 0) && now <= j.until)
			return;
		const bool ok = InterlockedCompareExchange(&g_peng.done, 0, 0) && g_peng.ok;
		wlog(ok ? lvl::info : lvl::warn, "Save editor: command_reapply_settings %s (the game re-applies the ability flags to its combo nodes).",
			ok ? (g_peng.ret ? "sent" : "sent, not handled") : "could not be sent");
		return prof_job_end();
	}
	if (j.phase == 5) // revert after a save that did not happen
	{
		if (!InterlockedCompareExchange(&g_peng.done, 0, 0))
		{
			if (now > j.until)
				return prof_apply_failed(2, "the game did not save and the revert did not run: memory holds the edit, the file does not. Quit with the game's Quit "
					"(it does not save), or restore %s.", j.before);
			return;
		}
		if (!g_peng.ok)
			return prof_apply_failed(2, "the game did not save and the revert failed (%s). Quit with the game's Quit (it does not save), or restore %s.",
				g_peng.why, j.before);
		j.phase = 6; // memory is back; one more look at the file once the game is idle (a save that ran late shows here)
		j.frames = 0;
		j.until = now + 3000;
		return;
	}
	if (j.phase == 6)
	{
		++j.frames;
		if ((!pg.idle && now <= j.until) || j.frames < 5)
			return;
		pfs::Blob b;
		const int w = prof_progress_written(j, b);
		if (w == 0)
			return prof_apply_failed(1, "%s; memory reverted, PROGRESS.kpw unchanged (nothing written).", j.revert_kind ? "the game started a save but did not "
				"write PROGRESS.kpw" : "the game did not start a save (state checks)");
		snprintf(g_prof_offer, sizeof(g_prof_offer), "%s", j.before);
		if (w < 0)
			return prof_apply_failed(2, "memory reverted, but PROGRESS.kpw cannot be read now (Win32 error %lu) to confirm it is unchanged. Check the panel; the "
				"backup made before this edit is %s.", b.err, j.before);
		kpw::File f;
		kpw::Progress dg;
		char why[200];
		if (kpw::parse(b.d.data(), b.d.size(), kpw::kLpsId, f, why, sizeof(why)) && kpw::decode_progress(f, dg, why, sizeof(why)))
		{
			if (kpw::equal(dg, g_peng_edit))
				return prof_apply_failed(2, "PROGRESS.kpw holds the edit after all (the game saved late), but memory was already put back to before the edit: the "
					"next checkpoint save would undo it. Apply the edit again, or restore the backup made before it (%s) if you no longer want it.", j.before);
			if (kpw::equal(dg, g_peng_base))
			{
				g_prof_offer[0] = 0;
				return prof_apply_failed(1, "memory reverted; the game saved the profile without the edit (PROGRESS.kpw equals the profile before the edit).");
			}
		}
		return prof_apply_failed(2, "memory reverted, but PROGRESS.kpw changed meanwhile and holds neither the edit nor the profile before it. Check the panel; "
			"the backup made before this edit is %s.", j.before);
	}
}

static void prof_job_apply_b(const ProfGame &pg)
{
	ProfJob &j = g_job;
	if (!prof_wait_idle(pg, "Save editor"))
		return;
	char why[300];
	if (pg.state != PS_S0)
		return prof_apply_failed(1, "not applied: the game has read the profile meanwhile (file mode works only before Press Start).");
	kpw::File f;
	kpw::Progress dg;
	pfs::Blob b;
	if (!prof_disk_roundtrip(f, dg, b, why, sizeof(why)))
		return prof_apply_failed(1, "not applied: %s.", why);
	if (!kpw::equal(dg, g_peng_base))
		return prof_apply_failed(1, "not applied: PROGRESS.kpw changed (%s); review again.", kpw::first_difference(dg, g_peng_base));
	if (j.nlines == 0)
		return prof_apply_failed(0, "nothing to apply.");
	pfs::CreateResult cr;
	if (!pfs::backup_create(g_ploc.dir, g_ploc.root, "auto-before-edit", WM_VERSION, pg.label, false, cr, why, sizeof(why), prof_root2()))
		return prof_apply_failed(2, "not applied: the automatic backup before the edit failed (%s).", why);
	if (!kpw::encode_progress(f, g_peng_edit, why, sizeof(why)))
		return prof_apply_failed(2, "not applied: %s.", why);
	const std::vector<uint8_t> out = kpw::write(f);
	kpw::File f2;
	kpw::Progress g2;
	if (!kpw::parse(out.data(), out.size(), kpw::kLpsId, f2, why, sizeof(why)) || !kpw::decode_progress(f2, g2, why, sizeof(why)) || !kpw::equal(g2, g_peng_edit) ||
		kpw::write(f2) != out)
		return prof_apply_failed(2, "not applied: the encoded file does not parse back to the edit (%s).", why);
	wchar_t p[MAX_PATH];
	bool renamed = false;
	if (!pfs::join(p, MAX_PATH, g_ploc.dir, pfs::kFileW[0]) || !pfs::atomic_write(p, out.data(), out.size(), why, sizeof(why), &renamed))
	{
		snprintf(g_prof_offer, sizeof(g_prof_offer), "%s", cr.folder);
		if (renamed)
			return prof_apply_failed(2, "PROGRESS.kpw WAS replaced with the edit, but %s. The game reads it at Press Start; check the panel's PROGRESS.kpw line "
				"first, or restore the backup made before the edit (%s).", why, cr.folder);
		return prof_apply_failed(2, "PROGRESS.kpw was NOT replaced: %s. Backup: %s.", why, cr.folder);
	}
	char sh[65];
	pfs::sha_hex(out.data(), out.size(), sh);
	prof_msg(0, "Save editor (file mode, title screen): %d change(s) written to PROGRESS.kpw (sha256 %.16s.., re-read verified); the game reads it at Press Start. "
		"Backup before the edit: %s.", j.nlines, sh, cr.folder);
	prof_log_changes("Save editor (file mode):");
	prof_job_end();
}

// per-frame entry (game_step_inner)
ProfGame g_pg;            // last classification (panel)
bool g_prof_view_wanted = false;   // the Profile section is drawn: keep the views fresh
static ULONGLONG g_prof_mem_at = 0;
kpw::Progress g_mem;
bool g_mem_ok = false;
char g_mem_why[220] = "";

// the pending restore at the title screen (spec 3.5 'restore at next start', review fix): what to do without asking.
// PD_RUN: every chosen file still equals what it was when the marker was armed (or already equals the backup), not a
// raw restore, not tried at an earlier start. PD_DONE: the files already hold the backup (only the marker is left).
// PD_ASK: anything else; the files are not touched and the panel asks (Run now / Cancel).
enum { PD_RUN = 0, PD_DONE = 1, PD_ASK = 2 };
static int prof_pending_decide(const pfs::Pending &p, char *why, size_t wn, int &level)
{
	level = 1;
	pfs::BackupInfo b;
	prof_find_backup(p.backup, p.allow_raw, b, nullptr, 0);
	if (b.status == pfs::B_DAMAGED)
		return level = 2, snprintf(why, wn, "the backup %s is damaged or missing (%s)", p.backup, b.why), PD_ASK;
	if (p.allow_raw)
		return snprintf(why, wn, "it is a raw restore (a file in %s does not parse); raw restores never run by themselves", p.backup), PD_ASK;
	if (p.attempts >= 1)
		return snprintf(why, wn, "it was already started at an earlier start (%d time(s)); the game may have failed after it", p.attempts), PD_ASK;
	bool need = false;
	int chosen = 0;
	for (int i = 0; i < pfs::kFiles; ++i)
	{
		if (!(p.mask & (1 << i)) || !b.f[i].listed || !b.f[i].present)
			continue;
		++chosen;
		char tag[65];
		if (!pfs::file_tag(g_ploc.dir, i, tag))
			return level = 2, snprintf(why, wn, "%s cannot be read now", pfs::kFile8[i]), PD_ASK;
		if (!strcmp(tag, b.f[i].sha))
			continue; // already restored
		if (!p.pre[i][0])
			return snprintf(why, wn, "the marker does not record %s as it was when armed", pfs::kFile8[i]), PD_ASK;
		if (strcmp(tag, p.pre[i]) != 0)
			return level = 2, snprintf(why, wn, "%s changed since the restore was armed %s (the game saved meanwhile); restoring now would replace that newer "
				"state", pfs::kFile8[i], p.armed_local), PD_ASK;
		need = true;
	}
	if (!chosen)
		return snprintf(why, wn, "the backup %s holds none of the chosen files", p.backup), PD_ASK;
	return need ? PD_RUN : PD_DONE;
}

void prof_frame(const Status &s)
{
	if (!g_feat_prof_ok)
		return;
	if (!g_ploc.tried)
		prof_locate();
	prof_classify(s, g_pg);
	if (!g_ploc.ok)
		return;
	const ULONGLONG now = GetTickCount64();
	// jobs first (one at a time)
	switch (g_job.kind)
	{
	case PJ::backup: prof_job_backup(g_pg); break;
	case PJ::restore: prof_job_restore(s, g_pg); break;
	case PJ::apply_a: prof_job_apply_a(g_pg); break;
	case PJ::apply_b: prof_job_apply_b(g_pg); break;
	default: break;
	}
	if (!prof_busy())
	{
		// pending restore at the title screen, before the game reads the profile (spec 3.5 'restore at next start')
		if (!g_prof_pending_tried && g_pg.state == PS_S0 && g_pg.idle)
		{
			pfs::Pending p;
			if (pfs::pending_read(g_ploc.root, p))
			{
				g_prof_pending_tried = true;
				char why[400] = "";
				int level = 1;
				const int d = prof_pending_decide(p, why, sizeof(why), level);
				if (d == PD_RUN)
				{
					wlog(lvl::info, "Profile: a restore of %s is pending (armed %s); the profile files are as they were then; restoring now, before the game reads "
						"the profile.", p.backup, p.armed_local);
					prof_start_restore(p.backup, p.mask, p.allow_raw, true);
					prof_job_restore(s, g_pg);
				}
				else if (d == PD_DONE)
				{
					char clr[500] = "";
					const bool ok = prof_pending_clear(clr, sizeof(clr));
					prof_msg(ok ? 0 : 2, "Pending restore of %s: the profile files already hold that backup (restored earlier); nothing to do, marker %s.%s",
						p.backup, ok ? "removed" : "NOT removed", clr);
				}
				else
				{
					snprintf(g_pend_hold, sizeof(g_pend_hold), "%s", why);
					g_pend_hold_level = level;
					prof_msg(level, "Pending restore of %s NOT run automatically: %s. Nothing was changed. In the Profile section: 'Run the pending restore now' "
						"(before you press Start) or 'Cancel the pending restore'.", p.backup, why);
				}
				g_pend_at = 0;
			}
		}
		// automatic session backup (deduped), normally at the title screen
		if (!prof_busy() && !g_prof_session_done)
		{
			g_prof_session_done = true;
			if (g_backup_on_start)
			{
				prof_start_backup("auto-session", true);
				prof_job_backup(g_pg);
			}
		}
	}
	// the pending marker (also shown at the top of the overlay): after every change and every 2 s
	if (!g_pend_at || now - g_pend_at > 2000)
		prof_refresh_pending();
	// views for the panel (only while it is drawn)
	if (g_prof_view_wanted)
	{
		if (g_blist_dirty)
			prof_refresh_lists();
		if (!g_disk_at || now - g_disk_at > 1000)
			prof_read_disk();
		{
			g_prof_mem_at = now;
			g_mem_ok = false;
			g_mem_why[0] = 0;
			if (g_pg.scripts && g_pg.lastsave != -1)
			{
				LpsPtrs p;
				char why[220];
				if (!prof_layout_static(g_pg, why, sizeof(why)))
					snprintf(g_mem_why, sizeof(g_mem_why), "%s", why);
				else if (!(g_mem_ok = lps_read(g_pg, g_mem, p, why, sizeof(why))))
					snprintf(g_mem_why, sizeof(g_mem_why), "%s", why);
				if (g_mem_ok)
					prof_check_ability_ids();
			}
		}
	}
	g_prof_view_wanted = false;
}

// ---------------------------------------------------------------- editor UI state (staged edits; drawn in the overlay)
EdUi g_ed;

int prof_mask_of(int choice) { return choice == 1 ? pfs::M_PROGRESS : choice == 2 ? pfs::M_SETTINGS : pfs::M_BOTH; }
const char *prof_mask_text(int mask)
{
	return mask == pfs::M_PROGRESS ? "PROGRESS.kpw only" : mask == pfs::M_SETTINGS ? "SETTINGS.kpw only" : "PROGRESS.kpw and SETTINGS.kpw";
}

// actions queued by the overlay, run in 'present' (run_actions)
void prof_action(Action kind, int32_t a, int32_t b)
{
	if (!g_feat_prof_ok)
		return;
	switch (kind)
	{
	case Action::prof_locate:
		prof_locate();
		g_blist_dirty = true;
		g_disk_at = 0;
		g_prof_session_done = false; // a folder found now gets its session backup too
		break;
	case Action::prof_log_path:
		wlog(lvl::info, "Profile: folder %s; backups folder %s%s; second backup location %s.", g_ploc.dir8[0] ? g_ploc.dir8 : "(not found)",
			g_ploc.root8[0] ? g_ploc.root8 : "(none)", g_ploc.root_in_game ? " (inside the game folder)" : "", g_ploc.root2[0] ? g_ploc.root2_8 : g_ploc.root2_msg);
		break;
	case Action::prof_backup:
		if (g_ploc.ok && !prof_busy())
			prof_start_backup("manual", false);
		break;
	case Action::prof_restore:
		if (g_ploc.ok && !prof_busy() && g_ed.sel[0])
		{
			wlog(lvl::info, "Profile: restore of %s (%s%s) confirmed.", g_ed.sel, prof_mask_text(a), b ? ", raw bytes" : "");
			prof_start_restore(g_ed.sel, a, b != 0, false);
		}
		break;
	case Action::prof_restore_next:
		if (g_ploc.ok && !prof_busy() && g_ed.sel[0])
		{
			pfs::BackupInfo bi;
			prof_find_backup(g_ed.sel, b != 0, bi, nullptr, 0);
			char why[300];
			if (bi.status == pfs::B_DAMAGED || (bi.status == pfs::B_RAW && !b))
			{
				prof_msg(1, "Restore at next start refused: the backup %s is %s.", g_ed.sel, pfs::status_text(bi.status));
				break;
			}
			pfs::Pending p;
			snprintf(p.backup, sizeof(p.backup), "%s", g_ed.sel);
			p.mask = a & pfs::M_BOTH;
			p.allow_raw = b != 0;
			for (int i = 0; i < pfs::kFiles; ++i)
				snprintf(p.sha[i], 65, "%s", bi.f[i].sha);
			// the profile files as they are now: if the game saves after this, the next start asks instead of restoring
			if (!prof_file_tags(p.pre, why, sizeof(why)))
				prof_msg(2, "Restore at next start could not be armed: %s.", why);
			else if (pfs::pending_write(g_ploc.root, p, why, sizeof(why)))
				prof_msg(0, "Restore at next start armed: %s (%s). Quit with the game's own Quit (it does not save); the add-on restores the files at the next "
					"start, at the title screen, before the game reads them. If the game saves before you quit (a checkpoint), it asks first.%s", g_ed.sel,
					prof_mask_text(p.mask), p.allow_raw ? " Raw restores always ask first." : "");
			else
				prof_msg(2, "Restore at next start could not be armed: %s", why);
			g_pend_hold[0] = 0;
			g_pend_at = 0;
			g_blist_dirty = true;
		}
		break;
	case Action::prof_run_pending:
		if (g_ploc.ok && !prof_busy())
		{
			pfs::Pending p;
			if (pfs::pending_read(g_ploc.root, p))
			{
				wlog(lvl::info, "Profile: running the pending restore of %s now (%s; confirmed in the panel).", p.backup, prof_state_name(g_pg));
				g_pend_hold[0] = 0;
				prof_start_restore(p.backup, p.mask, p.allow_raw, true);
			}
			else
				prof_msg(1, "There is no pending restore any more.");
			g_pend_at = 0;
		}
		break;
	case Action::prof_cancel_pending:
		if (g_ploc.ok && !prof_busy())
		{
			char clr[500] = "";
			if (prof_pending_clear(clr, sizeof(clr)))
				prof_msg(0, "Pending restore cancelled (RESTORE_PENDING.txt removed); the profile files were not touched.");
			else
				prof_msg(2, "The pending restore could not be cancelled.%s", clr);
			g_blist_dirty = true;
		}
		break;
	case Action::prof_apply:
		if (g_ploc.ok && !prof_busy() && g_ed.on && g_ed.route == a)
		{
			prof_start_apply(a == 2, g_ed.base, b ? g_ed.base : g_ed.edit, b != 0);
			wlog(lvl::info, "Save editor: %d change(s) confirmed (%s).", g_job.nlines, a == 2 ? "file mode, title screen" : "main menu, the game saves");
			for (int i = 0; i < g_job.nlines && i < 40; ++i)
				wlog(lvl::info, "Save editor: confirmed change %d/%d: %s", i + 1, g_job.nlines, g_job.lines[i]);
			g_ed.on = false; // the editor starts again from the result
		}
		break;
	default:
		break;
	}
}

// AddonInit: fresh state on every (re)load
void prof_reset()
{
	g_ploc = ProfLoc();
	g_job = ProfJob();
	if (!g_bw_thread) // build 10: a backup worker of an earlier load that did not stop in time keeps its state
	{
		delete g_bw;
		g_bw = nullptr;
		g_bw_state = 0;
	}
	g_bw_cancel = 0;
	g_ed = EdUi();
	g_disk = DiskView();
	g_disk_at = 0;
	g_blist.clear();
	g_blist_bytes = 0;
	g_blist_dirty = true;
	g_pend = pfs::Pending();
	g_pend_at = 0;
	g_pend_hold[0] = 0;
	g_pend_hold_level = 1;
	g_blist_more = 0;
	g_prof_msg[0] = g_prof_offer[0] = 0;
	g_prof_msg_level = 0;
	g_prof_session_done = g_prof_pending_tried = false;
	g_prof_layout_fail = false;
	g_prof_layout_msg[0] = 0;
	g_prof_ini_dir8[0] = 0;
	g_backup_on_start = true;
	g_editor_file_mode = false;
	g_backup_copy = true;
	g_backup_copy_dir8[0] = 0;
	g_pg = ProfGame();
	g_mem_ok = false;
	g_prof_mem_at = 0;
	g_abil_ids_ok = true;
	g_abil_note[0] = 0;
	InterlockedExchange(&g_peng.done, 0);
}
