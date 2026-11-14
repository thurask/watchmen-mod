// probes.h - Watchmen Menu 0.2.0-preview6: read-only data probes, the file side (shared by every feature group).
//
// A probe is a checkbox in the "Probes (read-only, for the next test session)" section of the overlay. While it runs it
// writes plain text lines to one file:
//     <add-on dir>\watchmen_menu_reports\probes\<name>_<YYYYMMDD_HHMMSS>.log
// and logs "Probe <name>: started (<what>)." / "Probe <name>: finished, <n> lines, file <path>." in watchmen_menu.log.
// Every file opened in this session is remembered; "Send logs (make a report folder)" copies them into the report's
// probes\ subfolder (report_fs.h Input::extra) and lists them in REPORT.txt.
//
// Rules: game thread only ('present'); never from a hook (hooks fill fixed rings that 'present' formats); no game memory
// is read or written here. Included through wm_common.h (0.2.0-preview7; before: by watchmen_menu.cpp after wlog()).
#pragma once
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>
#include <vector>

namespace probe {

struct File
{
	HANDLE h = INVALID_HANDLE_VALUE;
	int lines = 0;
	int budget = 0;             // 0 = no limit
	bool active = false;
	char name[48] = "";
	char path8[MAX_PATH * 3] = "";
	char last8[MAX_PATH * 3] = ""; // the last finished file (panel line)
};

// 0.2.0-preview7 (MIN-7): 'inline', not 'static': the add-on is several translation units and they must share ONE list (the probe
// files are opened in the group units, "Send logs" in report.cpp reads the list)
inline std::vector<std::wstring> g_session;   // every probe file opened in this session (for "Send logs")
inline int g_open_errors = 0;

static inline std::wstring addon_dir_w(HMODULE m)
{
	wchar_t p[MAX_PATH];
	const DWORD n = GetModuleFileNameW(m, p, MAX_PATH);
	if (n == 0 || n >= MAX_PATH)
		return std::wstring();
	wchar_t *slash = wcsrchr(p, L'\\');
	if (!slash)
		return std::wstring();
	slash[1] = 0;
	return p;
}

// <add-on dir>\watchmen_menu_reports\probes (created when missing); empty on failure
static inline std::wstring dir_w(HMODULE m)
{
	std::wstring d = addon_dir_w(m);
	if (d.empty())
		return d;
	d += L"watchmen_menu_reports";
	CreateDirectoryW(d.c_str(), nullptr);
	d += L"\\probes";
	if (!CreateDirectoryW(d.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
		return std::wstring();
	const DWORD a = GetFileAttributesW(d.c_str());
	return (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ? d : std::wstring();
}

static inline std::string u8(const std::wstring &w)
{
	char b[MAX_PATH * 3];
	b[0] = 0;
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, sizeof(b), nullptr, nullptr);
	return b;
}

static inline void raw(File &f, const char *s, size_t n)
{
	if (f.h == INVALID_HANDLE_VALUE)
		return;
	DWORD w = 0;
	WriteFile(f.h, s, (DWORD)n, &w, nullptr);
}

// opens a new file; err gets the reason on failure
static inline bool open(File &f, HMODULE m, const char *name, int budget, const char *header, char *err, size_t errn)
{
	char keep[sizeof(f.last8)];
	snprintf(keep, sizeof(keep), "%s", f.last8);
	f = File();
	snprintf(f.last8, sizeof(f.last8), "%s", keep);
	snprintf(f.name, sizeof(f.name), "%s", name);
	const std::wstring d = dir_w(m);
	if (d.empty())
	{
		++g_open_errors;
		snprintf(err, errn, "the folder watchmen_menu_reports\\probes next to the add-on could not be created (error %lu)", GetLastError());
		return false;
	}
	SYSTEMTIME t;
	GetLocalTime(&t);
	wchar_t wn[64], stamp[32];
	MultiByteToWideChar(CP_UTF8, 0, name, -1, wn, 64);
	swprintf(stamp, 32, L"%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	std::wstring p;
	for (int k = 1; k < 100; ++k)
	{
		wchar_t file[160];
		if (k == 1)
			swprintf(file, 160, L"\\%ls_%ls.log", wn, stamp);
		else
			swprintf(file, 160, L"\\%ls_%ls_%d.log", wn, stamp, k);
		p = d + file;
		f.h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (f.h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS)
			break;
	}
	if (f.h == INVALID_HANDLE_VALUE)
	{
		++g_open_errors;
		snprintf(err, errn, "the file %s could not be created (error %lu)", u8(p).c_str(), GetLastError());
		return false;
	}
	snprintf(f.path8, sizeof(f.path8), "%s", u8(p).c_str());
	g_session.push_back(p);
	f.active = true;
	f.budget = budget;
	f.lines = 0;
	if (header && *header)
	{
		raw(f, header, strlen(header));
		raw(f, "\r\n", 2);
	}
	return true;
}

// one line (CRLF added); false when the budget is used up (the caller then finishes the probe)
static inline bool line(File &f, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
static inline bool line(File &f, const char *fmt, ...)
{
	if (!f.active)
		return false;
	if (f.budget && f.lines >= f.budget)
		return false;
	char b[4096];
	va_list a;
	va_start(a, fmt);
	int n = vsnprintf(b, sizeof(b) - 2, fmt, a);
	va_end(a);
	if (n < 0)
		return true;
	if (n > (int)sizeof(b) - 3)
		n = (int)sizeof(b) - 3;
	b[n++] = '\r';
	b[n++] = '\n';
	raw(f, b, (size_t)n);
	++f.lines;
	return !(f.budget && f.lines >= f.budget);
}

static inline void close(File &f)
{
	if (f.h != INVALID_HANDLE_VALUE)
	{
		FlushFileBuffers(f.h);
		CloseHandle(f.h);
	}
	f.h = INVALID_HANDLE_VALUE;
	if (f.active)
		snprintf(f.last8, sizeof(f.last8), "%s", f.path8);
	f.active = false;
}

} // namespace probe
