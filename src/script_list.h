// script_list.h - Watchmen Menu 0.2.0-preview7 (review finding MIN-8): ONE reader for the game's script lists (list(entity),
// list(integer), ...), instead of the five copies the add-on had (list_count / list_get / list_read, hlist_*, tlist_read,
// int_list_has / int_list_at, pl_list, list_at). Pure: no add-on state; the memory access is a policy class (Mem) with
//   bool rd(uintptr_t a, T &v)   read one value (false when unreadable),
//   uintptr_t ptr(uintptr_t a)   read a pointer (0 when unreadable),
//   bool range(uintptr_t a, size_t n, bool write)   the whole range is readable (writable),
// so the same code runs on the game thread through the per-frame region cache (GlobalMem in wm_common.h), in a hook through the
// hook's own cache (CacheMem in wm_common.h) and in test_host/core_test.cpp on a fake memory map.
//
// Layout [read from code: characterlib.GetPlayableCharacter 0x664DD8, the list(integer) use counts 0x66CA15]: a list object holds
// +0x00 storage (-> +4 the element array) and +0x04 the count word, whose low 24 bits are the number of SLOTS in use; one element
// is 'slots' dwords, slots = [type info + 0x30] of the list's type (1..16). Element i is the first dword of slot i * slots.
//
// The bound (what a count above the expected size does) is part of every call, so each caller's policy is explicit:
//   Bound::cap1024()         count above 1024 is cut to 1024 (list_count, hlist_*, int_list_has, list_at);
//   Bound::none()            the count as read (tlist_read, int_list_at: the caller's max_out / index check is the limit);
//   Bound::fail_over(max)    a count above max is a failure (pl_list: the profile editor refuses an unexpected list size).
// ti_global == 0 means "one slot per element, the caller checked the list's type elsewhere" (pl_list: the profile lists were
// verified by type before), so no type info is read.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "game.h"

namespace slist {

struct Bound
{
	enum Kind { kCap1024, kNone, kFailOver } kind;
	uint32_t max;
	static Bound cap1024() { return Bound{ kCap1024, 1024 }; }
	static Bound none() { return Bound{ kNone, 0 }; }
	static Bound fail_over(uint32_t m) { return Bound{ kFailOver, m }; }
};

// slots per element from the type info global (1..16); ti_global 0: 1 (the caller checked the type)
template <class Mem>
inline bool slots_of(Mem &m, uintptr_t ti_global, int32_t &slots)
{
	if (!ti_global)
		return (slots = 1), true;
	const uintptr_t ti = m.ptr(ti_global);
	slots = 0;
	return ti && m.rd(ti + 0x30, slots) && slots > 0 && slots <= 16;
}

// element array of a list object (0 when unreadable)
template <class Mem>
inline uintptr_t array_of(Mem &m, uintptr_t list)
{
	const uintptr_t storage = m.ptr(list + game::kListStorage);
	return storage ? m.ptr(storage + 4) : 0;
}

// Number of elements: (count word & 0xFFFFFF) / slots, then the bound. 0 when the list is 0 or anything is unreadable; -1 when the
// bound is fail_over and the count is above it. The type info is read before the list is checked (as the hook / skin-check /
// list(integer) copies did; list_count and list_at check the list first in their wrappers).
template <class Mem>
inline int count(Mem &m, uintptr_t list, uintptr_t ti_global, int32_t &slots, Bound b)
{
	uint32_t raw = 0;
	slots = ti_global ? 0 : 1;
	const uintptr_t ti = ti_global ? m.ptr(ti_global) : 0;
	if (!list || (ti_global && (!ti || !m.rd(ti + 0x30, slots) || slots <= 0 || slots > 16)) || !m.rd(list + game::kListCount, raw))
		return 0;
	const uint32_t n = (raw & 0xFFFFFF) / (uint32_t)slots;
	if (b.kind == Bound::kCap1024 && n > 1024)
		return 1024;
	if (b.kind == Bound::kFailOver && n > b.max)
		return -1;
	return (int)n;
}

// Copy up to max_out elements into out[] (one range check over the array, then plain loads); returns the number copied, 0 when
// the list is empty or unreadable. need_write: the array must also be writable (the caller writes it later).
template <class Mem>
inline int read(Mem &m, uintptr_t list, uintptr_t ti_global, uintptr_t *out, int max_out, Bound b, bool need_write = false)
{
	int32_t slots = 0;
	int n = count(m, list, ti_global, slots, b);
	if (n > max_out)
		n = max_out;
	if (n <= 0)
		return 0;
	const uintptr_t array = array_of(m, list);
	if (!array || !m.range(array, (size_t)n * (size_t)slots * 4, need_write))
		return 0;
	for (int i = 0; i < n; ++i)
		out[i] = *reinterpret_cast<const uint32_t *>(array + (uintptr_t)i * (uintptr_t)slots * 4);
	return n;
}

// Element i, 0 when i is outside [0, count) (count after the bound) or anything is unreadable.
template <class Mem>
inline uintptr_t get(Mem &m, uintptr_t list, uintptr_t ti_global, int i, Bound b)
{
	int32_t slots = 0;
	const int n = count(m, list, ti_global, slots, b);
	if (i < 0 || i >= n)
		return 0;
	const uintptr_t array = array_of(m, list);
	return array ? m.ptr(array + (uintptr_t)i * (uintptr_t)slots * 4) : 0;
}

// Element i WITHOUT an index check (the count word is not read): only for a caller that knows i is in range (list_get).
template <class Mem>
inline uintptr_t get_unchecked(Mem &m, uintptr_t list, uintptr_t ti_global, int i)
{
	int32_t slots = 0;
	if (!slots_of(m, ti_global, slots))
		return 0;
	const uintptr_t array = array_of(m, list);
	return array ? m.ptr(array + (uintptr_t)i * (uintptr_t)slots * 4) : 0;
}

// list(integer) contains v; *count_out (optional) = the bounded count, 0 when unreadable
template <class Mem>
inline bool has_int(Mem &m, uintptr_t list, uintptr_t ti_global, int32_t v, int *count_out, Bound b)
{
	int32_t slots = 0;
	if (count_out)
		*count_out = 0;
	const int n = count(m, list, ti_global, slots, b);
	if (count_out)
		*count_out = n > 0 ? n : 0;
	if (n <= 0)
		return false;
	const uintptr_t array = array_of(m, list);
	if (!array || !m.range(array, (size_t)n * (size_t)slots * 4, false))
		return false;
	for (int i = 0; i < n; ++i)
		if (*reinterpret_cast<const int32_t *>(array + (uintptr_t)i * (uintptr_t)slots * 4) == v)
			return true;
	return false;
}

// element i of a list(integer); false when i is outside [0, count) or unreadable
template <class Mem>
inline bool at_int(Mem &m, uintptr_t list, uintptr_t ti_global, int i, int32_t &v, Bound b)
{
	int32_t slots = 0;
	const int n = count(m, list, ti_global, slots, b);
	if (i < 0 || i >= n)
		return false;
	const uintptr_t array = array_of(m, list);
	return array && m.rd(array + (uintptr_t)i * (uintptr_t)slots * 4, v);
}

// Count and element array for a caller that walks the array itself (the profile editor). count = the count word's low 24 bits
// (set before the bound is applied); false when unreadable or above a fail_over bound; an empty list is true with arr 0; the
// array must be readable (and writable with need_write) for 'count' elements of 'slots' dwords.
template <class Mem>
inline bool span(Mem &m, uintptr_t list, uintptr_t ti_global, Bound b, bool need_write, uint32_t &count_out, uintptr_t &arr)
{
	int32_t slots = 0;
	uint32_t raw = 0;
	count_out = 0;
	arr = 0;
	if (!list || !slots_of(m, ti_global, slots) || !m.rd(list + game::kListCount, raw))
		return false;
	count_out = (raw & 0xFFFFFF) / (uint32_t)slots;
	if (b.kind == Bound::kFailOver && count_out > b.max)
		return false;
	if (b.kind == Bound::kCap1024 && count_out > 1024)
		count_out = 1024;
	if (!count_out)
		return true;
	arr = array_of(m, list);
	return arr && m.range(arr, (size_t)count_out * (size_t)slots * 4, need_write);
}

} // namespace slist
