// core.cpp - Watchmen Menu: logging, safe memory access, build check, game model helpers, code patching, CRC32 of the code
// section. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single watchmen_menu.cpp;
// include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "bordello.h"

// =====================================================================================================
// Logging (thread safe: the Bordello hook may run on a loader thread)
// =====================================================================================================
CRITICAL_SECTION g_log_lock;
bool g_log_lock_ready = false;
HANDLE g_log_file = INVALID_HANDLE_VALUE;
static wchar_t g_log_path[MAX_PATH] = L"";
char g_log_path_utf8[MAX_PATH * 3] = "";

// 0.2.0-preview7 (review finding MIN-13): the add-on's own file name, for the log and the settings file (GetModuleFileNameW). The
// self-test build lets the host replace it with the environment variable WM_SELFTEST_MODULE_PATH, so a long install path can be
// tested without one (what is under test is the add-on's reaction, not Wine's MAX_PATH handling). A result >= n means "did not fit"
// for both (GetModuleFileNameW truncates and returns n; GetEnvironmentVariableW returns the size it would need).
DWORD wm_module_path(HMODULE self, wchar_t *buf, DWORD n)
{
#ifdef WM_SELFTEST
	const DWORD e = GetEnvironmentVariableW(L"WM_SELFTEST_MODULE_PATH", buf, n);
	if (e > 0)
		return e;
#endif
	return GetModuleFileNameW(self, buf, n);
}

// 0.2.0-preview7 (MIN-13): the folder of the add-on + 'name' into out (MAX_PATH), or false with the reason in 'why'. 'extra': the
// longest suffix the caller adds to that file name (".tmp" for the settings file), so every file it uses fits in MAX_PATH - 1.
bool wm_module_file(HMODULE self, const wchar_t *name, size_t extra, wchar_t *out, char *why, size_t why_n)
{
	wchar_t path[MAX_PATH];
	out[0] = 0;
	const DWORD n = wm_module_path(self, path, MAX_PATH);
	if (n == 0)
		return snprintf(why, why_n, "GetModuleFileNameW failed (error %lu)", GetLastError()), false;
	if (n >= MAX_PATH)
		return snprintf(why, why_n, "the install path is too long (%d or more characters; Windows allows %d)", MAX_PATH, MAX_PATH - 1), false;
	wchar_t *slash = wcsrchr(path, L'\\');
	if (!slash)
		return snprintf(why, why_n, "the add-on's path has no folder"), false;
	const size_t need = (size_t)(slash - path) + 1 + wcslen(name) + extra;
	if (need > MAX_PATH - 1)
		return snprintf(why, why_n, "the install path is too long (%u characters; Windows allows %d)", (unsigned)need, MAX_PATH - 1), false;
	slash[1] = L'\0';
	wcscat(path, name);
	wcscpy(out, path);
	why[0] = 0;
	return true;
}

void log_open(HMODULE self)
{
	// 0.2.0-preview7 (MIN-13): a path that does not fit is no longer silent: one warning in ReShade.log (this log cannot hold it)
	static bool warned = false;
	char why[160];
	wchar_t path[MAX_PATH];
	if (!wm_module_file(self, L"watchmen_menu.log", 0, path, why, sizeof(why)))
	{
		// the panel's "Log file:" line must not show the path of an earlier load (the add-on is pinned, so these survive a reload)
		g_log_path[0] = L'\0';
		g_log_path_utf8[0] = '\0';
		if (!warned)
		{
			char m[220];
			snprintf(m, sizeof(m), "[watchmen_menu] watchmen_menu.log disabled: %s", why);
			reshade::log::message(reshade::log::level::warning, m);
		}
		warned = true;
		return;
	}
	wcscpy(g_log_path, path);
	WideCharToMultiByte(CP_UTF8, 0, g_log_path, -1, g_log_path_utf8, sizeof(g_log_path_utf8), nullptr, nullptr);
	g_log_file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (g_log_file == INVALID_HANDLE_VALUE)
		g_log_path_utf8[0] = '\0'; // the panel then says "Log file: (could not open)"
}

#ifdef WM_SELFTEST
// 0.2.0-preview7 OFFLINE TEST BUILD ONLY: counters the host reads (VirtualQuery calls, truncated log messages)
volatile LONG g_test_vq = 0, g_test_log_trunc = 0;
extern "C" __declspec(dllexport) long wm_test_vq_calls() { return InterlockedCompareExchange(&g_test_vq, 0, 0); }
extern "C" __declspec(dllexport) long wm_test_log_truncations() { return InterlockedCompareExchange(&g_test_log_trunc, 0, 0); }
#endif

// 0.2.0-preview7 (review finding MAJ-1): 4096-byte message (was 1024: the STATUS line was cut at 1023 characters [measured: every
// STATUS line of the offline run was 1057 bytes and ended inside '| phys'). Runs on loader threads too, so no allocation: two stack
// buffers (about 8.2 KB); the ReShade copy is built in the line buffer after the WriteFile. A message that still does not fit ends
// in " [truncated]" (and counts in the self-test build), so a cut line is never silent again.
void wlog(lvl level, const char *fmt, ...)
{
	static const char kTrunc[] = " [truncated]";
	char msg[4096];
	va_list args;
	va_start(args, fmt);
	const int need = vsnprintf(msg, sizeof(msg), fmt, args);
	va_end(args);
	msg[sizeof(msg) - 1] = '\0';
	if (need < 0 || need >= (int)sizeof(msg))
	{
		memcpy(msg + sizeof(msg) - sizeof(kTrunc), kTrunc, sizeof(kTrunc)); // includes the NUL
#ifdef WM_SELFTEST
		InterlockedIncrement(&g_test_log_trunc);
#endif
	}

	SYSTEMTIME t;
	GetLocalTime(&t);
	char line[sizeof(msg) + 64];
	const char *tag = level == lvl::error ? "ERROR" : level == lvl::warn ? "WARN " : "INFO ";
	int len = snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u.%03u | %s | %s\r\n",
		t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, tag, msg);
	if (len < 0)
		return;
	if (len >= (int)sizeof(line))
		len = (int)sizeof(line) - 1; // cannot happen: 34 + 4095 + 2 < 4160

	if (g_log_lock_ready)
		EnterCriticalSection(&g_log_lock);
	if (g_log_file != INVALID_HANDLE_VALUE)
	{
		DWORD written = 0;
		WriteFile(g_log_file, line, (DWORD)len, &written, nullptr);
	}
	if (g_log_lock_ready)
		LeaveCriticalSection(&g_log_lock);

	// Warnings and errors also go to ReShade.log, so one file shows them in context (the line buffer is free again).
	if (level != lvl::info)
	{
		snprintf(line, sizeof(line), "[watchmen_menu] %s", msg);
		reshade::log::message(level == lvl::error ? reshade::log::level::error : reshade::log::level::warning, line);
	}
}

// =====================================================================================================
// Safe memory access (VirtualQuery before every access)
// =====================================================================================================
// Per-frame cache of regions already found accessible, used only on the game thread during one game_step() (cleared at its
// start and at its end; the camera / physics / ai_heroes phases own their begin / end the same way), so a frame with many
// enemies does not need hundreds of VirtualQuery calls. Other threads (the Bordello hooks) use a hook-local cache or none.
// 0.2.0-preview7 (review finding MIN-1): the policy lives in rcache.h: 64 entries (was 16) with least-recently-used replacement
// (before, every region after the 16th was a VirtualQuery on every access [code]; offline: 202 VirtualQuery calls and 137 us per
// game_step in a frame with 40 more enemies in 40 regions, 47 calls and 40 us after [measured under Wine]). Writes through range_ok()
// never use the per-frame cache: each write asks VirtualQuery for itself [code] (40 writes in that frame: +40 calls [measured under
// Wine], well under the 200 that would have kept writes cached). What is accepted: a cached READ trusts a region for the rest of one
// game_step (40-60 us offline [measured under Wine]), not a whole 16 ms frame as the review put it; a region another thread frees
// inside that window would turn the read into a fault (the same window every VirtualQuery design has, widened from one call to one
// game_step) [inferred].
RCache g_rcache;
DWORD g_rcache_thread = 0;

void rcache_begin_frame()
{
	rc::clear(g_rcache);
	g_rcache_thread = GetCurrentThreadId();
}

void rcache_end_frame()
{
	rc::clear(g_rcache);
	g_rcache_thread = 0;
}

// c: optional cache of regions already found accessible (the per-frame one, or a hook's own local one)
#ifdef WM_SELFTEST
// 0.2.0-preview7 (NIT-7): every range check (cached or not), so the host can count checks next to VirtualQuery calls
static volatile LONG g_test_rq = 0;
extern "C" __declspec(dllexport) long wm_test_range_checks() { return InterlockedCompareExchange(&g_test_rq, 0, 0); }
#endif
bool range_query(uintptr_t addr, size_t size, bool write, RCache *c)
{
#ifdef WM_SELFTEST
	InterlockedIncrement(&g_test_rq);
#endif
	if (addr < 0x10000 || size == 0 || addr + size < addr)
		return false;
	if (c && rc::lookup(*c, addr, size, write))
		return true;
	uintptr_t cur = addr;
	const uintptr_t end = addr + size;
	while (cur < end)
	{
		MEMORY_BASIC_INFORMATION mbi;
#ifdef WM_SELFTEST
		InterlockedIncrement(&g_test_vq);
#endif
		if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) != sizeof(mbi))
			return false;
		if (mbi.State != MEM_COMMIT)
			return false;
		const DWORD p = mbi.Protect;
		if (p & (PAGE_NOACCESS | PAGE_GUARD))
			return false;
		const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
			PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
		const DWORD writable = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
		if (!(p & (write ? writable : readable)))
			return false;
		const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
		if (region_end <= cur)
			return false;
		if (c)
			rc::insert(*c, reinterpret_cast<uintptr_t>(mbi.BaseAddress), region_end, (p & writable) != 0);
		cur = region_end;
	}
	return true;
}

// =====================================================================================================
// Build check (research item 7)
// =====================================================================================================
bool g_build_ok = false;
char g_build_msg[256] = "not checked";
bool g_text_crc_ok = true;   // code section CRC32 equals the reference exe (shown as a warning if not)
uint32_t g_text_crc = 0;

#ifdef WM_SELFTEST
// OFFLINE TEST BUILD ONLY (test_host/, run under Wine): the test host builds fake game objects at the real
// addresses, so the exe identity check is replaced. The release build never defines WM_SELFTEST.
bool check_build()
{
	// the identity the host stands for: WM_SELFTEST_EXE=retail runs the whole suite as KapowMulti.exe (CRC32 required: with
	// WM_SELFTEST_BADCRC set the add-on is refused, as on the real retail exe), otherwise as KapowMultiDEDRM.exe
	g_exe_retail = false;
	g_exe_name = nullptr;
	char idv[16] = "";
	const bool retail = GetEnvironmentVariableA("WM_SELFTEST_EXE", idv, sizeof(idv)) && !strcmp(idv, "retail");
	const game::KnownExe *known = game::known_exe(retail ? game::ExeKind::retail : game::ExeKind::dedrm);
	// v0.2: the two core items that the add-on itself patches are still checked here (the host puts the real bytes
	// there), so the test proves that a stale patch from an earlier load is restored BEFORE the build check.
	for (const game::Signature &s : game::kSignatures)
		if (s.va == game::kDecreaseHealth && (!range_ok(s.va, 16, false) || memcmp(reinterpret_cast<const void *>(s.va), s.bytes, 16) != 0))
		{
			snprintf(g_build_msg, sizeof(g_build_msg), "code bytes differ at 0x%08X (%s)", (unsigned)s.va, s.what);
			return false;
		}
	uint32_t slot1 = 0;
	if (!rd(game::kSceneUpdateSlot, slot1) || slot1 != game::kSceneUpdate)
	{
		snprintf(g_build_msg, sizeof(g_build_msg), "vtable slots differ: [0x9FD310]=0x%08X", slot1);
		return false;
	}
	char bad[8];
	if (known->crc_required && GetEnvironmentVariableA("WM_SELFTEST_BADCRC", bad, sizeof(bad)))
	{
		snprintf(g_build_msg, sizeof(g_build_msg), "%s: the code section CRC32 is 0x%08X, not 0x%08X (its wrapper has not put the original code in place)",
			known->name, game::kTextCrc32 ^ 1u, game::kTextCrc32);
		return false;
	}
	g_exe_retail = retail;
	g_exe_name = known->name;
	snprintf(g_build_msg, sizeof(g_build_msg), "SELFTEST build: exe identity check bypassed; identity %s%s", known->name,
		known->crc_required ? ", code CRC32 verified" : "");
	return true;
}
#else
bool check_build()
{
	g_exe_retail = false; // a reload starts from nothing
	g_exe_name = nullptr;
	const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
	if (base != game::kImageBase)
	{
		snprintf(g_build_msg, sizeof(g_build_msg), "exe is loaded at 0x%08X, expected 0x00400000", (unsigned)base);
		return false;
	}
	uint32_t e_lfanew = 0, sig = 0, stamp = 0, size_of_image = 0, entry = 0;
	if (!rd(base + 0x3C, e_lfanew) || !rd(base + e_lfanew, sig) || sig != 0x00004550 ||
		!rd(base + e_lfanew + 8, stamp) || !rd(base + e_lfanew + 0x18 + 0x10, entry) ||
		!rd(base + e_lfanew + 0x18 + 0x38, size_of_image))
	{
		snprintf(g_build_msg, sizeof(g_build_msg), "cannot read the exe's PE header");
		return false;
	}
	const game::KnownExe *known = game::known_exe(stamp, size_of_image, entry);
	const game::ExeKind kind = known ? known->kind : game::ExeKind::none;
	if (kind == game::ExeKind::none)
	{
		snprintf(g_build_msg, sizeof(g_build_msg),
			"PE header differs: TimeDateStamp 0x%08X (want 0x%08X), SizeOfImage 0x%08X (want 0x%08X or retail 0x%08X), entry 0x%08X (want 0x%08X or retail 0x%08X)",
			stamp, game::kTimeDateStamp, size_of_image, game::kSizeOfImage, game::kRetailSizeOfImage, entry, game::kEntryPointRva,
			game::kRetailEntryPointRva);
		return false;
	}
	for (const game::Signature &s : game::kSignatures)
	{
		uint8_t buf[16];
		if (!range_ok(s.va, 16, false))
		{
			snprintf(g_build_msg, sizeof(g_build_msg), "cannot read code at 0x%08X (%s)", (unsigned)s.va, s.what);
			return false;
		}
		memcpy(buf, reinterpret_cast<const void *>(s.va), 16);
		if (memcmp(buf, s.bytes, 16) != 0)
		{
			snprintf(g_build_msg, sizeof(g_build_msg), "code bytes differ at 0x%08X (%s)", (unsigned)s.va, s.what);
			return false;
		}
	}
	uint32_t slot1 = 0, slot2 = 0;
	if (!rd(game::kSceneUpdateSlot, slot1) || slot1 != game::kSceneUpdate ||
		!rd(game::kFragmentReadHeaderSlot, slot2) || slot2 != game::kFragmentReadHeader)
	{
		// 0.2.0-preview7 (review finding NIT-10): the other cause a user can have: an older copy of this add-on under another file name
		// (ReShade loads every *.addon32 in its folder), whose hooks are in the slots. Longest text: 2 x 8 hex digits; it fits g_build_msg
		// (the static_assert; the message is 160 characters [measured: the format with 0xFFFFFFFF twice])
#define WM_SLOT_MSG "vtable slots differ: [0x9FD310]=0x%08X, [0xA35F44]=0x%08X (another mod hooking them, or a stale copy of this add-on loaded under a different file name?)"
		static_assert(sizeof(WM_SLOT_MSG) - 1 - 2 * 4 + 2 * 8 < sizeof(g_build_msg), "the slot message fits g_build_msg");
		snprintf(g_build_msg, sizeof(g_build_msg), WM_SLOT_MSG, slot1, slot2);
#undef WM_SLOT_MSG
		return false;
	}
	if (known->crc_required)
	{
		// the wrapper decrypts .text before the game's own code runs (and so before ReShade loads add-ons, inside CreateDevice);
		// the whole-section CRC32 proves it is the reference code, not just the 14 sites above
		const bool readable = range_ok(game::kImageBase + game::kTextRva, game::kTextSize, false);
		const uint32_t crc = readable ? text_crc_now() : 0;
		if (!game::exe_code_ok(kind, crc))
		{
			snprintf(g_build_msg, sizeof(g_build_msg), "%s: the code section CRC32 is %s0x%08X, not 0x%08X (its wrapper has not put the original code in place)",
				known->name, readable ? "" : "unreadable, ", crc, game::kTextCrc32);
			return false;
		}
	}
	g_exe_retail = kind == game::ExeKind::retail;
	g_exe_name = known->name;
	snprintf(g_build_msg, sizeof(g_build_msg), "%s%s, TimeDateStamp 0x%08X, %u signatures match", known->name,
		known->crc_required ? ", code CRC32 verified" : "", stamp, (unsigned)(sizeof(game::kSignatures) / sizeof(game::kSignatures[0])));
	return true;
}
#endif

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n) // plain zlib CRC32 (start with 0)
{
	static uint32_t table[256];
	static bool init = false;
	if (!init)
	{
		for (uint32_t i = 0; i < 256; ++i)
		{
			uint32_t c = i;
			for (int k = 0; k < 8; ++k)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		init = true;
	}
	uint32_t c = crc ^ 0xFFFFFFFFu;
	for (size_t i = 0; i < n; ++i)
		c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
	return c ^ 0xFFFFFFFFu;
}

// =====================================================================================================
// Game model (read-only helpers)
// =====================================================================================================
uintptr_t members_of(uintptr_t entity)
{
	return entity ? rdp(entity + game::kEntMembers) : 0;
}

// Number of elements and element i of a script list(entity) (layout read from 0x664DD8). 0.2.0-preview7 (MIN-8): wrappers
// around script_list.h; the bound of each is explicit.
// count, cut to 1024 (0 for a null list without reading the type info)
int list_count(uintptr_t list)
{
	GlobalMem g;
	int32_t s;
	return list ? slist::count(g, list, game::kEntityListTI, s, slist::Bound::cap1024()) : 0;
}
// element i WITHOUT an index check (as before: callers check i against list_count; list_at in cam_game.cpp is the checked one)
uintptr_t list_get(uintptr_t list, int i)
{
	GlobalMem g;
	return slist::get_unchecked(g, list, game::kEntityListTI, i);
}
// Copy all elements of a list(entity) into out[] (one pass); returns the number copied (count cut to 1024, then to max_out).
int list_read(uintptr_t list, uintptr_t *out, int max_out)
{
	GlobalMem g;
	return slist::read(g, list, game::kEntityListTI, out, max_out, slist::Bound::cap1024());
}

bool in_array(const uintptr_t *a, int n, uintptr_t v)
{
	for (int i = 0; i < n; ++i)
		if (a[i] == v)
			return true;
	return false;
}

// ClassType_IsDerivedFrom 0x596D7B re-done as a read-only walk over the parent links.
// Script class objects live for the whole game, so the answer per (class, base) is cached (game thread only).
struct ClassAnswer { uintptr_t cls, base; bool yes; };
static ClassAnswer g_class_cache[64];
int g_class_cache_n = 0;

// build 10 (build-8 review leftover): THE class-parent walk (from script class object cls to base, depth 32); every caller uses it
bool hk_class_derives(RCache &c, uintptr_t cls, uintptr_t base)
{
	for (int depth = 0; cls && base && depth < 32; ++depth)
	{
		if (cls == base)
			return true;
		cls = hrdp(c, cls + game::kScriptClassParent);
	}
	return false;
}

// the entity's own script class derives from base (a class object, not its global)
bool hk_derives(RCache &c, uintptr_t entity, uintptr_t base)
{
	const uintptr_t ct = entity ? hrdp(c, entity + game::kEntClassType) : 0;
	const uintptr_t start = ct ? hrdp(c, ct + game::kClassTypeScriptClass) : 0;
	return start && hk_class_derives(c, start, base);
}

// THE IsAIPartner rule: the game's CharacterRoot.IsAIPartner 0x678254 on a member block: playable definition (def members
// +0x4C != -1), no player controller, AI brain faction (+0x8C on the brain node) not 1 = ENEMY. 1 = partner, 0 = not,
// -1 = a read failed (the definition, the brain or one of the two fields)
int hk_ai_partner(RCache &c, uintptr_t m)
{
	int32_t playable = -1, faction = -1;
	const uintptr_t dm = hrdp(c, hrdp(c, m + game::kCR_Def) + game::kEntMembers);
	const uintptr_t brain = hrdp(c, m + game::kCR_AiBrain);
	if (!dm || !brain || !hrd(c, dm + game::kDef_Playable, playable) || !hrd(c, brain + game::kBrain_Faction, faction))
		return -1;
	return hrdp(c, m + game::kCR_PlayerCtrl) == 0 && playable != -1 && faction != 1 ? 1 : 0;
}

// game thread: hk_derives with the per-(class, base) answer cache
bool derives_from_base(uintptr_t entity, uintptr_t base)
{
	const uintptr_t ct = entity ? rdp(entity + game::kEntClassType) : 0;
	const uintptr_t start = ct ? rdp(ct + game::kClassTypeScriptClass) : 0;
	if (!start || !base)
		return false;
	for (int i = 0; i < g_class_cache_n; ++i)
		if (g_class_cache[i].cls == start && g_class_cache[i].base == base)
			return g_class_cache[i].yes;
	RCache c;
	c.n = 0;
	const bool yes = hk_class_derives(c, start, base);
	if (g_class_cache_n < 64)
		g_class_cache[g_class_cache_n++] = { start, base, yes };
	return yes;
}

bool derives_from(uintptr_t entity, uintptr_t class_global)
{
	return derives_from_base(entity, rdp(class_global));
}

// Meter offsets by character type (never by list index): false for any other type.
bool meter_offsets(int32_t type, uint32_t &cur, uint32_t &max)
{
	if (type == game::kCharType_Rorschach)
		cur = game::kCR_Rage, max = game::kCR_MaxRage;
	else if (type == game::kCharType_NiteOwl)
		cur = game::kCR_ElecPower, max = game::kCR_MaxElecPower;
	else
		return false;
	return true;
}

float max_health_of(uintptr_t mem)
{
	const uintptr_t def = rdp(mem + game::kCR_Def);
	const uintptr_t defmem = members_of(def);
	float v = 0;
	if (!def || !defmem)
		return 0;
	if (derives_from(def, game::kClassAiDef))
		rd(defmem + game::kAiDef_MaxHealth, v);
	else if (derives_from(def, game::kClassCharacterDef))
		rd(defmem + game::kCharDef_MaxHealth, v);
	return sane_float(v) && v > 0 ? v : 0;
}

Hero read_hero(uintptr_t entity)
{
	Hero h;
	const uintptr_t mem = members_of(entity);
	if (!entity || !mem || !derives_from(entity, game::kClassCharacterRoot))
		return h;
	h.entity = entity;
	h.found = rd(mem + game::kCR_Health, h.health) && sane_float(h.health);
	h.human = rdp(mem + game::kCR_PlayerCtrl) != 0;
	rd(mem + game::kCR_Invulnerable, h.invulnerable);
	if (!h.human)
	{
		RCache c;
		c.n = 0;
		h.partner = hk_ai_partner(c, mem) == 1; // build 10: the one copy of the IsAIPartner rule
	}
	int32_t ph = 0;
	h.placeholder = rd(mem + game::kCR_IsPlaceholder, ph) && ph != 0;
	const uintptr_t pm = members_of(rdp(mem + game::kCR_Physics));
	if (!pm || !rd(pm + game::kCP_State, h.phys_state))
		h.phys_state = -1;
	h.max_health = max_health_of(mem);
	uint32_t oc = 0, om = 0;
	if (rd(mem + game::kCR_CharacterType, h.type) && meter_offsets(h.type, oc, om))
		h.meter_ok = rd(mem + oc, h.meter) && rd(mem + om, h.meter_max) && sane_float(h.meter) && sane_float(h.meter_max);
	if (h.type == game::kCharType_NiteOwl)
		rd(mem + game::kCR_ChargesPower, h.armour);
	float p[3];
	if (rd(entity + game::kPivotWorldPos, p) && sane_float(p[0]) && sane_float(p[1]) && sane_float(p[2]))
	{
		memcpy(h.pos, p, sizeof(p));
		h.pos_ok = true;
	}
	return h;
}

const char *scene_name(int id)
{
	switch (id)
	{
	case 0: return "Main menu";
	case 1: return "Prison";
	case 2: return "Streets";
	case 3: return "Docks";
	case 4: return "Underground";
	case 5: return "Construction site";
	case 6: return "Streets 2";
	case 7: return "Nightclub";
	case 8: return "Streets of Riot";
	case 9: return "Bordello";
	case 30: return "Tutorial";
	case 40: return "Player vs player";
	default: return nullptr;
	}
}

const char *game_mode_name(int m)
{
	switch (m)
	{
	case 1: return "Rorschach (single player)";
	case 2: return "Nite Owl (single player)";
	case 3: return "co-op";
	case 4: return "main menu";
	default: return "unknown";
	}
}

Status g_status;

void read_status(Status &s)
{
	s = Status();
	const uintptr_t charlib = rdp(game::kCharacterLib);
	const uintptr_t clm = members_of(charlib);
	if (clm)
	{
		s.libs = true;
		const uintptr_t playable = rdp(clm + game::kCL_PlayableList);
		const int n = list_count(playable);
		for (int i = 0; i < 2 && i < n; ++i)
			s.hero[i] = read_hero(list_get(playable, i));
		s.active_characters = list_count(rdp(clm + game::kCL_ActiveList));
		int32_t f = 0;
		if (rd(clm + game::kCL_HeroesInvuln, f))
			s.global_invuln = f != 0;
	}
	// effective mode exactly like ProjectLib.GetGameMode 0x7F09DB: g_iGameMode, else g_iOverrideGameMode, else 1
	const uintptr_t pmem = members_of(rdp(game::kProjectLib));
	int32_t mode = 0, override_mode = 0;
	if (pmem && rd(pmem + game::kPL_GameMode, mode) && rd(pmem + game::kPL_OverrideGameMode, override_mode))
		s.game_mode = mode != 0 ? mode : override_mode != 0 ? override_mode : 1;
	const uintptr_t gsl = members_of(rdp(game::kGameStateLib));
	const uintptr_t gsc = gsl ? members_of(rdp(gsl + game::kGSL_GameStateCtrl)) : 0;
	int32_t cp = -1;
	if (gsc && rd(gsc + game::kGSC_LastCheckpoint, cp))
		s.last_checkpoint = cp;
	if (s.last_checkpoint > 0)
		s.scene_id = s.last_checkpoint / 100;
	s.clm = clm;
	const uintptr_t sclm = members_of(rdp(game::kSceneCtrlLib));
	if (sclm)
	{
		s.lsc = rdp(sclm + game::kSCL_Level);
		s.level_loaded = s.lsc != 0;
		const uintptr_t mscm = members_of(rdp(sclm + game::kSCL_Master));
		uint32_t pend = 0, act = 0;
		if (mscm && rd(mscm + game::kMSC_PendingScene, pend) && rd(mscm + game::kMSC_Activating, act))
			s.loading = pend != 0 || act != 0;
	}
	const uintptr_t scene = rdp(game::kSceneNode);
	if (scene && rd(scene + game::kScene_GameTimeMul, s.time_mul_game) && rd(scene + game::kScene_EditorTimeMul, s.time_mul_editor))
		s.scene = true;
}

// =====================================================================================================
// Code patching helpers (v0.1.2)
// =====================================================================================================
HMODULE g_addon_module = nullptr;
bool g_exe_retail = false; // set by check_build: the Steam retail KapowMulti.exe was accepted
const char *g_exe_name = nullptr; // the game.h kKnownExes name check_build recognised (nullptr: none)
bool g_exe_laa = true;     // the running exe is large-address-aware (game.h exe_large_address_aware); read after the build check

bool exe_laa_now()
{
#ifdef WM_SELFTEST
	char env[8];
	if (GetEnvironmentVariableA("WM_SELFTEST_NOLAA", env, sizeof(env))) // offline test only: the host's own exe stands for the game
		return false;
	return true;
#else
	const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
	uint32_t e_lfanew = 0;
	uint16_t ch = 0;
	if (!rd(base + 0x3C, e_lfanew) || !rd(base + e_lfanew + 4 + 0x12, ch))
		return true; // unreadable: no warning rather than a wrong one
	return game::exe_large_address_aware(ch);
#endif
}
HMODULE g_reshade_module = nullptr; // 0.2.0-preview6 misc group: moved up from the report section (the self-test reads it)

// Pin this DLL: once the game may hold a pointer into our code it must never be unmapped.
void pin_self()
{
	static bool pinned = false;
	if (pinned)
		return;
	HMODULE h = nullptr;
	pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
		reinterpret_cast<LPCWSTR>(&pin_self), &h) != FALSE;
}

void hex_bytes(const uint8_t *p, size_t n, char *out, size_t out_size)
{
	size_t len = 0;
	out[0] = '\0';
	for (size_t i = 0; i < n && len + 4 < out_size; ++i)
		len += (size_t)snprintf(out + len, out_size - len, i ? " %02x" : "%02x", p[i]);
}

// 16-byte signature of a feature site; 'why' gets a readable reason on a mismatch.
bool sig_check(const game::Signature &sig, char *why, size_t why_size)
{
	if (!range_ok(sig.va, 16, false))
	{
		snprintf(why, why_size, "cannot read code at 0x%08X (%s)", (unsigned)sig.va, sig.what);
		return false;
	}
	if (memcmp(reinterpret_cast<const void *>(sig.va), sig.bytes, 16) != 0)
	{
		char have[64], want[64];
		hex_bytes(reinterpret_cast<const uint8_t *>(sig.va), 16, have, sizeof(have));
		hex_bytes(sig.bytes, 16, want, sizeof(want));
		snprintf(why, why_size, "code at 0x%08X (%s) holds %s, expected %s", (unsigned)sig.va, sig.what, have, want);
		return false;
	}
	return true;
}

void make_rel(uint8_t *out, uint8_t op, uintptr_t at, uintptr_t target)
{
	out[0] = op;
	const int32_t rel = (int32_t)(target - (at + 5));
	memcpy(out + 1, &rel, 4);
}

#ifdef WM_SELFTEST
// 0.2.0-preview7 OFFLINE TEST BUILD ONLY (review finding MIN-11): wm_test_fail_code_write_at(n) makes the n-th following
// code_write / d3_cmpxchg_site write fail as if the bytes had changed (n = 1: the next one); 0 switches it off. Proves the
// all-or-none rollback of every multi-site installer at every site position.
static volatile LONG g_test_cw_fail_at = 0;
extern "C" __declspec(dllexport) void wm_test_fail_code_write_at(int n) { InterlockedExchange(&g_test_cw_fail_at, n > 0 ? n : 0); }
// build 8 (review A7): several following writes can fail: bit i of the mask fails the (i+1)-th following write, so an install
// write AND a rollback write after it can be made to fail (wm_test_fail_code_write_at(n) is the mask 1 << (n - 1))
static volatile LONG g_test_cw_mask = 0;
extern "C" __declspec(dllexport) void wm_test_fail_code_write_mask(uint32_t mask) { InterlockedExchange(&g_test_cw_mask, (LONG)mask); }
bool test_cw_fails()
{
	for (;;)
	{
		const LONG m = InterlockedCompareExchange(&g_test_cw_mask, 0, 0);
		if (m == 0)
			break;
		if (InterlockedCompareExchange(&g_test_cw_mask, (LONG)((uint32_t)m >> 1), m) == m)
			return (m & 1) != 0;
	}
	for (;;)
	{
		const LONG k = InterlockedCompareExchange(&g_test_cw_fail_at, 0, 0);
		if (k <= 0)
			return false;
		if (InterlockedCompareExchange(&g_test_cw_fail_at, k - 1, k) == k)
			return k == 1;
	}
}
#endif

// Compare-and-write of code bytes (game thread, outside the update: nothing executes these bytes meanwhile).
bool code_write(uintptr_t va, const uint8_t *expect, const uint8_t *repl, size_t n)
{
#ifdef WM_SELFTEST
	if (test_cw_fails())
		return false;
#endif
	DWORD old = 0;
	if (!VirtualProtect(reinterpret_cast<void *>(va), n, PAGE_EXECUTE_READWRITE, &old))
	{
		wlog(lvl::error, "VirtualProtect on code at 0x%08X failed (error %lu).", (unsigned)va, GetLastError());
		return false;
	}
	const bool ok = memcmp(reinterpret_cast<const void *>(va), expect, n) == 0;
	if (ok)
		memcpy(reinterpret_cast<void *>(va), repl, n);
	DWORD dummy = 0;
	if (!VirtualProtect(reinterpret_cast<void *>(va), n, old, &dummy))
	{
		static bool warned = false; // build 8 (review B19): the page stays writable; said once, not per write
		if (!warned)
			wlog(lvl::warn, "Code at 0x%08X: the page protection could not be put back (error %lu); the page stays writable.", (unsigned)va, GetLastError());
		warned = true;
	}
	if (ok)
		FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void *>(va), n);
	return ok;
}

bool code_holds(uintptr_t va, const uint8_t *bytes, size_t n)
{
	return range_ok(va, n, false) && memcmp(reinterpret_cast<const void *>(va), bytes, n) == 0;
}

// build 8 (review A5): put a patched site back if it still holds our bytes; a site that holds neither ours nor the original (another
// mod hooked over it) is left alone AND logged, so a missing "restored" line has a reason in the log
bool code_restore(uintptr_t va, const uint8_t *ours, const uint8_t *orig, size_t n)
{
	if (code_holds(va, ours, n))
		return code_write(va, ours, orig, n);
	if (!code_holds(va, orig, n))
	{
		char hex[3 * 8 + 1] = "";
		size_t k = 0;
		for (size_t i = 0; i < n && i < 8; ++i)
		{
			uint8_t b = 0;
			rd(va + i, b);
			k += (size_t)snprintf(hex + k, sizeof(hex) - k, "%02X ", (unsigned)b);
		}
		wlog(lvl::warn, "Hook site 0x%08X holds neither this add-on's bytes nor the game's (%s): another mod patched over it; left as found.", (unsigned)va, hex);
	}
	return false;
}

// build 10 (build-8 review leftover, the pattern build 8 gave the passive group): after a multi-site install failed and its rollback
// ran, the number of sites that still do not hold the game's bytes (a rollback write failed too). Such a site holds the add-on's
// complete patch; the next start's stale-patch cleanup (AddonInit) puts it back, and until then a new install of the group refuses.
int code_sites_left(const CodeSite *s, int n)
{
	int left = 0;
	for (int i = 0; i < n; ++i)
		left += code_holds(s[i].va, s[i].orig, s[i].n) ? 0 : 1;
	return left;
}

// the end of a failed install's log line. gated: the hooks only act through a live flag that is off, so a left site passes
// through to the game; otherwise (a NOP patch) the site keeps the add-on's change until it is put back
const char *code_left_text(int left, bool gated, char *buf, size_t bn)
{
	if (left == 0)
		return "none left in place";
	snprintf(buf, bn, "%d site(s) could not be put back either: they %s and are put back at the next start", left,
		gated ? "pass through to the game (the hooks are off)" : "keep the add-on's patch");
	return buf;
}

// Executable page for the trampolines. Never freed: the game may hold a return address into it.
// 0.2.0-preview7 (review finding NIT-9, documentation only): never freed ON PURPOSE, also not in AddonUninit: game code jumps into
// these trampolines until the process ends (a patched site is only put back while it still holds our bytes, and another thread can
// be inside a trampoline at that moment), and this add-on is never unloaded (it pins itself); 4 KB for the life of the process.
static uint8_t *g_tramp_page = nullptr;
// 0.2.0-preview15 (review NIT-3): the page is writable only while a hook writes its trampoline (tramp_page opens it, tramp_seal
// closes it again: execute + read). It stays executable throughout, since other trampolines on it may be running on game threads.
uint8_t *tramp_page()
{
	if (!g_tramp_page)
		g_tramp_page = static_cast<uint8_t *>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
	else
	{
		DWORD old = 0;
		if (!VirtualProtect(g_tramp_page, 4096, PAGE_EXECUTE_READWRITE, &old))
			return nullptr;
	}
	return g_tramp_page;
}

void tramp_seal(const void *p, size_t n)
{
	FlushInstructionCache(GetCurrentProcess(), p, n);
	DWORD old = 0;
	if (g_tramp_page)
		VirtualProtect(g_tramp_page, 4096, PAGE_EXECUTE_READ, &old);
}

// plain zlib CRC32 for the exe probe (exe_probe.cpp)
uint32_t crc32_bytes(uint32_t crc, const uint8_t *p, size_t n)
{
	return crc32_update(crc, p, n);
}

// CRC32 of .text as the reference exe has it: if our own Dominatrix_3 detour is still in place (pinned reload),
// its 5 bytes are counted as the original ones.
uint32_t text_crc_now()
{
	const uint8_t *t = reinterpret_cast<const uint8_t *>(game::kImageBase + game::kTextRva);
	const uintptr_t site = game::kFileBufferCtor;
	if (!d3_site_is_ours())
		return crc32_update(0, t, game::kTextSize);
	const size_t a = site - (game::kImageBase + game::kTextRva);
	uint32_t c = crc32_update(0, t, a);
	c = crc32_update(c, game::kSigFileBufferCtor.bytes, 5);
	return crc32_update(c, t + a + 5, game::kTextSize - a - 5);
}
