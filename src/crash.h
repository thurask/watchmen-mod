// crash.h - crash logger (0.2.0-preview11): one log line per fatal exception (code, address as module+offset, registers,
// return addresses found on the stack, the add-on step that was running) and one minidump per session next to the log
// (preview15: written by the last-chance filter only, after its line).
// Nothing here changes the game: the handlers return "continue search", so the game and Windows handle the exception as before.
#pragma once
#include <windows.h>

// 0.2.0-preview15 (review MINOR-5): the add-on step per thread. A small fixed table (no allocation, no TLS callback) that the
// handlers and the hang watchdog can read for any thread: one slot per thread that ever marked a step, claimed on first use.
struct CrashPhaseSlot
{
	volatile LONG tid;        // 0 = free
	const char *volatile phase; // nullptr = the game's own code
};
constexpr int kCrashPhaseSlots = 8;
extern CrashPhaseSlot g_wm_phases[kCrashPhaseSlots];

// this thread's slot (claimed on first use); nullptr when all slots are taken (then this thread's steps are not marked)
inline CrashPhaseSlot *crash_slot()
{
	const LONG me = (LONG)GetCurrentThreadId();
	for (int i = 0; i < kCrashPhaseSlots; ++i)
		if (g_wm_phases[i].tid == me)
			return &g_wm_phases[i];
	for (int i = 0; i < kCrashPhaseSlots; ++i)
		if (!g_wm_phases[i].tid && !InterlockedCompareExchange(&g_wm_phases[i].tid, me, 0))
			return &g_wm_phases[i];
	return nullptr;
}
const char *crash_phase_of(DWORD tid); // the step thread 'tid' marked (nullptr = none / the game's own code)

void crash_install(HMODULE self); // AddonInit: vectored handler (first chance) + unhandled-exception filter; dbghelp loaded; dump paths
void crash_uninstall();          // AddonUninit: both removed, the hang watchdog told to stop (not waited for)
void crash_present_tick();       // 'present' (game thread): the hang watchdog's heartbeat
void crash_update_tick();        // 0.2.0-preview15: the game's scene update (scene_update_hook): the second heartbeat
void crash_watchdog_rest(const char *why); // 0.2.0-preview15 (review MAJOR-3): the device / swap chain is going away: no hang check
                                           // until the next 'present'

// plain marker for a sequence of steps (scene_update_hook); nullptr = back in the game's code
inline void crash_phase(const char *p)
{
	if (CrashPhaseSlot *s = crash_slot())
		s->phase = p;
}

// scoped marker (hooks that run inside the game's code): the previous step is put back on return
struct CrashPhase
{
	CrashPhaseSlot *slot;
	const char *prev;
	explicit CrashPhase(const char *p) : slot(crash_slot()), prev(slot ? slot->phase : nullptr)
	{
		if (slot)
			slot->phase = p;
	}
	~CrashPhase()
	{
		if (slot)
			slot->phase = prev;
	}
	CrashPhase(const CrashPhase &) = delete;
	CrashPhase &operator=(const CrashPhase &) = delete;
};
