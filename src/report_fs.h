// report_fs.h - "Send logs (make a report folder)" (0.2.0-preview3), file side.
// Win32 file calls only: no game memory, no add-on globals, no logging (the result comes back as text), so
// test_host/report_test.cpp runs exactly this code on a fake game folder. The add-on runs it on its own worker thread;
// the game-side snapshot (options, state, patches, counters) is made on the game thread before and handed in as text.
//
// Rules:
//   * read only, never move or delete a source file. Every source is opened GENERIC_READ with share
//     READ | WRITE | DELETE (so files that ReShade or the game hold open for writing still copy) and closed in the
//     same call; a file someone holds without read sharing is listed as "could not be read" with the Win32 error;
//   * everything is written inside <add-on dir>\watchmen_menu_reports\<YYYYMMDD_HHMMSS[_N]>\ only. The only deletes
//     are of our own files inside that new folder: an incomplete copy after a failed write, and this report's crash
//     dump copies after a disk-full error (to leave room on the drive and for REPORT.txt);
//   * wide-character APIs everywhere; paths of 240 characters or more get the \\?\ prefix (long paths);
//   * a copy is a snapshot of the size the file had when it was opened (a log that keeps growing does not keep the
//     copy running); logs bigger than max_copy are copied as their LAST max_copy bytes (noted); crash dumps bigger than
//     max_dump are skipped (noted); any other file bigger than max_copy is skipped (noted).
//   * preview3 review fixes:
//     - free space: before each copy the free space of the report folder's drive is read (GetDiskFreeSpaceExW); a copy
//       that would leave less than the reserve is skipped with a note (crash dumps: 10% of the drive, at least 1 GB and
//       at most 5 GB; other files: 256 MB). The game saves PROGRESS.kpw in place with CREATE_ALWAYS and no check
//       [spec_saves.md, code], so a full drive could cost the save. Only the newest max_dumps (2) crash dumps by write
//       time are copied (newest first); older ones are listed with size and time. After a disk-full error this report's
//       own crash dump copies are removed too (inside the new folder), and REPORT.txt is written again if it did not fit;
//     - files the add-on itself replaces (watchmen_menu.ini, PROGRESS.kpw by the save editor) and the two profile files
//       the game saves in place can be handed in already read (Input::pre, read on the game thread right after the
//       profile idle check): the worker then writes those bytes and never opens the source;
//     - a file that changed while it was copied (size or write time differ at the end, or it got shorter) is copied
//       again (3 tries, 300 ms apart) and, if it still changes, kept with a note; logs only get the "shorter" note;
//     - the preset that ReShade.ini names (PresetPath=) is copied only when it lies inside the game folder.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <string>
#include <vector>
#include <algorithm>
#include "sha256.h"

namespace rep {

constexpr uint64_t kMB = 1024ull * 1024ull;
constexpr uint64_t kMaxDumpDefault = 200 * kMB;
constexpr uint64_t kMaxCopyDefault = 64 * kMB;
constexpr uint64_t kGB = 1024ull * kMB;
constexpr uint64_t kReserveDumpMin = 1 * kGB;   // crash dumps: keep 10% of the drive free, at least this ...
constexpr uint64_t kReserveDumpMax = 5 * kGB;   // ... and at most this (10% of a 2 TB drive would block every dump)
constexpr uint64_t kReserveOther = 256 * kMB;   // the other copies (logs, ini, profile files: KB to 64 MB)
constexpr int kMaxDumpsDefault = 2;             // the newest crash dumps copied; older ones are listed only
constexpr int kChangeTries = 3;                 // a file that changes while it is copied: tries in all
static const wchar_t *const kReportsDirName = L"watchmen_menu_reports";

#ifdef REP_FAULTS
// test-only fault injection (report_test.cpp, and the add-on's self-test build): every write of a copy or of REPORT.txt
// fails with ERROR_DISK_FULL once g_fault_disk_budget bytes have been written in total (-1 = off; removing our own copy
// gives its bytes back); g_fault_mkdir: creating the report folder fails with ERROR_ACCESS_DENIED; g_fault_free /
// g_fault_total: the free / total bytes the free-space check sees (-1 = the real values, -2 = the call fails);
// g_fault_on_read: called after the first chunk of every copy has been read (the test changes the source there).
// 0.2.0-preview7 (MIN-7): 'inline', not 'static': one copy for every translation unit of the add-on (report.cpp sets them)
inline long long g_fault_disk_budget = -1;
inline bool g_fault_mkdir = false;
inline long long g_fault_free = -1, g_fault_total = -1;
inline void (*g_fault_on_read)(const std::wstring &src) = nullptr;
#endif

// progress shared with the panel: the worker writes, the panel reads (text under the lock; numbers interlocked)
struct Progress
{
	volatile LONG cancel = 0;
	CRITICAL_SECTION *lock = nullptr; // optional: without it there is no progress text
	char text[240] = "";
};
static inline void prog_set(Progress &p, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static inline void prog_set(Progress &p, const char *fmt, ...)
{
	if (!p.lock)
		return;
	char b[240];
	va_list a;
	va_start(a, fmt);
	vsnprintf(b, sizeof(b), fmt, a);
	va_end(a);
	EnterCriticalSection(p.lock);
	memcpy(p.text, b, sizeof(b));
	LeaveCriticalSection(p.lock);
}
static inline void prog_get(Progress &p, char *out, size_t n)
{
	if (!n)
		return;
	out[0] = 0;
	if (!p.lock)
		return;
	EnterCriticalSection(p.lock);
	snprintf(out, n, "%s", p.text);
	LeaveCriticalSection(p.lock);
}
static inline bool cancelled(Progress &p) { return InterlockedCompareExchange(&p.cancel, 0, 0) != 0; }

struct Cached
{
	std::wstring path;   // full path
	uint64_t size = 0;   // used only if the file still has this size
	std::string sha;     // 64 hex chars
	std::string source;  // where it came from ("Verify Dominatrix_3 files, this session")
};

struct Input
{
	std::wstring addon_path;   // full path of watchmen_menu.addon32; reports go to <its folder>\watchmen_menu_reports
	std::wstring exe_path;     // the game's exe; its folder is Data\Engine
	std::wstring reshade_dir;  // folder of ReShade.log / ReShade.ini ("" = the exe's folder)
	std::wstring profile_dir;  // SaveData\Profile1 ("" = <exe dir>\..\..\SaveData\Profile1)
	std::string version;       // add-on version text
	std::string build_check;   // build check result text
	std::string state;         // game-side snapshot (any line ends), copied into REPORT.txt as it is
	std::vector<Cached> cached;
	// files already read by the caller on the game thread (review fix): matched to a copy by dst_name; the worker writes
	// these bytes and never opens the source. A file not listed here (or with done = false) is copied by the worker.
	struct Pre
	{
		std::wstring dst_name;  // e.g. L"Profile1_PROGRESS.kpw"
		bool done = false;      // false: not read by the caller (note says why); the worker copies it itself
		bool present = false;   // read (false + err 0: not there)
		std::string data;
		FILETIME mtime = {};
		DWORD err = 0;
		std::string note;       // how it was read, or why not ("read on the game thread while the game was not saving")
	};
	std::vector<Pre> pre;
	// 0.2.0-preview6: extra files copied into a subfolder of the report (the read-only probe files of this session, probes.h):
	// src = full path, sub = subfolder name ("probes"), label = what the file is (REPORT.txt lists each like the other copies)
	struct Extra { std::wstring src; std::wstring sub; std::string label; };
	std::vector<Extra> extra;
	std::string worker_note;   // set by the worker thread before make(): its priority ("" = not shown)
	uint64_t max_dump = kMaxDumpDefault;
	uint64_t max_copy = kMaxCopyDefault;
	int max_dumps = kMaxDumpsDefault;
	uint64_t reserve_dump_min = kReserveDumpMin, reserve_dump_max = kReserveDumpMax, reserve_other = kReserveOther;
	bool fixed_time = false;   // tests: use 'when' instead of the clock
	SYSTEMTIME when = {};
};

struct Result
{
	bool folder_ok = false;    // the report folder was created
	bool report_ok = false;    // REPORT.txt was written completely
	bool was_cancelled = false;
	bool disk_full = false;
	int copied = 0, partial = 0, skipped = 0, missing = 0, failed = 0;
	std::wstring folder;       // the report folder (no \\?\ prefix)
	std::string folder8;       // the same in UTF-8
	std::string summary;       // one line for the panel and the log
	std::vector<std::string> items; // one line per file considered (copied / skipped / missing / failed, with the reason)
};

// ---------------------------------------------------------------- strings and paths
static inline std::string u8(const std::wstring &w)
{
	if (w.empty())
		return std::string();
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
	if (n <= 0)
		return std::string("?");
	std::string s((size_t)n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
	return s;
}
static inline std::wstring wide(const std::string &s)
{
	if (s.empty())
		return std::wstring();
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
	if (n <= 0)
		return std::wstring();
	std::wstring w((size_t)n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
	return w;
}
static inline std::string fmt(const char *f, ...) __attribute__((format(gnu_printf, 1, 2)));
static inline std::string fmt(const char *f, ...)
{
	char b[1024];
	va_list a;
	va_start(a, f);
	vsnprintf(b, sizeof(b), f, a);
	va_end(a);
	return std::string(b);
}
// the path as Win32 calls get it: \\?\ (or \\?\UNC\) in front of an absolute path of 240 characters or more
static inline std::wstring lp(const std::wstring &p)
{
	if (p.size() < 240 || p.compare(0, 4, L"\\\\?\\") == 0)
		return p;
	std::wstring q = p;
	std::replace(q.begin(), q.end(), L'/', L'\\');
	if (q.size() > 2 && q[1] == L':')
		return L"\\\\?\\" + q;
	if (q.compare(0, 2, L"\\\\") == 0)
		return L"\\\\?\\UNC\\" + q.substr(2);
	return q;
}
// absolute, '..' resolved, no trailing slash (not of a drive root)
static inline std::wstring full(const std::wstring &p)
{
	if (p.empty())
		return p;
	std::wstring in = p.compare(0, 4, L"\\\\?\\") == 0 ? p.substr(4) : p;
	DWORD n = GetFullPathNameW(in.c_str(), 0, nullptr, nullptr);
	if (!n)
		return in;
	std::wstring out((size_t)n, L'\0');
	n = GetFullPathNameW(in.c_str(), n, &out[0], nullptr);
	out.resize(n < out.size() ? n : out.size());
	while (out.size() > 3 && (out.back() == L'\\' || out.back() == L'/'))
		out.pop_back();
	return out;
}
static inline std::wstring join(const std::wstring &a, const std::wstring &b)
{
	if (a.empty())
		return b;
	return (a.back() == L'\\' || a.back() == L'/') ? a + b : a + L"\\" + b;
}
static inline std::wstring dir_of(const std::wstring &p)
{
	const size_t k = p.find_last_of(L"\\/");
	return k == std::wstring::npos ? std::wstring() : p.substr(0, k);
}
static inline std::wstring name_of(const std::wstring &p)
{
	const size_t k = p.find_last_of(L"\\/");
	return k == std::wstring::npos ? p : p.substr(k + 1);
}
static inline bool iends(const std::wstring &s, const wchar_t *suf)
{
	const size_t n = wcslen(suf);
	return s.size() >= n && !_wcsicmp(s.c_str() + s.size() - n, suf);
}
static inline bool ieq(const std::wstring &a, const std::wstring &b) { return !_wcsicmp(a.c_str(), b.c_str()); }

static inline std::string err_text(DWORD e)
{
	switch (e)
	{
	case ERROR_SHARING_VIOLATION: return fmt("in use by another program that does not allow reading (Win32 error %lu)", e);
	case ERROR_LOCK_VIOLATION: return fmt("part of the file is locked by another program (Win32 error %lu)", e);
	case ERROR_ACCESS_DENIED: return fmt("access denied (Win32 error %lu)", e);
	case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return fmt("the disk is full (Win32 error %lu)", e);
	case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return fmt("not found (Win32 error %lu)", e);
	case ERROR_FILENAME_EXCED_RANGE: return fmt("path too long (Win32 error %lu)", e);
	default: return fmt("Win32 error %lu", e);
	}
}
static inline std::string size_text(uint64_t n)
{
	if (n >= 10 * kMB)
		return fmt("%llu bytes (%.0f MB)", (unsigned long long)n, n / (double)kMB);
	return fmt("%llu bytes", (unsigned long long)n);
}
static inline std::string ft_text(const FILETIME &ft)
{
	FILETIME l;
	SYSTEMTIME s;
	if ((!ft.dwLowDateTime && !ft.dwHighDateTime) || !FileTimeToLocalFileTime(&ft, &l) || !FileTimeToSystemTime(&l, &s))
		return "?";
	return fmt("%04u-%02u-%02u %02u:%02u:%02u", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond);
}

struct Stat { bool ok = false; bool dir = false; uint64_t size = 0; FILETIME mtime = {}; DWORD err = 0; };
static inline Stat stat(const std::wstring &p)
{
	Stat s;
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExW(lp(p).c_str(), GetFileExInfoStandard, &a))
	{
		s.err = GetLastError();
		return s;
	}
	s.ok = true;
	s.dir = (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
	s.size = ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
	s.mtime = a.ftLastWriteTime;
	return s;
}

static inline HANDLE open_read(const std::wstring &p)
{
	return CreateFileW(lp(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
		FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
}

// "1.5 GB" / "300 MB" / "4000 bytes"
static inline std::string space_text(uint64_t n)
{
	if (n >= kGB)
		return fmt("%.1f GB", n / (double)kGB);
	if (n >= kMB)
		return fmt("%.0f MB", n / (double)kMB);
	return fmt("%llu bytes", (unsigned long long)n);
}

// free bytes (for this user, quotas included) and size of the drive that holds 'dir'
static inline bool free_space(const std::wstring &dir, uint64_t &free_b, uint64_t &total_b, DWORD &err)
{
	free_b = total_b = 0;
	err = 0;
#ifdef REP_FAULTS
	if (g_fault_free == -2)
	{
		err = ERROR_NOT_READY;
		return false;
	}
	if (g_fault_free >= 0)
	{
		free_b = (uint64_t)g_fault_free;
		total_b = g_fault_total >= 0 ? (uint64_t)g_fault_total : (uint64_t)g_fault_free;
		return true;
	}
#endif
	std::wstring d = lp(dir);
	if (!d.empty() && d.back() != L'\\')
		d += L'\\';
	ULARGE_INTEGER fr, tot, all;
	if (!GetDiskFreeSpaceExW(d.c_str(), &fr, &tot, &all))
	{
		err = GetLastError();
		return false;
	}
	free_b = fr.QuadPart;
	total_b = tot.QuadPart;
	return true;
}

// remove one of OUR OWN files inside the new report folder (an incomplete copy, or a dump copy after a disk-full error)
static inline bool remove_own(const std::wstring &p)
{
#ifdef REP_FAULTS
	const uint64_t sz = g_fault_disk_budget >= 0 ? stat(p).size : 0;
#endif
	if (!DeleteFileW(lp(p).c_str()))
		return false;
#ifdef REP_FAULTS
	if (g_fault_disk_budget >= 0)
		g_fault_disk_budget += (long long)sz; // the space comes back, as on a real drive
#endif
	return true;
}

// path lies inside folder dir (both full paths; case-insensitive)
static inline bool inside(const std::wstring &dir, const std::wstring &path)
{
	if (dir.empty() || path.size() <= dir.size() || _wcsnicmp(dir.c_str(), path.c_str(), dir.size()))
		return false;
	return dir.back() == L'\\' || path[dir.size()] == L'\\';
}

// the caller's read of a small file (watchmen_menu.ini, the two .kpw files: KB), on the game thread (review fix): shared
// read, closed in the same call; a file that grew while it was read counts as not read (the worker copies it then)
static inline Input::Pre pre_read(const std::wstring &path, const std::wstring &dst_name, const char *note)
{
	Input::Pre p;
	p.dst_name = dst_name;
	HANDLE h = open_read(path);
	if (h == INVALID_HANDLE_VALUE)
	{
		const DWORD e = GetLastError();
		p.done = true;
		p.err = (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? 0 : e;
		p.note = note;
		return p;
	}
	LARGE_INTEGER sz;
	bool ok = GetFileSizeEx(h, &sz) && sz.QuadPart >= 0 && sz.QuadPart <= (LONGLONG)kMB;
	if (ok)
	{
		p.data.resize((size_t)sz.QuadPart);
		size_t got = 0;
		while (ok && got < p.data.size())
		{
			DWORD r = 0;
			ok = ReadFile(h, &p.data[got], (DWORD)(p.data.size() - got), &r, nullptr) && r > 0;
			got += r;
		}
		DWORD extra = 0;
		char probe;
		if (ok && ReadFile(h, &probe, 1, &extra, nullptr) && extra)
			ok = false; // grew while it was read
		GetFileTime(h, nullptr, nullptr, &p.mtime);
	}
	CloseHandle(h);
	if (!ok)
	{
		p = Input::Pre();
		p.dst_name = dst_name;
		p.note = "not read on the game thread (over 1 MB, or it changed while it was read): copied by the report thread";
		return p;
	}
	p.done = p.present = true;
	p.note = note;
	return p;
}

// write with the test fault (disk full after a byte budget)
static inline bool write_all(HANDLE h, const uint8_t *d, DWORD n, DWORD &err)
{
	DWORD put = 0;
	while (put < n)
	{
		DWORD chunk = n - put, w = 0;
#ifdef REP_FAULTS
		if (g_fault_disk_budget >= 0)
		{
			if (g_fault_disk_budget == 0)
			{
				err = ERROR_DISK_FULL;
				return false;
			}
			if ((long long)chunk > g_fault_disk_budget)
				chunk = (DWORD)g_fault_disk_budget;
		}
#endif
		if (!WriteFile(h, d + put, chunk, &w, nullptr) || w == 0)
		{
			err = GetLastError() ? GetLastError() : (DWORD)ERROR_WRITE_FAULT;
			return false;
		}
#ifdef REP_FAULTS
		if (g_fault_disk_budget >= 0)
			g_fault_disk_budget -= w;
#endif
		put += w;
	}
	return true;
}

// sha256 of a file (shared read, 1 MB chunks, progress for files over 16 MB). false: cancelled or unreadable (err).
static inline bool sha_file(const std::wstring &p, Progress &pr, char out[65], DWORD &err)
{
	err = 0;
	HANDLE h = open_read(p);
	if (h == INVALID_HANDLE_VALUE)
	{
		err = GetLastError();
		return false;
	}
	LARGE_INTEGER sz;
	const uint64_t total = GetFileSizeEx(h, &sz) ? (uint64_t)sz.QuadPart : 0;
	const std::string nm = u8(name_of(p));
	std::vector<uint8_t> buf(1 << 20);
	sha256::Ctx c;
	sha256::init(c);
	uint64_t done = 0;
	bool ok = true;
	for (;;)
	{
		if (cancelled(pr))
		{
			ok = false;
			err = ERROR_CANCELLED;
			break;
		}
		DWORD got = 0;
		if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr))
		{
			ok = false;
			err = GetLastError();
			break;
		}
		if (!got)
			break;
		sha256::update(c, buf.data(), got);
		done += got;
		if (total > 16 * kMB)
			prog_set(pr, "hashing %s: %llu of %llu MB", nm.c_str(), (unsigned long long)(done / kMB), (unsigned long long)(total / kMB));
	}
	CloseHandle(h);
	if (ok)
		sha256::final_hex(c, out);
	return ok;
}

// ---------------------------------------------------------------- one copy
enum CopyStatus { CP_OK, CP_TAIL, CP_MISSING, CP_SKIPPED, CP_FAILED };
struct CopyOut { int status = CP_FAILED; uint64_t src_size = 0, bytes = 0; DWORD err = 0; std::string why; bool disk_full = false;
	bool shrank = false, changed = false; };

// src -> dst (dst is a new file in the report folder). limit: bigger sources are skipped (tail = false) or copied as
// their last 'limit' bytes (tail = true). shrank: the file got shorter while it was copied (fewer bytes than its size at
// open); changed (only with check_change): its size or write time at the end differ from those at open, or it shrank.
static inline CopyOut copy_file(const std::wstring &src, const std::wstring &dst, uint64_t limit, bool tail, Progress &pr,
	bool check_change = false)
{
	CopyOut o;
	HANDLE hs = open_read(src);
	if (hs == INVALID_HANDLE_VALUE)
	{
		o.err = GetLastError();
		if (o.err == ERROR_FILE_NOT_FOUND || o.err == ERROR_PATH_NOT_FOUND)
		{
			o.status = CP_MISSING;
			o.why = "not present";
		}
		else
			o.why = "could not be read: " + err_text(o.err);
		return o;
	}
	LARGE_INTEGER sz;
	FILETIME mt = {};
	if (!GetFileSizeEx(hs, &sz))
		sz.QuadPart = 0;
	GetFileTime(hs, nullptr, nullptr, &mt);
	o.src_size = (uint64_t)sz.QuadPart;
	uint64_t start = 0, want = o.src_size;
	if (o.src_size > limit)
	{
		if (!tail)
		{
			CloseHandle(hs);
			o.status = CP_SKIPPED;
			o.why = fmt("not copied: %s is over the limit of %s", size_text(o.src_size).c_str(), size_text(limit).c_str());
			return o;
		}
		start = o.src_size - limit;
		want = limit;
		LARGE_INTEGER to;
		to.QuadPart = (LONGLONG)start;
		SetFilePointerEx(hs, to, nullptr, FILE_BEGIN);
	}
	HANDLE hd = CreateFileW(lp(dst).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hd == INVALID_HANDLE_VALUE)
	{
		o.err = GetLastError();
		o.disk_full = o.err == ERROR_DISK_FULL || o.err == ERROR_HANDLE_DISK_FULL;
		CloseHandle(hs);
		o.why = "the copy could not be created: " + err_text(o.err);
		return o;
	}
	std::vector<uint8_t> buf(1 << 20);
	bool ok = true, write_failed = false;
	while (o.bytes < want)
	{
		if (cancelled(pr))
		{
			ok = false;
			o.err = ERROR_CANCELLED;
			o.why = "cancelled";
			break;
		}
		const DWORD ask = (DWORD)std::min<uint64_t>(buf.size(), want - o.bytes);
		DWORD got = 0;
		if (!ReadFile(hs, buf.data(), ask, &got, nullptr))
		{
			ok = false;
			o.err = GetLastError();
			o.why = "reading stopped: " + err_text(o.err);
			break;
		}
		if (!got)
		{
			o.shrank = true; // the file got shorter while we read: keep what we have, with a note
			break;
		}
#ifdef REP_FAULTS
		if (g_fault_on_read && o.bytes == 0)
			g_fault_on_read(src);
#endif
		DWORD werr = 0;
		if (!write_all(hd, buf.data(), got, werr))
		{
			ok = false;
			write_failed = true;
			o.err = werr;
			o.disk_full = werr == ERROR_DISK_FULL || werr == ERROR_HANDLE_DISK_FULL;
			o.why = "writing the copy failed: " + err_text(werr);
			break;
		}
		o.bytes += got;
	}
	if (ok)
	{
		SetFileTime(hd, nullptr, nullptr, &mt);
		o.changed = o.shrank;
		if (check_change && !o.changed)
		{
			// the same handle, read again: another program (the game's save) wrote the file while we copied it
			LARGE_INTEGER sz2;
			FILETIME mt2 = {};
			if ((GetFileSizeEx(hs, &sz2) && sz2.QuadPart != sz.QuadPart) ||
				(GetFileTime(hs, nullptr, nullptr, &mt2) && CompareFileTime(&mt2, &mt) != 0))
				o.changed = true;
		}
	}
	CloseHandle(hd);
	CloseHandle(hs);
	if (!ok)
	{
		// our own incomplete copy, inside the new report folder: removed (frees the space for REPORT.txt)
		remove_own(dst);
		o.why += " (incomplete copy removed)";
		return o;
	}
	(void)write_failed;
	o.status = start ? CP_TAIL : CP_OK;
	if (start)
		o.why = fmt("copied only the last %s of %s", size_text(want).c_str(), size_text(o.src_size).c_str());
	return o;
}

// ---------------------------------------------------------------- small readers
// up to 'max' bytes from the start (head) or the end (tail) of a file, shared read
static inline bool read_part(const std::wstring &p, size_t max, bool tail_part, std::string &out, DWORD &err)
{
	out.clear();
	err = 0;
	HANDLE h = open_read(p);
	if (h == INVALID_HANDLE_VALUE)
	{
		err = GetLastError();
		return false;
	}
	LARGE_INTEGER sz;
	uint64_t n = GetFileSizeEx(h, &sz) ? (uint64_t)sz.QuadPart : 0;
	if (tail_part && n > max)
	{
		LARGE_INTEGER to;
		to.QuadPart = (LONGLONG)(n - max);
		SetFilePointerEx(h, to, nullptr, FILE_BEGIN);
	}
	if (n > max)
		n = max;
	out.resize((size_t)n);
	size_t got = 0;
	bool ok = true;
	while (got < out.size())
	{
		DWORD r = 0;
		if (!ReadFile(h, &out[got], (DWORD)(out.size() - got), &r, nullptr))
		{
			ok = false;
			err = GetLastError();
			break;
		}
		if (!r)
			break;
		got += r;
	}
	out.resize(got);
	CloseHandle(h);
	return ok;
}

static inline std::vector<std::string> split_lines(const std::string &t)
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

// "6.x.y" from the first lines of ReShade.log ("... ReShade version '6.4.1.2016' (32-bit) ...")
static inline std::string reshade_version(const std::string &head, std::string &first_line)
{
	const std::vector<std::string> l = split_lines(head);
	first_line = l.empty() ? std::string() : l[0];
	for (size_t i = 0; i < l.size() && i < 20; ++i)
	{
		const size_t k = l[i].find("version '");
		if (k != std::string::npos)
		{
			const size_t e = l[i].find('\'', k + 9);
			if (e != std::string::npos)
				return l[i].substr(k + 9, e - k - 9);
		}
	}
	return std::string();
}

// value of key= in an ini text (first match in any section; case-insensitive key)
static inline std::string ini_value(const std::string &text, const char *key)
{
	for (const std::string &l : split_lines(text))
	{
		size_t a = 0;
		while (a < l.size() && (l[a] == ' ' || l[a] == '\t'))
			++a;
		const size_t eq = l.find('=', a);
		if (eq == std::string::npos)
			continue;
		std::string k = l.substr(a, eq - a);
		while (!k.empty() && (k.back() == ' ' || k.back() == '\t'))
			k.pop_back();
		if (_stricmp(k.c_str(), key))
			continue;
		std::string v = l.substr(eq + 1);
		while (!v.empty() && (v[0] == ' ' || v[0] == '\t'))
			v.erase(0, 1);
		while (!v.empty() && (v.back() == ' ' || v.back() == '\t'))
			v.pop_back();
		return v;
	}
	return std::string();
}

// ---------------------------------------------------------------- the folder
static inline bool make_folder(const Input &in, Result &r, std::string &why)
{
	const std::wstring addon_dir = dir_of(full(in.addon_path));
	if (addon_dir.empty())
	{
		why = "the add-on's folder is not known";
		return false;
	}
	const std::wstring root = join(addon_dir, kReportsDirName);
#ifdef REP_FAULTS
	if (g_fault_mkdir)
	{
		why = "the folder " + u8(root) + " could not be created: " + err_text(ERROR_ACCESS_DENIED);
		return false;
	}
#endif
	if (!CreateDirectoryW(lp(root).c_str(), nullptr))
	{
		const DWORD e = GetLastError();
		const Stat s = stat(root);
		if (e != ERROR_ALREADY_EXISTS || !s.dir)
		{
			why = "the folder " + u8(root) + " could not be created: " +
				(e == ERROR_ALREADY_EXISTS ? std::string("a file with that name is in the way") : err_text(e));
			return false;
		}
	}
	SYSTEMTIME t = in.when;
	if (!in.fixed_time)
		GetLocalTime(&t);
	wchar_t stamp[40];
	swprintf(stamp, 40, L"%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	for (int n = 1; n <= 99; ++n)
	{
		wchar_t name[48];
		if (n == 1)
			swprintf(name, 48, L"%ls", stamp);
		else
			swprintf(name, 48, L"%ls_%d", stamp, n);
		const std::wstring d = join(root, name);
		if (CreateDirectoryW(lp(d).c_str(), nullptr))
		{
			r.folder = d;
			r.folder8 = u8(d);
			return true;
		}
		const DWORD e = GetLastError();
		if (e != ERROR_ALREADY_EXISTS)
		{
			why = "the folder " + u8(d) + " could not be created: " + err_text(e);
			return false;
		}
	}
	why = "99 report folders with the same time already exist";
	return false;
}

// ---------------------------------------------------------------- the report
struct ListEntry { std::wstring path; std::string rel; Stat st; bool hash = false; };

static inline void list_dir(const std::wstring &dir, const std::string &prefix, std::vector<ListEntry> &out, bool hash_all, int depth)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(lp(join(dir, L"*")).c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE)
		return;
	std::vector<ListEntry> here;
	do
	{
		if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L".."))
			continue;
		ListEntry e;
		e.path = join(dir, fd.cFileName);
		e.rel = prefix + u8(fd.cFileName);
		e.st.ok = true;
		e.st.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
		e.st.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
		e.st.mtime = fd.ftLastWriteTime;
		const std::wstring n = fd.cFileName;
		e.hash = !e.st.dir && (hash_all || iends(n, L".dll") || iends(n, L".addon32") || iends(n, L".addon") || iends(n, L".exe"));
		here.push_back(e);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(here.begin(), here.end(), [](const ListEntry &a, const ListEntry &b) { return _stricmp(a.rel.c_str(), b.rel.c_str()) < 0; });
	for (const ListEntry &e : here)
	{
		out.push_back(e);
		// the add-on's data folder is listed file by file (hashed); other folders only by name
		if (e.st.dir && depth == 0 && ieq(name_of(e.path), L"watchmen_menu_data"))
			list_dir(e.path, e.rel + "\\", out, true, 1);
	}
}

static inline bool write_report_file(const std::wstring &path, const std::string &text, DWORD &err)
{
	HANDLE h = CreateFileW(lp(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
	{
		err = GetLastError();
		return false;
	}
	bool ok = write_all(h, reinterpret_cast<const uint8_t *>(text.data()), (DWORD)text.size(), err);
	if (ok && !FlushFileBuffers(h))
		ok = false, err = GetLastError();
	CloseHandle(h);
	return ok;
}

// the profile folder a report uses (the caller reads the .kpw files from the same place on the game thread)
static inline std::wstring profile_dir_of(const Input &in)
{
	return in.profile_dir.empty() ? full(join(dir_of(full(in.exe_path)), L"..\\..\\SaveData\\Profile1")) : full(in.profile_dir);
}

// The whole job. Never throws, never crashes on a missing / locked / huge file; returns false only when no folder
// could be made (nothing written then). r.report_ok tells whether REPORT.txt is complete.
static inline bool make(const Input &in, Progress &pr, Result &r)
{
	r = Result();
	const std::wstring exe = full(in.exe_path), addon = full(in.addon_path);
	const std::wstring engine = dir_of(exe), addon_dir = dir_of(addon);
	const std::wstring rsdir = in.reshade_dir.empty() ? engine : full(in.reshade_dir);
	const std::wstring prof = profile_dir_of(in);
	std::string why;
	prog_set(pr, "making the report folder");
	if (!make_folder(in, r, why))
	{
		r.summary = "Report failed: " + why + ". Nothing was written.";
		return false;
	}
	r.folder_ok = true;
	SYSTEMTIME lt, ut;
	if (in.fixed_time)
		lt = in.when;
	else
		GetLocalTime(&lt);
	GetSystemTime(&ut);

	// 1) copies, small and important first, crash dumps last (the newest first)
	struct Job { std::wstring src, dst_name; uint64_t limit; bool tail; const char *label; bool dump; bool check; };
	std::vector<Job> jobs;
	std::vector<std::string> later; // items listed after the copies (older crash dumps)
	const uint64_t mc = in.max_copy;
	const std::wstring game_root = full(join(engine, L"..\\.."));
	jobs.push_back({ join(addon_dir, L"watchmen_menu.log"), L"watchmen_menu.log", mc, true, "the add-on's log", false, false });
	jobs.push_back({ join(addon_dir, L"watchmen_menu.ini"), L"watchmen_menu.ini", mc, false, "the add-on's settings", false, true });
	jobs.push_back({ join(rsdir, L"ReShade.log"), L"ReShade.log", mc, true, "ReShade's log", false, false });
	jobs.push_back({ join(rsdir, L"ReShade.ini"), L"ReShade.ini", mc, false, "ReShade's settings", false, true });
	jobs.push_back({ join(rsdir, L"ReShadePreset.ini"), L"ReShadePreset.ini", mc, false, "ReShade's default preset", false, true });
	{
		// the preset ReShade.ini names (PresetPath=), when it is another file inside the game folder (review fix: a file
		// elsewhere on the PC is not copied, only named)
		std::string ini;
		DWORD e = 0;
		if (read_part(join(rsdir, L"ReShade.ini"), 1 << 20, false, ini, e))
		{
			std::string pp = ini_value(ini, "PresetPath");
			if (!pp.empty())
			{
				std::wstring w = wide(pp);
				std::replace(w.begin(), w.end(), L'/', L'\\');
				if (!(w.size() > 1 && (w[1] == L':' || (w[0] == L'\\' && w[1] == L'\\'))))
					w = join(rsdir, w);
				w = full(w);
				if (!ieq(w, full(join(rsdir, L"ReShadePreset.ini"))) && iends(w, L".ini"))
				{
					if (inside(game_root, w))
						jobs.push_back({ w, L"preset_" + name_of(w), mc, false, "the preset named in ReShade.ini", false, true });
					else
					{
						++r.skipped;
						r.items.push_back(fmt("skipped  preset_%s (the preset named in ReShade.ini): not copied, it is outside the game folder (%s); "
							"add it yourself if it matters", u8(name_of(w)).c_str(), u8(w).c_str()));
					}
				}
			}
		}
	}
	jobs.push_back({ join(addon_dir, L"watchmen_menu_data\\manifest.txt"), L"watchmen_menu_data_manifest.txt", mc, false, "the Dominatrix_3 manifest", false, true });
	jobs.push_back({ join(prof, L"PROGRESS.kpw"), L"Profile1_PROGRESS.kpw", mc, false, "the profile (progress)", false, true });
	jobs.push_back({ join(prof, L"SETTINGS.kpw"), L"Profile1_SETTINGS.kpw", mc, false, "the profile (settings)", false, true });
	// 0.2.0-preview6: the probe files of this session, into their own subfolder (created here; one level only)
	for (const Input::Extra &x : in.extra)
	{
		const std::wstring sub = x.sub.empty() ? std::wstring(L"probes") : x.sub;
		CreateDirectoryW(lp(join(r.folder, sub)).c_str(), nullptr);
		jobs.push_back({ x.src, sub + L"\\" + name_of(x.src), mc, false, x.label.c_str(), false, false });
	}
	{
		struct Dump { std::wstring name; uint64_t size; FILETIME mt; };
		std::vector<Dump> dumps;
		WIN32_FIND_DATAW fd;
		HANDLE h = FindFirstFileW(lp(join(engine, L"KapowMulti*.dmp")).c_str(), &fd);
		if (h != INVALID_HANDLE_VALUE)
		{
			do
				if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
					dumps.push_back({ fd.cFileName, ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow, fd.ftLastWriteTime });
			while (FindNextFileW(h, &fd));
			FindClose(h);
		}
		// newest first (review fix: the newest crash is the useful one; it is copied first, while there is the most room)
		std::sort(dumps.begin(), dumps.end(), [](const Dump &a, const Dump &b) {
			const LONG c = CompareFileTime(&a.mt, &b.mt);
			return c != 0 ? c > 0 : _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
		for (size_t i = 0; i < dumps.size(); ++i)
		{
			const Dump &d = dumps[i];
			if ((int)i < in.max_dumps)
				jobs.push_back({ join(engine, d.name), d.name, in.max_dump, false, "crash dump", true, true });
			else
				later.push_back(fmt("listed   %s (older crash dump, %s, written %s): not copied, only the newest %d are; send it only if asked",
					u8(d.name).c_str(), size_text(d.size).c_str(), ft_text(d.mt).c_str(), in.max_dumps));
		}
		if (dumps.empty())
			r.items.push_back("no crash dumps (KapowMulti*.dmp) in " + u8(engine));
	}
	// this report's own crash dump copies (path, name, item index): removed again after a disk-full error (review fix)
	struct Own { std::wstring path; std::string name; size_t item; };
	std::vector<Own> dump_copies;
	int dumps_removed = 0;
	auto drop_dumps = [&]() {
		for (const Own &d : dump_copies)
			if (remove_own(d.path))
			{
				r.items[d.item] = fmt("removed  %s (crash dump): copied, then removed again because the disk became full", d.name.c_str());
				--r.copied;
				++r.skipped;
				++dumps_removed;
			}
		dump_copies.clear();
	};
	uint64_t free0 = 0, total0 = 0;
	DWORD ferr0 = 0;
	const bool free0_ok = free_space(r.folder, free0, total0, ferr0);
	for (size_t i = 0; i < jobs.size(); ++i)
	{
		const Job &j = jobs[i];
		const std::string nm = u8(j.dst_name);
		const std::string src8 = u8(j.src);
		if (cancelled(pr))
		{
			r.was_cancelled = true;
			break;
		}
		if (r.disk_full)
		{
			++r.skipped;
			r.items.push_back(fmt("skipped  %s (%s): not tried, the disk is full", nm.c_str(), j.label));
			continue;
		}
		const Input::Pre *pre = nullptr;
		for (const Input::Pre &p : in.pre)
			if (p.dst_name == j.dst_name)
				pre = &p;
		// how many bytes this copy would add, for the free-space check
		uint64_t need = 0;
		if (pre && pre->done)
			need = pre->data.size();
		else
		{
			const Stat st = stat(j.src);
			if (st.ok && !st.dir)
				need = st.size > j.limit ? (j.tail ? j.limit : 0) : st.size; // over the limit and not a log: skipped anyway
		}
		if (need)
		{
			uint64_t fr = 0, tot = 0;
			DWORD ferr = 0;
			const bool known = free_space(r.folder, fr, tot, ferr);
			const uint64_t reserve = j.dump ? std::min(in.reserve_dump_max, std::max(in.reserve_dump_min, tot / 10)) : in.reserve_other;
			if (!known && j.dump)
			{
				++r.skipped;
				r.items.push_back(fmt("skipped  %s (%s, %s): not copied, the free space of the report folder's drive could not be read (%s)", nm.c_str(),
					j.label, size_text(need).c_str(), err_text(ferr).c_str()));
				continue;
			}
			if (known && (fr < need || fr - need < reserve))
			{
				++r.skipped;
				r.items.push_back(fmt("skipped  %s (%s, %s): not copied, only %s free on the report folder's drive; the report keeps %s free%s so the "
					"game can still save", nm.c_str(), j.label, size_text(need).c_str(), space_text(fr).c_str(), space_text(reserve).c_str(),
					j.dump ? " for crash dumps (10% of the drive, 1 to 5 GB)" : ""));
				continue;
			}
		}
		prog_set(pr, "copying %s (%u of %u)", nm.c_str(), (unsigned)(i + 1), (unsigned)jobs.size());
		const std::wstring dst = join(r.folder, j.dst_name);
		CopyOut o;
		std::string note;
		if (pre && pre->done)
		{
			// read by the caller on the game thread: write those bytes, never open the source
			if (!pre->present)
			{
				o.status = pre->err ? CP_FAILED : CP_MISSING;
				o.err = pre->err;
				o.why = pre->err ? "could not be read: " + err_text(pre->err) : std::string("not present");
			}
			else
			{
				HANDLE hd = CreateFileW(lp(dst).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
				DWORD werr = 0;
				if (hd == INVALID_HANDLE_VALUE)
				{
					o.err = GetLastError();
					o.why = "the copy could not be created: " + err_text(o.err);
				}
				else
				{
					const bool wok = write_all(hd, reinterpret_cast<const uint8_t *>(pre->data.data()), (DWORD)pre->data.size(), werr);
					if (wok)
						SetFileTime(hd, nullptr, nullptr, &pre->mtime);
					CloseHandle(hd);
					if (wok)
					{
						o.status = CP_OK;
						o.bytes = o.src_size = pre->data.size();
					}
					else
					{
						o.err = werr;
						remove_own(dst);
						o.why = "writing the copy failed: " + err_text(werr) + " (incomplete copy removed)";
					}
				}
				o.disk_full = o.err == ERROR_DISK_FULL || o.err == ERROR_HANDLE_DISK_FULL;
			}
			note = "; " + pre->note;
		}
		else
		{
			int tries = 0;
			for (;;)
			{
				o = copy_file(j.src, dst, j.limit, j.tail, pr, j.check);
				++tries;
				if (!(j.check && o.changed && o.status == CP_OK) || tries >= kChangeTries || cancelled(pr))
					break;
				remove_own(dst); // it changed while we copied it: copy it again in a moment
				Sleep(300);
			}
			if (o.status == CP_OK || o.status == CP_TAIL)
			{
				if (o.changed && j.check)
					note = fmt("; NOTE: the file changed while it was copied (%d tries; another program, probably the game, was writing it): this "
						"copy may be incomplete", tries);
				else if (o.shrank)
					note = "; NOTE: the file got shorter while it was copied";
				else if (tries > 1)
					note = fmt("; it changed while it was copied and was copied again (%d tries)", tries);
			}
			if (pre && !pre->note.empty())
				note += "; " + pre->note;
		}
		r.disk_full = r.disk_full || o.disk_full;
		switch (o.status)
		{
		case CP_OK: ++r.copied; r.items.push_back(fmt("copied   %s (%s, %s) from %s%s", nm.c_str(), j.label, size_text(o.bytes).c_str(), src8.c_str(), note.c_str())); break;
		case CP_TAIL: ++r.copied; ++r.partial; r.items.push_back(fmt("copied   %s (%s): %s, from %s%s", nm.c_str(), j.label, o.why.c_str(), src8.c_str(), note.c_str())); break;
		case CP_MISSING: ++r.missing; r.items.push_back(fmt("missing  %s (%s): not present at %s", nm.c_str(), j.label, src8.c_str())); break;
		case CP_SKIPPED: ++r.skipped; r.items.push_back(fmt("skipped  %s (%s): %s", nm.c_str(), j.label, o.why.c_str())); break;
		default: ++r.failed; r.items.push_back(fmt("FAILED   %s (%s): %s; source %s", nm.c_str(), j.label, o.why.c_str(), src8.c_str())); break;
		}
		if (j.dump && (o.status == CP_OK || o.status == CP_TAIL))
			dump_copies.push_back({ dst, nm, r.items.size() - 1 });
		if (o.status == CP_FAILED && o.err == ERROR_CANCELLED)
			r.was_cancelled = true;
		if (r.disk_full)
			drop_dumps(); // review fix: our own dump copies go too, so the drive is not left full
	}
	r.items.insert(r.items.end(), later.begin(), later.end());
	r.skipped += (int)later.size();

	// 2) the file list of Data\Engine (and of the add-on's folder when that is another one), sha256 where it helps
	std::string list;
	std::string addon_sha = "?", exe_sha = "?";
	Stat addon_st = stat(addon), exe_st = stat(exe);
	{
		std::vector<ListEntry> entries;
		list_dir(engine, "", entries, false, 0);
		std::vector<ListEntry> extra;
		if (!addon_dir.empty() && !ieq(full(addon_dir), engine))
		{
			// build 8 (review B17): the add-on loaded from another folder (Downloads, Desktop...): only the files that matter for a
			// report are listed there (add-ons, DLLs, ini and log files), not the folder's whole content
			list_dir(addon_dir, "[add-on folder] ", extra, false, 0);
			extra.erase(std::remove_if(extra.begin(), extra.end(), [](const ListEntry &e) {
				if (e.st.dir)
					return true;
				const std::wstring n = e.path;
				return !(iends(n, L".addon32") || iends(n, L".addon") || iends(n, L".dll") || iends(n, L".ini") || iends(n, L".log"));
			}), extra.end());
		}
		entries.insert(entries.end(), extra.begin(), extra.end());
		uint64_t to_hash = 0;
		for (const ListEntry &e : entries)
			to_hash += e.hash ? e.st.size : 0;
		list += fmt("%u entries; sha256 for *.dll, *.addon32, *.exe and every file in watchmen_menu_data (%llu MB to read)\r\n",
			(unsigned)entries.size(), (unsigned long long)(to_hash / kMB));
		for (size_t i = 0; i < entries.size(); ++i)
		{
			const ListEntry &e = entries[i];
			if (r.was_cancelled || cancelled(pr))
			{
				r.was_cancelled = true;
				list += "(cancelled: the add-on is unloading)\r\n";
				break;
			}
			if (e.st.dir)
			{
				list += fmt("  %-44s  <folder>              %s\r\n", e.rel.c_str(), ft_text(e.st.mtime).c_str());
				continue;
			}
			std::string sha;
			if (e.hash)
			{
				for (const Cached &c : in.cached)
					if (!c.sha.empty() && ieq(full(c.path), full(e.path)) && c.size == e.st.size)
						sha = c.sha + " (" + c.source + ")";
				if (sha.empty())
				{
					prog_set(pr, "hashing %s (%u of %u)", e.rel.c_str(), (unsigned)(i + 1), (unsigned)entries.size());
					char hx[65];
					DWORD err = 0;
					if (sha_file(e.path, pr, hx, err))
						sha = hx;
					else
					{
						if (err == ERROR_CANCELLED)
							r.was_cancelled = true;
						sha = "sha256 not computed: " + err_text(err);
					}
				}
				if (ieq(e.path, addon))
					addon_sha = sha;
				if (ieq(e.path, exe))
					exe_sha = sha;
			}
			list += fmt("  %-44s  %12llu  %s%s%s\r\n", e.rel.c_str(), (unsigned long long)e.st.size, ft_text(e.st.mtime).c_str(),
				sha.empty() ? "" : "  ", sha.c_str());
		}
	}
	char hx[65];
	DWORD herr = 0;
	if (addon_sha == "?" && addon_st.ok && !r.was_cancelled)
		addon_sha = sha_file(addon, pr, hx, herr) ? std::string(hx) : "not computed: " + err_text(herr);
	if (exe_sha == "?" && exe_st.ok && !r.was_cancelled)
		exe_sha = sha_file(exe, pr, hx, herr) ? std::string(hx) : "not computed: " + err_text(herr);

	// 3) ReShade version, the last WARN / ERROR lines of the add-on's log
	prog_set(pr, "writing REPORT.txt");
	std::string rs_head, rs_first, rs_ver;
	DWORD rerr = 0;
	const bool rs_ok = read_part(join(rsdir, L"ReShade.log"), 8192, false, rs_head, rerr);
	if (rs_ok)
		rs_ver = reshade_version(rs_head, rs_first);
	std::vector<std::string> warn;
	std::string log_tail;
	DWORD lerr = 0;
	const bool log_ok = read_part(join(addon_dir, L"watchmen_menu.log"), 8u << 20, true, log_tail, lerr);
	if (log_ok)
	{
		for (const std::string &l : split_lines(log_tail))
			if (l.find("| WARN  |") != std::string::npos || l.find("| ERROR |") != std::string::npos)
				warn.push_back(l);
		if (warn.size() > 20)
			warn.erase(warn.begin(), warn.end() - 20);
	}

	// 4) REPORT.txt (built from r, so a second write after removing dump copies has the updated list)
	auto build = [&]() {
		std::string t;
		t += "Watchmen Menu report (UTF-8 text)\r\n";
		t += "=================================\r\n";
		t += fmt("Made:           %04u-%02u-%02u %02u:%02u:%02u local, %04u-%02u-%02uT%02u:%02u:%02uZ\r\n", lt.wYear, lt.wMonth, lt.wDay, lt.wHour,
			lt.wMinute, lt.wSecond, ut.wYear, ut.wMonth, ut.wDay, ut.wHour, ut.wMinute, ut.wSecond);
		t += "Report folder:  " + r.folder8 + "\r\n";
		t += "Add-on:         Watchmen Menu " + in.version + "\r\n";
		t += "  file:         " + u8(addon) + (addon_st.ok ? ", " + size_text(addon_st.size) + ", modified " + ft_text(addon_st.mtime) : std::string(", not found")) + "\r\n";
		t += "  sha256:       " + addon_sha + "\r\n";
		t += "Game exe:       " + u8(exe) + (exe_st.ok ? ", " + size_text(exe_st.size) + ", modified " + ft_text(exe_st.mtime) : std::string(", not found")) + "\r\n";
		t += "  sha256:       " + exe_sha + "\r\n";
		t += "  build check:  " + in.build_check + "\r\n";
		if (rs_ok)
			t += "ReShade:        " + (rs_ver.empty() ? std::string("version not found in the first lines of ReShade.log") : "version " + rs_ver) +
				"\r\n  ReShade.log line 1: " + rs_first + "\r\n";
		else
			t += "ReShade:        ReShade.log " + (rerr == ERROR_FILE_NOT_FOUND || rerr == ERROR_PATH_NOT_FOUND ? std::string("not found") :
				"could not be read: " + err_text(rerr)) + " (" + u8(join(rsdir, L"ReShade.log")) + ")\r\n";
		t += "Profile folder: " + u8(prof) + "\r\n";
		if (!in.worker_note.empty())
			t += "Report thread:  " + in.worker_note + "\r\n";
		t += "Free space:     " + (free0_ok ? space_text(free0) + " free of " + space_text(total0) + " on the report folder's drive (at the start)" :
			"could not be read (" + err_text(ferr0) + ")") + "\r\n";
		if (r.was_cancelled)
			t += "\r\nCANCELLED: the add-on was unloading; this report is incomplete.\r\n";
		t += "\r\n== Game state, options, code patches and counters (taken on the game thread when the button was pressed)\r\n";
		t += in.state;
		if (!in.state.empty() && in.state.back() != '\n')
			t += "\r\n";
		t += "\r\n== Files in Data\\Engine (" + u8(engine) + ")\r\n";
		t += list;
		t += "\r\n== The last " + std::to_string(warn.size()) + " WARN / ERROR lines of watchmen_menu.log\r\n";
		if (!log_ok)
			t += "(watchmen_menu.log could not be read: " + err_text(lerr) + ")\r\n";
		else if (warn.empty())
			t += "(none)\r\n";
		for (const std::string &l : warn)
			t += l + "\r\n";
		t += fmt("\r\n== Files copied into this folder: %d copied (%d of them only the end), %d missing, %d skipped, %d failed\r\n",
			r.copied, r.partial, r.missing, r.skipped, r.failed);
		for (const std::string &l : r.items)
			t += l + "\r\n";
		t += "\r\nNothing was moved or deleted outside this folder: every file was read with shared access (read only) and copied.\r\n"
			"Large game files (block files, game.naz) are not copied.\r\n"
			"Privacy: this file and the copies hold full paths (they may include your Windows user name); a crash dump holds a copy of the\r\n"
			"game's memory at the crash. Delete anything you do not want to share before you zip this folder.\r\n";
		return t;
	};
	DWORD werr = 0;
	const std::wstring rp = join(r.folder, L"REPORT.txt");
	r.report_ok = write_report_file(rp, build(), werr);
	if (!r.report_ok) // an incomplete REPORT.txt is kept: its first part is still useful
	{
		r.disk_full = r.disk_full || werr == ERROR_DISK_FULL || werr == ERROR_HANDLE_DISK_FULL;
		const int before = dumps_removed;
		if (r.disk_full)
			drop_dumps();
		if (dumps_removed > before && remove_own(rp)) // room was made: write it once more (with the updated list)
			r.report_ok = write_report_file(rp, build(), werr);
	}
	const bool clean = r.report_ok && !r.failed && !r.was_cancelled && !r.disk_full;
	r.summary = fmt("%s: %s (%d file(s) copied, %d missing, %d skipped, %d failed%s%s)", clean ? "Report saved" : "Report saved with problems",
		r.folder8.c_str(), r.copied, r.missing, r.skipped, r.failed, r.report_ok ? "" : ("; REPORT.txt could not be written: " + err_text(werr)).c_str(),
		r.was_cancelled ? "; cancelled" : r.disk_full ? "; the disk is full" : "");
	prog_set(pr, "done");
	return true;
}

} // namespace rep
