// core_test.cpp - unit tests of the pure core headers added in 0.2.0-preview7 (runs under Wine, before host.exe):
//   src/rcache.h  the region cache policy (review finding MIN-1): hit, miss, writable flag, least-recently-used eviction, capacity 64
//   src/fbits.h   IEEE float 'a < b' on bit patterns (review finding MIN-5) against the SSE compare: signed zeros, denormals,
//                 infinities, NaNs and 10^6 random pairs
//   src/script_list.h (0.2.0-preview7, review finding MIN-8) the one script-list reader on a fake memory map: slots per element
//                 (0 / 1 / 16 / 17), the count word's low 24 bits, the three bounds (cut at 1024, none, fail above max), index checks,
//                 an unreadable element array, the writable check, multi-slot elements, the order of the reads
// Built with -msse2 -mfpmath=sse so that the reference compare is the SSE 'comiss / ucomiss' (IEEE, no x87 extended precision).
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../src/rcache.h"
#include "../src/fbits.h"
#include "../src/script_list.h"
#include "../src/game.h"
#include <vector>

static int g_fail = 0, g_ok = 0;
#define CHECK(cond, ...) do { if (cond) { printf("  ok   : "); ++g_ok; } else { printf("  FAIL : "); ++g_fail; } printf(__VA_ARGS__); printf("\n"); } while (0)

static float f_of(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static bool sse_less(uint32_t a, uint32_t b) { volatile float x = f_of(a), y = f_of(b); return x < y; }

// xorshift32: reproducible pseudo-random bits
static uint32_t g_rs = 0x9E3779B9u;
static uint32_t rnd() { g_rs ^= g_rs << 13; g_rs ^= g_rs >> 17; g_rs ^= g_rs << 5; return g_rs; }

static void test_rcache()
{
	printf("== rcache.h (MIN-1): 64 entries, least-recently-used replacement\n");
	rc::Cache c;
	CHECK(c.n == 0 && rc::kCap == 64 && sizeof(rc::Region) == 12, "a new cache is empty; capacity 64; 12 bytes per entry (%u bytes in all)", (unsigned)sizeof(rc::Cache));
	CHECK(!rc::lookup(c, 0x10000, 4, false), "miss on an empty cache");
	rc::insert(c, 0x10000, 0x20000, false);
	CHECK(rc::lookup(c, 0x10000, 4, false) && rc::lookup(c, 0x1FFFC, 4, false) && !rc::lookup(c, 0x1FFFD, 4, false) && !rc::lookup(c, 0xFFFC, 8, false),
		"hit inside [base, end); a range that crosses the end or starts before the base is a miss");
	CHECK(!rc::lookup(c, 0x10000, 4, true), "a read-only region never answers a write request");
	rc::insert(c, 0x30000, 0x40000, true);
	CHECK(rc::lookup(c, 0x30010, 16, true) && rc::lookup(c, 0x30010, 16, false), "a writable region answers both");
	rc::insert(c, 0x10000, 0x20000, true);
	CHECK(c.n == 2 && rc::lookup(c, 0x10000, 4, true), "inserting the same region again updates it in place (now writable), no second entry");
	CHECK(!rc::lookup(c, 0x1FFF0, 0x20, false), "a range spanning two cached regions is a miss (range_query then asks per piece)");
	CHECK(!rc::lookup(c, 0xFFFFFFF0u, 0x20, false), "an address range that wraps around is a miss");

	// capacity and eviction order
	rc::clear(c);
	for (int i = 0; i < 64; ++i)
		rc::insert(c, 0x100000u + 0x10000u * i, 0x100000u + 0x10000u * i + 0x1000u, false);
	bool all = c.n == 64;
	for (int i = 0; i < 64; ++i)
		all &= rc::lookup(c, 0x100000u + 0x10000u * i, 4, false);
	CHECK(all, "64 regions: all 64 cached (the 16-entry cache before kept only 16)");
	// touch every region except 5 and 9 again: they become the two least recently used
	for (int i = 0; i < 64; ++i)
		if (i != 5 && i != 9)
			rc::lookup(c, 0x100000u + 0x10000u * i, 4, false);
	rc::lookup(c, 0x100000u + 0x10000u * 9, 4, false); // 9 used after 5: 5 is the oldest
	rc::insert(c, 0x900000, 0x901000, false);
	CHECK(c.n == 64 && rc::lookup(c, 0x900010, 4, false) && !rc::lookup(c, 0x100000u + 0x10000u * 5, 4, false) &&
		rc::lookup(c, 0x100000u + 0x10000u * 9, 4, false), "the 65th region replaces the least recently used one (5), not 9 or any other");
	rc::insert(c, 0xA00000, 0xA01000, false);
	bool others = true;
	for (int i = 0; i < 64; ++i)
		if (i != 5)
			others &= rc::lookup(c, 0x100000u + 0x10000u * i, 4, false) == (i != 0);
	CHECK(others && rc::lookup(c, 0xA00000, 4, false), "the 66th replaces the next least recently used (0, the first one touched again); the other 62 stay");
	// a hook-local cache is reset with 'c.n = 0' (as the hooks do): it is empty again
	c.n = 0;
	CHECK(!rc::lookup(c, 0x900010, 4, false), "'c.n = 0' empties a cache (the hooks' reset)");
	// a cyclic access pattern of 40 regions (the many-regions frame): after the first round, every access hits
	rc::clear(c);
	int misses = 0;
	for (int round = 0; round < 5; ++round)
		for (int i = 0; i < 40; ++i)
		{
			const uintptr_t a = 0x2000000u + 0x10000u * i;
			if (!rc::lookup(c, a + 8, 4, false))
			{
				++misses;
				rc::insert(c, a, a + 0x10000, false);
			}
		}
	CHECK(misses == 40, "40 regions read 5 times each: 40 misses (one per region), 160 hits");
	misses = 0;
	rc::clear(c);
	for (int round = 0; round < 3; ++round)
		for (int i = 0; i < 70; ++i)
		{
			const uintptr_t a = 0x3000000u + 0x10000u * i;
			if (!rc::lookup(c, a, 4, false))
			{
				++misses;
				rc::insert(c, a, a + 0x10000, false);
			}
		}
	CHECK(misses == 210, "70 regions in a cycle (more than the capacity): every access misses (%d), as LRU must; nothing breaks", misses);
}

static void test_fbits()
{
	printf("== fbits.h (MIN-5): f32_less_bits(a, b) == IEEE (a < b)\n");
	const uint32_t special[] = {
		0x00000000u, 0x80000000u,             // +0, -0
		0x00000001u, 0x80000001u,             // smallest denormals
		0x007FFFFFu, 0x807FFFFFu,             // largest denormals
		0x00800000u, 0x80800000u,             // smallest normals
		0x3F800000u, 0xBF800000u,             // 1, -1
		0x3FB33333u, 0x41200000u, 0x3F7FFFFFu, // 1.4, 10, 0.99999994
		0x7F7FFFFFu, 0xFF7FFFFFu,             // max finite
		0x7F800000u, 0xFF800000u,             // +inf, -inf
		0x7FC00000u, 0xFFC00000u,             // quiet NaNs
		0x7F800001u, 0xFF800001u, 0x7FBFFFFFu, // signalling NaNs
		0x7FFFFFFFu, 0xFFFFFFFFu,
	};
	const int ns = (int)(sizeof(special) / sizeof(special[0]));
	int bad = 0;
	for (int i = 0; i < ns; ++i)
		for (int j = 0; j < ns; ++j)
			if (f32_less_bits(special[i], special[j]) != sse_less(special[i], special[j]))
			{
				if (bad < 8)
					printf("  mismatch: %08X < %08X: bits %d, sse %d\n", special[i], special[j], (int)f32_less_bits(special[i], special[j]),
						(int)sse_less(special[i], special[j]));
				++bad;
			}
	CHECK(bad == 0, "%d x %d special pairs (+-0, +-denormals, +-normals, +-inf, quiet / signalling NaNs): same answer as the SSE compare", ns, ns);
	CHECK(!f32_less_bits(0x80000000u, 0x00000000u) && !f32_less_bits(0x00000000u, 0x80000000u), "-0 < +0 and +0 < -0 are both false");
	CHECK(!f32_less_bits(0x7FC00000u, 0x3F800000u) && !f32_less_bits(0x3F800000u, 0x7FC00000u) && !f32_less_bits(0x7FC00000u, 0x7FC00000u),
		"anything with a NaN is false");
	CHECK(f32_less_bits(kF32Zero, 0x3FB33333u) && f32_less_bits(0x3FB33333u, kF32Ten) && !f32_less_bits(kF32Zero, kF32Zero) && !f32_less_bits(kF32Ten, kF32Ten),
		"the meter rule 0 < max < 10 with the constants (1.4 inside; 0 and 10 outside)");
	bad = 0;
	long n = 0;
	for (int k = 0; k < 1000000; ++k, ++n)
	{
		uint32_t a = rnd(), b = rnd();
		if (k % 4 == 1)
			b = a ^ (rnd() & 0xFFu); // close pairs
		else if (k % 4 == 2)
			b = a ^ 0x80000000u; // opposite signs, same magnitude
		else if (k % 4 == 3)
			a &= 0x807FFFFFu, b &= 0x807FFFFFu; // denormal / zero range
		if (f32_less_bits(a, b) != sse_less(a, b))
		{
			if (bad < 8)
				printf("  mismatch: %08X < %08X\n", a, b);
			++bad;
		}
	}
	CHECK(bad == 0, "%ld random pairs (a quarter each: random, close, opposite sign, denormal range): same answer as the SSE compare", n);
}

// ---------------------------------------------------------------- script_list.h on a fake memory map
// Real memory of this process; the policy answers 'readable' / 'writable' only inside the registered ranges and counts the reads,
// the same contract as the add-on's GlobalMem / CacheMem (rd / ptr / range).
struct FakeMem
{
	struct R { uintptr_t a, n; bool w; };
	std::vector<R> rs;
	int reads = 0;
	void add(const void *p, size_t n, bool w) { rs.push_back(R{ (uintptr_t)p, (uintptr_t)n, w }); }
	bool ok(uintptr_t a, size_t n, bool w) const
	{
		for (const R &r : rs)
			if (a >= r.a && a + n <= r.a + r.n && (!w || r.w))
				return true;
		return false;
	}
	template <typename T> bool rd(uintptr_t a, T &v) { ++reads; if (!ok(a, sizeof(T), false)) return false; memcpy(&v, (const void *)a, sizeof(T)); return true; }
	uintptr_t ptr(uintptr_t a) { uint32_t v = 0; return rd(a, v) ? v : 0; }
	bool range(uintptr_t a, size_t n, bool w) { return ok(a, n, w); }
};
// a list object (+0 storage -> +4 array, +4 count word), its type info (+0x30 slots) and the global that points at the type info
struct FakeList
{
	uint32_t ti[16] = {};     // type info: [12] = +0x30 slots
	uint32_t ti_global = 0;   // the "global": holds the type info address
	uint32_t storage[2] = {}; // +4 -> array
	uint32_t list[2] = {};    // +0 storage, +4 count word
	std::vector<uint32_t> arr;
	FakeList(int slots, uint32_t count_word, int elems)
	{
		ti[12] = (uint32_t)slots;
		ti_global = (uint32_t)(uintptr_t)ti;
		arr.resize((size_t)(elems > 0 ? elems : 1) * (slots > 0 && slots <= 16 ? slots : 1));
		for (size_t i = 0; i < arr.size(); ++i)
			arr[i] = 0x1000u + (uint32_t)i;
		storage[1] = (uint32_t)(uintptr_t)arr.data();
		list[0] = (uint32_t)(uintptr_t)storage;
		list[1] = count_word;
	}
	uintptr_t L() const { return (uintptr_t)list; }
	uintptr_t G() const { return (uintptr_t)&ti_global; }
	void map(FakeMem &m, bool arr_readable = true, bool arr_writable = true)
	{
		m.add(ti, sizeof(ti), false); m.add(&ti_global, 4, false); m.add(storage, sizeof(storage), false); m.add(list, sizeof(list), false);
		if (arr_readable)
			m.add(arr.data(), arr.size() * 4, arr_writable);
	}
};

static void test_script_list()
{
	printf("== script_list.h (MIN-8): one script-list reader, explicit bounds\n");
	using slist::Bound;
	{
		int got[4];
		const int slots[4] = { 0, 1, 16, 17 };
		for (int k = 0; k < 4; ++k)
		{
			FakeList f(slots[k], 32, 32); FakeMem m; f.map(m);
			int32_t s = -5;
			got[k] = slist::count(m, f.L(), f.G(), s, Bound::cap1024());
		}
		CHECK(got[0] == 0 && got[1] == 32 && got[2] == 2 && got[3] == 0, "slots per element 0 / 1 / 16 / 17: count 0 / 32 / 2 / 0 (count word 32; 0 and 17 are refused)");
	}
	{
		FakeList f(1, 0xAB000010u, 16); FakeMem m; f.map(m); int32_t s = 0;
		CHECK(slist::count(m, f.L(), f.G(), s, Bound::none()) == 16, "the count word's high byte is masked: 0xAB000010 -> 16");
	}
	{
		FakeList f(1, 2000, 2000); FakeMem m; f.map(m); int32_t s = 0;
		const int c1 = slist::count(m, f.L(), f.G(), s, Bound::cap1024()), c2 = slist::count(m, f.L(), f.G(), s, Bound::none()),
			c3 = slist::count(m, f.L(), f.G(), s, Bound::fail_over(1500)), c4 = slist::count(m, f.L(), f.G(), s, Bound::fail_over(3000));
		CHECK(c1 == 1024 && c2 == 2000 && c3 == -1 && c4 == 2000, "2000 elements: cap1024 -> 1024, none -> 2000, fail_over(1500) -> -1 (failure), fail_over(3000) -> 2000");
		int32_t v = 0;
		CHECK(slist::get(m, f.L(), f.G(), 1500, Bound::cap1024()) == 0 && slist::get(m, f.L(), f.G(), 1500, Bound::none()) == 0x1000u + 1500 &&
			slist::at_int(m, f.L(), f.G(), 1500, v, Bound::none()) && v == 0x1000 + 1500,
			"index 1500 of 2000: refused under cap1024 (list_at / hlist_get), read under none (int_list_at)");
		std::vector<uintptr_t> out(2000);
		CHECK(slist::read(m, f.L(), f.G(), out.data(), 2000, Bound::cap1024()) == 1024 && slist::read(m, f.L(), f.G(), out.data(), 2000, Bound::none()) == 2000 &&
			slist::read(m, f.L(), f.G(), out.data(), 10, Bound::none()) == 10 && out[9] == 0x1009u, "read: cut to 1024 / all 2000 / max_out 10 (elements in order)");
	}
	{
		FakeList f(1, 8, 8); FakeMem m; f.map(m);
		CHECK(slist::get(m, f.L(), f.G(), -1, Bound::cap1024()) == 0 && slist::get(m, f.L(), f.G(), 8, Bound::cap1024()) == 0 &&
			slist::get(m, f.L(), f.G(), 7, Bound::cap1024()) == 0x1007u, "get: index -1 and 8 of 8 are 0, index 7 is the element");
		m.reads = 0;
		const uintptr_t e3 = slist::get_unchecked(m, f.L(), f.G(), 3);
		CHECK(e3 == 0x1003u && m.reads == 5, "get_unchecked (list_get) reads element 3 in 5 reads (type info, slots, storage, array, element): no count word");
		int32_t v = 0;
		CHECK(!slist::at_int(m, f.L(), f.G(), 8, v, Bound::none()) && !slist::at_int(m, f.L(), f.G(), -1, v, Bound::none()), "at_int: index 8 of 8 and -1 refused");
	}
	{
		FakeList f(2, 6, 3); FakeMem m; f.map(m); // 3 elements of 2 slots: element i is arr[2 i]
		uintptr_t out[4] = {};
		const int n = slist::read(m, f.L(), f.G(), out, 4, Bound::cap1024());
		int c = -1;
		CHECK(n == 3 && out[0] == 0x1000u && out[1] == 0x1002u && out[2] == 0x1004u && slist::get(m, f.L(), f.G(), 2, Bound::cap1024()) == 0x1004u &&
			slist::has_int(m, f.L(), f.G(), 0x1004, &c, Bound::cap1024()) && c == 3 && !slist::has_int(m, f.L(), f.G(), 0x1003, &c, Bound::cap1024()),
			"two slots per element: elements are slots 0, 2, 4; has_int finds 0x1004 but not 0x1003 (a second slot); count 3");
	}
	{
		FakeList f(1, 8, 8); FakeMem m; f.map(m, false); // array not mapped
		uintptr_t out[8];
		int32_t v = 0;
		int c = -1;
		uint32_t cnt = 0; uintptr_t arr = 1;
		CHECK(slist::read(m, f.L(), f.G(), out, 8, Bound::cap1024()) == 0 && !slist::has_int(m, f.L(), f.G(), 0x1000, &c, Bound::cap1024()) && c == 8 &&
			!slist::at_int(m, f.L(), f.G(), 1, v, Bound::none()) && slist::get(m, f.L(), f.G(), 1, Bound::cap1024()) == 0 &&
			!slist::span(m, f.L(), 0, Bound::fail_over(16), false, cnt, arr),
			"unreadable element array: read 0, has_int false (count still 8), at_int false, get 0, span false");
	}
	{
		FakeList f(1, 8, 8); FakeMem m; f.map(m, true, false); // array read-only
		uint32_t cnt = 0; uintptr_t arr = 0;
		const bool w = slist::span(m, f.L(), 0, Bound::fail_over(16), true, cnt, arr);
		const bool r = slist::span(m, f.L(), 0, Bound::fail_over(16), false, cnt, arr);
		uintptr_t out[8];
		CHECK(!w && r && cnt == 8 && arr == (uintptr_t)f.arr.data() && slist::read(m, f.L(), f.G(), out, 8, Bound::cap1024()) == 8 &&
			slist::read(m, f.L(), f.G(), out, 8, Bound::cap1024(), true) == 0,
			"read-only element array: span / read with need_write fail, without it they succeed (pl_list asks for writable)");
		CHECK(!slist::span(m, f.L(), 0, Bound::fail_over(7), true, cnt, arr) && cnt == 8 && arr == 0,
			"span: 8 elements over fail_over(7) is a failure; count keeps the value read (8), no array");
	}
	{
		FakeList f(1, 0, 1); FakeMem m; f.map(m);
		uint32_t cnt = 5; uintptr_t arr = 5;
		CHECK(slist::span(m, f.L(), 0, Bound::fail_over(16), true, cnt, arr) && cnt == 0 && arr == 0, "an empty list: span true, count 0, no array (the array is not read)");
	}
	{
		FakeList f(16, 32, 2); FakeMem m; f.map(m);
		int32_t s = 0;
		m.reads = 0;
		const int n0 = slist::count(m, 0, f.G(), s, Bound::cap1024());
		const int r0 = m.reads;
		m.reads = 0;
		slist::count(m, f.L(), 0, s, Bound::none());
		const int r1 = m.reads;
		CHECK(n0 == 0 && r0 == 1 && r1 == 1 && s == 1, "a null list: 0 after one read (the type info pointer, read first as before); ti_global 0: one slot, only the count word read");
	}
}

// game.h exe_kind / exe_code_ok: which headers the build check accepts, and that retail needs the reference code CRC32
static void test_exe_kind()
{
	using game::ExeKind;
	const ExeKind d = game::exe_kind(0x49C240C6, 0x00A5A000, 0x00594B84), r = game::exe_kind(0x49C240C6, 0x00AB0000, 0x00A5A2ED);
	CHECK(d == ExeKind::dedrm && r == ExeKind::retail, "KapowMultiDEDRM.exe's header is dedrm, Steam retail KapowMulti.exe's (SizeOfImage 0xAB0000, entry 0xA5A2ED) is retail");
	CHECK(game::exe_kind(0x49C240C7, 0x00AB0000, 0x00A5A2ED) == ExeKind::none && game::exe_kind(0x49C240C6, 0x00AB0000, 0x00594B84) == ExeKind::none &&
		game::exe_kind(0x49C240C6, 0x00A5A000, 0x00A5A2ED) == ExeKind::none && game::exe_kind(0x6AF6792F, 0x00E84000, 0x000013E0) == ExeKind::none,
		"any other stamp, or a mixed size / entry pair, is neither");
	CHECK(game::exe_code_ok(ExeKind::retail, 0xDC316EC5) && !game::exe_code_ok(ExeKind::retail, 0xA68CCE57) && !game::exe_code_ok(ExeKind::retail, 0),
		"retail is accepted only with the reference code CRC32 0xDC316EC5 (not the on-disk encrypted 0xA68CCE57, not an unreadable 0)");
	CHECK(game::exe_code_ok(ExeKind::dedrm, 0xDC316EC5) && game::exe_code_ok(ExeKind::dedrm, 0x12345678) && !game::exe_code_ok(ExeKind::none, 0xDC316EC5),
		"KapowMultiDEDRM.exe does not depend on the CRC32 (a mismatch stays a warning); an unknown header is never accepted");
	CHECK(game::exe_large_address_aware(0x0123) && !game::exe_large_address_aware(0x0103) && !game::exe_large_address_aware(0x0102),
		"LARGE_ADDRESS_AWARE: DEDRM's Characteristics 0x0123 has it, retail's 0x0103 does not");
	CHECK(game::kKnownExeCount == 2 && game::known_exe(ExeKind::dedrm) == &game::kKnownExes[0] && game::known_exe(ExeKind::retail) == &game::kKnownExes[1] &&
		!game::kKnownExes[0].crc_required && game::kKnownExes[1].crc_required && !strcmp(game::kKnownExes[1].name, "KapowMulti.exe (Steam retail, SteamStub)") &&
		game::known_exe(0x49C240C6, 0x00AB0000, 0x00A5A2ED) == &game::kKnownExes[1] && game::known_exe(0, 0, 0) == nullptr,
		"known-exe table: two entries (DEDRM without, retail with the CRC32 requirement), found by header and by kind");
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	test_rcache();
	test_fbits();
	test_script_list();
	test_exe_kind();
	printf("core_test: %d ok, %d failed\n", g_ok, g_fail);
	return g_fail ? 1 : 0;
}
