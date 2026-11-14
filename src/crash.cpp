// crash.cpp - Watchmen Menu: crash logger (0.2.0-preview11). A crash used to end watchmen_menu.log in the middle of a STATUS
// block with nothing to say where it happened. Two read-only handlers now write what is known at that moment:
//  - a vectored handler (first chance) for the fatal exception codes below, outside ntdll / kernel32 / kernelbase (Windows
//    raises and handles its own faults there): one "CRASH?" line each, at most four per session. "?" because the game could
//    still handle the exception itself (no handler for these codes is known in the game; not established);
//  - the unhandled-exception filter (last chance, the process is about to end): one "CRASH" line.
// 0.2.0-preview15 (review MINOR-1, MAJOR-2): only the last-chance filter writes a minidump (watchmen_menu_crash.dmp next to the
// log, replaced by the next crash), and only after its line is in the log; the result follows on a second line. A first-chance
// exception the game handles itself no longer stalls the game for a dump or uses up the session's one dump. dbghelp.dll is
// loaded once at install (on the loader thread), so no handler and no watchdog loads a library.
// Both handlers return "continue search", so the game, ReShade and Windows see the exception exactly as before. Lines are
// written to the log handle directly (no lock: the crashed thread may hold it); nothing goes to ReShade.log from here.
#include "wm_common.h"
#include "crash.h"
#include <dbghelp.h>

CrashPhaseSlot g_wm_phases[kCrashPhaseSlots] = {};

const char *crash_phase_of(DWORD tid)
{
	for (int i = 0; i < kCrashPhaseSlots; ++i)
		if (g_wm_phases[i].tid == (LONG)tid)
			return g_wm_phases[i].phase;
	return nullptr;
}

// another thread's marked step (for the crash line when the faulting thread has none); nullptr when no other thread marked one
static const char *other_phase(DWORD me, DWORD *tid)
{
	for (int i = 0; i < kCrashPhaseSlots; ++i)
	{
		const LONG t = g_wm_phases[i].tid;
		const char *p = g_wm_phases[i].phase;
		if (t && t != (LONG)me && p)
		{
			*tid = (DWORD)t;
			return p;
		}
	}
	return nullptr;
}

typedef BOOL(WINAPI *Mdw)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
	PMINIDUMP_CALLBACK_INFORMATION);
static Mdw g_mdw = nullptr; // MiniDumpWriteDump, resolved in crash_install (review MAJOR-2 / NIT-7)

static PVOID g_veh = nullptr;
static wchar_t g_hang_path[MAX_PATH] = L"";
// hang watchdog: the game thread's last 'present' (crash_present_tick) and scene update (crash_update_tick), a thread that
// checks them once a second
static volatile ULONGLONG g_last_present = 0, g_last_update = 0;
static volatile DWORD g_game_tid = 0;
static HANDLE volatile g_game_thread = nullptr;
static HANDLE g_wd_thread = nullptr, g_wd_stop = nullptr;
static volatile LONG g_hang_dumped = 0;
static LPTOP_LEVEL_EXCEPTION_FILTER g_prev_filter = nullptr;
static bool g_filter_set = false;
static wchar_t g_dump_path[MAX_PATH] = L"";
static volatile LONG g_busy = 0, g_first_n = 0, g_dumped = 0;
static volatile LONG g_last_code = 0, g_last_addr = 0;
static char g_line[2048]; // one writer at a time (g_busy); static so a stack overflow still has room
static char g_so_line[256]; // the stack overflow line (review MINOR-4)

static bool is_fatal(DWORD code)
{
	switch (code)
	{
	case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_PRIV_INSTRUCTION:
	case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_STACK_OVERFLOW: case EXCEPTION_IN_PAGE_ERROR:
	case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: case 0xC0000374 /* heap corruption */:
		return true;
	default:
		return false;
	}
}

static const char *code_name(DWORD code)
{
	switch (code)
	{
	case EXCEPTION_ACCESS_VIOLATION: return "access violation";
	case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
	case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
	case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
	case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
	case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
	case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds";
	case 0xC0000374: return "heap corruption";
	default: return "exception";
	}
}

// "Module.dll+0x1234" or "0x12345678 (no module)"
static void where(uintptr_t a, char *out, size_t n, char *base_name = nullptr, size_t base_n = 0)
{
	HMODULE m = nullptr;
	if (base_name && base_n)
		base_name[0] = '\0';
	if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCSTR>(a), &m) || !m)
	{
		snprintf(out, n, "0x%08X (no module)", (unsigned)a);
		return;
	}
	char path[MAX_PATH] = "";
	GetModuleFileNameA(m, path, sizeof(path));
	const char *b = path;
	for (const char *p = path; *p; ++p)
		if (*p == '\\' || *p == '/')
			b = p + 1;
	snprintf(out, n, "0x%08X = %s+0x%X", (unsigned)a, *b ? b : "?", (unsigned)(a - reinterpret_cast<uintptr_t>(m)));
	if (base_name && base_n)
		snprintf(base_name, base_n, "%s", b);
}

static bool system_module(const char *b)
{
	return !lstrcmpiA(b, "ntdll.dll") || !lstrcmpiA(b, "kernel32.dll") || !lstrcmpiA(b, "kernelbase.dll");
}

static bool executable(uintptr_t a)
{
	MEMORY_BASIC_INFORMATION mbi;
	if (!VirtualQuery(reinterpret_cast<LPCVOID>(a), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT)
		return false;
	return (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

static void put(const char *s, int len)
{
	if (len <= 0)
		return;
	if (g_log_file != INVALID_HANDLE_VALUE)
	{
		DWORD w = 0;
		WriteFile(g_log_file, s, (DWORD)len, &w, nullptr);
	}
	else
		OutputDebugStringA(s);
}

// a second short line after the main one (the dump result); the caller holds g_busy
static void put_note(const char *lvl_name, const char *what, const char *note)
{
	SYSTEMTIME t;
	GetLocalTime(&t);
	char b[400];
	const int n = snprintf(b, sizeof(b), "%04u-%02u-%02u %02u:%02u:%02u.%03u | %s | %s%s\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
		t.wMilliseconds, lvl_name, what, note);
	put(b, n < 0 ? 0 : n >= (int)sizeof(b) ? (int)sizeof(b) - 1 : n);
}

// the crash dump keeps the referenced memory (the faulting state is what matters); the hang dump is small (review MAJOR-2): the
// process is frozen while it is written
static void dump_to(const wchar_t *path, const char *file, EXCEPTION_POINTERS *ep, MINIDUMP_TYPE type, char *note, size_t note_n)
{
	if (!g_mdw)
	{
		snprintf(note, note_n, "Minidump: not written (dbghelp.dll was not available at start-up).");
		return;
	}
	HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
	{
		snprintf(note, note_n, "Minidump: not written (could not create %s, error %lu).", file, GetLastError());
		return;
	}
	MINIDUMP_EXCEPTION_INFORMATION mei;
	mei.ThreadId = GetCurrentThreadId();
	mei.ExceptionPointers = ep;
	mei.ClientPointers = FALSE;
	const BOOL ok = g_mdw(GetCurrentProcess(), GetCurrentProcessId(), f, type, ep ? &mei : nullptr, nullptr, nullptr);
	const DWORD err = ok ? 0 : GetLastError();
	CloseHandle(f);
	if (ok)
		snprintf(note, note_n, "Minidump: %s next to this log (send it with the logs).", file);
	else
		snprintf(note, note_n, "Minidump: failed (error %lu).", err);
}

static const MINIDUMP_TYPE kCrashDumpType = (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
static const MINIDUMP_TYPE kHangDumpType = (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo);

static char *put_hex(char *p, uint32_t v)
{
	*p++ = '0', *p++ = 'x';
	for (int i = 7; i >= 0; --i)
		*p++ = "0123456789ABCDEF"[(v >> (i * 4)) & 15];
	return p;
}

static char *put_str(char *p, const char *s)
{
	while (*s)
		*p++ = *s++;
	return p;
}

// review MINOR-4: on a stack overflow the faulting thread has about one page left. Fixed text, no module lookup, no printf, no
// clock, no dump (MiniDumpWriteDump needs far more stack than is left).
static void report_stack_overflow(const EXCEPTION_RECORD *er, bool last_chance)
{
	char *p = g_so_line;
	p = put_str(p, "0000-00-00 00:00:00.000 | ERROR | ");
	p = put_str(p, last_chance ? "CRASH (unhandled): the game closes now: " : "CRASH? (first chance; the game may still handle it): ");
	p = put_str(p, "stack overflow (0xC00000FD) at ");
	p = put_hex(p, (uint32_t)reinterpret_cast<uintptr_t>(er->ExceptionAddress));
	p = put_str(p, ", thread ");
	p = put_hex(p, GetCurrentThreadId());
	p = put_str(p, "; a short line (little stack left), no time, no minidump.\r\n");
	put(g_so_line, (int)(p - g_so_line));
}

// one line (plus a dump-result line on the last chance); returns false when another thread is writing one (then this exception
// is not logged)
static bool report(EXCEPTION_POINTERS *ep, bool last_chance)
{
	if (InterlockedExchange(&g_busy, 1))
		return false;
	const EXCEPTION_RECORD *er = ep->ExceptionRecord;
	const CONTEXT *cx = ep->ContextRecord;
	const DWORD code = er->ExceptionCode;
	if (code == EXCEPTION_STACK_OVERFLOW)
	{
		report_stack_overflow(er, last_chance);
		InterlockedExchange(&g_busy, 0);
		return true;
	}
	const uintptr_t addr = reinterpret_cast<uintptr_t>(er->ExceptionAddress);
	char at[160], base[MAX_PATH];
	where(addr, at, sizeof(at), base, sizeof(base));
	if (!last_chance && system_module(base) && code != 0xC0000374)
	{
		InterlockedExchange(&g_busy, 0);
		return true; // Windows' own probing faults: not ours to report
	}
	const bool same = last_chance && (LONG)code == g_last_code && (LONG)addr == g_last_addr;
	g_last_code = (LONG)code;
	g_last_addr = (LONG)addr;

	SYSTEMTIME t;
	GetLocalTime(&t);
	char what[96] = "";
	if (code == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
		snprintf(what, sizeof(what), " %s 0x%08X", er->ExceptionInformation[0] == 1 ? "writing" : er->ExceptionInformation[0] == 8 ? "executing" : "reading",
			(unsigned)er->ExceptionInformation[1]);
	const DWORD me = GetCurrentThreadId();
	const char *ph = crash_phase_of(me);
	DWORD ot = 0;
	const char *oph = ph ? nullptr : other_phase(me, &ot);
	char phase[200];
	if (ph)
		snprintf(phase, sizeof(phase), "add-on step on this thread: %s", ph);
	else if (oph)
		snprintf(phase, sizeof(phase), "this thread was in the game's code (thread %lu was in the add-on step: %s)", (unsigned long)ot, oph);
	else
		snprintf(phase, sizeof(phase), "no add-on step was running (the game's own code)");
	int n = snprintf(g_line, sizeof(g_line),
		"%04u-%02u-%02u %02u:%02u:%02u.%03u | ERROR | %s: %s (0x%08lX)%s at %s, thread %lu; %s.",
		t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
		last_chance ? (same ? "CRASH (unhandled, the same exception as the line above): the game closes now" : "CRASH (unhandled): the game closes now")
					: "CRASH? (first chance; the game may still handle it)",
		code_name(code), (unsigned long)code, what, at, (unsigned long)me, phase);
	if (n < 0 || n >= (int)sizeof(g_line))
		n = (int)sizeof(g_line) - 1;
	if (!same)
	{
		// registers, then up to 10 return-address-like values on the stack (inside a module's executable pages)
		int m = snprintf(g_line + n, sizeof(g_line) - n, " eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX ebp=%08lX esp=%08lX. Stack:",
			cx->Eax, cx->Ebx, cx->Ecx, cx->Edx, cx->Esi, cx->Edi, cx->Ebp, cx->Esp);
		if (m > 0 && n + m < (int)sizeof(g_line))
			n += m;
		// the committed stack region holding esp ends at the stack base (the stack grows down; the guard page lies below esp)
		MEMORY_BASIC_INFORMATION smb;
		const uintptr_t lo = cx->Esp;
		const uintptr_t hi = VirtualQuery(reinterpret_cast<LPCVOID>(lo), &smb, sizeof(smb)) && smb.State == MEM_COMMIT
			? reinterpret_cast<uintptr_t>(smb.BaseAddress) + smb.RegionSize : 0;
		int found = 0;
		if (lo && hi > lo && (lo & 3) == 0)
			for (uintptr_t p = lo; p + 4 <= hi && p < lo + 4096 && found < 10; p += 4)
			{
				const uintptr_t v = *reinterpret_cast<const uint32_t *>(p);
				if (v < 0x10000 || !executable(v))
					continue;
				char w[160];
				where(v, w, sizeof(w));
				if (strstr(w, "(no module)"))
					continue;
				m = snprintf(g_line + n, sizeof(g_line) - n, " %s", w + 13 /* drop "0x12345678 = " */);
				if (m <= 0 || n + m >= (int)sizeof(g_line) - 200)
					break;
				n += m;
				++found;
			}
		if (!found && n + 8 < (int)sizeof(g_line))
			n += snprintf(g_line + n, sizeof(g_line) - n, " (none)");
	}
	if (n + 2 < (int)sizeof(g_line))
	{
		g_line[n++] = '\r';
		g_line[n++] = '\n';
	}
	put(g_line, n); // the line first: the dump below can fail or block (review MAJOR-2)
	if (last_chance && g_dump_path[0] && !InterlockedExchange(&g_dumped, 1))
	{
		char note[200];
		dump_to(g_dump_path, "watchmen_menu_crash.dmp", ep, kCrashDumpType, note, sizeof(note));
		put_note("ERROR", "CRASH: ", note);
	}
	InterlockedExchange(&g_busy, 0);
	return true;
}

static LONG CALLBACK crash_veh(EXCEPTION_POINTERS *ep)
{
	// NIT-1: one atomic step decides whether this exception gets one of the four lines
	if (ep && ep->ExceptionRecord && is_fatal(ep->ExceptionRecord->ExceptionCode) && g_first_n < 4 && InterlockedIncrement(&g_first_n) <= 4)
		report(ep, false);
	return EXCEPTION_CONTINUE_SEARCH;
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep)
{
	if (ep && ep->ExceptionRecord)
		report(ep, true);
	return g_prev_filter ? g_prev_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

#ifdef WM_SELFTEST
// OFFLINE TEST BUILD: the host calls the last-chance filter with a made-up exception (a real unhandled one would end the host)
extern "C" __declspec(dllexport) LONG wm_test_crash_filter(EXCEPTION_POINTERS *ep) { return crash_filter(ep); }
#endif

// ---------------------------------------------------------------------------------------------------------------------------------
// Hang watchdog. A hang ends the log without any line (the game thread loops or waits, nothing faults). When the game thread has
// not reached ReShade's 'present' for 20 s (g_hang_ms), one "HANG?" line: where that thread is (eip, module+offset, the add-on
// step, return addresses on its stack, when the game's scene update last ran) and then watchmen_menu_hang.dmp (small: thread
// list, registers and stacks; once per session) with a second line for its result. The thread is suspended only for
// GetThreadContext and a copy of its stack; module names are looked up after it runs again (the loader lock it may hold).
// Not a hang (an INFO line, no dump): the game's own WaitMessage (window inactive), a wait inside user32.dll or binkw32.dll (a
// message box, a modal window, a video), the main menu (the game is closing or loading from it), and anything after ReShade's
// destroy_swapchain / destroy_device (the game is quitting or re-creating its device) until the next 'present' (review MAJOR-3).
// "?" because a long load can also stop presenting; a line "the game thread is back" follows then.
#ifdef WM_SELFTEST
static volatile LONG g_hang_ms = 0x7FFFFFFF; // OFFLINE TEST BUILD: off unless a test sets it (the host's sections pause between frames)
extern "C" __declspec(dllexport) void wm_test_hang_ms(long ms) { InterlockedExchange(&g_hang_ms, ms > 0 ? ms : 0x7FFFFFFF); }
#else
static volatile LONG g_hang_ms = 20000;
#endif

static const uint32_t kGameWaitMessageRet = 0x0045D47D;

void crash_present_tick()
{
	const DWORD me = GetCurrentThreadId();
	if (g_game_tid != me)
	{
		// review MINOR-2: the old handle is never closed (the watchdog may hold a copy); one handle per change of the presenting
		// thread, which does not happen in practice
		HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, me);
		g_game_tid = me;
		InterlockedExchangePointer(const_cast<HANDLE *>(&g_game_thread), h);
	}
	g_last_present = GetTickCount64();
}

void crash_update_tick()
{
	g_last_update = GetTickCount64();
}

void crash_watchdog_rest(const char *why)
{
	if (!g_last_present)
		return;
	g_last_present = 0;
	wlog(lvl::info, "Hang watchdog resting: %s. It checks again from the next frame.", why);
}

// the first return-address-like value on the copied stack that lies in a module other than ntdll / kernel32 / kernelbase / win32u
static bool first_caller(const uint32_t *stack, int nstack, char *mod, size_t mod_n)
{
	for (int i = 0; i < nstack && i < 256; ++i)
	{
		const uintptr_t v = stack[i];
		if (v < 0x10000 || !executable(v))
			continue;
		char w[160], b[MAX_PATH];
		where(v, w, sizeof(w), b, sizeof(b));
		if (!b[0] || system_module(b) || !lstrcmpiA(b, "win32u.dll"))
			continue;
		snprintf(mod, mod_n, "%s", b);
		return true;
	}
	return false;
}

// 0 = not an idle wait; 1 = the game's own WaitMessage: its main loop calls it (0x45D477) while its window is inactive or
// minimised [measured: build 11 HANG? lines on alt-tab, return address 0x45D47D on top of the stack]; 2 = review MINOR-3: the first
// caller outside the system modules is user32.dll (a message box, a modal window, a message wait) or binkw32.dll (a video);
// 'caller' gets its name
static int idle_kind(const uint32_t *stack, int nstack, char *caller, size_t caller_n)
{
	for (int i = 0; i < nstack && i < 16; ++i)
		if (stack[i] == kGameWaitMessageRet)
			return 1;
	caller[0] = '\0';
	if (first_caller(stack, nstack, caller, caller_n) && (!lstrcmpiA(caller, "user32.dll") || !lstrcmpiA(caller, "binkw32.dll")))
		return 2;
	return 0;
}
#ifdef WM_SELFTEST
// OFFLINE TEST BUILD: the idle test on a made-up stack (the host cannot block inside user32 the way Windows does: Wine's
// message waits go straight to win32u)
extern "C" __declspec(dllexport) int wm_test_hang_idle(const uint32_t *stack, int n, char *caller, int caller_n)
{
	return idle_kind(stack, n, caller, (size_t)caller_n);
}
#endif

// returns true when the game thread was only waiting (no HANG? line, no dump)
static bool hang_report(ULONGLONG silent_ms)
{
	HANDLE th = g_game_thread;
	const DWORD tid = g_game_tid;
	CONTEXT cx;
	memset(&cx, 0, sizeof(cx));
	cx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
	static uint32_t stack[1024];
	int nstack = 0;
	bool got = false;
	if (th && SuspendThread(th) != (DWORD)-1)
	{
		got = GetThreadContext(th, &cx) != 0;
		MEMORY_BASIC_INFORMATION smb;
		if (got && cx.Esp && (cx.Esp & 3) == 0 && VirtualQuery(reinterpret_cast<LPCVOID>(cx.Esp), &smb, sizeof(smb)) && smb.State == MEM_COMMIT)
		{
			const uintptr_t hi = reinterpret_cast<uintptr_t>(smb.BaseAddress) + smb.RegionSize;
			for (uintptr_t p = cx.Esp; p + 4 <= hi && nstack < 1024; p += 4)
				stack[nstack++] = *reinterpret_cast<const uint32_t *>(p);
		}
		ResumeThread(th);
	}
	char caller[MAX_PATH] = "";
	const int why = idle_kind(stack, nstack, caller, sizeof(caller));
	if (why == 1)
	{
		wlog(lvl::info, "HANG? no: the game thread (%lu) is in the game's own WaitMessage (0x45D477) for %.1f s: its window is inactive or minimised.",
			(unsigned long)tid, silent_ms / 1000.0);
		return true;
	}
	if (why == 2)
	{
		wlog(lvl::info, "HANG? no: the game thread (%lu) has waited inside %s for %.1f s (%s); no dump.", (unsigned long)tid, caller,
			silent_ms / 1000.0, !lstrcmpiA(caller, "binkw32.dll") ? "a video" : "a message box, a modal window or a message wait");
		return true;
	}
	if (InterlockedExchange(&g_busy, 1))
		return false;
	SYSTEMTIME t;
	GetLocalTime(&t);
	const char *ph = crash_phase_of(tid);
	char phase[200];
	if (ph)
		snprintf(phase, sizeof(phase), "add-on step on that thread: %s", ph);
	else
		snprintf(phase, sizeof(phase), "%s", "no add-on step was running on it (the game's own code)");
	// IMPROVEMENTS-3: the second heartbeat separates "render stopped" (the update still runs: device lost, a long Present) from
	// "the game thread stopped"
	const ULONGLONG lu = g_last_update, now = GetTickCount64();
	char upd[120];
	if (!lu)
		snprintf(upd, sizeof(upd), "the game's scene update has not run in this session");
	else if (now - lu < 2000)
		snprintf(upd, sizeof(upd), "the game's scene update still runs (%.1f s ago): drawing stopped, not the game", (now - lu) / 1000.0);
	else
		snprintf(upd, sizeof(upd), "the game's scene update stopped too (last %.1f s ago)", (now - lu) / 1000.0);
	int n = snprintf(g_line, sizeof(g_line), "%04u-%02u-%02u %02u:%02u:%02u.%03u | ERROR | HANG? the game thread (%lu) has not reached 'present' for %.1f s "
		"(a long load can do this too); %s; %s.", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, (unsigned long)tid,
		silent_ms / 1000.0, phase, upd);
	if (n < 0 || n >= (int)sizeof(g_line))
		n = (int)sizeof(g_line) - 1;
	if (got)
	{
		char at[160];
		where(cx.Eip, at, sizeof(at));
		int m = snprintf(g_line + n, sizeof(g_line) - n, " At %s; eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX ebp=%08lX esp=%08lX. Stack:", at,
			cx.Eax, cx.Ebx, cx.Ecx, cx.Edx, cx.Esi, cx.Edi, cx.Ebp, cx.Esp);
		if (m > 0 && n + m < (int)sizeof(g_line))
			n += m;
		int found = 0;
		for (int i = 0; i < nstack && found < 12; ++i)
		{
			const uintptr_t v = stack[i];
			if (v < 0x10000 || !executable(v))
				continue;
			char w[160];
			where(v, w, sizeof(w));
			if (strstr(w, "(no module)"))
				continue;
			m = snprintf(g_line + n, sizeof(g_line) - n, " %s", w + 13);
			if (m <= 0 || n + m >= (int)sizeof(g_line) - 200)
				break;
			n += m;
			++found;
		}
		if (!found && n + 8 < (int)sizeof(g_line))
			n += snprintf(g_line + n, sizeof(g_line) - n, " (none)");
	}
	else if (n + 80 < (int)sizeof(g_line))
		n += snprintf(g_line + n, sizeof(g_line) - n, " (its registers could not be read)");
	if (n + 2 < (int)sizeof(g_line))
		g_line[n++] = '\r', g_line[n++] = '\n';
	put(g_line, n); // the line first (review MAJOR-2)
	if (g_hang_path[0] && !InterlockedExchange(&g_hang_dumped, 1))
	{
		char note[200];
		dump_to(g_hang_path, "watchmen_menu_hang.dmp", nullptr, kHangDumpType, note, sizeof(note));
		put_note("ERROR", "HANG?: ", note);
	}
	InterlockedExchange(&g_busy, 0);
	return false;
}

static DWORD WINAPI watchdog(void *param)
{
	HANDLE stop = param; // its own event (review MAJOR-3: crash_uninstall signals it and does not wait; the thread closes it)
	bool reported = false, was_idle = false;
	ULONGLONG since = 0;
	while (WaitForSingleObject(stop, 1000) == WAIT_TIMEOUT)
	{
		const ULONGLONG last = g_last_present, now = GetTickCount64();
		if (!last)
		{
			reported = false; // resting (crash_watchdog_rest) or not armed yet
			continue;
		}
		if (!reported && now - last >= (ULONGLONG)g_hang_ms)
		{
			reported = true;
			since = last;
			if (*static_cast<volatile bool *>(&g_at_menu))
			{
				// review MAJOR-3: no frames at the main menu = the game is closing (or loading from the menu): never suspend the
				// thread or dump the process then
				wlog(lvl::info, "No frames for %.1f s at the main menu (the game is closing or loading): not a hang, no dump.", (now - last) / 1000.0);
				was_idle = true;
			}
			else
				was_idle = hang_report(now - last);
		}
		else if (reported && last != since)
		{
			reported = false;
			if (was_idle)
				wlog(lvl::info, "The game is drawing again (no frames for %.1f s).", (last - since) / 1000.0);
			else
				wlog(lvl::info, "HANG? cleared: the game thread reached 'present' again after %.1f s.", (last - since) / 1000.0);
		}
	}
	CloseHandle(stop);
	return 0;
}

void crash_install(HMODULE self)
{
	char why[200];
	if (!wm_module_file(self, L"watchmen_menu_crash.dmp", 0, g_dump_path, why, sizeof(why)))
		g_dump_path[0] = L'\0';
	if (!wm_module_file(self, L"watchmen_menu_hang.dmp", 0, g_hang_path, why, sizeof(why)))
		g_hang_path[0] = L'\0';
	// review MAJOR-2 / NIT-7: dbghelp once, here (the loader thread, already inside the loader), never in a handler or the watchdog
	if (!g_mdw)
	{
		HMODULE dh = LoadLibraryExW(L"dbghelp.dll", nullptr, 0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
		g_mdw = dh ? reinterpret_cast<Mdw>(reinterpret_cast<void *>(GetProcAddress(dh, "MiniDumpWriteDump"))) : nullptr;
	}
	g_last_present = 0; // armed by the first 'present'
	g_last_update = 0;
	if (!g_wd_thread)
	{
		g_wd_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		g_wd_thread = g_wd_stop ? CreateThread(nullptr, 0, &watchdog, g_wd_stop, 0, nullptr) : nullptr;
		if (!g_wd_thread && g_wd_stop)
		{
			CloseHandle(g_wd_stop);
			g_wd_stop = nullptr;
		}
	}
	if (!g_veh)
		g_veh = AddVectoredExceptionHandler(0 /* last in the list: other handlers see it first */, &crash_veh);
	if (!g_filter_set)
	{
		g_prev_filter = SetUnhandledExceptionFilter(&crash_filter);
		g_filter_set = true;
	}
	wlog(lvl::info, "Crash logger: %s; a crash writes a CRASH line here%s; hang watchdog %s (%.0f s without 'present').",
		g_veh ? "on" : "vectored handler not available, last-chance filter only",
		!g_dump_path[0] ? " (no minidump: the install path is too long)" : g_mdw ? " and watchmen_menu_crash.dmp next to this log"
																		  : " (no minidump: dbghelp.dll not available)",
		g_wd_thread ? "on" : "not started", g_hang_ms / 1000.0);
}

void crash_uninstall()
{
	if (g_wd_thread)
	{
		// review MAJOR-3: signal only. A join here could wait 5 s if this ever runs inside the loader (DLL detach); the add-on is
		// pinned, so the thread's code stays valid until it has seen the event and closed it
		SetEvent(g_wd_stop);
		CloseHandle(g_wd_thread);
		g_wd_thread = g_wd_stop = nullptr;
	}
	g_last_present = 0;
	if (g_veh)
	{
		RemoveVectoredExceptionHandler(g_veh);
		g_veh = nullptr;
	}
	if (g_filter_set)
	{
		// only if nobody replaced ours since; otherwise leave the chain as it is (the add-on is pinned, ours stays callable)
		LPTOP_LEVEL_EXCEPTION_FILTER cur = SetUnhandledExceptionFilter(g_prev_filter);
		if (cur != &crash_filter)
			SetUnhandledExceptionFilter(cur);
		g_filter_set = false;
	}
}
