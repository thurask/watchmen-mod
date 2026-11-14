// profile_fs.h - profile backup / list / restore file operations (0.2.0-preview2; spec_saves.md sections 3.2-3.6).
// Win32 file calls only: no game memory, no add-on globals, no logging (results come back as text), so
// test_host/profile_test.cpp runs exactly this code on copies of the user's files in a temp folder.
//
// Rules (spec 3.6, read from code 0x45EE99: the game's save thread opens CREATE_ALWAYS with FILE_SHARE_READ and reports
// success even when the open fails, so a handle of ours without FILE_SHARE_WRITE would make the game lose a save silently):
//   * every profile file is opened with share READ|WRITE|DELETE and closed in the same call;
//   * writes: X.wmnew (CREATE_ALWAYS, share 0), WriteFile, FlushFileBuffers, close, re-read + compare, then
//     MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH), re-read + compare. Never ReplaceFileW, never copy-over-in-place;
//   * nothing here deletes a profile file; the only deletes are our own .wmnew temp files and RESTORE_PENDING.txt.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <vector>
#include <string>
#include <algorithm>
#include "kpw.h"
#include "sha256.h"

namespace pfs {

constexpr int kFiles = 2;
static const wchar_t *const kFileW[kFiles] = { L"PROGRESS.kpw", L"SETTINGS.kpw" };
static const char *const kFile8[kFiles] = { "PROGRESS.kpw", "SETTINGS.kpw" };
static const uint32_t kEntity[kFiles] = { kpw::kLpsId, kpw::kSettingsId };
static const wchar_t *const kBackupDirName = L"watchmen_menu_backups";
static const wchar_t *const kPendingName = L"RESTORE_PENDING.txt";
static const wchar_t *const kManifestName = L"manifest.txt";
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

#ifdef PFS_FAULTS
// test-only fault injection (profile_test.cpp): 1 = the process "dies" after writing half of the temp file (no flush,
// no rename; the temp stays behind); 2 = the rename fails; 3 = the temp file reads back different bytes; 4 = the rename
// succeeds but the target cannot be read back afterwards (a scanner holding the new file without sharing); 5 = the
// pending marker cannot be deleted.
// g_fault_at = N: only the N-th atomic_write call (counted in g_fault_calls) fails; 0 = every call.
inline int g_fault = 0, g_fault_at = 0, g_fault_calls = 0; // 0.2.0-preview7 (MIN-7): inline = one copy for every translation unit
#endif

static inline bool failf(char *why, size_t wn, const char *fmt, ...) __attribute__((format(gnu_printf, 3, 4)));
static inline bool failf(char *why, size_t wn, const char *fmt, ...)
{
	if (why && wn)
	{
		va_list a;
		va_start(a, fmt);
		vsnprintf(why, wn, fmt, a);
		va_end(a);
	}
	return false;
}

static inline void w2u(const wchar_t *w, char *out, size_t n)
{
	if (!n)
		return;
	out[0] = 0;
	if (w && !WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, nullptr, nullptr))
		out[0] = 0;
	out[n - 1] = 0;
}
static inline void u2w(const char *u, wchar_t *out, size_t n)
{
	if (!n)
		return;
	out[0] = 0;
	if (u && !MultiByteToWideChar(CP_UTF8, 0, u, -1, out, (int)n))
		out[0] = 0;
	out[n - 1] = 0;
}
static inline bool join(wchar_t *out, size_t n, const wchar_t *a, const wchar_t *b)
{
	const size_t la = wcslen(a), lb = wcslen(b);
	const bool slash = la && a[la - 1] != L'\\' && a[la - 1] != L'/';
	if (la + lb + 2 > n)
		return false;
	wcscpy(out, a);
	if (slash)
		wcscat(out, L"\\");
	wcscat(out, b);
	return true;
}

static inline void sha_hex(const uint8_t *d, size_t n, char out[65])
{
	sha256::Ctx c;
	sha256::init(c);
	sha256::update(c, d, n);
	sha256::final_hex(c, out);
}

static inline void ft_text(const FILETIME &ft, char *out, size_t n)
{
	FILETIME lt;
	SYSTEMTIME st;
	if (!FileTimeToLocalFileTime(&ft, &lt) || !FileTimeToSystemTime(&lt, &st))
	{
		snprintf(out, n, "?");
		return;
	}
	snprintf(out, n, "%04u-%02u-%02u %02u:%02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

// ---------------------------------------------------------------- shared read (closed in the same call)
struct Blob
{
	bool present = false;       // the file exists and was read
	std::vector<uint8_t> d;
	FILETIME mtime = {};
	char sha[65] = "";
	DWORD err = 0;              // Win32 error of a failed read (0 = read ok or absent)
};
// true: read, or confirmed absent (present = false). false: it exists but could not be read (err set).
static inline bool read_shared(const wchar_t *path, Blob &b)
{
	b = Blob();
	HANDLE h = CreateFileW(path, GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
	{
		const DWORD e = GetLastError();
		if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
			return true;
		b.err = e ? e : ERROR_GEN_FAILURE;
		return false;
	}
	LARGE_INTEGER sz;
	bool ok = GetFileSizeEx(h, &sz) && sz.QuadPart >= 0 && sz.QuadPart <= (LONGLONG)kpw::kMaxFileBytes;
	if (ok)
	{
		b.d.resize((size_t)sz.QuadPart);
		size_t got = 0;
		while (ok && got < b.d.size())
		{
			DWORD r = 0;
			ok = ReadFile(h, b.d.data() + got, (DWORD)(b.d.size() - got), &r, nullptr) && r > 0;
			got += r;
		}
		DWORD extra = 0;
		uint8_t probe;
		if (ok && ReadFile(h, &probe, 1, &extra, nullptr) && extra != 0)
			ok = false; // grew while we read: not a stable snapshot
		GetFileTime(h, nullptr, nullptr, &b.mtime);
	}
	const DWORD e = ok ? 0 : (GetLastError() ? GetLastError() : ERROR_READ_FAULT);
	CloseHandle(h);
	if (!ok)
	{
		b.d.clear();
		b.err = e;
		return false;
	}
	b.present = true;
	sha_hex(b.d.data(), b.d.size(), b.sha);
	return true;
}

// ---------------------------------------------------------------- atomic write (spec 3.6)
// target must not be open by anyone without FILE_SHARE_DELETE, or the rename fails and the target stays as it was.
// renamed (optional): set true as soon as the rename onto the target succeeded. A false return with *renamed == true
// means "the target WAS replaced, but the read-back after the rename could not verify it" (retried 4 x 100 ms first);
// callers must then treat the target as replaced (preview2 review fix).
static inline bool atomic_write(const wchar_t *target, const uint8_t *d, size_t n, char *why, size_t wn, bool *renamed = nullptr)
{
	if (renamed)
		*renamed = false;
	wchar_t tmp[MAX_PATH + 16];
	if (wcslen(target) + 7 >= MAX_PATH + 16)
		return failf(why, wn, "path too long");
	wcscpy(tmp, target);
	wcscat(tmp, L".wmnew");
	char want[65];
	sha_hex(d, n, want);
	HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return failf(why, wn, "cannot create the temp file (Win32 error %lu)", GetLastError());
	size_t put = 0;
	bool ok = true;
	size_t limit = n;
#ifdef PFS_FAULTS
	++g_fault_calls;
	const int fault = (g_fault_at == 0 || g_fault_calls == g_fault_at) ? g_fault : 0;
	if (fault == 1)
		limit = n / 2;
#endif
	while (ok && put < limit)
	{
		DWORD w = 0;
		ok = WriteFile(h, d + put, (DWORD)(limit - put), &w, nullptr) && w > 0;
		put += w;
	}
#ifdef PFS_FAULTS
	if (fault == 1)
	{
		CloseHandle(h); // the "crash": the half-written temp stays, nothing is renamed
		return failf(why, wn, "simulated crash after %u of %u bytes", (unsigned)put, (unsigned)n);
	}
#endif
	if (ok)
		ok = FlushFileBuffers(h) != FALSE;
	const DWORD werr = ok ? 0 : GetLastError();
	CloseHandle(h);
	if (!ok)
	{
		DeleteFileW(tmp);
		return failf(why, wn, "writing the temp file failed (Win32 error %lu)", werr);
	}
	Blob back;
	read_shared(tmp, back);
#ifdef PFS_FAULTS
	if (fault == 3 && back.present && !back.d.empty())
		back.d[0] ^= 1, sha_hex(back.d.data(), back.d.size(), back.sha);
#endif
	if (!back.present || back.d.size() != n || strcmp(back.sha, want) != 0)
	{
		DeleteFileW(tmp);
		return failf(why, wn, "the temp file did not read back identical (sha256 check); nothing replaced");
	}
	BOOL moved;
#ifdef PFS_FAULTS
	if (fault == 2)
		moved = FALSE, SetLastError(ERROR_ACCESS_DENIED);
	else
#endif
		moved = MoveFileExW(tmp, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	if (!moved)
	{
		const DWORD e = GetLastError();
		DeleteFileW(tmp);
		return failf(why, wn, "the rename onto the target failed (Win32 error %lu%s); the target was not changed", e,
			e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION ? ", the file is in use" : "");
	}
	if (renamed)
		*renamed = true;
	DWORD rerr = 0;
	bool same = false, differs = false;
	for (int t = 0; t < 4 && !same; ++t)
	{
		if (t)
			Sleep(100);
		Blob fin;
		bool rd = read_shared(target, fin);
#ifdef PFS_FAULTS
		if (fault == 4)
			rd = false, fin = Blob(), fin.err = ERROR_SHARING_VIOLATION;
#endif
		same = rd && fin.present && fin.d.size() == n && !strcmp(fin.sha, want);
		differs = rd && fin.present && !same;
		rerr = rd ? 0 : fin.err;
	}
	if (!same)
	{
		if (differs)
			return failf(why, wn, "the file WAS replaced, but it reads back different (sha256 check)");
		return failf(why, wn, "the file WAS replaced, but it could not be read back to verify it (Win32 error %lu%s)", rerr ? rerr : (DWORD)ERROR_FILE_NOT_FOUND,
			rerr == ERROR_SHARING_VIOLATION || rerr == ERROR_LOCK_VIOLATION ? ", another program holds it" : "");
	}
	return true;
}

// ---------------------------------------------------------------- folder identity (spec 3.1)
static inline bool has_profile_file(const wchar_t *dir)
{
	wchar_t p[MAX_PATH];
	for (int i = 0; i < kFiles; ++i)
		if (join(p, MAX_PATH, dir, kFileW[i]) && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES &&
			!(GetFileAttributesW(p) & FILE_ATTRIBUTE_DIRECTORY))
			return true;
	return false;
}
// same folder on disk (volume serial + file index), so two spellings of one folder are not "two profiles"
static inline bool same_dir(const wchar_t *a, const wchar_t *b)
{
	if (!_wcsicmp(a, b))
		return true;
	BY_HANDLE_FILE_INFORMATION ia, ib;
	HANDLE ha = CreateFileW(a, FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	HANDLE hb = CreateFileW(b, FILE_READ_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	bool same = false;
	if (ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE && GetFileInformationByHandle(ha, &ia) && GetFileInformationByHandle(hb, &ib))
		same = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber && ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
	if (ha != INVALID_HANDLE_VALUE)
		CloseHandle(ha);
	if (hb != INVALID_HANDLE_VALUE)
		CloseHandle(hb);
	return same;
}
// strips a trailing backslash (not of a drive root)
static inline void strip_slash(wchar_t *p)
{
	size_t n = wcslen(p);
	while (n > 3 && (p[n - 1] == L'\\' || p[n - 1] == L'/'))
		p[--n] = 0;
}
// same folder by name (case and trailing slashes ignored) or, when both exist, by identity
static inline bool same_dir_name(const wchar_t *a, const wchar_t *b)
{
	wchar_t x[MAX_PATH], y[MAX_PATH];
	if (wcslen(a) >= MAX_PATH || wcslen(b) >= MAX_PATH)
		return false;
	wcscpy(x, a);
	wcscpy(y, b);
	strip_slash(x);
	strip_slash(y);
	return same_dir(x, y);
}

// ---------------------------------------------------------------- key=value text (manifest, pending file)
struct Kv { char k[48]; char v[600]; };
static inline int kv_parse(const std::vector<uint8_t> &d, Kv *out, int max)
{
	int n = 0;
	size_t i = 0;
	while (i < d.size() && n < max)
	{
		size_t e = i;
		while (e < d.size() && d[e] != '\n')
			++e;
		char buf[700];
		size_t len = e - i < sizeof(buf) - 1 ? e - i : sizeof(buf) - 1;
		memcpy(buf, d.data() + i, len);
		buf[len] = 0;
		while (len && (buf[len - 1] == '\r' || buf[len - 1] == ' '))
			buf[--len] = 0;
		i = e + 1;
		char *eq = strchr(buf, '=');
		if (!eq || buf[0] == '#')
			continue;
		*eq = 0;
		snprintf(out[n].k, sizeof(out[n].k), "%s", buf);
		snprintf(out[n].v, sizeof(out[n].v), "%s", eq + 1);
		++n;
	}
	return n;
}
static inline const char *kv_get(const Kv *kv, int n, const char *k)
{
	for (int i = 0; i < n; ++i)
		if (!strcmp(kv[i].k, k))
			return kv[i].v;
	return nullptr;
}

// ---------------------------------------------------------------- backups (spec 3.2 / 3.4)
enum Status { B_OK = 0, B_RAW = 1, B_DAMAGED = 2 };
struct FileEntry
{
	bool listed = false, present = false, match = false, parse_ok = false;
	uint32_t size = 0;
	char sha[65] = "";
	char mtime[32] = "";
	char parse[160] = "";
};
struct BackupInfo
{
	char name[128] = "";
	int status = B_DAMAGED;
	char why[200] = "";
	char created_local[32] = "", created_utc[32] = "", reason[40] = "", addon[40] = "", game_state[120] = "", summary[300] = "";
	char source[MAX_PATH * 3] = "";
	FileEntry f[kFiles];
	char manifest[2400] = "";
	unsigned suffix = 1;
	uint32_t bytes = 0;
	int root = 0;                  // the copy this entry describes: 0 = next to the profile, 1 = the second location
	unsigned copies = 0;           // bit 0: a folder of this name is next to the profile; bit 1: in the second location
};

static inline const char *status_text(int s) { return s == B_OK ? "OK" : s == B_RAW ? "raw only" : "damaged"; }

static inline bool ends_with(const wchar_t *s, const wchar_t *suf)
{
	const size_t a = wcslen(s), b = wcslen(suf);
	return a >= b && !_wcsicmp(s + a - b, suf);
}

static inline int file_index(const char *name)
{
	for (int i = 0; i < kFiles; ++i)
		if (name && !_stricmp(name, kFile8[i]))
			return i;
	return -1;
}

// reads and checks one backup folder
static inline void backup_analyse(const wchar_t *root, const wchar_t *wname, BackupInfo &b)
{
	b = BackupInfo();
	w2u(wname, b.name, sizeof(b.name));
	if (ends_with(wname, L".partial"))
	{
		snprintf(b.why, sizeof(b.why), "incomplete (.partial: the backup did not finish)");
		return;
	}
	const wchar_t *us = wcsrchr(wname, L'_');
	if (us && us[1] && wcslen(us + 1) <= 3)
		b.suffix = (unsigned)wcstoul(us + 1, nullptr, 10);
	if (!b.suffix)
		b.suffix = 1;
	wchar_t dir[MAX_PATH], mp[MAX_PATH];
	if (!join(dir, MAX_PATH, root, wname) || !join(mp, MAX_PATH, dir, kManifestName))
	{
		snprintf(b.why, sizeof(b.why), "path too long");
		return;
	}
	Blob m;
	if (!read_shared(mp, m) || !m.present)
	{
		snprintf(b.why, sizeof(b.why), "no manifest.txt (incomplete)");
		return;
	}
	size_t ml = m.d.size() < sizeof(b.manifest) - 1 ? m.d.size() : sizeof(b.manifest) - 1;
	memcpy(b.manifest, m.d.data(), ml);
	b.manifest[ml] = 0;
	static Kv kv[64];
	const int n = kv_parse(m.d, kv, 64);
	const char *tag = kv_get(kv, n, "watchmen_menu_backup");
	if (!tag || strcmp(tag, "1"))
	{
		snprintf(b.why, sizeof(b.why), "manifest.txt is not a watchmen_menu backup manifest");
		return;
	}
#define PFS_CP(field, key) do { const char *v_ = kv_get(kv, n, key); snprintf(b.field, sizeof(b.field), "%s", v_ ? v_ : ""); } while (0)
	PFS_CP(created_local, "created_local");
	PFS_CP(created_utc, "created_utc");
	PFS_CP(reason, "reason");
	PFS_CP(addon, "addon");
	PFS_CP(game_state, "game_state");
	PFS_CP(source, "source");
	PFS_CP(summary, "summary");
#undef PFS_CP
	int present_files = 0;
	bool bad = false, raw = false;
	for (int k = 1; k <= kFiles; ++k)
	{
		char key[32];
		snprintf(key, sizeof(key), "file%d", k);
		const int fi = file_index(kv_get(kv, n, key));
		if (fi < 0)
		{
			if (kv_get(kv, n, key))
				bad = true, snprintf(b.why, sizeof(b.why), "manifest names an unknown file");
			continue;
		}
		FileEntry &e = b.f[fi];
		e.listed = true;
		snprintf(key, sizeof(key), "file%d_present", k);
		const char *pv = kv_get(kv, n, key);
		e.present = !pv || strcmp(pv, "0") != 0;
		if (!e.present)
			continue;
		snprintf(key, sizeof(key), "file%d_size", k);
		const char *sv = kv_get(kv, n, key);
		e.size = sv ? (uint32_t)strtoul(sv, nullptr, 10) : 0;
		snprintf(key, sizeof(key), "file%d_sha256", k);
		const char *hv = kv_get(kv, n, key);
		snprintf(e.sha, sizeof(e.sha), "%s", hv ? hv : "");
		snprintf(key, sizeof(key), "file%d_mtime", k);
		const char *tv = kv_get(kv, n, key);
		snprintf(e.mtime, sizeof(e.mtime), "%s", tv ? tv : "");
		wchar_t fp[MAX_PATH];
		Blob fb;
		if (!join(fp, MAX_PATH, dir, kFileW[fi]) || !read_shared(fp, fb) || !fb.present)
		{
			bad = true;
			snprintf(b.why, sizeof(b.why), "%s is missing from the backup folder", kFile8[fi]);
			continue;
		}
		b.bytes += (uint32_t)fb.d.size();
		e.match = fb.d.size() == e.size && !strcmp(fb.sha, e.sha);
		if (!e.match)
		{
			bad = true;
			snprintf(b.why, sizeof(b.why), "%s does not match its manifest size / sha256", kFile8[fi]);
			continue;
		}
		++present_files;
		kpw::File kf;
		e.parse_ok = kpw::parse(fb.d.data(), fb.d.size(), kEntity[fi], kf, e.parse, sizeof(e.parse));
		if (e.parse_ok && fi == 0)
		{
			kpw::Progress g;
			e.parse_ok = kpw::decode_progress(kf, g, e.parse, sizeof(e.parse));
		}
		if (e.parse_ok)
			snprintf(e.parse, sizeof(e.parse), "ok");
		else
			raw = true;
	}
	if (!bad && present_files == 0)
		bad = true, snprintf(b.why, sizeof(b.why), "the backup holds no file");
	if (!bad && !b.created_local[0])
		bad = true, snprintf(b.why, sizeof(b.why), "the manifest has no date");
	b.bytes += (uint32_t)m.d.size();
	if (bad)
		b.status = B_DAMAGED;
	else if (raw)
	{
		b.status = B_RAW;
		snprintf(b.why, sizeof(b.why), "a file does not parse (it can be restored only as raw bytes, with a second confirmation)");
	}
	else
		b.status = B_OK, b.why[0] = 0;
}

// newest first (created_local, then the _2 / _3 suffix, then name)
static inline bool newer(const BackupInfo &a, const BackupInfo &b)
{
	const int c = strcmp(a.created_local, b.created_local);
	if (c)
		return c > 0;
	if (a.suffix != b.suffix)
		return a.suffix > b.suffix;
	return strcmp(a.name, b.name) > 0;
}

// sort key of a backup folder name <leaf>_YYYYMMDD_HHMMSS[_N][.partial]: YYYYMMDDHHMMSS * 1000 + N (N = 1 without a
// suffix); 0 for a name without a stamp (sorted as the oldest)
static inline unsigned long long name_key(const wchar_t *n)
{
	const size_t len = wcslen(n);
	unsigned long long key = 0;
	for (size_t i = 0; i + 16 <= len; ++i)
	{
		if (n[i] != L'_' || n[i + 9] != L'_')
			continue;
		bool dig = true;
		for (size_t k = 1; k <= 15 && dig; ++k)
			dig = k == 9 || (n[i + k] >= L'0' && n[i + k] <= L'9');
		if (!dig)
			continue;
		unsigned long long st = 0;
		for (size_t k = 1; k <= 15; ++k)
			if (k != 9)
				st = st * 10 + (unsigned)(n[i + k] - L'0');
		unsigned long long sfx = 1;
		if (i + 16 < len && n[i + 16] == L'_' && n[i + 17] >= L'0' && n[i + 17] <= L'9')
			sfx = wcstoul(n + i + 17, nullptr, 10) % 1000;
		key = st * 1000 + sfx; // the last stamp in the name wins
	}
	return key;
}

constexpr size_t kMaxListed = 2000; // backups analysed per location (the newest by name; the rest are only counted)

// one location: every folder name is collected first and sorted newest first by the stamp in its name, then only the
// newest kMaxListed are read and checked (preview2 review fix: the cap used to apply in FindFirstFile order, oldest first)
static inline int backup_list_one(const wchar_t *root, int root_index, std::vector<BackupInfo> &out, uint32_t *total_bytes, int *more)
{
	wchar_t pat[MAX_PATH];
	if (!root || !root[0] || !join(pat, MAX_PATH, root, L"*"))
		return 0;
	std::vector<std::pair<unsigned long long, std::wstring>> names;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(pat, &fd);
	if (h == INVALID_HANDLE_VALUE)
		return 0;
	do
	{
		if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
			continue;
		names.emplace_back(name_key(fd.cFileName), std::wstring(fd.cFileName));
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(names.begin(), names.end(), [](const std::pair<unsigned long long, std::wstring> &x, const std::pair<unsigned long long, std::wstring> &y) {
		return x.first != y.first ? x.first > y.first : x.second > y.second; });
	if (more && names.size() > kMaxListed)
		*more += (int)(names.size() - kMaxListed);
	const size_t n = names.size() < kMaxListed ? names.size() : kMaxListed;
	for (size_t i = 0; i < n; ++i)
	{
		out.emplace_back();
		backup_analyse(root, names[i].second.c_str(), out.back());
		out.back().root = root_index;
		out.back().copies = 1u << root_index;
		if (total_bytes)
			*total_bytes += out.back().bytes;
	}
	return (int)n;
}

// all backups, newest first. root2 (optional): the second location; a folder present in both is listed once (the better
// copy: OK before raw only before damaged, the one next to the profile when equal) with both bits in 'copies'.
// more (optional): folders not analysed because of the per-location cap.
static inline int backup_list(const wchar_t *root, std::vector<BackupInfo> &out, uint32_t *total_bytes = nullptr, const wchar_t *root2 = nullptr,
	int *more = nullptr)
{
	out.clear();
	if (total_bytes)
		*total_bytes = 0;
	if (more)
		*more = 0;
	backup_list_one(root, 0, out, total_bytes, more);
	if (root2 && root2[0])
	{
		std::vector<BackupInfo> b;
		backup_list_one(root2, 1, b, total_bytes, more);
		for (BackupInfo &x : b)
		{
			bool merged = false;
			for (BackupInfo &y : out)
				if (!_stricmp(x.name, y.name))
				{
					const unsigned c = y.copies | x.copies;
					if (x.status < y.status)
						y = x;
					y.copies = c;
					merged = true;
					break;
				}
			if (!merged)
				out.push_back(x);
		}
	}
	std::sort(out.begin(), out.end(), newer);
	return (int)out.size();
}

// the copy of backup 'name' to use: the one next to the profile if it is OK (or raw only with allow_raw), else the better
// of the two. dir receives its folder. Returns the BackupInfo status of the chosen copy.
static inline int backup_find(const wchar_t *root, const wchar_t *root2, const wchar_t *wname, bool allow_raw, BackupInfo &b, wchar_t *dir, size_t dn)
{
	backup_analyse(root, wname, b);
	b.root = 0;
	const bool good0 = b.status == B_OK || (b.status == B_RAW && allow_raw);
	if (!good0 && root2 && root2[0])
	{
		BackupInfo c;
		backup_analyse(root2, wname, c);
		c.root = 1;
		if (c.status < b.status)
			b = c;
	}
	if (dir && dn && !join(dir, dn, b.root ? root2 : root, wname))
		dir[0] = 0;
	return b.status;
}

static inline void now_texts(char *local, size_t ln, char *utc, size_t un, char *stamp, size_t sn)
{
	SYSTEMTIME l, u;
	GetLocalTime(&l);
	GetSystemTime(&u);
	snprintf(local, ln, "%04u-%02u-%02u %02u:%02u:%02u", l.wYear, l.wMonth, l.wDay, l.wHour, l.wMinute, l.wSecond);
	snprintf(utc, un, "%04u-%02u-%02uT%02u:%02u:%02uZ", u.wYear, u.wMonth, u.wDay, u.wHour, u.wMinute, u.wSecond);
	snprintf(stamp, sn, "%04u%02u%02u_%02u%02u%02u", l.wYear, l.wMonth, l.wDay, l.wHour, l.wMinute, l.wSecond);
}

static inline bool dir_exists(const wchar_t *p)
{
	const DWORD a = GetFileAttributesW(p);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static inline bool path_exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

// creates every missing folder of an absolute path (C:\a\b\c)
static inline bool make_dirs(const wchar_t *path)
{
	if (dir_exists(path))
		return true;
	wchar_t p[MAX_PATH];
	if (wcslen(path) >= MAX_PATH)
		return false;
	wcscpy(p, path);
	for (size_t n = wcslen(p); n > 3 && (p[n - 1] == L'\\' || p[n - 1] == L'/'); n = wcslen(p))
		p[n - 1] = 0;
	for (wchar_t *c = p + 3; *c; ++c)
		if (*c == L'\\' || *c == L'/')
		{
			const wchar_t keep = *c;
			*c = 0;
			if (!dir_exists(p) && !CreateDirectoryW(p, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
				return false;
			*c = keep;
		}
	return dir_exists(p) || CreateDirectoryW(p, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

// any sub-folder (a backup or a damaged one) in a backups folder
static inline bool has_backup_dir(const wchar_t *root)
{
	wchar_t pat[MAX_PATH];
	if (!root || !root[0] || !join(pat, MAX_PATH, root, L"*"))
		return false;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(pat, &fd);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	bool any = false;
	do
		any = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..");
	while (!any && FindNextFileW(h, &fd));
	FindClose(h);
	return any;
}

struct CreateResult
{
	bool skipped = false;          // dedupe: nothing new to save
	bool empty = false;            // refused: neither profile file exists (nothing to back up)
	char folder[128] = "";         // created folder, or the one it equals when skipped
	bool present[kFiles] = {};
	char sha[kFiles][65] = {};
	bool parse_ok[kFiles] = {};
	char summary[300] = "";
	bool copy_tried = false, copy_ok = false; // the copy in the second location
	char copy_why[300] = "";
};

// writes one complete backup folder <root>\<name>: <name>.partial, each present file with the atomic recipe,
// manifest.txt last, then the folder renamed. On failure the folder stays as .partial (listed as damaged).
static inline bool write_backup_dir(const wchar_t *root, const wchar_t *name, const Blob *src, const char *man, size_t mlen, bool make_root,
	char *why, size_t wn)
{
	if (make_root ? !make_dirs(root) : (!dir_exists(root) && !CreateDirectoryW(root, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS))
		return failf(why, wn, "cannot create the backups folder (Win32 error %lu)", GetLastError());
	wchar_t pn[140], fin[MAX_PATH], part[MAX_PATH];
	swprintf(pn, 140, L"%ls.partial", name);
	if (!join(fin, MAX_PATH, root, name) || !join(part, MAX_PATH, root, pn))
		return failf(why, wn, "path too long");
	if (path_exists(fin) || path_exists(part) || !CreateDirectoryW(part, nullptr))
		return failf(why, wn, "cannot create the backup folder (Win32 error %lu)", GetLastError());
	for (int i = 0; i < kFiles; ++i)
	{
		if (!src[i].present)
			continue;
		wchar_t fp[MAX_PATH];
		char werr[200];
		if (!join(fp, MAX_PATH, part, kFileW[i]) || !atomic_write(fp, src[i].d.data(), src[i].d.size(), werr, sizeof(werr)))
			return failf(why, wn, "writing %s into the backup failed: %s (the folder stays as .partial)", kFile8[i], werr);
	}
	wchar_t mp[MAX_PATH];
	char werr[200];
	if (!join(mp, MAX_PATH, part, kManifestName) || !atomic_write(mp, reinterpret_cast<const uint8_t *>(man), mlen, werr, sizeof(werr)))
		return failf(why, wn, "writing manifest.txt failed: %s (the folder stays as .partial)", werr);
	if (!MoveFileExW(part, fin, MOVEFILE_WRITE_THROUGH))
	{
		// build 8 (review B15): a folder rename fails with ERROR_ACCESS_DENIED / ERROR_SHARING_VIOLATION while anything inside it is
		// open (an indexer or an antivirus reading the manifest just written is the usual case): the text says "in use" so the
		// session backup's 250 ms retry applies to it as well
		const DWORD err = GetLastError();
		if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION)
			return failf(why, wn, "renaming the .partial folder failed (Win32 error %lu, the folder is in use)", err);
		return failf(why, wn, "renaming the .partial folder failed (Win32 error %lu)", err);
	}
	return true;
}

// The two profile files as a backup reads them (build 10: the read is the part that must run while the game is not
// saving or loading the profile, on the game thread; backup_store, which may run on a worker, never opens them).
struct BackupSource
{
	Blob src[kFiles];
	char parse_txt[kFiles][160] = {};
};

// part 1 of a backup: read and parse both profile files into bs; fills res (present, sha, parse_ok, summary, empty)
static inline bool backup_read(const wchar_t *profile, BackupSource &bs, CreateResult &res, char *why, size_t wn)
{
	res = CreateResult();
	bs = BackupSource();
	Blob *src = bs.src;
	char (*parse_txt)[160] = bs.parse_txt;
	for (int i = 0; i < kFiles; ++i)
	{
		wchar_t p[MAX_PATH];
		if (!join(p, MAX_PATH, profile, kFileW[i]))
			return failf(why, wn, "path too long");
		if (!read_shared(p, src[i]))
			return failf(why, wn, "cannot read %s (Win32 error %lu%s)", kFile8[i], src[i].err,
				src[i].err == ERROR_SHARING_VIOLATION || src[i].err == ERROR_LOCK_VIOLATION ? ": the file is in use" : "");
		res.present[i] = src[i].present;
		snprintf(res.sha[i], 65, "%s", src[i].sha);
		if (!src[i].present)
			continue;
		kpw::File f;
		res.parse_ok[i] = kpw::parse(src[i].d.data(), src[i].d.size(), kEntity[i], f, parse_txt[i], sizeof(parse_txt[i]));
		if (res.parse_ok[i] && i == 0)
		{
			kpw::Progress g;
			res.parse_ok[i] = kpw::decode_progress(f, g, parse_txt[i], sizeof(parse_txt[i]));
			if (res.parse_ok[i])
				kpw::summary(g, res.summary, sizeof(res.summary));
		}
	}
	if (!src[0].present && !src[1].present)
	{
		res.empty = true;
		return failf(why, wn, "neither PROGRESS.kpw nor SETTINGS.kpw exists in the profile folder");
	}
	if (!res.summary[0])
		snprintf(res.summary, sizeof(res.summary), "%s", src[0].present ? "PROGRESS.kpw does not parse" : "no PROGRESS.kpw");
	return true;
}

// part 2 of a backup: the duplicate check (dedupe), the folder <root>\<leaf>_YYYYMMDD_HHMMSS[_N] with the bytes backup_read
// read, and the copy to root2. Touches only the backup folders, so it may run on a worker thread (build 10). res is the
// one backup_read filled.
static inline bool backup_store(const wchar_t *profile, const wchar_t *root, const char *reason, const char *addon,
	const char *game_state, bool dedupe, const BackupSource &bs, CreateResult &res, char *why, size_t wn, const wchar_t *root2 = nullptr)
{
	const Blob *src = bs.src;
	res.skipped = false;
	res.folder[0] = 0;
	res.copy_tried = res.copy_ok = false;
	res.copy_why[0] = 0;
	if (dedupe)
	{
		std::vector<BackupInfo> list;
		backup_list(root, list);
		for (const BackupInfo &b : list)
			if (b.status == B_OK)
			{
				bool same = true;
				for (int i = 0; i < kFiles; ++i)
					same = same && b.f[i].present == src[i].present && (!src[i].present || !strcmp(b.f[i].sha, src[i].sha));
				if (same)
				{
					res.skipped = true;
					snprintf(res.folder, sizeof(res.folder), "%s", b.name);
					return true;
				}
				break; // only the newest OK backup counts
			}
	}
	const bool two = root2 && root2[0] && !same_dir_name(root, root2);
	char local[32], utc[32], stamp[32];
	now_texts(local, sizeof(local), utc, sizeof(utc), stamp, sizeof(stamp));
	const wchar_t *leaf = wcsrchr(profile, L'\\');
	leaf = leaf && leaf[1] ? leaf + 1 : L"Profile";
	wchar_t name[128];
	bool found = false;
	for (int k = 1; k < 1000 && !found; ++k)
	{
		if (k == 1)
			swprintf(name, 128, L"%ls_%hs", leaf, stamp);
		else
			swprintf(name, 128, L"%ls_%hs_%d", leaf, stamp, k);
		wchar_t pn[140], fin[MAX_PATH], part[MAX_PATH];
		swprintf(pn, 140, L"%ls.partial", name);
		if (!join(fin, MAX_PATH, root, name) || !join(part, MAX_PATH, root, pn))
			return failf(why, wn, "path too long");
		found = !path_exists(fin) && !path_exists(part);
		if (found && two && join(fin, MAX_PATH, root2, name) && join(part, MAX_PATH, root2, pn))
			found = !path_exists(fin) && !path_exists(part); // the same name in both locations
	}
	if (!found)
		return failf(why, wn, "cannot find a free backup folder name");
	char sub[MAX_PATH * 3];
	w2u(profile, sub, sizeof(sub));
	std::vector<char> manv(4096);   // build 10: not static (backup_store may run on a worker)
	char *man = manv.data();
	const size_t man_size = manv.size();
	int len = snprintf(man, man_size, "watchmen_menu_backup=1\r\ncreated_local=%s\r\ncreated_utc=%s\r\nreason=%s\r\naddon=%s\r\ngame_state=%s\r\nsource=%s\r\n",
		local, utc, reason, addon, game_state, sub);
	for (int i = 0; i < kFiles; ++i)
	{
		const int k = i + 1;
		if (!src[i].present)
		{
			len += snprintf(man + len, man_size - len, "file%d=%s\r\nfile%d_present=0\r\n", k, kFile8[i], k);
			continue;
		}
		char mt[32];
		ft_text(src[i].mtime, mt, sizeof(mt));
		len += snprintf(man + len, man_size - len, "file%d=%s\r\nfile%d_size=%u\r\nfile%d_sha256=%s\r\nfile%d_mtime=%s\r\nfile%d_parse=%s%s%s\r\n",
			k, kFile8[i], k, (unsigned)src[i].d.size(), k, src[i].sha, k, mt, k, res.parse_ok[i] ? "ok" : "failed (", res.parse_ok[i] ? "" : bs.parse_txt[i],
			res.parse_ok[i] ? "" : ")");
	}
	len += snprintf(man + len, man_size - len, "summary=%s\r\n", res.summary);
	if (len < 0 || (size_t)len >= man_size)
		return failf(why, wn, "manifest too long");
	if (!write_backup_dir(root, name, src, man, (size_t)len, false, why, wn))
		return false;
	w2u(name, res.folder, sizeof(res.folder));
	if (two)
	{
		res.copy_tried = true;
		res.copy_ok = write_backup_dir(root2, name, src, man, (size_t)len, true, res.copy_why, sizeof(res.copy_why));
	}
	return true;
}

// Backup of both profile files into <root>\<leaf>_YYYYMMDD_HHMMSS[_N] (spec 3.2). A parse failure does not stop it.
// root2 (optional, preview2 review fix): a second location outside the game folder that receives an identical copy;
// the backup counts as made when the copy next to the profile is complete (a failed copy is reported in res).
// backup_read + backup_store on the caller's thread (the backup made just before a restore, and the tests).
static inline bool backup_create(const wchar_t *profile, const wchar_t *root, const char *reason, const char *addon,
	const char *game_state, bool dedupe, CreateResult &res, char *why, size_t wn, const wchar_t *root2 = nullptr)
{
	BackupSource bs;
	if (!backup_read(profile, bs, res, why, wn))
		return false;
	return backup_store(profile, root, reason, addon, game_state, dedupe, bs, res, why, wn, root2);
}

// ---------------------------------------------------------------- restore (spec 3.5 file part)
enum Mask { M_PROGRESS = 1, M_SETTINGS = 2, M_BOTH = 3 };
struct RestoreResult
{
	char before[128] = "";         // the auto-before-restore backup
	bool was_empty = false;        // the profile folder held neither file: nothing to back up first (disaster recovery)
	int from_root = 0;             // the backup copy used: 0 next to the profile, 1 the second location
	bool replaced[kFiles] = {};    // the file on disk WAS replaced (also when its read-back could not be verified)
	bool unverified[kFiles] = {};  // replaced, but the read-back after the rename failed
	bool absent[kFiles] = {};      // chosen, but the backup holds no copy: left alone
	char sha[kFiles][65] = {};     // what the profile files now hold (replaced ones)
	char note[400] = "";
};

// the state of a profile file as text: its sha256, "absent", or false when it cannot be read
static inline bool file_tag(const wchar_t *profile, int i, char out[65])
{
	out[0] = 0;
	wchar_t p[MAX_PATH];
	Blob b;
	if (!join(p, MAX_PATH, profile, kFileW[i]) || !read_shared(p, b))
		return false;
	snprintf(out, 65, "%s", b.present ? b.sha : "absent");
	return true;
}

// Validates the backup (re-reads and hashes its files BEFORE anything is touched), makes the mandatory
// auto-before-restore backup, then replaces the chosen files atomically. allow_raw: a 'raw only' backup was confirmed twice.
// root2: the second backup location (the backup may be there only); the auto-before-restore backup goes to both.
static inline bool restore_with_backup(const wchar_t *profile, const wchar_t *root, const char *backup_name, int mask, bool allow_raw,
	const char *addon, const char *game_state, RestoreResult &res, char *why, size_t wn, const wchar_t *root2 = nullptr)
{
	res = RestoreResult();
	wchar_t wname[128];
	u2w(backup_name, wname, 128);
	if (!wname[0] || wcschr(wname, L'\\') || wcschr(wname, L'/') || wcsstr(wname, L".."))
		return failf(why, wn, "bad backup name");
	BackupInfo b;
	wchar_t dir[MAX_PATH];
	backup_find(root, root2, wname, allow_raw, b, dir, MAX_PATH);
	res.from_root = b.root;
	if (b.status == B_DAMAGED)
		return failf(why, wn, "the backup %s is damaged (%s); nothing restored", b.name, b.why);
	if (b.status == B_RAW && !allow_raw)
		return failf(why, wn, "the backup %s holds a file that does not parse; restore it only with the second confirmation", b.name);
	if (!dir[0])
		return failf(why, wn, "path too long");
	Blob data[kFiles];
	int chosen = 0;
	for (int i = 0; i < kFiles; ++i)
	{
		if (!(mask & (1 << i)))
			continue;
		if (!b.f[i].listed || !b.f[i].present)
		{
			res.absent[i] = true;
			continue;
		}
		wchar_t fp[MAX_PATH];
		if (!join(fp, MAX_PATH, dir, kFileW[i]) || !read_shared(fp, data[i]) || !data[i].present || strcmp(data[i].sha, b.f[i].sha) != 0)
			return failf(why, wn, "%s in the backup changed or cannot be read; nothing restored", kFile8[i]);
		kpw::File f;
		char pw[160];
		if (!allow_raw && !kpw::parse(data[i].d.data(), data[i].d.size(), kEntity[i], f, pw, sizeof(pw)))
			return failf(why, wn, "%s in the backup does not parse (%s); nothing restored", kFile8[i], pw);
		++chosen;
	}
	if (!chosen)
		return failf(why, wn, "the backup holds none of the chosen files; nothing restored");
	CreateResult cr;
	char bw[300];
	if (!backup_create(profile, root, "auto-before-restore", addon, game_state, false, cr, bw, sizeof(bw), root2))
	{
		// both profile files confirmed absent (deleted): nothing can be lost by restoring (preview2 review fix)
		if (!cr.empty)
			return failf(why, wn, "the automatic backup before the restore failed (%s); nothing restored", bw);
		res.was_empty = true;
		snprintf(res.before, sizeof(res.before), "(none: the profile folder held no profile file)");
	}
	else
		snprintf(res.before, sizeof(res.before), "%s", cr.folder);
	int len = 0;
	for (int i = 0; i < kFiles; ++i)
	{
		if (!data[i].present)
			continue;
		wchar_t tp[MAX_PATH];
		char ww[300];
		bool renamed = false;
		if (!join(tp, MAX_PATH, profile, kFileW[i]))
			return failf(why, wn, "path too long; nothing more replaced. The backup made just before is %s.", res.before);
		if (!atomic_write(tp, data[i].d.data(), data[i].d.size(), ww, sizeof(ww), &renamed))
		{
			if (renamed)
			{
				res.replaced[i] = res.unverified[i] = true;
				snprintf(res.sha[i], 65, "%s", data[i].sha);
				return failf(why, wn, "%s WAS replaced from the backup, but could not be verified: %s.%s The backup made just before is %s.", kFile8[i], ww,
					i == 1 && res.replaced[0] ? " PROGRESS.kpw was restored too." : "", res.before);
			}
			return failf(why, wn, "replacing %s failed: %s.%s The backup made just before is %s.", kFile8[i], ww,
				res.replaced[0] ? " PROGRESS.kpw WAS already restored." : "", res.before);
		}
		res.replaced[i] = true;
		snprintf(res.sha[i], 65, "%s", data[i].sha);
	}
	for (int i = 0; i < kFiles; ++i)
		if (res.absent[i] && len >= 0 && (size_t)len < sizeof(res.note))
			len += snprintf(res.note + len, sizeof(res.note) - len, "%s is not in the backup and was left as it is. ", kFile8[i]);
	if (cr.copy_tried && !cr.copy_ok && len >= 0 && (size_t)len < sizeof(res.note))
		len += snprintf(res.note + len, sizeof(res.note) - len, "(The copy of %s in the second backup location failed: %s.) ", res.before, cr.copy_why);
	return true;
}

// ---------------------------------------------------------------- pending restore (spec 3.5 'restore at next start')
// RESTORE_PENDING.txt (preview2 review fix): besides the backup's sha256 (file1_sha256 / file2_sha256) it records the
// profile files as they were when it was armed (pre1 / pre2: sha256, "absent", or missing = unknown) and how often a
// restore was started from it at a game start (attempts). The add-on runs it by itself only when each chosen file
// still equals pre<N> (or already equals the backup), it is not a raw restore, and attempts is 0.
struct Pending
{
	bool armed = false;
	char backup[128] = "";
	int mask = 0;
	bool allow_raw = false;
	char sha[kFiles][65] = {};     // the backup's files
	char pre[kFiles][65] = {};     // the profile files when armed ("" = unknown)
	int attempts = 0;              // restores started from this marker at a game start
	char armed_local[32] = "";
};
static inline bool pending_read(const wchar_t *root, Pending &p)
{
	p = Pending();
	wchar_t fp[MAX_PATH];
	Blob b;
	if (!join(fp, MAX_PATH, root, kPendingName) || !read_shared(fp, b) || !b.present)
		return false;
	Kv kv[16];
	const int n = kv_parse(b.d, kv, 16);
	const char *tag = kv_get(kv, n, "watchmen_menu_restore_pending");
	const char *bk = kv_get(kv, n, "backup"), *mk = kv_get(kv, n, "mask");
	if (!tag || strcmp(tag, "1") || !bk || !mk)
		return false;
	snprintf(p.backup, sizeof(p.backup), "%s", bk);
	p.mask = atoi(mk) & M_BOTH;
	const char *ar = kv_get(kv, n, "allow_raw");
	p.allow_raw = ar && !strcmp(ar, "1");
	for (int i = 0; i < kFiles; ++i)
	{
		char key[24];
		snprintf(key, sizeof(key), "file%d_sha256", i + 1);
		const char *v = kv_get(kv, n, key);
		snprintf(p.sha[i], 65, "%s", v ? v : "");
		snprintf(key, sizeof(key), "pre%d", i + 1);
		v = kv_get(kv, n, key);
		snprintf(p.pre[i], 65, "%s", v ? v : "");
	}
	const char *at = kv_get(kv, n, "attempts");
	p.attempts = at ? atoi(at) : 0;
	const char *t = kv_get(kv, n, "armed_local");
	snprintf(p.armed_local, sizeof(p.armed_local), "%s", t ? t : "");
	p.armed = p.mask != 0;
	return p.armed;
}
// written atomically; keeps p.armed_local when set (a rewrite with a new attempt count keeps the original time)
static inline bool pending_write(const wchar_t *root, const Pending &p, char *why, size_t wn)
{
	if (!dir_exists(root) && !CreateDirectoryW(root, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
		return failf(why, wn, "cannot create the backups folder (Win32 error %lu)", GetLastError());
	char local[32], utc[32], stamp[32];
	now_texts(local, sizeof(local), utc, sizeof(utc), stamp, sizeof(stamp));
	char t[1000];
	const int len = snprintf(t, sizeof(t), "# Watchmen Menu: restore this backup the next time the game starts (title screen, before it reads the profile).\r\n"
		"watchmen_menu_restore_pending=1\r\nbackup=%s\r\nmask=%d\r\nallow_raw=%d\r\nfile1_sha256=%s\r\nfile2_sha256=%s\r\npre1=%s\r\npre2=%s\r\nattempts=%d\r\n"
		"armed_local=%s\r\n", p.backup, p.mask, p.allow_raw ? 1 : 0, p.sha[0], p.sha[1], p.pre[0], p.pre[1], p.attempts, p.armed_local[0] ? p.armed_local : local);
	wchar_t fp[MAX_PATH];
	if (len < 0 || (size_t)len >= sizeof(t))
		return failf(why, wn, "marker text too long");
	return join(fp, MAX_PATH, root, kPendingName) && atomic_write(fp, reinterpret_cast<const uint8_t *>(t), (size_t)len, why, wn);
}
// removes the marker; retried 3 x 100 ms (a scanner may hold it briefly). err: the Win32 error of the last try.
static inline bool pending_clear(const wchar_t *root, DWORD *err = nullptr)
{
	wchar_t fp[MAX_PATH];
	if (err)
		*err = 0;
	if (!join(fp, MAX_PATH, root, kPendingName))
		return false;
	for (int t = 0; t < 4; ++t)
	{
		if (t)
			Sleep(100);
#ifdef PFS_FAULTS
		if (g_fault == 5)
		{
			if (err)
				*err = ERROR_SHARING_VIOLATION;
			continue;
		}
#endif
		if (DeleteFileW(fp))
			return true;
		const DWORD e = GetLastError();
		if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
			return true;
		if (err)
			*err = e;
	}
	return false;
}

// <profile parent>\watchmen_menu_backups
static inline bool backup_root_of(const wchar_t *profile, wchar_t *out, size_t n)
{
	wchar_t parent[MAX_PATH];
	if (wcslen(profile) >= MAX_PATH)
		return false;
	wcscpy(parent, profile);
	strip_slash(parent);
	wchar_t *s = wcsrchr(parent, L'\\');
	if (!s || s == parent)
		return false;
	*s = 0;
	if (wcslen(parent) == 2 && parent[1] == L':')
		wcscat(parent, L"\\");
	return join(out, n, parent, kBackupDirName);
}

} // namespace pfs
