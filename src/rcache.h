// rcache.h - the region cache policy of the add-on's safe memory access (core.cpp / wm_common.h) (0.2.0-preview7, review finding MIN-1).
// Pure header (no Windows calls): range_query() in core.cpp asks VirtualQuery and calls rc::insert; this file only
// decides what is remembered and for how long. Tested on its own by test_host/core_test.cpp.
//
// What a cached entry means [code]: VirtualQuery said that [base, end) is committed and readable (writable when the flag is
// set) at the moment it was inserted. Nothing invalidates an entry: a cache is only trusted for a short, bounded time:
//   * the per-frame cache g_rcache: from rcache_begin_frame() to rcache_end_frame(), i.e. one game_step() call (or one
//     camera / physics / ai_heroes phase, which own their begin / end); it is not used for writes (range_ok bypasses it);
//   * a hook-local cache (RCache c on the hook's stack): one hook call.
// A region that another thread frees inside that window would turn a cached read into a fault. That is the window
// every VirtualQuery design has, widened from one call to one game_step; it is accepted and documented (README, Known limits).
//
// 0.2.0-preview7: 16 -> 64 entries, least-recently-used replacement (before: 16 entries, no replacement, so every region
// after the 16th was a VirtualQuery on every access [code]).
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace rc {

constexpr int kCap = 64;

// tag = (LRU stamp << 1) | writable. 12 bytes per entry: a 64-entry cache is 768 bytes + 8 (fits a hook's stack).
struct Region
{
	uintptr_t base, end;
	uint32_t tag;
};

struct Cache
{
	Region r[kCap];
	int n = 0;          // entries in use (code that resets a cache writes n = 0, which also forgets the stamps' meaning)
	uint32_t clock = 0; // LRU clock (stamps are only compared with each other)
};

inline bool writable(const Region &e) { return (e.tag & 1u) != 0; }
inline uint32_t stamp(const Region &e) { return e.tag >> 1; }

inline void clear(Cache &c)
{
	c.n = 0;
	c.clock = 0;
}

inline uint32_t tick(Cache &c)
{
	c.clock = (c.clock + 1) & 0x7FFFFFFFu; // 31-bit stamps (wraps after 2^31 uses; a cache never lives that long [inferred])
	return c.clock;
}

// true when [addr, addr + size) lies inside ONE cached region (writable when 'write'); refreshes that entry's stamp.
// A range that spans two cached regions is a miss (range_query then asks VirtualQuery for each piece).
inline bool lookup(Cache &c, uintptr_t addr, size_t size, bool write)
{
	const uintptr_t end = addr + size;
	if (end < addr)
		return false;
	for (int i = 0; i < c.n; ++i)
	{
		Region &e = c.r[i];
		if (addr >= e.base && end <= e.end && (!write || writable(e)))
		{
			e.tag = (tick(c) << 1) | (e.tag & 1u);
			return true;
		}
	}
	return false;
}

// remembers [base, end); a region already cached is refreshed (its flag updated), otherwise a free slot is used or the least
// recently used entry is replaced. Returns the slot used.
inline int insert(Cache &c, uintptr_t base, uintptr_t end, bool is_writable)
{
	if (c.n < 0 || c.n > kCap)
		c.n = 0; // defensive: a cache that was never reset
	const uint32_t t = (tick(c) << 1) | (is_writable ? 1u : 0u);
	for (int i = 0; i < c.n; ++i)
		if (c.r[i].base == base && c.r[i].end == end)
		{
			c.r[i].tag = t;
			return i;
		}
	int slot = c.n;
	if (c.n < kCap)
		++c.n;
	else
	{
		slot = 0;
		for (int i = 1; i < kCap; ++i)
			if (stamp(c.r[i]) < stamp(c.r[slot]))
				slot = i;
	}
	c.r[slot] = { base, end, t };
	return slot;
}

} // namespace rc
