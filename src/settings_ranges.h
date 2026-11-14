// settings_ranges.h - Watchmen Menu 0.2.0-preview7 (review finding NIT-11): the ONE place where the value ranges of the settings live.
// kFields (the watchmen_menu.ini parser clamps every number read into its range) and every slider of the overlay read these
// constants, so the file and the menu can no longer disagree. Pure: no add-on state.
// The engine-side safety floor of the game speed is NOT here: speed_clamp() keeps game::kSpeedMin (0.05, the lowest value written
// into SceneNode+0x2E0 whatever comes in); the menu / file range starts at game::kSpeedUiMin (0.10). The static_assert below
// keeps the floor at or below the menu range.
#pragma once
#include "game.h"
#include "ai.h"

struct FRange
{
	float lo, hi;
};

namespace rng {
// [speed]
constexpr FRange speed{ game::kSpeedUiMin, game::kSpeedMax }; // 0.10 .. 3.00 (game.h is the source)
// [combat]
constexpr FRange hero_taken{ 0.0f, 4.0f }, partner_taken{ 0.0f, 4.0f }, enemy_taken{ 0.1f, 10.0f }, enemy_health{ 0.25f, 8.0f };
constexpr FRange mood{ 0, 3 };
// [physics]
constexpr FRange knockback{ 1.0f, 20.0f }, void_rescue{ 0, 2 }, void_mode{ 0, 1 };
constexpr FRange pg_bring_max{ 1, 24 }, pg_kick_strength{ 0.5f, 3.0f }, pg_gun_throw{ 5.0f, 40.0f }, pg_fly_speed{ 2.0f, 30.0f };
constexpr FRange pg_fly_mode{ 0, 1 }, pg_fly_key{ 1, 254 }; // pg_fly_key: fly_up and fly_down (Windows key codes)
// [checkpoints] / [teleport]
constexpr FRange last_level{ 7, 9 }, partner_mode{ 0, 2 };
// [camera]
constexpr FRange fov_mul{ 0.6f, 1.6f }, dist_mul{ 0.5f, 2.0f };
constexpr FRange photo_speed{ 0.2f, 20.0f }, photo_mouse{ 0.5f, 10.0f }, photo_stick{ 0.5f, 6.0f };
constexpr FRange fp_mode{ 0, 2 }, fp_fov{ 40.0f, 90.0f }, fp_up{ -0.1f, 0.3f }, fp_fwd{ -0.1f, 0.4f }, fp_near{ 0.05f, 0.5f };
constexpr FRange fp_smooth{ 0.0f, 0.9f }, fp_mouse{ 0.5f, 10.0f }, fp_stick{ 0.5f, 6.0f }, fp_yaw_limit{ 0.0f, 180.0f };
// [overlays]
constexpr FRange ov_npc_radius{ 3.0f, 60.0f }, ov_npc_max{ 1, 32 }, ov_npc_detail{ 0, 1 };
// [ai]
constexpr FRange ai_speed{ ai::kSpeedMin, ai::kSpeedMax }; // 0.50 .. 1.50 (ai.h is the source; ai::speed_clamp uses the same)
constexpr FRange ai_dance_radius{ 3.0f, 40.0f }, ai_clear_radius{ 5.0f, 100.0f };
// [sound]: music_level, effects_level, voice_level
constexpr FRange snd_level{ 0.0f, 1.0f };
constexpr FRange mouse_mul{ 0.1f, 8.0f }, mouse_vmul{ 0.1f, 32.0f }; // 0.2.0-preview11; preview16: vertical is its own multiplier (was x4 on top of x8)
} // namespace rng

static_assert(game::kSpeedMin <= rng::speed.lo, "the engine-side speed floor (speed_clamp) must not be above the menu / file range");
static_assert(rng::speed.lo < rng::speed.hi && rng::ai_speed.lo < rng::ai_speed.hi, "ranges");
