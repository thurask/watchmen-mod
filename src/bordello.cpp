// bordello.cpp - Watchmen Menu: the Bordello toggle (Fragment::ReadHeader slot), eyelash UVs, the Dominatrix_3 block loader, the
// skin check, soft eyelash edges. 0.2.0-preview7 (review finding MIN-7): one translation unit of the split of the former single
// watchmen_menu.cpp; include order and the shared declarations: wm_common.h.
#include "wm_common.h"
#include "bordello.h"

// =====================================================================================================
// Bordello toggle: vtable slot swap on Fragment::ReadHeader
// =====================================================================================================
typedef void(__fastcall *ReadHeader_fn)(void *self, void *edx, void *stream);
static ReadHeader_fn g_orig_read_header = reinterpret_cast<ReadHeader_fn>(game::kFragmentReadHeader);
volatile LONG g_bordello_on = 0;   // the box is ticked; read by the hooks (any thread)
// Installed the first time the box is ticked, then kept until the add-on unloads: while the box is off it only
// notes which kind of Bordello Enemies fragment loads (for the 'Last Bordello load' line) and writes nothing.
bool g_hook_installed = false;
CRITICAL_SECTION g_bordello_lock;
// One result line per Bordello file (v0.1.1: two lines, so both results can be seen at once).
char g_bordello_last_enemies[200] = "not loaded yet";
char g_bordello_last_sound[200] = "not loaded yet";
volatile LONG g_bordello_patched = 0, g_bordello_refused = 0, g_bordello_already = 0; // build 8 (B14): "already" counted on its own
volatile LONG g_bordello_offnotes = 0; // 0.2.0-preview7: Bordello Enemies fragments seen with the box off (noted, unchanged)

// 'Last Bordello load' events, written by the hooks on any thread and read by 'present'. Each is one LONG,
// (sequence << 3) | code, so a reader never sees a new sequence with an old code. The sequence is shared by
// both kinds, so the newer of the two is known. Survive a pinned reload (like the open counters).
static volatile LONG g_bl_seq = 0;
static volatile LONG g_bl_hdr = 0;  // header open seen by d3_pick_path: code kHdr*
static volatile LONG g_bl_frag = 0; // Bordello Enemies fragment seen by read_header_hook: code kFrag*
enum : LONG { kHdrOrigOff = 1, kHdrOrigOn = 2, kHdrD3 = 3 };
enum : LONG { kFragOff = 1, kFragPatched = 2, kFragAlready = 3, kFragRefused = 4 };
static void bl_note(volatile LONG *ev, LONG code)
{
	const LONG seq = InterlockedIncrement(&g_bl_seq) & 0x0FFFFFFF;
	InterlockedExchange(ev, (seq << 3) | code);
}

struct Part { uint8_t *data; uint32_t size; };

// 0.2.0-preview7 (review finding MIN-2): the hook sees EVERY fragment the engine reads, on the loader threads, so the walk is in two
// passes through a hook-local region cache (as the script hooks): first only the part sizes and links (at most 40 parts), and only a
// fragment whose total size and part count are one of the two Bordello fragments gets the second pass (data pointers, writability).
// Before: about 4 VirtualQuery calls per part for every fragment, box on or off [measured offline: 122 for a 30-part fragment; now
// 2]. Returns false for 'not one of ours' (n and total are still set when the first pass finished).
static bool fragment_sizes(RCache &c, uintptr_t frag, int max_parts, int &n, uint32_t &total)
{
	n = 0;
	total = 0;
	const uintptr_t mpb = hrdp(c, frag + game::kFrag_Buffer);
	uintptr_t part = mpb ? hrdp(c, mpb + game::kMPB_FirstPart) : 0;
	while (part)
	{
		uint32_t size = 0;
		if (!hrd(c, part + game::kPart_Size, size))
			return false;
		if (n >= max_parts)
			return false; // more parts than any fragment we patch: not ours
		++n;
		total += size;
		part = hrdp(c, part + game::kPart_Next);
	}
	return n > 0;
}

static bool fragment_parts(RCache &c, uintptr_t frag, Part *parts, int max_parts, int &n)
{
	n = 0;
	const uintptr_t mpb = hrdp(c, frag + game::kFrag_Buffer);
	uintptr_t part = mpb ? hrdp(c, mpb + game::kMPB_FirstPart) : 0;
	while (part)
	{
		uint32_t size = 0;
		const uintptr_t data = hrdp(c, part + game::kPart_Data);
		if (!hrd(c, part + game::kPart_Size, size) || n >= max_parts)
			return false;
		if (size && (!data || !range_query(data, size, true, &c)))
			return false;
		parts[n++] = { reinterpret_cast<uint8_t *>(data), size };
		part = hrdp(c, part + game::kPart_Next);
	}
	return n > 0;
}

// byte at stream offset 'off' (parts are consecutive pieces of one stream)
static uint8_t *stream_byte(Part *parts, int n, uint32_t off)
{
	for (int i = 0; i < n; ++i)
	{
		if (off < parts[i].size)
			return parts[i].data + off;
		off -= parts[i].size;
	}
	return nullptr;
}

static void set_bordello_msg(bool enemies, const char *fmt, ...)
{
	char *dst = enemies ? g_bordello_last_enemies : g_bordello_last_sound;
	const size_t dst_size = enemies ? sizeof(g_bordello_last_enemies) : sizeof(g_bordello_last_sound);
	SYSTEMTIME t;
	GetLocalTime(&t);
	char msg[160];
	va_list args;
	va_start(args, fmt);
	vsnprintf(msg, sizeof(msg), fmt, args);
	va_end(args);
	EnterCriticalSection(&g_bordello_lock);
	snprintf(dst, dst_size, "%s (at %02u:%02u:%02u)", msg, t.wHour, t.wMinute, t.wSecond);
	LeaveCriticalSection(&g_bordello_lock);
}

// on = the box is ticked. Off: only a Bordello Enemies fragment is noted (for the panel line), nothing is written.
// The hook (slot 0xA35F44) stays installed for the whole session once the box was ticked, by design: the 'Last Bordello load'
// line needs to see the Bordello Enemies fragment with the box off too [code: bordello_set, bordello_last_update]. With the
// box off the cost is the first pass below only (MIN-2).
// 0.2.0-preview7 (review finding NIT-5): runs on a loader thread and is an exception to the hook rules (hooks_enemy.cpp): it calls
// wlog (INFO when a fragment was patched or already changed, one WARN per refused Bordello fragment: at most two per load), and the WARN also goes to
// reshade::log::message. That is safe because ReShade writes each log line with one WriteFile on a synchronous handle and the
// add-on lookup in front of it races only with add-on loading / unloading [code: ReShade v6.8.0 source/dll_log.cpp, source/addon.cpp;
// inferred: the I/O manager serializes synchronous writes on one file object]. Full note: hooks_enemy.cpp, 'Hook rules'.
static void try_patch_fragment(uintptr_t frag, bool on)
{
	RCache c;
	c.n = 0;
	int n = 0;
	uint32_t total = 0;
	if (!fragment_sizes(c, frag, 40, n, total))
		return;
	const FragPatch *table = nullptr;
	int rows = 0;
	const char *which = nullptr;
	bool is_enemies = false;
	if (total == kEnemiesStreamLen && (uint32_t)n == kEnemiesParts)
		table = kBordelloEnemiesPatch, rows = 70, which = "Bordello Enemies", is_enemies = true;
	else if (total == kSoundStreamLen && (uint32_t)n == kSoundParts)
		table = kBordelloSoundPatch, rows = 3, which = "Bordello Sound";
	else
		return; // some other fragment (the common case: sizes and links read, nothing else)
	if (!on)
	{
		if (is_enemies)
		{
			InterlockedIncrement(&g_bordello_offnotes);
			bl_note(&g_bl_frag, kFragOff);
		}
		return;
	}
	Part parts[40];
	int n2 = 0;
	if (!fragment_parts(c, frag, parts, 40, n2) || n2 != n)
		return; // a data pointer or writability check failed (or the list changed meanwhile): not touched

	// 1) compare every old value first
	int match_old = 0, match_new = 0;
	for (int r = 0; r < rows; ++r)
	{
		bool old_ok = true, new_ok = true;
		for (int b = 0; b < 4; ++b)
		{
			const uint8_t *p = stream_byte(parts, n, table[r].streamOff + b);
			if (!p)
			{
				old_ok = new_ok = false;
				break;
			}
			old_ok &= *p == table[r].oldv[b];
			new_ok &= *p == table[r].newv[b];
		}
		match_old += old_ok;
		match_new += new_ok;
	}
	if (match_old != rows)
	{
		if (match_new != rows)
			InterlockedIncrement(&g_bordello_refused); // build 8 (review B14): "already contains the change" is not a refusal
		else
			InterlockedIncrement(&g_bordello_already);
		if (is_enemies)
			bl_note(&g_bl_frag, match_new == rows ? kFragAlready : kFragRefused);
		if (match_new == rows)
		{
			wlog(lvl::info, "Bordello: %s: block already contains the Bordello change (Dominatrix_3 block pair or a modded archive). Nothing to do.", which);
			set_bordello_msg(is_enemies, "block already contains the Bordello change, nothing to do");
		}
		else
		{
			wlog(lvl::warn, "Bordello: %s found (%u bytes, %d parts) but only %d of %d original values match. Patched NOTHING.",
				which, total, n, match_old, rows);
			set_bordello_msg(is_enemies, "data not as expected (%d/%d), left unchanged", match_old, rows);
		}
		return;
	}
	// 2) all match: write the new values
	for (int r = 0; r < rows; ++r)
		for (int b = 0; b < 4; ++b)
			*stream_byte(parts, n, table[r].streamOff + b) = table[r].newv[b];
	InterlockedIncrement(&g_bordello_patched);
	if (is_enemies)
		bl_note(&g_bl_frag, kFragPatched);
	wlog(lvl::info, "Bordello: %s patched (%d values) on thread %lu.", which, rows, GetCurrentThreadId());
	set_bordello_msg(is_enemies, "patched (%d values)", rows);
}

void __fastcall read_header_hook(void *self, void *edx, void *stream)
{
	g_orig_read_header(self, edx, stream);
	try_patch_fragment(reinterpret_cast<uintptr_t>(self), InterlockedCompareExchange(&g_bordello_on, 0, 0) != 0);
}

bool swap_slot(uintptr_t slot, uintptr_t expected, uintptr_t replacement)
{
	DWORD old_protect = 0;
	if (!VirtualProtect(reinterpret_cast<void *>(slot), 4, PAGE_READWRITE, &old_protect))
	{
		wlog(lvl::error, "VirtualProtect on 0x%08X failed (error %lu).", (unsigned)slot, GetLastError());
		return false;
	}
	const LONG prev = InterlockedCompareExchange(reinterpret_cast<volatile LONG *>(slot), (LONG)replacement, (LONG)expected);
	DWORD dummy = 0;
	VirtualProtect(reinterpret_cast<void *>(slot), 4, old_protect, &dummy);
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void *>(slot), 4);
	if ((uintptr_t)(ULONG)prev != expected)
	{
		wlog(lvl::error, "Slot 0x%08X holds 0x%08X, expected 0x%08X: left unchanged.", (unsigned)slot, (unsigned)(ULONG)prev, (unsigned)expected);
		return false;
	}
	return true;
}

// =====================================================================================================
// Eyelash UV fix (v0.1.2; spec s11/spec_lash.md): VertexBuffer_Dx9::ReadStream vtable slot 0x9ED248.
// Same toggle as the Bordello restoration (user decision); applies in every level from the next load.
// =====================================================================================================
typedef void(__fastcall *VbRead_fn)(void *self, void *edx, void *stream, uint32_t *staging);
static VbRead_fn g_orig_vb_read = reinterpret_cast<VbRead_fn>(lash::kVbReadStream);
volatile LONG g_lash_on = 0, g_lash_hits_a = 0, g_lash_hits_b = 0, g_lash_nomatch = 0;
bool g_lash_installed = false;
bool g_feat_lash_ok = false;
char g_lash_msg[300] = "not checked";

// Runs on the asset stream worker or synchronously on another thread: no allocation, no engine or D3D calls.
// 0.2.0-preview7 (review finding NIT-5): it does call wlog (an exception to the hook rules, see hooks_enemy.cpp 'Hook rules'): an INFO
// per restored lash buffer and, since MIN-6, at most ONE WARN per session (also into ReShade.log through reshade::log::message, which
// is safe from this thread for the reasons given above try_patch_fragment).
void __fastcall vb_read_hook(void *self, void *edx, void *stream, uint32_t *staging)
{
	g_orig_vb_read(self, edx, stream, staging); // always first, unchanged arguments
	if (InterlockedCompareExchange(&g_lash_on, 0, 0) == 0 || !self || !staging)
		return;
	const uint8_t *vb = static_cast<const uint8_t *>(self);
	if (*reinterpret_cast<const uint16_t *>(vb + lash::kVb_Stride) != lash::kLashStride ||
		*reinterpret_cast<const uint32_t *>(vb + lash::kVb_Count) != lash::kLashVerts ||
		*reinterpret_cast<const uint32_t *>(vb + lash::kVb_Format) != lash::kLashFormat ||
		*reinterpret_cast<const uint32_t *>(vb + lash::kVb_Magic) != lash::kVbMagic) // 0.2.0-preview7 (NIT-3): the ctor's magic too
		return; // nearly every call ends here: the first compare
	uint8_t *sys = reinterpret_cast<uint8_t *>(staging[1]);
	uint8_t *locked = reinterpret_cast<uint8_t *>(staging[0]); // write-only DEFAULT-pool VB memory, or null
	if (!sys)
		return;
	const int r = lash::try_patch(sys, locked);
	if (r == 0)
	{
		// 0.2.0-preview7 (review finding MIN-6): only the first one of the session is a WARN (here, on the loader thread, into both
		// logs); the rest are counted and 'present' notes how many more came, at most every 10 s (lash_nomatch_note)
		if (InterlockedIncrement(&g_lash_nomatch) == 1)
			wlog(lvl::warn, "Lashes: a 72-vertex format-6 buffer (VB 0x%08X) matches neither table; left unchanged.",
				(unsigned)reinterpret_cast<uintptr_t>(self));
		return;
	}
	InterlockedIncrement(r == 1 ? &g_lash_hits_a : &g_lash_hits_b);
	wlog(lvl::info, "Lashes: eyelash UVs restored, table %s (VB 0x%08X, 72 vertices, locked copy %s) on thread %lu.",
		r == 1 ? "A" : "B", (unsigned)reinterpret_cast<uintptr_t>(self), locked ? "written" : "none", GetCurrentThreadId());
}

// 'present': the buffers after the first that matched neither table, summed up at most every 10 s while the count grows (MIN-6)
static LONG g_lash_nomatch_noted = 1; // the first one is the hook's own WARN
static ULONGLONG g_lash_nomatch_note_at = 0;
void lash_nomatch_note()
{
	const LONG k = InterlockedCompareExchange(&g_lash_nomatch, 0, 0);
	if (k < g_lash_nomatch_noted)
		g_lash_nomatch_noted = k > 1 ? k : 1; // counter reset (never happens today): follow it
	const ULONGLONG now = GetTickCount64();
	if (k <= g_lash_nomatch_noted || (g_lash_nomatch_note_at && now - g_lash_nomatch_note_at < 10000))
		return;
	wlog(lvl::info, "Lashes: %ld more 72-vertex format-6 buffers matched neither table since the last note (only the first is logged as a warning).",
		(long)(k - g_lash_nomatch_noted));
	g_lash_nomatch_noted = k;
	g_lash_nomatch_note_at = now;
}

// =====================================================================================================
// Dominatrix_3 block loader (v0.1.2; spec s11/spec_d3_loader.md). While armed, the two Bordello block names
// given to FileBuffer::FileBuffer 0x440E45 are swapped for the add-on's files; the engine then misses the
// archive and opens the absolute path itself. The header open takes a latch; stream opens follow the latch.
// =====================================================================================================
extern "C" {
uint32_t g_ctor_cont = game::kFileBufferCtorCont; // jump target of the stub (a variable, so the stub needs no relocation)
}
static char g_d3_path_h[260] = "";  // ANSI paths handed to the engine; written only while the detour is not installed
static char g_d3_path_s[260] = "";
volatile LONG g_d3_armed = 0;  // game thread: what Bordello header opens use (1 = the D3 pair); read by the hook
// build 11 (0.1.7): the box no longer switches the source of a Bordello load inside a level. Measured in the game (0.1.6): Bordello
// loaded from game.naz, the box ticked, then "replay chapter" (or a checkpoint restart): the engine opens the D3 header and reads its
// fragments, then opens no stream at all and the load never ends (3 of 3 runs, with the hook in place from the start or not). The same
// switch made through the main menu works, and so does D3 -> game.naz on a replay; why the replay stalls is not established. So the
// box (with valid files and the hook in place) sets g_d3_want, and g_d3_armed takes it over only while the game is at the main menu
// (ProjectLib g_iGameMode 4), for both directions. Failures (validation, SHA-256 mismatch, uninstall) still disarm at once.
int g_d3_want = 0;      // game thread: toggle on AND files valid AND hook installed
bool g_at_menu = false; // game thread: the game mode read this frame is 4 (main menu)
volatile LONG g_d3_latch = 0;  // hook: set at each Bordello header open (0 original, 1 D3)
volatile LONG g_cnt_h_d3 = 0, g_cnt_h_orig = 0, g_cnt_s_d3 = 0, g_cnt_s_orig = 0, g_cnt_badflags = 0;
// 0.2.0-preview7 (review finding MIN-14): one 'load generation' = one level load as 'present' sees it (g_load_gen, raised on every
// rising edge of Status.loading: MasterSceneCtrl +0x00 pending scene or +0x40 activating). Within one generation, once stream opens
// have been served after a header open, every later header open keeps the latch it had, so the header always matches the streams the
// engine already read (g_d3_streams_in_gen counts from the generation's first header open, not from the newest one) (the box state applies from the next load). Race [inferred]: a box change in the very frame a load starts,
// before 'present' has seen the load, applies one load later; the header / stream pair stays consistent either way.
// g_d3_sticky_on: 1 from AddonInit (build ok) to AddonUninit; afterwards 'present' no longer runs, the generation would never move
// on, so the rule is off and every header open follows 'armed' (= 0) exactly as before 0.2.0-preview7.
volatile LONG g_load_gen = 0, g_d3_sticky_on = 0;
static volatile LONG g_d3_hdr_gen = -1, g_d3_streams_in_gen = 0;
volatile LONG g_cnt_h_kept = 0; // header opens that kept the latch; which latch the newest one kept
static volatile LONG g_d3_kept_latch = 0;
volatile LONG g_cnt_badflags_s_d3 = 0; // stream opens with unexpected flags while the latch is D3 (ERROR)
static volatile LONG g_d3_badflags_last = 0;

// 1 = header name, 2 = stream name, 0 = other. Bounded, ASCII only, '\\' == '/', case-insensitive.
static int d3_classify(const char *p)
{
	static const char kBase[] = "derived_pc/levels/game_levels_part2/bordello/bordello.block_"; // 60 chars
	if (*p == '/' || *p == '\\')
		++p;
	for (int i = 0; kBase[i]; ++i)
	{
		char c = p[i];
		if (!c)
			return 0;
		if (c == '\\')
			c = '/';
		if (c >= 'A' && c <= 'Z')
			c += 32;
		if (c != kBase[i])
			return 0;
	}
	p += sizeof(kBase) - 1;
	const char k = (char)(p[0] | 0x20);
	if (!((k == 'h' || k == 's') && p[1] == '_' && (p[2] | 0x20) == 'z' && p[3] == 0))
		return 0;
	return k == 'h' ? 1 : 2;
}

// Called by the stub on the engine's worker threads: no allocation, no engine call, no logging.
extern "C" __attribute__((force_align_arg_pointer)) const char *__fastcall d3_pick_path(const char *path, uint32_t flags)
{
	if (!path)
		return path;
	const int kind = d3_classify(path);
	if (!kind)
		return path;
	if ((flags & 0x23u) != 0x21u) // read + binary only (never touch a write open)
	{
		// 0.2.0-preview7 (MIN-14): a stream open the add-on cannot serve while the D3 header is in use is counted on its own
		// ('present' logs it as an ERROR: header and stream may not match)
		if (kind == 2 && InterlockedCompareExchange(&g_d3_latch, 0, 0))
		{
			InterlockedExchange(&g_d3_badflags_last, (LONG)flags);
			InterlockedIncrement(&g_cnt_badflags_s_d3);
		}
		else
			InterlockedIncrement(&g_cnt_badflags);
		if (kind == 1 && (flags & 0x03u) == 0x01u)
		{
			// build 8 (review B12): a READ open without the binary flag [inferred: bit 0 read, bit 1 write, bit 5 binary] hands the
			// engine the ORIGINAL header, so the streams that follow must be the original ones too: the latch drops with it and this
			// generation counts as headed (the stream side of MIN-14 counted the mirror case; the header side left a stale latch =
			// original header + D3 streams). A write open reads nothing and leaves the latch alone.
			InterlockedExchange(&g_d3_hdr_gen, InterlockedCompareExchange(&g_load_gen, 0, 0));
			InterlockedExchange(&g_d3_streams_in_gen, 0);
			InterlockedExchange(&g_d3_latch, 0);
		}
		return path;
	}
	if (kind == 1)
	{
		const LONG gen = InterlockedCompareExchange(&g_load_gen, 0, 0);
		const LONG armed = InterlockedCompareExchange(&g_d3_armed, 0, 0) ? 1 : 0;
		const LONG latch = InterlockedCompareExchange(&g_d3_latch, 0, 0) ? 1 : 0;
		const LONG hg = InterlockedCompareExchange(&g_d3_hdr_gen, 0, 0);
		// the stream count covers the whole load generation (review follow-up to MIN-14): it is reset only by the first header
		// open of a new generation, so a header re-open with an unchanged latch does not forget the streams served before it
		if (gen != hg)
			InterlockedExchange(&g_d3_streams_in_gen, 0);
		LONG want = armed;
		if (InterlockedCompareExchange(&g_d3_sticky_on, 0, 0) && gen == hg &&
			InterlockedCompareExchange(&g_d3_streams_in_gen, 0, 0) > 0 && armed != latch)
		{
			want = latch; // MIN-14: the same load re-opened its header after streams were served: keep the pair
			InterlockedExchange(&g_d3_kept_latch, latch);
			InterlockedIncrement(&g_cnt_h_kept);
		}
		InterlockedExchange(&g_d3_hdr_gen, gen);
		InterlockedExchange(&g_d3_latch, want);
		InterlockedIncrement(want ? &g_cnt_h_d3 : &g_cnt_h_orig);
		bl_note(&g_bl_hdr, want ? kHdrD3 : InterlockedCompareExchange(&g_bordello_on, 0, 0) ? kHdrOrigOn : kHdrOrigOff);
		return want ? g_d3_path_h : path;
	}
	const LONG l = InterlockedCompareExchange(&g_d3_latch, 0, 0); // stream: follows the latch, never the toggle
	InterlockedIncrement(&g_d3_streams_in_gen);
	InterlockedIncrement(l ? &g_cnt_s_d3 : &g_cnt_s_orig);
	return l ? g_d3_path_s : path;
}

extern "C" void d3_ctor_stub();
// entry: [esp]=ret [esp+4]=path [esp+8]=flags [esp+0xC]=1, ecx=this
asm(".text\n"
	".globl _d3_ctor_stub\n"
	"_d3_ctor_stub:\n"
	"  pushl %ecx\n"               // save this; now [esp+8]=path, [esp+0xC]=flags
	"  movl 0xC(%esp), %edx\n"
	"  movl 0x8(%esp), %ecx\n"
	"  call @d3_pick_path@8\n"     // keeps ebx/esi/edi/ebp
	"  movl %eax, 0x8(%esp)\n"     // replace the path argument in place
	"  popl %ecx\n"
	"  movl $0x009BD401, %eax\n"   // the stolen instruction
	"  jmp *_g_ctor_cont\n");      // -> 0x440E4A call __EH_prolog

bool g_feat_d3_ok = false;     // signatures (hook site or our own detour, ArchiveLookup) matched
bool g_d3_valid = false;       // files validated this session (re-checked on every tick while false)
bool g_d3_installed = false;   // 0x440E45 jumps to d3_ctor_stub
bool g_d3_site_bad = false;
bool g_d3_sha_bad = false;     // the optional SHA-256 check found a mismatch: never armed again this session
char g_d3_msg[400] = "not checked yet (checked when the Bordello box is ticked)";
static HANDLE g_d3_hh = INVALID_HANDLE_VALUE, g_d3_hs = INVALID_HANDLE_VALUE; // held for the session
wchar_t g_d3_wpath_h[MAX_PATH] = L"", g_d3_wpath_s[MAX_PATH] = L"";
unsigned long long g_d3_size_h = 0, g_d3_size_s = 0;
static unsigned g_d3_records = 0, g_d3_streams = 0;
char g_d3_sha_h[65] = "", g_d3_sha_s[65] = "";
ULONGLONG g_d3_retry_at = 0; // the game was not ready yet: validate again at this time while the box stays ticked

static uintptr_t d3_stub_addr() { return reinterpret_cast<uintptr_t>(&d3_ctor_stub); }

bool d3_site_is_ours()
{
	uint8_t b[5];
	if (!range_ok(game::kFileBufferCtor, 5, false))
		return false;
	memcpy(b, reinterpret_cast<const void *>(game::kFileBufferCtor), 5);
	int32_t rel = 0;
	memcpy(&rel, b + 1, 4);
	return b[0] == 0xE9 && game::kFileBufferCtor + 5 + (uintptr_t)(intptr_t)rel == d3_stub_addr();
}

static void d3_close_handles()
{
	if (g_d3_hh != INVALID_HANDLE_VALUE)
		CloseHandle(g_d3_hh);
	if (g_d3_hs != INVALID_HANDLE_VALUE)
		CloseHandle(g_d3_hs);
	g_d3_hh = g_d3_hs = INVALID_HANDLE_VALUE;
}

static bool read_at(HANDLE h, unsigned long long off, void *dst, DWORD n)
{
	LARGE_INTEGER li;
	li.QuadPart = (LONGLONG)off;
	if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN))
		return false;
	uint8_t *p = static_cast<uint8_t *>(dst);
	while (n)
	{
		DWORD got = 0;
		if (!ReadFile(h, p, n, &got, nullptr) || got == 0)
			return false;
		p += got;
		n -= got;
	}
	return true;
}

struct D3Manifest
{
	unsigned long long h_size = 0, s_size = 0;
	char h_sha[65] = "", s_sha[65] = "";
	char h_file[80] = "", s_file[80] = "";
	char format[80] = "";
	char dance_states[40] = ""; // 0.2.0-preview23: "64,65,66" in the variant test 5 data (the Enemy04 cage-dance states)
	char dancer_members[40] = ""; // 0.2.0-preview24: "21,22,23" in the variant test 5 data (Dancer_1 .. _3 in Dominatrices)
	char fidget_states[16] = "";  // 0.2.0-preview25: "90-115" in the variant test 5 data (Enemy04 idle / fidget / gesture states)
};

// build 8 (review A8): ASCII case fold of letters only ("| 0x20" also equated @ / ` and [ / { and control characters with punctuation)
static inline char fold_ascii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
bool ieq(const char *a, const char *b)
{
	for (; *a && *b; ++a, ++b)
		if (fold_ascii(*a) != fold_ascii(*b))
			return false;
	return *a == *b;
}

// key=value lines, '#' comments; accepts the build tool's format (wm-d3-manifest-1: h.size, h.sha256, ...)
// and the spec's draft (watchmen_menu_bordello_d3 1: h_size, h_sha256, ...).
static bool d3_parse_manifest(const char *text, size_t len, D3Manifest &mf, char *why, size_t why_size)
{
	size_t i = 0;
	while (i < len)
	{
		size_t e = i;
		while (e < len && text[e] != '\n')
			++e;
		char line[256];
		size_t n = e - i < sizeof(line) - 1 ? e - i : sizeof(line) - 1;
		memcpy(line, text + i, n);
		line[n] = 0;
		i = e + 1;
		while (n && (line[n - 1] == '\r' || line[n - 1] == ' ' || line[n - 1] == '\t'))
			line[--n] = 0;
		if (!n || line[0] == '#')
			continue;
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = 0;
		const char *k = line, *v = eq + 1;
		if (!strcmp(k, "format"))
			snprintf(mf.format, sizeof(mf.format), "%s", v);
		else if (!strcmp(k, "h.size") || !strcmp(k, "h_size"))
			mf.h_size = strtoull(v, nullptr, 10);
		else if (!strcmp(k, "s.size") || !strcmp(k, "s_size"))
			mf.s_size = strtoull(v, nullptr, 10);
		else if (!strcmp(k, "h.sha256") || !strcmp(k, "h_sha256"))
			snprintf(mf.h_sha, sizeof(mf.h_sha), "%s", v);
		else if (!strcmp(k, "s.sha256") || !strcmp(k, "s_sha256"))
			snprintf(mf.s_sha, sizeof(mf.s_sha), "%s", v);
		else if (!strcmp(k, "h.file"))
			snprintf(mf.h_file, sizeof(mf.h_file), "%s", v);
		else if (!strcmp(k, "s.file"))
			snprintf(mf.s_file, sizeof(mf.s_file), "%s", v);
		else if (!strcmp(k, "dance_states"))
			snprintf(mf.dance_states, sizeof(mf.dance_states), "%s", v);
		else if (!strcmp(k, "dancer_members"))
			snprintf(mf.dancer_members, sizeof(mf.dancer_members), "%s", v);
		else if (!strcmp(k, "fidget_states"))
			snprintf(mf.fidget_states, sizeof(mf.fidget_states), "%s", v);
	}
	if (strcmp(mf.format, "wm-d3-manifest-1") && strcmp(mf.format, "watchmen_menu_bordello_d3 1"))
	{
		snprintf(why, why_size, "unknown format '%s'", mf.format);
		return false;
	}
	if (!mf.h_size || !mf.s_size)
	{
		snprintf(why, why_size, "h.size / s.size missing");
		return false;
	}
	if ((mf.h_file[0] && !ieq(mf.h_file, "bordello_d3.block_h_z")) || (mf.s_file[0] && !ieq(mf.s_file, "bordello_d3.block_s_z")))
	{
		snprintf(why, why_size, "names other files (%s, %s)", mf.h_file, mf.s_file);
		return false;
	}
	return true;
}
static D3Manifest g_d3_mf;

static const D3Known kD3Defective[] = {
	{ "0f11158cc4461c7387b5456619c71be3828d6357ffbe3724d91780d812959ff0", 55117965ULL, "the v0.1.2 build (Dominatrix_5 cut at character 152: white body and hands)" },
	{ "818a24d34202c39c223b9dbd9fbc1fc02f83653b0df195e3fee5d42aea686968", 55117929ULL, "the v0.1.3 / July build (Dominatrix_5 cut at character 324: white hands)" },
};
const D3Known *g_d3_defect = nullptr;
static const D3Known *d3_known_defective(const char *sha, unsigned long long size)
{
	for (const D3Known &k : kD3Defective)
		if (sha[0] ? ieq(sha, k.sha) : size == k.size)
			return &k;
	return nullptr;
}
static void d3_defect_check(const char *sha, unsigned long long size, const char *source)
{
	const D3Known *k = d3_known_defective(sha, size);
	if (k && k != g_d3_defect)
		wlog(lvl::warn, "Dominatrix_3: %s: bordello_d3.block_h_z is %s; %s. They are still used.", source, k->name, kD3DefectLine);
	if (k || sha[0])
		g_d3_defect = k; // a computed sha256 that matches no defective build clears a manifest-based match
}

static bool name_is(const uint8_t *name, uint32_t len, const char *want)
{
	while (len && name[len - 1] == 0) // TOC names carry their NUL (measured)
		--len;
	if (len != strlen(want))
		return false;
	for (uint32_t i = 0; i < len; ++i)
		if (fold_ascii(name[i]) != fold_ascii(want[i]))
			return false;
	return true;
}

enum class HdrResult { ok, io, header, pair, marker };

// Header and pairing check (spec section 4.6) through the held handle.
static HdrResult d3_check_header(HANDLE hh, unsigned long long h_size, unsigned long long s_size, char *why, size_t why_size)
{
	uint8_t hdr[400];
	if (!read_at(hh, 0, hdr, sizeof(hdr)))
	{
		snprintf(why, why_size, "cannot read the first 400 bytes (error %lu)", GetLastError());
		return HdrResult::io;
	}
	auto u32 = [&](uint32_t o) { uint32_t v; memcpy(&v, hdr + o, 4); return v; };
	static const char kGuid[] = "DB851B2E-F452-47f7-9C7D-0BD4918F6F07";
	if (u32(0x20) != 0x79D3E0DAu)
		return snprintf(why, why_size, "u32@0x20 = 0x%08X, expected 0x79D3E0DA", u32(0x20)), HdrResult::header;
	if (memcmp(hdr + 0x24, kGuid, 36) != 0)
		return snprintf(why, why_size, "the GUID at 0x24 is not %s", kGuid), HdrResult::header;
	if (u32(0x15C) != 8)
		return snprintf(why, why_size, "u32@0x15C = %u, expected 8", u32(0x15C)), HdrResult::header;
	if ((unsigned long long)u32(0x158) + 8 != h_size)
		return snprintf(why, why_size, "u32@0x158 + 8 = %llu, expected the file size %llu", (unsigned long long)u32(0x158) + 8, h_size), HdrResult::header;
	if (u32(0x164) != 0)
		return snprintf(why, why_size, "u32@0x164 = %u, expected 0", u32(0x164)), HdrResult::header;
	const uint32_t tables = u32(0x14C);
	if (tables == 0 || tables > 64u * 1024 * 1024 || 400ull + tables > h_size)
		return snprintf(why, why_size, "tablesSize u32@0x14C = %u does not fit the file", tables), HdrResult::header;
	uint8_t *t = static_cast<uint8_t *>(HeapAlloc(GetProcessHeap(), 0, tables));
	if (!t)
		return snprintf(why, why_size, "no memory for %u bytes of tables", tables), HdrResult::io;
	HdrResult res = HdrResult::ok;
	if (!read_at(hh, 400, t, tables))
	{
		snprintf(why, why_size, "cannot read the %u bytes of tables (error %lu)", tables, GetLastError());
		res = HdrResult::io;
	}
	uint32_t p = 0, records = 0, streams = 0;
	unsigned long long end[6] = {};
	const uint8_t *last_name = nullptr;
	uint32_t last_len = 0;
	uint8_t last_has = 1;
	bool marker = false;
	while (res == HdrResult::ok && p < tables)
	{
		if (tables - p < 32)
		{
			res = HdrResult::header;
			break;
		}
		uint32_t type = 0, nl = 0;
		memcpy(&type, t + p + 24, 4);
		memcpy(&nl, t + p + 28, 4);
		p += 32;
		if (nl > 4096 || tables - p < nl + 1)
		{
			res = HdrResult::header;
			break;
		}
		const uint8_t *name = t + p;
		p += nl;
		const uint8_t has = t[p++];
		if (has)
		{
			if (tables - p < 48)
			{
				res = HdrResult::header;
				break;
			}
			for (int l = 0; l < 6; ++l)
			{
				uint32_t off = 0, sz = 0;
				memcpy(&off, t + p, 4);
				memcpy(&sz, t + p + 4, 4);
				p += 8;
				if ((unsigned long long)off + sz > end[l])
					end[l] = (unsigned long long)off + sz;
			}
			++streams;
		}
		++records;
		last_name = name;
		last_len = nl;
		last_has = has;
		if (type == 0xF2E47ACBu && name_is(name, nl, "/art/characters/twilightlady/models/TwilightLadyHair_D3.model"))
			marker = true;
	}
	if (res == HdrResult::header)
		snprintf(why, why_size, "the asset table does not parse (stopped at byte %u of %u)", p, tables);
	else if (res == HdrResult::ok && (records != u32(0x160) || streams != u32(0x168)))
	{
		snprintf(why, why_size, "%u records / %u streams in the table, the header says %u / %u", records, streams, u32(0x160), u32(0x168));
		res = HdrResult::header;
	}
	else if (res == HdrResult::ok && (!last_name || last_has || !name_is(last_name, last_len, "/Levels/Game_Levels_Part2/Bordello/Bordello.fragment")))
	{
		snprintf(why, why_size, "the last record is not a streamless /Levels/Game_Levels_Part2/Bordello/Bordello.fragment");
		res = HdrResult::header;
	}
	else if (res == HdrResult::ok)
	{
		for (int l = 0; l < 6; ++l)
			if (end[l] != s_size)
			{
				snprintf(why, why_size, "TOC stream end %llu, stream file %llu bytes", end[l], s_size);
				res = HdrResult::pair;
				break;
			}
		if (res == HdrResult::ok && !marker)
			res = HdrResult::marker;
	}
	HeapFree(GetProcessHeap(), 0, t);
	g_d3_records = records;
	g_d3_streams = streams;
	return res;
}

static bool d3_fail(lvl level, const char *fmt, ...)
{
	char msg[400];
	va_list a;
	va_start(a, fmt);
	vsnprintf(msg, sizeof(msg), fmt, a);
	va_end(a);
	wlog(level, "Dominatrix_3: %s", msg);
	snprintf(g_d3_msg, sizeof(g_d3_msg), "%s", msg);
	d3_close_handles();
	g_d3_valid = false;
	g_d3_want = 0;
	InterlockedExchange(&g_d3_armed, 0);
	return false;
}

static HANDLE open_read_shared(const wchar_t *w)
{
	return CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// Validation (spec section 4), game thread, 'present', never in a hook. Result cached once it passes.
static bool d3_validate()
{
	g_d3_retry_at = 0;
	d3_close_handles();
	g_d3_valid = false;
	wchar_t dir[MAX_PATH];
	const DWORD n = GetModuleFileNameW(g_addon_module, dir, MAX_PATH);
	wchar_t *slash = (n && n < MAX_PATH) ? wcsrchr(dir, L'\\') : nullptr;
	if (!slash)
		return d3_fail(lvl::warn, "cannot find the add-on's own folder. Using the game's original Bordello blocks.");
	slash[1] = 0;
	if (wcslen(dir) + 60 >= MAX_PATH)
		return d3_fail(lvl::warn, "the add-on's folder path is too long. Using the game's original Bordello blocks.");
	wchar_t wh[MAX_PATH], ws[MAX_PATH], wm[MAX_PATH], wm2[MAX_PATH];
	swprintf(wh, MAX_PATH, L"%lswatchmen_menu_data\\bordello_d3.block_h_z", dir);
	swprintf(ws, MAX_PATH, L"%lswatchmen_menu_data\\bordello_d3.block_s_z", dir);
	swprintf(wm, MAX_PATH, L"%lswatchmen_menu_data\\manifest.txt", dir);
	swprintf(wm2, MAX_PATH, L"%lswatchmen_menu_data\\bordello_d3.manifest", dir);

	// 1. the ANSI path the engine will get (CreateFileA): plain X:\ path, no best-fit characters, < 259
	char ah[260], as[260];
	BOOL def_h = FALSE, def_s = FALSE;
	const int lh = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wh, -1, ah, sizeof(ah), nullptr, &def_h);
	const int ls = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, ws, -1, as, sizeof(as), nullptr, &def_s);
	char wh8[MAX_PATH * 3];
	WideCharToMultiByte(CP_UTF8, 0, wh, -1, wh8, sizeof(wh8), nullptr, nullptr);
	if (lh <= 0 || ls <= 0 || def_h || def_s || strlen(ah) >= 259 || strlen(as) >= 259 ||
		!(ah[1] == ':' && (ah[2] == '\\' || ah[2] == '/')))
		return d3_fail(lvl::warn, "the install path cannot be passed to the game (needs a plain X:\\ path in the ANSI code page, under 259 chars): %s.", wh8);

	// files present?
	g_d3_hh = open_read_shared(wh);
	if (g_d3_hh == INVALID_HANDLE_VALUE)
		return d3_fail(lvl::warn, "%s not found. Using the game's original Bordello blocks.", "watchmen_menu_data\\bordello_d3.block_h_z");
	g_d3_hs = open_read_shared(ws);
	if (g_d3_hs == INVALID_HANDLE_VALUE)
		return d3_fail(lvl::warn, "%s not found. Using the game's original Bordello blocks.", "watchmen_menu_data\\bordello_d3.block_s_z");

	// manifest
	D3Manifest mf;
	{
		HANDLE hm = open_read_shared(wm);
		const char *mname = "manifest.txt";
		if (hm == INVALID_HANDLE_VALUE)
			hm = open_read_shared(wm2), mname = "bordello_d3.manifest";
		char text[16384];
		DWORD got = 0;
		const bool read_ok = hm != INVALID_HANDLE_VALUE && ReadFile(hm, text, sizeof(text) - 1, &got, nullptr);
		if (hm != INVALID_HANDLE_VALUE)
			CloseHandle(hm);
		if (!read_ok)
			return d3_fail(lvl::warn, "manifest %s missing or unreadable. Using the original blocks.", "watchmen_menu_data\\manifest.txt");
		text[got] = 0;
		char why[200];
		if (!d3_parse_manifest(text, got, mf, why, sizeof(why)))
			return d3_fail(lvl::warn, "manifest %s not usable (%s). Using the original blocks.", mname, why);
	}

	// 2. dir-map self-test (0x4405B7 would rewrite a matching prefix)
	{
		uint32_t raw = 0;
		const uintptr_t arr = rdp(game::kDirMapArray);
		const int count = rd(game::kDirMapCount, raw) ? (int)(raw & 0xFFFFFF) : -1;
		if (count < 0 || count > 256 || (count > 0 && (!arr || !range_ok(arr, (size_t)count * 0x20, false))))
			return d3_fail(lvl::warn, "cannot read the game's directory mapping table. Using the original blocks.");
		for (int i = 0; i < count; ++i)
		{
			const uintptr_t e = arr + (uintptr_t)i * 0x20;
			const uint32_t len = *reinterpret_cast<const uint32_t *>(e);
			const uintptr_t pre = *reinterpret_cast<const uint32_t *>(e + 4);
			// 0.2.0-preview7 (review finding NIT-7): the prefix for the message through rd_cstr (one VirtualQuery for its first byte and one
			// per page it crosses) instead of one range_ok per byte (up to 63 per entry); a byte that is not printable ASCII shows as '?'
			// in this message (the match below compares the raw bytes, unchanged)
			char shown[64];
			if (!rd_cstr(pre, shown, sizeof(shown)))
				snprintf(shown, sizeof(shown), "?");
			if (len == 0)
				return d3_fail(lvl::warn, "directory mapping '%s' would rewrite the install path. Using the original blocks.", shown);
			if (!pre || !range_ok(pre, len, false))
				continue;
			bool match = true;
			for (uint32_t k = 0; k < len && match; ++k)
			{
				const char a = ah[k], b = *reinterpret_cast<const char *>(pre + k);
				if (!a || ((a ^ b) & 0xDF) != 0)
					match = false;
			}
			if (match)
				return d3_fail(lvl::warn, "directory mapping '%s' would rewrite the install path. Using the original blocks.", shown);
		}
	}

	// 3. archive-miss self-test: the engine's own lookup must not find our paths (CRC collision check)
	{
		int32_t archives = 0;
		if (!rd(game::kArchiveCount, archives) || archives <= 0)
		{
			d3_fail(lvl::warn, "the game has not mounted its archives yet; checking again in 5 s.");
			g_d3_retry_at = GetTickCount64() + 5000;
			return false;
		}
		CRITICAL_SECTION *cs = reinterpret_cast<CRITICAL_SECTION *>(game::kFileCs);
		if (!range_ok(game::kFileCs, sizeof(CRITICAL_SECTION), true) || cs->DebugInfo == nullptr)
		{
			d3_fail(lvl::warn, "the game's file lock is not ready yet; checking again in 5 s.");
			g_d3_retry_at = GetTickCount64() + 5000;
			return false;
		}
		typedef uint32_t(__cdecl *Lookup_fn)(const char *, uint32_t *, int *);
		const Lookup_fn lookup = reinterpret_cast<Lookup_fn>(game::kArchiveLookup);
		uint32_t out[2] = {};
		int slot = -1;
		EnterCriticalSection(cs);
		const bool hit_h = (lookup(ah, out, &slot) & 0xFF) != 0;
		const bool hit_s = (lookup(as, out, &slot) & 0xFF) != 0;
		LeaveCriticalSection(cs);
		if (hit_h || hit_s)
			return d3_fail(lvl::warn, "archive lookup unexpectedly matched %s (hash collision). Using the original blocks.", hit_h ? ah : as);
	}

	// 5. sizes
	LARGE_INTEGER sh, ss;
	if (!GetFileSizeEx(g_d3_hh, &sh) || !GetFileSizeEx(g_d3_hs, &ss))
		return d3_fail(lvl::warn, "cannot read the file sizes (error %lu). Using the original blocks.", GetLastError());
	if ((unsigned long long)sh.QuadPart != mf.h_size)
		return d3_fail(lvl::warn, "%s is %llu bytes, the manifest says %llu. Using the original blocks.", "bordello_d3.block_h_z",
			(unsigned long long)sh.QuadPart, mf.h_size);
	if ((unsigned long long)ss.QuadPart != mf.s_size)
		return d3_fail(lvl::warn, "%s is %llu bytes, the manifest says %llu. Using the original blocks.", "bordello_d3.block_s_z",
			(unsigned long long)ss.QuadPart, mf.s_size);

	// 6. header, TOC and pairing; stream magic
	char why[300];
	switch (d3_check_header(g_d3_hh, mf.h_size, mf.s_size, why, sizeof(why)))
	{
	case HdrResult::ok: break;
	case HdrResult::io: return d3_fail(lvl::warn, "header check failed: %s. Using the original blocks.", why);
	case HdrResult::header: return d3_fail(lvl::warn, "header check failed: %s. Using the original blocks.", why);
	case HdrResult::pair: return d3_fail(lvl::warn, "header and stream do not belong together (%s). Using the original blocks.", why);
	case HdrResult::marker: return d3_fail(lvl::warn, "header has no Dominatrix_3 marker (TwilightLadyHair_D3.model). Using the original blocks.");
	}
	uint8_t magic[2] = {};
	if (!read_at(g_d3_hs, 0, magic, 2) || magic[0] != 0x78 || magic[1] != 0x9C)
		return d3_fail(lvl::warn, "header check failed: the stream file does not start with 78 9C. Using the original blocks.");

	// paths: written once; with the detour already in place (pinned reload) they must not change
	if (g_d3_installed)
	{
		if (strcmp(g_d3_path_h, ah) || strcmp(g_d3_path_s, as))
			return d3_fail(lvl::warn, "the install path changed since the hook was installed; restart the game. Using the original blocks.");
	}
	else
	{
		strcpy(g_d3_path_h, ah);
		strcpy(g_d3_path_s, as);
	}
	wcscpy(g_d3_wpath_h, wh);
	wcscpy(g_d3_wpath_s, ws);
	g_d3_mf = mf;
	g_d3_size_h = mf.h_size;
	g_d3_size_s = mf.s_size;
	g_d3_valid = true;
	g_d3_defect = nullptr;
	d3_defect_check(mf.h_sha, mf.h_size, mf.h_sha[0] ? "manifest sha256" : "manifest size (no sha256 in it)");
	return true;
}

// 8-byte compare-exchange at 0x440E45 (0x440E45..0x440E4C lie in one cache line: atomic for the workers).
static bool d3_cmpxchg_site(const uint8_t *expect5, const uint8_t *new5)
{
	const uintptr_t site = game::kFileBufferCtor;
#ifdef WM_SELFTEST
	if (test_cw_fails())
		return false;
#endif
	DWORD old = 0;
	if (!VirtualProtect(reinterpret_cast<void *>(site), 8, PAGE_EXECUTE_READWRITE, &old))
	{
		wlog(lvl::error, "Dominatrix_3: VirtualProtect on 0x440E45 failed (error %lu).", GetLastError());
		return false;
	}
	LONG64 cur;
	memcpy(&cur, reinterpret_cast<const void *>(site), 8);
	bool ok = memcmp(&cur, expect5, 5) == 0;
	if (ok)
	{
		uint8_t nb[8];
		memcpy(nb, &cur, 8);
		memcpy(nb, new5, 5);
		LONG64 nv;
		memcpy(&nv, nb, 8);
		ok = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64 *>(site), nv, cur) == cur;
	}
	DWORD dummy = 0;
	VirtualProtect(reinterpret_cast<void *>(site), 8, old, &dummy);
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void *>(site), 8);
	return ok;
}

static bool d3_install()
{
	if (g_d3_installed)
		return true;
	if (d3_site_is_ours())
	{
		g_d3_installed = true;
		return true;
	}
	char why[300];
	if (!sig_check(game::kSigFileBufferCtor, why, sizeof(why)))
	{
		char have[64] = "(unreadable)";
		if (range_ok(game::kFileBufferCtor, 16, false))
			hex_bytes(reinterpret_cast<const uint8_t *>(game::kFileBufferCtor), 16, have, sizeof(have));
		g_d3_site_bad = true;
		snprintf(g_d3_msg, sizeof(g_d3_msg), "hook site 0x440E45 holds %s, expected b8 01 d4 9b 00 e8 01 0a 55 00 83 ec 18 53 56 8b. Dominatrix_3 disabled.", have);
		wlog(lvl::error, "Dominatrix_3: %s", g_d3_msg);
		return false;
	}
	pin_self();
	uint8_t jmp[5];
	make_rel(jmp, 0xE9, game::kFileBufferCtor, d3_stub_addr());
	if (!d3_cmpxchg_site(game::kSigFileBufferCtor.bytes, jmp))
	{
		snprintf(g_d3_msg, sizeof(g_d3_msg), "writing the hook at 0x440E45 failed. Dominatrix_3 disabled.");
		wlog(lvl::error, "Dominatrix_3: %s", g_d3_msg);
		return false;
	}
	g_d3_installed = true;
	return true;
}

// Toggle ON: validate (once it passes, cached), install, arm.
void d3_on_tick()
{
	if (!g_feat_d3_ok || g_d3_site_bad)
		return;
	if (g_d3_sha_bad)
	{
		snprintf(g_d3_msg, sizeof(g_d3_msg), "SHA-256 mismatch found earlier; not used this session. The in-memory patch applies.");
		return;
	}
	if (!g_d3_valid)
	{
		if (!d3_validate())
			return;
		const bool was = g_d3_installed;
		if (!d3_install())
			return;
		snprintf(g_d3_msg, sizeof(g_d3_msg), "files OK (%llu + %llu bytes, %u assets / %u streams, D3 marker found); hook at 0x440E45 %s",
			g_d3_size_h, g_d3_size_s, g_d3_records, g_d3_streams, was ? "kept from the earlier load" : "installed");
		wlog(lvl::info, "Dominatrix_3: files OK: bordello_d3.block_h_z %llu B, bordello_d3.block_s_z %llu B, %u assets / %u streams, "
			"D3 marker found. FileBuffer hook at 0x440E45 %s (stub 0x%08X); applies from the next Bordello load.",
			g_d3_size_h, g_d3_size_s, g_d3_records, g_d3_streams, was ? "kept from the earlier load" : "installed", (unsigned)d3_stub_addr());
	}
	if (!g_d3_installed)
		return;
	g_d3_want = 1;
	if (g_at_menu || InterlockedCompareExchange(&g_d3_armed, 0, 0))
	{
		InterlockedExchange(&g_d3_armed, 1);
		wlog(lvl::info, "Dominatrix_3: armed (Bordello toggle ON); the next Bordello load uses the add-on's block pair.");
	}
	else
		wlog(lvl::info, "Dominatrix_3: Bordello box ticked outside the main menu: the add-on's block pair is used from the first Bordello load "
			"after the game has been at the main menu. Until then Bordello loads keep game.naz (switching inside a level can hang the load).");
}

static void d3_off_tick()
{
	const bool had = g_d3_want != 0;
	g_d3_want = 0;
	if (!InterlockedCompareExchange(&g_d3_armed, 0, 0))
		return;
	if (g_at_menu)
	{
		InterlockedExchange(&g_d3_armed, 0);
		wlog(lvl::info, "Dominatrix_3: disarmed (Bordello toggle OFF); the next Bordello load uses game.naz. A Bordello level already loaded keeps its blocks.");
	}
	else if (had)
		wlog(lvl::info, "Dominatrix_3: Bordello box unticked outside the main menu: Bordello loads keep the add-on's block pair until the game "
			"has been at the main menu; game.naz is used from the first Bordello load after that.");
}

// build 11: at the main menu the box state takes effect (both directions)
void d3_menu_tick()
{
	if (!g_at_menu)
		return;
	const LONG want = g_d3_want ? 1 : 0;
	if (InterlockedCompareExchange(&g_d3_armed, 0, 0) == want)
		return;
	InterlockedExchange(&g_d3_armed, want);
	wlog(lvl::info, "Dominatrix_3: main menu: the Bordello box change applies now; the next Bordello load uses %s.",
		want ? "the add-on's block pair" : "game.naz");
}

// AddonUninit (spec 5.7). The detour at 0x440E45 is never removed while the process runs. A loader thread can
// be inside d3_pick_path between reading g_d3_armed (1) and writing the latch: if the detour were removed after
// that, the engine would get the D3 header path while later stream opens are no longer redirected (game.naz
// with D3 offsets). The add-on is pinned, so the stub stays valid; disarmed, the next header open latches 0
// and from then on every path passes through unchanged. A pinned reload adopts the detour (AddonInit), and the
// code CRC counts its 5 bytes as the original ones (text_crc_now). The held handles are only the add-on's own
// read-shared locks on its files (the engine opens them by path), so with latch 0 they are released.
void d3_uninstall()
{
	g_d3_want = 0;
	InterlockedExchange(&g_d3_armed, 0); // from here on a header open can only latch 0
	if (!g_d3_installed)
	{
		d3_close_handles();
		g_d3_valid = false;
		return;
	}
	if (InterlockedCompareExchange(&g_d3_latch, 0, 0) != 0)
	{
		wlog(lvl::info, "Dominatrix_3: a D3 Bordello block may still be loaded; hook at 0x440E45 left in place (add-on is pinned), files kept open.");
		return; // handles stay open too: a stream re-open may still come
	}
	d3_close_handles();
	g_d3_valid = false;
	wlog(lvl::info, "Dominatrix_3: disarmed; hook at 0x440E45 left in place (add-on is pinned; it passes every open through), files released.");
}

// ---- optional SHA-256 check on an add-on thread
volatile LONG g_d3_verify_state = 0; // 0 idle, 1 running, 2 ok, 3 mismatch, 4 error
static volatile LONG g_d3_verify_cancel = 0;
LONG g_d3_verify_seen = 0;
static HANDLE g_d3_verify_thread = nullptr;
char g_d3_verify_msg[400] = "";

static bool sha_file(const wchar_t *path, char out[65])
{
	HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	const DWORD kBuf = 1 << 20;
	uint8_t *buf = static_cast<uint8_t *>(malloc(kBuf));
	sha256::Ctx c;
	sha256::init(c);
	bool ok = buf != nullptr;
	while (ok)
	{
		DWORD got = 0;
		if (!ReadFile(h, buf, kBuf, &got, nullptr) || InterlockedCompareExchange(&g_d3_verify_cancel, 0, 0))
			ok = false;
		else if (got == 0)
			break;
		else
			sha256::update(c, buf, got);
	}
	free(buf);
	CloseHandle(h);
	if (ok)
		sha256::final_hex(c, out);
	return ok;
}

static DWORD WINAPI d3_verify_proc(LPVOID)
{
	char hh[65] = "", hs[65] = "";
	if (!g_d3_mf.h_sha[0] || !g_d3_mf.s_sha[0])
	{
		snprintf(g_d3_verify_msg, sizeof(g_d3_verify_msg), "the manifest has no sha256 values");
		InterlockedExchange(&g_d3_verify_state, 4);
		return 0;
	}
	if (!sha_file(g_d3_wpath_h, hh) || !sha_file(g_d3_wpath_s, hs))
	{
		snprintf(g_d3_verify_msg, sizeof(g_d3_verify_msg), "could not read the files (or cancelled)");
		InterlockedExchange(&g_d3_verify_state, 4);
		return 0;
	}
	memcpy(g_d3_sha_h, hh, 65);
	memcpy(g_d3_sha_s, hs, 65);
	const bool okh = ieq(hh, g_d3_mf.h_sha), oks = ieq(hs, g_d3_mf.s_sha);
	if (okh && oks)
	{
		snprintf(g_d3_verify_msg, sizeof(g_d3_verify_msg), "SHA-256 OK for both files");
		InterlockedExchange(&g_d3_verify_state, 2);
	}
	else
	{
		snprintf(g_d3_verify_msg, sizeof(g_d3_verify_msg), "SHA-256 mismatch for %s (%s)", !okh ? "bordello_d3.block_h_z" : "bordello_d3.block_s_z",
			!okh ? hh : hs);
		InterlockedExchange(&g_d3_verify_state, 3);
	}
	return 0;
}

void d3_verify_start()
{
	if (!g_d3_valid || InterlockedCompareExchange(&g_d3_verify_state, 0, 0) == 1)
		return;
	if (g_d3_verify_thread)
	{
		WaitForSingleObject(g_d3_verify_thread, INFINITE); // already finished (state != 1)
		CloseHandle(g_d3_verify_thread);
		g_d3_verify_thread = nullptr;
	}
	pin_self();
	InterlockedExchange(&g_d3_verify_cancel, 0);
	InterlockedExchange(&g_d3_verify_state, 1);
	g_d3_verify_seen = 1;
	g_d3_verify_thread = CreateThread(nullptr, 0, &d3_verify_proc, nullptr, 0, nullptr);
	if (!g_d3_verify_thread)
	{
		InterlockedExchange(&g_d3_verify_state, 4);
		snprintf(g_d3_verify_msg, sizeof(g_d3_verify_msg), "could not start the check thread");
	}
	else
		wlog(lvl::info, "Dominatrix_3: SHA-256 check of both files started on an add-on thread.");
}

void d3_verify_stop()
{
	if (!g_d3_verify_thread)
		return;
	InterlockedExchange(&g_d3_verify_cancel, 1);
	WaitForSingleObject(g_d3_verify_thread, 5000);
	CloseHandle(g_d3_verify_thread);
	g_d3_verify_thread = nullptr;
}

// 'present': report the verify result and the hook's counters (the hook itself never logs)
static LONG g_seen_h_d3 = 0, g_seen_h_orig = 0, g_seen_s_d3 = 0, g_seen_s_orig = 0, g_seen_badflags = 0;
static LONG g_seen_h_kept = 0, g_seen_badflags_s_d3 = 0; // 0.2.0-preview7 (MIN-14)
static ULONGLONG g_kept_note_at = 0, g_bad_s_note_at = 0;
static LONG g_seen_bl_hdr = 0, g_seen_bl_frag = 0;
bool g_bl_seen_any = false; // a 'Last Bordello load' event arrived since this load of the add-on
static ULONGLONG g_stream_log_tick = 0;
char g_bordello_last_path[200] = "not tracked yet (from the first time the Bordello box is ticked)";

void d3_counters_reset_seen()
{
	g_seen_bl_hdr = g_bl_hdr;
	g_seen_bl_frag = g_bl_frag;
	g_seen_h_d3 = g_cnt_h_d3;
	g_seen_h_orig = g_cnt_h_orig;
	g_seen_s_d3 = g_cnt_s_d3;
	g_seen_s_orig = g_cnt_s_orig;
	g_seen_badflags = g_cnt_badflags;
	g_seen_h_kept = g_cnt_h_kept;
	g_seen_badflags_s_d3 = g_cnt_badflags_s_d3;
}

// 'Last Bordello load' line, from the newest of the two events (header open at 0x440E45, Bordello Enemies
// fragment in the ReadHeader hook). Nothing to show until one of the two hooks has seen something.
static void bordello_last_update()
{
	const LONG h = InterlockedCompareExchange(&g_bl_hdr, 0, 0), f = InterlockedCompareExchange(&g_bl_frag, 0, 0);
	const unsigned opens = (unsigned)(g_cnt_h_d3 + g_cnt_h_orig);
	char num[40] = "";
	if (h)
		snprintf(num, sizeof(num), " (header open #%u)", opens);
	const LONG hc = h & 7, fc = f & 7;
	const bool frag_newer = (f >> 3) > (h >> 3);
	// a D3 header makes the whole load D3; its Enemies fragment then reads 'already present' (or 'off')
	if (hc == kHdrD3 && (!frag_newer || fc != kFragPatched))
	{
		snprintf(g_bordello_last_path, sizeof(g_bordello_last_path), "Dominatrix_3 block pair%s", num);
		return;
	}
	const char *t = nullptr;
	if (frag_newer)
		t = fc == kFragOff ? "off: original blocks, unchanged" :
			fc == kFragPatched ? "original blocks + in-memory patch applied" :
			fc == kFragAlready ? "original blocks (in-memory patch: already present)" :
			"original blocks (in-memory patch: refused, data not as expected)";
	else if (hc == kHdrOrigOff)
		t = "off: original blocks, unchanged";
	else // box ticked, header from game.naz: the Enemies fragment (if the hook is in) decides the rest
		t = g_hook_installed ? "original blocks (in-memory patch: waiting for the Enemies fragment)" :
			"original blocks (in-memory patch: not installed)";
	snprintf(g_bordello_last_path, sizeof(g_bordello_last_path), "%s%s", t, num);
}

// 0.2.0-preview23: the data in use has the cage-dance states 64 .. 66: the validated manifest says dance_states=64,65,66 and the newest
// Bordello header open read the add-on's pair (the caller also checks that the running level is the Bordello)
bool d3_dances_loaded()
{
	const LONG h = InterlockedCompareExchange(&g_bl_hdr, 0, 0);
	return g_d3_valid && !strcmp(g_d3_mf.dance_states, "64,65,66") && (h & 7) == kHdrD3;
}

// 0.2.0-preview24: the validated manifest lists dancer members (the variant test 5 data): the outfit hook then holds back the members
// named Dancer_* unless "Allow enemies to wear dancer outfits" is ticked
bool d3_dancers_in_data() { return g_d3_valid && g_d3_mf.dancer_members[0] != 0; }

// 0.2.0-preview25: the data in use has the idle / fidget states 90 .. 115 of the Enemy04 class (manifest fidget_states=90-115, the newest
// Bordello header open read the add-on's pair)
bool d3_fidgets_loaded()
{
	const LONG h = InterlockedCompareExchange(&g_bl_hdr, 0, 0);
	return g_d3_valid && !strcmp(g_d3_mf.fidget_states, "90-115") && (h & 7) == kHdrD3;
}

#ifdef WM_SELFTEST
// 0.2.0-preview23: the manifest is read once per session (when the files first validate); the host runs a manifest text through the
// same parser and puts its dance_states into the validated manifest (returns 0 when the parser refuses the text)
extern "C" __declspec(dllexport) int wm_test_d3_manifest(const char *text)
{
	D3Manifest mf;
	char why[160];
	if (!d3_parse_manifest(text, strlen(text), mf, why, sizeof(why)))
		return 0;
	snprintf(g_d3_mf.dance_states, sizeof(g_d3_mf.dance_states), "%s", mf.dance_states);
	snprintf(g_d3_mf.dancer_members, sizeof(g_d3_mf.dancer_members), "%s", mf.dancer_members); // 0.2.0-preview24
	snprintf(g_d3_mf.fidget_states, sizeof(g_d3_mf.fidget_states), "%s", mf.fidget_states);    // 0.2.0-preview25
	return 1;
}
#endif

// no event yet: say whether a Bordello load would be seen at all
static void bordello_last_none()
{
	snprintf(g_bordello_last_path, sizeof(g_bordello_last_path), "%s",
		g_hook_installed || g_d3_installed ? "no Bordello load seen yet this session" :
		g_have.bordello ? "not tracked (the in-memory patch hook is not installed, see the log)" :
		"not tracked yet (from the first time the Bordello box is ticked)");
}

void d3_report(bool bordello_on)
{
	const LONG v = InterlockedCompareExchange(&g_d3_verify_state, 0, 0);
	if (v != g_d3_verify_seen)
	{
		g_d3_verify_seen = v;
		if (v == 2 || v == 3)
			d3_defect_check(g_d3_sha_h, g_d3_size_h, "SHA-256 check");
		if (v == 2)
			wlog(lvl::info, "Dominatrix_3: %s.", g_d3_verify_msg);
		else if (v == 3)
		{
			g_d3_sha_bad = true;
			g_d3_want = 0;
			InterlockedExchange(&g_d3_armed, 0);
			snprintf(g_d3_msg, sizeof(g_d3_msg), "%s; disarmed from the next Bordello load", g_d3_verify_msg);
			wlog(lvl::warn, "Dominatrix_3: %s; disarmed from the next Bordello load.", g_d3_verify_msg);
		}
		else if (v == 4)
			wlog(lvl::warn, "Dominatrix_3: SHA-256 check not done: %s.", g_d3_verify_msg);
	}
	const LONG hd = g_cnt_h_d3, ho = g_cnt_h_orig;
	const LONG bh = InterlockedCompareExchange(&g_bl_hdr, 0, 0);
	if (hd != g_seen_h_d3)
	{
		wlog(lvl::info, "Dominatrix_3: Bordello header #%u opened from %s (D3 build); its stream follows it.", (unsigned)(hd + ho), g_d3_path_h);
		g_seen_h_d3 = hd;
	}
	if (ho != g_seen_h_orig)
	{
		// the box state recorded at the open (the newest header event, when it is a game.naz one)
		const bool was_on = (bh & 7) == kHdrOrigOn || ((bh & 7) == kHdrD3 && bordello_on);
		wlog(lvl::info, "Dominatrix_3: Bordello header #%u opened from game.naz (%s).", (unsigned)(hd + ho), was_on ? "files not valid" : "toggle off");
		g_seen_h_orig = ho;
	}
	const LONG bf_ev = InterlockedCompareExchange(&g_bl_frag, 0, 0);
	if (bh != g_seen_bl_hdr || bf_ev != g_seen_bl_frag)
	{
		g_seen_bl_hdr = bh;
		g_seen_bl_frag = bf_ev;
		g_bl_seen_any = true;
		bordello_last_update();
	}
	else if (!g_bl_seen_any)
		bordello_last_none();
	const ULONGLONG now = GetTickCount64();
	const LONG sd = g_cnt_s_d3, so = g_cnt_s_orig, bf = g_cnt_badflags;
	if ((sd != g_seen_s_d3 || so != g_seen_s_orig) && now - g_stream_log_tick >= 3000)
	{
		g_stream_log_tick = now;
		if (sd != g_seen_s_d3)
			wlog(lvl::info, "Dominatrix_3: %ld Bordello stream opens served from bordello_d3.block_s_z (total %ld).", sd - g_seen_s_d3, sd);
		if (so != g_seen_s_orig)
			wlog(lvl::info, "Dominatrix_3: %ld Bordello stream opens served from game.naz (total %ld).", so - g_seen_s_orig, so);
		g_seen_s_d3 = sd;
		g_seen_s_orig = so;
	}
	if (bf != g_seen_badflags)
	{
		wlog(lvl::warn, "Dominatrix_3: %ld Bordello block open(s) with unexpected flags were left to the game.", bf - g_seen_badflags);
		g_seen_badflags = bf;
	}
	// 0.2.0-preview7 (MIN-14): one line per new event, at most one line a second each (a burst is summed up in the next line)
	char more[64];
	const LONG kept = InterlockedCompareExchange(&g_cnt_h_kept, 0, 0);
	if (kept != g_seen_h_kept && (!g_kept_note_at || now - g_kept_note_at >= 1000))
	{
		const LONG d = kept - g_seen_h_kept;
		more[0] = 0;
		if (d > 1)
			snprintf(more, sizeof(more), " (%ld times since the last note)", (long)d);
		g_seen_h_kept = kept;
		g_kept_note_at = now;
		wlog(lvl::warn, "Dominatrix_3: the engine re-opened the Bordello header within one load; the %s header was kept so it matches the streams already served.%s",
			InterlockedCompareExchange(&g_d3_kept_latch, 0, 0) ? "D3" : "original", more);
	}
	const LONG bs = InterlockedCompareExchange(&g_cnt_badflags_s_d3, 0, 0);
	if (bs != g_seen_badflags_s_d3 && (!g_bad_s_note_at || now - g_bad_s_note_at >= 1000))
	{
		const LONG d = bs - g_seen_badflags_s_d3;
		more[0] = 0;
		if (d > 1)
			snprintf(more, sizeof(more), " (%ld times since the last note)", (long)d);
		g_seen_badflags_s_d3 = bs;
		g_bad_s_note_at = now;
		wlog(lvl::error, "Dominatrix_3: a Bordello stream open with unexpected flags 0x%X while the D3 header is in use was left to the game (header and stream may not match).%s",
			(unsigned)InterlockedCompareExchange(&g_d3_badflags_last, 0, 0), more);
	}
}

void bordello_set(bool on)
{
	if (on)
	{
		// (b) in-memory gimp -> dominatrix + Sound patch (v0.1.1); on a D3 block it finds the change already there.
		// Installed at the first tick and kept (watching only while the box is off) until the add-on unloads.
		if (g_hook_installed)
			wlog(lvl::info, "Bordello ON: in-memory patch on again (hook in slot 0xA35F44 kept). Applies on the next Bordello load.");
		else
		{
			pin_self();
			if (swap_slot(game::kFragmentReadHeaderSlot, game::kFragmentReadHeader, reinterpret_cast<uintptr_t>(&read_header_hook)))
			{
				g_hook_installed = true;
				wlog(lvl::info, "Bordello ON: Fragment::ReadHeader slot 0xA35F44 now points to the add-on (0x%08X). Applies on the next Bordello load.",
					(unsigned)reinterpret_cast<uintptr_t>(&read_header_hook));
			}
		}
		// (c) eyelashes, every level
		if (!g_lash_installed && g_feat_lash_ok)
		{
			pin_self();
			if (swap_slot(lash::kVbReadStreamSlot, lash::kVbReadStream, reinterpret_cast<uintptr_t>(&vb_read_hook)))
			{
				g_lash_installed = true;
				snprintf(g_lash_msg, sizeof(g_lash_msg), "hook installed (applies from the next level load)");
				wlog(lvl::info, "Lashes ON: VertexBuffer_Dx9::ReadStream slot 0x9ED248 now points to the add-on (0x%08X). Applies from the next level load.",
					(unsigned)reinterpret_cast<uintptr_t>(&vb_read_hook));
			}
			else
				snprintf(g_lash_msg, sizeof(g_lash_msg), "hook NOT installed (slot 0x9ED248 not as expected, see log)");
		}
		InterlockedExchange(&g_lash_on, g_lash_installed ? 1 : 0);
		// (a) Dominatrix_3 block pair
		d3_on_tick();
	}
	else
	{
		InterlockedExchange(&g_bordello_on, 0);
		if (g_hook_installed)
			wlog(lvl::info, "Bordello OFF: in-memory patch off from the next Bordello load. The hook in slot 0xA35F44 stays until the add-on "
				"unloads; until the box is ticked again it only notes which Bordello blocks load.");
		InterlockedExchange(&g_lash_on, 0);
		if (g_lash_installed &&
			swap_slot(lash::kVbReadStreamSlot, reinterpret_cast<uintptr_t>(&vb_read_hook), lash::kVbReadStream))
		{
			g_lash_installed = false;
			snprintf(g_lash_msg, sizeof(g_lash_msg), "off (buffers already loaded keep the fix until their level is loaded again)");
			wlog(lvl::info, "Lashes OFF: slot 0x9ED248 restored to 0x00454216. Already loaded heads keep the fix until their level is loaded again.");
		}
		d3_off_tick();
	}
	if (on)
		InterlockedExchange(&g_bordello_on, 1); // box ticked; the D3 header event records it even if the slot hook failed
}

// AddonUninit: the only place the Fragment::ReadHeader slot is put back
void read_header_hook_remove()
{
	if (g_hook_installed &&
		swap_slot(game::kFragmentReadHeaderSlot, reinterpret_cast<uintptr_t>(&read_header_hook), game::kFragmentReadHeader))
	{
		g_hook_installed = false;
		wlog(lvl::info, "Bordello: slot 0xA35F44 restored to 0x0054306D.");
	}
}

// =====================================================================================================
// v0.1.3 skin check (Bordello): READ ONLY. Runs once per button press from 'present' on the game thread.
// For every active DOMINATRICE it logs the per-mesh texture-sheet table of the character's visual (the
// "Character" node that draws her), the sheets her render instances are drawn with, her head and kit, and
// which collection member (Dominatrix_N) her model list matches. Never writes game memory, never calls game code.
//
// Why there is no "repair" box (read from code, see README_MOD.md): the table at +0x1A8/+0x1B0/+0x1B4 is only
// read when the render objects are (re)built (Character vfunc_37 0x4CA09F -> 0x4BEA65 -> 0x49CEED), by the
// description serialiser 0x49F95E and by script messages. Each render instance keeps its own copy of the sheet
// (+0x10, set by 0x58F16F) and the material binds read the sheet from the render path, not from the table.
// The game's own per-mesh setter (BaseModel.SetTextureSheetPivotLodMesh -> 0x4A2F81) therefore writes the
// table AND pushes the sheet into the matching render instance. A 4-byte write into +0x1B4 alone would not
// change what is drawn until the render objects are rebuilt.
// =====================================================================================================
char g_skin_msg[480] = "not run yet (press the button in a level)";

// Native class test: [obj+4] = EntityType, walk the +0x30 parent links (like 0x4AF5C6 / 0x48DA8F).
bool native_is(uintptr_t obj, uintptr_t type_global)
{
	const uintptr_t want = rdp(type_global);
	if (!obj || !want)
		return false;
	uintptr_t t = rdp(obj + 4);
	for (int depth = 0; t && depth < 32; ++depth)
	{
		if (t == want)
			return true;
		t = rdp(t + game::kEntityTypeParent);
	}
	return false;
}

// Copy a C string from game memory (printable ASCII only, truncated to out_size - 1). False if unreadable.
bool rd_cstr(uintptr_t p, char *out, size_t out_size)
{
	if (!out || out_size == 0)
		return false;
	out[0] = '\0';
	if (!p)
		return false;
	size_t i = 0;
	while (i + 1 < out_size)
	{
		const uintptr_t a = p + i;
		if ((i == 0 || (a & 0xFFF) == 0) && !range_ok(a, 1, false))
		{
			out[i] = '\0';
			return i > 0;
		}
		const char c = *reinterpret_cast<const char *>(a);
		if (!c)
			break;
		out[i++] = (c >= 0x20 && c < 0x7F) ? c : '?';
	}
	out[i] = '\0';
	return true;
}

char lower_c(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool ci_contains(const char *hay, const char *needle)
{
	if (!hay || !needle)
		return false;
	const size_t n = strlen(needle);
	for (; *hay; ++hay)
	{
		size_t k = 0;
		while (k < n && hay[k] && lower_c(hay[k]) == lower_c(needle[k]))
			++k;
		if (k == n)
			return true;
	}
	return n == 0;
}

static bool ci_eq(const char *a, const char *b)
{
	for (; *a && *b; ++a, ++b)
		if (lower_c(*a) != lower_c(*b))
			return false;
	return *a == *b;
}

const char *base_name(const char *p)
{
	const char *b = p;
	for (const char *q = p; *q; ++q)
		if (*q == '/' || *q == '\\')
			b = q + 1;
	return b;
}

// The elements of a script list with the given type-info global (+0x30 = slots per element). 0.2.0-preview7 (MIN-8): a wrapper
// around script_list.h; no bound but max_out (as before).
int tlist_read(uintptr_t list_obj, uintptr_t ti_global, uintptr_t *out, int max_out)
{
	GlobalMem g;
	return slist::read(g, list_obj, ti_global, out, max_out, slist::Bound::none());
}

void read_names(uintptr_t model, Names &out)
{
	out.n = 0;
	uintptr_t el[kMaxNames];
	const int n = tlist_read(model + game::kBM_ModelNames, game::kStringListTI, el, kMaxNames);
	for (int i = 0; i < n; ++i)
		rd_cstr(el[i], out.s[i], sizeof(out.s[i]));
	out.n = n;
}

// The engine blanks every model name containing one of these before it copies a collection member's names
// (0x69C8E3: "Head", "Eye", "head", "eye", "gimpmask", "GimpMask"); compare names the same way.
static bool engine_blanks(const char *s)
{
	static const char *const k[] = { "Head", "Eye", "head", "eye", "gimpmask", "GimpMask" };
	if (!s[0])
		return true;
	for (const char *w : k)
		if (strstr(s, w))
			return true;
	return false;
}

static bool names_match(const Names &a, const Names &b)
{
	if (a.n != b.n || a.n == 0)
		return false;
	for (int i = 0; i < a.n; ++i)
	{
		const bool ba = engine_blanks(a.s[i]), bb = engine_blanks(b.s[i]);
		if (ba != bb || (!ba && !ci_eq(a.s[i], b.s[i])))
			return false;
	}
	return true;
}

static bool names_have(const Names &n, const char *needle)
{
	for (int i = 0; i < n.n; ++i)
		if (ci_contains(n.s[i], needle))
			return true;
	return false;
}

// The per-mesh table of a BaseModel, checked for the layout 0x4A913E builds (sorted keys, slots in range).
struct SheetTable { uint32_t n = 0; uintptr_t keys = 0, vals = 0; };
static bool read_table(uintptr_t model, SheetTable &t, char *why, size_t why_size)
{
	uint32_t raw = 0, slots_raw = 0;
	t = SheetTable();
	if (!rd(model + game::kBM_SheetCount, raw) || !rd(model + game::kBM_SlotCount, slots_raw))
	{
		snprintf(why, why_size, "table header unreadable");
		return false;
	}
	t.n = raw & 0x7FFFFF;
	const uint32_t slots = slots_raw & 0xFFFFFF;
	if (t.n == 0)
		return true;
	if (t.n > 4096 || slots == 0 || slots > 64)
	{
		snprintf(why, why_size, "table count %u / slot count %u out of range", t.n, slots);
		return false;
	}
	t.keys = rdp(model + game::kBM_SheetKeys);
	t.vals = rdp(model + game::kBM_SheetVals);
	if (!t.keys || !t.vals || !range_ok(t.keys, t.n * 4, false) || !range_ok(t.vals, t.n * 4, false))
	{
		snprintf(why, why_size, "table arrays unreadable (keys 0x%08X, sheets 0x%08X, %u entries)", (unsigned)t.keys, (unsigned)t.vals, t.n);
		return false;
	}
	const uint32_t *k = reinterpret_cast<const uint32_t *>(t.keys);
	for (uint32_t i = 0; i < t.n; ++i)
	{
		if (i > 0 && k[i] <= k[i - 1])
		{
			snprintf(why, why_size, "table keys not strictly ascending at entry %u (0x%08X after 0x%08X)", i, k[i], k[i - 1]);
			return false;
		}
		if ((k[i] >> 24) >= slots)
		{
			snprintf(why, why_size, "table key 0x%08X names slot %u, the model has %u slots", k[i], k[i] >> 24, slots);
			return false;
		}
	}
	return true;
}

static uintptr_t table_val(const SheetTable &t, uint32_t i) { return reinterpret_cast<const uint32_t *>(t.vals)[i]; }
static uint32_t table_key(const SheetTable &t, uint32_t i) { return reinterpret_cast<const uint32_t *>(t.keys)[i]; }
static int table_find(const SheetTable &t, uint32_t key)
{
	for (uint32_t i = 0; i < t.n; ++i)
		if (table_key(t, i) == key)
			return (int)i;
	return -1;
}

// The sheet list of a Texture (v0.1.4 layout, read from code: vtable 0xA34DEC, count [tex+0xC4] & 0xFFFFFF, array
// [[tex+0xC0]+4]). Returns "" and fills out[0..n) on success, else why the list cannot be used.
static const char *texture_sheets(uintptr_t tex, uintptr_t *out, int max_out, int &n)
{
	n = 0;
	uint32_t vt = 0, cnt_raw = 0;
	if (!rd(tex, vt))
		return "texture unreadable";
	if (vt != game::kTextureVtbl)
		return "texture's vtable is not 0x00A34DEC (not a Texture)";
	const uintptr_t storage = rdp(tex + game::kTex_SheetStorage);
	const uintptr_t arr = storage ? rdp(storage + 4) : 0;
	if (!rd(tex + game::kTex_SheetCount, cnt_raw) || !arr)
		return "texture's sheet list unreadable";
	const uint32_t cnt = cnt_raw & 0xFFFFFF;
	if (cnt == 0 || cnt > (uint32_t)max_out || !range_ok(arr, cnt * 4, false))
		return "texture's sheet list out of range";
	for (uint32_t i = 0; i < cnt; ++i)
		out[i] = reinterpret_cast<const uint32_t *>(arr)[i];
	n = (int)cnt;
	return "";
}

// What a sheet is: name, uniqueID, its texture and diffuse override, and the texture's "Black" sheet.
struct SheetInfo
{
	bool ok = false;           // a TextureSheet listed in its own texture's sheet list
	const char *why = "";
	char name[64] = "";
	uint64_t id = 0;
	uintptr_t tex = 0;
	char tex_path[160] = "";
	uintptr_t diffuse = 0;
	char diffuse_path[160] = "";
	uintptr_t black = 0;       // the texture's sheet with the Black uniqueID (0x524CAF search, re-done read-only)
	bool is_black = false;
	bool is_white_tex = false; // the sheet belongs to FemaleSkinBody_White.bmp
};
static void read_sheet(uintptr_t sheet, SheetInfo &si)
{
	si = SheetInfo();
	if (!native_is(sheet, game::kNativeTextureSheet))
	{
		si.why = "not a TextureSheet";
		return;
	}
	rd_cstr(rdp(sheet + game::kSheet_Name), si.name, sizeof(si.name));
	uint32_t lo = 0, hi = 0;
	rd(sheet + game::kSheet_IdLo, lo);
	rd(sheet + game::kSheet_IdHi, hi);
	si.id = ((uint64_t)hi << 32) | lo;
	si.diffuse = rdp(sheet + game::kSheet_DiffuseOverride);
	if (si.diffuse)
		rd_cstr(rdp(si.diffuse + game::kRes_Path), si.diffuse_path, sizeof(si.diffuse_path));
	si.tex = rdp(sheet + game::kSheet_Texture);
	if (!si.tex)
	{
		si.why = "sheet has no texture (+0x64)";
		return;
	}
	rd_cstr(rdp(si.tex + game::kRes_Path), si.tex_path, sizeof(si.tex_path));
	si.is_white_tex = ci_contains(si.tex_path, "FemaleSkinBody_White");
	si.is_black = si.id == game::kSheetIdBlack || ci_contains(si.diffuse_path, "FemaleSkinBody_Black");
	uintptr_t list[64];
	int cnt = 0;
	si.why = texture_sheets(si.tex, list, 64, cnt);
	if (si.why[0])
		return;
	bool self = false;
	for (int i = 0; i < cnt; ++i)
	{
		const uintptr_t s = list[i];
		if (s == sheet)
			self = true;
		uint32_t slo = 0, shi = 0;
		if (s && rd(s + game::kSheet_IdLo, slo) && rd(s + game::kSheet_IdHi, shi) &&
			(((uint64_t)shi << 32) | slo) == game::kSheetIdBlack && !si.black)
			si.black = s;
	}
	if (!self)
	{
		si.why = "sheet is not in its texture's sheet list";
		return;
	}
	si.ok = true;
}

// Texture path of the mesh a key names, the way 0x4A56C2 reaches it (0x53BC74 -> handle object +0x40). Also gives the
// mesh's render id, the value 0x4A2F81 compares with each render instance's +0x0C (0 when not reachable).
static bool mesh_texture(uintptr_t model, uint32_t key, char *out, size_t out_size, uintptr_t *render_id = nullptr)
{
	out[0] = '\0';
	if (render_id)
		*render_id = 0;
	const uint32_t slot = key >> 24, pivot = (key >> 16) & 0xFF, lod = (key >> 8) & 0xFF, mesh = key & 0xFF;
	uint32_t slots_raw = 0, parts_raw = 0, mcount_raw = 0, idx = 0;
	int32_t maxlod = -1;
	const uintptr_t slot_arr = rdp(model + game::kBM_Slots);
	if (!slot_arr || !rd(model + game::kBM_SlotCount, slots_raw) || slot >= (slots_raw & 0xFFFFFF))
		return false;
	const uintptr_t mr = rdp(slot_arr + slot * 8);
	if (!mr || !rd(mr + game::kMR_Parts, parts_raw) || pivot >= (parts_raw & 0xFFFFFF) || !rd(mr + game::kMR_MaxLod, maxlod) ||
		(int32_t)lod > maxlod)
		return false;
	const uintptr_t data = rdp(mr + game::kMR_Data);
	const uintptr_t lods = data ? rdp(data + game::kMRD_Pivots + pivot * game::kMRD_PivotStride) : 0;
	const uintptr_t lodrec = lods ? lods + lod * game::kLodStride : 0;
	const uintptr_t meshes = lodrec ? rdp(lodrec) : 0;
	if (!meshes || !rd(lodrec + 4, mcount_raw) || mesh >= (mcount_raw & 0xFFFFFF))
		return false;
	const uintptr_t mrec = meshes + mesh * game::kMeshStride;
	if (render_id)
	{
		// 0x49BC1F, else 0x49F32D (& ~3)
		uintptr_t id = rdp(mrec + game::kMesh_RenderId);
		if (!id)
			id = rdp(mrec + game::kMesh_RenderIdAlt) & ~(uintptr_t)3;
		*render_id = id;
	}
	const uintptr_t ilist = rdp(mrec + game::kMesh_IndexList);
	if (!ilist || !rd(ilist, idx) || idx > 0xFFFF)
		return false;
	const uintptr_t handles = rdp(mr + game::kMR_TexHandles);
	const uintptr_t obj = handles ? rdp(handles + idx * 8) : 0;
	return obj && rd_cstr(rdp(obj + game::kRes_Path), out, out_size);
}

// The render objects at +0xC8 (+0x0C instance array, +0x10 count). ro = 0: none built yet.
static bool render_items(uintptr_t vis, uintptr_t &ro, uintptr_t &items, uint32_t &cnt)
{
	cnt = 0;
	ro = rdp(vis + game::kBM_RenderObjs);
	uint32_t ro_raw = 0;
	items = ro ? rdp(ro + game::kRO_Items) : 0;
	if (!items || !rd(ro + game::kRO_Count, ro_raw))
		return false;
	cnt = ro_raw & 0xFFFFFF;
	if (cnt > 512 || !range_ok(items, cnt * 4, false))
	{
		cnt = 0;
		return false;
	}
	return true;
}
static uintptr_t render_item(uintptr_t items, uint32_t i) { return reinterpret_cast<const uint32_t *>(items)[i]; }

// The first render instance whose +0x0C is id (the 0x4A2F81 search); 0 if none.
static uintptr_t render_find(uintptr_t items, uint32_t cnt, uintptr_t id)
{
	if (!id)
		return 0;
	for (uint32_t i = 0; i < cnt; ++i)
	{
		const uintptr_t it = render_item(items, i);
		uintptr_t m = 0;
		if (it && rd(it + game::kRI_Mesh, m) && m == id)
			return it;
	}
	return 0;
}

struct SkinStats { int doms = 0, read = 0, no_visual = 0, refused = 0, dark = 0, dark_bad_table = 0, dark_bad_drawn = 0, dark_unknown = 0, tan = 0, tan_white = 0, truncated = 0; };

// The stored textureSheetsDescription of a BaseModel (string object at +0x1DC: length, +0x1E0: text). checked: the
// text could be read in full (up to 4 KB); well: printable, ends with ',' and, for version 2, is 1 + 5n tokens of
// "slot,pivot,lod,/path,id" (the tokeniser 0x413219 drops empty tokens; 0x4A56C2 reads 5 per record).
struct DescInfo { uint32_t len = 0; bool checked = false, well = false; int version = -1, records = 0; const char *why = ""; };
static bool all_digits(const char *a, const char *b) { if (a == b || b - a > 20) return false; for (; a < b; ++a) if (*a < '0' || *a > '9') return false; return true; }
static void read_desc(uintptr_t model, DescInfo &d)
{
	d = DescInfo();
	rd(model + game::kBM_DescLen, d.len);
	if (!d.len)
		return;
	static char text[4100];
	const uintptr_t p = rdp(model + game::kBM_DescPtr);
	if (d.len > 4096)
	{
		d.why = "longer than 4 KB";
		return;
	}
	if (!p || !range_ok(p, d.len + 1, false))
	{
		d.why = "text unreadable";
		return;
	}
	memcpy(text, reinterpret_cast<const void *>(p), d.len + 1);
	d.checked = true;
	if (text[d.len] != 0 || strnlen(text, d.len) != d.len)
	{
		d.why = "the stored length is not the text's length";
		return;
	}
	for (uint32_t i = 0; i < d.len; ++i)
		if (text[i] < 0x20 || text[i] > 0x7E)
		{
			d.why = "non-printable bytes in the text";
			return;
		}
	if (text[d.len - 1] != ',')
	{
		d.why = "does not end with ',' (cut inside a record)";
		return;
	}
	// tokens (empty ones dropped, like 0x413219 with its last argument 0)
	const char *tok[1024][2];
	int nt = 0;
	for (const char *q = text; *q && nt < 1024;)
	{
		const char *e = strchr(q, ',');
		if (!e)
			e = q + strlen(q);
		if (e > q)
			tok[nt][0] = q, tok[nt][1] = e, ++nt;
		q = *e ? e + 1 : e;
	}
	if (nt == 0 || !all_digits(tok[0][0], tok[0][1]))
	{
		d.why = "no version token";
		return;
	}
	d.version = atoi(tok[0][0]);
	if (d.version != 2)
	{
		d.well = true; // version 1 (0x4A544A) is not checked further
		d.records = -1;
		return;
	}
	if ((nt - 1) % 5 != 0)
	{
		d.why = "the token count is not 1 + 5 per record";
		return;
	}
	for (int r = 1; r < nt; r += 5)
		if (!all_digits(tok[r][0], tok[r][1]) || !all_digits(tok[r + 1][0], tok[r + 1][1]) || !all_digits(tok[r + 2][0], tok[r + 2][1]) ||
			tok[r + 3][0][0] != '/' || !all_digits(tok[r + 4][0], tok[r + 4][1]))
		{
			d.why = "a record is not slot,pivot,lod,/path,id";
			return;
		}
	d.records = (nt - 1) / 5;
	d.well = true;
}
// Description length in the shipped data for a collection member (measured, see game.h); 0 = not known.
static uint32_t expected_desc_len(const char *member)
{
	if (strncmp(member, "Dominatrix_", 11) != 0 || !all_digits(member + 11, member + strlen(member)))
		return 0;
	const int n = atoi(member + 11);
	if (n == 5 || n == 7 || n == 10)
		return game::kDescLenAfro;
	return n >= 1 && n <= 10 ? game::kDescLenPlain : 0;
}

static void skin_one(int index, uintptr_t e, uintptr_t m, SkinStats &st)
{
	char pos[64] = "?";
	float p[3];
	if (rd(e + game::kPivotWorldPos, p) && sane_float(p[0]) && sane_float(p[1]) && sane_float(p[2]))
		snprintf(pos, sizeof(pos), "(%.2f, %.2f, %.2f)", p[0], p[1], p[2]);
	const uintptr_t vis = rdp(m + game::kCR_Visual);
	if (!vis)
	{
		++st.no_visual;
		wlog(lvl::info, "SKIN #%d entity 0x%08X pos %s: no visual (CharacterRoot +0x24 m_echaractervisual is 0)", index, (unsigned)e, pos);
		return;
	}
	const uintptr_t vm = members_of(vis);
	const uintptr_t back = vm ? rdp(vm + game::kCV_Root) : 0;
	char why[200] = "";
	SheetTable tab;
	if (!native_is(vis, game::kNativeCharacter))
		snprintf(why, sizeof(why), "visual 0x%08X is not a native Character node", (unsigned)vis);
	else if (back && back != e)
		snprintf(why, sizeof(why), "visual 0x%08X: its m_echaracterroot is 0x%08X, not this character", (unsigned)vis, (unsigned)back);
	else
		read_table(vis, tab, why, sizeof(why));
	if (why[0])
	{
		++st.refused;
		wlog(lvl::warn, "SKIN #%d entity 0x%08X pos %s: REFUSED, unexpected layout: %s", index, (unsigned)e, pos, why);
		return;
	}

	// kit (visual modelNames), head (head controller -> head character), flags
	static Names vn, hn, mn;
	read_names(vis, vn);
	char kit[400] = "";
	for (int i = 0; i < vn.n; ++i)
		if (vn.s[i][0])
		{
			const size_t used = strlen(kit);
			snprintf(kit + used, sizeof(kit) - used, "%s%s", used ? " + " : "", base_name(vn.s[i]));
		}
	const uintptr_t hc = vm ? rdp(vm + game::kCV_HeadCtrl) : 0;
	const uintptr_t hcm = members_of(hc);
	int32_t head_index = -1;
	if (hcm)
		rd(hcm + game::kHC_ModelIndex, head_index);
	const uintptr_t hchar = hcm ? rdp(hcm + game::kHC_HeadCharacter) : 0;
	char head[200] = "";
	hn.n = 0;
	if (native_is(hchar, game::kNativeCharacter))
	{
		read_names(hchar, hn);
		for (int i = 0; i < hn.n; ++i)
			if (hn.s[i][0])
			{
				const size_t used = strlen(head);
				snprintf(head + used, sizeof(head) - used, "%s%s", used ? " + " : "", base_name(hn.s[i]));
			}
		// the textures in the head character's sheet table, for information only: a face-rig model can list the
		// sheets of several faces (v0.1.3 log: Female_White2 / Female_White3 list GogoHeadAfro.bmp), so they say
		// nothing about which face is drawn and are not used to classify the head (v0.1.4)
		SheetTable ht;
		char hwhy[160];
		if (read_table(hchar, ht, hwhy, sizeof(hwhy)) && ht.n)
		{
			char seen[4][48] = {};
			int ns = 0;
			for (uint32_t i = 0; i < ht.n && i < 64 && ns < 4; ++i)
			{
				char tp[160] = "";
				const uintptr_t sh = table_val(ht, i);
				if (!native_is(sh, game::kNativeTextureSheet) || !rd_cstr(rdp(rdp(sh + game::kSheet_Texture) + game::kRes_Path), tp, sizeof(tp)))
					continue;
				const char *bn = base_name(tp);
				bool dup = false;
				for (int k = 0; k < ns; ++k)
					dup = dup || ci_eq(seen[k], bn);
				if (!dup)
					snprintf(seen[ns++], sizeof(seen[0]), "%s", bn);
			}
			for (int k = 0; k < ns; ++k)
				snprintf(head + strlen(head), sizeof(head) - strlen(head), "%s%s", k ? ", " : " (sheets in its table: ", seen[k]);
			if (ns)
				snprintf(head + strlen(head), sizeof(head) - strlen(head), ")");
		}
	}

	// which collection member (Dominatrix_N) has this model list: CharacterRoot +0x14 def (AiDef -> +0x18) ->
	// CharacterDef +0x10 collection -> member list / use counts (0x66CA15)
	char variant[200] = "";
	uintptr_t match_member = 0;
	char match_name[64] = "";
	int member_ht = -2; // -2 no member with a head type, -3 the matching members disagree
	uintptr_t def = rdp(m + game::kCR_Def);
	if (def && derives_from(def, game::kClassAiDef))
		def = rdp(members_of(def) + game::kAiDef_CharDef);
	if (def && derives_from(def, game::kClassCharacterDef))
	{
		const uintptr_t coll = rdp(members_of(def) + game::kCD_OverrideCollection);
		const uintptr_t cm = members_of(coll);
		uintptr_t mem_list[32], counts[32];
		const int nm = cm ? tlist_read(rdp(cm + game::kCMC_Members), game::kEntityListTI, mem_list, 32) : 0;
		const int nc = cm ? tlist_read(rdp(cm + game::kCMC_UseCounts), game::kIntListTI, counts, 32) : 0;
		for (int i = 0; i < nm; ++i)
		{
			if (!native_is(mem_list[i], game::kNativeCharacter))
				continue;
			read_names(mem_list[i], mn);
			if (!names_match(vn, mn))
				continue;
			char nm_s[64] = "?";
			rd_cstr(rdp(mem_list[i] + game::kEntName), nm_s, sizeof(nm_s));
			int32_t ht = -1;
			if (derives_from(mem_list[i], game::kClassCharacterHeadModel))
				rd(members_of(mem_list[i]) + game::kCHM_HeadType, ht);
			if (ht >= 0)
				member_ht = member_ht == -2 ? ht : member_ht == ht ? ht : -3;
			const size_t used = strlen(variant);
			snprintf(variant + used, sizeof(variant) - used, "%s%s (member %d, head type %d, used %d)", used ? " or " : "", nm_s, i, ht,
				i < nc ? (int)(int32_t)counts[i] : -1);
			if (!match_member)
			{
				match_member = mem_list[i];
				snprintf(match_name, sizeof(match_name), "%s", nm_s);
			}
		}
		if (!variant[0])
			snprintf(variant, sizeof(variant), "no member of the collection (%d members) has this model list", nm);
	}
	else
		snprintf(variant, sizeof(variant), "collection not reachable");

	// Head classification (v0.1.4): by the head this character actually wears, never by textures. First the head
	// controller's model index (the head that is drawn; command_set_character_model_id 0x662728), then the matched
	// member's m_iheadmodeltype (measured: 23 Female_Black1 = GoGoBlack_Head on D5 / D7 / D10, 24 Female_White2 on
	// D4 / D8; in the user's log both always agree), then the head model's own name; with no head reachable at all,
	// the afro hair (only D5 / D7 / D10 wear it, measured) stands in for the dark head [inferred].
	int head_type = -1;
	const char *head_src = "";
	if (head_index >= 0)
		head_type = head_index, head_src = "the head controller";
	else if (member_ht >= 0)
		head_type = member_ht, head_src = "the member's head type";
	else if (names_have(hn, "Female_Black1") || names_have(vn, "GoGoBlack_Head"))
		head_type = game::kHeadTypeDark, head_src = "the head model's name";
	else if (names_have(hn, "Female_White2") || names_have(vn, "GoGoWhite1_Head"))
		head_type = game::kHeadTypeTan, head_src = "the head model's name";
	const bool head_known = head_type >= 0 || hn.n > 0;
	const bool dark_from_hair = !head_known && names_have(vn, "HairAfro");
	const bool dark = head_type == game::kHeadTypeDark || dark_from_hair;
	const bool tan = !dark && head_type == game::kHeadTypeTan;
	char cls[200] = "";
	if (dark_from_hair)
		snprintf(cls, sizeof(cls), " (DARK head inferred from the afro hair: no head reachable)");
	else if (dark || tan)
		snprintf(cls, sizeof(cls), " (%s: head type %d from %s)", dark ? "DARK head" : "tan head", head_type, head_src);
	if (member_ht == -3)
		snprintf(cls + strlen(cls), sizeof(cls) - strlen(cls), " (matching members disagree on the head type)");
	else if (member_ht >= 0 && head_index >= 0 && member_ht != head_index)
		snprintf(cls + strlen(cls), sizeof(cls) - strlen(cls), " (the member says head type %d)", member_ht);

	uint32_t f1cc = 0;
	rd(vis + game::kBM_Flag1CC, f1cc);
	DescInfo dv;
	read_desc(vis, dv);
	wlog(lvl::info, "SKIN #%d entity 0x%08X pos %s visual 0x%08X | variant: %s | head model index %d%s%s%s | flags +0x1CC=0x%X +0x1DC=0x%X | "
		"table %u entries | kit: %s", index, (unsigned)e, pos, (unsigned)vis, variant, head_index,
		head[0] ? ", head " : "", head, cls, f1cc, dv.len, tab.n, kit[0] ? kit : "(no names)");

	// v0.1.4: the textureSheetsDescription the engine stored (+0x1DC length, +0x1E0 text). A description cut by a
	// chunk boundary of the fragment (v0.1.2 / v0.1.3 D3 builds: Dominatrix_5) is shorter than the member's and than
	// the shipped data, and ends in the middle of a record (plus a few heap bytes).
	{
		DescInfo dm;
		if (match_member)
			read_desc(match_member, dm);
		const uint32_t shipped = expected_desc_len(match_name);
		char reason[200] = "";
		if (match_member && dv.len && dv.len < dm.len)
			snprintf(reason + strlen(reason), sizeof(reason) - strlen(reason), "%sshorter than the member's (%u < %u)", reason[0] ? "; " : "", dv.len, dm.len);
		if (shipped && dv.len && dv.len < shipped)
			snprintf(reason + strlen(reason), sizeof(reason) - strlen(reason), "%sshorter than the shipped %s (%u < %u)", reason[0] ? "; " : "", match_name, dv.len, shipped);
		else if (shipped && match_member && dm.len && dm.len < shipped)
			snprintf(reason + strlen(reason), sizeof(reason) - strlen(reason), "%sthe member's is shorter than the shipped %s (%u < %u)", reason[0] ? "; " : "", match_name, dm.len, shipped);
		if (dv.len && dv.checked && !dv.well)
			snprintf(reason + strlen(reason), sizeof(reason) - strlen(reason), "%snot well formed: %s", reason[0] ? "; " : "", dv.why);
		if (dv.len || (match_member && dm.len))
		{
			char mline[80] = "no matched member";
			if (match_member)
				snprintf(mline, sizeof(mline), "member %s: %u chars", match_name, dm.len);
			char sline[40] = "";
			if (shipped)
				snprintf(sline, sizeof(sline), "; shipped data: %u", shipped);
			char form[120];
			if (!dv.len)
				snprintf(form, sizeof(form), "none stored");
			else if (!dv.checked)
				snprintf(form, sizeof(form), "%u chars, text not checked (%s)", dv.len, dv.why);
			else
				snprintf(form, sizeof(form), "%u chars, version %d, %d records, %s", dv.len, dv.version, dv.records, dv.well ? "well formed" : "NOT well formed");
			wlog(reason[0] ? lvl::warn : lvl::info, "SKIN #%d   skin description (+0x1DC/+0x1E0): %s; %s%s%s%s", index, form, mline, sline,
				reason[0] ? " => TRUNCATED SKIN DESCRIPTION: " : "", reason);
		}
		if (reason[0])
			++st.truncated;
	}

	// every table entry whose mesh (or sheet) texture is FemaleSkinBody_White
	SheetTable mt;
	char mwhy[120];
	const bool member_table = match_member && read_table(match_member, mt, mwhy, sizeof(mwhy));
	int white = 0, white_bad = 0, unexpected = 0;
	for (uint32_t i = 0; i < tab.n; ++i)
	{
		const uint32_t key = table_key(tab, i);
		const uintptr_t sheet = table_val(tab, i);
		char mtex[160];
		const bool have_mesh = mesh_texture(vis, key, mtex, sizeof(mtex));
		SheetInfo si;
		read_sheet(sheet, si);
		const bool is_white = have_mesh ? ci_contains(mtex, "FemaleSkinBody_White") : si.is_white_tex;
		if (!is_white)
			continue;
		++white;
		if (!si.ok)
			++unexpected;
		else if (!si.is_black)
			++white_bad;
		char member_says[120] = "";
		if (member_table)
		{
			const int j = table_find(mt, key);
			SheetInfo ms;
			if (j >= 0)
				read_sheet(table_val(mt, j), ms);
			snprintf(member_says, sizeof(member_says), " | matched member's own table: %s", mt.n == 0 ? "empty" : j < 0 ? "no such key" : ms.name[0] ? ms.name : "(unnamed)");
		}
		wlog(lvl::info, "SKIN #%d   key 0x%08X (slot %u pivot %u lod %u mesh %u) mesh texture '%s' -> sheet 0x%08X '%s' id %llu, diffuse override '%s'%s%s%s | "
			"Black sheet of this texture: 0x%08X%s", index, key, key >> 24, (key >> 16) & 0xFF, (key >> 8) & 0xFF, key & 0xFF,
			have_mesh ? base_name(mtex) : "(not reachable)", (unsigned)sheet, si.name, (unsigned long long)si.id,
			si.diffuse_path[0] ? base_name(si.diffuse_path) : "none", !si.ok ? " | UNEXPECTED: " : si.is_black ? " [Black]" : " [NOT Black]",
			!si.ok ? si.why : "", member_says, (unsigned)si.black, si.black && si.black == sheet ? " (this one)" : "");
	}

	// what the render instances are drawn with (their own sheet copies, +0x10)
	// (a) by the sheet's texture: every instance whose sheet belongs to FemaleSkinBody_White; instances whose +0x10 is
	//     0 or not a listed TextureSheet are counted apart (0x4BEA65 gives an instance 0 when 0x49CEED finds no key)
	int ri_total = 0, ri_white = 0, ri_black = 0, ri_other = 0, ri_nosheet = 0;
	char ri_names[160] = "";
	uintptr_t ro = 0, items = 0;
	uint32_t icnt = 0;
	render_items(vis, ro, items, icnt);
	for (uint32_t i = 0; i < icnt; ++i)
	{
		const uintptr_t it = render_item(items, i);
		const uintptr_t s = it ? rdp(it + game::kRI_Sheet) : 0;
		++ri_total;
		SheetInfo si;
		read_sheet(s, si);
		if (!s || !si.ok)
		{
			++ri_nosheet;
			continue;
		}
		if (!si.is_white_tex)
			continue;
		++ri_white;
		if (si.is_black)
			++ri_black;
		else
		{
			++ri_other;
			if (!strstr(ri_names, si.name[0] ? si.name : "(unnamed)") && strlen(ri_names) < 100)
				snprintf(ri_names + strlen(ri_names), sizeof(ri_names) - strlen(ri_names), "%s'%s'", ri_names[0] ? ", " : "",
					si.name[0] ? si.name : "(unnamed)");
		}
	}
	// (b) by mesh, whatever sheet the instance holds and whether the table has the key: every mesh of every slot
	//     whose texture is FemaleSkinBody_White, its instance found like 0x4A2F81 (+0x0C == mesh record +0x14, else
	//     +0x10 & ~3)
	int sk_meshes = 0, sk_drawn = 0, sk_black = 0, sk_other = 0, sk_nosheet = 0, sk_notab = 0;
	uint32_t slots_raw = 0;
	const uintptr_t slot_arr = rdp(vis + game::kBM_Slots);
	const uint32_t nslots = slot_arr && rd(vis + game::kBM_SlotCount, slots_raw) ? (slots_raw & 0xFFFFFF) : 0;
	for (uint32_t slot = 0; slot < nslots && slot < 64; ++slot)
	{
		const uintptr_t mr = rdp(slot_arr + slot * 8);
		uint32_t parts_raw = 0;
		int32_t maxlod = -1;
		if (!mr || !rd(mr + game::kMR_Parts, parts_raw) || !rd(mr + game::kMR_MaxLod, maxlod))
			continue;
		const uintptr_t data = rdp(mr + game::kMR_Data);
		for (uint32_t pivot = 0; data && pivot < (parts_raw & 0xFFFFFF) && pivot < 64; ++pivot)
			for (int32_t lod = 0; lod <= maxlod && lod < 16; ++lod)
			{
				const uintptr_t lods = rdp(data + game::kMRD_Pivots + pivot * game::kMRD_PivotStride);
				uint32_t mcount_raw = 0;
				if (!lods || !rd(lods + lod * game::kLodStride + 4, mcount_raw))
					continue;
				for (uint32_t mesh = 0; mesh < (mcount_raw & 0xFFFFFF) && mesh < 256; ++mesh)
				{
					const uint32_t key = slot << 24 | pivot << 16 | (uint32_t)lod << 8 | mesh;
					char mtex[160];
					uintptr_t rid = 0;
					if (!mesh_texture(vis, key, mtex, sizeof(mtex), &rid) || !ci_contains(mtex, "FemaleSkinBody_White"))
						continue;
					++sk_meshes;
					const uintptr_t it = render_find(items, icnt, rid);
					if (!it)
						continue; // no instance (none built yet, or a LOD that is not built)
					++sk_drawn;
					const bool in_table = table_find(tab, key) >= 0;
					if (!in_table)
						++sk_notab;
					const uintptr_t s = rdp(it + game::kRI_Sheet);
					SheetInfo si;
					read_sheet(s, si);
					const char *verdict = !s ? " [NO SHEET]" : !si.ok ? " [UNKNOWN: " : si.is_black ? " [Black]" : " [NOT Black]";
					if (!s || !si.ok)
						++sk_nosheet;
					else if (si.is_black)
						++sk_black;
					else
						++sk_other;
					wlog(lvl::info, "SKIN #%d   drawn: key 0x%08X (slot %u pivot %u lod %u mesh %u) body-skin mesh -> render instance 0x%08X, sheet "
						"0x%08X '%s'%s%s%s%s", index, key, slot, pivot, (unsigned)lod, mesh, (unsigned)it, (unsigned)s, si.name, verdict,
						s && !si.ok ? si.why : "", s && !si.ok ? "]" : "", in_table ? "" : " (key NOT in the table)");
				}
			}
	}
	// a dark head is flagged when (a) or (b) shows a non-Black body sheet; "body sheet unknown" when a body-skin
	// instance has no / an unknown sheet, or, if no body-skin mesh could be matched to an instance, any instance has
	const bool body_other = white_bad || ri_other || sk_other;
	const bool body_unknown = sk_nosheet || (sk_drawn == 0 && ri_nosheet);
	wlog(lvl::info, "SKIN #%d   %d FemaleSkinBody_White table entries (%d not Black%s); render instances: %s%d, %d drawn with a "
		"FemaleSkinBody_White sheet (Black %d, other %d%s%s), %d with no/unknown sheet; body-skin meshes: %d, %d with a render instance "
		"(Black %d, other %d, no/unknown sheet %d, key not in the table %d)%s", index, white, white_bad, unexpected ? ", some UNEXPECTED" : "",
		ro ? "" : "none built yet, ", ri_total, ri_white, ri_black, ri_other, ri_names[0] ? ": " : "", ri_names, ri_nosheet,
		sk_meshes, sk_drawn, sk_black, sk_other, sk_nosheet, sk_notab,
		dark && body_other ? " => DARK HEAD WITH A NON-BLACK BODY" : dark && body_unknown ? " => DARK HEAD, BODY SHEET UNKNOWN" : "");

	if (unexpected)
	{
		++st.refused;
		wlog(lvl::warn, "SKIN #%d entity 0x%08X: REFUSED, unexpected layout: %d table entries do not point at a TextureSheet listed in its "
			"own texture (see the lines above); not counted below", index, (unsigned)e, unexpected);
		return;
	}
	++st.read;
	if (dark)
	{
		++st.dark;
		if (white_bad)
			++st.dark_bad_table;
		if (ri_other || sk_other)
			++st.dark_bad_drawn;
		if (body_unknown)
			++st.dark_unknown;
	}
	if (tan)
	{
		++st.tan;
		if (body_other)
			++st.tan_white;
	}
}

void skin_check()
{
	wlog(lvl::info, "SKIN CHECK (read only, nothing is changed): every active dominatrix (character type 0x21)");
	const uintptr_t clm = members_of(rdp(game::kCharacterLib));
	uintptr_t act[512];
	const int n = clm ? list_read(rdp(clm + game::kCL_ActiveList), act, 512) : 0;
	if (!clm)
	{
		snprintf(g_skin_msg, sizeof(g_skin_msg), "no level running (characterlib not found)");
		wlog(lvl::info, "SKIN CHECK: %s", g_skin_msg);
		return;
	}
	SkinStats st;
	for (int i = 0; i < n; ++i)
	{
		const uintptr_t e = act[i];
		const uintptr_t m = members_of(e);
		int32_t type = -1;
		if (!m || !derives_from(e, game::kClassCharacterRoot) || !rd(m + game::kCR_CharacterType, type) || type != game::kCharType_Dominatrice)
			continue;
		++st.doms;
		skin_one(st.doms, e, m, st);
	}
	snprintf(g_skin_msg, sizeof(g_skin_msg), "%d dominatrices (%d read, %d without a visual, %d refused: unexpected layout); %d with a dark head, of them %d with "
		"a non-Black body sheet in the table, %d drawn with one and %d drawn with no/unknown body sheet; tan head (type 24) with the white body: %d of %d; "
		"%d with a truncated skin description",
		st.doms, st.read, st.no_visual, st.refused, st.dark, st.dark_bad_table, st.dark_bad_drawn, st.dark_unknown, st.tan_white, st.tan, st.truncated);
	wlog(lvl::info, "SKIN CHECK summary: %s", g_skin_msg);
}

// =====================================================================================================
// v0.1.4 soft eyelash edges (Bordello box + its sub-box, every level). The restored lash UVs (lash_patch_v2.h) put
// the lashes on the painted part of the generic EyeBlow.bmp, but that sheet is drawn opaque with an alpha TEST
// (renderType 0, ALPHAREF 95, one-sided), so every lash pixel is either fully drawn or not at all: hard, heavy
// strips. Twilight Lady's sheet (the same painting at 512x512) is drawn blended: renderType 1, alphaThreshold 13,
// two-sided [measured, game data]. This writes her three values into the generic sheet object while it is in use.
// Found through the sheets the render instances of every active character's visual and head character are drawn
// with (+0x10); a sheet is changed only when every check passes and it holds EXACTLY the original values
// (renderType 0, alphaThreshold 95, twoSided 0, no render-type helper at +0xE0); a sheet with any other values is
// left alone and logged once. Game thread only ('present'), plain stores of three fields the engine reads per frame /
// per draw (read from code, see game.h); no engine function is called. Every sheet this session set soft (or found
// soft) is remembered (at most kLsMax); switching off checks each remembered sheet again with every check below and
// writes the original values back into it when it still holds exactly ours, whether or not a character draws with it
// at that moment (the shared sheet outlives a wave of enemies). A sheet that no longer qualifies (its level was
// unloaded, or something else changed it) is forgotten, never written. A level load creates fresh sheets anyway.
// =====================================================================================================
enum class LashSheet { other, orig, soft, odd };
long g_ls_patched = 0, g_ls_restored = 0, g_ls_refused = 0; // this session
int g_ls_soft_now = 0;                                       // soft lash sheets seen in the last scan
constexpr int kLsMax = 64;
static uintptr_t g_ls_refused_seen[kLsMax]; // 'odd' sheets already logged (pruned when they stop being odd)
int g_ls_refused_n = 0;
bool g_ls_refused_full_logged = false;
static uintptr_t g_ls_owned[kLsMax], g_ls_owned_tex[kLsMax]; // sheets holding our values, and their texture then
int g_ls_owned_n = 0;
bool g_ls_owned_full_logged = false;
ULONGLONG g_ls_next_scan = 0, g_ls_next_off = 0;
bool g_ls_maybe_active = false; // a sheet may hold our values: restore when switched off
int g_ls_off_restored = 0;     // sheets set back since the feature was last switched off
char g_ls_msg[240] = "off (with the Bordello box)";

static LashSheet lash_sheet_kind(uintptr_t sheet, const char *&why)
{
	why = "";
	uint32_t lo = 0, hi = 0;
	if (!sheet || !rd(sheet + game::kSheet_IdLo, lo) || !rd(sheet + game::kSheet_IdHi, hi) ||
		(((uint64_t)hi << 32) | lo) != game::kLashSheetId || !native_is(sheet, game::kNativeTextureSheet))
		return LashSheet::other;
	char path[160] = "";
	const uintptr_t tex = rdp(sheet + game::kSheet_Texture);
	if (!tex || !rd_cstr(rdp(tex + game::kRes_Path), path, sizeof(path)) ||
		!ci_contains(path, "characters/common/textures/head/female/EyeBlow.bmp"))
	{
		why = "its texture is not art/characters/common/textures/head/female/EyeBlow.bmp";
		return LashSheet::odd;
	}
	uintptr_t list[64];
	int n = 0;
	why = texture_sheets(tex, list, 64, n);
	if (why[0])
		return LashSheet::odd;
	bool listed = false;
	for (int i = 0; i < n; ++i)
		listed = listed || list[i] == sheet;
	if (!listed)
	{
		why = "it is not in its texture's sheet list";
		return LashSheet::odd;
	}
	if (!range_ok(sheet + game::kSheet_RenderType, game::kSheet_RtHelper + 4 - game::kSheet_RenderType, true))
	{
		why = "its fields are not writable";
		return LashSheet::odd;
	}
	int32_t rt = 0;
	uint32_t helper = 0;
	uint8_t aref = 0, two = 0;
	rd(sheet + game::kSheet_RenderType, rt);
	rd(sheet + game::kSheet_AlphaThreshold, aref);
	rd(sheet + game::kSheet_TwoSided, two);
	rd(sheet + game::kSheet_RtHelper, helper);
	if (helper != 0)
	{
		why = "its render-type helper (+0xE0) is set";
		return LashSheet::odd;
	}
	if (rt == game::kLashOrigRenderType && aref == game::kLashOrigAlphaRef && two == game::kLashOrigTwoSided)
		return LashSheet::orig;
	if (rt == game::kLashSoftRenderType && aref == game::kLashSoftAlphaRef && two == game::kLashSoftTwoSided)
		return LashSheet::soft;
	why = "renderType / alphaThreshold / twoSided are not the original 0 / 95 / 0";
	return LashSheet::odd;
}

// Every distinct sheet with the lash uniqueID that the render instances of the active characters' visuals and head
// characters are drawn with (the full checks follow in lash_sheet_kind).
static int lash_collect_sheets(uintptr_t clm, uintptr_t *out, int max_out)
{
	static uintptr_t act[512];
	const int na = clm ? list_read(rdp(clm + game::kCL_ActiveList), act, 512) : 0;
	int n = 0;
	for (int i = 0; i < na; ++i)
	{
		const uintptr_t m = members_of(act[i]);
		const uintptr_t vis = m ? rdp(m + game::kCR_Visual) : 0;
		if (!vis || !native_is(vis, game::kNativeCharacter))
			continue;
		const uintptr_t vm = members_of(vis);
		const uintptr_t hcm = members_of(vm ? rdp(vm + game::kCV_HeadCtrl) : 0);
		const uintptr_t head = hcm ? rdp(hcm + game::kHC_HeadCharacter) : 0;
		const uintptr_t models[2] = { vis, native_is(head, game::kNativeCharacter) ? head : 0 };
		for (uintptr_t c : models)
		{
			uintptr_t ro = 0, items = 0;
			uint32_t cnt = 0;
			if (!c || !render_items(c, ro, items, cnt))
				continue;
			for (uint32_t k = 0; k < cnt; ++k)
			{
				const uintptr_t it = render_item(items, k);
				const uintptr_t sh = it ? rdp(it + game::kRI_Sheet) : 0;
				uint32_t lo = 0, hi = 0; // only sheets with the lash uniqueID are kept (a level draws hundreds of others)
				if (!sh || !rd(sh + game::kSheet_IdLo, lo) || !rd(sh + game::kSheet_IdHi, hi) || (((uint64_t)hi << 32) | lo) != game::kLashSheetId)
					continue;
				bool dup = false;
				for (int j = 0; j < n && !dup; ++j)
					dup = out[j] == sh;
				if (!dup && n < max_out)
					out[n++] = sh;
			}
		}
	}
	return n;
}

static bool ls_owned_has(uintptr_t sh)
{
	for (int i = 0; i < g_ls_owned_n; ++i)
		if (g_ls_owned[i] == sh)
			return true;
	return false;
}
// remember a sheet that holds (or is about to hold) our values; false when the list is full
static bool ls_own(uintptr_t sh)
{
	if (ls_owned_has(sh))
		return true;
	if (g_ls_owned_n >= kLsMax)
	{
		if (!g_ls_owned_full_logged)
			wlog(lvl::warn, "Lashes: soft edges: %d lash sheets already hold the soft values; further sheets are left as they are.", kLsMax);
		g_ls_owned_full_logged = true;
		return false;
	}
	g_ls_owned_tex[g_ls_owned_n] = rdp(sh + game::kSheet_Texture);
	g_ls_owned[g_ls_owned_n++] = sh;
	return true;
}

static void ls_restore_one(uintptr_t sh)
{
	wr<int32_t>(sh + game::kSheet_RenderType, game::kLashOrigRenderType); // first: back to the opaque list
	wr<uint8_t>(sh + game::kSheet_AlphaThreshold, game::kLashOrigAlphaRef);
	wr<uint8_t>(sh + game::kSheet_TwoSided, game::kLashOrigTwoSided);
	++g_ls_restored;
	wlog(lvl::info, "Lashes: soft edges OFF for eyelash sheet 0x%08X: renderType 0, alphaThreshold 95, twoSided 0 again.", (unsigned)sh);
}

// Check every remembered sheet again. restore = true: a sheet that still holds exactly our values (and the same
// texture) is set back; in both modes a sheet that no longer qualifies is forgotten (never written). Returns the
// number of sheets set back.
static int ls_owned_pass(bool restore)
{
	int changed = 0, w = 0;
	for (int i = 0; i < g_ls_owned_n; ++i)
	{
		const uintptr_t sh = g_ls_owned[i];
		const char *why = "";
		const LashSheet k = lash_sheet_kind(sh, why);
		const bool ours = k == LashSheet::soft && rdp(sh + game::kSheet_Texture) == g_ls_owned_tex[i];
		if (ours && restore)
		{
			ls_restore_one(sh);
			++changed;
			continue; // set back: forgotten
		}
		if (!ours)
			continue; // no longer a soft lash sheet (unloaded level, or changed by something else): forgotten
		g_ls_owned_tex[w] = g_ls_owned_tex[i];
		g_ls_owned[w++] = sh;
	}
	g_ls_owned_n = w;
	if (w < kLsMax)
		g_ls_owned_full_logged = false;
	return changed;
}

// forget refused sheets that are no longer 'odd' (unloaded level, or their values were fixed), so that the list
// follows the sheets that exist now
static void ls_refused_prune()
{
	int w = 0;
	for (int i = 0; i < g_ls_refused_n; ++i)
	{
		const char *why = "";
		if (lash_sheet_kind(g_ls_refused_seen[i], why) == LashSheet::odd)
			g_ls_refused_seen[w++] = g_ls_refused_seen[i];
	}
	g_ls_refused_n = w;
	if (w < kLsMax)
		g_ls_refused_full_logged = false;
}

// soft = true: original -> Twilight Lady's values; false: ours -> original. Returns the number of sheets changed.
static int lash_soft_scan(uintptr_t clm, bool soft)
{
	static uintptr_t sheets[64];
	const int n = lash_collect_sheets(clm, sheets, 64);
	int changed = 0, soft_now = 0;
	ls_refused_prune();
	for (int i = 0; i < n; ++i)
	{
		const char *why = "";
		const LashSheet k = lash_sheet_kind(sheets[i], why);
		const uintptr_t sh = sheets[i];
		if (k == LashSheet::odd)
		{
			bool seen = false;
			for (int j = 0; j < g_ls_refused_n && !seen; ++j)
				seen = g_ls_refused_seen[j] == sh;
			if (seen)
				continue;
			if (g_ls_refused_n < kLsMax)
			{
				g_ls_refused_seen[g_ls_refused_n++] = sh;
				++g_ls_refused;
				wlog(lvl::warn, "Lashes: soft edges: eyelash sheet 0x%08X left alone: %s.", (unsigned)sh, why);
			}
			else if (!g_ls_refused_full_logged) // never one line per scan: one note, then silence until the list shrinks
			{
				g_ls_refused_full_logged = true;
				++g_ls_refused;
				wlog(lvl::warn, "Lashes: soft edges: more than %d eyelash sheets left alone; further ones are not logged.", kLsMax);
			}
			continue;
		}
		if (soft && k == LashSheet::orig)
		{
			if (!ls_own(sh))
				continue; // could not be set back later: not changed
			wr<uint8_t>(sh + game::kSheet_AlphaThreshold, game::kLashSoftAlphaRef);
			wr<uint8_t>(sh + game::kSheet_TwoSided, game::kLashSoftTwoSided);
			wr<int32_t>(sh + game::kSheet_RenderType, game::kLashSoftRenderType); // last: the list builder reads it per frame
			++changed, ++soft_now, ++g_ls_patched;
			g_ls_maybe_active = true;
			wlog(lvl::info, "Lashes: soft edges ON for eyelash sheet 0x%08X (EyeBlow.bmp): renderType 0 -> 1, alphaThreshold 95 -> 13, "
				"twoSided 0 -> 1 (Twilight Lady's values).", (unsigned)sh);
		}
		else if (!soft && k == LashSheet::soft)
		{
			ls_restore_one(sh);
			++changed;
		}
		else if (k == LashSheet::soft)
		{
			++soft_now;
			ls_own(sh); // e.g. set soft before the add-on was reloaded: set back with the others when switched off
			g_ls_maybe_active = true;
		}
	}
	g_ls_soft_now = soft ? soft_now : 0;
	return changed;
}

// 'present': once a second while wanted. Switched off: at once, then once a second while a remembered sheet may
// still hold our values: the sheets in use, then every remembered sheet (in use or not), checked again.
void lash_soft_step(uintptr_t clm, bool want)
{
	const ULONGLONG now = GetTickCount64();
	if (want)
	{
		g_ls_off_restored = 0;
		g_ls_next_off = 0; // switched off later: the first restore pass runs at once
		if (now < g_ls_next_scan)
			return;
		g_ls_next_scan = now + 1000;
		ls_owned_pass(false); // forget remembered sheets that no longer qualify (keeps the list to the live ones)
		lash_soft_scan(clm, true);
		snprintf(g_ls_msg, sizeof(g_ls_msg), "on: %d lash sheet(s) in use drawn soft now; %ld changed this session%s", g_ls_soft_now, g_ls_patched,
			g_ls_refused ? ", some left alone (see log)" : "");
		return;
	}
	g_ls_next_scan = 0; // switched on later: the first scan runs at once
	if (!g_ls_maybe_active)
	{
		if (!strstr(g_ls_msg, "off"))
			snprintf(g_ls_msg, sizeof(g_ls_msg), "off");
		return;
	}
	if (now < g_ls_next_off)
		return;
	g_ls_next_off = now + 1000;
	g_ls_off_restored += lash_soft_scan(clm, false);
	g_ls_off_restored += ls_owned_pass(true);
	if (g_ls_owned_n == 0)
	{
		g_ls_maybe_active = false;
		snprintf(g_ls_msg, sizeof(g_ls_msg), "off: %d lash sheet(s) set back to the original values", g_ls_off_restored);
	}
	else
		snprintf(g_ls_msg, sizeof(g_ls_msg), "off: %d lash sheet(s) set back so far; %d still to check (once a second)", g_ls_off_restored, g_ls_owned_n);
}
