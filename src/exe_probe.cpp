// exe_probe.cpp - Watchmen Menu: a read-only look at an exe the build check (core.cpp check_build) does not recognise, so its
// run-time image can be compared with KapowMultiDEDRM.exe from watchmen_menu.log alone.
//
// When it runs: only when check_build() failed in AddonInit. AddonInit then registers exe_probe_present for 'present' and nothing
// else (no hook, no patch, no settings, no game step). At once (inside AddonInit), at the first presented frame and again 300 frames
// later the probe writes, each line starting "PROBE load:", "PROBE first frame:" or "PROBE frame 301:":
//   * the fields the build check compares, expected and found: load address, TimeDateStamp, SizeOfImage, AddressOfEntryPoint, and
//     the two vtable slots it reads;
//   * the PE header of the running exe (from its mapped image) and its section table: name, VA, virtual size, raw size,
//     characteristics, plus the memory state and protection of the section's first page now;
//   * the CRC32 of the code range the reference .text occupies (the value check_build's caller compares with kTextCrc32), and of
//     the running exe's own first section when its size differs;
//   * every core signature (game.h kSignatures) and every feature signature, pass or FAIL, with the 16 bytes found on a FAIL;
//   * the loaded modules with base address and size.
// Every read goes through range_ok (VirtualQuery first); nothing here writes memory outside the add-on or calls game code.
#include "exe_probe.h"
#include <tlhelp32.h>

static volatile LONG g_probe_frames = 0;
static bool g_probe_armed = false;
namespace { void run(const char *tag); }

void exe_probe_arm()
{
	InterlockedExchange(&g_probe_frames, 0);
	reshade::register_event<reshade::addon_event::present>(&exe_probe_present);
	g_probe_armed = true;
	wlog(lvl::info, "Exe probe: armed. Now, at the first presented frame and %ld frames later it writes PROBE lines (read only) to this log.",
		exe_probe::kSecondFrame - exe_probe::kFirstFrame);
	run("load"); // AddonInit runs inside the game's CreateDevice, so the exe's own code is running: a run that never presents still has these
}

void exe_probe_disarm()
{
	if (!g_probe_armed)
		return;
	reshade::unregister_event<reshade::addon_event::present>(&exe_probe_present);
	g_probe_armed = false;
}

namespace {

struct SigGroup { const char *group; const game::Signature *sig; int n; };
#define WM_ONE(s) &game::s, 1
#define WM_ARR(a) game::a, (int)(sizeof(game::a) / sizeof(game::a[0]))
// the feature signatures, grouped as check_features and the *_feature_check functions use them
const SigGroup kFeatureSigs[] = {
	{ "eyelashes", WM_ONE(kSigVbReadStream) },
	{ "passive enemies", WM_ONE(kSigSetAggressive) }, { "passive enemies", WM_ONE(kSigSetAIState) }, { "passive enemies", WM_ONE(kSigEvalRead) },
	{ "Dominatrix_3 loader", WM_ONE(kSigFileBufferCtor) }, { "Dominatrix_3 loader", WM_ONE(kSigArchiveLookup) },
	{ "rage / charge", WM_ONE(kSigAddRage) }, { "rage / charge", WM_ONE(kSigAddElec) },
	{ "rage / charge", WM_ONE(kSigCostGrenade1) }, { "rage / charge", WM_ONE(kSigCostGrenade2) },
	{ "rage / charge", WM_ONE(kSigCostArmour1) }, { "rage / charge", WM_ONE(kSigCostArmour2) },
	{ "physics indicator", WM_ONE(kSigPhysAccumulate) },
	{ "combat", WM_ONE(kSigDecreaseHealth) },
	{ "session stats", WM_ONE(kSigDhExit) },
	{ "checkpoint select", WM_ONE(kSigLoadScene) },
	{ "quick jump", WM_ONE(kSigRestoreCp) },
	{ "teleport", WM_ONE(kSigGetWorldOrient) }, { "teleport", WM_ONE(kSigCrTeleport) },
	{ "unlock abilities", WM_ONE(kSigAbilityUnlocked) },
	{ "teleport camera", WM_ONE(kSigPcTeleport) },
	{ "profile", WM_ARR(kSigProfile) },
	{ "never attack", WM_ONE(kSigReqAttack) }, { "never attack", WM_ONE(kSigMayAttack) },
	{ "never attack", WM_ONE(kSigDelayedCounter) }, { "never attack", WM_ONE(kSigExecuteAttack) },
	{ "knockback", WM_ONE(kSigGiveDamage) },
	{ "variant shuffle", WM_ONE(kSigGetModel) },
	{ "outfit log", WM_ONE(kSigOutfitCall) },
	{ "camera", WM_ARR(kSigCam) },
	{ "world overlays", WM_ARR(kSigOvWorld) },
	{ "statistics", WM_ARR(kSigOvStats) },
	{ "engine log", WM_ONE(kSigLogStub) },
	{ "ragdoll patches", WM_ONE(kSigDeadRest) }, { "ragdoll patches", WM_ONE(kSigDeadLod) }, { "ragdoll patches", WM_ONE(kSigDeadUber) },
	{ "area patch", WM_ONE(kSigCharDeactivate) },
	{ "sweep guard", WM_ONE(kSigSweepTarget) },
	{ "ai react gate", WM_ONE(kSigEnemyReact) },
	{ "stats sinks", WM_ONE(kSigLogFinisher) }, { "stats sinks", WM_ONE(kSigLogCombo) }, { "stats sinks", WM_ONE(kSigAchThrown) },
	{ "kill sequence", WM_ONE(kSigStructNew) }, { "kill sequence", WM_ONE(kSigStructDestroy) },
	{ "sound toggles", WM_ARR(kSigSound) },
	{ "game keyboard", WM_ARR(kSigKeyboard) },
	{ "mouse sensitivity", WM_ARR(kSigMouseSens) },
};
#undef WM_ONE
#undef WM_ARR

const char *same(bool eq) { return eq ? "same" : "DIFFERS"; }

void field(const char *tag, const char *what, uint32_t want, bool have_ok, uint32_t have)
{
	if (have_ok)
		wlog(lvl::info, "PROBE %s: gate %s: expected 0x%08X, found 0x%08X (%s)", tag, what, want, have, same(want == have));
	else
		wlog(lvl::info, "PROBE %s: gate %s: expected 0x%08X, found: unreadable", tag, what, want);
}

// one signature: 1 pass, 0 fail
int sig_line(const char *tag, const char *kind, const char *group, int idx, int total, const game::Signature &s)
{
	if (!range_ok(s.va, 16, false))
	{
		wlog(lvl::info, "PROBE %s: %s signature %d/%d 0x%08X %s (%s): FAIL, unreadable", tag, kind, idx, total, (unsigned)s.va, s.what, group);
		return 0;
	}
	if (!memcmp(reinterpret_cast<const void *>(s.va), s.bytes, 16))
	{
		wlog(lvl::info, "PROBE %s: %s signature %d/%d 0x%08X %s (%s): pass", tag, kind, idx, total, (unsigned)s.va, s.what, group);
		return 1;
	}
	char have[64];
	hex_bytes(reinterpret_cast<const uint8_t *>(s.va), 16, have, sizeof(have));
	wlog(lvl::info, "PROBE %s: %s signature %d/%d 0x%08X %s (%s): FAIL, found %s", tag, kind, idx, total, (unsigned)s.va, s.what, group, have);
	return 0;
}

const char *state_name(DWORD st) { return st == MEM_COMMIT ? "commit" : st == MEM_RESERVE ? "reserve" : st == MEM_FREE ? "free" : "?"; }

// CRC32 of [va, va + n) when readable
bool crc_of(uintptr_t va, size_t n, uint32_t &out)
{
	if (!n || !range_ok(va, n, false))
		return false;
	out = crc32_bytes(0, reinterpret_cast<const uint8_t *>(va), n);
	return true;
}

void run(const char *tag)
{
	wchar_t exe[MAX_PATH] = L"";
	char exe8[MAX_PATH * 3] = "";
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	WideCharToMultiByte(CP_UTF8, 0, exe, -1, exe8, sizeof(exe8), nullptr, nullptr);
	wlog(lvl::info, "PROBE %s: begin (watchmen_menu " WM_VERSION ", read only; the build check said: %s). Exe: %s", tag, g_build_msg, exe8);

	// the fields check_build compares
	const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
	field(tag, "load address", (uint32_t)game::kImageBase, true, (uint32_t)base);
	uint32_t e_lfanew = 0, sig = 0, stamp = 0, size_of_image = 0, entry = 0, image_base_field = 0;
	uint16_t machine = 0, nsec = 0, opt_size = 0, dllchar = 0;
	const bool hdr = rd(base + 0x3C, e_lfanew) && e_lfanew < 0x1000 && rd(base + e_lfanew, sig) && sig == 0x00004550;
	const uintptr_t fh = base + e_lfanew + 4, oh = base + e_lfanew + 0x18;
	const bool f_stamp = hdr && rd(fh + 4, stamp), f_size = hdr && rd(oh + 0x38, size_of_image), f_entry = hdr && rd(oh + 0x10, entry);
	field(tag, "TimeDateStamp", game::kTimeDateStamp, f_stamp, stamp);
	field(tag, "SizeOfImage", game::kSizeOfImage, f_size, size_of_image);
	field(tag, "AddressOfEntryPoint", game::kEntryPointRva, f_entry, entry);
	uint32_t slot1 = 0, slot2 = 0;
	const bool f_slot1 = rd(game::kSceneUpdateSlot, slot1), f_slot2 = rd(game::kFragmentReadHeaderSlot, slot2); // read before passing the values
	field(tag, "vtable slot 0x009FD310 (SceneNode::Update)", (uint32_t)game::kSceneUpdate, f_slot1, slot1);
	field(tag, "vtable slot 0x00A35F44 (Fragment::ReadHeader)", (uint32_t)game::kFragmentReadHeader, f_slot2, slot2);

	// PE header and section table of the running image
	if (!hdr || !rd(fh + 0, machine) || !rd(fh + 2, nsec) || !rd(fh + 0x10, opt_size) || !rd(oh + 0x1C, image_base_field) || !rd(oh + 0x46, dllchar))
		wlog(lvl::info, "PROBE %s: PE header: unreadable at 0x%08X (e_lfanew 0x%X)", tag, (unsigned)base, e_lfanew);
	else
	{
		wlog(lvl::info, "PROBE %s: PE header: machine 0x%04X, %u sections, entry point RVA 0x%08X (VA 0x%08X), SizeOfImage 0x%08X, "
			"ImageBase field 0x%08X, DllCharacteristics 0x%04X", tag, machine, nsec, entry, (unsigned)(base + entry), size_of_image,
			image_base_field, dllchar);
		const uintptr_t st = oh + opt_size;
		for (unsigned i = 0; i < nsec && i < 96; ++i)
		{
			const uintptr_t s = st + 40 * i;
			char name[9] = "";
			uint32_t vs = 0, va = 0, raw = 0, ch = 0;
			if (!range_ok(s, 40, false) || !rd(s + 8, vs) || !rd(s + 12, va) || !rd(s + 16, raw) || !rd(s + 36, ch))
			{
				wlog(lvl::info, "PROBE %s: section %u/%u: unreadable", tag, i + 1, nsec);
				continue;
			}
			memcpy(name, reinterpret_cast<const void *>(s), 8);
			for (char &c : name)
				if (c && (c < 0x20 || c > 0x7E))
					c = '?';
			MEMORY_BASIC_INFORMATION mbi = {};
			const bool q = VirtualQuery(reinterpret_cast<void *>(base + va), &mbi, sizeof(mbi)) == sizeof(mbi);
			wlog(lvl::info, "PROBE %s: section %u/%u '%s' VA 0x%08X virtual size 0x%08X raw size 0x%08X characteristics 0x%08X; "
				"first page now: %s, protect 0x%02lX", tag, i + 1, nsec, name, va, vs, raw, ch, q ? state_name(mbi.State) : "?",
				q ? (unsigned long)mbi.Protect : 0ul);
			if (i == 0 && vs != game::kTextSize)
			{
				uint32_t c = 0;
				if (crc_of(base + va, vs, c))
					wlog(lvl::info, "PROBE %s: CRC32 of section 1 '%s' over its own virtual size 0x%08X: 0x%08X", tag, name, vs, c);
				else
					wlog(lvl::info, "PROBE %s: CRC32 of section 1 '%s' over its own virtual size: unreadable", tag, name);
			}
		}
	}

	// the reference .text range
	uint32_t crc = 0;
	if (crc_of(base + game::kTextRva, game::kTextSize, crc))
		wlog(lvl::info, "PROBE %s: .text CRC32 over 0x%08X + 0x%08X: 0x%08X (reference 0x%08X: %s)", tag, (unsigned)(base + game::kTextRva),
			game::kTextSize, crc, game::kTextCrc32, same(crc == game::kTextCrc32));
	else
		wlog(lvl::info, "PROBE %s: .text CRC32 over 0x%08X + 0x%08X: unreadable", tag, (unsigned)(base + game::kTextRva), game::kTextSize);

	// signatures
	const int ncore = (int)(sizeof(game::kSignatures) / sizeof(game::kSignatures[0]));
	int core_ok = 0;
	for (int i = 0; i < ncore; ++i)
		core_ok += sig_line(tag, "core", "build check", i + 1, ncore, game::kSignatures[i]);
	int nfeat = 0, feat_ok = 0;
	for (const SigGroup &g : kFeatureSigs)
		nfeat += g.n;
	int k = 0;
	for (const SigGroup &g : kFeatureSigs)
		for (int i = 0; i < g.n; ++i)
			feat_ok += sig_line(tag, "feature", g.group, ++k, nfeat, g.sig[i]);
	wlog(lvl::info, "PROBE %s: signatures: core %d of %d pass, feature %d of %d pass", tag, core_ok, ncore, feat_ok, nfeat);

	// loaded modules
	HANDLE snap = INVALID_HANDLE_VALUE;
	for (int tries = 0; tries < 5 && snap == INVALID_HANDLE_VALUE; ++tries)
	{
		snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
		if (snap == INVALID_HANDLE_VALUE && GetLastError() != ERROR_BAD_LENGTH)
			break;
	}
	if (snap == INVALID_HANDLE_VALUE)
		wlog(lvl::info, "PROBE %s: modules: no snapshot (error %lu)", tag, GetLastError());
	else
	{
		MODULEENTRY32W me;
		me.dwSize = sizeof(me);
		int n = 0;
		for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
		{
			char name8[MAX_MODULE_NAME32 * 3 + 3] = "", path8[MAX_PATH * 3] = "";
			WideCharToMultiByte(CP_UTF8, 0, me.szModule, -1, name8, sizeof(name8), nullptr, nullptr);
			WideCharToMultiByte(CP_UTF8, 0, me.szExePath, -1, path8, sizeof(path8), nullptr, nullptr);
			wlog(lvl::info, "PROBE %s: module 0x%08X size 0x%08X %s (%s)", tag, (unsigned)reinterpret_cast<uintptr_t>(me.modBaseAddr),
				(unsigned)me.modBaseSize, name8, path8);
			++n;
		}
		CloseHandle(snap);
		wlog(lvl::info, "PROBE %s: modules: %d", tag, n);
	}
	wlog(lvl::info, "PROBE %s: end", tag);
}

} // namespace

void exe_probe_present(reshade::api::command_queue *, reshade::api::swapchain *, const reshade::api::rect *, const reshade::api::rect *, uint32_t,
	const reshade::api::rect *)
{
	if (InterlockedCompareExchange(&g_probe_frames, 0, 0) >= exe_probe::kSecondFrame)
		return;
	const long n = InterlockedIncrement(&g_probe_frames);
	if (n == exe_probe::kFirstFrame)
		run("first frame");
	else if (n == exe_probe::kSecondFrame)
		run("frame 301");
}
