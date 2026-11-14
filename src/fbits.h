// fbits.h - IEEE-754 single-precision comparison on bit patterns, with integer instructions only (0.2.0-preview7, review
// finding MIN-5). Used by the cost-store filter meter_cost_store, which runs inside a thunk entered in the middle of a game
// function: there the x87 stack belongs to the game, so the filter must not execute any x87 instruction
// (tools/check_addon.py 'meter_cost_store:nox87' checks the binary). Pure header; tested by test_host/core_test.cpp
// against the SSE compare (signed zeros, denormals, infinities, NaNs, 10^6 random pairs).
#pragma once
#include <stdint.h>

namespace fbits {

constexpr uint32_t kAbs = 0x7FFFFFFFu, kInf = 0x7F800000u;

inline bool is_nan(uint32_t x) { return (x & kAbs) > kInf; }

// sign-magnitude -> two's complement: equal floats get equal keys (-0 and +0 both 0), order kept; |x| <= 0x7F800000 fits
inline int32_t key(uint32_t x)
{
	const int32_t mag = (int32_t)(x & kAbs);
	return (x & 0x80000000u) ? -mag : mag;
}

} // namespace fbits

// exactly the IEEE 'a < b' of the two floats whose bits are a and b: false when either is a NaN, -0 == +0
inline bool f32_less_bits(uint32_t a, uint32_t b)
{
	if (fbits::is_nan(a) || fbits::is_nan(b))
		return false;
	return fbits::key(a) < fbits::key(b);
}

// float constants as bit patterns (so a caller never needs a float load)
constexpr uint32_t kF32Zero = 0x00000000u; // 0.0f
constexpr uint32_t kF32Ten = 0x41200000u;  // 10.0f
constexpr uint32_t kF32One = 0x3F800000u;  // 1.0f (build 8, review A9)
